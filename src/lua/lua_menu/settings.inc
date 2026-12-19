// The panels of the program's settings, each a list of one of RecompFrontend's groups of them.
// Part of lua_menu.cpp's anonymous namespace: lua_menu.cpp includes each file of this folder there, in order.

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

    const a2ae_lua::risky::Setting* risk_of(const std::string& id) {
        const auto& all = a2ae_lua::risky::settings;
        const auto found = std::find_if(all.begin(), all.end(), [&id](const auto& risk) { return id == risk.option; });
        return found == all.end() ? nullptr : &*found;
    }

    // The value a setting has at a first start.
    recomp::config::ConfigValueVariant first_value(const recomp::config::Config& config, const std::string& id) {
        if (const auto* const risk = risk_of(id); risk != nullptr) {
            return risk->safe;
        }
        return std::visit([](const auto& kind) -> recomp::config::ConfigValueVariant { return kind.default_value; }, config.get_option(id).variant);
    }

    bool at_first_value(const recomp::config::Config& config, const std::string& id) {
        return config.get_option_value(id) == first_value(config, id);
    }

    // Does `then`, which takes a risky setting away from its safe value, after asking the player the first time.
    void at_own_risk(const a2ae_lua::risky::Setting& risk, std::function<void()> then) {
        recomp::config::Config& general = recompui::config::get_general_config();
        if (std::get<bool>(general.get_option_value(risk.warned))) {
            then();
            return;
        }
        ask({ "Warning", std::string{ risk.words } + "\n\nSwitch anyway?", "Yes", "No",
              [warned = risk.warned, then = std::move(then)]() {
                  recomp::config::Config& kept = recompui::config::get_general_config();
                  kept.update_option_value(warned, true);
                  kept.save_config();
                  then();
              },
              {} });
    }

    // Tabs with a change not yet written to their file: a slider dragged changes its setting at each step, which
    // takes effect at once, and is written once it has been still a while (`save_settings_when_still`), or as the
    // menu closes or the game quits.
    std::vector<recomp::config::Config*> unsaved;
    Clock::time_point changed_last{};
    constexpr auto still_for = std::chrono::milliseconds(250);

    void save_later(recomp::config::Config* tab) {
        if (std::find(unsaved.begin(), unsaved.end(), tab) == unsaved.end()) {
            unsaved.push_back(tab);
        }
        changed_last = Clock::now();
    }

    void save_settings_now() {
        for (recomp::config::Config* tab : std::exchange(unsaved, {})) {
            tab->save_config();
        }
    }

    // At each of the menu's frames.
    void save_settings_when_still() {
        if (!unsaved.empty() && Clock::now() - changed_last >= still_for) {
            save_settings_now();
        }
    }

    // What else is to be done once a setting was changed and saved.
    using SettingChanged = std::function<void(const recomp::config::ConfigOption&, const recomp::config::ConfigValueVariant&)>;

    // A control for one of a tab's settings, which takes effect and is saved as it is changed.
    void add_setting(Panel& panel, recomp::config::Config& config, size_t at, const SettingChanged& then = {}) {
        namespace settings = recomp::config;
        const settings::ConfigOption& option = config.get_config_schema().options[at];
        const std::string id = option.id;
        settings::Config* const tab = &config;
        Panel* const here = &panel;
        const auto* const risk = risk_of(id);
        const auto change = [tab, here, id, then](settings::ConfigValueVariant value) {
            const std::string seen = seen_of(*tab);
            tab->update_option_value(id, std::move(value));
            // RecompFrontend's Display tab waits for its Apply button, keeping a change apart from the value read
            // back until then: so the box would show the value before, and a second press would start from it. Here
            // a change counts at once, as in every other tab, and takes effect as the tab is written.
            if (tab->requires_confirmation) {
                tab->apply_option_value(id);
            }
            save_later(tab);
            if (then) {
                then(tab->get_option(id), tab->get_option_value(id));
            }
            here->stale = here->stale || seen_of(*tab) != seen;
        };
        const auto set = [tab, id, risk, change](settings::ConfigValueVariant value) {
            if (risk != nullptr && at_first_value(*tab, id)) {
                at_own_risk(*risk, [change, value]() { change(value); });
            } else {
                change(std::move(value));
            }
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
        item->about = [tab, at, risk]() {
            const std::string details = tab->get_enum_option_details(at);
            return without_markup(tab->get_option(at).description) + (details.empty() ? "" : "\n\n" + details) +
                   (risk == nullptr ? "" : std::string{ "\n\nWarning: " } + risk->words);
        };
        if (risk != nullptr) {
            item->paint = [item, tab, id, name = option.name, paint = std::move(item->paint)](Item::State state) {
                paint(state);
                const bool safe = at_first_value(*tab, id);
                item->words->set_text(safe ? name : name + " (!)");
                if (!safe) {
                    item->words->set_color(risk_color);
                }
            };
        }
    }

    // Puts the settings of those places back as they are at a first start.
    void reset_settings(recomp::config::Config& config, const std::vector<size_t>& places, const SettingChanged& then = {}) {
        for (const size_t at : places) {
            const std::string id = config.get_option(at).id;
            config.update_option_value(id, first_value(config, id));
        }
        config.save_config();
        if (then) {
            for (const size_t at : places) {
                then(config.get_option(at), config.get_option_value(config.get_option(at).id));
            }
        }
        make_all_stale();
    }

    // A Reset for some of the General tab's settings, by their ids.
    void reset_general_button(Panel& panel, const std::string& title, const std::vector<std::string>& ids) {
        button(panel, "Reset", [title, ids]() {
            ask({ "Reset", "Put every setting of " + title + " back as it was at first?", "Yes", "No",
                  [ids]() {
                      recomp::config::Config& general = recompui::config::get_general_config();
                      std::vector<size_t> places;
                      for (const std::string& id : ids) {
                          if (const auto found = general.get_config_schema().options_by_id.find(id); found != general.get_config_schema().options_by_id.end()) {
                              places.push_back(found->second);
                          }
                      }
                      reset_settings(general, places);
                  },
                  {} });
        });
    }

    void build_settings(Panel& panel, const std::string& title, recomp::config::Config& config, const SettingChanged& then = {}) {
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
            add_setting(panel, config, visible[place], then);
        }
        page_buttons(panel);
        if (visible.size() > 1) {
            button(panel, "Reset", [title, tab = &config, visible, then]() {
                ask({ "Reset", "Put every setting of " + title + " back as it was at first?", "Yes", "No", [tab, visible, then]() { reset_settings(*tab, visible, then); }, {} });
            });
        }
        back_button(panel);
    }

    void build_display(Panel& panel) {
        build_settings(panel, "Display", recompui::config::get_graphics_config());
    }

    void build_sound(Panel& panel) {
        build_settings(panel, "Sound", recompui::config::get_sound_config());
    }

    // One of the menu's own settings, kept in the General tab.
    void add_general(Panel& panel, const std::string& id) {
        recomp::config::Config& config = recompui::config::get_general_config();
        const auto& places = config.get_config_schema().options_by_id;
        if (const auto found = places.find(id); found != places.end()) {
            add_setting(panel, config, found->second);
        }
    }

    void build_camera(Panel& panel) {
        begin(panel, "Camera");
        begin_side(panel);
        const std::vector<std::string> ids{ "free_camera",     "camera_mouse",    "camera_speed_x",   "camera_speed_y", "camera_invert_x",
                                            "camera_invert_y", "camera_l_centers", "camera_dpad", "camera_collision" };
        for (const std::string& id : ids) {
            add_general(panel, id);
        }
        reset_general_button(panel, "Camera", ids);
        back_button(panel);
    }

    void build_look(Panel& panel) {
        begin(panel, "Menu Options");
        const std::vector<std::string> ids{ a2ae_lua::theme::centered_option, a2ae_lua::theme::theme_option, a2ae_lua::theme::scale_option,
                                            a2ae_lua::theme::gradients_option };
        for (const std::string& id : ids) {
            add_general(panel, id);
        }
        reset_general_button(panel, "Menu Options", ids);
        back_button(panel);
    }
