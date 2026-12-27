LONGHORN 4011 PLEX — LINUX NATIVE PORT
======================================

STATUS
------
NATIVE DRM/KMS SCANOUT + DUMB-BUFFER TEST.
EVDEV DISCOVERY + POLL/READ INPUT BACKEND.
DAMAGE-DRIVEN XRGB SOFTWARE WINDOW COMPOSITOR.
MINIMAL INTERACTIVE DRM SESSION VIA --run.
VT RELEASE/ACQUIRE HANDOFF; NO HOTPLUG SUPPORT YET.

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
- monitor /dev/input with inotify and rescan on device changes
- classify keyboard and relative/absolute pointer devices
- retain hybrid keyboard/pointer devices
- nonblocking reads with poll-based dispatch
- handle EINTR, EAGAIN, EOF and device removal
- assemble records split across read boundaries
- discard records until SYN_REPORT after SYN_DROPPED
- hotplug rescans device nodes; no key/pointer state resynchronization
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
A software pointer is drawn over the scene. Run only on the active
dedicated Linux VT after the display manager releases DRM master.

The runtime switches the VT to process mode and KD_GRAPHICS. It drops
DRM master on VT release, acknowledges the switch, reacquires DRM master
on return, and restores its scanout. Normal exit restores the previous
CRTC and terminal modes. If DRM master cannot be reacquired, display
restoration is not guaranteed; the error is reported.

The session uses one dumb scanout buffer and CPU rendering. No page
flipping or vblank synchronization is implemented. Use SIGINT/ESC for
normal shutdown.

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
- evdev hotplug and input-state synchronization
- atomic KMS, page flipping, vblank scheduling, multi-output layout
- application surface protocol
- alpha blending and GPU acceleration
- Plex decorations, taskbar, Start menu, sidebar and wallpaper

NEXT
----
1. Add input-state synchronization after SYN_DROPPED and device reconnect.
2. Add alpha surfaces and page-flipped scanout with vblank handling.
3. Define the application surface protocol and client lifecycle.
4. Add multiple outputs and display layout.
5. Build Plex chrome, taskbar, Start menu, sidebar and wallpaper.

LICENSE / ASSETS
----------------
The upstream LICENSE does not establish rights to third-party
Longhorn / Windows assets. Preserve asset provenance separately.
Do not copy upstream binaries into this Linux port.
