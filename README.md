<p align="center"><img src="docs/images/banner.jpg" alt="FIFA Street" width="100%"></p>

<h1 align="center">street-nx</h1>

<p align="center">
  <b>FIFA Street</b> (Xbox, 2005) on the <b>Nintendo Switch</b>,<br>
  statically recompiled from the original Xbox executable — no emulator.
</p>

The game's x86 code is translated to C++ and built as a native Switch program. A runtime stands in for the Xbox
kernel, its Direct3D 8 (drawn with **deko3d**, the Switch's own graphics API, or with Vulkan/NVK) and its audio.
street-nx is built on **[mvp-nx](https://github.com/xsaja/mvp-nx)**, the MVP Baseball 2005 port, which starts from
TGP482's **[XboxXBE-Recomp](https://github.com/TGP482/XboxXBE-Recomp)**, maddog847's
**[MVP05 XBE Recomp](https://github.com/maddog847/MVP-Baseball-2005-XBERecomp)** and the Switch layer of
**[BLACK-NX-PORT](https://github.com/gerisson1996/BLACK-NX-PORT)**.

> [!NOTE]
> You need your own copy of *FIFA Street* for the original Xbox, **USA** release (title ID `45410072`): the disc
> image (`.iso`) or the extracted disc (the folder with `default.xbe`). No game files are in this repository, and none
> are distributed.

## What works

Tested on a Switch (Atmosphère, title mode), handheld and docked:

- Boot, the EA logos and the intro movie, the menus, Game On, Rule the Street, saving and loading
- Matches at **60 fps** in real 16:9: 1280x720 handheld, 1920x1080 docked, with sound and music
- Menus, loading screens and scoreboard that reach the edges of the screen, with the Switch's buttons and controller in the
  game's pictures
- English or Spanish, following the Switch's system language
- Leaving from sphaira without errors

## Installation

> [!TIP]
> **Installer page: [xsaja.github.io/street-nx](https://xsaja.github.io/street-nx/)**. Pick your disc image or game
> folder, get `street-nx.zip`, extract it into `sdmc:/switch/`. Everything runs in your browser: your game files are
> never uploaded.

By hand:

1. Copy the `street-nx` folder of the package to `SD:/switch/street-nx/` (`street.nro`, `street-settings.toml`,
   `LICENSES.txt`).
2. Copy the files of your disc to `SD:/switch/street-nx/game/`: `default.xbe` and the `data` folder (1.67 GB).
3. Start it in **title mode** (hold R while starting a game and pick it in hbmenu, or use sphaira or a forwarder). Applet
   mode (the album) does not have enough memory and says so.

The first start compiles the deko3d shaders (a few seconds of black screen); they are kept in `shadercache/`.

## Controls

In the menus A accepts and B goes back. In a match **A shoots, B is the low pass, Y the high pass and X the random trick**.

| Switch | Xbox |
|---|---|
| A / B / X / Y in a match | B / A / Y / X, the buttons in the same place |
| A / B / X / Y in the menus | A / B / X / Y |
| L / R | left / right trigger (sprint is R) |
| ZL / ZR | white / black |
| + / − | Start / Back |
| sticks, stick clicks | sticks, stick clicks |

`face_buttons = "position"` in the settings makes the menus go by place too: B accepts and A goes back.
`triggers = "zl_zr"` puts the triggers on ZL / ZR and white / black on L / R; the game's pictures go on showing L and R.
Both are in the menu too.

Up to four players, on Pro Controllers, pairs of Joy-Cons or one Joy-Con each, held sideways: pick them one by one in the
console's controller screen. On a single Joy-Con, SL and SR are the triggers and + or - pauses; without a second stick
and a D-pad, only the random trick is there and there are no taunts. With Joy-Cons on the
console they are player 1 and the first wireless controller is player 2; if nobody touches them for half a minute outside
a match, the wireless one is player 1. The console's controller screen opens on Select Sides when the connected
controllers have changed (`controller_screen`, also in the menu).

## In-game menu

**- and R3** (click the right stick) together open and close it over the game; pause the match first, as the game keeps
running underneath. It changes the picture mode, resolution, filtering, FPS cap, menu buttons, triggers and language,
unlocks every venue (off by default; it is the game's own cheat), shows the FPS, and saves what you change. The settings marked * apply the next time the game starts.

## Settings

`street-settings.toml` beside the NRO, commented. The ones a player may want, most of them in the menu too:

- `menu_buttons`: what opens the menu, `"minus+r3"` (default), `"l3+r3"` or `"plus+minus"`.
- `language`: `"auto"` (the Switch's) or `"en"`, `"es"`...
- `anisotropic_filtering`: 2 by default; 4 or 8 sharpen the ground further.
- `xbox_720p`: `true` by default, the real 16:9 picture; `false` stretches the 480p one, as 0.1.0 did (its settings file is moved to `true` once).
- `frame_pacing`: `"vsync"` by default (the screen paces the game); `"timer"` as older builds.
- `renderer`: `"deko3d"` (default) or `"vulkan"`.
- `cpu_mhz`, `gpu_mhz`, `mem_mhz`: 0 = the console's clocks. FIFA Street does not need more.

Logs go to `SD:/switch/street-nx/logs/`.

## Building

Windows, with Visual Studio 2026 (its Clang), CMake and Python for the PC builds, and devkitPro (MSYS2, `switch-dev`,
deko3d, uam) for the Switch. Put the disc's files in `game/assets` (or a junction to them).

```
tools\build_pc.cmd                      # STREET-d3d12.exe, STREET-vk.exe; recompiles default.xbe into game/generated
switch/build.sh                         # in MSYS2: build-switch/street.nro (VERBOSE=ON for a full log)
```

The first PC build writes `game/config/game.toml` with `xbe_symbols`; the one here also names by hand the XDK
functions it missed (see `docs/technical-notes.md`). `nvk_sdk/` is the Mesa 26.2.4 Horizon build (NVK) the Vulkan
renderer links.

The installer page is `installer/`, adapted from mvp-nx's (itself from defjam-sw-installer and nfsmw-nx-installer).
`.github/workflows/pages.yml` publishes it with the `street.nro` of a release, checked against
`installer/release/manifest.json`. To try it locally, put `street.nro`, `street-settings.toml` and `LICENSES.txt` in
`installer/release/` and run `python installer/serve.py 8195 installer`.

## Credits

- **TGP482**: XboxXBE-Recomp, the recompiler and the runtime
- **maddog847**: MVP05 XBE Recomp, whose SDK fixes mvp-nx and street-nx carry
- **gerisson1996**: BLACK-NX-PORT, the Switch layer
- **xsaja**: mvp-nx
- **ChanseyIsTheBest**: the deko3d guide of sa2-nx, uam as a library, the Ryujinx fork used for testing, and ReNut's game
  menu, the idea of the in-game one
- **fincs**: deko3d and uam; **danfromtico**, **NaGaa95**: mesa-switch and its 26.2.4 build
- **R-drg**: defjam-sw, whose profiler the Switch profiler is adapted from
- **[Kenney](https://kenney.nl)**: Input Prompts (CC0), which the button icons are drawn from
- **JohnJames29**: the [NX Controller Integration Guide](https://github.com/JohnJames29/NX-Controller-Integration-Guide),
  followed for the button pictures and for how controllers connect
- Controller picture: **xsaja**, made for mvp-nx
- Banner (hero and logo) and NRO icon: community art from **[SteamGridDB](https://www.steamgriddb.com/)**

Every license is in `LICENSES.txt`.

## Legal

FIFA Street is a trademark of Electronic Arts. Nintendo Switch and Pro Controller are trademarks of
Nintendo; the controller picture only shows where the buttons are. This project has no relation to Electronic Arts, FIFA
or Nintendo. It contains no game data; `street.nro` contains code translated from the player's own `default.xbe`. The code of street-nx
is licensed under the GNU General Public License version 3 (`LICENSE`), as mvp-nx's is.
