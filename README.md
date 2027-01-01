<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
# Image-JPEG

Standalone JPEG decoder for the InfiltratorOS [Image v1 ABI](https://github.com/Infiltrator-Projects/Libraries/blob/6c8afb0a16d3aa74ee05d486f06afc63dd8b8ecf/docs/Provider-ABIs-v1.md). The module implements the decoder directly in C++20. It has no external library imports and uses the amd64 Linux kernel's anonymous memory mappings for storage.

## Try it

Install either [release package](https://github.com/Infiltrator-Projects/Image-JPEG/releases/latest), then open [coast.jpg](tests/coast.jpg) or another JPEG file with [Image Viewer](https://github.com/Infiltrator-Projects/Image-Viewer/releases/latest).

```sh
/Programs/image-viewer tests/coast.jpg
```

## Decoding

The decoder reads 8-bit sequential and progressive Huffman scans, including interleaved scans, restart markers, component sampling, greyscale, RGB, YCbCr, CMYK and Adobe YCCK. It reconstructs the coefficient planes, applies the inverse DCT, interpolates subsampled colour channels and honours all eight EXIF orientations. The tag reader exposes available camera, lens, exposure, date, artist and copyright fields.

The decoder does not implement lossless, arithmetic-coded or higher precision JPEG. It does not apply ICC colour profiles. CMYK conversion uses the file's component values and Adobe marker.

The provider probes the file contents and supplies the required open, render and close operations. Output uses straight-alpha `0xAARRGGBB` pixels. Up to eight readers can be open at once. Inputs are limited to 128 MB and 67,108,864 pixels, with additional bounds on temporary storage.

## Saving

Writes baseline 8-bit 4:4:4 JPEG with a forward DCT, quantisation and Huffman coding. Transparent pixels are composited on white. Re-encoding is lossy. The existing Image v1 `write` function accepts straight ARGB pixels and a caller-owned sink. A new encoding contains pixels only. File metadata is not copied. A caller must discard partial output on error or cancellation. Run `make check` to exercise encoding and readback.

## Packaging and verification

The package `infiltrator-image-jpeg` upgrades the existing module in place at `/System/Resources/DataTypes/Images/sample-image-jpeg.so`. The filename and provider ID remain stable for compatibility with InfiltratorOS 1.0.178. The display name is now JPEG.

- `make check` builds the module and its C test host. It checks the pinned ABI headers, the single public entry point, zero imports, absence of linked libraries, valid pixels, cancellation, truncation and resource bounds.
- `make release` builds a portable amd64 Debian package and a native installer from a clean committed checkout. The native installer fetches the pinned commit and compiles it for the local CPU.
- `make check-package` tests both packages, upgrade and removal using a temporary package database. Building requires a C11 and C++20 toolchain, Make, binutils, coreutils, Git, Bash and dpkg. No codec development packages are required.

The checks cover a progressive landscape and a baseline image with EXIF rotation and restart markers. The released viewer also displays a checksum-pinned [photograph](https://github.com/matplotlib/matplotlib/blob/v3.10.0/lib/matplotlib/mpl-data/sample_data/grace_hopper.jpg). Only the photo is used from that repository, as CI input. GitHub Actions installs both builds on a disposable host and checks the displayed colours in the actual Image Viewer window. The GUI test tools are only used by CI. Screenshots are retained in the workflow's `viewer-windows` artifact.

Licensed under [GPL-3.0-or-later](LICENSE).
