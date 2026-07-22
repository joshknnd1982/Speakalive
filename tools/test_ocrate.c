/* test_ocrate.c - what does OneCore actually do with <prosody rate="...">?
 *
 * Speakalive maps its -10..10 rate slider to  ratePct = 100 + rate*10  and emits
 * <prosody rate='NNN%'>.  Slider default (0) therefore emits rate='100%', which
 * under W3C SSML 1.1 means "no change".  Users report OneCore is very fast at
 * the default, which is what you would hear if the Windows engine instead read
 * the percentage as a RELATIVE change (100% faster = 2x).
 *
 * This renders the same sentence through the default OneCore voice with a range
 * of rate spellings and prints the resulting audio duration.  Compare each row
 * against the "no prosody" baseline: whichever spelling matches the baseline is
 * the true neutral value.
 */
#include <windows.h>
#include <windows.media.speechsynthesis.h>

typedef __x_ABI_CWindows_CMedia_CSpeechSynthesis_CISpeechSynthesizer     ISynth;
typedef __x_ABI_CWindows_CMedia_CSpeechSynthesis_CISpeechSynthesisStream ISynthStream;
typedef __FIAsyncOperation_1_Windows__CMedia__CSpeechSynthesis__CSpeechSynthesisStream IAsyncSynthOp;

static const GUID GUID_ISpeechSynthesizer =
    {0xce9f7c76,0x97f4,0x4ced,{0xad,0x68,0xd5,0x1c,0x45,0x8e,0x45,0xc6}};
static const GUID GUID_ISpeechSynthesizer2 =
    {0xa7c5ecb2,0x4339,0x4d6a,{0xbb,0xf8,0xc7,0xa4,0xf1,0x54,0x4c,0x2e}};
static const GUID GUID_ISpeechSynthesizerOptions2 =
    {0x1cbef60e,0x119c,0x4bed,{0xb1,0x18,0xd2,0x50,0xc3,0xa2,0x57,0x93}};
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
static HANDLE  g_heap;

static HSTRING MakeHS(const WCHAR *s)
{
    HSTRING h = NULL;
    WStrCreate(s, (UINT32)lstrlenW(s), &h);
    return h;
}

/* Render one SSML document; return duration in ms (0 = failed). */
static DWORD RenderMs(const char *ssmlA, DWORD *outBytes)
{
    WCHAR  wbuf[1024];
    HSTRING hs;
    IAsyncSynthOp *op = NULL;
    IAsyncInfo    *info = NULL;
    ISynthStream  *strm = NULL;
    IStream       *ps = NULL;
    static BYTE    buf[4 * 1024 * 1024];
    DWORD used = 0, i, avg = 0, dataLen = 0;
    HRESULT hr;

    *outBytes = 0;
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
        if (FAILED(ps->lpVtbl->Read(ps, buf + used, 65536, &got)) || got == 0) break;
        used += got;
        if (used + 65536 > sizeof(buf)) break;
    }
    ps->lpVtbl->Release(ps);
    *outBytes = used;
    if (used < 44) return 0;

    /* Walk the RIFF chunks for nAvgBytesPerSec and the data chunk size. */
    for (i = 12; i + 8 <= used; ) {
        DWORD id  = *(DWORD *)(buf + i);
        DWORD len = *(DWORD *)(buf + i + 4);
        if (id == 0x20746d66 /* "fmt " */ && i + 8 + 16 <= used)
            avg = *(DWORD *)(buf + i + 8 + 8);
        else if (id == 0x61746164 /* "data" */) {
            dataLen = len;
            if (dataLen == 0 || i + 8 + dataLen > used) dataLen = used - (i + 8);
            break;
        }
        i += 8 + len + (len & 1);
        if (len == 0) break;
    }
    if (!avg) return 0;
    if (!dataLen) dataLen = used - 44;
    return MulDiv(dataLen, 1000, avg);
}

static void Try(const char *label, const char *rateAttr)
{
    static char ssml[1024];
    char line[160];
    DWORD bytes = 0, ms;

    lstrcpyA(ssml, "<speak version='1.0' xmlns='http://www.w3.org/2001/10/synthesis' xml:lang='en-US'>");
    if (rateAttr) { lstrcatA(ssml, "<prosody rate='"); lstrcatA(ssml, rateAttr); lstrcatA(ssml, "'>"); }
    lstrcatA(ssml, "The quick brown fox jumps over the lazy dog, and then runs away again.");
    if (rateAttr) lstrcatA(ssml, "</prosody>");
    lstrcatA(ssml, "</speak>");

    ms = RenderMs(ssml, &bytes);
    wsprintfA(line, "  %-24s %6lu ms   (%lu bytes)%s\n", label,
              (unsigned long)ms, (unsigned long)bytes, ms ? "" : "   <-- FAILED");
    Out(line);
}

static void TryOption(const char *label, double rate)
{
    __x_ABI_CWindows_CMedia_CSpeechSynthesis_CISpeechSynthesizer2 *s2 = NULL;
    __x_ABI_CWindows_CMedia_CSpeechSynthesis_CISpeechSynthesizerOptions  *opt = NULL;
    __x_ABI_CWindows_CMedia_CSpeechSynthesis_CISpeechSynthesizerOptions2 *o2 = NULL;

    if (FAILED(g_synth->lpVtbl->QueryInterface(g_synth, &GUID_ISpeechSynthesizer2, (void **)&s2)) || !s2) {
        Out("  (ISpeechSynthesizer2 unavailable - pre-1709 Windows)\n"); return;
    }
    s2->lpVtbl->get_Options(s2, &opt);
    s2->lpVtbl->Release(s2);
    if (!opt) { Out("  (no Options)\n"); return; }
    if (SUCCEEDED(opt->lpVtbl->QueryInterface(opt, &GUID_ISpeechSynthesizerOptions2, (void **)&o2)) && o2) {
        o2->lpVtbl->put_SpeakingRate(o2, rate);
        o2->lpVtbl->Release(o2);
        Try(label, NULL);
    } else {
        Out("  (ISpeechSynthesizerOptions2 unavailable)\n");
    }
    opt->lpVtbl->Release(opt);
}

void WinMainCRTStartup(void)
{
    HMODULE combase = LoadLibraryA("combase.dll");
    HMODULE shcore  = LoadLibraryA("shcore.dll");
    PFN_RoInitialize roInit;
    HSTRING cls;
    IInspectable *insp = NULL;

    g_heap = GetProcessHeap();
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

    Out("Default OneCore voice, same sentence, varying <prosody rate>:\n\n");
    Try("no prosody (BASELINE)", NULL);
    Out("\n  -- percentage spellings --\n");
    Try("rate='0%'",     "0%");
    Try("rate='+0%'",    "+0%");
    Try("rate='50%'",    "50%");
    Try("rate='100%'",   "100%");   /* what Speakalive emits at slider 0 */
    Try("rate='200%'",   "200%");
    Try("rate='-50%'",   "-50%");
    Try("rate='+50%'",   "+50%");
    Try("rate='+100%'",  "+100%");
    Out("\n  -- multiplier spellings --\n");
    Try("rate='0.5'",    "0.5");
    Try("rate='1'",      "1");
    Try("rate='1.0'",    "1.0");
    Try("rate='2'",      "2");
    Out("\n  -- enumerated --\n");
    Try("rate='default'", "default");
    Try("rate='medium'",  "medium");
    Try("rate='slow'",    "slow");
    Try("rate='fast'",    "fast");
    Out("\n  -- Speakalive slider, OLD mapping (100 + rate*10) --\n");
    Try("slider -10 -> '20%'",   "20%");
    Try("slider  0  -> '100%'",  "100%");
    Try("slider +10 -> '200%'",  "200%");
    Out("\n  -- Speakalive slider, NEW mapping (signed relative) --\n");
    Try("slider -10 -> '-50%'",  "-50%");
    Try("slider  -5 -> '-25%'",  "-25%");
    Try("slider  0  -> '+0%'",   "+0%");
    Try("slider  +5 -> '+100%'", "+100%");
    Try("slider +10 -> '+200%'", "+200%");
    Out("\n  -- SpeechSynthesizerOptions.SpeakingRate (no prosody) --\n");
    TryOption("SpeakingRate=0.5", 0.5);
    TryOption("SpeakingRate=1.0", 1.0);
    TryOption("SpeakingRate=2.0", 2.0);

    g_synth->lpVtbl->Release(g_synth);
    ExitProcess(0);
}
