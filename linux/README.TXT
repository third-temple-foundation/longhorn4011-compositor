LONGHORN 4011 PLEX — LINUX NATIVE PORT
======================================

STATUS
------
PORT FOUNDATION ONLY. NOT A WORKING DESKTOP YET.

GOAL
----
Rebuild the Longhorn 4011 Plex desktop/compositor as a native Linux
graphical session. This is not a Wayland compositor and not an X11
window manager.

FORBIDDEN RUNTIME DEPENDENCIES
------------------------------
- Wayland
- X11 / Xlib / XCB
- wlroots
- XWayland
- any existing desktop compositor or window manager

OWNERSHIP
--------
This project owns the compositor, surfaces, window lifecycle, focus,
z-order, damage tracking, input routing, shell and Plex presentation.

It uses Linux kernel and hardware interfaces. It does not claim to
replace the Linux kernel or ship its own GPU kernel driver.

INITIAL DISPLAY PATH
--------------------
DRM/KMS -> dumb buffer -> mmap -> CPU software renderer -> scanout

This is the first deterministic display path. It avoids a dependency
on a display server and does not require GPU acceleration.

INITIAL INPUT PATH
------------------
/dev/input/event* -> evdev -> internal input events

Input access requires an appropriate seat/session and device
permissions. The first milestone runs from a real VT with DRM master
ownership. Do not launch this over an active graphical desktop.

FIRST MILESTONE
---------------
1. Open a DRM device.
2. Select a connected connector and compatible CRTC/encoder.
3. Create a dumb buffer and map it.
4. Set a modeset on the selected CRTC.
5. Draw a known color pattern into the mapped buffer.
6. Restore the previous display state and release resources.

The first implementation must preserve the previous DRM state and
restore it on normal exit and handled signals. A hard power loss or
kernel failure cannot be made recoverable by userspace cleanup.

NEXT
----
- input device discovery and evdev event parsing
- software composition and damage rectangles
- application surface protocol owned by this project
- window management and focus
- Plex window chrome, taskbar, Start menu and sidebar
- hardware accelerated rendering after software correctness

BUILD
-----
Requires Linux headers and libdrm development files.
Run: make

Run only from a dedicated virtual terminal, not from inside an
existing Wayland/X11 session.

LICENSE / ASSETS
----------------
The upstream repository's LICENSE does not establish ownership of
third-party Longhorn / Windows assets. Keep assets provenance separate.
Do not copy upstream binaries into this Linux port.
