// Stands in for the DbgHelp files a program brings along; mlt must neither load nor hide them.
extern "C" __declspec(dllexport) int is_own_copy() { return 1; }
