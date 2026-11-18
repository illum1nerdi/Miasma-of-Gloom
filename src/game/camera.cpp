// The play camera on a boom (1.15): the player's heading and pitch are always the ones shown, and near a wall the
// camera comes in along the boom toward Hector instead of being held, slid or swung by the wall. legacy_camera gives
// the game's own camera back, bit for bit: then the hooks here call the originals and nothing else runs.
//
// The play camera (the object kPlayCallback is set on, which is its own view; telemetry.cpp PlayCamera) is updated
// once a frame by sub_00303490, which turns its heading (+0x1E4) and pitch (+0x1E0) by the stick, eases its boom's
// length (+0x260) out 5% a frame toward the length it wants, puts the camera on the boom from its target (+0x220,
// Hector's point) and then tests that against the room in two passes, sub_00301FE0 and sub_00302220. Those tests
// move the camera along the walls' normals, swing it sideways and up about Hector, and on some results make the
// heading and pitch over from where the camera ended up (sub_00302360, sub_00302430): the turn the player made is
// undone, and the camera stays stuck where the wall left it. The position it shows (+0x1F0) is eased 20% a frame
// toward the tested one and never tested itself, which is how it ends up inside walls while it catches up.
// (scratch-glyphs/camera: update-303490.md maps the update block by block.)
//
// Here, for the play camera alone (not the lock-on camera, which has a collision of its own, nor story scenes):
// - both collision passes find nothing, so the game's bookkeeping goes on as it is (the stick, the mouse, the camera
//   following behind a running Hector, recentring, the scripts' requests) and its angles are never made over from a
//   position. The first pass's entry keeps the boom's length the game wants this frame.
// - in the camera update's hook (game/warp.cpp), before the view's matrices are made from it, the camera is put on
//   the boom from the angles, the boom tested with the game's own segment test (sub_002FEFC0) from where Hector
//   stands out, and where it meets a wall the camera stands on the boom short of it. The update runs after that hook,
//   and the view's matrices made in it are the ones the room is drawn with next: a turn of the mouse shows whole in the
//   first frame drawn after the pad read that took it (measured: the game's own camera started on it a frame later,
//   with a fifth of it, and was most of the way there ten frames on).
//   What it writes is the position this frame (+0x210), the position shown (+0x1F0 and the view's +0x40), the look-at
//   (+0x200, the view's +0x30 and +0x80) and the boom's length (+0x260), so the game eases the boom back out from where
//   it really is: in at once, out at the game's 5% a frame.
// - the "crammed in combat" timer (+0x2B0) is held at 0: within 300 of Hector with enemies about for 1.5 s, the game
//   swings the camera round behind him, which a camera that comes in to the walls would set off all the time.
//
// Two eases stand in for the game's 20% a frame of the position shown, which smoothed Hector's own steps, jumps and
// landings as well as the camera's turns. The boom hangs from an anchor eased toward Hector's point (kAnchorTime), and
// the angles shown are eased toward the ones the game wants: the stick's, the follow's and the recentring's changes
// at the game's own rate (kStickTime), the mouse's at mouse_smoothing's (0 none: the picture turns as far as the mouse
// in the frame it moved). The anchor and the stick's ease go by the game's frames, as Hector and the stick move by
// them (the game plays a sixtieth of a second each frame, slower on a PC that draws fewer, two or four times as many a
// second sped up); the mouse's by the PC's clock, as the hand does.
//
// Hector see-through with the camera on him: while the boom is short, characters' draws are faded by their depth
// (widescreen.cpp, BoomFade).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <string>

#include "common/release.h"
#include "core/log.h"
#include "cpu/x86_ops.h"
#include "kernel/memory.h"
#include "xdk/d3d8.h"

bool PlayerPose(float pos[3], float& yaw);  // telemetry.cpp: Hector's position and facing

// the settings (game_info.cpp; the in-game menu, menu.cpp)
bool g_legacy_camera = false;     // the game's own camera, its collision as it was
uint32_t g_mouse_smoothing = 0;   // the mouse's turn eased over this many 1.5 ms (0 none, 50 75 ms, 100 150 ms)

X86_EXTERN_FUNC(CV_ORIGINAL(CV_CAMERA_MOVE));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_CAMERA_SIGHT));
X86_EXTERN_FUNC(CV_ORIGINAL(CV_SEGMENT));

namespace {

constexpr float kPi = 3.14159265f;

// the play camera's fields (update-303490.md)
constexpr uint32_t kViewLook = 0x30, kViewEye = 0x40, kViewLook2 = 0x80;  // the view's, the play camera's own
constexpr uint32_t kCallback = 0x1D0;
constexpr uint32_t kPitch = 0x1E0, kHeading = 0x1E4;
constexpr uint32_t kShown = 0x1F0, kShownLook = 0x200, kPlaced = 0x210, kTarget = 0x220;
constexpr uint32_t kPitchMost = 0x244, kPitchLeast = 0x248;  // about 0.044 (level) and -0.785 (45 degrees down)
constexpr uint32_t kLength = 0x260;
constexpr uint32_t kCrammed = 0x2B0;
constexpr uint32_t kSceneBits = 0x20000 | 0x8000;  // a story scene, a room change loading (telemetry.cpp)
constexpr uint32_t kWalls = 0xF000000;              // the segment test's mask, the camera's own

// The anchor and the stick's turn eased with a time constant of 75 ms, the game's 20% a frame (1 - exp(-1/60 / 0.075)
// is 0.199): a sixtieth of a second each frame the game plays
constexpr float kFrame = 1.0f / 60.0f, kAnchorTime = 0.075f, kStickTime = 0.075f;
// past this the anchor is not eased but put on Hector's point: a warp, a door's other side
constexpr float kAnchorJump = 400.0f;
// The camera keeps kGap from a wall behind it (across the wall: further along a boom that meets it at a slant, at
// most three times), and stands at least kShortest from where Hector stands. A wall beside it is kept kSide away
// across, as the view's near plane is 64 ahead of the camera (the int at 0x012FC228 in the USA release, which
// sub_00012CD0 makes the clip matrix with) and its corners reach some 80 out to the sides at 16:9: nearer, a wall the
// camera slides along would be cut open by it
constexpr float kGap = 24.0f, kShortest = 30.0f, kSide = 80.0f;
// the camera's point further off Hector than this across the floor (a scripted point, a bone of his in some states):
// the boom is tested from the point itself
constexpr float kOffHector = 200.0f;
// the look-at at least this far ahead of the camera, along the boom: right on Hector, a camera at his point still
// looks the way the angles say
constexpr float kLookAhead = 100.0f;
// the characters fade (BoomFade) while the boom is shorter than this: their nearest parts then come within the fade's
// start (widescreen.cpp kFadeFar, 320) with an arm or a blade out a little toward the camera
constexpr float kFadeLength = 480.0f;

struct Vec {
    float x = 0, y = 0, z = 0;
    Vec operator+(const Vec& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec operator-(const Vec& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec operator*(float k) const { return {x * k, y * k, z * k}; }
};
float Dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Length(const Vec& v) { return std::sqrt(Dot(v, v)); }
bool Finite(const Vec& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
float Wrap(float a) { return std::remainder(a, 2 * kPi); }

template <typename T>
T Get(const uint8_t* base, uint32_t va) {
    T v;
    std::memcpy(&v, base + va, sizeof(v));
    return v;
}
template <typename T>
void Put(uint8_t* base, uint32_t va, T v) {
    std::memcpy(base + va, &v, sizeof(v));
}
Vec GetVec(const uint8_t* base, uint32_t va) { return Get<Vec>(base, va); }
void PutVec(uint8_t* base, uint32_t va, const Vec& v) { Put(base, va, v); }  // x, y, z: the w after them kept

// a position set somewhere else: more than a unit away. The update's pull back of a camera past its boom (block R)
// moves it by a rounding's worth when the distance is a hair over
bool Moved(const Vec& now, const Vec& was) { return !(Length(now - was) < 1.0f); }

// an angle as the camera keeps one: 0 or a normal number (a pointer read as a float is a denormal one: telemetry.cpp)
bool Angle(float v) {
    int kind = std::fpclassify(v);
    return (kind == FP_ZERO || kind == FP_NORMAL) && std::fabs(v) < 1000.0f;
}

// the play camera, by the pointers kPlayCallback marks it by (telemetry.cpp PlayCamera); not the lock-on camera, the
// title's or the map's. Menus and message boxes count: the boom stays as it was behind them
uint32_t PlayCameraObject(const uint8_t* base) {
    auto ok = [](uint32_t va, uint32_t bytes) {
        return va >= 0x10000 && mem::IsCommitted(va) && mem::IsCommitted(va + bytes - 1);
    };
    if (!ok(cv::kCameraDescriptor, 4) || !ok(cv::kCameraView, 4)) return 0;
    uint32_t cam = Get<uint32_t>(base, cv::kCameraDescriptor);
    if (!cam || Get<uint32_t>(base, cv::kCameraView) != cam || !ok(cam, 0x2C0)) return 0;
    if (Get<uint32_t>(base, cam + kCallback) != cv::kPlayCallback) return 0;
    if (!Angle(Get<float>(base, cam + kHeading)) || !Angle(Get<float>(base, cam + kPitch))) return 0;
    return cam;
}

bool Story(const uint8_t* base) {
    return mem::IsCommitted(cv::kScene) && (Get<uint32_t>(base, cv::kScene) & kSceneBits);
}

struct Boom {
    bool placed = false;    // the last camera update's hook put the camera on the boom
    bool updated = false;   // the game's update ran since that hook
    bool skipped = false;   // and ran under the boom: its collision passes skipped
    bool cut = false;       // something set the camera apart from the boom (a script, a reset): begun again
    uint32_t cam = 0;
    float wanted = 0;       // the boom's length the game wants, at the update's first collision pass
    Vec anchor;
    Vec at;                 // the position put at +0x210 by the hook
    Vec sight;              // the position the update left at +0x210 (its second pass's)
    float heading = 0, pitch = 0;          // the wanted angles as last taken
    float lag_h = 0, lag_p = 0;            // the angles shown behind them: the stick's, the follow's, the recentring's
    float mouse_h = 0, mouse_p = 0;        // and the mouse's
    std::chrono::steady_clock::time_point clock{};
    float mouse_turn = 0, mouse_rise = 0;  // the mouse's turn given the camera since the hook (BoomMouse)
} g_boom;

// what tests read (BoomJson), and the fade (BoomFade), from other threads
struct Report {
    bool on = false, hit = false;
    float wanted = 0, length = 0, heading = 0, pitch = 0, want_heading = 0, want_pitch = 0;
    Vec anchor, eye;
    uint32_t frames = 0, hits = 0, snaps = 0, casts = 0;
    uint32_t frame = 0;  // the frame it was placed in (d3d::Swaps)
};
std::mutex g_report_m;
Report g_report;
std::atomic<bool> g_fade{false};

// a cdecl game function, its arguments and a return address put below the caller's stack; its eax (warp.cpp's Call)
uint32_t Call(X86Context& ctx, uint8_t* base, void (*f)(X86Context&, uint8_t*), std::initializer_list<uint32_t> args) {
    X86Context call = ctx;
    call.esp = ctx.esp - 256;
    uint32_t at = call.esp, zero = 0;
    std::memcpy(base + at, &zero, 4);
    for (uint32_t a : args) std::memcpy(base + (at += 4), &a, 4);
    f(call, base);
    return call.eax;
}

// The game's segment test, sub_002FEFC0(out, from, to, mask): 0 when nothing of the room lies between from and to.
// On a hit, out is the move that takes to back onto the wall's plane along its normal, 2 units out from it (a second
// ray along the wall can shorten it at a corner). The vectors go on the guest stack above the call's own frame.
struct Segment {
    X86Context& ctx;
    uint8_t* base;
    uint32_t casts = 0;
    bool Hit(const Vec& from, const Vec& to, Vec& out) {
        uint32_t at = (ctx.esp - 176) & ~15u;  // out, from, to: 16 bytes each, w 1
        const float one = 1.0f, zero[4] = {};
        std::memcpy(base + at, zero, 16);
        PutVec(base, at + 16, from);
        Put(base, at + 28, one);
        PutVec(base, at + 32, to);
        Put(base, at + 44, one);
        casts++;
        bool hit = Call(ctx, base, CV_ORIGINAL(CV_SEGMENT), {at, at + 16, at + 32, kWalls}) != 0;
        out = GetVec(base, at);
        return hit && Finite(out);
    }
};

// how far from `from` toward `to` the camera can stand with kGap between it and the first wall past it: the whole way
// when the segment kGap longer meets none. The wall's plane from the test's answer, where the segment meets it;
// tested again there (a corner, a second wall), at most three times, then by halves
float FreeLength(Segment& s, const Vec& from, const Vec& to, bool& hit) {
    Vec span = to - from;
    float whole = Length(span);
    hit = false;
    if (whole < 1.0f) return whole;
    Vec u = span * (1.0f / whole);
    Vec out;
    float reach = whole;  // the length tested last, less the gap
    for (int i = 0; i < 3; i++) {
        Vec end = from + u * (reach + kGap);
        if (!s.Hit(from, end, out)) return reach;
        hit = true;
        float n = Length(out);
        if (n < 1e-3f) break;
        Vec normal = out * (1.0f / n);
        float across = Dot(u, normal);  // negative: the boom goes into the wall
        if (across > -0.05f) break;     // along the wall: no plane to go by
        Vec on = end + out - normal * 2.0f;  // a point of the wall's plane
        float t = Dot(on - from, normal) / across;  // along the boom to the plane
        if (!(t > 0) || t > reach + kGap) break;
        float next = std::min(reach, t - kGap / std::max(-across, 0.33f));
        if (next <= 0) return 0;
        reach = next;
    }
    // by halves: lo free, hi not
    float lo = 0, hi = reach;
    for (int i = 0; i < 6; i++) {
        float mid = (lo + hi) * 0.5f;
        if (s.Hit(from, from + u * (mid + kGap), out)) hi = mid;
        else lo = mid;
    }
    hit = true;
    return lo;
}

}  // namespace

// TurnPlayCamera (telemetry.cpp): the mouse's turn, as given the wanted angles in the camera update's hook
void BoomMouse(float turn, float rise) {
    g_boom.mouse_turn += turn;
    g_boom.mouse_rise += rise;
}

// In the camera update's hook (game/warp.cpp), before the view's matrices are made: the camera on the boom
void BoomCameraFrame(X86Context& ctx, uint8_t* base) {
    Boom& b = g_boom;
    float mouse_turn = b.mouse_turn, mouse_rise = b.mouse_rise;
    b.mouse_turn = b.mouse_rise = 0;
    bool updated = b.updated, skipped = b.skipped;
    b.updated = false;
    auto now = std::chrono::steady_clock::now();
    float dt = b.clock == std::chrono::steady_clock::time_point{}
                   ? kFrame
                   : std::chrono::duration<float>(now - b.clock).count();
    b.clock = now;
    dt = std::clamp(dt, 0.0f, 0.05f);
    auto off = [&] {
        b.placed = false;
        g_fade = false;
        std::lock_guard lock(g_report_m);
        g_report.on = false;
    };
    uint32_t cam = PlayCameraObject(base);
    // A story scene (or a room loading) has the game's own camera, but an update just made under the boom is placed
    // still, or it would show untested for a frame
    if (g_legacy_camera || !cam || (Story(base) && !(updated && skipped && cam == b.cam)) ||
        ctx.esp < 0x10000 || !mem::IsCommitted(ctx.esp - 512))
        return off();
    Vec target = GetVec(base, cam + kTarget);
    float heading = Get<float>(base, cam + kHeading), pitch = Get<float>(base, cam + kPitch);
    float least = Get<float>(base, cam + kPitchLeast), most = Get<float>(base, cam + kPitchMost);
    if (!Finite(target) || !std::isfinite(least) || !std::isfinite(most) || least > most) return off();
    bool kept = b.placed && cam == b.cam && std::isfinite(b.wanted) && b.wanted > 0;
    float wanted = kept ? b.wanted : Get<float>(base, cam + kLength);
    if (!std::isfinite(wanted) || wanted <= 0) return off();
    // the position set apart from the boom between the update and this hook (a reset, as a room starts)
    if (updated && skipped && Moved(GetVec(base, cam + kPlaced), b.sight)) b.cut = true;
    bool snap = !b.placed || cam != b.cam || b.cut || (updated && !skipped);
    b.cut = false;
    b.cam = cam;
    b.wanted = wanted;

    // the angles: what the game wants (its pitch held within its bounds, as its update holds it), and those shown
    float rise_before = std::clamp(pitch - mouse_rise, least, most), rise_now = std::clamp(pitch, least, most);
    float stick_keep = std::exp(-kFrame / kStickTime);
    float mouse_time = std::min<uint32_t>(g_mouse_smoothing, 100) * 0.0015f;
    float mouse_keep = mouse_time > 0 ? std::exp(-dt / mouse_time) : 0.0f;
    if (snap) {
        b.lag_h = b.lag_p = b.mouse_h = b.mouse_p = 0;
    } else {
        b.lag_h = (b.lag_h + Wrap(heading - mouse_turn - b.heading)) * stick_keep;
        b.lag_p = (b.lag_p + rise_before - b.pitch) * stick_keep;
        b.mouse_h = (b.mouse_h + mouse_turn) * mouse_keep;
        b.mouse_p = (b.mouse_p + rise_now - rise_before) * mouse_keep;
    }
    // a turn the shown angles would take a long while to catch (a script's, a recentring at its start): at once
    if (std::fabs(b.lag_h + b.mouse_h) > kPi / 2 || std::fabs(b.lag_p + b.mouse_p) > kPi / 2) {
        b.lag_h = b.lag_p = b.mouse_h = b.mouse_p = 0;
        snap = true;
    }
    b.heading = heading;
    b.pitch = rise_now;
    float h = Wrap(heading - b.lag_h - b.mouse_h), p = std::clamp(rise_now - b.lag_p - b.mouse_p, least, most);

    // the anchor the boom hangs from
    if (snap || Length(target - b.anchor) > kAnchorJump || !Finite(b.anchor)) b.anchor = target;
    else b.anchor = b.anchor + (target - b.anchor) * (1 - std::exp(-kFrame / kAnchorTime));

    // The boom, tested from where Hector stands at the height of his point (where he is is in the open: the point the
    // camera looks at can lie off him, by 40 and more, and against a wall it was inside a pillar's edge, where every
    // segment from it met the pillar at once) to where the camera would stand, and to kSide either side of it across:
    // the camera comes in as far as the nearest of the three needs
    Vec from = target;
    float pose[3], facing;
    if (PlayerPose(pose, facing) && std::hypot(pose[0] - target.x, pose[2] - target.z) < kOffHector)
        from = {pose[0], target.y, pose[2]};
    Vec dir{std::sin(h) * std::cos(p), std::sin(p), std::cos(h) * std::cos(p)};
    Vec want = b.anchor + dir * wanted, side{std::cos(h) * kSide, 0, -std::sin(h) * kSide};
    Segment seg{ctx, base};
    bool hit = false;
    float part = 1;  // of the way from where the boom is tested from to the camera wanted
    for (const Vec& end : {want, want + side, want - side}) {
        bool met = false;
        float whole = Length(end - from), free = FreeLength(seg, from, end, met);
        if (met && whole > 1.0f) part = std::min(part, free / whole);
        hit |= met;
    }
    Vec eye = want;
    if (hit) {
        float whole = Length(want - from);
        eye = from + (want - from) * std::max(part, std::min(kShortest, whole) / std::max(whole, 1.0f));
    }
    float length = Length(eye - b.anchor);
    Vec look = eye - dir * std::max(length, kLookAhead);

    PutVec(base, cam + kPlaced, eye);
    PutVec(base, cam + kShown, eye);
    PutVec(base, cam + kViewEye, eye);
    PutVec(base, cam + kShownLook, look);
    PutVec(base, cam + kViewLook, look);
    PutVec(base, cam + kViewLook2, look);
    if (hit) Put(base, cam + kLength, length);
    Put(base, cam + kCrammed, 0.0f);
    b.at = eye;
    b.placed = true;
    g_fade = Length(eye - target) < kFadeLength;

    std::lock_guard lock(g_report_m);
    Report& r = g_report;
    r.on = true;
    r.hit = hit;
    r.wanted = wanted;
    r.length = Length(eye - target);
    r.heading = h;
    r.pitch = p;
    r.want_heading = heading;
    r.want_pitch = rise_now;
    r.anchor = b.anchor;
    r.eye = eye;
    r.frames++;
    r.frame = d3d::Swaps();
    r.hits += hit;
    r.snaps += snap;
    r.casts += seg.casts;
}

// the characters faded by depth near the lens (widescreen.cpp): the boom is placed and short
bool BoomFade() { return g_fade.load(std::memory_order_relaxed); }

// "boom" of the game state (telemetry.cpp): on (the camera on the boom this frame), the boom's length the game wants
// and the camera's distance from Hector's point, whether a wall shortened it this frame, the angles shown and wanted
// (heading, pitch, radians: the game's +0x1E4 and +0x1E0), the anchor and the camera's position, and counts since the
// start: frames placed, those a wall shortened, those begun again (snaps), segment tests; "at", the frame it was last
// placed in
std::string BoomJson() {
    Report r;
    {
        std::lock_guard lock(g_report_m);
        r = g_report;
    }
    char b[512];
    std::snprintf(b, sizeof(b),
                  "{\"on\":%s,\"hit\":%s,\"wanted\":%.1f,\"length\":%.1f,\"heading\":%.4f,\"pitch\":%.4f,"
                  "\"want_heading\":%.4f,\"want_pitch\":%.4f,\"anchor\":[%.1f,%.1f,%.1f],\"eye\":[%.1f,%.1f,%.1f],"
                  "\"frames\":%u,\"hits\":%u,\"snaps\":%u,\"casts\":%u,\"fade\":%s,\"at\":%u}",
                  r.on ? "true" : "false", r.hit ? "true" : "false", r.wanted, r.length, r.heading, r.pitch,
                  r.want_heading, r.want_pitch, r.anchor.x, r.anchor.y, r.anchor.z, r.eye.x, r.eye.y, r.eye.z,
                  r.frames, r.hits, r.snaps, r.casts, BoomFade() ? "true" : "false", r.frame);
    return b;
}

// The update's first collision pass, sub_00301FE0(camera, &out, radius) with the position wanted in edi: under the
// boom it finds nothing, the position left as it was (out is that position's own place in the update), status 0.
// Its entry has the boom's length the game wants this frame, eased by then.
X86_FUNC(CV_HOOK(CV_CAMERA_MOVE)) {
    Boom& b = g_boom;
    uint32_t cam = Get<uint32_t>(base, ctx.esp + 4), out = Get<uint32_t>(base, ctx.esp + 8);
    b.updated = true;
    b.skipped = !g_legacy_camera && cam && cam == PlayCameraObject(base) && !Story(base);
    if (!b.skipped) {
        CV_ORIGINAL(CV_CAMERA_MOVE)(ctx, base);
        return;
    }
    b.wanted = Get<float>(base, cam + kLength);
    // a script's request or a reset since the hook set the position apart from the boom (sub_00303250: the lock-on
    // camera's hand back, a scene's shot)
    if (b.placed && cam == b.cam && Moved(GetVec(base, cam + kPlaced), b.at)) b.cut = true;
    if (out != ctx.edi) std::memmove(base + out, base + ctx.edi, 16);
    ctx.eax = 0;
    ctx.esp += 4;  // its ret: the caller takes the arguments off
}

// and its second, sub_00302220(&out, &position, &before, radius): nothing found, out the position as it was
X86_FUNC(CV_HOOK(CV_CAMERA_SIGHT)) {
    Boom& b = g_boom;
    if (!b.skipped) {
        CV_ORIGINAL(CV_CAMERA_SIGHT)(ctx, base);
        return;
    }
    uint32_t out = Get<uint32_t>(base, ctx.esp + 4), at = Get<uint32_t>(base, ctx.esp + 8);
    if (out != at) std::memmove(base + out, base + at, 16);
    b.sight = GetVec(base, out);
    ctx.eax = 0;
    ctx.esp += 4;
}
