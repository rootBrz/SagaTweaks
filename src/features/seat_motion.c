/* SPDX-License-Identifier: GPL-3.0-only */
#include "features/seat_motion.h"

#include "support/common.h"
#include "support/log.h"

static const char *const k_files[SEAT_MOTIONS] = {
    [SEAT_HOVER] = "Hover.ani",  [SEAT_FORWARD] = "HoverForward.ani", [SEAT_FORCE] = "HoverUseForce.ani",
    [SEAT_IN] = "HoverIn.ani", [SEAT_OUT] = "HoverOut.ani",
};

/* A file is an image of the game's memory: base is the address it was at, and all pointers count from there. */
typedef struct AniFile {
    uint32_t unknown_0;
    uint32_t base;
    uint32_t unknown_8;
    float frames;
    uint16_t joints;
    uint16_t channels;
    uint32_t unknown_20;
    uint32_t values; /* for each channel a number or a pointer to its Curve */
    uint32_t kinds;  /* a byte for each channel */
} AniFile;
CHECK_SIZE(AniFile, 32);

enum { KIND_CONSTANT, KIND_ONE, KIND_CURVE };

typedef struct Curve {
    uint32_t end; /* of the keys */
    uint32_t unknown_4;
    uint32_t keys; /* the scales of slopes and values, then the keys */
} Curve;

typedef struct Key {
    int16_t value;
    int8_t slope;
    uint8_t frame;
} Key;
CHECK_SIZE(Key, 4);

#define MAX_FILE_SIZE 4096
#define MAX_KEYS      128

typedef struct Channel {
    int key_count; /* 0 = always constant */
    float constant;
    float slope_scale;
    float value_scale;
    Key keys[MAX_KEYS];
} Channel;

static Channel g_motions[SEAT_MOTIONS][POSE_SIZE];
static int g_loaded[SEAT_MOTIONS];

/* Anyone can edit the files, so nothing in them is trusted. */
static int Copy(void *to, const uint8_t *file, uint32_t size, uint32_t offset, uint32_t bytes)
{
    if (offset > size || bytes > size - offset)
        return 0;
    memcpy(to, file + offset, bytes);
    return 1;
}

static int ReadCurve(Channel *channel, const uint8_t *file, uint32_t size, uint32_t base, uint32_t address)
{
    Curve curve;
    float scales[2];
    uint32_t count;
    uint32_t i;

    if (!Copy(&curve, file, size, address - base, sizeof curve) ||
        !Copy(scales, file, size, curve.keys - base, sizeof scales))
        return 0;
    count = (curve.end - curve.keys - sizeof scales) / sizeof(Key);
    if (!count || count > MAX_KEYS || !isfinite(scales[0]) || !isfinite(scales[1]) ||
        !Copy(channel->keys, file, size, curve.keys - base + sizeof scales, count * sizeof(Key)))
        return 0;
    for (i = 1; i < count; i++)
        if (channel->keys[i].frame <= channel->keys[i - 1].frame)
            return 0;
    channel->slope_scale = scales[0];
    channel->value_scale = scales[1];
    channel->key_count = (int)count;
    return 1;
}

static int ReadMotion(Channel channels[POSE_SIZE], const uint8_t *file, uint32_t size)
{
    AniFile header;
    uint32_t values[POSE_SIZE];
    uint8_t kinds[POSE_SIZE];
    int i;

    if (!Copy(&header, file, size, 0, sizeof header) || header.joints != 1 || header.channels != POSE_SIZE ||
        !Copy(values, file, size, header.values - header.base, sizeof values) ||
        !Copy(kinds, file, size, header.kinds - header.base, sizeof kinds))
        return 0;
    for (i = 0; i < POSE_SIZE; i++) {
        channels[i].key_count = 0;
        channels[i].constant = 1;
        if (kinds[i] == KIND_CONSTANT)
            memcpy(&channels[i].constant, &values[i], sizeof(float));
        if (!isfinite(channels[i].constant) || kinds[i] > KIND_CURVE ||
            (kinds[i] == KIND_CURVE && !ReadCurve(&channels[i], file, size, header.base, values[i])))
            return 0;
    }
    return 1;
}

void LoadSeatMotions(void)
{
    char path[MAX_PATH];
    DWORD length = GetModuleFileNameA(NULL, path, sizeof path);
    char *slash = length && length < sizeof path ? strrchr(path, '\\') : NULL;
    int motion;

    for (motion = 0; motion < SEAT_MOTIONS; motion++) {
        uint8_t file[MAX_FILE_SIZE];
        size_t room = slash ? (size_t)(path + sizeof path - (slash + 1)) : 0;
        FILE *stream = NULL;

        if (slash && (size_t)snprintf(slash + 1, room, "Saucer\\%s", k_files[motion]) < room)
            stream = fopen(path, "rb");
        if (stream) {
            size_t size = fread(file, 1, sizeof file, stream);

            fclose(stream);
            g_loaded[motion] = ReadMotion(g_motions[motion], file, (uint32_t)size);
        }
        if (!g_loaded[motion])
            Log("Yoda's seat: Saucer\\%s is %s, the seat will not move there\n", k_files[motion],
                stream ? "damaged" : "missing");
    }
}

static float ValueAt(const Channel *channel, float frame)
{
    const Key *key = channel->keys;
    const Key *last = key + channel->key_count - 1;
    float length, t;

    if (!channel->key_count)
        return channel->constant;
    if (frame <= key->frame)
        return key->value * channel->value_scale;
    if (frame >= last->frame)
        return last->value * channel->value_scale;
    while (key[1].frame < frame)
        key++;
    length = (float)(key[1].frame - key->frame);
    t = (frame - key->frame) / length;
    return (2 * t * t * t - 3 * t * t + 1) * key->value * channel->value_scale +
           (3 * t * t - 2 * t * t * t) * key[1].value * channel->value_scale +
           (t * t * t - 2 * t * t + t) * length * key->slope * channel->slope_scale +
           (t * t * t - t * t) * length * key[1].slope * channel->slope_scale;
}

int PoseAt(float pose[POSE_SIZE], SeatMotion motion, float frame)
{
    int i;

    if (!g_loaded[motion])
        return 0;
    for (i = 0; i < POSE_SIZE; i++)
        pose[i] = ValueAt(&g_motions[motion][i], frame);
    return 1;
}
