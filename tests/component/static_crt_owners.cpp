#include <windows.h>

#include <direct.h>

#include <clocale>
#include <cstdlib>
#include <exception>
#include <locale>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "scenario.h"

// Built with /MT. check_owners.cmake reads the marks: "leak N" is a block of N bytes that the
// report must locate at this line, "leak any" some blocks of any size, "moved N" a block that a
// release build locates at the caller, "lost N" one that it cannot be sure of, as no user frame is
// left, and "release N" one that the debug heap counts as its own.
namespace {

constexpr std::size_t max_kept = 32;
void* volatile kept[max_kept];

void keep_in(std::size_t slot, void* block) { kept[slot] = block; }

template <std::size_t size>
struct Block {
    char data[size];
};

struct GlobalOwner {
    __declspec(noinline) GlobalOwner() { keep_in(0, new Block<2001>); }  // leak 2001
};
GlobalOwner global_owner;

struct ThreadOwner {
    __declspec(noinline) ThreadOwner() { keep_in(1, std::malloc(2002)); }  // leak 2002
};
thread_local ThreadOwner thread_owner;

struct AtExitOwner {
    __declspec(noinline) ~AtExitOwner() { keep_in(2, std::malloc(2003)); }  // leak 2003
};
AtExitOwner at_exit_owner;

// The release build turns this call into a jump.
__declspec(noinline) void* wrapped_malloc(std::size_t size) {
    return std::malloc(size);
}  // moved 2016

struct WithNew {
    __declspec(noinline) static void* operator new(std::size_t size) {
        void* const block = std::malloc(size);  // leak 2005
        keep_in(15, block);
        return block;
    }
    static void operator delete(void* block) { std::free(block); }
    char data[2005];
};

int compare_and_leak(const void*, const void*) {
    static bool has_leaked = false;
    if (!has_leaked) {
        has_leaked = true;
        keep_in(3, std::malloc(2006));  // leak 2006
    }
    return 0;
}

#pragma warning(push)
#pragma warning(disable : 6031 4834)
// The locale code of the CRT calls this through a pointer, and only its own frame is left.
struct JumpingFacet : std::locale::facet {
    static std::locale::id id;
    void __CLR_OR_THIS_CALL _Incref() noexcept override {
        std::malloc(2007);  // lost 2007
    }
    std::locale::facet* __CLR_OR_THIS_CALL _Decref() noexcept override { return nullptr; }
};
#pragma warning(pop)
std::locale::id JumpingFacet::id;

void leak_from_crt_functions() {
    const std::string text(2007, 'a');
    const std::wstring wide_text(1003, L'a');
    keep_in(4, _strdup(text.c_str()));          // leak 2008
    keep_in(5, _wcsdup(wide_text.c_str()));     // leak 2008
    keep_in(6, _getcwd(nullptr, 2009));         // leak 2009
    keep_in(7, _fullpath(nullptr, "a", 2010));  // leak any
    keep_in(8, _create_locale(LC_ALL, "C"));    // release any
    static JumpingFacet facet;
    std::locale with_facet(std::locale::classic(), &facet);
}

__declspec(noinline) void leak_from_containers() {
    auto* const values = new std::vector<char>;  // leak any
    values->reserve(2011);                       // leak 2011
    keep_in(9, values);
    auto made = std::make_unique<Block<2012>>();  // leak 2012
    keep_in(10, made.release());
}

}  // namespace

int main() {
    keep_in(11, std::malloc(2013));                    // leak 2013
    keep_in(12, std::calloc(2, 1007));                 // leak 2014
    keep_in(13, std::realloc(std::malloc(10), 2015));  // leak 2015
    keep_in(14, wrapped_malloc(2016));
    keep_in(18, new WithNew);
    keep_in(16, HeapAlloc(GetProcessHeap(), 0, 2017));  // leak 2017
    keep_in(17, ::operator new(2018));                  // leak 2018
    int numbers[] = {2, 1};
    std::qsort(numbers, 2, sizeof(int), &compare_and_leak);
    std::thread([] { static_cast<void>(&thread_owner); }).join();
    leak_from_crt_functions();
    leak_from_containers();
    return mlt::test::finish();
}
