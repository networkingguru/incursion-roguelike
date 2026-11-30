#!/bin/bash
# gate: live
# Does a tools/headless.sh run write every game message to logs/messages.log?
#
#   tools/check_message_log.sh     exit 0 all pass, 1 a failed assertion,
#                                  2 the scene measured nothing (build first, or no prompt appeared)
#
# Bead inc-5hv9h. TextTerm::AddMessage calls MessageLogWrite (src/MessageLog.cpp), which
# appends "<game turn>\t<text>" to <run>/logs/messages.log while INCURSION_MESSAGE_LOG is
# set (tools/headless.sh sets it). New checks read message text from that file, not from
# screen dumps. This check proves the file:
#   A  the log exists, is not empty, and every line is "<digits>\t<text>";
#   B  a message that a "-- more --" prompt cleared is in the log (read from the screen
#      the run dumped while the prompt showed);
#   C  a message that is in no screen dump of the run is in the log;
#   D  the log of a run with Automatically clear "-- more --" off equals the log of the
#      same run with it on.
#
# facts the check reads, and the control that fixes each (docs/VERIFICATION.md,
# "A check must not depend on the seed"):
# fact: character -- fixture orc-priest-pain-seed1-sneakopts (built from its .char, served by tools/fixture_cache.sh)
# fact: settings -- INCURSION_OPTIONS=tools/fixtures/options-sneak-invis.dat, copied into a scratch directory with byte OPT_AUTOMORE (201) set to 0 and to 1; those two copies are the only difference between the runs
# fact: a frost giant beside the priest -- wizard Monster Summoning, RIGHT ENTER (tools/keys/message-log-play.keys)
# fact: the giant's gear -- INCURSION_SUMMON_NO_GEAR=1
# fact: the giant's attack rolls -- INCURSION_LOF_FORCE_ROLL=1: every blow on the priest misses and prints a roll line plus a miss line
# fact: the priest's attack roll -- INCURSION_LOF_FORCE_ROLL=1 (the same variable)
# fact: damage -- INCURSION_FORCE_DAMAGE_ROLL=1; with every blow a miss none is dealt, and the check never reads one
# fact: how many blows the giant strikes in a turn -- not read as a number; the scene needs one turn whose lines overflow the 4-line message window, and the check exits 2 (measured nothing), never 1, when no "-- more --" prompt shows in 6 turns
# fact: message text the seed decides -- not asserted; B and C compare the log with the run's own screens, and D compares two runs of one scene
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
[ -x ./incursion-headless ] || { echo "INCONCLUSIVE: build with BACKEND=posix ./build_macos.sh"; exit 2; }

KEYS=tools/keys/message-log-play.keys
BASE_OPTS=tools/fixtures/options-sneak-invis.dat
FIXTURE=orc-priest-pain-seed1-sneakopts
for f in "$KEYS" "$BASE_OPTS" "tools/fixtures/chars/$FIXTURE.char"; do
    [ -f "$f" ] || { echo "INCONCLUSIVE: missing $f"; exit 2; }
done

TMP="$(mktemp -d "${TMPDIR:-/tmp}/check-message-log.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT
python3 - "$BASE_OPTS" "$TMP" <<'PY'
import sys
b = bytearray(open(sys.argv[1], 'rb').read())
for name, v in (('off', 0), ('on', 1)):
    b[201] = v   # OPT_AUTOMORE (inc/Defines.h)
    open(sys.argv[2] + '/options-' + name + '.dat', 'wb').write(b)
PY

play() {   # play <off|on> -> prints the run directory
    local out rc
    out="$(unset INCURSION_BIN INCURSION_MESSAGE_LOG
        INCURSION_LOF_FORCE_ROLL=1 INCURSION_FORCE_DAMAGE_ROLL=1 INCURSION_SUMMON_NO_GEAR=1 \
        INCURSION_RUN_DIR="logs/runs/message-log-$$-$1" INCURSION_OPTIONS="$TMP/options-$1.dat" \
        INCURSION_LOAD="$FIXTURE" tools/headless.sh "$KEYS" 1 2>&1)"
    rc=$?
    if [ "$rc" != 0 ]; then
        echo "INCONCLUSIVE: the $1 session exited $rc" >&2
        echo "$out" | tail -15 >&2
        return 1
    fi
    echo "logs/runs/message-log-$$-$1"
}

OFF="$(play off)" || exit 2
ON="$(play on)" || exit 2
echo "off run: $OFF"
echo "on run:  $ON"

python3 - "$OFF" "$ON" <<'PY'
import glob, re, sys
off, on = sys.argv[1], sys.argv[2]
bad = []
def norm(s):
    return re.sub(r'\s+', '', s)

def read_log(run):
    try:
        return open(run + '/logs/messages.log').read()
    except OSError:
        return None

logs = {r: read_log(r) for r in (off, on)}
# A
for r, text in logs.items():
    if not text:
        bad.append('A %s: logs/messages.log is missing or empty' % r)
        continue
    for n, line in enumerate(text.split('\n')[:-1], 1):
        if not re.match(r'^[0-9]+\t', line):
            bad.append('A %s line %d: not "<turn>\\t<text>": %r' % (r, n, line))
if bad:
    print('\n'.join(bad)); sys.exit(1)

screens = {}
for run in (off, on):
    for f in sorted(glob.glob(run + '/logs/screens/*.txt')):
        rows = open(f).read().split('\n')[1:]
        screens[f] = [r[:64] for r in rows]

lines_off = [norm(l.split('\t', 1)[1]) for l in logs[off].split('\n')[:-1]]
# B: screens the run dumped while a prompt showed. The window holds the messages the
# prompt stops on, first one first; roll lines go to another window, so the window need
# not equal a run of log lines. The first message in it MUST be a log line, whole.
prompts = [f for f in screens if f.startswith(off) and any('-- more --' in r for r in screens[f])]
if not prompts:
    print('INCONCLUSIVE: no "-- more --" prompt showed in the off run'); sys.exit(2)
for f in prompts:
    w = norm(''.join(r.replace('-- more --', '') for r in screens[f][:4]))
    first = [l for l in lines_off if len(l) >= 20 and w.startswith(l)]
    if not first:
        bad.append('B %s: the first message the prompt stopped on is not a log line: %r' % (f, w[:80]))
    else:
        print('B ok: %s -> %s' % (f.split('/')[-1], first[0][:60]))
# C: log lines that no screen of the same run shows
seen = norm(''.join(''.join(rows) for f, rows in screens.items() if f.startswith(off)))
gone = [l.split('\t', 1)[1] for l in logs[off].split('\n')[:-1]
        if len(norm(l.split('\t', 1)[1])) >= 20 and norm(l.split('\t', 1)[1]) not in seen]
if not gone:
    bad.append('C: every log line appears on some dumped screen; the scene shows no scrolled-off message')
else:
    print('C ok: %d log lines on no screen, e.g. %r' % (len(gone), gone[0][:60]))
# D
if logs[off] != logs[on]:
    bad.append('D: the log differs between OPT_AUTOMORE off and on')
else:
    print('D ok: %d lines, identical with the option off and on' % logs[off].count('\n'))
print('\n'.join(bad) if bad else 'PASS')
sys.exit(1 if bad else 0)
PY
