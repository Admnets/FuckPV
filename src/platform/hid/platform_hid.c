/* platform_hid.c — ядро модуля platform_hid (T-073, контракт include/mt_api/platform_hid.h).
 *
 * SPSC-кольцо 32×64 Б, политика «сэмпл → тик» (ZOH/coalesce/failsafe), профиль,
 * калибровка, реплей, статус. Бэкенд (SDL3 HIDAPI / virtual / web-заглушка) подключается
 * через platform_hid_internal.h. Ноль аллокаций в тике, чистые функции — float32 без libm.
 */
#include "platform_hid_internal.h"

#include <stdio.h>
#include <string.h>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

/* ------------------------------------------------------------------------- */
/* Атомики (без <stdatomic.h>: GCC/Clang builtins, MSVC interlocked, WASM —   */
/* однопоточный web)                                                          */
/* ------------------------------------------------------------------------- */

#if defined(__EMSCRIPTEN__)

static uint32_t hid_atomic_load_u32(const uint32_t *p) {
    return *p;
}
static void hid_atomic_store_u32(uint32_t *p, uint32_t v) {
    *p = v;
}
static uint32_t hid_atomic_exchange_u32(uint32_t *p, uint32_t v) {
    uint32_t old = *p;
    *p = v;
    return old;
}
static void hid_atomic_or_u32(uint32_t *p, uint32_t v) {
    *p |= v;
}
static uint64_t hid_atomic_add_u64(uint64_t *p, uint64_t v) {
    *p += v;
    return *p;
}
static uint64_t hid_atomic_load_u64(const uint64_t *p) {
    return *p;
}
static void hid_atomic_store_u64(uint64_t *p, uint64_t v) {
    *p = v;
}

#elif defined(_MSC_VER)

static uint32_t hid_atomic_load_u32(const uint32_t *p) {
    return (uint32_t)_InterlockedCompareExchange((volatile long *)p, 0, 0);
}
static void hid_atomic_store_u32(uint32_t *p, uint32_t v) {
    (void)_InterlockedExchange((volatile long *)p, (long)v);
}
static uint32_t hid_atomic_exchange_u32(uint32_t *p, uint32_t v) {
    return (uint32_t)_InterlockedExchange((volatile long *)p, (long)v);
}
static void hid_atomic_or_u32(uint32_t *p, uint32_t v) {
    (void)_InterlockedOr((volatile long *)p, (long)v);
}
static uint64_t hid_atomic_add_u64(uint64_t *p, uint64_t v) {
    return (uint64_t)_InterlockedExchangeAdd64((volatile __int64 *)p, (__int64)v) + v;
}
static uint64_t hid_atomic_load_u64(const uint64_t *p) {
    return (uint64_t)_InterlockedCompareExchange64((volatile __int64 *)p, 0, 0);
}
static void hid_atomic_store_u64(uint64_t *p, uint64_t v) {
    (void)_InterlockedExchange64((volatile __int64 *)p, (__int64)v);
}

#else

static uint32_t hid_atomic_load_u32(const uint32_t *p) {
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
}
static void hid_atomic_store_u32(uint32_t *p, uint32_t v) {
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
}
static uint32_t hid_atomic_exchange_u32(uint32_t *p, uint32_t v) {
    return __atomic_exchange_n(p, v, __ATOMIC_ACQ_REL);
}
static void hid_atomic_or_u32(uint32_t *p, uint32_t v) {
    (void)__atomic_fetch_or(p, v, __ATOMIC_RELAXED);
}
static uint64_t hid_atomic_add_u64(uint64_t *p, uint64_t v) {
    return __atomic_fetch_add(p, v, __ATOMIC_RELAXED) + v;
}
static uint64_t hid_atomic_load_u64(const uint64_t *p) {
    return __atomic_load_n(p, __ATOMIC_RELAXED);
}
static void hid_atomic_store_u64(uint64_t *p, uint64_t v) {
    __atomic_store_n(p, v, __ATOMIC_RELAXED);
}

#endif

#if defined(_MSC_VER)
#define HID_ALIGNAS(n) __declspec(align(n))
#else
#define HID_ALIGNAS(n) _Alignas(n)
#endif

_Static_assert(sizeof(hid_raw_sample) == 64, "hid_raw_sample must be 64 bytes");
_Static_assert(sizeof(mt_input_tick_sample) == 88, "mt_input_tick_sample ABI");

/* ------------------------------------------------------------------------- */
/* Внутренние типы/состояние                                                  */
/* ------------------------------------------------------------------------- */

typedef struct {
    mt_tick_t tick;
    uint64_t seq;
    float ch[HID_MAX_CHANNELS];
    uint32_t switches;
    uint8_t connected;
    uint8_t _pad[3];
} hid_replay_record;

typedef struct {
    HID_ALIGNAS(64) uint32_t tail;
    uint8_t _pad_tail[60];
    HID_ALIGNAS(64) uint32_t head;
    uint8_t _pad_head[60];
    HID_ALIGNAS(64) hid_raw_sample slot[HID_QUEUE_CAP];
} hid_spsc;

#define HID_LAT_BUCKETS 64u

typedef struct {
    int initialized;
    uint32_t active_backend; /* hid_backend, atomic-ish */
    int device_open;
    int device_connected;
    hid_device_config open_cfg;
    hid_device_info open_info;
    hid_report_layout layout;
    int have_layout;
    uint32_t open_flags;
    int wallclock_enabled;

    hid_profile prof_slots[2];
    uint32_t prof_active;

    hid_device_info devices[HID_INTERNAL_MAX_DEVICES];
    int device_count;
    int enumerated;

    hid_spsc q;
    uint64_t prod_seq;

    uint64_t samples_produced;
    uint64_t samples_dropped;
    uint64_t samples_consumed;
    uint64_t samples_coalesced;
    uint64_t samples_held;
    uint64_t seq_gaps;
    uint64_t timeouts;
    uint32_t queue_depth_max;

    uint64_t hist_ticks[HID_LAT_BUCKETS];
    uint64_t hist_ticks_total;
    uint32_t latency_max;
    uint64_t hist_wall[HID_LAT_BUCKETS];
    uint64_t hist_wall_total;
    uint32_t wall_max;

    uint32_t events;

    mt_input_tick_sample hold;
    int have_sample;
    int in_failsafe;
    mt_tick_t last_new_tick;
    uint64_t last_seq;
    int have_seq;
    uint32_t timeout_ticks;
    float sample_rate_ema;
    mt_tick_t last_rate_tick;
    int have_rate_tick;
    uint32_t current_tick_hint;

    uint32_t last_lock;
    mt_input_tick_sample last_sample;

    uint32_t replay_mode;
    mt_tick_t replay_start_tick;
    uint32_t replay_count;
    uint32_t replay_pos;
    uint32_t replay_has_current;
    hid_replay_record replay_buf[HID_REPLAY_CAP];
    hid_replay_record replay_cur;

    float kb_ch[4];
    float kb_axes[8];
    uint32_t kb_prev_buttons;
    int kb_have;

    /* T-101: hot-plug и выбор устройства (внутреннее состояние, не публичный ABI). */
    uint32_t hp_generation;
    uint32_t hp_refresh_count;
    uint32_t hp_events_pending;
    uint32_t hp_last_events;
    uint32_t hp_switches;
    int hp_enabled;
    int hp_prev_ready;
    int hp_manual_keyboard;
    int hp_prefer_keyboard;
    int hp_debug_override;
    int hp_debug_cal_required;
    uint32_t hp_debug_gen;
    char hp_pref_path[256];
    char hp_pref_key[HID_DEVICE_KEY_MAX];
    char hp_prev_paths[HID_INTERNAL_MAX_DEVICES][256];
    uint64_t hp_prev_ids[HID_INTERNAL_MAX_DEVICES];
    int hp_prev_count;
    hid_device_config hp_cfg;

    /* T-144: descriptor hash активного устройства и кэш по path. */
    uint64_t open_desc_hash;
    int open_desc_valid;
    struct {
        char path[256];
        uint64_t hash;
    } desc_cache[32];
    int desc_cache_count;
} hid_state;

static hid_state g_hid;

/* ------------------------------------------------------------------------- */
/* Утилиты                                                                    */
/* ------------------------------------------------------------------------- */

static float hid_clampf(float x, float lo, float hi) {
    if (!(x == x)) {
        return 0.0f;
    }
    if (x < lo) {
        return lo;
    }
    if (x > hi) {
        return hi;
    }
    return x;
}

static float hid_absf(float x) {
    return x < 0.0f ? -x : x;
}

static uint32_t hid_clamp_ch_count(uint8_t n) {
    if (n < 1u) {
        return 1u;
    }
    if (n > HID_MAX_CHANNELS) {
        return HID_MAX_CHANNELS;
    }
    return n;
}

static uint32_t hid_timeout_ticks_from_profile(const hid_profile *p) {
    uint32_t ms = p ? (uint32_t)p->failsafe_timeout_ms : 0u;
    if (ms == 0u) {
        ms = HID_DEFAULT_TIMEOUT_MS;
    }
    if (ms > 60000u) {
        ms = 60000u;
    }
    return ms * (MT_TICK_HZ / 1000u);
}

static uint32_t hid_lat_bucket(uint32_t v) {
    uint32_t idx = 0;
    if (v == 0u) {
        return 0u;
    }
    while (idx < 31u && (v >> idx) != 0u) {
        idx++;
    }
    /* idx = floor(log2(v)) + 1 */
    return idx < HID_LAT_BUCKETS ? idx : HID_LAT_BUCKETS - 1u;
}

static uint32_t hid_bucket_upper(uint32_t i) {
    if (i == 0u) {
        return 0u;
    }
    if (i >= 32u) {
        return 0xFFFFFFFFu;
    }
    return (1u << i) - 1u;
}

static void hid_hist_add(uint64_t hist[HID_LAT_BUCKETS], uint64_t *total, uint32_t *vmax,
                         uint32_t v) {
    uint32_t b = hid_lat_bucket(v);
    hist[b]++;
    (*total)++;
    if (v > *vmax) {
        *vmax = v;
    }
}

static uint32_t hid_hist_percentile(const uint64_t hist[HID_LAT_BUCKETS], uint64_t total,
                                    uint32_t pct) {
    uint64_t target;
    uint64_t acc = 0;
    uint32_t i;
    if (total == 0u) {
        return 0u;
    }
    target = (total * (uint64_t)pct + 99u) / 100u;
    if (target == 0u) {
        target = 1u;
    }
    for (i = 0; i < HID_LAT_BUCKETS; i++) {
        acc += hist[i];
        if (acc >= target) {
            return hid_bucket_upper(i);
        }
    }
    return hid_bucket_upper(HID_LAT_BUCKETS - 1u);
}

/* ------------------------------------------------------------------------- */
/* Профиль по умолчанию                                                       */
/* ------------------------------------------------------------------------- */

void hid__default_profile(hid_profile *p) {
    int i;
    if (!p) {
        return;
    }
    memset(p, 0, sizeof(*p));
    p->struct_size = (uint32_t)sizeof(hid_profile);
    p->format_version = 1u;
    memcpy(p->name, "default", 8);
    p->backend = HID_BACKEND_AUTO;
    p->channel_map = HID_CHMAP_AETR;
    p->channel_count = 8u;
    p->switch_count = 0u;
    p->poll_hz = HID_DEFAULT_POLL_HZ;
    p->failsafe_timeout_ms = HID_DEFAULT_TIMEOUT_MS;
    p->failsafe_hold_aux = 0u;
    p->failsafe_throttle = 0u;
    p->report_id = 0u;
    p->report_size = 0u;
    p->layout.report_id = 0u;
    p->layout.axis_count = 0u;
    p->layout.button_offset = 0xFFu;
    p->layout.button_count = 0u;
    for (i = 0; i < (int)HID_MAX_CHANNELS; i++) {
        p->rate[i] = 1.0f;
        p->src_axis[i] = 0xFFu;
        p->deadband[i] = 0.0f;
        p->expo[i] = 0.0f;
        p->trim[i] = 0.0f;
        p->invert[i] = 0u;
        p->min[i] = 0.0f;
        p->max[i] = 0.0f;
        p->center[i] = 0.0f;
    }
    for (i = 0; i < 4; i++) {
        p->src_axis[i] = (uint8_t)i;
    }
}

/* ------------------------------------------------------------------------- */
/* Чистые функции: свитчи, кривые, RC                                         */
/* ------------------------------------------------------------------------- */

uint32_t hid_eval_switches(const hid_profile *p, const float axes_norm[HID_MAX_AXES],
                           uint32_t buttons) {
    uint32_t result = 0u;
    int count;
    int i;
    if (!p || !axes_norm) {
        return 0u;
    }
    count = (int)p->switch_count;
    if (count < 0) {
        count = 0;
    }
    if (count > (int)HID_MAX_SWITCHES) {
        count = (int)HID_MAX_SWITCHES;
    }
    for (i = 0; i < count; i++) {
        const hid_switch_cfg *s = &p->switches[i];
        float v;
        float t0;
        float t1;
        int pos;
        if (s->source == 0u) {
            v = (s->index < HID_MAX_AXES) ? axes_norm[s->index] : 0.0f;
            if (!(v == v)) {
                v = 0.0f;
            }
            v = hid_clampf(v, -1.0f, 1.0f);
        } else {
            uint32_t bit = (s->index < 32u) ? ((buttons >> s->index) & 1u) : 0u;
            v = bit ? 1.0f : -1.0f;
        }
        t0 = (float)s->threshold_milli[0] * 0.001f;
        t1 = (float)s->threshold_milli[1] * 0.001f;
        if (s->positions == 3u) {
            if (v < t0) {
                pos = 0;
            } else if (v < t1) {
                pos = 1;
            } else {
                pos = 2;
            }
        } else {
            pos = (v < t0) ? 0 : 1;
        }
        if (s->flags & 0x01u) {
            int positions = (s->positions == 3u) ? 3 : 2;
            pos = positions - 1 - pos;
        }
        if (pos < 0) {
            pos = 0;
        }
        if (s->positions == 3u) {
            if (pos > 2) {
                pos = 2;
            }
        } else if (pos > 1) {
            pos = 1;
        }
        result |= ((uint32_t)pos & 3u) << (2u * (uint32_t)i);
    }
    return result;
}

static float hid_apply_channel(const hid_profile *p, int c, float x0) {
    float mn = p->min[c];
    float mx = p->max[c];
    float ce = p->center[c];
    float x1, x2, x3, x4, x5, x6;
    float d, e, r, t;

    if (!(x0 == x0)) {
        x0 = 0.0f;
    }
    x0 = hid_clampf(x0, -1.0f, 1.0f);
    if (!(mn < mx)) {
        mn = -1.0f;
        mx = 1.0f;
        ce = 0.0f;
    } else if (!(ce >= mn && ce <= mx)) {
        ce = (mn + mx) * 0.5f;
    }
    if (x0 < ce) {
        x1 = (x0 - ce) / (ce - mn);
    } else {
        x1 = (x0 - ce) / (mx - ce);
    }
    x1 = hid_clampf(x1, -1.0f, 1.0f);
    x2 = p->invert[c] ? -x1 : x1;
    d = hid_clampf(p->deadband[c], 0.0f, 0.5f);
    if (hid_absf(x2) <= d) {
        x3 = 0.0f;
    } else {
        float sgn = x2 < 0.0f ? -1.0f : 1.0f;
        x3 = sgn * (hid_absf(x2) - d) / (1.0f - d);
    }
    e = hid_clampf(p->expo[c], 0.0f, 1.0f);
    x4 = x3 * (1.0f - e) + x3 * x3 * x3 * e;
    r = p->rate[c];
    if (r == 0.0f) {
        r = 1.0f;
    }
    r = hid_clampf(r, 0.1f, 2.0f);
    x5 = hid_clampf(x4 * r, -1.0f, 1.0f);
    t = hid_clampf(p->trim[c], -0.5f, 0.5f);
    x6 = hid_clampf(x5 + t, -1.0f, 1.0f);
    return x6;
}

void hid_apply_profile(const hid_profile *p, const mt_input_sample *raw, float out_ch[16]) {
    int c;
    int i;
    int sw_count;

    if (!out_ch) {
        return;
    }
    for (c = 0; c < (int)HID_MAX_CHANNELS; c++) {
        out_ch[c] = 0.0f;
    }
    if (!p || !raw) {
        return;
    }
    for (c = 0; c < (int)HID_MAX_CHANNELS; c++) {
        if (p->src_axis[c] != 0xFFu) {
            out_ch[c] = hid_apply_channel(p, c, raw->ch[c]);
        }
    }
    sw_count = (int)p->switch_count;
    if (sw_count < 0) {
        sw_count = 0;
    }
    if (sw_count > (int)HID_MAX_SWITCHES) {
        sw_count = (int)HID_MAX_SWITCHES;
    }
    for (i = 0; i < sw_count; i++) {
        const hid_switch_cfg *s = &p->switches[i];
        uint32_t pos;
        int aux;
        float val;
        if (s->aux_channel == 0xFFu) {
            continue;
        }
        aux = 4 + (int)s->aux_channel;
        if (aux >= (int)HID_MAX_CHANNELS) {
            continue;
        }
        pos = (raw->switches >> (2u * (uint32_t)i)) & 3u;
        if (s->positions == 3u) {
            if (pos > 2u) {
                pos = 2u;
            }
            val = (pos == 0u) ? -1.0f : ((pos == 1u) ? 0.0f : 1.0f);
        } else {
            if (pos > 1u) {
                pos = 1u;
            }
            val = (pos == 0u) ? -1.0f : 1.0f;
        }
        out_ch[aux] = val;
    }
}

static int hid_rc_us_from_ch(float ch) {
    float v;
    int32_t r;
    int32_t us;
    if (!(ch == ch)) {
        return 1500;
    }
    ch = hid_clampf(ch, -1.0f, 1.0f);
    v = ch * 500.0f;
    if (v >= 0.0f) {
        r = (int32_t)(v + 0.5f);
    } else {
        r = -(int32_t)(-v + 0.5f);
    }
    us = 1500 + r;
    if (us < 1000) {
        us = 1000;
    }
    if (us > 2000) {
        us = 2000;
    }
    return (int)us;
}

void hid_to_rc(const mt_input_tick_sample *s, mt_rc_frame *out) {
    int i;
    uint32_t ch_count;
    static const uint8_t map[4] = {0u, 1u, 3u, 2u};

    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->channel_count = 16u;
    for (i = 0; i < 16; i++) {
        out->rc_us[i] = 1500u;
        out->switch_state[i] = 0xFFu;
    }
    if (!s) {
        return;
    }
    for (i = 0; i < 4; i++) {
        out->rc_us[i] = (uint16_t)hid_rc_us_from_ch(s->ch[map[i]]);
    }
    for (i = 0; i < 12; i++) {
        out->rc_us[4 + i] = (uint16_t)hid_rc_us_from_ch(s->ch[4 + i]);
    }
    ch_count = s->channel_count;
    if (ch_count < 1u) {
        ch_count = 1u;
    }
    if (ch_count > HID_MAX_CHANNELS) {
        ch_count = HID_MAX_CHANNELS;
    }
    for (i = 0; i < 12; i++) {
        float v;
        if ((uint32_t)(4 + i) >= ch_count) {
            break;
        }
        v = s->ch[4 + i];
        if (!(v == v)) {
            continue;
        }
        if (v >= -1.0001f && v <= -0.9999f) {
            out->switch_state[i] = 0u;
        } else if (v >= 0.9999f && v <= 1.0001f) {
            out->switch_state[i] = 2u;
        } else if (v >= -0.0001f && v <= 0.0001f) {
            out->switch_state[i] = 1u;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Профиль активный                                                           */
/* ------------------------------------------------------------------------- */

int hid_set_profile(const hid_profile *p) {
    uint32_t cur;
    uint32_t next;
    if (!p) {
        return -(int)MT_ERR_INVALID;
    }
    if (hid__validate_profile(p) != 0) {
        return -(int)MT_ERR_CONFIG;
    }
    cur = hid_atomic_load_u32(&g_hid.prof_active);
    next = cur ^ 1u;
    g_hid.prof_slots[next] = *p;
    if (g_hid.prof_slots[next].struct_size == 0u) {
        g_hid.prof_slots[next].struct_size = (uint32_t)sizeof(hid_profile);
    }
    hid_atomic_store_u32(&g_hid.prof_active, next);
    return 0;
}

const hid_profile *hid_get_profile(void) {
    uint32_t idx;
    if (!g_hid.initialized) {
        static hid_profile def;
        static int def_ready;
        if (!def_ready) {
            hid__default_profile(&def);
            def_ready = 1;
        }
        return &def;
    }
    idx = hid_atomic_load_u32(&g_hid.prof_active) & 1u;
    return &g_hid.prof_slots[idx];
}

/* ------------------------------------------------------------------------- */
/* SPSC-очередь                                                               */
/* ------------------------------------------------------------------------- */

static void hid_queue_reset(void) {
    hid_atomic_store_u32(&g_hid.q.head, 0u);
    hid_atomic_store_u32(&g_hid.q.tail, 0u);
}

static void hid_queue_update_max(uint32_t depth) {
    if (depth > HID_QUEUE_CAP) {
        depth = HID_QUEUE_CAP;
    }
    if (depth > g_hid.queue_depth_max) {
        g_hid.queue_depth_max = depth;
    }
}

int hid__backend_push(hid_raw_sample *raw) {
    uint32_t tail;
    uint32_t head;
    uint32_t depth;

    if (!raw) {
        return -(int)MT_ERR_INVALID;
    }
    if (raw->seq == 0u) {
        raw->seq = hid_atomic_add_u64(&g_hid.prod_seq, 1u);
    }
    if (raw->device_ts_us == 0u) {
        raw->device_ts_us = hid__be_now_us();
    }
    if (raw->tick_hint == 0u) {
        raw->tick_hint = hid_atomic_load_u32(&g_hid.current_tick_hint);
    }
    hid_atomic_add_u64(&g_hid.samples_produced, 1u);

    tail = hid_atomic_load_u32(&g_hid.q.tail);
    head = hid_atomic_load_u32(&g_hid.q.head);
    if (tail - head >= HID_QUEUE_CAP) {
        hid_atomic_add_u64(&g_hid.samples_dropped, 1u);
        return -(int)MT_ERR_NOMEM;
    }
    g_hid.q.slot[tail & (HID_QUEUE_CAP - 1u)] = *raw;
    hid_atomic_store_u32(&g_hid.q.tail, tail + 1u);
    depth = (tail + 1u) - head;
    hid_queue_update_max(depth);
    return 0;
}

int hid_inject_sample(const hid_raw_sample *raw) {
    hid_raw_sample copy;
    if (!raw) {
        return -(int)MT_ERR_INVALID;
    }
    if (!g_hid.initialized) {
        return -(int)MT_ERR_INVALID;
    }
    copy = *raw;
    if (copy.axis_count > HID_MAX_AXES) {
        copy.axis_count = (uint8_t)HID_MAX_AXES;
    }
    if (copy.button_count > 32u) {
        copy.button_count = 32u;
    }
    return hid__backend_push(&copy);
}

/* ------------------------------------------------------------------------- */
/* Нормализация/профиль из raw                                                */
/* ------------------------------------------------------------------------- */

static void hid_build_axes_norm(const hid_report_layout *layout, const hid_raw_sample *r,
                                float axes_norm[HID_MAX_AXES]) {
    int i;
    for (i = 0; i < (int)HID_MAX_AXES; i++) {
        float x = 0.0f;
        if (layout && i < (int)layout->axis_count) {
            int32_t lmin = layout->axis[i].logical_min;
            int32_t lmax = layout->axis[i].logical_max;
            if (lmax > lmin) {
                int64_t num = (int64_t)r->axis_raw[i] - (int64_t)lmin;
                int64_t den = (int64_t)lmax - (int64_t)lmin;
                x = ((float)num / (float)den) * 2.0f - 1.0f;
                x = hid_clampf(x, -1.0f, 1.0f);
            }
        }
        axes_norm[i] = x;
    }
}

static void hid_sample_from_raw(const hid_profile *p, const hid_report_layout *layout,
                                const hid_raw_sample *r, float out_ch[16], uint32_t *out_switches,
                                uint8_t *out_connected) {
    float axes_norm[HID_MAX_AXES];
    mt_input_sample raw_stage;
    int c;

    hid_build_axes_norm(layout, r, axes_norm);
    memset(&raw_stage, 0, sizeof(raw_stage));
    raw_stage.seq = r->seq;
    raw_stage.device_ts_us = r->device_ts_us;
    for (c = 0; c < (int)HID_MAX_CHANNELS; c++) {
        uint8_t sa = p->src_axis[c];
        if (sa != 0xFFu && sa < HID_MAX_AXES) {
            raw_stage.ch[c] = axes_norm[sa];
        } else {
            raw_stage.ch[c] = 0.0f;
        }
    }
    raw_stage.switches = hid_eval_switches(p, axes_norm, r->buttons);
    raw_stage.connected = (r->flags & HID_RAW_FLAG_DISCONNECT) ? 0u : 1u;
    hid_apply_profile(p, &raw_stage, out_ch);
    if (out_switches) {
        *out_switches = raw_stage.switches;
    }
    if (out_connected) {
        *out_connected = raw_stage.connected;
    }
}

static const hid_report_layout *hid_effective_layout(const hid_profile *p) {
    static hid_report_layout def;
    static int def_ready;
    if (g_hid.have_layout) {
        return &g_hid.layout;
    }
    if (p && p->layout.axis_count > 0u) {
        return &p->layout;
    }
    if (!def_ready) {
        hid__default_layout(&def);
        def_ready = 1;
    }
    return &def;
}

/* ------------------------------------------------------------------------- */
/* Последний сэмпл (seqlock)                                                  */
/* ------------------------------------------------------------------------- */

static void hid_store_last(const mt_input_tick_sample *s) {
    uint32_t lock = hid_atomic_load_u32(&g_hid.last_lock);
    hid_atomic_store_u32(&g_hid.last_lock, lock + 1u);
    g_hid.last_sample = *s;
    hid_atomic_store_u32(&g_hid.last_lock, lock + 2u);
}

int hid_get_last_sample(mt_input_tick_sample *out) {
    uint32_t i;
    if (!out) {
        return -(int)MT_ERR_INVALID;
    }
    for (i = 0; i < 8u; i++) {
        uint32_t l1 = hid_atomic_load_u32(&g_hid.last_lock);
        mt_input_tick_sample copy;
        uint32_t l2;
        if (l1 & 1u) {
            continue;
        }
        copy = g_hid.last_sample;
        l2 = hid_atomic_load_u32(&g_hid.last_lock);
        if (l1 == l2) {
            *out = copy;
            return 0;
        }
    }
    *out = g_hid.last_sample;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Клавиатурный fallback (детерминированный slew-rate по тикам)               */
/* ------------------------------------------------------------------------- */

static int32_t hid_kb_norm_to_raw(float x, int32_t lmin, int32_t lmax) {
    float span;
    float v;
    int32_t r;
    if (lmax <= lmin) {
        return lmin;
    }
    x = hid_clampf(x, -1.0f, 1.0f);
    span = (float)((int64_t)lmax - (int64_t)lmin);
    v = (float)lmin + ((x + 1.0f) * 0.5f) * span;
    if (v >= 0.0f) {
        r = (int32_t)(v + 0.5f);
    } else {
        r = -(int32_t)(-v + 0.5f);
    }
    if (r < lmin) {
        r = lmin;
    }
    if (r > lmax) {
        r = lmax;
    }
    return r;
}

static void hid_keyboard_tick(mt_tick_t tick) {
    uint8_t keys[HID_KB_KEY_COUNT];
    float target[4];
    float delta;
    int changed = 0;
    int i;
    uint32_t buttons = 0u;
    const hid_report_layout *layout = hid_effective_layout(hid_get_profile());
    hid_raw_sample r;
    float axes[8];

    memset(keys, 0, sizeof(keys));
    (void)hid__be_keyboard_state(keys);
    target[0] = (keys[HID_KB_ROLL_R] ? 1.0f : 0.0f) - (keys[HID_KB_ROLL_L] ? 1.0f : 0.0f);
    target[1] = (keys[HID_KB_PITCH_FWD] ? 1.0f : 0.0f) - (keys[HID_KB_PITCH_BACK] ? 1.0f : 0.0f);
    /* T-145: безопасный fallback — без Shift газ в минимуме (-1 -> 1000 мкс),
     * а не в центре 1500 мкс (иначе отключение пульта даёт «висящий» газ). */
    target[2] = (keys[HID_KB_THR_UP] && !keys[HID_KB_THR_DOWN]) ? 1.0f : -1.0f;
    target[3] = (keys[HID_KB_YAW_R] ? 1.0f : 0.0f) - (keys[HID_KB_YAW_L] ? 1.0f : 0.0f);
    delta = 4.0f * MT_DT_S;
    if (!g_hid.kb_have) {
        for (i = 0; i < 4; i++) {
            g_hid.kb_ch[i] = (i == 2) ? -1.0f : 0.0f;
        }
        g_hid.kb_have = 1;
        changed = 1;
    }
    for (i = 0; i < 4; i++) {
        float diff = target[i] - g_hid.kb_ch[i];
        float nv;
        if (diff > delta) {
            diff = delta;
        } else if (diff < -delta) {
            diff = -delta;
        }
        nv = g_hid.kb_ch[i] + diff;
        if (nv != g_hid.kb_ch[i]) {
            changed = 1;
        }
        g_hid.kb_ch[i] = hid_clampf(nv, -1.0f, 1.0f);
    }
    for (i = 0; i < 3; i++) {
        float v = keys[HID_KB_SW1 + i] ? 1.0f : -1.0f;
        if (v != g_hid.kb_axes[4 + i]) {
            changed = 1;
        }
        g_hid.kb_axes[4 + i] = v;
        if (keys[HID_KB_SW1 + i]) {
            buttons |= 1u << (uint32_t)i;
        }
    }
    if (buttons != g_hid.kb_prev_buttons) {
        changed = 1;
    }
    g_hid.kb_prev_buttons = buttons;
    if (g_hid.kb_axes[7] != 0.0f) {
        g_hid.kb_axes[7] = 0.0f;
        changed = 1;
    }
    if (!changed) {
        return;
    }
    memset(&r, 0, sizeof(r));
    r.axis_count = layout->axis_count > 0u ? layout->axis_count : (uint8_t)HID_MAX_AXES;
    if (r.axis_count > HID_MAX_AXES) {
        r.axis_count = (uint8_t)HID_MAX_AXES;
    }
    for (i = 0; i < (int)HID_MAX_AXES; i++) {
        int32_t lmin = HID_INTERNAL_DEFAULT_LMIN;
        int32_t lmax = HID_INTERNAL_DEFAULT_LMAX;
        if (layout && i < (int)layout->axis_count) {
            lmin = layout->axis[i].logical_min;
            lmax = layout->axis[i].logical_max;
        }
        if (i < 4) {
            axes[i] = g_hid.kb_ch[i];
        } else if (i < 7) {
            axes[i] = g_hid.kb_axes[i];
        } else {
            axes[i] = 0.0f;
        }
        r.axis_raw[i] = hid_kb_norm_to_raw(axes[i], lmin, lmax);
    }
    r.buttons = buttons;
    r.button_count = 3u;
    r.flags = HID_RAW_FLAG_SYNTHETIC;
    r.tick_hint = (uint32_t)tick;
    (void)hid__backend_push(&r);
}

/* ------------------------------------------------------------------------- */
/* Реплей                                                                     */
/* ------------------------------------------------------------------------- */

static void hid_replay_failsafe(const hid_profile *p, mt_tick_t tick, mt_input_tick_sample *out) {
    memset(out, 0, sizeof(*out));
    out->tick = tick;
    out->seq = 0u;
    out->channel_count = (uint8_t)hid_clamp_ch_count(p->channel_count);
    out->flags = (uint8_t)(HID_TICK_VALID | HID_TICK_FAILSAFE | HID_TICK_DISCONNECTED);
    out->ch[2] = p->failsafe_throttle ? 0.0f : -1.0f;
}

static void hid_replay_tick(mt_tick_t tick, mt_input_tick_sample *out) {
    const hid_profile *p = hid_get_profile();
    int had_applied = 0;

    while (g_hid.replay_pos < g_hid.replay_count &&
           g_hid.replay_buf[g_hid.replay_pos].tick <= tick) {
        g_hid.replay_cur = g_hid.replay_buf[g_hid.replay_pos];
        g_hid.replay_pos++;
        g_hid.replay_has_current = 1u;
        had_applied = 1;
    }
    if (!g_hid.replay_has_current) {
        hid_replay_failsafe(p, tick, out);
        return;
    }
    memset(out, 0, sizeof(*out));
    out->tick = tick;
    out->seq = g_hid.replay_cur.seq;
    memcpy(out->ch, g_hid.replay_cur.ch, sizeof(out->ch));
    out->switches = g_hid.replay_cur.switches;
    out->channel_count = (uint8_t)hid_clamp_ch_count(p->channel_count);
    out->queue_depth = 0u;
    out->flags = HID_TICK_VALID;
    if (had_applied && g_hid.replay_cur.tick == tick) {
        out->flags |= HID_TICK_NEW;
    } else {
        out->flags |= HID_TICK_HOLD;
    }
    if (!g_hid.replay_cur.connected) {
        out->flags |= (uint8_t)(HID_TICK_FAILSAFE | HID_TICK_DISCONNECTED);
    }
}

int hid_replay_begin(mt_tick_t start_tick) {
    if (!g_hid.initialized) {
        return -(int)MT_ERR_INVALID;
    }
    g_hid.replay_mode = HID_MODE_REPLAY;
    g_hid.replay_start_tick = start_tick;
    g_hid.replay_count = 0u;
    g_hid.replay_pos = 0u;
    g_hid.replay_has_current = 0u;
    memset(&g_hid.replay_cur, 0, sizeof(g_hid.replay_cur));
    return 0;
}

int hid_replay_push(mt_tick_t tick, uint64_t seq, const float ch[HID_MAX_CHANNELS],
                    uint32_t switches, uint8_t connected) {
    hid_replay_record *rec;
    if (!g_hid.initialized || g_hid.replay_mode != HID_MODE_REPLAY || !ch) {
        return -(int)MT_ERR_INVALID;
    }
    if (g_hid.replay_count >= HID_REPLAY_CAP) {
        return -(int)MT_ERR_NOMEM;
    }
    if (g_hid.replay_count > 0u && tick <= g_hid.replay_buf[g_hid.replay_count - 1u].tick) {
        return -(int)MT_ERR_CONFIG;
    }
    rec = &g_hid.replay_buf[g_hid.replay_count];
    memset(rec, 0, sizeof(*rec));
    rec->tick = tick;
    rec->seq = seq;
    memcpy(rec->ch, ch, sizeof(rec->ch));
    rec->switches = switches;
    rec->connected = connected ? 1u : 0u;
    g_hid.replay_count++;
    return 0;
}

void hid_replay_end(void) {
    g_hid.replay_mode = HID_MODE_LIVE;
    g_hid.replay_pos = 0u;
    g_hid.replay_has_current = 0u;
}

static void hid_replay_tick_begin(mt_tick_t tick, mt_input_tick_sample *out);

/* Постановка текущего значения перед первым записанным тиком. */
static void hid_replay_tick_begin(mt_tick_t tick, mt_input_tick_sample *out) {
    if (tick < g_hid.replay_start_tick) {
        hid_replay_failsafe(hid_get_profile(), tick, out);
        return;
    }
    /* применяем только записи начиная с start_tick */
    while (g_hid.replay_pos < g_hid.replay_count &&
           g_hid.replay_buf[g_hid.replay_pos].tick < g_hid.replay_start_tick) {
        g_hid.replay_pos++;
    }
    hid_replay_tick(tick, out);
}

/* ------------------------------------------------------------------------- */
/* Тик                                                                        */
/* ------------------------------------------------------------------------- */

static void hid_failsafe_sample(const hid_profile *p, mt_tick_t tick, mt_input_tick_sample *out,
                                int hold_aux_from_hold, int is_timeout_disconnect) {
    int c;
    memset(out, 0, sizeof(*out));
    out->tick = tick;
    out->seq = 0u;
    out->channel_count = (uint8_t)hid_clamp_ch_count(p->channel_count);
    out->ch[0] = 0.0f;
    out->ch[1] = 0.0f;
    out->ch[2] = p->failsafe_throttle ? 0.0f : -1.0f;
    out->ch[3] = 0.0f;
    if (hold_aux_from_hold && p->failsafe_hold_aux && g_hid.have_sample) {
        for (c = 4; c < (int)HID_MAX_CHANNELS; c++) {
            out->ch[c] = g_hid.hold.ch[c];
        }
        out->switches = g_hid.hold.switches;
    } else {
        for (c = 4; c < (int)HID_MAX_CHANNELS; c++) {
            out->ch[c] = 0.0f;
        }
        out->switches = 0u;
    }
    out->flags = (uint8_t)(HID_TICK_VALID | HID_TICK_FAILSAFE | HID_TICK_DISCONNECTED);
    (void)is_timeout_disconnect;
}

int hid_tick_begin(mt_tick_t tick, mt_input_tick_sample *out) {
    const hid_profile *p;
    uint32_t tail;
    uint32_t head;
    uint32_t avail;
    uint32_t timeout_ticks;
    uint32_t ch_count;

    if (!out) {
        return -(int)MT_ERR_INVALID;
    }
    if (!g_hid.initialized) {
        p = hid_get_profile();
        hid_failsafe_sample(p, tick, out, 0, 0);
        hid_store_last(out);
        return 0;
    }
    p = hid_get_profile();
    ch_count = hid_clamp_ch_count(p->channel_count);
    timeout_ticks = hid_timeout_ticks_from_profile(p);
    g_hid.timeout_ticks = timeout_ticks;

    if (g_hid.replay_mode == HID_MODE_REPLAY) {
        hid_replay_tick_begin(tick, out);
        hid_store_last(out);
        g_hid.current_tick_hint = (uint32_t)tick;
        return 0;
    }

    if (g_hid.device_open && g_hid.active_backend == (uint32_t)HID_BACKEND_KEYBOARD) {
        hid_keyboard_tick(tick);
    }

    tail = hid_atomic_load_u32(&g_hid.q.tail);
    head = hid_atomic_load_u32(&g_hid.q.head);
    avail = tail - head;

    if (avail >= 1u) {
        int coalesced = 0;
        uint32_t idx = (tail - 1u) & (HID_QUEUE_CAP - 1u);
        hid_raw_sample r = g_hid.q.slot[idx];
        uint32_t depth_before = avail;

        if (avail > 1u) {
            coalesced = 1;
            hid_atomic_add_u64(&g_hid.samples_coalesced, (uint64_t)(avail - 1u));
        }
        hid_atomic_store_u32(&g_hid.q.head, tail);

        if (r.flags & HID_RAW_FLAG_DISCONNECT) {
            g_hid.device_connected = 0;
            g_hid.in_failsafe = 1;
            hid_failsafe_sample(p, tick, out, 1, 0);
            out->queue_depth = (uint8_t)(avail > 31u ? 31u : avail);
            if (coalesced) {
                /* маркер разрыва не является data-сэмплом */
            }
            hid_store_last(out);
            g_hid.current_tick_hint = (uint32_t)tick;
            return 0;
        }

        if (g_hid.have_seq && r.seq > g_hid.last_seq + 1u) {
            hid_atomic_add_u64(&g_hid.seq_gaps, r.seq - g_hid.last_seq - 1u);
        }
        g_hid.last_seq = r.seq;
        g_hid.have_seq = 1;

        memset(out, 0, sizeof(*out));
        out->tick = tick;
        out->seq = (r.flags & HID_RAW_FLAG_SYNTHETIC) ? 0u : r.seq;
        out->channel_count = (uint8_t)ch_count;
        out->queue_depth = (uint8_t)(depth_before > 31u ? 31u : depth_before);
        hid_sample_from_raw(p, hid_effective_layout(p), &r, out->ch, &out->switches, NULL);
        out->flags = (uint8_t)(HID_TICK_VALID | HID_TICK_NEW);
        if (coalesced) {
            out->flags |= HID_TICK_COALESCED;
        }
        g_hid.hold = *out;
        g_hid.have_sample = 1;
        g_hid.last_new_tick = tick;
        g_hid.in_failsafe = 0;
        g_hid.device_connected = 1;
        hid_atomic_add_u64(&g_hid.samples_consumed, 1u);

        {
            uint32_t lat = 0u;
            mt_tick_t hint = (mt_tick_t)r.tick_hint;
            if (tick >= hint) {
                mt_tick_t d = tick - hint;
                lat = (d > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)d;
            }
            hid_hist_add(g_hid.hist_ticks, &g_hid.hist_ticks_total, &g_hid.latency_max, lat);
        }
        if (g_hid.wallclock_enabled && r.device_ts_us != 0u) {
            uint64_t now = hid__be_now_us();
            if (now >= r.device_ts_us) {
                uint64_t w = now - r.device_ts_us;
                uint32_t w32 = (w > 0xFFFFFFFFu) ? 0xFFFFFFFFu : (uint32_t)w;
                hid_hist_add(g_hid.hist_wall, &g_hid.hist_wall_total, &g_hid.wall_max, w32);
            }
        }
        if (g_hid.have_rate_tick && tick > g_hid.last_rate_tick) {
            float inst = (float)MT_TICK_HZ / (float)(tick - g_hid.last_rate_tick);
            if (g_hid.sample_rate_ema == 0.0f) {
                g_hid.sample_rate_ema = inst;
            } else {
                g_hid.sample_rate_ema += (inst - g_hid.sample_rate_ema) * 0.1f;
            }
        }
        g_hid.last_rate_tick = tick;
        g_hid.have_rate_tick = 1;
    } else {
        if (g_hid.have_sample && g_hid.device_connected && !g_hid.in_failsafe &&
            (tick - g_hid.last_new_tick) <= (mt_tick_t)timeout_ticks) {
            uint32_t sw = g_hid.hold.switches;
            *out = g_hid.hold;
            out->tick = tick;
            out->flags = (uint8_t)(HID_TICK_VALID | HID_TICK_HOLD);
            out->queue_depth = 0u;
            out->switches = sw;
            hid_atomic_add_u64(&g_hid.samples_held, 1u);
        } else {
            hid_failsafe_sample(p, tick, out, 1, 1);
            out->queue_depth = 0u;
            if (!g_hid.in_failsafe) {
                g_hid.in_failsafe = 1;
                hid_atomic_add_u64(&g_hid.timeouts, 1u);
            }
        }
    }
    hid_store_last(out);
    g_hid.current_tick_hint = (uint32_t)tick;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Drain-функции без тиков                                                    */
/* ------------------------------------------------------------------------- */

int hid_poll(mt_input_sample *out, int cap) {
    const hid_profile *p;
    const hid_report_layout *layout;
    int n = 0;
    if (!out || cap < 0) {
        return -(int)MT_ERR_INVALID;
    }
    if (cap == 0) {
        return 0;
    }
    if (!g_hid.initialized) {
        return -(int)MT_ERR_INVALID;
    }
    p = hid_get_profile();
    layout = hid_effective_layout(p);
    while (n < cap) {
        uint32_t tail = hid_atomic_load_u32(&g_hid.q.tail);
        uint32_t head = hid_atomic_load_u32(&g_hid.q.head);
        hid_raw_sample r;
        if (tail == head) {
            break;
        }
        r = g_hid.q.slot[head & (HID_QUEUE_CAP - 1u)];
        hid_atomic_store_u32(&g_hid.q.head, head + 1u);
        if (r.flags & HID_RAW_FLAG_DISCONNECT) {
            continue;
        }
        memset(&out[n], 0, sizeof(out[n]));
        out[n].seq = r.seq;
        out[n].device_ts_us = r.device_ts_us;
        hid_sample_from_raw(p, layout, &r, out[n].ch, &out[n].switches, &out[n].connected);
        n++;
    }
    return n;
}

int hid_poll_raw(hid_raw_sample *out, int cap) {
    int n = 0;
    if (!out || cap < 0) {
        return -(int)MT_ERR_INVALID;
    }
    if (cap == 0) {
        return 0;
    }
    if (!g_hid.initialized) {
        return -(int)MT_ERR_INVALID;
    }
    while (n < cap) {
        uint32_t tail = hid_atomic_load_u32(&g_hid.q.tail);
        uint32_t head = hid_atomic_load_u32(&g_hid.q.head);
        hid_raw_sample r;
        if (tail == head) {
            break;
        }
        r = g_hid.q.slot[head & (HID_QUEUE_CAP - 1u)];
        hid_atomic_store_u32(&g_hid.q.head, head + 1u);
        if (r.flags & HID_RAW_FLAG_DISCONNECT) {
            continue;
        }
        out[n++] = r;
    }
    return n;
}

/* ------------------------------------------------------------------------- */
/* Калибровка                                                                 */
/* ------------------------------------------------------------------------- */

void hid_calibration_begin(hid_calibration *c) {
    if (!c) {
        return;
    }
    memset(c, 0, sizeof(*c));
}

void hid_calibration_update(hid_calibration *c, const hid_raw_sample *r) {
    int i;
    int count;
    if (!c || !r) {
        return;
    }
    if (r->flags & HID_RAW_FLAG_DISCONNECT) {
        return;
    }
    count = (int)r->axis_count;
    if (count > (int)HID_MAX_AXES) {
        count = (int)HID_MAX_AXES;
    }
    if (c->samples == 0u) {
        c->axis_count = (uint8_t)count;
        for (i = 0; i < count; i++) {
            c->min[i] = r->axis_raw[i];
            c->max[i] = r->axis_raw[i];
        }
    } else {
        if (count > (int)c->axis_count) {
            count = (int)c->axis_count;
        }
        for (i = 0; i < count; i++) {
            if (r->axis_raw[i] < c->min[i]) {
                c->min[i] = r->axis_raw[i];
            }
            if (r->axis_raw[i] > c->max[i]) {
                c->max[i] = r->axis_raw[i];
            }
        }
    }
    c->samples++;
}

void hid_calibration_capture_center(hid_calibration *c, const hid_raw_sample *r) {
    int i;
    int count;
    if (!c || !r) {
        return;
    }
    if (r->flags & HID_RAW_FLAG_DISCONNECT) {
        return;
    }
    count = (int)r->axis_count;
    if (count > (int)HID_MAX_AXES) {
        count = (int)HID_MAX_AXES;
    }
    if (c->axis_count == 0u) {
        c->axis_count = (uint8_t)count;
    }
    if (count > (int)c->axis_count) {
        count = (int)c->axis_count;
    }
    for (i = 0; i < count; i++) {
        c->center[i] = r->axis_raw[i];
    }
    c->has_center = 1u;
}

static float hid_norm_raw_axis(int32_t raw, int32_t lmin, int32_t lmax) {
    float x;
    int64_t den = (int64_t)lmax - (int64_t)lmin;
    if (den <= 0) {
        return 0.0f;
    }
    x = ((float)((int64_t)raw - (int64_t)lmin) / (float)den) * 2.0f - 1.0f;
    return hid_clampf(x, -1.0f, 1.0f);
}

int hid_calibration_finish(const hid_calibration *c, const hid_report_layout *layout,
                           hid_profile *p) {
    int cidx;
    int used = 0;
    if (!c || !layout || !p) {
        return -(int)MT_ERR_INVALID;
    }
    if (c->samples == 0u || !c->has_center || c->axis_count == 0u) {
        return -(int)MT_ERR_CONFIG;
    }
    if (layout->axis_count == 0u || layout->axis_count > HID_MAX_AXES) {
        return -(int)MT_ERR_CONFIG;
    }
    for (cidx = 0; cidx < (int)HID_MAX_CHANNELS; cidx++) {
        int axis = p->src_axis[cidx];
        const hid_axis_field *a;
        int primary = (cidx < 4) ? 1 : 0;
        if (axis == 0xFF) {
            continue;
        }
        if (axis < 0 || axis >= (int)HID_MAX_AXES) {
            if (primary)
                return -(int)MT_ERR_CONFIG;
            continue;
        }
        if (axis >= (int)layout->axis_count || axis >= (int)c->axis_count) {
            if (primary)
                return -(int)MT_ERR_CONFIG;
            continue;
        }
        a = &layout->axis[axis];
        if (a->logical_max <= a->logical_min) {
            if (primary)
                return -(int)MT_ERR_CONFIG;
            continue;
        }
        /* T-099: вспомогательные оси (свитчи/неиспользуемые каналы) могут быть
         * статичны во время калибровки стиков — пропускаем их, не ломая finish. */
        if (c->max[axis] <= c->min[axis]) {
            if (primary)
                return -(int)MT_ERR_CONFIG;
            continue;
        }
        if (c->center[axis] < c->min[axis] || c->center[axis] > c->max[axis]) {
            if (primary)
                return -(int)MT_ERR_CONFIG;
            continue;
        }
        p->min[cidx] = hid_norm_raw_axis(c->min[axis], a->logical_min, a->logical_max);
        p->max[cidx] = hid_norm_raw_axis(c->max[axis], a->logical_min, a->logical_max);
        p->center[cidx] = hid_norm_raw_axis(c->center[axis], a->logical_min, a->logical_max);
        used++;
    }
    if (used == 0) {
        return -(int)MT_ERR_CONFIG;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Жизненный цикл и устройство                                                */
/* ------------------------------------------------------------------------- */

int hid_init(void) {
    int rc;
    if (g_hid.initialized) {
        return 0;
    }
    memset(&g_hid, 0, sizeof(g_hid));
    hid__default_profile(&g_hid.prof_slots[0]);
    hid__default_profile(&g_hid.prof_slots[1]);
    g_hid.prof_active = 0u;
    g_hid.in_failsafe = 1;
    g_hid.active_backend = (uint32_t)HID_BACKEND_AUTO;
    rc = hid__be_init();
    if (rc < 0) {
        return rc;
    }
    g_hid.initialized = 1;
    return 0;
}

void hid_shutdown(void) {
    if (!g_hid.initialized) {
        return;
    }
    if (g_hid.device_open) {
        (void)hid_close();
    }
    hid__be_shutdown();
    g_hid.initialized = 0;
    g_hid.device_open = 0;
    g_hid.device_connected = 0;
    g_hid.have_sample = 0;
    g_hid.in_failsafe = 1;
    hid_queue_reset();
}

static void hid_active_first_reorder(void) {
    int i;
    if (!g_hid.device_open) {
        return;
    }
    if (g_hid.active_backend == (uint32_t)HID_BACKEND_KEYBOARD) {
        return;
    }
    if (g_hid.open_info.path[0] == '\0') {
        return;
    }
    for (i = 0; i < g_hid.device_count; i++) {
        if (strcmp(g_hid.devices[i].path, g_hid.open_info.path) == 0) {
            if (i != 0) {
                hid_device_info tmp = g_hid.devices[0];
                g_hid.devices[0] = g_hid.devices[i];
                g_hid.devices[i] = tmp;
            }
            break;
        }
    }
}

static int hid_refresh_devices(void) {
    int total;
    if (g_hid.hp_debug_override) {
        g_hid.enumerated = 1;
        hid_active_first_reorder();
        return g_hid.device_count;
    }
    memset(g_hid.devices, 0, sizeof(g_hid.devices));
    total = hid__be_enumerate(g_hid.devices, HID_INTERNAL_MAX_DEVICES);
    if (total < 0) {
        g_hid.device_count = 0;
        g_hid.enumerated = 1;
        return total;
    }
    if (total > HID_INTERNAL_MAX_DEVICES) {
        total = HID_INTERNAL_MAX_DEVICES;
    }
    g_hid.device_count = total;
    g_hid.enumerated = 1;
    hid_active_first_reorder();
    return total;
}

int hid_enumerate(hid_device_info *out, int cap) {
    int total;
    int copied;
    int i;
    if (!g_hid.initialized) {
        return -(int)MT_ERR_INVALID;
    }
    if (cap < 0 || (out == NULL && cap > 0)) {
        return -(int)MT_ERR_INVALID;
    }
    total = hid_refresh_devices();
    if (total < 0) {
        return total;
    }
    if (out) {
        copied = total < cap ? total : cap;
        for (i = 0; i < copied; i++) {
            out[i] = g_hid.devices[i];
        }
    } else {
        copied = 0;
    }
    return out ? copied : total;
}

static int hid_device_matches(const hid_device_info *d, const hid_device_config *cfg,
                              const hid_profile *p, hid_backend req) {
    uint16_t vid;
    uint16_t pid;
    if (req != HID_BACKEND_AUTO && (hid_backend)d->backend != req) {
        return 0;
    }
    if (cfg->path[0] != '\0') {
        return strcmp(d->path, cfg->path) == 0;
    }
    vid = cfg->vendor_id ? cfg->vendor_id : p->vendor_id;
    pid = cfg->product_id ? cfg->product_id : p->product_id;
    if (vid != 0u && d->vendor_id != vid) {
        return 0;
    }
    if (pid != 0u && d->product_id != pid) {
        return 0;
    }
    if (p->usage_page != 0u && d->usage_page != 0u && d->usage_page != p->usage_page) {
        return 0;
    }
    if (p->usage != 0u && d->usage != 0u && d->usage != p->usage) {
        return 0;
    }
    return 1;
}

static void hid_fill_virtual_info(hid_device_info *info, hid_backend b) {
    memset(info, 0, sizeof(*info));
    memcpy(info->path, "virtual://replay", 17);
    memcpy(info->serial, "MT-REPLAY-0001", 15);
    memcpy(info->product, "Virtual HID source", 19);
    info->vendor_id = 0x1209u;
    info->product_id = 0x4F54u;
    info->usage_page = 1u;
    info->usage = 5u;
    info->release_number = 0x0100u;
    info->interface_number = 0u;
    info->bus = 3u;
    info->backend = (uint8_t)b;
    info->is_gamepad = 1u;
    info->report_len = 19u;
    info->poll_hz_max = 1000u;
}

static void hid_apply_open_cfg(const hid_profile *p, const hid_device_config *cfg,
                               hid_device_config *out) {
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(hid_device_config);
    if (cfg) {
        *out = *cfg;
        if (out->struct_size == 0u) {
            out->struct_size = (uint32_t)sizeof(hid_device_config);
        }
    }
    if (!cfg) {
        out->vendor_id = p->vendor_id;
        out->product_id = p->product_id;
        out->report_id = p->report_id;
        out->report_size = p->report_size;
        out->poll_hz = p->poll_hz ? p->poll_hz : HID_DEFAULT_POLL_HZ;
        out->channels = p->channel_count;
        out->backend = HID_BACKEND_AUTO;
        out->flags = 0u;
        out->read_timeout_ms = 0u;
    } else {
        if (out->vendor_id == 0u) {
            out->vendor_id = p->vendor_id;
        }
        if (out->product_id == 0u) {
            out->product_id = p->product_id;
        }
    }
    if (out->poll_hz == 0u) {
        out->poll_hz = HID_DEFAULT_POLL_HZ;
    }
    if (out->read_timeout_ms == 0u) {
        out->read_timeout_ms = 1u;
    }
    if (out->read_timeout_ms > 10u) {
        out->read_timeout_ms = 10u;
    }
    if (out->channels == 0u) {
        out->channels = 16u;
    }
    if (out->channels > 16u) {
        out->channels = 16u;
    }
}

static void hid_hotplug_remember_pref_key(void);

static int hid_open_impl(mt_id_t device_id, const hid_device_config *cfg, int internal) {
    const hid_profile *p;
    hid_device_config eff;
    hid_device_info info;
    int have_info = 0;
    hid_backend req;
    hid_backend backend = HID_BACKEND_AUTO;
    hid_report_layout layout;
    int have_layout = 0;
    memset(&layout, 0, sizeof(layout));
    uint32_t report_id;
    uint32_t report_size;
    uint64_t desc_hash = 0u;
    int desc_hash_valid = 0;
    int rc;
    int i;

    if (!g_hid.initialized) {
        return -(int)MT_ERR_INVALID;
    }
    p = hid_get_profile();
    hid_apply_open_cfg(p, cfg, &eff);
    req = eff.backend;
    memset(&info, 0, sizeof(info));

    if (g_hid.device_open) {
        (void)hid_close();
    }

    if (req != HID_BACKEND_AUTO && hid__be_supported(req) == 0) {
        hid__backend_event(HID_EVT_OPEN_FAILED);
        return -(int)MT_ERR_CONFIG;
    }

    if (req == HID_BACKEND_KEYBOARD) {
        backend = HID_BACKEND_KEYBOARD;
        hid_fill_virtual_info(&info, HID_BACKEND_KEYBOARD);
        memcpy(info.path, "virtual://keyboard", 19);
        have_info = 1;
    } else if (req == HID_BACKEND_REPLAY) {
        backend = HID_BACKEND_REPLAY;
        have_info = 0;
        if (device_id != HID_DEVICE_ANY && device_id < (mt_id_t)HID_INTERNAL_MAX_DEVICES) {
            /* снимок последнего enumerate хранится в бэкенде; для replay достаточно
             * синтетического описания */
        }
        hid_fill_virtual_info(&info, HID_BACKEND_REPLAY);
        have_info = 1;
    } else if (req == HID_BACKEND_AUTO) {
        int found = 0;
        if (!g_hid.enumerated) {
            (void)hid_refresh_devices();
        }
        if (device_id != HID_DEVICE_ANY) {
            if (device_id < (mt_id_t)g_hid.device_count) {
                info = g_hid.devices[device_id];
                have_info = 1;
                found = 1;
                backend = (hid_backend)info.backend;
                if (backend == HID_BACKEND_AUTO) {
                    backend = HID_BACKEND_HIDAPI;
                }
            }
        } else if (g_hid.hp_manual_keyboard && (eff.flags & HID_OPEN_KEYBOARD_FALLBACK) != 0u &&
                   hid__be_supported(HID_BACKEND_KEYBOARD)) {
            /* T-101: пользователь явно выбрал клавиатуру в настройках. */
            backend = HID_BACKEND_KEYBOARD;
            hid_fill_virtual_info(&info, HID_BACKEND_KEYBOARD);
            memcpy(info.path, "virtual://keyboard", 19);
            have_info = 1;
            found = 1;
        } else if (g_hid.hp_pref_path[0] != '\0') {
            /* T-101: предпочитаемое (сохранённое) устройство, если присутствует. */
            for (i = 0; i < g_hid.device_count; i++) {
                hid_backend b = (hid_backend)g_hid.devices[i].backend;
                if (!hid__be_supported(b)) {
                    continue;
                }
                if (strcmp(g_hid.devices[i].path, g_hid.hp_pref_path) == 0) {
                    info = g_hid.devices[i];
                    have_info = 1;
                    backend = b;
                    found = 1;
                    break;
                }
            }
        }
        if (!found) {
            for (i = 0; i < g_hid.device_count; i++) {
                hid_backend b = (hid_backend)g_hid.devices[i].backend;
                if (!hid__be_supported(b)) {
                    continue;
                }
                if (hid_device_matches(&g_hid.devices[i], &eff, p, HID_BACKEND_AUTO)) {
                    info = g_hid.devices[i];
                    have_info = 1;
                    backend = b;
                    found = 1;
                    break;
                }
            }
        }
        if (!found) {
            int any_real = hid__be_supported(HID_BACKEND_HIDAPI) ||
                           hid__be_supported(HID_BACKEND_SDL_JOYSTICK) ||
                           hid__be_supported(HID_BACKEND_WEBHID) ||
                           hid__be_supported(HID_BACKEND_GAMEPAD);
            if (!any_real && hid__be_supported(HID_BACKEND_REPLAY)) {
                backend = HID_BACKEND_REPLAY;
                hid_fill_virtual_info(&info, HID_BACKEND_REPLAY);
                have_info = 1;
                found = 1;
            } else if (eff.flags & HID_OPEN_KEYBOARD_FALLBACK) {
                backend = HID_BACKEND_KEYBOARD;
                hid_fill_virtual_info(&info, HID_BACKEND_KEYBOARD);
                memcpy(info.path, "virtual://keyboard", 19);
                have_info = 1;
                found = 1;
            }
        }
        if (!found) {
            hid__backend_event(HID_EVT_OPEN_FAILED);
            return -(int)MT_ERR_CONFIG;
        }
    } else {
        if (!g_hid.enumerated) {
            (void)hid_refresh_devices();
        }
        if (device_id != HID_DEVICE_ANY) {
            if (device_id >= (mt_id_t)g_hid.device_count) {
                hid__backend_event(HID_EVT_OPEN_FAILED);
                return -(int)MT_ERR_INVALID;
            }
            info = g_hid.devices[device_id];
            if ((hid_backend)info.backend != req) {
                hid__backend_event(HID_EVT_OPEN_FAILED);
                return -(int)MT_ERR_CONFIG;
            }
            have_info = 1;
            backend = req;
        } else {
            for (i = 0; i < g_hid.device_count; i++) {
                if ((hid_backend)g_hid.devices[i].backend != req) {
                    continue;
                }
                if (hid_device_matches(&g_hid.devices[i], &eff, p, req)) {
                    info = g_hid.devices[i];
                    have_info = 1;
                    backend = req;
                    break;
                }
            }
            if (!have_info && (eff.flags & HID_OPEN_KEYBOARD_FALLBACK) &&
                req == HID_BACKEND_HIDAPI) {
                backend = HID_BACKEND_KEYBOARD;
                hid_fill_virtual_info(&info, HID_BACKEND_KEYBOARD);
                memcpy(info.path, "virtual://keyboard", 19);
                have_info = 1;
            }
            if (!have_info) {
                hid__backend_event(HID_EVT_OPEN_FAILED);
                return -(int)MT_ERR_CONFIG;
            }
        }
    }

    rc = hid__be_open(&eff, have_info ? &info : NULL, backend);
    if (rc < 0) {
        hid__backend_event(HID_EVT_OPEN_FAILED);
        return rc;
    }

    /* Раскладка: для HIDAPI приоритет — реальный descriptor устройства (EdgeTX
     * Classic/Advanced и др. пульты), затем profile.layout override; для остальных
     * бэкендов — profile.layout override или EdgeTX Classic по умолчанию. */
    if (backend == HID_BACKEND_HIDAPI) {
        uint8_t desc[4096];
        int dlen = hid__be_get_report_descriptor(desc, (int)sizeof(desc));
        hid_report_layout parsed;
        if (dlen > 0) {
            /* T-144: hash реального HID report descriptor для fallback-ключа. */
            uint64_t h = 1469598103934665603ull;
            int di;
            for (di = 0; di < dlen; di++) {
                h ^= (uint64_t)desc[di];
                h *= 1099511628211ull;
            }
            desc_hash = h;
            desc_hash_valid = 1;
        }
        if (dlen > 0 && hid__parse_report_descriptor(desc, (size_t)dlen, &parsed) == 0 &&
            parsed.axis_count > 0u) {
            layout = parsed;
            have_layout = 1;
        }
    }
    if (!have_layout && p->layout.axis_count > 0u) {
        layout = p->layout;
        have_layout = 1;
    }
    if (!have_layout && backend != HID_BACKEND_HIDAPI) {
        hid__default_layout(&layout);
        have_layout = 1;
    }
    if (!have_layout) {
        hid__be_close();
        hid__backend_event(HID_EVT_OPEN_FAILED);
        return -(int)MT_ERR_CONFIG;
    }

    report_id = eff.report_id != 0u ? eff.report_id : (uint32_t)layout.report_id;
    if (layout.axis_count > 0u && layout.report_id != 0u && eff.report_id == 0u) {
        report_id = layout.report_id;
    }
    report_size = eff.report_size != 0u ? eff.report_size : (uint32_t)p->report_size;

    rc = hid__be_start(&layout, (uint8_t)(report_id & 0xFFu), (uint8_t)(report_size & 0xFFu),
                       eff.poll_hz);
    if (rc < 0) {
        hid__be_close();
        hid__backend_event(HID_EVT_OPEN_FAILED);
        return rc;
    }

    hid_queue_reset();
    g_hid.device_open = 1;
    g_hid.device_connected = 1;
    g_hid.open_cfg = eff;
    g_hid.open_info = info;
    g_hid.layout = layout;
    g_hid.have_layout = 1;
    g_hid.open_flags = eff.flags;
    g_hid.wallclock_enabled = (eff.flags & HID_OPEN_STATS_WALLCLOCK) ? 1 : 0;
    g_hid.active_backend = (uint32_t)backend;
    g_hid.open_desc_hash = desc_hash;
    g_hid.open_desc_valid = desc_hash_valid;
    if (desc_hash_valid) {
        int ci;
        int found = 0;
        for (ci = 0; ci < g_hid.desc_cache_count; ci++) {
            if (strcmp(g_hid.desc_cache[ci].path, info.path) == 0) {
                g_hid.desc_cache[ci].hash = desc_hash;
                found = 1;
                break;
            }
        }
        if (!found && g_hid.desc_cache_count <
                          (int)(sizeof(g_hid.desc_cache) / sizeof(g_hid.desc_cache[0]))) {
            {
                size_t plen = strlen(info.path);
                if (plen >= sizeof(g_hid.desc_cache[g_hid.desc_cache_count].path))
                    plen = sizeof(g_hid.desc_cache[g_hid.desc_cache_count].path) - 1u;
                memcpy(g_hid.desc_cache[g_hid.desc_cache_count].path, info.path, plen);
                g_hid.desc_cache[g_hid.desc_cache_count].path[plen] = '\0';
            }
            g_hid.desc_cache[g_hid.desc_cache_count].hash = desc_hash;
            g_hid.desc_cache_count++;
        }
    }
    g_hid.in_failsafe = 1;
    g_hid.have_sample = 0;
    g_hid.have_seq = 0;
    g_hid.last_seq = 0;
    g_hid.kb_have = 0;
    memset(g_hid.kb_ch, 0, sizeof(g_hid.kb_ch));
    memset(g_hid.kb_axes, 0, sizeof(g_hid.kb_axes));
    g_hid.kb_prev_buttons = 0u;
    if (!internal && (eff.flags & HID_OPEN_AUTO_RECONNECT) != 0u) {
        /* T-101: конфиг для автопереоткрытия/переключения при hot-plug. */
        g_hid.hp_cfg = eff;
        g_hid.hp_cfg.struct_size = (uint32_t)sizeof(hid_device_config);
        g_hid.hp_cfg.backend = HID_BACKEND_AUTO;
        g_hid.hp_enabled = 1;
    }
    hid_active_first_reorder();
    if (!internal) {
        hid_hotplug_remember_pref_key();
    }
    hid__backend_event(HID_EVT_ATTACHED);
    return 0;
}

int hid_open(mt_id_t device_id, const hid_device_config *cfg) {
    return hid_open_impl(device_id, cfg, 0);
}

int hid_close(void) {
    if (!g_hid.initialized || !g_hid.device_open) {
        return -(int)MT_ERR_INVALID;
    }
    hid__be_stop();
    hid__be_close();
    g_hid.device_open = 0;
    g_hid.device_connected = 0;
    g_hid.in_failsafe = 1;
    hid__backend_event(HID_EVT_DETACHED);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* T-101: hot-plug и выбор устройства                                         */
/* ------------------------------------------------------------------------- */

static void hid_hp_copy(char *dst, size_t cap, const char *src) {
    size_t n;
    if (!dst || cap == 0u) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    n = strlen(src);
    if (n >= cap) {
        n = cap - 1u;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static uint64_t hid_hp_hash_bytes(uint64_t h, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    size_t i;
    for (i = 0u; i < len; i++) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ull;
    }
    return h;
}

/* T-145: стабильная подпись устройства в кэше hot-plug (path + serial + VID:PID +
 * usage/backend/product). Позволяет отличить замену устройства на том же порту
 * (одинаковый path, другой serial/VID:PID) от неизменного списка. */
static uint64_t hid_hp_identity(const hid_device_info *d) {
    uint64_t h = 1469598103934665603ull;
    if (!d) {
        return 0u;
    }
    h = hid_hp_hash_bytes(h, d->path, strlen(d->path) + 1u);
    h = hid_hp_hash_bytes(h, d->serial, strlen(d->serial) + 1u);
    h = hid_hp_hash_bytes(h, d->product, strlen(d->product) + 1u);
    h = hid_hp_hash_bytes(h, &d->vendor_id, sizeof(d->vendor_id));
    h = hid_hp_hash_bytes(h, &d->product_id, sizeof(d->product_id));
    h = hid_hp_hash_bytes(h, &d->usage_page, sizeof(d->usage_page));
    h = hid_hp_hash_bytes(h, &d->usage, sizeof(d->usage));
    h = hid_hp_hash_bytes(h, &d->backend, sizeof(d->backend));
    h = hid_hp_hash_bytes(h, &d->release_number, sizeof(d->release_number));
    h = hid_hp_hash_bytes(h, &d->interface_number, sizeof(d->interface_number));
    return h;
}

static int hid_hotplug_same_dev(const hid_device_info *a, const hid_device_info *b) {
    if (!a || !b) {
        return 0;
    }
    if (strcmp(a->path, b->path) != 0) {
        return 0;
    }
    if (strcmp(a->serial, b->serial) != 0) {
        return 0;
    }
    if (strcmp(a->product, b->product) != 0) {
        return 0;
    }
    if (a->vendor_id != b->vendor_id || a->product_id != b->product_id ||
        a->usage_page != b->usage_page || a->usage != b->usage || a->backend != b->backend) {
        return 0;
    }
    return 1;
}

static int hid_hotplug_find_path(const char *path) {
    int i;
    if (!path || path[0] == '\0') {
        return -1;
    }
    for (i = 0; i < g_hid.device_count; i++) {
        if (strcmp(g_hid.devices[i].path, path) == 0) {
            return i;
        }
    }
    return -1;
}

/* T-145: индекс активного устройства (совпадение path И идентичности, а не только
 * path — замена устройства на том же USB-порту считается новым устройством). */
static int hid_hotplug_active_index(void) {
    int i;
    if (!g_hid.device_open || g_hid.active_backend == (uint32_t)HID_BACKEND_KEYBOARD) {
        return -1;
    }
    if (g_hid.open_info.path[0] == '\0') {
        return -1;
    }
    for (i = 0; i < g_hid.device_count; i++) {
        if (hid_hotplug_same_dev(&g_hid.devices[i], &g_hid.open_info)) {
            return i;
        }
    }
    return -1;
}

/* T-145: предпочитаемое устройство по path, а если путь сменился (другой USB-порт) —
 * по стабильному ключу T-144 (serial/descriptor). */
static int hid_hotplug_pref_index(void) {
    int i;
    int idx;
    if (g_hid.hp_pref_path[0] != '\0') {
        idx = hid_hotplug_find_path(g_hid.hp_pref_path);
        if (idx >= 0) {
            return idx;
        }
    }
    if (g_hid.hp_pref_key[0] != '\0') {
        for (i = 0; i < g_hid.device_count; i++) {
            hid_device_key_info ki;
            hid_backend b = (hid_backend)g_hid.devices[i].backend;
            if (!hid__be_supported(b)) {
                continue;
            }
            if (hid__hotplug_device_key(i, &ki) == 0 && strcmp(ki.key, g_hid.hp_pref_key) == 0) {
                return i;
            }
        }
    }
    return -1;
}

/* T-145: запомнить ключ активного устройства, если оно предпочитаемое (для
 * восстановления выбора при переподключении на другом порту). */
static void hid_hotplug_remember_pref_key(void) {
    hid_device_key_info ki;
    if (!g_hid.device_open || g_hid.active_backend == (uint32_t)HID_BACKEND_KEYBOARD) {
        return;
    }
    if (g_hid.open_info.path[0] == '\0') {
        return;
    }
    if (g_hid.hp_pref_path[0] == '\0' ||
        strcmp(g_hid.open_info.path, g_hid.hp_pref_path) != 0) {
        return;
    }
    if (hid__device_key_active(&ki) == 0) {
        hid_hp_copy(g_hid.hp_pref_key, sizeof(g_hid.hp_pref_key), ki.key);
    }
}

static int hid_hotplug_open_index(int idx) {
    hid_device_config cfg;
    if (idx < 0 || idx >= g_hid.device_count) {
        return -(int)MT_ERR_INVALID;
    }
    cfg = (g_hid.hp_cfg.struct_size != 0u) ? g_hid.hp_cfg : g_hid.open_cfg;
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.path[0] = '\0';
    cfg.backend = HID_BACKEND_AUTO;
    return hid_open_impl((mt_id_t)idx, &cfg, 1);
}

static int hid_hotplug_open_keyboard(void) {
    hid_device_config cfg;
    if (!hid__be_supported(HID_BACKEND_KEYBOARD)) {
        return -(int)MT_ERR_CONFIG;
    }
    cfg = (g_hid.hp_cfg.struct_size != 0u) ? g_hid.hp_cfg : g_hid.open_cfg;
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.path[0] = '\0';
    cfg.backend = HID_BACKEND_KEYBOARD;
    return hid_open_impl(HID_DEVICE_ANY, &cfg, 1);
}

static int hid_hotplug_pick_index(void) {
    const hid_profile *p = hid_get_profile();
    hid_device_config mcfg;
    int i;
    i = hid_hotplug_pref_index();
    if (i >= 0) {
        return i;
    }
    memset(&mcfg, 0, sizeof(mcfg));
    mcfg.struct_size = (uint32_t)sizeof(mcfg);
    mcfg.vendor_id = g_hid.hp_cfg.vendor_id;
    mcfg.product_id = g_hid.hp_cfg.product_id;
    mcfg.backend = HID_BACKEND_AUTO;
    for (i = 0; i < g_hid.device_count; i++) {
        hid_backend b = (hid_backend)g_hid.devices[i].backend;
        if (!hid__be_supported(b)) {
            continue;
        }
        if (hid_device_matches(&g_hid.devices[i], &mcfg, p, HID_BACKEND_AUTO)) {
            return i;
        }
    }
    for (i = 0; i < g_hid.device_count; i++) {
        hid_backend b = (hid_backend)g_hid.devices[i].backend;
        if (!hid__be_supported(b)) {
            continue;
        }
        if (g_hid.devices[i].usage_page == 1u &&
            (g_hid.devices[i].usage == 4u || g_hid.devices[i].usage == 5u)) {
            return i;
        }
    }
    for (i = 0; i < g_hid.device_count; i++) {
        hid_backend b = (hid_backend)g_hid.devices[i].backend;
        if (hid__be_supported(b)) {
            return i;
        }
    }
    return -1;
}

static void hid_hotplug_reconcile(uint32_t *events) {
    int active_kb;
    int active_real;
    int active_exists = 0;
    int active_idx = -1;
    int pref_idx;
    int idx;

    if (!g_hid.hp_enabled) {
        return;
    }
    active_kb = g_hid.device_open && g_hid.active_backend == (uint32_t)HID_BACKEND_KEYBOARD;
    active_real = g_hid.device_open && !active_kb;
    if (active_real) {
        if (g_hid.open_info.path[0] == '\0') {
            active_exists = 1;
        } else {
            active_idx = hid_hotplug_active_index();
            active_exists = (active_idx >= 0) ? 1 : 0;
        }
        if (active_exists) {
            hid_hotplug_remember_pref_key();
        }
    }

    if (g_hid.hp_manual_keyboard) {
        if (!active_kb) {
            if (hid_hotplug_open_keyboard() == 0) {
                *events |= HID_HOTPLUG_EVT_SWITCHED | HID_HOTPLUG_EVT_KEYBOARD_FALLBACK;
            } else {
                *events |= HID_HOTPLUG_EVT_OPEN_FAILED;
            }
        }
        return;
    }

    if (active_real && active_exists) {
        pref_idx = hid_hotplug_pref_index();
        if (pref_idx >= 0 && pref_idx != active_idx) {
            if (hid_hotplug_open_index(pref_idx) == 0) {
                *events |= HID_HOTPLUG_EVT_SWITCHED;
                hid_hotplug_remember_pref_key();
                if (g_hid.hp_pref_key[0] != '\0') {
                    hid_hp_copy(g_hid.hp_pref_path, sizeof(g_hid.hp_pref_path),
                                g_hid.open_info.path);
                }
            } else {
                *events |= HID_HOTPLUG_EVT_OPEN_FAILED;
            }
        } else if (pref_idx >= 0 && pref_idx == active_idx) {
            if (g_hid.hp_pref_path[0] != '\0' &&
                strcmp(g_hid.hp_pref_path, g_hid.open_info.path) != 0) {
                hid_hp_copy(g_hid.hp_pref_path, sizeof(g_hid.hp_pref_path), g_hid.open_info.path);
            }
            hid_hotplug_remember_pref_key();
        }
        return;
    }

    idx = hid_hotplug_pick_index();
    if (idx >= 0) {
        if (hid_hotplug_open_index(idx) == 0) {
            *events |= HID_HOTPLUG_EVT_SWITCHED;
            if (active_kb) {
                *events |= HID_HOTPLUG_EVT_KEYBOARD_LEFT;
            }
            /* T-145: если предпочитаемое устройство нашлось по стабильному ключу на
             * новом USB-порту — обновляем сохранённый путь на фактический. */
            if (g_hid.hp_pref_key[0] != '\0') {
                hid_device_key_info ki;
                if (hid__device_key_active(&ki) == 0 && strcmp(ki.key, g_hid.hp_pref_key) == 0) {
                    hid_hp_copy(g_hid.hp_pref_path, sizeof(g_hid.hp_pref_path),
                                g_hid.open_info.path);
                }
            }
            hid_hotplug_remember_pref_key();
        } else {
            *events |= HID_HOTPLUG_EVT_OPEN_FAILED;
        }
        return;
    }

    if (active_real) {
        if ((g_hid.hp_cfg.flags & HID_OPEN_KEYBOARD_FALLBACK) != 0u &&
            hid__be_supported(HID_BACKEND_KEYBOARD)) {
            if (hid_hotplug_open_keyboard() == 0) {
                *events |= HID_HOTPLUG_EVT_SWITCHED | HID_HOTPLUG_EVT_KEYBOARD_FALLBACK;
            } else {
                (void)hid_close();
                *events |= HID_HOTPLUG_EVT_OPEN_FAILED;
            }
        } else {
            (void)hid_close();
        }
    } else if (!active_kb) {
        if ((g_hid.hp_cfg.flags & HID_OPEN_KEYBOARD_FALLBACK) != 0u &&
            hid__be_supported(HID_BACKEND_KEYBOARD)) {
            if (hid_hotplug_open_keyboard() == 0) {
                *events |= HID_HOTPLUG_EVT_SWITCHED | HID_HOTPLUG_EVT_KEYBOARD_FALLBACK;
            } else {
                *events |= HID_HOTPLUG_EVT_OPEN_FAILED;
            }
        }
    }
}

void hid__hotplug_enable(const hid_device_config *cfg) {
    if (!g_hid.initialized) {
        return;
    }
    if (cfg) {
        g_hid.hp_cfg = *cfg;
    } else {
        memset(&g_hid.hp_cfg, 0, sizeof(g_hid.hp_cfg));
    }
    g_hid.hp_cfg.struct_size = (uint32_t)sizeof(g_hid.hp_cfg);
    g_hid.hp_cfg.backend = HID_BACKEND_AUTO;
    g_hid.hp_enabled = 1;
}

void hid__hotplug_set_preference(const char *path, int prefer_keyboard) {
    if (!g_hid.initialized) {
        return;
    }
    if (prefer_keyboard) {
        g_hid.hp_prefer_keyboard = 1;
        g_hid.hp_manual_keyboard = 1;
        g_hid.hp_pref_path[0] = '\0';
        g_hid.hp_pref_key[0] = '\0';
        return;
    }
    g_hid.hp_prefer_keyboard = 0;
    g_hid.hp_manual_keyboard = 0;
    g_hid.hp_pref_key[0] = '\0';
    if (path && path[0] != '\0') {
        int idx;
        hid_hp_copy(g_hid.hp_pref_path, sizeof(g_hid.hp_pref_path), path);
        idx = hid_hotplug_find_path(path);
        if (idx >= 0) {
            hid_device_key_info ki;
            if (hid__hotplug_device_key(idx, &ki) == 0) {
                hid_hp_copy(g_hid.hp_pref_key, sizeof(g_hid.hp_pref_key), ki.key);
            }
        }
    } else {
        g_hid.hp_pref_path[0] = '\0';
    }
}

uint32_t hid__hotplug_poll(void) {
    uint32_t gen;
    uint32_t events = 0u;
    hid_device_info ndevs[HID_INTERNAL_MAX_DEVICES];
    int n = -1;
    int i;
    int attached = 0;
    int detached = 0;

    if (!g_hid.initialized) {
        return 0u;
    }
    if (g_hid.hp_debug_override) {
        gen = g_hid.hp_debug_gen;
    } else {
        gen = hid__be_hotplug_generation();
    }
    if (gen != g_hid.hp_generation || !g_hid.hp_prev_ready) {
        memset(ndevs, 0, sizeof(ndevs));
        if (g_hid.hp_debug_override) {
            n = g_hid.device_count;
            if (n > (int)HID_INTERNAL_MAX_DEVICES) {
                n = (int)HID_INTERNAL_MAX_DEVICES;
            }
            if (n > 0) {
                memcpy(ndevs, g_hid.devices, (size_t)n * sizeof(hid_device_info));
            }
        } else {
            n = hid__be_hotplug_devices(ndevs, (int)HID_INTERNAL_MAX_DEVICES);
            if (n > (int)HID_INTERNAL_MAX_DEVICES) {
                n = (int)HID_INTERNAL_MAX_DEVICES;
            }
        }
        if (n >= 0) {
            uint64_t nids[HID_INTERNAL_MAX_DEVICES];
            memset(nids, 0, sizeof(nids));
            for (i = 0; i < n; i++) {
                nids[i] = hid_hp_identity(&ndevs[i]);
            }
            if (!g_hid.hp_prev_ready) {
                int oldc = g_hid.device_count;
                if (oldc > (int)HID_INTERNAL_MAX_DEVICES) {
                    oldc = (int)HID_INTERNAL_MAX_DEVICES;
                }
                g_hid.hp_prev_count = oldc;
                for (i = 0; i < oldc; i++) {
                    hid_hp_copy(g_hid.hp_prev_paths[i], sizeof(g_hid.hp_prev_paths[i]),
                                g_hid.devices[i].path);
                    g_hid.hp_prev_ids[i] = hid_hp_identity(&g_hid.devices[i]);
                }
                g_hid.hp_prev_ready = 1;
            }
            for (i = 0; i < n; i++) {
                int j;
                int found = 0;
                for (j = 0; j < g_hid.hp_prev_count; j++) {
                    if (strcmp(ndevs[i].path, g_hid.hp_prev_paths[j]) == 0 &&
                        nids[i] == g_hid.hp_prev_ids[j]) {
                        found = 1;
                        break;
                    }
                }
                if (!found) {
                    attached = 1;
                }
            }
            for (i = 0; i < g_hid.hp_prev_count; i++) {
                int j;
                int found = 0;
                for (j = 0; j < n; j++) {
                    if (strcmp(g_hid.hp_prev_paths[i], ndevs[j].path) == 0 &&
                        g_hid.hp_prev_ids[i] == nids[j]) {
                        found = 1;
                        break;
                    }
                }
                if (!found) {
                    detached = 1;
                }
            }
            for (i = 0; i < n; i++) {
                hid_hp_copy(g_hid.hp_prev_paths[i], sizeof(g_hid.hp_prev_paths[i]), ndevs[i].path);
                g_hid.hp_prev_ids[i] = nids[i];
            }
            for (i = n; i < g_hid.hp_prev_count; i++) {
                g_hid.hp_prev_ids[i] = 0u;
                g_hid.hp_prev_paths[i][0] = '\0';
            }
            g_hid.hp_prev_count = n;
            if (gen != g_hid.hp_generation) {
                memcpy(g_hid.devices, ndevs, sizeof(g_hid.devices));
                g_hid.device_count = n;
                g_hid.enumerated = 1;
                g_hid.hp_generation = gen;
                g_hid.hp_refresh_count++;
            }
            if (attached) {
                events |= HID_HOTPLUG_EVT_ATTACHED;
            }
            if (detached) {
                events |= HID_HOTPLUG_EVT_DETACHED;
            }
            hid_hotplug_reconcile(&events);
            hid_active_first_reorder();
            if (events != 0u) {
                g_hid.hp_events_pending |= events;
                if ((events & HID_HOTPLUG_EVT_SWITCHED) != 0u) {
                    g_hid.hp_switches++;
                }
            }
        }
    }
    events = g_hid.hp_events_pending;
    g_hid.hp_events_pending = 0u;
    g_hid.hp_last_events = events;
    return events;
}

void hid__hotplug_status_get(hid_hotplug_status *out) {
    int active_index = -1;
    int selected_index = -1;
    int i;
    int active_kb;
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    out->generation = g_hid.hp_generation;
    out->device_count = g_hid.device_count;
    out->active_backend = (uint8_t)g_hid.active_backend;
    out->device_open = g_hid.device_open ? 1u : 0u;
    active_kb = g_hid.device_open && g_hid.active_backend == (uint32_t)HID_BACKEND_KEYBOARD;
    out->keyboard_fallback = active_kb ? 1u : 0u;
    out->manual_keyboard = g_hid.hp_manual_keyboard ? 1u : 0u;
    out->connected = (uint8_t)((g_hid.device_open && g_hid.device_connected && !g_hid.in_failsafe &&
                                g_hid.have_sample)
                                   ? 1
                                   : 0);
    if (g_hid.device_open && !active_kb) {
        hid_hp_copy(out->active_path, sizeof(out->active_path), g_hid.open_info.path);
        active_index = hid_hotplug_find_path(g_hid.open_info.path);
    }
    out->active_index = active_index;
    if (g_hid.hp_manual_keyboard) {
        selected_index = -1;
    } else {
        if (g_hid.hp_pref_path[0] != '\0') {
            i = hid_hotplug_find_path(g_hid.hp_pref_path);
            if (i >= 0) {
                selected_index = i;
                hid_hp_copy(out->selected_path, sizeof(out->selected_path), g_hid.hp_pref_path);
            }
        }
        if (selected_index < 0 && active_index >= 0) {
            selected_index = active_index;
            hid_hp_copy(out->selected_path, sizeof(out->selected_path), g_hid.open_info.path);
        }
    }
    out->selected_index = selected_index;
    out->last_events = g_hid.hp_last_events;
}

int hid__hotplug_device_count(void) {
    return g_hid.initialized ? g_hid.device_count : 0;
}

int hid__hotplug_device_get(int index, hid_device_info *out) {
    if (!g_hid.initialized || !out || index < 0 || index >= g_hid.device_count) {
        return -(int)MT_ERR_INVALID;
    }
    *out = g_hid.devices[index];
    return 0;
}

int hid__hotplug_select(int index) {
    hid_device_config cfg;
    char old_path[256];
    char target_path[256];
    int had_old = 0;
    int was_kb;
    int rc;
    if (!g_hid.initialized) {
        return -(int)MT_ERR_INVALID;
    }
    was_kb = g_hid.device_open && g_hid.active_backend == (uint32_t)HID_BACKEND_KEYBOARD;
    if (g_hid.device_open && g_hid.active_backend != (uint32_t)HID_BACKEND_KEYBOARD &&
        g_hid.open_info.path[0] != '\0') {
        hid_hp_copy(old_path, sizeof(old_path), g_hid.open_info.path);
        had_old = 1;
    }
    if (index == -1) {
        if (!hid__be_supported(HID_BACKEND_KEYBOARD)) {
            return -(int)MT_ERR_CONFIG;
        }
        g_hid.hp_manual_keyboard = 1;
        g_hid.hp_prefer_keyboard = 1;
        g_hid.hp_pref_path[0] = '\0';
        g_hid.hp_pref_key[0] = '\0';
        rc = hid_hotplug_open_keyboard();
        if (rc == 0) {
            g_hid.hp_events_pending |= HID_HOTPLUG_EVT_SWITCHED | HID_HOTPLUG_EVT_KEYBOARD_FALLBACK;
        } else {
            g_hid.hp_events_pending |= HID_HOTPLUG_EVT_OPEN_FAILED;
        }
        return rc;
    }
    if (index < 0 || index >= g_hid.device_count) {
        return -(int)MT_ERR_INVALID;
    }
    cfg = (g_hid.hp_cfg.struct_size != 0u) ? g_hid.hp_cfg : g_hid.open_cfg;
    cfg.struct_size = (uint32_t)sizeof(cfg);
    cfg.path[0] = '\0';
    cfg.backend = HID_BACKEND_AUTO;
    hid_hp_copy(target_path, sizeof(target_path), g_hid.devices[index].path);
    rc = hid_open_impl((mt_id_t)index, &cfg, 1);
    if (rc == 0) {
        g_hid.hp_manual_keyboard = 0;
        g_hid.hp_prefer_keyboard = 0;
        hid_hp_copy(g_hid.hp_pref_path, sizeof(g_hid.hp_pref_path), target_path);
        g_hid.hp_pref_key[0] = '\0';
        hid_active_first_reorder();
        hid_hotplug_remember_pref_key();
        g_hid.hp_events_pending |= HID_HOTPLUG_EVT_SWITCHED;
        if (was_kb) {
            g_hid.hp_events_pending |= HID_HOTPLUG_EVT_KEYBOARD_LEFT;
        }
    } else {
        g_hid.hp_events_pending |= HID_HOTPLUG_EVT_OPEN_FAILED;
        if (had_old) {
            int oi = hid_hotplug_find_path(old_path);
            if (oi >= 0) {
                (void)hid_hotplug_open_index(oi);
            }
        }
    }
    return rc;
}

int hid__hotplug_select_path(const char *path) {
    int idx;
    if (!path || path[0] == '\0' || strcmp(path, "keyboard") == 0) {
        return hid__hotplug_select(-1);
    }
    idx = hid_hotplug_find_path(path);
    if (idx < 0) {
        return -(int)MT_ERR_INVALID;
    }
    return hid__hotplug_select(idx);
}

int hid__hotplug_debug_set_devices(const hid_device_info *devs, int count) {
    int i;
    int added = 0;
    int removed = 0;
    if (!g_hid.initialized || count < 0 || count > (int)HID_INTERNAL_MAX_DEVICES ||
        (count > 0 && !devs)) {
        return -(int)MT_ERR_INVALID;
    }
    if (g_hid.hp_prev_ready) {
        for (i = 0; i < count; i++) {
            int j;
            int found = 0;
            uint64_t id = hid_hp_identity(&devs[i]);
            for (j = 0; j < g_hid.hp_prev_count; j++) {
                if (strcmp(devs[i].path, g_hid.hp_prev_paths[j]) == 0 &&
                    id == g_hid.hp_prev_ids[j]) {
                    found = 1;
                    break;
                }
            }
            if (!found) {
                added = 1;
            }
        }
        for (i = 0; i < g_hid.hp_prev_count; i++) {
            int j;
            int found = 0;
            for (j = 0; j < count; j++) {
                uint64_t id = hid_hp_identity(&devs[j]);
                if (strcmp(g_hid.hp_prev_paths[i], devs[j].path) == 0 &&
                    g_hid.hp_prev_ids[i] == id) {
                    found = 1;
                    break;
                }
            }
            if (!found) {
                removed = 1;
            }
        }
    }
    memset(g_hid.devices, 0, sizeof(g_hid.devices));
    if (count > 0) {
        memcpy(g_hid.devices, devs, (size_t)count * sizeof(hid_device_info));
    }
    g_hid.device_count = count;
    g_hid.enumerated = 1;
    g_hid.hp_debug_override = 1;
    g_hid.hp_debug_gen++;
    if (added) {
        hid__backend_event(HID_EVT_ATTACHED);
    }
    if (removed) {
        hid__backend_event(HID_EVT_DETACHED);
    }
    return 0;
}

void hid__hotplug_debug_set_calibration_required(int required) {
    g_hid.hp_debug_cal_required = required ? 1 : 0;
}

uint32_t hid__hotplug_refresh_count(void) {
    return g_hid.hp_refresh_count;
}

/* ------------------------------------------------------------------------- */
/* T-144: стабильный идентификатор устройства для settings_calibration.json  */
/* ------------------------------------------------------------------------- */

static uint64_t hid_dev_fnv1a64(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint64_t h = 1469598103934665603ull;
    size_t i;
    for (i = 0u; i < len; i++) {
        h ^= (uint64_t)p[i];
        h *= 1099511628211ull;
    }
    return h;
}

static void hid_dev_copy(char *dst, size_t cap, const char *src) {
    size_t n;
    if (!dst || cap == 0u) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    n = strlen(src);
    if (n >= cap) {
        n = cap - 1u;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static int hid_dev_serial_is_generic(const char *s) {
    static const char *const bad[] = {"0",          "none",    "null",    "unknown", "n/a",
                                      "na",         "default", "generic", "serial",  "1234567890",
                                      "0123456789", "xx",      "xxx"};
    size_t i;
    size_t len;
    int all_same = 1;
    if (!s || s[0] == '\0') {
        return 1;
    }
    len = strlen(s);
    /* все символы одинаковые (0000, 1111, ----, ???? и т.п.) */
    for (i = 1u; i < len; i++) {
        if (s[i] != s[0]) {
            all_same = 0;
            break;
        }
    }
    if (all_same) {
        return 1;
    }
    for (i = 0u; i < sizeof(bad) / sizeof(bad[0]); i++) {
        if (strcmp(s, bad[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int hid_dev_serial_encode(const char *serial, char *out, size_t cap) {
    static const char hex[] = "0123456789ABCDEF";
    size_t pos = 0u;
    size_t i;
    const char *prefix = "serial:";
    for (i = 0u; prefix[i] != '\0'; i++) {
        if (pos + 1u >= cap) {
            return -1;
        }
        out[pos++] = prefix[i];
    }
    for (i = 0u; serial[i] != '\0'; i++) {
        unsigned char c = (unsigned char)serial[i];
        int plain = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                    c == '.' || c == '_' || c == '-';
        if (plain) {
            if (pos + 1u >= cap) {
                return -1;
            }
            out[pos++] = (char)c;
        } else {
            if (pos + 3u >= cap) {
                return -1;
            }
            out[pos++] = '%';
            out[pos++] = hex[(c >> 4) & 0xFu];
            out[pos++] = hex[c & 0xFu];
        }
    }
    out[pos] = '\0';
    return 0;
}

static uint64_t hid_dev_desc_lookup(const char *path) {
    int i;
    if (!path || path[0] == '\0') {
        return 0u;
    }
    for (i = 0; i < g_hid.desc_cache_count; i++) {
        if (strcmp(g_hid.desc_cache[i].path, path) == 0) {
            return g_hid.desc_cache[i].hash;
        }
    }
    return 0u;
}

static int hid_dev_key_required(const hid_device_info *dev, hid_backend active) {
    if (active == HID_BACKEND_HIDAPI) {
        /* реальный физический HIDAPI-пульт */
    } else if (active == HID_BACKEND_SDL_JOYSTICK) {
        /* физический геймпад/пульт через SDL Joystick */
    } else if (active == HID_BACKEND_REPLAY && g_hid.hp_debug_cal_required && dev &&
               dev->path[0] != '\0' && strncmp(dev->path, "virtual://", 10) != 0) {
        /* T-145: тестовый хук эмуляции физического пульта (debug-устройство с
         * USB-путём); клавиатура и virtual:// остаются исключениями T-144. */
    } else {
        return 0; /* клавиатура, веб-HID/Gamepad, replay/виртуальный, тест */
    }
    if (dev && strncmp(dev->path, "virtual://", 10) == 0) {
        return 0;
    }
    return 1;
}

int hid__device_key_compute(const hid_device_info *dev, const hid_device_info *all, int count,
                            uint64_t descriptor_hash, hid_device_key_info *out) {
    int matches = 0;
    int i;
    int unique;
    if (!dev || !out) {
        return -(int)MT_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    hid_dev_copy(out->serial, sizeof(out->serial), dev->serial);
    out->vendor_id = dev->vendor_id;
    out->product_id = dev->product_id;
    out->usage_page = dev->usage_page;
    out->usage = dev->usage;
    hid_dev_copy(out->path, sizeof(out->path), dev->path);
    out->descriptor_hash = descriptor_hash;
    if (all && count > 0) {
        for (i = 0; i < count; i++) {
            if (strcmp(all[i].serial, out->serial) == 0) {
                matches++;
            }
        }
    }
    unique = (out->serial[0] != '\0' && !hid_dev_serial_is_generic(out->serial) && matches <= 1);
    if (unique) {
        if (hid_dev_serial_encode(out->serial, out->key, sizeof(out->key)) == 0) {
            out->kind = (uint8_t)HID_DEVICE_KEY_SERIAL;
            out->shared = 0u;
            out->serial_unique = 1u;
            return 0;
        }
    }
    out->shared = 1u;
    out->serial_unique = 0u;
    if (descriptor_hash != 0u) {
        char buf[96];
        int n =
            snprintf(buf, sizeof(buf), "desc:%04x:%04x:%04x:%04x:%016llx", (unsigned)out->vendor_id,
                     (unsigned)out->product_id, (unsigned)out->usage_page, (unsigned)out->usage,
                     (unsigned long long)descriptor_hash);
        if (n <= 0 || (size_t)n >= sizeof(buf)) {
            return -(int)MT_ERR_INVALID;
        }
        hid_dev_copy(out->key, sizeof(out->key), buf);
        out->kind = (uint8_t)HID_DEVICE_KEY_DESCRIPTOR;
        return 0;
    }
    {
        uint64_t ph = hid_dev_fnv1a64(out->path, strlen(out->path));
        char buf[96];
        int n = snprintf(buf, sizeof(buf), "path:%04x:%04x:%04x:%04x:%016llx",
                         (unsigned)out->vendor_id, (unsigned)out->product_id,
                         (unsigned)out->usage_page, (unsigned)out->usage, (unsigned long long)ph);
        if (n <= 0 || (size_t)n >= sizeof(buf)) {
            return -(int)MT_ERR_INVALID;
        }
        hid_dev_copy(out->key, sizeof(out->key), buf);
        out->kind = (uint8_t)HID_DEVICE_KEY_PATH;
    }
    return 0;
}

int hid__device_test_key(hid_device_key_info *out) {
    if (!out) {
        return -(int)MT_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(*out);
    hid_dev_copy(out->key, sizeof(out->key), "test:default");
    out->kind = (uint8_t)HID_DEVICE_KEY_TEST;
    out->shared = 0u;
    out->serial_unique = 0u;
    out->calibration_required = 0u;
    return 0;
}

int hid__device_key_active(hid_device_key_info *out) {
    uint64_t dh;
    if (!out) {
        return -(int)MT_ERR_INVALID;
    }
    if (!g_hid.initialized || !g_hid.device_open) {
        return -(int)MT_ERR_INVALID;
    }
    if (g_hid.active_backend == (uint32_t)HID_BACKEND_KEYBOARD) {
        return -(int)MT_ERR_CONFIG; /* клавиатура исключена из калибровки */
    }
    dh = g_hid.open_desc_valid ? g_hid.open_desc_hash : hid_dev_desc_lookup(g_hid.open_info.path);
    if (hid__device_key_compute(&g_hid.open_info, g_hid.devices, g_hid.device_count, dh, out) !=
        0) {
        return -(int)MT_ERR_INVALID;
    }
    out->calibration_required =
        (uint8_t)hid_dev_key_required(&g_hid.open_info, (hid_backend)g_hid.active_backend);
    return 0;
}

int hid__hotplug_device_key(int index, hid_device_key_info *out) {
    uint64_t dh;
    if (!out || !g_hid.initialized || index < 0 || index >= g_hid.device_count) {
        return -(int)MT_ERR_INVALID;
    }
    dh = hid_dev_desc_lookup(g_hid.devices[index].path);
    if (hid__device_key_compute(&g_hid.devices[index], g_hid.devices, g_hid.device_count, dh,
                                out) != 0) {
        return -(int)MT_ERR_INVALID;
    }
    out->calibration_required = (uint8_t)hid_dev_key_required(
        &g_hid.devices[index], (hid_backend)g_hid.devices[index].backend);
    return 0;
}

int hid__device_active_info(hid_device_info *out) {
    if (!out || !g_hid.initialized || !g_hid.device_open) {
        return 0;
    }
    *out = g_hid.open_info;
    return 1;
}

int hid__device_calibration_required(void) {
    if (!g_hid.initialized || !g_hid.device_open) {
        return 0;
    }
    return hid_dev_key_required(&g_hid.open_info, (hid_backend)g_hid.active_backend);
}

const char *hid__device_key_kind_name(uint8_t kind) {
    switch (kind) {
    case HID_DEVICE_KEY_SERIAL:
        return "serial";
    case HID_DEVICE_KEY_DESCRIPTOR:
        return "descriptor";
    case HID_DEVICE_KEY_PATH:
        return "path";
    case HID_DEVICE_KEY_TEST:
        return "test";
    default:
        return "unknown";
    }
}

/* ------------------------------------------------------------------------- */
/* Экспорт для бэкенда                                                        */
/* ------------------------------------------------------------------------- */

void hid__backend_event(uint32_t flags) {
    hid_atomic_or_u32(&g_hid.events, flags);
}

void hid__backend_set_connected(int connected, hid_backend backend) {
    g_hid.device_connected = connected ? 1 : 0;
    if (connected && backend >= HID_BACKEND_AUTO && backend <= HID_BACKEND_REPLAY) {
        g_hid.active_backend = (uint32_t)backend;
    }
}

/* ------------------------------------------------------------------------- */
/* Статус, статистика, web                                                    */
/* ------------------------------------------------------------------------- */

int hid_backend_supported(hid_backend b) {
    if (b < HID_BACKEND_AUTO || b > HID_BACKEND_REPLAY) {
        return 0;
    }
    return hid__be_supported(b);
}

void hid_get_status(hid_status *out) {
    uint32_t tail;
    uint32_t head;
    uint32_t depth;
    int have_sample;
    int in_failsafe;

    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->struct_size = (uint32_t)sizeof(hid_status);
    tail = hid_atomic_load_u32(&g_hid.q.tail);
    head = hid_atomic_load_u32(&g_hid.q.head);
    depth = tail - head;
    if (depth > HID_QUEUE_CAP) {
        depth = HID_QUEUE_CAP;
    }
    have_sample = g_hid.have_sample;
    in_failsafe = g_hid.in_failsafe;
    out->connected =
        (uint8_t)((g_hid.device_open && g_hid.device_connected && !in_failsafe && have_sample) ? 1
                                                                                               : 0);
    out->backend = (uint8_t)g_hid.active_backend;
    out->flags = 0u;
    if (have_sample) {
        out->flags |= HID_STATUS_HAS_SAMPLE;
    }
    if (g_hid.replay_mode == HID_MODE_REPLAY) {
        out->flags |= HID_STATUS_REPLAY;
    }
#if defined(MT_HID_WEB)
    out->flags |= HID_STATUS_WEB;
#else
    if (g_hid.active_backend == (uint32_t)HID_BACKEND_WEBHID ||
        g_hid.active_backend == (uint32_t)HID_BACKEND_GAMEPAD) {
        out->flags |= HID_STATUS_WEB;
    }
#endif
    out->sample_rate_hz = g_hid.sample_rate_ema;
    out->queue_depth = depth;
    out->queue_depth_max =
        g_hid.queue_depth_max > HID_QUEUE_CAP ? HID_QUEUE_CAP : g_hid.queue_depth_max;
    out->samples_produced = hid_atomic_load_u64(&g_hid.samples_produced);
    out->samples_consumed = hid_atomic_load_u64(&g_hid.samples_consumed);
    out->samples_coalesced = hid_atomic_load_u64(&g_hid.samples_coalesced);
    out->samples_dropped = hid_atomic_load_u64(&g_hid.samples_dropped);
    out->samples_held = hid_atomic_load_u64(&g_hid.samples_held);
    out->seq_gaps = hid_atomic_load_u64(&g_hid.seq_gaps);
    out->timeouts = hid_atomic_load_u64(&g_hid.timeouts);
    out->latency_ticks_p50 = hid_hist_percentile(g_hid.hist_ticks, g_hid.hist_ticks_total, 50u);
    out->latency_ticks_p99 = hid_hist_percentile(g_hid.hist_ticks, g_hid.hist_ticks_total, 99u);
    out->latency_ticks_max = g_hid.latency_max;
    if (g_hid.wallclock_enabled) {
        out->wall_p50_us = hid_hist_percentile(g_hid.hist_wall, g_hid.hist_wall_total, 50u);
        out->wall_p99_us = hid_hist_percentile(g_hid.hist_wall, g_hid.hist_wall_total, 99u);
        out->wall_max_us = g_hid.wall_max;
    }
    out->event_flags = hid_atomic_exchange_u32(&g_hid.events, 0u);
}

void hid_reset_stats(void) {
    int i;
    if (!g_hid.initialized) {
        return;
    }
    hid_atomic_store_u64(&g_hid.samples_produced, 0u);
    hid_atomic_store_u64(&g_hid.samples_dropped, 0u);
    hid_atomic_store_u64(&g_hid.samples_consumed, 0u);
    hid_atomic_store_u64(&g_hid.samples_coalesced, 0u);
    hid_atomic_store_u64(&g_hid.samples_held, 0u);
    hid_atomic_store_u64(&g_hid.seq_gaps, 0u);
    hid_atomic_store_u64(&g_hid.timeouts, 0u);
    g_hid.queue_depth_max = 0u;
    for (i = 0; i < (int)HID_LAT_BUCKETS; i++) {
        g_hid.hist_ticks[i] = 0u;
        g_hid.hist_wall[i] = 0u;
    }
    g_hid.hist_ticks_total = 0u;
    g_hid.hist_wall_total = 0u;
    g_hid.latency_max = 0u;
    g_hid.wall_max = 0u;
    g_hid.sample_rate_ema = 0.0f;
    g_hid.have_rate_tick = 0;
}

int hid_request_device(void) {
    return hid__be_request_device();
}
