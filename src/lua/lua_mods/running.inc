// Mods as they run: whose code is on the stack, Lua's memory and what each mod costs.
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- Mods ---

    // The mods that run, in the order they load. A mod's number here is what this layer knows it by: each function a
    // mod made is its mod's, by the chunk it was made in, and so is each block of Lua's memory made while one of its
    // functions ran. Number 0 is this layer itself (its prelude, the functions it gives in C).
    struct LoadedMod {
        modlist::Mod info;
        bool stopped = false;
    };
    std::vector<LoadedMod> loaded(1);
    std::map<std::string, size_t> loaded_by_id;

    // A mod's saved values: in lua-storage, or for a server's mod in lua-storage/server, so that it and the player's
    // own mod of the same id never read each other's.
    std::filesystem::path storage_file(const std::string& mod) {
        const auto found = loaded_by_id.find(mod);
        const bool from_server = found != loaded_by_id.end() && modlist::from_server(loaded[found->second].info);
        return (from_server ? storage_folder / "server" : storage_folder) / (mod + ".sav");
    }

    // The mod whose file a chunk's name is: a mod's file is the chunk "<the mod's id>/<the file's path in the mod>",
    // or "<its file>" for a mod of one file, and Lua begins a fault's text with it. So a fault names its mod, and no
    // path on this PC. 0 for a chunk of no mod's.
    size_t mod_of_chunk(std::string_view chunk) {
        const std::string_view first = chunk.substr(0, chunk.find_first_of("/:"));
        for (const std::string_view id : { first, first.ends_with(".lua") ? first.substr(0, first.size() - 4) : std::string_view{} }) {
            if (const auto found = loaded_by_id.find(std::string{ id }); !id.empty() && found != loaded_by_id.end()) {
                return found->second;
            }
        }
        return 0;
    }

    // The mod of the innermost function of a mod on L's stack, from `level` (0 the function running) outward, or 0:
    // the mod whose code is running, through this layer's own functions and Lua's.
    size_t innermost_mod(lua_State* L, int level) {
        lua_Debug info{};
        for (; lua_getstack(L, level, &info) != 0; level++) {
            if (lua_getinfo(L, "S", &info) != 0 && info.source[0] == '@') {
                if (const size_t mod = mod_of_chunk(info.source + 1); mod != 0) {
                    return mod;
                }
            }
        }
        return 0;
    }

    // What each mod that runs uses that is not here, in the order it was first used, as the list shows it. What a
    // mod's files are is known before it runs (choose_mods); what it calls and hooks is added as it does.
    std::vector<std::vector<std::string>> missing(1);

    void add_missing(size_t mod, const std::string& what) {
        if (mod == 0 || mod >= missing.size() || std::find(missing[mod].begin(), missing[mod].end(), what) != missing[mod].end()) {
            return;
        }
        missing[mod].push_back(what);
        overlay::set_mod_missing(loaded.at(mod).info.id, missing[mod]);
    }

    void note_missing(lua_State* L, const std::string& what) {
        add_missing(innermost_mod(L, 1), what);
    }

    // The mod a fault is of: the mod whose code was running when it was raised. The message handler of each call into
    // the mods finds it on the stack, before Lua unwinds it.
    size_t fault_mod = 0;

    int traceback(lua_State* L) {
        fault_mod = innermost_mod(L, 1);
        if (lua_isstring(L, 1) == 0) {
            // error() may be given any value: one that is no text is named by its type.
            lua_pushfstring(L, "an error that is a %s, not text", luaL_typename(L, 1));
            lua_replace(L, 1);
        }
        luaL_traceback(L, L, lua_tostring(L, 1), 1);
        return 1;
    }

    // The mod a function is: by the chunk it was made in, found once and then kept beside it.
    constexpr const char* owners_key = "b3313.owners"; // a weak table: a function to its mod's number
    size_t owner_of(lua_State* L, int index) {
        if (lua_type(L, index) != LUA_TFUNCTION) {
            return 0;
        }
        index = lua_absindex(L, index);
        lua_getfield(L, LUA_REGISTRYINDEX, owners_key);
        lua_pushvalue(L, index);
        if (lua_rawget(L, -2) == LUA_TNUMBER) {
            const auto owner = static_cast<size_t>(lua_tointeger(L, -1));
            lua_pop(L, 2);
            return owner;
        }
        lua_pop(L, 1);
        size_t owner = 0;
        lua_Debug info{};
        lua_pushvalue(L, index);
        if (lua_getinfo(L, ">S", &info) != 0 && info.source != nullptr && info.source[0] == '@') {
            owner = mod_of_chunk(info.source + 1);
        }
        lua_pushvalue(L, index);
        lua_pushinteger(L, static_cast<lua_Integer>(owner));
        lua_rawset(L, -3);
        lua_pop(L, 1);
        return owner;
    }

    // A mod's script failed: its fault goes to the log, named by its mod, once for each text, and the notice
    // sm64coopdx gives of the mod is shown each time. `what` is what the call was for (an event, a file, a command).
    void report_fault(const char* what, size_t mod, const std::string& fault) {
        if (mod == 0) {
            complain(std::string{ what } + ": " + fault, true);
            return;
        }
        const std::string& name = loaded.at(mod).info.name;
        complain(name + " (" + what + "): " + fault, true);
        overlay::fault(name);
    }

    // A mod stopped runs no more of its functions until the game starts again: not its hooks, behaviors, actions,
    // commands nor its menu's functions. The list says so, and why.
    void stop_mod(size_t mod, const std::string& why) {
        if (mod == 0 || mod >= loaded.size() || loaded[mod].stopped) {
            return;
        }
        loaded[mod].stopped = true;
        const std::string& name = loaded[mod].info.name;
        say(name + " was stopped: " + why + ". It runs again when the game starts again.", true);
        overlay::stopped(name);
        overlay::set_mod_status(loaded[mod].info.id, "stopped", "Stopped: " + why + ".");
    }

    // A mod's function that never ends would hold the game still for good, which sm64coopdx lets happen. Here Lua
    // looks at the clock every so many instructions, and once a call into the mods has run for five seconds, the
    // mod whose code was running is stopped, and with it the mod whose call it was, if another. Lua's count hook runs
    // in the thread it was set in and in the coroutines made from it, never inside a C function (the pattern matcher
    // has a check of its own for that, pattern_check) and never in a finalizer (which mods are given none of, as
    // l_setmetatable says).
    constexpr int watch_every = 1'000'000;
    constexpr std::chrono::seconds longest_call{ 5 };
    int calls_deep = 0;
    std::chrono::steady_clock::time_point call_began;
    size_t running = 0; // the mod whose function this layer called last, of the calls still running
    // Set once the time is up, until the outermost call has ended: from then every instruction raises the error, so
    // that no pcall or coroutine of a mod's own can catch it and run on.
    bool stopping = false;
    size_t ran_too_long = 0; // the mod whose code was running when the time was up

    void watch(lua_State* L, lua_Debug* info);

    bool past_time() {
        return calls_deep > 0 && (stopping || std::chrono::steady_clock::now() - call_began > longest_call);
    }

    [[noreturn]] void halt(lua_State* L, size_t culprit) {
        if (!stopping) {
            stopping = true;
            ran_too_long = culprit != 0 ? culprit : running;
        }
        // In the thread running and in the main one, which a coroutine's error returns to.
        lua_sethook(L, watch, LUA_MASKCOUNT, 1);
        lua_sethook(state, watch, LUA_MASKCOUNT, 1);
        luaL_error(L, "ran for more than five seconds, so its mod was stopped");
        std::abort(); // luaL_error does not return
    }

    // The mod of the function running at `level` of L's stack (0 the running one), or 0.
    size_t mod_at(lua_State* L, int level, lua_Debug* info) {
        if ((level >= 0 && lua_getstack(L, level, info) == 0) || lua_getinfo(L, "S", info) == 0 || info->source[0] != '@') {
            return 0;
        }
        return mod_of_chunk(info->source + 1);
    }

    void watch(lua_State* L, lua_Debug* info) {
        if (!past_time()) {
            // A coroutine that ran when the time of a call before was up goes back to being looked at seldom.
            if (lua_gethookcount(L) != watch_every) {
                lua_sethook(L, watch, LUA_MASKCOUNT, watch_every);
            }
            return;
        }
        halt(L, stopping ? 0 : mod_at(L, -1, info));
    }

    // Lua's pattern matcher calls this every so many steps (the one change to Lua, in third_party/lua's lstrlib.c),
    // where no hook can run: the mod running is the one whose function called the string function.
    void pattern_check(lua_State* L) {
        if (past_time()) {
            lua_Debug info{};
            halt(L, stopping ? 0 : mod_at(L, 1, &info));
        }
    }

    // --- Lua's memory ---

    // Lua is given its memory by this allocator, which keeps two things. Each block begins with the number of the mod
    // whose function was running when it was made, so what each mod holds is known (Luau keeps a memory category in
    // each object for the same end). And all mods together may hold at most `memory_budget`: past it, a block a
    // mod's call asks for is refused, which Lua makes a "not enough memory" fault of the call (after a full
    // collection and one more try). The budget holds only inside a mod's call: an allocation refused outside any
    // protected call would end the program.
    constexpr size_t memory_budget = size_t{ 512 } << 20;
    constexpr size_t block_head = 16; // the mod's number, in room that keeps the block aligned as malloc's are
    size_t memory_total = 0;
    std::vector<size_t> memory_held(1); // by mod number; as long as `loaded` before a mod runs
    bool memory_ran_out = false;
    size_t memory_refused_to = 0; // the mod whose call was refused a block last: a memory fault's mod

    void* allocate(void* /*unused*/, void* block, size_t old_size, size_t new_size) {
        uint8_t* const base = block != nullptr ? static_cast<uint8_t*>(block) - block_head : nullptr;
        if (block == nullptr) {
            old_size = 0; // Lua says then which kind of object it is making
        }
        auto owner = static_cast<uint32_t>(running);
        if (base != nullptr) {
            std::memcpy(&owner, base, sizeof owner);
        }
        if (new_size == 0) {
            std::free(base);
            memory_total -= old_size;
            memory_held[owner] -= old_size;
            return nullptr;
        }
        if (new_size > old_size && calls_deep > 0 && memory_total - old_size + new_size > memory_budget) {
            memory_ran_out = true;
            memory_refused_to = running;
            return nullptr;
        }
        void* moved = std::realloc(base, new_size + block_head);
        if (moved == nullptr) {
            if (new_size > old_size) {
                return nullptr;
            }
            moved = base; // a block made smaller is kept as it was: Lua takes for granted that it can be made so
        }
        std::memcpy(moved, &owner, sizeof owner);
        memory_total = memory_total - old_size + new_size;
        memory_held[owner] = memory_held[owner] - old_size + new_size;
        return static_cast<uint8_t*>(moved) + block_head;
    }

    std::string megabytes(size_t bytes) {
        return std::to_string((bytes + (size_t{ 1 } << 19)) >> 20) + " MB";
    }

    // What Lua's registry keeps of the mods: each one's globals by its id, and what each of its files gave when it
    // was run, by the chunk's name.
    constexpr const char* environments_key = "b3313.environments";
    constexpr const char* loaded_key = "b3313.loaded";
    constexpr char being_loaded = 0; // its address marks a file that is being run, or failed

    // A stopped mod's globals are emptied, so that what only they held can be collected.
    void let_go(lua_State* L, size_t mod) {
        lua_getfield(L, LUA_REGISTRYINDEX, environments_key);
        if (lua_getfield(L, -1, loaded.at(mod).info.id.c_str()) == LUA_TTABLE) {
            lua_pushnil(L);
            while (lua_next(L, -2) != 0) {
                lua_pop(L, 1);
                lua_pushvalue(L, -1);
                lua_pushnil(L);
                lua_rawset(L, -4); // a field set to nil while the table is gone through, which Lua allows
            }
        }
        lua_pop(L, 2);
    }

    // After the outermost call: the mods that ran too long are stopped; and if Lua's memory ran out and stays over
    // half the budget after a full collection, the mod holding the most is stopped and its globals let go, so that
    // the others have room again. sm64coopdx's mods hold a few megabytes: one holding hundreds is leaking. A request
    // too big to fit while little is held (a string of a gigabyte) fails its own call and stops nobody.
    void settle(size_t owner) {
        lua_State* L = state;
        if (stopping) {
            stopping = false;
            lua_sethook(L, watch, LUA_MASKCOUNT, watch_every);
            const size_t culprit = ran_too_long;
            ran_too_long = 0;
            if (culprit == 0 || culprit == owner) {
                stop_mod(owner, "a function of it ran for more than five seconds");
            } else {
                stop_mod(culprit, "a function of it ran for more than five seconds");
                stop_mod(owner, "it called a function of " + loaded.at(culprit).info.name +
                                    "'s that ran for more than five seconds");
            }
        }
        if (memory_ran_out) {
            memory_ran_out = false;
            lua_gc(L, LUA_GCCOLLECT, 0);
            if (memory_total > memory_budget / 2) {
                size_t biggest = 0;
                for (size_t mod = 1; mod < loaded.size(); mod++) {
                    if (!loaded[mod].stopped && memory_held.at(mod) > memory_held.at(biggest)) {
                        biggest = mod;
                    }
                }
                if (biggest != 0) {
                    stop_mod(biggest, "it held " + megabytes(memory_held[biggest]) + " of the " + megabytes(memory_budget) +
                                          " all mods may hold");
                    let_go(L, biggest);
                    lua_gc(L, LUA_GCCOLLECT, 0);
                }
            }
        }
    }

    // --- What each mod costs ---

    // The time each mod's functions ran, by mod number: in the frame going on, and over the frames of the second
    // going on, in all and in its slowest frame. A call charges the mod running until then up to its start, and its
    // own mod from there to its end, so that a mod's time leaves out what it called of other mods' (an event a game
    // function it called runs).
    using Clock = std::chrono::steady_clock;
    std::vector<Clock::duration> spent_this_frame(1);
    std::vector<Clock::duration> spent_this_second(1);
    std::vector<Clock::duration> slowest_this_second(1);
    Clock::time_point charged_until;
    int frames_this_second = 0;
    constexpr int frames_a_second = 30; // the game's

    // At each frame's start: the frame gone is added up, and once a second each mod's cost is shown in the list.
    void tally_frame() {
        for (size_t mod = 1; mod < loaded.size(); mod++) {
            spent_this_second[mod] += spent_this_frame[mod];
            slowest_this_second[mod] = std::max(slowest_this_second[mod], spent_this_frame[mod]);
            spent_this_frame[mod] = {};
        }
        if (++frames_this_second < frames_a_second) {
            return;
        }
        using Milliseconds = std::chrono::duration<double, std::milli>;
        for (size_t mod = 1; mod < loaded.size(); mod++) {
            overlay::set_mod_cost(loaded[mod].info.id, { Milliseconds{ spent_this_second[mod] }.count() / frames_a_second,
                                                         Milliseconds{ slowest_this_second[mod] }.count(), memory_held.at(mod) });
            spent_this_second[mod] = {};
            slowest_this_second[mod] = {};
        }
        frames_this_second = 0;
    }

    // What the call into the mods that is running was for (an event's name, a file's, a command's), which a crash is
    // told by (a2ae_lua::note_crash), and the thread the mods run on.
    const char* running_what = "";
    std::thread::id mods_thread;

    // Runs the function under the arguments on the stack's top, as lua_pcall does, and reports a fault. A function of
    // a stopped mod is not run, nor any while a call that ran too long is being ended.
    bool call(lua_State* L, int arguments, int results, const char* what) {
        const int function = lua_gettop(L) - arguments;
        const size_t owner = owner_of(L, function);
        if (stopping || loaded.at(owner).stopped) {
            lua_settop(L, function - 1);
            return false;
        }
        lua_pushcfunction(L, traceback);
        lua_insert(L, function);
        const Clock::time_point began = Clock::now();
        if (calls_deep > 0) {
            spent_this_frame.at(running) += began - charged_until;
        }
        charged_until = began;
        const size_t outer = running;
        const char* const outer_what = running_what;
        running = owner;
        running_what = what;
        if (calls_deep++ == 0) {
            call_began = began;
        }
        fault_mod = 0;
        memory_refused_to = 0;
        const int status = lua_pcall(L, arguments, results, function);
        calls_deep--;
        const Clock::time_point ended = Clock::now();
        spent_this_frame.at(owner) += ended - charged_until;
        charged_until = ended;
        running = outer;
        running_what = outer_what;
        if (status != LUA_OK) {
            const char* text = lua_tostring(L, -1);
            const std::string fault = status == LUA_ERRMEM ? "the memory all mods may hold is used up"
                                      : text != nullptr    ? text
                                                           : "a fault";
            lua_pop(L, 1);
            // The mod whose code raised it, as the message handler found it, or whose call ran out of memory (Lua
            // calls no handler then); else the mod whose function was called.
            const size_t culprit = status == LUA_ERRRUN && fault_mod != 0      ? fault_mod
                                   : status == LUA_ERRMEM && memory_refused_to != 0 ? memory_refused_to
                                                                                   : owner;
            if (!stopping) { // the stop is said once, by settle
                report_fault(what, culprit, fault);
            }
        }
        lua_remove(L, function);
        if (calls_deep == 0) {
            settle(owner);
        }
        return status == LUA_OK;
    }

    std::string utf8(const std::u8string& text) {
        return { text.begin(), text.end() };
    }

    // A mod's file as Lua names its chunk: "<the mod's id>/<its path in the mod>", or "<its file>" for a mod of one.
    std::string chunk_name(const modlist::Mod& mod, const std::string& file) {
        return mod.is_directory ? mod.id + "/" + file : file;
    }

    // Runs a file of a mod with the mod's globals, unless it was run already, and leaves on the stack what it gave:
    // true for a file that gave nothing, nil for one that failed or is being run now (a loop of requires). Each
    // mod has globals of its own, which fall back on the shared ones, as in sm64coopdx: two mods' `local`-less names
    // do not meet.
    void run_once(lua_State* L, const modlist::Mod& mod, const std::string& file, const std::string& chunk) {
        const std::string& mod_id = mod.id;
        lua_getfield(L, LUA_REGISTRYINDEX, loaded_key);
        if (lua_getfield(L, -1, chunk.c_str()) != LUA_TNIL) {
            if (lua_islightuserdata(L, -1)) {
                complain(chunk + " is asked for while it is being run, or after it failed");
                lua_pop(L, 1);
                lua_pushnil(L);
            }
            lua_remove(L, -2);
            return;
        }
        lua_pop(L, 1);
        lua_pushlightuserdata(L, const_cast<char*>(&being_loaded));
        lua_setfield(L, -2, chunk.c_str());

        const std::optional<std::string> read = modlist::read(mod, file);
        std::string source = read.value_or(std::string{});
        if (source.starts_with("\xEF\xBB\xBF")) {
            source.erase(0, 3); // a byte order mark, which Lua takes only from a file it opens itself
        }
        bool good = read.has_value();
        if (!good) {
            complain(chunk + " could not be read");
        } else if (luaL_loadbufferx(L, source.data(), source.size(), ("@" + chunk).c_str(), "t") != LUA_OK) {
            report_fault("reading its file", loaded_by_id.at(mod_id), lua_tostring(L, -1));
            lua_pop(L, 1);
            good = false;
        } else {
            lua_getfield(L, LUA_REGISTRYINDEX, environments_key);
            lua_getfield(L, -1, mod_id.c_str());
            lua_remove(L, -2);
            lua_setupvalue(L, -2, 1);
            good = call(L, 0, 1, chunk.c_str());
        }
        if (!good) {
            lua_pushnil(L);
        } else {
            if (lua_isnil(L, -1)) {
                lua_pop(L, 1);
                lua_pushboolean(L, 1);
            }
            lua_pushvalue(L, -1);
            lua_setfield(L, -3, chunk.c_str());
        }
        lua_remove(L, -2);
    }

    // require(name), a mod's own: the file of that name in the mod, with or without ".lua", from the folder of the
    // file that asks, as sm64coopdx finds it. The files in a mod's folders below its top are run only so.
    int l_require(lua_State* L) {
        const std::string id = lua_tostring(L, lua_upvalueindex(1));
        const auto loaded_as = loaded_by_id.find(id);
        if (loaded_as == loaded_by_id.end()) {
            return 0;
        }
        const modlist::Mod& mod = loaded[loaded_as->second].info;
        if (lua_isstring(L, 1) == 0) {
            complain(place(L) + "require: it takes a file's name");
            return 0;
        }
        std::string name = lua_tostring(L, 1);
        if (!name.ends_with(".lua")) {
            name += ".lua";
        }
        // The chunk that asks is "<id>/<its path in the mod>". Paths are UTF-8 in Lua, as the mods' names are.
        const auto path_of = [](const std::string& text) {
            return std::filesystem::path{ std::u8string_view{ reinterpret_cast<const char8_t*>(text.data()), text.size() } };
        };
        lua_Debug asker;
        std::filesystem::path from;
        if (lua_getstack(L, 1, &asker) != 0 && lua_getinfo(L, "S", &asker) != 0 && asker.source[0] == '@') {
            from = path_of(asker.source + 1).parent_path().lexically_relative(path_of(id));
        }
        const std::filesystem::path wanted = (from / path_of(name)).lexically_normal();
        const std::string file = utf8(wanted.generic_u8string());
        if (wanted.empty() || *wanted.begin() == ".." || wanted.is_absolute() || !modlist::has(mod, file)) {
            complain(place(L) + "require: the mod has no file " + file);
            return 0;
        }
        run_once(L, mod, file, id + "/" + file);
        return 1;
    }

    // The table of the globals every mod shares (`_G`, sealed below), in the registry.
    constexpr const char* shared_key = "b3313.shared";

    void load_mod(lua_State* L, const modlist::Mod& mod) {
        say("loading " + mod.name + " (" + mod.folder_name + ")");
        lua_pushstring(L, mod.id.c_str());
        lua_setfield(L, LUA_REGISTRYINDEX, "b3313.current_mod");

        // The mod's globals: a name it sets without `_G` is its own, and one it reads and has not set is the shared
        // one, as in sm64coopdx. It has no `_G` of its own, so `_G` is the shared table, where a mod puts what it
        // gives other mods (`_G.charSelect = …`).
        lua_newtable(L);
        lua_newtable(L);
        lua_getfield(L, LUA_REGISTRYINDEX, shared_key);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        // Its own sync tables, as each mod has in sm64coopdx.
        lua_rawgeti(L, LUA_REGISTRYINDEX, make_sync);
        lua_pushinteger(L, static_cast<lua_Integer>(loaded_by_id.at(mod.id)));
        if (lua_pcall(L, 1, 2, 0) == LUA_OK) {
            lua_setfield(L, -3, "gPlayerSyncTable");
            lua_setfield(L, -2, "gGlobalSyncTable");
        } else {
            say("the sync tables of " + mod.name + ": " + lua_tostring(L, -1), true);
            lua_pop(L, 1);
        }
        // The mod's own copies of the storage functions, which know whose file they keep.
        static const luaL_Reg storage[] = {
            { "mod_storage_save", l_storage_save },
            { "mod_storage_save_number", l_storage_save },
            { "mod_storage_save_bool", l_storage_save },
            { "mod_storage_load", l_storage_load },
            { "mod_storage_load_number", l_storage_load_number },
            { "mod_storage_load_bool", l_storage_load_bool },
            { "mod_storage_exists", l_storage_exists },
        };
        for (const luaL_Reg& entry : storage) {
            lua_pushstring(L, mod.id.c_str());
            lua_pushcclosure(L, entry.func, 1);
            lua_setfield(L, -2, entry.name);
        }
        // And of the functions that add to the mod menu, which know whose elements they add and of which kind.
        static const std::pair<const char*, overlay::Kind> menu[] = {
            { "hook_mod_menu_text", overlay::Kind::Text },         { "hook_mod_menu_button", overlay::Kind::Button },
            { "hook_mod_menu_checkbox", overlay::Kind::Checkbox }, { "hook_mod_menu_slider", overlay::Kind::Slider },
            { "hook_mod_menu_inputbox", overlay::Kind::Inputbox },
        };
        for (const auto& [function_name, kind] : menu) {
            lua_pushstring(L, mod.name.c_str());
            lua_pushinteger(L, static_cast<lua_Integer>(kind));
            lua_pushcclosure(L, l_hook_mod_menu, 2);
            lua_setfield(L, -2, function_name);
        }
        if (mod.is_directory) {
            lua_pushstring(L, mod.id.c_str());
            lua_pushcclosure(L, l_require, 1);
            lua_setfield(L, -2, "require");
        }
        lua_getfield(L, LUA_REGISTRYINDEX, environments_key);
        lua_insert(L, -2);
        lua_setfield(L, -2, mod.id.c_str());
        lua_pop(L, 1);
        // The files at the mod's top, in their order; one of them that another has required already is not run twice.
        for (const std::string& file : mod.files) {
            run_once(L, mod, file, chunk_name(mod, file));
            lua_pop(L, 1);
        }
    }
