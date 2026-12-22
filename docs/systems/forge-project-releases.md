# Project commits and human releases

Forge keeps an immutable native source, a committed project and editable
working copies. Save records a checkpoint. A world or asset enters the
committed project only through an explicit commit. Hosted playtest tabs use private copies of the
committed view by default. Clear **Gameplay → Committed only** to include
available working changes. Only the separate Linux publisher installs a release.

## Commit a linked pair

In ElForge open **Project changes…**, select the drafts and choose **Commit
selected**. **Commit world snapshot** commits just the world. The world stays
open for further editing. **Undo project commit…** shows the last eligible
commit and asks for confirmation. **Prepare release review** makes a request
for the separate publisher.

In a joined [live Forge session](forge-live.md), read `forge live status`.
Use `commit_revision` for the committed project, and the `revision` on each
draft. `project_revision` also tracks working edits and serves preview readers.
The following example assumes an empty project, a new model draft named
`body` at revision 1 with geometry, and a new NPC draft named `actor` at
revision 1. The model has no allocated native ID yet.

```sh
cat > members.json <<'JSON'
[
  {
    "draft": "actor",
    "revision": 1,
    "commands": [
      {"type": "definition.set", "fields": {"modelIds": [{"ref":"body","kind":"model"}]}}
    ]
  },
  {"draft": "body", "revision": 1}
]
JSON
forge live --id build-scout-1 commit_set 0 members.json
forge live status
forge live prepare_release 1
```

Use a unique request ID for each change. Reuse the exact ID and arguments
to retry an interrupted commit. All members must be active, distinct and
owned by the caller. Supply 1 to 32 members. Each can carry compiler
`options` and final `commands`. Forge orders dependencies before consumers.
It rejects cycles, unknown references, incompatible kinds, unexpected
IDs, duplicate destinations within a group and stale revisions. Existing
`forge live deliver NAME REVISION` commits a single draft. Delivering an
asset seals it. Delivering a world commits the changed regions and starts
a fresh editing history on that snapshot.

`forge live compensate 1` records an inverse change at revision 2 when
revision 1 is the current head and the caller owns the latest active set.
The previous project snapshot becomes current. Existing entries and sealed
recipes remain available. If pending edits to an affected record prevent
a safe reload, resolve those edits first. Use a new revision to prepare
another review. An empty committed project has nothing to release.

## Durability and compatibility

A version 2 plan groups ordered steps by the positive contiguous `commit`
number. These group numbers describe the active replay order. The project
revision advances even when a group is compensated. Each group can contain
up to 128 steps. A live commit set takes at most 32 drafts. The cumulative
plan can exceed 128 steps across groups, with a 16 MiB plan limit and a
64 MiB private live journal limit. Version 1 plans still accept at most
128 steps in total. Single-target recipes retain their existing semantics.
Use `forge live status --compact` to check the `publication` counters, or
open Project Changes in ElForge. Journal usage includes edits and undo.
Compensating a commit does not reclaim journal space.

For an append, Forge checks the original source fingerprint, copies the
current committed cache privately and checks its fingerprint before applying
the new group. Earlier symbolic references resolve against verified project
identities. Receipts report `incremental` and `staged_steps`. The first commit,
compensation and release review use the original source. Release review
independently replays the whole active plan and checks both the fingerprint
and assigned identities before writing a manifest. Upgrade the review and
publication tools together before releasing a plan over 128 steps.

Forge reopens the affected native records, verifies the candidate and
reloads other drafts before recording a single journal entry. Only after that entry is synced does it exchange the in-memory
workspace state. A partial final entry is truncated on recovery. Replay
checks the receipt, assigned identities and candidate fingerprint.
Existing version 1 journals retain their original header and sessions.
New entries are explicitly versioned. Saved definitions, legacy drafts
and live world edits stay recoverable as pending work until committed.
Keep a backup of live state before upgrading. Older binaries cannot
understand the new events.

## Configure publication on Linux

Ordinary editing, project commits and playtests need no publishing account.
For a release, an administrator provisions the following once. The author
account must have no access to the publisher login, writable release tree,
trusted binaries, policy files or unrestricted privilege escalation.
Run the publisher on a trusted terminal outside the author's session.

| Resource | Required setup |
|---|---|
| Author | Run Forge under this ordinary account. Keep private live state outside the cache and separate from the shared project. |
| Publisher | Use a second ordinary account. Install the reviewed `elforge-publish` executable and dependencies in an administrator-controlled location. No setuid. |
| Project | Real directory owned by the author. A dedicated group shared by the two accounts and a setgid project directory with mode `2750` let the publisher read the manifest. |
| Source | Trusted read-only native cache with six files. Prefer root ownership, directories `0755` and files `0444`. Both accounts need read access. |
| Releases | Separate empty directory owned by the publisher with mode `0700`. Only the publisher chooses a new child name. |
| Policy | Place the root-owned file below at `/etc/eldoria/publisher.json`. Use real absolute paths. The policy directory and all ancestors must be trusted and free of group or other write permissions. |

Example policy with illustrative UIDs and paths follows. Replace them with
the numeric IDs of the two accounts and the actual directories. The
publisher checks the real and effective user. Paths must have no symlinks
and all ancestors must belong to root or the corresponding account with
no group or other write access. Use one live state per publishing project.

```json
{
  "author_uid": 1001,
  "publisher_uid": 1002,
  "project": "/srv/eldoria/project",
  "source": "/srv/eldoria/source",
  "release_root": "/srv/eldoria/releases"
}
```

The author prepares the current revision in ElForge or with
`forge live prepare_release REVISION`. That writes a group-readable
`.forge-release.json` in the project, containing the committed plan,
revision and fingerprints. It conveys no approval. The project directory
is an input supplied by the author. Review the requested content and use
a trusted publisher build. Account separation depends on the OS.

From the separate publisher login, run the installed binary with a fresh
release name, for example `elforge-publish village-1`. Review the assigned
assets, source and candidate fingerprints, plan fingerprint, revision and
absolute destination on the terminal. Press Enter to cancel or type the
one-time confirmation displayed for that candidate. The publisher rebuilds
the plan on a private copy. It checks policy, manifest, source and staged
files again before a no-overwrite atomic rename. The final manifest lock
prevents a concurrent commit from changing the review during installation.
A project commit or compensation withdraws the previous request. Editing
uncommitted drafts leaves the committed project unchanged.

The author CLI refuses standalone `commit`, image `duplicate` and
`publish-plan`. Offline recipes and imports remain available for validation
and inspection. The live service requires self-contained recipes. A file
import must first be represented by a supported self-contained workflow
before it can participate in a project commit. The desktop and agent
can prepare a review. Neither has a release destination or approval command.
