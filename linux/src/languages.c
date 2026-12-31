/* languages.c - the English names of the languages that voices speak (see languages.h). */
#include <glib.h>
#include <string.h>

#include "languages.h"

typedef struct { const char *code, *name; } Name;

static const Name whole[] = {
    { "cmn", "Chinese, Mandarin" }, { "cmn-latn-pinyin", "Chinese, Mandarin in Pinyin" }, { "en-029", "English, Caribbean" },
    { "en-gb-scotland", "English, Scotland" }, { "en-gb-x-gbclan", "English, Lancaster" }, { "en-gb-x-gbcwmd", "English, West Midlands" },
    { "en-gb-x-rp", "English, Received Pronunciation" }, { "en-us-nyc", "English, New York City" }, { "es-419", "Spanish, Latin America" },
    { "fa-latn", "Persian in Latin letters" }, { "ru-cl", "Russian, Classic" }, { "vi-vn-x-central", "Vietnamese, Central" },
    { "vi-vn-x-south", "Vietnamese, Southern" }, { "yue", "Chinese, Cantonese" }, { "yue-latn-jyutping", "Chinese, Cantonese in Jyutping" },
    { "zh", "Chinese" }, { "zh-cn", "Chinese, Mandarin" }, { "zh-hk", "Chinese, Cantonese" }, { "zh-tw", "Chinese, Taiwan" },
    { "sr-latn", "Serbian in Latin letters" }, { "hyw", "Armenian, Western" }, { "nb", "Norwegian" }, { "no", "Norwegian" },
};

static const Name languages[] = {
    { "af", "Afrikaans" }, { "am", "Amharic" }, { "an", "Aragonese" }, { "ar", "Arabic" }, { "as", "Assamese" }, { "ast", "Asturian" },
    { "az", "Azerbaijani" }, { "ba", "Bashkir" }, { "be", "Belarusian" }, { "bg", "Bulgarian" }, { "bn", "Bengali" }, { "bpy", "Bishnupriya Manipuri" },
    { "br", "Breton" }, { "bs", "Bosnian" }, { "ca", "Catalan" }, { "chr", "Cherokee" }, { "crh", "Crimean Tatar" }, { "cs", "Czech" },
    { "cu", "Church Slavonic" }, { "cv", "Chuvash" }, { "cy", "Welsh" }, { "da", "Danish" }, { "de", "German" }, { "el", "Greek" },
    { "en", "English" }, { "eo", "Esperanto" }, { "es", "Spanish" }, { "et", "Estonian" }, { "eu", "Basque" }, { "fa", "Persian" },
    { "fi", "Finnish" }, { "fo", "Faroese" }, { "fr", "French" }, { "ga", "Irish" }, { "gd", "Scottish Gaelic" }, { "gl", "Galician" },
    { "gn", "Guarani" }, { "grc", "Ancient Greek" }, { "gu", "Gujarati" }, { "hak", "Hakka Chinese" }, { "haw", "Hawaiian" }, { "he", "Hebrew" },
    { "hi", "Hindi" }, { "hr", "Croatian" }, { "ht", "Haitian Creole" }, { "hu", "Hungarian" }, { "hy", "Armenian" }, { "ia", "Interlingua" },
    { "id", "Indonesian" }, { "io", "Ido" }, { "is", "Icelandic" }, { "it", "Italian" }, { "ja", "Japanese" }, { "jbo", "Lojban" },
    { "ka", "Georgian" }, { "kk", "Kazakh" }, { "kl", "Greenlandic" }, { "km", "Khmer" }, { "kn", "Kannada" }, { "ko", "Korean" },
    { "kok", "Konkani" }, { "ku", "Kurdish" }, { "ky", "Kyrgyz" }, { "la", "Latin" }, { "lb", "Luxembourgish" }, { "lfn", "Lingua Franca Nova" },
    { "lt", "Lithuanian" }, { "ltg", "Latgalian" }, { "lv", "Latvian" }, { "mi", "Maori" }, { "mk", "Macedonian" }, { "ml", "Malayalam" },
    { "mn", "Mongolian" }, { "mr", "Marathi" }, { "ms", "Malay" }, { "mt", "Maltese" }, { "mto", "Totontepec Mixe" }, { "my", "Burmese" },
    { "nci", "Classical Nahuatl" }, { "ne", "Nepali" }, { "nl", "Dutch" }, { "nn", "Norwegian Nynorsk" }, { "nog", "Nogai" }, { "om", "Oromo" },
    { "or", "Oriya" }, { "pa", "Punjabi" }, { "pap", "Papiamento" }, { "piqd", "Klingon" }, { "pl", "Polish" }, { "pt", "Portuguese" },
    { "py", "Pyash" }, { "qdb", "Lang Belta" }, { "qu", "Quechua" }, { "quc", "K'iche'" }, { "qya", "Quenya" }, { "ro", "Romanian" },
    { "ru", "Russian" }, { "sd", "Sindhi" }, { "shn", "Shan" }, { "si", "Sinhala" }, { "sjn", "Sindarin" }, { "sk", "Slovak" },
    { "sl", "Slovenian" }, { "smj", "Lule Sami" }, { "sq", "Albanian" }, { "sr", "Serbian" }, { "sv", "Swedish" }, { "sw", "Swahili" },
    { "ta", "Tamil" }, { "te", "Telugu" }, { "th", "Thai" }, { "ti", "Tigrinya" }, { "tk", "Turkmen" }, { "tl", "Tagalog" },
    { "tn", "Tswana" }, { "tr", "Turkish" }, { "tt", "Tatar" }, { "ug", "Uyghur" }, { "uk", "Ukrainian" }, { "ur", "Urdu" },
    { "uz", "Uzbek" }, { "vi", "Vietnamese" }, { "xex", "Extended Esperanto" },
};

static const Name regions[] = {
    { "ar", "Argentina" }, { "at", "Austria" }, { "au", "Australia" }, { "be", "Belgium" }, { "br", "Brazil" }, { "ca", "Canada" },
    { "ch", "Switzerland" }, { "cl", "Chile" }, { "cn", "China" }, { "co", "Colombia" }, { "cz", "Czechia" }, { "de", "Germany" },
    { "dk", "Denmark" }, { "es", "Spain" }, { "fi", "Finland" }, { "fr", "France" }, { "gb", "United Kingdom" }, { "gr", "Greece" },
    { "hk", "Hong Kong" }, { "hu", "Hungary" }, { "ie", "Ireland" }, { "il", "Israel" }, { "in", "India" }, { "is", "Iceland" },
    { "it", "Italy" }, { "jp", "Japan" }, { "kr", "Korea" }, { "lv", "Latvia" }, { "mx", "Mexico" }, { "nl", "Netherlands" },
    { "no", "Norway" }, { "nz", "New Zealand" }, { "pl", "Poland" }, { "pt", "Portugal" }, { "ro", "Romania" }, { "ru", "Russia" },
    { "se", "Sweden" }, { "sk", "Slovakia" }, { "tr", "Turkey" }, { "tw", "Taiwan" }, { "ua", "Ukraine" }, { "uk", "United Kingdom" },
    { "us", "United States" }, { "vn", "Vietnam" }, { "za", "South Africa" },
};

static const char *look_up(const Name *table, gsize n, const char *code)
{
    gsize i;
    for (i = 0; i < n; i++) if (!strcmp(table[i].code, code)) return table[i].name;
    return NULL;
}

static char *simple(const char *code)            /* small letters, "-" between, and no ".UTF-8" */
{
    char *s = g_ascii_strdown(code, -1);
    s[strcspn(s, ".@")] = 0;
    return g_strdelimit(s, "_", '-');
}

char *language_name(const char *code)
{
    char *low = simple(code), *rest, *out;
    const char *name = look_up(whole, G_N_ELEMENTS(whole), low), *region;
    if (!code[0]) out = g_strdup("Other");
    else if (name) out = g_strdup(name);
    else {
        rest = strchr(low, '-');
        if (rest) *rest++ = 0;
        name = look_up(languages, G_N_ELEMENTS(languages), low);
        if (!name) out = g_strdup(code);
        else if (!rest) out = g_strdup(name);
        else {
            region = look_up(regions, G_N_ELEMENTS(regions), rest);
            out = g_strdup_printf("%s, %s", name, region ? region : code + strlen(low) + 1);
        }
    }
    g_free(low);
    return out;
}

int language_fits(const char *code, const char *wanted)
{
    char *a = simple(code), *b = simple(wanted);
    gsize n = strcspn(b, "-");
    int fits = 0;
    if (a[0] && b[0]) {
        if (!strcmp(a, b)) fits = 3;
        else if (!strncmp(a, b, n) && !a[n]) fits = 2;
        else if (!strncmp(a, b, n) && a[n] == '-') fits = 1;
    }
    g_free(a);
    g_free(b);
    return fits;
}
