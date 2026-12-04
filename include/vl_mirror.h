/* Vita Link Mirror over the vitastream USB device: the Deck's screen on the Vita's panel.
 * GPL-3.0 (part of the vitastream-vitalink fork). */
#ifndef VL_MIRROR_H
#define VL_MIRROR_H

#include <psp2kern/udcd.h>

#include "vl_mirror_proto.h"

/* Starts the worker. The OUT endpoint is the one the control packets use (interface 4). */
int vl_mirror_init(SceUdcdEndpoint *endpoint);
int vl_mirror_term(void);

/* Alternate setting of interface 4: 1 = mirror (frames in), anything else = control packets. */
void vl_mirror_on_setting(int alternate_setting);

void vl_mirror_on_configure(void);
void vl_mirror_on_attach(void);
void vl_mirror_on_detach(void);

/* 1 while mirror mode owns the OUT endpoint (the input module must stay quiet). */
int vl_mirror_active(void);

/* Fills up to `length` bytes with the controller reply for an EP0 vendor read.
 * Returns the number of bytes written (0 when mirror mode is not running). */
int vl_mirror_read_input(void *buffer, unsigned int length);

#endif
