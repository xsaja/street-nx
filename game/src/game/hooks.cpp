// Hooks for default.xbe. A strong definition replaces the recompiled function at that address, for example:
//
// #include "xdk/hle.h"
//
// X86_EXTERN_FUNC(__imp__sub_00012345);
// X86_FUNC(sub_00012345) {
//     __imp__sub_00012345(ctx, base);  // the original
// }
//
// (2026-10-26: a verbose-only hook on sub_002DAA60, the game's pool free-size walk, found the Switch's oversized
// NtReadFile; see CLAUDE.md and the git history for it.)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string_view>
#include <thread>

#include "../common/menu.h"
#include "core/input.h"
#include "core/log.h"
#include "kernel/kernel.h"

namespace {

// EA's sound engine guards itself with a counter: enter by incrementing it and going on only when it is 1, else
// decrement and give up; leave by decrementing it (17 inline decs in 0x220000-0x223443, [[hook]] SoundGuardLeave).
constexpr uint32_t kSoundGuard = 0x2FC184;
constexpr uint32_t kSoundReady = 0x2FC1A8;  // byte, set by the engine's init (0x2206CA)

}  // namespace

// FIFA Street 0x22004B, the guard's enter. The Xbox had one core: nobody else could read the counter between the inc
// and the compare. On the Switch's cores two threads both read 0 and both went in, and the title thread set a sound
// channel's volume while the time critical audio thread was still making the channel's voice: 0x220C48 called
// through a null object (seen in Ryujinx, at 9 s, whenever a thread was held back). Here entering is one compare and
// swap from 0 to 1. A caller that finds it taken waits up to 2 ms for it: on the Xbox the audio thread, of higher
// priority, had always finished by then. Past that it gives up, as the original did.
X86_FUNC(sub_0022004B) {
    auto* count = static_cast<uint32_t*>(kernel::HostPtr(kSoundGuard));
    uint32_t ok = 0;
    if (*static_cast<volatile uint8_t*>(kernel::HostPtr(kSoundReady))) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(2);
        for (;;) {
            uint32_t free = 0;
            if (__atomic_compare_exchange_n(count, &free, 1u, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
                ok = 1;
                break;
            }
            if (std::chrono::steady_clock::now() >= until) {
                LOG_FIRST(8, "sound guard: still taken after 2 ms, the caller skips its work (as on the Xbox)");
                break;
            }
            std::this_thread::yield();
        }
    }
    kernel::Return(ctx, ok, 0);
}

// before each dec that leaves the guard: what the section wrote is seen by the next thread to enter
void SoundGuardLeave(X86Context& ctx, uint8_t* base) {
    (void)ctx;
    (void)base;
    __atomic_thread_fence(__ATOMIC_RELEASE);
}

// The 720p mode's sides. The game keeps its HUD and menus at 4:3 in the middle of the 16:9 screen, so a panel drawn to run
// off the side of a 4:3 TV stops short of the screen's with a cut edge. Those panels are continued up to the side here.
namespace {

constexpr uint32_t kGame = 0x2ECDF8;  // the game object: +0xB4 width, +0xB8 height, +0x2DAC wide, +0x2DAD anamorphic

bool HasSides(uint8_t* base) {
    const uint32_t game = X86_MEM32(kGame);
    return game && X86_MEM8(game + 0x2DAC) && !X86_MEM8(game + 0x2DAD) && X86_MEM32(game + 0xB4) * 3 > X86_MEM32(game + 0xB8) * 4;
}

// The song notice, a panel of about 430 by 120 at the left side. Stretched, its grain turned into streaks, so the side gets
// the panel at its own size: mirrored under the title's box; over that, the same grain turned upside down, into which the
// little there is left of the box fades. Quad and uvs as below; the texture is 256x64, the box above its row 25.
bool ContinueNotice(uint8_t* base, uint32_t q, float px) {
    constexpr uint32_t kQuadSize = 0xA4;
    constexpr float kBox = 25.0f / 64, kFade = 16.0f / 256;
    const float x0 = X86_MEMF32(q + 0x14), x1 = X86_MEMF32(q + 0x24), y0 = X86_MEMF32(q + 0x18), y1 = X86_MEMF32(q + 0x38);
    const float u0 = X86_MEMF32(q + 0x54), u1 = X86_MEMF32(q + 0x64), v0 = X86_MEMF32(q + 0x58), v1 = X86_MEMF32(q + 0x78);
    if (x1 - x0 < 240 * px || x1 - x0 > 500 * px || u1 <= u0 || v1 <= v0 || v0 > 0.1f || v1 < 0.7f || v1 > 1.01f) return false;
    const float per = (u1 - u0) / (x1 - x0), box = y0 + (y1 - y0) * (kBox - v0) / (v1 - v0);
    const float fade = std::min(kFade / per, x0);
    struct Piece { float from, top, bottom, v_top, v_bottom; } pieces[3] = {
        {0, box, y1, kBox, v1}, {0, y0, box, 2 * kBox - v0, kBox}, {x0 - fade, y0, box, v0, kBox}};
    for (uint32_t i = 0; i < 3; i++) {
        const Piece& p = pieces[i];
        const uint32_t d = q + (i + 1) * kQuadSize;
        std::memcpy(base + d, base + q, kQuadSize);
        for (uint32_t c = 0; c < 4; c++) {
            const bool right = c & 1, bottom = c & 2;
            const float x = right ? x0 : p.from;
            X86_MEMF32(d + 0x14 + c * 16) = x;
            X86_MEMF32(d + 0x18 + c * 16) = bottom ? p.bottom : p.top;
            X86_MEMF32(d + 0x54 + c * 16) = u0 + (x0 - x) * per;
            X86_MEMF32(d + 0x58 + c * 16) = bottom ? p.v_bottom : p.v_top;
            if (i == 2 && !right) X86_MEM32(d + 4 + c * 4) &= 0x00FFFFFF;
        }
    }
    return true;
}

// The match HUD and the song notice: a list of quads of 0xA4 bytes, +4 four colors, +0x14 four positions and +0x54 four
// uvs (16 bytes apart; top left, top right, bottom left, bottom right). The quad's flat end, mirrored, fills the side.
void ContinueQuad(uint8_t* base, uint32_t list, uint32_t count_at, uint32_t limit_at, uint32_t quads_at, uint32_t before) {
    constexpr uint32_t kQuadSize = 0xA4;
    if (!HasSides(base) || X86_MEM32(list + count_at) != before + 1) return;
    if (int32_t(before + 1) >= int32_t(X86_MEM32(list + limit_at))) return;
    const uint32_t game = X86_MEM32(kGame);
    const float width = float(X86_MEM32(game + 0xB4)), px = float(X86_MEM32(game + 0xB8)) / 720;
    const float side = (width - 960 * px) / 2;
    const uint32_t q = X86_MEM32(list + quads_at) + before * kQuadSize, d = q + kQuadSize;
    const float x0 = X86_MEMF32(q + 0x14), x1 = X86_MEMF32(q + 0x24);
    if (x1 - x0 < 1) return;
    const bool left = x0 > side - 2 * px && x0 < side + 20 * px, right = x1 < width - side + 2 * px && x1 > width - side - 20 * px;
    if (left == right) return;
    if (left && x0 < side + 10 * px && int32_t(before + 3) < int32_t(X86_MEM32(list + limit_at)) && ContinueNotice(base, q, px)) {
        X86_MEM32(list + count_at) = before + 4;
        return;
    }
    const float edge = left ? x0 : x1;
    // how much of the piece is flat: the HUD's banners start 16 pixels in, the song notice at the side itself
    const float flat = std::min((std::abs(edge - (left ? side : width - side)) > 10 * px ? 90 : 22) * px, x1 - x0) / (x1 - x0);
    std::memcpy(base + d, base + q, kQuadSize);
    for (uint32_t row = 0; row < 2; row++) {
        const uint32_t l = row * 2, r = l + 1, near_ = left ? l : r, far_ = left ? r : l;  // the edge's corner, and across
        const uint32_t in = left ? r : l, out = left ? l : r;                              // of the new quad
        X86_MEMF32(d + 0x14 + in * 16) = edge;
        X86_MEMF32(d + 0x14 + out * 16) = left ? 0 : width;
        for (uint32_t c = 0; c < 8; c += 4) {
            const float a = X86_MEMF32(q + 0x54 + near_ * 16 + c), b = X86_MEMF32(q + 0x54 + far_ * 16 + c);
            X86_MEMF32(d + 0x54 + in * 16 + c) = a;
            X86_MEMF32(d + 0x54 + out * 16 + c) = a + (b - a) * flat;
        }
    }
    X86_MEM32(list + count_at) = before + 2;
}

}  // namespace

namespace street {
void PadLines(uint8_t* file, uint32_t size);  // pad_lines.cpp
}

// unpack(from, to): the menus' movies come this way, each as one file
X86_EXTERN_FUNC(__imp__sub_0016F774);
X86_FUNC(sub_0016F774) {
    const uint32_t from = X86_MEM32(ctx.esp + 4), to = X86_MEM32(ctx.esp + 8);
    const bool plain = X86_MEM8(from) == 0x10 && X86_MEM8(from + 1) == 0xFB;
    const uint32_t size = plain ? X86_MEM8(from + 2) << 16 | X86_MEM8(from + 3) << 8 | X86_MEM8(from + 4) : 0;
    __imp__sub_0016F774(ctx, base);
    if (size) street::PadLines(base + to, size);
}

// A menu's movie is loaded, by its name: which screen comes. Select Sides is where a second player joins; the loading
// screen starts a match and the main menu ends it.
X86_EXTERN_FUNC(__imp__sub_000A2BB0);
X86_FUNC(sub_000A2BB0) {
    const std::string_view name = reinterpret_cast<const char*>(base + X86_MEM32(ctx.esp + 4));
    static bool match = false;
    const auto is = [&](std::string_view s) { return name.substr(0, s.size()) == s; };
    if (is("f_LOADING") || is("f_INGAME")) match = true;
    else if (is("f_MAIN") || is("f_BOOT")) match = false;
    const bool sides = !match && name == "f_GAME_i_0100";
#ifdef __SWITCH__
    input::SetMatch(match);
    if (sides && menu::g_controller_screen) input::AskControllers();
#else
    if (sides) LOGR("input: Select Sides, where the console's controller screen opens");
#endif
    __imp__sub_000A2BB0(ctx, base);
}

// A controller's table of the game's actions, being filled: 16 bytes each from +0x3CC, the first two words its buttons
// (3 A, 4 B, 5 X, 6 Y, 7 the left trigger). The controller is read by position, so in a match the Switch's A shoots, as
// the Xbox's B. The menus have actions of their own, 1 to 4 (in the pause too), as have the goals' replays, 68 to rewind
// and 118 to skip, and the main menu's hold for the cheats, 164: these go by letter, the Switch's A being their A.
X86_EXTERN_FUNC(__imp__sub_000DA100);
X86_FUNC(sub_000DA100) {
    const uint32_t pad = ctx.ecx;
    __imp__sub_000DA100(ctx, base);
    if (!menu::ByLetter()) return;
    for (const uint32_t action : {1, 2, 3, 4, 68, 118, 164})
        for (uint32_t word = 0; word < 4; word += 2) {
            const uint32_t at = pad + 0x3CC + action * 16 + word;
            const uint16_t button = X86_MEM16(at);
            if (button >= 3 && button <= 6) X86_MEM16(at) = uint16_t(((button - 3) ^ 1) + 3);
        }
}

// The FIFA licence and the title at the start: sub_000A7B80 holds each on the screen until its 4 seconds are over (the
// argument), from the tick at 0x2E2764, 60 a second, and reads no controller. It runs the game's timed work once a tick
// (sub_00166ACF, the sound's too), so it stays in charge, and a button pressed there ends the wait by moving that tick
// back. It ends at the release: the game's next screen does not see the press.
namespace {

constexpr uint32_t kStillStart = 0x2E2764;
thread_local bool g_still = false;  // the title thread, in that wait
bool g_still_free = false;  // no button down since it began: what skipped the video does not skip this too
bool g_still_down = false;  // pressed since then, not yet released

bool AnyButton() {
    for (int port = 0; port < 4; port++) {
        const input::Pad p = input::Poll(port);
        if (!p.connected) continue;
        if (p.buttons & 0x0010) return true;  // Start
        for (int i = 0; i < 4; i++)
            if (p.analog[i] > 30) return true;  // A B X Y
    }
    return false;
}

}  // namespace

X86_EXTERN_FUNC(__imp__sub_000A7B80);
X86_FUNC(sub_000A7B80) {
    g_still = true;
    g_still_free = g_still_down = false;
    __imp__sub_000A7B80(ctx, base);
    g_still = false;
}

X86_EXTERN_FUNC(__imp__sub_00166ACF);
X86_FUNC(sub_00166ACF) {
    if (g_still) {
        const bool down = AnyButton();
        if (!down && g_still_down) X86_MEM32(kStillStart) -= 60 * 60;
        g_still_down = down && g_still_free;
        if (!down) g_still_free = true;
    }
    __imp__sub_00166ACF(ctx, base);
}

X86_EXTERN_FUNC(__imp__sub_001316F0);
X86_FUNC(sub_001316F0) {
    const uint32_t list = ctx.ecx;
    const bool second = X86_MEM8(ctx.esp + 0x24) != 0, turned = X86_MEMF32(ctx.esp + 0x28) != 0;
    const uint32_t count_at = second ? 0x170 : 0x16C, before = X86_MEM32(list + count_at);
    __imp__sub_001316F0(ctx, base);
    if (!turned) ContinueQuad(base, list, count_at, second ? 0x154 : 0x150, second ? 0x18C : 0x188, before);
}

X86_EXTERN_FUNC(sub_00104D10);  // (text, font, float* left, float* width)

namespace {

// of a text widget, in units of 640x480
float TextWidth(X86Context& ctx, uint8_t* base, uint32_t widget) {
    const uint32_t text = X86_MEM32(widget + 0x78), fonts = X86_MEM32(0x2E2760);
    if (!text || !X86_MEM16(text) || !fonts) return 0;
    const X86Context before = ctx;
    const uint32_t out = ctx.esp - 0x20;
    ctx.esp = out - 0x14;
    X86_MEM32(ctx.esp) = 0;  // the return address
    X86_MEM32(ctx.esp + 4) = text, X86_MEM32(ctx.esp + 8) = X86_MEM32(fonts + X86_MEM32(widget + 0x80) * 4 + 0x11EC8);
    X86_MEM32(ctx.esp + 12) = out, X86_MEM32(ctx.esp + 16) = out + 4;
    sub_00104D10(ctx, base);
    ctx = before;
    return X86_MEMF32(out + 4);
}

}  // namespace

// A group of widgets being drawn. The song notice is one of them, a panel and three lines of text in a corner that a TV of
// 2005 showed large: here it is drawn a quarter larger, and higher, off the row of buttons that the menus have below it.
X86_EXTERN_FUNC(__imp__sub_000FC2B0);
X86_FUNC(sub_000FC2B0) {
    constexpr uint32_t kScreen = 0x2E420C, kPanel = 0x28FD68, kText = 0x28DFB8;  // an object: +0x70, +0x74
                                                                                  // pixels per unit of 640x480; classes
    constexpr float kLarger = 1.25f, kLargerText = 1.3f;
    constexpr int kTop = 394, kNewTop = 336;
    const uint32_t group = ctx.ecx, screen = X86_MEM32(kScreen), first = X86_MEM32(group + 0x78);
    const bool notice = screen && first && X86_MEM32(group + 0x2C) == uint32_t(kTop) << 16 && X86_MEM32(group + 0x34) == 0x00400101 &&
                        X86_MEM32(first) == kPanel && HasSides(base);
    if (!notice) {
        __imp__sub_000FC2B0(ctx, base);
        return;
    }
    const float x = X86_MEMF32(screen + 0x70), y = X86_MEMF32(screen + 0x74);
    const auto change = [&](int by, bool larger) {
        for (uint32_t w = first; w; w = X86_MEM32(w + 0xC)) {
            X86_MEM16(w + 0x2E) = uint16_t(X86_MEM16(w + 0x2E) + by);
            if (X86_MEM32(w) != kText) continue;
            // the size of the letters is each text's own, and grows from the text's middle: moved, it starts where it did
            X86_MEMF32(w + 0x4C) = larger ? kLargerText : 1;
            const int side = int(TextWidth(ctx, base, w) * (kLargerText - 1) / 2 / kLarger + 0.5f);
            X86_MEM16(w + 0x2C) = uint16_t(X86_MEM16(w + 0x2C) + (larger ? side : -side));
        }
    };
    constexpr int kUp = kTop - int(kNewTop / kLarger + 0.5f);
    X86_MEMF32(screen + 0x70) = x * kLarger, X86_MEMF32(screen + 0x74) = y * kLarger;
    change(-kUp, true);
    __imp__sub_000FC2B0(ctx, base);
    change(kUp, false);
    X86_MEMF32(screen + 0x70) = x, X86_MEMF32(screen + 0x74) = y;
}

X86_EXTERN_FUNC(__imp__sub_000A62A0);
X86_EXTERN_FUNC(sub_00253D20);  // D3DDevice_SetScissors(count, exclusive, rects)

namespace {

constexpr uint32_t kShapeMatrix = 0x2DE310;  // the shape being drawn: 4x4, x scale at +0, y scale at +0x14, position at +0x30

void SetScissor(X86Context& ctx, uint8_t* base, int x0, int x1, int y0, int y1) {
    const uint32_t esp = ctx.esp;
    const uint32_t rect = esp - 0x20;
    X86_MEM32(rect) = x0, X86_MEM32(rect + 4) = y0, X86_MEM32(rect + 8) = x1, X86_MEM32(rect + 12) = y1;
    ctx.esp = rect - 16;
    X86_MEM32(ctx.esp) = 0;  // the return address
    X86_MEM32(ctx.esp + 4) = x1 > x0, X86_MEM32(ctx.esp + 8) = 0, X86_MEM32(ctx.esp + 12) = rect;
    sub_00253D20(ctx, base);
    ctx.esp = esp;
}

// The headers' brushed lines, by the bounds of their shape. A stretched column of them shows: a level line lost its brush
// strokes and a slanted one went on level. They are continued with a copy of themselves, moved along the line.
struct Line {
    float x0, y0, x1, y1;             // the shape's bounds
    // none: the line leaves by the top of the screen, short of the side; falling: slanted, but down to the left; plain: no
    // line on this side, stretched as any other shape
    enum { kNone, kLevel, kSlanted, kFalling, kBar, kPlain } left, right;
    float top, bottom;                // the rows of a level line
    float slope;                      // of a slanted one
    float edge = 0, edge_top = 0, edge_bottom = 0;  // a black bar inside the shape that ends short of the side: where, and its rows
    float step = 36;                  // how much of a slanted one is copied each time
    float end = 0;                    // where a slanted one ends, if the shape goes on past it
    float inset = 8;                  // the frayed bit of a slanted one that its copies cover, at the left
    bool mirrored = false;            // only when it is drawn mirrored; left and right are the screen's
};
constexpr Line kLines[] = {
    // front end
    {-54.25f, -35.05f, 639.0f, 160.0f, Line::kNone, Line::kSlanted, 0, 0, 1.05f},
    {-9.05f, -3.05f, 636.95f, 218.0f, Line::kNone, Line::kNone, 0, 0, 0},
    {-0.65f, -5.65f, 639.75f, 103.55f, Line::kNone, Line::kLevel, 86, 101, 0},
    {0.0f, -2.7f, 485.0f, 97.05f, Line::kLevel, Line::kNone, 76, 88, 0},
    {-6.0f, -4.0f, 485.0f, 97.0f, Line::kLevel, Line::kNone, 75, 88, 0},
    {0.0f, -2.0f, 640.0f, 105.0f, Line::kLevel, Line::kNone, 84, 98, 0},
    {-11.0f, -5.2f, 635.0f, 105.0f, Line::kNone, Line::kLevel, 89, 103, 0},
    {0.0f, -12.0f, 640.0f, 100.0f, Line::kNone, Line::kLevel, 80, 95, 0},
    {0.0f, -6.0f, 650.0f, 106.0f, Line::kNone, Line::kLevel, 87, 100, 0, 637.4f, 39.5f, 86.7f},
    {-3.0f, -2.0f, 640.0f, 116.0f, Line::kNone, Line::kLevel, 91, 105, 0},
    {-6.0f, -3.0f, 485.0f, 102.0f, Line::kLevel, Line::kNone, 80, 93, 0},
    {-320.0f, -56.0f, 320.0f, 56.0f, Line::kNone, Line::kLevel, 36, 56, 0},  // the trophies
    {-180.0f, -9.0f, 180.0f, 9.0f, Line::kLevel, Line::kLevel, -9, 9, 0},  // on its own, 3 short of the side
    {-147.85f, -28.45f, 147.9f, 28.5f, Line::kNone, Line::kBar, 0, 0, 0, 135.3f, -28.45f, 28.5f},
    {-38.0f, -36.5f, 38.0f, 36.5f, Line::kFalling, Line::kSlanted, 0, 0, 1.0f},  // a corner of the frame
    {-22.5f, -22.5f, 22.5f, 22.5f, Line::kNone, Line::kPlain, 0, 0, 0},          // the step of the team menus: see kStep
    {-248.7f, -188.5f, 270.3f, 91.6f, Line::kNone, Line::kSlanted, 0, 0, 1.0f, 0, 0, 0, 8, 248},  // under the languages' photograph
    {-1.9f, 401.25f, 638.35f, 478.35f, Line::kNone, Line::kPlain, 0, 0, 0},      // the foot of the match rules
    {-320.1f, -38.65f, 320.35f, 38.95f, Line::kNone, Line::kPlain, 0, 0, 0},
    {-56.5f, -53.5f, 56.5f, 53.5f, Line::kNone, Line::kSlanted, 0, 0, 1.0f, 0, 0, 0, 36, 0, 8, true},  // the controls' line
    // pause menus and the end of a match
    {-21.95f, 1.45f, 724.6f, 480.8f, Line::kSlanted, Line::kNone, 0, 0, 1.04f, 0, 0, 0, 36, 0, 0},  // the light over the line
    {-10.95f, -36.45f, 667.0f, 480.96f, Line::kNone, Line::kNone, 0, 0, 0},
    {-11.2f, -79.0f, 483.05f, 127.0f, Line::kNone, Line::kNone, 0, 0, 0},
    {-12.5f, 1.45f, 521.5f, 296.05f, Line::kSlanted, Line::kNone, 0, 0, 1.04f},
    {-444.45f, -199.30f, 198.60f, 227.80f, Line::kNone, Line::kNone, 0, 0, 0},
    {-452.95f, -253.0f, -10.95f, -47.0f, Line::kSlanted, Line::kNone, 0, 0, 1.04f},
};

const Line* FindLine(uint8_t* base, uint32_t shape) {
    const float x0 = X86_MEMF32(shape + 0x6C), y0 = X86_MEMF32(shape + 0x70), x1 = X86_MEMF32(shape + 0x7C), y1 = X86_MEMF32(shape + 0x80);
    for (const Line& l : kLines)
        if (std::abs(l.x0 - x0) < 0.1f && std::abs(l.y0 - y0) < 0.1f && std::abs(l.x1 - x1) < 0.1f && std::abs(l.y1 - y1) < 0.1f) return &l;
    return nullptr;
}

// a shape's edge must rest for a frame first: a panel that slides in would flash while it crosses the band looked at
bool AtRest(uint32_t shape, float x, float y, float scale) {
    struct Seen { uint32_t shape; int row; float x; };
    static Seen seen[1024];
    static uint32_t next = 0;
    const int row = int(y) * 2 + (scale < 0);
    const uint32_t slot = shape / 4 * 31 + uint32_t(row) * 7;
    for (uint32_t i = 0; i < 8; i++) {
        Seen& s = seen[(slot + i) % 1024];
        if (s.shape != shape || s.row != row) continue;
        const bool rest = std::abs(s.x - x) < 0.01f;
        s.x = x;
        return rest;
    }
    seen[(slot + next++ % 8) % 1024] = {shape, row, x};
    return false;
}

// The venue screen's frame: the corner of kLines, turned a quarter, whose line goes down to the right and stops at the
// side of 4:3. Copies of it go on to the screen's.
void ContinueCorner(X86Context& ctx, uint8_t* base, const X86Context& before, uint32_t shape, float x, float y) {
    if (std::abs(X86_MEMF32(shape + 0x6C) + 38) > 0.1f || std::abs(X86_MEMF32(shape + 0x70) + 36.5f) > 0.1f) return;
    const float across = X86_MEMF32(kShapeMatrix + 0x10), x1 = x + std::abs(across) * 36.5f;
    if (std::abs(X86_MEMF32(kShapeMatrix)) > 0.01f || X86_MEMF32(kShapeMatrix + 4) > -0.9f || across < 0.9f || x1 < 742 || x1 > 756) return;
    if (!AtRest(shape, x, y, 1)) return;
    constexpr float kMovie = 854, kStep = 30, kSlope = 0.95f, kFrayed = 10;
    const uint32_t game = X86_MEM32(kGame);
    const int width = int(X86_MEM32(game + 0xB4)), height = int(X86_MEM32(game + 0xB8));
    const X86Context after = ctx;
    const float radius = X86_MEMF32(shape + 0x98);
    X86_MEMF32(shape + 0x98) = 1e9f;
    for (float move = kStep; x1 - kFrayed + move - kStep < kMovie; move += kStep) {
        const auto at = [&](float v) { return std::clamp(int(std::lround(v * float(width) / kMovie)), 0, width); };
        const int l = at(x1 - kFrayed + move - kStep), r = at(x1 - kFrayed + move);
        if (l >= r) break;
        ctx = before;
        X86_MEMF32(kShapeMatrix + 0x30) = x + move;
        X86_MEMF32(kShapeMatrix + 0x34) = y + move * kSlope;
        SetScissor(ctx, base, l, r, 0, height);
        __imp__sub_000A62A0(ctx, base);
    }
    X86_MEMF32(shape + 0x98) = radius;
    X86_MEMF32(kShapeMatrix + 0x30) = x;
    X86_MEMF32(kShapeMatrix + 0x34) = y;
    SetScissor(ctx, base, 0, 0, 0, 0);
    ctx = after;
}

}  // namespace

// The menus are Flash movies of 854x480, their panels drawn for the 640 in the middle. A shape that ends there is drawn
// again with its last column stretched over the side, clipped to it: what it had at the edge goes on level. Lines: see kLines.
X86_FUNC(sub_000A62A0) {
    const uint32_t shape = X86_MEM32(ctx.esp + 4), mask = X86_MEM32(ctx.esp + 8);
    const float scale = X86_MEMF32(kShapeMatrix), x = X86_MEMF32(kShapeMatrix + 0x30), y = X86_MEMF32(kShapeMatrix + 0x34);
    const bool turned = X86_MEMF32(kShapeMatrix + 4) != 0 || X86_MEMF32(kShapeMatrix + 0x10) != 0;
    const X86Context before = ctx;
    __imp__sub_000A62A0(ctx, base);
    if (turned && !mask && HasSides(base)) ContinueCorner(ctx, base, before, shape, x, y);
    if (mask || turned || scale == 0 || !HasSides(base)) return;

    constexpr float kMovie = 854, kLeft = 107, kRight = 747;
    const float a = x + scale * X86_MEMF32(shape + 0x6C), b = x + scale * X86_MEMF32(shape + 0x7C);
    const float x0 = std::min(a, b);
    float x1 = std::max(a, b);
    // on the right some panels end up to 6 short of the side; so do name bars with a pointed end, which are narrower
    const Line* line = FindLine(base, shape);
    if (line && line->mirrored != (scale < 0)) line = nullptr;
    if (line && line->end) x1 = x + scale * line->end;
    // the team menus' brushed line comes down a step at the left and leaves level: drawn again there, lower
    static std::chrono::steady_clock::time_point stepped{};
    const auto now = std::chrono::steady_clock::now();
    if (line && line->x0 == -22.5f && std::abs(x0 - kLeft) < 2) stepped = now;
    const bool step = line && line->x0 == -180.0f && x0 > 138 && x0 < 146 && now - stepped < std::chrono::milliseconds(100);
    const bool left = x0 > kLeft - (line ? 24 : 14) && x0 < kLeft + (line ? 4 : 0.6f) && !(line && line->left == Line::kNone);
    const bool right = !(line && line->right == Line::kNone) && x1 > kRight - (x1 - x0 > 400 ? 6 : 4.9f) && x1 < kRight + (line ? 14 : 12);
    if ((!left && !right && !step) || !AtRest(shape, x, y, scale)) return;

    const uint32_t game = X86_MEM32(kGame);
    const float width = float(X86_MEM32(game + 0xB4)), px = width / kMovie;
    const X86Context after = ctx;
    const float radius = X86_MEMF32(shape + 0x98);
    X86_MEMF32(shape + 0x98) = 1e9f;  // its bounding sphere, or the stretched one could be culled
    constexpr float kColumn = 0.25f;
    // the frame's thin line leaves by the bottom of the screen: its last bit is not to go on along it
    const float tall = X86_MEMF32(kShapeMatrix + 0x14), low = y + tall * X86_MEMF32(shape + 0x80);
    const float floor = low > 480.3f && low < 481.4f ? 478 : kMovie;
    const int height = int(X86_MEM32(game + 0xB8));
    const auto at = [&](float v) { return int(std::lround(v * px)); };
    const auto redraw = [&](float from, float to, float top, float bottom) {
        const int l = std::max(at(from), 0), r = std::min(at(to), int(width));
        if (l >= r) return;
        SetScissor(ctx, base, l, r, std::max(at(top), 0), std::min(at(bottom), height));
        __imp__sub_000A62A0(ctx, base);
    };
    if (step) {
        constexpr float kStep = 26, kMove = 150;
        ctx = before;
        X86_MEMF32(kShapeMatrix + 0x30) = x - kMove;
        X86_MEMF32(kShapeMatrix + 0x34) = y + kStep;
        redraw(0, kLeft + 1, 0, kMovie);
        X86_MEMF32(kShapeMatrix + 0x34) = y;
    }
    for (int i = 0; i < 2; i++) {
        if (i ? !right : !left) continue;
        ctx = before;
        const auto kind = line ? (i ? line->right : line->left) : Line::kNone;
        if (i && line && line->edge) {
            const float end = x + scale * line->edge, k = (kMovie - end) / kColumn;
            X86_MEMF32(kShapeMatrix) = scale * k;
            X86_MEMF32(kShapeMatrix + 0x30) = end + (x - (end - 2)) * k;
            redraw(end, kMovie, y + tall * line->edge_top, y + tall * line->edge_bottom);
            X86_MEMF32(kShapeMatrix) = scale;
            ctx = before;
            if (kind == Line::kBar) continue;
        }
        if (kind == Line::kLevel) {
            // over the line's own frayed end too, and from further in than that and the side are wide together
            constexpr float kFrayed = 10, kMove = 125;
            X86_MEMF32(kShapeMatrix + 0x30) = x + (i ? kMove : -kMove);
            const float top = y + tall * line->top, bottom = y + tall * line->bottom;
            redraw(i ? x1 - kFrayed : 0, i ? kMovie : x0 + kFrayed, std::min(top, bottom), std::max(top, bottom));
            continue;
        }
        if (kind == Line::kSlanted || kind == Line::kFalling) {
            const float slope = kind == Line::kFalling ? -line->slope : line->slope;
            for (int n = 1; (n - 1) * line->step < kLeft + 8; n++) {
                ctx = before;
                const float move = n * (i ? line->step : -line->step), end = (i ? x1 - 2 : x0 + line->inset) + move;
                X86_MEMF32(kShapeMatrix + 0x30) = x + move;
                X86_MEMF32(kShapeMatrix + 0x34) = y + move * slope;
                redraw(i ? end - line->step : end, i ? end : end + line->step, 0, kMovie);
            }
            X86_MEMF32(kShapeMatrix + 0x34) = y;
            continue;
        }
        const float from = i ? std::min(x1, kRight) - 0.4f - kColumn : std::max(x0, kLeft) + 0.4f;
        const float to = i ? x1 : 0, k = (i ? kMovie - x1 : x0) / kColumn;
        X86_MEMF32(kShapeMatrix) = scale * k;
        X86_MEMF32(kShapeMatrix + 0x30) = to + (x - from) * k;
        redraw(i ? x1 : 0, i ? kMovie : x0, 0, i || low > 484 ? floor : std::min(floor, low > 480.3f ? 478.0f : kMovie));
        X86_MEMF32(kShapeMatrix) = scale;
    }
    X86_MEMF32(shape + 0x98) = radius;
    X86_MEMF32(kShapeMatrix) = scale;
    X86_MEMF32(kShapeMatrix + 0x30) = x;
    SetScissor(ctx, base, 0, 0, 0, 0);
    ctx = after;
}
