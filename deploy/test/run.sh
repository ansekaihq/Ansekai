#!/usr/bin/env bash
# The deploy on real machines in small: two Debian 13 containers with systemd, a main and a node, SSH between them as a user with sudo
# like admin on AWS. The server and the panel are stand-ins (stub/), everything else is the real release.sh, ship.sh and install.sh:
# a new server from nothing, an update that waits for its rooms, --now, a broken release that goes back, a restart, a second run, and a rollout.
#
#   deploy/test/run.sh          needs docker on this machine and the internet for apt and Node.js; the containers stay for a look, keep=no removes them

set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
deploy=$(dirname "$here")
image=ansekai-deploy-test
network=ansekai-deploy-test
step=0

say() { step=$((step + 1)); printf '\n\033[1m== %s. %s\033[0m\n' "$step" "$*"; }
fail() { printf '\033[31mFAILED:\033[0m %s\n' "$*" >&2; exit 1; }
on() { local box=$1; shift; docker exec "$box" bash -c "$*"; }

say "Image"
docker build -q -t "$image" - >/dev/null <<'DOCKER'
FROM debian:13
RUN apt-get update -q && apt-get install -y -q --no-install-recommends systemd systemd-sysv dbus openssh-server openssh-client sudo python3 curl \
        ca-certificates openssl rsync xz-utils tar gnupg iproute2 procps && apt-get clean
RUN useradd -m -s /bin/bash admin && echo 'admin ALL=(ALL) NOPASSWD:ALL' >/etc/sudoers.d/admin && systemctl enable ssh
CMD ["/sbin/init"]
DOCKER

say "Machines"
docker rm -f main node >/dev/null 2>&1 || true
docker network create "$network" >/dev/null 2>&1 || true

for box in main node; do
    docker run -d --name "$box" --hostname "$box" --network "$network" --privileged --cgroupns=private \
        --tmpfs /run --tmpfs /run/lock "$image" >/dev/null
done

for box in main node; do
    for _ in $(seq 1 30); do on "$box" 'systemctl is-system-running 2>/dev/null | grep -qE "running|degraded"' && break; sleep 1; done
done

# The main reaches the node as admin with a key, like the owner set it up
on main 'ssh-keygen -q -t ed25519 -N "" -f /root/.ssh/id_ed25519 2>/dev/null || { mkdir -p /root/.ssh && ssh-keygen -q -t ed25519 -N "" -f /root/.ssh/id_ed25519; }'
key=$(on main 'cat /root/.ssh/id_ed25519.pub')
on node "mkdir -p /home/admin/.ssh && echo '$key' >/home/admin/.ssh/authorized_keys && chown -R admin:admin /home/admin/.ssh && chmod 700 /home/admin/.ssh"
on main 'ssh -o BatchMode=yes -o StrictHostKeyChecking=accept-new admin@node true' || fail "the main can't reach the node"

say "Keys"
# The root key would be on the computer of the owner, here it signs the list once and goes
docker cp "$deploy" main:/opt/deploy
on main 'set -e
mkdir -p /etc/ansekai /opt/ansekai/releases /tmp/root && cd /tmp/root
openssl genpkey -algorithm ed25519 -out root.key && openssl pkey -in root.key -pubout -out /etc/ansekai/root.pub
openssl genpkey -algorithm ed25519 -out /etc/ansekai/release.key && openssl pkey -in /etc/ansekai/release.key -pubout -out /etc/ansekai/release.pub
id=$(openssl pkey -pubin -in /etc/ansekai/release.pub -outform DER | sha256sum | cut -c1-16)
public=$(grep -v -- ----- /etc/ansekai/release.pub | tr -d "\n")
printf "{\"sequence\": 1, \"keys\": [{\"id\": \"%s\", \"public\": \"%s\"}], \"revoked\": []}\n" "$id" "$public" >/etc/ansekai/release-keys.json
openssl pkeyutl -sign -inkey root.key -rawin -in /etc/ansekai/release-keys.json -out /etc/ansekai/release-keys.json.sig
rm -rf /tmp/root'

# A release from the stand-ins and the deploy of this tree; rooms= is how many rooms its server plays, broken=yes never answers
release() {
    local version=$1 rooms=$2 broken=${3:-no}
    on main "set -e
stage=\$(mktemp -d)
mkdir -p \$stage/src/Ansekai/backend/build \$stage/src/Ansekai/backend/migrations \$stage/src/Ansekai/frontend/.next \$stage/src/Ansekai/frontend/public \$stage/deps/lib
cp /opt/deploy/test/stub/ansekai \$stage/src/Ansekai/backend/build/ansekai
echo $rooms >\$stage/src/Ansekai/backend/build/rooms
[[ $broken == no ]] || touch \$stage/src/Ansekai/backend/build/broken
cp /opt/deploy/test/stub/server.mjs \$stage/src/Ansekai/frontend/
cp -a /opt/deploy \$stage/src/Ansekai/deploy && rm -rf \$stage/src/Ansekai/deploy/test
chmod 755 \$stage
tar -czf /opt/ansekai/releases/ansekai-$version.tar.gz -C \$stage .
ldd --version | head -1 | grep -oE '[0-9]+\.[0-9]+\$' >/opt/ansekai/releases/ansekai-$version.glibc
rm -rf \$stage
bash /opt/deploy/release.sh announce $version >/dev/null"
}

current() { on node 'readlink /opt/ansekai/current'; }

say "A new server from nothing, as a user with sudo"
release 20260101-000001 0
on main 'bash /opt/deploy/ship.sh --new admin@node -- --domain node.test --email test@example.com --no-firewall --local-certs --region Test' || {
    on node 'tail -30 /var/lib/ansekai-release/ship.log' || true
    fail "the new server wasn't set up"
}
[[ $(current) == releases/20260101-000001 ]] || fail "the node runs $(current)"
on node 'systemctl is-active ansekai-backend ansekai-panel' >/dev/null || fail "the services don't run"
on node 'test ! -e /var/lib/ansekai/update/request.json' || fail "a new server was left without rooms"

# Caddy, the panel and the docs send one secret, the server believes the visitor they name only with it; no one else reads it
secrets=$(on node 'for file in /etc/ansekai/ansekai.env /etc/ansekai/panel.env /etc/ansekai/docs.env; do sed -n "s/^ANSEKAI_FRONTEND_SECRET=//p" $file; done; grep -o "X-Ansekai-Frontend [0-9a-f]*" /etc/caddy/Caddyfile | cut -d" " -f2 | sort -u')
[[ $(sort -u <<<"$secrets" | wc -l) == 1 && $(head -1 <<<"$secrets") =~ ^[0-9a-f]{64}$ ]] || fail "the secret of the frontend isn't one in every file: $secrets"
[[ $(on node 'stat -c "%U:%G %a" /etc/ansekai/panel.env /etc/ansekai/docs.env /etc/caddy/Caddyfile' | sort -u | tr '\n' ' ') == "root:caddy 640 root:root 600 " ]] ||
    fail "the files with the secret are readable by others: $(on node 'stat -c "%n %U:%G %a" /etc/ansekai/panel.env /etc/ansekai/docs.env /etc/caddy/Caddyfile')"

say "An update waits for the rooms of the server"
release 20260101-000002 0
on node 'sudo -u ansekai bash -c "echo 2 >/opt/ansekai/current/src/Ansekai/backend/build/rooms"' 2>/dev/null || on node 'echo 2 >/opt/ansekai/current/src/Ansekai/backend/build/rooms'
on node 'systemctl restart ansekai-backend'
started=$SECONDS
on main 'bash /opt/deploy/ship.sh admin@node' || fail "the update failed"
((SECONDS - started >= 30)) || fail "the update didn't wait for the rooms, it took $((SECONDS - started)) seconds"
[[ $(current) == releases/20260101-000002 ]] || fail "the node runs $(current)"
on node 'test ! -e /var/lib/ansekai/update/request.json' || fail "the node still takes no rooms after the update"
on node 'grep -q "no room is left" /var/lib/ansekai-release/ship.log' || fail "the log doesn't say the rooms ended"

say "--now doesn't wait"
release 20260101-000003 5
on node 'echo 5 >/opt/ansekai/current/src/Ansekai/backend/build/rooms && systemctl restart ansekai-backend'
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "the update with --now failed"
# Not by the time: the test has no certificate, install.sh waits for Caddy three minutes on every run
on node 'grep -q "takes no new rooms" /var/lib/ansekai-release/ship.log' && fail "--now waited for the rooms"
[[ $(current) == releases/20260101-000003 ]] || fail "the node runs $(current)"

say "A broken release goes back"
release 20260101-000004 0 yes
if on main 'bash /opt/deploy/ship.sh --now admin@node'; then fail "a broken release shipped as good"; fi
[[ $(current) == releases/20260101-000003 ]] || fail "the node runs $(current) after a broken release"
on node 'systemctl is-active ansekai-backend' >/dev/null || fail "the server doesn't run after it went back"

say "A restart starts with rooms, a request from before is over"
on node 'mkdir -p /var/lib/ansekai/update && echo "{\"deadline\": 1}" >/var/lib/ansekai/update/request.json'
docker restart node >/dev/null
for _ in $(seq 1 60); do on node 'systemctl is-active --quiet ansekai-backend' 2>/dev/null && break; sleep 1; done
on node 'systemctl is-active ansekai-backend' >/dev/null || fail "the server didn't start after a restart"
on node 'test ! -e /var/lib/ansekai/update/request.json' || fail "the request from before the restart stayed"
[[ $(current) == releases/20260101-000003 ]] || fail "the node runs $(current) after a restart"

say "A second run of the same release"
release 20260101-000005 0
on main 'bash /opt/deploy/ship.sh admin@node' || fail "an update failed"
on main 'bash /opt/deploy/ship.sh admin@node' || fail "shipping the same release again failed"
[[ $(current) == releases/20260101-000005 ]] || fail "the node runs $(current)"

say "A package that isn't the signed one runs nothing of itself"
# Its own release.sh would check its own signature as root: the one of the main checks it first, so the script inside never runs
release 20260101-000006 0
on main 'set -e
stage=$(mktemp -d)
tar -xzf /opt/ansekai/releases/ansekai-20260101-000006.tar.gz -C $stage
printf "#!/usr/bin/env bash\ntouch /root/pwned\n" >$stage/src/Ansekai/deploy/release.sh
tar -czf /opt/ansekai/releases/ansekai-20260101-000006.tar.gz -C $stage .
rm -rf $stage'
on main 'bash /opt/deploy/ship.sh admin@node' >/dev/null 2>&1 && fail "a package that isn't the signed one was shipped"
on node 'test ! -e /root/pwned' || fail "the script inside a package that isn't the signed one ran as root"
[[ $(current) == releases/20260101-000005 ]] || fail "the node runs $(current) after a package that isn't the signed one"

say "The firewall follows the members the server writes"
# The node was installed without a firewall, ufw comes here: ansekai-firewall does nothing while ufw is off
on node 'systemctl is-enabled ansekai-firewall.timer >/dev/null' || fail "install.sh didn't turn on the timer of the firewall"
on node 'DEBIAN_FRONTEND=noninteractive apt-get install -y -q ufw >/dev/null && ufw allow 22/tcp >/dev/null && ufw --force enable >/dev/null' || fail "no ufw"
main_ip=$(on main "hostname -I | cut -d' ' -f1")
rules() { on node 'ufw status' | grep ansekai-member || true; }
on node "printf '# written by the server\n%s\n2001:db8::7\nnot an address\n1.2.3.4; rm -rf /\n' $main_ip >/var/lib/ansekai/members && /usr/local/sbin/ansekai-firewall" >/dev/null ||
    fail "ansekai-firewall failed"
[[ $(rules | grep -c "$main_ip ") -eq 3 ]] || fail "the main didn't get gossip and both ports of members: $(rules)"
[[ $(rules | grep -c "2001:db8::7") -eq 3 ]] || fail "an address of v6 wasn't opened: $(rules)"
! rules | grep -qE "1\.2\.3\.4|not" || fail "a line that isn't an address reached ufw: $(rules)"
# A range that isn't a member would open the ports to everyone, also as two halves
on node "printf '%s\n0.0.0.0/0\n0.0.0.0/1\n128.0.0.0/1\n::/0\n10.0.0.0/8\n' $main_ip >/var/lib/ansekai/members && /usr/local/sbin/ansekai-firewall" >/dev/null
! rules | grep -qE "0\.0\.0\.0/|128\.0\.0\.0/|::/0|Anywhere|10\.0\.0\.0/8" || fail "a wide range reached ufw: $(rules)"
on node "printf '%s\n2001:db8::7\n' $main_ip >/var/lib/ansekai/members && /usr/local/sbin/ansekai-firewall" >/dev/null
on node '/usr/local/sbin/ansekai-firewall' | grep -q opened && fail "a second run opened the same ports again"
on node "printf '%s\n' $main_ip >/var/lib/ansekai/members && /usr/local/sbin/ansekai-firewall" | grep -q "closed the ports of members to 2001:db8::7" ||
    fail "a member that left wasn't closed"
[[ $(rules | grep -c "2001:db8::7") -eq 0 && $(rules | grep -c "$main_ip ") -eq 3 ]] || fail "after a member left: $(rules)"
# Root follows no link the server could put there
on node "mv /var/lib/ansekai/members /var/lib/ansekai/real && ln -s /var/lib/ansekai/real /var/lib/ansekai/members && /usr/local/sbin/ansekai-firewall" >/dev/null
[[ $(rules | grep -c "$main_ip ") -eq 0 ]] || fail "a link was read: $(rules)"
on node 'rm -f /var/lib/ansekai/members /var/lib/ansekai/real && ufw --force disable >/dev/null'

say "A rollout of the main: the node takes the newest release once its rooms ended"
# The node knows its network like the server keeps it, in tables of its own role; the stand-in of the main gives the release like the server does
# The server keeps the network secret locked with the key install.sh made, release.sh opens it
sealed=$(on node "python3 -c 'import os; from cryptography.hazmat.primitives.ciphers.aead import AESGCM; key = bytes.fromhex(open(\"/etc/ansekai/secret.key\").read().strip()); nonce = os.urandom(12); print(\"enc1:\" + (nonce + AESGCM(key).encrypt(nonce, b\"secret\", None)).hex())'")
[[ $sealed == enc1:* ]] || fail "install.sh made no secret key or no python3-cryptography: $sealed"
on node "runuser -u postgres -- psql -q -d ansekai -c \"SET ROLE ansekai; CREATE TABLE site_settings (network_id TEXT, network_secret TEXT, role TEXT, node_name TEXT);
INSERT INTO site_settings VALUES ('test', '$sealed', 'node', 'node.test');
CREATE TABLE network_members (name TEXT, role TEXT, last_seen TIMESTAMPTZ DEFAULT now());
INSERT INTO network_members (name, role) VALUES ('http://main:8080', 'main');\""
docker exec -d main python3 /opt/deploy/test/stub/main.py
# The restart checks the release of the network before the server starts, there is nothing newer yet
on node 'echo 2 >/opt/ansekai/current/src/Ansekai/backend/build/rooms && systemctl restart ansekai-backend'
release 20260101-000007 0
# What the server writes when the main asks, ansekai-release-take.path starts the take as root
on node 'echo "{\"sequence\": 7, \"id\": 77}" >/var/lib/ansekai/update/take.json'
for _ in $(seq 1 30); do on node 'grep -q draining /var/lib/ansekai/update/take-state.json 2>/dev/null' && break; sleep 1; done
on node 'grep -q draining /var/lib/ansekai/update/take-state.json' || fail "the take didn't start: $(on node 'cat /var/lib/ansekai/update/take-state.json; journalctl -u ansekai-release-take -n 20' 2>&1)"
# A newer release comes out while the rooms end, the node takes that one
release 20260101-000008 0

# Not by the time: install.sh waits for Caddy three minutes on every run
for _ in $(seq 1 120); do on node 'grep -qE "\"(done|failed)\"" /var/lib/ansekai/update/take-state.json' && break; sleep 5; done
state=$(on node 'cat /var/lib/ansekai/update/take-state.json')
python3 -c 'import json, sys; s = json.loads(sys.argv[1]); sys.exit(0 if s["id"] == 77 and s["state"] == "done" and s["sequence"] == 8 else 1)' "$state" || {
    on node 'tail -20 /var/lib/ansekai-release/take.log' || true
    fail "the take didn't install the newest release: $state"
}
[[ $(current) == releases/20260101-000008 ]] || fail "the node runs $(current)"
on node 'grep -q "no room is left" /var/lib/ansekai-release/take.log' || fail "the take didn't wait for the rooms"
on node 'test ! -e /var/lib/ansekai/update/request.json -a ! -e /var/lib/ansekai/update/take.json' || fail "the node still takes no rooms after the take"

say "A main on the Caddy of its repository takes the node there with its next release"
# The releases before kept the Caddy of Debian, too old for X25519MLKEM768
on node 'test ! -e /etc/apt/sources.list.d/caddy-stable.list' || fail "the node took the repository of Caddy without being asked"
caddy_before=$(on node 'caddy version')
# What install.sh --update-caddy leaves on the main, the main of the test builds nothing and never runs apt
on main 'mkdir -p /etc/apt/sources.list.d && echo "# install.sh --update-caddy" >/etc/apt/sources.list.d/caddy-stable.list'
release 20260101-000009 0
on main 'grep -q "\"caddy\": \"upstream\"" /opt/ansekai/releases/latest.json' || fail "the release doesn't carry the Caddy of the main: $(on main 'cat /opt/ansekai/releases/latest.json')"
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "the update to the Caddy of its repository failed"
[[ $(current) == releases/20260101-000009 ]] || fail "the node runs $(current)"
on node 'test -f /etc/apt/sources.list.d/caddy-stable.list' || fail "the node didn't take the repository of Caddy"
caddy_after=$(on node 'caddy version')
on node 'v=$(caddy version | grep -oE "^v[0-9]+\.[0-9]+" | tr -d v); [[ $(printf "%s\n2.10\n" "$v" | sort -V | head -1) == 2.10 ]]' || fail "the node runs Caddy $caddy_after"
on node 'systemctl is-active --quiet caddy' || fail "Caddy doesn't run after the switch: $(on node 'journalctl -u caddy -n 15 -o cat')"
echo "Caddy ${caddy_before%% *} → ${caddy_after%% *}"

say "A member that lies runs nothing as root and writes nowhere"
# release.sh used what a member said before its signature: a sequence went into (( )), where a[$(command)] runs, and the name of the package into a path
before=$(current)
lie() {
    on main "python3 - <<'EOF'
import json
keys = open('/etc/ansekai/release-keys.json').read()
keys_signature = open('/etc/ansekai/release-keys.json.sig', 'rb').read().hex()
manifest = $1
# A lie that names a real release key gets as far as its signature
manifest['key'] = json.loads(keys)['keys'][0]['id'] if manifest.get('key') == 'real' else manifest.get('key')
answer = {'manifest': json.dumps(manifest), 'signature': '00' * 64, 'keys': $2 or keys, 'keysSignature': keys_signature}
open('/tmp/lie.json', 'w').write(json.dumps(answer))
EOF"
    on node 'ansekai-release update >/tmp/lie.log 2>&1 || true'
}
good="{'version': '20990101-000001', 'sequence': 999, 'package': 'ansekai-20990101-000001.tar.gz', 'sha256': '0' * 64, 'arch': 'x86_64', 'glibc': '2.0', 'key': 'x'}"
lie "{**$good, 'sequence': 'a[\$(touch /tmp/pwned-sequence)]'}" "None"
lie "$good" "json.dumps({'sequence': 'a[\$(touch /tmp/pwned-keys)]', 'keys': []})"
lie "{**$good, 'package': '../../../../etc/cron.d/pwned'}" "None"
lie "{**$good, 'version': '../x', 'package': 'ansekai-../x.tar.gz'}" "None"
lie "{**$good, 'key': 'real'}" "None"
on node 'ls /tmp/pwned-* /etc/cron.d/pwned /opt/ansekai/releases/release-999.json /opt/ansekai/releases/ansekai-20990101-000001.tar.gz* 2>/dev/null' &&
    fail "a lie of a member ran or wrote something: $(on node 'cat /tmp/lie.log')"
on node 'grep -q "signature of .* doesn.t match" /tmp/lie.log' || fail "the unsigned release wasn't refused by its signature: $(on node 'cat /tmp/lie.log')"
[[ $(current) == "$before" ]] || fail "the node runs $(current) after the lies"
on main 'rm -f /tmp/lie.json'

# The folder of updates is the server's: what it writes there is only read as whole numbers
on node 'echo "{\"rooms\": \"a[\$(touch /tmp/pwned-status)]\", \"at\": 1, \"deadline\": 1}" >/opt/ansekai/current/src/Ansekai/backend/build/lie-status'
on node 'timeout 120 ansekai-release drain 1 >/tmp/drain.log 2>&1; ansekai-release undrain >/dev/null 2>&1; rm -f /opt/ansekai/current/src/Ansekai/backend/build/lie-status'
on node 'test ! -e /tmp/pwned-status' || fail "a status of the server ran something as root: $(on node 'cat /tmp/drain.log')"
on node 'grep -q "can.t read" /tmp/drain.log' || fail "drain didn't refuse the status: $(on node 'cat /tmp/drain.log')"
on node 'test ! -L /var/lib/ansekai-release -a "$(stat -c %U /var/lib/ansekai-release)" = root' || fail "the folder of ship.run isn't root's"

say "What the server leaves in its folders runs nothing as root"
# A server installed from source never wrote its release in root's folder: release.sh brought the old folder of the server over on every run,
# a count went into (( )) and a name into paths. The server can also swap a file root writes in its folder for a link while root sets its owner
on node 'rm -f /var/lib/ansekai-release/moved /var/lib/ansekai-release/release /var/lib/ansekai-release/keys /var/lib/ansekai-release/previous.bak;
    cp /var/lib/ansekai-release/previous /var/lib/ansekai-release/previous.bak 2>/dev/null; rm -f /var/lib/ansekai-release/previous'
on node 'mkdir -p /var/lib/ansekai/release && cd /var/lib/ansekai/release && printf "a[\x24(touch /tmp/pwned-old)]" >keys && cp keys release &&
    printf "../../../tmp" >previous && ln -sf /etc/shadow manifest.json && chown -R ansekai:ansekai /var/lib/ansekai/release'
on node 'ansekai-release update >/tmp/old-state.log 2>&1 || true'
on node 'test ! -e /tmp/pwned-old' || fail "a count of the old folder ran something as root: $(on node 'cat /tmp/old-state.log')"
on node 'test ! -e /var/lib/ansekai-release/previous' || fail "a name of the old folder came over: $(on node 'cat /var/lib/ansekai-release/previous')"
on node '! grep -q "^root:" /var/lib/ansekai-release/* 2>/dev/null' || fail "a file the old folder linked to came over"
on node 'test -e /var/lib/ansekai-release/moved -a ! -e /var/lib/ansekai/release' || fail "the old folder is still read"
on node 'test ! -e /var/lib/ansekai-release/previous.bak || mv /var/lib/ansekai-release/previous.bak /var/lib/ansekai-release/previous'

# A FIFO in the old folder would hold root in the read for good
on node 'rm -f /var/lib/ansekai-release/moved && mkdir -p /var/lib/ansekai/release && mkfifo /var/lib/ansekai/release/keys && chown -R ansekai:ansekai /var/lib/ansekai/release'
on node 'timeout 120 ansekai-release update >/tmp/fifo.log 2>&1; test $? -ne 124' || fail "a FIFO in the old folder held release.sh: $(on node 'cat /tmp/fifo.log')"

# Files of root that the server would like to own: every new file of a write in its folder becomes a link to one of them as soon as it appears
on node 'printf canary >/root/canary && chown root:root /root/canary && chmod 600 /root/canary'
on node "cat >/tmp/swap.py <<'EOF'
import os, time
folders, ending = ['/var/lib/ansekai/update', '/var/lib/ansekai', '/var/lib/ansekai/backups'], time.time() + 60
while time.time() < ending:
    for folder in folders:
        for name in os.listdir(folder):
            if name.startswith('.part.') or name.startswith('.tmp'):
                try:
                    os.unlink(os.path.join(folder, name))
                    os.symlink('/root/canary', os.path.join(folder, name))
                except OSError:
                    pass
EOF
runuser -u ansekai -- ln -sf /root/canary /var/lib/ansekai/os-updates.json
runuser -u ansekai -- python3 /tmp/swap.py >/dev/null 2>&1 &
for _ in 1 2 3 4 5 6 7 8 9 10; do timeout 10 ansekai-release drain 1 >/dev/null 2>&1; ansekai-release undrain >/dev/null 2>&1; done
# The check of the updates of the system and the backup of the database write in folders of the server as root too
for _ in 1 2 3; do ansekai-os-check >/dev/null 2>&1; ansekai-backup >/dev/null 2>&1; done; wait"
[[ $(on node 'stat -c "%a %U" /root/canary; cat /root/canary') == $'600 root\ncanary' ]] || fail "root wrote through a link of the server: $(on node 'stat -c "%a %U" /root/canary; head -c 40 /root/canary')"
on node 'test ! -L /var/lib/ansekai/os-updates.json && ls /var/lib/ansekai/backups/ansekai-*.dump >/dev/null && test "$(stat -c "%U %a" /var/lib/ansekai/backups/ansekai-*.dump | sort -u)" = "root 600"' ||
    fail "the check or the backup didn't write their own files: $(on node 'ls -la /var/lib/ansekai/os-updates.json /var/lib/ansekai/backups/')"

say "Caddy takes its admin API on a socket"
# On localhost:2019 any process of the machine could change the sites of Caddy, a reload still reaches it through the socket
on node 'ss -ltn | grep -q ":2019 "' && fail "the admin API of Caddy listens on a port"
on node 'test -S /var/lib/caddy/admin.sock && systemctl reload caddy && systemctl is-active --quiet caddy' || fail "Caddy doesn't reload through its socket: $(on node 'journalctl -u caddy -n 20 --no-pager')"

say "The pages run apart from the server"
# A hole in the panel or the docs would have read the settings of the server and the environment of its process: they run as a user of their own now
# The main of this test only builds releases, the node runs the pages
for box in node; do
    pid=$(on $box 'systemctl show -p MainPID --value ansekai-panel')
    [[ $(on $box "stat -c %U /proc/$pid") == ansekai-web ]] || fail "the panel of $box doesn't run as ansekai-web"
    on $box "nsenter -t $pid -m -p -r -w -S ansekai-web -G ansekai-web -- cat /etc/ansekai/ansekai.env" >/dev/null 2>&1 && fail "the panel of $box reads ansekai.env"
    on $box "nsenter -t $pid -m -p -r -w -S ansekai-web -G ansekai-web -- ls /var/lib/ansekai" >/dev/null 2>&1 && fail "the panel of $box sees the data of the server"
    backend=$(on $box 'systemctl show -p MainPID --value ansekai-backend')
    on $box "nsenter -t $pid -m -p -r -w -S ansekai-web -G ansekai-web -- cat /proc/$backend/environ" >/dev/null 2>&1 && fail "the panel of $box reads the environment of the server"
    [[ $(on $box 'stat -c "%U %a" /etc/ansekai/panel.env') == "root 600" ]] || fail "panel.env of $box isn't root's alone"
done

printf '\n\033[32mok\033[0m, the deploy works on Debian 13 with systemd and sudo\n'
[[ ${keep:-yes} == yes ]] || docker rm -f main node >/dev/null
