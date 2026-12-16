# memory_leak_tool (mlt)

Thư viện C++ dò memory leak cho Windows/MSVC.

> Trạng thái: đang phát triển (Sprint 2 — hook malloc họ CRT, báo cáo thô qua `mlt_report()`).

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

## Lưu ý

Nếu Smart App Control chặn `mlt_unit_tests.exe`, build lại hoặc tạm tắt Smart App Control.
