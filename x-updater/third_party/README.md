# Third-party notices

The pre-boot Atmosphère update helper is based on `aiosu-rcm`, a Hekate-derived
payload distributed under GNU GPL version 2. Its source and license are in
`aiosu-rcm/`. Upstream revision: `ce51c1f22afcf98a9c10fa7013b505ae4e8a25be`.

`source/reboot_payload.c` and the `ams_bpc` service interface in
`aio-switch-updater/` are from AIO Switch Updater and covered by the included
GPL license. X Updater's reboot handoff is adapted from that implementation.

The helper build includes small portability fixes for current GCC headers.
