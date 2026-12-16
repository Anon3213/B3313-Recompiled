// The start screen: the program's menu (lua_menu.h) before a game runs, over RecompFrontend's launcher, whose own buttons
// are not made. Only for a program started by hand, as one started with a ROM goes straight into its game.
#ifndef B3313_START_MENU_H
#define B3313_START_MENU_H

namespace a2ae_lua::start_menu {
    // Once, as the launcher is made, with its context open.
    void prepare();

    // Each of the launcher's frames, with its context open: shows the menu and does what the player did in it.
    void frame();
} // namespace a2ae_lua::start_menu

#endif
