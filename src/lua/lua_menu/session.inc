// The panels of a session of B3313 Extended Multiplayer: the player, the others, the games a session plays, travel,
// its rules and its timer, and how the chat and the minimap show.
// Part of lua_menu.cpp's anonymous namespace: lua_menu.cpp includes each file of this folder there, in order.
//
// What these do is said to the session as a line of its chat (`say`), as if the player had typed it: the server
// answers in the chat, and judges whether the player may by their role, whatever is shown here.

    namespace net = a2ae_lua::net;

    const a2ae_lua::menu::Session* session() {
        return view.contents.session.has_value() ? &*view.contents.session : nullptr;
    }

    // Values the player just set that the bridge has not said back yet, as the server answers first for many. The
    // bridge sends the session anew for other reasons too (a player's ping), and what it sent before it had a value
    // would show the one before, and a slider's next step would start from there. So each is kept over what comes
    // until it has it, or for `held_for` where it was refused.
    struct Held {
        std::function<bool(Contents&)> keep; // puts the value in, and says whether it was there already
        Clock::time_point until;
    };
    std::map<std::string, Held> held_values;
    constexpr auto held_for = std::chrono::seconds(3);

    void keep_held(Contents& contents) {
        const Clock::time_point now = Clock::now();
        std::erase_if(held_values, [&contents, now](auto& entry) { return now >= entry.second.until || entry.second.keep(contents); });
    }

    // A byte of the session's state or settings, shown as `value` at once and held, by a name that a later value of
    // the same byte replaces.
    using SessionByte = std::function<uint8_t&(a2ae_lua::menu::Session&)>;

    void show_set(const std::string& name, const SessionByte& byte, uint8_t value) {
        const auto keep = [byte, value](Contents& contents) {
            return !contents.session.has_value() || std::exchange(byte(*contents.session), value) == value;
        };
        keep(view.contents);
        held_values[name] = { keep, Clock::now() + held_for };
    }

    // Says a line to the session. `closes` for one whose answer is worth seeing at once: it is in the chat, which the
    // menu hides.
    void say(std::string line, bool closes = true) {
        Action action{ Action::What::Say, {}, {}, std::move(line), {} };
        action.closes = closes;
        act(std::move(action));
    }

    void set_personal(uint8_t setting, uint8_t value) {
        Action action{ Action::What::Set, {}, {}, {}, {} };
        action.setting = setting;
        action.value = value;
        act(std::move(action));
    }

    constexpr uint8_t role_moderator = 1;
    constexpr uint8_t role_host = 2;

    uint8_t own_role() {
        const auto* const now = session();
        return now == nullptr || now->players.rows.empty() || now->players.rows.front().slot != net::own_row ? 0 : now->players.rows.front().role;
    }

    constexpr const char* for_the_host = "Only the host can do this.";

    // A button whose words about it are `about`, and which only the host can press where `host_only`.
    Item* session_button(Panel& panel, const std::string& words, const std::string& about, bool host_only, std::function<void()> clicked) {
        Item* item = button(panel, words, std::move(clicked));
        item->off = host_only && own_role() != role_host;
        item->about = [words = about + (item->off ? (about.empty() ? "" : "\n\n") + std::string{ for_the_host } : "")]() { return words; };
        return item;
    }

    // A control that is off says why under the list, as the cursor passes over it.
    void say_if_not_host(Panel& panel) {
        if (own_role() != role_host) {
            paragraph(panel, for_the_host)->set_text_align(recompui::TextAlign::Center);
        }
    }

    // ---- The player ----

    void build_player(Panel& panel) {
        begin(panel, "Player");
        begin_side(panel);
        const auto* const now = session();
        if (now == nullptr) {
            back_button(panel);
            return;
        }
        const std::string name = now->players.rows.empty() ? std::string{} : now->players.rows.front().name;
        input(panel, "Name", name, [](TextBox* typed) {
            sound(Sound::Choose);
            say("/name " + typed->get_input_text());
        });
        const size_t count = now->lists.outfits.size();
        if (count > 0) {
            Choices choices;
            choices.count = count;
            choices.value = []() -> size_t {
                const auto* const seen = session();
                return seen == nullptr || seen->state.outfit >= seen->lists.outfits.size() ? 0 : seen->state.outfit;
            };
            choices.name = [](size_t which) {
                const auto* const seen = session();
                return seen == nullptr || which >= seen->lists.outfits.size() ? std::string{} : seen->lists.outfits[which].name;
            };
            choices.allowed = [](size_t) { return true; };
            Item* colors = selection(panel, "Colors", choices, [](size_t which) {
                if (const auto* const now = session(); now != nullptr && which < now->lists.outfits.size()) {
                    say("/color " + now->lists.outfits[which].name, false);
                    show_set("outfit", [](auto& seen) -> uint8_t& { return seen.state.outfit; }, static_cast<uint8_t>(which));
                }
            });
            colors->about = []() { return std::string{ "What your Mario wears, for everyone in the session. A game that dresses its sides has its own for as long as it runs." }; };
            // The cap and shirt, and the overalls.
            Element* swatch = view.context.create_element<Element>(panel.body);
            swatch->set_display(recompui::Display::Flex);
            swatch->set_height(swatch_height);
            swatch->set_flex_shrink(0);
            std::array<Element*, 2> parts{};
            for (Element*& part : parts) {
                part = view.context.create_element<Element>(swatch);
                part->set_width(50, recompui::Unit::Percent);
                part->set_height(100, recompui::Unit::Percent);
            }
            const auto paint = [parts, value = choices.value]() {
                const auto* const seen = session();
                if (seen == nullptr || value() >= seen->lists.outfits.size()) {
                    return;
                }
                const net::Outfit& outfit = seen->lists.outfits[value()];
                const auto color = [](const net::Rgb& rgb) { return Color{ rgb[0], rgb[1], rgb[2], 255 }; };
                parts[0]->set_background_color(color(outfit.cap));
                parts[1]->set_background_color(color(outfit.overalls));
            };
            paint();
            panel.refreshes.emplace_back(paint);
            colors->paint = [before = std::move(colors->paint), paint](Item::State state) {
                before(state);
                paint();
            };
        }
        back_button(panel);
    }

    // ---- The others ----

    std::optional<uint8_t> number_of(const net::Player& player) {
        for (const auto& [slot, number] : session()->state.numbers) {
            if (slot == player.slot) {
                return number;
            }
        }
        return std::nullopt;
    }

    std::string role_name(uint8_t role) {
        return role == role_host ? "Host" : role == role_moderator ? "Moderator" : "Player";
    }

    const net::Player* player_numbered(uint8_t number) {
        if (session() != nullptr) {
            for (const net::Player& player : session()->players.rows) {
                if (player.slot != net::own_row && number_of(player) == number) {
                    return &player;
                }
            }
        }
        return nullptr;
    }

    void build_other(Panel& panel, uint8_t number) {
        begin(panel, "Player");
        const net::Player* const player = player_numbered(number);
        if (player == nullptr) {
            paragraph(panel, "This player is no longer here.")->set_text_align(recompui::TextAlign::Center);
            back_button(panel);
            return;
        }
        begin_side(panel);
        const std::string name = player->name;
        const std::string to = " " + std::to_string(number);
        paragraph(panel, name + "\n" + role_name(player->role))->set_text_align(recompui::TextAlign::Center);
        session_button(panel, "Go To", "Takes you to where they are.", false, [to]() { say("/goto" + to); });
        session_button(panel, "Follow", "Walks and warps after them until you stop it.", false, [to]() { say("/follow" + to); });
        session_button(panel, "Track", "Marks them on your minimap and tells you where they are. Again stops it.", false, [to]() { say("/track" + to); });
        const uint8_t mine = own_role();
        if (mine >= role_moderator && mine > player->role) {
            const auto asks = [to, name](const char* title, const char* what, const char* command) {
                return [=]() {
                    ask({ title, std::string{ what } + name + "?", "Yes", "No", [line = command + to]() { say(line); }, {}, false });
                };
            };
            session_button(panel, "Kick", "Removes them from the session. They can join again.", false, asks("Kick", "Remove ", "/kick"));
            session_button(panel, "Ban", "Removes them from the session for good.", false, asks("Ban", "Remove for good ", "/ban"));
            if (mine == role_host) {
                const bool moderates = player->role == role_moderator;
                session_button(panel, moderates ? "Remove Moderator" : "Make Moderator", "A moderator can kick and ban players.", false,
                               [line = (moderates ? "/unmod" : "/mod") + to]() { say(line); });
                session_button(panel, "Make Host", "Gives them your role. You become a player.", false, asks("Make Host", "Give the host's role to ", "/host"));
            }
        }
        back_button(panel);
    }

    void build_players(Panel& panel) {
        begin(panel, "Players");
        begin_side(panel);
        std::vector<std::pair<const net::Player*, uint8_t>> others;
        if (session() != nullptr) {
            for (const net::Player& player : session()->players.rows) {
                if (const std::optional<uint8_t> number = number_of(player); player.slot != net::own_row && number.has_value()) {
                    others.emplace_back(&player, *number);
                }
            }
        }
        if (others.empty()) {
            paragraph(panel, "Nobody else is here.")->set_text_align(recompui::TextAlign::Center);
        }
        const Part part = page_of(panel, others.size(), buttons_on_a_page);
        for (size_t at = part.first; at < part.end; at++) {
            const auto& [player, number] = others[at];
            Item* item = button(panel, player->name, [number = number]() { push([number](Panel& one) { build_other(one, number); }); });
            item->about = [words = player->name + "\n" + role_name(player->role) + (player->after.empty() ? "" : "\n\n" + player->after)]() { return words; };
        }
        page_buttons(panel);
        back_button(panel);
    }

    // ---- The games ----

    // One thing a game may be started with: how its slider or checkbox reads, its range, and the word of the command.
    struct GameOption {
        const char* name;
        const char* about;
        int low, high; // 0 and 1 for a checkbox
        int usual;
        const char* before; // the command's word is this, the number, and what follows it
        const char* after;
        bool checkbox = false; // and its word is said only when it is on
    };

    // The ranges are the server's (its hide_and_seek.rs, race.rs, hunt.rs, where_am_i.rs and tag.rs), which refuses
    // others in the chat.
    struct Game {
        uint8_t number;
        const char* name;
        const char* command;
        const char* about;
        std::vector<GameOption> options;
    };

    const std::vector<Game>& games() {
        static const std::vector<Game> all{
            { net::game_hide_and_seek, "Hide and Seek", "/hide", "Seekers look for everyone else, by touch or by a hit. Whoever is found seeks too.",
              { { "Time to Hide", "In seconds.", 10, 120, 30, "", "s" }, { "Time to Seek", "In minutes.", 1, 30, 3, "", "m" } } },
            { net::game_race, "Star Race", "/race", "The first to collect the star that is named wins. Hints come in the chat.",
              { { "Length", "In minutes.", 2, 30, 10, "", "m" },
                { "New Star", "A star that nobody has collected yet.", 0, 1, 0, "new", "", true },
                { "Many Stars", "One star after another. The most stars win.", 0, 1, 0, "many", "", true } } },
            { net::game_hunt, "Hunt", "/hunt", "Runners collect stars while hunters take their lives.",
              { { "Runners", "How many run. The rest hunt.", 1, 15, 1, "", " runners" },
                { "Stars", "How many stars the runners need.", 1, 50, 3, "", " stars" },
                { "Lives", "How many more lives a runner has.", 0, 9, 1, "", " lives" },
                { "Length", "In minutes.", 5, 60, 20, "", "m" } } },
            { net::game_where_am_i, "Where Am I?", "/whereami", "You see a place for a moment, and then have to find your way back to it.",
              { { "Rounds", "", 1, 10, 3, "", " rounds" },
                { "Time to Look", "In seconds.", 5, 60, 15, "", "s" },
                { "Time to Seek", "In minutes.", 1, 15, 4, "", "m" } } },
            { net::game_tag, "Tag", "/tag", "Whoever is it passes it on by a touch or a hit. Whoever was it longest loses.", { { "Length", "In minutes.", 1, 30, 3, "", "m" } } },
        };
        return all;
    }

    // What the player chose for each game's options, for as long as the program runs.
    std::vector<std::vector<int>> game_choices;

    void build_game(Panel& panel, size_t which) {
        const Game& game = games()[which];
        begin(panel, game.name);
        begin_side(panel);
        if (game_choices.empty()) {
            for (const Game& each : games()) {
                auto& choices = game_choices.emplace_back();
                for (const GameOption& option : each.options) {
                    choices.push_back(option.usual);
                }
            }
        }
        paragraph(panel, game.about)->set_text_align(recompui::TextAlign::Center);
        for (size_t at = 0; at < game.options.size(); at++) {
            const GameOption& option = game.options[at];
            int& chosen = game_choices[which][at]; // neither list changes once made
            Item* item = option.checkbox
                             ? checkbox(panel, option.name, [&chosen]() { return chosen != 0; }, [&chosen](bool on) { chosen = on ? 1 : 0; })
                             : slider(panel, option.name, { static_cast<double>(option.low), static_cast<double>(option.high), 1 }, [&chosen]() { return static_cast<double>(chosen); },
                                      [](double value) { return number(value); }, [&chosen](double value) { chosen = static_cast<int>(value); });
            item->about = [about = std::string{ option.about }]() { return about; };
        }
        session_button(panel, "Start", "", true, [which]() {
            const Game& started = games()[which];
            std::string line = started.command;
            for (size_t at = 0; at < started.options.size(); at++) {
                const GameOption& option = started.options[at];
                const int chosen = game_choices[which][at];
                if (option.checkbox) {
                    line += chosen != 0 ? std::string{ " " } + option.before : "";
                } else {
                    line += " " + std::string{ option.before } + std::to_string(chosen) + option.after;
                }
            }
            say(line);
        });
        back_button(panel);
    }

    void build_games(Panel& panel) {
        begin(panel, "Games");
        begin_side(panel);
        const auto* const now = session();
        const uint8_t playing = now == nullptr ? net::game_none : now->state.game;
        say_if_not_host(panel);
        if (playing != net::game_none) {
            const auto found = std::find_if(games().begin(), games().end(), [playing](const Game& game) { return game.number == playing; });
            paragraph(panel, std::string{ found == games().end() ? "A game" : found->name } + " is being played.")->set_text_align(recompui::TextAlign::Center);
            session_button(panel, "End Game", "Ends the game for everyone.", true, []() { say("/endgame"); });
        } else {
            for (size_t which = 0; which < games().size(); which++) {
                session_button(panel, games()[which].name, games()[which].about, true, [which]() { push([which](Panel& one) { build_game(one, which); }); });
            }
        }
        back_button(panel);
    }

    // ---- Travel ----

    size_t warp_level = 0; // its place in the levels' list
    int warp_area = -1;    // none named

    void build_travel(Panel& panel) {
        begin(panel, "Travel");
        begin_side(panel);
        const auto* const now = session();
        if (now != nullptr && !now->lists.levels.empty()) {
            const std::vector<uint8_t> levels = now->lists.levels;
            warp_level = std::min(warp_level, levels.size() - 1);
            Choices level;
            level.count = levels.size();
            level.value = []() { return warp_level; };
            level.name = [levels](size_t which) { return std::to_string(levels[which]); };
            level.allowed = [](size_t) { return true; };
            selection(panel, "Level", level, [](size_t which) { warp_level = which; })->about = []() {
                return std::string{ "B3313's levels have numbers. The list of players shows which level and area each is in." };
            };
            constexpr size_t areas = 8;
            Choices area;
            area.count = areas + 1;
            area.value = []() { return static_cast<size_t>(warp_area + 1); };
            area.name = [](size_t which) { return which == 0 ? std::string{ "Any" } : std::to_string(which - 1); };
            area.allowed = [](size_t) { return true; };
            selection(panel, "Area", area, [](size_t which) { warp_area = static_cast<int>(which) - 1; })->about = []() {
                return std::string{ "A level has up to eight areas, and not each level has them all." };
            };
            Item* go = button(panel, "Warp", [levels]() {
                say("/warp " + std::to_string(levels[warp_level]) + (warp_area < 0 ? "" : " " + std::to_string(warp_area)));
            });
            go->about = []() { return std::string{ "Takes you there. The level starts afresh." }; };
        }
        session_button(panel, "Stop", "Ends a warp, or going to or following a player.", false, []() { say("/stop"); });
        session_button(panel, "Ping", "Marks where you are on the others' minimaps.", false, []() { say("/ping"); });
        back_button(panel);
    }

    // ---- Rules and the timer ----

    // A rule as the menu names it: the chat's word for it, or a name to read where the word is two run together.
    std::string rule_name(const std::string& word) {
        if (word == "modwrites") {
            return "Mod Writes";
        }
        std::string name = word;
        if (!name.empty()) {
            name.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(name.front())));
        }
        return name;
    }

    void build_rules(Panel& panel) {
        begin(panel, "Rules");
        begin_side(panel);
        say_if_not_host(panel);
        const auto* const now = session();
        for (size_t at = 0; now != nullptr && at < now->lists.rules.size(); at++) {
            const net::RuleInfo& rule = now->lists.rules[at];
            const std::string name = rule_name(rule.word);
            const auto bit = static_cast<uint8_t>(1U << at);
            const auto allowed = [bit]() { return session() != nullptr && (session()->state.rules_off & bit) == 0; };
            Item* item = checkbox(panel, name, allowed, [bit, word = rule.word](bool on) {
                if (const auto* const now = session(); now != nullptr) {
                    const uint8_t off = now->state.rules_off;
                    show_set("rules", [](auto& seen) -> uint8_t& { return seen.state.rules_off; }, static_cast<uint8_t>(on ? off & ~bit : off | bit));
                }
                say((on ? "/allow " : "/forbid ") + word, false);
            });
            item->off = own_role() != role_host;
            item->about = [words = "Allows " + rule.covers + "."]() { return words; };
        }
        back_button(panel);
    }

    // The session's game settings, as sm64coopdx's host settings: the host changes them by /setting, as typed.
    void build_game_settings(Panel& panel) {
        begin(panel, "Game Settings");
        begin_side(panel);
        say_if_not_host(panel);
        struct Flag {
            const char* name;
            const char* word;
            uint8_t bit;
            bool set_is_on; // whether the bit set means the setting is on, as staying does, or off, as bumping
            const char* on;
            const char* off;
            const char* about;
        };
        static constexpr std::array<Flag, 4> flags{ {
            { "Bumping", "bumping", 1, false, "yes", "no", "Players push each other." },
            { "Stay After a Star", "on_star", 2, true, "stay", "leave", "A star leaves you in the level, as a star the game marks so does. A grand star still ends the game." },
            { "Pause Anywhere", "pause_anywhere", 4, true, "yes", "no", "Start pauses even while Mario cannot be touched or a warp fades; never in a dialog." },
            { "Nametags", "nametags", 16, false, "yes", "no", "Names drawn over the other players." },
        } };
        for (const Flag& flag : flags) {
            const auto on = [&flag]() {
                const bool set = session() != nullptr && (session()->settings[0] & flag.bit) != 0;
                return set == flag.set_is_on;
            };
            Item* item = checkbox(panel, flag.name, on, [&flag](bool now) {
                if (const auto* const seen = session(); seen != nullptr) {
                    const bool set = now == flag.set_is_on;
                    const uint8_t flags = seen->settings[0];
                    show_set("game flags", [](auto& held) -> uint8_t& { return held.settings[0]; },
                             static_cast<uint8_t>(set ? flags | flag.bit : flags & ~flag.bit));
                }
                say(std::string{ "/setting " } + flag.word + " " + (now ? flag.on : flag.off), false);
            });
            item->off = own_role() != role_host;
            item->about = [&flag]() { return std::string{ flag.about }; };
        }
        // Shown weak, normal, strong; kept as 1, 0, 2.
        static constexpr std::array<uint8_t, 3> kept{ 1, 0, 2 };
        static constexpr std::array<const char*, 3> words{ "weak", "normal", "strong" };
        Choices strength;
        strength.count = kept.size();
        strength.value = []() -> size_t {
            const uint8_t now = session() == nullptr ? 0 : session()->settings[1];
            const auto found = std::find(kept.begin(), kept.end(), now);
            return found == kept.end() ? 1 : static_cast<size_t>(found - kept.begin());
        };
        strength.name = [](size_t which) { return std::string{ which == 0 ? "Weak" : which == 1 ? "Normal" : "Strong" }; };
        strength.allowed = [](size_t) { return true; };
        Item* knockback = selection(panel, "Knockback", strength, [](size_t which) {
            if (session() != nullptr && which < kept.size()) {
                show_set("knockback", [](auto& held) -> uint8_t& { return held.settings[1]; }, kept.at(which));
                say(std::string{ "/setting knockback " } + words.at(which), false);
            }
        });
        knockback->off = own_role() != role_host;
        knockback->about = []() { return std::string{ "How hard a player's hit throws another." }; };
        back_button(panel);
    }

    void build_timer(Panel& panel) {
        begin(panel, "Timer");
        begin_side(panel);
        say_if_not_host(panel);
        session_button(panel, "Start", "Starts the session's timer. Everyone's stars are counted from its last reset.", true, []() { say("/timer start"); });
        session_button(panel, "Stop", "Stops the timer where it is.", true, []() { say("/timer stop"); });
        session_button(panel, "Reset", "Puts the timer and everyone's stars back to nothing.", true, []() { say("/timer reset"); });
        back_button(panel);
    }

    void build_session(Panel& panel) {
        begin(panel, "Session");
        begin_side(panel);
        session_button(panel, "Games", "Hide and seek, races, hunts and more.", false, []() { push(build_games); });
        session_button(panel, "Travel", "Warp to a level, or mark where you are.", false, []() { push(build_travel); });
        session_button(panel, "Rules", "What this session allows.", false, []() { push(build_rules); });
        session_button(panel, "Game Settings", "How the game plays in this session.", false, []() { push(build_game_settings); });
        session_button(panel, "Timer", "The session's timer and star count.", false, []() { push(build_timer); });
        if (own_role() == role_host) {
            button(panel, "End Session", []() {
                ask({ "End Session", "End the session for everyone?", "Yes", "No", []() { say("/end"); }, {}, false });
            }, Way::Back);
        }
        back_button(panel);
    }

    // ---- How the chat and the minimap show ----

    // A key of the bridge's: none, the usual ones, and the player's own where it is another.
    void key_row(Panel& panel, const char* name, const char* about, uint8_t setting, uint8_t net::MenuState::* which, std::vector<uint8_t> keys) {
        if (const uint8_t now = session()->state.*which; std::find(keys.begin(), keys.end(), now) == keys.end()) {
            keys.push_back(now);
        }
        Choices choices;
        choices.count = keys.size();
        choices.value = [keys, which]() -> size_t {
            const auto* const seen = session();
            const auto found = std::find(keys.begin(), keys.end(), seen == nullptr ? 0 : seen->state.*which);
            return found == keys.end() ? 0 : static_cast<size_t>(found - keys.begin());
        };
        choices.name = [keys](size_t at) { return keys[at] == 0 ? std::string{ "None" } : std::string(1, static_cast<char>(std::toupper(keys[at]))); };
        // A key the other is bound to is not offered: the chat's would always win.
        const uint8_t net::MenuState::* other = which == &net::MenuState::chat_key ? &net::MenuState::map_key : &net::MenuState::chat_key;
        choices.allowed = [keys, other](size_t at) {
            const auto* const seen = session();
            return keys[at] == 0 || seen == nullptr || seen->state.*other != keys[at];
        };
        selection(panel, name, choices, [name, keys, which, setting](size_t at) {
            if (session() != nullptr) {
                show_set(name, [which](auto& held) -> uint8_t& { return held.state.*which; }, keys[at]);
                set_personal(setting, keys[at]);
            }
        })->about = [about]() { return std::string{ about }; };
    }

    void build_chat_options(Panel& panel) {
        begin(panel, "Chat and Map");
        begin_side(panel);
        if (session() == nullptr) {
            paragraph(panel, "These are for a session of B3313 Extended Multiplayer, and are in its panel too.")->set_text_align(recompui::TextAlign::Center);
            back_button(panel);
            return;
        }
        const auto flag = [&panel](const char* name, const char* about, uint8_t setting, uint8_t bit) {
            checkbox(panel, name, [bit]() { return session() != nullptr && (session()->state.flags & bit) != 0; }, [setting, bit](bool on) {
                if (const auto* const now = session(); now != nullptr) {
                    const uint8_t flags = now->state.flags;
                    show_set("flags", [](auto& held) -> uint8_t& { return held.state.flags; }, static_cast<uint8_t>(on ? flags | bit : flags & ~bit));
                    set_personal(setting, on ? 1 : 0);
                }
            })->about = [about]() { return std::string{ about }; };
        };
        const auto count = [&panel](const char* name, const char* about, uint8_t setting, uint8_t net::MenuState::* which, uint8_t low, uint8_t high) {
            slider(panel, name, { static_cast<double>(low), static_cast<double>(high), 1 },
                   [which]() { return session() == nullptr ? 0.0 : static_cast<double>(session()->state.*which); }, [](double value) { return number(value); },
                   [name, setting, which](double value) {
                       if (session() != nullptr) {
                           show_set(name, [which](auto& held) -> uint8_t& { return held.state.*which; }, static_cast<uint8_t>(value));
                           set_personal(setting, static_cast<uint8_t>(value));
                       }
                   })
                ->about = [about]() { return std::string{ about }; };
        };
        flag("Minimap", "A map of the walls and players around you.", net::set_minimap, net::flag_minimap);
        key_row(panel, "Minimap Key", "Shows or hides the minimap.", net::set_map_key, &net::MenuState::map_key, { 0, 'm', 'n', 'b' });
        key_row(panel, "Chat Key", "Opens the chat. / opens it for a command.", net::set_chat_key, &net::MenuState::chat_key, { 0, 't', 'y', 'c' });
        flag("Large Chat", "The chat's letters at twice their size.", net::set_large_chat, net::flag_large_chat);
        count("Chat Lines", "The most lines shown while the chat is closed.", net::set_chat_lines, &net::MenuState::chat_lines, net::chat_lines_least, net::chat_lines_most);
        count("Chat Seconds", "How long each line shows.", net::set_chat_seconds, &net::MenuState::chat_seconds, net::chat_seconds_least, net::chat_seconds_most);
        flag("Show Under Mouse", "Shows the chat while the mouse rests on it.", net::set_chat_on_hover, net::flag_chat_on_hover);
        flag("Timer and Stars", "The session's timer and everyone's stars, in the list of players and after the names.", net::set_timer, net::flag_timer);
        back_button(panel);
    }
