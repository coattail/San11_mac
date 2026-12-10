#include "window-scale.h"

#include <windowsx.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace {

HWND gameWindow;
WNDPROC gameProcedure;
SIZE gameSize;
bool coordinatesInstalled;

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
    if (success && window == gameWindow && !::IsIconic(window)) {
        rect->right = gameSize.cx;
        rect->bottom = gameSize.cy;
    }
    return success;
}

bool installCoordinateHooks() {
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
    };
    auto* module = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + imports.VirtualAddress);
    for (; module->Name; ++module) {
        if (_stricmp(reinterpret_cast<const char*>(base + module->Name), "user32.dll") != 0) continue;
        if (!module->OriginalFirstThunk) return false;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA*>(base + module->OriginalFirstThunk);
        auto* addresses = reinterpret_cast<IMAGE_THUNK_DATA*>(base + module->FirstThunk);
        IMAGE_THUNK_DATA* slots[3] = {};
        for (; names->u1.AddressOfData; ++names, ++addresses) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            const auto* entry = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            for (unsigned i = 0; i < 3; ++i) {
                if (std::strcmp(entry->Name, hooks[i].name) == 0) slots[i] = addresses;
            }
        }
        if (!slots[0] || !slots[1] || !slots[2]) return false;
        DWORD protection;
        auto* start = (std::min)(slots[2], (std::min)(slots[0], slots[1]));
        auto* end = (std::max)(slots[2], (std::max)(slots[0], slots[1]));
        if (!VirtualProtect(start, (end - start + 1) * sizeof(*start), PAGE_READWRITE, &protection)) {
            return false;
        }
        for (unsigned i = 0; i < 3; ++i) {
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

void constrainTracking(HWND window, MINMAXINFO& limits) {
    const SIZE padding = framePadding(window);
    limits.ptMinTrackSize = {640 + padding.cx, 480 + padding.cy};
    MONITORINFO monitor = {};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    const LONG width = monitor.rcWork.right - monitor.rcWork.left - padding.cx;
    const LONG height = monitor.rcWork.bottom - monitor.rcWork.top - padding.cy;
    const LONG heightLimitedWidth = MulDiv(height, gameSize.cx, gameSize.cy);
    const LONG fitWidth = (std::min)(width, heightLimitedWidth);
    const LONG fitHeight = MulDiv(fitWidth, gameSize.cy, gameSize.cx);
    limits.ptMaxTrackSize = {
        (std::max)(fitWidth + padding.cx, limits.ptMinTrackSize.x),
        (std::max)(fitHeight + padding.cy, limits.ptMinTrackSize.y),
    };
    limits.ptMaxSize = limits.ptMaxTrackSize;
}

void constrainSizing(HWND window, WPARAM edge, RECT& frame) {
    const SIZE padding = framePadding(window);
    LONG width = (std::max)(frame.right - frame.left - padding.cx, 640L);
    LONG height = (std::max)(frame.bottom - frame.top - padding.cy, 480L);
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
    const LONG heightLimitedWidth = MulDiv(client.cy, gameSize.cx, gameSize.cy);
    const LONG width = (std::min)(client.cx, heightLimitedWidth);
    const LONG height = MulDiv(width, gameSize.cy, gameSize.cx);
    if (client.cx - width <= 2 && client.cy - height <= 2) return;
    // AppKit can briefly report a different proportion while clamping the
    // window to a screen edge. Finish the drag within its final rectangle.
    SetWindowPos(window, nullptr, 0, 0, frame.right - frame.left - client.cx + width,
                 frame.bottom - frame.top - client.cy + height,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

LRESULT CALLBACK gameWindowProcedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
        case WM_GETMINMAXINFO: {
            const LRESULT result = CallWindowProcA(gameProcedure, window, message, wparam, lparam);
            constrainTracking(window, *reinterpret_cast<MINMAXINFO*>(lparam));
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
                lparam = MAKELPARAM(gameSize.cx, gameSize.cy);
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
            break;
    }
    return CallWindowProcA(gameProcedure, window, message, wparam, lparam);
}

}  // namespace

void EnableGameWindowResize(HWND window, LONG width, LONG height) {
    if (gameWindow || !window || width <= 0 || height <= 0 || GetAncestor(window, GA_ROOT) != window) {
        return;
    }
    if (!coordinatesInstalled) {
        coordinatesInstalled = installCoordinateHooks();
        if (!coordinatesInstalled) return;
    }

    SetLastError(0);
    const auto original = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrA(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(gameWindowProcedure)));
    if (!original) return;
    gameProcedure = original;
    gameWindow = window;
    gameSize = {width, height};
    const LONG_PTR style = GetWindowLongPtrA(window, GWL_STYLE);
    SetWindowLongPtrA(window, GWL_STYLE, style | WS_THICKFRAME);
    const SIZE padding = framePadding(window);
    SetWindowPos(window, nullptr, 0, 0, width + padding.cx, height + padding.cy,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    if (FILE* log = std::fopen("display-adapter.log", "a")) {
        std::fprintf(log, "Resizable game client enabled: %ld x %ld\n", width, height);
        std::fclose(log);
    }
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
