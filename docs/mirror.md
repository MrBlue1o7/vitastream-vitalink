# Mirror mode in the plugin

> **Status: not part of the v2.3-vl3 release.** The release `.skprx` is built
> without `VITALINK_MIRROR`, so none of the code described here is in it. This
> page is development documentation for a feature that has not been tested on a
> Vita.

Mirror mode is the reverse of what vitastream does: instead of the Vita sending
its screen to the host, the host sends its screen to the Vita, and the Vita's
controller state goes back. It is **opt-in and experimental**, built with:

```sh
make vitastream.skprx VIDEO_KERNEL_POOL=1 VITALINK_MIRROR=1
```

Without `VITALINK_MIRROR=1` the plugin is byte-for-byte the release behaviour:
the alternate setting is not offered, `bcdDevice` stays `0x0101`, and no mirror
code is linked. That is deliberate — the default build is the one that has been
tested on hardware.

## What the build changes

| Piece | Default | `VITALINK_MIRROR=1` |
|---|---|---|
| `bcdDevice` | `0x0101` | `0x0102` (advertises mirror mode) |
| Interface 4 | alt 0 only: interrupt OUT 64 B for control packets | alt 0 and **alt 1**: bulk OUT 512 B for frames |
| Configuration length | 396 source / 404 on the wire | 412 source / 420 on the wire |
| EP0 vendor read | none | `0xC1`, `bRequest 0x42`, `wIndex 4` → 16-byte controller reply |
| Worker | — | `src/vl_mirror.c`, 480x272 RGB565 into the panel buffer |

The alternate setting is why this needs no extra endpoint: the same OUT
endpoint is interrupt and small in one setting, bulk and large in the other,
which is what alternate settings exist for. `tests/test_vl_descriptors.c`
serializes the configuration the way SceUdcd does and checks that the alternate
setting and its endpoint agree, for both speeds.

## Runtime behaviour

- The host selects alt 1. `uvc_udcd_change_setting()` forwards that to
  `vl_mirror_on_setting()`, which pauses the input module: it cancels its
  pending request on the shared endpoint, releases everything it pressed, and
  stops arming. Only after a 60 ms grace period does the mirror arm its own
  receive, so two requests never own the endpoint at once.
- Records arrive in any chunk order; `vl_mirror_assembly_add()` completes a frame
  when every chunk is in, and the frame is converted straight into the buffer
  the panel is already scanning out (`ksceDisplayGetFrameBuf`). Nothing is
  allocated, so the failure mode is "no picture", never "the pool ran dry".
- If the panel buffer is not the usual 32-bit format, the frame is dropped and
  counted rather than guessed at.
- 500 ms without data marks the link dead: the reply the host polls says so, and
  the last picture stays on screen.
- Alt 0, detach, or module stop hands the endpoint back to the controls.

## The endpoint tab: `/dev/uinput` on the host side

The Deck creates a virtual gamepad from the reply; see
`../VitaLink/docs/mirror.md`. The Vita side only reads `ksceCtrlPeekBufferPositive`
and never injects anything, so a running game keeps its own input.

## What still needs a real Vita

The repository includes host-side tests for record parsing, chunk geometry,
frame assembly, pixel conversion and the reply layout in
`tests/test_vl_mirror.c`. Those tests do not validate device behavior; the
following checks still require a real Vita, each with one obvious symptom:

1. **Enumeration** — that SceUdcd accepts a second alternate setting on
   interface 4 with a 512-byte bulk OUT endpoint. Symptom if not: the device
   fails to enumerate, so try `VITALINK_INPUT_BULK=1` first to confirm the UDC
   itself accepts bulk on that endpoint.
2. **Endpoint handover** — that the input module's cancelled request really is
   gone before the mirror arms. Symptom: `ksceUdcdReqRecv` failing every tick
   (20 ms) and no frames; the mirror retries, so it would recover only after the
   input thread's cancel lands.
3. **Display write** — that `ksceDisplayGetFrameBuf` exposes the panel buffer and
   that writing into it is visible. Symptom: the mirror reports frames but the
   panel does not change; if the API is not exported at all, the link fails and
   nothing else is affected.
4. **EP0 reply** — that a vendor IN request on interface 4 reaches
   `uvc_udcd_process_request()`. Symptom: the host's latency and "alive" stay
   empty while the picture still streams.
5. **Throughput** — 480x272 at 30 fps is 7.8 MB/s, well under the ~45 MB/s
   ceiling, but the conversion cost on the Vita's CPU is unmeasured. Symptom:
   frames arrive but the picture updates slowly; raise the chunk count or drop
   to 320x180 first.

A test order that isolates them quickly: alt 1 + a single test-pattern frame
(does the panel change?), then 30 fps (throughput), then button presses (EP0),
then alt 0 (do the normal controls come back?).

## Protocol

The wire format is defined in [`include/vl_mirror_proto.h`](../include/vl_mirror_proto.h):
20-byte record headers, RGB565 chunks, and the 16-byte controller reply. The host
half constructs exactly those records (`deck/vitalink_mirror.py`), and
`deck/tests/test_mirror.py` reassembles a frame with a port of the Vita-side
rules, so the two implementations are checked against each other rather than
against prose.
