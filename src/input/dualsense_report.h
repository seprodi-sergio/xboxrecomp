/**
 * dualsense_report -- the DualSense's Bluetooth haptics report, byte by byte.
 *
 * Pure: no device, no clock. dualsense.c sends what this builds,
 * tests/input_haptics checks the layout and the CRC.
 *
 * Over Bluetooth a DualSense takes the samples for its two voice coils in
 * output report 0x32, 32 stereo frames of signed bytes at 3 kHz, so one
 * report every 32/3000 s (10.667 ms). The layout is the one SAxense worked
 * out (Sdore, apps.sdore.me/SAxense) and dsz and DualSenseY use; written
 * here from that description, no code taken:
 *
 *   [0]        0x32               report id
 *   [1]        seq << 4           a 4-bit sequence, the low nibble 0
 *   [2..10]    91 07 FE 00 00 00 00 FF, counter
 *                                 packet 0x11 (bit 7: a length follows) of 7
 *                                 bytes: FE keeps the pad's input reports
 *                                 coming (bit 1) with its microphone off
 *                                 (bit 0); the counter goes up by one a report
 *   [11..76]   92 40, 64 bytes    packet 0x12: 32 frames, left then right
 *   [77..137]  zero
 *   [138..141] CRC-32, little end over 0xA2 (the Bluetooth HID header of an
 *                                 output report) and bytes 0..137
 *
 * No set-state packet rides along: the lightbar, the player lights and
 * whatever SDL sends the pad in its own reports (0x31) stay as they are.
 * Any 0x32 report takes the coils from the pad's imitation of rumble, so a
 * pad given these gets no rumble from SDL at the same time (xinput_device.c).
 */
#ifndef XBOX_DUALSENSE_REPORT_H
#define XBOX_DUALSENSE_REPORT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XBOX_DS5_BT_HAPTICS_ID     0x32
#define XBOX_DS5_BT_HAPTICS_SIZE   142      /* with the report id */
#define XBOX_DS5_BT_HAPTICS_RATE   3000     /* frames a second */
#define XBOX_DS5_BT_HAPTICS_FRAMES 32       /* frames a report */
/* Where the frames start, and the CRC. */
#define XBOX_DS5_BT_HAPTICS_PCM_AT 13
#define XBOX_DS5_BT_HAPTICS_CRC_AT 138

/* The two counters a stream of reports carries. Zero is a fresh stream. */
typedef struct xbox_ds5_counters {
    uint8_t seq;                /* 0..15 */
    uint8_t counter;
} xbox_ds5_counters;

/* A -1..1 sample as a coil's signed byte: full scale is +-127, symmetric
 * about zero, louder clipped, NaN silence. */
int8_t xbox_Ds5Sample8(float x);

/* zlib's CRC-32 (reflected 0xEDB88320, ~0 in and out) of the bytes, carried
 * on from crc (0 to start). */
uint32_t xbox_Ds5Crc32(uint32_t crc, const uint8_t *p, size_t n);

/* What the pad checks on a Bluetooth output report: the CRC-32 of 0xA2 and
 * then the report's first n bytes. */
uint32_t xbox_Ds5BtCrc(const uint8_t *report, size_t n);

/* One haptics report into r (XBOX_DS5_BT_HAPTICS_SIZE bytes) from
 * XBOX_DS5_BT_HAPTICS_FRAMES frames (left, right, interleaved, -1..1), with
 * the counters, which move on by one. */
void xbox_Ds5BtHapticsReport(uint8_t *r, const float *frames, xbox_ds5_counters *c);

#ifdef __cplusplus
}
#endif

#endif /* XBOX_DUALSENSE_REPORT_H */
