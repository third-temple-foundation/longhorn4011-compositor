# Longhorn 4011 Plex Desktop Compositor

Pure C99 Win32 desktop compositor built from reverse-engineered **Windows Longhorn Build 4011 (`6.0.4011.0`)** binaries (`DCE.DLL`, `MILRender.dll`, `SHELL32.DLL` ord `#233` / `SidebarData.exe`, `plex.msstyles`, and `INSTALL.WIM`). Zero mock assets, zero third-party frameworks, zero static `d3d9.lib` / `dwmapi.lib` / `winmm.lib` imports.

## What's Inside (All 5 Authentic Features)
1. **Real Win32 Input Forwarding + Auto-Clamp + 4-Edge Resize:** Click, type, right-click, and scroll directly inside live captured Win32 windows (`PostMessageW`), drag any of the 4 edges/corners to resize (syncs back via `SetWindowPos`), and auto-clamps captured windows inside the workspace.
2. **Authentic Longhorn Sidebar (`RSF1` PNGs + `lh_sidebardata.exe`):** Rendered from 9 real `RSF1` BLOB PNGs extracted from `plex.msstyles` (including the iconic Bull-head analog clock `res 353` + glass overlay `res 354`). Live CPU %, RAM %, uptime, and `%USERPROFILE%\Desktop` files are pushed every second from out-of-process `bin\lh_sidebardata.exe` over `WM_COPYDATA` (`dwData = 0x400`), matching `SHELL32.DLL` ord `#233`.
3. **Authentic Plex Start Menu + Real App Icons (`HICON`):** Composed from 7 real `StartPanel` bitmaps (`plex.msstyles` `NORMALBLUE`), displays your real Windows username, launches real apps (`PowerShell`, `cmd`, `Notepad`, `Explorer`, `Calculator`), and extracts real 16x16 `HICON`s with two-pass alpha recovery for every titlebar & taskbar button.
4. **240 Hz Delta-Time `DCE.DLL` / `UXDESK` D3D9 Animations:** QPC-timed ease-out open/restore fade+scale, ease-in minimize/close, and velocity-damped 3D perspective quad tilt when dragging horizontally.
5. **Authentic Build 4011 Cursors & System Sounds:** 5 real `.cur` cursors and 5 real `.wav` system sounds carved straight from Build 4011 `INSTALL.WIM`, played via dynamically loaded `winmm.dll!PlaySoundA`.
<img width="1280" height="698" alt="image" src="https://github.com/user-attachments/assets/d1740aab-1528-4e7e-a4ee-210eaa18db92" />

## Run on Windows 11 (PowerShell 5.1)
```powershell
.\bin\lh_compositor.exe
```
Optional: compile from source with `.\build.bat`, or attach an out-of-process IPC client with `.\bin\lh_client.exe`.

## Hotkeys (Function Keys — Normal Typing Goes Straight to Focused App!)
| Key | Action |
|---|---|
| `F1` | Toggle **D3D9 Hardware** / **GDI Software (`CreateDIBSection`+`BitBlt`)** |
| `F2` / `Alt+Tab` | Cycle focused window |
| `F3` | Rescan real Win32 windows |
| `F4` | Toggle DCE/UXDESK D3D9 animations |
| `F5` | Toggle Longhorn Sidebar |
| `F6` | Toggle VSync (240 Hz lock vs Uncapped) |
| `F7` | Toggle top HUD bar |
| `F8` | Toggle sound mute |
| `F9` / `F10` | Focused window alpha - / + |
| `F11` | Toggle Borderless Fullscreen |
| `Esc` | Close Start Menu (or exit compositor) |
