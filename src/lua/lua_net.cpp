// The mods' sync tables and the link to the session (lua_net.h). The bridge at the other end of the link does all the
// network needs: it says this game's list of mods to the server until answered, sends each item of a mod's lane again
// until the server has taken it, and keeps within the server's limits. This game sends each message once, in order,
// keeps no more of a lane untaken than lane_bytes_most (b3313_link.h), and says how far it applied a mod after each
// of the server's changes to it.

#include "lua_net.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <optional>
#include <set>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX // else windows.h makes std::min and std::max macros
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace a2ae_lua::net {
    bool operator==(const Value& a, const Value& b) {
        if (a.kind != b.kind) {
            return false;
        }
        switch (a.kind) {
        case ValueKind::Integer: return a.integer == b.integer;
        // By its bits, as the protocol compares floats: a NaN is itself, and 0.0 is not -0.0.
        case ValueKind::Float: return std::memcmp(&a.number, &b.number, sizeof a.number) == 0;
        case ValueKind::Text: return a.text == b.text;
        default: return true;
        }
    }

    // Integers before text, as the protocol orders keys.
    bool operator<(const Key& a, const Key& b) {
        if (a.is_text != b.is_text) {
            return !a.is_text;
        }
        return a.is_text ? a.text < b.text : a.integer < b.integer;
    }

    bool operator==(const Key& a, const Key& b) {
        return a.is_text == b.is_text && (a.is_text ? a.text == b.text : a.integer == b.integer);
    }
} // namespace a2ae_lua::net

namespace {
    using namespace a2ae_lua::net;

    // Every number the link and the mod messages agree on is B3313 Extended Multiplayer's, from b3313_link.h
    // (through lua_net.h): a frame past frame_most is not the bridge's, and a write past table_bytes_most is refused
    // here, where the mod hears why, as the server would pass it over in silence.

    // The most read from the link in one frame, so that much sent at once cannot hold the game up.
    constexpr size_t read_per_turn = 256 * 1024;

    // --- Players ---

    // sm64coopdx numbers the other players from 1 by the slots the bridge puts them in (bridge/src/client.rs's
    // slot_for): slot i - 1 shows the i-th, and the slots skip this game's own number. Alone, this game is player 0,
    // so a player's number is their index.
    uint8_t player_of(uint8_t me, int index) {
        if (index == 0) {
            return me;
        }
        const int slot = index - 1;
        return static_cast<uint8_t>(slot < me ? slot : slot + 1);
    }

    int index_of(uint8_t me, uint8_t player) {
        if (player == me) {
            return 0;
        }
        return (player < me ? player : player - 1) + 1;
    }

    // --- Tables ---

    // Every field of a mod's tables by its table (a player's number, or `nobody` for the global table) and path, so
    // that what lies under a field follows it. The global table, once the session gave it, has an entry of its own
    // with no path.
    using Place = std::pair<uint8_t, Path>;
    using Tables = std::map<Place, Value>;

    // What an entry costs a mod's room, as the server counts it (entry_size there): its keys, its value and 16.
    size_t entry_size(const Path& path, const Value& value) {
        size_t size = 16 + (value.kind == ValueKind::Text ? value.text.size() : 8);
        for (const Key& key : path) {
            size += key.is_text ? key.text.size() : 8;
        }
        return size;
    }

    size_t bytes_of(const Tables& tables) {
        size_t bytes = 0;
        for (const auto& [place, value] : tables) {
            bytes += entry_size(place.second, value);
        }
        return bytes;
    }

    bool starts_with(const Path& path, const Path& prefix) {
        return path.size() >= prefix.size() && std::equal(prefix.begin(), prefix.end(), path.begin());
    }

    // The entries at `path` of `table` and under it.
    template <typename Visit> void each_under(Tables& tables, uint8_t table, const Path& path, Visit visit) {
        for (auto at = tables.lower_bound({ table, path }); at != tables.end() && at->first.first == table &&
                                                          starts_with(at->first.second, path);) {
            at = visit(at);
        }
    }

    void remove_under(Tables& tables, uint8_t table, const Path& path) {
        each_under(tables, table, path, [&](Tables::iterator at) { return tables.erase(at); });
    }

    // A field written, in place of all that was under it; a nil leaves nothing.
    void put(Tables& tables, uint8_t table, const Path& path, const Value& value) {
        remove_under(tables, table, path);
        if (value.kind != ValueKind::Nil) {
            tables.emplace(Place{ table, path }, value);
        }
    }

    const Value* find(const Tables& tables, uint8_t table, const Path& path) {
        const auto at = tables.find({ table, path });
        return at == tables.end() ? nullptr : &at->second;
    }

    bool is_table(const Tables& tables, uint8_t table, const Path& path) {
        const Value* value = find(tables, table, path);
        return value != nullptr && value->kind == ValueKind::Table;
    }

    // The tables numbered for another of this game's numbers: a player's table stays with the same index.
    Tables renumbered(const Tables& tables, uint8_t from, uint8_t to) {
        Tables out;
        for (const auto& [place, value] : tables) {
            const uint8_t table = place.first == nobody ? nobody : player_of(to, index_of(from, place.first));
            out.emplace(Place{ table, place.second }, value);
        }
        return out;
    }

    // --- Writing messages ---

    void put_u16(std::vector<uint8_t>& out, uint16_t value) {
        out.push_back(static_cast<uint8_t>(value >> 8));
        out.push_back(static_cast<uint8_t>(value));
    }

    void put_u32(std::vector<uint8_t>& out, uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) {
            out.push_back(static_cast<uint8_t>(value >> shift));
        }
    }

    void put_u64(std::vector<uint8_t>& out, uint64_t value) {
        for (int shift = 56; shift >= 0; shift -= 8) {
            out.push_back(static_cast<uint8_t>(value >> shift));
        }
    }

    void put_field(std::vector<uint8_t>& out, uint8_t table, const Path& path, const Value& value) {
        out.push_back(table);
        out.push_back(static_cast<uint8_t>(path.size()));
        for (const Key& key : path) {
            if (key.is_text) {
                out.push_back(table_key_text);
                out.push_back(static_cast<uint8_t>(key.text.size()));
                out.insert(out.end(), key.text.begin(), key.text.end());
            } else {
                out.push_back(table_key_integer);
                put_u64(out, static_cast<uint64_t>(key.integer));
            }
        }
        switch (value.kind) {
        case ValueKind::Nil: out.push_back(value_nil); break;
        case ValueKind::False: out.push_back(value_false); break;
        case ValueKind::True: out.push_back(value_true); break;
        case ValueKind::Integer:
            out.push_back(value_integer);
            put_u64(out, static_cast<uint64_t>(value.integer));
            break;
        case ValueKind::Float: {
            out.push_back(value_float);
            uint64_t bits = 0;
            std::memcpy(&bits, &value.number, sizeof bits);
            put_u64(out, bits);
            break;
        }
        case ValueKind::Text:
            out.push_back(value_text);
            put_u16(out, static_cast<uint16_t>(value.text.size()));
            out.insert(out.end(), value.text.begin(), value.text.end());
            break;
        case ValueKind::Table: out.push_back(value_table); break;
        }
    }

    struct FieldOut {
        uint8_t table;
        Path path;
        Value value;
    };

    // How many of `fields`, from `first`, one item carries: the first however large, and then those that keep its
    // fields within items_bytes_most (protocol's fields_that_fit).
    size_t fields_that_fit(const std::vector<FieldOut>& fields, size_t first) {
        std::vector<uint8_t> scratch;
        size_t fitting = 0;
        for (size_t i = first; i < fields.size() && fitting < items_most; i++) {
            put_field(scratch, fields[i].table, fields[i].path, fields[i].value);
            if (fitting > 0 && scratch.size() > items_bytes_most) {
                break;
            }
            fitting++;
        }
        return fitting;
    }

    std::vector<uint8_t> fields_item(uint8_t kind, std::optional<uint8_t> table, const std::vector<FieldOut>& fields,
                                     size_t first, size_t count) {
        std::vector<uint8_t> body{ kind };
        if (table) {
            body.push_back(*table);
        }
        body.push_back(static_cast<uint8_t>(count));
        for (size_t i = first; i < first + count; i++) {
            put_field(body, fields[i].table, fields[i].path, fields[i].value);
        }
        return body;
    }

    // --- Reading messages ---

    struct Reader {
        const uint8_t* data;
        size_t size;
        size_t at = 0;
        bool good = true;

        bool has(size_t count) {
            good = good && size - at >= count;
            return good;
        }
        uint8_t byte() {
            return has(1) ? data[at++] : 0;
        }
        uint64_t number(int bytes) {
            uint64_t value = 0;
            if (has(static_cast<size_t>(bytes))) {
                for (int i = 0; i < bytes; i++) {
                    value = value << 8 | data[at++];
                }
            }
            return value;
        }
        std::string text(size_t length) {
            if (!has(length)) {
                return {};
            }
            std::string out(reinterpret_cast<const char*>(data + at), length);
            at += length;
            return out;
        }
        bool done() const {
            return good && at == size;
        }
    };

    bool read_field(Reader& in, uint8_t& table, Path& path, Value& value) {
        table = in.byte();
        if (table != nobody && table >= max_players) {
            return false;
        }
        const size_t keys = in.byte();
        if (keys > path_most) {
            return false;
        }
        path.clear();
        for (size_t i = 0; i < keys && in.good; i++) {
            Key key;
            switch (in.byte()) {
            case table_key_integer: key.integer = static_cast<int64_t>(in.number(8)); break;
            case table_key_text:
                key.is_text = true;
                key.text = in.text(in.byte());
                if (key.text.size() > key_most) {
                    return false;
                }
                break;
            default: return false;
            }
            path.push_back(std::move(key));
        }
        value = {};
        switch (in.byte()) {
        case value_nil: break;
        case value_false: value.kind = ValueKind::False; break;
        case value_true: value.kind = ValueKind::True; break;
        case value_integer:
            value.kind = ValueKind::Integer;
            value.integer = static_cast<int64_t>(in.number(8));
            break;
        case value_float: {
            value.kind = ValueKind::Float;
            const uint64_t bits = in.number(8);
            std::memcpy(&value.number, &bits, sizeof bits);
            break;
        }
        case value_text: {
            value.kind = ValueKind::Text;
            const size_t length = in.number(2);
            if (length > text_most) {
                return false;
            }
            value.text = in.text(length);
            break;
        }
        case value_table: value.kind = ValueKind::Table; break;
        default: return false;
        }
        return in.good && (!path.empty() || value.kind == ValueKind::Table);
    }

    // A message's entries as its payload, which the server passes on unread: their count, then each as a field of
    // the global table at a path of its one key. False, with `why`, for one that cannot be sent.
    bool put_entries(const Entries& entries, std::vector<uint8_t>& payload, std::string& why) {
        if (entries.size() > items_most) {
            why = "a message holds " + std::to_string(items_most) + " values at most";
            return false;
        }
        payload.push_back(static_cast<uint8_t>(entries.size()));
        for (const auto& [key, value] : entries) {
            if (key.is_text && key.text.size() > key_most) {
                why = "a message's key is " + std::to_string(key_most) + " bytes at most";
                return false;
            }
            if (value.kind == ValueKind::Table || value.kind == ValueKind::Nil) {
                why = "a message holds strings, numbers and booleans";
                return false;
            }
            if (value.kind == ValueKind::Text && value.text.size() > text_most) {
                why = "a message's string is " + std::to_string(text_most) + " bytes at most";
                return false;
            }
            put_field(payload, nobody, { key }, value);
        }
        if (payload.size() > payload_most) {
            why = "a message is " + std::to_string(payload_most) + " bytes at most";
            return false;
        }
        return true;
    }

    // The entries of another game's message; false for a payload this program does not write.
    bool read_entries(const std::string& payload, Entries& entries) {
        Reader in{ reinterpret_cast<const uint8_t*>(payload.data()), payload.size() };
        const size_t count = in.byte();
        for (size_t i = 0; i < count && in.good; i++) {
            uint8_t table = 0;
            Path path;
            Value value;
            if (!read_field(in, table, path, value) || table != nobody || path.size() != 1 ||
                value.kind == ValueKind::Table) {
                return false;
            }
            entries.emplace_back(std::move(path.front()), std::move(value));
        }
        return in.done();
    }

    // --- The mods ---

    // A write of the mod's own not yet in what the server sent it: `item` is the lane's item that carries it, 0 until
    // it is sent.
    struct Pending {
        uint8_t table;
        Path path;
        Value value;
        uint32_t item = 0;
    };

    // This game's share in a mod the session shares, for one round.
    struct Share {
        uint8_t number = 0;
        uint8_t round = 0;
        uint32_t applied = 0;
        uint32_t next_item = 1;
        // The last item of the game's own player's table as it joined, and the mod's number once the server had taken
        // it: the game has all the server has once it has applied that far.
        uint32_t seed_item = 0;
        std::optional<uint32_t> valid_at;
        bool valid = false;
        std::optional<uint8_t> authority;
        std::set<uint8_t> members;
        Tables confirmed; // the server's, as far as applied
        Tables shown;     // the server's with the pending writes over them, once valid
        size_t shown_bytes = 0;
        std::vector<Pending> pending;
        std::deque<std::pair<uint32_t, uint32_t>> taken; // the lane's items taken (out), and the mod's number then
        std::deque<std::vector<uint8_t>> queued;         // items numbered and not yet sent, as ModOut messages
        size_t queued_bytes = 0;
        std::deque<std::pair<uint32_t, size_t>> lane;    // items sent and not taken, and their bytes
        size_t lane_bytes = 0;
        std::vector<Entries> heard; // messages of the session's, kept until the mod has its tables
    };

    struct Mod {
        std::string name;
        std::array<uint8_t, 32> hash{};
        Tables local; // the game's own tables, numbered as alone
        size_t local_bytes = 0;
        std::optional<Share> share;
    };

    Listener* listener = nullptr;
    std::map<size_t, Mod> mods;
    std::vector<size_t> listed; // the mods of the list said, in its order
    constexpr uint16_t list_number = 1;
    bool list_said = false;
    uint8_t me = 0;
    bool told_number = false;

    void say(const std::string& line) {
        if (listener != nullptr) {
            listener->say(line);
        }
    }

    // --- The link ---

#ifdef _WIN32
    using Socket = SOCKET;
    const Socket no_socket = INVALID_SOCKET;
    void close_socket(Socket socket) {
        closesocket(socket);
    }
    bool would_block() {
        return WSAGetLastError() == WSAEWOULDBLOCK;
    }
    constexpr int send_flags = 0;
#else
    // A link the bridge closed is then an error, not a signal that stops the game.
    constexpr int send_flags = MSG_NOSIGNAL;
    using Socket = int;
    const Socket no_socket = -1;
    void close_socket(Socket socket) {
        close(socket);
    }
    bool would_block() {
        return errno == EWOULDBLOCK || errno == EAGAIN;
    }
#endif

    Socket link = no_socket;
    std::vector<uint8_t> link_in;
    std::vector<uint8_t> link_out;

    void queue_frame(const std::vector<uint8_t>& message) {
        put_u16(link_out, static_cast<uint16_t>(message.size()));
        link_out.insert(link_out.end(), message.begin(), message.end());
    }

    void leave(size_t number, Mod& mod);

    void close_link(const std::string& why) {
        if (link == no_socket) {
            return;
        }
        close_socket(link);
        link = no_socket;
        link_in.clear();
        link_out.clear();
        say("The link to the session closed (" + why + "): every mod plays alone from now on");
        if (listener != nullptr) {
            listener->chat_ended();
        }
        for (auto& [number, mod] : mods) {
            leave(number, mod);
        }
    }

    bool connect_link(const std::string& address, std::string& why) {
        const size_t colon = address.rfind(':');
        if (colon == std::string::npos) {
            why = "no port in " + address;
            return false;
        }
        const int port = std::atoi(address.substr(colon + 1).c_str());
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(static_cast<uint16_t>(port));
        if (port <= 0 || port > 0xFFFF || inet_pton(AF_INET, address.substr(0, colon).c_str(), &to.sin_addr) != 1) {
            why = "not an address: " + address;
            return false;
        }
#ifdef _WIN32
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
            why = "no sockets";
            return false;
        }
#endif
        link = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (link == no_socket) {
            why = "no socket";
            return false;
        }
        // The bridge listens before it starts the game, on this PC, so the connection is made at once or never.
        if (connect(link, reinterpret_cast<const sockaddr*>(&to), sizeof to) != 0) {
            close_socket(link);
            link = no_socket;
            why = "nothing listens at " + address;
            return false;
        }
        int on = 1;
        setsockopt(link, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof on);
#ifdef _WIN32
        u_long nonblocking = 1;
        ioctlsocket(link, FIONBIO, &nonblocking);
#else
        fcntl(link, F_SETFL, fcntl(link, F_GETFL, 0) | O_NONBLOCK);
#endif
        return true;
    }

    // Reads what is there; false once the link failed. `ended` says the bridge closed it after what was read, which is
    // still taken: a refusal comes just before the bridge closes the link.
    bool read_link(bool& ended) {
        uint8_t buffer[16 * 1024];
        for (size_t read = 0; read < read_per_turn;) {
            const auto got = recv(link, reinterpret_cast<char*>(buffer), sizeof buffer, 0);
            if (got > 0) {
                link_in.insert(link_in.end(), buffer, buffer + got);
                read += static_cast<size_t>(got);
            } else if (got == 0) {
                ended = true;
                return true;
            } else if (would_block()) {
                return true;
            } else {
                close_link("it failed");
                return false;
            }
        }
        return true;
    }

    // Why the bridge refused this game's hello, which spoke another version of the link: which program to update.
    std::string refused_why(uint8_t theirs) {
        const std::string versions = "the multiplayer program speaks version " + std::to_string(theirs) +
                                     " of the link to the game, and this game version " + std::to_string(link_version);
        return versions + (theirs > link_version ? ": update B3313 Recompiled to the release made for that program"
                                                 : ": update B3313 Extended Multiplayer");
    }

    void write_link() {
        while (!link_out.empty()) {
            const auto sent = send(link, reinterpret_cast<const char*>(link_out.data()), static_cast<int>(link_out.size()), send_flags);
            if (sent > 0) {
                link_out.erase(link_out.begin(), link_out.begin() + sent);
            } else {
                if (sent < 0 && !would_block()) {
                    close_link("it failed");
                }
                return;
            }
        }
    }

    // --- Sharing ---

    // Numbers an item of the mod's lane and queues it, as a ModOut of its own.
    uint32_t queue_item(Share& share, const std::vector<uint8_t>& body) {
        const uint32_t id = share.next_item++;
        std::vector<uint8_t> message{ kind_mod_out, share.number, share.round, 1 };
        put_u32(message, id);
        message.insert(message.end(), body.begin(), body.end());
        share.queued_bytes += message.size();
        share.queued.push_back(std::move(message));
        return id;
    }

    // A table given whole: a Seed with what fits, and Writes with the rest. The last item's number.
    uint32_t queue_seed(Share& share, uint8_t table, const std::vector<FieldOut>& fields) {
        size_t count = fields_that_fit(fields, 0);
        uint32_t last = queue_item(share, fields_item(out_seed, table, fields, 0, count));
        for (size_t first = count; first < fields.size(); first += count) {
            count = fields_that_fit(fields, first);
            last = queue_item(share, fields_item(out_writes, std::nullopt, fields, first, count));
        }
        return last;
    }

    // The fields of one table of `tables`, numbered for the session.
    std::vector<FieldOut> fields_of(const Tables& tables, uint8_t from_table, uint8_t to_table) {
        std::vector<FieldOut> fields;
        for (const auto& [place, value] : tables) {
            if (place.first == from_table && !place.second.empty()) {
                fields.push_back({ to_table, place.second, value });
            }
        }
        return fields;
    }

    bool has_room(const Share& share, size_t size) {
        return share.lane_bytes == 0 || share.lane_bytes + size <= lane_bytes_most;
    }

    // Sends the items queued that the lane has room for, in their order; whether none is left.
    bool send_queued(Share& share) {
        while (!share.queued.empty() && has_room(share, share.queued.front().size())) {
            std::vector<uint8_t>& message = share.queued.front();
            const uint32_t id = (uint32_t{ message[4] } << 24) | (uint32_t{ message[5] } << 16) |
                                (uint32_t{ message[6] } << 8) | message[7];
            share.lane.emplace_back(id, message.size());
            share.lane_bytes += message.size();
            share.queued_bytes -= message.size();
            queue_frame(message);
            share.queued.pop_front();
        }
        return share.queued.empty();
    }

    // Numbers the mod's writes not yet sent as Writes items and sends them, as far as the lane has room; or all of them,
    // queued, for a message, which must come after them. A write left waiting for room goes once, with its newest
    // value, however often it is written meanwhile.
    void number_writes(Share& share, bool all) {
        std::vector<FieldOut> fields;
        std::vector<size_t> owners; // each field's place in pending
        for (size_t i = 0; i < share.pending.size(); i++) {
            if (share.pending[i].item == 0) {
                fields.push_back({ share.pending[i].table, share.pending[i].path, share.pending[i].value });
                owners.push_back(i);
            }
        }
        for (size_t first = 0; first < fields.size();) {
            const size_t count = fields_that_fit(fields, first);
            const std::vector<uint8_t> body = fields_item(out_writes, std::nullopt, fields, first, count);
            if (!all && !has_room(share, body.size() + 8)) {
                return;
            }
            const uint32_t id = queue_item(share, body);
            for (size_t i = first; i < first + count; i++) {
                share.pending[owners[i]].item = id;
            }
            first += count;
            if (!all) {
                send_queued(share);
            }
        }
    }

    // Sends what the mod's lane has room for: the items queued, then its writes not yet sent.
    void send_lane(Share& share) {
        if (send_queued(share) && share.valid) {
            number_writes(share, false);
        }
    }

    // The server's tables with the mod's pending writes over them; a write whose table is gone is left out.
    Tables with_pending(const Share& share) {
        Tables tables = share.confirmed;
        for (const Pending& write : share.pending) {
            const bool table_there = write.path.size() > 1
                                         ? is_table(tables, write.table, Path(write.path.begin(), write.path.end() - 1))
                                         : write.table == nobody || write.table == me || share.members.count(write.table) != 0;
            if (table_there) {
                put(tables, write.table, write.path, write.value);
            }
        }
        return tables;
    }

    struct Change {
        int which;
        Path path;
        Value old;
        Value now;
    };

    // The fields that differ between two views of the mod's tables, both numbered for the session.
    std::vector<Change> changes(const Tables& before, const Tables& after) {
        std::vector<Change> out;
        const Value none;
        auto a = before.begin();
        auto b = after.begin();
        while (a != before.end() || b != after.end()) {
            const bool take_a = b == after.end() || (a != before.end() && a->first < b->first);
            const bool take_b = a == before.end() || (b != after.end() && b->first < a->first);
            const Place& place = take_a ? a->first : b->first;
            const Value& old = take_b ? none : a->second;
            const Value& now = take_a ? none : b->second;
            if (!place.second.empty() && !(old == now)) {
                out.push_back({ place.first == nobody ? global_table : index_of(me, place.first), place.second, old, now });
            }
            if (!take_b) {
                ++a;
            }
            if (!take_a) {
                ++b;
            }
        }
        return out;
    }

    void tell(size_t number, const std::vector<Change>& changed) {
        if (listener != nullptr) {
            for (const Change& change : changed) {
                listener->changed(number, change.which, change.path, change.old, change.now);
            }
        }
    }

    // Shows the server's tables and the pending writes anew, telling what changed.
    void refresh(size_t number, Share& share) {
        Tables now = with_pending(share);
        const std::vector<Change> changed = changes(share.shown, now);
        share.shown = std::move(now);
        share.shown_bytes = bytes_of(share.shown);
        tell(number, changed);
    }

    // Lets go of the pending writes the server has taken and the game has applied past.
    bool settle(Share& share) {
        bool dropped = false;
        while (!share.taken.empty() && share.taken.front().second <= share.applied) {
            const uint32_t out = share.taken.front().first;
            const auto before = share.pending.size();
            std::erase_if(share.pending, [out](const Pending& write) { return write.item != 0 && write.item <= out; });
            dropped = dropped || share.pending.size() != before;
            share.taken.pop_front();
        }
        return dropped;
    }

    // Once the game has all the server has and the global table is there, the server's tables take the place of its
    // own: what changes for the mod's players is told, and the mod is told the tables are valid.
    // Tells the mod the session's messages kept for it, once its tables are the session's: after them, so that a message
    // finds there all its sender wrote before it.
    void deliver_heard(size_t number, Share& share) {
        if (!share.valid || listener == nullptr) {
            return;
        }
        const std::vector<Entries> heard = std::move(share.heard);
        share.heard.clear();
        for (const Entries& entries : heard) {
            listener->received(number, entries);
        }
    }

    void check_valid(size_t number, Share& share, const Tables& local) {
        if (share.valid || !share.valid_at || share.applied < *share.valid_at || !is_table(share.confirmed, nobody, {})) {
            return;
        }
        Tables before;
        for (const auto& [place, value] : renumbered(local, 0, me)) {
            if (place.first == nobody || place.first == me || share.members.count(place.first) != 0) {
                before.emplace(place, value);
            }
        }
        share.valid = true;
        share.shown = with_pending(share);
        share.shown_bytes = bytes_of(share.shown);
        tell(number, changes(before, share.shown));
        if (listener != nullptr) {
            // The players already in the mod are told as connected, now that their tables are there.
            for (const uint8_t player : share.members) {
                if (player != me) {
                    listener->joined(number, index_of(me, player));
                }
            }
            listener->valid(number);
        }
        // Those heard while joining, whichever message made the tables the session's.
        deliver_heard(number, share);
    }

    void join(Mod& mod, uint8_t number, uint8_t round) {
        mod.share.emplace();
        Share& share = *mod.share;
        share.number = number;
        share.round = round;
        share.seed_item = queue_seed(share, me, fields_of(mod.local, 0, me));
    }

    // The mod plays alone: what it was shown becomes its own.
    void leave(size_t /*number*/, Mod& mod) {
        if (mod.share && mod.share->valid) {
            mod.local = renumbered(mod.share->shown, me, 0);
            mod.local_bytes = bytes_of(mod.local);
        }
        mod.share.reset();
    }

    void say_list() {
        listed.clear();
        for (const auto& [number, mod] : mods) {
            if (!mod.name.empty() && listed.size() < mods_most) {
                listed.push_back(number);
            }
        }
        list_said = true;
        for (size_t first = 0; first < listed.size(); first += mods_per_message) {
            const size_t count = std::min(mods_per_message, listed.size() - first);
            std::vector<uint8_t> message{ kind_mods_run };
            put_u16(message, list_number);
            message.push_back(static_cast<uint8_t>(first));
            message.push_back(static_cast<uint8_t>(listed.size()));
            message.push_back(static_cast<uint8_t>(count));
            for (size_t i = first; i < first + count; i++) {
                const Mod& mod = mods.at(listed[i]);
                message.push_back(static_cast<uint8_t>(mod.name.size()));
                message.insert(message.end(), mod.name.begin(), mod.name.end());
                message.insert(message.end(), mod.hash.begin(), mod.hash.end());
            }
            queue_frame(message);
        }
    }

    // The mod with that share, if the game is in it in that round.
    std::pair<size_t, Mod*> shared(uint8_t number, uint8_t round) {
        for (auto& [key, mod] : mods) {
            if (mod.share && mod.share->number == number && mod.share->round == round) {
                return { key, &mod };
            }
        }
        return { 0, nullptr };
    }

    bool hear_shares(Reader& in) {
        const uint16_t list = static_cast<uint16_t>(in.number(2));
        const size_t count = in.byte();
        std::vector<std::optional<std::pair<uint8_t, uint8_t>>> shares;
        for (size_t i = 0; i < count && in.good; i++) {
            const uint8_t number = in.byte();
            const uint8_t round = in.byte();
            shares.push_back(number == nobody ? std::nullopt : std::optional{ std::pair{ number, round } });
        }
        if (!in.done() || count > mods_most) {
            return false;
        }
        if (list != list_number) {
            return true;
        }
        for (size_t i = 0; i < listed.size(); i++) {
            Mod& mod = mods.at(listed[i]);
            const auto wanted = i < shares.size() ? shares[i] : std::nullopt;
            const bool same = wanted && mod.share && mod.share->number == wanted->first && mod.share->round == wanted->second;
            if (same) {
                continue;
            }
            leave(listed[i], mod);
            if (wanted) {
                join(mod, wanted->first, wanted->second);
            }
        }
        return true;
    }

    bool hear_taken(Reader& in) {
        const uint8_t number = in.byte();
        const uint8_t round = in.byte();
        const auto out = static_cast<uint32_t>(in.number(4));
        const auto at = static_cast<uint32_t>(in.number(4));
        if (!in.done()) {
            return false;
        }
        auto [key, mod] = shared(number, round);
        if (mod == nullptr) {
            return true;
        }
        Share& share = *mod->share;
        while (!share.lane.empty() && share.lane.front().first <= out) {
            share.lane_bytes -= share.lane.front().second;
            share.lane.pop_front();
        }
        share.taken.emplace_back(out, at);
        if (!share.valid_at && out >= share.seed_item) {
            share.valid_at = at;
        }
        if (share.valid) {
            if (settle(share)) {
                refresh(key, share);
            }
        } else {
            settle(share);
            check_valid(key, share, mod->local);
        }
        return true;
    }

    struct PlayerEvent {
        bool joined;
        int index;
    };

    // With B3313_SYNC_CHECK in the environment, each time a mod has applied more: the SHA-256 of the server's tables
    // as it holds them, "sync check: <mod> <applied> <hash>", which a test compares between games at the same number,
    // as every game at it must hold the same tables.
    void check_line(const Mod& mod, const Share& share) {
        static const bool wanted = std::getenv("B3313_SYNC_CHECK") != nullptr;
        if (!wanted) {
            return;
        }
        std::vector<uint8_t> bytes;
        for (const auto& [place, value] : share.confirmed) {
            put_field(bytes, place.first, place.second, value);
        }
        Sha256 hash;
        hash.add({ reinterpret_cast<const char*>(bytes.data()), bytes.size() });
        static constexpr char digits[] = "0123456789abcdef";
        std::string line = "sync check: " + mod.name + " " + std::to_string(share.applied) + " ";
        for (const uint8_t byte : hash.finish()) {
            line += digits[byte >> 4];
            line += digits[byte & 0xF];
        }
        say(line);
    }

    bool hear_in(Reader& in) {
        const uint8_t number = in.byte();
        const uint8_t round = in.byte();
        const auto from = static_cast<uint32_t>(in.number(4));
        const auto to = static_cast<uint32_t>(in.number(4));
        const size_t count = in.byte();
        auto [key, mod] = shared(number, round);
        Share* share = mod == nullptr ? nullptr : &*mod->share;
        const bool applies = share != nullptr && from <= share->applied && share->applied < to;
        std::vector<PlayerEvent> events;
        for (size_t i = 0; i < count && in.good; i++) {
            const auto id = static_cast<uint32_t>(in.number(4));
            const uint8_t kind = in.byte();
            const bool apply = applies && id > share->applied;
            switch (kind) {
            case in_field: {
                uint8_t table = 0;
                Path path;
                Value value;
                if (!read_field(in, table, path, value)) {
                    return false;
                }
                if (apply) {
                    put(share->confirmed, table, path, value);
                }
                break;
            }
            case in_joined:
            case in_left:
            case in_authority: {
                const uint8_t player = in.byte();
                if (player >= max_players) {
                    return false;
                }
                if (!apply) {
                    break;
                }
                if (kind == in_authority) {
                    share->authority = player;
                } else if (kind == in_joined) {
                    share->members.insert(player);
                } else {
                    share->members.erase(player);
                    remove_under(share->confirmed, player, {});
                    std::erase_if(share->pending, [player](const Pending& write) { return write.table == player; });
                }
                if (kind != in_authority && player != me && share->valid) {
                    events.push_back({ kind == in_joined, index_of(me, player) });
                }
                break;
            }
            case in_seed:
                if (apply) {
                    // The global table as the mod shows it, asked of the game that is the mod's authority.
                    const Tables& view = share->valid ? share->shown : mod->local;
                    queue_seed(*share, nobody, fields_of(view, nobody, nobody));
                }
                break;
            case in_message: {
                const uint8_t player = in.byte();
                const size_t length = in.number(2);
                if (player >= max_players || length > payload_most) {
                    return false;
                }
                const std::string payload = in.text(length);
                Entries entries;
                // Another game's message this program cannot read is passed over: it is that game's, not the link's.
                if (apply && read_entries(payload, entries)) {
                    share->heard.push_back(std::move(entries));
                }
                break;
            }
            default: return false;
            }
        }
        if (!in.done() || from >= to) {
            return false;
        }
        if (share == nullptr) {
            return true;
        }
        if (applies) {
            share->applied = to;
            check_line(*mod, *share);
        }
        // Said after every one of the round, one passed over too, as the server sends again from what it last heard.
        std::vector<uint8_t> applied{ kind_mod_applied, share->number, share->round };
        put_u32(applied, share->applied);
        queue_frame(applied);
        if (share->valid) {
            settle(*share);
            refresh(key, *share);
        } else {
            settle(*share);
            check_valid(key, *share, mod->local);
        }
        if (listener != nullptr) {
            for (const PlayerEvent& event : events) {
                event.joined ? listener->joined(key, event.index) : listener->left(key, event.index);
            }
        }
        deliver_heard(key, *share);
        return true;
    }

    // A message sent once: told to the mod if its tables are the session's, or lost, as it may be on the way.
    bool hear_cast(Reader& in) {
        const uint8_t number = in.byte();
        const uint8_t from = in.byte();
        const size_t length = in.number(2);
        if (length > payload_most) {
            return false;
        }
        const std::string payload = in.text(length);
        if (!in.done() || from >= max_players) {
            return false; // the server always says whose it is
        }
        for (auto& [key, mod] : mods) {
            Entries entries;
            if (mod.share && mod.share->number == number && mod.share->valid && listener != nullptr &&
                read_entries(payload, entries)) {
                listener->received(key, entries);
                break;
            }
        }
        return true;
    }

    // The others' Marios, each whose the server says, never this game's own.
    bool hear_marios(Reader& in) {
        const size_t count = in.byte();
        if (count > marios_most) {
            return false;
        }
        std::vector<std::pair<uint8_t, Mario>> marios;
        for (size_t i = 0; i < count && in.good; i++) {
            const uint8_t player = in.byte();
            Mario mario{};
            for (uint8_t& byte : mario) {
                byte = in.byte();
            }
            if (player >= max_players) {
                return false;
            }
            marios.emplace_back(player, mario);
        }
        if (!in.done()) {
            return false;
        }
        for (const auto& [player, mario] : marios) {
            if (player != me && listener != nullptr) {
                listener->mario(index_of(me, player), mario);
            }
        }
        return true;
    }

    // The mods' chat commands, as the bridge is told them: all of them again whenever one is added.
    struct ChatCommand {
        std::string name;
        std::string description;
    };
    std::vector<ChatCommand> chat_commands;
    size_t chat_command_names = 1; // the bytes of the frame they go in without what is said of them
    bool commands_owed = false;

    void say_commands() {
        if (!commands_owed || !told_number) {
            return;
        }
        commands_owed = false;
        std::vector<uint8_t> frame{ kind_chat_commands };
        // All of them go in one frame: the descriptions share what the names leave of it, each
        // what those before it did not use.
        size_t room = frame_most - chat_command_names;
        size_t left = chat_commands.size();
        for (const auto& [name, description] : chat_commands) {
            constexpr size_t length_most = 255; // told in a byte
            size_t length = std::min({ description.size(), room / left, length_most });
            while (length > 0 && length < description.size() && (static_cast<uint8_t>(description[length]) & 0xC0) == 0x80) {
                length--; // not cut within a letter
            }
            frame.push_back(static_cast<uint8_t>(name.size()));
            frame.insert(frame.end(), name.begin(), name.end());
            frame.push_back(static_cast<uint8_t>(length));
            frame.insert(frame.end(), description.begin(), description.begin() + static_cast<std::ptrdiff_t>(length));
            room -= length;
            left--;
        }
        queue_frame(frame);
    }

    constexpr size_t rules_most = 8; // a bit each in a byte

    // One frame of the bridge's; false for one no bridge sends, which closes the link.
    bool hear(const std::vector<uint8_t>& frame) {
        if (frame.empty()) {
            return false;
        }
        if (frame[0] == kind_session) {
            if (frame.size() != 2 || frame[1] >= max_players) {
                return false;
            }
            // Each begins anew: the mods play alone until the server shares them again.
            for (auto& [number, mod] : mods) {
                leave(number, mod);
            }
            me = frame[1];
            told_number = true;
            if (!list_said) {
                say_list();
            }
            return true;
        }
        if (!told_number) {
            return false;
        }
        Reader in{ frame.data() + 1, frame.size() - 1 };
        // The chat's frames: their text runs to the frame's end, a name is its length in a byte then its bytes.
        const auto rest = [&in] { return in.text(in.size - std::min(in.at, in.size)); };
        const auto color = [&in] { return Rgb{ in.byte(), in.byte(), in.byte() }; };
        switch (frame[0]) {
        case kind_chat_line: {
            ChatLine line;
            const uint8_t speaker = in.byte();
            line.color = color();
            line.name = in.text(in.byte());
            line.text = rest();
            if (!in.good || speaker > static_cast<uint8_t>(Speaker::Me)) {
                return false;
            }
            line.speaker = static_cast<Speaker>(speaker);
            listener->chat_line(line);
            return true;
        }
        case kind_chat_view: {
            ChatView view;
            const uint8_t flags = in.byte();
            view.lines_most = in.byte();
            view.seconds = in.byte();
            view.pages_back = static_cast<uint16_t>(in.number(2));
            view.cursor = in.byte();
            view.anchor = in.byte();
            std::string draft = rest();
            if (!in.good || view.cursor > draft.size() || view.anchor > draft.size()) {
                return false;
            }
            if ((flags & 1) != 0) {
                view.draft = std::move(draft);
            }
            view.hovering = (flags & 2) != 0;
            view.large = (flags & 4) != 0;
            listener->chat_view(view);
            return true;
        }
        case kind_notice: {
            Notice notice;
            notice.color = color();
            notice.name = in.text(in.byte());
            notice.words = rest();
            if (!in.good) {
                return false;
            }
            listener->notice(notice);
            return true;
        }
        case kind_players: {
            Players players;
            in.byte(); // once whether the others' health was shown over their names
            while (in.good && in.at < in.size) {
                Player player;
                player.slot = in.byte();
                player.role = in.byte();
                player.color = color();
                player.name = in.text(in.byte());
                player.after = in.text(in.byte());
                if (!in.good || player.role > role_most || (player.slot >= remote_slots && player.slot != own_row)) {
                    return false;
                }
                players.rows.push_back(std::move(player));
            }
            if (!in.good) {
                return false;
            }
            listener->players(players);
            return true;
        }
        case kind_menu_lists: {
            MenuLists lists;
            for (size_t left = in.byte(); left > 0 && in.good; left--) {
                Outfit outfit;
                outfit.name = in.text(in.byte());
                outfit.cap = color();
                outfit.overalls = color();
                lists.outfits.push_back(std::move(outfit));
            }
            for (size_t left = in.byte(); left > 0 && in.good; left--) {
                RuleInfo rule;
                rule.word = in.text(in.byte());
                rule.covers = in.text(in.byte());
                if (rule.word.empty() || lists.rules.size() == rules_most) {
                    return false;
                }
                lists.rules.push_back(std::move(rule));
            }
            while (in.good && in.at < in.size) {
                lists.levels.push_back(in.byte());
            }
            if (!in.good) {
                return false;
            }
            listener->menu_lists(lists);
            return true;
        }
        case kind_menu_state: {
            MenuState state;
            for (uint8_t* field : { &state.me, &state.outfit, &state.rules_off, &state.game, &state.flags, &state.chat_lines, &state.chat_seconds, &state.chat_key,
                                    &state.map_key }) {
                *field = in.byte();
            }
            while (in.good && in.at < in.size) {
                const uint8_t slot = in.byte();
                state.numbers.emplace_back(slot, in.byte());
            }
            if (!in.good) {
                return false;
            }
            listener->menu_state(state);
            return true;
        }
        case kind_chat_command: listener->chat_command(rest()); return true;
        case kind_mods_shared: return hear_shares(in);
        case kind_mod_taken: return hear_taken(in);
        case kind_mod_in: return hear_in(in);
        case kind_mod_cast: return hear_cast(in);
        case kind_marios: return hear_marios(in);
        default: return false;
        }
    }

    // The mod and the place of `which` in the tables it is shown, if it has them.
    struct View {
        Mod* mod = nullptr;
        Tables* tables = nullptr;
        uint8_t table = nobody;
    };

    View view_of(size_t number, int which) {
        const auto at = mods.find(number);
        if (at == mods.end() || which < global_table || which >= max_players) {
            return {};
        }
        Mod& mod = at->second;
        if (mod.share && mod.share->valid) {
            return { &mod, &mod.share->shown, which == global_table ? nobody : player_of(me, which) };
        }
        return { &mod, &mod.local, which == global_table ? nobody : static_cast<uint8_t>(which) };
    }
} // namespace

namespace a2ae_lua::net {
    void add_mod(size_t mod, const std::string& name, const std::array<uint8_t, 32>& hash) {
        // A name cut to the protocol's room, at a character's start.
        size_t length = std::min(name.size(), mod_name_most);
        while (length > 0 && length < name.size() && (static_cast<uint8_t>(name[length]) & 0xC0) == 0x80) {
            length--;
        }
        mods[mod] = Mod{ name.substr(0, length), hash, {}, 0, std::nullopt };
    }

    void add_chat_command(std::string_view name, std::string_view description) {
        const bool can_be_typed = !name.empty() && name.size() <= chat_command_name_most &&
                                  std::all_of(name.begin(), name.end(), [](char c) { return c > ' ' && c <= '~' && c != '/'; });
        if (!can_be_typed || chat_commands.size() == chat_commands_most) {
            return;
        }
        if (chat_command_names + 2 + name.size() > frame_most) {
            return;
        }
        chat_command_names += 2 + name.size();
        chat_commands.push_back({ std::string{ name }, std::string{ description } });
        commands_owed = true;
    }

    void say_in_session(std::string_view line) {
        if (!told_number || line.empty()) {
            return;
        }
        std::vector<uint8_t> frame{ kind_say };
        size_t length = std::min(line.size(), frame_most - 1);
        while (length > 0 && length < line.size() && (static_cast<uint8_t>(line[length]) & 0xC0) == 0x80) {
            length--; // not cut within a letter
        }
        frame.insert(frame.end(), line.begin(), line.begin() + static_cast<std::ptrdiff_t>(length));
        queue_frame(frame);
    }

    void set_in_session(uint8_t setting, uint8_t value) {
        if (told_number) {
            queue_frame({ kind_set, setting, value });
        }
    }

    void tell_menu_open(bool open) {
        if (told_number) {
            queue_frame({ kind_menu_open, static_cast<uint8_t>(open ? 1 : 0) });
        }
    }

    void start(Listener& told) {
        listener = &told;
        const char* address = std::getenv(address_variable);
        const char* secret = std::getenv(secret_variable);
        if (address == nullptr || secret == nullptr) {
            return;
        }
        std::vector<uint8_t> hello{ kind_hello, link_version };
        const std::string digits = secret;
        const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
        for (size_t i = 0; i < secret_size; i++) {
            const int high = digits.size() == 2 * secret_size ? digit(digits[2 * i]) : -1;
            const int low = digits.size() == 2 * secret_size ? digit(digits[2 * i + 1]) : -1;
            if (high < 0 || low < 0) {
                say("The link to the session has a secret that is not 32 hexadecimal digits: every mod plays alone");
                return;
            }
            hello.push_back(static_cast<uint8_t>(high << 4 | low));
        }
        std::string why;
        if (!connect_link(address, why)) {
            say("No link to the session (" + why + "): every mod plays alone");
            return;
        }
        queue_frame(hello);
        say("Linked to the session at " + std::string{ address });
    }

    void turn() {
        bool ended = false;
        if (link == no_socket || !read_link(ended)) {
            return;
        }
        size_t at = 0;
        while (link != no_socket && link_in.size() - at >= 2) {
            const size_t length = size_t{ link_in[at] } << 8 | link_in[at + 1];
            if (length > frame_most) {
                close_link("the bridge sent a frame too long");
                return;
            }
            if (link_in.size() - at - 2 < length) {
                break;
            }
            const std::vector<uint8_t> frame(link_in.begin() + static_cast<std::ptrdiff_t>(at + 2),
                                             link_in.begin() + static_cast<std::ptrdiff_t>(at + 2 + length));
            at += 2 + length;
            if (frame.size() == 2 && frame[0] == kind_refused) {
                close_link(refused_why(frame[1]));
                return;
            }
            if (!hear(frame)) {
                close_link("the bridge sent what it never sends");
                return;
            }
        }
        link_in.erase(link_in.begin(), link_in.begin() + static_cast<std::ptrdiff_t>(at));
        if (ended) {
            close_link("the bridge closed it");
            return;
        }
        for (auto& [number, mod] : mods) {
            if (mod.share) {
                send_lane(*mod.share);
            }
        }
        say_commands();
        write_link();
    }

    const Value* get(size_t mod, int which, const Path& path) {
        const View view = view_of(mod, which);
        return view.tables == nullptr ? nullptr : find(*view.tables, view.table, path);
    }

    std::vector<Key> keys(size_t mod, int which, const Path& path) {
        std::vector<Key> out;
        const View view = view_of(mod, which);
        if (view.tables == nullptr || (!path.empty() && !is_table(*view.tables, view.table, path))) {
            return out;
        }
        each_under(*view.tables, view.table, path, [&](Tables::iterator at) {
            if (at->first.second.size() == path.size() + 1) {
                out.push_back(at->first.second.back());
            }
            return std::next(at);
        });
        return out;
    }

    Wrote set(size_t mod, int which, const Path& path, const Value& value, Value& old, std::string& why) {
        const View view = view_of(mod, which);
        old = {};
        if (view.tables == nullptr || path.empty()) {
            return Wrote::Refused;
        }
        if (path.size() > path_most) {
            why = "a sync table holds tables " + std::to_string(path_most - 1) + " deep at most";
            return Wrote::Refused;
        }
        for (const Key& key : path) {
            if (key.is_text && key.text.size() > key_most) {
                why = "a sync table's key is " + std::to_string(key_most) + " bytes at most";
                return Wrote::Refused;
            }
        }
        if (value.kind == ValueKind::Text && value.text.size() > text_most) {
            why = "a sync table's string is " + std::to_string(text_most) + " bytes at most";
            return Wrote::Refused;
        }
        Mod& owner = *view.mod;
        Share* share = owner.share && owner.share->valid ? &*owner.share : nullptr;
        if (share != nullptr && view.table != nobody && view.table != me && share->members.count(view.table) == 0) {
            return Wrote::Refused; // a player who is not in the mod has no table in it
        }
        if (path.size() > 1 && !is_table(*view.tables, view.table, Path(path.begin(), path.end() - 1))) {
            why = "its table is no longer there";
            return Wrote::Refused;
        }
        if (const Value* there = find(*view.tables, view.table, path)) {
            old = *there;
        }
        if (old.kind == ValueKind::Table) {
            if (value.kind == ValueKind::Table) {
                return Wrote::Same;
            }
            why = "a table in a sync table cannot be replaced";
            return Wrote::Refused;
        }
        if (old == value) {
            return Wrote::Same;
        }
        // The room it takes, less that of what it replaces; a nil, which only removes, is never refused.
        size_t& bytes = view.tables == &owner.local ? owner.local_bytes : owner.share->shown_bytes;
        size_t replaced = 0;
        each_under(*view.tables, view.table, path, [&](Tables::iterator at) {
            replaced += entry_size(at->first.second, at->second);
            return std::next(at);
        });
        const size_t added = value.kind == ValueKind::Nil ? 0 : entry_size(path, value);
        if (added > replaced && bytes + added - replaced > table_bytes_most) {
            why = "a mod's sync tables hold " + std::to_string(table_bytes_most / 1024) + " KB at most";
            return Wrote::Full;
        }
        bytes = bytes + added - replaced;
        put(*view.tables, view.table, path, value);
        if (owner.share) {
            // Pending, to be sent: while joining too, numbered for the session, as the game's own tables are let go of
            // once the session's take their place, and a write in between would be lost with them. A field written
            // again before it is sent goes once, with its newest value, where it was first written.
            Share& joined = *owner.share;
            const uint8_t table = share != nullptr ? view.table : which == global_table ? nobody : player_of(me, which);
            const auto unsent = std::find_if(joined.pending.begin(), joined.pending.end(), [&](const Pending& write) {
                return write.item == 0 && write.table == table && write.path == path;
            });
            if (unsent != joined.pending.end()) {
                unsent->value = value;
            } else {
                joined.pending.push_back({ table, path, value, 0 });
            }
        }
        return Wrote::Changed;
    }

    bool send(size_t number, std::optional<int> to, bool reliable, const Entries& entries, std::string& why) {
        const auto at = mods.find(number);
        if (at == mods.end() || !at->second.share || !at->second.share->valid) {
            return false;
        }
        Share& share = *at->second.share;
        uint8_t peer = nobody;
        if (to) {
            if (*to <= 0 || *to >= max_players) {
                return false; // 0 is this game's own player
            }
            peer = player_of(me, *to);
            if (share.members.count(peer) == 0) {
                return false;
            }
        }
        std::vector<uint8_t> payload;
        if (!put_entries(entries, payload, why)) {
            return false;
        }
        if (!reliable) {
            std::vector<uint8_t> cast{ kind_mod_cast, share.number, peer };
            put_u16(cast, static_cast<uint16_t>(payload.size()));
            cast.insert(cast.end(), payload.begin(), payload.end());
            queue_frame(cast);
            return true;
        }
        std::vector<uint8_t> body{ out_message, peer };
        put_u16(body, static_cast<uint16_t>(payload.size()));
        body.insert(body.end(), payload.begin(), payload.end());
        const size_t waiting = share.lane_bytes + share.queued_bytes;
        if (waiting != 0 && waiting + body.size() + 8 > lane_bytes_most) {
            why = "the mod's reliable messages are sent as fast as the others take them, and " +
                  std::to_string(lane_bytes_most / 1024) + " KB wait already";
            return false;
        }
        number_writes(share, true);
        queue_item(share, body);
        send_queued(share);
        return true;
    }

    bool is_authority(size_t mod) {
        const auto at = mods.find(mod);
        if (at == mods.end() || !at->second.share) {
            return true;
        }
        const Share& share = *at->second.share;
        return share.valid && share.authority == me;
    }

    void send_mario(const Mario& mario) {
        if (link == no_socket || !told_number) {
            return;
        }
        const bool shared = std::any_of(mods.begin(), mods.end(), [](const auto& entry) {
            return entry.second.share && entry.second.share->valid;
        });
        if (shared) {
            std::vector<uint8_t> frame{ kind_mario_out };
            frame.insert(frame.end(), mario.begin(), mario.end());
            queue_frame(frame);
        }
    }

    std::optional<uint8_t> session_number(size_t mod) {
        const auto at = mods.find(mod);
        if (at == mods.end() || !at->second.share || !at->second.share->valid) {
            return std::nullopt;
        }
        return at->second.share->number;
    }

    std::optional<size_t> mod_numbered(uint8_t number) {
        for (const auto& [key, mod] : mods) {
            if (mod.share && mod.share->valid && mod.share->number == number) {
                return key;
            }
        }
        return std::nullopt;
    }

    std::optional<bool> sees(size_t mod, int index) {
        const auto at = mods.find(mod);
        if (at == mods.end() || !at->second.share || !at->second.share->valid) {
            return std::nullopt;
        }
        return index == 0 || (index > 0 && index < max_players && at->second.share->members.count(player_of(me, index)) != 0);
    }

    std::string hook_key(int which, const Path& path) {
        std::string key = std::to_string(which) + "|";
        for (const Key& part : path) {
            key += part.is_text ? "s" + std::to_string(part.text.size()) + ":" + part.text : "i" + std::to_string(part.integer) + ";";
        }
        return key;
    }

    // --- SHA-256 (FIPS 180-4) ---

    namespace {
        constexpr std::array<uint32_t, 64> round_constants{
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
        };

        constexpr uint32_t rotate(uint32_t value, int bits) {
            return (value >> bits) | (value << (32 - bits));
        }
    } // namespace

    Sha256::Sha256()
        : state_{ 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 } {}

    void Sha256::block(const uint8_t* data) {
        std::array<uint32_t, 64> w{};
        for (size_t i = 0; i < 16; i++) {
            w[i] = uint32_t{ data[4 * i] } << 24 | uint32_t{ data[4 * i + 1] } << 16 | uint32_t{ data[4 * i + 2] } << 8 |
                   data[4 * i + 3];
        }
        for (size_t i = 16; i < 64; i++) {
            const uint32_t s0 = rotate(w[i - 15], 7) ^ rotate(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotate(w[i - 2], 17) ^ rotate(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        auto [a, b, c, d, e, f, g, h] = state_;
        for (size_t i = 0; i < 64; i++) {
            const uint32_t t1 = h + (rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25)) + ((e & f) ^ (~e & g)) + round_constants[i] + w[i];
            const uint32_t t2 = (rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        const std::array<uint32_t, 8> add{ a, b, c, d, e, f, g, h };
        for (size_t i = 0; i < 8; i++) {
            state_[i] += add[i];
        }
    }

    void Sha256::add(std::string_view bytes) {
        length_ += bytes.size();
        for (const char byte : bytes) {
            buffer_[buffered_++] = static_cast<uint8_t>(byte);
            if (buffered_ == buffer_.size()) {
                block(buffer_.data());
                buffered_ = 0;
            }
        }
    }

    std::array<uint8_t, 32> Sha256::finish() {
        const uint64_t bits = length_ * 8;
        const char one = static_cast<char>(0x80);
        add({ &one, 1 });
        while (buffered_ != 56) {
            const char zero = 0;
            add({ &zero, 1 });
        }
        for (int shift = 56; shift >= 0; shift -= 8) {
            const char byte = static_cast<char>(bits >> shift);
            add({ &byte, 1 });
        }
        std::array<uint8_t, 32> out{};
        for (size_t i = 0; i < 8; i++) {
            for (size_t j = 0; j < 4; j++) {
                out[4 * i + j] = static_cast<uint8_t>(state_[i] >> (24 - 8 * j));
            }
        }
        return out;
    }
} // namespace a2ae_lua::net
