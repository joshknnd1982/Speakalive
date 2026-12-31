/* voicenames.h - the .savn file with the names the user gave to voices.
 *
 * The file is one header line then one TAB-separated line per name:
 *     <original name><TAB><friendly name>
 * Voice names never contain a tab or a line break, so the format needs no
 * escaping.
 *
 * Used by the Windows program (included by main.c) and by the Linux one.  It needs
 * windows.h and util.h, or linux/src/win.h, which has the few names they give. */

#define SA_VNBACKUP_TAG "Speakalive Voice Names"
#define SA_VNBACKUP_HDR SA_VNBACKUP_TAG " 1"

/* One line of the file.  'line' holds both names and four more characters. */
static void VoiceNamesLine(char *line, const char *orig, const char *friendly)
{
    wsprintfA(line, "%s\t%s\r\n", orig, friendly);
}

/* Reads the 'read' bytes of a file in 'buf' (with room for a 0 behind them, and
 * cut into pieces on the way), and gives each name to 'set'.  Returns how many
 * there were, or -1 if this is not our file. */
static int VoiceNamesRead(char *buf, DWORD read,
                          void (*set)(const char *orig, const char *friendly))
{
    char *p, *limit;
    int   count = 0;
    DWORD taglen;

    /* The file must start with our tag, otherwise it is not our backup. */
    taglen = (DWORD)lstrlenA(SA_VNBACKUP_TAG);
    if (read < taglen || memcmp(buf, SA_VNBACKUP_TAG, taglen) != 0) return -1;

    p = buf;
    limit = buf + read;
    while (p < limit && *p != '\n') p++;   /* skip the header line */
    if (p < limit) p++;

    /* Each remaining line: <original><TAB><friendly>. */
    while (p < limit) {
        char *ls = p, *le, *tab;
        while (p < limit && *p != '\n') p++;
        le = p;
        if (p < limit) p++;                       /* step past '\n' */
        if (le > ls && le[-1] == '\r') le--;      /* drop a trailing CR */
        *le = 0;                                   /* terminate this line */
        for (tab = ls; tab < le && *tab != '\t'; tab++) ;
        if (tab < le) {
            *tab = 0;                              /* split original / friendly */
            if (ls[0] && tab[1]) {
                set(ls, tab + 1);
                count++;
            }
        }
    }
    return count;
}
