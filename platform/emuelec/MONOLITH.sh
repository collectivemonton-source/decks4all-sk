#!/bin/bash
# MONOLITH on EmuELEC (32-bit ARM). Lives in roms/ports_scripts, the program in roms/ports/monolith.
# It writes in ports/monolith (logs), in /storage/monolith (settings, the Soulseek login, the
# unpacked programs) and one new file of ours in the menu's settings (es_systems_monolith.cfg:
# the MONOLITH tile). None of the console's own files are changed.
[ -f /etc/profile ] && . /etc/profile
HERE="$(cd "$(dirname "$0")" && pwd)"
GAMEDIR="$(cd "$HERE/../ports/monolith" 2>/dev/null && pwd)"
[ -z "$GAMEDIR" ] && GAMEDIR=/storage/roms/ports/monolith
cd "$GAMEDIR" || exit 1
APPDIR=/storage/monolith; mkdir -p "$APPDIR/data" 2>/dev/null || APPDIR="$GAMEDIR"     # the system's own partition: programs may run there
DATA="$APPDIR/data"
mkdir -p "$DATA/sets" music
[ -f registro.txt ] && mv -f registro.txt registro_anterior.txt
exec > "$GAMEDIR/registro.txt" 2>&1
echo "== MONOLITH launcher == $(date)  uptime $(cut -d. -f1 /proc/uptime)s"

# ---- what this console is (written once a run, nothing private: no Wi-Fi, no serial) ----
{
  echo "date $(date)"
  uname -mrs
  echo "device: $(tr '\0' ' ' < /proc/device-tree/model 2>/dev/null) | $(tr '\0' ' ' < /proc/device-tree/compatible 2>/dev/null)"
  echo "EE_DEVICE=$EE_DEVICE"
  grep -v -i serial /proc/cpuinfo
  grep -E 'Mem|Swap|Cma' /proc/meminfo
  cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_available_frequencies /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null
  echo "-- screens"
  for c in /sys/class/drm/card*-*; do [ -e "$c" ] && echo "$c $(cat "$c/status") $(head -1 "$c/modes" 2>/dev/null)"; done
  ls -l /dev/dri /dev/fb* 2>/dev/null; cat /sys/class/graphics/fb*/virtual_size 2>/dev/null
  cat /sys/kernel/debug/dri/0/state 2>/dev/null | grep -E '^crtc|active=|mode:'
  echo "-- libraries"
  ls -l /usr/lib/libSDL2-2* /usr/lib32/libSDL2-2* /lib/ld-linux* /usr/lib/ld-linux* 2>/dev/null
  /lib/libc.so.6 2>/dev/null | head -1
  echo "-- sound"; cat /proc/asound/cards /proc/asound/pcm 2>/dev/null
  echo "-- pad"; cat /proc/bus/input/devices
  echo "-- mounts"; mount | grep -E 'storage|roms|flash|/tmp'; df -h
  echo "-- menu"
  ls -la /storage/.config /storage/.config/emulationstation /storage/.config/emulationstation/themes 2>/dev/null
  grep -E 'ThemeSet|ThemeColor|ThemeSystem' /storage/.config/emulationstation/es_settings.cfg 2>/dev/null
  grep -h -B2 -A12 '<name>ports</name>' /storage/.config/emulationstation/es_systems.cfg /etc/emulationstation/es_systems.cfg 2>/dev/null
  echo "-- memory use"; ps -o pid,rss,args 2>/dev/null | sort -k2 -n -r | head -8
} > diagnostico.txt 2>&1

# ---- a MONOLITH tile in the menu, next to the consoles (seen from the next start of the menu) ----
# es_systems_*.cfg files add to the menu without touching its own list. The way to launch is
# copied from the console's own Ports entry, whatever that is on this firmware.
ESDIR=/storage/.config/emulationstation
TILE="$ESDIR/es_systems_monolith.cfg"
ROMS="$(cd "$GAMEDIR/../.." && pwd)"
if [ -d "$ESDIR" ] && [ ! -f "$TILE" ] && [ ! -f sin_cuadro.txt ] && [ -f "$ROMS/monolith/MONOLITH.sh" ]; then
  for f in "$ESDIR/es_systems.cfg" /usr/config/emulationstation/es_systems.cfg /etc/emulationstation/es_systems.cfg; do
    [ -f "$f" ] || continue
    CMD="$(awk '/<system>/ { p = 0; c = "" } /<name>ports<\/name>/ { p = 1 } /<command>/ { c = $0 } p && c != "" { sub(/^[ \t]*<command>/, "", c); sub(/<\/command>.*/, "", c); print c; exit }' "$f")"
    [ -n "$CMD" ] && break
  done
  if [ -n "$CMD" ]; then
    { echo '<?xml version="1.0"?>'; echo '<systemList>'; echo '  <system>'
      echo '    <name>monolith</name>'; echo '    <fullname>MONOLITH</fullname>'
      echo '    <manufacturer>MNLTH</manufacturer>'; echo '    <release>2026</release>'; echo '    <hardware>console</hardware>'
      echo "    <path>$ROMS/monolith</path>"; echo '    <extension>.sh .SH</extension>'
      echo "    <command>${CMD//%SYSTEM%/ports}</command>"
      echo '    <platform>ports</platform>'; echo '    <theme>monolith</theme>'
      echo '  </system>'; echo '</systemList>'; } > "$TILE" && echo "menu: MONOLITH tile added ($TILE)"
  else echo "menu: no Ports entry to copy, no tile"; fi
fi

# ---- pad: the console's own button map (the menu uses it), turned into SDL's ----
MAPS=""
for f in /storage/.config/emulationstation/es_input.cfg /storage/.emulationstation/es_input.cfg; do
  [ -f "$f" ] || continue
  MAPS="$(awk '
    function attr(s, k,   m) { if (match(s, k "=\"[^\"]*\"")) { m = substr(s, RSTART, RLENGTH); sub(/^[^"]*"/, "", m); sub(/"$/, "", m); return m } return "" }
    /<inputConfig/ { on = (attr($0, "type") == "joystick" && attr($0, "deviceGUID") != ""); if (on) { nm = attr($0, "deviceName"); gsub(/,/, " ", nm); line = attr($0, "deviceGUID") "," nm }; next }
    /<\/inputConfig/ { if (on) print line ",platform:Linux,"; on = 0; next }
    on && /<input / {
      n = attr($0, "name"); t = attr($0, "type"); id = attr($0, "id"); v = attr($0, "value")
      # EmulationStation: a = right, b = bottom, x = top, y = left.  SDL: a = bottom, b = right, x = left, y = top
      k = ""
      if (n == "a") k = "b"; else if (n == "b") k = "a"; else if (n == "x") k = "y"; else if (n == "y") k = "x"
      else if (n == "select") k = "back"; else if (n == "start") k = "start"
      else if (n == "up" || n == "down" || n == "left" || n == "right") k = "dp" n
      else if (n == "leftshoulder" || n == "pageup") k = "leftshoulder"; else if (n == "rightshoulder" || n == "pagedown") k = "rightshoulder"
      else if (n == "lefttrigger" || n == "l2") k = "lefttrigger"; else if (n == "righttrigger" || n == "r2") k = "righttrigger"
      else if (n == "leftthumb" || n == "l3") k = "leftstick"; else if (n == "rightthumb" || n == "r3") k = "rightstick"
      else if (n == "leftanalogleft" || n == "joystick1left") k = "leftx"; else if (n == "leftanalogup" || n == "joystick1up") k = "lefty"
      else if (n == "rightanalogleft" || n == "joystick2left") k = "rightx"; else if (n == "rightanalogup" || n == "joystick2up") k = "righty"
      if (k == "") next
      stick = (k ~ /^(left|right)[xy]$/)
      if (t == "button") { if (!stick) line = line "," k ":b" id }
      else if (t == "hat") line = line "," k ":h" id "." v
      else if (t == "axis") {
        if (stick) line = line "," k ":a" id (v > 0 ? "~" : "")
        else line = line "," k ":" (k ~ /trigger$/ ? "" : (v < 0 ? "-" : "+")) "a" id
      }
    }' "$f")"
  [ -n "$MAPS" ] && break
done
if [ -n "$MAPS" ]; then
  export SDL_GAMECONTROLLERCONFIG="$MAPS${SDL_GAMECONTROLLERCONFIG:+
$SDL_GAMECONTROLLERCONFIG}"
  echo "pad maps from the menu:"; echo "$MAPS"
fi

# ---- the set CONSOLA = everything in music/, by name (rebuilt only when the files change) ----
LIST="$(find "$GAMEDIR/music" -type f \( -iname '*.mp3' -o -iname '*.flac' -o -iname '*.wav' \) ! -name '._*' 2>/dev/null | sort)"
if [ -n "$LIST" ] && [ "$LIST" != "$(cat "$DATA/sets/.consola" 2>/dev/null)" ]; then
  { echo "#EXTM3U"; echo "#PLAYLIST:CONSOLA"
    echo "$LIST" | while IFS= read -r t; do n="${t##*/}"; echo "#EXTINF:-1,${n%.*}"; echo "$t"; done; } > "$DATA/sets/CONSOLA.m3u8"
  echo "$LIST" > "$DATA/sets/.consola"
  [ -f "$DATA/sets/sets.txt" ] || printf 'active\tCONSOLA\nset\tCONSOLA\n' > "$DATA/sets/sets.txt"
fi
echo "music: $(echo "$LIST" | grep -c .) tracks"

# ---- MONOLITH ----
export OD2_CONSOLE=1                      # gamepad mode from the start; START+SELECT 2 s and let go = quit
export OD2_MUSIC="$GAMEDIR/music" OD2_DATA="$DATA" OD2_KITS="$GAMEDIR"
export OD2_FPS=30                         # visuals are drawn by the CPU here
[ -f ajustes.conf ] && { set -a; . ./ajustes.conf; set +a; }   # optional: OD2_FPS=60, OD2_PAD=native, SDL_AUDIODRIVER=alsa ...

# ---- Soulseek: slskd and Python, the official ARM builds, unpacked once in the background ----
SK="$GAMEDIR/soulseek"; SKD="$APPDIR/soulseek"
if [ -f "$SK/sk_bridge.py" ]; then
  mkdir -p "$SKD"; cp -f "$SK/sk_bridge.py" "$SKD/"
  if [ ! -f "$SKD/.listo" ] && [ -f "$SK/python.tar.gz" ] && [ -f "$SK/slskd.zip" ]; then
    ( tar xzf "$SK/python.tar.gz" -C "$SKD" && mkdir -p "$SKD/slskd" && unzip -qo "$SK/slskd.zip" -d "$SKD/slskd" \
        && chmod 755 "$SKD/slskd/slskd" && touch "$SKD/.listo" && echo "soulseek: unpacked" || echo "soulseek: could not unpack" ) &
  fi
fi
export DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 DOTNET_GCConserveMemory=9 DOTNET_BUNDLE_EXTRACT_BASE_DIR="$SKD/.net"

# The games partition may not allow running programs: run a copy from the system's.
BIN="$APPDIR/monolith.bin"
cp -f "$GAMEDIR/monolith.armhf" "$BIN" && chmod 755 "$BIN" || BIN="$GAMEDIR/monolith.armhf"
"$BIN" &
APP=$!
( while kill -0 $APP 2>/dev/null; do
    echo "[mem] MONOLITH $(awk '/^VmRSS/{print int($2/1024)}' /proc/$APP/status 2>/dev/null) MB, free $(awk '/^MemAvailable/{print int($2/1024)}' /proc/meminfo) MB, $(cat /sys/class/thermal/thermal_zone0/temp 2>/dev/null)"
    sleep 15; done ) &
wait $APP
echo "[launcher] exit $?"
# our Soulseek helper goes with it: the games need the memory
pkill -f "$SKD/" 2>/dev/null
cp -f "$DATA/slskd/slskd-run.log" "$GAMEDIR/registro_soulseek.txt" 2>/dev/null
sync
