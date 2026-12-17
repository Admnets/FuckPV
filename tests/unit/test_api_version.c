/* test_api_version.c — контракт версии публичного API (ADR-030 §6). */
#include "mt_api/mt_api.h"
#include <stdio.h>
#include <string.h>

_Static_assert(MT_API_VERSION == 0x0110u, "MT_API_VERSION must be 0x0110");
_Static_assert(MT_API_CONTRACT_VERSION == MT_API_VERSION,
               "MT_API_CONTRACT_VERSION must equal MT_API_VERSION");

int main(void) {
    int fails = 0;
    const char* ver = mt_api_version_string();
    unsigned api_version = (unsigned)MT_API_VERSION;
    if (ver == NULL) {
        printf("FAIL: mt_api_version_string() returned NULL\n");
        fails++;
    } else if (strcmp(ver, "1.1") != 0) {
        printf("FAIL: mt_api_version_string() = \"%s\", expected \"1.1\"\n", ver);
        fails++;
    }
    if (api_version != 0x0110u) {
        printf("FAIL: MT_API_VERSION = 0x%04x, expected 0x0110\n", api_version);
        fails++;
    }
    if (fails != 0) {
        printf("test_api_version: %d failure(s)\n", fails);
        return 1;
    }
    printf("test_api_version: OK (mt_api_version_string=\"%s\", MT_API_VERSION=0x%04x)\n",
           ver, api_version);
    return 0;
}
