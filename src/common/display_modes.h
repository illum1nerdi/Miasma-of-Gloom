// The sizes the resolution lists offer (menu.cpp, launcher.cpp): what the display supports, none above its own
// resolution. Windows also lists sizes above it, a TV's or a driver's that are shrunk to the panel (DSR, VSR).
#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#ifdef _WIN32
#include <windows.h>

#include <cwchar>
#endif

namespace cv {

struct Res {
    uint32_t w, h;
};

struct DisplaySizes {
    std::vector<Res> list{{0, 0}};  // 0x0 the desktop's own, then largest first
    Res max{0, 0};                  // the display's own resolution, 0x0 not known

    bool Fits(uint32_t w, uint32_t h) const { return !max.w || (w <= max.w && h <= max.h); }
};

// sizes: the display's modes; max: its own resolution (0x0: the largest mode each way)
inline DisplaySizes SizesUpTo(const std::vector<Res>& sizes, Res max) {
    DisplaySizes out;
    if (!max.w || !max.h) {
        max = {0, 0};
        for (const Res& r : sizes) max = {std::max(max.w, r.w), std::max(max.h, r.h)};
    }
    out.max = max;
    auto add = [&](Res r) {
        if (r.w < 640 || r.h < 480 || !out.Fits(r.w, r.h)) return;
        for (const Res& have : out.list)
            if (have.w == r.w && have.h == r.h) return;
        out.list.push_back(r);
    };
    for (const Res& r : sizes) add(r);
    // for a 16:10 window (or a 16:10 screen streamed to), on a display with the room for it but no such mode
    if (max.w) add({1920, 1200});
    std::sort(out.list.begin() + 1, out.list.end(), [](Res a, Res b) { return a.w != b.w ? a.w > b.w : a.h > b.h; });
    return out;
}

// a screen with one mode, as Android's have: its own size, and lower ones of its shape that the picture is drawn at and
// shown over all of it
inline DisplaySizes SizesOfScreen(Res screen) {
    DisplaySizes out;
    if (!screen.w || !screen.h) return out;
    if (screen.w < screen.h) std::swap(screen.w, screen.h);  // the game is always across it
    out.max = screen;
    for (uint32_t h : {2160u, 1440u, 1080u, 900u, 720u, 600u, 480u})
        if (h < screen.h) out.list.push_back({(screen.w * h / screen.h + 1) & ~1u, h});
    return out;
}

#ifdef _WIN32
// a monitor's own resolution as it reports it (its preferred mode), 0x0 when Windows cannot say
inline Res PreferredSize(const wchar_t* device) {
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS) return {0, 0};
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr) != ERROR_SUCCESS)
        return {0, 0};
    Res best{0, 0};
    for (UINT32 i = 0; i < np; i++) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = paths[i].sourceInfo.adapterId;
        source.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || std::wcscmp(source.viewGdiDeviceName, device))
            continue;
        DISPLAYCONFIG_TARGET_PREFERRED_MODE target{};
        target.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_PREFERRED_MODE;
        target.header.size = sizeof(target);
        target.header.adapterId = paths[i].targetInfo.adapterId;
        target.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&target.header) != ERROR_SUCCESS) continue;
        // mirrored displays share a desktop: the largest of them
        if (uint64_t(target.width) * target.height > uint64_t(best.w) * best.h) best = {target.width, target.height};
    }
    return best;
}

// the sizes of the monitor a window is on, the primary one without a window
inline DisplaySizes MonitorSizes(HWND window) {
    HMONITOR mon = window ? MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY)
                          : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) return {};
    std::vector<Res> sizes;
    DEVMODEW dm{};
    dm.dmSize = sizeof(dm);
    for (DWORD i = 0; EnumDisplaySettingsW(mi.szDevice, i, &dm); i++) sizes.push_back({dm.dmPelsWidth, dm.dmPelsHeight});
    Res max = PreferredSize(mi.szDevice);
    // the desktop set above the preferred mode: the monitor shows that too
    if (max.w && EnumDisplaySettingsW(mi.szDevice, ENUM_REGISTRY_SETTINGS, &dm)) {
        if ((dm.dmPelsWidth < dm.dmPelsHeight) != (max.w < max.h)) std::swap(max.w, max.h);  // a turned screen
        max = {std::max<uint32_t>(max.w, dm.dmPelsWidth), std::max<uint32_t>(max.h, dm.dmPelsHeight)};
    }
    return SizesUpTo(sizes, max);
}
#endif

}  // namespace cv
