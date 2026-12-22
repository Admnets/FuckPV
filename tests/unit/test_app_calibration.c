/* test_app_calibration.c — T-144: settings_calibration.json v2 по устройствам,
 * миграция v1, ключи serial/fallback, полнота калибровки и предупреждение
 * о ненулевом центре/триме. */
#include "app_settings.h"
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

static void mk_dev(hid_device_info *d, uint16_t vid, uint16_t pid, const char *path,
                   const char *serial) {
    memset(d, 0, sizeof(*d));
    d->vendor_id = vid;
    d->product_id = pid;
    snprintf(d->path, sizeof(d->path), "%s", path);
    snprintf(d->serial, sizeof(d->serial), "%s", serial);
    snprintf(d->product, sizeof(d->product), "%s", "Test Radio");
    d->usage_page = 1u;
    d->usage = 5u;
    d->backend = (uint8_t)HID_BACKEND_REPLAY;
    d->is_gamepad = 1u;
    d->report_len = 19u;
    d->poll_hz_max = 1000u;
}

static hid_profile make_profile(float minv, float center, float maxv, float trim) {
    hid_profile p;
    int i;
    int c;
    memset(&p, 0, sizeof(p));
    p.struct_size = (uint32_t)sizeof(p);
    p.format_version = 1u;
    p.channel_count = 8u;
    p.layout.report_id = 0u;
    p.layout.axis_count = (uint8_t)HID_MAX_AXES;
    p.layout.button_offset = 0u;
    p.layout.button_count = 24u;
    for (i = 0; i < (int)HID_MAX_AXES; i++) {
        p.layout.axis[i].usage = (uint16_t)(0x30 + i);
        p.layout.axis[i].bit_offset = (uint16_t)(24 + i * 16);
        p.layout.axis[i].bit_size = 16u;
        p.layout.axis[i].logical_min = 0;
        p.layout.axis[i].logical_max = 2047;
    }
    for (c = 0; c < 4; c++) {
        p.src_axis[c] = (uint8_t)c;
        p.rate[c] = 1.0f;
        p.deadband[c] = 0.01f;
        p.min[c] = minv;
        p.center[c] = center;
        p.max[c] = maxv;
        p.trim[c] = trim;
    }
    for (c = 4; c < (int)HID_MAX_CHANNELS; c++)
        p.rate[c] = 1.0f;
    return p;
}

static int write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    size_t n = strlen(text);
    if (!f)
        return -1;
    if (fwrite(text, 1u, n, f) != n) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return 0;
}

static char *read_text(const char *path, char *buf, size_t cap) {
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f)
        return NULL;
    n = fread(buf, 1u, cap - 1u, f);
    fclose(f);
    buf[n] = '\0';
    return buf;
}

int main(void) {
    app_settings_state ss;
    hid_device_info devs[2];
    hid_profile p;
    const hid_profile *cur;
    char err[256];
    char buf[8192];
    const char *path_multi = "test_app_cal_multi.json";
    const char *path_v1 = "test_app_cal_v1.json";

    remove(path_multi);
    remove(path_v1);
    CHECK(hid_init() == 0);
    mk_dev(&devs[0], 0x1209u, 0x4F54u, "usb://test-a", "SER-A");
    mk_dev(&devs[1], 0x1209u, 0x4F54u, "usb://test-b", "SER-B");
    CHECK(hid__hotplug_debug_set_devices(devs, 2) == 0);
    CHECK(hid__hotplug_select(0) == 0);

    app_settings_init(&ss, "test_app_cal_settings_ui.json", "test_app_cal_profile.json", 0);
    app_settings_set_calibration_path(&ss, path_multi);
    /* базовая калибровка — не задана (нули) */
    p = make_profile(0.0f, 0.0f, 0.0f, 0.0f);
    CHECK(hid_set_profile(&p) == 0);
    CHECK(app_settings_calibration_profile_complete(&p) == 0);
    err[0] = '\0';
    CHECK(app_settings_load_calibration(&ss, err, sizeof(err)) == 0);
    CHECK(strcmp(ss.calibration_key, "serial:SER-A") == 0);
    CHECK(strcmp(ss.calibration_kind, "serial") == 0 && ss.calibration_shared == 0);
    CHECK(ss.calibration_found == 0 && ss.calibration_complete == 0);

    /* Устройство A: сохраняем калибровку под serial:SER-A. */
    p = make_profile(-0.9f, 0.025f, 0.95f, 0.0f);
    CHECK(app_settings_calibration_profile_complete(&p) == 1);
    CHECK(app_settings_calibration_center_nonzero(&p) == 0);
    CHECK(hid_set_profile(&p) == 0);
    err[0] = '\0';
    CHECK(app_settings_save_calibration(&ss, err, sizeof(err)) == 0);
    CHECK(ss.calibration_found == 1 && ss.calibration_complete == 1);
    CHECK(read_text(path_multi, buf, sizeof(buf)) != NULL);
    CHECK(strstr(buf, "\"format_version\": 2") != NULL);
    CHECK(strstr(buf, "urn:fuckpv:schema:settings_calibration:v2") != NULL);
    CHECK(strstr(buf, "\"serial:SER-A\"") != NULL);
    CHECK(strstr(buf, "\"kind\": \"serial\"") != NULL);

    /* Устройство B: своя запись; при отсутствии — профиль сбрасывается к базовому. */
    CHECK(hid__hotplug_select(1) == 0);
    err[0] = '\0';
    CHECK(app_settings_load_calibration(&ss, err, sizeof(err)) == 0);
    CHECK(strcmp(ss.calibration_key, "serial:SER-B") == 0);
    CHECK(ss.calibration_found == 0);
    cur = hid_get_profile();
    CHECK(cur != NULL && cur->min[0] == 0.0f && cur->max[0] == 0.0f);
    p = make_profile(-0.8f, 0.0f, 0.9f, 0.0f);
    CHECK(hid_set_profile(&p) == 0);
    CHECK(app_settings_save_calibration(&ss, err, sizeof(err)) == 0);
    CHECK(read_text(path_multi, buf, sizeof(buf)) != NULL);
    CHECK(strstr(buf, "\"serial:SER-A\"") != NULL);
    CHECK(strstr(buf, "\"serial:SER-B\"") != NULL);

    /* Переключение обратно на A: применяется калибровка A, не B. */
    CHECK(hid__hotplug_select_path("usb://test-a") == 0);
    err[0] = '\0';
    CHECK(app_settings_load_calibration(&ss, err, sizeof(err)) == 1);
    CHECK(ss.calibration_found == 1 && ss.calibration_complete == 1);
    cur = hid_get_profile();
    CHECK(cur != NULL && cur->min[0] > -0.91f && cur->min[0] < -0.89f);
    CHECK(cur != NULL && cur->max[0] > 0.94f && cur->max[0] < 0.96f);

    /* Предупреждение о ненулевом триме/центре через fc_parity_center_nonzero. */
    p = make_profile(-1.0f, 0.0f, 1.0f, 0.0f);
    CHECK(app_settings_calibration_center_nonzero(&p) == 0);
    p.trim[0] = 0.02f; /* 10 мкс > ±2 мкс */
    CHECK(app_settings_calibration_center_nonzero(&p) == 1);
    p = make_profile(-1.0f, 0.0f, 1.0f, 0.0f);
    p.center[1] = 0.05f; /* центр не посередине диапазона */
    CHECK(app_settings_calibration_center_nonzero(&p) == 1);

    /* Неполная калибровка (нулевые min/max/center) не проходит проверку. */
    p = make_profile(0.0f, 0.0f, 0.0f, 0.0f);
    CHECK(app_settings_calibration_profile_complete(&p) == 0);
    p = make_profile(-1.0f, 0.5f, 1.0f, 0.0f);
    p.center[0] = 2.0f;
    CHECK(app_settings_calibration_profile_complete(&p) == 0);

    /* Fallback без уникального serial: общая запись (shared=true) по path. */
    mk_dev(&devs[0], 0x1209u, 0x4F54u, "usb://fallback-a", "none");
    mk_dev(&devs[1], 0x1209u, 0x4F54u, "usb://fallback-b", "none");
    CHECK(hid__hotplug_debug_set_devices(devs, 2) == 0);
    CHECK(hid__hotplug_select(0) == 0);
    app_settings_set_calibration_path(&ss, "test_app_cal_fallback.json");
    remove("test_app_cal_fallback.json");
    err[0] = '\0';
    CHECK(app_settings_load_calibration(&ss, err, sizeof(err)) == 0);
    CHECK(strcmp(ss.calibration_kind, "path") == 0 && ss.calibration_shared == 1);
    CHECK(strncmp(ss.calibration_key, "path:1209:4f54:0001:0005:", 25) == 0);
    p = make_profile(-1.0f, 0.0f, 1.0f, 0.0f);
    CHECK(hid_set_profile(&p) == 0);
    CHECK(app_settings_save_calibration(&ss, err, sizeof(err)) == 0);
    CHECK(read_text("test_app_cal_fallback.json", buf, sizeof(buf)) != NULL);
    CHECK(strstr(buf, "\"shared\": true") != NULL);
    CHECK(strstr(buf, "\"kind\": \"path\"") != NULL);
    remove("test_app_cal_fallback.json");

    /* Миграция старого одиночного JSON v1 -> v2 по ключу активного устройства. */
    app_settings_set_calibration_path(&ss, path_v1);
    CHECK(write_text(path_v1,
                     "{\n"
                     "  \"$schema\": \"urn:fuckpv:schema:settings_calibration:v1\",\n"
                     "  \"format_version\": 1,\n"
                     "  \"axes\": {\n"
                     "    \"roll\": {\"src_axis\": 0, \"invert\": false, \"min\": -0.7, "
                     "\"center\": 0.0, \"max\": 0.7, \"deadzone\": 0.02, \"trim\": 0.0},\n"
                     "    \"pitch\": {\"src_axis\": 1, \"invert\": false, \"min\": -0.7, "
                     "\"center\": 0.0, \"max\": 0.7, \"deadzone\": 0.02, \"trim\": 0.0},\n"
                     "    \"yaw\": {\"src_axis\": 3, \"invert\": false, \"min\": -0.7, "
                     "\"center\": 0.0, \"max\": 0.7, \"deadzone\": 0.02, \"trim\": 0.0},\n"
                     "    \"throttle\": {\"src_axis\": 2, \"invert\": false, \"min\": -0.7, "
                     "\"center\": 0.0, \"max\": 0.7, \"deadzone\": 0.02, \"trim\": 0.0}\n"
                     "  }\n"
                     "}\n") == 0);
    err[0] = '\0';
    CHECK(app_settings_load_calibration(&ss, err, sizeof(err)) == 1);
    CHECK(ss.calibration_migrated == 1 && ss.calibration_found == 1);
    CHECK(ss.calibration_complete == 1);
    CHECK(read_text(path_v1, buf, sizeof(buf)) != NULL);
    CHECK(strstr(buf, "\"format_version\": 2") != NULL);
    CHECK(strstr(buf, "\"kind\": \"path\"") != NULL);
    CHECK(strstr(buf, "-0.700000") != NULL);
    cur = hid_get_profile();
    CHECK(cur != NULL && cur->min[0] > -0.71f && cur->min[0] < -0.69f);

    /* Битый JSON: ошибка, профиль не меняется. */
    CHECK(write_text(path_v1, "{not a json") == 0);
    err[0] = '\0';
    CHECK(app_settings_load_calibration(&ss, err, sizeof(err)) < 0);
    CHECK(strstr(err, "calibration") != NULL);
    remove(path_v1);
    remove(path_multi);

    /* T-145: hot-plug — ключ T-144 выбирает свою калибровку без перезапуска,
     * смена USB-порта сохраняет ключ serial, неоткалиброванное устройство
     * сбрасывает профиль к базовому, клавиатура освобождена от калибровки. */
    {
        app_settings_state ss2;
        const char *t145_path = "test_app_cal_t145.json";
        remove(t145_path);
        hid__hotplug_debug_set_calibration_required(1);
        mk_dev(&devs[0], 0x1209u, 0x4F54u, "usb://port1", "HP-A");
        mk_dev(&devs[1], 0x1209u, 0x4F54u, "usb://port2", "HP-B");
        CHECK(hid__hotplug_debug_set_devices(devs, 2) == 0);
        CHECK(hid__hotplug_select_path("usb://port1") == 0);
        CHECK(hid__device_calibration_required() == 1);
        app_settings_init(&ss2, "test_app_cal_t145_ui.json", "test_app_cal_t145_profile.json", 0);
        app_settings_set_calibration_path(&ss2, t145_path);
        p = make_profile(0.0f, 0.0f, 0.0f, 0.0f);
        CHECK(hid_set_profile(&p) == 0);
        err[0] = '\0';
        CHECK(app_settings_load_calibration(&ss2, err, sizeof(err)) == 0);
        CHECK(strcmp(ss2.calibration_key, "serial:HP-A") == 0);
        CHECK(ss2.calibration_found == 0 && ss2.calibration_complete == 0);
        /* Калибровка A сохраняется под serial:HP-A. */
        p = make_profile(-0.9f, 0.0f, 0.95f, 0.0f);
        CHECK(hid_set_profile(&p) == 0);
        err[0] = '\0';
        CHECK(app_settings_save_calibration(&ss2, err, sizeof(err)) == 0);
        /* Переключение на B без перезапуска: своя запись отсутствует -> блок. */
        CHECK(hid__hotplug_select_path("usb://port2") == 0);
        err[0] = '\0';
        CHECK(app_settings_load_calibration(&ss2, err, sizeof(err)) == 0);
        CHECK(strcmp(ss2.calibration_key, "serial:HP-B") == 0);
        CHECK(ss2.calibration_found == 0 && ss2.calibration_complete == 0);
        cur = hid_get_profile();
        CHECK(cur != NULL && cur->min[0] == 0.0f && cur->max[0] == 0.0f);
        /* Калибруем B и сохраняем — обе записи в одном файле v2. */
        p = make_profile(-0.75f, 0.0f, 0.85f, 0.0f);
        CHECK(hid_set_profile(&p) == 0);
        err[0] = '\0';
        CHECK(app_settings_save_calibration(&ss2, err, sizeof(err)) == 0);
        CHECK(read_text(t145_path, buf, sizeof(buf)) != NULL);
        CHECK(strstr(buf, "\"serial:HP-A\"") != NULL && strstr(buf, "\"serial:HP-B\"") != NULL);
        /* Возврат на A: подхвачена калибровка A без перезапуска. */
        CHECK(hid__hotplug_select_path("usb://port1") == 0);
        err[0] = '\0';
        CHECK(app_settings_load_calibration(&ss2, err, sizeof(err)) == 1);
        CHECK(strcmp(ss2.calibration_key, "serial:HP-A") == 0);
        CHECK(ss2.calibration_found == 1 && ss2.calibration_complete == 1);
        cur = hid_get_profile();
        CHECK(cur != NULL && cur->min[0] > -0.91f && cur->min[0] < -0.89f);
        CHECK(cur != NULL && cur->max[0] > 0.94f && cur->max[0] < 0.96f);
        /* Смена USB-порта (новый path, тот же serial) — ключ и калибровка те же. */
        mk_dev(&devs[0], 0x1209u, 0x4F54u, "usb://port9", "HP-A");
        CHECK(hid__hotplug_debug_set_devices(devs, 1) == 0);
        CHECK(hid__hotplug_select_path("usb://port9") == 0);
        err[0] = '\0';
        CHECK(app_settings_load_calibration(&ss2, err, sizeof(err)) == 1);
        CHECK(strcmp(ss2.calibration_key, "serial:HP-A") == 0);
        CHECK(ss2.calibration_found == 1 && ss2.calibration_complete == 1);
        cur = hid_get_profile();
        CHECK(cur != NULL && cur->min[0] > -0.91f && cur->min[0] < -0.89f);
        /* Клавиатурный fallback — исключение T-144, калибровка не требуется. */
        CHECK(hid__hotplug_select(-1) == 0);
        CHECK(hid__device_calibration_required() == 0);
        app_settings_calibration_update_key(&ss2);
        CHECK(strcmp(ss2.calibration_key, "test:default") == 0);
        remove(t145_path);
    }

    CHECK(hid_close() == 0);
    hid_shutdown();
    printf("app_calibration_unit: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
