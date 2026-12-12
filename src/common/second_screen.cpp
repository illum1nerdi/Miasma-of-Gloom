// Android: a second screen (a dual-screen handheld's lower one, or any display Android offers for a presentation),
// as the DS games had: the area's map, zoomed out to the whole area, or the last enemy struck. A tap on it switches
// between the two. GameActivity.java finds the display and hands its surface here; a thread of this file's draws on it
// with OpenGL ES, apart from the game's renderer, through ImGui draw lists of its own (no ImGui context: the game's is
// the render thread's), at 30 frames a second.
//
// The map is the game's own, from the player's disc: each room's floor is a model in data\stmap_<area>.dar, placed by
// the area's room table (0x55BA00), as the map screen draws them (sub_003464B0), and a room shows once one of its
// parts is explored (the flags at u32 [0x548CC8]). This follows Neguchads' minimap
// (github.com/Neguchads/ccod-xbox-recomp, src/common/minimap*.{h,cpp}, MIT License, Copyright (c) 2026 Neguchads):
// the model and room formats, the room's transform and its explored test are theirs, drawn here as a whole area.
//
// The enemy is the one whose HP last went down among those in the room (game/enemies.cpp keeps them), its name as the
// game shows it (with See Enemy Names: the actor's flags +0x130 both of 0x30, its name panel +0x128, the text +0x30).
// What the player has yet to learn of it reads ????.
#if defined(__ANDROID__)
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <android/native_window.h>
#include <android/native_window_jni.h>
#include <jni.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "core/log.h"
#include "kernel/kernel.h"
#include "kernel/memory.h"

struct EnemyInfo {  // game/enemies.cpp
    uint32_t actor;
    uint16_t type;
    float hp;
    float pos[3];
};
std::vector<EnemyInfo> Enemies();             // game/enemies.cpp: those in the room with HP left
bool PlayerPose(float pos[3], float& yaw);    // telemetry.cpp: Hector's position and facing, in play

namespace {

template <class T>
bool Guest(uint32_t va, T& out) {
    if (va < 0x10000 || va > 0xFFFFFFFFu - sizeof(T)) return false;
    if (!mem::IsCommitted(va) || !mem::IsCommitted(va + uint32_t(sizeof(T)) - 1)) return false;
    std::memcpy(&out, mem::Base() + va, sizeof(T));
    return true;
}

// ---- the map (after Neguchads' minimap, see above) ----

struct Point {
    float x = 0, y = 0;
};
struct Triangle {
    Point a, b, c;
};

template <class T>
bool Read(std::span<const uint8_t> bytes, size_t offset, T& value) {
    if (offset > bytes.size() || sizeof(T) > bytes.size() - offset) return false;
    std::memcpy(&value, bytes.data() + offset, sizeof(T));
    return true;
}

// a room's floor: model 0xFFFF0003, its meshes' triangle strips of 36 byte vertices, through the model's matrix, on
// the floor (x, z)
std::vector<Triangle> Model(std::span<const uint8_t> bytes) {
    std::vector<Triangle> result;
    uint32_t count = 0, offset = 0, signature = 0, length = 0, matrix_offset = 0;
    if (!Read(bytes, 0, signature) || signature != 0xFFFF0003 || !Read(bytes, 32, count) || !count || count > 256 ||
        !Read(bytes, 36, offset) || !Read(bytes, 44, length) || length != bytes.size())
        return {};
    std::array<float, 16> m{};
    if (!Read(bytes, 8, matrix_offset) || !Read(bytes, matrix_offset, m)) return {};
    for (float v : m)
        if (!std::isfinite(v)) return {};
    size_t mesh = offset;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t next = 0, packet_offset = 0, vertices = 0, indices = 0, vertex_offset = 0;
        if (!Read(bytes, mesh, next) || next < 0xC0 || mesh + next > bytes.size() || !Read(bytes, mesh + 8, packet_offset))
            return {};
        const size_t packet = mesh + packet_offset;
        if (!Read(bytes, packet + 12, vertices) || !Read(bytes, packet + 28, indices) ||
            !Read(bytes, packet + 44, vertex_offset) || vertices > 65536 || indices > 100000)
            return {};
        const size_t data = packet + vertex_offset;
        const size_t index_data = (data + size_t(vertices) * 36 + 3) & ~size_t(3);
        if (index_data + size_t(indices) * 2 > mesh + next) return {};
        std::vector<Point> points;
        points.reserve(vertices);
        for (uint32_t v = 0; v < vertices; ++v) {
            float x = 0, y = 0, z = 0;
            if (!Read(bytes, data + v * 36, x) || !Read(bytes, data + v * 36 + 4, y) || !Read(bytes, data + v * 36 + 8, z) ||
                !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || std::abs(x) > 1e7f || std::abs(z) > 1e7f)
                return {};
            points.push_back({x * m[0] + y * m[4] + z * m[8] + m[12], x * m[2] + y * m[6] + z * m[10] + m[14]});
        }
        uint16_t previous[2]{};
        for (uint32_t k = 0; k < indices; ++k) {
            uint16_t index = 0;
            if (!Read(bytes, index_data + k * 2, index) || index >= vertices) return {};
            if (k >= 2) {
                const Point a = points[previous[0]], b = points[previous[1]], c = points[index];
                if (std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) > .001f) result.push_back({a, b, c});
            }
            previous[0] = previous[1];
            previous[1] = index;
        }
        mesh += next;
    }
    return result;
}

// a point of a room (its model's, or the world's scaled by 0.08) on the area's map, as sub_003464B0 places it
Point MapPoint(Point p, int room_x, int room_y, int rotation, bool model) {
    const float x = p.x * (model ? 1.0f : .08f), y = p.y * (model ? 1.0f : .08f);
    constexpr Point kOffsets[]{{0, 0}, {0, -320}, {-320, -320}, {0, 0}};
    const Point r[]{{x, y}, {y, -x}, {-x, -y}, {-y, x}};
    return {r[rotation].x - room_x * 16 + kOffsets[rotation].x, r[rotation].y + room_y * 16 + kOffsets[rotation].y};
}

struct Room {
    int id = 0, x = 0, y = 0, rotation = 0;
    uint32_t fragments = 0;
    int8_t fragment_count = 0;
    std::vector<Triangle> triangles;
    std::vector<std::pair<Point, Point>> edges;  // its outline: the triangles' sides no other one shares
};

class AreaMap {
public:
    // the area's rooms, its models read from the disc at the first call
    const std::vector<Room>* Rooms(int stage) {
        LoadModels();
        if (stage != stage_ && !LoadRooms(stage)) return nullptr;
        return &rooms_;
    }

private:
    void LoadModels() {
        if (loaded_) return;
        loaded_ = true;
        for (const char* name : {"chra", "clka", "gara", "kepa", "kepb", "kepc", "mora", "muga", "roma", "twna", "wala", "yama"}) {
            std::vector<uint8_t> bytes;
            if (!kernel::ReadGameFile(std::string("D:\\data\\stmap_") + name + ".dar", bytes)) continue;
            uint32_t magic = 0, count = 0;
            if (!Read<uint32_t>(bytes, 0, magic) || magic != 0x82734927 || !Read<uint32_t>(bytes, 16, count) || count > 4096)
                continue;
            for (uint32_t i = 0; i < count; ++i) {
                uint32_t id = 0, type = 0, offset = 0, size = 0;
                const size_t entry = 32 + size_t(i) * 16;
                if (!Read<uint32_t>(bytes, entry, id) || !Read<uint32_t>(bytes, entry + 4, type) || type ||
                    !Read<uint32_t>(bytes, entry + 8, offset) || !Read<uint32_t>(bytes, entry + 12, size) ||
                    uint64_t(entry) + offset + size > bytes.size())
                    continue;
                auto triangles = Model(std::span<const uint8_t>(bytes).subspan(entry + offset, size));
                if (!triangles.empty()) models_.emplace(id, std::move(triangles));
            }
        }
        LOGI("second screen: %u room models", unsigned(models_.size()));
    }

    bool LoadRooms(int stage) {
        constexpr uint32_t kHeader = 0x55BA00;
        uint32_t flags = 0, groups = 0;
        int16_t count = 0;
        if (!Guest(kHeader + 4, flags) || !Guest(kHeader + 10, count) || count < 1 || count > 32 || !Guest(kHeader + 12, groups))
            return false;
        auto pointer = [&](uint32_t v) { return flags & 1 ? v : kHeader + v; };
        groups = pointer(groups);
        for (int i = 0; i < count; ++i) {
            int8_t id = 0, n = 0;
            uint32_t records = 0;
            if (!Guest(groups + i * 8, id) || !Guest(groups + i * 8 + 1, n) || id != stage || n < 1 ||
                !Guest(groups + i * 8 + 4, records))
                continue;
            records = pointer(records);
            rooms_.clear();
            for (int j = 0; j < n; ++j) {
                const uint32_t record = records + j * 24;
                int16_t x = 0, y = 0, r = 0;
                uint8_t room = 0;
                uint32_t resource = 0, fragments = 0;
                if (!Guest(record, x) || !Guest(record + 2, y) || !Guest(record + 4, r) || r < 0 || r > 3 ||
                    !Guest(record + 8, room) || !Guest(record + 12, resource))
                    continue;
                Room e{int(room), x, y, r};
                if (Guest(record + 9, e.fragment_count) && Guest(record + 16, fragments) && fragments)
                    e.fragments = pointer(fragments);
                auto found = models_.find(resource);
                if (found == models_.end()) continue;
                for (const Triangle& t : found->second)
                    e.triangles.push_back({MapPoint(t.a, x, y, r, true), MapPoint(t.b, x, y, r, true),
                                           MapPoint(t.c, x, y, r, true)});
                std::map<std::array<int, 4>, std::pair<int, std::pair<Point, Point>>> sides;
                auto side = [&](Point a, Point b) {
                    std::array<int, 2> ka{int(std::round(a.x * 32)), int(std::round(a.y * 32))};
                    std::array<int, 2> kb{int(std::round(b.x * 32)), int(std::round(b.y * 32))};
                    if (kb < ka) {
                        std::swap(ka, kb);
                        std::swap(a, b);
                    }
                    auto& s = sides[{ka[0], ka[1], kb[0], kb[1]}];
                    ++s.first;
                    s.second = {a, b};
                };
                for (const Triangle& t : e.triangles) {
                    side(t.a, t.b);
                    side(t.b, t.c);
                    side(t.c, t.a);
                }
                for (const auto& [key, s] : sides)
                    if (s.first == 1) e.edges.push_back(s.second);
                rooms_.push_back(std::move(e));
            }
            stage_ = stage;
            return !rooms_.empty();
        }
        return false;
    }

    bool loaded_ = false;
    std::map<uint32_t, std::vector<Triangle>> models_;
    int stage_ = -1;
    std::vector<Room> rooms_;
};

struct RoomState {
    bool explored = false;
    uint32_t type = 0;  // 0x490 a save room, 0x491 a warp room
};

// the room's type (as sub_002FD450 gives it) and whether any of its parts is explored (sub_002F67D0)
RoomState StateOf(int stage, const Room& room) {
    RoomState result;
    if (stage < 0 || stage > 31 || room.id < 0 || room.id > 255) return result;
    uint32_t database = 0, stages = 0, records = 0, flags = 0;
    if (!Guest(0xB24640, database) || !database || !Guest(database + 12, stages) || !stages ||
        !Guest(stages + uint32_t(stage) * 12 + 8, records) || !records)
        return result;
    if (!Guest(records + uint32_t(room.id) * 20, result.type)) return {};
    if (room.fragment_count < 1 || !room.fragments || !Guest(0x548CC8, flags) || !flags) return result;
    for (int i = 0; i < room.fragment_count; ++i) {
        uint32_t index = 0;
        uint8_t visited = 0;
        if (Guest(room.fragments + uint32_t(i) * 16, index) && Guest(flags + (index & 0x3FFF), visited) && (visited & 1)) {
            result.explored = true;
            break;
        }
    }
    return result;
}

// where Hector is: the area (2 to 13 have maps), the room and his place and facing on the floor
struct Where {
    int stage = -1, room = -1;
    Point pos;
    float yaw = 0;
};

std::optional<Where> Hector() {
    float pos[3], yaw = 0;
    int8_t s = -1, r = -1;
    if (!PlayerPose(pos, yaw) || !Guest(0xB234F4, s) || !Guest(0xB234F5, r) || s < 2 || s > 13 || r < 0) return std::nullopt;
    return Where{s, r, {pos[0], pos[2]}, yaw};
}

// ---- the enemy last struck ----

struct Struck {
    uint32_t actor = 0;
    uint16_t type = 0;
    std::string name;  // empty: not shown to the player (See Enemy Names)
    float hp = 0, max_hp = 0;
    bool defeated = false;
    int stage = -1, room = -1;
};

std::string EnemyName(uint32_t actor) {
    uint32_t flags = 0, info = 0, text = 0;
    if (!Guest(actor + 0x130, flags) || (flags & 0x30) != 0x30 || !Guest(actor + 0x128, info) || !info ||
        !Guest(info + 0x30, text) || !text)
        return {};
    std::string name;
    for (uint32_t i = 0; i < 48; ++i) {
        char c = 0;
        if (!Guest(text + i, c) || !c) break;
        if (uint8_t(c) < 0x20) return {};
        name += c;
    }
    return name;
}

class EnemyWatch {
public:
    void Update(const Where* where) {
        std::vector<EnemyInfo> now = Enemies();
        std::unordered_map<uint32_t, Seen> next;
        for (const EnemyInfo& e : now) {
            Seen s{e.type, e.hp, e.hp};
            auto it = seen_.find(e.actor);
            if (it != seen_.end() && it->second.type == e.type) {
                s.max_hp = std::max(it->second.max_hp, e.hp);
                if (e.hp < it->second.hp - 0.001f) Strike(e, s.max_hp, where);
            }
            next[e.actor] = s;
        }
        // the one struck last gone from the room it was struck in, with its HP still going down: defeated
        if (last_.actor && !last_.defeated && !next.count(last_.actor) && seen_.count(last_.actor) && where &&
            where->stage == last_.stage && where->room == last_.room) {
            last_.defeated = true;
            last_.hp = 0;
        }
        seen_ = std::move(next);
        if (last_.actor && !last_.defeated) {
            auto it = seen_.find(last_.actor);
            if (it != seen_.end()) last_.hp = it->second.hp;
            if (last_.name.empty()) last_.name = EnemyName(last_.actor);
        }
    }
    const Struck& Last() const { return last_; }

private:
    struct Seen {
        uint16_t type;
        float hp, max_hp;
    };
    void Strike(const EnemyInfo& e, float max_hp, const Where* where) {
        if (last_.actor != e.actor || last_.defeated) {
            last_ = Struck{e.actor, e.type, EnemyName(e.actor)};
            if (where) {
                last_.stage = where->stage;
                last_.room = where->room;
            }
        }
        last_.hp = e.hp;
        last_.max_hp = max_hp;
    }
    std::unordered_map<uint32_t, Seen> seen_;
    Struck last_;
};

// ---- the bestiary: what the game's own Bestiary page shows of an enemy ----
//
// The page is the game's (sub_0030D9E0 draws it, sub_00092240 fills it): the enemy's number in the book's order
// (the type list at 0x432EB8), name, level, HP, EXP, weaknesses and tolerances of the seven elements, the item it
// drops, the rarer one, what Hector can steal from it, how many he has slain and its description. All of it is the
// game's, read where the game keeps it; the picture is the one the page shows, read from the player's disc (a
// data\book*.dar: the enemy's record names its texture by ID). What the player has yet to learn reads ???????, as
// the game has it:
//   the Bestiary itself     an item Hector finds (the player's record 0x46, u32 [0xB2CDD8]); without it, nothing
//   its stats               once one is slain (kills, u32 [0xAFD220 + type * 12 + 4])
//   each item               once it has dropped or been stolen (flags, u32 [0xAFD220 + type * 12]: 0x04 the drop,
//                           0x08 the rare drop, 0x10 the steal; 0x40 every one of them, 0x400 on hard)
//   its name                once met (flags 0x20), or as the game shows it over the enemy (See Enemy Names)

// a text of the game's, by its ID (sub_003681B0), in the player's language: the game's codes (^<...>) left out
std::string GameText(uint32_t id) {
    uint32_t table = 0, text = 0;
    if (id > 0xFFFF || !Guest(0xC7B710, table) || !table || !Guest(table + 0x10 + id * 4, text) || !text) return {};
    std::string out;
    for (uint32_t i = 0; i < 1024; ++i) {
        char c = 0;
        if (!Guest(text + i, c) || !c) break;
        if (c == '^' && i + 1 < 1024) {
            char next = 0;
            if (Guest(text + i + 1, next) && next == '<') {  // a code: to its '>'
                while (i < 1024 && Guest(text + i, c) && c && c != '>') ++i;
                continue;
            }
        }
        out += c;
    }
    return out;
}

// the enemies' records of stats and the table of levels, as the game loads them from the disc (data\game.dar's
// resources 0x80, a record of 164 bytes for each type, and 0x3B37, 24 bytes for each level)
class Records {
public:
    std::span<const uint8_t> Enemy(uint16_t type) { return Get(enemies_, 164, type); }
    std::span<const uint8_t> Level(int level) { return level < 0 ? std::span<const uint8_t>() : Get(levels_, 24, level); }

private:
    std::span<const uint8_t> Get(std::span<const uint8_t> table, size_t stride, size_t i) {
        Load();
        if (table.size() < 0x10 || (table.size() - 0x10) / stride <= i) return {};
        return table.subspan(0x10 + i * stride, stride);
    }
    void Load() {
        if (loaded_) return;
        loaded_ = true;
        if (!kernel::ReadGameFile("D:\\data\\game.dar", bytes_)) return;
        std::span<const uint8_t> dar(bytes_);
        uint32_t magic = 0, count = 0;
        if (!Read(dar, 0, magic) || magic != 0x82734927 || !Read(dar, 16, count) || count > 65536) return;
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t id = 0, type = 0, offset = 0, size = 0;
            const size_t entry = 32 + size_t(i) * 16;
            if (!Read(dar, entry, id) || !Read(dar, entry + 4, type) || !Read(dar, entry + 8, offset) ||
                !Read(dar, entry + 12, size) || uint64_t(entry) + offset + size > dar.size())
                return;
            if (type) continue;
            if (id == 0x80) enemies_ = dar.subspan(entry + offset, size);
            if (id == 0x3B37) levels_ = dar.subspan(entry + offset, size);
        }
        LOGI("second screen: enemy records %s", enemies_.empty() || levels_.empty() ? "not found" : "read");
    }
    bool loaded_ = false;
    std::vector<uint8_t> bytes_;
    std::span<const uint8_t> enemies_, levels_;
};

// an item's name (sub_002F74F0(item, 0)): its kind by the ID ranges at 0x548DE8 (sub_002F7370), its record in that
// kind's table (the item resource, game.dar's 0xB1C, as the game loaded it), the name's text at +0x24
std::string ItemName(int item) {
    for (uint32_t k = 0; k < 13; ++k) {
        int32_t kind = 0, low = 0, high = 0;
        const uint32_t at = 0x548DE8 + k * 16;
        if (!Guest(at, kind) || !Guest(at + 4, low) || !Guest(at + 8, high)) return {};
        if (item < low || item >= high) continue;
        if (kind < 0 || kind > 12) return {};
        static constexpr uint32_t kStride[]{0x58, 0xC8, 0x98, 0x98, 0x98, 0x58, 0x58, 0x58, 0x58, 0x58, 0x58, 0x58, 0x58};
        uint32_t tables = 0, base = 0, name = 0;
        if (!Guest(0xB23E30, tables) || !tables || !Guest(tables + uint32_t(kind) * 4, base) || !base ||
            !Guest(base + uint32_t(item - low) * kStride[kind] + 0x24, name))
            return {};
        return GameText(name);
    }
    return {};
}

struct Page {
    int number = 0;        // in the book, from 1
    bool owned = false;    // Hector has the Bestiary
    bool named = false, stats = false;
    std::string name, description;
    int level = 0, hp = 0, exp = 0, kills = 0;
    int8_t marks[7]{};     // fire, ice, thunder, wind, earth, light, dark: -1 weak, 1 or 2 tolerant
    int items[3]{};        // drop, rare drop, steal: an item, or for the steal negative gold; 0 none
    bool item_known[3]{};
    std::string item_names[3];
    uint16_t picture = 0;  // its texture's ID (a data\book*.dar's)
};

Page BestiaryPage(Records& records, uint16_t type, const std::string& shown_name) {
    Page p;
    const std::span<const uint8_t> r = records.Enemy(type);
    if (r.empty()) return p;
    for (int i = 0; i < 160; ++i) {
        int32_t t = 0;
        if (!Guest(0x432EB8 + i * 4, t)) break;
        if (t == type) {
            p.number = i + 1;
            break;
        }
    }
    uint32_t owned = 0, flags = 0, kills = 0;
    p.owned = Guest(0xB2CDD8, owned) && owned;
    Guest(0xAFD220 + uint32_t(type) * 12, flags);
    Guest(0xAFD220 + uint32_t(type) * 12 + 4, kills);
    const bool all = flags & 0x440;
    uint16_t name_id = 0, text_id = 0, picture = 0;
    Read(r, 0x30, name_id);
    Read(r, 0x32, text_id);
    Read(r, 0x36, picture);
    p.named = !shown_name.empty() || (flags & 0x20) || all;
    p.name = !shown_name.empty() ? shown_name : p.named ? GameText(name_id) : std::string();
    if (!p.owned) return p;
    p.picture = picture;
    p.description = GameText(text_id);
    p.kills = int(kills);
    p.stats = kills > 0 || all;
    // its level on normal (sub_00090570), HP (sub_00090660) and EXP (sub_000906D0) by the table of levels
    int16_t level = 0;
    float hp = 0, hp_scale = 0;
    int32_t exp = 0, exp_scale = 0;
    Read(r, 0x64, level);
    p.level = std::clamp<int>(level, 0, 99);
    const std::span<const uint8_t> l = records.Level(level);
    if (Read(r, 0x10, hp) && Read(r, 0x9C, exp) && Read(l, 0, hp_scale) && Read(l, 4, exp_scale) &&
        std::isfinite(hp * hp_scale)) {
        p.hp = std::max(1, int(hp * hp_scale * 0.01f + 0.5f));
        p.exp = int(std::max(1.0f, float(exp) * float(exp_scale) * 0.01f + 0.5f));
    }
    for (int i = 0; i < 7; ++i) {
        int16_t m = 0;
        Read(r, 0x40 + i * 2, m);
        p.marks[i] = int8_t(std::clamp<int>(m, -1, 2));
    }
    static constexpr uint32_t kKnown[]{0x04, 0x08, 0x10};
    for (int i = 0; i < 3; ++i) {
        int16_t v = 0;
        Read(r, 0x6C + i * 2, v);
        if (v > 0) {
            int16_t item = 0;  // sub_002F7420: the record's item to the item's ID
            if (v < 0x17E && Guest(0x548EB8 + v * 2, item)) p.items[i] = item;
        } else {
            p.items[i] = v;  // gold, as a negative amount (the steal)
        }
        p.item_known[i] = (flags & kKnown[i]) || all;
        if (p.items[i] > 0 && p.item_known[i]) p.item_names[i] = ItemName(p.items[i]);
    }
    return p;
}

// ---- pictures from the disc: the game's 8 bit textures (a DAR entry of type 2: a 256 byte header, its width and
// height at +0x14, its indices in the Xbox's swizzled order, then 256 colours) ----

struct Picture {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;
};

bool DarEntry(std::span<const uint8_t> dar, uint32_t want_id, std::span<const uint8_t>& out, uint32_t* first_texture) {
    uint32_t magic = 0, count = 0;
    if (!Read<uint32_t>(dar, 0, magic) || magic != 0x82734927 || !Read<uint32_t>(dar, 16, count) || count > 4096)
        return false;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t id = 0, type = 0, offset = 0, size = 0;
        const size_t entry = 32 + size_t(i) * 16;
        if (!Read(dar, entry, id) || !Read(dar, entry + 4, type) || !Read(dar, entry + 8, offset) ||
            !Read(dar, entry + 12, size) || uint64_t(entry) + offset + size > dar.size())
            return false;
        if (type != 2) continue;
        auto data = dar.subspan(entry + offset, size);
        if (first_texture) {  // the texture's own ID, in its header
            uint32_t own = 0;
            if (Read(data, 0x0C, own)) *first_texture = own;
            out = data;
            return true;
        }
        if (id == want_id) {
            out = data;
            return true;
        }
    }
    return false;
}

std::optional<Picture> Decode(std::span<const uint8_t> t) {
    uint32_t magic = 0;
    uint16_t w = 0, h = 0;
    if (!Read(t, 0, magic) || magic != 0x29857294 || !Read(t, 0x14, w) || !Read(t, 0x16, h) || !w || !h || w > 1024 ||
        h > 1024 || (w & (w - 1)) || (h & (h - 1)))
        return std::nullopt;
    const size_t n = size_t(w) * h;
    if (t.size() < 256 + n + 1024) return std::nullopt;
    const uint8_t* pixels = t.data() + 256;
    const uint8_t* palette = pixels + n;
    Picture p{w, h, std::vector<uint8_t>(n * 4)};
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            // the Xbox's swizzle: x's and y's bits taken in turn, while each has any left
            uint32_t at = 0, bit = 0;
            for (uint32_t i = 0; (1u << i) < w || (1u << i) < h; ++i) {
                if ((1u << i) < w) at |= ((x >> i) & 1) << bit++;
                if ((1u << i) < h) at |= ((y >> i) & 1) << bit++;
            }
            std::memcpy(&p.rgba[(size_t(y) * w + x) * 4], palette + pixels[at] * 4, 4);
        }
    return p;
}

// the enemies' pictures by their textures' IDs: the book*.dar files the game names (its file names, read from the
// game's memory), each one's texture's own ID read once
class Pictures {
public:
    std::optional<Picture> Get(uint16_t id) {
        if (!id) return std::nullopt;
        Index();
        auto it = files_.find(id);
        if (it == files_.end()) return std::nullopt;
        std::vector<uint8_t> bytes;
        std::span<const uint8_t> t;
        uint32_t own = 0;  // the file's texture: the one its index found
        if (!kernel::ReadGameFile(it->second, bytes) || !DarEntry(bytes, 0, t, &own) || own != id) return std::nullopt;
        return Decode(t);
    }

private:
    void Index() {
        if (indexed_) return;
        indexed_ = true;
        // "data\book<enemy>.dar" in the executable's data; book2*/book3* are the Innocent Devils'
        static constexpr char kPrefix[] = "data\\book";
        for (uint32_t va = 0x400000; va < 0x580000; va += 0x1000) {
            if (!mem::IsCommitted(va) || !mem::IsCommitted(va + 0xFFF)) continue;
            const char* page = reinterpret_cast<const char*>(mem::Base() + va);
            for (uint32_t i = 0; i + sizeof(kPrefix) < 0x1000; ++i) {
                if (std::memcmp(page + i, kPrefix, sizeof(kPrefix) - 1)) continue;
                std::string name;
                for (uint32_t k = 0; va + i + k < 0x580000 && k < 64; ++k) {
                    char c = 0;
                    if (!Guest(va + i + k, c) || !c) break;
                    name += c;
                }
                if (name.size() < 14 || name.compare(name.size() - 4, 4, ".dar") || name[9] == '2' || name[9] == '3')
                    continue;
                std::vector<uint8_t> bytes;
                std::span<const uint8_t> t;
                uint32_t own = 0;
                if (kernel::ReadGameFile("D:\\" + name, bytes) && DarEntry(bytes, 0, t, &own) && own && own < 0x10000)
                    files_.emplace(uint16_t(own), "D:\\" + name);
            }
        }
        LOGI("second screen: %u bestiary pictures", unsigned(files_.size()));
    }
    bool indexed_ = false;
    std::map<uint16_t, std::string> files_;
};

// the seven elements' icons, as the game's status page has them (data\global.dar's texture 0x3E94, a sheet of
// icons 24 by 26: these the eighth row's first seven), and the colours that page gives them
std::optional<Picture> ElementIcons() {
    std::vector<uint8_t> bytes;
    std::span<const uint8_t> t;
    if (!kernel::ReadGameFile("D:\\data\\global.dar", bytes) || !DarEntry(bytes, 0x3E94, t, nullptr)) return std::nullopt;
    return Decode(t);
}
constexpr ImU32 kElementTint[7]{IM_COL32(255, 120, 80, 255),  IM_COL32(150, 150, 255, 255), IM_COL32(255, 200, 90, 255),
                                IM_COL32(110, 230, 170, 255), IM_COL32(255, 170, 90, 255),  IM_COL32(120, 160, 255, 255),
                                IM_COL32(200, 120, 255, 255)};

// ---- drawing ----

constexpr ImU32 kInk = IM_COL32(232, 222, 200, 255);
constexpr ImU32 kMuted = IM_COL32(160, 150, 135, 255);
constexpr ImU32 kGold = IM_COL32(222, 184, 100, 255);
constexpr ImU32 kLine = IM_COL32(120, 98, 70, 255);

struct Canvas {
    ImDrawList* dl;
    ImFont* font;
    float w, h, s;  // its size, and a unit: 1 at 480 lines
    void Text(float size, ImVec2 p, ImU32 col, const std::string& t) const {
        dl->AddText(font, size * s, p, col, t.c_str());
    }
    void Centered(float size, float y, ImU32 col, const std::string& t) const {
        ImVec2 sz = font->CalcTextSizeA(size * s, w, 0, t.c_str());
        Text(size, {(w - sz.x) * 0.5f, y}, col, t);
    }
    void Frame() const {
        dl->AddRectFilledMultiColor({0, 0}, {w, h}, IM_COL32(18, 10, 22, 255), IM_COL32(18, 10, 22, 255),
                                    IM_COL32(6, 4, 10, 255), IM_COL32(6, 4, 10, 255));
        float m = 6 * s;
        dl->AddRect({m, m}, {w - m, h - m}, kLine, 0, 0, 1.5f * s);
        dl->AddRect({m + 4 * s, m + 4 * s}, {w - m - 4 * s, h - m - 4 * s}, IM_COL32(70, 55, 40, 255), 0, 0, 1 * s);
    }
    void Hint(const char* t) const { Centered(13, h - 28 * s, kMuted, t); }
};

void DrawMap(const Canvas& c, AreaMap& map, const std::optional<Where>& where) {
    c.Frame();
    const std::vector<Room>* rooms = where ? map.Rooms(where->stage) : nullptr;
    if (!rooms || rooms->empty()) {
        c.Centered(22, c.h * 0.45f, kMuted, "Map");
        c.Hint("Tap for the enemy");
        return;
    }
    struct Shown {
        const Room* room;
        RoomState state;
    };
    std::vector<Shown> shown;
    float l = 1e9f, t = 1e9f, r = -1e9f, b = -1e9f;
    for (const Room& room : *rooms) {
        RoomState st = StateOf(where->stage, room);
        bool here = room.id == where->room;
        if (!st.explored && !here) continue;
        shown.push_back({&room, st});
        for (const Triangle& tr : room.triangles)
            for (const Point& p : {tr.a, tr.b, tr.c}) {
                l = std::min(l, p.x);
                r = std::max(r, p.x);
                t = std::min(t, -p.y);
                b = std::max(b, -p.y);
            }
    }
    if (shown.empty() || r <= l || b <= t) {
        c.Hint("Tap for the enemy");
        return;
    }
    // the whole area's explored rooms in the frame, the map's y up
    const float pad = 24 * c.s, top = 16 * c.s, bottom = 40 * c.s;
    const float scale = std::min((c.w - 2 * pad) / (r - l), (c.h - top - bottom - pad) / (b - t));
    const ImVec2 o{(c.w - (r - l) * scale) * 0.5f - l * scale, top + pad * 0.5f + (c.h - top - bottom - pad - (b - t) * scale) * 0.5f - t * scale};
    auto at = [&](Point p) { return ImVec2{o.x + p.x * scale, o.y - p.y * scale}; };
    const Room* current = nullptr;
    for (const Shown& sh : shown) {
        bool here = sh.room->id == where->room;
        if (here) current = sh.room;
        ImU32 fill = sh.state.type == 0x490   ? IM_COL32(175, 60, 90, here ? 220 : 170)   // save room
                     : sh.state.type == 0x491 ? IM_COL32(60, 140, 160, here ? 220 : 170)  // warp room
                     : here                    ? IM_COL32(70, 120, 230, 230)
                                               : IM_COL32(40, 80, 170, 170);
        for (const Triangle& tr : sh.room->triangles) c.dl->AddTriangleFilled(at(tr.a), at(tr.b), at(tr.c), fill);
        ImU32 edge = here ? IM_COL32(250, 236, 200, 255) : IM_COL32(190, 200, 230, 220);
        for (const auto& [a, e] : sh.room->edges) c.dl->AddLine(at(a), at(e), edge, std::max(1.0f, 1.2f * c.s));
    }
    if (current) {
        Point p = MapPoint(where->pos, current->x, current->y, current->rotation, false);
        Point d = MapPoint({std::sin(where->yaw), std::cos(where->yaw)}, 0, 0, current->rotation, true);
        // the facing's own offset taken back out: rotation 1 and 2 shift the room by 320
        Point d0 = MapPoint({0, 0}, 0, 0, current->rotation, true);
        d = {d.x - d0.x, d.y - d0.y};
        ImVec2 q = at(p);
        float len = std::sqrt(d.x * d.x + d.y * d.y);
        if (len > 0) d = {d.x / len, d.y / len};
        c.dl->AddCircleFilled(q, 7 * c.s, IM_COL32(255, 195, 89, 60));
        c.dl->AddCircleFilled(q, 3.5f * c.s, IM_COL32(255, 218, 140, 255));
        c.dl->AddLine(q, {q.x + d.x * 11 * c.s, q.y - d.y * 11 * c.s}, IM_COL32(255, 228, 170, 255), 2 * c.s);
    }
    c.Hint("Tap for the enemy");
}

// the textures the enemy's page draws with: its picture and the element icons, made once each
struct Art {
    ImTextureID picture = 0;
    uint16_t picture_id = 0;
    float picture_h = 1;  // the part of the picture with anything in it, of its height
    ImTextureID icons = 0;
    float icons_w = 256, icons_h = 256;
};

constexpr const char* kUnknown = "???????";  // the game's (text 0xB31)
constexpr ImU32 kBanner = IM_COL32(28, 40, 150, 255);
constexpr ImU32 kBannerFade = IM_COL32(28, 40, 150, 0);
constexpr ImU32 kScratch = IM_COL32(150, 20, 30, 220);
constexpr ImU32 kWhite = IM_COL32(240, 236, 228, 255);

// a heading as the page has them: a blue band, its words at the right end (at the left, left)
void Banner(const Canvas& c, float x0, float x1, float y, const char* label, bool left = false) {
    const float h = 17 * c.s;
    if (left) {
        c.dl->AddRectFilledMultiColor({x0, y}, {x1, y + h}, kBanner, kBannerFade, kBannerFade, kBanner);
        c.dl->AddLine({x1 - 70 * c.s, y + h * 0.5f}, {x1 - 10 * c.s, y + h * 0.35f}, kScratch, 4 * c.s);
        c.Text(14, {x0 + 30 * c.s, y + 1 * c.s}, kWhite, label);
    } else {
        c.dl->AddRectFilledMultiColor({x0, y}, {x1, y + h}, kBannerFade, kBanner, kBanner, kBannerFade);
        c.dl->AddLine({x0 + 4 * c.s, y + h * 0.4f}, {x0 + 60 * c.s, y + h * 0.6f}, kScratch, 4 * c.s);
        ImVec2 sz = c.font->CalcTextSizeA(14 * c.s, c.w, 0, label);
        c.Text(14, {x1 - sz.x - 4 * c.s, y + 1 * c.s}, kWhite, label);
    }
}

void RightText(const Canvas& c, float size, float x1, float y, ImU32 col, const std::string& t) {
    ImVec2 sz = c.font->CalcTextSizeA(size * c.s, c.w, 0, t.c_str());
    c.Text(size, {x1 - sz.x, y}, col, t);
}

// the words, wrapped to a width
void Wrapped(const Canvas& c, float size, ImVec2 p, float width, ImU32 col, const std::string& t) {
    c.dl->AddText(c.font, size * c.s, p, col, t.c_str(), nullptr, width);
}

void DrawEnemy(const Canvas& c, const Struck& e, const Page& page, const Art& art) {
    c.Frame();
    if (!e.actor) {
        c.Centered(20, c.h * 0.42f, kMuted, "No enemy struck yet");
        c.Hint("Tap for the map");
        return;
    }
    const bool wide = c.w >= c.h * 1.2f;
    const float m = 16 * c.s;
    // the left column: name and HP over the picture; the right one: EXP, weaknesses, tolerances, items, the slain
    const float lx0 = m, lx1 = wide ? c.w * 0.54f : c.w - m;
    const float rx0 = wide ? c.w * 0.57f : m, rx1 = c.w - m;
    float y = m;
    Banner(c, lx0, lx1, y, "Enemy Name", true);
    y += 19 * c.s;
    char number[16] = "";
    if (page.number) std::snprintf(number, sizeof number, "No.%03d ", page.number);
    std::string title = number + (page.name.empty() ? std::string(kUnknown) : page.name);
    if (page.stats) title += " Lv." + std::to_string(page.level);
    c.Text(20, {lx0 + 4 * c.s, y}, kWhite, title);
    y += 28 * c.s;
    Banner(c, lx0, lx1, y, "HP", true);
    y += 19 * c.s;
    c.Text(20, {lx0 + 4 * c.s, y}, kWhite, page.stats ? std::to_string(page.hp) : kUnknown);
    // the enemy as it stands: its HP, as far as the fight shows it
    const float bx0 = lx0 + 110 * c.s, bh = 8 * c.s, by = y + 8 * c.s;
    if (bx0 < lx1 - 40 * c.s) {
        float frac = e.defeated ? 0 : e.max_hp > 0 ? std::clamp(e.hp / e.max_hp, 0.0f, 1.0f) : 0;
        c.dl->AddRectFilled({bx0, by}, {lx1, by + bh}, IM_COL32(40, 20, 25, 255));
        c.dl->AddRectFilled({bx0, by}, {bx0 + (lx1 - bx0) * frac, by + bh}, IM_COL32(200, 40, 50, 255));
        c.dl->AddRect({bx0, by}, {lx1, by + bh}, kLine, 0, 0, 1 * c.s);
        if (e.defeated) c.Text(12, {bx0, by + bh + 2 * c.s}, kGold, "Defeated");
    }
    y += 30 * c.s;
    // the picture, in its own frame (the picture's), as wide as the column lets it be
    const float desc_h = wide ? 62 * c.s : 0;
    float pic_bottom = wide ? c.h - m - desc_h - 8 * c.s : y + (lx1 - lx0) * 0.6f;
    if (art.picture) {
        const float pw = lx1 - lx0, ph = pw * art.picture_h;  // the texture is square; its picture the top part
        float scale = std::min(1.0f, (pic_bottom - y) / ph);
        const float w = pw * scale, h = ph * scale, x = lx0 + (pw - w) * 0.5f;
        c.dl->AddImage(art.picture, {x, y}, {x + w, y + h}, {0, 0}, {1, art.picture_h});
        pic_bottom = y + h;
    } else {  // not known yet: its frame, empty
        c.dl->AddRect({lx0, y}, {lx1, pic_bottom}, kLine, 0, 0, 2 * c.s);
        ImVec2 sz = c.font->CalcTextSizeA(28 * c.s, c.w, 0, "?");
        c.Text(28, {(lx0 + lx1 - sz.x) * 0.5f, (y + pic_bottom - sz.y) * 0.5f}, kMuted, "?");
    }
    // the description, under the picture (or under all of it when narrow)
    auto description = [&](float top, float bottom) {
        c.dl->AddRectFilled({m, top}, {c.w - m, bottom}, IM_COL32(40, 30, 50, 200), 4 * c.s);
        c.dl->AddRect({m, top}, {c.w - m, bottom}, IM_COL32(110, 90, 120, 255), 4 * c.s, 0, 1.5f * c.s);
        std::string t = page.owned ? page.description : "The Bestiary, once found, fills in this page.";
        if (page.owned && !page.named) t = kUnknown;
        Wrapped(c, 14, {m + 10 * c.s, top + 8 * c.s}, c.w - 2 * m - 20 * c.s, kWhite, t);
    };

    float ry = wide ? m : pic_bottom + 10 * c.s;
    // EXP, as the page has it: the word large, its number at the right
    c.Text(22, {rx0 + 20 * c.s, ry - 2 * c.s}, kWhite, "EXP");
    RightText(c, 18, rx1, ry + 2 * c.s, kWhite, page.stats ? std::to_string(page.exp) : kUnknown);
    ry += 26 * c.s;
    auto icons = [&](bool weak) {
        float x = rx1 - 20 * c.s;
        bool any = false;
        if (page.stats)
            for (int i = 6; i >= 0; --i) {
                const bool shown = weak ? page.marks[i] == -1 : page.marks[i] >= 1;
                if (!shown) continue;
                any = true;
                if (art.icons) {
                    const int cell = 70 + i;  // the sheet's cells, 24 by 26, ten to a row
                    const float u0 = (24 * (cell % 10) + 2) / art.icons_w, v0 = (26 * (cell / 10) + 2) / art.icons_h;
                    const float u1 = u0 + 21 / art.icons_w, v1 = v0 + 22 / art.icons_h;
                    c.dl->AddImage(art.icons, {x, ry}, {x + 19 * c.s, ry + 20 * c.s}, {u0, v0}, {u1, v1}, kElementTint[i]);
                }
                x -= 22 * c.s;
            }
        if (!page.stats) RightText(c, 16, rx1, ry, kWhite, kUnknown);
        else if (!any) RightText(c, 16, rx1, ry, kMuted, "---");
        ry += 24 * c.s;
    };
    Banner(c, rx0, rx1, ry, "Weakness");
    ry += 19 * c.s;
    icons(true);
    Banner(c, rx0, rx1, ry, "Tolerance");
    ry += 19 * c.s;
    icons(false);
    auto item = [&](int i) {
        std::string t;
        if (!page.owned || !page.item_known[i]) t = page.items[i] == 0 && page.owned ? "---" : kUnknown;
        else if (page.items[i] < 0) t = std::to_string(-page.items[i]) + " Gold";
        else if (page.items[i] == 0) t = "---";
        else t = page.item_names[i].empty() ? kUnknown : page.item_names[i];
        c.Text(16, {rx0 + 30 * c.s, ry}, kWhite, t);
        ry += 20 * c.s;
    };
    Banner(c, rx0, rx1, ry, "Item Dropped");
    ry += 19 * c.s;
    item(0);
    item(1);
    ry += 4 * c.s;
    Banner(c, rx0, rx1, ry, "Steal");
    ry += 19 * c.s;
    item(2);
    ry += 4 * c.s;
    Banner(c, rx0, rx1, ry, "# Defeated");
    ry += 19 * c.s;
    RightText(c, 16, rx1, ry, kWhite, page.owned ? std::to_string(page.kills) : kUnknown);
    ry += 26 * c.s;
    if (wide) description(c.h - 34 * c.s - desc_h + 14 * c.s, c.h - 34 * c.s);
    else if (ry + 50 * c.s < c.h - 30 * c.s) description(ry, std::min(c.h - 34 * c.s, ry + 90 * c.s));
    c.Hint("Tap for the map");
}

// ---- the surface, its thread and OpenGL ES ----

std::mutex g_lock;
ANativeWindow* g_window = nullptr;  // the surface, its thread's to draw on
float g_density = 1;
std::thread g_thread;
std::atomic<bool> g_run{false};
std::atomic<int> g_view{0};  // 0 the map, 1 the enemy

const char* kVertex = R"(#version 300 es
uniform mat4 proj;
layout(location = 0) in vec2 pos;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec4 col;
out vec2 v_uv;
out vec4 v_col;
void main() { v_uv = uv; v_col = col; gl_Position = proj * vec4(pos, 0, 1); }
)";
const char* kFragment = R"(#version 300 es
precision mediump float;
uniform sampler2D tex;
in vec2 v_uv;
in vec4 v_col;
out vec4 o;
void main() { o = v_col * texture(tex, v_uv); }
)";

GLuint Shader(GLenum type, const char* src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    return s;
}

void Run(ANativeWindow* window) {
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    eglInitialize(display, nullptr, nullptr);
    const EGLint config_attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                                   EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
    EGLConfig config;
    EGLint n = 0;
    if (!eglChooseConfig(display, config_attrs, &config, 1, &n) || n < 1) {
        LOGE("second screen: no EGL config");
        return;
    }
    const EGLint ctx_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctx_attrs);
    EGLSurface surface = eglCreateWindowSurface(display, config, window, nullptr);
    if (context == EGL_NO_CONTEXT || surface == EGL_NO_SURFACE || !eglMakeCurrent(display, surface, surface, context)) {
        LOGE("second screen: EGL failed (%x)", eglGetError());
        return;
    }
    GLuint program = glCreateProgram();
    glAttachShader(program, Shader(GL_VERTEX_SHADER, kVertex));
    glAttachShader(program, Shader(GL_FRAGMENT_SHADER, kFragment));
    glLinkProgram(program);
    GLint proj_at = glGetUniformLocation(program, "proj");

    // its own font atlas and draw list data: no ImGui context of its own
    ImFontAtlas atlas;
    ImFont* font = nullptr;
    for (const char* f : {"/system/fonts/NotoSerif-Bold.ttf", "/system/fonts/NotoSerif-Regular.ttf"}) {
        if (font) break;
        if (std::FILE* probe = std::fopen(f, "rb")) {
            std::fclose(probe);
            font = atlas.AddFontFromFileTTF(f, 48);
        }
    }
    if (!font) font = atlas.AddFontDefault();
    unsigned char* pixels;
    int tw, th;
    atlas.GetTexDataAsRGBA32(&pixels, &tw, &th);
    GLuint font_tex;
    glGenTextures(1, &font_tex);
    glBindTexture(GL_TEXTURE_2D, font_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tw, th, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    atlas.SetTexID((ImTextureID)(intptr_t)font_tex);
    ImDrawListSharedData shared;
    shared.Font = font;
    shared.FontSize = font->FontSize;
    shared.FontScale = 1;
    shared.TexUvWhitePixel = atlas.TexUvWhitePixel;
    shared.TexUvLines = atlas.TexUvLines;
    shared.CurveTessellationTol = 1.25f;
    shared.SetCircleTessellationMaxError(0.3f);
    shared.InitialFlags = ImDrawListFlags_AntiAliasedLines | ImDrawListFlags_AntiAliasedFill | ImDrawListFlags_AllowVtxOffset;
    ImDrawList dl(&shared);

    GLuint vao, vbo, ibo;
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glGenBuffers(1, &ibo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    // the vertices from the first of a command's (its VtxOffset: a list past 65536 of them, ImDrawIdx being 16 bits)
    auto attribs = [](unsigned first) {
        const size_t at = first * sizeof(ImDrawVert);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(ImDrawVert), (void*)(at + offsetof(ImDrawVert, pos)));
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(ImDrawVert), (void*)(at + offsetof(ImDrawVert, uv)));
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(ImDrawVert), (void*)(at + offsetof(ImDrawVert, col)));
    };

    auto upload = [](const Picture& p) {
        GLuint t;
        glGenTextures(1, &t);
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, p.w, p.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, p.rgba.data());
        return t;
    };

    AreaMap map;
    EnemyWatch enemies;
    Pictures pictures;
    Records records;
    Art art;
    bool icons_tried = false;
    Page page;
    int page_frame = 0;
    LOGI("second screen: drawing on %dx%d", ANativeWindow_getWidth(window), ANativeWindow_getHeight(window));
    while (g_run.load()) {
        auto start = std::chrono::steady_clock::now();
        EGLint w = 0, h = 0;
        eglQuerySurface(display, surface, EGL_WIDTH, &w);
        eglQuerySurface(display, surface, EGL_HEIGHT, &h);
        std::optional<Where> where = mem::Base() ? Hector() : std::nullopt;
        if (mem::Base()) enemies.Update(where ? &*where : nullptr);

        shared.ClipRectFullscreen = ImVec4(0, 0, float(w), float(h));
        dl._ResetForNewFrame();
        dl.PushTextureID(atlas.TexID);
        dl.PushClipRectFullScreen();
        Canvas c{&dl, font, float(w), float(h), std::min(w, h) / 480.0f};
        if (g_view.load() == 0) {
            DrawMap(c, map, where);
        } else {
            const Struck& e = enemies.Last();
            // the page read again twice a second (the game's records change as the fight goes)
            if (mem::Base() && e.actor && (page_frame++ % 15 == 0 || page.name.empty() != e.name.empty()))
                page = BestiaryPage(records, e.type, e.name);
            if (!e.actor) page = {};
            if (!icons_tried && mem::Base()) {
                icons_tried = true;
                if (auto icons = ElementIcons()) {
                    art.icons = (ImTextureID)(intptr_t)upload(*icons);
                    art.icons_w = float(icons->w);
                    art.icons_h = float(icons->h);
                }
            }
            // its picture, once the page shows it
            const uint16_t want = page.owned && page.named ? page.picture : 0;
            if (want != art.picture_id) {
                if (art.picture) {
                    GLuint t = GLuint(intptr_t(art.picture));
                    glDeleteTextures(1, &t);
                }
                art.picture = 0;
                art.picture_id = want;
                if (auto p = pictures.Get(want)) {
                    int rows = 0;  // down to its last row with anything in it
                    for (int yy = 0; yy < p->h; ++yy)
                        for (int xx = 0; xx < p->w; ++xx)
                            if (p->rgba[(size_t(yy) * p->w + xx) * 4 + 3]) rows = yy + 1;
                    art.picture = (ImTextureID)(intptr_t)upload(*p);
                    art.picture_h = rows ? float(rows) / p->h : 1.0f;
                }
            }
            DrawEnemy(c, e, page, art);
        }

        glViewport(0, 0, w, h);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_SCISSOR_TEST);
        glUseProgram(program);
        const float proj[16] = {2.0f / w, 0, 0, 0, 0, -2.0f / h, 0, 0, 0, 0, -1, 0, -1, 1, 0, 1};
        glUniformMatrix4fv(proj_at, 1, GL_FALSE, proj);
        glBindVertexArray(vao);
        glBindBuffer(GL_ARRAY_BUFFER, vbo);
        glBufferData(GL_ARRAY_BUFFER, dl.VtxBuffer.Size * sizeof(ImDrawVert), dl.VtxBuffer.Data, GL_STREAM_DRAW);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, dl.IdxBuffer.Size * sizeof(ImDrawIdx), dl.IdxBuffer.Data, GL_STREAM_DRAW);
        for (const ImDrawCmd& cmd : dl.CmdBuffer) {
            if (!cmd.ElemCount) continue;
            glScissor(int(cmd.ClipRect.x), int(h - cmd.ClipRect.w), int(cmd.ClipRect.z - cmd.ClipRect.x),
                      int(cmd.ClipRect.w - cmd.ClipRect.y));
            glBindTexture(GL_TEXTURE_2D, GLuint(intptr_t(cmd.GetTexID())));
            attribs(cmd.VtxOffset);
            glDrawElements(GL_TRIANGLES, cmd.ElemCount, sizeof(ImDrawIdx) == 2 ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT,
                           (void*)(intptr_t)(cmd.IdxOffset * sizeof(ImDrawIdx)));
        }
        eglSwapBuffers(display, surface);
        std::this_thread::sleep_until(start + std::chrono::milliseconds(33));
    }
    dl._ClearFreeMemory();
    eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroySurface(display, surface);
    eglDestroyContext(display, context);
}

void Stop() {
    g_run = false;
    if (g_thread.joinable()) g_thread.join();
    if (g_window) ANativeWindow_release(g_window);
    g_window = nullptr;
}

}  // namespace

extern "C" JNIEXPORT void JNICALL Java_io_github_illum1nerdi_miasma_GameActivity_secondSurface(JNIEnv* env, jclass,
                                                                                               jobject surface, jint,
                                                                                               jint, jfloat density) {
    std::lock_guard lock(g_lock);
    Stop();
    if (!surface) return;
    g_window = ANativeWindow_fromSurface(env, surface);
    g_density = density;
    if (!g_window) return;
    g_run = true;
    g_thread = std::thread(Run, g_window);
}

extern "C" JNIEXPORT void JNICALL Java_io_github_illum1nerdi_miasma_GameActivity_secondTap(JNIEnv*, jclass, jfloat,
                                                                                            jfloat) {
    g_view = g_view.load() ^ 1;
}
#endif
