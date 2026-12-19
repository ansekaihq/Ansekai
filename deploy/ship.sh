#!/usr/bin/env bash
# Sends the last release of the main to other servers and installs it there, one server first and then the rest in waves
# Since 1.2.0 the main takes a release to its nodes by itself in a rollout: this is for a new server, and once for a node on a build from before it
# Run on the main as root, it needs SSH as root to every server, or as a user with sudo like admin on AWS; nothing is built on them
#
#   ship.sh [--wave 5] [--now] root@203.0.113.20 root@203.0.113.21 ...  update servers that already run Ansekai
#   ship.sh --new root@203.0.113.30 -- --domain node.example.com --email you@example.com [other options of install.sh]
#                                                                       set up a new server from the release, in minutes
#
# A server lets its rooms end before it installs: no new rooms, empty ones close after ten minutes, the rest by a deadline of
# 24 hours that the admin can bring closer on the network page. --now installs at once, for a fix that can't wait.
# The install runs on the server by itself, a lost SSH doesn't stop it.
#
# The first server is a canary: if it doesn't answer after the update it went back to its release and nothing else is touched.
# A wave that has a server failing stops the ones after it. A server that was off gets the release when it is shipped to again.

set -euo pipefail

RELEASES=/opt/ansekai/releases
ETC=/etc/ansekai
UPDATE=/var/lib/ansekai/update    # The server's own folder, root only reads it
SHIP=/var/lib/ansekai-release     # Root's folder: the script it runs and its log can't be swapped by the server
CHECKER="$(dirname "$(readlink -f "$0")")/release.sh" # The release.sh of this main, it checks a package on the other server before anything of the package runs

fail() { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

wave=5
new=false
now=""
servers=()
options=()

while [[ $# -gt 0 ]]; do
    case "$1" in
        --wave) wave="$2"; shift 2 ;;
        --new) new=true; shift ;;
        --now) now=--now; shift ;;
        --) shift; options=("$@"); break ;;
        -*) fail "unknown option $1" ;;
        *) servers+=("$1"); shift ;;
    esac
done

[[ ${#servers[@]} -gt 0 ]] || { sed -n '2,15p' "$0"; exit 2; }
[[ $wave =~ ^[1-9][0-9]*$ ]] || fail "--wave takes a number of servers"
! $new || [[ ${#servers[@]} -eq 1 && ${#options[@]} -gt 0 ]] || fail "--new sets up one server and needs the options of install.sh after --"
$new || [[ ${#options[@]} -eq 0 ]] || fail "options of install.sh only go with --new, an update takes the ones the server remembers"

manifest=$(readlink -f "$RELEASES/latest.json" 2>/dev/null || true)
[[ -n $manifest && -f $manifest ]] || fail "no release here yet, make one with install.sh --release"
package=$RELEASES/$(python3 -c 'import json, sys; print(json.load(open(sys.argv[1]))["package"])' "$manifest")
[[ -f $package && -f $manifest.sig && -f $ETC/release-keys.json && -f $ETC/root.pub ]] || fail "the release or its keys are incomplete in $RELEASES and $ETC"
[[ -f $CHECKER ]] || fail "$CHECKER is missing, ship.sh runs from the deploy folder next to it"

echo "release $(basename "$package" .tar.gz), $(du -h "$package" | cut -f1), to ${#servers[@]} servers"
logs=$(mktemp -d)

# One server: copy the release and its keys, then the release.sh of the release itself installs it, so the tools match what they install
# A user other than root, like admin on AWS, copies into /tmp and installs with sudo; every step needs the one before it
ship() {
    local server=$1 log=$logs/${1//[^a-zA-Z0-9.]/_}.log sudo="" given="" stage=/tmp/ansekai-ship
    [[ $server == root@* || $server != *@* ]] || sudo=sudo
    [[ ${#options[@]} -eq 0 ]] || given=$(printf '%q ' "${options[@]}")

    local name manifest_name
    name=$(basename "$package")
    manifest_name=$(basename "$manifest")

    # A server seen for the first time is trusted like root.pub is: once, over SSH
    local -a ssh_options=(-o BatchMode=yes -o StrictHostKeyChecking=accept-new -o ConnectTimeout=15)

    # The names in the heredoc are of this server and filled in here on purpose
    # The install runs as a unit of systemd: it waits for the rooms for hours, a lost SSH must not stop it halfway
    # shellcheck disable=SC2087
    {
        # A run before this one unpacked there as root, the user only makes the folder again so that scp can write into it
        ssh "${ssh_options[@]}" "$server" "$sudo rm -rf $stage && mkdir -p $stage" &&
            scp -q "${ssh_options[@]}" "$package" "$manifest" "$manifest.sig" "$ETC/release-keys.json" "$ETC/release-keys.json.sig" "$ETC/root.pub" "$CHECKER" "$server:$stage/" &&
            ssh "${ssh_options[@]}" "$server" "$sudo bash -s" <<EOF
set -euo pipefail
trap 'rm -rf $stage' EXIT
! systemctl is-active --quiet ansekai-ship || { echo "an install runs there already, ship again later to watch it"; exit 1; }
mkdir -p $RELEASES $ETC $SHIP
chown root:root $SHIP
chmod 755 $SHIP
mv $stage/$name $stage/$manifest_name $stage/$manifest_name.sig $RELEASES/
install -m 644 $stage/release-keys.json $stage/release-keys.json.sig $ETC/
# root.pub is given once; after that only the root key can change what a server trusts
test -f $ETC/root.pub || install -m 644 $stage/root.pub $ETC/root.pub
rm -rf $RELEASES/.ship && mkdir -p $RELEASES/.ship
# The release.sh of this main checks the signature first, the one inside the package only runs once its package is signed: a package that
# isn't would run its own script as root otherwise
bash $stage/$(basename "$CHECKER") verify $RELEASES/$manifest_name
tar -xzf $RELEASES/$name -C $RELEASES/.ship ./src/Ansekai/deploy
echo "bash $RELEASES/.ship/src/Ansekai/deploy/release.sh install $RELEASES/$manifest_name $now -- $given" >$SHIP/ship.run
rm -f $SHIP/ship.exit $SHIP/ship.log
systemctl reset-failed ansekai-ship 2>/dev/null || true
systemd-run --unit=ansekai-ship --collect --quiet bash -c "bash $SHIP/ship.run >$SHIP/ship.log 2>&1; echo \\\$? >$SHIP/ship.exit"
EOF
    } >"$log" 2>&1 || return 1

    # Watch it: the rooms left now and then, the end with the exit of the install
    local answer code rooms lost=0 told=0 started=$SECONDS

    while true; do
        sleep 15

        if ! answer=$(ssh "${ssh_options[@]}" "$server" "$sudo cat $SHIP/ship.exit 2>/dev/null || echo running; $sudo cat $UPDATE/status.json 2>/dev/null || true" 2>>"$log"); then
            lost=$((lost + 1))
            ((lost < 20)) || { echo "  $server: no answer over SSH for five minutes, the install goes on there: ship again to watch it" >&2; return 1; }
            continue
        fi

        lost=0
        code=$(head -1 <<<"$answer")

        if [[ $code != running ]]; then
            ssh "${ssh_options[@]}" "$server" "$sudo cat $SHIP/ship.log" >>"$log" 2>&1 || true
            [[ $code == 0 ]]
            return
        fi

        if ((SECONDS - told >= 300)); then
            told=$SECONDS
            rooms=$(sed -n '2p' <<<"$answer" | python3 -c 'import json, sys; print(json.loads(sys.stdin.read() or "{}").get("rooms", "?"))' 2>/dev/null || echo "?")
            echo "  $server: waiting for its rooms, $rooms left after $(((SECONDS - started) / 60)) minutes"
        fi
    done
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
