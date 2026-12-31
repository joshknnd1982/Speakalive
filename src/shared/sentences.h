/* sentences.h - the date and the time as words, and the numbers beside the sliders.
 *
 * Used by the Windows program (included by main.c) and by the Linux one.  It needs
 * windows.h and util.h, or linux/src/win.h, which has the few names they give. */

static void FormatSigned(int v, char *buf, int len)
{
    if (v > 0) { buf[0] = '+'; IntToStr(v, buf + 1, len - 1); }
    else IntToStr(v, buf, len);
}

/* The date, e.g. "Saturday, July 11th, 2026".  'buf' holds at least 80 characters,
 * 'dayOfWeek' counts from Sunday = 0 and 'month' from January = 1. */
static void DateSentence(char *buf, int dayOfWeek, int d, int month, int year)
{
    static const char *days[] = { "Sunday","Monday","Tuesday","Wednesday",
                                  "Thursday","Friday","Saturday" };
    static const char *months[] = { "January","February","March","April","May",
                                    "June","July","August","September","October",
                                    "November","December" };
    const char *suffix;
    if (d >= 11 && d <= 13) suffix = "th";
    else switch (d % 10) {
        case 1:  suffix = "st"; break;
        case 2:  suffix = "nd"; break;
        case 3:  suffix = "rd"; break;
        default: suffix = "th"; break;
    }
    wsprintfA(buf, "%s, %s %d%s, %d", days[dayOfWeek % 7],
              months[(month - 1) % 12], d, suffix, year);
}

/* The time in 12-hour form, e.g. "4:42 PM".  'buf' holds at least 40 characters. */
static void TimeSentence(char *buf, int hour, int minute)
{
    int h12 = hour % 12; if (h12 == 0) h12 = 12;
    wsprintfA(buf, "%d:%02d %s", h12, minute, hour < 12 ? "AM" : "PM");
}
