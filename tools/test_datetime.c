/* test_datetime.c - verify the date/time phrasing mirrored verbatim from
 * DoSpeakDate/DoSpeakTime in main.c (ordinal suffix, 12-hour clock, AM/PM,
 * zero-padded minutes).  Takes explicit fields so fixed cases can be checked. */
#include <windows.h>

static void Out(const char *s){ DWORD w; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), s, lstrlenA(s), &w, NULL); }
static int g_fail = 0;

static const char *days[]   = { "Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday" };
static const char *months[] = { "January","February","March","April","May","June","July","August",
                                "September","October","November","December" };

static void MakeDate(char *buf, int dow, int month, int day, int year){
    const char *suffix;
    if (day >= 11 && day <= 13) suffix = "th";
    else switch (day % 10) { case 1: suffix="st"; break; case 2: suffix="nd"; break;
                             case 3: suffix="rd"; break; default: suffix="th"; break; }
    wsprintfA(buf, "%s, %s %d%s, %d", days[dow % 7], months[(month - 1) % 12], day, suffix, year);
}
static void MakeTime(char *buf, int hour24, int minute){
    int h12 = hour24 % 12; if (h12 == 0) h12 = 12;
    wsprintfA(buf, "%d:%02d %s", h12, minute, hour24 < 12 ? "AM" : "PM");
}

static void ChkDate(int dow,int mo,int d,int y,const char *want){
    char b[80], line[220]; MakeDate(b, dow, mo, d, y);
    int ok = lstrcmpA(b, want) == 0;
    wsprintfA(line, "  [%s] %-34s (want %s)\n", ok?"PASS":"FAIL", b, want); Out(line); if(!ok) g_fail=1;
}
static void ChkTime(int h,int m,const char *want){
    char b[40], line[120]; MakeTime(b, h, m);
    int ok = lstrcmpA(b, want) == 0;
    wsprintfA(line, "  [%s] %-12s (want %s)\n", ok?"PASS":"FAIL", b, want); Out(line); if(!ok) g_fail=1;
}

void __cdecl WinMainCRTStartup(void){
    Out("== dates (ordinal suffix) ==\n");
    ChkDate(6, 7, 11, 2026, "Saturday, July 11th, 2026");   /* the example */
    ChkDate(0, 1,  1, 2000, "Sunday, January 1st, 2000");
    ChkDate(1, 2,  2, 2001, "Monday, February 2nd, 2001");
    ChkDate(2, 3,  3, 2002, "Tuesday, March 3rd, 2002");
    ChkDate(3, 4,  4, 2003, "Wednesday, April 4th, 2003");
    ChkDate(4,12, 12, 2012, "Thursday, December 12th, 2012");  /* 12 -> th, not nd */
    ChkDate(5,11, 13, 2013, "Friday, November 13th, 2013");    /* 13 -> th, not rd */
    ChkDate(6, 5, 21, 2021, "Saturday, May 21st, 2021");
    ChkDate(0, 8, 22, 2022, "Sunday, August 22nd, 2022");
    ChkDate(1, 9, 23, 2023, "Monday, September 23rd, 2023");
    ChkDate(2,10, 31, 2031, "Tuesday, October 31st, 2031");

    Out("== times (12-hour, AM/PM, zero-padded minutes) ==\n");
    ChkTime(16, 42, "4:42 PM");    /* the example */
    ChkTime( 0,  0, "12:00 AM");   /* midnight */
    ChkTime(12,  0, "12:00 PM");   /* noon */
    ChkTime( 9,  5, "9:05 AM");    /* zero-pad minutes */
    ChkTime(23, 59, "11:59 PM");
    ChkTime( 1,  0, "1:00 AM");

    Out(g_fail ? "\nRESULT: FAIL\n" : "\nRESULT: ALL PASS\n");
    ExitProcess((UINT)g_fail);
}
