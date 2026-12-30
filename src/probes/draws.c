/* SPDX-License-Identifier: GPL-3.0-only */
#include "probes/probes.h"

#include "game/device.h"
#include "settings.h"
#include "support/common.h"
#include "support/log.h"
#include "support/patch.h"

/* ===== Draws ===== */

#define MAX_WRITES 4096
#define MAX_DRAWS 2048
#define MAX_SHADERS 512
#define MAX_SHADER_SIZE (1u << 20)
#define VALUES 16 /* the first four registers of a write */

#define MAX_REPORTS 3
#define FIRST_REPORT_SECONDS 8.0
#define SECONDS_BETWEEN_REPORTS 20.0
#define SECONDS_PER_REPORT 3.0
#define MAX_REPORT_LINES 600
#define SAMPLE_MATRICES 4
#define WORLD_MATRIX_REGISTER 16

enum { VERTEX_STAGE, PIXEL_STAGE };

typedef struct ConstantWrite {
    int stage;
    unsigned start;
    unsigned count;
    int draw; /* draws done before it */
    float values[VALUES];
} ConstantWrite;

typedef struct Draw {
    unsigned vertex_shader;
    unsigned pixel_shader;
    unsigned primitives;
} Draw;

typedef struct Frame {
    ConstantWrite writes[MAX_WRITES];
    int write_count;
    Draw draws[MAX_DRAWS];
    int draw_count;
} Frame;

typedef struct ValueChange {
    double sum;
    float lowest;
    float highest;
} ValueChange;

typedef struct ReportLine {
    double mean;
    int write;
    int value;
} ReportLine;

typedef struct ShaderHash {
    void *shader;
    unsigned hash;
} ShaderHash;

static Frame g_frames[2];
static Frame *g_frame = &g_frames[0];
static Frame *g_last_frame = &g_frames[1];
static unsigned g_vertex_shader;
static unsigned g_pixel_shader;

static ValueChange g_changes[MAX_WRITES][VALUES];
static int g_pairs_compared;
static int g_frames_seen;

/* --- Recording --- */

/* Both kinds of shader have GetFunction in the same place. */
static HRESULT ReadShader(void *shader, void *code, UINT *size)
{
    return IDirect3DVertexShader9_GetFunction((IDirect3DVertexShader9 *)shader, code, size);
}

static unsigned HashShader(void *shader)
{
    unsigned hash = 2166136261u; /* FNV-1a */
    UINT size = 0;
    uint8_t *code;
    UINT i;

    ReadShader(shader, NULL, &size);
    if (!size || size >= MAX_SHADER_SIZE)
        return hash;
    code = malloc(size);
    if (!code)
        return hash;
    ReadShader(shader, code, &size);
    for (i = 0; i < size; i++)
        hash = (hash ^ code[i]) * 16777619u;
    free(code);
    return hash;
}

static unsigned ShaderHashOf(void *shader)
{
    static ShaderHash known[MAX_SHADERS];
    static int count;
    unsigned hash;
    int i;

    if (!shader)
        return 0;
    for (i = 0; i < count; i++)
        if (known[i].shader == shader)
            return known[i].hash;
    hash = HashShader(shader);
    if (count < MAX_SHADERS) {
        known[count].shader = shader;
        known[count].hash = hash;
        count++;
    }
    return hash;
}

static void RecordWrite(int stage, UINT start, const float *data, UINT count)
{
    ConstantWrite *write;

    if (!data || g_frame->write_count >= MAX_WRITES)
        return;
    write = &g_frame->writes[g_frame->write_count++];
    write->stage = stage;
    write->start = start;
    write->count = count;
    write->draw = g_frame->draw_count;
    memset(write->values, 0, sizeof write->values);
    memcpy(write->values, data, (count > 4 ? 4 : count) * 4 * sizeof(float));
}

static void RecordDraw(UINT primitives)
{
    if (g_frame->draw_count < MAX_DRAWS) {
        Draw *draw = &g_frame->draws[g_frame->draw_count];

        draw->vertex_shader = g_vertex_shader;
        draw->pixel_shader = g_pixel_shader;
        draw->primitives = primitives;
    }
    g_frame->draw_count++;
}

typedef DEVICE_METHOD_TYPE(SetVertexShaderConstantF) SetConstantsFn;
typedef DEVICE_METHOD_TYPE(SetVertexShader) SetVertexShaderFn;
typedef DEVICE_METHOD_TYPE(SetPixelShader) SetPixelShaderFn;
typedef DEVICE_METHOD_TYPE(DrawPrimitive) DrawPrimitiveFn;
typedef DEVICE_METHOD_TYPE(DrawIndexedPrimitive) DrawIndexedFn;

static SetConstantsFn g_set_vertex_constants;
static SetConstantsFn g_set_pixel_constants;
static SetVertexShaderFn g_set_vertex_shader;
static SetPixelShaderFn g_set_pixel_shader;
static DrawPrimitiveFn g_draw_primitive;
static DrawIndexedFn g_draw_indexed;

static HRESULT STDMETHODCALLTYPE SetVertexConstants(IDirect3DDevice9 *device, UINT start, const float *data, UINT count)
{
    RecordWrite(VERTEX_STAGE, start, data, count);
    return g_set_vertex_constants(device, start, data, count);
}

static HRESULT STDMETHODCALLTYPE SetPixelConstants(IDirect3DDevice9 *device, UINT start, const float *data, UINT count)
{
    RecordWrite(PIXEL_STAGE, start, data, count);
    return g_set_pixel_constants(device, start, data, count);
}

static HRESULT STDMETHODCALLTYPE SetVertexShaderHook(IDirect3DDevice9 *device, IDirect3DVertexShader9 *shader)
{
    g_vertex_shader = ShaderHashOf(shader);
    return g_set_vertex_shader(device, shader);
}

static HRESULT STDMETHODCALLTYPE SetPixelShaderHook(IDirect3DDevice9 *device, IDirect3DPixelShader9 *shader)
{
    g_pixel_shader = ShaderHashOf(shader);
    return g_set_pixel_shader(device, shader);
}

static HRESULT STDMETHODCALLTYPE DrawPrimitiveHook(IDirect3DDevice9 *device, D3DPRIMITIVETYPE type, UINT start,
                                                   UINT count)
{
    RecordDraw(count);
    return g_draw_primitive(device, type, start, count);
}

static HRESULT STDMETHODCALLTYPE DrawIndexedHook(IDirect3DDevice9 *device, D3DPRIMITIVETYPE type, INT base,
                                                 UINT first_vertex, UINT vertex_count, UINT start, UINT count)
{
    RecordDraw(count);
    return g_draw_indexed(device, type, base, first_vertex, vertex_count, start, count);
}

void DrawProbeHook(void **device_vtable)
{
    PatchVtableEntry(device_vtable, DEVICE_METHOD(SetVertexShaderConstantF), SetVertexConstants,
                     &g_set_vertex_constants);
    PatchVtableEntry(device_vtable, DEVICE_METHOD(SetPixelShaderConstantF), SetPixelConstants, &g_set_pixel_constants);
    PatchVtableEntry(device_vtable, DEVICE_METHOD(SetVertexShader), SetVertexShaderHook, &g_set_vertex_shader);
    PatchVtableEntry(device_vtable, DEVICE_METHOD(SetPixelShader), SetPixelShaderHook, &g_set_pixel_shader);
    PatchVtableEntry(device_vtable, DEVICE_METHOD(DrawPrimitive), DrawPrimitiveHook, &g_draw_primitive);
    PatchVtableEntry(device_vtable, DEVICE_METHOD(DrawIndexedPrimitive), DrawIndexedHook, &g_draw_indexed);
    Log("draw probe installed\n");
}

/* --- Comparing --- */

static void CompareWrite(int index)
{
    const ConstantWrite *now = &g_frame->writes[index];
    const ConstantWrite *before = &g_last_frame->writes[index];
    int i;

    if (now->stage != before->stage || now->start != before->start || now->count != before->count)
        return;
    for (i = 0; i < VALUES; i++) {
        ValueChange *change = &g_changes[index][i];

        if (g_pairs_compared == 0 || now->values[i] < change->lowest)
            change->lowest = now->values[i];
        if (g_pairs_compared == 0 || now->values[i] > change->highest)
            change->highest = now->values[i];
        change->sum += fabs((double)now->values[i] - (double)before->values[i]);
    }
}

static void CompareWithLastFrame(void)
{
    int i;

    g_frames_seen++;
    if (g_frame->write_count == 0 || g_frame->write_count != g_last_frame->write_count)
        return;
    for (i = 0; i < g_frame->write_count; i++)
        CompareWrite(i);
    g_pairs_compared++;
}

/* --- Reporting --- */

static int IsNearPoint(float x, float z)
{
    return fabs(x * 100.0 - g_settings.probe_draw_x) < g_settings.probe_draw_radius &&
           fabs(z * 100.0 - g_settings.probe_draw_z) < g_settings.probe_draw_radius;
}

/* A world matrix holds its position in the last column, or in the last row when it is transposed. */
static int PlacesNearPoint(const ConstantWrite *write)
{
    if (write->stage != VERTEX_STAGE || write->count < 3)
        return 0;
    return IsNearPoint(write->values[3], write->values[11]) || IsNearPoint(write->values[12], write->values[14]);
}

static int FindDrawsNearPoint(uint8_t *is_near)
{
    int count = 0;
    int i;

    memset(is_near, 0, MAX_DRAWS);
    if (g_settings.probe_draw_radius <= 0)
        return 0;
    for (i = 0; i < g_last_frame->write_count; i++) {
        const ConstantWrite *write = &g_last_frame->writes[i];

        if (write->draw >= MAX_DRAWS || is_near[write->draw] || !PlacesNearPoint(write))
            continue;
        is_near[write->draw] = 1;
        count++;
    }
    return count;
}

static int IsReported(const ConstantWrite *write, const uint8_t *is_near)
{
    if (g_settings.probe_draw_radius <= 0)
        return 1;
    return write->draw < MAX_DRAWS && is_near[write->draw];
}

static int CollectLines(ReportLine *lines, const uint8_t *is_near)
{
    int count = 0;
    int write;
    int value;

    for (write = 0; write < g_last_frame->write_count; write++) {
        if (!IsReported(&g_last_frame->writes[write], is_near))
            continue;
        for (value = 0; value < VALUES; value++) {
            if (g_changes[write][value].sum <= 0.0)
                continue;
            lines[count].mean = g_changes[write][value].sum / g_pairs_compared;
            lines[count].write = write;
            lines[count].value = value;
            count++;
        }
    }
    return count;
}

static int LargestChangeFirst(const void *a, const void *b)
{
    double first = ((const ReportLine *)a)->mean;
    double second = ((const ReportLine *)b)->mean;

    if (first == second)
        return 0;
    return second > first ? 1 : -1;
}

static void LogSampleMatrices(void)
{
    int logged = 0;
    int i;

    for (i = 0; i < g_last_frame->write_count && logged < SAMPLE_MATRICES; i++) {
        const ConstantWrite *write = &g_last_frame->writes[i];
        const float *v = write->values;

        if (write->stage != VERTEX_STAGE || write->count < 3 || write->start != WORLD_MATRIX_REGISTER)
            continue;
        Log("pd sample w%d c%u x%u: %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f\n",
            i, write->start, write->count, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11],
            v[12], v[13], v[14], v[15]);
        logged++;
    }
}

static void LogChange(const ReportLine *line, double seconds)
{
    static const Draw unknown;
    const ConstantWrite *write = &g_last_frame->writes[line->write];
    const ValueChange *change = &g_changes[line->write][line->value];
    const Draw *draw = write->draw < MAX_DRAWS ? &g_last_frame->draws[write->draw] : &unknown;

    Log("pd w%d %s c%u x%u comp %d mean %.6f/frame %.6f/s range %.4f..%.4f | draw %d vs %08x ps %08x prims %u\n",
        line->write, write->stage == PIXEL_STAGE ? "PS" : "VS", write->start, write->count, line->value, line->mean,
        line->mean * g_frames_seen / seconds, change->lowest, change->highest, write->draw, draw->vertex_shader,
        draw->pixel_shader, draw->primitives);
}

static void Report(double seconds)
{
    static ReportLine lines[MAX_WRITES * VALUES];
    static uint8_t is_near[MAX_DRAWS];
    int near_count = FindDrawsNearPoint(is_near);
    int count = CollectLines(lines, is_near);
    int i;

    LogSampleMatrices();
    qsort(lines, (size_t)count, sizeof lines[0], LargestChangeFirst);
    Log("pd report: %d frames in %.2f s (%.1f fps), %d frame pairs compared, %d writes and %d draws per frame, "
        "%d changing components, %d draws near the point\n",
        g_frames_seen, seconds, g_frames_seen / seconds, g_pairs_compared, g_last_frame->write_count,
        g_last_frame->draw_count, count, near_count);
    for (i = 0; i < count && i < MAX_REPORT_LINES; i++)
        LogChange(&lines[i], seconds);
    Log("pd ----\n");
}

static void NextFrame(void)
{
    Frame *finished = g_frame;

    g_frame = g_last_frame;
    g_last_frame = finished;
    g_frame->write_count = 0;
    g_frame->draw_count = 0;
}

/* ProbeDraw=1: which shader constants change between frames, and for which draws. Compare reports at two frame rates. */
void DrawProbeFrame(void)
{
    static double first_frame;
    static double report_start;
    static int measuring;
    static int reports;
    double now = SecondsNow();

    if (first_frame == 0.0)
        first_frame = now;
    if (measuring)
        CompareWithLastFrame();
    NextFrame();
    if (measuring && now - report_start >= SECONDS_PER_REPORT) {
        Report(now - report_start);
        measuring = 0;
        reports++;
        return;
    }
    if (measuring || reports >= MAX_REPORTS)
        return;
    if (now - first_frame < FIRST_REPORT_SECONDS + reports * SECONDS_BETWEEN_REPORTS)
        return;
    memset(g_changes, 0, sizeof g_changes);
    g_pairs_compared = 0;
    g_frames_seen = 0;
    report_start = now;
    measuring = 1;
}

/* ===== Constants ===== */

#define REGISTERS 256
#define SECONDS_PER_REPORT 3.0
#define MAX_CONSTANT_REPORTS 12

typedef struct Register {
    float value[4]; /* the first one set in this frame */
    float last_value[4];
    int is_set;
    int has_last;
    double change;
    int frames;
} Register;

typedef DEVICE_METHOD_TYPE(SetVertexShaderConstantF) SetConstantsFn;

static SetConstantsFn g_set_constants;
static Register g_registers[REGISTERS];

static HRESULT STDMETHODCALLTYPE SetConstants(IDirect3DDevice9 *device, UINT start, const float *data, UINT count)
{
    UINT i;

    for (i = 0; data && i < count && start + i < REGISTERS; i++) {
        Register *constant = &g_registers[start + i];

        if (constant->is_set)
            continue;
        memcpy(constant->value, data + 4 * i, sizeof constant->value);
        constant->is_set = 1;
    }
    return g_set_constants(device, start, data, count);
}

static void CompareConstants(Register *constant)
{
    int i;

    if (constant->has_last) {
        for (i = 0; i < 4; i++)
            constant->change += fabs((double)constant->value[i] - (double)constant->last_value[i]);
        constant->frames++;
    }
    memcpy(constant->last_value, constant->value, sizeof constant->value);
    constant->has_last = 1;
    constant->is_set = 0;
}

static void ReportConstant(double seconds)
{
    int i;

    for (i = 0; i < REGISTERS; i++) {
        const Register *constant = &g_registers[i];

        if (constant->frames <= 10 || constant->change <= 0.0)
            continue;
        Log("probe c%d: %.3f/s, %.2f/frame, now %.3f %.3f %.3f %.3f\n", i, constant->change / seconds,
            constant->change / constant->frames, constant->last_value[0], constant->last_value[1],
            constant->last_value[2], constant->last_value[3]);
    }
    Log("probe ----\n");
}

/* ProbeConsts=1: which vertex shader constants change from frame to frame. The same amount per frame at any frame rate
 * is a clock that counts frames. */
void ConstantProbeFrame(void)
{
    static double last_report;
    static int reports;
    double now = SecondsNow();
    int i;

    for (i = 0; i < REGISTERS; i++)
        if (g_registers[i].is_set)
            CompareConstants(&g_registers[i]);
    if (last_report == 0.0)
        last_report = now;
    if (now - last_report < SECONDS_PER_REPORT)
        return;
    if (reports++ < MAX_CONSTANT_REPORTS)
        ReportConstant(now - last_report);
    for (i = 0; i < REGISTERS; i++) {
        g_registers[i].change = 0.0;
        g_registers[i].frames = 0;
    }
    last_report = now;
}

void ConstantProbeHook(void **device_vtable)
{
    PatchVtableEntry(device_vtable, DEVICE_METHOD(SetVertexShaderConstantF), SetConstants, &g_set_constants);
}
