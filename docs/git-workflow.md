# Eldoria Git workflow

The opening prompt assigns each agent an identity for the task. Use the exact
bracketed identity at the start of every user-facing response. The task
specifies the assigned worktree and the approved base for implementation.

| Branch | Purpose |
| --- | --- |
| Topic branch | One feature or focused change. The implementation agent commits and pushes only this branch. |
| Shared integration branch | The assigned Integration Agent reviews completed topics, merges them here, verifies the combined result, and pushes the candidate. |
| `dev` | Approved shared development history. Use it as a topic base when the task specifies it. |
| `main` | Stable releases. |

Never push feature work directly to the shared integration branch, `dev`, or
`main`. Only the assigned Integration Agent may merge into and push the shared
integration branch. Preserve uncommitted work and never rewrite or discard
another agent's work.

<a name="create-a-specialist-worktree"></a>

## Start a topic branch

Run the commands in your assigned worktree. Set `approved_base` to the ref or
commit specified in the task and `topic_branch` to a branch name unused locally
and on the remote. Check the worktree status and preserve any unfinished work
before switching branches.

```bash
git status --short --branch
test -n "$approved_base" && test -n "$topic_branch" &&
  test -z "$(git status --porcelain)" &&
  git fetch origin &&
  git switch -c "$topic_branch" "$approved_base"
```

Use the assigned worktree's source files, build directory, and test output.
Initialize dependencies and configure the build as described in the
[developer setup](development-setup.md). For offline work, use the exact
approved commit already available locally and follow the local submodule
instructions.

Keep changes within the assigned scope. Report overlaps with other work and
coordinate with the Integration Agent before expanding the task. Use the
approved base specified for each new task. If the approved base changes during
an active task, coordinate any update with the Integration Agent and preserve
existing history and unfinished work.

## Submit a completed topic

Build the affected CMake targets and run relevant tests. For visual changes,
compare against a known-good render or reference with matching inputs, camera,
and settings where applicable. Commit the completed change on your topic
branch, then publish that branch explicitly.

```bash
test -n "$topic_branch" &&
  test "$(git branch --show-current)" = "$topic_branch" &&
  git push --set-upstream origin "refs/heads/$topic_branch:refs/heads/$topic_branch"
```

Send the assigned Integration Agent the topic branch, approved base, exact
commit hash, scope, architectural decisions, and verification results. Include
known limitations, checks you could not run, and dependencies or overlaps
with other work.

## Review and integrate completed work

The assigned Integration Agent reviews the changes from the approved base to
the submitted commit and confirms that the commit is published on the topic
branch. Work in a clean integration worktree. Set `integration_branch` to the
assigned shared branch and `reviewed_commit` to the exact commit hash reviewed.
Fetch first to review the published topic and the current integration tip.

```bash
git status --short --branch
test -n "$integration_branch" &&
  test "$(git branch --show-current)" = "$integration_branch" &&
  test -z "$(git status --porcelain)" &&
  git fetch origin
```

If the shared integration branch is already published, run
`git merge --ff-only "origin/$integration_branch"` before merging the topic.
Coordinate any divergence or overlapping changes before proceeding.

```bash
test -n "$reviewed_commit" && git merge --no-ff "$reviewed_commit"
```

Build and test the combined candidate. Use the
[shared fixtures and qualification commands](development-setup.md#shared-private-fixtures)
when applicable. After verification, the assigned Integration Agent publishes
the candidate and reports its exact commit, verification results, and any
remaining limitations for human review.

```bash
test -n "$integration_branch" &&
  test "$(git branch --show-current)" = "$integration_branch" &&
  test -z "$(git status --porcelain)" &&
  git push --set-upstream origin \
    "refs/heads/$integration_branch:refs/heads/$integration_branch"
```
