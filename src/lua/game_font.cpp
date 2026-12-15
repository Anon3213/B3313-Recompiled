// The game's dialog font (game_font.h): read out of the player's ROM, with hand-drawn glyphs for what it lacks.

#include "game_font.h"

#include <array>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <vector>

namespace a2ae_lua::game_font {
    namespace {
        constexpr size_t least_rom_size = 8u * 1024 * 1024;
        constexpr size_t segment_2_rom = 0x108A40;      // where the MIO0 packed segment 2 begins
        constexpr size_t font_table_in_segment = 0x77E8; // main_font_lut: 256 pointers to glyph pictures
        constexpr size_t widths_rom = 0xEC370;           // gDialogCharWidths: 256 bytes
        // Far above the real one, so that a damaged header cannot ask for gigabytes.
        constexpr size_t most_segment_size = 4u * 1024 * 1024;
        constexpr int texture_width = 16;
        constexpr int texture_height = 8;
        constexpr size_t texture_bytes = texture_width * texture_height / 2;

        constexpr int first_char = 32;
        constexpr int last_char = 126;

        std::array<Glyph, last_char - first_char + 1> glyphs;
        // The file select's hand, open and closed, which the ROM holds unpacked.
        constexpr std::array<size_t, 2> hands_rom{ 0x258D80, 0x259588 };
        constexpr size_t hand_bytes = size_t(hand_side) * hand_side * 2;
        std::array<std::vector<uint16_t>, 2> hands;
        bool is_loaded = false;

        // Reads of a damaged file must never run past its end, so every read is through these.
        uint32_t be32(const std::vector<uint8_t>& data, size_t at) {
            return (uint32_t(data[at]) << 24) | (uint32_t(data[at + 1]) << 16) | (uint32_t(data[at + 2]) << 8) |
                   data[at + 3];
        }

        bool fits(const std::vector<uint8_t>& data, size_t at, size_t size) {
            return at <= data.size() && size <= data.size() - at;
        }

        // The ROM as the console reads it, whichever order the file keeps its bytes in: .z64 as is, .n64 with each
        // 32-bit word reversed, .v64 with each pair of bytes swapped.
        bool to_big_endian(std::vector<uint8_t>& rom, std::string& why) {
            if (rom.size() < 4) {
                why = "The file is too small to be a Super Mario 64 ROM.";
                return false;
            }
            if (rom[0] == 0x80 && rom[1] == 0x37) {
                return true;
            }
            if (rom[0] == 0x40 && rom[1] == 0x12) {
                for (size_t i = 0; i + 4 <= rom.size(); i += 4) {
                    std::swap(rom[i], rom[i + 3]);
                    std::swap(rom[i + 1], rom[i + 2]);
                }
                return true;
            }
            if (rom[0] == 0x37 && rom[1] == 0x80) {
                for (size_t i = 0; i + 2 <= rom.size(); i += 2) {
                    std::swap(rom[i], rom[i + 1]);
                }
                return true;
            }
            why = "The file is not a Nintendo 64 ROM (its first bytes are not one of the three known byte orders).";
            return false;
        }

        bool is_super_mario_64_us(const std::vector<uint8_t>& rom, std::string& why) {
            if (rom.size() < least_rom_size) {
                why = "The file is too small to be a Super Mario 64 ROM.";
                return false;
            }
            const char name[] = "SUPER MARIO 64";
            for (size_t i = 0; i < sizeof(name) - 1; i++) {
                if (rom[0x20 + i] != uint8_t(name[i])) {
                    why = "The file is not a Super Mario 64 ROM.";
                    return false;
                }
            }
            if (rom[0x3E] != 'E') {
                why = "The Super Mario 64 ROM is not the US version.";
                return false;
            }
            if (!fits(rom, segment_2_rom, 16) || rom[segment_2_rom] != 'M' || rom[segment_2_rom + 1] != 'I' ||
                rom[segment_2_rom + 2] != 'O' || rom[segment_2_rom + 3] != '0') {
                why = "The Super Mario 64 ROM is not the US version (or is damaged): its font's pictures are not where "
                      "they should be.";
                return false;
            }
            return true;
        }

        // MIO0: a header, a stream of layout bits (1: one byte copied from the raw stream, 0: a back reference read
        // from the compressed stream).
        bool unpack_mio0(const std::vector<uint8_t>& rom, size_t at, std::vector<uint8_t>& out, std::string& why) {
            const char* damaged = "The Super Mario 64 ROM is damaged: its font's pictures cannot be unpacked.";
            if (!fits(rom, at, 16)) {
                why = damaged;
                return false;
            }
            const size_t size = be32(rom, at + 4);
            const size_t back_refs = at + be32(rom, at + 8);
            const size_t raw = at + be32(rom, at + 12);
            if (size == 0 || size > most_segment_size) {
                why = damaged;
                return false;
            }
            size_t layout = at + 16;
            size_t back_at = back_refs;
            size_t raw_at = raw;
            uint32_t bits = 0;
            int bits_left = 0;
            out.clear();
            out.reserve(size);
            while (out.size() < size) {
                if (bits_left == 0) {
                    if (!fits(rom, layout, 4)) {
                        why = damaged;
                        return false;
                    }
                    bits = be32(rom, layout);
                    layout += 4;
                    bits_left = 32;
                }
                const bool is_raw = (bits & 0x80000000u) != 0;
                bits <<= 1;
                bits_left--;
                if (is_raw) {
                    if (!fits(rom, raw_at, 1)) {
                        why = damaged;
                        return false;
                    }
                    out.push_back(rom[raw_at++]);
                } else {
                    if (!fits(rom, back_at, 2)) {
                        why = damaged;
                        return false;
                    }
                    const uint32_t v = (uint32_t(rom[back_at]) << 8) | rom[back_at + 1];
                    back_at += 2;
                    const size_t length = (v >> 12) + 3;
                    const size_t distance = (v & 0xFFF) + 1;
                    if (distance > out.size()) {
                        why = damaged;
                        return false;
                    }
                    for (size_t i = 0; i < length && out.size() < size; i++) {
                        out.push_back(out[out.size() - distance]);
                    }
                }
            }
            return true;
        }

        // The game's character code of each ASCII character the ROM has a picture for, -1 for none. Letters and
        // digits are in runs, the rest are single codes.
        int game_code(char c) {
            if (c >= '0' && c <= '9') {
                return c - '0';
            }
            if (c >= 'A' && c <= 'Z') {
                return 0x0A + (c - 'A');
            }
            if (c >= 'a' && c <= 'z') {
                return 0x24 + (c - 'a');
            }
            switch (c) {
            case '\'': return 0x3E;
            case '.': return 0x3F;
            case ',': return 0x6F;
            case ' ': return 0x9E;
            case '-': return 0x9F;
            case '(': return 0xE1;
            case ')': return 0xE3;
            case '&': return 0xE5;
            case ':': return 0xE6;
            case '!': return 0xF2;
            case '%': return 0xF3;
            case '?': return 0xF4;
            case '"': return 0xF6;
            case '~': return 0xF7;
            default: return -1;
            }
        }

        // A hand-drawn glyph: 16 rows of 8 columns, `#` inked and `.` not. They are drawn in the ROM's own style
        // (strokes one pixel wide, leaning to the right, capitals on rows 3 to 12); '+' is here too, as the ROM's is
        // wider than its advance and its bars are doubled, which reads as another sign in running text.
        struct Hand {
            char c;
            uint8_t advance;
            const char* rows[16];
        };

        constexpr Hand hand_drawn[] = {
            { '#', 7,
              { "........",
                "........",
                "........",
                "....#.#.",
                "....#.#.",
                "..#####.",
                "...#.#..",
                "...#.#..",
                "...#.#..",
                ".#####..",
                "..#.#...",
                "..#.#...",
                "..#.#...",
                "........",
                "........",
                "........" } },
            { '$', 7,
              { "........",
                "........",
                "...#....",
                "..####..",
                ".#.#..#.",
                ".#.#....",
                "..###...",
                "...###..",
                "...#..#.",
                "...#..#.",
                "#..#..#.",
                ".#.#.#..",
                "..####..",
                "..#.....",
                "........",
                "........" } },
            { '*', 7,
              { "........",
                "........",
                "........",
                "...#....",
                ".#.#.#..",
                "..###...",
                ".#.#.#..",
                "...#....",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........" } },
            { '/', 6,
              { "........",
                "........",
                "........",
                ".....#..",
                ".....#..",
                "....#...",
                "....#...",
                "...#....",
                "...#....",
                "..#.....",
                "..#.....",
                ".#......",
                ".#......",
                "........",
                "........",
                "........" } },
            { ';', 4,
              { "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                ".##.....",
                ".##.....",
                "........",
                "........",
                "........",
                ".##.....",
                ".##.....",
                "##......",
                "#.......",
                "........" } },
            { '<', 7,
              { "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                ".....#..",
                "....#...",
                "...#....",
                "..#.....",
                "...#....",
                "....#...",
                ".....#..",
                "........",
                "........",
                "........" } },
            { '=', 7,
              { "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "..####..",
                "........",
                ".####...",
                "........",
                "........",
                "........",
                "........",
                "........" } },
            { '>', 7,
              { "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "..#.....",
                "...#....",
                "....#...",
                ".....#..",
                "....#...",
                "...#....",
                "..#.....",
                "........",
                "........",
                "........" } },
            { '@', 8,
              { "........",
                "........",
                "........",
                "..####..",
                ".#....#.",
                "#..##..#",
                "#.#..#.#",
                "#.#..#.#",
                "#.#..#.#",
                "#..###.#",
                "#.......",
                ".#....#.",
                "..####..",
                "........",
                "........",
                "........" } },
            { '[', 5,
              { "........",
                "........",
                ".###....",
                ".#......",
                ".#......",
                ".#......",
                ".#......",
                ".#......",
                ".#......",
                ".#......",
                ".#......",
                ".#......",
                ".#......",
                ".###....",
                "........",
                "........" } },
            { '\\', 6,
              { "........",
                "........",
                "........",
                ".#......",
                ".#......",
                "..#.....",
                "..#.....",
                "...#....",
                "...#....",
                "....#...",
                "....#...",
                ".....#..",
                ".....#..",
                "........",
                "........",
                "........" } },
            { ']', 5,
              { "........",
                "........",
                ".###....",
                "...#....",
                "...#....",
                "...#....",
                "...#....",
                "...#....",
                "...#....",
                "...#....",
                "...#....",
                "...#....",
                "...#....",
                ".###....",
                "........",
                "........" } },
            { '^', 6,
              { "........",
                "........",
                "........",
                "...#....",
                "..#.#...",
                ".#...#..",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........" } },
            { '_', 7,
              { "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "######..",
                "........" } },
            { '`', 4,
              { "........",
                "........",
                "........",
                ".#......",
                "..#.....",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........" } },
            { '{', 6,
              { "........",
                "........",
                "...##...",
                "..#.....",
                "..#.....",
                "..#.....",
                ".#......",
                "#.......",
                ".#......",
                "..#.....",
                "..#.....",
                "..#.....",
                "..#.....",
                "...##...",
                "........",
                "........" } },
            { '|', 4,
              { "........",
                "........",
                "...#....",
                "...#....",
                "...#....",
                "...#....",
                "..#.....",
                "..#.....",
                "..#.....",
                "..#.....",
                "..#.....",
                ".#......",
                ".#......",
                ".#......",
                ".#......",
                "........" } },
            { '}', 6,
              { "........",
                "........",
                "..##....",
                "...#....",
                "...#....",
                "...#....",
                "....#...",
                ".....#..",
                "....#...",
                "...#....",
                "...#....",
                "...#....",
                "...#....",
                "..##....",
                "........",
                "........" } },
            { '+', 7,
              { "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "........",
                "...#....",
                "...#....",
                ".#####..",
                "..#.....",
                "..#.....",
                "........",
                "........",
                "........",
                "........" } },
        };

        void draw_by_hand(Glyph& glyph, const Hand& hand) {
            glyph.advance = hand.advance;
            for (int y = 0; y < cell_height; y++) {
                for (int x = 0; x < cell_width; x++) {
                    glyph.ink[y][x] = hand.rows[y][x] == '#' ? 255 : 0;
                }
            }
        }

        // The glyph's picture is stored turned: the font's pixel at column gx, row gy is the texture's texel
        // (15 - gy, 7 - gx). A texel is 4 bits, intensity in its 3 high bits and alpha in its low one.
        void read_picture(const std::vector<uint8_t>& segment, size_t at, Glyph& glyph) {
            for (int gy = 0; gy < cell_height; gy++) {
                for (int gx = 0; gx < cell_width; gx++) {
                    const int x = texture_width - 1 - gy;
                    const int y = texture_height - 1 - gx;
                    const uint8_t byte = segment[at + size_t(y * texture_width + x) / 2];
                    const uint8_t texel = (x % 2 == 0) ? byte >> 4 : byte & 0xF;
                    glyph.ink[gy][gx] = (texel & 1) ? uint8_t((texel >> 1) * 255 / 7) : 0;
                }
            }
        }
    } // namespace

    bool load(const std::string& path, std::string& why) {
        is_loaded = false;
        // Through a UTF-8 path, so a player's folder with letters outside ASCII opens on Windows too.
        std::ifstream file(std::filesystem::u8path(path), std::ios::binary);
        if (!file) {
            why = "The Super Mario 64 ROM cannot be opened.";
            return false;
        }
        // No Nintendo 64 game is this large; a bigger file is not one, and is not read whole.
        constexpr size_t most_rom_size = 256u * 1024 * 1024;
        std::vector<uint8_t> rom;
        std::vector<char> buffer(65536);
        while (file.read(buffer.data(), std::streamsize(buffer.size())) || file.gcount() > 0) {
            rom.insert(rom.end(), buffer.begin(), buffer.begin() + file.gcount());
            if (rom.size() > most_rom_size) {
                why = "The file is too large to be a Super Mario 64 ROM.";
                return false;
            }
        }
        if (file.bad()) {
            why = "The Super Mario 64 ROM cannot be read.";
            return false;
        }
        if (!to_big_endian(rom, why) || !is_super_mario_64_us(rom, why)) {
            return false;
        }
        std::vector<uint8_t> segment;
        if (!unpack_mio0(rom, segment_2_rom, segment, why)) {
            return false;
        }
        if (!fits(rom, widths_rom, 256) || !fits(segment, font_table_in_segment, 256 * 4)) {
            why = "The Super Mario 64 ROM is damaged: its font cannot be found.";
            return false;
        }

        std::array<Glyph, last_char - first_char + 1> made{};
        for (int c = first_char; c <= last_char; c++) {
            Glyph& glyph = made[c - first_char];
            const int code = game_code(char(c));
            if (code >= 0) {
                glyph.advance = rom[widths_rom + code];
                if (c != ' ') {
                    const uint32_t pointer = be32(segment, font_table_in_segment + size_t(code) * 4);
                    const size_t at = pointer & 0xFFFFFF;
                    if (pointer >> 24 != 2 || !fits(segment, at, texture_bytes)) {
                        why = "The Super Mario 64 ROM is damaged: a letter of its font is missing.";
                        return false;
                    }
                    read_picture(segment, at, glyph);
                }
            }
        }
        for (const Hand& hand : hand_drawn) {
            draw_by_hand(made[hand.c - first_char], hand);
        }
        glyphs = made;
        for (size_t which = 0; which < hands.size(); which++) {
            hands[which].clear();
            if (fits(rom, hands_rom[which], hand_bytes)) {
                for (size_t at = hands_rom[which]; at < hands_rom[which] + hand_bytes; at += 2) {
                    hands[which].push_back(uint16_t(rom[at] << 8 | rom[at + 1]));
                }
            }
        }
        is_loaded = true;
        return true;
    }

    bool loaded() {
        return is_loaded;
    }

    const std::vector<uint16_t>& hand(bool closed) {
        return hands[closed ? 1 : 0];
    }

    const Glyph& glyph(char c) {
        const int at = (c >= first_char && c <= last_char) ? c : '?';
        return glyphs[at - first_char];
    }
} // namespace a2ae_lua::game_font
