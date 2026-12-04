/* Vita Link: audio start runs in the plugin's thread with bounded retries (no callback waits). */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "audio_ctl_core.h"

#define ILLEGAL_CONTEXT ((int)0x80027101)

static struct {
	int results[16], calls, pending, abort_after_waits, waits, records, gave_up;
	unsigned int waited[16];
	int cancel_after_calls;
} m;

static int fake_start(void *ctx)
{
	(void)ctx;
	int r = m.results[m.calls < 16 ? m.calls : 15];
	m.calls++;
	if (m.cancel_after_calls && m.calls == m.cancel_after_calls)
		m.pending = 0;
	return r;
}
static int fake_pending(void *ctx) { (void)ctx; return m.pending; }
static int fake_wait(void *ctx, unsigned int us)
{
	(void)ctx;
	m.waited[m.waits++] = us;
	return m.abort_after_waits && m.waits >= m.abort_after_waits;
}
static void fake_record(void *ctx, const char *stage, int value)
{
	(void)ctx; (void)value;
	m.records++;
	if (!strcmp(stage, "audio start gave up"))
		m.gave_up++;
}
static const struct AudioStartOps ops = {fake_start, fake_pending, fake_wait, fake_record, 0};

static void reset(void) { memset(&m, 0, sizeof(m)); m.pending = 1; }

int main(void)
{
	int i, checks = 0;

	/* backoff: 20, 40, 80, 160, 320, then capped at 500 ms */
	assert(audio_start_backoff_us(0) == 0);
	assert(audio_start_backoff_us(1) == 20000 && audio_start_backoff_us(2) == 40000);
	assert(audio_start_backoff_us(5) == 320000 && audio_start_backoff_us(6) == 500000);
	assert(audio_start_backoff_us(40) == 500000); checks += 4;

	/* stop before start; nothing queued = idle */
	assert(audio_ctl_next(1, 1) == AUDIO_CTL_ACTION_STOP);
	assert(audio_ctl_next(0, 1) == AUDIO_CTL_ACTION_START);
	assert(audio_ctl_next(0, 0) == AUDIO_CTL_ACTION_IDLE); checks += 3;

	/* first try works: one call, no waiting */
	reset();
	assert(audio_start_with_retry(&ops) == 0 && m.calls == 1 && m.waits == 0); checks++;

	/* the field failure: ILLEGAL_CONTEXT twice, then the start works */
	reset(); m.results[0] = ILLEGAL_CONTEXT; m.results[1] = ILLEGAL_CONTEXT; m.results[2] = 0;
	assert(audio_start_with_retry(&ops) == 0 && m.calls == 3 && m.waits == 2);
	assert(m.waited[0] == 20000 && m.waited[1] == 40000 && m.gave_up == 0); checks += 2;

	/* never works: bounded, gives up after AUDIO_START_MAX_ATTEMPTS and says so */
	reset(); for (i = 0; i < 16; i++) m.results[i] = -3;
	assert(audio_start_with_retry(&ops) == -3 && m.calls == AUDIO_START_MAX_ATTEMPTS);
	assert(m.waits == AUDIO_START_MAX_ATTEMPTS - 1 && m.gave_up == 1); checks += 2;
	{
		unsigned int total = 0;
		for (i = 0; i < m.waits; i++) total += m.waited[i];
		assert(total < 4000000); checks++;	/* worst case stays under 4 s */
	}

	/* host went back to alt 0 (stop) while waiting: abort, no more starts */
	reset(); for (i = 0; i < 16; i++) m.results[i] = ILLEGAL_CONTEXT; m.abort_after_waits = 1;
	assert(audio_start_with_retry(&ops) == ILLEGAL_CONTEXT && m.calls == 1 && m.gave_up == 0); checks++;

	/* request withdrawn before the first try: nothing started */
	reset(); m.pending = 0;
	assert(audio_start_with_retry(&ops) == AUDIO_START_CANCELLED && m.calls == 0); checks++;

	/* withdrawn after a failure: stops retrying, reports the error */
	reset(); m.results[0] = -5; m.results[1] = 0; m.cancel_after_calls = 1;
	assert(audio_start_with_retry(&ops) == -5 && m.calls == 1); checks++;

	/* every attempt is recorded (attempt number + result) for the DIAGNOSTIC build */
	reset(); m.results[0] = -5;
	audio_start_with_retry(&ops);
	assert(m.records == 4); checks++;

	printf("audio ctl: %d checks passed\n", checks);
	return 0;
}
