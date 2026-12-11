// BD Neon - gaming theme companion for Windows 10 (C++ / Win32 / GDI+).
//  * centers taskbar icons, optional transparent taskbar
//  * desktop clock + weather widget (Open-Meteo, no key)
//  * game mode: normal look while an emulator runs, Neon look again after
//  * colour variants, highlight colour, settings window, one-click restore
// Build: build.cmd (MinGW g++, static).

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <objbase.h>
#include <dwmapi.h>
#include <sddl.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <winhttp.h>
#include <uiautomation.h>
#include <gdiplus.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "neonshared.h"

using namespace Gdiplus;

// ------------------------------------------------------------------ constants
static const CLSID kCLSID_CUIAutomation = {0xff48dba4, 0x60ef, 0x4201, {0xaa, 0x87, 0x54, 0x10, 0x3e, 0xef, 0x59, 0x4e}};
static const IID kIID_IUIAutomation = {0x30cbe57d, 0xd9d0, 0x452a, {0xab, 0x13, 0x7a, 0xc5, 0xac, 0x48, 0x25, 0xee}};

static const wchar_t* kWndClass = L"NeonBlackSettingsWnd";
static const wchar_t* kWidgetClass = L"NeonBlackWidgetWnd";
static const wchar_t* kRegKey = L"Software\\NeonBlack";
static const wchar_t* kOldKey = L"Software\\NeonBlack\\Old";
static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* kPersonalize = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
static const wchar_t* kDwm = L"Software\\Microsoft\\Windows\\DWM";
static const wchar_t* kCursorsKey = L"Control Panel\\Cursors";
static const wchar_t* kColorsKey = L"Control Panel\\Colors";

enum { WM_APP_SHOW = WM_APP + 1, WM_APP_RESTORE, WM_APP_TRAY, WM_APP_DONE, WM_APP_QUIT, WM_APP_GAME, WM_APP_WEATHER,
       WM_APP_GLOBALHOOK };
static const wchar_t* kHelperTask = L"BD Neon Admin Helper";
enum { ID_TIMER_WIDGET = 1, ID_CITY_EDIT = 50 };

// name = theme folder under themes\ ; label = what Settings shows ; tech = Green Tech style (chamfered swatch)
struct ColorDef { const wchar_t* name; BYTE r, g, b; const wchar_t* label; bool tech; };
static const ColorDef kColors[] = {
    {L"Red", 255, 40, 60, L"Red", false}, {L"Blue", 40, 120, 255, L"Blue", false},
    {L"Purple", 160, 70, 255, L"Purple", false}, {L"Green", 30, 225, 110, L"Green", false},
    {L"Cyan", 0, 215, 230, L"Cyan", false}, {L"GreenTech", 118, 185, 0, L"Green Tech (style)", true},
};
static const int kColorCount = 6;

static const wchar_t* kToggleLabels[] = {
    L"Center taskbar icons",
    L"Transparent taskbar",
    L"Solid black (no transparency)",
    L"Color on title bars & taskbar",
    L"Desktop clock & weather",
    L"Game mode (normal look while gaming)",
    L"Theme colors in File Explorer & menus",
    L"Theme ALL apps + Task Manager (dark)",
    L"Silhouette taskbar icons",
    L"Theme-colored app icons (all shortcuts)",
    L"Start with Windows",
};
static const int kToggleCount = 11;

// registry cursor name -> our file name
static const wchar_t* kCursorMap[][2] = {
    {L"AppStarting", L"working.ani"}, {L"Arrow", L"arrow.cur"}, {L"Crosshair", L"cross.cur"},
    {L"Hand", L"link.cur"}, {L"Help", L"help.cur"}, {L"IBeam", L"text.cur"}, {L"No", L"no.cur"},
    {L"NWPen", L"pen.cur"}, {L"SizeAll", L"move.cur"}, {L"SizeNESW", L"nesw.cur"},
    {L"SizeNS", L"ns.cur"}, {L"SizeNWSE", L"nwse.cur"}, {L"SizeWE", L"ew.cur"},
    {L"UpArrow", L"up.cur"}, {L"Wait", L"busy.ani"},
};
static const int kCursorCount = 15;

static const wchar_t* kDefaultGames =
    L"HD-Player.exe;dnplayer.exe;MEmu.exe;Nox.exe;AndroidEmulatorEn.exe;AndroidEmulatorEx.exe";

// ------------------------------------------------------------------ registry helpers
static DWORD RegGet(HKEY root, const wchar_t* key, const wchar_t* name, DWORD def) {
    DWORD v = 0, sz = sizeof(v);
    if (RegGetValueW(root, key, name, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS) return v;
    return def;
}
static void RegPut(HKEY root, const wchar_t* key, const wchar_t* name, DWORD v) {
    RegSetKeyValueW(root, key, name, REG_DWORD, &v, sizeof(v));
}
static std::wstring RegGetStr(HKEY root, const wchar_t* key, const wchar_t* name, const std::wstring& def) {
    wchar_t buf[1024];
    DWORD sz = sizeof(buf);
    if (RegGetValueW(root, key, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, buf, &sz) == ERROR_SUCCESS)
        return buf;
    return def;
}
static void RegPutStr(HKEY root, const wchar_t* key, const wchar_t* name, const std::wstring& v, DWORD type = REG_SZ) {
    RegSetKeyValueW(root, key, name, type, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}

// ------------------------------------------------------------------ settings
struct Cfg {
    DWORD color = 0, center = 1, clearTb = 0, solid = 1, accentBars = 1, widget = 1, gameMode = 1, explorer = 1,
          iconsOnly = 0, allApps = 1, taskbarMono = 1, appIcons = 1, startup = 1;
    DWORD* toggle(int i) {
        // iconsOnly is no longer offered: the folder preview plates make every folder Neon with thumbnails on
        DWORD* t[] = {&center, &clearTb, &solid, &accentBars, &widget, &gameMode, &explorer, &allApps, &taskbarMono,
                      &appIcons, &startup};
        return t[i];
    }
};
static const wchar_t* kCfgNames[] = {L"Center", L"TransparentTaskbar", L"SolidBlack", L"AccentBars", L"Widget", L"GameMode",
                                     L"ExplorerColors", L"AllApps", L"TaskbarMono", L"AppIcons", L"Startup"};

static Cfg LoadCfg() {
    Cfg c;
    c.color = RegGet(HKEY_CURRENT_USER, kRegKey, L"Color", 0) % kColorCount;
    for (int i = 0; i < kToggleCount; i++)
        *c.toggle(i) = RegGet(HKEY_CURRENT_USER, kRegKey, kCfgNames[i], *c.toggle(i));
    return c;
}
static void SaveCfg(Cfg c) {
    RegPut(HKEY_CURRENT_USER, kRegKey, L"Color", c.color);
    for (int i = 0; i < kToggleCount; i++) RegPut(HKEY_CURRENT_USER, kRegKey, kCfgNames[i], *c.toggle(i));
}

// ------------------------------------------------------------------ globals
static HINSTANCE gInst;
static HWND gWnd, gWidget, gCityEdit;
static HFONT gEditFont;
static HBRUSH gEditBrush;
static std::wstring gDir;
static Cfg gCfg, gEdit;
static std::wstring gCity, gCityEditText;
static std::atomic<bool> gRun{true}, gBusy{false}, gInGame{false}, gInstalled{false};
static std::atomic<int> gCenter{0}, gClear{0}, gGameWatch{0};
static std::wstring gStatus;
static float gS = 1.0f;
static NOTIFYICONDATAW gNid;
static UINT gTaskbarCreated;
static std::thread gWorker, gWeatherThread;
static HANDLE gWeatherEvt;
static int gHover = -1;
static bool gSnapshot = false;

static Shared* gSh;            // shared with neonhook dll inside explorer
static HMODULE gHookDll;
static HWND gInjectedTray;

struct Weather { bool ok = false; double temp = 0; int code = 0; std::wstring city; };
static Weather gWeather;
static std::mutex gWeatherMx;

struct Hit { RectF r; int id; };
static std::vector<Hit> gHits;

// ------------------------------------------------------------------ small helpers
static void KillByName(const wchar_t* exe) {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W e;
    e.dwSize = sizeof(e);
    if (Process32FirstW(s, &e)) {
        do {
            if (!_wcsicmp(e.szExeFile, exe)) {
                HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, e.th32ProcessID);
                if (p) { TerminateProcess(p, 0); CloseHandle(p); }
            }
        } while (Process32NextW(s, &e));
    }
    CloseHandle(s);
}

static bool AnyGameRunning() {
    std::wstring list = L";" + RegGetStr(HKEY_CURRENT_USER, kRegKey, L"GameApps", kDefaultGames) + L";";
    for (auto& ch : list) ch = towlower(ch);
    bool found = false;
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (s == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W e;
    e.dwSize = sizeof(e);
    if (Process32FirstW(s, &e)) {
        do {
            std::wstring n = L";" + std::wstring(e.szExeFile) + L";";
            for (auto& ch : n) ch = towlower(ch);
            if (list.find(n) != std::wstring::npos) { found = true; break; }
        } while (Process32NextW(s, &e));
    }
    CloseHandle(s);
    return found;
}

static void RunHidden(std::wstring cmd) {
    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi;
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 15000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
}

static void ApplyThemeFile(const std::wstring& path) {
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWMINNOACTIVE);
    Sleep(3500);
    KillByName(L"SystemSettings.exe");
}

static void Broadcast() {
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 2000, nullptr);
}

static std::wstring ThemeDir(DWORD color) { return gDir + L"\\themes\\" + kColors[color].name; }

// ------------------------------------------------------------------ look switching (silent, no Settings window)
static void SetHighlight(BYTE r, BYTE g, BYTE b, BYTE hr, BYTE hg, BYTE hb) {
    wchar_t v[32];
    swprintf(v, 32, L"%d %d %d", r, g, b);
    RegPutStr(HKEY_CURRENT_USER, kColorsKey, L"Hilight", v);
    swprintf(v, 32, L"%d %d %d", hr, hg, hb);
    RegPutStr(HKEY_CURRENT_USER, kColorsKey, L"HotTrackingColor", v);
    INT el[2] = {COLOR_HIGHLIGHT, COLOR_HOTLIGHT};
    COLORREF cr[2] = {RGB(r, g, b), RGB(hr, hg, hb)};
    SetSysColors(2, el, cr);
}

static void ParseRgb(const std::wstring& s, BYTE& r, BYTE& g, BYTE& b) {
    int a = 0, c = 120, d = 215;
    swscanf(s.c_str(), L"%d %d %d", &a, &c, &d);
    r = (BYTE)a; g = (BYTE)c; b = (BYTE)d;
}

static void PictureBackground() {  // make sure the desktop shows a picture, not a solid colour
    RegPut(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Wallpapers", L"BackgroundType", 0);
}

// ------------------------------------------------------------------ icons (folders, drives, file types)
// Registry/ini entries point at fixed files in <dir>\icons; a colour change only copies new files there.
static const wchar_t* kIconBackupKey = L"Software\\NeonBlack\\IconBackup";
static const wchar_t* kFileTypes[][2] = {  // extension -> icon file
    {L".jpg", L"file_jpg"}, {L".jpeg", L"file_jpg"}, {L".png", L"file_png"}, {L".gif", L"file_gif"},
    {L".webp", L"file_webp"}, {L".zip", L"file_zip"}, {L".rar", L"file_rar"}, {L".7z", L"file_7z"},
    {L".pdf", L"file_pdf"}, {L".txt", L"file_txt"}, {L".mp4", L"file_mp4"}, {L".mkv", L"file_mkv"},
    {L".mp3", L"file_mp3"},
};
struct SpecialFolder { const wchar_t* name; GUID id; };
static const SpecialFolder kSpecial[] = {
    {L"desktop", {0xB4BFCC3A, 0xDB2C, 0x424C, {0xB0, 0x29, 0x7F, 0xE9, 0x9A, 0x87, 0xC6, 0x41}}},
    {L"documents", {0xFDD39AD0, 0x238F, 0x46AF, {0xAD, 0xB4, 0x6C, 0x85, 0x48, 0x03, 0x69, 0xC7}}},
    {L"downloads", {0x374DE290, 0x123F, 0x4565, {0x91, 0x64, 0x39, 0xC4, 0x92, 0x5E, 0x46, 0x7B}}},
    {L"music", {0x4BD8D571, 0x6D19, 0x48D3, {0xBE, 0x97, 0x42, 0x22, 0x20, 0x08, 0x0E, 0x43}}},
    {L"pictures", {0x33E28130, 0x4E1E, 0x4676, {0x83, 0x5A, 0x98, 0x39, 0x5C, 0x3B, 0xC3, 0xBB}}},
    {L"videos", {0x18989B1D, 0x99B5, 0x455B, {0x84, 0x1C, 0xAB, 0x7C, 0x74, 0xE4, 0xDD, 0xFC}}},
    {L"objects3d", {0x31C0DD25, 0x9439, 0x4F12, {0xBF, 0x41, 0x7F, 0xF4, 0xED, 0xA3, 0x87, 0x22}}},
};
static const wchar_t* kNone = L"<none>";
// This PC entries (MyComputer\NameSpace) take their icon from CLSID\{id}\DefaultIcon
static const wchar_t* kClsidIcons[][2] = {
    {L"{088e3905-0323-4b02-9826-5d99428e115f}", L"downloads"}, {L"{374DE290-123F-4565-9164-39C4925E467B}", L"downloads"},
    {L"{0DB7E03F-FC29-4DC6-9020-FF41B59E513A}", L"objects3d"}, {L"{1CF1260C-4DD0-4ebb-811F-33C572699FDE}", L"music"},
    {L"{3dfdf296-dbec-4fb4-81d1-6a3438bcf4de}", L"music"}, {L"{24ad3ad4-a569-4530-98e1-ab02f9417aa8}", L"pictures"},
    {L"{3ADD1653-EB32-4cb0-BBD7-DFA0ABB5ACCA}", L"pictures"}, {L"{A0953C92-50DC-43bf-BE83-3742FED03C9C}", L"videos"},
    {L"{f86fa3ab-70d2-4fc7-9c99-fcbf05467f3a}", L"videos"}, {L"{A8CDFF1C-4878-43be-B5FD-F8091C1C60D0}", L"documents"},
    {L"{d3162b92-9365-467a-956b-92703aca08af}", L"documents"}, {L"{B4BFCC3A-DB2C-424C-B029-7FE99A87C641}", L"desktop"},
    // shell places: This PC, Network, Quick access, user folder, Libraries, OneDrive
    {L"{20D04FE0-3AEA-1069-A2D8-08002B30309D}", L"computer"}, {L"{F02C1A0D-BE21-4350-88B0-7367FC96EF3C}", L"network"},
    {L"{679f85cb-0220-4080-b29b-5540cc05aab6}", L"quickaccess"}, {L"{59031a47-3f72-44a7-89c5-5595fe6b30ee}", L"user"},
    {L"{031E4825-7B94-4dc3-B131-E946B44C8DD5}", L"libraries"}, {L"{018D5C66-4533-4307-9B53-224DE2ED1FE6}", L"onedrive"},
};
// Desktop icons (This PC, user, Network, Recycle Bin) also read Explorer\CLSID\{id}\DefaultIcon
static const wchar_t* kDeskIconRoot = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\CLSID\\";
static const wchar_t* kRecycleBin = L"{645FF040-5081-101B-9F08-00AA002F954E}";

static std::wstring IconFile(const wchar_t* name) { return gDir + L"\\icons\\" + name + L".ico"; }

static void CopyIcons(DWORD color) {
    std::wstring src = ThemeDir(color);
    CreateDirectoryW((gDir + L"\\icons").c_str(), nullptr);
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((src + L"\\icons\\*.ico").c_str(), &fd);
    if (f != INVALID_HANDLE_VALUE) {
        do CopyFileW((src + L"\\icons\\" + fd.cFileName).c_str(), (gDir + L"\\icons\\" + fd.cFileName).c_str(), FALSE);
        while (FindNextFileW(f, &fd));
        FindClose(f);
    }
    CopyFileW((src + L"\\folder.ico").c_str(), (gDir + L"\\folder.ico").c_str(), FALSE);
    CopyFileW((src + L"\\folder_open.ico").c_str(), (gDir + L"\\folder_open.ico").c_str(), FALSE);
}

static void RefreshIcons() {
    RunHidden(L"ie4uinit.exe -show");
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

// The ProgID that decides a file type's icon (user choice first, then the class default).
static std::wstring ProgIdOf(const wchar_t* ext) {
    std::wstring k = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\") + ext + L"\\UserChoice";
    std::wstring p = RegGetStr(HKEY_CURRENT_USER, k.c_str(), L"ProgId", L"");
    if (p.empty()) p = RegGetStr(HKEY_CLASSES_ROOT, ext, nullptr, L"");
    return p;
}

// Point a registry icon value at our icon, remembering the old HKCU value once.
static void SetIconValue(const std::wstring& key, const wchar_t* val, const std::wstring& backupName, const std::wstring& icon) {
    if (RegGetStr(HKEY_CURRENT_USER, kIconBackupKey, backupName.c_str(), L"").empty())
        RegPutStr(HKEY_CURRENT_USER, kIconBackupKey, backupName.c_str(), RegGetStr(HKEY_CURRENT_USER, key.c_str(), val, kNone));
    RegPutStr(HKEY_CURRENT_USER, key.c_str(), val, icon + L",0", REG_EXPAND_SZ);
}
static void UndoIconValue(const std::wstring& key, const wchar_t* val, const std::wstring& backupName) {
    std::wstring old = RegGetStr(HKEY_CURRENT_USER, kIconBackupKey, backupName.c_str(), L"");
    if (old.empty()) return;
    if (old == kNone) RegDeleteKeyValueW(HKEY_CURRENT_USER, key.c_str(), val);
    else RegPutStr(HKEY_CURRENT_USER, key.c_str(), val, old, REG_EXPAND_SZ);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kIconBackupKey, backupName.c_str());
}
static void SetDefaultIcon(const std::wstring& key, const std::wstring& backupName, const std::wstring& icon) {
    SetIconValue(key, nullptr, backupName, icon);
}
static void UndoDefaultIcon(const std::wstring& key, const std::wstring& backupName) {
    UndoIconValue(key, nullptr, backupName);
}

// Recycle Bin and desktop icons
static void SetSystemIcons(bool undo) {
    const wchar_t* deskIds[][2] = {{L"{20D04FE0-3AEA-1069-A2D8-08002B30309D}", L"computer"},
                                   {L"{59031a47-3f72-44a7-89c5-5595fe6b30ee}", L"user"},
                                   {L"{F02C1A0D-BE21-4350-88B0-7367FC96EF3C}", L"network"}};
    for (auto& d : deskIds) {
        std::wstring k = std::wstring(kDeskIconRoot) + d[0] + L"\\DefaultIcon";
        if (undo) UndoIconValue(k, nullptr, std::wstring(L"Desk_") + d[0]);
        else SetIconValue(k, nullptr, std::wstring(L"Desk_") + d[0], IconFile(d[1]));
    }
    const wchar_t* roots[] = {L"Software\\Classes\\CLSID\\", kDeskIconRoot};
    for (int r = 0; r < 2; r++) {
        std::wstring k = std::wstring(roots[r]) + kRecycleBin + L"\\DefaultIcon";
        std::wstring b = std::wstring(L"Bin") + std::to_wstring(r) + L"_";
        const wchar_t* vals[][2] = {{nullptr, L"recycle_empty"}, {L"Empty", L"recycle_empty"}, {L"Full", L"recycle_full"}};
        for (auto& v : vals) {
            std::wstring bn = b + (v[0] ? v[0] : L"default");
            if (undo) UndoIconValue(k, v[0], bn);
            else SetIconValue(k, v[0], bn, IconFile(v[1]));
        }
    }
    // files of a type Windows does not know
    if (undo) UndoDefaultIcon(L"Software\\Classes\\Unknown\\DefaultIcon", L"Unknown");
    else SetDefaultIcon(L"Software\\Classes\\Unknown\\DefaultIcon", L"Unknown", IconFile(L"file_generic"));
}

static std::wstring DriveKey(wchar_t letter) {
    return std::wstring(L"Software\\Classes\\Applications\\Explorer.exe\\Drives\\") + letter + L"\\DefaultIcon";
}
static std::wstring IniOf(const GUID& id) {
    PWSTR p = nullptr;
    std::wstring s;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p)) && p) s = std::wstring(p) + L"\\desktop.ini";
    CoTaskMemFree(p);
    return s;
}

// Folders on the Desktop: give each one a desktop.ini icon so it shows the Neon folder even when it
// has files inside (otherwise Explorer draws a yellow preview folder). Tracked so Restore can undo it.
static const wchar_t* kDeskKey = L"Software\\NeonBlack\\DesktopFolders";  // value name = folder, data 1 = we created desktop.ini, 2 = we only added the icon line

static void TagFoldersIn(const GUID& where);
static void TagDesktopFolders() {
    TagFoldersIn(FOLDERID_Desktop);         // my Desktop
    TagFoldersIn(FOLDERID_PublicDesktop);   // all users' Desktop (skipped if not writable)
    TagFoldersIn(FOLDERID_Programs);        // my Start Menu folders (7-Zip, Android Studio, ...)
    TagFoldersIn(FOLDERID_CommonPrograms);  // all users' Start Menu folders (written by the admin helper)
}
static void TagFoldersIn(const GUID& where) {
    PWSTR p = nullptr;
    if (FAILED(SHGetKnownFolderPath(where, 0, nullptr, &p)) || !p) return;
    std::wstring desk = p;
    CoTaskMemFree(p);
    std::wstring icon = gDir + L"\\folder.ico,0";
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((desk + L"\\*").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_REPARSE_POINT)))
            continue;
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        std::wstring dir = desk + L"\\" + fd.cFileName, ini = dir + L"\\desktop.ini";
        if (RegGet(HKEY_CURRENT_USER, kDeskKey, dir.c_str(), 0)) continue;  // already ours
        DWORD mode;
        if (GetFileAttributesW(ini.c_str()) == INVALID_FILE_ATTRIBUTES) mode = 1;
        else {
            wchar_t cur[512];
            GetPrivateProfileStringW(L".ShellClassInfo", L"IconResource", L"", cur, 512, ini.c_str());
            wchar_t cur2[512];
            GetPrivateProfileStringW(L".ShellClassInfo", L"IconFile", L"", cur2, 512, ini.c_str());
            if (cur[0] || cur2[0]) continue;  // the folder already has its own icon: leave it
            mode = 2;
        }
        SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (!WritePrivateProfileStringW(L".ShellClassInfo", L"IconResource", icon.c_str(), ini.c_str())) continue;
        SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
        PathMakeSystemFolderW(dir.c_str());
        RegPut(HKEY_CURRENT_USER, kDeskKey, dir.c_str(), mode);
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, dir.c_str(), nullptr);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
}

static void UntagDesktopFolders() {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kDeskKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    std::vector<std::pair<std::wstring, DWORD>> items;
    wchar_t name[1024];
    for (DWORD i = 0;; i++) {
        DWORD nl = 1024, v = 0, vs = sizeof(v), type;
        if (RegEnumValueW(k, i, name, &nl, nullptr, &type, (BYTE*)&v, &vs) != ERROR_SUCCESS) break;
        items.push_back({name, v});
    }
    RegCloseKey(k);
    for (auto& it : items) {
        std::wstring ini = it.first + L"\\desktop.ini";
        SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (it.second == 1) {
            DeleteFileW(ini.c_str());
            PathUnmakeSystemFolderW(it.first.c_str());
        } else {
            WritePrivateProfileStringW(L".ShellClassInfo", L"IconResource", nullptr, ini.c_str());
            SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
        }
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, it.first.c_str(), nullptr);
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, kDeskKey);
}

// ------------------------------------------------------------------ theme-tinted app icons (shortcuts)
// Every .lnk on the Desktop, in the Start Menu and pinned to the taskbar gets a copy of its icon recoloured
// in the theme colour (dark -> black, mid -> accent, light -> near white), kept in <dir>\appicons.
// The original icon location is remembered per shortcut so Restore puts it back.
static const wchar_t* kLinkKey = L"Software\\NeonBlack\\LinkIcons";
static const wchar_t* kLinkKeyCommon = L"Software\\NeonBlack\\LinkIconsCommon";

static bool IconPixels(HICON h, int& w, int& hgt, std::vector<DWORD>& px) {
    ICONINFO ii;
    if (!GetIconInfo(h, &ii)) return false;
    BITMAP bm = {};
    GetObjectW(ii.hbmColor ? ii.hbmColor : ii.hbmMask, sizeof(bm), &bm);
    w = bm.bmWidth;
    hgt = ii.hbmColor ? bm.bmHeight : bm.bmHeight / 2;
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -hgt;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    px.assign((size_t)w * hgt, 0);
    HDC dc = GetDC(nullptr);
    bool ok = ii.hbmColor && GetDIBits(dc, ii.hbmColor, 0, hgt, px.data(), &bi, DIB_RGB_COLORS);
    bool alpha = false;
    for (DWORD p : px) if (p >> 24) { alpha = true; break; }
    if (ok && !alpha) {  // old-style icon: take transparency from the mask
        std::vector<DWORD> mask((size_t)w * hgt);
        if (GetDIBits(dc, ii.hbmMask, 0, hgt, mask.data(), &bi, DIB_RGB_COLORS))
            for (size_t i = 0; i < px.size(); i++) px[i] = (px[i] & 0xFFFFFF) | ((mask[i] & 0xFFFFFF) ? 0 : 0xFF000000);
    }
    ReleaseDC(nullptr, dc);
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    return ok;
}

static void TintPixels(std::vector<DWORD>& px, COLORREF acc) {
    int ar = GetRValue(acc), ag = GetGValue(acc), ab = GetBValue(acc);
    for (DWORD& p : px) {
        int a = p >> 24;
        if (!a) continue;
        int r = (p >> 16) & 255, g = (p >> 8) & 255, b = p & 255;
        double l = (0.30 * r + 0.59 * g + 0.11 * b) / 255.0;
        l = l < 0.12 ? 0 : (l - 0.12) / 0.80;
        if (l > 1) l = 1;
        double R, G, B;
        if (l < 0.62) { double t = l / 0.62; R = 12 + (ar - 12) * t; G = 12 + (ag - 12) * t; B = 14 + (ab - 14) * t; }
        else { double t = (l - 0.62) / 0.38 * 0.7; R = ar + (255 - ar) * t; G = ag + (255 - ag) * t; B = ab + (255 - ab) * t; }
        p = ((DWORD)a << 24) | ((DWORD)R << 16) | ((DWORD)G << 8) | (DWORD)B;
    }
}

static bool PngBytes(Bitmap& src, int size, std::vector<BYTE>& out) {
    Bitmap dst(size, size, PixelFormat32bppARGB);
    {
        Graphics g(&dst);
        g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        g.Clear(Color(0, 0, 0, 0));
        g.DrawImage(&src, 0, 0, size, size);
    }
    IStream* st = nullptr;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &st))) return false;
    CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    bool ok = dst.Save(st, &png, nullptr) == Ok;
    if (ok) {
        HGLOBAL hg;
        GetHGlobalFromStream(st, &hg);
        SIZE_T n = GlobalSize(hg);
        BYTE* d = (BYTE*)GlobalLock(hg);
        STATSTG ss;
        st->Stat(&ss, STATFLAG_NONAME);
        n = (SIZE_T)ss.cbSize.QuadPart;
        out.assign(d, d + n);
        GlobalUnlock(hg);
    }
    st->Release();
    return ok;
}

// icon source ("file,index") -> tinted .ico at outPath
static bool MakeTintedIco(const std::wstring& file, int index, const std::wstring& outPath, COLORREF acc) {
    HICON h = nullptr;
    UINT id;
    if (PrivateExtractIconsW(file.c_str(), index, 256, 256, &h, &id, 1, 0) != 1 || !h)
        if (PrivateExtractIconsW(file.c_str(), index, 48, 48, &h, &id, 1, 0) != 1 || !h) return false;
    int w, hgt;
    std::vector<DWORD> px;
    bool ok = IconPixels(h, w, hgt, px);
    DestroyIcon(h);
    if (!ok || w <= 0 || hgt <= 0) return false;
    TintPixels(px, acc);
    Bitmap src(w, hgt, w * 4, PixelFormat32bppARGB, (BYTE*)px.data());
    const int sizes[] = {256, 48, 32, 16};
    std::vector<std::vector<BYTE>> imgs;
    std::vector<int> used;
    for (int s : sizes) {
        if (s > w && s != 48 && s != 32 && s != 16) continue;  // no blurry upscale to 256
        std::vector<BYTE> b;
        if (PngBytes(src, s, b)) { imgs.push_back(b); used.push_back(s); }
    }
    if (imgs.empty()) return false;
    std::vector<BYTE> ico;
    auto put16 = [&](WORD v) { ico.push_back(v & 255); ico.push_back(v >> 8); };
    auto put32 = [&](DWORD v) { for (int i = 0; i < 4; i++) ico.push_back((v >> (8 * i)) & 255); };
    put16(0); put16(1); put16((WORD)imgs.size());
    DWORD off = 6 + 16 * (DWORD)imgs.size();
    for (size_t i = 0; i < imgs.size(); i++) {
        ico.push_back(used[i] >= 256 ? 0 : (BYTE)used[i]);
        ico.push_back(used[i] >= 256 ? 0 : (BYTE)used[i]);
        ico.push_back(0); ico.push_back(0);
        put16(1); put16(32);
        put32((DWORD)imgs[i].size()); put32(off);
        off += (DWORD)imgs[i].size();
    }
    for (auto& b : imgs) ico.insert(ico.end(), b.begin(), b.end());
    HANDLE f = CreateFileW(outPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wr;
    WriteFile(f, ico.data(), (DWORD)ico.size(), &wr, nullptr);
    CloseHandle(f);
    return true;
}

static std::wstring LinkIconName(const std::wstring& lnk) {
    DWORD hsh = 2166136261u;
    for (wchar_t c : lnk) { hsh ^= towlower(c); hsh *= 16777619u; }
    wchar_t b[32];
    swprintf(b, 32, L"%08lx.ico", (unsigned long)hsh);
    return gDir + L"\\appicons\\" + b;
}

// common = all-users folders (needs the admin helper)
static std::vector<std::wstring> LinkFolders(bool common) {
    std::vector<std::wstring> v;
    const KNOWNFOLDERID* ids[] = {common ? &FOLDERID_PublicDesktop : &FOLDERID_Desktop,
                                  common ? &FOLDERID_CommonPrograms : &FOLDERID_Programs};
    for (auto id : ids) {
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(*id, 0, nullptr, &p)) && p) v.push_back(p);
        CoTaskMemFree(p);
    }
    if (!common) {
        wchar_t ad[MAX_PATH];
        if (GetEnvironmentVariableW(L"APPDATA", ad, MAX_PATH))
            v.push_back(std::wstring(ad) + L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar");
    }
    return v;
}

static void CollectLinks(const std::wstring& dir, std::vector<std::wstring>& out, int depth = 0) {
    WIN32_FIND_DATAW fd;
    HANDLE f = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (f == INVALID_HANDLE_VALUE) return;
    do {
        std::wstring n = fd.cFileName;
        if (n == L"." || n == L"..") continue;
        std::wstring full = dir + L"\\" + n;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) { if (depth < 4) CollectLinks(full, out, depth + 1); }
        else if (n.size() > 4 && !_wcsicmp(n.c_str() + n.size() - 4, L".lnk")) out.push_back(full);
    } while (FindNextFileW(f, &fd));
    FindClose(f);
}

// Tint every shortcut not done yet (or all of them when `recolor`, after a colour change).
static void TintLinks(bool common, DWORD color, bool recolor) {
    const wchar_t* key = common ? kLinkKeyCommon : kLinkKey;
    CreateDirectoryW((gDir + L"\\appicons").c_str(), nullptr);
    COLORREF acc = RGB(kColors[color].r, kColors[color].g, kColors[color].b);
    std::vector<std::wstring> links;
    for (auto& d : LinkFolders(common)) CollectLinks(d, links);
    for (auto& lnk : links) {
        std::wstring old = RegGetStr(HKEY_CURRENT_USER, key, lnk.c_str(), L"");
        if (!old.empty() && !recolor) continue;
        IShellLinkW* sl = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) continue;
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf)) && SUCCEEDED(pf->Load(lnk.c_str(), STGM_READWRITE))) {
            std::wstring src;
            int idx = 0;
            if (!old.empty()) {  // recolour: start again from the original icon
                if (old != kNone) { size_t c = old.find_last_of(L','); src = old.substr(0, c); idx = _wtoi(old.c_str() + c + 1); }
            } else {
                wchar_t loc[MAX_PATH] = L"";
                sl->GetIconLocation(loc, MAX_PATH, &idx);
                src = loc;
                old = src.empty() ? kNone : src + L"," + std::to_wstring(idx);
            }
            if (src.empty()) {  // no icon set: the target's own icon
                wchar_t target[MAX_PATH] = L"";
                sl->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH);
                src = target;
                idx = 0;
            }
            wchar_t exp[MAX_PATH];
            ExpandEnvironmentStringsW(src.c_str(), exp, MAX_PATH);
            std::wstring ico = LinkIconName(lnk);
            if (exp[0] && MakeTintedIco(exp, idx, ico, acc)) {
                RegPutStr(HKEY_CURRENT_USER, key, lnk.c_str(), old);
                sl->SetIconLocation(ico.c_str(), 0);
                pf->Save(nullptr, TRUE);
                SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, lnk.c_str(), nullptr);
            }
        }
        if (pf) pf->Release();
        sl->Release();
    }
}

static void UntintLinks(bool common) {
    const wchar_t* key = common ? kLinkKeyCommon : kLinkKey;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key, 0, KEY_READ, &k) != ERROR_SUCCESS) return;
    std::vector<std::pair<std::wstring, std::wstring>> items;
    wchar_t name[1024], data[1024];
    for (DWORD i = 0;; i++) {
        DWORD nl = 1024, dl = sizeof(data), type;
        if (RegEnumValueW(k, i, name, &nl, nullptr, &type, (BYTE*)data, &dl) != ERROR_SUCCESS) break;
        items.push_back({name, data});
    }
    RegCloseKey(k);
    for (auto& it : items) {
        IShellLinkW* sl = nullptr;
        if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) continue;
        IPersistFile* pf = nullptr;
        if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf)) && SUCCEEDED(pf->Load(it.first.c_str(), STGM_READWRITE))) {
            if (it.second == kNone) sl->SetIconLocation(L"", 0);
            else {
                size_t c = it.second.find_last_of(L',');
                sl->SetIconLocation(it.second.substr(0, c).c_str(), _wtoi(it.second.c_str() + c + 1));
            }
            pf->Save(nullptr, TRUE);
            SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, it.first.c_str(), nullptr);
        }
        if (pf) pf->Release();
        sl->Release();
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, key);
}

static void ApplyIcons(DWORD color) {
    CopyIcons(color);
    // the Start menu is a sandboxed (AppContainer) app: let such apps *read* our icons, or it shows Windows' own
    RunHidden(L"icacls.exe \"" + gDir + L"\" /grant *S-1-15-2-1:(OI)(CI)RX /T /C /Q");
    TagDesktopFolders();
    // drives
    wchar_t sys[MAX_PATH] = L"C:";
    GetSystemWindowsDirectoryW(sys, MAX_PATH);
    DWORD mask = GetLogicalDrives();
    for (int i = 2; i < 26; i++) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[4] = {wchar_t(L'A' + i), L':', L'\\', 0};
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;
        bool isSys = towupper(sys[0]) == root[0];
        SetDefaultIcon(DriveKey(root[0]), std::wstring(L"Drive_") + root[0], IconFile(isSys ? L"drive_system" : L"drive"));
    }
    SetSystemIcons(false);
    // This PC entries
    for (auto& ci : kClsidIcons)
        SetDefaultIcon(std::wstring(L"Software\\Classes\\CLSID\\") + ci[0] + L"\\DefaultIcon", std::wstring(L"Clsid_") + ci[0], IconFile(ci[1]));
    // file types
    for (auto& ft : kFileTypes) {
        std::wstring prog = ProgIdOf(ft[0]);
        std::wstring key = std::wstring(L"Software\\Classes\\") + (prog.empty() ? ft[0] : prog.c_str()) + L"\\DefaultIcon";
        SetDefaultIcon(key, std::wstring(L"Type_") + ft[0], IconFile(ft[1]));
        RegPutStr(HKEY_CURRENT_USER, kIconBackupKey, (std::wstring(L"TypeKey_") + ft[0]).c_str(), key);
    }
    // special folders (desktop.ini IconResource)
    for (auto& sf : kSpecial) {
        std::wstring ini = IniOf(sf.id);
        if (ini.empty()) continue;
        std::wstring bk = std::wstring(L"Ini_") + sf.name;
        if (RegGetStr(HKEY_CURRENT_USER, kIconBackupKey, bk.c_str(), L"").empty()) {
            wchar_t old[512];
            GetPrivateProfileStringW(L".ShellClassInfo", L"IconResource", kNone, old, 512, ini.c_str());
            RegPutStr(HKEY_CURRENT_USER, kIconBackupKey, bk.c_str(), old);
            RegPutStr(HKEY_CURRENT_USER, kIconBackupKey, (bk + L"_path").c_str(), ini);
        }
        DWORD attr = GetFileAttributesW(ini.c_str());
        if (attr != INVALID_FILE_ATTRIBUTES) SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_NORMAL);
        WritePrivateProfileStringW(L".ShellClassInfo", L"IconResource", (IconFile(sf.name) + L",0").c_str(), ini.c_str());
        SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
        std::wstring dir = ini.substr(0, ini.size() - 12);
        PathMakeSystemFolderW(dir.c_str());
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, dir.c_str(), nullptr);
    }
    // app shortcuts in the theme colour (all of them again: this runs on first apply and on colour changes)
    if (RegGet(HKEY_CURRENT_USER, kRegKey, L"AppIcons", 1)) TintLinks(false, color, true);
    RegPut(HKEY_CURRENT_USER, kRegKey, L"IconsColor", color);
    RefreshIcons();
}

static void RemoveIcons() {
    UntintLinks(false);
    UntagDesktopFolders();
    SetSystemIcons(true);
    for (int i = 2; i < 26; i++) UndoDefaultIcon(DriveKey(wchar_t(L'A' + i)), std::wstring(L"Drive_") + wchar_t(L'A' + i));
    for (auto& ci : kClsidIcons)
        UndoDefaultIcon(std::wstring(L"Software\\Classes\\CLSID\\") + ci[0] + L"\\DefaultIcon", std::wstring(L"Clsid_") + ci[0]);
    for (auto& ft : kFileTypes) {
        std::wstring key = RegGetStr(HKEY_CURRENT_USER, kIconBackupKey, (std::wstring(L"TypeKey_") + ft[0]).c_str(), L"");
        if (!key.empty()) UndoDefaultIcon(key, std::wstring(L"Type_") + ft[0]);
    }
    for (auto& sf : kSpecial) {
        std::wstring bk = std::wstring(L"Ini_") + sf.name;
        std::wstring old = RegGetStr(HKEY_CURRENT_USER, kIconBackupKey, bk.c_str(), L"");
        std::wstring ini = RegGetStr(HKEY_CURRENT_USER, kIconBackupKey, (bk + L"_path").c_str(), L"");
        if (old.empty() || ini.empty()) continue;
        SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_NORMAL);
        WritePrivateProfileStringW(L".ShellClassInfo", L"IconResource", old == kNone ? nullptr : old.c_str(), ini.c_str());
        SetFileAttributesW(ini.c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
        std::wstring dir = ini.substr(0, ini.size() - 12);
        SHChangeNotify(SHCNE_UPDATEITEM, SHCNF_PATHW, dir.c_str(), nullptr);
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, kIconBackupKey);
    // the generic folder icon lives in HKLM: removing it needs one admin prompt
    if (!RegGetStr(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Icons", L"3", L"").empty()) {
        SHELLEXECUTEINFOW se;
        ZeroMemory(&se, sizeof(se));
        se.cbSize = sizeof(se);
        se.fMask = SEE_MASK_NOCLOSEPROCESS;
        se.lpVerb = L"runas";
        se.lpFile = L"reg.exe";
        se.lpParameters = L"delete \"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Icons\" /f";
        se.nShow = SW_HIDE;
        if (ShellExecuteExW(&se) && se.hProcess) { WaitForSingleObject(se.hProcess, 60000); CloseHandle(se.hProcess); }
    }
    RefreshIcons();
}

static void DarkSysColors(DWORD color);
static void OldSysColors();
static void BrowserColors(DWORD color, bool undo);

// Start menu / Action Center colour. Windows 10 paints Start with entry 4 of the accent palette, which for a bright
// accent is a harsh, loud colour. We write our own palette: the light shades and the accent stay, the dark shades
// (4..6) become a deep tint of the accent, so with transparency on Start is a soft, blurred, dark tinted glass.
static const wchar_t* kAccentKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent";

// 8 palette entries (R,G,B,A): 0..2 lighter shades, 3 the accent, 4..6 darker shades, 7 grey.
// f = scale factor per entry (above 1 = brighter, clamped).
static void WritePalette(BYTE r, BYTE g, BYTE b, const double f[7]) {
    BYTE pal[32];
    const BYTE c[3] = {r, g, b};
    for (int e = 0; e < 7; e++) {
        for (int i = 0; i < 3; i++) {
            double v = c[i] * f[e];
            if (f[e] > 1) v += (f[e] - 1) * 40;  // light shades also lift dark channels a little
            pal[e * 4 + i] = (BYTE)(v > 255 ? 255 : v);
        }
        pal[e * 4 + 3] = 0xFF;
    }
    pal[28] = 0x88, pal[29] = 0x88, pal[30] = 0x88, pal[31] = 0x00;
    RegSetKeyValueW(HKEY_CURRENT_USER, kAccentKey, L"AccentPalette", REG_BINARY, pal, 32);
    auto abgr = [](const BYTE* p) { return (DWORD)0xFF000000 | (p[2] << 16) | (p[1] << 8) | p[0]; };
    RegPut(HKEY_CURRENT_USER, kAccentKey, L"StartColorMenu", abgr(pal + 16));
    RegPut(HKEY_CURRENT_USER, kAccentKey, L"AccentColorMenu", abgr(pal + 12));
}

static void SoftStartColors(DWORD color) {
    const ColorDef& k = kColors[color];
    const double f[7] = {1.42, 1.27, 1.14, 1.0, 0.24, 0.14, 0.09};  // 4..6 = deep tint for Start / Action Center
    WritePalette(k.r, k.g, k.b, f);
}
// true when the Start menu palette is still ours (Windows rebuilds it when a .theme is applied or the accent changes)
static bool StartColorsOk(DWORD color) {
    const ColorDef& k = kColors[color];
    BYTE pal[32];
    DWORD sz = sizeof(pal);
    if (RegGetValueW(HKEY_CURRENT_USER, kAccentKey, L"AccentPalette", RRF_RT_REG_BINARY, nullptr, pal, &sz) != ERROR_SUCCESS ||
        sz != 32) return false;
    return pal[16] == (BYTE)(k.r * 0.24) && pal[17] == (BYTE)(k.g * 0.24) && pal[18] == (BYTE)(k.b * 0.24) &&
           pal[12] == k.r && pal[13] == k.g && pal[14] == k.b;
}

// Restore: a normal Windows-style palette built from the (restored) accent colour
static void OldStartColors() {
    DWORD a = RegGet(HKEY_CURRENT_USER, kDwm, L"AccentColor", 0xFFD77800);  // ABGR, default Windows blue
    const double f[7] = {1.42, 1.27, 1.14, 1.0, 0.86, 0.72, 0.51};
    WritePalette((BYTE)(a & 0xFF), (BYTE)((a >> 8) & 0xFF), (BYTE)((a >> 16) & 0xFF), f);
}
// Start menu reads its colours only when it starts; it restarts on its own after this.
static void RestartStartMenu() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W pe{sizeof(pe)};
    if (snap == INVALID_HANDLE_VALUE) return;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        // Start menu, and Action Center / notification area (ShellExperienceHost): both restart on their own
        if (_wcsicmp(pe.szExeFile, L"StartMenuExperienceHost.exe") != 0 &&
            _wcsicmp(pe.szExeFile, L"ShellExperienceHost.exe") != 0) continue;
        HANDLE h = OpenProcess(PROCESS_TERMINATE, FALSE, pe.th32ProcessID);
        if (h) { TerminateProcess(h, 0); CloseHandle(h); }
    }
    CloseHandle(snap);
}

static void ApplyLookNeon(Cfg c) {
    std::wstring dir = ThemeDir(c.color);
    std::wstring wp = dir + L"\\wallpaper.png";
    PictureBackground();
    SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, (void*)wp.c_str(), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    for (int i = 0; i < kCursorCount; i++)
        RegPutStr(HKEY_CURRENT_USER, kCursorsKey, kCursorMap[i][0], dir + L"\\cursors\\" + kCursorMap[i][1], REG_EXPAND_SZ);
    RegPutStr(HKEY_CURRENT_USER, kCursorsKey, nullptr, L"BD Neon");
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    RegPut(HKEY_CURRENT_USER, kPersonalize, L"AppsUseLightTheme", 0);
    RegPut(HKEY_CURRENT_USER, kPersonalize, L"SystemUsesLightTheme", 0);
    RegPut(HKEY_CURRENT_USER, kPersonalize, L"EnableTransparency", 1);  // Start menu blur; "Solid black" is done on the taskbar itself
    RegPut(HKEY_CURRENT_USER, kPersonalize, L"ColorPrevalence", c.accentBars ? 1 : 0);
    RegPut(HKEY_CURRENT_USER, kDwm, L"ColorPrevalence", c.accentBars ? 1 : 0);
    const ColorDef& k = kColors[c.color];
    bool startChanged = RegGet(HKEY_CURRENT_USER, kRegKey, L"SoftStartColor", 99) != c.color;
    SoftStartColors(c.color);
    if (c.allApps) DarkSysColors(c.color);  // classic apps (Notepad, Task Manager, dialogs) go dark too
    else { OldSysColors(); SetHighlight(k.r, k.g, k.b, k.r, k.g, k.b); }
    Broadcast();
    if (startChanged) { RestartStartMenu(); RegPut(HKEY_CURRENT_USER, kRegKey, L"SoftStartColor", c.color); }
    RegPut(HKEY_CURRENT_USER, kRegKey, L"OldLookActive", 0);
}

static void ApplyLookOld() {
    OldSysColors();
    std::wstring wp = RegGetStr(HKEY_CURRENT_USER, kOldKey, L"Wallpaper", L"C:\\Windows\\web\\wallpaper\\Windows\\img0.jpg");
    PictureBackground();
    SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0, (void*)wp.c_str(), SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    for (int i = 0; i < kCursorCount; i++) {
        std::wstring v = RegGetStr(HKEY_CURRENT_USER, kOldKey, (std::wstring(L"Cursor_") + kCursorMap[i][0]).c_str(), L"");
        RegPutStr(HKEY_CURRENT_USER, kCursorsKey, kCursorMap[i][0], v, REG_EXPAND_SZ);
    }
    RegPutStr(HKEY_CURRENT_USER, kCursorsKey, nullptr, RegGetStr(HKEY_CURRENT_USER, kOldKey, L"CursorScheme", L"Windows Default"));
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
    RegPut(HKEY_CURRENT_USER, kPersonalize, L"AppsUseLightTheme", RegGet(HKEY_CURRENT_USER, kOldKey, L"AppsUseLightTheme", 1));
    RegPut(HKEY_CURRENT_USER, kPersonalize, L"SystemUsesLightTheme", RegGet(HKEY_CURRENT_USER, kOldKey, L"SystemUsesLightTheme", 1));
    RegPut(HKEY_CURRENT_USER, kPersonalize, L"EnableTransparency", RegGet(HKEY_CURRENT_USER, kOldKey, L"EnableTransparency", 1));
    RegPut(HKEY_CURRENT_USER, kPersonalize, L"ColorPrevalence", RegGet(HKEY_CURRENT_USER, kOldKey, L"ColorPrevalence", 0));
    RegPut(HKEY_CURRENT_USER, kDwm, L"ColorPrevalence", RegGet(HKEY_CURRENT_USER, kOldKey, L"DwmColorPrevalence", 0));
    BYTE r, g, b, hr, hg, hb;
    ParseRgb(RegGetStr(HKEY_CURRENT_USER, kOldKey, L"Hilight", L"0 120 215"), r, g, b);
    ParseRgb(RegGetStr(HKEY_CURRENT_USER, kOldKey, L"HotTrackingColor", L"0 102 204"), hr, hg, hb);
    SetHighlight(r, g, b, hr, hg, hb);
    OldStartColors();
    Broadcast();
    RestartStartMenu();
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kRegKey, L"SoftStartColor");
    RegPut(HKEY_CURRENT_USER, kRegKey, L"OldLookActive", 1);
}

// ------------------------------------------------------------------ taskbar
struct ACCENTPOLICY { int state; int flags; DWORD color; int anim; };
struct WCADATA { int attr; void* data; SIZE_T size; };
typedef BOOL(WINAPI* SetWCA)(HWND, WCADATA*);

// state 0 = Windows default, 1 = opaque colour (AABBGGRR), 2 = fully clear
static void SetTaskbarAccent(HWND h, int state, DWORD color = 0) {
    static SetWCA fn = (SetWCA)(void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
    if (!fn || !h) return;
    ACCENTPOLICY p = {state, state ? 2 : 0, color, 0};
    WCADATA d = {19, &p, sizeof(p)};
    fn(h, &d);
}

static bool FullscreenInFront() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    wchar_t cls[64] = {0};
    GetClassNameW(fg, cls, 64);
    if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Shell_TrayWnd")) return false;
    RECT r;
    GetWindowRect(fg, &r);
    MONITORINFO mi;
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST), &mi);
    return r.left <= mi.rcMonitor.left && r.top <= mi.rcMonitor.top &&
           r.right >= mi.rcMonitor.right && r.bottom >= mi.rcMonitor.bottom;
}

static int IconsWidth(IUIAutomation* uia, IUIAutomationCondition* cond, HWND list) {
    IUIAutomationElement* el = nullptr;
    if (FAILED(uia->ElementFromHandle(list, &el)) || !el) return 0;
    int total = 0;
    IUIAutomationElementArray* arr = nullptr;
    if (SUCCEEDED(el->FindAll(TreeScope_Children, cond, &arr)) && arr) {
        int n = 0;
        arr->get_Length(&n);
        for (int i = 0; i < n; i++) {
            IUIAutomationElement* c = nullptr;
            if (SUCCEEDED(arr->GetElement(i, &c)) && c) {
                RECT r;
                if (SUCCEEDED(c->get_CurrentBoundingRectangle(&r))) total += r.right - r.left;
                c->Release();
            }
        }
        arr->Release();
    }
    el->Release();
    return total;
}

static void Slide(HWND list, int from, int to, int y) {
    const int steps = 10;
    for (int i = 1; i <= steps; i++) {
        double t = (double)i / steps, e = 1 - std::pow(1 - t, 3);
        int x = from + (int)std::lround((to - from) * e);
        if (gSh) gSh->offset = x;  // the hook inside explorer holds the list at this x
        SetWindowPos(list, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        Sleep(12);
    }
}

struct TaskbarParts { HWND tray, sw, list; };
static TaskbarParts FindTaskbar() {
    TaskbarParts t = {FindWindowW(L"Shell_TrayWnd", nullptr), nullptr, nullptr};
    HWND rebar = FindWindowExW(t.tray, nullptr, L"ReBarWindow32", nullptr);
    t.sw = FindWindowExW(rebar, nullptr, L"MSTaskSwWClass", nullptr);
    t.list = FindWindowExW(t.sw, nullptr, L"MSTaskListWClass", nullptr);
    return t;
}

// ------------------------------------------------------------------ explorer hook (neonhook dll)
static void SyncShared() {
    if (!gSh) return;
    bool active = gInstalled && !gInGame;
    gSh->accent = RGB(kColors[gCfg.color].r, kColors[gCfg.color].g, kColors[gCfg.color].b);
    gSh->colorIndex = (LONG)gCfg.color;
    gSh->folderArt = 1;
    gSh->enabled = active && gCfg.explorer;
    gSh->center = active && gCenter;
    bool all = active && gCfg.allApps;
    gSh->allApps = all;
    gSh->hookerRun = all;
    gSh->taskbarMono = active && gCfg.taskbarMono;
    if (gWnd) PostMessageW(gWnd, WM_APP_GLOBALHOOK, all, 0);  // the main (message-pumping) thread owns it
}

// The shared block, readable/writable from any integrity level (admin helper, normal apps, low-IL apps).
static Shared* OpenShared(bool create) {
    HANDLE m = nullptr;
    if (create) {
        SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, FALSE};
        PSECURITY_DESCRIPTOR sd = nullptr;
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(kSharedSddl, SDDL_REVISION_1, &sd, nullptr)) sa.lpSecurityDescriptor = sd;
        m = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, sizeof(Shared), kSharedName);
        if (sd) LocalFree(sd);
    } else {
        m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, kSharedName);
    }
    return m ? (Shared*)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)) : nullptr;
}

// Global WH_GETMESSAGE hook: loads the dll into every 64-bit GUI app of this integrity level.
static HHOOK gGlobalHook;
static void SetGlobalHook(bool on) {
    if (on && !gGlobalHook) {
        if (!gHookDll) gHookDll = LoadLibraryW((gDir + L"\\" + kHookDllName).c_str());
        FARPROC proc = gHookDll ? GetProcAddress(gHookDll, "NbGetMsgProc") : nullptr;
        if (proc) gGlobalHook = SetWindowsHookExW(WH_GETMESSAGE, (HOOKPROC)(void*)proc, gHookDll, 0);
    } else if (!on && gGlobalHook) {
        UnhookWindowsHookEx(gGlobalHook);
        gGlobalHook = nullptr;
    }
}

static void HelperBrowserColors(const std::wstring& want);

// 32-bit partner (BDNeon32.exe) for 32-bit apps; it exits by itself when the watched process is gone.
static void StartHook32(const wchar_t* watchMutex) {
    std::wstring exe = gDir + L"\\BDNeon32.exe";
    if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    std::wstring cmd = L"\"" + exe + L"\" --watch " + watchMutex;
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi;
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, gDir.c_str(), &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
}

// Admin helper (--hooker): started elevated by a logon task, so admin apps like Task Manager get the hook too.
// It also writes the admin-only browser colour policies the main app asks for.
// ------------------------------------------------------------------ Start menu folder image (admin helper only)
// The Start menu's All apps list draws every folder with one built-in yellow image (resource StartUI/Assets/Folder)
// that lives inside Windows.UI.ShellCommon.pri. Desktop.ini and icon settings never reach it. We swap that one PNG
// in place for the theme's folder (same byte length, padded with a private PNG chunk "bdNe"), keep the original file
// in Backup\, and Restore writes the original back. Windows Update may replace the file: then it is simply done again.
static const char kStartMark[4] = {'b', 'd', 'N', 'e'};

static std::wstring StartPriPath() {
    wchar_t w[MAX_PATH];
    GetWindowsDirectoryW(w, MAX_PATH);
    return std::wstring(w) + L"\\SystemResources\\Windows.UI.ShellCommon\\Windows.UI.ShellCommon.pri";
}
static std::wstring StartPriBackup() { return gDir + L"\\Backup\\Windows.UI.ShellCommon.pri.orig"; }

static bool ReadAll(const std::wstring& p, std::vector<BYTE>& out) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    bool ok = GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart < (64 << 20);
    if (ok) {
        out.resize((size_t)sz.QuadPart);
        DWORD got = 0;
        ok = ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size();
    }
    CloseHandle(h);
    return ok;
}
static bool WriteAll(const std::wstring& p, const std::vector<BYTE>& data) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    bool ok = WriteFile(h, data.data(), (DWORD)data.size(), &put, nullptr) && put == data.size();
    CloseHandle(h);
    return ok;
}
static void RunWait(std::wstring cmd) {
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi;
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 30000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
}
static DWORD Crc32(const BYTE* p, size_t n) {
    DWORD c = 0xFFFFFFFF;
    for (size_t i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & (0 - (c & 1)));
    }
    return ~c;
}
static bool HasMark(const std::vector<BYTE>& f) {
    return std::search(f.begin(), f.end(), kStartMark, kStartMark + 4) != f.end();
}

// Finds the yellow folder PNG: 256x256, shape wider than tall, mostly yellow. Returns its offset and length.
static bool FindStartFolderPng(const std::vector<BYTE>& f, size_t& off, size_t& len) {
    static const BYTE sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    static const BYTE iend[8] = {'I', 'E', 'N', 'D', 0xAE, 0x42, 0x60, 0x82};
    for (auto it = f.begin(); (it = std::search(it, f.end(), sig, sig + 8)) != f.end(); ++it) {
        auto e = std::search(it, f.end(), iend, iend + 8);
        if (e == f.end()) break;
        size_t o = it - f.begin(), n = (e - it) + 8;
        if (n < 33 || f[o + 16] || f[o + 17] || f[o + 18] != 1 || f[o + 19] != 0 || f[o + 20] || f[o + 21] ||
            f[o + 22] != 1 || f[o + 23] != 0) continue;  // IHDR 256 x 256
        IStream* st = SHCreateMemStream(f.data() + o, (UINT)n);
        if (!st) continue;
        Bitmap* bmp = Bitmap::FromStream(st);
        bool hit = false;
        if (bmp && bmp->GetLastStatus() == Ok) {
            int x0 = 256, y0 = 256, x1 = 0, y1 = 0;
            double r = 0, g = 0, b = 0, cnt = 0;
            for (int y = 0; y < 256; y += 2)
                for (int x = 0; x < 256; x += 2) {
                    Color c;
                    bmp->GetPixel(x, y, &c);
                    if (c.GetA() < 128) continue;
                    x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
                    r += c.GetR(), g += c.GetG(), b += c.GetB(), cnt++;
                }
            if (cnt > 100) {
                r /= cnt, g /= cnt, b /= cnt;
                hit = (x1 - x0) > (y1 - y0) * 1.1 && r > 190 && g > 140 && b < 130;
            }
        }
        delete bmp;
        st->Release();
        if (hit) { off = o; len = n; return true; }
    }
    return false;
}

// Puts bytes into the protected file: take ownership, write (in place, or by replacing the file), give it back.
static bool PutStartPri(const std::vector<BYTE>& data) {
    std::wstring p = StartPriPath();
    RunWait(L"takeown.exe /f \"" + p + L"\" /a");
    RunWait(L"icacls.exe \"" + p + L"\" /grant *S-1-5-32-544:F");
    bool ok = false;
    for (int attempt = 0; attempt < 2 && !ok; attempt++) {
        HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD put = 0;
            ok = WriteFile(h, data.data(), (DWORD)data.size(), &put, nullptr) && put == data.size();
            SetEndOfFile(h);
            CloseHandle(h);
        }
        if (!ok && attempt == 0) { RestartStartMenu(); Sleep(300); }  // free the file and try once more
    }
    if (!ok) {  // still in use: move it aside and put a new file in its place
        std::wstring old = p + L".bdold";
        DeleteFileW(old.c_str());
        if (MoveFileExW(p.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            ok = WriteAll(p, data);
            if (ok) MoveFileExW(old.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            else MoveFileExW(old.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    }
    RunWait(L"icacls.exe \"" + p + L"\" /setowner \"NT SERVICE\\TrustedInstaller\"");
    RunWait(L"icacls.exe \"" + p + L"\" /grant:r *S-1-5-32-544:RX");
    return ok;
}

// Makes the Start menu folder the theme's folder. Cheap when it is already done.
static void EnsureStartFolder(DWORD color, bool verify) {
    if (!verify && RegGet(HKEY_CURRENT_USER, kRegKey, L"StartFolderColor", 99) == color) return;
    std::vector<BYTE> cur, orig, png;
    if (!ReadAll(StartPriPath(), cur)) return;
    if (!HasMark(cur)) {  // a Windows original (first time, or Windows Update replaced it): keep it as the backup
        CreateDirectoryW((gDir + L"\\Backup").c_str(), nullptr);
        if (!WriteAll(StartPriBackup(), cur)) return;
        orig = cur;
    } else if (!ReadAll(StartPriBackup(), orig) || orig.size() != cur.size()) {
        return;  // ours, but no matching backup: leave it alone
    }
    size_t off = 0, len = 0;
    if (!FindStartFolderPng(orig, off, len)) return;
    if (!ReadAll(ThemeDir(color) + L"\\icons\\startfolder.png", png) || png.size() + 12 > len || png.size() < 20) return;
    // our PNG + padding chunk "bdNe" right before IEND, so the image keeps exactly the old length
    std::vector<BYTE> blob(png.begin(), png.end() - 12);
    DWORD pad = (DWORD)(len - png.size() - 12);
    BYTE hdr[8] = {(BYTE)(pad >> 24), (BYTE)(pad >> 16), (BYTE)(pad >> 8), (BYTE)pad, 'b', 'd', 'N', 'e'};
    blob.insert(blob.end(), hdr, hdr + 8);
    blob.insert(blob.end(), pad, 0);
    DWORD crc = Crc32(blob.data() + blob.size() - pad - 4, pad + 4);
    BYTE c4[4] = {(BYTE)(crc >> 24), (BYTE)(crc >> 16), (BYTE)(crc >> 8), (BYTE)crc};
    blob.insert(blob.end(), c4, c4 + 4);
    blob.insert(blob.end(), png.end() - 12, png.end());
    std::vector<BYTE> want = orig;
    std::copy(blob.begin(), blob.end(), want.begin() + off);
    if (want == cur) { RegPut(HKEY_CURRENT_USER, kRegKey, L"StartFolderColor", color); return; }
    if (PutStartPri(want)) {
        RegPut(HKEY_CURRENT_USER, kRegKey, L"StartFolderColor", color);
        RestartStartMenu();
    }
}

// Restore: the original file back
static void RestoreStartFolder() {
    std::vector<BYTE> cur, orig;
    if (ReadAll(StartPriPath(), cur) && HasMark(cur) && ReadAll(StartPriBackup(), orig) && orig.size() == cur.size() &&
        !HasMark(orig) && PutStartPri(orig))
        RestartStartMenu();
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kRegKey, L"StartFolderColor");
}

static int RunHooker() {
    Shared* sh = OpenShared(false);
    if (!sh) sh = OpenShared(true);
    if (!sh) return 1;
    gSh = sh;
    HANDLE one = CreateMutexW(nullptr, TRUE, L"NeonBlackHookerMutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;
    StartHook32(L"NeonBlackHookerMutex");  // 32-bit admin apps
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SetTimer(nullptr, 1, 2000, nullptr);
    std::wstring lastBrowser;
    int ticks = 0;
    DWORD lastIconColor = 99;
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_TIMER) {
            if (sh->hookerQuit) break;
            SetGlobalHook(sh->hookerRun != 0);  // follows the main app (and game mode)
            std::wstring want = RegGetStr(HKEY_CURRENT_USER, kRegKey, L"BrowserColor", L"");
            if (!want.empty() && want != lastBrowser) { HelperBrowserColors(want); lastBrowser = want; }
            // Start menu folder image follows the theme colour (quick check; a full check runs every minute below)
            if (RegGet(HKEY_CURRENT_USER, kRegKey, L"Installed", 0) && !RegGet(HKEY_CURRENT_USER, kRegKey, L"Restoring", 0))
                EnsureStartFolder(RegGet(HKEY_CURRENT_USER, kRegKey, L"Color", 0) % kColorCount, false);
            // all-users shortcuts (Public Desktop, common Start Menu) need admin rights: tinted here
            if ((++ticks % 30) == 1 && RegGet(HKEY_CURRENT_USER, kRegKey, L"Installed", 0)) {
                HANDLE m32 = OpenMutexW(SYNCHRONIZE, FALSE, L"BDNeon32_NeonBlackHookerMutex");  // keep the admin 32-bit partner alive
                if (m32) CloseHandle(m32);
                else StartHook32(L"NeonBlackHookerMutex");
                TagDesktopFolders();  // as admin: Public Desktop and all users' Start Menu folders too
                DWORD color = RegGet(HKEY_CURRENT_USER, kRegKey, L"Color", 0) % kColorCount;
                if (!RegGet(HKEY_CURRENT_USER, kRegKey, L"Restoring", 0)) EnsureStartFolder(color, true);  // also after Windows Update
                if (RegGet(HKEY_CURRENT_USER, kRegKey, L"AppIcons", 1)) {
                    TintLinks(true, color, color != lastIconColor);
                    lastIconColor = color;
                } else if (lastIconColor != 99) {
                    UntintLinks(true);
                    lastIconColor = 99;
                }
            }
        }
        DispatchMessageW(&msg);
    }
    SetGlobalHook(false);
    HelperBrowserColors(L"none");  // Restore: browsers back to their own colours
    UntintLinks(true);              // and all-users shortcuts back to their own icons
    // Restore asked us to leave: once the main app has finished (Installed = 0), undo all-users folders too
    if (RegGet(HKEY_CURRENT_USER, kRegKey, L"Restoring", 0)) {  // only a real Restore, not an update/stop
        RestoreStartFolder();  // Windows' own Start menu folder image back
        for (int i = 0; i < 30 && RegGet(HKEY_CURRENT_USER, kRegKey, L"Installed", 1); i++) Sleep(1000);
        UntagDesktopFolders();
    }
    if (one) CloseHandle(one);
    return 0;
}

static bool HelperTaskExists() {
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi;
    std::wstring cmd = L"schtasks.exe /query /tn \"" + std::wstring(kHelperTask) + L"\"";
    DWORD code = 1;
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 10000);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    return code == 0;
}

static void RunElevated(const std::wstring& args) {
    SHELLEXECUTEINFOW se;
    ZeroMemory(&se, sizeof(se));
    se.cbSize = sizeof(se);
    se.fMask = SEE_MASK_NOCLOSEPROCESS;
    se.lpVerb = L"runas";
    se.lpFile = L"cmd.exe";
    se.lpParameters = args.c_str();
    se.nShow = SW_HIDE;
    if (ShellExecuteExW(&se) && se.hProcess) { WaitForSingleObject(se.hProcess, 60000); CloseHandle(se.hProcess); }
}

// ------------------------------------------------------------------ dark system colours for classic apps
static const int kSysIdx[] = {COLOR_SCROLLBAR, COLOR_MENU, COLOR_WINDOW, COLOR_MENUTEXT, COLOR_WINDOWTEXT,
                              COLOR_APPWORKSPACE, COLOR_HIGHLIGHT, COLOR_HIGHLIGHTTEXT, COLOR_BTNFACE,
                              COLOR_BTNSHADOW, COLOR_GRAYTEXT, COLOR_BTNTEXT, COLOR_BTNHIGHLIGHT, COLOR_3DDKSHADOW,
                              COLOR_3DLIGHT, COLOR_INFOTEXT, COLOR_INFOBK, COLOR_HOTLIGHT, COLOR_MENUHILIGHT, COLOR_MENUBAR};
static const wchar_t* kSysName[] = {L"Scrollbar", L"Menu", L"Window", L"MenuText", L"WindowText", L"AppWorkspace",
                                    L"Hilight", L"HilightText", L"ButtonFace", L"ButtonShadow", L"GrayText",
                                    L"ButtonText", L"ButtonHilight", L"ButtonDkShadow", L"ButtonLight", L"InfoText",
                                    L"InfoWindow", L"HotTrackingColor", L"MenuHilight", L"MenuBar"};
static const int kSysCount = 20;

static void PutSysColors(const COLORREF* c) {
    SetSysColors(kSysCount, kSysIdx, c);
    for (int i = 0; i < kSysCount; i++) {
        wchar_t v[32];
        swprintf(v, 32, L"%d %d %d", GetRValue(c[i]), GetGValue(c[i]), GetBValue(c[i]));
        RegPutStr(HKEY_CURRENT_USER, kColorsKey, kSysName[i], v);
    }
}
static void SaveOldSysColors() {
    if (!RegGetStr(HKEY_CURRENT_USER, kOldKey, L"SysColors", L"").empty()) return;
    std::wstring s;
    for (int i = 0; i < kSysCount; i++) s += std::to_wstring(GetSysColor(kSysIdx[i])) + L" ";
    RegPutStr(HKEY_CURRENT_USER, kOldKey, L"SysColors", s);
}
static void DarkSysColors(DWORD color) {
    SaveOldSysColors();
    const ColorDef& k = kColors[color];
    COLORREF A = RGB(k.r, k.g, k.b);
    COLORREF c[kSysCount] = {RGB(16, 16, 19), RGB(12, 12, 14), RGB(12, 12, 14), RGB(235, 235, 240), RGB(235, 235, 240),
                             RGB(10, 10, 12), A, RGB(255, 255, 255), RGB(20, 20, 24), RGB(44, 44, 50),
                             RGB(120, 120, 130), RGB(235, 235, 240), RGB(60, 60, 68), RGB(0, 0, 0), RGB(36, 36, 42),
                             RGB(235, 235, 240), RGB(18, 18, 22), A, A, RGB(12, 12, 14)};
    PutSysColors(c);
}
static void OldSysColors() {
    std::wstring s = RegGetStr(HKEY_CURRENT_USER, kOldKey, L"SysColors", L"");
    if (s.empty()) return;
    COLORREF c[kSysCount];
    const wchar_t* p = s.c_str();
    for (int i = 0; i < kSysCount; i++) c[i] = (COLORREF)wcstoul(p, (wchar_t**)&p, 10);
    PutSysColors(c);
}

// ------------------------------------------------------------------ browsers (Chrome / Brave / Edge colour policy)
static const wchar_t* kBrowserPolicies[] = {L"Software\\Policies\\Google\\Chrome", L"Software\\Policies\\BraveSoftware\\Brave",
                                            L"Software\\Policies\\Microsoft\\Edge"};
// HKCU\Software\Policies is admin-only, so the main app only states the wish ("#RRGGBB" or "none")
// and the elevated helper writes the policies.
static void BrowserColors(DWORD color, bool undo) {
    wchar_t hex[16];
    swprintf(hex, 16, L"#%02X%02X%02X", kColors[color].r, kColors[color].g, kColors[color].b);
    RegPutStr(HKEY_CURRENT_USER, kRegKey, L"BrowserColor", undo ? L"none" : hex);
}

static void HelperBrowserColors(const std::wstring& want) {
    bool undo = want == L"none";
    for (int i = 0; i < 3; i++) {
        std::wstring bk = L"Browser" + std::to_wstring(i);
        if (undo) {
            std::wstring old = RegGetStr(HKEY_CURRENT_USER, kOldKey, bk.c_str(), L"");
            if (old.empty()) continue;
            if (old == kNone) RegDeleteKeyValueW(HKEY_CURRENT_USER, kBrowserPolicies[i], L"BrowserThemeColor");
            else RegPutStr(HKEY_CURRENT_USER, kBrowserPolicies[i], L"BrowserThemeColor", old);
            RegDeleteKeyValueW(HKEY_CURRENT_USER, kOldKey, bk.c_str());
            continue;
        }
        if (RegGetStr(HKEY_CURRENT_USER, kOldKey, bk.c_str(), L"").empty())
            RegPutStr(HKEY_CURRENT_USER, kOldKey, bk.c_str(),
                      RegGetStr(HKEY_CURRENT_USER, kBrowserPolicies[i], L"BrowserThemeColor", kNone));
        RegPutStr(HKEY_CURRENT_USER, kBrowserPolicies[i], L"BrowserThemeColor", want);
    }
}

// Load the dll into explorer's taskbar thread. It pins itself, so the window hook can go right away.
static void InjectHook(HWND tray) {
    if (!gSh || !tray) return;
    if (!gHookDll) gHookDll = LoadLibraryW((gDir + L"\\" + kHookDllName).c_str());
    FARPROC proc = gHookDll ? GetProcAddress(gHookDll, "NbGetMsgProc") : nullptr;
    DWORD tid = GetWindowThreadProcessId(tray, nullptr);
    if (!proc || !tid) return;
    gSh->loadedVersion = 0;
    HHOOK hk = SetWindowsHookExW(WH_GETMESSAGE, (HOOKPROC)(void*)proc, gHookDll, tid);
    if (!hk) return;
    for (int i = 0; i < 40 && !gSh->loadedVersion; i++) { PostMessageW(tray, WM_NULL, 0, 0); Sleep(75); }
    UnhookWindowsHookEx(hk);
    if (gSh->loadedVersion) {
        gInjectedTray = tray;
        // let explorer re-open its themes so they pass through the hook
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet", SMTO_ABORTIFHUNG, 2000, nullptr);
    }
}

static void ResetTaskbar() {
    if (gSh) { gSh->center = 0; gSh->offset = 0; }
    TaskbarParts t = FindTaskbar();
    if (t.list && t.sw) {
        RECT sr, lr;
        GetWindowRect(t.sw, &sr);
        GetWindowRect(t.list, &lr);
        SetWindowPos(t.list, nullptr, 0, lr.top - sr.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    SetTaskbarAccent(t.tray, 0);
    if (t.tray) SendMessageTimeoutW(t.tray, WM_THEMECHANGED, 0, 0, SMTO_ABORTIFHUNG, 1000, nullptr);
}

static void Worker() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IUIAutomation* uia = nullptr;
    IUIAutomationCondition* cond = nullptr;
    if (SUCCEEDED(CoCreateInstance(kCLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, kIID_IUIAutomation, (void**)&uia)) && uia)
        uia->CreateTrueCondition(&cond);
    bool wasClear = false, lastGame = false;
    int tick = 0;

    while (gRun) {
        // game watch every ~2 s
        if (gGameWatch && (tick++ % 4) == 0) {
            bool g = AnyGameRunning();
            if (g != lastGame) { lastGame = g; PostMessageW(gWnd, WM_APP_GAME, g, 0); }
        } else if (!gGameWatch && lastGame) {
            lastGame = false;
            PostMessageW(gWnd, WM_APP_GAME, 0, 0);
        }

        TaskbarParts t = FindTaskbar();
        bool active = !gInGame;
        // soft Start menu colour: put it back if Windows rebuilt the accent palette (about every 5 s)
        if (gInstalled && active && (tick % 10) == 3 && gCfg.color < (DWORD)kColorCount &&
            !RegGet(HKEY_CURRENT_USER, kRegKey, L"OldLookActive", 0) && !RegGet(HKEY_CURRENT_USER, kRegKey, L"Restoring", 0) &&
            !StartColorsOk(gCfg.color)) {
            SoftStartColors(gCfg.color);
            Broadcast();
            RestartStartMenu();
            RegPut(HKEY_CURRENT_USER, kRegKey, L"SoftStartColor", gCfg.color);
        }
        if (t.tray && gInstalled && t.tray != gInjectedTray) InjectHook(t.tray);  // first run / explorer restarted
        // new folders on the Desktop get the Neon icon too (about once a minute)
        if (gInstalled && active && (tick % 120) == 1 && RegGet(HKEY_CURRENT_USER, kRegKey, L"IconsApplied", 0)) {
            TagDesktopFolders();
            if (gCfg.appIcons) TintLinks(false, gCfg.color, false);  // newly installed apps get tinted icons too
            // keep the 32-bit partner alive (it can miss its start, e.g. right after a Restore)
            if (gCfg.allApps) {
                HANDLE m = OpenMutexW(SYNCHRONIZE, FALSE, L"BDNeon32_NeonBlackAppMutex");
                if (m) CloseHandle(m);
                else StartHook32(L"NeonBlackAppMutex");
            }
        }
        SyncShared();
        if (t.tray && !FullscreenInFront()) {
            if (gClear && active) { SetTaskbarAccent(t.tray, 2); wasClear = true; }
            else if (gCfg.solid && active) {
                // "Solid black": transparency stays on for the blurred Start menu, so make only the taskbar opaque
                const ColorDef& k = kColors[gCfg.color < (DWORD)kColorCount ? gCfg.color : 0];
                DWORD col = gCfg.accentBars ? (0xFF000000 | ((DWORD)(k.b * 0.24) << 16) | ((DWORD)(k.g * 0.24) << 8) | (DWORD)(k.r * 0.24))
                                            : 0xFF0A0A0C;
                SetTaskbarAccent(t.tray, 1, col);
                wasClear = true;
            }
            else if (wasClear) {
                SetTaskbarAccent(t.tray, 0);
                SendMessageTimeoutW(t.tray, WM_THEMECHANGED, 0, 0, SMTO_ABORTIFHUNG, 1000, nullptr);
                wasClear = false;
            }
            if (t.list && uia && cond) {
                RECT tr, sr, lr;
                GetWindowRect(t.tray, &tr);
                GetWindowRect(t.sw, &sr);
                GetWindowRect(t.list, &lr);
                int cur = lr.left - sr.left, want = 0;
                bool horizontal = (tr.right - tr.left) > (tr.bottom - tr.top);
                if (gCenter && active && horizontal) {
                    int w = IconsWidth(uia, cond, t.list);
                    if (w > 0) {
                        want = tr.left + ((tr.right - tr.left) - w) / 2 - sr.left;
                        int maxo = (sr.right - sr.left) - w;
                        if (want > maxo) want = maxo;
                        if (want < 0) want = 0;
                    }
                }
                if (std::abs(want - cur) > 1) Slide(t.list, cur, want, lr.top - sr.top);
            }
        }
        for (int i = 0; i < 10 && gRun; i++) Sleep(50);
    }
    if (cond) cond->Release();
    if (uia) uia->Release();
    ResetTaskbar();
    CoUninitialize();
}

// ------------------------------------------------------------------ weather (Open-Meteo, no API key)
static std::string HttpGet(const wchar_t* host, const std::wstring& path) {
    std::string out;
    HINTERNET s = WinHttpOpen(L"NeonBlack/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!s) return out;
    WinHttpSetTimeouts(s, 5000, 5000, 8000, 8000);
    HINTERNET c = WinHttpConnect(s, host, INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, nullptr, nullptr, WINHTTP_FLAG_SECURE) : nullptr;
    if (r && WinHttpSendRequest(r, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr)) {
        char buf[4096];
        DWORD n = 0;
        while (WinHttpReadData(r, buf, sizeof(buf), &n) && n) out.append(buf, n);
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
    return out;
}

static std::wstring UrlEncode(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string u(n > 0 ? n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &u[0], n, nullptr, nullptr);
    std::wstring out;
    for (unsigned char ch : u) {
        if (isalnum(ch) || ch == '-' || ch == '_' || ch == '.') out += (wchar_t)ch;
        else { wchar_t b[4]; swprintf(b, 4, L"%%%02X", ch); out += b; }
    }
    return out;
}

static bool JsonNum(const std::string& s, size_t from, const char* key, double& v) {
    if (from == std::string::npos) return false;
    std::string k = std::string("\"") + key + "\":";
    size_t p = s.find(k, from);
    if (p == std::string::npos) return false;
    v = strtod(s.c_str() + p + k.size(), nullptr);
    return true;
}

static void FetchWeather() {
    std::wstring city;
    {
        std::lock_guard<std::mutex> lk(gWeatherMx);
        city = gCity;
    }
    if (city.empty()) return;
    std::string geo = HttpGet(L"geocoding-api.open-meteo.com", L"/v1/search?count=1&name=" + UrlEncode(city));
    size_t res = geo.find("\"results\"");
    double lat, lon;
    if (!JsonNum(geo, res, "latitude", lat) || !JsonNum(geo, res, "longitude", lon)) return;
    std::wstring name = city;
    size_t np = geo.find("\"name\":\"", res);
    if (np != std::string::npos) {
        np += 8;
        size_t e = geo.find('"', np);
        std::string nm = geo.substr(np, e - np);
        int n = MultiByteToWideChar(CP_UTF8, 0, nm.c_str(), -1, nullptr, 0);
        if (n > 1) { name.assign(n - 1, L'\0'); MultiByteToWideChar(CP_UTF8, 0, nm.c_str(), -1, &name[0], n); }
    }
    wchar_t path[256];
    swprintf(path, 256, L"/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,weather_code&timezone=auto", lat, lon);
    std::string fc = HttpGet(L"api.open-meteo.com", path);
    size_t cur = fc.find("\"current\":{");
    double t, code;
    if (!JsonNum(fc, cur, "temperature_2m", t) || !JsonNum(fc, cur, "weather_code", code)) return;
    {
        std::lock_guard<std::mutex> lk(gWeatherMx);
        gWeather.ok = true;
        gWeather.temp = t;
        gWeather.code = (int)code;
        gWeather.city = name;
    }
    PostMessageW(gWnd, WM_APP_WEATHER, 0, 0);
}

static void WeatherLoop() {
    while (gRun) {
        if (gCfg.widget && gInstalled) FetchWeather();
        WaitForSingleObject(gWeatherEvt, 30 * 60 * 1000);
    }
}

static const wchar_t* WeatherText(int c) {
    if (c == 0) return L"Clear";
    if (c <= 2) return L"Partly cloudy";
    if (c == 3) return L"Cloudy";
    if (c == 45 || c == 48) return L"Fog";
    if (c >= 51 && c <= 57) return L"Drizzle";
    if (c >= 61 && c <= 67) return L"Rain";
    if ((c >= 71 && c <= 77) || c == 85 || c == 86) return L"Snow";
    if (c >= 80 && c <= 82) return L"Showers";
    if (c >= 95) return L"Thunderstorm";
    return L"";
}

// ------------------------------------------------------------------ drawing helpers
static Color AccentOf(DWORD idx, BYTE a = 255) {
    const ColorDef& k = kColors[idx];
    return Color(a, k.r, k.g, k.b);
}

static void RoundPath(GraphicsPath& p, RectF r, float rad) {
    float d = rad * 2;
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    p.CloseFigure();
}

static void ShadowText(Graphics& g, const wchar_t* t, Font& f, PointF p, Brush& b, float s) {
    SolidBrush sh(Color(150, 0, 0, 0));
    g.DrawString(t, -1, &f, PointF(p.X + 2 * s, p.Y + 2 * s), &sh);
    g.DrawString(t, -1, &f, p, &b);
}

// ------------------------------------------------------------------ desktop widget
static const float kWW = 560, kWH = 230;

static void WeatherIcon(Graphics& g, int code, float x, float y, float sz, Color acc) {
    SolidBrush white(Color(235, 240, 240, 245)), accB(acc);
    Pen accP(acc, sz * 0.07f), whiteP(Color(235, 240, 240, 245), sz * 0.07f);
    auto cloud = [&](float cx, float cy, float w) {
        g.FillEllipse(&white, cx - w * 0.5f, cy - w * 0.15f, w * 0.5f, w * 0.38f);
        g.FillEllipse(&white, cx - w * 0.25f, cy - w * 0.32f, w * 0.5f, w * 0.5f);
        g.FillEllipse(&white, cx, cy - w * 0.12f, w * 0.48f, w * 0.36f);
        g.FillRectangle(&white, cx - w * 0.3f, cy + w * 0.05f, w * 0.58f, w * 0.18f);
    };
    float c = sz / 2;
    if (code == 0 || code <= 2) {  // sun
        float r = code == 0 ? sz * 0.22f : sz * 0.17f;
        float sx = code == 0 ? x + c : x + c - sz * 0.15f, sy = code == 0 ? y + c : y + c - sz * 0.15f;
        g.FillEllipse(&accB, sx - r, sy - r, r * 2, r * 2);
        for (int i = 0; i < 8; i++) {
            float a = i * 3.14159f / 4;
            g.DrawLine(&accP, sx + cosf(a) * r * 1.4f, sy + sinf(a) * r * 1.4f, sx + cosf(a) * r * 1.9f, sy + sinf(a) * r * 1.9f);
        }
        if (code != 0) cloud(x + c + sz * 0.05f, y + c + sz * 0.1f, sz * 0.75f);
        return;
    }
    if (code == 45 || code == 48) {
        for (int i = 0; i < 4; i++) g.DrawLine(&whiteP, x + sz * 0.1f, y + sz * (0.3f + i * 0.14f), x + sz * 0.9f, y + sz * (0.3f + i * 0.14f));
        return;
    }
    cloud(x + c, y + c - sz * 0.08f, sz * 0.85f);
    if (code >= 95) {
        PointF bolt[] = {PointF(x + c, y + c + sz * 0.1f), PointF(x + c - sz * 0.12f, y + c + sz * 0.3f),
                         PointF(x + c, y + c + sz * 0.3f), PointF(x + c - sz * 0.08f, y + sz * 0.98f),
                         PointF(x + c + sz * 0.14f, y + c + sz * 0.22f), PointF(x + c + sz * 0.02f, y + c + sz * 0.22f)};
        g.FillPolygon(&accB, bolt, 6);
    } else if (code >= 51) {
        for (int i = 0; i < 3; i++) {
            float dx = x + c - sz * 0.22f + i * sz * 0.2f;
            g.DrawLine(&accP, dx, y + c + sz * 0.22f, dx - sz * 0.06f, y + c + sz * 0.4f);
        }
    }
}

static void RenderWidget(Graphics& g, float s, DWORD colorIdx) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAlias);
    SYSTEMTIME st;
    GetLocalTime(&st);
    int h12 = st.wHour % 12;
    if (h12 == 0) h12 = 12;
    wchar_t tm[16], sec[8];
    swprintf(tm, 16, L"%02d:%02d", h12, st.wMinute);
    swprintf(sec, 8, L"%02d", st.wSecond);
    static const wchar_t* days[] = {L"SUNDAY", L"MONDAY", L"TUESDAY", L"WEDNESDAY", L"THURSDAY", L"FRIDAY", L"SATURDAY"};
    static const wchar_t* months[] = {L"JANUARY", L"FEBRUARY", L"MARCH", L"APRIL", L"MAY", L"JUNE", L"JULY",
                                      L"AUGUST", L"SEPTEMBER", L"OCTOBER", L"NOVEMBER", L"DECEMBER"};
    wchar_t date[64];
    swprintf(date, 64, L"%ls  \x2022  %d %ls %d", days[st.wDayOfWeek], st.wDay, months[st.wMonth - 1], st.wYear);

    FontFamily light(L"Segoe UI Light"), semi(L"Segoe UI Semibold"), reg(L"Segoe UI");
    Font big(&light, 118 * s, FontStyleRegular, UnitPixel);
    Font ampm(&semi, 26 * s, FontStyleRegular, UnitPixel);
    Font secF(&light, 26 * s, FontStyleRegular, UnitPixel);
    Font dateF(&semi, 16 * s, FontStyleRegular, UnitPixel);
    Font tempF(&semi, 24 * s, FontStyleRegular, UnitPixel);
    Font wxF(&reg, 16 * s, FontStyleRegular, UnitPixel);
    SolidBrush white(Color(255, 245, 245, 248)), gray(Color(230, 170, 170, 180)), acc(AccentOf(colorIdx));

    StringFormat* tf = StringFormat::GenericTypographic()->Clone();
    RectF bb;
    g.MeasureString(tm, -1, &big, PointF(0, 0), tf, &bb);
    float tx = (kWW * s - bb.Width - 50 * s) / 2;
    {
        SolidBrush sh(Color(150, 0, 0, 0));
        g.DrawString(tm, -1, &big, PointF(tx + 3 * s, 3 * s), tf, &sh);
        g.DrawString(tm, -1, &big, PointF(tx, 0), tf, &white);
    }
    ShadowText(g, st.wHour < 12 ? L"AM" : L"PM", ampm, PointF(tx + bb.Width + 10 * s, 26 * s), acc, s);
    ShadowText(g, sec, secF, PointF(tx + bb.Width + 10 * s, 64 * s), gray, s);
    delete tf;

    // accent bar
    float ly = 148 * s;
    LinearGradientBrush bar(PointF(20 * s, ly), PointF((kWW - 20) * s, ly), AccentOf(colorIdx, 0), AccentOf(colorIdx, 0));
    Color cols[] = {AccentOf(colorIdx, 0), AccentOf(colorIdx, 255), AccentOf(colorIdx, 0)};
    REAL pos[] = {0.0f, 0.5f, 1.0f};
    bar.SetInterpolationColors(cols, pos, 3);
    g.FillRectangle(&bar, RectF(20 * s, ly, (kWW - 40) * s, 2.5f * s));

    StringFormat cf;
    cf.SetAlignment(StringAlignmentCenter);
    SolidBrush sh(Color(150, 0, 0, 0));
    g.DrawString(date, -1, &dateF, RectF(2 * s, 160 * s, kWW * s, 24 * s), &cf, &sh);
    g.DrawString(date, -1, &dateF, RectF(0, 158 * s, kWW * s, 24 * s), &cf, &gray);

    // weather row
    Weather w;
    {
        std::lock_guard<std::mutex> lk(gWeatherMx);
        w = gWeather;
    }
    if (w.ok) {
        wchar_t temp[32];
        swprintf(temp, 32, L"%d\x00B0" L"C", (int)std::lround(w.temp));
        std::wstring info = std::wstring(WeatherText(w.code)) + L"  \x2022  " + w.city;
        RectF tb, ib;
        g.MeasureString(temp, -1, &tempF, PointF(0, 0), &tb);
        g.MeasureString(info.c_str(), -1, &wxF, PointF(0, 0), &ib);
        float iconSz = 30 * s, total = iconSz + 8 * s + tb.Width + 6 * s + ib.Width;
        float x = (kWW * s - total) / 2, y = 190 * s;
        WeatherIcon(g, w.code, x, y, iconSz, AccentOf(colorIdx));
        ShadowText(g, temp, tempF, PointF(x + iconSz + 8 * s, y - 2 * s), white, s);
        ShadowText(g, info.c_str(), wxF, PointF(x + iconSz + 8 * s + tb.Width + 6 * s, y + 5 * s), gray, s);
    }
}

static POINT WidgetPos() {
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    POINT p = {(LONG)((wa.left + wa.right - kWW * gS) / 2), (LONG)(wa.top + 36 * gS)};
    return p;
}

static void UpdateWidget() {
    if (!gWidget) return;
    bool want = gCfg.widget && gInstalled && !gInGame && !FullscreenInFront();
    if (!want) {
        if (IsWindowVisible(gWidget)) ShowWindow(gWidget, SW_HIDE);
        return;
    }
    int w = (int)(kWW * gS), h = (int)(kWH * gS);
    Bitmap bmp(w, h, PixelFormat32bppPARGB);
    {
        Graphics g(&bmp);
        g.Clear(Color(0, 0, 0, 0));
        RenderWidget(g, gS, gCfg.color);
    }
    HBITMAP hb = nullptr;
    bmp.GetHBITMAP(Color(0, 0, 0, 0), &hb);
    if (!hb) return;
    HDC sdc = GetDC(nullptr), mdc = CreateCompatibleDC(sdc);
    HGDIOBJ old = SelectObject(mdc, hb);
    POINT src = {0, 0}, pos = WidgetPos();
    SIZE sz = {w, h};
    BLENDFUNCTION bf = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(gWidget, sdc, &pos, &sz, mdc, &src, 0, &bf, ULW_ALPHA);
    SelectObject(mdc, old);
    DeleteObject(hb);
    DeleteDC(mdc);
    ReleaseDC(nullptr, sdc);
    if (!IsWindowVisible(gWidget)) ShowWindow(gWidget, SW_SHOWNOACTIVATE);
    SetWindowPos(gWidget, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

static LRESULT CALLBACK WidgetProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_WINDOWPOSCHANGING) {  // stay under every other window
        ((WINDOWPOS*)l)->hwndInsertAfter = HWND_BOTTOM;
        ((WINDOWPOS*)l)->flags &= ~SWP_NOZORDER;
        return 0;
    }
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(h, m, w, l);
}

// ------------------------------------------------------------------ settings window
static const float kW = 440, kH = 678;
static const float kRow = 31, kToggleTop = 184, kCityY = 528, kBtnY = 574;
static const float kLinkY = 630, kStatusY = 652;

static void Render(Graphics& g, float s) {
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
    g.Clear(Color(255, 10, 10, 12));
    gHits.clear();
    auto R = [s](float x, float y, float w, float h) { return RectF(x * s, y * s, w * s, h * s); };
    Color A = AccentOf(gEdit.color);

    FontFamily latin(L"Segoe UI"), semi(L"Segoe UI Semibold");
    Font title(&latin, 26 * s, FontStyleBold, UnitPixel);
    Font sub(&latin, 13 * s, FontStyleRegular, UnitPixel);
    Font label(&latin, 14.5f * s, FontStyleRegular, UnitPixel);
    Font small(&latin, 12.5f * s, FontStyleRegular, UnitPixel);
    Font caps(&semi, 11.5f * s, FontStyleRegular, UnitPixel);
    Font btn(&latin, 15 * s, FontStyleBold, UnitPixel);
    SolidBrush white(Color(255, 240, 240, 244)), gray(Color(255, 140, 140, 150)), acc(A);
    StringFormat center;
    center.SetAlignment(StringAlignmentCenter);
    center.SetLineAlignment(StringAlignmentCenter);
    StringFormat left;
    left.SetLineAlignment(StringAlignmentCenter);

    g.DrawString(L"BD NEON", -1, &title, PointF(26 * s, 16 * s), &acc);
    g.DrawString(L"Gaming Theme Settings", -1, &sub, PointF(29 * s, 50 * s), &gray);
    LinearGradientBrush line(PointF(28 * s, 0), PointF((kW - 28) * s, 0), A, AccentOf(gEdit.color, 0));
    g.FillRectangle(&line, R(28, 78, kW - 56, 2));

    g.DrawString(L"COLOR  /  STYLE", -1, &caps, PointF(28 * s, 90 * s), &gray);
    // chamfered square (Green Tech style) in DIPs
    auto chamfer = [&](GraphicsPath& p, float x, float y, float w, float c) {
        PointF pts[] = {PointF((x + c) * s, y * s), PointF((x + w) * s, y * s), PointF((x + w) * s, (y + w - c) * s),
                        PointF((x + w - c) * s, (y + w) * s), PointF(x * s, (y + w) * s), PointF(x * s, (y + c) * s)};
        p.AddPolygon(pts, 6);
    };
    for (int i = 0; i < kColorCount; i++) {
        bool tech = kColors[i].tech;
        float x = 28 + i * 54 + (tech ? 22 : 0);  // styles sit apart from the plain colours
        SolidBrush b(AccentOf(i));
        if (tech) {
            Pen sep(Color(255, 50, 50, 56), 1.0f * s);
            g.DrawLine(&sep, PointF((x - 17) * s, 112 * s), PointF((x - 17) * s, 152 * s));
            GraphicsPath p;
            chamfer(p, x, 114, 34, 9);
            g.FillPath(&b, &p);
            Pen chev(Color(255, 10, 14, 8), 2.6f * s);
            for (float cx : {x + 11, x + 19}) {
                PointF v[] = {PointF(cx * s, 123 * s), PointF((cx + 6) * s, 131 * s), PointF(cx * s, 139 * s)};
                g.DrawLines(&chev, v, 3);
            }
            if ((DWORD)i == gEdit.color || gHover == 100 + i) {
                GraphicsPath o;
                chamfer(o, x - 5, 109, 44, 12);
                Pen ring((DWORD)i == gEdit.color ? Color(255, 255, 255, 255) : Color(120, 255, 255, 255),
                         ((DWORD)i == gEdit.color ? 2.5f : 1.5f) * s);
                g.DrawPath(&ring, &o);
            }
        } else {
            g.FillEllipse(&b, R(x, 114, 34, 34));
            if ((DWORD)i == gEdit.color) {
                Pen ring(Color(255, 255, 255, 255), 2.5f * s);
                g.DrawEllipse(&ring, R(x - 5, 109, 44, 44));
            } else if (gHover == 100 + i) {
                Pen ring(Color(120, 255, 255, 255), 1.5f * s);
                g.DrawEllipse(&ring, R(x - 4, 110, 42, 42));
            }
        }
        gHits.push_back({R(x - 6, 108, 46, 46), 100 + i});
    }
    std::wstring cn = std::wstring(L"Current: ") + kColors[gEdit.color].label;
    g.DrawString(cn.c_str(), -1, &small, PointF(27 * s, 156 * s), &white);

    for (int i = 0; i < kToggleCount; i++) {
        float y = kToggleTop + i * kRow;
        if (gHover == 200 + i) {
            SolidBrush hv(Color(255, 20, 20, 24));
            GraphicsPath hp;
            RoundPath(hp, R(16, y, kW - 32, kRow - 4), 8 * s);
            g.FillPath(&hv, &hp);
        }
        g.DrawString(kToggleLabels[i], -1, &label, R(28, y, kW - 120, kRow - 4), &left, &white);
        bool on = *gEdit.toggle(i) != 0;
        float sx = kW - 28 - 44, sy = y + (kRow - 4 - 22) / 2;
        GraphicsPath p;
        RoundPath(p, R(sx, sy, 44, 22), 11 * s);
        SolidBrush track(on ? A : Color(255, 48, 48, 54));
        g.FillPath(&track, &p);
        SolidBrush knob(on ? Color(255, 10, 10, 12) : Color(255, 150, 150, 158));
        g.FillEllipse(&knob, R(on ? sx + 25 : sx + 3, sy + 3, 16, 16));
        Pen sep(Color(255, 28, 28, 32), 1);
        g.DrawLine(&sep, PointF(28 * s, (y + kRow - 2) * s), PointF((kW - 28) * s, (y + kRow - 2) * s));
        gHits.push_back({R(16, y, kW - 32, kRow - 4), 200 + i});
    }

    // weather city
    g.DrawString(L"Weather city", -1, &label, R(28, kCityY, 200, 34), &left, &white);
    {
        GraphicsPath p;
        RoundPath(p, R(kW - 28 - 180, kCityY + 1, 180, 32), 6 * s);
        SolidBrush bg(Color(255, 24, 24, 28));
        g.FillPath(&bg, &p);
        Pen pen(Color(255, 60, 60, 68), 1);
        g.DrawPath(&pen, &p);
        if (gSnapshot) g.DrawString(gCityEditText.c_str(), -1, &label, R(kW - 28 - 170, kCityY + 1, 160, 32), &left, &white);
    }

    {
        RectF r = R(28, kBtnY, 170, 44);
        GraphicsPath p;
        RoundPath(p, r, 8 * s);
        SolidBrush b(gHover == 300 ? AccentOf(gEdit.color, 215) : A);
        g.FillPath(&b, &p);
        SolidBrush dark(Color(255, 10, 10, 12));
        g.DrawString(gBusy ? L"Please wait..." : L"Apply", -1, &btn, r, &center, &dark);
        gHits.push_back({r, 300});
    }
    {
        RectF r = R(kW - 28 - 200, kBtnY, 200, 44);
        GraphicsPath p;
        RoundPath(p, r, 8 * s);
        if (gHover == 301) { SolidBrush hv(Color(255, 26, 26, 30)); g.FillPath(&hv, &p); }
        Pen pen(Color(255, 80, 80, 88), 1.2f * s);
        g.DrawPath(&pen, &p);
        g.DrawString(L"Restore old theme", -1, &btn, r, &center, &white);
        gHits.push_back({r, 301});
    }

    SolidBrush link(gHover == 302 ? AccentOf(gEdit.color, 190) : A);
    g.DrawString(L"\x25B6  Show animated wallpaper file (Lively)", -1, &small, PointF(27 * s, kLinkY * s), &link);
    gHits.push_back({R(24, kLinkY - 4, 300, 22), 302});
    g.DrawString(gStatus.c_str(), -1, &small, PointF(27 * s, kStatusY * s), &gray);
}

static void Paint(HWND h) {
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    Bitmap bmp(rc.right, rc.bottom, PixelFormat32bppPARGB);
    {
        Graphics g(&bmp);
        Render(g, gS);
    }
    Graphics(dc).DrawImage(&bmp, 0, 0);
    EndPaint(h, &ps);
}

static int HitTest(LPARAM lp) {
    float x = (float)(short)LOWORD(lp), y = (float)(short)HIWORD(lp);
    for (auto& h : gHits)
        if (h.r.Contains(x, y)) return h.id;
    return -1;
}

static bool Dirty() { return memcmp(&gCfg, &gEdit, sizeof(Cfg)) != 0 || gCityEditText != gCity; }

static void SetStatus(const std::wstring& s) {
    gStatus = s;
    if (gWnd) InvalidateRect(gWnd, nullptr, FALSE);
}

// ------------------------------------------------------------------ apply / restore
static void EnsureFolderIconHKLM() {  // one admin prompt the first time
    const wchar_t* k = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Icons";
    if (!RegGetStr(HKEY_LOCAL_MACHINE, k, L"3", L"").empty()) return;
    std::wstring args = L"/c reg add \"HKLM\\" + std::wstring(k) + L"\" /v 3 /t REG_EXPAND_SZ /d \"" + gDir +
                        L"\\folder.ico,0\" /f && reg add \"HKLM\\" + k + L"\" /v 4 /t REG_EXPAND_SZ /d \"" + gDir +
                        L"\\folder_open.ico,0\" /f";
    SHELLEXECUTEINFOW se;
    ZeroMemory(&se, sizeof(se));
    se.cbSize = sizeof(se);
    se.fMask = SEE_MASK_NOCLOSEPROCESS;
    se.lpVerb = L"runas";
    se.lpFile = L"cmd.exe";
    se.lpParameters = args.c_str();
    se.nShow = SW_HIDE;
    if (ShellExecuteExW(&se) && se.hProcess) { WaitForSingleObject(se.hProcess, 60000); CloseHandle(se.hProcess); }
}

static const wchar_t* kAdvanced = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced";

// Explorer keeps finished folder previews in thumbcache_*.db; they only pick up new plates after
// the cache is emptied, which needs Explorer closed for a moment. The worker re-injects the hook.
static void RestartExplorerClearingCache() {
    KillByName(L"explorer.exe");
    KillByName(L"StartMenuExperienceHost.exe");  // Start menu keeps its own icon cache; it restarts by itself
    Sleep(1500);
    wchar_t la[MAX_PATH];
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH)) {
        // folder previews (thumbcache) and icons (iconcache): otherwise Explorer first shows the old
        // cached drive/folder icons and swaps to the Neon ones a second later
        std::wstring dir = std::wstring(la) + L"\\Microsoft\\Windows\\Explorer\\";
        for (const wchar_t* pat : {L"thumbcache_*.db", L"iconcache_*.db"}) {
            WIN32_FIND_DATAW fd;
            HANDLE f = FindFirstFileW((dir + pat).c_str(), &fd);
            if (f != INVALID_HANDLE_VALUE) {
                do DeleteFileW((dir + fd.cFileName).c_str());
                while (FindNextFileW(f, &fd));
                FindClose(f);
            }
        }
        DeleteFileW((std::wstring(la) + L"\\IconCache.db").c_str());
    }
    Sleep(500);
    if (!FindWindowW(L"Shell_TrayWnd", nullptr)) {
        wchar_t win[MAX_PATH];
        GetWindowsDirectoryW(win, MAX_PATH);
        ShellExecuteW(nullptr, L"open", (std::wstring(win) + L"\\explorer.exe").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

static void ApplyAll(Cfg c, bool applyTheme) {
    if (applyTheme) ApplyThemeFile(ThemeDir(c.color) + L"\\NeonBlack-" + kColors[c.color].name + L".theme");
    if (!gInGame) ApplyLookNeon(c);
    // icons: copy this colour's set and (first time) register them
    if (!RegGet(HKEY_CURRENT_USER, kRegKey, L"IconsApplied", 0) || RegGet(HKEY_CURRENT_USER, kRegKey, L"IconsColor", 99) != c.color) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        EnsureFolderIconHKLM();
        ApplyIcons(c.color);
        RegPut(HKEY_CURRENT_USER, kRegKey, L"IconsApplied", 1);
        CoUninitialize();
        if (gSh) gSh->colorIndex = (LONG)c.color;
        RestartExplorerClearingCache();  // folder previews in the new colour
    }
    // theme-coloured app icons switched on/off in Settings
    RegPut(HKEY_CURRENT_USER, kRegKey, L"AppIcons", c.appIcons);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (c.appIcons) TintLinks(false, c.color, false);
    else UntintLinks(false);
    CoUninitialize();
    DWORD wantIconsOnly = RegGet(HKEY_CURRENT_USER, kOldKey, L"IconsOnly", 0);  // the user's own setting
    if (RegGet(HKEY_CURRENT_USER, kAdvanced, L"IconsOnly", 0) != wantIconsOnly) {
        RegPut(HKEY_CURRENT_USER, kAdvanced, L"IconsOnly", wantIconsOnly);
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ShellState", SMTO_ABORTIFHUNG, 2000, nullptr);
    }
    if (c.startup) {
        wchar_t exe[MAX_PATH];
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        RegPutStr(HKEY_CURRENT_USER, kRunKey, L"NeonBlack", L"\"" + std::wstring(exe) + L"\" --background");
    } else {
        RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, L"NeonBlack");
    }
    BrowserColors(c.color, false);
    // admin helper for elevated apps (Task Manager): one admin prompt the first time, then a logon task
    if (c.allApps) {
        if (gSh) gSh->hookerQuit = 0;
        if (!HelperTaskExists()) {
            std::wstring exe = gDir + L"\\BDNeon.exe";
            RunElevated(L"/c schtasks /create /tn \"" + std::wstring(kHelperTask) + L"\" /tr \"\\\"" + exe +
                        L"\\\" --hooker\" /sc onlogon /rl highest /it /f && schtasks /run /tn \"" + kHelperTask + L"\"");
        } else if (!OpenMutexW(SYNCHRONIZE, FALSE, L"NeonBlackHookerMutex")) {
            RunHidden(L"schtasks.exe /run /tn \"" + std::wstring(kHelperTask) + L"\"");
        }
    }
    SaveCfg(c);
    RegPut(HKEY_CURRENT_USER, kRegKey, L"Installed", 1);
}

static void RestoreAll() {
    RegPut(HKEY_CURRENT_USER, kRegKey, L"Restoring", 1);  // tells the admin helper to undo all-users folders
    gCenter = 0;
    gClear = 0;
    gGameWatch = 0;
    if (gSh) {  // every app back to normal colours at once, admin helper leaves
        gSh->enabled = 0;
        gSh->allApps = 0;
        gSh->hookerRun = 0;
        gSh->hookerQuit = 1;
    }
    if (gWnd) PostMessageW(gWnd, WM_APP_GLOBALHOOK, 0, 0);
    Sleep(900);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, kRunKey, L"NeonBlack");
    BrowserColors(0, true);
    // one admin prompt for both admin-only parts: the helper task and the generic folder icon (HKLM)
    RunElevated(L"/c schtasks /delete /tn \"" + std::wstring(kHelperTask) +
                L"\" /f & reg delete \"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Icons\" /f");
    std::wstring b = gDir + L"\\Backup\\";
    ApplyThemeFile(b + L"Amar_Ager_Theme.theme");
    RunHidden(L"reg.exe import \"" + b + L"themes.reg\"");
    RunHidden(L"reg.exe import \"" + b + L"dwm.reg\"");
    ApplyLookOld();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    RemoveIcons();
    CoUninitialize();
    RegPut(HKEY_CURRENT_USER, kRegKey, L"IconsApplied", 0);
    RegPut(HKEY_CURRENT_USER, kAdvanced, L"IconsOnly", RegGet(HKEY_CURRENT_USER, kOldKey, L"IconsOnly", 0));
    RegPut(HKEY_CURRENT_USER, kRegKey, L"Installed", 0);
    RegPut(HKEY_CURRENT_USER, kRegKey, L"OldLookActive", 0);
    RestartExplorerClearingCache();  // yellow folder previews come back
    Sleep(15000);                    // give the admin helper time to undo the all-users folders
    RegPut(HKEY_CURRENT_USER, kRegKey, L"Restoring", 0);
}

// ------------------------------------------------------------------ tray / actions
static void AddTray(HWND h) {
    ZeroMemory(&gNid, sizeof(gNid));
    gNid.cbSize = sizeof(gNid);
    gNid.hWnd = h;
    gNid.uID = 1;
    gNid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    gNid.uCallbackMessage = WM_APP_TRAY;
    gNid.hIcon = (HICON)LoadImageW(gInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                   GetSystemMetrics(SM_CYSMICON), 0);
    wcscpy(gNid.szTip, L"BD Neon");
    Shell_NotifyIconW(NIM_ADD, &gNid);
}

static void ShowSettings(HWND h) {
    gEdit = gCfg;
    gCityEditText = gCity;
    SetWindowTextW(gCityEdit, gCity.c_str());
    gStatus.clear();
    ShowWindow(h, SW_SHOWNORMAL);
    SetForegroundWindow(h);
    InvalidateRect(h, nullptr, FALSE);
}

static void StartApply(HWND h, bool forceTheme) {
    if (gBusy) return;
    gBusy = true;
    Cfg c = gEdit;
    bool theme = forceTheme || c.color != gCfg.color;
    bool cityChanged = gCityEditText != gCity;
    {
        std::lock_guard<std::mutex> lk(gWeatherMx);
        gCity = gCityEditText;
        if (cityChanged) gWeather.ok = false;
    }
    RegPutStr(HKEY_CURRENT_USER, kRegKey, L"City", gCity);
    SetStatus(theme ? L"Applying theme..." : L"Applying settings...");
    gCfg = c;
    std::thread([h, c, theme]() {
        ApplyAll(c, theme);
        PostMessageW(h, WM_APP_DONE, 0, 0);
    }).detach();
    if (cityChanged || c.widget) SetEvent(gWeatherEvt);
}

static void Quit(HWND h) {
    if (gSh) { gSh->enabled = 0; gSh->allApps = 0; gSh->hookerRun = 0; }
    SetGlobalHook(false);
    gRun = false;
    SetEvent(gWeatherEvt);
    if (gWorker.joinable()) gWorker.join();
    Shell_NotifyIconW(NIM_DELETE, &gNid);
    if (gWidget) DestroyWindow(gWidget);
    DestroyWindow(h);
}

static void StartRestore(HWND h) {
    if (gBusy) return;
    gBusy = true;
    gInstalled = false;
    UpdateWidget();
    SetStatus(L"Restoring your old theme...");
    std::thread([h]() {
        RestoreAll();
        PostMessageW(h, WM_APP_QUIT, 0, 0);
    }).detach();
}

static void OnGame(bool running) {
    if (!gInstalled) return;
    if (running && !gInGame) {
        gInGame = true;
        UpdateWidget();
        std::thread([]() { ApplyLookOld(); }).detach();
    } else if (!running && gInGame) {
        gInGame = false;
        Cfg c = gCfg;
        std::thread([c]() { ApplyLookNeon(c); }).detach();
        UpdateWidget();
    }
}

// ------------------------------------------------------------------ window proc
static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == gTaskbarCreated && gTaskbarCreated) { AddTray(h); return 0; }
    switch (m) {
    case WM_PAINT: Paint(h); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w, RGB(240, 240, 244));
        SetBkColor((HDC)w, RGB(24, 24, 28));
        return (LRESULT)gEditBrush;
    case WM_COMMAND:
        if (LOWORD(w) == ID_CITY_EDIT && HIWORD(w) == EN_CHANGE) {
            wchar_t buf[128];
            GetWindowTextW(gCityEdit, buf, 128);
            gCityEditText = buf;
            if (!gBusy) SetStatus(Dirty() ? L"Changed - press Apply." : L"");
        }
        return 0;
    case WM_TIMER:
        if (w == ID_TIMER_WIDGET) UpdateWidget();
        return 0;
    case WM_MOUSEMOVE: {
        int id = HitTest(l);
        if (id != gHover) { gHover = id; InvalidateRect(h, nullptr, FALSE); }
        TRACKMOUSEEVENT t = {sizeof(t), TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        return 0;
    }
    case WM_MOUSELEAVE: gHover = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT && gHover >= 0) { SetCursor(LoadCursorW(nullptr, IDC_HAND)); return TRUE; }
        break;
    case WM_LBUTTONUP: {
        int id = HitTest(l);
        if (id >= 100 && id < 100 + kColorCount) gEdit.color = id - 100;
        else if (id >= 200 && id < 200 + kToggleCount) { DWORD* t = gEdit.toggle(id - 200); *t = !*t; }
        else if (id == 300) StartApply(h, !gInstalled);
        else if (id == 301) {
            if (MessageBoxW(h, L"Everything goes back to your old theme and BD Neon closes. Continue?",
                            L"BD Neon", MB_OKCANCEL | MB_ICONQUESTION) == IDOK)
                StartRestore(h);
        } else if (id == 302) {
            std::wstring z = L"/select,\"" + ThemeDir(gEdit.color) + L"\\Lively.zip\"";
            ShellExecuteW(nullptr, L"open", L"explorer.exe", z.c_str(), nullptr, SW_SHOWNORMAL);
        }
        if (id >= 100 && id < 300 && !gBusy) SetStatus(Dirty() ? L"Changed - press Apply." : L"");
        InvalidateRect(h, nullptr, FALSE);
        return 0;
    }
    case WM_APP_DONE:
        gBusy = false;
        gInstalled = true;
        gCenter = (int)gCfg.center;
        gClear = (int)gCfg.clearTb;
        gGameWatch = (int)gCfg.gameMode;
        if (!gCfg.gameMode && gInGame) OnGame(false);
        UpdateWidget();
        SetStatus(L"Done \x2713   (closing this window keeps it in the tray)");
        return 0;
    case WM_APP_GAME: OnGame(w != 0); return 0;
    case WM_APP_GLOBALHOOK: SetGlobalHook(w != 0); return 0;
    case WM_APP_WEATHER: UpdateWidget(); return 0;
    case WM_APP_SHOW: ShowSettings(h); return 0;
    case WM_APP_RESTORE: StartRestore(h); return 0;
    case WM_APP_QUIT: Quit(h); return 0;
    case WM_APP_TRAY:
        if (LOWORD(l) == WM_LBUTTONUP) ShowSettings(h);
        else if (LOWORD(l) == WM_RBUTTONUP) {
            POINT pt;
            GetCursorPos(&pt);
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, 1, L"Settings");
            AppendMenuW(menu, MF_STRING, 2, L"Exit");
            SetForegroundWindow(h);
            int cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, h, nullptr);
            DestroyMenu(menu);
            if (cmd == 1) ShowSettings(h);
            else if (cmd == 2) Quit(h);
        }
        return 0;
    case WM_CLOSE: ShowWindow(h, SW_HIDE); return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

// ------------------------------------------------------------------ snapshots (for checking the look)
static int SavePng(Bitmap& bmp, const wchar_t* out) {
    CLSID png = {0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
    return bmp.Save(out, &png, nullptr) == Ok ? 0 : 1;
}
static int Snapshot(const wchar_t* out) {
    gSnapshot = true;
    gEdit = gCfg = LoadCfg();
    gCityEditText = RegGetStr(HKEY_CURRENT_USER, kRegKey, L"City", L"");
    gStatus = L"Done \x2713   (closing this window keeps it in the tray)";
    Bitmap bmp((INT)(kW * gS), (INT)(kH * gS), PixelFormat32bppARGB);
    {
        Graphics g(&bmp);
        Render(g, gS);
    }
    return SavePng(bmp, out);
}
static int SnapshotWidget(const wchar_t* out) {
    gCity = RegGetStr(HKEY_CURRENT_USER, kRegKey, L"City", L"");
    FetchWeather();
    Bitmap bmp((INT)(kWW * gS), (INT)(kWH * gS), PixelFormat32bppARGB);
    {
        Graphics g(&bmp);
        g.Clear(Color(255, 20, 6, 10));
        RenderWidget(g, gS, 0);
    }
    return SavePng(bmp, out);
}

// ------------------------------------------------------------------ entry
int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    gInst = inst;
    SetProcessDPIAware();
    HDC sdc = GetDC(nullptr);
    gS = GetDeviceCaps(sdc, LOGPIXELSX) / 96.0f;
    ReleaseDC(nullptr, sdc);

    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    gDir = exe;
    gDir = gDir.substr(0, gDir.find_last_of(L'\\'));

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    std::wstring arg = argc > 1 ? argv[1] : L"";

    GdiplusStartupInput gsi;
    ULONG_PTR gtok;
    GdiplusStartup(&gtok, &gsi, nullptr);
    if (arg == L"--snapshot" && argc > 2) return Snapshot(argv[2]);
    if (arg == L"--snapshot-widget" && argc > 2) return SnapshotWidget(argv[2]);
    if (arg == L"--hooker") return RunHooker();

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"NeonBlackAppMutex");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(kWndClass, nullptr);
        if (other) {
            UINT msg = arg == L"--restore" ? WM_APP_RESTORE : arg == L"--exit" ? WM_APP_QUIT
                     : arg == L"--background" ? 0 : WM_APP_SHOW;
            if (msg) PostMessageW(other, msg, 0, 0);
        }
        return 0;
    }
    if (arg == L"--restore") { RestoreAll(); return 0; }
    if (arg == L"--exit") return 0;

    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, 0);
    wc.lpszClassName = kWndClass;
    RegisterClassExW(&wc);

    WNDCLASSEXW wc2 = wc;
    wc2.lpfnWndProc = WidgetProc;
    wc2.lpszClassName = kWidgetClass;
    wc2.hIcon = wc2.hIconSm = nullptr;
    RegisterClassExW(&wc2);

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT r = {0, 0, (LONG)(kW * gS), (LONG)(kH * gS)};
    AdjustWindowRect(&r, style, FALSE);
    int ww = r.right - r.left, wh = r.bottom - r.top;
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    gWnd = CreateWindowExW(0, kWndClass, L"BD Neon Settings", style,
                           (wa.left + wa.right - ww) / 2, wa.top + ((wa.bottom - wa.top) - wh) / 2,
                           ww, wh, nullptr, nullptr, inst, nullptr);
    BOOL dark = TRUE;
    DwmSetWindowAttribute(gWnd, 20, &dark, sizeof(dark));

    gEditFont = CreateFontW(-(int)(15 * gS), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    gEditBrush = CreateSolidBrush(RGB(24, 24, 28));
    gCityEdit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                (int)((kW - 28 - 170) * gS), (int)((kCityY + 8) * gS), (int)(160 * gS), (int)(20 * gS),
                                gWnd, (HMENU)(INT_PTR)ID_CITY_EDIT, inst, nullptr);
    SendMessageW(gCityEdit, WM_SETFONT, (WPARAM)gEditFont, TRUE);

    // desktop widget: click-through layered window owned by the desktop so Win+D keeps it
    HWND progman = FindWindowW(L"Progman", nullptr);
    gWidget = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                              kWidgetClass, L"", WS_POPUP, 0, 0, 10, 10, progman, nullptr, inst, nullptr);

    gTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    AddTray(gWnd);

    gCfg = gEdit = LoadCfg();
    gCity = gCityEditText = RegGetStr(HKEY_CURRENT_USER, kRegKey, L"City", L"");
    SetWindowTextW(gCityEdit, gCity.c_str());
    gInstalled = RegGet(HKEY_CURRENT_USER, kRegKey, L"Installed", 0) != 0;
    if (gInstalled) {
        gCenter = (int)gCfg.center;
        gClear = (int)gCfg.clearTb;
        gGameWatch = (int)gCfg.gameMode;
        // the PC was shut down mid-game: put the Neon look back
        if (RegGet(HKEY_CURRENT_USER, kRegKey, L"OldLookActive", 0)) {
            Cfg c = gCfg;
            std::thread([c]() { ApplyLookNeon(c); }).detach();
        }
    }
    gSh = OpenShared(true);
    if (gSh) {
        gSh->log = 0;
        // the block outlives us (hook dlls keep it open): clear a "quit" left by an earlier Restore/stop/update,
        // otherwise freshly started helpers (admin helper, 32-bit helper) would leave again at once
        gSh->hookerQuit = 0;
    }
    // switch off older hook versions still loaded in explorer from an earlier build
    for (int v = 1; v < kHookVersion; v++) {
        std::wstring name = v == 1 ? L"Local\\NeonBlackHookShared" : kSharedPrefix + std::to_wstring(v);
        HANDLE m = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name.c_str());
        if (!m) continue;
        if (Shared* o = (Shared*)MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared))) {
            o->enabled = 0;
            o->center = 0;
            UnmapViewOfFile(o);
        }
        CloseHandle(m);
    }
    if (RegGet(HKEY_CURRENT_USER, kOldKey, L"IconsOnly", 99) == 99)
        RegPut(HKEY_CURRENT_USER, kOldKey, L"IconsOnly", RegGet(HKEY_CURRENT_USER, kAdvanced, L"IconsOnly", 0));
    SyncShared();
    gWeatherEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    gWorker = std::thread(Worker);
    StartHook32(L"NeonBlackAppMutex");  // 32-bit normal apps
    gWeatherThread = std::thread(WeatherLoop);
    gWeatherThread.detach();
    SetTimer(gWnd, ID_TIMER_WIDGET, 1000, nullptr);
    UpdateWidget();

    if (arg != L"--background") {
        ShowWindow(gWnd, SW_SHOWNORMAL);
        if (!gInstalled) StartApply(gWnd, true);  // first double-click: put the whole theme on
    }

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    gRun = false;
    SetEvent(gWeatherEvt);
    if (gWorker.joinable()) gWorker.join();
    GdiplusShutdown(gtok);
    if (mutex) CloseHandle(mutex);
    return 0;
}
