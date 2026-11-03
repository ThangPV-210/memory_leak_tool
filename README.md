# memory_leak_tool (mlt)

Thư viện C++ dò memory leak cho Windows/MSVC.

> Trạng thái: đang phát triển (Sprint 0 — khung dự án, chưa có logic dò leak).

## Yêu cầu

- Windows x64
- Visual Studio 2022 (MSVC)
- CMake >= 3.21

## Build và test

```bash
cmake --preset msvc
cmake --build --preset debug -j 8
ctest --preset debug
```

Lần build đầu cần internet để tải GoogleTest.

## Lưu ý

Nếu Smart App Control chặn `mlt_unit_tests.exe`, build lại hoặc tạm tắt Smart App Control.
