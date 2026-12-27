#include "core/block_kind.h"

namespace mlt::core {

namespace {

ReleaseForm delete_form_of(BlockKind kind) {
    switch (kind) {
        case BlockKind::new_array:
            return ReleaseForm::delete_array;
        case BlockKind::aligned_new_scalar:
            return ReleaseForm::aligned_delete_scalar;
        case BlockKind::aligned_new_array:
            return ReleaseForm::aligned_delete_array;
        case BlockKind::new_scalar:
        case BlockKind::malloc_block:
        case BlockKind::aligned_malloc_block:
        case BlockKind::debug_malloc_block:
        case BlockKind::heap_block:
            break;
    }
    return ReleaseForm::delete_scalar;
}

}  // namespace

bool is_aligned(BlockKind kind) {
    return kind == BlockKind::aligned_malloc_block || kind == BlockKind::aligned_new_scalar ||
           kind == BlockKind::aligned_new_array;
}

bool is_aligned(ReleaseForm form) {
    return form == ReleaseForm::aligned_free_call || form == ReleaseForm::aligned_realloc_call ||
           form == ReleaseForm::aligned_delete_scalar || form == ReleaseForm::aligned_delete_array;
}

bool is_operator_new(BlockKind kind) { return kind >= BlockKind::new_scalar; }

bool is_operator_delete(ReleaseForm form) { return form >= ReleaseForm::delete_scalar; }

bool uses_heap_api(BlockKind kind, ReleaseForm form) {
    return kind == BlockKind::heap_block || form == ReleaseForm::heap_free_call ||
           form == ReleaseForm::heap_realloc_call;
}

PairStatus check_pair(BlockKind kind, ReleaseForm form) {
    if (is_operator_new(kind) && is_operator_delete(form)) {
        return delete_form_of(kind) == form ? PairStatus::match : PairStatus::mismatch;
    }
    if (is_aligned(kind) != is_aligned(form)) {
        return PairStatus::mismatch;
    }
    if (kind == BlockKind::debug_malloc_block) {
        return PairStatus::match;
    }
    return is_operator_new(kind) == is_operator_delete(form) ? PairStatus::match
                                                             : PairStatus::ambiguous;
}

const char* name_of(BlockKind kind) {
    switch (kind) {
        case BlockKind::malloc_block:
            return "malloc";
        case BlockKind::aligned_malloc_block:
            return "_aligned_malloc";
        case BlockKind::debug_malloc_block:
            return "_malloc_dbg";
        case BlockKind::heap_block:
            return "HeapAlloc";
        case BlockKind::new_scalar:
            return "new";
        case BlockKind::new_array:
            return "new[]";
        case BlockKind::aligned_new_scalar:
            return "aligned new";
        case BlockKind::aligned_new_array:
            return "aligned new[]";
    }
    return "";
}

const char* name_of(ReleaseForm form) {
    switch (form) {
        case ReleaseForm::free_call:
            return "free";
        case ReleaseForm::realloc_call:
            return "realloc";
        case ReleaseForm::aligned_free_call:
            return "_aligned_free";
        case ReleaseForm::aligned_realloc_call:
            return "_aligned_realloc";
        case ReleaseForm::heap_free_call:
            return "HeapFree";
        case ReleaseForm::heap_realloc_call:
            return "HeapReAlloc";
        case ReleaseForm::delete_scalar:
            return "delete";
        case ReleaseForm::delete_array:
            return "delete[]";
        case ReleaseForm::aligned_delete_scalar:
            return "aligned delete";
        case ReleaseForm::aligned_delete_array:
            return "aligned delete[]";
    }
    return "";
}

}  // namespace mlt::core
