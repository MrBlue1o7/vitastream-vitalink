/* Vita Link Mirror: the Deck's screen sent to the Vita over the same USB cable.
 *
 * Direction matters here. Normally the Vita is the UVC *camera* and the Deck is the host, so the
 * Vita only ever sends. Mirror mode turns that around: the host writes frames to the vendor
 * interface's OUT endpoint (which the Deck already owns for controls) while the video stream is
 * idle, so the entire USB link carries Deck -> Vita. The controller state comes back through EP0
 * vendor control requests, which need no extra endpoint.
 *
 * Layout, both records little-endian:
 *
 *   Host -> Vita, one stream of records on the bulk/interrupt OUT endpoint of interface 4:
 *     offset 0   2   magic 'V','M'
 *     offset 2   1   version (1)
 *     offset 3   1   type: 1 frame chunk, 3 control, 4 keepalive
 *     offset 4   2   flags: 0x01 first chunk of a frame
 *     offset 6   2   frame id (wraps)
 *     offset 8   2   chunk index (0-based)
 *     offset 10  2   chunk count (chunks per frame, fixed for a frame)
 *     offset 12  4   payload length in bytes
 *     offset 16  4   payload CRC-32 (0 = not computed; receivers treat it as opt-in)
 *     offset 20  ... payload
 *
 *     A frame is width*height*2 bytes of RGB565 little-endian, row-major, split into chunk_count
 *     chunks of ceil(total / chunk_count) bytes; the last one is short. Chunk n therefore starts
 *     at n * ceil(total / chunk_count), which both sides compute identically.
 *
 *   Vita -> Host, EP0 vendor IN request on interface 4 (bmRequestType 0xC1, bRequest 0x42,
 *   wIndex 4, wLength 16), repeated as fast as the host cares to poll it (Vita Link uses 20 ms):
 *     offset 0   2   magic 'V','I'
 *     offset 2   1   version (1)
 *     offset 3   1   flags: 0x01 the mirror is receiving frames
 *     offset 4   4   buttons (SceCtrl / vitacompanion kernel bits)
 *     offset 8   1   lx, ly, rx, ry (0..255, 128 = centre)
 *     offset 12  2   frame id the Vita displayed last (latency measurement)
 *     offset 14  2   reserved, 0
 *
 * GPL-3.0 (part of the vitastream-vitalink fork). */
#ifndef VL_MIRROR_PROTO_H
#define VL_MIRROR_PROTO_H

#include <stdint.h>

#define VL_MIRROR_MAGIC0	'V'
#define VL_MIRROR_MAGIC1	'M'
#define VL_MIRROR_VERSION	1u
#define VL_MIRROR_HEADER_SIZE	20u
#define VL_MIRROR_MAX_PAYLOAD	(1024u * 1024u)

#define VL_MIRROR_TYPE_CHUNK		1u
#define VL_MIRROR_TYPE_CONTROL		3u
#define VL_MIRROR_TYPE_KEEPALIVE	4u

#define VL_MIRROR_FLAG_FIRST		0x01u

/* CONTROL payload (type 3): what the host is about to send. */
#define VL_MIRROR_CONTROL_SIZE		8u
#define VL_MIRROR_FORMAT_RGB565		1u

struct vl_mirror_header {
	uint8_t type;
	uint8_t flags;
	uint16_t frame_id;
	uint16_t chunk_index;
	uint16_t chunk_count;
	uint32_t payload_length;
	uint32_t payload_crc32;
};

/* The Vita's reply. bcdDevice 0x0102 or newer means these requests exist. */
#define VL_MIRROR_BCD			0x0102u
#define VL_MIRROR_REQ_INPUT		0x42u
#define VL_MIRROR_INPUT_MAGIC0		'V'
#define VL_MIRROR_INPUT_MAGIC1		'I'
#define VL_MIRROR_INPUT_VERSION		1u
#define VL_MIRROR_INPUT_SIZE		16u
#define VL_MIRROR_INPUT_FLAG_ALIVE	0x01u

struct vl_mirror_input {
	uint8_t magic[2];	/*  0: 'V','I' */
	uint8_t version;	/*  2: 1 */
	uint8_t flags;		/*  3: VL_MIRROR_INPUT_FLAG_ALIVE */
	uint32_t buttons;	/*  4: SceCtrl kernel bits */
	uint8_t lx, ly, rx, ry;	/*  8: 0..255, 128 = centre */
	uint16_t frame_id;	/* 12: last frame shown */
	uint16_t reserved;	/* 14 */
} __attribute__((packed));

_Static_assert(sizeof(struct vl_mirror_input) == VL_MIRROR_INPUT_SIZE,
	"mirror input reply must be 16 bytes");

#endif
