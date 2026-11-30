#!/usr/bin/env bash
# Copies the certificate Caddy got for the site to the game ports of the server, which restarts only when it changed
# Fails while Caddy has none yet, install.sh waits on that and the timer tries again every hour

set -euo pipefail

ETC=/etc/ansekai
# Behind Cloudflare game clients reach the server on a name of its own
domain=$(cat "$ETC/game-domain" 2>/dev/null || cat "$ETC/domain")
store=/var/lib/caddy/.local/share/caddy/certificates

# Let's Encrypt or ZeroSSL, whichever Caddy got it from, the newest one counts
cert=$(find "$store" -type f -name "$domain.crt" -printf '%T@ %p\n' 2>/dev/null | sort -rn | head -1 | cut -d' ' -f2- || true)

if [[ -z "$cert" ]]; then
    echo "Caddy has no certificate for $domain yet" >&2
    exit 1
fi

key="${cert%.crt}.key"

if cmp -s "$cert" "$ETC/tls/cert.pem" && cmp -s "$key" "$ETC/tls/key.pem" && [[ -f "$ETC/tls.env" ]]; then
    exit 0
fi

install -m 640 -o root -g ansekai "$cert" "$ETC/tls/cert.pem"
install -m 640 -o root -g ansekai "$key" "$ETC/tls/key.pem"
printf 'ANSEKAI_TLS_CERT=%s\nANSEKAI_TLS_KEY=%s\n' "$ETC/tls/cert.pem" "$ETC/tls/key.pem" >"$ETC/tls.env"
chmod 640 "$ETC/tls.env"
chown root:ansekai "$ETC/tls.env"
echo "new certificate for $domain"

# Rooms that run now end, a renewal comes about every two months
systemctl try-restart ansekai-backend
