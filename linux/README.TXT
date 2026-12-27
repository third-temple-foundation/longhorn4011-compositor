LONGHORN 4011 PLEX — LINUX NATIVE PORT
======================================

STATUS
------
DRM PROBE + LEGACY KMS DUMB-BUFFER MODESET TEST.
NOT A DESKTOP COMPOSITOR YET.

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

CURRENT DISPLAY PATH
--------------------
DRM/KMS -> dumb buffer -> mmap -> XRGB8888 software pattern -> scanout

The dumb buffer is a primitive CPU-renderable scanout allocation.
It is not a GPU rendering API and is not hardware acceleration.

FIRST DISPLAY TEST
------------------
Build:
    make

Pure memory/pitch test:
    make check

Inspect a DRM device without changing display state:
    sudo ./build/lh-linux --probe /dev/dri/cardN

Explicitly take over one compatible connector for five seconds:
    sudo ./build/lh-linux --modeset-test /dev/dri/cardN

Choose a hold time from 1 to 60 seconds:
    sudo ./build/lh-linux --modeset-test /dev/dri/cardN 5

WARNING
-------
The modeset test changes the active display mode and scanout buffer.
Run it only from a dedicated Linux virtual terminal after the display
manager and graphical session have released DRM master ownership.
Do not run it from an existing Wayland/X11 desktop.

The test requires DRM master and DRM_CAP_DUMB_BUFFER. It refuses to
modeset when the process is not DRM master. It saves the selected
CRTC state and its currently routed connector IDs, then attempts to
restore that state on normal exit, timeout, SIGINT or SIGTERM.

SIGKILL, power loss, kernel failure, driver failure, and a VT/session
switch that revokes DRM master can prevent userspace restoration.
A failed restore is printed and scanout framebuffer removal is
deliberately skipped; closing the DRM fd is left to kernel cleanup.

CURRENT LIMITS
--------------
- one connector / one CRTC at a time
- legacy KMS modeset API, not atomic modesetting
- XRGB8888 dumb buffer
- software test pattern only
- no page flipping or vblank scheduling
- no evdev input yet
- no application surfaces or window management
- no Plex shell yet
- no GPU acceleration yet

NEXT
----
1. Validate modeset/restore on a disposable Linux VT and real GPU.
2. Add evdev discovery and input event normalization.
3. Add the software compositor core and damage tracking.
4. Define an application surface protocol owned by this project.
5. Port Plex chrome, taskbar, Start menu, sidebar and wallpaper.
6. Add a native accelerated renderer after the software path is correct.

LICENSE / ASSETS
----------------
The upstream repository's LICENSE does not establish ownership of
third-party Longhorn / Windows assets. Keep assets provenance separate.
Do not copy upstream binaries into this Linux port.
