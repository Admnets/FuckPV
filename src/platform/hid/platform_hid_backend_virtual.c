/* platform_hid_backend_virtual.c — виртуальный бэкенд без SDL (T-073,
 * -DMT_HID_VIRTUAL_ONLY=1): один виртуальный источник EdgeTX Classic и
 * инъекция hid_inject_sample(). Детерминированный monotonic-счётчик для
 * диагностического device_ts_us.
 */
#include "platform_hid_internal.h"

#include <string.h>

static uint8_t g_vkeys[HID_KB_KEY_COUNT];
static uint64_t g_vnow_us;

static void hid_vcopy(char *dst, size_t cap, const char *src) {
    size_t n = strlen(src);
    if (n >= cap) {
        n = cap - 1u;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

int hid__be_init(void) {
    memset(g_vkeys, 0, sizeof(g_vkeys));
    g_vnow_us = 0u;
    return 0;
}

void hid__be_shutdown(void) {
    memset(g_vkeys, 0, sizeof(g_vkeys));
}

int hid__be_enumerate(hid_device_info *out, int cap) {
    hid_device_info *d;
    if (!out || cap <= 0) {
        return 0;
    }
    d = &out[0];
    memset(d, 0, sizeof(*d));
    d->vendor_id = 0x1209u;
    d->product_id = 0x4F54u;
    hid_vcopy(d->path, sizeof(d->path), "virtual://edgetx-classic");
    hid_vcopy(d->serial, sizeof(d->serial), "MT-VIRTUAL-0001");
    hid_vcopy(d->product, sizeof(d->product), "Virtual EdgeTX Joystick (Classic)");
    d->usage_page = 1u;
    d->usage = 5u;
    d->release_number = 0x0100u;
    d->interface_number = 0u;
    d->bus = 3u;
    d->backend = (uint8_t)HID_BACKEND_REPLAY;
    d->is_gamepad = 1u;
    d->report_len = 19u;
    d->poll_hz_max = 1000u;
    return 1;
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

int hid__be_request_device(void) {
    return 0;
}

uint64_t hid__be_now_us(void) {
    g_vnow_us += 1000u;
    return g_vnow_us;
}

int hid__be_keyboard_state(uint8_t keys[HID_KB_KEY_COUNT]) {
    if (!keys) {
        return 0;
    }
    memcpy(keys, g_vkeys, HID_KB_KEY_COUNT);
    return 1;
}

int hid__virtual_set_keys(const uint8_t keys[HID_KB_KEY_COUNT]) {
    if (!keys) {
        return -(int)MT_ERR_INVALID;
    }
    memcpy(g_vkeys, keys, HID_KB_KEY_COUNT);
    return 0;
}
