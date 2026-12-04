// BDNeon32.exe - puts the 32-bit hook dll into 32-bit apps (Lightshot, older programs).
// A 64-bit process can only hook 64-bit apps, so BD Neon starts this small 32-bit partner:
//   BDNeon32.exe --watch NeonBlackAppMutex      (normal apps; started by BDNeon.exe)
//   BDNeon32.exe --watch NeonBlackHookerMutex   (admin apps; started by the admin helper)
// It follows the same shared switches and exits when the process it watches is gone.
// Build (x86, MSVC): see build.ps1

#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <shellapi.h>
#include <string>

#include "neonshared.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring watch = (argc > 2 && !wcscmp(argv[1], L"--watch")) ? argv[2] : L"NeonBlackAppMutex";

    HANDLE one = CreateMutexW(nullptr, TRUE, (L"BDNeon32_" + watch).c_str());
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir = exe;
    dir = dir.substr(0, dir.find_last_of(L'\\'));
    HMODULE dll = LoadLibraryW((dir + L"\\" + kHookDll32Name).c_str());
    FARPROC proc = dll ? GetProcAddress(dll, "NbGetMsgProc") : nullptr;
    if (!proc) return 1;

    Shared* sh = nullptr;
    HHOOK hook = nullptr;
    SetTimer(nullptr, 1, 2000, nullptr);
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {  // pumps messages: 64-bit apps call back into this thread
        if (msg.message == WM_TIMER) {
            HANDLE w = OpenMutexW(SYNCHRONIZE, FALSE, watch.c_str());
            if (!w) break;  // BD Neon (or its admin helper) is gone
            CloseHandle(w);
            if (!sh) {
                HANDLE m = OpenFileMappingW(FILE_MAP_READ, FALSE, kSharedName);
                if (m) sh = (Shared*)MapViewOfFile(m, FILE_MAP_READ, 0, 0, sizeof(Shared));
            }
            if (sh && sh->hookerQuit) break;
            bool on = sh && sh->hookerRun;
            if (on && !hook) hook = SetWindowsHookExW(WH_GETMESSAGE, (HOOKPROC)(void*)proc, dll, 0);
            else if (!on && hook) { UnhookWindowsHookEx(hook); hook = nullptr; }
        }
        DispatchMessageW(&msg);
    }
    if (hook) UnhookWindowsHookEx(hook);
    if (one) CloseHandle(one);
    return 0;
}
