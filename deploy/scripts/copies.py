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
#
# For ansekai-backup:
#   ansekai-copies keys                      the hash of the backup keys, nothing when there are none
#   ansekai-copies label <number> <bytes of the database> [locked file]
#
# What stands in copy-takes, a line for each server, written by restore.sh keys:
#   limit <MB>                               more than 2 GB or a tenth of the disk for the copies of one server, whichever is less
#   <name of the server> <its key> [address] the address is called when a new copy came and left alone otherwise: a service like Healthchecks.io
#                                            tells the owner of a day without a call. With /fail behind it, it hears at once what is wrong
#
# Whoever sends something here is believed nothing: a server that was broken into has its key, so good copies never leave for new ones. They leave by
# their age alone. A limit stops what comes, it deletes nothing.

import contextlib, fcntl, hashlib, http.client, json, os, platform, re, shutil, signal, ssl, subprocess, sys, tempfile, time, urllib.parse
from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

ETC = "/etc/ansekai"
STATE = "/var/lib/ansekai-release"        # Root's own folder, the server reads copies.json here for its alerts
OUT = "/var/backups/ansekai-out"          # The copies of this server, ansekai-backup makes them
KEPT = "/var/backups/ansekai-copies"      # The ones of others, a folder for each. Only root reaches it

HOUR, DAY, WEEK = 3600, 86400, 7 * 86400
NEWEST = 3                                # They stay however old they are: a clock that ran ahead or weeks without a new one leave these
DAYS, WEEKS = 14, 8                       # The first copy of each of the last days and weeks
SILENT = 26 * HOUR                        # Copies come once a night, one that is older is late
AHEAD = 600                               # Seconds the clock of another server may be ahead of this one
LIMIT = 2 << 30                           # Bytes for the copies of one server, or a tenth of the disk when that is less
EXTRA = 2                                 # Copies that stay above the limit, each new one takes the place of the oldest of them
SPARE = 3 << 30                           # Bytes that stay free, and a tenth of the disk and of its inodes: this server has a database of its own
JUMP = 1 << 20                            # A copy twice as big as the last one, or half, is told when it is more than this
SLOWEST = 256 << 10                       # Bytes a second: a server that sends a byte now and then keeps no other one waiting

HOST = r"(?:[A-Za-z0-9][A-Za-z0-9.-]{0,252}|\[[0-9A-Fa-f:]{2,39}\])(?::[0-9]{1,5})?"
NAME = re.compile(rf"(?:https?://)?{HOST}")
ADDRESS = re.compile(rf"(https?)://({HOST})(/[!-~]*)?")
NUMBER = re.compile(r"[0-9]{10}")
PUBLIC = re.compile(r"[A-Za-z0-9+/]{59}=")  # An Ed25519 key as in a PEM file, without its first and last line
BACKUP_KEY = re.compile(r"age1pq1[0-9a-z]{100,4000}")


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


def forget(folder, number):
    # The label first: what is left when this is cut off is no copy any more, and the next run takes it away
    for ending in (".json", ".json.sig", ".age", ".extra"):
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
        good = whole and all(type(value) in (int, str) for value in label.values()) and NUMBER.fullmatch(str(label["number"])) and re.fullmatch(r"[0-9a-f]{64}", label["sha256"]) and label["bytes"] > 0 and type(label["server"]) is str
    except (ValueError, KeyError, TypeError, RecursionError):
        good = False
    if not good:
        raise Wrong("what it says about a copy can't be read")
    if label["server"] != server:
        raise Wrong(f"it gives a copy of {label['server'][:100]!r}. When it got a new name, run restore.sh keys on your computer")
    if label["number"] > now + AHEAD:
        raise Wrong("a copy is from the future, look at the clocks of both servers")
    if label.get("keys") != hash_of_keys():
        raise Wrong("a copy is locked for other backup keys than the ones of this server, run restore.sh keys on your computer")
    return label


def fetch(address, key, folder, label):
    # The size is known before, so nothing longer is read. A name comes only after the last byte fits its hash
    number, size = label["number"], label["bytes"]
    part = f"{folder}/.part.{number}"
    digest, got = hashlib.sha256(), 0
    try:
        with within(60 + size // SLOWEST), open(part, "xb") as file:
            status, _, connection, answer = call(address, f"/api/network/copies/file?number={number}", key, 0)
            try:
                if status != 200:
                    raise ConnectionError(f"it answers {status} for copy {number}")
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
            raise Wrong(f"copy {number} is longer than it says")
        if got < size and length == str(size):
            raise ConnectionError(f"the line broke after {got} of {size} bytes of copy {number}")
        if got < size or digest.hexdigest() != label["sha256"]:
            raise Wrong(f"copy {number} isn't the one it signed, {got} of {size} bytes came")
        os.replace(part, f"{folder}/{number}.age")
    finally:
        with contextlib.suppress(FileNotFoundError):
            os.unlink(part)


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

        before = held[newest].get("bytes", 0) if newest else 0
        if before and abs(size - before) > JUMP and not before // 2 <= size <= before * 2:
            problem = problem or f"copy {number} has {size / JUMP:.1f} MB, the one before had {before / JUMP:.1f} MB. Was something deleted, or written in bulk?"
        print(f"{server}: copy {number}, {size / JUMP:.1f} MB")

    if tidy(folder, most, now):
        problem = problem or f"its copies reached the {most >> 20} MB there are for them, of the ones above that only the last {EXTRA} stay"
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
        newest = max(copies_in(folder), default=0)
        fresh = newest > now - SILENT

        if wrong:
            print(f"{server}: {wrong}")
        # A new copy is told once, and again until the call came through. What is wrong is told every hour while it holds
        if address and wrong:
            ring(address, True)
        elif address and fresh and known.get("told") != newest and ring(address, False):
            known["told"] = newest
        write(f"{folder}/state", json.dumps(known).encode())

        if not wrong and not fresh and now - max(newest, known["since"]) >= SILENT:
            wrong = f"the newest one is {(now - newest) // HOUR} hours old" if newest else "none came yet"
        said.append({"server": server, "newest": newest, "problem": wrong})

    # Copies of a server that isn't named any more stay until root takes them away, nobody else would know that they are here
    write(status, json.dumps({"at": int(time.time()), "servers": said}).encode(), 0o644)
    return 1 if any(server["problem"] for server in said) else 0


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
                              "signature": read(f"{folder}/{number}.json.sig").hex()}))


def give(server, number):
    if not NUMBER.fullmatch(number):
        fail("a copy has a number of ten digits")
    for name, folder, held in every_copy():
        if name == server and int(number) in held:
            with open(f"{folder}/{number}.age", "rb") as file:
                shutil.copyfileobj(file, sys.stdout.buffer, 1 << 20)
            return
    fail("there is no such copy here")


def print_status():
    if not os.path.exists(f"{ETC}/backup.pub"):
        print("There is no backup key, nothing leaves this server. On your computer: restore.sh keys")
    now = time.time()
    for server, folder, held in every_copy():
        if held:
            size = sum(label.get("bytes", 0) for label in held.values())
            print(f"{server}{' (this server)' if folder == OUT else ''}: {len(held)} copies, {size / JUMP:.1f} MB, the newest is {(now - max(held)) / HOUR:.1f} hours old")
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
    if locked:
        digest = hashlib.sha256()
        with open(locked, "rb") as file:
            while piece := file.read(1 << 20):
                digest.update(piece)
            said |= {"bytes": file.tell(), "sha256": digest.hexdigest()}
    print(json.dumps(said))


def main(command="", *rest):
    commands = {"": (take_all, 0), "status": (print_status, 0), "who": (print_who, 0), "set": (set_up, 0), "list": (print_list, 0), "give": (give, 2), "keys": (lambda: print(hash_of_keys()), 0)}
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
