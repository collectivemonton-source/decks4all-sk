#!/usr/bin/env python3
"""BEATKITS_V1: builds kits/<GENRE>/<KIT>/<SLOT> <name>.wav for the BEAT tab.

Every source is CC0 / public domain (see kits/CREDITS.txt). Clone them into one folder and pass it:
  stargatedaw/stargate-sample-pack  Gradigang-Solutions/kringel-samples
  destinflorida/syotos-sounds       BillyDM/meadowlark-factory-library   oramics/sampled
usage: make_beat_kits.py SOURCES_DIR OUT_DIR      (needs ffmpeg, numpy, scipy)"""
import os, sys, subprocess, shutil
import numpy as np
from scipy.signal import butter, sosfilt, resample_poly
from scipy.io import wavfile
SRC, OUT = sys.argv[1], sys.argv[2]
SR = 48000
SG = SRC + '/stargatedaw/stargate-sample-pack/stargate-sample-pack/'
FS, KA, FR = SG + 'fugue-state-audio/drums/', SG + 'karoryfer/', SG + 'freesound/drums/'
KR = SRC + '/gradigang-solutions/kringel-samples/'
SY = SRC + '/destinflorida/syotos-sounds/v1/kit-'
MD = SRC + '/billydm/meadowlark-factory-library/Drums - One Shot/Kicks/'
OR = SRC + '/oramics/sampled/DM/'
SLOTS = ['KICK', 'SNARE', 'CLAP', 'HAT', 'OPEN HAT', 'TOM', 'COWBELL', 'BASS']
MAXLEN = dict(zip(SLOTS, [.9, .6, .6, .25, .7, .9, .6, 1.9]))
PEAK = dict(zip(SLOTS, [.95, .9, .9, .75, .7, .9, .8, .95]))

def load(p):
    if not os.path.exists(p): raise SystemExit('missing ' + p)
    b = subprocess.run(['ffmpeg', '-v', 'error', '-i', p, '-f', 'f32le', '-ac', '1', '-ar', str(SR), '-'], capture_output=True, check=True).stdout
    x = np.frombuffer(b, np.float32).astype(float)
    x = x - np.mean(x[-200:]); i = np.where(np.abs(x) > np.abs(x).max() * .02)[0]
    return x[max(0, i[0] - 24):i[-1] + 480]
def sy(kit, pad): return load(f'{SY}{kit}/{pad}-2-0.m4a')
def pitch(x, semi):
    r = 2 ** (semi / 12); n = int(len(x) / r); return np.interp(np.arange(n) * r, np.arange(len(x)), x)
def f(x, kind, hz): return sosfilt(butter(2, np.array(hz) / (SR / 2), kind, output='sos'), x)
def norm(x): return x / (np.abs(x).max() + 1e-9)
def drive(x, d): return norm(np.tanh(norm(x) * d))
def crush(x, bits, hold):
    q = 2 ** (bits - 1); x = norm(x); return np.round(np.repeat(x[::hold], hold)[:len(x)] * q) / q
def decay(x, tau): return x * np.exp(-np.arange(len(x)) / SR / tau)
def layer(*xs):
    y = np.zeros(max(len(a) for a, _ in xs))
    for a, g in xs: y[:len(a)] += norm(a) * g
    return y
def stut(x, ms, n, fall=.8):                       # a slice repeated: the "broken" hits
    k = int(ms * SR / 1000); s = x[:k] * np.minimum(1, np.minimum(np.arange(k), np.arange(k)[::-1]) / 40)
    return np.concatenate([s * fall ** i for i in range(n)])
def rev(x): return x[::-1]
def ring(x, hz): return norm(x) * (.35 + .65 * np.sin(2 * np.pi * hz * np.arange(len(x)) / SR))
def bass(x, d=1.0, tau=None):                      # an 808 tuned to A1 = 55 Hz, the note the BEAT track plays
    y = x[int(.12 * SR):int(.12 * SR) + SR // 2]; S = np.abs(np.fft.rfft(y * np.hanning(len(y)), SR * 8)); fr = np.fft.rfftfreq(SR * 8, 1 / SR)
    m = (fr > 28) & (fr < 110); hz = fr[m][S[m].argmax()]
    x = pitch(x, 12 * np.log2(55 / hz))
    if tau: x = decay(x, tau)
    return drive(x, d) if d > 1 else x

sy_ = lambda kit, n: load(f'{SY}{kit}/{n}.m4a')
vc = lambda n: load(SG + 'sgossner/VCSL/Membranophones/' + n + '.wav')
fs = lambda n: load(FS + n + '.wav')
ka = lambda n: load(KA + n + '.wav')
fr_ = lambda n: load(FR + n + '.wav')
kr = lambda n: load(KR + n)
km = lambda n: load(MD + n + '.wav')
dm = lambda n: load(OR + n + '.wav')
sub = lambda: fs('kicks/sdbkit-sub-a')
b808 = lambda: kr('Fischer808/bd.wav')

# genre, kit, {slot: (name, sound)}; a slot left out keeps the machine's own synth voice
KITS = [
 ('DRUM & BASS', 'BREAKS', {
  'KICK': ('Polmuz 20', lambda: drive(pitch(ka('kicks/kick_Polmuz_mod_20_clean'), 3), 2.2)),
  'SNARE': ('Alu 14x8 up', lambda: drive(pitch(ka('snares/snare_Pearl_alumunum_14x8'), 4), 2)),
  'CLAP': ('Ziggurat', lambda: drive(pitch(ka('snares/snare_ziggurat'), 5), 2)),
  'HAT': ('Rusty tight', lambda: pitch(ka('hihats/hihat_BRD_tight'), 3)),
  'OPEN HAT': ('Rusty open', lambda: pitch(ka('hihats/hihat_BRD_open'), 3)),
  'TOM': ('Szpaderski 14', lambda: pitch(ka('toms/tom_Szpaderski_14'), 3)),
  'COWBELL': ('Ride 22', lambda: pitch(ka('cymbals/ride_BRD_22'), 2)),
  'BASS': ('Reese-ish sub', lambda: bass(sub(), 3.5))}),
 ('DRUM & BASS', 'NEURO', {
  'KICK': ('Neuro punch', lambda: drive(layer((fs('kicks/distkit-kick'), 1), (km('Snappy/Kickmess Snappy 7'), .5)), 2.4)),
  'SNARE': ('Neuro crack', lambda: drive(layer((fs('snares/distkit-snare'), 1), (pitch(ka('snares/snare_10x6'), 2), .7), (f(sy('909', 1), 'high', 2500), .4)), 2.2)),
  'CLAP': ('Dist clap', lambda: fs('claps/distkit-clap')),
  'HAT': ('Dist closed', lambda: fs('hihats/distkit-hatclsd')),
  'OPEN HAT': ('Dist open', lambda: fs('hihats/distkit-hatopen')),
  'TOM': ('Dist mid', lambda: fs('toms/distkit-midtom')),
  'COWBELL': ('Zap', lambda: fs('percussion/distkit-zap')),
  'BASS': ('Growl 808', lambda: bass(b808(), 9))}),
 ('DRUM & BASS', 'JUNGLE', {
  'KICK': ('Dusty up', lambda: crush(pitch(layer((sy('dusty', 0), 1), (ka('kicks/kick_Polmuz_mod_20_buzz'), .6)), 4), 11, 2)),
  'SNARE': ('Tape snare +5', lambda: crush(drive(pitch(fr_('snare/212233__alexthegr81__tapesnare-5'), 5), 2), 10, 2)),
  'CLAP': ('Tape snare +9', lambda: crush(pitch(fr_('snare/212211__alexthegr81__tapesnare-18'), 9), 10, 2)),
  'HAT': ('Dusty hat', lambda: pitch(sy('dusty', 2), 4)),
  'OPEN HAT': ('Dusty open', lambda: pitch(sy('dusty', 3), 4)),
  'TOM': ('Bongo', lambda: crush(fr_('bongo/99754__menegass__bongo4'), 11, 2)),
  'COWBELL': ('Rim up', lambda: pitch(sy('dusty', 8), 5)),
  'BASS': ('Dub sub', lambda: bass(sub()))}),
 ('TECHNO', 'WAREHOUSE', {
  'KICK': ('Rumble', lambda: drive(sy('techno', 0), 1.8)),
  'SNARE': ('Techno snare', lambda: sy('techno', 1)),
  'CLAP': ('Room clap', lambda: sy('techno', 4)),
  'HAT': ('Tick', lambda: sy('techno', 2)),
  'OPEN HAT': ('Sizzle', lambda: sy('techno', 3)),
  'TOM': ('Low tom', lambda: sy('techno', 10)),
  'COWBELL': ('Rim room', lambda: sy('techno', 8)),
  'BASS': ('Rumble bass', lambda: bass(sy('techno', 14), 3))}),
 ('TECHNO', '909', {
  'KICK': ('909 kick', lambda: drive(sy('909', 0), 1.5)), 'SNARE': ('909 snare', lambda: sy('909', 1)),
  'CLAP': ('909 clap', lambda: sy('909', 4)), 'HAT': ('909 closed', lambda: sy('909', 2)),
  'OPEN HAT': ('909 open', lambda: sy('909', 3)), 'TOM': ('909 tom', lambda: sy('909', 5)),
  'COWBELL': ('909 rim', lambda: sy('909', 8)), 'BASS': ('909 low', lambda: bass(sy('909', 14), 2))}),
 ('TECHNO', 'HARD', {
  'KICK': ('Kickmess dist', lambda: drive(layer((km('Distorted/Kickmess Distorted 2'), 1), (fs('kicks/distkit-kick'), .5)), 4)),
  'SNARE': ('Dist 909', lambda: drive(sy('909', 1), 5)),
  'CLAP': ('Burnt clap', lambda: drive(sy('techno', 4), 5)),
  'HAT': ('Proc closed', lambda: drive(fs('hihats/x0xproc2-hatclsd'), 2)),
  'OPEN HAT': ('Proc open', lambda: drive(fs('hihats/x0xproc2-hatopen'), 2)),
  'TOM': ('Metal rods', lambda: drive(pitch(ka('percussion/big_metal_rods'), -5), 2)),
  'COWBELL': ('Anvil', lambda: ka('percussion/jewelers_anvil')),
  'BASS': ('Hoover low', lambda: bass(b808(), 14))}),
 ('TRAP 808', 'TRAP', {
  'KICK': ('Trap kick', lambda: decay(sy('trap', 0), .25)), 'SNARE': ('Trap snare', lambda: sy('trap', 1)),
  'CLAP': ('Trap clap', lambda: sy('trap', 4)), 'HAT': ('Trap hat', lambda: sy('trap', 2)),
  'OPEN HAT': ('Trap open', lambda: sy('trap', 3)), 'TOM': ('Trap tom', lambda: sy('trap', 5)),
  'COWBELL': ('Clave', lambda: sy('trap', 13)), 'BASS': ('Long 808', lambda: bass(sy('trap', 14), 2.5))}),
 ('TRAP 808', 'REAL 808', {
  'KICK': ('808 BD', lambda: decay(b808(), .4)), 'SNARE': ('808 SD', lambda: kr('Fischer808/sd.wav')),
  'CLAP': ('808 CP', lambda: kr('Fischer808/cp.wav')), 'HAT': ('808 CH', lambda: kr('Fischer808/hh.wav')),
  'OPEN HAT': ('808 OH', lambda: kr('Fischer808/oh.wav')), 'TOM': ('808 LT', lambda: kr('Fischer808/lt.wav')),
  'COWBELL': ('808 CB', lambda: kr('Fischer808/cb.wav')), 'BASS': ('808 long', lambda: bass(b808(), 1.6))}),
 ('TRAP 808', 'DRIFT PHONK', {
  'KICK': ('Phonk kick', lambda: drive(b808()[:int(.3 * SR)], 7)),
  'SNARE': ('Hip hop clap', lambda: drive(fr_('clap/448221__toxicfilmzsrsounds__hip-hop-clap'), 2)),
  'CLAP': ('Tape 21', lambda: drive(fr_('snare/212234__alexthegr81__tapesnare-21'), 3)),
  'HAT': ('Crushed CH', lambda: crush(kr('Fischer808/hh.wav'), 8, 2)),
  'OPEN HAT': ('Crushed OH', lambda: crush(kr('Fischer808/oh.wav'), 8, 2)),
  'TOM': ('Low tom dist', lambda: drive(fs('toms/x0xproc2-lotom'), 3)),
  'COWBELL': ('Phonk cowbell', lambda: drive(kr('Fischer808/cb.wav'), 6)),
  'BASS': ('Phonk 808', lambda: bass(b808(), 25))}),
 ('GLITCH', 'BROKEN MACHINE', {
  'KICK': ('Bit kick', lambda: crush(fs('kicks/x0xproc1-kick'), 5, 6)),
  'SNARE': ('Stutter snare', lambda: crush(stut(fs('snares/synthkit-snare'), 21, 5), 7, 4)),
  'CLAP': ('Ring clap', lambda: ring(fs('claps/synthkit-clap'), 430)),
  'HAT': ('Glitch tick', lambda: f(kr('KringelTextures/robot.flac')[int(.1 * SR):int(.13 * SR)], 'high', 3000)),
  'OPEN HAT': ('Rewind', lambda: f(kr('KringelTextures/rewind.flac')[:int(.35 * SR)], 'high', 1500)),
  'TOM': ('Glitch body', lambda: kr('KringelTextures/glitch.flac')),
  'COWBELL': ('8 bit', lambda: fs('percussion/synthkit-8bit')),
  'BASS': ('Bit 808', lambda: f(crush(bass(b808(), 3), 4, 12), 'low', 5000))}),
 ('GLITCH', 'SCRAPYARD', {
  'KICK': ('Medieval 24', lambda: drive(pitch(ka('percussion/medieval_drum_24'), -3), 3)),
  'SNARE': ('Chain drop', lambda: drive(ka('percussion/chain_drop'), 3)),
  'CLAP': ('Bones', lambda: drive(ka('percussion/bones_down'), 2)),
  'HAT': ('Cow teeth', lambda: f(pitch(ka('percussion/cow_teeth_drop'), 5), 'high', 2500)),
  'OPEN HAT': ('Sword', lambda: f(ka('percussion/sword'), 'high', 1500)),
  'TOM': ('Pitchfork', lambda: ka('percussion/pitchfork_socket')),
  'COWBELL': ('Shoe anvil', lambda: ka('percussion/shoemakers_last')),
  'BASS': ('Rust 808', lambda: ring(bass(b808(), 6), 27.5))}),
 ('GLITCH', 'TAPE DAMAGE', {
  'KICK': ('Chewed kick', lambda: layer((stut(km('Snappy/Kickmess Snappy 5'), 38, 3, .7), 1), (km('Deep/Kickmess Deep 2'), .7))),
  'SNARE': ('Reverse hit', lambda: np.concatenate([rev(decay(fr_('snare/212233__alexthegr81__tapesnare-5'), .04))[-int(.05 * SR):] * .6, drive(fr_('snare/212233__alexthegr81__tapesnare-5'), 2)])),
  'CLAP': ('Vinyl scratch', lambda: drive(f(kr('KringelTextures/scratch.flac'), 'high', 300), 3)),
  'HAT': ('FM tick', lambda: decay(ring(fs('hihats/sdbkit-hatclsd'), 3100), .02)),
  'OPEN HAT': ('Chopped hat', lambda: stut(fs('hihats/sdbkit-hatopen'), 28, 6, .85)),
  'TOM': ('Falling tom', lambda: pitch(rev(fs('toms/sdbkit-hitom')), -7)),
  'COWBELL': ('FM perc', lambda: fs('percussion/sdbkit-fmperc')),
  'BASS': ('Chewed 808', lambda: bass(sub(), 6) * 1.0)}),
 ('HOUSE', 'CR-78', {
  'KICK': ('CR kick', lambda: drive(dm('CR-78/samples/kick-accent'), 1.8)), 'SNARE': ('CR snare', lambda: dm('CR-78/samples/snare-accent')),
  'CLAP': ('CR rim', lambda: dm('CR-78/samples/rim')), 'HAT': ('CR hat', lambda: dm('CR-78/samples/hihat')),
  'OPEN HAT': ('CR metal', lambda: dm('CR-78/samples/hihat-metal')), 'TOM': ('CR conga', lambda: dm('CR-78/samples/conga-l')),
  'COWBELL': ('CR cowbell', lambda: dm('CR-78/samples/cowbell')), 'BASS': ('Round sub', lambda: bass(sub(), 1.5, .5))}),
 ('HOUSE', 'CLUB', {
  'KICK': ('Club kick', lambda: layer((sy('909', 0), 1), (fs('kicks/x0xproc1-kick'), .6))),
  'SNARE': ('Proc snare', lambda: fs('snares/x0xproc1-snare')), 'CLAP': ('Proc clap', lambda: fs('claps/x0xproc1-clap')),
  'HAT': ('Proc hat', lambda: fs('hihats/x0xproc1-hatclsd')), 'OPEN HAT': ('Mini 909 open', lambda: fr_('cymbal/open/165028__rodrigo-the-mad__mini-909ish-open-hat')),
  'TOM': ('Proc tom', lambda: fs('toms/x0xproc1-midtom')), 'COWBELL': ('Proc cowbell', lambda: fs('percussion/x0xproc2-cowbell')),
  'BASS': ('Club low', lambda: bass(sy('909', 14), 1.4, .45))}),
 ('80S', 'LINN', {
  'KICK': ('Linn kick', lambda: dm('LM-2/samples/kick')), 'SNARE': ('Linn snare', lambda: dm('LM-2/samples/snare-m')),
  'CLAP': ('Linn clap', lambda: dm('LM-2/samples/clap')), 'HAT': ('Linn hat', lambda: dm('LM-2/samples/hihat-closed')),
  'OPEN HAT': ('Linn open', lambda: dm('LM-2/samples/hihat-open')), 'TOM': ('Linn tom', lambda: dm('LM-2/samples/tom-m')),
  'COWBELL': ('Linn cowbell', lambda: dm('LM-2/samples/cowb')), 'BASS': ('Soft low', lambda: bass(sub(), 1.8, .4))}),
 ('80S', 'TR-505', {
  'KICK': ('505 kick', lambda: dm('TR-505/samples/tr505-kick')), 'SNARE': ('505 snare', lambda: dm('TR-505/samples/tr505-snare')),
  'CLAP': ('505 clap', lambda: dm('TR-505/samples/tr505-clap')), 'HAT': ('505 hat', lambda: dm('TR-505/samples/tr505-hihat-closed')),
  'OPEN HAT': ('505 open', lambda: dm('TR-505/samples/tr505-hihat-open')), 'TOM': ('505 tom', lambda: dm('TR-505/samples/tr505-tom-m')),
  'COWBELL': ('505 cowbell', lambda: dm('TR-505/samples/tr505-cowb-h')), 'BASS': ('505 low', lambda: bass(sub(), 2.4, .3))}),
 ('80S', 'GATED', {
  'KICK': ('80s kick', lambda: sy('80s', 0)), 'SNARE': ('80s snare', lambda: sy('80s', 1)), 'CLAP': ('80s clap', lambda: sy('80s', 4)),
  'HAT': ('80s hat', lambda: sy('80s', 2)), 'OPEN HAT': ('80s open', lambda: sy('80s', 3)), 'TOM': ('80s tom', lambda: sy('80s', 5)),
  'COWBELL': ('80s rim', lambda: sy('80s', 8)), 'BASS': ('80s low', lambda: bass(sy('80s', 14), 1.6))}),
 ('HIP HOP', 'DUSTY', {
  'KICK': ('Dusty kick', lambda: drive(sy('dusty', 0), 1.6)), 'SNARE': ('Dusty snare', lambda: sy('dusty', 1)),
  'CLAP': ('Hand clap', lambda: fr_('clap/388042__sami-kullstrom__clap')), 'HAT': ('Dusty hat', lambda: sy('dusty', 2)),
  'OPEN HAT': ('Dusty open', lambda: sy('dusty', 3)), 'TOM': ('Dusty tom', lambda: sy('dusty', 5)),
  'COWBELL': ('Dusty rim', lambda: sy('dusty', 8)), 'BASS': ('Dusty low', lambda: bass(sy('dusty', 14), 1.8))}),
 ('HIP HOP', 'SP CRUNCH', {
  'KICK': ('12 bit kick', lambda: crush(drive(fr_('kick/347166__dvbeats__kick-drum-1'), 2), 8, 2)),
  'SNARE': ('12 bit snare', lambda: crush(drive(fr_('snare/501249__veiler__brian-snare-loud'), 2), 8, 2)),
  'CLAP': ('Wood snare', lambda: crush(fr_('snare/173087__yellowtree__wood-snare-sample-3'), 8, 2)),
  'HAT': ('Rhythm King', lambda: crush(dm('MRK-2/samples/hihat-closed'), 9, 2)), 'OPEN HAT': ('King open', lambda: crush(dm('MRK-2/samples/hihat-open'), 9, 2)),
  'TOM': ('King tom', lambda: crush(dm('MRK-2/samples/tom'), 9, 2)), 'COWBELL': ('King block', lambda: crush(dm('MRK-2/samples/block'), 9, 2)),
  'BASS': ('Crunch 808', lambda: f(crush(bass(b808(), 2), 6, 4), 'low', 4000))}),
 ('REGGAETON', 'DEMBOW', {
  'KICK': ('Dembow kick', lambda: drive(layer((km('Snappy/Kickmess Snappy 4'), 1), (dm('TR-505/samples/tr505-kick'), .6)), 2)),
  'SNARE': ('Timbal snare', lambda: drive(layer((fr_('rimshot/533089__sassaby__timbales-high-rimshot-macho')[:int(.16 * SR)], 1), (pitch(dm('TR-505/samples/tr505-snare'), 3), .9)), 2)),
  'CLAP': ('Perreo clap', lambda: layer((sy('909', 4), 1), (dm('TR-505/samples/tr505-clap'), .7))),
  'HAT': ('505 hat', lambda: dm('TR-505/samples/tr505-hihat-closed')),
  'OPEN HAT': ('505 open', lambda: dm('TR-505/samples/tr505-hihat-open')),
  'TOM': ('Timbal', lambda: dm('TR-505/samples/tr505-timbal')),
  'COWBELL': ('Conga', lambda: vc('Conga/Conga_HitN_v3_rr1_Sum')),
  'BASS': ('Dembow sub', lambda: bass(sub(), 2, .5))}),
 ('REGGAETON', 'PERREO', {
  'KICK': ('Perreo kick', lambda: drive(decay(sy('trap', 0), .16), 2.2)),
  'SNARE': ('Rim snare', lambda: drive(layer((pitch(fs('snares/x0xproc2-snare'), 4), 1), (fr_('rimshot/455640__uberproduktion__fd808a-rimshot'), .8)), 2)),
  'CLAP': ('Trap clap up', lambda: pitch(sy('trap', 4), 2)),
  'HAT': ('Trap hat', lambda: sy('trap', 2)), 'OPEN HAT': ('Trap open', lambda: sy('trap', 3)),
  'TOM': ('Bongo low', lambda: vc('Bongos/BongoL_Hit1_v3_rr1_Mid')),
  'COWBELL': ('Bongo high', lambda: vc('Bongos/BongoH_Hit1_v3_rr1_Mid')),
  'BASS': ('Perreo 808', lambda: bass(sy('trap', 14), 3, .7))}),
 ('FUNK', 'BAILE', {
  'KICK': ('Tamborzao kick', lambda: drive(layer((b808()[:int(.22 * SR)], 1), (vc('Conga/Tumba_HitN_v4_rr1_Sum'), .6)), 2.5)),
  'SNARE': ('Caixa', lambda: drive(layer((pitch(kr('Fischer808/sd.wav'), 3), 1), (pitch(ka('snares/snare_10x6'), 3), .7)), 2.2)),
  'CLAP': ('808 clap', lambda: drive(kr('Fischer808/cp.wav'), 2)),
  'HAT': ('Shaker', lambda: sy('909', 9)), 'OPEN HAT': ('808 open', lambda: kr('Fischer808/oh.wav')),
  'TOM': ('Atabaque', lambda: drive(vc('Conga/Quinto_HitN_v3_rr1_Sum'), 1.8)),
  'COWBELL': ('Atabaque slap', lambda: drive(vc('Conga/Quinto_HitFM1_v2_rr1_Sum'), 1.8)),
  'BASS': ('Baile 808', lambda: bass(b808(), 4))}),
 ('FUNK', 'MANDELAO', {
  'KICK': ('Blown kick', lambda: drive(layer((b808()[:int(.35 * SR)], 1), (km('Distorted/Kickmess Distorted 1'), .8)), 18)),
  'SNARE': ('Blown caixa', lambda: drive(pitch(fs('snares/distkit-snare'), 3), 6)),
  'CLAP': ('Blown clap', lambda: drive(kr('Fischer808/cp.wav'), 8)),
  'HAT': ('Dist closed', lambda: drive(fs('hihats/distkit-hatclsd'), 2)), 'OPEN HAT': ('Dist open', lambda: drive(fs('hihats/distkit-hatopen'), 2)),
  'TOM': ('Blown atabaque', lambda: drive(vc('Conga/Quinto_HitN_v3_rr2_Sum'), 8)),
  'COWBELL': ('Tuin', lambda: decay(np.sin(2 * np.pi * 2637 * np.arange(int(.45 * SR)) / SR), .16)),
  'BASS': ('Blown 808', lambda: bass(b808(), 40))}),
 ('FUNK', 'CLASSIC FUNK', {
  'KICK': ('Rusty kick', lambda: drive(sy_('funk', '0-2-1'), 1.6)), 'SNARE': ('Rusty snare', lambda: sy_('funk', '1-2-1')),
  'CLAP': ('Studio clap', lambda: fr_('clap/509526__synthnisse__claps')), 'HAT': ('Rusty hat', lambda: sy_('funk', '2-2-1')),
  'OPEN HAT': ('Rusty open', lambda: sy_('funk', '3-2-1')), 'TOM': ('Rusty tom', lambda: sy_('funk', '10-2-1')),
  'COWBELL': ('Real cowbell', lambda: load(SG + 'sgossner/VCSO-2-CE/Percussion/Cowbell1_Hit_v1_rr1_Sum.wav')),
  'BASS': ('Round low', lambda: bass(sub(), 1.6, .4))}),
]

def finish(slot, x):
    x = np.asarray(x, float); n = min(len(x), int(MAXLEN[slot] * SR)); cut = n < len(x); x = x[:n].copy()
    if slot != 'KICK' and slot != 'BASS' and slot != 'TOM': x = f(x, 'high', 40 if slot in ('SNARE', 'CLAP', 'COWBELL') else 200)
    else: x = f(x, 'high', 24)
    i = np.where(np.abs(x) > np.abs(x).max() * .003)[0]; x = x[:i[-1] + 1]
    a = min(24, len(x)); x[:a] *= np.linspace(0, 1, a)
    r = min(len(x) // 2, int((.12 if cut else .008) * SR)); x[-r:] *= np.linspace(1, 0, r)
    return norm(x) * PEAK[slot]

if __name__ == '__main__':
    for g, k, s in KITS:
        d = f'{OUT}/{g}/{k}'; shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
        assert list(s) == SLOTS, (k, list(s))
        for slot, (name, fn) in s.items():
            x = finish(slot, fn()); assert len(x) > 200 and np.isfinite(x).all(), (k, slot, len(x))
            wavfile.write(f'{d}/{slot} {name}.wav', SR, (x * 32767).astype(np.int16))
    print(len(KITS), 'kits')
