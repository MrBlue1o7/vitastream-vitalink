/* Cross-repository protocol conformance: the Vita-side parser against the vectors
 * in protocol-vectors.json, which the Deck app's encoder test reads as well.
 * GPL-3.0 (part of the vitastream-vitalink fork). */
#include <stdio.h>
#include <string.h>

#include "vl_input_core.h"

struct vector_expect {
	int error;
	int buttons;
	int display;
	int neutral;		/* -1 = not checked */
	int left_active, left_x, left_y;
	int right_active, right_x, right_y;
	int front_mask, rear_mask;
	int front0_x, front0_y;
	int rear3_x, rear3_y;
};

struct protocol_vector {
	const char *name;
	unsigned int size;
	uint8_t data[VL_INPUT_PACKET_SIZE];
	struct vector_expect e;
};

#include "protocol-vectors.inc"

static int failures;

static void check(const char *name, const char *what, int got, int want)
{
	if (got == want)
		return;
	printf("FAIL %s: %s is %d, expected %d\n", name, what, got, want);
	failures++;
}

int main(void)
{
	unsigned int i;

	if (g_vector_count < 10) {
		printf("FAIL: only %u vectors, the suite should cover more of the packet\n", g_vector_count);
		return 1;
	}

	for (i = 0; i < g_vector_count; i++) {
		const struct protocol_vector *v = &g_vectors[i];
		struct vl_input_state st;
		uint8_t flags = 0;
		uint16_t seq = 0;
		int rc;

		memset(&st, 0, sizeof(st));
		rc = vl_input_parse(v->data, v->size, &st, &flags, &seq);
		if (rc != v->e.error) {
			printf("FAIL %s: parse returned %d, expected %d\n", v->name, rc, v->e.error);
			failures++;
			continue;
		}
		if (rc < 0)
			continue;

		if (v->e.buttons >= 0)
			check(v->name, "buttons", (int)st.buttons, v->e.buttons);
		if (v->e.display >= 0)
			check(v->name, "display", st.display, v->e.display);
		if (v->e.neutral >= 0)
			check(v->name, "neutral", vl_input_state_is_neutral(&st), v->e.neutral);
		if (v->e.left_active >= 0)
			check(v->name, "left stick active", st.stick_active[0], v->e.left_active);
		if (v->e.left_x >= 0)
			check(v->name, "left stick x", st.stick_x[0], v->e.left_x);
		if (v->e.left_y >= 0)
			check(v->name, "left stick y", st.stick_y[0], v->e.left_y);
		if (v->e.right_active >= 0)
			check(v->name, "right stick active", st.stick_active[1], v->e.right_active);
		if (v->e.right_x >= 0)
			check(v->name, "right stick x", st.stick_x[1], v->e.right_x);
		if (v->e.right_y >= 0)
			check(v->name, "right stick y", st.stick_y[1], v->e.right_y);
		if (v->e.front_mask >= 0) {
			int mask = 0, slot;
			for (slot = 0; slot < VL_INPUT_TOUCH_SLOTS; slot++)
				mask |= st.touch_active[0][slot] ? (1 << slot) : 0;
			check(v->name, "front touch mask", mask, v->e.front_mask);
		}
		if (v->e.rear_mask >= 0) {
			int mask = 0, slot;
			for (slot = 0; slot < VL_INPUT_TOUCH_SLOTS; slot++)
				mask |= st.touch_active[1][slot] ? (1 << slot) : 0;
			check(v->name, "rear touch mask", mask, v->e.rear_mask);
		}
		if (v->e.front0_x >= 0)
			check(v->name, "front slot 0 x", st.touch_x[0][0], v->e.front0_x);
		if (v->e.front0_y >= 0)
			check(v->name, "front slot 0 y", st.touch_y[0][0], v->e.front0_y);
		if (v->e.rear3_x >= 0)
			check(v->name, "rear slot 3 x", st.touch_x[1][3], v->e.rear3_x);
		if (v->e.rear3_y >= 0)
			check(v->name, "rear slot 3 y", st.touch_y[1][3], v->e.rear3_y);
	}

	if (failures) {
		printf("vl_protocol: %d failure(s) over %u vectors\n", failures, g_vector_count);
		return 1;
	}
	printf("vl_protocol: %u conformance vectors passed (parser side)\n", g_vector_count);
	return 0;
}
