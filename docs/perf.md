# Hiệu năng

Thời gian của một cặp `malloc`/`free` khi không có mlt và khi có mlt, đo bằng `bench/bench_alloc.cpp`.

## Cách đo

- Máy: Intel Core i7-13620H (10 nhân, 16 luồng), 16 GB RAM, Windows 11, MSVC 19.44, bản Release.
- Mỗi thread chạy 50.000 cặp, giữ 64 khối sống, gọi từ độ sâu 16 frame, `stack_depth=16` (mặc định).
- Mỗi vòng đo không có mlt rồi có mlt ngay sau đó, nên việc khác trên máy ảnh hưởng cả hai như nhau.
- **Số chính thức của 0.0.1:** đo ngày 22/12/2026 trên bản đã gộp cả bốn phần (báo cáo lúc thoát, tối ưu đa luồng,
  phát hiện lỗi `new`/`delete`, gói CMake). Ba lượt liên tiếp, mỗi lượt 15 vòng.
- Bảng số được ghi ở commit `72672ba`. Từ đó develop đã sửa báo giả lúc free (#4), báo cáo lúc thoát (#6) và thêm hook
  `HeapAlloc` (#5), nhưng chưa đo lại. Số của bản hiện tại có thể khác.
- **Các bảng một stack, 256 stack và mục "So với mốc" là số của 0.0.1; bản 0.0.2 chưa đo lại.** Phần thêm vào ở 0.0.2 chỉ
  được đo riêng, ngày 25/12/2026, bằng `bench_alloc` Release trên máy có việc khác chạy cùng. Mỗi số so với một bản khác
  nhau nên không cộng lại được:
  - Chờ khóa có hạn lúc thoát (#15), so với develop ngay trước đó (`aa253d5`): `malloc`/`free` chậm thêm tối đa 0,6%. Bảng ở
    [mục riêng](#trước-và-sau-khi-chờ-khóa-có-hạn-lúc-thoát).
  - Phần gửi số liệu cho `mlt_watch` (#17, đo tại `20b30d7`), khi chương trình **không** được theo dõi, so với develop chưa có
    phần này: 3 cặp, từ -1,3% đến +0,7%, trong mức nhiễu.
  - Cũng bản đó, chương trình **được** theo dõi và quét mỗi giây, so với chính nó khi không được theo dõi: trung vị của
    7 cặp là -0,1%, ca chậm nhất +2,2%.
- Hook thêm `_recalloc`, `_aligned_realloc`, `_strdup`, `_malloc_dbg`... (sau 0.0.2, đo ngày 27/12/2026 tại `a20aed1`)
  so với develop `9275c60`, khối 16 B, 1 thread, 40 lượt xen kẽ, mỗi lượt là trung vị của 15 vòng: một stack 206,8 ns
  thành 205,7 ns (-0,51%), 256 stack 288,8 ns thành 288,2 ns (-0,19%). Lần đo ngày 26/12 so với `b47d373` cho +0,42% và
  +0,41%, khi đó hai bản giống hệt nhau đã lệch tới 0,76%. Các chênh lệch này đều nằm trong mức nhiễu.
- Không có build hay test nào chạy cùng lúc. CPU nền đo ngay trước và sau từng lượt là 1% đến 11%.

```bash
cmake -S . -B build-bench -A x64 -DMLT_BUILD_BENCH=ON
cmake --build build-bench --config Release -j 8
MLT_OPTIONS=debugger_output=0 ./build-bench/bin/Release/bench_alloc.exe
```

## Kết quả với một stack

Hai cột ns và cột "Overhead" là trung vị của ba lượt. "Ba lượt" là overhead trung vị thấp nhất và cao nhất
trong ba lượt. "Từng vòng" là giá trị thấp nhất và cao nhất trong cả 45 vòng.

Mọi lần cấp phát ở bảng này đến từ **cùng một stack**, và gần như cả 16 frame có chung một địa chỉ trả về. Cache
kích thước frame gần như luôn trúng, nên đây là trường hợp có lợi cho mlt.

| Khối | Thread | Không có mlt (ns) | Có mlt (ns) | Overhead | Ba lượt | Từng vòng |
|---:|---:|---:|---:|---:|---:|---:|
| 16 B | 1 | 25,5 | 196,0 | 7,7x | 7,2x đến 7,9x | 5,7x đến 12,0x |
| 16 B | 2 | 27,0 | 211,4 | 7,9x | 7,9x đến 7,9x | 6,0x đến 11,2x |
| 16 B | 4 | 30,1 | 249,7 | 8,5x | 8,3x đến 9,2x | 5,4x đến 12,4x |
| 16 B | 8 | 42,9 | 353,4 | 8,1x | 7,8x đến 8,2x | 6,2x đến 9,2x |
| 16 B | 16 | 75,6 | 552,1 | 7,6x | 7,5x đến 8,2x | 5,6x đến 8,8x |
| 256 B | 1 | 26,7 | 195,7 | 7,6x | 7,6x đến 7,6x | 6,1x đến 11,9x |
| 256 B | 2 | 29,3 | 226,0 | 7,7x | 7,5x đến 7,9x | 5,1x đến 12,1x |
| 256 B | 4 | 33,8 | 256,2 | 7,1x | 6,9x đến 7,8x | 4,5x đến 11,2x |
| 256 B | 8 | 49,1 | 373,6 | 7,4x | 7,0x đến 7,7x | 5,7x đến 8,5x |
| 256 B | 16 | 73,9 | 502,4 | 6,8x | 6,6x đến 6,9x | 5,0x đến 10,6x |
| 4096 B | 1 | 29,1 | 288,3 | 7,8x | 6,3x đến 8,9x | 2,4x đến 15,1x |
| 4096 B | 2 | 39,2 | 291,6 | 7,9x | 7,4x đến 8,0x | 3,0x đến 12,8x |
| 4096 B | 4 | 43,6 | 359,6 | 7,2x | 6,9x đến 8,1x | 3,8x đến 11,8x |
| 4096 B | 8 | 88,4 | 522,8 | 5,9x | 5,8x đến 6,1x | 4,7x đến 7,6x |
| 4096 B | 16 | 104,6 | 614,1 | 5,8x | 5,7x đến 6,1x | 4,4x đến 7,2x |

## Kết quả với nhiều stack

256 stack khác nhau, đi qua khoảng 3.600 hàm, khối 16 B. Bảng này gần với chương trình cấp phát từ nhiều chỗ hơn.

| Khối | Thread | Không có mlt (ns) | Có mlt (ns) | Overhead | Ba lượt | Từng vòng |
|---:|---:|---:|---:|---:|---:|---:|
| 16 B | 1 | 45,1 | 367,6 | 7,8x | 7,8x đến 8,7x | 3,6x đến 14,9x |
| 16 B | 2 | 40,6 | 405,7 | 10,1x | 9,5x đến 10,2x | 3,8x đến 13,7x |
| 16 B | 4 | 48,2 | 539,6 | 10,9x | 9,3x đến 11,2x | 5,0x đến 13,0x |
| 16 B | 8 | 94,0 | 810,7 | 8,8x | 8,6x đến 8,9x | 7,4x đến 11,5x |
| 16 B | 16 | 103,3 | 1076,6 | 10,4x | 10,2x đến 10,4x | 9,4x đến 12,2x |

Cache có 65.536 mục (512 KB) và mỗi địa chỉ trả về chỉ có một chỗ. Hai địa chỉ trùng chỗ đẩy nhau ra, nên
mlt phải tra lại kích thước frame. Kết quả vẫn đúng, chỉ chậm hơn.

## Cache 64 KB so với 512 KB

Bảng này đo **trước khi gộp**, trên nhánh tối ưu đa luồng, chưa có phần phát hiện lỗi `new`/`delete` và cửa chặn lúc
thoát. Chỉ dùng nó để so hai cỡ cache với nhau, đừng so với hai bảng trên. Lúc đo có việc build khác chạy cùng (CPU
nền 4% đến 35%), nên chênh lệch vài phần trăm không có ý nghĩa.

Khối 16 B. Hai cột ns là thời gian có mlt, cột overhead là trung vị (thấp nhất đến cao nhất) của ba lượt.

| Ca | Thread | 64 KB (ns) | 512 KB (ns) | Overhead 64 KB | Overhead 512 KB |
|---|---:|---:|---:|---:|---:|
| Một stack | 1 | 142,0 | 150,2 | 5,7x (5,7x đến 5,8x) | 5,8x (5,8x đến 6,1x) |
| Một stack | 2 | 157,4 | 168,9 | 5,7x (5,6x đến 5,9x) | 6,0x (5,9x đến 6,4x) |
| Một stack | 4 | 186,1 | 220,3 | 6,4x (6,4x đến 7,2x) | 6,5x (5,0x đến 6,8x) |
| Một stack | 8 | 289,8 | 319,7 | 5,9x (5,9x đến 6,2x) | 5,9x (5,8x đến 6,2x) |
| Một stack | 16 | 422,0 | 484,5 | 5,3x (5,1x đến 5,7x) | 5,8x (5,8x đến 6,0x) |
| 256 stack | 1 | 407,9 | 292,6 | 8,3x (7,6x đến 9,1x) | 7,3x (6,7x đến 8,5x) |
| 256 stack | 2 | 423,9 | 383,2 | 8,7x (6,4x đến 8,8x) | 8,0x (7,3x đến 8,2x) |
| 256 stack | 4 | 563,0 | 438,7 | 8,1x (7,4x đến 8,4x) | 7,4x (6,8x đến 8,9x) |
| 256 stack | 8 | 824,9 | 660,4 | 9,1x (8,5x đến 10,0x) | 7,2x (7,1x đến 7,7x) |
| 256 stack | 16 | 1888,3 | 1157,6 | 17,1x (13,9x đến 17,6x) | 9,2x (7,9x đến 9,8x) |

- **256 stack, 16 thread:** nhanh hơn rõ, cả ba lượt của bản mới đều thấp hơn cả ba lượt của bản cũ.
- **256 stack, 8 thread:** ba lượt cũng không chồng nhau, nhưng cách nhau ít hơn.
- **256 stack, 1 đến 4 thread:** trung vị thấp hơn nhưng các lượt chồng nhau, chưa kết luận được.
- **Một stack:** overhead của bản mới bằng hoặc cao hơn ở mọi dòng, nhiều nhất 0,5x. Riêng 16 thread thì các lượt
  không chồng nhau (5,1x đến 5,7x so với 5,8x đến 6,0x). Chưa biết đó là chậm thật hay do máy bận và thứ tự chạy;
  cần đo lại khi máy rảnh.
- **Giá phải trả:** cache tốn thêm 448 KB. Khi có DLL nạp hoặc gỡ, mlt chỉ tăng số thế hệ và xóa hai ô,
  không xóa cả cache.

## Trước và sau khi chờ khóa có hạn lúc thoát

Đo ngày 25/12/2026, để xem bản sửa treo lúc thoát có làm `malloc`/`free` chậm đi không. "Trước" là develop `aa253d5`,
"sau" là bản đã gộp `aa253d5` và có đủ phần chờ khóa. Mỗi lượt là một tiến trình riêng, in trung vị của 15 vòng; hai bản chạy
xen kẽ và đổi thứ tự sau mỗi lượt. Số trong bảng là trung vị (tứ phân vị 1 đến 3) của các lượt, đơn vị ns, có mlt, khối
16 B. Chương trình bị ghim vào 4 nhân tiết kiệm điện (CPU 8 đến 11), ưu tiên thấp, nên **chỉ so hai cột với nhau, đừng
so với các bảng trên**.

| Ca | Thread | Lượt mỗi bản | Trước (ns) | Sau (ns) | Sau / trước |
|---|---:|---:|---:|---:|---:|
| Một stack | 1 | 20 | 205,7 (205,0 đến 206,2) | 205,3 (204,5 đến 206,4) | 100,0% |
| Một stack | 4 | 20 | 346,2 (344,5 đến 347,7) | 342,2 (341,2 đến 343,1) | 99,1% |
| Một stack | 16 | 9 | 1440,1 (1439,6 đến 1448,1) | 1437,9 (1437,1 đến 1439,0) | 99,7% |
| 256 stack | 1 | 60 | 282,1 (280,6 đến 283,6) | 283,9 (282,4 đến 285,0) | 100,6% |
| 256 stack | 4 | 20 | 526,3 (523,4 đến 532,0) | 528,8 (527,4 đến 532,0) | 100,6% |
| 256 stack | 16 | 9 | 1928,9 (1923,3 đến 1934,2) | 1930,7 (1921,0 đến 1938,7) | 100,0% |

Mọi ca chênh không quá 1%. Các số đếm của shard thành biến atomic nhưng vẫn chỉ đọc và ghi thường, không có lệnh khóa bus.
Phần thêm vào còn lại chỉ chạy khi một khóa đang bị giữ hoặc lúc thoát.

## Trước và sau khi guard kiểm vùng TLS

Đo ngày 25/12/2026. Mỗi lần đọc biến `thread_local`, mlt kiểm trước xem thread còn vùng TLS không, để không crash khi `main`
gọi `ExitThread`. "Trước" là develop `b47d373`. Mỗi vòng chạy develop, bản sửa rồi develop lần nữa, đổi thứ tự sau mỗi vòng;
mỗi lượt là một tiến trình riêng, 15.000 cặp mỗi thread, in trung vị của 15 lần đo. Chương trình bị ghim vào 4 nhân (CPU 4 đến
7), ưu tiên thấp, nên ca 8 và 16 thread có nhiều thread hơn nhân. Đơn vị ns, có mlt. "Nhiễu" là develop so với chính
nó. Trong ngoặc là khoảng tin cậy 95% của trung vị.

| Ca | Thread | Vòng | Trước (ns) | Sau (ns) | Chênh lệch | Nhiễu |
|---|---:|---:|---:|---:|---:|---:|
| Một stack, 16 B | 1 | 60 | 197,2 | 196,8 | -0,49% (-0,78 đến -0,18) | -0,23% |
| Một stack, 256 B | 1 | 60 | 199,9 | 200,1 | -0,01% (-0,27 đến +0,42) | -0,42% |
| Một stack, 4096 B | 1 | 60 | 203,3 | 203,5 | -0,06% (-0,27 đến +0,17) | -0,22% |
| 256 stack, 16 B | 1 | 60 | 275,1 | 277,6 | +0,77% (+0,58 đến +0,99) | +0,18% |
| Một stack, 16 B | 2 | 40 | 245,1 | 231,4 | -3,24% (-7,56 đến -0,34) | -1,03% |
| Một stack, 256 B | 2 | 40 | 241,8 | 232,4 | -1,48% (-5,29 đến +1,35) | +0,83% |
| Một stack, 4096 B | 2 | 40 | 246,2 | 241,4 | -2,90% (-4,58 đến +0,38) | -0,11% |
| 256 stack, 16 B | 2 | 40 | 347,1 | 341,5 | -0,28% (-1,91 đến +2,27) | -0,33% |
| Một stack, 16 B | 4 | 20 | 367,1 | 356,1 | -2,50% (-5,23 đến +0,52) | -1,43% |
| Một stack, 256 B | 4 | 20 | 372,1 | 365,1 | -3,65% (-5,19 đến -1,04) | -1,28% |
| Một stack, 4096 B | 4 | 20 | 390,8 | 383,3 | -4,26% (-6,46 đến +4,71) | -1,11% |
| 256 stack, 16 B | 4 | 20 | 527,5 | 533,3 | +0,96% (-0,56 đến +2,37) | -0,03% |
| Một stack, 16 B | 8 | 20 | 710,3 | 712,8 | +0,04% (-0,38 đến +0,97) | -0,43% |
| Một stack, 256 B | 8 | 20 | 729,0 | 725,0 | -0,56% (-0,94 đến +0,68) | -0,90% |
| Một stack, 4096 B | 8 | 20 | 753,5 | 753,1 | -0,22% (-0,41 đến +0,30) | -0,74% |
| 256 stack, 16 B | 8 | 20 | 970,4 | 983,4 | +0,82% (+0,08 đến +2,31) | -0,38% |
| Một stack, 16 B | 16 | 20 | 1416,4 | 1422,3 | +0,37% (+0,18 đến +0,62) | -0,26% |
| Một stack, 256 B | 16 | 20 | 1440,8 | 1445,8 | +0,09% (-0,42 đến +1,03) | +0,45% |
| Một stack, 4096 B | 16 | 20 | 1484,8 | 1489,0 | +0,18% (-0,28 đến +0,71) | -0,29% |
| 256 stack, 16 B | 16 | 20 | 1909,1 | 1920,8 | +0,51% (+0,06 đến +1,41) | +0,17% |

- **1 thread:** không quá 0,8%. Lượt 20 vòng trước đó cho ca 256 B +1,03% (+0,06 đến +1,31, nhiễu +0,58%), quá mức 1% đặt ra, nên
  cả bốn ca 1 thread được đo lại 60 vòng; bảng ghi lượt 60 vòng.
- **2 và 4 thread: chưa kết luận được.** Khoảng tin cậy rộng tới 11 điểm phần trăm và nhiễu quá 1% ở nhiều ca, nên các số âm
  không có nghĩa là bản sửa nhanh hơn. Các ca 2 thread đo 20 vòng cho -1,08% đến +1,68%.
- **8 và 16 thread:** trung vị không quá 0,9%, nhưng riêng 256 stack thì khoảng 95% vẫn chạm tới 2,31% và 1,41%.

## So với mốc

Mốc là overhead tối đa 6 lần cho malloc/free thuần với `stack_depth=16`. **Bản 0.0.1 chưa đạt mốc này.**

- **Một stack:** khối 16 B chậm 7,6x đến 8,5x, khối 256 B chậm 6,8x đến 7,7x, khối 4096 B chậm 5,8x đến 7,9x. Chỉ khối
  4096 B với 8 và 16 thread nằm trong mốc.
- **256 stack:** 7,8x đến 10,9x.

Trước khi gộp, nhánh tối ưu đa luồng đo được 5,8x đến 6,5x ở khối 16 B một stack. Phần tăng thêm đến từ code của các
nhánh còn lại, tức kiểm tra mỗi lần free và cửa chặn lúc thoát; chưa đo riêng từng phần.

Trước đợt tối ưu đa luồng, khối 16 B một stack tốn khoảng 845 ns với 1 thread và 6385 ns với 16 thread. Hai số đó đo
bằng bản đầu của `bench_alloc`, một lượt, lấy vòng nhanh nhất trong 5 vòng, nên chỉ để so độ lớn.

## Đọc số đo thế nào

- Bench chỉ cấp phát và giải phóng. Chương trình có làm việc khác giữa hai lần cấp phát thì tỉ lệ chậm đi thấp hơn.
- Số stack khác nhau ảnh hưởng nhiều: xem cả hai bảng, không chỉ bảng một stack.
- Stack có alloca, frame pointer hoặc đi qua exception phải dùng `CaptureStackBackTrace` nên chậm hơn cả hai bảng.
- `stack_depth` nhỏ hơn thì nhanh hơn, nhưng báo cáo có ít frame hơn.
- Bench luôn đo bên không có mlt trước trong mỗi vòng, nên có thể lệch nhẹ về một phía.

## Quét registry có hạn

`scan_blocks` duyệt mọi khối đang theo dõi, từng shard một (256 shard). Trong lúc duyệt một shard, mọi thread khác
`malloc` hoặc `free` vào shard đó phải chờ. Đo bằng `bench/bench_scan.cpp`.

- Đo ngày 24/12/2026, cùng máy với các bảng trên, 1 thread quét, hàm nhận khối chỉ cộng kích thước. Không có thread nào
  cấp phát cùng lúc.
- Địa chỉ khối là số giả, không cấp bộ nhớ thật; bảng, khóa và code quét là code thật của registry.
- Ba lượt mỗi cấu hình, mỗi lượt quét 101 lần. Cột "Lần quét", "Mỗi shard, trung bình" và "Shard lâu nhất, thường gặp"
  là trung vị của ba lượt; hai cột "lớn nhất" là số lớn nhất trong cả 303 lần quét.
- "Shard lâu nhất, thường gặp" là trung vị của thời gian giữ shard lâu nhất trong từng lần quét.
- **Máy không rảnh:** việc khác chiếm phần lớn trong 50% đến 75% CPU, và bench chạy ở mức ưu tiên thấp hơn bình thường
  trên 4 luồng CPU. Hai cột "lớn nhất" vì vậy có thể gồm cả lúc Windows tạm dừng thread quét.

| Bản | Khối | Lần quét (ms) | Ba lượt (ms) | Lần quét lớn nhất (ms) | Mỗi shard, trung bình (µs) | Shard lâu nhất, thường gặp (µs) | Shard lớn nhất (µs) |
|---|---:|---:|---:|---:|---:|---:|---:|
| Debug | 100.000 | 2,74 | 2,70 đến 2,98 | 5,87 | 11,1 | 51,6 | 2573,7 |
| Debug | 1.000.000 | 24,89 | 23,17 đến 25,42 | 81,20 | 101,8 | 427,4 | 17327,2 |
| Release | 100.000 | 1,70 | 1,56 đến 1,88 | 3,33 | 6,9 | 27,3 | 547,9 |
| Release | 1.000.000 | 15,95 | 15,21 đến 17,74 | 42,38 | 64,3 | 342,3 | 7493,9 |

- Thời gian giữ shard tính từ khối đầu của shard này đến khối đầu của shard kế tiếp, nên gồm cả lúc nhả và lấy khóa.
- Bảng của shard chỉ nở, không co. Chương trình từng có 1.000.000 khối thì lần quét sau vẫn đi qua từng đó ô, kể cả khi
  phần lớn khối đã được free.
- Shard có khóa bị giữ thì chờ tối đa 50 ms (mặc định, sai số một nhịp đồng hồ của Windows, khoảng 16 ms) rồi bỏ qua.
  Lúc chờ, thread quét không giữ khóa nào.

```bash
./build-bench/bin/Release/bench_scan.exe
```

## Khi chạy qua mlt_watch

`bench_alloc` Release chạy thẳng và chạy qua `mlt_watch --interval 1`, xen kẽ 7 cặp, mỗi lượt khoảng 40 giây và 36 đến 52
lần quét. Đo ngày 25/12/2026, trên máy có việc khác chạy cùng nên chỉ dùng để so hai cột. So trung vị của phần có mlt:

- Trung vị của 7 cặp: **-0,9%** (từng cặp từ -2,7% đến +0,2%), tức là không thấy chậm đi.
- Từng ca của bảng: chậm nhất là +2,0% (4096 B, 4 thread).
- `bench_alloc` chỉ giữ vài trăm tới một nghìn khối sống nên mỗi lần quét rất ngắn. Khi có nhiều khối, thời gian giữ khóa
  của từng shard ở mục trên mới là phần đáng kể.
