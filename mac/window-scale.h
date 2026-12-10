#pragma once

#include <windows.h>

void UpdateGameWindowResolution(HWND window, LONG width, LONG height);
void CancelGameWindowResolutionChange();
bool ScalePresentDestination(HWND window, const RECT& original, RECT& scaled);
