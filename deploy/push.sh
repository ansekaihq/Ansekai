#!/usr/bin/env bash
# Copies the code of this machine to a server and runs install.sh there, the first time and for every update
# The server needs no access to the repositories, only SSH as root
#
#   deploy/push.sh root@203.0.113.10 --domain play.example.com --email admin@example.com [the other options of install.sh]
#   deploy/push.sh root@203.0.113.10    an update, install.sh takes the options of the run before

set -euo pipefail

[[ $# -ge 1 ]] || { sed -n '2,7p' "$0"; exit 2; }

server=$1
shift

# Ansekai, Tsunagi, Kura and Docs live side by side
root=$(cd "$(dirname "$0")/../.." && pwd)

for repository in Ansekai Tsunagi Kura; do
    [[ -d "$root/$repository" ]] || { echo "$root/$repository is missing" >&2; exit 1; }
done

repositories=(Ansekai Tsunagi Kura)

# The docs go along whenever they are here, install.sh knows from its options whether to run them
# A clone of the docs from GitHub is named Ansekai-Docs, the server keeps it as Docs either way
if [[ -d "$root/Docs" ]]; then
    repositories+=(Docs)
elif [[ -d "$root/Ansekai-Docs" ]]; then
    repositories+=(Ansekai-Docs:Docs)
elif [[ "$*" == *--docs* ]]; then
    echo "--docs needs the docs next to Ansekai, as Docs or Ansekai-Docs" >&2
    exit 1
fi

# What a machine builds or keeps for itself stays here: builds, packages, secrets and files of players
excludes=(
    --exclude=.git/ --exclude=build/ --exclude=node_modules/ --exclude=.next/
    --exclude=.env --exclude=.env.local --exclude=automation/ --exclude=build.sh
    --exclude=/SDKs/ --exclude=/backend/storage/ --exclude=/backend/cache/
    --exclude=tsconfig.tsbuildinfo
)

# On a server that installs releases src leads into the one that runs: its files would be overwritten before install.sh could refuse
refused="$server installs releases, update it with ship.sh from the main or install.sh --package"
ssh "$server" 'if [ -L /opt/ansekai/src ] || [ -L /opt/ansekai/current ]; then exit 42; fi; mkdir -p /opt/ansekai/src' || {
    status=$?
    [[ $status -ne 42 ]] || echo "$refused" >&2
    exit "$status"
}

# The files are root's there: the number of the user of this machine may be somebody on the server, install.sh runs what is copied
for repository in "${repositories[@]}"; do
    from=${repository%%:*}
    to=${repository##*:}
    echo "== $from"
    rsync -az --no-owner --no-group --delete "${excludes[@]}" "$root/$from/" "$server:/opt/ansekai/src/$to/"
done

# The options go through the shell of the server, a region like "North America" stays one word
ssh -t "$server" "bash /opt/ansekai/src/Ansekai/deploy/install.sh $(printf '%q ' "$@")"
