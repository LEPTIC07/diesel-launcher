// Diesel Launcher - a Steam-style game launcher for Windows (Win32 + GDI+).
// Unity build: this file only includes the parts below, in this order, as ONE translation unit.
// The parts share their static functions and globals, so they are not compiled on their own.
// The order matters: a part may use what earlier parts declare.

#include "parts/01_core.cpp"   // includes, game data, log + crash reports, sound effects, ini helpers
#include "parts/02_steam.cpp"   // Steam: libraries, installed and owned games, play time
#include "parts/03_custom_data.cpp"   // per-game customisation (custom.ini), launch profiles, tools
#include "parts/04_views.cpp"   // views, sorting, groups, filters
#include "parts/05_drawing.cpp"   // drawing helpers, background cover loader
#include "parts/06_main_ui.cpp"   // UI state, animations, fonts, title bar, sidebar, tiles, toasts
#include "parts/07_collections_home.cpp"   // collections page, sort / filter / view panels, Home banner, Edit Home, library grid
#include "parts/08_game_page.cpp"   // achievements, game page, background, main paint
#include "parts/09_launch.cpp"   // actions, launching games, splash, plugins
#include "parts/10_web.cpp"   // Steam Web API, downloads, owned games, artwork and per-game actions
#include "parts/11_menus.cpp"   // dark popup menus, Epic, SteamGridDB, tray, tools, game menu
#include "parts/12_vortex.cpp"   // Vortex import
#include "parts/13_customize.cpp"   // Customize window (General, Artwork, Logo position, Launch profiles)
#include "parts/14_settings_base.cpp"   // settings window basics, theme files, keyboard shortcuts
#include "parts/15_store_imports.cpp"   // GOG / EA / Ubisoft import, play time from GOG Galaxy and itch
#include "parts/16_settings_pages.cpp"   // style gallery, settings pages and their actions
#include "parts/17_input.cpp"   // keyboard & controller navigation, clicks, on-screen keyboard
#include "parts/18_selection.cpp"   // multiple selection, collections, Home rows, sorting
#include "parts/19_big_picture.cpp"   // Big Picture mode
#include "parts/20_main_window.cpp"   // main window procedure and wWinMain
