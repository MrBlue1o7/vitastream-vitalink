# Vita Link fork: wiring analysis and feature directions

Scope: how the fork's USB, kernel and control wiring actually fits together, what
that wiring makes easy or impossible, and which new features are worth building on
it. Based on the source at `b5e4586` (`src/main.c`, `src/vl_input.c`,
`src/vl_input_core.c`, `src/video.c`, `src/audio.c`, `src/audio_route.c`,
`src/audio_relay.c`, `src/settings.c`, `include/usb_descriptors.h`,
`include/vl_input_proto.h`, `docs/vitalink-protocol.md`, `docs/usb-ceiling-2026-09-19.md`).

## 1. The wiring as built

### USB plane

| # | Interface | Class | Endpoint (logical → host) | Direction | Rate |
|---|---|---|---|---|---|
| 0 | VideoControl | 0x0E/1/0 | none | — | — |
| 1 | VideoStreaming | 0x0E/2/0 | `endpoints[1]` IN 1 | host reads NV12 | one request per frame, 512 B MPS HS |
| 2 | AudioControl | 0x01/1/0 | none | — | — |
| 3 | AudioStreaming (alt 1) | 0x01/2/0 | `endpoints[2]` IN 2 | host reads PCM | 192 B / 1 ms, async iso |
| 4 | Vendor `FF/V/L` | vendor | `endpoints[3]` OUT 3 | host writes state | 64 B interrupt, 1 ms |

`include/usb_descriptors.h:323-328` holds the four `SceUdcdEndpoint` slots;
`include/usb_descriptors.h:526` pins the source configuration at 396 bytes
(404 with the UVC IAD the hook inserts), and `tests/test_vl_descriptors.c`
re-serialises both speed variants and checks the vendor interface, so the
descriptor wiring is genuinely tested rather than asserted.

Two structural details matter later:

- The hi-speed and full-speed tables are written out twice
  (`endpdesc_hi`/`endpdesc_full`, `interdesc_hi`/`interdesc_full`,
  `settings_hi`/`settings_full`), and the interface settings index into the
  interface array by hand: `settings_*[4] = {&interdesc_*[5], 0, 1}`
  (`include/usb_descriptors.h:508-514`, `:709-715`). `interdesc_*[4]` is the
  audio alt-1 entry that must *not* appear in the settings list. It works, but
  it is index arithmetic that a new interface will get wrong.
- The IAD insertion hook (`src/main.c:952-978`) is one-shot by comparing
  `dst->wTotalLength == config_descriptor->wTotalLength`. Any future permanent
  descriptor addition must not accidentally make that condition true twice.

### Control plane (what the host can say to the Vita)

There is exactly **one** control byte and one version number:

- Packet byte 19 `display` → `vitastream_screen_request()`
  (`src/vl_input.c:229`, `src/settings.c:29-35`), applied by the video worker
  through `vitastream_screen_update()` (`src/main.c:855-862`), reverted on
  detach, on stream stop, and after `VL_INPUT_DISPLAY_TIMEOUT_US` of silence
  (`src/vl_input.c:261`, `:273-274`).
- Everything else is discovered by `bcdDevice` (`0x0101`, `include/usb_descriptors.h:566`).
  There is no capability query and no vendor class request handler: in
  `uvc_udcd_process_request` the class-interface branch switches on
  `wIndex & 0xFF` for interfaces 0 and 1 only (`src/main.c:327-344`), so a
  request addressed to interface 4 falls through and returns 0. The host learns
  nothing, and a future feature can only be gated by bumping `bcdDevice` again.

### Kernel plane

```
SceUdcd callbacks (attach/detach/configure/processRequest/onComplete)
        │  flag + signal only
        ▼
uvc_thread (0x3C)  ──► IFTU conversion, ksceUdcdReqSend, panel policy, USB recovery
vl_input_thread (0x3C, 20 ms tick) ──► parse, diff, vitacompanion calls, watchdog
uac_capture_thread (0x3A) ──► monitor read → ring → relay DMA
uac_usb_thread (0x38) ──► 32 queued 1 ms iso requests from the ring
```

Every module obeys the same rule — callbacks record and signal, threads do the
work and re-arm — and each keeps its own generation/ownership counters
(`src/audio.c:502-590`, `:613-805`, `src/vl_input.c:238-284`). The runtime NID
resolution pattern (`module_get_export_func` for SceAudio monitor, SceOled/SceLcd,
vitacompanion) exists so the plugin still loads when a module is absent; that
pattern is the template for any new dependency.

## 2. Five facts the wiring imposes on new features

1. **The device has an ear but no voice.** Host→Vita is a 64-byte packet; Vita→host
   is video and audio only. Nothing in the control domain flows back: not applied
   state, not errors, not counters. The fork's own counters
   (`g_packets`, `g_bad_packets`, `g_dropped_no_vc`, `g_seq_gaps`,
   `g_watchdog_releases`, `src/vl_input.c:66-68`) are unreachable in a release
   build. This is the single largest constraint on what can be built next.
2. **The bus is full at the interesting mode.** 960x544 NV12 at 60 FPS needs
   47.0 MB/s; the best measured sustained payload is 45.0 MB/s, which is why
   native capture lands at ~57.45 FPS (`docs/usb-ceiling-2026-09-19.md:136-141`).
   Audio reserves 192 B/ms and the input endpoint 64 B/ms — tiny in bytes, but a
   periodic interrupt also claims transaction slots in every microframe of a
   bulk pipe that is already ~4.4 % short.
3. **Input is a hard dependency on a third-party ABI.** Injection goes through
   vitacompanion 1.11 `VitaCompanionKernel` ABI 3 (`src/vl_input.c:35-42`),
   resolved at run time and never called on an unknown ABI (`:123-126`). If
   vitacompanion is missing, the host sees silent no-ops.
4. **`bcdDevice` is the only compatibility lever**, which forces a version bump
   for every additive feature and gives the host a boolean instead of a set.
5. **Panel, audio and video policy are already worker-applied and reversible**,
   so most "runtime setting" ideas need a request channel, not new plumbing.

## 3. Findings in the code

Ordered by payoff. None of these are renames or style notes.

**F1 — Interface 4 has no vendor control handler (gap).** `src/main.c:327-344`
plus `usb_ep0_req_recv_on_complete` (`:193-200`, only `STREAM_INTERFACE`) means
the natural handshake surface is unused. Cost of adding: one `case` in the
interface branch, one `case` in the recv completion, and a static reply buffer.

**F2 — EP0 is wired for one request at a time with a shared static struct.**
`usb_ep0_req_send` (`:105-124`) and `pending_recv` (`:90-93`, `:128-152`) each
hold a single request and a single 64-byte buffer. Today only UVC probe/commit
uses them and the host serialises control transfers, so it holds. A growing
control plane (multi-request, 100+ byte replies) will trip over it; the reply
buffer must be static and the request non-reentrant by design, or this should be
a small pool with a completion flag.

**F3 — `vl_input_apply` loses accuracy when a call fails.**
`src/vl_input_core.c:52-85` applies a diff and then does `*applied = *wanted`
unconditionally. If the release call for one button fails while the press of
another succeeds, `applied` claims both succeeded; the next packet that asks for
the release finds `applied` already released and issues no call, so that button
stays down for as long as packets keep arriving — the watchdog cannot rescue it,
because it only fires when packets stop. Fix: mark a `resync` flag on any failed
call and re-apply the full state on the next tick; add a failing-op double to
`tests/test_vl_input.c`.

**F4 — Event ordering can discard a good packet.**
In `input_thread` (`src/vl_input.c:250-268`) `EV_RX` is handled before
`EV_CONFIGURED`, and `EV_CONFIGURED` calls `release_all()` and resets `last_rx`.
A packet that lands in the same wait as a configure/attach notification is
therefore applied and immediately released. Harmless today because the host
resends every 100 ms, but it is a spurious one-frame input glitch on every
reconnect; handle `configured`/`detached` first, then `rx`.

**F5 — Packet validation is looser than the documented contract.**
`vl_input_parse` (`src/vl_input_core.c:10-50`) accepts any size ≥ 52 and never
checks the `length` field or the "reserved must be 0" rule
(`include/vl_input_proto.h:47-48`). That is fine while bytes 56-63 are dead, but
it must be tightened *before* they carry anything: version, `length == 64`, and a
reserved-bytes-are-zero check for versions that do not define them.

**F6 — The interrupt-vs-bulk input build has never been measured.**
`VITALINK_INPUT_BULK` (`Makefile:27-29`, `include/usb_descriptors.h:26-36`) is a
fallback for "SceUdcd may reject interrupt OUT", not a performance option, and
no document reports what it does to video throughput. At 960x544/60 the bus is
4.4 % short, so the periodic reservation is a plausible part of the gap; a
two-run A/B (same binary options, `VITALINK_INPUT_BULK=0/1`, native mode, rear
port) would either confirm or eliminate the input endpoint as a cost. Same class
of question: does an actively-posting 64 B/ms endpoint change the 57.45 FPS
figure versus an idle one?

**F7 — `time` fields the protocol already carries are unused.**
`host_time_ms` is documented as "for latency logs only" and is not even read by
the parser (`src/vl_input_core.c:10-50` ignores bytes 52-55). It is free
telemetry if the device can report it back (see B1).

**F8 — Test wiring leans on source extraction.**
`tests/Makefile:41-93` slices `main.c` text into `.inc` files with
`extract_capture.py` (`--usb-start`, `--audio-backend`, `--pacing`,
`--shutdown`, `--controls`, `--conversion`, `--usb-recovery`). Any structural
change to `main.c` must keep the extraction markers in step, and the new input
control path will be untestable unless it lives in a real module. `vl_input_core.c`
is the model to follow: pure C, host-testable, no `psp2kern` headers.

**F9 — The descriptor tables are duplicated by hand** (see §1). A generated
table from one X-macro list, or at least a `_Static_assert` on the settings
indices, would stop a fifth interface from silently shifting the alt-1 mapping.

**F10 — The panel request path is finer-grained than the config path.**
`vitastream_screen_request()` already lets an external caller override
`screen=` at runtime, but only the packet's display byte can reach it, and
`speakers=on/off` (`src/audio.c:1071`) has no runtime equivalent at all. Config
still says "reboot after editing" (`docs/vitalink-protocol.md` context,
`README.md`), which is an avoidable trip when the request plumbing exists.

## 4. Innovation catalogue

Each item: what it is, why this wiring supports it, cost and risk.

### A — A vendor control plane on interface 4 (highest leverage)

Add a class-request handler for `wIndex & 0xFF == 4`, no new descriptor bytes
(`bNumEndpoints` stays 1; class requests need no descriptor). Replies come back
over EP0, which is already wired and already proven by UVC.

| Request | Payload | Purpose |
|---|---|---|
| `GET_CAPS` | 8-16 B bitmask + ABI | replaces `bcdDevice` guessing; lets one host build talk to old and new plugins |
| `GET_STATS` | fixed struct | applied seq, gaps, bad packets, dropped (no vitacompanion), watchdog releases, video FPS, audio underruns, silence runs, panel state, input packet age |
| `SET_CONFIG` | `screen`, `speakers`, `brightness`, `csc` | runtime settings, no reboot (`src/settings.c` already applies them on a worker) |
| `GET_CONFIG` | same struct | host UI shows what the Vita is actually doing |
| `GET_LOG` | chunked | pull `ux0:data/vitastream_diag.txt` over USB instead of removing the card |

Note that the counters already exist as atomics or plain ints (§2, fact 1); the
panel API is already runtime-resolved with `set_brightness`
(`src/settings.c:13-18`, `:37-52`); the diagnostic writer is
already append-only (`src/diagnostic.c:8-19`), so `GET_LOG` is "read the file,
return a 60-byte chunk with an offset" — no new storage, no new endpoint.

Risk: EP0 buffer/reentrancy (F2), and the reply must be dcache-cleaned like
`usb_ep0_req_send` already does for UVC. Effort: ~250 lines plus tests.

### B — A mailbox inside the packet's dead bytes

Bytes 56-63 (8 free), `flags` bits 0x04-0x80 (6 free), `sticks_active` bits 2-7.
Three uses, in increasing ambition:

- **B1 Latency telemetry, no round trip.** The Vita stamps arrival time, keeps a
  minimum-filtered offset against `host_time_ms`, and reports "host→Vita state
  age" in `GET_STATS`. That is the number Vita Link currently cannot see at all
  (it measures its own send time, not the Vita's apply time).
- **B2 Sub-commands** (TLV in the dead bytes): one-shot actions that do not fit
  a state diff — save a screenshot, toggle the local relay, request a stats
  snapshot, run a panel brightness ramp.
- **B3 Command results.** The packet is host→device only, so a command sent in
  the dead bytes cannot be acknowledged in-place: the device records
  `last_command`/`last_result` and the host reads them with `GET_STATS`
  (polling, so latency is the poll interval — fine for one-shot actions,
  wrong for anything interactive).

Do F5 first: once these bytes carry meaning, the parser must reject unknown
non-zero reserved bytes.

### C — Uplink endpoint: the Vita as a controller

Add a second endpoint on interface 4 (`endpoints[4]`, IN 4, 64 B interrupt or
bulk, `numEndpoints` 4 → 5). Payload: `SceCtrl` physical state, rear/front touch,
optionally motion. 64 B per 4 ms is 16 kB/s — negligible against the 45 MB/s
budget.

What it unlocks: Vita Link presenting the handheld as a gamepad to the Deck;
macros and "hold L at boot" automation driven from the host; a diagnostic view
that shows Deck state and Vita state side by side (the DIAGNOSTIC build already
resolves `ksceCtrlPeekBufferPositive` for exactly this comparison,
`src/vl_input.c:139-177` — the trace work becomes a product feature).

Cost/risk: real. `SceUdcd` accepting five endpoints must be verified on 3.60
before anything else is built; the safest shape is a new opt-in build flag
(symmetric with `VITALINK_INPUT_BULK`) so the release descriptor never changes
speculatively. Effort: descriptor + test + ~150 lines, and one hardware answer.

### D — Zoom / region-of-interest through the existing IFTU call

`frame_convert_to_nv12` already computes arbitrary scale (`src.src_w`, `src_h`)
and crop fields (`src/main.c:611-643`); today they are only used to clean up
alignment. A host-controlled ROI — crop to the area a title actually renders
(many Vita games render 720x408 and letterbox inside the 960x544 panel), or a
magnifier window for text-heavy RPGs on a 7" screen — needs **no new format
index**: the 1280x720@30 mode already fits the bus (41.4 MB/s measured) and
would carry a cropped, upscaled 960x544 image. This is the cheapest
accessibility feature the pipeline can offer.

Risk: crop values must respect `crop_left/right/top/bottom` on 16×8-aligned
boundaries; verify with `tests/test_conversion.c` and one device run per mode.

### E — Colour and brightness, host-controlled

The CSC matrix is a static struct (`src/main.c:588-596`); the README still tells
users to set "full range, BT.601". Parametrise it (601/709 × limited/full) and
select it via `SET_CONFIG`, with the default unchanged so nothing regresses.
Same request can carry panel brightness — `panel.set_brightness` is already
resolved for restoration (`src/settings.c:122-150`), so dimming while docked is
a few lines and directly reduces heat on a device whose thermal state affects
frame pacing.

### F — Runtime configuration with persistence

`SET_CONFIG` (A) plus a write-back of `ur0:/tai/vitastream.cfg` using the same
`ksceIoOpen`/write path as `create_default_config` (`src/settings.c:69-93`),
which is already careful about not truncating an existing file. Kills the
"edit file, reboot Vita" loop, and makes the Deck overlay a real settings surface.

### G — Still-frame save on the Vita

The capture path can already convert a framebuffer to a physically contiguous
buffer; adding "convert once, save as a raw/PNG file on `ux0:`" is
firmware-independent (no `SceScreenShot` NID guessing) and gives the user a
lossless 960x544 grab while the USB stream continues at reduced quality. The
existing IFTU CSC (NV12 instead of JPEG) plus YUV→RGB for PNG is CPU work — do
it on the video worker between frames, never in a callback.

### H — Closed loop, driven by the host

With `GET_STATS` + `GET_CAPS` the Deck app can finally react:
lower `dwFrameInterval` when achieved FPS < requested, avoid native mode on a
front-port host (52 vs 57 FPS is a *port* difference, per
`docs/usb-ceiling-2026-09-19.md`), auto-blank the panel when smoothness matters,
switch input to bulk if interrupt OUT ever proves costly (F6). Today all of this
is manual troubleshooting in the README.

### I — Audio directions

- **Runtime relay toggle** ("speakers off while docked but USB audio on") — the
  one setting that most needs `SET_CONFIG`; `g_audio_relay_enabled` is already a
  single flag set per session (`src/audio.c:1071`).
- **Promote the silence detector.** `audio_measure_pcm` already counts 24-frame
  zero runs in DIAGNOSTIC builds (`src/audio.c:267-282`); a cheap always-on frame
  counter reported in `GET_STATS` lets Vita Link say "the Vita is producing
  silence — check the audio route" instead of the current silent-failure UX.
- **Host→Vita PCM** (a UAC1 iso OUT endpoint) is technically the smallest next
  stream (192 kB/s) but has no consumer on the Vita: the monitor path is
  capture-only and there is no mixer injection API in use here. Not worth an
  endpoint until something on the console wants to play host audio.
- **Sample-rate negotiation** (UAC1 accepts discrete rates) buys nothing at
  192 kB/s and risks the firmware-owned monitor cadence. Skip.

### J — Test and structure work that pays for itself

1. Move the vendor request handling into a pure function
   (`vl_input_ctrl(uint8_t bmRequestType, uint8_t bRequest, uint16_t wValue,
   uint16_t wLength, void *buf, unsigned int *reply_len)`) in
   `vl_input_core.c`, so capabilities and config get host tests like everything
   else, and `main.c` only forwards.
2. Extend `tests/test_vl_input.c` with a failing op double (F3), an
   event-ordering test (F4), and a strictness test (F5).
3. Generate an input packet in the test and feed it through `vl_input_parse` →
   `vl_input_apply` → `vl_input_release_all`; that loop is already pure C and
   is the cheapest regression net the fork can have.
4. Split `main.c` at its natural seams (EP0/UVC control, frame conversion, USB
   lifecycle) so `extract_capture.py` can disappear (F8).

### K — Precision stick translation: calibrate first, then shape

The current receive-side path is deliberately simple: packet bytes 12–15 are
unsigned 8-bit axes with 128 as center; `vl_input_parse` forwards them unchanged
when the corresponding `sticks_active` bit is set, and substitutes 128 when it
is clear (`src/vl_input_core.c:29-34`). `vl_input_apply` forwards those values
to vitacompanion (`:61-68`). There is no deadzone, calibration, range scaling,
or response curve in this repository. The host has already reduced the Deck's
controller reading to four bytes by the time this code sees it.

**Recommendation: put stick calibration and feel controls in VitaLink on the
host, before packet encoding.** That is where source-axis calibration and any
Steam Input/SDL mapping are available. Adding another deadzone here would risk
stacking filters and hiding small movement twice; the Vita receiver cannot infer
whether a quiet value means intentional fine movement, drift, or a deadzoned
source sample. No packet format change is needed: the existing 0–255 fields can
carry the transformed values. If a receive-side fallback is ever needed for
other hosts, make it an explicit opt-in, not an always-on correction.

A robust pipeline is:

1. **Calibrate each axis per stick.** Estimate center and negative/positive
   endpoints separately, then normalize to -1…1. This compensates for center
offset and asymmetric travel instead of assuming the Deck and Vita sticks have
   identical raw ranges. Provide a guided calibration and retain a safe
   uncalibrated default; do not silently learn center while a game is being
   played, because sustained input would bias it.
2. **Apply one radial inner deadzone.** Compute magnitude `r = sqrt(x*x + y*y)`;
   if `r <= d`, output zero. Otherwise remap `(r-d)/(1-d)` to 0…1 and restore
   the original direction. If an outer saturation margin `o` is desired, use
   `clamp((r-d)/(1-d-o), 0, 1)` and require `d + o < 1`. A radial zone avoids
   the diagonal distortion from independently deadzoning X and Y.
3. **Add small enter/exit hysteresis.** Start reporting movement above an
   `enter` radius, but keep the stick active until it falls below a slightly
   smaller `exit` radius. This prevents noise near the threshold from rapidly
   toggling `sticks_active` and the Vita's active/neutral state. Keep these
   thresholds visible and adjustable rather than disguising them as range gain.
4. **Offer a response curve, not just a larger deadzone.** For remapped radius
   `s`, `s_out = pow(s, gamma)` with `gamma > 1` gives finer low-speed control;
   `gamma < 1` boosts subtle movements when the game feels unresponsive. Keep
   separate left/right settings and sensible presets (linear, precision,
   responsive), with linear as the neutral/default profile.
5. **Encode only at the end.** Clamp normalized output, map exact neutral to 128,
   and map the two signs across their available 8-bit ranges. Set the active bit
   from the post-filter state (with the hysteresis above); inactive axes already
   become 128 in the Vita parser. This preserves the existing packet contract.

The main “lost input” trap is a **double deadzone**: if the host's input layer has
already suppressed low values, a second filter cannot recover them. The host UI
should identify which controller path it reads and make extra filtering
optional; the raw-versus-output graph in a calibration screen would make this
obvious. Conversely, removing every deadzone can turn hardware drift into
constant in-game movement. The right default should be measured on actual Deck
sticks and a representative set of games, not chosen by multiplying an assumed
Deck threshold by a Vita-to-Deck range ratio.

Test the host transform with deterministic vectors: exact center and calibrated
center offset; positive/negative endpoints; axis asymmetry; equal-magnitude
cardinal and diagonal inputs; just below/above enter and exit thresholds; outer
saturation; all four directions; and invalid `d/o` combinations. Assert no
jumps at the deadzone boundary, monotonic output, preserved direction, no
wraparound, and exact neutral encoding. Then run a hardware A/B with the same
profile in a low-speed camera/aiming game and a full-range action game, recording
raw axes, transformed axes, active-state transitions and in-game response. The
transform adds no USB traffic or Vita-side processing and can be tuned without
changing the 64-byte protocol. The host-side VitaLink source is not in this
repository, so actual configuration UI and transform implementation belong in
that companion project; this fork can validate that transmitted values arrive
unchanged.

## 5. Priority, and the first three commits

| Item | Payoff | Effort | Risk |
|---|---|---|---|
| A `GET_CAPS`/`GET_STATS` + request skeleton | removes the blind spot everything else needs | M | low (EP0 only) |
| F3/F4/F5 correctness + tests | fixes real input glitches and unblocks the mailbox | S | none |
| F `SET_CONFIG` + persistence | kills the reboot loop for `screen`/`speakers` | S–M | low (worker-applied already) |
| D ROI zoom | new capability, zero new endpoints | S | medium (IFTU crop rules) |
| E CSC + brightness | answers the README's colour advice in software | S | low |
| B1 latency stats | first *measured* input latency for the fork | S | low |
| C uplink endpoint | genuinely new product (Vita as a controller) | M | high (5-endpoint UDC question) |
| G still save | lossless grab, firmware-independent | M | medium |
| F6 interrupt/bulk A/B | answers whether input costs video throughput | S | none (measurement) |

Suggested first slice, in this order:

1. **Wiring hygiene**: F3 resync, F4 event order, F5 strict `length`/reserved
   checks, plus their tests. No protocol change, no risk.
2. **Control plane skeleton**: capability + stats requests on interface 4, with
   the pure handler in `vl_input_core.c` and `main.c` forwarding. No new
   descriptors, `bcdDevice` stays `0x0101`.
3. **`SET_CONFIG`** for `screen`/`speakers`/`brightness`, persisted to the cfg
   file, documented in `docs/vitalink-protocol.md` as protocol v1 additions
   behind `GET_CAPS` bits.

## 6. Hardware experiments worth one run each

- Interrupt vs bulk input endpoint at 960x544/60, input idle and input at
  100 Hz: does video FPS move at all? (F6)
- Input packet age distribution with a 100 ms keepalive at 20 ms tick
  resolution: what is the real applied latency floor? (B1)
- Distinct front-touch slot count actually accepted by `set_touch` before a
  silent drop: 2 or 4? Constrains any multi-finger host mapping.
- One 1280x720@30 ROI crop run: are the crop/scale rounding rules clean at
  16×8 alignment? (D)
- 480x272@60 with audio + input both active, to find the cheapest "smooth on a
  weak port" preset.

## 7. Non-goals (and why)

- **Compressed video formats.** No MJPEG/JPEG format index: the IFTU path is the
  entire reason this plugin costs so little CPU, and software JPEG on a
  Cortex-A9 at 60 FPS is not a trade this fork should make.
- **Second audio stream (host→Vita PCM).** No consumer on the console, and it
  competes with the monitor cadence that took three investigations to stabilise.
- **Removing the vitacompanion dependency** by hooking `SceCtrl` directly is
  tempting (it would delete the silent-no-op mode in §2, fact 3), but it puts
  another kernel hook on a hot path and duplicates an owner. If it is ever done,
  it should be a fallback behind `GET_CAPS`, not a replacement.
