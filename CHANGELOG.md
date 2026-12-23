# Changelog

## [1.0.0] - 2026-12-22

### Known limitations

- Leaks of modules built with `/MT` or `/MTd` are not listed; the report only warns with MLT005.
  Blocks such a module takes straight from `HeapAlloc` are not listed either, as its CRT uses the same
  import
- Modules that use an older shared CRT (`msvcrt.dll`, `msvcr120.dll` and other `msvcr*.dll`) are not
  tracked and there is no warning yet, so the report can still say `0 leak groups` when they leak
- Function pointers taken before `mlt.dll` loads, functions found with `LdrGetProcedureAddress`, and DLLs
  loaded with `DONT_RESOLVE_DLL_REFERENCES` or mapped by hand are not seen
- `LocalAlloc`, `GlobalAlloc` and `VirtualAlloc` are not tracked, and a `HeapAlloc` block given to
  `LocalFree` shows as a false leak
- `GetProcAddress` called by a Windows DLL still returns the original function, so a block of the program
  freed through it shows as a false leak; judging by the names in their files, none of the 3,564 DLLs
  directly in System32 does that
- Hooking late DLLs relies on their imports being filled in when the loader notifies mlt, which Microsoft
  does not promise; tested on Windows 11 build 26200, not on Windows 10. mlt prints `could not hook` when
  it finds an import that is not filled in, unless it is imported by ordinal
- A small block given back to the wrong heap is usually not reported and can still corrupt the heap:
  once both heaps use the Low Fragmentation Heap for its size, `HeapValidate` accepts it
- `HeapDestroy` takes longer the more blocks the whole program has live, up to about 16 ms with a million
- A refused `HeapReAlloc` returns null even on a heap made with `HEAP_GENERATE_EXCEPTIONS`
- In debug builds `HeapFree` of a `malloc` block on the process heap is not reported and still crashes
- A second `_aligned_free` of a block can free another live `malloc` block that got the same memory,
  as it would without mlt
- Once the process has had a user DLL without hooks, even one unloaded since, MLT003 only covers
  aligned blocks freed as plain ones, the reverse, and `delete` or `free` on a `new T[n]` array with
  destructors; other `new`/`free`, `malloc`/`delete` and `new`/`delete[]` mismatches are no longer
  reported. MLT002 and MLT004 are not affected. The report then says `MLT003 is partly off`
- While the process exits, mlt keeps up to 65,536 releases that other threads make inside Windows DLLs.
  Past that, blocks they free are still listed as leaks and the report says so. The same holds when a
  suspended thread keeps the lock of that log
- Programs with a user DLL get a provisional exit report, taken before DLL destructors ran, when a thread
  killed at exit held a lock of the CRT or of Windows that a DLL destructor waits for. The report is still
  lost when the process ends where mlt cannot see it: `ExitProcess` called by a DLL mlt could not
  hook, or through a pointer taken before `mlt.dll` loads or with `LdrGetProcedureAddress`,
  `RtlExitUserProcess` called directly, or an exit through a CRT that mlt has not hooked. It is also lost
  when `NtTerminateProcess` has unknown code or Windows does not let mlt patch it; a line says so. Join
  every thread before exiting
- The exit report has only `module+0xOFFSET`, and a line says why, when the exit handlers run without a
  call to `exit` that mlt hooks (`exit` from a DLL mlt could not hook, `_cexit`), when `exit` is called
  while exit handlers run, or from `DllMain` during another thread's `mlt_report()`
- When mlt does not see the first `exit`, or `exit` is called again while exit handlers run, the report does
  not wait for DLLs loaded while the program ran, because the CRT may hang first. Blocks their destructors
  free can then be listed as leaks; a line says so
- When a DLL takes over the addresses of another one while mlt reads symbols, frames of the DLLs that shared
  addresses show only `module+0xOFFSET` in that report, and a line says so
- If the first `exit` was not hooked and an `atexit` handler calls `exit` again while another thread
  unloads a DLL, the CRT hangs after the report, with or without mlt; from a `thread_local` destructor, it
  hangs before the report. A second `exit` hundreds of frames deep can also hang before the report
- A program without leaks exits more slowly, because mlt always loads the exe's PDB: 15.6 to 21.0 ms for a
  small exe, 17.4 to 46.5 ms with a 22 MB PDB
- Blocks allocated after `exit` has started, in a DLL that had no live block or error before, show only
  `module+0xOFFSET`
- The summary's peak is usually within 1 MB, but can be further off with more than 16 threads: 0.66 MB
  at most under real load, 1.19 MB with 40 threads ordered by hand
- When `FreeLibrary` unloads the last awaited DLL while another thread is in `mlt_report()`, the exit
  report prints after the DLL is gone, so blocks its destructors allocated show only `module+0xOFFSET`
- No detection of buffer overruns or use after free
- `min_bytes`, `exitcode`, `break_on_alloc` and `quiet` are parsed but have no effect;
  `mlt_set_option`, `mlt_checkpoint`, `mlt_report_since`, `mlt_ignore`, `mlt_enable` and the
  filtering of false positives from system modules do not exist yet
- The installed package has no `mlt::new` target; use `FetchContent` for it
- A 16-byte malloc/free pair costs 7.6 to 10.9 times the plain one, above the goal of 6 times; see
  `docs/perf.md`

### Added

- Project skeleton: CMake, presets, CI, unit test
- Source layout: module-prefixed includes, shared compile options
- mlt_core: PtrTable, StackDepot, Stats, Aggregator, Formatter, option parser
- Component test harness: `add_mlt_scenario` builds a scenario exe and checks its output in CTest
- mlt.dll: IAT hooks for malloc, calloc, realloc, free, _aligned_malloc, _aligned_free, _msize
  (plus _free_dbg of the debug CRT); mlt.dll is skipped, and system modules only get hooks that drop
  or move the records of blocks they release, also with _recalloc, _expand, _aligned_realloc and
  _realloc_dbg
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
- `report=msbuild` no longer calls the exit report skipped when the snapshot has no leaks
- A user DLL unloaded by a live process after the exit point gets the full report, not the snapshot
- `FreeLibrary` during exit no longer deadlocks with a concurrent `mlt_report()`; the exit report then
  prints when the process ends
- Exit no longer deadlocks with a thread that loads or unloads a DLL: the exit report's symbols are
  loaded before `exit` takes the CRT's exit lock
- A DLL that loads or unloads while mlt lists the modules no longer costs a report its symbols: mlt lists
  them again, up to 20 times, and a line says so if that never works
- Hooks hold the reentry guard across the real CRT call and reports hold it throughout, so a hook
  nested inside the CRT only passes through; `exit` is hooked to drop the guard, so global
  destructors stay tracked when a CRT callback such as a new handler calls `exit`
- A module that cannot be fully hooked (an IAT write fails, e.g. under ACG, or an import is not filled in
  yet) is skipped whole and named in `[mlt] could not hook <path>`
- `mlt::new`: opt-in target that replaces every `operator new`/`delete` variant of the module it is
  linked into, so blocks remember whether they came from `new`, `new[]` or their aligned forms
- Error detection: MLT002 double free, MLT003 mismatched free, MLT004 invalid free; the program goes
  on, a raw line is printed at once and the report lists each error with its source line and count
- Error detection allows for stale records of blocks freed out of sight, by unhooked CRT functions or
  in DLLs without hooks, and for `mlt_new.cpp` of another version: pairs that may then be valid are
  not reported
- A free or realloc nested in a CRT callback, such as a new handler under `_set_new_mode(1)`, drops
  the block's record without checking the call
- Error detection copes with wrong addresses inside arrays and `operator new` replacements that jump
  to `malloc`; raw error lines no longer match
  MSBuild's error format
- Blocks without a stack are listed as `(unknown stack)`
- Manual tier: `mlt_manual` scenarios and `examples/vscode` problem matcher
- Known stacks are looked up without the depot lock, so threads no longer queue there
- Stacks are walked with remembered frame sizes; stacks with alloca, a frame pointer or an exception
  frame still go to `CaptureStackBackTrace`, and a DLL load or unload clears the remembered sizes
- Room for 65,536 remembered frame sizes (512 KB); a DLL load or unload skips the clear when none are
  stored
- 256 registry shards, starting at 128 slots each; the summary's peak is now approximate, printed as
  `peak about X (usually within 1.0 MB)`, while leaked blocks and bytes stay exact
- `bench_alloc` (`MLT_BUILD_BENCH`) times malloc/free with and without mlt; see `docs/perf.md`
- `cmake --install` and `find_package(mlt)`: Debug and Release share one prefix, `mlt.pdb` is the
  separate `symbols` component, and the package does not depend on the build tree
- The package includes `LICENSE`; project configs other than Debug, such as Profile, use the Release
  build of mlt
- Configuring for anything but x64 stops with an error
- `FetchContent` support: mlt leaves the parent project's settings, tests and install rules alone,
  and `mlt.dll` names its PDB without the build directory
- `examples/basic`, plus VS Code tasks that build and run it
- MLT005 names each user module that appears to link the CRT statically (`/MT`, `/MTd`). It is printed
  in every report format, and the text report's header and summary say `incomplete`
- `[mlt] could not hook <path>` also goes to the debugger, unless `debugger_output=0`
- `HeapAlloc`, `HeapReAlloc`, `HeapFree` and `HeapDestroy` are tracked on every heap; a block given back to
  the wrong heap is reported as MLT003 and the call is skipped
- DLLs loaded while the program runs are hooked before any of their code runs, with the DLLs they bring
  along; a debug or release CRT that arrives this way is tracked too. The number of modules has no limit
- `GetProcAddress` returns mlt's hook for every function mlt tracks, which also covers delay-loaded imports
- The provisional exit report also covers `_exit`, `_Exit`, `quick_exit` and `ExitProcess` when a DLL loaded
  later calls them or `GetProcAddress` returned them
- Leaks of an unloaded DLL keep its name, and a DLL loaded at the address of another one gets its own source
  lines
