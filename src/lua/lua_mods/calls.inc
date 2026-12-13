// Calling the game's functions.
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- Calling the game ---

    // A call of a game function from this program: the registers as they were are put back when it is over, as the game
    // code around the hook goes on with them, and what the call needs in memory (strings, vectors given as Lua tables,
    // arguments past the fourth) is put below the game's stack pointer.
    class GameCall {
    public:
        GameCall() : saved(*game_ctx), free_below(static_cast<uint32_t>(game_ctx->r29) - 0x10) {}
        GameCall(const GameCall&) = delete;
        GameCall& operator=(const GameCall&) = delete;
        ~GameCall() {
            *game_ctx = saved;
        }

        // Room in the console's memory for the length of the call.
        uint32_t allocate(uint32_t size) {
            free_below = (free_below - size) & ~7U;
            return free_below;
        }

        uint32_t string(const char* text) {
            const size_t length = std::strlen(text);
            const uint32_t at = allocate(static_cast<uint32_t>(length) + 1);
            for (size_t i = 0; i <= length; i++) {
                write_u8(at + static_cast<uint32_t>(i), static_cast<uint8_t>(text[i]));
            }
            return at;
        }

        void integer(uint32_t value) {
            add({ value, false });
        }

        void number(float value) {
            uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof bits);
            add({ bits, true });
        }

        // The console's calling convention: the first four words in $a0 to $a3 and the rest on the stack, but floats
        // that come first, at most two, in $f12 and $f14.
        void run(int32_t function) {
            constexpr size_t in_registers = 4;
            constexpr uint32_t frame = 0x40;
            recomp_context& ctx = *game_ctx;
            const uint32_t sp = (free_below - frame - 4 * static_cast<uint32_t>(used)) & ~7U;
            gpr* const registers[in_registers] = { &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7 };
            bool floats_lead = true;
            for (size_t i = 0; i < used; i++) {
                floats_lead = floats_lead && slots.at(i).is_float;
                if (floats_lead && i < 2) {
                    (i == 0 ? ctx.f12 : ctx.f14).u32l = slots.at(i).bits;
                } else if (i < in_registers) {
                    *registers[i] = reg(slots.at(i).bits);
                } else {
                    write_u32(sp + 4 * static_cast<uint32_t>(i), slots.at(i).bits);
                }
            }
            ctx.r29 = reg(sp);
            get_function(function)(game_rdram, &ctx);
            result_integer = static_cast<uint32_t>(ctx.r2);
            result_float = ctx.f0.fl;
        }

        uint32_t result_integer = 0;
        float result_float = 0;

    private:
        struct Slot {
            uint32_t bits;
            bool is_float;
        };
        recomp_context saved;
        uint32_t free_below;
        // No function of the game's takes more words than this; one past them is left out.
        static constexpr size_t most_slots = 16;
        void add(Slot slot) {
            if (used < most_slots) {
                slots.at(used++) = slot;
            }
        }
        std::array<Slot, most_slots> slots{};
        size_t used = 0;
    };

    // A vector given as a Lua table, put in memory for a call and read back after it, as sm64coopdx does: the game's
    // functions write their results into the vectors they are given.
    struct VectorArgument {
        int index;
        uint32_t address;
        Kind element;
    };

    Kind vector_element(const TypeInfo& type) {
        return type.field_count > 0 ? type.fields[0].kind : Kind::F32;
    }

    bool is_vector(const TypeInfo& type) {
        return std::strncmp(type.name, "Vec3", 4) == 0;
    }

    void vector_to_memory(lua_State* L, const VectorArgument& vector) {
        static const char* const parts[] = { "x", "y", "z" };
        const uint32_t step = size_of(vector.element, 0);
        for (uint32_t i = 0; i < 3; i++) {
            lua_getfield(L, vector.index, parts[i]);
            store_value(L, -1, vector.element, vector.address + i * step);
            lua_pop(L, 1);
        }
    }

    void vector_from_memory(lua_State* L, const VectorArgument& vector) {
        static const char* const parts[] = { "x", "y", "z" };
        const uint32_t step = size_of(vector.element, 0);
        for (uint32_t i = 0; i < 3; i++) {
            push_value(L, vector.element, 0, vector.address + i * step);
            lua_setfield(L, vector.index, parts[i]);
        }
    }

    // A vector a mod gives a game function as a Lua table is put in one of a ring of places of this program's own,
    // as sm64coopdx has for them: the game may keep its address past the call (play_sound keeps its position's).
    constexpr uint32_t vector_ring = spare_begin + 0x9000;
    constexpr uint32_t vector_ring_places = 64;
    constexpr uint32_t vector_place_size = 16;
    uint32_t vectors_placed = 0;

    // A game function called from Lua: its description and its address are the closure's.
    int call_game_function(lua_State* L) {
        const auto* function = static_cast<const FunctionInfo*>(lua_touserdata(L, lua_upvalueindex(1)));
        const auto address = static_cast<int32_t>(lua_tointeger(L, lua_upvalueindex(2)));
        if (game_ctx == nullptr) {
            return luaL_error(L, "%s was called while the game is not running", function->name);
        }
        GameCall call;
        std::array<VectorArgument, sizeof(FunctionInfo::args) / sizeof(ArgInfo)> vectors{};
        size_t vector_count = 0;
        for (int i = 0; i < function->arg_count; i++) {
            const ArgInfo& arg = function->args[i];
            const int index = i + 1;
            switch (arg.kind) {
            case Kind::F32: call.number(static_cast<float>(lua_tonumber(L, index))); break;
            case Kind::Pointer: {
                const TypeInfo& type = data::types[arg.type];
                if (lua_istable(L, index) && is_vector(type)) {
                    const VectorArgument vector{ index, vector_ring + vectors_placed++ % vector_ring_places * vector_place_size,
                                                 vector_element(type) };
                    vector_to_memory(L, vector);
                    vectors.at(vector_count++) = vector;
                    call.integer(vector.address);
                } else if (const uint32_t address = to_address(L, index); readable(address, 4)) {
                    call.integer(address);
                } else {
                    // sm64coopdx's own functions look at a nil they are given and return. The console's read
                    // through it, which stops the game, so here the function is not called at all.
                    complain(place(L) + function->name + ": argument " + std::to_string(index) + " is no " + type.name +
                             ", so the game's function was not called");
                    return 0;
                }
                break;
            }
            case Kind::Opaque:
                if (lua_istable(L, index)) {
                    // A pointer the game's headers give no type but its numbers', such as play_sound's `f32 *pos`,
                    // and a mod gives sm64coopdx's vector for: three floats, as nearly all of them are.
                    const VectorArgument vector{ index, vector_ring + vectors_placed++ % vector_ring_places * vector_place_size, Kind::F32 };
                    vector_to_memory(L, vector);
                    vectors.at(vector_count++) = vector;
                    call.integer(vector.address);
                } else {
                    call.integer(to_address(L, index));
                }
                break;
            case Kind::String: call.integer(lua_isstring(L, index) != 0 ? call.string(lua_tostring(L, index)) : 0); break;
            default: call.integer(static_cast<uint32_t>(to_integer(L, index))); break;
            }
        }
        call.run(address);
        for (size_t i = 0; i < vector_count; i++) {
            vector_from_memory(L, vectors.at(i));
        }
        // The game's vector functions (vec3f_copy and its kin) return a pointer that stands for the vector they
        // wrote, their first argument: a mod gets its table back, as sm64coopdx gives it.
        if (function->ret.kind == Kind::Opaque && vector_count > 0 && vectors.at(0).index == 1) {
            lua_pushvalue(L, 1);
            return 1;
        }
        switch (function->ret.kind) {
        case Kind::Void: return 0;
        case Kind::F32: lua_pushnumber(L, call.result_float); return 1;
        case Kind::U8:
        case Kind::Bool: lua_pushinteger(L, static_cast<uint8_t>(call.result_integer)); return 1;
        case Kind::S8: lua_pushinteger(L, static_cast<int8_t>(call.result_integer)); return 1;
        case Kind::U16: lua_pushinteger(L, static_cast<uint16_t>(call.result_integer)); return 1;
        case Kind::S16: lua_pushinteger(L, static_cast<int16_t>(call.result_integer)); return 1;
        case Kind::S32: lua_pushinteger(L, static_cast<int32_t>(call.result_integer)); return 1;
        case Kind::Pointer: push_struct(L, function->ret.type, call.result_integer); return 1;
        case Kind::String: lua_pushstring(L, read_string(call.result_integer).c_str()); return 1;
        default: lua_pushinteger(L, call.result_integer); return 1;
        }
    }

    bool callable(const FunctionInfo& function) {
        const auto wide = [](Kind kind) { return kind == Kind::U64 || kind == Kind::S64 || kind == Kind::F64 || kind == Kind::Struct; };
        return !wide(function.ret.kind) &&
               std::none_of(function.args, function.args + function.arg_count, [&](const ArgInfo& arg) { return wide(arg.kind); });
    }

    int l_unwritten(lua_State* L);
    // Marks the mod whose code is running partial: it uses `what`, which is not here (below, under Mods).
    void note_missing(lua_State* L, const std::string& what);

    // One of sm64coopdx's own names: a behavior's or a model's number, a constant of its enums, or a function of
    // its API that nothing here carries out.
    bool push_compat_name(lua_State* L, const char* name) {
        const auto by_name = [](const auto& entry, const char* wanted) { return std::strcmp(entry.name, wanted) < 0; };
        const auto find = [&](const auto& table) {
            const auto* found = std::lower_bound(std::begin(table), std::end(table), name, by_name);
            return found != std::end(table) && std::strcmp(found->name, name) == 0 ? found : nullptr;
        };
        if (const auto* behavior = find(data::compat_behaviors)) {
            lua_pushinteger(L, behavior->id);
        } else if (const auto* model = find(data::compat_models)) {
            lua_pushinteger(L, model->id);
        } else if (const auto* constant = find(data::compat_constants)) {
            lua_pushinteger(L, constant->value);
        } else if (const CompatFunction* function = find(data::compat_functions)) {
            lua_pushstring(L, name);
            lua_pushinteger(L, function->returns);
            lua_pushcclosure(L, l_unwritten, 2);
        } else {
            return false;
        }
        return true;
    }

    // A name a mod uses that Lua does not know: a game function or a constant of the generated tables, kept in the
    // globals once found.
    int global_index(lua_State* L) {
        const char* name = lua_tostring(L, 2);
        if (name == nullptr) {
            lua_pushnil(L);
            return 1;
        }
        const auto by_name = [](const auto& entry, const char* wanted) { return std::strcmp(entry.name, wanted) < 0; };
        const auto* constant = std::lower_bound(std::begin(data::int_constants), std::end(data::int_constants), name, by_name);
        if (constant != std::end(data::int_constants) && std::strcmp(constant->name, name) == 0) {
            lua_pushinteger(L, constant->value);
        } else if (const auto* number = std::lower_bound(std::begin(data::float_constants), std::end(data::float_constants), name, by_name);
                   number != std::end(data::float_constants) && std::strcmp(number->name, name) == 0) {
            lua_pushnumber(L, number->value);
        } else if (const auto* function = std::lower_bound(std::begin(data::functions), std::end(data::functions), name, by_name);
                   function != std::end(data::functions) && std::strcmp(function->name, name) == 0 && callable(*function)) {
            const int32_t address = a2ae_live::function_address(name);
            if (address == 0) {
                // The game has the function in the decompilation and B3313 rewrote it, so its name is lost.
                note_missing(L, name);
                lua_pushnil(L);
                return 1;
            }
            lua_pushlightuserdata(L, const_cast<FunctionInfo*>(function));
            lua_pushinteger(L, address);
            lua_pushcclosure(L, call_game_function, 2);
        } else if (!push_compat_name(L, name)) {
            lua_pushnil(L);
            return 1;
        }
        lua_pushvalue(L, 2);
        lua_pushvalue(L, -2);
        lua_rawset(L, 1);
        return 1;
    }

    bool call(lua_State* L, int arguments, int results, const char* what);
    std::string storage_mod(lua_State* L);
    std::filesystem::path storage_file(const std::string& mod);
    std::map<std::string, std::string> read_storage(const std::string& mod);
    int l_get_active_mod(lua_State* L);
    int l_get_mod_files(lua_State* L);
