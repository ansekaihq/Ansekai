#!/usr/bin/env bash
# Copies the code of this machine to a server and runs install.sh there, the first time and for every update
# The server needs no access to the repositories, only SSH as root
#
#   deploy/push.sh root@203.0.113.10 --domain play.example.com --email admin@example.com [--docs docs.example.com] [--region Europe] [--no-firewall] [--take-ports]

set -euo pipefail

[[ $# -ge 1 ]] || { sed -n '2,6p' "$0"; exit 2; }

server=$1
shift

# Ansekai, Tsunagi, Kura and Docs live side by side
root=$(cd "$(dirname "$0")/../.." && pwd)

for repository in Ansekai Tsunagi Kura; do
    [[ -d "$root/$repository" ]] || { echo "$root/$repository is missing" >&2; exit 1; }
done

repositories=(Ansekai Tsunagi Kura)

# A clone of the docs from GitHub is named Ansekai-Docs, the server keeps it as Docs either way
if [[ "$*" == *--docs* ]]; then
    if [[ -d "$root/Docs" ]]; then
        repositories+=(Docs)
    elif [[ -d "$root/Ansekai-Docs" ]]; then
        repositories+=(Ansekai-Docs:Docs)
    else
        echo "--docs needs the docs next to Ansekai, as Docs or Ansekai-Docs" >&2
        exit 1
    fi
fi

# What a machine builds or keeps for itself stays here: builds, packages, secrets and files of players
excludes=(
    --exclude=.git/ --exclude=build/ --exclude=node_modules/ --exclude=.next/
    --exclude=.env --exclude=.env.local --exclude=automation/ --exclude=build.sh
    --exclude=/SDKs/ --exclude=/backend/storage/ --exclude=/backend/cache/
    --exclude=tsconfig.tsbuildinfo
)

ssh "$server" mkdir -p /opt/ansekai/src

for repository in "${repositories[@]}"; do
    from=${repository%%:*}
    to=${repository##*:}
    echo "== $from"
    rsync -az --delete "${excludes[@]}" "$root/$from/" "$server:/opt/ansekai/src/$to/"
done

# The options go through the shell of the server, a region like "North America" stays one word
ssh -t "$server" "bash /opt/ansekai/src/Ansekai/deploy/install.sh $(printf '%q ' "$@")"
