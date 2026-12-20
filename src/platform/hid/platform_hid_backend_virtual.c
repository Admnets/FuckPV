/* platform_hid_backend_virtual.c — виртуальный бэкенд без SDL (T-073,
 * -DMT_HID_VIRTUAL_ONLY=1): виртуальные устройства EdgeTX Classic и
 * инъекция hid_inject_sample(). T-101: список из нескольких виртуальных
 * устройств и тестовые хуки подключения/отключения (hot-plug), поколение
 * снимка для hid__hotplug_poll(). Детерминированный monotonic-счётчик для
 * диагностического device_ts_us.
 */
#include "platform_hid_internal.h"

#include <stdio.h>
#include <string.h>

static hid_device_info g_vdevs[HID_INTERNAL_MAX_DEVICES];
static int g_vcount;
static uint32_t g_vgen;
static char g_vopen_path[256];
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

static void hid_v_make_default(hid_device_info *d, uint16_t vid, uint16_t pid, const char *product,
                               const char *path, const char *serial) {
    memset(d, 0, sizeof(*d));
    d->vendor_id = vid;
    d->product_id = pid;
    hid_vcopy(d->path, sizeof(d->path), path);
    hid_vcopy(d->serial, sizeof(d->serial), serial);
    hid_vcopy(d->product, sizeof(d->product), product);
    d->usage_page = 1u;
    d->usage = 5u;
    d->release_number = 0x0100u;
    d->interface_number = 0u;
    d->bus = 3u;
    d->backend = (uint8_t)HID_BACKEND_REPLAY;
    d->is_gamepad = 1u;
    d->report_len = 19u;
    d->poll_hz_max = 1000u;
}

static void hid_v_seed_default(void) {
    memset(g_vdevs, 0, sizeof(g_vdevs));
    hid_v_make_default(&g_vdevs[0], 0x1209u, 0x4F54u, "Virtual EdgeTX Joystick (Classic)",
                       "virtual://edgetx-classic", "MT-VIRTUAL-0001");
    g_vcount = 1;
}

static void hid_v_push_disconnect(void) {
    hid_raw_sample r;
    memset(&r, 0, sizeof(r));
    r.flags = HID_RAW_FLAG_DISCONNECT;
    (void)hid__backend_push(&r);
}

static int hid_v_find_path(const char *path) {
    int i;
    if (!path) {
        return -1;
    }
    for (i = 0; i < g_vcount; i++) {
        if (strcmp(g_vdevs[i].path, path) == 0) {
            return i;
        }
    }
    return -1;
}

int hid__be_init(void) {
    memset(g_vkeys, 0, sizeof(g_vkeys));
    memset(g_vopen_path, 0, sizeof(g_vopen_path));
    g_vnow_us = 0u;
    g_vgen = 0u;
    hid_v_seed_default();
    return 0;
}

void hid__be_shutdown(void) {
    memset(g_vkeys, 0, sizeof(g_vkeys));
    memset(g_vopen_path, 0, sizeof(g_vopen_path));
    g_vcount = 0;
}

int hid__be_enumerate(hid_device_info *out, int cap) {
    int copied;
    if (!out || cap <= 0) {
        return 0;
    }
    copied = g_vcount < cap ? g_vcount : cap;
    if (copied > 0) {
        memcpy(out, g_vdevs, (size_t)copied * sizeof(hid_device_info));
    }
    return copied;
}

uint32_t hid__be_hotplug_generation(void) {
    return g_vgen;
}

int hid__be_hotplug_devices(hid_device_info *out, int cap) {
    if (!out) {
        return g_vcount;
    }
    if (cap > 0) {
        int copied = g_vcount < cap ? g_vcount : cap;
        if (copied > 0) {
            memcpy(out, g_vdevs, (size_t)copied * sizeof(hid_device_info));
        }
    }
    return g_vcount;
}

void hid__virtual_devices_reset(void) {
    hid_v_seed_default();
    g_vgen++;
    if (g_vopen_path[0] != '\0' && strcmp(g_vopen_path, g_vdevs[0].path) != 0) {
        hid_v_push_disconnect();
        hid__backend_event(HID_EVT_DETACHED);
        hid__backend_set_connected(0, HID_BACKEND_REPLAY);
        g_vopen_path[0] = '\0';
    }
}

int hid__virtual_device_add(uint16_t vid, uint16_t pid, const char *product, const char *path) {
    char pbuf[32];
    char sbuf[32];
    if (g_vcount >= HID_INTERNAL_MAX_DEVICES) {
        return -(int)MT_ERR_NOMEM;
    }
    if (!path || !path[0]) {
        snprintf(pbuf, sizeof(pbuf), "virtual://device-%d", g_vcount);
        path = pbuf;
    }
    if (hid_v_find_path(path) >= 0) {
        return -(int)MT_ERR_INVALID;
    }
    snprintf(sbuf, sizeof(sbuf), "MT-VIRTUAL-%04d", g_vcount + 1);
    hid_v_make_default(&g_vdevs[g_vcount], vid, pid, product ? product : "Virtual HID", path, sbuf);
    g_vcount++;
    g_vgen++;
    hid__backend_event(HID_EVT_ATTACHED);
    return g_vcount - 1;
}

int hid__virtual_device_remove(const char *path) {
    int idx = hid_v_find_path(path);
    int i;
    if (idx < 0) {
        return -(int)MT_ERR_INVALID;
    }
    if (g_vopen_path[0] != '\0' && strcmp(g_vopen_path, path) == 0) {
        hid_v_push_disconnect();
        hid__backend_set_connected(0, HID_BACKEND_REPLAY);
        g_vopen_path[0] = '\0';
    }
    hid__backend_event(HID_EVT_DETACHED);
    for (i = idx; i + 1 < g_vcount; i++) {
        g_vdevs[i] = g_vdevs[i + 1];
    }
    g_vcount--;
    if (g_vcount < 0) {
        g_vcount = 0;
    }
    if (g_vcount < HID_INTERNAL_MAX_DEVICES) {
        memset(&g_vdevs[g_vcount], 0, sizeof(g_vdevs[g_vcount]));
    }
    g_vgen++;
    return 0;
}

int hid__virtual_device_count(void) {
    return g_vcount;
}

int hid__be_open(const hid_device_config *cfg, const hid_device_info *info,
                 hid_backend effective_backend) {
    if (effective_backend == HID_BACKEND_REPLAY || effective_backend == HID_BACKEND_KEYBOARD ||
        effective_backend == HID_BACKEND_AUTO) {
        if (effective_backend == HID_BACKEND_REPLAY) {
            if (info && info->path[0] != '\0') {
                hid_vcopy(g_vopen_path, sizeof(g_vopen_path), info->path);
            } else if (cfg && cfg->path[0] != '\0') {
                hid_vcopy(g_vopen_path, sizeof(g_vopen_path), cfg->path);
            } else {
                g_vopen_path[0] = '\0';
            }
        }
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

void hid__be_close(void) {
    g_vopen_path[0] = '\0';
}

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
