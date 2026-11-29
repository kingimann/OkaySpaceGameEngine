/* OkayLink compatibility test: a DLL. dll_twice and dll_counter are exported with __declspec(dllexport) (the compiler
   writes /EXPORT into .drectve); dll_plus is exported by the .def file or /EXPORT on the command line. */
__declspec(dllexport) int dll_twice(int x) { return 2 * x; }
__declspec(dllexport) int dll_counter = 40;
int dll_plus(int x) { return x + 1; }
