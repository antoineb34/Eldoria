# Forge diagnostics

Forge records what its public commands do, how long they take, and what each
agent reports about its work. The stream covers Live Forge and optionally
standalone Forge invocations. ElForge reads the same stream in a separate
panel. Existing recipes, draft history, native stores, validation and
publication continue to use their normal execution paths.

## Start collecting

Live Forge writes diagnostics in a private `diagnostics/` subdirectory of its
[state directory](forge-live.md). Restarting the service with the same state
keeps the diagnostic session ID and assigns a new producer ID. Each terminal
can keep its existing `ELDORIA_FORGE_SESSION` authentication token. The
diagnostic session ID is an unrelated random identifier.

```sh
forge live serve /path/to/cache /path/to/private-state world-builder
forge diagnostics status
forge diagnostics summary
forge diagnostics report
forge diagnostics timeline --agent world-builder --target camp
forge diagnostics agent world-builder
forge diagnostics errors --category authoring
forge diagnostics performance --json
```

Use `--socket PATH` for a named service. Use `--state DIRECTORY` to review a
stopped service or `--directory DIRECTORY` to read a standalone diagnostic
directory. Set `ELDORIA_FORGE_DIAGNOSTICS_DIR` to an existing private directory
or a new private child directory for standalone commands. Use the live
`STATE/diagnostics` directory to include explicit publication and cold
readback in the same report. Set `ELDORIA_FORGE_DIAGNOSTICS_AGENT` to a public
agent handle to attribute a standalone invocation. Standalone attribution
is supplied by the caller. `ELDORIA_FORGE_DIAGNOSTICS=0` disables recording.

Timeline and error output defaults to the latest 200 matching records.
`--limit COUNT` changes that view. Reports and exports use all retained
matching records. Filters can be combined.

| Filter | Match |
| --- | --- |
| `--session ID` | Diagnostic session UUID |
| `--agent NAME` | Public agent handle, with matching asynchronous phases where attribution is available |
| `--operation VALUE` | Operation ID, correlation ID, action or command |
| `--target DRAFT` | Live draft name |
| `--category NAME` | Event category, such as `authoring`, `capture` or `publication` |
| `--source NAME` | `agent`, `observer`, `unattributed`, `standalone` or `service` |
| `--since-ms MS`, `--until-ms MS` | Inclusive UTC epoch timestamp bounds |
| `--status VALUE`, `--error` | Event status or errors only |

Use `--json` for structured output. `status` describes storage and active
service drops. Other views describe a selection of the retained stream.

## Agent annotations

Annotations are optional, authenticated live operations. Use public draft or
asset names as targets. Choose a kind and code from the table.

```sh
forge live annotate objective terrain camp
forge live annotate milestone draft-ready camp
forge live annotate decision reuse-asset cabin
forge live annotate blocker waiting-for-asset cabin
forge live annotate blocker resolved cabin
```

| Kind | Codes |
| --- | --- |
| Objective | `terrain`, `structure`, `materials`, `vegetation`, `animation`, `integration`, `review`, `publication` |
| Milestone | `started`, `draft-ready`, `inspection-complete`, `delivery-complete`, `publication-complete` |
| Decision | `reuse-asset`, `create-asset`, `revise-terrain`, `batch-edits`, `change-camera`, `defer-work` |
| Blocker | `waiting-for-asset`, `waiting-for-agent`, `waiting-for-review`, `waiting-for-delivery`, `queue-busy`, `revision-conflict`, `failed-validation`, `missing-tool`, `resolved` |

Reported blockers are paired by agent and target. Elapsed time between
annotations measures the reported interval. Time between ordinary requests
is unobserved, including private agent reasoning and work outside Forge.

## Open the ElForge panel

Run `elforge --cache /path/to/cache --project /path/to/project --live` with the
service's socket environment and press **F9**. The **Forge diagnostics**
window shows current presence and reported activity, draft revisions, agent
comparisons, operation events, errors, stage timings and findings. Select a
timeline row for its event document. **Pause feed** freezes the diagnostic
view and stops its background reader. The regular Live Forge preview and
authoring service keep operating. Press **F8** for the separate preview
window.

## Event schema v1

Each UTF-8 JSON Lines record declares
`format: eldoria.forge.diagnostic-event` and `version: 1`.
Times use system UTC for event placement and a monotonic clock for elapsed
durations. The asynchronous writer batches records and preserves ordering
within each submitted batch. Events from concurrent producers can share a
timestamp.

| Field | Meaning |
| --- | --- |
| `timestamp_ms`, `session`, `producer` | UTC Unix milliseconds, diagnostic session UUID and process UUID |
| `operation_id`, `correlation_id`, `request_id`, `job` | Unique measured operation, end-to-end correlation, optional public idempotency key and optional service-local queue number |
| `kind`, `status` | Operation result (`ok` or `error`), queue phase (`queued` or `running`), transport result or presence transition |
| `source`, `agent`, `trigger` | Activity source, optional public handle and optional observer capture trigger |
| `category`, `operation`, `command`, `commands` | Domain category, callable action, individual query or action name, and catalogue command names in a submitted transaction |
| `target`, `draft_target`, `revision`, `draft_revision`, `preview_revision` | Public draft label, filtered target descriptor, requested revision, observed draft revision and preview cache revision |
| `parameters`, `command_count`, `command_details_truncated` | Allowlisted parameter structure, total submitted command count and detail truncation flag |
| `result`, `error`, `retry` | Allowlisted outputs, failure category plus normalized message, and accepted result reuse flag |
| `duration_us`, `execution_us`, `queue_wait_us` | Operation elapsed time excluding the service queue, elapsed time excluding measured workspace-lock wait, and queue/workspace admission time before execution |
| `result.workspace_wait_us`, `stages` | Workspace lock time inside an asynchronous job and timings by stage with count, total, maximum and applicable payload bytes |
| `process_peak_rss_kib`, `region_geometry_cache` | Sampled whole-process RSS high-water mark and measured region geometry cache hits/misses |

A queue operation shares its ID across submission, worker start, and
terminal result. An explicit wait has its own operation ID and points to
the job's correlation ID. Some queued records acquire agent attribution
only in the terminal record. A reused mutation records a retry without
counting the commands as executed again. Failed batches count submitted
commands in failed transactions. They do not establish which command
failed or which individual commands had begun.

The engine uses a dependency-free timing header under `src/diagnostics`.
The architecture check permits this leaf dependency in the instrumented
layers. Collection, persistence and reporting stay in Forge. An optional
thread-local sink records timings for cache read/write/decoding,
asset loads, model compilation, world and render-region construction,
terrain work, procedural placement and PNG encoding. Forge attaches timing at recipe parsing and
validation, command execution, dependency resolution and reload, capture
scene preparation and rendering, journal writes, publication, transport
and recovery. Stage timings are inclusive and can overlap. Payload sizes
describe the instrumented interfaces. A native cache hit ratio, GPU
memory, per-agent memory and per-thread CPU are unavailable. Peak RSS
includes concurrent service work and is sampled on operations that take
at least 10 ms, plus service lifecycle operations.

The ElForge live observer identifies automatic requests explicitly. Polling
and internal wait loops are suppressed. Observer captures are measured as
observer work, including camera changes while following a draft. Authenticated
agent captures, picks and queries are attributed separately. Presence is
derived from the existing Forge join, leave, reconnect and activity
timeout rules. Unix connections used for individual CLI calls are
request transport. Presence timeout is recorded when next observed.

## Interpret the analysis

`forge diagnostics report --thresholds thresholds.json` overrides any
of the following nonnegative integer defaults. Zero disables that heuristic.

```json
{
  "repeated_queries": 4,
  "failed_commands": 3,
  "retries": 2,
  "equivalent_drafts": 2,
  "consecutive_single_commands": 5,
  "repeated_captures": 3,
  "expensive_us": 250000,
  "dependency_wait_us": 100000,
  "conflicts": 2,
  "repeated_edits": 3,
  "construction_per_inspection": 10
}
```

Findings include measured counts, timing, thresholds, signatures and
operation IDs where applicable. Repeated edits are a possible rework signal.
Similar draft settings may be intentional. Single-command runs flag
candidates for batching. Low visual coverage compares accepted construction
commands with measured captures and picks. A delivered asset is reported
as having no observed symbolic use if the selected event window contains
no matching references. Native integer references, external consumers
and redacted or truncated parameters limit that inference. Filtered or
rotated histories describe the selected window. Reasoning about the full
session requires its full retained history.

## Share a diagnostic export

Export to a new directory. Optional screenshot files must correspond to
the chosen successful capture operations. Forge verifies decoded pixels
against the recorded digest and re-encodes the PNG to discard metadata.
Export only screenshots whose visible content you intend to share.

```sh
forge diagnostics export ./review --state /path/to/private-state
forge diagnostics export ./review-with-artifacts --state /path/to/private-state \
  --screenshot OPERATION_ID ./camp.png --recipe ./camp.symbolic.json
```

The directory contains `manifest.json` (`eldoria.forge.diagnostic-export`,
version 1), `report.md`, `report.json`, `events.jsonl`, `timeline.jsonl`,
`agents.json`, `commands.json`, `errors.json`, `performance.json` and
`project.json`. It contains build-time Git branch and commit, compiler,
platform, project version, and applicable native cache fingerprints.
Optional recipes use the `eldoria.forge.diagnostic-recipe` schema and
are sanitized excerpts for review. Import paths, free text and arbitrary
properties are stripped or redacted. Identifiers chosen for engine work
are visible as public handles and undergo credential-pattern filtering.
Authentication material, private journal records, raw exception text,
source paths and environment values are excluded. The export reads only
diagnostic storage and explicitly selected artifacts.

## Storage and integration

A Forge producer sends events to a bounded in-memory queue. A writer
thread appends into private owner-only JSON Lines segments under a file
lock. There is no new service or database. A single diagnostic directory
can receive events from the live service and multiple standalone Forge
processes. By default the stream uses eight 2 MiB segments and retains up
to seven days. Set the following variables consistently for processes
sharing the same directory.

| Variable | Accepted range |
| --- | --- |
| `ELDORIA_FORGE_DIAGNOSTICS_SEGMENT_BYTES` | 65,536 to 4,194,304 |
| `ELDORIA_FORGE_DIAGNOSTICS_SEGMENTS` | 1 to 16 |
| `ELDORIA_FORGE_DIAGNOSTICS_RETENTION_HOURS` | 1 to 8,760 |

The writer rotates by size and removes expired segments during new writes.
Readers filter expired records. The queue holds 256 events per producer.
Under overload or storage errors the writer drops diagnostic data and
authoring continues. The active service exposes the drop count. A sudden
exit can lose the latest buffered records. An incomplete final record is
ignored on read and trimmed on the next append. The recovery journal
remains the authority for replay and durable authoring results. The
diagnostic stream can contain queued operations with no retained terminal
record after an interruption, a filtered selection, or a storage limit.

Build Forge and ElForge from the same topic revision for the diagnostics
endpoint and panel. Older live authoring calls remain compatible. The
persistent diagnostic directory can be included in a review fixture,
within its own retention policy. Keep it outside the native cache and
use disposable cache copies for qualification and publication tests.
