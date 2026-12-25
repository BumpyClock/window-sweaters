# Configuration contract

`contracts::Configuration` schema 7 contains semantic settings, not target handles,
tile indexes, cache keys, or renderer output:

| Field | Contract |
| --- | --- |
| `revision` | Number of the last commit; every saved edit advances it by one |
| `paused` | Pause decoration |
| `startup_desired` | Explicit saved start-at-sign-in preference, default Off; independent of effective Windows state |
| `border_width_dip` | Finite 2–64 DIP, default 16 |
| `design_selection` | `plain`, `original`, `by_app`, or `shared_zigzag`; default `by_app` |
| `design_id` | Exact immutable catalogue theme ID, required only for `original` |
| `stitch_style` | `stockinette`, `rib`, or `garter`; retained plain-stitch preference |
| `material_style` | `plain` or `raised`; default `raised`, retained plain-material preference |
| `stitch_rows` | Finite 1.5–12 rows across the border, default 6; more rows mean smaller stitches |
| `yarn_argb` | Opaque ARGB, default `0xff4e8098` |
| `base_override` | Use `base_override_argb` as every sweater's base yarn, default off |
| `base_override_argb` | Opaque ARGB, default `0xffe86aa0`; kept while the override is off |
| `eligibility` | Default-on plus explicit `AppIdentity`-keyed enable/disable exceptions |
| `imports` | Bounded personal rules, exact application bindings, diagnostics, chart headers and selected asset ID |

Every catalogue ID (pinned originals and Windows-authored designs) is accepted. Unknown IDs, unsupported enum values,
nonfinite/out-of-range floats, translucent yarn, and noncanonical selection/ID
pairs are rejected. No truncation, clamping, or unsupported-value upgrade occurs.
Original charts determine their own stitch/material from authored flags; plain
preferences remain saved for a later return to plain knit.

## Store and edits

`StorageOwnership::Acquire` takes the exclusive writer lock of one directory. It
rejects isolated directories that overlap the user's profile, and it reports the
resolved directory when another process already owns it.

`ConfigurationStore` owns the committed configuration of that directory. Borders,
tray and Settings share one store in one process. Any thread can use them,
but only the owner stops or destroys the store:

- `Submit(edit)` queues a `ConfigurationEdit` and returns a future. One worker
  applies edits in order, writes the file, and only then publishes the commit.
- An edit states a change, not a full configuration. `AppearanceEdit` carries the
  values before and after, and only the fields that differ are applied. A tray
  pause and a slider drag therefore never undo each other.
- `Snapshot()` returns the committed state, storage health and running windows together.
  `Version()` advances when any of them may have changed, so readers can poll it.
- `Stop()` saves every accepted edit, then rejects new ones.

A failed write returns `storage_error` with the Win32 code and changes nothing.
While the file is unreadable, only `ResetEdit` is accepted.

`ConfigurationForCommit` decides which fields each edit can change. Changing the
design clears the selected PNG. Selecting or clearing a PNG selects plain knit and
clears the original design ID. Reset keeps the startup preference and the import
high-water mark.

`EligibilityRevision(identity)` advances when a commit changes whether an observed
application is decorated. It lets rendering discard only that application's work.

## Storage and migration

Schema 7 is length-framed and contains the bounded configuration record plus the
owned stored catalogue. The complete disk envelope is limited to 17,891,328 bytes.
Validated PNG bytes, material, stable IDs, content hashes, numeric revisions and
the catalogue high-water mark are stored atomically with appearance and exact
application bindings. Source paths and file identities are not asset references.
The high-water mark survives removal of every chart and ready-state reset.
Before replacing a file, the writer still reads and validates the on-disk
record. If its entire chart section matches the validated outgoing bytes and
its saved import preferences agree with that catalogue, it reuses the decoded
charts. A cold read, different chart bytes, or different parsed rules take the
full restore path using the saved record's rules.

The read-only legacy schema-2 disk record is exactly 120 bytes:

| Offset | Bytes | Value |
| --- | --- | --- |
| 0 | 4 | Magic `0x31435357` |
| 4 | 4 | Schema 2 |
| 8 | 8 | Revision |
| 16 | 4 | Pause, exactly 0 or 1 |
| 20 | 4 | Width float bits |
| 24, 28, 32 | 4 each | Design selection, stitch, material |
| 36, 40, 44 | 4 each | Stitch rows float bits, ARGB, ID byte length |
| 48 | 64 | ID bytes and zero padding |
| 112 | 4 | Reserved zero |
| 116 | 4 | CRC-32 of the preceding 116 bytes |

IDs are at most 63 ASCII bytes (`a`–`z`, `0`–`9`, `-`), a bounded UTF-8 subset
containing the exact authored semantic IDs. Embedded NULs and nonzero padding are
invalid. Reads validate the fixed header and aggregate file limit before allocation.

Valid legacy schema-1/32-byte, schema-2/120-byte, and framed schema-3/4/5/6 records
migrate **in memory only**. Startup and snapshot reads do not rewrite them.
Schema 1 keeps the plain knit it was drawn with and acquires raised stockinette. Schema 2 retains every appearance field;
both acquire default-on eligibility with no exceptions. Schema 3 retains its
appearance and application exceptions. Its supported selection values remain
0–2; a legacy record cannot introduce the new value 3 by changing enum bytes.
Schema 4 also retains Shared Zigzag. Older schemas acquire a genuinely empty
personal catalogue; current malformed storage cannot infer an empty catalogue
or reconstruct missing revision history.
Schema 5 retains its complete personal catalogue and bindings. All older schemas
acquire startup Off in memory, without enabling startup or rewriting the file.
Schema 6 retains everything; it and all older schemas acquire the base override
off with the default color. Each framed record must carry the record version of
its schema (schema N uses version N+1).
A successful validated mutation performs the ordinary staged,
flushed atomic replacement; failed writes retain legacy bytes and committed
state. Corrupt, unsupported old values, or newer-schema files remain untouched.
Only explicit reset preserves their exact bytes in a uniquely named backup and
then replaces the live configuration.
Bounded atomic-replacement retries include `ERROR_UNABLE_TO_REMOVE_REPLACED`
(1175), which leaves both the original and staged files unchanged. This handles
transient filesystem readers without rewriting user intent, acknowledging a
failed save or weakening permanent failed-write retention.

## Record format

`EncodeRecord` and `DecodeRecord` define the record inside the file. Released
versions wrote the same bytes, and `RecordTests` pins them. The 176-byte header
holds the appearance fields; bytes 12–55 and 76–87 are reserved and must be zero.
Length-framed sections follow: eligibility (1), imports (6), startup preference (8)
and base override (9, a 4-byte flag of 0 or 1, then 4-byte ARGB). All four are
required. Unknown or duplicate sections, trailing data and lengths outside the
1 MiB record limit are rejected before allocation.

Identity keys are validated UTF-16: at most 32767 units for normalized absolute
executable paths or the supported packaged AUMID limit. Preferences have at most
4096 exceptions and 256 KiB aggregate serialized bytes. Running metadata
retention is separately limited to 256 KiB; excess becomes a non-mutable
resource-limit diagnostic. Publisher authenticity is not claimed.

All-on/off changes the default and clears exceptions in one commit; default-only
changes retain explicit choices. The application list includes disabled running
owners and saved non-running choices.

## Personal imports

Import metadata is limited to 256 KiB and 128 exact application bindings. PNG
pixels live in an immutable catalogue (16 MiB budget) that readers share without
copying or decoding again. PNG add/replace edits carry a local path that the store
worker validates and reads off the event and UI threads.

Rule documents keep their source text and explicit matched/ambiguous/unmatched
diagnostics. Saved winning bindings use exact `AppIdentity`; restart does not
opportunistically rebind them. A rule without a chart supplies an explicit plain
pattern. Imported shadows precede the immutable authored chart, and removing a
shadow restores the original. Literal PNG yarn colors are never generated colors.

Failed imports and saves retain the previous committed catalogue, configuration,
and asset revision.

A startup edit records only the saved preference. The StartupTask controller in
Settings separately reports the effective Windows state and errors. A failed save
after a Windows change is shown as a mismatch, not silently reversed or presented
as saved.
