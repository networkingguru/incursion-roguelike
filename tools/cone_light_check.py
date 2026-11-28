#!/usr/bin/env python3
"""Does a bullseye lantern light the 45-degree cone about its carrier's facing? (inc-0hdyu)

Reads the CONE_LIGHT lines src/ConeLightProbe.cpp writes to errors.log. Three
steps, each with one footprint grid (ROW lines) and one terrain grid (TER lines):
  A  the player steps northeast: the facing must be (1,-1).
  B  the player punches a hobgoblin to the west: the facing must point at it.
  C  the player throws a dagger at a hobgoblin 5 east and 3 south: the facing
     must be the 8-way direction nearest the true bearing.
  D  the player casts Magic Missile at a hobgoblin 2 west and 4 north: the same.

The reader computes everything itself, from the probe's own facts and not from
the engine's answers:
  cone     float atan2: a cell is in the cone when its bearing is within 22.5
           degrees of the facing vector (strictly less)
  range    the game's distance metric (inc/Inline.h dist: the larger axis plus
           half the smaller), at most the source's radius
  walls    a cell is DEFINITELY BLOCKED when every one of nine lines from the
           source's center to points within 0.4 of the cell's center crosses a
           wall square strictly between them, DEFINITELY CLEAR when none does,
           and AMBIGUOUS otherwise (a line grazing a wall end); ambiguous cells
           are not asserted
  color    the LK_LANTERN row of KindTable in src/Light.cpp
  bright   every lit cell's footprint weight (the uint8 the engine adds, BRT lines) must match the reader's own model
           within 1 unit, times the LK_LANTERN gain read from KindTable (phase 6 ruling, provisional until playtest):
             beam cell (in the cone) at distance d >= 1: (1 - 0.5*(d/r)^2); the source's own square: 1.0
             side glow (not in the cone, distance <= 2): (k^2/(k^2+d^2) - e)/(1 - e), k = 2, e = that curve at d = 3
             every other cell: unlit
           and every clear beam cell at distance r is at least 120 of 255; a cell at distance 2 directly behind the
           carrier is lit but dimmer than the beam cell at distance 2 ahead
  range    "Light Range" of the bullseye lantern in lib/landed-inc-0hdyu.irh

Failures (each step): a lit cell outside the cone; a lit cell definitely
blocked by a wall; a cell in the cone, in range and definitely clear that is
not lit (the engine's own reach flag is also reported); the source's own
square unlit; a facing that is not the expected one; a source that is not
exactly one at the carrier; a wrong color or radius; a footprint that equals
another step's.  No lines, no step or no DONE line exits 2.

Usage: tools/cone_light_check.py <errors.log> [repo root]   exit 0 pass, 1 fail, 2 inconclusive
       tools/cone_light_check.py --selftest                 planted good and bad footprints
"""
import math
import re
import sys
from pathlib import Path

PROBE_STEPS = ("A", "B", "C", "D")
OFFSETS = (-0.4, 0.0, 0.4)
FAR_FRACTION = 0.5         # the beam is this bright at its far end (inc-0hdyu, provisional)
GLOW_RADIUS = 2            # the side glow's radius (inc-0hdyu)
GLOW_SOFTEN = 2.0          # LIGHT_SOFTEN
BRIGHT_TOL = 1
FAR_MIN = 120              # a clear beam cell at the lantern's full radius is at least this bright
MIN_BLOCKED_IN_CONE = 3    # steps A and B: the walls in their cones must shadow at least this many cells


def dist(dx, dy):
    """inc/Inline.h dist(): the larger axis plus half the smaller, integer division."""
    ax, ay = abs(dx), abs(dy)
    return ax + ay // 2 if ax > ay else ay + ax // 2


def nearest8(dx, dy):
    k = round(math.atan2(dy, dx) / (math.pi / 4))
    return (round(math.cos(k * math.pi / 4)), round(math.sin(k * math.pi / 4)))


def axis_gap_degrees(dx, dy):
    """Degrees between the bearing and the nearest of the eight axes."""
    a = math.degrees(math.atan2(dy, dx)) % 45.0
    return min(a, 45.0 - a)


def in_cone(dx, dy, fx, fy):
    d = abs((math.atan2(dy, dx) - math.atan2(fy, fx) + math.pi) % (2 * math.pi) - math.pi)
    return d < math.pi / 8 - 1e-9


def hits_wall(ter, r, ex, ey, cell):
    """Does the line from (0,0) to (ex,ey) cross a wall square other than the two end squares?"""
    n = int(max(abs(ex), abs(ey)) * 16) + 1
    for i in range(1, n):
        x, y = ex * i / n, ey * i / n
        c = (math.floor(x + 0.5), math.floor(y + 0.5))
        if c == (0, 0) or c == cell:
            continue
        col, row = c[0] + r, c[1] + r
        if 0 <= row < len(ter) and 0 <= col < len(ter[row]) and ter[row][col] == "#":
            return True
    return False


def wall_class(ter, r, dx, dy):
    hits = [hits_wall(ter, r, dx + ox, dy + oy, (dx, dy)) for ox in OFFSETS for oy in OFFSETS]
    if all(hits):
        return "blocked"
    if not any(hits):
        return "clear"
    return "ambiguous"


def expected_bright(d, r, gain, beam=True):
    if beam:
        return (1.0 - FAR_FRACTION * (d / r) ** 2) * gain * 255.0
    k2 = GLOW_SOFTEN ** 2
    edge = k2 / (k2 + (GLOW_RADIUS + 1) ** 2)
    return (k2 / (k2 + d * d) - edge) / (1.0 - edge) * gain * 255.0


def behind_pair(fx, fy):
    """The cell at distance 2 ahead of the carrier and the one at distance 2 directly behind it."""
    ahead = (2 * fx, 2 * fy) if not (fx and fy) else (2 * fx, fy)
    return ahead, (-ahead[0], -ahead[1])


def parse(text):
    start, done, steps, inconclusive = None, False, {}, []
    for line in text.splitlines():
        m = re.search(r"CONE_LIGHT: (.*)$", line)
        if not m:
            continue
        body = m.group(1)
        if "INCONCLUSIVE" in body:
            inconclusive.append(body)
        elif body == "DONE":
            done = True
        elif body.startswith("START "):
            start = tuple(int(v) for v in body[6:].split(","))
        elif body.startswith("STEP "):
            tag, rest = body[5:].split(" ", 1)
            st = {"rows": {}, "ter": {}, "brt": {}}
            for kv in rest.split():
                k, v = kv.split("=")
                st[k] = tuple(int(x) for x in v.split(","))
            steps[tag] = st
        else:
            m2 = re.match(r"(ROW|TER|BRT) (\w) (-?\d+) ?(.*)$", body, re.S)
            if m2 and m2.group(2) in steps:
                key = {"ROW": "rows", "TER": "ter", "BRT": "brt"}[m2.group(1)]
                steps[m2.group(2)][key][int(m2.group(3))] = m2.group(4)
    return start, done, steps, inconclusive


def grids(st):
    r = st["r"][0]
    w = 2 * r + 1
    if sorted(st["rows"]) != list(range(-r, r + 1)) or sorted(st["ter"]) != list(range(-r, r + 1)):
        return None
    return ([st["rows"][dy].ljust(w) for dy in range(-r, r + 1)],
            [st["ter"][dy].ljust(w) for dy in range(-r, r + 1)])


def check_step(tag, st, start, expect_color, expect_base, gain, fails):
    def fail(msg):
        fails.append("step %s: %s" % (tag, msg))

    if st["found"][0] != 1 or st["sources"][0] != 1:
        fail("found=%d sources=%d, want one light source at the carrier" % (st["found"][0], st["sources"][0]))
        return None
    if st["color"] != expect_color:
        fail("source color %s, want the lantern row %s" % (st["color"], expect_color))
    r, base = st["r"][0], st["base"][0]
    if base != expect_base or r < base:
        fail("radius %d from a lantern of range %d, want range %d" % (r, base, expect_base))
    px, py = st["player"]
    fx, fy = st["facingvec"]
    if st["srcvec"] != st["facingvec"]:
        fail("the source's cone vector %s is not the carrier's facing %s" % (st["srcvec"], st["facingvec"]))
    if tag == "A":
        want = (1, -1)
        if (px, py) != (start[0] + 1, start[1] - 1):
            fail("player at %s, want one step northeast of %s" % ((px, py), start))
    else:
        tx, ty = st["target"]
        want = nearest8(tx - px, ty - py)
        if tag in ("C", "D") and axis_gap_degrees(tx - px, ty - py) < 10.0:
            fail("target offset %s lies within 10 degrees of an axis, so it cannot tell nearest from near" % ((tx - px, ty - py),))
    if (fx, fy) != want:
        fail("facing %s, want %s" % ((fx, fy), want))
    g = grids(st)
    if not g:
        fail("footprint or terrain rows missing or short")
        return None
    rows, ter = g
    if sorted(st["brt"]) != list(range(-r, r + 1)) or any(len(v) != 2 * (2 * r + 1) for v in st["brt"].values()):
        fail("brightness (BRT) rows missing or short")
        return None
    brt = [[int(st["brt"][dy][2 * i:2 * i + 2], 16) for i in range(2 * r + 1)] for dy in range(-r, r + 1)]
    nlit = nblocked = 0
    far_lit = 0
    if rows[r][r] != "L":
        fail("the source's own square is not lit")
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            if (dx, dy) == (0, 0):
                continue
            ch = rows[dy + r][dx + r]
            inr = dist(dx, dy) <= r
            if (ch == " ") == inr:
                fail("cell %d,%d: grid says %r but the range test says %s" % (dx, dy, ch, "in" if inr else "out"))
                continue
            if not inr:
                continue
            cone = in_cone(dx, dy, fx, fy)
            wc = wall_class(ter, r, dx, dy)
            glow = (not cone) and dist(dx, dy) <= GLOW_RADIUS
            if ch == "L":
                if not cone and not glow:
                    fail("cell %d,%d is lit but outside the cone about %s and beyond the side glow" % (dx, dy, (fx, fy)))
                if wc == "blocked":
                    fail("cell %d,%d is lit through a wall" % (dx, dy))
                if cone or glow:
                    if cone:
                        nlit += 1
                    want_b = expected_bright(dist(dx, dy), r, gain, beam=cone)
                    if abs(brt[dy + r][dx + r] - want_b) > BRIGHT_TOL:
                        fail("cell %d,%d (distance %d) has brightness %d, want %.1f within %d" % (dx, dy, dist(dx, dy), brt[dy + r][dx + r], want_b, BRIGHT_TOL))
                    if cone and dist(dx, dy) == r and wc == "clear":
                        far_lit += 1
                        if brt[dy + r][dx + r] < FAR_MIN:
                            fail("cell %d,%d at distance %d has brightness %d, want at least %d" % (dx, dy, r, brt[dy + r][dx + r], FAR_MIN))
            elif (cone or glow) and wc == "clear":
                fail("cell %d,%d is in the %s, in range, with a clear line, and is not lit (engine reach flag %r)" % (dx, dy, "cone" if cone else "side glow", ch))
            if cone and wc == "blocked":
                nblocked += 1
    if abs(brt[r][r] - 255.0 * gain) > BRIGHT_TOL:
        fail("the source's own square has brightness %d, want %.1f" % (brt[r][r], 255.0 * gain))
    ahead, behind = behind_pair(fx, fy)
    if wall_class(ter, r, *ahead) == "clear" and wall_class(ter, r, *behind) == "clear":
        ba, bb = brt[ahead[1] + r][ahead[0] + r], brt[behind[1] + r][behind[0] + r]
        if bb <= 0 or rows[behind[1] + r][behind[0] + r] != "L":
            fail("the cell %s at distance 2 behind the carrier is not lit" % (behind,))
        elif bb >= ba:
            fail("the cell %s behind the carrier (brightness %d) is not dimmer than the beam cell %s ahead (%d)" % (behind, bb, ahead, ba))
    st["far_lit"] = far_lit
    if nlit < r:   # a cone with fewer lit cells than its radius proves nothing
        fail("only %d lit cells in the cone, want at least the radius %d" % (nlit, r))
    if tag in ("A", "B") and nblocked < MIN_BLOCKED_IN_CONE:
        fail("only %d cells in the cone are shadowed by a wall, want at least %d" % (nblocked, MIN_BLOCKED_IN_CONE))
    return rows, (fx, fy)


def compare(a, b, results, fails):
    if results[a] and results[b]:
        if results[a][0] == results[b][0]:
            fails.append("footprint did not change between step %s and step %s" % (a, b))
        if results[a][1] == results[b][1]:
            fails.append("facing did not change between step %s and step %s" % (a, b))


def check(text, expect_color, expect_base, gain):
    start, done, steps, inconclusive = parse(text)
    if inconclusive:
        return 2, inconclusive
    if not steps or not done or start is None or any(t not in steps for t in PROBE_STEPS):
        return 2, ["INCONCLUSIVE: no complete CONE_LIGHT probe output (steps %s, done %s, start %s)" % (sorted(steps), done, start)]
    fails, results = [], {}
    for tag in PROBE_STEPS:
        results[tag] = check_step(tag, steps[tag], start, expect_color, expect_base, gain, fails)
    if sum(steps[t].get("far_lit", 0) for t in PROBE_STEPS) == 0:   # the plain fact needs a cell to test
        fails.append("no clear lit beam cell at the full radius in any step")
    for i, a in enumerate(PROBE_STEPS):
        for b in PROBE_STEPS[i + 1:]:
            compare(a, b, results, fails)
    return (1, fails) if fails else (0, ["ok"])


def expected_from_repo(root):
    light = (root / "src" / "Light.cpp").read_text()
    m = re.search(r"/\* LK_LANTERN\s*\*/\s*\{\s*\{\s*(\d+),\s*(\d+),\s*(\d+)\s*\}", light)
    m3 = re.search(r"/\* LK_LANTERN\s*\*/\s*\{\s*\{[^}]*\}\s*,\s*([0-9.]+)f", light)
    irc = (root / "lib" / "landed-inc-0hdyu.irh").read_text()
    m2 = re.search(r'Item "bullseye lantern".*?Light Range:\s*(\d+)', irc, re.S)
    if not m or not m2 or not m3:
        return None
    return tuple(int(m.group(i)) for i in (1, 2, 3)), int(m2.group(1)), float(m3.group(1))


# ---------------------------------------------------------------- selftest

R = 12   # the bullseye lantern's Light Range in lib/landed-inc-0hdyu.irh
SELF_COLOR = (255, 214, 150)
SELF_GAIN = 1.0


def self_terrain():
    """A (2R+1) square of floor with a wall column at dx=4 (dy -4..-2) and one at dx=-6 (dy -2..2)."""
    ter = [["."] * (2 * R + 1) for _ in range(2 * R + 1)]
    for dy in range(-4, -1):
        ter[dy + R][4 + R] = "#"
    for dy in range(-2, 3):
        ter[dy + R][-6 + R] = "#"
    return ter


def self_grid(ter, fx, fy):
    rows = []
    for dy in range(-R, R + 1):
        row = ""
        for dx in range(-R, R + 1):
            if (dx, dy) == (0, 0):
                row += "L"
            elif dist(dx, dy) > R:
                row += " "
            elif (in_cone(dx, dy, fx, fy) or dist(dx, dy) <= GLOW_RADIUS) and wall_class(ter, R, dx, dy) != "blocked":
                row += "L"
            else:
                row += "." if wall_class(ter, R, dx, dy) != "blocked" else "x"
        rows.append(row)
    return rows


def self_brt(rows, fx, fy):
    out = []
    for dy, row in zip(range(-R, R + 1), rows):
        out.append("".join("%02x" % (max(0, int(round(expected_bright(dist(dx, dy), R, SELF_GAIN, beam=in_cone(dx, dy, fx, fy) or (dx, dy) == (0, 0))))) if ch == "L" else 0)
                           for dx, ch in zip(range(-R, R + 1), row)))
    return out


def self_log(mod=None):
    """A planted log. mod(tag, fields, rows, ter) may break one step."""
    ter = self_terrain()
    plan = [("A", (1, 0), (1, -1), (-1, -1)), ("B", (1, 0), (-1, 0), (0, 0)), ("C", (1, 0), (1, 1), (6, 4)), ("D", (1, 0), (-1, -1), (-2, -4))]
    lines = ["CONE_LIGHT: START 20,17"]
    for tag, _, face, tgt in plan:
        fields = {"player": "21,16", "facing": "0", "facingvec": "%d,%d" % face,
                  "target": "%d,%d" % ((21 + tgt[0], 16 + tgt[1]) if tag != "A" else (-1, -1)),
                  "found": "1", "sources": "1", "r": str(R), "base": str(R), "color": "%d,%d,%d" % SELF_COLOR,
                  "srcvec": "%d,%d" % face}
        if tag == "B":
            fields["target"] = "20,16"
        if tag == "C":
            fields["target"] = "26,19"
        if tag == "D":
            fields["target"] = "19,12"
        rows = self_grid(ter, *face)
        t = ["".join(r) for r in ter]
        if mod:
            mod(tag, fields, rows, t)
        b = self_brt(rows, *face) if not hasattr(mod, "brt") else mod.brt(tag, self_brt(rows, *face))
        lines.append("CONE_LIGHT: STEP %s %s" % (tag, " ".join("%s=%s" % kv for kv in fields.items())))
        for i, dy in enumerate(range(-R, R + 1)):
            lines.append("CONE_LIGHT: BRT %s %d %s" % (tag, dy, b[i]))
            lines.append("CONE_LIGHT: ROW %s %d %s" % (tag, dy, rows[i]))
            lines.append("CONE_LIGHT: TER %s %d %s" % (tag, dy, t[i]))
    lines.append("CONE_LIGHT: DONE")
    return "\n".join(lines)


def selftest():
    def run(mod, want, why):
        status, msgs = check(self_log(mod), SELF_COLOR, R, SELF_GAIN)
        ok = status == want and (want == 0 or any(why in m for m in msgs))
        print("%-4s %-52s -> %d %s" % ("ok" if ok else "BAD", why or "good footprints pass", status, "" if ok else msgs[:3]))
        return ok

    def setrow(tag, dx, dy, ch):
        def f(t, fields, rows, ter):
            if t == tag:
                r = list(rows[dy + R]); r[dx + R] = ch; rows[dy + R] = "".join(r)
        return f

    def setfield(tag, k, v):
        def f(t, fields, rows, ter):
            if t == tag:
                fields[k] = v
        return f

    def setbrt(tag, dx, dy, val):
        # rewrites one cell's BRT byte; the plain-k curve (a cone that is not 8 times as intense) is the other case below
        def f(t, fields, rows, ter):
            pass
        def brt(t, b):
            if t == tag:
                row = b[dy + R]
                b[dy + R] = row[:2 * (dx + R)] + "%02x" % val + row[2 * (dx + R) + 2:]
            return b
        f.brt = brt
        return f

    def plain_k(tag_unused=None):
        # the phase-5 curve this phase replaced: k = 2*sqrt(8) inverse square, 8x intensity
        def f(t, fields, rows, ter):
            pass
        def brt(t, b):
            out = []
            for dy, row in zip(range(-R, R + 1), rows_for[t]):
                out.append("".join("%02x" % (int(round(255 * (32.0 / (32.0 + dist(dx, dy) ** 2) - 32.0 / (32.0 + (R + 1) ** 2)) / (1 - 32.0 / (32.0 + (R + 1) ** 2)))) if ch == "L" else 0)
                                   for dx, ch in zip(range(-R, R + 1), row)))
            return out
        f.brt = brt
        return f

    def both(f1, f2):
        return lambda *a: (f1(*a), f2(*a))

    def no_glow(t, fields, rows, ter):
        # a lantern with no side glow: the non-beam cells within 2 stay dark, the whole beam stays as it is
        fx, fy = (int(v) for v in fields["facingvec"].split(","))
        for dy in range(-GLOW_RADIUS, GLOW_RADIUS + 1):
            for dx in range(-GLOW_RADIUS, GLOW_RADIUS + 1):
                if (dx, dy) != (0, 0) and dist(dx, dy) <= GLOW_RADIUS and not in_cone(dx, dy, fx, fy):
                    r = list(rows[dy + R]); r[dx + R] = "."; rows[dy + R] = "".join(r)

    def dead(t, fields, rows, ter):
        if t == "B":
            fields["sources"] = "2"

    def swap_b_for_a(t, fields, rows, ter):
        if t == "B":
            fields["facingvec"] = fields["srcvec"] = "1,-1"
            rows[:] = self_grid(self_terrain(), 1, -1)

    # the planted rows of each step, for plain_k: the same grids the good log uses
    rows_for = {}
    for tag, face in (("A", (1, -1)), ("B", (-1, 0)), ("C", (1, 1)), ("D", (-1, -1))):
        rows_for[tag] = self_grid(self_terrain(), *face)

    cases = [
        (None, 0, ""),
        (setbrt("A", 3, -3, 10), 1, "has brightness 10"),
        (plain_k(), 1, "has brightness"),
        (no_glow, 1, "in the side glow, in range, with a clear line, and is not lit"),
        (setrow("A", 3, -5, "."), 1, "in the cone, in range, with a clear line, and is not lit"),
        (setrow("A", -4, 2, "L"), 1, "lit but outside the cone"),
        (setrow("A", 8, -5, "L"), 1, "lit through a wall"),
        (setrow("B", 0, 0, "."), 1, "own square is not lit"),
        (setrow("C", 5, 0, "L"), 1, "lit but outside the cone"),
        (setfield("A", "color", "255,147,41"), 1, "source color"),
        (setfield("B", "facingvec", "0,-1"), 1, "facing (0, -1), want (-1, 0)"),
        (setfield("C", "facingvec", "1,0"), 1, "facing (1, 0), want (1, 1)"),
        (setfield("D", "facingvec", "1,-1"), 1, "facing (1, -1), want (-1, -1)"),
        (setfield("A", "base", "5"), 1, "radius"),
        (dead, 1, "want one light source"),
        (swap_b_for_a, 1, "did not change"),
    ]
    ok = all([run(*c) for c in cases])
    st, _ = check("", SELF_COLOR, R, SELF_GAIN)
    ok2 = st == 2
    print("%-4s %-52s -> %d" % ("ok" if ok2 else "BAD", "an empty log is inconclusive", st))
    st, _ = check(self_log().replace("CONE_LIGHT: DONE", ""), SELF_COLOR, R, SELF_GAIN)
    ok3 = st == 2
    print("%-4s %-52s -> %d" % ("ok" if ok3 else "BAD", "a log with no DONE line is inconclusive", st))
    # a grid with no wall shadow cannot show that walls stop the light
    bare = self_log().replace("#", ".")
    st, msgs = check(bare, SELF_COLOR, R, SELF_GAIN)
    ok4 = st == 1 and any("shadowed by a wall" in m for m in msgs)
    print("%-4s %-52s -> %d" % ("ok" if ok4 else "BAD", "no walls in the room fails", st))
    return 0 if (ok and ok2 and ok3 and ok4) else 1


def main(argv):
    if len(argv) >= 2 and argv[1] == "--selftest":
        return selftest()
    if len(argv) < 2:
        print(__doc__)
        return 2
    root = Path(argv[2]) if len(argv) > 2 else Path(__file__).resolve().parent.parent
    exp = expected_from_repo(root)
    if not exp:
        print("INCONCLUSIVE: cannot read the LK_LANTERN color or the bullseye lantern range from %s" % root)
        return 2
    text = Path(argv[1]).read_text(errors="replace")
    status, msgs = check(text, exp[0], exp[1], exp[2])
    if status != 0:
        for m in msgs[:40]:
            print(("FAIL: " if status == 1 else "") + m)
    else:
        print("PASS: the bullseye lantern lights the 45-degree cone about its facing after a step, a punch, a throw and a spell")
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv))
