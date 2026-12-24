# Sơ đồ hoạt động của mlt

Ý tưởng cốt lõi: mọi lần cấp phát đều đi qua mlt. Cái gì cấp phát mà đến lúc thoát vẫn chưa được free thì là leak.

```
            ┌─────────────── process của người dùng ───────────────┐
            │                                                       │
 ① Khởi động│  app.exe nạp mlt.dll (vì app link mlt.lib)            │
            │    DllMain: tạo heap riêng, patch IAT của mọi module   │
            │    malloc/free/HeapAlloc... → trỏ sang hàm của mlt    │
            │                                                       │
 ② Chạy     │  user: p = new X  →  malloc  →  [hook mlt]            │
            │                    ├─ gọi malloc thật                 │
            │                    ├─ chụp call stack → StackDepot(id)│
            │                    └─ PtrTable[p] = {size, stack_id}  │
            │  user: delete p   →  free    →  [hook mlt]            │
            │                    └─ xóa PtrTable[p], gọi free thật  │
            │                                                       │
 ③ Thoát    │  global của user bị hủy xong → lifetime gọi report    │
            │    PtrTable còn gì = leak                              │
            │    Aggregator gom theo stack → DbgHelp ra file(line)   │
            │    Formatter in ra stderr + OutputDebugString          │
            └───────────────────────────────────────────────────────┘
```

---

## Phân tích: làm sao biết khi nào vùng nhớ được giải phóng?

Định nghĩa leak của mlt: **chạy đến lúc thoát mà vùng nhớ vẫn chưa được giải phóng thì coi là leak.**
Nhưng mlt không đọc hay quét RAM để đoán điều đó.

### 1. mlt chặn lời gọi hàm, không quét bộ nhớ

Sau khi patch IAT, mọi lời gọi `malloc`/`free` của chương trình đều đi vào hàm của mlt trước.

```
p = malloc(32)  → hook_malloc: gọi malloc thật, được 0x1000 → bảng thêm {0x1000: 32 B, stack #7}
free(p)         → hook_free(0x1000): xóa 0x1000 khỏi bảng → gọi free thật
```

- Thời điểm giải phóng **chính là lúc chương trình gọi `free`/`delete`**.
- mlt biết ngay tại lúc đó vì lời gọi `free` đi qua hook, không cần suy luận.

### 2. Không tính theo hàm

Ra khỏi một hàm mà chưa free thì **chưa phải leak**, vì con trỏ có thể đã được lưu đi chỗ khác và free sau:

```cpp
Node* make_node() { return new Node; }      // Leaves scope unfreed: still valid.
void destroy(Node* node) { delete node; }   // Freed elsewhere, later.
```

- mlt theo dõi **từng địa chỉ** từ lúc cấp phát đến lúc giải phóng, không quan tâm hàm nào cấp và hàm nào free.
- Call stack được lưu chỉ để khi báo leak thì chỉ ra *chỗ đã cấp phát*.

### 3. Báo cáo phải chạy đúng lúc

- Nếu báo khi global của người dùng chưa bị hủy, những gì destructor của global sắp free sẽ bị báo nhầm là leak.
- Vì vậy mới có module `lifetime`: chờ global hủy xong rồi mới gọi báo cáo.

### 4. Chương trình chạy lâu: dùng checkpoint

- Service hay game không thể đợi đến lúc tắt mới biết leak.
- Plan có `mlt_checkpoint()` và `mlt_report_since(seq)`: liệt kê những gì được cấp phát *sau checkpoint* mà vẫn còn sống.
- Đây là cách gần nhất với "tính theo một đoạn code".

### 5. "Còn trong bảng" chưa chắc là "mất"

- Một cache global giữ dữ liệu đến cuối chương trình cũng bị báo là leak, dù vẫn còn con trỏ trỏ tới.
- Muốn phân biệt "mất hẳn con trỏ" với "vẫn còn giữ" thì phải **quét RAM** tìm con trỏ, như LeakSanitizer làm.
- Plan để việc này trong backlog sau v0.0.1 (quét reachability, `knowledge/` mục C.6).

### 6. Vì sao leak vẫn quan trọng dù OS thu hồi hết khi thoát

- Khi process thoát, Windows thu hồi toàn bộ bộ nhớ.
- Leak gây hại vì bộ nhớ **phình dần trong lúc chạy**.
- Báo cáo lúc thoát chỉ là thời điểm thuận tiện để liệt kê những gì đã không được free.

### 7. Tóm lại: chen vào giữa, ghi sổ, xóa sổ

- mlt chen vào giữa chương trình và hàm cấp phát thật.
- "Đánh dấu" là thêm dòng `PtrTable[addr] = {size, stack_id}`. Free thì xóa dòng đó.
- Free một địa chỉ không có trong bảng thì chỉ đếm `untracked_free`.

Không phải **mọi** cấp phát đều đi qua mlt. Hook IAT chỉ bắt lời gọi đi qua bảng import:

| Bị lọt | Lý do |
|---|---|
| `malloc` của module build `/MT` | CRT nhúng thẳng vào module, không qua IAT. mlt thấy `HeapAlloc` bên dưới, rồi tách khối của CRT ra khi báo cáo |
| Lời gọi nội bộ trong `ucrtbase.dll` | Gọi trực tiếp trong DLL |
| Module hệ thống | Mặc định chỉ gỡ bản ghi khi free, realloc; theo dõi đầy đủ bằng `hook_system_modules=1` |
| Cấp phát trước khi mlt patch xong | Ví dụ lúc CRT khởi động |
| `VirtualAlloc` gọi trực tiếp | Ngoài danh sách hàm được hook |
| Allocator tự viết (pool, arena) | Chỉ thấy khối lớn xin từ `malloc`, không thấy khối nhỏ bên trong |

mlt bắt được mọi cấp phát **đi qua `malloc`/`HeapAlloc` của CRT dùng chung**. Như vậy là đủ cho `new`, code C và DLL `/MD` bên thứ ba.
