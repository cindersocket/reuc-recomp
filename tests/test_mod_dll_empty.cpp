// A DLL that exports nothing a mod needs.
#ifdef _WIN32
#include <windows.h>
BOOL WINAPI DllMain(HINSTANCE, DWORD, LPVOID) { return TRUE; }
#else
int uc_test_nothing;
#endif
