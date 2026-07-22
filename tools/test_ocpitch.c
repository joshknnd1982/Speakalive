/* test_ocpitch.c - what does OneCore actually do with <prosody pitch="...">?
 *
 * Companion to test_ocrate.c.  Speakalive maps its -10..10 pitch slider to
 * pitchPct = pitch*5 and emits <prosody pitch='+50%'> at the top end, but
 * Microsoft's own prosody docs list only Hz, +Nst, +NHz and the enumerations
 * for pitch - a percentage is not a documented form for this engine, so it may
 * be silently ignored or read as something else entirely.
 *
 * Duration tells us nothing about pitch, so this does two things per spelling:
 *   1. a checksum of the rendered PCM, to spot output that is byte-identical to
 *      the no-pitch baseline (i.e. the attribute was ignored outright);
 *   2. a median fundamental frequency, from frame-wise autocorrelation over the
 *      voiced frames, to say what the pitch actually became.
 *
 * All integer maths - this links /NODEFAULTLIB like the other tools.
 */
#include <windows.h>
#include <windows.media.speechsynthesis.h>

typedef __x_ABI_CWindows_CMedia_CSpeechSynthesis_CISpeechSynthesizer     ISynth;
typedef __x_ABI_CWindows_CMedia_CSpeechSynthesis_CISpeechSynthesisStream ISynthStream;
typedef __FIAsyncOperation_1_Windows__CMedia__CSpeechSynthesis__CSpeechSynthesisStream IAsyncSynthOp;

static const GUID GUID_ISpeechSynthesizer =
    {0xce9f7c76,0x97f4,0x4ced,{0xad,0x68,0xd5,0x1c,0x45,0x8e,0x45,0xc6}};
static const GUID GUID_IAsyncInfo =
    {0x00000036,0x0000,0x0000,{0xc0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

int _fltused = 0x9875;
#pragma function(memcpy)
void *__cdecl memcpy(void *d,const void *s,size_t n){ unsigned char*a=(unsigned char*)d; const unsigned char*b=(const unsigned char*)s; while(n--)*a++=*b++; return d; }

static void Out(const char *s){ DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &w, NULL); }

typedef HRESULT (WINAPI *PFN_RoActivateInstance)(HSTRING, IInspectable **);
typedef HRESULT (WINAPI *PFN_RoInitialize)(int);
typedef HRESULT (WINAPI *PFN_WindowsCreateString)(const WCHAR *, UINT32, HSTRING *);
typedef HRESULT (WINAPI *PFN_WindowsDeleteString)(HSTRING);
typedef HRESULT (WINAPI *PFN_CreateStreamOverRAS)(IUnknown *, REFIID, void **);

static PFN_RoActivateInstance   RoActivate;
static PFN_WindowsCreateString  WStrCreate;
static PFN_WindowsDeleteString  WStrDelete;
static PFN_CreateStreamOverRAS  StreamOver;
static ISynth *g_synth;

static BYTE  g_wav[4 * 1024 * 1024];
static short g_f0[4096];

static HSTRING MakeHS(const WCHAR *s){ HSTRING h=NULL; WStrCreate(s,(UINT32)lstrlenW(s),&h); return h; }

/* ---- rendering ------------------------------------------------------- */

/* Render SSML into g_wav.  Returns total bytes, and locates the PCM. */
static DWORD Render(const char *ssmlA, DWORD *pcmOff, DWORD *pcmLen,
                    DWORD *sampleRate, WORD *channels)
{
    WCHAR wbuf[1024];
    HSTRING hs;
    IAsyncSynthOp *op = NULL;
    IAsyncInfo    *info = NULL;
    ISynthStream  *strm = NULL;
    IStream       *ps = NULL;
    DWORD used = 0, i;
    HRESULT hr;

    *pcmOff = *pcmLen = 0; *sampleRate = 0; *channels = 1;
    MultiByteToWideChar(CP_ACP, 0, ssmlA, -1, wbuf, 1024);
    hs = MakeHS(wbuf);
    hr = g_synth->lpVtbl->SynthesizeSsmlToStreamAsync(g_synth, hs, &op);
    WStrDelete(hs);
    if (FAILED(hr) || !op) return 0;

    if (SUCCEEDED(op->lpVtbl->QueryInterface(op, &GUID_IAsyncInfo, (void **)&info)) && info) {
        for (;;) {
            AsyncStatus st = (AsyncStatus)0;
            info->lpVtbl->get_Status(info, &st);
            if (st == 1) break;
            if (st >= 2) { info->lpVtbl->Release(info); op->lpVtbl->Release(op); return 0; }
            Sleep(5);
        }
        info->lpVtbl->Release(info);
    }
    hr = op->lpVtbl->GetResults(op, &strm);
    op->lpVtbl->Release(op);
    if (FAILED(hr) || !strm) return 0;
    hr = StreamOver((IUnknown *)strm, &IID_IStream, (void **)&ps);
    strm->lpVtbl->Release(strm);
    if (FAILED(hr) || !ps) return 0;
    for (;;) {
        ULONG got = 0;
        if (FAILED(ps->lpVtbl->Read(ps, g_wav + used, 65536, &got)) || got == 0) break;
        used += got;
        if (used + 65536 > sizeof(g_wav)) break;
    }
    ps->lpVtbl->Release(ps);
    if (used < 44) return 0;

    for (i = 12; i + 8 <= used; ) {
        DWORD id  = *(DWORD *)(g_wav + i);
        DWORD len = *(DWORD *)(g_wav + i + 4);
        if (id == 0x20746d66 /* "fmt " */ && i + 8 + 16 <= used) {
            *channels   = *(WORD  *)(g_wav + i + 8 + 2);
            *sampleRate = *(DWORD *)(g_wav + i + 8 + 4);
        } else if (id == 0x61746164 /* "data" */) {
            *pcmOff = i + 8;
            *pcmLen = (len && i + 8 + len <= used) ? len : used - (i + 8);
            break;
        }
        i += 8 + len + (len & 1);
        if (len == 0) break;
    }
    return used;
}

/* FNV-1a over the PCM, to detect byte-identical renders. */
static DWORD Hash(const BYTE *p, DWORD n)
{
    DWORD h = 2166136261u;
    while (n--) { h ^= *p++; h *= 16777619u; }
    return h;
}

/* ---- pitch tracking -------------------------------------------------- */

/* Median F0 in Hz over voiced frames, by frame-wise autocorrelation.
 * Frame 40 ms, hop 20 ms, lags spanning 60..400 Hz, voiced if the normalised
 * peak clears 0.30.  Returns 0 if nothing voiced was found. */
static int MedianF0(const short *s, DWORD nsamp, DWORD sr)
{
    DWORD frame = sr / 25;          /* 40 ms */
    DWORD hop   = sr / 50;          /* 20 ms */
    DWORD minLag = sr / 400, maxLag = sr / 60;
    DWORD pos, nf = 0;

    if (frame > 4096) frame = 4096;
    if (maxLag >= frame / 2) maxLag = frame / 2 - 1;

    for (pos = 0; pos + frame < nsamp && nf < 4096; pos += hop) {
        const short *w = s + pos;
        __int64 e0 = 0, best = 0;
        DWORD lag, bestLag = 0, i;

        /* Products of two shorts fit in an int, so accumulating them into an
         * __int64 stays clear of the CRT's __allmul helper (no CRT here). */
        for (i = 0; i < frame; i++) e0 += (int)w[i] * (int)w[i];
        if (e0 < (__int64)(int)(frame * 400)) continue;   /* silence / too quiet */

        for (lag = minLag; lag <= maxLag; lag++) {
            __int64 ac = 0;
            for (i = 0; i + lag < frame; i++) ac += (int)w[i] * (int)w[i + lag];
            if (ac > best) { best = ac; bestLag = lag; }
        }
        /* voiced if peak >= 0.30 * energy (x10 >= x3, via shifts not __allmul) */
        if (bestLag && ((best << 3) + (best << 1)) >= (e0 + e0 + e0))
            g_f0[nf++] = (short)(sr / bestLag);
    }
    if (!nf) return 0;

    { /* insertion sort, then median */
        DWORD i, j;
        for (i = 1; i < nf; i++) {
            short v = g_f0[i];
            for (j = i; j && g_f0[j - 1] > v; j--) g_f0[j] = g_f0[j - 1];
            g_f0[j] = v;
        }
    }
    return g_f0[nf / 2];
}

/* ---- driver ---------------------------------------------------------- */

static DWORD g_baseHash;
static int   g_baseF0;

static void Try(const char *label, const char *pitchAttr)
{
    static char ssml[1024];
    char line[200];
    DWORD total, off, len, sr, h;
    WORD ch;
    int f0, ratio;

    lstrcpyA(ssml, "<speak version='1.0' xmlns='http://www.w3.org/2001/10/synthesis' xml:lang='en-US'>");
    if (pitchAttr) { lstrcatA(ssml, "<prosody pitch='"); lstrcatA(ssml, pitchAttr); lstrcatA(ssml, "'>"); }
    lstrcatA(ssml, "The quick brown fox jumps over the lazy dog, and then runs away again.");
    if (pitchAttr) lstrcatA(ssml, "</prosody>");
    lstrcatA(ssml, "</speak>");

    total = Render(ssml, &off, &len, &sr, &ch);
    if (!total || !len) { wsprintfA(line, "  %-22s   FAILED\n", label); Out(line); return; }

    h  = Hash(g_wav + off, len);
    f0 = MedianF0((const short *)(g_wav + off), len / (2 * (ch ? ch : 1)), sr);

    if (!pitchAttr) { g_baseHash = h; g_baseF0 = f0; }
    ratio = g_baseF0 ? MulDiv(f0, 1000, g_baseF0) : 0;

    wsprintfA(line, "  %-22s F0 %3d Hz   x%d.%03d   %s\n",
              label, f0, ratio / 1000, ratio % 1000,
              (pitchAttr && h == g_baseHash) ? "IDENTICAL to baseline (ignored)" : "");
    Out(line);
}

void WinMainCRTStartup(void)
{
    HMODULE combase = LoadLibraryA("combase.dll");
    HMODULE shcore  = LoadLibraryA("shcore.dll");
    PFN_RoInitialize roInit;
    HSTRING cls;
    IInspectable *insp = NULL;
    char line[128];
    DWORD total, off, len, sr; WORD ch;

    RoActivate = (PFN_RoActivateInstance)GetProcAddress(combase, "RoActivateInstance");
    WStrCreate = (PFN_WindowsCreateString)GetProcAddress(combase, "WindowsCreateString");
    WStrDelete = (PFN_WindowsDeleteString)GetProcAddress(combase, "WindowsDeleteString");
    StreamOver = (PFN_CreateStreamOverRAS)GetProcAddress(shcore, "CreateStreamOverRandomAccessStream");
    roInit     = (PFN_RoInitialize)GetProcAddress(combase, "RoInitialize");
    if (roInit) roInit(0);

    cls = MakeHS(RuntimeClass_Windows_Media_SpeechSynthesis_SpeechSynthesizer);
    if (FAILED(RoActivate(cls, &insp)) || !insp) { Out("cannot activate SpeechSynthesizer\n"); ExitProcess(1); }
    WStrDelete(cls);
    insp->lpVtbl->QueryInterface(insp, &GUID_ISpeechSynthesizer, (void **)&g_synth);
    insp->lpVtbl->Release(insp);
    if (!g_synth) { Out("no ISpeechSynthesizer\n"); ExitProcess(1); }

    total = Render("<speak version='1.0' xmlns='http://www.w3.org/2001/10/synthesis' xml:lang='en-US'>x</speak>",
                   &off, &len, &sr, &ch);
    wsprintfA(line, "Default OneCore voice - %lu Hz, %u ch\n\n", (unsigned long)sr, (unsigned)ch);
    Out(line);

    Out("Same sentence, varying <prosody pitch>:\n\n");
    Try("no pitch (BASELINE)", NULL);
    Out("\n  -- percentage (what Speakalive emits) --\n");
    Try("pitch='+0%'",   "+0%");
    Try("pitch='+25%'",  "+25%");
    Try("pitch='+50%'",  "+50%");
    Try("pitch='-50%'",  "-50%");
    Try("pitch='50%'",   "50%");
    Try("pitch='200%'",  "200%");
    Out("\n  -- semitones (documented form) --\n");
    Try("pitch='+2st'",  "+2st");
    Try("pitch='-2st'",  "-2st");
    Try("pitch='+6st'",  "+6st");
    Try("pitch='-6st'",  "-6st");
    Try("pitch='+12st'", "+12st");
    Out("\n  -- hertz (documented form) --\n");
    Try("pitch='+50Hz'", "+50Hz");
    Try("pitch='-50Hz'", "-50Hz");
    Try("pitch='250Hz'", "250Hz");
    Out("\n  -- enumerated (documented form) --\n");
    Try("pitch='default'", "default");
    Try("pitch='medium'",  "medium");
    Try("pitch='low'",     "low");
    Try("pitch='high'",    "high");
    Try("pitch='x-low'",   "x-low");
    Try("pitch='x-high'",  "x-high");

    /* Every position of Speakalive's pitch slider (pitchPct = slider * 5), to
     * see how much of the travel actually changes anything. */
    Out("\n  -- Speakalive pitch slider, all 21 positions (slider*5) --\n");
    {
        int sl;
        for (sl = -10; sl <= 10; sl++) {
            char attr[16], lab[40];
            int pct = sl * 5;
            if (pct >= 0) wsprintfA(attr, "+%d%%", pct);
            else          wsprintfA(attr, "%d%%", pct);
            /* wsprintf supports only a limited format subset - no '+' flag. */
            wsprintfA(lab, "slider %s%d -> '%s'", sl > 0 ? "+" : "", sl, attr);
            Try(lab, attr);
        }
    }

    g_synth->lpVtbl->Release(g_synth);
    ExitProcess(0);
}
