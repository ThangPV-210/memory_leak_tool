# Hạn chế và hành vi chi tiết

Trang này dành cho bản 0.0.3 Beta. Phần tóm tắt nằm ở [README](../README.md#hạn-chế).

- [Báo cáo có thể sai hoặc thiếu](#báo-cáo-có-thể-sai-hoặc-thiếu)
- [Chưa có](#chưa-có)
- [Module build bằng `/MT` hoặc `/MTd`](#module-build-bằng-mt-hoặc-mtd)
- [Kiểm lỗi free, new và delete](#kiểm-lỗi-free-new-và-delete)
- [DLL nạp trong lúc chạy](#dll-nạp-trong-lúc-chạy)
- [Theo dõi khi đang chạy](#theo-dõi-khi-đang-chạy)
- [Theo dõi, báo cáo và lúc thoát](#theo-dõi-báo-cáo-và-lúc-thoát)

## Báo cáo có thể sai hoặc thiếu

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
- **Khối cấp bằng `HeapAlloc` rồi trả bằng `LocalFree` bị báo leak giả.** `LocalAlloc`, `GlobalAlloc` và `VirtualAlloc` không
  được theo dõi.
- **Hàm lấy bằng `LdrGetProcedureAddress`, hoặc lấy bằng `GetProcAddress` trước khi `mlt.dll` nạp, không được theo dõi.** Khối
  trả qua hàm như vậy bị báo leak giả.
- **Vài hàm của CRT dùng chung (`/MD`, `/MDd`) tự cấp khối mà mlt chưa hook.** Leak của chúng không được báo; free các
  khối đó thì vẫn chạy như thường và không bị báo lỗi:
  - `_fullpath`, `_getcwd`, `_getdcwd`, `_tempnam`, các bản `_w` của chúng (`_wfullpath`...) và các bản `_dbg`;
  - `_create_locale`, `_wcreate_locale`, `_get_current_locale`;
  - các hàm nội bộ `_malloc_base`, `_calloc_base`, `_realloc_base`, `_free_base`. Khối cấp bằng `malloc` mà trả bằng
    `_free_base` hoặc `_realloc_base` còn bị báo leak giả.

  mlt hook `malloc`, `calloc`, `realloc`, `_recalloc`, `_expand`, `_strdup`, `_wcsdup`, `_mbsdup`, `_dupenv_s`,
  `_wdupenv_s`, `_aligned_malloc`, `_aligned_realloc`, `_aligned_recalloc`, `_aligned_offset_malloc`,
  `_aligned_offset_realloc`, `_aligned_offset_recalloc`, các hàm free tương ứng, và bản `_dbg` của tất cả các hàm này.
- **Báo cáo in ra đúng lúc một thread khác đang đổi cỡ khối có thể thiếu khối đó**: mlt gỡ bản ghi trước khi gọi hàm
  thật và chỉ ghi lại sau khi hàm trả về. Điều này đúng với `realloc`, `_recalloc`, các hàm `_aligned_*` đổi cỡ và
  `HeapReAlloc`. Báo cáo lúc thoát của chương trình không có DLL người dùng không bị: mlt chờ các lời gọi đó xong, tối đa
  1 giây, rồi mới đọc danh sách khối, kể cả khi DLL dưới `C:\Windows` là bên đổi cỡ.
  `_expand` cũng không bị, vì khối không đổi địa chỉ. Các báo cáo sau vẫn có thể thiếu khối:
  - `mlt_report()` gọi giữa chừng;
  - báo cáo lúc thoát khi chương trình thoát bằng `ExitProcess`, `_exit`, `quick_exit`, khi exe không có object thoát, và
    khi báo cáo không có ký hiệu vì một trong các lý do ở mục
    [Theo dõi, báo cáo và lúc thoát](#theo-dõi-báo-cáo-và-lúc-thoát);
  - báo cáo lúc thoát khi exe `/MT` có DLL người dùng và một thread đang gọi `_aligned_realloc`. CRT tĩnh cấp khối mới rồi
    free khối cũ, mà khối cấp sau khi cửa chặn đóng thì không được ghi. Khi gọi liên tục trên một khối, 7 trên 60 lượt
    thoát (Release) và 60 trên 60 lượt (Debug) thiếu khối đó. Báo cáo thiếu khối như vậy có dòng
    `[mlt] about N blocks that other threads allocated while the process was exiting are not listed`.

  Để báo cáo đủ, hãy dừng hoặc join các thread còn cấp phát trước khi gọi `mlt_report()` và trước khi thoát.
- **`_aligned_realloc` trong module `/MT` có thể hiện thành hai khối** nếu báo cáo in ra đúng lúc một thread đang gọi nó: khối
  mới đã cấp mà khối cũ chưa free, nên lúc đó cả hai đều đang sống.
- **DLL ngoài `C:\Windows` gọi các tên `_o_*` của CRT (`_o_malloc`, `_o_free`...) được theo dõi như DLL gọi `malloc` và
  `free`.** Đây là các hàm bọc của `ucrtbase.dll` mà hầu hết DLL của Windows dùng. Vài DLL của Microsoft đi kèm chương trình
  cũng dùng, ví dụ Windows App SDK, nên leak của chúng có thể có trong báo cáo. mlt không hook `_o__malloc_base`,
  `_o__calloc_base`, `_o__realloc_base` và `_o__free_base` của CRT Debug (`ucrtbased.dll`).
- **Bản Debug: khối cấp với kiểu `_CRT_BLOCK` không được báo leak**, ví dụ `_malloc_dbg(n, _CRT_BLOCK, ...)`. STL dùng kiểu
  này cho dữ liệu locale (cả `std::locale::facet` của chương trình), và `_CrtDumpMemoryLeaks` cũng bỏ qua nó.
- **`_aligned_free` hai lần trên cùng một khối vẫn có thể free nhầm khối khác** trong các ca dưới đây, giống khi không có mlt.
  Các ca còn lại được báo `MLT002`, kể cả khi bộ nhớ đã được cấp lại cho một khối `malloc`, `new` hoặc aligned khác.
  - Khối mới nằm đúng địa chỉ cũ: lời gọi thứ hai giống hệt một lời gọi đúng.
  - Module link CRT tĩnh (`/MT`) gọi `_aligned_free`: CRT đó tự tìm khối gốc rồi gọi `HeapFree`, nên mlt chỉ thấy khối
    gốc, lúc này thuộc về khối mới.
  - Bộ nhớ đã được cấp lại bằng `HeapAlloc`, kể cả `malloc` của module `/MT`: mlt không phân biệt được với khối aligned
    hợp lệ của module `/MT`.
  - Khối mới đến từ `_aligned_offset_malloc` với offset khác 0.
  - mlt không còn nhớ lần free đầu, vì sau đó chương trình đã free nhiều khối khác.
  - Chương trình từng có DLL người dùng mà mlt không theo dõi, xem mục `MLT003` bên dưới.
- **Hàm `_aligned_*` nhận một địa chỉ nằm giữa khối `malloc` còn sống có thể làm hỏng heap mà mlt không báo.** Bộ nhớ
  mới cấp mà chương trình chưa ghi có thể còn header của một khối aligned đã free. Nếu header đó nằm ngay dưới địa chỉ
  được truyền vào, mlt tưởng đó là khối aligned hợp lệ và để CRT xử lý, giống khi không có mlt. Khi đo bằng một test gọi
  `_aligned_offset_realloc` vào giữa một khối `malloc(105)` chưa ghi (bản Release), 358 trong 1500 lượt chạy bị đỏ, trong
  đó 357 lượt dừng với mã `0xc0000374`. Khi khối được xóa về 0 trước, lời gọi luôn bị báo `MLT004`.
- **`MLT003` báo thiếu khi chương trình từng có DLL người dùng mà mlt không theo dõi** (DLL nạp khi danh sách module đã
  đầy, hoặc DLL bị bỏ qua với `could not hook`), kể cả khi DLL đó đã được gỡ. DLL đó có thể free khối mà mlt không thấy,
  nên từ lúc đó mlt chỉ còn báo khối aligned bị free bằng hàm thường và ngược lại, và `delete` hoặc `free` trên mảng `new
  T[n]` có destructor; không báo các cặp `new`/`free`, `malloc`/`delete` và `new`/`delete[]` khác, kể cả bản aligned.
  Double free và invalid free vẫn được báo. Khi `MLT003` bị tắt một phần như vậy, mỗi báo cáo có một dòng `[mlt] MLT003 is
  partly off: ...` ở gần đầu, kể cả với `report=msbuild`, và dòng `==== mlt` có chữ `(incomplete)`.
- **Báo cáo lúc thoát có thể chỉ là bản tạm khi chương trình có DLL người dùng**, nếu lúc đó thread khác bị giết khi
  đang giữ khóa của CRT hoặc của Windows (đang `setlocale`, nạp hoặc gỡ DLL, in ra `stderr`...) mà destructor của DLL
  chờ khóa đó. Bản tạm có thể liệt kê khối mà DLL sắp trả. Vài đường thoát vẫn mất cả báo cáo, ví dụ
  `RtlExitUserProcess` gọi thẳng; xem mục
  [Theo dõi, báo cáo và lúc thoát](#theo-dõi-báo-cáo-và-lúc-thoát). Cách tránh: join mọi thread trước khi thoát.
- **`min_bytes` có thể che một leak nhỏ nhưng lặp lại chậm.** Ngưỡng tính trên tổng số byte của cả nhóm trong lần chạy đó,
  nên leak như vậy chỉ hiện ra khi chương trình chạy đủ lâu. Mỗi báo cáo, kể cả với `report=msbuild`, có dòng
  `... N more leak groups (X blocks, Y bytes) below min_bytes not shown` khi có nhóm bị ẩn. Ngưỡng không áp dụng cho lỗi free
  (`MLT002` đến `MLT004`) và các dòng `note` của `crt_blocks=1`. Số khối ghi ở `MLT007` tính cả khối bị ẩn.

## Chưa có

- Phát hiện ghi tràn khối nhớ và dùng khối nhớ sau khi free. Hãy dùng AddressSanitizer cho hai loại lỗi này.
- Các option `exitcode`, `break_on_alloc`, `quiet`: `MLT_OPTIONS` nhận nhưng chưa có tác dụng.
- Các hàm `mlt_set_option`, `mlt_checkpoint`, `mlt_report_since`, `mlt_ignore`, `mlt_enable`, và việc lọc báo giả theo
  module hệ thống.
- Target `mlt::new` trong gói cài đặt cho `find_package`. Muốn kiểm `new`/`delete` thì lấy mlt bằng `FetchContent`.

## Module build bằng `/MT` hoặc `/MTd`

Exe `/MT` và DLL `/MT`, nạp sẵn hay nạp trong lúc chạy, đều được theo dõi, không cần đổi gì trong project. CRT nằm trong
module đó cũng cấp khối cho riêng nó, nên báo cáo tách các khối ra:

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
  build khác, thì mlt không coi khối nào là chắc chắn của CRT: báo cáo có `MLT007` cho module đó, và chương trình dùng
  nhiều phần của CRT có thể có hàng trăm khối kèm ghi chú. CI chạy bản Release nên giữ PDB. Bản `/MTd` không cần PDB
  cho việc này, vì khối của debug CRT có ghi sẵn chủ của nó.
- Ở bản `/MTd`, leak cấp trong lúc chương trình tắt `_CRTDBG_ALLOC_MEM_DF` vẫn được liệt kê. Khối đã free mà debug CRT còn
  giữ lại vì `_CRTDBG_DELAY_FREE_MEM_DF` thì tính vào phần của CRT, không thành leak.
- Exe `/MT` hoặc `/MTd` còn thread đang ghi file (`fprintf`, `fflush`, `_write`) lúc `main` thoát hay crash (`0xc0000005`) và mất báo
  cáo, cả khi không có mlt: CRT đóng và trả `FILE` trong lúc thread đó còn dùng. Đo bản Release khi process cha tắt hộp báo
  lỗi: 47 trên 60 lượt thoát bị crash, tắt mlt thì 54 trên 60. Exe `/MTd` có thread gọi `_write` liên tục lúc thoát: lỗi
  173 trên 180 lượt khi có mlt, 169 trên 180 khi không có. Hãy join thread trước khi thoát.
- Lúc thoát, debug CRT của exe `/MTd` bỏ heap và xóa các khóa của nó khi thread khác có thể còn `malloc`, `free`, nên
  chương trình crash (`0xc0000005`), cả khi không có mlt. Từ lúc CRT của exe bắt đầu đóng, mlt dùng heap của process thay
  cho handle heap đã bị xóa, và không cho xóa các khóa còn lại (CRT đã xóa khóa của phần ghi file cấp thấp, tức lowio,
  trước khi gọi `FlsFree`). Đo bản Debug của test `static_crt_end_busy`, số lượt thoát bị
  crash:

  | Hộp báo lỗi của Windows | Trước khi sửa | Bản này |
  |---|---:|---:|
  | Bật | 92/400 | 0/400 |
  | Tắt (process cha đặt `SEM_NOGPFAULTERRORBOX`) | 587/700 | 0/700 |

  Mới kiểm với ucrt của Windows SDK 10.0.26100.0. CRT cũ hơn có thể gọi `FlsFree` theo đường mlt không thấy, khi đó
  chương trình vẫn crash như trước.
- mlt nhận ra CRT đang đóng qua lời gọi `FlsFree` trong exe CRT tĩnh. Nếu code của exe, kể cả thư viện link tĩnh vào exe, tự
  gọi `FlsFree` thì từ đó, trong exe và mọi DLL `/MT`, `/MTd`: hàm heap nhận heap `NULL` chạy được thay vì crash, và
  `DeleteCriticalSection` không làm gì. Application Verifier có thể báo các khóa đó chưa được xóa. DLL gọi `FlsFree` thì
  không sao.
- `_heapmin`, `_heapwalk` và `_expand` của CRT tĩnh không được thay heap như trên, nên thread gọi chúng đúng lúc exe `/MTd`
  thoát vẫn có thể crash.
- Không có PDB thì global đặt trong `init_seg(compiler)` hoặc `init_seg(lib)` chạy trước mốc mà mlt dùng, nên leak của nó
  nằm trong dòng `come from before the global constructors ran`, không được liệt kê.
- `FILE*` quên `fclose` nằm trong phần của CRT, không thành leak. Ở bản `/MTd`, `_locale_t` quên `_free_locale` cũng vậy.
- `MLT005` chỉ in khi module `/MT` không hook được, nên báo cáo thiếu leak của nó. Đừng tắt mã này. Dòng `Summary` đếm
  riêng các module này (`incomplete: N modules not tracked`), còn `(incomplete)` ở dòng `==== mlt` có với mọi lý do.
- `MLT007` in khi mlt không tách được khối của CRT trong module `/MT`: thiếu PDB đúng, DLL `/MT` (Release) đã được gỡ hoặc vừa
  nạp lúc mlt đang đọc ký hiệu, hay báo cáo không có ký hiệu (ví dụ chương trình thoát bằng `ExitProcess`). Với
  `report=msbuild`, đó là một warning của MSBuild, nên nó làm hỏng build chạy với `-warnaserror`. Nếu không thể có PDB của
  DLL bên thứ ba, đặt property `MSBuildWarningsNotAsErrors=MLT007` hoặc chạy
  `msbuild app.proj -warnaserror -nowarn:MLT007`.
- DLL `/MT` nạp trước `mlt.dll` trong bảng import thì chạy destructor sau báo cáo, nên khối nó free lúc đó có thể bị
  liệt kê. Báo cáo có một dòng `... starts before mlt.dll ...` nêu tên DLL. Cách tránh: đặt `mlt::mlt` trước DLL đó trong
  `target_link_libraries`. DLL `/MD` không bị vậy.
- Tách khối của CRT làm bản `/MT` có PDB thoát chậm hơn. Đo từ cuối `main` tới lúc process kết thúc, ở một chương trình
  dùng iostream, locale, regex và thread: 28 ms với `/MT`, 6,5 ms với `/MD`, 3,2 ms với `/MT` không có PDB.
- Báo cáo đọc PDB của từng DLL `/MT` có leak hoặc còn giữ khối của CRT, và PDB đó thường nặng vài MB. Đo với 500 DLL `/MT` nạp
  trong lúc chạy, mỗi DLL kèm PDB 6 MB: báo cáo đầu tiên mất khoảng 12 giây; không có PDB thì 0,2 giây, còn 500 DLL `/MD` có
  PDB là 0,13 giây.
- DLL `/MT` (Release) đã được gỡ thì mlt không còn đọc được code của nó để biết khối là của ai, dù có PDB. Khối nó để lại vẫn
  được liệt kê, kèm `; may belong to the C runtime`, và `MLT007` nêu tên DLL. Bản `/MTd` không bị vậy.
- Đã thử trên Windows 11; chưa thử trên Windows 10.

## Kiểm lỗi free, new và delete

| Mã | Mức | Ý nghĩa | mlt làm gì |
|---|---|---|---|
| `MLT001` | warning | Khối chưa được free | Báo leak |
| `MLT002` | error | Double free: khối đã được free trước đó | Bỏ qua lần free sau |
| `MLT003` | error | Mismatch: free sai kiểu, ví dụ `new[]` với `delete`, `malloc` với `delete`, `new` với `free` | Free đúng kiểu đã cấp. Riêng `realloc` trên khối aligned trả về null và giữ nguyên khối |
| `MLT003` | error | Sai heap (`on a heap that does not own it`): `HeapFree`, `HeapReAlloc` nhận khối của heap khác, hoặc `free`, `realloc`, `_aligned_free`, `delete` nhận khối `HeapAlloc` mà CRT không trả được. Khối nhỏ thường không được báo, xem giới hạn bên dưới | Khi báo thì bỏ qua lời gọi và giữ nguyên khối: `HeapFree` trả về `FALSE` với `ERROR_INVALID_PARAMETER`, `HeapReAlloc` và `realloc` trả về null |
| `MLT004` | error | Invalid free: địa chỉ không phải khối heap còn sống | Bỏ qua |
| `MLT005` | warning | Module có vẻ link CRT tĩnh (`/MT`, `/MTd`) mà không hook được | Vẫn báo leak của các module khác, ghi báo cáo là `incomplete` |
| `MLT007` | warning | Module có vẻ link CRT tĩnh (`/MT`, `/MTd`) mà không có ký hiệu để tách khối của CRT | Vẫn liệt kê, kèm ghi chú |

`MLT006` là của `mlt_watch`, xem [Theo dõi khi đang chạy](#theo-dõi-khi-đang-chạy).

Dòng in ngay không có chữ `error`, để MSBuild chỉ đếm dòng trong báo cáo.
Lỗi cùng loại từ cùng call stack chỉ in dòng ngay một lần; báo cáo ghi số lần lặp. Tối đa 256 lỗi khác
nhau được liệt kê, các lỗi sau đó chỉ được đếm.

`mlt::new` biên dịch `src/new/mlt_new.cpp` bằng cờ của target. `/W4 /WX` thì qua, nhưng `/Wall /WX` (cảnh báo C4820) và
tắt exception kèm `/WX` (cảnh báo C4530) thì không. Khi đó hãy bỏ `/WX` cho target này.

Giới hạn:

- Không báo mismatch ở ranh giới với DLL không link `mlt::new`: `new`/`delete` của DLL đó nhìn giống
  `malloc`/`free`. Mismatch `malloc` với `delete` cần call stack, nên không báo khi `stack_depth=0`.
- Bản Debug: khối từ `_malloc_dbg`, tức cả `malloc` khi bật `_CRTDBG_MAP_ALLOC`, không bị báo mismatch với `delete` hay
  `delete[]`. `new(_NORMAL_BLOCK, __FILE__, __LINE__)` cũng gọi hàm này, nên mlt không biết khối đến từ `malloc` hay `new`.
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

## DLL nạp trong lúc chạy

- DLL `/MD` hay `/MT` nạp trong lúc chương trình chạy (`LoadLibrary`, plugin, delay-load) được hook trước khi bất kỳ dòng
  code nào của nó chạy, kể cả constructor của biến global và `DllMain`. `GetProcAddress` trả về hook của mlt khi được hỏi
  một hàm mlt theo dõi, hoặc `exit`, `_exit`, `_Exit`, `quick_exit`. `hooked N modules` đếm mọi module từng được hook, kể
  cả DLL đã gỡ.
- **Con trỏ tới hàm mlt theo dõi mà `GetProcAddress` trả về chỉ dùng được trong chính process đó**, vì nó trỏ vào `mlt.dll`.
  Đưa con trỏ `HeapFree` như vậy cho `CreateRemoteThread` để chạy ở process khác thì process kia crash. Riêng
  `ExitProcess` luôn là hàm gốc, vì nhiều chương trình dùng cách này để kết thúc process khác.
- DLL có bảng delay-load hỏng (trỏ ra ngoài ảnh của DLL) vẫn được theo dõi, trừ các lời gọi qua bảng đó.
- mlt vá DLL trong callback của `LdrRegisterDllNotification`, lúc import của DLL đã gắn xong. Tài liệu của Microsoft không
  hứa thứ tự này; đã thử trên Windows 11 bản 26200, chưa thử trên Windows 10. Gặp import chưa gắn thì mlt in
  `could not hook` thay vì im lặng bỏ qua, trừ hàm import theo số thứ tự.
- **mlt giữ tối đa 16.384 module, tính cả DLL đã gỡ.** Danh sách này chỉ dài ra: DLL đã gỡ vẫn giữ một ô để leak của nó còn có
  tên. Nạp lại đúng DLL cũ ở đúng địa chỉ cũ thì dùng lại ô cũ, nên một plugin nạp đi nạp lại hàng nghìn lần chỉ tốn vài ô (đo:
  3.000 lần nạp cho 6 địa chỉ khác nhau). DLL được build lại, đổi tên hoặc nằm ở địa chỉ khác thì tốn ô mới.
- Khi danh sách đầy, DLL nạp thêm không được theo dõi: leak của nó không được báo, khung của nó trong stack chỉ có địa chỉ
  trần, và `MLT003` bị tắt một phần. Mỗi báo cáo có chữ `(incomplete)` ở dòng `==== mlt` và dòng
  `[mlt] not tracked: N DLL load(s) at run time, because mlt already lists ... modules, and the limit is 16,384`.
  mlt vẫn thấy DLL đó free khối của chương trình, trừ các bản `_dbg` khác `_free_dbg`, `_realloc_dbg`. Nếu DLL đó lấy
  `free` hay `HeapFree` bằng `GetProcAddress` rồi trả khối của chương trình qua con trỏ ấy thì mlt không thấy, và khối bị
  báo leak giả.
- Leak của DLL đã gỡ được báo bằng `module+0xOFFSET`, trừ khi một báo cáo trước đó đã tra ra dòng của nó. Muốn có
  `file(line)`, hãy gọi `mlt_report()` trước `FreeLibrary`. DLL khác nạp vào đúng địa chỉ cũ không bị nhầm với DLL đã gỡ, kể
  cả khi hai bản có cùng đường dẫn.
- DLL nạp đúng lúc một báo cáo đang đọc ký hiệu có thể thiếu `file(line)`. Báo cáo đó có dòng `[mlt] a DLL was loaded while mlt
  read symbols ...`, và báo cáo sau có đủ.
- `GetProcAddress` gọi từ chính DLL của Windows vẫn trả về hàm gốc, trừ khi đặt `hook_system_modules=1`. Khối của chương trình
  mà một DLL như vậy free qua con trỏ đó sẽ bị báo leak giả.
- Thư viện tự hook (ví dụ Detours) lên địa chỉ nhận từ `GetProcAddress("malloc")` sẽ hook vào hàm của mlt, không phải hàm của
  CRT.
- DLL nạp bằng `DONT_RESOLVE_DLL_REFERENCES` hoặc tự ánh xạ vào bộ nhớ thì không được theo dõi.

## Theo dõi khi đang chạy

Những điều cần biết khi đọc kết quả của `mlt_watch`:

- **Leak rất chậm có thể không bị báo.** Trong 9 lần quét, mức thấp nhất của ba đoạn phải tăng dần, và tăng từ 10 khối hoặc
  1 KB. Leak chậm hơn thế thì hãy tăng `--interval` hoặc `--samples`, hoặc giảm `--min-bytes`.
- **Leak nhỏ hơn dao động của cùng call stack gần như không bị báo.** Leak chỉ bị báo khi trong n lần quét (n của
  `--samples`, mặc định 3) nó tăng nhiều hơn mức dao động bình thường của stack đó. Ví dụ tải lên xuống từ 0 tới 40 KB thì
  leak 1 KB mỗi lần quét hầu như không bị báo ở lần cuối, dù chạy bao lâu. Hãy tăng `--interval` để leak kịp tăng nhiều hơn
  giữa hai lần quét: với ví dụ này là tăng khoảng 10 lần trở lên. Khối còn sót lúc thoát vẫn có trong báo cáo lúc thoát của mlt.
- **Chương trình đang nóng lên có thể bị báo tạm.** Cache đầy dần hay tải tăng dần trông giống leak. Báo tự hết sau khi
  ngừng tăng khoảng 5 lần quét. Tải lên xuống theo chu kỳ dài cũng có thể bị báo một lúc khi đang lên.
- **Vector lớn theo cấp số nhân chỉ được báo giữa chừng.** Giữa hai lần nở, số byte đứng yên và càng về sau càng lâu, nên
  lúc cuối có thể không còn báo và `--fail-on-growth` không bắt được.
- **Một đỉnh bộ nhớ lớn lúc đầu che leak.** Nếu cùng call stack từng giữ nhiều hơn, leak chỉ bị báo khi đã vượt đỉnh đó.
  Riêng lần quét đầu tiên không được tính.
- **Trên CI, `--samples 4` hoặc `5` không thay cho `--interval` dài hơn.** Hai mức này bớt báo tạm khi tải lên xuống, nhưng
  chỉ giúp với leak gần bằng mức dao động. Chạy lâu hơn mà giữ nguyên `--interval` cũng không giúp bắt leak nhỏ. Tăng
  `--interval` thì phải chạy lâu hơn tương ứng: lần chạy ngắn hơn 3N + 1 lần quét chỉ in `not enough data` và không làm CI
  hỏng.
- **Leak đã ngừng tăng trước khi thoát không làm `--fail-on-growth` hỏng.** Cờ này chỉ xét lần quét định kỳ cuối cùng
  trước khi chương trình bắt đầu thoát. Khối còn sót lại thì do báo cáo lúc thoát của mlt bắt.
- **`--samples` lớn thì `mlt_watch` tốn bộ nhớ hơn.** Ở mức tối đa 100, mỗi call stack tốn khoảng 14 KB khi cả hai dãy số
  đo (lần quét đủ và lần quét thiếu khối) đều đầy.
- **Mỗi call stack được xét riêng.** Leak rải đều qua rất nhiều stack thì từng stack có thể tăng quá chậm để bị báo.
- **Lần quét không phải ảnh chụp tại một thời điểm.** Khối được realloc đúng lúc quét có thể được đếm hai lần hoặc không
  được đếm.
- **`incomplete` nghĩa là lần quét thiếu khối.** Danh sách khối chia làm 256 phần, mỗi phần một khóa. Phần nào bị khóa
  quá 50 ms thì bị bỏ qua, thường vì có rất nhiều thread cấp phát cùng lúc, hoặc một thread bị tạm dừng trong mlt. Lần
  quét chỉ được so với các lần cùng thiếu đúng những phần đó, nên không sinh ra lần tăng giả, nhưng có thể báo muộn hơn.
  `mlt_watch` nhớ một dãy cho lần quét đủ và một dãy cho kiểu thiếu gần nhất; dãy thiếu bị bỏ khi đã có 3N lần quét đủ
  sau nó (N của `--samples`). Lần quét có thể thiếu bất kỳ khối nào
  (`this scan may lack any block`) thì không được so với lần nào.
- **`no result from the last N scans` nghĩa là N lần quét cuối thiếu khối nên không kết luận được.** Tóm tắt ghi kết luận
  cũ là của lần quét nào. Stack đang bị báo lúc đó vẫn là `still growing`, và `at scan` cho biết số sau `now` lấy từ lần
  quét nào; lần đó có thể thiếu khối. Một hai lần thiếu ở cuối là bình thường. Với `--fail-on-growth`, từ 3N lần trở lên
  (N của `--samples`) mà không còn stack nào bị báo thì `mlt_watch` in lỗi và trả 125. Chưa từng kết luận được thì vẫn là
  `not enough data` và mã 0.
- **Dòng `note: these numbers end before the program reported its exit`** nghĩa là chương trình kết thúc mà mlt không kịp
  báo, ví dụ bị crash, bị `TerminateProcess` hay Ctrl+C. Tóm tắt chỉ tính tới lần quét cuối nhận được.
- **Exe phải link mlt và nạp `mlt.dll` lúc khởi động.** Exe không có object thoát của mlt, nạp `mlt.dll` bằng
  `LoadLibrary` hoặc delay-load thì không theo dõi được; mlt và `mlt_watch` đều in một dòng báo.
- **Chỉ theo dõi đúng chương trình được chạy,** không theo dõi các chương trình con của nó.
- **`mlt.dll` có thêm một thread trong lúc theo dõi.** Chương trình có `main` gọi `ExitThread` vẫn tự kết thúc, nhưng có thể
  chậm hơn tối đa 5 giây. Không chạy qua `mlt_watch` thì mlt không tạo thread nào.
- **Tắt `mlt_watch` giữa chừng thì chương trình vẫn chạy tiếp.** Ctrl+C được gửi cho cả hai; `mlt_watch` chờ chương trình
  thoát rồi mới in tóm tắt.
- **Lúc thoát, mlt dừng thread theo dõi trước.** Thường mất vài ms, tối đa 200 ms khi `mlt_watch` bị treo. Process kết thúc
  bằng đường mlt không thấy (xem [phần sau](#theo-dõi-báo-cáo-và-lúc-thoát)) đúng lúc đang quét thì báo cáo lúc thoát có thể
  mất, hoặc chỉ là ảnh chụp từ trước khi destructor của DLL chạy.
- Khi một DLL đã gỡ và DLL khác nạp vào đúng địa chỉ của nó, `mlt_watch` không gán leak của DLL cũ cho DLL mới. Leak của DLL
  cũ khi đó chỉ có địa chỉ trần, không có tên DLL, nếu nó bị thay trước lần quét đầu tiên thấy leak đó.

## Theo dõi, báo cáo và lúc thoát

- `HeapAlloc`, `HeapReAlloc`, `HeapFree` và `HeapDestroy` được theo dõi trên mọi heap, trừ heap riêng của mlt.
  `HeapDestroy` bỏ mọi khối của heap đó khỏi báo cáo. `HeapReAlloc` một khối mlt chưa theo dõi thì khối mới cũng không
  được theo dõi, vì chủ của nó có thể trả nó ở chỗ mlt không thấy.
- `HeapDestroy` chậm theo tổng số khối đang sống trong cả chương trình, vì mlt phải duyệt hết chúng: bản Release
  mất khoảng 1 ms khi có 100.000 khối và 10 đến 16 ms khi có 1.000.000 khối; không có mlt thì dưới 0,01 ms.
  Các lời gọi `HeapDestroy` cũng phải chờ nhau. Chương trình tạo và huỷ heap cho từng việc nhỏ sẽ chậm đi rõ.
- `HeapAlloc` gọi từ một CRT (DLL có export `_initterm`) hoặc từ DLL của Windows (khi `hook_system_modules=1`) không
  được theo dõi: đó là khối nội bộ của chúng, hoặc khối của `malloc` đã được ghi rồi.
- `malloc` của module link CRT tĩnh (`/MT`, `/MTd`) được thấy qua `HeapAlloc` trong bảng import của chính module đó. Khối
  thường (`malloc`, `_recalloc`, `_strdup`...) của module `/MD` trả ở đó không bị báo leak giả. Khối aligned của module
  `/MD` (`_aligned_malloc`, `_aligned_realloc`, `_aligned_offset_malloc`...) trả bằng `_aligned_free` ở đó thì **vẫn bị
  báo leak giả**: CRT tĩnh trả khối gốc bằng `HeapFree`, còn mlt ghi địa chỉ đã căn lề nằm bên trong khối đó. Hãy trả
  khối aligned ở chính module đã cấp nó. Riêng ở `/MTd`, khối của `mlt::new` bị trả nhầm bằng `free` vẫn bị liệt kê là
  leak.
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
- DLL nạp trong lúc chương trình chạy cũng được chờ khi thoát bình thường (`return`, hoặc gọi `exit` một lần). Chỉ không chờ
  khi mlt không thấy lời gọi `exit` đầu tiên, hoặc khi `exit` được gọi lại từ trong một handler thoát, vì CRT có thể treo
  trước khi DLL đó được gỡ. Báo cáo khi đó in ngay, kèm dòng `[mlt] exit report does not wait for N DLL(s) loaded at run
  time ...`: khối mà destructor của các DLL đó trả sau đó có thể bị báo leak giả.
- **Destructor của DLL tự kết thúc chương trình** (`exit`, `ExitProcess`, `TerminateProcess` với `GetCurrentProcess()`, hoặc
  crash) thì báo cáo đầy đủ chưa kịp in. mlt in bản tạm, có dòng `[mlt] provisional exit report ... the process ends before
  they have finished`. Bản tạm cũng mất, chỉ còn dòng `exit report waits`, khi destructor treo, khi `TerminateProcess` nhận
  handle lấy từ `OpenProcess`, khi process bị kết thúc từ bên ngoài hoặc bằng `__fastfail`, và khi mlt không sửa được
  `NtTerminateProcess`.
- Nếu một thread vẫn đang nạp DLL lúc chương trình thoát, báo cáo lúc thoát bỏ qua mọi khối cấp sau khi cửa chặn đóng, vì
  DLL đó sẽ tự trả chúng. Khối cũ mà thread đó đổi cỡ đúng lúc này cũng bị bỏ qua. Khi chương trình có module `/MT`, khi
  báo cáo không có ký hiệu, hoặc khi đó là DLL đầu tiên chương trình nạp trong lúc chạy, mlt không bỏ qua như vậy, nên khối
  của DLL đang nạp có thể bị báo leak giả.
- Nếu `FreeLibrary` gỡ DLL cuối cùng đang được chờ đúng lúc thread khác đang trong `mlt_report()`, báo cáo lúc
  thoát bị hoãn tới khi process kết thúc. Khi đó DLL đã được gỡ, nên khối cấp trong destructor của nó chỉ có
  `module+0xOFFSET`.
- Chỉ chờ DLL dùng phần khởi động DLL của CRT (có import `_initterm`). DLL có phần đó nhưng đặt
  entry point riêng không gọi nó sẽ chặn báo cáo lúc thoát, chỉ còn dòng `exit report waits`.
- Còn thread chạy lúc thoát: mlt đóng cửa chặn, giữ các thread khác ở cửa hook (tối đa 2 giây) và chờ tối đa 1 giây cho
  các lời gọi CRT đang dở xong, để `ExitProcess` không giết thread đang giữ lock của CRT hay của mlt. Có DLL người dùng thì
  cửa đóng trước khi destructor của DLL chạy, không có thì đóng ngay trước khi mlt đọc danh sách khối. Thread của module
  `/MT` không bị giữ (xem bên dưới). Thread đang giữ loader lock (đang kết thúc, đang nạp hoặc gỡ DLL) được đi
  qua, vì `ExitProcess` cũng cần lock đó. Nếu code thoát phải chờ một thread đang bị giữ, process
  thoát chậm thêm tối đa 2 giây. Không có DLL người dùng, một thread `realloc` liên tục làm lúc thoát chậm thêm trung
  bình 6 đến 12 ms, ở exe `/MT` là khoảng 20 ms (Release) và 40 ms (Debug). Một thread kẹt trong CRT làm chậm thêm 1
  giây; ở exe `/MT` thì chỉ khi thread kẹt ngay trong hàm heap của Windows. Không có thread nào đang chạy thì không
  chậm thêm.
- Vẫn có lock của mlt bị thread đã chết giữ, hoặc với debug CRT (`/MDd`) hết 1 giây mà còn thread kẹt
  trong CRT, thì báo cáo được thay bằng ảnh chụp lấy trước khi destructor của DLL chạy, có dòng
  `printing a snapshot ...` ở đầu. Ảnh chụp liệt kê cả khối mà destructor của DLL hoặc thread khác
  free sau đó, và bị cắt ở 1 MiB. Không có debug CRT thì hết 1 giây vẫn in báo cáo muộn như thường.
- Một thread bị treo (`SuspendThread`) đang giữ lock của mlt không còn làm chương trình treo lúc thoát, trừ các ca ở mục
  dưới. mlt thôi chờ khi lock đó bị giữ suốt 1 giây mà không có tiến triển nào, rồi thôi theo dõi; `malloc` và `free`
  vẫn chạy. Nếu trong lúc đó thread khác vẫn cấp phát hoặc free thì mlt chờ lock đó tối đa 10 giây.
  - Hạn chờ tính riêng cho từng loại lock (lock của bảng ghi, phần ký hiệu nói ở mục dưới, cửa chặn), nên có thể cộng dồn.
    Ca xấu nhất đo được: hai thread bị treo, một thread giữ phần ký hiệu và một thread giữ lock của bảng ghi từ sau khi
    `exit` bắt đầu, trong lúc thread khác vẫn cấp phát. Thoát mất 20 giây, có DLL người dùng thì 22 giây.
  - Lock bận vì nhiều thread cùng cấp phát thì không bị coi là kẹt: còn có thread cấp phát, free hoặc thêm stack nghĩa là
    thread giữ lock có thể chỉ đang chờ đến lượt chạy. Với 64 thread trên 4 nhân, thread giữ lock có lúc không được chạy
    tới 2 giây. Nếu CPU bận vì việc khác, không phải vì cấp phát, và thread giữ lock không được chạy suốt 1 giây thì báo
    cáo vẫn có thể bị bỏ.
  - Thread bị treo sau khi mlt đã chụp ảnh ở điểm thoát: báo cáo lúc thoát là ảnh chụp nói trên.
  - Thread bị treo từ trước đó, ví dụ trước khi `main` trả về, hoặc chương trình không có DLL người dùng nên không có
    ảnh chụp: chỉ còn dòng `[mlt] exit report skipped: ...`.
  - Đã thôi theo dõi thì không quay lại, kể cả khi thread đó chạy tiếp ngay sau 1 giây. `mlt_report()` gọi sau đó chỉ in
    `[mlt] report skipped: ...`.
  - Nếu thread đó còn giữ cả khóa của bảng 65.536 ô nói bên dưới thì chờ tối đa 2 giây.
- Một thread không ra khỏi `mlt_report()` (bị treo, hoặc kẹt vì không ai đọc `stderr`) giữ phần ký hiệu của mlt. Lúc thoát,
  mlt chờ phần đó tối đa 10 giây, vì đọc PDB lớn có thể lâu thật, rồi in báo cáo chỉ có địa chỉ thô, kèm dòng
  `[mlt] another thread did not finish mlt_report in time ...`. Báo cáo này chỉ ra `stderr`, không gửi cho debugger, vì
  thread đó có thể đang giữ lock của `OutputDebugString`.
- Khi không gắn debugger, `OutputDebugString` của Windows chờ một mutex dùng chung với mọi chương trình trong phiên đăng
  nhập (`DBWinMutex`), rồi chờ chương trình đang nghe (như DebugView) đọc xong dòng trước, mỗi lần tối đa 10 giây. mlt in
  hết báo cáo ra `stderr` trước, rồi tự chờ hai thứ đó: 100 ms mỗi lần, 500 ms cho cả báo cáo. Hết hạn thì mlt bỏ các
  dòng còn lại của phần gửi này, và in `[mlt] a program that reads debug output did not respond in time ...` nếu có
  chương trình đang nghe.
  - Người nghe đọc chậm có thể chỉ nhận được phần đầu báo cáo.
  - Dòng `[mlt] could not hook <path>` không chờ chút nào, vì mlt đang giữ loader lock. Người nghe chưa đọc xong dòng
    trước thì mất dòng này, và không có ghi chú nào.
  - Người nghe không cho chương trình khác đặt lại event `DBWIN_BUFFER_READY` thì mlt không thử trước được. Nếu người
    nghe đó ngừng đọc thì mỗi dòng vẫn có thể đứng 10 giây. Đặt `MLT_OPTIONS=debugger_output=0` để tránh.
- Vẫn còn năm ca hiếm mà thread bị treo làm chương trình treo lúc thoát:
  - code thoát chờ một thread khác, mà thread đó đang chờ lock của mlt. Thread giữ loader lock cũng vậy nếu nó đã chờ từ
    trước khi cửa chặn đóng;
  - thread bị treo sau khi `exit` bắt đầu nhưng trước khi cửa chặn đóng (ví dụ do một handler `atexit` treo nó), rồi
    một handler hay destructor chạy trước cửa chặn lại cấp phát hoặc free;
  - `HeapCreate` và `HeapDestroy` dùng một lock riêng của mlt. Lock đó chưa có hạn chờ khi cửa chặn chưa đóng và mlt chưa
    thôi theo dõi, ví dụ khi thread bị treo chỉ giữ đúng lock này;
  - thread bị treo đúng trong khoảng rất ngắn giữa lúc mlt thử các lock và lúc mlt đọc bảng khối. Phần ký hiệu cũng có khe
    như vậy: mlt thử lock, thấy thread khác vừa bắt đầu một báo cáo, rồi mới chờ lấy lock mà không có hạn. Thread đó bị
    treo đúng trong khe này thì chương trình treo;
  - thread bị treo trong `mlt_report()` khi đang giữ cả lock của Windows (heap của process hoặc loader lock). Không có mlt
    thì thread bị treo giữ lock đó cũng làm chương trình treo.
- Chương trình chạy dưới `mlt_watch` (có biến `MLT_WATCH_PIPE`) có thêm một thread của mlt:
  - Ctrl+C hoặc Ctrl+Break mà chương trình không tự xử lý và `RtlExitUserProcess` không đi qua mlt. Nếu đúng lúc đó mlt đang quét thì báo cáo lúc thoát mất, chỉ còn dòng
    `[mlt] exit report skipped: a thread did not release an mlt lock in time`. Đo với 200.000 khối và quét liên tục: mất 9 đến
    44 trên 100 lượt. Với chu kỳ quét mặc định 30 giây thì hiếm hơn nhiều, vì một lần quét 1.000.000 khối chỉ khoảng 16
    đến 25 ms.
  - Nếu `main` gọi `ExitThread`, chương trình kết thúc chậm hơn tối đa 5 giây sau khi thread cuối cùng của nó xong. Mã thoát
    là mã của thread kết thúc sau cùng, như khi không theo dõi, trừ khi thread đó bị `TerminateThread` hoặc hai thread kết
    thúc gần như cùng lúc.
  - Windows chạy constructor `thread_local` và `DLL_THREAD_ATTACH` của chương trình trên cả thread này. mlt bỏ qua mọi khối
    cấp ở đó, nên leak cấp trên thread này không được báo. Khối của chương trình mà free ở đó vẫn được gỡ bản ghi, nhưng
    lần free không được kiểm lỗi.
  - Một lần quét gửi đi tối đa 256 MB. Chương trình có quá nhiều call stack khác nhau thì mọi lần quét đều vượt mức đó và
    `mlt_watch` không bao giờ có danh sách khối, chỉ có tổng số liệu. Ước tính cần khoảng 2 triệu stack ở độ sâu 16, hoặc
    0,5 triệu ở độ sâu 64.
  - Chương trình thoát trong vài ms có thể in báo cáo tạm kèm leak giả, vì thread này chưa kịp khởi động xong. Đo với
    chương trình có một DLL free khối của nó trong destructor: bản Debug 4 trên 5.000 lượt, bản Release 1 trên 5.000. Báo
    cáo đó luôn có dòng `[mlt] provisional exit report ...`.
- **Chương trình có `main` gọi `ExitThread` để các thread khác chạy tiếp thì báo cáo lúc thoát không có `file(line)`.** CRT không
  chạy hàm `atexit` nào, nên mlt in báo cáo trong `DLL_PROCESS_DETACH`, bắt đầu bằng dòng
  `[mlt] process ended without running atexit; report has no symbols`. Muốn có `file(line)` thì join các thread rồi cho `main`
  return, hoặc gọi `mlt_report()` trước khi thread cuối cùng kết thúc.
  - Báo cáo vẫn đủ mọi leak, chỉ có địa chỉ `module+0xOFFSET`. Khối mà DLL người dùng free lúc thoát không bị báo leak, trừ
    DLL `/MT` nạp trước `mlt.dll` (có dòng `... starts before mlt.dll ...`, như mọi kiểu thoát khác). Có module `/MT` thì
    khối của CRT bên trong nó cũng bị liệt kê ở bản Release, kèm `may belong to the C runtime`.
  - Đôi khi không có báo cáo nào: Windows có thể kết thúc process mà không báo cho DLL nào. Mã thoát khi đó có thể là 0,
    có vẻ khi thread nạp DLL của Windows kết thúc sau cùng, hoặc là mã của thread cuối cùng của chương trình. Nhiều thread
    kết thúc cùng lúc thì gặp nhiều hơn. Không có mlt cũng vậy: một chương trình thử với một DLL không dùng mlt, chạy 960
    lượt, DLL đó không được báo trong 122 lượt có mã của thread cuối cùng và 29 lượt có mã 0.
  - Destructor của biến global trong exe không chạy, có mlt hay không, nên khối chúng đang giữ bị báo là leak.
  - Mã thoát là mã của thread kết thúc sau cùng, như khi không có mlt. Bản 0.0.1 và 0.0.2 có thể crash
    (`0xC0000005`) trong `mlt.dll` ở đây, kể cả với `MLT_OPTIONS=enabled=0`: khi hai thread kết thúc gần cùng lúc, Windows giải phóng vùng TLS của thread cuối cùng rồi mới
    chạy phần thoát của process trên chính thread đó, và mlt đọc biến `thread_local` ở đấy.
- Thread được tạo bằng `NtCreateThreadEx` với cờ `THREAD_CREATE_FLAGS_SKIP_THREAD_ATTACH` không có vùng TLS, nên mlt không ghi
  khối nó cấp và leak ở đó không được báo. Khối đã được theo dõi mà nó free vẫn được gỡ bản ghi, nên không thành leak giả,
  nhưng lần free không được kiểm lỗi. Khối đã được theo dõi mà nó `realloc` cũng thôi được theo dõi, nên nếu sau đó khối
  bị leak thì không được báo. Thread tạo bằng `CreateThread`, `_beginthreadex` hay `std::thread` không bị vậy.
- Chương trình dùng fiber mà chuyển fiber sang thread khác ngay trong new handler, rồi thread cũ kết thúc trước khi handler
  trở về, thì mlt ghi 1 byte vào vùng `thread_local` đã được giải phóng của thread cũ. Rất hiếm, và mlt không chặn trường hợp
  này. Chuyển fiber ở chỗ khác thì không sao.
- DLL nằm dưới `C:\Windows` chỉ được gỡ hoặc cập nhật bản ghi khi nó free hay realloc khối của chương trình. Khối do nó
  tự cấp và lỗi free của nó không được báo, và nó không tính vào `hooked N modules`. mlt thấy `free`, `realloc`,
  `_recalloc`, `_expand`, `_aligned_free`, các hàm `_aligned_*` đổi cỡ, tên `_o_*` của các hàm này, `_free_dbg`,
  `_realloc_dbg`, `HeapFree`, `HeapReAlloc` và `HeapDestroy` của nó; không thấy các bản `_dbg` khác.
- Cửa chặn không giữ thread đang ở trong DLL của Windows hoặc trong module `/MT`, vì thread đó có thể cầm khoá mà
  process cần để thoát (CRT tĩnh gọi `HeapFree` khi đang cầm khoá locale chẳng hạn). Sau khi cửa đóng, khối do module
  `/MT` cấp thêm không được ghi nhận, và mỗi lần thread đó free, realloc hoặc huỷ heap được ghi vào một bảng 65.536 ô,
  không khoá và không chờ. mlt làm theo bảng này trước khi ghi hay gỡ bản ghi khác và trước khi in báo cáo, nên khối đã
  free không thành leak giả. Khối cấp thêm rồi free ngay trong lúc thoát không tốn ô. Bảng vẫn có thể đầy khi một thread
  liên tục `realloc` một khối đã cấp từ trước khi cửa đóng, vì mỗi lần đổi cỡ tốn một ô.
  Khối cấp thêm chỉ được đếm, không được liệt kê: hầu hết thread đó bị Windows dừng giữa chừng khi process kết thúc, nên
  mlt không biết khối là leak hay thread còn đang dùng. Khi khối cấp thêm còn sống, báo cáo lúc thoát có dòng
  `[mlt] about N blocks that other threads allocated while the process was exiting are not listed`, kể cả với
  `report=msbuild`. mlt chỉ nhớ 8.192 địa chỉ như vậy, nên N có thể ít hơn thực tế. N tính cả khối mà CRT tĩnh tự cấp cho
  nó. Muốn báo cáo có đủ khối, hãy join các thread trước khi thoát.
  Không có DLL người dùng thì báo cáo lúc thoát đã đọc xong danh sách khối ngay khi cửa đóng, nên không cần bảng này. Nếu một
  destructor chạy sau đó gọi `mlt_report()`, báo cáo ấy có thể thiếu các khối mới của module `/MT` và có dòng
  `[mlt] the process is exiting; this report may miss blocks ...`.
  Mỗi ô chỉ dùng một lần và tốn 64 byte RAM khi được ghi tới, nhưng cả 4 MiB của bảng được tính vào bộ nhớ đã cam kết
  (commit) của chương trình ngay từ lúc khởi động. Bảng đầy thì báo cáo có dòng `[mlt] other threads freed more
  than 65,536 blocks ...`: vài leak trong đó có thể là giả, và `MLT003` bị tắt một phần như khi có DLL chưa được hook.
  Nếu một thread bị treo (`SuspendThread`) đúng lúc nó đang giữ khóa của bảng này, thread đang thoát chờ tối đa 1 giây rồi
  chạy tiếp mà không làm theo bảng nữa; báo cáo khi đó có dòng `[mlt] a stopped thread held an mlt lock ...`.
- Thread chết ngay trong lời gọi CRT đã hook (`ExitThread` trong new handler, `TerminateThread`) vẫn bị
  tính là đang dở, nên lúc thoát mlt chờ đủ 1 giây.
- Cửa chặn đó không phủ module không được hook (module hệ thống, DLL mà mlt không theo dõi, module bị bỏ
  qua với `could not hook`), cũng không phủ phần CRT hoặc Windows tự khóa bên trong (`setlocale`, `fopen`,
  `LoadLibrary`, in ra `stderr`...). Thread bị giết ở những chỗ đó để lại một lock không ai trả; destructor
  của DLL chờ lock đó thì Windows kết thúc process ngay. Khi đó mlt in bản tạm, bắt đầu bằng dòng
  `[mlt] provisional exit report ...`: nó chụp trước khi destructor của DLL chạy nên có thể liệt kê khối mà
  DLL sắp trả, và bị cắt ở 1 MiB. Mỗi lần thoát chỉ có một báo cáo, thường hoặc tạm. Windows kết thúc
  process đúng lúc mlt đang in thì phần đã in được giữ, theo sau là dòng `... the report above is not
  complete`. Muốn luôn có báo cáo đầy đủ, hãy join mọi thread trước khi thoát.
- Để in được bản tạm, mlt sửa vài byte mã của hàm `NtTerminateProcess` (ntdll) trong bộ nhớ của chính
  chương trình. Việc này chỉ làm khi chương trình bắt đầu thoát, và không ghi gì ra file hệ thống. Lúc khởi động
  mlt chỉ đọc mã của hàm và xin sẵn một trang nhớ ở gần, chưa sửa gì. Phần mềm diệt virus có thể cảnh báo
  hoặc chặn việc sửa đó. Bị chặn (kể cả khi process bật ACG), hoặc mã của hàm khác mẫu đã biết, thì mlt không sửa, in
  một dòng `... the exit report can be lost`, và báo cáo có thể mất trong trường hợp trên.
- Vẫn có thể mất báo cáo khi có lock không ai trả, nếu process kết thúc bằng đường mlt không thấy: `ExitProcess`
  gọi từ DLL mà mlt không theo dõi hoặc qua con trỏ lấy bằng `GetProcAddress`, và `RtlExitUserProcess` gọi thẳng.
  `exit`, `_exit` và `quick_exit` gọi theo các kiểu đó vẫn có bản tạm, vì chính CRT gọi `ExitProcess` qua ô import mà
  mlt đã hook; trừ khi CRT đó nằm trong chính module gọi (`/MT`).
- Thoát bằng `ExitProcess`, `_exit`, `_Exit`, `quick_exit` lâu gần gấp đôi khi có rất nhiều stack, vì mlt chụp
  bản tạm trước rồi mới tạo báo cáo thường. Đo trước và sau: 0 stack 0,7 và 1,6 ms (Release), 0,8 và 1,8 ms
  (Debug); 100.000 stack 13,3 và 25,6 ms (Release), 50,0 và 98,1 ms (Debug). `return` và `exit` không chậm thêm.
- Exe link mlt khởi động chậm thêm vài ms tuỳ máy. Riêng nạp `mlt.dll`, trung vị 41 lần: 2,1 ms (Release) và 2,7 ms
  (Debug), trên nhân tiết kiệm điện là 4,4 và 6,2 ms. Khoảng 0,7 ms trong đó, hoặc 1,7 ms trên nhân tiết kiệm điện, là
  chuẩn bị sẵn việc sửa `NtTerminateProcess` để lúc thoát nhanh hơn. Phần khác là nạp trước vài DLL hệ thống mà
  `dbghelp.dll` cần, vì nạp lúc thoát có thể treo khi một thread đang giữ lock locale của CRT. Exe nạp trễ
  `mlt.dll` (`/DELAYLOAD`) không có bước này nên vẫn có thể treo trong ca đó.
- Báo cáo lúc thoát nạp ký hiệu ngay trước khi gọi `exit` thật, vì nạp muộn hơn có thể treo với thread đang nạp
  hoặc gỡ DLL. Báo cáo (cả ảnh chụp và bản tạm) chỉ có `module+0xOFFSET`, kèm một dòng nói vì sao, khi:
  - handler thoát chạy mà không có lời gọi `exit` nào qua hook của mlt: `exit` gọi từ DLL mà mlt không theo dõi,
    hoặc chương trình gọi `_cexit`;
  - `exit` được gọi từ trong một handler thoát đang chạy, kể cả handler của `at_quick_exit` hay của bảng
    `_onexit_table_t` mà chương trình tự chạy;
  - `exit` được gọi từ `DllMain` trong lúc thread khác đang `mlt_report()`.

  Mọi báo cáo không có ký hiệu vẫn theo định dạng chung: mỗi leak là một dòng `mlt : warning MLT001: ...`, mỗi lỗi là một dòng
  `mlt : error MLT002: ...`. Với `report=msbuild`, báo cáo bỏ call stack như thường lệ, nên dòng leak chỉ còn số khối và số
  byte. Muốn biết chúng ở đâu thì dùng `report=text`. MSBuild tính các dòng này là warning và error.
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
  Với exe không có object thoát, handler `atexit` chạy sau lần chờ đó nên cấp phát và free không treo.
- Ba trường hợp hiếm khi thoát theo các đường vừa nêu, suy ra từ đọc code, chưa dựng lại được:
  - chụp bản tạm lâu hơn 1 giây vì có rất nhiều stack thì vẫn có thể chỉ có ảnh chụp;
  - `quick_exit` với handler chạy lâu có thể làm đầy bảng 65.536 ô, và báo cáo có dòng báo điều đó;
  - hai thread cùng gọi `ExitProcess` thì thread gọi sau có thể đi tiếp khi chưa có bản tạm.
- Code mà CRT gọi ngược từ bên trong `malloc`/`free` thật không được track: new handler khi
  `_set_new_mode(1)`, hook của debug CRT (`_CrtSetAllocHook`, `_CrtSetReportHook`). Khối cấp trong
  đó không bị báo leak. Khối đã track mà free trong đó được gỡ bản ghi, nhưng lần free đó không được kiểm lỗi.
  Callback đó gọi `exit` thì vẫn ổn, vì `exit` cũng được hook.
- Module không hook trọn được (ghi IAT lỗi hoặc import chưa gắn, ví dụ trang IAT có quyền
  execute khi process bật ACG) bị bỏ cả module và in `[mlt] could not hook <path>`. Leak của module
  đó không được báo, còn khối đã track mà nó free có thể bị báo leak giả, và `MLT003` bị tắt một phần. Dòng
  `==== mlt` của báo cáo có chữ `(incomplete)`. DLL của Windows ghi IAT lỗi cũng vậy. Dòng `could not hook` cũng ra cửa
  sổ Debug, trừ khi đặt `debugger_output=0`.
- `MLT005` và `MLT007` dựa vào tên hàm trong bảng import: phần khởi động của CRT tĩnh cần `GetACP`, `GetOEMCP`,
  `GetCPInfo`, `IsValidCodePage`, còn của CRT dùng chung cần `_initterm`. Đây là suy đoán nên câu cảnh báo
  viết `appears to`. mlt xét mọi module người dùng, kể cả DLL bên thứ ba. Module bị nén hoặc bị
  giấu bảng import (ví dụ UPX) không nhận ra được, nên vẫn có thể báo `0 leak groups`.
- Khối chỉ được coi là chắc chắn của CRT khi PDB cho thấy nó do một hàm CRT đã biết là giữ khối đó cấp, và không mất khung
  hàm nào ở giữa. Hàm CRT lạ, hoặc hàm của chương trình bị trình biên dịch đổi lời gọi cuối thành lệnh nhảy, thì khối
  thành "chưa chắc" chứ không bị ẩn.
