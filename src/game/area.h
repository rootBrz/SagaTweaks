/* SPDX-License-Identifier: GPL-3.0-only */
#pragma once
#include "support/common.h"

typedef struct AnimationData {
    uint8_t unknown_0[8];
    float length;
} AnimationData;
CHECK_FIELD(AnimationData, length, 8);

typedef struct Animation {
    uint8_t unknown_0[88];
    const AnimationData *data;
    uint8_t unknown_92[44];
    uint32_t flags;
    uint8_t unknown_140[4];
    float time;
    uint8_t unknown_148[4];
    float step; /* time added per update */
} Animation;
CHECK_FIELD(Animation, data, 88);
CHECK_FIELD(Animation, flags, 136);
CHECK_FIELD(Animation, time, 144);
CHECK_FIELD(Animation, step, 152);

#define ANIMATION_PLAYING  2
#define ANIMATION_FINISHED 0x1000

typedef struct Cutscene {
    uint8_t unknown_0[4];
    Animation *animation;
    uint8_t unknown_8[72];
    uint32_t flags;
} Cutscene;
CHECK_FIELD(Cutscene, animation, 4);
CHECK_FIELD(Cutscene, flags, 80);

typedef struct CutsceneList {
    Cutscene **cutscenes;
    int count;
} CutsceneList;

#define game_cutscene_active  AT(int, 0x00951BE0)
#define game_running_cutscene AT(Cutscene *, 0x00951BE8)

/* The "Star Wars wipe" between scenes. */
typedef struct WipeManager {
    int style_bits;
    float progress; /* 1 = covered, falls to 0 */
    float rate;     /* per second */
} WipeManager;
CHECK_FIELD(WipeManager, rate, 8);

#define WIPE_SIDEWAYS      1
#define WIPE_SIDEWAYS_MASK 3
#define WIPE_STYLE_PICTURE 2 /* sweeps a captured picture away */
#define WIPE_IN_RATE       -1.3333334f

#define game_wipe         AT(WipeManager, 0x0095077C)
#define game_capture_wipe_picture AT(uint8_t, 0x00950740) /* at the end of this frame */

static inline void GameWipeSelect(int style)
{
    THISCALL_FN(int, 0x005B1220, WipeManager *, int *, int)(&game_wipe, &style, 0);
}

static inline void GameWipeIn(void) { THISCALL_FN(int, 0x005B11B0, WipeManager *, int)(&game_wipe, 1); }
static inline void GamePlaySound(const char *name) { CDECL_FN(int, 0x00681F40, const char *, int)(name, 0); }

/* Cutscene music and dialogue. */
static inline void GameStopStreams(void)
{
    THISCALL_FN(int, 0x00693FD0, void *, int)((void *)0x00924DF8, 0);
}

/* A door or passage of an area: the areas it leads to. */
typedef struct AreaExit {
    uint8_t unknown_0[240];
    int16_t leads_to[2];
    uint8_t unknown_244[52];
} AreaExit;
CHECK_FIELD(AreaExit, leads_to, 240);
CHECK_SIZE(AreaExit, 296);

/* A loaded area ("scene"). The game has two of these buffers. */
typedef struct Area {
    uint8_t unknown_0[0x100];
    uintptr_t memory_start;
    uintptr_t memory_used;
    uintptr_t memory_end;
    uint8_t unknown_10C[4];
    int loaded;
    uint8_t unknown_114[8];
    int id;
    int group;
    uint8_t unknown_124[4];
    int level;
    uint8_t unknown_12C[0x2984];
    CutsceneList *cutscenes;
    uint8_t unknown_2AB4[20];
    struct ObstacleGroup **obstacles;
    uint8_t unknown_2ACC[0x1BCC];
    AreaExit *exits;
    int exit_count;
    uint8_t unknown_46A0[0xB0C];
} Area;
CHECK_FIELD(Area, memory_start, 0x100);
CHECK_FIELD(Area, memory_end, 0x108);
CHECK_FIELD(Area, loaded, 0x110);
CHECK_FIELD(Area, id, 0x11C);
CHECK_FIELD(Area, group, 0x120);
CHECK_FIELD(Area, level, 296);
CHECK_FIELD(Area, cutscenes, 10928);
CHECK_FIELD(Area, obstacles, 10952);
CHECK_FIELD(Area, exits, 0x4698);
CHECK_FIELD(Area, exit_count, 0x469C);
CHECK_SIZE(Area, 0x51AC);

/* What the game knows about an area before it is loaded. */
typedef struct AreaInfo {
    uint8_t unknown_0[64];
    char path[36];
    uint32_t flags;
    uint8_t unknown_104[59];
    int8_t group;
    uint8_t unknown_164[140];
} AreaInfo;
CHECK_FIELD(AreaInfo, path, 64);
CHECK_FIELD(AreaInfo, flags, 100);
CHECK_FIELD(AreaInfo, group, 0xA3);
CHECK_SIZE(AreaInfo, 0x130);

typedef struct LevelRecord {
    uint8_t unknown_0[122];
    uint8_t flags;
    uint8_t unknown_123[33];
} LevelRecord;
CHECK_FIELD(LevelRecord, flags, 122);
CHECK_SIZE(LevelRecord, 156);

#define LEVEL_LOADS_IN_PLACE 8

#define ADDR_STOCK_AREA_1 0x0093D858
#define ADDR_STOCK_AREA_2 0x00942A04

#define game_current_area     AT(Area *, 0x00802C54)
#define game_loading_area     AT(Area *, 0x00802C58)
#define game_target_area_id   AT(int, 0x00802C5C)
#define game_pending_area_id  AT(int, 0x00802C68)
#define game_area_to_load     AT(int, 0x0093D848)
#define game_area_being_loaded AT(int, 0x0093D84C)
#define game_load_aborted     AT(int, 0x0093D840) /* set it to stop the load that runs */
#define game_streams_areas    AT(const int, 0x007FAC04)
#define game_area_infos       AT(const AreaInfo *, 0x00951B78)
#define game_level_records    AT(const LevelRecord *, 0x00951354)
#define game_level_index      AT(int, 0x00803784)
#define game_titles_level     AT(int, 0x00951B88)
#define game_next_level       AT(int, 0x00951B80)
#define game_level_request    AT(int, 0x0087658C)

/* The memory new areas load into: base + offset up to end. */
#define game_area_heap_base   AT(uintptr_t, 0x007EF020)
#define game_area_heap_offset AT(uint32_t, 0x0092487C)
#define game_area_heap_end    AT(uintptr_t, 0x009248AC)

#define ADDR_AREA_LOAD       0x00560630
#define ADDR_AREA_ACTIVATE   0x00560AA0
#define ADDR_AREA_CLEANUP    0x005605B0
#define ADDR_AREA_RESET_ALL  0x0055F430

static inline int LevelOf(const Area *area) { return area ? area->level : 0; }
static inline int IsTitles(const Area *area) { return area && area->level == game_titles_level; }
static inline int InTitles(const Area *area) { return LevelOf(area) && IsTitles(area); }
static inline int InLevel(const Area *area) { return LevelOf(area) && LevelOf(area) != game_titles_level; }

static inline int GameAreaLoad(void) { return CDECL_FN(int, ADDR_AREA_LOAD, void)(); }
static inline int GameAreaActivate(void) { return CDECL_FN(int, ADDR_AREA_ACTIVATE, void)(); }
static inline int GameAreaCleanup(void) { return CDECL_FN(int, ADDR_AREA_CLEANUP, void)(); }
static inline void GameAreaRelease(Area *area) { CDECL_FN(void, 0x0055F6C0, Area *)(area); }
static inline int GameAreaResetAll(void) { return CDECL_FN(int, ADDR_AREA_RESET_ALL, void)(); }

/* The steps of an area load. */
static inline void GameAreaLoadPrepare(void) { CDECL_FN(void, 0x006DF940, void)(); }
static inline int GameAreaRead(Area *area, int id) { return CDECL_FN(int, 0x0055FFB0, Area *, int)(area, id); }
static inline int GameAreaSetUp(Area *area) { return CDECL_FN(int, 0x0048CE00, Area *)(area); }
static inline int GameOnWorkerThread(void) { return CDECL_FN(int, 0x004FF0A0, void)(); }
/* Runs work on the game's loader thread. */
static inline void GameQueueWork(uintptr_t work) { CDECL_FN(void *, 0x004FECF0, uintptr_t, int, int, int)(work, 0, 0, 0); }
static inline int GameLoadingBusy(void) { return CDECL_FN(int, 0x004FEB90, void)(); }

#define game_frame_time AT(float, 0x00925018) /* seconds */

#define ADDR_FRAME_CALL 0x004934BF
#define ADDR_FRAME      0x00491D50

static inline void GameFrame(Area *area, int *out) { CDECL_FN(void, ADDR_FRAME, Area *, int *)(area, out); }

#define ADDR_RANDOM 0x0054FA60 /* 0..65535 */
static inline int GameRandom(void) { return CDECL_FN(int, ADDR_RANDOM, void)(); }
