/* test_bsteng.c - exercise the BestSpeech back-end through the SpeechEngine
 * vtable, the way main.c drives it.
 *
 * Links the real bestspeech.obj, so this checks the actual shipping code path:
 * Detect() finding b32_tts.dll beside the executable, Init(), the voice list,
 * and SaveToFile() for each slider extreme.  Every render is measured -
 * duration for rate, autocorrelation F0 for pitch, peak amplitude for volume -
 * so the mappings can be confirmed rather than assumed.
 *
 * Speak() is deliberately not exercised here: it plays out loud and needs a
 * message pump, so it wants a real run of the app rather than a console test.
 */
#include <windows.h>
#include <mmsystem.h>
#include "../src/engine.h"
#include "../src/util.h"
#include "../src/audiofile.h"

/* Stand in for nocrt.obj and engine.obj: linking those would drag in
 * SpeakaliveMain and the other three back-ends, none of which this needs. */
int _fltused = 0x9875;
#pragma function(memset, memcpy)
void *__cdecl memset(void *d,int v,size_t n){ unsigned char*p=(unsigned char*)d; while(n--)*p++=(unsigned char)v; return d; }
void *__cdecl memcpy(void *d,const void *s,size_t n){ unsigned char*a=(unsigned char*)d; const unsigned char*b=(const unsigned char*)s; while(n--)*a++=*b++; return d; }

volatile long g_saveCancel = 0;
UINT Audio_DeviceId(void) { return AUDIO_DEV_DEFAULT; }

static void Out(const char *s){ DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &w, NULL); }

static short g_f0[8192];

/* Median F0 over voiced frames; see test_ocpitch.c.  11025 Hz mono input. */
static int MedianF0(const short *s, DWORD nsamp)
{
    const DWORD SR = 11025;
    DWORD frame = SR / 25, hop = SR / 50;
    DWORD minLag = SR / 400, maxLag = SR / 60;
    DWORD pos, nf = 0;

    if (maxLag >= frame / 2) maxLag = frame / 2 - 1;
    for (pos = 0; pos + frame < nsamp && nf < 8192; pos += hop) {
        const short *w = s + pos;
        __int64 e0 = 0, best = 0;
        DWORD lag, bestLag = 0, i;
        for (i = 0; i < frame; i++) e0 += (int)w[i] * (int)w[i];
        if (e0 < (__int64)(int)(frame * 400)) continue;
        for (lag = minLag; lag <= maxLag; lag++) {
            __int64 ac = 0;
            for (i = 0; i + lag < frame; i++) ac += (int)w[i] * (int)w[i + lag];
            if (ac > best) { best = ac; bestLag = lag; }
        }
        if (bestLag && ((best << 3) + (best << 1)) >= (e0 + e0 + e0))
            g_f0[nf++] = (short)(SR / bestLag);
    }
    if (!nf) return 0;
    { DWORD i, j;
      for (i = 1; i < nf; i++) { short v = g_f0[i]; for (j = i; j && g_f0[j-1] > v; j--) g_f0[j] = g_f0[j-1]; g_f0[j] = v; } }
    return g_f0[nf / 2];
}

static int PeakAmp(const short *s, DWORD nsamp)
{
    int peak = 0; DWORD i;
    for (i = 0; i < nsamp; i++) { int v = s[i] < 0 ? -s[i] : s[i]; if (v > peak) peak = v; }
    return peak;
}

static const char *TEXT = "The quick brown fox jumps over the lazy dog.";
static const char *WAVP = "C:\\git\\Speakalive\\build\\bsteng.wav";

/* Render through SaveToFile and report whichever measure was asked for. */
static void Render(SpeechEngine *e, const char *label, const char *text,
                   BOOL asXml, int what /*0=ms 1=F0 2=peak*/)
{
    char line[200];
    BYTE *pcm = NULL; DWORD len = 0; WAVEFORMATEX fmt;

    DeleteFileA(WAVP);
    if (!e->SaveToFile(e, text, asXml, WAVP, FMT_WAV, 1)) {
        wsprintfA(line, "  %-26s SaveToFile FAILED\n", label); Out(line); return;
    }
    if (!AudioFile_ReadWavPcm(WAVP, &pcm, &len, &fmt) || !pcm || !len) {
        wsprintfA(line, "  %-26s readback FAILED\n", label); Out(line);
        if (pcm) Mem_Free(pcm);
        return;
    }
    if (what == 1)
        wsprintfA(line, "  %-26s %5lu ms   F0 %3d Hz\n", label,
                  (unsigned long)(len * 1000 / fmt.nAvgBytesPerSec),
                  MedianF0((const short *)pcm, len / 2));
    else if (what == 2)
        wsprintfA(line, "  %-26s %5lu ms   peak %5d\n", label,
                  (unsigned long)(len * 1000 / fmt.nAvgBytesPerSec),
                  PeakAmp((const short *)pcm, len / 2));
    else
        wsprintfA(line, "  %-26s %5lu ms   (%lu Hz, %u ch)\n", label,
                  (unsigned long)(len * 1000 / fmt.nAvgBytesPerSec),
                  (unsigned long)fmt.nSamplesPerSec, (unsigned)fmt.nChannels);
    Out(line);
    Mem_Free(pcm);
}

void WinMainCRTStartup(void)
{
    SpeechEngine *e = Bestspeech_Get();
    Voice *voices = NULL;
    char line[200];
    int n, i;

    if (!e) { Out("Bestspeech_Get returned NULL\n"); ExitProcess(1); }

    if (!e->Detect()) {
        Out("Detect() FAILED - b32_tts.dll not found beside the exe\n");
        ExitProcess(1);
    }
    Out("Detect() OK - found b32_tts.dll beside the executable.\n");

    if (!e->Init(e)) { Out("Init() FAILED\n"); ExitProcess(1); }
    Out("Init() OK.\n\n");

    n = e->GetVoices(e, &voices);
    wsprintfA(line, "GetVoices() -> %d voices:\n  ", n); Out(line);
    for (i = 0; i < n; i++) { Out(voices[i].name); Out(i % 7 == 6 ? "\n  " : "  "); }
    Out("\n\n");

    wsprintfA(line, "supportsPitch=%d supportsVolume=%d id=%s display=%s\n\n",
              e->supportsPitch, e->supportsVolume, e->id, e->display);
    Out(line);

    e->SetVoice(e, 0);          /* Fred */
    e->SetPitch(e, 0);
    e->SetVolume(e, 100);

    Out("Rate slider (voice Fred, pitch 0, volume 100):\n");
    for (i = -10; i <= 10; i += 5) {
        char lab[48];
        wsprintfA(lab, "rate %s%d", i > 0 ? "+" : "", i);
        e->SetRate(e, i);
        Render(e, lab, TEXT, FALSE, 0);
    }

    Out("\nPitch slider (rate 0):\n");
    e->SetRate(e, 0);
    for (i = -10; i <= 10; i += 5) {
        char lab[48];
        wsprintfA(lab, "pitch %s%d", i > 0 ? "+" : "", i);
        e->SetPitch(e, i);
        Render(e, lab, TEXT, FALSE, 1);
    }

    Out("\nVolume slider (rate 0, pitch 0):\n");
    e->SetPitch(e, 0);
    for (i = 0; i <= 100; i += 25) {
        char lab[48];
        wsprintfA(lab, "volume %d", i);
        e->SetVolume(e, i);
        Render(e, lab, TEXT, FALSE, 2);
    }

    Out("\nEach voice at default settings:\n");
    e->SetVolume(e, 100);
    for (i = 0; i < n; i++) {
        char lab[64];
        e->SetVoice(e, i);
        wsprintfA(lab, "voice %d (%s)", i, voices[i].name);
        Render(e, lab, TEXT, FALSE, 1);
    }

    Out("\nMarkup box OFF vs ON (voice Fred), user text contains ~f300]:\n");
    e->SetVoice(e, 0);
    Render(e, "plain (tilde neutralised)", "~f300]The quick brown fox.", FALSE, 1);
    Render(e, "markup (codes honoured)",   "~f300]The quick brown fox.", TRUE,  1);

    DeleteFileA(WAVP);
    e->Shutdown(e);
    Out("\nShutdown() OK.\n");
    ExitProcess(0);
}
