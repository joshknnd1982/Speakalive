/* test_bst9x.c - step-by-step diagnostic for the BestSpeech back-end, meant to
 * be run on the machine that is failing (Windows 95/98 in particular).
 *
 * Speakalive can only say "the selected voice was unable to handle this text",
 * which is main.c's message for BS_Speak() returning FALSE.  That covers two
 * unrelated causes, and every failure further in - LoadLibrary, the IAT patch,
 * bstCreate, TtsWav - is currently silent.  This walks the whole sequence in
 * order and prints the result and GetLastError for each step, so the first
 * FAIL line names the real problem.
 *
 * Output goes to the console and to bst9x.log beside this executable.
 *
 * IMPORTANT: link this with the same PE subsystem patch build.bat applies
 * (tools\patch_pe.ps1 -Major 4 -Minor 0), or it will not launch on 95/98 at
 * all - modern link.exe stamps subsystem 6.0 and the 9x loader refuses it.
 */
#include <windows.h>
#include <mmsystem.h>

#define BST_BIT_DEPTH_SETTING 4097
#define WM_REL_BUF (WM_USER + 1)

int _fltused = 0x9875;
#pragma function(memset, memcpy)
void *__cdecl memset(void *d,int v,size_t n){ unsigned char*p=(unsigned char*)d; while(n--)*p++=(unsigned char)v; return d; }
void *__cdecl memcpy(void *d,const void *s,size_t n){ unsigned char*a=(unsigned char*)d; const unsigned char*b=(const unsigned char*)s; while(n--)*a++=*b++; return d; }

static HANDLE g_log = INVALID_HANDLE_VALUE;

static void Out(const char *s)
{
    DWORD w;
    WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &w, NULL);
    if (g_log != INVALID_HANDLE_VALUE) WriteFile(g_log, s, lstrlenA(s), &w, NULL);
}
static void Line(const char *s) { Out(s); Out("\r\n"); }

/* "  step .................. OK" / "FAIL (err N)" */
static void Step(const char *what, int ok, DWORD err)
{
    char b[256];
    if (ok) wsprintfA(b, "  %-34s OK\r\n", what);
    else    wsprintfA(b, "  %-34s ** FAIL **  GetLastError=%lu\r\n", what, (unsigned long)err);
    Out(b);
}
static void Info(const char *fmt, const char *a) { char b[512]; wsprintfA(b, fmt, a); Out(b); }
static void InfoN(const char *fmt, long n) { char b[256]; wsprintfA(b, fmt, n); Out(b); }

/* ---- engine ABI ------------------------------------------------------- */
typedef int  (__cdecl *PFN_bstCreate)(long **tts);
typedef int  (__cdecl *PFN_TtsWav)(long *tts, void *user, const char *text);
typedef void (__cdecl *PFN_bstRelBuf)(long *tts);
typedef void (__cdecl *PFN_bstClose)(long *tts);
typedef void (__cdecl *PFN_bstDestroy)(void);
typedef void (__cdecl *PFN_bstSetParams)(long *tts, int id, int val);

static PFN_bstCreate    bstCreate;
static PFN_TtsWav       TtsWav;
static PFN_bstRelBuf    bstRelBuf;
static PFN_bstClose     bstClose;
static PFN_bstDestroy   bstDestroy;
static PFN_bstSetParams bstSetParams;
static long            *g_tts;
static HWND             g_msgWin;
static DWORD            g_bytes, g_writes;

static MMRESULT WINAPI MyOpen(LPHWAVEOUT o, UINT d, LPCWAVEFORMATEX f, DWORD_PTR c, DWORD_PTR i, DWORD fl)
{ (void)d;(void)c;(void)i;(void)fl;(void)f; if (o) *o = (HWAVEOUT)&g_bytes; return MMSYSERR_NOERROR; }
static MMRESULT WINAPI MyPrep(HWAVEOUT h, WAVEHDR *w, UINT s){ (void)h;(void)w;(void)s; return MMSYSERR_NOERROR; }
static MMRESULT WINAPI MyWrite(HWAVEOUT h, WAVEHDR *w, UINT s)
{
    (void)h; (void)s;
    PostMessageA(g_msgWin, WM_REL_BUF, 0, 0);
    g_writes++;
    if (w) g_bytes += w->dwBufferLength;
    return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI MyUnprep(HWAVEOUT h, WAVEHDR *w, UINT s){ (void)h;(void)w;(void)s; return MMSYSERR_NOERROR; }
static MMRESULT WINAPI MyReset(HWAVEOUT h){ (void)h; return MMSYSERR_NOERROR; }
static MMRESULT WINAPI MyClose(HWAVEOUT h){ (void)h; return MMSYSERR_NOERROR; }

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_REL_BUF) { if (bstRelBuf && g_tts) bstRelBuf(g_tts); return 0; }
    return DefWindowProcA(h, m, wp, lp);
}

/* Reasons a patch attempt can fail, so 9x can be told apart from "not found". */
#define PAT_OK        0
#define PAT_NOIMPORT  1
#define PAT_NOTFOUND  2
#define PAT_PROTECT   3

static int PatchIat(HMODULE mod, const char *dllName, const char *fn, void *repl, DWORD *err)
{
    BYTE *base = (BYTE *)mod;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt;
    IMAGE_IMPORT_DESCRIPTOR *imp;
    DWORD rva;

    *err = 0;
    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return PAT_NOIMPORT;
    nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return PAT_NOIMPORT;
    rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!rva) return PAT_NOIMPORT;

    for (imp = (IMAGE_IMPORT_DESCRIPTOR *)(base + rva); imp->Name; imp++) {
        IMAGE_THUNK_DATA *names, *iat;
        if (lstrcmpiA((const char *)(base + imp->Name), dllName) != 0) continue;
        names = (IMAGE_THUNK_DATA *)(base + (imp->OriginalFirstThunk ?
                                             imp->OriginalFirstThunk : imp->FirstThunk));
        iat   = (IMAGE_THUNK_DATA *)(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; names++, iat++) {
            IMAGE_IMPORT_BY_NAME *ibn;
            DWORD old, old2;
            if (names->u1.Ordinal & IMAGE_ORDINAL_FLAG) continue;
            ibn = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
            if (lstrcmpA((const char *)ibn->Name, fn) != 0) continue;
            if (!VirtualProtect(&iat->u1.Function, sizeof(void *), PAGE_READWRITE, &old)) {
                *err = GetLastError();
                return PAT_PROTECT;
            }
            iat->u1.Function = (DWORD_PTR)repl;
            VirtualProtect(&iat->u1.Function, sizeof(void *), old, &old2);
            /* Read it back: on some systems the write can be silently dropped
             * or land in a copy-on-write page the engine will not see. */
            if (iat->u1.Function != (DWORD_PTR)repl) { *err = 0; return PAT_PROTECT; }
            return PAT_OK;
        }
    }
    return PAT_NOTFOUND;
}

static const char *TEXT =
    "~r0]~e3]~v1]~f80]~g0]~u0]~h0]The quick brown fox. ~|";

static DWORD WINAPI DummyThread(LPVOID p) { (void)p; return 0; }

void WinMainCRTStartup(void)
{
    char exePath[MAX_PATH], dllPath[MAX_PATH], logPath[MAX_PATH], b[512];
    DWORD n, ver;
    int i, cut, allPatched = 1;
    HMODULE eng;
    HANDLE ev, th;
    WNDCLASSA wc;

    /* log beside this exe */
    n = GetModuleFileNameA(NULL, exePath, MAX_PATH);
    lstrcpynA(logPath, exePath, MAX_PATH);
    for (i = (int)lstrlenA(logPath) - 1; i >= 0; i--)
        if (logPath[i] == '\\' || logPath[i] == '/') { logPath[i + 1] = 0; break; }
    lstrcatA(logPath, "bst9x.log");
    g_log = CreateFileA(logPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, NULL);

    Line("Speakalive BestSpeech diagnostic");
    Line("================================");

    ver = GetVersion();
    wsprintfA(b, "Windows %u.%u  build %u  (%s)\r\n",
              (unsigned)(ver & 0xFF), (unsigned)((ver >> 8) & 0xFF),
              (unsigned)((ver & 0x80000000) ? 0 : ((ver >> 16) & 0x7FFF)),
              (ver & 0x80000000) ? "9x/Me" : "NT");
    Out(b);
    Info("exe: %s\r\n", exePath);

    /* ---- 1. what BS_Detect does ------------------------------------- */
    Line("\r\n1. Detect() - locate b32_tts.dll");
    lstrcpynA(dllPath, exePath, MAX_PATH);
    for (i = (int)lstrlenA(dllPath) - 1, cut = -1; i >= 0; i--)
        if (dllPath[i] == '\\' || dllPath[i] == '/') { cut = i; break; }
    if (cut >= 0) dllPath[cut + 1] = 0;
    lstrcatA(dllPath, "b32_tts.dll");
    Info("  looking for: %s\r\n", dllPath);
    n = GetFileAttributesA(dllPath);
    Step("GetFileAttributes(b32_tts.dll)", n != 0xFFFFFFFF, GetLastError());
    if (n == 0xFFFFFFFF) {
        Line("\r\n  -> Detect() would FAIL here and the tab would not appear.");
        Line("     Put b32_tts.dll beside the executable.");
        goto done;
    }

    /* ---- 2. what EnsureWorker does ---------------------------------- */
    Line("\r\n2. EnsureWorker() - this is what BS_Speak needs before anything else");
    ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    Step("CreateEventA(auto-reset)", ev != NULL, GetLastError());

    /* Both forms, because they differ on 9x: Windows 95/98/Me write the new
     * thread id through lpThreadId unconditionally, so NULL fails the call.
     * NT ignores it, which is why the bug hid until 9x testing. */
    th = CreateThread(NULL, 0, DummyThread, NULL, 0, NULL);
    Step("CreateThread, lpThreadId = NULL", th != NULL, GetLastError());
    if (th) { WaitForSingleObject(th, 2000); CloseHandle(th); }
    else Line("      (expected on 95/98/Me - this was the original bug)");

    {
        DWORD tid;
        th = CreateThread(NULL, 0, DummyThread, NULL, 0, &tid);
        Step("CreateThread, lpThreadId = &tid", th != NULL, GetLastError());
        if (th) { WaitForSingleObject(th, 2000); CloseHandle(th); }
    }
    if (ev) CloseHandle(ev);
    if (!th) {
        Line("\r\n  -> Threads cannot be created at all here; that is what makes");
        Line("     Speakalive report that BestSpeech could not start.");
        goto done;
    }
    Line("  (the &tid form works - EnsureWorker will succeed)");

    /* ---- 3. load + patch -------------------------------------------- */
    Line("\r\n3. Load the engine and patch its imports");
    eng = LoadLibraryA(dllPath);
    Step("LoadLibraryA(b32_tts.dll)", eng != NULL, GetLastError());
    if (!eng) goto done;
    wsprintfA(b, "  image base: %08lX\r\n", (unsigned long)(DWORD_PTR)eng); Out(b);

    {
        static const char *fns[6] = { "waveOutOpen", "waveOutPrepareHeader", "waveOutWrite",
                                      "waveOutUnprepareHeader", "waveOutReset", "waveOutClose" };
        void *repl[6];
        DWORD err;
        repl[0] = MyOpen; repl[1] = MyPrep; repl[2] = MyWrite;
        repl[3] = MyUnprep; repl[4] = MyReset; repl[5] = MyClose;
        for (i = 0; i < 6; i++) {
            int r = PatchIat(eng, "WINMM.dll", fns[i], repl[i], &err);
            char what[80];
            wsprintfA(what, "patch %s", fns[i]);
            Step(what, r == PAT_OK, err);
            if (r != PAT_OK) {
                allPatched = 0;
                if (r == PAT_NOIMPORT) Line("      (no import table found)");
                if (r == PAT_NOTFOUND) Line("      (not imported by name from WINMM.dll)");
                if (r == PAT_PROTECT)  Line("      (VirtualProtect refused, or the write did not stick)");
            }
        }
    }
    if (!allPatched) {
        Line("\r\n  -> The back-end refuses to run with a partial patch, because the");
        Line("     unpatched calls would send audio to the speakers uncaptured.");
        Line("     This failure is currently SILENT in the app - no message.");
        goto done;
    }

    /* ---- 4. exports + engine ---------------------------------------- */
    Line("\r\n4. Engine exports and instance");
    bstCreate    = (PFN_bstCreate)   GetProcAddress(eng, "bstCreate");
    TtsWav       = (PFN_TtsWav)      GetProcAddress(eng, "TtsWav");
    bstRelBuf    = (PFN_bstRelBuf)   GetProcAddress(eng, "bstRelBuf");
    bstClose     = (PFN_bstClose)    GetProcAddress(eng, "bstClose");
    bstDestroy   = (PFN_bstDestroy)  GetProcAddress(eng, "bstDestroy");
    bstSetParams = (PFN_bstSetParams)GetProcAddress(eng, "bstSetParams");
    Step("GetProcAddress(bstCreate)",    bstCreate    != NULL, GetLastError());
    Step("GetProcAddress(TtsWav)",       TtsWav       != NULL, GetLastError());
    Step("GetProcAddress(bstRelBuf)",    bstRelBuf    != NULL, GetLastError());
    Step("GetProcAddress(bstClose)",     bstClose     != NULL, GetLastError());
    Step("GetProcAddress(bstDestroy)",   bstDestroy   != NULL, GetLastError());
    Step("GetProcAddress(bstSetParams)", bstSetParams != NULL, GetLastError());
    if (!bstCreate || !TtsWav || !bstRelBuf || !bstClose || !bstDestroy || !bstSetParams)
        goto done;

    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = GetModuleHandleA(NULL);
    wc.lpszClassName = "bst9x_class";
    Step("RegisterClassA", RegisterClassA(&wc) != 0, GetLastError());
    g_msgWin = CreateWindowExA(0, "bst9x_class", "", 0, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
    Step("CreateWindowExA (hidden)", g_msgWin != NULL, GetLastError());
    if (!g_msgWin) goto done;

    i = bstCreate(&g_tts);
    Step("bstCreate", i == 0 && g_tts != NULL, (DWORD)i);
    if (i || !g_tts) { InfoN("  bstCreate returned %ld\r\n", (long)i); goto done; }
    bstSetParams(g_tts, BST_BIT_DEPTH_SETTING, 16);

    /* ---- 5. the render --------------------------------------------- */
    Line("\r\n5. TtsWav - hangs here if the message pump is not working");
    g_bytes = g_writes = 0;
    TtsWav(g_tts, &g_bytes, TEXT);
    Line("  TtsWav returned");
    wsprintfA(b, "  captured %lu bytes over %lu waveOutWrite calls\r\n",
              (unsigned long)g_bytes, (unsigned long)g_writes);
    Out(b);
    if (!g_bytes) Line("  ** NOTHING CAPTURED - audio went to the speakers **");
    else          Line("  capture works on this system");

    bstClose(g_tts);
    bstDestroy();
    DestroyWindow(g_msgWin);

done:
    Line("\r\n================================");
    Info("log written to %s\r\n", logPath);
    if (g_log != INVALID_HANDLE_VALUE) CloseHandle(g_log);
    ExitProcess(0);
}
