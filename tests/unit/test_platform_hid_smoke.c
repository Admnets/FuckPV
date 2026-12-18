/* test_platform_hid_smoke.c — smoke desktop-бэкенда platform_hid (SDL3 HIDAPI,
 * T-073). Не открывает реальные HID-устройства: проверяет init/enumerate/
 * backend_supported/status, а конвейер — через виртуальный REPLAY-источник.
 */
#include "mt_api/platform_hid.h"
#include "platform_hid_internal.h"

#include <stdio.h>
#include <string.h>

static int g_checks = 0;
static int g_fails = 0;

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        g_checks++;                                                                                \
        if (!(cond)) {                                                                             \
            g_fails++;                                                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                 \
        }                                                                                          \
    } while (0)

int main(void) {
    hid_device_info devs[16];
    hid_status st;
    hid_device_config cfg;
    hid_raw_sample raw;
    mt_input_tick_sample tick;
    mt_rc_frame rc;
    mt_input_tick_sample last;
    int n;
    int i;

    memset(&st, 0, sizeof(st));
    CHECK(hid_init() == 0);
    CHECK(hid_backend_supported(HID_BACKEND_AUTO) == 1);
    CHECK(hid_backend_supported(HID_BACKEND_HIDAPI) == 1);
    CHECK(hid_backend_supported(HID_BACKEND_REPLAY) == 1);
    CHECK(hid_backend_supported(HID_BACKEND_KEYBOARD) == 1);
    CHECK(hid_backend_supported(HID_BACKEND_WEBHID) == 0);
    CHECK(hid_backend_supported(HID_BACKEND_GAMEPAD) == 0);
    CHECK(hid_request_device() == 0);

    memset(devs, 0, sizeof(devs));
    n = hid_enumerate(devs, 16);
    CHECK(n >= 0);
    for (i = 0; i < n; i++) {
        CHECK(devs[i].backend == (uint8_t)HID_BACKEND_HIDAPI ||
              devs[i].backend == (uint8_t)HID_BACKEND_SDL_JOYSTICK);
        CHECK(devs[i].path[0] != '\0');
    }
    printf("platform_hid_smoke: enumerated HID devices: %d\n", n);

    /* Проверка конвейера через виртуальный источник (без реального железа). */
    memset(&cfg, 0, sizeof(cfg));
    cfg.struct_size = sizeof(cfg);
    cfg.backend = HID_BACKEND_REPLAY;
    cfg.poll_hz = 1000;
    cfg.channels = 16;
    cfg.flags = HID_OPEN_AUTO_RECONNECT | HID_OPEN_STATS_WALLCLOCK;
    CHECK(hid_open(HID_DEVICE_ANY, &cfg) == 0);
    hid_get_status(&st);
    CHECK(st.backend == (uint8_t)HID_BACKEND_REPLAY);
    CHECK((st.event_flags & HID_EVT_ATTACHED) != 0u);

    memset(&raw, 0, sizeof(raw));
    raw.axis_count = 8u;
    raw.button_count = 24u;
    raw.report_len = 19u;
    for (i = 0; i < 8; i++) {
        raw.axis_raw[i] = 1024;
    }
    raw.axis_raw[0] = 1536;
    raw.axis_raw[2] = 1024;
    raw.tick_hint = 8000u;
    CHECK(hid_inject_sample(&raw) == 0);
    CHECK(hid_tick_begin(8000, &tick) == 0);
    CHECK((tick.flags & (HID_TICK_VALID | HID_TICK_NEW)) == (HID_TICK_VALID | HID_TICK_NEW));
    hid_to_rc(&tick, &rc);
    CHECK(rc.channel_count == 16u);
    CHECK(rc.rc_us[0] > 1500u && rc.rc_us[0] <= 2000u);
    CHECK(rc.rc_us[1] >= 1000u && rc.rc_us[1] <= 2000u);
    CHECK(hid_get_last_sample(&last) == 0);
    CHECK(last.tick == 8000u && last.seq == tick.seq);

    hid_get_status(&st);
    CHECK(st.connected == 1u);
    CHECK(st.samples_produced == 1u);
    CHECK(st.samples_consumed == 1u);
    CHECK(st.event_flags == 0u);
    CHECK(hid_close() == 0);
    hid_get_status(&st);
    CHECK(st.connected == 0u);
    hid_shutdown();

    printf("platform_hid_smoke: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
