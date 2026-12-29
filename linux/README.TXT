LONGHORN 4011 PLEX — LINUX NATIVE PORT
======================================

STATUS
------
NATIVE DRM/KMS SCANOUT + INTERACTIVE SOFTWARE COMPOSITOR.
DOUBLE-BUFFER EVENT-DRIVEN LEGACY KMS PAGE FLIPS.
EVDEV DISCOVERY + POLL/READ INPUT BACKEND.
DAMAGE-DRIVEN XRGB SOFTWARE WINDOW COMPOSITOR.
DIRTY-RECTANGLE DRM SCANOUT COPY WITH PITCH/BOUNDS CHECKS.
PLEX TOPBAR, DYNAMIC APPLICATION TASKBAR, SIDEBAR, START MENU AND DESKTOP WINDOW.
TASKBAR ACTIVATION, MINIMIZE, RESTORE AND FOCUS SYNCHRONIZATION.
DECORATED RESIZABLE CLIENT WINDOWS WITH MAXIMIZE, RESTORE AND CLOSE DELIVERY.
LOCAL SOCK_SEQPACKET + MEMFD APPLICATION SURFACES.
MINIMAL INTERACTIVE DRM SESSION VIA --run.
VT RELEASE/ACQUIRE HANDOFF; EVDEV HOTPLUG RESCAN.
BUILT-IN START MENU LAUNCHES THE SIBLING lh-demo CLIENT WITHOUT A SHELL.
TRACKED CHILD PIDS ARE REAPED AND TERMINATED WITH A BOUNDED TERM/KILL SHUTDOWN.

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
z-order, damage tracking, local input dispatch, shell and Plex presentation.
It uses Linux kernel and hardware interfaces. It does not claim to
replace the Linux kernel or ship its own GPU kernel driver.

DISPLAY PATH
------------
DRM/KMS -> two dumb buffers -> mmap -> XRGB8888 software compositor
-> dirty back-buffer copy -> page-flip event -> scanout
Dumb buffers are CPU-renderable scanout allocations, not GPU acceleration.
The single-output selector refuses to displace another connector from a busy CRTC.

INPUT PATH
----------
/dev/input/eventN -> capability filter -> poll() -> read()
-> partial-record assembly -> key-state baseline/recovery
-> calibrated absolute pointer and normalized event

- arm the /dev/input inotify watch before the initial scan to close the startup hotplug race
- enumerate up to 32 event nodes at startup
- monitor /dev/input with inotify and rescan on device changes
- classify keyboard, relative pointer and calibrated absolute pointer devices
- retain hybrid keyboard/pointer devices
- read ABS_X/ABS_Y calibration ranges with EVIOCGABS
- map absolute axes to output pixel coordinates without floating point
- map BTN_TOUCH to the compositor left-button action
- nonblocking reads with poll-based dispatch
- handle EINTR, EAGAIN, EOF and device removal
- emit a SYN_DROPPED reset marker when an input fd disappears
- assemble records split across read boundaries
- discard records until SYN_REPORT after SYN_DROPPED
- seed the decoder key bitmap from EVIOCGKEY when each device is opened
- resynchronize key and button state through EVIOCGKEY after dropped frames
- resynchronize absolute pointer coordinates through EVIOCGABS after dropped frames
- relative pointer deltas lost during SYN_DROPPED cannot be reconstructed
- hotplug rescans and reopens device nodes with a fresh key-state baseline
- no synthetic key-down events are emitted for keys already held at open
- built-in US keymap maps printable letters, digits and punctuation to ASCII
- Shift and Caps Lock state are queried from EVIOCGKEY/EVIOCGLED
- Ctrl, Alt and Meta suppress generated text events; raw key events remain available
- each evdev fd is read with a bounded per-dispatch byte budget to limit starvation

Inspect devices:
    ./build/lh-linux --input-list

Print events for ten seconds:
    ./build/lh-linux --input-watch 10

The standalone watcher uses one CLOCK_MONOTONIC deadline. Continuous input
does not shorten the requested duration, and an empty device list still
waits for the timeout. It discovers devices once at startup; live hotplug
rescan is provided by the interactive --run session.

Input access follows /dev/input device permissions. Configure the
appropriate system group; do not use root as a permission workaround.

SURFACES
--------
- owned XRGB32 CPU pixel allocation
- clipped rectangle fill
- clipped source-to-destination blit
- synthetic bounds and clipping tests
- persistent vertical XRGB wallpaper gradient; repaint survives all damage updates
- damage rectangles with bounded queue and full-frame overflow fallback
- compositor returns the exact rendered damage snapshot to the scanout path
- DRM copies only damaged rows and columns into the non-scanning buffer
- one page flip may be pending; the buffer is reused only after its event
- after completion, the exact dirty set is copied into the now-idle old-front buffer
- both buffers remain pixel-coherent before the next partial frame is submitted
- scanout copy validates output bounds, pitch and mapped buffer size
- page-flip completion is drained before VT release and display restoration
- XRGB opaque surfaces remain the default for existing clients
- opt-in ARGB32 surfaces with per-pixel alpha and per-window opacity multiplication
- Plex topbar, taskbar, sidebar and launcher use CPU backdrop box blur with translucent XRGB surfaces
- backdrop blur uses a bounded radius of 1..12 pixels, a framebuffer snapshot, one-column temporary buffer and sliding sums for O(1) work per pixel after window initialization
- while a visible backdrop-blur surface is active, damage invalidation conservatively falls back to full-frame recomposition so blur never samples stale scanout pixels
- shell-owned surfaces consume pointer clicks without stealing application focus
- all evdev pointer buttons retain press/release routing across shell and application surfaces
- application pointer and keyboard releases return to the client that received the matching press, even after focus changes
- simultaneous keyboards and pointer devices aggregate key/button state; one device cannot release another device's held key
- SYN_DROPPED synthesizes releases for every captured key and pointer button before resynchronizing
- shell hits never steal focus; titlebar close consumes its matching release
- Tab cycles visible application windows and never focuses shell-owned surfaces
- no atomic KMS, multi-output, shader-based glass materials, GPU acceleration or IME
- CPU composition remains unaccelerated; no GPU rendering path
- fixed 64-window scene limit; up to 16 same-UID local clients
- server-side titlebars and close controls for application windows
- cooperative close events delivered to owning client processes
- Start menu opens, launches the built-in demo client, closes the focused app or dismisses itself
- at most 16 shell-launched children are tracked by PID and reaped with waitpid(WNOHANG); a 17th spawn is rejected with EAGAIN
- session shutdown sends SIGTERM, waits a bounded grace period, then sends SIGKILL and reaps remaining children; tests cover both cooperative SIGTERM and forced SIGKILL paths
- child launch uses posix_spawn with an absolute sibling executable path; no shell command or PATH expansion is used
- protocol clients that disconnect are removed by the server; externally launched clients are not owned by the process supervisor
- Tab cycles visible windows; Escape dismisses the menu before exiting

BUILD AND TEST
--------------
    make clean all check

Strict C11 warnings are errors. CI installs libdrm-dev and runs the
software self-tests, including monotonic input-watch deadline boundaries,
continuous-event deadline preservation, protocol backpressure, client transport,
damage snapshot, dirty-scanout bounds, overlapping surface blits in all four directions,
absolute-pointer queue coalescing, dynamic shell work-area maximize/restore input,
compositor restore-state preservation, end-to-end client resize acknowledgements,
process spawn/reap, exit-status propagation, 16-child capacity boundary, EAGAIN rejection,
cooperative SIGTERM shutdown and bounded TERM-to-KILL escalation.
A second clean build runs the same suite under AddressSanitizer and
UndefinedBehaviorSanitizer with leak detection enabled. Input state tests cover
multiple keyboards and pointer devices without physical hardware. Decoder state
is committed before resync callbacks and BTN_TOUCH maps into the left-button
aggregate used by the desktop pointer path.

LOCAL APPLICATION PROTOCOL
--------------------------
The compositor creates:
    $XDG_RUNTIME_DIR/longhorn4011.sock

Protocol version 6 uses AF_UNIX SOCK_SEQPACKET, same-UID SO_PEERCRED
checks and XRGB8888 shared-memory surfaces passed with SCM_RIGHTS.
CLIPBOARD_SET and CLIPBOARD_GET exchange immutable manifests of up to 8
MIME formats backed by one sealed memfd payload capped at 16 MiB. The server
validates MIME syntax, duplicate formats, contiguous offsets, exact file
size, required memfd seals and UTF-8 text/plain payloads. The clipboard is
shared by same-UID local clients, including headless clients, and exists for
the compositor process lifetime. Publishing an offer does not require a
window. The legacy text helpers wrap text/plain;charset=utf-8 and retain a
4095-byte text limit. Rich binary payloads use the 16 MiB offer limit.
A read into a short buffer fails with ENOSPC and reports the required byte
length without returning a partial string. Clients own received descriptors
and must close them with lh_client_clipboard_offer_close().
Server replies and input events use a fixed 32-packet per-client FIFO.
POLLOUT drains queued packets; at a full queue, each pointer axis coalesces
within the trailing uninterrupted motion run without crossing key, button,
focus or other event ordering barriers.
If a non-coalescible packet cannot be queued, the client is disconnected
on the next dispatch pass so key/focus state cannot silently diverge.
Client transactions use a monotonic five-second deadline and reject
truncated packets or unexpected received file descriptors.

Operations:
- CREATE one window per client connection
- PRESENT a bounded damage rectangle
- MOVE the client window
- TITLE updates the server-side titlebar
- OPACITY controls window opacity from 0 (transparent) to 255 (opaque)
- PIXEL_FORMAT selects XRGB32 or ARGB32; ARGB alpha is combined with window opacity
- LH_PROTOCOL_EVENT_TEXT carries a Unicode scalar in event.code
- raw EV_KEY events remain available independently for release and shortcut handling
- DESTROY the client window
- CLIPBOARD_SET / CLIPBOARD_GET exchange rich MIME manifests and sealed memfd payloads
- LH_PROTOCOL_EVENT_CLIPBOARD notifies other local clients after a committed
  clipboard update; event.code is the nonzero generation and event.value is
  the MIME format count. Clients fetch the offer with CLIPBOARD_GET.
- LH_PROTOCOL_EVENT_RESIZE asks a client to replace its surface; the client
  acknowledges with LH_PROTOCOL_RESIZE and a new sealed memfd through
  lh_client_window_resize()

The compositor owns titlebars and close controls. Clicking close queues
LH_PROTOCOL_EVENT_CLOSE to the owning client. The client decides when to
release its surface and exit; a close request is cooperative. The session
supervisor only controls children launched by the Start Menu and terminates
those children during compositor shutdown. External clients are not killed.

Limits: 16 clients, one window per client, 64 MiB per surface.
The server copies only the submitted damage rectangle into its owned
surface before acknowledging PRESENT. Clients must not modify the
shared pixels until the PRESENT reply arrives.

Run the sample client from another terminal on the same user session:
    ./build/lh-demo

The server sends focus transitions and normalized key/pointer events to
the focused client. Application surfaces receive an opaque server-side
titlebar and close control. Close is a cooperative request, not process
termination. The Start menu can launch the built-in demo client, close the focused
client and dismiss itself. Application children are tracked by PID; exited
children are reaped without blocking the display loop. The desktop wallpaper is a compositor-owned vertical gradient and is
reconstructed on every damaged region. The taskbar enumerates application
windows by stable window ID, pages when the screen cannot show every task,
restores hidden windows, activates visible windows and minimizes the active
window when its task button is clicked again. Focus transitions are sent to
the corresponding local client. The taskbar, sidebar and launcher use
software opacity blending over lower scene layers. ARGB32 client
surfaces support per-pixel alpha; shell materials still lack per-pixel
glass textures, blur and full Plex glass effects. Rich MIME clipboard
offers carry binary or UTF-8 payloads across local clients; explicit
clipboard ownership negotiation and persistence are not implemented.
The taskbar handles application window
activation, minimize and restore. The Start Menu launches the built-in
sample client beside lh-linux and tracks its child lifecycle. A general
application catalogue, process restart policy and external-client ownership
are not implemented. The compositor keeps the old surface until the
client submits a replacement shared-memory surface
matching the exact pending geometry. Descriptor, byte-size and mapping checks
complete before the old mapping is released. Client pixels in the overlapping
rectangle are preserved when the new surface is allocated. The built-in text
translator is a fixed US layout; locale layouts and IME composition are not
implemented.
NATIVE COMPOSITOR SESSION
------------------------
    ./build/lh-linux --run /dev/dri/cardN

This takes over one connected DRM output and runs the native software
scene. ESC dismisses the Start menu or exits, TAB cycles visible windows,
left click focuses a window, titlebar drag moves application windows,
edge drag resizes application windows through the shared-surface protocol,
the titlebar maximize control toggles between the saved window geometry
and the output work area through the client-owned resize handshake. The
titlebar close control sends a cooperative close request. The
Start button opens actions for launching the built-in demo client, closing
the focused application or dismissing the menu. The demo executable is
resolved relative to /proc/self/exe and started directly with posix_spawn.
A software pointer is drawn over the scene. Run only on the active
dedicated Linux VT after the display manager releases DRM master.

The runtime switches the VT to process mode and KD_GRAPHICS. It drops
DRM master on VT release, acknowledges the switch, reacquires DRM master
on return, and restores its scanout. VT ownership is recorded immediately after
VT_ACKACQ succeeds, so a subsequent scanout-restore failure still runs CRTC
restoration while DRM master is held. Normal exit restores the previous
CRTC and terminal modes. If the process exits while its VT is inactive,
framebuffer and dumb-buffer teardown is deferred to DRM fd close rather than
issuing RMFB without DRM master. If DRM master cannot be reacquired, display
restoration is not guaranteed; the error is reported.

The session allocates two dumb scanout buffers and uses legacy
drmModePageFlip with completion events. Dirty regions are copied only to
the non-scanning buffer. A pending flip blocks further composition until
the old front buffer is safe to reuse. VT release waits for a pending flip;
VT acquire synchronizes both buffers before restoring scanout.

This is legacy page flipping, not atomic KMS. The CI test validates buffer
copy bounds and flip state transitions, but does not emulate a DRM driver.
Real page-flip, vblank and VT behavior still require a physical DRM/KMS
device. Use SIGINT/ESC for normal shutdown.

DRM INSPECTION
-------------
    sudo ./build/lh-linux --probe /dev/dri/cardN

The modeset test changes active display state:
    sudo ./build/lh-linux --modeset-test /dev/dri/cardN 5

Run modeset tests only from a dedicated Linux VT after the display
manager and graphical session release DRM master. Never run it from
an existing Wayland/X11 desktop.

The test saves selected CRTC state and routed connector IDs and restores
them on normal exit, timeout, SIGINT or SIGTERM. A failed CRTC restore,
framebuffer removal, dumb-buffer release, or VT mode restore produces a
non-zero process exit. Objects that may still be active are left to DRM fd
teardown rather than forcibly removed. SIGKILL, power loss, kernel/driver
failure or session revocation can prevent restore.

NOT IMPLEMENTED
---------------
- explicit clipboard ownership negotiation and clipboard persistence
- configurable application registration/discovery and restart policy
- locale keymaps and IME composition
- full Plex per-pixel material/texture effects; current shell already uses
  CPU backdrop blur and window opacity for its glass panels
- atomic KMS and multi-output layout
- GPU acceleration
- verified hardware operation on a physical DRM/KMS device

NEXT
----
1. Qualify page-flip, VT release/acquire and restore behavior on physical DRM hardware.
2. Add atomic KMS and multiple outputs.
3. Add locale keymaps, IME composition and fuller Plex per-pixel materials.

VERIFICATION BOUNDARY
---------------------
CI compiles with strict C11 warnings and runs software-only tests for
protocol backpressure, client transport, damage bounds, evdev streams,
compositor scenes, overlapping blits and alternating double-buffer parity.
The same test suite also runs under AddressSanitizer and
UndefinedBehaviorSanitizer with leak detection enabled. Local protocol tests
cover UTF-8 validation, atomic rejection of invalid text, the 4095-byte
text-wrapper boundary, short-buffer handling, clearing, headless cross-client
sharing, MIME syntax, duplicate rejection, sealed-memfd transfer, binary
payloads and clipboard change events. Shell tests cover stable taskbar
ordering, minimize/restore, focus transfer and page navigation.
CI runs --probe and a three-second --modeset-test on the hosted runners'
virtual DRM devices (hyperv_drm and simple-framebuffer). The logs verify
connector enumeration, MODESET=ACTIVE, CRTC_RESTORE=PASS and
DRM_OBJECT_CLEANUP=PASS. This validates the DRM ioctl, dumb-buffer,
framebuffer, CRTC modeset and restore path on those virtual drivers only.
It does not prove physical GPU scanout, physical vblank or physical display
recovery. The runners expose zero evdev devices (EVDEV_DEVICE_COUNT=0), so
the input-watch smoke test covers only the no-device path.
A successful --run session on a real dedicated VT with real input hardware
is still required before claiming the compositor is hardware-qualified.

LICENSE / ASSETS
----------------
The upstream LICENSE does not establish rights to third-party
Longhorn / Windows assets. Preserve asset provenance separately.
Do not copy upstream binaries into this Linux port.

CLIPBOARD TRANSPORT
Rich clipboard protocol v6 uses a manifest of up to 8 MIME types and one
sealed memfd payload capped at 16 MiB per offer. Each format has a contiguous
offset and length. SCM_RIGHTS carries the memfd over the local SOCK_SEQPACKET
connection. The server requires F_SEAL_SHRINK, F_SEAL_GROW, F_SEAL_WRITE and
F_SEAL_SEAL, verifies file size and manifest bounds, rejects duplicate MIME
types, and validates UTF-8 text/plain data. The server keeps one immutable
offer and closes the previous offer on replacement or shutdown. The client
owns received descriptors and must call lh_client_clipboard_offer_close.

The legacy text clipboard API is preserved as a one-format
text/plain;charset=utf-8 offer. It retains its 4095-byte text limit. Rich
clipboard offers support binary MIME payloads up to the protocol cap.
