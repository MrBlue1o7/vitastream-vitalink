# vitastream-vitalink

A fork of [vitastream](https://github.com/devnoname120/vitastream) 2.3 that adds
**wired controller input** to the plugin, for use with
[Vita Link](https://github.com/MrBlue1o7/VitaLink) on the Steam Deck.

Video and audio work exactly as in upstream vitastream. The fork adds a fifth
USB interface, so the host can send buttons, sticks and touch to the Vita over
the same cable that carries the picture and sound.

## Which file to install

Install **`vitastream_vitalink.skprx`**, the default build, from the
[v2.3-vl3 release](https://github.com/MrBlue1o7/vitastream-vitalink/releases/tag/v2.3-vl3).
It is the only plugin file in that release. Check it against `SHA256SUMS`
before you copy it to the Vita.

- **Mirror mode is not part of this release.** It is experimental source code
  that is not compiled into the release file (see below).
- The release has no diagnostic or logging build. Troubleshooting builds are
  source-only: see [Building](#building).
- Firmware: tested on a retail PS Vita Slim (PCH-2000) on **3.60** with Ensō.
  3.61-3.74 are expected to work, because the plugin checks the loaded firmware
  modules, but have not been tested by this project. Other models are untested.

## What the fork adds

- **Vendor input interface.** Interface 4 (class `0xFF`, subclass `'V'`,
  protocol `'L'`) with one 64-byte interrupt OUT endpoint. Interfaces 0-3
  (UVC video, UAC1 audio) are serialized exactly as in upstream.
- **Input injection.** Packets are applied through
  [vitacompanion](https://github.com/devnoname120/vitacompanion)'s kernel API
  (`VitaCompanionKernel`, resolved at run time), so there is a single owner of
  the emulated controller and no conflict with vitacompanion itself.
- **Watchdog.** If no packet arrives for 250 ms, or USB is detached, every
  button and touch is released.
- **Backlight request.** Byte 19 of the packet asks the plugin to switch the
  panel backlight off or on while streaming (the same path as
  `vitastream.cfg` `screen=off`). The Vita never sleeps or shows the lock
  screen because of it, and the backlight always returns when streaming stops,
  the cable is pulled or packets stop for one second. Requires `bcdDevice`
  `0x0101` or newer.
- **Mirror mode** (`VITALINK_MIRROR=1`, `bcdDevice` `0x0102`, experimental,
  **not part of the v2.3-vl3 release**). An alternate setting on the vendor
  interface lets the host send its screen to the Vita. The code stays in the
  repository for development only. The release `.skprx` is built without it, so it
  contains no Mirror code, offers no alternate setting and reports `bcdDevice`
  `0x0101`. See [docs/mirror.md](docs/mirror.md).

The packet layout is defined in [`include/vl_input_proto.h`](include/vl_input_proto.h)
and documented in [docs/vitalink-protocol.md](docs/vitalink-protocol.md).

## Requirements

- PS Vita / PS TV on 3.60-3.74 with HENkaku/Ensō and taiHEN (3.60 is the tested firmware)
- [vitacompanion 1.11](https://github.com/devnoname120/vitacompanion/releases/tag/1.11) (needed for input injection)
- A host that speaks the protocol, such as [Vita Link](https://github.com/MrBlue1o7/VitaLink) on the Steam Deck

## Installation

You need [VitaShell](https://github.com/TheOfficialFloW/VitaShell) on the Vita.
Nothing here writes to firmware or the system partition; the plugin is one file
plus one line in `config.txt`.

1. **Download and check.** Get `vitastream_vitalink.skprx` and `SHA256SUMS` from the
   [v2.3-vl3 release](https://github.com/MrBlue1o7/vitastream-vitalink/releases/tag/v2.3-vl3).
   Run `sha256sum -c SHA256SUMS` (Linux/macOS) or compare the hash by hand.
2. **Keep a copy of what you have now.** In VitaShell, copy `ur0:tai/config.txt`
   (and your current vitastream plugin file, if any) somewhere safe, for example
   `ux0:data/`.
3. **Copy the plugin** to `ur0:tai/` with VitaShell:
   - **USB:** in VitaShell press Select to start USB mode, then copy the file from your computer into `ur0:tai/`.
   - **FTP:** in VitaShell press Start, turn FTP on, and upload the file to `ur0:tai/` with an FTP client.
4. **Edit `ur0:tai/config.txt`** in VitaShell (open it, then press Triangle). Under
   `*KERNEL`, add this line:

   ```
   *KERNEL
   ur0:tai/vitastream_vitalink.skprx
   ```

   Comment out (put a `#` in front of) any older `vitastream.skprx` or
   `udcd_uvc.skprx` line. Load only one of these plugins.
5. **Reboot the Vita.** Optionally copy `vitastream.cfg` to `ur0:tai/` first; the
   plugin creates it with defaults if it is missing.

### If something goes wrong

- **The Vita does not boot, or acts oddly after the change:** hold **L** while
  powering on. That skips all plugins for that boot. Then fix or restore `config.txt`
  with VitaShell.
- **To go back:** comment out the `vitastream_vitalink.skprx` line, remove the
  `#` from your old plugin line if you had one, and reboot.
- The audio routing hook stays resident once the plugin is loaded, so reboot when
  you replace or remove the plugin.

A longer safety and uninstall note, including what the plugin does and does not
do, is in the [Vita Link README](https://github.com/MrBlue1o7/VitaLink#safety-and-uninstall).

> The links to the Vita Link repository (`MrBlue1o7/VitaLink`) return 404 until
> that repository is made public.

Please file bugs here, using the bug report template, or, if the Deck app is also
involved, on [Vita Link](https://github.com/MrBlue1o7/VitaLink/issues). To report a
security problem, see [SECURITY.md](SECURITY.md).

## Building

Requires [VitaSDK](https://vitasdk.org).

```sh
./release_build.sh out/                       # the release build: default, no Mirror, no logging
make vitastream.skprx VIDEO_KERNEL_POOL=1     # the same build, by hand (run make clean first)
make vitastream.skprx VIDEO_KERNEL_POOL=1 VITALINK_MIRROR=1   # development only: adds experimental Mirror mode
./build_vitalink.sh out/                      # development variants (release, diagnostic, bulk)
make -C tests test                            # host tests: video, audio, USB, config, installer
make -C tests test-vitalink-core              # input core, protocol vectors, mirror core (no VitaSDK)
make -C tests test-vitalink                   # the same, plus descriptor tests when VitaSDK is present
```

`release_build.sh` produces `vitastream_vitalink.skprx` and `SHA256SUMS`. The build is
reproducible: building twice, in different directories, gives the same hash with the same
VitaSDK. CI builds it in the pinned VitaSDK container on every push and pull request, and
uploads the file and its SHA-256 as an artifact. Pushing a `v*` tag makes the
release workflow build it again and create a **draft** GitHub release for you to review.

Host tests and the VitaSDK build run in CI on every push. They do not replace testing on a
Vita. The installer's config editor is described in
[docs/vita-installer.md](docs/vita-installer.md); the shared packet vectors in
[docs/vitalink-protocol.md](docs/vitalink-protocol.md).

## Credits

- [Xerpi](https://github.com/xerpi) for [vita-udcd-uvc](https://github.com/xerpi/vita-udcd-uvc), the original USB video plugin
- [devnoname120](https://github.com/devnoname120) for vitastream and vitacompanion
- The HENkaku, taiHEN and VitaSDK teams

## License

GPL-3.0, the same as upstream vitastream. See [LICENSE](LICENSE).

---

*The upstream vitastream README follows. It describes upstream vitastream, whose
file names differ. For this fork, follow the Installation section above and use
`vitastream_vitalink.skprx`.*

# vitastream

USB video and audio streaming for PS Vita, based on
[vita-udcd-uvc](https://github.com/xerpi/vita-udcd-uvc) by
[Xerpi (Sergi Granell)](https://github.com/xerpi), who created the original
USB video streaming plugin.

## What's this?

This is a kernel plugin that lets you stream your PSVita screen and its final
software audio mix to your computer via USB.

## How does it work?

The plugin uses the [SceUdcd](https://wiki.henkaku.xyz/vita/SceUdcd) module of the PSVita OS to setup
the necessary USB descriptors to simulate and behave as an [USB Video Class](https://en.wikipedia.org/wiki/USB_video_device_class) device (like a webcam or an USB video capture card).

The [hardware color space converter](https://wiki.henkaku.xyz/vita/IFTU_Registers) of the PSVita's SoC is used to perform the conversion to the destination pixel format; then the USB
controller directly performs a DMA transfer from the physical address of the resulting converted framebuffer, and therefore, saving CPU usage and power consumption.

Audio is exposed to the computer as a USB Audio Class 1.0 capture/input device
using 48 kHz, stereo, signed 16-bit PCM. Version 2.3 uses SceAudio's
firmware-owned monitor on SourceMixer1 MAIN, restoring the capture path used in
1.9 for system, PSP and application audio. The firmware manages capture DMA
and its completion fence. The tap precedes the codec's analog volume and mute
settings. It does not capture the microphone.

Version 2.3 fixes PS1 audio crackling and capture stopping after launching
Everybody's Golf. It keeps Sony's upstream mixer forwarding active and holds
ordinary routing resets while capture owns the audio paths. When capture
stops, each path uses its latest accepted restoration request, with the
pre-capture mode as a fallback; newer owners keep their configuration.
See the [PS1 audio investigation](docs/ps1-audio-2026-11-04.md) and
[Everybody's Golf investigation](docs/everybodys-golf-audio-2026-11-04.md).

By default, local speaker/headphone playback remains enabled during USB audio
capture. The `speakers=on` option enables experimental DMA forwarding of the same
captured PCM to the native local I2S sink, without changing the USB mix or
reintroducing 2.0's incomplete secondary-output tap. Stopping capture fences
the forwarding DMA before restoring Sony's normal output route. Simultaneous
USB recording and local speaker playback have been confirmed on a retail 3.60
Vita; other models, firmware and headphone routing still need device testing.
See the [earlier issue investigation](docs/issues-test.md) for the source-specific
audio reports and remaining application checks.
The [retail verification report](docs/retail-validation-2026-11-03.md) records
the confirmed 3.60 video/audio result and its testing limits.

During USB audio capture with `speakers=on`, the data flow is:

```mermaid
flowchart TD
    MIX["SrcMix1 MAIN<br/>already-mixed digital audio"]
    CAP["Capture buffers in RAM"]
    LOCAL["Local playback buffer"]
    I2S["I2S → codec → speakers/headphones"]
    RING["USB audio ring buffer"]
    PACKET["USB packet buffers"]
    PC["PC"]

    MIX -->|"DMA managed by Sony SceAudio"| CAP
    CAP -->|"CPU copy"| LOCAL
    LOCAL -->|"Our separate DMA operation"| I2S
    CAP -->|"CPU copy"| RING
    RING -->|"CPU copy into 1 ms packets"| PACKET
    PACKET -->|"USB controller DMA"| PC
```

The monitor interface lets SceAudio manage the mixer-to-RAM DMA transfer.
CPU copies between the RAM buffers are shown explicitly.

Unlike audio-capture plugins that hook individual audio ports as they are
opened and closed (BGM, sound effects, and similar sources), this plugin
captures the already-combined final digital mix immediately before it is
routed to the speaker/headphone codec. The USB stream therefore contains the
mix actually produced by the Vita instead of a best-effort reconstruction
performed by the plugin. Reconstructing the mix from separate ports can miss
audio, lose synchronization, or produce clicks, gaps, and other glitches.

## Firmware support

vitastream targets retail, testkit and devkit systems on firmware families
3.60, 3.61, 3.63, 3.65, 3.67, 3.68, 3.69, 3.70, 3.71, 3.72, 3.73 and 3.74.
Compatibility is checked against the loaded firmware modules, so spoofing the
reported system version does not select incorrect offsets. Unknown module
identities or mismatched code contexts are rejected before USB hooks or audio
DMA are installed.

Offline validation currently covers 31 external firmware/hardware combinations
and additional tool builds. Some kit release images remain unavailable, and
this is not a claim of hardware testing on every model and firmware. See the
[firmware compatibility report](docs/firmware-compatibility.md) for the exact
coverage matrix and validation commands.

## Supported formats and resolutions

### Audio

* 48 kHz stereo signed 16-bit PCM (1,536 kb/s)

### Video

* 960x544 @ 30 FPS and (less than) 60 FPS
* 896x504 @ 30 FPS and (almost) 60 FPS
* 864x488 @ 30 FPS and 60 FPS
* 480x272 @ 30 FPS and 60 FPS
* 1280x720 @ 30 FPS

## Download and installation

**Download**:

* [Version 2.3 downloads](https://github.com/devnoname120/vitastream/releases/tag/v2.3)

Use `vitastream.skprx` for normal operation. The plugin creates
`ur0:/tai/vitastream.cfg` on startup if it is missing, with the local screen and
speaker playback enabled. The supplied `vitastream.cfg` is also available as
an example.
`vitastream_diagnostic.skprx` adds logging for troubleshooting. Install only one
plugin variant. Use `screen=off` in the configuration to disable either an OLED
or LCD panel during capture; both builds support this setting.
The audio routing hook remains resident once installed; reboot when replacing
or removing the plugin.

Releases published before the rename contain `udcd_uvc.skprx`. Rename that
downloaded file to `vitastream.skprx` to use the installation paths below.

**Compilation**

* [vitasdk](https://vitasdk.org/) is needed.

### Video pipeline

The default source build uses two dynamically sized conversion buffers. The existing
video worker can convert the next frame while the USB controller transmits the
previous one; only one USB video request is queued at a time. A buffer is not
reused or freed until its request completes, including after cancellation.
All five video modes and the USB audio path are retained.

The version 2.3 release downloads use `VIDEO_KERNEL_POOL=1`, the bounded
single-buffer configuration tested on the retail Vita. This keeps video
allocation outside the application's PhyCont pool and sacrifices conversion/
transmission overlap. To reproduce all release variants with VitaSDK:

```sh
./gen_builds.sh builds/release
```

Video buffers use the kernel's physically contiguous, non-cacheable pool rather
than consuming the ordinary kernel-driver pool needed during application startup.
If the second buffer cannot be allocated, capture falls back to one buffer. If
the first allocation fails, the frame is skipped; neither case falls back to
kernel-driver memory. The physical-contiguous pool is still a finite shared
resource. See the [issue #3 investigation](docs/issue-3-memory.md) for the firmware
evidence and device-validation limits.
For a deliberately single-buffer build, use:

```sh
make clean
make PARALLEL=0
```

Run `make clean` before switching build options. The second buffer uses an
additional 768 KiB at 960x544, or 1352 KiB at 1280x720, while allocated.
Idle capture releases its buffers. Overlap does not increase USB bandwidth;
its effect depends on the selected mode and host. See the
[hardware test report](docs/performance-2026-09-19.md) for measured capture rates
and the remaining testing limits. The overlap is adapted from
[trap15's change](https://github.com/trap15/vita-udcd-uvc/commit/2ad09ffa8453d8b0ea5bc283566bd25155832236),
with explicit buffer ownership and without removing 720p. Video remains
uncompressed NV12, using IFTU and USB DMA.

Before conversion, capture validates the source format and geometry, retains
the source process and memory, and rechecks the physical addresses. References
are released after synchronous IFTU conversion. A stale or unsupported source
is skipped so application or camera transitions do not send an unchecked
surface to IFTU.

Capture pacing uses integer arithmetic at the nominal 60 Hz vblank cadence.
It tolerates either rounding of the supported frame intervals, retains the
fractional remainder, and coalesces delayed notifications instead of queuing
stale captures. Timing changes take effect on COMMIT, not while the host is
still probing, and a new COMMIT resets the pacing phase.

### Host tests

```sh
make test
```

The tests require Python 3, POSIX threads and a native C compiler supporting
AddressSanitizer and UndefinedBehaviorSanitizer. They exercise the production video transport,
capture scheduling, source references, USB recovery, audio backend and shutdown
path with simulated firmware/kernel/USB dependencies, including audio route
ownership and concurrent routing requests during capture cleanup.
They do not replace device tests of IFTU, USB timing, or simultaneous audio.

### Configuration

The plugin automatically creates `ur0:/tai/vitastream.cfg` on startup when it
is missing. Both options default to on:

```ini
screen=on
speakers=on
```

- `screen=off` turns off the local OLED/LCD panel while the host captures video
  and/or audio. USB video continues. The panel and saved brightness are restored
  after capture stops or disconnects. `screen=on` leaves the panel alone.
- `speakers=on` forwards captured PCM to the selected local output, so USB
  recording and local speaker/headphone playback can run together. It uses a
  private 4 KiB buffer, one PCM copy per block, and destination-paced DMA rather
  than a software mixer or resampler. The retail 3.60 speaker path has been
  tested; wider hardware and firmware validation remains experimental.
  `speakers=off` retains the existing USB-only audio path.

The file is read on plugin startup; reboot after editing it. `#` and `;` start
comments. Keys and `on`/`off` values are case-insensitive. Existing files are
preserved. An unreadable or invalid file uses the defaults: screen on and local
playback on. The same defaults apply if the file cannot be created.

**Installation**:

1. Copy `vitastream.skprx` to your PSVita
2. Add `vitastream.skprx` to taiHEN's config (`ur0:/tai/config.txt` or `ux0:/tai/config.txt`):
```
*KERNEL
ur0:tai/vitastream.skprx
```
3. Reboot your PSVita.

When upgrading from vita-udcd-uvc, replace its existing kernel plugin entry with
`vitastream.skprx` so only one streaming plugin is loaded. New builds identify
the USB video and audio device as `vitastream` on your computer.

## Listening to audio on macOS

On macOS, FFmpeg versions older than 8.1.3 have an audio bug that prevents
sound from working correctly. Upgrade to FFmpeg 8.1.3 or later.

## Troubleshooting

If capture falls below the requested frame rate, try a USB port on a different
host-controller path and avoid external hubs. A physically direct connection
can still traverse an internal hub. On the tested Mac mini, moving the same
Vita, cable and adapter from a front port to a rear port increased native
video-only capture from about 52.15 to 57.45 FPS with the same plugin binary.
This is not a universal port-performance guarantee; see the
[USB ceiling measurements](docs/usb-ceiling-2026-09-19.md) for the topology,
static/raw transfer tests and limitations.
The [firmware follow-up](docs/usb-firmware-2026-09-19.md) covers device-side
request sizes, the verified DMA path, and the remaining controller unknowns.

If the video looks glitched, try to change the video player configuration to use the *NV12* format or switch to another player (like PotPlayer or OBS). If the colors look wrong, set color range to full and color space to BT.601 (Rec. 601).

If you use Windows 10 you might have to change the Camera access permissions on the Privacy Settings.

On Linux I recommend using *mplayer* (`mplayer tv:// -tv driver=v4l2:device=/dev/videoX:width=960:height=544`).

USB audio requires the firmware monitor route to be available. Capture rejects
an already-active monitor or Bluetooth route instead of replacing its owner.
Disable that route before retrying USB audio if necessary.

VitaShell USB storage temporarily takes over the USB controller. Once storage
stops and VitaShell restores MTP, the worker drains outstanding captures and
restarts vitastream automatically. The host may need to reopen its capture
device after re-enumeration. No reboot should be needed for this transition;
this recovery path still needs confirmation on a Vita.

Note: Remember that if anything goes wrong (like PSVita not booting) you can always press L at boot to skip plugin loading.

## License

vitastream is licensed under the [GNU General Public License v3.0](LICENSE).

## Projects using vitastream

* [VitaDock++](https://github.com/Streety-1/VitaDockPlusPlus) turns a Raspberry Pi 5 into a TV dock for the PS Vita, using vitastream for USB video and audio.
