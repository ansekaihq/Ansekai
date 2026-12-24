#!/usr/bin/env bash
# The root key of the releases, on the computer of the owner and never on a server: it signs the list of the release keys the servers trust
#
#   release-keys.sh init                          make the root key, once; keep root.key and its password safe, with a copy
#   release-keys.sh sign <release.pub> [--revoke <id>]...   let a release key sign, and stop the ones named, in a new list
#   release-keys.sh show                          the list as it is now
#
# The files stay in ~/.ansekai/release-keys, or in ANSEKAI_KEYS when it names another folder. A list has a sequence one higher than
# the last one: a server takes no list older than one it saw, so an old list can't bring back a key that was stopped.
# After sign, copy release-keys.json and release-keys.json.sig to the main and give them to it with: release.sh keys <list> <signature>

set -euo pipefail

KEYS=${ANSEKAI_KEYS:-$HOME/.ansekai/release-keys}

fail() { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

# Ed25519 that signs a whole file needs OpenSSL 3 or newer, the openssl of macOS is LibreSSL
pick_openssl() {
    local candidate
    for candidate in "${OPENSSL:-}" openssl /opt/homebrew/opt/openssl@3/bin/openssl /usr/local/opt/openssl@3/bin/openssl; do
        [[ -n $candidate ]] && command -v "$candidate" >/dev/null || continue
        if "$candidate" version 2>/dev/null | grep -qE '^OpenSSL ([3-9]|[1-9][0-9])\.'; then
            echo "$candidate"
            return
        fi
    done

    fail "OpenSSL 3 or newer is needed. On macOS: brew install openssl@3"
}

OPENSSL=$(pick_openssl)

key_id() { "$OPENSSL" pkey -pubin -in "$1" -outform DER | shasum -a 256 2>/dev/null | cut -c1-16 || "$OPENSSL" pkey -pubin -in "$1" -outform DER | sha256sum | cut -c1-16; }

init() {
    mkdir -p "$KEYS"
    chmod 700 "$KEYS"
    [[ ! -f $KEYS/root.key ]] || fail "$KEYS/root.key is there already, a second root key would leave every server with the old one"

    echo "The password of the root key is asked twice. Without it the key can't sign, keep it somewhere safe."
    (umask 077 && "$OPENSSL" genpkey -algorithm ed25519 -aes-256-cbc -out "$KEYS/root.key")
    "$OPENSSL" pkey -in "$KEYS/root.key" -pubout -out "$KEYS/root.pub"

    cat <<EOF

The root key is in $KEYS/root.key, its id is $(key_id "$KEYS/root.pub").
Keep a copy of root.key and its password away from this computer, on a USB stick or in a password manager.
If both are lost, every server has to be given a new root.pub by hand.

Every server needs root.pub, the main first:
  scp $KEYS/root.pub root@<main>:/etc/ansekai/root.pub
EOF
}

sign() {
    local release=$1
    shift
    local revoke=()

    while [[ $# -gt 0 ]]; do
        case "$1" in
            --revoke) revoke+=("$2"); shift 2 ;;
            *) fail "unknown option $1" ;;
        esac
    done

    [[ -f $KEYS/root.key ]] || fail "no root key in $KEYS, make it with: $0 init"
    [[ -f $release ]] || fail "$release is missing, it is /etc/ansekai/release.pub of the main"
    "$OPENSSL" pkey -pubin -in "$release" -noout 2>/dev/null || fail "$release isn't a public key"

    local id public
    id=$(key_id "$release")
    public=$(grep -v -- '-----' "$release" | tr -d '\n')

    python3 -I - "$KEYS/release-keys.json" "$id" "$public" "${revoke[@]}" <<'EOF'
import json, os, sys
path, key, public, *revoke = sys.argv[1:]
keys = json.load(open(path)) if os.path.exists(path) else {"sequence": 0, "keys": [], "revoked": []}
if key in revoke:
    sys.exit("a key can't be added and stopped in one list")
if key in keys["revoked"]:
    sys.exit(f"{key} was stopped, a stopped key never comes back: make a new release key on the main")
if all(entry["id"] != key for entry in keys["keys"]):
    keys["keys"].append({"id": key, "public": public})
for stopped in revoke:
    if all(entry["id"] != stopped for entry in keys["keys"]):
        sys.exit(f"{stopped} isn't a key of the list")
    if stopped not in keys["revoked"]:
        keys["revoked"].append(stopped)
keys["sequence"] += 1
json.dump(keys, open(path + ".new", "w"), indent=2)
EOF
    # Signed before it takes the place of the last one: with a wrong password the last list stays with its signature
    echo "The password of the root key:"
    "$OPENSSL" pkeyutl -sign -inkey "$KEYS/root.key" -rawin -in "$KEYS/release-keys.json.new" -out "$KEYS/release-keys.json.sig.new"
    mv "$KEYS/release-keys.json.sig.new" "$KEYS/release-keys.json.sig"
    mv "$KEYS/release-keys.json.new" "$KEYS/release-keys.json"
    cp "$KEYS/release-keys.json" "$KEYS/release-keys.json.sig" .

    show
    cat <<EOF

release-keys.json and release-keys.json.sig are in this folder. Give them to the main:
  scp release-keys.json release-keys.json.sig root@<main>:
  ssh root@<main> /opt/ansekai/src/Ansekai/deploy/release.sh keys release-keys.json release-keys.json.sig
EOF
}

show() {
    [[ -f $KEYS/release-keys.json ]] || fail "no list yet"
    python3 -I - "$KEYS/release-keys.json" <<'EOF'
import json, sys
keys = json.load(open(sys.argv[1]))
print(f"list {keys['sequence']}")
for key in keys["keys"]:
    print(f"  {key['id']}  {'stopped' if key['id'] in keys['revoked'] else 'signs'}")
EOF
}

[[ $# -ge 1 ]] || { sed -n '2,10p' "$0"; exit 2; }
command=$1
shift

case "$command" in
    init) init ;;
    sign) sign "${1:?the release.pub of the main}" "${@:2}" ;;
    show) show ;;
    *) fail "unknown command $command" ;;
esac
