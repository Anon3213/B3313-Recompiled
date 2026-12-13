// The sync tables, and the prelude every mod's globals start from.
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- The sync tables (lua_net.h keeps their values; the prelude makes each mod's tables) ---

    // What _b3313_sync_get gives for a field that is a table, for the prelude to make a table of the mod's for.
    const char sync_table_mark = 0;
    // The hooks on the sync tables' fields: by mod, then by lua_net's hook key, a table of `tag` and `func`.
    constexpr const char* sync_hooks_key = "b3313.sync_hooks";
    // The prelude's _b3313_make_sync, by its reference in the registry.
    int make_sync = LUA_NOREF;

    // A key of a sync table as Lua gives it: a string, or a number that is an integer.
    bool to_net_key(lua_State* L, int index, net::Key& key) {
        if (lua_type(L, index) == LUA_TSTRING) {
            size_t length = 0;
            const char* text = lua_tolstring(L, index, &length);
            key = { true, 0, std::string(text, length) };
            return true;
        }
        int is_integer = 0;
        const lua_Integer integer = lua_type(L, index) == LUA_TNUMBER ? lua_tointegerx(L, index, &is_integer) : 0;
        key = { false, integer, {} };
        return is_integer != 0;
    }

    void push_net_key(lua_State* L, const net::Key& key) {
        if (key.is_text) {
            lua_pushlstring(L, key.text.data(), key.text.size());
        } else {
            lua_pushinteger(L, key.integer);
        }
    }

    // The path the prelude keeps for a sync table (an array of keys), and the key at `key_index` after it, if not 0.
    bool to_net_path(lua_State* L, int index, int key_index, net::Path& path) {
        if (!lua_istable(L, index)) {
            return false;
        }
        const auto count = static_cast<lua_Integer>(lua_rawlen(L, index));
        for (lua_Integer i = 1; i <= count; i++) {
            lua_rawgeti(L, index, i);
            net::Key key;
            const bool good = to_net_key(L, -1, key);
            lua_pop(L, 1);
            if (!good) {
                return false;
            }
            path.push_back(std::move(key));
        }
        net::Key key;
        if (key_index != 0 && !to_net_key(L, key_index, key)) {
            return false;
        }
        if (key_index != 0) {
            path.push_back(std::move(key));
        }
        return true;
    }

    void push_net_value(lua_State* L, const net::Value& value) {
        switch (value.kind) {
        case net::ValueKind::Nil: lua_pushnil(L); break;
        case net::ValueKind::False: lua_pushboolean(L, 0); break;
        case net::ValueKind::True: lua_pushboolean(L, 1); break;
        case net::ValueKind::Integer: lua_pushinteger(L, value.integer); break;
        case net::ValueKind::Float: lua_pushnumber(L, value.number); break;
        case net::ValueKind::Text: lua_pushlstring(L, value.text.data(), value.text.size()); break;
        case net::ValueKind::Table: lua_pushlightuserdata(L, const_cast<char*>(&sync_table_mark)); break;
        }
    }

    // _b3313_sync_get(mod, which, path, key): the field's value, the mark for a table.
    int l_sync_get(lua_State* L) {
        net::Path path;
        const net::Value* value = to_net_path(L, 3, 4, path)
                                      ? net::get(static_cast<size_t>(lua_tointeger(L, 1)), static_cast<int>(lua_tointeger(L, 2)), path)
                                      : nullptr;
        if (value == nullptr) {
            lua_pushnil(L);
        } else {
            push_net_value(L, *value);
        }
        return 1;
    }

    // _b3313_sync_set(mod, which, path, key, value): whether the field changed, and what it held. A refusal is said
    // in the log at the line of the mod's that wrote it, which called the prelude's function that called this.
    // A nil, boolean, number or string as the sessions' tables and messages hold it; false for any other.
    bool to_net_scalar(lua_State* L, int index, net::Value& value) {
        value = {};
        switch (lua_type(L, index)) {
        case LUA_TNIL: return true;
        case LUA_TBOOLEAN:
            value.kind = lua_toboolean(L, index) != 0 ? net::ValueKind::True : net::ValueKind::False;
            return true;
        case LUA_TNUMBER:
            if (lua_isinteger(L, index) != 0) {
                value.kind = net::ValueKind::Integer;
                value.integer = lua_tointeger(L, index);
            } else {
                value.kind = net::ValueKind::Float;
                value.number = lua_tonumber(L, index);
            }
            return true;
        case LUA_TSTRING: {
            size_t length = 0;
            const char* text = lua_tolstring(L, index, &length);
            value.kind = net::ValueKind::Text;
            value.text.assign(text, length);
            return true;
        }
        default: return false;
        }
    }

    int l_sync_set(lua_State* L) {
        net::Path path;
        net::Value value;
        bool good = to_net_path(L, 3, 4, path);
        switch (lua_type(L, 5)) {
        case LUA_TNIL:
        case LUA_TBOOLEAN:
        case LUA_TNUMBER:
        case LUA_TSTRING: to_net_scalar(L, 5, value); break;
        case LUA_TTABLE:
            value.kind = net::ValueKind::Table;
            lua_pushnil(L);
            if (lua_next(L, 5) != 0) {
                lua_pop(L, 2);
                good = false; // only an empty table is taken, as it is made a sync table in turn
            }
            break;
        default: good = false;
        }
        const auto refused = [L](const std::string& why) {
            luaL_where(L, 2);
            const std::string at = lua_tostring(L, -1);
            lua_pop(L, 1);
            // A key's text without its metamethods, which are a mod's code and may fail.
            const int type = lua_type(L, 4);
            std::string key = std::string{ "a " } + lua_typename(L, type) + " key";
            if (type == LUA_TSTRING || type == LUA_TNUMBER) {
                lua_pushvalue(L, 4); // a copy, as lua_tostring turns a number into a string where it lies
                key = lua_tostring(L, -1);
                lua_pop(L, 1);
            }
            complain(at + why + ": " + key + " was not set");
        };
        if (!good) {
            refused("a sync table takes numbers, booleans, strings and empty tables, by keys that are strings or integers");
            lua_pushboolean(L, 0);
            return 1;
        }
        net::Value old;
        std::string why;
        const net::Wrote wrote =
            net::set(static_cast<size_t>(lua_tointeger(L, 1)), static_cast<int>(lua_tointeger(L, 2)), path, value, old, why);
        if (wrote == net::Wrote::Full) {
            // Said once for the place, whichever key: the room is the mod's, not the field's.
            luaL_where(L, 2);
            complain(std::string{ lua_tostring(L, -1) } + why + ": what is written there past it is not set");
            lua_pop(L, 1);
        } else if (wrote == net::Wrote::Refused && !why.empty()) {
            refused(why);
        }
        lua_pushboolean(L, wrote == net::Wrote::Changed ? 1 : 0);
        push_net_value(L, old);
        return 2;
    }

    // _b3313_sync_keys(mod, which, path): the keys of that table, as an array.
    int l_sync_keys(lua_State* L) {
        net::Path path;
        lua_newtable(L);
        if (to_net_path(L, 3, 0, path)) {
            lua_Integer at = 1;
            for (const net::Key& key : net::keys(static_cast<size_t>(lua_tointeger(L, 1)), static_cast<int>(lua_tointeger(L, 2)), path)) {
                push_net_key(L, key);
                lua_rawseti(L, -2, at++);
            }
        }
        return 1;
    }

    // _b3313_sync_hook_key(which, path, key): the hook key of that field; for a key no table takes, one no field has.
    int l_sync_hook_key(lua_State* L) {
        net::Path path;
        if (to_net_path(L, 2, 3, path)) {
            const std::string key = net::hook_key(static_cast<int>(lua_tointeger(L, 1)), path);
            lua_pushlstring(L, key.data(), key.size());
        } else {
            lua_pushliteral(L, "none");
        }
        return 1;
    }

    // network_is_server(): whether this game is sm64coopdx's server for the mod that asks.
    int l_network_is_server(lua_State* L) {
        lua_pushboolean(L, net::is_authority(innermost_mod(L, 1)) ? 1 : 0);
        return 1;
    }

    // network_send(reliable, table) and network_send_to(index, reliable, table) from `first`: the table's strings,
    // numbers and booleans, to the other games running the mod that asks (net::send), as HOOK_ON_PACKET_RECEIVE's
    // table there. Alone, or while joining, it goes nowhere, as in sm64coopdx alone.
    int send_message(lua_State* L, std::optional<int> to, int first) {
        const bool reliable = lua_toboolean(L, first) != 0;
        luaL_checktype(L, first + 1, LUA_TTABLE);
        const auto refused = [L](const std::string& why) {
            luaL_where(L, 1);
            complain(std::string{ lua_tostring(L, -1) } + why + ": the message was not sent");
            lua_pop(L, 1);
        };
        net::Entries entries;
        lua_pushnil(L);
        while (lua_next(L, first + 1) != 0) {
            net::Key key;
            net::Value value;
            if (!to_net_key(L, -2, key) || !to_net_scalar(L, -1, value)) {
                lua_pop(L, 2);
                refused("a message takes strings, numbers and booleans, by keys that are strings or integers");
                return 0;
            }
            entries.emplace_back(std::move(key), std::move(value));
            lua_pop(L, 1);
        }
        std::string why;
        if (!net::send(innermost_mod(L, 1), to, reliable, entries, why) && !why.empty()) {
            refused(why);
        }
        return 0;
    }

    int l_network_send(lua_State* L) {
        return send_message(L, std::nullopt, 1);
    }

    int l_network_send_to(lua_State* L) {
        return send_message(L, static_cast<int>(luaL_checkinteger(L, 1)), 2);
    }

    void make_globals(lua_State* L) {
        const auto indexed = [L](const char* name, lua_CFunction index) {
            lua_newtable(L);
            lua_newtable(L);
            lua_pushcfunction(L, index);
            lua_setfield(L, -2, "__index");
            lua_setmetatable(L, -2);
            lua_setglobal(L, name);
        };
        indexed("gMarioStates", mario_states_index);
        indexed("gControllers", controllers_index);

        lua_newtable(L); // gNetworkPlayers
        for (int i = 0; i < max_players; i++) {
            lua_newtable(L);
            lua_pushinteger(L, i);
            lua_setfield(L, -2, "localIndex");
            lua_pushinteger(L, i);
            lua_setfield(L, -2, "globalIndex");
            lua_newtable(L);
            lua_pushcfunction(L, network_player_index);
            lua_setfield(L, -2, "__index");
            lua_setmetatable(L, -2);
            lua_rawseti(L, -2, i);
        }
        lua_setglobal(L, "gNetworkPlayers");

        // What the prelude makes each mod's sync tables with (lua_net.h keeps their values).
        lua_pushlightuserdata(L, const_cast<char*>(&sync_table_mark));
        lua_setglobal(L, "_b3313_sync_table_mark");
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, sync_hooks_key);
        lua_setglobal(L, "_b3313_sync_hooks");

        // Kept by each game for itself: nothing here is sent to another player yet.
        for (const char* name : { "gLevelValues", "gBehaviorValues", "gServerSettings", "gNametagsSettings" }) {
            lua_newtable(L);
            lua_setglobal(L, name);
        }
        push_struct(L, type_lakitu, lakitu_state);
        lua_setglobal(L, "gLakituState");
        push_struct(L, type_vec3f, global_sound_source);
        lua_setglobal(L, "gGlobalSoundSource");
        push_struct(L, type_hud, hud_display);
        lua_setglobal(L, "gHudDisplay");
        lua_pushinteger(L, max_players);
        lua_setglobal(L, "MAX_PLAYERS");
        for (int i = 0; i < EVENT_COUNT; i++) {
            lua_pushinteger(L, i);
            lua_setglobal(L, event_names[i]);
        }
        lua_pushinteger(L, EVENT_COUNT);
        lua_setglobal(L, "HOOK_MAX");
    }

    // What sm64coopdx adds to Lua's own libraries in Lua, and the names it has for the fonts and resolutions its
    // drawing takes, which here choose nothing.
    constexpr const char* prelude = R"lua(
math.randomseed(get_time())
function math.clamp(a, lo, hi) if a < lo then return lo elseif a > hi then return hi end return a end
function math.lerp(a, b, t) return a + (b - a) * t end
function math.invlerp(a, b, x) return (x - a) / (b - a) end
function math.remap(a, b, c, d, x) return c + (d - c) * ((x - a) / (b - a)) end
function math.round(x) return x > 0 and math.floor(x + 0.5) or math.ceil(x - 0.5) end
function math.sign(x) return x > 0 and 1 or (x < 0 and -1 or 0) end
function math.sign0(x) return x >= 0 and 1 or -1 end
function math.sqr(x) return x * x end
function math.hypot(a, b) return math.sqrt(a * a + b * b) end
local function wrap(bits, signed)
    local span = 1 << bits
    return function(x)
        x = math.floor(x) & (span - 1)
        if signed and x >= span // 2 then x = x - span end
        return x
    end
end
math.s8, math.s16, math.s32 = wrap(8, true), wrap(16, true), wrap(32, true)
math.u8, math.u16, math.u32 = wrap(8, false), wrap(16, false), wrap(32, false)
function table.copy(t) local c = {} for k, v in pairs(t) do c[k] = v end return c end
function table.deepcopy(t)
    if type(t) ~= 'table' then return t end
    local c = {} for k, v in pairs(t) do c[k] = table.deepcopy(v) end return c
end
function create_read_only_table(t)
    return setmetatable({}, { __index = t, __newindex = function() error('attempt to update a read-only table', 2) end })
end
-- The game's own HUD pictures, by the table of them each is in (the HUD's, the camera's) and its place there.
gTextures = {}
for name, at in pairs({ coin = { 0, 51 }, mario_head = { 0, 52 }, star = { 0, 53 }, apostrophe = { 0, 56 },
    double_quote = { 0, 57 }, camera = { 1, 0 }, lakitu = { 1, 2 }, no_camera = { 1, 3 }, arrow_up = { 1, 4, 8 },
    arrow_down = { 1, 5, 8 } }) do
    gTextures[name] = { name = name, width = at[3] or 16, height = at[3] or 16, _table = at[1], _index = at[2] }
end
for _, name in ipairs({ 'luigi_head', 'toad_head', 'waluigi_head', 'wario_head' }) do
    gTextures[name] = gTextures.mario_head
end
gVec3fZero = { x = 0, y = 0, z = 0 }
gVec3fOne = { x = 1, y = 1, z = 1 }
gVec3sZero = { x = 0, y = 0, z = 0 }
RESOLUTION_DJUI, RESOLUTION_N64 = 0, 1
FONT_NORMAL, FONT_MENU, FONT_HUD, FONT_ALIASED, FONT_CUSTOM_HUD, FONT_RECOLOR_HUD, FONT_SPECIAL = 0, 1, 2, 3, 4, 5, 6
FONT_LEGACY, FONT_TINY, FONT_COUNT = -1, -1, 7
TEXT_HALIGN_LEFT, TEXT_HALIGN_CENTER, TEXT_HALIGN_RIGHT = 0, 0.5, 1
TEXT_VALIGN_TOP, TEXT_VALIGN_CENTER, TEXT_VALIGN_BOTTOM = 0, 0.5, 1

-- The sync tables, sm64coopdx's: each mod has its own gGlobalSyncTable and gPlayerSyncTable, made as the mod loads
-- (_b3313_make_sync). A field takes a number, a boolean, a string, nil or an empty table (which is a sync table in
-- turn), and the function hooked to a field is called with its tag, the old value and the new when the field is given
-- another value. The values are kept in lua_net.cpp, where a session shares them: a table here is only a mod's place
-- in them, which is why a table kept from a sync table goes on showing what is there now.
do
    local call_reported = _b3313_call_reported
    local get, set, keys, hook_key = _b3313_sync_get, _b3313_sync_set, _b3313_sync_keys, _b3313_sync_hook_key
    local TABLE, hooks = _b3313_sync_table_mark, _b3313_sync_hooks
    _b3313_call_reported, _b3313_sync_get, _b3313_sync_set, _b3313_sync_keys, _b3313_sync_hook_key = nil, nil, nil, nil, nil
    _b3313_sync_table_mark, _b3313_sync_hooks = nil, nil
    local places = setmetatable({}, { __mode = 'k' }) -- each table to its mod, `which`, path and the tables in it
    local make
    local function shown(proxy, key, value)
        if value ~= TABLE then return value end
        -- The same table each time while a mod keeps it, as sm64coopdx's are.
        local place = places[proxy]
        local kept = place.inner[key]
        if kept then return kept end
        local path = { table.unpack(place.path) }
        path[#path + 1] = key
        kept = make(place.mod, place.which, path)
        place.inner[key] = kept
        return kept
    end
    local meta = {
        __index = function(proxy, key)
            local place = places[proxy]
            return shown(proxy, key, get(place.mod, place.which, place.path, key))
        end,
        __newindex = function(proxy, key, value)
            local place = places[proxy]
            local changed, old = set(place.mod, place.which, place.path, key, value)
            if not changed then return end
            local mine = hooks[place.mod]
            local hook = mine and mine[hook_key(place.which, place.path, key)]
            if hook then call_reported(hook.func, hook.tag, shown(proxy, key, old), proxy[key]) end
        end,
        __pairs = function(proxy)
            local place, fields = places[proxy], {}
            for _, key in ipairs(keys(place.mod, place.which, place.path)) do fields[key] = proxy[key] end
            return next, fields, nil
        end,
        __metatable = false,
    }
    make = function(mod, which, path)
        local proxy = setmetatable({}, meta)
        places[proxy] = { mod = mod, which = which, path = path, inner = setmetatable({}, { __mode = 'v' }) }
        return proxy
    end
    function _b3313_make_sync(mod)
        local players = {}
        for i = 0, MAX_PLAYERS - 1 do players[i] = make(mod, i, {}) end
        local player_tables = setmetatable({}, {
            __index = players,
            __newindex = function() error('gPlayerSyncTable is read-only: set the fields of its tables', 2) end,
            __pairs = function() return next, players, nil end,
            __metatable = false,
        })
        return make(mod, -1, {}), player_tables
    end
    function hook_on_sync_table_change(sync, field, tag, func)
        local place = places[sync]
        if place == nil or type(func) ~= 'function' then
            log_to_console('hook_on_sync_table_change takes a sync table, a field, a tag and a function')
            return
        end
        hooks[place.mod] = hooks[place.mod] or {}
        hooks[place.mod][hook_key(place.which, place.path, field)] = { tag = tag, func = func }
    end
end
ACTION_HOOK_EVERY_FRAME, ACTION_HOOK_GRAVITY = 0, 1
ACT_FLAG_CUSTOM_ACTION = 0x40000000
HAZARD_TYPE_LAVA_FLOOR, HAZARD_TYPE_LAVA_WALL, HAZARD_TYPE_QUICKSAND = 1, 2, 3
HAZARD_TYPE_HORIZONTAL_WIND, HAZARD_TYPE_VERTICAL_WIND = 4, 5

-- sm64coopdx's own helpers that are arithmetic on what a mod already has.
local function whole(x) return math.tointeger(x) or (x >= 0 and math.floor(x) or math.ceil(x)) end
local function same(x) return x end
local shared = { 'zero', 'dist', 'hdist', 'length', 'dot', 'mul', 'mult', 'div', 'dif', 'prod', 'combine', 'is_zero',
    'set_magnitude' }
local own = {
    f = { 'project', 'to_vec3i' },
    s = { 'cross', 'normalize', 'to_vec3i' },
    i = { 'set', 'copy', 'add', 'sub', 'sum', 'cross', 'normalize', 'to_vec3f', 'to_vec3s' },
}
for kind, extra in pairs(own) do
    local fix = kind == 'f' and same or whole
    local function put(d, x, y, z) d.x, d.y, d.z = fix(x), fix(y), fix(z) return d end
    local v = {}
    function v.zero(d) return put(d, 0, 0, 0) end
    function v.dist(a, b) return math.sqrt((a.x - b.x) ^ 2 + (a.y - b.y) ^ 2 + (a.z - b.z) ^ 2) end
    function v.hdist(a, b) return math.sqrt((a.x - b.x) ^ 2 + (a.z - b.z) ^ 2) end
    function v.length(a) return math.sqrt(a.x ^ 2 + a.y ^ 2 + a.z ^ 2) end
    function v.dot(a, b) return a.x * b.x + a.y * b.y + a.z * b.z end
    function v.mul(d, a) return put(d, d.x * a, d.y * a, d.z * a) end
    function v.mult(d, a) return put(d, d.x * a.x, d.y * a.y, d.z * a.z) end
    function v.div(d, a) if a == 0 then return d end return put(d, d.x / a, d.y / a, d.z / a) end
    function v.dif(d, a, b) return put(d, a.x - b.x, a.y - b.y, a.z - b.z) end
    function v.prod(d, a, b) return put(d, a.x * b.x, a.y * b.y, a.z * b.z) end
    function v.combine(d, a, b, sa, sb) return put(d, a.x * sa + b.x * sb, a.y * sa + b.y * sb, a.z * sa + b.z * sb) end
    function v.is_zero(a) return a.x == 0 and a.y == 0 and a.z == 0 end
    function v.set_magnitude(d, mag)
        local length = v.length(d)
        if length == 0 then return d end
        return put(d, d.x * mag / length, d.y * mag / length, d.z * mag / length)
    end
    function v.normalize(d) return v.set_magnitude(d, 1) end
    function v.project(d, a, onto)
        local over = v.dot(onto, onto)
        if over == 0 then return put(d, 0, 0, 0) end
        local by = v.dot(a, onto) / over
        return put(d, onto.x * by, onto.y * by, onto.z * by)
    end
    function v.cross(d, a, b) return put(d, a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x) end
    function v.set(d, x, y, z) return put(d, x, y, z) end
    function v.copy(d, a) return put(d, a.x, a.y, a.z) end
    function v.add(d, a) return put(d, d.x + a.x, d.y + a.y, d.z + a.z) end
    function v.sub(d, a) return put(d, d.x - a.x, d.y - a.y, d.z - a.z) end
    function v.sum(d, a, b) return put(d, a.x + b.x, a.y + b.y, a.z + b.z) end
    function v.to_vec3f(d, a) d.x, d.y, d.z = a.x, a.y, a.z return d end
    function v.to_vec3i(d, a) d.x, d.y, d.z = whole(a.x), whole(a.y), whole(a.z) return d end
    v.to_vec3s = v.to_vec3i
    for _, names in ipairs({ shared, extra }) do
        for _, name in ipairs(names) do rawset(_G, 'vec3' .. kind .. '_' .. name, v[name]) end
    end
end
function degrees_to_sm64(degrees) return math.s16(degrees * 0x10000 / 360) end
function radians_to_sm64(radians) return math.s16(radians * 0x8000 / math.pi) end
function sm64_to_degrees(angle) return angle * 360 / 0x10000 end
function sm64_to_radians(angle) return angle * math.pi / 0x8000 end
function smooth_step(edge0, edge1, x)
    local t = math.clamp((x - edge0) / (edge1 - edge0), 0, 1)
    return t * t * (3 - 2 * t)
end
absf_2 = math.abs
function get_uncolored_string(text) return (text:gsub('\\#%x+\\', '')) end
function obj_set_vel(o, x, y, z) o.oVelX, o.oVelY, o.oVelZ = x, y, z end
function obj_set_gfx_pos(o, x, y, z) local p = o.header.gfx.pos p.x, p.y, p.z = x, y, z end
function obj_set_gfx_scale(o, x, y, z) local s = o.header.gfx.scale s.x, s.y, s.z = x, y, z end
function obj_set_gfx_angle(o, pitch, yaw, roll) local a = o.header.gfx.angle a.x, a.y, a.z = pitch, yaw, roll end
function obj_set_move_angle(o, pitch, yaw, roll) o.oMoveAnglePitch, o.oMoveAngleYaw, o.oMoveAngleRoll = pitch, yaw, roll end
function obj_set_face_angle(o, pitch, yaw, roll) o.oFaceAnglePitch, o.oFaceAngleYaw, o.oFaceAngleRoll = pitch, yaw, roll end
function obj_set_hitbox_radius_and_height(o, radius, height) o.hitboxRadius, o.hitboxHeight = radius, height end
function obj_set_hurtbox_radius_and_height(o, radius, height) o.hurtboxRadius, o.hurtboxHeight = radius, height end
function obj_is_coin(o) return o.oInteractType == INTERACT_COIN end
function get_mario_state_from_object(o)
    for i = 0, MAX_PLAYERS - 1 do
        if gMarioStates[i].marioObj == o then return gMarioStates[i] end
    end
    return nil
end
function is_player_in_local_area(m) return is_player_active(m) end
function network_player_from_global_index(index) return gNetworkPlayers[index] end
function course_is_main_course(course) return course >= 1 and course <= 15 end
function mario_is_crouching(m)
    local a = m.action
    return a == ACT_START_CROUCHING or a == ACT_CROUCHING or a == ACT_STOP_CROUCHING or a == ACT_START_CRAWLING
        or a == ACT_CRAWLING or a == ACT_STOP_CRAWLING or a == ACT_CROUCH_SLIDE
end
)lua";

    void register_functions(lua_State* L) {
        static const luaL_Reg functions[] = {
            { "hook_event", l_hook_event },
            { "define_custom_obj_fields", l_define_custom_obj_fields },
            { "djui_chat_message_create", l_chat_message },
            { "djui_popup_create", l_popup },
            { "log_to_console", l_log },
            { "print", l_print },
            { "network_is_server", l_network_is_server },
            { "network_send", l_network_send },
            { "network_send_to", l_network_send_to },
            { "network_is_moderator", l_true },
            { "network_local_index_from_global", l_same_index },
            { "network_global_index_from_local", l_same_index },
            { "network_player_connected_count", l_connected_count },
            { "is_game_paused", l_is_game_paused },
            { "get_global_timer", l_get_global_timer },
            { "get_time", l_get_time },
            { "get_current_save_file_num", l_get_current_save_file_num },
            { "sins", l_sins },
            { "coss", l_coss },
            { "is_player_active", l_is_player_active },
            { "nearest_mario_state_to_object", l_local_mario },
            { "nearest_player_to_object", l_local_mario },
            { "djui_hud_get_screen_width", l_screen_width },
            { "djui_hud_get_screen_height", l_screen_height },
            { "djui_hud_measure_text", l_measure_text },
            { "djui_hud_print_text", l_print_text },
            { "djui_hud_print_text_interpolated", l_print_text_interpolated },
            { "djui_hud_print_outlined_text", l_print_outlined_text },
            { "djui_hud_render_rect", l_render_rect },
            { "djui_hud_render_rect_interpolated", l_render_rect_interpolated },
            { "djui_hud_render_texture", l_render_texture },
            { "djui_hud_render_texture_interpolated", l_render_texture_interpolated },
            { "djui_hud_world_pos_to_screen_pos", l_world_to_screen },
            { "djui_hud_set_resolution", l_set_resolution },
            { "djui_hud_get_resolution", l_get_resolution },
            { "djui_hud_set_font", l_set_font },
            { "djui_hud_get_font", l_get_font },
            { "djui_hud_set_color", l_set_color },
            { "djui_hud_set_adjusted_color", l_set_color },
            { "djui_hud_get_color", l_get_color },
            { "djui_hud_reset_color", l_reset_color },
            { "djui_hud_set_rotation", l_nothing },
            { "djui_hud_set_text_alignment", l_set_text_alignment },
            { "_b3313_call_reported", l_call_reported },
            { "_b3313_sync_get", l_sync_get },
            { "_b3313_sync_set", l_sync_set },
            { "_b3313_sync_keys", l_sync_keys },
            { "_b3313_sync_hook_key", l_sync_hook_key },
            { "djui_hud_set_rotation_interpolated", l_nothing },
            { "djui_hud_is_pause_menu_created", l_false },
            { "network_player_set_description", l_nothing },
            { "hud_hide", l_hud_hide },
            { "hud_show", l_hud_show },
            { "hud_is_hidden", l_hud_is_hidden },
            { "get_dialog_id", l_get_dialog_id },
            { "get_current_fov", l_get_current_fov },
            { "get_current_object", l_get_current_object },
            { "get_network_area_timer", l_get_global_timer },
            { "hook_chat_command", l_hook_chat_command },
            { "mod_storage_save", l_storage_save },
            { "mod_storage_save_number", l_storage_save },
            { "mod_storage_save_bool", l_storage_save },
            { "mod_storage_load", l_storage_load },
            { "mod_storage_load_number", l_storage_load_number },
            { "mod_storage_load_bool", l_storage_load_bool },
            { "mod_storage_exists", l_storage_exists },
            { "mod_storage_remove", l_storage_remove },
            { "mod_storage_clear", l_storage_clear },
            { "hook_behavior", l_hook_behavior },
            { "hook_mario_action", l_hook_mario_action },
            { "allocate_mario_action", l_allocate_mario_action },
            { "obj_get_first", l_obj_get_first },
            { "obj_get_next", l_obj_get_next },
            { "obj_get_first_with_behavior_id", l_obj_get_first_with_behavior_id },
            { "obj_get_next_with_same_behavior_id", l_obj_get_next_with_same_behavior_id },
            { "obj_has_behavior_id", l_obj_has_behavior_id },
            { "obj_count_objects_with_behavior_id", l_obj_count_objects_with_behavior_id },
            { "obj_get_nearest_object_with_behavior_id", l_obj_get_nearest_object_with_behavior_id },
            { "get_id_from_behavior", l_get_id_from_behavior },
            { "get_behavior_from_id", l_get_behavior_from_id },
            { "obj_set_model_extended", l_obj_set_model_extended },
            { "spawn_non_sync_object", l_spawn_object },
            { "spawn_sync_object", l_spawn_object },
            { "smlua_text_utils_get_language", l_get_language },
            { "get_date_and_time", l_get_date_and_time },
            { "hud_get_value", l_hud_get_value },
            { "hud_set_value", l_hud_set_value },
            { "warp_to_level", l_warp_to_level },
            { "warp_to_warpnode", l_warp_to_warpnode },
            { "warp_restart_level", l_warp_restart_level },
            { "warp_to_start_level", l_warp_to_start_level },
            { "get_active_mod", l_get_active_mod },
            { "get_mod_files", l_get_mod_files },
            { nullptr, nullptr },
        };
        lua_pushglobaltable(L);
        luaL_setfuncs(L, functions, 0);
        // What a mod may call and nothing here acts on yet: registering is taken, and said once.
        for (const char* name : { "network_init_object", "network_send_object",
                                  "audio_sample_play", "audio_stream_play", "rom_hack_cam_set_collisions",
                                  "camera_set_use_course_specific_settings" }) {
            lua_pushstring(L, name);
            lua_pushcclosure(L, l_not_yet, 1);
            lua_setfield(L, -2, name);
        }
        // The four that change a mod menu's element, each of which knows which it is.
        lua_Integer which = 0;
        for (const char* name : { "update_mod_menu_element_name", "update_mod_menu_element_checkbox",
                                  "update_mod_menu_element_slider", "update_mod_menu_element_inputbox" }) {
            lua_pushinteger(L, which++);
            lua_pushcclosure(L, l_update_mod_menu, 1);
            lua_setfield(L, -2, name);
        }
        // sm64coopdx takes these from a mod: code read from text, and the collector's controls.
        for (const char* name : { "load", "loadfile", "loadstring", "dofile", "collectgarbage" }) {
            lua_pushnil(L);
            lua_setfield(L, -2, name);
        }
        lua_newtable(L);
        lua_pushcfunction(L, global_index);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        lua_pop(L, 1);
    }
