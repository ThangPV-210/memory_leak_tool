# Sắp xếp lại source trước Sprint 1

- **Nhánh đề xuất:** `fix/source-layout` (tách từ `develop`), MR vào `develop`.
- **Thời lượng:** nửa ngày.
- **Plan tổng:** [memory_leak_tool_plan.md](memory_leak_tool_plan.md).
- **Trạng thái repo lúc lên plan (2026-11-22):** đã `git fetch`. `develop` khớp `origin/develop`. Nhánh `feat/core-data-structures` đi trước `develop` 1 commit và chỉ có tài liệu (`plans/sprint_1_core_data_structures.md`, `note.md`). Trong `src/` mới có code của Sprint 0.

## Mục tiêu
Dọn khung dự án **trước khi** thêm khoảng 15 file của Sprint 1, để:
- include không đụng tên khi `src/runtime/` có header riêng;
- cờ biên dịch khai báo một chỗ, áp cho cả test;
- unit test không giữ hai bản state của `mlt_core`;
- sửa các lỗi cấu hình đã thấy khi review (CMake version, thiếu `.clang-format`).

Không thay đổi hành vi của `mlt.dll` hay API `mlt_version`.

## Ngoài phạm vi
- Không viết code Sprint 1 (`PtrTable`, `StackDepot`...).
- Không tạo `tests/component/` và `tests/manual/` khi chưa có test thật (để Sprint 2).
- Không đụng `knowledge/`.
- `.gitignore`: bạn tự sửa (xem mục "Việc của bạn").

## Cấu trúc trước và sau
```
TRƯỚC                                   SAU
memory_leak_tool/                       memory_leak_tool/
├── note.md                             ├── .clang-format                 (mới)
├── CMakeLists.txt                      ├── CMakeLists.txt                (sửa)
├── src/core/version.h                  ├── src/core/version.h            (giữ nguyên chỗ)
├── src/runtime/api.cpp                 ├── src/runtime/api.cpp           (sửa include)
├── tests/CMakeLists.txt                ├── tests/CMakeLists.txt          (chỉ còn gtest + add_subdirectory)
└── tests/unit/version_test.cpp         ├── tests/unit/CMakeLists.txt     (mới)
                                        ├── tests/unit/version_test.cpp   (sửa)
                                        └── plans/sprint_1_design_questions.md  (chuyển từ note.md)
```

## Danh sách thay đổi

| # | Thay đổi | Lý do làm | Lý do để không làm |
|---|---|---|---|
| 1 | `cmake_minimum_required(VERSION 3.25)`, README ghi `CMake >= 3.25` | `CMakePresets.json` version 6 cần CMake 3.25. Với 3.21–3.24 thì `cmake_minimum_required` vẫn qua nhưng `--preset` lỗi | Không có. Đây là sửa lỗi |
| 2 | Include theo đường dẫn module: `#include "core/version.h"`, include dir là `src/` | Sprint 1–3 sẽ có `hash.h`, `stats.h`, `registry.h`... Tên phẳng dễ đụng nhau giữa core, runtime và header của bên thứ ba. Nhìn include biết ngay file thuộc module nào | Include dài hơn. Phải sửa 4 dòng `#include` trong code mẫu của plan Sprint 1. Hiện tại chưa có đụng tên thật |
| 3 | Target INTERFACE `mlt_compile_options` gom `/W4 /permissive-`, link vào `mlt_core`, `mlt`, `mlt_unit_tests` | DRY: hiện đang lặp ở 2 file. Test hiện không có `/W4`, sau này thêm target (bench, component) chỉ cần link một dòng | Thêm một target nhỏ ở CMake gốc. Viết thẳng 2 dòng như hiện tại vẫn chạy |
| 4 | Unit test chỉ link `mlt_core`. Bỏ test `DllExportsSameVersion` khỏi `mlt_unit_tests` | Sprint 1 có state toàn cục (`Stats`). Exe link cả `mlt_core` tĩnh lẫn `mlt.dll` thì mỗi bên giữ một bản state, test unit không phản ánh state trong DLL. Kiến trúc 3 tầng cũng tách unit (core) với component (DLL) | Mất test DLL duy nhất cho tới Sprint 2. Bù lại: build vẫn tạo `mlt.dll`, nên lỗi link hoặc export vẫn bị bắt lúc build |
| 5 | Unit test so với `MLT_EXPECTED_VERSION="${PROJECT_VERSION}"` thay cho chuỗi `"0.1.0"` | Bump version thì test không hỏng vô cớ | Test hard-code là một cách nhắc cập nhật CHANGELOG khi bump. Nhưng việc nhắc đó nên nằm ở checklist release |
| 6 | Tách `tests/unit/CMakeLists.txt`. `tests/CMakeLists.txt` chỉ còn FetchContent + `add_subdirectory(unit)` | Sprint 1 thêm 6 file test, Sprint 2 thêm `component/`. Mỗi tầng một CMakeLists đúng như cấu trúc trong plan tổng | Thêm một file. Với một tầng duy nhất thì gộp vẫn đủ |
| 7 | Thêm `.clang-format` (Google, `IndentWidth: 4`, `ColumnLimit: 100`) | Luật bắt chạy `clang-format -i`, nhưng chưa có file cấu hình nên clang-format dùng LLVM mặc định (thụt 2 space) và sẽ đổi indent của mọi file. Cấu hình này khớp code hiện tại (thụt 4, `}  // namespace`, dòng dài nhất 88) | Phải chốt style ngay bây giờ. Máy này chưa có `clang-format` trong PATH (đã kiểm tra), cần cài (LLVM hoặc component "C++ Clang tools" của VS) |
| 8 | Chuyển `note.md` thành `plans/sprint_1_design_questions.md` | Nội dung là câu hỏi thiết kế của Sprint 1. Luật làm việc quy định tài liệu plan nằm trong `plans/` | Mất lịch sử `git log` theo tên cũ, trừ khi dùng `git log --follow` |
| 9 | Thêm test preset `release` (phần sửa CI đã bỏ vì CI đang tắt) | DoD yêu cầu `ctest --preset release`, hiện chưa có preset này | Thêm khoảng 3 dòng JSON. Gọi `ctest --test-dir build -C Release` vẫn chạy được |

Mục 2–9 là **đề xuất**, bạn có thể bỏ mục nào không muốn. Mục 1 là sửa lỗi.

## Chi tiết

### `CMakeLists.txt` (gốc)
```cmake
cmake_minimum_required(VERSION 3.25)
project(mlt VERSION 0.1.0 LANGUAGES CXX)

if(NOT MSVC)
  message(FATAL_ERROR "mlt supports MSVC only")
endif()

option(MLT_BUILD_TESTS "Build mlt tests" OFF)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Keep mlt.dll next to the test executables.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

add_library(mlt_compile_options INTERFACE)
target_compile_options(mlt_compile_options INTERFACE /W4 /permissive-)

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
target_include_directories(mlt_core PUBLIC ${PROJECT_SOURCE_DIR}/src)
target_compile_definitions(mlt_core PRIVATE MLT_VERSION_STRING="${PROJECT_VERSION}")
target_link_libraries(mlt_core PRIVATE mlt_compile_options)
```

### `src/runtime/CMakeLists.txt`
```cmake
add_library(mlt SHARED dll_main.cpp api.cpp)
add_library(mlt::mlt ALIAS mlt)
target_include_directories(mlt PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_compile_definitions(mlt PRIVATE MLT_BUILDING_DLL)
target_link_libraries(mlt PRIVATE mlt_core mlt_compile_options)
```

### `src/core/version.cpp`, `src/runtime/api.cpp`
```cpp
#include "core/version.h"
```
Chỉ đổi dòng `#include`, phần còn lại giữ nguyên.

### `tests/CMakeLists.txt`
```cmake
include(FetchContent)
FetchContent_Declare(googletest
  URL https://github.com/google/googletest/archive/refs/tags/v1.15.2.zip)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

include(GoogleTest)
add_subdirectory(unit)
```

### `tests/unit/CMakeLists.txt` (mới)
```cmake
add_executable(mlt_unit_tests version_test.cpp)
target_compile_definitions(mlt_unit_tests PRIVATE MLT_EXPECTED_VERSION="${PROJECT_VERSION}")
target_link_libraries(mlt_unit_tests PRIVATE mlt_core mlt_compile_options GTest::gtest_main)
gtest_discover_tests(mlt_unit_tests)
```

### `tests/unit/version_test.cpp`
```cpp
#include <gtest/gtest.h>

#include "core/version.h"

TEST(Version, CoreMatchesProjectVersion) {
    EXPECT_STREQ(mlt::core::version_string(), MLT_EXPECTED_VERSION);
}
```

### `.clang-format` (mới)
```yaml
BasedOnStyle: Google
IndentWidth: 4
ColumnLimit: 100
AccessModifierOffset: -4
DerivePointerAlignment: false
PointerAlignment: Left
```

### `CMakePresets.json` (mục 9)
Thêm vào `testPresets`:
```json
{ "name": "release", "configurePreset": "msvc", "configuration": "Release",
  "output": { "outputOnFailure": true }, "execution": { "noTestsAction": "error" } }
```

### `CHANGELOG.md`, `README.md`
- CHANGELOG thêm một dòng: `- Source layout: module-prefixed includes, shared compile options, clang-format config`.
- README: `CMake >= 3.25`.

## Ảnh hưởng tới Sprint 1
- Plan `sprint_1_core_data_structures.md`: đổi 4 dòng `#include "raw_allocator.h"` / `"ptr_table.h"` thành `"core/..."`. Header test `tests/unit/test_allocator.h` include `"core/raw_allocator.h"`.
- Thứ tự gộp: merge `fix/source-layout` vào `develop` trước, sau đó rebase `feat/core-data-structures` lên `develop`. Nhánh Sprint 1 hiện chỉ có tài liệu nên rebase không xung đột, trừ `note.md` nếu áp dụng mục 8 (khi đó chuyển file trên nhánh này luôn và bỏ khỏi nhánh kia).
- Số test DoD của Sprint 1: trừ đi 1 (bỏ `DllExportsSameVersion`).

## Việc của bạn
- Tạo nhánh `fix/source-layout` từ `develop`.
- Sửa `.gitignore`: thêm `build/` và `build-*/`.
- Configure lại build dir (cache hiện đã mất): `cmake --preset msvc`. Bắt buộc vì đổi `cmake_minimum_required` và cấu trúc CMake.
- Cài `clang-format` nếu duyệt mục 7.
- Commit gợi ý: `refactor: reorganize source layout and build options`.

## Lệnh build và test
```bash
cmake --preset msvc                     # bạn chạy
cmake --build --preset debug -j 8
ctest --preset debug
cmake --build --preset release -j 8
ctest --preset release
clang-format -i src/core/version.cpp src/runtime/api.cpp tests/unit/version_test.cpp
```

## Definition of Done
- [ ] Build Debug và Release không có warning `/W4`, kể cả target test.
- [ ] `ctest --preset debug` và `--preset release`: 1/1 PASS, không skip.
- [ ] `clang-format --dry-run --Werror` không báo gì trên các file đã sửa.
- [ ] Có dòng tương ứng trong `CHANGELOG.md`.

## Rủi ro
| Rủi ro | Cách xử lý |
|---|---|
| Include dir `src/` là PUBLIC nên target link `mlt_core` thấy được cả `runtime/*.h` | Runtime header chỉ include từ runtime. Nếu cần chặn cứng thì Sprint 2 cho runtime dùng include dir PRIVATE riêng |
| `/W4` áp lên test làm lộ warning từ macro gtest | gtest 1.15 sạch với `/W4`. Nếu có thì sửa trong cùng nhánh, không tắt warning toàn cục |
| Đổi tên nhánh sang `fix/` dù phần lớn là refactor | Luật nhánh chỉ có `feat/` và `fix/`. Mục 1 và 7 là sửa lỗi nên chọn `fix/` |
