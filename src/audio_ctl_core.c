#include "audio_ctl_core.h"

unsigned int audio_start_backoff_us(unsigned int failures)
{
	unsigned int us = AUDIO_START_BACKOFF_FIRST_US;

	if (failures == 0)
		return 0;
	while (--failures && us < AUDIO_START_BACKOFF_MAX_US)
		us <<= 1;
	return us > AUDIO_START_BACKOFF_MAX_US ? AUDIO_START_BACKOFF_MAX_US : us;
}

enum AudioCtlAction audio_ctl_next(int stop_requested, int start_pending)
{
	if (stop_requested)
		return AUDIO_CTL_ACTION_STOP;
	if (start_pending)
		return AUDIO_CTL_ACTION_START;
	return AUDIO_CTL_ACTION_IDLE;
}

int audio_start_with_retry(const struct AudioStartOps *ops)
{
	int ret = AUDIO_START_CANCELLED;
	unsigned int attempt;

	for (attempt = 1; attempt <= AUDIO_START_MAX_ATTEMPTS; attempt++) {
		if (!ops->pending(ops->ctx))
			return attempt == 1 ? AUDIO_START_CANCELLED : ret;
		ret = ops->start(ops->ctx);
		if (ops->record) {
			ops->record(ops->ctx, "audio start attempt", (int)attempt);
			ops->record(ops->ctx, "audio start attempt result", ret);
		}
		if (ret >= 0)
			return ret;
		if (attempt == AUDIO_START_MAX_ATTEMPTS)
			break;
		if (ops->wait_us(ops->ctx, audio_start_backoff_us(attempt)))
			return ret;
	}
	if (ops->record)
		ops->record(ops->ctx, "audio start gave up", ret);
	return ret;
}
