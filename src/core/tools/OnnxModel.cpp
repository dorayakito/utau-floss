// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/tools/OnnxModel.hpp"

#include <onnxruntime_c_api.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <algorithm>
#include <thread>

namespace utau::core {

struct OnnxModel::Impl {
    void* lib = nullptr;
    const OrtApi* api = nullptr;
    OrtEnv* env = nullptr;
    OrtSessionOptions* options = nullptr;
    OrtSession* session = nullptr;
    OrtMemoryInfo* memory = nullptr;

    ~Impl() {
        if (api) {
            if (memory) api->ReleaseMemoryInfo(memory);
            if (session) api->ReleaseSession(session);
            if (options) api->ReleaseSessionOptions(options);
            if (env) api->ReleaseEnv(env);
        }
        // The library stays loaded: unloading ONNX Runtime while its thread pools wind down
        // is not safe, and loading it again is cheap.
    }

    /// Consumes `status`; true when it was a success.
    bool ok(OrtStatus* status, std::string& error) const {
        if (!status) return true;
        error = api->GetErrorMessage(status);
        api->ReleaseStatus(status);
        return false;
    }
};

namespace {

#if defined(_WIN32)
void* openSharedLibrary(const std::string& file) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, file.data(), static_cast<int>(file.size()), nullptr, 0);
    std::wstring wide(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, file.data(), static_cast<int>(file.size()), wide.data(), n);
    return LoadLibraryW(wide.c_str());
}
void* symbolOf(void* lib, const char* name) { return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(lib), name)); }
std::string lastLoadError() { return "error " + std::to_string(GetLastError()); }
#else
void* openSharedLibrary(const std::string& file) { return dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL); }
void* symbolOf(void* lib, const char* name) { return dlsym(lib, name); }
std::string lastLoadError() {
    const char* why = dlerror();
    return why ? why : "";
}
#endif

} // namespace

std::unique_ptr<OnnxModel> OnnxModel::load(const std::string& runtimeLib, const std::string& modelPath,
                                           std::string& error) {
    std::unique_ptr<OnnxModel> model(new OnnxModel());
    model->m_impl = std::make_unique<Impl>();
    Impl& m = *model->m_impl;

    m.lib = openSharedLibrary(runtimeLib);
    if (!m.lib) {
        const std::string why = lastLoadError();
        error = "cannot load ONNX Runtime: " + (why.empty() ? runtimeLib : why);
        return nullptr;
    }
    using GetApiBase = const OrtApiBase* (*)();
    auto getBase = reinterpret_cast<GetApiBase>(symbolOf(m.lib, "OrtGetApiBase"));
    if (!getBase) {
        error = "not an ONNX Runtime library: " + runtimeLib;
        return nullptr;
    }
    m.api = getBase()->GetApi(ORT_API_VERSION);
    if (!m.api) {
        error = std::string("ONNX Runtime ") + getBase()->GetVersionString() + " is older than this program needs";
        return nullptr;
    }
    if (!m.ok(m.api->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "utau-rt", &m.env), error)) return nullptr;
    if (!m.ok(m.api->CreateSessionOptions(&m.options), error)) return nullptr;
    const int threads = static_cast<int>(std::clamp(std::thread::hardware_concurrency() / 2u, 1u, 8u));
    if (!m.ok(m.api->SetIntraOpNumThreads(m.options, threads), error)) return nullptr;
#if defined(_WIN32)
    // ONNX Runtime takes model paths as UTF-16 on Windows.
    const int wideLen = MultiByteToWideChar(CP_UTF8, 0, modelPath.data(), static_cast<int>(modelPath.size()), nullptr, 0);
    std::wstring widePath(static_cast<size_t>(wideLen), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, modelPath.data(), static_cast<int>(modelPath.size()), widePath.data(), wideLen);
    if (!m.ok(m.api->CreateSession(m.env, widePath.c_str(), m.options, &m.session), error)) return nullptr;
#else
    if (!m.ok(m.api->CreateSession(m.env, modelPath.c_str(), m.options, &m.session), error)) return nullptr;
#endif
    if (!m.ok(m.api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &m.memory), error)) return nullptr;

    OrtAllocator* alloc = nullptr;
    if (!m.ok(m.api->GetAllocatorWithDefaultOptions(&alloc), error)) return nullptr;
    auto names = [&](bool inputs, std::vector<std::string>& out) {
        size_t count = 0;
        if (!m.ok(inputs ? m.api->SessionGetInputCount(m.session, &count)
                         : m.api->SessionGetOutputCount(m.session, &count), error)) return false;
        for (size_t i = 0; i < count; ++i) {
            char* name = nullptr;
            if (!m.ok(inputs ? m.api->SessionGetInputName(m.session, i, alloc, &name)
                             : m.api->SessionGetOutputName(m.session, i, alloc, &name), error)) return false;
            out.emplace_back(name);
            if (OrtStatus* st = m.api->AllocatorFree(alloc, name)) m.api->ReleaseStatus(st);
        }
        return true;
    };
    if (!names(true, model->m_inputs) || !names(false, model->m_outputs)) return nullptr;
    return model;
}

OnnxModel::~OnnxModel() = default;

bool OnnxModel::hasInput(const std::string& name) const {
    return std::find(m_inputs.begin(), m_inputs.end(), name) != m_inputs.end();
}

bool OnnxModel::run(const std::vector<Input>& inputs, const std::string& output, std::vector<float>& values,
                    std::string& error) {
    std::vector<Output> out;
    if (!run(inputs, std::vector<std::string>{output}, out, error)) return false;
    if (out.front().type != Output::Type::Float) {
        error = "model output \"" + output + "\" is not float";
        return false;
    }
    values = std::move(out.front().floats);
    return true;
}

bool OnnxModel::run(const std::vector<Input>& inputs, const std::vector<std::string>& outputs, std::vector<Output>& values,
                    std::string& error) {
    Impl& m = *m_impl;
    std::vector<OrtValue*> tensors;
    std::vector<const char*> inNames;
    struct Cleanup {
        const OrtApi* api;
        std::vector<OrtValue*>& v;
        ~Cleanup() { for (OrtValue* x : v) if (x) api->ReleaseValue(x); }
    } cleanup{m.api, tensors};

    // ONNX bools are one byte each; the inputs keep theirs as uint8_t, which has the same layout.
    for (const Input& in : inputs) {
        OrtValue* value = nullptr;
        void* data = nullptr;
        size_t bytes = 0;
        ONNXTensorElementDataType type = ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
        if (!in.ints.empty()) {
            data = const_cast<std::int64_t*>(in.ints.data());
            bytes = in.ints.size() * sizeof(std::int64_t);
            type = ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64;
        } else if (!in.bools.empty()) {
            data = const_cast<std::uint8_t*>(in.bools.data());
            bytes = in.bools.size();
            type = ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL;
        } else {
            data = const_cast<float*>(in.floats.data());
            bytes = in.floats.size() * sizeof(float);
        }
        if (!m.ok(m.api->CreateTensorWithDataAsOrtValue(m.memory, data, bytes, in.shape.data(), in.shape.size(), type, &value),
                  error)) {
            return false;
        }
        tensors.push_back(value);
        inNames.push_back(in.name.c_str());
    }
    std::vector<const char*> outNames;
    for (const std::string& name : outputs) outNames.push_back(name.c_str());
    std::vector<OrtValue*> results(outputs.size(), nullptr);
    if (!m.ok(m.api->Run(m.session, nullptr, inNames.data(), tensors.data(), tensors.size(), outNames.data(), outNames.size(),
                         results.data()),
              error)) {
        return false;
    }
    tensors.insert(tensors.end(), results.begin(), results.end()); // released with the inputs

    values.assign(outputs.size(), Output{});
    for (size_t i = 0; i < results.size(); ++i) {
        OrtTensorTypeAndShapeInfo* info = nullptr;
        if (!m.ok(m.api->GetTensorTypeAndShape(results[i], &info), error)) return false;
        size_t count = 0, dims = 0;
        ONNXTensorElementDataType type = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
        bool shapeOk = m.ok(m.api->GetTensorShapeElementCount(info, &count), error) &&
                       m.ok(m.api->GetTensorElementType(info, &type), error) &&
                       m.ok(m.api->GetDimensionsCount(info, &dims), error);
        Output& out = values[i];
        out.shape.assign(dims, 0);
        if (shapeOk && dims > 0) shapeOk = m.ok(m.api->GetDimensions(info, out.shape.data(), dims), error);
        m.api->ReleaseTensorTypeAndShapeInfo(info);
        if (!shapeOk) return false;
        void* data = nullptr;
        if (!m.ok(m.api->GetTensorMutableData(results[i], &data), error)) return false;
        if (type == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
            out.type = Output::Type::Float;
            out.floats.assign(static_cast<const float*>(data), static_cast<const float*>(data) + count);
        } else if (type == ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64) {
            out.type = Output::Type::Int64;
            out.ints.assign(static_cast<const std::int64_t*>(data), static_cast<const std::int64_t*>(data) + count);
        } else if (type == ONNX_TENSOR_ELEMENT_DATA_TYPE_BOOL) {
            out.type = Output::Type::Bool;
            out.bools.assign(static_cast<const std::uint8_t*>(data), static_cast<const std::uint8_t*>(data) + count);
        } else {
            error = "model output \"" + outputs[i] + "\" has a type this program does not read";
            return false;
        }
    }
    return true;
}

} // namespace utau::core
