/* Host tests for Vita Link wired input core (parse, diff, release, watchdog). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "vl_input_core.h"

static struct { int kind, a, b, c, d; } calls[64];
static int ncalls, fail_next;
static int rec(int kind, int a, int b, int c, int d)
{
	assert(ncalls < 64);
	calls[ncalls].kind = kind; calls[ncalls].a = a; calls[ncalls].b = b;
	calls[ncalls].c = c; calls[ncalls].d = d; ncalls++;
	if (fail_next) { fail_next = 0; return -1; }
	return 0;
}
static int f_btn(uint32_t b, int p) { return rec('B', (int)b, p, 0, 0); }
static int f_ana(int s, int x, int y, int a) { return rec('A', s, x, y, a); }
static int f_tch(int port, int sa, int x, int y) { return rec('T', port, sa, x, y); }
static const struct vl_input_ops ops = { f_btn, f_ana, f_tch };

static void put16(uint8_t *p, unsigned v) { p[0] = v & 0xff; p[1] = v >> 8; }
static void put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (v >> (8 * i)) & 0xff; }
static void pkt(uint8_t *p, uint16_t seq, uint32_t buttons)
{
	memset(p, 0, 64);
	p[0] = 'V'; p[1] = 'L'; p[2] = 1; put16(p + 4, seq); put16(p + 6, 64); put32(p + 8, buttons);
	p[12] = p[13] = p[14] = p[15] = 128;
}
static struct vl_input_state neutral(void)
{
	struct vl_input_state s; memset(&s, 0, sizeof(s));
	s.stick_x[0] = s.stick_y[0] = s.stick_x[1] = s.stick_y[1] = 128; return s;
}

int main(void)
{
	uint8_t p[64]; struct vl_input_state w, applied = neutral(); uint8_t fl; uint16_t seq;

	/* struct layout matches the documented offsets */
	assert(sizeof(struct vl_input_packet) == 64);
	assert(__builtin_offsetof(struct vl_input_packet, buttons) == 8);
	assert(__builtin_offsetof(struct vl_input_packet, sticks_active) == 16);
	assert(__builtin_offsetof(struct vl_input_packet, front) == 20);
	assert(__builtin_offsetof(struct vl_input_packet, rear) == 36);
	assert(__builtin_offsetof(struct vl_input_packet, host_time_ms) == 52);

	/* rejects: short, bad magic, wrong version, out-of-range active touch */
	pkt(p, 1, 0);
	assert(vl_input_parse(p, 51, &w, &fl, &seq) == -1);
	p[0] = 'X'; assert(vl_input_parse(p, 64, &w, &fl, &seq) == -2); p[0] = 'V';
	p[2] = 2; assert(vl_input_parse(p, 64, &w, &fl, &seq) == -3); p[2] = 1;
	p[17] = 1; put16(p + 20, 1920); assert(vl_input_parse(p, 64, &w, &fl, &seq) == -4);
	/* inactive slot with junk coordinates is ignored */
	p[17] = 0; assert(vl_input_parse(p, 64, &w, &fl, &seq) == 0 && !w.touch_active[0][0]);

	/* display request byte 19: 0/1/2 parsed, junk = default, also on NEUTRAL packets */
	assert(__builtin_offsetof(struct vl_input_packet, display) == 19);
	pkt(p, 1, 0); p[19] = 2; assert(vl_input_parse(p, 64, &w, &fl, &seq) == 0 && w.display == VL_INPUT_DISPLAY_OFF);
	p[19] = 1; assert(vl_input_parse(p, 64, &w, &fl, &seq) == 0 && w.display == VL_INPUT_DISPLAY_ON);
	p[19] = 9; assert(vl_input_parse(p, 64, &w, &fl, &seq) == 0 && w.display == VL_INPUT_DISPLAY_DEFAULT);
	p[19] = 2; p[3] = VL_INPUT_FLAG_NEUTRAL; assert(vl_input_parse(p, 64, &w, &fl, &seq) == 0 && w.display == VL_INPUT_DISPLAY_OFF);
	p[3] = 0; p[19] = 0;

	/* buttons masked to the vitacompanion range; seq parsed */
	pkt(p, 0xBEEF, 0xFFFFFFFF);
	assert(vl_input_parse(p, 64, &w, &fl, &seq) == 0 && seq == 0xBEEF && w.buttons == VL_INPUT_BUTTON_MASK);

	/* press X (0x4000) + L1 (0x400): one press call; sticks inactive -> no analog calls */
	pkt(p, 1, 0x4400); assert(vl_input_parse(p, 64, &w, &fl, &seq) == 0);
	ncalls = 0; assert(vl_input_apply(&ops, &applied, &w) == 1);
	assert(calls[0].kind == 'B' && calls[0].a == 0x4400 && calls[0].b == 1);
	/* same state again (keepalive): zero calls */
	ncalls = 0; assert(vl_input_apply(&ops, &applied, &w) == 0 && ncalls == 0);
	/* release L1, press R1, left stick active, front slot 1 touching */
	pkt(p, 2, 0x4800); p[16] = 1; p[12] = 10; p[13] = 250; p[17] = 2; put16(p + 24, 960); put16(p + 26, 544);
	assert(vl_input_parse(p, 64, &w, &fl, &seq) == 0);
	ncalls = 0; assert(vl_input_apply(&ops, &applied, &w) == 4);
	assert(calls[0].kind == 'B' && calls[0].a == 0x400 && calls[0].b == 0);
	assert(calls[1].kind == 'B' && calls[1].a == 0x800 && calls[1].b == 1);
	assert(calls[2].kind == 'A' && calls[2].a == 0 && calls[2].b == 10 && calls[2].c == 250 && calls[2].d == 1);
	assert(calls[3].kind == 'T' && calls[3].a == 0 && calls[3].b == (1 | 0x100) && calls[3].c == 960 && calls[3].d == 544);

	/* watchdog: not before 250 ms, yes at 250 ms; never when neutral */
	assert(!vl_input_watchdog_expired(&applied, 1000 + 249999, 1000));
	assert(vl_input_watchdog_expired(&applied, 1000 + 250000, 1000));
	/* release-all only undoes what was pressed */
	ncalls = 0; assert(vl_input_release_all(&ops, &applied) == 3);
	assert(calls[0].kind == 'B' && calls[0].a == 0x4800 && calls[0].b == 0);
	assert(calls[1].kind == 'A' && calls[1].d == 0 && calls[1].b == 128);
	assert(calls[2].kind == 'T' && calls[2].b == 1 && calls[2].c == 0);
	assert(vl_input_state_is_neutral(&applied));
	assert(!vl_input_watchdog_expired(&applied, 10000000, 0));

	/* neutral flag overrides contents */
	pkt(p, 3, 0x4000); p[3] = VL_INPUT_FLAG_NEUTRAL;
	assert(vl_input_parse(p, 64, &w, &fl, &seq) == 0 && vl_input_state_is_neutral(&w));

	/* a failing call is reported but state still tracks the request */
	pkt(p, 4, 0x1); assert(vl_input_parse(p, 64, &w, &fl, &seq) == 0);
	fail_next = 1; ncalls = 0; assert(vl_input_apply(&ops, &applied, &w) < 0 && applied.buttons == 1);

	puts("vl_input: layout, validation, minimal diffs, keepalive, release-all, watchdog and neutral flag passed");
	return 0;
}
