/* webread.c - download a web page (WinINet) and turn it into readable text.
 *
 * Like Speakonia's "read web page", this is a pragmatic HTML-to-text reducer,
 * not a full parser: it drops <script>/<style>/comments, turns tags into line
 * breaks or spaces, decodes the common entities, and collapses whitespace.
 * WinINet is used because it ships on every Windows from 2000 up, handles
 * HTTPS and redirects, and honours the system proxy. */
#include <windows.h>
#include <wininet.h>

#include "util.h"
#include "webread.h"

#define MAX_FETCH (16u * 1024u * 1024u)   /* refuse pages larger than 16 MB */

#include "shared/htmltext.h"    /* HtmlToText */

/* ---- networking ------------------------------------------------------ */

static DWORD g_lastBytes = 0;   /* raw bytes the last fetch downloaded          */
static DWORD g_lastErr   = 0;   /* WinINet error if the last fetch failed, else 0 */

DWORD Web_LastBytes(void) { return g_lastBytes; }
DWORD Web_LastError(void) { return g_lastErr; }

static BOOL FetchRaw(const char *url, char **outBuf, DWORD *outLen)
{
    HINTERNET hNet, hUrl;
    char *buf;
    DWORD  cap = 65536, len = 0;

    *outBuf = NULL; *outLen = 0;
    g_lastBytes = 0; g_lastErr = 0;
    hNet = InternetOpenA("Speakalive", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!hNet) { g_lastErr = GetLastError(); return FALSE; }

    /* Bound every stage so a stuck connect/receive fails with an error instead
     * of hanging the fetch thread forever (seen on Windows 98) - the UI then
     * reports the WinINet error code rather than doing nothing. */
    {
        DWORD t = 15000;   /* 15 seconds */
        InternetSetOptionA(hNet, INTERNET_OPTION_CONNECT_TIMEOUT, &t, sizeof(t));
        InternetSetOptionA(hNet, INTERNET_OPTION_SEND_TIMEOUT,    &t, sizeof(t));
        InternetSetOptionA(hNet, INTERNET_OPTION_RECEIVE_TIMEOUT, &t, sizeof(t));
    }

    hUrl = InternetOpenUrlA(hNet, url, NULL, 0,
                            INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_UI |
                            INTERNET_FLAG_NO_CACHE_WRITE, 0);
    if (!hUrl) { g_lastErr = GetLastError(); InternetCloseHandle(hNet); return FALSE; }

    buf = (char *)Mem_Alloc(cap);
    if (!buf) { g_lastErr = ERROR_NOT_ENOUGH_MEMORY; InternetCloseHandle(hUrl); InternetCloseHandle(hNet); return FALSE; }

    for (;;) {
        DWORD got = 0;
        if (cap - len < 8192) {
            DWORD nc = cap * 2;
            char *nb;
            if (nc > MAX_FETCH) nc = MAX_FETCH;
            if (nc <= cap) break;          /* size cap reached */
            nb = (char *)Mem_ReAlloc(buf, nc);
            if (!nb) break;
            buf = nb; cap = nc;
        }
        if (!InternetReadFile(hUrl, buf + len, cap - len - 1, &got)) {
            if (len == 0) g_lastErr = GetLastError();   /* nothing read at all */
            break;
        }
        if (got == 0) break;               /* end of stream */
        len += got;
    }
    InternetCloseHandle(hUrl);
    InternetCloseHandle(hNet);

    buf[len] = 0;
    g_lastBytes = len;
    *outBuf = buf; *outLen = len;
    return len > 0;
}

/* Convert downloaded bytes (assumed UTF-8, falling back to the system code
 * page) to an ANSI string for the edit control. */
static char *ToAnsi(const char *s)
{
    int  wn;
    UINT cp = CP_UTF8;
    DWORD fl = MB_ERR_INVALID_CHARS;
    WCHAR *w;
    char  *a;

    wn = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s, -1, NULL, 0);
    if (wn <= 0) { cp = CP_ACP; fl = 0; wn = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0); }
    if (wn <= 0) return NULL;
    w = (WCHAR *)Mem_Alloc((SIZE_T)wn * sizeof(WCHAR));
    if (!w) return NULL;
    MultiByteToWideChar(cp, fl, s, -1, w, wn);
    a = WideToAnsi(w);
    Mem_Free(w);
    return a;
}

char *Web_FetchText(const char *url)
{
    char *raw, *text, *ansi;
    DWORD rawLen;
    if (!FetchRaw(url, &raw, &rawLen)) return NULL;
    text = HtmlToText(raw);
    Mem_Free(raw);
    if (!text) return NULL;
    ansi = ToAnsi(text);
    Mem_Free(text);
    return ansi;
}
