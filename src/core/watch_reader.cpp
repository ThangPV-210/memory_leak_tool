#include "core/watch_reader.h"

#include <cstring>
#include <type_traits>

#include "core/stack_depot.h"

namespace mlt::core {

namespace {

// Takes values off the front of the payload; false when too little is left.
class PayloadReader {
public:
    explicit PayloadReader(std::string_view payload) : rest_(payload) {}

    template <class Value>
    bool take(Value& value) {
        static_assert(std::is_trivially_copyable_v<Value>);
        return take_bytes(&value, sizeof(value));
    }

    // Checks the size first, so a wrong count cannot allocate more than the payload holds.
    template <class List>
    bool take_list(List& list, std::size_t count) {
        constexpr std::size_t item_size = sizeof(typename List::value_type);
        if (count > rest_.size() / item_size) {
            return false;
        }
        list.resize(count);
        return take_bytes(list.data(), count * item_size);
    }

    bool is_empty() const { return rest_.empty(); }

private:
    bool take_bytes(void* out, std::size_t count) {
        if (count > rest_.size()) {
            return false;
        }
        if (count != 0) {
            std::memcpy(out, rest_.data(), count);
            rest_.remove_prefix(count);
        }
        return true;
    }

    std::string_view rest_;
};

bool read_modules(PayloadReader& reader, WatchScan& scan) {
    for (std::uint32_t index = 0; index < scan.head.module_count; ++index) {
        WatchModuleHead head{};
        WatchModule module{};
        if (!reader.take(head) || !reader.take_list(module.path, head.path_length)) {
            return false;
        }
        module.base = head.base;
        module.size = head.size;
        scan.modules.push_back(std::move(module));
    }
    return true;
}

bool read_stacks(PayloadReader& reader, WatchScan& scan) {
    for (std::uint32_t index = 0; index < scan.head.stack_count; ++index) {
        WatchStackHead head{};
        WatchStack stack{};
        if (!reader.take(head) || head.depth > max_stack_depth ||
            !reader.take_list(stack.frames, head.depth)) {
            return false;
        }
        stack.stack_id = head.stack_id;
        scan.stacks.push_back(std::move(stack));
    }
    return true;
}

template <class Value>
bool read_whole(std::string_view payload, Value& value) {
    PayloadReader reader(payload);
    return reader.take(value) && reader.is_empty();
}

}  // namespace

bool read_hello(std::string_view payload, WatchHello& hello) {
    // A later version may send more.
    return PayloadReader(payload).take(hello);
}

bool read_stats(std::string_view payload, WatchStats& stats) { return read_whole(payload, stats); }

bool read_scan(std::string_view payload, WatchScan& scan) {
    scan = {};
    PayloadReader reader(payload);
    return reader.take(scan.head) && read_modules(reader, scan) && read_stacks(reader, scan) &&
           reader.take_list(scan.groups, scan.head.group_count) && reader.is_empty();
}

}  // namespace mlt::core
