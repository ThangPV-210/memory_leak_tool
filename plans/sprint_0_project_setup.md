# Sprint 0: Khởi tạo dự án

- **Nhánh:** `feat/project-setup` (tách từ `develop`), MR vào `develop`.
- **Thời lượng:** 2–3 ngày.
- **Plan tổng:** [memory_leak_tool_plan.md](memory_leak_tool_plan.md).
- **Đọc lại:** `knowledge/I-build-test.html` các mục I.1, I.2, I.5.

## Mục tiêu
Có khung CMake build được hai target rỗng (`mlt_core`, `mlt`), một unit test chạy qua CTest, và CI GitHub Actions xanh. Sprint này **chưa có logic dò leak**.

## Ngoài phạm vi
- Không viết `PtrTable`, hook hay báo cáo (để dành Sprint 1 và 2).
- Không sửa `.gitignore` (bạn tự sửa, xem mục "Việc của bạn").

## Danh sách file sẽ tạo
```
memory_leak_tool/
├── CMakeLists.txt
├── CMakePresets.json
├── README.md
├── LICENSE
├── CHANGELOG.md
├── include/mlt/mlt.h
├── src/core/CMakeLists.txt
├── src/core/version.h
├── src/core/version.cpp
├── src/runtime/CMakeLists.txt
├── src/runtime/dll_main.cpp
├── src/runtime/api.cpp
├── tests/CMakeLists.txt
├── tests/unit/version_test.cpp
└── .github/workflows/ci.yml
```

### `CMakeLists.txt` (gốc)
```cmake
cmake_minimum_required(VERSION 3.21)
project(mlt VERSION 0.1.0 LANGUAGES CXX)

if(NOT MSVC)
  message(FATAL_ERROR "mlt supports MSVC only")
endif()

option(MLT_BUILD_TESTS "Build mlt tests" OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(src/core)
add_subdirectory(src/runtime)

if(MLT_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
```

### `src/core/CMakeLists.txt`
```cmake
add_library(mlt_core STATIC version.cpp)
target_include_directories(mlt_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(mlt_core PRIVATE MLT_VERSION_STRING="${PROJECT_VERSION}")
target_compile_options(mlt_core PRIVATE /W4 /permissive-)
```

### `src/core/version.h`, `src/core/version.cpp`
```cpp
#pragma once

namespace mlt::core {

const char* version_string();

}  // namespace mlt::core
```
```cpp
#include "version.h"

namespace mlt::core {

const char* version_string() { return MLT_VERSION_STRING; }

}  // namespace mlt::core
```

### `include/mlt/mlt.h`
```cpp
#pragma once

#ifdef MLT_BUILDING_DLL
#define MLT_API __declspec(dllexport)
#else
#define MLT_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

MLT_API const char* mlt_version(void);

#ifdef __cplusplus
}
#endif
```
Hàm `mlt_version` là **đề xuất thêm**: nó không có trong danh sách API của plan tổng. Lý do cần có: Sprint 0 cần một hàm export để DLL có nội dung và test link được. Nếu bạn không muốn thêm API này, có thể chỉ để `DllMain` rỗng và chưa test DLL ở sprint này.

### `src/runtime/CMakeLists.txt`
```cmake
add_library(mlt SHARED dll_main.cpp api.cpp)
add_library(mlt::mlt ALIAS mlt)
target_include_directories(mlt PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_compile_definitions(mlt PRIVATE MLT_BUILDING_DLL)
target_link_libraries(mlt PRIVATE mlt_core)
target_compile_options(mlt PRIVATE /W4 /permissive-)
```

### `src/runtime/dll_main.cpp`, `src/runtime/api.cpp`
```cpp
#include <windows.h>

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID /*reserved*/) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}
```
```cpp
#include <mlt/mlt.h>

#include "version.h"

extern "C" MLT_API const char* mlt_version(void) { return mlt::core::version_string(); }
```

### `tests/CMakeLists.txt`, `tests/unit/version_test.cpp`
```cmake
include(FetchContent)
FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

add_executable(mlt_unit_tests unit/version_test.cpp)
target_link_libraries(mlt_unit_tests PRIVATE mlt_core mlt::mlt GTest::gtest_main)

include(GoogleTest)
gtest_discover_tests(mlt_unit_tests)
```
```cpp
#include <gtest/gtest.h>
#include <mlt/mlt.h>

#include <cstring>

#include "version.h"

TEST(Version, CoreMatchesProjectVersion) {
    EXPECT_STREQ(mlt::core::version_string(), "0.1.0");
}

TEST(Version, DllExportsSameVersion) {
    EXPECT_STREQ(mlt_version(), mlt::core::version_string());
}
```
`mlt.dll` phải nằm cạnh `mlt_unit_tests.exe` thì test mới chạy được. Với generator Visual Studio, hai file này mặc định nằm ở hai thư mục khác nhau, nên cần thêm `set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)` vào CMake gốc (trước `add_subdirectory`).

### `CMakePresets.json`
```json
{
  "version": 6,
  "configurePresets": [
    { "name": "msvc", "generator": "Visual Studio 17 2022", "architecture": "x64",
      "binaryDir": "${sourceDir}/build", "cacheVariables": { "MLT_BUILD_TESTS": "ON" } },
    { "name": "msvc-release", "inherits": "msvc",
      "binaryDir": "${sourceDir}/build-release", "cacheVariables": { "MLT_BUILD_TESTS": "OFF" } }
  ],
  "buildPresets": [
    { "name": "debug",   "configurePreset": "msvc", "configuration": "Debug",   "jobs": 8 },
    { "name": "release", "configurePreset": "msvc", "configuration": "Release", "jobs": 8 }
  ],
  "testPresets": [
    { "name": "debug", "configurePreset": "msvc", "configuration": "Debug",
      "output": { "outputOnFailure": true }, "execution": { "noTestsAction": "error" } }
  ]
}
```
- Preset `msvc` dùng cho phát triển: bật test.
- Preset `msvc-release` dùng cho đóng gói: tắt test, nên test không lọt vào bản phát hành.
- `"jobs": 8` cố định số job theo coding rule.
- `noTestsAction: error` đảm bảo CTest báo lỗi khi không tìm thấy test nào, thay vì báo xanh.

### `.github/workflows/ci.yml`
```yaml
name: ci
on:
  push:
    branches: [develop, main]
  pull_request:

jobs:
  build:
    runs-on: windows-latest
    strategy:
      fail-fast: false
      matrix:
        config: [Debug, Release]
    steps:
      - uses: actions/checkout@v4
      - name: Configure
        run: cmake --preset msvc
      - name: Build
        run: cmake --build build --config ${{ matrix.config }} -j 8
      - name: Test
        run: ctest --test-dir build -C ${{ matrix.config }} --output-on-failure --no-tests=error
```

### `README.md`, `LICENSE`, `CHANGELOG.md`
- **README:** mô tả ngắn dự án, yêu cầu (Windows, MSVC 2022, CMake ≥ 3.21), lệnh build/test, trạng thái "đang phát triển".
- **LICENSE:** MIT. Năm 2026, tên tác giả bạn tự điền.
- **CHANGELOG.md:** mục `## [Unreleased]` với dòng `- Project skeleton: CMake, presets, CI, unit test`.

## Lệnh build và test
```bash
git checkout develop && git pull origin develop
git checkout -b feat/project-setup

cmake --preset msvc                     # configure lần đầu: bạn tự chạy
cmake --build --preset debug -j 8
ctest --preset debug
```

## Việc của bạn
- Tạo nhánh `feat/project-setup` (lệnh ở trên).
- Thêm vào `.gitignore` nếu muốn: `build*/` và file phụ của LaTeX trong `plans/` (`*.aux`, `*.log`, `*.toc`, `*.out`).
- Commit với message gợi ý: `chore: add cmake skeleton and ci workflow`. Push và tạo MR vào `develop`.

## Definition of Done
- [ ] Build Debug và Release không có warning với `/W4`.
- [ ] `ctest --preset debug` chạy 2 test, cả 2 PASS, không có skip.
- [ ] CI xanh cả 2 cấu hình.
- [ ] Có dòng tương ứng trong `CHANGELOG.md`.

## Rủi ro
| Rủi ro | Cách xử lý |
|---|---|
| Test không tìm thấy `mlt.dll` khi chạy | Đặt `CMAKE_RUNTIME_OUTPUT_DIRECTORY` chung (xem ghi chú ở mục test) |
| FetchContent cần internet | Lần build đầu phải có mạng. CI luôn có mạng |
| Smart App Control chặn file `mlt_unit_tests.exe` | Build lại, hoặc tạm tắt Smart App Control; ghi chú trong README |
