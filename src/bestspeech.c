/* bestspeech.c - BestSpeech / Keynote Gold back-end for Speakalive.
 *
 * Talks to b32_tts.dll directly.  That DLL is a 1995 build whose only imports
 * are six waveOut entry points, a handful of ancient KERNEL32 calls, and
 * RegisterClass/CreateWindowEx/PeekMessage/TranslateMessage/DispatchMessage -
 * nothing newer than Windows 95 - so this back-end runs everywhere Speakalive
 * does rather than being pinned to one Windows version.
 *
 * The engine can only play through waveOut, so to render into memory (needed
 * for "save as", for the output-device picker and for pause/resume) its audio
 * has to be intercepted.  We do that by patching the six waveOut entries in
 * b32_tts.dll's own import address table.  An IAT patch is both simpler and
 * narrower than hooking the functions themselves: only calls originating
 * inside the engine can reach it, so there is nothing to filter by thread or
 * handle, and no Windows version below the engine's own is ruled out.
 *
 * The one non-obvious mechanic: TtsWav blocks until bstRelBuf has been called
 * once per waveOutWrite, and pumps the calling thread's message queue while it
 * waits.  So the waveOutWrite replacement posts to a window we own and the
 * engine's own pump delivers it straight back, where bstRelBuf is called.
 * That window must therefore belong to the thread calling TtsWav, and TtsWav
 * must never run on the UI thread or it would dispatch the main window's
 * messages mid-render.  Both the speak worker and the save thread qualify.
 *
 * bstDestroy() takes no arguments - engine teardown is global, not per-handle
 * - so there is exactly one engine instance here, and every render is
 * serialised through g_lock.
 *
 * b32_tts.dll does not ship with Speakalive.  Detect() looks for it beside
 * speakalive.exe and then at HKCU\Software\Speakalive\BestSpeechPath, and the
 * tab simply does not appear when it is missing.
 *
 * Everything is synthesised in the engine's verbatim mode: we emit the whole
 * ~r ~e ~v ~f ~g ~u ~h command prefix from the selected voice's preset plus
 * the rate/pitch/volume sliders.  With the markup box ticked the user's text
 * is appended unescaped after our prefix, so their own ~codes override ours
 * (later codes win).
 */
#include <windows.h>
#include <mmsystem.h>

#include "engine.h"
#include "util.h"
#include "audiofile.h"

/* ---- b32_tts.dll ABI -------------------------------------------------
 * All __cdecl, all exported undecorated.  Signatures via rommix0's BST.h.
 * bstCreate takes the handle by reference and returns non-zero on failure. */
typedef int  (__cdecl *PFN_bstCreate)(long **tts);
typedef int  (__cdecl *PFN_TtsWav)(long *tts, void *user, const char *text);
typedef void (__cdecl *PFN_bstRelBuf)(long *tts);
typedef void (__cdecl *PFN_bstClose)(long *tts);
typedef void (__cdecl *PFN_bstDestroy)(void);
typedef void (__cdecl *PFN_bstSetParams)(long *tts, int id, int val);

#define BST_BIT_DEPTH_SETTING  4097

#define BST_SR       11025      /* engine default; the real format is captured */
#define WM_BST_RELBUF (WM_USER + 1)
#define BST_CLASS     "SpeakaliveBstRelBuf"

/* Per-voice presets: rommix0's voice definitions.  They have to be spelled
 * out here because verbatim mode bypasses the engine's own copy.  'pitch' is
 * the voice's natural ~f] value, which the pitch slider then scales around. */
typedef struct {
    const char *name;
    int head;      /* ~v] head size,   1..6  */
    int exc;       /* ~e] excitation,  1..7  */
    int infl;      /* ~h] inflection         */
    int unv;       /* ~u] unvoiced volume    */
    int pitch;     /* ~f] baseline pitch     */
} BstPreset;

static const BstPreset g_presets[] = {
    { "Fred",    1, 3,   0,   0,  80 },
    { "Sara",    2, 3, -20,   0, 175 },
    { "Hary",    3, 3,  10,   0,  65 },
    { "Wendy",   2, 1,  50,   0, 150 },
    { "Dexter",  6, 6,   0, -25,  90 },
    { "Alien",   4, 6, -50, -20, 115 },
    { "Kit",     5, 3,  40,   0, 230 },
    { "Bruno",   3, 3,  50,   0,  60 },
    { "Ghost",   3, 2,  50,   0,  60 },
    { "Peeper",  2, 2,   0,   5,  80 },
    { "Dracula", 3, 3,  45,  -5,  47 },
    { "Granny",  4, 3, -60,   0, 350 },
    { "Martha",  6, 4, 100,  -5, 300 },
    { "Tim",     3, 4, -10,   0,  60 }
};
#define PRESET_COUNT ((int)(sizeof(g_presets) / sizeof(g_presets[0])))

typedef struct {
    HMODULE  dll;
    char     ttsPath[MAX_PATH];

    PFN_bstCreate    Create;
    PFN_TtsWav       TtsWav;
    PFN_bstRelBuf    RelBuf;
    PFN_bstClose     Close;
    PFN_bstDestroy   Destroy;
    PFN_bstSetParams SetParams;

    long    *tts;                  /* the single engine instance */
    Voice   *list;
    int      count;
    int      voice;
    int      rate, pitch, vol;     /* -10..10, -10..10, 0..100 */

    /* Playback - the UI thread owns every waveOut call, as in onecore.c. */
    HWAVEOUT hwo;
    WAVEHDR  whdr;
    BYTE    *playPcm;
    int      paused;
    volatile LONG playGen;
    int      speaking;
    HWND     notify;

    /* Background synthesis so the UI never blocks. */
    HANDLE   worker, reqEvent;
    CRITICAL_SECTION reqCs;
    int      workerReady;
    volatile int quit;
    char    *reqText;
    BOOL     reqVerbatim;
    LONG     postedGen;            /* last generation handed to the UI to play */
    const char *err;               /* why the last attempt failed (static text) */
} Bestspeech;

static Bestspeech g_bs;

/* Capture state for one render.  Only ever touched between the lock being
 * taken and released, so the waveOut replacements can reach it directly. */
static CRITICAL_SECTION g_lock;
static int              g_lockReady;
static int              g_classReady;

static volatile LONG g_noGen;          /* stands in when there is nothing to supersede */

static struct {
    BYTE    *buf;
    DWORD    cap, used;
    WAVEFORMATEX fmt;
    HWND     win;
    long    *tts;
    PFN_bstRelBuf RelBuf;
    volatile LONG *genPtr;   /* watched for supersession */
    LONG     gen;
    int      aborted;
    int      oom;
} g_cap;

/* ---- helpers --------------------------------------------------------- */

static int ClampI(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* Record why something failed and return FALSE, so callers stay one-liners.
 * The strings are static, so LastError() can hand them straight to the UI. */
static BOOL Fail(Bestspeech *bs, const char *why) { bs->err = why; return FALSE; }

static void AppendCmd(char *dst, char code, int v)
{
    char n[16];
    int  L = lstrlenA(dst);
    dst[L] = '~'; dst[L + 1] = code; dst[L + 2] = 0;
    IntToStr(v, n, sizeof(n));
    lstrcatA(dst, n);
    lstrcatA(dst, "]");
}

/* Map the -10..10 rate slider onto the engine's raw ~r] scale, where LOWER is
 * FASTER.  Measured on the default voice: raw -90 is the fastest it responds
 * to (2.7x, flat beyond that) and raw +200 gives 0.36x, monotonic in between.
 * The halves use different steps so the ends land roughly symmetric in ratio. */
static int RateToRaw(int slider)
{
    return slider >= 0 ? -(slider * 9) : -(slider * 20);
}

/* Scale the voice's natural pitch by the slider, +/-50% of baseline, clamped
 * to the range the engine's own voices span. */
static int PitchValue(const BstPreset *p, int slider)
{
    return ClampI(p->pitch + (p->pitch * slider) / 20, 43, 413);
}

/* Volume 0..100 -> ~g] gain in dB.  -68 is silent, 0 is the voice's own level;
 * the engine accepts up to +12 but boosting distorts, so 100 means unity. */
static int VolumeToGain(int vol)
{
    return -68 + (ClampI(vol, 0, 100) * 68) / 100;
}

/* Build the command string for one utterance.  In plain mode any '~' in the
 * user's text is neutralised so stray tildes cannot be taken for command
 * codes; in verbatim (markup) mode the text passes through intact and its
 * codes override the prefix we emit. */
static char *BuildText(Bestspeech *bs, const char *text, BOOL verbatim)
{
    const BstPreset *p = &g_presets[ClampI(bs->voice, 0, PRESET_COUNT - 1)];
    char *out;
    int   len;

    len = 160 + lstrlenA(text) + 8;
    out = (char *)Mem_Alloc(len);
    if (!out) return NULL;
    out[0] = 0;

    AppendCmd(out, 'r', RateToRaw(bs->rate));
    AppendCmd(out, 'e', p->exc);
    AppendCmd(out, 'v', p->head);
    AppendCmd(out, 'f', PitchValue(p, bs->pitch));
    AppendCmd(out, 'g', VolumeToGain(bs->vol));
    AppendCmd(out, 'u', p->unv);
    AppendCmd(out, 'h', p->infl);

    {
        int at = lstrlenA(out);
        const char *s = text;
        while (*s) {
            out[at++] = (!verbatim && *s == '~') ? ' ' : *s;
            s++;
        }
        out[at] = 0;
    }
    lstrcatA(out, " ~|");     /* flush the engine's phrase buffer */
    return out;
}

/* ---- waveOut interception -------------------------------------------- */

/* Should this render stop early?  Either the save dialog's Cancel button, or
 * a newer speak request having superseded this one. */
static int CaptureAborting(void)
{
    if (g_cap.aborted) return 1;
    if (g_saveCancel) { g_cap.aborted = 1; return 1; }
    if (g_cap.genPtr && *g_cap.genPtr != g_cap.gen) { g_cap.aborted = 1; return 1; }
    return 0;
}

static void CaptureAppend(const void *p, DWORD n)
{
    if (g_cap.used + n > g_cap.cap) {
        DWORD cap = g_cap.cap ? g_cap.cap : 65536;
        BYTE *nb;
        while (g_cap.used + n > cap) cap *= 2;
        nb = (BYTE *)Mem_ReAlloc(g_cap.buf, cap);
        if (!nb) { g_cap.oom = 1; g_cap.aborted = 1; return; }
        g_cap.buf = nb; g_cap.cap = cap;
    }
    memcpy(g_cap.buf + g_cap.used, p, n);
    g_cap.used += n;
}

/* Every call reaching these came from inside b32_tts.dll, so there is nothing
 * to filter by. */
static MMRESULT WINAPI MyWaveOutOpen(LPHWAVEOUT out, UINT dev, LPCWAVEFORMATEX fmt,
                                     DWORD_PTR cb, DWORD_PTR inst, DWORD flags)
{
    (void)dev; (void)cb; (void)inst; (void)flags;
    if (fmt) g_cap.fmt = *fmt;
    if (out) *out = (HWAVEOUT)&g_cap;   /* a token the engine can hold onto */
    return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI MyWaveOutPrepareHeader(HWAVEOUT h, WAVEHDR *w, UINT s)
{ (void)h; (void)w; (void)s; return MMSYSERR_NOERROR; }

static MMRESULT WINAPI MyWaveOutWrite(HWAVEOUT h, WAVEHDR *w, UINT s)
{
    (void)h; (void)s;
    /* TtsWav waits for one bstRelBuf per write and pumps this thread's queue
     * while it waits, so posting here gets us called back through WndProc. */
    if (g_cap.win) PostMessageA(g_cap.win, WM_BST_RELBUF, 0, 0);
    if (CaptureAborting()) return MMSYSERR_NOERROR;   /* drop the rest */
    if (w && w->lpData && w->dwBufferLength) CaptureAppend(w->lpData, w->dwBufferLength);
    return MMSYSERR_NOERROR;
}
static MMRESULT WINAPI MyWaveOutUnprepareHeader(HWAVEOUT h, WAVEHDR *w, UINT s)
{ (void)h; (void)w; (void)s; return MMSYSERR_NOERROR; }
static MMRESULT WINAPI MyWaveOutReset(HWAVEOUT h) { (void)h; return MMSYSERR_NOERROR; }
static MMRESULT WINAPI MyWaveOutClose(HWAVEOUT h) { (void)h; return MMSYSERR_NOERROR; }

static LRESULT CALLBACK BstWndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    if (m == WM_BST_RELBUF) {
        if (g_cap.RelBuf && g_cap.tts) g_cap.RelBuf(g_cap.tts);
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* Redirect mod's import of dllName!fn to repl.  Walks the import descriptors
 * by hand: no toolhelp, no trampolines, nothing that needs a newer Windows
 * than the engine itself does. */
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

static BOOL PatchAllWaveOut(HMODULE eng)
{
    int n = 0;
    n += PatchIat(eng, "WINMM.dll", "waveOutOpen",            MyWaveOutOpen)            ? 1 : 0;
    n += PatchIat(eng, "WINMM.dll", "waveOutPrepareHeader",   MyWaveOutPrepareHeader)   ? 1 : 0;
    n += PatchIat(eng, "WINMM.dll", "waveOutWrite",           MyWaveOutWrite)           ? 1 : 0;
    n += PatchIat(eng, "WINMM.dll", "waveOutUnprepareHeader", MyWaveOutUnprepareHeader) ? 1 : 0;
    n += PatchIat(eng, "WINMM.dll", "waveOutReset",           MyWaveOutReset)           ? 1 : 0;
    n += PatchIat(eng, "WINMM.dll", "waveOutClose",           MyWaveOutClose)           ? 1 : 0;
    return n == 6;   /* anything less and audio would escape to the speakers */
}

/* ---- engine instance -------------------------------------------------- */

/* Locate b32_tts.dll: beside the executable first, then the registry
 * override.  Cheap enough for Detect(), and it does not load anything. */
static BOOL FindDll(Bestspeech *bs)
{
    char dir[MAX_PATH], probe[MAX_PATH];
    HKEY k;
    DWORD n, type;
    int i, cut;

    if (bs->ttsPath[0]) return TRUE;

    n = GetModuleFileNameA(NULL, dir, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        for (i = (int)n - 1, cut = -1; i >= 0; i--)
            if (dir[i] == '\\' || dir[i] == '/') { cut = i; break; }
        if (cut >= 0) {
            dir[cut + 1] = 0;
            lstrcpynA(probe, dir, MAX_PATH);
            lstrcatA(probe, "b32_tts.dll");
            if (GetFileAttributesA(probe) != INVALID_FILE_ATTRIBUTES) {
                lstrcpynA(bs->ttsPath, probe, MAX_PATH);
                return TRUE;
            }
        }
    }

    if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Speakalive", 0,
                      KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return FALSE;
    n = MAX_PATH - 20;
    dir[0] = 0;
    if (RegQueryValueExA(k, "BestSpeechPath", NULL, &type, (BYTE *)dir, &n)
            != ERROR_SUCCESS || type != REG_SZ) { RegCloseKey(k); return FALSE; }
    RegCloseKey(k);
    if (!dir[0]) return FALSE;
    i = lstrlenA(dir);
    if (dir[i - 1] != '\\' && dir[i - 1] != '/') { dir[i] = '\\'; dir[i + 1] = 0; }
    lstrcpynA(probe, dir, MAX_PATH);
    lstrcatA(probe, "b32_tts.dll");
    if (GetFileAttributesA(probe) == INVALID_FILE_ATTRIBUTES) return FALSE;

    lstrcpynA(bs->ttsPath, probe, MAX_PATH);
    return TRUE;
}

/* Load the engine, patch its imports and create the single instance.  Called
 * under g_lock (or before any thread could race). */
static BOOL EnsureEngine(Bestspeech *bs)
{
    if (bs->tts) return TRUE;
    if (!FindDll(bs))
        return Fail(bs, "BestSpeech could not start: b32_tts.dll was not found "
                        "beside Speakalive.exe.");

    if (!bs->dll) {
        bs->dll = LoadLibraryA(bs->ttsPath);
        if (!bs->dll)
            return Fail(bs, "BestSpeech could not start: b32_tts.dll was found "
                            "but could not be loaded.");
        if (!PatchAllWaveOut(bs->dll)) {
            FreeLibrary(bs->dll); bs->dll = NULL;
            return Fail(bs, "BestSpeech could not start: its audio could not be "
                            "captured on this system, so speech would play "
                            "uncontrolled. Run tools\\test_bst9x.exe for detail.");
        }
        bs->Create    = (PFN_bstCreate)   GetProcAddress(bs->dll, "bstCreate");
        bs->TtsWav    = (PFN_TtsWav)      GetProcAddress(bs->dll, "TtsWav");
        bs->RelBuf    = (PFN_bstRelBuf)   GetProcAddress(bs->dll, "bstRelBuf");
        bs->Close     = (PFN_bstClose)    GetProcAddress(bs->dll, "bstClose");
        bs->Destroy   = (PFN_bstDestroy)  GetProcAddress(bs->dll, "bstDestroy");
        bs->SetParams = (PFN_bstSetParams)GetProcAddress(bs->dll, "bstSetParams");
        if (!bs->Create || !bs->TtsWav || !bs->RelBuf || !bs->Close ||
            !bs->Destroy || !bs->SetParams) {
            FreeLibrary(bs->dll); bs->dll = NULL;
            return Fail(bs, "BestSpeech could not start: b32_tts.dll is missing "
                            "the entry points this version expects.");
        }
    }

    if (bs->Create(&bs->tts) || !bs->tts) {
        bs->tts = NULL;
        return Fail(bs, "BestSpeech could not start: the engine refused to "
                        "initialise (bstCreate failed).");
    }
    bs->SetParams(bs->tts, BST_BIT_DEPTH_SETTING, 16);
    /* Rate and gain are not set here: they travel in the ~r] and ~g] codes of
     * every utterance, so there is no engine-level state to keep in sync. */
    return TRUE;
}

/* Render one utterance to a Mem_Alloc'd raw PCM buffer.
 *
 * genPtr/gen let a newer request abandon this one part-way: the capture hook
 * compares them on every buffer.  Pass NULL to render to completion.
 *
 * Must not be called on the UI thread - TtsWav pumps the calling thread. */
static BOOL Synthesize(Bestspeech *bs, const char *text, BOOL verbatim,
                       volatile LONG *genPtr, LONG gen,
                       BYTE **outPcm, DWORD *outLen, WAVEFORMATEX *outFmt)
{
    char *full;
    BOOL  ok = FALSE;
    HWND  win;

    *outPcm = NULL; *outLen = 0;

    full = BuildText(bs, text, verbatim);
    if (!full) return FALSE;

    EnterCriticalSection(&g_lock);
    if (!EnsureEngine(bs)) { LeaveCriticalSection(&g_lock); Mem_Free(full); return FALSE; }

    /* The window has to belong to the thread that calls TtsWav, so it is made
     * and destroyed around each render rather than kept.  A plain hidden
     * window, not HWND_MESSAGE: message-only windows are Windows 2000+. */
    if (!g_classReady) {
        WNDCLASSA wc;
        ZeroMemory(&wc, sizeof(wc));
        wc.lpfnWndProc   = BstWndProc;
        wc.hInstance     = GetModuleHandleA(NULL);
        wc.lpszClassName = BST_CLASS;
        if (RegisterClassA(&wc)) g_classReady = 1;
    }
    win = CreateWindowExA(0, BST_CLASS, "", 0 /* not WS_VISIBLE */,
                          0, 0, 0, 0, NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (!win) { LeaveCriticalSection(&g_lock); Mem_Free(full); return FALSE; }

    ZeroMemory(&g_cap, sizeof(g_cap));
    g_cap.cap    = 65536;
    g_cap.buf    = (BYTE *)Mem_Alloc(g_cap.cap);
    g_cap.win    = win;
    g_cap.tts    = bs->tts;
    g_cap.RelBuf = bs->RelBuf;
    g_cap.genPtr = genPtr ? genPtr : &g_noGen;
    g_cap.gen    = genPtr ? gen : 0;
    g_cap.fmt.wFormatTag      = WAVE_FORMAT_PCM;   /* defaults if never opened */
    g_cap.fmt.nChannels       = 1;
    g_cap.fmt.nSamplesPerSec  = BST_SR;
    g_cap.fmt.wBitsPerSample  = 16;
    g_cap.fmt.nBlockAlign     = 2;
    g_cap.fmt.nAvgBytesPerSec = BST_SR * 2;

    if (g_cap.buf) {
        bs->TtsWav(bs->tts, &g_cap, full);
        ok = !g_cap.aborted && !g_cap.oom && g_cap.used > 0;
    }

    if (ok) {
        *outPcm = g_cap.buf;
        *outLen = g_cap.used;
        if (outFmt) *outFmt = g_cap.fmt;
    } else if (g_cap.buf) {
        Mem_Free(g_cap.buf);
    }
    g_cap.buf = NULL;
    g_cap.win = NULL;

    DestroyWindow(win);
    LeaveCriticalSection(&g_lock);
    Mem_Free(full);
    return ok;
}

/* ---- playback --------------------------------------------------------- */

static void StopWaveOut(Bestspeech *bs)
{
    if (bs->hwo) {
        waveOutReset(bs->hwo);
        waveOutUnprepareHeader(bs->hwo, &bs->whdr, sizeof(bs->whdr));
        waveOutClose(bs->hwo);
        bs->hwo = NULL;
    }
    if (bs->playPcm) { Mem_Free(bs->playPcm); bs->playPcm = NULL; }
    bs->paused = 0;
}

/* Handed to the UI thread with WM_SA_BSTPLAY; the UI thread frees it. */
typedef struct { BYTE *pcm; DWORD len; WAVEFORMATEX fmt; } BstPlayReq;

static DWORD WINAPI SpeakWorker(LPVOID param)
{
    Bestspeech *bs = (Bestspeech *)param;

    for (;;) {
        char *text; BOOL verbatim; LONG myGen;
        BYTE *pcm = NULL; DWORD len = 0;
        WAVEFORMATEX fmt;
        BstPlayReq *req;

        WaitForSingleObject(bs->reqEvent, INFINITE);
        if (bs->quit) break;

        EnterCriticalSection(&bs->reqCs);
        myGen    = bs->playGen;
        text     = bs->reqText ? StrDupA(bs->reqText) : NULL;
        verbatim = bs->reqVerbatim;
        LeaveCriticalSection(&bs->reqCs);
        if (!text) continue;

        if (!Synthesize(bs, text, verbatim, &bs->playGen, myGen, &pcm, &len, &fmt)) {
            Mem_Free(text);
            if (bs->playGen == myGen) {
                bs->speaking = 0;
                if (bs->notify) PostMessageA(bs->notify, WM_SA_DONE, 0, 0);
            }
            continue;
        }
        Mem_Free(text);

        /* reqEvent is auto-reset and Speak() signals it once per request, so a
         * burst of requests can wake us more times than there is work: each
         * wake re-reads the newest text and would render - and play - the same
         * utterance twice, restarting the audio.  Post once per generation. */
        EnterCriticalSection(&bs->reqCs);
        if (bs->playGen != myGen || bs->postedGen == myGen) {
            LeaveCriticalSection(&bs->reqCs);
            Mem_Free(pcm);
            continue;
        }
        bs->postedGen = myGen;
        LeaveCriticalSection(&bs->reqCs);

        req = (BstPlayReq *)Mem_Alloc(sizeof(BstPlayReq));
        if (!req) { Mem_Free(pcm); continue; }
        req->pcm = pcm; req->len = len; req->fmt = fmt;
        if (!bs->notify ||
            !PostMessageA(bs->notify, WM_SA_BSTPLAY, (WPARAM)req, (LPARAM)myGen)) {
            Mem_Free(pcm); Mem_Free(req);
        }
    }
    return 0;
}

static DWORD WINAPI PollThread(LPVOID param)
{
    LONG myGen = (LONG)(INT_PTR)param;
    for (;;) {
        Sleep(120);
        if (g_bs.playGen != myGen) return 0;
        if (!g_bs.hwo) break;
        if (g_bs.whdr.dwFlags & WHDR_DONE) break;
    }
    if (g_bs.playGen == myGen) {
        g_bs.speaking = 0;
        if (g_bs.notify) PostMessageA(g_bs.notify, WM_SA_DONE, 0, 0);
    }
    return 0;
}

void Bestspeech_DoPlay(void *param, long gen)
{
    Bestspeech *bs = &g_bs;
    BstPlayReq *req = (BstPlayReq *)param;
    HANDLE      th;
    DWORD       tid;

    if (!req) return;
    if (bs->playGen != gen) { Mem_Free(req->pcm); Mem_Free(req); return; }

    StopWaveOut(bs);

    if (waveOutOpen(&bs->hwo, Audio_DeviceId(), &req->fmt, 0, 0, CALLBACK_NULL)
            != MMSYSERR_NOERROR) {
        bs->hwo = NULL;
        Mem_Free(req->pcm); Mem_Free(req);
        bs->speaking = 0;
        if (bs->notify) PostMessageA(bs->notify, WM_SA_DONE, 0, 0);
        return;
    }
    bs->playPcm = req->pcm;
    ZeroMemory(&bs->whdr, sizeof(bs->whdr));
    bs->whdr.lpData         = (LPSTR)req->pcm;
    bs->whdr.dwBufferLength = req->len;
    bs->paused = 0;
    Mem_Free(req);
    if (waveOutPrepareHeader(bs->hwo, &bs->whdr, sizeof(bs->whdr)) != MMSYSERR_NOERROR ||
        waveOutWrite(bs->hwo, &bs->whdr, sizeof(bs->whdr)) != MMSYSERR_NOERROR) {
        StopWaveOut(bs);
        bs->speaking = 0;
        if (bs->notify) PostMessageA(bs->notify, WM_SA_DONE, 0, 0);
        return;
    }
    th = CreateThread(NULL, 0, PollThread, (LPVOID)(INT_PTR)gen, 0, &tid);
    if (th) CloseHandle(th);
}

static BOOL EnsureWorker(Bestspeech *bs)
{
    DWORD tid;   /* must be a real pointer: see the note on CreateThread below */

    if (bs->workerReady) return TRUE;
    InitializeCriticalSection(&bs->reqCs);
    bs->reqEvent = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (!bs->reqEvent) { DeleteCriticalSection(&bs->reqCs); return FALSE; }
    /* lpThreadId must NOT be NULL: Windows 95/98/Me write the new thread id
     * through it unconditionally, so passing NULL fails the call there.  It is
     * ignored on NT, which is why this only ever shows up on 9x. */
    bs->worker = CreateThread(NULL, 0, SpeakWorker, bs, 0, &tid);
    if (!bs->worker) {
        CloseHandle(bs->reqEvent); bs->reqEvent = NULL;
        DeleteCriticalSection(&bs->reqCs);
        return FALSE;
    }
    bs->workerReady = 1;
    return TRUE;
}

/* ---- vtable ---------------------------------------------------------- */

static BOOL BS_Detect(void)
{
    return FindDll(&g_bs);
}

static BOOL BS_Init(SpeechEngine *e)
{
    Bestspeech *bs = (Bestspeech *)e->priv;
    int i;

    if (!g_lockReady) { InitializeCriticalSection(&g_lock); g_lockReady = 1; }
    if (!FindDll(bs)) return FALSE;

    if (!bs->list) {
        bs->list = (Voice *)Mem_Alloc(sizeof(Voice) * PRESET_COUNT);
        if (!bs->list) return FALSE;
        for (i = 0; i < PRESET_COUNT; i++) {
            lstrcpynA(bs->list[i].name, g_presets[i].name, MAX_VOICE_NAME);
            bs->list[i].data  = NULL;
            bs->list[i].index = i;
        }
        bs->count = PRESET_COUNT;
    }
    /* The engine itself is created lazily on the first render, on a worker
     * thread, so a failure here never stops the tab from appearing. */
    return TRUE;
}

static void BS_Shutdown(SpeechEngine *e)
{
    Bestspeech *bs = (Bestspeech *)e->priv;

    InterlockedIncrement(&bs->playGen);   /* makes an in-flight render bail out */
    StopWaveOut(bs);
    if (bs->workerReady) {
        bs->quit = 1;
        SetEvent(bs->reqEvent);
        WaitForSingleObject(bs->worker, 8000);
        CloseHandle(bs->worker);   bs->worker = NULL;
        CloseHandle(bs->reqEvent); bs->reqEvent = NULL;
        DeleteCriticalSection(&bs->reqCs);
        if (bs->reqText) { Mem_Free(bs->reqText); bs->reqText = NULL; }
        bs->workerReady = 0;
    }
    bs->speaking = 0;

    if (g_lockReady) {
        EnterCriticalSection(&g_lock);
        if (bs->tts) { bs->Close(bs->tts); bs->Destroy(); bs->tts = NULL; }
        LeaveCriticalSection(&g_lock);
    }
    if (bs->list) { Mem_Free(bs->list); bs->list = NULL; }
    bs->count = 0;
    /* b32_tts.dll stays loaded: its IAT is patched to point at code in this
     * image, so unloading and reloading it would only repeat the work. */
}

static int BS_GetVoices(SpeechEngine *e, Voice **out)
{
    Bestspeech *bs = (Bestspeech *)e->priv;
    *out = bs->list;
    return bs->count;
}

static BOOL BS_SetVoice(SpeechEngine *e, int index)
{
    Bestspeech *bs = (Bestspeech *)e->priv;
    if (index < 0 || index >= bs->count) return FALSE;
    bs->voice = index;   /* applied per utterance, via the command prefix */
    return TRUE;
}

static void BS_SetRate(SpeechEngine *e, int r)   { ((Bestspeech *)e->priv)->rate  = r; }
static void BS_SetPitch(SpeechEngine *e, int p)  { ((Bestspeech *)e->priv)->pitch = p; }
static void BS_SetVolume(SpeechEngine *e, int v) { ((Bestspeech *)e->priv)->vol   = v; }

static BOOL BS_Speak(SpeechEngine *e, const char *text, BOOL asXml, HWND notify)
{
    Bestspeech *bs = (Bestspeech *)e->priv;
    BOOL up;

    bs->err = NULL;
    if (!bs->ttsPath[0])
        return Fail(bs, "BestSpeech could not start: b32_tts.dll was not found "
                        "beside Speakalive.exe.");
    if (!EnsureWorker(bs))
        return Fail(bs, "BestSpeech could not start: Windows would not create "
                        "the background thread it speaks on.");

    /* Bring the engine up here rather than lazily on the worker, so that a
     * failure to load it, patch it or create it is reported to the user
     * instead of ending the utterance silently. */
    EnterCriticalSection(&g_lock);
    up = EnsureEngine(bs);
    LeaveCriticalSection(&g_lock);
    if (!up) return FALSE;               /* EnsureEngine set bs->err */

    bs->notify = notify;

    EnterCriticalSection(&bs->reqCs);
    if (bs->reqText) Mem_Free(bs->reqText);
    bs->reqText     = StrDupA(text);
    bs->reqVerbatim = asXml;
    bs->playGen++;
    LeaveCriticalSection(&bs->reqCs);

    StopWaveOut(bs);
    bs->speaking = 1;
    SetEvent(bs->reqEvent);
    return TRUE;
}

static BOOL BS_Pause(SpeechEngine *e)
{
    Bestspeech *bs = (Bestspeech *)e->priv;
    if (!bs->hwo || bs->paused) return FALSE;
    if (waveOutPause(bs->hwo) != MMSYSERR_NOERROR) return FALSE;
    bs->paused = 1;
    return TRUE;
}

static BOOL BS_Resume(SpeechEngine *e)
{
    Bestspeech *bs = (Bestspeech *)e->priv;
    if (!bs->hwo || !bs->paused) return FALSE;
    if (waveOutRestart(bs->hwo) != MMSYSERR_NOERROR) return FALSE;
    bs->paused = 0;
    return TRUE;
}

static BOOL BS_Stop(SpeechEngine *e)
{
    Bestspeech *bs = (Bestspeech *)e->priv;
    InterlockedIncrement(&bs->playGen);   /* also aborts a render in progress */
    StopWaveOut(bs);
    bs->speaking = 0;
    return TRUE;
}

static BOOL BS_IsSpeaking(SpeechEngine *e) { return ((Bestspeech *)e->priv)->speaking; }

static const char *BS_LastError(SpeechEngine *e) { return ((Bestspeech *)e->priv)->err; }

/* Runs on main.c's per-save thread, never the UI thread, so TtsWav is free to
 * pump there.  g_saveCancel is polled by the capture hook. */
static BOOL BS_Save(SpeechEngine *e, const char *text, BOOL asXml,
                    const char *path, int fmt, int channels)
{
    Bestspeech  *bs = (Bestspeech *)e->priv;
    BYTE        *pcm = NULL;
    DWORD        len = 0;
    WAVEFORMATEX wf;
    BOOL         ok;

    if (!Synthesize(bs, text, asXml, NULL, 0, &pcm, &len, &wf)) return FALSE;
    ok = AudioFile_PcmToFile(pcm, len, &wf, path, fmt, channels);
    Mem_Free(pcm);
    return ok;
}

static SpeechEngine g_engine = {
    "bestspeech", "BestSpeech",
    TRUE,   /* pitch  (~f], around each voice's baseline) */
    TRUE,   /* volume (~g] gain)                          */
    BS_Detect, BS_Init, BS_Shutdown,
    BS_GetVoices, BS_SetVoice,
    BS_SetRate, BS_SetPitch, BS_SetVolume,
    BS_Speak, BS_Pause, BS_Resume, BS_Stop, BS_IsSpeaking,
    BS_Save,
    NULL,          /* priv, set by Bestspeech_Get */
    BS_LastError
};

SpeechEngine *Bestspeech_Get(void)
{
    g_engine.priv = &g_bs;
    return &g_engine;
}
