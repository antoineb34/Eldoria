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
- Keep work within the assigned task. Report overlaps with other tasks or
  changes before expanding scope.
- Keep experiments, format probes, and prototypes separate from production code.
- Document each temporary implementation's purpose, limitations, and intended
  replacement or removal. Make the decision explicit before promoting an
  experiment into production architecture.

## Architecture and reference implementations

- **Assets.** `Store ↔ Data`. A `Store` locates assets and manages access to
  their `Data`, which represents the decoded source format. A `Decoder`
  validates and reads the native format. An `Encoder` writes the native format
  where encoding is supported.
- **World.** `Data → Loader → world object`. A `Loader` converts source data
  into world objects and applies world conventions at that boundary.
- **Graphics.** `asset/world object → Builder → render representation`. A
  `Builder` converts assets or world objects into data the renderer can use.
- **Render.** Render owns generic rendering concepts such as models,
  transforms, and render objects.

- **Cache storage.** `Cache` opens a `Store` for an index. `Store` exposes file
  operations. A `File` owns its `Payload`, which owns the ordered `Sector`s.
  Updates preserve the logical file ID while replacing the sector chain.
  [Cache source](src/storage/cache/)
- **Models.**
  `ModelStore → Model → ModelBuilder → ModelLibrary → shared_ptr<const render::RenderModel> → RenderObject`.
  `ModelLibrary` shares immutable models, and each `RenderObject` holds its
  own transform and visibility. [Model assets](src/assets/model/) ·
  [Graphics model pipeline](src/graphics/model/) · [Render objects](src/render/scene/)
- **Native regions.** `RegionStore → Region → RegionDecoder/RegionEncoder`.
  `RegionStore` reads and caches `Region` through `RegionDecoder`.
  `RegionEncoder` converts `Region` into native terrain and location
  payloads. [Region asset source](src/assets/region/)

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

Use the exact identity assigned in the opening prompt, such as `[Agent 1]`,
`[Agent 2]`, or `[Integration Agent]`. Begin every user-facing response with
that bracketed identity, including progress updates, questions, warnings, and
final reports.

## Git workflow

- Start each feature on a fresh topic branch in your assigned worktree. Use
  the approved base specified in the task. Build and test in that worktree.
- Implementation agents commit and push only their topic branches. Never push
  feature work directly to the shared integration branch, `dev`, or `main`.
- Submit the topic branch, exact commit, and verification results to the
  assigned Integration Agent for review. Only that agent may merge into and
  push the shared integration branch. The Integration Agent verifies the
  combined result.
- Preserve uncommitted work. Never rewrite or discard another agent's work.
- Follow the [Git workflow](docs/git-workflow.md) for the commands to create,
  publish, and integrate topic branches.

## Verification

- Build the affected CMake targets and run relevant tests. For visual changes,
  compare against a known-good render or reference with the same inputs, camera,
  and settings where applicable.
- Report what you verified and any checks you were unable to run.

## Live Forge

For shared incremental worldbuilding, run `forge live serve` and join the
existing service with `forge live join`. Use `forge catalogue` for command
fields, `forge live status` for current revisions and `elforge --live` for
the preview. See the [startup and authoring walkthrough](docs/systems/forge-live.md)
for agent ownership, delivery, recovery and explicit publication.
