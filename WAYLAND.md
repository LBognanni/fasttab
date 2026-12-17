# FastTab on Wayland

**Status: shared Zig core and native input integration.** Performance
benchmarks are deferred. Target KDE Plasma 6 Wayland first. Build a native KWin
effect with a small C++ integration layer, a shared Zig core, and GPU rendering.
Keep the existing X11 daemon independently buildable. No JavaScript or QML in
FastTab's switcher.

The first question to answer is whether KWin can display a useful grid on the
next available frame, even with many windows. Start with direct rendering and
measure it before building a cache. See the [step-by-step migration plan](#step-by-step-migration-plan).

## Installation

The release matrix targets KDE neon User on x86-64 with **KWin 6.8.3 and 6.8.4**.
Use the [one-line installer](README.md#install-or-update) from a terminal
in your KDE Wayland session for a prebuilt release. It verifies and unpacks
`fasttab-kwin-<version>-linux-x86_64.tar.gz`, then runs the bundled `install-wayland.sh`
with `--install-only` or `--uninstall`. Docker is only needed to build locally.

To build from source, run `./install-wayland.sh` as your normal user with
access to Docker. For both installation methods the host needs
`qdbus6`, `kwriteconfig6`, `ldd`, and `sudo`. No host compiler or GPU access
inside the build container is required.

The installer checks the installed and running KWin versions and the plugin's
embedded factory IID, verifies shared library dependencies,
and installs `fasttab.so` under Qt 6's `kwin/effects/plugins` directory.
Only the system file replacement requires `sudo`. The installer loads FastTab
over D-Bus and persists `fasttabEnabled=true` in your `kwinrc` after KWin
confirms the effect is loaded. There is no separate daemon to start.

| Command | Action |
|---|---|
| `./install-wayland.sh` | Build, install or update, and enable |
| `FASTTAB_KWIN_VERSION=6.8.3 ./install-wayland.sh --build-only` | Write `zig-out/wayland/fasttab.so` without changing KDE (default 6.8.4) |
| `./install-wayland.sh --install-only` | Install and enable the previously built plugin without Docker |
| `./install-wayland.sh --uninstall` | Unload, remove your enablement setting, and remove the system plugin |

Updates take effect in the current session without restarting KWin. Qt caches
native modules by canonical path even after unloading an effect. The installer
atomically points `fasttab.so` at `.fasttab-builds/<sha256>/fasttab.so`, keeping
KWin's effect ID stable while giving each build a distinct path. It asks the
running effect for its library path and rolls back if verification fails.
The printed build ID is the first 12 characters of the plugin's SHA-256.
Old files are removed after activation, but Qt can retain old mappings until
the session ends. To inspect the active build:

```sh
qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.debug fasttab libraryPath
```

To disable just for your account, turn off **FastTab** in Desktop Effects
instead of uninstalling the shared file. Uninstall also works from a TTY.
Both install modes configure [Super+Tab](#keyboard-shortcuts) through KDE
using `python3` and `busctl`. The [TabBox delay](#remove-intentional-display-latency-when-benchmarking)
is unchanged.

### Release matrix

**Do not use the v0.0.12 KWin 6.8.3 binary on CPUs without AVX-512.**
It can crash KWin on the first switch (SIGILL). To disable it for the next
session, run `kwriteconfig6 --file kwinrc --group Plugins --key fasttabEnabled false`
as your desktop user, from a TTY if necessary. The corrected Zig build targets
baseline x86-64 instead of the build host's CPU. Packaging rejects EVEX
instructions, including the scalar AVX-512 conversions in the affected build.

Each `jobs.kwin.strategy.matrix.kwin` entry in `.github/workflows/ci.yml`
builds directly on a separate Ubuntu 24.04 runner with the matching KDE neon
development packages. `mlugg/setup-zig` supplies Zig 0.14.0. CMake and Ninja
build only the effect; Docker is used locally for development and GPU tests.
CMake requires the exact KWin version. CI checks the embedded ABI, combines all bundles
with the X11 binary, and tests installer selection before publishing. Add a
patch version to the matrix only while its packages are available in neon's
User archive. An unavailable build blocks publication of a partial release.

The installer reads the running KWin version over D-Bus and selects only
the matching entry in `SHA256SUMS`. It lists available versions if none
matches. Uninstall works after an upgrade because it never loads the plugin.

### After a system upgrade

KWin checks the exact effect factory version when loading plugins. After
upgrading KWin, sign back in if the running version differs from the installed
one, then rerun the [installer](README.md#install-or-update). The installer
does not run automatically. If the release lacks your new version, KDE's
standard switcher remains available. An isolated KWin 6.8.4 session rejected
an enabled 6.8.3 plugin and successfully opened and cancelled the stock
Alt+Tab switcher. An upgrade that leaves KWin's version and dependencies
compatible does not require reinstalling FastTab.

### Arch Linux plugin discovery

Arch's `qt6-base` installs `qtpaths6` in `/usr/lib/qt6/bin`, which may not
be on `PATH`. The installer checks that location and `/usr/lib/qt6/plugins/kwin`
for both installation and removal. To diagnose an Arch session:

```sh
pacman -Q kwin qt6-base qt6-tools
/usr/lib/qt6/bin/qtpaths6 --query QT_INSTALL_PLUGINS
pacman -Ql kwin | grep '/plugins/kwin/$'
qdbus6 org.kde.KWin /KWin org.kde.KWin.supportInformation | grep '^KWin version:'
```

`qt6-tools` provides `qdbus6`. The prebuilt plugin still requires matching
installed and running KWin versions and compatible shared libraries.
Install, update and removal were tested with Arch's directory layout in
the neon container, not on a native Arch session.

## What changes on Wayland

The [X11 implementation](spec.md) uses a background worker, XCB keyboard grabs,
GLX pixmap bindings, and a raylib window. A native Wayland client cannot assume
it has equivalent access to other clients.

| Capability | FastTab on X11 | Proposed KWin backend |
|---|---|---|
| List and order windows | EWMH client and stacking lists | KWin's task switcher (TabBox) model |
| Display live previews | GLX texture from pixmap and XDamage | Draw window content through KWin's renderer |
| Own the switching gesture | Passive and active keyboard grabs | KWin shortcuts and TabBox input lifecycle |
| Activate the selection | `_NET_ACTIVE_WINDOW` | Update TabBox selection and let KWin commit |
| Present the grid | Separate raylib window and GL context | Effect painted in KWin's compositor pass |

Running the existing daemon under XWayland would only give it the X11 view of
the session. It would miss native Wayland windows. Replacing GLX with EGL alone
would not solve discovery, input, or activation.

## Options and tradeoffs

| Approach | Performance potential | Main tradeoff |
|---|---|---|
| **Native KWin effect + Zig core** | Direct compositor rendering | KDE-specific; maintain a C ABI and KWin version compatibility |
| All-C++ KWin effect | Same rendering path | Quickest prototype, but duplicates Zig logic if kept permanently |
| Standalone Zig Wayland client | Potentially fast with GPU buffers | Needs several optional protocols and compositor-specific input support |
| KWin bridge + separate Zig daemon | Fast if rendering stays in KWin | Process isolation for some logic, but adds IPC, synchronization, and failure modes |
| Native Hyprland plugin | Direct compositor integration | Separate C++ adapter and compositor version support |
| Portal/PipeWire capture | GPU buffers may be available | Permissions, per-stream setup, and frame delivery poorly fit instant previews of every window |
| KWin fork | Full control | Distributing and maintaining a compositor for a switcher is expensive |

An in-process effect avoids a separate overlay window, capture service, and
round trip to a daemon on each keypress. KWin already tracks window lifetimes,
focus, output geometry, and scene content. This could outperform the X11 path,
but drawing a window through KWin does **not** guarantee direct access to its
texture, zero GPU copies, or a cheap draw. Verify those properties by profiling.

The main costs are compatibility and fault isolation. Native KWin APIs and ABI
can change between releases. A crash or a blocking operation in the effect can
take down or stall the desktop. Develop in a nested KWin session, keep work in
the compositor bounded, and publish the exact versions tested.

## KWin integration

KWin's TabBox is the component that runs the switching gesture. It lets an
effect claim the presentation before the default switcher appears. Use that
path first so KWin remains responsible for shortcuts, filtering, ordering,
modifier release, cancellation, and focus.

```text
KWin input → TabBox model → C++ effect → Zig layout and navigation
                 ↑               │              │
                 └── selection ──┤←── draw list ┘
                                 ↓
             KWin window content + native grid renderer → output
```

| Hook or method | Intended use |
|---|---|
| `tabBoxAdded(mode)` / `refTabBox()` | Claim supported modes synchronously when ready; otherwise let KWin show its default UI |
| `currentTabBoxWindowList()` / `currentTabBoxWindow()` | Read the ordered candidates and current selection |
| `tabBoxUpdated()` | Reconcile selection and window-list changes without resetting the gesture |
| `tabBoxKeyEvent()` | Handle keys TabBox forwards, such as additional navigation keys |
| `setTabBoxWindow()` | Send a selection change back to KWin |
| `paintScreen()` / `drawWindow()` | Paint the overlay and test scaled previews in KWin's rendering path |
| `tabBoxClosed()` / `unrefTabBox()` | Release a claimed session exactly once and repaint the old overlay area |

Check signatures and event delivery against the chosen KWin release. Do not
advance selection twice for a Tab press already handled by KWin. Test whether
the effect receives the press and release events needed for FastTab's Shift-tap
gesture. If TabBox cannot support required behavior, evaluate native shortcuts
and an effect keyboard grab. That alternative must handle modifier release,
focus restoration, cancellation, and shortcut conflicts itself.

### Remove intentional display latency when benchmarking

KWin's [TabBox implementation](https://github.com/KDE/kwin/blob/Plasma/6.5/src/tabbox/tabbox.cpp)
reads `[TabBox] DelayTime` from `kwinrc`, defaulting to **90 ms** on Plasma 6.5.
The timer runs before `tabBoxAdded()`. Even an instant effect cannot recover
that time. At 60 Hz this is 5.4 frames; at 144 Hz it is about 13 frames.
The delay helps suppress flashes during quick switches, so test both settings.

For a Plasma 6 test session, record the old value and whether the key existed:

```sh
kreadconfig6 --file kwinrc --group TabBox --key DelayTime --default unset
kwriteconfig6 --file kwinrc --group TabBox --key DelayTime 0
qdbus6 org.kde.KWin /KWin reconfigure
```

Restore the recorded value afterward, or use `kwriteconfig6 --file kwinrc
--group TabBox --key DelayTime --delete` if it was unset, then reconfigure
again. Run these commands against the intended session. This setting affects
other TabBox modes too; the plugin should not silently change it.

## Thumbnail rendering

### Adaptive filter (implemented)

The KWin effect and X11 daemon share [the same box filter](src/shaders/downsample.fs).
It averages 2–8 samples per axis based on the ratio of source pixels to
destination pixels. KWin supplies its own vertex shader and output color
conversion. The effect prepares the filter at load time when a GL context is
available.

KWin 6.8.4's `drawWindow()` does not accept a custom fragment shader. For
downscaling, FastTab draws the complete window into a single reusable
2048×1536 RGBA8 GPU texture (12 MiB), then filters the occupied rectangle
into the grid. Samples are clamped to that rectangle so the previous window
cannot bleed into the edges. For very large windows, KWin first scales the
intermediate to the texture bounds or eight times the preview dimensions,
whichever is smaller. This adds a GPU pass, with no CPU readback of window
pixels or per-window full-size allocation. Native-size previews, upscaling,
and shader or framebuffer setup failures use KWin's direct path.

**Visual check:** the same 968×633 XWayland test window rendered at 274×179
on the virtual NVIDIA output. Left: direct KWin scaling. Right: FastTab
filtering. The checkerboard and stripes show less moiré, and the corner
markers confirm orientation and clipping.

![KWin direct scaling on the left, adaptive sampling on the right](src/kwin/tests/downsampling.png)

Set `FASTTAB_FILTER_TEST=1` on the `smoke-test.sh --integration` invocation
below to enable the test pattern. The script requires a filtered draw in the
KWin log; the image comparison was inspected separately.

### Rendering strategies

**First-frame rule:** never wait for all previews to be generated. A missing
preview gets an icon and title. Measure preview completeness alongside latency
so a fast but empty grid does not count as success.

1. **Direct rendering.** Draw scaled windows through KWin. This is the simplest
   live path and needs no persistent preview textures. Measure the cost of
   complex surfaces, clipping, scaling, and windows on other desktops. Check
   what content is available for minimized windows.
2. **Persistent GPU cache.** Downsample available window content into bounded
   GPU textures. Track damage and coalesce updates rather than
   recapturing on every change. This trades GPU memory and refresh work for a
   predictable grid draw.
3. **Hybrid.** Show cached previews immediately, prioritize a live selected
   window, and refresh other dirty entries within a per-frame budget while
   visible. Avoid background redraws driven by video or games. Retain a last
   valid minimized preview only when permitted. Use this if direct rendering
   misses the latency target and measurements justify the added complexity.

Approximate RGBA8 storage for 30 windows, excluding alignment, mipmaps, and
temporary render targets:

| Size per window | Total |
|---|---:|
| 3840 × 2160 | 949 MiB |
| 400 × 225 | 10.3 MiB |
| 320 × 180 | 6.6 MiB |

The first row illustrates the cost of duplicating full-size content, not a
requirement of direct rendering or the current X11 backend. Cache keys must
track window lifetime and size. Drop stale entries on destruction, invalidate
resources on renderer reset, and clear previews on session lock. Never reuse
protected content or a previous window's preview for a new window.

## Sharing code with X11

Build Zig as a static library with a small C ABI and link it into the C++ effect
with CMake. Keep Qt objects, window references, GPU resources, and callbacks on
the C++ side. Pass stable IDs, dimensions, and input values to Zig. Return
selection changes and drawing geometry in caller-owned buffers. Avoid holding
borrowed pointers across callbacks or allocating on each navigation event.

| Existing code | Migration |
|---|---|
| `src/layout.zig`, `src/navigation.zig` | Reuse directly and retain pure logic tests |
| `src/app.zig` | Extract platform-independent gesture and selection rules incrementally |
| `src/ui.zig`, `src/shaders/` | Share visual constants and adapt shaders; keep raylib on X11 |
| `src/thumbnail.zig`, `src/desktop_icon.zig` | Prefer KWin icons on Wayland; reuse processing only if needed |
| `src/main.zig`, `src/x11.zig`, `src/window_scanner.zig`, `src/worker.zig` | Keep with the X11 daemon; avoid a second window tracker inside KWin |

Current implementation:

```text
src/layout.zig            variable-width sizing and centered row positions
src/navigation.zig        shared directional movement
src/core.zig              Zig C ABI and regression tests
src/kwin/core.h            caller-owned item and grid structures
src/kwin/fasttab.h        effect declaration
src/kwin/fasttab.cpp      KWin lifecycle and input adapter
src/kwin/renderer.cpp     native drawing and optional GPU cache
src/kwin/metadata.json    plugin metadata
src/kwin/CMakeLists.txt   plugin build and installation
```

## Other Wayland desktops

A standalone backend could use Zig, `libwayland-client`, `xkbcommon`, EGL and
OpenGL or Vulkan. Probe capabilities per compositor before promising parity:

| Protocol | What it provides |
|---|---|
| `ext-foreign-toplevel-list-v1` | Discovery and metadata, not activation |
| `wlr-foreign-toplevel-management-unstable-v1` | Window management and activation requests where supported |
| `ext-foreign-toplevel-image-capture-source-v1` | A capture source for a compatible window handle |
| `ext-image-copy-capture-v1` | Capture into negotiated client buffers |
| `linux-dmabuf-v1` | GPU buffer sharing, not automatic access to another client's texture |
| `wlr-layer-shell-unstable-v1` | Overlay placement and keyboard interactivity, not a global shortcut |

Verify that discovery, capture, and activation can identify the **same** window.
DMA-BUF may still involve GPU copies and synchronization. Test global shortcut
delivery and modifier release separately. Session lock is not an input-grab
mechanism for a switcher.

For Sway, investigate IPC plus available capture protocols. For other wlroots
compositors, test the protocol set individually. For Hyprland, compare a native
plugin with a standalone client. GNOME would need a viable native integration
with Mutter to meet the no-JavaScript constraint. Keep X11 as its own backend.

## Performance targets

These are acceptance targets, not measured results.

| Metric | Target |
|---|---|
| Opening with `DelayTime=0` | Useful grid on the next available compositor frame |
| Navigation | Highlight updated on the next frame |
| Intentional delay or opening animation | None |
| CPU readbacks of window pixels | Zero |
| Persistent full-resolution copies per window | Zero; one bounded shared GPU intermediate |
| Waiting for all thumbnails before opening | Never |
| Steady-state navigation allocations in FastTab | Zero |
| Hidden switcher | No continuous effect-driven repaints |

## Step-by-step migration plan

Each milestone has an exit check. Keep the X11 build working throughout.

### Development environment and baseline

Use the existing FastTab dev container for X11 and the **FastTab KWin (KDE
neon)** configuration for native effect work. The latter uses Ubuntu 24.04
and the KDE neon User archive to match the target system. KWin's private ABI
changes between versions; compare `kwin_wayland --version` inside the container
and on the intended desktop before loading a plugin. The archive is rolling.

Build the proof of concept from the repository root inside the KWin container:

```sh
cmake -S src/kwin -B /tmp/fasttab-build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/fasttab-build
```

To use Docker directly, run `docker build --target kwin -t fasttab-kwin-dev
.devcontainer`, then `docker run --rm -it -v "$PWD:/src:ro" -w /src
fasttab-kwin-dev bash` and use the same commands.

The native effect builds and links against KWin 6.8.4. It is disabled by
default and requires OpenGL compositing. It takes over KWin's primary
all-window and current-application modes, leaving the alternative modes alone.
KWin controls selection, cancellation and activation. The prototype paints
scaled windows through KWin, with a title and an icon fallback for missing
buffers. Labels are currently rasterized and uploaded during paint; this is
a potential cost to measure later. CMake uses Zig 0.14.0 to build a PIC
static library. The C++ adapter owns frame dimensions, output scaling, and
window lifetimes. Both backends use the same Zig grid layout and directional
navigation. Five new core tests exercise empty lists, partial rows, large
grids, wrapping, stale indices and boundary cases.

The X11 baseline on this branch passes `zig fmt --check .`, `zig build`, and
all 56 tests in the original FastTab dev container with Zig 0.14.1. Zig warns
that it targets glibc 2.41 instead of the container's 2.42. Hardware timings
and interaction tests remain open; test-suite timings are not switch latency.

### Verification so far

- **Passed:** a clean Release build and two plugin load/unload cycles in a
  private KWin 6.8.4 virtual session. The smoke test checks that FastTab starts
  disabled and that KWin reports the expected state after each D-Bus call.
- **GPU setup:** KWin's virtual backend now runs on the GeForce RTX 3060 Ti
  using OpenGL ES. The NVIDIA driver needs its matching GBM and EGL libraries
  as well as the render node. The helper below mounts these read-only on KDE
  neon and does not expose the host display, D-Bus session, or network.
- **Mixed-client integration passed:** KWin 6.8.4, Qt 6.12.0, KDE Frameworks
  6.32.0, NVIDIA 580.196.07, GCC 13.3, 1024×768 virtual output at 60 Hz and
  scale 1. Two native dialogs and one XWayland
  dialog cycled forward and backward. Alt release activated the selected
  window exactly once and Escape preserved keyboard focus. Both 90 ms and
  zero TabBox delay passed. A rapid Alt+Tab committed once without a lingering
  grid. Closing the selected dialog while holding Alt left two candidates and
  a valid selection. After unloading FastTab, KWin opened its internal
  switcher again and Escape restored focus. A separate test-only framebuffer inspection
  confirmed three distinct previews, titles, and the selected border.
- **Shared-core input checks passed:** Super+Tab and Super+Shift+Tab stay
  within the two native dialogs, excluding the separate XWayland application.
  Releasing Super commits the selection. Both Alt keys and both Shift keys
  are exercised. Left and Right move one slot. A Shift
  tap reverses on release; Shift+Tab does not reverse twice. Enter commits
  once even with Alt still down. Mouse hover is a secondary highlight, never
  the keyboard selection. A click on another cell commits it. The integration
  driver checks keyboard priority and click activation for both delay settings.
- **Mixed-DPI input passed:** with two virtual outputs, the test moves the
  pointer from a 100% output to a 125% output, verifies the destination scale
  reported by KWin, then clicks a cell on that output. `kscreen-doctor` sets
  the scale inside the isolated session; `kwin_wayland --scale` alone only
  changed the virtual framebuffer dimensions on this version.

The grid uses the X11 layout's 16 px outer padding and 12 px gaps. A single
translucent rounded panel shows through between previews. The selected cell
gets a blue fill and outline; hover uses the same colors at lower opacity.
Icons are centered over the bottom edge of each preview slot, at 25% of the
slot height with a 5% overhang. Titles use the full width below the icon.
They follow **System Settings → Fonts → General**, falling back to Qt's
application font. The grid reserves the measured line height and an 8 px
gap per row, then scales the panel and text together to fit the output.
The panel and highlights use KWin's native rounded-corner and border shaders.
Multi-row layouts were visually checked at 100% and 125% scale.

KWin 6.8 paints the software cursor before FastTab's post-scene grid.
While a visible themed mouse cursor overlaps the panel, FastTab hides the
scene copy and paints the same sprite last, using KWin's hotspot and size.
Leaving the panel or closing TabBox restores KWin's cursor. Verified with
`KWIN_FORCE_SW_CURSOR=1` at 100% and 125% in the virtual compositor.

![Virtual KWin test: native dialog B selected between dialog A and XWayland client C](src/kwin/tests/virtual-grid.png)

### Keyboard shortcuts

The installer adds Super+Tab and Super+Shift+Tab to KWin's current-application
actions, moving them from standard window cycling or Overview if necessary.
It keeps other bindings, including Super+W for Overview. If a different action
owns a shortcut or Overview would lose its only binding, resolve the conflict
in **System Settings → Keyboard → Shortcuts → KWin** and rerun `--install-only`.
Uninstalling from the Wayland session restores the previous bindings if the
affected actions have not been customized since installation.

| KWin action | Recommended shortcut |
|---|---|
| Walk Through Windows | Alt+Tab |
| Walk Through Windows (Reverse) | Alt+Shift+Tab |
| Walk Through Windows of Current Application | Meta+Tab (Super+Tab) |
| Walk Through Windows of Current Application (Reverse) | Meta+Shift+Tab |

Use arrows or tap Shift while the grid is visible. Release the activating
modifier or press Enter to commit, or press Escape to cancel. Hovering a cell
does not change which window the keyboard will activate. Click to select it.
The test harness sets shortcuts only in a temporary configuration.

### Running the integration test

To reproduce the lifecycle check, build the image above and run this from the
repository root. Override `RENDER_NODE` and `NVIDIA_DEVICE` for other GPUs.

```sh
bash .devcontainer/kwin/run.sh bash -ec '
    cmake -S src/kwin -B /tmp/fasttab-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DFASTTAB_BUILD_INTEGRATION_TESTS=ON
    cmake --build /tmp/fasttab-build
    FASTTAB_FILTER_TEST=1 timeout -k 2 25 bash src/kwin/smoke-test.sh /tmp/fasttab-build --integration
    OUTPUT_COUNT=2 DELAY_MS=0 timeout -k 2 25 bash src/kwin/smoke-test.sh /tmp/fasttab-build --integration
  '
```

The driver is opt-in, has no install rule and runs only in a private virtual
KWin container session. Without `--integration`, the script only checks plugin
loading. `fasttab.paint.debug=true` logs time from TabBox notification through
the first grid draw submission. This excludes KWin's delay and does **not**
measure GPU completion or presentation. Initial clean-container runs without
capture took 79–81 ms on first use and 0.5–3.1 ms on the second gesture.

**Cold-start finding:** an instrumented run attributed 72.5 ms of a 76.2 ms
first submission to KWin's first lookup of two shader variants. FastTab now
requests both when the effect loads with KWin's GL context current. This moves
compilation to load time; it does not eliminate compilation. KWin retains
ownership, and paint still resolves shaders for the current context. Three
fresh virtual sessions at `DelayTime=0` then submitted the first three-window
grid in 3.64, 3.36 and 3.47 ms. These are small-sample diagnostics, not
input-to-presentation benchmarks.

For the next manual check, use a nested, GPU-backed KWin 6.8.4 Wayland session
with its own configuration and D-Bus session. Point `QT_PLUGIN_PATH` at the
build's `plugins` directory when starting the nested compositor. Set
`QT_LOGGING_RULES=fasttab.kwin.debug=true` to log claims, selection IDs,
and releases. From a terminal **inside that nested session**, run:

```sh
qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.loadEffect fasttab
# Open at least two native windows and one XWayland window. Test steps 4–6.
qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.unloadEffect fasttab
# Confirm Alt+Tab now shows KWin's normal switcher again.
```

### Milestone 1 — Prove native switching

1. [ ] Record the existing X11 behavior and baseline timings on the target
   hardware. Include quick Alt+Tab, held Alt, reverse cycling, and cancellation.
2. [x] Pick one Plasma 6 release. Record KWin, Qt, KDE Frameworks, compiler,
   Zig, GPU, driver, refresh rate, and scaling. Set up a nested KWin Wayland
   session with matching development headers and an isolated configuration.
3. [x] Build a minimal C++ effect with CMake and plugin metadata. Verify load,
   disable, unload, and recovery to the default switcher before adding drawing.
4. [x] Connect TabBox signals. Claim only the normal switcher mode when ready.
   Log the ordered list, selection, and close events. Check behavior with both
   the default delay and `DelayTime=0`.
5. [x] Draw a basic grid on the pointer's output. Highlight KWin's selection,
   render scaled windows directly, and use a fallback for unavailable content.
6. [x] Test Tab, Shift+Tab, rapid Alt release, Escape, and a window closing
   mid-gesture. Confirm that KWin commits or cancels exactly once.

**Exit:** a native grid switches between Wayland and XWayland windows without
the default UI appearing underneath. Disabling the effect restores KWin's UI.

### Milestone 2 — Measure and choose the renderer (deferred)

7. [ ] Timestamp input, `tabBoxAdded`, first grid draw, and presentation.
   Use compositor presentation timing or an external recording for end-to-end
   measurements. A paint callback alone does not establish screen latency.
8. [ ] Compare X11 FastTab, stock KWin with default and zero delay, and the
   native prototype. Separate first invocation from repeated invocations.
   Record sample counts, median, P95, P99, missed frames, and the fraction of
   windows with real previews on the first frame.
9. [ ] Repeat with 10, 30, and 100 windows; minimized and hidden windows;
   native and XWayland clients; video and games; mixed-DPI monitors; and high
   refresh rates. Measure hidden CPU/GPU work and additional GPU memory.
10. [ ] Profile expensive draws. If direct rendering misses the target,
    prototype bounded cached and hybrid rendering. Repeat the same workloads,
    including resize, lock/unlock, and renderer reset. Validate on a real
    Plasma session after nested testing, since nesting changes presentation.

**Exit:** record the winning rendering strategy, measurements, and any missed
targets. Resolve first-frame bottlenecks before expanding the UI.

### Milestone 3 — Share the Zig core

11. [x] Run `zig build test` as a baseline. Share platform-neutral layout and
    navigation. Keep KWin's window ordering authoritative during a TabBox session.
12. [x] Test empty lists, incomplete rows, stale selections and reverse traversal
    in Zig. Test window removal and cancellation in the compositor that owns them.
13. [x] Add a position-independent Zig static library target and C declarations.
    Define ownership, buffer capacity, invalid IDs, and error returns. Link the
    library into the effect without making KWin a dependency of `zig build`.
14. [x] Replace prototype layout and navigation with Zig calls. Verify one
    selection change per input. Allocation profiling and latency benchmarks
    are deferred to milestone 2.

**Exit:** both backends use the same tested grid and navigation logic. The X11
build and tests pass, and the plugin meets the chosen rendering budget.

### Milestone 4 — Restore feature parity and ship

15. [x] Support KWin's current-application mode for Super+Tab. Document shortcut
    bindings. Test left and right modifiers, reverse cycling, Shift tap, arrows,
    Enter, Escape, and release-to-commit. Investigate custom input handling only
    for gestures TabBox cannot deliver.
16. [x] Add mouse hover and click, preserving keyboard priority until the mouse
    actually moves. Match FastTab's titles, icons, highlight, spacing, and
    thumbnail quality. Validate fractional scaling and pointer-output placement.
17. [ ] Test rapid open/close cycles, no eligible windows, desktop changes,
    output removal, lock/unlock, effect unload, and resource cleanup. Verify
    unsupported modes fall back to KWin and no stale previews remain.
18. [ ] Run `zig fmt --check .`, `zig build`, and `zig build test`. Add a
    separate plugin build check for supported KWin versions. Repeat end-to-end
    measurements with all features enabled.
19. [ ] Document installation, activation, shortcut setup, optional delay tuning,
    supported versions, disabling, and uninstalling. Publish benchmark results
    and known limitations alongside the first opt-in Wayland release.

**Exit:** keyboard and mouse behavior match the X11 baseline, performance is
verified on hardware, and users can return to the stock switcher.

## Implementation references

- [KWin effect and TabBox hooks](https://github.com/KDE/kwin/blob/master/src/effect/effecthandler.h)
- [KWin effect rendering interface](https://github.com/KDE/kwin/blob/master/src/effect/effect.h)
- [KWin TabBox lifecycle and delay](https://github.com/KDE/kwin/blob/master/src/tabbox/tabbox.cpp)
- [Wayland protocol definitions](https://gitlab.freedesktop.org/wayland/wayland-protocols)
- [wlroots protocol definitions](https://gitlab.freedesktop.org/wlroots/wlr-protocols)
