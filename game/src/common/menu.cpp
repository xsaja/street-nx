#include "menu.h"

#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>

#include "core/input.h"
#include "core/log.h"
#include "settings_file.h"

namespace menu {

bool g_show_fps = false;
uint16_t g_buttons = 0xA0;  // back (-) 0x20, right thumb 0x80

namespace {

using Clock = std::chrono::steady_clock;

Host g_host;
std::atomic<bool> g_open{false};
std::atomic<int> g_port{0};         // the pad that opened it moves in it
std::atomic<int64_t> g_drawn_ms{0};  // the last frame it was drawn (or opened) in
std::atomic<bool> g_wait_release[4];
std::atomic<uint32_t> g_nav{0};      // what that pad holds down (Nav)
std::atomic<int64_t> g_polled_ms{0};  // when it was last read

// render thread only
int g_tab = 0, g_row = 0;
std::map<std::string, std::string> g_changed;  // key, literal: not yet in the file
bool g_restart = false;                          // one of them waits for the next start

constexpr int kTabs = 2;

enum Nav : uint32_t { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kOk = 16, kBack = 32, kL = 64, kR = 128 };

int64_t NowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

const char* T(const Text& t) { return g_host.spanish ? t.es : t.en; }

void SaveChanges() {
    if (g_changed.empty()) return;
    std::string text;
    {
        std::ifstream f(g_host.file, std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    }
    // a whole new file, then the swap: a power cut leaves one of the two
    const std::string fresh = g_host.file + ".new";
    bool ok;
    {
        std::ofstream f(fresh, std::ios::binary);
        f << settings_file::WithValues(text, g_changed);
        f.close();
        ok = !f.fail();
    }
    if (ok) {
        std::remove(g_host.file.c_str());  // the SD card's rename does not replace
        ok = !std::rename(fresh.c_str(), g_host.file.c_str());
    }
    for (const auto& [key, value] : g_changed)
        LOGR("menu: %s = %s%s", key.c_str(), value.c_str(), ok ? "" : " (the settings file cannot be written)");
    g_changed.clear();
}

// the choice the setting is at, -1 for a value typed in the file that is none of them
int At(const Setting& s, const std::string& now) {
    for (size_t i = 0; i < s.choices.size(); i++)
        if (s.choices[i].value == now) return int(i);
    return -1;
}

void Step(const Setting& s, int by) {
    const std::string now = s.get();
    const int n = int(s.choices.size());
    int i = At(s, now);
    if (i >= 0) {
        i = std::clamp(i + by, 0, n - 1);
    } else {  // to the nearest on that side
        const double v = std::atof(now.c_str());
        i = by > 0 ? n - 1 : 0;
        for (int k = 0; k < n; k++) {
            const double c = std::atof(s.choices[k].value.c_str());
            if (by > 0 && c > v) { i = k; break; }
            if (by < 0 && c < v) i = k;
        }
    }
    if (s.choices[i].value == now) return;
    s.set(s.choices[i].value);
    g_changed[s.key] = s.choices[i].value;
    LOGR("menu: %s set to %s", s.key, s.choices[i].value.c_str());  // places the perf lines that follow
    g_restart |= s.restart;
}

// ---- drawing: everything in 720p units from the top left, scaled to the screen

constexpr ImU32 kPanel = IM_COL32(14, 12, 16, 236), kLine = IM_COL32(255, 255, 255, 34),
                kText = IM_COL32(240, 238, 236, 255), kDim = IM_COL32(170, 165, 162, 255),
                kAccent = IM_COL32(226, 62, 40, 255), kChosen = IM_COL32(226, 62, 40, 60),
                kGood = IM_COL32(120, 210, 120, 255);

struct Pen {
    ImDrawList* d;
    float s;
    // the font made for the nearest pixel size, so text is not resampled at 720p or 1080p
    ImFont* Font(float px) const {
        ImFont* best = nullptr;
        for (ImFont* f : ImGui::GetIO().Fonts->Fonts)
            if (!best || std::abs(f->FontSize - px) < std::abs(best->FontSize - px)) best = f;
        return best;
    }
    float Width(const char* t, float size) const {
        return Font(size * s)->CalcTextSizeA(size * s, 1e9f, 0, t).x / s;
    }
    // align: 0 from x on, 0.5 centred on it, 1 up to it
    void Text(float x, float y, float size, ImU32 col, const char* t, float align = 0, float wrap = 0) const {
        if (align) x -= Width(t, size) * align;
        d->AddText(Font(size * s), size * s, ImVec2(std::round(x * s), std::round(y * s)), col, t, nullptr, wrap * s);
    }
    void Box(float x, float y, float w, float h, ImU32 col, float round = 0) const {
        d->AddRectFilled(ImVec2(x * s, y * s), ImVec2((x + w) * s, (y + h) * s), col, round * s);
    }
    void Arrow(float x, float y, float dir, ImU32 col) const {
        d->AddTriangleFilled(ImVec2((x + 5 * dir) * s, y * s), ImVec2((x - 4 * dir) * s, (y - 7) * s),
                             ImVec2((x - 4 * dir) * s, (y + 7) * s), col);
    }
    // a button's letter in a disc and what it does; the x after it
    float Button(float x, float y, const char* letter, const char* does) const {
        d->AddCircleFilled(ImVec2((x + 11) * s, y * s), 11 * s, IM_COL32(255, 255, 255, 40));
        Text(x + 11, y - 10, 19, kText, letter, 0.5f);
        Text(x + 28, y - 10, 19, kDim, does);
        return x + 28 + Width(does, 19) + 22;
    }
};

constexpr float kX = 24, kY = 24, kW = 588, kH = 672, kPad = 24, kRowH = 44, kTop = 128;

struct Keys {
    bool up, down, left, right, ok, back, l, r;
};

// this frame's presses from the pad as the game would have had it; the directions repeat while held
Keys ReadKeys() {
    static uint32_t before = 0;
    static int64_t repeat_at = 0;
    // the game may not be reading the pads (a loading screen): read here, so the menu can still be closed
    if (NowMs() - g_polled_ms > 100) input::Poll(g_port);
    const uint32_t now = g_nav, dirs = kUp | kDown | kLeft | kRight;
    uint32_t hit = now & ~before;
    const int64_t t = NowMs();
    if (hit & dirs) repeat_at = t + 350;
    else if ((now & dirs) && t >= repeat_at) hit |= now & dirs, repeat_at = t + 110;
    before = now;
    auto on = [&](uint32_t b) { return (hit & b) != 0; };
    return {on(kUp), on(kDown), on(kLeft), on(kRight), on(kOk), on(kBack), on(kL), on(kR)};
}

uint32_t NavOf(const input::Pad& p) {
    constexpr int kStick = 16000;
    uint32_t n = p.buttons & 15;  // the four directions, in Nav's order
    if (p.ly > kStick) n |= kUp;
    if (p.ly < -kStick) n |= kDown;
    if (p.lx < -kStick) n |= kLeft;
    if (p.lx > kStick) n |= kRight;
    const int ok = g_host.by_letter ? 1 : 0;  // the pad comes by position: the Switch's A is the Xbox's B
    if (p.analog[ok] > 64) n |= kOk;
    if (p.analog[1 - ok] > 64) n |= kBack;
    if (p.analog[6] > 64) n |= kL;
    if (p.analog[7] > 64) n |= kR;
    return n;
}

void DrawSettings(const Pen& p, const Keys& k) {
    std::vector<const Setting*> rows;
    for (const Setting& s : g_host.settings)
        if (s.tab == g_tab) rows.push_back(&s);
    const int n = int(rows.size());
    if (!n) return;
    if (k.up) g_row = (g_row + n - 1) % n;
    if (k.down) g_row = (g_row + 1) % n;
    g_row = std::clamp(g_row, 0, n - 1);
    if (k.left) Step(*rows[g_row], -1);
    if (k.right) Step(*rows[g_row], 1);
    if (k.ok) {  // round and round
        const Setting& s = *rows[g_row];
        if (At(s, s.get()) == int(s.choices.size()) - 1) Step(s, -int(s.choices.size()));
        else Step(s, 1);
    }
    const float right = kX + kW - kPad;
    for (int i = 0; i < n; i++) {
        const Setting& s = *rows[i];
        const float y = kTop + i * kRowH, mid = y + kRowH / 2;
        const bool on = i == g_row;
        if (on) {
            p.Box(kX + 8, y + 2, kW - 16, kRowH - 4, kChosen, 6);
            p.Box(kX + 8, y + 2, 4, kRowH - 4, kAccent, 2);
        }
        std::string name = T(s.name);
        if (s.restart) name += " *";
        p.Text(kX + kPad, mid - 12, 22, kText, name.c_str());
        const std::string now = s.get();
        const int at = At(s, now);
        const char* value = at >= 0 ? T(s.choices[at].name) : now.c_str();
        p.Text(right - 95, mid - 12, 22, on ? kText : kDim, value, 0.5f);
        if (on && at != 0) p.Arrow(right - 182, mid, -1, kAccent);
        if (on && at != int(s.choices.size()) - 1) p.Arrow(right - 8, mid, 1, kAccent);
    }
    const float y = kY + kH - 172;
    p.Box(kX + kPad, y, kW - 2 * kPad, 1, kLine);
    p.Text(kX + kPad, y + 12, 19, kDim, T(rows[g_row]->help), 0, kW - 2 * kPad);
    bool restarts = g_restart;
    for (const Setting* s : rows) restarts |= s->restart;
    if (restarts)
        p.Text(kX + kPad, kY + kH - 74, 19, g_restart ? kAccent : kDim,
               T(g_restart ? Text{"* Cierra y abre el juego para aplicarlo.", "* Close and reopen the game to apply it."}
                           : Text{"* Se aplica al volver a abrir el juego.", "* Applies the next time the game starts."}));
}

void DrawMenu(const Pen& p, double fps) {
    const Keys k = ReadKeys();
    if (k.back) {
        for (auto& w : g_wait_release) w = true;
        g_open = false;
        return;
    }
    if (k.l || k.r) {
        g_tab = (g_tab + (k.r ? 1 : kTabs - 1)) % kTabs;
        g_row = 0;
    }
    p.Box(kX, kY, kW, kH, kPanel, 12);
    p.Text(kX + kPad, kY + 16, 28, kText, "FIFA Street");
    char line[48];
    std::snprintf(line, sizeof line, "%.0f FPS", fps);
    p.Text(kX + kW - kPad, kY + 22, 19, kDim, line, 1);

    static constexpr Text kNames[kTabs] = {{"Imagen", "Picture"}, {"Juego", "Game"}};
    const float w = (kW - 2 * kPad) / kTabs, y = kY + 60;
    for (int i = 0; i < kTabs; i++) {
        const float x = kX + kPad + w * i;
        p.Text(x + w / 2, y, 22, i == g_tab ? kText : kDim, T(kNames[i]), 0.5f);
        p.Box(x, y + 30, w, i == g_tab ? 3 : 1, i == g_tab ? kAccent : kLine);
    }
    DrawSettings(p, k);

    const float foot = kY + kH - 24;
    float x = p.Button(kX + kPad, foot, g_host.by_letter ? "A" : "B", T({"Elegir", "Select"}));
    x = p.Button(x, foot, g_host.by_letter ? "B" : "A", T({"Cerrar", "Close"}));
    p.Text(x, foot - 10, 19, kDim, T({"L / R  Pestaña", "L / R  Tab"}));
}

}  // namespace

void Init(Host host) { g_host = std::move(host); }

void Write(const std::string& key, const std::string& value) {
    g_changed[key] = value;
    SaveChanges();
}

// Either opening button alone also means something to the game (- a replay, R3 a taunt): it is held back this long in
// case the other one follows, and a tap shorter than that reaches the game when it ends
constexpr int64_t kHoldMs = 120, kTapMs = 60;

void Filter(int port, input::Pad& pad) {
    if (port < 0 || port > 3 || !pad.connected) return;
    static std::mutex lock;  // the game's own reads and ReadKeys'
    std::lock_guard guard(lock);
    static bool held[4];
    static int64_t since[4], tap_until[4];
    static uint16_t tap[4];
    const int64_t now = NowMs();
    const uint16_t mine = pad.buttons & g_buttons;
    const bool both = mine == g_buttons;
    if (both && !held[port]) {
        held[port] = true;
        if (g_open) {
            g_open = false;
        } else {
            g_port = port;
            g_drawn_ms = now;
            g_open = true;
            LOGR("menu: opened (player %d)", port + 1);
        }
        for (auto& w : g_wait_release) w = true;
        since[port] = tap_until[port] = 0;
    }
    if (!both) held[port] = false;
    if (port == g_port) {
        g_nav = NavOf(pad);
        g_polled_ms = now;
    }
    // open and yet not drawn for a while: the game must not be left without controllers
    if (g_open && now - g_drawn_ms > 4000) g_open = false;
    if (!g_open) {
        if (!g_wait_release[port]) {
            if (mine) {
                if (!since[port]) since[port] = now;
                tap[port] = now - since[port] < kHoldMs ? mine : 0;
                if (tap[port]) pad.buttons &= ~g_buttons;
            } else {
                if (since[port] && tap[port]) tap_until[port] = now + kTapMs;
                since[port] = 0;
                if (now < tap_until[port]) pad.buttons |= tap[port];
            }
            return;
        }
        bool down = pad.buttons != 0;
        for (uint8_t a : pad.analog) down |= a != 0;
        if (!down) {
            g_wait_release[port] = false;
            return;
        }
    }
    pad = input::Pad{};
    pad.connected = true;
}

bool Visible() {
    if (!g_open) SaveChanges();
    return g_open || g_show_fps;
}

void Draw(double fps) {
    if (!Visible()) return;  // vulkan.cpp draws without asking: the changes are saved there too
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    Pen p{ImGui::GetForegroundDrawList(), size.y / 720.0f};
    if (g_open) {
        g_drawn_ms = NowMs();
        DrawMenu(p, fps);
        return;
    }
    if (g_show_fps) {
        char line[24];
        std::snprintf(line, sizeof line, "%.0f FPS", fps);
        p.Box(12, 12, p.Width(line, 19) + 16, 28, IM_COL32(0, 0, 0, 140), 5);
        p.Text(20, 16, 19, kText, line);
    }
}

}  // namespace menu
