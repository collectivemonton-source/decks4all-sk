"""decks4all-1080 Soulseek bridge (stdlib only).

The app writes  DATA/sk_query.txt  ("seq<TAB>text") and appends to DATA/sk_get.txt
("user<TAB>file<TAB>size"). This script searches the local music folders and
slskd (http://127.0.0.1:5030, API key from a file), queues downloads and keeps
DATA/sk_results.tsv up to date (format in src/main.c, SOULSEEK_PANEL_1080).
It quits when the app stops writing DATA/remote_state.json for 30 s.

Two ways to reach slskd:
  --slskd EXE      (SK_LOGIN_V1) the bridge starts its own slskd with the login the
                   user saved from the app's account screen (Windows Credential Manager,
                   target "decks4all-sk/soulseek"; elsewhere DATA/sk_login.cred, mode 0600).
                   The login goes to slskd in its environment only: never in a file, a
                   log or the command line. Its data lives in DATA/slskd. The API key is
                   made up for each run and never written down.
  --keyfile FILE   use an slskd that is already set up and running (API key in FILE).
The account state for the app goes to DATA/sk_account.txt: state<TAB>user<TAB>message<TAB>request seq.
SK_SELFSTART_V1: with --slskd the bridge also works on a computer whose router DNS does not
answer: it looks up the Soulseek server itself and, when the system lookup fails, asks public
DNS servers (1.1.1.1, 8.8.8.8, 9.9.9.9) and hands slskd the address. It also moves to free
ports when 5030 / 50300 are taken (for example by an slskd the user runs on their own).

python sk_bridge.py --data DIR --music DIR [--music DIR ...] --downloads DIR
                    (--slskd EXE [--port 5030] [--listen-port 50300] [--share DIR ...] | --keyfile FILE [--url URL])
"""
import argparse, json, os, random, re, secrets, socket, struct, subprocess, sys, time, unicodedata, urllib.error, urllib.request, uuid

AUDIO = (".mp3", ".flac", ".wav", ".aif", ".aiff", ".m4a", ".ogg", ".opus")
CLOUD, QUEUED, GETTING, LOCAL, FAILED = 0, 1, 2, 3, 4

ap = argparse.ArgumentParser()
ap.add_argument("--data", required=True)
ap.add_argument("--music", action="append", default=[])
ap.add_argument("--downloads", required=True)
ap.add_argument("--keyfile")
ap.add_argument("--url")
ap.add_argument("--slskd", help="slskd executable: the bridge runs it with the login saved in the app")
ap.add_argument("--port", type=int, default=5030, help="HTTP port for the slskd the bridge starts")
ap.add_argument("--listen-port", type=int, default=50300, help="Soulseek listen port for the slskd the bridge starts")
ap.add_argument("--share", action="append", default=[], help="folder to share on Soulseek (slskd the bridge starts)")
A = ap.parse_args()
if not A.slskd and not A.keyfile:
    ap.error("give --slskd EXE (login from the app) or --keyfile FILE (your own slskd)")
MANAGED = bool(A.slskd)
if MANAGED:
    KEY = secrets.token_hex(32)                     # this run only, kept in memory
    A.url = A.url or "http://127.0.0.1:%d" % A.port
else:
    KEY = open(A.keyfile, encoding="ascii").read().strip()
    A.url = A.url or "http://127.0.0.1:5030"
F_Q, F_GET, F_RES = (os.path.join(A.data, n) for n in ("sk_query.txt", "sk_get.txt", "sk_results.tsv"))
F_ALIVE, F_STATE = os.path.join(A.data, "sk_bridge.alive"), os.path.join(A.data, "remote_state.json")
F_LOGIN, F_ACCT = os.path.join(A.data, "sk_login.txt"), os.path.join(A.data, "sk_account.txt")
F_CRED, SLSKD_DIR = os.path.join(A.data, "sk_login.cred"), os.path.join(A.data, "slskd")
CRED_TARGET = "decks4all-sk/soulseek"

def api(method, path, body=None, timeout=6):
    data = json.dumps(body).encode() if body is not None else None
    rq = urllib.request.Request(A.url + "/api/v0" + path, data=data, method=method,
                                headers={"X-API-Key": KEY, "Content-Type": "application/json"})
    with urllib.request.urlopen(rq, timeout=timeout) as r:
        raw = r.read()
    return json.loads(raw) if raw else None

def fold(s):
    s = unicodedata.normalize("NFKD", s.casefold())
    return "".join(c for c in s if not unicodedata.combining(c))

_PLAIN = str.maketrans({"\t": " ", "\r": " ", "\n": " ", "‐": "-", "‑": "-", "‒": "-", "–": "-", "—": "-", "−": "-", "‘": "'", "’": "'",
                       "“": '"', "”": '"', "…": "...", " ": " "})
def clean(s):                                   # shown text: one line, plain dashes and quotes (the app's fonts lack the curly ones)
    return str(s).translate(_PLAIN)

def exact(s):                                   # paths, users, remote file names: kept exact, only kept on one line
    return str(s).replace("\t", " ").replace("\r", " ").replace("\n", " ")

def parts(remote):
    p = remote.replace("/", "\\").split("\\")
    return p[-1], (p[-2] if len(p) > 1 else "")

# ---- local index ------------------------------------------------------------
_index, _index_t = [], 0.0
def local_index(force=False):
    global _index, _index_t
    if not force and time.time() - _index_t < 30:
        return _index
    out, seen = [], set()
    for root in A.music + [A.downloads]:
        for dp, dn, fn in os.walk(root):
            for f in fn:
                if not f.lower().endswith(AUDIO):
                    continue
                p = os.path.join(dp, f)
                try:
                    st = os.stat(p); real = os.path.normcase(os.path.realpath(p))
                except OSError:
                    continue
                if real in seen:
                    continue
                seen.add(real)
                out.append({"path": p, "name": f, "folder": os.path.basename(dp), "size": st.st_size,
                            "mtime": st.st_mtime, "key": fold(os.path.relpath(p, root))})
    out.sort(key=lambda e: -e["mtime"])
    _index, _index_t = out, time.time()
    return out

def find_local(name, size):
    for e in local_index():
        if e["name"] == name and (not size or abs(e["size"] - size) < 2):
            return e["path"]
    return ""

# ---- SK_LOGIN_V1 account ------------------------------------------------------
def cred_load():
    """(user, password) saved by the app, or None."""
    if os.name == "nt":
        import ctypes
        from ctypes import wintypes as W
        class CRED(ctypes.Structure):
            _fields_ = [("Flags", W.DWORD), ("Type", W.DWORD), ("TargetName", W.LPWSTR), ("Comment", W.LPWSTR),
                        ("LastWritten", W.FILETIME), ("CredentialBlobSize", W.DWORD),
                        ("CredentialBlob", ctypes.POINTER(ctypes.c_ubyte)), ("Persist", W.DWORD),
                        ("AttributeCount", W.DWORD), ("Attributes", ctypes.c_void_p), ("TargetAlias", W.LPWSTR),
                        ("UserName", W.LPWSTR)]
        adv = ctypes.WinDLL("advapi32", use_last_error=True)
        adv.CredReadW.argtypes = [W.LPCWSTR, W.DWORD, W.DWORD, ctypes.POINTER(ctypes.POINTER(CRED))]
        adv.CredReadW.restype = W.BOOL
        adv.CredFree.argtypes = [ctypes.c_void_p]
        p = ctypes.POINTER(CRED)()
        if not adv.CredReadW(CRED_TARGET, 1, 0, ctypes.byref(p)):
            return None
        try:
            c = p.contents
            pw = ctypes.string_at(c.CredentialBlob, c.CredentialBlobSize).decode("utf-8", "replace") if c.CredentialBlobSize else ""
            return (c.UserName or "", pw)
        finally:
            adv.CredFree(p)
    try:
        with open(F_CRED, encoding="utf-8") as f:
            u, _, pw = f.read().partition("\n")
        return (u.strip("\r"), pw.rstrip("\r\n")) if u.strip() else None
    except OSError:
        return None

acct = {"state": "", "user": "", "msg": "", "proc": None, "t0": 0, "seq": None, "log": None, "last": ""}

def acct_set(state, user, msg):
    acct.update(state=state, user=user, msg=msg)
    text = "\t".join([state, exact(user), clean(msg), str(acct["seq"] or "")]) + "\n"
    if text == acct["last"]:
        return
    tmp = F_ACCT + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    os.replace(tmp, F_ACCT)
    acct["last"] = text

def slskd_stop():
    p = acct["proc"]
    acct["proc"] = None
    if p and p.poll() is None:
        p.terminate()
        try: p.wait(10)
        except Exception: p.kill()


# ---- SK_SELFSTART_V1: Soulseek server lookup with backup DNS, free ports ----------
SERVER, SERVER_PORT = "vps.slsknet.org", 2271
BACKUP_DNS = ("1.1.1.1", "8.8.8.8", "9.9.9.9")

def dns_query_a(name, server, timeout=2.0):
    """IPv4 addresses for name from one DNS server (plain UDP, stdlib only)."""
    qid = random.randrange(65536)
    q = struct.pack(">HHHHHH", qid, 0x0100, 1, 0, 0, 0)
    q += b"".join(bytes([len(x)]) + x.encode("ascii") for x in name.split(".")) + b"\0" + struct.pack(">HH", 1, 1)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.settimeout(timeout)
        s.sendto(q, (server, 53))
        r = s.recv(1500)
    finally:
        s.close()
    rid, flags, qd, an = struct.unpack(">HHHH", r[:8])
    if rid != qid or flags & 0x000F:
        return []
    i = 12
    for _ in range(qd):                                # skip the question
        while r[i]:
            i += 1 + r[i]
        i += 5
    out = []
    for _ in range(an):
        if r[i] & 0xC0 == 0xC0: i += 2
        else:
            while r[i]: i += 1 + r[i]
            i += 1
        typ, cls, _ttl, ln = struct.unpack(">HHIH", r[i:i + 10]); i += 10
        if typ == 1 and cls == 1 and ln == 4:
            out.append(socket.inet_ntoa(r[i:i + 4]))
        i += ln
    return out

def server_address():
    """(address for slskd or None to let slskd look it up, note). None also when nothing answers."""
    try:
        socket.getaddrinfo(SERVER, SERVER_PORT, socket.AF_INET, socket.SOCK_STREAM)
        return None, ""
    except OSError:
        pass
    for d in BACKUP_DNS:
        try:
            ips = dns_query_a(SERVER, d)
        except (OSError, struct.error, IndexError):
            continue
        if ips:
            return ips[0], "backup DNS %s" % d
    return None, "no DNS answered"

def port_free(port):
    for host in ("0.0.0.0", "127.0.0.1"):          # slskd listens on all addresses
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        try:
            s.bind((host, port))
        except OSError:
            return False
        finally:
            s.close()
    return True

def free_port(first, tries=20):
    for p in range(first, first + tries):
        if port_free(p):
            return p
    return first

def slskd_start(user, pw):
    slskd_stop()
    os.makedirs(SLSKD_DIR, exist_ok=True)
    http_port, listen_port = free_port(A.port), free_port(A.listen_port)
    A.url = "http://127.0.0.1:%d" % http_port
    addr, how = server_address()
    env = dict(os.environ)
    env.update({
        "SLSKD_SLSK_USERNAME": user, "SLSKD_SLSK_PASSWORD": pw,
        "SLSKD_SLSK_LISTEN_PORT": str(listen_port),
        "SLSKD_HTTP_PORT": str(http_port), "SLSKD_HTTP_IP_ADDRESS": "127.0.0.1", "SLSKD_NO_HTTPS": "true",
        "SLSKD_HEADLESS": "true", "SLSKD_NO_VERSION_CHECK": "true", "SLSKD_NO_LOGO": "true",
        "SLSKD_USERNAME": "decks4all", "SLSKD_PASSWORD": secrets.token_hex(24),   # web login nobody uses
        "SLSKD_API_KEY": "role=Administrator;cidr=127.0.0.1/32,::1/128;" + KEY,
        "SLSKD_DOWNLOADS_DIR": A.downloads, "SLSKD_INCOMPLETE_DIR": os.path.join(SLSKD_DIR, "incomplete"),
    })
    if addr:
        env["SLSKD_SLSK_ADDRESS"], env["SLSKD_SLSK_PORT"] = addr, str(SERVER_PORT)
    if A.share:
        env["SLSKD_SHARED_DIR"] = ";".join(A.share)
    acct["log"] = os.path.join(SLSKD_DIR, "slskd-run.log")
    out = open(acct["log"], "w", encoding="utf-8", errors="replace")
    flags = 0x08000000 if os.name == "nt" else 0         # CREATE_NO_WINDOW
    try:
        acct["proc"] = subprocess.Popen([A.slskd, "--app-dir", SLSKD_DIR], env=env, stdout=out,
                                        stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, creationflags=flags)
    except OSError as ex:
        acct_set("error", user, "Could not start slskd (%s)" % type(ex).__name__); return
    finally:
        out.close()
        env.clear(); pw = None
    acct["t0"] = time.time()
    acct["how"] = how
    acct_set("starting", user, "Starting Soulseek..." + (" (%s)" % how if how else ""))

def log_says_bad():
    try:
        with open(acct["log"], encoding="utf-8", errors="replace") as f:
            tail = f.read()[-20000:]
    except (OSError, TypeError):
        return ""
    if re.search(r"INVALIDPASS|invalid password|wrong password", tail, re.I):
        return "Wrong user name or password"
    if re.search(r"INVALIDUSERNAME|invalid username", tail, re.I):
        return "Soulseek did not accept that user name"
    if re.search(r"address already in use|failed to bind|AddressAlreadyInUse", tail, re.I):
        return "A port is busy: is another slskd running?"
    return ""

def login_poll():
    """Take the app's requests and keep sk_account.txt up to date."""
    if not MANAGED:
        acct_set("external", "", "Using the slskd set up outside the app (--keyfile)")
        return
    seq, what = None, ""
    try:
        with open(F_LOGIN, encoding="utf-8") as f:
            seq, _, what = f.read().strip().partition("\t")
    except OSError:
        pass
    first = not acct.get("polled")
    acct["polled"] = True
    if first or seq != acct["seq"]:
        acct["seq"] = seq
        if first or what == "connect":
            c = cred_load()
            if c and c[0]:
                slskd_start(c[0], c[1]); c = None
            elif not first:
                acct_set("error", "", "No saved login found: type it again")
            else:
                acct_set("none", "", "Not signed in to Soulseek")
        elif what == "logout":
            slskd_stop()
            acct_set("none", "", "Logged out")
    p = acct["proc"]
    if not p or acct["state"] in ("none", "error"):
        return
    if p.poll() is not None:
        acct["proc"] = None
        acct_set("error", acct["user"], log_says_bad() or "slskd stopped (code %s)" % p.returncode)
        return
    try:
        s = (api("GET", "/application", timeout=2) or {}).get("server", {})
    except Exception:
        if time.time() - acct["t0"] > 60:
            acct_set("error", acct["user"], "slskd did not answer")
        return
    if s.get("isLoggedIn"):
        acct_set("online", acct["user"], "Connected as %s" % acct["user"])
        return
    bad = log_says_bad()
    if bad:
        slskd_stop(); acct_set("error", acct["user"], bad); return
    if acct["state"] == "online":
        acct_set("connecting", acct["user"], "Reconnecting to Soulseek...")
    elif time.time() - acct["t0"] > 45:
        why = clean(s.get("state", "no answer"))
        if acct.get("how") == "no DNS answered":
            why = "no internet: no DNS server answered"
        acct_set("error", acct["user"], "Could not sign in (%s)" % why)
    else:
        acct_set("connecting", acct["user"], "Signing in as %s..." % acct["user"])

# ---- state ------------------------------------------------------------------
st = {"seq": 0, "q": None, "status": "", "local": [], "cloud": [], "search": None, "t0": 0, "last": ""}
gets = {}   # (user, file) -> {"state", "pct", "local"}

def write():
    lines = ["#\t%d\t%s" % (st["seq"], clean(st["status"]))]
    for e in st["local"]:
        lines.append("\t".join(["L", str(LOCAL), "100", str(e["size"]), "0", "", "", exact(e["path"]), clean(e["name"]), clean(e["folder"])]))
    for c in st["cloud"]:
        g = gets.get((c["user"], c["file"]))
        while g and g.get("via") in gets:                # moved to another user with the same file
            g = gets[g["via"]]
        state, pct, loc = CLOUD, 0, c.get("local", "")
        if loc:
            state, pct = LOCAL, 100
        if g:
            state, pct = g["state"], g["pct"]
            if g.get("local"):
                loc = g["local"]
        lines.append("\t".join(["C", str(state), str(pct), str(c["size"]), str(c["kbps"]), exact(c["user"]), exact(c["file"]),
                                exact(loc), clean(c["name"]), clean(c["folder"])]))
    text = "\n".join(lines) + "\n"
    if text == st["last"]:
        return
    tmp = F_RES + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    os.replace(tmp, F_RES)
    st["last"] = text

def new_query(seq, q):
    st.update(seq=seq, q=q, cloud=[], search=None)
    words = [w for w in fold(q).split() if w]
    idx = local_index(force=True)
    if not words:
        st["local"] = idx[:300]
        st["status"] = "Your music: %d tracks" % len(idx)
        return
    st["local"] = [e for e in idx if all(w in e["key"] for w in words)][:60]
    try:
        sid = str(uuid.uuid4())
        api("POST", "/searches", {"id": sid, "searchText": q, "searchTimeout": 8000, "responseLimit": 120, "fileLimit": 20000})
        st["search"], st["t0"] = sid, time.time()
        st["status"] = "Searching Soulseek for \"%s\"..." % q
    except Exception as ex:
        if MANAGED and acct["state"] != "online":
            st["status"] = "%d here · sign in to Soulseek (top right)" % len(st["local"])
        else:
            st["status"] = "%d here · Soulseek offline (slskd: %s)" % (len(st["local"]), type(ex).__name__)

def poll_search():
    sid = st["search"]
    if not sid:
        return
    try:
        s = api("GET", "/searches/" + sid)
        done = "Completed" in str(s.get("state", "")) or time.time() - st["t0"] > 20
        if not done:                                    # slskd hands out the answers once the search ends
            st["status"] = "Searching Soulseek... %d people answered" % int(s.get("responseCount") or 0)
            return
        resp = api("GET", "/searches/%s/responses" % sid)
    except Exception as ex:
        st["status"] = "Soulseek error: %s" % type(ex).__name__; st["search"] = None
        return
    resp = resp or []
    resp.sort(key=lambda r: (not r.get("hasFreeUploadSlot"), r.get("queueLength", 0), -r.get("uploadSpeed", 0)))
    cloud, per = [], {}
    for r in resp:
        u = r.get("username", "")
        for f in r.get("files", []):
            fn = f.get("filename", "")
            if not fn.lower().endswith(AUDIO) or per.get(u, 0) >= 6:
                continue
            per[u] = per.get(u, 0) + 1
            name, folder = parts(fn)
            size = int(f.get("size") or 0)
            cloud.append({"user": u, "file": fn, "size": size, "kbps": int(f.get("bitRate") or 0),
                          "name": name, "folder": folder, "local": find_local(name, size)})
            if len(cloud) >= 240:
                break
        if len(cloud) >= 240:
            break
    st["cloud"] = cloud
    n = len(cloud)
    st["status"] = ("%d on Soulseek · %d here" if done else "Searching... %d on Soulseek · %d here") % (n, len(st["local"]))
    if done:
        st["search"] = None
        try: api("DELETE", "/searches/" + sid)
        except Exception: pass

def enqueue(u, fn, size):
    """Ask slskd for one file. Returns "" when queued, else a short reason."""
    try:
        api("POST", "/transfers/downloads/" + urllib.request.quote(u, safe=""), [{"filename": fn, "size": size}], timeout=20)
        return ""
    except urllib.error.HTTPError as ex:
        try: msg = ex.read().decode("utf-8", "replace")
        except Exception: msg = ""
        msg = re.sub(r"\s+", " ", msg).strip().strip('"')[:70]
        return "slskd %d%s" % (ex.code, (": " + msg) if msg else "")
    except Exception as ex:
        return type(ex).__name__

def short(why):
    w = why.lower()
    if "size" in w: return "file size changed"
    if "offline" in w or "unreachable" in w or "timed out" in w or "timeout" in w: return "user offline"
    if "reject" in w or "denied" in w or "banned" in w: return "user refused it"
    if "queue" in w and "full" in w: return "queue full"
    return why[:40]

def alternate(key, g):
    """Another user in the results with the same file name and about the same size."""
    name = parts(key[1])[0].casefold()
    for c in st["cloud"]:
        k = (c["user"], c["file"])
        if k in g["tried"] or c["user"] in g["users"]:
            continue
        if parts(c["file"])[0].casefold() == name and (not g["size"] or abs(c["size"] - g["size"]) <= g["size"] * 0.02):
            return k, c["size"]
    return None, 0

def start(key, size, root=None):
    """Queue key; on a refusal retry, then move to another user with the same file."""
    g = gets.get(key)
    if not g:
        g = gets[key] = {"state": QUEUED, "pct": 0, "local": "", "size": size, "t": time.time(), "tries": 0,
                         "tried": set(), "users": set(), "why": "", "root": root or key}
    g["tries"] += 1; g["asked"] = time.time()
    why = enqueue(key[0], key[1], size)
    if not why:
        g["state"], g["why"], g["retry"] = QUEUED, "", 0
        return
    g["why"] = why
    if g["tries"] < 3:                                     # slskd sometimes refuses while it connects: try again soon
        g["state"], g["retry"] = QUEUED, time.time() + 2 * g["tries"]
        return
    give_up(key, g)

def give_up(key, g):
    root = gets[g["root"]]
    root["tried"].add(key); root["users"].add(key[0])
    nk, nsize = alternate(key, root)
    if nk and len(root["tried"]) < 5:
        g["state"], g["via"] = QUEUED, nk
        if g is not root: root["via"] = nk
        st["status"] = "%s: %s, trying %s" % (parts(key[1])[0][:40], short(g["why"]), nk[0])
        gets.pop(nk, None)
        start(nk, nsize, g["root"])
        return
    g["state"], g["pct"] = FAILED, 0; g.pop("via", None)
    root["state"] = FAILED; root.pop("via", None)
    st["status"] = "Failed: %s (%s)" % (parts(key[1])[0][:40], short(g["why"]))

def take_gets():
    for k, g in list(gets.items()):                       # retries that are due
        if g["state"] == QUEUED and g.get("retry") and time.time() >= g["retry"]:
            g["retry"] = 0; start(k, g["size"])
    try:
        with open(F_GET, encoding="utf-8") as f:
            lines = f.read().splitlines()
        os.remove(F_GET)
    except OSError:
        return
    for ln in lines:
        p = ln.split("\t")
        if len(p) < 3 or not p[0] or not p[1]:
            continue
        k = (p[0], p[1])
        if k in gets and gets[k]["state"] in (QUEUED, GETTING, LOCAL):
            continue
        gets.pop(k, None)
        start(k, int(p[2] or 0))

def asked_at(f):                                   # slskd's requestedAt is UTC, without a zone
    try:
        import calendar
        return calendar.timegm(time.strptime(str(f.get("requestedAt", ""))[:19], "%Y-%m-%dT%H:%M:%S"))
    except Exception:
        return 0

def poll_downloads():
    if not any(g["state"] in (QUEUED, GETTING) and not g.get("retry") for g in gets.values()):
        return
    try:
        users = api("GET", "/transfers/downloads") or []
    except Exception:
        return
    for u in users:
        for d in u.get("directories", []):
            for f in d.get("files", []):
                k = (u.get("username", ""), f.get("filename", ""))
                g = gets.get(k)
                if not g or g["state"] in (LOCAL, FAILED) or g.get("via") or g.get("retry"):
                    continue
                s = str(f.get("state", ""))
                if f.get("id") in g.get("seen", ()) or asked_at(f) < g.get("asked", 0) - 30:
                    continue                                    # an older try of the same file
                g["pct"] = int(f.get("percentComplete") or 0)
                if "Succeeded" in s:
                    name, folder = parts(k[1])
                    cand = os.path.join(A.downloads, folder, name)
                    g["local"] = cand if os.path.exists(cand) else ""
                    if not g["local"]:
                        local_index(force=True); g["local"] = find_local(name, g["size"])
                    g["state"], g["pct"] = (LOCAL, 100) if g["local"] else (FAILED, 0)
                    if not g["local"]: g["why"] = "downloaded, but not in the folder"
                    local_index(force=True)
                    if g["local"]: st["status"] = "Downloaded: %s" % name[:60]
                elif "Completed" in s:                         # errored, rejected, timed out, aborted
                    g.setdefault("seen", set()).add(f.get("id"))
                    why = str(f.get("exception") or s)
                    m = re.search(r"remote size of (\d+)", why)
                    if m and not g.get("resized"):              # the peer's file changed size: ask for the real size
                        g["resized"] = 1; g["size"] = int(m.group(1)); g["tries"] = 0
                        try: api("DELETE", "/transfers/downloads/%s/%s?remove=true" % (urllib.request.quote(k[0], safe=""), f.get("id")))
                        except Exception: pass
                        start(k, g["size"])
                    else:
                        g["why"] = why; give_up(k, g)
                elif "InProgress" in s or "Initializing" in s:
                    g["state"] = GETTING
                else:
                    g["state"] = QUEUED

def main():
    try:
        if time.time() - os.path.getmtime(F_ALIVE) < 3:
            print("another bridge is running"); return
    except OSError:
        pass
    started, last_dl, last_acct = time.time(), 0, 0
    try:
        loop(started, last_dl, last_acct)
    finally:
        slskd_stop()
        try: os.remove(F_ALIVE)
        except OSError: pass

def loop(started, last_dl, last_acct):
    while True:
        open(F_ALIVE, "w").write(str(os.getpid()))
        try:
            if time.time() - started > 30 and time.time() - os.path.getmtime(F_STATE) > 30:
                break                                   # the app is gone
        except OSError:
            if time.time() - started > 30: break
        try:
            with open(F_Q, encoding="utf-8") as f:
                seq_s, _, q = f.read().rstrip("\r\n").partition("\t")
            seq = int(seq_s or 0)
            if seq != st["seq"] or q != st["q"]:
                new_query(seq, q)
        except (OSError, ValueError):
            pass
        if time.time() - last_acct > 1:
            login_poll(); last_acct = time.time()
        take_gets()
        poll_search()
        if time.time() - last_dl > 1:
            poll_downloads(); last_dl = time.time()
        write()
        time.sleep(0.7)

if __name__ == "__main__":
    main()
