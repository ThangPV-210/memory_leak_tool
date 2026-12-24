# Cài đặt mlt

Cách nhanh nhất là `FetchContent`, xem [README](../README.md#bắt-đầu-nhanh). Trang này mô tả đầy đủ cả hai cách. Cách nào
cũng cần `#include <mlt/mlt.h>` trong ít nhất một file `.cpp` của exe, và `mlt.dll` đặt cạnh exe.

## Cách 1: cài đặt rồi `find_package`

Trong thư mục repo mlt, build và cài cả Debug lẫn Release vào cùng một chỗ, ví dụ `C:/libs/mlt`:

```bash
cmake -S . -B build-package -A x64
cmake --build build-package --config Debug -j 8
cmake --build build-package --config Release -j 8
cmake --install build-package --config Debug --prefix C:/libs/mlt
cmake --install build-package --config Release --prefix C:/libs/mlt
```

DLL nằm ở `bin/Debug` và `bin/Release`, file `.lib` ở `lib/Debug` và `lib/Release`. Cài xong có thể xóa
hoặc dời thư mục build. Project có cấu hình khác, như `RelWithDebInfo` hay `Profile`, dùng bản Release.
Cấu hình tự đặt mà build bằng `/MDd` thì nên dùng bản Debug, ví dụ với cấu hình `DebugFast` thêm
`-DCMAKE_MAP_IMPORTED_CONFIG_DEBUGFAST=Debug` khi configure.

`mlt.pdb` chỉ cần khi debug vào trong `mlt.dll`. File này chứa đường dẫn của máy build, có thể có cả tên tài
khoản Windows. Muốn đưa gói cho người khác thì cài vào một thư mục trống với `--component mlt` để bỏ nó ra:

```bash
cmake --install build-package --config Debug --prefix C:/libs/mlt-share --component mlt
cmake --install build-package --config Release --prefix C:/libs/mlt-share --component mlt
```

`mlt_lifetime.lib` vẫn chứa đường dẫn thư mục build, nên hãy build gói đó ở một thư mục không có tên riêng.

`CMakeLists.txt` của bạn:

```cmake
cmake_minimum_required(VERSION 3.25)
project(app LANGUAGES CXX)

find_package(mlt 0.0.1 REQUIRED)

add_executable(app main.cpp)
target_link_libraries(app PRIVATE mlt::mlt)

# Release has no PDB by default, and the report needs one for file(line).
target_compile_options(app PRIVATE $<$<CONFIG:Release>:/Zi>)
target_link_options(app PRIVATE $<$<CONFIG:Release>:/DEBUG> $<$<CONFIG:Release>:/OPT:REF>
  $<$<CONFIG:Release>:/OPT:ICF>)

# Windows looks for mlt.dll next to the exe.
add_custom_command(TARGET app POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:app> $<TARGET_FILE_DIR:app>
  COMMAND_EXPAND_LISTS)
```

`main.cpp`:

```cpp
#include <mlt/mlt.h>

int main() {
    int* const values = new int[8]{};
    return values[0];
}
```

Build và chạy:

```bash
cmake -S . -B build -A x64 -DCMAKE_PREFIX_PATH=C:/libs/mlt
cmake --build build --config Debug
./build/Debug/app.exe
```

Dòng cuối chạy trong Git Bash và PowerShell; trong cmd thì gõ `build\Debug\app.exe`.

```
[mlt] active: stack_depth=16, hooked 1 modules
==== mlt: 1 leak groups, 1 blocks, 32 bytes ====
C:\demo\main.cpp(4): warning MLT001: 32 bytes in 1 blocks (32 B each)
    main.cpp(4) main
Summary: 32 bytes leaked; peak about 32 B (usually within 1.0 MB); 1 allocations
```

`find_package(mlt 0.0.1)` nhận các bản 0.0.x từ 0.0.1 và từ chối 0.1 trở lên, vì API còn có thể đổi giữa các bản 0.x.

## Cách 2: `FetchContent`

Không cần cài. Giữ nguyên `CMakeLists.txt` và `main.cpp` ở trên, chỉ thay dòng `find_package` bằng:

```cmake
include(FetchContent)
FetchContent_Declare(mlt
  GIT_REPOSITORY https://github.com/ThangPV-210/memory_leak_tool.git
  GIT_TAG main)
FetchContent_MakeAvailable(mlt)
```

Nhánh `main` là bản phát hành. Nhánh `develop` là code mới nhất, còn thay đổi; muốn thử thì đặt `GIT_TAG develop`.

Rồi configure không cần `CMAKE_PREFIX_PATH`:

```bash
cmake -S . -B build -A x64
cmake --build build --config Debug
./build/Debug/app.exe
```

mlt không thêm test, cờ biên dịch hay luật cài đặt nào vào project của bạn. Muốn dùng bản clone có sẵn
trên máy thì thêm `-DFETCHCONTENT_SOURCE_DIR_MLT=<đường dẫn clone>`.

Nếu project của bạn là thư viện, link `mlt::mlt` và có `install(EXPORT)`, thì configure báo lỗi
`requires target "mlt" that is not in any export set`. Thêm `-DMLT_INSTALL=ON` khi configure; khi đó
`cmake --install` của bạn cài luôn cả mlt. File config của bạn cũng phải tìm mlt trước khi nạp file target:

```cmake
include(CMakeFindDependencyMacro)
find_dependency(mlt)
include(${CMAKE_CURRENT_LIST_DIR}/mylibTargets.cmake)
```

Muốn debug vào trong `mlt.dll` thì chép `mlt.pdb` ra cạnh exe. Với `FetchContent`, mặc định chỉ bản Debug có
file này:

```cmake
add_custom_command(TARGET app POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E
    "$<IF:$<CONFIG:Debug>,copy_if_different;$<TARGET_PDB_FILE:mlt>;$<TARGET_FILE_DIR:app>,true>"
  COMMAND_EXPAND_LISTS)
```

## Lưu ý khi dùng

- Exe thiếu PDB thì báo cáo chỉ có `module+0xOFFSET`, không có `file(line)`. Với exe `/MT`, PDB còn cần để tách khối của
  CRT, xem [limitations.md](limitations.md#module-build-bằng-mt-hoặc-mtd).
- Exe `/MT` link với gói đã cài thì có cảnh báo `LNK4098`; dùng `FetchContent` thì không.
