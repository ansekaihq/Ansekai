#!/usr/bin/env bash
# Copies the certificate Caddy got for the site to the game ports of the server, which restarts only when it changed
# Fails while Caddy has none yet, install.sh waits on that and the timer tries again every hour

set -euo pipefail
cd / # The user caddy can't stand in the folder of root

ETC=/etc/ansekai
# Behind Cloudflare game clients reach the server on a name of its own
domain=$(cat "$ETC/game-domain" 2>/dev/null || cat "$ETC/domain")
store=/var/lib/caddy/.local/share/caddy/certificates

# The folder is the one of the user caddy, so it is read with the rights of that user: a link there leads to nothing Caddy couldn't read itself,
# and a FIFO holds nobody for long
as_caddy() { runuser -u caddy -- timeout 10 "$@"; }

# Let's Encrypt or ZeroSSL, whichever Caddy got it from, the newest one counts
cert=$(as_caddy find "$store" -type f -name "$domain.crt" -printf '%T@ %p\n' 2>/dev/null | sort -rn | head -1 | cut -d' ' -f2- || true)

if [[ -z "$cert" ]]; then
    echo "Caddy has no certificate for $domain yet" >&2
    exit 1
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
as_caddy head -c 1048576 "$cert" >"$work/cert.pem"
as_caddy head -c 1048576 "${cert%.crt}.key" >"$work/key.pem"

if ! openssl x509 -in "$work/cert.pem" -noout 2>/dev/null || ! openssl pkey -in "$work/key.pem" -noout 2>/dev/null; then
    echo "$cert or its key isn't one" >&2
    exit 1
fi

if cmp -s "$work/cert.pem" "$ETC/tls/cert.pem" && cmp -s "$work/key.pem" "$ETC/tls/key.pem" && [[ -f "$ETC/tls.env" ]]; then
    exit 0
fi

install -m 640 -o root -g ansekai "$work/cert.pem" "$ETC/tls/cert.pem"
install -m 640 -o root -g ansekai "$work/key.pem" "$ETC/tls/key.pem"
printf 'ANSEKAI_TLS_CERT=%s\nANSEKAI_TLS_KEY=%s\n' "$ETC/tls/cert.pem" "$ETC/tls/key.pem" >"$ETC/tls.env"
chmod 640 "$ETC/tls.env"
chown root:ansekai "$ETC/tls.env"
echo "new certificate for $domain"

# Rooms that run now end, a renewal comes about every two months. The restart is about the certificate: ansekai-release-check runs with it and
# takes no release of the network while this file is there
trap 'rm -rf "$work"; rm -f /run/ansekai-keep-release' EXIT
touch /run/ansekai-keep-release
systemctl try-restart ansekai-backend
