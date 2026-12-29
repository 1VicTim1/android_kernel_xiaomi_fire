# Fire touch recovery tools

Experimental. Run generators with Python 3 from this directory. Generated
ZIPs are unsigned. Recovery must support the legacy update-binary interface
and allow the package. Use only on fire with an unlocked bootloader, boot
header v2, page size 2048 and 128 MiB A/B boot partitions. Keep a verified
original boot image on a PC. No tool here installs a new driver without
a new kernel. See ../../BUILD_NOTES.md for the build procedure.

* For crDroid recovery, run `python3 fire_sideload.py` for a read-only check.
  To package a full test boot image use
  `python3 fire_sideload.py boot.img --original original-boot_a.img --slot a`
  with the actual slot and its exact backup. Omitting both optional arguments
  attempts a read-only backup via adb shell before entering sideload.
  This produces separate install and restore ZIPs containing full images.
  They validate the starting hash, require space for two images in /tmp
  and only write the selected active boot partition. The restore ZIP
  expects the installed test image. Keep the original for interrupted writes.
  Do not commit generated archives or device backups.
* `python3 make_modes.py` generates Default and 66 command-line tests for
  kernels that already have both switches. The Default ZIP only removes
  the exact suffix added by 66. It is unnecessary on a fresh default build.
  Modifying the header invalidates a signed image's AVB digest. Use a
  correctly built and signed image if verification is required. The ZIP
  does not update AVB metadata. No persistent backup is made by this pair.
* `python3 package.py` makes the older /sdcard/FireTouch workflow for
  recoveries with decrypted storage. It expects boot.img and boot.img.sha256
  there and stores a slot-specific backup in the same directory.

Local simulations (no device interaction), after generating the mode and
storage ZIPs, are `python3 test_modes.py`, `python3 test_sideload.py` and
`python3 test.py`. They cannot verify the actual recovery environment.
