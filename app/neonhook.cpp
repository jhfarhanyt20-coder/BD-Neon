// neonhook - loaded into GUI apps by BDNeon.exe / BDNeon32.exe (SetWindowsHookEx).
//  * keeps the taskbar icon list at the centred offset (no jump to the left)
//  * recolours themed drawing (menus, list/tree selection, progress bars, dialogs) with the accent
// No system files are changed. Everything passes through when Shared::enabled == 0.
// Builds as x64 (MinGW: neonhook_vN.dll) and as x86 (MSVC: neonhook32_vN.dll) from this one file.

#ifndef UNICODE
#define UNICODE
#endif
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <commctrl.h>
#include <uxtheme.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <cwchar>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "neonshared.h"

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "advapi32.lib")
#endif
#if defined(_M_IX86)
// stdcall exports are decorated on x86; give the hook proc its plain name too
#pragma comment(linker, "/EXPORT:NbGetMsgProc=_NbGetMsgProc@12")
#endif

static HMODULE gSelf;
static Shared* gSh;
static volatile LONG gInit = 0;

// ------------------------------------------------------------------ tiny inline hook (x64 and x86)
#ifdef _WIN64
static const int kPatchLen = 12;  // mov rax, imm64 ; jmp rax
#else
static const int kPatchLen = 5;   // jmp rel32
#endif

static int ModRmLen(const BYTE* p) {  // p -> ModRM; returns ModRM+SIB+disp length, -1 = unsupported
    BYTE m = p[0], mod = m >> 6, rm = m & 7;
    if (mod == 3) return 1;
    int len = 1;
    if (rm == 4) {  // SIB
        len++;
        if (mod == 0 && (p[1] & 7) == 5) len += 4;  // [disp32] absolute (no base): copyable as is
    } else if (mod == 0 && rm == 5) {
#ifdef _WIN64
        return -1;  // RIP-relative: not copyable
#else
        len += 4;   // x86: plain [disp32], copyable
#endif
    }
    if (mod == 1) len += 1;
    if (mod == 2) len += 4;
    return len;
}

static int InsnLen(const BYTE* p) {
    int pre = 0;
    bool w = false;
#ifdef _WIN64
    if ((p[0] & 0xF0) == 0x40) { w = (p[0] & 8) != 0; pre = 1; p++; }  // REX (x86: these are inc/dec)
#endif
    BYTE op = p[0];
    if (op == 0x90 && !pre) return 1;                                   // nop (padding of an earlier hook)
#ifndef _WIN64
    if (op == 0x6A) return 2;                                           // push imm8
    if (op == 0x68 || op == 0xA1) return 5;                             // push imm32 / mov eax, [abs]
#endif
    if (op >= 0x50 && op <= 0x57) return pre + 1;                       // push r
    if (op == 0x89 || op == 0x8B || op == 0x8D || op == 0x33 || op == 0x31 ||
        op == 0x2B || op == 0x03 || op == 0x85 || op == 0x3B) {         // mov/lea/xor/sub/add/test/cmp r,r/m
        int m = ModRmLen(p + 1);
        return m < 0 ? -1 : pre + 1 + m;
    }
    if (op == 0x83) { int m = ModRmLen(p + 1); return m < 0 ? -1 : pre + 1 + m + 1; }
    if (op == 0xF6 && ((p[1] >> 3) & 7) == 0) { int m = ModRmLen(p + 1); return m < 0 ? -1 : pre + 1 + m + 1; }  // test r/m8, imm8
    if (op == 0x81 || op == 0xC7) { int m = ModRmLen(p + 1); return m < 0 ? -1 : pre + 1 + m + 4; }
    if (op == 0xFF) {
        BYTE reg = (p[1] >> 3) & 7;
        if (p[1] == 0xE0) return pre + 2;                               // jmp rax (an earlier hook)
        if (reg == 0 || reg == 1) { int m = ModRmLen(p + 1); return m < 0 ? -1 : pre + 1 + m; }
        return -1;
    }
    if (op >= 0xB8 && op <= 0xBF) return pre + 1 + (w ? 8 : 4);         // mov r, imm
    return -1;
}

static BYTE* FollowStubs(BYTE* p) {
    for (int i = 0; i < 4; i++) {
#ifdef _WIN64
        int off = (p[0] == 0x48 && p[1] == 0xFF && p[2] == 0x25) ? 3 : (p[0] == 0xFF && p[1] == 0x25) ? 2 : -1;
        if (off < 0) break;
        INT32 d = *(INT32*)(p + off);
        p = *(BYTE**)(p + off + 4 + d);
#else
        if (p[0] == 0xFF && p[1] == 0x25) p = **(BYTE***)(p + 2);              // jmp [abs32] (import stub)
        else if (p[0] == 0xE9 && i == 0 && false) p = p + 5 + *(INT32*)(p + 1);  // (never follow plain jmps)
        else break;
#endif
    }
    return p;
}

struct PendingHook { BYTE* target; void* detour; void** orig; int len; BYTE* tramp; };

// Two position-dependent instructions we can still relocate into the trampoline:
//   48 8B 05 disp32   mov rax, [rip+disp]   -> mov rax, imm64(target) ; mov rax, [rax]
//   0F 8x rel32       jcc rel32             -> j!cc +14 ; jmp [rip+0] target64
static int RelocLen(const BYTE* p) {
    if (p[0] == 0x48 && p[1] == 0x8B && p[2] == 0x05) return 7;
    if (p[0] == 0x0F && (p[1] & 0xF0) == 0x80) return 6;
    return -1;
}

#ifndef _WIN64
// x86: copy >= 5 bytes; rel32 jumps/calls and short jcc get retargeted (everything is within 4 GB)
static bool PrepareHook(void* fn, void* detour, void** orig, PendingHook& h) {
    if (!fn) return false;
    BYTE* p = FollowStubs((BYTE*)fn);
    BYTE* t = (BYTE*)VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!t) return false;
    int len = 0, out = 0;
    while (len < kPatchLen) {
        const BYTE* ip = p + len;
        int l = InsnLen(ip);
        if (l > 0) { memcpy(t + out, ip, l); out += l; len += l; continue; }
        if (ip[0] == 0x0F && (ip[1] & 0xF0) == 0x80) {           // jcc rel32
            BYTE* target = (BYTE*)ip + 6 + *(INT32*)(ip + 2);
            t[out] = 0x0F; t[out + 1] = ip[1];
            *(INT32*)(t + out + 2) = (INT32)(target - (t + out + 6));
            out += 6; len += 6;
        } else if (ip[0] == 0xE8 || ip[0] == 0xE9) {              // call / jmp rel32
            BYTE* target = (BYTE*)ip + 5 + *(INT32*)(ip + 1);
            t[out] = ip[0];
            *(INT32*)(t + out + 1) = (INT32)(target - (t + out + 5));
            out += 5; len += 5;
        } else if ((ip[0] & 0xF0) == 0x70) {                      // jcc rel8 -> jcc rel32
            BYTE* target = (BYTE*)ip + 2 + (INT8)ip[1];
            t[out] = 0x0F; t[out + 1] = (BYTE)(0x80 | (ip[0] & 0x0F));
            *(INT32*)(t + out + 2) = (INT32)(target - (t + out + 6));
            out += 6; len += 2;
        } else {
            VirtualFree(t, 0, MEM_RELEASE);
            return false;
        }
    }
    t[out] = 0xE9;  // jmp back
    *(INT32*)(t + out + 1) = (INT32)((p + len) - (t + out + 5));
    h = {p, detour, orig, len, t};
    return true;
}
#else
static bool PrepareHook(void* fn, void* detour, void** orig, PendingHook& h) {
    if (!fn) return false;
    BYTE* p = FollowStubs((BYTE*)fn);
    BYTE* t = (BYTE*)VirtualAlloc(nullptr, 128, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!t) return false;
    int len = 0, out = 0;
    while (len < kPatchLen) {
        const BYTE* ip = p + len;
        int l = InsnLen(ip);
        if (l > 0) { memcpy(t + out, ip, l); out += l; len += l; continue; }
        int r = RelocLen(ip);
        if (r < 0) { VirtualFree(t, 0, MEM_RELEASE); return false; }
        if (ip[0] == 0x48) {
            BYTE* target = (BYTE*)ip + 7 + *(INT32*)(ip + 3);
            t[out++] = 0x48; t[out++] = 0xB8; *(BYTE**)(t + out) = target; out += 8;  // mov rax, imm64
            t[out++] = 0x48; t[out++] = 0x8B; t[out++] = 0x00;                          // mov rax, [rax]
        } else {
            BYTE* target = (BYTE*)ip + 6 + *(INT32*)(ip + 2);
            t[out++] = (BYTE)(0x70 | ((ip[1] & 0x0F) ^ 1)); t[out++] = 14;              // inverted short jcc over the jump
            t[out++] = 0xFF; t[out++] = 0x25; *(INT32*)(t + out) = 0; out += 4;         // jmp [rip+0]
            *(BYTE**)(t + out) = target; out += 8;
        }
        len += r;
    }
    t[out] = 0xFF; t[out + 1] = 0x25; *(INT32*)(t + out + 2) = 0;        // jmp [rip+0] back
    *(BYTE**)(t + out + 6) = p + len;
    h = {p, detour, orig, len, t};
    return true;
}
#endif

// Patch all prepared hooks while every other thread of explorer is suspended.
static void CommitHooks(PendingHook* hs, int n) {
    DWORD me = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE threads[512];
    int tc = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te;
    te.dwSize = sizeof(te);
    if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID == pid && te.th32ThreadID != me && tc < 512) {
                HANDLE th = OpenThread(THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
                if (th) { SuspendThread(th); threads[tc++] = th; }
            }
        } while (Thread32Next(snap, &te));
    }
    if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    for (int i = 0; i < n; i++) {
        PendingHook& h = hs[i];
        if (!h.target) continue;
        BYTE patch[32];
#ifdef _WIN64
        patch[0] = 0x48; patch[1] = 0xB8; *(void**)(patch + 2) = h.detour;  // mov rax, detour
        patch[10] = 0xFF; patch[11] = 0xE0;                                  // jmp rax
#else
        patch[0] = 0xE9;                                                     // jmp detour
        *(INT32*)(patch + 1) = (INT32)((BYTE*)h.detour - (h.target + 5));
#endif
        for (int k = kPatchLen; k < h.len; k++) patch[k] = 0x90;
        DWORD old;
        VirtualProtect(h.target, h.len, PAGE_EXECUTE_READWRITE, &old);
        *h.orig = h.tramp;
        memcpy(h.target, patch, h.len);
        VirtualProtect(h.target, h.len, old, &old);
        FlushInstructionCache(GetCurrentProcess(), h.target, h.len);
    }
    for (int i = 0; i < tc; i++) { ResumeThread(threads[i]); CloseHandle(threads[i]); }
}

// ------------------------------------------------------------------ theme class bookkeeping
static SRWLOCK gMapLock = SRWLOCK_INIT;
static std::unordered_map<HTHEME, std::wstring>* gClasses;

static void Remember(HTHEME t, LPCWSTR cls) {
    if (!t || !cls) return;
    std::wstring s(cls);
    for (auto& c : s) c = towlower(c);
    AcquireSRWLockExclusive(&gMapLock);
    (*gClasses)[t] = s;
    ReleaseSRWLockExclusive(&gMapLock);
}
static std::wstring ClassOf(HTHEME t) {
    std::wstring s;
    AcquireSRWLockShared(&gMapLock);
    auto it = gClasses->find(t);
    if (it != gClasses->end()) s = it->second;
    ReleaseSRWLockShared(&gMapLock);
    return s;
}
static bool Has(const std::wstring& s, const wchar_t* k) { return s.find(k) != std::wstring::npos; }

// ------------------------------------------------------------------ logging (only while Shared::log)
static SRWLOCK gLogLock = SRWLOCK_INIT;
static std::unordered_set<std::wstring>* gSeen;
static void Log(const std::wstring& key) {
    if (!gSh || !gSh->log) return;
    AcquireSRWLockExclusive(&gLogLock);
    bool fresh = gSeen->size() < 4000 && gSeen->insert(key).second;
    ReleaseSRWLockExclusive(&gLogLock);
    if (!fresh) return;
    wchar_t path[MAX_PATH];
    GetTempPathW(MAX_PATH, path);
    wcscat(path, L"neonhook.log");
    HANDLE f = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    std::wstring line = key + L"\r\n";
    int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), -1, nullptr, 0, nullptr, nullptr);
    std::string u(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, line.c_str(), -1, &u[0], n, nullptr, nullptr);
    DWORD wr;
    WriteFile(f, u.c_str(), (DWORD)u.size() - 1, &wr, nullptr);
    CloseHandle(f);
}

// ------------------------------------------------------------------ colours
static bool gIsExplorer;
// Explorer follows `enabled`; every other app also needs `allApps`.
static bool On() { return gSh && gSh->enabled && (gIsExplorer || gSh->allApps); }
static int Luma(COLORREF c) { return (GetRValue(c) * 30 + GetGValue(c) * 59 + GetBValue(c) * 11) / 100; }
static COLORREF Mix(COLORREF a, COLORREF b, int pctA) {
    return RGB((GetRValue(a) * pctA + GetRValue(b) * (100 - pctA)) / 100,
               (GetGValue(a) * pctA + GetGValue(b) * (100 - pctA)) / 100,
               (GetBValue(a) * pctA + GetBValue(b) * (100 - pctA)) / 100);
}
static COLORREF Acc() { return gSh->accent; }
static const COLORREF kBg = RGB(10, 10, 12);
static const COLORREF kBg2 = RGB(16, 16, 19);   // raised surfaces (address bar, search box)

// Windows' dark-mode greys (#131313 .. #3F3F3F) become the theme black.
static bool IsDarkGrey(COLORREF c) {
    BYTE r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    return r == g && g == b && r >= 0x13 && r <= 0x3F;
}

static void Fill(HDC dc, RECT r, const RECT* clip, COLORREF c) {
    if (clip) IntersectRect(&r, &r, clip);
    if (IsRectEmpty(&r)) return;
    HBRUSH b = CreateSolidBrush(c);
    FillRect(dc, &r, b);
    DeleteObject(b);
}
// vertical gradient c1 (top) -> c2 (bottom), one line at a time
static void GradV(HDC dc, RECT r, const RECT* clip, COLORREF c1, COLORREF c2) {
    int h = r.bottom - r.top;
    if (h <= 0) return;
    for (int y = 0; y < h; y++) {
        RECT line = {r.left, r.top + y, r.right, r.top + y + 1};
        Fill(dc, line, clip, Mix(c1, c2, 100 - (y * 100) / (h > 1 ? h - 1 : 1)));
    }
}

// Glossy menu background: a pattern brush (lighter glass at the top, deep black below, accent hairline on top).
static HBRUSH gGlossBrush;
static COLORREF gGlossFor = 0xFFFFFFFF;
static HBRUSH GlossBrush() {
    COLORREF a = Acc();
    if (gGlossBrush && gGlossFor == a) return gGlossBrush;
    const int W = 8, H = 1200;
    BITMAPINFO bi = {};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = W;
    bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp) return nullptr;
    DWORD* px = (DWORD*)bits;
    for (int y = 0; y < H; y++) {
        COLORREF c;
        if (y < 2) c = Mix(a, kBg, 85);
        else if (y < 70) c = Mix(RGB(34, 34, 42), RGB(16, 16, 20), 100 - ((y - 2) * 100) / 68);
        else c = Mix(RGB(16, 16, 20), kBg, 100 - ((y - 70) * 100 > 300 * 100 ? 100 : ((y - 70) * 100) / 300));
        DWORD v = (GetRValue(c) << 16) | (GetGValue(c) << 8) | GetBValue(c);
        for (int x = 0; x < W; x++) px[y * W + x] = v;
    }
    HBRUSH b = CreatePatternBrush(bmp);
    DeleteObject(bmp);
    gGlossBrush = b;  // older brushes stay alive: menus may still hold them
    gGlossFor = a;
    return b;
}

static void Frame(HDC dc, RECT r, COLORREF c) {
    HBRUSH b = CreateSolidBrush(c);
    FrameRect(dc, &r, b);
    DeleteObject(b);
}

// Returns true when the part was drawn here.
static bool Recolor(HTHEME th, HDC dc, int part, int state, const RECT* rc, const RECT* clip) {
    if (!On() || !rc) return false;
    std::wstring cls = ClassOf(th);
    if (cls.empty()) return false;
    wchar_t key[160];
    swprintf(key, 160, L"B|%ls|%d|%d", cls.c_str(), part, state);
    Log(key);

    if (Has(cls, L"menu")) {
        switch (part) {
        case 9:   // MENU_POPUPBACKGROUND
        case 13:  // MENU_POPUPGUTTER
        case 7:   // MENU_BARBACKGROUND
            Fill(dc, *rc, clip, kBg);
            return true;
        case 10:  // MENU_POPUPBORDERS
            Fill(dc, *rc, clip, kBg);
            Frame(dc, *rc, Mix(Acc(), kBg, 70));
            return true;
        case 14:  // MENU_POPUPITEM
            if (state == 2) {  // hot: glossy accent gradient
                RECT r = *rc;
                GradV(dc, r, clip, Mix(Acc(), kBg, 62), Mix(Acc(), kBg, 24));
                RECT top = {r.left, r.top, r.right, r.top + 1};
                Fill(dc, top, clip, Mix(RGB(255, 255, 255), Acc(), 45));
                RECT sheen = {r.left, r.top + 1, r.right, r.top + (r.bottom - r.top) / 2};
                for (int y = sheen.top; y < sheen.bottom; y++) {  // soft glass on the upper half
                    RECT ln = {r.left, y, r.right, y + 1};
                    int k = 14 - (y - sheen.top) * 14 / (sheen.bottom - sheen.top > 0 ? sheen.bottom - sheen.top : 1);
                    if (k > 0) {
                        COLORREF base = Mix(Mix(Acc(), kBg, 62), Mix(Acc(), kBg, 24), 100 - ((y - r.top) * 100) / ((r.bottom - r.top) > 1 ? (r.bottom - r.top - 1) : 1));
                        Fill(dc, ln, clip, Mix(RGB(255, 255, 255), base, k));
                    }
                }
                RECT bar = r;
                bar.right = bar.left + 3;
                Fill(dc, bar, clip, Acc());
                return true;
            }
            return false;
        case 15: {  // MENU_POPUPSEPARATOR
            RECT r = *rc;
            int mid = (r.top + r.bottom) / 2;
            r.top = mid; r.bottom = mid + 1;
            Fill(dc, r, clip, Mix(Acc(), kBg, 35));
            return true;
        }
        case 8:   // MENU_BARITEM: 2 hot, 3 pushed
            Fill(dc, *rc, clip, (state == 2 || state == 3) ? Mix(Acc(), kBg, 38) : kBg);
            return true;
        }
        return false;
    }
    if (Has(cls, L"progress")) {
        if (part == 1 || part == 2 || part == 11) { Fill(dc, *rc, clip, RGB(38, 38, 44)); return true; }   // bar / transparent bar
        if (part == 3 || part == 4 || part == 5) { Fill(dc, *rc, clip, Acc()); return true; }              // chunk / fill
        return false;
    }
    if (Has(cls, L"listview") || Has(cls, L"itemsview") || Has(cls, L"treeview")) {
        if (part == 1 && state >= 2 && state <= 6) {  // list/tree item: hot, selected, ...
            int pct = state == 2 ? 22 : 40;
            Fill(dc, *rc, clip, Mix(Acc(), kBg, pct));
            Frame(dc, *rc, Mix(Acc(), kBg, 75));
            return true;
        }
        if (part == 6 && Has(cls, L"listview")) {  // group header ("Devices and drives") hover/selected
            if (state <= 1) return false;
            Fill(dc, *rc, clip, Mix(Acc(), kBg, 20));
            return true;
        }
        if (part == 7 && Has(cls, L"listview")) {  // group header line ("Folders (7) ———")
            RECT r = *rc;
            r.bottom = r.top + 1;
            Fill(dc, r, clip, Mix(Acc(), kBg, 55));
            return true;
        }
        return false;
    }
    if (Has(cls, L"rebar")) {  // ribbon / toolbar strip background
        if (part == 3 || part == 6) { Fill(dc, *rc, clip, kBg); return true; }
        return false;
    }
    if (Has(cls, L"addressband") || Has(cls, L"searchbox")) {
        if (part == 1) {
            Fill(dc, *rc, clip, kBg2);
            Frame(dc, *rc, state >= 2 ? Mix(Acc(), kBg, 80) : RGB(46, 46, 52));
            return true;
        }
        return false;
    }
    if (Has(cls, L"scrollbar")) {
        if (part >= 4 && part <= 7) { Fill(dc, *rc, clip, kBg); return true; }  // tracks
        if (part == 8 || part == 9) return true;                                 // grippers: nothing
        if (part == 2 || part == 3) {                                            // thumbs
            RECT r = *rc;
            if (part == 3) InflateRect(&r, -3, -1); else InflateRect(&r, -1, -3);
            Fill(dc, *rc, clip, kBg);
            Fill(dc, r, clip, state >= 2 ? Acc() : RGB(70, 70, 78));
            return true;
        }
        return false;
    }
    if (Has(cls, L"tooltip")) {
        if (part == 1) { Fill(dc, *rc, clip, RGB(14, 14, 16)); Frame(dc, *rc, Mix(Acc(), kBg, 80)); return true; }
        return false;
    }
    // ---- Control Panel (light-only, runs inside Explorer): panes, banner, lines
    if (Has(cls, L"controlpanel") && !Has(cls, L"style")) {
        if (part >= 1 && part <= 3) { Fill(dc, *rc, clip, kBg); return true; }
        if (part == 12 || part == 13 || part == 18) { Fill(dc, *rc, clip, kBg2); return true; }  // command areas, banner
        if (part == 16 || part == 17) { Fill(dc, *rc, clip, Mix(Acc(), kBg, 35)); return true; }  // pane lines
        return false;
    }
    if (Has(cls, L"previewpane") || Has(cls, L"readingpane")) {  // details pane at the bottom
        if (part == 1) { Fill(dc, *rc, clip, kBg2); return true; }
        return false;
    }
    // ---- light command module / banner strip ("Adjust your computer's settings"); Explorer's own is explorer::commandmodule
    if (cls == L"commandmodule" || Has(cls, L"cplcommandmodule")) {
        if (part == 1) { Fill(dc, *rc, clip, kBg2); return true; }  // command bar body ("Organize" strip)
        if ((part >= 3 && part <= 6) && (state == 2 || state == 3)) {  // its buttons: hot / pressed
            GradV(dc, *rc, clip, Mix(Acc(), kBg, 40), Mix(Acc(), kBg, 16));
            Frame(dc, *rc, Mix(Acc(), kBg, 75));
            return true;
        }
        if (part >= 3 && part <= 6) return true;  // normal buttons: no light face
        if (part == 10 || ((part == 8 || part == 9) && state <= 1)) { Fill(dc, *rc, clip, kBg); return true; }
        if (part == 8 || part == 9) { Fill(dc, *rc, clip, Mix(Acc(), kBg, 28)); Frame(dc, *rc, Mix(Acc(), kBg, 70)); return true; }
        return false;
    }
    // ---- classic app controls (light theme) -> dark glossy
    if (Has(cls, L"taskdialog")) {
        if (part == 1 || part == 2) { Fill(dc, *rc, clip, kBg); return true; }    // primary panel
        if (part == 8) { Fill(dc, *rc, clip, kBg2); return true; }                // secondary (button) panel
        return false;
    }
    if (Has(cls, L"button")) {
        if (part == 1) {  // push button: 1 normal 2 hot 3 pressed 4 disabled 5 default
            RECT r = *rc;
            COLORREF top = state == 3 ? Mix(Acc(), kBg, 45) : state == 2 ? Mix(Acc(), RGB(30, 30, 36), 22) : RGB(36, 36, 42);
            COLORREF bot = state == 3 ? Mix(Acc(), kBg, 25) : RGB(16, 16, 19);
            GradV(dc, r, clip, top, bot);
            RECT hl = {r.left + 1, r.top + 1, r.right - 1, r.top + 2};
            Fill(dc, hl, clip, Mix(RGB(255, 255, 255), top, 12));
            Frame(dc, r, state == 4 ? RGB(40, 40, 44) : (state == 2 || state == 3 || state == 5) ? Acc() : RGB(64, 64, 72));
            return true;
        }
        // group box; not in Explorer: the taskbar's "show hidden icons" chevron uses this part too
        if (part == 4 && !gIsExplorer) { Frame(dc, *rc, RGB(52, 52, 58)); return true; }
        return false;
    }
    if (Has(cls, L"tab")) {
        if (part == 9 || part == 10) { Fill(dc, *rc, clip, kBg); Frame(dc, *rc, RGB(44, 44, 50)); return true; }  // pane / body
        if (part >= 1 && part <= 8) {  // tab items: 3 = selected, 2 = hot
            RECT r = *rc;
            Fill(dc, r, clip, state == 3 ? RGB(28, 28, 34) : state == 2 ? Mix(Acc(), kBg, 18) : RGB(18, 18, 22));
            if (state == 3) { RECT t = {r.left, r.top, r.right, r.top + 2}; Fill(dc, t, clip, Acc()); }
            Frame(dc, r, RGB(44, 44, 50));
            return true;
        }
        return false;
    }
    if (Has(cls, L"header")) {
        if (part == 1 || part == 0) {
            RECT r = *rc;
            GradV(dc, r, clip, state == 2 ? Mix(Acc(), kBg, 22) : RGB(28, 28, 33), RGB(16, 16, 19));
            RECT d = {r.right - 1, r.top + 4, r.right, r.bottom - 4};
            Fill(dc, d, clip, RGB(48, 48, 54));
            RECT b = {r.left, r.bottom - 1, r.right, r.bottom};
            Fill(dc, b, clip, Mix(Acc(), kBg, 40));
            return true;
        }
        return false;
    }
    if (Has(cls, L"combobox")) {
        if (part == 4 || part == 5) {  // border / read-only face
            Fill(dc, *rc, clip, kBg2);
            Frame(dc, *rc, state >= 2 && state <= 3 ? Acc() : RGB(64, 64, 72));
            return true;
        }
        return false;
    }
    if (Has(cls, L"edit")) {
        if (part >= 6 && part <= 9) {  // edit borders (the inside uses the window colour)
            Frame(dc, *rc, state == 2 || state == 3 ? Acc() : RGB(64, 64, 72));
            RECT in = *rc;
            InflateRect(&in, -1, -1);
            Frame(dc, in, kBg2);
            return true;
        }
        return false;
    }
    if (Has(cls, L"status")) { Fill(dc, *rc, clip, kBg2); return true; }
    if (Has(cls, L"toolbar")) {
        if (part == 1 && (state == 2 || state == 3 || state == 5 || state == 6)) {
            RECT r = *rc;
            GradV(dc, r, clip, Mix(Acc(), kBg, state == 2 ? 30 : 50), Mix(Acc(), kBg, 14));
            Frame(dc, r, Mix(Acc(), kBg, 80));
            return true;
        }
        return false;
    }
    if (Has(cls, L"window")) {
        if (part == 29) { Fill(dc, *rc, clip, kBg); return true; }  // WP_DIALOG
        return false;
    }
    return false;
}

// ------------------------------------------------------------------ detours
typedef HTHEME(WINAPI* OpenThemeData_t)(HWND, LPCWSTR);
typedef HTHEME(WINAPI* OpenThemeDataEx_t)(HWND, LPCWSTR, DWORD);
typedef HTHEME(WINAPI* OpenThemeDataForDpi_t)(HWND, LPCWSTR, UINT);
typedef HRESULT(WINAPI* DrawThemeBackground_t)(HTHEME, HDC, int, int, LPCRECT, LPCRECT);
typedef HRESULT(WINAPI* DrawThemeBackgroundEx_t)(HTHEME, HDC, int, int, LPCRECT, const DTBGOPTS*);
typedef HRESULT(WINAPI* GetThemeColor_t)(HTHEME, int, int, int, COLORREF*);

static OpenThemeData_t oOpen;
static OpenThemeDataEx_t oOpenEx;
static OpenThemeDataForDpi_t oOpenDpi;
static DrawThemeBackground_t oDraw;
static DrawThemeBackgroundEx_t oDrawEx;
static GetThemeColor_t oColor;

static HTHEME WINAPI MyOpen(HWND h, LPCWSTR c) { HTHEME t = oOpen(h, c); Remember(t, c); return t; }
static HTHEME WINAPI MyOpenEx(HWND h, LPCWSTR c, DWORD f) { HTHEME t = oOpenEx(h, c, f); Remember(t, c); return t; }
static HTHEME WINAPI MyOpenDpi(HWND h, LPCWSTR c, UINT d) { HTHEME t = oOpenDpi(h, c, d); Remember(t, c); return t; }

static HRESULT WINAPI MyDraw(HTHEME t, HDC dc, int p, int s, LPCRECT r, LPCRECT clip) {
    if (Recolor(t, dc, p, s, r, clip)) return S_OK;
    return oDraw(t, dc, p, s, r, clip);
}
static HRESULT WINAPI MyDrawEx(HTHEME t, HDC dc, int p, int s, LPCRECT r, const DTBGOPTS* o) {
    const RECT* clip = (o && (o->dwFlags & DTBG_CLIPRECT)) ? &o->rcClip : nullptr;
    if (Recolor(t, dc, p, s, r, clip)) return S_OK;
    return oDrawEx(t, dc, p, s, r, o);
}
static HRESULT WINAPI MyColor(HTHEME t, int p, int s, int prop, COLORREF* out) {
    HRESULT hr = oColor(t, p, s, prop, out);
    if (On() && SUCCEEDED(hr) && out) {
        if (gSh->log) {
            std::wstring cls = ClassOf(t);
            wchar_t key[200];
            swprintf(key, 200, L"C|%ls|%d|%d|%d|%06X", cls.c_str(), p, s, prop, (unsigned)*out);
            Log(key);
        }
        // backgrounds (TMT_FILLCOLOR / TMT_FILLCOLORHINT) in dark grey -> theme black
        if ((prop == 3802 || prop == 3821) && IsDarkGrey(*out)) *out = kBg;
        // Control Panel runs inside Explorer but only has a light theme
        std::wstring cc = gIsExplorer ? ClassOf(t) : L"";
        bool cpl = gIsExplorer && (Has(cc, L"controlpanel") || Has(cc, L"cpl"));
        // Explorer runs fully dark: any light fill left (Control Panel panes, reading/preview/details panes) -> black,
        // any dark text on it -> light
        if (gIsExplorer && (prop == 3802 || prop == 3821) && Luma(*out) > 190) *out = kBg;
        if (gIsExplorer && (prop == 3803 || prop == 3823) && Luma(*out) < 60) *out = RGB(232, 232, 238);
        if (cpl) {
            int r = GetRValue(*out), g = GetGValue(*out), b = GetBValue(*out);
            int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
            int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
            if ((prop == 3802 || prop == 3821) && Luma(*out) > 150) *out = kBg;
            else if (prop == 3803 && mx - mn > 60) *out = Acc();  // coloured link text -> accent
            else if (prop == 3803 && Luma(*out) < 110) *out = RGB(232, 232, 238);
        }
        // light-theme apps: light fills go dark, dark text goes light
        if (!gIsExplorer) {
            if ((prop == 3802 || prop == 3821) && Luma(*out) > 170) *out = kBg2;
            if ((prop == 3803 || prop == 3823) && Luma(*out) < 110) *out = RGB(232, 232, 238);
        }
    }
    return hr;
}

// Text drawn by themed controls: dark text on our dark faces would vanish, so force it light.
typedef HRESULT(WINAPI* DrawThemeText_t)(HTHEME, HDC, int, int, LPCWSTR, int, DWORD, DWORD, LPCRECT);
typedef HRESULT(WINAPI* DrawThemeTextEx_t)(HTHEME, HDC, int, int, LPCWSTR, int, DWORD, LPRECT, const DTTOPTS*);
static DrawThemeText_t oText;
static DrawThemeTextEx_t oTextEx;

static bool LightTextFor(HTHEME t, int part, int state, COLORREF* out) {
    if (!On() || !oColor) return false;
    COLORREF tc;
    if (FAILED(oColor(t, part, state, 3803, &tc))) tc = RGB(0, 0, 0);
    if (Luma(tc) >= 110) return false;  // already light (dark-mode themes)
    bool disabled = (state == 4 || state == 3) && (Has(ClassOf(t), L"menu") || Has(ClassOf(t), L"button"));
    *out = disabled ? RGB(110, 110, 120) : RGB(235, 235, 240);
    return true;
}
static HRESULT WINAPI MyText(HTHEME t, HDC dc, int p, int s, LPCWSTR txt, int n, DWORD f, DWORD f2, LPCRECT rc) {
    COLORREF c;
    if (oTextEx && rc && LightTextFor(t, p, s, &c)) {
        DTTOPTS o = {};
        o.dwSize = sizeof(o);
        o.dwFlags = DTT_TEXTCOLOR;
        o.crText = c;
        RECT r = *rc;
        return oTextEx(t, dc, p, s, txt, n, f, &r, &o);
    }
    return oText(t, dc, p, s, txt, n, f, f2, rc);
}
static HRESULT WINAPI MyTextEx(HTHEME t, HDC dc, int p, int s, LPCWSTR txt, int n, DWORD f, LPRECT rc, const DTTOPTS* o) {
    COLORREF c;
    if (LightTextFor(t, p, s, &c) && !(o && (o->dwFlags & DTT_TEXTCOLOR) && Luma(o->crText) >= 110)) {
        DTTOPTS cp = {};
        if (o) memcpy(&cp, o, o->dwSize < sizeof(cp) ? o->dwSize : sizeof(cp));
        cp.dwSize = sizeof(cp);
        cp.dwFlags |= DTT_TEXTCOLOR;
        cp.crText = c;
        return oTextEx(t, dc, p, s, txt, n, f, rc, &cp);
    }
    return oTextEx(t, dc, p, s, txt, n, f, rc, o);
}

// GDI: Explorer and the ribbon also fill with hard-coded dark greys.
typedef HBRUSH(WINAPI* CreateSolidBrush_t)(COLORREF);
typedef COLORREF(WINAPI* SetBkColor_t)(HDC, COLORREF);
static CreateSolidBrush_t oBrush;
static SetBkColor_t oBk;

// Dark greys are remapped everywhere in Explorer. White is remapped only on the taskbar thread and only
// when "silhouette icons" is on: icon masks are drawn with a white background colour, so taskbar app
// icons come out as dark silhouettes. Elsewhere white must stay white or icons break.
static DWORD gTrayTid;
static bool IsLightGrey(COLORREF c) {
    BYTE r = GetRValue(c), g = GetGValue(c), b = GetBValue(c);
    return r >= 0xE8 && g >= 0xE8 && b >= 0xE8;
}
static bool Silhouette() { return gSh->taskbarMono && gTrayTid && GetCurrentThreadId() == gTrayTid; }
static HBRUSH WINAPI MyBrush(COLORREF c) {
    if (On() && (IsDarkGrey(c) || (IsLightGrey(c) && Silhouette()))) {
        if (gSh->log) { wchar_t k[32]; swprintf(k, 32, L"S|%06X", (unsigned)c); Log(k); }
        c = kBg;
    }
    return oBrush(c);
}
static COLORREF WINAPI MyBk(HDC dc, COLORREF c) {
    if (On() && (IsDarkGrey(c) || (IsLightGrey(c) && Silhouette()))) c = kBg;
    return oBk(dc, c);
}

// ------------------------------------------------------------------ resources (folder preview art)
typedef HRSRC(WINAPI* FindResourceExW_t)(HMODULE, LPCWSTR, LPCWSTR, WORD);
typedef HRSRC(WINAPI* FindResourceW_t)(HMODULE, LPCWSTR, LPCWSTR);
static FindResourceExW_t oFindEx;
static FindResourceW_t oFind;

static std::wstring ResName(LPCWSTR n) {
    if (IS_INTRESOURCE(n)) return std::to_wstring((ULONG_PTR)n);
    return n ? std::wstring(n) : L"";
}
static std::wstring ModName(HMODULE m) {
    wchar_t path[MAX_PATH] = L"";
    HMODULE base = (HMODULE)((ULONG_PTR)m & ~(ULONG_PTR)3);  // data-file handles have low bits set
    if (!GetModuleFileNameW(base, path, MAX_PATH)) {
        wchar_t mapped[MAX_PATH];
        if (GetMappedFileNameW(GetCurrentProcess(), base, mapped, MAX_PATH)) return mapped;
        return L"?";
    }
    return path;
}
static void LogRes(HMODULE m, LPCWSTR type, LPCWSTR name) {
    if (!gSh || !gSh->log) return;
    std::wstring mod = ModName(m);
    size_t s = mod.find_last_of(L'\\');
    if (s != std::wstring::npos) mod = mod.substr(s + 1);
    Log(L"R|" + mod + L"|" + ResName(type) + L"|" + ResName(name));
}
typedef HGLOBAL(WINAPI* LoadResource_t)(HMODULE, HRSRC);
typedef DWORD(WINAPI* SizeofResource_t)(HMODULE, HRSRC);
static LoadResource_t oLoad;
static SizeofResource_t oSize;
static BYTE* gSelfLo;
static BYTE* gSelfHi;

static bool Ours(HRSRC r) { return (BYTE*)r >= gSelfLo && (BYTE*)r < gSelfHi; }

// imageres.dll (or its .mun) handles seen so far
static HMODULE gImageres[8];
static volatile LONG gImageresN;
static bool IsImageres(HMODULE m) {
    for (LONG i = 0; i < gImageresN; i++)
        if (gImageres[i] == m) return true;
    std::wstring n = ModName(m);
    for (auto& c : n) c = towlower(c);
    if (n.find(L"imageres") == std::wstring::npos) return false;
    LONG i = InterlockedIncrement(&gImageresN) - 1;
    if (i < 8) gImageres[i] = m; else InterlockedDecrement(&gImageresN);
    return true;
}

// After we hand out our group icon, the next RT_ICON lookup on this thread is for one of its images.
static thread_local int tIconFromUs = 0;

static bool ArtOn() { return gSh && gSh->enabled && gSh->folderArt; }

static HRSRC Redirect(HMODULE m, LPCWSTR type, LPCWSTR name, bool* done) {
    *done = false;
    if (!ArtOn() || !IS_INTRESOURCE(type)) return nullptr;
    WORD t = (WORD)(ULONG_PTR)type;
    if (t == 14 && IS_INTRESOURCE(name)) {  // RT_GROUP_ICON
        WORD id = (WORD)(ULONG_PTR)name;
        if ((id == 5 || id == 6) && IsImageres(m)) {
            LONG ci = gSh->colorIndex;
            if (ci < 0 || ci > 5) ci = 0;  // 0..4 colours, 5 = Green Tech
            HRSRC r = oFind(gSelf, MAKEINTRESOURCEW((id == 5 ? 9100 : 9200) + ci), type);
            if (r) { tIconFromUs = 1; *done = true; return r; }
        }
    } else if (t == 2 && IS_INTRESOURCE(name) && ((WORD)(ULONG_PTR)name == 633 || (WORD)(ULONG_PTR)name == 635)) {
        // shell32 bitmaps Control Panel paints with: 633 = white 1x1 pixel stretched over the task pane,
        // 635 = white 64x60 header banner ("Adjust your computer's settings")
        std::wstring mn = ModName(m);
        for (auto& c : mn) c = towlower(c);
        if (mn.find(L"shell32") != std::wstring::npos) {
            HRSRC r = oFind(gSelf, MAKEINTRESOURCEW(9000 + (WORD)(ULONG_PTR)name), type);
            if (r) { *done = true; return r; }
        }
    } else if (t == 3 && tIconFromUs && IsImageres(m)) {  // RT_ICON image of our group
        tIconFromUs = 0;
        HRSRC r = oFind(gSelf, name, type);
        if (r) { *done = true; return r; }
    }
    return nullptr;
}

static HRSRC WINAPI MyFindEx(HMODULE m, LPCWSTR type, LPCWSTR name, WORD lang) {
    bool done;
    HRSRC r = Redirect(m, type, name, &done);
    if (done) return r;
    LogRes(m, type, name);
    return oFindEx(m, type, name, lang);
}
static HRSRC WINAPI MyFind(HMODULE m, LPCWSTR name, LPCWSTR type) {
    bool done;
    HRSRC r = Redirect(m, type, name, &done);
    if (done) return r;
    LogRes(m, type, name);
    return oFind(m, name, type);
}
static HGLOBAL WINAPI MyLoad(HMODULE m, HRSRC r) { return oLoad(Ours(r) ? gSelf : m, r); }
static DWORD WINAPI MySize(HMODULE m, HRSRC r) { return oSize(Ours(r) ? gSelf : m, r); }

// ------------------------------------------------------------------ menus: glossy background
typedef BOOL(WINAPI* SetMenuInfo_t)(HMENU, LPCMENUINFO);
static SetMenuInfo_t oSetMenuInfo;
static BOOL WINAPI MySetMenuInfo(HMENU m, LPCMENUINFO mi) {
    if (On() && mi && (mi->fMask & MIM_BACKGROUND) && mi->hbrBack) {
        LOGBRUSH lb;
        if (GetObjectW(mi->hbrBack, sizeof(lb), &lb) && lb.lbStyle == BS_SOLID &&
            (IsDarkGrey(lb.lbColor) || lb.lbColor == kBg)) {
            MENUINFO copy = *mi;
            if (HBRUSH g = GlossBrush()) copy.hbrBack = g;
            return oSetMenuInfo(m, &copy);
        }
    }
    return oSetMenuInfo(m, mi);
}

// Every popup (context menus, taskbar menu, submenus) passes NtUserTrackPopupMenuEx:
// give it the glossy background right before it opens.
typedef BOOL(WINAPI* NtTrackPopup_t)(HMENU, UINT, int, int, HWND, LPTPMPARAMS);
static NtTrackPopup_t oTrack;
static BOOL WINAPI MyTrack(HMENU m, UINT f, int x, int y, HWND w, LPTPMPARAMS p) {
    if (On() && m && oSetMenuInfo) {
        if (HBRUSH g = GlossBrush()) {
            MENUINFO mi = {};
            mi.cbSize = sizeof(mi);
            mi.fMask = MIM_BACKGROUND | MIM_APPLYTOSUBMENUS;
            mi.hbrBack = g;
            oSetMenuInfo(m, &mi);
        }
    }
    return oTrack(m, f, x, y, w, p);
}

// ------------------------------------------------------------------ taskbar lock
static LRESULT CALLBACK ListProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_WINDOWPOSCHANGING && gSh && gSh->center) {
        WINDOWPOS* wp = (WINDOWPOS*)l;
        if (!(wp->flags & SWP_NOMOVE)) wp->x = gSh->offset;
    }
    return DefSubclassProc(h, m, w, l);
}

static void LockTaskbar() {
    HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr);
    HWND rebar = FindWindowExW(tray, nullptr, L"ReBarWindow32", nullptr);
    HWND sw = FindWindowExW(rebar, nullptr, L"MSTaskSwWClass", nullptr);
    HWND list = FindWindowExW(sw, nullptr, L"MSTaskListWClass", nullptr);
    if (tray) gTrayTid = GetWindowThreadProcessId(tray, nullptr);
    if (list && GetWindowThreadProcessId(list, nullptr) == GetCurrentThreadId())
        SetWindowSubclass(list, ListProc, 0x4E42, 0);
}

// ------------------------------------------------------------------ init
// Undocumented uxtheme exports (Windows 10 1903+), the same ones Notepad++ and Explorer use.
typedef int(WINAPI* SetPreferredAppMode_t)(int);             // #135: 0 default, 1 allow dark, 2 force dark
typedef void(WINAPI* FlushMenuThemes_t)();                    // #136
typedef BOOL(WINAPI* AllowDarkModeForWindow_t)(HWND, BOOL);  // #133
static SetPreferredAppMode_t pSetAppMode;
static FlushMenuThemes_t pFlushMenus;
static AllowDarkModeForWindow_t pAllowDarkWnd;

// Never touch games, emulators, anti-cheat or system UI processes.
static bool Excluded(const std::wstring& exe) {
    static const wchar_t* skip[] = {
        L"hd-player.exe", L"hd-agent.exe", L"bluestacks.exe", L"dnplayer.exe", L"ldplayer.exe", L"memu.exe",
        L"nox.exe", L"noxvmhandle.exe", L"androidemulatoren.exe", L"androidemulatorex.exe", L"androidemulator.exe",
        L"logonui.exe", L"lockapp.exe", L"dwm.exe", L"consent.exe", L"credentialuibroker.exe",
        L"easyanticheat.exe", L"beservice.exe", L"vgc.exe", L"steam.exe", L"epicgameslauncher.exe",
        L"neonblack.exe", L"bdneon.exe", L"bdneon32.exe", L"bdneon-setup.exe",
        // drawing / screenshot / video apps paint their own canvas and tools: theme colours only get in the way
        L"lightshot.exe", L"mspaint.exe", L"paintdotnet.exe", L"photoshop.exe", L"gimp-2.10.exe", L"gimp.exe",
        L"krita.exe", L"sharex.exe", L"greenshot.exe", L"snippingtool.exe", L"obs64.exe", L"obs32.exe",
        L"blender.exe", L"inkscape.exe", L"coreldrw.exe", L"illustrator.exe", L"afterfx.exe", L"premiere pro.exe"};
    for (auto s : skip)
        if (exe == s) return true;
    // the user's own list: HKCU\Software\NeonBlack  ExcludeApps = "app1.exe;app2.exe"
    wchar_t buf[2048];
    DWORD sz = sizeof(buf);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\NeonBlack", L"ExcludeApps", RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) {
        std::wstring list = L";" + std::wstring(buf) + L";";
        for (auto& c : list) c = towlower(c);
        if (list.find(L";" + exe + L";") != std::wstring::npos) return true;
    }
    return false;
}

static void Init() {
    wchar_t path[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring exe = path;
    exe = exe.substr(exe.find_last_of(L'\\') + 1);
    for (auto& c : exe) c = towlower(c);
    if (Excluded(exe)) return;  // stays loaded but does nothing here
    gIsExplorer = exe == L"explorer.exe";

    HANDLE map = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, kSharedName);
    if (map) gSh = (Shared*)MapViewOfFile(map, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(Shared));
    if (!gSh) return;
    if (gIsExplorer) gSh->loadedVersion = kHookVersion;

    HMODULE pin;  // stay loaded after the window hook is removed
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, (LPCWSTR)&Init, &pin);
    gClasses = new std::unordered_map<HTHEME, std::wstring>();
    gSeen = new std::unordered_set<std::wstring>();

    if (gIsExplorer) LockTaskbar();

    HMODULE ux = GetModuleHandleW(L"uxtheme.dll");
    if (!ux) ux = LoadLibraryW(L"uxtheme.dll");
    pSetAppMode = (SetPreferredAppMode_t)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(135));
    pFlushMenus = (FlushMenuThemes_t)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(136));
    pAllowDarkWnd = (AllowDarkModeForWindow_t)(void*)GetProcAddress(ux, MAKEINTRESOURCEA(133));
    MODULEINFO mi;
    if (GetModuleInformation(GetCurrentProcess(), gSelf, &mi, sizeof(mi))) {
        gSelfLo = (BYTE*)mi.lpBaseOfDll;
        gSelfHi = gSelfLo + mi.SizeOfImage;
    }
    PendingHook hs[16] = {};
    int ok = 0;
    ok += PrepareHook((void*)GetProcAddress(ux, "DrawThemeText"), (void*)MyText, (void**)&oText, hs[13]);
    ok += PrepareHook((void*)GetProcAddress(ux, "DrawThemeTextEx"), (void*)MyTextEx, (void**)&oTextEx, hs[14]);
    if (!hs[14].target) hs[13].target = nullptr;  // DrawThemeText is rerouted through DrawThemeTextEx
    HMODULE w32u = GetModuleHandleW(L"win32u.dll");
    if (w32u) ok += PrepareHook((void*)GetProcAddress(w32u, "NtUserTrackPopupMenuEx"), (void*)MyTrack, (void**)&oTrack, hs[15]);
    ok += PrepareHook((void*)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetMenuInfo"), (void*)MySetMenuInfo,
                      (void**)&oSetMenuInfo, hs[12]);
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    ok += PrepareHook((void*)GetProcAddress(k32, "FindResourceExW"), (void*)MyFindEx, (void**)&oFindEx, hs[8]);
    ok += PrepareHook((void*)GetProcAddress(k32, "FindResourceW"), (void*)MyFind, (void**)&oFind, hs[9]);
    ok += PrepareHook((void*)GetProcAddress(k32, "LoadResource"), (void*)MyLoad, (void**)&oLoad, hs[10]);
    ok += PrepareHook((void*)GetProcAddress(k32, "SizeofResource"), (void*)MySize, (void**)&oSize, hs[11]);
    // only switch the resource swap on when all four resource hooks are in
    if (!(hs[8].target && hs[9].target && hs[10].target && hs[11].target))
        for (int i = 8; i < 12; i++) hs[i].target = nullptr;
    if (gIsExplorer) {  // the hard-coded grey fills only matter in Explorer; leave other apps' own drawing alone
        HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
        ok += PrepareHook((void*)GetProcAddress(gdi, "CreateSolidBrush"), (void*)MyBrush, (void**)&oBrush, hs[6]);
        ok += PrepareHook((void*)GetProcAddress(gdi, "SetBkColor"), (void*)MyBk, (void**)&oBk, hs[7]);
    }
    ok += PrepareHook((void*)GetProcAddress(ux, "OpenThemeData"), (void*)MyOpen, (void**)&oOpen, hs[0]);
    ok += PrepareHook((void*)GetProcAddress(ux, "OpenThemeDataEx"), (void*)MyOpenEx, (void**)&oOpenEx, hs[1]);
    ok += PrepareHook((void*)GetProcAddress(ux, "OpenThemeDataForDpi"), (void*)MyOpenDpi, (void**)&oOpenDpi, hs[2]);
    ok += PrepareHook((void*)GetProcAddress(ux, "DrawThemeBackground"), (void*)MyDraw, (void**)&oDraw, hs[3]);
    ok += PrepareHook((void*)GetProcAddress(ux, "DrawThemeBackgroundEx"), (void*)MyDrawEx, (void**)&oDrawEx, hs[4]);
    ok += PrepareHook((void*)GetProcAddress(ux, "GetThemeColor"), (void*)MyColor, (void**)&oColor, hs[5]);
    CommitHooks(hs, 16);
    if (gIsExplorer) gSh->hooksInstalled = ok;
}

// ------------------------------------------------------------------ dark mode for classic apps
static int gAppMode = -1;

static void SyncAppMode() {
    if (!pSetAppMode || gIsExplorer) return;
    int want = On() ? 2 : 0;
    if (want == gAppMode) return;
    gAppMode = want;
    pSetAppMode(want);
    if (pFlushMenus) pFlushMenus();
}

// Menu bar ("File Edit View"): Windows sends these undocumented messages so it can be drawn by the app.
#define WM_UAHDRAWMENU 0x0091
#define WM_UAHDRAWMENUITEM 0x0092
struct UAHMENU { HMENU hmenu; HDC hdc; DWORD dwFlags; };
union UAHMENUITEMMETRICS { struct { DWORD cx, cy; } rgsizeBar[2]; struct { DWORD cx, cy; } rgsizePopup[4]; };
struct UAHMENUPOPUPMETRICS { DWORD rgcx[4]; DWORD fUpdateMaxWidths : 2; };
struct UAHMENUITEM { int iPosition; UAHMENUITEMMETRICS umim; UAHMENUPOPUPMETRICS umpm; };
struct UAHDRAWMENUITEM { DRAWITEMSTRUCT dis; UAHMENU um; UAHMENUITEM umi; };

static RECT MenuBarRect(HWND h) {
    MENUBARINFO mbi = {sizeof(mbi)};
    RECT r = {};
    if (!GetMenuBarInfo(h, OBJID_MENU, 0, &mbi)) return r;
    RECT wr;
    GetWindowRect(h, &wr);
    r = mbi.rcBar;
    OffsetRect(&r, -wr.left, -wr.top);
    return r;
}

static LRESULT CALLBACK MenuBarProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (!On()) return DefSubclassProc(h, m, w, l);
    switch (m) {
    case WM_UAHDRAWMENU: {
        UAHMENU* um = (UAHMENU*)l;
        RECT r = MenuBarRect(h);
        Fill(um->hdc, r, nullptr, kBg);
        return TRUE;
    }
    case WM_UAHDRAWMENUITEM: {
        UAHDRAWMENUITEM* d = (UAHDRAWMENUITEM*)l;
        wchar_t text[256] = L"";
        MENUITEMINFOW mii = {sizeof(mii)};
        mii.fMask = MIIM_STRING;
        mii.dwTypeData = text;
        mii.cch = 255;
        GetMenuItemInfoW(d->um.hmenu, d->umi.iPosition, TRUE, &mii);
        RECT r = d->dis.rcItem;
        UINT st = d->dis.itemState;
        bool hot = (st & ODS_HOTLIGHT) || (st & ODS_SELECTED);
        if (hot) {
            GradV(d->um.hdc, r, nullptr, Mix(Acc(), kBg, 62), Mix(Acc(), kBg, 26));
            RECT t = {r.left, r.top, r.right, r.top + 1};
            Fill(d->um.hdc, t, nullptr, Mix(RGB(255, 255, 255), Acc(), 40));
        } else {
            Fill(d->um.hdc, r, nullptr, kBg);
        }
        SetBkMode(d->um.hdc, TRANSPARENT);
        SetTextColor(d->um.hdc, (st & (ODS_GRAYED | ODS_DISABLED)) ? RGB(110, 110, 120) : RGB(235, 235, 240));
        UINT f = DT_CENTER | DT_SINGLELINE | DT_VCENTER;
        if (st & ODS_NOACCEL) f |= DT_HIDEPREFIX;
        DrawTextW(d->um.hdc, text, -1, &r, f);
        return TRUE;
    }
    case WM_NCPAINT:
    case WM_NCACTIVATE: {
        LRESULT res = DefSubclassProc(h, m, w, l);
        RECT r = MenuBarRect(h);  // hide the light line Windows draws under the menu bar
        if (r.bottom > r.top) {
            HDC dc = GetWindowDC(h);
            RECT line = {r.left, r.bottom, r.right, r.bottom + 1};
            Fill(dc, line, nullptr, kBg);
            ReleaseDC(h, dc);
        }
        return res;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, MenuBarProc, id);
        break;
    }
    return DefSubclassProc(h, m, w, l);
}

// First time we see a window of a classic app: dark title bar, menu bar painting, dark common controls.
static void ThemeWindow(HWND hwnd) {
    if (!hwnd || GetPropW(hwnd, L"NeonBlackSeen")) return;
    SetPropW(hwnd, L"NeonBlackSeen", (HANDLE)1);
    wchar_t cls[64] = L"";
    GetClassNameW(hwnd, cls, 64);
    if (GetAncestor(hwnd, GA_ROOT) == hwnd) {
        BOOL dark = TRUE;
        typedef HRESULT(WINAPI * Dwm_t)(HWND, DWORD, LPCVOID, DWORD);
        static Dwm_t dwm = (Dwm_t)(void*)GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute");
        if (dwm) dwm(hwnd, 20, &dark, sizeof(dark));
        if (pAllowDarkWnd) pAllowDarkWnd(hwnd, TRUE);
        if (GetMenu(hwnd)) {
            SetWindowSubclass(hwnd, MenuBarProc, 0x4E43, 0);
            SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        }
        // the app opened its themes before we were loaded: make every control open them again through us
        EnumChildWindows(hwnd, [](HWND c, LPARAM) -> BOOL {
            if (GetWindowThreadProcessId(c, nullptr) == GetCurrentThreadId()) SendMessageW(c, WM_THEMECHANGED, 0, 0);
            return TRUE;
        }, 0);
        SendMessageW(hwnd, WM_THEMECHANGED, 0, 0);
        RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
        return;
    }
    static const wchar_t* explorerStyle[] = {L"Edit", L"RICHEDIT50W", L"RichEdit20W", L"ScrollBar", L"SysListView32",
                                             L"SysTreeView32", L"Button"};
    for (auto c : explorerStyle)
        if (!_wcsicmp(cls, c)) {
            if (pAllowDarkWnd) pAllowDarkWnd(hwnd, TRUE);
            SetWindowTheme(hwnd, L"DarkMode_Explorer", nullptr);
            return;
        }
    if (!_wcsicmp(cls, L"ComboBox")) {
        if (pAllowDarkWnd) pAllowDarkWnd(hwnd, TRUE);
        SetWindowTheme(hwnd, L"DarkMode_CFD", nullptr);
    }
}

extern "C" __declspec(dllexport) LRESULT CALLBACK NbGetMsgProc(int code, WPARAM w, LPARAM l) {
    if (InterlockedCompareExchange(&gInit, 1, 0) == 0) Init();
    if (code >= 0 && gSh && !gIsExplorer && gClasses) {  // gClasses: Init ran fully (not an excluded process)
        SyncAppMode();
        if (On()) {
            MSG* msg = (MSG*)l;
            if (msg && msg->hwnd) {
                ThemeWindow(GetAncestor(msg->hwnd, GA_ROOT));
                ThemeWindow(msg->hwnd);
            }
        }
    }
    if (gSh && gIsExplorer) gSh->loadedVersion = kHookVersion;  // also answers a re-inject after NeonBlack.exe restarts
    return CallNextHookEx(nullptr, code, w, l);
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) { gSelf = h; DisableThreadLibraryCalls(h); }
    return TRUE;
}
