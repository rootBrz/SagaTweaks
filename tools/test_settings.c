/* SPDX-License-Identifier: GPL-3.0-only */
/* The ini gets every option, keeps what it had, and means the same afterwards. */
#undef NDEBUG
#include <assert.h>

#include "settings.c"
#include "settings_file.c"

static char g_path[MAX_PATH];
static char g_text[32768];

static void WriteIni(const char *text)
{
    FILE *file = fopen(g_path, "wb");

    assert(file);
    fputs(text, file);
    assert(fclose(file) == 0);
}

static const char *IniText(void)
{
    FILE *file = fopen(g_path, "rb");

    assert(file);
    g_text[fread(g_text, 1, sizeof g_text - 1, file)] = 0;
    fclose(file);
    return g_text;
}

static int CountOf(const char *text, const char *part)
{
    int count = 0;

    while ((text = strstr(text, part))) {
        count++;
        text += strlen(part);
    }
    return count;
}

/* Loads twice: from the ini as it was, and from the completed one. */
static void CheckSameMeaning(void)
{
    Settings first;
    int i;

    memset(&g_settings, 0, sizeof g_settings);
    LoadSettings(g_path);
    first = g_settings;
    memset(&g_settings, 0, sizeof g_settings);
    LoadSettings(g_path);
    assert(memcmp(&first, &g_settings, sizeof first) == 0);
    for (i = 0; i < COUNT(k_options); i++)
        assert(HasSetting(k_options[i].key));
}

static void TestNoFile(void)
{
    const char *text;

    DeleteFileA(g_path);
    CheckSameMeaning();
    text = IniText();
    assert(strstr(text, "[SagaTweaks]\r\n; Skip boot logos") == text);
    assert(CountOf(text, "\r\n; ") == COUNT(k_options));
    assert(CountOf(text, "=") == COUNT(k_options));
}

static void TestOldFile(void)
{
    char completed[sizeof g_text];
    const char *text;

    WriteIni("; mine\r\n[Other]\r\nVSync=5\r\n[sagatweaks]\r\nmaxfps = 90\r\n; my note\r\nVSync=0\r\n"
             "ButtonPrompts=2\r\nLAAPatchAttempted=1\r\n[Last]\r\nHudWide=7");
    CheckSameMeaning();
    assert(g_settings.max_fps == 90 && g_settings.vsync == 0 && g_settings.hud_wide == 0);
    assert(g_settings.prompt_style[0] == 2 && g_settings.prompt_style[1] == 2);
    text = IniText();
    assert(strstr(text, "; mine\r\n[Other]\r\nVSync=5\r\n[sagatweaks]\r\n; Skip boot logos"));
    assert(strstr(text, "; Frame rate limit, 0 is unlimited\r\nmaxfps = 90\r\n; my note\r\nVSync=0\r\n"));
    assert(strstr(text, "LAAPatchAttempted=1\r\n[Last]\r\nHudWide=7\r\n"));
    strcpy(completed, text);
    LoadSettings(g_path);
    assert(strcmp(completed, IniText()) == 0);
}

static void TestSavingKeepsComments(void)
{
    int comments = CountOf(IniText(), "; ");

    SaveSetting("SkipLogos", 0);
    assert(ReadSetting("SkipLogos", 1) == 0);
    assert(CountOf(IniText(), "; ") == comments);
}

static void TestUnicodeFileIsLeftAlone(void)
{
    static const char text[] = "\xFF\xFE[\0";
    FILE *file = fopen(g_path, "wb");

    assert(file && fwrite(text, 1, 4, file) == 4);
    fclose(file);
    CompleteSettingsFile(g_path);
    file = fopen(g_path, "rb");
    assert(file && fread(g_text, 1, sizeof g_text, file) == 4 && memcmp(g_text, text, 4) == 0);
    fclose(file);
}

int main(void)
{
    char folder[MAX_PATH];

    assert(GetTempPathA(sizeof folder, folder));
    assert(GetTempFileNameA(folder, "ini", 0, g_path));
    TestNoFile();
    TestOldFile();
    TestSavingKeepsComments();
    TestUnicodeFileIsLeftAlone();
    DeleteFileA(g_path);
    puts("settings tests passed");
    return 0;
}
