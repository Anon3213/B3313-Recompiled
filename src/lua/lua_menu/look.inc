// The menu's sizes and timings, and its theme's colours as recompui takes them.
// Part of lua_menu.cpp's anonymous namespace: lua_menu.cpp includes each file of this folder there, in order.

    // Sizes in recompui's units, a 1080th of the window's height, which are sm64coopdx's own (src/pc/djui).
    constexpr float panel_width = 532;
    constexpr float panel_edge = 8;
    constexpr float panel_padding = 16;
    constexpr float inner_width = panel_width - 2 * (panel_edge + panel_padding);
    constexpr float centered_wider = 1.3F; // a panel in the middle is this much wider, and this share of the height
    constexpr float centered_height = 92.1F;
    constexpr float gap = 16;
    constexpr float title_height = 64;
    constexpr float title_letter = 64;
    constexpr float button_height = 64;
    constexpr float centered_button_height = 50;
    constexpr float row_height = 32;
    constexpr float box_share = 45;  // a row's box, in hundredths of its width
    constexpr float pair_share = 48.5F;
    constexpr float border = 2;
    constexpr float mark_side = 16;
    constexpr float swatch_height = 24; // the colours a player wears
    constexpr float page_button_width = 128;
    constexpr float text_size = 32;  // an em of the game's dialog font, whose capitals are 20 high
    constexpr float text_line = 26;
    constexpr float plain_size = 24; // the same for the program's own font, where the game's could not be read
    constexpr float side_width = 442; // the panel of words at the right
    constexpr float hand_size = 64;
    constexpr float hand_tip = 13;   // the fingertip's place in the hand's picture
    constexpr size_t rows_on_a_page = 8;
    constexpr size_t buttons_on_a_page = 6;
    constexpr float back_dim = 0.6F; // a Back button's colours, and a disabled control's, are this much of the usual
    constexpr float slider_dim = 0.45F;

    // A mod whose functions take this much of a frame on average is called slow: 6 % of the game's 33 ms.
    constexpr double slow_ms = 2.0;

    // A panel slides in over five of the game's frames, the one before it going down out of sight.
    using Clock = std::chrono::steady_clock;
    constexpr auto slide_time = std::chrono::milliseconds{ 167 };

    constexpr Color transparent{ 0, 0, 0, 0 };
    constexpr Color words_color{ 220, 220, 220, 255 }; // on a panel, whatever its theme, as sm64coopdx's are
    constexpr Color pointed_color{ 229, 241, 251, 255 };
    constexpr Color faint_color{ 160, 160, 160, 255 };
    constexpr Color fault_color{ 255, 125, 125, 255 };
    constexpr Color risk_color{ 255, 190, 70, 255 }; // a setting's words while it is away from its safe value
    constexpr Color disabled_color{ 93, 93, 93, 255 };
    constexpr Color console_fill{ 0, 0, 0, 200 };

    Color of(const a2ae_lua::theme::Color& color) {
        return { color.r, color.g, color.b, color.a };
    }

    Color dimmed(Color color, float by) {
        const auto part = [by](uint8_t channel) { return static_cast<uint8_t>(static_cast<float>(channel) * by); };
        return { part(color.r), part(color.g), part(color.b), color.a };
    }

    const a2ae_lua::theme::Theme& theme() {
        return a2ae_lua::theme::current();
    }

    // Whether the game's dialog font was handed to recompui, which only the renderer's thread may do (`frame`).
    bool has_game_font = false;
