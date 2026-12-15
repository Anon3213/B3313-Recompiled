// The menu's font (menu_font.h): an outline drawn around each glyph's ink, and the tables of a TrueType file.

#include "menu_font.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <string_view>
#include <utility>

#include "game_font.h"

namespace {
    using a2ae_lua::game_font::cell_height;
    using a2ae_lua::game_font::cell_width;
    using a2ae_lua::game_font::Glyph;

    constexpr int units_per_pixel = 128;
    constexpr int units_per_em = units_per_pixel * cell_height;
    constexpr int baseline_row = 13; // the row under the capitals
    constexpr int first_char = 32;
    constexpr int last_char = 126;
    constexpr int glyph_count = last_char - first_char + 2; // and the first, for a character the font has not

    struct Point {
        int x, y;
        bool operator==(const Point&) const = default;
    };
    using Contour = std::vector<Point>;

    // Numbers as a font file holds them, high byte first.
    struct Writer {
        std::vector<uint8_t> bytes;
        void u8(int value) { bytes.push_back(static_cast<uint8_t>(value)); }
        void u16(int value) {
            u8(value >> 8);
            u8(value);
        }
        void u32(uint32_t value) {
            u16(static_cast<int>(value >> 16));
            u16(static_cast<int>(value & 0xFFFF));
        }
        void pad() {
            while (bytes.size() % 4 != 0) {
                u8(0);
            }
        }
    };

    // The ink at a place in the glyph's pixels, between their middles as a linear filter would draw it, none outside.
    double ink_at(const Glyph& glyph, double x, double y) {
        const auto pixel = [&glyph](int column, int row) -> double {
            return column < 0 || row < 0 || column >= cell_width || row >= cell_height ? 0 : glyph.ink[row][column];
        };
        x -= 0.5;
        y -= 0.5;
        const int left = static_cast<int>(std::floor(x));
        const int top = static_cast<int>(std::floor(y));
        const double across = x - left;
        const double down = y - top;
        return (pixel(left, top) * (1 - across) + pixel(left + 1, top) * across) * (1 - down) +
               (pixel(left, top + 1) * (1 - across) + pixel(left + 1, top + 1) * across) * down;
    }

    // The lines around the ink that is at least half as dark as it can be (marching squares, on a grid finer than the
    // glyph's pixels). Each has the ink at its right as it goes, so that one around a hole turns against the one
    // around the letter, as TrueType fills them.
    std::vector<Contour> outline(const Glyph& glyph) {
        constexpr int fine = 3;                          // the grid's steps to a pixel
        constexpr int columns = (cell_width + 2) * fine; // with a pixel of nothing around, where every line closes
        constexpr int rows = (cell_height + 2) * fine;
        constexpr double half = 127.5;
        std::vector<double> ink(static_cast<size_t>(columns + 1) * (rows + 1));
        const auto at = [&ink](int x, int y) -> double& { return ink[static_cast<size_t>(y) * (columns + 1) + x]; };
        for (int y = 0; y <= rows; y++) {
            for (int x = 0; x <= columns; x++) {
                at(x, y) = ink_at(glyph, static_cast<double>(x) / fine - 1, static_cast<double>(y) / fine - 1);
            }
        }
        // A crossing is on one of the grid's edges, named by the corner it begins at and whether it goes down. Each is
        // where a line leaves one square and enters the next, so `next` joins them all into closed lines.
        using Crossing = std::pair<int, bool>;
        std::map<Crossing, Crossing> next;
        const auto corner = [](int x, int y) { return y * (columns + 1) + x; };
        for (int y = 0; y < rows; y++) {
            for (int x = 0; x < columns; x++) {
                // The square's corners clockwise from its upper left, and the edge from each to the one after it.
                const std::array<bool, 4> inked{ at(x, y) > half, at(x + 1, y) > half, at(x + 1, y + 1) > half, at(x, y + 1) > half };
                const std::array<Crossing, 4> edges{ { { corner(x, y), false }, { corner(x + 1, y), true }, { corner(x, y + 1), false }, { corner(x, y), true } } };
                const bool middle = (at(x, y) + at(x + 1, y) + at(x + 1, y + 1) + at(x, y + 1)) / 4 > half;
                for (size_t from = 0; from < 4; from++) {
                    if (!inked[from] || inked[(from + 1) % 4]) {
                        continue; // a line begins where the corners go from ink to none
                    }
                    // and ends where they go from none to ink: the nearest one back, or on if the ink runs through the
                    // square's middle from corner to corner.
                    const size_t way = middle ? 1 : 3;
                    for (size_t step = way, tried = 0; tried < 3; step += way, tried++) {
                        const size_t to = (from + step) % 4;
                        if (!inked[to] && inked[(to + 1) % 4]) {
                            next[edges[from]] = edges[to];
                            break;
                        }
                    }
                }
            }
        }
        const auto place = [&at](const Crossing& crossing) {
            const int x = crossing.first % (columns + 1);
            const int y = crossing.first / (columns + 1);
            const double a = at(x, y);
            const double b = crossing.second ? at(x, y + 1) : at(x + 1, y);
            const double along = (half - a) / (b - a);
            const double px = (x + (crossing.second ? 0 : along)) / fine - 1;
            const double py = (y + (crossing.second ? along : 0)) / fine - 1;
            return Point{ static_cast<int>(std::lround(px * units_per_pixel)), static_cast<int>(std::lround((baseline_row - py) * units_per_pixel)) };
        };
        std::vector<Contour> contours;
        while (!next.empty()) {
            Contour contour;
            for (auto step = next.begin(); step != next.end();) {
                const Point point = place(step->first);
                if (contour.empty() || contour.back() != point) {
                    contour.push_back(point);
                }
                const Crossing to = step->second;
                next.erase(step);
                step = next.find(to);
            }
            if (contour.size() > 2) {
                contours.push_back(std::move(contour));
            }
        }
        return contours;
    }

    struct Bounds {
        int left = 0, bottom = 0, right = 0, top = 0;
    };

    // A glyph as the glyf table holds it; nothing for one with no ink.
    void write_glyph(Writer& out, const std::vector<Contour>& contours, Bounds& bounds) {
        if (contours.empty()) {
            return;
        }
        bounds = { units_per_em, units_per_em, -units_per_em, -units_per_em };
        for (const Contour& contour : contours) {
            for (const Point& point : contour) {
                bounds = { std::min(bounds.left, point.x), std::min(bounds.bottom, point.y), std::max(bounds.right, point.x), std::max(bounds.top, point.y) };
            }
        }
        out.u16(static_cast<int>(contours.size()));
        out.u16(bounds.left);
        out.u16(bounds.bottom);
        out.u16(bounds.right);
        out.u16(bounds.top);
        int points = 0;
        for (const Contour& contour : contours) {
            points += static_cast<int>(contour.size());
            out.u16(points - 1);
        }
        out.u16(0); // no instructions
        for (int point = 0; point < points; point++) {
            out.u8(1); // on the line, its place told in two bytes each way
        }
        for (const bool across : { true, false }) {
            int last = 0;
            for (const Contour& contour : contours) {
                for (const Point& point : contour) {
                    const int now = across ? point.x : point.y;
                    out.u16(now - last);
                    last = now;
                }
            }
        }
        out.pad();
    }

    uint32_t checksum(const std::vector<uint8_t>& table) {
        uint32_t sum = 0;
        for (size_t at = 0; at < table.size(); at++) {
            sum += static_cast<uint32_t>(table[at]) << (24 - 8 * (at % 4));
        }
        return sum;
    }
} // namespace

std::vector<uint8_t> a2ae_lua::menu_font::make() {
    Writer glyf;
    Writer loca;
    Writer hmtx;
    Bounds all;
    int widest = 0;
    size_t most_points = 0;
    size_t most_contours = 0;
    for (int glyph_index = 0; glyph_index < glyph_count; glyph_index++) {
        const Glyph& glyph = game_font::glyph(glyph_index == 0 ? '?' : static_cast<char>(first_char + glyph_index - 1));
        const std::vector<Contour> contours = outline(glyph);
        size_t points = 0;
        for (const Contour& contour : contours) {
            points += contour.size();
        }
        most_points = std::max(most_points, points);
        most_contours = std::max(most_contours, contours.size());
        Bounds bounds;
        loca.u32(static_cast<uint32_t>(glyf.bytes.size()));
        write_glyph(glyf, contours, bounds);
        all = { std::min(all.left, bounds.left), std::min(all.bottom, bounds.bottom), std::max(all.right, bounds.right), std::max(all.top, bounds.top) };
        const int advance = glyph.advance * units_per_pixel;
        widest = std::max(widest, advance);
        hmtx.u16(advance);
        hmtx.u16(bounds.left);
    }
    loca.u32(static_cast<uint32_t>(glyf.bytes.size()));

    constexpr int ascent = baseline_row * units_per_pixel;
    constexpr int descent = ascent - units_per_em;

    Writer head;
    head.u32(0x00010000);
    head.u32(0x00010000);
    head.u32(0); // the whole file's checksum, which nothing here looks at
    head.u32(0x5F0F3CF5);
    head.u16(0);
    head.u16(units_per_em);
    for (int i = 0; i < 4; i++) {
        head.u32(0); // when it was made and changed
    }
    head.u16(all.left);
    head.u16(all.bottom);
    head.u16(all.right);
    head.u16(all.top);
    head.u16(0);
    head.u16(8); // the least size it reads at, in pixels
    head.u16(2);
    head.u16(1); // loca in four bytes each
    head.u16(0);

    Writer hhea;
    hhea.u32(0x00010000);
    hhea.u16(ascent);
    hhea.u16(descent);
    hhea.u16(0);
    hhea.u16(widest);
    hhea.u16(all.left);
    hhea.u16(0);
    hhea.u16(all.right);
    hhea.u16(1); // an upright caret
    for (int i = 0; i < 7; i++) {
        hhea.u16(0);
    }
    hhea.u16(glyph_count);

    Writer maxp;
    maxp.u32(0x00010000);
    maxp.u16(glyph_count);
    maxp.u16(static_cast<int>(most_points));
    maxp.u16(static_cast<int>(most_contours));
    maxp.u16(0);
    maxp.u16(0);
    maxp.u16(2);
    for (int i = 0; i < 8; i++) {
        maxp.u16(0);
    }

    // The characters in one stretch, and the end mark the format wants.
    Writer cmap;
    cmap.u16(0);
    cmap.u16(1);
    cmap.u16(3); // Windows, Unicode
    cmap.u16(1);
    cmap.u32(12);
    cmap.u16(4);
    cmap.u16(32);
    cmap.u16(0);
    cmap.u16(4);
    cmap.u16(4);
    cmap.u16(1);
    cmap.u16(0);
    cmap.u16(last_char);
    cmap.u16(0xFFFF);
    cmap.u16(0);
    cmap.u16(first_char);
    cmap.u16(0xFFFF);
    cmap.u16(1 - first_char);
    cmap.u16(1);
    cmap.u16(0);
    cmap.u16(0);

    Writer name;
    const std::string_view words = family;
    constexpr std::array<int, 4> names{ 1, 2, 4, 6 };
    name.u16(0);
    name.u16(static_cast<int>(names.size()));
    name.u16(static_cast<int>(6 + 12 * names.size()));
    for (const int id : names) {
        name.u16(3);
        name.u16(1);
        name.u16(0x409);
        name.u16(id);
        name.u16(static_cast<int>(words.size() * 2));
        name.u16(0);
    }
    for (const char c : words) {
        name.u16(c);
    }

    Writer post;
    post.u32(0x00030000);
    for (int i = 0; i < 7; i++) {
        post.u32(0);
    }

    const std::array<std::pair<std::string_view, Writer*>, 9> tables{ { { "cmap", &cmap }, { "glyf", &glyf }, { "head", &head }, { "hhea", &hhea },
                                                                       { "hmtx", &hmtx }, { "loca", &loca }, { "maxp", &maxp }, { "name", &name },
                                                                       { "post", &post } } };
    Writer file;
    file.u32(0x00010000);
    file.u16(static_cast<int>(tables.size()));
    file.u16(128); // 16 times the largest power of two among them, its power, and the rest
    file.u16(3);
    file.u16(static_cast<int>(tables.size()) * 16 - 128);
    size_t at = 12 + 16 * tables.size();
    for (const auto& [tag, table] : tables) {
        for (const char c : tag) {
            file.u8(c);
        }
        file.u32(checksum(table->bytes));
        file.u32(static_cast<uint32_t>(at));
        file.u32(static_cast<uint32_t>(table->bytes.size()));
        table->pad();
        at += table->bytes.size();
    }
    for (const auto& [tag, table] : tables) {
        file.bytes.insert(file.bytes.end(), table->bytes.begin(), table->bytes.end());
    }
    return file.bytes;
}
