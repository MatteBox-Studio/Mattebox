# PSH public component integration (2026-11-25)

## Scope and source

The comparison uses CRF commit `51ba945` as a common historical reference and the current `A:/PSH/PSH` worktree as the donor. Both worktrees contained independent uncommitted changes. The merge preserves CRF public owners and does not import PSH server, account, credentials or deployment pages. Source differences are evidence for review, not permission to replace entire files.

## Integrated owners

- Icons: save, import, export, terminal, server, play, stop and deployment use the existing Icons owner and catalogue.
- ActionButton and WrapLayout: secondary and masked text, owned trailing controls, outline-only presentation and label-preserving layouts coexist with CRF border-only, emphasized hover and right/center alignment.
- FileTable, FileDelegate and OptionSelect: generic record columns, optional add command, visible-row commands and opt-in cell editors coexist with file views, filename selection, artwork lanes and existing file gestures. FileTable owns row command widgets directly; Qt editor ownership remains with actual editors.
- MenuList and AppMenu: weak trailing row actions, ordinary command press-drag-release and popup cleanup coexist with CRF middle-click, command ordering, embedded controls and native discovery. Hidden MenuList retires its current editor.
- SideNavigation and NavigationSplitter: bounded per-slot availability motion and opt-in compact reveal reuse the existing sidebar and width-motion owners. Existing page navigation does not automatically expose the sidebar.
- AppDialog and WrappedTextInput: opt-in multiline forms, synchronous submit and footer commands retain CRF asynchronous commits, picker and cancellation routes.
- EntrySlide: one transition per panel, two snapshots limited to 16 MiB each and one Qt opacity frame; completion, hiding or destruction retires the resources. Oversize frames or existing effects skip motion. It is opt-in and has a component catalogue example.
- TextInput local file drops: at most one running inspection and one newest pending batch per adapter, with 32 paths and 32768 UTF-16 units per path. FilePathRequest publishes a separate retirement notification after the worker returns; existing local/network helper lanes perform inspection. No GUI-thread file probe or new worker lane is added.
- FileDrop: disabled views reject drops and copy-only models select CopyAction; CRF Windows TargetMoveAction handoff remains authoritative.

## Deliberate boundaries

CRF already owns more recent keyed toast, smooth-scroll drag routing, native artwork, browser tab and shadow lifecycles; older PSH implementations are not copied over them. PSH starfield login heading and transition helpers are server-page specific. TaskProgress::retireOverlay is only used by that server page and uses its own delay timer; it is not introduced into CRF. Text drag normalization and rich-label selection are integrated into CRF shared ownership, retaining lazy label selection. PSH's reported isolated-desktop continuous input result is supplemented by CRF tests; final current-tree acceptance remains pending.

## Evidence and outstanding work

Frozen source `3abbe456e1d81776de9e00420cf88a0543351010346c660bf8cda98158066264` passed the owned Windows and input-isolated Linux production-entry component-library test, file-drop and EntrySlide focused checks. Frozen source `84cb200d1db51f741ba1fd88b39f7993cfc018ae898c197ea62d5dd60ab13949` passed the drop cancellation, slow path, EntrySlide and both memory contracts on both platforms. Later changes require current-source reruns; these receipts are not final acceptance for the present tree.

Earlier expanded Windows application behavior had one system-artwork cache failure; the same case passed in an independent process. Expanded Linux application behavior had six failures, including three filesystem identity cases, one system-artwork cache case, a process barrier and a night starfield pixel assertion. Linux full file-browser behavior had four native transfer cases that observed handoff without a completion receipt. These are not covered by focused green tests and remain open until independently reproduced and resolved or established as fixture/environment boundaries.

Continuous held-pointer trajectory with horizontal and reverse movement passed CRF's Linux isolated XTest and the synthetic Windows/Linux case in a run whose source changed. Current-tree frozen rerun and Windows native physical-input acceptance remain pending. Windows physical sizing/popup replay and actual external provider behavior remain separate acceptance classes. No publication is authorized by this integration.

On 2026-11-26, Windows and Linux single/workspace memory checks returned success with bounded tab snapshot ownership, but parallel source changes invalidated the combined frozen receipt. The Windows native operation receipt fixture passed; the corresponding Linux real provider case exposed reproducible heap corruption during window teardown. The first detection is in QObject destruction and its root cause remains under investigation.

Follow-up 2026-11-29/30: the matching `FileBrowserTests::nativeOperationPublishesExactlyOneApplicationReceipt` case passed on input-isolated Linux with the real Thunar provider at frozen source `528300a1c86c85a36cc0a73eff2a3e46b2a58789e234792320ad5a55fdf015dd`. An AddressSanitizer build also completed that test and teardown without a reported heap overflow/use-after-free; its process nevertheless exited nonzero because LeakSanitizer reported 17691 bytes in 618 allocations with Fontconfig/GLib allocation stacks. This is not a clean sanitizer pass and does not establish the historical corruption's cause. A separate historical ASan report (`dev/artifacts/acceptance/asan-tab-failure.log`) exposed an invalid `LocalFiles::completeReload` key reference after hash removal; commit `1c822f4` changed that parameter to a value and its separate ASan retest passed (`asan-tab-retest.log`). The relationship between that fault and the 2026-11-26 window-teardown incident is unproven. Keep the incident open rather than claiming a repair or current reproducibility from these results.
