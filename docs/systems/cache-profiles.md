# Cache profiles in ElForge and Forge

Use **Cache profile** beside **Gameplay** in the ElForge menu bar. The panel
starts with the editor's source directory. To inspect another cache, enter
its directory and press Enter. **Use source** switches the panel back.
Changing the inspected folder leaves the project, open drafts and live
host alone. If the editor cannot start with a particular folder, use the
standalone CLI before opening a project.

## Inspect a directory

```sh
forge "$CACHE" profile
forge "$CACHE" profile verify
```

The first command and **Refresh** inspect filenames, types, sizes and index
slot counts. Slots include empty entries. The second command and **Verify
storage** read the referenced sector chains. Verification runs in a worker
in ElForge. Both clients use the same report. Neither command edits assets,
starts a project or publishes a cache.

| Status | Meaning | Action |
|---|---|---|
| `compatible` | DAT and five indexes fit the current storage layout. | Confirm the cache's provenance. Check `integrity.valid` before relying on the storage. |
| `unsupported` | DAT2 or additional numbered files fall outside the supported layout. | Use the inventory to identify a fixture for future codec work. Keep the original intact. |
| `ambiguous` | DAT and DAT2 are together. | Select a separate, complete source directory for one cache. |
| `unknown`, `missing`, `incomplete` | No recognizable layout, no directory or missing components. | Check the selected path and source copy. |
| `invalid` | A path is unsuitable, native names refer to the same file, or file sizes violate storage bounds. | Inspect the named issue. Use a clean copy of the original. |
| `corrupt` | A referenced chain, index entry or DAT tail failed verification. | Review `integrity.issues` for the affected index, file and sector. |
| `changed`, `inaccessible` | The source changed across verification or could not be read reliably. | Retry on a stable readable copy. |

The inventory command returns success for a completed observation, including
unsupported directories. Read `status`. Verification exits nonzero unless
the storage checks pass. A null `integrity` means no completed chain audit.
The `source_snapshot` is the existing six-file project fingerprint. Forge
computes it before and after verification, and discards results if the two
differ. Keep the source stable during review. The comparison cannot detect
an intermediate change that has already been reverted.

## Interpret the evidence

The CLI returns `eldoria.forge.cache_profile` version 1. `profile` names
the candidate codec set. The desktop **Capabilities** tab and CLI
`capabilities` describe the project's available tools for that profile.
They match `forge catalogue` for the 317 layout. An individual record can
still be absent, invalid or unsupported. No folder name or storage layout
establishes the original game build. `game` and `revision` remain null.

Only the existing 317 path supports native authoring. A complete DAT2
inventory does not distinguish RS2, OSRS and RS3. The 317 tools refuse
to open mixed layouts, extra numbered indexes or DAT2 as a native cache.
Do not rename or remove files to force a match. Other revisions still need
their own read, round-trip, editing, dependency, reopening and preview tests.
Classic and cross-revision conversion are outside this implementation.

Verification covers the 24-bit sector address range, index size and first
sector agreement, ownership, chunk order, header IDs, required bytes and
chain endings. An unused complete sector can remain after an append.
A short last sector must belong to an active chain and contain all required
bytes. Totals describe declarations in the indexes, including files with
bad chains. The verifier counts every finding and retains up to 32 examples.
A passing storage check leaves decompression, record codecs, references,
visual correctness and publication untested. The check is optional and
does not grant permissions or become a persistent safety certificate.

## Record repeatable fixture results

From the repository root, substitute a local directory and a short label.
This produces a compact report on stdout without exporting paths, asset
contents or aliases.

```sh
python3 -B tools/review/cache_profiles.py build/qualification/bin/forge \
  --fixture local "$CACHE"
```

For a known RS2 revision 317 fixture with an NPC and model at ID 0, use
the following form. Choose IDs that actually exist in the selected cache.

```sh
python3 -B tools/review/cache_profiles.py build/qualification/bin/forge \
  --fixture base "$CACHE" --declare base rs2 317 \
  --sample base npc 0 --sample base model 0
```

Repeat `--fixture LABEL DIRECTORY` to compare sources. Supply a previous
`--expect LABEL SHA256` to pin the exact source. The tool records the
Forge executable digest, declared provenance, snapshot, storage totals
and explicit sample outcomes. Labels and requested asset IDs appear in
the report. A declaration documents the operator's claim. It cannot
enable another codec. Only an explicitly declared RS2 317 fixture with
verified storage may run sample reads. A changed source or a mismatched
expected fingerprint invalidates the corresponding evidence.

Exit codes are 0 for passing requested checks, 1 for a failure, 2 for
invalid arguments and 3 for unsupported input without other failures.
Separate fixture results preserve mixed outcomes. A sample read gives
no evidence for editing or publishing that family.

## Implementation and tests

Storage owns the ordered `NativeLayout` manifest, metadata probe and
chain validation. Forge assembles the profile report and uses the same
capability definitions as the catalogue. Both user interfaces consume
that result. The existing fingerprint order and 317 document keys are
unchanged. The desktop's existing `--profile` option is unrelated.

Run the `cache-profile` CTest label, the storage and publisher tests, and
the catalogue and UI inventories. The synthetic fixtures exercise layout
refusals, invalid sector ownership, stale handles, profile compatibility,
fresh-process verification and a labeled sample read. They do not
qualify a historical revision.
