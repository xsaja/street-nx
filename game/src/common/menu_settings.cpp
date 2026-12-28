// What the in-game menu (menu.cpp) offers: the rows, and the settings of its own (show_fps, menu_buttons). Those read
// at the next start only are kept here as the settings file writes them, so the menu shows what the file will say.
#include <algorithm>
#include <cstdlib>
#include <map>
#include <string>

#include <toml++/toml.hpp>

#include "app/app.h"
#include "core/log.h"
#include "menu.h"

namespace menu {

namespace {

std::string Flag(bool on) { return on ? "true" : "false"; }
std::string Quoted(const std::string& s) { return '"' + s + '"'; }

// face_buttons belongs to the Switch host (switch/main.cpp): read here only to show it
bool g_letter = true;

struct Buttons {
    const char* name;
    uint16_t mask;
};
constexpr Buttons kButtons[] = {{"minus+r3", 0xA0}, {"l3+r3", 0xC0}, {"plus+minus", 0x30}};

const char* ButtonsName() {
    for (const Buttons& b : kButtons)
        if (b.mask == g_buttons) return b.name;
    return kButtons[0].name;
}

void SetButtons(const std::string& name) {
    for (const Buttons& b : kButtons)
        if (name == b.name) g_buttons = b.mask;
}

bool g_from_010 = false;  // the settings file is 0.1.0's, with its 480p picture

}  // namespace

std::atomic<bool> g_zl_triggers{false}, g_unlock_venues{false}, g_controller_screen{true};

bool ByLetter() { return g_letter; }

void LoadSettings(const void* table) {
    const toml::table& t = *static_cast<const toml::table*>(table);
    g_show_fps = t["show_fps"].value_or(g_show_fps);
    SetButtons(t["menu_buttons"].value_or(std::string(ButtonsName())));
    g_letter = t["face_buttons"].value_or(std::string("letter")) != "position";
    g_zl_triggers = t["triggers"].value_or(std::string("l_r")) == "zl_zr";
    g_unlock_venues = t["unlock_venues"].value_or(false);
    g_controller_screen = t["controller_screen"].value_or(true);
    // 0.1.0 wrote its own default there, the stretched 480p picture, and buttons_by_name; face_buttons came with 0.2.0
    if (t.contains("buttons_by_name") && !t.contains("face_buttons") && !t["xbox_720p"].value_or(true)) {
        g_from_010 = true;
        app::Get().xbox_720p = true;
    }
}

void SaveSettings(void* table) {
    toml::table& t = *static_cast<toml::table*>(table);
    t.insert("show_fps", g_show_fps);
    t.insert("menu_buttons", ButtonsName());
    t.insert("triggers", g_zl_triggers ? "zl_zr" : "l_r");
    t.insert("unlock_venues", g_unlock_venues.load());
    t.insert("controller_screen", g_controller_screen.load());
    // the Switch host has put its own there already: insert leaves those as they are
    t.insert("face_buttons", g_letter ? "letter" : "position");
}

void InitSettings() {
    app::Settings& s = app::Get();
    Host h;
    h.file = (app::ExeDir() / app::kGame.settings).string();
    h.spanish = (s.language.empty() || s.language == "auto" ? app::SystemLanguage() : s.language) == "es";
    h.by_letter = g_letter;

    const std::vector<Choice> no_yes = {{"false", {"No", "No"}}, {"true", {"Sí", "Yes"}}};
    auto add = [&](int tab, const char* key, Text name, Text help, std::vector<Choice> choices,
                   std::function<std::string()> get, std::function<void(const std::string&)> set) {
        h.settings.push_back({tab, key, name, help, false, std::move(choices), std::move(get), std::move(set)});
    };
    static std::map<std::string, std::string> next;  // what the next start will read
    auto restart = [&](int tab, const char* key, Text name, Text help, std::vector<Choice> choices, std::string now) {
        std::string& v = next[key] = std::move(now);
        h.settings.push_back({tab, key, name, help, true, std::move(choices), [&v] { return v; },
                              [&v](const std::string& t) { v = t; }});
    };
    auto number = [](uint32_t& v) {
        return [&v](const std::string& t) { v = uint32_t(std::atoi(t.c_str())); };
    };

    restart(0, "xbox_720p", {"Modo de imagen", "Picture mode"},
            {"720p: 16:9 real, con el marcador y los menús en su proporción. 480p: el modo panorámico original, ensanchado.",
             "720p: real 16:9, with the score and the menus in their right shape. 480p: the original widescreen, stretched."},
            {{"false", {"480p", "480p"}}, {"true", {"720p", "720p"}}}, Flag(s.xbox_720p));
    std::vector<Choice> percent;
    static const char* const kPercent[] = {"50 %", "60 %", "70 %", "80 %", "90 %", "100 %"};
    for (int p = 0; p < 6; p++) percent.push_back({std::to_string(50 + p * 10), {kPercent[p], kPercent[p]}});
    add(0, "render_percent", {"Resolución", "Resolution"},
        {"Respecto a la de la pantalla: 720p en portátil y 1080p en TV. Bájala si el juego va lento.",
         "Relative to the screen's: 720p handheld, 1080p docked. Lower it if the game is slow."},
        percent, [&s] { return std::to_string(s.render_percent); }, number(s.render_percent));
    add(0, "anisotropic_filtering", {"Filtro anisótropo", "Anisotropic filtering"},
        {"Mantiene nítido el suelo a lo lejos. «Del juego» deja el que pide el propio juego.",
         "Keeps the ground sharp further away. \"Game's own\" leaves what the game asks for."},
        {{"0", {"Del juego", "Game's own"}}, {"2", {"2x", "2x"}}, {"4", {"4x", "4x"}}, {"8", {"8x", "8x"}},
         {"16", {"16x", "16x"}}},
        [&s] { return std::to_string(s.aniso); }, number(s.aniso));
    add(0, "fps_cap", {"Límite de FPS", "FPS cap"},
        {"60 es la velocidad del juego original.", "60 is the original game's rate."},
        {{"30", {"30", "30"}}, {"60", {"60", "60"}}}, [&s] { return std::to_string(s.fps_cap); }, number(s.fps_cap));
    add(0, "vsync", {"Sincronización vertical", "Vertical sync"},
        {"Evita que la imagen se corte.", "Keeps the picture from tearing."}, no_yes, [&s] { return Flag(s.vsync); },
        [&s](const std::string& t) { s.vsync = t == "true"; });
    add(0, "show_fps", {"Mostrar FPS", "Show FPS"},
        {"Los fotogramas por segundo, en una esquina.", "The frame rate, in a corner."}, no_yes,
        [] { return Flag(g_show_fps); }, [](const std::string& t) { g_show_fps = t == "true"; });

    restart(1, "face_buttons", {"Botones de los menús", "Menu buttons"},
            {"Switch: A acepta y B vuelve. Xbox: al revés, como están en su mando. En el partido no cambia nada: A tira y "
             "B da el pase raso.",
             "Switch: A accepts and B goes back. Xbox: the other way round, as they lie on its pad. A match stays the "
             "same: A shoots and B passes."},
            {{Quoted("letter"), {"Switch", "Switch"}}, {Quoted("position"), {"Xbox", "Xbox"}}},
            Quoted(g_letter ? "letter" : "position"));
    add(1, "triggers", {"Gatillos", "Triggers"},
        {"Los gatillos del juego: L y R, o ZL y ZR. Los otros dos pasan a ser el blanco y el negro del mando de Xbox. "
         "Los dibujos del juego no cambian.",
         "The game's triggers: L and R, or ZL and ZR. The other two become the Xbox pad's white and black buttons. The "
         "game's pictures stay the same."},
        {{Quoted("l_r"), {"L y R", "L and R"}}, {Quoted("zl_zr"), {"ZL y ZR", "ZL and ZR"}}},
        [] { return Quoted(g_zl_triggers ? "zl_zr" : "l_r"); },
        [](const std::string& t) { g_zl_triggers = t == Quoted("zl_zr"); });
    add(1, "unlock_venues", {"Desbloquear canchas", "Unlock venues"},
        {"Todas las canchas disponibles, con el truco del propio juego. Vuelve a entrar en la pantalla de canchas para verlo.",
         "Every venue available, with the game's own cheat. Enter the venue screen again to see it."},
        no_yes, [] { return Flag(g_unlock_venues); }, [](const std::string& t) { g_unlock_venues = t == "true"; });
#ifdef __SWITCH__
    add(1, "controller_screen", {"Pantalla de mandos", "Controller screen"},
        {"Abre la pantalla de mandos de la consola al elegir lado, si han cambiado los mandos conectados.",
         "Opens the console's controller screen on Select Sides, if the connected controllers have changed."},
        no_yes, [] { return Flag(g_controller_screen); }, [](const std::string& t) { g_controller_screen = t == "true"; });
#endif
    restart(1, "language", {"Idioma", "Language"},
            {"Automático usa el de la consola. El juego está en español y en inglés.",
             "Automatic follows the console's. The game is in English and Spanish."},
            {{Quoted("auto"), {"Automático", "Automatic"}}, {Quoted("es"), {"Español", "Español"}},
             {Quoted("en"), {"English", "English"}}},
            Quoted(s.language));
    add(1, "menu_buttons", {"Abrir este menú", "Open this menu"},
        {"Los dos botones que abren y cierran este menú, pulsados a la vez.",
         "The two buttons that open and close this menu, pressed together."},
        {{Quoted("minus+r3"), {"- y R3", "- and R3"}}, {Quoted("l3+r3"), {"L3 y R3", "L3 and R3"}},
         {Quoted("plus+minus"), {"+ y -", "+ and -"}}},
        [] { return Quoted(ButtonsName()); },
        [](const std::string& t) { SetButtons(t.size() > 2 ? t.substr(1, t.size() - 2) : t); });
    Init(std::move(h));
    if (g_from_010) {  // once: with face_buttons in the file, a 480p picked later stays
        LOGR("menu: settings file from 0.1.0, moved to the 720p picture");
        Write("face_buttons", Quoted(g_letter ? "letter" : "position"));
        Write("xbox_720p", "true");
    }
}

}  // namespace menu
