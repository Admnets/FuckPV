/* test_level_colliders.c — T-094 (HR-002-2e): геометрия уровня COLL в физике.
 *
 * Проверяет app_level_colliders_apply(): перенос OBB/материалов COLL .mtlvl в
 * cp_world. Спавн над верхом коллайдера: без переноса дрон проваливается
 * (физика знает только плоскость земли), с переносом — остаётся на коллайдере
 * (box col_wall_n race_ring; convex silo bando — проверка центра локального AABB).
 */
#include "mt_api/core_physics.h"
#include "mt_api/core_math.h"
#include "mt_api/mt_constants.h"
#include "mt_api/render_retro.h"
#include "app_level_colliders.h"
#include "mt_preset.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
static int checks = 0;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        checks++;                                                                                  \
        if (!(cond)) {                                                                             \
            printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                 \
            fails++;                                                                               \
        }                                                                                          \
    } while (0)

static unsigned char *slurp(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    long sz;
    unsigned char *buf;
    size_t rd;
    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }
    sz = ftell(f);
    if (sz <= 0) {
        fclose(f);
        return NULL;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = (unsigned char *)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    rd = fread(buf, 1u, (size_t)sz, f);
    fclose(f);
    if (rd != (size_t)sz) {
        free(buf);
        return NULL;
    }
    *out_len = (size_t)sz;
    return buf;
}

static void make_desc(cp_desc *desc) {
    char err[256];
    char path[1024];
    mt_status st;
    memset(desc, 0, sizeof(*desc));
    snprintf(path, sizeof(path), "%s/drone_5_freestyle.json", MT_PRESETS_DIR);
    st = mt_preset_load_file(path, desc, err, sizeof(err));
    CHECK(st == MT_OK, "load 5in preset");
    if (st != MT_OK)
        printf("preset error: %s\n", err);
}

typedef struct {
    int apply;
    uint32_t count;
    float y;
    uint32_t contact_flags;
    uint32_t flags;
    uint64_t hash;
    int finite;
} sim_result;

static sim_result run_fall(const cp_desc *desc, const rr_level_gpu *level, int apply) {
    sim_result res;
    cp_world *w;
    cp_state st;
    cp_esc_input in;
    uint32_t ncoll = 0u;
    uint32_t i;
    const int ticks = 4000;

    memset(&res, 0, sizeof(res));
    w = cp_create(desc, NULL);
    if (!w) {
        CHECK(0, "cp_create");
        return res;
    }
    if (apply) {
        res.apply = app_level_colliders_apply(w, level, &ncoll);
        res.count = ncoll;
    }
    cp_reset(w, desc, desc->master_seed);
    memset(&in, 0, sizeof(in));
    memset(&st, 0, sizeof(st));
    for (i = 0u; i < (uint32_t)ticks; i++)
        cp_step(w, &in, &st);
    res.y = st.pose.pos.y;
    res.contact_flags = st.contact_flags;
    res.flags = st.flags;
    res.hash = cp_state_hash(w);
    res.finite = mt_is_finite(st.pose.pos.x) && mt_is_finite(st.pose.pos.y) &&
                 mt_is_finite(st.pose.pos.z) && st.nan_count == 0;
    cp_destroy(w);
    return res;
}

static void test_race_ring(void) {
    char path[1024];
    size_t sz = 0u;
    unsigned char *bytes;
    rr_level_gpu *level = NULL;
    mt_status st;
    cp_desc desc;
    sim_result with_c, without_c, again;

    snprintf(path, sizeof(path), "%s/race_ring/race_ring.mtlvl", MT_LEVELS_DIR);
    bytes = slurp(path, &sz);
    CHECK(bytes != NULL && sz > 0u, "read race_ring.mtlvl");
    if (!bytes)
        return;
    st = rr_level_load(bytes, sz, &level);
    CHECK(st == MT_OK && level != NULL, "rr_level_load race_ring");
    free(bytes);
    if (st != MT_OK || !level)
        return;

    make_desc(&desc);
    /* col_wall_n race_ring: center (0,25,-81), half (82,25,1) -> верх y=50. */
    desc.spawn_pos.x = 0.0f;
    desc.spawn_pos.y = 50.0f + desc.body.body_radius_m + 0.3f;
    desc.spawn_pos.z = -81.0f;
    memset(&desc.spawn_rot, 0, sizeof(desc.spawn_rot));

    with_c = run_fall(&desc, level, 1);
    CHECK(with_c.apply == 43, "race_ring: 43 colliders applied");
    CHECK(with_c.count == 43u, "race_ring: out_count == 43");
    CHECK(with_c.finite, "race_ring: finite state");
    CHECK(with_c.y > 49.9f && with_c.y < 50.3f, "race_ring: body rests on wall top (y ~ 50.085)");
    CHECK(with_c.contact_flags != 0u, "race_ring: contact flags on wall");
    CHECK((with_c.flags & CP_STATE_FLAG_CRASHED) == 0u, "race_ring: landing not a crash");
    CHECK((with_c.flags & CP_STATE_FLAG_RESPAWNED) == 0u, "race_ring: no respawn");

    /* Контроль: та же точка без коллайдеров — тело свободно падает мимо y=50. */
    without_c = run_fall(&desc, level, 0);
    CHECK(without_c.apply == 0 && without_c.count == 0u, "race_ring: control no colliders");
    CHECK(without_c.y < 49.6f, "race_ring: control falls through wall (old defect)");

    again = run_fall(&desc, level, 1);
    CHECK(again.y == with_c.y && again.hash == with_c.hash, "race_ring: deterministic two runs");

    /* Невалидные аргументы. */
    CHECK(app_level_colliders_apply(NULL, level, NULL) < 0, "apply NULL world");
    {
        cp_world *w2 = cp_create(&desc, NULL);
        CHECK(w2 != NULL, "cp_create for NULL level test");
        if (w2) {
            CHECK(app_level_colliders_apply(w2, NULL, NULL) < 0, "apply NULL level");
            cp_destroy(w2);
        }
    }

    /* Второй мир получает те же 43 коллайдера; повторный apply после
     * finalize геометрии должен вернуть ошибку. */
    {
        uint32_t n = 99u;
        cp_world *w3 = cp_create(&desc, NULL);
        CHECK(w3 != NULL, "cp_create for second world test");
        if (w3) {
            int rc2 = app_level_colliders_apply(w3, level, &n);
            CHECK(rc2 == 43 && n == 43u, "second world same 43 colliders");
            CHECK(app_level_colliders_apply(w3, level, &n) < 0, "apply after finalize fails");
            cp_destroy(w3);
        }
    }

    rr_level_free(level);
}

static void test_bando_convex(void) {
    char path[1024];
    size_t sz = 0u;
    unsigned char *bytes;
    rr_level_gpu *level = NULL;
    mt_status st;
    cp_desc desc;
    sim_result with_c, without_c;

    snprintf(path, sizeof(path), "%s/bando/bando.mtlvl", MT_LEVELS_DIR);
    bytes = slurp(path, &sz);
    CHECK(bytes != NULL && sz > 0u, "read bando.mtlvl");
    if (!bytes)
        return;
    st = rr_level_load(bytes, sz, &level);
    CHECK(st == MT_OK && level != NULL, "rr_level_load bando");
    free(bytes);
    if (st != MT_OK || !level)
        return;

    make_desc(&desc);
    /* col_silo bando: convex, pos (-6,0,-44), вершины y 0..24 (x/z ±4).
     * Локальный AABB: центр (0,12,0), half (4,12,4) -> верх мира y=24. */
    desc.spawn_pos.x = -6.0f;
    desc.spawn_pos.y = 24.0f + desc.body.body_radius_m + 0.3f;
    desc.spawn_pos.z = -44.0f;
    memset(&desc.spawn_rot, 0, sizeof(desc.spawn_rot));

    with_c = run_fall(&desc, level, 1);
    CHECK(with_c.apply == 204, "bando: 204 colliders applied");
    CHECK(with_c.count == 204u, "bando: out_count == 204");
    CHECK(with_c.finite, "bando: finite state");
    CHECK(with_c.y > 23.9f && with_c.y < 24.3f,
          "bando: body rests on convex silo top (y ~ 24.085)");
    CHECK(with_c.contact_flags != 0u, "bando: contact flags on silo");
    CHECK((with_c.flags & CP_STATE_FLAG_CRASHED) == 0u, "bando: landing not a crash");

    without_c = run_fall(&desc, level, 0);
    CHECK(without_c.y < 23.7f, "bando: control falls through silo (old defect)");

    rr_level_free(level);
}

int main(void) {
    test_race_ring();
    test_bando_convex();
    if (fails) {
        printf("level_colliders_test: FAIL (%d/%d)\n", fails, checks);
        return 1;
    }
    printf("level_colliders_test: PASS (%d checks)\n", checks);
    return 0;
}
