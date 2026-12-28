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
if [ "$1" = "--fuera" ]; then exec >> "$GAMEDIR/registro.txt" 2>&1
else [ -f registro.txt ] && mv -f registro.txt registro_anterior.txt; exec > "$GAMEDIR/registro.txt" 2>&1; fi
echo "== MONOLITH launcher == $(date)  uptime $(cut -d. -f1 /proc/uptime)s"

# ---- what this console is (written once a run, nothing private: no Wi-Fi, no serial) ----
[ "$1" = "--fuera" ] || {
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
  echo "-- network"; for n in /sys/class/net/*; do echo "${n##*/} $(cat "$n/operstate" 2>/dev/null)"; done; ip -4 -o addr 2>/dev/null | awk '{ sub(/\.[0-9]+\/.*/, ".x", $4); print $2, $4 }'   # for the ROOM: same network as the host?
  echo "-- mounts"; mount | grep -E 'storage|roms|flash|/tmp'; df -h
  echo "-- menu"
  ls -la /storage/.config /storage/.config/emulationstation /storage/.config/emulationstation/themes 2>/dev/null
  grep -E 'ThemeSet|ThemeColor|ThemeSystem' /storage/.config/emulationstation/es_settings.cfg 2>/dev/null
  grep -h -B2 -A12 '<name>ports</name>' /storage/.config/emulationstation/es_systems.cfg /etc/emulationstation/es_systems.cfg 2>/dev/null
  echo "-- memory use"; ps -o pid,rss,args 2>/dev/null | sort -k2 -n -r | head -8
  echo "-- who has the screen"; cat /sys/kernel/debug/dri/0/clients; ps -o pid,args 2>/dev/null | grep -E "emulationstation|mpv|MONOLITH" | grep -v grep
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

# ---- pad ----
# /etc/profile points SDL at the console's own gamecontrollerdb.txt, which knows its pad and names the
# buttons by their labels: A on screen = the button marked A.
grep -i "gamepad," "$SDL_GAMECONTROLLERCONFIG_FILE" 2>/dev/null | head -2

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
export OD2_ASYNC=1                        # ... on their own threads, the decks never wait for them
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
export SDL_RENDER_DRIVER=opengles2 SDL_AUDIODRIVER="${SDL_AUDIODRIVER:-alsa}"          # what the console's own launcher uses

# Only one program can own the screen (the DRM master). The menu may still have it when we start: SDL
# then says "No available video device". Wait for it to let go.
owner() { awk '$4 == "y" { print $1 " (" $2 ")" }' /sys/kernel/debug/dri/0/clients 2>/dev/null | head -1; }
[ "$1" != "--fuera" ] && [ -f "$APPDIR/.sin_menu" ] && WAIT=0 || WAIT=12
i=0; while [ -n "$(owner)" ] && [ $i -lt $WAIT ]; do [ $i = 0 ] && echo "screen: busy with $(owner)"; sleep 0.5; i=$((i + 1)); done
echo "screen: ${i} half seconds of waiting, owner now: $(owner)"

run() {
  env $1 "$BIN" & APP=$!
  ( while kill -0 $APP 2>/dev/null; do
      echo "[mem] MONOLITH $(awk '/^VmRSS/{print int($2/1024)}' /proc/$APP/status 2>/dev/null) MB, free $(awk '/^MemAvailable/{print int($2/1024)}' /proc/meminfo) MB, $(cat /sys/class/thermal/thermal_zone0/temp 2>/dev/null)"
      sleep 15; done ) &
  wait $APP; CODE=$?; echo "[launcher] exit $CODE"
}
outside() {
  systemctl reset-failed monolith.service 2>/dev/null
  systemd-run --unit=monolith -p KillMode=control-group -p ExecStartPre="/usr/bin/systemctl stop emustation" \
    -p ExecStopPost="/usr/bin/systemctl start emustation" /usr/bin/bash "$HERE/$(basename "$0")" --fuera
}
# Exit code 3 = SDL found no screen (its log says why). Then the other ways to ask for it, the one that
# worked last time first. Mali ahead of everything: this SDL loads it late, the console's programs do not.
MALI="LD_PRELOAD=/usr/lib/libmali.so"; FREE="SDL_KMSDRM_REQUIRE_DRM_MASTER=0"
WAYS="$(cat "$APPDIR/.pantalla" 2>/dev/null)||$MALI|"
if [ "$1" = "--fuera" ]; then WAYS="$WAYS$FREE|$MALI $FREE|"       # not with the menu there: it would draw on nothing
elif [ -f "$APPDIR/.sin_menu" ]; then echo "screen: straight to no menu, as last time"; outside && exit 0; fi
TRIED="|"; OK=0
while [ -n "$WAYS" ] && [ $OK = 0 ]; do
  way="${WAYS%%|*}"; WAYS="${WAYS#*|}"
  [[ "$TRIED" == *"|$way.|"* ]] && continue
  TRIED="$TRIED$way.|"; echo "== screen, way: ${way:-plain}"
  T0=$(cut -d. -f1 /proc/uptime); run "$way"
  if [ $CODE -eq 0 ] || [ $(( $(cut -d. -f1 /proc/uptime) - T0 )) -ge 10 ]; then
    OK=1; echo "$way" > "$APPDIR/.pantalla"; [ "$1" = "--fuera" ] && touch "$APPDIR/.sin_menu"
  fi
done
# The menu keeps the screen: do as the console's own tools do, stop the menu, run, start it again.
# systemd starts the menu again however this ends.
if [ $OK = 0 ] && [ "$1" != "--fuera" ]; then
  echo "screen: again, with the menu stopped (owner: $(owner))"; outside && exit 0
fi
# our Soulseek helper goes with it: the games need the memory
pkill -f "$SKD/" 2>/dev/null
cp -f "$DATA/slskd/slskd-run.log" "$GAMEDIR/registro_soulseek.txt" 2>/dev/null
sync
