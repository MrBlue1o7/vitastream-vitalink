/* Vita Link Mirror: everything that does not touch USB, the display or SceCtrl, so the frame
 * assembler and the pixel conversion can be tested on a workstation. GPL-3.0. */
#ifndef VL_MIRROR_CORE_H
#define VL_MIRROR_CORE_H

#include <stddef.h>
#include <stdint.h>

#include "vl_mirror_proto.h"

#define VL_MIRROR_MAX_WIDTH	960
#define VL_MIRROR_MAX_HEIGHT	544

/* Parses a 20-byte record header. Returns VL_MIRROR_HEADER_SIZE, or
 * -1 too short, -2 bad magic, -3 unknown version, -4 unknown type,
 * -5 payload runs past the buffer, -6 payload larger than VL_MIRROR_MAX_PAYLOAD. */
int vl_mirror_parse_header(const void *data, unsigned int size, struct vl_mirror_header *out);

/* Chunk geometry, identical on both sides: chunk n starts at
 * n * ceil(total / count). Returns 0 on bad arguments. */
uint32_t vl_mirror_chunk_size(uint32_t total, uint16_t count);
uint32_t vl_mirror_chunk_offset(uint32_t total, uint16_t count, uint16_t index);

/* One frame being assembled into the caller's RGB565 buffer. Chunks may arrive in any order
 * and may be resent; chunk_count is capped at 64 so the bookkeeping is a 64-bit mask. */
struct vl_mirror_assembly {
	uint16_t frame_id;
	uint16_t chunk_count;
	uint32_t expected;	/* bytes of RGB565 the frame needs */
	uint32_t written;	/* bytes received so far (chunks may still be missing) */
	uint64_t received;	/* bit n = chunk n has been copied */
	int active;
	int complete;
};

void vl_mirror_assembly_reset(struct vl_mirror_assembly *a);

/* Copies one chunk's payload into dst (dst_bytes of RGB565 storage).
 * Returns 0 when the chunk was accepted, 1 when it completed the frame, and
 * -1 bad arguments, -2 not a chunk record, -3 payload outside the frame,
 * -4 duplicate or overlapping chunk for the current frame. A new frame id
 * restarts the assembly, so a late chunk from an older frame is dropped. */
int vl_mirror_assembly_add(struct vl_mirror_assembly *a, const struct vl_mirror_header *h,
			   const uint8_t *payload, uint16_t *dst, uint32_t dst_bytes);

/* RGB565 little-endian -> the Vita's 32-bit display buffer, nearest-neighbour scaled.
 * dst is written as R,G,B,255 bytes; dst_pitch is in bytes. */
void vl_mirror_blit_rgb565(const uint16_t *src, int src_w, int src_h,
			   uint8_t *dst, int dst_w, int dst_h, int dst_pitch);

/* The Vita's controller state as the host will read it. */
struct vl_mirror_input_state {
	uint32_t buttons;
	uint8_t lx, ly, rx, ry;
};

void vl_mirror_input_pack(const struct vl_mirror_input_state *state, uint16_t frame_id,
			  int alive, uint8_t *out, size_t capacity);

/* CRC-32 (the zlib polynomial), for senders that choose to fill payload_crc32. */
uint32_t vl_mirror_crc32(const void *data, size_t length);

#endif
