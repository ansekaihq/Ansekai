#!/usr/bin/python3 -I
# Keeps the locked copies of other servers, so a machine that is gone for good takes nothing with it that a night of work can't bring back.
# Every night ansekai-backup locks a copy of its own server for the keys of the owner. This one asks the servers that root names in
# /etc/ansekai/copy-takes for theirs every hour, checks each against the key it signs with, and keeps it. Nobody here can open one, and no server has
# a way to delete or read what another one keeps.
#
#   ansekai-copies                           take what is new, ansekai-copies.timer runs it
#   ansekai-copies status                    which copies are here and what is wrong with them
#
# For restore.sh on the computer of the owner, over SSH:
#   ansekai-copies who                       the name of this server and the key it signs its copies with
#   ansekai-copies set                       the backup keys and whose copies to take, from stdin
#   ansekai-copies list                      every copy that is here, its own ones too, with what is signed about it
#   ansekai-copies give <server> <number>    one of them, locked, on stdout
#   ansekai-copies give-files <server> <number>  the list of the packs with its files of players
#   ansekai-copies give-packs <server>       packs of that server, one behind the other on stdout, their names come on stdin
#   ansekai-copies network                   what this server knows of its network: who is out, when it heard the main, the highest number of a main
#   ansekai-copies release                   the release it runs, with everything that proves it
#   ansekai-copies package                   the package of that release, on stdout
#
# For ansekai-backup:
#   ansekai-copies keys                      the hash of the backup keys, nothing when there are none
#   ansekai-copies pack <number>             lock the files of players that are new, and write which packs belong to that copy
#   ansekai-copies label <number> <bytes of the database> [locked file]
#
# For ansekai-restore on a machine a server is brought back on:
#   ansekai-copies unpack <index> <packs>    the files in those packs as ansekai --put-objects reads them, on stdout
#
# What stands in copy-takes, a line for each server, written by restore.sh keys:
#   limit <MB>                               more than 2 GB or a tenth of the disk for the copies of one server, whichever is less
#   <name of the server> <its key> [address] the address is called when a new copy came and left alone otherwise: a service like Healthchecks.io
#                                            tells the owner of a day without a call. With /fail behind it, it hears at once what is wrong
#
# Whoever sends something here is believed nothing: a server that was broken into has its key, so good copies never leave for new ones. They leave by
# their age alone. A limit stops what comes, it deletes nothing.
#
# The files of players are too many and too big to be in each copy. They never change, so each is locked once: many of them lie behind each other in a pack of
# 32 MB, every one under a key of its own. Where which file lies and its key stand in an index, and the index is in the copy, which only the owner opens. So who
# keeps a pack sees some packs of one size and neither how many files there are nor how big one is, and a file that was deleted can't be opened any more once
# the last copy that knew its key left, although its bytes may stay in a pack.

import contextlib, fcntl, grp, gzip, hashlib, http.client, json, os, platform, re, secrets, shutil, signal, ssl, subprocess, sys, tempfile, time, urllib.parse
from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

ETC = "/etc/ansekai"
STATE = "/var/lib/ansekai-release"        # Root's own folder, the server reads copies.json here for its alerts
OUT = "/var/backups/ansekai-out"          # The copies of this server, ansekai-backup makes them
KEPT = "/var/backups/ansekai-copies"      # The ones of others, a folder for each. Only root reaches it
INDEX = "/var/backups/ansekai/files.index.gz" # Which file of players lies in which pack, and what opens it. Only root reaches it, like the backups beside it
WROTE = "/var/backups/ansekai/files.accounts.json" # How many bytes of files each account brought into the copies of the last weeks
TOKEN = "/run/ansekai-copy.token"         # With it root reads the files of the server, only while it stands there
RELEASES = "/opt/ansekai/releases"
KNOWS_FILES = "/opt/ansekai/src/Ansekai/backend/migrations/224_life.sql" # In every release whose server gives its files away

HOUR, DAY, WEEK = 3600, 86400, 7 * 86400
NEWEST = 3                                # They stay however old they are: a clock that ran ahead or weeks without a new one leave these
DAYS, WEEKS = 14, 4                       # The first copy of each of the last days and weeks. The privacy text says how long something deleted stays in a copy: 4 weeks
SILENT = 26 * HOUR                        # Copies come once a night, one that is older is late
AHEAD = 600                               # Seconds the clock of another server may be ahead of this one
LIMIT = 2 << 30                           # Bytes for the copies of one server, or a tenth of the disk when that is less
EXTRA = 2                                 # Copies that stay above the limit, each new one takes the place of the oldest of them
SPARE = 3 << 30                           # Bytes that stay free, and a tenth of the disk and of its inodes: this server has a database of its own
JUMP = 1 << 20                            # A copy twice as big as the last one, or half, is told when it is more than this
SLOWEST = 256 << 10                       # Bytes a second: a server that sends a byte now and then keeps no other one waiting

PACK = 32 << 20                           # Bytes of a pack. One that breaks on its way is fetched again, so it isn't bigger
STEP = 1 << 20                            # The last pack is filled up to a whole number of these with nothing, its size says little about what is in it
FILES = 5 << 30                           # Bytes for the packs of one server, here and where they are kept, or a tenth of the disk when that is less
SPARE_HERE = 1 << 30                      # Bytes that stay free on the server that makes them
SHARE = 10                                # What an account writes anew in the weeks its copies are kept: what it has, and one of so many parts of the room
MOST_FILES = 1 << 20                      # Files a server may have before the rest is left out, the index of them is in memory
MOST_LIST = 1 << 24                       # Bytes of a list of packs
LINE = 75                                 # Bytes of a pack in that list at most

HOST = r"(?:[A-Za-z0-9][A-Za-z0-9.-]{0,252}|\[[0-9A-Fa-f:]{2,39}\])(?::[0-9]{1,5})?"
NAME = re.compile(rf"(?:https?://)?{HOST}")
ADDRESS = re.compile(rf"(https?)://({HOST})(/[!-~]*)?")
NUMBER = re.compile(r"[0-9]{10}")
PUBLIC = re.compile(r"[A-Za-z0-9+/]{59}=")  # An Ed25519 key as in a PEM file, without its first and last line
BACKUP_KEY = re.compile(r"age1pq1[0-9a-z]{100,4000}")
HASH = re.compile(r"[0-9a-f]{64}")
ACCOUNT = re.compile(r"[0-9a-f-]{36}")


class Wrong(Exception):
    """What a server gave isn't what it should be, the text says it to the owner"""


class Late(Exception):
    """It takes longer than it may"""


def fail(text):
    print(f"\033[31merror:\033[0m {text}", file=sys.stderr)
    sys.exit(1)


@contextlib.contextmanager
def within(seconds):
    # The whole of it, however the other side drips its bytes: a timeout of a socket begins again with each of them
    def late(*_):
        raise Late(f"no whole answer in {seconds} seconds")

    signal.signal(signal.SIGALRM, late)
    signal.alarm(seconds)
    try:
        yield
    finally:
        signal.alarm(0)


def read(path, most=1 << 20):
    try:
        with open(path, "rb") as file:
            return file.read(most)
    except OSError:
        return b""


def write(path, data, mode=0o600):
    # Whole or not at all, on the disk before it gets its name
    part = f"{path}.part"
    with contextlib.suppress(FileNotFoundError):
        os.unlink(part)
    with os.fdopen(os.open(part, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "wb") as file:
        file.write(data)
        file.flush()
        os.fchmod(file.fileno(), mode)
        os.fsync(file.fileno())
    os.replace(part, path)


# --- this server

def setting(name):
    lines = [line[len(name) + 1:] for line in read(f"{ETC}/ansekai.env").decode(errors="replace").splitlines() if line.startswith(f"{name}=")]
    return lines[-1] if lines else ""


def plain_http():
    # Only where the settings let the server do it too, on the machine of a developer or in a test
    return setting("ANSEKAI_INSECURE_NETWORK") == "true"


def database(question):
    # As the role of the server, never as postgres: these tables are the server's, a view in the place of one would run as a superuser. The password goes
    # in the environment, ps shows arguments to everybody. The answer is the server's too, it ends in time and has a size
    found = re.fullmatch(r"postgres(?:ql)?://([^:@/]+):([^@/%]*)@([^:/]+)(?::([0-9]+))?/([A-Za-z0-9_]+)", setting("DATABASE_URL"))
    if not found:
        return []
    user, password, host, port, name = found.groups()
    process = subprocess.Popen(["timeout", "30", "psql", "-X", "-tAF", "|", "-c", question], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, stdin=subprocess.DEVNULL,
                               env={"PATH": "/usr/bin:/bin", "PGUSER": user, "PGPASSWORD": password, "PGHOST": host, "PGPORT": port or "5432", "PGDATABASE": name,
                                    "PGCONNECT_TIMEOUT": "10"})
    answer = process.stdout.read(65536)
    process.stdout.close()
    return answer.decode(errors="replace").strip().split("|") if process.wait() == 0 else []


def own_name():
    # The name the others know it by. A server that isn't set up yet has the one install.sh gave it
    known = database("SELECT node_name FROM site_settings LIMIT 1")
    return next((name for name in (*known, setting("ANSEKAI_NODE_NAME")) if NAME.fullmatch(name)), "")


def network_key():
    # The key every member of the network has. The server locks it in its database with secret.key
    known = database("SELECT network_id, network_secret FROM site_settings LIMIT 1")
    if len(known) != 2 or not known[0]:
        raise Wrong("this server is in no network yet")
    network, secret = known
    if secret.startswith("enc1:"):
        try:
            raw = bytes.fromhex(secret[5:])
            secret = AESGCM(bytes.fromhex(read(f"{ETC}/secret.key").decode().strip())).decrypt(raw[:12], raw[12:], None).decode()
        except Exception:
            raise Wrong(f"the key of the network can't be opened with {ETC}/secret.key") from None
    if not re.fullmatch(r"[0-9A-Za-z_-]+", network) or not re.fullmatch(r"[0-9A-Za-z_-]+", secret):
        raise Wrong("the key of the network isn't one")
    return f"ansekai-net:{network}:{secret}"


def files_limit(folder):
    # For the packs of one server, of this one or of one it keeps the copies of. Root of this server says it, its own disk is what counts
    wanted = setting("ANSEKAI_COPY_FILES_MB")
    return int(wanted) << 20 if re.fullmatch(r"[0-9]{1,8}", wanted) else min(FILES, shutil.disk_usage(folder).total // 10)


def backup_keys(text):
    # The keys of the owner without comments, and the hash that says which ones a copy is locked for
    keys = [line.strip() for line in text.splitlines() if line.strip() and not line.startswith("#")]
    if not keys or not all(BACKUP_KEY.fullmatch(key) for key in keys):
        raise Wrong("that isn't a list of backup keys, each begins with age1pq1")
    return keys


def hash_of_keys():
    try:
        return hashlib.sha256("\n".join(backup_keys(read(f"{ETC}/backup.pub").decode(errors="replace"))).encode()).hexdigest()
    except Wrong:
        return ""


# --- whose copies are taken

def takes(text):
    # What root wrote. A line that can't be read ends all of it: a server that is left out by mistake would be missed on the day it is needed
    limit, servers = 0, []
    for line in text.splitlines():
        words = line.split()
        if not words or words[0].startswith("#"):
            continue
        if words[0] == "limit" and len(words) == 2 and re.fullmatch(r"[1-9][0-9]{0,6}", words[1]):
            limit = int(words[1]) << 20
            continue
        if len(words) not in (2, 3) or not NAME.fullmatch(words[0]) or not PUBLIC.fullmatch(words[1]) or len(words) == 3 and not ADDRESS.fullmatch(words[2]):
            raise Wrong(f"copy-takes has a line that can't be read: {line[:200]!r}")
        if any(word.startswith("http://") for word in words) and not plain_http():
            raise Wrong(f"copy-takes has an address without HTTPS: {line[:200]!r}")
        servers.append((words[0], words[1], words[2] if len(words) == 3 else ""))
    if len({folder_of(name) for name, _, _ in servers}) != len(servers) or len(servers) > 64:
        raise Wrong("copy-takes names a server twice, or more than 64")
    return limit, servers


def key_of(public):
    try:
        key = serialization.load_pem_public_key(f"-----BEGIN PUBLIC KEY-----\n{public}\n-----END PUBLIC KEY-----\n".encode())
    except ValueError:
        key = None
    if not isinstance(key, Ed25519PublicKey):
        raise Wrong("the key in copy-takes isn't one that signs")
    return key


# --- the copies that are here

def folder_of(server):
    # One folder for each name: a name can't leave its folder, and no two of them share one
    return f"{KEPT}/{urllib.parse.quote(server.split('://')[-1], safe='.-')}"


def copies_in(folder):
    # The whole ones as their numbers, with what is said about each: its signature held when it came, and only root writes here. One whose label the disk
    # lost is still a copy, its file may be good
    found = {}
    with contextlib.suppress(OSError):
        for name in os.listdir(folder):
            if name.endswith(".json") and NUMBER.fullmatch(name[:-5]) and all(os.path.isfile(f"{folder}/{name[:-5]}{ending}") for ending in (".age", ".json.sig")):
                label = {}
                with contextlib.suppress(ValueError):
                    label = json.loads(read(f"{folder}/{name}"))
                found[int(name[:-5])] = label if isinstance(label, dict) else {}
    return found


def extras(folder, held):
    return sorted(number for number in held if os.path.exists(f"{folder}/{number}.extra"))


def bytes_of(held, without=()):
    return sum(label.get("bytes", 0) for number, label in held.items() if number not in without)


def packs_of(folder, number):
    # The packs a copy names with their sizes, None when there is no list or one that can't be read
    return packs_in(f"{folder}/{number}.files")


def packs_in(path):
    packs = {}
    try:
        with open(path, "rb") as file:
            for line in file.read(MOST_LIST + 1).decode().splitlines():
                name, size = line.split(" ")
                if not HASH.fullmatch(name) or not re.fullmatch(r"[1-9][0-9]{0,8}", size) or int(size) > PACK:
                    return None
                packs[name] = int(size)
    except (OSError, ValueError):
        return None
    return packs


def here(folder):
    # The packs that lie in a folder, with their sizes. A name comes only after the last byte, so what has one is whole
    with contextlib.suppress(FileNotFoundError):
        return {entry.name: entry.stat().st_size for entry in os.scandir(f"{folder}/packs") if HASH.fullmatch(entry.name)}
    return {}


def lacks(folder, number, label):
    # How many packs of a copy aren't here, None for one that never had any
    if "files" not in label:
        return None
    packs, there = packs_of(folder, number), here(folder)
    return label.get("packs", 0) if packs is None else sum(1 for name, size in packs.items() if there.get(name) != size)


def drop_packs(folder, needed=()):
    # The packs no copy names any more go, and what a run that was cut off left. A list that can't be read may name any of them: then all of them stay
    numbers = [name[:-6] for name in os.listdir(folder) if name.endswith(".files") and NUMBER.fullmatch(name[:-6])]
    named = [packs_of(folder, number) for number in numbers]
    if None in named or not os.path.isdir(f"{folder}/packs"):
        return
    stay = set(needed).union(*named)
    for name in os.listdir(f"{folder}/packs"):
        if name not in stay:
            os.unlink(f"{folder}/packs/{name}")


def forget(folder, number):
    # The label first: what is left when this is cut off is no copy any more, and the next run takes it away
    for ending in (".json", ".json.sig", ".age", ".files", ".extra"):
        with contextlib.suppress(FileNotFoundError):
            os.unlink(f"{folder}/{number}{ending}")


def sweep(folder):
    # What a run that was cut off left
    whole = copies_in(folder)
    for name in os.listdir(folder):
        number = name.split(".")[0]
        if name.startswith(".part") or name.endswith(".part") or NUMBER.fullmatch(number) and int(number) not in whole:
            os.unlink(f"{folder}/{name}")


def too_old(numbers, now):
    # The ones to let go. A number is the second a copy was made in, only goes up and is never ahead of this clock, so a new copy can't push an older one
    # out of its day or its week. The clock itself is believed only as far as the copies go: one that jumps a year ahead makes none of them old
    if not numbers:
        return []
    now = min(now, max(numbers) + 2 * DAY)
    stay = set(sorted(numbers)[-NEWEST:])
    for length, most in ((DAY, DAYS), (WEEK, WEEKS)):
        first = {}
        for number in sorted(numbers):
            if now - number < length * most:
                first.setdefault(number // length, number)
        stay |= set(first.values())
    return [number for number in numbers if number not in stay]


def tidy(folder, most, now):
    # Old ones go, whatever comes of a new one: they may be the room it needs. The ones above the limit have no say in that, one of them would take the day
    # or the week of a good one. Where room came back the oldest of them is one of the others again
    held = copies_in(folder)
    above = extras(folder, held)
    for number in too_old([number for number in held if number not in above], now):
        forget(folder, number)
        del held[number]
    inside = bytes_of(held, above)
    while above and inside + held[above[0]].get("bytes", 0) <= most:
        inside += held[above[0]].get("bytes", 0)
        os.unlink(f"{folder}/{above.pop(0)}.extra")
    drop_packs(folder)
    return above


# --- asking another server

def call(address, path, key="", most=1 << 20):
    # No redirect is followed and no proxy asked: the key of the network goes to the server it is meant for and nowhere else
    scheme, host = ADDRESS.fullmatch(address).group(1, 2)
    if scheme == "http" and not plain_http():
        raise Wrong(f"{host} is asked over HTTPS only")
    connection = (http.client.HTTPSConnection(host, timeout=20, context=ssl.create_default_context()) if scheme == "https" else http.client.HTTPConnection(host, timeout=20))
    try:
        connection.request("GET", path, headers={"User-Agent": "ansekai-copies", **({"X-Ansekai-Network-Key": key} if key else {})})
        answer = connection.getresponse()
        return answer.status, answer.read(most + 1) if most else b"", connection, answer
    except BaseException:
        connection.close()
        raise


def ways_to(server):
    # Behind Cloudflare 443 lets nobody else in: the port of the game clients has the same routes, and the certificate of the same name
    address = server if "://" in server else f"https://{server}"
    return [address] if address.startswith("http://") or re.search(r":[0-9]+$", address) else [address, f"{address}:4443"]


def offered(server, key):
    # What the server says it has, each text with its signature, and the address that answered. Nothing of it is believed yet
    # Something else may answer on 443, like the site a name of the games leads to: then the other port is asked as well
    statuses, silent = [], None
    with within(60):
        for address in ways_to(server):
            try:
                status, body, connection, _ = call(address, "/api/network/copies", key, 65536)
                connection.close()
            except (OSError, http.client.HTTPException) as error:
                silent = error
                continue
            if status == 200:
                break
            statuses.append(status)
        else:
            if 404 in statuses:
                raise Wrong("it has no locked copies yet, it runs an older release")
            raise ConnectionError(f"it answers {statuses[-1]}") if statuses else silent
    if len(body) > 65536:
        raise ConnectionError("its list of copies is too long")
    try:
        copies = json.loads(body)["copies"]
        return address, [(copy["copy"].encode(), bytes.fromhex(copy["signature"])) for copy in copies[:8]]
    except (ValueError, KeyError, TypeError, AttributeError, RecursionError):
        raise Wrong("its list of copies can't be read") from None


def checked(server, public, text, signature, now):
    # The signature comes before anything else of it is looked at. A label is numbers and words: one that holds more is no label, whoever reads it later stumbles
    try:
        public.verify(signature, text)
    except InvalidSignature:
        raise Wrong("a copy isn't signed with its key. If that server wasn't set up again, somebody else is in it") from None
    try:
        label = json.loads(text)
        whole = all(type(label[name]) is int and 0 <= label[name] < 1 << 53 for name in ("number", "bytes"))
        good = whole and all(type(value) in (int, str) for value in label.values()) and NUMBER.fullmatch(str(label["number"])) and HASH.fullmatch(label["sha256"]) and label["bytes"] > 0 and type(label["server"]) is str
        # A server of an older release says nothing of files
        good = good and ("files" not in label or HASH.fullmatch(label["files"]) and type(label["list"]) is int and 0 <= label["list"] <= MOST_LIST and type(label["packs"]) is int)
    except (ValueError, KeyError, TypeError, RecursionError):
        good = False
    if not good:
        raise Wrong("what it says about a copy can't be read")
    # The lists of all copies that are kept are in memory at once: one that names more packs than there could be room for is none
    if label.get("list", 0) > files_limit(KEPT) // STEP * LINE:
        raise Wrong(f"copy {label['number']} names more packs with files of players than there is room for")
    if label["server"] != server:
        raise Wrong(f"it gives a copy of {label['server'][:100]!r}. When it got a new name, run restore.sh keys on your computer")
    if label["number"] > now + AHEAD:
        raise Wrong("a copy is from the future, look at the clocks of both servers")
    if label.get("keys") != hash_of_keys():
        raise Wrong("a copy is locked for other backup keys than the ones of this server, run restore.sh keys on your computer")
    return label


def download(address, key, path, part, size, sha256, what):
    # Something whose size and hash are known before, so nothing longer is read. It keeps the name of a part until the last byte fits
    digest, got = hashlib.sha256(), 0
    with within(60 + size // SLOWEST), open(part, "xb") as file:
        status, _, connection, answer = call(address, path, key, 0)
        try:
            if status != 200:
                raise ConnectionError(f"it answers {status} for {what}")
            length = answer.getheader("Content-Length")
            while piece := answer.read(min(1 << 20, size + 1 - got)):
                got += len(piece)
                if got > size:
                    break
                digest.update(piece)
                file.write(piece)
        finally:
            connection.close()
        file.flush()
        os.fsync(file.fileno())
    if got > size:
        raise Wrong(f"{what} is longer than it says")
    if got < size and length == str(size):
        raise ConnectionError(f"the line broke after {got} of {size} bytes of {what}")
    if got < size or digest.hexdigest() != sha256:
        raise Wrong(f"{what} isn't the one it signed, {got} of {size} bytes came")


def fetch(address, key, folder, label):
    # The copy itself, and before it has its name the list of its packs: a copy is never there without the list it was signed with
    number, size = label["number"], label["bytes"]
    part, listed = f"{folder}/.part.{number}", f"{folder}/.part.{number}.files"
    try:
        if "files" in label:
            download(address, key, f"/api/network/copies/files?number={number}", listed, label["list"], label["files"], f"the list of files of copy {number}")
            if packs_in(listed) is None:
                raise Wrong(f"the list of files of copy {number} can't be read")
        download(address, key, f"/api/network/copies/file?number={number}", part, size, label["sha256"], f"copy {number}")
        if "files" in label:
            os.replace(listed, f"{folder}/{number}.files")
        os.replace(part, f"{folder}/{number}.age")
    finally:
        for left in (part, listed):
            with contextlib.suppress(FileNotFoundError):
                os.unlink(left)


def fetch_packs(address, key, folder, number):
    # What a copy names and isn't here yet. What came before a cut stays, the next hour goes on behind it. What has room comes: a part of the files is worth more than none
    packs, there = packs_of(folder, number), here(folder)
    wanted = {name: size for name, size in (packs or {}).items() if there.get(name) != size}
    most, disk = files_limit(folder), shutil.disk_usage(folder)
    room, size, fits = min(most - sum(there.values()), disk.free - max(SPARE, disk.total // 10)), 0, {}
    for name, length in wanted.items():
        if size + length <= room:
            fits[name], size = length, size + length
    os.makedirs(f"{folder}/packs", mode=0o700, exist_ok=True)
    for name, length in fits.items():
        part = f"{folder}/packs/.part"
        with contextlib.suppress(FileNotFoundError):
            os.unlink(part)
        try:
            download(address, key, f"/api/network/copies/pack?name={name}", part, length, name, f"a pack of copy {number}")
            os.replace(part, f"{folder}/packs/{name}")
        finally:
            with contextlib.suppress(FileNotFoundError):
                os.unlink(part)
    print(f"{address}: {len(fits)} packs with files of players, {size / JUMP:.1f} MB")
    if len(fits) < len(wanted):
        raise Wrong(f"{len(wanted) - len(fits)} packs with files of players of copy {number}, {(sum(wanted.values()) - size) >> 20} MB, have no room here: there are {most >> 20} MB for them, and "
                    f"{disk.free >> 20} MB of this disk were free. The copy itself is here. ANSEKAI_COPY_FILES_MB in ansekai.env of this server gives them more")


def take(server, public, key, most, now):
    # Take the newest copy of a server when there is a new one. What is wrong comes back as a text: a bad copy beside a good one keeps the good one not away
    folder = folder_of(server)
    os.makedirs(folder, mode=0o700, exist_ok=True)
    sweep(folder)
    tidy(folder, most, now)
    held = copies_in(folder)
    newest, problem, labels = max(held, default=0), "", []

    address, copies = offered(server, key)
    for text, signature in copies:
        try:
            labels.append((checked(server, public, text, signature, now), text, signature))
        except Wrong as wrong:
            problem = problem or str(wrong)

    # Only the newest one counts, and only when it is newer than what is here: who gives an old one again gets nowhere
    label, text, signature = max(labels, key=lambda entry: entry[0]["number"], default=({"number": 0}, b"", b""))
    if label["number"] > newest:
        number, size = label["number"], label["bytes"]
        disk, files = shutil.disk_usage(folder), os.statvfs(folder)

        if size > most // 4:
            raise Wrong(f"copy {number} has {size >> 20} MB, more than a quarter of the {most >> 20} MB there are for that server")
        if disk.free - size < max(SPARE, disk.total // 10) or files.f_files and files.f_favail < files.f_files // 10:
            raise Wrong(f"this disk has no room for copy {number}, {disk.free >> 20} MB are free")

        fetch(address, key, folder, label)
        # Above the limit the old ones stay, and the new ones share a few places: a server full of rubbish can't push the good ones out
        above = extras(folder, held)
        if bytes_of(held, above) + size > most:
            write(f"{folder}/{number}.extra", b"")
        write(f"{folder}/{number}.json.sig", signature)
        write(f"{folder}/{number}.json", text)
        for old in above[:-(EXTRA - 1)]:
            forget(folder, old)

        if newest and "files" in held[newest] and "files" not in label:
            problem = problem or f"copy {number} has no files of players, the one before had them"
        before = held[newest].get("bytes", 0) if newest else 0
        if before and abs(size - before) > JUMP and not before // 2 <= size <= before * 2:
            problem = problem or f"copy {number} has {size / JUMP:.1f} MB, the one before had {before / JUMP:.1f} MB. Was something deleted, or written in bulk?"
        print(f"{server}: copy {number}, {size / JUMP:.1f} MB")

    if tidy(folder, most, now):
        problem = problem or f"its copies reached the {most >> 20} MB there are for them, of the ones above that only the last {EXTRA} stay"

    # The copy counts without its files as well, so they come after it: a copy of the database today is worth more than none
    held = copies_in(folder)
    if held and lacks(folder, max(held), held[max(held)]):
        try:
            fetch_packs(address, key, folder, max(held))
        except Wrong as wrong:
            problem = problem or str(wrong)
    return problem


def ring(address, bad):
    # The voice that doesn't pass any server of ours: silence there is the alarm, so a call says that a new copy is here and nothing else. The address
    # stands in a file of root alone, the server program can't say in its place that all is well
    scheme, host, path = ADDRESS.fullmatch(address).groups()
    path = path or "/"
    if bad and "?" in path:
        return False
    try:
        with within(20):
            status, _, connection, _ = call(f"{scheme}://{host}", path.rstrip("/") + "/fail" if bad else path, most=0)
            connection.close()
        return 200 <= status < 300
    except (OSError, http.client.HTTPException, Late, Wrong):
        return False


def take_all():
    if any(os.path.exists(f"{ETC}/{name}") for name in ("restoring", "moved")):
        print("this machine isn't the server now, it takes no copies")
        return 0
    os.makedirs(KEPT, mode=0o700, exist_ok=True)
    os.chmod(KEPT, 0o700)
    os.makedirs(f"{STATE}/locks", mode=0o700, exist_ok=True)
    lock = open(f"{STATE}/locks/copies", "w")
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        print("another run takes copies already")
        return 0

    status = f"{STATE}/copies.json"
    if not os.path.exists(f"{ETC}/copy-takes"):
        with contextlib.suppress(FileNotFoundError):
            os.unlink(status)
        return 0

    limit, servers = takes(read(f"{ETC}/copy-takes").decode(errors="replace"))
    most = limit or min(LIMIT, shutil.disk_usage(KEPT).total // 10)
    key, no_key = "", ""
    try:
        key = network_key()
    except Wrong as wrong:
        no_key = str(wrong)

    said = []
    for server, public, address in servers:
        folder, now, wrong = folder_of(server), int(time.time()), ""
        try:
            if no_key:
                raise ConnectionError(no_key)
            wrong = take(server, key_of(public), key, most, now)
        except Wrong as error:
            wrong = str(error)
        except (OSError, http.client.HTTPException, Late) as error:
            # A server that is away for a moment is no alarm, a day of that is one below
            print(f"{server}: {error or type(error).__name__}")
        except Exception as error:
            # Whatever one server gives, the ones after it have their turn
            wrong = f"its copy can't be taken, {type(error).__name__}: {str(error)[:200]}"

        os.makedirs(folder, mode=0o700, exist_ok=True)
        known = {}
        with contextlib.suppress(ValueError):
            known = json.loads(read(f"{folder}/state") or b"{}")
        known.setdefault("since", now)
        held = copies_in(folder)
        newest = max(held, default=0)
        missing = newest and lacks(folder, newest, held[newest])
        # When the newest copy that has all of its files came. Without them a copy doesn't count as one outside, and after a day not here either
        if newest and not missing:
            known["whole"] = newest
        fresh = newest > now - SILENT and not missing

        if wrong:
            print(f"{server}: {wrong}")
        # A new copy is told once, and again until the call came through. What is wrong is told every hour while it holds
        if address and wrong:
            ring(address, True)
        elif address and fresh and known.get("told") != newest and ring(address, False):
            known["told"] = newest
        write(f"{folder}/state", json.dumps(known).encode())

        if not wrong and missing and now - max(known.get("whole", 0), known["since"]) >= SILENT:
            wrong = f"{missing} packs with files of players of the newest one didn't come for more than a day"
        elif not wrong and not fresh and now - max(newest, known["since"]) >= SILENT:
            wrong = f"the newest one is {(now - newest) // HOUR} hours old" if newest else "none came yet"
        said.append({"server": server, "newest": newest, "problem": wrong})

    # Copies of a server that isn't named any more stay until root takes them away, nobody else would know that they are here
    write(status, json.dumps({"at": int(time.time()), "servers": said}).encode(), 0o644)
    return 1 if any(server["problem"] for server in said) else 0


# --- the files of players in the copies of this server

def files_of_server():
    # Every file in the store of the server as (bucket, key): (size, type, hash), whose it is, and a way to read one. Only one program may have the store open, and
    # that is the server: it gives them to whoever knows the token, which only stands there while this runs
    port = setting("ANSEKAI_PORT") or "4000"
    connection = http.client.HTTPConnection("127.0.0.1", int(port) if re.fullmatch(r"[0-9]{1,5}", port) else 4000, timeout=60)
    token = secrets.token_hex(32)
    with contextlib.suppress(FileNotFoundError):
        os.unlink(TOKEN)
    with os.fdopen(os.open(TOKEN, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), "w") as file:
        file.write(token)
        if os.geteuid() == 0:
            os.fchown(file.fileno(), 0, grp.getgrnam("ansekai").gr_gid)
            os.fchmod(file.fileno(), 0o640)

    def ask(path, **query):
        connection.request("GET", f"{path}?{urllib.parse.urlencode(query)}", headers={"Authorization": f"Bearer {token}"})
        answer = connection.getresponse()
        if answer.status == 200:
            return answer
        answer.read(65536)
        if answer.status == 404 and path == "/objects/bytes":
            raise Gone
        if answer.status == 404 and not os.path.exists(KNOWS_FILES):
            raise Older
        raise ConnectionError(f"it answers {answer.status} when it is asked for them")

    def pieces(file, size):
        # The bytes of a file as they come, and an error when they aren't as many as was said
        got = 0
        try:
            answer = ask("/objects/bytes", bucket=file[0], key=file[1])
            while piece := answer.read(1 << 20):
                got += len(piece)
                yield piece
            if got != size:
                raise ConnectionError(f"it gave {got} of {size} bytes of one")
        except Gone:
            raise
        except BaseException:
            # The next one begins on a connection of its own
            connection.close()
            raise

    files, accounts = {}, {}
    for bucket in ("files", "site"):
        after = None
        while after is None or after:
            page = json.loads(ask("/objects", bucket=bucket, after=after or "").read(1 << 24))
            for one in page["objects"]:
                files[bucket, one["key"]] = (int(one["size"]), str(one["type"]), str(one["sha256"]))
                accounts[bucket, one["key"]] = one["account"] if ACCOUNT.fullmatch(str(one.get("account"))) else ""
            # The server program has fewer rights than this, and a list of it without an end would take all of the memory
            if len(files) > 2 * MOST_FILES:
                raise ValueError(f"it names more than {2 * MOST_FILES} of them")
            after = page["next"]
    return files, accounts, pieces


def read_wrote(number):
    # What each account brought into the copies that may still be somewhere: account: {number of the copy: bytes}
    with contextlib.suppress(ValueError, AttributeError, TypeError):
        known = json.loads(read(WROTE, 1 << 28) or b"{}")
        return {account: still for account, each in known.items() if (still := {copy: int(size) for copy, size in each.items() if int(number) - int(copy) < WEEKS * WEEK})}
    return {}


def may_write(files, accounts, wrote):
    # How many bytes of new files each account may bring: what it has now and a part of the room, in the weeks its copies are kept. Without that one account that
    # deletes everything and writes it anew each day fills the room on every server, and the new files of all others are in no copy
    have = {}
    for file, account in accounts.items():
        have[account] = have.get(account, 0) + files[file][0]
    return {account: size + files_limit(OUT) // SHARE - sum(wrote.get(account, {}).values()) for account, size in have.items() if account}


def read_index():
    # Which file lies where: (bucket, key): [size, type, hash, parts], a part is [pack, where it begins, bytes, key]. None when it can't be read
    files = {}
    try:
        with gzip.open(INDEX, "rt", encoding="utf-8") as file:
            for line in file:
                bucket, key, *rest = json.loads(line)
                files[bucket, key] = rest
    except FileNotFoundError:
        return {}
    except (OSError, EOFError, ValueError, TypeError) as error:
        print(f"{INDEX} can't be read: {error}", file=sys.stderr)
        return None
    return files


def write_index(files):
    os.makedirs(os.path.dirname(INDEX), mode=0o700, exist_ok=True)
    part = f"{INDEX}.part"
    with os.fdopen(os.open(part, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600), "wb") as raw:
        with gzip.GzipFile(fileobj=raw, mode="wb", compresslevel=1, mtime=0) as file:
            for (bucket, key), rest in files.items():
                file.write(json.dumps([bucket, key, *rest], ensure_ascii=False).encode() + b"\n")
        raw.flush()
        os.fsync(raw.fileno())
    os.replace(part, INDEX)


def crypt(secret):
    # A key locks one part of one file and nothing else ever, so it needs no number beside it. What comes out is checked by the hash of the file and of the pack
    return Cipher(algorithms.AES(bytes.fromhex(secret)), modes.CTR(bytes(16)))


class Gone(Exception):
    """A file left the server between the list and its turn"""


class Older(Exception):
    """The release that runs is from before a server gave its files"""


class Packs:
    """Writes locked parts of files into packs behind each other, each pack gets the hash of its bytes as its name"""

    def __init__(self, folder):
        self.folder, self.file, self.made = folder, None, {}

    def add(self, pieces):
        # Lock the bytes that come, the result is where they lie. A file may begin in one pack and end in another one
        parts = []
        for piece in pieces:
            while piece:
                if self.file is None:
                    self.open()
                if not parts or parts[-1][0] != "":
                    secret = secrets.token_hex(32)
                    parts.append(["", self.size, 0, secret])
                    lock = crypt(secret).encryptor()
                now, piece = piece[:PACK - self.size], piece[PACK - self.size:]
                self.write(lock.update(now))
                parts[-1][2] += len(now)
                if self.size == PACK:
                    self.waiting.append(parts[-1])
                    self.close()
        if parts and parts[-1][0] == "":
            self.waiting.append(parts[-1])
        return parts

    def open(self):
        self.part = f"{self.folder}/.part"
        self.file, self.size, self.digest, self.waiting = open(self.part, "wb"), 0, hashlib.sha256(), []

    def write(self, data):
        self.file.write(data)
        self.digest.update(data)
        self.size += len(data)

    def close(self):
        # Filled up, on the disk, and only then named. The parts in it learn its name
        if self.file is None:
            return
        self.write(secrets.token_bytes(-self.size % STEP))
        self.file.flush()
        os.fsync(self.file.fileno())
        if os.geteuid() == 0:
            os.fchown(self.file.fileno(), 0, grp.getgrnam("ansekai").gr_gid)
        os.fchmod(self.file.fileno(), 0o640)
        self.file.close()
        name = self.digest.hexdigest()
        os.replace(self.part, f"{self.folder}/{name}")
        for part in self.waiting:
            part[0] = name
        self.made[name], self.file = self.size, None


def whole_pack(folder, name):
    # The bytes of a pack when they are still the ones it is named after
    data = read(f"{folder}/packs/{name}", PACK + 1)
    return data if hashlib.sha256(data).hexdigest() == name else b""


def lock_files(kept, files, pieces, room, may, whose):
    # Move what is left in packs that are mostly empty, and lock the files that are new. It changes kept and what each account may still write, the result is what is
    # wrong and what didn't fit. whose names the account of a file that no copy had before
    packs, problem, left, broken, waits = Packs(f"{OUT}/packs"), "", [], 0, {}
    new, used = sorted(files.keys() - kept.keys()), {}
    for rest in kept.values():
        for name, _, size, _ in rest[3]:
            used[name] = used.get(name, 0) + size

    try:
        # The last pack is one of these most nights: it fills up before another one begins. Alone and without anything new it stays
        thin = {name for name in used if used[name] < PACK // 2}
        moving = sum(used[name] for name in thin)
        if (new or len(thin) > 1) and room > moving + PACK:
            room, data = room - moving, ("", b"")
            for file, rest in sorted((entry for entry in kept.items() if entry[1][3]), key=lambda entry: entry[1][3][0][0]):
                if not any(part[0] in thin for part in rest[3]):
                    continue
                parts = []
                for name, begin, size, secret in rest[3]:
                    if name not in thin:
                        parts.append([name, begin, size, secret])
                        continue
                    if data[0] != name:
                        data = (name, whole_pack(OUT, name))
                    if not data[1]:
                        break
                    parts += packs.add([crypt(secret).decryptor().update(data[1][begin:begin + size])])
                if sum(part[2] for part in parts) == rest[0]:
                    kept[file] = [*rest[:3], parts]
                else:
                    # The disk changed that pack, the server still has the file
                    del kept[file]
                    new.append(file)

        for file in new:
            (size, kind, sha256), account = files[file], whose.get(file, "")
            if pieces is None or size + PACK > room or len(kept) >= MOST_FILES:
                left.append(size)
                continue
            if account and size > may[account]:
                waits.setdefault(account, []).append(size)
                continue
            digest = hashlib.sha256()

            def hashed():
                for piece in pieces(file, size):
                    digest.update(piece)
                    yield piece

            try:
                parts = packs.add(hashed())
            except Gone:
                continue
            except (ConnectionError, TimeoutError, http.client.HTTPException) as error:
                problem, broken = problem or f"the server doesn't give all files of players: {error or type(error).__name__}", broken + 1
                if broken > 20:
                    break
                continue
            if digest.hexdigest() != sha256:
                problem = "the bytes of a file of players aren't the ones the server took in, look at its disk"
                continue
            kept[file], room = [size, kind, sha256, parts], room - size
            if account:
                may[account] -= size
        packs.close()
    except OSError as error:
        problem = f"not all files of players are in it, a pack can't be written: {error}"
    if waits:
        account, sizes = max(waits.items(), key=lambda entry: sum(entry[1]))
        problem = (f"{len(sizes)} files of players with {sum(sizes) / JUMP:.1f} MB of the account {account} aren't in it{f', and some of {len(waits) - 1} more' if len(waits) > 1 else ''}: "
                   f"it wrote more in {WEEKS} weeks than what it has and a part of the room for all. ANSEKAI_COPY_FILES_MB in ansekai.env gives everybody more, here and on the servers that keep the copies")
    if left:
        problem = (f"{len(left)} files of players with {sum(left) / JUMP:.1f} MB aren't in it, there is room for {max(room, 0) >> 20} MB. ANSEKAI_COPY_FILES_MB in ansekai.env gives them "
                   "more, here and on the servers that keep the copies")
    return problem


def pack(number):
    # Lock the files that are new for the copy with this number, and write the list of all packs it needs. What is wrong is said in one line on stdout. The copy
    # is made either way: the database of tonight with the files of yesterday is worth more than none
    os.makedirs(f"{OUT}/packs", mode=0o750, exist_ok=True)
    if os.geteuid() == 0:
        os.chown(f"{OUT}/packs", 0, grp.getgrnam("ansekai").gr_gid)
        os.chmod(f"{OUT}/packs", 0o750)

    # Each pack is read once in sixteen days: one the disk changed goes, and its files are locked anew
    for name in here(OUT):
        if int(name[0], 16) == int(number) // DAY % 16 and not whole_pack(OUT, name):
            os.unlink(f"{OUT}/packs/{name}")
    there, before = here(OUT), read_index()
    problem = f"{INDEX} can't be read, every file of players is locked anew" if before is None else ""
    before = before or {}
    known = {file: rest for file, rest in before.items() if all(part[0] in there for part in rest[3])}
    drop_packs(OUT, {part[0] for rest in known.values() for part in rest[3]})

    try:
        try:
            files, accounts, pieces = files_of_server()
        except Older:
            # Its copy is one of that release then, without a word of files: a list that no server could fetch keeps the whole copy from being taken. Told once, every night
            # the same would be one more thing in the week something is wrong anyway
            if not os.path.exists(f"{STATE}/no-files"):
                write(f"{STATE}/no-files", b"")
                print("the files of players aren't, the release that runs here is from before they went along. Nobody is told of that again")
            return
        except (OSError, http.client.HTTPException, ValueError, KeyError, TypeError) as error:
            files, accounts, pieces = {file: tuple(rest[:3]) for file, rest in known.items()}, {}, None
            problem = f"the files of players in it are the ones of the last time, the server doesn't give them now: {error or type(error).__name__}"

        # A file that is gone from the server isn't in this copy, and nobody has its key from here on
        kept = {file: rest for file, rest in known.items() if files.get(file) == tuple(rest[:3])}
        # What lies there already counts, the last copies may need packs this one doesn't
        room = min(files_limit(OUT) - sum(here(OUT).values()), shutil.disk_usage(OUT).free - SPARE_HERE)
        # A file that was in the last copy isn't new, also when its pack has to be made again. Without that copy all of them are
        wrote = read_wrote(number) if before else {}
        may = may_write(files, accounts, wrote)
        had = dict(may)
        problem = lock_files(kept, files, pieces, room, may, {file: account for file, account in accounts.items() if file not in before}) or problem
        for account, left in may.items():
            if had[account] > left:
                wrote.setdefault(account, {})[str(number)] = had[account] - left
        write(WROTE, json.dumps(wrote).encode())
    finally:
        with contextlib.suppress(FileNotFoundError):
            os.unlink(TOKEN)

    # After an end in the middle a part may lie in a pack that never got its name: that file stays where it was before, or isn't in this copy
    there = here(OUT)
    good = lambda rest: rest[0] == sum(part[2] for part in rest[3]) and all(part[0] in there for part in rest[3])
    kept = {file: rest if good(rest) else known.get(file) for file, rest in kept.items()}
    kept = {file: rest for file, rest in kept.items() if rest and good(rest)}
    write_index(kept)
    with contextlib.suppress(FileNotFoundError):
        os.unlink(f"{STATE}/no-files")
    names = sorted({part[0] for rest in kept.values() for part in rest[3]})
    write(f"{OUT}/.part.{number}.files", "".join(f"{name} {there[name]}\n" for name in names).encode(), 0o640)
    if problem:
        print(problem)


def unpack(index, packs):
    # The files of a copy that is brought back, for ansekai --put-objects: a line that says which one, then its bytes. The copy may be of a server somebody was in:
    # a line that isn't one of an index ends it, and a file whose bytes aren't there is left out and told. The server checks the hash of each
    out, lost, number, data = sys.stdout.buffer, 0, 0, ("", b"")
    sizes = {entry.name: entry.stat().st_size for entry in os.scandir(packs)} if os.path.isdir(packs) else {}
    left = sum(sizes.values())
    with gzip.open(index, "rb") as lines:
        while line := lines.readline(1 << 22):
            try:
                bucket, key, size, kind, sha256, parts = json.loads(line)
                good = bucket in ("files", "site") and all(type(text) is str for text in (key, kind)) and type(size) is int and HASH.fullmatch(sha256)
                good = good and all(HASH.fullmatch(name) and HASH.fullmatch(secret) and type(begin) is int and type(length) is int and 0 <= begin <= PACK and 0 < length <= PACK
                                    for name, begin, length, secret in parts) and size == sum(part[2] for part in parts)
            except (ValueError, TypeError, RecursionError):
                good = False
            number += 1
            if not good or number > MOST_FILES:
                raise Wrong(f"line {number} of the index of files can't be read")

            if any(sizes.get(name, 0) < begin + length for name, begin, length, _ in parts):
                lost += 1
                continue
            # Each byte of a pack belongs to one file. Lines that name the same part again and again would fill the disk out of a few packs
            left -= size
            if left < 0:
                raise Wrong("the index names more bytes of files than its packs have")
            # Many files lie in the pack that was read last
            out.write(json.dumps({"bucket": bucket, "key": key, "type": kind, "size": size, "sha256": sha256}).encode() + b"\n")
            for name, begin, length, secret in parts:
                if data[0] != name:
                    data = (name, read(f"{packs}/{name}", PACK + 1))
                out.write(crypt(secret).decryptor().update(data[1][begin:begin + length]))
    out.flush()
    print(json.dumps({"files": number - lost, "lost": lost}), file=sys.stderr)


# --- what restore.sh and ansekai-backup ask

def print_who():
    public = "".join(line for line in read(f"{ETC}/backup-sign.pub").decode(errors="replace").splitlines() if not line.startswith("-----"))
    role = (database("SELECT role FROM site_settings LIMIT 1") or [""])[0]
    print(json.dumps({"server": own_name(), "role": role if role in ("main", "node") else "", "public": public, "keys": hash_of_keys()}))


def set_up():
    # Root says it over SSH, all of it is checked before the first file changes
    wanted = json.loads(sys.stdin.buffer.read(1 << 20))
    keys, given = backup_keys(wanted["keys"]), wanted["takes"]
    # The limit is set on the server itself, its disk is what counts
    given += "".join(f"{line}\n" for line in read(f"{ETC}/copy-takes").decode(errors="replace").splitlines() if re.fullmatch(r"limit [1-9][0-9]{0,6}", line))
    servers = takes(given)[1]
    write(f"{ETC}/backup.pub", ("\n".join(keys) + "\n").encode(), 0o644)
    if servers:
        write(f"{ETC}/copy-takes", given.encode(), 0o600)
    else:
        with contextlib.suppress(FileNotFoundError):
            os.unlink(f"{ETC}/copy-takes")


def every_copy():
    # Its own ones and the ones it keeps, as the name of the server they are of, their folder and their numbers
    yield own_name(), OUT, copies_in(OUT)
    with contextlib.suppress(FileNotFoundError):
        for name in sorted(os.listdir(KEPT)):
            held = copies_in(f"{KEPT}/{name}")
            if held:
                yield str(held[max(held)].get("server", "")), f"{KEPT}/{name}", held


def print_list():
    for server, folder, held in every_copy():
        for number in sorted(held, reverse=True):
            print(json.dumps({"server": server, "own": folder == OUT, "number": number, "copy": read(f"{folder}/{number}.json").decode(errors="replace"),
                              "signature": read(f"{folder}/{number}.json.sig").hex(), "lacks": lacks(folder, number, held[number])}))


def give(server, number, ending="age"):
    if not NUMBER.fullmatch(number):
        fail("a copy has a number of ten digits")
    for name, folder, held in every_copy():
        if name == server and int(number) in held and os.path.isfile(f"{folder}/{number}.{ending}"):
            with open(f"{folder}/{number}.{ending}", "rb") as file:
                shutil.copyfileobj(file, sys.stdout.buffer, 1 << 20)
            return
    fail("there is no such copy here")


def give_packs(server):
    # Many in one answer, in the order they were asked for: who asks knows their sizes and hashes. The first one that isn't here ends it
    folders = [folder for name, folder, _ in every_copy() if name == server]
    for line in sys.stdin.buffer.read(MOST_LIST).decode(errors="replace").split():
        found = next((f"{folder}/packs/{line}" for folder in folders if HASH.fullmatch(line) and os.path.isfile(f"{folder}/packs/{line}")), None)
        if not found:
            fail("a pack isn't here")
        with open(found, "rb") as file:
            shutil.copyfileobj(file, sys.stdout.buffer, 1 << 20)


def print_network():
    # What this server would say about the main and the others when one of them has to be brought back: who was taken out, who is heard now, and the highest number
    # of a main it knows with the paper of it. A server that stands still knows nothing of now
    text = "|".join(database("""SELECT json_build_object('name', s.node_name, 'role', s.role, 'network', s.network_id, 'out', (SELECT COALESCE(json_agg(name ORDER BY name), '[]') FROM network_removed),
        'members', (SELECT COALESCE(json_agg(json_build_object('name', name, 'role', role, 'alive', status = 'alive', 'heard', extract(epoch FROM last_seen)::bigint) ORDER BY name), '[]')
                    FROM network_members)) FROM site_settings s LIMIT 1"""))
    said = json.loads(text) if text else {}
    said |= {"runs": subprocess.run(["systemctl", "is-active", "--quiet", "ansekai-backend"]).returncode == 0, "now": int(time.time()), "office": None,
             "release": int(read(f"{STATE}/release", 20).decode(errors="replace").strip() or 0)}
    program = "/opt/ansekai/src/Ansekai/backend/build/ansekai"
    answer = subprocess.run(["runuser", "-u", "ansekai", "--", "timeout", "30", program, "--office"], capture_output=True, stdin=subprocess.DEVNULL, cwd="/")
    with contextlib.suppress(ValueError):
        # A release from before numbers doesn't know the question
        said["office"] = json.loads(answer.stdout[:65536]) if answer.returncode == 0 else None
    print(json.dumps(said))


def release_here():
    # The files of the release this server runs: its manifest, its signature and its package
    manifest = f"{os.path.dirname(RELEASES)}/current/manifest.json"
    name = json.loads(read(manifest) or b"{}").get("package", "")
    if not re.fullmatch(r"ansekai-[0-9A-Za-z][0-9A-Za-z._+-]{0,63}\.tar\.gz", name) or not os.path.isfile(f"{RELEASES}/{name}"):
        raise Wrong("the package of the release this server runs isn't here")
    return manifest, f"{RELEASES}/{name}"


def print_release():
    # Everything of it is checked with the root key by whoever asks
    manifest, package = release_here()
    keys = f"{ETC}/release-keys.json"
    print(json.dumps({"manifest": read(manifest).decode(errors="replace"), "signature": read(f"{manifest}.sig").hex(), "keys": read(keys).decode(errors="replace"),
                      "keysSignature": read(f"{keys}.sig").hex(), "bytes": os.path.getsize(package)}))


def give_package():
    with open(release_here()[1], "rb") as file:
        shutil.copyfileobj(file, sys.stdout.buffer, 1 << 20)


def print_status():
    if not os.path.exists(f"{ETC}/backup.pub"):
        print("There is no backup key, nothing leaves this server. On your computer: restore.sh keys")
    now = time.time()
    for server, folder, held in every_copy():
        if held:
            size = sum(label.get("bytes", 0) for label in held.values())
            packs = sum(here(folder).values())
            print(f"{server}{' (this server)' if folder == OUT else ''}: {len(held)} copies, {size / JUMP:.1f} MB, the newest is {(now - max(held)) / HOUR:.1f} hours old"
                  + (f", and {packs / JUMP:.1f} MB of files of players" if packs else ""))
    said = json.loads(read(f"{STATE}/copies.json") or b"{}")
    for server in said.get("servers", []):
        if server["problem"]:
            print(f"{server['server']}: {server['problem']}")


def label(number, size, locked=""):
    # What is said of a copy: inside of it, and beside it with the size and the hash of the locked file, so whoever keeps it can check it without opening
    # anything. What is known of the machine says which one to order when this one is gone
    system, disk = platform.freedesktop_os_release(), shutil.disk_usage("/")
    role = (database("SELECT role FROM site_settings LIMIT 1") or [""])[0]
    version = (database("SHOW server_version_num") or [""])[0]
    said = {"server": own_name(), "number": int(number), "role": role if role in ("main", "node") else "", "keys": hash_of_keys(),
            "release": read("/opt/ansekai/current/version", 100).decode(errors="replace").strip(), "system": f"{system.get('ID', '')} {system.get('VERSION_ID', '')}".strip(),
            "arch": platform.machine(), "cores": os.cpu_count() or 0, "memory": os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES"), "disk": disk.used,
            "postgres": int(version) // 10000 if version.isdigit() else 0, "database": int(size)}
    # The packs with its files of players: the hash of the list makes each of them part of what is signed. How many files there are only stands inside
    packs = packs_in(f"{OUT}/.part.{number}.files")
    if packs is not None:
        listed = read(f"{OUT}/.part.{number}.files", MOST_LIST)
        said |= {"files": hashlib.sha256(listed).hexdigest(), "list": len(listed), "packs": len(packs), "packed": sum(packs.values())}
        if not locked:
            said["players"] = len(read_index() or {})
    # The paper that makes another machine the main names the network. Every server of it knows that, so only the inside tells it
    if not locked:
        said["network"] = (database("SELECT network_id FROM site_settings LIMIT 1") or [""])[0]
    if locked:
        digest = hashlib.sha256()
        with open(locked, "rb") as file:
            while piece := file.read(1 << 20):
                digest.update(piece)
            said |= {"bytes": file.tell(), "sha256": digest.hexdigest()}
    print(json.dumps(said))


def main(command="", *rest):
    commands = {"": (take_all, 0), "status": (print_status, 0), "who": (print_who, 0), "set": (set_up, 0), "list": (print_list, 0), "give": (give, 2), "keys": (lambda: print(hash_of_keys()), 0),
                "give-files": (lambda server, number: give(server, number, "files"), 2), "give-packs": (give_packs, 1), "network": (print_network, 0), "release": (print_release, 0),
                "package": (give_package, 0), "pack": (pack, 1), "unpack": (unpack, 2)}
    if os.geteuid() != 0:
        fail("run as root")
    os.umask(0o077)
    try:
        if command == "label" and len(rest) in (2, 3):
            return label(*rest)
        if command not in commands or len(rest) != commands[command][1]:
            fail(f"unknown command {command}, the head of {sys.argv[0]} names them")
        return commands[command][0](*rest)
    except Wrong as wrong:
        fail(str(wrong))


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
