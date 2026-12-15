#!/bin/sh
set -eu
# Raw SDL render previews. The resolution labels are the target displays.
folder=build/alpha2-key-previews
mkdir -p "$folder/data" "$folder/music" dist
export OD2_DATA="$folder/data" OD2_MUSIC="$folder/music" OD2_TEST=1 SDL_VIDEODRIVER=dummy OD2_WAIT_ANALYSIS=1 OD2_WAIT_LIBRARY=1 OD2_SECONDS=5
export OD2_LOAD_A="$folder/music/Orla - Night Drive.wav" OD2_LOAD_B="$folder/music/Caldera - Daybreak.wav"
# Two synthetic image fixtures exercise sidecar JPEG and PNG decoding.
ffmpeg -y -loglevel error -f lavfi -i "gradients=s=192x192:c0=0x101250:c1=0xb135de:c2=0x03ccff:x0=0:y0=0:x1=192:y1=192,drawbox=x=43:y=43:w=106:h=106:color=white:t=6,drawbox=x=70:y=70:w=52:h=52:color=0x21156b:t=fill" -frames:v 1 "$folder/music/Orla - Night Drive.png"
ffmpeg -y -loglevel error -f lavfi -i "gradients=s=192x192:c0=0xffda74:c1=0xff391a:c2=0x3a1258:x0=0:y0=0:x1=0:y1=192,drawbox=x=0:y=100:w=192:h=12:color=0x320927:t=fill,drawbox=x=0:y=130:w=192:h=6:color=0x320927:t=fill" -frames:v 1 "$folder/music/Caldera - Daybreak.jpg"
for name in "Orla - Night Drive" "Caldera - Daybreak"; do
    if [ "$name" = "Caldera - Daybreak" ]; then beat=.48; pitch=523; else beat=.46875; pitch=440; fi
    if [ ! -f "$folder/music/$name.wav" ]; then
        ffmpeg -loglevel error -f lavfi -i "aevalsrc=0.8*sin(2*PI*62*t)*exp(-20*mod(t\\,$beat))+0.35*sin(2*PI*$pitch*t)*exp(-8*mod(t\\,.309))+0.13*sin(2*PI*7050*t)*exp(-42*mod(t\\,.119)):d=36" "$folder/music/$name.wav"
    fi
done
for res in 720x720 640x480 480x320 1280x800; do
    for theme in 0 1 2; do
        for mode in 1 2; do
            printf 'single_deck = %d\nwifi_role = 0\n' "$mode" >"$OD2_DATA/settings.conf"
            file="$folder/$res-theme$theme-mode$mode"
            OD2_TEST_GUIDE=1 OD2_RES=$res OD2_LOOK=$theme OD2_PAL=$theme OD2_WAVE=$theme OD2_SCRIPT="0:A.seek=15,0:A.play,2:shot=$file.png" build/decks4all.host > "$file.log" 2>&1
            test -s "$file.png"
        done
    done
done
(cd "$folder"; zip -q -X ../../dist/decks4all-1.3-alpha2-layouts.zip *.png)
