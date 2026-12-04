#ifndef AUDIO_CTL_CORE_H
#define AUDIO_CTL_CORE_H

/*
 * Vita Link: USB audio start, moved out of the SceUdcd change-setting callback.
 *
 * The host selecting alternate setting 1 used to call uac_audio_start() inside the
 * callback. When the previous audio session had not fully stopped yet, the start had
 * to wait for it there, the kernel refused the wait (0x80027101, ILLEGAL_CONTEXT),
 * and nothing retried: the host listened to an endpoint that never sent a packet.
 * Now the callback only raises a request; the plugin's own control thread waits for
 * the previous session to stop and retries a failed start with a bounded backoff.
 * This file is the pure part (no kernel calls) so the host tests can drive it.
 */

#define AUDIO_START_MAX_ATTEMPTS	10
#define AUDIO_START_BACKOFF_FIRST_US	20000u
#define AUDIO_START_BACKOFF_MAX_US	500000u

/* Returned by audio_start_with_retry() when the request went away before a start. */
#define AUDIO_START_CANCELLED		1

enum AudioCtlAction {
	AUDIO_CTL_ACTION_IDLE = 0,
	AUDIO_CTL_ACTION_STOP,
	AUDIO_CTL_ACTION_START
};

struct AudioStartOps {
	int (*start)(void *ctx);			/* uac_audio_start() */
	int (*pending)(void *ctx);			/* start still wanted? */
	int (*wait_us)(void *ctx, unsigned int us);	/* nonzero = abort (stop/exit/shutdown) */
	void (*record)(void *ctx, const char *stage, int value);
	void *ctx;
};

/* Wait before retry number `failures` (1 = after the first failure): 20, 40, 80 ... ms, max 500 ms. */
unsigned int audio_start_backoff_us(unsigned int failures);

/* A queued stop always runs before a queued start, so alt 0 -> alt 1 restarts cleanly. */
enum AudioCtlAction audio_ctl_next(int stop_requested, int start_pending);

/* Start, retrying failures with backoff. Returns the start result (>= 0 success), the last
 * error after AUDIO_START_MAX_ATTEMPTS or an abort, or AUDIO_START_CANCELLED. */
int audio_start_with_retry(const struct AudioStartOps *ops);

#endif
