/*
 * Vita Link Mirror: receives the Deck's screen on the vendor interface's OUT endpoint while
 * alternate setting 1 is selected, and answers EP0 vendor reads with the Vita's controller state.
 *
 * The rules from vitastream's USB code apply unchanged:
 *  - completion callbacks only record and signal; all work and every re-arm happen on our thread;
 *  - a request is never resubmitted while SceUdcd may still own it;
 *  - losing the link (detach, alt 0, 500 ms of silence) stops drawing and reports "not alive".
 *
 * No memory is allocated and no framebuffer is created: frames are converted straight into the
 * panel buffer the system is already scanning out. That keeps the risk to "the picture does not
 * appear" instead of "the console runs out of a scarce pool".
 *
 * GPL-3.0 (part of the vitastream-vitalink fork).
 */
#include <psp2kern/ctrl.h>
#include <psp2kern/display.h>
#include <psp2kern/kernel/cpu.h>
#include <psp2kern/kernel/threadmgr.h>
#include <psp2kern/udcd.h>
#include <taihen.h>
#include <stdint.h>
#include <string.h>

#include "diagnostic.h"
#include "vl_input.h"
#include "vl_mirror.h"
#include "vl_mirror_core.h"

int module_get_export_func(SceUID pid, const char *module_name,
			   uint32_t library_nid, uint32_t function_nid,
			   uintptr_t *function);

#define EV_RX			0x01
#define EV_CONTROL		0x02
#define EV_QUIT			0x04

#define TICK_US			20000
#define ALIVE_TIMEOUT_US	500000
#define PAUSE_GRACE_US		60000	/* let vl_input cancel its request before we arm */

/* One frame: 480x272 RGB565 is 261 KiB, which fits the visible bandwidth with room to spare
 * (30 fps = 7.8 MB/s) and needs no scaling on either side. */
#define VL_MIRROR_WIDTH		480
#define VL_MIRROR_HEIGHT	272
#define VL_MIRROR_DISPLAY_WIDTH	960
#define VL_MIRROR_DISPLAY_HEIGHT 544

/* One USB transfer must fit here; the host keeps records at ~32 KiB. */
#define VL_MIRROR_RX_MAX	(VL_MIRROR_HEADER_SIZE + 32768u)

#define SCE_DISPLAY_A8B8G8R8	0	/* SceDisplayPixelFormat value of the panel buffer */
#define SCECTRL_NID_PEEK_POSITIVE 0xEA1D3A34

static SceUdcdEndpoint *g_ep;
static SceUID g_thread = -1, g_evf = -1;
static SceUdcdDeviceRequest g_req;
static uint8_t g_rx_buf[VL_MIRROR_RX_MAX] __attribute__((aligned(64)));
static uint16_t g_frame[VL_MIRROR_WIDTH * VL_MIRROR_HEIGHT] __attribute__((aligned(64)));

static volatile int g_run, g_configured, g_in_flight, g_want_on, g_on;
static volatile int g_rx_code, g_rx_len;
static volatile uint64_t g_paused_since, g_last_rx;
static uint64_t g_shown;
static unsigned int g_frames, g_bad_records, g_dropped_frames;

static struct vl_mirror_assembly g_assembly;
static int (*g_peek)(int, SceCtrlData *, int);

static void rx_complete(SceUdcdDeviceRequest *req)
{
	g_rx_code = req->returnCode;
	g_rx_len = (int)req->transmitted;
	g_in_flight = 0;
	ksceKernelSetEventFlag(g_evf, EV_RX);
}

static int arm_recv(void)
{
	int ret;

	memset(&g_req, 0, sizeof(g_req));
	g_req.endpoint = g_ep;
	g_req.data = g_rx_buf;
	g_req.size = sizeof(g_rx_buf);
	g_req.onComplete = rx_complete;
	ksceKernelDcacheCleanInvalidateRange(g_rx_buf, sizeof(g_rx_buf));
	g_in_flight = 1;
	ret = ksceUdcdReqRecv(&g_req);
	if (ret < 0)
		g_in_flight = 0;
	return ret;
}

static void cancel_pending(void)
{
	SceUInt64 start;

	if (!g_in_flight)
		return;
	ksceUdcdReqCancelAll(g_ep);
	start = ksceKernelGetSystemTimeWide();
	while (g_in_flight && ksceKernelGetSystemTimeWide() - start < 100000)
		ksceKernelDelayThread(1000);
	if (g_in_flight) {
		/* SceUdcd never called back; it dropped the request on reset. */
		diagnostic_record("mirror: cancel without completion", 0);
		g_in_flight = 0;
	}
}

static int resolve_ctrl(void)
{
	uintptr_t function = 0;

	if (g_peek)
		return 1;
	if (module_get_export_func(KERNEL_PID, "SceCtrl", TAI_ANY_LIBRARY,
				   SCECTRL_NID_PEEK_POSITIVE, &function) < 0)
		return 0;
	g_peek = (int (*)(int, SceCtrlData *, int))function;
	return 1;
}

/* Converts the assembled frame into the buffer the panel is already showing. */
static void present_frame(uint16_t frame_id)
{
	SceDisplayFrameBuf buffer;

	memset(&buffer, 0, sizeof(buffer));
	buffer.size = sizeof(buffer);
	if (ksceDisplayGetFrameBuf(&buffer, SCE_DISPLAY_SETBUF_IMMEDIATE) < 0 || !buffer.base) {
		g_dropped_frames++;
		return;
	}
	if ((unsigned int)buffer.pixelformat != SCE_DISPLAY_A8B8G8R8) {
		/* Only the Vita's normal 32-bit panel buffer is handled; anything else is a mode we
		 * have never seen and must not guess at. */
		g_dropped_frames++;
		return;
	}
	vl_mirror_blit_rgb565(g_frame, VL_MIRROR_WIDTH, VL_MIRROR_HEIGHT,
			      (uint8_t *)buffer.base, VL_MIRROR_DISPLAY_WIDTH, VL_MIRROR_DISPLAY_HEIGHT,
			      (int)buffer.pitch);
	g_shown = frame_id;
	g_frames++;
}

static void handle_record(uint64_t now)
{
	struct vl_mirror_header header;
	int code = g_rx_code, length = g_rx_len, header_size;

	if (code != SCE_UDCD_RETCODE_SUCCESS)
		return;
	if (length <= 0)
		return;
	ksceKernelDcacheInvalidateRange(g_rx_buf, sizeof(g_rx_buf));
	header_size = vl_mirror_parse_header(g_rx_buf, (unsigned int)length, &header);
	if (header_size < 0) {
		g_bad_records++;
		return;
	}
	g_last_rx = now;
	if (header.type != VL_MIRROR_TYPE_CHUNK)
		return;		/* control and keepalive records carry nothing we need yet */
	if (vl_mirror_assembly_add(&g_assembly, &header, g_rx_buf + header_size,
				   g_frame, sizeof(g_frame)) == 1)
		present_frame(header.frame_id);
}

static void apply_setting(uint64_t now)
{
	int want = g_want_on;

	if (want == g_on)
		return;

	if (want) {
		if (!g_paused_since)
			g_paused_since = now ? now : 1;
		vl_input_set_paused(1);
		if (!vl_input_paused())
			return;
		/* The input thread needs a tick to cancel its own request on this endpoint. */
		if (now && now - g_paused_since < PAUSE_GRACE_US)
			return;
		g_on = 1;
		g_last_rx = now;
		g_shown = 0;
		vl_mirror_assembly_reset(&g_assembly);
		diagnostic_record("mirror: mode on (alternate setting 1)", 0);
	} else {
		if (g_in_flight)
			cancel_pending();
		g_on = 0;
		g_paused_since = 0;
		vl_input_set_paused(0);
		diagnostic_record("mirror: mode off (controls)", 0);
	}
}

static int mirror_thread(SceSize args, void *argp)
{
	(void)args;
	(void)argp;

	while (g_run) {
		unsigned int bits = 0;
		SceUInt timeout = TICK_US;
		uint64_t now;

		ksceKernelWaitEventFlag(g_evf, EV_RX | EV_CONTROL | EV_QUIT,
					SCE_EVENT_WAITOR | SCE_EVENT_WAITCLEAR_PAT, &bits, &timeout);
		now = ksceKernelGetSystemTimeWide();

		if (bits & EV_QUIT)
			break;
		apply_setting(now);
		if (bits & EV_RX)
			handle_record(now);
		if (g_on && g_configured && !g_in_flight && vl_input_paused())
			arm_recv();	/* on failure we retry next tick */
	}

	if (g_in_flight)
		cancel_pending();
	g_on = 0;
	vl_input_set_paused(0);
	return 0;
}

void vl_mirror_on_setting(int alternate_setting)
{
	if (g_evf < 0)
		return;
	g_want_on = alternate_setting == 1 ? 1 : 0;
	ksceKernelSetEventFlag(g_evf, EV_CONTROL);
}

void vl_mirror_on_configure(void)
{
	if (g_evf < 0)
		return;
	g_configured = 1;
	ksceKernelSetEventFlag(g_evf, EV_CONTROL);
}

void vl_mirror_on_attach(void)
{
	if (g_evf < 0)
		return;
	g_configured = 1;
	ksceKernelSetEventFlag(g_evf, EV_CONTROL);
}

void vl_mirror_on_detach(void)
{
	if (g_evf < 0)
		return;
	g_configured = 0;
	g_want_on = 0;
	ksceKernelSetEventFlag(g_evf, EV_CONTROL);
}

int vl_mirror_active(void)
{
	return g_on;
}

int vl_mirror_read_input(void *buffer, unsigned int length)
{
	struct vl_mirror_input_state state;
	SceCtrlData data;
	uint64_t now = ksceKernelGetSystemTimeWide();
	int alive = 0;

	/* Always answer: a host polling this request must never be left with a stalled transfer,
	 * even while the alternate setting is still being applied or after the link has gone. */
	if (!buffer || length < VL_MIRROR_INPUT_SIZE)
		return 0;
	memset(&state, 0, sizeof(state));
	state.lx = state.ly = state.rx = state.ry = 128;
	if (g_on && resolve_ctrl() && g_peek) {
		memset(&data, 0, sizeof(data));
		if (g_peek(0, &data, 1) >= 0) {
			state.buttons = data.buttons;
			state.lx = data.lx;
			state.ly = data.ly;
			state.rx = data.rx;
			state.ry = data.ry;
		}
	}
	if (g_on && g_last_rx && now - g_last_rx < ALIVE_TIMEOUT_US)
		alive = 1;
	vl_mirror_input_pack(&state, (uint16_t)g_shown, alive, buffer, length);
	return (int)VL_MIRROR_INPUT_SIZE;
}

int vl_mirror_init(SceUdcdEndpoint *endpoint)
{
	int ret;

	g_ep = endpoint;
	vl_mirror_assembly_reset(&g_assembly);

	g_evf = ksceKernelCreateEventFlag("vl_mirror_evf", 0, 0, NULL);
	if (g_evf < 0)
		return g_evf;
	g_thread = ksceKernelCreateThread("vl_mirror_thread", mirror_thread, 0x3B, 0x2000, 0, 0x10000, 0);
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

int vl_mirror_term(void)
{
	if (g_thread >= 0) {
		g_run = 0;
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
	g_on = 0;
	return 0;
}
