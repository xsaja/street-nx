#pragma once
// The in-game menu: - (Back) + R3 (right stick click) on any pad opens and closes it over the running game, which gets
// untouched controllers meanwhile; menu_buttons in the settings changes the two buttons. Drawn with ImGui's draw lists
// by the renderer's UI pass, the same on the Switch and the PC. From mvp-nx's menu; the idea (settings that apply at
// once, only what changed saved, the pads held until released) is ReNut's game_menu (ChanseyIsTheBest).
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace input {
struct Pad;
}

namespace menu {

struct Text {
    const char* es;
    const char* en;
};

struct Choice {
    std::string value;  // as the settings file writes it: true, 50, "letter" with its quotes
    Text name;
};

struct Setting {
    int tab;  // 0 picture, 1 game
    const char* key;
    Text name, help;
    bool restart;  // read at the next start only
    std::vector<Choice> choices;
    std::function<std::string()> get;
    std::function<void(const std::string&)> set;
};

struct Host {
    std::vector<Setting> settings;
    std::string file;  // the settings file
    bool spanish = false;
    bool by_letter = true;  // A accepts and B goes back; or B and A
};

void Init(Host host);
// a setting's new literal, written to the file at once
void Write(const std::string& key, const std::string& value);
// each polled pad before the game sees it: the opening buttons, and nothing else while it is open
void Filter(int port, input::Pad& pad);
// render thread. Visible: there is something to draw this frame; without it the UI pass is skipped whole
bool Visible();
void Draw(double fps);

extern bool g_show_fps;    // the show_fps setting
extern std::atomic<bool> g_zl_triggers;   // triggers: ZL and ZR are the game's triggers, L and R its white and black buttons
extern std::atomic<bool> g_unlock_venues;  // the unlock_venues setting
extern std::atomic<bool> g_controller_screen;  // the controller_screen setting (Switch)
bool ByLetter();                           // face_buttons, as this run has it: the menus' buttons
extern uint16_t g_buttons;  // the two that open it, as input::Pad::buttons has them

// menu_settings.cpp: the settings' own part of GameInfo's load and save, and the menu's rows
void LoadSettings(const void* table);
void SaveSettings(void* table);
void InitSettings();

}  // namespace menu
