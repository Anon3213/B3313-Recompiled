// What every mod shares, sealed; gActiveMods; starting after a crash.
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- What every mod shares, sealed ---

    // Lua's own functions and libraries, and the API's names, are the same for every mod, as in sm64coopdx. Unlike
    // there, no mod can replace them for the others: `_G` takes new names (what a mod gives others) and refuses the
    // built-in ones; `string`, `math`, `table`, `coroutine` and `utf8` take new functions (sm64coopdx's mods add
    // `string.split` and such, for every mod, and for methods on strings) and refuse replacing their own; the string
    // metatable is locked; and rawset, rawget and setmetatable respect all of it. A mod still replaces any of them for
    // itself alone by setting the name without `_G`, as it always could.
    constexpr const char* sealed_key = "b3313.sealed"; // a weak table: each sealed table to true

    bool is_sealed(lua_State* L, int index) {
        if (lua_type(L, index) != LUA_TTABLE) {
            return false;
        }
        index = lua_absindex(L, index);
        lua_getfield(L, LUA_REGISTRYINDEX, sealed_key);
        lua_pushvalue(L, index);
        const bool sealed = lua_rawget(L, -2) != LUA_TNIL;
        lua_pop(L, 2);
        return sealed;
    }

    void mark_sealed(lua_State* L, int index) {
        index = lua_absindex(L, index);
        lua_getfield(L, LUA_REGISTRYINDEX, sealed_key);
        lua_pushvalue(L, index);
        lua_pushboolean(L, 1);
        lua_rawset(L, -3);
        lua_pop(L, 1);
    }

    // A library's table to a mod: upvalue 1 is Lua's table, 2 its own names when sealed, 3 the library's name.
    int library_newindex(lua_State* L) {
        lua_pushvalue(L, 2);
        if (lua_rawget(L, lua_upvalueindex(2)) != LUA_TNIL) {
            return luaL_error(L, "%s.%s is the same for every mod and cannot be replaced: give yours another name",
                              lua_tostring(L, lua_upvalueindex(3)), luaL_tolstring(L, 2, nullptr));
        }
        lua_settop(L, 3);
        lua_rawset(L, lua_upvalueindex(1));
        return 0;
    }

    // pairs(t) of a sealed table: upvalue 1 is the table gone through.
    int sealed_pairs(lua_State* L) {
        lua_getglobal(L, "next");
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_pushnil(L);
        return 3;
    }

    // The names of a library as Lua opened it, kept before the prelude adds sm64coopdx's to it: only these are sealed,
    // as mods written before sm64coopdx had a helper of its own (math.clamp and the like) define their own, for every
    // mod, as they do there.
    std::string lua_names_key(const char* library) {
        return std::string{ "b3313.lua_names." } + library;
    }

    void keep_lua_names(lua_State* L, const char* library) {
        const int table = lua_gettop(L);
        lua_newtable(L);
        lua_pushnil(L);
        while (lua_next(L, table) != 0) {
            lua_pop(L, 1);
            lua_pushvalue(L, -1);
            lua_pushboolean(L, 1);
            lua_rawset(L, -4);
        }
        lua_setfield(L, LUA_REGISTRYINDEX, lua_names_key(library).c_str());
    }

    // Leaves in place of the library table at the stack's top the table mods are given for it.
    void seal_library(lua_State* L, const char* name) {
        const int library = lua_gettop(L);
        lua_newtable(L); // what mods see
        lua_newtable(L); // its metatable
        lua_pushvalue(L, library);
        lua_setfield(L, -2, "__index");
        lua_pushvalue(L, library);
        lua_getfield(L, LUA_REGISTRYINDEX, lua_names_key(name).c_str());
        lua_pushstring(L, name);
        lua_pushcclosure(L, library_newindex, 3);
        lua_setfield(L, -2, "__newindex");
        lua_pushvalue(L, library);
        lua_pushcclosure(L, sealed_pairs, 1);
        lua_setfield(L, -2, "__pairs");
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
        lua_setmetatable(L, -2);
        mark_sealed(L, -1);
        lua_replace(L, library);
    }

    // Whether a name is built in: Lua's, the API's, or one of the game's names the API reads lazily.
    bool is_built_in(lua_State* L, int key) {
        if (lua_type(L, key) != LUA_TSTRING) {
            return false;
        }
        key = lua_absindex(L, key);
        lua_pushglobaltable(L);
        lua_pushvalue(L, key);
        const bool built_in = lua_gettable(L, -2) != LUA_TNIL;
        lua_pop(L, 2);
        return built_in;
    }

    // `_G.name = value`, for a name `_G` does not have yet: a new name is given to every mod, a built-in one refused.
    int shared_newindex(lua_State* L) {
        if (is_built_in(L, 2)) {
            return luaL_error(L, "_G.%s is the same for every mod and cannot be replaced: set it without _G to change it "
                                 "for this mod alone",
                              lua_tostring(L, 2));
        }
        lua_settop(L, 3);
        lua_rawset(L, 1);
        return 0;
    }

    // pairs(_G): the names mods gave, then the built-in ones they do not hide. Lua's `next` goes on from a key in the
    // table it came from, so a key the shared table has is gone on from there, and any other from the globals.
    int shared_next(lua_State* L) {
        lua_settop(L, 2);
        lua_getfield(L, LUA_REGISTRYINDEX, shared_key);
        const int shared = lua_gettop(L);
        lua_pushglobaltable(L);
        const int globals = lua_gettop(L);
        bool in_shared = lua_isnil(L, 2);
        if (!in_shared) {
            lua_pushvalue(L, 2);
            in_shared = lua_rawget(L, shared) != LUA_TNIL;
            lua_pop(L, 1);
        }
        lua_pushvalue(L, 2);
        if (in_shared) {
            if (lua_next(L, shared) != 0) {
                return 2;
            }
            lua_pushnil(L); // the shared names are done: the built-in ones from their first
        }
        while (lua_next(L, globals) != 0) {
            lua_pushvalue(L, -2);
            if (lua_rawget(L, shared) == LUA_TNIL) {
                lua_pop(L, 1);
                return 2;
            }
            lua_pop(L, 2);
        }
        lua_pushnil(L);
        return 1;
    }

    int shared_pairs(lua_State* L) {
        lua_pushcfunction(L, shared_next);
        lua_getfield(L, LUA_REGISTRYINDEX, shared_key);
        lua_pushnil(L);
        return 3;
    }

    // Lua's rawset, rawget and setmetatable (5.3.6's lbaselib.c), with what the seal adds. Written whole rather than
    // calling Lua's own, so that a wrong argument is named as Lua names it, "bad argument #1 to 'rawset'".

    // rawset and rawget of a sealed table go through its guard.
    int l_rawset(lua_State* L) {
        luaL_checktype(L, 1, LUA_TTABLE);
        luaL_checkany(L, 2);
        luaL_checkany(L, 3);
        lua_settop(L, 3);
        if (is_sealed(L, 1)) {
            lua_settable(L, 1);
        } else {
            lua_rawset(L, 1);
        }
        return 1;
    }

    int l_rawget(lua_State* L) {
        luaL_checktype(L, 1, LUA_TTABLE);
        luaL_checkany(L, 2);
        lua_settop(L, 2);
        if (is_sealed(L, 1)) {
            lua_gettable(L, 1);
        } else {
            lua_rawget(L, 1);
        }
        return 1;
    }

    // setmetatable refuses a metatable with __gc: a finalizer runs with Lua's hooks off, so one that loops would hold
    // the game for good, and inside whichever mod's call starts a collection, which its error would be blamed on.
    // No sm64coopdx mod found uses one (2026-12-08).
    int l_setmetatable(lua_State* L) {
        const int type = lua_type(L, 2);
        luaL_checktype(L, 1, LUA_TTABLE);
        luaL_argcheck(L, type == LUA_TNIL || type == LUA_TTABLE, 2, "nil or table expected");
        if (luaL_getmetafield(L, 1, "__metatable") != LUA_TNIL) {
            return luaL_error(L, "cannot change a protected metatable");
        }
        if (type == LUA_TTABLE) {
            lua_pushliteral(L, "__gc");
            if (lua_rawget(L, 2) != LUA_TNIL) {
                return luaL_error(L, "setmetatable: a metatable with __gc is refused, as finalizers are not run here");
            }
            lua_pop(L, 1);
        }
        lua_settop(L, 2);
        lua_setmetatable(L, 1);
        return 1;
    }

    // xpcall runs the mod's message handler for every error but the one that ends a call that ran too long. That
    // error is raised inside Lua's hook (watch), and Lua runs a message handler before it catches the error, while its
    // hooks are still off: a handler that looped then would hold the game for good.
    int guarded_handler(lua_State* L) {
        if (!stopping) {
            lua_pushvalue(L, lua_upvalueindex(1));
            lua_insert(L, 1);
            lua_call(L, lua_gettop(L) - 1, 1);
        }
        return 1;
    }

    int finish_xpcall(lua_State* L, int /*status*/, lua_KContext /*unused*/) {
        return lua_gettop(L);
    }

    // Lua's own xpcall is upvalue 1.
    int l_xpcall(lua_State* L) {
        luaL_checktype(L, 2, LUA_TFUNCTION);
        lua_pushvalue(L, 2);
        lua_pushcclosure(L, guarded_handler, 1);
        lua_replace(L, 2);
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_insert(L, 1);
        // With a continuation, as a coroutine may yield inside an xpcall.
        lua_callk(L, lua_gettop(L) - 1, LUA_MULTRET, 0, finish_xpcall);
        return finish_xpcall(L, LUA_OK, 0);
    }

    void seal(lua_State* L) {
        lua_getglobal(L, LUA_STRLIBNAME);
        lua_pushnil(L);
        lua_setfield(L, -2, "dump"); // a function's bytecode, of no use where no bytecode is run
        lua_pop(L, 1);
        lua_pushliteral(L, "");
        lua_getmetatable(L, -1);
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
        lua_pop(L, 2);
        for (const char* name : { LUA_STRLIBNAME, LUA_MATHLIBNAME, LUA_TABLIBNAME, LUA_COLIBNAME, LUA_UTF8LIBNAME }) {
            lua_getglobal(L, name);
            seal_library(L, name);
            lua_setglobal(L, name);
        }
        lua_register(L, "rawset", l_rawset);
        lua_register(L, "rawget", l_rawget);
        lua_register(L, "setmetatable", l_setmetatable);
        lua_getglobal(L, "xpcall");
        lua_pushcclosure(L, l_xpcall, 1);
        lua_setglobal(L, "xpcall");
        lua_newtable(L); // `_G`: the names mods give one another
        lua_newtable(L);
        lua_pushglobaltable(L);
        lua_setfield(L, -2, "__index");
        lua_pushcfunction(L, shared_newindex);
        lua_setfield(L, -2, "__newindex");
        lua_pushcfunction(L, shared_pairs);
        lua_setfield(L, -2, "__pairs");
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
        lua_setmetatable(L, -2);
        mark_sealed(L, -1);
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, shared_key);
        lua_setglobal(L, "_G");
    }

    // --- gActiveMods ---

    // The mods that run, as sm64coopdx's `Mod` structs are to a mod: tables to read, from gActiveMods (from 0, made
    // before any mod loads, as there) and get_active_mod(), the same table for a mod in both. Its `basePath` is empty:
    // where the mods folder is on this PC is nothing a mod needs, and nothing the mods' networking may ever carry.
    constexpr const char* active_mods_key = "b3313.active_mods"; // a mod's number to its table

    int read_only_newindex(lua_State* L) {
        return luaL_error(L, "a mod's fields are read-only");
    }

    void push_mod_table(lua_State* L, size_t number) {
        const modlist::Mod& mod = loaded.at(number).info;
        lua_newtable(L); // what mods see
        lua_newtable(L); // its metatable
        lua_newtable(L); // the fields
        const auto text = [L](const char* field, const std::string& value) {
            if (!value.empty()) { // sm64coopdx's field is nil where the header has none
                lua_pushstring(L, value.c_str());
                lua_setfield(L, -2, field);
            }
        };
        const auto number_field = [L](const char* field, lua_Integer value) {
            lua_pushinteger(L, value);
            lua_setfield(L, -2, field);
        };
        const auto flag = [L](const char* field, bool value) {
            lua_pushboolean(L, static_cast<int>(value));
            lua_setfield(L, -2, field);
        };
        text("name", mod.header_name);
        text("incompatible", mod.incompatible);
        text("category", mod.category);
        text("description", mod.header_description);
        text("relativePath", mod.folder_name);
        lua_pushliteral(L, "");
        lua_setfield(L, -2, "basePath");
        number_field("index", static_cast<lua_Integer>(number - 1));
        number_field("fileCount", static_cast<lua_Integer>(mod.all_files.size()));
        number_field("fileCapacity", static_cast<lua_Integer>(mod.all_files.size()));
        number_field("size", static_cast<lua_Integer>(mod.size));
        number_field("customBehaviorIndex", 0);
        flag("isDirectory", mod.is_directory);
        flag("enabled", true);
        flag("selectable", true);
        flag("renderBehindHud", false);
        flag("pausable", mod.pausable);
        flag("ignoreScriptWarnings", mod.ignore_script_warnings);
        lua_pushvalue(L, -1);
        lua_setfield(L, -3, "__index");
        lua_pushcclosure(L, sealed_pairs, 1);
        lua_setfield(L, -2, "__pairs");
        lua_pushcfunction(L, read_only_newindex);
        lua_setfield(L, -2, "__newindex");
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "__metatable");
        lua_setmetatable(L, -2);
        mark_sealed(L, -1);
    }

    void make_active_mods(lua_State* L) {
        lua_newtable(L); // gActiveMods
        lua_newtable(L); // by number
        for (size_t number = 1; number < loaded.size(); number++) {
            push_mod_table(L, number);
            lua_pushvalue(L, -1);
            lua_rawseti(L, -3, static_cast<lua_Integer>(number));
            lua_rawseti(L, -3, static_cast<lua_Integer>(number - 1));
        }
        lua_setfield(L, LUA_REGISTRYINDEX, active_mods_key);
        lua_setglobal(L, "gActiveMods");
    }

    void push_active_mod(lua_State* L, size_t number) {
        lua_getfield(L, LUA_REGISTRYINDEX, active_mods_key);
        lua_rawgeti(L, -1, static_cast<lua_Integer>(number));
        lua_remove(L, -2);
    }

    // get_active_mod(): the mod whose function this layer is running (its file, while it loads), as sm64coopdx's is
    // the mod whose hook it runs.
    int l_get_active_mod(lua_State* L) {
        push_active_mod(L, running);
        return 1;
    }

    // get_mod_files(mod, folder): the mod's files under the folder, or all of them, from 1, by their paths in the mod.
    int l_get_mod_files(lua_State* L) {
        lua_newtable(L);
        lua_getfield(L, 1, "index");
        const lua_Integer index = lua_isinteger(L, -1) != 0 ? lua_tointeger(L, -1) : -1;
        lua_pop(L, 1);
        if (index < 0 || static_cast<size_t>(index) + 1 >= loaded.size()) {
            return 1;
        }
        const size_t number = static_cast<size_t>(index) + 1;
        push_active_mod(L, number);
        const bool is_that_mod = lua_rawequal(L, -1, 1) != 0;
        lua_pop(L, 1);
        if (!is_that_mod) {
            return 1;
        }
        std::string folder = lua_isstring(L, 2) != 0 ? lua_tostring(L, 2) : "";
        std::replace(folder.begin(), folder.end(), '\\', '/');
        if (!folder.empty() && folder.back() != '/') {
            folder += '/';
        }
        lua_Integer at = 1;
        for (const std::string& file : loaded[number].info.all_files) {
            if (file.starts_with(folder)) {
                lua_pushstring(L, file.c_str());
                lua_rawseti(L, -2, at++);
            }
        }
        return 1;
    }

    // --- Starting after a crash ---

    // A mod can stop the whole game (a pointer it wrote that the game then follows to nowhere), and one that does so
    // as the game starts would stop it at every start. So, as Don't Starve Together has it: while mods run, a mark is
    // in the mods folder, taken away once the game has played a minute with them, or when it closes. A start that
    // finds it runs no mod that time, says so, and takes it away, so that the start after runs them again. A crash
    // while a mod's function runs leaves the mark however late it comes, with what ran (a2ae_lua::note_crash).
    constexpr const char* mark_name = "game-running.txt";
    constexpr std::chrono::seconds mark_kept{ 60 };
    std::filesystem::path mark_path;   // the mark's, while mods run
    bool mark_there = false;
    Clock::time_point mods_began;

    void take_mark_away() {
        if (mark_there) {
            mark_there = false;
            std::error_code error;
            std::filesystem::remove(mark_path, error);
        }
    }

    // What the mark a start found says: the game before stopped with mods running, and, if it was in a mod's
    // function, which and what it ran.
    struct Stopped {
        bool before = false;
        std::string mod_id;
        std::string mod_name;
        std::string what;
    };

    Stopped read_mark(const std::filesystem::path& path) {
        Stopped stopped;
        std::error_code error;
        if (!std::filesystem::exists(path, error)) {
            return stopped;
        }
        stopped.before = true;
        {
            std::ifstream file{ path };
            for (std::string line; std::getline(file, line);) {
                for (auto [key, value] : { std::pair{ "mod: ", &stopped.mod_id }, std::pair{ "name: ", &stopped.mod_name },
                                           std::pair{ "ran: ", &stopped.what } }) {
                    if (line.starts_with(key)) {
                        *value = line.substr(std::strlen(key));
                    }
                }
            }
        } // closed, as Windows removes no file that is open
        if (!std::filesystem::remove(path, error)) {
            say("could not take away " + std::string{ mark_name } + " in the mods folder: the next start runs no mod either", true);
        }
        return stopped;
    }

    // When the game before stopped, as the chat and the list say it: " while <mod> ran <what>", or what the mark
    // says by being there.
    std::string when_it_stopped(const Stopped& stopped) {
        return stopped.mod_name.empty() ? " within a minute of starting with mods"
                                        : " while " + stopped.mod_name + " ran " + stopped.what;
    }

    void leave_mark() {
        std::ofstream file{ mark_path, std::ios::trunc };
        file << "B3313 Recompiled is running with mods. If the game stops before it takes this file away, the next "
                "start runs without them.\n";
        mark_there = file.good();
        mods_began = Clock::now();
        static const bool at_exit = std::atexit(take_mark_away) == 0;
        (void)at_exit;
    }
