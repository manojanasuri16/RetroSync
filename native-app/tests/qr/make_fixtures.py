"""Writes the QR fixtures used by tests/test_qr.py (one pixel per module,
4-module white quiet zone, black on white, PNG). Needs `segno`
(pip install segno); the PNGs are kept in the repository, so the tests
themselves do not need it.

    python3 native-app/tests/qr/make_fixtures.py
"""
import os
import segno

HERE = os.path.dirname(os.path.abspath(__file__))

FIXTURES = [
    # name, payload, error level, version (None = smallest)
    ("pair_example_L", "RETROSYNC1;h=192.168.1.23;p=8388;k=0123456789abcdef0123456789abcdef;n=Pixel", "L", None),
    ("pair_example_M", "RETROSYNC1;h=192.168.1.23;p=8388;k=0123456789abcdef0123456789abcdef;n=Pixel", "M", None),
    ("pair_longname_M", "RETROSYNC1;h=10.0.0.254;p=65535;k=ffffffffffffffffffffffffffffffff;n=Living room PC_2.0-test", "M", None),
    ("pair_v6_L", "RETROSYNC1;h=172.16.5.9;p=8388;k=0123456789abcdef0123456789abcdef;n=Galaxy S9", "L", 6),
    ("other_url_M", "https://example.com/not-retrosync", "M", None),
]


def main():
    for name, payload, err, version in FIXTURES:
        qr = segno.make_qr(payload, error=err, version=version, boost_error=False)
        path = os.path.join(HERE, name + ".png")
        qr.save(path, scale=1, border=4, dark="black", light="white")
        print("%s: version %s-%s, %d modules" % (path, qr.version, qr.error, qr.symbol_size(scale=1, border=0)[0]))


if __name__ == "__main__":
    main()
