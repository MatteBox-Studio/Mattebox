# Explorer takeover: Arke / CRF comparison

Reference: local Arke `58d48987b930d7148ca09197a1385a3932781974`
(`v0.8.0-rc.1`). CRF baseline: `1ccd227` plus the current takeover changes.
This matrix compares the public Windows behavior, not the implementations'
source text. It supersedes earlier progress notes as the takeover parity ledger.

## Field result and acceptance rule

WPR field capture `70a8882c`, 2026-12-03 05:23:32–05:23:52 UTC, Windows build
26100: the operator reported a flash and WPR reported zero dropped events.
The process trace records three starts of the absolute system executable
`C:\Windows\System32\explorer.exe` with `/n, /Select, "<item>"`, all with
`ShiYeLine.exe` as parent (PID 7628). Each start is followed by a separate
Explorer factory activation. No CRF folder-verb or bootstrap process starts
in this trace. This establishes the caller's explicit Explorer route without
source access; it does not timestamp window presentation. Changing the folder
verb or shortening post-creation polling cannot route those commands to CRF
before Explorer starts. A caller-provided directory or selected-file command
can avoid that startup; the existing observer is the fallback for this caller.

Follow-up field comparison: the user confirmed that Arke also briefly shows
the system file manager in its independent-window mode. An Arke trace was not
captured, so the caller route and the two products' timings are still unknown.
The observed flash is no longer a CRF-only difference. Microsoft's documentation
distinguishes [folder verb dispatch](https://learn.microsoft.com/en-us/windows/win32/shell/launch)
from [Explorer-specific selection](https://learn.microsoft.com/en-us/windows/win32/api/shlobj_core/nf-shlobj_core-shopenfolderandselectitems).
[IShellWindows](https://learn.microsoft.com/en-us/windows/win32/api/exdisp/nn-exdisp-ishellwindows)
is a window collection, [out-of-context WinEvents](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setwineventhook)
are queued notifications, and [ShowWindowAsync](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-showwindowasync)
posts to the target window's queue. These APIs document no pre-display routing
guarantee. A short [Process Monitor](https://learn.microsoft.com/en-us/sysinternals/downloads/procmon)
capture can establish an explicit executable launch or show association activity;
absence of a new process cannot exclude reuse of an existing Explorer process.

Field capture owner: `dev/tools/Capture-Explorer-Route.cmd` starts Microsoft
WPR with `explorer_route_capture.wprp` for one action. The existing CRF export
starts at window admission and cannot identify the caller's launch route.
The external trace uses ProcessThread and selected Shell-Core keywords, with
two configured 8 MiB memory buffer pools and a 20-second default / 30-second
maximum capture window. It owns one uniquely named WPR session, stops or
cancels only that session, and writes a ZIP containing ETL, status, UTC bounds
and the user's flash observation. It does not alter CRF or shell associations.
ETL can contain process arguments and paths; share privately. This is launch
route evidence, not a screenshot or a guarantee that every Shell API is traced.

Timing-retest export 03:55:33 UTC (PID 4504): all four requests used the
Explorer observer and reused the overlapping location probe. Hide posts came
at 7/8/14/15 ms; confirmed invisible state still arrived at 205–256 ms after
discovery, 197–249 ms after the corresponding post. Each request selected one
file and committed Quit. Three counted SHOW events have timestamps 31–32 ms
after GUI admission, and one is 157 ms before it. The first captured HIDE is
109–125 ms after admission in the first three requests and 16 ms before it in
the fourth. These are event timestamps, not the first visibility state change
or a compositor frame: in three cases the observer had already sampled the
source as invisible before the first HIDE timestamp. There is no direct-entry
receipt. Overlapping location and lease setup did not remove the field's native
visibility pattern. The remaining comparison requires the Arke route for the
same receive-and-open action, before further changes to CRF's hide timing.

Export 03:38:26 UTC, PID 11220: four received-file requests took the observer
route; no registered-entry receipt. All four selected one file and committed
Quit. First hide was posted at 9–15 ms; the observer confirmed invisibility at
214–242 ms. All four leases recorded one visible SHOW 15–31 ms after GUI
admission. These observations establish neither the caller API nor the exact
first compositor frame. Cross-process DWM cloaking was rejected with access
denied in a separate owned-window probe and is not an Explorer workaround.

`CRoundedFrame-logs-20261201.zip`, export 01:12:50 UTC, PID 2380: five observer
admissions, five correct single-item GUI receipts, five `window-gone` results.
The STA posted hide 22–99 ms after discovery, and CRF first observed the source
as hidden 242–377 ms after discovery. Four leases counted one subsequent
visible SHOW, one counted zero. The user saw Explorer and CRF appear nearly
together. No primary folder-entry receipt, helper crash, or restore was logged.
The export proves post-creation takeover for these requests. It does not
identify the caller API, show when DWM first presented the target window, or
establish which route the same action took in Arke.

Latest field sample, export 01:57:26 UTC, PID 9248: five observer handoffs
selected the requested file. Four completed visibility summaries each count one
visible SHOW and one hide post; the fifth summary was not captured. All five
classified a folder before the lease reply and again before hiding. The STA now
classifies once per admission attempt after receiving the prepared lease, using
the current folder and guards. The SHOW summary records native event times
relative to GUI admission and verified paint; these are not compositor frames.

Field sample from the timing build, export 02:12:51 UTC, PID 2072: nine
successful selected-file handoffs and nine completed SHOW summaries. Each
successful handoff recorded one visible SHOW and one accepted re-hide post.
Eight SHOWs were timestamped 15–78 ms after GUI admission; one was 172 ms
before GUI admission. All nine preceded the verified selection-paint receipt
by 16–282 ms. The GUI admission marker precedes child-window construction;
the paint receipt follows it. These events do not measure simultaneous
compositor visibility, and neither marker is the first visible CRF frame.
No primary folder-entry receipt identifies the original caller. A separate
observer candidate was rejected as unsupported or incomplete without hiding.

Current-desktop replay on the timing build passed both the registered
stand-in selection and the direct `/n,/select` handoff, four Qt cases passed,
none skipped. The latter recorded no visible SHOW during the active lease,
so this replay did not reproduce the field re-show. Evidence:
`dev/artifacts/explorer-single-admission-20261201/native-two-routes.txt`.
Do not substitute this run for the field flash or for an Arke/CRF comparison.

Acceptance has two separate results: (1) requested directory and actual
selected rows reach a usable foreground browser; (2) the source HWND contributes
zero visible frames. Record both on the same action, on the same Windows build,
with only one integration owner active at a time. `EVENT_OBJECT_SHOW`, a posted
hide, `IsWindowVisible`, Qt paint, and `Quit()` success are distinct observations.

## Entry and routing

| Stage | Arke owner and behavior | CRF owner and behavior | Disposition / evidence needed |
|---|---|---|---|
| Normal folder / drive | `core/folder_handler.rs`: overrides `Folder` open and explore command plus empty delegate; journaled per user. | `FileManagerIntegration::registration`: now includes those entries, plus Directory, Drive, explicit Computer and Win+E entries. | Generic command lookup, quoting and value restoration passed in isolated registry. This does not prove which Windows verb the field action resolved. |
| Restore / upgrade | Preserves prior registry types/values; removes empty owned keys; setting and explicit restore route. | `apply` / `reconcile`: durable journal, compare before write, rollback, empty-key cleanup. | Keep CRF ownership checks. Installed association refresh, interrupted migration and cross-installation contention remain separate cases. |
| Packaged process lifetime | The Shell-invoked executable stays alive for the selection collector. | All physical folder verbs use `--shell-folder`. The package launcher waits for the runtime's per-launch event or exit, bounded at 8 s and outside the update lock. Both cold and forwarding runtimes signal at stand-in retirement; native namespace dispatch exits without starting a collector. | Extracted-package test checks that the Shell-facing launcher survives the empty 3 s selection interval while reusing the existing browser. |
| Virtual / unsupported targets | `core/takeover.rs::route_argument`, `main.rs`: routes known page roots to Arke; starts Explorer directly for unsupported targets. | `routeFolderArgument` before browser startup; direct absolute Explorer executable for unsupported Shell targets. CRF exposes Computer but has no matching Home/Recycle Bin pages. | Explicit product boundary. Exercise same target through command and observer; archive-path rejection must agree. |
| Cold “show in folder” | `main.rs::shell_window` starts `win_openinfolder` before forwarding; the short-lived launcher waits for selection collection to finish. | Production bootstrap helper starts before forwarding, waits for READY, forwards late selection via `FileManagerChannel`. A validated `--shell-folder` entry now starts the stand-in without requiring the entire registration journal to match; only the primary runtime reconciles it. | `systemRevealSelectsReceivedFileBeforeBrowserCreation` exercises the real reveal API with a pre-created stand-in. `dispatchedFolderVerbRegistersStandInBeforeForwarding` exercises actual Shell verb dispatch via an isolated class key, ready receipt and launcher retirement. The private desktop could not deliver real Shell selection to that stand-in; neither fixture substitutes for the original third-party button. |
| Stand-in identity and selection | One cloaked HWND and COM object per distinct PIDL; partial alias failure keeps the primary. Lifetime 3 s; 200 ms selection settlement observed on a 50 ms timer. Revokes cookies and destroys the HWNDs before forwarding once. | Cold bootstrap now uses distinct cloaked HWNDs and COM objects bound to the corresponding PIDL, retains prepared cookies until retirement, and preserves its primary on alias failure. The 50 ms tick checks 200 ms settlement; settlement or the 3 s limit retires registrations and HWNDs before a single selection frame. | Selection flags include focus, ensure-visible and edit, in addition to explicit select. Verify real profile-folder alias selection on the input desktop separately. |
| Running instance / window reuse | Resident channel; external location uses most recent workspace as a tab when single-window mode is on, otherwise opens window. | Per-installation `FileManagerChannel`; independent browser keyed by directory via `ChildWindowHost`. | Intentional window-policy difference. Same-location forwarding and packaged reuse passed; tabs are not a prerequisite for resolving the Explorer frame. |
| Win+E / Start | Optional Win+E association and runtime direct-launch detection; dedicated low-level shortcut lane. | CLSID command and direct-launch capability check with dedicated keyboard lane. | Key-policy fixture passes; physical input, saturation, foreground eligibility and Start/taskbar variants not covered by received-file replay. |

## Existing-window observer and presentation

| Stage | Arke owner and behavior | CRF owner and behavior | Disposition / evidence needed |
|---|---|---|---|
| Discovery / reconnect | `win_takeover.rs::run`, `look`, `scan`: Shell registration wake, 10 ms active tick, 2 s recovery/registration budget; seed existing handles. | `Watch`: Shell connection point, 10 ms candidate tick, 2 s recovery; seed Cabinet windows before admission; bounded discovery. | Similar route. Test Explorer restart, missed/coalesced registration, existing tabs, HWND reuse; no event before Shell creation is guaranteed. |
| Location and selection | Looking reads actual folder, falls back to provisional file URL, then hides. Selecting confirms real view before reading selection. | `readLocation` without selection for admission, provisional URL only as fallback; `GetSelection` after concealment. | Same broad order. Validate provisional mismatch, stale view, empty selection settling, slow provider and archive/namespace rejection. |
| Eligibility | Filesystem classification, intentional Home exclusion, Shift, elevation, test root and single-use bypass. | Same kinds of protection, plus explicit single-tab requirement, window incarnation token, global eight-candidate bound and parent recovery lease. | Intentional protections. Incomplete tab information is pending; confirmed multiple tabs are excluded. Do not treat a vacant successful COM lookup as an unknown tab. |
| Enumeration before hide | Gets browser from discovery scan; no second complete tab enumeration in Looking. | Discovery scan finds HWND, then `tabState` used to repeat the whole list before hide. | Consolidate classification input into the discovery snapshot while preserving the single-tab requirement. Recount at native commit. |
| First hide | `ShowWindowAsync(SW_HIDE)` posted directly on classifying STA. | The first location probe overlaps parent lease preparation. The STA reuses only a recent probe from the same Shell revision, then posts hide after validation and token receipt. | The primary lease can still gate first hide; neither implementation can intercept window creation through this observer. The reported delay after posting hide is not explained by this IPC dependency. |
| Source shows again | No equivalent explicit SHOW subscription in this reference's observer. | Thread-limited SHOW observer filters by exact HWND/token and reposts hide only during active lease. | Field occurrence confirmed; retained for recovery. It cannot erase a frame already presented. |
| Dispatch / acknowledgement | Reads selection after readiness, waits up to 300 ms if empty, submits open request; GUI success follows workspace/window activation request. | Same selection settle budget; verifies source hidden on STA and at GUI admission; `openVerifiedDirectory` waits for current view paint plus exact selected model rows. | CRF deliberately uses stronger receipt. That guards closing the wrong source but is not a DWM frame receipt. |
| Foreground | `main.rs::open_taken_over` passes source Explorer thread; `win.rs::bring_to_front` uses a short-lived thread to transfer input/foreground rights. | `ChildWindowHost` / `ApplicationWindowPolicy::reveal` apply existing window activation; no equivalent source-thread foreground transfer. | Open difference. Verify foreground HWND under real foreign foreground and permissions before adding any native input coupling. |
| Close | `Quit` after GUI result; restores on rejection, disconnected receipt or timeout. | Revalidates tab, location, selection, time and token; `Quit` success retains closing lease until destroy/deadline. | Keep stricter guard. Test navigation/selection changes during wait, delayed destruction and failure recovery. |
| Shutdown / faults | Dedicated STA, explicit shutdown, candidate restoration; reconnects Shell list on failure. | Disposable STA process, prepared leases restored by primary on failure, bounded recovery starts. | Host termination recovery fixture passed. Production COM access-violation root cause and simultaneous process loss remain open. |

## Reproducible probes and limits

- `FileManagerTakeoverTests::genericFolderVerbsResolveBeforeBrowserCreation`: real
  association-resolution API against an isolated registry key.
- `systemRevealSelectsReceivedFileBeforeBrowserCreation`: real Shell call against
  an already registered temporary stand-in, no global association write.
- `newExplorerSelectionHandsOffToPresentedBrowser`: real `/n,/select`, exact
  selected row and source retirement. Earlier one pass and one timeout do not
  certify the current source. Existing-window exclusion belongs to this probe's
  desktop safety check, not to the source review or isolated unit contracts.
- `visibilityLeaseRestoresAnOwnedNativeWindowOnCancellation` and
  `wireReceiptsReachTheActualExportAndCancelStaleGuiWork`: scoped visibility,
  stale receipts and actual ZIP evidence. Neither observes compositor frames.

The field caller is NetIM (内网通), using “打开文件夹” after receiving a file.
The repair applies to the shared Windows Shell route without caller detection.
Field comparison remains the same received-file action on both applications.
Do not infer compositor parity from sequential partial probes.
