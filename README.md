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

## Lưu ý

Nếu Smart App Control chặn `mlt_unit_tests.exe`, build lại hoặc tạm tắt Smart App Control.
