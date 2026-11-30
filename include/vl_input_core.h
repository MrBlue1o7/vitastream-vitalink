/* Platform-independent part of Vita Link wired input (host-testable). GPL-3.0. */
#ifndef VL_INPUT_CORE_H
#define VL_INPUT_CORE_H

#include <stdint.h>
#include "vl_input_proto.h"

#define VL_INPUT_WATCHDOG_US	250000u

struct vl_input_state {
	uint32_t buttons;
	uint8_t stick_active[2];
	uint8_t stick_x[2], stick_y[2];
	uint8_t touch_active[2][VL_INPUT_TOUCH_SLOTS];	/* [0] front, [1] rear */
	uint16_t touch_x[2][VL_INPUT_TOUCH_SLOTS], touch_y[2][VL_INPUT_TOUCH_SLOTS];
	uint8_t display;	/* VL_INPUT_DISPLAY_*; not an input, never diffed/applied */
};

/* Calls into vitacompanion_kernel (or a test double). Same signatures as its exports. */
struct vl_input_ops {
	int (*set_buttons)(uint32_t buttons, int pressed);
	int (*set_analog)(int stick, int x, int y, int active);
	int (*set_touch)(int port, int slot_and_active, int x, int y);
};

/* Returns 0 and fills *out on a valid packet; negative reason otherwise. */
int vl_input_parse(const void *data, unsigned int size, struct vl_input_state *out, uint8_t *flags, uint16_t *seq);

/* Applies only the differences between *applied and *wanted, then *applied = *wanted.
 * Returns the number of calls made (negative if any call failed). */
int vl_input_apply(const struct vl_input_ops *ops, struct vl_input_state *applied, const struct vl_input_state *wanted);

/* Releases everything this module pressed (leaves Wi-Fi/vitacompanion's other state alone). */
int vl_input_release_all(const struct vl_input_ops *ops, struct vl_input_state *applied);

/* 1 when the watchdog must release: inputs held and no packet for VL_INPUT_WATCHDOG_US. */
int vl_input_watchdog_expired(const struct vl_input_state *applied, uint64_t now_us, uint64_t last_rx_us);

int vl_input_state_is_neutral(const struct vl_input_state *s);

#endif
