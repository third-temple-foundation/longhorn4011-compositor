LONGHORN 4011 PLEX — LINUX NATIVE PORT
======================================

STATUS
------
NATIVE DRM/KMS PROBE + DUMB-BUFFER TEST.
EVDEV DISCOVERY + POLL/READ INPUT BACKEND.
SOFTWARE SURFACE PRIMITIVES.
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

DISPLAY PATH
------------
DRM/KMS -> dumb buffer -> mmap -> XRGB8888 software pattern -> scanout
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
- no hotplug monitor or key/pointer state synchronization yet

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
- no alpha compositing, damage regions or window stack yet

BUILD AND TEST
--------------
    make clean all check

Strict C11 warnings are errors. CI installs libdrm-dev and runs the
software self-tests.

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
- input focus and window routing
- application surface protocol
- window lifecycle, stacking and damage tracking
- alpha blending and GPU acceleration
- Plex decorations, taskbar, Start menu, sidebar and wallpaper

NEXT
----
1. Add hotplug handling and input state synchronization.
2. Add damage tracking and software pixel compositing.
3. Build a minimal scene and window stack.
4. Define this project's application surface protocol.
5. Port Plex chrome and shell after the native display path is stable.

LICENSE / ASSETS
----------------
The upstream LICENSE does not establish rights to third-party
Longhorn / Windows assets. Preserve asset provenance separately.
Do not copy upstream binaries into this Linux port.
