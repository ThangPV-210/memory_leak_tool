# Click vào dòng báo cáo leak trong VS Code

Ví dụ này cho thấy báo cáo của mlt hiện trong tab **Problems** của VS Code và click được để nhảy tới
dòng cấp phát bị leak.

Mỗi nhóm leak có một dòng theo định dạng của MSBuild:

```
C:\path\to\file.cpp(42): warning MLT001: 32 bytes in 1 blocks (32 B each)
```

`.vscode/tasks.json` có một problem matcher (`owner: mlt`) bắt đúng dạng dòng này, và cả dòng lỗi `error MLT002`,
`MLT003`, `MLT004` có `file(line)`. Cảnh báo `MLT005` và `MLT007` không gắn với dòng
code nào nên chỉ hiện trong Terminal.

## Cách chạy

1. Configure repo một lần với `MLT_BUILD_TESTS=ON`, ví dụ `cmake --preset msvc` ở gốc repo.
2. Mở thư mục `examples/vscode` bằng VS Code (`code examples/vscode`).
3. `Terminal > Run Task... > mlt: click_report`. Task build Debug (`-j 8`) rồi chạy
   `build/bin/Debug/mlt_manual.exe click_report`.
4. Khi chương trình thoát, mlt in báo cáo. Tab **Problems** có các mục `MLT001`, click vào một mục
   sẽ mở `tests/manual/manual_scenarios.cpp` ở đúng dòng leak. Trong panel Terminal, dòng
   `...cpp(38): warning MLT001` cũng click được bằng Ctrl+click.

Task đặt `NO_COLOR=1` để báo cáo không có mã màu ANSI.

## Ví dụ nhỏ: examples/basic

Ba task `basic: configure`, `basic: build`, `basic: run` dựng [examples/basic](../basic) thành một project riêng,
lấy mlt từ chính repo này bằng FetchContent. Chạy `mlt: click_report` thì không cần ba task này.

`Terminal > Run Task... > basic: run` chạy cả ba. Tab **Problems** có một mục `MLT001`, click vào sẽ mở
`examples/basic/main.cpp` ở dòng 6.

## Dùng cho project của bạn

Chép task `basic: run` sang `.vscode/tasks.json` của bạn và đổi `command` thành exe của bạn. Bỏ dòng
`dependsOn`, hoặc đổi nó thành task build của bạn. Exe cần có PDB (`/Zi` + `/DEBUG`) thì báo cáo mới có
`file(line)`. Thiếu PDB thì dòng báo cáo bắt đầu bằng `mlt : warning MLT001` và không click được.
