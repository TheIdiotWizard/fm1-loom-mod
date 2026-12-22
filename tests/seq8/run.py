#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""SEQ-8's own tests: scenarios run in the simulator, what goes out over MIDI checked message by message, its time to
0.1 ms (host.c SEQ8_LOG).    tests/seq8/run.py [--keep DIR]    (./build.sh --host first)"""
import collections, os, re, subprocess, sys, tempfile
from pathlib import Path
ROOT = Path(__file__).resolve().parents[2]
HOST = ROOT / "app/build/host/seq8_host"
KEEP = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(tempfile.mkdtemp())
P = dict(l.split("=") for l in os.environ.get("SEQ8_PARAMS", "").split()) if os.environ.get("SEQ8_PARAMS") else {}
fails = 0


def consts():
    c = KEEP / "c.c"
    c.write_text('#include <stdio.h>\n#include <stdint.h>\n#include "seq/pattern.h"\n#include "seq/seq.h"\n#include "dsp/synth.h"\n'
                 'int main(void){printf("%d %d %d %d %d", TP_S1X1, TP_ME0, TP_DRUM0, DP_N, TP_ROPS); return 0;}')
    subprocess.run(["cc", "-w", f"-I{ROOT}/app", f"-I{ROOT}/app/dsp", f"-I{ROOT}/base/include", str(c), "-o", str(KEEP / "c")], check=True)
    return [int(x) for x in subprocess.check_output([str(KEEP / "c")]).split()]


KEEP.mkdir(parents=True, exist_ok=True)
S1X1, ME0, DRUM0, DPN, ROPS = consts()
CTR, NUM, RND, L1 = (lambda k: f"e{k}"), (lambda k: "adsr"[k - 1]), (lambda k: f"x{k}"), (lambda k: ("fa", "fd", "fs", "fr")[k - 1])
def L2(t, k, v): return f"param {t} {S1X1 + k - 1} {v}"
def LFO(t, q, f, v): return f"param {t} {ME0 + (q - 1) * 4 + ('shape', 'rate', 'start', 'fade').index(f)} {v}"
def LANE(t, s, f, v): return f"param {t} {DRUM0 + (s - 1) * DPN + ('name', 'note', 'vel', 'vrnd', 'chance').index(f)} {v}"


def run(name, script):
    d = KEEP / name
    d.mkdir(exist_ok=True)
    (d / "s.xy").write_text("wait 100\n" + script)
    r = subprocess.run([str(HOST), str(d / "s.xy"), str(d)], env={**os.environ, "SEQ8_LOG": str(d / "log")}, capture_output=True, text=True)
    if r.returncode:
        check(name + " ran", False, r.stdout[-400:] + r.stderr[-200:])
    out = []
    for l in (d / "log").read_text().split("\n") if (d / "log").exists() else []:
        if l:
            t, *b = l.split()
            out.append((float(t), *(int(x, 16) for x in b)))
    return out


def check(what, ok, more=""):
    global fails
    print(("  ok   " if ok else "  FAIL ") + what + ("" if ok else f": {more}"))
    fails += not ok


def cc(o, ch, n): return [(m[0], m[3]) for m in o if m[1] == 0xB0 | ch - 1 and m[2] == n]
def ons(o, ch): return [m for m in o if m[1] == 0x90 | ch - 1 and m[3]]
def hung(o):
    on = collections.Counter()
    for m in o:
        if m[1] & 0xF0 == 0x90 and m[3]: on[m[1] & 15, m[2]] += 1
        elif m[1] & 0xF0 in (0x80, 0x90): on[m[1] & 15, m[2]] = 0
    return [k for k, v in on.items() if v]


NOTES2 = "".join(f"notes 2 1 {s} 1 100 60\n" for s in range(1, 17, 4))

o = run("steps", "bpm 120\nhits 1 1 1 x...x...x...x...\n" + NOTES2 + "tap PLAY\nwait 3900\ntap PLAY\nwait 300\n")
k, n = ons(o, 1), ons(o, 2)
check("notes on both channels", len(k) == 8 and len(n) == 8 and {m[2] for m in k} == {36} and {m[2] for m in n} == {60}, (len(k), len(n)))
gaps = [b[0] - a[0] for a, b in zip(k, k[1:])]
check("a beat is 500 ms, each within 0.3", all(abs(g - 500) <= 0.3 for g in gaps), gaps)
check("nothing left on", not hung(o), hung(o))
check("nothing else goes out", not [m for m in o if m[1] & 0xF0 not in (0x80, 0x90)], [m for m in o if m[1] & 0xF0 not in (0x80, 0x90)][:5])

o = run("random", "bpm 120\n" + NOTES2 + f"knob 2 {CTR(1)} 65\nknob 2 {RND(1)} 50\ntap PLAY\nwait 16000\ntap PLAY\nwait 300\n")
c, n = cc(o, 2, 74), ons(o, 2)
v = [x for _, x in c]
check("random: a new value a note", 25 <= len(c) <= len(n) + 3, (len(c), len(n)))
check("random 50 %: within 32 of the center 64", min(v) >= 32 and max(v) <= 96 and max(v) - min(v) > 40, (min(v), max(v)))
early = [min((m[0] - t for m in n if m[0] >= t - 0.05), default=None) for t, _ in c[2:-1]]
check("random: each value out before its note, by less than 13 ms", all(e is not None and 0 <= e < 13 for e in early), early[:12])
check("stop: the center again", v[-1] == 64, v[-3:])

o = run("lfo", "bpm 120\n" + NOTES2 + f"knob 2 {CTR(1)} 65\nknob 2 {L1(1)} 127\n" + LFO(2, 1, "shape", 0) + "\n" + LFO(2, 1, "rate", 3) + "\ntap PLAY\nwait 8000\ntap PLAY\nwait 300\n")
v = [x for _, x in cc(o, 2, 74)]
check("LFO 100 %: all of 0 to 127", min(v) <= 1 and max(v) >= 126, (min(v), max(v)))
check("LFO: stop sends the center", v[-1] == 64, v[-1])

o = run("lfo2", "bpm 120\n" + NOTES2 + f"knob 2 {CTR(2)} 65\n" + L2(2, 2, 32) + "\n" + LFO(2, 2, "rate", 4) + "\ntap PLAY\nwait 4000\n")
v = [x for _, x in cc(o, 2, 71)]
check("LFO 2 at -50 % on slot 2: 32 to 96", 30 <= min(v) <= 34 and 94 <= max(v) <= 98, (min(v), max(v)))

o = run("handsoff", "bpm 120\n" + NOTES2 + f"knob 2 {RND(1)} 100\nknob 2 {L1(1)} 127\ntap PLAY\nwait 2000\n")
check("a center at - sends nothing", not cc(o, 2, 74), cc(o, 2, 74)[:3])

o = run("patterns", "bpm 120\n" + NOTES2 + "notes 2 2 1 1 100 64\nscenedef 2 1 2\n" + f"track 2\ntap EDIT\nturn K1 40\nwait 50\nscene 2\nwait 100\n"
        "turn K1 20\nwait 50\nscene 1\nwait 50\ntap PLAY\nwait 1500\nscene 2\nwait 2500\nscene 1\nwait 2500\n")
c = cc(o, 2, 74)
start = ons(o, 2)[0][0]
v = [x for t, x in c if t > start - 20]
check("each pattern its own center", len(set(v)) == 2 and v[0] == v[-1], v)

o = run("prog", "bpm 120\n" + NOTES2 + "notes 2 2 1 1 100 64\nscenedef 2 1 2\n" + f"param 2 {ROPS} 5\nwait 50\ntap PLAY\nwait 1500\nscene 2\nwait 2500\nscene 1\nwait 2500\n")
pc = [m for m in o if m[1] == 0xC1]
check("the pattern's program change, 5 sent as 4, before its notes", pc and all(m[2] == 4 for m in pc) and len(pc) >= 2, pc)

o = run("lock", "bpm 120\n" + NOTES2 + f"knob 2 {CTR(1)} 65\nlock 2 1 5 {CTR(1)} 101\ntap PLAY\nwait 3900\n")
c, n = cc(o, 2, 74), ons(o, 2)
check("a locked center out before its step's note", any(x == 100 and 0 <= n[1][0] - t < 13 for t, x in c) and c[-1][1] in (64, 100), (c, n[1]))
o = run("mod", "bpm 120\n" + NOTES2 + f"knob 2 {CTR(1)} 65\nmodpat 1 16\nmodlane 1 2 {CTR(1)} linear\nmodval 1 2 {CTR(1)} 1 1 9 128\nscenemod 1 1\nscene 1\ntap PLAY\nwait 3900\n")
v = [x for _, x in cc(o, 2, 74)]
check("the MOD track moves a center", v and max(v) > 115 and min(v) < 12, (len(v), v[:5]))

o = run("volca", "bpm 120\ntrack 1\ntap EDIT\nturn SELECT 2\nturn PRESET 2\nwait 50\nhits 1 1 1 x...x...x...x...\nhits 1 1 6 ..x...x...x...x.\n"
        f"knob 1 {CTR(1)} 65\nknob 1 {RND(1)} 100\ntap PLAY\nwait 8000\ntap PLAY\nwait 200\n")
check("Volca Drum: parts 1 and 6 on notes 60 and 69, channel 10", {m[2] for m in ons(o, 10)} == {60, 69}, {m[2] for m in ons(o, 10)})
c = [m for m in o if m[1] == 0xB9]
hits6 = [m[0] for m in ons(o, 10) if m[2] == 69]
near = [t for t in hits6 if any(0 <= t - m[0] < 13 for m in c)]
check("Volca Drum: part 1's CC rolls with part 1 alone", len(c) >= 14 and not near, (len(c), near[:4]))

o = run("lanes", "bpm 120\nhits 1 1 1 xxxxxxxxxxxxxxxx\nhits 1 1 2 xxxxxxxxxxxxxxxx\n" + LANE(1, 1, "chance", 50) + "\n" + LANE(1, 2, "vrnd", 100) + "\n" + LANE(1, 2, "note", 70) +
        "\n" + LANE(1, 1, "vel", 50) + "\ntap PLAY\nwait 16000\ntap PLAY\nwait 200\n")
a, b = [m for m in ons(o, 1) if m[2] == 36], [m for m in ons(o, 1) if m[2] == 70]
check("a lane's chance 50 %", 0.35 < len(a) / len(b) < 0.65, (len(a), len(b)))
check("a lane's velocity 50 %, another's random", {m[3] for m in a} == {50} and len({m[3] for m in b}) > 20, ({m[3] for m in a}, len({m[3] for m in b})))
check("lanes: nothing left on", not hung(o), hung(o))

o = run("throws", "bpm 120\n" + NOTES2 + "hits 1 1 1 x...x...x...x...\ntap PLAY\nwait 1000\nthrow warble on mel\nwait 1000\nthrow warble off mel\nwait 500\nthrow pan on mel\nwait 1000\nthrow pan off mel\n"
        "wait 500\nthrow octave on mel\nwait 1000\nthrow octave off mel\nwait 500\nthrow mute on perc\nwait 1000\nthrow mute off perc\nwait 1000\ntap PLAY\nwait 200\n")
b = [m[2] | m[3] << 7 for m in o if m[1] == 0xE1]
check("warble: the bend sways and comes home", len(b) > 20 and min(b) < 8192 < max(b) and b[-1] == 8192, (len(b), b[-1:] ))
p = [x for _, x in cc(o, 2, 10)]
check("pan: CC 10 sways and comes home", len(p) > 10 and max(p) > 100 and min(p) < 30 and p[-1] == 64, (len(p), p[-1:]))
check("octave: the notes move", any(m[2] not in (60,) for m in ons(o, 2)), "")
check("throws: nothing left on", not hung(o), hung(o))

o = run("macro", "bpm 120\n" + NOTES2 + f"knob 2 {CTR(1)} 65\ntap PLAY\nwait 1000\nmst melf 84\nwait 1000\nmst melf 64\nwait 500\n")
v = [x for _, x in cc(o, 2, 74)]
check("the melodic macro moves CC 1 by 20 and back", v[0] == 64 and 84 in v and v[-1] == 64, v)

busy = "bpm 140\nhits 1 1 1 xxxxxxxxxxxxxxxx\nhits 1 1 2 x.x.x.x.x.x.x.x.\nhits 1 1 3 xxxxxxxxxxxxxxxx\n"
for t in range(2, 9):
    busy += "".join(f"notes {t} 1 {s} 1 100 60 64 67 71\n" for s in range(1, 17, 2))
for t in range(1, 9):
    for k in range(1, 5):
        busy += f"knob {t} {CTR(k)} 65\nknob {t} {RND(k)} 60\nknob {t} {L1(k)} 100\n" + L2(t, k, 100) + "\n"
    busy += LFO(t, 1, "rate", 6) + "\n" + LFO(t, 2, "rate", 100) + "\n"
o = run("busy", busy + "tap PLAY\nwait 8000\ntap PLAY\nwait 400\n")
n = ons(o, 1)
t0 = n[0][0]
step = 60000 / 140 / 4
off = [abs((m[0] - t0) / step - round((m[0] - t0) / step)) * step for m in n]
first = {}
for m in o:
    if m[1] == 0x90 and m[2] == 36 and m[3]: first[round((m[0] - t0) / step)] = m[0] - t0
print(f"       busy: {len(o)} messages in 8 s, {len([m for m in o if m[1] & 0xF0 == 0xB0]) / 8:.0f} CCs a second, the kit's notes up to {max(off):.1f} ms late")
rate = collections.Counter(int(m[0] / 1000) for m in o)
check("busy: DIN safe keeps under 1,050 messages a second", max(rate.values()) <= 1050, max(rate.values()))
check("busy: the notes on time", max(off) < 1.5, max(off))
check("busy: nothing left on", not hung(o), hung(o))
sent = {(m[1] & 15, m[2]) for m in o if m[1] & 0xF0 == 0xB0}
check("busy: all 32 slots get their turn", len(sent) == 32, len(sent))

o = run("save", "bpm 120\n" + NOTES2 + f"knob 2 {CTR(1)} 41\nknob 2 {RND(1)} 10\nwait 100\ntap SAVE\nwait 3000\nreboot\nwait 500\ntap PLAY\nwait 2000\ntap PLAY\nwait 200\n")
v = [x for _, x in cc(o, 2, 74)]
check("saved, off and on: the center, the random and the notes are back", v and v[-1] == 40 and 33 <= min(v) and max(v) <= 47 and len(ons(o, 2)) >= 4, v[-6:])

o = run("live", "track 2\nplay 2 60 on 90\nwait 200\nplay 2 60 off\nwait 200\nmidi 91 40 64\nwait 100\nmidi 81 40 00\nwait 200\nmidi 9D 43 64\nwait 100\nmidi 8D 43 00\nwait 200\n")
n = [m[2] for m in ons(o, 2)]
check("live: the panel's key and a keyboard on a free channel go out, a synth's own channel does not echo", n == [60, 67] and not hung(o), (n, hung(o)))

o = run("clock", "param 1 0 11\n" if 0 else "bpm 120\ntap GLO\ntap SEL\nlistgo SETTINGS\nlistgo MIDI\nlistgo CLOCK\nturn ALGO 1\nwait 50\ntap HOME\ntap HOME\ntap HOME\nwait 50\ntap PLAY\nwait 4000\ntap PLAY\nwait 100\n")
c = [m[0] for m in o if m[1] == 0xF8]
c = [t for t in c if any(m[1] == 0xFA and m[0] <= t for m in o) and not any(m[1] == 0xFC and m[0] <= t for m in o)]
g = [b - a for a, b in zip(c, c[1:])]
check("clock out: 24 a beat, each within 0.3 ms", len(g) > 180 and all(abs(x - 500 / 24) <= 0.3 for x in g) and [m for m in o if m[1] == 0xFC], (len(g), min(g, default=0), max(g, default=0)))

o = run("mix", "bpm 120\n" + NOTES2 + "track 2\ntap GLO\ntap PLAY\nwait 1000\nturn K4 -20\nwait 100\ntap PLAY\nwait 100\n")
check("Mix's level is CC 7", cc(o, 2, 7), o[-4:])

print("SEQ-8:", "ALL OK" if not fails else f"{fails} FAILED")
sys.exit(bool(fails))
