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
- Có DLL người dùng mà còn thread chạy lúc thoát: mlt giữ các thread khác ở cửa hook (tối đa 2 giây)
  và chờ tối đa 1 giây cho các lời gọi CRT đang dở xong, để `ExitProcess` không giết thread đang giữ
  lock của CRT hay của mlt. Nếu code thoát phải chờ một thread đang bị giữ, process thoát chậm thêm tối
  đa 2 giây.
- Hết 1 giây mà vẫn còn thread kẹt trong CRT, hoặc vẫn có lock của mlt bị thread đã chết giữ, thì báo
  cáo được thay bằng ảnh chụp lấy trước khi destructor của DLL chạy, có dòng `printing a snapshot ...`
  ở đầu. Ảnh chụp liệt kê cả khối mà destructor của DLL hoặc thread khác free sau đó, và bị cắt ở 1 MiB.
- Cửa chặn đó không phủ module không được hook (module hệ thống, DLL nạp sau `mlt.dll`, module bị bỏ
  qua với `could not hook`), cũng không phủ hàm CRT tự cấp phát bên trong như `fopen`. Với debug CRT
  (`/MDd`), thread bị giết khi đang giữ heap lock từ những chỗ đó làm Windows kết thúc process mà không
  có báo cáo nào. Hãy join mọi thread trước khi thoát.
- Exe không có object thoát của `mlt_lifetime` không có cửa chặn lẫn ảnh chụp, nên khi còn thread cấp
  phát lúc thoát có thể chỉ nhận `[mlt] exit report skipped: ...`, hoặc không có gì với debug CRT.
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
