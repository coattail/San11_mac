#include "window-scale.h"

#include <windowsx.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace {

HWND gameWindow;
WNDPROC gameProcedure;
SIZE gameSize;
// The game's settings resize the client before Direct3D applies the new mode.
SIZE pendingGameSize;
bool resizingFromGame;
bool windowHooksInstalled;
UINT applyResolutionMessage;

bool clientSize(HWND window, SIZE& size) {
    RECT client;
    if (!::GetClientRect(window, &client) || client.right == 0 || client.bottom == 0) {
        return false;
    }
    size = {client.right, client.bottom};
    return true;
}

POINT logicalPoint(HWND window, POINT point) {
    SIZE client;
    if (window == gameWindow && clientSize(window, client)) {
        point.x = MulDiv(point.x, gameSize.cx, client.cx);
        point.y = MulDiv(point.y, gameSize.cy, client.cy);
    }
    return point;
}

BOOL WINAPI gameScreenToClient(HWND window, LPPOINT point) {
    const BOOL success = ::ScreenToClient(window, point);
    if (success) *point = logicalPoint(window, *point);
    return success;
}

BOOL WINAPI gameClientToScreen(HWND window, LPPOINT point) {
    SIZE client;
    if (window == gameWindow && clientSize(window, client)) {
        point->x = MulDiv(point->x, client.cx, gameSize.cx);
        point->y = MulDiv(point->y, client.cy, gameSize.cy);
    }
    return ::ClientToScreen(window, point);
}

BOOL WINAPI gameGetClientRect(HWND window, LPRECT rect) {
    const BOOL success = ::GetClientRect(window, rect);
    if (success && window == gameWindow && !resizingFromGame && !::IsIconic(window)) {
        const SIZE logical = pendingGameSize.cx ? pendingGameSize : gameSize;
        rect->right = logical.cx;
        rect->bottom = logical.cy;
    }
    return success;
}

BOOL WINAPI gameSetWindowPos(HWND window, HWND after, int x, int y, int width, int height, UINT flags) {
    if (window != gameWindow || (flags & SWP_NOSIZE) || resizingFromGame) {
        return ::SetWindowPos(window, after, x, y, width, height, flags);
    }
    resizingFromGame = true;
    const BOOL success = ::SetWindowPos(window, after, x, y, width, height, flags);
    resizingFromGame = false;
    return success;
}

bool installWindowHooks() {
    // Only the Windows game's imports see logical client dimensions. Wine and
    // the display adapter continue to use the actual resized client frame.
    auto* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    auto* pe = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const auto imports = pe->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (pe->Signature != IMAGE_NT_SIGNATURE || !imports.VirtualAddress) return false;

    const struct {
        const char* name;
        void* replacement;
    } hooks[] = {
        {"ScreenToClient", reinterpret_cast<void*>(gameScreenToClient)},
        {"ClientToScreen", reinterpret_cast<void*>(gameClientToScreen)},
        {"GetClientRect", reinterpret_cast<void*>(gameGetClientRect)},
        {"SetWindowPos", reinterpret_cast<void*>(gameSetWindowPos)},
    };
    auto* module = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress);
    for (; module->Name; ++module) {
        if (_stricmp(reinterpret_cast<const char*>(base + module->Name), "user32.dll") != 0) continue;
        if (!module->OriginalFirstThunk) return false;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + module->OriginalFirstThunk);
        auto* addresses = reinterpret_cast<IMAGE_THUNK_DATA*>(base + module->FirstThunk);
        IMAGE_THUNK_DATA* slots[std::size(hooks)] = {};
        for (; names->u1.AddressOfData; ++names, ++addresses) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            const auto* entry = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            for (size_t i = 0; i < std::size(hooks); ++i) {
                if (std::strcmp(entry->Name, hooks[i].name) == 0) slots[i] = addresses;
            }
        }
        if (std::find(std::begin(slots), std::end(slots), nullptr) != std::end(slots)) return false;
        DWORD protection;
        const auto bounds = std::minmax_element(std::begin(slots), std::end(slots));
        auto* start = *bounds.first;
        auto* end = *bounds.second;
        if (!VirtualProtect(start, (end - start + 1) * sizeof(*start), PAGE_READWRITE, &protection)) {
            return false;
        }
        for (size_t i = 0; i < std::size(hooks); ++i) {
            InterlockedExchangePointer(reinterpret_cast<void* volatile*>(&slots[i]->u1.Function),
                                       hooks[i].replacement);
        }
        DWORD ignored;
        VirtualProtect(start, (end - start + 1) * sizeof(*start), protection, &ignored);
        return true;
    }
    return false;
}

SIZE framePadding(HWND window) {
    RECT frame = {};
    const auto style = static_cast<DWORD>(GetWindowLongPtrA(window, GWL_STYLE));
    const auto exStyle = static_cast<DWORD>(GetWindowLongPtrA(window, GWL_EXSTYLE));
    AdjustWindowRectEx(&frame, style, GetMenu(window) != nullptr, exStyle);
    return {frame.right - frame.left, frame.bottom - frame.top};
}

bool monitorWorkArea(HWND window, RECT& area) {
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
    area = monitor.rcWork;
    return true;
}

SIZE fitClient(SIZE available) {
    const LONG heightLimitedWidth = MulDiv(available.cy, gameSize.cx, gameSize.cy);
    const LONG width = (std::min)(available.cx, heightLimitedWidth);
    return {width, MulDiv(width, gameSize.cy, gameSize.cx)};
}

void constrainTracking(HWND window, MINMAXINFO& limits) {
    const SIZE padding = framePadding(window);
    const LONG minHeight = MulDiv(640, gameSize.cy, gameSize.cx);
    limits.ptMinTrackSize = {640 + padding.cx, minHeight + padding.cy};
    RECT area;
    if (!monitorWorkArea(window, area)) return;
    const SIZE fit = fitClient({area.right - area.left - padding.cx,
                                area.bottom - area.top - padding.cy});
    limits.ptMaxTrackSize = {
        (std::max)(fit.cx + padding.cx, limits.ptMinTrackSize.x),
        (std::max)(fit.cy + padding.cy, limits.ptMinTrackSize.y),
    };
    limits.ptMaxSize = limits.ptMaxTrackSize;
}

void constrainSizing(HWND window, WPARAM edge, RECT& frame) {
    const SIZE padding = framePadding(window);
    const LONG minHeight = MulDiv(640, gameSize.cy, gameSize.cx);
    LONG width = (std::max)(frame.right - frame.left - padding.cx, 640L);
    LONG height = (std::max)(frame.bottom - frame.top - padding.cy, minHeight);
    if (edge == WMSZ_TOP || edge == WMSZ_BOTTOM) {
        width = MulDiv(height, gameSize.cx, gameSize.cy);
    } else {
        height = MulDiv(width, gameSize.cy, gameSize.cx);
    }
    const LONG frameWidth = width + padding.cx;
    const LONG frameHeight = height + padding.cy;
    if (edge == WMSZ_LEFT || edge == WMSZ_TOPLEFT || edge == WMSZ_BOTTOMLEFT) {
        frame.left = frame.right - frameWidth;
    } else {
        frame.right = frame.left + frameWidth;
    }
    if (edge == WMSZ_TOP || edge == WMSZ_TOPLEFT || edge == WMSZ_TOPRIGHT) {
        frame.top = frame.bottom - frameHeight;
    } else {
        frame.bottom = frame.top + frameHeight;
    }
}

void finishResize(HWND window) {
    SIZE client;
    RECT frame;
    if (!clientSize(window, client) || !GetWindowRect(window, &frame)) return;
    const SIZE fit = fitClient(client);
    if (client.cx - fit.cx <= 2 && client.cy - fit.cy <= 2) return;
    // AppKit can briefly report a different proportion while clamping the
    // window to a screen edge. Finish the drag within its final rectangle.
    SetWindowPos(window, nullptr, 0, 0, frame.right - frame.left - client.cx + fit.cx,
                 frame.bottom - frame.top - client.cy + fit.cy,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

void applyWindowResolution(HWND window) {
    const LONG_PTR style = GetWindowLongPtrA(window, GWL_STYLE);
    UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
    if (!(style & WS_THICKFRAME)) {
        SetWindowLongPtrA(window, GWL_STYLE, style | WS_THICKFRAME);
        flags |= SWP_FRAMECHANGED;
    }
    const SIZE padding = framePadding(window);
    SIZE size = gameSize;
    RECT area, frame;
    if (!monitorWorkArea(window, area) || !GetWindowRect(window, &frame)) {
        SetWindowPos(window, nullptr, 0, 0, size.cx + padding.cx, size.cy + padding.cy,
                     flags | SWP_NOMOVE);
        return;
    }
    const SIZE available = {area.right - area.left - padding.cx,
                            area.bottom - area.top - padding.cy};
    const SIZE fit = fitClient(available);
    if (fit.cx > 0 && fit.cx < size.cx) size = fit;
    const LONG width = size.cx + padding.cx;
    const LONG height = size.cy + padding.cy;
    const LONG left = (std::max)(area.left, (std::min)(frame.left, area.right - width));
    const LONG top = (std::max)(area.top, (std::min)(frame.top, area.bottom - height));
    SetWindowPos(window, nullptr, left, top, width, height, flags);
}

LRESULT CALLBACK gameWindowProcedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (applyResolutionMessage && message == applyResolutionMessage) {
        applyWindowResolution(window);
        return 0;
    }
    switch (message) {
        case WM_GETMINMAXINFO: {
            const LRESULT result = CallWindowProcA(gameProcedure, window, message, wparam, lparam);
            if (!resizingFromGame) constrainTracking(window, *reinterpret_cast<MINMAXINFO*>(lparam));
            return result;
        }
        case WM_SIZING:
            constrainSizing(window, wparam, *reinterpret_cast<RECT*>(lparam));
            return TRUE;
        case WM_EXITSIZEMOVE:
            finishResize(window);
            break;
        case WM_SIZE:
            if (wparam != SIZE_MINIMIZED) {
                if (FILE* log = std::fopen("display-adapter.log", "a")) {
                    std::fprintf(log, "Game client resized: %u x %u\n", LOWORD(lparam), HIWORD(lparam));
                    std::fclose(log);
                }
                if (resizingFromGame && LOWORD(lparam) && HIWORD(lparam)) {
                    pendingGameSize = {LOWORD(lparam), HIWORD(lparam)};
                } else {
                    const SIZE logical = pendingGameSize.cx ? pendingGameSize : gameSize;
                    lparam = MAKELPARAM(logical.cx, logical.cy);
                }
            }
            break;
        case WM_MOUSEMOVE:
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_RBUTTONDBLCLK:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP:
        case WM_MBUTTONDBLCLK: {
            const POINT point = logicalPoint(window, {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)});
            lparam = MAKELPARAM(point.x, point.y);
            break;
        }
        case WM_NCDESTROY:
            gameWindow = nullptr;
            pendingGameSize = {};
            break;
    }
    return CallWindowProcA(gameProcedure, window, message, wparam, lparam);
}

}  // namespace

void UpdateGameWindowResolution(HWND window, LONG width, LONG height) {
    if (!window) window = gameWindow;
    if (!window || width <= 0 || height <= 0 || GetAncestor(window, GA_ROOT) != window) return;
    if (gameWindow && window != gameWindow) return;
    pendingGameSize = {};
    if (gameWindow && gameSize.cx == width && gameSize.cy == height) return;
    if (!gameWindow) {
        if (!windowHooksInstalled) {
            windowHooksInstalled = installWindowHooks();
            if (!windowHooksInstalled) return;
        }
        applyResolutionMessage = RegisterWindowMessageW(L"San11Mac.ApplyGameWindowResolution");
        gameProcedure = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrA(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(gameWindowProcedure)));
        if (!gameProcedure) return;
        gameWindow = window;
    }
    gameSize = {width, height};
    // Let Direct3D finish returning to the game before resizing its window.
    if (!applyResolutionMessage || !PostMessageW(window, applyResolutionMessage, 0, 0)) {
        applyWindowResolution(window);
    }
    if (FILE* log = std::fopen("display-adapter.log", "a")) {
        std::fprintf(log, "Game render resolution: %ld x %ld\n", width, height);
        std::fclose(log);
    }
}

void CancelGameWindowResolutionChange() {
    pendingGameSize = {};
}

bool ScalePresentDestination(HWND window, const RECT& original, RECT& scaled) {
    if (!window) window = gameWindow;
    SIZE client;
    if (!gameWindow || window != gameWindow || !clientSize(window, client)) return false;
    scaled = {
        MulDiv(original.left, client.cx, gameSize.cx),
        MulDiv(original.top, client.cy, gameSize.cy),
        MulDiv(original.right, client.cx, gameSize.cx),
        MulDiv(original.bottom, client.cy, gameSize.cy),
    };
    return true;
}
