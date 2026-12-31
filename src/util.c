/* util.c - helper implementations (see util.h). */
#include "util.h"

static HANDLE g_heap;

static HANDLE Heap(void)
{
    if (!g_heap) g_heap = GetProcessHeap();
    return g_heap;
}

void *Mem_Alloc(SIZE_T n)
{
    if (n == 0) n = 1;
    return HeapAlloc(Heap(), HEAP_ZERO_MEMORY, n);
}

void *Mem_ReAlloc(void *p, SIZE_T n)
{
    if (n == 0) n = 1;
    if (!p) return Mem_Alloc(n);
    return HeapReAlloc(Heap(), HEAP_ZERO_MEMORY, p, n);
}

void Mem_Free(void *p)
{
    if (p) HeapFree(Heap(), 0, p);
}

WCHAR *AnsiToWide(const char *s)
{
    int    n;
    WCHAR *w;
    if (!s) return NULL;
    n = MultiByteToWideChar(CP_ACP, 0, s, -1, NULL, 0);
    if (n <= 0) return NULL;
    w = (WCHAR *)Mem_Alloc((SIZE_T)n * sizeof(WCHAR));
    if (!w) return NULL;
    MultiByteToWideChar(CP_ACP, 0, s, -1, w, n);
    return w;
}

char *WideToAnsi(const WCHAR *w)
{
    int   n;
    char *s;
    if (!w) return NULL;
    n = WideCharToMultiByte(CP_ACP, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return NULL;
    s = (char *)Mem_Alloc((SIZE_T)n);
    if (!s) return NULL;
    WideCharToMultiByte(CP_ACP, 0, w, -1, s, n, NULL, NULL);
    return s;
}

#include "shared/textutil.h"    /* StrDupA, XmlEscapeA, IntToStr */
