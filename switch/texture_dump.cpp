// texture_dump = true: each texture the game uploads is written once to textures/dump/<hash>.png, to find the button
// glyphs and the controller screens before replacing them. The hash covers the texture's whole guest data (every
// level), its format, size and palette, so it stays the same between runs and loads. A writer thread compresses and
// writes the files, so the renderer only pays for the hash and a copy. Development only: never shipped, and the dumped
// images are the game's art. Also in STREET-vk.exe (STREET_TEXTURE_DUMP=1), where the PNGs are stored without zlib.
#ifdef __SWITCH__
#include <zlib.h>
#endif

#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "host.h"

namespace {

constexpr size_t kQueueLimit = 64u << 20;  // bytes of pixels waiting; past it a texture is skipped (and tried again)
constexpr int kPerAddress = 8;             // contents dumped at one address: videos and render copies stop there

struct Job {
    uint64_t hash;
    uint32_t w, h;
    std::vector<uint8_t> bgra;
    std::string info;
};

std::mutex g_mutex;
std::condition_variable g_cv;
std::deque<Job> g_jobs;
size_t g_queued = 0;
std::unordered_set<uint64_t> g_done;
std::unordered_map<uint32_t, int> g_per_address;
std::filesystem::path g_dir;
bool g_started = false;
uint32_t g_written = 0;

void PutBe32(std::vector<uint8_t>& v, uint32_t x) {
    for (int s = 24; s >= 0; s -= 8) v.push_back(uint8_t(x >> s));
}

uint32_t Crc32(const uint8_t* p, size_t n) {
    static uint32_t table[256];
    static bool made = false;
    if (!made) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t k = i;
            for (int j = 0; j < 8; j++) k = (k & 1) ? 0xEDB88320u ^ (k >> 1) : k >> 1;
            table[i] = k;
        }
        made = true;
    }
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; i++) c = table[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

void Chunk(std::vector<uint8_t>& png, const char* type, const uint8_t* data, size_t n) {
    PutBe32(png, uint32_t(n));
    size_t at = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), data, data + n);
    PutBe32(png, Crc32(png.data() + at, png.size() - at));
}

#ifndef __SWITCH__
// the PC has no zlib: stored deflate blocks, larger files
std::vector<uint8_t> Stored(const std::vector<uint8_t>& raw) {
    std::vector<uint8_t> z = {0x78, 0x01};
    uint32_t a = 1, b = 0;
    for (uint8_t c : raw) {
        a = (a + c) % 65521;
        b = (b + a) % 65521;
    }
    for (size_t at = 0; at < raw.size();) {
        size_t n = std::min<size_t>(raw.size() - at, 65535);
        z.insert(z.end(), {uint8_t(at + n == raw.size()), uint8_t(n), uint8_t(n >> 8), uint8_t(~n), uint8_t(~n >> 8)});
        z.insert(z.end(), raw.begin() + at, raw.begin() + at + n);
        at += n;
    }
    PutBe32(z, b << 16 | a);
    return z;
}
#endif

// 8 bit RGBA, deflated by zlib on the Switch
bool EncodePng(const Job& j, std::vector<uint8_t>& png) {
    std::vector<uint8_t> raw;
    raw.reserve((size_t(j.w) * 4 + 1) * j.h);
    for (uint32_t y = 0; y < j.h; y++) {
        raw.push_back(0);
        const uint8_t* row = &j.bgra[size_t(y) * j.w * 4];
        for (uint32_t x = 0; x < j.w; x++) {
            const uint8_t* p = row + x * 4;
            raw.insert(raw.end(), {p[2], p[1], p[0], p[3]});
        }
    }
#ifdef __SWITCH__
    uLongf n = compressBound(uLong(raw.size()));
    std::vector<uint8_t> z(n);
    if (compress2(z.data(), &n, raw.data(), uLong(raw.size()), 6) != Z_OK) return false;
#else
    std::vector<uint8_t> z = Stored(raw);
    size_t n = z.size();
#endif
    uint8_t ihdr[13] = {};
    for (int i = 0; i < 4; i++) {
        ihdr[i] = uint8_t(j.w >> (24 - 8 * i));
        ihdr[4 + i] = uint8_t(j.h >> (24 - 8 * i));
    }
    ihdr[8] = 8;  // bits
    ihdr[9] = 6;  // RGBA
    png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    Chunk(png, "IHDR", ihdr, sizeof(ihdr));
    Chunk(png, "IDAT", z.data(), n);
    Chunk(png, "IEND", nullptr, 0);
    return true;
}

void Writer() {
    for (;;) {
        Job j;
        {
            std::unique_lock lock(g_mutex);
            g_cv.wait(lock, [] { return !g_jobs.empty(); });
            j = std::move(g_jobs.front());
            g_jobs.pop_front();
            g_queued -= j.bgra.size();
        }
        char name[32];
        std::snprintf(name, sizeof(name), "%016llx.png", (unsigned long long)j.hash);
        std::vector<uint8_t> png;
        if (!EncodePng(j, png)) continue;
        std::ofstream f(g_dir / name, std::ios::binary);
        f.write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
        if (!f) {
            LOGE("texture dump: could not write %s", name);
            continue;
        }
        f.close();
        std::ofstream index(g_dir / "index.txt", std::ios::app);
        index << name << ' ' << j.w << 'x' << j.h << ' ' << j.info << '\n';
        std::lock_guard lock(g_mutex);
        g_written++;
    }
}

// under g_mutex
void Start() {
    if (g_started) return;
    g_started = true;
    g_dir = app::ExeDir() / "textures" / "dump";
    std::error_code ec;
    std::filesystem::create_directories(g_dir, ec);
    // what an earlier run dumped is not written again
    for (const auto& e : std::filesystem::directory_iterator(g_dir, ec)) {
        const std::string n = e.path().filename().string();
        if (n.size() == 20 && n.ends_with(".png")) g_done.insert(std::strtoull(n.c_str(), nullptr, 16));
    }
    LOGR("texture dump: on, into %s (%zu textures already there)", g_dir.string().c_str(), g_done.size());
    std::thread(Writer).detach();
}

}  // namespace

namespace host {

uint64_t TextureHash(const uint8_t* p, size_t n, uint64_t seed) {
    uint64_t h = seed ^ 0x9E3779B97F4A7C15ull ^ n;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        uint64_t w;
        std::memcpy(&w, p + i, 8);
        h = (h ^ w) * 0xFF51AFD7ED558CCDull;
        h ^= h >> 32;
    }
    for (; i < n; i++) h = (h ^ p[i]) * 0x100000001B3ull;
    h ^= h >> 29;
    h *= 0xC4CEB9FE1A85EC53ull;
    return h ^ (h >> 32);
}

bool TextureDumpWanted(uint64_t hash, uint32_t address) {
    std::lock_guard lock(g_mutex);
    Start();
    if (g_done.count(hash)) return false;
    return g_per_address[address] < kPerAddress && g_queued < kQueueLimit;
}

void DumpTexture(uint64_t hash, uint32_t address, std::vector<uint8_t>&& bgra, uint32_t w, uint32_t h, std::string info) {
    std::lock_guard lock(g_mutex);
    if (!g_done.insert(hash).second) return;
    g_per_address[address]++;
    g_queued += bgra.size();
    g_jobs.push_back({hash, w, h, std::move(bgra), std::move(info)});
    g_cv.notify_one();
}

uint32_t TexturesDumped() {
    std::lock_guard lock(g_mutex);
    return g_written;
}

}  // namespace host
