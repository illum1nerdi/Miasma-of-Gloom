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

void DrawEnemy(const Canvas& c, const Struck& e) {
    c.Frame();
    if (!e.actor) {
        c.Centered(20, c.h * 0.42f, kMuted, "No enemy struck yet");
        c.Hint("Tap for the map");
        return;
    }
    const float x = 28 * c.s;
    float y = 24 * c.s;
    c.Text(26, {x, y}, kGold, e.name.empty() ? "????" : e.name);
    y += 40 * c.s;
    // HP: the bar as the enemy stands, its numbers unknown
    const float bw = c.w - 2 * x, bh = 12 * c.s;
    float frac = e.max_hp > 0 ? std::clamp(e.hp / e.max_hp, 0.0f, 1.0f) : 0;
    c.dl->AddRectFilled({x, y}, {x + bw, y + bh}, IM_COL32(40, 20, 25, 255));
    c.dl->AddRectFilled({x, y}, {x + bw * frac, y + bh}, IM_COL32(200, 40, 50, 255));
    c.dl->AddRect({x, y}, {x + bw, y + bh}, kLine, 0, 0, 1 * c.s);
    y += bh + 6 * c.s;
    c.Text(15, {x, y}, e.defeated ? kGold : kMuted, e.defeated ? "Defeated" : "HP ????");
    y += 34 * c.s;
    const char* rows[][2] = {{"Level", "????"}, {"HP", "????"}, {"EXP", "????"}, {"Strong", "????"},
                             {"Weak", "????"},  {"Drop", "????"},  {"Steal", "????"}};
    for (auto& row : rows) {
        c.Text(17, {x, y}, kMuted, row[0]);
        c.Text(17, {x + 120 * c.s, y}, kInk, row[1]);
        y += 26 * c.s;
        c.dl->AddLine({x, y - 4 * c.s}, {c.w - x, y - 4 * c.s}, IM_COL32(60, 48, 40, 255), 1);
    }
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

    AreaMap map;
    EnemyWatch enemies;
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
        if (g_view.load() == 0) DrawMap(c, map, where);
        else DrawEnemy(c, enemies.Last());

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
