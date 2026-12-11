// What mods show a player outside the game's own picture (lua_overlay.h): the model the menu shows (lua_menu.h), what
// opens and closes it, and the chat, popups and notices drawn into the game's picture.

#include "lua_overlay.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include "SDL.h"
#else
#include "SDL2/SDL.h"
#endif

#include "lua_draw.h"
#include "lua_menu.h"

extern SDL_Window* window; // src/main/main.cpp

namespace {
    namespace draw = a2ae_lua::draw;
    namespace menu = a2ae_lua::menu;
    using a2ae_lua::overlay::Command;
    using a2ae_lua::overlay::Element;
    using a2ae_lua::overlay::Handlers;
    using a2ae_lua::overlay::LogLine;
    using a2ae_lua::overlay::ModRow;
    using a2ae_lua::overlay::Pad;
    using a2ae_lua::overlay::Sound;

    // The game's own look: its dialog boxes are black at alpha 150 with white text, and its titles are in its HUD
    // letters (the pause screen's PAUSE).
    constexpr draw::Color white{ 255, 255, 255, 255 };
    constexpr draw::Color notice_red{ 255, 0, 0, 255 };
    constexpr draw::Color dialog_box{ 0, 0, 0, 150 };

    // Text of the font's own size, on the game's screen of 320 by 240.
    constexpr draw::Size pixel{ 1, 1 };
    constexpr float row_height = 11;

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

    constexpr size_t log_kept = 400;

    // The game's controller: the buttons that open the menu while the game is paused.
    constexpr uint16_t button_l = 0x0020;

    // A chat line or a popup, and the frames it has left.
    struct Shown {
        std::string text;
        int frames_left;
    };

    std::vector<Element> elements;
    std::vector<Command> commands;
    std::vector<ModRow> mods;
    std::deque<Shown> messages;
    std::deque<Shown> popups;
    std::deque<LogLine> log_lines;
    size_t log_count = 0;
    std::string notice;
    int notice_left = 0;

    bool open = false;
    bool settling = false; // closed, and a key or button is still down that the game would take as its own
    bool paused = false;
    bool changed = false;    // the model changed since the menu was last told
    std::string switch_said; // what the last switch of a mod did, which the mod's details say
    a2ae_lua::overlay::HudArt art; // the game's HUD art as the menu last opened
    bool f2_was_down = false;
    uint16_t buttons_were_down = 0;

    menu::Contents contents() {
        return { mods, elements, commands, { log_lines.begin(), log_lines.end() }, log_count, switch_said, art };
    }

    bool any_key_down() {
        int count = 0;
        const Uint8* keys = SDL_GetKeyboardState(&count);
        return std::any_of(keys, keys + count, [](Uint8 key) { return key != 0; });
    }

    void close(const Handlers& handlers) {
        open = false;
        settling = true;
        menu::hide();
        handlers.sound(Sound::Close);
    }

    // What the player did in the menu, done on the game's thread, where the mods' functions may be called.
    void take(const menu::Action& action, const Handlers& handlers) {
        switch (action.what) {
        case menu::Action::What::Close: close(handlers); break;
        case menu::Action::What::Switch: {
            const auto mod = std::find_if(mods.begin(), mods.end(), [&action](const ModRow& row) { return row.id == action.id; });
            if (mod == mods.end()) {
                break;
            }
            mod->enabled = !mod->enabled;
            const a2ae_lua::overlay::Switched done = handlers.switched(*mod);
            if (done.refused) {
                mod->enabled = !mod->enabled;
            }
            for (ModRow& other : mods) {
                if (std::find(done.also_off.begin(), done.also_off.end(), other.id) != done.also_off.end()) {
                    other.enabled = false;
                }
            }
            switch_said = done.said.empty() ? "Applies the next time the game starts." : done.said;
            changed = true;
            break;
        }
        case menu::Action::What::Change:
            if (Element* element = a2ae_lua::overlay::find(action.element.index); element != nullptr) {
                element->checked = action.element.checked;
                element->value = action.element.value;
                element->text = action.element.text;
                handlers.changed(*element);
            }
            break;
        case menu::Action::What::Command:
            close(handlers); // so that what the command says in the chat is seen
            handlers.command(action.line);
            break;
        case menu::Action::What::Sound: handlers.sound(action.sound); break;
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
        const size_t count = std::min(messages.size(), messages_shown);
        for (size_t i = 0; i < count; i++) {
            const Shown& message = messages[messages.size() - 1 - i];
            const float y = chat_bottom - static_cast<float>(i) * row_height;
            const float shows = opacity(message.frames_left);
            draw::rect(chat_left - 3, y - 1, draw::text_width(draw::unmarked(message.text), pixel.x) + 6, row_height, faded(dialog_box, shows));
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

    // Each popup as a little dialog box with the game's star before its first line, as sm64coopdx marks its popups.
    void draw_popups(const Handlers& handlers) {
        constexpr float star_side = 9;
        constexpr float star_room = star_side + 3;
        const uint32_t star = handlers.hud_picture('*');
        const float before = star != 0 ? star_room : 0;
        float y = popup_top;
        for (auto popup = popups.rbegin(); popup != popups.rend(); ++popup) {
            const std::vector<std::string> lines = rows_of(popup->text, popup_most);
            float width = 0;
            for (const std::string& line : lines) {
                width = std::max(width, draw::text_width(draw::unmarked(line), pixel.x));
            }
            const float height = static_cast<float>(lines.size()) * row_height + 3;
            const float shows = opacity(popup->frames_left);
            const float left = popup_right - width - before - 8;
            draw::rect(left, y, width + before + 8, height, faded(dialog_box, shows));
            if (star != 0) {
                draw::texture(star, 16, left + 3, y + 1, star_side, star_side, faded(white, shows));
            }
            for (size_t i = 0; i < lines.size(); i++) {
                draw::marked_text(lines[i], left + before + 4, y + 2 + static_cast<float>(i) * row_height, pixel, white, shows);
            }
            y += height + 2;
        }
    }

    // Words in the game's HUD letters across the screen's middle, each letter `side` pixels square and set 12 of its 16
    // texels apart as the game sets them. False, with nothing drawn, if the game has no picture of one of the letters.
    bool draw_hud_words(std::string_view words, float y, float side, const Handlers& handlers) {
        const float advance = side * 12 / 16;
        std::vector<uint32_t> pictures;
        for (const char c : words) {
            pictures.push_back(c == ' ' ? 0 : handlers.hud_picture(c));
            if (c != ' ' && pictures.back() == 0) {
                return false;
            }
        }
        float x = std::round((draw::screen_width - advance * static_cast<float>(words.size())) / 2);
        for (const uint32_t picture : pictures) {
            if (picture != 0) {
                draw::texture(picture, 16, x, y, side, side, white);
            }
            x += advance;
        }
        return true;
    }

    // A line of its own in the screen's middle, across, in a dialog box.
    void draw_centered(const std::string& text, float y, draw::Color color) {
        constexpr draw::Color behind = dialog_box;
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
    changed = true;
    return elements.back().index;
}

a2ae_lua::overlay::Element* a2ae_lua::overlay::find(int index) {
    changed = true; // the caller may change it
    return index >= 0 && static_cast<size_t>(index) < elements.size() ? &elements[static_cast<size_t>(index)] : nullptr;
}

void a2ae_lua::overlay::add_command(std::string name, std::string description) {
    commands.push_back({ std::move(name), std::move(description) });
    changed = true;
}

void a2ae_lua::overlay::set_mods(std::vector<ModRow> all) {
    mods = std::move(all);
    changed = true;
}

void a2ae_lua::overlay::set_mod_status(const std::string& id, std::string status, std::string note) {
    for (ModRow& mod : mods) {
        if (mod.id == id) {
            mod.status = std::move(status);
            mod.note = std::move(note);
            changed = true;
        }
    }
}

void a2ae_lua::overlay::set_mod_cost(const std::string& id, const ModCost& cost) {
    for (ModRow& mod : mods) {
        if (mod.id == id) {
            mod.measured = true;
            mod.cost = cost;
            changed = true;
        }
    }
}

void a2ae_lua::overlay::set_mod_missing(const std::string& id, std::vector<std::string> missing) {
    for (ModRow& mod : mods) {
        if (mod.id == id) {
            mod.missing = std::move(missing);
            changed = true;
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
    std::string plain = draw::unmarked(line);
    std::replace(plain.begin(), plain.end(), '\t', ' ');
    log_lines.push_back({ std::move(plain), is_fault });
    log_count++;
    while (log_lines.size() > log_kept) {
        log_lines.pop_front();
    }
    changed = true;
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

bool a2ae_lua::overlay::input(const Pad& pad, const Handlers& handlers) {
    int count = 0;
    const Uint8* keys = SDL_GetKeyboardState(&count);
    const bool f2_down = SDL_SCANCODE_F2 < count && keys[SDL_SCANCODE_F2] != 0;
    const bool f2 = f2_down && !f2_was_down;
    f2_was_down = f2_down;
    const auto pressed = static_cast<uint16_t>(pad.down & ~buttons_were_down);
    buttons_were_down = pad.down;
    paused = pad.paused;
    // As sm64coopdx's panel is opened, with a shoulder button while the game is paused: L here, as B3313's own pause
    // screen has R. And with F2 wherever the game is. While the menu is open it takes the controller, and the game
    // reads none.
    if (!open && (f2 || (pad.paused && (pressed & button_l) != 0))) {
        art = handlers.art(); // read again each time, as B3313 may change its HUD by area
        if (menu::show(contents())) {
            open = true;
            changed = false;
            handlers.sound(Sound::Open);
        }
    } else if (open && f2) {
        close(handlers);
    }
    for (const menu::Action& action : menu::take_actions()) {
        if (open) {
            take(action, handlers);
        }
    }
    if (open && changed) {
        changed = false;
        menu::update(contents());
    }
    settling = settling && !open && (any_key_down() || pad.down != 0);
    return open || settling;
}

void a2ae_lua::overlay::draw(const Handlers& handlers) {
    constexpr float hint_letter = 12;
    if (!open) {
        draw_chat();
        draw_popups(handlers);
        // On the pause screen, how the menu opens, in the letters of the pause screen's own title where the game has
        // them all.
        if (paused && !draw_hud_words("L LUA MODS", hint_top, hint_letter, handlers)) {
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
