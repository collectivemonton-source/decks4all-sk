#!/usr/bin/env python3
"""Build the branded Decks4All 1.3 user manual."""
from pathlib import Path
from reportlab.lib import colors
from reportlab.lib.enums import TA_CENTER, TA_LEFT
from reportlab.lib.pagesizes import A4
from reportlab.lib.styles import getSampleStyleSheet, ParagraphStyle
from reportlab.lib.units import mm
from reportlab.platypus import (BaseDocTemplate, Frame, PageTemplate, Paragraph,
                                Spacer, PageBreak, Table, TableStyle, Image,
                                KeepTogether)

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "output" / "pdf" / "Decks4All-1.3-User-Manual.pdf"
LOGO = ROOT / "assets" / "decks4all-splash.png"
OUT.parent.mkdir(parents=True, exist_ok=True)

# Logo-derived palette: warm paper, ink brown, brick red and USB-gold.
BG = colors.HexColor("#f4e7d0")
PANEL = colors.HexColor("#fff8ec")
TEXT = colors.HexColor("#2b1712")
MUTED = colors.HexColor("#6f5142")
BLUE = colors.HexColor("#3a6d9c")
ORANGE = colors.HexColor("#9d302d")
GREEN = colors.HexColor("#5e7e4a")

styles = getSampleStyleSheet()
styles.add(ParagraphStyle(name="CoverTitle", parent=styles["Title"], fontName="Helvetica-Bold", fontSize=30, leading=34, textColor=TEXT, alignment=TA_CENTER, spaceAfter=8))
styles.add(ParagraphStyle(name="CoverSub", parent=styles["Normal"], fontName="Helvetica", fontSize=12, leading=17, textColor=MUTED, alignment=TA_CENTER))
styles.add(ParagraphStyle(name="H1x", parent=styles["Heading1"], fontName="Helvetica-Bold", fontSize=20, leading=24, textColor=TEXT, spaceBefore=2, spaceAfter=10))
styles.add(ParagraphStyle(name="H2x", parent=styles["Heading2"], fontName="Helvetica-Bold", fontSize=13, leading=17, textColor=ORANGE, spaceBefore=8, spaceAfter=5))
styles.add(ParagraphStyle(name="Bodyx", parent=styles["BodyText"], fontName="Helvetica", fontSize=9.5, leading=14, textColor=TEXT, spaceAfter=6))
styles.add(ParagraphStyle(name="Smallx", parent=styles["BodyText"], fontName="Helvetica", fontSize=8, leading=11, textColor=MUTED, spaceAfter=4))
styles.add(ParagraphStyle(name="Cell", parent=styles["BodyText"], fontName="Helvetica", fontSize=8.5, leading=11, textColor=TEXT))
styles.add(ParagraphStyle(name="CellHead", parent=styles["BodyText"], fontName="Helvetica-Bold", fontSize=8.5, leading=11, textColor=BG))

def P(text, style="Bodyx"):
    return Paragraph(text, styles[style])

def bullet(text):
    return P("<font color='#ff941c'>-</font> " + text, "Bodyx")

def table(rows, widths):
    data = []
    for r, row in enumerate(rows):
        data.append([P(str(x), "CellHead" if r == 0 else "Cell") for x in row])
    t = Table(data, colWidths=widths, repeatRows=1, hAlign="LEFT")
    t.setStyle(TableStyle([
        ("BACKGROUND", (0,0), (-1,0), ORANGE),
        ("BACKGROUND", (0,1), (-1,-1), PANEL),
        ("ROWBACKGROUNDS", (0,1), (-1,-1), [PANEL, colors.HexColor("#1b202c")]),
        ("GRID", (0,0), (-1,-1), 0.35, colors.HexColor("#394052")),
        ("VALIGN", (0,0), (-1,-1), "TOP"),
        ("LEFTPADDING", (0,0), (-1,-1), 7), ("RIGHTPADDING", (0,0), (-1,-1), 7),
        ("TOPPADDING", (0,0), (-1,-1), 6), ("BOTTOMPADDING", (0,0), (-1,-1), 6),
    ]))
    return t

def decorate(canvas, doc):
    canvas.saveState()
    canvas.setFillColor(BG); canvas.rect(0, 0, A4[0], A4[1], fill=1, stroke=0)
    canvas.setStrokeColor(colors.HexColor("#c9a982")); canvas.setLineWidth(0.6)
    canvas.line(18*mm, 14*mm, A4[0]-18*mm, 14*mm)
    canvas.setFillColor(MUTED); canvas.setFont("Helvetica", 7)
    canvas.drawString(18*mm, 9*mm, "DECKS4ALL 1.3  |  LOCAL AUDIO, LAN CONTROL")
    canvas.drawRightString(A4[0]-18*mm, 9*mm, f"{doc.page}")
    canvas.restoreState()

frame = Frame(18*mm, 20*mm, A4[0]-36*mm, A4[1]-34*mm, leftPadding=0, rightPadding=0, topPadding=0, bottomPadding=0)
doc = BaseDocTemplate(str(OUT), pagesize=A4, leftMargin=18*mm, rightMargin=18*mm, topMargin=18*mm, bottomMargin=20*mm)
doc.addPageTemplates([PageTemplate(id="dark", frames=frame, onPage=decorate)])

story = []
story += [Spacer(1, 22*mm), Image(str(LOGO), width=75*mm, height=75*mm), Spacer(1, 8*mm),
         P("Decks4All 1.3", "CoverTitle"), P("Complete user manual", "CoverSub"), Spacer(1, 8*mm),
         P("A compact, CDJ-inspired performance engine for R36 Ultra, R36T Max, Android and desktop. This edition keeps audio local and uses WiFi for control, synchronization and library metadata.", "CoverSub"), PageBreak()]

story += [P("1. Quick start", "H1x"), P("Decks4All is designed to be playable immediately, then configurable as your setup grows. The same engine is used on handhelds and desktop builds.", "Bodyx"),
         P("First launch", "H2x"), bullet("Connect headphones and speakers before starting playback."), bullet("Open BROWSE, choose a track, and press PLAY."), bullet("Use the mixer panel for gain, EQ, channel level and crossfader."),
         P("Platform notes", "H2x"), table([["Platform", "Recommended setup"], ["R36 Ultra / R36T Max", "PortMaster package, local files on the device, gamepad and USB MIDI."], ["Android", "APK build with touch controls and optional USB MIDI."], ["macOS / Linux / Windows", "Mouse, touch where available, keyboard and MIDI; use a local audio interface for output."]], [42*mm, 126*mm]), PageBreak()]

story += [P("2. Performance screen", "H1x"), P("The performance screen follows the APK-inspired layout: both track headers stay visible at the top, with the active waveform and performance controls below.", "Bodyx"),
         P("Top controls", "H2x"), bullet("Track title, artist, key and album art identify each deck."), bullet("MT toggles key lock, SYNC follows the current beat master, PFL routes cue monitoring, and BROWSE opens the library."), bullet("The secondary track remains visible in Single Deck mode so beat matching is possible."),
         P("Transport and performance", "H2x"), table([["Control", "Action"], ["PLAY / PAUSE", "Start or stop the selected deck."], ["CUE", "Return to the cue point and preview while held."], ["JUMP", "Move by the configured beat-jump amount."], ["LOOP", "Create or re-loop the selected beat length."], ["TEMPO", "Adjust pitch range and tempo; SYNC can follow the master."], ["MIXER", "Open or hide mixer controls according to Layout settings."]], [43*mm, 125*mm]), PageBreak()]

story += [P("3. Single Deck and hot cues", "H1x"), P("Single Deck removes the second deck's DSP and transport while keeping its compact reference header visible. Single Deck Multiplayer uses the same layout but assigns one deck to each linked player.", "Bodyx"), P("Hold START", "H2x"), bullet("Hold START to reveal the hotcue layer. Releasing START returns to the normal performance controls without opening BROWSE."), bullet("The full-track overview colors sections using the theme colors of the assigned hot cues."), bullet("A pressed gamepad or MIDI control lights the corresponding on-screen control."),
         P("Default hotcue mapping", "H2x"), table([["Input", "Cue"], ["D-pad left / up / down / right", "1 / 2 / 3 / 4"], ["Y / X / B / A", "5 / 6 / 7 / 8"]], [70*mm, 98*mm]), P("In Grid Editor, tap START to play. Hold START to edit hot cues. Hold an assigned hotcue button to delete it; use the Clear All action inside the START layer and confirm a second time.", "Bodyx"), PageBreak()]

story += [P("4. Browser and Grid Editor", "H1x"), P("BROWSE lists local folders and tracks with album art, sorting and analysis status. In desktop Big Resolution mode the browser occupies the lower workspace by default and can be resized with the divider.", "Bodyx"),
         P("Browser actions", "H2x"), bullet("Use the D-pad or mouse/touch to move through entries."), bullet("Press the deck-side load control to load into Deck A or Deck B."), bullet("Use SELECT with D-pad up/down to change sorting."), bullet("Use L2 to open Grid Editor for the selected track."), bullet("Use SELECT + L2 to add the selected track to Quick.m3u8."), bullet("Use SELECT + R2 to export JSON and rekordbox-compatible XML playlists."),
         P("Grid Editor", "H2x"), bullet("Tap START to play or pause the track."), bullet("Hold START for the hotcue editing layer."), bullet("Click or tap a hotcue slot to place it at the playhead."), bullet("Hold a set hotcue to remove it; Clear All requires confirmation."), PageBreak()]

story += [P("5. Sync over WiFi", "H1x"), P("Sync is a trusted-LAN control protocol. It synchronizes transport, tempo, phase, beat-master state, artwork and library metadata. Audio is never sent over WiFi; each device uses its own local output.", "Bodyx"),
         P("Two-device setup", "H2x"), bullet("On both devices open Settings > Sync over WiFi."), bullet("Choose the matching session number and assign Player A or Player B."), bullet("Choose Connect on both devices, then verify the status line and beat-master indicator."), bullet("Either player may become master. The active master can hand off without moving the local output."),
         P("Share Library", "H2x"), bullet("Choose MIX USING DECK A LIBRARY when Device A owns the library and audio engine."), bullet("Device B sees Device A's browser index and requests tracks; the host loads the file from its own storage."), bullet("Library sharing is metadata/control only. It does not copy or stream audio."),
         P("Three-instance host mode", "H2x"), bullet("On the desktop choose Share Library > Host. On the two handhelds choose Deck A and Deck B."), bullet("The host accepts both handheld connections, broadcasts the library index, and remains the only audio engine."), bullet("A Deck A request loads the host's Deck A; a Deck B request loads the host's Deck B. Mixer changes from either handheld are applied on the host."),
         P("Security", "H2x"), P("Use a trusted private LAN. Sync packets are not encrypted or authenticated. Do not expose the sync port to the public internet.", "Bodyx"), PageBreak()]

story += [P("6. Settings", "H1x"), table([["Menu", "What it controls"], ["Layout", "Single Deck, Single Deck Multiplayer, Double Deck, Big Resolution, browser placement and mixer placement."], ["Button & MIDI mapping", "Separate mappings by deck mode, START-layer actions, MIDI learn and clear."], ["Sync over WiFi", "Player role, session, sharing mode, connection and beat-master handoff."], ["Audio", "Local output device, cue device, cue mix, cue level and limiter."], ["Gain & Loudness", "Per-track gain, master target, limiter knee and measurement behavior."], ["Stems", "Stem loading, fade, persistent mutes and stem-lane layout."], ["DVS", "Decode format, absolute/relative mode and deck assignment. Hardware testing is required before live use."]], [48*mm, 120*mm]), P("Removed option", "H2x"), P("Audio over WiFi and its former 250 ms playout buffer are no longer available. The setting is intentionally absent; old configuration keys are ignored.", "Bodyx"), PageBreak()]

story += [P("7. Desktop and Big Resolution mode", "H1x"), P("When the window is above the configured high-resolution threshold, enable Settings > Layout > Big Resolution mode. The deck workspace and browser share the window with a draggable divider.", "Bodyx"), bullet("Default split is 60% decks and 40% browser."), bullet("The browser can be collapsed and restored with its toggle."), bullet("Grid Editor replaces the browser area instead of covering the decks."), bullet("Dual-screen layouts can place decks, browser/grid editor and mixer on separate screens."), bullet("Mouse clicks and touch use the same actions as the handheld controls."),
         P("Project files", "H2x"), P("Decks4All stores settings and analysis data in its platform data directory. Keep music paths stable when moving a library between systems. Export playlists before migrating a device.", "Bodyx"), PageBreak()]

story += [P("8. Troubleshooting and test checklist", "H1x"), table([["Symptom", "Check"], ["No sound", "Confirm the local output device, master level, deck level and that the track decoded successfully."], ["Sync does not connect", "Both devices must share a private LAN, session and compatible build; check the status line."], ["Remote browser is empty", "Device A must be connected, sharing must be enabled, and its library must finish indexing."], ["Hotcue layer opens Browse", "Update to 1.3 and confirm START is mapped as a hold action, not tap-only."], ["Stutter", "Use local audio output. Network sync never carries PCM; check CPU load, buffer size and storage speed."], ["Wrong deck loads", "Use the deck-side load action; in Single Deck mode all loads intentionally target the active deck."]], [47*mm, 121*mm]), P("Before a live set", "H2x"), bullet("Test both outputs, headphones and MIDI mappings with a complete track."), bullet("Verify hot cues, beat jumps, loops, gain and sync handoff."), bullet("Keep a local copy of playlists and do not rely on an untrusted network."), P("Decks4All 1.3 keeps the performance path local, explicit and recoverable.", "Bodyx")]

doc.build(story)
print(OUT)
