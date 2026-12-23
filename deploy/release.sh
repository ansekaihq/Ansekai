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
seen() {
    local value
    value=$(cat "$STATE/$1" 2>/dev/null || echo 0)
    [[ $value =~ ^[0-9]{1,18}$ ]] || fail "$STATE/$1 isn't a whole number"
    echo "$value"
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
    local server=${1:-$(port server_port)} panel=${2:-$(port panel_port)}

    for _ in $(seq 1 45); do
        # Any answer counts, like for the watchdog: a 503 of a database that is away is a server that runs, and a node answers 404
        # to the site and the panel it doesn't show; only a server that takes no connection is down
        if [[ "$(curl -s -o /dev/null -w '%{http_code}' --max-time 2 "http://127.0.0.1:${server:-4000}/api/health")" =~ ^[1-5] ]] &&
            [[ "$(curl -s -o /dev/null -w '%{http_code}' --max-time 5 "http://127.0.0.1:${panel:-3000}/")" =~ ^[1-5] ]]; then
            return 0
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
    local name
    [[ ! -L $ROOT/current ]] || return 0
    # A new server has nothing to keep
    [[ -d $ROOT/src && ! -L $ROOT/src ]] || return 0
    name=built-$(date -u +%Y%m%d%H%M%S)
    mkdir -p "$RELEASES/$name"

    [[ ! -d $ROOT/src || -L $ROOT/src ]] || mv "$ROOT/src" "$RELEASES/$name/src"
    [[ ! -d $ROOT/deps || -L $ROOT/deps ]] || mv "$ROOT/deps" "$RELEASES/$name/deps"
    ln -sfn "releases/$name" "$ROOT/current"
    echo "$name" >"$RELEASES/$name/version"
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
}

apply() {
    local manifest=$1 restart=${2:-yes} version folder target previous
    verify "$manifest"
    [[ ! -f $ETC/hold-release ]] || { echo "$ETC/hold-release is there, this server keeps its release"; return 0; }

    version=$(field "$manifest" version)
    folder=$(dirname "$manifest")
    target=$RELEASES/$version

    if [[ ! -d $target ]]; then
        rm -rf "$target.part"
        mkdir -p "$target.part"
        # Its files are root's here whoever packed them: a package names owners by number, which may be somebody on this server
        tar -xzf "$folder/$(field "$manifest" package)" -C "$target.part" --no-same-owner
        # The services run as ansekai and walk through this folder, a package packed from a folder of mktemp says 700
        chmod 755 "$target.part"
        echo "$version" >"$target.part/version"
        mv "$target.part" "$target"
    fi

    mkdir -p "$RELEASES"
    own_state
    adopt
    previous=$(readlink "$ROOT/current" 2>/dev/null || true)
    previous=${previous#releases/}

    # A release without the docs keeps the docs this server runs
    if [[ ! -d $target/src/Docs && -n $previous && -d $RELEASES/$previous/src/Docs ]]; then
        cp -a "$RELEASES/$previous/src/Docs" "$target/src/Docs"
    fi

    [[ -z $previous || "$previous" == "$version" ]] || echo "$previous" >"$STATE/previous"
    switch "$version"
    field "$manifest" sequence >"$STATE/release"
    field "$ETC/release-keys.json" sequence >"$STATE/keys"
    cp "$manifest" "$STATE/manifest.json"
    cp "$manifest.sig" "$STATE/manifest.json.sig"

    if [[ $restart == yes ]]; then
        restart

        if ! health; then
            [[ -n $previous ]] || fail "release $version doesn't answer and this server had none before it"
            echo "release $version doesn't answer, going back to $previous" >&2
            switch "$previous"
            restart
            fail "release $version failed its health check, $previous runs again"
        fi
    fi

    # Three releases stay: this one, the one before and one more, and as many packages
    find "$RELEASES" -mindepth 1 -maxdepth 1 -type d ! -name '*.part' -printf '%T@ %f\n' | sort -rn | cut -d' ' -f2 |
        { grep -vxE "${version}|${previous:-.}" || true; } | tail -n +2 | while read -r old; do rm -rf "${RELEASES:?}/$old"; done
    find "$RELEASES" -maxdepth 1 -name 'ansekai-*.tar.gz' -printf '%T@ %p\n' | sort -rn | cut -d' ' -f2 | tail -n +4 | xargs -r rm -f

    echo "release $version is installed"
}

rollback() {
    local previous
    previous=$(cat "$STATE/previous" 2>/dev/null || true)
    [[ -n $previous && -d $RELEASES/$previous ]] && release_name "$previous" || fail "there is no release before this one"
    switch "$previous"
    restart
    health || fail "the release before doesn't answer either, look at journalctl -u ansekai-backend"
    echo "back on $previous"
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
    local manifest=$1 now=$2 work
    shift 2
    verify "$manifest" >/dev/null
    work=$(mktemp -d)
    # Whatever happens the server takes rooms again, a failed install left the release it had
    trap 'undrain' EXIT
    tar -xzf "$(dirname "$manifest")/$(field "$manifest" package)" -C "$work" --no-same-owner ./src/Ansekai/deploy

    [[ $now == yes ]] || drain
    bash "$work/src/Ansekai/deploy/install.sh" --package "$manifest" "$@"
    rm -rf "$work"
}

# A manifest names a package and signs it; its sequence is one more than any before it
sign_manifest() {
    local version=$1 package=$2 sequence manifest caddy
    sequence=$(($(cat "$ETC/release.sequence" 2>/dev/null || echo 0) + 1))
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
    echo "$sequence" >"$ETC/release.sequence"
    ln -sfn "$(basename "$manifest")" "$RELEASES/latest.json"
    ln -sfn "$(basename "$manifest").sig" "$RELEASES/latest.json.sig"
    echo "$manifest"
}

build() {
    local from=$1 version stage package
    [[ -d $from/Ansekai && -d $from/Tsunagi && -d $from/Kura ]] || fail "$from needs Ansekai, Tsunagi and Kura side by side"
    release_key
    [[ -f $ETC/release-keys.json ]] || fail "no list of release keys yet, sign the release key first (see above)"
    local allowed
    allowed=$(valid_keys)
    grep -qx "$(key_id "$ETC/release.pub")" <<<"$allowed" || fail "the list of release keys doesn't allow the release key of this server"

    command -v podman >/dev/null || { apt-get update -q && apt-get install -y -q podman; }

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

    sign_manifest "$version" "$package"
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
    local version=${1:-$(cat "$STATE/previous" 2>/dev/null || true)}
    [[ -n $version && -f $RELEASES/ansekai-$version.tar.gz ]] && release_name "$version" || fail "there is no package of ${version:-a release before} here"
    sign_manifest "$version" "$RELEASES/ansekai-$version.tar.gz"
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

# Ask one member for the release it has, the answer is written as the files release.sh reads
# Its signature is only checked later, so its shape is checked here first: a member that lies gives numbers and names that can't run code or leave a folder
ask() {
    local url=$1 key=$2 into=$3
    # The key goes to curl as a file of headers, as an argument ps would show it to every user of the server
    curl -fsS --connect-timeout 3 --max-time 10 --max-filesize 1048576 -H @<(printf 'X-Ansekai-Network-Key: %s\n' "$key") -o "$into/answer.json" \
        -- "$url/api/network/release" 2>/dev/null || return 1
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
    local settings key key_id key_secret role name main source url best="" best_sequence=-1 work answered=0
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

        if ! ask "$url" "$key" "$work/$answered"; then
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
    installed=$(field "$STATE/manifest.json" version 2>/dev/null || true)
    [[ $version != "$installed" ]] || { echo "release $version, nothing to take" >&2; exit 0; }
    # Members that are behind while the main is away have nothing newer for this server
    local saw
    saw=$(seen release) || exit 1
    ((best_sequence > saw)) || { echo "release $installed, the members have nothing newer" >&2; exit 0; }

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
    cp "$work/$best/manifest.json" "$manifest"
    cp "$work/$best/manifest.json.sig" "$manifest.sig"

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
    # A server that starts has no rooms, a request for an update from before it stopped is over
    [[ $boot != yes ]] || undrain
    [[ ! -f $ETC/hold-release ]] || { echo "$ETC/hold-release is there, this server keeps its release"; report held "$ETC/hold-release is there"; return 0; }

    manifest=$(find_release)
    [[ -n $manifest ]] || { report nothing "no newer release in the network"; return 0; }

    # Before the services start: only the files, they start on them
    if [[ $boot == yes ]]; then
        apply "$manifest" no
        return
    fi

    # A rollout may go on for days: once the rooms ended, a release that came out meanwhile goes in instead
    if [[ $now != yes ]]; then
        report draining "" "$(field "$manifest" sequence)"
        trap 'undrain' EXIT
        drain
        newer=$(find_release || true)
        [[ -z $newer ]] || manifest=$newer
    fi

    report installing "" "$(field "$manifest" sequence)"
    install_release "$manifest" yes
    report done "" "$(field "$manifest" sequence)"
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
