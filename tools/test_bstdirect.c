/* test_bstdirect.c - minimal standalone check that b32_tts.dll can be driven
 * directly, with its audio captured by patching its import address table.
 *
 * This is the mechanism src/bestspeech.c relies on, reduced to one file with
 * no dependency on the rest of Speakalive - so it is the first thing to run
 * when bringing the BestSpeech tab up on an unfamiliar Windows.  It builds
 * against nothing but kernel32/user32, and if it prints IAT PATCH OK the
 * back-end will work on that system.
 *
 * What it proves, in order:
 *   1. all six waveOut imports can be redirected;
 *   2. the engine creates and speaks;
 *   3. TtsWav returns rather than hanging - it blocks until bstRelBuf has been
 *      called once per waveOutWrite, and pumps the calling thread's message
 *      queue while it waits, so the waveOutWrite replacement posts to a window
 *      we own and the engine's own pump delivers it straight back to us;
 *   4. audio is captured instead of reaching the speakers (the run is silent);
 *   5. repeated renders on one handle stay identical.
 *
 * Point B32DIR at wherever b32_tts.dll lives.
 */
#include <windows.h>
#include <mmsystem.h>

#define B32DIR "C:\\ftp\\b32tts\\"

/* BST parameter ids, from rommix0's BST.h. */
#define BST_BIT_DEPTH_SETTING  4097

#define WM_REL_BUF (WM_USER + 1)

int _fltused = 0x9875;
#pragma function(memset, memcpy)
void *__cdecl memset(void *d,int v,size_t n){ unsigned char*p=(unsigned char*)d; while(n--)*p++=(unsigned char)v; return d; }
void *__cdecl memcpy(void *d,const void *s,size_t n){ unsigned char*a=(unsigned char*)d; const unsigned char*b=(const unsigned char*)s; while(n--)*a++=*b++; return d; }

static void Out(const char *s){ DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &w, NULL); }

/* ---- b32_tts.dll ABI -------------------------------------------------- */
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

/* ---- capture ---------------------------------------------------------- */

static BYTE        *g_buf;
static DWORD        g_cap, g_used;
static WAVEFORMATEX g_fmt;
static int          g_writes;

static void Append(const void *p, DWORD n)
{
    if (g_used + n > g_cap) {
        DWORD cap = g_cap ? g_cap : 65536;
        BYTE *nb;
        while (g_used + n > cap) cap *= 2;
        nb = (BYTE *)HeapReAlloc(GetProcessHeap(), 0, g_buf, cap);
        if (!nb) return;
        g_buf = nb; g_cap = cap;
    }
    memcpy(g_buf + g_used, p, n);
    g_used += n;
}

/* Every call reaching these came from inside b32_tts.dll, so there is nothing
 * to filter by - which is what makes an IAT patch simpler than a hook. */
static MMRESULT WINAPI MyWaveOutOpen(LPHWAVEOUT out, UINT dev, LPCWAVEFORMATEX fmt,
                                     DWORD_PTR cb, DWORD_PTR inst, DWORD flags)
{
    (void)dev; (void)cb; (void)inst; (void)flags;
    if (fmt) g_fmt = *fmt;
    if (out) *out = (HWAVEOUT)&g_fmt;   /* a token the engine can hold onto */
    return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI MyWaveOutPrepareHeader(HWAVEOUT h, WAVEHDR *w, UINT s)
{ (void)h; (void)w; (void)s; return MMSYSERR_NOERROR; }
static MMRESULT WINAPI MyWaveOutWrite(HWAVEOUT h, WAVEHDR *w, UINT s)
{
    (void)h; (void)s;
    PostMessageA(g_msgWin, WM_REL_BUF, 0, 0);
    g_writes++;
    if (w && w->lpData && w->dwBufferLength) Append(w->lpData, w->dwBufferLength);
    return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI MyWaveOutUnprepareHeader(HWAVEOUT h, WAVEHDR *w, UINT s)
{ (void)h; (void)w; (void)s; return MMSYSERR_NOERROR; }
static MMRESULT WINAPI MyWaveOutReset(HWAVEOUT h)  { (void)h; return MMSYSERR_NOERROR; }
static MMRESULT WINAPI MyWaveOutClose(HWAVEOUT h)  { (void)h; return MMSYSERR_NOERROR; }

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_REL_BUF) { if (bstRelBuf && g_tts) bstRelBuf(g_tts); return 0; }
    return DefWindowProcA(h, m, wp, lp);
}

/* ---- IAT patching ----------------------------------------------------- */

static BOOL PatchIat(HMODULE mod, const char *dllName, const char *fn, void *repl)
{
    BYTE *base = (BYTE *)mod;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)base;
    IMAGE_NT_HEADERS *nt;
    IMAGE_IMPORT_DESCRIPTOR *imp;
    DWORD rva;

    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return FALSE;
    nt = (IMAGE_NT_HEADERS *)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return FALSE;
    rva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!rva) return FALSE;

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
            if (!VirtualProtect(&iat->u1.Function, sizeof(void *), PAGE_READWRITE, &old))
                return FALSE;
            iat->u1.Function = (DWORD_PTR)repl;
            VirtualProtect(&iat->u1.Function, sizeof(void *), old, &old2);
            return TRUE;
        }
    }
    return FALSE;
}

/* Fred's preset with neutral sliders - the string bestspeech.c would build. */
static const char *TEXT =
    "~r0]~e3]~v1]~f80]~g0]~u0]~h0]"
    "The quick brown fox jumps over the lazy dog, and then runs away again. ~|";

void WinMainCRTStartup(void)
{
    HMODULE eng;
    WNDCLASSA wc;
    char line[200];
    DWORD t0, ms;
    int patched = 0, k;
    BYTE *first = NULL;
    DWORD firstLen = 0;

    eng = LoadLibraryA(B32DIR "b32_tts.dll");
    if (!eng) { Out("cannot load b32_tts.dll\n"); ExitProcess(1); }
    Out("b32_tts.dll loaded\n");

    patched += PatchIat(eng, "WINMM.dll", "waveOutOpen",            MyWaveOutOpen)            ? 1 : 0;
    patched += PatchIat(eng, "WINMM.dll", "waveOutPrepareHeader",   MyWaveOutPrepareHeader)   ? 1 : 0;
    patched += PatchIat(eng, "WINMM.dll", "waveOutWrite",           MyWaveOutWrite)           ? 1 : 0;
    patched += PatchIat(eng, "WINMM.dll", "waveOutUnprepareHeader", MyWaveOutUnprepareHeader) ? 1 : 0;
    patched += PatchIat(eng, "WINMM.dll", "waveOutReset",           MyWaveOutReset)           ? 1 : 0;
    patched += PatchIat(eng, "WINMM.dll", "waveOutClose",           MyWaveOutClose)           ? 1 : 0;
    wsprintfA(line, "patched %d of 6 WINMM imports\n", patched); Out(line);
    if (patched != 6) {
        /* Fewer than six and audio would escape to the speakers uncaptured. */
        Out("IAT PATCH FAILED - the back-end will not enable itself here\n");
        ExitProcess(1);
    }
    Out("IAT PATCH OK\n");

    bstCreate    = (PFN_bstCreate)   GetProcAddress(eng, "bstCreate");
    TtsWav       = (PFN_TtsWav)      GetProcAddress(eng, "TtsWav");
    bstRelBuf    = (PFN_bstRelBuf)   GetProcAddress(eng, "bstRelBuf");
    bstClose     = (PFN_bstClose)    GetProcAddress(eng, "bstClose");
    bstDestroy   = (PFN_bstDestroy)  GetProcAddress(eng, "bstDestroy");
    bstSetParams = (PFN_bstSetParams)GetProcAddress(eng, "bstSetParams");
    if (!bstCreate || !TtsWav || !bstRelBuf || !bstClose || !bstDestroy || !bstSetParams) {
        Out("missing engine exports\n"); ExitProcess(1);
    }
    Out("engine exports resolved\n");

    /* The window must exist before TtsWav: its pump is what delivers WM_REL_BUF.
     * A plain hidden window, not HWND_MESSAGE - message-only windows are
     * Windows 2000 and newer, and the engine itself runs on far less. */
    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = GetModuleHandleA(NULL);
    wc.lpszClassName = "bstdirect_class";
    if (!RegisterClassA(&wc)) { Out("RegisterClass failed\n"); ExitProcess(1); }
    g_msgWin = CreateWindowExA(0, "bstdirect_class", "", 0 /* not WS_VISIBLE */,
                               0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
    if (!g_msgWin) { Out("message window failed\n"); ExitProcess(1); }

    if (bstCreate(&g_tts) || !g_tts) { Out("bstCreate failed\n"); ExitProcess(1); }
    bstSetParams(g_tts, BST_BIT_DEPTH_SETTING, 16);
    Out("bstCreate OK\n\n");

    for (k = 0; k < 3; k++) {
        g_cap = 65536;
        g_buf = (BYTE *)HeapAlloc(GetProcessHeap(), 0, g_cap);
        g_used = 0; g_writes = 0;

        t0 = GetTickCount();
        TtsWav(g_tts, &g_fmt, TEXT);       /* hangs here if the pump is wrong */
        ms = GetTickCount() - t0;

        wsprintfA(line, "render %d: %lu bytes in %lu ms over %d waveOutWrite calls\n",
                  k + 1, (unsigned long)g_used, (unsigned long)ms, g_writes);
        Out(line);
        if (!g_used) { Out("  ** NOTHING CAPTURED - audio went to the speakers\n"); }

        if (k == 0) { first = g_buf; firstLen = g_used; }
        else {
            DWORD i, diff = 0;
            if (g_used != firstLen) Out("  ** length differs from render 1\n");
            else {
                for (i = 0; i < g_used; i++) if (first[i] != g_buf[i]) diff++;
                if (diff) { wsprintfA(line, "  ** %lu bytes differ from render 1\n",
                                      (unsigned long)diff); Out(line); }
                else Out("  matches render 1\n");
            }
            HeapFree(GetProcessHeap(), 0, g_buf);
        }
    }

    wsprintfA(line, "\nformat captured: %lu Hz, %u bit, %u ch\n",
              (unsigned long)g_fmt.nSamplesPerSec, (unsigned)g_fmt.wBitsPerSample,
              (unsigned)g_fmt.nChannels);
    Out(line);

    bstClose(g_tts);
    bstDestroy();
    DestroyWindow(g_msgWin);
    FreeLibrary(eng);
    Out("teardown OK\n");
    ExitProcess(0);
}
