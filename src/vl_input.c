/*
 * Vita Link wired input: receives 64-byte state packets on the vendor
 * interface's OUT endpoint and injects them through vitacompanion_kernel's
 * exported API (resolved at run time; nothing is linked against it).
 *
 * Rules kept from vitastream/udcd precedent:
 *  - USB completion callbacks only record and signal; all work and every
 *    re-arm happens on our own thread.
 *  - A request struct is never resubmitted while SceUdcd may still own it.
 *  - Any loss of the link (detach, driver stop, 250 ms without a packet)
 *    releases everything this module pressed.
 *
 * GPL-3.0 (part of the vitastream-vitalink fork).
 */
#include <psp2kern/kernel/cpu.h>
#include <psp2kern/kernel/sysmem.h>
#include <psp2kern/kernel/threadmgr.h>
#include <psp2kern/udcd.h>
#include <taihen.h>
#include <stdint.h>
#include <string.h>

#include "diagnostic.h"
#ifdef DIAGNOSTIC
#include <psp2kern/ctrl.h>
#endif
#include "vl_input.h"
#include "settings.h"
#include "vl_input_core.h"

int module_get_export_func(SceUID pid, const char *module_name,
			   uint32_t library_nid, uint32_t function_nid,
			   uintptr_t *function);

/* vitacompanion 1.11, library VitaCompanionKernel (verified from a byte-identical rebuild). */
#define VC_MODULE_NAME		"vitacompanion_kernel"
#define VC_LIBRARY_NID		0xD82AE4B1
#define VC_NID_GET_API_VERSION	0xCC4DAD42
#define VC_NID_SET_BUTTONS	0xDA4844AA
#define VC_NID_SET_ANALOG	0xDA015A79
#define VC_NID_SET_TOUCH	0xC6C5B078
#define VC_REQUIRED_ABI		3

#define EV_RX		0x01
#define EV_CONFIGURED	0x02
#define EV_DETACHED	0x04
#define EV_QUIT		0x08

#define TICK_US			20000	/* watchdog resolution */
#define RESOLVE_RETRY_US	1000000
#define CANCEL_GRACE_US		100000

static SceUdcdEndpoint *g_ep;
static SceUID g_thread = -1, g_evf = -1;
static SceUdcdDeviceRequest g_req;
static uint8_t g_rx_buf[VL_INPUT_PACKET_SIZE] __attribute__((aligned(64)));
static volatile int g_in_flight, g_configured, g_run;
static volatile int g_rx_code, g_rx_len;

static struct vl_input_ops g_ops;
static int g_ops_ready;
static uint64_t g_next_resolve_us;
static struct vl_input_state g_applied;

/* Counters, readable in a DEBUG build; first events go to the diagnostic log. */
static unsigned int g_packets, g_bad_packets, g_dropped_no_vc, g_seq_gaps, g_watchdog_releases;
static int g_logged_first_packet, g_logged_arm_error, g_logged_armed;
static uint16_t g_last_seq;
static volatile int g_paused;	/* mirror mode owns the OUT endpoint */

static void rx_complete(SceUdcdDeviceRequest *req)
{
	g_rx_code = req->returnCode;
	g_rx_len = req->transmitted;
	g_in_flight = 0;
	ksceKernelSetEventFlag(g_evf, EV_RX);
}

static int arm_recv(void)
{
	int ret;

	memset(&g_req, 0, sizeof(g_req));
	g_req.endpoint = g_ep;
	g_req.data = g_rx_buf;
	g_req.size = VL_INPUT_PACKET_SIZE;
	g_req.onComplete = rx_complete;
	ksceKernelDcacheCleanInvalidateRange(g_rx_buf, sizeof(g_rx_buf));
	g_in_flight = 1;
	ret = ksceUdcdReqRecv(&g_req);
	if (ret >= 0 && !g_logged_armed) {
		diagnostic_record("vitalink input: OUT endpoint armed", ret);
		g_logged_armed = 1;
	}
	if (ret < 0) {
		g_in_flight = 0;
		if (!g_logged_arm_error) {
			diagnostic_record("vitalink input: arm OUT endpoint failed", ret);
			g_logged_arm_error = 1;
		}
	}
	return ret;
}

static int resolve_vitacompanion(uint64_t now)
{
	uintptr_t f_ver = 0, f_btn = 0, f_ana = 0, f_tch = 0;
	int ver;

	if (g_ops_ready)
		return 1;
	if (now < g_next_resolve_us)
		return 0;
	g_next_resolve_us = now + RESOLVE_RETRY_US;

	if (module_get_export_func(KERNEL_PID, VC_MODULE_NAME, VC_LIBRARY_NID, VC_NID_GET_API_VERSION, &f_ver) < 0 ||
	    module_get_export_func(KERNEL_PID, VC_MODULE_NAME, VC_LIBRARY_NID, VC_NID_SET_BUTTONS, &f_btn) < 0 ||
	    module_get_export_func(KERNEL_PID, VC_MODULE_NAME, VC_LIBRARY_NID, VC_NID_SET_ANALOG, &f_ana) < 0 ||
	    module_get_export_func(KERNEL_PID, VC_MODULE_NAME, VC_LIBRARY_NID, VC_NID_SET_TOUCH, &f_tch) < 0)
		return 0;	/* not loaded (yet): input packets are ignored, nothing else changes */

	ver = ((int (*)(void))f_ver)();
	diagnostic_record("vitalink input: vitacompanion ABI", ver);
	if (ver != VC_REQUIRED_ABI) {
		g_next_resolve_us = UINT64_MAX;	/* never call an ABI we don't know */
		return 0;
	}
	g_ops.set_buttons = (int (*)(uint32_t, int))f_btn;
	g_ops.set_analog = (int (*)(int, int, int, int))f_ana;
	g_ops.set_touch = (int (*)(int, int, int, int))f_tch;
	g_ops_ready = 1;
	return 1;
}

#ifdef DIAGNOSTIC
/* Button trace (diagnostic builds only): logs the buttons each packet asks for and,
 * every input tick, what SceCtrl's kernel view reports when it changes - including
 * the Vita's own physical buttons, so Deck LB/RB can be compared with real L/R. */
#define VL_TRACE_MAX		240
#define SCECTRL_NID_PEEK_POSITIVE	0xEA1D3A34	/* ksceCtrlPeekBufferPositive */
static int g_trace_n, g_peek_state;	/* g_peek_state: 0 unresolved, 1 ok, -1 unavailable */
static uint32_t g_trace_wanted = 0xFFFFFFFFu, g_trace_seen = 0xFFFFFFFFu;
static int (*g_peek)(int, SceCtrlData *, int);

static void trace_wanted(uint32_t buttons)
{
	if (buttons == g_trace_wanted || g_trace_n >= VL_TRACE_MAX)
		return;
	g_trace_wanted = buttons;
	g_trace_n++;
	diagnostic_record("vitalink trace: packet buttons", (int)buttons);
}

static void trace_tick(void)
{
	SceCtrlData d;
	uintptr_t f = 0;

	if (g_trace_n >= VL_TRACE_MAX || g_peek_state < 0)
		return;
	if (!g_peek_state) {
		if (module_get_export_func(KERNEL_PID, "SceCtrl", TAI_ANY_LIBRARY, SCECTRL_NID_PEEK_POSITIVE, &f) < 0) {
			g_peek_state = -1;
			diagnostic_record("vitalink trace: SceCtrl peek unavailable", 0);
			return;
		}
		g_peek = (int (*)(int, SceCtrlData *, int))f;
		g_peek_state = 1;
	}
	memset(&d, 0, sizeof(d));
	if (g_peek(0, &d, 1) < 0)
		return;
	if (d.buttons == g_trace_seen)
		return;
	g_trace_seen = d.buttons;
	g_trace_n++;
	diagnostic_record("vitalink trace: SceCtrl kernel sees", (int)d.buttons);
}
#else
static inline void trace_wanted(uint32_t buttons) { (void)buttons; }
static inline void trace_tick(void) { }
#endif

static void release_all(void)
{
	if (g_ops_ready && !vl_input_state_is_neutral(&g_applied))
		vl_input_release_all(&g_ops, &g_applied);
}

static void cancel_pending(void)
{
	SceUInt64 start;

	if (!g_in_flight)
		return;
	ksceUdcdReqCancelAll(g_ep);
	start = ksceKernelGetSystemTimeWide();
	while (g_in_flight && ksceKernelGetSystemTimeWide() - start < CANCEL_GRACE_US)
		ksceKernelDelayThread(1000);
	if (g_in_flight) {
		/* SceUdcd never called back; it has dropped the request on reset. */
		diagnostic_record("vitalink input: cancel without completion", 0);
		g_in_flight = 0;
	}
}

static void handle_packet(uint64_t now, uint64_t *last_rx)
{
	struct vl_input_state wanted;
	uint8_t flags = 0;
	uint16_t seq = 0;
	int code = g_rx_code, len = g_rx_len;

	if (code != SCE_UDCD_RETCODE_SUCCESS)
		return;	/* cancelled by detach/reset */
	ksceKernelDcacheInvalidateRange(g_rx_buf, sizeof(g_rx_buf));
	if (vl_input_parse(g_rx_buf, (unsigned int)len, &wanted, &flags, &seq) < 0) {
		g_bad_packets++;
		return;
	}
	if (g_packets && (uint16_t)(g_last_seq + 1) != seq)
		g_seq_gaps++;
	g_last_seq = seq;
	g_packets++;
	*last_rx = now;
	if (!g_logged_first_packet) {
		diagnostic_record("vitalink input: first packet", seq);
		g_logged_first_packet = 1;
	}
	vitastream_screen_request(wanted.display);	/* before the vitacompanion check: independent */
	if (!resolve_vitacompanion(now)) {
		g_dropped_no_vc++;
		return;
	}
	trace_wanted(wanted.buttons);
	vl_input_apply(&g_ops, &g_applied, &wanted);
}

static int input_thread(SceSize args, void *argp)
{
	uint64_t last_rx = 0;

	(void)args;
	(void)argp;

	while (g_run) {
		unsigned int bits = 0;
		SceUInt timeout = TICK_US;
		uint64_t now;

		ksceKernelWaitEventFlag(g_evf, EV_RX | EV_CONFIGURED | EV_DETACHED | EV_QUIT,
			SCE_EVENT_WAITOR | SCE_EVENT_WAITCLEAR_PAT, &bits, &timeout);
		now = ksceKernelGetSystemTimeWide();

		if (bits & EV_QUIT)
			break;
		if (bits & EV_RX)
			handle_packet(now, &last_rx);
		if (bits & EV_DETACHED) {
			cancel_pending();
			release_all();
			vitastream_screen_request(VL_INPUT_DISPLAY_DEFAULT);
		}
		if (bits & EV_CONFIGURED) {
			/* New configuration: drop anything left from a previous link. */
			cancel_pending();
			release_all();
			last_rx = now;
		}
		trace_tick();
		if (g_paused) {
			/* Mirror mode: the other module owns this endpoint. */
			cancel_pending();
			release_all();
			last_rx = now;
		} else if (g_configured && !g_in_flight) {
			arm_recv();	/* on failure we retry next tick (20 ms) */
		}

		if (now - last_rx > VL_INPUT_DISPLAY_TIMEOUT_US)	/* host gone: panel back on */
			vitastream_screen_request(VL_INPUT_DISPLAY_DEFAULT);
		if (!g_paused && g_ops_ready && vl_input_watchdog_expired(&g_applied, now, last_rx)) {
			release_all();
			g_watchdog_releases++;
		}
	}

	cancel_pending();
	release_all();
	return 0;
}

void vl_input_on_configure(void)
{
	if (g_evf < 0)
		return;
	g_configured = 1;
	ksceKernelSetEventFlag(g_evf, EV_CONFIGURED);
}

void vl_input_on_attach(void)
{
	/* On 3.60 SceUdcd calls configure() once at driver start (before the bus
	 * runs: arm fails with BUS_DRIVER_NOT_STARTED) and NOT again after a
	 * replug. attach() is called on every connection, so arm from here too;
	 * the thread retries every 20 ms until the bus accepts the request. */
	if (g_evf < 0)
		return;
	g_configured = 1;
	g_logged_armed = 0;
	ksceKernelSetEventFlag(g_evf, EV_CONFIGURED);
}

void vl_input_on_detach(void)
{
	if (g_evf < 0)
		return;
	g_configured = 0;
	ksceKernelSetEventFlag(g_evf, EV_DETACHED);
}

void vl_input_set_paused(int paused)
{
	g_paused = paused ? 1 : 0;
	if (g_evf >= 0)
		ksceKernelSetEventFlag(g_evf, EV_CONFIGURED);	/* wake the thread to act on it */
}

int vl_input_paused(void)
{
	return g_paused;
}

int vl_input_init(SceUdcdEndpoint *endpoint)
{
	int ret;

	g_ep = endpoint;
	memset(&g_applied, 0, sizeof(g_applied));
	g_applied.stick_x[0] = g_applied.stick_y[0] = 128;
	g_applied.stick_x[1] = g_applied.stick_y[1] = 128;

	g_evf = ksceKernelCreateEventFlag("vl_input_evf", 0, 0, NULL);
	if (g_evf < 0)
		return g_evf;
	g_thread = ksceKernelCreateThread("vl_input_thread", input_thread, 0x3C, 0x1000, 0, 0x10000, 0);
	if (g_thread < 0) {
		ret = g_thread;
		goto err_evf;
	}
	g_run = 1;
	ret = ksceKernelStartThread(g_thread, 0, NULL);
	if (ret < 0) {
		g_run = 0;
		ksceKernelDeleteThread(g_thread);
		g_thread = -1;
		goto err_evf;
	}
	return 0;

err_evf:
	ksceKernelDeleteEventFlag(g_evf);
	g_evf = -1;
	return ret;
}

int vl_input_term(void)
{
	if (g_thread >= 0) {
		g_run = 0;
		g_configured = 0;
		ksceKernelSetEventFlag(g_evf, EV_QUIT);
		if (ksceKernelWaitThreadEnd(g_thread, NULL, NULL) < 0)
			return -1;
		ksceKernelDeleteThread(g_thread);
		g_thread = -1;
	}
	if (g_evf >= 0) {
		ksceKernelDeleteEventFlag(g_evf);
		g_evf = -1;
	}
	return 0;
}
