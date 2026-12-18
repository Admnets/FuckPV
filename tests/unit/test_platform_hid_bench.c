/* test_platform_hid_bench.c — информативный микробенч platform_hid (T-073).
 * Строки BENCH ... участвуют в docs/perf/platform_hid.md; порогов нет.
 * Время — clock() (CPU-время процесса), только в стенде, не в модуле.
 */
#include "mt_api/platform_hid.h"
#include "platform_hid_internal.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

static double secs_between(clock_t a, clock_t b) {
    return (double)(b - a) / (double)CLOCKS_PER_SEC;
}

int main(void) {
    hid_profile p;
    mt_input_sample raw;
    mt_input_tick_sample ts;
    hid_raw_sample rs;
    hid_status st;
    hid_device_config cfg;
    mt_rc_frame rc;
    float out[16];
    float axes[8];
    int i;
    const int N_PROFILE = 1000000;
    const int N_TICK = 200000;
    clock_t t0, t1;

    hid__default_profile(&p);
    p.channel_count = 16u;
    p.switch_count = 3u;
    memset(p.switches, 0, sizeof(p.switches));
    for (i = 0; i < 3; i++) {
        p.switches[i].source = 0u;
        p.switches[i].index = (uint8_t)(4 + i);
        p.switches[i].positions = 3u;
        p.switches[i].threshold_milli[0] = -300;
        p.switches[i].threshold_milli[1] = 300;
        p.switches[i].aux_channel = (uint8_t)i;
    }
    memset(&raw, 0, sizeof(raw));
    raw.ch[0] = 0.25f;
    raw.ch[1] = -0.5f;
    raw.ch[2] = 0.1f;
    raw.ch[3] = 0.9f;
    for (i = 0; i < 8; i++) {
        axes[i] = 0.0f;
    }
    memset(&ts, 0, sizeof(ts));
    ts.channel_count = 16u;

    t0 = clock();
    for (i = 0; i < N_PROFILE; i++) {
        raw.ch[0] = (float)(i & 255) / 255.0f;
        hid_apply_profile(&p, &raw, out);
    }
    t1 = clock();
    printf("BENCH apply_profile: %.3f ns/op (%d ops, sink %.4f)\n",
           secs_between(t0, t1) * 1e9 / N_PROFILE, N_PROFILE, (double)out[0]);

    t0 = clock();
    for (i = 0; i < N_PROFILE; i++) {
        axes[4] = (float)((i % 200) - 100) / 100.0f;
        (void)hid_eval_switches(&p, axes, (uint32_t)i);
    }
    t1 = clock();
    printf("BENCH eval_switches: %.3f ns/op (%d ops)\n", secs_between(t0, t1) * 1e9 / N_PROFILE,
           N_PROFILE);

    for (i = 0; i < 16; i++) {
        ts.ch[i] = (float)((i & 7) - 3) / 4.0f;
    }
    t0 = clock();
    for (i = 0; i < N_PROFILE; i++) {
        ts.ch[0] = (float)(i & 255) / 255.0f;
        hid_to_rc(&ts, &rc);
    }
    t1 = clock();
    printf("BENCH to_rc: %.3f ns/op (%d ops, sink %u)\n", secs_between(t0, t1) * 1e9 / N_PROFILE,
           N_PROFILE, (unsigned)rc.rc_us[0]);

    {
        hid_report_layout layout;
        uint8_t payload[19];
        hid_raw_sample extracted;
        hid__default_layout(&layout);
        memset(payload, 0, sizeof(payload));
        payload[4] = 0x00;
        payload[5] = 0x04;
        t0 = clock();
        for (i = 0; i < N_PROFILE; i++) {
            payload[4] = (uint8_t)(i & 0xFF);
            hid__extract_report_sample(&layout, payload, sizeof(payload), &extracted);
        }
        t1 = clock();
        printf("BENCH extract_report(19B): %.3f ns/op (%d ops, sink %d)\n",
               secs_between(t0, t1) * 1e9 / N_PROFILE, N_PROFILE, (int)extracted.axis_raw[0]);
    }

    (void)hid_init();
    (void)hid_set_profile(&p);
    memset(&cfg, 0, sizeof(cfg));
    cfg.struct_size = sizeof(cfg);
    cfg.backend = HID_BACKEND_REPLAY;
    cfg.poll_hz = 1000;
    (void)hid_open(HID_DEVICE_ANY, &cfg);

    memset(&rs, 0, sizeof(rs));
    rs.axis_count = 8u;
    rs.button_count = 24u;
    rs.report_len = 19u;
    for (i = 0; i < 8; i++) {
        rs.axis_raw[i] = 1024;
    }
    t0 = clock();
    for (i = 0; i < N_TICK; i++) {
        if ((i & 7) == 0) {
            rs.axis_raw[0] = (int32_t)((i * 7) % 2048);
            rs.tick_hint = (uint32_t)i;
            (void)hid_inject_sample(&rs);
        }
        (void)hid_tick_begin((mt_tick_t)(i + 1), &ts);
        hid_to_rc(&ts, &rc);
    }
    t1 = clock();
    printf("BENCH tick_begin+to_rc: %.3f ns/tick (%d ticks = %d s sim, %.6f s CPU per 1 s sim)\n",
           secs_between(t0, t1) * 1e9 / N_TICK, N_TICK, N_TICK / 8000,
           secs_between(t0, t1) / ((double)N_TICK / 8000.0));
    hid_get_status(&st);
    printf("BENCH pipeline: produced=%llu consumed=%llu held=%llu coalesced=%llu "
           "latency_ticks p50=%u p99=%u max=%u\n",
           (unsigned long long)st.samples_produced, (unsigned long long)st.samples_consumed,
           (unsigned long long)st.samples_held, (unsigned long long)st.samples_coalesced,
           (unsigned)st.latency_ticks_p50, (unsigned)st.latency_ticks_p99,
           (unsigned)st.latency_ticks_max);
    (void)hid_close();
    hid_shutdown();

    printf("BENCH sizes: hid_raw_sample=%lu hid_profile=%lu hid_status=%lu "
           "hid_device_info=%lu mt_input_tick_sample=%lu mt_rc_frame=%lu "
           "queue=%luB replay=%luB devices_snapshot=%luB\n",
           (unsigned long)sizeof(hid_raw_sample), (unsigned long)sizeof(hid_profile),
           (unsigned long)sizeof(hid_status), (unsigned long)sizeof(hid_device_info),
           (unsigned long)sizeof(mt_input_tick_sample), (unsigned long)sizeof(mt_rc_frame),
           (unsigned long)(HID_QUEUE_CAP * sizeof(hid_raw_sample)),
           (unsigned long)(HID_REPLAY_CAP * 88u),
           (unsigned long)(HID_INTERNAL_MAX_DEVICES * sizeof(hid_device_info)));
    return 0;
}
