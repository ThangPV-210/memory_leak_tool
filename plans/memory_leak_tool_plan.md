# Plan: memory_leak_tool (mlt), ứng dụng chính

## Context
- **Đã có:** tài liệu học `knowledge/` (A–J). Môi trường MSVC 19.44 + CMake 4.4 đã chạy được.
- **Trạng thái repo:** nhánh `develop` khớp `origin/develop` (đã kiểm tra bằng `git fetch` vào 2026-10-20). Repo mới có `.gitignore`, chưa có code.
- **Mục tiêu:** một sản phẩm hoàn chỉnh để chia sẻ. Đó là một **thư viện dò memory leak cho C++ trên Windows/MSVC**. Người dùng link nó vào chương trình *của họ*, tool bắt mọi cấp phát (`new`/`malloc`/`HeapAlloc`) trong process đó, rồi báo leak kèm call stack khi chương trình thoát.
- **Bạn đã chọn:**
  - Kiến trúc: thư viện + hook `malloc`/`HeapAlloc`.
  - Mục tiêu: sản phẩm chia sẻ được.
  - Báo cáo: console (stderr) + `OutputDebugString`, định dạng `file(line):` click được trong IDE.
- **Phạm vi:** chỉ theo dõi process đã link mlt (giống Visual Leak Detector). Không có chế độ gắn vào process khác.

## Quy tắc áp dụng
- **Build:** luôn `-j 8`. Ví dụ: `cmake --build --preset debug -j 8`.
- **Lệnh configure:** các lệnh ghi vào build dir (`cmake --preset ...` / `cmake -S . -B ...`) do người phụ trách máy chạy. Build trên dir đã có thì ai cũng chạy được.
- **Git:**
  - Mỗi sprint một nhánh tách từ `develop` (`feat/<tên>`), MR vào `develop`.
  - Commit message một dòng, không scope. Ví dụ: `feat: add ptr_table with backward-shift deletion`.
- **Đặt tên:** file, biến, hàm `snake_case`; biến private hậu tố `_`; class `PascalCase`; namespace `mlt`, `mlt::core`, `mlt::runtime`.
- **Comment:** tiếng Anh, một dòng, chỉ ở chỗ khó hiểu, không icon.
- **Test 3 tầng:**
  - Unit: `mlt_core`, gtest, không temp dir.
  - Component: các chương trình kịch bản chạy in-process qua CTest.
  - Manual: binary riêng có bảng `SCENARIOS`, dùng cho thao tác IDE.
  - Tầng 1 và 2 không có skip (cấm `GTEST_SKIP`). Cổng `MLT_BUILD_TESTS` mặc định **OFF**.
- **Phạm vi:** mỗi sprint chỉ làm đúng việc đã chốt. Đề xuất ngoài lề ghi riêng vào backlog.

## Kiến trúc tổng thể
```
 Chương trình của người dùng (EXE + các DLL của họ)
   │  #include <mlt/mlt.h>   +   target_link_libraries(app PRIVATE mlt::mlt)
   ▼
 ┌──────────────────────── mlt.dll (/MD, x64) ─────────────────────────┐
 │ hooks/      patch IAT của các module đã nạp + module nạp sau          │
 │             malloc/calloc/realloc/free/_aligned_*, HeapAlloc/ReAlloc/Free│
 │ capture/    CaptureStackBackTrace → StackDepot (id 32-bit)            │
 │ registry/   bảng chia shard, khóa SRWLOCK, cấp phát từ heap riêng      │
 │ lifetime/   khởi tạo sớm; báo cáo sau khi global của người dùng bị hủy │
 │ report/     DbgHelp resolve → gom nhóm → stderr + OutputDebugString    │
 │ options/    MLT_OPTIONS + API mlt_set_option                         │
 └──────────────────────────────────────────────────────────────────────┘
         ▲ dùng lại toàn bộ logic thuần (không phụ thuộc Windows hook)
 ┌──────── mlt_core (STATIC, unit-test được) ────────┐
 │ PtrTable, StackDepot, Aggregator, Formatter,       │
 │ OptionParser, Stats                                │
 └────────────────────────────────────────────────────┘
 Tầng tùy chọn mlt_new (INTERFACE source biên dịch vào EXE của người dùng):
   thay operator new/delete để có thêm: loại cấp phát (new/new[]/malloc),
   mismatch, guard byte/overrun, và file:line khi bật MLT_TRACK_NEW_LOCATION.
```

**Các quyết định chính** (lý do được giải thích trong tài liệu `knowledge/`):

| Quyết định | Lý do | Lý do để *không* làm (đã cân nhắc) |
|---|---|---|
| mlt là **DLL `/MD`** | Chỉ có một trạng thái chung cho mọi module, có heap riêng (`HeapCreate`), hook một lần cho cả process (G.7) | Người dùng phải mang `mlt.dll` theo. Không dùng được trực tiếp cho chương trình build `/MT` |
| Hook **malloc + HeapAlloc qua IAT** | Với `/MD`, `operator new` gọi `malloc` qua IAT, nên bắt được cả `new`, code C và DLL bên thứ ba (đã kiểm chứng bằng `iat_hook.cpp`) | Không thấy module `/MT` và lời gọi nội bộ trong ucrtbase. Inline hook bắt được nhiều hơn nhưng rủi ro và phức tạp hơn nhiều |
| Hook `LoadLibrary*` + `GetProcAddress` | Patch được DLL nạp sau; trả hàm hook khi code lấy địa chỉ động | Thêm bề mặt lỗi khi có loader lock. Phải test kỹ |
| Bỏ qua module hệ thống và `mlt.dll` | Giảm nhiễu, tránh đệ quy | Bỏ sót leak do API hệ thống cấp cho người dùng. Có tùy chọn `hook_system_modules` để bật lại |
| Chụp stack lúc cấp phát, resolve lúc báo cáo | Hot path không cấp phát, không lock (F.7) | Nếu DLL đã bị unload trước lúc báo cáo thì mất symbol. Cách xử lý: lưu module base + offset |
| Báo cáo kích hoạt từ EXE (`init_seg(lib)` được ép link); nạp symbol trong hook `exit` của exe (trước khi CRT lấy khóa exit), resolve ở atexit, in sau khi destructor global của DLL người dùng chạy xong (hook `_execute_onexit_table`) | Resolve symbol **ngoài** loader lock (E.5, G.6); khối do global của DLL người dùng free trong destructor không bị báo leak giả | Thoát bằng `ExitProcess`/`_exit` thì không chạy. Fallback rút gọn ở `DLL_PROCESS_DETACH`. Báo cáo có thể in từ `DllMain` của DLL người dùng (chỉ đọc cache symbol, không gọi DbgHelp) |

## Cấu trúc repo
```
memory_leak_tool/
├── CMakeLists.txt, CMakePresets.json, README.md, LICENSE (MIT), CHANGELOG.md
├── include/mlt/mlt.h            public C API + force-link pragma
├── src/core/                    ptr_table.*, stack_depot.*, aggregator.*, formatter.*, option_parser.*, stats.*
├── src/runtime/                 dll_main.cpp, hooks_iat.cpp, hooks_loader.cpp, registry.cpp,
│                                capture.cpp, symbols.cpp, report.cpp, lifetime.cpp, api.cpp
├── src/new/mlt_new.cpp          operator new replacement (INTERFACE source)
├── tests/unit/                  tầng 1: gtest cho mlt_core
├── tests/component/             tầng 2: chương trình kịch bản + CTest PASS_REGULAR_EXPRESSION
├── tests/manual/                tầng 3: binary có menu + bảng SCENARIOS
├── bench/                       bench_alloc
├── examples/basic, examples/vscode
└── .github/workflows/ci.yml
```

## API công khai (`include/mlt/mlt.h`, C ABI)
```c
MLT_API void mlt_report(void);
MLT_API unsigned long long mlt_checkpoint(void);
MLT_API void mlt_report_since(unsigned long long seq);
MLT_API void mlt_set_option(const char* key, const char* value);
MLT_API void mlt_ignore(const void* ptr);
// Per-thread toggle; nested calls are not counted.
MLT_API void mlt_enable(int is_enabled);
```

## Tùy chọn (`MLT_OPTIONS=k=v:k=v`, ghi đè bằng API)
`enabled`, `stack_depth` (16), `max_groups` (50), `crt_blocks` (0), `min_bytes`, `report=text|msbuild`, `debugger_output` (1), `color` (auto, có hỗ trợ `NO_COLOR`), `exitcode` (0), `break_on_alloc`, `hook_system_modules` (0), `quiet`.

## Định dạng báo cáo
```
[mlt] active: stack_depth=16, hooked 7 modules
mlt : warning MLT005: D:\Prj\demo\plugin.dll appears to link the C runtime statically (/MT or /MTd) and could not be hooked; its leaks are missing, so this report is incomplete
==== mlt: 3 leak groups, 1,004 blocks, 35,120 bytes (incomplete) ====
D:\Prj\demo\parser.cpp(42): warning MLT001: 32,000 bytes in 1,000 blocks (32 B each)
    parser.cpp(42) parse_line <- parser.cpp(88) parse_file <- main.cpp(15) main
    data: 70 61 72 73 65 64 00 cd ...  parsed..
D:\Prj\demo\x.cpp(9): error MLT002: double free of 0x... (freed earlier at y.cpp(3))
Summary: 35,120 bytes leaked; peak 2.4 MB; 182,003 allocations; incomplete: 1 modules not tracked
```
Dòng `MLT005` kèm chữ `incomplete` chỉ có khi một module link CRT tĩnh không hook được. Module `/MT` hook được nhưng thiếu PDB cũng có `MLT005`, câu chữ khác và không có `incomplete`.
Dòng `data:` (hex dump đầu khối) không thuộc Sprint 3, dời sang sprint sau. Báo cáo của Sprint 3 chưa có dòng này.

---

## Kế hoạch theo sprint
Mỗi sprint dài **1 tuần** (giả định một người làm bán thời gian), làm trên nhánh `feat/...` riêng và MR vào `develop`.

**Definition of Done (DoD) chung:**
- build sạch với `/W4` (`-j 8`);
- `ctest` xanh, không có test skip;
- có ghi chú trong `CHANGELOG.md`;
- thay đổi được review qua MR trước khi vào `develop`.

Phần "Đọc lại" chỉ ra mục tài liệu trong `knowledge/` nên xem trước khi bắt đầu sprint.

### Sprint 0: Khởi tạo dự án (2–3 ngày). Nhánh `feat/project-setup`
- **Mục tiêu:** có khung CMake và CI chạy được trước khi viết logic.
- **Việc cần làm:**
  - `README.md`, `LICENSE` (MIT), `CHANGELOG.md`. Nếu cần sửa `.gitignore` (thêm `build*/`) thì bạn tự sửa.
  - CMake gốc + `CMakePresets.json` (msvc, debug/release); target rỗng `mlt_core` (STATIC) và `mlt` (SHARED), alias `mlt::mlt`; option `MLT_BUILD_TESTS` mặc định OFF.
  - GoogleTest qua FetchContent (`gtest_force_shared_crt`), cùng 1 unit test.
  - `.github/workflows/ci.yml`: windows-latest, Debug và Release, bật `MLT_BUILD_TESTS=ON`.
- **DoD:** `cmake --build --preset debug -j 8 && ctest --preset debug` xanh trên máy và trên CI.
- **Commit gợi ý:** `chore: add cmake skeleton and ci workflow`.
- **Đọc lại:** I.1, I.2, I.5.

### Sprint 1: Lõi `mlt_core`. Nhánh `feat/core-data-structures`
- **Mục tiêu:** toàn bộ logic không phụ thuộc hook, test được độc lập.
- **Việc cần làm** (namespace `mlt::core`):
  - `PtrTable`: open addressing, backward-shift deletion, nhận allocator callback để sau này nối với heap riêng.
  - `StackDepot`: intern stack theo hash, trả id 32-bit.
  - `Stats`: atomic, có peak và histogram.
  - `Aggregator`: gom nhóm theo stack id, sắp xếp theo byte.
  - `Formatter`: số có dấu phẩy, B/KB/MB, hex dump; ghi vào buffer cố định, không cấp phát.
  - `OptionParser`: chuỗi `k=v:k=v`, báo lỗi khi gặp key lạ.
- **Test tầng 1:** mỗi lớp có test, kể cả biên: bảng grow, xóa lần 2, stack trùng hash, option sai.
- **Đọc lại:** C.1–C.4, J.1, J.4.

### Sprint 2: Hook `malloc` họ CRT. Nhánh `feat/crt-malloc-hooks`
- **Mục tiêu:** `mlt.dll` bắt được leak qua `malloc`/`new` và in báo cáo thô.
- **Việc cần làm:**
  - `dll_main.cpp`: khởi tạo tối thiểu (POD, `HeapCreate`), không làm việc nặng dưới loader lock.
  - `hooks_iat.cpp`: patch IAT cho `malloc`, `calloc`, `realloc`, `free`, `_aligned_malloc`, `_aligned_free`, `_msize`, `_execute_onexit_table` (để biết lúc DLL người dùng chạy xong destructor, thêm ở Sprint 3), và `exit` (trả cờ chống tái nhập khi callback của CRT gọi `exit` từ bên trong hook; không hook `_exit`/`quick_exit`); bỏ qua module hệ thống và `mlt.dll`.
  - `registry.cpp`: PtrTable chia shard + SRWLOCK, cờ chống tái nhập `thread_local`.
  - `capture.cpp`: `CaptureStackBackTrace` + StackDepot.
  - Báo cáo thô `module+0xOFFSET`, kích hoạt bởi `mlt_report()`.
  - `mlt.h` + `#pragma comment(linker, "/include:...")`.
- **Test tầng 2:** no_leak, single_leak, loop_leak, realloc_leak, calloc_leak.
- **DoD thêm:** không có false positive ở no_leak; số khối và số byte khớp với `_CrtDumpMemoryLeaks`.
- **Đọc lại:** B.7, D.2–D.4, F.2, G.2, G.4, G.8, G.9.

### Sprint 3: Symbol và báo cáo hoàn chỉnh. Nhánh `feat/symbolized-report`
- **Mục tiêu:** báo cáo dễ đọc, click được, tự in khi thoát.
- **Việc cần làm:**
  - `symbols.cpp`: DbgHelp (lock riêng, `addr - 1`, cache, `SymRefreshModuleList`).
  - Lược bỏ frame của mlt và CRT; frame người dùng đầu tiên trở thành dòng `file(line)`.
  - `report.cpp`: tóm tắt → nhóm → `max_groups`; ghi ra stderr và `OutputDebugStringA`; màu khi là terminal, hỗ trợ `NO_COLOR`; định dạng msbuild `MLT001`.
  - `lifetime.cpp`: `init_seg(lib)` được ép link; fallback ở `DLL_PROCESS_DETACH`.
- **Test tầng 2:** single_leak báo đúng `single_leak.cpp(5)`, dùng regex `[(]` (vì `\\(` hỏng trong CTest).
- **Test tầng 3:** click được dòng báo cáo trong VS Code (`examples/vscode` có problem matcher).
- **Đọc lại:** E.1–E.5, F.3–F.5, F.7, J.1–J.2.

### Sprint 4: Đa luồng và hiệu năng. Nhánh `feat/multithread-perf`
- **Việc cần làm:**
  - Kịch bản 8 thread × 1 triệu lần cấp/giải phóng, 1 thread leak.
  - `bench/bench_alloc` (16 B / 256 B / 4 KB, 1–16 thread).
  - Tối ưu số shard, `alignas(64)`, độ sâu stack, reserve bằng `VirtualAlloc` để tránh grow trong hot path.
- **DoD thêm:** `ctest -R threads --repeat until-fail:50` xanh. Overhead ≤ 6 lần cho malloc/free thuần với stack_depth=16 (chủ đổi từ 3 lần ngày 22/12). Bảng số đo đặt trong `docs/perf.md`.
- **Đọc lại:** D.5, D.6, I.4.

### Sprint 5: HeapAlloc + module nạp động. Nhánh `feat/heap-and-loader-hooks`
- **Việc cần làm:**
  - (Xong, nhánh `feat/heap-alloc`) Hook `HeapAlloc`, `HeapReAlloc`, `HeapFree`, `HeapDestroy`; bỏ qua heap riêng của mlt. Lấy qua `GetProcAddress` thì chưa thấy.
  - `hooks_loader.cpp`: `LoadLibrary{A,W,ExA,ExW}` và `GetProcAddress`.
  - DLL nạp sau phải được `add_pending` như lúc attach, để báo cáo lúc thoát chờ destructor của chúng. Khi đó `FreeLibrary` lúc thoát từ thread khác thành có thật. Hai việc cần cho ca này đã xong: cửa chặn và ảnh chụp lúc thoát, và chỉ thử lấy lại lock khi process đã thật sự shutdown (scenario `delay_load_exit`).
  - Việc tồn đọng của báo cáo lúc thoát:
    - **Làm cùng việc theo dõi DLL nạp động:** giữ tên DLL đã gỡ. Khi báo cáo bị hoãn vì `mlt_report()` đang chạy lúc `FreeLibrary`, khối cấp trong destructor của DLL đó chỉ còn địa chỉ trần thay cho `plugin.dll+0x...`, vì DLL đã bị gỡ khi in.
    - Cắt ảnh chụp theo nhóm và luôn giữ dòng `Summary`. Hiện cắt theo dòng, nên nhóm cuối có thể mất dòng stack.
    - `HeapAlloc` lỗi khi chụp cũng in `snapshot cut at its size limit`, sai nguyên nhân.
    - Debug mất báo cáo khi thread bị giết lúc giữ khóa heap của `ucrtbased`: `LdrShutdownProcess` gọi callback FLS của `ucrtbased` trước mọi `DllMain`, callback này cần đúng khóa đó nên ntdll dừng process trước khi mlt kịp in. Đã xử lý bằng bẫy ở `NtTerminateProcess` (`exit_trap.cpp`): mlt in bản tạm chụp trước khi thoát, không có báo cáo đầy đủ.
    - **Làm cùng việc theo dõi DLL nạp động:** hook `_exit`, `quick_exit`, `ExitProcess` cho DLL nạp sau `mlt.dll` và cho lời gọi qua `GetProcAddress`, để bẫy được cài cả ở các đường đó.
  - **Xong (nhánh `fix/static-crt-warning`, điều kiện bắt buộc trước 0.0.1):** phát hiện module `/MT` và in cảnh báo MLT005 ở mọi định dạng báo cáo, ra cả stderr lẫn cửa sổ Debug.
    - Cách nhận biết: module import đủ `GetACP`, `GetOEMCP`, `GetCPInfo`, `IsValidCodePage` và không import `_initterm`. Không dùng luật "không import CRT nào", vì luật đó báo thừa với DLL chỉ chứa tài nguyên, DLL không dùng CRT và DLL dùng CRT qua một DLL khác.
    - Bỏ qua module hệ thống, và bản CRT dùng chung đặt cạnh exe (module tự export `_initterm`).
    - Để sau 0.0.1: cảnh báo riêng cho module import hàm heap từ CRT dùng chung đời cũ (`msvcrt.dll`, `msvcr*.dll`). Cần câu chữ khác, vì "/MT" không đúng cho ca này; rủi ro chính là nhiều cảnh báo cho DLL bên thứ ba.
    - Còn lại: khi có `hooks_loader.cpp` thì DLL nạp lúc đang chạy cũng phải được xét. Exe bị nén hoặc giấu bảng import không nhận ra được.
  - **Xong (nhánh `feat/static-crt`):** theo dõi module `/MT` và `/MTd` nạp sẵn, qua `HeapAlloc` của chính module đó. `core/crt_owner.*` phân loại khối: của chương trình, chắc chắn của CRT (ẩn, một dòng tổng, `crt_blocks=1` để liệt kê), chưa chắc (liệt kê kèm ghi chú). `/MTd` đọc header của debug heap, `/MT` dựa vào PDB.
    - Còn lại: DLL `/MT` nạp lúc đang chạy; `hooks_loader.cpp` chỉ cần gọi `add_static_module` cho module mới hook.
  - Free địa chỉ không có trong bảng: chỉ đếm `untracked_free`.
  - README: sửa câu về `exit` gọi từ module không được hook. Khi đó destructor global của exe cũng chạy dưới guard nên cũng bị leak giả (probe `nh_exit_unhooked`: thêm 64 B), không chỉ global của DLL.
  - Cân nhắc tạm tắt guard quanh lời gọi thật trong `hooked_execute_onexit_table`, để phủ phần destructor của DLL khi `_exit`, `quick_exit`, `ExitProcess` được gọi từ trong callback. Việc này thêm API cho guard, nên khi bắt tay làm phải trình chủ quyết trước.
  - Test phía `_free_dbg`, ví dụ `delete` trong alloc hook của debug CRT. Hiện bỏ guard ở `hooked_free_dbg` thì không test nào đỏ.
  - Slot `exit` cũng tính vào giới hạn 1024 slot (`max_patched_slots`, M2), mỗi module thêm tối đa 1 slot: gộp vào đợt sửa M2.
  - **Xong (nhánh `fix/static-crt-warning`):** dòng `[mlt] could not hook <path>` cũng ra debugger qua `OutputDebugStringA`, theo option `debugger_output`.
  - Việc tồn đọng của phần hook module. **Làm hai mục "Sớm nhất" trước**, các mục còn lại làm khi chạm tới phần liên quan:
    - **Sớm nhất:** đã có scenario `shared_crt_kinds_system_1` chạy với `MLT_OPTIONS=hook_system_modules=1` và cấm `could not hook`; `not_hooked_debugger` bắt cảnh báo in hai lần cho cùng một module.
    - **Sớm nhất:** bỏ `\n` đầu regex của `acg_skip`, hoặc đổi thành `(^|\n)`. CMake bỏ newline đầu tiên sau `[=[`, nên `\n` hiện không có tác dụng.
    - `acg_skip` không kiểm đường rollback, vì dưới ACG lần ghi đầu đã lỗi nên chưa slot nào được ghi. Rollback được phủ ở tầng 1 bởi unit test IAT, `acg_skip` chỉ giữ dòng cảnh báo ở nhánh rollback.
    - Nhánh vượt giới hạn 1024 slot: trạng thái `over_limit` được phủ ở tầng 1, nhưng lời gọi `warn_not_hooked` ở nhánh này chưa có test (mutant bỏ cảnh báo vẫn sống). Phụ thuộc quyết định giữ hay bỏ giới hạn.
    - Path từ 1024 đơn vị UTF-16 trở lên bị cắt giữa tên mà không có dấu hiệu nào, ví dụ `...`. Rất hiếm, chủ có thể chấp nhận. Dòng `MLT005` cũng bị như vậy.
    - `MLT005` không có `file(line)` nên problem matcher trong `examples/vscode` không đưa nó vào tab Problems; dòng này chỉ hiện trong terminal.
    - Chạm giới hạn 1024 thì mỗi module sau đó in một dòng; cân nhắc gộp thành một dòng tổng. Phụ thuộc quyết định giữ hay bỏ giới hạn.
    - Câu chữ README/CHANGELOG: "vượt giới hạn 1024 slot" dễ hiểu nhầm là giới hạn theo module. Sửa thành "khi tổng số slot đã hook trong process chạm giới hạn 1024".
- **Test tầng 2:** heap_alloc_leak, dll_dynamic_leak, getprocaddress_malloc. Đã có: `static_crt_*`, `shared_crt_*`, `not_hooked_debugger*`.
- **Đọc lại:** G.4, G.6, G.7, G.8.

### Sprint 6: Tầng `mlt_new` và phát hiện lỗi. Nhánh `feat/new-layer-error-detection`
- **Phần 1 (xong):**
  - `src/new/mlt_new.cpp`: thay `operator new/delete` đủ mọi biến thể (thường, `[]`, nothrow, aligned, sized), bật bằng target `mlt::new`.
  - Phát hiện: double free (MLT002), mismatch (MLT003), invalid free (MLT004).
  - Test tầng 2: mismatch, double_free, invalid_free, aligned_new, nothrow_huge, exception_leak, virtual_dtor_leak, shared_ptr_cycle, global_ctor_leak, và các ca biên của việc phát hiện lỗi.
- **Phần 2 (hoãn, làm riêng):**
  - Overrun/underrun (guard `0xFD`), tô `0xCD`/`0xDD`.
  - `quarantine_kb` để bắt UAF; `MLT_TRACK_NEW_LOCATION`; `abort_on_error`.
  - Test tầng 2: overrun, underrun, uaf.
- **Việc tồn đọng của phần phát hiện lỗi:**
  - Đường đăng ký callback nạp DLL thất bại (`register_dll_notification` trả về false) chưa có test, vì phải ghi đè hàm trong `ntdll.dll` hoặc thêm cửa chỉ dành cho test vào `mlt.dll`.
  - Gói cài đặt cho `find_package` chưa có target `mlt::new`.
  - Hai thread free cùng một khối gần như cùng lúc vẫn crash trong CRT. Hướng thu hẹp: đánh dấu "đang free" trong freed table, thread thứ hai chờ ngắn cho dấu này tắt rồi mới gọi `HeapValidate`; tốn thêm một lần ghi mỗi lần free, chưa thử.
  - Freed table không xóa mục khi địa chỉ được cấp lại, nên một invalid free có thể bị ghi nhãn double free.
  - Mỗi lần free không rõ cặp, ví dụ DLL không link `mlt::new` cấp còn exe `delete`, mlt quét lại bảng import của module. Nên nhớ kết quả theo module; chưa đo.
- **DoD thêm:** tool không crash ở mọi kịch bản lỗi; có bảng mã lỗi MLT001–MLT00x trong README.
- **Đọc lại:** A.4–A.8, B.1–B.6, B.10.

### Sprint 7: Hoàn thiện và phát hành 0.0.1 Beta. Nhánh `feat/release-v1`
- **Việc cần làm:**
  - Đủ tùy chọn và API: `exitcode`, `min_bytes`, `break_on_alloc`, `hook_system_modules`, `quiet`, `mlt_checkpoint`, `mlt_report_since`, `mlt_ignore`, `mlt_enable`.
    - Quy ước cho `exitcode` với module `/MT`: khối chưa chắc (`may belong to the C runtime`) **có** tính vào mã thoát. Khối của CRT và khối cấp trước constructor global (khi không có PDB) **không** tính.
  - `break_on_alloc` cần bộ đếm thứ tự riêng, chỉ bật khi dùng option này. Từ Sprint 4, `seq` lấy từ đồng hồ CPU (`rdtsc`) nên tăng dần nhưng không còn là 1, 2, 3.
  - Lọc false positive theo module hệ thống.
  - `install()` + `mltConfig.cmake` → `find_package(mlt)`; hỗ trợ `FetchContent`.
  - Quy tắc phiên bản của gói là `SameMinorVersion`: `find_package(mlt 0.0.1)` nhận các bản 0.0.x từ 0.0.1. Lên 1.0 thì đổi sang `SameMajorVersion`.
  - README đầy đủ, `examples/basic`, `examples/vscode`.
  - CI: upload artifact zip (dll + lib + pdb + include).
- **Còn lại sau 0.0.1:** các option và API ở mục đầu (trừ `hook_system_modules`), lọc false positive, zip từ CI.
- **Đóng gói, để sau 0.0.1:**
  - Thêm `mlt::new` vào gói cài đặt: cài kèm `mlt_new.cpp` và `new_layer.h`, tách `BUILD_INTERFACE` với `INSTALL_INTERFACE`, thêm test.
  - Thêm file `.rc` để `mlt.dll` có thông tin phiên bản.
  - Bỏ đường dẫn máy build khỏi `mlt_lifetime.lib` bằng `/experimental:deterministic` và `/pathmap`. Đã thử được, nhưng đây là cờ thử nghiệm.
  - Zip phát hành chỉ lấy `--component mlt`, vì `mlt.pdb` chứa đường dẫn máy build.
- **DoD thêm:** một project tạo mới theo README, dùng `find_package(mlt)`, báo đúng leak.
- **Đọc lại:** E.6, H.2, I.1, I.5, J.4.

### Tổng quan
| Sprint | Nhánh | Kết quả chính | Test tích lũy |
|---|---|---|---|
| 0 | `feat/project-setup` | CMake + CI | 1 |
| 1 | `feat/core-data-structures` | mlt_core | ~30 unit |
| 2 | `feat/crt-malloc-hooks` | Bắt leak malloc/new | 5 component |
| 3 | `feat/symbolized-report` | Call stack, click được, tự báo cáo | 6 |
| 4 | `feat/multithread-perf` | Đa luồng, số đo hiệu năng | 7 |
| 5 | `feat/heap-and-loader-hooks` | HeapAlloc, DLL nạp động | 11 |
| 6 | `feat/new-layer-error-detection` | Mismatch, double free, overrun, UAF | 22 |
| 7 | `feat/release-v1` | v0.0.1 | 22 + ví dụ |

**Backlog sau v0.0.1** (đề xuất, chưa chốt): báo cáo JSON/HTML, quét reachability (C.6), snapshot/diff cho chương trình chạy lâu, hỗ trợ ARM64.
- ARM64: xem lại offset `0x110` của `PEB->LoaderLock` trong `exit_gate.cpp`. Offset này không có tài liệu và mới chỉ dùng cho x64; đọc sai thì thread giữ loader lock lại bị giữ ở cửa chặn.
- CI: job ASan cho `mlt_core`, chuyển từ Sprint 7 (chủ quyết 22/12, CI vẫn tắt tới sau v1.0).

**Việc tồn đọng của phần đa luồng và hiệu năng:**
- `stack_walk.cpp` còn ba nhánh chưa có test, bỏ đi thì test vẫn xanh: chặn `StackBase`, bỏ qua code sinh lúc chạy, và đi theo chained info.
- `bench_alloc` luôn đo bên không có mlt trước; nên đảo thứ tự xen kẽ theo vòng.
- Peak có thể sai quá 1 MB: tải thật đo được nhiều nhất 0,66 MB, nhưng 40 thread xếp thứ tự bằng tay thì vượt 1,19 MB. README, CHANGELOG và dòng `Summary` đã ghi là thường dưới 1 MB; thuật toán giữ nguyên.
- Test `LiveBytes` về hai thread chung nhóm chỉ bắt được lỗi ở nhánh `on_free` khoảng 1/3 số lần (5/15); nhánh `on_alloc` thì luôn bắt được. Muốn chắc chắn phải thêm điểm dừng chỉ dùng trong test vào `stats.cpp`.
- Chốt lại mốc overhead: bản 0.0.1 đã gộp đo được 7,6x đến 8,5x ở khối 16 B một stack, vượt mốc 6x (xem `docs/perf.md`).

## Rủi ro chính
| Rủi ro | Cách xử lý |
|---|---|
| Đệ quy hoặc deadlock trong hook | Cờ `thread_local`; không gọi DbgHelp, printf hay cấp phát khi giữ lock; test 8 thread lặp 50 lần |
| Khối cấp trước khi hook, free sau | Chỉ đếm `untracked_free`, không báo lỗi |
| False positive CRT/STL | Bỏ qua theo module hệ thống, checkpoint, `mlt_ignore` |
| Overhead | Độ sâu stack cấu hình được, dùng shard, có bench |
| Smart App Control chặn exe tự build | Ghi chú trong README; CI không bị ảnh hưởng |

## Kiểm chứng
- Mỗi sprint: `cmake --build --preset debug -j 8 && ctest --preset debug` xanh, không có skip.
- So sánh chéo với `_CrtDumpMemoryLeaks` trên cùng chương trình leak.
- `bench/` có và không có mlt (Release), số đo ghi vào `docs/perf.md`.
- Tầng 3: click vào dòng `file(line)` trong VS Code để nhảy tới đúng chỗ.
