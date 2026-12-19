// The menu over the game (lua_menu.h).
//
// Every element is made and changed with the menu's context open: on the renderer's thread by recompui while it hands
// the menu the player's input, on the game's thread by show and update. `view` (lua_menu/stack.inc) is only touched
// then, so that lock is its lock too. The actions the player takes have a lock of their own, never held while the
// context is opened, so neither thread waits on the other's.
//
// Moving the cursor is the menu's own, not recompui's, whose navigation is turned off (the document's navigation type
// is None, and each item's RmlUi navigation is none): the mouse and the controller move one cursor, and left and right
// change a slider or a selection.

#include "lua_menu.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <unordered_set>
#include <utility>

#ifdef _WIN32
#include "SDL.h"
#else
#include "SDL2/SDL.h"
#endif

#include "librecomp/game.hpp"
#include "librecomp/mods.hpp"
#include "recompinput/input_binding.h"
#include "recompinput/profiles.h"
#include "recompinput/recompinput.h"
#include "recompui/config.h"
#include "recompui/recompui.h"
#include "recompui/renderer.h"
#include "ultramodern/ultramodern.hpp"

#include "core/ui_context.h"
#include "elements/ui_document.h"
#include "elements/ui_element.h"
#include "elements/ui_image.h"
#include "elements/ui_label.h"
#include "elements/ui_scroll_container.h"
#include "elements/ui_svg.h"

#include "../../lib/xbrz/xbrz.h"
#include "game_font.h"
#include "lua_draw.h"
#include "lua_modlist.h"
#include "lua_theme.h"
#include "menu_font.h"
#include "risky_settings.h"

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
    using recompui::Style;

    // The menu's parts, a file each in lua_menu/: of this one translation unit, not files compiled apart, so that they
    // stay private to it as the rest of this namespace is.

    // The Console asked for over the menu as it opens (show_console), from the game's thread.
    std::atomic<bool> console_asked = false;

#include "lua_menu/look.inc"

#include "lua_menu/widgets.inc"

#include "lua_menu/stack.inc"

#include "lua_menu/ask.inc"

#include "lua_menu/settings.inc"

#include "lua_menu/controls.inc"

#include "lua_menu/packs.inc"

#include "lua_menu/session.inc"

#include "lua_menu/panels.inc"

    void menu_action(recompui::MenuAction action) {
        if (view.sliding || view.stack.empty()) {
            return;
        }
        switch (action) {
        case recompui::MenuAction::Back: pop(); break;
        case recompui::MenuAction::Toggle: // Escape goes back, and a controller's Start leaves the menu
            if (recompui::get_cont_active()) {
                act({ Action::What::Close, {}, {}, {}, {} });
            } else {
                pop();
            }
            break;
        case recompui::MenuAction::TabLeft: turn_page(top(), false); break;
        case recompui::MenuAction::TabRight: turn_page(top(), true); break;
        default: break;
        }
    }

    // Hands recompui the game's dialog font, once, when the ROM it is read from was. Only the renderer's thread may.
    void take_game_font() {
        static bool tried = false;
        if (tried || !a2ae_lua::game_font::loaded()) {
            return;
        }
        tried = true;
        static const std::vector<uint8_t> font = a2ae_lua::menu_font::make(); // RmlUi reads it for as long as it runs
        has_game_font = Rml::LoadFontFace({ reinterpret_cast<const Rml::byte*>(font.data()), font.size() }, a2ae_lua::menu_font::family,
                                          Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal);
        if (has_game_font) {
            make_all_stale();
        }
    }

    // The two panels of a slide, one the screen's height over the other, and what is done once it ends.
    void move_panels() {
        if (!view.sliding) {
            return;
        }
        const float t = std::min(1.0F, std::chrono::duration<float>(Clock::now() - view.slide_began) / std::chrono::duration<float>(slide_time));
        const float eased = t * t * (3 - 2 * t);
        const auto place = [](const Panel& panel, float screens) { panel.frame->set_translate_2D(0, screens * 100, recompui::Unit::Percent); };
        Panel* const before = view.stack.size() > 1 ? view.stack[view.stack.size() - 2].get() : nullptr;
        if (view.removed) {
            place(top(), 1 - eased);
            place(*view.removed, -eased);
        } else {
            place(top(), eased - 1);
            if (before != nullptr) {
                place(*before, eased);
            }
        }
        if (t < 1) {
            return;
        }
        view.sliding = false;
        if (view.removed) {
            remove_panel(*view.removed);
            view.removed.reset();
        }
    }

    // Builds again what is to be, and shows the panels that can be seen: the one on top, and while it slides the one
    // under it. A panel of words is there only with its own panel on top, and does not slide. The one on top waits
    // while a text box of it has the keys, so that what is being typed stays: it is built again once typing ends.
    void show_panels() {
        for (const auto& panel : view.stack) {
            if (panel->stale && !(view.typing && panel == view.stack.back())) {
                build_panel(*panel);
                if (panel == view.stack.back()) {
                    place_cursor(*panel);
                }
            }
        }
        for (size_t at = 0; at < view.stack.size(); at++) {
            const Panel& panel = *view.stack[at];
            const bool on_top = at + 1 == view.stack.size();
            const bool going = view.sliding && !view.removed && at + 2 == view.stack.size();
            panel.frame->set_display(on_top || going ? recompui::Display::Block : recompui::Display::None);
            if (panel.side != nullptr) {
                panel.side->set_display(on_top ? recompui::Display::Flex : recompui::Display::None);
            }
        }
        if (view.removed && view.removed->side != nullptr) {
            view.removed->side->set_display(recompui::Display::None);
        }
    }

    // The words about what the cursor is on.
    void say_about() {
        Panel& panel = top();
        if (panel.side_words == nullptr) {
            return;
        }
        std::string words = view.at != nullptr && view.at->about ? view.at->about() : std::string{};
        if (words != panel.side_shown) {
            panel.side_words->set_text(words);
            panel.side->set_opacity(words.empty() ? 0.0F : 1.0F);
            panel.side_shown = std::move(words);
        }
    }

    // The mouse has the cursor once it moved a little, and until a key or the controller moves the cursor.
    void watch_mouse() {
        constexpr int moved_far = 5;
        int x = 0;
        int y = 0;
        SDL_GetMouseState(&x, &y);
        if (!view.mouse && std::hypot(x - view.mouse_x, y - view.mouse_y) > moved_far) {
            view.mouse = true;
            // recompui drops the mouse's movements while the controller or keyboard was last used: the hand would be
            // where the mouse is and a click where it was.
            recompui::set_cont_active(false);
            recompui::activate_mouse();
        }
        if (view.mouse) {
            view.mouse_x = x;
            view.mouse_y = y;
        }
    }

    // The game's hand: the mouse's pointer, or pointing at what the cursor is on, three quarters across it and down.
    void move_hand() {
        const bool closed = (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) != 0;
        Element* const hand = view.hands.at(closed ? 1 : 0);
        if (hand == nullptr) {
            return;
        }
        view.hands.at(closed ? 0 : 1)->set_display(recompui::Display::None);
        Element* const at = view.at == nullptr ? nullptr : view.at->pointed_at;
        const bool shows = view.mouse || (at != nullptr && !view.sliding);
        hand->set_display(shows ? recompui::Display::Block : recompui::Display::None);
        if (!shows) {
            return;
        }
        auto x = static_cast<float>(view.mouse_x);
        auto y = static_cast<float>(view.mouse_y);
        if (view.mouse) {
            recompui::set_cursor_visible(false); // in its place; recompui shows it again each frame there is no menu
        } else {
            x = at->get_absolute_left() + at->get_client_width() * 0.75F;
            y = at->get_absolute_top() + at->get_client_height() * 0.75F;
        }
        const float ratio = std::max(hand->get_dp_to_pixel_ratio(), 0.01F);
        hand->set_left(x / ratio - hand_tip);
        hand->set_top(y / ratio - hand_tip);
    }

    // Puts the cursor where it was to go, which RmlUi refuses an element it has not styled yet.
    void settle_cursor() {
        if (!view.placing) {
            return;
        }
        const Panel& panel = top();
        if (panel.rows.empty() || view.context.get_focused_element() == panel.rows[panel.row][panel.column]) {
            view.placing = false;
        } else {
            panel.rows[panel.row][panel.column]->focus();
        }
    }

    // Each of the renderer's frames while the menu is shown.
    void frame() {
        if (view.stack.empty()) {
            return;
        }
        take_game_font();
        watch_mouse();
        show_prompt();
        if (view.built_theme != &theme() || view.built_centered != a2ae_lua::theme::centered()) {
            view.built_theme = &theme();
            view.built_centered = a2ae_lua::theme::centered();
            make_all_stale();
        }
        if (console_asked.exchange(false)) {
            push(build_console);
        }
        follow_input();
        move_panels();
        show_panels();
        settle_cursor();
        for (Item* item : top().items) {
            if (item->each_frame) {
                item->each_frame();
            }
        }
        auto* const typed_in = dynamic_cast<TextBox*>(view.context.get_focused_element());
        view.typing = typed_in != nullptr;
        if (view.typing) {
            typed_in->each_frame();
        }
        say_about();
        move_hand();
        save_settings_when_still();
    }

    // What of the contents the panels are built from; the rest of it they only show the values of.
    std::string shape_of(const Contents& contents) {
        std::string shape;
        const auto add = [&shape](const std::string& part) { shape += part + '\n'; };
        add(contents.play);
        for (const ModRow& mod : contents.mods) {
            add(mod.id);
            add(mod.name);
        }
        for (const auto& element : contents.elements) {
            add(element.mod);
            add(element.kind == Kind::Text ? "" : element.name);
            add(std::to_string(static_cast<int>(element.kind)));
            add(number(element.low));
            add(number(element.high));
        }
        for (const auto& command : contents.commands) {
            add(command.name);
            add(command.description);
        }
        if (contents.session.has_value()) {
            // Not its settings, which the rows that show them read again as they change.
            const auto& lists = contents.session->lists;
            const auto& state = contents.session->state;
            const auto& players = contents.session->players;
            add("session");
            add(std::to_string(lists.outfits.size() + lists.levels.size()));
            add(std::to_string(state.game));
            for (const auto& [slot, player] : state.numbers) {
                add(std::to_string(slot) + ' ' + std::to_string(player));
            }
            for (const auto& player : players.rows) {
                add(player.name);
                add(std::to_string(player.role));
            }
        }
        return shape;
    }

    // The contents shown from now on: the panels are built again where what they are built from changed, so that
    // otherwise the cursor and what is being typed stay.
    void apply(const Contents& sent) {
        Contents contents = sent;
        keep_held(contents);
        keep_queued_changes(contents);
        std::string shape = shape_of(contents);
        const bool same = shape == view.shape;
        view.contents = std::move(contents);
        view.shape = std::move(shape);
        if (!same) {
            make_all_stale();
            return;
        }
        for (const auto& panel : view.stack) {
            for (Item* item : panel->items) {
                if (item->refresh) {
                    item->refresh();
                }
            }
            for (const auto& refresh : panel->refreshes) {
                refresh();
            }
        }
    }

    // An empty stage, in a context made the first time and kept after.
    void build_stage() {
        const ContextId kept = view.context;
        view = Menu{};
        view.context = kept;
        view.built_theme = &theme();
        view.built_centered = a2ae_lua::theme::centered();
        Element* root = view.context.get_root_element();
        root->clear_children();
        root->set_as_navigation_container(recompui::NavigationType::None);
        view.stage = view.context.create_element<Stage>(root);
        view.stage->set_position(recompui::Position::Absolute);
        view.stage->set_inset(0);
        view.stage->set_overflow(recompui::Overflow::Hidden);
        view.stage->action = menu_action;
        view.stage->frame = frame;
        view.stage->queue_update();
        SDL_GetMouseState(&view.mouse_x, &view.mouse_y);
        const std::array<std::string, 2> pictures{ hand_image(false), hand_image(true) };
        if (pictures[0].empty() || pictures[1].empty()) {
            return;
        }
        for (size_t which = 0; which < pictures.size(); which++) {
            Element* hand = view.context.create_element<recompui::Image>(root, pictures.at(which));
            hand->set_position(recompui::Position::Absolute);
            hand->set_width(hand_size);
            hand->set_height(hand_size);
            hand->set_pointer_events(recompui::PointerEvents::None);
            hand->set_display(recompui::Display::None);
            view.hands.at(which) = hand;
        }
    }
} // namespace

bool a2ae_lua::menu::show(const Contents& contents) {
    if (recompui::is_context_capturing_input()) {
        return false; // the settings menu, or another of the program's menus, is open
    }
    if (view.context == ContextId::null()) {
        view.context = recompui::create_context();
    }
    view.context.open();
    build_stage();
    apply(contents);
    if (contents.before_game) {
        push(build_start);
    } else if (!show_prompt()) {
        push(build_pause);
        top().row = contents.session.has_value() ? 2 : 1; // Options, where sm64coopdx's cursor begins
        place_cursor(top());
    }
    view.context.close();
    if (!recompui::is_context_shown(view.context)) {
        recompui::show_context(view.context, "");
    }
    return true;
}

void a2ae_lua::menu::show_console() {
    console_asked.store(true); // pushed at the menu's next frame, where its panels are made
}

void a2ae_lua::menu::hide() {
    if (!shown()) {
        return;
    }
    view.context.open();
    stop_awaiting();
    save_settings_now();
    for (const auto& panel : view.stack) { // a question left unanswered is answered no
        if (const std::function<void()> left = std::exchange(panel->left, {})) {
            left();
        }
    }
    view.context.close();
    recompui::hide_context(view.context);
}

bool a2ae_lua::menu::shown() {
    return view.context != ContextId::null() && recompui::is_context_shown(view.context);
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

void a2ae_lua::menu::set_version(std::string_view version) {
    program_version = version;
}

void a2ae_lua::menu::take_over() {
    recompui::set_own_menus({
        .open_settings = []() { menu_asked.store(Clock::now().time_since_epoch().count()); },
        .ask_quit = window_closed,
        .open_prompt = [](recompui::Prompt prompt) { ask_of_base(std::move(prompt)); },
        .close_prompt = withdraw_prompt,
        .is_prompt_open = prompt_open,
        .mods_changed = []() { packs_changed.store(true); },
    });
}

a2ae_lua::menu::Asked a2ae_lua::menu::take_asked() {
    const Clock::time_point asked{ Clock::duration{ menu_asked.exchange(0) } };
    if (prompt_waits()) {
        return Asked::Prompt;
    }
    return Clock::now() - asked < std::chrono::seconds{ 1 } ? Asked::Menu : Asked::Nothing;
}

void a2ae_lua::menu::tell(std::string title, std::string words) {
    ask_later({ std::move(title), std::move(words), {}, "OK", {}, {}, false });
}
