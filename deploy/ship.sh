#!/usr/bin/env bash
# Sends the last release that answered on the main to other servers and installs it there, one server first and then the rest in waves
# Since 1.2.0 the main takes a release to its nodes by itself in a rollout: this is for a new server, and once for a node on a build from before it
# Run on the main as root, it needs SSH as root to every server, or as a user with sudo like admin on AWS; nothing is built on them
#
#   ship.sh [--wave 5] [--now] root@203.0.113.20 root@203.0.113.21 ...  update servers that already run Ansekai
#   ship.sh --new root@203.0.113.30 -- --domain node.example.com --email you@example.com [other options of install.sh]
#                                                                       set up a new server from the release, in minutes; it ends with
#                                                                       the code its setup page asks for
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
[[ -n $manifest && -f $manifest ]] || fail "no release answered on this server yet, make one with install.sh --release"
package=$RELEASES/$(python3 -I -c 'import json, sys; print(json.load(open(sys.argv[1]))["package"])' "$manifest")
[[ -f $package && -f $manifest.sig && -f $ETC/release-keys.json && -f $ETC/root.pub ]] || fail "the release or its keys are incomplete in $RELEASES and $ETC"
[[ -f $CHECKER ]] || fail "$CHECKER is missing, ship.sh runs from the deploy folder next to it"

echo "release $(basename "$package" .tar.gz), $(du -h "$package" | cut -f1), to ${#servers[@]} servers"
logs=$(mktemp -d)

# What a server wrote, for this terminal and without its colors: somebody in it could draw over what stands here
plain() { LC_ALL=C sed 's/\x1b\[[0-9;]*m//g' | LC_ALL=C tr -c '[:print:]\n\t' '?'; }

# One server: copy the release and its keys, then the release.sh of the release itself installs it, so the tools match what they install
# A user other than root, like admin on AWS, copies into a folder of its own and installs with sudo; every step needs the one before it
ship() {
    local server=$1 log=$logs/${1//[^a-zA-Z0-9.]/_}.log sudo="" given="" stage
    [[ $server == root@* || $server != *@* ]] || sudo=sudo
    [[ ${#options[@]} -eq 0 ]] || given=$(printf '%q ' "${options[@]}")

    local name manifest_name
    name=$(basename "$package")
    manifest_name=$(basename "$manifest")

    # A server seen for the first time is trusted like root.pub is: once, over SSH. A line that went dead without a word ends after two minutes
    local -a ssh_options=(-o BatchMode=yes -o StrictHostKeyChecking=accept-new -o ConnectTimeout=15 -o ServerAliveInterval=15 -o ServerAliveCountMax=8)

    # A new folder that only this user reaches, with a name nobody knows before: root runs what is copied there
    stage=$(ssh "${ssh_options[@]}" "$server" "mktemp -d /tmp/ansekai-ship.XXXXXXXXXX" 2>"$log") || return 1
    [[ $stage =~ ^/tmp/ansekai-ship\.[A-Za-z0-9]{10}$ ]] || { echo "$server gave no folder to copy into" >>"$log"; return 1; }

    # The names in the heredoc are of this server and filled in here on purpose
    # The install runs as a unit of systemd: it waits for the rooms for hours, a lost SSH must not stop it halfway
    # shellcheck disable=SC2087
    {
        scp -q "${ssh_options[@]}" "$package" "$manifest" "$manifest.sig" "$ETC/release-keys.json" "$ETC/release-keys.json.sig" "$ETC/root.pub" "$CHECKER" "$server:$stage/" &&
            ssh "${ssh_options[@]}" "$server" "$sudo bash -s" <<EOF
set -euo pipefail
trap 'rm -rf $stage; rm -f $RELEASES/$name.part $RELEASES/$manifest_name.sig.part $RELEASES/$manifest_name.part' EXIT
! systemctl is-active --quiet ansekai-ship || { echo "an install runs there already, ship again later to watch it"; exit 1; }
[ ! -f $ETC/hold-release ] || { echo "$ETC/hold-release is there, the server keeps its release: take the file away first"; exit 1; }
mkdir -p $RELEASES $ETC $SHIP
chown root:root $SHIP
chmod 755 $SHIP
# Copied, not moved: the files in the releases are root's and not of the user who brought them. Each gets its name once it is whole on the disk, the
# server may run this very release. A line for each step, after a && one that fails wouldn't stop this
for file in $name $manifest_name.sig $manifest_name; do
    install -m 644 $stage/\$file $RELEASES/\$file.part
    sync $RELEASES/\$file.part
    mv -T $RELEASES/\$file.part $RELEASES/\$file
done
# root.pub is given once; after that only the root key can change what a server trusts. A file a cut left without a key in it isn't one
if ! openssl pkey -pubin -in $ETC/root.pub -noout 2>/dev/null; then
    install -m 644 $stage/root.pub $ETC/root.pub.part
    sync $ETC/root.pub.part
    mv -T $ETC/root.pub.part $ETC/root.pub
fi
bash $stage/$(basename "$CHECKER") keys $stage/release-keys.json $stage/release-keys.json.sig
rm -rf $RELEASES/.ship
mkdir -p $RELEASES/.ship
# The release.sh of this main checks the signature first, the one inside the package only runs once its package is signed: a package that
# isn't would run its own script as root otherwise
bash $stage/$(basename "$CHECKER") verify $RELEASES/$manifest_name
tar -xzf $RELEASES/$name -C $RELEASES/.ship --no-same-owner ./src/Ansekai/deploy
echo "bash $RELEASES/.ship/src/Ansekai/deploy/release.sh install $RELEASES/$manifest_name $now -- $given" >$SHIP/ship.run
rm -f $SHIP/ship.exit $SHIP/ship.log
# The log of a new server ends with the code of its setup page, only root reads it
install -m 600 /dev/null $SHIP/ship.log
systemctl reset-failed ansekai-ship 2>/dev/null || true
systemd-run --unit=ansekai-ship --collect --quiet bash -c "bash $SHIP/ship.run >$SHIP/ship.log 2>&1; echo \\\$? >$SHIP/ship.exit"
EOF
    } >>"$log" 2>&1 || { ssh "${ssh_options[@]}" "$server" "$sudo rm -rf $stage" >>"$log" 2>&1 || true; return 1; }

    # Watch it: the rooms left now and then, the end with the exit of the install
    local answer code rooms lost=0 gone=0 told=0 started=$SECONDS

    while true; do
        sleep 15

        # The status is a file of the server: read as its user, so a link there leads to nothing more than the server itself could read, and only for
        # a moment, a FIFO would hold this for good
        if ! answer=$(ssh "${ssh_options[@]}" "$server" "$sudo cat $SHIP/ship.exit 2>/dev/null || { systemctl is-active --quiet ansekai-ship && echo running || echo gone; }; $sudo runuser -u ansekai -- timeout 5 head -c 4096 $UPDATE/status.json 2>/dev/null || true" 2>>"$log"); then
            lost=$((lost + 1))
            ((lost < 20)) || { echo "  $server: no answer over SSH for five minutes, the install goes on there: ship again to watch it" >&2; return 1; }
            continue
        fi

        lost=0
        code=$(head -1 <<<"$answer")

        # Its end is written as the last thing, so one look without it may come in between; twice the install went with its machine
        if [[ $code == gone ]]; then
            gone=$((gone + 1))
            ((gone < 2)) || { echo "  $server: the install stopped without an end, like with a machine that went down: its next start checks the release" >&2; return 1; }
            continue
        fi

        gone=0

        if [[ $code != running ]]; then
            ssh "${ssh_options[@]}" "$server" "$sudo cat $SHIP/ship.log" >>"$log" 2>&1 || true
            [[ $code == 0 ]]
            return
        fi

        if ((SECONDS - told >= 300)); then
            told=$SECONDS
            rooms=$(sed -n '2p' <<<"$answer" | python3 -I -c 'import json, sys; print(int(json.loads(sys.stdin.read())["rooms"]))' 2>/dev/null || echo "?")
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
            # What a new server needs next, with the code its setup page asks for
            ! $new || sed '1,/== Done/d' "$logs/${names[$index]//[^a-zA-Z0-9.]/_}.log" | plain
            # Nobody but the owner may say whose copies are kept where, not this main either
            ! $new || [[ ! -e $ETC/backup.pub ]] || echo "No other server keeps its copies yet: once it joined, run restore.sh keys ${names[$index]} on your computer, the others of your list stay"
        else
            failed+=("${names[$index]}")
            echo "  ${names[$index]}: failed, the last lines:"
            tail -n 8 "$logs/${names[$index]//[^a-zA-Z0-9.]/_}.log" | plain | sed 's/^/    /'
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
