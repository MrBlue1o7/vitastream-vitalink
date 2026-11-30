/* Vita Link wired input over the vitastream USB device. GPL-3.0. */
#ifndef VL_INPUT_H
#define VL_INPUT_H

#include <psp2kern/udcd.h>

int vl_input_init(SceUdcdEndpoint *endpoint);	/* creates + starts the input thread */
int vl_input_term(void);			/* stops thread, releases inputs */
void vl_input_on_configure(void);		/* driver configured: arm OUT endpoint */
void vl_input_on_attach(void);			/* cable attached (also after a replug): arm OUT endpoint */
void vl_input_on_detach(void);			/* cable/stop/suspend: release everything now */

#endif
