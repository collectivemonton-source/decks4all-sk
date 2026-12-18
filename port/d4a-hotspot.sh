#!/bin/bash
# d4a-hotspot.sh — WiFi hotspot for direct device-to-device multiplayer.
# Run on ONE device (the host). The other connects to its WiFi normally.
# decks4all discovery broadcasts work automatically on the hotspot subnet.
#
# Usage:
#   d4a-hotspot.sh start   — create the hotspot
#   d4a-hotspot.sh stop    — tear it down and restore normal WiFi
#   d4a-hotspot.sh status  — show whether it is running
#
# Customise with environment variables or pad.conf:
#   D4A_HOTSPOT_SSID   (default: Decks4All)
#   D4A_HOTSPOT_PASS   (default: djset2026)

SSID="${D4A_HOTSPOT_SSID:-Decks4All}"
PASS="${D4A_HOTSPOT_PASS:-djset2026}"

die() { echo "ERROR: $*" >&2; exit 1; }

has_nmcli()      { command -v nmcli      >/dev/null 2>&1; }
has_connmanctl() { command -v connmanctl  >/dev/null 2>&1; }

hotspot_start() {
    if has_nmcli; then
        # Check whether the WiFi device supports AP mode.
        DEV=$(nmcli -t -f DEVICE,TYPE device | awk -F: '/wifi/{print $1; exit}')
        [ -z "$DEV" ] && die "no WiFi device found"

        # If already connected to a network, disconnect first so the
        # adapter is free for AP mode.
        ACTIVE=$(nmcli -t -f NAME,TYPE,DEVICE connection show --active \
                 | awk -F: -v d="$DEV" '$2=="802-11-wireless" && $3==d {print $1}')
        [ -n "$ACTIVE" ] && nmcli connection down "$ACTIVE" 2>/dev/null

        nmcli device wifi hotspot ifname "$DEV" ssid "$SSID" password "$PASS" band bg \
            || die "nmcli hotspot failed — adapter may not support AP mode"
        IP=$(nmcli -t -f IP4.ADDRESS device show "$DEV" 2>/dev/null | head -1 | cut -d: -f2 | cut -d/ -f1)
        echo "Hotspot '$SSID' active on $DEV (${IP:-10.42.0.1})"
        echo "Password: $PASS"
        echo ""
        echo "On the other device:"
        echo "  1. Connect to WiFi network '$SSID'"
        echo "  2. Start decks4all and select Single Deck Multiplayer"
        echo "  3. Choose the matching role (A or B) and CONNECT"
    elif has_connmanctl; then
        connmanctl tether wifi on "$SSID" "$PASS" \
            || die "connmanctl tether failed"
        echo "Hotspot '$SSID' active via connman"
        echo "Password: $PASS"
    else
        die "No supported WiFi manager (need nmcli or connmanctl)"
    fi
}

hotspot_stop() {
    if has_nmcli; then
        CONN=$(nmcli -t -f NAME,TYPE connection show --active \
               | awk -F: '$2=="802-11-wireless" {print $1}' \
               | grep -i hotspot | head -1)
        if [ -n "$CONN" ]; then
            nmcli connection down "$CONN"
            echo "Hotspot stopped. Reconnect to your normal WiFi."
        else
            echo "No active hotspot found."
        fi
    elif has_connmanctl; then
        connmanctl tether wifi off
        echo "Hotspot stopped."
    else
        echo "No supported WiFi manager."
    fi
}

hotspot_status() {
    if has_nmcli; then
        CONN=$(nmcli -t -f NAME,TYPE connection show --active \
               | awk -F: '$2=="802-11-wireless" {print $1}' \
               | grep -i hotspot | head -1)
        if [ -n "$CONN" ]; then
            echo "Hotspot ACTIVE: $CONN"
            nmcli -t -f IP4.ADDRESS device show \
                $(nmcli -t -f DEVICE,TYPE device | awk -F: '/wifi/{print $1; exit}') 2>/dev/null \
                | head -1
        else
            echo "Hotspot OFF"
        fi
    elif has_connmanctl; then
        connmanctl technologies 2>/dev/null | grep -A3 "wifi" | grep -i tether
    else
        echo "No supported WiFi manager."
    fi
}

case "${1:-}" in
    start)  hotspot_start ;;
    stop)   hotspot_stop ;;
    status) hotspot_status ;;
    *)
        echo "Usage: d4a-hotspot.sh start|stop|status"
        echo ""
        echo "Creates a WiFi access point so two handhelds can connect"
        echo "directly without a router. Run 'start' on the host device,"
        echo "then connect the other device to the '$SSID' network."
        echo ""
        echo "Environment variables:"
        echo "  D4A_HOTSPOT_SSID  — network name (default: Decks4All)"
        echo "  D4A_HOTSPOT_PASS  — password     (default: djset2026)"
        exit 1
        ;;
esac
