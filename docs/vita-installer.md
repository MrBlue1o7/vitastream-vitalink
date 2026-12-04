# A safe Vita-side installer

The README's install step is the riskiest moment in setting up Vita Link: the
user edits `ur0:tai/config.txt`, a kernel-plugin configuration, by hand, while a
malformed edit can stop the console from booting. The roadmap treats "one click"
as a safety project rather than a packaging exercise, and this document is its
design plus the part that is already implemented and tested.

## Status

| Part | State |
|---|---|
| Read-only checker and config planner (`src/tai_config.c`) | **implemented and tested on a host** |
| Backup manifest, diff for confirmation, post-edit verify | **implemented and tested on a host** |
| VPK front end (UI, firmware/model report, file I/O, rollback action) | not started |
| Repeated install / upgrade / interrupted-install / rollback on real consoles | not done (needs hardware) |

The rule the project follows is that a "one-click" label is earned by device
tests, not by shipping the package. Nothing here changes how the current manual
install works.

## What the core does

`include/tai_config.h` is a pure buffer-to-buffer library: no file I/O, no
VitaSDK dependency, so every decision can be tested in CI on a workstation.

- `tai_config_load` splits a file into line records. It keeps every byte's
  offset, whether the line ended in LF, CRLF or nothing, and recognises taiHEN
  sections, comment markers, active plugin entries and assignments. Plugin
  entries are matched by the file name at the end of the path, case-insensitively,
  so `ur0:tai/vitastream.skprx`, `ux0:tai/VitaStream.SKPRX` and a line with a
  trailing comment are all recognised, and `notvitastream.skprx` is not.
- `tai_config_inspect` reports what the checker found before anything is
  changed: is there a `*KERNEL` section, is a Vita Link entry active and inside
  it, how many conflicting `vitastream`/`udcd_uvc` entries are active, and how
  many are already commented out.
- `tai_config_plan` decides the change. It comments out every active conflicting
  entry, and appends the Vita Link entry to the end of `*KERNEL` (creating the
  section only if the file has none). If a Vita Link entry is already active
  under `*KERNEL` it never adds a second one, but it still cleans up conflicts —
  two streaming plugins loaded together is exactly the failure this prevents.
- `tai_config_apply` writes the new file. Every untouched line is copied
  byte for byte, including its CRLF ending and a missing final newline.
- `tai_config_diff` produces the `-`/`+` lines the confirmation screen shows.
- `tai_config_verify` is the gate before the write: it re-parses the result and
  requires exactly one active Vita Link entry under `*KERNEL` at the installer's
  own path, no active conflicts, and every non-conflict line of the original
  still present in the same order. A lost line is an error, not a warning.
- `tai_config_checksum` is FNV-1a 64 over the whole file, for the backup
  manifest.

Idempotence is a property, not a claim: applying the plan to an already-correct
file produces the input byte for byte, and there is a test for that.

## Intended VPK flow

The front end only has to do the I/O the core deliberately refuses to do:

1. **Identify the console.** Read `SceKernelGetSystemSwVersion` and the model,
   show the firmware, and say plainly whether it is in the plugin's verified
   support set (`docs/firmware-compatibility.md`). Static compatibility is not
   hardware testing; label them separately.
2. **Check, change nothing.** Read `ur0:tai/config.txt` (fall back to
   `ux0:tai/config.txt`), `tai_config_inspect`, and show: firmware, model,
   existing `vitastream`/`udcd_uvc` entries, whether a `vitastream_vitalink`
   entry exists, whether vitacompanion is present, and the plugin file's version
   and size.
3. **Show the plan.** `tai_config_plan` then `tai_config_diff`, with the exact
   path and checksum of the file being replaced.
4. **Confirm, then back up.** Write `ur0:tai/config.txt.bak-<version>` and
   `config.txt.bak-<version>.sha256` (or store the checksum in one manifest
   file), then re-read the backup and compare `tai_config_checksum` before
   touching anything.
5. **Write atomically.** Write `config.txt.new`, verify it with
   `tai_config_verify` against the original, then rename. If the rename or the
   verify fails, leave the original untouched and say so.
6. **Install the plugin** next to the config, and never delete a previous
   working `.skprx` automatically: keep it as `vitastream_vitalink.skprx.old`.
7. **Explain recovery before the reboot prompt**, quoting the documented
   "hold **L** at boot to skip plugins" step, and offer a one-action rollback
   that restores the backup and reinstalls the previous plugin file.
8. **Report vitacompanion honestly.** A present `vitacompanion_kernel.skprx` does
   not prove its kernel export is loaded; the installer may say "found" and must
   not claim "active".

## Deliberate limits

- **vitacompanion is never installed or replaced.** It is a separate project
  with its own lifecycle; the installer links to its release page and stops
  there.
- **No unrequested edits.** The planner only comments out conflicting streaming
  plugins and adds one line under `*KERNEL`. It never reorders, rewrites or
  reformats anything else.
- **No silent change on a console it does not recognise.** An unknown firmware
  shows the plan and the manual instructions instead of guessing.
- **Release only after device tests.** Vita 1000, Slim and PS TV each need an
  install, upgrade, interrupted-install and rollback run, with the original
  config lines still present afterwards.

## Running the tests

```sh
make -C tests test-vitalink-core   # input core + protocol vectors + this module
make -C tests test-vitalink        # the same, plus the descriptor tests when VitaSDK is present
make -C tests test                 # the whole host suite, this module included
```

The suite covers empty and stock configs, a messy multi-section file, an entry
outside `*KERNEL`, case and path variants, names that only look like plugins,
CRLF files, a missing final newline, already-installed and
installed-but-conflicting files, idempotency, buffer-too-small, NUL bytes,
oversized input, too many lines, and each `tai_config_verify` rejection reason.
