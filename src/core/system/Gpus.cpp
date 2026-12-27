// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "core/system/Gpus.hpp"

#include <cstdlib>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>

#include <algorithm>
#elif !defined(__APPLE__)
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#endif

namespace utau::core {

#if defined(_WIN32)

std::vector<Gpu> listGpus() {
    std::vector<Gpu> gpus;
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return gpus;
    IDXGIAdapter1* adapter = nullptr;
    // The index counts every adapter, as DirectML does; the software one is only left out of the list.
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            const int n = WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, nullptr, 0, nullptr, nullptr);
            std::string name(static_cast<size_t>(std::max(0, n - 1)), '\0');
            WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name.data(), n, nullptr, nullptr);
            gpus.push_back({name, static_cast<int>(i)});
        }
        adapter->Release();
    }
    factory->Release();
    return gpus;
}

void setEnvironment(const char* name, const std::string& value) { _putenv_s(name, value.c_str()); }

#elif !defined(__APPLE__)

namespace {

std::string readLine(const std::filesystem::path& file) {
    std::ifstream in(file);
    std::string line;
    std::getline(in, line);
    return line;
}

/// The name the NVIDIA driver gives the card at `bus`, e.g. "NVIDIA GeForce RTX 4060".
std::string driverName(const std::string& bus) {
    std::ifstream in("/proc/driver/nvidia/gpus/" + bus + "/information");
    for (std::string line; std::getline(in, line);) {
        if (line.rfind("Model:", 0) == 0) {
            const size_t start = line.find_first_not_of(" \t", 6);
            if (start != std::string::npos) return line.substr(start);
        }
    }
    return {};
}

/// The name from the PCI ID list, e.g. "GeForce RTX 4060" out of "AD107 [GeForce RTX 4060]".
std::string pciName(const std::string& device) {
    for (const char* file : {"/usr/share/hwdata/pci.ids", "/usr/share/misc/pci.ids", "/usr/share/pci.ids"}) {
        std::ifstream in(file);
        if (!in) continue;
        bool inVendor = false;
        for (std::string line; std::getline(in, line);) {
            if (line.empty() || line[0] == '#') continue;
            if (line[0] != '\t') {
                if (inVendor) break;
                inVendor = line.rfind("10de", 0) == 0;
            } else if (inVendor && line.size() > 7 && line[1] != '\t' && line.compare(1, 4, device) == 0) {
                std::string name = line.substr(7);
                const size_t open = name.find('['), close = name.rfind(']');
                if (open != std::string::npos && close > open) name = name.substr(open + 1, close - open - 1);
                return "NVIDIA " + name;
            }
        }
        break;
    }
    return {};
}

} // namespace

std::vector<Gpu> listGpus() {
    // NVIDIA cards in PCI bus order, which is the CUDA order with CUDA_DEVICE_ORDER=PCI_BUS_ID.
    std::vector<std::string> buses;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator("/sys/bus/pci/devices", ec)) {
        const std::string cls = readLine(entry.path() / "class");
        if (cls.rfind("0x03", 0) == 0 && readLine(entry.path() / "vendor") == "0x10de") {
            buses.push_back(entry.path().filename().string());
        }
    }
    std::sort(buses.begin(), buses.end());
    std::vector<Gpu> gpus;
    for (size_t i = 0; i < buses.size(); ++i) {
        std::string name = driverName(buses[i]);
        if (name.empty()) {
            std::string device = readLine(std::filesystem::path("/sys/bus/pci/devices") / buses[i] / "device");
            if (device.rfind("0x", 0) == 0) device = device.substr(2);
            name = pciName(device);
            if (name.empty()) name = "NVIDIA (" + device + ")";
        }
        gpus.push_back({name, static_cast<int>(i)});
    }
    return gpus;
}

void setEnvironment(const char* name, const std::string& value) {
    if (value.empty()) ::unsetenv(name);
    else ::setenv(name, value.c_str(), 1);
}

#else

void setEnvironment(const char* name, const std::string& value) {
    if (value.empty()) ::unsetenv(name);
    else ::setenv(name, value.c_str(), 1);
}

#endif

} // namespace utau::core
