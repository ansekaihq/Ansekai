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

# One way to write every address: ufw shows 10.0.0.5/32 as 10.0.0.5 and 2001:DB8:0::1 as 2001:db8::1, compared as text such a one would
# be closed and opened again every minute. An IP of v4 or v6 with a range if it has one, nothing else reaches ufw. A wide range isn't a member:
# 0.0.0.0/0, or two halves of it, would open gossip and the calls of members to everyone, and the file of members is written by the server
clean() {
    python3 -I -c '
import ipaddress, sys

for word in sys.stdin.buffer.read().decode(errors="replace").split():
    try:
        net = ipaddress.ip_network(word, strict=False)
    except ValueError:
        continue

    if net.version == 6 and net.prefixlen == 128 and net.network_address.ipv4_mapped:
        net = ipaddress.ip_network(net.network_address.ipv4_mapped)

    if net.prefixlen < (48 if net.version == 6 else 16) or net.network_address.is_multicast or net.network_address.is_unspecified:
        continue

    print(net.network_address if net.prefixlen == net.max_prefixlen else net)
'
}

# Opened once and only read when what was opened is a plain file, the server could swap the name after any check of it
written=$(python3 -I - "$file" <<'EOF' | { grep -av '^#' || true; } | tr -d '\0'
import os, stat, sys

try:
    file = os.open(sys.argv[1], os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)

    if stat.S_ISREG(os.fstat(file).st_mode):
        sys.stdout.buffer.write(os.read(file, 65536))
except OSError:
    pass
EOF
)

if [[ $(grep -ac . <<<"$written" || true) -gt $limit ]]; then
    echo "ansekai-firewall: $file lists more than $limit members, it is ignored" >&2
    written=""
fi

declare -A wanted=()
cleaned=$(printf '%s\n' $manual $written | clean) # An error ends the script here, no list is no reason to close every port

while read -r address; do
    [[ -n "$address" ]] && wanted[$address]=1
done <<<"$cleaned"

# What is open now, by the address of each rule of ours
declare -A have=()
shown=$(ufw status) || exit 0 # ufw is busy with another change, the next minute asks again

while read -r address; do
    [[ -n "$address" ]] && have[$address]=1
done < <(awk '/ansekai-member/ { for (i = 2; i <= NF; i++) if ($i == "#") print $(i - 1) }' <<<"$shown" | sort -u)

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
