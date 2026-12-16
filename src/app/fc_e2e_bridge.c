/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_e2e_bridge.c — T-019: TCP/serial MSP-мост виртуального VCP Betaflight
 * 4.5.1 к Betaflight Configurator 10.x (только сборка MT_FC_BACKEND=betaflight).
 *
 * Мост слушает TCP (по умолчанию 127.0.0.1:5761) или serial/COM и пробрасывает
 * байты в fc_msp_rx()/fc_msp_poll(), продвигая симуляцию (core_physics) и FC
 * (fc_step, сетка 8 кГц) в реальном темпе. Для Configurator 10.x (только
 * последовательный порт) используйте пару com0com (Windows) или socat PTY
 * (Linux) — инструкция в docs/handoff/fc_sitl.md (заметка T-019).
 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "fc_bridge_io.h"
#include "fc_bridge_transport.h"
#include "fc_msp_bridge.h"
#include "mt_api/fc_sitl.h"

#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <time.h>
#endif

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static uint64_t mono_us(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    static int have_freq = 0;
    if (!have_freq) {
        if (!QueryPerformanceFrequency(&freq) || freq.QuadPart <= 0) {
            freq.QuadPart = 1;
        }
        have_freq = 1;
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    const uint64_t f = (uint64_t)freq.QuadPart;
    const uint64_t t = (uint64_t)now.QuadPart;
    return (t / f) * 1000000ull + ((t % f) * 1000000ull) / f;
#else
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0u;
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
#endif
}

static void print_usage(void) {
    printf("usage: fc_e2e_bridge [options]\n"
           "  --host ADDR       TCP listen address (default 127.0.0.1)\n"
           "  --port N          TCP port (default 5761, 0 = ephemeral)\n"
           "  --serial DEVICE   serial/COM mode instead of TCP (e.g. COM10 or /dev/ttyUSB0)\n"
           "  --baud N          serial baud rate (default 115200)\n"
           "  --seed N          master seed (default 1)\n"
           "  --arm             simulate ARM/hover (RC как hover_bf, Blackbox пишется)\n"
           "  --no-osd          disable MAX7456 OSD path\n"
           "  --no-blackbox     disable Blackbox/flash\n"
           "  --no-dshot        disable bidir DShot telemetry + RPM filter\n"
           "  --ideal-gyro      FC_GYRO_IDEAL instead of ICM42688P\n"
           "  --dump-bbl PATH   write Blackbox .bbl on exit\n"
           "  --duration SEC    stop after SEC seconds (0 = until Ctrl+C)\n"
           "  --help            show this help\n");
}

static int parse_u64(const char* s, uint64_t* out) {
    if (!s || !s[0]) return -1;
    char* end = NULL;
    const unsigned long long v = strtoull(s, &end, 0);
    if (!end || *end != '\0') return -1;
    *out = (uint64_t)v;
    return 0;
}

int main(int argc, char** argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);

    const char* host = "127.0.0.1";
    uint16_t port = 5761u;
    const char* serial_dev = NULL;
    uint32_t baud = 115200u;
    uint64_t seed = 1u;
    uint64_t duration_s = 0u;
    const char* dump_path = NULL;

    fc_msp_bridge_opts opts;
    fc_msp_bridge_opts_default(&opts);

    for (int i = 1; i < argc; i++) {
        const char* a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            print_usage();
            return 0;
        } else if (!strcmp(a, "--host") && i + 1 < argc) {
            host = argv[++i];
        } else if (!strcmp(a, "--port") && i + 1 < argc) {
            uint64_t v = 0u;
            if (parse_u64(argv[++i], &v) != 0 || v > 65535u) {
                fprintf(stderr, "invalid --port\n");
                return 2;
            }
            port = (uint16_t)v;
        } else if (!strcmp(a, "--serial") && i + 1 < argc) {
            serial_dev = argv[++i];
        } else if (!strcmp(a, "--baud") && i + 1 < argc) {
            uint64_t v = 0u;
            if (parse_u64(argv[++i], &v) != 0 || v == 0u || v > 4000000u) {
                fprintf(stderr, "invalid --baud\n");
                return 2;
            }
            baud = (uint32_t)v;
        } else if (!strcmp(a, "--seed") && i + 1 < argc) {
            if (parse_u64(argv[++i], &seed) != 0) {
                fprintf(stderr, "invalid --seed\n");
                return 2;
            }
            opts.master_seed = seed;
        } else if (!strcmp(a, "--arm")) {
            opts.arm_sim = 1u;
        } else if (!strcmp(a, "--no-osd")) {
            opts.enable_osd = 0u;
        } else if (!strcmp(a, "--no-blackbox")) {
            opts.enable_blackbox = 0u;
        } else if (!strcmp(a, "--no-dshot")) {
            opts.enable_dshot = 0u;
        } else if (!strcmp(a, "--ideal-gyro")) {
            opts.gyro_model = (uint8_t)FC_GYRO_IDEAL;
        } else if (!strcmp(a, "--dump-bbl") && i + 1 < argc) {
            dump_path = argv[++i];
        } else if (!strcmp(a, "--duration") && i + 1 < argc) {
            if (parse_u64(argv[++i], &duration_s) != 0) {
                fprintf(stderr, "invalid --duration\n");
                return 2;
            }
        } else {
            fprintf(stderr, "unknown or incomplete arg: %s\n", a);
            print_usage();
            return 2;
        }
    }

    fc_msp_bridge* bridge = fc_msp_bridge_create(&opts);
    if (!bridge) {
        fprintf(stderr, "fc_e2e_bridge: failed to create FC bridge (config/OOM)\n");
        return 1;
    }

    char err[256];
    err[0] = '\0';
    fc_transport* transport = NULL;
    if (serial_dev) {
        transport = fc_transport_serial(serial_dev, baud, err, sizeof(err));
    } else {
        uint16_t bound_port = 0u;
        transport = fc_transport_tcp_server(host, port, &bound_port, err, sizeof(err));
        if (transport) {
            port = bound_port;
            printf("fc_e2e_bridge: listening on %s:%u "
                   "(TCP, Betaflight 4.5.1, MSP API 1.46, 8 kHz, %s)\n",
                   host, (unsigned)port, opts.arm_sim ? "arm/hover" : "disarmed");
        }
    }
    if (!transport) {
        fprintf(stderr, "fc_e2e_bridge: transport error: %s\n", err[0] ? err : "unknown");
        fc_msp_bridge_destroy(bridge);
        return 1;
    }
    if (serial_dev) {
        printf("fc_e2e_bridge: serial %s @ %u baud (Betaflight 4.5.1, MSP API 1.46, 8 kHz, %s)\n",
               serial_dev, (unsigned)baud, opts.arm_sim ? "arm/hover" : "disarmed");
    }

    fc_bridge_io* io = fc_bridge_io_create(transport, bridge);
    if (!io) {
        fprintf(stderr, "fc_e2e_bridge: out of memory\n");
        fc_transport_destroy(transport);
        fc_msp_bridge_destroy(bridge);
        return 1;
    }

    (void)signal(SIGINT, on_signal);
    (void)signal(SIGTERM, on_signal);

    const uint64_t run_start_us = mono_us();
    uint64_t phase_start_us = run_start_us;
    uint64_t ticks_done = 0u;
    int exit_code = 0;

    while (!g_stop) {
        const uint64_t now = mono_us();
        if (duration_s > 0u && now - run_start_us >= duration_s * 1000000ull) break;

        const uint64_t elapsed_us = now - phase_start_us;
        const uint64_t target = (elapsed_us * 8000ull) / 1000000ull;
        if (target > ticks_done) {
            uint64_t delta = target - ticks_done;
            if (delta > 16000ull) {
                /* Догоняем после длительной паузы без многосекундного спайка. */
                ticks_done = target - 16000ull;
                delta = 16000ull;
            }
            fc_msp_bridge_step(bridge, (uint32_t)delta);
            ticks_done += delta;
            if (fc_msp_bridge_reboot_pending(bridge)) {
                printf("fc_e2e_bridge: FC reboot requested (CLI save/MSP), resetting sim\n");
                fc_msp_bridge_reboot(bridge);
                fc_bridge_io_drop_pending(io);
                ticks_done = 0u;
                phase_start_us = mono_us();
            }
        }

        const int ev = fc_bridge_io_service(io, 1);
        if (ev & FC_IO_EV_ERROR) {
            fprintf(stderr, "fc_e2e_bridge: transport error\n");
            exit_code = 1;
            break;
        }
        if (ev & FC_IO_EV_CONNECTED) {
            printf("fc_e2e_bridge: client connected (tick=%llu)\n",
                   (unsigned long long)fc_msp_bridge_tick(bridge));
        }
        if (ev & FC_IO_EV_DISCONNECTED) {
            printf("fc_e2e_bridge: client disconnected (tick=%llu)\n",
                   (unsigned long long)fc_msp_bridge_tick(bridge));
        }
    }

    fc_bridge_io_destroy(io);
    fc_transport_destroy(transport);

    if (dump_path) {
        const uint32_t sz = fc_msp_bridge_bbl_size(bridge);
        if (fc_msp_bridge_dump_bbl(bridge, dump_path) != 0) {
            fprintf(stderr, "fc_e2e_bridge: failed to write .bbl to %s\n", dump_path);
            exit_code = 1;
        } else {
            printf("fc_e2e_bridge: wrote %u bytes of Blackbox log to %s\n",
                   (unsigned)sz, dump_path);
        }
    }

    fc_msp_bridge_destroy(bridge);
    return exit_code;
}
