/* Serializes the configuration the way SceUdcd + vitastream's hook do and
 * parses it the way a host does, for both speeds. Guards against the classic
 * enumeration breakers: wrong wTotalLength, wrong bNumInterfaces, endpoint
 * table order drifting from interface serialization order. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <psp2kern/udcd.h>
#include "usb_descriptors.h"

static int serialize(const SceUdcdConfigDescriptor *c, unsigned char *out)
{
	int n = 0, i, a, e;
	const SceUdcdEndpointDescriptor *next_ep = NULL;
	memcpy(out, c, 9); n = 9;
	memcpy(out + n, interface_association_descriptor, 8); n += 8;	/* hook */
	for (i = 0; i < c->bNumInterfaces; i++) {
		const SceUdcdInterfaceSettings *s = &c->settings[i];
		for (a = 0; a < s->numDescriptors; a++) {
			const SceUdcdInterfaceDescriptor *d = &s->descriptors[a];
			memcpy(out + n, d, 9); n += 9;
			if (d->extraLength) memcpy(out + n, d->extra, d->extraLength);
			n += d->extraLength;
			for (e = 0; e < d->bNumEndpoints; e++) {
				const SceUdcdEndpointDescriptor *ep = &d->endpoints[e];
				/* flat endpoint storage must follow serialization order */
				if (next_ep) assert(ep == next_ep);
				next_ep = ep + 1;
				out[n] = ep->bLength; out[n + 1] = ep->bDescriptorType; out[n + 2] = ep->bEndpointAddress;
				out[n + 3] = ep->bmAttributes; out[n + 4] = ep->wMaxPacketSize & 0xff;
				out[n + 5] = ep->wMaxPacketSize >> 8; out[n + 6] = ep->bInterval; n += 7;
				if (ep->extraLength) memcpy(out + n, ep->extra, ep->extraLength);
				n += ep->extraLength;
			}
		}
	}
	return n;
}

static void check(const SceUdcdConfigDescriptor *c, const char *speed, int mps)
{
	unsigned char b[1024]; int n = serialize(c, b), off, ifaces = 0, seen_vendor = 0, vendor_eps = 0;
	int cur_class = -1;
	assert(n == c->wTotalLength + 8);	/* hook adds the UVC IAD and bumps wTotalLength */
	assert(c->bNumInterfaces == interface.numInterfaces && c->bNumInterfaces == 5);
	for (off = 0; off < n; off += b[off]) {
		assert(b[off] >= 2 && off + b[off] <= n);	/* host-style walk ends exactly */
		if (b[off + 1] == USB_DT_INTERFACE) {
			cur_class = b[off + 5];
			if (b[off + 3] == 0) ifaces++;
			if (cur_class == 0xFF) {
				seen_vendor = 1;
				assert(b[off + 2] == VITALINK_INPUT_INTERFACE && b[off + 4] == 1);
				assert(b[off + 6] == 'V' && b[off + 7] == 'L');
			}
		}
		if (b[off + 1] == USB_DT_ENDPOINT && cur_class == 0xFF) {
			vendor_eps++;
			assert(b[off] == 7 && (b[off + 2] & 0x80) == 0);
			assert((b[off + 4] | (b[off + 5] << 8)) == mps);
#ifndef VITALINK_INPUT_BULK
			assert(b[off + 3] == USB_ENDPOINT_TYPE_INTERRUPT);
#else
			assert(b[off + 3] == USB_ENDPOINT_TYPE_BULK);
#endif
		}
	}
	assert(off == n && ifaces == 5 && seen_vendor && vendor_eps == 1);
	/* the vendor interface is last: interfaces 0-3 serialize exactly as stock */
	printf("descriptors %s: %d bytes on the wire, 5 interfaces, vendor OUT endpoint ok\n", speed, n);
}

int main(void)
{
	assert(sizeof(endpoints) / sizeof(endpoints[0]) == 4);
	assert(endpoints[3].direction == USB_ENDPOINT_OUT && endpoints[3].driverEndpointNumber == 3);
	check(&confdesc_hi, "high-speed", VL_INPUT_EP_MPS_HI);
	check(&confdesc_full, "full-speed", 0x40);
	return 0;
}
