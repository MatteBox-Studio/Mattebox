# Versioned User Data

Program updates and rollback preserve user data by default. A release may opt in
to changes for explicitly named JSON object documents. The common startup owner reads
`runtime/defaults/release-data.json` only in an installed package, before settings
and business stores load. The policy and every default document must be present
in the authenticated installed inventory. Missing policy means no changes.
The common packager admits `ui_runtime/config/defaults` as `runtime/defaults`
before building that signed inventory. Only bounded plain JSON object files are
accepted; links, reparse points and unrelated files stop packaging.

```json
{
  "schema": 1,
  "product": "CRoundedFrame",
  "entries": [
    {
      "target": "config/example.json",
      "source": "runtime/defaults/example.json",
      "policy": "replace-once",
      "revision": "example-reset-1"
    }
  ]
}
```

- `preserve`: seed a missing document; retain every existing document.
- `follow-defaults`: refresh only a document still matching its recorded default
  fingerprint. Unknown legacy and genuinely edited content remain user-owned.
- `replace-once`: a new explicit revision may replace customized content once.
  Reusing that revision for different defaults is rejected. Previously applied
  revisions survive later releases and rollback, so user edits are not reset again.

The reserved `_releaseData` member contains provenance, not business data. Use
`ReleaseData::saveJsonFile` for subsequent user saves: it preserves that member
even when the editor submits only business fields. Content and provenance share
one atomic commit, with direct-write fallback disabled. Failure never consumes a
revision. File locks reject concurrent writes without blocking the UI. Retention
of revision receipts is bounded and never silently evicts replay protection.

Policy input is authenticated from the exact bytes parsed. Absolute/traversal,
linked paths, duplicate targets and `config/runtime` targets are rejected. There
are at most 128 entries, 8 MiB per document and 16 MiB admitted input per batch.
All packaged inputs are authenticated before the first user document is touched;
each target commits independently and retries idempotently after interruption.
Data migration failure retains original data and reports a deferred change in the
runtime log; it does not roll back an already installed program.

This owner handles JSON documents. Do not use it to replace live SQLite files,
WAL files, arbitrary binary files, accounts or plugin stores. Those require their
own schema/online-backup adapters, with the same explicit revision contract.
The template contains no forced data reset until a release deliberately declares
one. Source checkouts never apply installed release-data policy at startup.
