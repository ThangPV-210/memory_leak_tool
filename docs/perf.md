# Hiệu năng

Thời gian của một cặp `malloc`/`free` khi không có mlt và khi có mlt, đo bằng `bench/bench_alloc.cpp`.

## Cách đo

- Máy: Intel Core i7-13620H (10 nhân, 16 luồng), 16 GB RAM, Windows 11, MSVC 19.44, bản Release.
- Mỗi thread chạy 50.000 cặp, giữ 64 khối sống, gọi từ độ sâu 16 frame, `stack_depth=16` (mặc định).
- Mỗi vòng đo không có mlt rồi có mlt ngay sau đó, nên việc khác trên máy ảnh hưởng cả hai như nhau.
- Đo ngày 22/12/2026, ba lượt, mỗi lượt 15 vòng, xen kẽ bản cache 64 KB và bản cache 512 KB; bản 64 KB
  luôn chạy trước trong mỗi cặp.
- **Máy không rảnh:** có việc build khác chạy cùng lúc. CPU nền đo ngay trước và sau từng lượt là 4% đến 35%. Một
  cặp có CPU nền 65% đã bị bỏ và đo lại. Đây là số tạm, không nên kết luận từ chênh lệch vài phần trăm; sẽ đo lại
  sau khi nhánh sửa báo cáo lúc thoát vào `develop`.

```bash
cmake --preset msvc
cmake --build --preset release -j 8
MLT_OPTIONS=debugger_output=0 ./build/bin/Release/bench_alloc.exe
```

## Kết quả với một stack

Hai cột ns và cột "Overhead" là trung vị của ba lượt. "Ba lượt" là overhead trung vị thấp nhất và cao nhất
trong ba lượt. "Từng vòng" là giá trị thấp nhất và cao nhất trong cả 45 vòng.

Mọi lần cấp phát ở bảng này đến từ **cùng một stack**, và gần như cả 16 frame có chung một địa chỉ trả về. Cache
kích thước frame gần như luôn trúng, nên đây là trường hợp có lợi cho mlt.

| Khối | Thread | Không có mlt (ns) | Có mlt (ns) | Overhead | Ba lượt | Từng vòng |
|---:|---:|---:|---:|---:|---:|---:|
| 16 B | 1 | 25,0 | 150,2 | 5,8x | 5,8x đến 6,1x | 3,2x đến 7,1x |
| 16 B | 2 | 28,1 | 168,9 | 6,0x | 5,9x đến 6,4x | 4,7x đến 10,4x |
| 16 B | 4 | 41,7 | 220,3 | 6,5x | 5,0x đến 6,8x | 4,0x đến 8,1x |
| 16 B | 8 | 55,1 | 319,7 | 5,9x | 5,8x đến 6,2x | 4,9x đến 7,6x |
| 16 B | 16 | 82,2 | 484,5 | 5,8x | 5,8x đến 6,0x | 4,5x đến 7,3x |
| 256 B | 1 | 26,4 | 155,7 | 5,9x | 5,6x đến 6,0x | 4,5x đến 7,2x |
| 256 B | 2 | 30,9 | 177,6 | 5,9x | 5,4x đến 5,9x | 3,4x đến 8,7x |
| 256 B | 4 | 37,7 | 223,7 | 6,1x | 5,3x đến 6,6x | 2,9x đến 7,9x |
| 256 B | 8 | 57,5 | 307,4 | 5,4x | 4,7x đến 5,7x | 3,3x đến 6,6x |
| 256 B | 16 | 95,0 | 498,7 | 5,3x | 4,7x đến 5,3x | 4,0x đến 6,3x |
| 4096 B | 1 | 31,1 | 183,3 | 5,9x | 5,8x đến 6,8x | 3,5x đến 11,3x |
| 4096 B | 2 | 34,2 | 206,0 | 5,4x | 4,9x đến 6,1x | 2,5x đến 8,5x |
| 4096 B | 4 | 60,9 | 287,2 | 4,7x | 4,4x đến 5,1x | 2,9x đến 7,2x |
| 4096 B | 8 | 91,9 | 407,0 | 4,4x | 4,3x đến 4,5x | 3,3x đến 6,3x |
| 4096 B | 16 | 113,6 | 492,7 | 4,4x | 4,3x đến 4,4x | 3,6x đến 5,4x |

## Kết quả với nhiều stack

256 stack khác nhau, đi qua khoảng 3.600 hàm, khối 16 B. Bảng này gần với chương trình cấp phát từ nhiều chỗ hơn.

| Khối | Thread | Không có mlt (ns) | Có mlt (ns) | Overhead | Ba lượt | Từng vòng |
|---:|---:|---:|---:|---:|---:|---:|
| 16 B | 1 | 43,5 | 292,6 | 7,3x | 6,7x đến 8,5x | 3,4x đến 14,4x |
| 16 B | 2 | 44,2 | 383,2 | 8,0x | 7,3x đến 8,2x | 2,9x đến 12,1x |
| 16 B | 4 | 64,9 | 438,7 | 7,4x | 6,8x đến 8,9x | 4,1x đến 11,3x |
| 16 B | 8 | 87,7 | 660,4 | 7,2x | 7,1x đến 7,7x | 5,6x đến 17,5x |
| 16 B | 16 | 129,0 | 1157,6 | 9,2x | 7,9x đến 9,8x | 7,2x đến 11,0x |

Cache có 65.536 mục (512 KB) và mỗi địa chỉ trả về chỉ có một chỗ. Hai địa chỉ trùng chỗ đẩy nhau ra, nên
mlt phải tra lại kích thước frame. Kết quả vẫn đúng, chỉ chậm hơn.

## Cache 64 KB so với 512 KB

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
- **Giá phải trả:** cache tốn thêm 448 KB. Khi có DLL nạp hoặc gỡ, cache chỉ bị xóa nếu đang có dữ liệu.

## So với mốc

Mốc hiện tại là overhead tối đa 6 lần cho malloc/free thuần với `stack_depth=16`. Mốc sẽ được chốt lại sau khi các
nhánh đang mở đều vào `develop`.

Trong lần đo tạm này:

- **Một stack:** trung vị vượt 6x ở khối 16 B với 4 thread (6,5x) và khối 256 B với 4 thread (6,1x). Khối 16 B với
  2 thread vừa bằng mốc (6,0x). Các ô còn lại dưới 6x (4,4x đến 5,9x), nhưng vài ô có lượt vượt.
- **Nhiều stack:** vượt 6x ở mọi số thread (trung vị 7,2x đến 9,2x).

Trước đợt tối ưu này, khối 16 B một stack tốn khoảng 845 ns với 1 thread và 6385 ns với 16 thread. Hai
số đó đo bằng bản đầu của `bench_alloc`, một lượt, lấy vòng nhanh nhất trong 5 vòng, nên chỉ để so độ lớn.

## Đọc số đo thế nào

- Bench chỉ cấp phát và giải phóng. Chương trình có làm việc khác giữa hai lần cấp phát thì tỉ lệ chậm đi thấp hơn.
- Số stack khác nhau ảnh hưởng nhiều: xem cả hai bảng, không chỉ bảng một stack.
- Stack có alloca, frame pointer hoặc đi qua exception phải dùng `CaptureStackBackTrace` nên chậm hơn cả hai bảng.
- `stack_depth` nhỏ hơn thì nhanh hơn, nhưng báo cáo có ít frame hơn.
- Bench luôn đo bên không có mlt trước trong mỗi vòng, nên có thể lệch nhẹ về một phía.
