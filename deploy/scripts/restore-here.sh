#!/usr/bin/env bash
# The half of restore.sh that runs on a server, as root: it fills an empty machine with a server out of its locked copy, and it takes a server that lives
# off the machine it is on. restore.sh on the computer of the owner brings it here and calls it, nobody has to run it by hand
#
#   look                              what this machine is and what is on it, as JSON
#   doors <tcp ports> <udp ports>     answer on these ports until stdin ends, so somebody outside can see whether a firewall is in between
#   begin <id>                        take what restore.sh made of the copy, a tar on stdin
#   package <id>                      take the package of the release, on stdin
#   lacks <id> / packs <id>           name the packs with files of players that aren't here yet, and take them in that order on stdin
#   work <id> <what> [hours]          start one of the things below by itself, a lost SSH doesn't stop it
#   progress <id>                     how far that is, as JSON
#   halt <id>                         what was begun here ends, and nothing of it happens later
#   stay <id>                         a server that was taken off runs here again
#   join <id>                         a node that gave up its keys joins its network again, with the code on stdin
#   wipe <id>                         nothing of the server stays on this machine
#
# What work does:
#   install    the release and the settings are put in place, and nothing starts
#   finish     the database and the files go in, then the server starts
#   leave      the rooms end, the server stops for good, and one last copy is made of it
#   stop       the server stops for good
#
# Two folders say that this machine isn't the server now, and while one of them is there nothing of Ansekai starts here, whoever tries and after a power cut
# too: /etc/ansekai/restoring while a machine is filled, /etc/ansekai/moved once a server left. Each names the run it belongs to, so a step of another run or on
# the wrong machine changes nothing. Every step may be cut anywhere and begun again
#
# What is deleted here is always named in full: a path out of a variable that is empty for once would be the disk

set -euo pipefail

ETC=/etc/ansekai
NEW=$ETC/restoring                # What fills this machine: open settings, keys and the database. It goes before the server starts
LEFT=$ETC/moved
STATE=/var/lib/ansekai-release
RELEASES=/opt/ansekai/releases
PROGRAM=/opt/ansekai/src/Ansekai/backend/build/ansekai
COPIES=/usr/local/sbin/ansekai-copies
OUT=/var/backups/ansekai-out
INDEX=/var/backups/ansekai/files.index.gz
CADDY=/var/lib/caddy/.local/share/caddy
LOG=$STATE/restore.log
END=$STATE/restore.exit
DONE=$STATE/restored.json         # What came of it, once the folder is gone
UNIT=ansekai-moving
WATCHED=$STATE/watched            # restore.sh looked how far it is
PATIENCE=300                      # Seconds a server without rooms waits for somebody who looks on, then it takes rooms again
TIMERS=(ansekai-certs.timer ansekai-backup.timer ansekai-copies.timer ansekai-os-check.timer ansekai-firewall.timer ansekai-release-take.path)

say() { printf '\n== %s\n' "$*"; }
fail() { printf 'error: %s\n' "$*" >&2; exit 1; }

# A value of the JSON file a folder names its run with, nothing when it isn't there
field() { python3 -I -c 'import json, sys; value = json.load(open(sys.argv[1])).get(sys.argv[2]); print("" if value is None else value)' "$1" "$2" 2>/dev/null || true; }

# Write stdin to a file of root whole, on the disk before it has its name
put() {
    local part=$1.part
    (umask 077 && cat >"$part") && chmod "${2:-600}" "$part" && chown "${3:-root:root}" "$part" && sync "$part" && mv -T "$part" "$1"
}

# This run and no other: the folder that is here names it
filling() { [[ -d $NEW && $(field "$NEW/restore.json" id) == "$1" ]]; }
left() { [[ -d $LEFT && $(field "$LEFT/move.json" id) == "$1" ]]; }

# The two folders go out of their names in one step, a cut after that leaves nothing that counts
drop_filling() {
    rm -rf /etc/ansekai/restoring.gone
    [[ ! -d $NEW ]] || { mv -T "$NEW" /etc/ansekai/restoring.gone && sync "$ETC"; }
    rm -rf /etc/ansekai/restoring.gone
}
drop_left() {
    rm -rf /etc/ansekai/moved.gone
    [[ ! -d $LEFT ]] || { mv -T "$LEFT" /etc/ansekai/moved.gone && sync "$ETC"; }
    rm -rf /etc/ansekai/moved.gone
}

env_of() { sed -n "s|^$1=||p" "$ETC/ansekai.env" 2>/dev/null | tail -n 1; }
port_of() { local port; port=$(env_of "$1"); [[ $port =~ ^[0-9]{1,5}$ ]] && echo "$port" || echo "$2"; }

# As the role of the server, never as postgres: what comes back out of a copy is the server's, and somebody may have been in it. A view in the place of a table would
# run as a superuser
as_server() {
    local url database=$1
    shift
    url=$(env_of DATABASE_URL)
    [[ $url =~ ^postgresql://ansekai:([^@/]+)@127\.0\.0\.1:([0-9]+)/ansekai$ ]] || fail "DATABASE_URL in $ETC/ansekai.env isn't the one install.sh wrote"
    PGPASSWORD=${BASH_REMATCH[1]} PGHOST=127.0.0.1 PGPORT=${BASH_REMATCH[2]} PGUSER=ansekai PGDATABASE=$database PGCONNECT_TIMEOUT=10 runuser -u ansekai -- "$@"
}
as_postgres() { (cd / && runuser -u postgres -- "$@"); }
ask() { as_server "${2:-ansekai}" psql -X -q -tA -v ON_ERROR_STOP=1 -c "$1" </dev/null; }

look() {
    local joins
    joins=$(as_server ansekai timeout 20 psql -X -q -tA -c "SELECT NOT setup_done AND role = 'node' FROM site_settings" </dev/null 2>/dev/null | head -c 10 || true)
    python3 -I - "$ETC" "$joins" <<'EOF'
import json, os, platform, shutil, subprocess, sys, time
etc, joins = sys.argv[1:]
system = platform.freedesktop_os_release()

def run(*command):
    try:
        return subprocess.run(command, capture_output=True, text=True, errors="replace", timeout=20, cwd="/").stdout.strip()
    except (OSError, subprocess.TimeoutExpired):
        return ""

def about(path):
    try:
        with open(path) as file:
            value = json.load(file)
        return {name: value.get(name) for name in ("id", "kind", "name", "to", "copy", "address", "at", "package", "until")} if isinstance(value, dict) else {}
    except (OSError, ValueError):
        return None

def text(path):
    try:
        with open(path, errors="replace") as file:
            return file.read(1 << 16)
    except OSError:
        return ""

there = [path for path in ("/opt/ansekai", "/var/lib/ansekai", f"{etc}/ansekai.env", f"{etc}/secret.key", "/etc/systemd/system/ansekai-backend.service") if os.path.exists(path)]
if os.path.isdir("/var/lib/postgresql") and run("runuser", "-u", "postgres", "--", "psql", "-tAc", "SELECT 1 FROM pg_database WHERE datname = 'ansekai'") == "1":
    there.append("the database ansekai")
conf = dict(line.partition("=")[::2] for line in text(f"{etc}/install.conf").splitlines())
taken = [line.split() for line in run("ss", "-Hltnp").splitlines()]
print(json.dumps({
    "system": f"{system.get('ID', '')} {system.get('VERSION_ID', '')}".strip(), "arch": platform.machine(), "cores": os.cpu_count() or 0, "kernel": platform.release(),
    "memory": os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES"), "free": shutil.disk_usage("/").free, "at": time.time(), "systemd": os.path.isdir("/run/systemd/system"),
    "there": there, "ports": sorted({int(words[3].rsplit(":", 1)[1]) for words in taken if len(words) > 3 and words[3].rsplit(":", 1)[1].isdigit() and not {"caddy", "postgres"} & set(" ".join(words[5:]).split('"'))}),
    "filling": about(f"{etc}/restoring/restore.json"), "left": about(f"{etc}/moved/move.json"), "filled": about("/var/lib/ansekai-release/restored.json"),
    "step": text(f"{etc}/restoring/step").strip(), "package": (about(f"{etc}/restoring/release.json") or {}).get("package"), "last": text(f"{etc}/moved/last").strip(),
    # Which names have to lead to this very machine, and which ones to Cloudflare in front of it
    "names": [conf[name] for name in ("domain", "game_domain", "docs") if conf.get(name) and (name == "game_domain" or conf.get("cloudflare") != "true")],
    "behind": [conf[name] for name in ("domain", "docs") if conf.get(name) and conf.get("cloudflare") == "true"], "tls": conf.get("tls_port", ""),
    # A server that leaves and until when its rooms have time, and a node that gave up its keys and waits for a code
    "leaving": about("/var/lib/ansekai-release/leaving.json") if subprocess.run(["systemctl", "is-active", "--quiet", "ansekai-moving"]).returncode == 0 else None,
    "joins": joins.strip() == "t",
    "runs": subprocess.run(["systemctl", "is-active", "--quiet", "ansekai-backend"]).returncode == 0}))
EOF
}

# Until stdin ends: restore.sh holds it open while it knocks. The program comes as an argument for that
doors() {
    python3 -I -c '
import select, socket, sys, time
tcp, udp = ([int(port) for port in ports.split(",") if port] for ports in sys.argv[1:])
listening = {}
for kind, ports in ((socket.SOCK_STREAM, tcp), (socket.SOCK_DGRAM, udp)):
    for port in ports:
        one = socket.socket(socket.AF_INET, kind)
        one.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        try:
            one.bind(("0.0.0.0", port))
            if kind == socket.SOCK_STREAM:
                one.listen(16)
            listening[one] = kind
        except OSError:
            pass
print("ready", flush=True)
ending = time.monotonic() + 120
while (left := ending - time.monotonic()) > 0:
    for one in select.select([sys.stdin, *listening], [], [], left)[0]:
        if one is sys.stdin:
            sys.exit(0)
        try:
            if listening[one] == socket.SOCK_STREAM:
                other, _ = one.accept()
                other.sendall(b"ansekai")
                other.close()
            else:
                _, address = one.recvfrom(100)
                one.sendto(b"ansekai", address)
        except OSError:
            pass
' "$1" "$2"
}

begin() {
    local id=$1
    [[ ! -d $NEW ]] || filling "$id" || fail "this machine is being filled with $(field "$NEW/restore.json" name) by another run"
    [[ ! -d $LEFT ]] || fail "$(field "$LEFT/move.json" name) left this machine, it is no empty one"
    rm -rf /etc/ansekai/restoring.new /etc/ansekai/restoring.gone
    mkdir -p "$ETC"
    mkdir -m 700 /etc/ansekai/restoring.new
    tar -x -C /etc/ansekai/restoring.new --no-same-owner --no-same-permissions || fail "what restore.sh sent broke on the way, run it again"
    [[ $(field /etc/ansekai/restoring.new/restore.json id) == "$id" ]] || fail "that belongs to another run"
    # A second time with the last copy of a server that moves: how far this machine is stays known
    if [[ -d $NEW ]]; then
        [[ ! -f $NEW/step ]] || cp -p "$NEW/step" /etc/ansekai/restoring.new/step
        mv -T "$NEW" /etc/ansekai/restoring.gone
    fi
    sync -f /etc/ansekai/restoring.new
    mv -T /etc/ansekai/restoring.new "$NEW"
    sync "$ETC"
    rm -rf /etc/ansekai/restoring.gone
}

manifest_of() { echo "$RELEASES/release-$(field "$NEW/release.json" sequence).json"; }
is_package() { [[ -f $1 && $(sha256sum "$1" | cut -d' ' -f1) == "$(field "$NEW/release.json" sha256)" ]]; }

package() {
    local name part=/opt/ansekai/releases/.restoring.part
    filling "$1" || fail "this machine isn't being filled by this run"
    name=$(field "$NEW/release.json" package)
    [[ $name =~ ^ansekai-[0-9A-Za-z][0-9A-Za-z._+-]{0,63}\.tar\.gz$ ]] || fail "the release names no package"
    mkdir -p "$RELEASES"
    # What is here whole isn't read again, who sends it hears a closed pipe and asks what is here
    ! is_package "$RELEASES/$name" || return 0
    cat >"$part"
    is_package "$part" || fail "the package of the release broke on the way, run this again"
    sync "$part"
    mv -T "$part" "$RELEASES/$name"
}

# The packs the copy names that don't lie here whole, in the order of its list. What is here already isn't sent again
lacks() {
    filling "$1" || fail "this machine isn't being filled by this run"
    [[ -f $NEW/files.list ]] || return 0
    python3 -I - "$NEW/files.list" "$OUT/packs" <<'EOF'
import os, sys
for line in open(sys.argv[1]):
    name, size = line.split()
    path = f"{sys.argv[2]}/{name}"
    if not os.path.isfile(path) or os.path.getsize(path) != int(size):
        print(name, size)
EOF
}

packs() {
    local wanted
    mkdir -p "$OUT/packs"
    wanted=$(lacks "$1")
    # The program comes as an argument, stdin has the packs
    python3 -I -c '
import hashlib, os, sys
folder = sys.argv[1]
for line in sys.argv[2].splitlines():
    name, size = line.split()
    digest, left = hashlib.sha256(), int(size)
    with open(f"{folder}/.part", "wb") as file:
        while left and (piece := sys.stdin.buffer.read(min(1 << 20, left))):
            digest.update(piece)
            file.write(piece)
            left -= len(piece)
        file.flush()
        os.fsync(file.fileno())
    # The next server that has it is asked for this one, what came before it stays
    if left or digest.hexdigest() != name:
        os.unlink(f"{folder}/.part")
        sys.exit("a pack broke on the way")
    os.replace(f"{folder}/.part", f"{folder}/{name}")
' "$OUT/packs" "$wanted"
}

step() { put "$NEW/step" <<<"$1"; }

# --- filling a machine

# The settings of the copy, which restore.sh wrote anew with the names it knows. What belongs to this machine stays: the password of its database, its ports and
# names, and the secret between Caddy and the server
settings() {
    local password
    if [[ ! -f $ETC/ansekai.env ]]; then
        password=$(openssl rand -hex 24)
        python3 -I -c 'import sys; sys.stdout.write(open(sys.argv[1]).read().replace("@PASSWORD@", sys.stdin.read().strip()))' "$NEW/ansekai.env" <<<"$password" | put "$ETC/ansekai.env"
    else
        python3 -I - "$NEW/ansekai.env" "$ETC/ansekai.env" <<'EOF' | put "$ETC/ansekai.env"
import sys
stay = ("DATABASE_URL", "ANSEKAI_PUBLIC_URL", "ANSEKAI_NODE_NAME", "ANSEKAI_PORT", "ANSEKAI_TLS_PORT", "ANSEKAI_TCP_PORT", "ANSEKAI_UDP_PORT", "ANSEKAI_FRONTEND_SECRET", "ANSEKAI_SETUP_TOKEN")
here = {line.split("=", 1)[0]: line for line in open(sys.argv[2]) if line.split("=", 1)[0] in stay}
for line in open(sys.argv[1]):
    sys.stdout.write(here.pop(line.split("=", 1)[0], line))
sys.stdout.writelines(here.values())
EOF
    fi
    put "$ETC/secret.key" <"$NEW/etc/secret.key"
    # The group comes with the install
    ! getent group ansekai >/dev/null || { chown root:ansekai "$ETC/ansekai.env" "$ETC/secret.key" && chmod 640 "$ETC/ansekai.env" "$ETC/secret.key"; }
    # Without it install.sh makes a new one, and restore.sh tells the others
    [[ ! -f $NEW/etc/backup-sign.key ]] || put "$ETC/backup-sign.key" <"$NEW/etc/backup-sign.key"
}

# The site answers over HTTPS the moment its name leads here, before Caddy could get a certificate of its own. The folder is Caddy's, so its files are written
# with the rights of that user
certificates() {
    [[ -d $NEW/certificates ]] || return 0
    (cd / && runuser -u caddy -- mkdir -p "$CADDY")
    tar -c -C "$NEW" --owner=0 --group=0 certificates | (cd / && runuser -u caddy -- tar -x -C "$CADDY" --no-same-owner)
}

install_it() {
    local manifest file
    local -a options=()
    filling "$1" || fail "this machine isn't being filled by this run"
    [[ $(cat "$NEW/step" 2>/dev/null || true) != installed ]] || { echo "the release is installed already"; return 0; }

    say "Packages"
    export DEBIAN_FRONTEND=noninteractive
    # A new machine looks for its own updates right after its first start
    for file in $(seq 1 40); do
        ! apt-get -o DPkg::Lock::Timeout=600 update -q || break
        ((file < 40)) || fail "the packages of the system can't be reached, look at the network of this machine"
        sleep 15
    done
    # What the steps before install.sh need: a small image may lack them
    apt-get -o DPkg::Lock::Timeout=600 install -y -q caddy openssl curl ca-certificates xz-utils

    say "The release and what proves it"
    # An empty machine never saw a release and would take any old one with a true signature: the numbers of now come first
    mkdir -p "$STATE" "$RELEASES"
    put "$ETC/root.pub" 644 <"$NEW/root.pub"
    bash "$NEW/release.sh" keys "$NEW/release-keys.json" "$NEW/release-keys.json.sig"
    field "$NEW/release.json" sequence | put "$STATE/release" 644
    field "$NEW/release-keys.json" sequence | put "$STATE/keys" 644
    manifest=$(manifest_of)
    for file in .sig ""; do put "$manifest$file" 644 <"$NEW/release.json$file"; done
    bash "$NEW/release.sh" verify "$manifest"
    # An older one starts the server on an empty database right after the install
    (($(tar -xzOf "$RELEASES/$(field "$manifest" package)" ./src/Ansekai/deploy/install.sh | grep -c "ETC/restoring") > 0)) ||
        fail "release $(field "$manifest" version) is from before servers could be brought back like this. Update one server that still runs and begin again, or set this one up by hand"

    say "Settings and certificates"
    settings
    certificates

    say "Install"
    mapfile -t options <"$NEW/options"
    bash "$NEW/release.sh" install "$manifest" --now -- "${options[@]}"
    settings
    [[ ! -f $NEW/backup.pub ]] || put "$ETC/backup.pub" 644 <"$NEW/backup.pub"
    ! systemctl is-active --quiet ansekai-backend || fail "the server started although this machine is being filled, stop it: systemctl stop ansekai-backend"
    step installed
}

# Beside the empty database of the install, and in its place only once all of it is there
database() {
    local name counts table
    say "The database"
    systemctl is-active --quiet postgresql || systemctl start postgresql
    as_postgres psql -X -q -v ON_ERROR_STOP=1 -c "SET client_min_messages = error" -c "DROP DATABASE IF EXISTS ansekai_restored WITH (FORCE)" -c "CREATE DATABASE ansekai_restored OWNER ansekai ENCODING 'UTF8' TEMPLATE template0"
    as_server ansekai_restored pg_restore --no-owner --no-privileges --exit-on-error -d ansekai_restored <"$NEW/ansekai.dump"

    name=$(ask "SELECT node_name FROM site_settings LIMIT 1" ansekai_restored)
    [[ $name == "$(field "$NEW/restore.json" name)" ]] || fail "the database in the copy is the one of another server"
    counts=""
    for table in users:accounts games:games players:players player_data:"values of players" storage_files:files; do
        name=$(ask "SELECT count(*) FROM ${table%%:*}" ansekai_restored 2>/dev/null || true)
        [[ ! $name =~ ^[0-9]+$ ]] || counts+="${counts:+, }$name ${table#*:}"
    done
    echo "$counts"

    as_postgres psql -X -q -v ON_ERROR_STOP=1 -c "SET client_min_messages = error" -c "DROP DATABASE IF EXISTS ansekai WITH (FORCE)" -c "ALTER DATABASE ansekai_restored RENAME TO ansekai"
    # The release may be newer than the one the copy was made with
    bash /opt/ansekai/current/src/Ansekai/deploy/scripts/migrate.sh /opt/ansekai/current
}

files() {
    [[ -f $NEW/files.index.gz ]] || { echo "the copy has no files of players"; return 0; }
    say "The files of players"
    install -d -o root -g ansekai -m 750 "$OUT" "$OUT/packs"
    # They stay here as they are: the next copy of this server names them again, and nobody has to fetch them once more
    find "$OUT/packs" -type f ! -name '.*' -exec chown root:ansekai {} + -exec chmod 640 {} +
    install -d -m 700 "$(dirname "$INDEX")"
    put "$INDEX" <"$NEW/files.index.gz"
    (cd / && "$COPIES" unpack "$INDEX" "$OUT/packs" 2>"$NEW/unpacked" | runuser -u ansekai -- "$PROGRAM" --put-objects) >"$NEW/stored" || fail "the files don't go into the store: $(tail -n 1 "$NEW/unpacked")"
    echo "$(tail -n 1 "$NEW/unpacked") $(tail -n 1 "$NEW/stored")"
}

finish_it() {
    local number name said
    # The folder went and the server didn't start, or its check was cut: only the end is left to do
    if [[ ! -d $NEW && $(field "$DONE" id) == "$1" ]]; then
        start_it
        return
    fi
    filling "$1" || fail "this machine isn't being filled by this run"
    [[ $(cat "$NEW/step" 2>/dev/null || true) == installed ]] || fail "the release isn't installed yet"
    [[ -s $NEW/ansekai.dump ]] || fail "the database didn't come yet"
    ! systemctl is-active --quiet ansekai-backend || fail "a server runs here"

    settings
    certificates
    database
    files

    say "Before the first start"
    # The program runs as its own user and reads what the owner decided. The rest of the folder stays closed to it
    chgrp ansekai "$NEW"
    chmod 750 "$NEW"
    for name in restore.json paper.json paper.json.sig paper.key; do [[ ! -f $NEW/$name ]] || { chgrp ansekai "$NEW/$name" && chmod 640 "$NEW/$name"; }; done
    said=$(cd / && runuser -u ansekai -- "$PROGRAM" --after-restore) || { echo "$said"; fail "the server can't prepare its first start, the line above says why"; }
    tail -n 1 <<<"$said" >"$NEW/after"

    # The nodes take no release with a lower number than the last one they saw
    if [[ -s $NEW/release.sequence ]]; then
        number=$(<"$NEW/release.sequence")
        [[ $number =~ ^[0-9]{1,15}$ ]] || fail "release.sequence isn't a number"
        put "$ETC/release.sequence" 644 <<<"$number"
    fi

    python3 -I - "$NEW" <<'EOF' | put "$DONE"
import json, sys
new = sys.argv[1]
def last(name):
    try:
        return json.loads(open(f"{new}/{name}").read().strip().splitlines()[-1])
    except (OSError, ValueError, IndexError):
        return {}
print(json.dumps(json.load(open(f"{new}/restore.json")) | {"after": last("after"), "files": last("unpacked") | last("stored")}))
EOF
    start_it
}

start_it() {
    local unit
    say "Start"
    drop_filling
    # The check of a release that was put in place and never ran, install.sh left it to this
    /usr/local/sbin/ansekai-release confirm || fail "the server doesn't answer, see journalctl -u ansekai-backend on this machine. Once that is mended run restore.sh again, it begins right here"
    for unit in "${TIMERS[@]}"; do systemctl start "$unit" 2>/dev/null || true; done
    echo "the server answers"
}

# --- leaving a machine

# From here on nothing starts on this machine, whatever comes: the folder first, then the server
set_aside() {
    local id=$1 name=$2 to=$3 try unit
    if ! left "$id"; then
        [[ ! -d $LEFT ]] || fail "this server left this machine with another run"
        rm -rf /etc/ansekai/moved.new
        mkdir -m 755 /etc/ansekai/moved.new
        python3 -I -c 'import json, sys, time; print(json.dumps({"id": sys.argv[1], "name": sys.argv[2], "to": sys.argv[3], "at": int(time.time())}))' "$id" "$name" "$to" |
            put /etc/ansekai/moved.new/move.json 644
        sync -f /etc/ansekai/moved.new
        mv -T /etc/ansekai/moved.new "$LEFT"
        sync "$ETC"
    fi
    for unit in "${TIMERS[@]}"; do systemctl stop "$unit" 2>/dev/null || true; done
    for unit in ansekai-release-take ansekai-release-confirm ansekai-copies ansekai-backup ansekai-panel ansekai-docs ansekai-backend; do systemctl stop "$unit.service" 2>/dev/null || true; done
    for try in $(seq 1 60); do
        ! systemctl is-active --quiet ansekai-backend || { sleep 1; continue; }
        [[ -n $(pgrep -u ansekai -f "^$PROGRAM\$" || true) ]] || return 0
        sleep 1
    done
    fail "the server doesn't stop"
}

why=""                            # What leave says when it couldn't

# What leave could not do is undone: a server that stands still for nothing is worse than one that didn't move. Who ends well takes this trap away before, so whoever
# comes here didn't, also with a 0: that is what Bash says when it is stopped or the machine goes down
came_to_nothing() {
    local code=$?
    trap '' TERM HUP # systemd asks a second time once the first process of the unit is gone, and this has to get through
    trap - EXIT
    ((code != 0)) || { code=1; why="it was stopped"; }
    systemctl stop ansekai-objects.service 2>/dev/null || true
    if [[ -d $LEFT ]]; then
        echo "nothing was moved, the server starts here again"
        (stay_here "$1") || true
    else
        /usr/local/sbin/ansekai-release undrain || true
    fi
    printf 'error: %s. Nothing was moved, the server runs here as before. Run restore.sh once more when that is mended\n' "${why:-the lines above say what went wrong}"
    exit "$code"
}

leave() {
    local id=$1 name to hours=$2 try port answer release
    name=$(field "$STATE/leaving.json" name) to=$(field "$STATE/leaving.json" to)
    [[ $(field "$STATE/leaving.json" id) == "$id" && -n $name ]] || fail "nobody said where this server goes"

    # Neither an update of its own nor the one of a rollout comes in between
    install -d -m 700 "$STATE/locks"
    exec 8>"$STATE/locks/install"
    flock -w 3600 8 || fail "an install runs on this server and doesn't end, run this again after it"
    # shellcheck disable=SC2064
    trap "came_to_nothing $id" EXIT

    # The new machine has the release this one ran when it was prepared, and an older program on a newer database breaks it
    release=$(field "$STATE/leaving.json" release)
    [[ $release == "$(head -n 1 /opt/ansekai/current/version 2>/dev/null)" ]] ||
        { why="this server got another release since the new machine was prepared. Take the move back with --back and begin it again"; exit 1; }

    if ! left "$id" && [[ $hours != now ]]; then
        say "Its rooms end"
        /usr/local/sbin/ansekai-release drain "$hours" 8>&-
    fi

    # Only the computer of the owner can bring the last copy to the new machine. While it sleeps the server would stand still for nobody, for as long as that takes. So
    # somebody has to look on now, after the last room
    rm -f "$WATCHED"
    for ((try = 0; try <= PATIENCE; try += 2)); do
        ! left "$id" && [[ ! -e $WATCHED ]] || break
        ((try < PATIENCE)) || { why="nobody looked on when its rooms had ended: the computer with restore.sh slept or lost its line"; exit 1; }
        sleep 2
    done

    say "The server stops here"
    [[ -s $STATE/stopped ]] || date +%s | put "$STATE/stopped"
    set_aside "$id" "$name" "$to" 8>&-

    # Nothing can change any more, so this copy has everything. Its files are given by the program of the server alone, without the server
    say "The last copy"
    systemctl reset-failed ansekai-objects.service 2>/dev/null || true
    systemctl is-active --quiet ansekai-objects.service ||
        systemd-run --unit=ansekai-objects --collect --quiet -p User=ansekai -p Group=ansekai -p EnvironmentFile="$ETC/ansekai.env" "$PROGRAM" --objects 8>&-
    port=$(port_of ANSEKAI_PORT 4000)
    for try in $(seq 1 60); do
        answer=$(curl -s -o /dev/null -w '%{http_code}' --max-time 2 "http://127.0.0.1:$port/objects" || true)
        [[ $answer != 404 ]] || break
        ((try < 60)) || { why="the files of players can't be read"; exit 1; }
        sleep 1
    done
    ANSEKAI_LAST_COPY=yes /usr/local/sbin/ansekai-backup 8>&- ||
        { why="the last copy isn't whole: $(python3 -I -c 'import json; said = json.load(open("/var/lib/ansekai-release/backup.json")); print(said["message"] or said["copy"])')"; exit 1; }
    systemctl stop ansekai-objects.service 2>/dev/null || true
    find "$OUT" -maxdepth 1 -name '[0-9]*.json' -printf '%f\n' | sort | tail -n 1 | cut -d. -f1 | put "$LEFT/last" 644
    trap - EXIT
    echo "copy $(<"$LEFT/last") has everything this server had"
}

# The machine a server left has it again. From the moment it left the other one may have run, then its database is as old as one out of a copy: the main tells it
# every account anew, stops games that were deleted since and names the ones that only the other machine has
stay_here() {
    local at
    left "$1" || fail "this server didn't leave this machine with this run"
    at=$(field "$LEFT/move.json" at)
    # The one it went to may have started already: whichever is asked by the name of the server from here on, this one is the later life of it
    systemctl is-active --quiet postgresql || systemctl start postgresql
    ask "UPDATE site_settings SET life = GREATEST(life + 1, $(date +%s))" >/dev/null || echo "its life can't be written down, look at PostgreSQL"
    [[ ${2:-} != again || ! $at =~ ^[0-9]{1,12}$ ]] || ask "UPDATE office.here SET came_back = $at, copy_at = $at" >/dev/null || echo "the main can't be told that it came back, look at PostgreSQL"
    drop_left
    runs_here
}

runs_here() {
    local unit
    rm -f /var/lib/ansekai-release/leaving.json /var/lib/ansekai-release/stopped
    /usr/local/sbin/ansekai-release undrain || true
    systemctl daemon-reload
    for unit in ansekai-backend ansekai-panel ansekai-docs; do
        ! systemctl is-enabled --quiet "$unit" 2>/dev/null || { systemctl reset-failed "$unit" 2>/dev/null || true; systemctl start "$unit"; }
    done
    for unit in "${TIMERS[@]}"; do systemctl start "$unit" 2>/dev/null || true; done
    /usr/local/sbin/ansekai-release health || fail "the server doesn't answer, see journalctl -u ansekai-backend on this machine"
    echo "the server runs here again"
}

# A step that waits for the last rooms would stop this server long after somebody took the move back. What leave began it takes back itself when it is stopped
halt() {
    systemctl stop "$UNIT.service" 2>/dev/null || true
    ! systemctl is-active --quiet "$UNIT" || fail "$UNIT doesn't stop"
    left "$1" || /usr/local/sbin/ansekai-release undrain
}

stay() {
    halt "$1"
    if left "$1"; then stay_here "$1" again; else runs_here; fi
}

# The setup page does the same: this machine alone may ask for it, with the secret of its own pages and the code only root reads
join() {
    local code name
    name=$(field "$DONE" name)
    [[ $(field "$DONE" id) == "$1" && -n $name ]] || fail "this machine wasn't filled by this run"
    read -r code
    CODE=$code TOKEN=$(env_of ANSEKAI_SETUP_TOKEN) SECRET=$(env_of ANSEKAI_FRONTEND_SECRET) python3 -I - "$(port_of ANSEKAI_PORT 4000)" "$name" "$(ask "SELECT region FROM site_settings")" "$(ask "SELECT language FROM site_settings")" <<'EOF'
import json, os, sys, urllib.error, urllib.request
port, name, region, language = sys.argv[1:]
body = {"role": "node", "code": os.environ["CODE"].strip(), "name": name, "region": region or "Europe", "language": language or "en", "token": os.environ["TOKEN"]}
asked = urllib.request.Request(f"http://127.0.0.1:{port}/api/setup", json.dumps(body).encode(), {"Content-Type": "application/json", "X-Ansekai-Frontend": os.environ["SECRET"], "X-Ansekai-Client": "127.0.0.1"})
try:
    urllib.request.urlopen(asked, timeout=60).read()
    print(f"{name} is in the network again")
except urllib.error.HTTPError as error:
    sys.exit(f"the server says {error.code}: {error.read(500).decode(errors='replace')}")
except OSError as error:
    sys.exit(f"the server doesn't answer: {error}")
EOF
}

wipe() {
    [[ -d $ETC || -d /opt/ansekai ]] || { echo "nothing of the server is on this machine"; return 0; }
    # A step that still runs would go on beside this and could start the server in the middle of it
    systemctl stop "$UNIT.service" 2>/dev/null || true
    left "$1" || filling "$1" || fail "the server on this machine doesn't belong to this run, nothing was deleted"
    ! systemctl is-active --quiet ansekai-backend || fail "a server runs here, nothing was deleted"
    # uninstall.sh deletes the folder it comes from, so a copy of it runs
    if [[ -f /opt/ansekai/src/Ansekai/deploy/uninstall.sh ]]; then
        install -m 700 /opt/ansekai/src/Ansekai/deploy/uninstall.sh /run/ansekai-uninstall.sh
        bash /run/ansekai-uninstall.sh --purge --yes
        rm -f /run/ansekai-uninstall.sh
    fi
    rm -rf /etc/ansekai /var/lib/ansekai-release /var/backups/ansekai-out /opt/ansekai /var/lib/caddy/.local/share/caddy/certificates /var/lib/caddy/.local/share/caddy/acme \
        /root/ansekai-restore
    # What was deleted leaves the disk as well where the disk can do that
    fstrim -a 2>/dev/null || true
    echo "nothing of the server is left here"
}

# --- running by itself

work() {
    local id=$1 what=$2 hours=${3:-now} until=0 before
    [[ $what =~ ^(install|finish|leave|stop)$ && $hours =~ ^(now|[0-9]{1,3})$ ]] || fail "work doesn't know $what $hours"
    mkdir -p "$STATE"
    [[ $hours == now ]] || until=$(($(date +%s) + 10#$hours * 3600))
    if systemctl is-active --quiet "$UNIT"; then
        # Somebody gives the rooms less time than before: it begins anew with that. Once the server left it goes on
        before=$(field "$STATE/leaving.json" until)
        [[ $what == leave && $before =~ ^[0-9]+$ ]] && ((until < before)) && ! left "$id" || { echo "it is at work already"; return 0; }
        systemctl stop "$UNIT"
    fi
    # Where the server goes and which one it is, restore.sh says it on stdin
    if [[ $what == leave || $what == stop ]]; then
        python3 -I -c 'import json, sys; print(json.dumps(json.load(sys.stdin) | {"until": int(sys.argv[1])}))' "$until" | put "$STATE/leaving.json"
    fi
    systemctl reset-failed "$UNIT" 2>/dev/null || true
    rm -f /var/lib/ansekai-release/restore.exit
    install -m 600 /dev/null "$LOG"
    # shellcheck disable=SC2016
    systemd-run --unit="$UNIT" --collect --quiet bash -c 'bash "$0" by-itself "$@" >/var/lib/ansekai-release/restore.log 2>&1; echo $? >/var/lib/ansekai-release/restore.exit' \
        "$(readlink -f "$0")" "$id" "$what" "$hours"
}

by_itself() {
    case "$2" in
        install) install_it "$1" ;;
        finish) finish_it "$1" ;;
        leave) leave "$1" "$3" ;;
        stop) set_aside "$1" "$(field "$STATE/leaving.json" name)" "$(field "$STATE/leaving.json" to)" ;;
    esac
}

progress() {
    touch "$WATCHED"
    python3 -I - "$LOG" "$END" "$DONE" "$LEFT/last" "$STATE/stopped" "$(systemctl is-active "$UNIT" 2>/dev/null || true)" "$1" \
        "$(runuser -u ansekai -- timeout 5 head -c 4096 /var/lib/ansekai/update/status.json 2>/dev/null || true)" <<'EOF'
import json, os, sys
log, end, done, last, stopped, unit, run, rooms = sys.argv[1:]

def text(path, most=1 << 16):
    try:
        with open(path, errors="replace") as file:
            return file.read(most)
    except OSError:
        return ""

def value(source):
    try:
        found = json.loads(source)
        return found if isinstance(found, dict) else {}
    except ValueError:
        return {}

lines = []
if os.path.exists(log):
    with open(log, "rb") as file:
        file.seek(max(0, os.path.getsize(log) - 8192))
        lines = [line for line in file.read().decode(errors="replace").splitlines() if line.strip()]
came = value(text(done))
print(json.dumps({"running": unit in ("active", "activating"), "exit": text(end).strip(), "step": next((line[3:] for line in reversed(lines) if line.startswith("== ")), ""), "lines": lines[-6:],
                  "rooms": value(rooms).get("rooms"), "came": came if came.get("id") == run else None, "last": text(last).strip(), "stopped": text(stopped).strip()}))
EOF
}

[[ $EUID -eq 0 ]] || fail "run as root"
# The one of a system: what apt and install.sh make here has to be readable for the users the server and its pages run as. Every secret has its mode of its own
umask 022
cd /
command=${1:-}
[[ $command == look || $command == doors || ${2:-} =~ ^[0-9a-f]{16}$ ]] || fail "restore.sh on the computer of the owner calls this"
case "$command" in
    look) look ;;
    doors) [[ ${2:-}${3:-} =~ ^[0-9,]+$ ]] || fail "doors takes ports"; doors "$2" "$3" ;;
    begin) begin "$2" ;;
    package) package "$2" ;;
    lacks) lacks "$2" ;;
    packs) packs "$2" ;;
    work) work "${@:2}" ;;
    by-itself) by_itself "${@:2}" ;;
    progress) progress "$2" ;;
    halt) halt "$2" ;;
    stay) stay "$2" ;;
    join) join "$2" ;;
    wipe) wipe "$2" ;;
    *) fail "unknown command $command" ;;
esac
