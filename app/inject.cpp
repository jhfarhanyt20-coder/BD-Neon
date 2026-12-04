// Test injector: inject.exe <dll path> <seconds to keep the shared block alive>
#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include "neonshared.h"

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) return 1;
    if (!wcscmp(argv[1], L"--log") && argc > 3) {  // --log <shared name> 0|1
        HANDLE m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, argv[2]);
        Shared* s = m ? (Shared*)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)) : nullptr;
        if (s) s->log = _wtoi(argv[3]);
        printf("log: %s\n", s ? "ok" : "not found");
        return 0;
    }
    if (!wcscmp(argv[1], L"--quit")) {  // ask the admin helper to exit
        HANDLE m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, argv[2]);
        Shared* s = m ? (Shared*)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)) : nullptr;
        if (s) { s->hookerRun = 0; s->hookerQuit = 1; }
        printf("quit: %s\n", s ? "ok" : "not found");
        return 0;
    }
    if (!wcscmp(argv[1], L"--off")) {  // switch off a loaded dll by its shared-block name
        HANDLE m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, argv[2]);
        Shared* s = m ? (Shared*)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)) : nullptr;
        if (s) s->enabled = 0;
        printf("off: %s\n", s ? "ok" : "not found");
        return 0;
    }
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(Shared), kSharedName);
    Shared* sh = (Shared*)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared));
    sh->enabled = 1;
    sh->center = 0;
    sh->offset = 0;
    sh->accent = RGB(255, 40, 60);
    sh->log = 1;
    HMODULE dll = LoadLibraryW(argv[1]);
    FARPROC proc = dll ? GetProcAddress(dll, "NbGetMsgProc") : nullptr;
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    DWORD tid = GetWindowThreadProcessId(tray, nullptr);
    printf("dll %p proc %p tray %p tid %lu\n", (void*)dll, (void*)proc, (void*)tray, tid);
    if (!proc || !tid) return 2;
    HHOOK hk = SetWindowsHookExW(WH_GETMESSAGE, (HOOKPROC)proc, dll, tid);
    PostMessageW(tray, WM_NULL, 0, 0);
    for (int i = 0; i < 50 && !sh->loadedVersion; i++) { Sleep(100); PostMessageW(tray, WM_NULL, 0, 0); }
    printf("hook %p loaded v%ld hooks %ld\n", (void*)hk, sh->loadedVersion, sh->hooksInstalled);
    UnhookWindowsHookEx(hk);
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 2000, nullptr);
    Sleep((DWORD)_wtoi(argv[2]) * 1000);
    sh->enabled = 0;
    return 0;
}
