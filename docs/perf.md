# Hiệu năng

Thời gian của một cặp `malloc`/`free` khi không có mlt và khi có mlt, đo bằng `bench/bench_alloc.cpp`.

## Cách đo

- Máy: Intel Core i7-13620H (10 nhân, 16 luồng), 16 GB RAM, Windows 11, MSVC 19.44, bản Release.
- Mỗi thread chạy 50.000 cặp, giữ 64 khối sống, gọi từ độ sâu 16 frame, `stack_depth=16` (mặc định).
- Mỗi vòng đo không có mlt rồi có mlt ngay sau đó, nên việc khác trên máy ảnh hưởng cả hai như nhau.
- Đo ngày 22/12/2026, ba lượt, mỗi lượt 15 vòng. CPU nền ngay trước ba lượt khoảng 11%, 2% và 14%.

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
| 16 B | 1 | 24,9 | 143,9 | 5,7x | 5,5x đến 5,8x | 3,6x đến 6,2x |
| 16 B | 2 | 28,0 | 157,0 | 5,6x | 5,4x đến 5,6x | 3,4x đến 8,5x |
| 16 B | 4 | 29,1 | 188,3 | 6,7x | 6,3x đến 6,7x | 3,4x đến 13,7x |
| 16 B | 8 | 49,5 | 306,3 | 6,1x | 4,7x đến 6,1x | 3,4x đến 7,1x |
| 16 B | 16 | 82,1 | 487,1 | 5,8x | 5,2x đến 5,8x | 4,4x đến 7,2x |
| 256 B | 1 | 26,5 | 149,3 | 5,3x | 5,3x đến 5,6x | 2,9x đến 8,9x |
| 256 B | 2 | 29,5 | 161,6 | 5,4x | 5,4x đến 5,7x | 4,2x đến 7,4x |
| 256 B | 4 | 35,4 | 200,1 | 5,7x | 4,8x đến 5,9x | 1,6x đến 8,1x |
| 256 B | 8 | 61,6 | 308,2 | 5,1x | 5,1x đến 5,5x | 4,3x đến 6,7x |
| 256 B | 16 | 100,0 | 476,4 | 4,8x | 4,6x đến 4,9x | 3,5x đến 6,4x |
| 4096 B | 1 | 28,1 | 152,9 | 5,3x | 5,3x đến 5,7x | 2,8x đến 7,3x |
| 4096 B | 2 | 41,9 | 219,0 | 4,9x | 4,5x đến 5,3x | 2,6x đến 7,7x |
| 4096 B | 4 | 39,1 | 217,5 | 4,9x | 4,5x đến 5,6x | 3,4x đến 7,5x |
| 4096 B | 8 | 68,9 | 326,5 | 4,7x | 4,6x đến 4,7x | 3,7x đến 5,6x |
| 4096 B | 16 | 105,7 | 524,6 | 4,7x | 4,0x đến 4,9x | 3,0x đến 5,5x |

## Kết quả với nhiều stack

256 stack khác nhau, đi qua khoảng 3.600 hàm, khối 16 B. Bảng này gần với chương trình cấp phát từ nhiều chỗ hơn.

| Khối | Thread | Không có mlt (ns) | Có mlt (ns) | Overhead | Ba lượt | Từng vòng |
|---:|---:|---:|---:|---:|---:|---:|
| 16 B | 1 | 38,3 | 272,9 | 7,2x | 7,2x đến 7,6x | 4,6x đến 11,3x |
| 16 B | 2 | 39,3 | 349,7 | 8,9x | 6,0x đến 9,4x | 5,3x đến 10,9x |
| 16 B | 4 | 42,9 | 463,9 | 10,2x | 6,5x đến 10,9x | 5,6x đến 12,3x |
| 16 B | 8 | 76,9 | 739,6 | 9,0x | 9,0x đến 10,1x | 4,3x đến 12,3x |
| 16 B | 16 | 104,7 | 1543,4 | 15,5x | 13,0x đến 15,5x | 10,8x đến 17,8x |

Cache có 8.192 mục và mỗi địa chỉ trả về chỉ có một chỗ. Hai địa chỉ trùng chỗ đẩy nhau ra, nên mlt phải tra lại
kích thước frame. Kết quả vẫn đúng, chỉ chậm hơn.

## So với mốc

Mốc là overhead tối đa 6 lần cho malloc/free thuần với `stack_depth=16`. Chủ dự án chưa quyết mốc này có áp dụng
cho bảng nhiều stack hay không, và có nới mốc hay không.

Một stack:

- **Chưa đạt:** khối 16 B với 4 thread (6,3x đến 6,7x) và 8 thread (có lượt 6,1x).
- **Chưa chắc:** khối 256 B với 4 thread. Bảng trên là 4,8x đến 5,9x, nhưng lần đo lại khi review là 6,0x đến 6,4x.
- **Sát mốc:** khối 16 B với 1, 2 và 16 thread (5,2x đến 5,8x).
- **Đạt:** các ô còn lại (4,0x đến 5,7x).

Nhiều stack: **vượt 6x ở mọi số thread** (trung vị 7,2x đến 15,5x).

Trước đợt tối ưu này, khối 16 B một stack tốn khoảng 845 ns với 1 thread và 6385 ns với 16 thread. Hai
số đó đo bằng bản đầu của `bench_alloc`, một lượt, lấy vòng nhanh nhất trong 5 vòng, nên chỉ để so độ lớn.

## Đọc số đo thế nào

- Bench chỉ cấp phát và giải phóng. Chương trình có làm việc khác giữa hai lần cấp phát thì tỉ lệ chậm đi thấp hơn.
- Số stack khác nhau ảnh hưởng nhiều: xem cả hai bảng, không chỉ bảng một stack.
- Stack có alloca, frame pointer hoặc đi qua exception phải dùng `CaptureStackBackTrace` nên chậm hơn cả hai bảng.
- `stack_depth` nhỏ hơn thì nhanh hơn, nhưng báo cáo có ít frame hơn.
- Bench luôn đo bên không có mlt trước trong mỗi vòng, nên có thể lệch nhẹ về một phía.
