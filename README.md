# memory_leak_tool (mlt)

Thư viện dò memory leak và lỗi free cho chương trình C++ trên Windows (MSVC, x64). Link thêm một thư viện, thêm một dòng
`#include`, chạy chương trình như bình thường. Khi chương trình thoát, mlt in ra từng chỗ cấp phát chưa được free, kèm
file, dòng và call stack.

```
C:\demo\main.cpp(4): warning MLT001: 32 bytes in 1 blocks (32 B each)
    main.cpp(4) main
Summary: 32 bytes leaked; peak about 32 B (usually within 1.0 MB); 1 allocations
```

> **Trạng thái:** 0.0.1 Beta: API và định dạng báo cáo có thể còn đổi.

**Mục lục:** [Tính năng](#tính-năng) · [Bắt đầu nhanh](#bắt-đầu-nhanh) · [Đọc báo cáo](#đọc-báo-cáo) ·
[Kiểm new và delete](#kiểm-new-và-delete) · [Tùy chọn](#tùy-chọn) · [Hạn chế](#hạn-chế) ·
[Cách hoạt động](#cách-hoạt-động) · [Build và test mlt](#build-và-test-mlt) · [Tài liệu](#tài-liệu)

## Tính năng

- **Tìm leak** của `malloc`, `calloc`, `realloc`, `_aligned_malloc`, `new`, và của `HeapAlloc` trên mọi heap.
- **Bắt lỗi free**: free hai lần, free địa chỉ sai, free sai kiểu, trả khối cho heap khác. Chương trình chạy tiếp sau
  khi báo lỗi.
- **Chỉ đúng dòng code.** Dòng báo cáo theo định dạng của MSBuild, nên bấm vào được trong Visual Studio và VS Code.
- **Không cần sửa code cấp phát.** Theo dõi cả exe và các DLL nạp sẵn cùng exe, build bằng `/MD` hay `/MT`, Debug hay
  Release.

mlt không thấy mọi khối và không bắt được mọi lỗi. Đọc mục [Hạn chế](#hạn-chế) trước khi tin vào báo cáo
`0 leak groups`.

## Bắt đầu nhanh

**Cần có:** Windows x64, Visual Studio 2022 với bộ công cụ C++ (gồm cả `ml64`), CMake 3.25 trở lên.

**1. Tạo `CMakeLists.txt`:**

```cmake
cmake_minimum_required(VERSION 3.25)
project(app LANGUAGES CXX)

include(FetchContent)
FetchContent_Declare(mlt
  GIT_REPOSITORY https://github.com/ThangPV-210/memory_leak_tool.git
  GIT_TAG main)
FetchContent_MakeAvailable(mlt)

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

**2. Tạo `main.cpp`** có một khối quên free:

```cpp
#include <mlt/mlt.h>

int main() {
    int* const values = new int[8]{};
    return values[0];
}
```

**3. Build và chạy** (Git Bash hoặc PowerShell; trong cmd thì gõ `build\Debug\app.exe`):

```bash
cmake -S . -B build -A x64
cmake --build build --config Debug
./build/Debug/app.exe
```

Với project có sẵn, chỉ cần ba việc: link `mlt::mlt` vào exe, `#include <mlt/mlt.h>` trong ít nhất một file `.cpp` của
exe, và đặt `mlt.dll` cạnh exe.

Nhánh `main` là bản phát hành. Nhánh `develop` là code mới nhất, còn thay đổi; muốn thử thì đặt `GIT_TAG develop`.
Muốn cài mlt một lần rồi dùng `find_package`, hoặc project của bạn là thư viện, thì xem
[docs/install.md](docs/install.md).

## Đọc báo cáo

Chương trình ở trên in ra `stderr` và cửa sổ Output của debugger:

```
[mlt] active: stack_depth=16, hooked 1 modules
==== mlt: 1 leak groups, 1 blocks, 32 bytes ====
C:\demo\main.cpp(4): warning MLT001: 32 bytes in 1 blocks (32 B each)
    main.cpp(4) main
Summary: 32 bytes leaked; peak about 32 B (usually within 1.0 MB); 1 allocations
```

- Các khối cấp từ cùng một call stack được gom thành một nhóm. Mỗi nhóm có một dòng `MLT001`, theo sau là call stack.
- Số khối và số byte leak là số chính xác, tính trên những gì mlt theo dõi. Số `peak` là số gần đúng.
- Muốn xem giữa chừng thì gọi `mlt_report()`. Báo cáo lúc thoát vẫn in như thường.
- Chỉ thấy `app.exe+0x28f7` mà không có tên file: thiếu PDB, hoặc chương trình thoát bằng đường không nạp được ký hiệu
  (ví dụ `ExitProcess`).
- Dòng `[mlt] provisional exit report ...` nghĩa là bản tạm: nó có thể liệt kê cả khối mà các DLL sắp free.

| Mã | Mức | Ý nghĩa | mlt làm gì |
|---|---|---|---|
| `MLT001` | warning | Khối chưa được free | Báo leak |
| `MLT002` | error | Free hai lần | Bỏ qua lần free sau |
| `MLT003` | error | Free sai kiểu (ví dụ `new[]` với `delete`), hoặc trả khối cho heap khác | Sai kiểu: free đúng kiểu đã cấp. Sai heap: bỏ qua lời gọi. Nếu lỗi nằm ở `realloc` thì trả về null và giữ nguyên khối |
| `MLT004` | error | Free một địa chỉ không phải khối còn sống | Bỏ qua |
| `MLT005` | warning | Module `/MT` không theo dõi được, hoặc thiếu PDB để tách khối của CRT | Báo cáo tiếp, có ghi chú |

## Kiểm new và delete

Chỉ với `mlt::mlt`, mlt đã bắt được free hai lần và free địa chỉ sai qua `free`, `realloc`, `_aligned_free`. Muốn kiểm
cả `new`, `delete` và bắt free sai kiểu, link thêm `mlt::new` vào exe và từng DLL cần kiểm:

```cmake
target_link_libraries(app PRIVATE mlt::mlt mlt::new)
```

Khi gặp lỗi, mlt in ngay một dòng, rồi in lại đầy đủ trong báo cáo:

```
[mlt] MLT002 double free of 0x1c7171fa160 at app.exe+0x28f7
D:\demo\x.cpp(9): error MLT002: double free of 0x1c7171fa160 (4 B, freed earlier at x.cpp(8))
    x.cpp(9) main
```

- `mlt::new` thay mọi `operator new` và `operator delete` của target đó. Đừng link nó nếu target đã tự thay các operator
  này.
- `mlt::new` chỉ có khi lấy mlt bằng `FetchContent`.
- Trong module `/MT`, lỗi của `malloc`, `free`, `new`, `delete` không được báo.

## Tùy chọn

Đặt biến môi trường `MLT_OPTIONS`, các cặp cách nhau bằng dấu `:`. Ví dụ trong PowerShell:

```powershell
$env:MLT_OPTIONS = "stack_depth=32:max_groups=20"
./build/Debug/app.exe
```

| Tùy chọn | Mặc định | Tác dụng |
|---|---|---|
| `enabled` | `1` | `0` tắt mlt |
| `stack_depth` | `16` | Số khung hàm lưu cho mỗi lần cấp phát, từ 0 đến 64 |
| `max_groups` | `50` | Số nhóm tối đa được in, `0` là in hết |
| `report` | `text` | `msbuild` chỉ in các dòng leak, lỗi và cảnh báo, không có call stack và dòng tổng kết |
| `color` | `auto` | `auto`, `1` hoặc `0`. Chế độ `auto` tôn trọng biến `NO_COLOR` |
| `debugger_output` | `1` | `0` không gửi báo cáo tới debugger |
| `crt_blocks` | `0` | `1` liệt kê cả khối của CRT trong module `/MT` |
| `hook_system_modules` | `0` | `1` theo dõi cả `malloc` của các DLL nằm dưới `C:\Windows` |

`min_bytes`, `exitcode`, `break_on_alloc` và `quiet` được nhận nhưng chưa có tác dụng.

## Hạn chế

Đây là những điều dễ làm bạn hiểu sai báo cáo nhất. Danh sách đầy đủ nằm ở
[docs/limitations.md](docs/limitations.md).

**Leak có thể bị bỏ sót**

- DLL nạp trong lúc chương trình đang chạy (`LoadLibrary`, plugin) chưa được theo dõi.
- Module dùng CRT cũ (`msvcrt.dll`, `msvcr120.dll`...) hoặc bị nén (UPX) không được theo dõi, và không có cảnh báo.
- `LocalAlloc`, `GlobalAlloc`, `VirtualAlloc`, và `HeapAlloc` lấy qua `GetProcAddress` không được theo dõi.

**Báo cáo có thể có leak giả**

- Khối của exe được free trong một DLL nạp sau `mlt.dll`.
- Module `/MT` không có PDB: khối của CRT bị lẫn vào, kèm ghi chú `may belong to the C runtime`. Hãy giữ PDB của bản
  Release.

**Thoát khi còn thread khác đang chạy**

- Báo cáo có thể chỉ là bản tạm, thiếu ký hiệu hoặc bị mất. Trong ca hiếm, chương trình có thể treo hoặc crash lúc
  thoát. Hãy join mọi thread trước khi thoát.
- Exe `/MTd` không có object thoát của mlt dễ crash và mất báo cáo nếu thread khác còn `malloc`, `free` lúc thoát. Xem
  [Module build bằng `/MT`](docs/limitations.md#module-build-bằng-mt-hoặc-mtd).
- Để in được bản tạm, mlt sửa vài byte mã của ntdll trong bộ nhớ của chính chương trình khi nó bắt đầu thoát, không ghi
  gì ra file hệ thống. Phần mềm diệt virus có thể cảnh báo.

**Lỗi free có thể bị bỏ sót**

- Khi chương trình từng nạp một DLL mà mlt không theo dõi được, `MLT003` bị tắt một phần. Báo cáo có dòng
  `MLT003 is partly off`.
- `_aligned_free` hai lần trên cùng một khối có thể free nhầm khối khác, giống khi không có mlt.

**Chưa có:** phát hiện ghi tràn khối nhớ và dùng khối nhớ sau khi free. Hãy dùng AddressSanitizer cho hai loại lỗi này.

**Tốc độ:** đo ngày 22/12/2026, một cặp `malloc`/`free` 16 B chậm đi khoảng 7,6 đến 10,9 lần. Chỉ nên dùng mlt khi phát
triển và kiểm thử. Số đo chi tiết ở [docs/perf.md](docs/perf.md).

## Cách hoạt động

1. **Khởi động:** exe nạp `mlt.dll`. mlt sửa bảng import của các module để `malloc`, `free`, `HeapAlloc`... đi qua nó.
2. **Đang chạy:** mỗi lần cấp phát, mlt ghi lại địa chỉ, kích thước và call stack. Mỗi lần free, mlt kiểm tra rồi gỡ bản
   ghi.
3. **Lúc thoát:** bản ghi nào còn lại là leak. mlt gom chúng theo call stack, tra PDB ra file và dòng, rồi in báo cáo.

## Build và test mlt

```bash
cmake --preset msvc
cmake --build --preset debug -j 8
ctest --preset debug
```

Lần đầu cần internet để tải GoogleTest. Bản Release dùng preset `release`. Nếu Smart App Control chặn
`mlt_unit_tests.exe`, build lại hoặc tạm tắt Smart App Control.

## Tài liệu

| Tài liệu | Nội dung |
|---|---|
| [docs/install.md](docs/install.md) | Cài đặt, `find_package`, `FetchContent`, đóng gói cho người khác |
| [docs/limitations.md](docs/limitations.md) | Mọi hạn chế đã biết, module `/MT`, hành vi lúc thoát |
| [docs/perf.md](docs/perf.md) | Số đo hiệu năng và cách đo lại |
| [examples/basic](examples/basic) | Project nhỏ nhất dùng mlt |
| [examples/vscode](examples/vscode) | Bấm vào dòng báo cáo trong VS Code |
| [CHANGELOG.md](CHANGELOG.md) | Các thay đổi |

## Giấy phép

[MIT](LICENSE)
