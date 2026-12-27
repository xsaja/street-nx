// The loading screens at 16:9. Their picture is 4:3 and fills the left 640 of a 1024x512 texture, the rest being its last
// column repeated. The two sides a 16:9 screen adds are made here from the picture itself, so nothing of the game has to
// be shipped: the wall goes on with the tones of the picture's edge under the grain and cracks of another part of it, and
// the white line and the blue wall under it are copied from further along, never mirrored. The picture is known by its
// shape (the repeated column, the line across it), not by a hash: every version of the disc will do. gfx_common.h (Sided)
// draws it that much wider.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "host.h"

namespace {

constexpr int kW = 1024, kH = 512, kPicture = 640, kShown = 480, kSide = 107;

struct Rgb {
    float c[3] = {};
};
Rgb Mix(const Rgb& a, const Rgb& b, float t) {
    Rgb o;
    for (int k = 0; k < 3; k++) o.c[k] = a.c[k] + (b.c[k] - a.c[k]) * t;
    return o;
}
Rgb Scale(const Rgb& a, float k) { return {{a.c[0] * k, a.c[1] * k, a.c[2] * k}}; }
float Smooth(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

struct Picture {
    std::vector<uint8_t>& px;
    const uint8_t* At(int x, int y) const { return &px[(size_t(y) * kW + x) * 4]; }
    Rgb Get(int x, int y) const {
        const uint8_t* p = At(x, y);
        return {{float(p[0]), float(p[1]), float(p[2])}};
    }
    Rgb Get(int x, float y) const {  // between two rows
        y = std::clamp(y, 0.0f, kShown - 1.001f);
        const int i = int(y);
        return Mix(Get(x, i), Get(x, i + 1), y - i);
    }
    float Light(int x, int y) const {
        const uint8_t* p = At(x, y);
        return 0.11f * p[0] + 0.59f * p[1] + 0.3f * p[2];
    }
    bool White(int x, int y) const {
        const uint8_t* p = At(x, y);
        return std::min({p[0], p[1], p[2]}) > 205;
    }
    void Set(int x, int y, const Rgb& v) {
        uint8_t* p = &px[(size_t(y) * kW + x) * 4];
        for (int k = 0; k < 3; k++) p[k] = uint8_t(std::clamp(v.c[k] + 0.5f, 0.0f, 255.0f));
        p[3] = 255;
    }
};

struct Grid {
    int w = 0, h = 0;
    std::vector<float> v;
    Grid(int width, int height) : w(width), h(height), v(size_t(width) * height) {}
    float& At(int x, int y) { return v[size_t(y) * w + x]; }
};

void BlurLine(float* p, int n, int step, int radius, std::vector<float>& sum) {
    sum.assign(size_t(n) + 1, 0);
    for (int i = 0; i < n; i++) sum[size_t(i) + 1] = sum[size_t(i)] + p[i * step];
    for (int i = 0; i < n; i++) {
        const int a = std::max(0, i - radius), b = std::min(n, i + radius + 1);
        p[i * step] = (sum[size_t(b)] - sum[size_t(a)]) / float(b - a);
    }
}

// light over the light around it: cracks and grain without the wall's own tones
Grid Relief(const Picture& p, int x0, int y0, int w, int h, int radius) {
    Grid g(w, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) g.At(x, y) = p.Light(x0 + x, y0 + y);
    Grid around = g;
    std::vector<float> sum;
    for (int y = 0; y < h; y++) BlurLine(&around.At(0, y), w, 1, radius, sum);
    for (int x = 0; x < w; x++) BlurLine(&around.At(x, 0), h, w, radius, sum);
    for (size_t i = 0; i < g.v.size(); i++) g.v[i] /= std::max(around.v[i], 8.0f);
    return g;
}

int Fold(int i, int n) {  // there and back within n
    i %= 2 * n - 2;
    return i < n ? i : 2 * n - 2 - i;
}

// a row's tones at the picture's edge, passing to those of a wider and softer strip
struct Tones {
    std::vector<Rgb> near_, far_;
    static std::vector<Rgb> Rows(const Picture& p, int x0, int x1, int limit, int radius) {
        std::vector<Rgb> rows(kShown), out(kShown);
        for (int y = 0; y < kShown; y++) {
            Rgb s;
            for (int x = x0; x < x1; x++) {
                const Rgb c = p.Get(x, std::min(y, limit));
                for (int k = 0; k < 3; k++) s.c[k] += c.c[k];
            }
            rows[size_t(y)] = Scale(s, 1.0f / float(x1 - x0));
        }
        for (int y = 0; y < kShown; y++) {
            Rgb s;
            for (int d = -radius; d <= radius; d++)
                for (int k = 0; k < 3; k++) s.c[k] += rows[size_t(std::clamp(y + d, 0, kShown - 1))].c[k];
            out[size_t(y)] = Scale(s, 1.0f / float(2 * radius + 1));
        }
        return out;
    }
    Rgb At(int y, int j) const { return Mix(near_[size_t(y)], far_[size_t(y)], Smooth(j / 45.0f)); }
};

// the white line: its row along the left, flat part, and where it leaves at the right
bool FindLine(const Picture& p, int& flat, int& right) {
    int best = 0, row = 0;
    for (int y = 320; y < 400; y++) {
        int n = 0;
        for (int x = 20; x < 250; x++) n += p.White(x, y);
        if (n > best) best = n, row = y;
    }
    if (best < 150) return false;
    float sum = 0;
    int n = 0;
    for (int y = row - 14; y <= row + 14; y++)
        for (int x = 20; x < 250; x++)
            if (p.White(x, y)) sum += float(y), n++;
    flat = int(std::lround(sum / float(n)));
    float top = 1e9f;
    for (int x = 634; x < kPicture; x++) {
        float s = 0;
        int m = 0;
        for (int y = 200; y < 300; y++)
            if (p.White(x, y)) s += float(y), m++;
        if (m) top = std::min(top, s / float(m));
    }
    right = int(std::lround(top));
    return top < 1e9f && right < flat - 40;
}

}  // namespace

namespace host {

bool MakePictureSides(TextureImage& img) {
    if (img.w != kW || img.h != kH || img.bgra.size() < size_t(kW) * kH * 4) return false;
    Picture p{img.bgra};
    for (int y = 0; y < kH; y += 8)
        for (int x = kPicture + 16; x < kW; x += 16)
            for (int k = 0; k < 3; k++)
                if (std::abs(int(p.At(x, y)[k]) - int(p.At(kPicture + 8, y)[k])) > 8) return false;
    int flat, right;
    if (!FindLine(p, flat, right)) return false;

    // the controller diagram's wall is rough all over and lends its own grain; the others take the plain blue wall under
    // the line, turned a quarter, in two pieces one over the other
    const bool rough = flat > 360;
    const int top = flat + 14, wide = 250, tall = rough ? right - 20 : kShown - top - 4;
    Grid relief = rough ? Relief(p, 0, 0, kPicture, tall, 20) : Relief(p, 4, top, wide, tall, 14);
    auto grain = [&](int j, int y, bool left) {
        if (rough) return relief.At(left ? 5 + j : 525 + j, Fold(left ? y + 97 : y + flat - right, tall));
        const int up = left ? flat - y : right - y, s = left ? 3 : 20;
        const float a = up < wide ? relief.At(std::clamp(wide - 1 - up, 0, wide - 1), Fold(j + s, tall)) : 1;
        const float b = up > wide - 45 ? relief.At(std::clamp(up - wide + 45, 0, wide - 1), Fold(j + s + 37, tall)) : 1;
        return a + (b - a) * Smooth(float(up - (wide - 42)) / 40);
    };
    const int soft = rough ? 34 : 16;
    const Tones l{Tones::Rows(p, 0, 14, kShown, 4), Tones::Rows(p, 0, 60, flat - 15, soft)};
    const Tones r{Tones::Rows(p, 624, kPicture, kShown, 4), Tones::Rows(p, 585, kPicture, right - 15, soft)};

    // the line curls down in the picture's first columns: made straight with a piece from further along
    for (int y = flat - 16; y < flat + 22; y++)
        for (int x = 0; x < 16; x++) {
            const float a = std::min(1.0f, (16 - x) / 6.0f) * std::min({1.0f, (y - flat + 16) / 5.0f, (flat + 22 - y) / 5.0f});
            p.Set(x, y, Mix(p.Get(x, y), p.Get(130 + kSide + x, y), a));
        }

    for (int y = 0; y < kShown; y++) {
        const int k = y - right;  // under the line at the right, whose wall is taller there than where it is copied from
        const float from = k < 24 ? float(flat + k) : flat + 24 + (k - 24) * float(kShown - 25 - flat) / float(kShown - 25 - right);
        for (int j = 0; j < kSide; j++) {  // j: from the picture outwards
            const float seam = Smooth((j + 1) / 15.0f);
            const Rgb below = p.Get(130 + kSide - 1 - j, y);
            Rgb c = below;
            if (y < flat - 8) {
                c = Scale(l.At(y, j), grain(j, y, true));
                if (y > flat - 16) c = Mix(c, below, (y - flat + 16) / 8.0f);
            }
            if (j < 14 && std::abs(y - flat) > 12) c = Mix(p.Get(j, y), c, seam);
            p.Set(kW - 1 - j, y, c);  // the left side at the texture's far end

            c = p.Get(60 + j, from);
            if (k < -8) {
                const Rgb wall = Scale(r.At(y, j), grain(j, y, false));
                c = k <= -16 ? wall : Mix(wall, c, (k + 16) / 8.0f);
            }
            if (j < 14 && k < -12) c = Mix(p.Get(kPicture - 1 - j, y), c, seam);
            else if (j < 30 && k > 16) c = Mix(p.Get(kPicture - 1 - j, y), c, std::max(j / 30.0f, 1 - (k - 16) / 20.0f));
            p.Set(kPicture + j, y, c);
        }
    }
    img.sides = float(kPicture + 2 * kSide) / float(kPicture);
    return true;
}

}  // namespace host
