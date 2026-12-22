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
- Chương trình có DLL người dùng mà còn thread cấp phát lúc process thoát có thể nhận
  `[mlt] exit report skipped: ...` thay cho báo cáo, hoặc không có báo cáo nào. Hãy join mọi
  thread trước khi thoát.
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
