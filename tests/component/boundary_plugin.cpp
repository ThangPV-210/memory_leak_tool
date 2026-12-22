// Built without mlt::new, so its new and delete reach mlt as plain malloc and free.
extern "C" __declspec(dllexport) int* plugin_new_number() { return new int(3); }

extern "C" __declspec(dllexport) void plugin_delete_number(int* number) { delete number; }
