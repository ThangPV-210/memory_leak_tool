# Changelog

## [1.0.0] - 2026-12-22

### Known limitations

- Leaks of modules built with `/MT` or `/MTd` are not listed; the report only warns with MLT005
- Modules that use an older shared CRT (`msvcrt.dll`, `msvcr120.dll` and other `msvcr*.dll`) are not
  tracked and there is no warning yet, so the report can still say `0 leak groups` when they leak
- `HeapAlloc` and DLLs loaded while the program runs are not tracked
- A valid `_aligned_free` can be reported as a false MLT004 or MLT002 and skipped, which leaks the
  block; Debug builds sometimes hang. It takes a stale `malloc` record at the address of the aligned
  block's underlying block, e.g. after `_recalloc` or a free in a DLL that is not hooked
- MLT003 can be false after a block is freed out of mlt's sight and its address is reused by another
  kind of allocation: in a DLL that is not hooked, or in a new handler under `_set_new_mode(1)`. This
  affects `new`/`free`, `malloc`/`delete` and `new`/`delete[]`
- Debug builds can lose the exit report when another thread is ending, or is inside `fopen`, `fclose`
  or `fprintf`, as the process exits
- A report printed from `FreeLibrary` during exit and a concurrent `mlt_report()` may wait for each
  other; found by reading the code, not reproduced
- No detection of buffer overruns or use after free
- `min_bytes`, `exitcode`, `break_on_alloc` and `quiet` are parsed but have no effect;
  `mlt_set_option`, `mlt_checkpoint`, `mlt_report_since`, `mlt_ignore`, `mlt_enable` and the
  filtering of false positives from system modules do not exist yet
- The installed package has no `mlt::new` target; use `FetchContent` for it
- A 16-byte malloc/free pair costs 7.6 to 10.9 times the plain one, above the goal of 6 times; see
  `docs/perf.md`
- Test gaps: the `layer_version` test also passes when blocks from a mismatched layer are not
  tracked, and no test covers `_aligned_free` on an address with a stale `malloc` record

### Added

- Project skeleton: CMake, presets, CI, unit test
- Source layout: module-prefixed includes, shared compile options
- mlt_core: PtrTable, StackDepot, Stats, Aggregator, Formatter, option parser
- Component test harness: `add_mlt_scenario` builds a scenario exe and checks its output in CTest
- mlt.dll: IAT hooks for malloc, calloc, realloc, free, _aligned_malloc, _aligned_free, _msize
  (plus _free_dbg of the debug CRT); system modules and mlt.dll are skipped
- mlt.dll pins itself on load and never unhooks, so `FreeLibrary` cannot unload it
- Sharded block registry on a private heap; allocation stacks interned in StackDepot
- `mlt_report()` prints a raw report with `module+0xOFFSET` frames
- `MLT_OPTIONS` read at load; errors quote the value; `stack_depth=0` tracks blocks without stacks
- Symbolized report: DbgHelp resolves `file(line) function` behind its own lock with a cache;
  mlt, CRT, STL and Windows frames are dropped; the first user frame becomes a clickable
  `path(line): warning MLT001:` line
- Report goes to stderr and `OutputDebugStringA`; colors only on a console, `NO_COLOR` honored;
  `max_groups`, `report=msbuild`, `color` and `debugger_output` now apply
- Report prints automatically at exit from an `init_seg(lib)` object linked into the exe;
  `_exit`/`ExitProcess` fall back to a `module+0xOFFSET` report in `DLL_PROCESS_DETACH`
- An exe without that object (e.g. a host that loads mlt.dll with `LoadLibrary`) gets the same
  fallback report at exit, headed `no exit hook in the exe`
- The exit report waits until hooked user DLLs have run their global destructors (hooked
  `_execute_onexit_table`), so blocks those globals free are not reported; symbols are resolved
  at the exe's exit point and printed from the cache
- When a thread killed by `ExitProcess` leaves an mlt lock held, the exit report falls back to a
  snapshot taken at the exe's exit point instead of being skipped; user DLL destructors that
  allocate or free no longer end the process on that lock
- At the exe's exit point other threads are held at the hooks and in-flight CRT calls get one second
  to finish, so unjoined threads that call malloc or free no longer cost the exit report; a thread
  that owns the loader lock is let through, since `ExitProcess` waits for that lock. On timeout the
  snapshot is printed at once if the debug CRT is loaded, otherwise the report still comes last
- With the debug CRT the exit report can still be lost when another thread is ending, or is inside
  `fopen`, `fclose` or `fprintf`, as the process exits
- `report=msbuild` no longer calls the exit report skipped when the snapshot has no leaks
- A user DLL unloaded by a live process after the exit point gets the full report, not the snapshot
- Hooks hold the reentry guard across the real CRT call and reports hold it throughout, so a hook
  nested inside the CRT only passes through; `exit` is hooked to drop the guard, so global
  destructors stay tracked when a CRT callback such as a new handler calls `exit`
- A module that cannot be fully hooked (slot limit, or an IAT write fails, e.g. under ACG) is
  skipped whole and named in `[mlt] could not hook <path>`
- `mlt::new`: opt-in target that replaces every `operator new`/`delete` variant of the module it is
  linked into, so blocks remember whether they came from `new`, `new[]` or their aligned forms
- Error detection: MLT002 double free, MLT003 mismatched free, MLT004 invalid free; the program goes
  on, a raw line is printed at once and the report lists each error with its source line and count
- Error detection ignores most stale records of blocks freed out of sight, wrong addresses inside
  arrays and `operator new` replacements that jump to `malloc`; raw error lines no longer match
  MSBuild's error format
- Blocks without a stack are listed as `(unknown stack)`
- Manual tier: `mlt_manual` scenarios and `examples/vscode` problem matcher
- Known stacks are looked up without the depot lock, so threads no longer queue there
- Stacks are walked with remembered frame sizes; stacks with alloca, a frame pointer or an exception
  frame still go to `CaptureStackBackTrace`, and a DLL load or unload clears the remembered sizes
- Room for 65,536 remembered frame sizes (512 KB); a DLL load or unload skips the clear when none are
  stored
- 256 registry shards, starting at 128 slots each; the summary's peak is now approximate, printed as
  `peak about X (within 1.0 MB)`, while leaked blocks and bytes stay exact
- `bench_alloc` (`MLT_BUILD_BENCH`) times malloc/free with and without mlt; see `docs/perf.md`
- `cmake --install` and `find_package(mlt)`: Debug and Release share one prefix, `mlt.pdb` is the
  separate `symbols` component, and the package does not depend on the build tree
- `FetchContent` support: mlt leaves the parent project's settings, tests and install rules alone
- `examples/basic`, plus VS Code tasks that build and run it
- MLT005 names each user module that appears to link the CRT statically (`/MT`, `/MTd`). It is printed
  in every report format, and the text report's header and summary say `incomplete`
- `[mlt] could not hook <path>` also goes to the debugger, unless `debugger_output=0`
