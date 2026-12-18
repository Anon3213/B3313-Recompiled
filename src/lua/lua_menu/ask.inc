// Panels that ask the player something, RecompFrontend's prompts among them, and what asks for the menu itself.
// Part of lua_menu.cpp's anonymous namespace: lua_menu.cpp includes each file of this folder there, in order.

    // A question and what is done for each answer. Leaving the panel any other way is a no. With no `yes` it only tells
    // something; with no `no` either, it stays until it is taken away.
    struct Question {
        std::string title;
        std::string words;
        std::string yes;
        std::string no;
        std::function<void()> on_yes;
        std::function<void()> on_no;
        bool of_base = false; // RecompFrontend's, which may take it away again
    };

    void build_question(Panel& panel, const Question& question) {
        begin(panel, question.title);
        paragraph(panel, question.words)->set_text_align(recompui::TextAlign::Center);
        if (question.yes.empty()) {
            if (!question.no.empty()) {
                button(panel, question.no, pop, Way::Back);
            }
            return;
        }
        // No first, where the cursor begins.
        Element* pair = pair_in(panel);
        Item* no = button_in(panel, pair, question.no, Way::Back, false, pop);
        Item* yes = button_in(panel, pair, question.yes, Way::On, true, [on_yes = question.on_yes]() {
            top().left = {};
            if (on_yes) {
                on_yes();
            }
            pop();
        });
        no->set_width(pair_share, recompui::Unit::Percent);
        yes->set_width(pair_share, recompui::Unit::Percent);
    }

    void ask(Question question) {
        std::function<void()> on_no = question.on_no;
        const bool of_base = question.of_base;
        push([question = std::move(question)](Panel& panel) { build_question(panel, question); }, {}, std::move(on_no));
        top().of_base = of_base;
    }

    constexpr const char* quit_words = "Are you sure you want to quit?\n\nWhat you did since the game last saved is lost.";

    void save_settings_now(); // settings.inc

    void ask_to_quit() {
        ask({ "Quit", view.contents.before_game ? "Are you sure you want to quit?" : quit_words, "Yes", "No",
              []() {
                  save_settings_now();
                  ultramodern::quit();
              },
              {}, false });
    }

    // ---- What is asked from outside the menu, on any thread ----

    std::mutex waiting_lock;
    std::deque<Question> waiting;           // to be shown one after another, as soon as the menu can show them
    bool withdrawn = false;                 // RecompFrontend's one that is shown is to be taken away
    std::atomic<bool> base_asks = false;    // one of RecompFrontend's is shown
    std::atomic<bool> closing = false;      // the player closed the window, and has not answered what that asks
    std::atomic<Clock::rep> menu_asked = 0; // when Escape or the controller's menu button last asked for the menu

    void ask_later(Question question) {
        const std::scoped_lock guard{ waiting_lock };
        waiting.push_back(std::move(question));
    }

    void ask_of_base(recompui::Prompt prompt) {
        ask_later({ std::move(prompt.title), std::move(prompt.words), std::move(prompt.confirm), std::move(prompt.cancel), std::move(prompt.confirmed),
                    std::move(prompt.cancelled), true });
    }

    // The window's close asks first. In a game the menu is opened by the game's own thread, so a game that hangs would
    // never ask: a second close quits at once.
    void window_closed() {
        if (closing.exchange(true)) {
            ultramodern::quit();
            return;
        }
        ask_later({ "Quit", quit_words, "Yes", "No", []() { ultramodern::quit(); }, []() { closing.store(false); }, false });
    }

    bool prompt_waits() {
        const std::scoped_lock guard{ waiting_lock };
        return !waiting.empty();
    }

    bool prompt_open() {
        const std::scoped_lock guard{ waiting_lock };
        return base_asks.load() || std::any_of(waiting.begin(), waiting.end(), [](const Question& question) { return question.of_base; });
    }

    // RecompFrontend takes its prompts away, which is a no to each, as it is there.
    void withdraw_prompt() {
        std::vector<std::function<void()>> noes;
        {
            const std::scoped_lock guard{ waiting_lock };
            for (const Question& question : waiting) {
                if (question.of_base && question.on_no) {
                    noes.push_back(question.on_no);
                }
            }
            std::erase_if(waiting, [](const Question& question) { return question.of_base; });
            withdrawn = base_asks.load();
        }
        for (const std::function<void()>& no : noes) {
            no();
        }
    }

    // Takes away RecompFrontend's prompt, wherever in the stack it is by now.
    void take_away_prompt() {
        if (view.stack.size() > 1 && top().of_base) {
            pop();
            return;
        }
        for (size_t at = 0; at + 1 < view.stack.size(); at++) {
            if (Panel& panel = *view.stack[at]; panel.of_base) {
                if (const std::function<void()> left = std::exchange(panel.left, {})) {
                    left();
                }
                remove_panel(panel);
                view.stack.erase(view.stack.begin() + static_cast<std::ptrdiff_t>(at));
                return;
            }
        }
        if (top().of_base) {
            pop(); // it is all there is, so the menu closes
        }
    }

    // Shows what waits to be asked, with the menu's context open: says whether something did.
    bool show_prompt() {
        if (view.sliding) {
            return false;
        }
        std::optional<Question> question;
        bool take_away = false;
        {
            const std::scoped_lock guard{ waiting_lock };
            take_away = std::exchange(withdrawn, false);
            if (!take_away && !waiting.empty()) {
                question = std::move(waiting.front());
                waiting.pop_front();
            }
        }
        if (take_away && !view.stack.empty()) {
            take_away_prompt();
            return false;
        }
        if (!question.has_value()) {
            return false;
        }
        if (question->of_base) {
            base_asks.store(true);
            for (std::function<void()>* answer : { &question->on_yes, &question->on_no }) {
                *answer = [then = std::move(*answer)]() {
                    base_asks.store(false);
                    if (then) {
                        then();
                    }
                };
            }
        }
        ask(std::move(*question));
        return true;
    }

    // Shows a folder in the system's own window for them.
    void open_folder(const std::filesystem::path& folder) {
        sound(Sound::Choose);
        const std::u8string path = folder.u8string();
        if (SDL_OpenURL(reinterpret_cast<const char*>(path.c_str())) != 0) {
            ask_later({ "Folder", "The folder could not be opened:\n\n" + std::string(path.begin(), path.end()), {}, "OK", {}, {}, false });
        }
    }
