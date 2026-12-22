# memory_leak_tool (mlt)

Thư viện C++ dò memory leak cho Windows/MSVC.

> Trạng thái: đang phát triển (Sprint 3 — báo cáo có `file(line)` click được, tự in khi thoát).

## Yêu cầu

- Windows x64
- Visual Studio 2022 (MSVC)
- CMake >= 3.25

## Build và test

```bash
cmake --preset msvc
cmake --build --preset debug -j 8
ctest --preset debug
```

Lần build đầu cần internet để tải GoogleTest.

## Hiệu năng

Số đo và cách đo lại bằng `bench_alloc` nằm trong [docs/perf.md](docs/perf.md).
## Phát hiện lỗi new/delete

`mlt.dll` luôn bắt double free và invalid free đi qua `free`, `realloc`, `_aligned_free`. Để kiểm cả
`new`/`delete` và bắt mismatch, link thêm `mlt::new` vào exe và từng DLL cần kiểm:

```cmake
target_link_libraries(app PRIVATE mlt::mlt mlt::new)
```

`mlt::new` biên dịch `src/new/mlt_new.cpp` vào chính target đó để thay mọi biến thể của
`operator new`/`operator delete`. Đừng link nó nếu target đã tự thay các operator này.

| Mã | Mức | Ý nghĩa | mlt làm gì |
|---|---|---|---|
| `MLT001` | warning | Khối chưa được free | Báo leak |
| `MLT002` | error | Double free: khối đã được free trước đó | Bỏ qua lần free sau |
| `MLT003` | error | Mismatch: free sai kiểu, ví dụ `new[]` với `delete`, `malloc` với `delete`, `new` với `free` | Free đúng kiểu đã cấp. Riêng `realloc` trên khối aligned trả về null và giữ nguyên khối |
| `MLT004` | error | Invalid free: địa chỉ không phải khối heap còn sống | Bỏ qua |

Gặp lỗi, chương trình vẫn chạy tiếp. mlt in ngay một dòng không có symbol, nên chương trình có crash
sau đó thì vẫn còn dấu vết. Báo cáo sau đó in lại lỗi kèm `file(line)` và call stack:

```
[mlt] MLT002 double free of 0x1c7171fa160 at app.exe+0x28f7
D:\demo\x.cpp(9): error MLT002: double free of 0x1c7171fa160 (4 B, freed earlier at x.cpp(8))
    x.cpp(9) main
```

Dòng in ngay không có chữ `error`, để MSBuild chỉ đếm dòng có `file(line)` trong báo cáo.
Lỗi cùng loại từ cùng call stack chỉ in dòng ngay một lần; báo cáo ghi số lần lặp. Tối đa 256 lỗi khác
nhau được liệt kê, các lỗi sau đó chỉ được đếm.

Giới hạn:

- Không báo mismatch ở ranh giới với DLL không link `mlt::new`: `new`/`delete` của DLL đó nhìn giống
  `malloc`/`free`. Mismatch `malloc` với `delete` cần call stack, nên không báo khi `stack_depth=0`.
- `new` với `free` và `malloc` với `delete` chỉ được báo khi module gọi thẳng `free` hoặc `malloc` qua
  bảng import. Bản Release có thể gọi bằng tail call hoặc qua thanh ghi, khi đó mlt không chắc ai gọi
  nên im lặng.
- `delete` hoặc `free` trên mảng `new T[n]` có destructor được nhận ra nhờ số phần tử lưu ở đầu khối.
  `delete` vào giữa mảng có thể bị nhận nhầm là trường hợp này nếu dữ liệu tình cờ khớp, khi đó cả
  mảng bị free.
- Double free qua `free`, `realloc`, `_aligned_free` chỉ in `allocated at`, không có `freed earlier at`,
  vì mlt chỉ chụp call stack lúc free ở `delete` của `mlt::new`.
- mlt nhớ các khối vừa free trong một bảng cố định. Khối free đã lâu có thể bị đẩy ra, khi đó double
  free của nó được báo thành `MLT004`. Nếu địa chỉ đã được cấp lại cho khối khác thì không phát hiện được.
- Với Segment Heap (bật bằng manifest `heapType`), bản Release không phát hiện được double free qua
  `free`, `realloc`, `_aligned_free`, và chương trình crash như khi không có mlt. Ở bản Debug, free một
  con trỏ vào giữa khối có thể làm chương trình dừng. Khối hợp lệ không bị báo giả.
- `mlt_new.cpp` và `mlt.dll` phải cùng phiên bản. Nếu khác, mlt in một dòng cảnh báo và coi `new`/`delete`
  là `malloc`/`free`.
- Hai thread free cùng một khối gần như cùng lúc vẫn có thể lọt qua kiểm tra và làm hỏng heap.

## Giới hạn

- Số `peak about ...` ở dòng `Summary` là số gần đúng, sai tối đa 1 MB: mỗi thread gom thay đổi rồi
  mới cộng vào tổng chung, để các thread không tranh nhau một biến đếm. Chương trình một thread có
  peak chính xác. Số khối và số byte leak luôn chính xác.
- `mlt.dll` tự pin khi nạp và không bao giờ gỡ hook, nên `FreeLibrary` không unload được nó.
  Gỡ hook lúc unload có thể ghi vào IAT của module đã unload hoặc đụng thread đang ở trong hook.
  Heap riêng của mlt sống tới khi process thoát.
- Exe không có object thoát của `mlt_lifetime` (nạp `mlt.dll` bằng `LoadLibrary`, chỉ DLL link mlt,
  link tay `mlt.lib`) vẫn có báo cáo lúc thoát, nhưng in trong `DLL_PROCESS_DETACH` nên không có
  symbol, chỉ `module+0xOFFSET`.
- Báo cáo lúc thoát luôn in, kể cả khi đã gọi `mlt_report()`. `mlt_report()` chỉ là ảnh chụp giữa
  chừng, nên gọi nó ở cuối `main` sẽ thấy hai báo cáo.
- Báo cáo lúc thoát chờ destructor global của các DLL người dùng đã được hook chạy xong rồi mới in,
  nên khối mà global của DLL free trong destructor không bị báo leak. Dòng
  `[mlt] exit report waits for N DLL(s) ...` thường in khi có DLL người dùng, báo rằng báo cáo sẽ
  ra muộn hơn. Khối cấp mới trong lúc destructor của DLL chạy chỉ có `module+0xOFFSET`.
- Chỉ chờ DLL dùng phần khởi động DLL của CRT (có import `_initterm`). DLL có phần đó nhưng đặt
  entry point riêng không gọi nó sẽ chặn báo cáo lúc thoát, chỉ còn dòng `exit report waits`.
- Có DLL người dùng mà còn thread chạy lúc thoát: mlt giữ các thread khác ở cửa hook (tối đa 2 giây)
  và chờ tối đa 1 giây cho các lời gọi CRT đang dở xong, để `ExitProcess` không giết thread đang giữ
  lock của CRT hay của mlt. Thread đang giữ loader lock (đang kết thúc, đang nạp hoặc gỡ DLL) được đi
  qua, vì `ExitProcess` cũng cần lock đó. Nếu code thoát phải chờ một thread đang bị giữ, process
  thoát chậm thêm tối đa 2 giây.
- Vẫn có lock của mlt bị thread đã chết giữ, hoặc với debug CRT (`/MDd`) hết 1 giây mà còn thread kẹt
  trong CRT, thì báo cáo được thay bằng ảnh chụp lấy trước khi destructor của DLL chạy, có dòng
  `printing a snapshot ...` ở đầu. Ảnh chụp liệt kê cả khối mà destructor của DLL hoặc thread khác
  free sau đó, và bị cắt ở 1 MiB. Không có debug CRT thì hết 1 giây vẫn in báo cáo muộn như thường.
- Thread chết ngay trong lời gọi CRT đã hook (`ExitThread` trong new handler, `TerminateThread`) vẫn bị
  tính là đang dở, nên lúc thoát mlt chờ đủ 1 giây.
- Cửa chặn đó không phủ module không được hook (module hệ thống, DLL nạp sau `mlt.dll`, module bị bỏ
  qua với `could not hook`), cũng không phủ phần CRT tự cấp phát hoặc tự khóa bên trong. Với debug CRT,
  thread bị giết ở những chỗ đó có thể làm Windows kết thúc process mà không có báo cáo nào. Đã gặp khi
  thread khác đang `fopen`/`fclose` (gần như luôn mất), đang kết thúc (khoảng 1/10 số lần nếu tạo
  thread liên tục) hoặc đang `fprintf` (hiếm). Không có debug CRT thì ca thread đang kết thúc vẫn mất
  báo cáo dưới 1% số lần. Hãy join mọi thread trước khi thoát.
- Exe không có object thoát của `mlt_lifetime`, hoặc thoát bằng `ExitProcess`, `_exit`, `quick_exit`,
  thì không có cửa chặn lẫn ảnh chụp. Khi còn thread cấp phát lúc thoát, exe đó có thể chỉ nhận
  `[mlt] exit report skipped: ...`, hoặc không có gì với debug CRT.
- DLL nạp sau `mlt.dll` chưa được hook. Khối do exe cấp rồi giao cho DLL đó free trong destructor
  vẫn bị báo leak giả.
- Code mà CRT gọi ngược từ bên trong `malloc`/`free` thật không được track: new handler khi
  `_set_new_mode(1)`, hook của debug CRT (`_CrtSetAllocHook`, `_CrtSetReportHook`). Khối cấp trong
  đó không bị báo leak. Khối đã track mà free trong đó vẫn còn bản ghi, nên có thể bị báo leak giả.
  Callback đó gọi `exit` thì vẫn ổn, vì `exit` cũng được hook. Nếu nó gọi `exit` từ module không
  được hook, thì khối free trong destructor global của cả exe lẫn DLL lúc thoát có thể bị báo leak
  giả. Nếu nó thoát bằng `_exit`, `quick_exit` hoặc `ExitProcess`, thì khối free trong destructor
  global của DLL có thể bị báo leak giả.
- Module không hook trọn được (vượt giới hạn 1024 slot, hoặc ghi IAT lỗi, ví dụ trang IAT có quyền
  execute khi process bật ACG) bị bỏ cả module và in `[mlt] could not hook <path>`. Leak của module
  đó không được báo, còn khối đã track mà nó free có thể bị báo leak giả.

## Lưu ý

Nếu Smart App Control chặn `mlt_unit_tests.exe`, build lại hoặc tạm tắt Smart App Control.
