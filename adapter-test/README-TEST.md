# adapter-test - MD-Link with MD Hold'em, for testing only

A copy of [MD-Link](https://github.com/theSEGAshop/MD-Link) (as it was on 12 December 2026) with MD Hold'em's tables
added, so MD Hold'em can be tried on real hardware **without touching MD-Link**. The Lobby page workflow builds this
copy's firmware and puts it next to the lobby page: "Make my adapter file" there uses it.

It's the full MD-Link firmware (Neo-Pool MD and SMS, MDMC, MSMC all still work), plus MD Hold'em.

**Once it's proven on hardware**, it goes into MD-Link (the files listed below) and this folder is deleted, so MD-Link
stays the one home of the adapter's code.

New: `mdhe.c`, `mdhe.h`, `mdhe_proto.h`, `holdem/`, `tests/mdhe_check.c`, `tests/mdhe_bridge.c`.
Changed: `pico/main.c`, `pico/CMakeLists.txt`, `radio/radio_pico.c`, `radio/radio_pico.h`, `tools/install.sh`, `README.md`
(and MD-Link's `.github/workflows/firmware.yml` gets the MD Hold'em test steps from this repo's `pages.yml`).

Note: an update over Wi-Fi from the Neo-Pool MD Link page puts MD-Link's own firmware (without MD Hold'em) back on the
adapter. Make the adapter file again in the MD Hold'em page to go back to this one.
