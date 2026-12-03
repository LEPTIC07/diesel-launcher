# Diesel Launcher

A fast, Steam-style game launcher for Windows that keeps **all your PC games in one place** – Steam, Epic, GOG, EA app, Ubisoft Connect and anything you add yourself – including modded versions of the same game.

One small `.exe`, no installer, no account, no background service.

> Status: **beta** (0.x). Things change quickly; feedback and bug reports are welcome in [Issues](../../issues).

## Features

**Library**
- Steam games (installed and owned), Epic Games, plus one-click import from GOG, EA app and Ubisoft Connect
- Add any game or program by drag & drop (`.exe` / shortcut)
- Home page with a "Jump back in" banner and your own rows (recently played, favorites, unplayed, collections, …) – Edit Home with drag & drop or controller
- Collections, favorites, hidden games, status (playing / finished / …), filters, sorting, search
- Achievements overlay (with a Steam Web API key), your own game-length estimate with a HowLongToBeat link, play time and last played
- Play time import from GOG Galaxy 2.0 and the itch app

**Launch profiles & mods**
- Several ways to start one game: a mod loader, a script extender (SKSE, F4SE, …), other arguments or start folder, commands before/after
- Choose the profile for the Play button, or show a profile as **its own game** with its own name, artwork and play time ("Skyrim (Modded)")
- Vortex import: Vortex profiles become launch profiles, script extenders a "Modded" profile

**Look & feel**
- Covers, banners and logos from Steam and SteamGridDB (automatic or picked by hand), drag & drop your own artwork
- Themes (also as shareable files), accent colors, backgrounds, layouts, custom sounds, animations (each one switchable)
- Big Picture mode for the TV, full controller support (XInput) everywhere, on-screen keyboard
- Global hotkey, keyboard shortcuts (rebindable), notifications for game updates

**Extending**
- Plugins: small `.ini` files that add actions to a game's menu or run before / after a game (save backups, fixes, mod managers…). See [docs/plugins.md](docs/plugins.md).

## Install

1. Download `DieselLauncher-<version>-win64.zip` from [Releases](../../releases).
2. Unzip it into a folder of its own, e.g. `C:\Games\DieselLauncher`.
3. Start `DieselLauncher.exe`.

The launcher writes its settings and caches next to the `.exe` (`library.ini`, `custom.ini`, `cache\`, `themes\`, `plugins\`, `log.txt`). To uninstall, delete the folder.

Requirements: Windows 10 or 11, 64-bit.

> Windows SmartScreen may warn about an unknown publisher, because the `.exe` is not code-signed. Choose *More info → Run anyway*, or build it yourself.

## Building

C++17 with Win32 and GDI+; no external libraries.

The source is split into 20 parts in `src/parts/` (core, Steam, game page, launch & plugins, Customize window, settings, controller input, Big Picture, main window…). It is a *unity build*: `src/DieselLauncher.cpp` includes the parts in order and is compiled as one file, so the parts share their functions and are not compiled on their own. A part may use anything from the parts before it.

**On Linux** (MinGW-w64 cross compiler):

```sh
sudo apt install g++-mingw-w64-x86-64 binutils-mingw-w64-x86-64
./build.sh
```

**On Windows** with [MSYS2](https://www.msys2.org/), in the *MinGW64* shell:

```sh
pacman -S mingw-w64-x86_64-gcc
./build.sh
```

The result is `build/DieselLauncher.exe`. GitHub Actions builds every push to `main`; a release is published from Actions → Build → *Run workflow*.

## Privacy

Diesel Launcher has no telemetry. It only talks to the internet for Steam (artwork from Steam's CDN; owned games and achievements with your own Web API key) and SteamGridDB (with your own key). Keys are stored only in `library.ini` on your PC.

## License

[MIT](LICENSE)

Diesel Launcher is not affiliated with Valve, Epic Games, GOG, Electronic Arts, Ubisoft, Nexus Mods or itch.io. All game names and artwork belong to their respective owners.
