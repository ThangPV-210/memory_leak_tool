# memory_leak_tool (mlt)

Thư viện C++ dò memory leak cho Windows/MSVC.

Phiên bản hiện tại: 1.0.0, chưa phát hành nên chưa có tag `v1.0.0`. Các thay đổi nằm trong [CHANGELOG.md](CHANGELOG.md).

## mlt làm được gì

- **Báo leak** của `malloc`, `calloc`, `realloc`, `_aligned_malloc`, `new`, và của `HeapAlloc` trên mọi heap, kể cả heap
  tạo bằng `HeapCreate`. Theo dõi cả module build bằng `/MD` lẫn `/MT`, kể cả bản Debug. Báo cáo tự in khi chương trình
  thoát, hoặc lúc gọi `mlt_report()`.
- **Bắt free sai**: double free, free địa chỉ không hợp lệ, free sai kiểu (ví dụ `new[]` với `delete`), và trả khối cho
  heap khác. Chương trình chạy tiếp sau khi báo lỗi. Lỗi của `malloc`, `free`, `new`, `delete` trong module `/MT` thì
  không bắt được. Muốn kiểm cả `new` và `delete` thì link thêm `mlt::new`, xem
  [Phát hiện lỗi new/delete](#phát-hiện-lỗi-newdelete).
- **Chỉ đúng chỗ**: leak và lỗi in kèm `file(dòng)` và call stack khi chương trình có PDB. Click được trong Visual Studio
  và VS Code.

mlt không thấy mọi khối và không bắt được mọi lỗi. Đọc mục hạn chế ngay dưới đây trước khi dùng.

## Hạn chế đã biết ở 1.0.0

Đọc phần này trước khi tin vào báo cáo. Chi tiết về cách mlt hoạt động nằm ở mục [Giới hạn](#giới-hạn).

**Báo cáo có thể sai hoặc thiếu:**

- **Module build bằng `/MT` không có PDB thì báo cáo lẫn khối của CRT.** mlt chỉ phân biệt được khối của chương trình
  với khối của CRT nhờ PDB. Thiếu PDB, các khối chưa chắc vẫn được liệt kê, kèm ghi chú
  `may belong to the C runtime`; còn khối cấp trước khi các constructor global chạy thì chỉ được đếm ở một dòng riêng,
  và leak của global đặt trong `init_seg(compiler)` hay `init_seg(lib)` có thể nằm trong số đó. Hãy giữ PDB của bản
  Release, nhất là trên CI. Bản `/MTd` không bị vậy. Xem [Module build bằng `/MT`](#module-build-bằng-mt-hoặc-mtd).
- **Trong module `/MT` và `/MTd`, double free, invalid free và mismatch `new`/`free` không được báo**, vì
  `malloc`/`free` của module đó không qua mlt, chỉ có `HeapAlloc`/`HeapFree` bên dưới.
- **Module bị nén hoặc bị giấu bảng import (ví dụ UPX) không được theo dõi và không có cảnh báo**, nên báo cáo vẫn có
  thể ra `0 leak groups`.
- **Module dùng CRT dùng chung đời cũ (`msvcrt.dll`, `msvcr120.dll` và các bản `msvcr*.dll` khác) không được theo dõi và
  chưa có cảnh báo**, nên báo cáo vẫn có thể ra `0 leak groups` dù module đó có leak. mlt chỉ hook `ucrtbase.dll` và
  `ucrtbased.dll`, tức là CRT của Visual Studio 2015 trở lên.
- **Chưa theo dõi DLL nạp trong lúc chương trình đang chạy** (`LoadLibrary`, plugin).
  Leak ở đó không được báo. Khối do exe cấp rồi được DLL đó free có thể bị báo leak giả.
- **Chưa thấy `HeapAlloc` và `HeapFree` lấy qua `GetProcAddress`**, chỉ thấy khi gọi qua bảng import. Khối cấp bằng
  `HeapAlloc` thường rồi trả bằng `HeapFree` lấy kiểu đó, hoặc bằng `LocalFree`, bị báo leak giả. `LocalAlloc`,
  `GlobalAlloc` và `VirtualAlloc` không được theo dõi.
- **`_aligned_free` hai lần trên cùng một khối có thể free nhầm khối khác.** Nếu bộ nhớ của khối aligned đã được cấp
  lại cho một khối `malloc` còn sống, mlt không phân biệt được và để CRT free khối đó, giống khi không có mlt.
- **`MLT003` báo thiếu khi chương trình từng có DLL người dùng không được hook** (nạp sau `mlt.dll`, hoặc bị bỏ qua với
  `could not hook`), kể cả khi DLL đó đã được gỡ. DLL đó có thể free khối mà mlt không thấy, nên từ lúc đó mlt chỉ
  còn báo khối aligned bị free bằng hàm thường và ngược lại, và `delete` hoặc `free` trên mảng `new T[n]` có
  destructor; không báo các cặp `new`/`free`, `malloc`/`delete` và `new`/`delete[]` khác, kể cả bản aligned. Double
  free và invalid free vẫn được báo. Khi `MLT003` bị tắt một phần như vậy, mỗi báo cáo có một dòng
  `[mlt] MLT003 is partly off: ...` ở gần đầu, kể cả với `report=msbuild`. DLL người dùng nằm dưới `C:\Windows` và nạp
  sau `mlt.dll`, hoặc process có trên 1024 module, thì mlt không nhận ra DLL chưa được hook, nên các cặp này vẫn được
  báo và có thể là báo giả.
- **`MLT003` và leak vẫn có thể là báo giả khi DLL của Windows được nạp sau `mlt.dll`** (`LoadLibrary`, delay-load) và
  free khối của chương trình. Với DLL của Windows đã nạp sẵn lúc `mlt.dll` khởi động, mlt thấy các lần free đó và gỡ
  bản ghi, nên không báo giả.
- **Báo cáo lúc thoát có thể chỉ là bản tạm khi chương trình có DLL người dùng**, nếu lúc đó thread khác bị giết khi
  đang giữ khóa của CRT hoặc của Windows (đang `setlocale`, nạp hoặc gỡ DLL, in ra `stderr`...) mà destructor của DLL
  chờ khóa đó. Bản tạm có thể liệt kê khối mà DLL sắp trả. Vài đường thoát vẫn mất cả báo cáo, ví dụ
  `ExitProcess` gọi từ DLL nạp sau `mlt.dll`; xem mục [Giới hạn](#giới-hạn). Cách tránh: join mọi thread trước khi thoát.

**Chưa có:**

- Phát hiện ghi tràn khối nhớ và dùng khối nhớ sau khi free. Hãy dùng AddressSanitizer cho hai loại lỗi này.
- Các option `min_bytes`, `exitcode`, `break_on_alloc`, `quiet`: `MLT_OPTIONS` nhận nhưng chưa có tác dụng.
- Các hàm `mlt_set_option`, `mlt_checkpoint`, `mlt_report_since`, `mlt_ignore`, `mlt_enable`, và việc lọc báo giả theo
  module hệ thống.
- Target `mlt::new` trong gói cài đặt cho `find_package`. Muốn kiểm `new`/`delete` thì lấy mlt bằng `FetchContent`.

**Hiệu năng:** một cặp `malloc`/`free` 16 B chậm đi khoảng 7,6 đến 8,5 lần khi mọi lần cấp phát đến từ một chỗ, và
7,8 đến 10,9 lần khi đến từ 256 chỗ. Mốc đặt ra là 6 lần, nên 1.0.0 chưa đạt. Xem [docs/perf.md](docs/perf.md).

## Yêu cầu

- Windows x64
- Visual Studio 2022 (MSVC), kể cả `ml64` (MASM); bộ công cụ C++ của Visual Studio có sẵn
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

find_package(mlt 1.0 REQUIRED)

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

`find_package(mlt 1.0)` nhận mọi bản 1.x và từ chối 2.0 trở lên.

### Cách 2: `FetchContent`

Không cần cài. Giữ nguyên `CMakeLists.txt` và `main.cpp` ở trên, chỉ thay dòng `find_package` bằng:

```cmake
include(FetchContent)
FetchContent_Declare(mlt
  GIT_REPOSITORY https://github.com/ThangPV-210/memory_leak_tool.git
  GIT_TAG develop)
FetchContent_MakeAvailable(mlt)
```

Chưa có tag `v1.0.0`, nên tạm thời dùng nhánh `develop`. Nhánh này còn thay đổi; muốn cố định một bản thì đặt `GIT_TAG`
bằng SHA của một commit.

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

### Lưu ý khi dùng

- Exe thiếu PDB thì báo cáo chỉ có `module+0xOFFSET`, không có `file(line)`. Với exe `/MT`, PDB còn cần để tách khối của
  CRT, xem mục dưới.
- Exe `/MT` link với gói đã cài thì có cảnh báo `LNK4098`; dùng `FetchContent` thì không.

### Module build bằng `/MT` hoặc `/MTd`

Exe `/MT` và DLL `/MT` nạp sẵn cùng exe được theo dõi, không cần đổi gì trong project. CRT nằm trong module đó cũng cấp
khối cho riêng nó, nên báo cáo tách các khối ra:

| Khối | Báo cáo |
|---|---|
| Của chương trình | Liệt kê như thường |
| Chắc chắn của CRT | Không liệt kê, chỉ một dòng tổng |
| Chưa chắc | Liệt kê sau các leak chắc chắn, vẫn là `MLT001`, thêm `; may belong to the C runtime` |
| Cấp trước constructor global của exe, khi không có PDB | Không liệt kê, một dòng tổng riêng |

```
[mlt] active: stack_depth=16, hooked 1 modules
==== mlt: 1 leak groups, 1 blocks, 32 bytes ====
C:\demo\main.cpp(4): warning MLT001: 32 bytes in 1 blocks (32 B each)
    main.cpp(4) main
[mlt] 102 blocks, 17,071 bytes are held by the C runtime; not listed, MLT_OPTIONS=crt_blocks=1 lists them
Summary: 32 bytes leaked; peak about 18.2 KB (usually within 1.0 MB); 104 allocations
```

- Đặt `MLT_OPTIONS=crt_blocks=1` để liệt kê cả hai loại khối bị ẩn. Chúng hiện dưới dạng `note`, nên MSBuild không
  tính là warning.
- **Bản `/MT` (Release) cần PDB đúng với file exe hoặc DLL**, đặt cạnh nó hoặc ở nơi đã link. PDB thiếu, hoặc của lần
  build khác, thì mlt không coi khối nào là chắc chắn của CRT: báo cáo có `MLT005` cho module đó, và chương trình dùng
  nhiều phần của CRT có thể có hàng trăm khối kèm ghi chú. CI chạy bản Release nên giữ PDB. Bản `/MTd` không cần PDB
  cho việc này, vì khối của debug CRT có ghi sẵn chủ của nó.
- Ở bản `/MTd`, leak cấp trong lúc chương trình tắt `_CRTDBG_ALLOC_MEM_DF` vẫn được liệt kê. Khối đã free mà debug CRT còn
  giữ lại vì `_CRTDBG_DELAY_FREE_MEM_DF` thì tính vào phần của CRT, không thành leak.
- Ở bản `/MTd`, chương trình còn thread đang ghi file (`fprintf`, `fflush`) lúc `main` thoát có thể crash và mất báo cáo.
  Chuyện này xảy ra cả khi không có mlt, vì CRT đóng file trong lúc thread đó còn dùng. Hãy join thread trước khi thoát.
- Không có PDB thì global đặt trong `init_seg(compiler)` hoặc `init_seg(lib)` chạy trước mốc mà mlt dùng, nên leak của nó
  nằm trong dòng `come from before the global constructors ran`, không được liệt kê.
- `FILE*` quên `fclose` nằm trong phần của CRT, không thành leak. Ở bản `/MTd`, `_locale_t` quên `_free_locale` cũng vậy.
- `MLT005` chỉ còn in khi module `/MT` không hook được, khi thiếu PDB đúng, hoặc khi báo cáo không có symbol (ví dụ
  chương trình thoát bằng `ExitProcess`). Với `report=msbuild`, đó là một warning của MSBuild, nên nó làm hỏng build chạy
  với `-warnaserror`. Nếu không thể có PDB của DLL bên thứ ba, đặt property `MSBuildWarningsNotAsErrors=MLT005` hoặc
  chạy `msbuild app.proj -warnaserror -nowarn:MLT005`.
- DLL `/MT` nạp trước `mlt.dll` trong bảng import thì chạy destructor sau báo cáo, nên khối nó free lúc đó có thể bị
  liệt kê. Báo cáo có một dòng `... starts before mlt.dll ...` nêu tên DLL. Cách tránh: đặt `mlt::mlt` trước DLL đó trong
  `target_link_libraries`. DLL `/MD` không bị vậy.
- Tách khối của CRT làm bản `/MT` có PDB thoát chậm hơn. Đo từ cuối `main` tới lúc process kết thúc, ở một chương trình
  dùng iostream, locale, regex và thread: 28 ms với `/MT`, 6,5 ms với `/MD`, 3,2 ms với `/MT` không có PDB.
- DLL `/MT` nạp bằng `LoadLibrary` lúc chương trình đang chạy chưa được theo dõi, giống mọi DLL nạp muộn khác.
- Đã thử trên Windows 11; chưa thử trên Windows 10.

Ví dụ có sẵn: [examples/basic](examples/basic) dùng được cả hai cách, [examples/vscode](examples/vscode)
cho phép click vào dòng báo cáo trong VS Code.

## Phát hiện lỗi new/delete

`mlt.dll` luôn bắt double free và invalid free đi qua `free`, `realloc`, `_aligned_free`. Để kiểm cả
`new`/`delete` và bắt mismatch, link thêm `mlt::new` vào exe và từng DLL cần kiểm:

```cmake
target_link_libraries(app PRIVATE mlt::mlt mlt::new)
```

`mlt::new` chỉ có khi lấy mlt bằng `FetchContent`; gói cài cho `find_package` chưa có target này. Nó biên dịch
`src/new/mlt_new.cpp` vào chính target đó để thay mọi biến thể của
`operator new`/`operator delete`. Đừng link nó nếu target đã tự thay các operator này.

File đó được biên dịch bằng cờ của target. `/W4 /WX` thì qua, nhưng `/Wall /WX` (cảnh báo C4820) và tắt exception
kèm `/WX` (cảnh báo C4530) thì không. Khi đó hãy bỏ `/WX` cho target này.

| Mã | Mức | Ý nghĩa | mlt làm gì |
|---|---|---|---|
| `MLT001` | warning | Khối chưa được free | Báo leak |
| `MLT002` | error | Double free: khối đã được free trước đó | Bỏ qua lần free sau |
| `MLT003` | error | Mismatch: free sai kiểu, ví dụ `new[]` với `delete`, `malloc` với `delete`, `new` với `free` | Free đúng kiểu đã cấp. Riêng `realloc` trên khối aligned trả về null và giữ nguyên khối |
| `MLT003` | error | Sai heap (`on a heap that does not own it`): `HeapFree`, `HeapReAlloc` nhận khối của heap khác, hoặc `free`, `realloc`, `_aligned_free`, `delete` nhận khối `HeapAlloc` mà CRT không trả được. Khối nhỏ thường không được báo, xem giới hạn bên dưới | Khi báo thì bỏ qua lời gọi và giữ nguyên khối: `HeapFree` trả về `FALSE` với `ERROR_INVALID_PARAMETER`, `HeapReAlloc` và `realloc` trả về null |
| `MLT004` | error | Invalid free: địa chỉ không phải khối heap còn sống | Bỏ qua |
| `MLT005` | warning | Module có vẻ link CRT tĩnh (`/MT`, `/MTd`) mà không hook được, hoặc không có symbol để tách khối của CRT | Không hook được: vẫn báo leak của các module khác, ghi báo cáo là `incomplete`. Không có symbol: vẫn liệt kê, kèm ghi chú |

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
  là `malloc`/`free`. Từ lúc đó mlt không báo `new` với `free` và `malloc` với `delete` nữa, kể cả ở module đúng
  phiên bản.
- Hai thread free cùng một khối gần như cùng lúc vẫn có thể lọt qua kiểm tra và làm hỏng heap.
- Lỗi sai heap chỉ được báo khi `HeapValidate` cũng nói khối không thuộc heap đó, nên **khối nhỏ thường không được
  báo**. Khi một heap đã cấp khoảng 18 khối cùng cỡ dưới 16 KB, Windows chuyển cỡ đó sang Low Fragmentation Heap
  (LFH). Nếu cả hai heap đều đã chuyển, `HeapValidate` nhận nhầm khối của heap kia. mlt khi đó im lặng và để lời gọi đi
  qua, nên chương trình vẫn có thể hỏng heap và crash như khi không có mlt.
- Ở bản Debug, `HeapFree` khối `malloc` trên heap của process cũng qua được phép kiểm trên, nên mlt im lặng và chương
  trình crash như khi không có mlt. Chiều ngược lại, `free` khối `HeapAlloc` của heap process, thì có lúc được báo
  `MLT003`, có lúc dừng ở assert của debug CRT.
- `HeapReAlloc` bị bỏ qua vì sai heap luôn trả về null với `ERROR_INVALID_PARAMETER`, kể cả khi heap tạo với
  `HEAP_GENERATE_EXCEPTIONS`. Chương trình dùng cờ này thường không kiểm null.
- `HeapFree` một địa chỉ mlt không theo dõi, kể cả `HeapFree` hai lần, không bị báo lỗi và đi thẳng tới Windows.

## Hiệu năng

Số đo và cách đo lại bằng `bench_alloc` nằm trong [docs/perf.md](docs/perf.md).

## Giới hạn

- `HeapAlloc`, `HeapReAlloc`, `HeapFree` và `HeapDestroy` được theo dõi trên mọi heap, trừ heap riêng của mlt.
  `HeapDestroy` bỏ mọi khối của heap đó khỏi báo cáo. `HeapReAlloc` một khối mlt chưa theo dõi thì khối mới cũng không
  được theo dõi, vì chủ của nó có thể trả nó ở chỗ mlt không thấy.
- `HeapDestroy` chậm theo tổng số khối đang sống trong cả chương trình, vì mlt phải duyệt hết chúng: bản Release
  mất khoảng 1 ms khi có 100.000 khối và 10 đến 16 ms khi có 1.000.000 khối; không có mlt thì dưới 0,01 ms.
  Các lời gọi `HeapDestroy` cũng phải chờ nhau. Chương trình tạo và huỷ heap cho từng việc nhỏ sẽ chậm đi rõ.
- `HeapAlloc` gọi từ một CRT (DLL có export `_initterm`) hoặc từ DLL của Windows (khi `hook_system_modules=1`) không
  được theo dõi: đó là khối nội bộ của chúng, hoặc khối của `malloc` đã được ghi rồi.
- `malloc` của module link CRT tĩnh (`/MT`, `/MTd`) được thấy qua `HeapAlloc` trong bảng import của chính module đó. Khối
  của module `/MD` trả ở đó không bị báo leak giả. Riêng ở `/MTd`, khối của `mlt::new` bị trả nhầm bằng
  `free` vẫn bị liệt kê là leak.
- Số `peak about ...` ở dòng `Summary` là số gần đúng, thường sai dưới 1 MB: mỗi thread gom thay đổi
  rồi mới cộng vào tổng chung, để các thread không tranh nhau một biến đếm. Khi có hơn 16 thread, sai số có thể
  vượt 1 MB trong ca rất hiếm: tải thật đo được nhiều nhất 0,66 MB, còn 40 thread xếp thứ tự bằng tay thì được
  1,19 MB. Chương trình một thread có peak chính xác. Số khối và số byte leak luôn chính xác.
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
- Nếu `FreeLibrary` gỡ DLL cuối cùng đang được chờ đúng lúc thread khác đang trong `mlt_report()`, báo cáo lúc
  thoát bị hoãn tới khi process kết thúc. Khi đó DLL đã được gỡ, nên khối cấp trong destructor của nó chỉ có địa
  chỉ trần, không có tên DLL.
- Chỉ chờ DLL dùng phần khởi động DLL của CRT (có import `_initterm`). DLL có phần đó nhưng đặt
  entry point riêng không gọi nó sẽ chặn báo cáo lúc thoát, chỉ còn dòng `exit report waits`.
- Có DLL người dùng mà còn thread chạy lúc thoát: mlt giữ các thread khác ở cửa hook (tối đa 2 giây)
  và chờ tối đa 1 giây cho các lời gọi CRT đang dở xong, để `ExitProcess` không giết thread đang giữ
  lock của CRT hay của mlt. Thread đang giữ loader lock (đang kết thúc, đang nạp hoặc gỡ DLL) được đi
  qua, vì `ExitProcess` cũng cần lock đó. Nếu code thoát phải chờ một thread đang bị giữ, process
  thoát chậm thêm tối đa 2 giây.
- Vẫn có lock của mlt bị thread đã chết giữ, hoặc với debug CRT (`/MDd`) hết 1 giây mà còn thread kẹt
  trong CRT, thì báo cáo được thay bằng ảnh chụp lấy trước khi destructor của DLL chạy, có dòng
  `printing a snapshot ...` ở đầu. Ảnh chụp liệt kê cả khối mà destructor của DLL hoặc thread khác
  free sau đó, và bị cắt ở 1 MiB. Không có debug CRT thì hết 1 giây vẫn in báo cáo muộn như thường.
- DLL nằm dưới `C:\Windows` chỉ được gỡ hoặc cập nhật bản ghi khi nó free hay realloc khối của chương trình. Khối do nó
  tự cấp và lỗi free của nó không được báo, và nó không tính vào `hooked N modules`. mlt thấy `free`, `realloc`,
  `_recalloc`, `_expand`, `_aligned_free`, `_aligned_realloc`, `_free_dbg`, `_realloc_dbg`, `HeapFree`, `HeapReAlloc` và
  `HeapDestroy` của nó; không thấy các hàm hiếm hơn như `_aligned_recalloc` và `_aligned_offset_realloc`.
- Cửa chặn không giữ thread đang ở trong DLL của Windows hoặc trong module `/MT`, vì thread đó có thể cầm khoá mà
  process cần để thoát (CRT tĩnh gọi `HeapFree` khi đang cầm khoá locale chẳng hạn). Sau khi cửa đóng, khối do module
  `/MT` cấp thêm không được ghi nhận, và mỗi lần thread đó free, realloc hoặc huỷ heap được ghi vào một bảng 65.536 ô,
  không khoá và không chờ. mlt làm theo bảng này trước khi ghi hay gỡ bản ghi khác và trước khi in báo cáo, nên khối đã
  free không thành leak giả. Khối cấp thêm rồi free ngay trong lúc thoát không tốn ô.
  Mỗi ô chỉ dùng một lần và tốn 64 byte RAM khi được ghi tới, nhưng cả 4 MiB của bảng được tính vào bộ nhớ đã cam kết
  (commit) của chương trình ngay từ lúc khởi động. Bảng đầy thì báo cáo có dòng `[mlt] other threads freed more
  than 65,536 blocks ...`: vài leak trong đó có thể là giả, và `MLT003` bị tắt một phần như khi có DLL chưa được hook.
  Nếu một thread bị treo (`SuspendThread`) đúng lúc nó đang giữ khóa của bảng này, thread đang thoát chờ tối đa 1 giây rồi
  chạy tiếp mà không làm theo bảng nữa; báo cáo khi đó có dòng `[mlt] a stopped thread held an mlt lock ...`.
- Thread chết ngay trong lời gọi CRT đã hook (`ExitThread` trong new handler, `TerminateThread`) vẫn bị
  tính là đang dở, nên lúc thoát mlt chờ đủ 1 giây.
- Cửa chặn đó không phủ module không được hook (module hệ thống, DLL nạp sau `mlt.dll`, module bị bỏ
  qua với `could not hook`), cũng không phủ phần CRT hoặc Windows tự khóa bên trong (`setlocale`, `fopen`,
  `LoadLibrary`, in ra `stderr`...). Thread bị giết ở những chỗ đó để lại một lock không ai trả; destructor
  của DLL chờ lock đó thì Windows kết thúc process ngay. Khi đó mlt in bản tạm, bắt đầu bằng dòng
  `[mlt] provisional exit report ...`: nó chụp trước khi destructor của DLL chạy nên có thể liệt kê khối mà
  DLL sắp trả, và bị cắt ở 1 MiB. Mỗi lần thoát chỉ có một báo cáo, thường hoặc tạm. Windows kết thúc
  process đúng lúc mlt đang in thì phần đã in được giữ, theo sau là dòng `... the report above is not
  complete`. Muốn luôn có báo cáo đầy đủ, hãy join mọi thread trước khi thoát.
- Để in được bản tạm, mlt sửa vài byte mã của hàm `NtTerminateProcess` (ntdll) trong bộ nhớ của chính
  chương trình. Việc này chỉ làm khi chương trình bắt đầu thoát, và không ghi gì ra file hệ thống. Phần mềm
  diệt virus có thể cảnh báo hoặc chặn việc sửa đó. Bị chặn (kể cả khi process bật ACG), hoặc mã của hàm
  khác mẫu đã biết, thì mlt không sửa, in một dòng `... the exit report can be lost`, và báo cáo có thể mất
  trong trường hợp trên.
- Vẫn có thể mất báo cáo khi có lock không ai trả, nếu process kết thúc bằng đường mlt không thấy: `ExitProcess`
  gọi từ DLL nạp sau `mlt.dll` hoặc qua con trỏ lấy bằng `GetProcAddress`, và `RtlExitUserProcess` gọi thẳng.
  `exit`, `_exit` và `quick_exit` gọi theo hai kiểu đó vẫn có bản tạm, vì chính CRT gọi `ExitProcess` qua ô import mà
  mlt đã hook; trừ khi CRT đó được nạp sau `mlt.dll` hoặc nằm trong chính module gọi (`/MT`).
- Thoát bằng `ExitProcess`, `_exit`, `_Exit`, `quick_exit` lâu gần gấp đôi khi có rất nhiều stack, vì mlt chụp
  bản tạm trước rồi mới tạo báo cáo thường. Đo trước và sau: 0 stack 0,7 và 1,6 ms (Release), 0,8 và 1,8 ms
  (Debug); 100.000 stack 13,3 và 25,6 ms (Release), 50,0 và 98,1 ms (Debug). `return` và `exit` không chậm thêm.
- Exe link mlt khởi động chậm thêm vài ms tuỳ máy (đo được 1,3 đến 2,2 ms, và 3,5 đến 5,2 ms trên nhân tiết kiệm
  điện): mlt nạp trước vài DLL hệ thống mà `dbghelp.dll` cần, vì nạp lúc thoát có thể treo khi một thread đang giữ
  lock locale của CRT. Exe nạp trễ `mlt.dll` (`/DELAYLOAD`) không có bước này nên vẫn có thể treo trong ca đó.
- Báo cáo lúc thoát nạp ký hiệu ngay trước khi gọi `exit` thật, vì nạp muộn hơn có thể treo với thread đang nạp
  hoặc gỡ DLL. Báo cáo (cả ảnh chụp và bản tạm) chỉ có `module+0xOFFSET`, kèm một dòng nói vì sao, khi:
  - handler thoát chạy mà không có lời gọi `exit` nào qua hook của mlt: `exit` gọi từ DLL nạp sau `mlt.dll`,
    hoặc chương trình gọi `_cexit`;
  - `exit` được gọi từ trong một handler thoát đang chạy, kể cả handler của `at_quick_exit` hay của bảng
    `_onexit_table_t` mà chương trình tự chạy;
  - `exit` được gọi từ `DllMain` trong lúc thread khác đang `mlt_report()`.
- Khi `exit` đầu tiên không qua hook, mà một handler `atexit` lại gọi `exit` trong lúc thread khác đang gỡ DLL, thì
  CRT tự treo sau báo cáo, dù có mlt hay không; gọi từ destructor của biến `thread_local` thì treo trước khi có
  báo cáo. Nếu lời gọi `exit` thứ hai nằm quá sâu trong stack (đã thử: 60 khung thì nhận ra, 300 khung thì không),
  mlt không nhận ra ca này, nên có thể treo trước khi in và không có báo cáo.
- Chương trình không leak thoát chậm hơn, vì mlt luôn nạp PDB của exe trước khi thoát, để khối cấp trong destructor
  global vẫn có `file(dòng)`. Đo cả chương trình ở Release: exe nhỏ 15,6 lên 21,0 ms, exe có PDB 22 MB 17,4 lên
  46,5 ms. Khi có leak thì không chậm thêm.
- Khi thread khác nạp hoặc gỡ DLL đúng lúc mlt liệt kê module, Windows có thể báo lỗi. mlt thử 20 lần; vẫn lỗi thì
  in dòng `[mlt] DbgHelp could not list the loaded modules ...`, và báo cáo đó có thể thiếu `file(dòng)`.
- Khối cấp sau khi `exit` bắt đầu, trong DLL mà trước đó chưa có khối nào còn sống hay lỗi nào, chỉ có
  `module+0xOFFSET` vì PDB của DLL đó chưa được nạp.
- Exe không có object thoát của `mlt_lifetime`, hoặc thoát bằng `ExitProcess`, `_exit`, `quick_exit`,
  thì không có cửa chặn, và ảnh chụp không có symbol. Ngay trước khi process kết thúc, mlt chỉ cho các lần free đang dở
  trong DLL của Windows tối đa 1 giây để xong, rồi ghi những lần sau vào bảng nói trên. Một thread bị treo
  (`SuspendThread`) đang giữ lock của mlt làm lần thoát đó chậm thêm tối đa khoảng 1 giây (exe không có object thoát:
  2 giây, nếu thread đó đang ở trong hook của DLL Windows), và chỉ còn dòng `[mlt] exit report skipped: ...`.
- Ba trường hợp hiếm khi thoát theo các đường vừa nêu, suy ra từ đọc code, chưa dựng lại được:
  - chụp bản tạm lâu hơn 1 giây vì có rất nhiều stack thì vẫn có thể chỉ có ảnh chụp;
  - `quick_exit` với handler chạy lâu có thể làm đầy bảng 65.536 ô, và báo cáo có dòng báo điều đó;
  - hai thread cùng gọi `ExitProcess` thì thread gọi sau có thể đi tiếp khi chưa có bản tạm.
- DLL nạp sau `mlt.dll` chưa được hook. Khối do exe cấp rồi giao cho DLL đó free trong destructor
  vẫn bị báo leak giả.
- Code mà CRT gọi ngược từ bên trong `malloc`/`free` thật không được track: new handler khi
  `_set_new_mode(1)`, hook của debug CRT (`_CrtSetAllocHook`, `_CrtSetReportHook`). Khối cấp trong
  đó không bị báo leak. Khối đã track mà free trong đó được gỡ bản ghi, nhưng lần free đó không được kiểm lỗi.
  Callback đó gọi `exit` thì vẫn ổn, vì `exit` cũng được hook.
- Module không hook trọn được (vượt giới hạn 1024 slot, hoặc ghi IAT lỗi, ví dụ trang IAT có quyền
  execute khi process bật ACG) bị bỏ cả module và in `[mlt] could not hook <path>`. Leak của module
  đó không được báo, còn khối đã track mà nó free có thể bị báo leak giả, và `MLT003` bị tắt một phần. DLL của Windows
  ghi IAT lỗi cũng vậy. Dòng này cũng ra cửa sổ Debug,
  trừ khi đặt `debugger_output=0`.
- `MLT005` dựa vào tên hàm trong bảng import: phần khởi động của CRT tĩnh cần `GetACP`, `GetOEMCP`,
  `GetCPInfo`, `IsValidCodePage`, còn của CRT dùng chung cần `_initterm`. Đây là suy đoán nên câu cảnh báo
  viết `appears to`. mlt chỉ xét module người dùng đã nạp trước `mlt.dll`, kể cả DLL bên thứ ba. Module bị nén hoặc bị
  giấu bảng import (ví dụ UPX) không nhận ra được, nên vẫn có thể báo `0 leak groups`.
- Khối chỉ được coi là chắc chắn của CRT khi PDB cho thấy nó do một hàm CRT đã biết là giữ khối đó cấp, và không mất khung
  hàm nào ở giữa. Hàm CRT lạ, hoặc hàm của chương trình bị trình biên dịch đổi lời gọi cuối thành lệnh nhảy, thì khối
  thành "chưa chắc" chứ không bị ẩn.

## Lưu ý

Nếu Smart App Control chặn `mlt_unit_tests.exe`, build lại hoặc tạm tắt Smart App Control.
