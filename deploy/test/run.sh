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
    on node 'tail -30 /var/lib/ansekai/update/ship.log' || true
    fail "the new server wasn't set up"
}
[[ $(current) == releases/20260101-000001 ]] || fail "the node runs $(current)"
on node 'systemctl is-active ansekai-backend ansekai-panel' >/dev/null || fail "the services don't run"
on node 'test ! -e /var/lib/ansekai/update/request.json' || fail "a new server was left without rooms"

say "An update waits for the rooms of the server"
release 20260101-000002 0
on node 'sudo -u ansekai bash -c "echo 2 >/opt/ansekai/current/src/Ansekai/backend/build/rooms"' 2>/dev/null || on node 'echo 2 >/opt/ansekai/current/src/Ansekai/backend/build/rooms'
on node 'systemctl restart ansekai-backend'
started=$SECONDS
on main 'bash /opt/deploy/ship.sh admin@node' || fail "the update failed"
((SECONDS - started >= 30)) || fail "the update didn't wait for the rooms, it took $((SECONDS - started)) seconds"
[[ $(current) == releases/20260101-000002 ]] || fail "the node runs $(current)"
on node 'test ! -e /var/lib/ansekai/update/request.json' || fail "the node still takes no rooms after the update"
on node 'grep -q "no room is left" /var/lib/ansekai/update/ship.log' || fail "the log doesn't say the rooms ended"

say "--now doesn't wait"
release 20260101-000003 5
on node 'echo 5 >/opt/ansekai/current/src/Ansekai/backend/build/rooms && systemctl restart ansekai-backend'
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "the update with --now failed"
# Not by the time: the test has no certificate, install.sh waits for Caddy three minutes on every run
on node 'grep -q "takes no new rooms" /var/lib/ansekai/update/ship.log' && fail "--now waited for the rooms"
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
on node '/usr/local/sbin/ansekai-firewall' | grep -q opened && fail "a second run opened the same ports again"
on node "printf '%s\n' $main_ip >/var/lib/ansekai/members && /usr/local/sbin/ansekai-firewall" | grep -q "closed the ports of members to 2001:db8::7" ||
    fail "a member that left wasn't closed"
[[ $(rules | grep -c "2001:db8::7") -eq 0 && $(rules | grep -c "$main_ip ") -eq 3 ]] || fail "after a member left: $(rules)"
# Root follows no link the server could put there
on node "mv /var/lib/ansekai/members /var/lib/ansekai/real && ln -s /var/lib/ansekai/real /var/lib/ansekai/members && /usr/local/sbin/ansekai-firewall" >/dev/null
[[ $(rules | grep -c "$main_ip ") -eq 0 ]] || fail "a link was read: $(rules)"
on node 'rm -f /var/lib/ansekai/members /var/lib/ansekai/real && ufw --force disable >/dev/null'

say "A rollout of the main: the node takes the newest release once its rooms ended"
# The node knows its network like the server keeps it, the stand-in of the main gives the release like the server does
on node "runuser -u postgres -- psql -q -d ansekai -c \"CREATE TABLE site_settings (network_id TEXT, network_secret TEXT, role TEXT, node_name TEXT);
INSERT INTO site_settings VALUES ('test', 'secret', 'node', 'node.test');
CREATE TABLE network_members (name TEXT, role TEXT, last_seen TIMESTAMPTZ DEFAULT now());
INSERT INTO network_members (name, role) VALUES ('http://main:8080', 'main');\""
docker exec -d main python3 /opt/deploy/test/stub/main.py
# The restart checks the release of the network before the server starts, there is nothing newer yet
on node 'echo 2 >/opt/ansekai/current/src/Ansekai/backend/build/rooms && systemctl restart ansekai-backend'
release 20260101-000006 0
# What the server writes when the main asks, ansekai-release-take.path starts the take as root
on node 'echo "{\"sequence\": 6, \"id\": 77}" >/var/lib/ansekai/update/take.json'
for _ in $(seq 1 30); do on node 'grep -q draining /var/lib/ansekai/update/take-state.json 2>/dev/null' && break; sleep 1; done
on node 'grep -q draining /var/lib/ansekai/update/take-state.json' || fail "the take didn't start: $(on node 'cat /var/lib/ansekai/update/take-state.json; journalctl -u ansekai-release-take -n 20' 2>&1)"
# A newer release comes out while the rooms end, the node takes that one
release 20260101-000007 0

# Not by the time: install.sh waits for Caddy three minutes on every run
for _ in $(seq 1 120); do on node 'grep -qE "\"(done|failed)\"" /var/lib/ansekai/update/take-state.json' && break; sleep 5; done
state=$(on node 'cat /var/lib/ansekai/update/take-state.json')
python3 -c 'import json, sys; s = json.loads(sys.argv[1]); sys.exit(0 if s["id"] == 77 and s["state"] == "done" and s["sequence"] == 7 else 1)' "$state" || {
    on node 'tail -20 /var/lib/ansekai-release/take.log' || true
    fail "the take didn't install the newest release: $state"
}
[[ $(current) == releases/20260101-000007 ]] || fail "the node runs $(current)"
on node 'grep -q "no room is left" /var/lib/ansekai-release/take.log' || fail "the take didn't wait for the rooms"
on node 'test ! -e /var/lib/ansekai/update/request.json -a ! -e /var/lib/ansekai/update/take.json' || fail "the node still takes no rooms after the take"

say "A main on the Caddy of its repository takes the node there with its next release"
# The releases before kept the Caddy of Debian, too old for X25519MLKEM768
on node 'test ! -e /etc/apt/sources.list.d/caddy-stable.list' || fail "the node took the repository of Caddy without being asked"
caddy_before=$(on node 'caddy version')
# What install.sh --update-caddy leaves on the main, the main of the test builds nothing and never runs apt
on main 'mkdir -p /etc/apt/sources.list.d && echo "# install.sh --update-caddy" >/etc/apt/sources.list.d/caddy-stable.list'
release 20260101-000008 0
on main 'grep -q "\"caddy\": \"upstream\"" /opt/ansekai/releases/latest.json' || fail "the release doesn't carry the Caddy of the main: $(on main 'cat /opt/ansekai/releases/latest.json')"
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "the update to the Caddy of its repository failed"
[[ $(current) == releases/20260101-000008 ]] || fail "the node runs $(current)"
on node 'test -f /etc/apt/sources.list.d/caddy-stable.list' || fail "the node didn't take the repository of Caddy"
caddy_after=$(on node 'caddy version')
on node 'v=$(caddy version | grep -oE "^v[0-9]+\.[0-9]+" | tr -d v); [[ $(printf "%s\n2.10\n" "$v" | sort -V | head -1) == 2.10 ]]' || fail "the node runs Caddy $caddy_after"
on node 'systemctl is-active --quiet caddy' || fail "Caddy doesn't run after the switch: $(on node 'journalctl -u caddy -n 15 -o cat')"
echo "Caddy ${caddy_before%% *} → ${caddy_after%% *}"

printf '\n\033[32mok\033[0m, the deploy works on Debian 13 with systemd and sudo\n'
[[ ${keep:-yes} == yes ]] || docker rm -f main node >/dev/null
