#include <cstdlib>

#include "scenario.h"

#ifdef _DEBUG
namespace {

void* reserve_block = nullptr;

// The debug CRT calls this inside its free, so the free here is a hook nested in a hook.
int release_reserve_in_free_hook(int alloc_type, void*, std::size_t, int block_type, long,
                                 const unsigned char*, int) {
    if (alloc_type == _HOOK_FREE && block_type != _CRT_BLOCK && reserve_block != nullptr) {
        void* const block = reserve_block;
        reserve_block = nullptr;
        std::free(block);
    }
    return 1;
}

}  // namespace
#endif

int main() {
#ifdef _DEBUG
    reserve_block = std::malloc(48);
    void* const trigger_block = std::malloc(16);
    _CrtSetAllocHook(&release_reserve_in_free_hook);
    std::free(trigger_block);
    _CrtSetAllocHook(nullptr);
    mlt::test::check(reserve_block == nullptr, "free hook ran");
    mlt_report();
#else
    mlt::test::check(false, "needs the debug CRT alloc hook");
#endif
    return mlt::test::finish();
}
