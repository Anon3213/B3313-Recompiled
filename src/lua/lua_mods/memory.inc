// The console's memory, and the messages a mod is told by.
// Part of lua_mods.cpp's anonymous namespace: lua_mods.cpp includes each file of this folder there, in order.

    // --- The console's memory ---

    bool readable(uint32_t address, uint32_t size) {
        return (address >= ram_begin && address + size <= ram_end) ||
               (address >= spare_begin && address + size <= spare_end);
    }

    gpr reg(uint32_t address) {
        return static_cast<gpr>(static_cast<int32_t>(address));
    }

    uint32_t read_u32(uint32_t address) {
        uint8_t* rdram = game_rdram;
        return readable(address, 4) ? static_cast<uint32_t>(MEM_W(0, reg(address))) : 0;
    }

    uint16_t read_u16(uint32_t address) {
        uint8_t* rdram = game_rdram;
        return readable(address, 2) ? static_cast<uint16_t>(MEM_HU(0, reg(address))) : 0;
    }

    uint8_t read_u8(uint32_t address) {
        uint8_t* rdram = game_rdram;
        return readable(address, 1) ? static_cast<uint8_t>(MEM_BU(0, reg(address))) : 0;
    }

    void write_u32(uint32_t address, uint32_t value) {
        uint8_t* rdram = game_rdram;
        if (readable(address, 4)) {
            MEM_W(0, reg(address)) = static_cast<int32_t>(value);
        }
    }

    void write_u16(uint32_t address, uint16_t value) {
        uint8_t* rdram = game_rdram;
        if (readable(address, 2)) {
            MEM_H(0, reg(address)) = static_cast<int16_t>(value);
        }
    }

    void write_u8(uint32_t address, uint8_t value) {
        uint8_t* rdram = game_rdram;
        if (readable(address, 1)) {
            MEM_B(0, reg(address)) = static_cast<int8_t>(value);
        }
    }

    float read_f32(uint32_t address) {
        const uint32_t bits = read_u32(address);
        float value = 0;
        std::memcpy(&value, &bits, sizeof value);
        return value;
    }

    void write_f32(uint32_t address, float value) {
        uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof bits);
        write_u32(address, bits);
    }

    std::string read_string(uint32_t address) {
        std::string text;
        for (uint32_t at = address; readable(at, 1) && text.size() < 1024; at++) {
            const char c = static_cast<char>(read_u8(at));
            if (c == 0) {
                break;
            }
            text.push_back(c);
        }
        return text;
    }

    uint32_t size_of(Kind kind, uint16_t type) {
        switch (kind) {
        case Kind::U8:
        case Kind::S8:
        case Kind::Bool: return 1;
        case Kind::U16:
        case Kind::S16: return 2;
        case Kind::U64:
        case Kind::S64:
        case Kind::F64: return 8;
        case Kind::Struct: return data::types[type].size;
        default: return 4;
        }
    }

    // --- Messages ---

    // What mods print and what this layer says of them goes to the program's output, to log.txt in the mods folder (a
    // windowed program has no output a player sees), and to the log in the list over the game. A fault is a line a
    // mod's script failed with.
    std::ofstream log_file;

    void say(const std::string& line, bool is_fault = false) {
        printf("lua: %s\n", line.c_str());
        fflush(stdout);
        if (log_file.is_open()) {
            log_file << line << '\n';
            log_file.flush();
        }
        overlay::log(line, is_fault);
    }

    // What comes again and again, as a hook runs every frame, is said once.
    void complain(const std::string& what, bool is_fault = false) {
        static std::map<std::string, int> said;
        if (++said[what] == 1) {
            say(what, is_fault);
        }
    }

    // Where in a mod's file the function now running was called from, as Lua begins a fault's text: "mod/file.lua:12: ".
    std::string place(lua_State* L) {
        luaL_where(L, 1);
        std::string at = lua_tostring(L, -1);
        lua_pop(L, 1);
        return at;
    }
