/* languages.h - the English names of the languages that voices speak. */
#ifndef SPEAKALIVE_LANGUAGES_H
#define SPEAKALIVE_LANGUAGES_H

/* "de" gives "German" and "en-GB" gives "English, United Kingdom".  What is not
 * known stays as it is.  Free it with g_free. */
char *language_name(const char *code);

/* How well a voice for 'code' fits a user whose system speaks 'wanted', such as
 * en_US.UTF-8: 3 the same, 2 the language without a region, 1 only the language, 0 not. */
int   language_fits(const char *code, const char *wanted);

#endif
