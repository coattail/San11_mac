#pragma once

#include <windows.h>

void EnableGameWindowResize(HWND window, LONG width, LONG height);
bool ScalePresentDestination(HWND window, const RECT& original, RECT& scaled);
