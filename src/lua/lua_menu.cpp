// The list of Lua mods as a menu of recompui's (lua_menu.h).
//
// Every element is made and changed with the menu's context open: on the renderer's thread by recompui while it hands
// the menu the player's input, on the game's thread by show and update. `view` below is only touched then, so that
// lock is its lock too. The actions the player takes have a lock of their own, never held while the context is
// opened, so neither thread waits on the other's.
//
// Moving the focus is the menu's own, not recompui's: its rows are told of the stick, the D-pad and the arrows, and
// recompui's navigation is turned off (the document's navigation type is None, and each row's RmlUi navigation is
// none). recompui's would take left and right on a slider in a mod's details to the list beside it, and down from
// the list's last row into the details; here each direction does what the design says (research/lua-menu-design.md in
// the notes): up and down within a column, right into the chosen mod's details, left or B back to the list, up from
// the top to the tabs, and a slider takes A before left and right change it.

#include "lua_menu.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <mutex>
#include <unordered_set>
#include <utility>

#include "recompinput/players.h"
#include "recompinput/profiles.h"
#include "recompinput/recompinput.h"
#include "recompui/recompui.h"

#include "core/ui_context.h"
#include "elements/ui_clickable.h"
#include "elements/ui_document.h"
#include "elements/ui_element.h"
#include "elements/ui_image.h"
#include "elements/ui_label.h"
#include "elements/ui_scroll_container.h"
#include "elements/ui_svg.h"

#include "../../lib/xbrz/xbrz.h"
#include "lua_draw.h"

namespace {
    using a2ae_lua::menu::Action;
    using a2ae_lua::menu::Contents;
    using a2ae_lua::overlay::Kind;
    using a2ae_lua::overlay::ModRow;
    using a2ae_lua::overlay::Sound;
    using recompui::Color;
    using recompui::ContextId;
    using recompui::Element;
    using recompui::Event;
    using recompui::EventType;
    using recompui::Label;
    using recompui::NavDirection;
    using recompui::ResourceId;

    // A skin: the menu's colours and corners, and how it shows the game's art. The marks of what a mod's state is keep
    // their colours (below) in every skin, as they mean something.
    struct Skin {
        Color shade;          // over the game, behind the panel
        Color panel;
        Color hairline;       // the panel's border and the rules within it
        Color text;
        Color dim;            // descriptions
        Color faint;          // what is least read: categories, costs, the tabs not chosen
        Color title;          // a title's letters the game has no picture of
        Color accent;         // a slider taken and a text box with the focus
        Color focus;          // the ground of the row with the focus
        Color hover;          // of the row the pointer is over, and of the chosen mod's
        Color switch_on;      // an On switch's ground
        Color switch_on_text;
        Color star_on;        // the switch's star when the game's is not loaded
        Color switch_off;
        float radius;         // the panel's corners
        float row_radius;
        bool hud_title;       // titles in the game's HUD letters
        bool drained;         // the game's art in greys
    };

    // "Pause", the first: Super Mario 64's pause screen shades the game black at alpha 110 and its dialog boxes are
    // black at 150, with white text. The panel is darker than a dialog box, as it holds more and smaller text over a
    // moving game. "Recompiled": the program's own settings menu's navy, blue and corners, so the two look one family.
    // "B3313": the colours drained, as B3313's own menus and liminal places are, the HUD's letters in greys.
    constexpr std::array<Skin, a2ae_lua::menu::skin_count> skins{ {
        { { 0, 0, 0, 110 }, { 0, 0, 0, 185 }, { 255, 255, 255, 33 }, { 242, 242, 242, 255 }, { 242, 242, 242, 185 },
          { 242, 242, 242, 120 }, { 255, 217, 59, 255 }, { 255, 217, 59, 255 }, { 255, 255, 255, 30 }, { 255, 255, 255, 14 },
          { 242, 242, 242, 255 }, { 21, 23, 28, 255 }, { 214, 160, 0, 255 }, { 150, 150, 150, 255 }, 8, 6, true, false },
        { { 2, 7, 18, 150 }, { 7, 15, 34, 240 }, { 242, 242, 242, 51 }, { 242, 242, 242, 255 }, { 204, 204, 204, 255 },
          { 242, 242, 242, 128 }, { 242, 242, 242, 255 }, { 29, 93, 226, 255 }, { 29, 93, 226, 77 }, { 182, 194, 221, 26 },
          { 29, 93, 226, 255 }, { 245, 245, 245, 255 }, { 255, 215, 148, 255 }, { 242, 242, 242, 77 }, 16, 8, false, false },
        { { 0, 0, 0, 150 }, { 10, 10, 10, 220 }, { 255, 255, 255, 24 }, { 214, 214, 214, 255 }, { 214, 214, 214, 170 },
          { 214, 214, 214, 105 }, { 200, 200, 200, 255 }, { 200, 200, 200, 255 }, { 255, 255, 255, 22 }, { 255, 255, 255, 10 },
          { 200, 200, 200, 255 }, { 16, 16, 16, 255 }, { 120, 120, 120, 255 }, { 120, 120, 120, 255 }, 2, 2, true, true },
    } };
    const Skin* look = &skins[0];
    std::atomic<uint32_t> look_wanted{ 0 }; // set_look's, taken as the menu opens

    constexpr Color amber{ 246, 196, 83, 255 };
    constexpr Color red{ 255, 125, 125, 255 };
    constexpr Color gray{ 190, 190, 190, 255 };
    constexpr Color orange{ 246, 160, 83, 255 };
    constexpr Color transparent{ 0, 0, 0, 0 };

    // Sizes in recompui's units, a 1080th of the window's height: text at least 2 % of it.
    constexpr float page_margin = 64;
    constexpr float panel_most_width = 1560;
    constexpr float panel_padding = 28;
    constexpr float title_size = 44;
    constexpr float title_glyph = 48; // a letter of the HUD font, whose pictures have a texel of room around the letter
    constexpr float tab_size = 28;
    constexpr float row_size = 27;
    constexpr float body_size = 24;
    constexpr float small_size = 20;
    constexpr float chip_size = 18;
    constexpr float row_left = 40; // room for the triangle

    // A mod whose functions take this much of a frame on average is marked slow: 6 % of the game's 33 ms.
    constexpr double slow_ms = 2.0;

    // The panel zooms in as a dialog box does, from 110 % over 150 ms; the triangle steps every 266 ms (8 of the game's
    // frames), as the dialog's next-page triangle blinks.
    using Clock = std::chrono::steady_clock;
    constexpr auto open_time = std::chrono::milliseconds{ 150 };
    constexpr auto step_time = std::chrono::milliseconds{ 266 };
    constexpr float open_scale = 1.1F;
    constexpr float step_distance = 5;

    std::mutex actions_lock;
    std::vector<Action> actions;

    void act(Action action) {
        const std::scoped_lock guard{ actions_lock };
        actions.push_back(std::move(action));
    }

    void sound(Sound which) {
        act({ Action::What::Sound, {}, {}, {}, which });
    }

    // A mod's own words, as the menu shows them: without sm64coopdx's colour marks, and with the `\n` a header's line
    // holds as two characters read as a line break, as sm64coopdx reads it.
    std::string shown(const std::string& text) {
        std::string plain = a2ae_lua::draw::unmarked(text);
        for (size_t at = plain.find("\\n"); at != std::string::npos; at = plain.find("\\n", at + 1)) {
            plain.replace(at, 2, "\n");
        }
        return plain;
    }

    // A time, to a hundredth of a millisecond, or to a thousandth below that. A mod whose functions ran at all never
    // shows 0: that is for one that did not.
    std::string milliseconds(double ms) {
        std::array<char, 32> text{};
        if (ms == 0) {
            return "0 ms";
        }
        std::snprintf(text.data(), text.size(), ms < 0.01 ? "%.3f ms" : "%.2f ms", ms);
        return text.data();
    }

    std::string memory(size_t bytes) {
        constexpr size_t kilobyte = 1024;
        constexpr size_t megabyte = kilobyte * kilobyte;
        std::array<char, 32> text{};
        if (bytes > 0 && bytes < kilobyte / 2) {
            return "under 1 KB";
        }
        if (bytes < megabyte) {
            std::snprintf(text.data(), text.size(), "%zu KB", (bytes + kilobyte / 2) / kilobyte);
        } else {
            std::snprintf(text.data(), text.size(), "%.1f MB", static_cast<double>(bytes) / megabyte);
        }
        return text.data();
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
        return "In the last second: " + milliseconds(mod.cost.average_ms) + " a frame, " + milliseconds(mod.cost.worst_ms) +
               " in its slowest. It holds " + memory(mod.cost.bytes) + ".";
    }

    std::string number(double value) {
        std::array<char, 32> text{};
        std::snprintf(text.data(), text.size(), "%.0f", value);
        return text.data();
    }

    Label* text(ContextId context, Element* parent, const std::string& words, float size, Color color, uint32_t weight = 400) {
        Label* label = context.create_element<Label>(parent, words, recompui::LabelStyle::Normal);
        label->set_font_size(size);
        label->set_line_height(size * 1.3F);
        label->set_letter_spacing(0);
        label->set_font_weight(weight);
        label->set_color(color);
        label->set_flex_shrink(0); // in a column that overflows, a label would be squeezed to fewer lines than it has
        return label;
    }

    // A word on a rounded ground: a mark of a mod's state, or a switch's On or Off.
    Label* chip(ContextId context, Element* parent, const std::string& word, Color color) {
        Label* label = text(context, parent, word, chip_size, color, 700);
        label->set_padding_left(10);
        label->set_padding_right(10);
        label->set_padding_top(2);
        label->set_padding_bottom(2);
        label->set_border_width(1.5F);
        label->set_border_color(color);
        label->set_border_radius(999);
        label->set_white_space(recompui::WhiteSpace::Nowrap);
        return label;
    }

    // One of the game's HUD pictures (16 by 16 texels of RGBA 5551) as recompui is to draw it, given by its name there.
    // The menu draws it many times its size with a linear filter, so it is first made four times as fine with xBRZ, as
    // Hi-res Font makes the HUD's letters (src/game/hires_font.cpp). The name is the picture's own, so that a version or
    // an area with other art gets its own, and each is made once.
    std::string hud_image(const std::vector<uint16_t>& texels) {
        constexpr int side = 16;
        constexpr int scale = 4;
        constexpr int pad = 1; // the edge texels repeated around it, so that xBRZ sees no edge of its own there
        constexpr int padded = side + 2 * pad;
        if (texels.size() != static_cast<size_t>(side) * side) {
            return {};
        }
        uint64_t hash = 1469598103934665603ULL; // FNV-1a, of the texels and of whether they are drained
        for (const uint16_t texel : texels) {
            hash = (hash ^ texel) * 1099511628211ULL;
        }
        hash = (hash ^ (look->drained ? 1U : 0U)) * 1099511628211ULL;
        std::array<char, 40> name{};
        std::snprintf(name.data(), name.size(), "?/lua-hud/%016llx", static_cast<unsigned long long>(hash));
        static std::unordered_set<std::string> made;
        if (!made.insert(name.data()).second) {
            return name.data();
        }
        const auto channel = [](uint32_t five) { return (five * 255 + 15) / 31; };
        std::vector<uint32_t> argb(static_cast<size_t>(padded) * padded);
        for (int y = 0; y < padded; y++) {
            for (int x = 0; x < padded; x++) {
                const uint16_t texel = texels[static_cast<size_t>(std::clamp(y - pad, 0, side - 1)) * side + std::clamp(x - pad, 0, side - 1)];
                argb[static_cast<size_t>(y) * padded + x] = ((texel & 1) != 0 ? 0xFF000000U : 0) | channel((texel >> 11) & 31) << 16 |
                                                            channel((texel >> 6) & 31) << 8 | channel((texel >> 1) & 31);
            }
        }
        std::vector<uint32_t> big(argb.size() * scale * scale);
        xbrz::scale(scale, argb.data(), big.data(), padded, padded, xbrz::ColorFormat::argbUnbuffered);
        constexpr int out = side * scale;
        std::vector<char> rgba(static_cast<size_t>(out) * out * 4);
        for (int y = 0; y < out; y++) {
            for (int x = 0; x < out; x++) {
                uint32_t c = big[static_cast<size_t>(y + pad * scale) * padded * scale + x + pad * scale];
                if (look->drained) { // its lightness alone (Rec. 601's weights)
                    const uint32_t grey = (299 * ((c >> 16) & 0xFF) + 587 * ((c >> 8) & 0xFF) + 114 * (c & 0xFF)) / 1000;
                    c = (c & 0xFF000000U) | grey << 16 | grey << 8 | grey;
                }
                char* o = &rgba[(static_cast<size_t>(y) * out + x) * 4];
                o[0] = static_cast<char>(c >> 16);
                o[1] = static_cast<char>(c >> 8);
                o[2] = static_cast<char>(c);
                o[3] = static_cast<char>(c >> 24);
            }
        }
        recompui::queue_image_from_bytes_rgba32(name.data(), rgba, out, out);
        return name.data();
    }

    // A switch: a star, lit or grey, and On or Off in words. The star is the game's own where it has one loaded, else
    // the program's drawing of one.
    struct Pill {
        Element* box = nullptr;
        Element* star = nullptr;
        bool star_is_game_art = false;
        Label* word = nullptr;
    };

    Pill pill(ContextId context, Element* parent, const std::string& star_image) {
        Pill made;
        made.box = context.create_element<Element>(parent);
        made.box->set_display(recompui::Display::Flex);
        made.box->set_align_items(recompui::AlignItems::Center);
        made.box->set_gap(6);
        made.box->set_padding_left(10);
        made.box->set_padding_right(12);
        made.box->set_padding_top(3);
        made.box->set_padding_bottom(3);
        made.box->set_border_radius(999);
        made.box->set_border_width(1.5F);
        made.box->set_flex_shrink(0);
        made.star_is_game_art = !star_image.empty();
        if (made.star_is_game_art) {
            made.star = context.create_element<recompui::Image>(made.box, star_image);
            made.star->set_width(22);
            made.star->set_height(22);
            made.star->set_margin_left(-3); // the picture's room around the star
        } else {
            made.star = context.create_element<recompui::Svg>(made.box, "icons/Star.svg");
            made.star->set_width(18);
            made.star->set_height(18);
        }
        made.word = text(context, made.box, "", chip_size, look->text, 700);
        return made;
    }

    void set_pill(const Pill& made, bool on, const std::string& on_word = "On", const std::string& off_word = "Off") {
        made.box->set_background_color(on ? look->switch_on : transparent);
        made.box->set_border_color(on ? look->switch_on : look->switch_off);
        if (made.star_is_game_art) {
            made.star->set_image_color(on ? Color{ 255, 255, 255, 255 } : Color{ 255, 255, 255, 80 }); // the game's colours, or faded
        } else {
            made.star->set_image_color(on ? look->star_on : look->switch_off);
        }
        made.word->set_color(on ? look->switch_on_text : gray);
        made.word->set_text(on ? on_word : off_word);
    }

    // A row the focus can rest on: a mod, an option of a mod's menu, a command, a line of the log, or a tab. It is
    // told of the player's moves, clicks, hovering and focus, and lit while focused, with the game's white triangle
    // beside it.
    class Row : public Element {
    public:
        std::function<void()> clicked;
        std::function<void(NavDirection)> moved;
        std::function<void()> focused;
        recompui::Svg* triangle = nullptr;

        Row(ResourceId rid, Element* parent, bool with_triangle = true)
            : Element(rid, parent, recompui::Events(EventType::Click, EventType::Hover, EventType::Focus, EventType::Navigate)) {
            ContextId context = recompui::get_current_context();
            enable_focus();
            for (const NavDirection direction : { NavDirection::Up, NavDirection::Down, NavDirection::Left, NavDirection::Right }) {
                set_nav_none(direction);
            }
            set_display(recompui::Display::Flex);
            set_flex_direction(recompui::FlexDirection::Row);
            set_align_items(recompui::AlignItems::Center);
            set_position(recompui::Position::Relative);
            set_gap(12);
            set_padding_top(9);
            set_padding_bottom(9);
            set_padding_right(14);
            set_padding_left(with_triangle ? row_left : 14);
            set_border_radius(look->row_radius);
            set_cursor(recompui::Cursor::Pointer);
            set_flex_shrink(0);
            // A style let go of puts back only what the element sets itself, so the row sets the ground the hover and
            // focus styles change.
            set_background_color(transparent);
            hover_style.set_background_color(look->hover);
            focus_style.set_background_color(look->focus);
            add_style(&hover_style, recompui::hover_state);
            add_style(&focus_style, recompui::focus_state);
            if (with_triangle) {
                triangle = context.create_element<recompui::Svg>(this, "icons/Triangle.svg");
                triangle->set_position(recompui::Position::Absolute);
                triangle->set_left(14);
                triangle->set_top(50, recompui::Unit::Percent);
                triangle->set_margin_top(-11);
                triangle->set_width(11);
                triangle->set_height(22);
                triangle->set_display(recompui::Display::None);
            }
        }

    protected:
        void process_event(const Event& e) override {
            switch (e.type) {
            case EventType::Click:
                if (clicked) {
                    clicked();
                }
                break;
            case EventType::Hover: set_style_enabled(recompui::hover_state, std::get<recompui::EventHover>(e.variant).active); break;
            case EventType::Focus: {
                const bool active = std::get<recompui::EventFocus>(e.variant).active;
                set_style_enabled(recompui::focus_state, active);
                if (triangle != nullptr) {
                    triangle->set_display(active ? recompui::Display::Block : recompui::Display::None);
                }
                if (active) {
                    scroll_into_view();
                    if (focused) {
                        focused();
                    }
                }
                break;
            }
            case EventType::Navigate:
                if (moved) {
                    moved(std::get<recompui::EventNavigate>(e.variant).direction);
                }
                break;
            default: break;
            }
        }

        std::string_view get_type_name() override { return "LuaMenuRow"; }

    private:
        Style hover_style;
        Style focus_style;
    };

    // The panel: told of the menu's actions (accept, back, close, tabs) and of each of the renderer's frames, for its
    // motion and its prompts.
    class Panel : public Element {
    public:
        std::function<void(recompui::MenuAction)> action;
        std::function<void()> frame;

        Panel(ResourceId rid, Element* parent) : Element(rid, parent, recompui::Events(EventType::MenuAction, EventType::Update)) {}

    protected:
        void process_event(const Event& e) override {
            if (e.type == EventType::MenuAction && action) {
                action(std::get<recompui::EventMenuAction>(e.variant).action);
            } else if (e.type == EventType::Update) {
                if (frame) {
                    frame();
                }
                queue_update();
            }
        }

        std::string_view get_type_name() override { return "LuaMenuPanel"; }
    };

    // A line to type in. RmlUi's text box hears its keys before anything else does and keeps them from the elements
    // around it, so the panel would never hear Escape, Enter or the arrows while one has the focus. This one asks to
    // hear them itself, as an element is told of its own keys even after that, and says what the menu does with them.
    class TextBox : public Element {
    public:
        std::function<void(NavDirection)> moved;
        std::function<void(recompui::MenuAction)> action;

        TextBox(ResourceId rid, Element* parent)
            : Element(rid, parent, recompui::Events(EventType::Focus, EventType::Navigate, EventType::MenuAction), "input") {
            set_focusable(true);
            set_tab_index_auto();
            for (const NavDirection direction : { NavDirection::Up, NavDirection::Down, NavDirection::Left, NavDirection::Right }) {
                set_nav_none(direction);
            }
            set_padding(8);
            set_border_width(1.5F);
            set_border_radius(6);
            set_border_color(look->faint);
            set_font_size(body_size);
            set_color(look->text);
            set_min_width(60);
            focus_style.set_border_color(look->accent);
            add_style(&focus_style, recompui::focus_state);
        }

    protected:
        void process_event(const Event& e) override {
            switch (e.type) {
            case EventType::Focus: {
                const bool active = std::get<recompui::EventFocus>(e.variant).active;
                set_style_enabled(recompui::focus_state, active);
                if (active && !recompui::get_cont_active() && !get_input_text().empty()) {
                    // RmlUi keeps a text box's cursor where it was, at the start of a value given to it: End takes it to
                    // the end, where what is typed is to go. A controller types nothing.
                    press_end();
                }
                break;
            }
            case EventType::Navigate:
                if (moved) {
                    moved(std::get<recompui::EventNavigate>(e.variant).direction);
                }
                break;
            case EventType::MenuAction:
                if (action) {
                    action(std::get<recompui::EventMenuAction>(e.variant).action);
                }
                break;
            default: break;
            }
        }

        std::string_view get_type_name() override { return "LuaMenuTextBox"; }

    private:
        Style focus_style;

        static void press_end() {
            SDL_Event key{};
            key.type = SDL_KEYDOWN;
            key.key.state = SDL_PRESSED;
            key.key.keysym.scancode = SDL_SCANCODE_END;
            key.key.keysym.sym = SDLK_END;
            recompui::queue_event(key);
            key.type = SDL_KEYUP;
            key.key.state = SDL_RELEASED;
            recompui::queue_event(key);
        }
    };

    enum Page : uint8_t { Mods, Commands, Log, page_count };
    constexpr std::array<const char*, page_count> page_names{ "Mods", "Commands", "Log" };
    constexpr std::array<const char*, page_count> page_titles{ "MODS", "COMMANDS", "LOG" };

    // One element of a mod's own menu, as its details show it.
    struct Option {
        size_t element = 0;          // its place in the contents' elements
        Row* row = nullptr;          // null for a text, which takes no focus
        Pill pill;                   // a checkbox's
        Element* fill = nullptr;     // a slider's bar, filled to its value
        Label* value = nullptr;      // a slider's value
        TextBox* input = nullptr;
        bool engaged = false;        // a slider taken by A: left and right change it
        bool bar_pressed = false;    // a slider's bar was pressed this click, which is not a click on the row
    };

    // A mod's row in the list: its name, the marks of its state, and its switch.
    struct ModLine {
        Label* name = nullptr;
        Element* marks = nullptr;
        Pill pill;
    };

    struct Menu {
        ContextId context = ContextId::null();
        Contents contents;

        Element* shade = nullptr;
        Panel* panel = nullptr;
        Element* title = nullptr; // the page's title, a letter of the HUD font for each character
        std::array<Row*, page_count> tabs{};
        std::array<Label*, page_count> tab_names{};
        std::array<Element*, page_count> pages{};
        Page page = Mods;
        Element* footer = nullptr;

        Element* list = nullptr;
        Element* details = nullptr;
        std::vector<Row*> rows;
        std::vector<ModLine> lines;
        size_t chosen = 0; // the mod whose details are shown
        size_t details_of = SIZE_MAX;
        std::vector<Option> options;
        Label* switched = nullptr;
        Label* cost = nullptr;

        TextBox* command_line = nullptr;
        Element* command_list = nullptr;
        std::vector<Row*> command_rows;

        Element* log_list = nullptr;
        std::vector<Row*> log_rows;
        size_t log_shown = 0; // how many of the lines ever logged the log page has had

        Clock::time_point opened{};
        std::string prompts_shown;
        std::string star; // the game's star as recompui has it, or nothing
    } view;

    Element* focused() {
        return view.context.get_focused_element();
    }

    std::vector<size_t> options_of(const ModRow& mod) {
        std::vector<size_t> found;
        for (size_t at = 0; at < view.contents.elements.size(); at++) {
            if (view.contents.elements[at].mod == mod.name) {
                found.push_back(at);
            }
        }
        return found;
    }

    void focus_on(Element* element) {
        if (element != nullptr) {
            element->focus();
        }
    }

    // What takes the focus in the chosen mod's details, in order.
    std::vector<Element*> details_column() {
        std::vector<Element*> column;
        for (const Option& option : view.options) {
            if (option.row != nullptr) {
                column.push_back(option.row);
            } else if (option.input != nullptr) {
                column.push_back(option.input);
            }
        }
        return column;
    }

    Element* first_option() {
        const std::vector<Element*> column = details_column();
        return column.empty() ? nullptr : column.front();
    }

    void choose_page(Page page, bool focus_it);

    // Where the focus goes on a page when it is opened: the mod chosen, the command line, the newest line of the log.
    Element* page_focus(Page page) {
        switch (page) {
        case Mods: return view.rows.empty() ? static_cast<Element*>(view.tabs[Mods]) : view.rows[std::min(view.chosen, view.rows.size() - 1)];
        case Commands: return view.command_line;
        case Log: return view.log_rows.empty() ? static_cast<Element*>(view.tabs[Log]) : view.log_rows.back();
        default: return nullptr;
        }
    }

    // Moves the focus to the neighbour in a column, if there is one there; says whether it moved.
    template <typename T> bool step(const std::vector<T*>& column, size_t at, NavDirection direction) {
        if (direction == NavDirection::Down && at + 1 < column.size()) {
            focus_on(column[at + 1]);
        } else if (direction == NavDirection::Up && at > 0) {
            focus_on(column[at - 1]);
        } else {
            return false;
        }
        sound(Sound::Move);
        return true;
    }

    void to_tabs() {
        focus_on(view.tabs[view.page]);
        sound(Sound::Move);
    }

    void build_details();
    void menu_action(recompui::MenuAction action);

    // Up and down from one of the details' elements to the one above or below it, and up from the first to the tabs.
    void move_in_details(Element* from, NavDirection direction) {
        const std::vector<Element*> column = details_column();
        const auto at = std::find(column.begin(), column.end(), from);
        if (at == column.begin() && direction == NavDirection::Up) {
            to_tabs();
        } else if (at != column.end()) {
            step(column, static_cast<size_t>(at - column.begin()), direction);
        }
    }

    void update_row(size_t at) {
        const ModRow& mod = view.contents.mods[at];
        const ModLine& line = view.lines[at];
        ContextId context = view.context;
        line.name->set_text(shown(mod.name));
        line.name->set_color(mod.enabled ? look->text : look->dim);
        line.marks->clear_children();
        if (mod.status == "stopped") {
            chip(context, line.marks, "Stopped", red);
        } else if (!mod.status.empty()) {
            std::string word = mod.status;
            word[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(word[0])));
            chip(context, line.marks, word, gray);
        }
        if (!mod.missing.empty()) {
            chip(context, line.marks, "Partial", amber);
        }
        if (mod.measured && mod.cost.average_ms >= slow_ms) {
            chip(context, line.marks, "Slow", orange);
        }
        set_pill(line.pill, mod.enabled);
    }

    // The mod whose details are shown keeps a faint ground while the focus is in them. It is the row's own ground, which
    // its hover and focus styles are laid over.
    void mark_chosen() {
        for (size_t at = 0; at < view.rows.size(); at++) {
            view.rows[at]->set_background_color(at == view.chosen ? look->hover : transparent);
        }
    }

    void build_rows() {
        ContextId context = view.context;
        view.list->clear_children();
        view.rows.clear();
        view.lines.clear();
        if (view.contents.mods.empty()) {
            text(context, view.list, "No Lua mods are in the mods folder.", body_size, look->dim)->set_padding_left(row_left);
            return;
        }
        for (size_t at = 0; at < view.contents.mods.size(); at++) {
            Row* row = context.create_element<Row>(view.list);
            view.rows.push_back(row);
            ModLine line;
            line.name = text(context, row, "", row_size, look->text);
            line.name->set_flex(1, 1);
            line.name->set_white_space(recompui::WhiteSpace::Nowrap);
            line.name->set_overflow(recompui::Overflow::Hidden);
            line.marks = context.create_element<Element>(row);
            line.marks->set_display(recompui::Display::Flex);
            line.marks->set_gap(8);
            line.marks->set_flex_shrink(0);
            line.pill = pill(context, row, view.star);
            view.lines.push_back(line);
            row->focused = [at]() {
                if (view.chosen != at) {
                    view.chosen = at;
                    mark_chosen();
                    build_details();
                }
            };
            row->moved = [at](NavDirection direction) {
                if (direction == NavDirection::Up && at == 0) {
                    to_tabs();
                } else if (direction == NavDirection::Right) {
                    if (Element* first = first_option(); first != nullptr) {
                        focus_on(first);
                        sound(Sound::In);
                    } else {
                        sound(Sound::Refuse);
                    }
                } else {
                    step(view.rows, at, direction);
                }
            };
            row->clicked = [at]() {
                ModRow& mod = view.contents.mods[at];
                mod.enabled = !mod.enabled;
                update_row(at);
                sound(Sound::Choose);
                act({ Action::What::Switch, mod.id, {}, {}, {} });
            };
            update_row(at);
        }
        view.chosen = std::min(view.chosen, view.rows.size() - 1);
        mark_chosen();
    }

    void show_slider(const Option& option) {
        const auto& element = view.contents.elements[option.element];
        const double span = element.high - element.low;
        const double share = span > 0 ? (element.value - element.low) / span : 0;
        option.fill->set_width(static_cast<float>(std::clamp(share, 0.0, 1.0) * 100), recompui::Unit::Percent);
        option.value->set_text(number(element.value));
    }

    void engage(Option& option, bool engaged) {
        option.engaged = engaged;
        option.fill->get_parent()->set_border_color(engaged ? look->accent : transparent);
    }

    void changed(size_t element) {
        act({ Action::What::Change, {}, view.contents.elements[element], {}, {} });
    }

    void add_option(size_t element_at) {
        ContextId context = view.context;
        auto& element = view.contents.elements[element_at];
        const size_t index = view.options.size();
        Option option;
        option.element = element_at;
        if (element.kind == Kind::Text) {
            Label* line = text(context, view.details, shown(element.name), body_size, look->dim);
            line->set_white_space(recompui::WhiteSpace::Preline);
            view.options.push_back(option);
            return;
        }
        if (element.kind == Kind::Inputbox) {
            Element* line = context.create_element<Element>(view.details);
            line->set_flex_shrink(0);
            line->set_display(recompui::Display::Flex);
            line->set_align_items(recompui::AlignItems::Center);
            line->set_gap(12);
            line->set_padding_left(row_left);
            line->set_padding_right(14);
            text(context, line, shown(element.name), row_size, look->text)->set_flex(1, 1);
            option.input = context.create_element<TextBox>(line);
            option.input->set_input_text(element.text);
            option.input->set_width(320);
            option.input->action = menu_action;
            TextBox* input = option.input;
            option.input->moved = [input](NavDirection direction) { move_in_details(input, direction); };
            view.options.push_back(option);
            return;
        }
        option.row = context.create_element<Row>(view.details);
        Label* name = text(context, option.row, shown(element.name), row_size, look->text);
        name->set_flex(1, 1);
        switch (element.kind) {
        case Kind::Button: chip(context, option.row, "Press", look->text); break;
        case Kind::Checkbox:
            option.pill = pill(context, option.row, view.star);
            set_pill(option.pill, element.checked);
            break;
        case Kind::Slider: {
            auto* bar = context.create_element<recompui::Clickable>(option.row, false);
            bar->set_width(200);
            bar->set_height(10);
            bar->set_border_radius(5);
            bar->set_border_width(2);
            bar->set_border_color(transparent);
            bar->set_background_color(Color{ 255, 255, 255, 64 });
            bar->set_flex_shrink(0);
            option.fill = context.create_element<Element>(bar);
            option.fill->set_height(100, recompui::Unit::Percent);
            option.fill->set_border_radius(5);
            option.fill->set_background_color(look->text);
            option.value = text(context, option.row, "", row_size, look->text);
            option.value->set_min_width(56);
            option.value->set_text_align(recompui::TextAlign::Right);
            bar->add_pressed_callback([index, bar](float x, float) {
                Option& pressed = view.options[index];
                auto& slid = view.contents.elements[pressed.element];
                const float width = bar->get_client_width();
                const double share = width > 0 ? std::clamp((x - bar->get_absolute_left()) / width, 0.0F, 1.0F) : 0;
                const double value = std::round(slid.low + share * (slid.high - slid.low));
                pressed.bar_pressed = true;
                if (value != slid.value) {
                    slid.value = value;
                    show_slider(pressed);
                    changed(pressed.element);
                }
            });
            break;
        }
        default: break;
        }
        view.options.push_back(option);
        if (element.kind == Kind::Slider) {
            show_slider(view.options.back());
        }
        Row* row = option.row;
        row->moved = [index](NavDirection direction) {
            Option& here = view.options[index];
            auto& slid = view.contents.elements[here.element];
            if (here.engaged && (direction == NavDirection::Left || direction == NavDirection::Right)) {
                const double value = std::clamp(slid.value + (direction == NavDirection::Right ? 1.0 : -1.0), slid.low, slid.high);
                if (value != slid.value) {
                    slid.value = value;
                    show_slider(here);
                    sound(Sound::Move);
                    changed(here.element);
                }
                return;
            }
            if (here.engaged) {
                return; // up and down wait until it is let go
            }
            if (direction == NavDirection::Left) {
                focus_on(view.rows.empty() ? nullptr : view.rows[view.chosen]);
                sound(Sound::Out);
                return;
            }
            move_in_details(here.row, direction);
        };
        row->clicked = [index]() {
            Option& here = view.options[index];
            auto& element = view.contents.elements[here.element];
            switch (element.kind) {
            case Kind::Button:
                sound(Sound::Choose);
                changed(here.element);
                break;
            case Kind::Checkbox:
                element.checked = !element.checked;
                set_pill(here.pill, element.checked);
                sound(Sound::Choose);
                changed(here.element);
                break;
            case Kind::Slider:
                if (here.bar_pressed) {
                    here.bar_pressed = false; // a press on the bar set its value
                } else {
                    engage(here, !here.engaged);
                    sound(Sound::Choose);
                }
                break;
            default: break;
            }
        };
    }

    // The chosen mod's details: what it is, what became of it, its own menu, and what it costs.
    void build_details() {
        ContextId context = view.context;
        view.details->clear_children();
        view.options.clear();
        view.switched = nullptr;
        view.cost = nullptr;
        view.details_of = view.chosen;
        if (view.chosen >= view.contents.mods.size()) {
            return;
        }
        const ModRow& mod = view.contents.mods[view.chosen];
        text(context, view.details, shown(mod.name), 32, look->text, 700)->set_white_space(recompui::WhiteSpace::Normal);
        if (!mod.category.empty()) {
            text(context, view.details, shown(mod.category), small_size, look->faint);
        }
        if (!mod.description.empty()) {
            text(context, view.details, shown(mod.description), body_size, look->dim)->set_white_space(recompui::WhiteSpace::Preline);
        }
        if (!mod.note.empty()) {
            text(context, view.details, mod.note, body_size, mod.status == "stopped" ? red : amber)->set_white_space(recompui::WhiteSpace::Normal);
        }
        if (const std::string partial = partial_sentence(mod); !partial.empty()) {
            text(context, view.details, partial, body_size, amber)->set_white_space(recompui::WhiteSpace::Normal);
        }
        view.switched = text(context, view.details, view.contents.switched, body_size, look->text);
        view.switched->set_white_space(recompui::WhiteSpace::Normal);
        view.switched->set_display(view.contents.switched.empty() ? recompui::Display::None : recompui::Display::Block);
        const std::vector<size_t> found = options_of(mod);
        if (!found.empty()) {
            Element* rule = context.create_element<Element>(view.details);
            rule->set_height(1);
            rule->set_background_color(look->hairline);
            rule->set_margin_top(6);
            rule->set_margin_bottom(6);
            rule->set_flex_shrink(0);
            for (const size_t at : found) {
                add_option(at);
            }
        }
        view.cost = text(context, view.details, cost_sentence(mod), small_size, look->faint);
        view.cost->set_margin_top(8);
    }

    // The chosen mod's details changed by the game's thread: its values and words where the details are the same
    // mod's with the same options, else made again.
    void update_details() {
        if (view.chosen >= view.contents.mods.size()) {
            return;
        }
        const ModRow& mod = view.contents.mods[view.chosen];
        const std::vector<size_t> found = options_of(mod);
        bool same = view.details_of == view.chosen && found.size() == view.options.size();
        for (size_t at = 0; same && at < found.size(); at++) {
            same = view.options[at].element == found[at];
        }
        if (!same) {
            const bool was_inside = std::any_of(view.options.begin(), view.options.end(),
                                                [](const Option& option) { return (option.row != nullptr && option.row == focused()) || (option.input != nullptr && option.input == focused()); });
            build_details();
            if (was_inside) {
                focus_on(first_option());
            }
            return;
        }
        for (Option& option : view.options) {
            const auto& element = view.contents.elements[option.element];
            if (element.kind == Kind::Checkbox) {
                set_pill(option.pill, element.checked);
            } else if (element.kind == Kind::Slider) {
                show_slider(option);
            } else if (element.kind == Kind::Inputbox && option.input != view.context.get_focused_element()) {
                option.input->set_input_text(element.text);
            }
        }
        view.switched->set_text(view.contents.switched);
        view.switched->set_display(view.contents.switched.empty() ? recompui::Display::None : recompui::Display::Block);
        view.cost->set_text(cost_sentence(mod));
    }

    void build_commands() {
        ContextId context = view.context;
        view.command_list->clear_children();
        view.command_rows.clear();
        for (size_t at = 0; at < view.contents.commands.size(); at++) {
            const auto& command = view.contents.commands[at];
            Row* row = context.create_element<Row>(view.command_list);
            view.command_rows.push_back(row);
            text(context, row, "/" + command.name, row_size, look->text, 700)->set_flex_shrink(0);
            Label* about = text(context, row, shown(command.description), body_size, look->dim);
            about->set_flex(1, 1);
            row->moved = [at](NavDirection direction) {
                if (direction == NavDirection::Up && at == 0) {
                    focus_on(view.command_line);
                    sound(Sound::Move);
                } else {
                    step(view.command_rows, at, direction);
                }
            };
            row->clicked = [at]() {
                const std::string& name = view.contents.commands[at].name;
                sound(Sound::Choose);
                if (recompui::get_cont_active()) {
                    // A controller types nothing: the command is run as it is.
                    act({ Action::What::Command, {}, {}, name, {} });
                } else {
                    view.command_line->set_input_text(name + " ");
                    focus_on(view.command_line);
                }
            };
        }
        if (view.command_rows.empty()) {
            text(context, view.command_list, "No mod gave a command.", body_size, look->dim)->set_padding_left(row_left);
        }
    }

    // The log's newest lines, added to what it shows; the oldest go once there are more than the overlay keeps.
    void add_log_lines() {
        ContextId context = view.context;
        const size_t count = view.contents.log_count;
        const size_t first = count - view.contents.log.size();
        const bool at_newest = view.log_rows.empty() || focused() == view.log_rows.back();
        for (size_t number = std::max(view.log_shown, first); number < count; number++) {
            const auto& line = view.contents.log[number - first];
            Row* row = context.create_element<Row>(view.log_list);
            row->set_padding_top(3); // a log is read as lines, close together
            row->set_padding_bottom(3);
            Label* words = text(context, row, a2ae_lua::draw::unmarked(line.text), small_size, line.is_fault ? red : look->text);
            words->set_white_space(recompui::WhiteSpace::Prewrap);
            words->set_flex(1, 1);
            view.log_rows.push_back(row);
        }
        view.log_shown = count;
        while (view.log_rows.size() > view.contents.log.size()) {
            view.log_list->remove_child(view.log_rows.front());
            view.log_rows.erase(view.log_rows.begin());
        }
        for (size_t at = 0; at < view.log_rows.size(); at++) {
            Row* row = view.log_rows[at];
            row->moved = [at](NavDirection direction) {
                if (direction == NavDirection::Up && at == 0) {
                    to_tabs();
                } else {
                    step(view.log_rows, at, direction);
                }
            };
        }
        if (at_newest && view.page == Log && !view.log_rows.empty() && focused() != nullptr) {
            focus_on(view.log_rows.back());
        }
    }

    // A page's title in the game's HUD font, as its own menus' titles are; a letter the game has no picture of (the US
    // game has no J, Q, V, X or Z) is drawn in the menu's bold font.
    void show_title(Page page) {
        ContextId context = view.context;
        view.title->clear_children();
        for (const char* c = page_titles[page]; *c != 0; c++) {
            const auto letter = view.contents.art.letters.find(*c);
            if (!look->hud_title || letter == view.contents.art.letters.end()) {
                text(context, view.title, std::string(1, *c), title_size, look->title, 700);
                continue;
            }
            Element* glyph = context.create_element<recompui::Image>(view.title, hud_image(letter->second));
            glyph->set_width(title_glyph);
            glyph->set_height(title_glyph);
            glyph->set_margin_right(-title_glyph / 4); // the game sets its HUD letters 12 of their 16 texels apart
            glyph->set_flex_shrink(0);
        }
    }

    void choose_page(Page page, bool focus_it) {
        view.page = page;
        show_title(page);
        for (size_t at = 0; at < page_count; at++) {
            view.pages[at]->set_display(at == page ? recompui::Display::Flex : recompui::Display::None);
            view.tabs[at]->set_border_color(at == page ? look->text : transparent);
            view.tab_names[at]->set_color(at == page ? look->text : look->faint);
        }
        if (focus_it) {
            focus_on(page_focus(page));
        } else if (page == Log && !view.log_rows.empty()) {
            view.log_rows.back()->scroll_into_view(); // the newest line, as the focus would show it
        }
    }

    // How the player last played: a controller or the keyboard, and the profile its buttons are bound in.
    std::pair<recompinput::InputDevice, int> last_device() {
        if (recompinput::players::is_single_player_mode()) {
            if (recompui::get_cont_active()) {
                return { recompinput::InputDevice::Controller, recompinput::profiles::get_sp_controller_profile_index() };
            }
            return { recompinput::InputDevice::Keyboard, recompinput::profiles::get_sp_keyboard_profile_index() };
        }
        const recompinput::InputDevice device = recompinput::players::get_player_input_device(0);
        if (device == recompinput::InputDevice::COUNT) {
            return { device, -1 };
        }
        return { device, recompinput::profiles::get_input_profile_for_player(0, device) };
    }

    // The glyphs of what is bound to a menu action in that profile, as PromptFont draws them, without the keys
    // recompui makes up for the controller's buttons.
    std::string glyphs(recompui::MenuAction action, int profile) {
        const recompinput::GameInput input = recompui::menu_action_mapping::game_input_from_menu_action(action);
        if (input == recompinput::GameInput::COUNT || profile < 0) {
            return {};
        }
        std::string all;
        for (size_t at = 0; at < recompinput::num_bindings_per_input; at++) {
            const recompinput::InputField& bound = recompinput::profiles::get_input_binding(profile, input, at);
            if (bound.is_empty() || (bound.input_type == recompinput::InputType::Keyboard &&
                                     recompui::menu_action_mapping::is_sdl_input_fake_mapped(bound.input_id))) {
                continue;
            }
            all += bound.to_string();
        }
        return all;
    }

    // What A does where the focus is, and what B does.
    std::pair<std::string, std::string> words_for_focus() {
        for (size_t at = 0; at < view.rows.size(); at++) {
            if (focused() == view.rows[at]) {
                return { view.contents.mods[at].enabled ? "Switch off" : "Switch on", "Close" };
            }
        }
        for (const Option& option : view.options) {
            if (option.row != nullptr && option.row == focused()) {
                const Kind kind = view.contents.elements[option.element].kind;
                return { kind == Kind::Button ? "Press" : kind == Kind::Checkbox ? "Switch" : option.engaged ? "Let go" : "Adjust", "Back" };
            }
        }
        for (Row* row : view.command_rows) {
            if (focused() == row) {
                return { recompui::get_cont_active() ? "Run" : "Choose", "Close" };
            }
        }
        return { {}, "Close" };
    }

    // The footer's prompts, made again when the device or what they say changes.
    void show_prompts() {
        const auto [device, profile] = last_device();
        const auto [accept, back] = words_for_focus();
        struct Prompt {
            std::string glyphs;
            std::string word;
        };
        std::vector<Prompt> prompts;
        if (!accept.empty()) {
            prompts.push_back({ glyphs(recompui::MenuAction::Accept, profile), accept });
        }
        prompts.push_back({ glyphs(recompui::MenuAction::Back, profile), back });
        prompts.push_back({ glyphs(recompui::MenuAction::TabLeft, profile) + glyphs(recompui::MenuAction::TabRight, profile), "Tabs" });
        prompts.push_back({ glyphs(recompui::MenuAction::Toggle, profile), "Close" });
        std::string key = std::to_string(static_cast<int>(device)) + ":" + std::to_string(profile);
        for (const Prompt& prompt : prompts) {
            key += "|" + prompt.glyphs + prompt.word;
        }
        if (key == view.prompts_shown) {
            return;
        }
        view.prompts_shown = key;
        ContextId context = view.context;
        view.footer->clear_children();
        bool said_close = false;
        for (const Prompt& prompt : prompts) {
            if (prompt.glyphs.empty() || (prompt.word == "Close" && said_close)) {
                continue;
            }
            said_close = said_close || prompt.word == "Close";
            Element* one = context.create_element<Element>(view.footer);
            one->set_display(recompui::Display::Flex);
            one->set_align_items(recompui::AlignItems::Center);
            one->set_gap(8);
            Label* glyph = text(context, one, prompt.glyphs, 30, look->text);
            glyph->set_font_family("promptfont");
            text(context, one, prompt.word, small_size, look->dim);
        }
    }

    // Each of the renderer's frames while the menu is shown: the panel's zoom as it opens, the triangle's step, and
    // the prompts.
    void frame() {
        const auto since = Clock::now() - view.opened;
        const float t = std::min(1.0F, std::chrono::duration<float>(since) / std::chrono::duration<float>(open_time));
        const float eased = 1 - (1 - t) * (1 - t);
        const float scale = open_scale - (open_scale - 1) * eased;
        view.panel->set_scale_2D(scale, scale);
        view.panel->set_opacity(eased);
        view.shade->set_opacity(eased);
        if (auto* row = dynamic_cast<Row*>(focused()); row != nullptr && row->triangle != nullptr) {
            const bool stepped = (since / step_time) % 2 == 1;
            row->triangle->set_translate_2D(stepped ? step_distance : 0, 0);
        }
        show_prompts();
    }

    bool typing() {
        const Element* focused = view.context.get_focused_element();
        if (focused == nullptr) {
            return false;
        }
        if (focused == view.command_line) {
            return true;
        }
        return std::any_of(view.options.begin(), view.options.end(), [focused](const Option& option) { return option.input == focused; });
    }

    void menu_action(recompui::MenuAction action) {
        Element* focused = view.context.get_focused_element();
        switch (action) {
        case recompui::MenuAction::Accept:
            // Enter in a text box: what it holds is sent. A row's Enter or A is its click.
            if (focused != nullptr && focused == view.command_line) {
                std::string line = view.command_line->get_input_text();
                line.erase(0, line.find_first_not_of(" /"));
                if (!line.empty()) {
                    sound(Sound::Choose);
                    act({ Action::What::Command, {}, {}, line, {} });
                    view.command_line->set_input_text("");
                }
            }
            for (const Option& option : view.options) {
                if (option.input != nullptr && option.input == focused) {
                    auto& element = view.contents.elements[option.element];
                    element.text = option.input->get_input_text().substr(0, element.most);
                    sound(Sound::Choose);
                    changed(option.element);
                }
            }
            break;
        case recompui::MenuAction::Back: {
            for (Option& option : view.options) {
                if (option.engaged) {
                    engage(option, false);
                    sound(Sound::Out);
                    return;
                }
            }
            const bool in_details = std::any_of(view.options.begin(), view.options.end(), [focused](const Option& option) {
                return focused != nullptr && (option.row == focused || option.input == focused);
            });
            if (in_details && !view.rows.empty()) {
                focus_on(view.rows[view.chosen]);
                sound(Sound::Out);
                return;
            }
            act({ Action::What::Close, {}, {}, {}, {} });
            break;
        }
        case recompui::MenuAction::Apply:
            if (!typing()) { // a keyboard's F is the menu's Apply, and a letter in a text box
                act({ Action::What::Close, {}, {}, {}, {} });
            }
            break;
        case recompui::MenuAction::Toggle: act({ Action::What::Close, {}, {}, {}, {} }); break;
        case recompui::MenuAction::TabLeft:
        case recompui::MenuAction::TabRight: {
            const int direction = action == recompui::MenuAction::TabRight ? 1 : page_count - 1;
            choose_page(static_cast<Page>((view.page + direction) % page_count), true);
            sound(Sound::Move);
            break;
        }
        default: break;
        }
    }

    Element* column(ContextId context, Element* parent) {
        auto* scroll = context.create_element<recompui::ScrollContainer>(parent, recompui::ScrollDirection::Vertical);
        scroll->set_display(recompui::Display::Flex);
        scroll->set_flex_direction(recompui::FlexDirection::Column);
        scroll->set_gap(4);
        return scroll;
    }

    // Makes the menu's elements in the look chosen, in a context made the first time and kept after: what was there
    // before is taken away, and the view starts afresh.
    void build() {
        ContextId context = view.context;
        if (context == ContextId::null()) {
            context = recompui::create_context();
        }
        view = Menu{};
        view.context = context;
        context.open();
        Element* root = context.get_root_element();
        root->clear_children();
        // The menu moves the focus itself (the file's comment says why).
        root->set_as_navigation_container(recompui::NavigationType::None);

        view.shade = context.create_element<Element>(root);
        view.shade->set_position(recompui::Position::Absolute);
        view.shade->set_inset(0);
        view.shade->set_background_color(look->shade);

        Element* page = context.create_element<Element>(root);
        page->set_position(recompui::Position::Absolute);
        page->set_inset(0);
        page->set_padding(page_margin);
        page->set_display(recompui::Display::Flex);
        page->set_align_items(recompui::AlignItems::Center);
        page->set_justify_content(recompui::JustifyContent::Center);

        view.panel = context.create_element<Panel>(page);
        Panel* panel = view.panel;
        panel->set_display(recompui::Display::Flex);
        panel->set_flex_direction(recompui::FlexDirection::Column);
        panel->set_width(100, recompui::Unit::Percent);
        panel->set_max_width(panel_most_width);
        panel->set_height(100, recompui::Unit::Percent);
        panel->set_padding(panel_padding);
        panel->set_gap(18);
        panel->set_background_color(look->panel);
        panel->set_border_width(1.1F);
        panel->set_border_color(look->hairline);
        panel->set_border_radius(look->radius);
        panel->set_color(look->text);
        panel->action = menu_action;
        panel->frame = frame;
        panel->queue_update();

        Element* header = context.create_element<Element>(panel);
        header->set_display(recompui::Display::Flex);
        header->set_align_items(recompui::AlignItems::Center);
        header->set_gap(12);
        header->set_flex_shrink(0);
        view.title = context.create_element<Element>(header);
        view.title->set_display(recompui::Display::Flex);
        view.title->set_align_items(recompui::AlignItems::Center);
        view.title->set_margin_right(28);
        view.title->set_flex_shrink(0);
        for (size_t at = 0; at < page_count; at++) {
            Row* tab = context.create_element<Row>(header, false);
            view.tabs[at] = tab;
            tab->set_border_radius(0);
            tab->set_border_bottom_width(3);
            tab->set_border_color(transparent);
            view.tab_names[at] = text(context, tab, page_names[at], tab_size, look->text, 700);
            const auto here = static_cast<Page>(at);
            tab->focused = [here]() {
                if (view.page != here) {
                    choose_page(here, false);
                }
            };
            tab->clicked = [here]() {
                if (view.page != here) {
                    choose_page(here, false);
                    sound(Sound::Choose);
                }
            };
            tab->moved = [here](NavDirection direction) {
                if (direction == NavDirection::Left && here > 0) {
                    focus_on(view.tabs[here - 1]);
                    sound(Sound::Move);
                } else if (direction == NavDirection::Right && here + 1 < page_count) {
                    focus_on(view.tabs[here + 1]);
                    sound(Sound::Move);
                } else if (direction == NavDirection::Down) {
                    focus_on(page_focus(here));
                    sound(Sound::Move);
                }
            };
        }

        Element* body = context.create_element<Element>(panel);
        body->set_display(recompui::Display::Flex);
        body->set_flex(1, 1);
        body->set_min_height(0);
        for (size_t at = 0; at < page_count; at++) {
            view.pages[at] = context.create_element<Element>(body);
            view.pages[at]->set_display(recompui::Display::Flex);
            view.pages[at]->set_flex(1, 1);
            view.pages[at]->set_min_height(0);
            view.pages[at]->set_width(100, recompui::Unit::Percent);
        }

        // The mods: the list, and the chosen one's details beside it.
        view.pages[Mods]->set_flex_direction(recompui::FlexDirection::Row);
        view.pages[Mods]->set_gap(28);
        view.list = column(context, view.pages[Mods]);
        view.list->set_flex(1.1F, 1, 0);
        view.details = column(context, view.pages[Mods]);
        view.details->set_flex(1, 1, 0);
        view.details->set_gap(10);
        view.details->set_padding_left(28);
        view.details->set_border_left_width(1.1F);
        view.details->set_border_color(look->hairline);

        // The commands: a line to type one in, and those the mods gave.
        view.pages[Commands]->set_flex_direction(recompui::FlexDirection::Column);
        view.pages[Commands]->set_gap(14);
        Element* line = context.create_element<Element>(view.pages[Commands]);
        line->set_display(recompui::Display::Flex);
        line->set_align_items(recompui::AlignItems::Center);
        line->set_gap(12);
        line->set_padding_left(row_left);
        line->set_flex_shrink(0);
        text(context, line, "/", row_size, look->text, 700);
        view.command_line = context.create_element<TextBox>(line);
        view.command_line->set_flex(1, 1);
        view.command_line->action = menu_action;
        view.command_line->moved = [](NavDirection direction) {
            if (direction == NavDirection::Up) {
                to_tabs();
            } else if (direction == NavDirection::Down && !view.command_rows.empty()) {
                focus_on(view.command_rows.front());
                sound(Sound::Move);
            }
        };
        view.command_list = column(context, view.pages[Commands]);
        view.command_list->set_flex(1, 1);

        // The log.
        view.log_list = column(context, view.pages[Log]);
        view.log_list->set_flex(1, 1);
        view.log_list->set_gap(0);

        view.footer = context.create_element<Element>(panel);
        view.footer->set_display(recompui::Display::Flex);
        view.footer->set_justify_content(recompui::JustifyContent::FlexEnd);
        view.footer->set_align_items(recompui::AlignItems::Center);
        view.footer->set_gap(32);
        view.footer->set_height(40);
        view.footer->set_flex_shrink(0);

        choose_page(Mods, false);
        context.close();
    }

    // The contents shown from now on: each part made again only where its shape changed, so that the focus stays.
    void apply(const Contents& contents) {
        const bool same_mods = contents.mods.size() == view.contents.mods.size() &&
                               std::equal(contents.mods.begin(), contents.mods.end(), view.contents.mods.begin(),
                                          [](const ModRow& a, const ModRow& b) { return a.id == b.id; });
        const bool same_commands = contents.commands.size() == view.contents.commands.size();
        const bool first = view.rows.empty() && view.contents.mods.empty();
        const bool same_art = contents.art.letters == view.contents.art.letters && contents.art.star == view.contents.art.star;
        view.contents = contents;
        if (!same_art) {
            view.star = hud_image(contents.art.star);
            show_title(view.page);
        }
        if (!same_mods || !same_art || first) {
            const bool focus_was_in_list = std::find(view.rows.begin(), view.rows.end(), focused()) != view.rows.end();
            build_rows();
            build_details();
            if (focus_was_in_list) {
                focus_on(page_focus(Mods));
            }
        } else {
            for (size_t at = 0; at < view.rows.size(); at++) {
                update_row(at);
            }
            update_details();
        }
        if (!same_commands || first) {
            build_commands();
        }
        add_log_lines();
    }
} // namespace

bool a2ae_lua::menu::show(const Contents& contents) {
    if (recompui::is_context_capturing_input()) {
        return false; // the settings menu, or another of the program's menus, is open
    }
    const uint32_t wanted = std::min<uint32_t>(look_wanted.load(), skin_count - 1);
    if (view.context == ContextId::null() || look != &skins[wanted]) {
        look = &skins[wanted];
        build();
    }
    view.context.open();
    apply(contents);
    view.opened = Clock::now();
    view.prompts_shown.clear();
    Element* first = page_focus(view.page);
    view.context.set_autofocus_element(first);
    view.context.close();
    if (!recompui::is_context_shown(view.context)) {
        recompui::show_context(view.context, "");
    }
    return true;
}

void a2ae_lua::menu::hide() {
    if (view.context == ContextId::null()) {
        return;
    }
    view.context.open();
    for (Option& option : view.options) {
        if (option.engaged) {
            engage(option, false);
        }
    }
    view.context.close();
    if (recompui::is_context_shown(view.context)) {
        recompui::hide_context(view.context);
    }
}

void a2ae_lua::menu::update(const Contents& contents) {
    if (view.context == ContextId::null()) {
        return;
    }
    view.context.open();
    apply(contents);
    view.context.close();
}

std::vector<Action> a2ae_lua::menu::take_actions() {
    const std::scoped_lock guard{ actions_lock };
    return std::exchange(actions, {});
}

void a2ae_lua::menu::set_look(Look look) {
    look_wanted.store(static_cast<uint32_t>(look));
}
