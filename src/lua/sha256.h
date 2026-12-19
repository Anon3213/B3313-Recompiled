// SHA-256 (FIPS 180-4), fed in pieces: the mods' files are named by it in the mod list, and the mods' shared tables
// are compared by it across the link (lua_net.cpp).

#ifndef A2AE_LUA_SHA256_H
#define A2AE_LUA_SHA256_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace a2ae_lua {
    class Sha256 {
    public:
        Sha256();
        void add(std::string_view bytes);
        std::array<uint8_t, 32> finish();

    private:
        void block(const uint8_t* data);
        std::array<uint32_t, 8> state_;
        std::array<uint8_t, 64> buffer_{};
        size_t buffered_ = 0;
        uint64_t length_ = 0;
    };
} // namespace a2ae_lua

#endif
