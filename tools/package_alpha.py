from pathlib import Path
from zipfile import ZipFile
import json
base=Path('dist/decks4all-1.3-alpha2-PortMaster.zip')
target=base.with_name(base.stem+'-side-by-side.zip')
with ZipFile(base) as src, ZipFile(target,'w') as out:
 for entry in src.infolist():
  data=src.read(entry)
  if entry.filename=='decks4all.sh':
   entry.filename='decks4all-alpha2.sh'
   data=data.replace(b'decks4all.zip, decks4all.sh',b'decks4all-alpha2.zip, decks4all-alpha2.sh').replace(b'/ports/decks4all"',b'/ports/decks4all-alpha2"')
   data=data[:data.index(b'# Coming from')]+data[data.index(b'mkdir -p "$OD2_DATA"'):]
   data=data.replace(b'mkdir -p "$OD2_DATA"', b'''mkdir -p "$OD2_DATA"
if [ ! -f "$OD2_DATA/settings.conf" ]; then
    echo "single_deck = 1" > "$OD2_DATA/settings.conf"
fi''')
  else:
   entry.filename=entry.filename.replace('decks4all/','decks4all-alpha2/',1)
   if entry.filename.endswith('/port.json'):
    meta=json.loads(data)
    meta.update(name='decks4all-alpha2.zip',items=['decks4all-alpha2.sh','decks4all-alpha2'])
    meta['attr']['title']='decks4all 1.3 alpha 2'
    data=json.dumps(meta,indent=2).encode()
  out.writestr(entry,data)

with ZipFile(target) as z:
 assert z.testzip() is None
 assert all(f=='decks4all-alpha2.sh' or f.startswith('decks4all-alpha2/') for f in z.namelist())
 assert z.read('decks4all-alpha2/decks4all.aarch64')==Path('build/decks4all.aarch64').read_bytes()
 print(z.namelist())
