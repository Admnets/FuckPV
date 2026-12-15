/* rr_internal.h — private helpers shared by src/render CPU path (not public API). */
#ifndef RR_INTERNAL_H
#define RR_INTERNAL_H

#include <stddef.h>
#include <stdint.h>

void rr__set_error(const char* fmt, ...);
void rr__clear_error(void);
const char* rr__get_error(void);

#endif /* RR_INTERNAL_H */
