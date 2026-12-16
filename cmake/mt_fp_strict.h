/* mt_fp_strict.h — принудительно подключается к детерминированным модулям
 * через /FI (MSVC, clang-cl) или -include (Clang, emcc).
 * Для GCC прагма не используется (GCC её не поддерживает и ругается при -Werror);
 * контракция там выключена флагом -ffp-contract=off.
 * T-017: clang-cl не поддерживает MSVC-прагму `#pragma fp_contract`; для него
 * (__clang__) используется стандартная `#pragma STDC FP_CONTRACT OFF`. */
#ifndef MT_FP_STRICT_H
#define MT_FP_STRICT_H

#if defined(_MSC_VER) && !defined(__clang__)
#  pragma fp_contract(off)
#elif defined(__clang__)
#  pragma STDC FP_CONTRACT OFF
#endif

#endif /* MT_FP_STRICT_H */
