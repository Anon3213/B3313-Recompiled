// What the menu is built of: its actions and sounds, its words and its widgets.
// Part of lua_menu.cpp's anonymous namespace: lua_menu.cpp includes each file of this folder there, in order.

    std::mutex actions_lock;
    std::vector<Action> actions;

    void act(Action action) {
        const std::scoped_lock guard{ actions_lock };
        actions.push_back(std::move(action));
    }

    void sound(Sound which) {
        act({ Action::What::Sound, {}, {}, {}, which });
    }

    // A mod's own words, as the menu shows them: without sm64coopdx's colour marks, and with the `\n` a header's line
    // holds as two characters read as a line break, as sm64coopdx reads it.
    std::string shown(const std::string& text) {
        std::string plain = a2ae_lua::draw::unmarked(text);
        for (size_t at = plain.find("\\n"); at != std::string::npos; at = plain.find("\\n", at + 1)) {
            plain.replace(at, 2, "\n");
        }
        return plain;
    }

    // A time, to a hundredth of a millisecond, or to a thousandth below that. A mod whose functions ran at all never
    // shows 0: that is for one that did not.
    std::string milliseconds(double ms) {
        std::array<char, 32> text{};
        if (ms == 0) {
            return "0 ms";
        }
        std::snprintf(text.data(), text.size(), ms < 0.01 ? "%.3f ms" : "%.2f ms", ms);
        return text.data();
    }

    std::string memory(size_t bytes) {
        constexpr size_t kilobyte = 1024;
        constexpr size_t megabyte = kilobyte * kilobyte;
        std::array<char, 32> text{};
        if (bytes > 0 && bytes < kilobyte / 2) {
            return "under 1 KB";
        }
        if (bytes < megabyte) {
            std::snprintf(text.data(), text.size(), "%zu KB", (bytes + kilobyte / 2) / kilobyte);
        } else {
            std::snprintf(text.data(), text.size(), "%.1f MB", static_cast<double>(bytes) / megabyte);
        }
        return text.data();
    }

    // What a mod uses that does nothing here, in a sentence: the first few by name and how many more, which the log
    // names each of.
    std::string partial_sentence(const ModRow& mod) {
        constexpr size_t named_most = 3;
        if (mod.missing.empty()) {
            return {};
        }
        std::string list;
        const size_t named = std::min(mod.missing.size(), named_most);
        for (size_t at = 0; at < named; at++) {
            const bool last = at + 1 == named && mod.missing.size() <= named_most;
            list += (at == 0 ? "" : last ? " and " : ", ") + mod.missing[at];
        }
        if (mod.missing.size() > named_most) {
            list += " and " + std::to_string(mod.missing.size() - named_most) + " more (in the log)";
        }
        return "Partial here: it uses " + list + ", which " + (mod.missing.size() == 1 ? "is" : "are") + " not here.";
    }

    std::string cost_sentence(const ModRow& mod) {
        if (!mod.measured) {
            return {};
        }
        return "In the last second: " + milliseconds(mod.cost.average_ms) + " a frame, " + milliseconds(mod.cost.worst_ms) +
               " in its slowest. It holds " + memory(mod.cost.bytes) + ".";
    }

    std::string number(double value) {
        std::array<char, 32> text{};
        std::snprintf(text.data(), text.size(), "%.0f", value);
        return text.data();
    }

    Label* text(ContextId context, Element* parent, const std::string& words, float size, Color color, uint32_t weight = 400) {
        Label* label = context.create_element<Label>(parent, words, recompui::LabelStyle::Normal);
        label->set_font_size(size);
        label->set_line_height(size * 1.3F);
        label->set_letter_spacing(0);
        label->set_font_weight(weight);
        label->set_color(color);
        label->set_flex_shrink(0); // in a column that overflows, a label would be squeezed to fewer lines than it has
        return label;
    }

    // A word on a rounded ground: a mark of a mod's state, or a switch's On or Off.
    Label* chip(ContextId context, Element* parent, const std::string& word, Color color) {
        Label* label = text(context, parent, word, chip_size, color, 700);
        label->set_padding_left(10);
        label->set_padding_right(10);
        label->set_padding_top(2);
        label->set_padding_bottom(2);
        label->set_border_width(1.5F);
        label->set_border_color(color);
        label->set_border_radius(999);
        label->set_white_space(recompui::WhiteSpace::Nowrap);
        return label;
    }

    // One of the game's HUD pictures (16 by 16 texels of RGBA 5551) as recompui is to draw it, given by its name there.
    // The menu draws it many times its size with a linear filter, so it is first made four times as fine with xBRZ, as
    // Hi-res Font makes the HUD's letters (src/game/hires_font.cpp). The name is the picture's own, so that a version or
    // an area with other art gets its own, and each is made once.
    std::string hud_image(const std::vector<uint16_t>& texels) {
        constexpr int side = 16;
        constexpr int scale = 4;
        constexpr int pad = 1; // the edge texels repeated around it, so that xBRZ sees no edge of its own there
        constexpr int padded = side + 2 * pad;
        if (texels.size() != static_cast<size_t>(side) * side) {
            return {};
        }
        uint64_t hash = 1469598103934665603ULL; // FNV-1a, of the texels and of whether they are drained
        for (const uint16_t texel : texels) {
            hash = (hash ^ texel) * 1099511628211ULL;
        }
        hash = (hash ^ (look->drained ? 1U : 0U)) * 1099511628211ULL;
        std::array<char, 40> name{};
        std::snprintf(name.data(), name.size(), "?/lua-hud/%016llx", static_cast<unsigned long long>(hash));
        static std::unordered_set<std::string> made;
        if (!made.insert(name.data()).second) {
            return name.data();
        }
        const auto channel = [](uint32_t five) { return (five * 255 + 15) / 31; };
        std::vector<uint32_t> argb(static_cast<size_t>(padded) * padded);
        for (int y = 0; y < padded; y++) {
            for (int x = 0; x < padded; x++) {
                const uint16_t texel = texels[static_cast<size_t>(std::clamp(y - pad, 0, side - 1)) * side + std::clamp(x - pad, 0, side - 1)];
                argb[static_cast<size_t>(y) * padded + x] = ((texel & 1) != 0 ? 0xFF000000U : 0) | channel((texel >> 11) & 31) << 16 |
                                                            channel((texel >> 6) & 31) << 8 | channel((texel >> 1) & 31);
            }
        }
        std::vector<uint32_t> big(argb.size() * scale * scale);
        xbrz::scale(scale, argb.data(), big.data(), padded, padded, xbrz::ColorFormat::argbUnbuffered);
        constexpr int out = side * scale;
        std::vector<char> rgba(static_cast<size_t>(out) * out * 4);
        for (int y = 0; y < out; y++) {
            for (int x = 0; x < out; x++) {
                uint32_t c = big[static_cast<size_t>(y + pad * scale) * padded * scale + x + pad * scale];
                if (look->drained) { // its lightness alone (Rec. 601's weights)
                    const uint32_t grey = (299 * ((c >> 16) & 0xFF) + 587 * ((c >> 8) & 0xFF) + 114 * (c & 0xFF)) / 1000;
                    c = (c & 0xFF000000U) | grey << 16 | grey << 8 | grey;
                }
                char* o = &rgba[(static_cast<size_t>(y) * out + x) * 4];
                o[0] = static_cast<char>(c >> 16);
                o[1] = static_cast<char>(c >> 8);
                o[2] = static_cast<char>(c);
                o[3] = static_cast<char>(c >> 24);
            }
        }
        recompui::queue_image_from_bytes_rgba32(name.data(), rgba, out, out);
        return name.data();
    }

    // A switch: a star, lit or grey, and On or Off in words. The star is the game's own where it has one loaded, else
    // the program's drawing of one.
    struct Pill {
        Element* box = nullptr;
        Element* star = nullptr;
        bool star_is_game_art = false;
        Label* word = nullptr;
    };

    Pill pill(ContextId context, Element* parent, const std::string& star_image) {
        Pill made;
        made.box = context.create_element<Element>(parent);
        made.box->set_display(recompui::Display::Flex);
        made.box->set_align_items(recompui::AlignItems::Center);
        made.box->set_gap(6);
        made.box->set_padding_left(10);
        made.box->set_padding_right(12);
        made.box->set_padding_top(3);
        made.box->set_padding_bottom(3);
        made.box->set_border_radius(999);
        made.box->set_border_width(1.5F);
        made.box->set_flex_shrink(0);
        made.star_is_game_art = !star_image.empty();
        if (made.star_is_game_art) {
            made.star = context.create_element<recompui::Image>(made.box, star_image);
            made.star->set_width(22);
            made.star->set_height(22);
            made.star->set_margin_left(-3); // the picture's room around the star
        } else {
            made.star = context.create_element<recompui::Svg>(made.box, "icons/Star.svg");
            made.star->set_width(18);
            made.star->set_height(18);
        }
        made.word = text(context, made.box, "", chip_size, look->text, 700);
        return made;
    }

    void set_pill(const Pill& made, bool on, const std::string& on_word = "On", const std::string& off_word = "Off") {
        made.box->set_background_color(on ? look->switch_on : transparent);
        made.box->set_border_color(on ? look->switch_on : look->switch_off);
        if (made.star_is_game_art) {
            made.star->set_image_color(on ? Color{ 255, 255, 255, 255 } : Color{ 255, 255, 255, 80 }); // the game's colours, or faded
        } else {
            made.star->set_image_color(on ? look->star_on : look->switch_off);
        }
        made.word->set_color(on ? look->switch_on_text : gray);
        made.word->set_text(on ? on_word : off_word);
    }

    // A row the focus can rest on: a mod, an option of a mod's menu, a command, a line of the log, or a tab. It is
    // told of the player's moves, clicks, hovering and focus, and lit while focused, with the game's white triangle
    // beside it.
    class Row : public Element {
    public:
        std::function<void()> clicked;
        std::function<void(NavDirection)> moved;
        std::function<void()> focused;
        recompui::Svg* triangle = nullptr;

        Row(ResourceId rid, Element* parent, bool with_triangle = true)
            : Element(rid, parent, recompui::Events(EventType::Click, EventType::Hover, EventType::Focus, EventType::Navigate)) {
            ContextId context = recompui::get_current_context();
            enable_focus();
            for (const NavDirection direction : { NavDirection::Up, NavDirection::Down, NavDirection::Left, NavDirection::Right }) {
                set_nav_none(direction);
            }
            set_display(recompui::Display::Flex);
            set_flex_direction(recompui::FlexDirection::Row);
            set_align_items(recompui::AlignItems::Center);
            set_position(recompui::Position::Relative);
            set_gap(12);
            set_padding_top(9);
            set_padding_bottom(9);
            set_padding_right(14);
            set_padding_left(with_triangle ? row_left : 14);
            set_border_radius(look->row_radius);
            set_cursor(recompui::Cursor::Pointer);
            set_flex_shrink(0);
            // A style let go of puts back only what the element sets itself, so the row sets the ground the hover and
            // focus styles change.
            set_background_color(transparent);
            hover_style.set_background_color(look->hover);
            focus_style.set_background_color(look->focus);
            add_style(&hover_style, recompui::hover_state);
            add_style(&focus_style, recompui::focus_state);
            if (with_triangle) {
                triangle = context.create_element<recompui::Svg>(this, "icons/Triangle.svg");
                triangle->set_position(recompui::Position::Absolute);
                triangle->set_left(14);
                triangle->set_top(50, recompui::Unit::Percent);
                triangle->set_margin_top(-11);
                triangle->set_width(11);
                triangle->set_height(22);
                triangle->set_display(recompui::Display::None);
            }
        }

    protected:
        void process_event(const Event& e) override {
            switch (e.type) {
            case EventType::Click:
                if (clicked) {
                    clicked();
                }
                break;
            case EventType::Hover: set_style_enabled(recompui::hover_state, std::get<recompui::EventHover>(e.variant).active); break;
            case EventType::Focus: {
                const bool active = std::get<recompui::EventFocus>(e.variant).active;
                set_style_enabled(recompui::focus_state, active);
                if (triangle != nullptr) {
                    triangle->set_display(active ? recompui::Display::Block : recompui::Display::None);
                }
                if (active) {
                    scroll_into_view();
                    if (focused) {
                        focused();
                    }
                }
                break;
            }
            case EventType::Navigate:
                if (moved) {
                    moved(std::get<recompui::EventNavigate>(e.variant).direction);
                }
                break;
            default: break;
            }
        }

        std::string_view get_type_name() override { return "LuaMenuRow"; }

    private:
        Style hover_style;
        Style focus_style;
    };

    // The panel: told of the menu's actions (accept, back, close, tabs) and of each of the renderer's frames, for its
    // motion and its prompts.
    class Panel : public Element {
    public:
        std::function<void(recompui::MenuAction)> action;
        std::function<void()> frame;

        Panel(ResourceId rid, Element* parent) : Element(rid, parent, recompui::Events(EventType::MenuAction, EventType::Update)) {}

    protected:
        void process_event(const Event& e) override {
            if (e.type == EventType::MenuAction && action) {
                action(std::get<recompui::EventMenuAction>(e.variant).action);
            } else if (e.type == EventType::Update) {
                if (frame) {
                    frame();
                }
                queue_update();
            }
        }

        std::string_view get_type_name() override { return "LuaMenuPanel"; }
    };

    // A line to type in. RmlUi's text box hears its keys before anything else does and keeps them from the elements
    // around it, so the panel would never hear Escape, Enter or the arrows while one has the focus. This one asks to
    // hear them itself, as an element is told of its own keys even after that, and says what the menu does with them.
    class TextBox : public Element {
    public:
        std::function<void(NavDirection)> moved;
        std::function<void(recompui::MenuAction)> action;

        TextBox(ResourceId rid, Element* parent)
            : Element(rid, parent, recompui::Events(EventType::Focus, EventType::Navigate, EventType::MenuAction), "input") {
            set_focusable(true);
            set_tab_index_auto();
            for (const NavDirection direction : { NavDirection::Up, NavDirection::Down, NavDirection::Left, NavDirection::Right }) {
                set_nav_none(direction);
            }
            set_padding(8);
            set_border_width(1.5F);
            set_border_radius(6);
            set_border_color(look->faint);
            set_font_size(body_size);
            set_color(look->text);
            set_min_width(60);
            focus_style.set_border_color(look->accent);
            add_style(&focus_style, recompui::focus_state);
        }

    protected:
        void process_event(const Event& e) override {
            switch (e.type) {
            case EventType::Focus: {
                const bool active = std::get<recompui::EventFocus>(e.variant).active;
                set_style_enabled(recompui::focus_state, active);
                if (active && !recompui::get_cont_active() && !get_input_text().empty()) {
                    // RmlUi keeps a text box's cursor where it was, at the start of a value given to it: End takes it to
                    // the end, where what is typed is to go. A controller types nothing.
                    press_end();
                }
                break;
            }
            case EventType::Navigate:
                if (moved) {
                    moved(std::get<recompui::EventNavigate>(e.variant).direction);
                }
                break;
            case EventType::MenuAction:
                if (action) {
                    action(std::get<recompui::EventMenuAction>(e.variant).action);
                }
                break;
            default: break;
            }
        }

        std::string_view get_type_name() override { return "LuaMenuTextBox"; }

    private:
        Style focus_style;

        static void press_end() {
            SDL_Event key{};
            key.type = SDL_KEYDOWN;
            key.key.state = SDL_PRESSED;
            key.key.keysym.scancode = SDL_SCANCODE_END;
            key.key.keysym.sym = SDLK_END;
            recompui::queue_event(key);
            key.type = SDL_KEYUP;
            key.key.state = SDL_RELEASED;
            recompui::queue_event(key);
        }
    };
