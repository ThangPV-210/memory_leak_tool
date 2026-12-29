extern "C" __declspec(dllimport) int __cdecl _o__execute_onexit_table(void* table);

// Takes the place of the import in the DLL startup, as in a DLL that is linked to the wrappers.
extern "C" int __cdecl _execute_onexit_table(void* table) {
    return _o__execute_onexit_table(table);
}
