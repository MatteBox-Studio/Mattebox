# Project Windows Platform Plugin

The project rebuilds `qwindows.dll` and a project-local QtGui with the tracked
DirectWrite patch. QtCore, QtNetwork and QtWidgets remain installed SDK binaries;
the SDK itself is never overwritten. Linux does not build these Windows binaries.
The QtGui build
disables OpenSSL during QtBase configuration; both QtGui feature headers match
the SDK, but this is not proof of ABI compatibility. The application package
uses QtNetwork's Schannel backend. Native printing and physical presentation
remain separate acceptance boundaries.

## Pinned Inputs

- QtBase v6.11.1: `59c81a3c2247b821b9b84b4eb8d939b77e07e276`.
- Vulkan-Headers v1.4.309: `952f776f6573aafbb62ea717d871cd1d6816c387`.
- Source and upstream licenses reside under `dev/third_party` as ignored,
  offline build-input caches, not main-repository submodules.
- `native-position.patch` and `backing-store-submit.patch` change only
  `qwindowsbackingstore.cpp`. The second patch sends an opt-in size receipt
  after successful full native layer submission; paint or a partial blit alone
  cannot grow shadows.
  For these same opted-in Widgets, replacement without static pixels releases
  the old native bitmap first. Static content keeps Qt's original copy path.
- `synchronous-resize.patch` changes `qwindowswindow.cpp` only: a window that
  explicitly opts in delivers native size changes synchronously while Windows
  owns an active size/move session. A thread-local reentrancy guard falls back
  to Qt's normal queued delivery; ordinary moves, other windows and other state
  transitions retain upstream behavior. Real pointer, mixed-DPI, compositor,
  reentrancy and full memory acceptance remain separate from the native probe.
- `drag-button-state.patch` uses OLE button state for mouse-mode drags whose
  initial OLE button-down is visible while asynchronous button state is empty.
  It also switches when asynchronous state disappears while OLE still reports
  a button and the foreground process has higher integrity. The original Qt
  asynchronous path is retained for ordinary foreground windows. Qt mouse mode
  can also include pen or touch input; real-device acceptance remains required.
- The patch and build checks are maintained and committed only in the main
  application repository. No custom dependency commit is required for a backup.
- CMake validates the SDK version, pinned official baseline, absence of unrelated
  source changes, normalized patched-file hash and reverse application of the
  project patch. A local dependency commit does not replace the official baseline.

## Moving Development Machines

Copy the complete application directory, including these two ignored source
caches and their upstream Git metadata, plus the matching Qt SDK and C++ build
tools. Copying `C:/Qt` alone does not supply QtBase source. Ordinary application
Git commits contain the small project patch, not another copy of Qt source or
history. A source-only Git clone needs these existing offline caches supplied
separately; configuration fails explicitly if they are missing and never downloads
them. Existing local dependency commits are preserved as historical data, not a
second application backup to maintain.

For a pristine pinned QtBase cache, apply the main-repository patches in order:
`git -C dev/third_party/qtbase apply ../../tools/qt_windows_backend/native-position.patch`
then `git -C dev/third_party/qtbase apply ../../tools/qt_windows_backend/backing-store-submit.patch`.
Apply `git -C dev/third_party/qtbase apply ../../tools/qt_windows_backend/synchronous-resize.patch`
to the pinned upstream window source as well.
Apply `git -C dev/third_party/qtbase apply ../../tools/qt_windows_backend/drag-button-state.patch`
to the pinned upstream drag source.
Apply `git -C dev/third_party/qtbase apply ../../tools/qt_windows_backend/directwrite-lazy-candidate.patch`
to the pinned DirectWrite sources. The full QtBase offline checkout is required
for this candidate; preserve existing dependency HEAD and local platform patches.
Apply `git -C dev/third_party/qtbase apply --ignore-whitespace ../../tools/qt_windows_backend/font-cache-order.patch`
to the pinned font cache source. It retires cache-exclusive request data before
calculating live engine cost in Qt's existing maintenance transaction; its
timer, cache ownership and live references remain unchanged.
Existing caches with the first patch need only the second patch.

## Ownership

Native window movement remains owned by Windows/QWindowKit. Alpha content
presentation passes a null destination to UpdateLayeredWindowIndirect, retaining
the exact existing physical position. It does not move the window back, intercept
caption input, change DPI policy, disable transparency or introduce a timer.
The size calculation is unchanged. Before layered presentation, the dirty
rectangle is intersected with both native target and raster-image bounds;
empty regions are skipped. Windows 11/125% logs showed y=-7 being submitted
without clipping and rejected with ERROR_INVALID_PARAMETER. The same rectangle
failed locally before this change and succeeds after it. No deferred resize,
timer, geometry reset, extra image or change to native movement is introduced.

The root Windows build invokes this standalone plugin build and copies the DLL
into `build/platforms` only when it differs. It never installs into the SDK or
other projects. `qt.conf` and the development launcher select the project plugin;
the SDK remains a fallback for unmodified plugins such as offscreen.
Runtime never builds, downloads or patches code. A portable package must include
this platform DLL plus its normal Qt runtime deployment, not rely on a developer
SDK fallback path.

## Verification And Upgrades

`projectWindowsBackendIsLoaded` rejects a silently loaded SDK platform DLL.
`repaintPreservesNativePositionAtFractionalDpi` failed at physical x=302 becoming
303 on the original plugin and passes with the project plugin. This is a paint
contract, not an artificial drag-acceptance test. The separate real-pointer tool
covers large native drags, button-hover repaints, released-pointer movement and
2.5-second observation.

On Qt upgrades, review the upstream code and this patch rather than changing
the version pin alone. Rebuild and rerun native state, movement, sizing, menu,
theme, mixed-DPI and lifecycle checks. Remove the patch once an official fix
passes the same regressions. Do not infer that no upstream issue exists merely
because inspected branches still contain the original implementation.

After backing-store-submit.patch, apply growth-receipt.patch in the same qtbase checkout. Opaque backing-store transfers acknowledge only successfully copied pixels for a pending growth rectangle at the matching native position and size.
