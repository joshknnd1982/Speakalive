/* test_bstspeak.c - exercise the BestSpeech Speak() path end to end.
 *
 * This is the path the back-end test cannot reach: worker thread -> TtsWav
 * (which pumps that thread's message queue) -> WM_SA_BSTPLAY on the UI thread
 * -> waveOut -> WM_SA_DONE.  The risks worth proving are that TtsWav pumping
 * on the worker does not deadlock against the UI thread or swallow the main
 * window's messages, and that Stop/Pause/Resume behave.
 *
 * Volume is set to 0, which is ~g-68] - silent - so this makes no noise while
 * still driving the whole pipeline.
 */
#include <windows.h>
#include <mmsystem.h>
#include "../src/engine.h"
#include "../src/util.h"

int _fltused = 0x9875;
#pragma function(memset, memcpy)
void *__cdecl memset(void *d,int v,size_t n){ unsigned char*p=(unsigned char*)d; while(n--)*p++=(unsigned char)v; return d; }
void *__cdecl memcpy(void *d,const void *s,size_t n){ unsigned char*a=(unsigned char*)d; const unsigned char*b=(const unsigned char*)s; while(n--)*a++=*b++; return d; }

volatile long g_saveCancel = 0;
UINT Audio_DeviceId(void) { return AUDIO_DEV_DEFAULT; }

static void Out(const char *s){ DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &w, NULL); }

static int g_done, g_played;

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM wp, LPARAM lp)
{
    switch (m) {
    case WM_SA_BSTPLAY:
        g_played++;
        Bestspeech_DoPlay((void *)wp, (long)lp);
        return 0;
    case WM_SA_DONE:
        g_done++;
        return 0;
    }
    return DefWindowProcA(h, m, wp, lp);
}

/* Pump until done or timeout.  Also proves the UI thread stays responsive:
 * a WM_NULL we post to ourselves must come back while synthesis is running. */
static BOOL PumpUntilDone(HWND w, DWORD timeoutMs, int *sawPing)
{
    DWORD start = GetTickCount();
    MSG msg;
    *sawPing = 0;
    PostMessageA(w, WM_NULL, 0, 0);
    while (!g_done) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_NULL) *sawPing = 1;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (GetTickCount() - start > timeoutMs) return FALSE;
        Sleep(10);
    }
    return TRUE;
}

void WinMainCRTStartup(void)
{
    SpeechEngine *e = Bestspeech_Get();
    WNDCLASSA wc;
    HWND w;
    Voice *voices = NULL;
    char line[160];
    int n, ping;
    DWORD t;

    if (!e->Detect()) { Out("Detect() FAILED\n"); ExitProcess(1); }
    if (!e->Init(e))  { Out("Init() FAILED\n");   ExitProcess(1); }
    n = e->GetVoices(e, &voices);
    wsprintfA(line, "Init OK, %d voices\n", n); Out(line);

    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = GetModuleHandleA(NULL);
    wc.lpszClassName = "bstspeak_test";
    RegisterClassA(&wc);
    w = CreateWindowExA(0, "bstspeak_test", "", 0, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
    if (!w) { Out("window failed\n"); ExitProcess(1); }

    e->SetVoice(e, 0);
    e->SetRate(e, 0);
    e->SetPitch(e, 0);
    e->SetVolume(e, 0);      /* ~g-68] - silent, but the full path still runs */

    /* 1. a normal utterance */
    Out("\n1. Speak() to completion\n");
    g_done = g_played = 0;
    t = GetTickCount();
    if (!e->Speak(e, "The quick brown fox jumps over the lazy dog.", FALSE, w)) {
        Out("   Speak() returned FALSE\n"); ExitProcess(1);
    }
    if (!PumpUntilDone(w, 30000, &ping)) { Out("   TIMED OUT - deadlock?\n"); ExitProcess(1); }
    wsprintfA(line, "   done in %lu ms, WM_SA_BSTPLAY x%d, UI stayed responsive: %s\n",
              (unsigned long)(GetTickCount() - t), g_played, ping ? "yes" : "NO");
    Out(line);
    wsprintfA(line, "   IsSpeaking() after done: %d\n", e->IsSpeaking(e)); Out(line);

    /* 2. pause / resume mid-playback */
    Out("\n2. Pause / Resume\n");
    g_done = g_played = 0;
    e->SetRate(e, -8);       /* slow, so there is time to catch it playing */
    e->Speak(e, "The quick brown fox jumps over the lazy dog.", FALSE, w);
    {
        MSG msg;
        DWORD start = GetTickCount();
        while (!g_played && GetTickCount() - start < 30000) {
            while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&msg); DispatchMessageA(&msg); }
            Sleep(5);
        }
    }
    wsprintfA(line, "   Pause()  -> %d\n", e->Pause(e));  Out(line);
    wsprintfA(line, "   Resume() -> %d\n", e->Resume(e)); Out(line);
    wsprintfA(line, "   Stop()   -> %d\n", e->Stop(e));   Out(line);
    wsprintfA(line, "   IsSpeaking() after stop: %d\n", e->IsSpeaking(e)); Out(line);

    /* 3. supersede: three requests in a row, only the last should play */
    Out("\n3. Rapid re-speak (supersession)\n");
    g_done = g_played = 0;
    e->SetRate(e, 0);
    e->Speak(e, "First utterance that should be abandoned.", FALSE, w);
    e->Speak(e, "Second utterance that should be abandoned.", FALSE, w);
    e->Speak(e, "Third utterance, this is the one that plays.", FALSE, w);
    if (!PumpUntilDone(w, 30000, &ping)) { Out("   TIMED OUT\n"); ExitProcess(1); }
    wsprintfA(line, "   WM_SA_BSTPLAY delivered x%d (1 expected, extras are harmless)\n", g_played);
    Out(line);

    /* 4. markup path through Speak */
    Out("\n4. Speak() with markup on\n");
    g_done = g_played = 0;
    e->Speak(e, "~f300]High pitched text.", TRUE, w);
    if (!PumpUntilDone(w, 30000, &ping)) { Out("   TIMED OUT\n"); ExitProcess(1); }
    Out("   completed\n");

    e->Shutdown(e);
    DestroyWindow(w);
    Out("\nShutdown OK - no deadlock.\n");
    ExitProcess(0);
}
