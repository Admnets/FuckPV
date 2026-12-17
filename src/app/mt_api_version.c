/* mt_api_version.c — строка версии публичного контракта mt_api (ADR-030 §6).
 * Детерминированная константа: без зависимостей, аллокаций и времени; C17.
 */
#include "mt_api/mt_api.h"

const char* mt_api_version_string(void) {
    return "1.1";
}
