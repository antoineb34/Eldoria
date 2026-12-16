# Development builds

Ninja configurations default to two compilation jobs. During interactive
development on the shared Fedora host, use the build helper for compiles
and test suites. The helper uses two jobs per command with either Ninja or
Make, permits one command per worktree and build directory, and shares two
slots across the current user's Eldoria worktrees. Commands wait for a slot to free up.
Research, editing and documentation use no slots.

Run the helper from the source worktree. Pass the build directory after the
action and any target or test filters after the directory.

```sh
./tools/dev-heavy.sh configure --preset development
./tools/dev-heavy.sh build --preset development --target elclient
./tools/dev-heavy.sh test build/development -R 'Editor|Minimap'
```

An older worktree can invoke the same helper by its absolute path from
within that worktree. Use the shared handoff to arrange a time for unusually
long verification runs. Use the wrapper for configure, build, and test presets so all
operations use the same locks. See the [test guide](../tests/README.md)
for narrow builds, classification, and the complete native qualification.

## Shared compiler cache

Keep each worktree's build directory and pinned dependency sources. If
`ccache` is available, set `CCACHE_DIR` to the same per-user cache directory
and keep the directory's `max_size` at `3GiB`. Configure interested worktrees
with `-DCMAKE_C_COMPILER_LAUNCHER=ccache` and
`-DCMAKE_CXX_COMPILER_LAUNCHER=ccache`. For matched Ninja Release
configurations, set `CCACHE_BASEDIR` to the current worktree root for the
build and use the same relative build directory in both worktrees. Confirm
hit rates with `ccache --show-stats` or a per-run `CCACHE_STATSLOG`.
[CMake compiler launchers](https://cmake.org/cmake/help/latest/variable/CMAKE_LANG_COMPILER_LAUNCHER.html) · [ccache cross-directory compilation](https://ccache.dev/manual/latest.html#_compiling_in_different_directories)
