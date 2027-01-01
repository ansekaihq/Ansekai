#!/usr/bin/env bash
# Releases of Ansekai: the main builds once in a Debian 13 container, signs the package, and every server installs it without building
#
#   release.sh build <folder with Ansekai, Tsunagi, Kura and Docs>   on the main: build in the container and pack a signed release
#   release.sh keys <keys.json> <keys.json.sig>                       on the main: take a list of release keys signed with the root key
#   release.sh announce [version]                                     on the main: a new manifest for a release that is there, a rollback
#   release.sh verify <manifest>                                      on any server: check a release before it is installed
#   release.sh apply <manifest> [--no-restart]                        on any server: install a release, the last one comes back if it fails
#   release.sh rollback                                               on any server: back to the release before
#   release.sh health                                                 on any server: whether the server and the panel answer
#   release.sh confirm                                                on any server: check a release that was installed, the last one comes back if it fails
#   release.sh update [--boot | --now | --approved]                   on a node: take the release of the network, from the main or a member
#   release.sh install <manifest> [--now] [-- options of install.sh]  on any server: let its rooms end, then install the release; ship.sh runs it
#   release.sh take                                                   on a node: take the release the rollout of the main asked for
#   release.sh drain [hours] / undrain                                on any server: no new rooms and wait until its rooms ended, 24 hours at most
#
# A server that runs lets its rooms end before it installs: it takes no new rooms, empty ones close after ten minutes with their stop,
# the rest at the deadline, which the admin can bring closer. --now installs at once, for a fix that can't wait; the rooms still run stop.
#
# Trust has two levels. The root key stays on the computer of the owner (release-keys.sh), it only signs the list of release keys.
# The release key stays on the main and signs every manifest. A server only holds root.pub: it checks the list with it, then the
# manifest with a key of the list, then the package with the sha256 of the manifest. Sequences only go up, so an old list or an old
# release signed when its key was still good can't be brought back; a rollback is a new manifest with a higher sequence.
#
# A release that is put in place is on trial until the server and the panel answered on it, a new one and one this server goes back to alike: the file
# trying is there before the switch and goes after the check. Whatever stops this in between, a power cut too, the next start of the server finishes the
# trial: it stays, or another one that answered here comes back. Only a release that answered on the main is given to the nodes, and what a server says
# it runs comes from the folder it runs from.
#
# A release that answered keeps a mark of it in its folder (answered), and only such a one is what a failed install goes back to: one that was put in
# place and never checked is no way back, however it got there.
#
# A release is more than its files: units, scripts and settings around the server come with it, and only its install.sh brings those. So every way
# here ends in install.sh, a start too, and the file system says which release they are from. What a cut left half done is installed once more.

set -euo pipefail

ROOT=/opt/ansekai
RELEASES=$(readlink -m $ROOT/releases) # /opt or this folder may be a link, the path of a program that runs is the real one
NODES=$ROOT/nodes            # Each Node.js whole in a folder of its version, node leads to the one the release that is current was built for
WORK=$ROOT/build             # The tree the container builds in, with its caches
ETC=/etc/ansekai
STATE=/var/lib/ansekai-release   # Root keeps what it installed apart, the server can't write here or roll it back
LOCKS=$STATE/locks               # Root's alone: whoever can open a lock file can hold its lock
OLD_STATE=/var/lib/ansekai/release
UPDATE=/var/lib/ansekai/update    # The server reads a request for an update here and tells how many rooms it has left
CONF=$ETC/install.conf
# Named by its digest, so what the tag points at tomorrow builds nothing here; the packages in it are the newest of apt either way
IMAGE=docker.io/library/debian:13@sha256:db311a288aef4e4e0a3c2c1de9a948150774c7a16ac449fc117c899faff8902c
MAX_PACKAGE=1073741824           # Bytes, a member that gives more than a package ever has fills no disk
KEEP=/run/ansekai-keep-release    # The next start of the server looks for no release, like after a renewed certificate

say() { printf '\n\033[1m== %s\033[0m\n' "$*"; }
fail() { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

# Run something whose failure isn't the end of this script, the outcome comes in a variable. Never as if something, something || or something &&: bash
# goes on after every error inside of a function that is called like that, and what comes next works with what isn't there
outcome=0
attempt() {
    set +e
    (set -e; "$@")
    outcome=$?
    set -e
}

# Python runs with -I everywhere here: without it a json.py in the folder root happens to stand in would be loaded instead of its own

# A field of a JSON file, empty when it isn't there
field() { python3 -I -c 'import json, sys; value = json.load(open(sys.argv[1])).get(sys.argv[2], ""); print(value)' "$1" "$2"; }

# A whole number of a JSON file, it fails on anything else: what goes into (( )) can't carry code like a[$(command)] nor wrap around there
count() { python3 -I -c 'import json, sys; value = json.load(open(sys.argv[1])).get(sys.argv[2]); whole = type(value) is int and 0 <= value < 1 << 53; whole and print(value); sys.exit(0 if whole else 1)' "$1" "$2"; }

# The start of a file in a folder the server writes, nothing when it isn't a plain file: a link isn't followed and a FIFO isn't waited for,
# whatever the server puts there and whenever
server_file() {
    python3 -I -c '
import os, stat, sys
path, size = sys.argv[1], int(sys.argv[2])
try:
    folder = os.open(os.path.dirname(path), os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    file = os.open(os.path.basename(path), os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=folder)
    if stat.S_ISREG(os.fstat(file).st_mode):
        sys.stdout.buffer.write(os.read(file, size))
except OSError:
    pass
' "$1" "${2:-4096}"
}

# A secret of site_settings, the server locks them with AES-256-GCM under $ETC/secret.key; a plain one from before the lock is as it is
unlock() {
    [[ $1 == enc1:* ]] || { printf '%s' "$1"; return 0; }
    python3 -I - "$ETC/secret.key" "${1#enc1:}" <<'EOF'
import sys
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
key = bytes.fromhex(open(sys.argv[1]).read().strip())
raw = bytes.fromhex(sys.argv[2])
print(AESGCM(key).decrypt(raw[:12], raw[12:], None).decode(), end="")
EOF
}

key_id() { openssl pkey -pubin -in "$1" -outform DER | sha256sum | cut -c1-16; }

# What this server saw last, a whole number: the value goes into (( )), where a[$(command)] would run as root
# A power cut may leave the file of an older release.sh empty, then what this server has says what it saw
seen() {
    local value
    value=$(cat "$STATE/$1" 2>/dev/null || echo 0)

    if [[ -z $value ]]; then
        [[ $1 == keys ]] && value=$(count "$ETC/release-keys.json" sequence || echo 0) || { value=$(running); value=${value%% *}; }
    fi

    [[ $value =~ ^[0-9]{1,18}$ ]] || fail "$STATE/$1 isn't a whole number"
    echo "$value"
}

# Delete something another user owns and may still write to: files that come and go meanwhile, or a tree without an end, are an error of rm and stop
# nothing of root here
# Before the server starts there is less time, systemd waits two minutes for all of that
AWAY=60
clear_away() { timeout "$AWAY" rm -rf -- "${1:?}" 2>/dev/null || true; }

# Write a file of root whole: after a power cut or on a full disk it holds the old text or the new one, never half of one
record() {
    local path=$1
    shift
    { printf '%s\n' "$*" >"$path.part" && chmod 644 "$path.part" && sync "$path.part" && mv -T "$path.part" "$path"; } || { rm -f "$path.part"; return 1; }
}

# A manifest and its signature in another folder, whole as well
place() {
    local file
    for file in "" .sig; do
        { cp "$1$file" "$2$file.part" && chmod 644 "$2$file.part" && sync "$2$file.part" && mv -T "$2$file.part" "$2$file"; } || { rm -f "$2$file.part"; return 1; }
    done
}

# A name that leads to a file and its signature beside it, each turned with one rename. Who reads the two follows the name first and takes the
# signature beside what it finds, so whatever stops this in between, a text and a signature are of one another
lead() {
    local name=$1 file
    for file in .sig ""; do
        ln -sfn "$(basename "$2")$file" "$name$file.next" && mv -T "$name$file.next" "$name$file" || return 1
    done
}

# One install at a time. Who holds the lock looks after its release itself, the scripts it starts know that it does. A program that runs as another
# user is started without the lock (8>&-): what holds an open file holds its lock
lock() {
    [[ -z ${ANSEKAI_INSTALL_LOCK:-} ]] || return 0
    install -d -m 700 "$LOCKS"
    exec 8>"$LOCKS/install"
    flock "$@" 8 || return 1
    export ANSEKAI_INSTALL_LOCK=1
}

# The release this server runs as its sequence and its version, "0 " when it runs none: the folder says which, its manifest which number the main gave
# it last. A folder an older release.sh unpacked has no manifest, the one of the state counts for it when it names the same version
running() {
    local version manifest sequence=""
    version=$(head -n 1 "$ROOT/current/version" 2>/dev/null || true)

    for manifest in "$ROOT/current/manifest.json" "$STATE/manifest.json"; do
        [[ -n $version && -z $sequence && -f $manifest ]] || continue
        [[ "$(field "$manifest" version 2>/dev/null || true)" != "$version" ]] || sequence=$(count "$manifest" sequence 2>/dev/null || true)
    done

    echo "${sequence:-0} $version"
}

# Whether the units, scripts and settings around the server are of the release that runs here, or of a newer one that went back since. A release from
# before migrate.sh says nothing of them, and its install.sh wouldn't either
system_whole() {
    local system now
    now=$(running)
    [[ ${now%% *} != 0 && -f $ROOT/current/src/Ansekai/deploy/scripts/migrate.sh ]] || return 0
    system=$(cat "$STATE/system" 2>/dev/null || true)
    [[ ${system%% *} =~ ^[0-9]{1,15}$ ]] || return 1
    [[ "${system#* }" == "${now#* }" ]] || ((${system%% *} >= ${now%% *}))
}

# A name of a release, the same rule as in a manifest: it goes into paths
release_name() { [[ $1 =~ ^[0-9A-Za-z][0-9A-Za-z._+-]{0,63}$ && $1 != *..* ]]; }

# A release whose folder is here, by its name
is_release() { release_name "$1" && [[ -d $RELEASES/$1 ]]; }

# Whether a release ever passed its check on this server, and the mark of it. One that is unpacked again starts without one
answered() { [[ -f $RELEASES/$1/answered ]]; }

# The folder of a release goes before its package does. While the package is there a file beside it says that it isn't for the nodes: built and never
# checked on this server, or it failed here
doubt() { [[ ! -f $RELEASES/ansekai-$1.tar.gz ]] || record "$RELEASES/ansekai-$1.unproven" "$2" || true; }

mark() {
    is_release "$1" || return 0
    record "$RELEASES/$1/answered" "$(date -u +%Y-%m-%dT%H:%M:%SZ)" || true
    rm -f "${RELEASES:?}/${1:?}/failed" "${RELEASES:?}/ansekai-${1:?}.unproven"
}

# It passed once and doesn't now, or never did: no way leads back to it any more
unmark() {
    is_release "$1" || return 0
    rm -f "${RELEASES:?}/${1:?}/answered"
    record "$RELEASES/$1/failed" "$(date -u +%Y-%m-%dT%H:%M:%SZ)" || true
    doubt "$1" "it doesn't answer on this server"
}

# The releases this server went back from, by their numbers: a start doesn't take one of them again by itself
left() { [[ " $(tr '\n' ' ' 2>/dev/null <"$STATE/went-back" || true)" == *" $1 "* ]]; }

leave_alone() {
    local number=${1%% *}
    ((number == 0)) || left "$number" || record "$STATE/went-back" "$({ cat "$STATE/went-back" 2>/dev/null || true; echo "$number"; } | xargs)" || true
}

# The same for the one that is in place, which an older release.sh left without a mark: then it counts when it is what answers now
proves_itself() { answered "$1" || answers_now "$1"; }

answers_now() { [[ "$(program)" == "$RELEASES/$1/"* ]] && health && mark "$1"; }

# The releases to go back to from one, the best first: the one before it, the others that answered here with the newest first, and at the end what an
# older release.sh left without a mark, of those the one that was in place first: its server may only have been stopped. Never one that failed here
others() {
    local name before
    before=$(cat "$STATE/previous" 2>/dev/null || true)
    {
        ! answered "$before" || echo "$before"
        find "$RELEASES" -mindepth 2 -maxdepth 2 -name answered -printf '%T@ %h\n' 2>/dev/null | sort -rn | sed 's|.*/||'
        cat "$STATE/from" 2>/dev/null || true
        echo "$before"
        find "$RELEASES" -mindepth 1 -maxdepth 1 -type d ! -name '.*' ! -name '*.part' -printf '%T@ %f\n' 2>/dev/null | sort -rn | cut -d' ' -f2-
    } | awk '!seen[$0]++' | while read -r name; do
        [[ $name != "$1" ]] && is_release "$name" && [[ ! -f $RELEASES/$name/failed ]] || continue
        echo "$name"
    done || true
}

# The folder of the release state is root's: in /var/lib/ansekai the server could swap a file for a link and have root write through it
own_state() {
    mkdir -p "$STATE"
    chown root:root "$STATE"
    chmod 755 "$STATE"

    # A server from before keeps what it saw, once. The old folder is the server's, so only checked values come over, never a file:
    # a link swapped in after a check would have root copy a secret, and a server installed from source never writes release here
    if [[ -d $OLD_STATE && ! -L $OLD_STATE && ! -e $STATE/moved ]]; then
        local name value

        for name in release keys; do
            value=$(server_file "$OLD_STATE/$name" 32)
            [[ ! $value =~ ^[0-9]{1,18}$ || -e $STATE/$name ]] || record "$STATE/$name" "$value"
        done
        value=$(server_file "$OLD_STATE/previous" 80)
        value=${value%$'\n'}
        ! release_name "$value" || [[ -e $STATE/previous ]] || record "$STATE/previous" "$value"
    fi

    touch "$STATE/moved"
    [[ ! -e $OLD_STATE && ! -L $OLD_STATE ]] || clear_away "$OLD_STATE"
}

# Write stdin to a file of the server's folder: a new file renamed over it, never through a link the server could have put there.
# The folder is the server's, it can swap any name in it: the mode and the owner go to the open file itself, no call follows a name but the rename
# One that can't be written is for the caller to go on without: what the server does to its folder keeps no release away
put() {
    local path=$1 owner=${2:-root:root}
    # A file can't be renamed over a folder, one the server put there goes
    [[ ! -d $path || -L $path ]] || clear_away "$path"
    # The code comes as an argument, stdin is the content
    python3 -I -c '
import os, pwd, grp, sys
path, owner = sys.argv[1], sys.argv[2]
user, group = owner.split(":")
folder = os.open(os.path.dirname(path), os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
part = ".part." + os.urandom(8).hex()
fd = os.open(part, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600, dir_fd=folder)
try:
    os.write(fd, sys.stdin.buffer.read())
    os.fchown(fd, pwd.getpwnam(user).pw_uid, grp.getgrnam(group).gr_gid)
    os.fchmod(fd, 0o644)
finally:
    os.close(fd)
os.rename(part, os.path.basename(path), src_dir_fd=folder, dst_dir_fd=folder)
' "$path" "$owner" 2>/dev/null || { echo "can't write $path" >&2; return 1; }
}

# A list of release keys, the one of this server unless another is named, checked with the root key: the ids it lets sign, one per line
valid_keys() {
    local list
    list=$(readlink -f "${1:-$ETC/release-keys.json}" || echo "$ETC/release-keys.json")
    [[ -f $ETC/root.pub ]] || fail "$ETC/root.pub is missing, the first install of a server puts it there"
    [[ -f $list && -f $list.sig ]] || fail "$list and its signature are missing"
    openssl pkeyutl -verify -pubin -inkey "$ETC/root.pub" -rawin -in "$list" -sigfile "$list.sig" >/dev/null 2>&1 || fail "the list of release keys isn't signed by the root key"

    local sequence
    sequence=$(count "$list" sequence) || fail "the list of release keys has no sequence"
    local saw
    saw=$(seen keys) || exit 1
    ((sequence >= saw)) || fail "the list of release keys is older than one this server saw ($sequence < $saw)"

    python3 -I - "$list" <<'EOF'
import json, sys
keys = json.load(open(sys.argv[1]))
revoked = set(keys.get("revoked", []))
for key in keys.get("keys", []):
    if key["id"] not in revoked:
        print(key["id"])
EOF
}

# The public key of a release key of a list as a PEM file
key_file() {
    python3 -I - "$1" "$2" "$3" <<'EOF'
import json, sys
keys = json.load(open(sys.argv[1]))
key = next(key for key in keys["keys"] if key["id"] == sys.argv[2])
open(sys.argv[3], "w").write("-----BEGIN PUBLIC KEY-----\n" + key["public"] + "\n-----END PUBLIC KEY-----\n")
EOF
}

# The sequence of the list this server has, 0 when it has none or one its signature doesn't hold for: any good one is newer than that
keys_here() { (valid_keys >/dev/null 2>&1) && count "$ETC/release-keys.json" sequence || echo 0; }

glibc() { ldd --version | head -1 | grep -oE '[0-9]+\.[0-9]+$'; }

# The signer and the signature of a manifest, with the list of this server unless another is named: nothing else of it is used before these hold
signed() {
    local manifest=$1 list=${2:-$ETC/release-keys.json} signer allowed temporary
    [[ -f $manifest && -f $manifest.sig ]] || fail "$manifest or its signature is missing"

    signer=$(field "$manifest" key) || exit 1
    allowed=$(valid_keys "$list") || exit 1
    [[ $signer =~ ^[0-9a-f]+$ ]] && grep -qxF -- "$signer" <<<"$allowed" || fail "the release is signed by $(printf '%q' "$signer"), which the list of release keys doesn't allow"

    temporary=$(mktemp)
    key_file "$list" "$signer" "$temporary"
    if ! openssl pkeyutl -verify -pubin -inkey "$temporary" -rawin -in "$manifest" -sigfile "$manifest.sig" >/dev/null 2>&1; then
        rm -f "$temporary"
        fail "the signature of $manifest doesn't match"
    fi
    rm -f "$temporary"
}

# Whether a file is the package a manifest names
is_package() { [[ "$(sha256sum "$1" | cut -d' ' -f1)" == "$(field "$2" sha256)" ]]; }

# Everything a manifest promises: its signer, its signature, its sequence, the package and this machine
verify() {
    local manifest=$1 folder signer package sequence
    signed "$manifest"
    folder=$(dirname "$manifest")
    signer=$(field "$manifest" key)

    sequence=$(count "$manifest" sequence) || fail "$manifest has no sequence"
    local saw
    saw=$(seen release) || exit 1
    ((sequence >= saw)) || fail "the release is older than one this server saw ($sequence < $saw)"

    package=$folder/$(field "$manifest" package)
    [[ -f $package ]] || fail "$package is missing"
    is_package "$package" "$manifest" || fail "$package isn't the one the manifest names"

    [[ "$(field "$manifest" arch)" == "$(uname -m)" ]] || fail "the release is for $(field "$manifest" arch), this is $(uname -m)"

    # Built against an older glibc runs on a newer one, not the other way
    local needed
    needed=$(field "$manifest" glibc)
    [[ $(printf '%s\n%s\n' "$needed" "$(glibc)" | sort -V | head -1) == "$needed" ]] || fail "the release needs glibc $needed, this has $(glibc)"

    echo "release $(field "$manifest" version), sequence $sequence, signed by $signer: good"
}

port() { sed -n "s/^$1=//p" "$CONF" 2>/dev/null | tail -1; }

# Whether the server takes a connection at this moment, whatever its pages do
server_answers() { [[ "$(curl -s -o /dev/null -w '%{http_code}' --max-time 5 "http://127.0.0.1:$(port server_port)/api/health" || true)" =~ ^[1-5] ]]; }

health() {
    local server=${1:-$(port server_port)} panel=${2:-$(port panel_port)} pid before="" steady=0

    for _ in $(seq 1 "${TRIES:-50}"); do
        # Any answer counts, like for the watchdog: a 503 of a database that is away is a server that runs, and a node answers 404
        # to the site and the panel it doesn't show; only a server that takes no connection is down
        if [[ "$(curl -s -o /dev/null -w '%{http_code}' --max-time 2 "http://127.0.0.1:${server:-4000}/api/health")" =~ ^[1-5] ]] &&
            [[ "$(curl -s -o /dev/null -w '%{http_code}' --max-time 5 "http://127.0.0.1:${panel:-3000}/")" =~ ^[1-5] ]]; then
            # The same process for ten seconds: a server that comes up and dies again answers in between as well
            pid=$(of_server MainPID)
            [[ $pid == "$before" && $pid != 0 ]] && steady=$((steady + 1)) || steady=0
            before=$pid
            ((steady < 5)) || return 0
        else
            steady=0
        fi

        sleep 2
    done

    return 1
}


# What every release needs of the machine: the disk with the files of the players, and PostgreSQL with the login of the server. While one of them is away
# none answers, and that says nothing about any of them. An address this can't read (9) is no sign of a missing database
machine_there() {
    local code=0
    (storage_there) || return 1
    network 'SELECT 1' >/dev/null || code=$?
    ((code == 0 || code == 9)) || { echo "PostgreSQL doesn't take the login of the server, look at systemctl status postgresql and DATABASE_URL in $ETC/ansekai.env" >&2; return 1; }
}

# No release is to blame: the one this began with is in place and on trial. The unit that checks one after a start looks again every minute, 75 tells it so
later() {
    [[ "$(cut -d' ' -f2 "$STATE/accused" 2>/dev/null || true)" != "$(installed)" ]] || rm -f "${STATE:?}/accused"
    systemctl start --no-block ansekai-release-confirm.service 2>/dev/null || true
    echo "release $(installed) stays on trial and is checked again every minute, look at journalctl -u ansekai-backend" >&2
    exit 75
}

# A release answered. The one that was left for it (accused, its sequence and its name) is bad from now on, and no start takes it again by itself
blame() {
    local number="" name=""
    [[ -f $STATE/accused ]] || return 0
    read -r number name <"$STATE/accused" || true
    [[ $name == "$1" ]] || { leave_alone "$number"; unmark "$name"; }
    rm -f "${STATE:?}/accused"
}

# The services start anew. systemd refuses that after a few starts in ten seconds, like of a server that keeps dying: what it counted goes first. One
# that doesn't start ends nothing here, health sees it and the release before comes back
restart() {
    local unit
    systemctl daemon-reload || true

    for unit in ansekai-backend ansekai-panel ansekai-docs; do
        [[ $unit != ansekai-docs ]] || systemctl is-enabled --quiet ansekai-docs 2>/dev/null || continue
        systemctl reset-failed "$unit" ansekai-release-check 2>/dev/null || true
        systemctl restart "$unit" || echo "$unit doesn't start, look at journalctl -u $unit" >&2
    done
}

# A property of the server's unit, nothing when systemd doesn't answer, like while it starts itself anew in an update of the system: that is no
# answer, nobody may take it for a server that stopped
of_server() {
    local try
    for try in 1 2 3; do
        systemctl show -p "$1" --value ansekai-backend 2>/dev/null && return 0
        sleep 1
    done
}

# src and deps lead into the release that is current, for good: a switch turns only current
links() {
    local part name
    for part in src deps; do
        [[ -e $ROOT/$part || -L $ROOT/$part || ! -e $ROOT/current/$part ]] || ln -sfn "current/$part" "$ROOT/$part"
    done

    # The pages start from node, on a disk that can't let two names change places it was away for a moment
    if [[ ! -e $ROOT/node ]]; then
        name=$(node_of "$(installed)")
        [[ -n $name && -x $NODES/$name/bin/node ]] || name=$(find "$NODES" -mindepth 1 -maxdepth 1 -name 'v*' -printf '%f\n' 2>/dev/null | sort -V | tail -n 1 || true)
        if [[ -n $name ]]; then ln -sfn "nodes/$name" "$ROOT/node"; elif [[ -d $ROOT/node.old ]]; then mv -T "$ROOT/node.old" "$ROOT/node"; fi
    fi
}

# The Node.js a release was built for, as the name of its folder. Up to 1.18 a release named none, it runs on the one that is there
node_of() { sed -n '/^NODE_VERSION=[0-9]/{s/^NODE_VERSION=\([0-9.]*\).*/v\1/p;q}' "$RELEASES/$1/src/Ansekai/deploy/install.sh" 2>/dev/null || true; }

# Two names of one folder change places in one step, none of them is ever away
exchange() {
    python3 -I -c '
import ctypes, os, sys
one, other = map(os.fsencode, sys.argv[1:])
libc = ctypes.CDLL(None, use_errno=True)
sys.exit(1 if libc.renameat2(-100, one, -100, other, 2) else 0)' "$1" "$2" 2>/dev/null
}

# node leads to a Node.js that install.sh unpacked and tried beside it. The pages that run keep the program they have open. A server from before has a
# folder of that name, which was replaced file by file and whose files may be somebody else's: it goes
turn_node() {
    [[ -n $1 && -x $NODES/$1/bin/node && "$(readlink "$ROOT/node" 2>/dev/null || true)" != "nodes/$1" ]] || return 0
    rm -rf "${ROOT:?}/node.next" "${ROOT:?}/node.old"
    ln -s "nodes/$1" "$ROOT/node.next" || return 1

    if [[ -d $ROOT/node && ! -L $ROOT/node ]]; then
        exchange "$ROOT/node.next" "$ROOT/node" || { mv -T "$ROOT/node" "$ROOT/node.old" && mv -T "$ROOT/node.next" "$ROOT/node"; } || return 1
        sync "$ROOT"
        rm -rf "${ROOT:?}/node.next" "${ROOT:?}/node.old"
    else
        mv -T "$ROOT/node.next" "$ROOT/node" || return 1
    fi
}

# The first package on a server that was built in place: its tree becomes a release of its own, the one a failure goes back to
adopt() {
    local name part
    name=$(installed)

    if [[ -z $name ]]; then
        if [[ -d $ROOT/src && ! -L $ROOT/src ]]; then
            name=built-$(date -u +%Y%m%d%H%M%S)
            mkdir -p "$RELEASES/$name"
        else
            # Cut off half way the last time: the folder is there and nothing points at it. A new server has nothing to keep
            name=$(find "$RELEASES" -mindepth 1 -maxdepth 1 -type d -name 'built-*' -printf '%f\n' 2>/dev/null | sort | tail -n 1)
            [[ -n $name ]] || return 0
        fi

        # The version first, a folder without one is no release
        record "$RELEASES/$name/version" "$name"
        ln -sfn "releases/$name" "$ROOT/current"
    fi

    # The server finds each part at its old name again at once, it starts from there wherever this install ends. A cut between the two is mended by
    # the next start of the server
    for part in src deps; do
        [[ $name != built-* || ! -d $ROOT/$part || -L $ROOT/$part || -e $RELEASES/$name/$part ]] || mv "$ROOT/$part" "$RELEASES/$name/$part"
        links
    done
}

page_user() { id "$1" >/dev/null 2>&1 || useradd --system --home-dir /nonexistent --no-create-home --shell /usr/sbin/nologin "$1"; }

# The pages write their own cache while they run, the panel and the docs each as the user of its unit: the units of this server, or of another folder
# when they are about to come from there. Up to 1.18 both were one user. Done at every switch: a release that an older release.sh unpacked, or one
# applied by hand before install.sh made the users, gets them too
own_pages() {
    local units=${2:-/etc/systemd/system} unit user folder said

    while read -r unit user folder; do
        [[ -d $1/$folder ]] || continue
        said=$(sed -n 's/^User=//p' "$units/$unit.service" 2>/dev/null | tail -n 1 || true)
        [[ ! $said =~ ^ansekai-(web|docs)$ ]] || user=$said
        page_user "$user"
        # Pages that run write there meanwhile, a file that goes while its owner is set is one less
        timeout 600 chown -R "$user:$user" "$1/$folder" 2>/dev/null || true
    done <<'EOF'
ansekai-panel ansekai-web src/Ansekai/frontend/.next
ansekai-docs ansekai-docs src/Docs/.next
EOF
}

# The docs of this server in the folder of a release. What their pages own may change under a copy, a folder become a link: that part is read with the
# rights of its owner and written with the ones of the docs, root walks only through what is root's
keep_docs() {
    local from=$1/src/Docs to=$2/src/Docs.part owner
    rm -rf "$to"
    mkdir -p "$to"
    tar -C "$from" --exclude=./.next -cf - . | tar -C "$to" --no-same-owner -xpf - || return 1

    if [[ -d $from/.next && ! -L $from/.next ]]; then
        page_user ansekai-docs
        owner=$(stat -c %U "$from/.next")
        [[ $owner == ansekai-web ]] || owner=ansekai-docs
        install -d -m 755 -o ansekai-docs -g ansekai-docs "$to/.next"
        # Files that change while they are read are fine, tar says so with 1. A folder that never ends doesn't hold the install
        { timeout 600 runuser -u "$owner" -- tar -C "$from/.next" --exclude=./cache -cf - . 2>/dev/null 8>&- || [[ $? -eq 1 ]]; } |
            timeout 600 runuser -u ansekai-docs -- tar -C "$to/.next" -xf - 8>&- || return 1
    fi

    mv -T "$to" "$2/src/Docs"
}

# Point current at a release, the switch is one rename so a server never sees half of two releases. The units of the release may come after it
switch() {
    own_pages "$RELEASES/$1" "${2:-}"
    turn_node "$(node_of "$1")" || echo "Node.js stays the one that is there, is the disk full?" >&2
    # Put in place by hand or by the install.sh of another release
    [[ -z $(node_of "$1") || -d $NODES/$(node_of "$1") || ! -L $ROOT/node ]] || echo "release $1 is made for Node.js $(node_of "$1"), it runs on $(readlink "$ROOT/node") until its own install.sh brings that"
    ln -sfn "releases/$1" "$ROOT/current.next" && mv -T "$ROOT/current.next" "$ROOT/current" || return 1
    links
    sync "$ROOT" || true
}

# The name of the release current points at, nothing when this server has none
installed() {
    local name
    name=$(readlink "$ROOT/current" 2>/dev/null || true)
    echo "${name#releases/}"
}

# The migrations of a release run before anything switches to it, with its own program while the server before it still serves: one that fails or
# waits too long changes nothing. A release from before that has no such script, its server runs them when it starts
migrate() {
    local script=$RELEASES/$1/src/Ansekai/deploy/scripts/migrate.sh
    [[ ! -f $script ]] || bash "$script" "$RELEASES/$1"
}

# The owner keeps this server on its release while the file is there, an install says so and changes nothing
not_held() { [[ ! -f $ETC/hold-release ]] || fail "$ETC/hold-release is there, this server keeps its release: take the file away first"; }

apply() {
    local manifest=$1 restart=${2:-yes} version sequence folder target previous ran back proven=no unchecked=""
    not_held
    verify "$manifest"
    lock -w 7200 || fail "another install runs here, it doesn't end"

    version=$(field "$manifest" version)
    sequence=$(count "$manifest" sequence)
    release_name "$version" || fail "$(printf '%q' "$version") is no name of a release"
    folder=$(dirname "$manifest")
    target=$RELEASES/$version
    mkdir -p "$RELEASES"
    own_state

    previous=$(installed)

    # Unpacked again unless it answered here or is the one this server is on: the files of one that failed, or that a cut or an older release.sh left
    # under its name, may be what is wrong with it
    if [[ -d $target && $version != "$previous" && "$(program)" != "$target/"* ]] && ! answered "$version"; then
        put_away "$target"
    fi

    if [[ ! -d $target ]]; then
        rm -rf "$target.part"
        mkdir -p "$target.part"
        # Its files are root's here whoever packed them: a package names owners by number, which may be somebody on this server
        tar -xzf "$folder/$(field "$manifest" package)" -C "$target.part" --no-same-owner || { rm -rf "$target.part"; fail "$version can't be unpacked, is the disk full?"; }
        # The services run as ansekai and walk through this folder, a package packed from a folder of mktemp says 700
        chmod 755 "$target.part"
        echo "$version" >"$target.part/version"
        # On the disk before it gets its name, a power cut would leave a release with empty files
        sync -f "$target.part"
        mv "$target.part" "$target"
    fi

    # The release before keeps its manifest beside it, with it this server says what it runs after it went back
    if [[ -n $previous && ! -f $RELEASES/$previous/manifest.json && "$(field "$STATE/manifest.json" version 2>/dev/null || true)" == "$previous" ]]; then
        place "$STATE/manifest.json" "$RELEASES/$previous/manifest.json"
    fi

    # A release without the docs keeps the docs this server runs, it isn't kept away by them
    if [[ ! -d $target/src/Docs && -d $ROOT/src/Docs ]]; then
        keep_docs "$ROOT" "$target" || { rm -rf "$target/src/Docs.part"; echo "the docs of this server can't be copied, they stay away until a release brings them" >&2; }
    fi

    migrate "$version" || fail "the migrations of release $version didn't run, this server keeps ${previous:-what it has}. With the server stopped nobody holds its tables: systemctl stop ansekai-backend, then install again"

    # Until here nothing of this server changed
    adopt
    previous=$(installed)

    # What a failed check goes back to is a release that answered. One that was put in place by an install that was cut off, or that never came up, isn't
    # one: then it is the one the server still runs under it, or it stays the one before that. Of a release without a mark, like after 1.18, on a server
    # that somebody stopped or whose pages alone are down, nothing says that it doesn't answer: it ran here, it stays the way back. One that is still on
    # trial only counts when it answers now
    back=""
    [[ ! -f $STATE/trying ]] || read -r _ unchecked _ <"$STATE/trying" || true
    if is_release "$previous"; then
        ran=$(program | sed -n "s|^$RELEASES/\([^/]*\)/.*|\1|p")
        if [[ $previous != "$unchecked" ]] && answered "$previous" || answers_now "$previous"; then
            back=$previous proven=yes
        elif [[ $ran != "$previous" ]] && is_release "$ran" && proves_itself "$ran"; then
            back=$ran
        elif [[ $previous != "$unchecked" && ! -f $RELEASES/$previous/failed ]] &&
            { [[ "$(of_server ActiveState)" == inactive ]] || { [[ $ran == "$previous" ]] && server_answers; }; }; then
            back=$previous
        fi
    fi

    # On trial before it is in place: whatever stops this from here on, the next start knows that nobody checked the release yet
    # The release that runs here already had its trial, installed again it only looks after the system around it
    if [[ $proven == no || $previous != "$version" ]]; then
        rm -f "${STATE:?}/accused"
        record "$STATE/from" "$previous"
        record "$STATE/trying" "$sequence $version"
    fi
    place "$manifest" "$target/manifest.json"

    if [[ -n $back && $back != "$version" ]]; then
        record "$STATE/previous" "$back"
    elif [[ $proven == no && -n $previous && $previous != "$version" ]]; then
        echo "release $previous doesn't answer here, another one comes before it when this one goes back"
    fi

    switch "$version" "$target/src/Ansekai/deploy/systemd"
    place "$manifest" "$STATE/manifest.json"
    record "$STATE/keys" "$(field "$ETC/release-keys.json" sequence)"
    attempt prune
    ((outcome == 0)) || echo "what is left of older releases can't be tidied away" >&2

    if [[ $restart == yes ]]; then
        restart
        confirm
        echo "release $version is installed"
        system_whole || echo "its units and scripts come with the next start, or now with install.sh --package"
    else
        echo "release $version is in place"
    fi
}

# A folder of a release that goes: out of its name in one step, then deleted. Its pages may still run and write there. The new name is in the same folder
# and needs no room, this is what makes room on a full disk
put_away() {
    local aside
    aside=$RELEASES/.gone.$(basename "$1").$$.$RANDOM
    mv -T "$1" "$aside" || return 1
    clear_away "$aside"
}

# Three releases stay: this one, the one before and one more that answered here, and as many packages. The ones in use stay by their names, a clock that
# was wrong for a day must not take one of them
prune() {
    local keep old
    keep=$(printf '%s\n' "$(installed)" "$(cat "$STATE/previous" 2>/dev/null || true)" "$(cat "$STATE/from" 2>/dev/null || true)" \
        "$(field "$RELEASES/latest.json" version 2>/dev/null || true)" "$(program | sed -n "s|^$RELEASES/\([^/]*\)/.*|\1|p")" | grep . | sort -u)
    keep=$(echo "$keep"; others "$(installed)" | { grep -vxFf <(echo "$keep") || true; } | sed -n 1p)

    # What a cut left on its way goes as well, nobody else unpacks here
    find "$RELEASES" -mindepth 1 -maxdepth 1 -type d ! -name .ship -printf '%f\n' | { grep -vxFf <(echo "$keep") || true; } | while read -r old; do
        if [[ $old == .gone.* ]]; then clear_away "$RELEASES/$old"; else put_away "$RELEASES/$old"; fi
    done
    find "$RELEASES" -maxdepth 1 -name 'ansekai-*.tar.gz' -printf '%T@ %p\n' | sort -rn | cut -d' ' -f2 |
        { grep -vxFf <(sed "s|.*|$RELEASES/ansekai-&.tar.gz|" <<<"$keep") || true; } | tail -n +2 | xargs -r rm -f
    find "$RELEASES" -maxdepth 1 -name 'ansekai-*.unproven' | while read -r old; do [[ -f ${old%.unproven}.tar.gz ]] || rm -f "$old"; done

    # Downloads and copies that were cut off, one that is still written isn't a day old
    find "$RELEASES" -maxdepth 1 -type f -name '*.part' -mmin +1440 -delete

    tidy_nodes "$keep"
}

# Each Node.js of a release that stays, and the one that runs, the names of the releases come one per line. One that was only just unpacked waits for its
# release. What a cut left beside its place goes as well
tidy_nodes() {
    local nodes old
    [[ ! -L $ROOT/node ]] || rm -rf "${ROOT:?}/node.next" "${ROOT:?}/node.old"
    [[ -d $NODES ]] || return 0
    nodes=$(while read -r old; do [[ -z $old ]] || node_of "$old"; done <<<"$1"; readlink "$ROOT/node" | sed 's|^nodes/||' || true)
    find "$NODES" -mindepth 1 -maxdepth 1 -mmin +120 -printf '%f\n' | { grep -vxFf <(echo "$nodes") || true; } | while read -r old; do rm -rf "${NODES:?}/${old:?}"; done
}

# The file the server runs, its path names the release; nothing when it doesn't run
program() {
    readlink "/proc/$(of_server MainPID)/exe" 2>/dev/null || true
}

# Whether the release that is in place answers. What doesn't may only lack its own units: a cut left the ones of another release here, or a release that
# failed brought some no server starts with. And on a slow machine one that answered before may only need longer than the check waits: while its server is
# there it gets as much time again, an older one isn't better than that
stands() {
    ! health || return 0

    if take_units "$1"; then
        echo "$1 doesn't answer with the units that are here, it gets its own" >&2
        restart
        ! health || return 0
    fi

    answered "$1" && [[ "$(program)" == "$RELEASES/$1/"* ]] && health
}

# The units of the services a release came with, in place of the ones that are here. The rest of its system comes with the next start, which installs it
# once more. One the admin masked stays off
take_units() {
    local unit file changed=1
    for unit in ansekai-backend ansekai-panel ansekai-docs; do
        file=$RELEASES/$1/src/Ansekai/deploy/systemd/$unit.service
        [[ -f $file && ! -L /etc/systemd/system/$unit.service ]] && ! cmp -s "$file" "/etc/systemd/system/$unit.service" || continue
        record "/etc/systemd/system/$unit.service" "$(cat "$file")" && changed=0
    done
    ((changed == 0)) || return 1
    record "$STATE/system" none || rm -f "${STATE:?}/system"
    own_pages "$RELEASES/$1"
    systemctl daemon-reload || true
}

# While a release that was left has its turn again nobody knows whether the units, scripts and settings around the server are good ones: they are of no
# release, and whose they were stays beside that. On a full disk the file goes, that says the same
of_nobody() {
    local whose
    whose=$(cat "$STATE/system" 2>/dev/null || true)
    [[ ! $whose =~ ^[0-9] ]] || record "$STATE/system" "none $whose" || rm -f "${STATE:?}/system"
}

# A release answered with them. What an install was cut off in, or the units a release got from its own folder, stay of nobody: a start installs the
# release once more
of_somebody() {
    local whose
    whose=$(cat "$STATE/system" 2>/dev/null || true)
    [[ ! $whose =~ ^none\ [0-9] ]] || record "$STATE/system" "${whose#none }" || true
}

# The trial of the release that is in place: it answers and is the one of this server from now on, or another one that answered comes back. When every one
# had its turn and none answered, only an install or the admin starts that again: after a start (--started) this looks at the one in place alone
confirm() {
    local sequence="" version="" alone="" here back
    here=$(installed)

    # Nothing on trial
    if [[ ! -e $STATE/trying || -z $here ]]; then
        rm -f "${STATE:?}/trying"
        health || fail "the server doesn't answer, look at journalctl -u ansekai-backend"
        [[ -z $here || "$(program)" != "$RELEASES/$here/"* ]] || mark "$here"
        return 0
    fi

    # What is in place has to answer, whatever the file names: a cut came before the switch to that one, or in the middle of a way back
    read -r sequence version alone <"$STATE/trying" || true
    if [[ $version != "$here" || ! $sequence =~ ^[0-9]{1,18}$ ]]; then
        version=$here alone=""
        sequence=$(running)
        sequence=${sequence%% *}
    fi

    (storage_there) || later
    # The answers have to come from this release: a server that wasn't restarted since the switch still runs the one before, and one whose disk was away
    # at the start of the machine doesn't run
    [[ "$(program)" == "$RELEASES/$version/"* ]] || restart

    if stands "$version"; then
        mark "$version"
        # A cut between the two files of a manifest would leave one with the signature of another
        [[ ! -f $RELEASES/release-$sequence.json.sig ]] || place "$RELEASES/release-$sequence.json" "$ROOT/current/manifest.json" || true
        [[ ! -f $RELEASES/release-$sequence.json.sig ]] || place "$RELEASES/release-$sequence.json" "$STATE/manifest.json" || true
        (($(seen release) >= sequence)) || record "$STATE/release" "$sequence" || true
        # A newer one this server went back from stays known while an older one has its trial
        back=$(for back in $(cat "$STATE/went-back" 2>/dev/null || true); do [[ ! $back =~ ^[0-9]{1,18}$ ]] || ((back <= sequence)) || echo "$back"; done | xargs)
        if [[ -z $back ]]; then rm -f "${STATE:?}/went-back"; else record "$STATE/went-back" "$back" || true; fi
        # A way back whose folder is gone is none, the release that was in place before this one is
        back=$(cat "$STATE/from" 2>/dev/null || true)
        is_release "$(cat "$STATE/previous" 2>/dev/null || true)" || ! is_release "$back" || [[ $back == "$version" ]] || record "$STATE/previous" "$back" || true
        blame "$version"
        of_somebody
        rm -f "${STATE:?}/trying" "${STATE:?}/from"
        offer "$sequence"
        echo "release $version answers"
        return 0
    fi

    machine_there || later
    [[ -z $alone || ${1:-} != --started ]] || later
    echo "release $version doesn't answer" >&2
    # After a cut on the way back it names the one that was left already
    [[ -f $STATE/accused ]] || record "$STATE/accused" "$sequence $version" || true
    go_back
    fail "release $version failed its health check, $(installed) runs again"
}

# Back to a release that answered here, the one before it first: whatever is wrong with that one now, a server that can run doesn't stay down. The ones
# that come first are named by who calls this. Each is on trial while it is tried, a cut leaves it to the next start
go_back() {
    local from first name bad
    local -a names silent=()
    not_elsewhere
    from=$(installed)
    first=$(cut -d' ' -f2 "$STATE/accused" 2>/dev/null || true)
    first=${first:-$from}
    [[ $first == "$from" ]] || silent=("$from")
    mapfile -t names < <({ printf '%s\n' "$@"; others "$from"; } | grep . | awk '!seen[$0]++' || true)
    [[ ${#names[@]} -gt 0 ]] || fail "$from has no release before it, look at journalctl -u ansekai-backend"

    # Units that let one of these answer are good ones, until then nobody knows
    of_nobody

    for name in "${names[@]}"; do
        knows_its_number "$name" || { echo "$name is from before a main had a number, it isn't for this one" >&2; continue; }
        if leave "$name" && { hand_back "$name"; restart; stands "$name"; }; then
            mark "$name"
            for bad in "${silent[@]}"; do unmark "$bad"; done
            blame "$name"

            # By hand to one that doesn't answer nothing came of it: this server stays where it was, and the way back is another one that answered
            if [[ $name == "$from" ]]; then
                name=$(others "$from" | while read -r bad; do ! answered "$bad" || { echo "$bad"; break; }; done)
            fi
            if [[ -n $name ]]; then record "$STATE/previous" "$name" || true; else rm -f "${STATE:?}/previous"; fi

            of_somebody
            rm -f "${STATE:?}/from" "${STATE:?}/trying"
            return 0
        fi

        # Something went away meanwhile, then nobody can say whether this one answers
        machine_there || { put_back "$first"; later; }
        echo "$name doesn't answer either" >&2
        silent+=("$name")
    done

    # Nothing here answers, then it isn't the releases and none of them counts as bad
    echo "no release here answers" >&2
    put_back "$first" alone
    later
}

# A main that came back out of a copy has a number, and so has the one that took the place of this machine. A release from before the numbers would charge and give
# orders without asking whether this machine still is the main, and charge what rests until Paddle was asked. A node may go back to one, it does neither. A
# database that doesn't answer keeps nobody from going back
knows_its_number() {
    [[ ! -d $RELEASES/$1 || -f $RELEASES/$1/src/Ansekai/backend/migrations/220_office.sql ]] ||
        [[ "$(network "SELECT s.role = 'main' AND (h.number > 1 OR h.charges_held OR EXISTS (SELECT 1 FROM office.papers)) FROM site_settings s, office.here h" || true)" != t* ]]
}

# The server ended because its name leads to another machine that is the server now (network/life.hpp). No release is to blame for that, and one from before a
# server asks would run here beside it
not_elsewhere() { [[ "$(of_server ExecMainStatus)" != 78 ]] || fail "this server runs on another machine now, this is the one of before and no release starts it again. Delete this machine, it still holds every secret of the server"; }

# What accounts used on the main stands under its name since the release that has this migration, and beside it without what has a price in a row under no name. A
# release from before it only knows that one: it would take the named row for another server, and what was used would be there once more on top of the plan. So
# all of it goes back to the row without a name. Nothing may write meanwhile, the server stops here and the restart that comes next starts it
hand_back() {
    [[ ! -f $RELEASES/$1/src/Ansekai/backend/migrations/216_usage_told.sql ]] || return 0
    systemctl stop ansekai-backend 2>/dev/null || true
    network "$(cat <<'SQL'
DO $$ BEGIN
    IF to_regclass('overage_use') IS NULL OR to_regclass('usage_told') IS NULL THEN
        RETURN;
    END IF;

    WITH named AS (DELETE FROM overage_use WHERE server <> '' AND server = (SELECT node_name FROM site_settings) RETURNING *)
    INSERT INTO overage_use AS kept (user_id, month, server, seen, seen_at, counted, joined, joined_for)
    SELECT user_id, month, '', seen, seen_at, counted, 0, seen_at FROM named
    ON CONFLICT (user_id, month, server) DO UPDATE SET
        seen = (SELECT COALESCE(jsonb_object_agg(name, most), '{}') FROM (SELECT key AS name, max(value::numeric) AS most FROM
            (SELECT * FROM jsonb_each_text(kept.seen) UNION ALL SELECT * FROM jsonb_each_text(EXCLUDED.seen)) AS both_rows GROUP BY key) AS numbers),
        seen_at = GREATEST(kept.seen_at, EXCLUDED.seen_at),
        counted = (SELECT COALESCE(jsonb_object_agg(environment, use), '{}') FROM (SELECT environment, jsonb_object_agg(name, total) AS use FROM
            (SELECT paid.key AS environment, number.key AS name, sum(number.value::numeric) AS total FROM (VALUES (kept.counted), (EXCLUDED.counted)) AS both_rows (counted),
                jsonb_each(both_rows.counted) AS paid, jsonb_each_text(paid.value) AS number GROUP BY paid.key, number.key) AS sums GROUP BY environment) AS uses),
        joined = 0,
        joined_for = GREATEST(kept.seen_at, EXCLUDED.seen_at);
END $$
SQL
    )" >/dev/null || echo "what accounts used here can't be handed back to $1, until the month ends they have more room than their plan" >&2
}

# The one a way back began with, with its own units: the ones of an older release may start a server without its disk
put_back() {
    take_units "$1" || true
    leave "$1" || true
    [[ -z ${2:-} ]] || record "$STATE/trying" "$(cat "$STATE/trying") $2" || true
    restart
}

# Another release in place of the one that is there, on trial and without a restart. A disk that is full keeps nobody from going back. One that was
# built in place has no manifest, and the server then says so
leave() {
    local sequence
    sequence=$(count "$RELEASES/$1/manifest.json" sequence 2>/dev/null || echo 0)
    record "$STATE/trying" "$sequence $1" || echo "the disk is full, a start won't know that $1 is on trial" >&2
    switch "$1" || return 1
    if [[ ! -f $RELEASES/$1/manifest.json ]] || ! place "$RELEASES/$1/manifest.json" "$STATE/manifest.json"; then
        rm -f "$STATE/manifest.json" "$STATE/manifest.json.sig"
    fi
}

# An install that stopped after its release was in place and before anybody checked it: what was there comes back. The release did nothing wrong, it may
# come again
abandon() {
    local sequence="" version="" name
    [[ ! -f $STATE/trying ]] || read -r sequence version _ <"$STATE/trying" || true
    # The trial of a release from before this install isn't its own to end
    [[ -n $version && $version == "$(field "$1" version)" ]] || return 0
    name=$(installed)

    if [[ $name == "$version" ]]; then
        name=$(cat "$STATE/from" 2>/dev/null || true)
        # One that nobody ever checked is no better than this one, when there is another
        [[ $name != "$version" ]] && is_release "$name" && answered "$name" || name=$(others "$version" | sed -n 1p)
        [[ -n $name ]] || { echo "the next start of the server checks release $version, there is none before it"; return 0; }

        # Something ran on the new one already: a restart, and the check that comes with it
        if [[ "$(program)" != "$RELEASES/$name/"* ]]; then
            go_back "$name"
            echo "$(installed) is in place again"
            return 0
        fi

        # The server never stopped. Its next start has the units it came with, not the ones this install began to put there
        take_units "$name" || true
        leave "$name"
        rm -f "${STATE:?}/from"
        echo "$name is in place again"
    fi

    # The one that is there now answered before, or it is still on trial
    if [[ -z $name ]] || answered "$name"; then rm -f "${STATE:?}/trying"; else record "$STATE/trying" "$(running)"; fi
}

# Back by hand. A start doesn't take the one that is left again by itself, only the admin, who asks for it. When the one before doesn't answer, the one
# that ran is worth more than an older one, and whether it answers is known before it is left
rollback() {
    local from previous list
    lock -w 600 || fail "an install runs here, it looks after its release itself"
    from=$(installed)
    previous=$(cat "$STATE/previous" 2>/dev/null || true)
    is_release "$previous" || fail "$from has no release before it, look at journalctl -u ansekai-backend"
    [[ $previous != "$from" ]] || fail "this server is on $previous already, the release before the last one"
    not_elsewhere
    knows_its_number "$previous" || fail "the main of this network came back out of a copy or a backup, and $previous doesn't know what that means: it would charge and give orders without asking whether this machine still is the main"
    machine_there || fail "no release answers without that, nothing was changed"
    rm -f "${STATE:?}/accused"
    TRIES=10 proves_itself "$from" || echo "$from doesn't answer now" >&2
    list=$(cat "$STATE/went-back" 2>/dev/null || true)
    leave_alone "$(running)"
    go_back "$previous" "$from"

    if [[ "$(installed)" == "$from" ]]; then
        if [[ -z $list ]]; then rm -f "${STATE:?}/went-back"; else record "$STATE/went-back" "$list" || true; fi
        fail "$previous doesn't answer, $from runs again"
    fi
    echo "back on $(installed)"
}

# The main gives a release to the network once it answered here itself, a server that is no main has no release key and gives nothing
offer() {
    local manifest=$RELEASES/release-$1.json
    [[ -f $ETC/release.key && -f $manifest && -f $manifest.sig ]] || return 0
    (($1 > $(count "$RELEASES/latest.json" sequence 2>/dev/null || echo 0))) || return 0
    lead "$RELEASES/latest.json" "$manifest"
}

# The release this server runs has a new number of the main, like after an announce: only its manifest is new
# The one in the folder of the release comes last: it is what this server says it runs, without it all of this is done again
renumber() {
    local sequence number from
    sequence=$(count "$1" sequence)

    # Units and scripts that are whole stay it under the new number, also the ones of a newer release that this server went back from: they keep its name
    if system_whole && read -r number from <<<"$(cat "$STATE/system" 2>/dev/null || true)" && [[ $number =~ ^[0-9]{1,15}$ ]]; then
        ((number >= sequence)) || record "$STATE/system" "$sequence $from"
    fi

    (($(seen release) >= sequence)) || record "$STATE/release" "$sequence"
    rm -f "$STATE/went-back"
    place "$1" "$STATE/manifest.json"
    place "$1" "$ROOT/current/manifest.json"
}

# The release key of the main, made the first time and never sent anywhere
release_key() {
    if [[ ! -s $ETC/release.key ]]; then
        (umask 077 && openssl genpkey -algorithm ed25519 -out "$ETC/release.key.part")
        sync "$ETC/release.key.part"
        mv -T "$ETC/release.key.part" "$ETC/release.key"
        record "$ETC/release.pub" "$(openssl pkey -in "$ETC/release.key" -pubout)"
        echo
        echo "A release key was made: $(key_id "$ETC/release.pub")"
        echo "Sign it with the root key on your computer, then give the list to this server:"
        echo "  Ansekai/deploy/release-keys.sh sign release.pub     (copy $ETC/release.pub there first)"
        echo "  scp release-keys.json release-keys.json.sig root@<this server>:"
        echo "  $0 keys ~/release-keys.json ~/release-keys.json.sig"
    fi

    # Cut off between the two
    [[ -s $ETC/release.pub ]] || record "$ETC/release.pub" "$(openssl pkey -in "$ETC/release.key" -pubout)"
}

# Write the request of a drain with its deadline. The folder is the server's, one that keeps it from being asked isn't waited for
ask_to_end() {
    printf '{"deadline": %s}\n' "$1" | put "$UPDATE/request.json" ansekai:ansekai || { echo "the server can't be asked to end its rooms, it installs now"; return 1; }
}

# Ask the server to take no new rooms and wait until its rooms ended: empty ones close after ten minutes, the rest at the deadline
# A server that doesn't run, or runs a build from before updates, has nothing to wait for. Whatever the server does or says, this ends two minutes
# after the deadline: what waits here may be the release that mends it
drain() {
    local hours=${1:-24} waited=0 total=0 longest rooms="" at deadline last now status told=0 pid ran="" starts=0 steady=0
    [[ $hours =~ ^[0-9]{1,4}$ ]] || fail "drain takes a number of hours"
    [[ ! "$(of_server ActiveState)" =~ ^(inactive|failed)$ ]] || { echo "the server doesn't run, its rooms ended already"; return 0; }

    [[ -d $UPDATE && ! -L $UPDATE ]] || clear_away "$UPDATE"
    runuser -u ansekai -- mkdir -p "$UPDATE" 2>/dev/null 8>&- || true
    longest=$((10#$hours * 3600 + 120)) # Counted as well, somebody may set the clock back meanwhile
    last=$((($(date +%s) + 10#$hours * 3600) * 1000))

    # An update that was asked before keeps its deadline when it is closer, the admin may have brought it there. The folder is the server's, so
    # what it holds is read as whole numbers only, and the server can't put the deadline off
    if ! deadline=$(server_file "$UPDATE/request.json" | count /dev/stdin deadline 2>/dev/null) || ((deadline > last)); then
        deadline=$last
        ask_to_end "$deadline" || return 0
    fi

    echo "the server takes no new rooms, its rooms end by $(date -d "@$((deadline / 1000))")"

    while true; do
        sleep 10
        waited=$((waited + 10)) total=$((total + 10))
        now=$(($(date +%s) * 1000))

        # The server closes what is left at the deadline itself, this only waits for it a little
        ((now < deadline + 120000 && total <= longest)) || { echo "the deadline passed${rooms:+ with $rooms rooms}, it installs now"; return 0; }

        [[ ! "$(of_server ActiveState)" =~ ^(inactive|failed)$ ]] || { echo "the server doesn't run any more, its rooms ended"; return 0; }

        # The rooms of a server that dies end with it. One that starts again and again has none that last, and its next release may be what it waits for
        pid=$(of_server MainPID)
        if [[ -n $pid && $pid != 0 && $pid != "$ran" ]]; then
            [[ -z $ran ]] || starts=$((starts + 1))
            ran=$pid steady=0
            ((starts < 3)) || { echo "the server starts again and again, none of its rooms lasts: it installs now"; return 0; }
        elif ((steady += 10, steady >= 600)); then
            starts=0
        fi

        # The request went although this still waits: the server restarted, or another update ended and let it take rooms again
        if [[ ! -e $UPDATE/request.json ]]; then
            echo "the server takes rooms again, after a restart or another update: it is asked once more"
            ask_to_end "$deadline" || return 0
            waited=0
            continue
        fi

        if [[ ! -f $UPDATE/status.json ]]; then
            ((waited >= 30)) || continue
            echo "the server doesn't tell its rooms, a build from before updates: it installs now"
            return 0
        fi

        status=$(server_file "$UPDATE/status.json")

        if ! rooms=$(count /dev/stdin rooms <<<"$status" 2>/dev/null) || ! at=$(count /dev/stdin at <<<"$status" 2>/dev/null) ||
            ! deadline=$(count /dev/stdin deadline <<<"$status" 2>/dev/null); then
            echo "the server tells its rooms in a form this can't read, it installs now"
            return 0
        fi
        ((deadline <= last)) || deadline=$last

        ((now - at < 60000)) || { echo "the server stopped telling its rooms, it installs now"; return 0; }
        # Homes hear in a few seconds that this server takes no rooms, one that opened a room just before must not be cut
        ((rooms > 0 || waited < 30)) || { echo "no room is left"; return 0; }

        if ((total - told >= 300)); then
            told=$total
            echo "$rooms rooms left, the last ones end by $(date -d "@$((deadline / 1000))" '+%F %T')"
        fi
    done
}

# The server takes rooms again, after the install or when it failed
undrain() {
    [[ ! -e $UPDATE/request.json && ! -L $UPDATE/request.json ]] || clear_away "$UPDATE/request.json"
}

# The files of the players may be on a disk of their own: a mount in place of the folder or above it, or a folder elsewhere by a link or by
# ANSEKAI_STORAGE_PATH. While that disk is away a server that starts would find an empty folder, and what it takes in there is lost once the disk is back.
# Only a file of root says that there has to be one: fstab, a mount unit or the settings. systemd still knows a mount that the admin took away for good
storage_there() {
    local path unit
    local again="mount that disk and run systemctl start ansekai-backend, a server that went down without it doesn't come back by itself. Then install again"
    path=$(sed -n 's/^ANSEKAI_STORAGE_PATH=//p' "$ETC/ansekai.env" 2>/dev/null | tail -n 1 || true)
    # systemd takes a value in quotes as well
    path=$(sed "s/[[:space:]]*$//; s/^\([\"']\)\(.*\)\1$/\2/" <<<"$path")
    path=${path:-/var/lib/ansekai/storage}
    [[ $path == /var/lib/ansekai/* ]] || timeout 20 test -d "$path" || fail "$path isn't there, ANSEKAI_STORAGE_PATH in $ETC/ansekai.env names it: $again"

    # As it is written, and where its links lead
    for path in "$path" "$(readlink -m "$path")"; do
        while [[ -n $path && $path != /var/lib ]]; do
            unit=$(systemctl show -p FragmentPath --value "$(systemd-escape -p --suffix=mount "$path")" 2>/dev/null || true)
            if [[ -f $unit && $unit != /run/systemd/generator* ]] || findmnt --fstab -n -r -o TARGET 2>/dev/null | grep -qxF -- "$path"; then
                mountpoint -q "$path" || fail "$path isn't mounted, the files of the players are there: $again"
            fi
            path=${path%/*}
        done
    done
}

# A server that runs: its rooms end, then the install.sh of the release itself, it may change the system too, with a health check
install_release() {
    local manifest=$1 now=$2 target
    shift 2
    not_held
    verify "$manifest" >/dev/null
    storage_there
    work=$(mktemp -d)
    # Whatever happens the server takes rooms again, a failed install left the release it had
    trap 'undrain; rm -rf "$work"' EXIT
    tar -xzf "$(dirname "$manifest")/$(field "$manifest" package)" -C "$work" --no-same-owner ./src/Ansekai/deploy

    [[ $now == yes ]] || drain

    # A release up to 1.18 leaves the pages of a folder that is there already to who they were, its units may name another user than the ones here
    target=$RELEASES/$(field "$manifest" version)
    [[ -f $work/src/Ansekai/deploy/scripts/migrate.sh || ! -d $target ]] || own_pages "$target" "$work/src/Ansekai/deploy/systemd"
    bash "$work/src/Ansekai/deploy/install.sh" --package "$manifest" "$@"
}

# The highest sequence the main ever gave: the one it wrote down, and the manifests that are there in case that was lost
last_sequence() {
    local value highest
    value=$(cat "$ETC/release.sequence" 2>/dev/null || true)
    [[ $value =~ ^[0-9]{1,15}$ ]] || value=0
    highest=$(find "$RELEASES" -maxdepth 1 -name 'release-*.json' -printf '%f\n' | sed -nE 's/^release-([0-9]{1,15})\.json$/\1/p' | sort -n | tail -n 1)
    ((value >= ${highest:-0})) || value=$highest
    echo "$value"
}

# A manifest names a package and signs it, its path goes into the variable manifest; its sequence is one more than any before it.
# Nobody gets it yet, offer and announce do that
sign_manifest() {
    local version=$1 package=$2 sequence caddy
    sequence=$(($(last_sequence) + 1))
    manifest=$RELEASES/release-$sequence.json

    # A main on the Caddy of its repository (install.sh --update-caddy) takes every server that installs this release there too
    caddy=$([[ -f /etc/apt/sources.list.d/caddy-stable.list ]] && echo upstream || true)

    python3 -I - "$manifest" "$version" "$sequence" "$(basename "$package")" "$(sha256sum "$package" | cut -d' ' -f1)" \
        "$(uname -m)" "$(cat "${package%.tar.gz}.glibc")" "$(key_id "$ETC/release.pub")" "$caddy" <<'EOF'
import json, sys, datetime
path, version, sequence, package, sha256, arch, glibc, key, caddy = sys.argv[1:]
manifest = {"version": version, "sequence": int(sequence), "package": package, "sha256": sha256, "arch": arch, "glibc": glibc, "key": key,
            "made": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")}
if caddy:
    manifest["caddy"] = caddy
json.dump(manifest, open(path, "w"), indent=2)
EOF
    openssl pkeyutl -sign -inkey "$ETC/release.key" -rawin -in "$manifest" -out "$manifest.sig"
    # On the disk before a name leads there
    sync "$package" "$manifest" "$manifest.sig"
    record "$ETC/release.sequence" "$sequence"
}

build() {
    local from=$1 version stage package manifest
    [[ -d $from/Ansekai && -d $from/Tsunagi && -d $from/Kura ]] || fail "$from needs Ansekai, Tsunagi and Kura side by side"
    release_key
    [[ -f $ETC/release-keys.json ]] || fail "no list of release keys yet, sign the release key first (see above)"
    local allowed
    allowed=$(valid_keys)
    grep -qx "$(key_id "$ETC/release.pub")" <<<"$allowed" || fail "the list of release keys doesn't allow the release key of this server"

    if ! command -v podman >/dev/null; then
        mend_packages || echo "apt can't finish what it was stopped in, the lines above say why" >&2
        apt-get update -q
        NEEDRESTART_MODE=l apt-get install -y -q podman
    fi

    # Two builds in one tree would pack a mix of both
    mkdir -p "$WORK"
    install -d -m 700 "$LOCKS"
    exec 9>"$LOCKS/build"
    flock -n 9 || fail "another build runs here"

    say "Sources"
    mkdir -p "$WORK/src" "$WORK/deps" "$WORK/node" "$WORK/cache" "$RELEASES"

    for repository in Ansekai Tsunagi Kura Docs:Docs Ansekai-Docs:Docs; do
        local name=${repository%%:*} to=${repository##*:}
        [[ -d $from/$name ]] || continue
        rsync -a --chown=root:root --delete --exclude=.git/ --exclude=build/ --exclude=node_modules/ --exclude=.next/ --exclude=.env --exclude=.env.local \
            --exclude=automation/ --exclude=build.sh --exclude=/SDKs/ --exclude=/backend/storage/ --exclude=/backend/cache/ \
            --exclude=tsconfig.tsbuildinfo "$from/$name/" "$WORK/src/$to/"
    done

    # The docs are built only when this server runs them, their pages name the address of the site
    local docs
    docs=$(sed -n 's/^docs=//p' "$CONF" 2>/dev/null | tail -1)
    [[ -n $docs ]] || rm -rf "$WORK/src/Docs"

    say "Build in Debian 13"
    # The same paths as on the servers, the RPATH of the server and the folders it reads are written into it
    podman run --rm --network host \
        -v "$WORK/src:/opt/ansekai/src" -v "$WORK/deps:/opt/ansekai/deps" -v "$WORK/node:/opt/ansekai/node" -v "$WORK/cache:/root/.cache" \
        -e "ANSEKAI_SITE_URL=$(sed -n 's/^ANSEKAI_SITE_URL=//p' "$ETC/docs.env" 2>/dev/null)" \
        -e "ANSEKAI_BACKEND_URL=http://127.0.0.1:$(port server_port)" \
        "$IMAGE" bash -c 'bash /opt/ansekai/src/Ansekai/deploy/install.sh --build-only && ldd --version | head -1 | grep -oE "[0-9]+\.[0-9]+$" >/opt/ansekai/src/.glibc'

    say "Package"
    version=$(date -u +%Y%m%d-%H%M%S)
    stage=$(mktemp -d)
    mkdir -p "$stage/src/Ansekai/backend/build" "$stage/src/Ansekai/frontend" "$stage/deps"

    cp "$WORK/src/Ansekai/backend/build/ansekai" "$stage/src/Ansekai/backend/build/"
    for folder in migrations cql mail; do
        [[ ! -d $WORK/src/Ansekai/backend/$folder ]] || cp -a "$WORK/src/Ansekai/backend/$folder" "$stage/src/Ansekai/backend/"
    done
    cp -a "$WORK/src/Ansekai/deploy" "$stage/src/Ansekai/"
    cp -a "$WORK/deps/lib" "$stage/deps/"

    # A site is its standalone build with the server that starts it, its static files and its public folder
    site() {
        local from=$1 to=$2
        [[ -d $from/.next/standalone ]] || fail "$from wasn't built standalone, its next.config.ts needs output: \"standalone\": git pull that repository"
        mkdir -p "$to"
        cp -a "$from/.next/standalone/." "$to/"
        cp -a "$from/.next/static" "$to/.next/static"
        cp -a "$from/public" "$to/public"
        cp "$from/server.mjs" "$to/"
    }
    site "$WORK/src/Ansekai/frontend" "$stage/src/Ansekai/frontend"
    [[ ! -d $WORK/src/Docs ]] || site "$WORK/src/Docs" "$stage/src/Docs"

    package=$RELEASES/ansekai-$version.tar.gz
    chmod 755 "$stage"
    tar --owner=0 --group=0 --numeric-owner -czf "$package" -C "$stage" .
    mv "$WORK/src/.glibc" "${package%.tar.gz}.glibc"
    rm -rf "$stage"
    echo "$package, $(du -h "$package" | cut -f1)"

    # install.sh takes it from here; the nodes get it once it answers on this server
    doubt "$version" "it was built and never answered on this server"
    sign_manifest "$version" "$package"
    lead "$RELEASES/built.json" "$manifest"
    exec 9>&-
}

# A list of release keys signed on the computer of the owner, the main keeps it and gives it with every release
# A subshell, so its folder goes whatever happens
keys() (
    local list=$1 signature=$2 work sequence here
    [[ -f $ETC/root.pub ]] || fail "$ETC/root.pub is missing: copy root.pub of your computer there first"
    # What is checked is what is installed: the list may lie in a folder like /tmp, where somebody else could change it in between
    work=$(mktemp -d) || exit 1
    trap 'rm -rf "$work"' EXIT
    install -m 600 "$list" "$work/release-keys.json" && install -m 600 "$signature" "$work/release-keys.json.sig" || fail "the list can't be copied"
    list=$work/release-keys.json signature=$work/release-keys.json.sig
    openssl pkeyutl -verify -pubin -inkey "$ETC/root.pub" -rawin -in "$list" -sigfile "$signature" >/dev/null 2>&1 || fail "the list isn't signed by the root key"
    sequence=$(count "$list" sequence) || fail "the list has no sequence"
    here=$(keys_here)
    ((sequence != here)) || { echo "the list of release keys $sequence is here already"; return 0; }
    ((sequence > here && sequence >= $(seen keys))) || fail "the list isn't newer than the one here"

    # Each list under its number with its signature beside it, the name leads to the newest
    place "$list" "$ETC/release-keys-$sequence.json" || fail "the list can't be written, is the disk full?"
    lead "$ETC/release-keys.json" "$ETC/release-keys-$sequence.json" || fail "the list can't be written, is the disk full?"
    find "$ETC" -maxdepth 1 -name 'release-keys-*.json*' ! -name "release-keys-$sequence.json" ! -name "release-keys-$sequence.json.sig" -delete
    echo "the list of release keys $sequence is here: $(valid_keys | tr '\n' ' ')"
)

# A new manifest for a release this main has, with a higher sequence: how a rollback reaches the servers
announce() {
    local version=${1:-$(cat "$STATE/previous" 2>/dev/null || true)} manifest running back
    [[ -n $version && -f $RELEASES/ansekai-$version.tar.gz ]] && release_name "$version" || fail "there is no package of ${version:-a release before} here"
    running=$(running)

    # The nodes only get what answered on this server: not a release that failed here, whatever came after it, nor one that was built and never checked.
    # What an older release.sh left without any mark is for the admin to know
    if [[ $version != "${running#* }" ]]; then
        for back in $(cat "$STATE/went-back" 2>/dev/null || true); do
            [[ "$(field "$RELEASES/release-$back.json" version 2>/dev/null || true)" != "$version" ]] || fail "$version doesn't answer on this server, it went back from it"
        done
        [[ ! -f $RELEASES/$version/failed ]] || fail "$version doesn't answer on this server"
        [[ ! -f $RELEASES/ansekai-$version.unproven ]] || fail "$version isn't for the nodes: $(cat "$RELEASES/ansekai-$version.unproven")"
        [[ "$(field "$RELEASES/built.json" version 2>/dev/null || true)" != "$version" ||
            "$(count "$RELEASES/built.json" sequence)" -le "$(count "$RELEASES/latest.json" sequence 2>/dev/null || echo 0)" ]] ||
            fail "$version never ran on this server, install it here first: install.sh --package $RELEASES/built.json"
        knows_its_number "$version" || fail "this main came back out of a copy, and a server on $version would obey the machine from before as well"
    fi

    sign_manifest "$version" "$RELEASES/ansekai-$version.tar.gz"
    [[ $version != "${running#* }" ]] || renumber "$manifest"
    lead "$RELEASES/latest.json" "$manifest"
    echo "$manifest"
}

# What the database of this server knows of its network: the key, the role, its own name, the main and the other members
# As the role of the server, never as postgres: the server owns these tables, a view or a function of its own in their place would run
# as a superuser and reach a shell. The password goes in the environment of psql, ps shows arguments to everyone
# The answer is the server's too: it ends in time, it has a size, and every value of it is checked before a program gets it
network() {
    local url
    url=$(sed -n 's|^DATABASE_URL=||p' "$ETC/ansekai.env" 2>/dev/null | tail -1)
    [[ $url != *%* && $url =~ ^postgres(ql)?://([^:@/]+):([^@/]*)@([^:/]+)(:([0-9]+))?/([A-Za-z0-9_]+)$ ]] || return 9
    PGUSER=${BASH_REMATCH[2]} PGPASSWORD=${BASH_REMATCH[3]} PGHOST=${BASH_REMATCH[4]} PGPORT=${BASH_REMATCH[6]:-5432} PGDATABASE=${BASH_REMATCH[7]} PGCONNECT_TIMEOUT=10 \
        timeout 30 psql -X -tAF '|' -c "$1" 2>/dev/null | head -c 65536
}

# The address of a member by its name: a host with its port and nothing else, whatever the database holds, so curl never reads an option,
# a file or a path in it. Plain HTTP only where the settings of the server allow it to the server too
url_of() {
    local url=$1 scheme=https
    [[ $url == *://* ]] || url="https://$url"
    ! grep -qx 'ANSEKAI_INSECURE_NETWORK=true' "$ETC/ansekai.env" 2>/dev/null || scheme='https?'
    [[ $url =~ ^$scheme://([A-Za-z0-9][A-Za-z0-9.-]*|\[[0-9A-Fa-f:]+\])(:[0-9]{1,5})?$ ]] || return 1
    echo "$url"
}

# Ask one member for the release it has, the answer is written as the files release.sh reads. 2 when it answers that it has none for this server
# What this server wants goes along: a start takes the approved one, an install the main or somebody at the keyboard asked for the latest
# Its signature is only checked later, so its shape is checked here first: a member that lies gives numbers and names that can't run code or leave a folder
ask() {
    local url=$1 key=$2 into=$3 want=$4 status
    # The key goes to curl as a file of headers, as an argument ps would show it to every user of the server
    status=$(curl -sS --connect-timeout 3 --max-time 10 --max-filesize 1048576 -H @<(printf 'X-Ansekai-Network-Key: %s\n' "$key") -o "$into/answer.json" \
        -w '%{http_code}' -- "$url/api/network/release?want=$want" 2>/dev/null) || return 1
    [[ $status != 404 ]] || return 2
    [[ $status == 200 ]] || return 1
    python3 -I - "$into" <<'EOF' || return 1
import json, re, sys
folder = sys.argv[1]
answer = json.load(open(f"{folder}/answer.json"))
manifest = json.loads(answer["manifest"])
keys = json.loads(answer["keys"])
whole = lambda value: type(value) is int and 0 <= value < 1 << 53
version = manifest.get("version") if isinstance(manifest, dict) else None

if not (isinstance(manifest, dict) and isinstance(keys, dict) and whole(manifest.get("sequence")) and whole(keys.get("sequence"))
        and isinstance(version, str) and re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._+-]{0,63}", version) and ".." not in version
        and manifest.get("package") == f"ansekai-{version}.tar.gz"):
    sys.exit("the answer isn't a release")

open(f"{folder}/manifest.json", "w").write(answer["manifest"])
open(f"{folder}/manifest.json.sig", "wb").write(bytes.fromhex(answer["signature"]))
open(f"{folder}/release-keys.json", "w").write(answer["keys"])
open(f"{folder}/release-keys.json.sig", "wb").write(bytes.fromhex(answer["keysSignature"]))
EOF
}

# Whether the answer of a member is a release its signatures hold for, with the newer list of release keys of the answer and of this server:
# only such an answer counts, one that isn't can't hide the release of the others behind a higher sequence
holds() (
    local list=$1/release-keys.json
    (($(count "$list" sequence) >= $(keys_here))) || list=$ETC/release-keys.json
    signed "$1/manifest.json" "$list"
)

# The newest release of the network, written into the releases of this server with its package: the main first, members when the main
# doesn't answer, the highest sequence of what they say; signatures decide what is installed, so it doesn't matter who gave it
# It prints the manifest, nothing when there is nothing newer; a subshell, so its folder goes whatever happens
find_release() (
    local want=$1 settings key key_id key_secret role name main source url best="" best_sequence=-1 work answered=0 code
    work=$(mktemp -d) || exit 1
    trap 'rm -rf "$work"' EXIT

    settings=$(network "SELECT network_id, network_secret, role, node_name FROM site_settings LIMIT 1") || true
    IFS='|' read -r key_id key_secret role name <<<"$settings"
    [[ $role == node && -n $key_id ]] || { echo "not a node of a network, nothing to take" >&2; exit 0; }
    key_secret=$(unlock "$key_secret") || { echo "the network secret can't be opened with $ETC/secret.key, nothing to take" >&2; exit 1; }
    key="ansekai-net:$key_id:$key_secret"
    [[ $key =~ ^ansekai-net:[0-9A-Za-z_-]+:[0-9A-Za-z_-]+$ ]] || { echo "the network key of this server isn't one, nothing to take" >&2; exit 1; }
    main=$(network "SELECT name FROM network_members WHERE role = 'main' LIMIT 1")

    local -a sources=()
    [[ -z $main ]] || sources+=("$main")
    # The members seen last are the likeliest to answer, this server itself isn't asked
    mapfile -t -O "${#sources[@]}" sources < <(network "SELECT name FROM network_members WHERE role = 'node' ORDER BY last_seen DESC LIMIT 9" | grep -vxF -- "$name" | head -8)

    for source in "${sources[@]}"; do
        [[ -n $source ]] || continue
        url=$(url_of "$source") || { printf '%q is no address of a member, it is left out\n' "$source" >&2; continue; }
        mkdir -p "$work/$answered"

        code=0
        ask "$url" "$key" "$work/$answered" "$want" || code=$?

        if ((code == 2)); then
            echo "$source has no release for this server now" >&2
            # What the main holds back isn't taken from a member that has it
            [[ $source != "$main" ]] || exit 0
        elif ((code != 0)); then
            echo "$source didn't answer" >&2
        elif ! holds "$work/$answered" >&2; then
            echo "$source gave a release that isn't signed as it should, it is left out" >&2
        else
            local sequence
            sequence=$(count "$work/$answered/manifest.json" sequence)

            if ((sequence > best_sequence)); then
                best_sequence=$sequence
                best=$answered
                echo "$source has release $(field "$work/$answered/manifest.json" version), sequence $sequence" >&2
            fi

            # The main is the one that names the release, members only stand in for it
            [[ $source != "$main" ]] || break
        fi

        answered=$((answered + 1))
    done

    [[ -n $best ]] || { echo "no member gave a release, this server keeps release $(cat "$RELEASES/../current/version" 2>/dev/null || echo none)" >&2; exit 0; }

    local version installed
    version=$(field "$work/$best/manifest.json" version)
    installed=$(running)
    # Members that are behind while the main is away have nothing newer for this server
    ((best_sequence > ${installed%% *})) || { echo "release ${installed#* }, nothing newer to take" >&2; exit 0; }
    local saw
    saw=$(seen release) || exit 1
    ((best_sequence >= saw)) || { echo "release $version is older than one this server saw ($best_sequence < $saw), it is left out" >&2; exit 0; }

    # A start leaves alone what failed here, only the admin tries it again
    if [[ $want == approved ]] && left "$best_sequence"; then
        echo "this server went back from release $version, it takes it again when the admin asks" >&2
        exit 0
    fi

    # A newer list of release keys comes first, it may be what lets the new release in
    if (($(count "$work/$best/release-keys.json" sequence) > $(keys_here))); then
        keys "$work/$best/release-keys.json" "$work/$best/release-keys.json.sig" >&2 || exit 1
    fi

    # Signed by the list that is here now, before its package name names a file or its sequence a manifest here
    signed "$work/$best/manifest.json" >&2

    local package manifest
    package=$(field "$work/$best/manifest.json" package)
    manifest=$RELEASES/release-$best_sequence.json
    mkdir -p "$RELEASES"
    place "$work/$best/manifest.json" "$manifest" || exit 1

    # What runs here with a new number of the main needs no package
    ! only_a_number "$manifest" || { echo "$manifest"; exit 0; }

    # Only the package the manifest names is kept, the next member is asked when one gives something else
    if [[ ! -f $RELEASES/$package ]] || ! is_package "$RELEASES/$package" "$manifest"; then
        rm -f "$RELEASES/$package"

        for source in "${sources[@]}"; do
            url=$(url_of "$source") || continue
            echo "taking $package from $source" >&2
            curl -fsS --connect-timeout 3 --max-time 600 --max-filesize "$MAX_PACKAGE" -H @<(printf 'X-Ansekai-Network-Key: %s\n' "$key") \
                -G --data-urlencode "name=$package" -o "$RELEASES/$package.part" -- "$url/api/network/release/package" &&
                is_package "$RELEASES/$package.part" "$manifest" && sync "$RELEASES/$package.part" && mv "$RELEASES/$package.part" "$RELEASES/$package" && break
            rm -f "$RELEASES/$package.part"
        done
    fi

    [[ -f $RELEASES/$package ]] || fail "no member gave $package"
    verify "$manifest" >/dev/null
    echo "$manifest"
)

# What a take of the rollout of the main is doing, the id is the one of its request; without one nothing is written
report() {
    [[ -n ${TAKE_ID:-} ]] || return 0
    # The message is a line of a log, whatever bytes are in it: half a letter would make a text no server reads
    python3 -I -c '
import json, os, sys, time
take, state, message, sequence = sys.argv[1:]
message = os.fsencode(message).decode(errors="replace")[:500]
print(json.dumps({"id": int(take), "state": state, "message": message, "sequence": int(sequence), "at": int(time.time() * 1000)}))' \
        "$TAKE_ID" "$1" "${2:-}" "${3:-0}" | put "$UPDATE/take-state.json" || true
}

# A node takes the release of its network when asked, the latest one, and after its start, the one the main approved
update() {
    local want=$1 now=$2 manifest newer
    finish_packages

    # A release still on trial, like after a power cut in the middle of an install, has its health check first
    if [[ -f $STATE/trying ]]; then
        lock -w 1800 || fail "another install runs here, it doesn't end"
        attempt confirm --started
        let_go
        # The one that failed is known now, and another one runs. With none that answers the release this looks for may be the one that mends it
        ((outcome == 0)) || { [[ -f $STATE/trying ]] && machine_there; } || exit 1
    fi

    [[ ! -f $ETC/hold-release ]] || { echo "$ETC/hold-release is there, this server keeps its release"; report held "$ETC/hold-release is there"; return 0; }

    manifest=$(find_release "$want")
    [[ -n $manifest ]] || manifest=$(unfinished "$want")
    [[ -n $manifest ]] || { nothing_newer; return 0; }
    only_a_number "$manifest" || storage_there

    # A rollout may go on for days: once the rooms ended, a release that came out meanwhile goes in instead
    if [[ $now != yes ]] && ! only_a_number "$manifest"; then
        report draining "" "$(count "$manifest" sequence)"
        trap 'undrain' EXIT
        drain
        newer=$(find_release "$want" || true)
        [[ -z $newer ]] || manifest=$newer
        # Another install, like one of ship.sh, may have brought it while this one waited
        (($(count "$manifest" sequence) > $(running | cut -d' ' -f1))) || ! system_whole || { nothing_newer; return 0; }
    fi

    if only_a_number "$manifest"; then
        renumber "$manifest"
        echo "release $(field "$manifest" version) runs here already, it has the sequence $(count "$manifest" sequence) now"
    else
        report installing "" "$(count "$manifest" sequence)"
        install_release "$manifest" yes
    fi

    report done "" "$(count "$manifest" sequence)"
}

# The release that runs here once more, when its install was cut off before the units and scripts around the server were done. A start tries that once
# for a release, one that can't be finished shouldn't empty the server at every start; the main and the admin ask as often as they want
unfinished() {
    local want=$1 now sequence manifest package
    ! system_whole || return 0
    now=$(running)
    sequence=${now%% *}
    manifest=$RELEASES/release-$sequence.json
    [[ -f $manifest && -f $manifest.sig ]] || place "$ROOT/current/manifest.json" "$manifest" || return 0
    package=$RELEASES/$(field "$manifest" package)
    [[ -f $package ]] || { echo "the install of release ${now#* } was never finished and its package is gone, ship.sh brings it again" >&2; return 0; }
    # Known before the rooms end: after a newer release was here the install would refuse this one
    (verify "$manifest") >/dev/null 2>&1 || { echo "the units and scripts here aren't the ones of release ${now#* } and it can't be installed again, the next release brings its own" >&2; return 0; }

    if [[ $want == approved ]]; then
        [[ "$(cat "$STATE/finished" 2>/dev/null || true)" != "$sequence" ]] || { echo "the install of release ${now#* } was never finished, ansekai-release update tries it again" >&2; return 0; }
        record "$STATE/finished" "$sequence"
    fi

    echo "the install of release ${now#* } was cut off before its units and scripts were done, it is installed once more" >&2
    echo "$manifest"
}

# The main reads from it that a node has the release already
nothing_newer() {
    report nothing "no newer release in the network" "$(running | cut -d' ' -f1)"
}

runs_already() { [[ "$(field "$1" version)" == "$(running | cut -d' ' -f2)" ]]; }

# Whether a manifest only gives what runs here a new number. A server that runs reads it by itself; one of a release from before, which brings no
# migrate.sh, only looks when it starts, so it is installed like any other, and so is one whose install was cut off
only_a_number() { runs_already "$1" && [[ -f $ROOT/current/src/Ansekai/deploy/scripts/migrate.sh ]] && system_whole; }

# The end of lock(), for a script that goes on
let_go() {
    exec 8>&-
    unset ANSEKAI_INSTALL_LOCK
}

# What apt was stopped in the middle of: packages that are unpacked and not set up, PostgreSQL or Caddy among them. install.sh asks before its first
# package, and leaves its number in the folder packages while apt works for it, so that a start after a cut finishes them too
mend_packages() {
    local try said=""
    local -x DEBIAN_FRONTEND=noninteractive NEEDRESTART_MODE=l LC_ALL=C.UTF-8

    # Whoever uses apt right now has its lock and ends on its own. Any other error is one of a package, waiting doesn't mend it
    for try in $(seq 1 120); do
        ! said=$(dpkg --force-confold --configure -a 2>&1 8>&-) || break
        grep -qE '^dpkg: error: dpkg .* lock was locked by ' <<<"$said" || break
        ((try % 12 != 1)) || echo "another program uses apt, this waits for it"
        sleep 5
    done
    [[ -z $said ]] || echo "$said"

    # Nothing is removed for it: what the admin installed beside this and apt finds wrong is for the admin
    apt-get -o DPkg::Lock::Timeout=600 -y -q -o Dpkg::Options::=--force-confold --no-remove -f install 8>&-
}

# The numbers of installs that ended without a word. One that is at work looks after its packages itself
packages_left() {
    local file left=1
    for file in "$STATE"/packages/*; do
        [[ ! -f $file || "$(tr '\0' ' ' 2>/dev/null <"/proc/${file##*/}/cmdline" || true)" == *install.sh* ]] || left=0
    done
    return "$left"
}

# Once for each cut: a package that can't be set up is no reason to try it at every start, the next install does it before its first package again
finish_packages() {
    local package file
    packages_left || return 0
    echo "the last install was cut off while apt worked, its packages are finished first"
    # Under a name of no process until this is done: a cut in here leaves them for the next start
    for file in "$STATE"/packages/*; do
        [[ $file == */cut.* || "$(tr '\0' ' ' 2>/dev/null <"/proc/${file##*/}/cmdline" || true)" == *install.sh* ]] || mv -T "$file" "${file%/*}/cut.${file##*/}" 2>/dev/null || true
    done
    mend_packages || echo "apt can't finish them, the lines above say why: the next install tries it again" >&2

    # Caddy moves to its own repository by a removal and an install, a cut between the two left none
    for package in postgresql caddy; do
        dpkg-query -W -f '${db:Status-Status}' "$package" 2>/dev/null | grep -qx installed ||
            DEBIAN_FRONTEND=noninteractive NEEDRESTART_MODE=l apt-get -o DPkg::Lock::Timeout=600 -y -q -o Dpkg::Options::=--force-confold --no-remove install "$package" 8>&- ||
            echo "$package isn't installed and apt can't bring it, the next install tries it again" >&2
    done
    rm -f "${STATE:?}"/packages/cut.*
}

# Before the services start: what is left of the time before goes, and what this start has to do about releases waits until they run. Nothing is put in
# place here: a release is more than its files, install.sh brings the rest and restarts the server itself, with a health check and a way back
start_update() {
    # An install restarts the server itself and looks after its release, a start in the middle of it takes nothing else
    lock -n || { echo "an install runs here, it decides about the release"; return 0; }
    # A release on trial comes before anything that may take its time here, its check starts with the server
    [[ ! -f $STATE/trying ]] || systemctl start --no-block ansekai-release-confirm.service || true
    # An install that went with its machine may have left the server without its folder for a moment
    links
    # A server that starts has no rooms, a request for an update from before it stopped is over
    undrain

    # What the main asked for before is worth no start that fails
    (resume_take) || true

    if [[ -f $STATE/trying ]]; then
        echo "the release that is in place was never checked, that comes first"
    elif packages_left; then
        echo "the last install was cut off while apt worked, its packages come first"
        look_after_start
    elif ! system_whole; then
        # An install or a way back that was cut off, this starts on units nobody checked
        look_after_start
    elif [[ -e $KEEP ]]; then
        rm -f "$KEEP"
        echo "a restart that isn't about releases, this server keeps its own"
    elif [[ -f $ETC/hold-release ]]; then
        echo "$ETC/hold-release is there, this server keeps its release"
    else
        look_after_start
    fi
}

# A server that runs looks for the release the main approved, with the unit that takes one for a rollout: only one of them runs, and rooms end first
look_after_start() {
    systemctl start --no-block ansekai-release-take.service || echo "the release of the network is looked for at the next start"
}

# The machine went down in the middle of a take the main asked for: it goes on after the start, once, the main still waits for its end
resume_take() {
    local state id
    state=$(server_file "$UPDATE/take-state.json" 8192)
    id=$(count /dev/stdin id <<<"$state" 2>/dev/null) || return 0
    [[ "$(field /dev/stdin state <<<"$state" 2>/dev/null || true)" =~ ^(checking|draining|installing)$ ]] || return 0
    # It is at work: only the server restarted
    [[ "$(systemctl show -p ActiveState --value ansekai-release-take 2>/dev/null || true)" != activating ]] || return 0

    if [[ "$(cat "$STATE/resumed" 2>/dev/null || true)" != "$id" ]]; then
        record "$STATE/resumed" "$id" || return 0
        printf '{"id": %s}\n' "$id" | put "$UPDATE/take.json" ansekai:ansekai || return 0
        echo "the update from before the restart goes on"
    else
        TAKE_ID=$id report failed "the machine went down twice in the middle of the update"
    fi
}

# The rollout of the main asked for the release with take.json, without one this server started. A unit of systemd runs this as root
# A copy of this script does the work: the install puts a new ansekai-release in place, and this one must not read a changed file
take() {
    local id="" copy code=0 want=--approved log=$STATE/start.log

    # What the server wrote is a number and nothing else, and it goes whatever it is: while it is there the unit starts this again
    # What the main asks for is never older than what a start would take, and only that is told to the main
    if [[ -e $UPDATE/take.json || -L $UPDATE/take.json ]]; then
        id=$(server_file "$UPDATE/take.json" | count /dev/stdin id 2>/dev/null) || id=0
        want="" log=$STATE/take.log
        clear_away "$UPDATE/take.json"
    fi

    copy=$(mktemp)
    cp "$0" "$copy"

    TAKE_ID=$id report checking
    own_state
    # The journal gets the log as well, who reads that isn't always root: the install names the place of the setup code there and not the code
    install -m 600 /dev/null "$log"
    ANSEKAI_HIDE_CODE=yes TAKE_ID=$id bash "$copy" update $want >"$log" 2>&1 || code=$?
    rm -f "$copy"
    cat "$log"
    ((code == 0)) || TAKE_ID=$id report failed "$(grep -av '^\s*$' "$log" | tail -1 | LC_ALL=C sed 's/\x1b\[[0-9;]*m//g')"

    # The unit has no limit of starts, a server that writes take.json over and over gets one of these every few seconds
    [[ -z $id ]] || ((SECONDS >= 5)) || sleep $((5 - SECONDS))
    return "$code"
}

# The terminal may go at any point, like with a lost SSH, and what changes this server goes on to its end: the work writes to a log, and only the
# program that shows the log knows of the terminal. Ctrl+C still stops the work itself, which then cleans up
on_its_own() {
    local name=$1 log=$STATE/$1.log
    shift
    trap '' HUP
    export ANSEKAI_LOGGED=1
    [[ ! -f $log ]] || mv -f "$log" "$log.1"
    install -m 600 /dev/null "$log"
    set +e
    bash "$0" "$name" "$@" 2>&1 | (trap '' INT TERM; exec tee --output-error=warn -a "$log" 2>/dev/null)
    exit "${PIPESTATUS[0]}"
}

[[ $# -ge 1 ]] || { sed -n '2,19p' "$0"; exit 2; }
command=$1
shift
[[ $command != update || ${1:-} != --boot ]] || AWAY=10
[[ $EUID -ne 0 ]] || own_state

# This machine isn't the server now, restore.sh fills it or took the server away: whatever a timer, a start or somebody at the keyboard wants, nothing is
# installed or started here. While it is filled the install itself is the one exception
if [[ $command =~ ^(update|take|rollback|confirm|install|apply)$ ]]; then
    [[ ! -d $ETC/moved ]] || fail "this server moved to another machine and doesn't run here any more"
    [[ ! -d $ETC/restoring || $command == install || $command == apply ]] || fail "this server is being brought back out of a copy, restore.sh on the computer of the owner starts it"
fi

# What a script or a unit started writes to a file or to the journal and has no terminal to lose
if [[ $EUID -eq 0 && $command =~ ^(update|install|apply|rollback|confirm)$ && "${1:-}" != --boot && -z ${ANSEKAI_LOGGED:-}${INVOCATION_ID:-} && ! -f /dev/stdout ]]; then
    on_its_own "$command" "$@"
fi

case "$command" in
    build) [[ $EUID -eq 0 ]] || fail "run as root"; build "${1:?the folder of the code}" ;;
    keys) [[ $EUID -eq 0 ]] || fail "run as root"; keys "${1:?the list}" "${2:?its signature}" ;;
    announce) [[ $EUID -eq 0 ]] || fail "run as root"; announce "${1:-}" ;;
    verify) verify "${1:?a manifest}" ;;
    apply) [[ $EUID -eq 0 ]] || fail "run as root"; apply "${1:?a manifest}" "$([[ ${2:-} == --no-restart ]] && echo no || echo yes)" ;;
    rollback) [[ $EUID -eq 0 ]] || fail "run as root"; rollback ;;
    # Who installs has the lock and calls this itself. The unit after a start waits for an install that runs: one that is cut off leaves its release
    # to this, and only then the start looks for another
    confirm)
        [[ $EUID -eq 0 ]] || fail "run as root"
        lock -n || { echo "an install runs here, this waits for its end"; lock -w 9000 || fail "the install doesn't end"; }
        finish_packages
        attempt confirm "${1:-}"
        ((outcome != 75)) || exit 75
        # One that went back stays with what it has, once its units and scripts are its own
        ((outcome == 0)) || ! system_whole || exit 1
        [[ ${1:-} != --started ]] || look_after_start
        exit "$outcome"
        ;;
    # install.sh stopped after the release was in place and before its health check
    abandon) [[ $EUID -eq 0 ]] || fail "run as root"; lock -w 600 || fail "another install runs here"; abandon "${1:?the manifest of the install}" ;;
    health) health ;;
    # install.sh before its first package, and for a server that builds its own code, which has no release that names its Node.js
    mend-packages) [[ $EUID -eq 0 ]] || fail "run as root"; mend_packages ;;
    node) [[ $EUID -eq 0 ]] || fail "run as root"; turn_node "${1:?a version}"; tidy_nodes "$(find "$RELEASES" -mindepth 1 -maxdepth 1 -type d ! -name '.*' -printf '%f\n' 2>/dev/null || true)" ;;
    storage) storage_there ;;
    # Whether the release of a manifest runs here already, checked and with its units and scripts
    here) [[ "$(running)" == "$(count "$1" sequence) $(field "$1" version)" && ! -e $STATE/trying ]] && answered "$(installed)" && system_whole ;;
    # What install.sh changes around the server is of no release until it is done with it. Then the one try of a start counts anew, a later cut has its own
    system)
        [[ $EUID -eq 0 ]] || fail "run as root"
        if [[ ${1:-} == done ]]; then
            record "$STATE/system" "$(running)"
            rm -f "${STATE:?}/finished"
        else
            record "$STATE/system" none
        fi
        ;;
    update)
        [[ $EUID -eq 0 ]] || fail "run as root"
        case "${1:-}" in
            --boot) start_update ;;
            --approved) update approved no ;;
            *) update latest "$([[ ${1:-} == --now ]] && echo yes || echo no)" ;;
        esac
        ;;
    take) [[ $EUID -eq 0 ]] || fail "run as root"; take ;;
    install)
        [[ $EUID -eq 0 ]] || fail "run as root"
        manifest=${1:?a manifest}
        shift
        now=no
        [[ ${1:-} != --now ]] || { now=yes; shift; }
        [[ ${1:-} != -- ]] || shift
        install_release "$manifest" "$now" "$@"
        ;;
    # By hand, like before a reboot: the server stays without new rooms until undrain or its next start
    drain) [[ $EUID -eq 0 ]] || fail "run as root"; drain "${1:-24}"; echo "no new rooms until release.sh undrain or the next start" ;;
    undrain) [[ $EUID -eq 0 ]] || fail "run as root"; undrain ;;
    *) fail "unknown command $command" ;;
esac
