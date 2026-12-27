# Longhorn Build 4011 (6.0.4011.0) Authentic Plex Desktop Shell — Phase 4 & 5

Pure C99 Win32 desktop shell and out-of-process compositor modeled on our reverse engineering of Windows Longhorn Build 4011 (`DCE.DLL`, `UXDESK.DLL`, `MILRender.dll`, `SHELL32.DLL` ord `#233` / `SidebarData.exe`, `plex.msstyles`, `msgina.dll`, `Microsoft.Windows.Client.dll`, and `WINDOWS\system32\WinFS\schema\*_gen.txt`).

Zero external frameworks or runtimes. Links only standard Windows DLLs (`user32`, `gdi32`, `kernel32`, `shell32`, `advapi32`), with `d3d9.dll`, `dwmapi.dll`, `winmm.dll`, and `wininet.dll` loaded dynamically via `LoadLibraryA`.

---

## Quick Start (Windows 11 / PowerShell 5.1)

```powershell
# Run directly (pre-built x64 binaries included in bin\):
.\bin\lh_compositor.exe

# Optional: launch out-of-process Named Pipe IPC client demo in a second window:
.\bin\lh_client.exe

# Optional: rebuild from source (auto-detects MSVC cl.exe or MinGW-w64 gcc.exe):
.\build.bat
```

---

## Hotkeys

| Key | Action |
|---|---|
| **F1** | Toggle **Direct3D 9** hardware renderer / **GDI Software Rasterizer** (`CreateDIBSection` + `BitBlt`) |
| **F2** | Open / close **Longhorn 4011 Plex Shell Properties** (Settings Panel, auto-saved to `lh_compositor.ini`) |
| **F3** | Rescan live Win32 windows (also auto-scans every 2 seconds) |
| **F4** | Toggle window animations (custom 240 Hz QPC ease/tilt addition) |
| **F5** | Show / hide right-docked **Longhorn Sidebar** |
| **F6** | Cycle frame pacing: **VSync (240 Hz Lock, default)** / **Uncapped** / **60 FPS Cap** |
| **F7** | Show / hide top-left HUD bar |
| **F8** | Mute / unmute Build 4011 system sounds |
| **F9 / F10** | Decrease / increase focused window opacity |
| **F11** | Toggle **Borderless Fullscreen Shell Mode** (reversibly hides Windows taskbar; always restored on exit/crash; never touches registry) |
| **Ctrl+F** | Open **WinFS Schema Local Search** |
| **Alt+Tab** | Cycle focused window |
| **Esc** | Close topmost menu/dialog, or open authentic `msgina.dll` **Turn Off / Exit** dialog |

---

## Authentic Build 4011 Assets Included (`assets/` — 105 files)

Every visual, icon, cursor, and sound asset was extracted directly from our Build 4011 (`6.0.4011.0`) `INSTALL.WIM` and `plex.msstyles`:
- **50 Plex / RSF1 / `msgina.dll` bitmaps:** Window chrome (`230/238/239/240`), caption buttons (`232-267`), Taskbar & Tray (`202/289/301/312`), StartPanel (`175-186`), Popup Context Menu (`276-280`), Sidebar RSF1 PNGs (`315-371`, including bull-head `CLOCKBACKGROUND 353` + `CLOCKGLASS 354`), and `msgina.dll` Turn Off dialog (`20142` & `20150`).
- **14 Authentic 48x48 32-bpp Shell Icons:** `explorer.exe` (`g100` My Computer), `mydocs.dll` (`g100` My Documents), `SHELL32.DLL` (`g18` Network, `g32/33` Recycle Bin empty/full, `g137` Control Panel, `g4` Folder, `g1` Document, `g23` Search, `g25` Run, `g28` Shut Down, `g45` Log Off, `g274` Settings, `g16` Desktop).
- **8 Authentic Wallpapers:** `Bliss.bmp` (1280x1024 Longhorn M4 Build gold orb, `0x418A`) + `Ascent`, `Autumn`, `Azul`, `Crystal`, `Red Moon Desert`, `Ripple`, `Vortec Space`.
- **10 Authentic 48x48 User Account Pictures:** `astronaut`, `airplane`, `cat`, `chess`, `dog`, `frog`, `guitar`, `skater`, `snowflake`, `guest`.
- **3 Authentic Cursor Schemes (15 `.cur` files):** Longhorn Default, 3D White, and Large.
- **8 Authentic System Sounds (`.wav`):** Startup, Menu Command, Minimize, Restore, Ding, Logoff, Balloon, Critical Stop.

---

## Verified Build 4011 Behavior vs. Our Own Additions

- **Verified Original 4011 Specs Used:** `DCE.DLL` D3D9 4-vertex quad loop (`Direct3DCreate9(0x1F)`), `MILRender.dll` `CreateDIBSection` + `BitBlt` software fallback, `SHELL32.DLL` ord `#233` / `SidebarData.exe` out-of-process `WM_COPYDATA (0x400)` telemetry, `Microsoft.Windows.Client.dll` verified Sidebar tiles (`ClockTile`, `DigClockTile`, `SearchTile`, `SlideShow`), `plex.msstyles` `NORMALBLUE` metrics/9-slice margins, `msgina.dll` Logoff bitmaps, and `WINDOWS\system32\WinFS\schema\*_gen.txt` table classifications.
- **Our Own Additions (clearly labeled in Settings & docs):** 240 Hz QPC ease/tilt window animations (original Build 4011 `DCE.DLL` did not yet have animations), optional window shadow toggle, `PW_RENDERFULLCONTENT` live Win32 capture, reversible fullscreen Windows taskbar hiding, persistent `lh_compositor.ini` Properties panel, and pure-C local file indexer modeled on the verified WinFS schema tables (instead of running Yukon SQL Server).
