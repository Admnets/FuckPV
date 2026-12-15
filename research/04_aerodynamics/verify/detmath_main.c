#include "detmath_core.h"
int main(void) {
    int fails = 0;
    for (size_t c = 0; c < NCASES; c++) {
        const vec_case* vc = &CASES[c];
        uint8_t* buf = (uint8_t*)malloc((size_t)vc->n * 12);
        int two = 0, mism = 0;
        for (int i = 0; i < vc->n; i++) {
            float x = bitsf(vc->x[i]);
            float y = bitsf(vc->y[i]);
            float r = call(vc->name, x, y, &two);
            uint32_t want = vc->r ? vc->r[i] : vc->y[i]; if (fbits(r) != want) { if (mism < 3) printf("  %s[%d] x=%08X got %08X want %08X\n", vc->name, i, vc->x[i], fbits(r), want); mism++; }
            memcpy(buf + (size_t)i * (two ? 12 : 8), &vc->x[i], 4);
            memcpy(buf + (size_t)i * (two ? 12 : 8) + 4, &vc->y[i], 4);
            if (two) { uint32_t rb = fbits(r); memcpy(buf + (size_t)i * 12 + 8, &rb, 4); }
        }
        uint64_t h = xxh64(buf, (size_t)vc->n * (two ? 12 : 8), 0);
        printf("%-8s n=%5d  bits %s  hash %s  got %016llX want %016llX\n", vc->name, vc->n,
               mism ? "FAIL" : "ok", h == vc->expect ? "ok" : "FAIL",
               (unsigned long long)h, (unsigned long long)vc->expect);
        if (mism || h != vc->expect) fails++;
        free(buf);
    }
    printf("%s\n", fails ? "RESULT: FAIL" : "RESULT: ALL OK");
    return fails ? 1 : 0;
}
