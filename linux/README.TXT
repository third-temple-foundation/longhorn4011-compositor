LONGHORN 4011 PLEX — LINUX NATIVE PORT
======================================

STATUS
------
NATIVE DRM/KMS SCANOUT + DUMB-BUFFER TEST.
EVDEV DISCOVERY + POLL/READ INPUT BACKEND.
DAMAGE-DRIVEN XRGB SOFTWARE WINDOW COMPOSITOR.
MINIMAL INTERACTIVE DRM SESSION VIA --run.
NO VT HANDOFF OR HOTPLUG SUPPORT YET.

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

DISPLAY PATH
------------
DRM/KMS -> dumb buffer -> mmap -> XRGB8888 software compositor -> scanout
Dumb buffers are CPU-renderable scanout allocations, not GPU acceleration.

INPUT PATH
----------
/dev/input/eventN -> capability filter -> poll() -> read()
-> partial-record assembly -> SYN_DROPPED recovery -> normalized event

- enumerate up to 32 event nodes at startup
- classify keyboard and relative/absolute pointer devices
- retain hybrid keyboard/pointer devices
- nonblocking reads with poll-based dispatch
- handle EINTR, EAGAIN, EOF and device removal
- assemble records split across read boundaries
- discard records until SYN_REPORT after SYN_DROPPED
- startup discovery only; no hotplug monitor or key/pointer state resync
- relative pointer coordinates; absolute pointer calibration not implemented

Inspect devices:
    ./build/lh-linux --input-list

Print events for ten seconds:
    sudo ./build/lh-linux --input-watch 10

Input access follows /dev/input device permissions. Configure the
appropriate system group; do not use root as a permission workaround.

SURFACES
--------
- owned XRGB32 CPU pixel allocation
- clipped rectangle fill
- clipped source-to-destination blit
- synthetic bounds and clipping tests
- damage rectangles with bounded queue and full-frame overflow fallback
- opaque XRGB window surfaces; no alpha blending or GPU acceleration
- fixed 64-window scene limit; no external application surface protocol

BUILD AND TEST
--------------
    make clean all check

Strict C11 warnings are errors. CI installs libdrm-dev and runs the
software self-tests.

NATIVE COMPOSITOR SESSION
------------------------
    ./build/lh-linux --run /dev/dri/cardN

This takes over one connected DRM output and runs the native software
scene. ESC exits, TAB switches focus, and left click raises a window.
Run only on a dedicated Linux VT after the display manager releases
DRM master. Do not run from an existing graphical desktop.

The session currently uses one dumb scanout buffer and CPU rendering.
No page flipping or vblank synchronization is implemented. A VT switch
or DRM master revocation is not yet handled as a resumable session.
Use SIGINT/ESC for normal shutdown and display restoration.

DRM INSPECTION
-------------
    sudo ./build/lh-linux --probe /dev/dri/cardN

The modeset test changes active display state:
    sudo ./build/lh-linux --modeset-test /dev/dri/cardN 5

Run modeset tests only from a dedicated Linux VT after the display
manager and graphical session release DRM master. Never run it from
an existing Wayland/X11 desktop.

The test saves selected CRTC state and routed connector IDs and tries
to restore on normal exit, timeout, SIGINT or SIGTERM. SIGKILL, power
loss, kernel/driver failure or session revocation can prevent restore.
On restore failure it skips framebuffer removal and leaves fd cleanup
to the kernel.

NOT IMPLEMENTED
---------------
- evdev hotplug and input-state synchronization
- VT/session ownership and DRM master handoff
- atomic KMS, page flipping, vblank scheduling, multi-output layout
- VT/session ownership and DRM master handoff
- evdev hotplug and input-state synchronization
- atomic KMS, page flipping, vblank scheduling, multi-output layout
- application surface protocol
- alpha blending and GPU acceleration
- Plex decorations, taskbar, Start menu, sidebar and wallpaper

NEXT
----
1. Add VT release/acquire handling and DRM master restoration.
2. Add hotplug monitoring and input state synchronization.
3. Add cursor rendering, alpha surfaces and page-flipped scanout.
4. Define the application surface protocol and client lifecycle.
5. Build Plex chrome, taskbar, Start menu, sidebar and wallpaper.

LICENSE / ASSETS
----------------
The upstream LICENSE does not establish rights to third-party
Longhorn / Windows assets. Preserve asset provenance separately.
Do not copy upstream binaries into this Linux port.
