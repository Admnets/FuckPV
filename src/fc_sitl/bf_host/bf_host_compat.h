/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bf_host_compat.h — совместимость host-сборки fc_sitl_bf (MinGW/GCC/clang-cl).
 * Подключается через -include/-FI только для fc_sitl_bf, не для фасада. */
#ifndef FC_SITL_BF_HOST_COMPAT_H
#define FC_SITL_BF_HOST_COMPAT_H

#include <stddef.h>

/* glibc/MinGW: ffs() объявлен в <strings.h>; upstream core.c его не включает. */
extern int ffs(int);
/* MinGW: strcasestr не объявлен в <string.h> (GNU-расширение upstream CLI). */
char *strcasestr(const char *haystack, const char *needle);

#if defined(_MSC_VER) && defined(_WIN32)
/* T-017: MSVC/clang-cl CRT не объявляет POSIX-функции; реализации — в
 * fc_host.c (патч 0021) для ffs/strtok_r, strcasecmp/strncasecmp/strcasestr —
 * в upstream common/string_light.c. */
int strcasecmp(const char *s1, const char *s2);
int strncasecmp(const char *s1, const char *s2, size_t n);
char *strtok_r(char *str, const char *delim, char **saveptr);
#endif

#endif /* FC_SITL_BF_HOST_COMPAT_H */
