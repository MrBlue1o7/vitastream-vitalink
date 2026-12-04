/* Vita Link Mirror: record parsing, frame assembly, pixel conversion, input reply. GPL-3.0. */
#include <string.h>

#include "vl_mirror_core.h"

static uint16_t rd16(const uint8_t *p)
{
	return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr16(uint8_t *p, uint16_t value)
{
	p[0] = (uint8_t)(value & 0xFF);
	p[1] = (uint8_t)(value >> 8);
}

static void wr32(uint8_t *p, uint32_t value)
{
	p[0] = (uint8_t)(value & 0xFF);
	p[1] = (uint8_t)((value >> 8) & 0xFF);
	p[2] = (uint8_t)((value >> 16) & 0xFF);
	p[3] = (uint8_t)((value >> 24) & 0xFF);
}

int vl_mirror_parse_header(const void *data, unsigned int size, struct vl_mirror_header *out)
{
	const uint8_t *p = data;
	uint32_t length;

	if (!data || !out)
		return -1;
	if (size < VL_MIRROR_HEADER_SIZE)
		return -1;
	if (p[0] != VL_MIRROR_MAGIC0 || p[1] != VL_MIRROR_MAGIC1)
		return -2;
	if (p[2] != VL_MIRROR_VERSION)
		return -3;
	if (p[3] != VL_MIRROR_TYPE_CHUNK && p[3] != VL_MIRROR_TYPE_CONTROL &&
	    p[3] != VL_MIRROR_TYPE_KEEPALIVE)
		return -4;
	length = rd32(p + 12);
	if (length > VL_MIRROR_MAX_PAYLOAD)
		return -6;
	if (length > size - VL_MIRROR_HEADER_SIZE)
		return -5;

	out->type = p[3];
	out->flags = p[4];
	out->frame_id = rd16(p + 6);
	out->chunk_index = rd16(p + 8);
	out->chunk_count = rd16(p + 10);
	out->payload_length = length;
	out->payload_crc32 = rd32(p + 16);
	return (int)VL_MIRROR_HEADER_SIZE;
}

uint32_t vl_mirror_chunk_size(uint32_t total, uint16_t count)
{
	if (!count || !total)
		return 0;
	return (total + count - 1) / count;
}

uint32_t vl_mirror_chunk_offset(uint32_t total, uint16_t count, uint16_t index)
{
	uint32_t size = vl_mirror_chunk_size(total, count);

	if (!size || index >= count)
		return total;	/* past the end: nothing may be written there */
	if (size > 0xFFFFFFFFu / (uint32_t)(index + 1u))
		return total;
	return size * (uint32_t)index;
}

void vl_mirror_assembly_reset(struct vl_mirror_assembly *a)
{
	if (!a)
		return;
	memset(a, 0, sizeof(*a));
}

int vl_mirror_assembly_add(struct vl_mirror_assembly *a, const struct vl_mirror_header *h,
			   const uint8_t *payload, uint16_t *dst, uint32_t dst_bytes)
{
	uint32_t offset, chunk, limit;

	if (!a || !h || !dst || !dst_bytes)
		return -1;
	if (h->type != VL_MIRROR_TYPE_CHUNK)
		return -2;
	if (!h->chunk_count || h->chunk_count > 64 || h->chunk_index >= h->chunk_count)
		return -3;

	if (a->active && a->frame_id == h->frame_id) {
		if (a->chunk_count != h->chunk_count)
			return -3;
	} else {
		/* a new frame (or the first one): start over, drop the old one */
		a->frame_id = h->frame_id;
		a->chunk_count = h->chunk_count;
		a->expected = dst_bytes;
		a->written = 0;
		a->received = 0;
		a->active = 1;
		a->complete = 0;
	}
	if (a->complete)
		return -4;	/* the rest of a frame we already showed */
	if (a->received & (1ULL << h->chunk_index))
		return -4;	/* a resend: the bytes are already there */

	offset = vl_mirror_chunk_offset(a->expected, a->chunk_count, h->chunk_index);
	if (offset >= a->expected)
		return -3;
	chunk = vl_mirror_chunk_size(a->expected, a->chunk_count);
	limit = a->expected - offset;
	if (limit > chunk)
		limit = chunk;		/* a big payload may not spill into the next chunk */
	if (!h->payload_length || h->payload_length > limit)
		return -3;

	memcpy((uint8_t *)dst + offset, payload, h->payload_length);
	a->received |= 1ULL << h->chunk_index;
	a->written += h->payload_length;
	if (a->received == (a->chunk_count >= 64 ? ~0ULL : ((1ULL << a->chunk_count) - 1ULL))) {
		a->complete = 1;
		return 1;
	}
	return 0;
}

void vl_mirror_blit_rgb565(const uint16_t *src, int src_w, int src_h,
			   uint8_t *dst, int dst_w, int dst_h, int dst_pitch)
{
	int x, y;

	if (!src || !dst || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0)
		return;
	if (dst_pitch < dst_w * 4)
		return;

	for (y = 0; y < dst_h; y++) {
		int sy = (int)((long)y * src_h / dst_h);
		const uint16_t *row = src + (long)sy * src_w;
		uint8_t *out = dst + (long)y * dst_pitch;

		for (x = 0; x < dst_w; x++) {
			int sx = (int)((long)x * src_w / dst_w);
			uint16_t pixel = row[sx];
			unsigned r = (pixel >> 11) & 0x1F;
			unsigned g = (pixel >> 5) & 0x3F;
			unsigned b = pixel & 0x1F;

			out[0] = (uint8_t)((r << 3) | (r >> 2));
			out[1] = (uint8_t)((g << 2) | (g >> 4));
			out[2] = (uint8_t)((b << 3) | (b >> 2));
			out[3] = 0xFF;
			out += 4;
		}
	}
}

void vl_mirror_input_pack(const struct vl_mirror_input_state *state, uint16_t frame_id,
			  int alive, uint8_t *out, size_t capacity)
{
	if (!out || capacity < VL_MIRROR_INPUT_SIZE)
		return;
	memset(out, 0, VL_MIRROR_INPUT_SIZE);
	out[0] = VL_MIRROR_INPUT_MAGIC0;
	out[1] = VL_MIRROR_INPUT_MAGIC1;
	out[2] = VL_MIRROR_INPUT_VERSION;
	out[3] = alive ? VL_MIRROR_INPUT_FLAG_ALIVE : 0;
	if (state) {
		wr32(out + 4, state->buttons);
		out[8] = state->lx;
		out[9] = state->ly;
		out[10] = state->rx;
		out[11] = state->ry;
	}
	wr16(out + 12, frame_id);
}

uint32_t vl_mirror_crc32(const void *data, size_t length)
{
	const uint8_t *p = data;
	uint32_t crc = 0xFFFFFFFFu;
	size_t i;
	int bit;

	if (!p)
		return 0;
	for (i = 0; i < length; i++) {
		crc ^= p[i];
		for (bit = 0; bit < 8; bit++)
			crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
	}
	return ~crc;
}
