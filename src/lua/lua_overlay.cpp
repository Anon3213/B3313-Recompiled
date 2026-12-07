// The chat's lines, the mod menu and the chat commands of Lua mods, over the game (lua_overlay.h).

#include "lua_overlay.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <deque>
#include <utility>
#include <vector>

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

    constexpr draw::Color white{ 255, 255, 255, 255 };
    constexpr draw::Color gray{ 170, 170, 170, 255 };
    constexpr draw::Color yellow{ 255, 220, 80, 255 };
    constexpr draw::Color blue{ 130, 190, 255, 255 };
    constexpr draw::Color panel{ 0, 0, 0, 205 };
    constexpr draw::Color highlight{ 255, 255, 255, 45 };
    constexpr draw::Color behind_chat{ 0, 0, 0, 115 };

    // The list's place on the game's screen of 320 by 240, in text of the font's own size.
    constexpr float pixel = 1;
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

    // The chat: its newest lines at the lower left, each for about eight seconds of the game's thirty frames.
    constexpr int message_frames = 240;
    constexpr size_t messages_shown = 6;
    constexpr float chat_left = 8;
    constexpr float chat_bottom = 200;
    constexpr float chat_most = 300;

    // A key held this many frames is taken again, and then every few frames.
    constexpr int repeat_after = 12;
    constexpr int repeat_every = 3;
    constexpr size_t command_most = 100;

    struct Command {
        std::string name;
        std::string description;
    };

    struct Message {
        std::string text;
        int frames_left;
    };

    // A row of the list: a mod's name or "Commands" over what follows, an element, the row that takes a typed
    // command, or a command.
    struct Row {
        enum What : uint8_t { Header, Item, TypeCommand, OneCommand };
        What what;
        size_t index; // of the element or the command
        std::string header;
    };

    enum class Editing : uint8_t { Nothing, Inputbox, Command };

    std::vector<Element> elements;
    std::vector<Command> commands;
    std::deque<Message> messages;
    bool open = false;
    bool settling = false; // closed, and a key is still down that the game would take as its own
    size_t selected = 0;   // among the rows
    Editing editing = Editing::Nothing;
    std::string draft;
    std::array<int, SDL_NUM_SCANCODES> held{};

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

    bool repeated(SDL_Scancode key) {
        const int frames = held.at(key);
        return frames == 1 || (frames > repeat_after && (frames - repeat_after) % repeat_every == 0);
    }

    bool any_key_down() {
        return std::any_of(held.begin(), held.end(), [](int frames) { return frames != 0; });
    }

    // What was typed this frame, by a US keyboard's layout.
    std::string typed() {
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

    std::vector<Row> rows() {
        std::vector<Row> list;
        std::vector<std::string> mods;
        for (const Element& element : elements) {
            if (std::find(mods.begin(), mods.end(), element.mod) == mods.end()) {
                mods.push_back(element.mod);
            }
        }
        for (const std::string& mod : mods) {
            list.push_back({ Row::Header, 0, mod });
            for (size_t i = 0; i < elements.size(); i++) {
                if (elements[i].mod == mod) {
                    list.push_back({ Row::Item, i, {} });
                }
            }
        }
        if (!commands.empty()) {
            list.push_back({ Row::Header, 0, "Commands" });
            list.push_back({ Row::TypeCommand, 0, {} });
            for (size_t i = 0; i < commands.size(); i++) {
                list.push_back({ Row::OneCommand, i, {} });
            }
        }
        return list;
    }

    bool can_be_chosen(const Row& row) {
        return row.what == Row::TypeCommand || row.what == Row::OneCommand ||
               (row.what == Row::Item && elements[row.index].kind != Kind::Text);
    }

    // Moves the choice to the next row that can be chosen, forward or back, round the list's ends.
    void move_choice(const std::vector<Row>& list, int step) {
        for (size_t tries = 0; tries < list.size(); tries++) {
            selected = (selected + list.size() + static_cast<size_t>(static_cast<int>(list.size()) + step)) % list.size();
            if (can_be_chosen(list[selected])) {
                return;
            }
        }
    }

    void close() {
        open = false;
        settling = true;
        editing = Editing::Nothing;
    }

    void finish_editing(const std::vector<Row>& list, const Handlers& handlers) {
        if (editing == Editing::Inputbox) {
            Element& element = elements[list[selected].index];
            element.text = draft;
            handlers.changed(element);
            editing = Editing::Nothing;
        } else {
            const std::string line = draft;
            close(); // so that what the command says in the chat is seen
            if (!line.empty()) {
                handlers.command(line);
            }
        }
    }

    void edit(const std::vector<Row>& list, const Handlers& handlers) {
        const size_t most = editing == Editing::Inputbox ? elements[list[selected].index].most : command_most;
        draft += typed();
        if (draft.size() > most) {
            draft.resize(most);
        }
        if (repeated(SDL_SCANCODE_BACKSPACE) && !draft.empty()) {
            draft.pop_back();
        }
        if (pressed(SDL_SCANCODE_RETURN) || pressed(SDL_SCANCODE_KP_ENTER)) {
            finish_editing(list, handlers);
        }
    }

    void choose(const Row& row, const Handlers& handlers) {
        if (row.what == Row::TypeCommand) {
            editing = Editing::Command;
            draft.clear();
        } else if (row.what == Row::OneCommand) {
            editing = Editing::Command;
            draft = commands[row.index].name + " ";
        } else if (Element& element = elements[row.index]; element.kind == Kind::Button) {
            handlers.changed(element);
        } else if (element.kind == Kind::Checkbox) {
            element.checked = !element.checked;
            handlers.changed(element);
        } else if (element.kind == Kind::Inputbox) {
            editing = Editing::Inputbox;
            draft = element.text;
        }
    }

    void slide(const Row& row, const Handlers& handlers) {
        if (row.what != Row::Item || elements[row.index].kind != Kind::Slider) {
            return;
        }
        Element& element = elements[row.index];
        const double step = static_cast<double>(repeated(SDL_SCANCODE_RIGHT)) - static_cast<double>(repeated(SDL_SCANCODE_LEFT));
        const double value = std::clamp(element.value + step, element.low, element.high);
        if (value != element.value) {
            element.value = value;
            handlers.changed(element);
        }
    }

    void take_keys(const std::vector<Row>& list, const Handlers& handlers) {
        if (list.empty()) {
            return;
        }
        if (selected >= list.size() || !can_be_chosen(list[selected])) {
            selected = 0;
            if (!can_be_chosen(list[0])) {
                move_choice(list, 1);
            }
        }
        if (!can_be_chosen(list[selected])) {
            return; // texts alone
        }
        if (editing != Editing::Nothing) {
            edit(list, handlers);
            return;
        }
        if (repeated(SDL_SCANCODE_DOWN)) {
            move_choice(list, 1);
        }
        if (repeated(SDL_SCANCODE_UP)) {
            move_choice(list, -1);
        }
        slide(list[selected], handlers);
        if (pressed(SDL_SCANCODE_RETURN) || pressed(SDL_SCANCODE_KP_ENTER) || pressed(SDL_SCANCODE_SPACE)) {
            choose(list[selected], handlers);
        }
    }

    // The text cut to a width, with ".." where it was cut.
    std::string fitted(std::string text, float width) {
        if (draw::text_width(text, pixel) <= width) {
            return text;
        }
        while (!text.empty() && draw::text_width(text + "..", pixel) > width) {
            text.pop_back();
        }
        return text + "..";
    }

    std::string number(double value) {
        std::array<char, 32> text{};
        std::snprintf(text.data(), text.size(), value == std::floor(value) ? "%.0f" : "%.2f", value);
        return text.data();
    }

    std::string label(const Row& row, bool is_selected) {
        if (row.what == Row::TypeCommand) {
            return "Type a command";
        }
        if (row.what == Row::OneCommand) {
            return "/" + commands[row.index].name + "  " + commands[row.index].description;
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

    void draw_list(const std::vector<Row>& list) {
        draw::rect(panel_left, panel_top, panel_width, panel_height, panel);
        draw::text("Lua mods", panel_left + 8, panel_top + 6, pixel, yellow);
        if (list.empty()) {
            draw::text("No mod has a menu or a command.", text_left, rows_top, pixel, gray);
        }
        const size_t first = selected >= rows_shown ? selected - rows_shown + 1 : 0;
        for (size_t at = first; at < list.size() && at < first + rows_shown; at++) {
            const Row& row = list[at];
            const float y = rows_top + static_cast<float>(at - first) * row_height;
            if (row.what == Row::Header) {
                draw::text(fitted(row.header, text_most + 8), panel_left + 8, y, pixel, blue);
                continue;
            }
            const bool is_selected = at == selected && can_be_chosen(row);
            if (is_selected) {
                draw::rect(panel_left + 4, y - 1, panel_width - 8, row_height, highlight);
                draw::text(">", panel_left + 8, y, pixel, yellow);
            }
            draw::text(fitted(label(row, is_selected), text_most), text_left, y, pixel, can_be_chosen(row) ? white : gray);
        }
        const std::string footer =
            editing == Editing::Command ? "/" + draft + "_" : editing == Editing::Inputbox ? "Type, then Enter" : "Arrows move, Enter chooses, F2 closes";
        draw::text(fitted(footer, panel_width - 16), panel_left + 8, footer_top, pixel, editing == Editing::Command ? white : gray);
    }

    // sm64coopdx's colour mark at the text's start, \#rgb\, \#rrggbb\ or \#rrggbbaa\: how long it is, 0 for none,
    // and its colour.
    size_t color_mark(std::string_view text, draw::Color& color) {
        if (text.size() < 3 || text[0] != '\\' || text[1] != '#') {
            return 0;
        }
        const size_t end = text.find('\\', 2);
        if (end == std::string_view::npos) {
            return 0;
        }
        const std::string digits{ text.substr(2, end - 2) };
        if (digits.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
            return 0;
        }
        const unsigned long value = std::strtoul(digits.c_str(), nullptr, 16);
        if (digits.size() == 3) {
            color = { static_cast<uint8_t>((value >> 8 & 0xF) * 17), static_cast<uint8_t>((value >> 4 & 0xF) * 17),
                      static_cast<uint8_t>((value & 0xF) * 17), 255 };
        } else if (digits.size() == 6) {
            color = { static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value), 255 };
        } else if (digits.size() == 8) {
            color = { static_cast<uint8_t>(value >> 24), static_cast<uint8_t>(value >> 16), static_cast<uint8_t>(value >> 8),
                      static_cast<uint8_t>(value) };
        }
        return end + 1;
    }

    // The text without its colour marks, as it is measured.
    std::string unmarked(std::string_view text) {
        std::string plain;
        for (size_t at = 0; at < text.size();) {
            draw::Color ignored{};
            if (const size_t mark = color_mark(text.substr(at), ignored); mark != 0) {
                at += mark;
            } else {
                plain.push_back(text[at++]);
            }
        }
        return plain;
    }

    void draw_marked(std::string_view text, float x, float y) {
        draw::Color color = white;
        std::string run;
        const auto draw_run = [&] {
            draw::text(run, x, y, pixel, color);
            x += draw::text_width(run, pixel);
            run.clear();
        };
        for (size_t at = 0; at < text.size();) {
            draw::Color next{};
            if (const size_t mark = color_mark(text.substr(at), next); mark != 0) {
                draw_run();
                color = next;
                at += mark;
            } else {
                run.push_back(text[at++]);
            }
        }
        draw_run();
    }

    void draw_chat() {
        const size_t count = std::min(messages.size(), messages_shown);
        for (size_t i = 0; i < count; i++) {
            const Message& message = messages[messages.size() - 1 - i];
            const float y = chat_bottom - static_cast<float>(i) * row_height;
            draw::rect(chat_left - 3, y - 1, draw::text_width(unmarked(message.text), pixel) + 6, row_height, behind_chat);
            draw_marked(message.text, chat_left, y);
        }
    }

    // A line cut at its spaces into rows the chat's width holds.
    std::vector<std::string> wrapped(const std::string& line) {
        std::vector<std::string> rows_of_line;
        std::string row;
        size_t at = 0;
        while (at < line.size()) {
            const size_t space = line.find(' ', at);
            const std::string word = line.substr(at, space == std::string::npos ? std::string::npos : space - at + 1);
            if (!row.empty() && draw::text_width(unmarked(row + word), pixel) > chat_most) {
                rows_of_line.push_back(row);
                row.clear();
            }
            row += word;
            at += word.size();
        }
        rows_of_line.push_back(row);
        return rows_of_line;
    }
} // namespace

int a2ae_lua::overlay::add(Element element) {
    element.index = static_cast<int>(std::count_if(elements.begin(), elements.end(), [&](const Element& other) { return other.mod == element.mod; }));
    elements.push_back(std::move(element));
    return elements.back().index;
}

a2ae_lua::overlay::Element* a2ae_lua::overlay::find(std::string_view mod, int index) {
    const auto found = std::find_if(elements.begin(), elements.end(), [&](const Element& element) { return element.mod == mod && element.index == index; });
    return found == elements.end() ? nullptr : &*found;
}

void a2ae_lua::overlay::add_command(std::string name, std::string description) {
    commands.push_back({ std::move(name), std::move(description) });
}

void a2ae_lua::overlay::message(const std::string& line) {
    constexpr size_t kept = 32;
    size_t at = 0;
    while (at <= line.size()) {
        const size_t end = std::min(line.find('\n', at), line.size());
        for (std::string& row : wrapped(line.substr(at, end - at))) {
            messages.push_back({ std::move(row), message_frames });
        }
        at = end + 1;
    }
    while (messages.size() > kept) {
        messages.pop_front();
    }
}

int a2ae_lua::overlay::window_height() {
    int width = 0;
    int height = 0;
    if (window != nullptr) {
        SDL_GetWindowSizeInPixels(window, &width, &height);
    }
    return height;
}

bool a2ae_lua::overlay::frame(const Handlers& handlers) {
    read_keys();
    if (pressed(SDL_SCANCODE_F2)) {
        if (open) {
            close();
        } else {
            open = true;
        }
    }
    if (open) {
        const std::vector<Row> list = rows();
        take_keys(list, handlers);
    }
    if (open) {
        draw_list(rows());
    } else {
        draw_chat();
    }
    for (Message& message : messages) {
        message.frames_left--;
    }
    while (!messages.empty() && messages.front().frames_left <= 0) {
        messages.pop_front();
    }
    settling = settling && !open && any_key_down();
    return open || settling;
}
