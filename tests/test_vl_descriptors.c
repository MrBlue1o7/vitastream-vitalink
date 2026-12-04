/* Serializes the configuration the way SceUdcd + vitastream's hook do and
 * parses it the way a host does, for both speeds. Guards against the classic
 * enumeration breakers: wrong wTotalLength, wrong bNumInterfaces, endpoint
 * table order drifting from interface serialization order, and the mirror
 * alternate setting appearing without its bulk endpoint (or the other way
 * round). */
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

static void check(const SceUdcdConfigDescriptor *c, const char *speed, int mps, int mirror_mps)
{
	unsigned char b[1024];
	int n = serialize(c, b), off, ifaces = 0, seen_vendor = 0, vendor_eps = 0, seen_mirror = 0;
	int cur_class = -1, cur_alt = -1, cur_if = -1;

	assert(n == c->wTotalLength + 8);	/* hook adds the UVC IAD and bumps wTotalLength */
	assert(c->bNumInterfaces == interface.numInterfaces && c->bNumInterfaces == 5);
	assert(n == UAC_CONFIG_DESCRIPTOR_LENGTH + 8);
	for (off = 0; off < n; off += b[off]) {
		assert(b[off] >= 2 && off + b[off] <= n);	/* host-style walk ends exactly */
		if (b[off + 1] == USB_DT_INTERFACE) {
			cur_class = b[off + 5];
			cur_if = b[off + 2];
			cur_alt = b[off + 3];
			if (cur_alt == 0)
				ifaces++;
			if (cur_class == 0xFF) {
				seen_vendor = 1;
				assert(cur_if == VITALINK_INPUT_INTERFACE && b[off + 4] == 1);
				assert(b[off + 6] == 'V' && b[off + 7] == 'L');
				if (cur_alt == VL_MIRROR_ALTERNATE)
					seen_mirror = 1;
				else
					assert(cur_alt == 0);
			}
		}
		if (b[off + 1] == USB_DT_ENDPOINT && cur_class == 0xFF) {
			int size = b[off + 4] | (b[off + 5] << 8);

			vendor_eps++;
			assert(b[off] == 7 && (b[off + 2] & 0x80) == 0);
			if (cur_alt == VL_MIRROR_ALTERNATE) {
				/* the mirror endpoint is always bulk and always the larger one */
				assert(b[off + 3] == USB_ENDPOINT_TYPE_BULK);
				assert(size == mirror_mps);
			} else {
				assert(size == mps);
#ifndef VITALINK_INPUT_BULK
				assert(b[off + 3] == USB_ENDPOINT_TYPE_INTERRUPT);
#else
				assert(b[off + 3] == USB_ENDPOINT_TYPE_BULK);
#endif
			}
		}
	}
	assert(off == n && ifaces == 5 && seen_vendor);
	assert(vendor_eps == VL_MIRROR_SETTINGS);	/* one endpoint per alternate setting */
#ifdef VITALINK_MIRROR
	assert(seen_mirror == 1);
	assert(VL_MIRROR_SETTINGS == 2);
#else
	assert(seen_mirror == 0);
	assert(VL_MIRROR_SETTINGS == 1);
#endif
	printf("descriptors %s: %d bytes on the wire, 5 interfaces, %d vendor endpoint(s), "
	       "mirror alternate %s\n", speed, n, vendor_eps,
#ifdef VITALINK_MIRROR
	       "present"
#else
	       "not offered"
#endif
	       );
}

int main(void)
{
	assert(sizeof(endpoints) / sizeof(endpoints[0]) == 4);
	assert(endpoints[3].direction == USB_ENDPOINT_OUT && endpoints[3].driverEndpointNumber == 3);
	assert(confdesc_hi.bNumInterfaces == 5 && confdesc_full.bNumInterfaces == 5);
	check(&confdesc_hi, "high-speed", VL_INPUT_EP_MPS_HI, VL_MIRROR_EP_MPS_HI);
	check(&confdesc_full, "full-speed", 0x40, VL_MIRROR_EP_MPS_FS);
	return 0;
}
