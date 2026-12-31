/* markup.h - finds the mistake in the markup the user typed, and names it.
 *
 * Used by the Windows program (included by main.c) and by the Linux one.  It needs
 * windows.h and util.h, or linux/src/win.h, which has the few names they give. */

/* Best-effort well-formedness check of the XML/SSML the user typed, so a failed
 * speak can say SPECIFICALLY what is wrong (unclosed tag, mismatched tag, a '<'
 * where a '>' was meant, an unmatched quote) instead of a vague "check your
 * markup".  Returns NULL when it looks well-formed, else a message in g_mkMsg.
 * It checks structure, not the tag vocabulary - unknown tags still reach the
 * engine, which reports those separately. */
static char g_mkMsg[256];
static char g_mkStack[32][64];   /* names of currently-open tags */

static const char *CheckMarkup(const char *t)
{
    int depth = 0, i = 0;
    while (t[i]) {
        if (t[i] != '<') { i++; continue; }    /* a bare '>' is legal in content */

        /* Skip XML declarations <?...?> and comments / doctype <!...>. */
        if (t[i + 1] == '?' || t[i + 1] == '!') {
            i += 2;
            while (t[i] && t[i] != '>') i++;
            if (!t[i]) { lstrcpynA(g_mkMsg,
                "A '<?' or '<!' section was opened but never closed with '>'.",
                sizeof(g_mkMsg)); return g_mkMsg; }
            i++;
            continue;
        }
        /* '<' followed by a space or nothing is a literal less-than, not a tag. */
        if (t[i + 1] == ' ' || t[i + 1] == '\t' || t[i + 1] == '\r' ||
            t[i + 1] == '\n' || t[i + 1] == '>' || t[i + 1] == 0) {
            lstrcpynA(g_mkMsg, "A '<' is followed by a space or nothing, so it reads "
                "as a literal less-than sign. To speak a literal <, write it as &lt;.",
                sizeof(g_mkMsg));
            return g_mkMsg;
        }
        {
            int  isClose = (t[i + 1] == '/');
            char name[64];
            int  nl = 0, selfClose = 0;
            int  j = i + 1 + (isClose ? 1 : 0);
            char q = 0;                          /* open quote char, or 0 */

            while (t[j] == ' ' || t[j] == '\t') j++;
            while (t[j] && t[j] != ' ' && t[j] != '\t' && t[j] != '>' &&
                   t[j] != '/' && t[j] != '<' && t[j] != '\r' && t[j] != '\n') {
                if (nl < 63) name[nl++] = t[j];
                j++;
            }
            name[nl] = 0;
            if (nl == 0 && !isClose) {
                lstrcpynA(g_mkMsg, "A '<' is not followed by a tag name.", sizeof(g_mkMsg));
                return g_mkMsg;
            }
            /* Scan to the tag's '>', tracking quoted attribute values. */
            while (t[j]) {
                char c = t[j];
                if (q) { if (c == q) q = 0; j++; continue; }
                if (c == '"' || c == '\'') { q = c; j++; continue; }
                if (c == '<') {
                    wsprintfA(g_mkMsg, "Inside the tag <%s ...> there is a '<' before "
                        "the '>' that should close it. Did you mean '>', or is a '>' missing?", name);
                    return g_mkMsg;
                }
                if (c == '>') { if (t[j - 1] == '/') selfClose = 1; break; }
                j++;
            }
            if (!t[j]) {
                if (q) wsprintfA(g_mkMsg, "A quote mark is not matched in the tag <%s ...> - "
                                 "check for a missing or extra quote around an attribute value.", name);
                else   wsprintfA(g_mkMsg, "The tag <%s ...> was opened with '<' but never closed with '>'.", name);
                return g_mkMsg;
            }
            i = j + 1;
            if (isClose) {
                if (depth == 0) {
                    wsprintfA(g_mkMsg, "There is a closing tag </%s> with no matching opening tag before it.", name);
                    return g_mkMsg;
                }
                if (lstrcmpA(g_mkStack[depth - 1], name) != 0) {
                    wsprintfA(g_mkMsg, "The closing tag </%s> does not match the open tag <%s> - "
                              "tags must be closed in the order they were opened.", name, g_mkStack[depth - 1]);
                    return g_mkMsg;
                }
                depth--;
            } else if (!selfClose) {
                if (depth < 32) lstrcpynA(g_mkStack[depth++], name, 64);
            }
        }
    }
    if (depth > 0) {
        wsprintfA(g_mkMsg, "The tag <%s> was opened but never closed - add a matching </%s>.",
                  g_mkStack[depth - 1], g_mkStack[depth - 1]);
        return g_mkMsg;
    }
    return NULL;
}

/* Does the text actually contain a markup tag (an element, processing
 * instruction, or declaration)?  Used so a failed speak only blames the markup
 * when there is some - a plain sentence that a voice simply cannot say is a
 * voice problem, not a tag-support one, even with XML/SSML mode on. */
static BOOL TextHasMarkup(const char *t)
{
    const char *p;
    for (p = t; *p; p++) {
        if (p[0] == '<') {
            char c = p[1];
            if (c == '/' || c == '?' || c == '!' ||
                (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))
                return TRUE;
        }
    }
    return FALSE;
}
