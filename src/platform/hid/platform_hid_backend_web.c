/* platform_hid_backend_web.c — web-заглушка платформенного HID-бэкенда
 * (Emscripten/Stage 5). WebHID/Gamepad/JS-хук подключаются отдельным срезом;
 * здесь корректное API-поведение: REPLAY/KEYBOARD (виртуальный источник и
 * инъекция) доступны, WebHID/Gamepad/HIDAPI — нет, request_device → <0.
 */
#include "platform_hid_internal.h"

#include <string.h>

static uint8_t g_wkeys[HID_KB_KEY_COUNT];
static uint64_t g_wnow_us;

int hid__be_init(void) {
    memset(g_wkeys, 0, sizeof(g_wkeys));
    g_wnow_us = 0u;
    return 0;
}

void hid__be_shutdown(void) {
    memset(g_wkeys, 0, sizeof(g_wkeys));
}

int hid__be_enumerate(hid_device_info *out, int cap) {
    (void)out;
    (void)cap;
    return 0;
}

uint32_t hid__be_hotplug_generation(void) {
    return 0u;
}

int hid__be_hotplug_devices(hid_device_info *out, int cap) {
    (void)out;
    (void)cap;
    return -1;
}

int hid__be_open(const hid_device_config *cfg, const hid_device_info *info,
                 hid_backend effective_backend) {
    (void)cfg;
    (void)info;
    if (effective_backend == HID_BACKEND_REPLAY || effective_backend == HID_BACKEND_KEYBOARD ||
        effective_backend == HID_BACKEND_AUTO) {
        return 0;
    }
    return -(int)MT_ERR_CONFIG;
}

int hid__be_get_report_descriptor(uint8_t *buf, int cap) {
    (void)buf;
    (void)cap;
    return -1;
}

int hid__be_start(const hid_report_layout *layout, uint8_t report_id, uint8_t report_len,
                  uint32_t poll_hz) {
    (void)layout;
    (void)report_id;
    (void)report_len;
    (void)poll_hz;
    return 0;
}

void hid__be_stop(void) {}
void hid__be_close(void) {}

int hid__be_supported(hid_backend b) {
    switch (b) {
    case HID_BACKEND_AUTO:
    case HID_BACKEND_KEYBOARD:
    case HID_BACKEND_REPLAY:
        return 1;
    default:
        return 0;
    }
}

/* Stage 5: navigator.hid.requestDevice из DOM-жеста ещё не подключён. */
int hid__be_request_device(void) {
    return -(int)MT_ERR_CONFIG;
}

uint64_t hid__be_now_us(void) {
    g_wnow_us += 1000u;
    return g_wnow_us;
}

int hid__be_keyboard_state(uint8_t keys[HID_KB_KEY_COUNT]) {
    if (!keys) {
        return 0;
    }
    memcpy(keys, g_wkeys, HID_KB_KEY_COUNT);
    return 1;
}

int hid__virtual_set_keys(const uint8_t keys[HID_KB_KEY_COUNT]) {
    if (!keys) {
        return -(int)MT_ERR_INVALID;
    }
    memcpy(g_wkeys, keys, HID_KB_KEY_COUNT);
    return 0;
}
