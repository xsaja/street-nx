// controllers through libnx's HID: Joy-Cons on the console, pairs and Pro Controllers, four players. The console's own
// Joy-Cons are player 1 and the wireless pads players 2-4 in their order; while nobody uses the ones on the console, the
// first wireless pad is player 1 (Number). A pad that drops out for less than a second stays connected, untouched. The
// rules are those of the NX Controller Integration Guide (JohnJames29). The face buttons by letter by default: A is the game's A. face_buttons = "position" in the settings maps
// them as they lie on an Xbox pad: bottom B is the Xbox A, right A is B, left Y is X, top X is Y. L and R are the
// triggers, which the game shows as L and R, ZL and ZR the white and black buttons; triggers = "zl_zr" swaps the pairs.
// + is Start and - is Back.
#include "core/input.h"

#include <switch.h>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "app/app.h"
#include "common/menu.h"
#include "core/log.h"
#include "host.h"

namespace input {

namespace {

std::mutex g_lock;
bool g_stopped = false;  // HID is about to close: no more calls into it

// where a player's buttons come from: the Joy-Cons on the console, a wireless pad by its number (its lights), or the
// first two as one
enum Source { kConsole, kNo1, kNo2, kNo3, kNo4, kBoth, kSources };
PadState g_pads[kSources];
u64 g_used[kSources];  // when it was last touched, in ns
u64 g_read_at = 0;

bool g_split = false;  // the Joy-Cons on the console are player 1 alone, the first wireless pad player 2
bool g_match = false;  // the players stay as they are
u64 g_seen[4];         // when each player's pad was last there, 0 never
std::atomic<bool> g_asking{false};  // the console's controller screen is up
std::atomic<bool> g_held[4];        // what was pressed in it must be let go first
u64 g_ask_end = 0;
u32 g_asked_for = 0;  // the pads there were when it last closed

struct Motors {
    HidVibrationDeviceHandle pair[2];
    int count;
    bool ok;
};
Motors g_motors[kBoth][4];  // by style: Pro Controller, Joy-Cons, the left one alone, the right one alone
Motors* g_running[4];

u64 Now() { return armTicksToNs(armGetSystemTick()); }

constexpr u64 kSecond = 1000000000ull;

bool There(int source) { return padIsConnected(&g_pads[source]); }

// which half of a pair is there without the other: 1 the left, 2 the right, 0 none or both
int Half(int source, bool lone_only) {
    const u32 style = padGetStyleSet(&g_pads[source]);
    if (style & HidNpadStyleTag_NpadJoyLeft) return 1;
    if (style & HidNpadStyleTag_NpadJoyRight) return 2;
    if (lone_only || !(style & HidNpadStyleTag_NpadJoyDual)) return 0;
    const u32 a = padGetAttributes(&g_pads[source]);
    const bool left = a & HidNpadAttribute_IsLeftConnected, right = a & HidNpadAttribute_IsRightConnected;
    return left == right ? 0 : left ? 1 : 2;
}

bool g_chosen = false;     // the players were set in the console's controller screen: two loose Joy-Cons are two players
bool g_alone[kSources];  // chosen there as one Joy-Con, whatever style the console gives it

// 1 or 2: this player holds one Joy-Con sideways, the left or the right one
int Sideways(int source) { return Half(source, !g_alone[source]); }

// Until the player says otherwise in the controller screen, two loose Joy-Cons that the console holds as two controllers
// become one. Were single ones refused instead, the console would switch one of them off when the game starts. In a match,
// a pair that lost a half waits for its own.
void JoinHalves(u64 now) {
    static u64 tried = 0;
    if (g_chosen || now - tried < kSecond / 2) return;
    int left = 0, right = 0;
    for (int s = kNo4; s >= kNo1; s--) {
        const int half = Half(s, g_match);
        if (half == 1) left = s;
        if (half == 2) right = s;
    }
    if (!left || !right) return;
    tried = now;
    const HidNpadIdType a = HidNpadIdType(HidNpadIdType_No1 + std::min(left, right) - kNo1);
    const HidNpadIdType b = HidNpadIdType(HidNpadIdType_No1 + std::max(left, right) - kNo1);
    hidSetNpadJoyAssignmentModeDual(a);
    hidSetNpadJoyAssignmentModeDual(b);
    const Result rc = hidMergeSingleJoyAsDualJoy(a, b);
    static int told = 0;
    if (told++ < 20) LOGR("input: Joy-Cons %d and %d joined as one controller (0x%x)", int(a) + 1, int(b) + 1, rc);
}

// each controller that comes, goes or changes, for the log
void TellChanges() {
    static u32 was[kBoth];
    static int told = 0;
    for (int s = kConsole; s <= kNo4; s++) {
        const u32 style = padGetStyleSet(&g_pads[s]);
        const u32 now = style | (style ? u32(Half(s, false)) << 30 : 0);
        if (now == was[s]) continue;
        was[s] = now;
        if (told++ >= 200) continue;
        const char* kind = !style ? "gone" : style & HidNpadStyleTag_NpadFullKey ? "Pro Controller" : style & HidNpadStyleTag_NpadHandheld ? "Joy-Cons on the console"
                           : now >> 30 == 1 ? "left Joy-Con alone" : now >> 30 == 2 ? "right Joy-Con alone" : "pair of Joy-Cons";
        LOGR("input: controller %d: %s (style %x)", s, kind, style);  // 0 the console's
    }
}

void ReadAll() {
    const u64 now = Now();
    if (g_stopped || now - g_read_at < 1000000) return;
    g_read_at = now;
    for (int s = 0; s < kSources; s++) {
        padUpdate(&g_pads[s]);
        const HidAnalogStickState l = padGetStickPos(&g_pads[s], 0), r = padGetStickPos(&g_pads[s], 1);
        if (padGetButtons(&g_pads[s]) || std::max({std::abs(l.x), std::abs(l.y), std::abs(r.x), std::abs(r.y)}) > 12000)
            g_used[s] = now;
        if (There(s) && !Half(s, false)) g_alone[s] = false;
    }
    TellChanges();
    JoinHalves(now);
    // Number: a console on its stand, played with a wireless pad, has Joy-Cons that nobody touches
    if (g_match) return;
    const bool wireless = There(kNo1) || There(kNo2) || There(kNo3) || There(kNo4);
    const bool split = There(kConsole) && wireless && g_used[kConsole] && now - g_used[kConsole] < 30 * kSecond;
    if (split != g_split) {
        g_split = split;
        LOGR("input: player 1 is %s", split ? "the console's Joy-Cons, the wireless pads follow" : "the first pad");
    }
}

int SourceOf(int port) {
    if (g_split && There(kConsole)) return port ? kNo1 + port - 1 : kConsole;
    return port ? kNo1 + port : kBoth;
}

// the pads there are, with their kind
u32 Pads() {
    u32 all = 0;
    for (int s = kConsole; s <= kNo4; s++)
        if (There(s)) all |= (Half(s, false) ? 2u : padGetStyleSet(&g_pads[s]) & HidNpadStyleTag_NpadFullKey ? 3u : 1u) << (s * 2);
    return all;
}

// One Joy-Con held sideways, its rail up: the four buttons by their place, SL and SR the game's triggers, + or - pauses
u64 Turn(int half, u64 b, HidAnalogStickState& l, HidAnalogStickState& r) {
    const bool left = half == 1;
    const HidAnalogStickState s = left ? l : r;
    l = left ? HidAnalogStickState{-s.y, s.x} : HidAnalogStickState{s.y, -s.x};
    r = {};
    struct Way {
        u64 from[2], to;  // on the left one, on the right one
    };
    const bool zl = menu::g_zl_triggers;
    const Way ways[] = {{{HidNpadButton_Down, HidNpadButton_X}, HidNpadButton_A},
                        {{HidNpadButton_Left, HidNpadButton_A}, HidNpadButton_B},
                        {{HidNpadButton_Right, HidNpadButton_Y}, HidNpadButton_X},
                        {{HidNpadButton_Up, HidNpadButton_B}, HidNpadButton_Y},
                        {{HidNpadButton_LeftSL, HidNpadButton_RightSL}, zl ? HidNpadButton_ZL : HidNpadButton_L},
                        {{HidNpadButton_LeftSR, HidNpadButton_RightSR}, zl ? HidNpadButton_ZR : HidNpadButton_R},
                        {{HidNpadButton_Minus, HidNpadButton_Plus}, HidNpadButton_Plus},
                        {{HidNpadButton_StickL, HidNpadButton_StickR}, HidNpadButton_StickL}};
    u64 out = 0;
    for (const Way& w : ways)
        if (b & w.from[!left]) out |= w.to;
    return out;
}

void Read(PadState& s, int sideways, Pad& p) {
    u64 b = padGetButtons(&s);
    // libnx's sticks are +-32767 with up positive, as the console's
    HidAnalogStickState l = padGetStickPos(&s, 0), r = padGetStickPos(&s, 1);
    if (sideways) b = Turn(sideways, b, l, r);
    // dpad up/down/left/right, start, back, left thumb, right thumb
    constexpr u64 kButtons[8] = {HidNpadButton_Up,   HidNpadButton_Down,  HidNpadButton_Left,     HidNpadButton_Right,
                                 HidNpadButton_Plus, HidNpadButton_Minus, HidNpadButton_StickL, HidNpadButton_StickR};
    for (int i = 0; i < 8; i++)
        if (b & kButtons[i]) p.buttons |= uint16_t(1u << i);
    // A B X Y black white left trigger right trigger
    constexpr u64 kByPosition[8] = {HidNpadButton_B,  HidNpadButton_A,  HidNpadButton_Y, HidNpadButton_X,
                                    HidNpadButton_ZR, HidNpadButton_ZL, HidNpadButton_L, HidNpadButton_R};
    constexpr u64 kByName[8] = {HidNpadButton_A,  HidNpadButton_B,  HidNpadButton_X, HidNpadButton_Y,
                                HidNpadButton_ZR, HidNpadButton_ZL, HidNpadButton_L, HidNpadButton_R};
    const u64* map = host::ButtonsByName() ? kByName : kByPosition;
    for (int i = 0; i < 8; i++) p.analog[i] = (b & map[i]) ? 0xFF : 0;
    if (menu::g_zl_triggers) std::swap(p.analog[4], p.analog[7]), std::swap(p.analog[5], p.analog[6]);
    p.lx = int16_t(std::clamp(l.x, -32767, 32767));
    p.ly = int16_t(std::clamp(l.y, -32767, 32767));
    p.rx = int16_t(std::clamp(r.x, -32767, 32767));
    p.ry = int16_t(std::clamp(r.y, -32767, 32767));
}

}  // namespace

void Init() {
    padConfigureInput(4, HidNpadStyleSet_NpadStandard);
    hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal);  // the controller screen takes one Joy-Con as a player
    padInitialize(&g_pads[kConsole], HidNpadIdType_Handheld);
    padInitialize(&g_pads[kNo1], HidNpadIdType_No1);
    padInitialize(&g_pads[kNo2], HidNpadIdType_No2);
    padInitialize(&g_pads[kNo3], HidNpadIdType_No3);
    padInitialize(&g_pads[kNo4], HidNpadIdType_No4);
    padInitializeDefault(&g_pads[kBoth]);
    auto motors = [](Motors& m, HidNpadIdType id, HidNpadStyleTag style) {
        m.count = style == HidNpadStyleTag_NpadJoyLeft || style == HidNpadStyleTag_NpadJoyRight ? 1 : 2;
        m.ok = R_SUCCEEDED(hidInitializeVibrationDevices(m.pair, m.count, id, style));
    };
    motors(g_motors[kConsole][1], HidNpadIdType_Handheld, HidNpadStyleTag_NpadHandheld);
    for (int i = 0; i < 4; i++) {
        motors(g_motors[kNo1 + i][0], HidNpadIdType(HidNpadIdType_No1 + i), HidNpadStyleTag_NpadFullKey);
        motors(g_motors[kNo1 + i][1], HidNpadIdType(HidNpadIdType_No1 + i), HidNpadStyleTag_NpadJoyDual);
        motors(g_motors[kNo1 + i][2], HidNpadIdType(HidNpadIdType_No1 + i), HidNpadStyleTag_NpadJoyLeft);
        motors(g_motors[kNo1 + i][3], HidNpadIdType(HidNpadIdType_No1 + i), HidNpadStyleTag_NpadJoyRight);
    }
    LOGI("input: libnx HID, 4 ports");
}

Pad Poll(int port) {
    Pad p;
    if (port < 0 || port > 3) return p;
    {
        std::lock_guard lock(g_lock);
        const u64 now = Now();
        if (g_asking) {
            p.connected = g_seen[port] != 0;
        } else {
            ReadAll();
            const int s = SourceOf(port);
            if (!g_stopped && There(s)) {
                g_seen[port] = now;
                p.connected = true;
                Read(g_pads[s], Sideways(s), p);
                if (g_held[port]) {
                    const Pad none{.connected = true};
                    const bool touched = p.buttons || std::memcmp(p.analog, none.analog, 8) ||
                                         std::max({std::abs(int(p.lx)), std::abs(int(p.ly)), std::abs(int(p.rx)), std::abs(int(p.ry))}) > 12000;
                    if (!touched && now - g_ask_end > kSecond / 8) g_held[port] = false;
                    p = none;
                }
            } else if (g_seen[port]) {
                if (now - g_seen[port] < kSecond) p.connected = true;
                else g_seen[port] = 0;
            }
        }
    }
    if (app::kGame.pad) app::kGame.pad(port, p);
    return p;
}

namespace {

void Send(Motors& m, uint16_t left, uint16_t right) {
    HidVibrationValue v[2] = {};
    const float amp[2] = {left / 65535.0f, right / 65535.0f};
    for (int i = 0; i < 2; i++) {
        v[i].amp_low = amp[i];
        v[i].freq_low = 160.0f;
        v[i].amp_high = amp[i];
        v[i].freq_high = 320.0f;
    }
    if (m.count == 1) v[0].amp_low = std::max(amp[0], amp[1]), v[0].amp_high = v[0].amp_low;
    hidSendVibrationValues(m.pair, v, m.count);
}

}  // namespace

// the motors run until set again
void Rumble(int port, uint16_t left, uint16_t right) {
    if (app::kGame.rumble) app::kGame.rumble(port, left, right);
    if (port < 0 || port > 3) return;
    std::lock_guard lock(g_lock);
    if (g_stopped) return;
    int s = SourceOf(port);
    if (s == kBoth) s = There(kConsole) && (!There(kNo1) || g_used[kConsole] > g_used[kNo1]) ? kConsole : kNo1;
    const u32 style = padGetStyleSet(&g_pads[s]);
    const int kind = style & HidNpadStyleTag_NpadFullKey ? 0 : style & HidNpadStyleTag_NpadJoyLeft ? 2 : style & HidNpadStyleTag_NpadJoyRight ? 3 : 1;
    Motors* m = There(s) && !g_asking && g_motors[s][kind].ok ? &g_motors[s][kind] : nullptr;
    if (g_running[port] && g_running[port] != m) Send(*g_running[port], 0, 0);
    if (m) Send(*m, left, right);
    g_running[port] = m && (left || right) ? m : nullptr;
    static u32 told = 0;
    const u32 bit = 1u << (s * 4 + kind);
    if (m && (left || right) && !(told & bit)) {
        told |= bit;
        LOGR("input: player %d's vibration goes to %s", port + 1, s == kConsole ? "the console's Joy-Cons" : kind == 0 ? "a Pro Controller" : kind == 1 ? "a pair of Joy-Cons" : "one Joy-Con");
    }
}

void SetMatch(bool on) {
    std::lock_guard lock(g_lock);
    g_match = on;
}

// Only when the pads are not those of the last time, and never for the console alone: its screen for one player cannot add
// a second. The calling thread waits; the applet's loop goes on in its own.
void AskControllers() {
    HidLaControllerSupportArg arg;
    hidLaCreateControllerSupportArg(&arg);
    {
        std::lock_guard lock(g_lock);
        if (g_stopped) return;
        g_read_at = 0;
        ReadAll();
        const u32 pads = Pads();
        if (pads == g_asked_for || pads == 1) return;
        const bool console = There(kConsole);
        // the Joy-Cons on the console cannot be picked in the screen for several: they stay player 1 outside it
        arg.hdr.player_count_min = console ? 0 : 1;
        arg.hdr.player_count_max = console ? 3 : 4;
        for (Motors*& m : g_running)
            if (m) Send(*m, 0, 0), m = nullptr;
        g_asking = true;
    }
    arg.hdr.enable_take_over_connection = 1;
    arg.hdr.enable_left_justify = 1;
    arg.hdr.enable_permit_joy_dual = 1;
    arg.hdr.enable_single_mode = 0;
    HidLaControllerSupportResultInfo info = {};
    const Result rc = hidLaShowControllerSupportForSystem(&info, &arg, false);
    std::lock_guard lock(g_lock);
    if (R_SUCCEEDED(rc)) g_chosen = true;
    g_read_at = 0;
    ReadAll();
    if (R_SUCCEEDED(rc))
        for (int s = 0; s < kSources; s++) g_alone[s] = Half(s, false) != 0;
    g_asked_for = Pads();
    g_ask_end = Now();
    for (int i = 0; i < 4; i++) g_held[i] = true;
    g_asking = false;
    LOGR("input: controller screen closed, %s (0x%x), %d players, pads %03X", R_SUCCEEDED(rc) ? "confirmed" : "left", rc,
         int(info.player_count), g_asked_for);
}

// the lock waits out a poll in progress, so nothing is inside HID when the caller goes on to close it
void Stop() {
    std::lock_guard lock(g_lock);
    g_stopped = true;
}

uint64_t NavButtons() {
    std::lock_guard lock(g_lock);
    return !g_stopped && !g_asking && There(kBoth) ? padGetButtons(&g_pads[kBoth]) : 0;
}

void NavStick(float& x, float& y) {
    std::lock_guard lock(g_lock);
    HidAnalogStickState l = padGetStickPos(&g_pads[kBoth], 0);
    x = l.x / 32767.0f;
    y = l.y / 32767.0f;
}

}  // namespace input
