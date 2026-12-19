# Device trees for the QEMU tests

- `rpi5-on-raspi4b.dts`: the device tree of a Raspberry Pi 5 with its devices moved to the addresses of
  QEMU's `raspi4b` machine. Derived from the Raspberry Pi device trees (GPL-2.0 or GPL/MIT, see
  `../../THIRD_PARTY.md`); identifiers of our board are zeroed.
- `bcm2711-rpi-4-b.dtb` is not included. Three tests of `../test-qemu.sh` (raspi4b, raspi4b-off0,
  raspi4b-dirtyram) use it and print `SKIP` without it. Copy it from a Raspberry Pi OS installation
  (`/boot/firmware/bcm2711-rpi-4-b.dtb`) or from the `boot/` directory of
  https://github.com/raspberrypi/firmware. The one our tests used has the sha256
  `75761b73c284e26623e4d1624bff13e67bce2ae620880efd81d6571a3739fcfb`; another release should work too.
