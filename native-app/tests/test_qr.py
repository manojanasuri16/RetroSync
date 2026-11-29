"""Tests for "Scan QR to pair": the quirc decoder as built for the phone
(engine/qr_glue.c, engine/qr_libc/ shims, engine/qr_scan.cpp) and the
pairing payload parser, through build/rsqr_cli (made by tests/run.sh).

The frames are made from the PNG fixtures in tests/qr/ (one pixel per module)
the way a phone camera would see a QR code on another phone's screen:
scaled, placed off-centre on a darker surround, rotated, blurred, with
noise, low contrast and uneven light, at 320x240 and 640x480.

Needs Pillow and numpy; skipped (with a message) when they are missing.

    python3 native-app/tests/test_qr.py [-v] [-k name]
"""
import os
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CLI = os.path.join(ROOT, "build", "rsqr_cli")
FIX = os.path.join(HERE, "qr")
ANDROID_SAMPLE = os.path.join(ROOT, "..", "android", "dist", "pairing-sample.png")

try:
    import numpy as np
    from PIL import Image, ImageFilter
    HAVE_IMG = True
except ImportError:  # pragma: no cover
    HAVE_IMG = False

EXAMPLE = "RETROSYNC1;h=192.168.1.23;p=8388;k=0123456789abcdef0123456789abcdef;n=Pixel"
EXAMPLE_OK = "192.168.1.23|8388|0123456789abcdef0123456789abcdef|Pixel"
PAYLOADS = {
    "pair_example_L": EXAMPLE,
    "pair_example_M": EXAMPLE,
    "pair_longname_M": "RETROSYNC1;h=10.0.0.254;p=65535;k=ffffffffffffffffffffffffffffffff;"
                       "n=Living room PC_2.0-test",
    "pair_v6_L": "RETROSYNC1;h=172.16.5.9;p=8388;k=0123456789abcdef0123456789abcdef;n=Galaxy S9",
    "other_url_M": "https://example.com/not-retrosync",
}

TIMES = []


def run_cli(args):
    p = subprocess.run([CLI] + args, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return p.returncode, p.stdout


def scene(name, w, h, module, angle=0.0, blur=0.0, noise=0.0, lo=0, hi=255,
          gradient=0.0, mirror=False, dx=0, dy=0, seed=1, surround=70, path=None, tilt=0.0):
    """A w x h luminance frame (numpy uint8) with the fixture in it.
    module: pixels per module (fractions allowed: the code is drawn 8x and
    scaled down with area averaging, as a camera sensor sees edges).
    tilt: perspective, the top edge narrower than the bottom by that fraction."""
    src = Image.open(path or os.path.join(FIX, name + ".png")).convert("L")
    if path:
        qr = src
        # a big sample PNG: scale it to the wanted overall size
        side = int(round(module))
        qr = qr.resize((side, side), Image.BILINEAR)
    else:
        size = int(round(src.size[0] * module))
        big = src.resize((src.size[0] * 8, src.size[1] * 8), Image.NEAREST)
        qr = big.resize((size, size), Image.BOX)
    canvas = Image.new("L", (w * 2, h * 2), surround)
    cx = (canvas.size[0] - qr.size[0]) // 2 + dx
    cy = (canvas.size[1] - qr.size[1]) // 2 + dy
    canvas.paste(qr, (cx, cy))
    if tilt:
        W, H = canvas.size
        x0, y0 = cx, cy
        x1, y1 = cx + qr.size[0], cy + qr.size[1]
        d = (x1 - x0) * tilt / 2.0
        # where the corners of the code go: top edge pulled in by d each side
        dst = [(x0 + d, y0), (x1 - d, y0), (x1, y1), (x0, y1)]
        src_pts = [(x0, y0), (x1, y0), (x1, y1), (x0, y1)]
        coeffs = _perspective_coeffs(dst, src_pts)
        canvas = canvas.transform((W, H), Image.PERSPECTIVE, coeffs, Image.BICUBIC,
                                  fillcolor=surround)
    if angle:
        canvas = canvas.rotate(angle, resample=Image.BICUBIC, fillcolor=surround)
    canvas = canvas.crop((w // 2, h // 2, w // 2 + w, h // 2 + h))
    if mirror:
        canvas = canvas.transpose(Image.FLIP_LEFT_RIGHT)
    if blur:
        canvas = canvas.filter(ImageFilter.GaussianBlur(blur))
    a = np.asarray(canvas).astype(np.float64)
    a = lo + (hi - lo) * a / 255.0
    if gradient:
        ramp = np.linspace(1.0 - gradient, 1.0 + gradient * 0.3, w)[None, :]
        a = a * ramp
    if noise:
        rng = np.random.RandomState(seed)
        a = a + rng.normal(0, noise, a.shape)
    return np.clip(np.rint(a), 0, 255).astype(np.uint8)


def _perspective_coeffs(dst, src):
    """PIL PERSPECTIVE coefficients mapping output (dst) points to input (src)."""
    m = []
    rhs = []
    for (x, y), (u, v) in zip(dst, src):
        m.append([x, y, 1, 0, 0, 0, -u * x, -u * y])
        m.append([0, 0, 0, x, y, 1, -v * x, -v * y])
        rhs += [u, v]
    return np.linalg.solve(np.array(m, float), np.array(rhs, float)).tolist()


class Base(unittest.TestCase):
    def setUp(self):
        if not os.path.exists(CLI):
            self.fail("build/rsqr_cli missing: run tests/run.sh")
        if not HAVE_IMG:
            self.skipTest("Pillow / numpy not installed")
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        if hasattr(self, "tmp"):
            for f in os.listdir(self.tmp):
                os.remove(os.path.join(self.tmp, f))
            os.rmdir(self.tmp)

    def decode(self, frame):
        h, w = frame.shape
        p = os.path.join(self.tmp, "f.raw")
        with open(p, "wb") as f:
            f.write(frame.tobytes())
        code, out = run_cli(["decode", str(w), str(h), p])
        return self.parse_out(code, out)

    def parse_out(self, code, out):
        lines = out.split(b"\n")
        head = lines[0].split()
        if head and head[0] == b"FOUND":
            TIMES.append((float(head[2])))
            return lines[1].decode("latin-1")
        self.assertIn(head[0] if head else b"", (b"NONE",), out)
        return None

    def assertDecodes(self, frame, payload):
        got = self.decode(frame)
        self.assertEqual(got, payload)


@unittest.skipUnless(HAVE_IMG, "Pillow / numpy not installed")
class Decode(Base):
    def test_clean_every_fixture_at_qvga(self):
        for name, payload in sorted(PAYLOADS.items()):
            with self.subTest(name=name):
                self.assertDecodes(scene(name, 320, 240, 4), payload)

    def test_module_sizes_at_320x240(self):
        # 33..41 modules + quiet zone: 2 px per module is the smallest that fits
        # a camera's view; 5 px fills most of a 240 px high frame
        for module in (2, 2.5, 3, 4, 5):
            with self.subTest(module=module):
                self.assertDecodes(scene("pair_example_L", 320, 240, module), EXAMPLE)

    def test_module_sizes_at_640x480(self):
        for module in (2, 3, 5, 8, 10):
            with self.subTest(module=module):
                self.assertDecodes(scene("pair_example_M", 640, 480, module), EXAMPLE)

    def test_blur(self):
        for blur, module in ((0.8, 4), (1.2, 4), (1.5, 5), (2.0, 8)):
            with self.subTest(blur=blur, module=module):
                w, h = (640, 480) if module * 45 > 240 else (320, 240)
                self.assertDecodes(scene("pair_example_L", w, h, module, blur=blur), EXAMPLE)

    def test_noise(self):
        for noise in (8, 15, 25):
            with self.subTest(noise=noise):
                self.assertDecodes(scene("pair_example_M", 320, 240, 4, noise=noise, seed=noise),
                                   EXAMPLE)

    def test_rotation(self):
        for angle in (3, 8, 15, 30, 45, 90, 180, -20):
            with self.subTest(angle=angle):
                self.assertDecodes(scene("pair_example_L", 640, 480, 5, angle=angle), EXAMPLE)

    def test_rotation_small_frame(self):
        for angle in (5, 10, -7):
            with self.subTest(angle=angle):
                self.assertDecodes(scene("pair_example_L", 320, 240, 4, angle=angle), EXAMPLE)

    def test_small_angles_all_decode(self):
        # a hand-held phone is mostly a few degrees off; plain quirc missed
        # some of these (see third_party/quirc/retrosync-affine-grouping.patch)
        for module, (w, h) in ((4, (320, 240)), (5, (640, 480)), (3.5, (320, 240))):
            for angle in [a / 2.0 for a in range(-40, 41, 3)]:
                with self.subTest(module=module, angle=angle):
                    self.assertDecodes(scene("pair_example_L", w, h, module, angle=angle),
                                       EXAMPLE)

    def test_fractional_module_sizes(self):
        for module in (2.7, 3.3, 4.6, 6.4):
            with self.subTest(module=module):
                w, h = (640, 480) if module * 45 > 240 else (320, 240)
                self.assertDecodes(scene("pair_example_M", w, h, module, angle=2), EXAMPLE)

    def test_perspective_tilt(self):
        for tilt, angle in ((0.1, 0), (0.2, 5), (0.15, -12)):
            with self.subTest(tilt=tilt, angle=angle):
                self.assertDecodes(scene("pair_example_L", 640, 480, 6, tilt=tilt, angle=angle,
                                         blur=0.8, noise=5), EXAMPLE)

    def test_low_contrast(self):
        for lo, hi in ((80, 170), (100, 150), (20, 80), (170, 230)):
            with self.subTest(lo=lo, hi=hi):
                self.assertDecodes(scene("pair_example_L", 320, 240, 4, lo=lo, hi=hi), EXAMPLE)

    def test_uneven_light(self):
        self.assertDecodes(scene("pair_example_M", 640, 480, 5, gradient=0.5, lo=30, hi=220),
                           EXAMPLE)

    def test_camera_like_qvga(self):
        # all at once, as a phone camera would see it on another phone's screen
        f = scene("pair_example_L", 320, 240, 4, angle=7, blur=0.9, noise=8, lo=40, hi=200,
                  gradient=0.3, dx=-20, dy=10, seed=3)
        self.assertDecodes(f, EXAMPLE)

    def test_camera_like_vga(self):
        f = scene("pair_example_M", 640, 480, 6, angle=-11, blur=1.3, noise=10, lo=50, hi=210,
                  gradient=0.35, dx=40, dy=-30, seed=4)
        self.assertDecodes(f, EXAMPLE)

    def test_camera_like_v6_long_name(self):
        f = scene("pair_longname_M", 640, 480, 5, angle=4, blur=1.0, noise=8, lo=40, hi=210,
                  seed=5)
        self.assertDecodes(f, PAYLOADS["pair_longname_M"])

    def test_mirrored(self):
        self.assertDecodes(scene("pair_example_L", 320, 240, 4, mirror=True), EXAMPLE)

    def test_nothing_in_the_frame(self):
        rng = np.random.RandomState(9)
        for frame in (np.full((240, 320), 128, np.uint8),
                      np.zeros((240, 320), np.uint8),
                      rng.randint(0, 256, (240, 320)).astype(np.uint8),
                      rng.randint(0, 256, (480, 640)).astype(np.uint8)):
            self.assertIsNone(self.decode(frame))

    def test_half_a_code_does_not_decode(self):
        f = scene("pair_example_L", 320, 240, 4)
        f[:, 160:] = 255
        self.assertIsNone(self.decode(f))

    def test_too_small_frame_is_rejected(self):
        p = os.path.join(self.tmp, "t.raw")
        with open(p, "wb") as f:
            f.write(b"\x80" * 100)
        code, out = run_cli(["decode", "10", "10", p])
        self.assertTrue(out.startswith(b"NONE"), out)
        self.assertEqual(code, 2)

    def test_android_sample_if_present(self):
        if not os.path.exists(ANDROID_SAMPLE):
            self.skipTest("android/dist/pairing-sample.png not there yet")
        got = None
        for side in (200, 230, 400):
            w, h = (320, 240) if side < 240 else (640, 480)
            f = scene(None, w, h, side, path=ANDROID_SAMPLE, surround=60, blur=0.6, noise=5)
            got = self.decode(f)
            self.assertIsNotNone(got, "side %d" % side)
            self.assertTrue(got.startswith("RETROSYNC1;"), got)
        p = os.path.join(self.tmp, "p.bin")
        with open(p, "wb") as fh:
            fh.write(got.encode("latin-1"))
        code, out = run_cli(["parse", p])
        self.assertEqual(code, 0, out)


@unittest.skipUnless(HAVE_IMG, "Pillow / numpy not installed")
class Convert(Base):
    """Viewfinder bitmaps (RGB565, 4444, BGR24, BGRx32) -> luminance -> decode."""

    def frame_bytes(self, gray, fmt):
        rgb = np.stack([gray, gray, gray], axis=-1).astype(np.uint32)
        # a coloured tint, as a real viewfinder has, so the weights matter
        rgb[..., 0] = np.clip(rgb[..., 0] * 1.05, 0, 255)
        rgb[..., 2] = np.clip(rgb[..., 2] * 0.85, 0, 255)
        r, g, b = rgb[..., 0], rgb[..., 1], rgb[..., 2]
        h, w = gray.shape
        if fmt == "565":
            v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
            data = v.astype("<u2").tobytes()
            stride = w * 2
        elif fmt == "444":
            v = ((r >> 4) << 8) | ((g >> 4) << 4) | (b >> 4)
            data = v.astype("<u2").tobytes()
            stride = w * 2
        elif fmt == "bgr24":
            # rows padded to 4 bytes, as CFbsBitmap::ScanLineLength does
            row = np.stack([b, g, r], axis=-1).astype(np.uint8).reshape(h, w * 3)
            stride = (w * 3 + 3) & ~3
            pad = np.zeros((h, stride - w * 3), np.uint8)
            data = np.hstack([row, pad]).tobytes()
        else:
            data = np.stack([b, g, r, np.full_like(r, 255)], axis=-1).astype(np.uint8).tobytes()
            stride = w * 4
        return data, stride

    def convert(self, gray, fmt, step):
        data, stride = self.frame_bytes(gray, fmt)
        h, w = gray.shape
        p = os.path.join(self.tmp, "c.raw")
        with open(p, "wb") as f:
            f.write(data)
        code, out = run_cli(["convert", fmt, str(w), str(h), str(stride), str(step), p])
        return self.parse_out(code, out)

    def test_formats(self):
        g = scene("pair_example_L", 318, 238, 4, noise=5, lo=30, hi=220)   # odd stride for 24-bit
        for fmt in ("565", "444", "bgr24", "bgrx32"):
            with self.subTest(fmt=fmt):
                self.assertEqual(self.convert(g, fmt, 1), EXAMPLE)

    def test_vga_halved_to_qvga(self):
        g = scene("pair_example_M", 640, 480, 7, angle=6, blur=1.0, noise=8, lo=40, hi=210)
        for fmt in ("565", "bgrx32"):
            with self.subTest(fmt=fmt):
                self.assertEqual(self.convert(g, fmt, 2), EXAMPLE)


def phone_scene(name, w, h, module, gauss=0.0, box=0, grid=0, lo=0, hi=255, noise=0.0,
                angle=0.0, invert=False, seed=1):
    """What the N82 sees of a QR code on a phone screen: out of focus (a
    Gaussian or box blur of 1-3 px at 320x240), the screen's pixel grid
    (dark lines every `grid` px, slightly turned against the camera's, so
    they beat into moire), low contrast, sensor noise."""
    f = scene(name, w, h, module, angle=angle, lo=lo, hi=hi, surround=60).astype(np.float64)
    if grid:
        yy, xx = np.mgrid[0:h, 0:w]
        c, s = np.cos(0.05), np.sin(0.05)
        u = (xx * c + yy * s) % grid
        v = (-xx * s + yy * c) % grid
        f = f * np.where((u < grid * 0.3) | (v < grid * 0.3), 0.6, 1.0)
    img = Image.fromarray(np.clip(f, 0, 255).astype(np.uint8))
    if box:
        img = img.filter(ImageFilter.BoxBlur(box))
    if gauss:
        img = img.filter(ImageFilter.GaussianBlur(gauss))
    a = np.asarray(img).astype(np.float64)
    if noise:
        a = a + np.random.RandomState(seed).normal(0, noise, a.shape)
    a = np.clip(np.rint(a), 0, 255).astype(np.uint8)
    return 255 - a if invert else a


ROBUST = []          # (pc ms, float maps, fixed maps, fitness evaluations) per robust run


@unittest.skipUnless(HAVE_IMG, "Pillow / numpy not installed")
class PhoneLike(Base):
    """The decoder path the phone runs (RsQrDecoder::DecodeRobust: plain,
    then adaptive / sharpened / centre 2x / inverted variants, at most 3
    quirc passes per frame), on frames like the N82's viewfinder gave."""

    def robust(self, frame, max_attempts=3, frames=5):
        h, w = frame.shape
        p = os.path.join(self.tmp, "r.raw")
        with open(p, "wb") as f:
            f.write(frame.tobytes())
        code, out = run_cli(["robust", str(w), str(h), p, str(max_attempts), str(frames)])
        lines = out.split(b"\n")
        head = lines[0].split()
        self.assertIn(head[0], (b"FOUND", b"NONE"), out)
        info = {"result": int(head[1]), "ms": float(head[2]), "jobs": int(head[3]),
                "attempts": int(head[4]), "caps": int(head[5]), "grids": int(head[6]),
                "variant": head[7].decode(), "fmaps": int(head[-3]), "xmaps": int(head[-2]),
                "fits": int(head[-1])}
        ROBUST.append((info["ms"], info["fmaps"], info["xmaps"], info["fits"]))
        payload = lines[1].decode("latin-1") if head[0] == b"FOUND" else None
        return payload, info

    def assertRobust(self, frame, payload=EXAMPLE, **kw):
        got, info = self.robust(frame, **kw)
        self.assertEqual(got, payload, info)
        return info

    def test_defocus_gaussian_qvga(self):
        # a 4-5 px module (the code about 180 px wide in 320x240) stays
        # readable up to a Gaussian blur of 1.5 px; 5 px modules up to 2 px
        for module, blur in ((4, 1.0), (4, 1.5), (5, 1.0), (5, 1.5), (5, 2.0)):
            with self.subTest(module=module, blur=blur):
                self.assertRobust(phone_scene("pair_example_L", 320, 240, module, gauss=blur,
                                              noise=4))

    def test_defocus_box_qvga(self):
        for module, radius in ((3, 1), (4, 1), (4, 2), (5, 1), (5, 2)):
            with self.subTest(module=module, radius=radius):
                self.assertRobust(phone_scene("pair_example_L", 320, 240, module, box=radius,
                                              noise=4))

    def test_variants_rescue_what_plain_misses(self):
        # plain quirc fails these; a variant decodes them within 5 frames
        cases = (("adaptive/sharpen", phone_scene("pair_example_L", 320, 240, 3, gauss=1.2,
                                                  noise=4)),
                 ("sharpen small", phone_scene("pair_example_L", 320, 240, 2, gauss=0.9,
                                               noise=3)),
                 ("centre 2x", phone_scene("pair_example_L", 320, 240, 1.6, noise=3)),
                 ("inverted", phone_scene("pair_example_L", 320, 240, 4, noise=3, invert=True)))
        for name, frame in cases:
            with self.subTest(case=name):
                self.assertIsNone(self.decode(frame))
                self.assertRobust(frame)

    def test_screen_moire(self):
        for grid, blur in ((2, 0.7), (2, 1.2), (3, 0.7), (3, 1.2)):
            with self.subTest(grid=grid, blur=blur):
                self.assertRobust(phone_scene("pair_example_L", 320, 240, 4, grid=grid,
                                              gauss=blur))

    def test_moire_vga(self):
        self.assertRobust(phone_scene("pair_example_M", 640, 480, 7, grid=3, gauss=1.5,
                                      angle=5, noise=4))

    def test_low_contrast_and_blur(self):
        for lo, hi in ((100, 140), (110, 135), (60, 110), (170, 215)):
            with self.subTest(lo=lo, hi=hi):
                self.assertRobust(phone_scene("pair_example_L", 320, 240, 4, lo=lo, hi=hi,
                                              gauss=1.2, noise=3))

    def test_all_at_once(self):
        f = phone_scene("pair_example_L", 320, 240, 4.5, gauss=1.2, grid=3, lo=50, hi=190,
                        noise=5, angle=-6, seed=7)
        self.assertRobust(f)

    def test_every_variant_on_a_clean_frame(self):
        f = phone_scene("pair_example_L", 320, 240, 4, noise=3)
        small = phone_scene("pair_example_L", 320, 240, 2, noise=3)   # fits the centre half
        p = os.path.join(self.tmp, "v.raw")
        for v in range(5):
            data = (255 - f) if v == 4 else small if v == 3 else f
            with open(p, "wb") as fh:
                fh.write(data.tobytes())
            with self.subTest(variant=v):
                code, out = run_cli(["variant", str(v), "320", "240", p])
                self.assertTrue(out.startswith(b"FOUND"), out)
                self.assertEqual(out.split(b"\n")[1].decode(), EXAMPLE)

    def test_cost_is_bounded_without_a_code(self):
        # nothing that looks like a code: 2 quirc passes per frame, no more
        rng = np.random.RandomState(3)
        frames = (np.full((240, 320), 128, np.uint8),
                  rng.randint(0, 256, (240, 320)).astype(np.uint8),
                  np.asarray(Image.fromarray(rng.randint(0, 256, (240, 320)).astype(np.uint8))
                             .filter(ImageFilter.GaussianBlur(2))))
        for i, f in enumerate(frames):
            with self.subTest(frame=i):
                got, info = self.robust(f, frames=5)
                self.assertIsNone(got)
                self.assertLessEqual(info["attempts"], 2 * 5, info)

    def test_cost_is_bounded_with_an_unreadable_code(self):
        # a code seen but too blurred to read: at most 3 passes per frame
        f = phone_scene("pair_example_L", 320, 240, 4, gauss=2.5, noise=4)
        got, info = self.robust(f, frames=5)
        self.assertIsNone(got)
        self.assertLessEqual(info["attempts"], 3 * 5, info)
        self.assertLessEqual(info["fits"], 81 * 8 * 3 * 5, info)    # 8 grids max per pass

    def test_still_downscaled_by_three(self):
        # a 1600x1200 still averaged 3x3 down to 533x400, as Feed() does
        g = phone_scene("pair_example_M", 1600, 1200, 16, gauss=2.5, noise=4)
        rgb = np.stack([g, g, g], axis=-1).astype(np.uint32)
        v = ((rgb[..., 0] >> 3) << 11) | ((rgb[..., 1] >> 2) << 5) | (rgb[..., 2] >> 3)
        p = os.path.join(self.tmp, "s.raw")
        with open(p, "wb") as fh:
            fh.write(v.astype("<u2").tobytes())
        code, out = run_cli(["convert", "565", "1600", "1200", "3200", "3", p])
        self.assertTrue(out.startswith(b"FOUND"), out)
        self.assertEqual(out.split(b"\n")[1].decode(), EXAMPLE)

    def test_benchmark_integer_mode(self):
        # The perspective fit (the hot loop) runs in fixed point: per fitted
        # grid ~153 000 fixed-point maps and only ~1 100 float ones (upstream
        # quirc: all ~154 000 in software floating point). Prints a phone
        # estimate; the assumptions are in the README.
        frames = [phone_scene("pair_example_L", 320, 240, m, gauss=g, noise=4, seed=i)
                  for i, (m, g) in enumerate(((4, 0.8), (4, 1.2), (5, 1.0), (4.5, 1.5)))]
        rows = []
        for f in frames:
            got, info = self.robust(f, frames=1)
            self.assertEqual(got, EXAMPLE, info)
            rows.append(info)
            self.assertGreater(info["fits"], 0)
            per_fit_float = info["fmaps"] / float(info["fits"])
            per_fit_fixed = info["xmaps"] / float(info["fits"])
            self.assertLess(per_fit_float, 30, info)       # ~13.6 float maps per evaluation
            self.assertGreater(per_fit_fixed, 1000, info)
        BENCH.extend(rows)


BENCH = []
# phone estimate (best guess, README): ARM1136 at 369 MHz without an FPU in
# use: a float map ~25 soft-float calls ~ 8 us, a fixed-point map ~ 1 us,
# the integer rest ~ 30x the PC time
PHONE_US_FLOAT_MAP = 8.0
PHONE_US_FIXED_MAP = 1.0
PHONE_INT_FACTOR = 30.0


class Parse(unittest.TestCase):
    def setUp(self):
        if not os.path.exists(CLI):
            self.fail("build/rsqr_cli missing: run tests/run.sh")
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        for f in os.listdir(self.tmp):
            os.remove(os.path.join(self.tmp, f))
        os.rmdir(self.tmp)

    def parse(self, payload):
        if isinstance(payload, str):
            payload = payload.encode("latin-1")
        p = os.path.join(self.tmp, "p.bin")
        with open(p, "wb") as f:
            f.write(payload)
        code, out = run_cli(["parse", p])
        out = out.decode("latin-1").strip()
        if code == 0:
            self.assertTrue(out.startswith("OK "), out)
            return out[3:]
        self.assertEqual(code, 1, out)
        self.assertTrue(out.startswith("ERR "), out)
        return int(out.split()[1])

    def test_valid(self):
        cases = [
            (EXAMPLE, EXAMPLE_OK),
            (EXAMPLE.replace("0123456789abcdef0123456789abcdef", "0123456789ABCDEF0123456789ABCDEF"),
             EXAMPLE_OK),                                       # key lower-cased
            (EXAMPLE + "\n", EXAMPLE_OK),
            (EXAMPLE + "\r\n", EXAMPLE_OK),
            (EXAMPLE + ";", EXAMPLE_OK),
            ("RETROSYNC1;n=Pixel;k=0123456789abcdef0123456789abcdef;p=8388;h=192.168.1.23",
             EXAMPLE_OK),                                       # any order
            ("RETROSYNC1;h=192.168.1.23;p=8388;k=0123456789abcdef0123456789abcdef",
             "192.168.1.23|8388|0123456789abcdef0123456789abcdef|Computer"),
            ("RETROSYNC1;h=192.168.1.23;p=8388;k=0123456789abcdef0123456789abcdef;n=",
             "192.168.1.23|8388|0123456789abcdef0123456789abcdef|Computer"),
            ("RETROSYNC1;h=192.168.1.23;p=8388;k=0123456789abcdef0123456789abcdef;n=  My PC  ",
             "192.168.1.23|8388|0123456789abcdef0123456789abcdef|My PC"),
            ("RETROSYNC1;h=10.0.0.1;p=1;k=00000000000000000000000000000000;n=a.b_c-d 9",
             "10.0.0.1|1|00000000000000000000000000000000|a.b_c-d 9"),
            ("RETROSYNC1;h=223.255.255.254;p=65535;k=ffffffffffffffffffffffffffffffff;n=" + "x" * 24,
             "223.255.255.254|65535|ffffffffffffffffffffffffffffffff|" + "x" * 24),
            ("RETROSYNC1;h=192.168.1.23;p=8388;k=0123456789abcdef0123456789abcdef;n=Pixel;v=2",
             EXAMPLE_OK),                                       # a later field is ignored
        ]
        for payload, want in cases:
            with self.subTest(payload=payload):
                self.assertEqual(self.parse(payload), want)

    def test_not_retrosync(self):
        for payload in ("https://example.com", "RETROSYNC2;h=1.2.3.4;p=1;k=" + "a" * 32,
                        "retrosync1;h=192.168.1.23;p=8388;k=" + "a" * 32,
                        "RETROSYNC1", "RETROSYNC1:h=1.2.3.4", " RETROSYNC1;h=1.2.3.4",
                        "WIFI:S:x;T:WPA;P:y;;"):
            with self.subTest(payload=payload):
                self.assertEqual(self.parse(payload), 4)   # RS_PAIR_EPREFIX

    def test_empty(self):
        self.assertEqual(self.parse(""), 1)
        self.assertEqual(self.parse("\r\n"), 1)

    def test_bad_host(self):
        base = "RETROSYNC1;h=%s;p=8388;k=0123456789abcdef0123456789abcdef;n=Pixel"
        for host in ("", "256.1.1.1", "1.2.3", "1.2.3.4.5", "01.2.3.4", "1.2.3.04", "0.0.0.0",
                     "0.1.2.3", "127.0.0.1", "224.0.0.1", "239.1.1.1", "255.255.255.255",
                     "1.2.3.4 ", " 1.2.3.4", "-1.2.3.4", "+1.2.3.4", "1..3.4", "1.2.3.",
                     ".1.2.3", "evil.example.com", "::1", "[fe80::1]", "1.2.3.4:80",
                     "1.2.3.4/24", "0x7f.0.0.1", "1234.1.1.1", "192.168.1.23\\x"):
            with self.subTest(host=host):
                self.assertEqual(self.parse(base % host), 7)

    def test_bad_port(self):
        base = "RETROSYNC1;h=192.168.1.23;p=%s;k=0123456789abcdef0123456789abcdef"
        for port in ("", "0", "65536", "99999", "123456", "080", "-1", "+80", "8388 ", "abc",
                     "8e3", "0x20", "4294967297"):
            with self.subTest(port=port):
                self.assertEqual(self.parse(base % port), 8)

    def test_bad_key(self):
        base = "RETROSYNC1;h=192.168.1.23;p=8388;k=%s"
        for key in ("", "a" * 31, "a" * 33, "g" * 32, "4326fa7f7f390afaa778e2bf98722b0 ",
                    " 4326fa7f7f390afaa778e2bf98722b0", "4326fa7f-7f39-0afa-a778-e2bf98722b",
                    "a" * 64):
            with self.subTest(key=key):
                self.assertEqual(self.parse(base % key), 9)

    def test_bad_name(self):
        base = "RETROSYNC1;h=192.168.1.23;p=8388;k=0123456789abcdef0123456789abcdef;n=%s"
        for name in ("x" * 25, "<script>", "a/b", "..\\..\\x", "a=b", "name%s%n", "tab\x09",
                     "it's", "a,b", "a*b", "C:"):
            with self.subTest(name=name):
                r = self.parse(base % name)
                self.assertIn(r, (10, 3), name)   # ENAME, or ECHAR for control bytes

    def test_bad_bytes(self):
        good = EXAMPLE.encode()
        for payload in (good[:20] + b"\x00" + good[21:], good + b"\x00", good + b"\x7f",
                        good.replace(b"Pixel", b"Pix\xc3\xa9l"), good.replace(b"Pixel", b"Pi\x1bxl"),
                        b"\xff\xfe" + good, good[:-1] + b"\x80"):
            with self.subTest(payload=payload):
                self.assertEqual(self.parse(payload), 3)

    def test_too_long(self):
        self.assertEqual(self.parse(EXAMPLE + ";z=" + "a" * 100), 2)
        self.assertEqual(self.parse("RETROSYNC1;" + "h=1.2.3.4;" * 2000), 2)
        self.assertEqual(self.parse("A" * 100000), 2)

    def test_malformed_fields(self):
        k = "k=0123456789abcdef0123456789abcdef"
        for payload in ("RETROSYNC1;h=1.2.3.4;;p=1;" + k, "RETROSYNC1;;h=1.2.3.4;p=1;" + k,
                        "RETROSYNC1;h=1.2.3.4;p=1;" + k + ";;", "RETROSYNC1;h;p=1;" + k,
                        "RETROSYNC1;=1.2.3.4;p=1;" + k, "RETROSYNC1;h=1.2.3.4;p=1;" + k + ";X=1",
                        "RETROSYNC1;h=1.2.3.4;p=1;" + k + ";v2=1", "RETROSYNC1;", "RETROSYNC1;;"):
            with self.subTest(payload=payload):
                self.assertEqual(self.parse(payload), 5)

    def test_duplicates(self):
        k = "k=0123456789abcdef0123456789abcdef"
        for payload in ("RETROSYNC1;h=1.2.3.4;h=5.6.7.8;p=1;" + k,
                        "RETROSYNC1;h=1.2.3.4;p=1;p=2;" + k,
                        "RETROSYNC1;h=1.2.3.4;p=1;" + k + ";" + k,
                        "RETROSYNC1;h=1.2.3.4;p=1;" + k + ";n=a;n=b"):
            with self.subTest(payload=payload):
                self.assertEqual(self.parse(payload), 6)

    def test_missing(self):
        k = "k=0123456789abcdef0123456789abcdef"
        for payload in ("RETROSYNC1;p=1;" + k, "RETROSYNC1;h=1.2.3.4;" + k,
                        "RETROSYNC1;h=1.2.3.4;p=1", "RETROSYNC1;n=x"):
            with self.subTest(payload=payload):
                self.assertEqual(self.parse(payload), 11)


if __name__ == "__main__":
    prog = unittest.main(exit=False, verbosity=1 if "-v" not in sys.argv else 2)
    if TIMES:
        TIMES.sort()
        print("decode time on this PC: median %.1f ms, max %.1f ms over %d decodes"
              % (TIMES[len(TIMES) // 2], TIMES[-1], len(TIMES)))
    if ROBUST:
        ms = sorted(r[0] for r in ROBUST)
        print("phone-path decode (DecodeRobust, all jobs of a run) on this PC: median %.1f ms,"
              " max %.1f ms over %d runs" % (ms[len(ms) // 2], ms[-1], len(ms)))
    for b in BENCH:
        est = (b["ms"] * PHONE_INT_FACTOR / 1000.0 + b["fmaps"] * PHONE_US_FLOAT_MAP / 1e6 +
               b["xmaps"] * PHONE_US_FIXED_MAP / 1e6)
        old = (b["ms"] * PHONE_INT_FACTOR / 1000.0 +
               (b["fmaps"] + b["xmaps"]) * PHONE_US_FLOAT_MAP / 1e6)
        print("bench: %d passes, %d fits, %d float + %d fixed-point maps, PC %.1f ms; "
              "phone estimate %.2f s (all-float as in 1.0.2: %.2f s)"
              % (b["attempts"], b["fits"], b["fmaps"], b["xmaps"], b["ms"], est, old))
    sys.exit(0 if prog.result.wasSuccessful() else 1)
