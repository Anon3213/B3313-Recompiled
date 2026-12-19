// The panels of the controls: what each of the game's buttons is bound to on a controller and on the keyboard.
// Part of lua_menu.cpp's anonymous namespace: lua_menu.cpp includes each file of this folder there, in order.
//
// RecompFrontend keeps the bindings and waits for the key or button of a new one (recompinput's `binding`), and takes
// all the player's input while it does, so nothing else in the menu moves then.

    using recompinput::GameInput;
    namespace binding = recompinput::binding;
    namespace profiles = recompinput::profiles;

    constexpr float bind_box_share = 25; // each of a row's two boxes, in hundredths of its width
    constexpr float bind_glyph_size = 26;
    constexpr float bind_gap = 8;

    bool keyboard_binds = false; // which device's bindings the panels show
    // Whether the player chose the device on a list of binds since Controls was opened: until then it follows the
    // input last used (follow_input).
    bool binds_device_chosen = false;

    // At each frame: the binds shown are the device's last used, the keyboard or a controller (the mouse is neither),
    // unless the player chose one, and every item is repainted when that or the buttons' pictures change (recompinput's
    // Auto glyph style follows the kind of controller last used), so a list switches as the player switches.
    void follow_input() {
        if (binding::is_binding() || view.awaiting != nullptr) {
            return; // a bind waits for its key or button: its list stays as it is
        }
        const bool keyboard_last = recompinput::last_input_device() == recompinput::InputDevice::Keyboard;
        const recompinput::GlyphStyle style = recompinput::current_glyph_style();
        static bool shown_keyboard_last = keyboard_last;
        static recompinput::GlyphStyle shown_style = style;
        if (keyboard_last == shown_keyboard_last && style == shown_style) {
            return;
        }
        shown_keyboard_last = keyboard_last;
        shown_style = style;
        if (!binds_device_chosen && keyboard_binds != keyboard_last) {
            keyboard_binds = keyboard_last;
            for (const auto& panel : view.stack) {
                panel->stale = panel->stale || panel->shows_binds; // the keyboard's lists leave out the menu's binds
            }
        }
        for (Item* item : top().items) {
            item->repaint();
        }
    }

    recompinput::InputDevice bind_device() {
        return keyboard_binds ? recompinput::InputDevice::Keyboard : recompinput::InputDevice::Controller;
    }

    int bind_profile() {
        return profiles::get_input_profile_for_player(0, bind_device());
    }

    struct Bind {
        GameInput input;
        const char* name;
        const char* about;
    };

    constexpr std::array<Bind, 14> n64_binds{ {
        { GameInput::Y_AXIS_POS, "Stick Up", "" },
        { GameInput::Y_AXIS_NEG, "Stick Down", "" },
        { GameInput::X_AXIS_NEG, "Stick Left", "" },
        { GameInput::X_AXIS_POS, "Stick Right", "" },
        { GameInput::A, "A", "Jump, and choose." },
        { GameInput::B, "B", "Punch, kick and grab." },
        { GameInput::Z, "Z", "Crouch and ground pound." },
        { GameInput::START, "Start", "Pause the game." },
        { GameInput::L, "L", "Open this menu while the game is paused." },
        { GameInput::R, "R", "Change the camera." },
        { GameInput::C_UP, "C Up", "Look around, and bring the camera nearer." },
        { GameInput::C_DOWN, "C Down", "Move the camera away." },
        { GameInput::C_LEFT, "C Left", "Turn the camera." },
        { GameInput::C_RIGHT, "C Right", "Turn the camera." },
    } };
    constexpr std::array<Bind, 4> pad_binds{ {
        { GameInput::DPAD_UP, "D-Pad Up", "" },
        { GameInput::DPAD_DOWN, "D-Pad Down", "Held in a session: who is in it." },
        { GameInput::DPAD_LEFT, "D-Pad Left", "" },
        { GameInput::DPAD_RIGHT, "D-Pad Right", "" },
    } };
    // On a controller alone: a keyboard's are Escape, Enter and the arrows.
    constexpr std::array<Bind, 5> menu_binds{ {
        { GameInput::TOGGLE_MENU, "Open Menu", "Open this menu at any time, and leave it." },
        { GameInput::ACCEPT_MENU, "Menu Choose", "In this menu: press what the hand points at." },
        { GameInput::BACK_MENU, "Menu Back", "In this menu: go back to the panel before." },
        { GameInput::TAB_LEFT_MENU, "Menu Page Left", "In this menu: the page before in a long list." },
        { GameInput::TAB_RIGHT_MENU, "Menu Page Right", "In this menu: the next page of a long list." },
    } };

    bool for_menu(GameInput input) {
        return recompinput::get_game_input_is_menu(input);
    }

    // What else a key or button bound to `input` does: the program's own keys, and others bound to the same. The
    // menu's buttons and the game's are apart, as the game reads none while the menu is open.
    std::string clashes_of(GameInput input) {
        constexpr std::array<std::pair<SDL_Scancode, const char*>, 4> own_keys{ {
            { SDL_SCANCODE_ESCAPE, "this menu" },
            { SDL_SCANCODE_F2, "this menu" },
            { SDL_SCANCODE_TAB, "the list of players" },
            { SDL_SCANCODE_F11, "full screen" },
        } };
        std::string also;
        const auto add = [&also](const std::string& what) { also += (also.empty() ? "" : ", ") + what; };
        for (size_t which = 0; which < recompinput::num_bindings_per_input; which++) {
            const recompinput::InputField field = profiles::get_input_binding(bind_profile(), input, which);
            if (field.is_empty()) {
                continue;
            }
            for (const auto& [key, what] : own_keys) {
                if (field == recompinput::InputField::keyboard(key)) {
                    add(what);
                }
            }
            const auto look_in = [&](const auto& binds) {
                for (const Bind& other : binds) {
                    if (other.input == input || for_menu(other.input) != for_menu(input)) {
                        continue;
                    }
                    for (size_t at = 0; at < recompinput::num_bindings_per_input; at++) {
                        if (profiles::get_input_binding(bind_profile(), other.input, at) == field) {
                            add(other.name);
                        }
                    }
                }
            };
            look_in(n64_binds);
            look_in(pad_binds);
            look_in(menu_binds);
        }
        return also;
    }

    void save_binds() {
        profiles::save_controls_config(recomp::get_config_path() / (recompui::config::controls::id + ".json"));
    }

    void binds_changed() {
        save_binds();
        for (Item* item : top().items) {
            item->repaint();
        }
    }

    // One of a row's two boxes: its key or button as a picture of it, or by its name where there is none.
    void bind_box(Panel& panel, Element* line, GameInput input, size_t which, const std::function<std::string()>& about) {
        Item* box = add_item(panel, line, which > 0);
        box->set_width(bind_box_share, recompui::Unit::Percent);
        box->set_height(row_height);
        box->set_border_width(border);
        box->set_justify_content(recompui::JustifyContent::Center);
        box->set_overflow(recompui::Overflow::Hidden);
        Label* label = text(view.context, box, "");
        box->paint = [box, label, input, which](Item::State state) {
            const bool waits = view.awaiting == box;
            const auto& control = colors_of(waits ? Item::State::Down : state);
            box->set_background_color(of(control.fill));
            box->set_border_color(of(control.edge));
            label->set_color(of(control.text));
            const recompinput::InputField field = profiles::get_input_binding(bind_profile(), input, which);
            std::string shown = waits ? "..." : field.to_string();
            const bool unnamed = shown == recompinput::unknown_device_input;
            if (unnamed) {
                shown = field.input_type == recompinput::InputType::Keyboard ? SDL_GetScancodeName(static_cast<SDL_Scancode>(field.input_id)) : "?";
            }
            if (waits || unnamed) {
                label->set_font_family(has_game_font ? std::string_view{ a2ae_lua::menu_font::family } : std::string_view{ recompui::get_primary_font_family() });
                label->set_font_size(has_game_font ? text_size : plain_size);
            } else {
                label->set_font_family("promptfont");
                label->set_font_size(bind_glyph_size);
            }
            label->set_text(shown);
        };
        box->clicked = [box, input, which]() {
            sound(Sound::Choose);
            view.awaiting = box;
            binding::start_scanning(0, input, static_cast<int>(which), bind_device());
            box->repaint();
        };
        box->each_frame = [box]() {
            if (view.awaiting == box && !binding::is_binding()) {
                view.awaiting = nullptr;
                binds_changed();
            }
        };
        box->about = [box, about]() {
            if (view.awaiting != box) {
                return about();
            }
            return std::string{ keyboard_binds ? "Press a key.\n\nEscape keeps the one there was."
                                               : "Press a button or move a stick.\n\nEscape, or the button that opens this menu, keeps the one there was." };
        };
    }

    void bind_row(Panel& panel, const Bind& bind) {
        Element* line = view.context.create_element<Element>(panel.body);
        line->set_display(recompui::Display::Flex);
        line->set_align_items(recompui::AlignItems::Center);
        line->set_height(row_height);
        line->set_gap(bind_gap);
        line->set_flex_shrink(0);
        line_of(view.context, line, bind.name, words_color)->set_flex(1, 1);
        const std::function<std::string()> about = [bind]() {
            std::string words = std::string{ bind.name } + (*bind.about == '\0' ? "" : "\n\n") + bind.about;
            if (const std::string also = clashes_of(bind.input); !also.empty()) {
                words += "\n\nThe same key or button is also for: " + also + ".";
            }
            return words;
        };
        for (size_t which = 0; which < recompinput::num_bindings_per_input; which++) {
            bind_box(panel, line, bind.input, which, about);
        }
        Item* clear = button_in(panel, line, "x", Way::Back, true, [input = bind.input]() {
            sound(Sound::Choose);
            profiles::clear_input_binding(bind_profile(), input);
            binds_changed();
        });
        clear->set_width(row_height);
        clear->set_height(row_height);
        clear->set_padding(0);
        clear->off = !recompinput::get_game_input_clearable(bind.input); // without these a controller could not use the menu
        clear->about = [bind]() { return "Clears what " + std::string{ bind.name } + " is bound to."; };
    }

    // Which device's bindings are shown, at the head of each list of them.
    void bind_device_row(Panel& panel) {
        Choices choices;
        choices.count = 2;
        choices.value = []() -> size_t { return keyboard_binds ? 1 : 0; };
        choices.name = [](size_t which) { return std::string{ which == 1 ? "Keyboard" : "Controller" }; };
        choices.allowed = [](size_t) { return true; };
        Panel* const here = &panel;
        selection(panel, "Device", choices, [here](size_t which) {
            keyboard_binds = which == 1;
            binds_device_chosen = true;
            here->stale = true;
        });
    }

    void reset_binds_button(Panel& panel, std::vector<GameInput> inputs) {
        button(panel, "Reset Binds", [inputs = std::move(inputs)]() {
            const auto reset = [inputs]() {
                for (const GameInput input : inputs) {
                    profiles::reset_input_binding(bind_profile(), bind_device(), input);
                }
                save_binds();
                make_all_stale();
            };
            ask({ "Reset Binds", std::string{ "Put these binds of the " } + (keyboard_binds ? "keyboard" : "controller") + " back as they were at first?", "Yes",
                  "No", reset, {} });
        });
    }

    template <typename... Lists>
    void build_binds(Panel& panel, const std::string& title, const Lists&... lists) {
        begin(panel, title);
        begin_side(panel);
        panel.shows_binds = true;
        panel.body->set_gap(bind_gap);
        bind_device_row(panel);
        std::vector<GameInput> inputs;
        const auto add = [&](const auto& list) {
            for (const Bind& bind : list) {
                if (!keyboard_binds || !for_menu(bind.input)) {
                    bind_row(panel, bind);
                    inputs.push_back(bind.input);
                }
            }
        };
        (add(lists), ...);
        reset_binds_button(panel, std::move(inputs));
        back_button(panel);
    }

    // One stick's response (src/game/config.cpp, recompinput's stick_response.h), and the stick turned a quarter or
    // inverted, as sm64coopdx's Analog Stick Options.
    void build_stick(Panel& panel, const std::string& title, const std::string& side) {
        begin(panel, title);
        begin_side(panel);
        const std::vector<std::string> ids{ side == "left" ? std::string{ recompui::config::general::options::joystick_deadzone } : "right_stick_deadzone",
                                            side + "_stick_range",
                                            side + "_stick_curve",
                                            side + "_stick_anti_deadzone",
                                            side + "_stick_sensitivity",
                                            side + "_stick_rotate",
                                            side + "_stick_invert_x",
                                            side + "_stick_invert_y" };
        for (const std::string& id : ids) {
            add_general(panel, id);
        }
        reset_general_button(panel, title, ids);
        back_button(panel);
    }

    // Each stick's own panel, and the gamepads left unread.
    void build_sticks(Panel& panel) {
        begin(panel, "Analog Sticks");
        begin_side(panel);
        button(panel, "Left Stick", []() { push([](Panel& stick) { build_stick(stick, "Left Stick", "left"); }); });
        button(panel, "Right Stick", []() { push([](Panel& stick) { build_stick(stick, "Right Stick", "right"); }); });
        add_general(panel, "disable_gamepads");
        back_button(panel);
    }

    void build_controls(Panel& panel) {
        begin(panel, "Controls");
        begin_side(panel);
        button(panel, "N64 Binds", []() { push([](Panel& binds) { build_binds(binds, "N64 Binds", n64_binds); }); });
        button(panel, "Extra Binds", []() { push([](Panel& binds) { build_binds(binds, "Extra Binds", pad_binds, menu_binds); }); });
        button(panel, "Analog Sticks", []() { push(build_sticks); });
        add_general(panel, "trigger_press_point");
        add_general(panel, "stick_press_point");
        add_general(panel, "button_glyphs");
        add_general(panel, recompui::config::general::options::background_input_mode);
        add_general(panel, recompui::config::general::options::rumble_strength);
        reset_general_button(panel, "Controls",
                             { "trigger_press_point", "stick_press_point", "button_glyphs", recompui::config::general::options::background_input_mode,
                               recompui::config::general::options::rumble_strength });
        back_button(panel);
    }
