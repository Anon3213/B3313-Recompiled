// The list over the game, the chat, the popups and the notices of Lua mods (lua_overlay.h).

#include "lua_overlay.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include "SDL.h"
#else
#include "SDL2/SDL.h"
#endif

#include "lua_draw.h"

extern SDL_Window* window; // src/main/main.cpp

namespace {
    namespace draw = a2ae_lua::draw;
    using a2ae_lua::overlay::Element;
    using a2ae_lua::overlay::Handlers;
    using a2ae_lua::overlay::Kind;
    using a2ae_lua::overlay::ModRow;
    using a2ae_lua::overlay::Pad;
    using a2ae_lua::overlay::Sound;

    constexpr draw::Color white{ 255, 255, 255, 255 };
    constexpr draw::Color gray{ 170, 170, 170, 255 };
    constexpr draw::Color yellow{ 255, 220, 80, 255 };
    constexpr draw::Color blue{ 130, 190, 255, 255 };
    constexpr draw::Color red{ 255, 110, 110, 255 };
    constexpr draw::Color notice_red{ 255, 0, 0, 255 };
    constexpr draw::Color popup_text{ 220, 220, 220, 255 };
    constexpr draw::Color panel{ 0, 0, 0, 205 };
    constexpr draw::Color highlight{ 255, 255, 255, 45 };

    // The list's place on the game's screen of 320 by 240, in text of the font's own size.
    constexpr draw::Size pixel{ 1, 1 };
    constexpr float row_height = 11;
    constexpr float panel_left = 20;
    constexpr float panel_top = 10;
    constexpr float panel_width = 280;
    constexpr float panel_height = 220;
    constexpr float text_left = 36;
    constexpr float text_most = panel_left + panel_width - 8 - text_left;
    constexpr float rows_top = 30;
    constexpr size_t rows_shown = 16;
    constexpr float footer_top = 214;

    // The chat is at the lower left and popups at the upper right, each line for as long as sm64coopdx shows one,
    // fading over its last second. The notice of a failed script stays five seconds. All in the game's thirty frames
    // a second.
    constexpr int chat_frames = 300;
    constexpr int popup_frames = 180;
    constexpr int fade_frames = 30;
    constexpr int notice_frames = 150;
    constexpr size_t messages_shown = 6;
    constexpr float chat_left = 8;
    constexpr float chat_bottom = 200;
    constexpr float chat_most = 300;
    constexpr float popup_right = 314;
    constexpr float popup_top = 38; // under the notice of a failed or stopped mod
    constexpr float popup_most = 150;
    constexpr float notice_top = 22;
    constexpr float hint_top = 6;

    // A key or a direction held is taken again after a quarter of a second, and then every tenth, as in sm64coopdx.
    constexpr int repeat_after = 8;
    constexpr int repeat_every = 3;
    constexpr size_t command_most = 100;
    constexpr size_t log_kept = 400;

    // The game's controller: its buttons' bits, and how far the stick is pushed to count as a direction.
    constexpr uint16_t button_a = 0x8000;
    constexpr uint16_t button_b = 0x4000;
    constexpr uint16_t button_start = 0x1000;
    constexpr uint16_t button_up = 0x0800;
    constexpr uint16_t button_down = 0x0400;
    constexpr uint16_t button_left = 0x0200;
    constexpr uint16_t button_right = 0x0100;
    constexpr uint16_t button_l = 0x0020;
    constexpr uint16_t button_r = 0x0010;
    constexpr int stick_far = 40;

    struct Command {
        std::string name;
        std::string description;
    };

    // A chat line or a popup, and the frames it has left.
    struct Shown {
        std::string text;
        int frames_left;
    };

    struct LogLine {
        std::string text;
        bool is_fault;
    };

    // The list's pages: where it opens, one mod's menu, the commands, the mods with their switches, and the log.
    enum class Page : uint8_t { Root, Menu, Commands, Mods, Log };

    struct Row {
        enum What : uint8_t { Header, Item, OpenMenu, OpenCommands, OpenMods, OpenLog, TypeCommand, OneCommand, OneMod };
        What what;
        size_t index;     // of the element, the command or the mod
        std::string text; // a header's, or the mod a menu is of
    };

    enum class Editing : uint8_t { Nothing, Inputbox, Command };

    // What the keys and the controller ask for this frame.
    struct Asked {
        bool up, down, left, right, choose, by_pad, back, page_up, page_down;
    };

    std::vector<Element> elements;
    std::vector<Command> commands;
    std::vector<ModRow> mods;
    std::deque<Shown> messages;
    std::deque<Shown> popups;
    std::deque<LogLine> log_lines;
    size_t faults = 0;
    std::string notice;
    int notice_left = 0;

    bool open = false;
    bool settling = false; // closed, and a key or button is still down that the game would take as its own
    bool paused = false;
    bool switched_a_mod = false;
    std::string switch_said; // what the last switch did besides, while the mods' page stays open
    Page page = Page::Root;
    std::string menu_mod;
    size_t selected = 0;
    size_t root_selected = 0;
    size_t log_scroll = 0; // lines back from the newest
    Editing editing = Editing::Nothing;
    std::string draft;
    std::array<int, SDL_NUM_SCANCODES> held{};
    std::array<int, 4> direction_held{}; // up, down, left, right on the controller
    // The controller's buttons held as of last frame, and those newly pressed this frame. They are told here and not
    // read from the game: while the list is open the game is given a controller with nothing held, and would take
    // every button still held for one newly pressed.
    uint16_t buttons_were_down = 0;
    uint16_t buttons_pressed = 0;

    // What is typed comes from SDL's text events where it sends them, by the keyboard's own layout. They arrive on
    // the thread that takes the window's events, and are read on the game's.
    std::mutex typed_lock;
    std::string typed_by_events;
    std::atomic<bool> taking_text{ false };

    int watch_events(void* /*unused*/, SDL_Event* event) {
        if (event->type == SDL_TEXTINPUT && taking_text.load()) {
            const std::scoped_lock guard{ typed_lock };
            for (const char* c = event->text.text; *c != 0; c++) {
                if (*c >= ' ' && *c <= '~') {
                    typed_by_events.push_back(*c);
                }
            }
        }
        return 0;
    }

    void take_text(bool wanted) {
        const std::scoped_lock guard{ typed_lock };
        typed_by_events.clear();
        taking_text.store(wanted);
    }

    void read_keys() {
        int count = 0;
        const Uint8* keys = SDL_GetKeyboardState(&count);
        for (size_t key = 0; key < held.size(); key++) {
            const bool down = static_cast<int>(key) < count && keys[key] != 0;
            held.at(key) = down ? std::min(held.at(key) + 1, 1 << 20) : 0;
        }
    }

    bool pressed(SDL_Scancode key) {
        return held.at(key) == 1;
    }

    bool again(int frames) {
        return frames == 1 || (frames > repeat_after && (frames - repeat_after) % repeat_every == 0);
    }

    bool repeated(SDL_Scancode key) {
        return again(held.at(key));
    }

    bool any_key_down() {
        return std::any_of(held.begin(), held.end(), [](int frames) { return frames != 0; });
    }

    // What was typed this frame where SDL sends no text events: the keys as a US keyboard has them.
    std::string typed_by_keys() {
        struct Key {
            SDL_Scancode code;
            char plain;
            char shifted;
        };
        static constexpr Key others[] = {
            { SDL_SCANCODE_1, '1', '!' },         { SDL_SCANCODE_2, '2', '@' },           { SDL_SCANCODE_3, '3', '#' },
            { SDL_SCANCODE_4, '4', '$' },         { SDL_SCANCODE_5, '5', '%' },           { SDL_SCANCODE_6, '6', '^' },
            { SDL_SCANCODE_7, '7', '&' },         { SDL_SCANCODE_8, '8', '*' },           { SDL_SCANCODE_9, '9', '(' },
            { SDL_SCANCODE_0, '0', ')' },         { SDL_SCANCODE_SPACE, ' ', ' ' },       { SDL_SCANCODE_MINUS, '-', '_' },
            { SDL_SCANCODE_EQUALS, '=', '+' },    { SDL_SCANCODE_LEFTBRACKET, '[', '{' }, { SDL_SCANCODE_RIGHTBRACKET, ']', '}' },
            { SDL_SCANCODE_BACKSLASH, '\\', '|' }, { SDL_SCANCODE_SEMICOLON, ';', ':' },  { SDL_SCANCODE_APOSTROPHE, '\'', '"' },
            { SDL_SCANCODE_GRAVE, '`', '~' },     { SDL_SCANCODE_COMMA, ',', '<' },       { SDL_SCANCODE_PERIOD, '.', '>' },
            { SDL_SCANCODE_SLASH, '/', '?' },
        };
        const bool shift = held.at(SDL_SCANCODE_LSHIFT) != 0 || held.at(SDL_SCANCODE_RSHIFT) != 0;
        std::string text;
        for (int letter = 0; letter < 26; letter++) {
            if (repeated(static_cast<SDL_Scancode>(SDL_SCANCODE_A + letter))) {
                text.push_back(static_cast<char>((shift ? 'A' : 'a') + letter));
            }
        }
        for (const Key& key : others) {
            if (repeated(key.code)) {
                text.push_back(shift ? key.shifted : key.plain);
            }
        }
        return text;
    }

    std::string typed() {
        if (SDL_IsTextInputActive() == SDL_TRUE) {
            const std::scoped_lock guard{ typed_lock };
            return std::exchange(typed_by_events, {});
        }
        return typed_by_keys();
    }

    Asked read_asked(const Pad& pad) {
        const std::array<bool, 4> directions{
            (pad.down & button_up) != 0 || pad.stick_y > stick_far,
            (pad.down & button_down) != 0 || pad.stick_y < -stick_far,
            (pad.down & button_left) != 0 || pad.stick_x < -stick_far,
            (pad.down & button_right) != 0 || pad.stick_x > stick_far,
        };
        for (size_t i = 0; i < directions.size(); i++) {
            direction_held.at(i) = directions.at(i) ? direction_held.at(i) + 1 : 0;
        }
        const bool typing = editing != Editing::Nothing;
        Asked asked{};
        asked.up = repeated(SDL_SCANCODE_UP) || again(direction_held[0]);
        asked.down = repeated(SDL_SCANCODE_DOWN) || again(direction_held[1]);
        asked.left = repeated(SDL_SCANCODE_LEFT) || again(direction_held[2]);
        asked.right = repeated(SDL_SCANCODE_RIGHT) || again(direction_held[3]);
        asked.by_pad = (buttons_pressed & button_a) != 0;
        asked.choose = asked.by_pad || pressed(SDL_SCANCODE_RETURN) || pressed(SDL_SCANCODE_KP_ENTER) ||
                       (!typing && pressed(SDL_SCANCODE_SPACE));
        asked.back = (buttons_pressed & button_b) != 0 || (!typing && pressed(SDL_SCANCODE_BACKSPACE));
        asked.page_up = repeated(SDL_SCANCODE_PAGEUP) || (buttons_pressed & button_l) != 0;
        asked.page_down = repeated(SDL_SCANCODE_PAGEDOWN) || (buttons_pressed & button_r) != 0;
        return asked;
    }

    // The mods that have a menu, in the order their first elements came.
    std::vector<std::string> mods_with_menus() {
        std::vector<std::string> names;
        for (const Element& element : elements) {
            if (std::find(names.begin(), names.end(), element.mod) == names.end()) {
                names.push_back(element.mod);
            }
        }
        return names;
    }

    void add_menu(std::vector<Row>& list, const std::string& mod) {
        for (size_t i = 0; i < elements.size(); i++) {
            if (elements[i].mod == mod) {
                list.push_back({ Row::Item, i, {} });
            }
        }
    }

    // The rows of the page the list is on. As in sm64coopdx, one mod's menu is where the list opens when no other
    // mod has one, and each has a page of its own when several do.
    std::vector<Row> rows() {
        std::vector<Row> list;
        switch (page) {
        case Page::Root: {
            const std::vector<std::string> names = mods_with_menus();
            if (names.size() == 1) {
                list.push_back({ Row::Header, 0, names[0] });
                add_menu(list, names[0]);
            } else {
                for (const std::string& name : names) {
                    list.push_back({ Row::OpenMenu, 0, name });
                }
            }
            if (!commands.empty()) {
                list.push_back({ Row::OpenCommands, 0, {} });
            }
            if (!mods.empty()) {
                list.push_back({ Row::OpenMods, 0, {} });
            }
            list.push_back({ Row::OpenLog, 0, {} });
            break;
        }
        case Page::Menu: add_menu(list, menu_mod); break;
        case Page::Commands:
            list.push_back({ Row::TypeCommand, 0, {} });
            for (size_t i = 0; i < commands.size(); i++) {
                list.push_back({ Row::OneCommand, i, {} });
            }
            break;
        case Page::Mods:
            for (size_t i = 0; i < mods.size(); i++) {
                list.push_back({ Row::OneMod, i, {} });
            }
            break;
        case Page::Log: break;
        }
        return list;
    }

    bool can_be_chosen(const Row& row) {
        return row.what != Row::Header && (row.what != Row::Item || elements[row.index].kind != Kind::Text);
    }

    // Moves the choice to the next row that can be chosen, forward or back, round the list's ends. Says whether
    // it moved.
    bool move_choice(const std::vector<Row>& list, bool forward) {
        const size_t was = selected;
        for (size_t tries = 0; tries < list.size(); tries++) {
            selected = (selected + (forward ? 1 : list.size() - 1)) % list.size();
            if (can_be_chosen(list[selected])) {
                break;
            }
        }
        return selected != was;
    }

    void stop_editing() {
        editing = Editing::Nothing;
        take_text(false);
    }

    void close() {
        open = false;
        settling = true;
        page = Page::Root;
        stop_editing();
    }

    void go_to(Page to, const std::string& mod = {}) {
        if (page == Page::Root) {
            root_selected = selected;
        }
        page = to;
        menu_mod = mod;
        selected = 0;
        log_scroll = 0;
        switch_said.clear();
    }

    void go_back() {
        if (page == Page::Root) {
            close();
        } else {
            page = Page::Root;
            selected = root_selected;
        }
    }

    void start_editing(Editing what, std::string text) {
        editing = what;
        draft = std::move(text);
        take_text(true);
    }

    void finish_editing(const std::vector<Row>& list, const Handlers& handlers) {
        if (editing == Editing::Inputbox) {
            Element& element = elements[list[selected].index];
            element.text = draft;
            stop_editing();
            handlers.changed(element);
        } else {
            const std::string line = draft;
            close(); // so that what the command says in the chat is seen
            if (!line.empty()) {
                handlers.command(line);
            }
        }
    }

    void edit(const std::vector<Row>& list, const Asked& asked, const Handlers& handlers) {
        if (asked.back) {
            stop_editing(); // the controller's B: a keyboard's Backspace takes a character back
            return;
        }
        const size_t most = editing == Editing::Inputbox ? elements[list[selected].index].most : command_most;
        draft += typed();
        if (draft.size() > most) {
            draft.resize(most);
        }
        if (repeated(SDL_SCANCODE_BACKSPACE) && !draft.empty()) {
            draft.pop_back();
        }
        if (asked.choose) {
            finish_editing(list, handlers);
        }
    }

    void choose(const Row& row, bool by_pad, const Handlers& handlers) {
        switch (row.what) {
        case Row::OpenMenu: go_to(Page::Menu, row.text); break;
        case Row::OpenCommands: go_to(Page::Commands); break;
        case Row::OpenMods: go_to(Page::Mods); break;
        case Row::OpenLog: go_to(Page::Log); break;
        case Row::TypeCommand: start_editing(Editing::Command, {}); break;
        case Row::OneCommand:
            if (by_pad) {
                // A controller types nothing: the command is run as it is.
                const std::string line = commands[row.index].name;
                close();
                handlers.command(line);
            } else {
                start_editing(Editing::Command, commands[row.index].name + " ");
            }
            break;
        case Row::OneMod: {
            mods[row.index].enabled = !mods[row.index].enabled;
            switched_a_mod = true;
            const a2ae_lua::overlay::Switched done = handlers.switched(mods[row.index]);
            for (ModRow& other : mods) {
                if (std::find(done.also_off.begin(), done.also_off.end(), other.id) != done.also_off.end()) {
                    other.enabled = false;
                }
            }
            switch_said = done.said;
            break;
        }
        case Row::Item:
            if (Element& element = elements[row.index]; element.kind == Kind::Button) {
                handlers.changed(element);
            } else if (element.kind == Kind::Checkbox) {
                element.checked = !element.checked;
                handlers.changed(element);
            } else if (element.kind == Kind::Inputbox) {
                start_editing(Editing::Inputbox, element.text);
            }
            break;
        default: break;
        }
    }

    void slide(const Row& row, const Asked& asked, const Handlers& handlers) {
        if (row.what != Row::Item || elements[row.index].kind != Kind::Slider) {
            return;
        }
        Element& element = elements[row.index];
        const double step = static_cast<double>(asked.right) - static_cast<double>(asked.left);
        const double value = std::clamp(element.value + step, element.low, element.high);
        if (value != element.value) {
            element.value = value;
            handlers.changed(element);
        }
    }

    void scroll_log(const Asked& asked) {
        const size_t most = log_lines.size() > rows_shown ? log_lines.size() - rows_shown : 0;
        const size_t back = (asked.up ? 1 : 0) + (asked.page_up ? rows_shown : 0);
        const size_t forth = (asked.down ? 1 : 0) + (asked.page_down ? rows_shown : 0);
        log_scroll = std::min(most, log_scroll + back);
        log_scroll -= std::min(log_scroll, forth);
    }

    void take(const Asked& asked, const Handlers& handlers) {
        const std::vector<Row> list = rows();
        if (editing != Editing::Nothing) {
            edit(list, asked, handlers);
            return;
        }
        if (asked.back) {
            handlers.sound(Sound::Choose);
            go_back();
            return;
        }
        if (page == Page::Log) {
            scroll_log(asked);
            return;
        }
        if (list.empty()) {
            return;
        }
        if (selected >= list.size() || !can_be_chosen(list[selected])) {
            selected = 0;
            if (!can_be_chosen(list[0])) {
                move_choice(list, true);
            }
        }
        if (!can_be_chosen(list[selected])) {
            return; // texts alone
        }
        bool moved = false;
        for (size_t step = 0; step < (asked.down ? 1U : 0U) + (asked.page_down ? rows_shown / 2 : 0U); step++) {
            moved = move_choice(list, true) || moved;
        }
        for (size_t step = 0; step < (asked.up ? 1U : 0U) + (asked.page_up ? rows_shown / 2 : 0U); step++) {
            moved = move_choice(list, false) || moved;
        }
        if (moved) {
            handlers.sound(Sound::Move);
        }
        slide(list[selected], asked, handlers);
        if (asked.choose) {
            handlers.sound(Sound::Choose);
            choose(list[selected], asked.by_pad, handlers);
        }
    }

    // The text cut to a width, with ".." where it was cut.
    std::string fitted(std::string text, float width) {
        if (draw::text_width(text, pixel.x) <= width) {
            return text;
        }
        while (!text.empty() && draw::text_width(text + "..", pixel.x) > width) {
            text.pop_back();
        }
        return text + "..";
    }

    std::string number(double value) {
        std::array<char, 32> text{};
        std::snprintf(text.data(), text.size(), value == std::floor(value) ? "%.0f" : "%.2f", value);
        return text.data();
    }

    // A time, to a hundredth of a millisecond, or in the footer (`finer`) to a thousandth below that. A mod whose
    // functions ran at all never shows 0: that is for one that did not.
    std::string milliseconds(double ms, bool finer = false) {
        std::array<char, 32> text{};
        if (ms == 0) {
            return "0 ms";
        }
        if (ms < 0.01 && !finer) {
            return "<0.01 ms";
        }
        std::snprintf(text.data(), text.size(), ms < 0.01 ? "%.3f ms" : "%.2f ms", ms);
        return text.data();
    }

    std::string memory(size_t bytes) {
        constexpr size_t kilobyte = 1024;
        constexpr size_t megabyte = kilobyte * kilobyte;
        std::array<char, 32> text{};
        if (bytes > 0 && bytes < kilobyte / 2) {
            return "<1 KB";
        }
        if (bytes < megabyte) {
            std::snprintf(text.data(), text.size(), "%zu KB", (bytes + kilobyte / 2) / kilobyte);
        } else {
            std::snprintf(text.data(), text.size(), "%.1f MB", static_cast<double>(bytes) / megabyte);
        }
        return text.data();
    }

    // What a mod cost, as its row shows it at its right: the time of an average frame and the memory it holds.
    std::string cost_column(const ModRow& mod) {
        return mod.measured ? milliseconds(mod.cost.average_ms) + "  " + memory(mod.cost.bytes) : std::string{};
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
        return "In the last second: " + milliseconds(mod.cost.average_ms, true) + " a frame, " +
               milliseconds(mod.cost.worst_ms, true) + " in its slowest. It holds " + memory(mod.cost.bytes) + ".";
    }

    std::string label(const Row& row, bool is_selected) {
        switch (row.what) {
        case Row::OpenMenu: return row.text + "  >";
        case Row::OpenCommands: return "Commands  >";
        case Row::OpenMods: return "Mods: on and off  >";
        case Row::OpenLog:
            return faults == 0 ? "Log  >" : "Log: " + number(static_cast<double>(faults)) + (faults == 1 ? " fault  >" : " faults  >");
        case Row::TypeCommand: return "Type a command";
        case Row::OneCommand: return "/" + commands[row.index].name + "  " + commands[row.index].description;
        case Row::OneMod: {
            const ModRow& mod = mods[row.index];
            std::string marks = mod.status;
            if (!mod.missing.empty()) {
                marks += (marks.empty() ? "" : ", ") + std::string{ "partial" };
            }
            return std::string{ mod.enabled ? "[x] " : "[ ] " } + mod.name + (marks.empty() ? "" : "  (" + marks + ")");
        }
        default: break;
        }
        const Element& element = elements[row.index];
        switch (element.kind) {
        case Kind::Checkbox: return std::string{ element.checked ? "[x] " : "[ ] " } + element.name;
        case Kind::Slider: return element.name + "  < " + number(element.value) + " >";
        case Kind::Inputbox:
            return element.name + ": " + (is_selected && editing == Editing::Inputbox ? draft + "_" : element.text);
        default: return element.name;
        }
    }

    std::string title() {
        switch (page) {
        case Page::Menu: return menu_mod;
        case Page::Commands: return "Commands";
        case Page::Mods: return "Mods: on and off";
        case Page::Log: return "Log";
        default: return "Lua mods";
        }
    }

    std::string footer(const std::vector<Row>& list) {
        if (editing == Editing::Command) {
            return "/" + draft + "_";
        }
        if (editing == Editing::Inputbox) {
            return "Type, then Enter";
        }
        if (page == Page::Log) {
            return "Up and Down scroll, B or Backspace goes back";
        }
        if (page == Page::Mods && !switch_said.empty()) {
            return switch_said;
        }
        if (page == Page::Mods && switched_a_mod) {
            return "Applies the next time the game starts";
        }
        if (page == Page::Mods && selected < list.size()) {
            // What became of the mod first, what it uses that is not here, what it cost, then what it says of itself.
            const ModRow& mod = mods[list[selected].index];
            std::string about = mod.note;
            for (const std::string& part : { partial_sentence(mod), cost_sentence(mod),
                                             mod.category.empty() ? std::string{} : "Category: " + mod.category + ".", mod.description }) {
                if (!part.empty()) {
                    about += (about.empty() ? "" : " ") + part;
                }
            }
            if (!about.empty()) {
                return about;
            }
        }
        return "A or Enter chooses, B or Backspace goes back";
    }

    void draw_log() {
        const size_t newest = log_lines.size() - std::min(log_lines.size(), log_scroll);
        const size_t first = newest > rows_shown ? newest - rows_shown : 0;
        if (log_lines.empty()) {
            draw::text("Nothing was said yet.", text_left, rows_top, pixel, gray);
        }
        for (size_t at = first; at < newest; at++) {
            draw::text(log_lines[at].text, panel_left + 8, rows_top + static_cast<float>(at - first) * row_height, pixel,
                       log_lines[at].is_fault ? red : white);
        }
    }

    void draw_rows(const std::vector<Row>& list, size_t shown) {
        const float mark_left = panel_left + panel_width - 14;
        const size_t first = selected >= shown ? selected - shown + 1 : 0;
        for (size_t at = first; at < list.size() && at < first + shown; at++) {
            const Row& row = list[at];
            const float y = rows_top + static_cast<float>(at - first) * row_height;
            if (row.what == Row::Header) {
                draw::text(fitted(row.text, text_most + 8), panel_left + 8, y, pixel, blue);
                continue;
            }
            const bool is_selected = at == selected && can_be_chosen(row);
            if (is_selected) {
                draw::rect(panel_left + 4, y - 1, panel_width - 8, row_height, highlight);
                draw::text(">", panel_left + 8, y, pixel, yellow);
            }
            const draw::Color color = !can_be_chosen(row) ? gray : row.what == Row::OpenLog && faults != 0 ? red : white;
            float label_most = text_most;
            if (row.what == Row::OneMod) {
                // The mod's cost at the row's right, short of the marks that say there are more rows, and its name in
                // the room left.
                if (const std::string cost = cost_column(mods[row.index]); !cost.empty()) {
                    const float cost_left = mark_left - 4 - draw::text_width(cost, pixel.x);
                    draw::text(cost, cost_left, y, pixel, gray);
                    label_most = cost_left - 6 - text_left;
                }
            }
            draw::text(fitted(label(row, is_selected), label_most), text_left, y, pixel, color);
        }
        // More rows than the page shows: a mark at the side where the rest are.
        if (first > 0) {
            draw::text("^", mark_left, rows_top, pixel, yellow);
        }
        if (first + shown < list.size()) {
            draw::text("v", mark_left, rows_top + static_cast<float>(shown - 1) * row_height, pixel, yellow);
        }
    }

    std::vector<std::string> rows_of(const std::string& text, float width);

    // The footer is one line, but on the mods' page, where it says what became of the chosen mod and what the mod
    // says of itself: there it has `footer_lines_most` lines to itself, which the page's rows leave free whatever
    // mod is chosen, so that they stay where they are.
    constexpr size_t footer_lines_most = 4;

    std::vector<std::string> footer_lines(const std::vector<Row>& list) {
        constexpr float width = panel_width - 16;
        if (page != Page::Mods) {
            return { fitted(footer(list), width) };
        }
        std::vector<std::string> lines = rows_of(footer(list), width);
        if (lines.size() > footer_lines_most) {
            // The rest joined to the last line, which then overflows and is cut with "..".
            lines[footer_lines_most - 1] = fitted(lines[footer_lines_most - 1] + lines[footer_lines_most], width);
            lines.resize(footer_lines_most);
        }
        return lines;
    }

    void draw_list() {
        const std::vector<Row> list = rows();
        const size_t footer_room = page == Page::Mods ? footer_lines_most : 1;
        draw::rect(panel_left, panel_top, panel_width, panel_height, panel);
        draw::text(fitted(title(), panel_width - 16), panel_left + 8, panel_top + 6, pixel, yellow);
        if (page == Page::Log) {
            draw_log();
        } else {
            draw_rows(list, rows_shown - (footer_room - 1));
        }
        const float top = footer_top - static_cast<float>(footer_room - 1) * row_height;
        const std::vector<std::string> lines = footer_lines(list);
        for (size_t at = 0; at < lines.size(); at++) {
            draw::text(lines[at], panel_left + 8, top + static_cast<float>(at) * row_height, pixel,
                       editing == Editing::Command ? white : gray);
        }
    }

    // How much of itself something with those frames left still shows: all, but for its last second.
    float opacity(int frames_left) {
        return std::min(1.0F, static_cast<float>(frames_left) / fade_frames);
    }

    draw::Color faded(draw::Color color, float by) {
        color.a = static_cast<uint8_t>(static_cast<float>(color.a) * by);
        return color;
    }

    void draw_chat() {
        constexpr draw::Color behind{ 0, 0, 0, 180 };
        const size_t count = std::min(messages.size(), messages_shown);
        for (size_t i = 0; i < count; i++) {
            const Shown& message = messages[messages.size() - 1 - i];
            const float y = chat_bottom - static_cast<float>(i) * row_height;
            const float shows = opacity(message.frames_left);
            draw::rect(chat_left - 3, y - 1, draw::text_width(draw::unmarked(message.text), pixel.x) + 6, row_height, faded(behind, shows));
            draw::marked_text(message.text, chat_left, y, pixel, white, shows);
        }
    }

    // A line cut at its spaces into rows that width holds.
    std::vector<std::string> wrapped(const std::string& line, float width) {
        std::vector<std::string> rows_of_line;
        std::string row;
        size_t at = 0;
        while (at < line.size()) {
            const size_t space = line.find(' ', at);
            const std::string word = line.substr(at, space == std::string::npos ? std::string::npos : space - at + 1);
            if (!row.empty() && draw::text_width(draw::unmarked(row + word), pixel.x) > width) {
                rows_of_line.push_back(row);
                row.clear();
            }
            row += word;
            at += word.size();
        }
        rows_of_line.push_back(row);
        return rows_of_line;
    }

    // Every row of a text that may hold line ends.
    std::vector<std::string> rows_of(const std::string& text, float width) {
        std::vector<std::string> all;
        size_t at = 0;
        while (at <= text.size()) {
            const size_t end = std::min(text.find('\n', at), text.size());
            for (std::string& row : wrapped(text.substr(at, end - at), width)) {
                all.push_back(std::move(row));
            }
            at = end + 1;
        }
        return all;
    }

    void draw_popups() {
        constexpr draw::Color behind{ 0, 0, 0, 220 };
        float y = popup_top;
        for (auto popup = popups.rbegin(); popup != popups.rend(); ++popup) {
            const std::vector<std::string> lines = rows_of(popup->text, popup_most);
            float width = 0;
            for (const std::string& line : lines) {
                width = std::max(width, draw::text_width(draw::unmarked(line), pixel.x));
            }
            const float height = static_cast<float>(lines.size()) * row_height + 3;
            const float shows = opacity(popup->frames_left);
            draw::rect(popup_right - width - 8, y, width + 8, height, faded(behind, shows));
            for (size_t i = 0; i < lines.size(); i++) {
                draw::marked_text(lines[i], popup_right - width - 4, y + 2 + static_cast<float>(i) * row_height, pixel, popup_text, shows);
            }
            y += height + 2;
        }
    }

    // A line of its own in the screen's middle, across, on a dark ground.
    void draw_centered(const std::string& text, float y, draw::Color color) {
        constexpr draw::Color behind{ 0, 0, 0, 150 };
        const float width = draw::text_width(text, pixel.x);
        const float x = (draw::screen_width - width) / 2;
        draw::rect(x - 4, y - 2, width + 8, row_height + 2, behind);
        draw::text(text, x, y, pixel, color);
    }

    void age(std::deque<Shown>& shown) {
        for (Shown& one : shown) {
            one.frames_left--;
        }
        while (!shown.empty() && shown.front().frames_left <= 0) {
            shown.pop_front();
        }
    }
} // namespace

int a2ae_lua::overlay::add(Element element) {
    element.index = static_cast<int>(elements.size());
    elements.push_back(std::move(element));
    return elements.back().index;
}

a2ae_lua::overlay::Element* a2ae_lua::overlay::find(int index) {
    return index >= 0 && static_cast<size_t>(index) < elements.size() ? &elements[static_cast<size_t>(index)] : nullptr;
}

void a2ae_lua::overlay::add_command(std::string name, std::string description) {
    commands.push_back({ std::move(name), std::move(description) });
}

void a2ae_lua::overlay::set_mods(std::vector<ModRow> all) {
    mods = std::move(all);
}

void a2ae_lua::overlay::set_mod_status(const std::string& id, std::string status, std::string note) {
    for (ModRow& mod : mods) {
        if (mod.id == id) {
            mod.status = std::move(status);
            mod.note = std::move(note);
        }
    }
}

void a2ae_lua::overlay::set_mod_cost(const std::string& id, const ModCost& cost) {
    for (ModRow& mod : mods) {
        if (mod.id == id) {
            mod.measured = true;
            mod.cost = cost;
        }
    }
}

void a2ae_lua::overlay::set_mod_missing(const std::string& id, std::vector<std::string> missing) {
    for (ModRow& mod : mods) {
        if (mod.id == id) {
            mod.missing = std::move(missing);
        }
    }
}

void a2ae_lua::overlay::message(const std::string& line) {
    constexpr size_t kept = 32;
    for (std::string& row : rows_of(line, chat_most)) {
        messages.push_back({ std::move(row), chat_frames });
    }
    while (messages.size() > kept) {
        messages.pop_front();
    }
}

void a2ae_lua::overlay::popup(const std::string& text) {
    constexpr size_t kept = 4;
    popups.push_back({ text, popup_frames });
    while (popups.size() > kept) {
        popups.pop_front();
    }
}

void a2ae_lua::overlay::log(const std::string& line, bool is_fault) {
    faults += is_fault ? 1 : 0;
    std::string plain = draw::unmarked(line);
    std::replace(plain.begin(), plain.end(), '\t', ' ');
    for (std::string& row : rows_of(plain, panel_width - 16)) {
        log_lines.push_back({ std::move(row), is_fault });
    }
    while (log_lines.size() > log_kept) {
        log_lines.pop_front();
    }
}

void a2ae_lua::overlay::fault(const std::string& mod) {
    notice = "'" + mod + "' has script errors!";
    notice_left = notice_frames;
}

void a2ae_lua::overlay::stopped(const std::string& mod) {
    notice = "'" + mod + "' was stopped";
    notice_left = notice_frames;
}

int a2ae_lua::overlay::window_height() {
    int width = 0;
    int height = 0;
    if (window != nullptr) {
        SDL_GetWindowSizeInPixels(window, &width, &height);
    }
    return height;
}

bool a2ae_lua::overlay::input(const Pad& game_pad, const Handlers& handlers) {
    static const bool watching = (SDL_AddEventWatch(watch_events, nullptr), true);
    static_cast<void>(watching);
    read_keys();
    // A key the player has for one of the game's buttons comes here twice, as the key and as the button (Enter is
    // Start, with the game's usual keys), so while any key is down the keyboard alone is taken.
    Pad pad = game_pad;
    if (any_key_down()) {
        pad.down = 0;
        pad.stick_x = 0;
        pad.stick_y = 0;
    }
    buttons_pressed = pad.down & static_cast<uint16_t>(~buttons_were_down);
    buttons_were_down = pad.down;
    const Asked asked = read_asked(pad);
    paused = pad.paused;
    // As sm64coopdx's panel is opened, with a shoulder button while the game is paused: L here, as B3313's own pause
    // screen has R. And with F2 wherever the game is.
    const bool opens = pressed(SDL_SCANCODE_F2) || (pad.paused && (buttons_pressed & button_l) != 0);
    const bool closes = pressed(SDL_SCANCODE_F2) || (buttons_pressed & button_start) != 0;
    if (!open && opens) {
        open = true;
        selected = 0;
        handlers.sound(Sound::Choose);
    } else if (open && closes) {
        close();
    } else if (open) {
        take(asked, handlers);
    }
    settling = settling && !open && (any_key_down() || game_pad.down != 0);
    return open || settling;
}

void a2ae_lua::overlay::draw() {
    if (open) {
        draw_list();
    } else {
        draw_chat();
        draw_popups();
        if (paused) {
            draw_centered("[L] Lua mods", hint_top, white);
        }
    }
    if (notice_left > 0) {
        draw_centered(notice, notice_top, notice_red);
        notice_left--;
    }
    age(messages);
    age(popups);
}
