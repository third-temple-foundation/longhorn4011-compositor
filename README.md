# Longhorn Build 4011 (6.0.4011.0) Authentic Plex Desktop Shell — Phase 4 & 5

Pure C99 Win32 desktop shell and out-of-process compositor modeled on our reverse engineering of Windows Longhorn Build 4011 (`DCE.DLL`, `UXDESK.DLL`, `MILRender.dll`, `SHELL32.DLL` ord `#233` / `SidebarData.exe`, `plex.msstyles`, `msgina.dll`, `Microsoft.Windows.Client.dll`, and `WINDOWS\system32\WinFS\schema\*_gen.txt`).

Zero external frameworks or runtimes. Links only standard Windows DLLs (`user32`, `gdi32`, `kernel32`, `shell32`, `advapi32`), with `d3d9.dll`, `dwmapi.dll`, `winmm.dll`, and `wininet.dll` loaded dynamically via `LoadLibraryA`.

## What's Inside

1. **Real Win32 input forwarding, auto-clamp, and 4-edge resize:** click, type, right-click, and scroll inside live captured windows (`PostMessageW`), resize from any edge or corner (synced back via `SetWindowPos`), with captured windows kept inside the workspace.
2. **Longhorn Sidebar (`RSF1` PNGs + `lh_sidebardata.exe`):** rendered from 9 `RSF1` BLOB PNGs from `plex.msstyles`, including the bull-head analog clock (`res 353`) and glass overlay (`res 354`). CPU %, RAM %, uptime, and `%USERPROFILE%\Desktop` files are pushed every second by `bin\lh_sidebardata.exe` over `WM_COPYDATA` (`dwData = 0x400`), matching `SHELL32.DLL` ord `#233`.
3. **Plex Start Menu and real app icons (`HICON`):** built from `plex.msstyles` `NORMALBLUE` `StartPanel` bitmaps, shows your Windows username, launches real apps (PowerShell, cmd, Notepad, Explorer, Calculator), and extracts 16x16 icons with two-pass alpha recovery for titlebars and taskbar buttons.
4. **240 Hz delta-time D3D9 animations (our own addition):** QPC-timed open/restore fade and scale, minimize/close easing, and velocity-damped 3D tilt while dragging.
5. **Build 4011 cursors and system sounds:** `.cur` and `.wav` files from `INSTALL.WIM`, played through dynamically loaded `winmm.dll!PlaySoundA`.

<img width="1280" height="698" alt="Longhorn 4011 Plex Desktop Compositor" src="https://github.com/user-attachments/assets/fd25590b-e41d-4642-8439-ea0afa5f6316" />

### Showcases
<table>
  <tr>
    <td width="50%" valign="top">
      <a href="./workspacelonghorn4011phase5_shotsshot_start.bmp">
        <img src="./workspacelonghorn4011phase5_shotsshot_start.bmp" width="100%" alt="Start Menu & Compositor" />
      </a>
      <p><strong>01 · Start Menu &amp; Compositor Shell</strong><br/>
      <code>./workspacelonghorn4011phase5_shotsshot_start.bmp</code></p>
      <details>
        <summary>Inspect Shot Details</summary>
        <ul>
          <li><strong>Source modules:</strong> <code>start_menu.c</code>, <code>compositor.c</code>, <code>sidebar.c</code></li>
          <li><strong>What to verify:</strong> Start menu alignment above the taskbar, tray width/clock spacing, and clean HUD readout without overlapping captured windows.</li>
        </ul>
      </details>
    </td>
    <td width="50%" valign="top">
      <a href="./workspacelonghorn4011phase5_shotsshot_ctx.bmp">
        <img src="./workspacelonghorn4011phase5_shotsshot_ctx.bmp" width="100%" alt="Context Menu & Desktop Icons" />
      </a>
      <p><strong>02 · Context Menu &amp; Desktop Icons</strong><br/>
      <code>./workspacelonghorn4011phase5_shotsshot_ctx.bmp</code></p>
      <details>
        <summary>Inspect Shot Details</summary>
        <ul>
          <li><strong>Source modules:</strong> <code>desktop_icons.c</code>, <code>plex_chrome.c</code></li>
          <li><strong>What to verify:</strong> Crisp 9-slice / bitmap borders on popup menus, readable icon labels, and accurate hit/selection boundaries.</li>
        </ul>
      </details>
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <a href="./workspacelonghorn4011phase5_shotsshot_settings.bmp">
        <img src="./workspacelonghorn4011phase5_shotsshot_settings.bmp" width="100%" alt="Settings Panel" />
      </a>
      <p><strong>03 · Longhorn 4011 Properties (<code>F2</code>)</strong><br/>
      <code>./workspacelonghorn4011phase5_shotsshot_settings.bmp</code></p>
      <details>
        <summary>Inspect Shot Details</summary>
        <ul>
          <li><strong>Source modules:</strong> <code>lh_settings.c</code>, <code>lh_media.c</code></li>
          <li><strong>What to verify:</strong> Controls for renderer backend, frame pacing, animations, cursor schemes, system sounds, wallpapers, and user account pictures persisting to <code>lh_compositor.ini</code>.</li>
        </ul>
      </details>
    </td>
    <td width="50%" valign="top">
      <a href="./workspacelonghorn4011phase5_shotsshot_winfs.bmp">
        <img src="./workspacelonghorn4011phase5_shotsshot_winfs.bmp" width="100%" alt="WinFS Search" />
      </a>
      <p><strong>04 · WinFS Schema Local Search (<code>Ctrl+F</code>)</strong><br/>
      <code>./workspacelonghorn4011phase5_shotsshot_winfs.bmp</code></p>
      <details>
        <summary>Inspect Shot Details</summary>
        <ul>
          <li><strong>Source modules:</strong> <code>winfs_search.c</code></li>
          <li><strong>What to verify:</strong> Search input focus, result layout, and local indexing behavior without external database dependencies.</li>
        </ul>
      </details>
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <a href="./workspacelonghorn4011phase5_shotsshot_logoff.bmp">
        <img src="./workspacelonghorn4011phase5_shotsshot_logoff.bmp" width="100%" alt="Logoff & Turn Off Dialog" />
      </a>
      <p><strong>05 · Turn Off / Exit Dialog (<code>Esc</code>)</strong><br/>
      <code>./workspacelonghorn4011phase5_shotsshot_logoff.bmp</code></p>
      <details>
        <summary>Inspect Shot Details</summary>
        <ul>
          <li><strong>Source modules:</strong> <code>logoff_dialog.c</code>, <code>tray_info.c</code></li>
          <li><strong>What to verify:</strong> Modal centering, button states, and clean dismissal/exit behavior.</li>
        </ul>
      </details>
    </td>
    <td width="50%" valign="top">
      <p><strong>Asset &amp; Branch Notes</strong></p>
      <ul>
        <li>These 5 <code>.bmp</code> captures show the Phase 5 build, which uses the 105 extracted Build 4011 assets in <code>assets/</code>.</li>
        <li>Phase 5 development happens on <code>lh_compositor-p5</code>. As of 2026-12-28, <code>main</code> carries the same source, assets, binaries, and captures.</li>
      </ul>
    </td>
  </tr>
</table>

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

---

## Changelog

### Phase 4 & 5 (2026-12-27)

Changes since the initial commit ([`6228a0a`](https://github.com/third-temple-foundation/longhorn4011-compositor/commit/6228a0af36d2137106ae8fba50adf1697d874440)):

**Added**
- Properties panel (`F2`) saved to `lh_compositor.ini`: `lh_settings.{c,h}`
- Desktop icons: `desktop_icons.{c,h}`
- Tray information: `tray_info.{c,h}`
- Turn Off / Exit dialog (`Esc`): `logoff_dialog.{c,h}`
- WinFS schema local search (`Ctrl+F`): `winfs_search.{c,h}`
- Assets: shell icons, user account pictures, wallpaper set, `msgina.dll` dialog bitmaps, 3D White and Large cursor schemes, and Logoff, Balloon, and Critical Stop sounds
- Five Phase 5 screen captures

**Updated**
- Shell and compositor: `compositor.{c,h}`, `main.c`, `start_menu.{c,h}`, `sidebar.{c,h}`
- Theme and media: `plex_chrome.{c,h}`, `plex_assets_meta.h`, `lh_media.{c,h}`
- Tooling and output: `extract_plex_assets.py`, `build.bat`, `bin/`
