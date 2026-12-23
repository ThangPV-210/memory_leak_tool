// Built twice at one fixed address; the names tell which PDB a frame came from.
extern "C" __declspec(dllexport) __declspec(noinline) int plugin_call(void (*callback)()) {
#ifdef SECOND_PLUGIN
    // Shifts the return address below away from the one in the first plugin.
    static volatile int shift[16];
    for (int index = 0; index < 16; ++index) {
        shift[index] = index * 3 + shift[(index + 5) % 16];
    }
#endif
    callback();
    return 1;
}
