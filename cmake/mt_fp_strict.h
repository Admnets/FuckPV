/* mt_fp_strict.h — принудительно подключается к детерминированным модулям
 * через /FI (MSVC, clang-cl) или -include (Clang, emcc).
 * Для GCC прагма не используется (GCC её не поддерживает и ругается при -Werror);
 * контракция там выключена флагом -ffp-contract=off. */
#ifndef MT_FP_STRICT_H
#define MT_FP_STRICT_H

#if defined(_MSC_VER)
#  pragma fp_contract(off)
#  if defined(__clang__)
#    pragma STDC FP_CONTRACT OFF
#  endif
#elif defined(__clang__)
#  pragma STDC FP_CONTRACT OFF
#endif

#endif /* MT_FP_STRICT_H */
