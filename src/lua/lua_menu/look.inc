// The menu's look: its skins, colours, sizes and timings.
// Part of lua_menu.cpp's anonymous namespace: lua_menu.cpp includes each file of this folder there, in order.

    // A skin: the menu's colours and corners, and how it shows the game's art. The marks of what a mod's state is keep
    // their colours (below) in every skin, as they mean something.
    struct Skin {
        Color shade;          // over the game, behind the panel
        Color panel;
        Color hairline;       // the panel's border and the rules within it
        Color text;
        Color dim;            // descriptions
        Color faint;          // what is least read: categories, costs, the tabs not chosen
        Color title;          // a title's letters the game has no picture of
        Color accent;         // a slider taken and a text box with the focus
        Color focus;          // the ground of the row with the focus
        Color hover;          // of the row the pointer is over, and of the chosen mod's
        Color switch_on;      // an On switch's ground
        Color switch_on_text;
        Color star_on;        // the switch's star when the game's is not loaded
        Color switch_off;
        float radius;         // the panel's corners
        float row_radius;
        bool hud_title;       // titles in the game's HUD letters
        bool drained;         // the game's art in greys
    };

    // "Pause", the first: Super Mario 64's pause screen shades the game black at alpha 110 and its dialog boxes are
    // black at 150, with white text. The panel is darker than a dialog box, as it holds more and smaller text over a
    // moving game. "Recompiled": the program's own settings menu's navy, blue and corners, so the two look one family.
    // "B3313": the colours drained, as B3313's own menus and liminal places are, the HUD's letters in greys.
    constexpr std::array<Skin, a2ae_lua::menu::skin_count> skins{ {
        { { 0, 0, 0, 110 }, { 0, 0, 0, 185 }, { 255, 255, 255, 33 }, { 242, 242, 242, 255 }, { 242, 242, 242, 185 },
          { 242, 242, 242, 120 }, { 255, 217, 59, 255 }, { 255, 217, 59, 255 }, { 255, 255, 255, 30 }, { 255, 255, 255, 14 },
          { 242, 242, 242, 255 }, { 21, 23, 28, 255 }, { 214, 160, 0, 255 }, { 150, 150, 150, 255 }, 8, 6, true, false },
        { { 2, 7, 18, 150 }, { 7, 15, 34, 240 }, { 242, 242, 242, 51 }, { 242, 242, 242, 255 }, { 204, 204, 204, 255 },
          { 242, 242, 242, 128 }, { 242, 242, 242, 255 }, { 29, 93, 226, 255 }, { 29, 93, 226, 77 }, { 182, 194, 221, 26 },
          { 29, 93, 226, 255 }, { 245, 245, 245, 255 }, { 255, 215, 148, 255 }, { 242, 242, 242, 77 }, 16, 8, false, false },
        { { 0, 0, 0, 150 }, { 10, 10, 10, 220 }, { 255, 255, 255, 24 }, { 214, 214, 214, 255 }, { 214, 214, 214, 170 },
          { 214, 214, 214, 105 }, { 200, 200, 200, 255 }, { 200, 200, 200, 255 }, { 255, 255, 255, 22 }, { 255, 255, 255, 10 },
          { 200, 200, 200, 255 }, { 16, 16, 16, 255 }, { 120, 120, 120, 255 }, { 120, 120, 120, 255 }, 2, 2, true, true },
    } };
    const Skin* look = &skins[0];
    std::atomic<uint32_t> look_wanted{ 0 }; // set_look's, taken as the menu opens

    constexpr Color amber{ 246, 196, 83, 255 };
    constexpr Color red{ 255, 125, 125, 255 };
    constexpr Color gray{ 190, 190, 190, 255 };
    constexpr Color orange{ 246, 160, 83, 255 };
    constexpr Color transparent{ 0, 0, 0, 0 };

    // Sizes in recompui's units, a 1080th of the window's height: text at least 2 % of it.
    constexpr float page_margin = 64;
    constexpr float panel_most_width = 1560;
    constexpr float panel_padding = 28;
    constexpr float title_size = 44;
    constexpr float title_glyph = 48; // a letter of the HUD font, whose pictures have a texel of room around the letter
    constexpr float tab_size = 28;
    constexpr float row_size = 27;
    constexpr float body_size = 24;
    constexpr float small_size = 20;
    constexpr float chip_size = 18;
    constexpr float row_left = 40; // room for the triangle

    // A mod whose functions take this much of a frame on average is marked slow: 6 % of the game's 33 ms.
    constexpr double slow_ms = 2.0;

    // The panel zooms in as a dialog box does, from 110 % over 150 ms; the triangle steps every 266 ms (8 of the game's
    // frames), as the dialog's next-page triangle blinks.
    using Clock = std::chrono::steady_clock;
    constexpr auto open_time = std::chrono::milliseconds{ 150 };
    constexpr auto step_time = std::chrono::milliseconds{ 266 };
    constexpr float open_scale = 1.1F;
    constexpr float step_distance = 5;
