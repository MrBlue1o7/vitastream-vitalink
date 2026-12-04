# Vita Link input protocol (v1)

The vitastream-vitalink plugin exposes the same USB device as vitastream
(`054c:1337`) with one extra interface for host-to-Vita input.

## USB layout

| Interface | Class | Purpose | Endpoint |
|---|---|---|---|
| 0 | UVC VideoControl | video control | none |
| 1 | UVC VideoStreaming | Vita screen, NV12 | bulk IN 1 |
| 2 | UAC1 AudioControl | audio control | none |
| 3 | UAC1 AudioStreaming | 48 kHz stereo s16 | iso IN 2 (alt 1) |
| 4 | Vendor `0xFF`/`'V'`/`'L'` | **Vita Link input** | interrupt OUT 3, 64 bytes |

The configuration descriptor is 404 bytes on the wire (388 in upstream).
On Linux, `uvcvideo` binds interfaces 0-1 and `snd-usb-audio` binds 2-3, so a
host program can claim interface 4 with libusb without detaching any kernel
driver. `bcdDevice` is `0x0100` for the first fork release and `0x0101` once the
backlight request (byte 19) is supported.

## Packet

64 bytes, little-endian, one packet per state change. Hosts also resend the
current state as a keepalive (Vita Link uses 100 ms).

| Offset | Size | Field | Notes |
|---|---|---|---|
| 0 | 2 | magic | `'V' 'L'` |
| 2 | 1 | version | `1` |
| 3 | 1 | flags | `0x01` neutral (release everything), `0x02` keepalive |
| 4 | 2 | seq | increments per packet, wraps |
| 6 | 2 | length | `64` |
| 8 | 4 | buttons | vitacompanion / SceCtrl kernel bits, mask `0x1FFFF` (L1 `0x400`, R1 `0x800`, PS `0x10000`) |
| 12 | 4 | lx, ly, rx, ry | 0-255, 128 = centre |
| 16 | 1 | sticks_active | bit 0 left, bit 1 right |
| 17 | 1 | front_active | bit n = front touch slot n down |
| 18 | 1 | rear_active | bit n = rear touch slot n down |
| 19 | 1 | display | 0 no request, 1 backlight on, 2 backlight off (`bcdDevice` >= `0x0101`) |
| 20 | 16 | front[4] | x, y as u16 (0-1919, 0-1087) |
| 36 | 16 | rear[4] | x, y as u16 |
| 52 | 4 | host_time_ms | sender clock, for latency logs only |
| 56 | 8 | reserved | must be 0 |

Packets shorter than 52 bytes or with a wrong magic or version are ignored.

## Conformance vectors

[`tests/protocol-vectors.json`](../tests/protocol-vectors.json) is the shared
definition of the wire format. The plugin's `tests/test_vl_protocol.c` compiles
it (through `gen_protocol_vectors.py`) and checks the Vita-side parser in
`src/vl_input_core.c` against it; the Deck app's
`deck/tests/test_protocol_vectors.py` builds the same bytes and checks that its
encoder in `deck/vitalink_usbinput.py` produces them exactly. Neither side keeps
a hand-written byte dump that could drift from this document.

Run the plugin side without VitaSDK:

```sh
make -C tests test-vitalink-core
```

Senders must:

- send full 64-byte packets; the 52-byte minimum is a receiver tolerance for
  older or partial writes, not a licence to truncate;
- write `length = 64`, increment `seq` by one per packet, mask `buttons` to
  `0x1FFFF`, keep touch coordinates within 0..1919 x 0..1087, use only 0, 1 or 2
  in the display byte, and write zero in every reserved byte.

Receivers of version 1 must:

- ignore `length`, the reserved bytes and unknown flag bits, because a mismatch
  there must not drop a packet that is otherwise valid — the
  `length-field-not-enforced` and `reserved-bytes-ignored` vectors pin this
  behaviour down rather than leaving it to prose;
- reject a whole packet on a bad magic (`-2`), an unknown version (`-3`) or an
  active touch point outside the panel (`-4`), and ignore anything shorter than
  52 bytes (`-1`);
- treat a `display` value other than 0..2 as "no request";
- release everything on the neutral flag, whatever else the packet contains.

Turning `length` or the reserved bytes into hard requirements would have to be a
new `version`, so version 1 receivers keep accepting exactly what they accept
today.

## Behaviour on the Vita

- Input is injected through vitacompanion 1.11's kernel API
  (`VitaCompanionKernel`, ABI 3), looked up at run time. If vitacompanion is not
  loaded, packets are accepted but not applied, and the lookup is retried every
  second.
- **Watchdog:** no packet for 250 ms, or a USB detach, releases all buttons,
  sticks and touches.
- **Backlight:** a `display` request is applied only while video or audio is
  streaming. The panel comes back on when streaming stops, the cable is pulled
  or no packet arrives for one second. Only the backlight is switched
  (SceOled/SceLcd), never the power manager's display-off, so the Vita does not
  sleep or show the lock screen.

The authoritative definition is [`include/vl_input_proto.h`](../include/vl_input_proto.h).
