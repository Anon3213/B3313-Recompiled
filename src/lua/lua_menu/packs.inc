// The panels of RecompFrontend's own mods, which for this game are texture packs (.rtz): which are on, in what order
// they are laid over one another, and each one's settings.
// Part of lua_menu.cpp's anonymous namespace: lua_menu.cpp includes each file of this folder there, in order.

    using PackDetails = recomp::mods::ModDetails;

    std::atomic<bool> packs_changed = false; // files were installed, and are to be looked for

    std::vector<PackDetails> packs() {
        if (packs_changed.exchange(false) && !ultramodern::is_game_started()) {
            save_settings_now(); // before the scan makes the packs' settings anew
            recomp::mods::scan_mods();
            make_all_stale(); // a pack's panel above holds what the scan made anew
        }
        return recomp::mods::get_all_mod_details(recompui::get_game_mod_id());
    }

    std::optional<PackDetails> pack_of(const std::string& id) {
        for (PackDetails& pack : packs()) {
            if (pack.mod_id == id) {
                return std::move(pack);
            }
        }
        return std::nullopt;
    }

    bool pack_on(const std::string& id) {
        return recomp::mods::is_mod_enabled(id) || recomp::mods::is_mod_auto_enabled(id);
    }

    // Why the player cannot switch it now, or nothing.
    std::string pack_held(const PackDetails& pack) {
        if (recomp::mods::is_mod_deprecated(pack.mod_id, pack.version)) {
            return recomp::mods::deprecation_status_to_message(recomp::mods::get_mod_deprecation_status(pack.mod_id));
        }
        if (recomp::mods::is_mod_auto_enabled(pack.mod_id)) {
            return "Another one needs it, so it is on.";
        }
        if (!pack.runtime_toggleable && ultramodern::is_game_started()) {
            return "It can be switched only before the game starts.";
        }
        return {};
    }

    std::string words_for_pack(const PackDetails& pack) {
        std::string words = pack.display_name + " " + pack.version.to_string();
        std::string by;
        for (const std::string& author : pack.authors) {
            by += (by.empty() ? "By " : ", ") + author;
        }
        for (const std::string& more : { by, without_markup(pack.description.empty() ? pack.short_description : pack.description), pack_held(pack) }) {
            if (!more.empty()) {
                words += "\n\n" + more;
            }
        }
        return words;
    }

    // Moves a pack one place up or down the order.
    void move_pack(const std::string& id, bool up) {
        const std::vector<PackDetails> all = packs();
        const auto found = std::find_if(all.begin(), all.end(), [&id](const PackDetails& pack) { return pack.mod_id == id; });
        const auto at = static_cast<size_t>(found - all.begin());
        if (found != all.end() && (up ? at > 0 : at + 1 < all.size())) {
            recomp::mods::set_mod_index(recompui::get_game_mod_id(), id, up ? at - 1 : at + 1);
            sound(Sound::Choose);
            make_all_stale();
        }
    }

    // A pack's setting that switches its pictures is told to the renderer, as RecompFrontend's own menu does.
    void tell_renderer(const std::string& id, const recomp::config::ConfigOption& option, const recomp::config::ConfigValueVariant& value) {
        if (!recompui::renderer::is_texture_pack_enable_config_option(option, false)) {
            return;
        }
        const auto* choice = std::get_if<uint32_t>(&value);
        const auto* flag = std::get_if<bool>(&value);
        if ((choice != nullptr && *choice != 0) || (flag != nullptr && *flag)) {
            recompui::renderer::secondary_enable_texture_pack(id);
        } else {
            recompui::renderer::secondary_disable_texture_pack(id);
        }
    }

    void build_pack_settings(Panel& panel, const std::string& id) {
        recomp::config::Config* config = recomp::mods::get_mod_config(id);
        if (config != nullptr) {
            build_settings(panel, "Pack Settings", *config, [id](const recomp::config::ConfigOption& option, const recomp::config::ConfigValueVariant& value) {
                tell_renderer(id, option, value);
            });
        }
    }

    void build_pack(Panel& panel, const std::string& id) {
        const std::optional<PackDetails> pack = pack_of(id);
        begin(panel, "Texture Pack");
        if (!pack.has_value()) {
            back_button(panel);
            return;
        }
        begin_side(panel);
        paragraph(panel, pack->display_name)->set_text_align(recompui::TextAlign::Center);
        Item* on = checkbox(panel, "Enabled", [id]() { return pack_on(id); }, [id](bool now) {
            recomp::mods::enable_mod(id, now);
            make_all_stale();
        });
        on->off = !pack_held(*pack).empty();
        on->about = [words = words_for_pack(*pack)]() { return words; };
        if (const recomp::config::Config* config = recomp::mods::get_mod_config(id); config != nullptr && !config->get_config_schema().options.empty()) {
            button(panel, "Settings", [id]() { push([id](Panel& settings) { build_pack_settings(settings, id); }); });
        }
        Element* pair = pair_in(panel);
        Item* up = button_in(panel, pair, "Move Up", Way::On, false, [id]() { move_pack(id, true); });
        Item* down = button_in(panel, pair, "Move Down", Way::On, true, [id]() { move_pack(id, false); });
        for (Item* item : { up, down }) {
            item->set_width(pair_share, recompui::Unit::Percent);
            item->about = []() { return std::string{ "Where two packs have a picture for the same thing, the one higher in the list is seen." }; };
        }
        back_button(panel);
    }

    void build_packs(Panel& panel) {
        begin(panel, "Texture Packs");
        begin_side(panel);
        const std::vector<PackDetails> all = packs();
        if (all.empty()) {
            paragraph(panel, "No texture packs are installed.\n\nPut .rtz files in the folder before the game starts.")
                ->set_text_align(recompui::TextAlign::Center);
        }
        const Part part = page_of(panel, all.size(), buttons_on_a_page);
        for (size_t at = part.first; at < part.end; at++) {
            const std::string id = all[at].mod_id;
            Item* item = button(panel, all[at].display_name + (pack_on(id) ? "  (on)" : "  (off)"), [id]() { push([id](Panel& one) { build_pack(one, id); }); });
            item->about = [words = words_for_pack(all[at])]() { return words; };
        }
        page_buttons(panel);
        button(panel, "Open Folder", []() {
            packs_changed.store(true);
            open_folder(recomp::mods::get_mods_directory());
        });
        back_button(panel);
    }
