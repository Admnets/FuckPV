/* pt_codec.c — кодеки DShot / Bidirectional DShot / eRPM / EDT / GCR.
 * Сверено с Betaflight master (dshot.h, dshot.c) и bluejay_emulation.md §3–§4.
 */
#include "pt_internal.h"

uint16_t pt_dshot_crc4(uint16_t value12, uint8_t bidirectional) {
    uint16_t v = (uint16_t)(value12 & 0x0FFFu);
    uint16_t crc = (uint16_t)(v ^ (v >> 4) ^ (v >> 8));
    crc &= 0x0Fu;
    if (bidirectional) crc = (uint16_t)((~crc) & 0x0Fu);
    return crc;
}

uint16_t pt_dshot_encode(uint16_t value12, uint8_t telem_req, uint8_t bidirectional) {
    uint16_t thr = (uint16_t)(value12 & 0x07FFu);
    uint16_t telem = (uint16_t)(telem_req & 1u);
    uint16_t val12 = (uint16_t)((thr << 1) | telem);
    uint16_t crc = pt_dshot_crc4(val12, bidirectional);
    return (uint16_t)((thr << 5) | (telem << 4) | crc);
}

mt_status pt_dshot_decode(uint16_t frame, uint8_t bidirectional,
                          uint16_t* value12, uint8_t* telem_req) {
    uint16_t thr = (uint16_t)((frame >> 5) & 0x07FFu);
    uint16_t telem = (uint16_t)((frame >> 4) & 1u);
    uint16_t val12 = (uint16_t)((thr << 1) | telem);
    uint16_t crc_rx = (uint16_t)(frame & 0x0Fu);
    uint16_t crc_calc = pt_dshot_crc4(val12, bidirectional);
    if (crc_calc != crc_rx) return MT_ERR_INVALID;
    if (value12) *value12 = thr;
    if (telem_req) *telem_req = (uint8_t)telem;
    return MT_OK;
}

uint16_t pt_telemetry_encode_erpm(uint32_t erpm) {
    if (erpm == 0u) return (uint16_t)PT_TELEM_ERPM_INVALID;
    /* period_us = 60e6 / erpm с округлением */
    uint32_t period = (60000000u + erpm / 2u) / erpm;
    if (period == 0u) return (uint16_t)PT_TELEM_ERPM_INVALID;
    uint32_t mant = period;
    uint32_t e = 0u;
    while (mant > 511u && e < 7u) {
        mant = (mant + 1u) >> 1;
        e++;
    }
    if (mant > 511u) {
        mant = 511u;
    }
    return (uint16_t)((e << 9) | (mant & 0x1FFu));
}

uint32_t pt_telemetry_decode_erpm(uint16_t field12) {
    uint16_t f = (uint16_t)(field12 & 0x0FFFu);
    if (f == (uint16_t)PT_TELEM_ERPM_INVALID) return 0u;
    uint32_t mant = (uint32_t)(f & 0x1FFu);
    uint32_t e = (uint32_t)((f >> 9) & 0x7u);
    uint32_t period = mant << e;
    if (period == 0u) return 0u;
    return 60000000u / period;
}

uint16_t pt_telemetry_frame16(uint16_t field12) {
    uint16_t v = (uint16_t)(field12 & 0x0FFFu);
    uint16_t crc = pt_dshot_crc4(v, 0u);
    return (uint16_t)((v << 4) | crc);
}

uint16_t pt_telemetry_edt_field(uint8_t edt_type, uint8_t value) {
    return (uint16_t)(((uint16_t)(edt_type & 0x0Fu) << 8) | (uint16_t)value);
}

/* ---------- 4b/5b GCR ---------- */
static const uint8_t GCR_ENC[16] = {
    0x19u, 0x1Bu, 0x12u, 0x13u, 0x1Du, 0x15u, 0x16u, 0x17u,
    0x1Au, 0x09u, 0x0Au, 0x0Bu, 0x1Eu, 0x0Du, 0x0Eu, 0x0Fu
};

static uint8_t gcr_decode5(uint32_t code) {
    for (uint8_t i = 0; i < 16u; i++) {
        if (GCR_ENC[i] == (uint8_t)code) return i;
    }
    return 0u;
}

uint32_t pt_gcr_encode(uint16_t value16) {
    uint32_t out = 0u;
    for (int i = 0; i < 4; i++) {
        uint32_t nib = ((uint32_t)value16 >> (4 * i)) & 0xFu;
        out |= ((uint32_t)GCR_ENC[nib]) << (5 * i);
    }
    return out;
}

uint16_t pt_gcr_decode(uint32_t gcr20) {
    uint32_t val = 0u;
    for (int i = 0; i < 4; i++) {
        uint32_t code = (gcr20 >> (5 * i)) & 0x1Fu;
        uint8_t nib = gcr_decode5(code);
        val |= ((uint32_t)nib) << (4 * i);
    }
    return (uint16_t)(val & 0xFFFFu);
}

uint32_t pt_gcr_wire_encode(uint16_t value16) {
    uint32_t gcr = pt_gcr_encode(value16);
    uint32_t wire = 0u;
    uint32_t prev = 0u;            /* ведущий 0 */
    wire = (wire << 1) | prev;
    for (int i = 19; i >= 0; i--) {
        uint32_t d = (gcr >> i) & 1u;
        if (d) prev ^= 1u;
        wire = (wire << 1) | prev;
    }
    return wire & 0x1FFFFFu;
}

uint16_t pt_gcr_wire_decode(uint32_t wire21) {
    uint32_t w = wire21 & 0x1FFFFFu;
    uint32_t prev = (w >> 20) & 1u;   /* ведущий бит */
    uint32_t gcr = 0u;
    for (int i = 19; i >= 0; i--) {
        uint32_t cur = (w >> i) & 1u;
        uint32_t data = cur ^ prev;
        gcr |= data << i;
        prev = cur;
    }
    return pt_gcr_decode(gcr);
}

float pt_erpm_to_rpm(float erpm, uint8_t pole_pairs) {
    if (pole_pairs == 0u) return 0.0f;
    return erpm / (float)pole_pairs;
}
