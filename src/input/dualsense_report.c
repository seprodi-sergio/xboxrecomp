/**
 * dualsense_report -- see dualsense_report.h.
 */
#include "dualsense_report.h"

#include <math.h>
#include <string.h>

int8_t xbox_Ds5Sample8(float x)
{
    if (!(x > -1.0f))                   /* NaN too */
        return x < 0.0f ? -127 : 0;
    if (x >= 1.0f)
        return 127;
    return (int8_t)lrintf(x * 127.0f);
}

uint32_t xbox_Ds5Crc32(uint32_t crc, const uint8_t *p, size_t n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int b = 0; b < 8; b++)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

uint32_t xbox_Ds5BtCrc(const uint8_t *report, size_t n)
{
    static const uint8_t hdr = 0xA2;     /* DATA | OUTPUT, Bluetooth HID */

    return xbox_Ds5Crc32(xbox_Ds5Crc32(0, &hdr, 1), report, n);
}

void xbox_Ds5BtHapticsReport(uint8_t *r, const float *frames, xbox_ds5_counters *c)
{
    static const uint8_t config[8] = { 0x91, 0x07, 0xFE, 0x00, 0x00, 0x00, 0x00, 0xFF };
    uint32_t crc;

    memset(r, 0, XBOX_DS5_BT_HAPTICS_SIZE);
    r[0] = XBOX_DS5_BT_HAPTICS_ID;
    r[1] = (uint8_t)((c->seq & 0x0F) << 4);
    memcpy(&r[2], config, sizeof config);
    r[10] = c->counter;
    r[11] = 0x92;
    r[12] = 2 * XBOX_DS5_BT_HAPTICS_FRAMES;
    for (int i = 0; i < 2 * XBOX_DS5_BT_HAPTICS_FRAMES; i++)
        r[XBOX_DS5_BT_HAPTICS_PCM_AT + i] = (uint8_t)xbox_Ds5Sample8(frames[i]);
    crc = xbox_Ds5BtCrc(r, XBOX_DS5_BT_HAPTICS_CRC_AT);
    r[XBOX_DS5_BT_HAPTICS_CRC_AT]     = (uint8_t)crc;
    r[XBOX_DS5_BT_HAPTICS_CRC_AT + 1] = (uint8_t)(crc >> 8);
    r[XBOX_DS5_BT_HAPTICS_CRC_AT + 2] = (uint8_t)(crc >> 16);
    r[XBOX_DS5_BT_HAPTICS_CRC_AT + 3] = (uint8_t)(crc >> 24);
    c->seq = (uint8_t)((c->seq + 1) & 0x0F);
    c->counter++;
}
