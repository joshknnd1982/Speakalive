/* test_ofnsize.c - confirm the OPENFILENAMEA size we now pass (the pre-IE5
 * VERSION_400 size, which Win98's comdlg32 accepts) is smaller than the full
 * sizeof (the IE5/Win2000 size, which Win98 rejects). */
#include <windows.h>
#include <commdlg.h>

static void Out(const char *s){ DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &w, NULL); }

void __cdecl WinMainCRTStartup(void){
    char b[160];
    wsprintfA(b, "sizeof(OPENFILENAMEA)          = %u  (IE5/Win2000 size)\n",
              (unsigned)sizeof(OPENFILENAMEA)); Out(b);
    wsprintfA(b, "OPENFILENAME_SIZE_VERSION_400  = %u  (pre-IE5 size, used now)\n",
              (unsigned)OPENFILENAME_SIZE_VERSION_400); Out(b);
    if (OPENFILENAME_SIZE_VERSION_400 < sizeof(OPENFILENAMEA))
        Out("RESULT: PASS - the value-400 size is smaller, so Win98 will accept it\n");
    else
        Out("RESULT: FAIL - sizes are equal; the fix changes nothing\n");
    ExitProcess(OPENFILENAME_SIZE_VERSION_400 < sizeof(OPENFILENAMEA) ? 0 : 1);
}
