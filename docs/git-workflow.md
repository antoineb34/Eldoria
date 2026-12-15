# Eldoria Git workflow

| Branch | Purpose |
| --- | --- |
| `main` | Stable releases. Update it for an approved release. |
| `dev` | Approved shared development baseline. All new specialist branches start here. |
| `development/integration` | Candidate composition, verification, and human acceptance. Engineering Boy owns this branch. |
| `development/<agent>` | The specialist's own branch and worktree for implementation, commits, builds, and tests. |

Open each specialist's worktree as its own Zed project. Use that worktree's
source files, build directory, and test output. The team can use the same
pinned dependency sources and read-only fixtures described in the
[developer setup](development-setup.md).

## Create a specialist worktree

Create specialist worktrees after the common baseline is approved and
published. Run this from the main Eldoria repository. Replace `graphics` with
the assigned specialist name. Reuse the existing checkout if that specialist
already has a branch and worktree.

```bash
agent=graphics
checkout="../eldoria-$agent"
git fetch origin &&
  git worktree add -b "development/$agent" "$checkout" origin/dev &&
  cd "$checkout" &&
  git submodule update --init -- libs/imgui
```

Use the [developer setup](development-setup.md) to configure and verify the
build in the new worktree. For offline work, use the most recent approved
`dev` commit supplied by Engineering Boy and the setup's local submodule
instructions.

## Review and integrate completed work

Give Engineering Boy the specialist branch, exact commit hash, scope,
architectural decisions, and verification results. Include any known
limitations or dependencies on other changes. The submitted commit and its
history since the baseline should contain the work you intend to integrate.
Keep unfinished edits in your worktree or stash.

Engineering Boy reviews the submitted range and merges the reviewed commit
into a clean `development/integration` worktree. Set `reviewed_commit` to
the exact reviewed hash. Set `ELDORIA_REVIEW_FIXTURES` using the developer
setup before running qualification.

```bash
git status --short --branch
test "$(git branch --show-current)" = development/integration &&
  test -z "$(git status --porcelain)" &&
  git fetch origin &&
  git merge --ff-only origin/dev &&
  git merge --no-ff "$reviewed_commit" &&
  tools/dev-heavy.sh build build &&
  tools/review/consolidation/regressions.sh host build
```

Verify the resulting candidate and record its commit for human acceptance.
After approval, Engineering Boy fast-forwards `dev` to the exact approved
candidate, tags that commit, and publishes the approved baseline. Keep the
current candidate on `development/integration` through acceptance.

## Synchronize a specialist worktree

After Engineering Boy announces an approved update to `dev`, merge it into
your own specialist branch. Confirm the branch and check for local changes
before merging. Merge-based synchronization preserves your committed history.

```bash
git status --short --branch
test -z "$(git status --porcelain)" &&
  git fetch origin && git merge --no-edit origin/dev
```

If you have unfinished edits, capture your staged, unstaged, and untracked
work first. Ignored files stay in your worktree. Run these commands from your
own worktree and record the hash for your named stash from the list. Leave
existing stashes in place.

```bash
git stash push --include-untracked -m 'graphics: before approved dev sync' &&
  git stash list --format='%H %gs'
```

After recording the hash, use the synchronization commands above. Resolve
any merge conflicts before restoring the stash. Set `stash_commit` to the
recorded hash and restore the original staging with `--index`.

```bash
git stash apply --index "$stash_commit"
git status --short --branch
```

Keep the stash until the restored work is verified. If restoration reports
conflicts, inspect the worktree and retain the stash while resolving them.
Preserve uncommitted work in every worktree. Get explicit approval before
discarding it or rewriting another agent's history.
