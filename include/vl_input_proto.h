/* Vita Link wired input: packet sent by the host (Steam Deck) on the vendor
 * interface's OUT endpoint. GPL-3.0 (part of the vitastream-vitalink fork). */
#ifndef VL_INPUT_PROTO_H
#define VL_INPUT_PROTO_H

#include <stdint.h>

#define VL_INPUT_MAGIC0		'V'
#define VL_INPUT_MAGIC1		'L'
#define VL_INPUT_VERSION	1
#define VL_INPUT_PACKET_SIZE	64	/* one full-size packet per state */
#define VL_INPUT_MIN_SIZE	52	/* everything up to the rear touch slots */

#define VL_INPUT_FLAG_NEUTRAL	0x01	/* release everything (app closing, pad lost) */
#define VL_INPUT_FLAG_KEEPALIVE	0x02	/* informational: state unchanged, resent */

/* Byte 19, plugin bcdDevice >= 0x0101. Panel backlight only (SceOled/SceLcd, the same path as
 * vitastream.cfg screen=off): no power-manager display-off, so no lock screen. Applied only while
 * video/audio streams; the panel always comes back when streaming stops, the cable is pulled, or
 * packets stop for VL_INPUT_DISPLAY_TIMEOUT_US. Older plugins ignore the byte. */
#define VL_INPUT_DISPLAY_DEFAULT	0	/* follow vitastream.cfg screen= */
#define VL_INPUT_DISPLAY_ON		1
#define VL_INPUT_DISPLAY_OFF		2
#define VL_INPUT_DISPLAY_TIMEOUT_US	1000000u

/* Buttons use vitacompanion/SceCtrl kernel bits (e.g. L1 0x400, R1 0x800, PS 0x10000). */
#define VL_INPUT_BUTTON_MASK	0x0001FFFFu
#define VL_INPUT_TOUCH_SLOTS	4
#define VL_INPUT_TOUCH_MAX_X	1919
#define VL_INPUT_TOUCH_MAX_Y	1087

/* All multi-byte fields little-endian. Layout is fixed; reserved bytes must be 0. */
struct vl_input_packet {
	uint8_t  magic[2];		/*  0: 'V','L' */
	uint8_t  version;		/*  2: 1 */
	uint8_t  flags;			/*  3: VL_INPUT_FLAG_* */
	uint16_t seq;			/*  4: increments per packet, wraps */
	uint16_t length;		/*  6: 64 */
	uint32_t buttons;		/*  8 */
	uint8_t  lx, ly, rx, ry;	/* 12: 0..255, 128 = centre */
	uint8_t  sticks_active;		/* 16: bit0 left, bit1 right (inactive = centred/released) */
	uint8_t  front_active;		/* 17: bit n = front slot n touching */
	uint8_t  rear_active;		/* 18: bit n = rear slot n touching */
	uint8_t  display;		/* 19: VL_INPUT_DISPLAY_* (was reserved0; 0 = no request) */
	uint16_t front[VL_INPUT_TOUCH_SLOTS][2];	/* 20: x,y (0..1919, 0..1087) */
	uint16_t rear[VL_INPUT_TOUCH_SLOTS][2];		/* 36 */
	uint32_t host_time_ms;		/* 52: sender clock, for latency logs only */
	uint8_t  reserved1[8];		/* 56 */
} __attribute__((packed));

_Static_assert(sizeof(struct vl_input_packet) == VL_INPUT_PACKET_SIZE, "packet must be 64 bytes");

#endif
