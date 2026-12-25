#include "runtime/stub_patch.h"

#include <windows.h>

#include <gtest/gtest.h>

#include <atomic>
#include <cstring>
#include <iterator>
#include <string>

using mlt::runtime::PatchState;
using mlt::runtime::StubPatch;

namespace {

constexpr std::size_t stub_size = 32;
constexpr LONG invalid_handle_status = static_cast<LONG>(0xC0000008);
const HANDLE unknown_handle = reinterpret_cast<HANDLE>(0x7770);

using TerminateFn = LONG(NTAPI*)(HANDLE, LONG);

LONG NTAPI fake_relay(HANDLE, LONG status) { return status + 1; }

// Every test patches a copy of the stub, never the one in ntdll.
struct StubPatchTest : testing::Test {
    unsigned char* stub = static_cast<unsigned char*>(
        VirtualAlloc(nullptr, stub_size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    StubPatch patch;

    StubPatchTest() {
        const FARPROC original =
            GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtTerminateProcess");
        std::memcpy(stub, reinterpret_cast<const void*>(original), stub_size);
    }
    ~StubPatchTest() override { VirtualFree(stub, 0, MEM_RELEASE); }

    std::string code() const { return {reinterpret_cast<const char*>(stub), stub_size}; }
    void prepare() { patch.prepare(stub, reinterpret_cast<const void*>(&fake_relay)); }
    PatchState apply() {
        prepare();
        return patch.apply();
    }
    LONG call(LONG status) { return reinterpret_cast<TerminateFn>(stub)(unknown_handle, status); }
};

}  // namespace

TEST_F(StubPatchTest, SendsCallsToTheRelay) {
    ASSERT_EQ(call(5), invalid_handle_status);
    EXPECT_EQ(apply(), PatchState::set);
    EXPECT_EQ(call(5), 6);
}

TEST_F(StubPatchTest, KeepsTheBytesThatAnotherThreadMayStillRun) {
    const std::string before = code();
    ASSERT_EQ(apply(), PatchState::set);
    EXPECT_EQ(code().substr(2, 22), before.substr(2, 22));
}

TEST_F(StubPatchTest, GivesThePageItsProtectionBack) {
    DWORD old_protect = 0;
    ASSERT_TRUE(VirtualProtect(stub, stub_size, PAGE_EXECUTE_READ, &old_protect));
    ASSERT_EQ(apply(), PatchState::set);
    MEMORY_BASIC_INFORMATION page{};
    ASSERT_NE(VirtualQuery(stub, &page, sizeof(page)), 0u);
    EXPECT_EQ(page.Protect, static_cast<DWORD>(PAGE_EXECUTE_READ));
}

TEST_F(StubPatchTest, PreparingChangesNoCode) {
    const std::string before = code();
    prepare();
    EXPECT_EQ(code(), before);
    EXPECT_EQ(call(5), invalid_handle_status);
    EXPECT_EQ(patch.apply(), PatchState::set);
}

TEST_F(StubPatchTest, LeavesCodeAloneThatChangedAfterPreparing) {
    prepare();
    stub[0] ^= 0x40;
    const std::string before = code();
    EXPECT_EQ(patch.apply(), PatchState::unknown_code);
    EXPECT_EQ(code(), before);
}

TEST_F(StubPatchTest, LeavesUnknownCodeAlone) {
    // All but the two bytes of the system call number must match.
    for (std::size_t index = 0; index < stub_size; ++index) {
        if (index == 4 || index == 5) {
            continue;
        }
        stub[index] ^= 0x40;
        const std::string before = code();
        StubPatch fresh_patch;
        fresh_patch.prepare(stub, reinterpret_cast<const void*>(&fake_relay));
        EXPECT_EQ(fresh_patch.apply(), PatchState::unknown_code) << "byte " << index;
        EXPECT_EQ(code(), before) << "byte " << index;
        stub[index] ^= 0x40;
    }
}

TEST_F(StubPatchTest, RemembersThatTheFirstTryFailed) {
    stub[0] ^= 0x40;
    ASSERT_EQ(apply(), PatchState::unknown_code);
    stub[0] ^= 0x40;
    EXPECT_EQ(patch.apply(), PatchState::unknown_code);
    EXPECT_EQ(call(5), invalid_handle_status);
}

TEST_F(StubPatchTest, RemembersThatTheFirstTryWorked) {
    ASSERT_EQ(apply(), PatchState::set);
    EXPECT_EQ(patch.apply(), PatchState::set);
    EXPECT_EQ(call(5), 6);
}

TEST_F(StubPatchTest, IsSafeWhileOtherThreadsRunTheStub) {
    struct Hammer {
        const StubPatchTest* test;
        std::atomic<bool> stop{false};
        std::atomic<int> wrong_results{0};
    } hammer{this};
    const auto run = [](void* context) -> DWORD {
        auto& shared = *static_cast<Hammer*>(context);
        while (!shared.stop) {
            const LONG result = reinterpret_cast<TerminateFn>(shared.test->stub)(unknown_handle, 5);
            if (result != invalid_handle_status && result != 6) {
                ++shared.wrong_results;
            }
        }
        return 0;
    };
    HANDLE threads[2];
    for (HANDLE& thread : threads) {
        thread = CreateThread(nullptr, 0, run, &hammer, 0, nullptr);
    }
    Sleep(20);
    EXPECT_EQ(apply(), PatchState::set);
    Sleep(20);
    hammer.stop = true;
    WaitForMultipleObjects(static_cast<DWORD>(std::size(threads)), threads, TRUE, INFINITE);
    for (HANDLE thread : threads) {
        CloseHandle(thread);
    }
    EXPECT_EQ(hammer.wrong_results, 0);
}
