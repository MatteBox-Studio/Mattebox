# Application Update Pipeline

## Status And Scope

Verified publication uses `release_git_backup.py` for the local commit and the
optional private GitHub `main` mirror. Configure `releasebackup.githubRepository`,
`releasebackup.authorName`, and `releasebackup.authorEmail` in the local Git
configuration. The mirror uses the repository owner's noninteractive Git credential
and `releasebackup.githubProxy` (default HTTP port 1081). It verifies privacy and
write access, pushes the verified commit without force, and reads back `main`.
The receipt records local and remote completion separately; retry it with
`release_git_backup.py --receipt <path>` without repeating publication.

The Windows publication build now requires extracted registered-folder and
selection entry acceptance (`--browser-entry`) in addition to the signed native
launcher smoke. Failure propagates before upload or discovery-pointer commit.
This is owned-desktop HWND/UIA evidence; separately authorized real system API
probes are recorded in the window migration matrix and never run implicitly.

### Closure Checks (2026-10-23)

This dated block is the current acceptance ledger. Pending wording in older
milestones below records historical boundaries, not additional current claims.

The shared completion dialog places the secondary choice left and primary right;
release preview uses ReleaseNotesView, the same owner as About. Day popup shadow
opacity is 0.30, night stays 0.65. Their selected Windows/Linux native checks pass.
The cold history-menu action measured 3-16 ms on Windows over six scales/day/night;
this is not a certificate for first presented pixels or every physical desktop.

Signed versioned JSON object changes use ReleaseData before installed business
stores load. The common packager includes bounded plain defaults in the signed
inventory; links and unrelated files are rejected. See release_data.md.

Publication transport retries a disconnected GET/HEAD at most three times.
Mutation requests are never blindly replayed. A lost multipart PUT response first
checks its identity-bound persisted receipt; accepted bytes are not resent, and
an unaccepted part reuses the same pinned buffer with a three-attempt bound.
TLS, authorization, malformed receipts and content changes still fail closed.
Source fingerprints sort canonical project-relative paths, never host Path
collation, so Windows and Linux can attest to identical publication inputs.
The extracted-entry owner writes a bounded atomic acceptance receipt bound to
product, profile, complete application configuration, trust anchor, signed target
identity, retail archive bytes and source fingerprint. New publication and full
supplement require this receipt before contacting the gateway. Native-only
publication reuses the same tested signed target identity; a signature alone is
not an entry-acceptance receipt. Packaging and extracted acceptance share one
compiled launcher/runtime metadata verifier. Standalone verifier runs attest on
their host; Windows-to-Linux delegation retains parent-owned source/archive
guards instead of hashing the same mounted checkout in every nested child.

Actual isolated Linux retail UI updated 0.2 -> 0.3-beta-1.1 from the real gateway
with a 3.83 MiB cumulative package. Later/reopen retained Ready without another
completion prompt; online revalidation, native replacement and real relaunch
completed. Full signed inventory, expected release ID, preserved settings marker
and unchanged source fingerprint were verified. See
`build/real-linux-installed-verification.json` and the external
CRF-update-acceptance/linux-real-ui evidence.
Both platform 0.3-beta-1.1 and 0.3-beta-1.2 candidates were promoted as identical tested bytes;
fixed downloads now resolve to the corresponding encrypted retail packages.
Actual Linux 1.1 -> 1.2 used the 1.99 MiB direct-predecessor package, then the
history UI rolled back to 1.1 and relaunched. All 86 installed file contents and
permissions match signed inventories; the retained newer launcher is independently
verified against its newer signed full inventory. The settings marker survived.
Both platforms' 1.2 cumulative origins reset while preserving the direct 1.1
predecessor. The hover editor now reads the public selection model instead of
capturing a stale checked flag. Six scales/day/night and affected client/history
and publisher checks passed on Windows/Linux at source
81a63741e3782b5d27ee77d5ed78762f3ecc367060022a5a72f5ae5c69ca0a16.
Post-commit cleanup transport/JSON failures report pending recovery without
replaying the publication commit.
The real Linux 0.3 -> 1.0 path selects the encrypted 19.4 MiB full package,
recognizes a password generation change, retains the running installation and
archive after wrong-password/cancel, and retries with the correct password.
Same-version online archive replacement opens the local/newer-package choice.
The newer native worker repaired a legacy shared signature and completed the
previously failing installation. All 88 installed files and modes were verified.
Snapshot compaction now preserves both detached identity documents via the common
adapter; legacy recovery accepts only identical active metadata with a valid
signature, never a different manifest or invalid signature. History/retail/handoff
and provenance contracts pass on Windows/Linux at source
173ad4601989de118e7c2b92bf8eeb5386f0dc84d8a0938a6149d177d3aaff4e.
Actual UI acceptance also covers pinning, retention persistence, deleting a pinned
backup, the empty-state gap, and a 1.0 -> 0.3 -> 1.0 round trip. The release-data
replacement ran once; later user edits survived restart and the round trip.
Both platform 1.0 candidates were promoted with verified fixed downloads and no
pending cleanup. Test policies were removed and the original publisher password
generation restored before the final 0.2 baseline packaging.
The initial 0.2 public baseline was restored through an empty owned channel and
the normal first-publication path; no production downgrade API was introduced.
The one-off isolated-channel operation backed up all 19 prior objects before
fencing publisher writes, retained ownership/trust/pause, and verified the empty
state before normal publication. Full supplement preserves each tested native
release identity and initial origin/latest baseline, with no dirty files or
candidate slot. Both fixed URLs select encrypted retail archives. Actual public
GET bytes match the extracted-entry-verified local packages. The final 12-object
layout has no obsolete top-level directories or long hash alias files, and
ordinary application update detection resumed on both profiles. Evidence:
`build/update-channel/closure-final-initial-baseline.json` and the external
`CRF-update-acceptance/final-initial-packages/receipt.json`.
The desktop tool's kernel-asset path error was repaired on 2026-10-23: its
long-lived REPL retained a missing temporary directory. Recreating the exact
package.json parent let the tool regenerate its own assets; minimal JavaScript,
the documented desktop import and window enumeration now succeed. No product
code, tool binary or private helper protocol was modified. The process-memory
diagnostic emitted only temporary paths, not a memory dump.
The separate desktop capture service still reports FrameArrived/window-capture
timeouts; refreshing selection and resetting its documented session did not
restore capture. Input desktop Default opens in the active console session.
On 2026-10-23 the user independently confirmed the current Windows taskbar icon,
clicking/switching and opening the version menu, and expanded-menu zoom tracking
without clipping. These are user-reported manual acceptance, not automated
screenshots. They close the corresponding current-system presentation gates;
do not require a desktop-app restart or duplicate screenshots for these gates.
This does not certify untested physical mixed-monitor combinations or unrelated
continuous native-resize behavior. The existing update_ui_contract already
asserts open-popup 200/85/175/100 percent transitions, screen/control bounds,
footer alignment, font scaling, empty-state spacing and shared selection pixels.
The isolated Linux retail session also displayed the authored C icon in the real
XFCE taskbar and accepted actual About/history clicks and open-menu Ctrl-wheel
zoom. Evidence is under CRF-update-acceptance/linux-real-ui/1792727002800966854.
This session used the previously installed 1.0 acceptance copy, not a claim of
another final 0.2 publication. Host pointer devices were disabled only inside
the existing owned nested X11 server; the parent input desktop was not modified.

The subsequent taskbar restore flicker report reopens only that presentation
behavior, not the accepted menu geometry. The shared identity owner previously
rewrote both native icons and Shell properties on every Show/restore. A native
message observer with the real embedded icon reproduced eight writes from four
unchanged applications and two writes from one shell restore. ApplicationIdentity
now reads actual HWND icons and property values and mutates only differences,
including repair after icon/property loss; there is no handle-only cache or
timer. Window, shortcut and launcher callers retain this common owner.
Windows/Linux desktop_shortcut_contract, native_window_shell, shadow_cache and
bitmap integrity checks pass at source
087c2cd689dd704504570870b874208eb4c3f81b5a4e39f1a144f8ab0d4739bb.
The shadow suite's two inherited assertions were reconciled with the existing
0.10 surface-depth and 0.30/0.65 popup-depth policy without changing rendering:
both themes retain bounded faint surface pixels, and actual popup alpha must
match the common Popup role; independent depth/continuity tests remain intact.
Both main and launcher targets were incrementally rebuilt, and main-source
entry screenshots succeeded on owned non-input Windows/input-isolated Linux
desktops. Native before/after reports are build/restore-baseline.txt and
build/restore-fixed.txt. No public package, version or channel was replaced.
The observed redundant mutations are fixed; continuous physical taskbar/DWM
presentation of the reported transient still requires separate acceptance.

### Download Detail Spacing

The shared presentation owner uses two ASCII spaces on each side of every
download-detail separator. Speed/status, received/total, percentage and optional
remaining time use the same spacing in all states; fonts, row/track geometry,
single-line elision and scheduling are unchanged. Windows/Linux presentation and
actual UpdateCard contracts passed for frozen source
07807e69a39f0acb7f7cce88adc2c346a6d8900dedfc18a774cd5c53b27bceb4.

### Retail Handoff Acceptance

update_retail_handoff_contract calls production prepareInstallation from an
owned installed-runtime parent, not a replacement deployment implementation.
Disposable signed fixtures cover encrypted outer/plain inner 7z, missing/wrong
password, cancellation, successful retry, cross-major replacement, actual parent
exit/native worker authorization/relaunch, obsolete-file removal and preserved
configuration. Invalid attempts leave the archive and active files intact with
no retained staging job. Process-path ownership remains strict.

The consolidated Windows/Linux update scope passed at frozen source
713d67b67caca5031831e861592b0d6911841d7f0f26530c6c8ef204e5bae438:
12 selected native contracts and the selected update/candidate/archive/packaging/
icon Python suites. Opt-in live tests remain explicitly skipped, not passed.
Latest extracted real GUI entry checks passed for Windows, Linux X11 and Wayland:
build/release/reports/closure-{win,linux,wayland}/entry.json. Their local archives
are croundedframe-v0.2-release-win-x64-b21ed21aec70.7z and
croundedframe-v0.2-release-linux-x64-54662e0f59c1.7z, built before the spacing-only
change above. They were not uploaded. The read-only live fixed-download check is
build/update-channel/closure-manual-download-acceptance.json; it verifies both
public signed targets and HEAD responses, not full online replacement or history.

### Application Icon And Desktop Integration

The accepted bitmap is pinned by dev/config/application_icon.json. Its geometry,
colors and rounded C opening are not redesigned by the exporter. Native ICO,
multi-resolution PNG, Qt resources and X11 ARGB words derive from that one master.
Generation is development-only; every affected native target checks output drift.

upstream reference owners are main.cpp::configureWindowsTaskbarIdentity and
launcher_desktop_integration.cpp::repairExistingLinuxDesktopEntries. The latter
is imported with source/output hashes, not rewritten as a second scanner. The
adaptation changes product identity and runtime/branding paths and excludes upstream's
legacy /home/software migration. Existing foreign entries and entry permissions
are preserved. Qt Widgets native-surface lifetime hooks replace QQuickWindow hooks.
Windows publishes RelaunchIconResource before AppUserModelID, as in upstream; main,
children, native updater and shortcuts share that owner and product identity.
Both EXEs embed the same ICO; packaged shortcuts/taskbar properties prefer the
external runtime/branding/application.ico, matching the reference policy.
Linux registration uses the matching desktop-file ID/StartupWMClass and PNG.
Source mode registers a separate hidden .source desktop identity for Wayland,
without overwriting the installed entry. Screenshot/acceptance modes do not
register desktop entries. RuntimePaths::launchTarget owns the adjacent outer
launcher selection for main identity, manual shortcuts and update install roots.

2026-10-22 evidence:

Latest launch-target owner regression: runtime_paths_contract,
desktop_shortcut_contract and update_client_contract passed on Windows/Linux
for frozen source dac74e6526ce07937627dc272b7bd7fce1807a6474cea752e8dec9d5096d5d25.
Both formal main/launcher targets were subsequently rebuilt on both platforms.
build/application-icon-final-native.json verifies the real Windows main HWND
and both embedded EXE icon groups. build/application-icon-final-wayland.log
records the real Qt Wayland backend and set_app_id(croundedframe.source);
the corresponding screenshot is nonblank. These remain native/entry evidence,
not a claim of physical Explorer/GNOME/KDE taskbar screenshot certification.

| Entry | Evidence and boundary |
| --- | --- |
| Windows source main | build/application-icon-native-2.json: actual main HWND, Frame.CRoundedFrame.Runtime, large/small HICON, native 40-pixel artwork RMS 8.65; both formal EXEs have one embedded icon group, previously zero |
| Windows retail | build/release/reports/icon-acceptance-win/entry.json: encrypted outer/plain inner archive, signed inventory, SDK-independent root entry, both EXE resources and real runtime HWND/ICO verified |
| Linux X11 | DesktopShortcutTests and LauncherUiTests verify real _NET_WM_ICON CARDINAL data; localized desktop/menu repair preserves foreign entries/permissions and is idempotent |
| Linux retail X11 | build/release/reports/icon-acceptance-linux/entry.json: both archive layers, signed inventory, packaged PNG/ICO hashes and real root entry passed |
| Linux retail Wayland | build/release/reports/icon-acceptance-wayland/entry.json: actual Wayland backend, no X11/offscreen fallback, both archive layers/inventory/icon files and real root entry passed; build/wayland-icon-protocol.log records set_app_id(croundedframe) |
| Desktop presentation | Explorer/GNOME/KDE/WSLg taskbar pixels are not certified by HWND/property or entry tests. Computer Use initialization currently fails with missing kernel assets. Do not claim physical taskbar screenshot acceptance from these records |

Local accepted archives are croundedframe-v0.2-release-win-x64-8cf7f780ea4b.7z
and croundedframe-v0.2-release-linux-x64-e80bfb66ca70.7z. Neither was uploaded;
public/candidate release slots were not changed by this icon batch. These entry
checks do not certify the unfinished history/online replacement matrix below.

### Committed Transaction Cleanup

Recovery retires a validated completed journal by atomic rename into its own
generation, without recursively deleting old program bytes on the launch path.
A blocked old cleanup destination cannot reject an already committed program.
The next installation must still retire any active completed journal before
creating its own; uncommitted journals retain strict rollback/recovery semantics.
A separate low-priority, controller-owned cleanup job handles retired generations
without holding the install lock or the check/download worker. Its lifetime is
joined on controller destruction; interruption leaves retryable owned residue.
The collector preserves active transactions, unknown siblings and configuration.
Finished job cleanup also recognizes the launcher's presentation record.
Windows/Linux transaction, client, UI and real process-handoff contracts passed
for this implementation. Failure baselines reproduced both the missing job-file
allowlist entry and the old committed-cleanup startup refusal before repair.

### Repeated Exact Update Base Identity

The pre-change real-process chain reproduced A -> patch B -> exact C failing
with Patch base identity mismatch, while A -> full B -> exact C succeeded.
An installed patch and full package carry different transport-manifest hashes
even when their complete authenticated program inventory is identical.

New exact packages retain legacy base_id and additionally sign base_release_id,
derived from the verified base's product/profile/version/complete file inventory.
The native package owner uses that content identity when present and otherwise
retains the strict legacy manifest-hash branch. A contradictory supplied content
identity is rejected even if the legacy manifest hash matches. A narrowed
predecessor patch may carry this proof even with legacy wildcard base_id;
ordinary cumulative packages remain unrestricted by it, and full packages cannot
carry it. Signed discovery excludes only a valid exact resource whose base
content identity differs, then reuses the existing cumulative/full selector.
Malformed exact metadata still fails closed, never silently falls back.
Windows/Linux protocol, package, client, UI, transaction, handoff and four Python
tool suites passed for frozen source d482c531f9d5cb5a298ebb5be96bb26f4f796abb113143a330604056acf33fec.
Publisher preflight checks
the same signed baseline identity before any upload. Installed metadata loading
is shared by restart preflight and the native transaction. Both validate the
same predicate, so a mismatch is caught before UI exit and checked again after
the process barrier. RSA, payload/critical hashes, deletion inventory and product/
profile checks are unchanged; matching a version string is never sufficient.

Selected Windows/Linux package, transaction, real handoff, client/UI and builder/
publisher/baseline contracts passed at frozen source
6b1341ccbe3cc591be58dd82ddb0bac643c3ab9652a048b0371f95e0e18db03e.
The report is build/continuous-update-acceptance.json. Real handoff coverage
includes full B -> exact C, patch B -> exact C, signed wrong-base rejection with
old-program relaunch, successful retry, and preservation of configuration.
Additional --legacy-probe runs passed both platforms with the actual pre-fix
binary saved before modification: an old parent/launcher hands off to the new
verified worker and completes the second exact update. These are local process/
filesystem checks, not a claim of a fresh paired online candidate promotion.

This is an in-progress migration. The application links the shared update
controller, transport and Widgets card and prepares signed ZIP payloads for the
native launcher service. An independent CRoundedFrame Cloudflare Worker and R2
bucket have been provisioned and ownership/trust-anchor health verified. No upstream
resource is a deployment target. Product discovery is configured for source and
packaged runs, but only packaged runs may replace themselves. End-to-end real
package acceptance is still pending; channel provisioning is not update proof.

upstream's first-run migration/bootstrap notice is deliberately excluded. New products
ship the native root launcher from their first installation and need no old-entry
conversion, directory-moving wizard, consent flag or one-time migration dialog.
Ordinary update progress, failure reporting and transaction recovery remain in
scope. Fresh extracted-package entry smoke must reach the real window without
an introductory migration prompt. Launcher-facing UI must use this template's
product identity and shared design, not upstream branding; that themed launcher UI is
not yet certified by the native launcher service alone.

### Native Progress Presentation Evidence

The native Windows/X11 renderer is imported from upstream's LauncherProgressWindow,
with product identity and committed palette/font adapted through one owner.
Normal installation uses status, percentage and a progress bar. Failure paths
use a single acknowledgement; the two-action test popup is not an installation
state. No upstream first-use migration prompt is included.

Launcher UI contracts passed on Windows and Linux under source fingerprint
`df1a8315f1f434577d9284f08f9c5d7b7fa6e1f7813a6f9d66813dd04a4074e4`.
Linux day/night pixel checks verify both the filled and unfilled track, with
captures at dev/artifacts/launcher-progress-day.png and launcher-progress-night.png.
The eight palette close/cancel/Esc/unchanged rows passed on both platforms under
`9ee5a45214588edf6e526b021c18c64823529518040cd23c1379b2081f9e290a`.
Native process barrier, transaction, package, handoff, client and update UI
contracts passed on both platforms; the main and root launcher targets built
successfully on both platforms. These are scoped local checks, not proof of a
new paired online candidate promotion or retail-to-retail replacement.

The test popup previously labelled Template product deliberately entered choice
mode and therefore hid progress. Its Linux synthetic key delivery was corrected
to synchronize and wake the owned event loop. Tests now label their window as a
test and exercise the single acknowledgement used by production failure paths.
Application identity is initialized before test settings access, so settings
errors cannot silently bypass committed launcher palette export.

upstream policy parity is a requirement, not a completion claim. The maintenance audit
uses infra/update_gateway/src/index.js, dev/tools/update_maintenance.py and
runtime_update_manager.cpp: one product pause across platforms, current-code
admission, quiet automatic checks, user-triggered notice, ordinary retry at the
next local hour and developer retry after 30 seconds. The fixed full-installation
entry uses a 307 redirect and validates the current public full marker before
bypassing maintenance. A provisional split-platform switch was removed before
acceptance; its two inactive CF records were verified and retired. Only the
global maintenance.json owner remains. Do not introduce new business policies
while adapting storage names, product identity or Widgets presentation.

Current formal retail packages were rebuilt after the process-exit repair and
their extracted real launchers passed on both platforms. Reports are
build/release/reports/maintenance-validated-win/entry.json and
build/release/reports/maintenance-validated-linux/entry.json. This verifies fresh
entry, signed payload and both archive layers, not an online retail replacement.

### Retail Archive Integration

The runtime now adapts actual 7z containers through the pinned 26.04 tool, using
anonymous UTF-8 stdin for passwords. ZIP patches retain their native streaming
reader. Both formats enter prepareInstallation and the same signed-payload,
launcher self-test, readiness and transaction path. Password input remains in
process memory only; wrong input retries inline in the shared dialog. Cancel or
failure keeps the old process and verified download. The archive contract and
tool pins are generated from the packaging facts, not duplicated per platform.

Configured product packaging embeds its current obfuscated full-password
generation, bundles the pinned native decoder and licenses, signs the inventory,
and exports an encrypted outer 7z containing one unencrypted standard inner 7z
plus the UTF-8 instructions. Windows-to-WSL packaging transfers signer and
password generation through an anonymous bounded input envelope, never argv or
plaintext temporary files. Source builds embed no default password.
Linux runtime-tree assembly uses an owned native temporary directory so DrvFS
cannot change executable/data permission bits. Only this mode-sensitive tree is
temporary; CMake intermediates, logs and manifests stay under build/, final
archives under dist/. The native temporary owner removes the tree on failure too.
An extracted retail identity is derived from the already verified signed modes,
not the publisher host's stat emulation. Real Linux-archive preflight on Windows
must match its native ZIP release ID; changing host permissions cannot define a
different release. Both payload bytes and stored archive permissions stay checked.

Publication accepts --full-package alongside the signed native --package. It
fully extracts and verifies the retail inventory against the native target before
network mutation. A signed retail.<profile> resource pairs with the same target's
full.<profile> ZIP: older clients retain their ZIP fallback, while current clients
prefer 7z only when full-package selection is needed. Exact/cumulative selection
is unchanged. Both resources participate in access control and reference-based
cleanup. Merely changing a suffix is never a container migration.

The first native client/password/UI Windows/Linux focused acceptance passed at
source 3a9045467f08004508c0d15cee5cf07baa3d675697185a50ba889eb003b71eb7;
build/update-channel/retail-client-acceptance.json preserves that report. Later
packaging and paired-resource edits require their own acceptance. Actual retail
publication, extracted application update and restart remain pending; fixture
extraction is not proof of that complete path.

`deploy_update_channel.py --initialize PRODUCT --apply` is the common product
provisioning entry. New channels use the normalized product name plus `-updates`.
An existing manifest on a legacy hashed hostname keeps its current resource names.
Deployment checks ownership before reusing a Worker or its bucket. It keeps signer and
publisher credentials in per-product OS credential storage. Reinitializing a
different product never silently rotates an existing trust anchor.

`publish_update.py` preflights the signed package and complete payload inventory,
resumes bounded multipart uploads through `ArtifactPublisher`, then reads back
the complete immutable remote artifact with a pinned ETag and checks size/hash.
Only then may it conditionally commit a per-profile channel pointer using the
previous ETag. It verifies the public/candidate manifest readback after commit.
Public publication and candidate promotion then verify /download/<profile> with
non-following HEAD requests: a noncached same-origin redirect, immutable full
package size/hash/filename headers and an unchanged signed public manifest.
Cleanup cannot start if this verification fails, even after a pointer commit;
test_update_publication_history.py locks that failure ordering. No full-package
body is downloaded for this check. The deployed Windows/Linux fixed routes have
passed this verification in build/update-channel/manual-download-acceptance.json.
They select only the public signed retail/full resource, never a candidate code
or a second mutable download pointer.
Candidate access codes stay in OS credential storage. Publication now emits
signed compact cumulative state, cumulative/default and direct-predecessor slots,
and retains the prior full bridge unless reset/major/same-version identity rules
require a fresh full. The signed metadata artifact joins the same discovery/CAS
snapshot rather than a second mutable pointer. Remote live publication, retention,
real package online acceptance and the remaining matrix are not certified by unit tests.
The release packager checks both native executables' `--application-info` against
product/version/protocol/trust-anchor metadata before signing a distribution.

Maintenance follows upstream's product-wide pause, not independent platform switches.
The authenticated gateway/coordinator owns one readable root maintenance.json,
independent of release-pointer and upload-pin generations. Run
update_maintenance.py status, or pause/resume with --apply. The --profile option
selects the resume verification platform only, never the pause scope.
Writes use CAS and fresh revisions; resume first
verifies the signed public snapshot and every referenced resource. Ordinary
<product>-Update clients receive bounded no-store schema-1 maintenance responses.
Valid current codes, developer audience and authenticated publishing stay
admitted, without granting developer requests private candidate authorization.
Like upstream, a 307 full-installation redirect carries a full=<profile> marker;
only the verified current public full package can use that marker to bypass
maintenance, regardless of user agent. Candidate files cannot use this bypass.
Cleanup retains the policy. build/update-channel/maintenance-acceptance.json
records actual pause/admission/manual-download/restore checks on both profiles,
with public and candidate slots unchanged. No upstream channel is modified.

The developer panel exposes the upstream-compatible six-digit internal code even
when developer options are locked.
UpdateController owns validation, persistence, candidate-cache identity and state
invalidation on changes; checking, artifact download and restart verification all
use the same transport header. The code is never forwarded to another origin.
Locking developer options leaves the input and authorization available.
The gateway selects an authorized candidate automatically; invalid/missing codes
retain public discovery. Manifest GET/HEAD now returns the no-store advisory
`X-Candidate-Access` header: `authorized`, `missing-code`, `invalid-code`, or
`no-active-candidate` (no active slot takes precedence). `invalid-code` means
authorization was not admitted, including bounded-attempt rejection; it does not
claim the supplied digits are necessarily wrong. Explicit `channel=public`
still selects public bytes, even when the code is authorized. Explicit candidate
requests still reject unauthorized access; the header grants no artifact access.
The native transfer accepts only known values from successful same-origin HTTPS
manifest responses, never artifacts, redirect headers or failed responses. The
controller exposes feedback only after signature verification, never from disk.
Manual and automatic checks keep candidate authorization advisory data internal:
invalid/missing codes and inactive candidate slots display the ordinary signed
public Current/Available result, without authorization copy or another notice.
Public update version/download/preview actions and genuine network/signature
errors remain unchanged. A manual check joining an automatic job
uses the same completed snapshot. No extra dialog, toast, timer or cache owner is
introduced. Missing/unknown headers remain backward-compatible with old gateways.
Candidate GET/HEAD/Range require matching authorization
and cannot use shared public caching. Publisher verification uses explicit admin
authorization before a package becomes public. Superseded public artifacts remain
readable only until the new release has been read back and verified cleanup runs;
only actual current public/candidate dependencies are retained afterward.
Publisher candidate codes follow upstream's single shared version-family record,
candidate-access.json, containing only an RSA-OAEP sealed code and digest.
Both platform publishers reuse that record; CAS losers decrypt and reuse the
winner, and older version-family claims fail. Per-product OS storage retains
pending/active authorization without advancing active on a failed publication.
publish_update.py --sync-candidate-code --profile PROFILE --apply synchronizes
authorization without rebuilding/uploading or changing signed candidate bytes.
Promotion can recover the matching shared code on a second authorized machine.
The existing Windows candidate passed actual second-publisher recovery with
all public/candidate slots unchanged; candidate-access-acceptance.json records
the result. Linux tool contracts and both-platform Worker sync tests passed;
there is no live Linux candidate to count as live recovery evidence.
publish_update.py --rotate-candidate-code --profile PROFILE --apply explicitly
rotates the entire matching version family, not just the selected platform.
The shared gateway coordinator verifies signed snapshots/resources before writing,
uses a bounded encrypted write-ahead record, and restores interrupted platform
writes before admitting another publisher mutation. During incomplete writes,
candidate admission retains the prior family code. A lost response is resolved
through recovery and signed readback, not by blindly allocating another code.
No active local code advances before every matching platform verifies successfully.
Windows/Linux affected publisher/tool tests each ran 41 cases (37 passed, four
explicit-live skips); strict TypeScript and all 37 Worker contracts passed.
The deployed Worker source SHA256 is
8fa839ab6030335b4fbb0ecdc4e4cd47339324c57174d8940b5aa697d5509b58.
candidate-rotation-acceptance.json records actual rotation, old-code rejection,
and original-code restoration with every public/candidate release identity
unchanged. Only the existing Windows candidate participates in live rotation;
both-platform family writes and interrupted recovery are covered by Worker tests.
Changed source under the same version retains its code. CRF also retains the
authenticated shared code across newer versions by default, including fresh
publisher machines. Only explicitly requested rotation may change it. The upstream
release_slots.candidate_code has a separate preserve_existing option; its default
cross-version rotation policy is not CRF's authorization contract.
Source freshness stays bound to the signed release and promotion check, not the
access code. A new version updates the encrypted family version, not the code.
The active code is not advanced on a
failed commit/readback. Candidate promotion verifies the same source fingerprint,
signed release identity and pointer ETag and publishes the identical snapshot.
Public and candidate slots share one atomic per-platform state; legacy pointers
are read-only migration inputs, never a second writer after migration.

Candidate feedback regression matrix (deployed gateway, native execution pending):

| Behavior | Focused evidence |
| --- | --- |
| Both profiles, GET/HEAD, valid/missing/wrong/malformed code, inactive slot, explicit public, unchanged signed selection | worker.test.mjs manifest candidate feedback; all 40 Worker tests passed locally |
| Public Available/Current, manual/automatic, known/absent/unknown headers, retained download action | UpdateClientTest::candidateFeedbackKeepsPublicUpdatesAndOnlyManualStatus; native Win/Linux execution pending consolidated build |
| Manual joins automatic; offline does not replay authorization; foreign/artifact/failed/redirect response cannot assert it; invalid signature cannot publish it | UpdateClientTest candidateFeedbackManualJoinAndOfflineCacheDoNotReplayAuthorization / candidateFeedbackRequiresSuccessfulSameOriginManifestResponse / candidateFeedbackCannotSurviveInvalidManifestSignature; native execution pending |
| Rejected/inactive candidate checks use ordinary public status; public version/actions/notice eligibility preserved | UpdatePresentationTest::candidateAuthorizationStatusDoesNotReplacePublicActionsOrRaiseNotices; Windows baseline reproduced unwanted copy before removal; paired checks required |
| Existing card renders feedback once without another notice owner | UpdateUiTest::candidateFallbackUsesExistingCardStatusWithoutAnExtraNotice; native execution pending |
| Default retention, explicit rotation/lost response and concurrent publishers | test_candidate_access.py and test_candidate_lifecycle.py |

The original-code restoration preflight found both candidate slots empty (public
0.26 on both profiles), with shared encrypted authorization differing from the
read-only installed code. No rotation or publication was performed: the existing
rotation API requires an active candidate. Restoring that original authorization
and paired candidate signed readbacks remain blocked until coordinated candidate
lifecycle work supplies a safe active family. The coordinated 0.27 repair deployed
the product-owned gateway (source SHA256
0fa7f247e62be4d2dbfa095718a42ba57aa69b5ed5b1929b5830e3d20f0c70a0).
Live signed discovery still reports public 0.26 on both profiles and explicitly
reports no-active-candidate. No release slot changed during this deployment.
The native actualOriginalInstalledCodeDiscoversCandidateThroughNormalClient test
must run against the prepared candidate on both platforms before promotion,
using the original installed settings read-only and the existing managed proxy.

## Whole-Pipeline Migration Ledger

### Storage Layout Contract

New objects preserve the configured product spelling (CRoundedFrame), including
package, baseline and snapshot filenames. Both Python and Worker parsers accept
that spelling and the exact historical lowercase spelling; platform IDs and hash
digits remain strict. Existing signed URLs are not renamed or rewritten. Storage
tests compare writers and both reader forms across both platforms and all kinds.

The shared Python/Worker naming contract places the platform first. Packages
are directly inside each platform; metadata and channel directories sit beside them. Object
paths have at most three components, including the filename:

```text
channel-owner.json
win-x64/
  croundedframe-v0.2-release-win-x64-<hash12>.zip
  croundedframe-update-v0.3-release-win-x64-<hash12>.zip
  metadata/
    <product>-manifest-v0.3-release-win-x64-<hash12>.json
    <product>-baseline-v0.3-release-win-x64-<hash12>.json
  channels/
linux-x64/
  croundedframe-v0.2-release-linux-x64-<hash12>.tar.xz
  metadata/
  channels/
```

Package filenames carry version, platform, role and digest. There is no packages
wrapper or version directory. Versions remain in the filenames.
The Linux portable full archive keeps its actual tar.xz container; online ZIP
updates keep .zip. The contract retains legacy hashed URL parsing for migration.
Publisher upload and gateway admission now share canonical keys. Full/exact/
cumulative ZIPs sit directly in the platform root; compact signed baselines and
immutable discovery snapshots use metadata JSON. Upload receipts for canonical
keys bind the full key, and complete receipts must still match size and SHA-256.
Legacy hashed artifacts, snapshots and ZIP baselines remain readable. The live
CRoundedFrame bucket was relocated on 2026-10-21 by migrate_update_storage.py:
three immutable packages and three signed discovery snapshots were copied with
R2 SHA-256 checks and full publisher readbacks before the old objects were retired.
The actual root now contains channel-owner.json, win-x64 and linux-x64 only.
The report is build/update-channel/storage-migration-result.json. This preserves
the original ZIP bytes; it does not claim encrypted 7z wrapper support.

The sole state writer now uses <profile>/channels/state.json. Migration admits
both legacy independent public/candidate ETags and an existing unified state,
then retires legacy pointer objects only after the canonical conditional commit.
Signed envelope bytes, release IDs, versions and candidate code hashes remain
unchanged. Per-platform immutable aliases preserve old GET/HEAD/Range URLs and
the original multipart ETag, while R2 conditional reads use the actual backing
object ETag. Old writes are sealed by the migrated channel owner. New upload
descriptors, part receipts and public-admission records stay at three levels or
less; completed legacy receipts are removed only after checking the artifact.
Migration is retryable after copy, alias, commit or retirement interruption.
The six hash-named alias sidecars have also been consolidated in the live bucket:
each platform's channels directory contains aliases.json and state.json only.
Mapping identities remain complete inside the bounded, conditional JSON registry.

All authenticated writes go through one product ReleaseCoordinator Durable
Object. Its request queue serializes publication, uploads, relocation and cleanup;
ordinary client manifest/file reads do not enter that queue. R2 remains the sole
release-state owner. The deployment template provisions the isolated coordinator.

After signed manifest readback, publication/promotion invokes scoped cleanup.
Current public/candidate snapshots and every signed asset/full/baseline dependency
are protected, including an older full bridge. Upload admission pins protect
current-generation unfinished work. Stale multipart jobs are aborted and owned
receipts reclaimed. Cleanup writes a durable job before deletion, can resume after
failure without republishing, and blocks competing writes while preserving reads.
Use publish_update.py --profile <profile> --cleanup --apply for explicit recovery.
Every state commit gets a fresh revision to prevent content-ETag ABA; raw R2 ETags
are used for conditional writes, distinct from quoted HTTP concurrency tokens.
The Node substitute rejects quoted R2 condition ETags like the real service.

LiveStorageTests exercised real private probe upload, current-generation pin
protection, stale probe/receipt retirement and unchanged release slots on both
platforms, with evidence at build/update-channel/storage-cleanup-acceptance.json.
This does not certify the still-pending encrypted full-package/retail matrix.

This ledger is the acceptance boundary, not a claim that upstream is defect-free.
The native Win32/X11 progress/choice renderer is now extracted by the same pinned
importer as the protocol, with this product's caption and committed theme/font
snapshot (config/runtime/updates/launcher-theme). No upstream first-run migration prompt
is imported. Initialization/commit export the snapshot; palette preview/cancel
never write it. Jobs opt into presentation through a bounded presentation record,
without changing the native readiness argv/protocol used by older workers.
Only native UI resources are loaded while replacing runtime libraries. File
replacement/recovery run off the presentation thread; completion and progress
wake the native message queue/pipe rather than adding polling timers. Parent-exit
waits dispatch native events while retaining the same pinned HANDLE/pidfd checks.
New launcher UI, palette transaction and affected deployment contracts await
consolidated Windows/Linux acceptance. Backend window tests are not a claim of
physical-desktop presentation or fresh retail online upgrade acceptance.
Audit the upstream public update-manager interface, AboutPage connections, native
launcher/version-store owners, publisher options, gateway and associated tests.
Do not derive scope only from user screenshots or recently reported omissions.
No row may become complete from compilation, static source assertions or a
different row passing. Pending rows block claiming the template migration done.

| Behavior | Reference owner / regression | Template evidence / remaining work |
| --- | --- | --- |
| Numeric stages, aliases, very large numbers, same-version release IDs | app_version.py; RuntimeUpdateManager::isReleaseUpdate | Shared version matrix; native Win/Linux protocol passed |
| Writer grammar and downgrade prevention | publish_update.py; signed metadata | Python writers, native package reader and Worker accept dotted stage suffixes; Worker public/candidate numeric ordering matrix passed |
| Six-digit code, candidate isolation, code changes | internalUpdateCode; applyUpdateRequestHeaders; gateway | Persisted code/private-cache invalidation and header/redirect tests; candidate replacement/code revocation; one native constant-time comparison and one bounded attempt per request; independent per-product limiter deployed, no upstream namespace reused |
| Initial/check/current/new/paused/ready/error labels and preview | AboutPage updateStatusText/updateButtonText and Connections | Native presentation/UI contracts; download completion confirmation now exercised Win/Linux |
| Startup cache and automatic checks | restoreCachedManifest; scheduleAutomaticCheck/Retry; recordSuccessfulCheck | Signed discovery/pending archive restored on startup; cached discovery never substitutes the first session network check; one in-flight job and local wall-clock hour boundaries passed Win/Linux |
| Scheduling policy conflicts | Current runtime_update_manager.cpp vs older runbook cooldown text | Current source checks at least once per session, then local wall-clock hours; do not copy stale 2-3 day prose without resolving against tests |
| Manual admission, route changes and bounded retry | requestManualCheck; handleNetworkRouteChanged | Saved proxy changes notify the common transfer owner, abort only a changed live route, resume the same locked sink and cap route restarts at ten. No manual cooldown is invented from stale prose. Windows/Linux client/download/UI contracts passed together at 91aca836ed6580b9974b4b02c3e984cd1090c11a285f7f4243ece9c81c5f7675; build/update-route-publication-acceptance.json |
| Maintenance pause and user/developer/publisher admission | isMaintenanceResponse; maintenanceNoticeRequested; gateway maintenance marker | Product-wide upstream pause and verified-current-full bypass deployed and live verified on both platforms in maintenance-acceptance.json; public/candidate slots unchanged. Native Win/Linux automatic silence, manual notice, partial retention and hour/developer retry passed at 7eb87e3a098f3752de5f78fd1e174fc9eabba67e36beffb69f677f452634efa5 in maintenance-client-acceptance.json |
| Progress, rate, remaining time and pause | handleDownloadMetadata/Data/Finished; updateDownloadDetails | Identity-locked partials/ranges/hash/rate tested; remaining-time presentation boundaries passed selected native Windows/Linux contracts; full online retail UI remains separate |
| Durable pending download across app restarts | restorePendingDescriptor; partialDescriptorMatches | Atomic pending envelope; background signature/archive verification restores Ready without repeating completion prompt; corrupt cache rejected; Win/Linux client contracts passed |
| Completion prompt and restart label | downloadCompleted; updateCompleteDialog | Shared dialog and exact restart command; actual Widgets contract passed Win/Linux |
| Refresh before restart; changed version/ID/name/size/hash | requestRestartToApply; downloadedCandidateChoiceDialog | Online refresh preserves local archive; both choices implemented; failed new download retains local; Win/Linux client/UI tests passed |
| Explicit local choice still validates local bytes | continueApplyingDownloadedUpdate; applyDownloadedUpdate | Same native package preflight; additional security/error branch matrix pending |
| Offline transport vs TLS/HTTP/auth/signature failures | finishRestartRefreshFailure; test_app_update_offline_restart.py | Win/Linux restart matrix covers no route, DNS, timeout, TLS, authentication, 401/403/404/410/500 and invalid manifest; no direct fallback and no local archive loss |
| Exact/cumulative/full selection and major-version bridge | acceptSignedManifest; signed selector tests | Imported selection branches and native protocol matrix passed; real online cross-major retail deployment pending |
| Space/preflight/native worker readiness and parent identity | runtime_update_preflight; launcher_update | Native checks/handshake/process barrier implemented; detailed space/error UI parity pending |
| Replacement, interruption, recovery, user-data preservation | launcher_update; native transaction tests | Win/Linux failpoints and owned full/exact/cumulative/same-version relaunch passed |
| Difference-only validation and snapshot dependency protection | launcher_version_store/delta; version snapshot native/delta tests | Pinned upstream history/delta owner now protects changed dependencies only, preserves unrelated drift and quarantines affected corruption without blocking installation. Native Windows/Linux version_history_contract passed; explicit switching still validates the whole snapshot |
| Snapshot progress reaches the outer launcher | SnapshotProgressCallback; saveCurrent/saveCurrentForFullUpdate | Typed public history callback passes original stage/file/byte counters through VersionHistory and applyInstall. Launcher displays scan/migration/copy/verification/quarantine status with bounded updates and monotonic preparation progress; transaction failpoints remain a separate API. Windows/Linux history, transaction, owned handoff and encrypted-retail/historical handoff passed at 52592d641173833b916b75cad6befa317ae3046542a16f61602f0f7299148737; build/history-progress-acceptance.json |
| Next-start failed-install result and bounded cleanup | update_install_result; startup recovery | Native launcher recovers before collecting jobs under its install lock and no-runtime proof; eight reserved 16-KiB records survive without program bytes; previous failure restores Ready with a verified archive or Failed without one, matching upstream's inline state rather than inventing a dialog; Win/Linux model, real launcher, retry/process and client contracts passed |
| Public identity, history, switch, pins, delete, retention | rollback public APIs; launcher_version_store; AboutPage history footer | Authenticated public admission, actual snapshots, switch/pins/delete/1-10 retention and virtualized menu implemented. Windows/Linux native history, real encrypted-retail update followed by history handoff, and day/night Widgets menu contracts passed. Newer signed root launcher stays; runtime corruption cannot use that exception. Live fresh-retail publication/switch and legacy compatibility matrix remain separate |
| Interrupted history switch and legacy pin records | recoverInterruptedSwitch; normalizeIndexes; pinnedVersionCount | Windows/Linux actual filesystem recovery keeps committed runtime, restores uncommitted runtime, preserves user settings and is idempotent. Duplicate legacy/short pins converge without losing the pin; corrupt pin identity fails closed and cannot discard snapshots. Passed at 928f00696d5569f451667a638a280276b1da277f21252bd5ec503c9ab85b317a; build/history-recovery-acceptance.json. Cap-less old target and physical-shell presentation remain separate acceptance cases |
| Immutable upload, resumable multipart and CAS | ReleaseStore; r2_release_state | Independent Worker/R2; streamed upload, whole new-object readback and per-profile CAS tested/live |
| Local publication inputs remain bound to signed preflight | package preflight and common ArtifactPublisher | Full/exact/retail preflight pins compressed size/SHA256; upload hashes and streams one open handle, rejects changed preflight bytes before admission and checks concurrent local mutation before returning success. External product configuration is rechecked by the source freshness guard. Affected tools passed Windows/Linux with the consolidated route batch |
| Reused trusted remote resources use bounded HEAD | ReleaseStore.verify_resource | New uploads require whole-object verification. Published resources reconstruct trust from verified immutable signed snapshots; object ETags persist inside existing platform slot records, survive promotion, and fence changed objects. Windows/Linux affected tools passed (32 passed, one opt-in skip each), all 38 Worker contracts and strict TypeScript passed. Deployed a36f98943739ddeaf24c6ccc2cbc4548833be12ed2a553d1ae103f180f99cd6d. Live two-fresh-publisher checks per platform reused legacy signed records with HEAD only and unchanged slots; published-resource-live-acceptance.json. Fresh modern-record paired package publication remains separate |
| Exact publisher packages and full fallback | publisher preflight/asset slots | One publisher preflights signed full/base/patch target and emits exact slots; disposable-key tests passed; native pre-publication application proof pending |
| Cumulative baseline, direct predecessor and reset | reset_cumulative_update_baseline; test_publish_update.py | Signed fixed-origin/latest/predecessor state and dirty paths drive cumulative publishing through the same snapshot/CAS; local publisher conflicts/reset/major/candidate isolation and native compact origin/intermediate deployment passed; live remote publication acceptance pending |
| Candidate replacement convergence and batch codes | candidate publication and pending state | Shared encrypted family/CAS recovery, no-repack sync and explicit family-wide rotation passed Windows/Linux tools and both Worker profiles, including interrupted writes/lost responses; live Windows recovery/rotation restored original authorization and preserved all release identities. Actual paired fresh package publication remains pending |
| Candidate promotion uses identical tested bytes | --promote-candidate; source fingerprint and CAS | Publisher and Worker verify source/identity/ETag and identical public readback; legacy-state migration and stale/source conflict tests passed; live promotion acceptance still pending |
| First release, supplement full, resume/reuse, retention | publisher CLI and release store | Full baseline publish exists; coordinator-fenced post-readback cleanup, durable retry, upload pinning, dependency protection and real Win/Linux R2 probe retirement passed; supplement-full and real source candidate promotion/retention matrix remain pending |
| Full-package wrappers, password generations and fixed links | runbook full-package/launcher extraction contracts | Native ZIP compatibility plus encrypted 7z adapter implemented; fixed /download/profile selects signed public retail/full without a second pointer; actual Win/Linux bounded redirect/HEAD/signature readback passed, including while ordinary updates are paused |
| Retail outer 7z and plaintext inner 7z plus instructions | package_runtime.create_release_archives; runbook archive contract | Pinned 26.04, inner mx9 unencrypted, outer mx0 with header encryption, UTF-8 note, bounded one-level/legacy extraction and separate space checks; actual Windows/Linux retail build and extracted launcher entry passed; online replacement matrix pending |
| Password change detection and confirmation | read_full_package_password_revision; RuntimeUpdateManager fullPasswordRequired/submitFullPackagePassword | Product-private generation, embedded build header and signed discovery wired; raw stdin and shared inline retry tested Windows/Linux, cancellation retains old process/archive; real online rotation/installation acceptance pending |
| Launcher replacement without stranding an old client | runbook launcher self-test and installation barrier | Windows/Linux real encrypted full extraction/preparation, failed password/cancel retention, readiness/owned-parent exit/deployment/relaunch and subsequent history switch passed. Saved pre-history native probe chain passed previously; current online retail/legacy-GUI presentation remains unverified. Optional committed cleanup cannot roll back a successful install |
| Clone/product deployment and secret isolation | deploy_update_channel.py | Independent product names, OS secrets and trust-anchor/ownership checks deployed; no upstream resource modified |
| Retail acceptance on both platforms | extracted launcher and online update matrix | Retail entry smoke Win/Linux; real Win/Linux gateway download/extraction via existing upstream proxy; temporary WSL binary stdio relay retires all owned listeners/children; complete online retail replacement matrix pending |

References are read-only from upstream. upstream-specific component/proxy/Firefox business is
excluded from this app-update template; shared app-update behaviors above are
not excluded merely because they are missing in the template. Keep public and
candidate pointers separate. Never claim an offline probe is an online retail
upgrade, or a transaction rollback is user-selectable version history.

The real parent-exit regression reproduced four false executable mismatches in
120 Linux attempts before repair. The pinned process handle/pidfd now proves exit
when creation/image metadata vanishes during teardown; a live foreign executable
remains rejected. No sleeps, kill-by-name or identity relaxation were added.
process_barrier_contract, update_transaction_contract and update_handoff_contract
passed Windows/Linux at source
10315264ecdd7575f780bf6428bc1be82a206275c77e88e7e94918250360fd0f;
the preserved report is build/update-channel/process-barrier-acceptance.json.
The actual CTest handoff path then passed five consecutive runs per platform.
UpdateTransactionTests shares the other Qt tests' build-root runtime placement.

Native installation now compares the inner release identity with signed discovery
when targeting that release; legacy discovery without an identity and explicitly
older full-package bridges remain compatible. The selected Windows/Linux client,
protocol and native handoff contracts passed for source
`6c9543343c81054e6c783f5eb1e09e7d70f9a8d9c2c690e19ea6ca3d80a30398`.
Additive disposable-key fixtures cover matching, mismatched, legacy, older bridge
and current-target full-package identities without replacing historical fixtures.

Cache inspection now uses an existing-verified mode rather than starting a
download. Retirement shares the artifact owner's digest paths and lock, rejects
linked parent paths using the native I/O owner, and preflights all cache members
before deletion. Pending records retain the source context so a proven installed
release can retire its original artifact without guessing the selected route.
Unknown installed release identities preserve ambiguous same-version artifacts.
Selected Windows/Linux download, client, native transaction and handoff contracts
passed for source
`754dbf26923ae199249bf41a90e9cebe6eae0f5a53eb1ed63b6b0084022fa185`.

Additional audit cases awaiting implementation/acceptance: legacy pending cache
retirement and older full-bridge retirement require authenticated original-asset
identity. Reference audit of RuntimeUpdateManager's restart-refresh branch shows
that withdrawn/no-longer-new updates preserve the local package and report an
inline failure, without offering a replacement download. The template now follows
that branch; same-version withdrawal, repeated restart admission and restart cache
retention have an added regression (selected dual-platform acceptance pending).

The withdrawal client/UI regression passed on Windows/Linux for source
`bae4d62fe9ba7678112690977a7bd45ba1dd0add71a2e849866885cb13219476`.
The inner-identity exemption uses numeric semantic comparison, not string
inequality: spelling-equivalent versions are not older full-package bridges.
An additive signed alias fixture records the reproduced pre-fix bypass.
The alias client/protocol/handoff matrix passed on Windows/Linux for source
`9dbf639b4f2342781373cde03647b50a110532f07cff17216160635d7f23c41b`.
Real FrameLauncher builds on both platforms retain their application identity;
Windows import inspection lists only USER32/SHELL32/bcrypt/CRYPT32/KERNEL32, and
Linux ldd contains no Qt dependency after the shared native-I/O target change.

`update_baseline.py` adapts upstream's fixed origin/latest/direct-predecessor/dirty-path
contract to signed native inventories. The baseline itself is product/profile
bound and signed; only three inventories survive, not every historical package.
`build_update_package.py --baseline-output FILE` starts this state alongside a
full package; `--cumulative-baseline FILE --baseline-output NEXT` advances it.
`--reset-cumulative-baseline` and automatic major-version changes create a fresh
full origin while retaining the direct predecessor. `--revision-baseline` emits
the predecessor-relative cumulative plan. These are local build inputs, not an
independent remote state owner: remote persistence/selection still must join
the existing per-profile publication CAS before that ledger row can be complete.
Local tests cover transient paths, reverted changes, repeated same-version
revisions, semantic aliases, signed round trips, malformed metadata and bounded
history. Native handoff acceptance now includes origin and intermediate installs
of the resulting compact cumulative package (dual-platform run pending).

Compact cumulative origin/intermediate owned-parent replacement and relaunch
passed on Windows/Linux for source
`eb7247576a4a401f1dd91f798636365f2bc81794295169582fbeb3fb9cd3093e`.
The publisher now persists the signed baseline ZIP as a resource in the same
signed discovery, bootstraps legacy full metadata with pinned-ETag ranges, and
regenerates only cumulative/predecessor artifacts without extracting the full
target. Initial/reset/major publication uses its supplied verified full package.
The full fallback is retained between versions, but a same-version identity
replacement refreshes that full instead of advertising a mismatched inner ID.
Baseline resources share existing candidate admission/public-artifact ownership.
The immutable admin snapshot reader requires publisher authorization, never a
six-digit code. The 17 Worker contracts and strict generated-type check passed;
new publisher/history/range checks and live readback are selected separately.

The requested scope is the application itself: online/offline updates, exact and
cumulative patches, full-package recovery, release preview, download progress,
resume, and deployment by the outer launcher. upstream's Firefox/proxy/component
catalog, routes and directory layout are not part of the template. Shared lower
layers may serve future callers without introducing a second update state owner.

### Historical Initial Stage (Not Current Status)

The following table records the initial offline stage only. It is not a second
current ledger; the Whole-Pipeline Migration Ledger above owns current status.

| Stage | Initial implementation | Initial acceptance boundary |
| --- | --- | --- |
| Version comparison and signed discovery | Imported algorithms, bounded verifier, exact/cumulative/full selection | Windows/Linux selected protocol tests passed |
| Cryptography | Native RSA/SHA256; separate Qt-free library | Windows CNG and Linux OpenSSL paths exercised by protocol tests |
| Partial artifact storage | One bounded, locked, identity-bound disk sink; verified cache reuse | Windows/Linux offline response/storage tests passed |
| HTTP transport and scheduling | Proxy-only bounded transport, cancellation, redirects and verified transport-error fallback | Injected offline transport tests; production network and scheduling acceptance pending |
| Update card and preview | Shared controller snapshots, single state action, inline status and conditional preview | Presentation matrix and actual Widgets state tests; application integration acceptance pending |
| Archive preflight and package contract | Bounded native ZIP reader, signed inventory, path/link checks and staging space reserve | Windows extraction and native contract tests passed; Linux and encrypted/legacy archive adapters pending |
| Launcher deployment and recovery | Native readiness handshake, process identity barrier, write-ahead replacement and startup recovery | Windows full/patch failpoints and abrupt child-process exit tests passed; real handoff acceptance pending |
| Build/publish/update-package production | Local signed full/exact/cumulative ZIP builder | Disposable-key builder tests passed; release publisher, history/retention and extracted-package matrix pending |

Do not describe any pending row as migrated, release-ready or end-to-end tested.
Do not use passing protocol/storage tests to certify the GUI or installation.
Release prose remains authored; AI edits require explicit user permission. The
user authorized repairing this template's 0.21/0.22 records. Automatic publication
date synchronization is limited to the first heading and does not authorize prose
changes in a real project.

## Update Card Visibility Contract

The reference is upstream AboutPage.qml, including updateStatusText and the preview
visibility binding, not a screenshot of only one state. One header row contains
the version, small history icon, one state-dependent action, inline status, and
the right-aligned preview. The preview is hidden rather than merely disabled.
It requires a newer candidate, nonempty trimmed release notes, and a status
currently announcing a discovered version. Available, paused, downloading,
verifying and automatic checking with a retained candidate can meet this rule.
Initial, disabled, current, manual checking, downloaded, preparing, refresh,
maintenance and failed states cannot. Empty notes always hide it. The shared
presentation owner decides visibility; the card also guards command dispatch.
The presentation test enumerates every state with candidate/manual/notes flags;
the widget test checks header geometry and real check/download/pause/ready/current
transitions. These tests do not certify the still-pending launcher installer.

The explicitly requested unconfigured-state adaptation keeps Check visible and
clickable, with an inline reason and a shared warning toast when clicked; it
creates no network job. Only active operations gate their primary command.
Shared ActionButton
fades the entire disabled button, suppresses pressed/hover/popup visuals and uses
the arrow cursor. Disabled mouse/programmatic clicks cannot trigger its QAction.
Enabled primary labels retain the normal primary foreground. All night links,
including ordinary update status, share the readable accent/text blend; there is
no card-local text-color override. About stacks UpdateCard and ReleaseNotesView
with the same Theme.controlSpacing as settings cards. No zero-height separator
or spacer is allowed to double that gap. The implementation subtitle is removed.

## Native Installation Owners

native_io owns reparse/link rejection, extended Windows access paths, durable
file writes/renames and the OS installation lock. install_transaction owns the
write-ahead journal and idempotent recovery. Full installation renames the runtime
directory on the same volume; patches move only explicitly changed/removed files.
Every mutation has an old-presence record, with file hashes to disambiguate an
already-restored backup after a second recovery interruption. Root config is
never a payload target. A committed journal survives until the next launcher
recovery pass. History retention is NOT implemented by that temporary backup.

package_archive uses the already pinned miniz implementation, not a new runtime
tool or downloaded dependency. ZIP parsing has a 64 MiB allocation ceiling,
200004-entry ceiling, bounded signed metadata, portable collision/path checks,
and a signed complete target inventory before extraction. Only applicable files
are extracted; output is streamed, synchronized, permissioned and rehashed.
Encrypted ZIP, 7z and tar.xz retail wrapper support is not implemented yet; do not
claim those formats are accepted by this ZIP pipeline.

launcher_service copies/executes only the verified native candidate, reserves a
16 KiB result, acknowledges readiness, waits for the exact UI creation identity,
then requires the UI authorization record before applying. Remaining runtime
processes block replacement rather than being terminated by name. Windows uses
process handles; Linux uses pidfds and the all-tasks/maps exit rule from the upstream
audit. No shell, Qt library, development script or timer-based UI delay is part
of the launcher. The same native sources are compiled with /MT for Windows
launcher and /MD for Qt consumers; CRT-owned allocations never cross that boundary.

The controller's job thread rechecks signed discovery before an online restart.
TLS/auth/signature/maintenance errors cannot use an offline bypass. Changed online
assets return to Available/Current instead of trapping the user on an obsolete
Ready state. Source runs cannot replace themselves. The old Installation backend
stub is removed, but real UI-exit/relaunch acceptance remains a required next step.

## Reference Audit And Provenance

Reference checkout: `C:/project/reference` (read only).
`dev/config/update_import.json` pins the reference HEAD AND the actual source file
hashes, since a dirty source file is not identified by HEAD alone. The importer
copies no upstream trust anchor, embedded full-package password or publisher secret.

Imported source responsibilities:

- `runtime_app_metadata.cpp`: numeric version/stage/sequence comparison,
  arbitrary-length components, historical beta aliases and major-version rules.
- `common/update_signature.cpp/.h`: native RSA signature verification and streamed
  SHA256, Windows CNG and Linux OpenSSL branches.
- `runtime_update_manager.cpp`: the complete application asset-selection block,
  with its exact/base/minimum/full compatibility branches; no proxy manager/UI.

`ArtifactDownload` is a new transport-independent implementation of the audited
application partial-descriptor/resume/verify behavior, not a byte-for-byte import
of upstream's coupled network manager. Its response-header validation is deliberately
stricter: HTTP errors cannot enter the file, a 206 response must match the exact
offset and signed total, and a 200 resets a partial only after header validation.
Keep these adaptations explicit rather than calling every line an unchanged port.

Additional reference entry points audited for subsequent stages:

- `dev/docs/online_update_release_runbook.md`: current ownership and release rules.
- `runtime_update_preflight.cpp`: transport-only offline fallback, listing/space
  bounds and per-volume restart reserves.
- `launcher_update.cpp`: path constraints, process wait, patch/full transactions,
  rollback, deployment result reservation and cleanup.
- `launcher_update_linux_processes.*`: process identity and Linux lifecycle.
- `test_app_update_offline_restart.py`, `test_update_artifact_trust.py`,
  `test_source_update_policy.py`, `test_release_slots.py`,
  `test_publication_resume.py`, native `tst_update_preflight.cpp`,
  QML update progress/resume/release-preview tests: acceptance references, not
  automatically executable coverage for this Widgets template.

History inspected: `adf9e26c`, `ae5dd324`, `99c6b7a0` and earlier update-manager
checkpoints. Re-audit the relevant complete state machine and historical tests
before implementing each remaining owner. Reference notes alone do not constitute
a verified installer or justify pruning an existing compatibility branch.

## Public Owners

`frame_update_crypto` has no Qt dependency. This is the reusable verification
backend for the native launcher. Windows links CNG libraries; Linux links OpenSSL
Crypto. Do not link `frame_update_core` into the launcher and accidentally bring
the Qt runtime into the outer executable.

`frame_update_core` uses Qt Core only. It owns the signed manifest protocol,
version/asset selection and transport-independent artifact storage. There is no
QWidget, QML, network session, proxy route, process launch or install mutation in
this library. Its consumer must supply a compiled product trust anchor. An
editable update URL must never become an editable source of trusted public keys.

`ArtifactDownload` owns exactly one file and lock. It receives an Asset only from
a freshly verified manifest. The future controller supplies an absolute cache
directory obtained through RuntimePaths, rather than deriving paths in a page.
Construction does no I/O. `open`/`finish` stream-verify files and must run off the
GUI thread under the controller's single-worker ownership. No QObject or signal
is introduced for each block. Input chunks are capped at 256 KiB and never copied
into an additional whole-artifact buffer. The transport must set its own bounded
reply buffer and read at most that amount per append.

`open` uses SHA256-derived private filenames, not the server filename. A bounded
atomic descriptor binds URL, size and hash. A mismatched/missing descriptor or
oversized partial resets only that digest's partial; unrelated cache entries are
never swept. A lock prevents two template download owners from writing the same
artifact. Destruction flushes/closes the file before releasing the lock. Symbolic
links at owned cache-file paths are rejected; this is not a sandbox against a
hostile process concurrently controlling the entire local install directory.

The sink requires `beginResponse` once per request, before body delivery. HTTPS
redirect/TLS validation and cancellation belong to the future transport owner,
not this sink. It rejects unexpected status, encoded representations, mismatched
length/range and oversized writes. Closing after interruption preserves progress.
A full-size partial is verified without requesting another range. Corrupt complete
partials are retired to avoid an endless resume loop. A cached final archive is
rehash-checked on every open; only successful size/hash verification exposes a
deployable pathname. No response body can select a target deployment path.

Future application controller owns the ONLY update state machine and progress
snapshot; transient pages subscribe without owning a downloader or duplicating
business state. Closing a view cannot lose or implicitly restart an update.
The future launcher transaction owner consumes an authenticated immutable plan,
never unverified view fields. Platform process/filesystem differences stay there,
not in business pages. Keep implementations split by responsibility, not by
duplicating a public owner or growing one all-purpose manager.

## Compatibility And Failure Matrix

| Invariant | Current coverage or required next-stage evidence |
| --- | --- |
| Same version updates only for distinct valid release identities | Protocol signed fixture matrix |
| Exact package precedes cumulative and full, including cross-major exact | Protocol signed fixture matrix |
| Invalid exact package cannot silently fall through | Protocol signed fixture matrix |
| Full baseline bridge can target an older-than-latest version | Protocol signed fixture matrix |
| An unrelated platform field cannot break this platform | Protocol signed fixture matrix |
| Signature is verified before using URL, hash, notes or size | Tamper/invalid trust/oversize tests |
| Bounded parser rejects duplicates and malformed fields transactionally | Signed fixture matrix and unchanged-output assertions |
| Resume, server ignoring Range and completed-partial recovery | Download storage tests with no network |
| Maintenance, redirects, malformed ranges and encoding cannot enter partial | Parameterized download header tests |
| Identity change, bad digest and corrupted cached final cannot deploy | Download identity/cache tests |
| Concurrent writer and destruction release order | Download lock/destruction tests |
| Incomplete transfers preserve bytes, body overflow fails closed | Download size and state tests |
| Source runs cannot self-replace by default | Pending product policy/controller integration; do not copy upstream environment names |
| Offline restart fallback only for eligible transport failures | Pending; never allow TLS/signature/maintenance bypass |
| Fresh verification before restart, even for already downloaded files | Pending controller/launcher handoff |
| Package trust, product/profile, version/base and complete manifest | Pending publisher/package/launcher integration |
| Listing/decompression limits and actual per-volume space checks | Pending preflight and real archive tests |
| One standard optional inner full archive; never recursive archive discovery | Pending encrypted/unencrypted legacy/current full-package tests |
| Password via anonymous stdin, never argv/config/logs | Pending extractor/publisher integration with adversarial password tests |
| Preserve root config and two-entry fresh distribution layout | Pending installer plus existing packaging layout contracts |
| Launcher update/self-test BEFORE UI exit | Pending old/new launcher compatibility tests |
| Wait for exact owned UI and runtime processes, never arbitrary descendants | Pending Windows handles/Linux identity, PID reuse and live-thread tests |
| Reserve install-result record before UI exits | Pending no-space/result failure matrix; reference uses fixed 16 KiB |
| Patch atomic replacement + durable rollback journal | Pending failpoint/crash/recovery tests |
| Full runtime same-volume rename, no whole-tree copy by default | Pending full deployment and cross-volume refusal/space tests |
| Committed cleanup is deferred, bounded and confined to owned generations | Pending repeated update/crash/disk cleanup tests |
| Cross-platform publication slots and baseline convergence cannot overwrite peers | Pending conditional publication/state resume/retention tests |
| Private signing key never ships; public trust anchor is product-specific | Current import strips upstream credentials; real product configuration pending |

## Historical Initial Implementation Order

This is the original plan, not the current outstanding work list. Its initial
pending labels and network statement below must not override the current ledger.

1. Define the product's single metadata/config source, compile-time public trust
   anchor and source-run policy. Do not copy upstream URLs, private publisher storage
   or its root `ui_runtime` layout into this template's `runtime` layout.
2. Add the asynchronous transport/controller through an injected, explicit route
   policy with no implicit direct fallback. Lock HTTP/TLS/cancel/retry behavior
   using a fake transport first and an authorized local integration endpoint.
3. Define a signed package contract shared by publisher and native launcher;
   implement bounded extraction/preflight and staged verification.
4. Implement the launcher transaction/process barrier/recovery owner with
   per-operation failpoints before enabling any destructive install command.
5. Wire the themed update card/progress/release preview to controller snapshots.
6. Produce exact/cumulative/full packages locally. Test every supported old/new
   package/launcher combination in isolated roots on Windows and Linux, including
   spaces/non-ASCII/long paths, interrupted downloads, disk full and killed
   deployment. Only then enable actual update endpoints/publishing.

Use an authorized network route only. There has been no production network
access or publication in this migration stage.

## Reproducible Checks

The first frozen selected Windows/Linux run passed all three contracts under
source fingerprint
`d1818927094c4ae642048a9f8fbcb8433f926aec00a7051c410c2490d7ae600a`.
These status notes were updated after that run; runtime/test inputs were not
changed by the documentation update. This is offline protocol/storage evidence,
not compositor, live HTTPS, package replacement or publication acceptance.

```powershell
python -m py_compile dev/tools/import_update_backend.py dev/tools/generate_update_test_vectors.py
python dev/tools/import_update_backend.py --reference C:/project/reference --check
python dev/tools/import_update_backend.py --check
python dev/tools/validate_frame.py --ctest update_protocol_contract --ctest update_download_contract --ctest update_import_contract --linux --plan
python dev/tools/validate_frame.py --ctest update_protocol_contract --ctest update_download_contract --ctest update_import_contract --linux
```

The committed RSA fixtures contain a disposable PUBLIC key and signed payloads
only. The development-only vector generator needs Python cryptography, generates
its test private key in memory, never saves it and refuses to overwrite existing
fixtures. No Python or cryptography wheel is a runtime dependency. Do not run the
generator merely to make a failing selection test pass.

## Local Git backup after verified publication

The apply publication entry prepares an independent temporary Git index before
remote writes. After ordinary publication, promotion or full-package supplement
passes signed readback and public download verification, release_git_backup.py
commits the prepared workspace snapshot on the current branch, or reuses HEAD
when its tree already matches. It checks that the branch and staging index have
not changed since preparation, leaves working files intact, and resets the index
to the backup commit. Ignored runtime data and build outputs remain excluded.
No Git remote push or checkout occurs. Dry runs and cleanup create no backup.
A failed local backup records a pending receipt under build/release/git-backups;
retry with release_git_backup.py --receipt PATH, without republishing.
