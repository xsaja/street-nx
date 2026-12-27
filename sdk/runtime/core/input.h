#pragma once
#include <cstdint>

namespace input {

// the console controller's report, analog buttons are 0-255
struct Pad {
    bool connected = false;
    uint16_t buttons = 0;  // dpad up/down/left/right, start, back, left thumb, right thumb
    uint8_t analog[8] = {};  // A B X Y black white left trigger right trigger
    int16_t lx = 0, ly = 0, rx = 0, ry = 0;
};

void Init();  // window thread, before boot
// the controller on that port, then GameInfo::pad
Pad Poll(int port);
void Rumble(int port, uint16_t left, uint16_t right);
#ifdef __SWITCH__
// before the process ends: libnx closes HID on exit while the guest's input thread still polls, and a call on the
// closed service aborts the program (the console's "closed because of an error")
void Stop();
// a match is on: nobody changes player number
void SetMatch(bool on);
// the console's own controller screen, if the pads have changed since it was last shown; waits until it is closed
void AskControllers();
#endif

}  // namespace input
