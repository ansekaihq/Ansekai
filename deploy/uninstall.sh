#!/usr/bin/env bash
# Takes Ansekai off this server: its services, the site of Caddy, the game ports of the firewall and /opt/ansekai
# The database, files of players, backups and settings stay, install.sh brings everything back on them
# --purge deletes those too, after asking. The locked copies of other servers on this one it asks for apart, they may be the last ones there are;
# with --yes it leaves them
#
#   uninstall.sh [--purge] [--yes]

set -euo pipefail

ETC=/etc/ansekai
DATA=/var/lib/ansekai
BACKUPS=/var/backups/ansekai
OUT=/var/backups/ansekai-out       # Locked copies of this server, waiting for the ones that keep them
COPIES=/var/backups/ansekai-copies # Locked copies of other servers
purge=false
yes=false

say() { printf '\n\033[1m== %s\033[0m\n' "$*"; }
fail() { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --purge) purge=true; shift ;;
        --yes) yes=true; shift ;;
        *) fail "unknown option $1" ;;
    esac
done

[[ $EUID -eq 0 ]] || fail "run as root"

# The ports and the domain of the last install
domain=""
tls_port=4443
tcp_port=4001
udp_port=4002
# shellcheck source=/dev/null
[[ ! -f "$ETC/install.conf" ]] || . "$ETC/install.conf"

if $purge && ! $yes; then
    printf '\n\033[31mThis deletes for good:\033[0m\n'
    echo "  the database ansekai: every account, game, player and save"
    echo "  $DATA: files of players"
    echo "  $BACKUPS: the backups of the database"
    echo "  $ETC: the settings, with the mail server and the password of the database"
    echo
    read -r -p "Type the domain${domain:+ ($domain)} to go on: " answer
    [[ -n "$answer" && "$answer" == "${domain:-delete}" ]] || fail "nothing was deleted"
fi

# Of whom copies are here, by the names of their folders
others=$(find "$COPIES" -mindepth 1 -maxdepth 1 -type d -printf '%f\n' 2>/dev/null | sort | paste -sd' ' || true)
drop_others=false

if $purge && ! $yes && [[ -n $others ]]; then
    printf '\n\033[31mThis server keeps copies of other servers:\033[0m %s\n' "$others"
    read -r -p "When one of them is gone, these bring it back. Type the word copies to delete them as well, anything else keeps them: " answer
    [[ $answer != copies ]] || drop_others=true
fi

say "Services"
for unit in ansekai-backend.service ansekai-panel.service ansekai-docs.service ansekai-guard.service ansekai-certs.timer ansekai-backup.timer ansekai-certs.service ansekai-backup.service \
    ansekai-release-check.service ansekai-release-confirm.service ansekai-release-take.path ansekai-release-take.service ansekai-os-check.timer ansekai-os-check.service \
    ansekai-firewall.timer ansekai-firewall.service ansekai-copies.timer ansekai-copies.service; do
    systemctl disable --now "$unit" 2>/dev/null || true
    rm -f "/etc/systemd/system/$unit"
done

systemctl daemon-reload
rm -f /usr/local/sbin/ansekai-sync-certs /usr/local/sbin/ansekai-backup /usr/local/sbin/ansekai-copies /usr/local/sbin/ansekai-firewall /usr/local/sbin/ansekai-os-check \
    /usr/local/sbin/ansekai-release /etc/sysctl.d/90-ansekai.conf

say "Caddy"
# Only the file install.sh wrote, Caddy of other sites stays as it is
if grep -q "Written by install.sh" /etc/caddy/Caddyfile 2>/dev/null; then
    printf '# Ansekai was removed from this server, sites of Caddy go here\n' >/etc/caddy/Caddyfile
    systemctl disable --now caddy 2>/dev/null || true
    echo "Caddy is stopped, 80 and 443 are free for another web server"
else
    echo "the Caddyfile isn't the one of install.sh, it stays"
fi

say "Firewall"
# 80 and 443 stay open, another web server on this machine likely needs them, and so does SSH
if command -v ufw >/dev/null && ufw status | grep -q "Status: active"; then
    for rule in "$tls_port/tcp" "$tls_port/udp" "$tcp_port/tcp" "$udp_port/udp"; do
        ufw delete allow "$rule" >/dev/null 2>&1 && echo "closed $rule" || true
    done

    # The ports of the other servers of the network close with it
    ufw status numbered | sed -n 's/^\[ *\([0-9]*\)\].*ansekai-member.*/\1/p' | sort -rn | while read -r rule; do
        ufw --force delete "$rule" >/dev/null
    done

    # 443 only for Cloudflare opens to everyone again, as it was before
    if ufw status | grep -q ansekai-cloudflare; then
        ufw status numbered | sed -n 's/^\[ *\([0-9]*\)\].*ansekai-cloudflare.*/\1/p' | sort -rn | while read -r rule; do
            ufw --force delete "$rule" >/dev/null
        done
        ufw allow 443/tcp >/dev/null
        ufw allow 443/udp >/dev/null
        echo "443 is open to everyone again"
    fi
fi

say "Program"
rm -rf /opt/ansekai
rm -f /etc/apt/sources.list.d/llvm.list /usr/share/keyrings/llvm.gpg
echo "removed /opt/ansekai: the code, the libraries, Node.js and age"

if $purge; then
    say "Data"
    if command -v psql >/dev/null; then
        runuser -u postgres -- dropdb --if-exists ansekai
        runuser -u postgres -- dropuser --if-exists ansekai || echo "the role ansekai stays, another database here is its own"
    fi

    rm -rf "$DATA" "$BACKUPS" "$OUT" "$ETC" /var/lib/ansekai-release
    ! $drop_others || rm -rf "$COPIES"
    for user in ansekai ansekai-web ansekai-docs; do
        userdel "$user" 2>/dev/null || true
    done
    echo "the database, $DATA, $BACKUPS and $ETC are gone"
    [[ -z $others ]] || $drop_others || echo "the copies of other servers stay in $COPIES: $others"
else
    say "Kept"
    echo "  the database ansekai"
    echo "  $DATA: files of players"
    echo "  $BACKUPS: backups"
    [[ -z "$(ls -A "$OUT" 2>/dev/null)" ]] || echo "  $OUT: the last locked copies of this server"
    [[ -z $others ]] || echo "  $COPIES: locked copies of other servers, $others"
    echo "  $ETC: settings"
    echo "install.sh sets Ansekai up again on them, $0 --purge deletes them"
fi

cat <<'MESSAGE'

Packages of the distribution stay: PostgreSQL, Caddy and clang. Take them off with apt-get purge if nothing else uses them.
MESSAGE
