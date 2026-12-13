// What mods show a player outside the game's own picture (lua_overlay.h): the model the menu shows (lua_menu.h), what
// opens and closes it, and the chat, popups and notices drawn into the game's picture.

#include "lua_overlay.h"

#include <algorithm>
#include <cmath>
#include <deque>
#include <optional>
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
    constexpr draw::Color notice_red{ 255, 125, 125, 255 }; // the mods menu's red for a stopped mod
    constexpr draw::Color dialog_box{ 0, 0, 0, 150 };

    // Text of the mods' font at its own size, on the game's screen of 320 by 240.
    constexpr draw::Size pixel{ 1, 1 };
    constexpr float row_height = 11;

    // The notice of a failed script stays five seconds, in the game's thirty frames a second.
    constexpr int notice_frames = 150;
    constexpr float notice_top = 22;
    // The pause screen's hint, at its foot in the middle: B3313's pause screen leaves that free, between the chat's
    // corner and the minimap, and its top middle is where mods draw their own words.
    constexpr float hint_top = 240 - 6 - 12;

    // The chat and the popups are sm64coopdx's (src/pc/djui/djui_chat_box.c, djui_chat_message.c, djui_popup.c,
    // djui_inputbox.c and djui_theme.c's dark theme), measured in its units, which are a pixel of a window 1080 high at
    // its usual scale: here a unit is that much of the game's 240 lines, and large chat text is its scale of 1.5.
    constexpr float unit = draw::screen_height / 1080;

    // Its chat font has a cell of 8 by 16 pixels, two units each, and rows 26 units apart; the game's dialog font,
    // which it is made after, has the same cell. The mods' font, where the game's could not be read, is set so that
    // its capitals are as high.
    constexpr float font_units = 2;
    constexpr float mods_font_units = 2.5F;
    constexpr float line_units = 26;

    // The chat box: 600 by 400 at the lower left, kept 8 from the edges; in it the lines over the field typed in, 32
    // high. The lines' list is 2 inside its frame, with 2 between lines; each line's box 2 above and below its text and
    // 4 beside it, its text cut into rows 576 wide and at most 10 of them. Page Up and Page Down move it three
    // quarters of its height.
    constexpr float chat_width = 600;
    constexpr float chat_height = 400;
    constexpr float chat_edge = 8;
    constexpr float field_height = 32;
    constexpr float list_pad = 2;
    constexpr float line_gap = 2;
    constexpr float line_pad_x = 4;
    constexpr float line_pad_y = 2;
    constexpr float wrap_width = 576;
    constexpr size_t rows_most = 10;
    constexpr float page_share = 0.75F;
    // A line is shown 10 seconds, fading over its last as the fourth power of what is left, and gone below a tenth.
    // Shown, it is black at 180 behind white; while the chat is open every line is, at 120 across the whole width, on
    // the list's black at 128.
    constexpr int chat_seconds = 10;
    constexpr uint8_t line_alpha = 180;
    constexpr uint8_t open_line_alpha = 120;
    constexpr uint8_t open_list_alpha = 128;
    // The field: dark gray in a lighter frame 2 wide, its text a lighter gray, the cursor 2 wide and 0.8 of a cell
    // high, on for 25 frames and off for 25.
    constexpr draw::Color field_fill{ 22, 22, 22, 255 };
    constexpr draw::Color field_frame{ 75, 75, 75, 255 };
    constexpr draw::Color field_text{ 220, 220, 220, 255 };
    constexpr float field_frame_width = 2;
    constexpr int blink_frames = 25;
    // Lines' colors: a player's name lighter than their cap (127 and half of each channel), then what they said in
    // light gray; the bridge's own words as sm64coopdx gives a command's, in yellow.
    constexpr draw::Color said_gray{ 220, 220, 220, 255 };
    constexpr draw::Color command_yellow{ 0xFF, 0xF9, 0x82, 255 };

    // Popups: 400 wide and 32 high and 32 more for each row, kept 4 from the upper right, 4 between them, in a frame
    // 4 wide; black at 220 in a frame at 180, the text light gray in their middle with a shadow at 64 a unit down
    // and to the right. Each shows 6 seconds, fading as the square of what is left of its last. A new one slides
    // down from above as the whole list eases to its place, a quarter of the way again each frame.
    constexpr float popup_width = 400;
    constexpr float popup_row = 32;
    constexpr float popup_edge = 4;
    constexpr float popup_frame = 4;
    constexpr uint8_t popup_alpha = 220;
    constexpr uint8_t popup_frame_alpha = 180;
    constexpr uint8_t popup_shadow_alpha = 64;
    constexpr int popup_frames = 180;
    constexpr int frames_a_second = 30;

    // The list of players is sm64coopdx's (src/pc/djui/djui_panel_playerlist.c, djui_panel_menu.c and the dark theme):
    // a panel 710 wide in the screen's middle, black at 230 in a frame 8 wide at 200 and 16 inside it; its title 64
    // high, in letters of four colours by turns; under it a row for each of 16 players, 32 high and 4 apart, black at
    // 128, every other one darker; in each, 8 apart from its left, the player's head 32 square, their name 180 wide in
    // the colour of their cap, a word for them 100 wide in its middle, then where they are 200 wide and the act 100
    // wide, both to the right. B3313's levels are told by number here, and the area takes the act's place. The word for
    // a player is a mod's in sm64coopdx; here it is their role.
    constexpr float list_width = 710;
    constexpr float list_frame = 8;
    constexpr float list_padding = 16;
    constexpr float list_title = 64;
    constexpr float list_title_letter = 56;
    constexpr float list_row = 32;
    constexpr float list_row_gap = 4;
    constexpr size_t list_rows = 16;
    constexpr float list_cell_gap = 8;
    constexpr float head_side = 32;
    // A role's mark is 5 by 8 of the game's pixels, as the game's own list draws it: smaller, its pixels would not line
    // up with the screen's and its gaps would close.
    constexpr float mark_width = 24; // the mark's 5 pixels, and a little
    constexpr float name_width = 265;
    constexpr float level_width = 200;
    constexpr float area_width = 100;
    constexpr draw::Color list_fill{ 0, 0, 0, 230 };
    constexpr draw::Color list_edge{ 0, 0, 0, 200 };
    constexpr uint8_t row_alpha = 128;
    constexpr uint8_t row_light = 32;
    constexpr uint8_t row_dark = 16;
    constexpr draw::Color title_colors[] = { { 0xFF, 0x30, 0x30, 255 }, { 0x40, 0xE7, 0x40, 255 }, { 0x40, 0xB0, 0xFF, 255 }, { 0xFF, 0xEF, 0x40, 255 } };
    // The marks the game's own list and the panel put before a role's name, a crown for the host and a shield for a
    // moderator, as B3313 Extended Multiplayer's font draws them (TrollEngine/Multiplayer/font.txt), in its colours:
    // gold, as a crown is, and a light blue.
    constexpr draw::Color host_gold{ 255, 216, 0, 255 };
    constexpr draw::Color moderator_blue{ 110, 200, 255, 255 };
    constexpr std::array<std::string_view, 8> crown = { ".....", ".....", "#.#.#", "#.#.#", "#.#.#", "#####", "#####", "#####" };
    constexpr std::array<std::string_view, 8> shield = { ".....", "#####", "#####", "#####", "#####", ".###.", ".###.", "..#.." };
    constexpr uint8_t role_moderator = 1;
    constexpr uint8_t role_host = 2;
    // The list's buttons: the game's own list is held up with D-pad down, and sm64coopdx's with Tab.
    constexpr uint16_t button_d_down = 0x0400;

    // The names over the others' Marios are sm64coopdx's (src/pc/nametags.c), in its own pixels of the game's screen:
    // in its special font, whose cell of 8 by 16 is the game's dialog font's, 32 pixels high at a scale of 1, the scale
    // being 300 over how far ahead of the camera the place is, larger as the field of view narrows; centred on a place
    // 100 over the head (Seen's); in the colour of the player's name, outlined a quarter as
    // bright one of the font's pixels away on four sides; the nearer over the farther; faded out as the scale nears 4.
    // With their health shown sm64coopdx draws the game's power meter 90 wide over the name, its top 72 above the
    // name's; here eight wedges in a bar in the meter's colours stand for it, as the meter's pictures are not found in
    // every version's memory.
    constexpr float tag_reach = 300;
    constexpr float tag_font = 2; // the font's pixels, in the screen's, at a scale of 1
    constexpr float tag_mods_font = 2.5F;
    constexpr float tag_fade_scale = 4;
    constexpr float tag_outline = 0.25F;
    constexpr float health_width = 64;
    constexpr float health_height = 8;
    constexpr float health_gap = 4;

    constexpr size_t log_kept = 400;

    // The game's controller: the buttons that open the menu while the game is paused.
    constexpr uint16_t button_l = 0x0020;

    // A stretch of text in one colour, and a line of them.
    struct Run {
        std::string text;
        draw::Color color;
    };
    using Runs = std::vector<Run>;

    // A line of the chat whole, cut into rows as it is drawn (large text cuts it otherwise), with the frames since it
    // came and whether it says how things stand.
    struct ChatEntry {
        Runs line;
        int age = 0;
        bool status = false;
        bool session = false; // the session's, not a mod's
    };

    // A popup, and the frames since it came.
    struct PopupEntry {
        Runs text;
        int age = 0;
        bool session = false;
    };

    // The chat keeps as many lines as the bridge does; popups go once shown.
    constexpr size_t chat_kept = 200;
    constexpr size_t popups_kept = 8;

    std::vector<Element> elements;
    std::vector<Command> commands;
    std::vector<ModRow> mods;
    std::deque<ChatEntry> chat;
    std::deque<PopupEntry> popups;
    // What the bridge last said is shown of the chat besides its lines; before it first said, every line it gives is
    // what was said before this game linked, kept to be read back and not shown as new.
    a2ae_lua::net::ChatView view;
    bool viewed = false;
    float popups_y = popup_edge; // where the newest popup's top is, in units, easing down to its place
    // Who is in the session, while this game draws them, and whether the list is held up.
    std::optional<a2ae_lua::net::Players> session_players;
    bool list_held = false;
    int blink = 0;               // frames since the line typed last changed
    // A sound for a line or popup that came between drawings, played at the next on the game's thread.
    std::optional<a2ae_lua::overlay::Sound> owed_sound;
    std::deque<LogLine> log_lines;
    size_t log_count = 0;
    std::string fault_notice;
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

    draw::Color faded(draw::Color color, float by) {
        color.a = static_cast<uint8_t>(std::clamp(static_cast<float>(color.a) * by, 0.0F, 255.0F));
        return color;
    }

    // The text in runs of one colour, its colour marks obeyed, beginning in `base`.
    Runs runs_of(std::string_view text, draw::Color base) {
        Runs runs;
        draw::Color now = base;
        size_t begin = 0;
        const auto end_run = [&](size_t end) {
            if (end > begin) {
                runs.push_back({ std::string(text.substr(begin, end - begin)), now });
            }
        };
        for (size_t at = 0; at < text.size();) {
            draw::Color marked = now;
            bool is_reset = false;
            if (const size_t mark = draw::color_mark(text.substr(at), marked, is_reset); mark != 0) {
                end_run(at);
                now = is_reset ? base : marked;
                at += mark;
                begin = at;
            } else {
                at++;
            }
        }
        end_run(text.size());
        return runs;
    }

    // sm64coopdx's colour of a player's name: halfway from their cap's to white, less a little.
    draw::Color name_color(const a2ae_lua::net::Rgb& cap) {
        const auto light = [](uint8_t channel) { return static_cast<uint8_t>(127 + channel / 2); };
        return { light(cap[0]), light(cap[1]), light(cap[2]), 255 };
    }

    // How text is drawn at a scale of the units: the game's font where it was read, else the mods'.
    struct Lettering {
        draw::Face face;
        draw::Size pixel;
        float cell_top; // from a row's top to its glyphs' cells', so capitals sit in the row's middle

        explicit Lettering(float scale) {
            const bool game = draw::has_game_face();
            face = game ? draw::Face::Game : draw::Face::Mods;
            const float side = (game ? font_units : mods_font_units) * unit * scale;
            pixel = { side, side };
            // The game's capitals are on its cell's rows 3 to 12, so a row of 26 units centres them 2 units up.
            cell_top = game ? -2 * unit * scale : 4 * unit * scale;
        }
        float width(const Runs& runs) const {
            float sum = 0;
            for (const Run& run : runs) {
                sum += draw::text_width(run.text, pixel.x, face);
            }
            return sum;
        }
        // The runs with their row's top at y; `opacity` scales every colour's alpha.
        void draw(const Runs& runs, float x, float y, float opacity) const {
            for (const Run& run : runs) {
                draw::text(run.text, x, y + cell_top, pixel, faded(run.color, opacity), face);
                x += draw::text_width(run.text, pixel.x, face);
            }
        }
    };

    // A line cut into rows that `width` holds, at its spaces where it can, at most `most` rows, and at line ends.
    std::vector<Runs> cut(const Runs& line, float width, const Lettering& letters, size_t most) {
        std::vector<Runs> rows(1);
        float across = 0;
        const auto new_row = [&] {
            rows.emplace_back();
            across = 0;
        };
        const auto put = [&](std::string_view piece, draw::Color color) {
            Runs& row = rows.back();
            if (!row.empty() && row.back().color.r == color.r && row.back().color.g == color.g &&
                row.back().color.b == color.b && row.back().color.a == color.a) {
                row.back().text += piece;
            } else {
                row.push_back({ std::string(piece), color });
            }
            across += draw::text_width(piece, letters.pixel.x, letters.face);
        };
        for (const Run& run : line) {
            size_t at = 0;
            while (at < run.text.size() && rows.size() <= most) {
                if (run.text[at] == '\n') {
                    new_row();
                    at++;
                    continue;
                }
                const size_t space = run.text.find_first_of(" \n", at);
                const size_t end = space == std::string::npos ? run.text.size() : space + (run.text[space] == ' ' ? 1 : 0);
                const std::string_view word = std::string_view(run.text).substr(at, end - at);
                const float wide = draw::text_width(word, letters.pixel.x, letters.face);
                if (across + wide > width && across > 0) {
                    new_row();
                }
                if (wide <= width) {
                    put(word, run.color);
                } else {
                    // A word wider than a row is cut where it must be.
                    for (const char c : word) {
                        const std::string_view one(&c, 1);
                        if (across + draw::text_width(one, letters.pixel.x, letters.face) > width && across > 0) {
                            new_row();
                        }
                        put(one, run.color);
                    }
                }
                at = end;
            }
        }
        if (rows.size() > most) {
            rows.resize(most);
        }
        return rows;
    }

    // How much of itself a line of the chat closed still shows: all for all but its last second, then the fourth power
    // of what is left of it, and nothing below a tenth.
    float chat_opacity(int age) {
        const float seconds = view.seconds != 0 ? static_cast<float>(view.seconds) : static_cast<float>(chat_seconds);
        const float left = seconds - static_cast<float>(age) / frames_a_second;
        const float shows = left >= 1 ? 1 : std::pow(std::max(left, 0.0F), 4.0F);
        return shows > 0.1F ? shows : 0;
    }

    // The field the line is typed in, with the cursor at its end, blinking, and as much of the line's end as fits.
    void draw_field(const std::string& draft, float left, float top, float width, float u, const Lettering& letters) {
        const float frame = field_frame_width * u;
        const float height = field_height * u;
        draw::rect(left, top, width, height, field_frame);
        draw::rect(left + frame, top + frame, width - 2 * frame, height - 2 * frame, field_fill);
        const float text_left = left + 2 * frame;
        const float room = width - 4 * frame - 2 * u;
        std::string_view shown = draft;
        while (!shown.empty() && draw::text_width(shown, letters.pixel.x, letters.face) > room) {
            shown.remove_prefix(1);
        }
        const float row_top = top + (field_height - line_units) / 2 * u;
        letters.draw({ { std::string(shown), field_text } }, text_left, row_top, 1);
        if (blink / blink_frames % 2 == 0) {
            const float cursor_x = text_left + draw::text_width(shown, letters.pixel.x, letters.face);
            constexpr float cursor_height = 0.8F * 32;
            draw::rect(cursor_x, top + (field_height - cursor_height) / 2 * u, 2 * u, cursor_height * u, field_text);
        }
    }

    // The chat at the lower left: closed, the newest lines each in a box as wide as it, fading; open (or under the
    // mouse), every line across the box over a darker list, as far back as the player paged, and with it open, the
    // field with the line being typed.
    void draw_chat() {
        const bool is_open = view.draft.has_value();
        const bool shows_all = is_open || view.hovering;
        const float scale = view.large ? 1.5F : 1;
        const float u = unit * scale;
        const Lettering letters(scale);
        const float left = chat_edge * u;
        const float inner = (chat_width - 2 * chat_edge) * u;
        const float field_top = draw::screen_height - (chat_edge + field_height) * u;
        const float list_top = draw::screen_height - chat_height * u;
        const float list_height = field_top - list_top;
        const float line_x = left + list_pad * u;
        const float line_width = inner - 2 * list_pad * u;
        const auto rows_height = [u](size_t rows) { return (static_cast<float>(rows) * line_units + 4 * line_pad_y) * u; };

        float back = 0; // how far up the lines are moved, as the player paged back
        if (shows_all) {
            draw::rect(left, list_top, inner, list_height, { 0, 0, 0, open_list_alpha });
            float all = list_pad * u;
            for (const ChatEntry& entry : chat) {
                all += rows_height(cut(entry.line, wrap_width * u, letters, rows_most).size()) + line_gap * u;
            }
            const float page = page_share * list_height;
            back = std::min(static_cast<float>(view.pages_back) * page, std::max(0.0F, all - list_height));
        }
        float bottom = field_top - list_pad * u + back;
        size_t shown = 0;
        for (auto entry = chat.rbegin(); entry != chat.rend(); ++entry) {
            const float shows = shows_all ? 1 : chat_opacity(entry->age);
            if (shows == 0 || (!shows_all && view.lines_most != 0 && shown >= view.lines_most)) {
                break; // older lines are older still
            }
            const std::vector<Runs> rows = cut(entry->line, wrap_width * u, letters, rows_most);
            const float top = bottom - rows_height(rows.size());
            if (top < list_top - 0.5F) {
                break; // a line the list cuts off, and every one above it
            }
            if (bottom <= field_top + 0.5F) {
                float width = line_width;
                if (!shows_all) {
                    width = 0;
                    for (const Runs& row : rows) {
                        width = std::max(width, letters.width(row));
                    }
                    width += 2 * line_pad_x * u;
                }
                const uint8_t alpha = shows_all ? open_line_alpha : static_cast<uint8_t>(line_alpha * shows);
                draw::rect(line_x, top, width, bottom - top, { 0, 0, 0, alpha });
                for (size_t row = 0; row < rows.size(); row++) {
                    letters.draw(rows[row], line_x + line_pad_x * u, top + 2 * line_pad_y * u + static_cast<float>(row) * line_units * u, shows);
                }
                shown++;
            }
            bottom = top - line_gap * u;
        }
        if (is_open) {
            draw_field(*view.draft, left, field_top, inner, u, letters);
        }
    }

    // The popups at the upper right, the newest on top, each its rows in the middle of a box in a frame, with a shadow.
    void draw_popups() {
        const float u = unit;
        const Lettering letters(1);
        const float width = popup_width * u;
        const float left = draw::screen_width - (popup_edge + popup_width) * u;
        const float frame = popup_frame * u;
        float top = popups_y * u;
        for (auto popup = popups.rbegin(); popup != popups.rend(); ++popup) {
            const std::vector<Runs> rows = cut(popup->text, width - 4 * frame, letters, rows_most);
            const float height = (static_cast<float>(rows.size()) + 1) * popup_row * u;
            const float left_of_it = std::min(1.0F, static_cast<float>(popup_frames - popup->age) / frames_a_second);
            const float shows = left_of_it * left_of_it;
            const draw::Color edge{ 0, 0, 0, static_cast<uint8_t>(popup_frame_alpha * shows) };
            draw::rect(left, top, width, frame, edge);
            draw::rect(left, top + height - frame, width, frame, edge);
            draw::rect(left, top + frame, frame, height - 2 * frame, edge);
            draw::rect(left + width - frame, top + frame, frame, height - 2 * frame, edge);
            draw::rect(left + frame, top + frame, width - 2 * frame, height - 2 * frame, { 0, 0, 0, static_cast<uint8_t>(popup_alpha * shows) });
            float row_top = top + (height - static_cast<float>(rows.size()) * popup_row * u) / 2;
            for (const Runs& row : rows) {
                const float x = left + (width - letters.width(row)) / 2;
                // Centred in a row of 32 units, as the font's rows are 26 apart.
                const float y = row_top + (popup_row - line_units) / 2 * u;
                Runs shadow = row;
                for (Run& run : shadow) {
                    run.color = { 0, 0, 0, popup_shadow_alpha };
                }
                letters.draw(shadow, x + u, y + u, shows);
                letters.draw(row, x, y, shows);
                row_top += popup_row * u;
            }
            top += height + popup_edge * u;
        }
        // The list eases to its place a quarter of the way at a time: 4 is where y = y * 0.75 + 1 rests.
        popups_y = popups_y * 0.75F + 1;
    }

    // A player's health over their name, its top at y: as many of eight wedges as they have, in the colour the game's
    // power meter takes at that health, the rest dark.
    void draw_health(uint8_t told, float x, float y, float scale, float opacity) {
        constexpr int wedges = 8;
        if (told == 0 || told > wedges + 1) {
            return;
        }
        const int health = told - 1;
        // The meter's own: blue when full or nearly, green, yellow, then red.
        const draw::Color color = health >= 7 ? draw::Color{ 80, 170, 255, 255 }
                                  : health >= 5 ? draw::Color{ 64, 220, 64, 255 }
                                  : health >= 3 ? draw::Color{ 255, 224, 0, 255 }
                                                : draw::Color{ 255, 48, 48, 255 };
        const float width = health_width * scale;
        const float height = health_height * scale;
        const float edge = std::max(scale, 0.5F);
        const float left = x - width / 2;
        draw::rect(left - edge, y - edge, width + 2 * edge, height + 2 * edge, faded({ 0, 0, 0, 255 }, opacity));
        const float cell = width / wedges;
        for (int wedge = 0; wedge < wedges; wedge++) {
            const draw::Color fill = wedge < health ? color : draw::Color{ 40, 40, 40, 255 };
            draw::rect(left + static_cast<float>(wedge) * cell + edge / 2, y, cell - edge, height, faded(fill, opacity));
        }
    }

    // The names over the others' Marios that are on the screen, the farthest first.
    void draw_name_tags(const a2ae_lua::overlay::Scene& scene) {
        struct Tag {
            const a2ae_lua::net::Player* player;
            const a2ae_lua::overlay::Seen* seen;
            float scale;
        };
        std::vector<Tag> tags;
        for (const a2ae_lua::net::Player& player : session_players->rows) {
            if (player.slot >= a2ae_lua::overlay::remote_slots) {
                continue; // this game's own player, whose name sm64coopdx does not show
            }
            const a2ae_lua::overlay::Seen& seen = scene.others.at(player.slot);
            if (seen.on_screen && seen.depth > 0) {
                tags.push_back({ &player, &seen, tag_reach / seen.depth * scene.fov_scale });
            }
        }
        std::sort(tags.begin(), tags.end(), [](const Tag& a, const Tag& b) { return a.scale < b.scale; });
        const bool game = draw::has_game_face();
        const draw::Face face = game ? draw::Face::Game : draw::Face::Mods;
        constexpr float cell_height = 16;
        for (const Tag& tag : tags) {
            const float opacity = std::clamp(tag_fade_scale - tag.scale, 0.0F, 1.0F);
            if (opacity <= 0) {
                continue;
            }
            const float side = (game ? tag_font : tag_mods_font) * tag.scale;
            const draw::Size pixel{ side, side };
            const std::string& name = tag.player->name;
            const float left = tag.seen->x - draw::text_width(name, side, face) / 2;
            const float top = tag.seen->y - cell_height * tag_font * tag.scale / 2;
            const draw::Color color = name_color(tag.player->color);
            const auto dark = [](uint8_t channel) { return static_cast<uint8_t>(static_cast<float>(channel) * tag_outline); };
            const draw::Color outline = faded({ dark(color.r), dark(color.g), dark(color.b), 255 }, opacity);
            const float off = tag_font * tag.scale / 2;
            draw::text(name, left - off, top, pixel, outline, face);
            draw::text(name, left + off, top, pixel, outline, face);
            draw::text(name, left, top - off, pixel, outline, face);
            draw::text(name, left, top + off, pixel, outline, face);
            draw::text(name, left, top, pixel, faded(color, opacity), face);
            if (session_players->health_shown) {
                draw_health(tag.seen->health, tag.seen->x, top - (health_gap + health_height) * tag.scale, tag.scale, opacity);
            }
        }
    }

    // A role's mark with its top left at x, y, each of its pixels `pixel` square: nothing for a player with no role.
    void draw_role_mark(uint8_t role, float x, float y, float pixel) {
        if (role != role_host && role != role_moderator) {
            return;
        }
        const auto& rows = role == role_host ? crown : shield;
        const draw::Color color = role == role_host ? host_gold : moderator_blue;
        for (size_t row = 0; row < rows.size(); row++) {
            for (size_t column = 0; column < rows[row].size(); column++) {
                if (rows[row][column] == '#') {
                    draw::rect(x + static_cast<float>(column) * pixel, y + static_cast<float>(row) * pixel, pixel, pixel, color);
                }
            }
        }
    }

    // The runs that fit `width`: the name's end goes first, then what follows it.
    Runs fitted(std::string name, draw::Color name_in, std::string after, float width, const Lettering& letters) {
        const auto runs = [&] { return Runs{ { name, name_in }, { after, said_gray } }; };
        while (!name.empty() && letters.width(runs()) > width) {
            name.pop_back();
        }
        while (!after.empty() && letters.width(runs()) > width) {
            after.pop_back();
        }
        return runs();
    }

    // The list of players in the screen's middle: the title, then a row for each player, this game's own first.
    void draw_player_list(const a2ae_lua::overlay::Scene& scene, const Handlers& handlers) {
        const float u = unit;
        const Lettering letters(1);
        // As tall as the players listed need, not sm64coopdx's sixteen rows always, which a few players leave mostly empty.
        const size_t rows = std::clamp<size_t>(session_players->rows.size(), 1, list_rows);
        const float body = static_cast<float>(rows) * list_row + static_cast<float>(rows - 1) * list_row_gap;
        const float width = list_width * u;
        const float height = (2 * (list_frame + list_padding) + list_title + body) * u;
        const float left = std::round((draw::screen_width - width) / 2);
        const float top = std::round((draw::screen_height - height) / 2);
        const float frame = list_frame * u;
        draw::rect(left, top, width, frame, list_edge);
        draw::rect(left, top + height - frame, width, frame, list_edge);
        draw::rect(left, top + frame, frame, height - 2 * frame, list_edge);
        draw::rect(left + width - frame, top + frame, frame, height - 2 * frame, list_edge);
        draw::rect(left + frame, top + frame, width - 2 * frame, height - 2 * frame, list_fill);

        // The title, in the game's HUD letters where it has them all, else in its dialog font, its foot at the title's.
        constexpr std::string_view title = "PLAYERS";
        const float inside = left + (list_frame + list_padding) * u;
        const float inner_width = width - 2 * (list_frame + list_padding) * u;
        const float title_foot = top + (list_frame + list_padding + list_title) * u;
        const float letter = list_title_letter * u;
        const float advance = letter * 12 / 16;
        std::vector<uint32_t> pictures;
        for (const char c : title) {
            pictures.push_back(handlers.hud_picture(c));
        }
        if (std::all_of(pictures.begin(), pictures.end(), [](uint32_t picture) { return picture != 0; })) {
            float x = std::round(inside + (inner_width - advance * static_cast<float>(title.size())) / 2);
            for (size_t i = 0; i < pictures.size(); i++) {
                draw::texture(pictures[i], 16, x, title_foot - letter, letter, letter, title_colors[i % std::size(title_colors)]);
                x += advance;
            }
        } else {
            Runs runs;
            for (size_t i = 0; i < title.size(); i++) {
                runs.push_back({ std::string(1, title[i]), title_colors[i % std::size(title_colors)] });
            }
            const Lettering large(2);
            large.draw(runs, inside + (inner_width - large.width(runs)) / 2, title_foot - line_units * 2 * u, 1);
        }

        float row_top = title_foot;
        size_t index = 0;
        for (const a2ae_lua::net::Player& player : session_players->rows) {
            if (index == list_rows) {
                break;
            }
            const uint8_t shade = index % 2 == 0 ? row_light : row_dark;
            draw::rect(inside, row_top, inner_width, list_row * u, { shade, shade, shade, row_alpha });
            const float text_top = row_top + (list_row - line_units) / 2 * u;
            float x = inside + list_cell_gap * u;
            if (scene.mario_head != 0) {
                draw::texture(scene.mario_head, 16, x, row_top, head_side * u, head_side * u, white);
            }
            x += (head_side + list_cell_gap) * u;
            draw_role_mark(player.role, std::round(x), std::round(row_top + (list_row * u - 8) / 2), 1);
            x += (mark_width + list_cell_gap) * u;
            letters.draw(fitted(player.name, name_color(player.color), player.after, name_width * u, letters), x, text_top, 1);
            x += (name_width + list_cell_gap) * u;
            // Where they are: this game's own player where the game is, another where their state says, and nowhere
            // while the game has no state of theirs (they are at a menu, or not in play).
            const bool own = player.slot >= a2ae_lua::overlay::remote_slots;
            const a2ae_lua::overlay::Seen* seen = own ? nullptr : &scene.others.at(player.slot);
            if (own || seen->in_game) {
                const Runs level{ { "Level " + std::to_string(own ? scene.level : seen->level), said_gray } };
                const Runs area{ { "Area " + std::to_string(own ? scene.area : seen->area), said_gray } };
                letters.draw(level, x + level_width * u - letters.width(level), text_top, 1);
                x += (level_width + list_cell_gap) * u;
                letters.draw(area, x + area_width * u - letters.width(area), text_top, 1);
            }
            row_top += (list_row + list_row_gap) * u;
            index++;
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

    // A frame on: each line and popup a frame older, the popups shown their time let go.
    void age() {
        for (ChatEntry& entry : chat) {
            entry.age = std::min(entry.age + 1, chat_seconds * frames_a_second * 100);
        }
        for (PopupEntry& popup : popups) {
            popup.age++;
        }
        while (!popups.empty() && popups.front().age >= popup_frames) {
            popups.pop_front();
        }
        blink++;
    }

    void add_line(Runs line, bool status, bool is_new, bool session) {
        if (status && !chat.empty() && chat.back().status) {
            chat.pop_back();
        }
        // A line from before this game linked is kept to page back to, as one shown its time already.
        chat.push_back({ std::move(line), is_new ? 0 : 255 * frames_a_second, status, session });
        while (chat.size() > chat_kept) {
            chat.pop_front();
        }
    }

    void add_popup(Runs text, bool session) {
        const Lettering letters(1);
        const size_t rows = cut(text, (popup_width - 4 * popup_frame) * unit, letters, rows_most).size();
        popups_y -= (static_cast<float>(rows) + 1) * popup_row + popup_edge;
        popups.push_back({ std::move(text), 0, session });
        while (popups.size() > popups_kept) {
            popups.pop_front();
        }
        owed_sound = a2ae_lua::overlay::Sound::Popup;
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
    add_line(runs_of(line, white), false, true, false);
}

void a2ae_lua::overlay::popup(const std::string& text) {
    add_popup(runs_of(text, said_gray), false);
}

void a2ae_lua::overlay::chat_line(const net::ChatLine& line) {
    using net::Speaker;
    Runs runs;
    switch (line.speaker) {
    case Speaker::Player:
    case Speaker::Me:
        runs.push_back({ line.name, name_color(line.color) });
        runs.push_back({ ": " + line.text, said_gray });
        break;
    case Speaker::Server: runs.push_back({ line.text, white }); break;
    case Speaker::Bridge:
    case Speaker::Status: runs.push_back({ line.text, command_yellow }); break;
    }
    add_line(std::move(runs), line.speaker == Speaker::Status, viewed, true);
    if (viewed && line.speaker == Speaker::Player) {
        owed_sound = Sound::MessageIn;
    } else if (viewed && line.speaker == Speaker::Me) {
        owed_sound = Sound::MessageOut;
    }
}

void a2ae_lua::overlay::chat_view(const net::ChatView& now) {
    if (now.draft != view.draft) {
        blink = 0;
    }
    view = now;
    viewed = true;
}

void a2ae_lua::overlay::notice(const net::Notice& notice) {
    add_popup({ { notice.name, name_color(notice.color) }, { " " + notice.words, said_gray } }, true);
}

void a2ae_lua::overlay::players(const net::Players& now) {
    session_players = now;
}

bool a2ae_lua::overlay::draws_players() {
    return session_players.has_value();
}

void a2ae_lua::overlay::list_input(uint16_t buttons_down) {
    int count = 0;
    const Uint8* keys = SDL_GetKeyboardState(&count);
    const bool tab = SDL_SCANCODE_TAB < count && keys[SDL_SCANCODE_TAB] != 0;
    // Not while a line is typed, when Tab is the line's, nor while the menu is open over everything.
    list_held = session_players.has_value() && !open && !view.draft.has_value() &&
                ((buttons_down & button_d_down) != 0 || tab);
}

void a2ae_lua::overlay::chat_ended() {
    // The ROM's chat, list and names show them from now on, and they are not to be seen twice.
    std::erase_if(chat, [](const ChatEntry& entry) { return entry.session; });
    std::erase_if(popups, [](const PopupEntry& popup) { return popup.session; });
    view = {};
    session_players.reset();
    list_held = false;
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
    fault_notice = "'" + mod + "' has script errors!";
    notice_left = notice_frames;
}

void a2ae_lua::overlay::stopped(const std::string& mod) {
    fault_notice = "'" + mod + "' was stopped";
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
        // The names under the chat, as sm64coopdx draws them with the game's HUD, and the list over it all.
        const std::optional<Scene> scene = session_players.has_value() ? std::optional(handlers.scene()) : std::nullopt;
        if (scene.has_value()) {
            draw_name_tags(*scene);
        }
        draw_chat();
        draw_popups();
        if (scene.has_value() && list_held) {
            draw_player_list(*scene, handlers);
        }
        if (owed_sound.has_value()) {
            handlers.sound(*owed_sound);
            owed_sound.reset();
        }
        // On the pause screen, how the menu opens, in the letters of the pause screen's own title where the game has
        // them all.
        if (paused && !draw_hud_words("L MODS", hint_top, hint_letter, handlers)) {
            draw_centered("L Mods", hint_top, white);
        }
    }
    if (notice_left > 0) {
        draw_centered(fault_notice, notice_top, notice_red);
        notice_left--;
    }
    age();
}
