# USB libraries (FAT32 USB drive, `USB_FAT=1`)

MercuryGX2 links these two libraries statically when built with `USB_FAT=1`.
They are not copied into this repository: they are built and installed in the
SDK profile `r51-wut1.9.1-sdl2.32.7-usb-20261028` (`wut/usr/lib`,
`wut/usr/include`) from the sources below plus the patches in this folder.

| Library | Source | Patch | License |
| --- | --- | --- | --- |
| libfat 1.1.5 (Wii U fork) | https://github.com/wiiu-env/libfat, commit `6517ae03e07388c6b01d05baf245772bdf7b476e` | `libfat-wiiu-usb.patch` (SHA256 `980c4806ce22e1a31abc63f5ab76fdc2784650d757d56c0a2ab480d619794691`): Mocha disc interface, recursive partition mutex, aligned cache, allocation cleanup, mirrored FAT writes | BSD-style (`libfat.txt`) |
| libmocha | https://github.com/wiiu-env/libmocha, commit `50fefdf8307a875c63bdbdcf6c973779d4ddac92` | `libmocha-wiiu-usb.patch` (SHA256 `bf0af7602a20770e513e76003cfb3ef3e543c2ef1fe7d22e13cfb793a0ca20c0`): newlib handle typedefs, format casts | LGPL-3.0 (`libmocha.txt`) |

To rebuild a profile with them, see the workspace SDK notes for this profile;
to relink MercuryGX2 against a changed libmocha, build it with `USB_FAT=1`
against an SDK whose `wut/usr/lib/libmocha.a` is the changed library.

The USB drive needs Aroma's Mocha service on the console. MercuryGX2 only
reads games from the drive; saves, covers and settings stay on the SD card.
