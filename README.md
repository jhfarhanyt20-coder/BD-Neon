# BD Neon

A black, glossy **gaming theme for Windows 10** — written in C++ (Win32 + GDI+), no third-party
theme engine, no patched system files. Five accent colours: **Red, Blue, Purple, Green, Cyan**, plus the **Green Tech** style (lime green, chamfered tech icons, circuit wallpaper, angular cursors). The busy cursor counts the seconds (1, 2, 3 ... 60) inside its spinning ring.

> বাংলা: Windows 10-এর জন্য কালো, গ্লসি গেমিং থিম। ডাবল ক্লিক করলেই সব বসে যায়, আর
> এক ক্লিকে আগের থিমে ফেরত যাওয়া যায়। কোনো system file বদলায় না।

## Install

1. Download **`BDNeon-Setup.exe`** from [Releases](../../releases).
2. Double-click it, allow the admin prompt, press **OK**.
3. Wait ~20 s while Explorer blinks once. Done.

The setup makes a **System Restore point** first and backs up your current look (first install only).
To undo everything: Desktop → **BD Neon - Restore Old Theme**.

## What it changes

| Area | What you get |
|---|---|
| Desktop | hexagon wallpaper with a neon slash (optional animated version for Lively Wallpaper), big clock + date + weather widget (Open-Meteo, no key) |
| Taskbar | icons centred and **locked** in the middle (no jump when apps open), optional transparent taskbar, accent colour |
| Cursors | 15 neon cursors, animated busy/working ring |
| File Explorer | black panes, accent selection/hover, red drive bars, glossy scrollbars, themed tooltips |
| Menus | glossy black right-click menus (desktop, taskbar, every app), accent hover |
| Icons | Neon folders everywhere — **even folders with files inside, thumbnails stay on** — special folders, drives, This PC, Network, Recycle Bin, Quick access, file types (JPG, PNG, GIF, WEBP, ZIP, RAR, 7Z, PDF, TXT, MP4, MKV, MP3) |
| All apps | dark menus, menu bars, dialogs, buttons, lists, tabs, message boxes; Task Manager and other admin apps via a small admin helper |
| App icons | every shortcut on the Desktop, in the Start Menu and pinned to the taskbar gets its icon recoloured in the theme colour; new installs are picked up within a minute |
| Taskbar | optional silhouette app icons |
| 32-bit apps | a 32-bit hook (BDNeon32.exe + neonhook32) themes 32-bit programs too |
| Browsers | Chrome / Brave accent colour (BrowserThemeColor policy) |
| Game mode | when an Android emulator (BlueStacks, MSI App Player, LDPlayer, MEmu, Nox, GameLoop) runs, the normal look comes back and nothing is injected into games |

Settings: open **BD Neon** on the Desktop (or the tray icon).

## How it works (no system files touched)

- `BDNeon.exe` — settings window, tray, widget, applies looks, keeps the taskbar centred.
- `neonhook_vN.dll` — loaded into GUI apps with `SetWindowsHookEx`; small x64 inline hooks on
  `uxtheme` (DrawThemeBackground/Text, GetThemeColor), `NtUserTrackPopupMenuEx`, `SetMenuInfo` and
  resource lookups (to swap Explorer's yellow folder-preview plates for ours). Uses Windows'
  own dark-mode APIs for classic apps and paints menu bars via `WM_UAHDRAWMENU`.
- Admin helper — the same exe with `--hooker`, started by a logon task with highest privileges.
- Everything is per-user registry + files under `%LOCALAPPDATA%\Microsoft\Windows\Themes\NeonBlack`,
  plus two admin-only items (generic folder icon in HKLM, the helper task). Restore removes all of it.

Games, emulators, anti-cheat and system UI processes are on an exclusion list and are never hooked.

## Build from source

Requirements: Python 3 + Pillow, MinGW-w64 (64-bit g++ and windres), Visual Studio C++ Build Tools (x86, for the 32-bit parts).

```powershell
pip install pillow
powershell -ExecutionPolicy Bypass -File build.ps1
```

Output: `out\BDNeon-Setup.exe`. When you change the hook dll, bump the three version lines in
`app\neonshared.h` (a loaded dll can't be replaced while Explorer runs).

## Limits

- Windows 10 x64. UWP apps (Settings, Calculator) keep their own look.
- Start menu folder icons stay Windows' own (the Start menu is a sandboxed app with its own icon cache).
- Apps that draw their own UI (Chromium/Electron apps such as Chrome, VS Code) keep their insides; drawing/screenshot apps are excluded on purpose.
- To keep an app out of BD Neon: add it to `HKCU\Software\NeonBlack\ExcludeApps` (`app1.exe;app2.exe`).
- Big Windows updates can change internals; if something looks wrong, use *Restore Old Theme*.

## License

[MIT](LICENSE) — use it, change it, share it. Keep the copyright notice.
