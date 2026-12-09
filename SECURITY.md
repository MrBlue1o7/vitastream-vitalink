# Security policy

## What this project is

`vitastream-vitalink` is a kernel plugin for a PS Vita that has already been
modified with HENkaku/Ensō and taiHEN. It runs with kernel privileges on the Vita.
It does not use the network, does not write to firmware or the system partition,
and only exchanges data with the host over the USB cable.

## Supported versions

Only the latest release is supported. Fixes go into the next release.

## Reporting a problem

If you find a bug that could damage a console, crash it in a way that is hard to
recover from, or let a USB host do something it should not (for example
inject input that the protocol does not allow), please do **not** post the
details in a public issue.

1. Open a public issue titled "Security report" with **no details**, only that
   you have one. The maintainer will reply with a private way to send it.
2. Or, if GitHub's "Report a vulnerability" button is shown on this repository's
   Security tab, use that.

Please include the plugin version, the Vita model and firmware, and steps to
reproduce. This is a hobby project run by one person, so there is no guaranteed
response time, but reports are taken seriously.

## Not security issues

- A Vita that will not boot after a plugin change: hold **L** while powering on to
  skip plugins, then fix `ur0:tai/config.txt`. Please file this as a normal bug.
- Anything that needs a Vita that is not running a custom firmware.
