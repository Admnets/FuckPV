/* test_detmath.c — golden-гейт det_math по векторам research/04_aerodynamics/test_vectors. */
#include "mt_api/core_math.h"
#include "mt_xxh64.h"
#include "vectors.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static float call_fn(const char* name, float x, float y, int* two) {
    *two = 0;
    if (!strcmp(name, "sin")) return mt_sin(x);
    if (!strcmp(name, "cos")) return mt_cos(x);
    if (!strcmp(name, "tan")) return mt_tan(x);
    if (!strcmp(name, "exp")) return mt_exp(x);
    if (!strcmp(name, "log")) return mt_log(x);
    if (!strcmp(name, "log2")) return mt_log2(x);
    if (!strcmp(name, "rsqrt")) return mt_rsqrt(x);
    if (!strcmp(name, "floorf")) return mt_floorf(x);
    if (!strcmp(name, "ceilf")) return mt_ceilf(x);
    if (!strcmp(name, "roundf")) return mt_roundf(x);
    if (!strcmp(name, "rintf")) return mt_rintf(x);
    *two = 1;
    if (!strcmp(name, "atan2")) return mt_atan2(x, y);
    return mt_pow(x, y);
}

int main(void) {
    mt_fp_env_init();
    int fails = 0;
    for (size_t c = 0; c < NCASES; c++) {
        const vec_case* vc = &CASES[c];
        uint8_t* buf = (uint8_t*)malloc((size_t)vc->n * 12u);
        int two = 0, mism = 0;
        for (int i = 0; i < vc->n; i++) {
            float x = mt_bits_f32(vc->x[i]);
            float y = mt_bits_f32(vc->y[i]);
            float r = call_fn(vc->name, x, y, &two);
            uint32_t want = vc->r ? vc->r[i] : vc->y[i];
            if (mt_f32_bits(r) != want) {
                if (mism < 3) printf("  %s[%d] x=%08X got %08X want %08X\n", vc->name, i, vc->x[i], mt_f32_bits(r), want);
                mism++;
            }
            size_t rec = two ? 12u : 8u;
            mt_put_u32le(buf + (size_t)i * rec, vc->x[i]);
            mt_put_u32le(buf + (size_t)i * rec + 4, vc->y[i]);
            if (two) mt_put_u32le(buf + (size_t)i * rec + 8, mt_f32_bits(r));
        }
        uint64_t h = mt_xxh64(buf, (size_t)vc->n * (two ? 12u : 8u), 0);
        int ok = (!mism && h == vc->expect);
        printf("%-8s n=%5d bits %s hash %s %016llX (want %016llX)\n", vc->name, vc->n,
               mism ? "FAIL" : "ok", (h == vc->expect) ? "ok" : "FAIL",
               (unsigned long long)h, (unsigned long long)vc->expect);
        if (!ok) fails++;
        free(buf);
    }
    printf("%s\n", fails ? "RESULT: FAIL" : "RESULT: ALL OK");
    return fails ? 1 : 0;
}
