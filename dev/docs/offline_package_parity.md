# Offline package acceptance against the reference application

Reference owners (read-only; never modified by CRF repairs):

- the reference application `ui_runtime/qml/pages/update/OfflinePackageExportPage.qml` and
  `OfflinePackageImportPage.qml`.
- the reference application `dev/tests/test_offline_package_export.py`,
  `test_offline_package_import.py`, `dev/docs/online_update_release_runbook.md`.
- the reference application `dev/docs/tasks.md` Nov 3 actual-package long-path and progress evidence.

| Contract | CRF owner and acceptance |
| --- | --- |
| One task identity, progress/result routing, explicit cancellation | FileOperations job ID; Operation retains bounded metadata and creates a disposable progress view on demand. Reentry cannot queue a duplicate. FileArchiveTests::offlineExportDetachesResumesCompletesAndRemembersItsPath |
| Window close semantics | Intentional user override: the reference application confirms stopping when its export page closes. CRF must continue on outside dismissal; only explicit Cancel stops. AppDialog::TaskDismissal preserves the default cancel behavior for existing unrelated callers. |
| Output destination, compression and password | RuntimePaths settings own only path/compression. Password is cleared after submission and on Operation retirement, not persisted or passed in command arguments. |
| Program-only default and matching optional size scope | One unchecked user-data option. Config includes its portable keys/caches; temporary update jobs, locks, downloads and version backups are excluded by the same source exclusion predicate used for size counts. No the reference application-specific mail, proxy-core or Firefox scopes are copied. |
| Live files, output staging and warnings | Shared archive creation uses -ssw, temporary output, header validation and atomic publication. Nonfatal 7z exit 1 is admitted only for creation and is followed by checked headers; fatal exits and other archive commands remain failures. Explicit archive Test retains full integrity testing. |
| Drag import | AppDialog owns one local URL and supported suffix admission. Multiple URLs, remote URL schemes and unsupported suffixes are rejected before work. Chooser and drop invoke the same import callback. FileArchiveTests::fileImportAcceptsOneLocalPackageAndRejectsOtherDrops |
| Full installation after incremental updates | Portable archives carry complete files plus the original authenticated inventory. validateCompletePayload verifies every signed file, including previously omitted patch entries, without rewriting signatures. A bounded complete-payload job marker selects the same checks in preflight and native apply; sparse online patches retain their original base rules. |
| Self-contained signed bundle | CRFOFF1 persists its locally authenticated acquisition mode with the pending package. Restart preparation reuses the verified envelope and archive without requiring the same candidate to remain in the online discovery channel; version ordering, product/profile identity, signature, archive digest and complete installed inventory remain mandatory. The separate manifest-plus-archive workflow retains its online replacement comparison. |
| Signature/platform/path validation | Existing package parser, checked 7z listing, native accessPath and payload traversal remain authoritative. Missing, extra, altered and linked payloads fail before live replacement. UpdatePackageTests::completeExportChecksEverySignedFileEvenWhenInstalledFromAPatch |
| Native replacement, locks, rollback, restart and data preservation | Existing prepareInstallation / launcher_service / applyInstall. After complete signed-inventory validation, portable preparation bootstraps from the package launcher so an offline package can repair a defective installed updater. The repair entry has no manifest URL or proxy route. Its external parent must hash-identically match the runtime in the verified signed full payload; authorization binds that path, process birth and manifest. The existing installation-root exit channel closes every main/independent window before replacement. update_retail_handoff_contract marks the installed updater stale and exercises password retry, cancellation, parent exit, replacement, history switch and preserved current settings. |
| Human-readable failures and diagnostics | updateErrorMessage guards update surfaces; raw failure detail is logged by UpdateController. No signature, file digest or trust check is disabled to suppress an error. |
| Preparation is separate from installed/downloaded truth | The reference import worker stages files without mutating the active installation; its page treats cancelled, password-required and failed receipts separately. CRF retains one origin snapshot until preparation succeeds or retires. Invalid input cannot become a verified Ready update. |
| Import failure and update attention are one acceptance path | UpdateAttentionTests::failedPortableImportDoesNotPoisonUpdateAttention covers hidden and compact sidebars, the visible notice and the running automatic clock. UpdateClientTests::failedPortableImportPreservesAnAlreadyVerifiedDownload retains the prior verified archive. RetailArchiveTests::portablePasswordCancellationRestoresThePreviousState covers wrong-password, cancellation, reentry and preparation failure. Successful replacement remains update_retail_handoff_contract. |

Actual user archive: `Z:/shared-lx/CRoundedFrame-offline.7z` (the real path
uses the user's Chinese share name). Read-only source, extracted only under
`build/offline-real-payload`. Production extraction verified all 80 signed
entries; receipt: `build/offline-real-archive-verify.log`. This is validation,
not evidence of installing over the user's running application.

Acceptance must retain failed gates separately. Whole file_archive_contract
currently also includes directory-transfer cases expecting the old custom
overwrite dialog, although FileOperations delegates conflicts to the native
service. These failures cannot certify the offline task repair and must not be
silently converted to passes. Use exact affected Qt functions plus native update
contracts; report the broader gate separately until its transfer fixture is
migrated. Windows OpenInputDesktop denial is an environment failure, not a pass.
