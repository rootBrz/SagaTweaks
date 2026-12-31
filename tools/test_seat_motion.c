/* SPDX-License-Identifier: GPL-3.0-only */
/* Reads the files in Saucer. Includes the implementation: tests its static functions. */
#undef NDEBUG
#include <assert.h>

#include "features/seat_motion.c"

/* Worked out from the same files by a separate script. */
static const struct {
    SeatMotion motion;
    float frame;
    float pose[POSE_SIZE];
} k_expected[] = {
    { SEAT_HOVER, 0.0f, { 0.03288f, 0.00633f, 0.00000f, 0.00000f, -0.10671f, 0.12059f, 1.00000f, 1.00000f, 1.00000f } },
    { SEAT_HOVER, 40.5f, { 0.01403f, -0.00463f, 0.00000f, 0.00000f, 0.08426f, -0.01261f, 1.00000f, 1.00000f, 1.00000f } },
    { SEAT_HOVER, 118.0f, { 0.03288f, 0.00633f, 0.00000f, 0.00000f, -0.10671f, 0.12059f, 1.00000f, 1.00000f, 1.00000f } },
    { SEAT_FORWARD, 10.0f, { -0.00872f, -0.00372f, 0.00000f, 0.17453f, -0.12473f, 0.02581f, 1.00000f, 1.00000f, 1.00000f } },
    { SEAT_FORWARD, 70.5f, { -0.01525f, -0.00463f, 0.00000f, 0.17453f, -0.10484f, 0.00687f, 1.00000f, 1.00000f, 1.00000f } },
    { SEAT_FORCE, 33.0f, { -0.02006f, 0.00273f, 0.00000f, 0.00000f, 0.12370f, -0.09850f, 1.00000f, 1.00000f, 1.00000f } },
    { SEAT_IN, 5.0f, { -0.04307f, 0.13244f, 0.14224f, -1.17560f, 0.00401f, -0.05470f, 0.00998f, 0.00998f, 0.00998f } },
    { SEAT_IN, 13.5f, { -0.03921f, 0.45116f, 0.13442f, 3.80500f, 0.01099f, -0.14997f, 0.42238f, 0.42238f, 0.42238f } },
    { SEAT_IN, 44.0f, { 0.00016f, 0.00737f, 0.00454f, 6.20958f, 0.00000f, 0.00000f, 1.00000f, 1.00000f, 1.00000f } },
    { SEAT_OUT, 0.0f, { -0.00426f, -0.00287f, 0.00000f, 0.00000f, -0.08911f, 0.03817f, 1.00000f, 1.00000f, 1.00000f } },
    { SEAT_OUT, 9.5f, { -0.00426f, 0.20039f, -0.17533f, -3.14159f, -0.08911f, 0.03817f, 0.35030f, 0.35030f, 0.35030f } },
    { SEAT_OUT, 19.0f, { -0.00426f, -0.00287f, -0.35065f, -6.28319f, -0.08911f, 0.03817f, 0.00998f, 0.00998f, 0.00998f } },
};

static void TestPoses(void)
{
    int i, k;

    for (i = 0; i < COUNT(k_expected); i++) {
        float pose[POSE_SIZE];

        assert(PoseAt(pose, k_expected[i].motion, k_expected[i].frame));
        for (k = 0; k < POSE_SIZE; k++)
            assert(fabsf(pose[k] - k_expected[i].pose[k]) < 0.0001f);
    }
}

/* Every cut and every changed byte must be refused or read without leaving the file. */
static void TestDamagedFiles(const char *path)
{
    static Channel channels[POSE_SIZE];
    uint8_t file[MAX_FILE_SIZE];
    FILE *stream = fopen(path, "rb");
    uint32_t size, i;

    assert(stream);
    size = (uint32_t)fread(file, 1, sizeof file, stream);
    fclose(stream);
    assert(ReadMotion(channels, file, size));
    for (i = 0; i < size; i++) {
        uint8_t *cut = malloc(i ? i : 1);

        memcpy(cut, file, i);
        ReadMotion(channels, cut, i);
        free(cut);
        file[i] ^= 0xFF;
        ReadMotion(channels, file, size);
        file[i] ^= 0xFF;
    }
    assert(!ReadMotion(channels, file, 100));
}

int main(void)
{
    float pose[POSE_SIZE];

    assert(!PoseAt(pose, SEAT_HOVER, 0));
    LoadSeatMotions();
    TestPoses();
    TestDamagedFiles("Saucer\\HoverOut.ani");
    puts("seat motion tests passed");
    return 0;
}
