// Drawing (lua_draw.h).
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- Drawing (lua_draw.h) ---

    // What a mod has set for its drawing. sm64coopdx puts it back to this before each mod's function that draws, so
    // that nothing one mod sets is left for the next.
    constexpr lua_Integer resolution_n64 = 1;
    constexpr draw::Color hud_white{ 255, 255, 255, 255 };
    struct HudState {
        lua_Integer resolution = 0; // RESOLUTION_DJUI
        lua_Integer font = 0;       // FONT_NORMAL
        draw::Color color = hud_white;
        float align_x = 0; // how much of a line's width, and of the text's height, lies before the place given
        float align_y = 0;
    };
    HudState hud;
    bool hud_hidden = false; // hud_hide: the game's own HUD is not drawn

    void reset_hud() {
        hud = {};
    }

    // How much of the game's screen one unit of the mod's is. RESOLUTION_N64 is the game's own screen, 320 by 240.
    // RESOLUTION_DJUI is sm64coopdx's unit: the window's pixels over a scale it picks by the window's height (a
    // quarter of the height over 240, to the nearest half, from a half to one and a half), so that a window 1080 high
    // is 1080 units high and one 480 high is 960. Here that is the game's picture, four units wide for three high.
    float hud_unit() {
        if (hud.resolution == resolution_n64) {
            return 1.0F;
        }
        constexpr float least_scale = 0.5F;
        constexpr float most_scale = 1.5F;
        const float window = static_cast<float>(std::max(overlay::window_height(), static_cast<int>(draw::screen_height)));
        const float scale = std::clamp(std::round(window / draw::screen_height / 4 * 2) / 2, least_scale, most_scale);
        return draw::screen_height * scale / window;
    }

    // One of sm64coopdx's fonts as this program's one font shows it, for a scale of 1: how large the font's pixel is
    // across and down (sm64coopdx's letters are narrower for their height than this font's, so text that is to be as
    // wide and as high as there has two sizes), how far under the place given the letters begin, how far apart lines
    // are, how high sm64coopdx counts a line, and whether it is one of the HUD's fonts: capitals alone, each as wide
    // as the next, with the game's star and coin among them.
    struct HudFont {
        draw::Size pixel;
        float top;
        float line;
        float height;
        bool is_hud;
    };
    constexpr float hud_advance = 12;

    const HudFont& hud_font() {
        static constexpr HudFont normal{ { 1.9F, 2.5F }, 4, 26, 32, false };
        static constexpr HudFont menu{ { 3.6F, 4.8F }, 8, 44.8F, 60.8F, false };
        static constexpr HudFont hud_letters{ { 2, 2 }, 0, 20, 16, true };
        static constexpr HudFont custom_hud{ { 2, 2 }, 0, 22.4F, 22.4F, true };
        static constexpr HudFont legacy{ { 0.95F, 1.25F }, 2, 13, 16, false }; // the normal font at half its size
        switch (hud.font) {
        case -1: return legacy;
        case 1: return menu;
        case 2: return hud_letters;
        case 4:
        case 5: return custom_hud;
        default: return normal;
        }
    }

    float number_at(lua_State* L, int index) {
        return static_cast<float>(lua_tonumber(L, index));
    }

    int l_screen_width(lua_State* L) {
        lua_pushnumber(L, draw::screen_width / hud_unit());
        return 1;
    }

    int l_screen_height(lua_State* L) {
        lua_pushnumber(L, draw::screen_height / hud_unit());
        return 1;
    }

    int l_set_resolution(lua_State* L) {
        hud.resolution = to_integer(L, 1);
        return 0;
    }

    int l_get_resolution(lua_State* L) {
        lua_pushinteger(L, hud.resolution);
        return 1;
    }

    int l_set_font(lua_State* L) {
        hud.font = to_integer(L, 1);
        return 0;
    }

    int l_get_font(lua_State* L) {
        lua_pushinteger(L, hud.font);
        return 1;
    }

    // djui_hud_set_color(r, g, b, a)
    int l_set_color(lua_State* L) {
        const auto part = [L](int index) {
            return static_cast<uint8_t>(std::clamp<int64_t>(lua_isnoneornil(L, index) ? 255 : to_integer(L, index), 0, 255));
        };
        hud.color = { part(1), part(2), part(3), part(4) };
        return 0;
    }

    int l_reset_color(lua_State* /*L*/) {
        hud.color = hud_white;
        return 0;
    }

    int l_get_color(lua_State* L) {
        lua_newtable(L);
        for (const auto& [name, value] : std::initializer_list<std::pair<const char*, uint8_t>>{
                 { "r", hud.color.r }, { "g", hud.color.g }, { "b", hud.color.b }, { "a", hud.color.a } }) {
            lua_pushinteger(L, value);
            lua_setfield(L, -2, name);
        }
        return 1;
    }

    // djui_hud_set_text_alignment(across, down): 0, a half or 1 of each line's width and of the text's height.
    int l_set_text_alignment(lua_State* L) {
        hud.align_x = number_at(L, 1);
        hud.align_y = number_at(L, 2);
        return 0;
    }

    // The text a mod gave as its first argument, as the font chosen shows it: the HUD's fonts have capitals alone,
    // and a times sign where other fonts have @.
    std::string hud_text(lua_State* L) {
        std::string text = lua_tostring(L, 1) != nullptr ? lua_tostring(L, 1) : "";
        if (hud_font().is_hud) {
            std::transform(text.begin(), text.end(), text.begin(),
                           [](unsigned char c) { return c == '@' ? 'x' : static_cast<char>(std::toupper(c)); });
        }
        return text;
    }

    std::vector<std::string_view> lines_of(std::string_view text) {
        std::vector<std::string_view> lines;
        for (size_t at = 0; at <= text.size();) {
            const size_t end = std::min(text.find('\n', at), text.size());
            lines.push_back(text.substr(at, end - at));
            at = end + 1;
        }
        return lines;
    }

    // A line's width at a scale of 1, without its colour marks.
    float line_width(std::string_view line, const HudFont& font) {
        const std::string plain = draw::unmarked(line);
        return font.is_hud ? hud_advance * static_cast<float>(plain.size()) : draw::text_width(plain, font.pixel.x);
    }

    // The address the game's lists name one of its HUD's pictures by: the pictures are in two tables of the game's
    // (main_hud_lut and main_hud_camera_lut), and 0 is given while the game has not loaded them.
    uint32_t hud_picture(lua_Integer table, lua_Integer index) {
        constexpr uint32_t tables[] = { 0x02007700, 0x02007C7C };
        const uint32_t pictures = table >= 0 && table < static_cast<lua_Integer>(std::size(tables)) ? to_virtual(tables[table]) : 0;
        return pictures != 0 && index >= 0 ? read_u32(pictures + 4 * static_cast<uint32_t>(index)) : 0;
    }

    // Where the game's HUD table (main_hud_lut, as the US version lays it out) keeps a character's picture: its digits,
    // its letters (the US game has no J, Q, V, X or Z, whose places are empty), the times sign (written x here, from
    // sm64coopdx's @), the coin ($), the star (*) and the two quotes; -1 for a character it has no place for.
    lua_Integer hud_index(char c) {
        if (c >= '0' && c <= '9') {
            return c - '0';
        }
        if (c >= 'A' && c <= 'Z') {
            return 10 + (c - 'A');
        }
        switch (c) {
        case 'x': return 50;
        case '$': return 51;
        case '*': return 53;
        case '\'': return 56;
        case '"': return 57;
        default: return -1;
        }
    }

    constexpr uint32_t hud_picture_side = 16;

    // A line in one of the HUD's fonts: each character in the middle of a place as wide as the next, drawn with the
    // game's own picture of it where the game has one, as sm64coopdx draws FONT_HUD, and else in this program's font.
    void draw_hud_line(std::string_view line, float x, float y, float size, draw::Color color) {
        constexpr auto side = static_cast<float>(hud_picture_side);
        const HudFont& font = hud_font();
        const draw::Size pixel{ font.pixel.x * size, font.pixel.y * size };
        for (const char c : draw::unmarked(line)) {
            const lua_Integer index = hud_index(c);
            if (const uint32_t image = index >= 0 ? hud_picture(0, index) : 0; image != 0) {
                draw::texture(image, static_cast<int>(side), x - (side - hud_advance) / 2 * size, y, side * size, side * size, color);
            } else if (c != ' ' && c != '*' && c != '$') {
                const std::string_view glyph{ &c, 1 };
                const float wide = draw::text_width(glyph, pixel.x) - pixel.x;
                draw::text(glyph, x + (hud_advance * size - wide) / 2, y, pixel, color);
            }
            x += hud_advance * size;
        }
    }

    // The game's HUD art for the menu (overlay::HudArt): each picture's texels as its memory holds them now.
    overlay::HudArt read_hud_art() {
        const auto picture = [](char c) {
            std::vector<uint16_t> texels;
            const lua_Integer index = hud_index(c);
            const uint32_t image = index >= 0 ? hud_picture(0, index) : 0;
            if (image == 0) {
                return texels;
            }
            const uint32_t at = to_virtual(image);
            texels.resize(static_cast<size_t>(hud_picture_side) * hud_picture_side);
            for (size_t texel = 0; texel < texels.size(); texel++) {
                texels[texel] = read_u16(at + 2 * static_cast<uint32_t>(texel));
            }
            return texels;
        };
        overlay::HudArt art;
        for (const char c : std::string_view{ "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789" }) {
            if (std::vector<uint16_t> texels = picture(c); !texels.empty()) {
                art.letters.emplace(c, std::move(texels));
            }
        }
        art.star = picture('*');
        return art;
    }

    // Text at a place of the game's screen, a unit of the mod's being `size` of the game's pixels: its lines, its
    // colour marks, and the alignment the mod set.
    void draw_hud_text(const std::string& text, float x, float y, float size, draw::Color color) {
        const HudFont& font = hud_font();
        const std::vector<std::string_view> lines = lines_of(text);
        y += (font.top - font.line * static_cast<float>(lines.size()) * hud.align_y) * size;
        for (const std::string_view line : lines) {
            const float left = x - line_width(line, font) * size * hud.align_x;
            if (font.is_hud) {
                draw_hud_line(line, left, y, size, color);
            } else {
                draw::marked_text(line, left, y, { font.pixel.x * size, font.pixel.y * size }, color);
            }
            y += font.line * size;
        }
    }

    // djui_hud_measure_text(text): its widest line's width and its height, at a scale of 1.
    int l_measure_text(lua_State* L) {
        const std::string text = hud_text(L);
        const HudFont& font = hud_font();
        const std::vector<std::string_view> lines = lines_of(text);
        float width = 0;
        for (const std::string_view line : lines) {
            width = std::max(width, line_width(line, font));
        }
        lua_pushnumber(L, width);
        lua_pushnumber(L, font.height + font.line * static_cast<float>(lines.size() - 1));
        return 2;
    }

    // djui_hud_print_text(text, x, y, scale) with its place at the second argument; the interpolated form gives the
    // place it had the frame before first, and is drawn where it is now.
    void print_text_from(lua_State* L, int place_at) {
        const float unit = hud_unit();
        draw_hud_text(hud_text(L), number_at(L, place_at) * unit, number_at(L, place_at + 1) * unit,
                      number_at(L, place_at + 2) * unit, hud.color);
    }

    int l_print_text(lua_State* L) {
        print_text_from(L, 2);
        return 0;
    }

    int l_print_text_interpolated(lua_State* L) {
        print_text_from(L, 5);
        return 0;
    }

    // djui_hud_print_outlined_text(text, x, y, scale, r, g, b, outlineDarkness): the text in that colour over itself
    // in a darker one, a pixel of the font to each side.
    int l_print_outlined_text(lua_State* L) {
        const std::string text = hud_text(L);
        const float unit = hud_unit();
        const float x = number_at(L, 2) * unit;
        const float y = number_at(L, 3) * unit;
        const float size = number_at(L, 4) * unit;
        const HudFont& font = hud_font();
        const float darkness = lua_isnoneornil(L, 8) ? 0.25F : number_at(L, 8);
        const auto shade = [&](float by) {
            const auto part = [&](int index) { return static_cast<uint8_t>(std::clamp(number_at(L, index) * by, 0.0F, 255.0F)); };
            return draw::Color{ part(5), part(6), part(7), hud.color.a };
        };
        for (const auto& [dx, dy] : std::initializer_list<std::pair<float, float>>{ { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } }) {
            draw_hud_text(text, x + dx * font.pixel.x * size, y + dy * font.pixel.y * size, size, shade(darkness));
        }
        draw_hud_text(text, x, y, size, shade(1));
        return 0;
    }

    // djui_hud_render_rect(x, y, width, height), and its interpolated form as the text's.
    void render_rect_from(lua_State* L, int place_at) {
        const float unit = hud_unit();
        draw::rect(number_at(L, place_at) * unit, number_at(L, place_at + 1) * unit, number_at(L, place_at + 2) * unit,
                   number_at(L, place_at + 3) * unit, hud.color);
    }

    int l_render_rect(lua_State* L) {
        render_rect_from(L, 1);
        return 0;
    }

    int l_render_rect_interpolated(lua_State* L) {
        render_rect_from(L, 5);
        return 0;
    }

    // djui_hud_render_texture(texture, x, y, scaleW, scaleH), and its interpolated form with the place it has now at
    // the sixth argument. The textures there are here are the game's own HUD pictures, which gTextures names (the
    // prelude gives each the table of pictures it is in and its place there); a mod's own are DynOS's, and not drawn.
    void render_texture_from(lua_State* L, int place_at) {
        if (!lua_istable(L, 1) || lua_getfield(L, 1, "_table") != LUA_TNUMBER) {
            complain("djui_hud_render_texture draws the game's own HUD pictures (gTextures) only");
            return;
        }
        const auto field = [L](const char* name) {
            lua_getfield(L, 1, name);
            const lua_Integer value = lua_tointeger(L, -1);
            lua_pop(L, 1);
            return value;
        };
        const uint32_t image = hud_picture(field("_table"), field("_index"));
        if (image == 0) {
            return;
        }
        const float unit = hud_unit();
        const auto side = static_cast<float>(field("width"));
        draw::texture(image, static_cast<int>(side), number_at(L, place_at) * unit, number_at(L, place_at + 1) * unit,
                      side * number_at(L, place_at + 2) * unit, side * number_at(L, place_at + 3) * unit, hud.color);
    }

    int l_render_texture(lua_State* L) {
        render_texture_from(L, 2);
        return 0;
    }

    int l_render_texture_interpolated(lua_State* L) {
        render_texture_from(L, 6);
        return 0;
    }

    // djui_hud_world_pos_to_screen_pos(pos, out): where a place in the level is on the screen drawn on, by the
    // camera's place, where it looks and its field of view as the game has them. False for a place behind the camera.
    // The camera's field of view as the game has it, in degrees.
    double camera_fov() {
        constexpr double default_fov = 45;
        const double fov = read_f32(fov_state + 4);
        return fov > 0 ? fov : default_fov;
    }

    // Where a place in the level is on the screen drawn on, in the game's pixels, and how far ahead of the camera, by
    // the camera's place, where it looks and its field of view as the game has them. A place behind the camera is
    // given as if it were one unit ahead, with its depth as it is. None while the camera is nowhere yet, or looks
    // straight up or down.
    struct OnScreen {
        double x, y, depth;
    };
    std::optional<OnScreen> to_screen(const std::array<double, 3>& place) {
        static const uint32_t camera_pos = lakitu_state + offset_of("LakituState", "pos");
        static const uint32_t camera_focus = lakitu_state + offset_of("LakituState", "focus");
        constexpr double aspect = 4.0 / 3.0;
        std::array<double, 3> forward{};
        std::array<double, 3> offset{};
        for (uint32_t axis = 0; axis < 3; axis++) {
            const double eye = read_f32(camera_pos + 4 * axis);
            forward.at(axis) = read_f32(camera_focus + 4 * axis) - eye;
            offset.at(axis) = place.at(axis) - eye;
        }
        const double length = std::hypot(forward[0], forward[1], forward[2]);
        const double flat = std::hypot(forward[0], forward[2]);
        if (length == 0 || flat == 0) {
            return std::nullopt;
        }
        for (double& part : forward) {
            part /= length;
        }
        // To the camera's right, and up from where it looks: the game's x grows to the left of one facing its z.
        const std::array<double, 3> right{ -forward[2] * length / flat, 0, forward[0] * length / flat };
        const std::array<double, 3> up{ right[1] * forward[2] - right[2] * forward[1], right[2] * forward[0] - right[0] * forward[2],
                                        right[0] * forward[1] - right[1] * forward[0] };
        const auto along = [&](const std::array<double, 3>& way) { return offset[0] * way[0] + offset[1] * way[1] + offset[2] * way[2]; };
        const double depth = along(forward);
        const double reach = 1 / std::tan(camera_fov() * 3.14159265358979323846 / 360);
        const double ahead = depth > 0 ? depth : 1;
        return OnScreen{ (0.5 + 0.5 * along(right) / ahead * reach / aspect) * draw::screen_width,
                         (0.5 - 0.5 * along(up) / ahead * reach) * draw::screen_height, depth };
    }

    int l_world_to_screen(lua_State* L) {
        static const char* const axes[] = { "x", "y", "z" };
        std::array<double, 3> place{};
        for (size_t axis = 0; axis < 3; axis++) {
            lua_getfield(L, 1, axes[axis]);
            place.at(axis) = lua_tonumber(L, -1);
            lua_pop(L, 1);
        }
        const std::optional<OnScreen> seen = to_screen(place);
        if (!seen.has_value()) {
            lua_pushboolean(L, 0);
            return 1;
        }
        const double unit = hud_unit();
        lua_pushnumber(L, seen->x / unit);
        lua_setfield(L, 2, "x");
        lua_pushnumber(L, seen->y / unit);
        lua_setfield(L, 2, "y");
        lua_pushnumber(L, -seen->depth);
        lua_setfield(L, 2, "z");
        lua_pushboolean(L, seen->depth > 0);
        return 1;
    }

    // What was drawn since the last call is put into the frame the game is building: its list is given a call of
    // this program's (lua_draw.h), if the game's pool has room for the one command.
    void call_drawn_list() {
        constexpr uint32_t call_list = 0x06000000; // gSPDisplayList
        constexpr uint32_t room_kept = 0x100;
        const uint32_t list = draw::finish_list();
        const uint32_t head = read_u32(display_list_head);
        if (list == 0 || head == 0 || head + room_kept > read_u32(gfx_pool_end)) {
            return;
        }
        write_u32(head, call_list);
        write_u32(head + 4, list);
        write_u32(display_list_head, head + 8);
    }

    int l_hud_hide(lua_State* /*L*/) {
        hud_hidden = true;
        return 0;
    }

    int l_hud_show(lua_State* /*L*/) {
        hud_hidden = false;
        return 0;
    }

    int l_hud_is_hidden(lua_State* L) {
        lua_pushboolean(L, hud_hidden);
        return 1;
    }

    int l_get_dialog_id(lua_State* L) {
        lua_pushinteger(L, static_cast<int16_t>(read_u16(dialog_id)));
        return 1;
    }

    int l_get_current_fov(lua_State* L) {
        lua_pushnumber(L, read_f32(fov_state + 4));
        return 1;
    }

    int l_get_current_object(lua_State* L) {
        push_struct(L, type_object, read_u32(current_object));
        return 1;
    }
