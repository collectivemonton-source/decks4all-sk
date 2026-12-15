#!/bin/sh
# Headless checks for expressive automix, glitch release, and remote tempo.
# Run from the repo root after `make host`.
set -e
root=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
cd "$root"
bin=./build/decks4all.host
test -x "$bin" || { echo "build host first: make host"; exit 1; }

fail() { echo "FAIL: $1"; exit 1; }

echo "== selftest and settings defaults =="
d=$(mktemp -d)
mkdir -p "$d/music" "$d/data"
OD2_TEST=1 OD2_DATA="$d/data" OD2_MUSIC="$d/music" OD2_SECONDS=0.4 \
  SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
  OD2_SCRIPT="0:amselftest,0.1:amcfg" "$bin" >"$d/log" 2>&1
grep -q "amselftest: PASS" "$d/log" || fail "selftest"
grep -q "amcfg: style 0 intensity 70 glitch 0 target 0" "$d/log" || fail "defaults"
rm -rf "$d"

echo "== settings.conf and remote_set.txt =="
d=$(mktemp -d)
mkdir -p "$d/music" "$d/data"
cat >"$d/data/settings.conf" <<'EOF'
automix_style = expressive
automix_intensity = 40
glitch_amount = 15
automix_target_bpm = 128
keep_unknown = 3
EOF
printf '{\n  "keep_me": 1,\n  "fx_cmd": "echo"\n}\n' >"$d/data/remote_state.json"
printf 'xfade 0.25\ntempo A 4\ntempo_nudge B -1\n' >"$d/data/remote_set.txt"
OD2_TEST=1 OD2_DATA="$d/data" OD2_MUSIC="$d/music" OD2_SECONDS=0.8 \
  SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
  OD2_SCRIPT="0.3:amcfg,0.5:amxlog" "$bin" >"$d/log" 2>&1
grep -q "amcfg: style 1 intensity 40 glitch 15 target 128" "$d/log" || fail "settings load"
grep -q "remote tempo: deck A +4.00%" "$d/log" || fail "tempo A"
grep -q "remote tempo: deck B -1.00%" "$d/log" || fail "tempo nudge B"
grep -q "xfade 0.25" "$d/data/remote_set.txt" || fail "unknown remote line was eaten"
python3 - "$d/data/remote_state.json" <<'PY'
import json,sys
d=json.load(open(sys.argv[1]))
assert d["keep_me"]==1 and d["fx_cmd"]=="echo", d
assert "automix_transition" in d and "automix_hot_cues" in d, d
print("remote_state ok", d["automix_transition"])
PY
rm -rf "$d"

echo "== synthetic mixes (classic stays classic, expressive returns to dry) =="
music=$(mktemp -d)
python3 - "$music" <<'PY'
import math, struct, sys, wave, os
def write(path, bpm, dur):
    rate=44100
    n=int(dur*rate)
    beat=60.0/bpm
    buf=bytearray()
    for i in range(n):
        t=i/rate
        bt=t%beat
        hat=math.exp(-bt*90)*(0.15 if bt<0.03 else 0)
        drop=(8<=t<32) or (40<=t<dur-4)
        kick=math.sin(2*math.pi*55*t)*math.exp(-bt*18) if drop and bt<0.2 else 0
        x=max(-1,min(1,hat+0.85*kick))
        s=int(x*28000)
        buf+=struct.pack("<hh", s, s)
    with wave.open(path,"w") as w:
        w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate); w.writeframes(buf)
write(os.path.join(sys.argv[1],"One.wav"), 122, 56)
write(os.path.join(sys.argv[1],"Two.wav"), 125, 56)
PY

run_mix() {
  base=$(mktemp -d)
  mkdir -p "$base/data"
  printf '%s\n' "$1" >"$base/data/settings.conf"
  OD2_TEST=1 OD2_DATA="$base/data" OD2_MUSIC="$music" \
    OD2_LOAD_A="$music/One.wav" OD2_LOAD_B="$music/Two.wav" \
    OD2_WAIT_LIBRARY=1 OD2_WAIT_ANALYSIS=1 OD2_SECONDS=52 \
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    OD2_SCRIPT="$2" "$bin" >"$base/log" 2>&1
  log=$base/log
}

echo "-- classic --"
run_mix 'automix_style = classic
glitch_amount = 90' "0.2:A.play,0.3:xfade=0,0.4:automix=1,40:amxlog"
grep -q "automix style:" "$log" && fail "classic logged an expressive style"
grep -q "automix cues:" "$log" && fail "classic wrote hot cues"
grep -q "automix glitch:" "$log" && fail "classic fired a glitch"
grep -q "starts +0.0 ms" "$log" || fail "classic sync"
grep -q "type 2/1" "$log" || fail "classic fx type"
grep -q "loop 0 fx 0.00/0.00" "$log" || fail "classic not dry"

echo "-- expressive --"
run_mix 'automix_style = expressive
automix_intensity = 80
glitch_amount = 70' "0.1:amtr=5,0.2:A.play,0.3:xfade=0,0.4:automix=1,50:amxlog"
grep -q "automix style: glitch" "$log" || fail "glitch style"
grep -q "automix glitch: stutter" "$log" || fail "stutter did not run"
grep -q "automix cues:" "$log" || fail "hot cues"
grep -q "starts +0.0 ms" "$log" || fail "expressive sync"
grep -q "amx: idle" "$log" || fail "mix did not finish"
grep -q "loop 0 fx 0.00/0.00 type 2/1" "$log" || fail "expressive did not return to dry"
rm -rf "$music"
echo "OK"
