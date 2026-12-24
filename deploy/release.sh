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
#   release.sh update [--boot | --now]                                on a node: take the release of the network, from the main or a member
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
# A release that was put in place is on trial (the file trying) until the server and the panel answered on it. Whatever stops an install in
# between, a power cut too, the next start of the server finishes the trial: it stays, or the release before comes back. Only a release that
# answered on the main is given to the nodes, and what a server says it runs comes from the folder it runs from.

set -euo pipefail

ROOT=/opt/ansekai
RELEASES=$ROOT/releases
WORK=$ROOT/build             # The tree the container builds in, with its caches
ETC=/etc/ansekai
STATE=/var/lib/ansekai-release   # Root keeps what it installed apart, the server can't write here or roll it back
OLD_STATE=/var/lib/ansekai/release
UPDATE=/var/lib/ansekai/update    # The server reads a request for an update here and tells how many rooms it has left
CONF=$ETC/install.conf
# Named by its digest, so what the tag points at tomorrow builds nothing here; the packages in it are the newest of apt either way
IMAGE=docker.io/library/debian:13@sha256:db311a288aef4e4e0a3c2c1de9a948150774c7a16ac449fc117c899faff8902c
MAX_PACKAGE=1073741824           # Bytes, a member that gives more than a package ever has fills no disk
KEEP=/run/ansekai-keep-release    # The next start of the server looks for no release, like after a renewed certificate

say() { printf '\n\033[1m== %s\033[0m\n' "$*"; }
fail() { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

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

# Write a file of root whole: after a power cut or on a full disk it holds the old text or the new one, never half of one
record() {
    local path=$1
    shift
    { printf '%s\n' "$*" >"$path.part" && chmod 644 "$path.part" && sync "$path.part" && mv -T "$path.part" "$path"; } || { unlink "$path.part"; return 1; }
}

# A manifest and its signature in another folder, whole as well
place() {
    local file
    for file in "" .sig; do
        { cp "$1$file" "$2$file.part" && chmod 644 "$2$file.part" && sync "$2$file.part" && mv -T "$2$file.part" "$2$file"; } || { unlink "$2$file.part"; return 1; }
    done
}

# One install at a time. Who holds the lock looks after its release itself, the scripts it starts know that it does
lock() {
    [[ -z ${ANSEKAI_INSTALL_LOCK:-} ]] || return 0
    exec 8>"$STATE/install.lock"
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

# A name of a release, the same rule as in a manifest: it goes into paths
release_name() { [[ $1 =~ ^[0-9A-Za-z][0-9A-Za-z._+-]{0,63}$ && $1 != *..* ]]; }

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
            [[ ! $value =~ ^[0-9]{1,18}$ || -e $STATE/$name ]] || printf '%s\n' "$value" >"$STATE/$name"
        done
        value=$(server_file "$OLD_STATE/previous" 80)
        value=${value%$'\n'}
        ! release_name "$value" || [[ -e $STATE/previous ]] || printf '%s\n' "$value" >"$STATE/previous"
    fi

    touch "$STATE/moved"
    rm -rf "$OLD_STATE"
}

# Write stdin to a file of the server's folder: a new file renamed over it, never through a link the server could have put there.
# The folder is the server's, it can swap any name in it: the mode and the owner go to the open file itself, no call follows a name but the rename
put() {
    local path=$1 owner=${2:-root:root}
    # A file can't be renamed over a folder, one the server put there goes
    [[ ! -d $path || -L $path ]] || rm -rf -- "$path"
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
' "$path" "$owner" || fail "can't write $path"
}

# A list of release keys, the one of this server unless another is named, checked with the root key: the ids it lets sign, one per line
valid_keys() {
    local list=${1:-$ETC/release-keys.json}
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

health() {
    local server=${1:-$(port server_port)} panel=${2:-$(port panel_port)} pid before="" steady=0

    for _ in $(seq 1 50); do
        # Any answer counts, like for the watchdog: a 503 of a database that is away is a server that runs, and a node answers 404
        # to the site and the panel it doesn't show; only a server that takes no connection is down
        if [[ "$(curl -s -o /dev/null -w '%{http_code}' --max-time 2 "http://127.0.0.1:${server:-4000}/api/health")" =~ ^[1-5] ]] &&
            [[ "$(curl -s -o /dev/null -w '%{http_code}' --max-time 5 "http://127.0.0.1:${panel:-3000}/")" =~ ^[1-5] ]]; then
            # The same process for ten seconds: a server that comes up and dies again answers in between as well
            pid=$(systemctl show -p MainPID --value ansekai-backend 2>/dev/null || true)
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

restart() {
    systemctl daemon-reload
    systemctl restart ansekai-backend ansekai-panel
    ! systemctl is-enabled --quiet ansekai-docs 2>/dev/null || systemctl restart ansekai-docs
}

# The first package on a server that was built in place: its tree becomes a release of its own, the one a failure goes back to
adopt() {
    local name part
    [[ ! -L $ROOT/current ]] || return 0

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
    for part in src deps; do
        [[ ! -d $ROOT/$part || -L $ROOT/$part || -e $RELEASES/$name/$part ]] || mv "$ROOT/$part" "$RELEASES/$name/$part"
    done
    ln -sfn "releases/$name" "$ROOT/current"
}

# The pages write their own cache while they run, the panel and the docs each as a user of their own. Done at every switch: a release that an
# older release.sh unpacked, or one applied by hand before install.sh made the users, gets them too
own_pages() {
    local user folder

    for folder in "ansekai-web $1/src/Ansekai/frontend/.next" "ansekai-docs $1/src/Docs/.next"; do
        user=${folder%% *}
        folder=${folder#* }
        [[ -d $folder ]] || continue
        id "$user" >/dev/null 2>&1 || useradd --system --home-dir /nonexistent --no-create-home --shell /usr/sbin/nologin "$user"
        chown -R "$user:$user" "$folder"
    done
}

# Point current at a release, the switch is one rename so a server never sees half of two releases
switch() {
    own_pages "$RELEASES/$1"
    ln -sfn "releases/$1" "$ROOT/current.next"
    mv -T "$ROOT/current.next" "$ROOT/current"
    [[ -L $ROOT/src ]] || ln -sfn current/src "$ROOT/src"
    [[ -L $ROOT/deps ]] || ln -sfn current/deps "$ROOT/deps"
    sync "$ROOT"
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

apply() {
    local manifest=$1 restart=${2:-yes} version sequence folder target previous
    verify "$manifest"
    [[ ! -f $ETC/hold-release ]] || { echo "$ETC/hold-release is there, this server keeps its release"; return 0; }
    lock -w 7200 || fail "another install runs here, it doesn't end"

    version=$(field "$manifest" version)
    sequence=$(count "$manifest" sequence)
    release_name "$version" || fail "$(printf '%q' "$version") is no name of a release"
    folder=$(dirname "$manifest")
    target=$RELEASES/$version
    mkdir -p "$RELEASES"
    own_state

    # One that failed here before is unpacked again, its files may be what was wrong with it
    if [[ -d $target && "$(cat "$STATE/went-back" 2>/dev/null || true)" == "$sequence" && "$(installed)" != "$version" ]]; then
        rm -rf "${target:?}.failed"
        mv -T "$target" "$target.failed"
        rm -rf "${target:?}.failed"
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

    adopt
    previous=$(installed)

    # The release before keeps its manifest beside it, with it this server says what it runs after it went back
    if [[ -n $previous && ! -f $RELEASES/$previous/manifest.json && "$(field "$STATE/manifest.json" version 2>/dev/null || true)" == "$previous" ]]; then
        place "$STATE/manifest.json" "$RELEASES/$previous/manifest.json"
    fi

    # A release without the docs keeps the docs this server runs
    if [[ ! -d $target/src/Docs && -n $previous && -d $RELEASES/$previous/src/Docs ]]; then
        rm -rf "$target/src/Docs.part"
        cp -a "$RELEASES/$previous/src/Docs" "$target/src/Docs.part"
        mv "$target/src/Docs.part" "$target/src/Docs"
    fi

    migrate "$version" || fail "the migrations of release $version didn't run, this server keeps ${previous:-what it has}"

    # On trial before it is in place: whatever stops this from here on, the next start knows that nobody checked the release yet
    # The release that runs here already had its trial, installed again it only looks after the system around it
    [[ "$previous" == "$version" ]] || record "$STATE/trying" "$sequence $version"
    place "$manifest" "$target/manifest.json"
    [[ -z $previous || "$previous" == "$version" ]] || record "$STATE/previous" "$previous"
    switch "$version"
    place "$manifest" "$STATE/manifest.json"
    record "$STATE/keys" "$(field "$ETC/release-keys.json" sequence)"
    prune

    if [[ $restart == yes ]]; then
        restart
        confirm
        echo "release $version is installed"
    else
        echo "release $version is in place"
    fi
}

# Three releases stay: this one, the one before and one more, and as many packages. The ones in use stay by their names, a clock that was wrong for a
# day must not take one of them
prune() {
    local keep
    keep=$(printf '%s\n' "$(installed)" "$(cat "$STATE/previous" 2>/dev/null || true)" "$(field "$RELEASES/latest.json" version 2>/dev/null || true)" | grep . | sort -u)
    find "$RELEASES" -mindepth 1 -maxdepth 1 -type d ! -name '*.part' ! -name '.*' -printf '%T@ %f\n' | sort -rn | cut -d' ' -f2 |
        { grep -vxFf <(echo "$keep") || true; } | tail -n +2 | while read -r old; do rm -rf "${RELEASES:?}/$old"; done
    find "$RELEASES" -maxdepth 1 -name 'ansekai-*.tar.gz' -printf '%T@ %p\n' | sort -rn | cut -d' ' -f2 |
        { grep -vxFf <(sed "s|.*|$RELEASES/ansekai-&.tar.gz|" <<<"$keep") || true; } | tail -n +2 | xargs -r rm -f
}

# The file the server runs, its path names the release; nothing when it doesn't run
program() {
    readlink "/proc/$(systemctl show -p MainPID --value ansekai-backend 2>/dev/null || echo 0)/exe" 2>/dev/null || true
}

# The trial of a release that is in place: it answers and is the one of this server from now on, or the one before comes back
confirm() {
    local sequence="" version=""
    [[ ! -f $STATE/trying ]] || read -r sequence version <"$STATE/trying" || true

    # Nothing on trial, or the install stopped before the release was in place
    if [[ -z $version || "$(installed)" != "$version" || ! $sequence =~ ^[0-9]{1,18}$ ]]; then
        rm -f "$STATE/trying"
        health || fail "the server doesn't answer, look at journalctl -u ansekai-backend"
        return 0
    fi

    # The answers have to come from this release: a server that wasn't restarted since the switch still runs the one before
    [[ "$(program)" != "$RELEASES/"* || "$(program)" == "$RELEASES/$version/"* ]] || restart

    if health; then
        (($(seen release) >= sequence)) || record "$STATE/release" "$sequence" || true
        rm -f "$STATE/trying" "$STATE/went-back"
        offer "$sequence"
        echo "release $version answers"
        return 0
    fi

    echo "release $version doesn't answer" >&2
    go_back
    fail "release $version failed its health check, $(installed) runs again"
}

# Back to the release before, a start doesn't take the one that is left again by itself: only the admin, who asks for it
go_back() {
    local from previous sequence
    from=$(installed)
    previous=$(cat "$STATE/previous" 2>/dev/null || true)
    [[ -n $previous && -d $RELEASES/$previous ]] && release_name "$previous" || fail "$from has no release before it, look at journalctl -u ansekai-backend"
    [[ $previous != "$from" ]] || fail "this server is on $previous already, the release before the last one"
    sequence=$(running)

    # A disk that is full keeps nobody from going back
    ((${sequence%% *} == 0)) || record "$STATE/went-back" "${sequence%% *}" || true
    leave "$previous"
    restart
    health || fail "$previous doesn't answer either, look at journalctl -u ansekai-backend"
}

# Another release in place of the one that is there, without a restart. One that was built in place has no manifest, and the server then says so
leave() {
    switch "$1"
    if [[ ! -f $RELEASES/$1/manifest.json ]] || ! place "$RELEASES/$1/manifest.json" "$STATE/manifest.json"; then
        rm -f "$STATE/manifest.json" "$STATE/manifest.json.sig"
    fi
    rm -f "$STATE/trying"
}

# An install that stopped after its release was in place and before anybody checked it: the release before comes back, and restarts only when
# something ran on the new one already. The release did nothing wrong, it may come again
abandon() {
    local sequence="" version="" previous
    [[ ! -f $STATE/trying ]] || read -r sequence version <"$STATE/trying" || true
    previous=$(cat "$STATE/previous" 2>/dev/null || true)
    [[ -n $version && "$(installed)" == "$version" ]] || { rm -f "$STATE/trying"; return 0; }

    if [[ -z $previous || $previous == "$version" || ! -d $RELEASES/$previous ]] || ! release_name "$previous"; then
        echo "the next start of the server checks release $version, there is none before it"
        return 0
    fi

    leave "$previous"
    [[ "$(program)" == "$RELEASES/$previous/"* ]] || restart
    echo "$previous is in place again"
}

rollback() {
    lock -w 600 || fail "an install runs here, it looks after its release itself"
    go_back
    echo "back on $(installed)"
}

# The main gives a release to the network once it answered here itself, a server that is no main has no release key and gives nothing
offer() {
    local manifest=$RELEASES/release-$1.json
    [[ -f $ETC/release.key && -f $manifest && -f $manifest.sig ]] || return 0
    (($1 > $(count "$RELEASES/latest.json" sequence 2>/dev/null || echo 0))) || return 0
    point latest "$manifest"
}

# A name in the releases that leads to a manifest and its signature, each turned with one rename
point() {
    local file
    for file in .sig ""; do
        ln -sfn "$(basename "$2")$file" "$RELEASES/$1.json$file.next"
        mv -T "$RELEASES/$1.json$file.next" "$RELEASES/$1.json$file"
    done
}

# The release this server runs has a new number of the main, like after an announce: only its manifest is new
renumber() {
    place "$1" "$ROOT/current/manifest.json"
    place "$1" "$STATE/manifest.json"
    (($(seen release) >= $(count "$1" sequence))) || record "$STATE/release" "$(count "$1" sequence)"
    rm -f "$STATE/went-back"
}

# The release key of the main, made the first time and never sent anywhere
release_key() {
    if [[ ! -f $ETC/release.key ]]; then
        (umask 077 && openssl genpkey -algorithm ed25519 -out "$ETC/release.key")
        openssl pkey -in "$ETC/release.key" -pubout -out "$ETC/release.pub"
        echo
        echo "A release key was made: $(key_id "$ETC/release.pub")"
        echo "Sign it with the root key on your computer, then give the list to this server:"
        echo "  Ansekai/deploy/release-keys.sh sign release.pub     (copy $ETC/release.pub there first)"
        echo "  scp release-keys.json release-keys.json.sig root@<this server>:"
        echo "  $0 keys ~/release-keys.json ~/release-keys.json.sig"
    fi
}

# Ask the server to take no new rooms and wait until its rooms ended: empty ones close after ten minutes, the rest at the deadline
# A server that doesn't run, or runs a build from before updates, has nothing to wait for
drain() {
    local hours=${1:-24} waited=0 rooms at deadline last now status told=0
    [[ $hours =~ ^[0-9]{1,4}$ ]] || fail "drain takes a number of hours"
    systemctl is-active --quiet ansekai-backend || { echo "the server doesn't run, its rooms ended already"; return 0; }

    [[ -d $UPDATE && ! -L $UPDATE ]] || rm -rf -- "$UPDATE"
    mkdir -p "$UPDATE"
    chown -h ansekai:ansekai "$UPDATE"
    last=$((($(date +%s) + 10#$hours * 3600) * 1000))

    # An update that was asked before keeps its deadline when it is closer, the admin may have brought it there. The folder is the server's, so
    # what it holds is read as whole numbers only, and the server can't put the deadline off
    if ! deadline=$(server_file "$UPDATE/request.json" | count /dev/stdin deadline 2>/dev/null) || ((deadline > last)); then
        deadline=$last
        printf '{"deadline": %s}\n' "$deadline" | put "$UPDATE/request.json" ansekai:ansekai
    fi

    echo "the server takes no new rooms, its rooms end by $(date -d "@$((deadline / 1000))")"

    while true; do
        sleep 10
        waited=$((waited + 10))

        # The request went although this still waits: the server restarted, or another update ended and let it take rooms again
        if [[ ! -e $UPDATE/request.json ]]; then
            printf '{"deadline": %s}\n' "$deadline" | put "$UPDATE/request.json" ansekai:ansekai
            waited=0 told=0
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
        now=$(($(date +%s) * 1000))

        ((now - at < 60000)) || { echo "the server stopped telling its rooms, it installs now"; return 0; }
        # Homes hear in a few seconds that this server takes no rooms, one that opened a room just before must not be cut
        ((rooms > 0 || waited < 30)) || { echo "no room is left"; return 0; }
        # The server closes what is left at the deadline itself, this only waits for it a little
        ((now < deadline + 120000)) || { echo "the deadline passed with $rooms rooms, it installs now"; return 0; }

        if ((waited - told >= 300)); then
            told=$waited
            echo "$rooms rooms left, the last ones end by $(date -d "@$((deadline / 1000))" '+%F %T')"
        fi
    done
}

# The server takes rooms again, after the install or when it failed
undrain() {
    rm -rf -- "$UPDATE/request.json"
}

# A server that runs: its rooms end, then the install.sh of the release itself, it may change the system too, with a health check
install_release() {
    local manifest=$1 now=$2
    shift 2
    verify "$manifest" >/dev/null
    work=$(mktemp -d)
    # Whatever happens the server takes rooms again, a failed install left the release it had
    trap 'undrain; rm -rf "$work"' EXIT
    tar -xzf "$(dirname "$manifest")/$(field "$manifest" package)" -C "$work" --no-same-owner ./src/Ansekai/deploy

    [[ $now == yes ]] || drain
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

    command -v podman >/dev/null || { apt-get update -q && apt-get install -y -q podman; }

    # Two builds in one tree would pack a mix of both
    mkdir -p "$WORK"
    exec 9>"$WORK/build.lock"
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
    sign_manifest "$version" "$package"
    point built "$manifest"
    exec 9>&-
}

# A list of release keys signed on the computer of the owner, the main keeps it and gives it with every release
# A subshell, so its folder goes whatever happens
keys() (
    local list=$1 signature=$2 work
    [[ -f $ETC/root.pub ]] || fail "$ETC/root.pub is missing: copy root.pub of your computer there first"
    # What is checked is what is installed: the list may lie in a folder like /tmp, where somebody else could change it in between
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
    install -m 600 "$list" "$work/release-keys.json"
    install -m 600 "$signature" "$work/release-keys.json.sig"
    list=$work/release-keys.json signature=$work/release-keys.json.sig
    openssl pkeyutl -verify -pubin -inkey "$ETC/root.pub" -rawin -in "$list" -sigfile "$signature" >/dev/null 2>&1 || fail "$list isn't signed by the root key"
    [[ ! -f $ETC/release-keys.json ]] || (($(count "$list" sequence) > $(count "$ETC/release-keys.json" sequence || echo 0))) || fail "the list isn't newer than the one here"
    install -m 644 "$list" "$ETC/release-keys.json"
    install -m 644 "$signature" "$ETC/release-keys.json.sig"
    echo "the list of release keys $(field "$list" sequence) is here: $(valid_keys | tr '\n' ' ')"
)

# A new manifest for a release this main has, with a higher sequence: how a rollback reaches the servers
announce() {
    local version=${1:-$(cat "$STATE/previous" 2>/dev/null || true)} manifest running
    [[ -n $version && -f $RELEASES/ansekai-$version.tar.gz ]] && release_name "$version" || fail "there is no package of ${version:-a release before} here"
    running=$(running)

    # The nodes only get what answered on this server: not a release it went back from, nor one that was built and never installed
    if [[ $version != "${running#* }" ]]; then
        [[ "$(field "$RELEASES/release-$(cat "$STATE/went-back" 2>/dev/null || true).json" version 2>/dev/null || true)" != "$version" ]] ||
            fail "$version doesn't answer on this server, it went back from it"
        [[ "$(field "$RELEASES/built.json" version 2>/dev/null || true)" != "$version" ||
            "$(count "$RELEASES/built.json" sequence)" -le "$(count "$RELEASES/latest.json" sequence 2>/dev/null || echo 0)" ]] ||
            fail "$version never ran on this server, install it here first: install.sh --package $RELEASES/built.json"
    fi

    sign_manifest "$version" "$RELEASES/ansekai-$version.tar.gz"
    [[ $version != "${running#* }" ]] || renumber "$manifest"
    point latest "$manifest"
    echo "$manifest"
}

# What the database of this server knows of its network: the key, the role, its own name, the main and the other members
# As the role of the server, never as postgres: the server owns these tables, a view or a function of its own in their place would run
# as a superuser and reach a shell. The password goes in the environment of psql, ps shows arguments to everyone
# The answer is the server's too: it ends in time, it has a size, and every value of it is checked before a program gets it
network() {
    local url
    url=$(sed -n 's|^DATABASE_URL=||p' "$ETC/ansekai.env" 2>/dev/null | tail -1)
    [[ $url =~ ^postgres(ql)?://([^:@/]+):([^@/]*)@([^:/]+)(:([0-9]+))?/([A-Za-z0-9_]+)$ ]] || return 1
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
    (($(count "$list" sequence) >= $(count "$ETC/release-keys.json" sequence 2>/dev/null || echo 0))) || list=$ETC/release-keys.json
    signed "$1/manifest.json" "$list"
)

# The newest release of the network, written into the releases of this server with its package: the main first, members when the main
# doesn't answer, the highest sequence of what they say; signatures decide what is installed, so it doesn't matter who gave it
# It prints the manifest, nothing when there is nothing newer; a subshell, so its folder goes whatever happens
find_release() (
    local want=$1 settings key key_id key_secret role name main source url best="" best_sequence=-1 work answered=0 code
    work=$(mktemp -d)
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
    if [[ $want == approved && "$(cat "$STATE/went-back" 2>/dev/null || true)" == "$best_sequence" ]]; then
        echo "this server went back from release $version, it takes it again when the admin asks" >&2
        exit 0
    fi

    # A newer list of release keys comes first, it may be what lets the new release in
    if (($(count "$work/$best/release-keys.json" sequence) > $(count "$ETC/release-keys.json" sequence 2>/dev/null || echo 0))); then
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
                is_package "$RELEASES/$package.part" "$manifest" && mv "$RELEASES/$package.part" "$RELEASES/$package" && break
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
    python3 -I -c 'import json, sys, time; take, state, message, sequence = sys.argv[1:]; print(json.dumps({"id": int(take), "state": state, "message": message, "sequence": int(sequence), "at": int(time.time() * 1000)}))' \
        "$TAKE_ID" "$1" "${2:-}" "${3:-0}" | put "$UPDATE/take-state.json"
}

# A node takes the release of its network before it starts and when asked
update() {
    local boot=$1 now=$2 manifest newer
    [[ $boot != yes ]] || { start_update; return; }

    # A release still on trial, like after a power cut in the middle of an install, has its health check first
    if [[ -f $STATE/trying ]]; then
        lock -w 1800 || fail "another install runs here, it doesn't end"
        confirm
        let_go
    fi

    [[ ! -f $ETC/hold-release ]] || { echo "$ETC/hold-release is there, this server keeps its release"; report held "$ETC/hold-release is there"; return 0; }

    manifest=$(find_release latest)
    [[ -n $manifest ]] || { nothing_newer; return 0; }

    # A rollout may go on for days: once the rooms ended, a release that came out meanwhile goes in instead
    if [[ $now != yes ]] && ! only_a_number "$manifest"; then
        report draining "" "$(count "$manifest" sequence)"
        trap 'undrain' EXIT
        drain
        newer=$(find_release latest || true)
        # Another install, like one of ship.sh, may have brought it while this one waited
        [[ -n $newer ]] || (($(count "$manifest" sequence) > $(running | cut -d' ' -f1))) || { nothing_newer; return 0; }
        [[ -z $newer ]] || manifest=$newer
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

# The main reads from it that a node has the release already
nothing_newer() {
    report nothing "no newer release in the network" "$(running | cut -d' ' -f1)"
}

runs_already() { [[ "$(field "$1" version)" == "$(running | cut -d' ' -f2)" ]]; }

# Whether a manifest only gives what runs here a new number. A server that runs reads it by itself; one of a release from before, which brings no
# migrate.sh, only looks when it starts, so it is installed like any other
only_a_number() { runs_already "$1" && [[ -f $ROOT/current/src/Ansekai/deploy/scripts/migrate.sh ]]; }

# The end of lock(), for a script that goes on
let_go() {
    exec 8>&-
    unset ANSEKAI_INSTALL_LOCK
}

# Before the services start: only the files, they start on them, and a unit that comes after them checks the release or takes it back
start_update() {
    local manifest

    # An install restarts the server itself and looks after its release, a start in the middle of it takes nothing else
    lock -n || { echo "an install runs here, it decides about the release"; return 0; }
    # A server that starts has no rooms, a request for an update from before it stopped is over
    undrain

    # What the main asked for before is worth no start that fails
    (resume_take) || true

    if [[ -f $STATE/trying ]]; then
        echo "the release of the last install was never checked, that comes first"
    elif [[ -e $KEEP ]]; then
        rm -f "$KEEP"
        echo "a restart that isn't about releases, this server keeps its own"
        return 0
    elif [[ -f $ETC/hold-release ]]; then
        echo "$ETC/hold-release is there, this server keeps its release"
        return 0
    else
        manifest=$(find_release approved)
        [[ -n $manifest ]] || return 0

        if runs_already "$manifest"; then
            renumber "$manifest"
            return 0
        fi

        check_after_start
        # Nobody waits long for a server that starts: with the database busy it starts on the release it has, the rollout asks it later
        ANSEKAI_MIGRATE_SECONDS=120 apply "$manifest" no
    fi

    check_after_start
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
        record "$STATE/resumed" "$id"
        printf '{"id": %s}\n' "$id" | put "$UPDATE/take.json" ansekai:ansekai
        echo "the update from before the restart goes on"
    else
        TAKE_ID=$id report failed "the machine went down twice in the middle of the update"
    fi
}

# The unit waits for the services, so it is told before anything is put in place: a start that is cut off in between is checked as well
check_after_start() {
    systemctl start --no-block ansekai-release-confirm.service || echo "the release is checked with the next install"
}

# The rollout of the main asked for the release with take.json, a unit of systemd runs this as root
# A copy of this script does the work: the install puts a new ansekai-release in place, and this one must not read a changed file
take() {
    local id copy code=0
    # What the server wrote is a number and nothing else, and it goes whatever it is: while it is there the unit starts this again
    id=$(server_file "$UPDATE/take.json" | count /dev/stdin id 2>/dev/null) || id=0
    rm -rf -- "$UPDATE/take.json"
    copy=$(mktemp)
    cp "$0" "$copy"

    TAKE_ID=$id report checking
    own_state
    TAKE_ID=$id bash "$copy" update >"$STATE/take.log" 2>&1 || code=$?
    rm -f "$copy"
    cat "$STATE/take.log"

    if ((code != 0)); then
        TAKE_ID=$id report failed "$(grep -v '^\s*$' "$STATE/take.log" | tail -1 | sed 's/\x1b\[[0-9;]*m//g')"
        return "$code"
    fi
}

[[ $# -ge 1 ]] || { sed -n '2,19p' "$0"; exit 2; }
command=$1
shift
[[ $EUID -ne 0 ]] || own_state

case "$command" in
    build) [[ $EUID -eq 0 ]] || fail "run as root"; build "${1:?the folder of the code}" ;;
    keys) [[ $EUID -eq 0 ]] || fail "run as root"; keys "${1:?the list}" "${2:?its signature}" ;;
    announce) [[ $EUID -eq 0 ]] || fail "run as root"; announce "${1:-}" ;;
    verify) verify "${1:?a manifest}" ;;
    apply) [[ $EUID -eq 0 ]] || fail "run as root"; apply "${1:?a manifest}" "$([[ ${2:-} == --no-restart ]] && echo no || echo yes)" ;;
    rollback) [[ $EUID -eq 0 ]] || fail "run as root"; rollback ;;
    # Who installs has the lock and calls this itself, the unit after a start leaves it to that one
    confirm) [[ $EUID -eq 0 ]] || fail "run as root"; lock -n || { echo "an install runs here, it checks its release itself"; exit 0; }; confirm ;;
    # install.sh stopped after the release was in place and before its health check
    abandon) [[ $EUID -eq 0 ]] || fail "run as root"; lock -w 600 || fail "another install runs here"; abandon ;;
    health) health ;;
    update) [[ $EUID -eq 0 ]] || fail "run as root"; update "$([[ ${1:-} == --boot ]] && echo yes || echo no)" "$([[ ${1:-} == --now ]] && echo yes || echo no)" ;;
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
