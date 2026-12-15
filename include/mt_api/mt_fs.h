/* include/mt_api/mt_fs.h — виртуальная файловая система (только платформа/app). */
#ifndef MT_API_MT_FS_H
#define MT_API_MT_FS_H

#include <stdint.h>
#include <stddef.h>
#include "mt_api/mt_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct mt_file mt_file;

mt_status mt_fs_read_all(const char* path, void* buf, size_t cap, size_t* out_size);
mt_status mt_fs_write_all(const char* path, const void* data, size_t size);
int       mt_fs_exists(const char* path);

#ifdef __cplusplus
}
#endif

#endif /* MT_API_MT_FS_H */
