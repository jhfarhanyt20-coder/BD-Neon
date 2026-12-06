// BDNeon-Setup.exe - one file that installs and applies BD Neon.
// Runs as admin (manifest) once, so the app itself never has to ask again:
//   restore point, backup of the current look (first time only), files, folder icon (HKLM),
//   admin helper task, desktop shortcuts, then starts BD Neon as the normal user to apply everything.

#ifndef UNICODE
#define UNICODE
#endif
#include <windows.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <string>
#include <vector>

#include "neonshared.h"
static const wchar_t* kCurrentDll = kHookDllName;
static const wchar_t* kCurrentDll32 = kHookDll32Name;

static const wchar_t* kTitle = L"BD Neon Setup";
static const wchar_t* kRegKey = L"Software\\NeonBlack";  // settings key (kept from the first builds)
static const wchar_t* kOldKey = L"Software\\NeonBlack\\Old";
static const wchar_t* kTask = L"BD Neon Admin Helper";
static const wchar_t* kToken = L"%BDNEON_DIR%";

static std::wstring gDir;

// ------------------------------------------------------------------ helpers
static DWORD Run(std::wstring cmd, DWORD wait = 60000) {
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi;
    DWORD code = 1;
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, wait);
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    return code;
}

static void KillByName(const wchar_t* exe) {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e = {sizeof(e)};
    if (s != INVALID_HANDLE_VALUE && Process32FirstW(s, &e)) {
        do
            if (!_wcsicmp(e.szExeFile, exe)) {
                HANDLE p = OpenProcess(PROCESS_TERMINATE, FALSE, e.th32ProcessID);
                if (p) { TerminateProcess(p, 0); CloseHandle(p); }
            }
        while (Process32NextW(s, &e));
    }
    if (s != INVALID_HANDLE_VALUE) CloseHandle(s);
}

static std::wstring RegStr(HKEY root, const wchar_t* key, const wchar_t* name, const std::wstring& def = L"") {
    wchar_t buf[1024];
    DWORD sz = sizeof(buf);
    if (RegGetValueW(root, key, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND, nullptr, buf, &sz) == ERROR_SUCCESS) return buf;
    return def;
}
static DWORD RegDw(HKEY root, const wchar_t* key, const wchar_t* name, DWORD def) {
    DWORD v = 0, sz = sizeof(v);
    return RegGetValueW(root, key, name, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS ? v : def;
}
static void PutStr(const wchar_t* key, const wchar_t* name, const std::wstring& v, DWORD type = REG_SZ) {
    RegSetKeyValueW(HKEY_CURRENT_USER, key, name, type, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}
static void PutDw(const wchar_t* key, const wchar_t* name, DWORD v) {
    RegSetKeyValueW(HKEY_CURRENT_USER, key, name, REG_DWORD, &v, sizeof(v));
}

static void MakeDirs(const std::wstring& file) {
    size_t p = file.find_last_of(L'\\');
    if (p != std::wstring::npos) SHCreateDirectoryExW(nullptr, file.substr(0, p).c_str(), nullptr);
}

// ------------------------------------------------------------------ steps
static void RestorePoint() {
    typedef BOOL(WINAPI * SRSet_t)(void*, void*);
    struct RPI { DWORD type, evt; INT64 seq; wchar_t desc[256]; } rp = {};
    struct STM { DWORD status; INT64 seq; } st = {};
    HMODULE sr = LoadLibraryW(L"srclient.dll");
    SRSet_t fn = sr ? (SRSet_t)(void*)GetProcAddress(sr, "SRSetRestorePointW") : nullptr;
    if (!fn) return;
    rp.type = 0;    // APPLICATION_INSTALL
    rp.evt = 100;   // BEGIN_SYSTEM_CHANGE
    wcscpy(rp.desc, L"Before BD Neon theme");
    fn(&rp, &st);
    rp.evt = 101;   // END_SYSTEM_CHANGE
    rp.seq = st.seq;
    fn(&rp, &st);
}

static void StopRunning() {
    // ask nicely, then make sure (we are admin, so the admin helper can be stopped too)
    std::wstring a = gDir + L"\\BDNeon.exe", b = gDir + L"\\NeonBlack.exe";
    if (GetFileAttributesW(a.c_str()) != INVALID_FILE_ATTRIBUTES) Run(L"\"" + a + L"\" --exit", 5000);
    if (GetFileAttributesW(b.c_str()) != INVALID_FILE_ATTRIBUTES) Run(L"\"" + b + L"\" --exit", 5000);
    Sleep(1500);
    KillByName(L"BDNeon.exe");
    KillByName(L"BDNeon32.exe");
    KillByName(L"NeonBlack.exe");
    Sleep(500);
}

static bool Extract(int& written, int& skipped) {
    HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(101), RT_RCDATA);
    if (!r) return false;
    const BYTE* p = (const BYTE*)LockResource(LoadResource(nullptr, r));
    DWORD total = SizeofResource(nullptr, r);
    if (!p || total < 8 || memcmp(p, "BDNP", 4)) return false;
    DWORD count = *(const DWORD*)(p + 4);
    const BYTE* q = p + 8;
    for (DWORD i = 0; i < count; i++) {
        WORD plen = *(const WORD*)q;
        q += 2;
        std::wstring rel((const wchar_t*)q, plen / 2);
        q += plen;
        DWORD size = *(const DWORD*)q;
        q += 4;
        std::wstring path = gDir + L"\\" + rel;
        MakeDirs(path);
        std::vector<BYTE> data(q, q + size);
        q += size;
        if (rel.size() > 6 && rel.substr(rel.size() - 6) == L".theme") {  // put the real folder into theme files
            std::wstring text((const wchar_t*)(data.data() + 2), (data.size() - 2) / 2);  // skip the UTF-16 BOM
            size_t at;
            while ((at = text.find(kToken)) != std::wstring::npos) text.replace(at, wcslen(kToken), gDir);
            data.assign({0xFF, 0xFE});
            data.insert(data.end(), (const BYTE*)text.data(), (const BYTE*)(text.data() + text.size()));
        }
        HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) {  // e.g. the hook dll of this version is already loaded: same file
            skipped++;
            continue;
        }
        DWORD w;
        WriteFile(f, data.data(), (DWORD)data.size(), &w, nullptr);
        CloseHandle(f);
        written++;
    }
    return true;
}

// First install only: remember the current look so Restore can bring it back.
static void BackupCurrentLook() {
    std::wstring bk = gDir + L"\\Backup";
    if (GetFileAttributesW((bk + L"\\Amar_Ager_Theme.theme").c_str()) == INVALID_FILE_ATTRIBUTES) {
        SHCreateDirectoryExW(nullptr, bk.c_str(), nullptr);
        Run(L"reg.exe export \"HKCU\\Control Panel\\Cursors\" \"" + bk + L"\\cursors.reg\" /y");
        Run(L"reg.exe export \"HKCU\\Control Panel\\Desktop\" \"" + bk + L"\\desktop.reg\" /y");
        Run(L"reg.exe export \"HKCU\\Software\\Microsoft\\Windows\\CurrentVersion\\Themes\" \"" + bk + L"\\themes.reg\" /y");
        Run(L"reg.exe export \"HKCU\\Software\\Microsoft\\Windows\\DWM\" \"" + bk + L"\\dwm.reg\" /y");
        std::wstring cur = RegStr(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes", L"CurrentTheme");
        wchar_t exp[MAX_PATH];
        ExpandEnvironmentStringsW(cur.c_str(), exp, MAX_PATH);
        if (cur.empty() || !CopyFileW(exp, (bk + L"\\Amar_Ager_Theme.theme").c_str(), FALSE))
            CopyFileW(L"C:\\Windows\\Resources\\Themes\\aero.theme", (bk + L"\\Amar_Ager_Theme.theme").c_str(), FALSE);
    }
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kOldKey, 0, KEY_READ, &k) == ERROR_SUCCESS) { RegCloseKey(k); return; }
    const wchar_t* pers = L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize";
    PutStr(kOldKey, L"Wallpaper", RegStr(HKEY_CURRENT_USER, L"Control Panel\\Desktop", L"WallPaper",
                                         L"C:\\Windows\\web\\wallpaper\\Windows\\img0.jpg"));
    PutStr(kOldKey, L"CursorScheme", RegStr(HKEY_CURRENT_USER, L"Control Panel\\Cursors", nullptr, L"Windows Default"));
    const wchar_t* cursors[] = {L"AppStarting", L"Arrow", L"Crosshair", L"Hand", L"Help", L"IBeam", L"No", L"NWPen",
                                L"SizeAll", L"SizeNESW", L"SizeNS", L"SizeNWSE", L"SizeWE", L"UpArrow", L"Wait"};
    for (auto c : cursors)
        PutStr(kOldKey, (std::wstring(L"Cursor_") + c).c_str(), RegStr(HKEY_CURRENT_USER, L"Control Panel\\Cursors", c), REG_EXPAND_SZ);
    PutDw(kOldKey, L"AppsUseLightTheme", RegDw(HKEY_CURRENT_USER, pers, L"AppsUseLightTheme", 1));
    PutDw(kOldKey, L"SystemUsesLightTheme", RegDw(HKEY_CURRENT_USER, pers, L"SystemUsesLightTheme", 1));
    PutDw(kOldKey, L"EnableTransparency", RegDw(HKEY_CURRENT_USER, pers, L"EnableTransparency", 1));
    PutDw(kOldKey, L"ColorPrevalence", RegDw(HKEY_CURRENT_USER, pers, L"ColorPrevalence", 0));
    PutDw(kOldKey, L"DwmColorPrevalence", RegDw(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", L"ColorPrevalence", 0));
    PutStr(kOldKey, L"Hilight", RegStr(HKEY_CURRENT_USER, L"Control Panel\\Colors", L"Hilight", L"0 120 215"));
    PutStr(kOldKey, L"HotTrackingColor", RegStr(HKEY_CURRENT_USER, L"Control Panel\\Colors", L"HotTrackingColor", L"0 102 204"));
    PutDw(kOldKey, L"IconsOnly", RegDw(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", L"IconsOnly", 0));
}

static void AdminBits() {
    // generic folder icon (HKLM)
    HKEY k;
    if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Icons", 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        std::wstring a = gDir + L"\\folder.ico,0", b = gDir + L"\\folder_open.ico,0";
        RegSetValueExW(k, L"3", 0, REG_EXPAND_SZ, (const BYTE*)a.c_str(), (DWORD)((a.size() + 1) * 2));
        RegSetValueExW(k, L"4", 0, REG_EXPAND_SZ, (const BYTE*)b.c_str(), (DWORD)((b.size() + 1) * 2));
        RegCloseKey(k);
    }
    // admin helper at every logon (Task Manager and other admin apps)
    Run(L"schtasks.exe /delete /tn \"NeonBlack Admin Helper\" /f");
    Run(L"schtasks.exe /create /tn \"" + std::wstring(kTask) + L"\" /tr \"\\\"" + gDir +
        L"\\BDNeon.exe\\\" --hooker\" /sc onlogon /rl highest /it /f");
}

static void Shortcut(const std::wstring& lnk, const std::wstring& target, const std::wstring& args, const std::wstring& icon, int idx) {
    IShellLinkW* sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, (void**)&sl))) return;
    sl->SetPath(target.c_str());
    sl->SetArguments(args.c_str());
    sl->SetIconLocation(icon.c_str(), idx);
    sl->SetWorkingDirectory(gDir.c_str());
    IPersistFile* pf = nullptr;
    if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, (void**)&pf))) { pf->Save(lnk.c_str(), TRUE); pf->Release(); }
    sl->Release();
}

static void Shortcuts() {
    PWSTR p = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &p))) return;
    std::wstring d = p;
    CoTaskMemFree(p);
    DeleteFileW((d + L"\\Neon Black.lnk").c_str());
    DeleteFileW((d + L"\\Neon Black - Restore Old Theme.lnk").c_str());
    std::wstring exe = gDir + L"\\BDNeon.exe";
    Shortcut(d + L"\\BD Neon.lnk", exe, L"", exe, 0);
    Shortcut(d + L"\\BD Neon - Restore Old Theme.lnk", exe, L"--restore", L"%SystemRoot%\\System32\\imageres.dll", 228);
}

// Start BD Neon as the normal (non-admin) user: Explorer launches it for us.
static void StartAsUser() {
    std::wstring exe = gDir + L"\\BDNeon.exe";
    wchar_t win[MAX_PATH];
    GetWindowsDirectoryW(win, MAX_PATH);
    std::wstring cmd = L"\"" + std::wstring(win) + L"\\explorer.exe\" \"" + exe + L"\"";
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi;
    if (CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    Run(L"schtasks.exe /run /tn \"" + std::wstring(kTask) + L"\"");
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    // made for Windows 10 (build 10240..21999); Windows 11 has a different taskbar, menus and Explorer
    typedef LONG(WINAPI * RtlGetVersion_t)(OSVERSIONINFOW*);
    OSVERSIONINFOW vi = {sizeof(vi)};
    auto rgv = (RtlGetVersion_t)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    if (rgv) rgv(&vi);
    if (vi.dwMajorVersion != 10 || vi.dwBuildNumber >= 22000) {
        if (MessageBoxW(nullptr,
                        L"BD Neon is made for Windows 10.\n\nOn this Windows version parts of the theme "
                        L"(taskbar, menus, File Explorer) may not work. Install anyway?",
                        kTitle, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
            return 0;
    }
    if (MessageBoxW(nullptr,
                    L"Install BD Neon gaming theme?\n\n"
                    L"- A System Restore point is made first\n"
                    L"- Your current look is backed up (first install)\n"
                    L"- 'BD Neon - Restore Old Theme' on the Desktop brings it back any time\n\n"
                    L"Explorer and the taskbar will blink for a few seconds while the theme is applied.",
                    kTitle, MB_OKCANCEL | MB_ICONINFORMATION) != IDOK)
        return 0;
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    wchar_t la[MAX_PATH];
    GetEnvironmentVariableW(L"LOCALAPPDATA", la, MAX_PATH);
    gDir = std::wstring(la) + L"\\Microsoft\\Windows\\Themes\\NeonBlack";
    SHCreateDirectoryExW(nullptr, gDir.c_str(), nullptr);

    RestorePoint();
    StopRunning();
    int written = 0, skipped = 0;
    if (!Extract(written, skipped)) {
        MessageBoxW(nullptr, L"The installer is damaged (no payload).", kTitle, MB_ICONERROR);
        return 1;
    }
    DeleteFileW((gDir + L"\\NeonBlack.exe").c_str());  // older builds
    // hook dlls of older versions (ones still loaded in a running app stay until the next restart)
    {
        WIN32_FIND_DATAW fd;
        HANDLE f = FindFirstFileW((gDir + L"\\neonhook*_v*.dll").c_str(), &fd);
        if (f != INVALID_HANDLE_VALUE) {
            do {
                std::wstring n = fd.cFileName;
                if (n != kCurrentDll && n != kCurrentDll32) DeleteFileW((gDir + L"\\" + n).c_str());
            } while (FindNextFileW(f, &fd));
            FindClose(f);
        }
    }
    BackupCurrentLook();
    AdminBits();
    Shortcuts();
    PutDw(kRegKey, L"Installed", 0);     // BD Neon applies everything on its first start
    PutDw(kRegKey, L"IconsApplied", 0);
    StartAsUser();
    MessageBoxW(nullptr,
                L"BD Neon is installed.\n\nThe theme is being applied now (about 20 seconds). "
                L"Open 'BD Neon' on the Desktop to change colours and options.",
                kTitle, MB_ICONINFORMATION);
    CoUninitialize();
    return 0;
}
