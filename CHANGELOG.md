# Changelog

## [Unreleased]

### Known limitations

- The leaks of a `/MT` DLL that was unloaded before the report are noted `may belong to the C runtime`, also with its PDB,
  and `MLT007` names the DLL. `/MTd` DLLs are not affected
- mlt keeps at most 16,384 modules, counting unloaded ones. A DLL that loads after that is not tracked, and every report says
  so. The same DLL at the same address counts once, however often it loads

### Added

- `min_bytes=N` in `MLT_OPTIONS` now works: leak groups with fewer than N bytes in total are not listed. The header and the
  summary still count them, and `... 3 more leak groups (5 blocks, 120 bytes) below min_bytes not shown` tells how much is
  hidden, also with `report=msbuild`. Before, mlt read the option but ignored it
- Tracks DLLs that load while the program runs (`LoadLibrary`, plugins, delay-load), before any of their code runs, whether
  they are built with `/MD` or `/MT`. Their leaks keep `file(line)` while the DLL is loaded and the name of the DLL
  afterwards, also when another DLL has taken its address
- `GetProcAddress` returns the hook of mlt for a function that mlt tracks, so blocks from `HeapAlloc`, `malloc` and others
  that a program looks up itself are tracked. The same goes for `exit`, `_exit`, `_Exit` and `quick_exit`. Such a pointer
  works only in this process
- The exit report waits for the destructors of DLLs that were loaded while the program ran
- A program that ends in the destructor of a DLL, by `exit`, `ExitProcess`, `TerminateProcess` or a crash, gets the
  provisional exit report. It printed none before

### Changed

- A report without symbols, for example after `ExitProcess` or `_exit`, now has the format of every other report. A leak is
  `mlt : warning MLT001: ...`, before it had no code, and an error is `mlt : error MLT002: ...`. It also follows
  `report=msbuild`, which leaves no call stack there. MSBuild now counts these leaks as warnings, so a build with
  `-warnaserror` can fail
- `MLT005` now only means that mlt could not track a `/MT` module, so its leaks are missing. A `/MT` module without the
  symbols to tell the blocks of its C runtime apart is `MLT007`. Filters for the second case need the new code
- The header of a text report says `(incomplete)` whenever mlt knows of a module that it does not track: also after
  `could not hook`, after `not tracked: N DLL load(s)` and when Windows did not let mlt watch for new DLLs. Before, only a
  `/MT` module did that
- A tracked `malloc`/`free` pair of 16 bytes takes 30% to 55% less time. It is now 3.9 to 5.3 times as slow as without
  mlt, before 6.6 to 8.9 times, with 1 to 16 threads. These are medians for call stacks that repeat. Where many call
  stacks differ only in their outer frames, or hardly ever repeat, the pair takes about 6% to 15% more time than before.
  mlt needs 128 KB more, and about 2 bytes more for each frame of a distinct stack. See `docs/perf.md`

### Fixed

- In a process with more than 1,024 modules, mlt skipped the modules past that number without a warning. It now looks at
  every module that is loaded when `mlt.dll` starts
- A block of the program that a DLL freed was a false leak when that DLL, also one of Windows, loaded after `mlt.dll`
- A block of the program that a Windows DLL freed or resized with `_o_free`, `_o_realloc` or another `_o_` function of the
  UCRT was a false leak. Most Windows DLLs call these names. mlt now also tracks the blocks that `_o_malloc` and the like
  give to a DLL outside the Windows directory, or to any DLL with `hook_system_modules=1`
- The same false leak after `_aligned_recalloc`, `_aligned_offset_realloc` or `_aligned_offset_recalloc` in a Windows DLL
- A second `_aligned_free` or `_aligned_realloc` of a block could free another block that had got the same memory. mlt now
  reports `MLT002` and leaves that block alone. `docs/limitations.md` lists the cases it still cannot tell
- An aligned block of a `/MT` DLL that a `/MD` module gave to `_aligned_free` or `_aligned_realloc` was a false leak in
  release builds
- `mlt_watch` could name a DLL for a leak of an unloaded one that had the same address
- The report at exit could miss a block that another thread was resizing with `realloc`, `_recalloc`, `HeapReAlloc` or a
  resizing `_aligned_*` function. mlt now waits for those calls, for one second at most, also in a program without DLLs
  of its own
- In a program with a `/MT` module, the report at exit could miss a block that another thread was resizing, also with
  `_expand`. With DLLs of its own, a `/MT` program can still miss a block during `_aligned_realloc`; see
  `docs/limitations.md`
- A report could miss a block that a Windows DLL was resizing with `_expand`. The report at exit now also waits for the
  other resizing functions in Windows DLLs
- In a `/MT` program with DLLs of its own, the report at exit now says how many blocks it lacks because other threads
  allocated them while the process was exiting, also with `report=msbuild`
- `malloc` and `free` of other threads while a `/MT` program was exiting could fill the log of mlt, and the report then
  said that some leaks may be false. A block that is allocated and freed in that time no longer takes an entry
- `mlt_report` called after the report at exit now says so when it cannot list new blocks of a `/MT` module
- Without a debugger, a program could stand still for up to 10 seconds per report line, at exit or in `mlt_report`, when
  another program held the mutex of `OutputDebugString` or a listener such as DebugView did not read. The whole report
  now goes to stderr first, and mlt then waits half a second at most to send it on. A listener that misses lines is
  named in a `[mlt]` line; see `docs/limitations.md`

## [0.0.3-beta] - 2026-12-27

### Known limitations

- An aligned block that a `/MD` module allocates and a `/MT` module frees with `_aligned_free` is reported as a leak.
  0.0.2 already did this for `_aligned_malloc`; it now also happens with `_aligned_realloc`, `_aligned_offset_malloc`
  and the other aligned functions that are newly tracked. Free such a block in the module that allocated it
- A report printed at the moment another thread resizes a block can miss that block, also the report at exit. This
  happens with `realloc`, `HeapReAlloc`, `_recalloc`, the resizing `_aligned_*` functions and `_expand` of a static CRT;
  see `docs/limitations.md`

### Added

- Tracks the blocks of `_recalloc`, `_expand`, `_aligned_realloc`, `_aligned_recalloc`, `_aligned_offset_malloc`,
  `_aligned_offset_realloc`, `_aligned_offset_recalloc`, `_strdup`, `_wcsdup`, `_mbsdup`, `_dupenv_s` and `_wdupenv_s`,
  and of the `_dbg` functions that a debug build with `_CRTDBG_MAP_ALLOC` calls. A report can therefore show leaks that
  0.0.2 missed. `docs/limitations.md` lists the CRT functions that are still not tracked
- A block that another thread resizes with `_expand` stays in every report, also the one at exit. It is listed with its
  old size until `_expand` has succeeded. This holds for a program that uses the shared CRT (`/MD`, `/MDd`)
- `_recalloc`, `_aligned_realloc` and the other functions that can move a block are checked like `realloc`: a wrong call
  is reported, returns null and leaves the block as it was. That covers `_aligned_realloc` on the first element of an
  array from an aligned `new[]`, which can corrupt the heap when the CRT gets it

### Fixed

- A program whose `main` calls `ExitThread` while other threads run on could crash (`0xc0000005`) in `mlt.dll` when its
  last thread ended, also with `MLT_OPTIONS=enabled=0`. Windows can free the `thread_local` variables of that thread
  before it runs the exit on it, and mlt read one there. The program now keeps its own exit code, and its exit report
  lists every leak, without `file(line)`. Sometimes there is no report, because Windows can end such a program without
  telling any DLL
- A thread that never had `thread_local` variables, which only a special flag of `NtCreateThreadEx` makes, no longer
  crashes when it allocates or frees. The blocks it allocates are not tracked
- A program without leaks got false ones when it resized a block with `_recalloc`, `_aligned_realloc` or a `_dbg` function
- A debug build with `_CRTDBG_MAP_ALLOC` got `0 leak groups` in spite of its leaks

## [0.0.2-beta] - 2026-12-25

### Known limitations

- The program can still hang at exit because of a suspended thread in six rare cases: the exit code waits
  for another thread that waits for an mlt lock; the thread was suspended after `exit` began and an exit
  handler allocates or frees before the exit gate closes; it holds only the lock of `HeapCreate` and
  `HeapDestroy`; it was suspended in the moment between mlt's check of the locks and its read of the
  records, or between its check and its use of the symbols; it was suspended in the program's own
  `OutputDebugString`; or in `mlt_report` while it owned the process heap or the loader lock. See
  `docs/limitations.md`
- A program followed by `mlt_watch` loses its exit report when Ctrl+C or Ctrl+Break ends it in the middle of a
  scan; a line says so

### Added

- `mlt_watch` runs a program and reports the allocations that keep growing while it runs, as `MLT006` with
  `file(line)`. `--fail-on-growth` makes it exit with 1, for CI. It is installed with the package and built with
  `FetchContent`. See "Theo dõi khi đang chạy" in the README
- `mlt.dll` sends its totals and the live blocks of each stack to a pipe while the program runs, for
  `mlt_watch`. Only a program started with `MLT_WATCH_PIPE` does so; any other gets no extra thread
- Internal registry scan for that: it can be stopped at any time, skips a shard whose lock stays taken for
  50 ms, waits for at most 1 second in all, and its result names the shards it skipped
- `bench_scan` (`MLT_BUILD_BENCH`) times that scan and how long it holds each shard; see `docs/perf.md`

### Fixed

- A suspended thread that holds an mlt lock no longer hangs the exit, also when it was suspended before
  `main` returned: mlt stops tracking once it sees no thread allocate or free for one second, or after ten
  seconds of waiting. Each kind of lock has its own limit, so the exit can take about 22 seconds in the worst case. A lock that is only busy is not taken for stuck. The exit report falls back to the snapshot, or to an `exit report skipped` line when the lock was held before the snapshot was taken
- A thread that never leaves `mlt_report` no longer hangs the exit: after 10 seconds the exit report is
  printed with raw addresses and without a copy for the debugger, and a line says why
- A `/MTd` exe without mlt's exit object crashed (`0xc0000005`) at exit while another thread still used
  `malloc` and `free`: in 92 of 400 exits, and in 587 of 700 when the parent process turns Windows' error
  dialogs off. Once the debug CRT starts to close, mlt uses the process heap in place of the handle that the CRT
  cleared, and keeps the CRT's remaining locks from being deleted. Now 0 of 400 and 0 of 700. An exe with a static CRT
  that calls `FlsFree` itself sets this off too; see `docs/limitations.md`

### Changed

- mlt.dll takes about 0.7 ms longer to load, in every program, to have less to do at exit

## [0.0.1-beta] - 2026-12-24

### Known limitations

- A `/MT` module without a matching PDB gets blocks of its C runtime listed as leaks, each noted
  `may belong to the C runtime`. Blocks from before the exe's global constructors are then only counted,
  and leaks of globals in `init_seg(compiler)` or `init_seg(lib)` can be among them. Keep the PDB of
  release builds; `/MTd` does not need it for this
- In `/MT` and `/MTd` modules double frees, invalid frees and mismatched `new`/`free` are not reported
- A `FILE*` that a `/MT` or `/MTd` module never closes counts as held by the C runtime, not as a leak;
  with `/MTd` so does a `_locale_t`
- Blocks that a `/MT` DLL frees in its destructors are listed when the DLL starts before mlt.dll; a line
  names the DLL. Link `mlt::mlt` before it
- With `/MTd`, a block from `mlt::new` that is released with `free` is listed as a leak
- Packed modules, or others that hide their import table, are not tracked and there is no warning
- Telling the C runtime's blocks apart makes a `/MT` program with a PDB exit more slowly: 28 ms after
  `main` against 6.5 ms with `/MD`, for one that uses much of the C++ library
- Tracking of `/MT` modules is untested on Windows 10
- Modules that use an older shared CRT (`msvcrt.dll`, `msvcr120.dll` and other `msvcr*.dll`) are not
  tracked and there is no warning yet, so the report can still say `0 leak groups` when they leak
- DLLs loaded while the program runs are not tracked
- `HeapAlloc` and `HeapFree` obtained through `GetProcAddress` are not seen; `LocalAlloc`,
  `GlobalAlloc` and `VirtualAlloc` are not tracked, and a `HeapAlloc` block given to `LocalFree` shows as
  a false leak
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
- A user DLL below `C:\Windows` loaded after `mlt.dll`, or a process with more than 1024 modules, goes
  unnoticed by that rule, so MLT003 can then be false
- MLT003 and leaks can be false when a Windows DLL loaded after `mlt.dll` frees a block of the program;
  frees in Windows DLLs loaded before it are seen
- While the process exits, mlt keeps up to 65,536 releases that other threads make inside Windows DLLs
  and `/MT` modules. Past that, blocks they free are still listed as leaks and the report says so. The
  same holds when a suspended thread keeps the lock of that log
- Programs with a user DLL get a provisional exit report, taken before DLL destructors ran, when a thread
  killed at exit held a lock of the CRT or of Windows that a DLL destructor waits for. The report is still
  lost when the process ends where mlt cannot see it: `ExitProcess` called by a DLL loaded after mlt.dll or
  through `GetProcAddress`, `RtlExitUserProcess` called directly, or an exit through a CRT that mlt has not
  hooked. It is also lost when `NtTerminateProcess` has unknown code or Windows does not let mlt patch it;
  a line says so. Join every thread before exiting
- The exit report has only `module+0xOFFSET`, and a line says why, when the exit handlers run without a
  call to `exit` that mlt hooks (`exit` from a DLL loaded after mlt.dll, `_cexit`), when `exit` is called
  while exit handlers run, or from `DllMain` during another thread's `mlt_report()`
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
  report prints after the DLL is gone, so blocks its destructors allocated show bare addresses without
  the DLL's name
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
  that owns the loader lock is let through, since `ExitProcess` waits for that lock, and so is one in a
  `/MT` module, whose C runtime may call the heap while it owns a lock the exit needs. On timeout the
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
- A module that cannot be fully hooked (slot limit, or an IAT write fails, e.g. under ACG) is
  skipped whole and named in `[mlt] could not hook <path>`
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
- Modules that link the CRT statically (`/MT`, `/MTd`) and load with the exe are tracked. Blocks that
  belong to their C runtime are counted in one line instead of listed; `MLT_OPTIONS=crt_blocks=1` lists
  them as notes. Blocks mlt cannot be sure of follow the leaks with a note
- MLT005 names each such module that could not be hooked, and then the text report's header and summary
  say `incomplete`, or that has no matching PDB or symbols to tell its C runtime apart. It is printed in
  every report format
- `[mlt] could not hook <path>` also goes to the debugger, unless `debugger_output=0`
- `HeapAlloc`, `HeapReAlloc`, `HeapFree` and `HeapDestroy` are tracked on every heap; a block given back to
  the wrong heap is reported as MLT003 and the call is skipped
