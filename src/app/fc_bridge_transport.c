/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_bridge_transport.c — T-019: TCP/serial транспорт MSP-моста.
 * Linux: POSIX sockets + termios; Windows: Winsock2 (ws2_32) + Win32 COM.
 */
#ifndef _WIN32
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#endif
#include "fc_bridge_transport.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET bridge_sock_t;
typedef int bridge_socklen_t;
#define BRIDGE_SOCK_INVALID INVALID_SOCKET
#define BRIDGE_SOCK_CLOSE(fd) closesocket(fd)
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>
typedef int bridge_sock_t;
typedef socklen_t bridge_socklen_t;
#define BRIDGE_SOCK_INVALID (-1)
#define BRIDGE_SOCK_CLOSE(fd) close(fd)
#endif

#define FC_TRANSPORT_TCP    0
#define FC_TRANSPORT_SERIAL 1

struct fc_transport {
    int kind;
    int connected;
    bridge_sock_t listen_fd;
    bridge_sock_t client_fd;
#ifdef _WIN32
    HANDLE serial_handle;
#else
    int serial_fd;
#endif
};

static void tr_set_err(char* err, size_t err_cap, const char* msg) {
    if (!err || err_cap == 0u) return;
    size_t n = strlen(msg);
    if (n >= err_cap) n = err_cap - 1u;
    memcpy(err, msg, n);
    err[n] = '\0';
}

#ifdef _WIN32
static int g_wsa_ready = 0;

static int wsa_ensure(char* err, size_t err_cap) {
    if (g_wsa_ready) return 0;
    WSADATA wsa;
    const int rc = WSAStartup(MAKEWORD(2, 2), &wsa);
    if (rc != 0) {
        tr_set_err(err, err_cap, "WSAStartup failed");
        return -1;
    }
    g_wsa_ready = 1;
    return 0;
}

static int sock_would_block(void) {
    const int e = WSAGetLastError();
    return (e == WSAEWOULDBLOCK || e == WSAEINTR) ? 1 : 0;
}
#else
static int sock_would_block(void) {
    return (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) ? 1 : 0;
}
#endif

static int sock_set_nonblocking(bridge_sock_t fd) {
#ifdef _WIN32
    u_long mode = 1;
    return ioctlsocket(fd, FIONBIO, &mode) == 0 ? 0 : -1;
#else
    const int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0) return -1;
    return fcntl(fd, F_SETFL, fl | O_NONBLOCK) >= 0 ? 0 : -1;
#endif
}

/* T-102: MSP — малые запросы/ответы; отключаем алгоритм Нагла, иначе
 * разбитый на части кадр может задерживаться до ACK (Linux delayed ACK). */
static void sock_set_nodelay(bridge_sock_t fd) {
    const int one = 1;
#ifdef _WIN32
    (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY,
                     (const char*)&one, (bridge_socklen_t)sizeof(one));
#else
    (void)setsockopt(fd, IPPROTO_TCP, TCP_NODELAY,
                     (const void*)&one, (bridge_socklen_t)sizeof(one));
#endif
}

static void tcp_close_client(fc_transport* t) {
    if (t->client_fd != BRIDGE_SOCK_INVALID) {
        BRIDGE_SOCK_CLOSE(t->client_fd);
        t->client_fd = BRIDGE_SOCK_INVALID;
    }
    t->connected = 0;
}

fc_transport* fc_transport_tcp_server(const char* host, uint16_t port,
                                      uint16_t* bound_port,
                                      char* err, size_t err_cap) {
    if (bound_port) *bound_port = 0u;
    if (err && err_cap) err[0] = '\0';
    if (!host || host[0] == '\0') host = "127.0.0.1";
#ifdef _WIN32
    if (wsa_ensure(err, err_cap) != 0) return NULL;
#endif
    fc_transport* t = (fc_transport*)malloc(sizeof(*t));
    if (!t) {
        tr_set_err(err, err_cap, "out of memory");
        return NULL;
    }
    memset(t, 0, sizeof(*t));
    t->kind = FC_TRANSPORT_TCP;
    t->listen_fd = BRIDGE_SOCK_INVALID;
    t->client_fd = BRIDGE_SOCK_INVALID;
#ifdef _WIN32
    t->serial_handle = INVALID_HANDLE_VALUE;
#else
    t->serial_fd = -1;
#endif

    const bridge_sock_t fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd == BRIDGE_SOCK_INVALID) {
        tr_set_err(err, err_cap, "socket() failed");
        fc_transport_destroy(t);
        return NULL;
    }
    {
        const int one = 1;
#ifdef _WIN32
        /* T-102: на Windows SO_REUSEADDR позволяет второму сокету занять уже
         * занятый порт (конфликт не детектируется). SO_EXCLUSIVEADDRUSE даёт
         * bind fail при занятом порте и корректный перезапуск после close. */
        (void)setsockopt(fd, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                         (const char*)&one, (bridge_socklen_t)sizeof(one));
#else
        (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR,
                         (const char*)&one, (bridge_socklen_t)sizeof(one));
#endif
    }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
#ifdef _WIN32
    if (InetPtonA(AF_INET, host, &sa.sin_addr) != 1) {
        tr_set_err(err, err_cap, "invalid IPv4 bind address");
        BRIDGE_SOCK_CLOSE(fd);
        fc_transport_destroy(t);
        return NULL;
    }
#else
    if (inet_pton(AF_INET, host, &sa.sin_addr) != 1) {
        tr_set_err(err, err_cap, "invalid IPv4 bind address");
        BRIDGE_SOCK_CLOSE(fd);
        fc_transport_destroy(t);
        return NULL;
    }
#endif
    if (bind(fd, (struct sockaddr*)&sa, (bridge_socklen_t)sizeof(sa)) != 0) {
        tr_set_err(err, err_cap, "bind() failed (port busy?)");
        BRIDGE_SOCK_CLOSE(fd);
        fc_transport_destroy(t);
        return NULL;
    }
    if (listen(fd, 4) != 0) {
        tr_set_err(err, err_cap, "listen() failed");
        BRIDGE_SOCK_CLOSE(fd);
        fc_transport_destroy(t);
        return NULL;
    }
    if (sock_set_nonblocking(fd) != 0) {
        tr_set_err(err, err_cap, "cannot set non-blocking mode");
        BRIDGE_SOCK_CLOSE(fd);
        fc_transport_destroy(t);
        return NULL;
    }
    {
        struct sockaddr_in actual;
        memset(&actual, 0, sizeof(actual));
        bridge_socklen_t alen = (bridge_socklen_t)sizeof(actual);
        if (getsockname(fd, (struct sockaddr*)&actual, &alen) == 0) {
            if (bound_port) *bound_port = ntohs(actual.sin_port);
        } else if (bound_port) {
            *bound_port = port;
        }
    }
    t->listen_fd = fd;
    return t;
}

#ifndef _WIN32
static speed_t serial_speed(uint32_t baud) {
    switch (baud) {
        case 9600u:   return B9600;
        case 19200u:  return B19200;
        case 38400u:  return B38400;
        case 57600u:  return B57600;
#ifdef B115200
        case 115200u: return B115200;
#endif
#ifdef B230400
        case 230400u: return B230400;
#endif
        default:      return (speed_t)0;
    }
}
#endif

fc_transport* fc_transport_serial(const char* device, uint32_t baud,
                                  char* err, size_t err_cap) {
    if (err && err_cap) err[0] = '\0';
    if (!device || device[0] == '\0') {
        tr_set_err(err, err_cap, "empty serial device");
        return NULL;
    }
    if (baud == 0u) baud = 115200u;
    fc_transport* t = (fc_transport*)malloc(sizeof(*t));
    if (!t) {
        tr_set_err(err, err_cap, "out of memory");
        return NULL;
    }
    memset(t, 0, sizeof(*t));
    t->kind = FC_TRANSPORT_SERIAL;
    t->listen_fd = BRIDGE_SOCK_INVALID;
    t->client_fd = BRIDGE_SOCK_INVALID;
#ifdef _WIN32
    t->serial_handle = INVALID_HANDLE_VALUE;
    char full[512];
    if (device[0] == '\\' && device[1] == '\\') {
        snprintf(full, sizeof(full), "%s", device);
    } else {
        snprintf(full, sizeof(full), "\\\\.\\%s", device);
    }
    HANDLE h = CreateFileA(full, GENERIC_READ | GENERIC_WRITE, 0u, NULL,
                           OPEN_EXISTING, 0u, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        tr_set_err(err, err_cap, "cannot open COM port");
        fc_transport_destroy(t);
        return NULL;
    }
    (void)SetupComm(h, 4096u, 4096u);
    DCB dcb;
    memset(&dcb, 0, sizeof(dcb));
    dcb.DCBlength = (DWORD)sizeof(dcb);
    if (!GetCommState(h, &dcb)) {
        tr_set_err(err, err_cap, "GetCommState failed");
        CloseHandle(h);
        fc_transport_destroy(t);
        return NULL;
    }
    dcb.BaudRate = (DWORD)baud;
    dcb.ByteSize = 8u;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = FALSE;
    dcb.fOutxDsrFlow = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    dcb.fOutX = FALSE;
    dcb.fInX = FALSE;
    if (!SetCommState(h, &dcb)) {
        tr_set_err(err, err_cap, "SetCommState failed");
        CloseHandle(h);
        fc_transport_destroy(t);
        return NULL;
    }
    COMMTIMEOUTS ct;
    memset(&ct, 0, sizeof(ct));
    ct.ReadIntervalTimeout = MAXDWORD;
    ct.ReadTotalTimeoutMultiplier = 0u;
    ct.ReadTotalTimeoutConstant = 0u;
    ct.WriteTotalTimeoutMultiplier = 0u;
    ct.WriteTotalTimeoutConstant = 100u;
    (void)SetCommTimeouts(h, &ct);
    t->serial_handle = h;
    t->connected = 1;
    return t;
#else
    if (serial_speed(baud) == (speed_t)0) {
        tr_set_err(err, err_cap, "unsupported baud rate");
        fc_transport_destroy(t);
        return NULL;
    }
    const int fd = open(device, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        tr_set_err(err, err_cap, "cannot open serial device");
        fc_transport_destroy(t);
        return NULL;
    }
    struct termios tio;
    memset(&tio, 0, sizeof(tio));
    if (tcgetattr(fd, &tio) != 0) {
        tr_set_err(err, err_cap, "tcgetattr failed");
        close(fd);
        fc_transport_destroy(t);
        return NULL;
    }
    tio.c_iflag &= (tcflag_t)~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR |
                               IGNCR | ICRNL | IXON | IXOFF | IXANY);
    tio.c_oflag &= (tcflag_t)~OPOST;
    tio.c_lflag &= (tcflag_t)~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    tio.c_cflag &= (tcflag_t)~(CSIZE | PARENB | PARODD);
    tio.c_cflag |= (CS8 | CREAD | CLOCAL);
    tio.c_cc[VMIN] = 0;
    tio.c_cc[VTIME] = 0;
    const speed_t sp = serial_speed(baud);
    (void)cfsetispeed(&tio, sp);
    (void)cfsetospeed(&tio, sp);
    if (tcsetattr(fd, TCSANOW, &tio) != 0) {
        tr_set_err(err, err_cap, "tcsetattr failed");
        close(fd);
        fc_transport_destroy(t);
        return NULL;
    }
    t->serial_fd = fd;
    t->connected = 1;
    return t;
#endif
}

void fc_transport_destroy(fc_transport* t) {
    if (!t) return;
    if (t->kind == FC_TRANSPORT_TCP) {
        tcp_close_client(t);
        if (t->listen_fd != BRIDGE_SOCK_INVALID) {
            BRIDGE_SOCK_CLOSE(t->listen_fd);
            t->listen_fd = BRIDGE_SOCK_INVALID;
        }
    } else {
#ifdef _WIN32
        if (t->serial_handle != INVALID_HANDLE_VALUE) {
            CloseHandle(t->serial_handle);
            t->serial_handle = INVALID_HANDLE_VALUE;
        }
#else
        if (t->serial_fd >= 0) {
            close(t->serial_fd);
            t->serial_fd = -1;
        }
#endif
    }
    free(t);
}

int fc_transport_connected(const fc_transport* t) {
    if (!t) return 0;
    return t->connected ? 1 : 0;
}

int fc_transport_wait(fc_transport* t, int timeout_ms) {
    if (!t) return FC_TRANSPORT_ERROR;
    if (timeout_ms < 0) timeout_ms = 0;
    if (t->kind == FC_TRANSPORT_TCP) {
        const bridge_sock_t target = t->connected ? t->client_fd : t->listen_fd;
        if (target == BRIDGE_SOCK_INVALID) return FC_TRANSPORT_ERROR;
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(target, &rfds);
        struct timeval tv;
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
#ifdef _WIN32
        const int n = select(0, &rfds, NULL, NULL, &tv);
#else
        const int n = select((int)(target + 1), &rfds, NULL, NULL, &tv);
#endif
        if (n < 0) {
#ifndef _WIN32
            if (errno == EINTR) return FC_TRANSPORT_TIMEOUT;
#endif
            return FC_TRANSPORT_ERROR;
        }
        if (n == 0 || !FD_ISSET(target, &rfds)) return FC_TRANSPORT_TIMEOUT;
        if (!t->connected) {
            struct sockaddr_in ca;
            memset(&ca, 0, sizeof(ca));
            bridge_socklen_t clen = (bridge_socklen_t)sizeof(ca);
            bridge_sock_t c = accept(t->listen_fd, (struct sockaddr*)&ca, &clen);
            if (c == BRIDGE_SOCK_INVALID) {
                if (sock_would_block()) return FC_TRANSPORT_TIMEOUT;
                return FC_TRANSPORT_ERROR;
            }
            if (sock_set_nonblocking(c) != 0) {
                BRIDGE_SOCK_CLOSE(c);
                return FC_TRANSPORT_ERROR;
            }
            sock_set_nodelay(c);
            tcp_close_client(t);
            t->client_fd = c;
            t->connected = 1;
            return FC_TRANSPORT_ACCEPTED;
        }
        return FC_TRANSPORT_EVENT;
    }
#ifdef _WIN32
    if (t->serial_handle == INVALID_HANDLE_VALUE) return FC_TRANSPORT_ERROR;
    Sleep((DWORD)(timeout_ms > 0 ? timeout_ms : 1));
    return FC_TRANSPORT_EVENT;
#else
    if (t->serial_fd < 0) return FC_TRANSPORT_ERROR;
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(t->serial_fd, &rfds);
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    const int n = select(t->serial_fd + 1, &rfds, NULL, NULL, &tv);
    if (n < 0) {
        if (errno == EINTR) return FC_TRANSPORT_TIMEOUT;
        return FC_TRANSPORT_ERROR;
    }
    return (n > 0 && FD_ISSET(t->serial_fd, &rfds)) ? FC_TRANSPORT_EVENT
                                                    : FC_TRANSPORT_TIMEOUT;
#endif
}

int fc_transport_read(fc_transport* t, uint8_t* buf, size_t cap, size_t* got) {
    if (!t || !buf || !got) return FC_TRANSPORT_ERROR;
    *got = 0u;
    if (!t->connected) return 0;
    if (cap == 0u) return 0;
    if (t->kind == FC_TRANSPORT_TCP) {
        if (cap > 65536u) cap = 65536u;
        const int n = recv(t->client_fd, (char*)buf, (int)cap, 0);
        if (n > 0) {
            *got = (size_t)n;
            return 1;
        }
        if (n == 0) {
            tcp_close_client(t);
            return -1;
        }
        if (sock_would_block()) return 0;
        tcp_close_client(t);
        return -1;
    }
#ifdef _WIN32
    if (t->serial_handle == INVALID_HANDLE_VALUE) return -1;
    if (cap > 4096u) cap = 4096u;
    DWORD n = 0u;
    if (ReadFile(t->serial_handle, buf, (DWORD)cap, &n, NULL)) {
        if (n > 0u) {
            *got = (size_t)n;
            return 1;
        }
        return 0;
    }
    if (GetLastError() == ERROR_IO_PENDING) return 0;
    return -1;
#else
    if (t->serial_fd < 0) return -1;
    if (cap > 4096u) cap = 4096u;
    const ssize_t n = read(t->serial_fd, buf, cap);
    if (n > 0) {
        *got = (size_t)n;
        return 1;
    }
    if (n < 0 && sock_would_block()) return 0;
    if (n == 0) return 0;
    return -1;
#endif
}

int fc_transport_write(fc_transport* t, const uint8_t* buf, size_t len, size_t* sent) {
    if (!t || !buf || !sent) return FC_TRANSPORT_ERROR;
    *sent = 0u;
    if (!t->connected) return 0;
    if (len == 0u) return 0;
    if (t->kind == FC_TRANSPORT_TCP) {
        if (len > 65536u) len = 65536u;
        const int n = send(t->client_fd, (const char*)buf, (int)len, 0);
        if (n > 0) {
            *sent = (size_t)n;
            return 1;
        }
        if (n == 0) return 0;
        if (sock_would_block()) return 0;
        tcp_close_client(t);
        return -1;
    }
#ifdef _WIN32
    if (t->serial_handle == INVALID_HANDLE_VALUE) return -1;
    DWORD n = 0u;
    if (WriteFile(t->serial_handle, buf, (DWORD)len, &n, NULL)) {
        if (n > 0u) {
            *sent = (size_t)n;
            return 1;
        }
        return 0;
    }
    if (GetLastError() == ERROR_IO_PENDING) return 0;
    return -1;
#else
    if (t->serial_fd < 0) return -1;
    const ssize_t n = write(t->serial_fd, buf, len);
    if (n > 0) {
        *sent = (size_t)n;
        return 1;
    }
    if (n < 0 && sock_would_block()) return 0;
    return (n == 0) ? 0 : -1;
#endif
}
