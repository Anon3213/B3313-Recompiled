// The panels, one over another, the cursor that moves in them, and what they are put together from.
// Part of lua_menu.cpp's anonymous namespace: lua_menu.cpp includes each file of this folder there, in order.
//
// An element may not be taken away while it handles its own click, so nothing is ever unmade there: what a click
// changes is noted (a panel `stale`, one to be `removed`) and done at the renderer's next frame (`frame`).

    struct Panel {
        std::function<void(Panel&)> build;
        std::function<void()> left; // done as the player leaves it, unless what they did there took its place
        std::string of_mod; // the mod whose menu it is, by name, if it is one's

        Element* frame = nullptr;
        Element* body = nullptr;
        Element* side = nullptr; // the panel of words at the right, where it has one
        Label* side_words = nullptr;
        std::string side_shown;
        std::vector<std::vector<Element*>> rows; // what the cursor can rest on
        std::vector<Item*> items;
        std::vector<std::function<void()>> refreshes; // of what is no Item

        size_t row = 0; // where the cursor is, or was when a panel came over this one
        size_t column = 0;
        size_t page = 0;
        size_t pages = 1;
        size_t page_row = 0; // the row of the buttons that turn the page, with more than one
        int turned = 0;      // the way its page was just turned, for the cursor to go to that button
        bool stale = false;  // to be built again
        bool of_base = false; // it asks what RecompFrontend does, which may take it away (ask.inc)
        bool shows_binds = false; // a list of one device's binds, built again when that device changes (controls.inc)
    };

    struct Menu {
        ContextId context = ContextId::null();
        Contents contents;
        std::string shape; // what of the contents the panels are built from (shape_of)

        Stage* stage = nullptr;
        std::vector<std::unique_ptr<Panel>> stack;
        std::unique_ptr<Panel> removed; // sliding out, and taken away once it has
        bool sliding = false;
        Clock::time_point slide_began{};

        Item* at = nullptr;  // what the cursor is on, or nothing
        bool mouse = false;  // the mouse moved it there
        bool placing = false; // it is yet to come to where its panel has it
        bool typing = false; // a text box has the keys
        const Item* awaiting = nullptr; // the box a key or button is waited for, to bind it (controls.inc)
        std::array<Element*, 2> hands{}; // open and closed, where the game's were read
        int mouse_x = 0;                 // where the mouse last was
        int mouse_y = 0;
        const a2ae_lua::theme::Theme* built_theme = nullptr; // the theme and place the panels were built in
        bool built_centered = false;
    } view;

    Panel& top() {
        return *view.stack.back();
    }

    void menu_action(recompui::MenuAction action);

    bool can_rest_on(const Element* element) {
        const auto* item = dynamic_cast<const Item*>(element);
        return item == nullptr || !item->off;
    }

    // The cursor to where the panel has it, or the next place it can be.
    void place_cursor(Panel& panel) {
        if (panel.rows.empty()) {
            return;
        }
        panel.row = std::min(panel.row, panel.rows.size() - 1);
        panel.column = std::min(panel.column, panel.rows[panel.row].size() - 1);
        while (!can_rest_on(panel.rows[panel.row][panel.column]) && panel.row + 1 < panel.rows.size()) {
            panel.row++;
            panel.column = 0;
        }
        Element* const element = panel.rows[panel.row][panel.column];
        view.context.set_autofocus_element(element);
        element->focus();
        view.placing = true;
    }

    // Up and down to the nearest row there, left and right within one.
    void move_cursor(NavDirection direction) {
        Panel& panel = top();
        view.mouse = false;
        if (view.sliding || panel.rows.empty()) {
            return;
        }
        // A step back is one of SIZE_MAX, which wraps past the first to a place no row has.
        const size_t way = direction == NavDirection::Down || direction == NavDirection::Right ? 1 : SIZE_MAX;
        if (direction == NavDirection::Left || direction == NavDirection::Right) {
            const size_t to = panel.column + way;
            if (to < panel.rows[panel.row].size() && can_rest_on(panel.rows[panel.row][to])) {
                panel.column = to;
                place_cursor(panel);
            }
            return;
        }
        for (size_t row = panel.row + way; row < panel.rows.size(); row += way) {
            const std::vector<Element*>& there = panel.rows[row];
            const size_t column = std::min(panel.column, there.size() - 1);
            for (size_t tried = 0; tried < there.size(); tried++) {
                const size_t candidate = (column + tried) % there.size();
                if (can_rest_on(there[candidate])) {
                    panel.row = row;
                    panel.column = candidate;
                    place_cursor(panel);
                    return;
                }
            }
        }
    }

    void Item::process_event(const Event& e) {
        switch (e.type) {
        case EventType::Click:
            if (!press_x.has_value()) {
                view.mouse = false;
            }
            if (!off && !view.sliding && clicked) {
                clicked();
            }
            press_x.reset();
            break;
        case EventType::MouseButton: {
            const auto& button = std::get<recompui::EventMouseButton>(e.variant);
            if (button.button != recompui::MouseButton::Left || off || view.sliding) {
                break;
            }
            down = button.pressed;
            if (down) {
                press_x = button.x;
                if (pressed) {
                    pressed(button.x, false);
                }
            }
            repaint();
            break;
        }
        case EventType::Drag:
            if (!off && pressed) {
                pressed(std::get<recompui::EventDrag>(e.variant).x, true);
            }
            break;
        case EventType::Hover:
            if (std::get<recompui::EventHover>(e.variant).active) {
                view.mouse = true;
                if (!view.typing && !off) {
                    focus();
                }
            } else {
                down = false;
                press_x.reset();
                if (here && view.mouse) {
                    blur();
                }
                repaint();
            }
            break;
        case EventType::Focus:
            here = std::get<recompui::EventFocus>(e.variant).active;
            if (here && panel != &top()) {
                view.placing = true; // RmlUi gives a panel just covered the focus, which is not to move its cursor
            } else if (here) {
                view.at = this;
                panel->row = row;
                panel->column = column;
            } else if (view.at == this) {
                view.at = nullptr;
            }
            repaint();
            break;
        case EventType::Navigate: {
            const NavDirection direction = std::get<recompui::EventNavigate>(e.variant).direction;
            if (view.sliding || (moved && moved(direction))) {
                break;
            }
            if (turned && !off && (direction == NavDirection::Left || direction == NavDirection::Right)) {
                view.mouse = false;
                turned(direction == NavDirection::Right ? 1 : -1);
            } else {
                move_cursor(direction);
            }
            break;
        }
        default: break;
        }
    }

    // No key or button is waited for any more: the next one pressed would be bound, in the game too.
    void stop_awaiting() {
        if (view.awaiting != nullptr) {
            recompinput::binding::stop_scanning();
            view.awaiting = nullptr;
        }
    }

    void remove_panel(Panel& panel) {
        const auto has = [&panel](const Item* item) { return std::find(panel.items.begin(), panel.items.end(), item) != panel.items.end(); };
        if (has(view.at)) {
            view.at = nullptr;
        }
        if (has(view.awaiting)) {
            stop_awaiting();
        }
        for (Element* element : { panel.frame, panel.side }) {
            if (element != nullptr) {
                view.stage->remove_child(element);
            }
        }
        panel.frame = nullptr;
        panel.side = nullptr;
        panel.side_words = nullptr;
        panel.side_shown.clear();
    }

    void build_panel(Panel& panel) {
        remove_panel(panel);
        panel.rows.clear();
        panel.items.clear();
        panel.refreshes.clear();
        panel.pages = 1;
        panel.stale = false;
        panel.frame = view.context.create_element<Element>(view.stage);
        panel.frame->set_position(recompui::Position::Absolute);
        panel.build(panel);
        if (const int turned = std::exchange(panel.turned, 0); turned != 0 && panel.pages > 1) {
            // The button of the way turned, or the other at the list's end.
            const size_t wanted = turned > 0 ? 1 : 0;
            panel.row = panel.page_row;
            panel.column = can_rest_on(panel.rows[panel.page_row][wanted]) ? wanted : 1 - wanted;
        }
        for (Item* item : panel.items) {
            item->repaint();
        }
    }

    void make_all_stale() {
        for (const auto& panel : view.stack) {
            panel->stale = true;
        }
    }

    void slide() {
        view.sliding = true;
        view.slide_began = Clock::now();
    }

    // A panel over the one shown, coming down upon it as that one goes down.
    void push(std::function<void(Panel&)> build, const std::string& of_mod = {}, std::function<void()> left = {}) {
        auto panel = std::make_unique<Panel>();
        panel->build = std::move(build);
        panel->left = std::move(left);
        panel->of_mod = of_mod;
        Panel& made = *panel;
        const bool first = view.stack.empty();
        view.stack.push_back(std::move(panel));
        build_panel(made);
        place_cursor(made);
        if (!first) {
            made.frame->set_translate_2D(0, -100, recompui::Unit::Percent);
            sound(Sound::Choose);
            slide();
        }
    }

    void ask_to_quit(); // ask.inc

    // Back to the panel before, or out of the menu from the first, which on the start screen asks to quit.
    void pop() {
        if (const std::function<void()> left = std::exchange(top().left, {})) {
            left();
        }
        if (view.stack.size() < 2) {
            if (view.contents.before_game) {
                ask_to_quit();
            } else {
                act({ Action::What::Close, {}, {}, {}, {} });
            }
            return;
        }
        sound(Sound::Choose);
        view.removed = std::move(view.stack.back());
        view.stack.pop_back();
        top().frame->set_display(recompui::Display::Block);
        top().frame->set_translate_2D(0, 100, recompui::Unit::Percent);
        slide();
        place_cursor(top());
    }

    // ---- What a panel is put together from ----

    // A title in letters of the theme's four colours by turns, in the game's HUD letters where it has them all (the US
    // game has no J, Q, V, X or Z), else in its dialog font.
    void title_of(Panel& panel, std::string words, float room) {
        std::transform(words.begin(), words.end(), words.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        ContextId context = view.context;
        Element* title = context.create_element<Element>(panel.frame);
        title->set_position(recompui::Position::Absolute);
        title->set_left(panel_padding);
        title->set_right(panel_padding);
        title->set_top(panel_padding);
        title->set_height(title_height);
        title->set_display(recompui::Display::Flex);
        title->set_justify_content(recompui::JustifyContent::Center);
        title->set_align_items(recompui::AlignItems::Center);
        title->set_pointer_events(recompui::PointerEvents::None);
        const auto& letters = view.contents.art->letters;
        const bool in_hud = std::all_of(words.begin(), words.end(), [&letters](char c) { return c == ' ' || letters.count(c) != 0; });
        const auto count = static_cast<float>(std::max<size_t>(words.size(), 1));
        // The game sets its HUD letters 12 of their 16 texels apart; its dialog's capitals are about 7 of 16 wide.
        const float spread = in_hud ? 12.0F / 16 : 7.0F / 16;
        const float side = std::min(title_letter * (words.size() > 15 ? 0.9F : 1), room / (count * spread));
        const bool as_drawn = in_hud && theme().hud_titles_as_drawn;
        for (size_t at = 0; at < words.size(); at++) {
            const Color color = theme().hud_titles_as_drawn ? Color{ 255, 255, 255, 255 } : of(theme().title.at(at % theme().title.size()));
            if (words[at] == ' ') {
                Element* space = context.create_element<Element>(title);
                space->set_width(side / 2);
                space->set_flex_shrink(0);
            } else if (in_hud) {
                Element* letter = context.create_element<recompui::Image>(title, hud_image(letters.at(words[at]), as_drawn));
                letter->set_width(side);
                letter->set_height(side);
                letter->set_margin_left(-side / 8);
                letter->set_margin_right(-side / 8);
                letter->set_flex_shrink(0);
                letter->set_image_color(color);
            } else {
                text(context, title, std::string(1, words[at]), color, side / text_size);
            }
        }
    }

    // The panel itself with its title: at the screen's left from top to bottom, or in its middle.
    void begin(Panel& panel, const std::string& title) {
        const bool centered = a2ae_lua::theme::centered();
        Element* frame = panel.frame;
        const float width = panel_width * (centered ? centered_wider : 1);
        frame->set_width(width);
        frame->set_height(centered ? centered_height : 100, recompui::Unit::Percent);
        frame->set_top(centered ? (100 - centered_height) / 2 : 0, recompui::Unit::Percent);
        if (centered) {
            frame->set_left(50, recompui::Unit::Percent);
            frame->set_margin_left(-width / 2);
        } else {
            frame->set_left(0);
        }
        frame->set_background_color(of(theme().panel));
        if (a2ae_lua::theme::gradients()) {
            constexpr float gradient_foot = 0.55F; // of the panel's colour, at its bottom
            frame->set_decorator_vertical_gradient(of(theme().panel), dimmed(of(theme().panel), gradient_foot));
        }
        frame->set_border_width(panel_edge);
        frame->set_border_color(of(theme().panel_edge));
        frame->set_padding(panel_padding);
        title_of(panel, title, width - panel_width + inner_width);
        panel.body = view.context.create_element<Element>(frame);
        panel.body->set_display(recompui::Display::Flex);
        panel.body->set_flex_direction(recompui::FlexDirection::Column);
        panel.body->set_justify_content(recompui::JustifyContent::Center);
        panel.body->set_gap(gap);
        panel.body->set_height(100, recompui::Unit::Percent);
    }

    // The panel of words at the screen's right, which says what the cursor is on.
    void begin_side(Panel& panel) {
        panel.side = view.context.create_element<Element>(view.stage);
        Element* side = panel.side;
        side->set_position(recompui::Position::Absolute);
        side->set_opacity(0); // until the cursor is on something it has words for
        side->set_right(0);
        side->set_top(0);
        side->set_width(side_width);
        side->set_height(100, recompui::Unit::Percent);
        side->set_background_color(of(theme().panel));
        side->set_border_width(panel_edge);
        side->set_border_color(of(theme().panel_edge));
        side->set_padding(panel_padding);
        side->set_display(recompui::Display::Flex);
        side->set_flex_direction(recompui::FlexDirection::Column);
        side->set_justify_content(recompui::JustifyContent::Center);
        panel.side_words = text(view.context, side, "");
        panel.side_words->set_white_space(recompui::WhiteSpace::Preline);
        panel.side_words->set_flex_shrink(1);
    }

    Label* paragraph(Panel& panel, const std::string& words) {
        Label* label = text(view.context, panel.body, words);
        label->set_white_space(recompui::WhiteSpace::Preline);
        return label;
    }

    // A place for the cursor, in a row of its own or beside the last one made.
    Item* add_item(Panel& panel, Element* parent, bool beside = false) {
        Item* item = view.context.create_element<Item>(parent);
        if (!beside || panel.rows.empty()) {
            panel.rows.emplace_back();
        }
        item->panel = &panel;
        item->row = panel.rows.size() - 1;
        item->column = panel.rows.back().size();
        panel.rows.back().push_back(item);
        panel.items.push_back(item);
        return item;
    }

    // Two controls side by side.
    Element* pair_in(Panel& panel) {
        Element* pair = view.context.create_element<Element>(panel.body);
        pair->set_display(recompui::Display::Flex);
        pair->set_justify_content(recompui::JustifyContent::SpaceBetween);
        pair->set_flex_shrink(0);
        return pair;
    }

    // A button that goes on, or a darker one that goes back.
    enum class Way : uint8_t { On, Back };

    Item* button_in(Panel& panel, Element* parent, const std::string& words, Way way, bool beside, std::function<void()> clicked) {
        Item* item = add_item(panel, parent, beside);
        item->set_height(a2ae_lua::theme::centered() ? centered_button_height : button_height);
        item->set_justify_content(recompui::JustifyContent::Center);
        item->set_border_width(border);
        item->set_padding_left(8);
        item->set_padding_right(8);
        Label* label = line_of(view.context, item, words, of(theme().idle.text));
        item->paint = [item, label, way](Item::State state) {
            const auto& control = colors_of(state);
            float dim = item->off ? back_dim : 1;
            if (way == Way::Back && state == Item::State::Idle) {
                dim *= back_dim;
            }
            item->set_background_color(dimmed(of(control.fill), dim));
            item->set_border_color(dimmed(of(control.edge), dim));
            label->set_color(dimmed(of(control.text), item->off ? back_dim : 1));
            const float shift = state == Item::State::Hover ? -1.0F : state == Item::State::Down ? 1.0F : 0.0F;
            label->set_translate_2D(shift, shift);
        };
        item->clicked = std::move(clicked);
        return item;
    }

    Item* button(Panel& panel, const std::string& words, std::function<void()> clicked, Way way = Way::On) {
        return button_in(panel, panel.body, words, way, false, std::move(clicked));
    }

    void back_button(Panel& panel) {
        button(panel, "Back", pop, Way::Back);
    }

    // A row: its words at the left, and a box of its own at the right.
    struct RowParts {
        Item* item = nullptr;
        Label* words = nullptr;
        Element* box = nullptr;
        Label* in_box = nullptr;
    };

    RowParts row_in(Panel& panel, const std::string& words, bool square = false) {
        RowParts made;
        made.item = add_item(panel, panel.body);
        made.item->set_height(row_height);
        made.item->set_justify_content(recompui::JustifyContent::SpaceBetween);
        made.words = line_of(view.context, made.item, words, words_color);
        made.words->set_flex(1, 1);
        made.item->words = made.words;
        made.box = view.context.create_element<Element>(made.item);
        if (square) {
            made.box->set_width(row_height);
        } else {
            made.box->set_width(box_share, recompui::Unit::Percent);
        }
        made.box->set_height(row_height);
        made.box->set_flex_shrink(0);
        made.box->set_border_width(border);
        made.box->set_position(recompui::Position::Relative);
        made.box->set_display(recompui::Display::Flex);
        made.box->set_align_items(recompui::AlignItems::Center);
        made.box->set_justify_content(recompui::JustifyContent::Center);
        made.item->pointed_at = made.box;
        return made;
    }

    void paint_row(const RowParts& row, Item::State state) {
        const bool idle = state == Item::State::Idle;
        row.words->set_color(row.item->off ? disabled_color : idle ? words_color : pointed_color);
        row.box->set_border_color(row.item->off ? disabled_color : of(idle ? theme().row_edge : theme().row_hover));
    }

    Item* checkbox(Panel& panel, const std::string& words, const std::function<bool()>& value, std::function<void(bool)> changed) {
        const RowParts row = row_in(panel, words, true);
        Element* mark = view.context.create_element<Element>(row.box);
        mark->set_width(mark_side);
        mark->set_height(mark_side);
        row.item->paint = [row, mark, value](Item::State state) {
            paint_row(row, state);
            mark->set_background_color(!value() ? transparent : row.item->off ? disabled_color : of(theme().row_fill));
        };
        row.item->refresh = [item = row.item]() { item->repaint(); };
        row.item->clicked = [item = row.item, value, changed = std::move(changed)]() {
            changed(!value());
            item->repaint();
        };
        return row.item;
    }

    // What a selection chooses among: how many, which it is, each one's name, and whether it may be chosen.
    struct Choices {
        size_t count = 0;
        std::function<size_t()> value;
        std::function<std::string(size_t)> name;
        std::function<bool(size_t)> allowed;
    };

    // One of several, each in turn: a click at the box's left half or Left goes to the one before, else to the next.
    Item* selection(Panel& panel, const std::string& words, const Choices& choices, std::function<void(size_t)> changed) {
        RowParts row = row_in(panel, words);
        const auto arrow = [&row](const char* sign) {
            Label* label = text(view.context, row.box, sign, of(theme().idle.text));
            label->set_margin_left(6);
            label->set_margin_right(6);
            return label;
        };
        Label* before = arrow("<");
        row.in_box = line_of(view.context, row.box, "", of(theme().idle.text));
        row.in_box->set_flex(1, 1);
        row.in_box->set_text_align(recompui::TextAlign::Center);
        Label* after = arrow(">");
        row.item->paint = [row, before, after, choices](Item::State state) {
            paint_row(row, state);
            const auto& control = colors_of(state);
            const float dim = row.item->off ? back_dim : 1;
            row.box->set_background_color(dimmed(of(control.fill), dim));
            row.box->set_border_color(dimmed(of(control.edge), dim));
            for (Label* label : { before, row.in_box, after }) {
                label->set_color(dimmed(of(control.text), dim));
            }
            row.in_box->set_text(choices.name(choices.value()));
        };
        row.item->refresh = [item = row.item]() { item->repaint(); };
        row.item->turned = [item = row.item, choices, changed = std::move(changed)](int way) {
            size_t to = choices.value();
            for (size_t tried = 0; tried < choices.count; tried++) {
                to = (to + (way > 0 ? 1 : choices.count - 1)) % choices.count;
                if (choices.allowed(to)) {
                    changed(to);
                    break;
                }
            }
            item->repaint();
        };
        row.item->clicked = [row]() {
            const std::optional<float> x = row.item->take_press();
            const float middle = row.box->get_absolute_left() + row.box->get_client_width() / 2;
            row.item->turned(x.has_value() && *x < middle ? -1 : 1);
        };
        return row.item;
    }

    struct Scale {
        double low = 0, high = 0, step = 1;
    };

    Item* slider(Panel& panel, const std::string& words, Scale scale, const std::function<double()>& value, std::function<std::string(double)> name,
                 std::function<void(double)> changed) {
        if (scale.step <= 0) {
            scale.step = 1;
        }
        RowParts row = row_in(panel, words);
        Element* fill = view.context.create_element<Element>(row.box);
        fill->set_position(recompui::Position::Absolute);
        fill->set_left(0);
        fill->set_top(0);
        fill->set_height(100, recompui::Unit::Percent);
        row.in_box = text(view.context, row.box, "");
        row.in_box->set_position(recompui::Position::Relative); // over the fill
        row.item->set_drag(recompui::Drag::Drag);
        row.item->paint = [row, fill, scale, value, name = std::move(name)](Item::State state) {
            paint_row(row, state);
            const double span = scale.high - scale.low;
            const double share = span > 0 ? std::clamp((value() - scale.low) / span, 0.0, 1.0) : 0;
            fill->set_width(static_cast<float>(share * 100), recompui::Unit::Percent);
            // Darker than sm64coopdx's, so that the value's words are read over it.
            fill->set_background_color(dimmed(row.item->off ? disabled_color : of(theme().row_fill), slider_dim));
            row.in_box->set_text(name(value()));
        };
        row.item->refresh = [item = row.item]() { item->repaint(); };
        const auto set = [item = row.item, scale, value, changed = std::move(changed)](double to) {
            to = std::clamp(scale.low + std::round((to - scale.low) / scale.step) * scale.step, scale.low, scale.high);
            if (to != value()) {
                changed(to);
                item->repaint();
            }
        };
        row.item->turned = [scale, value, set](int way) { set(value() + way * scale.step); };
        row.item->pressed = [row, scale, set](float x, bool dragged) {
            const float left = row.box->get_absolute_left();
            const float width = row.box->get_client_width();
            if (width > 0 && (dragged || x >= left)) {
                set(scale.low + std::clamp((x - left) / width, 0.0F, 1.0F) * (scale.high - scale.low));
            }
        };
        return row.item;
    }

    TextBox* input(Panel& panel, const std::string& words, const std::string& value, std::function<void(TextBox*)> entered) {
        Element* line = view.context.create_element<Element>(panel.body);
        line->set_display(recompui::Display::Flex);
        line->set_justify_content(recompui::JustifyContent::SpaceBetween);
        line->set_align_items(recompui::AlignItems::Center);
        line->set_height(row_height);
        line->set_flex_shrink(0);
        line_of(view.context, line, words, words_color)->set_flex(1, 1);
        TextBox* box = view.context.create_element<TextBox>(line);
        box->set_width(box_share, recompui::Unit::Percent);
        box->set_input_text(value);
        box->action = menu_action;
        box->entered = [box, entered = std::move(entered)]() { entered(box); };
        panel.rows.push_back({ box });
        box->moved = [row = panel.rows.size() - 1](NavDirection direction) {
            if (direction == NavDirection::Up || direction == NavDirection::Down) { // the others are the line's own
                top().row = row;
                top().column = 0;
                move_cursor(direction);
            }
        };
        return box;
    }

    // The part of a list that the panel's page shows.
    struct Part {
        size_t first, end;
    };

    Part page_of(Panel& panel, size_t count, size_t on_a_page) {
        panel.pages = std::max<size_t>((count + on_a_page - 1) / on_a_page, 1);
        panel.page = std::min(panel.page, panel.pages - 1);
        const size_t first = panel.page * on_a_page;
        return { first, std::min(first + on_a_page, count) };
    }

    void turn_page(Panel& panel, bool on) {
        if (on ? panel.page + 1 < panel.pages : panel.page > 0) {
            panel.page = on ? panel.page + 1 : panel.page - 1;
            panel.turned = on ? 1 : -1;
            panel.stale = true;
        }
    }

    // The buttons that turn the page, with its number between them; nothing for a list of one page.
    void page_buttons(Panel& panel) {
        if (panel.pages < 2) {
            return;
        }
        Element* pair = pair_in(panel);
        pair->set_align_items(recompui::AlignItems::Center);
        Panel* const turning = &panel;
        Item* before = button_in(panel, pair, "<", Way::On, false, [turning]() { turn_page(*turning, false); });
        text(view.context, pair, std::to_string(panel.page + 1) + "/" + std::to_string(panel.pages));
        Item* after = button_in(panel, pair, ">", Way::On, true, [turning]() { turn_page(*turning, true); });
        for (Item* item : { before, after }) {
            item->set_width(page_button_width);
            item->set_height(row_height);
        }
        before->off = panel.page == 0;
        after->off = panel.page + 1 == panel.pages;
        panel.page_row = panel.rows.size() - 1;
    }
