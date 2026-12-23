#!/usr/bin/env bash
# Opens gossip and the calls of members to the other servers of the network, and closes them to a server that left.
# The server writes their addresses to /var/lib/ansekai/members every minute; --members of install.sh are kept on top.
# Root only reads that file: a line that isn't an address is skipped, a link isn't followed, a FIFO isn't waited for, and nothing is written there

set -euo pipefail
set -f # A * in the file is no name of a file here

file=/var/lib/ansekai/members
conf=/etc/ansekai/install.conf
env=/etc/ansekai/ansekai.env
gossip_port=$(sed -n 's/^ANSEKAI_GOSSIP_PORT=\([0-9]*\)$/\1/p' "$env" 2>/dev/null | tail -1)
peer_port=$(sed -n 's/^ANSEKAI_PEER_PORT=\([0-9]*\)$/\1/p' "$env" 2>/dev/null | tail -1)
gossip_port=${gossip_port:-4004}
peer_port=${peer_port:-4006}
limit=256 # More members than this is no network of ours, the file is ignored

command -v ufw >/dev/null && ufw status | grep -q "^Status: active" || exit 0

# The addresses install.sh was given, they stay open whatever the server writes
manual=$(sed -n 's/^members=//p' "$conf" 2>/dev/null | tr ',' ' ')

# Opened once and only read when what was opened is a plain file, the server could swap the name after any check of it
written=$(python3 -I - "$file" <<'EOF' | { grep -v '^#' || true; } | tr -d '\0'
import os, stat, sys

try:
    file = os.open(sys.argv[1], os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)

    if stat.S_ISREG(os.fstat(file).st_mode):
        sys.stdout.buffer.write(os.read(file, 65536))
except OSError:
    pass
EOF
)

if [[ $(grep -c . <<<"$written" || true) -gt $limit ]]; then
    echo "ansekai-firewall: $file lists more than $limit members, it is ignored" >&2
    written=""
fi

declare -A wanted=()

for address in $manual $written; do
    # An IP of v4 or v6 with a range if it has one, nothing else reaches ufw. A wide range isn't a member: 0.0.0.0/0, or two halves of it,
    # would open gossip and the calls of members to everyone, and the file of members is written by the server
    [[ "$address" =~ ^[0-9a-fA-F.:]+(/([0-9]{1,3}))?$ ]] || continue
    prefix=${BASH_REMATCH[2]}

    if [[ -n $prefix ]]; then
        if [[ $address == *:* ]]; then
            ((prefix >= 48 && prefix <= 128)) || continue
        else
            ((prefix >= 16 && prefix <= 32)) || continue
        fi
    fi

    wanted[$address]=1
done

# What is open now, by the address of each rule of ours
declare -A have=()

while read -r address; do
    [[ -n "$address" ]] && have[$address]=1
done < <(ufw status | awk '/ansekai-member/ { for (i = 2; i <= NF; i++) if ($i == "#") print $(i - 1) }' | sort -u)

for address in "${!wanted[@]}"; do
    if [[ -z "${have[$address]:-}" ]]; then
        # Something that only looks like an address, 1.2.3 is one, keeps no other member out
        if ufw allow proto udp from "$address" to any port "$gossip_port" comment ansekai-member >/dev/null 2>&1 &&
            ufw allow proto tcp from "$address" to any port "$peer_port" comment ansekai-member >/dev/null 2>&1 &&
            ufw allow proto udp from "$address" to any port "$peer_port" comment ansekai-member >/dev/null 2>&1; then
            echo "ansekai-firewall: opened the ports of members to $address"
        else
            echo "ansekai-firewall: ufw doesn't take $address" >&2
        fi
    fi
done

for address in "${!have[@]}"; do
    if [[ -z "${wanted[$address]:-}" ]]; then
        for port in "$gossip_port/udp" "$peer_port/tcp" "$peer_port/udp"; do
            ufw delete allow proto "${port#*/}" from "$address" to any port "${port%/*}" >/dev/null 2>&1 || true
        done

        echo "ansekai-firewall: closed the ports of members to $address, it left the network"
    fi
done
