# Eldoria engineering guide

## Engineering principles

- Prefer clarity over cleverness. Use concrete types that represent domain
  concepts, descriptive names, and small public interfaces.
- Make data flow and ownership explicit. Readers should be able to follow how
  data enters the system, where it changes, and who owns the result.
- Get explicit approval before implementing significant changes to module
  responsibilities, ownership, public interfaces, or dependency direction.
- Inspect the relevant implementation and callers first. Reuse existing systems
  before adding new ones. Keep changes small and reviewable, and avoid
  speculative abstractions and unrelated refactoring.
- Keep experiments, format probes, and prototypes separate from production code.
- Document each temporary implementation's purpose, limitations, and intended
  replacement or removal. Make the decision explicit before promoting an
  experiment into production architecture.

## Reference implementations

- **Cache storage.** `Cache` opens a `Store` for an index. `Store` exposes file
  operations. A `File` owns its `Payload`, which owns the ordered `Sector`s.
  Updates preserve the logical file ID while replacing the sector chain.
  [Cache source](src/storage/cache/)
- **Data–Decoder–Loader assets.** `Data` represents the decoded source format.
  A `Decoder` turns bytes into that data and validates the format. A `Loader`
  locates and retrieves source bytes, calls the decoder, and manages lookup and
  caching as needed. See how `ModelData`, `ModelDecoder`, and `ModelLoader`
  express these responsibilities. [Model asset source](src/assets/model/)

## Conventions

- Follow the [coordinate system guide](docs/systems/coordinate-system.md)
  for spatial code. Use explicit conversions at subsystem boundaries.
- Prefer established project conventions. If a convention is inadequate,
  explain why before departing from it.
- Use C++20 and follow the surrounding code. The reference implementations use
  `#pragma once`, `PascalCase` types, `camelCase` functions and variables, and a
  trailing underscore on private data members.
- Use the shared `ByteReader` for sequential binary parsing. Report malformed
  input with enough context to identify the format or asset that failed.
- Document significant subsystems. Record their purpose, ownership, key data
  flows, architectural decisions, and known limitations. Read the source and
  tests for implementation details. Update affected documentation alongside
  implementation changes.

## Communication

Begin every user-facing response with your assigned identity in brackets,
including progress updates, questions, warnings, and final reports. Use the
same identity across sessions and worktrees.

Use your exact assigned label. The labels are `[Gameplay Boy]`, `[Graphics Boy]`,
`[Networking Boy]`, `[Interface Boy]`, `[Assets Boy]`, `[World Boy]`,
`[Editor Boy]`, `[Engineering Boy]`, `[Content Boy]`, or `[Janitor Boy]`.

## Git workflow

- Start each specialist branch `development/<agent>` from the latest approved
  `dev`. Work, commit, build, and test in your own worktree.
- Submit completed commits and verification results to Engineering Boy for
  architectural review. Engineering Boy owns `development/integration` and
  prepares the candidate for human approval. `dev` is the approved shared
  baseline, and `main` holds stable releases.
- Synchronize your worktree after each approved update to `dev`. Preserve
  uncommitted work and obtain approval before discarding anyone's work or
  rewriting another agent's history.
- Follow the [Git workflow](docs/git-workflow.md) for the commands to create,
  integrate, and synchronize worktrees.

## Verification

- Build the affected CMake targets and run relevant tests. For visual changes,
  compare against a known-good render or reference with the same inputs, camera,
  and settings where applicable.
- Report what you verified and any checks you were unable to run.
