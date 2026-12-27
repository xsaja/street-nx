// The two loading screens that name every button ("on the attack", f_LOADING_i_0006; "in defence", 0007) have lines from
// the names to an Xbox controller. The picture shows a Switch one (tools/make_pads.py): here the lines are drawn again
// for it, in the shape's own vertices, and the names change places so that no line crosses another. Both are changed in
// the movie's file, right after the game unpacks it.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <vector>

#include "core/log.h"
#include "../common/menu.h"

namespace street {
namespace {

struct P {
    float x, y;  // pixels of the 1280x720 screen
};

struct Movie {
    uint32_t size, apt, vertices, vertex_count, indices, index_count;  // the file's; places in it
    float left, top, kx, ky;  // where its 16-bit coordinates start (-24576), and pixels per hundred of them
    std::vector<std::vector<P>> lines;
    std::vector<std::initializer_list<uint32_t>> moves, by_letter;  // names that change places: see Rotate
};

constexpr uint32_t kElfData = 0x40;

// Text fields hold their name's offset: each field in the list gets the name of the next one, the last the first's.
// A name is there twice, its shadow first, 0x3C before the letters.
void Rotate(uint8_t* apt, std::initializer_list<uint32_t> fields) {
    for (uint32_t twice = 0; twice < 2; twice++) {
        const uint32_t* f = fields.begin();
        uint32_t first, next;
        std::memcpy(&first, apt + f[0] + twice * 0x3C, 4);
        for (size_t i = 0; i < fields.size(); i++) {
            if (i + 1 < fields.size()) std::memcpy(&next, apt + f[i + 1] + twice * 0x3C, 4);
            else next = first;
            std::memcpy(apt + f[i] + twice * 0x3C, &next, 4);
        }
    }
}

struct Mesh {
    std::vector<P> v;
    std::vector<uint16_t> i;

    void Strip(const std::vector<P>& s) {
        if (!i.empty()) i.push_back(i.back()), i.push_back(uint16_t(v.size()));  // triangles without area join two strips
        for (const P& p : s) i.push_back(uint16_t(v.size())), v.push_back(p);
    }

    // a line with round corners, and a dot where it ends
    void Line(const std::vector<P>& points) {
        constexpr float kHalf = 1.25f, kRound = 9, kDot = 3.6f;
        std::vector<P> path{points[0]};
        for (size_t n = 1; n + 1 < points.size(); n++) {
            const P a = points[n - 1], b = points[n], c = points[n + 1];
            const float ab = std::hypot(b.x - a.x, b.y - a.y), bc = std::hypot(c.x - b.x, c.y - b.y);
            const float r = std::min({kRound, ab / 2, bc / 2});
            const P from{b.x + (a.x - b.x) * r / ab, b.y + (a.y - b.y) * r / ab}, to{b.x + (c.x - b.x) * r / bc, b.y + (c.y - b.y) * r / bc};
            for (int k = 0; k <= 6; k++) {
                const float t = k / 6.0f, u = 1 - t;
                path.push_back({u * u * from.x + 2 * u * t * b.x + t * t * to.x, u * u * from.y + 2 * u * t * b.y + t * t * to.y});
            }
        }
        path.push_back(points.back());
        std::vector<P> strip;
        for (size_t n = 0; n < path.size(); n++) {
            const P a = path[n ? n - 1 : 0], b = path[std::min(n + 1, path.size() - 1)];
            const float len = std::max(std::hypot(b.x - a.x, b.y - a.y), 0.001f), nx = -(b.y - a.y) / len * kHalf, ny = (b.x - a.x) / len * kHalf;
            strip.push_back({path[n].x + nx, path[n].y + ny});
            strip.push_back({path[n].x - nx, path[n].y - ny});
        }
        Strip(strip);
        const P e = path.back();
        strip.clear();
        constexpr int kSides = 16;
        for (int n = 0; n <= kSides / 2; n++) {
            const float t = float(n) * 6.2831853f / kSides;
            strip.push_back({e.x + kDot * std::cos(t), e.y + kDot * std::sin(t)});
            if (n && n < kSides / 2) strip.push_back({e.x + kDot * std::cos(t), e.y - kDot * std::sin(t)});
        }
        Strip(strip);
    }
};

const std::vector<Movie>& Movies() {
    // the left side's names, from the top: pause, replay, move, taunt; + and - are at the top of the controller
    static const std::vector<P> kPause{{443, 248}, {466, 248}, {466, 231}, {684, 231}, {684, 247}},
        kReplay{{443, 291}, {490, 291}, {490, 246}, {584, 246}}, kMove{{443, 325}, {540, 325}, {540, 312}}, kTaunt{{447, 356}, {556, 356}},
        kL{{519, 178}, {548, 178}, {548, 203}}, kR{{812, 178}, {768, 178}, {768, 208}};
    static const std::vector<Movie> movies = {
        {648496, 0x100, 0x1E00 + kElfData + 0x3224, 0x8A2, 0x1E00 + kElfData + 0xB90, 0x132C, 440, 147.6f, 2.5676f, 1.8167f,
         {kPause, kReplay, kMove, kTaunt, kL, kR,
          {{706, 146}, {706, 275}},                                      // left button: the name over the controller
          {{812, 226}, {736, 226}, {736, 247}},                          // top
          {{812, 273}, {796, 273}, {780, 288}},                          // right
          {{805, 337}, {743, 337}, {739, 334}},                          // bottom
          {{685, 428}, {685, 374}}},                                     // right stick
         {{0x280, 0x640, 0x550, 0x6B8}, {0x370, 0x460}},
         {{0x370, 0x460}, {0x3E8, 0x5C8}}},
        {650416, 0x100, 0x1E00 + kElfData + 0x3524, 0x958, 0x1E00 + kElfData + 0xB90, 0x14AE, 443, 175.4f, 2.530f, 1.4768f,
         {kPause, kReplay, kMove, kTaunt, kL, kR,
          {{812, 213}, {706, 213}, {706, 275}},                          // left button
          {{812, 250}, {751, 250}, {748, 253}},                          // top
          {{812, 287}, {780, 287}},                                      // right
          {{762, 332}, {749, 332}},                                      // bottom
          {{812, 374}, {692, 374}}},                                     // right stick
         {{0x550, 0x5C8, 0x6B8, 0x640}},
         {{0x3E8, 0x2F8}, {0x370, 0x4D8}}},
    };
    return movies;
}

}  // namespace

// a file the game has just unpacked
void PadLines(uint8_t* file, uint32_t size) {
    if (size != 648496 && size != 650416) return;
    for (const Movie& m : Movies()) {
        if (m.size != size || std::memcmp(file, "BIGF", 4) || std::memcmp(file + m.apt, "Apt Data", 8)) continue;
        Mesh mesh;
        for (const auto& l : m.lines) mesh.Line(l);
        if (mesh.v.size() > m.vertex_count || mesh.i.size() > m.index_count) return;
        for (size_t n = 0; n < mesh.v.size(); n++) {
            const int16_t v[3] = {int16_t(std::lround((mesh.v[n].x - m.left) / m.kx * 100 - 24576)),
                                  int16_t(std::lround((mesh.v[n].y - m.top) / m.ky * 100 - 24576)), 0};
            std::memcpy(file + m.vertices + n * 6, v, 6);
        }
        mesh.i.resize(m.index_count, mesh.i.back());
        std::memcpy(file + m.indices, mesh.i.data(), m.index_count * 2);
        for (const auto& f : m.moves) Rotate(file + m.apt, f);
        if (menu::ByLetter())
            for (const auto& f : m.by_letter) Rotate(file + m.apt, f);
        LOGR("loading screen: the lines go to the Switch controller's buttons");
        return;
    }
}

}  // namespace street
