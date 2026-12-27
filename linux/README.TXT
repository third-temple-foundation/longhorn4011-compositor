LONGHORN 4011 PLEX — LINUX NATIVE PORT
======================================

STATUS
------
NATIVE DRM/KMS PROBE + DUMB-BUFFER TEST.
EVDEV EVENT DECODER + SOFTWARE SURFACE PRIMITIVES.
NOT A RUNNABLE DESKTOP COMPOSITOR YET.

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

CURRENT SOFTWARE PRIMITIVES
---------------------------
EVDEV:
- open one /dev/input/eventN device nonblocking
- normalize EV_KEY, EV_REL and EV_ABS records
- classify BTN_* records as pointer buttons
- discard records between SYN_DROPPED and the next SYN_REPORT
- synthetic decoder tests; no device enumeration or poll loop yet

SURFACES:
- owned XRGB32 CPU pixel allocation
- clipped rectangle fill
- clipped source-to-destination blit
- synthetic bounds and clipping tests
- no alpha compositing, damage regions or window stack yet

BUILD AND TEST
--------------
    make clean all check

The CI uses strict C11 warnings with -Werror and installs libdrm-dev.
The self-test reports separate DRM memory, evdev decoder and software
surface results.

Inspect a DRM device without changing display state:
    sudo ./build/lh-linux --probe /dev/dri/cardN

Explicitly take over one compatible connector for five seconds:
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

NOT IMPLEMENTED
---------------
- evdev device enumeration and poll/read loop
- VT/session ownership and automatic DRM master handoff
- atomic KMS, page flipping and vblank scheduling
- multi-output layout
- input focus and window routing
- application surface protocol
- window lifecycle, stacking and damage tracking
- alpha blending and GPU acceleration
- Plex decorations, taskbar, Start menu, sidebar and wallpaper

NEXT
----
1. Add evdev device enumeration, capability filtering and poll/read loop.
2. Add an input event queue and pointer/key state.
3. Add surface damage tracking and pixel compositing.
4. Build a minimal compositor scene and window stack.
5. Define an application surface protocol owned by this project.
6. Port Plex chrome and shell after the native display path is stable.

LICENSE / ASSETS
----------------
The upstream repository's LICENSE does not establish ownership of
third-party Longhorn / Windows assets. Keep assets provenance separate.
Do not copy upstream binaries into this Linux port.
