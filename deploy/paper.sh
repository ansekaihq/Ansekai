#!/usr/bin/env bash
# The paper of a main that comes back out of a copy, on the computer of the owner and never on a server: it says which machine is the main from now on
#
#   paper.sh make <restore.json> <highest number>   writes and signs paper.json beside restore.json, with a number no server ever heard. The highest number is
#                                                   the one the servers know, 1 when no main ever came back. restore.sh asks them and calls this
#
# It writes three files: paper.json, its signature paper.json.sig, and paper.key. All three go into /etc/ansekai/restoring of the new main. paper.key is the
# half that signs its orders from then on: whoever has it speaks for the main, so delete it here once it is there.
#
# The root key signs, the same one as for the releases (release-keys.sh). Every server has its public half in /etc/ansekai/root.pub and takes no order anymore
# from a main with a lower number, whatever keys that one has. So sign one only when the old machine is switched off for good, and only for a restore you began.
# The last number stays in ~/.ansekai/release-keys/office-number, or in the folder ANSEKAI_KEYS names: a second restore gets a higher one, also when the first
# was cut before a server heard of it.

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

work=""
trap '[[ -z $work ]] || rm -rf "${work:?}"' EXIT

make() {
    local restore=$1 highest=$2 folder last=1
    [[ $highest =~ ^[0-9]{1,9}$ ]] || fail "the highest number is a whole number, 1 when no main ever came back"
    [[ -f $restore ]] || fail "$restore is missing"
    [[ -f $KEYS/root.key && -f $KEYS/root.pub ]] || fail "no root key in $KEYS, release-keys.sh init makes it"
    folder=$(cd "$(dirname "$restore")" && pwd)

    if [[ -f $KEYS/office-number ]]; then
        last=$(cat "$KEYS/office-number")
        [[ $last =~ ^[0-9]{1,9}$ ]] || fail "$KEYS/office-number isn't a number"
    fi

    # Servers tell the number, and one that was broken into could say one so high that nothing comes after it
    ((highest <= last + 1000)) || fail "a server says the number $highest, and the last one you made is $last. Look at what each server says with: ansekai --office"

    umask 077
    work=$(mktemp -d "$folder/.paper.XXXXXXXXXX")
    "$OPENSSL" genpkey -algorithm ed25519 -out "$work/key.pem" 2>/dev/null

    # What restore.json says comes from a copy, so everything is looked at before it is signed. The raw halves of the key are the last 32 bytes of their DER
    "$OPENSSL" pkey -in "$work/key.pem" -outform DER -out "$work/private"
    "$OPENSSL" pkey -in "$work/key.pem" -pubout -outform DER -out "$work/public"
    python3 -I - "$restore" "$work" "$((highest > last ? highest + 2 : last + 2))" <<'PY' || fail "$restore can't be signed for"
import json, re, sys, time
path, work, number = sys.argv[1:]
restore = json.load(open(path))
need = lambda good, why: good or sys.exit(why)
need(isinstance(restore, dict) and restore.get("kind") == "main", "only a main gets a paper")
name, network, copy = restore.get("name"), restore.get("network"), restore.get("copyAt")
need(isinstance(name, str) and re.fullmatch(r"(https?://)?([A-Za-z0-9][A-Za-z0-9.-]{0,252}|\[[0-9A-Fa-f:]{2,39}\])(:[0-9]{1,5})?", name), "it has no name of a main")
need(isinstance(network, str) and re.fullmatch(r"[0-9a-f]{12}", network), "it doesn't say of which network the copy is")
need(type(copy) is int and 0 < copy <= time.time() + 600, "it doesn't say when the copy was made")
half = lambda file: open(f"{work}/{file}", "rb").read()[-32:].hex()
paper = {"paper": "ansekai-office", "network": network, "name": name, "number": int(number), "key": half("public"), "copyAt": copy, "madeAt": int(time.time())}
open(f"{work}/paper.json", "w").write(json.dumps(paper))
open(f"{work}/paper.key", "w").write(half("private") + "\n")
print(f"{name} gets the number {number}, from the copy of {time.strftime('%Y-%m-%d %H:%M', time.gmtime(copy))} UTC")
PY

    echo "The password of the root key:"
    "$OPENSSL" pkeyutl -sign -inkey "$KEYS/root.key" -rawin -in "$work/paper.json" -out "$work/paper.json.sig"
    "$OPENSSL" pkeyutl -verify -pubin -inkey "$KEYS/root.pub" -rawin -in "$work/paper.json" -sigfile "$work/paper.json.sig" >/dev/null ||
        fail "$KEYS/root.pub isn't the public half of $KEYS/root.key"

    # The number is used from here on, whatever becomes of the restore. The paper itself comes last: with it there the two others are of it
    echo "$((highest > last ? highest + 2 : last + 2))" >"$KEYS/office-number.new"
    mv "$KEYS/office-number.new" "$KEYS/office-number"
    mv "$work/paper.key" "$work/paper.json.sig" "$folder/"
    mv "$work/paper.json" "$folder/"
    echo "paper.json, paper.json.sig and paper.key are in $folder"
}

[[ $# -ge 1 ]] || { sed -n '2,5p' "$0"; exit 2; }

case "$1" in
    make) [[ $# -eq 3 ]] || fail "paper.sh make <restore.json> <highest number>"; make "$2" "$3" ;;
    *) fail "unknown command $1" ;;
esac
