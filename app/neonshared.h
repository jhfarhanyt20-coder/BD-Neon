#pragma once
// Shared between NeonBlack.exe and neonhook_vN.dll (inside explorer.exe).
#include <windows.h>

// Bump all three together. One shared block per dll version, so an older copy
// still loaded in explorer can be switched off on its own.
static const LONG kHookVersion = 22;
static const wchar_t* kSharedName = L"Local\\NeonBlackHookShared_v22";
static const wchar_t* kHookDllName = L"neonhook_v22.dll";
static const wchar_t* kHookDll32Name = L"neonhook32_v22.dll";  // same source, built for 32-bit apps
// Everyone (medium, high and low integrity) may open the shared block.
static const wchar_t* kSharedSddl = L"D:(A;;GA;;;WD)(A;;GA;;;SY)(A;;GA;;;BA)S:(ML;;NW;;;LW)";
static const wchar_t* kSharedPrefix = L"Local\\NeonBlackHookShared_v";  // older versions: _v2, _v3, ...

struct Shared {
    volatile LONG enabled;        // 0 = every hook passes through
    volatile LONG center;         // keep taskbar list at `offset`
    volatile LONG offset;         // x of MSTaskListWClass inside MSTaskSwWClass
    volatile COLORREF accent;
    volatile LONG log;            // write %TEMP%\neonhook.log
    volatile LONG loadedVersion;  // set by the dll
    volatile LONG hooksInstalled; // how many hooks went in
    volatile LONG colorIndex;     // 0..4, picks the folder preview plates
    volatile LONG folderArt;      // swap Explorer's yellow folder preview plates for ours
    volatile LONG allApps;        // recolour every app, not only Explorer
    volatile LONG hookerRun;      // 1 = the admin helper keeps its global hook in
    volatile LONG hookerQuit;     // 1 = the admin helper exits (Restore)
    volatile LONG taskbarMono;    // taskbar app icons as dark silhouettes
};
