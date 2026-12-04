#!/usr/bin/env python3
"""Turns tests/protocol-vectors.json into the C table used by test_vl_protocol.c.

The vectors are declarative: this script lays the fields out exactly as
docs/vitalink-protocol.md specifies them, so the expectations in the JSON stay
readable and no hand-computed hex dump can drift from the specification.

usage: gen_protocol_vectors.py protocol-vectors.json out.inc
"""
import json
import sys

PACKET_SIZE = 64
MAGIC = "VL"


def put16(buf, off, value):
    buf[off] = value & 0xFF
    buf[off + 1] = (value >> 8) & 0xFF


def put32(buf, off, value):
    for i in range(4):
        buf[off + i] = (value >> (8 * i)) & 0xFF


def build(v):
    """One vector's 64 bytes, per the documented layout."""
    buf = bytearray(PACKET_SIZE)
    magic = v.get("magic", MAGIC)
    buf[0:2] = magic.encode("ascii")
    buf[2] = v.get("version", 1) & 0xFF
    buf[3] = v.get("flags", 0) & 0xFF
    put16(buf, 4, v.get("seq", 0))
    put16(buf, 6, v.get("length_field", PACKET_SIZE))
    put32(buf, 8, v.get("buttons", 0))
    sticks = v.get("sticks") or {}
    raw = v.get("stick_raw")
    active = 0
    for port, name in enumerate(("left", "right")):
        point = sticks.get(name)
        if point:
            active |= 1 << port
            x, y = point
        elif raw:
            x, y = raw[2 * port], raw[2 * port + 1]
        else:
            x, y = 128, 128
        buf[12 + 2 * port], buf[13 + 2 * port] = x & 0xFF, y & 0xFF
    buf[16] = active
    buf[17] = v.get("front_active", 0) & 0xFF
    buf[18] = v.get("rear_active", 0) & 0xFF
    buf[19] = v.get("display", 0) & 0xFF
    for port, key in ((0, "front"), (1, "rear")):
        base = 20 if port == 0 else 36
        points = v.get(key) or []
        mask = buf[17 + port]
        for slot in range(4):
            if not (mask >> slot) & 1:
                continue
            x, y = points[slot] if slot < len(points) else (0, 0)
            put16(buf, base + slot * 4, x)
            put16(buf, base + slot * 4 + 2, y)
    put32(buf, 52, v.get("host_time_ms", 0))
    reserved = v.get("reserved") or [0] * 8
    buf[56:64] = bytes(reserved)[:8].ljust(8, b"\0")
    return buf


EXPECT_FIELDS = (
    ("buttons", "buttons"),
    ("display", "display"),
    ("neutral", "neutral"),
    ("left_active", "left_active"),
    ("left_x", "left_x"),
    ("left_y", "left_y"),
    ("right_active", "right_active"),
    ("right_x", "right_x"),
    ("right_y", "right_y"),
    ("front_mask", "front_mask"),
    ("rear_mask", "rear_mask"),
    ("front0_x", "front0_x"),
    ("front0_y", "front0_y"),
    ("rear3_x", "rear3_x"),
    ("rear3_y", "rear3_y"),
)


def emit(data, out):
    vectors = data["vectors"]
    names = set()
    lines = [
        "/* Generated from protocol-vectors.json by gen_protocol_vectors.py.",
        " * Do not edit: change the JSON and rebuild. */",
        "static const struct protocol_vector g_vectors[] = {",
    ]
    for v in vectors:
        name = v["name"]
        if name in names:
            raise SystemExit("duplicate vector name: %s" % name)
        names.add(name)
        buf = build(v)
        expect = v.get("expect") or {}
        unknown = set(expect) - {"error"} - {key for key, _ in EXPECT_FIELDS}
        if unknown:
            raise SystemExit("%s: unknown expectation keys %s" % (name, sorted(unknown)))
        size = v.get("size", PACKET_SIZE)
        if not 0 <= size <= PACKET_SIZE:
            raise SystemExit("%s: size %d outside 0..%d" % (name, size, PACKET_SIZE))
        lines.append("\t{")
        lines.append('\t\t.name = "%s",' % name)
        lines.append("\t\t.size = %d," % size)
        lines.append("\t\t.data = {%s}," % ", ".join(str(b) for b in buf))
        fields = [".error = %d" % int(expect.get("error", 0))]
        for c_name, key in EXPECT_FIELDS:
            if key in expect:
                value = expect[key]
                if isinstance(value, bool):
                    value = 1 if value else 0
                fields.append(".%s = %d" % (c_name, int(value)))
            else:
                fields.append(".%s = -1" % c_name)
        lines.append("\t\t.e = { %s }," % ", ".join(fields))
        lines.append("\t},")
    lines.append("};")
    lines.append("static const unsigned int g_vector_count = %d;" % len(vectors))
    lines.append("")
    out.write("\n".join(lines))


def main(argv):
    if len(argv) != 3:
        print(__doc__.strip().splitlines()[-1], file=sys.stderr)
        return 2
    with open(argv[1]) as f:
        data = json.load(f)
    if data.get("packet_size", PACKET_SIZE) != PACKET_SIZE or data.get("version") != 1:
        print("protocol-vectors.json describes a protocol this test does not know", file=sys.stderr)
        return 2
    with open(argv[2], "w") as out:
        emit(data, out)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
