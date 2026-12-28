// Replaced textures: a PNG named textures/<hash>.png (the hash texture_dump.cpp names the dump with) is uploaded in
// place of the game's texture of that content, for the Switch button glyphs and controller screens. A textures/
// <hash>.over.png of the texture's size is drawn over the game's own instead (gfx_common.h), for glyphs inside a
// larger image such as the HUD atlas: the pack then holds only its own drawing, never the game's. The program carries
// its own pack (switch/textures/, embedded_textures.h); a PNG of the same name in the folder goes before it. Listed
// once; with no PNG at all nothing is hashed. Each is decoded on first use and kept. The PNG reader is this file's own (8 bit RGB or RGBA, not interlaced) with a small inflate, so the Switch and STREET-vk.exe read the same.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "app/app.h"
#include "core/log.h"
#include "embedded_textures.h"
#include "host.h"

namespace {

// ---- inflate (RFC 1951), after zlib's puff.c

struct Bits {
    const uint8_t* p;
    size_t n, at = 0;
    uint32_t buf = 0, count = 0;
    bool bad = false;
    uint32_t Get(uint32_t need) {
        while (count < need) {
            if (at >= n) {
                bad = true;
                return 0;
            }
            buf |= uint32_t(p[at++]) << count;
            count += 8;
        }
        uint32_t v = buf & ((1u << need) - 1);
        buf >>= need;
        count -= need;
        return v;
    }
};

struct Huffman {
    uint16_t count[16] = {};
    uint16_t symbol[320] = {};
    bool Build(const uint8_t* lengths, int n) {
        std::memset(count, 0, sizeof(count));
        for (int i = 0; i < n; i++) count[lengths[i]]++;
        uint16_t offs[16] = {};
        for (int len = 1; len < 15; len++) offs[len + 1] = uint16_t(offs[len] + count[len]);
        for (int i = 0; i < n; i++)
            if (lengths[i]) symbol[offs[lengths[i]]++] = uint16_t(i);
        return true;
    }
    int Decode(Bits& b) const {
        int code = 0, first = 0, index = 0;
        for (int len = 1; len < 16; len++) {
            code |= int(b.Get(1));
            if (b.bad) return -1;
            int c = count[len];
            if (code - c < first) return symbol[index + (code - first)];
            index += c;
            first += c;
            first <<= 1;
            code <<= 1;
        }
        return -1;
    }
};

constexpr uint16_t kLenBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
                                   67, 83, 99, 115, 131, 163, 195, 227, 258};
constexpr uint8_t kLenExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
constexpr uint16_t kDistBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                                    1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
constexpr uint8_t kDistExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11,
                                    12, 12, 13, 13};

bool Codes(Bits& b, std::vector<uint8_t>& out, const Huffman& lit, const Huffman& dist) {
    for (;;) {
        int s = lit.Decode(b);
        if (s < 0) return false;
        if (s < 256) {
            out.push_back(uint8_t(s));
        } else if (s == 256) {
            return true;
        } else {
            s -= 257;
            if (s >= 29) return false;
            size_t len = kLenBase[s] + b.Get(kLenExtra[s]);
            int d = dist.Decode(b);
            if (d < 0 || d >= 30) return false;
            size_t back = kDistBase[d] + b.Get(kDistExtra[d]);
            if (b.bad || back > out.size()) return false;
            for (size_t i = 0; i < len; i++) out.push_back(out[out.size() - back]);
        }
    }
}

bool Inflate(const uint8_t* p, size_t n, std::vector<uint8_t>& out) {
    Bits b{p, n};
    for (bool last = false; !last;) {
        last = b.Get(1);
        uint32_t type = b.Get(2);
        if (b.bad) return false;
        if (type == 0) {
            b.buf = b.count = 0;
            if (b.at + 4 > n) return false;
            uint32_t len = p[b.at] | p[b.at + 1] << 8;
            b.at += 4;
            if (b.at + len > n) return false;
            out.insert(out.end(), p + b.at, p + b.at + len);
            b.at += len;
        } else if (type == 1) {
            static Huffman lit, dist;
            static bool made = false;
            if (!made) {
                uint8_t l[288];
                for (int i = 0; i < 288; i++) l[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
                lit.Build(l, 288);
                std::fill(l, l + 30, uint8_t(5));
                dist.Build(l, 30);
                made = true;
            }
            if (!Codes(b, out, lit, dist)) return false;
        } else if (type == 2) {
            uint32_t nlen = b.Get(5) + 257, ndist = b.Get(5) + 1, ncode = b.Get(4) + 4;
            static constexpr uint8_t kOrder[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
            uint8_t lengths[320] = {};
            for (uint32_t i = 0; i < ncode; i++) lengths[kOrder[i]] = uint8_t(b.Get(3));
            Huffman lencode;
            lencode.Build(lengths, 19);
            std::memset(lengths, 0, sizeof(lengths));
            for (uint32_t i = 0; i < nlen + ndist;) {
                int s = lencode.Decode(b);
                if (s < 0) return false;
                if (s < 16) {
                    lengths[i++] = uint8_t(s);
                    continue;
                }
                uint8_t v = 0;
                uint32_t rep;
                if (s == 16) {
                    if (!i) return false;
                    v = lengths[i - 1];
                    rep = 3 + b.Get(2);
                } else if (s == 17) {
                    rep = 3 + b.Get(3);
                } else {
                    rep = 11 + b.Get(7);
                }
                if (i + rep > nlen + ndist) return false;
                while (rep--) lengths[i++] = v;
            }
            Huffman lit, dist;
            lit.Build(lengths, int(nlen));
            dist.Build(lengths + nlen, int(ndist));
            if (!Codes(b, out, lit, dist)) return false;
        } else {
            return false;
        }
    }
    return true;
}

// ---- PNG: 8 bit RGB or RGBA, not interlaced, into BGRA

uint32_t Be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

bool ReadPng(const std::vector<uint8_t>& d, host::TextureImage& img) {
    if (d.size() < 8 || std::memcmp(d.data(), "\x89PNG\r\n\x1a\n", 8) != 0) return false;
    uint32_t w = 0, h = 0, channels = 0;
    std::vector<uint8_t> z;
    for (size_t at = 8; at + 12 <= d.size();) {
        uint32_t n = Be32(&d[at]);
        const uint8_t* type = &d[at + 4];
        const uint8_t* body = &d[at + 8];
        if (at + 12 + n > d.size()) return false;
        if (!std::memcmp(type, "IHDR", 4)) {
            w = Be32(body);
            h = Be32(body + 4);
            if (body[8] != 8 || body[12] != 0 || (body[9] != 2 && body[9] != 6)) return false;
            channels = body[9] == 6 ? 4 : 3;
        } else if (!std::memcmp(type, "IDAT", 4)) {
            z.insert(z.end(), body, body + n);
        }
        at += 12 + n;
    }
    if (!w || !h || w > 4096 || h > 4096 || z.size() < 2) return false;
    std::vector<uint8_t> raw;
    if (!Inflate(z.data() + 2, z.size() - 2, raw)) return false;  // past the zlib header
    const size_t stride = size_t(w) * channels;
    if (raw.size() < (stride + 1) * h) return false;
    std::vector<uint8_t> prev(stride), line(stride);
    img.w = w;
    img.h = h;
    img.bgra.resize(size_t(w) * h * 4);
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t filter = raw[y * (stride + 1)];
        std::memcpy(line.data(), &raw[y * (stride + 1) + 1], stride);
        for (size_t i = 0; i < stride; i++) {
            int a = i >= channels ? line[i - channels] : 0, b = prev[i], c = i >= channels ? prev[i - channels] : 0;
            int pred = 0;
            switch (filter) {
                case 1: pred = a; break;
                case 2: pred = b; break;
                case 3: pred = (a + b) / 2; break;
                case 4: {
                    int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
                    pred = pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                    break;
                }
                default: break;
            }
            line[i] = uint8_t(line[i] + pred);
        }
        for (uint32_t x = 0; x < w; x++) {
            const uint8_t* s = &line[x * channels];
            uint8_t* o = &img.bgra[(size_t(y) * w + x) * 4];
            o[0] = s[2];
            o[1] = s[1];
            o[2] = s[0];
            o[3] = channels == 4 ? s[3] : 255;
        }
        std::swap(prev, line);
    }
    return true;
}

std::mutex g_mutex;
bool g_listed = false;
struct Source {
    std::string name;
    std::filesystem::path path;                     // a file of the folder,
    const host::EmbeddedTexture* inside = nullptr;  // or one the program carries
    std::vector<uint8_t> Bytes() const {
        if (inside) return {inside->data, inside->data + inside->size};
        std::ifstream f(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
    }
};
struct Pack {
    std::unordered_map<uint64_t, Source> files;
    std::unordered_map<uint64_t, std::unique_ptr<host::TextureImage>> loaded;
};
Pack g_replace, g_over;

void Add(Source s) {
    const std::string& n = s.name;
    const uint64_t hash = std::strtoull(n.c_str(), nullptr, 16);
    const std::string kind = n.size() > 16 ? n.substr(16) : "";
    const bool swap = kind.starts_with(".swap");  // the menus' buttons by position: takes the place of the one by letter
    if (swap && host::ButtonsByName()) return;
    if (kind == ".png" || kind == ".swap.png") g_replace.files[hash] = std::move(s);
    else if (kind == ".over.png" || kind == ".swap.over.png") g_over.files[hash] = std::move(s);
}

void List() {
    if (g_listed) return;
    g_listed = true;
    size_t inside = 0;
    for (const host::EmbeddedTexture* e = host::kEmbeddedTextures; e->name; e++) {
        Add({e->name, {}, e});
        inside++;
    }
    size_t outside = 0;
    std::error_code ec;
    const std::filesystem::path dir = app::ExeDir() / "textures";
    std::vector<std::filesystem::path> found;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec))
        if (e.path().extension() == ".png") found.push_back(e.path());
    std::sort(found.begin(), found.end());  // <hash>.png before <hash>.swap.png, as the program's own
    for (const auto& path : found) {
        Add({path.filename().string(), path});
        outside++;
    }
    if (inside + outside)
        LOGR("textures: %zu replacements and %zu overlays (%zu in the program, %zu in %s)", g_replace.files.size(),
             g_over.files.size(), inside, outside, dir.string().c_str());
}

// under g_mutex
const host::TextureImage* Load(Pack& pack, uint64_t hash) {
    List();
    auto f = pack.files.find(hash);
    if (f == pack.files.end()) return nullptr;
    auto& slot = pack.loaded[hash];
    if (!slot) {
        auto img = std::make_unique<host::TextureImage>();
        if (ReadPng(f->second.Bytes(), *img)) {
            LOGR("textures: %s, %ux%u", f->second.name.c_str(), img->w, img->h);
            slot = std::move(img);
        } else {
            LOGE("textures: %s is not an 8 bit RGB/RGBA PNG", f->second.name.c_str());
            pack.files.erase(f);
        }
    }
    return slot.get();
}

}  // namespace

namespace host {

bool HaveTextureReplacements() {
    std::lock_guard lock(g_mutex);
    List();
    return !g_replace.files.empty() || !g_over.files.empty();
}

const TextureImage* TextureReplacement(uint64_t hash) {
    std::lock_guard lock(g_mutex);
    return Load(g_replace, hash);
}

const TextureImage* TextureOverlay(uint64_t hash) {
    std::lock_guard lock(g_mutex);
    return Load(g_over, hash);
}

}  // namespace host
