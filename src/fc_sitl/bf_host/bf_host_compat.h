/* SPDX-License-Identifier: GPL-3.0-or-later */
/* bf_host_compat.h — совместимость host-сборки fc_sitl_bf (MinGW/GCC).
 * Подключается через -include только для fc_sitl_bf, не для фасада. */
#ifndef FC_SITL_BF_HOST_COMPAT_H
#define FC_SITL_BF_HOST_COMPAT_H

/* glibc/MinGW: ffs() объявлен в <strings.h>; upstream core.c его не включает. */
extern int ffs(int);
/* MinGW: strcasestr не объявлен в <string.h> (GNU-расширение upstream CLI). */
char *strcasestr(const char *haystack, const char *needle);

#endif
