#include "core/error_log.h"

namespace mlt::core {

namespace {

bool same_place(const MemoryError& lhs, const MemoryError& rhs) {
    return lhs.code == rhs.code && lhs.form == rhs.form && lhs.stack_id == rhs.stack_id &&
           lhs.caller == rhs.caller;
}

}  // namespace

bool ErrorLog::add(const MemoryError& error) {
    ++total_count_;
    for (std::size_t index = 0; index < size_; ++index) {
        if (same_place(errors_[index], error)) {
            ++errors_[index].count;
            return false;
        }
    }
    if (size_ == max_logged_errors) {
        ++dropped_count_;
        return false;
    }
    errors_[size_] = error;
    errors_[size_].count = 1;
    ++size_;
    return true;
}

}  // namespace mlt::core
