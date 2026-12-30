/*
 * How long a RuntimeShader's program takes on this phone (core/src/drivers/mg_agsl.c): the rim of light of the core's tests, 587 x 107 pixels, by the file named in AGSL_C, on one thread and on as many as
 * there are processors.
 *
 *   qcc ... -DAGSL_C='"../core/src/drivers/mg_agsl.c"' -Icore/include -Icore/src probe/agslbench.c -lm      (tools as for the other probes)
 *   on -X aps=foreground ./agslbench
 */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/syspage.h>
#include <time.h>

#include AGSL_C

static int g_cpus = 1;
struct mg_thread { pthread_t t; void (*fn)(void *); void *arg; };
u64 mg_time_monotonic_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u64)t.tv_sec * 1000000000u + (u64)t.tv_nsec; }
int mg_cpu_count(void) { return g_cpus; }
i32 mg_atomic_add(volatile i32 *p, i32 v) { return __sync_add_and_fetch(p, v); }
static void *thread_main(void *arg) { mg_thread *t = (mg_thread *)arg; t->fn(t->arg); return NULL; }
mg_thread *mg_thread_start(void (*fn)(void *), void *arg, size_t stack, const char *name)
{
    mg_thread *t = (mg_thread *)calloc(1, sizeof(*t));
    (void)stack;
    (void)name;
    t->fn = fn;
    t->arg = arg;
    pthread_create(&t->t, NULL, thread_main, t);
    return t;
}
void mg_thread_join(mg_thread *t) { pthread_join(t->t, NULL); free(t); }

static const char *const RIM =
    "uniform float2 uHalf;\n uniform float2 uLight;\n uniform float uLightZ;\n uniform float uRadius;\n uniform float uLower;\n uniform float uUpper;\n uniform float uSteep;\n"
    "uniform float uShine;\n uniform float uDiffuse;\n uniform float uSpecular;\n uniform float uAmbient;\n uniform float uFallStart;\n uniform float uFallEnd;\n uniform float3 uColor;\n"
    "float sdf(float2 p) {\n    float2 q = abs(p) - uHalf + uRadius;\n    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - uRadius;\n}\n"
    "half4 main(float2 at) {\n"
    "    float2 p = at - uHalf;\n    float d = -sdf(p);\n    if (d < 0.0) return half4(0.0);\n"
    "    float2 e = float2(1.0, 0.0);\n    float2 g = float2(sdf(p + e.xy) - sdf(p - e.xy), sdf(p + e.yx) - sdf(p - e.yx));\n"
    "    float2 dir = g / max(length(g), 0.0001);\n    float flatness = smoothstep(uLower, uUpper, d);\n"
    "    float3 n = normalize(float3(dir * pow(1.0 - flatness, uSteep), 0.05 + flatness));\n"
    "    float3 l = normalize(float3(uLight - p, uLightZ));\n    float3 h = normalize(l + float3(0.0, 0.0, 1.0));\n"
    "    float diffuse = max(dot(n, l), 0.0) * uDiffuse;\n    float shine = pow(max(dot(n, h), 0.0), uShine) * uSpecular;\n"
    "    float fall = 1.0 - smoothstep(uFallStart, uFallEnd, distance(uLight, p));\n"
    "    float a = clamp((uAmbient + diffuse + shine) * mix(0.25, 1.0, fall), 0.0, 1.0);\n    return half4(half3(uColor * a), a);\n}\n";

int main(void)
{
    static u32 px[587 * 107];
    static const float m[6] = { 1, 0, 0, 0, 1, 0 };
    float half[2] = { 293.5f, 53.5f }, light[2] = { -120, -60 }, color[3] = { 1, 0.8f, 0.4f };
    static const struct { const char *name; float v; } one[] = { { "uLightZ", 90 }, { "uRadius", 40 }, { "uLower", 1 }, { "uUpper", 9 }, { "uSteep", 1.5f }, { "uShine", 24 },
                                                                 { "uDiffuse", 0.35f }, { "uSpecular", 0.5f }, { "uAmbient", 0.06f }, { "uFallStart", 60 }, { "uFallEnd", 340 } };
    char err[200] = "";
    int k, r;
    mg_agsl *s = mg_agsl_new(RIM, err, sizeof(err));
    if (!s) { printf("%s\n", err); return 1; }
    mg_agsl_set_floats(s, "uHalf", half, 2);
    mg_agsl_set_floats(s, "uLight", light, 2);
    mg_agsl_set_floats(s, "uColor", color, 3);
    for (k = 0; k < 11; k++) mg_agsl_set_floats(s, one[k].name, &one[k].v, 1);
    for (r = 0; r < 2; r++) {
        g_cpus = r ? _syspage_ptr->num_cpu : 1;
        for (k = 0; k < 4; k++) {
            const u64 t0 = mg_time_monotonic_ns();
            mg_agsl_render(s, px, 587, 107, 587 * 4, m);
            printf("%d processor(s): %.1f ms, %.0f ns a pixel\n", g_cpus, (double)(mg_time_monotonic_ns() - t0) / 1e6, (double)(mg_time_monotonic_ns() - t0) / (587 * 107));
        }
    }
    printf("a pixel of it: %08x\n", px[53 * 587 + 5]);
    return 0;
}
