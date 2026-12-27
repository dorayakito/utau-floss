// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
#include "analysis_cache.h"
#include "common.h"

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <list>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include <zlib.h>
#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace tainah {
namespace {

namespace fs = std::filesystem;

// The memory cache is bounded by bytes (least recently used evicted first): a
// model is 2 x frames x bins floats, 1.6 MB per second of recording. When a song
// uses more recordings than fit, they are analysed over and over, which costs far
// more than anything else: take a twelfth of the machine's memory.
size_t memory_cache_budget() {
    static const size_t budget = [] {
        constexpr uint64_t mb = 1024 * 1024;
        uint64_t total = 0;
#if !defined(_WIN32)
        const long pages = sysconf(_SC_PHYS_PAGES), size = sysconf(_SC_PAGE_SIZE);
        if (pages > 0 && size > 0) total = uint64_t(pages) * uint64_t(size);
#endif
        return static_cast<size_t>(std::clamp<uint64_t>(total / 12, 384 * mb, 1536 * mb));
    }();
    return budget;
}
// When the disk cache grows past its cap, the least recently used files (by
// modification time, refreshed on every hit) are removed down to 80% of it.
// Default 1000 MB; the host may change it at run time (lt_cache_set_disk_limit).
std::atomic<uint64_t> g_disk_cache_cap{1000ull * 1024 * 1024};
constexpr uint64_t kDiskMagic = 0x3457414e4941544cull; // "LTAINAW4"
constexpr uint64_t kMaxFrames = 100000;
constexpr uint64_t kMaxModelBytes = 256ull * 1024 * 1024;

uint64_t hash_bytes(uint64_t hash, const void *data, size_t length) {
    const auto *bytes = static_cast<const unsigned char *>(data);
    for (size_t i = 0; i < length; ++i) { hash ^= bytes[i]; hash *= 1099511628211ull; }
    return hash;
}

// FNV-1a over everything that determines the analysis.
uint64_t analysis_key(const lt_render_options *o) {
    uint64_t key = 14695981039346656037ull;
    key = hash_bytes(key, kVersion, std::strlen(kVersion));
    key = hash_bytes(key, o->input, o->input_length * sizeof(float));
    key = hash_bytes(key, &o->sample_rate, sizeof(o->sample_rate));
    key = hash_bytes(key, &o->frame_period_ms, sizeof(double));
    key = hash_bytes(key, &o->f0_floor, sizeof(double));
    key = hash_bytes(key, &o->f0_ceiling, sizeof(double));
    key = hash_bytes(key, &o->f0_method, sizeof(o->f0_method));
    return key;
}

std::mutex &memory_mutex() {
    static auto *mutex = new std::mutex();
    return *mutex;
}

class MemoryCache {
public:
    std::shared_ptr<const SourceModel> find(uint64_t key) {
        auto it = entries_.find(key);
        if (it == entries_.end()) return {};
        lru_.splice(lru_.begin(), lru_, it->second.lru);
        return it->second.model;
    }
    void put(uint64_t key, std::shared_ptr<const SourceModel> model) {
        if (find(key)) return;
        const size_t size = sizeof(SourceModel) + model->frames() * (sizeof(double) + 2 * sizeof(float) * size_t(model->bins));
        lru_.push_front(key);
        entries_[key] = Entry{std::move(model), size, lru_.begin()};
        bytes_ += size;
        while (bytes_ > memory_cache_budget() && lru_.size() > 1) {
            auto victim = entries_.find(lru_.back());
            bytes_ -= victim->second.bytes;
            entries_.erase(victim);
            lru_.pop_back();
        }
    }
    void clear() { entries_.clear(); lru_.clear(); bytes_ = 0; }

private:
    struct Entry { std::shared_ptr<const SourceModel> model; size_t bytes; std::list<uint64_t>::iterator lru; };
    std::unordered_map<uint64_t, Entry> entries_;
    std::list<uint64_t> lru_; // front = most recently used
    size_t bytes_ = 0;
};

MemoryCache &memory_cache() {
    static auto *cache = new MemoryCache();
    return *cache;
}

std::shared_ptr<const SourceModel> find_in_memory(uint64_t key) {
    std::lock_guard<std::mutex> lock(memory_mutex());
    return memory_cache().find(key);
}

// One lock per recording being analysed: two notes on the same WAV wait for a
// single analysis while different WAVs are analysed in parallel.
std::shared_ptr<std::mutex> analysis_lock(uint64_t key) {
    static auto *locks = new std::unordered_map<uint64_t, std::weak_ptr<std::mutex>>();
    std::lock_guard<std::mutex> lock(memory_mutex());
    auto &slot = (*locks)[key];
    auto mutex = slot.lock();
    if (!mutex) { mutex = std::make_shared<std::mutex>(); slot = mutex; }
    if (locks->size() > 4096)
        for (auto it = locks->begin(); it != locks->end();) it = it->second.expired() ? locks->erase(it) : std::next(it);
    return mutex;
}

// ---- Disk cache -------------------------------------------------------------

fs::path disk_cache_dir() {
    if (const char *custom = std::getenv("TAINAH_ANALYSIS_CACHE_DIR")) return fs::path(custom);
#if defined(_WIN32)
    if (const char *local = std::getenv("LOCALAPPDATA")) return fs::path(local) / "Kamafeu" / "tainah-analysis";
#else
    if (const char *xdg = std::getenv("XDG_CACHE_HOME")) return fs::path(xdg) / "kamafeu" / "tainah-analysis";
    if (const char *home = std::getenv("HOME")) {
# if defined(__APPLE__)
        return fs::path(home) / "Library" / "Caches" / "Kamafeu" / "tainah-analysis";
# else
        return fs::path(home) / ".cache" / "kamafeu" / "tainah-analysis";
# endif
    }
    if (const char *tmpdir = std::getenv("TMPDIR")) return fs::path(tmpdir) / "kamafeu" / "tainah-analysis";
#endif
    std::error_code ec;
    auto temp = fs::temp_directory_path(ec);
    if (!ec && !temp.empty()) return temp / "kamafeu" / "tainah-analysis";
    return {};
}

bool is_disk_cache_file(const fs::path &path, bool include_temporary) {
    const auto name = path.filename().string();
    // "v2-" and "v3-" files are from earlier versions: no longer read, and removed (see prune_disk_cache).
    return (name.rfind("v4-", 0) == 0 || name.rfind("v3-", 0) == 0 || name.rfind("v2-", 0) == 0) &&
        (path.extension() == ".bin" || (include_temporary && path.extension() == ".tmp"));
}

void prune_disk_cache(const fs::path &directory) {
    std::error_code ec;
    struct Item { fs::file_time_type time; uint64_t size; fs::path path; };
    std::vector<Item> items;
    uint64_t total = 0;
    for (const auto &entry : fs::directory_iterator(directory, ec)) {
        std::error_code fec;
        if (!entry.is_regular_file(fec) || !is_disk_cache_file(entry.path(), false)) continue;
        if (entry.path().filename().string().rfind("v4-", 0) != 0) { // an older format: never read again
            std::error_code rec;
            fs::remove(entry.path(), rec);
            continue;
        }
        const uint64_t size = entry.file_size(fec);
        items.push_back({entry.last_write_time(fec), size, entry.path()});
        total += size;
    }
    if (total <= g_disk_cache_cap.load()) return;
    std::sort(items.begin(), items.end(), [](const Item &a, const Item &b) { return a.time < b.time; });
    for (const auto &item : items) {
        if (total <= g_disk_cache_cap.load() / 10 * 8) break;
        std::error_code rec;
        if (fs::remove(item.path, rec)) total -= item.size;
    }
}

fs::path disk_cache_file(uint64_t key) {
    char name[40];
    std::snprintf(name, sizeof(name), "v4-%016llx.bin", static_cast<unsigned long long>(key));
    return disk_cache_dir() / name;
}

template<class T> bool read_value(std::ifstream &stream, T &value) {
    return bool(stream.read(reinterpret_cast<char *>(&value), sizeof(T)));
}
template<class T> void write_value(std::ofstream &stream, const T &value) {
    stream.write(reinterpret_cast<const char *>(&value), sizeof(T));
}

template<class T> bool all_finite_non_negative(const std::vector<T> &values) {
    return std::all_of(values.begin(), values.end(), [](T x) { return std::isfinite(x) && x >= 0; });
}

// ---- Compact model ----------------------------------------------------------
// The spectrogram and the aperiodicity are kept as decibels in steps of 0.01 dB (16-bit codes):
// at most 0.005 dB from the analysis, a hundred times below what the ear tells apart. Every model
// goes through the same rounding, fresh or read back, so a recording renders the same in every
// session. On disk the codes are stored as the difference from the bin below, their low and high
// bytes apart, compressed with zlib: about an eighth of the plain floats.
constexpr double kStepDb = 0.01;

inline int16_t spectrum_code(float v) { // power: 10 log10
    const double db = 10.0 * std::log10(std::max(double(v), 1e-300));
    return static_cast<int16_t>(std::clamp(std::lround(db / kStepDb), -32768L, 32767L));
}
inline float spectrum_value(int16_t c) { return static_cast<float>(std::pow(10.0, c * kStepDb / 10.0)); }
inline int16_t ratio_code(float v) { // amplitude ratio: 20 log10
    const double db = 20.0 * std::log10(std::max(double(v), 1e-300));
    return static_cast<int16_t>(std::clamp(std::lround(db / kStepDb), -32768L, 32767L));
}
inline float ratio_value(int16_t c) { return static_cast<float>(std::pow(10.0, c * kStepDb / 20.0)); }

void round_rows(FloatRows &rows, bool spectrum) {
    for (float &v : rows.values()) v = spectrum ? spectrum_value(spectrum_code(v)) : ratio_value(ratio_code(v));
}

// Codes of one matrix, each row as differences from the bin below, low bytes then high bytes.
void pack_rows(const FloatRows &rows, size_t bins, bool spectrum, std::vector<unsigned char> &out) {
    const auto &values = rows.values();
    const size_t count = values.size(), start = out.size();
    out.resize(start + 2 * count);
    unsigned char *low = out.data() + start, *high = low + count;
    int16_t previous = 0;
    for (size_t i = 0; i < count; ++i) {
        const int16_t code = spectrum ? spectrum_code(values[i]) : ratio_code(values[i]);
        if (i % bins == 0) previous = 0;
        const uint16_t delta = static_cast<uint16_t>(code - previous);
        previous = code;
        low[i] = static_cast<unsigned char>(delta & 0xff);
        high[i] = static_cast<unsigned char>(delta >> 8);
    }
}

bool unpack_rows(const unsigned char *data, size_t count, size_t bins, bool spectrum, FloatRows &rows) {
    auto &values = rows.values();
    if (values.size() != count) return false;
    const unsigned char *low = data, *high = data + count;
    int16_t code = 0;
    for (size_t i = 0; i < count; ++i) {
        if (i % bins == 0) code = 0;
        code = static_cast<int16_t>(code + static_cast<int16_t>(uint16_t(low[i]) | (uint16_t(high[i]) << 8)));
        values[i] = spectrum ? spectrum_value(code) : ratio_value(code);
    }
    return true;
}

// File layout: magic, key, rate (u32), frame period (f64), fft (u32), bins (u32), frames (u64),
// packed bytes (u64), compressed bytes (u64), then zlib of: f0[frames] (f64), spectrogram codes,
// aperiodicity codes (see pack_rows). Any mismatch or damage reads as a miss.
std::shared_ptr<const SourceModel> load_from_disk(uint64_t key, uint32_t sample_rate, double frame_period) {
    try {
        if (disk_cache_dir().empty()) return {};
        std::ifstream stream(disk_cache_file(key), std::ios::binary);
        if (!stream) return {};
        uint64_t magic = 0, stored_key = 0, frames = 0, packed = 0, compressed = 0;
        uint32_t rate = 0, fft = 0, bins = 0;
        double period = 0;
        if (!read_value(stream, magic) || !read_value(stream, stored_key) || !read_value(stream, rate) ||
            !read_value(stream, period) || !read_value(stream, fft) || !read_value(stream, bins) ||
            !read_value(stream, frames) || !read_value(stream, packed) || !read_value(stream, compressed) ||
            magic != kDiskMagic || stored_key != key ||
            rate != sample_rate || period != frame_period || frames < 2 || frames > kMaxFrames ||
            fft < 64 || fft > 16384 || bins != fft / 2 + 1 ||
            frames * uint64_t(bins) * sizeof(double) * 2 > kMaxModelBytes) return {};
        const uint64_t cells = frames * bins;
        if (packed != frames * sizeof(double) + 4 * cells || compressed == 0 || compressed > packed + 1024) return {};
        std::vector<unsigned char> zipped(compressed), bytes(packed);
        if (!stream.read(reinterpret_cast<char *>(zipped.data()), std::streamsize(compressed))) return {};
        uLongf size = static_cast<uLongf>(packed);
        if (uncompress(bytes.data(), &size, zipped.data(), static_cast<uLong>(compressed)) != Z_OK || size != packed) return {};
        auto model = std::make_shared<SourceModel>();
        model->sample_rate = static_cast<int>(rate);
        model->frame_period = period;
        model->fft_size = static_cast<int>(fft);
        model->bins = static_cast<int>(bins);
        model->f0.resize(frames);
        std::memcpy(model->f0.data(), bytes.data(), frames * sizeof(double));
        const unsigned char *codes = bytes.data() + frames * sizeof(double);
        model->spectrogram = FloatRows(frames, model->bins);
        model->aperiodicity = FloatRows(frames, model->bins);
        if (!unpack_rows(codes, cells, bins, true, model->spectrogram) ||
            !unpack_rows(codes + 2 * cells, cells, bins, false, model->aperiodicity)) return {};
        if (!all_finite_non_negative(model->f0)) return {};
        for (const auto *matrix : {&model->spectrogram, &model->aperiodicity})
            if (!all_finite_non_negative(matrix->values())) return {};
        std::error_code touch_ec; // mark as recently used for the disk cache cap
        fs::last_write_time(disk_cache_file(key), fs::file_time_type::clock::now(), touch_ec);
        return model;
    } catch (...) { return {}; }
}

void save_to_disk(uint64_t key, const SourceModel &model) {
    try {
        const uint64_t frames = model.frames();
        const uint32_t bins = static_cast<uint32_t>(model.bins);
        if (frames < 2 || frames > kMaxFrames || bins == 0 ||
            frames * uint64_t(bins) * sizeof(double) * 2 > kMaxModelBytes) return;
        const auto directory = disk_cache_dir();
        if (directory.empty()) return;
        std::vector<unsigned char> bytes(frames * sizeof(double));
        std::memcpy(bytes.data(), model.f0.data(), bytes.size());
        pack_rows(model.spectrogram, bins, true, bytes);
        pack_rows(model.aperiodicity, bins, false, bytes);
        uLongf compressed = compressBound(static_cast<uLong>(bytes.size()));
        std::vector<unsigned char> zipped(compressed);
        if (compress2(zipped.data(), &compressed, bytes.data(), static_cast<uLong>(bytes.size()), 6) != Z_OK) return;
        fs::create_directories(directory);
        const auto destination = disk_cache_file(key);
        // Write to a per-thread temporary, then rename: readers never see a partial file.
        const auto temporary = destination.string() + "." +
            std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id())) + ".tmp";
        std::ofstream stream(temporary, std::ios::binary | std::ios::trunc);
        const uint32_t rate = static_cast<uint32_t>(model.sample_rate), fft = static_cast<uint32_t>(model.fft_size);
        const uint64_t packed = bytes.size(), zipped_size = compressed;
        write_value(stream, kDiskMagic); write_value(stream, key); write_value(stream, rate);
        write_value(stream, model.frame_period); write_value(stream, fft); write_value(stream, bins); write_value(stream, frames);
        write_value(stream, packed); write_value(stream, zipped_size);
        stream.write(reinterpret_cast<const char *>(zipped.data()), std::streamsize(compressed));
        stream.close();
        if (!stream) { fs::remove(temporary); return; }
        fs::remove(destination);
        fs::rename(temporary, destination);
        prune_disk_cache(directory);
    } catch (...) { /* Cache I/O never changes render semantics. */ }
}

AnalysisSettings settings_for(const lt_render_options *o) {
    AnalysisSettings s;
    s.frame_period_ms = o->frame_period_ms;
    s.f0_floor = o->f0_floor;
    s.f0_ceiling = o->f0_ceiling;
    s.method = o->f0_method == 2 ? F0Method::Dio : F0Method::Harvest;
    return s;
}

} // namespace

std::shared_ptr<const SourceModel> obtain_analysis(const lt_render_options *o, lt_error *error, int32_t &status) {
    status = kOk;
    const uint64_t key = analysis_key(o);
    std::shared_ptr<const SourceModel> model = find_in_memory(key);
    if (model) return model;
    const auto key_lock = analysis_lock(key);
    std::lock_guard<std::mutex> analysing(*key_lock);
    // Another thread may have finished this recording while we waited.
    if ((model = find_in_memory(key))) return model;
    model = load_from_disk(key, o->sample_rate, o->frame_period_ms);
    if (!model) {
        if (cancelled(o)) { set_error(error, kCancelled, "render cancelled"); status = kCancelled; return {}; }
        const std::vector<double> signal(o->input, o->input + o->input_length);
        const WorldModel fresh = analyze(signal, static_cast<int>(o->sample_rate), settings_for(o));
        if (!fresh.complete()) {
            set_error(error, kInsufficientCoverage, "WORLD analysis returned incomplete coverage");
            status = kInsufficientCoverage;
            return {};
        }
        auto rounded = std::make_shared<SourceModel>(fresh);
        round_rows(rounded->spectrogram, true); // the same values a later session reads from disk
        round_rows(rounded->aperiodicity, false);
        model = rounded;
        if (cancelled(o)) { set_error(error, kCancelled, "render cancelled"); status = kCancelled; return {}; }
        save_to_disk(key, *model);
    }
    {
        std::lock_guard<std::mutex> lock(memory_mutex());
        memory_cache().put(key, model);
    }
    return model;
}

void clear_memory_cache() {
    std::lock_guard<std::mutex> lock(memory_mutex());
    memory_cache().clear();
}

uint64_t disk_cache_usage() {
    uint64_t total = 0;
    std::error_code ec;
    const auto directory = disk_cache_dir();
    if (directory.empty() || !fs::is_directory(directory, ec)) return 0;
    for (const auto &entry : fs::directory_iterator(directory, ec)) {
        std::error_code fec;
        if (entry.is_regular_file(fec) && is_disk_cache_file(entry.path(), true)) total += entry.file_size(fec);
    }
    return total;
}

void clear_disk_cache() {
    std::error_code ec;
    const auto directory = disk_cache_dir();
    if (directory.empty() || !fs::is_directory(directory, ec)) return;
    for (const auto &entry : fs::directory_iterator(directory, ec)) {
        std::error_code fec;
        if (entry.is_regular_file(fec) && is_disk_cache_file(entry.path(), true)) fs::remove(entry.path(), fec);
    }
}

void set_disk_cache_cap(uint64_t bytes) {
    g_disk_cache_cap.store(std::max<uint64_t>(bytes, 16ull * 1024 * 1024));
}

} // namespace tainah
