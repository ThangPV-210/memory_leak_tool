# Hiệu năng

Thời gian của một cặp `malloc`/`free` khi không có mlt và khi có mlt, đo bằng `bench/bench_alloc.cpp`.

## Cách đo

- Máy: Intel Core i7-13620H (10 nhân, 16 luồng), 16 GB RAM, Windows 11, MSVC 19.44, bản Release.
- Mỗi thread chạy 50.000 cặp, giữ 64 khối sống, gọi từ độ sâu 16 frame, `stack_depth=16` (mặc định).
- Mỗi vòng đo không có mlt rồi có mlt ngay sau đó, nên việc khác trên máy ảnh hưởng cả hai như nhau.
- Đo ngày 22/12/2026, ba lượt, mỗi lượt 15 vòng, bắt đầu khi CPU đang dùng dưới 15%.

```bash
cmake --preset msvc
cmake --build --preset release -j 8
MLT_OPTIONS=debugger_output=0 ./build/bin/Release/bench_alloc.exe
```

## Kết quả

Hai cột ns và cột "Overhead" là trung vị của ba lượt. "Ba lượt" là overhead trung vị thấp nhất và cao nhất
trong ba lượt. "Từng vòng" là giá trị thấp nhất và cao nhất trong cả 45 vòng.

| Khối | Thread | Không có mlt (ns) | Có mlt (ns) | Overhead | Ba lượt | Từng vòng |
|---:|---:|---:|---:|---:|---:|---:|
| 16 B | 1 | 25,6 | 141,9 | 5,6x | 5,5x đến 5,6x | 3,8x đến 6,3x |
| 16 B | 2 | 27,8 | 158,1 | 5,6x | 5,5x đến 5,8x | 4,1x đến 7,2x |
| 16 B | 4 | 29,7 | 188,9 | 6,0x | 5,9x đến 6,5x | 3,6x đến 8,1x |
| 16 B | 8 | 48,2 | 280,3 | 6,0x | 5,9x đến 6,1x | 4,9x đến 7,2x |
| 16 B | 16 | 82,0 | 456,9 | 6,0x | 5,7x đến 6,0x | 4,1x đến 8,0x |
| 256 B | 1 | 26,9 | 144,4 | 5,3x | 5,3x đến 5,4x | 2,7x đến 7,0x |
| 256 B | 2 | 31,4 | 165,0 | 5,4x | 5,2x đến 5,5x | 3,7x đến 6,9x |
| 256 B | 4 | 34,2 | 185,6 | 5,3x | 4,9x đến 5,3x | 3,9x đến 6,9x |
| 256 B | 8 | 54,8 | 290,8 | 5,3x | 5,0x đến 5,4x | 4,5x đến 7,0x |
| 256 B | 16 | 85,8 | 454,8 | 5,3x | 4,9x đến 5,4x | 4,2x đến 6,9x |
| 4096 B | 1 | 27,6 | 144,3 | 5,3x | 5,1x đến 5,3x | 3,8x đến 6,0x |
| 4096 B | 2 | 32,9 | 165,8 | 5,0x | 4,9x đến 5,1x | 3,5x đến 6,9x |
| 4096 B | 4 | 37,8 | 201,2 | 5,0x | 5,0x đến 5,1x | 3,1x đến 7,5x |
| 4096 B | 8 | 64,3 | 307,6 | 4,9x | 4,8x đến 4,9x | 4,0x đến 5,8x |
| 4096 B | 16 | 97,2 | 474,4 | 4,8x | 4,7x đến 5,0x | 3,9x đến 6,0x |

## So với mốc

Mốc là overhead tối đa 6 lần cho malloc/free thuần với `stack_depth=16`.

- **Chưa đạt:** khối 16 B với 4 thread (có lượt 6,5x) và 8 thread (có lượt 6,1x). Đang chờ chủ dự án quyết.
- **Sát mốc:** khối 16 B với 1, 2 và 16 thread (5,5x đến 6,0x).
- **Đạt:** khối 256 B và 4 KB ở mọi số thread (4,7x đến 5,5x).

Trước đợt tối ưu này, khối 16 B tốn khoảng 845 ns với 1 thread và 6385 ns với 16 thread. Hai số đó
đo bằng bản đầu của `bench_alloc`, một lượt, lấy vòng nhanh nhất trong 5 vòng, nên chỉ để so độ lớn.

## Đọc số đo thế nào

- Bench chỉ cấp phát và giải phóng, nên đây là trường hợp xấu. Chương trình có làm việc khác giữa hai lần cấp
  phát thì chậm đi ít hơn.
- Stack có alloca, frame pointer hoặc đi qua exception phải dùng `CaptureStackBackTrace` nên chậm hơn bảng trên.
- `stack_depth` nhỏ hơn thì nhanh hơn, nhưng báo cáo có ít frame hơn.
