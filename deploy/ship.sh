#!/usr/bin/env bash
# Sends the last release of the main to other servers and installs it there, one server first and then the rest in waves
# Run on the main as root, it needs SSH as root to every server; nothing is built on them
#
#   ship.sh [--wave 5] root@203.0.113.20 root@203.0.113.21 ...        update servers that already run Ansekai
#   ship.sh --new root@203.0.113.30 -- --domain node.example.com --email you@example.com [other options of install.sh]
#                                                                     set up a new server from the release, in minutes
#
# The first server is a canary: if it doesn't answer after the update it went back to its release and nothing else is touched.
# A wave that has a server failing stops the ones after it. A server that was off gets the release when it is shipped to again.

set -euo pipefail

RELEASES=/opt/ansekai/releases
ETC=/etc/ansekai

fail() { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

wave=5
new=false
servers=()
options=()

while [[ $# -gt 0 ]]; do
    case "$1" in
        --wave) wave="$2"; shift 2 ;;
        --new) new=true; shift ;;
        --) shift; options=("$@"); break ;;
        -*) fail "unknown option $1" ;;
        *) servers+=("$1"); shift ;;
    esac
done

[[ ${#servers[@]} -gt 0 ]] || { sed -n '2,10p' "$0"; exit 2; }
[[ $wave =~ ^[1-9][0-9]*$ ]] || fail "--wave takes a number of servers"
! $new || [[ ${#servers[@]} -eq 1 && ${#options[@]} -gt 0 ]] || fail "--new sets up one server and needs the options of install.sh after --"
$new || [[ ${#options[@]} -eq 0 ]] || fail "options of install.sh only go with --new, an update takes the ones the server remembers"

manifest=$(readlink -f "$RELEASES/latest.json" 2>/dev/null || true)
[[ -n $manifest && -f $manifest ]] || fail "no release here yet, make one with install.sh --release"
package=$RELEASES/$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["package"])' "$manifest")
[[ -f $package && -f $manifest.sig && -f $ETC/release-keys.json && -f $ETC/root.pub ]] || fail "the release or its keys are incomplete in $RELEASES and $ETC"

echo "release $(basename "$package" .tar.gz), $(du -h "$package" | cut -f1), to ${#servers[@]} servers"
logs=$(mktemp -d)

# One server: copy the release and its keys, then run the install.sh of the release itself, so the tools match what they install
ship() {
    local server=$1 log=$logs/${1//[^a-zA-Z0-9.]/_}.log
    {
        ssh -o BatchMode=yes "$server" "mkdir -p $RELEASES $ETC /tmp/ansekai-ship"
        scp -q "$package" "$manifest" "$manifest.sig" "$server:$RELEASES/"
        scp -q "$ETC/release-keys.json" "$ETC/release-keys.json.sig" "$server:$ETC/"
        # root.pub is given once, over SSH as root; after that only the root key can change what a server trusts
        ssh "$server" "test -f $ETC/root.pub" || scp -q "$ETC/root.pub" "$server:$ETC/root.pub"
        ssh "$server" "rm -rf /tmp/ansekai-ship/* && tar -xzf $RELEASES/$(basename "$package") -C /tmp/ansekai-ship ./src/Ansekai/deploy"
        local given=""
        [[ ${#options[@]} -eq 0 ]] || given=$(printf '%q ' "${options[@]}")
        ssh "$server" "bash /tmp/ansekai-ship/src/Ansekai/deploy/install.sh --package $RELEASES/$(basename "$manifest") $given"
    } >"$log" 2>&1
}

failed=()
done_servers=()

run_wave() {
    local -a pids=() names=()
    local server index

    for server in "$@"; do
        ship "$server" &
        pids+=($!)
        names+=("$server")
    done

    for index in "${!pids[@]}"; do
        if wait "${pids[$index]}"; then
            done_servers+=("${names[$index]}")
            echo "  ${names[$index]}: done"
        else
            failed+=("${names[$index]}")
            echo "  ${names[$index]}: failed, the last lines:"
            tail -n 8 "$logs/${names[$index]//[^a-zA-Z0-9.]/_}.log" | sed 's/^/    /'
        fi
    done

    [[ ${#failed[@]} -eq 0 ]]
}

echo "canary: ${servers[0]}"
run_wave "${servers[0]}" || { echo "the canary failed, no other server was touched. Logs: $logs"; exit 1; }

rest=("${servers[@]:1}")

for ((start = 0; start < ${#rest[@]}; start += wave)); do
    batch=("${rest[@]:start:wave}")
    echo "wave: ${batch[*]}"
    run_wave "${batch[@]}" || { echo "a server of this wave failed, the next waves are left. Logs: $logs"; exit 1; }
done

echo "every server runs the release: ${done_servers[*]}"
rm -rf "$logs"
