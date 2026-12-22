/* platform_hid_backend_desktop.c — desktop HID-бэкенд platform_hid на SDL3 3.4.22
 * (встроенный HIDAPI + SDL_Joystick fallback + клавиатура), T-073 / ADR-037.
 *
 * Поток опроса 1 кГц читает отчёты SDL_hid_read_timeout(...,1) и кладёт сырые
 * сэмплы в SPSC ядра (hid__backend_push). Hot-plug: SDL_hid_device_change_count()
 * и переоткрытие при HID_OPEN_AUTO_RECONNECT. SDL_Joystick/Gamepad — fallback
 * для XInput/BLE (медленный источник, помечается backend=SDL_JOYSTICK).
 */
#include "platform_hid_internal.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_hidapi.h>

#include <stdio.h>
#include <string.h>

typedef struct {
    int sdl_hid_inited;
    int sdl_joystick_inited;
    int sdl_events_inited;
    hid_backend backend;
    SDL_hid_device *hid;
    SDL_Joystick *joy;
    SDL_Thread *thread;
    SDL_AtomicInt stop;
    hid_device_config cfg;
    hid_device_info info;
    hid_report_layout layout;
    uint8_t report_id;
    uint8_t report_len;
    uint32_t poll_hz;
    uint32_t change_counter;
    uint64_t last_reconnect_ms;
    int reconnect_first;
    /* T-101: фоновый наблюдатель hot-plug и кэш списка устройств. */
    SDL_Mutex *list_lock;
    SDL_Thread *watch_thread;
    SDL_AtomicInt watch_stop;
    SDL_AtomicInt list_gen;
    int list_ready;
    int list_count;
    hid_device_info list[HID_INTERNAL_MAX_DEVICES];
    uint32_t snap_hid_cc;
    uint32_t snap_joy_sig;
} hid_desktop_state;

static hid_desktop_state g_be;

static void hid_wstr_to_utf8(const wchar_t *ws, char *out, size_t cap) {
    size_t pos = 0;
    size_t i;
    if (!out || cap == 0u) {
        return;
    }
    out[0] = '\0';
    if (!ws) {
        return;
    }
    for (i = 0; ws[i] != 0 && pos + 1u < cap; i++) {
        uint32_t cp = (uint32_t)ws[i];
        if (cp < 0x80u) {
            out[pos++] = (char)cp;
        } else if (cp < 0x800u && pos + 2u < cap) {
            out[pos++] = (char)(0xC0u | (cp >> 6));
            out[pos++] = (char)(0x80u | (cp & 0x3Fu));
        } else if (cp > 0xFFFFu) {
            out[pos++] = '?';
        } else if (pos + 3u < cap) {
            out[pos++] = (char)(0xE0u | (cp >> 12));
            out[pos++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
            out[pos++] = (char)(0x80u | (cp & 0x3Fu));
        } else {
            break;
        }
    }
    out[pos] = '\0';
}

static void hid_copy_str(char *dst, size_t cap, const char *src) {
    if (!dst || cap == 0u) {
        return;
    }
    if (!src) {
        dst[0] = '\0';
        return;
    }
    snprintf(dst, cap, "%s", src);
}

static uint8_t hid_map_bus(SDL_hid_bus_type bus) {
    switch (bus) {
    case SDL_HID_API_BUS_USB:
        return 1u;
    case SDL_HID_API_BUS_BLUETOOTH:
        return 2u;
    default:
        return 0u;
    }
}

int hid__be_init(void) {
    memset(&g_be, 0, sizeof(g_be));
    SDL_SetHint(SDL_HINT_HIDAPI_ENUMERATE_ONLY_CONTROLLERS, "0");
    if (SDL_hid_init() < 0) {
        return -(int)MT_ERR_CONFIG;
    }
    g_be.sdl_hid_inited = 1;
    if (SDL_InitSubSystem(SDL_INIT_JOYSTICK)) {
        g_be.sdl_joystick_inited = 1;
    } else if (SDL_InitSubSystem(SDL_INIT_EVENTS)) {
        g_be.sdl_events_inited = 1;
    }
    g_be.list_lock = SDL_CreateMutex();
    if (!g_be.list_lock) {
        (void)SDL_hid_exit();
        g_be.sdl_hid_inited = 0;
        return -(int)MT_ERR_CONFIG;
    }
    SDL_SetAtomicInt(&g_be.stop, 0);
    SDL_SetAtomicInt(&g_be.watch_stop, 0);
    SDL_SetAtomicInt(&g_be.list_gen, 0);
    return 0;
}

static void hid_watch_stop_and_join(void) {
    if (g_be.watch_thread) {
        SDL_SetAtomicInt(&g_be.watch_stop, 1);
        SDL_WaitThread(g_be.watch_thread, NULL);
        g_be.watch_thread = NULL;
    }
}

void hid__be_shutdown(void) {
    hid_watch_stop_and_join();
    hid__be_stop();
    hid__be_close();
    if (g_be.sdl_joystick_inited) {
        SDL_QuitSubSystem(SDL_INIT_JOYSTICK);
        g_be.sdl_joystick_inited = 0;
    }
    if (g_be.sdl_events_inited) {
        SDL_QuitSubSystem(SDL_INIT_EVENTS);
        g_be.sdl_events_inited = 0;
    }
    if (g_be.sdl_hid_inited) {
        (void)SDL_hid_exit();
        g_be.sdl_hid_inited = 0;
    }
    if (g_be.list_lock) {
        SDL_DestroyMutex(g_be.list_lock);
        g_be.list_lock = NULL;
    }
    memset(&g_be, 0, sizeof(g_be));
}

/* Сырой сбор списка устройств (SDL HIDAPI + SDL_Joystick). Вызывать под list_lock. */
static int hid_collect_devices_raw(hid_device_info *out, int cap) {
    SDL_hid_device_info *list;
    SDL_hid_device_info *dev;
    int n = 0;

    if (!out || cap <= 0) {
        return 0;
    }
    list = SDL_hid_enumerate(0, 0);
    for (dev = list; dev != NULL && n < cap; dev = dev->next) {
        hid_device_info *di = &out[n];
        memset(di, 0, sizeof(*di));
        di->vendor_id = (uint16_t)dev->vendor_id;
        di->product_id = (uint16_t)dev->product_id;
        hid_copy_str(di->path, sizeof(di->path), dev->path);
        hid_wstr_to_utf8(dev->serial_number, di->serial, sizeof(di->serial));
        hid_wstr_to_utf8(dev->product_string, di->product, sizeof(di->product));
        di->usage_page = (uint16_t)dev->usage_page;
        di->usage = (uint16_t)dev->usage;
        di->release_number = (uint16_t)dev->release_number;
        di->interface_number = (dev->interface_number < 0 || dev->interface_number > 255)
                                   ? 0xFFu
                                   : (uint8_t)dev->interface_number;
        di->bus = hid_map_bus(dev->bus_type);
        di->backend = (uint8_t)HID_BACKEND_HIDAPI;
        di->is_gamepad = (di->usage_page == 1u && (di->usage == 4u || di->usage == 5u)) ? 1u : 0u;
        di->report_len = 0u;
        di->poll_hz_max = 0u;
        n++;
    }
    if (list) {
        SDL_hid_free_enumeration(list);
    }

    if (g_be.sdl_joystick_inited && n < cap) {
        int jcount = 0;
        SDL_JoystickID *ids = SDL_GetJoysticks(&jcount);
        int j;
        if (ids) {
            for (j = 0; j < jcount && n < cap; j++) {
                SDL_JoystickID id = ids[j];
                uint16_t vid = (uint16_t)SDL_GetJoystickVendorForID(id);
                uint16_t pid = (uint16_t)SDL_GetJoystickProductForID(id);
                int duplicate = 0;
                int k;
                for (k = 0; k < n; k++) {
                    if (out[k].backend == (uint8_t)HID_BACKEND_HIDAPI && out[k].vendor_id == vid &&
                        out[k].product_id == pid && vid != 0u) {
                        duplicate = 1;
                        break;
                    }
                }
                if (duplicate) {
                    continue;
                }
                {
                    hid_device_info *di = &out[n];
                    const char *name = SDL_GetJoystickNameForID(id);
                    const char *path = SDL_GetJoystickPathForID(id);
                    memset(di, 0, sizeof(*di));
                    di->vendor_id = vid;
                    di->product_id = pid;
                    if (path && path[0]) {
                        hid_copy_str(di->path, sizeof(di->path), path);
                    } else {
                        snprintf(di->path, sizeof(di->path), "sdljoy:%u", (unsigned)id);
                    }
                    hid_copy_str(di->product, sizeof(di->product), name);
                    di->usage_page = 1u;
                    di->usage = 5u;
                    di->release_number = (uint16_t)SDL_GetJoystickProductVersionForID(id);
                    di->interface_number = 0xFFu;
                    di->bus = 0u;
                    di->backend = (uint8_t)HID_BACKEND_SDL_JOYSTICK;
                    di->is_gamepad = 1u;
                    di->report_len = 0u;
                    di->poll_hz_max = 60u;
                    n++;
                }
            }
            SDL_free(ids);
        }
    }
    return n;
}

/* T-101: дешёвая подпись набора SDL-джойстиков (без SDL_hid_enumerate). */
static uint32_t hid_joy_signature(void) {
    uint32_t h = 2166136261u;
    int count = 0;
    int j;
    SDL_JoystickID *ids;
    if (!g_be.sdl_joystick_inited) {
        return 0u;
    }
    ids = SDL_GetJoysticks(&count);
    if (!ids) {
        return 0u;
    }
    h ^= (uint32_t)count;
    h *= 16777619u;
    for (j = 0; j < count; j++) {
        SDL_JoystickID id = ids[j];
        h ^= (uint32_t)id;
        h *= 16777619u;
        h ^= (uint32_t)SDL_GetJoystickVendorForID(id);
        h *= 16777619u;
        h ^= (uint32_t)SDL_GetJoystickProductForID(id);
        h *= 16777619u;
    }
    SDL_free(ids);
    return h;
}

static int hid_device_same(const hid_device_info *a, const hid_device_info *b) {
    if (a->backend != b->backend || a->vendor_id != b->vendor_id ||
        a->product_id != b->product_id || a->usage_page != b->usage_page || a->usage != b->usage) {
        return 0;
    }
    if (strcmp(a->path, b->path) != 0) {
        return 0;
    }
    if (strcmp(a->product, b->product) != 0) {
        return 0;
    }
    /* T-145: замена устройства на том же USB-порту (другой serial/версия/интерфейс)
     * должна обновлять снимок и перезапускать проверку калибровки. */
    if (strcmp(a->serial, b->serial) != 0) {
        return 0;
    }
    if (a->release_number != b->release_number || a->interface_number != b->interface_number ||
        a->bus != b->bus) {
        return 0;
    }
    return 1;
}

static int hid_list_has_path(const hid_device_info *list, int count, const char *path) {
    int i;
    for (i = 0; i < count; i++) {
        if (strcmp(list[i].path, path) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Обновляет кэш списка устройств (вызывать под list_lock). Возвращает 1, если
 * снимок изменился; added/removed — есть новые/пропавшие пути. */
static int hid_refresh_snapshot_locked(int *added, int *removed) {
    hid_device_info tmp[HID_INTERNAL_MAX_DEVICES];
    uint32_t cc = SDL_hid_device_change_count();
    uint32_t js = hid_joy_signature();
    int n;
    int i;
    int changed = 0;
    int had = g_be.list_ready;
    if (added) {
        *added = 0;
    }
    if (removed) {
        *removed = 0;
    }
    memset(tmp, 0, sizeof(tmp));
    n = hid_collect_devices_raw(tmp, HID_INTERNAL_MAX_DEVICES);
    if (n < 0) {
        n = 0;
    }
    if (n > HID_INTERNAL_MAX_DEVICES) {
        n = HID_INTERNAL_MAX_DEVICES;
    }
    if (!g_be.list_ready) {
        changed = 1;
    } else if (n != g_be.list_count) {
        changed = 1;
    } else {
        for (i = 0; i < n; i++) {
            if (!hid_device_same(&g_be.list[i], &tmp[i])) {
                changed = 1;
                break;
            }
        }
    }
    if (had) {
        if (added) {
            for (i = 0; i < n; i++) {
                if (!hid_list_has_path(g_be.list, g_be.list_count, tmp[i].path)) {
                    *added = 1;
                    break;
                }
            }
        }
        if (removed) {
            for (i = 0; i < g_be.list_count; i++) {
                if (!hid_list_has_path(tmp, n, g_be.list[i].path)) {
                    *removed = 1;
                    break;
                }
            }
        }
    }
    if (changed) {
        memcpy(g_be.list, tmp, sizeof(tmp));
        g_be.list_count = n;
        g_be.list_ready = 1;
        SDL_AddAtomicInt(&g_be.list_gen, 1);
    }
    g_be.snap_hid_cc = cc;
    g_be.snap_joy_sig = js;
    return changed;
}

static int SDLCALL hid_watch_thread_fn(void *unused) {
    (void)unused;
    while (!SDL_GetAtomicInt(&g_be.watch_stop)) {
        uint32_t cc;
        uint32_t js;
        int added = 0;
        int removed = 0;
        if (!g_be.list_lock) {
            break;
        }
        cc = SDL_hid_device_change_count();
        js = hid_joy_signature();
        SDL_LockMutex(g_be.list_lock);
        if (!g_be.list_ready || cc != g_be.snap_hid_cc || js != g_be.snap_joy_sig) {
            (void)hid_refresh_snapshot_locked(&added, &removed);
        }
        SDL_UnlockMutex(g_be.list_lock);
        if (added) {
            hid__backend_event(HID_EVT_ATTACHED);
        }
        if (removed) {
            hid__backend_event(HID_EVT_DETACHED);
        }
        if (SDL_GetAtomicInt(&g_be.watch_stop)) {
            break;
        }
        SDL_Delay(50);
        if (SDL_GetAtomicInt(&g_be.watch_stop)) {
            break;
        }
        SDL_Delay(50);
    }
    return 0;
}

uint32_t hid__be_hotplug_generation(void) {
    if (!g_be.list_lock) {
        return 0u;
    }
    if (!g_be.watch_thread && g_be.sdl_hid_inited) {
        SDL_SetAtomicInt(&g_be.watch_stop, 0);
        g_be.watch_thread = SDL_CreateThread(hid_watch_thread_fn, "mt_hid_hotplug", NULL);
    }
    return (uint32_t)SDL_GetAtomicInt(&g_be.list_gen);
}

int hid__be_hotplug_devices(hid_device_info *out, int cap) {
    int total;
    int copied;
    if (!g_be.list_lock) {
        return -1;
    }
    SDL_LockMutex(g_be.list_lock);
    if (!g_be.list_ready) {
        SDL_UnlockMutex(g_be.list_lock);
        return -1;
    }
    total = g_be.list_count;
    if (out && cap > 0) {
        copied = total < cap ? total : cap;
        memcpy(out, g_be.list, (size_t)copied * sizeof(hid_device_info));
    }
    SDL_UnlockMutex(g_be.list_lock);
    return total;
}

int hid__be_enumerate(hid_device_info *out, int cap) {
    int total;
    int copied;
    if (!out || cap <= 0 || !g_be.list_lock) {
        return 0;
    }
    SDL_LockMutex(g_be.list_lock);
    {
        uint32_t cc = SDL_hid_device_change_count();
        uint32_t js = hid_joy_signature();
        if (!g_be.list_ready || cc != g_be.snap_hid_cc || js != g_be.snap_joy_sig) {
            int added = 0;
            int removed = 0;
            (void)hid_refresh_snapshot_locked(&added, &removed);
        }
    }
    total = g_be.list_count;
    copied = total < cap ? total : cap;
    if (copied > 0) {
        memcpy(out, g_be.list, (size_t)copied * sizeof(hid_device_info));
    }
    SDL_UnlockMutex(g_be.list_lock);
    return copied;
}

static int hid_parse_sdljoy_id(const char *path, SDL_JoystickID *out_id) {
    unsigned int id = 0;
    if (!path || strncmp(path, "sdljoy:", 7) != 0) {
        return -1;
    }
    if (sscanf(path + 7, "%u", &id) != 1) {
        return -1;
    }
    *out_id = (SDL_JoystickID)id;
    return 0;
}

int hid__be_open(const hid_device_config *cfg, const hid_device_info *info,
                 hid_backend effective_backend) {
    if (!cfg) {
        return -(int)MT_ERR_INVALID;
    }
    g_be.cfg = *cfg;
    if (info) {
        g_be.info = *info;
    } else {
        memset(&g_be.info, 0, sizeof(g_be.info));
    }
    g_be.backend = effective_backend;
    g_be.hid = NULL;
    g_be.joy = NULL;

    if (effective_backend == HID_BACKEND_HIDAPI) {
        SDL_hid_device *h = NULL;
        if (cfg->path[0] != '\0') {
            h = SDL_hid_open_path(cfg->path);
        } else if (g_be.info.path[0] != '\0') {
            h = SDL_hid_open_path(g_be.info.path);
        } else if (cfg->vendor_id != 0u || cfg->product_id != 0u) {
            h = SDL_hid_open((unsigned short)cfg->vendor_id, (unsigned short)cfg->product_id, NULL);
        }
        if (!h) {
            return -(int)MT_ERR_CONFIG;
        }
        g_be.hid = h;
        return 0;
    }
    if (effective_backend == HID_BACKEND_SDL_JOYSTICK) {
        SDL_JoystickID id = 0;
        SDL_Joystick *j = NULL;
        if (hid_parse_sdljoy_id(cfg->path, &id) != 0) {
            (void)hid_parse_sdljoy_id(g_be.info.path, &id);
        }
        if (id != 0) {
            j = SDL_OpenJoystick(id);
        }
        if (!j && g_be.sdl_joystick_inited) {
            int cnt = 0;
            SDL_JoystickID *ids = SDL_GetJoysticks(&cnt);
            if (ids) {
                if (cnt > 0) {
                    j = SDL_OpenJoystick(ids[0]);
                }
                SDL_free(ids);
            }
        }
        if (!j) {
            return -(int)MT_ERR_CONFIG;
        }
        g_be.joy = j;
        return 0;
    }
    if (effective_backend == HID_BACKEND_KEYBOARD) {
        if (!g_be.sdl_joystick_inited && !g_be.sdl_events_inited) {
            if (SDL_InitSubSystem(SDL_INIT_EVENTS)) {
                g_be.sdl_events_inited = 1;
            }
        }
        return 0;
    }
    if (effective_backend == HID_BACKEND_REPLAY) {
        return 0;
    }
    return -(int)MT_ERR_CONFIG;
}

int hid__be_get_report_descriptor(uint8_t *buf, int cap) {
    if (!buf || cap <= 0 || !g_be.hid) {
        return -1;
    }
    return SDL_hid_get_report_descriptor(g_be.hid, buf, (size_t)cap);
}

static SDL_hid_device *hid_reopen_hidapi(void) {
    SDL_hid_device *h = NULL;
    if (g_be.info.path[0] != '\0') {
        h = SDL_hid_open_path(g_be.info.path);
        if (h) {
            return h;
        }
    }
    {
        uint16_t vid = g_be.cfg.vendor_id ? g_be.cfg.vendor_id : g_be.info.vendor_id;
        uint16_t pid = g_be.cfg.product_id ? g_be.cfg.product_id : g_be.info.product_id;
        SDL_hid_device_info *list = SDL_hid_enumerate((unsigned short)vid, (unsigned short)pid);
        SDL_hid_device_info *dev;
        for (dev = list; dev != NULL; dev = dev->next) {
            if (g_be.info.usage_page != 0u && dev->usage_page != 0u &&
                dev->usage_page != g_be.info.usage_page) {
                continue;
            }
            if (g_be.info.usage != 0u && dev->usage != 0u && dev->usage != g_be.info.usage) {
                continue;
            }
            if (dev->path) {
                h = SDL_hid_open_path(dev->path);
                if (h) {
                    break;
                }
            }
        }
        if (list) {
            SDL_hid_free_enumeration(list);
        }
    }
    return h;
}

static void hid_push_disconnect(void) {
    hid_raw_sample r;
    memset(&r, 0, sizeof(r));
    r.flags = HID_RAW_FLAG_DISCONNECT;
    (void)hid__backend_push(&r);
}

static int SDLCALL hid_thread_hidapi(void *unused) {
    int timeout_ms = (int)g_be.cfg.read_timeout_ms;
    int timeouts = 0;
    int first_reconnect = 1;
    (void)unused;

    if (timeout_ms < 1) {
        timeout_ms = 1;
    }
    if (timeout_ms > 10) {
        timeout_ms = 10;
    }
    g_be.change_counter = SDL_hid_device_change_count();
    g_be.last_reconnect_ms = SDL_GetTicks();

    while (!SDL_GetAtomicInt(&g_be.stop)) {
        unsigned char buf[65];
        int n;

        if (!g_be.hid) {
            uint64_t now;
            int try_open = 0;
            if (!(g_be.cfg.flags & HID_OPEN_AUTO_RECONNECT)) {
                break;
            }
            now = SDL_GetTicks();
            if (first_reconnect || now - g_be.last_reconnect_ms >= 500u) {
                g_be.last_reconnect_ms = now;
                {
                    uint32_t cc = SDL_hid_device_change_count();
                    if (first_reconnect || cc != g_be.change_counter) {
                        g_be.change_counter = cc;
                        try_open = 1;
                    }
                }
            }
            if (try_open) {
                SDL_hid_device *h = hid_reopen_hidapi();
                if (h) {
                    g_be.hid = h;
                    first_reconnect = 0;
                    timeouts = 0;
                    hid__backend_event(HID_EVT_ATTACHED);
                    hid__backend_set_connected(1, HID_BACKEND_HIDAPI);
                    continue;
                }
            }
            first_reconnect = 0;
            SDL_Delay(1);
            continue;
        }

        n = SDL_hid_read_timeout(g_be.hid, buf, sizeof(buf), timeout_ms);
        if (SDL_GetAtomicInt(&g_be.stop)) {
            break;
        }
        if (n < 0) {
            hid_push_disconnect();
            hid__backend_event(HID_EVT_DETACHED);
            hid__backend_set_connected(0, HID_BACKEND_HIDAPI);
            SDL_hid_close(g_be.hid);
            g_be.hid = NULL;
            g_be.change_counter = SDL_hid_device_change_count();
            g_be.last_reconnect_ms = SDL_GetTicks();
            first_reconnect = 1;
            if (!(g_be.cfg.flags & HID_OPEN_AUTO_RECONNECT)) {
                break;
            }
            continue;
        }
        if (n == 0) {
            timeouts++;
            if (timeouts >= 50) {
                uint32_t cc;
                timeouts = 0;
                cc = SDL_hid_device_change_count();
                if (cc != g_be.change_counter) {
                    g_be.change_counter = cc;
                    hid_push_disconnect();
                    hid__backend_event(HID_EVT_DETACHED);
                    hid__backend_set_connected(0, HID_BACKEND_HIDAPI);
                    SDL_hid_close(g_be.hid);
                    g_be.hid = NULL;
                    g_be.last_reconnect_ms = SDL_GetTicks();
                    first_reconnect = 1;
                    if (!(g_be.cfg.flags & HID_OPEN_AUTO_RECONNECT)) {
                        break;
                    }
                }
            }
            continue;
        }
        timeouts = 0;
        {
            const uint8_t *payload = buf;
            size_t plen = (size_t)n;
            hid_raw_sample r;
            uint8_t want_id = g_be.layout.report_id;
            if (want_id != 0u) {
                if (n < 1 || buf[0] != want_id) {
                    continue;
                }
                payload = buf + 1;
                plen = (size_t)n - 1u;
            }
            hid__extract_report_sample(&g_be.layout, payload, plen, &r);
            r.device_ts_us = hid__be_now_us();
            r.flags = 0u;
            (void)hid__backend_push(&r);
        }
    }
    return 0;
}

static int SDLCALL hid_thread_joystick(void *unused) {
    (void)unused;
    while (!SDL_GetAtomicInt(&g_be.stop)) {
        hid_raw_sample r;
        int naxes;
        int nbuttons;
        int i;
        int axis_count;
        int button_count;

        SDL_UpdateJoysticks();
        if (!SDL_JoystickConnected(g_be.joy)) {
            hid_push_disconnect();
            hid__backend_event(HID_EVT_DETACHED);
            hid__backend_set_connected(0, HID_BACKEND_SDL_JOYSTICK);
            break;
        }
        memset(&r, 0, sizeof(r));
        naxes = SDL_GetNumJoystickAxes(g_be.joy);
        nbuttons = SDL_GetNumJoystickButtons(g_be.joy);
        axis_count = (int)g_be.layout.axis_count;
        if (axis_count > (int)HID_MAX_AXES) {
            axis_count = (int)HID_MAX_AXES;
        }
        if (axis_count == 0) {
            axis_count = (int)HID_MAX_AXES;
        }
        for (i = 0; i < axis_count; i++) {
            Sint16 a = (i < naxes) ? SDL_GetJoystickAxis(g_be.joy, i) : (Sint16)0;
            int32_t lmin = HID_INTERNAL_DEFAULT_LMIN;
            int32_t lmax = HID_INTERNAL_DEFAULT_LMAX;
            int64_t num;
            int64_t val;
            if (i < (int)g_be.layout.axis_count) {
                lmin = g_be.layout.axis[i].logical_min;
                lmax = g_be.layout.axis[i].logical_max;
            }
            if (lmax <= lmin) {
                lmax = lmin + 1;
            }
            num = (int64_t)((int32_t)a + 32768) * ((int64_t)lmax - (int64_t)lmin);
            val = (int64_t)lmin + (num + 32767) / 65535;
            if (val < lmin) {
                val = lmin;
            }
            if (val > lmax) {
                val = lmax;
            }
            r.axis_raw[i] = (int32_t)val;
        }
        button_count = (int)g_be.layout.button_count;
        if (button_count > 32) {
            button_count = 32;
        }
        for (i = 0; i < button_count && i < nbuttons && i < 32; i++) {
            if (SDL_GetJoystickButton(g_be.joy, i)) {
                r.buttons |= 1u << (uint32_t)i;
            }
        }
        r.axis_count = (uint8_t)axis_count;
        r.button_count = (uint8_t)button_count;
        r.flags = HID_RAW_FLAG_SYNTHETIC;
        r.device_ts_us = hid__be_now_us();
        (void)hid__backend_push(&r);
        SDL_Delay(8);
    }
    return 0;
}

int hid__be_start(const hid_report_layout *layout, uint8_t report_id, uint8_t report_len,
                  uint32_t poll_hz) {
    if (layout) {
        g_be.layout = *layout;
    } else {
        hid__default_layout(&g_be.layout);
    }
    if (report_id != 0u) {
        g_be.layout.report_id = report_id;
    }
    g_be.report_id = report_id;
    g_be.report_len = report_len;
    g_be.poll_hz = poll_hz ? poll_hz : HID_DEFAULT_POLL_HZ;

    if (g_be.backend == HID_BACKEND_HIDAPI || g_be.backend == HID_BACKEND_SDL_JOYSTICK) {
        SDL_AtomicInt *a = &g_be.stop;
        SDL_SetAtomicInt(a, 0);
        g_be.thread = SDL_CreateThread((g_be.backend == HID_BACKEND_HIDAPI) ? hid_thread_hidapi
                                                                            : hid_thread_joystick,
                                       "mt_platform_hid", NULL);
        if (!g_be.thread) {
            return -(int)MT_ERR_CONFIG;
        }
        return 0;
    }
    if (g_be.backend == HID_BACKEND_KEYBOARD || g_be.backend == HID_BACKEND_REPLAY) {
        return 0;
    }
    return -(int)MT_ERR_CONFIG;
}

void hid__be_stop(void) {
    if (g_be.thread) {
        SDL_SetAtomicInt(&g_be.stop, 1);
        SDL_WaitThread(g_be.thread, NULL);
        g_be.thread = NULL;
    }
}

void hid__be_close(void) {
    if (g_be.hid) {
        SDL_hid_close(g_be.hid);
        g_be.hid = NULL;
    }
    if (g_be.joy) {
        SDL_CloseJoystick(g_be.joy);
        g_be.joy = NULL;
    }
    g_be.backend = HID_BACKEND_AUTO;
}

int hid__be_supported(hid_backend b) {
    switch (b) {
    case HID_BACKEND_AUTO:
        return 1;
    case HID_BACKEND_HIDAPI:
        return 1;
    case HID_BACKEND_SDL_JOYSTICK:
        return g_be.sdl_joystick_inited ? 1 : 0;
    case HID_BACKEND_KEYBOARD:
        return 1;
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
    return (uint64_t)(SDL_GetTicksNS() / 1000ull);
}

int hid__be_keyboard_state(uint8_t keys[HID_KB_KEY_COUNT]) {
    const bool *st;
    if (!keys) {
        return 0;
    }
    memset(keys, 0, HID_KB_KEY_COUNT);
    st = SDL_GetKeyboardState(NULL);
    if (!st) {
        return 0;
    }
    keys[HID_KB_ROLL_L] = st[SDL_SCANCODE_A] ? 1u : 0u;
    keys[HID_KB_ROLL_R] = st[SDL_SCANCODE_D] ? 1u : 0u;
    keys[HID_KB_PITCH_FWD] = st[SDL_SCANCODE_W] ? 1u : 0u;
    keys[HID_KB_PITCH_BACK] = st[SDL_SCANCODE_S] ? 1u : 0u;
    keys[HID_KB_YAW_L] = st[SDL_SCANCODE_Q] ? 1u : 0u;
    keys[HID_KB_YAW_R] = st[SDL_SCANCODE_E] ? 1u : 0u;
    keys[HID_KB_THR_UP] = (st[SDL_SCANCODE_LSHIFT] || st[SDL_SCANCODE_RSHIFT]) ? 1u : 0u;
    keys[HID_KB_THR_DOWN] = (st[SDL_SCANCODE_LCTRL] || st[SDL_SCANCODE_RCTRL]) ? 1u : 0u;
    keys[HID_KB_SW1] = st[SDL_SCANCODE_1] ? 1u : 0u;
    keys[HID_KB_SW2] = st[SDL_SCANCODE_2] ? 1u : 0u;
    keys[HID_KB_SW3] = st[SDL_SCANCODE_3] ? 1u : 0u;
    return 1;
}

int hid__virtual_set_keys(const uint8_t keys[HID_KB_KEY_COUNT]) {
    (void)keys;
    return -1;
}
