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
        push([question = std::move(question)](Panel& panel) { build_question(panel, question); }, {}, std::move(on_no));
    }

    constexpr const char* quit_words = "Are you sure you want to quit?\n\nWhat you did since the game last saved is lost.";

    void ask_to_quit() {
        ask({ "Quit", view.contents.before_game ? "Are you sure you want to quit?" : quit_words, "Yes", "No", []() { ultramodern::quit(); }, {} });
    }

    // ---- What is asked from outside the menu, on any thread ----

    std::mutex waiting_lock;
    std::optional<Question> waiting;        // to be shown as soon as the menu can be
    bool withdrawn = false;                 // the one shown is to be taken away
    std::atomic<bool> asking = false;       // one is shown
    std::atomic<bool> closing = false;      // the player closed the window, and has not answered what that asks
    std::atomic<Clock::rep> menu_asked = 0; // when Escape or the controller's menu button last asked for the menu

    void ask_later(Question question) {
        const std::scoped_lock guard{ waiting_lock };
        waiting = std::move(question);
    }

    void ask_of_base(recompui::Prompt prompt) {
        ask_later({ std::move(prompt.title), std::move(prompt.words), std::move(prompt.confirm), std::move(prompt.cancel), std::move(prompt.confirmed),
                    std::move(prompt.cancelled) });
    }

    // The window's close asks first. In a game the menu is opened by the game's own thread, so a game that hangs would
    // never ask: a second close quits at once.
    void window_closed() {
        if (closing.exchange(true)) {
            ultramodern::quit();
            return;
        }
        ask_later({ "Quit", quit_words, "Yes", "No", []() { ultramodern::quit(); }, []() { closing.store(false); } });
    }

    bool prompt_waits() {
        const std::scoped_lock guard{ waiting_lock };
        return waiting.has_value();
    }

    bool prompt_open() {
        return asking.load() || prompt_waits();
    }

    void withdraw_prompt() {
        const std::scoped_lock guard{ waiting_lock };
        waiting.reset();
        withdrawn = asking.load();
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
            if (!take_away) {
                question = std::exchange(waiting, std::nullopt);
            }
        }
        if (take_away && asking.load()) {
            pop();
            return false;
        }
        if (!question.has_value()) {
            return false;
        }
        asking.store(true);
        for (std::function<void()>* answer : { &question->on_yes, &question->on_no }) {
            *answer = [then = std::move(*answer)]() {
                asking.store(false);
                if (then) {
                    then();
                }
            };
        }
        ask(std::move(*question));
        return true;
    }

    // Shows a folder in the system's own window for them.
    void open_folder(const std::filesystem::path& folder) {
        sound(Sound::Choose);
        const std::u8string path = folder.u8string();
        if (SDL_OpenURL(reinterpret_cast<const char*>(path.c_str())) != 0) {
            ask_later({ "Folder", "The folder could not be opened:\n\n" + std::string(path.begin(), path.end()), {}, "OK", {}, {} });
        }
    }
