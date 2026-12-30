/* SPDX-License-Identifier: GPL-3.0-only */
#include "display/display.h"

#include "game/character.h"
#include "game/device.h"
#include "settings.h"
#include "support/common.h"
#include "support/patch.h"

/* ===== Aspect hud ===== */

#define ADDR_HUD_CALL 0x004BB17B
#define ADDR_HUD      0x004B9110

#define NEAR_MIDDLE 0.4f /* elements closer to it are centered ones */

/* The functions that draw HUD elements. */
#define ADDR_DRAW_TEXT      0x0050C780
#define ADDR_DRAW_WRAPPED   0x0050D910
#define ADDR_DRAW_PORTRAIT  0x0055B830
#define ADDR_DRAW_ICON      0x00552C10
#define ADDR_DRAW_HEARTS    0x004B88B0
#define ADDR_DRAW_TALLY     0x00482F40

/* fld [game_portrait_x]: menu pages that draw the corner portraits themselves. */
#define ADDR_PORTRAIT_X 0x007FC31C
#define game_portrait_x AT(const float, ADDR_PORTRAIT_X)
static const uintptr_t k_portrait_loads[] = {
    0x00485042, 0x004973E8, 0x00497455, 0x00426632, 0x0042669C, 0x0042682E, 0x00426AE1, 0x004966BB, 0x0049671F,
    0x00496810, 0x00496876, 0x00496A05, 0x00496A6E, 0x00496ADF, 0x00496B51, 0x00496BB8, 0x00496C27, 0x0047B2D1,
    0x0047B343, 0x0047B5AF, 0x0047B621, 0x0047B78D, 0x0047BE01, 0x0047BEEF, 0x0047BFAD, 0x0047BFC6, 0x0047C7A9,
    0x0047C7FD,
};

/* The Accept and Back hints in the bottom corners. */
#define ADDR_BUTTON_HINT_X      0x007FC350
#define game_button_hint_x      AT(const float, ADDR_BUTTON_HINT_X)
#define ADDR_LOAD_BUTTON_HINT_X 0x004B7B16

/* A hint's icon slides in from just outside a 16:9 screen. */
#define ADDR_SUBTRACT_SLIDE_LEFT  0x004582CA
#define ADDR_SLIDE_LEFT           0x007586D8
#define ADDR_SUBTRACT_SLIDE_RIGHT 0x004582D8
#define ADDR_SLIDE_RIGHT          0x00751CF8
#define SLIDE_START 1.100000023841858

#define TALLY_X 0.75f

static int g_drawing_hud;
static float g_portrait_x;
static float g_button_hint_x;
static double g_slide_left = -SLIDE_START;
static double g_slide_right = SLIDE_START;

float MoveToSide(float x)
{
    double extra = WidthOver16To9() - 1.0;

    if (!g_settings.hud_wide || !g_settings.fix_aspect || extra <= 0.0 || fabsf(x) < NEAR_MIDDLE)
        return x;
    return (float)(x > 0.0f ? x + extra : x - extra);
}

float __cdecl MoveHudElement(float x)
{
    return g_drawing_hud ? MoveToSide(x) : x;
}

float __cdecl MoveStatusElement(float x)
{
    return MoveToSide(x);
}

/* The studs of the end screen fly in: x is a part of the final place. */
float __cdecl MoveTallyElement(float x)
{
    return x * MoveToSide(TALLY_X) / TALLY_X;
}

/* Calls a draw function with its x argument, at an offset from the return address, moved. */
#define MOVED_DRAW(name, x_offset, function, move) \
    ASM_STUB(name, \
        SAVE_REGISTERS \
        "pushl " #x_offset "+12(%esp)\n" \
        "call _" #move "\n" \
        "addl $4, %esp\n" \
        "fstps " #x_offset "+12(%esp)\n" \
        RESTORE_REGISTERS \
        RETURN_TO(function))

MOVED_DRAW(DrawHudText, 8, ADDR_DRAW_WRAPPED, MoveHudElement);
MOVED_DRAW(DrawHudPortrait, 8, ADDR_DRAW_PORTRAIT, MoveHudElement);
MOVED_DRAW(DrawHudIcon, 4, ADDR_DRAW_ICON, MoveHudElement);
MOVED_DRAW(DrawHudHearts, 4, ADDR_DRAW_HEARTS, MoveHudElement);
MOVED_DRAW(DrawTallyIcon, 4, ADDR_DRAW_ICON, MoveTallyElement);
MOVED_DRAW(DrawTallyCount, 12, ADDR_DRAW_TALLY, MoveTallyElement);
MOVED_DRAW(DrawStatusIcon, 4, ADDR_DRAW_ICON, MoveStatusElement);
MOVED_DRAW(DrawStatusText, 8, ADDR_DRAW_TEXT, MoveStatusElement);

typedef struct DrawCall {
    uintptr_t site;
    uintptr_t function;
    void (*moved)(void);
} DrawCall;

static const DrawCall k_draw_calls[] = {
    { 0x004B9479, ADDR_DRAW_PORTRAIT, DrawHudPortrait },
    { 0x004B95B7, ADDR_DRAW_WRAPPED, DrawHudText },
    { 0x004B967E, ADDR_DRAW_WRAPPED, DrawHudText },
    { 0x004B99E5, ADDR_DRAW_WRAPPED, DrawHudText },
    { 0x004B9793, ADDR_DRAW_ICON, DrawHudIcon },
    { 0x004B9807, ADDR_DRAW_ICON, DrawHudIcon },
    { 0x004B9C57, ADDR_DRAW_ICON, DrawHudIcon },
    { 0x004B9924, ADDR_DRAW_HEARTS, DrawHudHearts },
    { 0x0045B5F8, ADDR_DRAW_ICON, DrawTallyIcon },
    { 0x0045B689, ADDR_DRAW_TALLY, DrawTallyCount },
    { 0x004609BD, ADDR_DRAW_ICON, DrawStatusIcon },
    { 0x00460A48, ADDR_DRAW_TEXT, DrawStatusText },
};

static void __cdecl DrawHud(int dimmed)
{
    g_drawing_hud = 1;
    CDECL_FN(void, ADDR_HUD, int)(dimmed);
    g_drawing_hud = 0;
}

void UpdateHudAnchors(void)
{
    double extra = g_settings.fix_aspect ? WidthOver16To9() - 1.0 : 0.0;

    g_portrait_x = MoveToSide(game_portrait_x);
    g_button_hint_x = MoveToSide(game_button_hint_x);
    g_slide_right = SLIDE_START + (extra > 0.0 ? extra : 0.0);
    g_slide_left = -g_slide_right;
}

int AspectHudReady(void)
{
    int i;

    for (i = 0; i < COUNT(k_portrait_loads); i++)
        if (!ReadsVariable(k_portrait_loads[i], 0xD9, 0x05, ADDR_PORTRAIT_X))
            return 0;
    for (i = 0; i < COUNT(k_draw_calls); i++)
        if (!IsCallTo(k_draw_calls[i].site, k_draw_calls[i].function))
            return 0;
    return IsCallTo(ADDR_HUD_CALL, ADDR_HUD) &&
           ReadsVariable(ADDR_LOAD_BUTTON_HINT_X, 0xD9, 0x05, ADDR_BUTTON_HINT_X) &&
           ReadsVariable(ADDR_SUBTRACT_SLIDE_LEFT, 0xDC, 0x25, ADDR_SLIDE_LEFT) &&
           ReadsVariable(ADDR_SUBTRACT_SLIDE_RIGHT, 0xDC, 0x25, ADDR_SLIDE_RIGHT);
}

void AspectHudInstall(void)
{
    PatchGroup group = { .name = "HUD on wide screens" };
    int i;

    for (i = 0; i < COUNT(k_draw_calls); i++)
        PatchCall(&group, k_draw_calls[i].site, k_draw_calls[i].moved);
    PatchCall(&group, ADDR_HUD_CALL, DrawHud);
    g_portrait_x = game_portrait_x; /* the game may draw before the first UpdateHudAnchors */
    g_button_hint_x = game_button_hint_x;
    for (i = 0; i < COUNT(k_portrait_loads); i++)
        PatchVariable(&group, k_portrait_loads[i], &g_portrait_x);
    PatchVariable(&group, ADDR_LOAD_BUTTON_HINT_X, &g_button_hint_x);
    PatchVariable(&group, ADDR_SUBTRACT_SLIDE_LEFT, &g_slide_left);
    PatchVariable(&group, ADDR_SUBTRACT_SLIDE_RIGHT, &g_slide_right);
    FinishPatches(&group);
}

/* ===== Aspect text ===== */

/* Both start with mov eax, frame size; call ADDR_CHKSTK. */
#define ADDR_DRAW_TEXT       0x0050C780
#define ADDR_DRAW_TEXT_BODY  0x0050C78A
#define DRAW_TEXT_FRAME      0x141C
#define ADDR_DRAW_WRAPPED      0x0050D910
#define ADDR_DRAW_WRAPPED_BODY 0x0050D91A
#define DRAW_WRAPPED_FRAME     0x1838
#define FRAME_SETUP_SIZE 10
#define ADDR_CHKSTK 0x006E6D60

#define ADDR_HUD     0x004B9110
#define ADDR_HUD_END 0x004BA185

#define game_wrap_unit    AT(const float, 0x008015F0)
#define game_default_wrap AT(const float, 0x008015BC)

#define ADDR_TEXT_WIDTH 0x00921D00 /* of the line measured last */
#define game_text_width AT(const float, ADDR_TEXT_WIDTH)
static const uintptr_t k_text_width_loads[] = { 0x0045B847, 0x0045B8CB, 0x004B81E5, 0x004B8285 };
#define LOAD_SIZE 6

#define ADDR_QUOTE_CALL 0x0054C007
#define ADDR_DRAW_QUOTE 0x005F69C0

double TextFit(void)
{
    if (!g_settings.fix_aspect || !game_widescreen_layout)
        return 1.0;
    return ASPECT_16_9_RATIO / CurrentAspect();
}

typedef struct TextCall {
    uintptr_t return_address;
    const char *text;
    float x;
} TextCall;

/* A text of the HUD moves with it, but only if the HUD draws it directly: others have an anchor that has moved. */
void __cdecl PlaceText(TextCall *call)
{
    if (!g_settings.fix_aspect || !game_widescreen_layout)
        return;
    if (call->return_address >= ADDR_HUD && call->return_address < ADDR_HUD_END)
        call->x = MoveHudElement(call->x);
    call->x = (float)(call->x * TextFit());
}

/* Lines of wrapped text break at a width in the same units as the anchors. */
void __cdecl FitWrapWidth(float *width)
{
    double fit = TextFit();
    float unit = game_wrap_unit;

    if (fit == 1.0)
        return;
    if (*width > 0.0f)
        *width = (float)(*width * fit);
    else if (unit > 0.0f)
        *width = (float)(game_default_wrap * fit / unit);
}

/* The stud counters place their icons by the text's width as it is on a 16:9 screen. */
float __cdecl TextWidthAt16To9(void)
{
    return (float)(game_text_width * (g_settings.fix_aspect ? WidthOver16To9() : 1.0));
}

ASM_STUB(DrawTextStub,
    "movl %esp, %eax\n"
    "pushl %eax\n"
    "call _PlaceText\n"
    "addl $4, %esp\n"
    "movl $" ASM_VALUE(DRAW_TEXT_FRAME) ", %eax\n"
    "movl $" ASM_VALUE(ADDR_CHKSTK) ", %ecx\n"
    "call *%ecx\n"
    RETURN_TO(ADDR_DRAW_TEXT_BODY)
);

ASM_STUB(DrawWrappedStub,
    "leal 0x30(%esp), %eax\n"
    "pushl %eax\n"
    "call _FitWrapWidth\n"
    "addl $4, %esp\n"
    "movl $" ASM_VALUE(DRAW_WRAPPED_FRAME) ", %eax\n"
    "movl $" ASM_VALUE(ADDR_CHKSTK) ", %ecx\n"
    "call *%ecx\n"
    RETURN_TO(ADDR_DRAW_WRAPPED_BODY)
);

ASM_STUB(LoadTextWidth,
    SAVE_REGISTERS
    "call _TextWidthAt16To9\n"
    RESTORE_REGISTERS
    "ret\n"
);

/* The quote at the start of the game is laid out for 4:3. */
static double __cdecl DrawQuote(int font, int text, float x, float y, float z, float scale_x, float scale_y, float width,
                                float argument_9, int color, int argument_11)
{
    float fit = g_settings.fix_aspect ? (float)((4.0 / 3.0) / CurrentAspect()) : 1.0f;

    return CDECL_FN(double, ADDR_DRAW_QUOTE, int, int, float, float, float, float, float, float, float, int, int)(
        font, text, x * fit, y, z, scale_x * fit, scale_y, width * fit, argument_9, color, argument_11);
}

int AspectTextReady(void)
{
    int i;

    for (i = 0; i < COUNT(k_text_width_loads); i++)
        if (!ReadsVariable(k_text_width_loads[i], 0xD9, 0x05, ADDR_TEXT_WIDTH))
            return 0;
    return SITE_HOLDS(ADDR_DRAW_TEXT, 0xB8, 0x1C, 0x14, 0x00, 0x00) && IsCallTo(ADDR_DRAW_TEXT + 5, ADDR_CHKSTK) &&
           SITE_HOLDS(ADDR_DRAW_WRAPPED, 0xB8, 0x38, 0x18, 0x00, 0x00) &&
           IsCallTo(ADDR_DRAW_WRAPPED + 5, ADDR_CHKSTK) && IsCallTo(ADDR_QUOTE_CALL, ADDR_DRAW_QUOTE);
}

void AspectTextInstall(void)
{
    PatchGroup group = { .name = "text on wide screens" };
    int i;

    PatchJump(&group, ADDR_DRAW_TEXT, DrawTextStub, FRAME_SETUP_SIZE);
    PatchJump(&group, ADDR_DRAW_WRAPPED, DrawWrappedStub, FRAME_SETUP_SIZE);
    PatchCall(&group, ADDR_QUOTE_CALL, DrawQuote);
    for (i = 0; i < COUNT(k_text_width_loads); i++)
        PatchCallPadded(&group, k_text_width_loads[i], LoadTextWidth, LOAD_SIZE);
    FinishPatches(&group);
}

/* ===== Dead zone bar ===== */

#define ADDR_DRAW_BAR_CALL 0x00422E5F
#define ADDR_DRAW_BAR      0x00420920
/* The part of it that draws the axis and its ticks. */
#define ADDR_DRAW_LINES     0x00420A45
#define ADDR_DRAW_LINES_END 0x00420C1A
#define DRAW_LINES_HEAD     6

#define STRIP 13
#define TICKS 20

/* The arguments of the game's function. */
typedef struct Bar {
    float x;
    float y;
    float z;
    float half_width;
    float height;
    float brightness;
    float alpha;
    float value;
} Bar;

typedef struct BarStyle {
    uint8_t unknown_0[12];
    float fade;
    uint8_t unknown_16[3756];
    uint32_t material;
} BarStyle;
CHECK_FIELD(BarStyle, fade, 12);
CHECK_FIELD(BarStyle, material, 3772);

static void GameBeginStrip(uint32_t material)
{
    CDECL_FN(void, 0x00607D70, int, int, uint32_t)(STRIP, 5, material);
}

static void GameEndStrip(void) { CDECL_FN(void, 0x006009A0, void)(); }

/* The color goes in eax. */
static void GameAddVertex(float x, float y, float z, uint32_t color)
{
    uintptr_t set_color = 0x004200C0;

    __asm__ volatile("call *%1" : "+a"(color), "+c"(set_color) : : "edx", "memory", "cc");
    CDECL_FN(void, 0x006009E0, float, float, float)(x, y, z);
}

static uint32_t Faded(uint32_t color, float fade)
{
    float alpha = (float)(color >> 24) * fade;

    if (alpha > 255.0f)
        alpha = 255.0f;
    return (color & 0xFFFFFF) | ((uint32_t)(int)alpha << 24);
}

static void DrawBox(uint32_t material, uint32_t color, float left, float top, float right, float bottom, float z)
{
    GameBeginStrip(material);
    GameAddVertex(left, top, z, color);
    GameAddVertex(left, bottom, z, color);
    GameAddVertex(right, top, z, color);
    GameAddVertex(right, bottom, z, color);
    GameEndStrip();
}

/* At least one pixel of the window, in pixels of the backbuffer. */
static float LineThickness(void)
{
    float thickness = (float)ceil(g_settings.render_scale - 0.01);

    return thickness < 1.0f ? 1.0f : thickness;
}

/* The game draws lines one backbuffer pixel thick, which a render scale above 100% makes thinner than a window pixel. */
void __cdecl DrawBarLines(const BarStyle *style, const Bar *bar)
{
    int width = game_device.backbuffer_width;
    int height = game_device.backbuffer_height;
    float half_line_x = LineThickness() / (float)(width > 0 ? width : 1920);
    float half_line_y = LineThickness() / (float)(height > 0 ? height : 1080);
    uint32_t alpha = (uint32_t)(int)(bar->alpha * 96.0f) << 24;
    uint32_t axis_color = Faded(alpha | 0xC8C8C8, style->fade);
    uint32_t tall_color = Faded(alpha | 0xFFC864, style->fade);
    uint32_t short_color = Faded(alpha | 0xFF9678, style->fade);
    int i;

    DrawBox(style->material, axis_color, bar->x - bar->half_width, bar->y - half_line_y, bar->x + bar->half_width,
            bar->y + half_line_y, bar->z);
    for (i = 0; i < TICKS; i++) { /* the middle one twice, as in the game */
        int is_tall = i % 4 == 0;
        float offset = bar->half_width / (float)TICKS * (float)i;
        float half_height = bar->height * (is_tall ? 0.8f : 0.5f);
        uint32_t color = is_tall ? tall_color : short_color;

        DrawBox(style->material, color, bar->x + offset - half_line_x, bar->y - half_height,
                bar->x + offset + half_line_x, bar->y + half_height, bar->z);
        DrawBox(style->material, color, bar->x - offset - half_line_x, bar->y - half_height,
                bar->x - offset + half_line_x, bar->y + half_height, bar->z);
    }
}

/* On entry 12 bytes of the last call's arguments are on the stack, then a frame of 28h bytes. */
ASM_STUB(DrawBarLinesStub,
    "addl $12, %esp\n"
    "leal 0x2C(%esp), %eax\n"
    "pushl %eax\n"
    "pushl %esi\n"
    "call _DrawBarLines\n"
    "addl $8, %esp\n"
    RETURN_TO(ADDR_DRAW_LINES_END)
);

/* Keeps the bar in its text column. */
void __cdecl FitBar(Bar *bar)
{
    float fit = (float)TextFit();

    bar->x *= fit;
    bar->half_width *= fit;
}

ASM_STUB(DrawFittedBar,
    SAVE_REGISTERS
    "leal 16(%esp), %eax\n"
    "pushl %eax\n"
    "call _FitBar\n"
    "addl $4, %esp\n"
    RESTORE_REGISTERS
    RETURN_TO(ADDR_DRAW_BAR)
);

int DeadZoneBarReady(void)
{
    return IsCallTo(ADDR_DRAW_BAR_CALL, ADDR_DRAW_BAR) &&
           SITE_HOLDS(ADDR_DRAW_LINES, 0xD9, 0xEE, 0xD9, 0x5C, 0x24, 0x1C);
}

void DeadZoneBarInstall(void)
{
    PatchGroup group = { .name = "dead zone bar" };

    PatchCall(&group, ADDR_DRAW_BAR_CALL, DrawFittedBar);
    PatchJump(&group, ADDR_DRAW_LINES, DrawBarLinesStub, DRAW_LINES_HEAD);
    FinishPatches(&group);
}

/* ===== Flying studs ===== */

static const uintptr_t k_draw_effects_calls[] = { 0x004BB916, 0x004BBA52 };

/* The values written back for a stud. One that differs was set by the game since. */
typedef struct FittedStud {
    float end_x;
    float current_x;
    float start_size;
} FittedStud;

static void ScaleOnce(float *value, float *fitted, double scale)
{
    if (*value == 0.0f || *value == *fitted)
        return;
    *value = (float)(*value * scale);
    *fitted = *value;
}

static void MoveEndOnce(float *end_x, float *fitted)
{
    if (*end_x == 0.0f || *end_x == *fitted)
        return;
    *end_x = MoveToSide(*end_x);
    *fitted = *end_x;
}

/* A stud's start is a fraction of the screen, but it is drawn like the HUD, in 16:9: it would jump inward. */
static void FitStuds(void)
{
    static FittedStud fitted[MAX_EFFECTS];
    double scale = WidthOver16To9();
    int i;

    for (i = 0; i < MAX_EFFECTS; i++) {
        Effect *effect = &game_effects[i];

        if (!IsFlyingStud(effect)) {
            memset(&fitted[i], 0, sizeof fitted[i]);
            continue;
        }
        if (effect->flags & EFFECT_ENDS_ON_HUD)
            MoveEndOnce(&effect->end[0], &fitted[i].end_x);
        ScaleOnce(&effect->current[0], &fitted[i].current_x, scale);
        ScaleOnce(&effect->scales[3], &fitted[i].start_size, scale);
    }
}

static void __cdecl DrawEffects(void)
{
    if (g_settings.fix_aspect)
        FitStuds();
    GameDrawEffects();
}

int FlyingStudsReady(void)
{
    return AreCallsTo(k_draw_effects_calls, COUNT(k_draw_effects_calls), ADDR_DRAW_EFFECTS);
}

void FlyingStudsInstall(void)
{
    PatchGroup group = { .name = "flying studs on wide screens" };

    PatchCalls(&group, k_draw_effects_calls, COUNT(k_draw_effects_calls), DrawEffects);
    FinishPatches(&group);
}
