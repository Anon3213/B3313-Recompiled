// The menu's panels, each built from what the menu was given (Contents) and the program's settings.
// Part of lua_menu.cpp's anonymous namespace: lua_menu.cpp includes each file of this folder there, in order.

    std::string program_version; // set_version's

    a2ae_lua::overlay::Element* element_at(size_t at) {
        return at < view.contents.elements.size() ? &view.contents.elements[at] : nullptr;
    }

    ModRow* mod_of_id(const std::string& id) {
        const auto found = std::find_if(view.contents.mods.begin(), view.contents.mods.end(), [&id](const ModRow& mod) { return mod.id == id; });
        return found == view.contents.mods.end() ? nullptr : &*found;
    }

    // ---- A mod's own menu ----

    void add_element(Panel& panel, size_t at) {
        const auto& element = view.contents.elements[at];
        const std::string name = shown(element.name);
        // Changes the element as `change` does and tells the mod.
        const auto tell = [at](const auto& change) {
            if (auto* now = element_at(at); now != nullptr) {
                change(*now);
                act({ Action::What::Change, {}, *now, {}, {} });
            }
        };
        switch (element.kind) {
        case Kind::Text: {
            Label* label = paragraph(panel, name);
            panel.refreshes.emplace_back([label, at]() {
                if (const auto* now = element_at(at); now != nullptr) {
                    label->set_text(shown(now->name));
                }
            });
            break;
        }
        case Kind::Button:
            button(panel, name, [tell]() {
                sound(Sound::Choose);
                tell([](auto&) {});
            });
            break;
        case Kind::Checkbox:
            checkbox(panel, name, [at]() { return element_at(at) != nullptr && element_at(at)->checked; },
                     [tell](bool on) { tell([on](auto& now) { now.checked = on; }); });
            break;
        case Kind::Slider:
            slider(panel, name, { element.low, element.high, 1 }, [at]() { return element_at(at) != nullptr ? element_at(at)->value : 0; },
                   [](double value) { return number(value); }, [tell](double value) { tell([value](auto& now) { now.value = value; }); });
            break;
        case Kind::Inputbox: {
            TextBox* box = input(panel, name, element.text, [tell](TextBox* typed) {
                sound(Sound::Choose);
                tell([typed](auto& now) { now.text = typed->get_input_text().substr(0, now.most); });
            });
            panel.refreshes.emplace_back([box, at]() {
                if (const auto* now = element_at(at); now != nullptr && view.context.get_focused_element() != box) {
                    box->set_input_text(now->text);
                }
            });
            break;
        }
        default: break;
        }
    }

    void build_mod_menu(Panel& panel) {
        begin(panel, shown(panel.of_mod));
        std::vector<size_t> found;
        for (size_t at = 0; at < view.contents.elements.size(); at++) {
            if (view.contents.elements[at].mod == panel.of_mod) {
                found.push_back(at);
            }
        }
        const Part part = page_of(panel, found.size(), rows_on_a_page);
        for (size_t place = part.first; place < part.end; place++) {
            add_element(panel, found[place]);
        }
        page_buttons(panel);
        back_button(panel);
    }

    // The mods that gave a menu, by name, in the order they gave them.
    std::vector<std::string> mods_with_menus() {
        std::vector<std::string> names;
        for (const auto& element : view.contents.elements) {
            if (std::find(names.begin(), names.end(), element.mod) == names.end()) {
                names.push_back(element.mod);
            }
        }
        return names;
    }

    void build_mod_menus(Panel& panel) {
        begin(panel, "Mod Menus");
        const std::vector<std::string> names = mods_with_menus();
        const Part part = page_of(panel, names.size(), buttons_on_a_page);
        for (size_t at = part.first; at < part.end; at++) {
            button(panel, shown(names[at]), [name = names[at]]() { push(build_mod_menu, name); });
        }
        page_buttons(panel);
        back_button(panel);
    }

    // ---- The list of mods ----

    std::string words_for(const ModRow& mod) {
        std::string words = shown(mod.name);
        const auto add = [&words](const std::string& more) {
            if (!more.empty()) {
                words += "\n\n" + more;
            }
        };
        add(shown(mod.category));
        add(shown(mod.description));
        add(mod.note);
        add(partial_sentence(mod));
        add(cost_sentence(mod));
        if (mod.measured && mod.cost.average_ms >= slow_ms) {
            add("It slows the game.");
        }
        add(view.contents.switched);
        return words;
    }

    void build_mods(Panel& panel) {
        begin(panel, "Mods");
        begin_side(panel);
        if (view.contents.mods.empty()) {
            paragraph(panel, "No mods are in the mods folder.")->set_text_align(recompui::TextAlign::Center);
        }
        const Part part = page_of(panel, view.contents.mods.size(), rows_on_a_page);
        for (size_t at = part.first; at < part.end; at++) {
            const std::string id = view.contents.mods[at].id;
            const auto enabled = [id]() {
                const ModRow* mod = mod_of_id(id);
                return mod != nullptr && mod->enabled;
            };
            Item* row = checkbox(panel, shown(view.contents.mods[at].name), enabled, [id](bool on) {
                if (ModRow* mod = mod_of_id(id); mod != nullptr) {
                    mod->enabled = on; // until the game's thread answers
                    act({ Action::What::Switch, id, {}, {}, {} });
                }
            });
            row->about = [id]() {
                const ModRow* mod = mod_of_id(id);
                return mod == nullptr ? std::string{} : words_for(*mod);
            };
        }
        page_buttons(panel);
        back_button(panel);
    }

    // ---- Commands ----

    void run_command(std::string line) {
        line.erase(0, std::min(line.find_first_not_of(" /"), line.size()));
        if (!line.empty()) {
            act({ Action::What::Command, {}, {}, line, {} });
        }
    }

    void build_commands(Panel& panel) {
        begin(panel, "Commands");
        begin_side(panel);
        TextBox* box = input(panel, "Command", "", [](TextBox* typed) { run_command(typed->get_input_text()); });
        if (view.contents.commands.empty()) {
            paragraph(panel, "No mod gave a command.")->set_text_align(recompui::TextAlign::Center);
        }
        const Part part = page_of(panel, view.contents.commands.size(), buttons_on_a_page);
        for (size_t at = part.first; at < part.end; at++) {
            const auto& command = view.contents.commands[at];
            Item* item = button(panel, "/" + command.name, [name = command.name, box]() {
                if (recompui::get_cont_active()) {
                    run_command(name); // a controller types nothing: the command is run as it is
                } else {
                    box->set_input_text(name + " ");
                    box->focus();
                }
            });
            item->about = [words = "/" + command.name + "\n\n" + shown(command.description)]() { return words; };
        }
        page_buttons(panel);
        back_button(panel);
    }

    // ---- The log, as sm64coopdx's console: over the screen's upper half ----

    struct ConsoleLines {
        Element* list = nullptr;
        std::vector<Label*> labels;
        size_t had = 0; // how many of the lines ever logged it has had
        size_t at = 0;  // the line at the foot, as far as it was scrolled
        int to_foot = 0; // frames still to scroll to it, as a line's place is known only once it was laid out
    };

    void add_console_lines(ConsoleLines& lines) {
        const auto& log = view.contents.log;
        const size_t count = view.contents.log_count;
        const size_t first = count - log.size();
        const bool at_newest = lines.labels.empty() || lines.at + 1 == lines.labels.size();
        for (size_t which = std::max(lines.had, first); which < count; which++) {
            const auto& line = log[which - first];
            Label* label = text(view.context, lines.list, a2ae_lua::draw::unmarked(line.text), line.is_fault ? fault_color : words_color);
            label->set_white_space(recompui::WhiteSpace::Prewrap);
            lines.labels.push_back(label);
        }
        lines.had = count;
        while (lines.labels.size() > log.size()) { // the oldest go once there are more than the overlay keeps
            lines.list->remove_child(lines.labels.front());
            lines.labels.erase(lines.labels.begin());
            lines.at -= lines.at > 0 ? 1 : 0;
        }
        if (at_newest && !lines.labels.empty()) {
            lines.at = lines.labels.size() - 1;
            lines.to_foot = 2;
        }
    }

    void build_console(Panel& panel) {
        Element* frame = panel.frame;
        frame->set_left(0);
        frame->set_top(0);
        frame->set_width(100, recompui::Unit::Percent);
        frame->set_height(50, recompui::Unit::Percent);
        frame->set_background_color(console_fill);
        frame->set_padding(8);
        Item* whole = add_item(panel, frame);
        whole->set_width(100, recompui::Unit::Percent);
        whole->set_height(100, recompui::Unit::Percent);
        whole->pointed_at = nullptr;
        auto lines = std::make_shared<ConsoleLines>();
        lines->list = view.context.create_element<recompui::ScrollContainer>(whole, recompui::ScrollDirection::Vertical);
        lines->list->set_display(recompui::Display::Flex);
        lines->list->set_flex_direction(recompui::FlexDirection::Column);
        lines->list->set_gap(2);
        add_console_lines(*lines);
        whole->refresh = [lines]() { add_console_lines(*lines); };
        whole->each_frame = [lines]() {
            if (lines->to_foot > 0 && !lines->labels.empty()) {
                lines->to_foot--;
                lines->labels.back()->scroll_into_view();
            }
        };
        whole->moved = [lines](NavDirection direction) {
            constexpr size_t lines_a_step = 4;
            if (lines->labels.empty()) {
                return true;
            }
            // How many lines are seen at once, each as high as the newest.
            const float line = std::max(lines->labels.back()->get_client_height(), 1.0F);
            const auto seen = static_cast<size_t>(lines->list->get_client_height() / line);
            const size_t newest = lines->labels.size() - 1;
            if (direction == NavDirection::Up) {
                lines->at = std::max(lines->at - std::min(lines->at, lines_a_step), std::min(seen, newest));
                lines->labels[lines->at - std::min(seen, lines->at)]->scroll_into_view();
            } else if (direction == NavDirection::Down) {
                lines->at = std::min(lines->at + lines_a_step, newest);
                lines->labels[lines->at]->scroll_into_view();
            }
            return true;
        };
    }

    // ---- The program's settings ----

    // A description as a settings tab gives it, in RmlUi's markup, as plain words.
    std::string without_markup(const std::string& words) {
        std::string plain;
        for (size_t at = 0; at < words.size(); at++) {
            if (words[at] != '<') {
                plain += words[at];
                continue;
            }
            const size_t end = words.find('>', at);
            if (end == std::string::npos) {
                break;
            }
            if (words.compare(at, 3, "<br") == 0) {
                plain += '\n';
            }
            at = end;
        }
        return plain;
    }

    // Which of a tab's settings are shown and which can be used, as changing one may hide or disable another.
    std::string seen_of(const recomp::config::Config& config) {
        std::string seen;
        for (size_t at = 0; at < config.get_config_schema().options.size(); at++) {
            seen += config.is_config_option_hidden(at) ? 'h' : config.is_config_option_disabled(at) ? 'd' : 's';
        }
        return seen;
    }

    // A control for one of a tab's settings, which takes effect and is saved as it is changed.
    void add_setting(Panel& panel, recomp::config::Config& config, size_t at) {
        namespace settings = recomp::config;
        const settings::ConfigOption& option = config.get_config_schema().options[at];
        const std::string id = option.id;
        settings::Config* const tab = &config;
        Panel* const here = &panel;
        const auto set = [tab, here, id](settings::ConfigValueVariant value) {
            const std::string seen = seen_of(*tab);
            tab->update_option_value(id, std::move(value));
            tab->save_config();
            here->stale = here->stale || seen_of(*tab) != seen;
        };
        Item* item = nullptr;
        switch (option.type) {
        case settings::ConfigOptionType::Enum: {
            const auto among = std::get<settings::ConfigOptionEnum>(option.variant).options;
            if (among.empty()) {
                return;
            }
            Choices choices;
            choices.count = among.size();
            choices.value = [tab, id, among]() -> size_t {
                const auto value = std::get<uint32_t>(tab->get_option_value(id));
                const auto found = std::find_if(among.begin(), among.end(), [value](const auto& choice) { return choice.value == value; });
                return found == among.end() ? 0 : static_cast<size_t>(found - among.begin());
            };
            choices.name = [among](size_t which) { return among[which].name; };
            choices.allowed = [tab, at](size_t which) { return !tab->get_enum_option_disabled(at, static_cast<uint32_t>(which)); };
            item = selection(panel, option.name, choices, [among, set](size_t which) { set(among[which].value); });
            break;
        }
        case settings::ConfigOptionType::Number: {
            const auto& range = std::get<settings::ConfigOptionNumber>(option.variant);
            item = slider(panel, option.name, { range.min, range.max, range.step }, [tab, id]() { return std::get<double>(tab->get_option_value(id)); },
                          [decimals = range.precision, percent = range.percent](double value) { return number(value, decimals, percent); },
                          [set](double value) { set(value); });
            break;
        }
        case settings::ConfigOptionType::Bool:
            item = checkbox(panel, option.name, [tab, id]() { return std::get<bool>(tab->get_option_value(id)); }, [set](bool on) { set(on); });
            break;
        default: return;
        }
        item->off = config.is_config_option_disabled(at);
        item->about = [tab, at]() {
            const std::string details = tab->get_enum_option_details(at);
            return without_markup(tab->get_option(at).description) + (details.empty() ? "" : "\n\n" + details);
        };
    }

    void build_settings(Panel& panel, const std::string& title, recomp::config::Config& config) {
        begin(panel, title);
        begin_side(panel);
        std::vector<size_t> visible;
        for (size_t at = 0; at < config.get_config_schema().options.size(); at++) {
            if (!config.is_config_option_hidden(at)) {
                visible.push_back(at);
            }
        }
        const Part part = page_of(panel, visible.size(), rows_on_a_page);
        for (size_t place = part.first; place < part.end; place++) {
            add_setting(panel, config, visible[place]);
        }
        page_buttons(panel);
        back_button(panel);
    }

    void build_display(Panel& panel) {
        build_settings(panel, "Display", recompui::config::get_graphics_config());
    }

    void build_sound(Panel& panel) {
        build_settings(panel, "Sound", recompui::config::get_sound_config());
    }

    // One of the menu's own settings, kept in the General tab.
    void add_general(Panel& panel, const char* id) {
        recomp::config::Config& config = recompui::config::get_general_config();
        const auto& places = config.get_config_schema().options_by_id;
        if (const auto found = places.find(id); found != places.end()) {
            add_setting(panel, config, found->second);
        }
    }

    void build_look(Panel& panel) {
        begin(panel, "Menu");
        add_general(panel, a2ae_lua::theme::centered_option);
        add_general(panel, a2ae_lua::theme::theme_option);
        back_button(panel);
    }

    // The program's own settings menu on its tab for the controls, in this menu's place.
    void open_controls() {
        sound(Sound::Choose);
        act({ Action::What::Close, {}, {}, {}, {} });
        recompui::hide_context(view.context);
        recompui::config::set_tab(recompui::config::controls::id);
        recompui::config::open();
    }

    // ---- The first panels ----

    void build_info(Panel& panel) {
        begin(panel, "Information");
        const std::string words = "B3313 Recompiled lets you play B3313, a Super Mario 64 ROM hack, without an emulator.\n\n"
                                  "You can play online with B3313 Extended Multiplayer and use Lua mods made for sm64coopdx.\n\n"
                                  "Version ";
        paragraph(panel, words + program_version)->set_text_align(recompui::TextAlign::Center);
        back_button(panel);
    }

    void build_misc(Panel& panel) {
        begin(panel, "Misc");
        add_general(panel, a2ae_lua::theme::popups_off_option);
        button(panel, "Menu Options", []() { push(build_look); });
        button(panel, "Console", []() { push(build_console); });
        button(panel, "Information", []() { push(build_info); });
        back_button(panel);
    }

    void build_options(Panel& panel) {
        begin(panel, "Options");
        button(panel, "Controls", open_controls);
        button(panel, "Display", []() { push(build_display); });
        button(panel, "Sound", []() { push(build_sound); });
        button(panel, "Misc", []() { push(build_misc); });
        back_button(panel);
    }

    void build_quit(Panel& panel) {
        begin(panel, "Quit");
        paragraph(panel, "Are you sure you want to quit?")->set_text_align(recompui::TextAlign::Center);
        Element* pair = pair_in(panel);
        Item* no = button_in(panel, pair, "No", Way::Back, false, pop);
        Item* yes = button_in(panel, pair, "Yes", Way::On, true, []() { ultramodern::quit(); });
        no->set_width(pair_share, recompui::Unit::Percent);
        yes->set_width(pair_share, recompui::Unit::Percent);
    }

    // The program's mark, at the foot of the first panel.
    void add_brand(Panel& panel) {
        Element* brand = view.context.create_element<Element>(panel.frame);
        brand->set_position(recompui::Position::Absolute);
        brand->set_left(0);
        brand->set_right(0);
        brand->set_bottom(panel_padding);
        brand->set_display(recompui::Display::Flex);
        brand->set_justify_content(recompui::JustifyContent::Center);
        brand->set_align_items(recompui::AlignItems::Center);
        brand->set_gap(12);
        brand->set_pointer_events(recompui::PointerEvents::None);
        auto* icon = view.context.create_element<recompui::Svg>(brand, "icons/B3313.svg");
        icon->set_width(48);
        icon->set_height(48);
        text(view.context, brand, "B3313 Recompiled");
        text(view.context, brand, program_version, faint_color);
    }

    void build_pause(Panel& panel) {
        begin(panel, "Pause");
        Element* pair = pair_in(panel);
        button_in(panel, pair, "Mods", Way::On, false, []() { push(build_mods); })->set_width(pair_share, recompui::Unit::Percent);
        button_in(panel, pair, "Commands", Way::On, true, []() { push(build_commands); })->set_width(pair_share, recompui::Unit::Percent);
        button(panel, "Options", []() { push(build_options); });
        // One mod's menu by its name, or a panel of them.
        if (const std::vector<std::string> names = mods_with_menus(); names.size() == 1) {
            button(panel, shown(names.front()), [name = names.front()]() { push(build_mod_menu, name); });
        } else if (!names.empty()) {
            button(panel, "Mod Menus", []() { push(build_mod_menus); });
        }
        button(panel, "Resume", []() { act({ Action::What::Close, {}, {}, {}, {} }); });
        button(panel, "Quit", []() { push(build_quit); }, Way::Back);
        add_brand(panel);
    }
