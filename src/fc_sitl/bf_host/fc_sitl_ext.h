/* SPDX-License-Identifier: GPL-3.0-or-later */
/* fc_sitl_ext.h — T-147: приватные точки расширения fc_sitl для mt_app.
 *
 * 1) fc_msp_service() — фоновая обработка MSP/CLI в Betaflight host-HAL без
 *    тика симуляции (когда окно/симуляция на паузе, неактивны или свёрнуты):
 *    TCP-мост должен отвечать Configurator'у независимо от рендера и фокуса.
 * 2) fc_nvm_backend / fc_nvm_set_backend() — хранилище NVM BF Configurator
 *    (сериализованный снимок PG-реестра). Без зарегистрированного backend'а
 *    fc_sitl держит снимок в памяти процесса (переживает fc_reset/reboot, но
 *    не перезапуск приложения); mt_app регистрирует файловый backend в
 *    workspace (settings_bf_nvm.bin рядом с settings_ui.json).
 *
 * Заголовок приватный (src/fc_sitl/bf_host), входят только наши модули;
 * публичный контракт include/mt_api/fc_sitl.h не меняется.
 */
#ifndef FC_SITL_EXT_H
#define FC_SITL_EXT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct fc_ctx;

/* Обслуживает VCP MSP/CLI (аналог TASK_SERIAL) один шаг без fc_step().
 * Возвращает 1, если после обслуживания FC запросил reboot (CLI save /
 * MSP reboot), иначе 0. */
int fc_msp_service(struct fc_ctx *fc);

typedef struct {
    void *user;
    /* Прочитать сохранённый снимок NVM: 1 — прочитано, 0 — нет данных,
     * <0 — ошибка. */
    int (*load)(void *user, uint8_t *out, size_t cap, size_t *out_len);
    /* Записать снимок NVM: 0 — успех, <0 — ошибка. */
    int (*store)(void *user, const uint8_t *data, size_t len);
} fc_nvm_backend;

/* Регистрирует backend хранилища (NULL или пустые колбэки — только память
 * процесса). Вызывать до fc_create(). */
void fc_nvm_set_backend(const fc_nvm_backend *be);

/* Доступ к NVM снимку для host-HAL (реализация в fc_betaflight.c). */
int fc_nvm_load(uint8_t *out, size_t cap, size_t *out_len);
int fc_nvm_store(const uint8_t *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* FC_SITL_EXT_H */
