/* Host tests for the mirror protocol core: record headers, chunk geometry, frame assembly,
 * pixel conversion and the controller reply. GPL-3.0. */
#include <stdio.h>
#include <string.h>

#include "vl_mirror_core.h"

static int failures;

#define CHECK(cond) do { \
	if (!(cond)) { \
		printf("FAIL line %d: %s\n", __LINE__, #cond); \
		failures++; \
	} \
} while (0)

static void header(uint8_t *p, uint8_t type, uint8_t flags, uint16_t frame, uint16_t index,
		   uint16_t count, uint32_t length)
{
	memset(p, 0, VL_MIRROR_HEADER_SIZE);
	p[0] = 'V'; p[1] = 'M'; p[2] = VL_MIRROR_VERSION; p[3] = type; p[4] = flags;
	p[6] = frame & 0xFF; p[7] = frame >> 8;
	p[8] = index & 0xFF; p[9] = index >> 8;
	p[10] = count & 0xFF; p[11] = count >> 8;
	p[12] = length & 0xFF; p[13] = (length >> 8) & 0xFF;
	p[14] = (length >> 16) & 0xFF; p[15] = (length >> 24) & 0xFF;
}

static void test_header(void)
{
	uint8_t buf[VL_MIRROR_HEADER_SIZE + 8];
	struct vl_mirror_header h;

	memset(buf, 0, sizeof(buf));
	header(buf, VL_MIRROR_TYPE_CHUNK, VL_MIRROR_FLAG_FIRST, 0x1234, 3, 8, 8);
	CHECK(vl_mirror_parse_header(buf, sizeof(buf), &h) == (int)VL_MIRROR_HEADER_SIZE);
	CHECK(h.type == VL_MIRROR_TYPE_CHUNK && h.flags == VL_MIRROR_FLAG_FIRST);
	CHECK(h.frame_id == 0x1234 && h.chunk_index == 3 && h.chunk_count == 8);
	CHECK(h.payload_length == 8);

	CHECK(vl_mirror_parse_header(buf, 19, &h) == -1);
	CHECK(vl_mirror_parse_header(NULL, 64, &h) == -1);
	CHECK(vl_mirror_parse_header(buf, sizeof(buf), NULL) == -1);
	buf[0] = 'X';
	CHECK(vl_mirror_parse_header(buf, sizeof(buf), &h) == -2);
	buf[0] = 'V'; buf[2] = 2;
	CHECK(vl_mirror_parse_header(buf, sizeof(buf), &h) == -3);
	buf[2] = VL_MIRROR_VERSION; buf[3] = 9;
	CHECK(vl_mirror_parse_header(buf, sizeof(buf), &h) == -4);
	/* a length field larger than what arrived is rejected before it is trusted */
	header(buf, VL_MIRROR_TYPE_CHUNK, 0, 1, 0, 1, 9);
	CHECK(vl_mirror_parse_header(buf, sizeof(buf), &h) == -5);
	header(buf, VL_MIRROR_TYPE_CHUNK, 0, 1, 0, 1, VL_MIRROR_MAX_PAYLOAD + 1);
	CHECK(vl_mirror_parse_header(buf, sizeof(buf), &h) == -6);
}

static void test_chunk_geometry(void)
{
	uint32_t total = 480u * 272u * 2u;	/* one RGB565 frame */

	CHECK(total == 261120);
	CHECK(vl_mirror_chunk_size(total, 8) == 32640);
	CHECK(vl_mirror_chunk_offset(total, 8, 0) == 0);
	CHECK(vl_mirror_chunk_offset(total, 8, 1) == 32640);
	CHECK(vl_mirror_chunk_offset(total, 8, 7) == 228480);
	CHECK(vl_mirror_chunk_offset(total, 8, 8) == total);	/* past the end */
	/* not divisible: the last chunk is short, and both sides agree where it starts */
	CHECK(vl_mirror_chunk_size(100, 8) == 13);
	CHECK(vl_mirror_chunk_offset(100, 8, 7) == 91);
	CHECK(vl_mirror_chunk_size(0, 8) == 0 && vl_mirror_chunk_size(100, 0) == 0);
}

static void fill(uint16_t *dst, uint32_t words, uint16_t seed)
{
	uint32_t i;
	for (i = 0; i < words; i++)
		dst[i] = (uint16_t)(seed + i);
}

static void test_assembly(void)
{
	uint16_t frame[8 * 4];		/* 8x4 RGB565 = 64 bytes */
	uint16_t expect[8 * 4];
	uint8_t payload[64];
	struct vl_mirror_assembly a;
	struct vl_mirror_header h;
	uint32_t i;

	fill(expect, 32, 0x1000);
	memset(frame, 0, sizeof(frame));
	memset(&a, 0, sizeof(a));

	/* four chunks of 16 bytes, delivered in order */
	for (i = 0; i < 4; i++) {
		memset(payload, 0, sizeof(payload));
		memcpy(payload + VL_MIRROR_HEADER_SIZE, (uint8_t *)expect + i * 16, 16);
		header(payload, VL_MIRROR_TYPE_CHUNK, 0, 7, (uint16_t)i, 4, 16);
		CHECK(vl_mirror_parse_header(payload, sizeof(payload), &h) == 20);
		CHECK(vl_mirror_assembly_add(&a, &h, payload + 20, frame, sizeof(frame)) == (i == 3 ? 1 : 0));
	}
	CHECK(a.complete && a.written == sizeof(frame));
	CHECK(memcmp(frame, expect, sizeof(frame)) == 0);
	/* a late chunk of a finished frame is refused */
	header(payload, VL_MIRROR_TYPE_CHUNK, 0, 7, 0, 4, 16);
	vl_mirror_parse_header(payload, sizeof(payload), &h);
	CHECK(vl_mirror_assembly_add(&a, &h, payload + 20, frame, sizeof(frame)) == -4);

	/* out of order, with a duplicate, still completes */
	memset(frame, 0, sizeof(frame));
	vl_mirror_assembly_reset(&a);
	{
		uint16_t order[5] = {2, 0, 0, 1, 3};
		int results[5];
		for (i = 0; i < 5; i++) {
			uint16_t index = order[i];
			memset(payload, 0, sizeof(payload));
			memcpy(payload + VL_MIRROR_HEADER_SIZE, (uint8_t *)expect + index * 16, 16);
			header(payload, VL_MIRROR_TYPE_CHUNK, 0, 8, index, 4, 16);
			vl_mirror_parse_header(payload, sizeof(payload), &h);
			results[i] = vl_mirror_assembly_add(&a, &h, payload + 20, frame, sizeof(frame));
		}
		CHECK(results[0] == 0 && results[1] == 0 && results[2] == -4 && results[4] == 1);
	}
	CHECK(memcmp(frame, expect, sizeof(frame)) == 0);

	/* a new frame id mid-flight restarts, so an old tail cannot corrupt the new frame */
	memset(frame, 0, sizeof(frame));
	vl_mirror_assembly_reset(&a);
	header(payload, VL_MIRROR_TYPE_CHUNK, 0, 1, 0, 4, 16);
	vl_mirror_parse_header(payload, sizeof(payload), &h);
	CHECK(vl_mirror_assembly_add(&a, &h, payload + 20, frame, sizeof(frame)) == 0);
	header(payload, VL_MIRROR_TYPE_CHUNK, 0, 2, 2, 4, 16);
	vl_mirror_parse_header(payload, sizeof(payload), &h);
	CHECK(vl_mirror_assembly_add(&a, &h, payload + 20, frame, sizeof(frame)) == 0);
	CHECK(a.frame_id == 2 && a.written == 16 && !a.complete);

	/* rejects: wrong chunk count for the frame, index out of range, payload spilling past its slot */
	vl_mirror_assembly_reset(&a);
	header(payload, VL_MIRROR_TYPE_CHUNK, 0, 3, 0, 4, 16);
	vl_mirror_parse_header(payload, sizeof(payload), &h);
	CHECK(vl_mirror_assembly_add(&a, &h, payload + 20, frame, sizeof(frame)) == 0);
	header(payload, VL_MIRROR_TYPE_CHUNK, 0, 3, 1, 8, 8);
	vl_mirror_parse_header(payload, sizeof(payload), &h);
	CHECK(vl_mirror_assembly_add(&a, &h, payload + 20, frame, sizeof(frame)) == -3);
	header(payload, VL_MIRROR_TYPE_CHUNK, 0, 3, 4, 4, 16);
	vl_mirror_parse_header(payload, sizeof(payload), &h);
	CHECK(vl_mirror_assembly_add(&a, &h, payload + 20, frame, sizeof(frame)) == -3);
	header(payload, VL_MIRROR_TYPE_CHUNK, 0, 3, 1, 4, 17);	/* chunk 1: chunk 0 is already in, so it would read as a resend (-4) */
	vl_mirror_parse_header(payload, sizeof(payload), &h);
	CHECK(vl_mirror_assembly_add(&a, &h, payload + 20, frame, sizeof(frame)) == -3);
	/* control and keepalive records are not frame data */
	header(payload, VL_MIRROR_TYPE_CONTROL, 0, 0, 0, 0, 8);
	vl_mirror_parse_header(payload, sizeof(payload), &h);
	CHECK(vl_mirror_assembly_add(&a, &h, payload + 20, frame, sizeof(frame)) == -2);
	CHECK(vl_mirror_assembly_add(NULL, &h, payload, frame, sizeof(frame)) == -1);
}

static void test_blit(void)
{
	uint16_t src[2 * 2] = {0xF800, 0x07E0, 0x001F, 0xFFFF};
	uint8_t dst[4 * 4 * 4];
	int pitch = 4 * 4;

	memset(dst, 0, sizeof(dst));
	vl_mirror_blit_rgb565(src, 2, 2, dst, 4, 4, pitch);
	/* 2x nearest neighbour: red red green green / red red green green / blue blue white white ... */
	CHECK(dst[0] == 0xFF && dst[1] == 0x00 && dst[2] == 0x00 && dst[3] == 0xFF);
	CHECK(dst[2 * 4 + 0] == 0x00 && dst[2 * 4 + 1] == 0xFF && dst[2 * 4 + 2] == 0x00);
	CHECK(dst[2 * 16 + 0] == 0x00 && dst[2 * 16 + 1] == 0x00 && dst[2 * 16 + 2] == 0xFF && dst[2 * 16 + 3] == 0xFF);	/* row 2 starts blue */
	CHECK(dst[3 * 16 + 12] == 0xFF && dst[3 * 16 + 13] == 0xFF && dst[3 * 16 + 14] == 0xFF);

	/* 1:1 into a pitched buffer writes the right pixels and leaves the padding alone */
	{
		uint8_t one[12];
		memset(one, 0xAA, sizeof(one));
		vl_mirror_blit_rgb565(src, 2, 1, one, 2, 1, 12);
		CHECK(one[0] == 0xFF && one[1] == 0x00 && one[2] == 0x00 && one[3] == 0xFF);
		CHECK(one[4] == 0x00 && one[5] == 0xFF && one[6] == 0x00 && one[7] == 0xFF);
		CHECK(one[8] == 0xAA && one[11] == 0xAA);
	}
	/* bad arguments do nothing */
	dst[0] = 0x5A;
	vl_mirror_blit_rgb565(NULL, 2, 2, dst, 4, 4, pitch);
	vl_mirror_blit_rgb565(src, 2, 2, dst, 4, 4, 4 * 4 - 1);
	CHECK(dst[0] == 0x5A);
}

static void test_input(void)
{
	uint8_t out[VL_MIRROR_INPUT_SIZE];
	struct vl_mirror_input_state state = {0x4000u | 0x400u, 10, 250, 128, 128};

	memset(out, 0xEE, sizeof(out));
	vl_mirror_input_pack(&state, 0x1234, 1, out, sizeof(out));
	CHECK(out[0] == 'V' && out[1] == 'I' && out[2] == 1);
	CHECK(out[3] == VL_MIRROR_INPUT_FLAG_ALIVE);
	CHECK(out[4] == 0x00 && out[5] == 0x44 && out[6] == 0x00 && out[7] == 0x00);
	CHECK(out[8] == 10 && out[9] == 250 && out[10] == 128 && out[11] == 128);
	CHECK(out[12] == 0x34 && out[13] == 0x12 && out[14] == 0 && out[15] == 0);
	vl_mirror_input_pack(&state, 1, 0, out, sizeof(out));
	CHECK(out[3] == 0);
	/* a short buffer is left untouched rather than half written */
	memset(out, 0xEE, sizeof(out));
	vl_mirror_input_pack(&state, 1, 1, out, 8);
	CHECK(out[0] == 0xEE);
}

static void test_crc32(void)
{
	/* the standard check value for "123456789" */
	CHECK(vl_mirror_crc32("123456789", 9) == 0xCBF43926u);
	CHECK(vl_mirror_crc32("", 0) == 0x00000000u);
	CHECK(vl_mirror_crc32(NULL, 4) == 0);
}

int main(void)
{
	test_header();
	test_chunk_geometry();
	test_assembly();
	test_blit();
	test_input();
	test_crc32();

	if (failures) {
		printf("vl_mirror: %d failure(s)\n", failures);
		return 1;
	}
	puts("vl_mirror: headers, chunk geometry, assembly, blit, input reply and CRC passed");
	return 0;
}
