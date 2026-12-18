/* platform_hid_parse.c — HID report descriptor parser, report extraction,
 * раскладка EdgeTX Classic по умолчанию (T-073).
 *
 * Чистые функции без аллокаций и без libm. Используются и ядром, и
 * desktop-бэкендом (поток опроса), см. platform_hid_internal.h.
 */
#include "platform_hid_internal.h"

#include <string.h>

static int32_t hid_sign_extend(uint32_t v, int bytes) {
    if (bytes == 1) {
        return (int32_t)(int8_t)(uint8_t)v;
    }
    if (bytes == 2) {
        return (int32_t)(int16_t)(uint16_t)v;
    }
    if (bytes == 4) {
        return (int32_t)v;
    }
    return (int32_t)v;
}

void hid__default_layout(hid_report_layout *l) {
    int i;
    if (!l) {
        return;
    }
    memset(l, 0, sizeof(*l));
    l->report_id = 0;
    l->axis_count = HID_MAX_AXES;
    l->button_offset = 0;
    l->button_count = 24;
    /* EdgeTX Classic: 24 кнопки (3 байта) + 8 осей uint16 0..2047 → 19 Б. */
    for (i = 0; i < (int)HID_MAX_AXES; i++) {
        l->axis[i].usage = (uint16_t)(0x30 + i); /* X,Y,Z,Rx,Ry,Rz,Slider,Dial */
        l->axis[i].bit_offset = (uint16_t)(24 + i * 16);
        l->axis[i].bit_size = 16;
        l->axis[i].flags = 0;
        l->axis[i].logical_min = HID_INTERNAL_DEFAULT_LMIN;
        l->axis[i].logical_max = HID_INTERNAL_DEFAULT_LMAX;
    }
}

int hid__parse_report_descriptor(const uint8_t *desc, size_t len, hid_report_layout *out) {
    size_t pos = 0;
    uint32_t usage_page = 0;
    int32_t logical_min = 0;
    int32_t logical_max = 0;
    uint32_t report_size = 0;
    uint32_t report_count = 0;
    uint32_t report_id = 0;
    uint32_t bit_offset = 0;
    uint16_t local_usages[32];
    int local_usage_count = 0;
    uint32_t usage_min = 0, usage_max = 0;
    int have_usage_range = 0;
    int have_input = 0;
    int have_signed_usage_page = 0;

    if (!desc || !out || len == 0) {
        return -1;
    }
    memset(out, 0, sizeof(*out));
    out->button_offset = 0xFF;

    while (pos < len) {
        uint8_t b;
        int size;
        uint32_t u = 0;
        int32_t s = 0;
        int type, tag;
        size_t i;

        b = desc[pos++];
        if (b == 0xFEu) {
            /* Long item: [0xFE][data_size][long_tag][data...]. */
            uint8_t dsize;
            if (pos + 2 > len) {
                return -1;
            }
            dsize = desc[pos];
            pos += 2;
            if (pos + dsize > len) {
                return -1;
            }
            pos += dsize;
            continue;
        }
        size = (int)(b & 0x03u);
        if (size == 3) {
            size = 4;
        }
        if (pos + (size_t)size > len) {
            return -1;
        }
        for (i = 0; i < (size_t)size; i++) {
            u |= (uint32_t)desc[pos + i] << (8 * (uint32_t)i);
        }
        s = hid_sign_extend(u, size);
        pos += (size_t)size;
        type = (int)((b >> 2) & 0x03u);
        tag = (int)((b >> 4) & 0x0Fu);

        if (type == 1) {
            /* Global items. */
            switch (tag) {
            case 0: /* Usage Page */
                usage_page = u & 0xFFFFu;
                break;
            case 1: /* Logical Minimum */
                logical_min = s;
                break;
            case 2: /* Logical Maximum */
                logical_max = s;
                break;
            case 7: /* Report Size */
                report_size = u & 0xFFFFFFFFu;
                break;
            case 8: /* Report ID */
                report_id = u & 0xFFu;
                break;
            case 9: /* Report Count */
                report_count = u & 0xFFFFFFFFu;
                break;
            default:
                break;
            }
            continue;
        }
        if (type == 2) {
            /* Local items. */
            switch (tag) {
            case 0: /* Usage */
                if (local_usage_count < (int)(sizeof(local_usages) / sizeof(local_usages[0]))) {
                    local_usages[local_usage_count++] = (uint16_t)(u & 0xFFFFu);
                }
                break;
            case 1: /* Usage Minimum */
                usage_min = u & 0xFFFFu;
                have_usage_range = 1;
                break;
            case 2: /* Usage Maximum */
                usage_max = u & 0xFFFFu;
                have_usage_range = 1;
                break;
            default:
                break;
            }
            continue;
        }
        if (type != 0) {
            continue;
        }

        /* Main items. */
        if (tag == 8 || tag == 9 || tag == 11) { /* Input / Output / Feature */
            int is_input = (tag == 8);
            int is_const = (int)(u & 0x01u);
            int is_var = (int)((u >> 1) & 0x01u);
            int is_rel = (int)((u >> 2) & 0x01u);
            uint32_t total_bits;

            if (report_size > 32u) {
                return -1;
            }
            if (report_count > 1024u) {
                return -1;
            }
            total_bits = report_size * report_count;
            if ((uint64_t)bit_offset + (uint64_t)total_bits > 0xFFFFu) {
                return -1;
            }
            if (is_input && !is_const && is_var) {
                uint32_t k;
                if (local_usage_count > 0 || have_usage_range) {
                    have_signed_usage_page = 1;
                }
                for (k = 0; k < report_count; k++) {
                    uint32_t usage = 0;
                    int have_use = 0;
                    uint32_t field_bit = bit_offset + k * report_size;
                    if ((int)k < local_usage_count) {
                        usage = local_usages[k];
                        have_use = 1;
                    } else if (have_usage_range && usage_min <= usage_max) {
                        usage = usage_min + k;
                        have_use = 1;
                    } else if (local_usage_count > 0) {
                        usage = local_usages[local_usage_count - 1];
                        have_use = 1;
                    }
                    if (!have_use) {
                        continue;
                    }
                    if (usage_page == 0x09u) {
                        /* Button page: биты кнопок (маска до 32). */
                        uint32_t byte_off = field_bit / 8u;
                        if (out->button_count == 0) {
                            out->button_offset = (byte_off <= 255u) ? (uint8_t)byte_off : 255u;
                        }
                        if (out->button_count + report_size <= 32u && report_size == 1u) {
                            out->button_count = (uint8_t)(out->button_count + 1u);
                        } else if (out->button_count < 32u) {
                            uint32_t add = report_size;
                            if (add > 32u - out->button_count) {
                                add = 32u - out->button_count;
                            }
                            out->button_count = (uint8_t)(out->button_count + add);
                        }
                    } else if ((usage_page == 0x01u && usage >= 0x30u && usage <= 0x37u) ||
                               usage_page == 0x02u) {
                        if (out->axis_count < (uint8_t)HID_MAX_AXES) {
                            hid_axis_field *a = &out->axis[out->axis_count];
                            a->usage = (usage_page == 0x02u) ? (uint16_t)(0x0200u | (usage & 0xFFu))
                                                             : (uint16_t)usage;
                            if (field_bit > 0xFFFFu) {
                                return -1;
                            }
                            a->bit_offset = (uint16_t)field_bit;
                            a->bit_size = (uint8_t)report_size;
                            a->flags = 0;
                            if (logical_min < 0) {
                                a->flags |= HID_AXIS_FLAG_SIGNED;
                            }
                            if (is_rel) {
                                a->flags |= HID_AXIS_FLAG_RELATIVE;
                            }
                            a->logical_min = logical_min;
                            a->logical_max = logical_max;
                            out->axis_count = (uint8_t)(out->axis_count + 1u);
                        }
                    }
                }
            }
            if (is_input && (out->button_count > 0 || out->axis_count > 0)) {
                if (out->report_id == 0 && report_id != 0) {
                    out->report_id = (uint8_t)report_id;
                } else if (report_id == 0) {
                    out->report_id = 0;
                }
                have_input = 1;
            }
            bit_offset += total_bits;
            local_usage_count = 0;
            usage_min = 0;
            usage_max = 0;
            have_usage_range = 0;
            continue;
        }
        if (tag == 10) { /* Collection */
            local_usage_count = 0;
            usage_min = 0;
            usage_max = 0;
            have_usage_range = 0;
            continue;
        }
        if (tag == 12) { /* End Collection */
            local_usage_count = 0;
            usage_min = 0;
            usage_max = 0;
            have_usage_range = 0;
            continue;
        }
    }
    (void)have_signed_usage_page;
    if (!have_input || (out->axis_count == 0 && out->button_count == 0)) {
        return -1;
    }
    if (out->button_count == 0) {
        out->button_offset = 0xFF;
    }
    return 0;
}

void hid__extract_report_sample(const hid_report_layout *layout, const uint8_t *payload,
                                size_t payload_len, hid_raw_sample *out) {
    int i;

    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (!layout || !payload) {
        return;
    }
    out->report_len = (uint8_t)((payload_len > 255u) ? 255u : payload_len);
    out->axis_count =
        layout->axis_count > HID_MAX_AXES ? (uint8_t)HID_MAX_AXES : layout->axis_count;
    out->button_count = layout->button_count > 32u ? 32u : layout->button_count;

    for (i = 0; i < (int)out->axis_count; i++) {
        const hid_axis_field *a = &layout->axis[i];
        uint32_t size = a->bit_size;
        uint32_t byte_off = (uint32_t)a->bit_offset >> 3;
        uint32_t shift = (uint32_t)a->bit_offset & 7u;
        uint64_t acc = 0;
        uint32_t raw;
        int b;
        int sign;
        int64_t val;

        if (size == 0u || size > 32u) {
            out->axis_raw[i] = 0;
            continue;
        }
        for (b = 0; b < 5; b++) {
            if (byte_off + (uint32_t)b < payload_len) {
                acc |= (uint64_t)payload[byte_off + (uint32_t)b] << (8 * b);
            }
        }
        acc >>= shift;
        if (size < 32u) {
            acc &= ((uint64_t)1u << size) - 1u;
        } else {
            acc &= 0xFFFFFFFFu;
        }
        raw = (uint32_t)acc;
        sign = ((a->flags & HID_AXIS_FLAG_SIGNED) != 0u) || (a->logical_min < 0);
        if (sign && size < 32u && ((raw >> (size - 1u)) & 1u) != 0u) {
            val = (int64_t)raw - ((int64_t)1 << size);
        } else if (sign && size == 32u && raw > 0x7FFFFFFFu) {
            val = (int64_t)raw - ((int64_t)1 << 32);
        } else {
            val = (int64_t)raw;
        }
        out->axis_raw[i] = (int32_t)val;
    }

    if (layout->button_offset != 0xFF && out->button_count > 0) {
        uint32_t off = layout->button_offset;
        uint32_t mask;
        uint64_t acc = 0;
        int b;
        for (b = 0; b < 4; b++) {
            if (off + (uint32_t)b < payload_len) {
                acc |= (uint64_t)payload[off + (uint32_t)b] << (8 * b);
            }
        }
        if (out->button_count >= 32u) {
            mask = 0xFFFFFFFFu;
        } else {
            mask = (1u << out->button_count) - 1u;
        }
        out->buttons = (uint32_t)acc & mask;
    }
}
