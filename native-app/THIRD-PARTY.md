# Third-party code in RetroSync Native

## quirc (QR code decoder)

- What: the QR-code recognition library used by "Scan QR to pair".
- Where it came from: https://github.com/dlbeer/quirc, commit
  `f2e4271ae43a15d9263704e07bc86cba5697d74d` (2026-10-28, after v1.2).
- Licence: ISC, Copyright (C) 2010-2012 Daniel Beer. The full text is in
  `third_party/quirc/LICENSE` and ships with the source.
- Files taken: `lib/quirc.c`, `lib/decode.c`, `lib/identify.c`,
  `lib/version_db.c`, `lib/quirc.h`, `lib/quirc_internal.h` (the demos,
  tests and build files were left out).
- Local changes, two patches:
- (1) `lib/identify.c` finds a capstone's neighbours in an
  affine frame built from the capstone's averaged sides instead of
  extrapolating its 8-parameter perspective. Upstream misses some codes
  held a few degrees off straight (in our sweep of -20..+20 degrees,
  6 of 81 angles at 5 px per module and 31 of 81 at 3 px failed; with
  the patch 0 and 1). The diff is
  `third_party/quirc/retrosync-affine-grouping.patch`.
- (2) speed on a phone without a floating point unit (1.0.3),
  `third_party/quirc/retrosync-phone-speed.patch` (applies after (1)):
  the grid fitness tests (`fitness_cell` and callers, ~150 000 perspective
  maps per candidate grid) evaluate the perspective in fixed point (64-bit
  integer multiplies, one 32-bit division per point) when built with
  `QUIRC_FIXED_FITNESS`, with the float code kept for transforms outside
  the fixed-point range; Otsu's threshold is computed in integers;
  `QUIRC_MAX_CAPSTONES` / `QUIRC_MAX_GRIDS` can be set from the command line
  (we use 8 grids); `RS_QR_PROFILE` counts operations for the PC benchmark
  only. Every QR test gives the same results as before the change.
- How it is built: as C99 against the small C library shims in
  `engine/qr_libc/` (no Open C or estlib on the phone; `malloc`, `memcpy`
  and friends go to `User::Alloc` and `Mem::` in `engine/qr_libc.cpp`),
  with `QUIRC_FLOAT_TYPE=float`, `QUIRC_FIXED_FITNESS`,
  `QUIRC_MAX_GRIDS=8` and `NDEBUG`; the shim `math.h` rounds in single
  precision (`rint` -> round half away from zero in float). Phone: `build.sh`
  (`build_qrdecode`, into `rsqrdecode.lib`). PC tests: `tests/run.sh`.
