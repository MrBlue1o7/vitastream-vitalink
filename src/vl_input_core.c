/* Vita Link wired input: packet parsing, state diffing and watchdog. GPL-3.0. */
#include <string.h>
#include "vl_input_core.h"

#define VC_TOUCH_ACTIVE_FLAG 0x100	/* VITACOMPANION_TOUCH_ACTIVE_FLAG (ABI 3) */

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

int vl_input_parse(const void *data, unsigned int size, struct vl_input_state *out, uint8_t *flags, uint16_t *seq)
{
	const uint8_t *p = data;
	int port, slot;

	if (!data || !out || size < VL_INPUT_MIN_SIZE)
		return -1;
	if (p[0] != VL_INPUT_MAGIC0 || p[1] != VL_INPUT_MAGIC1)
		return -2;
	if (p[2] != VL_INPUT_VERSION)
		return -3;

	memset(out, 0, sizeof(*out));
	out->stick_x[0] = out->stick_y[0] = out->stick_x[1] = out->stick_y[1] = 128;	/* centred, as for inactive sticks below */
	if (flags) *flags = p[3];
	if (seq) *seq = rd16(p + 4);
	out->display = p[19] <= VL_INPUT_DISPLAY_OFF ? p[19] : VL_INPUT_DISPLAY_DEFAULT;
	if (p[3] & VL_INPUT_FLAG_NEUTRAL)
		return 0;	/* neutral packet: everything released */

	out->buttons = rd32(p + 8) & VL_INPUT_BUTTON_MASK;
	for (port = 0; port < 2; port++) {
		out->stick_active[port] = (p[16] >> port) & 1;
		out->stick_x[port] = out->stick_active[port] ? p[12 + 2 * port] : 128;
		out->stick_y[port] = out->stick_active[port] ? p[13 + 2 * port] : 128;
	}
	for (port = 0; port < 2; port++) {
		uint8_t mask = p[17 + port];
		const uint8_t *xy = p + (port ? 36 : 20);
		for (slot = 0; slot < VL_INPUT_TOUCH_SLOTS; slot++) {
			uint16_t x = rd16(xy + slot * 4), y = rd16(xy + slot * 4 + 2);
			if (!((mask >> slot) & 1))
				continue;
			if (x > VL_INPUT_TOUCH_MAX_X || y > VL_INPUT_TOUCH_MAX_Y)
				return -4;	/* reject the whole packet rather than guess */
			out->touch_active[port][slot] = 1;
			out->touch_x[port][slot] = x;
			out->touch_y[port][slot] = y;
		}
	}
	return 0;
}

int vl_input_apply(const struct vl_input_ops *ops, struct vl_input_state *applied, const struct vl_input_state *wanted)
{
	int calls = 0, failed = 0, i, port, slot;
	uint32_t press = wanted->buttons & ~applied->buttons;
	uint32_t release = applied->buttons & ~wanted->buttons;

	if (release) { calls++; if (ops->set_buttons(release, 0) < 0) failed = 1; }
	if (press)   { calls++; if (ops->set_buttons(press, 1) < 0) failed = 1; }

	for (i = 0; i < 2; i++) {
		if (wanted->stick_active[i] == applied->stick_active[i] &&
		    (!wanted->stick_active[i] ||
		     (wanted->stick_x[i] == applied->stick_x[i] && wanted->stick_y[i] == applied->stick_y[i])))
			continue;
		calls++;
		if (ops->set_analog(i, wanted->stick_x[i], wanted->stick_y[i], wanted->stick_active[i]) < 0)
			failed = 1;
	}

	for (port = 0; port < 2; port++)
		for (slot = 0; slot < VL_INPUT_TOUCH_SLOTS; slot++) {
			int wa = wanted->touch_active[port][slot], ha = applied->touch_active[port][slot];
			if (wa == ha && (!wa || (wanted->touch_x[port][slot] == applied->touch_x[port][slot] &&
						 wanted->touch_y[port][slot] == applied->touch_y[port][slot])))
				continue;
			calls++;
			if (ops->set_touch(port, slot | (wa ? VC_TOUCH_ACTIVE_FLAG : 0),
					   wa ? wanted->touch_x[port][slot] : 0, wa ? wanted->touch_y[port][slot] : 0) < 0)
				failed = 1;
		}

	*applied = *wanted;
	return failed ? -calls - 1 : calls;
}

int vl_input_state_is_neutral(const struct vl_input_state *s)
{
	struct vl_input_state zero;
	memset(&zero, 0, sizeof(zero));
	return s->buttons == 0 && !s->stick_active[0] && !s->stick_active[1] &&
	       !memcmp(s->touch_active, zero.touch_active, sizeof(zero.touch_active));
}

int vl_input_release_all(const struct vl_input_ops *ops, struct vl_input_state *applied)
{
	struct vl_input_state neutral;
	int i;
	memset(&neutral, 0, sizeof(neutral));
	for (i = 0; i < 2; i++) neutral.stick_x[i] = neutral.stick_y[i] = 128;
	return vl_input_apply(ops, applied, &neutral);
}

int vl_input_watchdog_expired(const struct vl_input_state *applied, uint64_t now_us, uint64_t last_rx_us)
{
	return !vl_input_state_is_neutral(applied) && now_us - last_rx_us >= VL_INPUT_WATCHDOG_US;
}
