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

## Dùng mlt trong project của bạn

Chỉ cần ba việc: lấy target `mlt::mlt` bằng một trong hai cách dưới đây, `#include <mlt/mlt.h>` trong ít
nhất một file `.cpp` của exe, và đặt `mlt.dll` cạnh exe. Báo cáo leak tự in khi chương trình thoát.

### Cách 1: cài đặt rồi `find_package`

Trong thư mục repo mlt, build và cài cả Debug lẫn Release vào cùng một chỗ, ví dụ `C:/libs/mlt`:

```bash
cmake -S . -B build-package -A x64
cmake --build build-package --config Debug -j 8
cmake --build build-package --config Release -j 8
cmake --install build-package --config Debug --prefix C:/libs/mlt
cmake --install build-package --config Release --prefix C:/libs/mlt
```

DLL nằm ở `bin/Debug` và `bin/Release`, file `.lib` ở `lib/Debug` và `lib/Release`. Cài xong có thể xóa
hoặc dời thư mục build. `mlt.pdb` chỉ cần khi debug vào trong `mlt.dll`; thêm `--component mlt` vào lệnh
`cmake --install` để bỏ nó ra.

`CMakeLists.txt` của bạn:

```cmake
cmake_minimum_required(VERSION 3.25)
project(app LANGUAGES CXX)

find_package(mlt 0.1 REQUIRED)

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
build\Debug\app.exe
```

```
[mlt] active: stack_depth=16, hooked 1 modules
==== mlt: 1 leak groups, 1 blocks, 32 bytes ====
C:\demo\main.cpp(4): warning MLT001: 32 bytes in 1 blocks (32 B each)
    main.cpp(4) main
Summary: 32 bytes leaked; peak 32 B; 1 allocations
```

`find_package(mlt 0.1)` nhận mọi bản 0.1.x và từ chối 0.2 trở lên.

### Cách 2: `FetchContent`

Không cần cài. Giữ nguyên `CMakeLists.txt` và `main.cpp` ở trên, chỉ thay dòng `find_package` bằng:

```cmake
include(FetchContent)
FetchContent_Declare(mlt
  GIT_REPOSITORY https://github.com/ThangPV-210/memory_leak_tool.git
  GIT_TAG develop)
FetchContent_MakeAvailable(mlt)
```

Rồi configure không cần `CMAKE_PREFIX_PATH`:

```bash
cmake -S . -B build -A x64
cmake --build build --config Debug
build\Debug\app.exe
```

mlt không thêm test, cờ biên dịch hay luật cài đặt nào vào project của bạn. Muốn dùng bản clone có sẵn
trên máy thì thêm `-DFETCHCONTENT_SOURCE_DIR_MLT=<đường dẫn clone>`.

### Lưu ý khi dùng

- **Chưa hỗ trợ project build `/MT` hoặc `/MTd`.** Exe `/MT` vẫn link và chạy được, nhưng mlt không thấy
  cấp phát nào nên báo `0 leak groups` dù có leak. Dấu hiệu: cảnh báo `LNK4098` khi link và dòng
  `hooked 0 modules` khi chạy. Hãy build bằng `/MD` hoặc `/MDd` (mặc định của CMake).
- Exe thiếu PDB thì báo cáo chỉ có `module+0xOFFSET`, không có `file(line)`.

Ví dụ có sẵn: [examples/basic](examples/basic) dùng được cả hai cách, [examples/vscode](examples/vscode)
cho phép click vào dòng báo cáo trong VS Code.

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
