/* win.h - the few names of windows.h and util.h that the files in src/shared use.
 *
 * Those files are the ones the Windows program and this one have in common. */
#ifndef SPEAKALIVE_WIN_H
#define SPEAKALIVE_WIN_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int      BOOL;
typedef uint32_t DWORD;
typedef size_t   SIZE_T;

#ifndef FALSE
#define FALSE 0
#endif
#ifndef TRUE
#define TRUE 1
#endif

#define lstrlenA(s)     ((int)strlen(s))
#define lstrcmpA(a, b)  strcmp((a), (b))
#define lstrcpyA(d, s)  strcpy((d), (s))
#define wsprintfA       sprintf

static inline char *lstrcpynA(char *d, const char *s, int n)
{
    int i = 0;
    if (n <= 0) return d;
    for (; i < n - 1 && s[i]; i++) d[i] = s[i];
    d[i] = 0;
    return d;
}

/* linux/src/shared.c */
void *Mem_Alloc(SIZE_T n);
void *Mem_ReAlloc(void *p, SIZE_T n);
void  Mem_Free(void *p);
char *StrDupA(const char *s);
char *XmlEscapeA(const char *s);
void  IntToStr(int v, char *buf, int bufLen);

#endif
