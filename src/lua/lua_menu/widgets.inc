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

    // Changes to mods' elements that the game's thread has not taken yet, over contents it made before it took them.
    // One it took is in what it sends, with whatever the mod made of it.
    void keep_queued_changes(Contents& contents) {
        const std::scoped_lock guard{ actions_lock };
        for (const Action& action : actions) {
            if (action.what != Action::What::Change) {
                continue;
            }
            for (auto& element : contents.elements) {
                if (element.index == action.element.index) {
                    element.checked = action.element.checked;
                    element.value = action.element.value;
                    element.text = action.element.text;
                }
            }
        }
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

    std::string number(double value, int decimals = 0, bool percent = false) {
        std::array<char, 64> text{};
        std::snprintf(text.data(), text.size(), "%.*f%s", decimals, value, percent ? "%" : "");
        return text.data();
    }

    Label* text(ContextId context, Element* parent, const std::string& words, Color color = words_color, float scale = 1) {
        Label* label = context.create_element<Label>(parent, words, recompui::LabelStyle::Normal);
        if (has_game_font) {
            label->set_font_family(a2ae_lua::menu_font::family);
        }
        label->set_font_size((has_game_font ? text_size : plain_size) * scale);
        label->set_line_height(text_line * scale);
        label->set_letter_spacing(0);
        label->set_font_weight(400);
        label->set_color(color);
        label->set_flex_shrink(0); // in a column that overflows, a label would be squeezed to fewer lines than it has
        label->set_pointer_events(recompui::PointerEvents::None);
        return label;
    }

    // Words of a control on one line, cut off where the control ends.
    Label* line_of(ContextId context, Element* parent, const std::string& words, Color color) {
        Label* label = text(context, parent, words, color);
        label->set_white_space(recompui::WhiteSpace::Nowrap);
        label->set_overflow(recompui::Overflow::Hidden);
        label->set_flex_shrink(1);
        return label;
    }

    uint8_t of_five_bits(uint32_t five) {
        return static_cast<uint8_t>((five * 255 + 15) / 31);
    }

    // One of the game's HUD letters (16 by 16 texels of RGBA 5551) as recompui is to draw it, given by its name there;
    // in greys as light as they go, to be coloured, unless `as_drawn`. The menu draws it many times its size with a
    // linear filter, so it is first made four times as fine with xBRZ, as Hi-res Font makes the HUD's letters
    // (src/game/hires_font.cpp). The name is the picture's own, so that a version or an area with other art gets its
    // own, and each is made once.
    std::string hud_image(const std::vector<uint16_t>& texels, bool as_drawn) {
        constexpr int side = 16;
        constexpr int scale = 4;
        constexpr int pad = 1; // the edge texels repeated around it, so that xBRZ sees no edge of its own there
        constexpr int padded = side + 2 * pad;
        if (texels.size() != static_cast<size_t>(side) * side) {
            return {};
        }
        uint64_t hash = 1469598103934665603ULL; // FNV-1a, of the texels and of whether they keep their colours
        for (const uint16_t texel : texels) {
            hash = (hash ^ texel) * 1099511628211ULL;
        }
        hash = (hash ^ (as_drawn ? 1U : 0U)) * 1099511628211ULL;
        std::array<char, 40> name{};
        std::snprintf(name.data(), name.size(), "?/lua-hud/%016llx", static_cast<unsigned long long>(hash));
        static std::unordered_set<std::string> made;
        if (!made.insert(name.data()).second) {
            return name.data();
        }
        std::vector<uint32_t> argb(static_cast<size_t>(padded) * padded);
        for (int y = 0; y < padded; y++) {
            for (int x = 0; x < padded; x++) {
                const uint16_t texel = texels[static_cast<size_t>(std::clamp(y - pad, 0, side - 1)) * side + std::clamp(x - pad, 0, side - 1)];
                argb[static_cast<size_t>(y) * padded + x] = ((texel & 1) != 0 ? 0xFF000000U : 0) | static_cast<uint32_t>(of_five_bits((texel >> 11) & 31)) << 16 |
                                                            static_cast<uint32_t>(of_five_bits((texel >> 6) & 31)) << 8 | of_five_bits((texel >> 1) & 31);
            }
        }
        std::vector<uint32_t> big(argb.size() * scale * scale);
        xbrz::scale(scale, argb.data(), big.data(), padded, padded, xbrz::ColorFormat::argbUnbuffered);
        // The lightest of its channels stands for a colour, so that the HUD's gold is as light as its white.
        const auto light = [](uint32_t c) { return std::max({ (c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF }); };
        constexpr int out = side * scale;
        std::vector<char> rgba(static_cast<size_t>(out) * out * 4);
        for (int y = 0; y < out; y++) {
            for (int x = 0; x < out; x++) {
                uint32_t c = big[static_cast<size_t>(y + pad * scale) * padded * scale + x + pad * scale];
                if (!as_drawn) {
                    c = (c & 0xFF000000U) | light(c) * 0x010101U;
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

    // The game's own hand as recompui is to draw it; nothing where the ROM was not read.
    std::string hand_image(bool closed) {
        static std::array<bool, 2> made{};
        const std::string name = closed ? "?/lua-hand-closed" : "?/lua-hand";
        const std::vector<uint16_t>& texels = a2ae_lua::game_font::hand(closed);
        if (texels.empty()) {
            return {};
        }
        if (!std::exchange(made.at(closed ? 1 : 0), true)) {
            std::vector<char> rgba;
            rgba.reserve(texels.size() * 4);
            for (const uint16_t texel : texels) {
                rgba.push_back(static_cast<char>(of_five_bits((texel >> 11) & 31)));
                rgba.push_back(static_cast<char>(of_five_bits((texel >> 6) & 31)));
                rgba.push_back(static_cast<char>(of_five_bits((texel >> 1) & 31)));
                rgba.push_back(static_cast<char>((texel & 1) != 0 ? 255 : 0));
            }
            recompui::queue_image_from_bytes_rgba32(name, rgba, a2ae_lua::game_font::hand_side, a2ae_lua::game_font::hand_side);
        }
        return name;
    }

    struct Panel; // stack.inc

    // A control the cursor can rest on: a button, or a row with a box at its right. It is told of the player's moves,
    // clicks, hovering and focus, and painted for how it stands. The mouse and the controller move one cursor, as in
    // sm64coopdx, so a control the mouse comes over takes the focus.
    class Item : public Element {
    public:
        enum class State : uint8_t { Idle, Hover, Down };

        std::function<void(State)> paint;
        std::function<void()> clicked;
        std::function<void(int)> turned;          // left (-1) or right (1): a slider's or a selection's value
        std::function<void(float, bool)> pressed; // the mouse's button went down at that x, or was dragged there
        std::function<bool(NavDirection)> moved;  // true where it took the move itself
        std::function<void()> refresh;            // its value again from where it is kept
        std::function<void()> each_frame;         // at each of the renderer's frames with its panel on top
        std::function<std::string()> about;       // what the panel of words says of it
        Panel* panel = nullptr; // the panel it is of, and its place there
        size_t row = 0;
        size_t column = 0;
        Element* pointed_at = this; // what of it the hand points at, or nothing
        Label* words = nullptr;     // of a row: its words at the left
        bool off = false;   // takes no clicks, and the cursor passes over it

        Item(ResourceId rid, Element* parent)
            : Element(rid, parent, recompui::Events(EventType::Click, EventType::Hover, EventType::Focus, EventType::Navigate, EventType::MouseButton, EventType::Drag)) {
            enable_focus();
            for (const NavDirection direction : { NavDirection::Up, NavDirection::Down, NavDirection::Left, NavDirection::Right }) {
                set_nav_none(direction);
            }
            set_display(recompui::Display::Flex);
            set_align_items(recompui::AlignItems::Center);
            set_position(recompui::Position::Relative);
            set_cursor(recompui::Cursor::Pointer);
            set_flex_shrink(0);
        }

        void repaint() {
            if (paint) {
                paint(off ? State::Idle : down ? State::Down : here ? State::Hover : State::Idle);
            }
        }
        // Where the mouse pressed it, for the click that follows; nothing for a click of A or Enter.
        std::optional<float> take_press() { return std::exchange(press_x, std::nullopt); }

    protected:
        void process_event(const Event& e) override;
        std::string_view get_type_name() override { return "LuaMenuItem"; }

    private:
        bool here = false; // the cursor is on it
        bool down = false;
        std::optional<float> press_x;
    };

    // What every panel stands on: told of the menu's actions (back, close, pages) and of each of the renderer's frames.
    class Stage : public Element {
    public:
        std::function<void(recompui::MenuAction)> action;
        std::function<void()> frame;

        Stage(ResourceId rid, Element* parent) : Element(rid, parent, recompui::Events(EventType::MenuAction, EventType::Update)) {}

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

        std::string_view get_type_name() override { return "LuaMenuStage"; }
    };

    // A line to type in. RmlUi's text box hears its keys before anything else does and keeps them from the elements
    // around it, so the stage would never hear Escape, Enter or the arrows while one has the focus. This one asks to
    // hear them itself, as an element is told of its own keys even after that, and says what the menu does with them.
    class TextBox : public Element {
    public:
        std::function<void(NavDirection)> moved;
        std::function<void()> entered;
        std::function<void(recompui::MenuAction)> action;

        TextBox(ResourceId rid, Element* parent)
            : Element(rid, parent, recompui::Events(EventType::Focus, EventType::Navigate, EventType::MenuAction), "input") {
            set_focusable(true);
            set_tab_index_auto();
            for (const NavDirection direction : { NavDirection::Up, NavDirection::Down, NavDirection::Left, NavDirection::Right }) {
                set_nav_none(direction);
            }
            if (has_game_font) {
                set_font_family(a2ae_lua::menu_font::family);
            }
            set_height(row_height);
            set_padding_left(6);
            set_padding_right(6);
            set_border_width(border);
            set_font_size(has_game_font ? text_size : plain_size);
            set_line_height(row_height - 2 * border);
            set_background_color(of(theme().idle.fill));
            set_border_color(of(theme().idle.edge));
            set_color(of(theme().idle.text));
            focus_style.set_border_color(of(theme().row_hover));
            add_style(&focus_style, recompui::focus_state);
        }

        // At each of the renderer's frames while it has the focus.
        void each_frame() {
            if (frames_to_end > 0 && --frames_to_end == 0) {
                press_end();
            }
        }

    protected:
        void process_event(const Event& e) override {
            switch (e.type) {
            case EventType::Focus: {
                const bool active = std::get<recompui::EventFocus>(e.variant).active;
                set_style_enabled(recompui::focus_state, active);
                if (active && !recompui::get_cont_active() && !get_input_text().empty()) {
                    // RmlUi keeps a text box's cursor where it was, at the start of a value given to it: End takes it to
                    // the end, where what is typed is to go. A controller types nothing. It is pressed some frames
                    // after (`each_frame`), as RmlUi fails on the key in a text box it has not laid out yet, as one
                    // that has the focus as its panel opens.
                    frames_to_end = 3;
                } else {
                    frames_to_end = 0;
                }
                break;
            }
            case EventType::Navigate:
                if (moved) {
                    moved(std::get<recompui::EventNavigate>(e.variant).direction);
                }
                break;
            case EventType::MenuAction: {
                const recompui::MenuAction which = std::get<recompui::EventMenuAction>(e.variant).action;
                if (which == recompui::MenuAction::Accept) {
                    if (entered) {
                        entered();
                    }
                } else if (which != recompui::MenuAction::Apply && action) { // a keyboard's F is Apply, and a letter here
                    action(which);
                }
                break;
            }
            default: break;
            }
        }

        std::string_view get_type_name() override { return "LuaMenuTextBox"; }

    private:
        Style focus_style;
        int frames_to_end = 0; // until the cursor is put at the text's end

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

    // A theme's colours for a button, or a selection's box, as it stands.
    const a2ae_lua::theme::Control& colors_of(Item::State state) {
        return state == Item::State::Hover ? theme().hover : state == Item::State::Down ? theme().down : theme().idle;
    }
