# Sprint 1: Lõi `mlt_core`

- **Nhánh:** `feat/core-data-structures` (tách từ `develop`), MR vào `develop`.
- **Thời lượng:** 1 tuần.
- **Plan tổng:** [memory_leak_tool_plan.md](memory_leak_tool_plan.md).
- **Đọc lại:** `knowledge/C-data-structures.html` mục C.1–C.4, `knowledge/J-output-ux.html` mục J.1, J.4.
- **Trạng thái repo lúc lên plan (2026-11-22):** đã `git fetch`, `develop` khớp `origin/develop` (0 commit chênh). Sprint 0 đã merge. Trên develop chưa có file nào của Sprint 1 (`src/core/` chỉ có `version.*`).
- **Cập nhật 2026-11-28:** đã chốt đủ 7 câu thiết kế ([sprint_1_design_questions.md](sprint_1_design_questions.md)). Làm sau [source_restructure.md](source_restructure.md): include theo dạng `core/...`, unit test chỉ còn 1 test cũ.

## Mục tiêu
Toàn bộ logic không phụ thuộc hook nằm trong `mlt_core` (thư viện tĩnh), mỗi lớp có unit test riêng. Sprint này **chưa đụng tới Windows API** (trừ intrinsic `_BitScanReverse64`) và **chưa sửa `mlt.dll`**.

## Ngoài phạm vi
- Không viết hook, registry chia shard, capture stack, báo cáo (Sprint 2–3).
- Không sửa `src/runtime/`, `include/mlt/mlt.h`, CI, `.gitignore`.
- Không có tùy chọn ngoài danh sách của plan tổng (không `out`, `json`, `guard_bytes`...).
- **Chủ động bỏ** biên "stack trùng hash" của plan tổng: hash 64-bit không trùng tự nhiên, ép trùng thì phải thêm tham số hash chỉ để test. Nhánh `memcmp` khi trùng hash vẫn có trong code nhưng không có test riêng.

## Danh sách file
```
src/core/raw_allocator.h      (mới)  allocator callback + allocate_zeroed
src/core/raw_allocator.cpp    (mới)
src/core/hash.h               (mới)  mix64 dùng chung
src/core/ptr_table.h/.cpp     (mới)
src/core/stack_depot.h/.cpp   (mới)
src/core/stats.h/.cpp         (mới)
src/core/aggregator.h/.cpp    (mới)
src/core/formatter.h/.cpp     (mới)
src/core/option_parser.h/.cpp (mới)
src/core/CMakeLists.txt       (sửa)  thêm source
tests/unit/test_allocator.h   (mới)  allocator đếm block, dùng chung cho test
tests/unit/*_test.cpp         (mới)  6 file test
tests/CMakeLists.txt          (sửa)  thêm file test
CHANGELOG.md, README.md       (sửa)  một dòng mỗi file
```

## Đề xuất thêm so với plan tổng (đã chốt 2026-11-28)
Plan tổng chỉ ghi tên lớp và chức năng. Những điểm dưới đây là quyết định thiết kế, kèm lý do để làm và lý do để không làm. Mục 3, 4, 8 đã đổi theo lựa chọn của bạn:

| # | Đề xuất | Lý do làm | Lý do để không làm |
|---|---|---|---|
| 1 | `RawAllocator` là struct 2 con trỏ hàm + `context` (không phải template, không phải `std::pmr`) | Sprint 2 cắm heap riêng (`HeapCreate`) vào mà không phải sửa lớp; ABI đơn giản, không cấp phát | Gọi gián tiếp qua con trỏ hàm, chậm hơn template một chút. Chỉ xảy ra lúc grow nên không đáng kể |
| 2 | `hash.h` chứa `mix64` (finalizer MurmurHash3, C.1.3) dùng chung cho PtrTable và StackDepot | DRY; địa chỉ chia hết cho 16 vẫn rải đều mọi bit | Thêm một file header nhỏ. Fibonacci hashing (`(x>>4)*0x9E37...`) rẻ hơn nhưng bit thấp kém, mà bảng dùng `& mask` |
| 3 | `StackDepot` **không** nhận hàm hash; `hash_frames` nằm trong `.cpp`. Bỏ test "stack trùng hash" | API gọn, không có tham số chỉ để phục vụ test | Nhánh so `memcmp` khi hai stack trùng hash 64-bit không được kiểm chứng bằng test |
| 4 | Option parser là **hàm tự do** (`parse_options`, `set_option`); `Formatter` là **class có trạng thái** (`put`, `put_decimal`, `put_thousands`, `put_bytes`, `put_hex_dump`, `length`) | Parser không có trạng thái, `set_option` dùng thẳng cho `mlt_set_option` ở Sprint 7. Formatter giữ buffer nên Sprint 3 ghép một dòng báo cáo từ nhiều mảnh mà không cần `snprintf` | Parser lệch tên `OptionParser` của plan tổng. Muốn lấy riêng một chuỗi như `1.5 KB` thì phải tạo `Formatter` trước |
| 5 | `AllocRecord` có `seq` (số thứ tự cấp phát) ngay từ giờ | Cần cho `mlt_checkpoint`, `break_on_alloc` và chọn "khối cũ nhất" làm mẫu hex dump. Slot vẫn đúng 32 byte | Sprint 1–6 chưa dùng `seq` cho checkpoint. Nếu bỏ, slot vẫn 32 byte do padding |
| 6 | `LeakGroup` có `min_size`, `max_size`, `sample`, `sample_seq` | Báo cáo cần "(32 B each)" và dòng `data:` (định dạng đã chốt trong plan tổng) | Thêm 4 trường; có thể hoãn tới Sprint 3 |
| 7 | `Aggregator` tra nhóm bằng **mảng đánh chỉ số theo stack id** (`reset(depot.size())`), không dùng hash map | Stack id của depot liên tục 1..N nên tra O(1) không cần băm; cấp phát một lần, không grow | Tốn `(N+1) × 60` byte lúc báo cáo (100k stack ≈ 6 MB) kể cả khi ít stack bị leak |
| 8 | Giá trị option **nới lỏng**: bool nhận `0/1/true/false/yes/no` (chữ thường); `color=auto` hoặc một giá trị bool; `report=text|msbuild`; `stack_depth` 0..64; `exitcode` đủ dải `int` (nhận dấu `-`) | Gõ tay thân thiện hơn; exit code trên Windows không bị giới hạn 255 | Thêm nhánh parse và test. Cùng một giá trị có nhiều cách viết. `stack_depth` vẫn chặn ở 64 vì đó là `max_stack_depth` của depot |
| 9 | `put_bytes` làm tròn bằng số nguyên, không dùng `snprintf("%.1f")` như J.1.2 | Không phụ thuộc locale: chương trình người dùng gọi `setlocale(vi_VN)` sẽ in `2,4 MB` nếu dùng `%f`; cũng không cấp phát | Code dài hơn khoảng 10 dòng |
| 10 | Lỗi option báo qua **callback** `OptionErrorFn`, core không tự in | `mlt_core` thuần, test được; runtime tự in `[mlt] unknown option 'colour'` ở Sprint 2 | Người gọi phải viết callback nếu muốn in |
| 11 | Helper test `tests/unit/test_allocator.h` trong namespace `mlt::test` | Ba file test cần cùng allocator đếm block và giả lỗi | Coding rule chỉ liệt kê `mlt`, `mlt::core`, `mlt::runtime` làm ví dụ |

## Thiết kế từng lớp

### `raw_allocator.h`
```cpp
#pragma once

#include <cstddef>

namespace mlt::core {

// Memory source for core containers; the runtime plugs in its private heap.
struct RawAllocator {
    void* (*allocate)(std::size_t bytes, void* context);
    void (*deallocate)(void* ptr, void* context);
    void* context;
};

RawAllocator malloc_allocator();

// Returns nullptr on overflow or allocation failure.
void* allocate_zeroed(const RawAllocator& allocator, std::size_t count, std::size_t element_size);

}  // namespace mlt::core
```
`malloc_allocator()` dùng `std::malloc/std::free`, là mặc định cho test và Sprint 1. `allocate_zeroed` kiểm tra tràn `count * element_size`.

### `hash.h`
```cpp
#pragma once

#include <cstdint>

namespace mlt::core {

// MurmurHash3 finalizer; spreads 16-byte aligned addresses over all bits.
inline std::uint64_t mix64(std::uint64_t value) {
    value ^= value >> 33;
    value *= 0xff51afd7ed558ccdULL;
    value ^= value >> 33;
    value *= 0xc4ceb9fe1a85ec53ULL;
    value ^= value >> 33;
    return value;
}

}  // namespace mlt::core
```

### `PtrTable` (C.2)
```cpp
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/raw_allocator.h"

namespace mlt::core {

struct AllocRecord {
    std::size_t size;
    std::uint64_t seq;
    std::uint32_t stack_id;
};

// Open-addressing map from block address to record; not thread-safe.
class PtrTable {
public:
    explicit PtrTable(RawAllocator allocator = malloc_allocator());
    ~PtrTable();
    PtrTable(const PtrTable&) = delete;
    PtrTable& operator=(const PtrTable&) = delete;

    // Returns false for nullptr or when growing fails.
    bool insert(const void* ptr, const AllocRecord& record);
    const AllocRecord* find(const void* ptr) const;
    bool erase(const void* ptr, AllocRecord* removed = nullptr);

    template <class Visitor>
    void for_each(Visitor&& visit) const {
        for (std::size_t index = 0; index < capacity_; ++index) {
            if (slots_[index].key != 0) {
                visit(reinterpret_cast<const void*>(slots_[index].key), slots_[index].record);
            }
        }
    }

    std::size_t size() const { return count_; }
    std::size_t capacity() const { return capacity_; }

private:
    struct Slot {
        std::uintptr_t key;  // 0 marks an empty slot.
        AllocRecord record;
    };

    std::size_t home_of(std::uintptr_t key) const;
    std::size_t probe(std::uintptr_t key) const;
    bool grow();

    RawAllocator allocator_;
    Slot* slots_ = nullptr;
    std::size_t capacity_ = 0;
    std::size_t count_ = 0;
};

}  // namespace mlt::core
```
- Linear probing, `capacity_` luôn là lũy thừa của 2, bắt đầu 1024, load factor ≤ 0.7, cấp bảng **lười** ở lần insert đầu (constructor không cấp phát, an toàn khi làm biến global ở Sprint 2).
- `key == 0` đánh dấu ô trống, nên `insert(nullptr)` trả `false` (C, câu hỏi 2).
- `insert` key đã có thì ghi đè, không tăng `size()`; grow thất bại thì trả `false` và bảng giữ nguyên.
- `erase` dùng backward-shift, không tombstone:
```cpp
bool PtrTable::erase(const void* ptr, AllocRecord* removed) {
    const auto key = reinterpret_cast<std::uintptr_t>(ptr);
    if (key == 0 || capacity_ == 0) {
        return false;
    }
    std::size_t hole = probe(key);
    if (slots_[hole].key != key) {
        return false;
    }
    if (removed != nullptr) {
        *removed = slots_[hole].record;
    }
    const std::size_t mask = capacity_ - 1;
    for (std::size_t next = (hole + 1) & mask; slots_[next].key != 0; next = (next + 1) & mask) {
        // Shift back unless the entry's home lies cyclically in (hole, next].
        const std::size_t home = home_of(slots_[next].key);
        const bool stays = hole <= next ? (hole < home && home <= next) : (hole < home || home <= next);
        if (!stays) {
            slots_[hole] = slots_[next];
            hole = next;
        }
    }
    slots_[hole].key = 0;
    --count_;
    return true;
}
```

### `StackDepot` (C.3.3)
```cpp
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/raw_allocator.h"

namespace mlt::core {

constexpr std::uint32_t max_stack_depth = 64;
constexpr std::uint32_t invalid_stack_id = 0;

struct StackView {
    const void* const* frames;
    std::uint32_t depth;
};

// Append-only store holding each distinct stack once; not thread-safe.
class StackDepot {
public:
    explicit StackDepot(RawAllocator allocator = malloc_allocator());
    ~StackDepot();
    StackDepot(const StackDepot&) = delete;
    StackDepot& operator=(const StackDepot&) = delete;

    // Returns invalid_stack_id for an empty or too deep stack, or on allocation failure.
    std::uint32_t intern(const void* const* frames, std::uint32_t depth);
    // The view stays valid until the next intern call.
    StackView get(std::uint32_t id) const;
    std::uint32_t size() const { return static_cast<std::uint32_t>(entry_count_); }

private:
    struct Entry {
        std::uint64_t hash;
        std::uint32_t first_frame;
        std::uint32_t depth;
    };

    bool matches(const Entry& entry, std::uint64_t hash, const void* const* frames, std::uint32_t depth) const;
    std::size_t find_bucket(std::uint64_t hash, const void* const* frames, std::uint32_t depth) const;
    bool grow_buckets();

    RawAllocator allocator_;
    Entry* entries_ = nullptr;  // Stack id N lives at entries_[N - 1].
    std::size_t entry_count_ = 0;
    std::size_t entry_capacity_ = 0;
    const void** frames_ = nullptr;
    std::size_t frame_count_ = 0;
    std::size_t frame_capacity_ = 0;
    std::uint32_t* buckets_ = nullptr;  // 0 marks an empty bucket, otherwise a stack id.
    std::size_t bucket_capacity_ = 0;
};

}  // namespace mlt::core
```
- Ba mảng: `entries_` (hash, vị trí frame đầu, depth), `frames_` (mọi frame nối liền), `buckets_` (bảng băm chứa stack id, 0 = trống, load factor ≤ 0.5). Chỉ thêm, không xóa.
- Id bắt đầu từ 1; `invalid_stack_id = 0` dùng cho "không chụp stack" (`stack_depth=0`) và lỗi.
- So khớp bằng `hash` + `depth` + `memcmp` frame, nên hai stack trùng hash vẫn ra hai id (không có test riêng, xem "Ngoài phạm vi").
- `hash_frames` là hàm nội bộ trong `stack_depot.cpp` (namespace ẩn danh), gộp các frame bằng `mix64`.
```cpp
std::uint32_t StackDepot::intern(const void* const* frames, std::uint32_t depth) {
    if (frames == nullptr || depth == 0 || depth > max_stack_depth) {
        return invalid_stack_id;
    }
    const std::uint64_t hash = hash_frames(frames, depth);
    if (bucket_capacity_ != 0) {
        const std::uint32_t existing_id = buckets_[find_bucket(hash, frames, depth)];
        if (existing_id != 0) {
            return existing_id;
        }
    }
    if (entry_count_ + 1 >= max_frame_count || frame_count_ + depth > max_frame_count) {
        return invalid_stack_id;
    }
    // Keep bucket load factor at or below 0.5.
    if ((entry_count_ + 1) * 2 > bucket_capacity_ && !grow_buckets()) {
        return invalid_stack_id;
    }
    if (!reserve_array(allocator_, entries_, entry_count_, entry_capacity_, entry_count_ + 1) ||
        !reserve_array(allocator_, frames_, frame_count_, frame_capacity_, frame_count_ + depth)) {
        return invalid_stack_id;
    }
    std::memcpy(frames_ + frame_count_, frames, depth * sizeof(const void*));
    entries_[entry_count_] = {hash, static_cast<std::uint32_t>(frame_count_), depth};
    frame_count_ += depth;
    const auto id = static_cast<std::uint32_t>(++entry_count_);
    place_id(buckets_, bucket_capacity_, hash, id);
    return id;
}
```

### `Stats` (C.4)
```cpp
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace mlt::core {

// Bucket i counts sizes in (2^(i-1), 2^i]; bucket 0 holds sizes 0 and 1.
constexpr std::size_t size_bucket_count = 65;

struct StatsSnapshot {
    std::uint64_t total_allocs;
    std::uint64_t total_frees;
    std::uint64_t live_blocks;
    std::uint64_t live_bytes;
    std::uint64_t peak_bytes;
    std::uint64_t size_histogram[size_bucket_count];
};

// Lock-free counters; a snapshot is not one atomic view.
class Stats {
public:
    void on_alloc(std::size_t size);
    void on_free(std::size_t size);
    StatsSnapshot snapshot() const;

    static std::size_t size_bucket(std::size_t size);

private:
    std::atomic<std::uint64_t> total_allocs_{0};
    std::atomic<std::uint64_t> total_frees_{0};
    std::atomic<std::uint64_t> live_blocks_{0};
    std::atomic<std::uint64_t> live_bytes_{0};
    std::atomic<std::uint64_t> peak_bytes_{0};
    std::atomic<std::uint64_t> size_histogram_[size_bucket_count]{};
};

}  // namespace mlt::core
```
```cpp
std::size_t Stats::size_bucket(std::size_t size) {
    if (size <= 1) {
        return 0;
    }
    unsigned long highest_bit = 0;
    _BitScanReverse64(&highest_bit, size - 1);
    return static_cast<std::size_t>(highest_bit) + 1;
}

void Stats::on_alloc(std::size_t size) {
    total_allocs_.fetch_add(1, relaxed);
    live_blocks_.fetch_add(1, relaxed);
    const std::uint64_t live_bytes = live_bytes_.fetch_add(size, relaxed) + size;
    std::uint64_t peak_bytes = peak_bytes_.load(relaxed);
    // Retry only while the stored peak is still smaller.
    while (live_bytes > peak_bytes && !peak_bytes_.compare_exchange_weak(peak_bytes, live_bytes, relaxed)) {
    }
    size_histogram_[size_bucket(size)].fetch_add(1, relaxed);
}
```
65 bucket vì `size_bucket(SIZE_MAX) == 64`. Dùng `_BitScanReverse64` (C++17, MSVC) như ghi chú ở C.4.3.

### `Aggregator` (C.3.4)
```cpp
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/ptr_table.h"
#include "core/raw_allocator.h"

namespace mlt::core {

struct LeakGroup {
    std::uint32_t stack_id;
    std::uint64_t blocks;
    std::uint64_t bytes;
    std::size_t min_size;
    std::size_t max_size;
    const void* sample;  // Oldest block of the group, for the data dump.
    std::uint64_t sample_seq;
};

// Groups live blocks by stack id for the leak report; not thread-safe.
class Aggregator {
public:
    explicit Aggregator(RawAllocator allocator = malloc_allocator());
    ~Aggregator();
    Aggregator(const Aggregator&) = delete;
    Aggregator& operator=(const Aggregator&) = delete;

    // Accepts stack ids in [0, stack_count] and drops earlier groups.
    bool reset(std::uint32_t stack_count);
    // Returns false when the stack id is out of range.
    bool add(const void* ptr, const AllocRecord& record);
    // Largest bytes first, then most blocks, then lowest stack id.
    void sort_by_bytes();

    std::size_t group_count() const { return group_count_; }
    const LeakGroup& group(std::size_t index) const { return groups_[index]; }
    std::uint64_t total_blocks() const { return total_blocks_; }
    std::uint64_t total_bytes() const { return total_bytes_; }

private:
    void release();

    RawAllocator allocator_;
    std::uint32_t* group_of_stack_ = nullptr;  // Group index + 1; 0 means no group yet.
    LeakGroup* groups_ = nullptr;
    std::size_t stack_slot_count_ = 0;
    std::size_t group_count_ = 0;
    std::uint64_t total_blocks_ = 0;
    std::uint64_t total_bytes_ = 0;
};

}  // namespace mlt::core
```
Cách dùng ở Sprint 3: `aggregator.reset(depot.size()); table.for_each([&](auto ptr, auto& rec) { aggregator.add(ptr, rec); }); aggregator.sort_by_bytes();`. `std::sort` sắp tại chỗ, không cấp phát. Sau khi sort, bảng tra được dựng lại nên `add` tiếp vẫn đúng.

### `Formatter` (J.1.2)
```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace mlt::core {

constexpr std::size_t hex_dump_max_bytes = 16;
// Full 16-byte line plus the terminating NUL.
constexpr std::size_t hex_dump_line_size = 67;

// Appends to a fixed buffer, cuts at capacity, keeps it NUL-terminated, never allocates.
class Formatter {
public:
    Formatter(char* out, std::size_t capacity);

    void put(char ch);
    void put(std::string_view text);
    void put_decimal(std::uint64_t value);
    void put_thousands(std::uint64_t value);
    void put_bytes(std::uint64_t bytes);
    void put_hex_dump(const unsigned char* data, std::size_t length);

    std::size_t length() const { return length_; }

private:
    char* out_;
    std::size_t capacity_;
    std::size_t length_ = 0;
};

}  // namespace mlt::core
```
- `capacity == 0` thì không ghi gì (cho phép `out == nullptr`). Ngược lại luôn còn chỗ cho NUL; phần vượt quá bị cắt, `length()` là số ký tự đã ghi thật.
- Bản nháp có lớp nội bộ `BufferWriter`; lớp đó trở thành chính `Formatter`, nên chỉ còn một chỗ ghi buffer.

Kết quả mẫu (đều có trong test):

| Gọi | Kết quả |
|---|---|
| `put_thousands(1234567)` | `1,234,567` |
| `put_bytes(1536)` / `2516582` / `1048575` | `1.5 KB` / `2.4 MB` / `1.0 MB` (làm tròn nhảy đơn vị) |
| `put_hex_dump` 16 byte | `70 61 72 73 65 64 00 cd  cd cd cd cd cd cd cd cd  parsed..........` |

Ghép một dòng báo cáo ở Sprint 3:
```cpp
char line[512];
Formatter out(line, sizeof(line));
out.put(file_name);
out.put('(');
out.put_decimal(line_number);
out.put("): warning MLT001: ");
out.put_thousands(group.bytes);
out.put(" bytes in ");
out.put_thousands(group.blocks);
out.put(" blocks");
```

```cpp
void Formatter::put_bytes(std::uint64_t bytes) {
    static const char* const unit_names[] = {"B", "KB", "MB", "GB"};
    constexpr std::size_t unit_count = sizeof(unit_names) / sizeof(unit_names[0]);
    if (bytes < 1024) {
        put_decimal(bytes);
        put(" B");
        return;
    }
    std::size_t unit = 1;
    std::uint64_t unit_bytes = 1024;
    while (unit + 1 < unit_count && bytes / 1024 >= unit_bytes) {
        ++unit;
        unit_bytes *= 1024;
    }
    // Integer rounding to one decimal keeps output locale independent.
    std::uint64_t whole = bytes / unit_bytes;
    std::uint64_t tenths = ((bytes % unit_bytes) * 10 + unit_bytes / 2) / unit_bytes;
    if (tenths == 10) {
        ++whole;
        tenths = 0;
    }
    if (whole == 1024 && unit + 1 < unit_count) {
        ++unit;
        whole = 1;
    }
    put_decimal(whole);
    put('.');
    put(static_cast<char>('0' + tenths));
    put(' ');
    put(unit_names[unit]);
}
```

### `option_parser` (J.4)
```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace mlt::core {

enum class ReportFormat { text, msbuild };
enum class ColorMode { automatic, never, always };

struct Options {
    bool enabled = true;
    std::uint32_t stack_depth = 16;
    std::uint32_t max_groups = 50;
    std::uint64_t min_bytes = 0;
    ReportFormat report = ReportFormat::text;
    bool debugger_output = true;
    ColorMode color = ColorMode::automatic;
    int exitcode = 0;
    std::uint64_t break_on_alloc = 0;
    bool hook_system_modules = false;
    bool quiet = false;
};

enum class OptionStatus { ok, missing_equals, unknown_key, invalid_value };

struct OptionError {
    OptionStatus status;
    std::string_view key;
    std::string_view value;
};

using OptionErrorFn = void (*)(const OptionError& error, void* context);

// Leaves the option unchanged unless the result is ok.
OptionStatus set_option(Options& options, std::string_view key, std::string_view value);
// Parses "k=v:k=v", applies every valid pair, and returns the number of bad items.
std::size_t parse_options(std::string_view text, Options& options, OptionErrorFn on_error = nullptr,
                          void* context = nullptr);

}  // namespace mlt::core
```
- Tách theo `:`, mục rỗng bỏ qua, không trim khoảng trắng, key lặp thì giá trị sau thắng.
- Số dùng `std::from_chars` (không locale, không cấp phát), vượt khoảng thì `invalid_value` và giữ nguyên giá trị cũ. Chỉ `exitcode` nhận dấu `-`; không option nào nhận dấu `+`.
- Bool nhận `1/true/yes` và `0/false/no`, đúng chữ thường. `color` nhận `auto` hoặc một giá trị bool (`1` = `always`, `0` = `never`).
- Áp dụng mọi cặp hợp lệ, gọi callback cho từng mục lỗi, trả về số mục lỗi.

## Sửa CMake

`src/core/CMakeLists.txt`:
```diff
-add_library(mlt_core STATIC version.cpp)
+add_library(mlt_core STATIC
+  aggregator.cpp
+  formatter.cpp
+  option_parser.cpp
+  ptr_table.cpp
+  raw_allocator.cpp
+  stack_depot.cpp
+  stats.cpp
+  version.cpp)
```
`tests/CMakeLists.txt`:
```diff
-add_executable(mlt_unit_tests unit/version_test.cpp)
+add_executable(mlt_unit_tests
+  unit/aggregator_test.cpp
+  unit/formatter_test.cpp
+  unit/option_parser_test.cpp
+  unit/ptr_table_test.cpp
+  unit/stack_depot_test.cpp
+  unit/stats_test.cpp
+  unit/version_test.cpp)
```
`CHANGELOG.md` thêm dưới `## [Unreleased]`: `- mlt_core: PtrTable, StackDepot, Stats, Aggregator, Formatter, option parser`.
`README.md` đổi dòng trạng thái thành `Sprint 1 — lõi mlt_core, chưa có hook`.

## Test tầng 1 (51 test mới + 1 test cũ = 52)

| File | Test | Kiểm tra |
|---|---|---|
| `ptr_table_test.cpp` (11) | InsertThenFind, FindMissingReturnsNull, RejectsNullPointer, InsertExistingOverwrites, EraseReturnsRemovedRecord, **EraseTwiceFailsSecondTime**, **GrowKeepsAllEntries** (20.000 entry), ForEachVisitsEveryEntryOnce, **RandomOperationsMatchReference** (200.000 thao tác ngẫu nhiên so với `std::unordered_map`, seed cố định), UsesAllocatorAndFreesEverything, AllocationFailureKeepsTableUsable | Biên: bảng grow, xóa lần 2, backward-shift qua cụm và vòng quanh cuối mảng, allocator lỗi |
| `stack_depot_test.cpp` (9) | SameFramesGiveSameId, DifferentFramesGiveDifferentIds, PrefixIsDistinctStack, GetReturnsStoredFrames, RejectsEmptyAndTooDeepStacks, GetInvalidIdReturnsEmptyView, GrowKeepsEveryStack (5.000 stack, có va chạm bucket), AllocationFailureReturnsInvalidId, UsesAllocatorAndFreesEverything | Biên: depth 0 / 65, va chạm bucket |
| `stats_test.cpp` (5) | CountsAllocsAndFrees, PeakKeepsMaximumLiveBytes, SizeBucketBoundaries (0, 1, 2, 3, 4, 16, 17, `SIZE_MAX`), HistogramCountsAllocationsOnly, ConcurrentUpdatesAreExact (8 thread × 100.000 vòng) | Peak, histogram, atomic |
| `aggregator_test.cpp` (7) | GroupsBlocksByStack, SortsByBytesDescending, TieBreaksByBlocksThenStackId, TracksSizeRangeAndOldestSample, AddAfterSortJoinsExistingGroup, RejectsStackIdOutOfRange, ResetDropsGroupsAndFreesMemory | Gom nhóm, sắp xếp tất định |
| `formatter_test.cpp` (8) | ThousandsSeparators (tới `UINT64_MAX`), TruncatesToCapacity (kể cả capacity 0), BytesPickUnit, BytesRoundingCarriesToNextUnit, HexDumpFullLine, HexDumpShortLineKeepsAsciiColumn, HexDumpCapsAtSixteenBytes, AppendsPiecesIntoOneLine | Buffer cố định, cắt an toàn, ghép nhiều mảnh |
| `option_parser_test.cpp` (11) | DefaultsMatchPlan, ParsesEveryKey, **ReportsUnknownKey** (`colour`), **ReportsInvalidValueAndKeepsDefault**, RejectsOutOfRangeNumbers (`stack_depth=65`, `exitcode` vượt `int`), ReportsItemWithoutEquals, AppliesValidPairsDespiteErrors, IgnoresEmptyItemsAndLastValueWins, ParsesEnumValues, AcceptsBoolSpellings (`true/yes/false/no`, từ chối `TRUE`), AcceptsNegativeExitcode | Option sai, cách viết bool, exitcode âm |

Không test nào dùng temp dir, không `GTEST_SKIP`. Ví dụ helper dùng chung:
```cpp
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>

#include "core/raw_allocator.h"

namespace mlt::test {

// Counts live blocks and fails on demand.
struct CountingAllocator {
    std::size_t live_blocks = 0;
    std::size_t total_allocations = 0;
    bool should_fail = false;

    core::RawAllocator raw() { return {&allocate, &deallocate, this}; }

    static void* allocate(std::size_t bytes, void* context) {
        auto* self = static_cast<CountingAllocator*>(context);
        if (self->should_fail) {
            return nullptr;
        }
        ++self->live_blocks;
        ++self->total_allocations;
        return std::malloc(bytes);
    }

    static void deallocate(void* ptr, void* context) {
        --static_cast<CountingAllocator*>(context)->live_blocks;
        std::free(ptr);
    }
};

// Distinct 16-byte aligned addresses that are never dereferenced.
inline const void* fake_ptr(std::size_t index) {
    return reinterpret_cast<const void*>(std::uintptr_t{0x10000} + index * 16);
}

}  // namespace mlt::test
```

## Kết quả kiểm chứng trước (bản nháp, ngoài repo)
Code và test ở trên đã được viết đủ trong thư mục nháp, build trên **Linux g++ 9.4** (C++17) với `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror` cho `mlt_core`, chạy dưới **ASan + UBSan**: **49/49 PASS**, không cảnh báo. `_BitScanReverse64` được thay tạm bằng shim `__builtin_clzll` chỉ trong bản nháp.

**Chưa kiểm chứng:** build MSVC `/W4 /permissive-` và CTest trên Windows (máy hiện tại không có MSVC). ThreadSanitizer không chạy được trên máy này.

**Đã cũ sau lần chốt 2026-11-28:** bản nháp vẫn dùng `StackHashFn`, formatter dạng hàm tự do và option dạng giữ chặt. Ba phần này phải viết lại, nên con số 49/49 ở trên không còn áp dụng cho chúng.

## Lệnh build và test
```bash
git checkout feat/core-data-structures
git rebase develop                     # sau khi fix/source-layout đã merge

cmake --preset msvc                    # chỉ khi build dir chưa configure; bạn tự chạy
cmake --build --preset debug -j 8
ctest --preset debug
cmake --build --preset release -j 8
ctest --preset release
```

## Việc của bạn
- Merge `fix/source-layout` trước, rồi rebase `feat/core-data-structures` lên `develop`.
- Chạy build/test trên Windows, báo lại nếu có warning `/W4`.
- Commit gợi ý: `feat: add core data structures for leak tracking`. Push và tạo MR vào `develop`.

## Definition of Done
- [ ] Build Debug và Release không có warning với `/W4`.
- [ ] `ctest --preset debug` chạy 52 test, tất cả PASS, không skip.
- [ ] Có dòng tương ứng trong `CHANGELOG.md`.

## Rủi ro
| Rủi ro | Cách xử lý |
|---|---|
| MSVC `/W4` báo warning mà g++ không báo (ví dụ C4244, C4267) | Đã chạy `-Wconversion -Wsign-conversion` để bắt phần lớn trường hợp; còn sót thì sửa trong cùng nhánh |
| `PtrTable::grow` chép toàn bộ bảng, không thread-safe | Đúng phạm vi Sprint 1. Sprint 2 bọc bằng shard + SRWLOCK, Sprint 4 xét reserve bằng `VirtualAlloc` |
| Con trỏ trong `StackView` hết hạn khi `intern` grow mảng | Đã ghi trong header; Sprint 3 chỉ đọc depot khi báo cáo, đã giữ lock |
| Dấu `:` trong `MLT_OPTIONS` đụng đường dẫn Windows nếu sau này thêm `out=D:\...` | Hiện không có option đường dẫn. Ghi vào backlog nếu thêm `out` |
| Test `ConcurrentUpdatesAreExact` chạy chậm | Đo được 83 ms (Debug + ASan) trên máy nháp |
