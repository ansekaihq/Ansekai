#!/usr/bin/env bash
# The deploy on real machines in small: two Debian 13 containers with systemd, or Ubuntu 26.04 with BASE=ubuntu:26.04, a main and a node, SSH between them as a user with sudo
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
# The Debian the releases are built in
base=${BASE:-$(sed -n 's/^IMAGE=//p' "$deploy/release.sh")}
docker build -q --network host --build-arg "BASE=$base" -t "$image" - >/dev/null <<'DOCKER'
ARG BASE
FROM $BASE
# One request after another and again when it fails: what sits between a virtual machine and the internet may mix up plain HTTP
RUN printf 'Acquire::Retries "10";\nAcquire::http::Pipeline-Depth "0";\n' >/etc/apt/apt.conf.d/80-network
RUN apt-get update -q && apt-get install -y -q --no-install-recommends systemd systemd-sysv dbus openssh-server openssh-client sudo python3 curl \
        ca-certificates openssl rsync xz-utils tar gnupg iproute2 procps && apt-get clean
# install.sh in the containers asks over HTTPS, Ubuntu has its other mirrors
RUN sed -i 's|http://deb|https://deb|' /etc/apt/sources.list.d/debian.sources 2>/dev/null || true
# What Ubuntu comes with and restarts services after an update by itself
RUN apt-get update -q && apt-get install -y -q --no-install-recommends needrestart && apt-get clean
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
# The root key would be on the computer of the owner, here it stays on the main and signs a list twice
docker cp "$deploy" main:/opt/deploy
on main 'set -e
mkdir -p /etc/ansekai /opt/ansekai/releases /tmp/root && cd /tmp/root
openssl genpkey -algorithm ed25519 -out root.key && openssl pkey -in root.key -pubout -out /etc/ansekai/root.pub
openssl genpkey -algorithm ed25519 -out /etc/ansekai/release.key && openssl pkey -in /etc/ansekai/release.key -pubout -out /etc/ansekai/release.pub
id=$(openssl pkey -pubin -in /etc/ansekai/release.pub -outform DER | sha256sum | cut -c1-16)
public=$(grep -v -- ----- /etc/ansekai/release.pub | tr -d "\n")
printf "{\"sequence\": 1, \"keys\": [{\"id\": \"%s\", \"public\": \"%s\"}], \"revoked\": []}\n" "$id" "$public" >/etc/ansekai/release-keys.json
openssl pkeyutl -sign -inkey root.key -rawin -in /etc/ansekai/release-keys.json -out /etc/ansekai/release-keys.json.sig
mv /tmp/root /root/root-key'

# A release from the stand-ins and the deploy of this tree; rooms= is how many rooms its server plays, broken=yes never answers, broken=crashes answers
# and dies again, broken=migration has one that doesn't run
# Its files are of a user with a number of its own, like a clone in a home folder. docs=no has none, tools= is another deploy folder than the one of this
# tree. A script says which release it is from, a server that has only the files of a release still runs the one before
release() {
    local version=$1 rooms=$2 broken=${3:-no}
    on main "set -e
stage=\$(mktemp -d)
mkdir -p \$stage/src/Ansekai/backend/build \$stage/src/Ansekai/backend/migrations \$stage/src/Ansekai/frontend/.next \$stage/src/Ansekai/frontend/public \$stage/deps/lib
cp /opt/deploy/test/stub/ansekai \$stage/src/Ansekai/backend/build/ansekai
cp -L /usr/bin/python3 \$stage/src/Ansekai/backend/build/python3
echo $rooms >\$stage/src/Ansekai/backend/build/rooms
[[ $broken == no || $broken == migration ]] || echo $broken >\$stage/src/Ansekai/backend/build/broken
[[ $broken != migration ]] || touch \$stage/src/Ansekai/backend/build/migrate-fails
cp /opt/deploy/test/stub/server.mjs \$stage/src/Ansekai/frontend/
[[ ${docs:-yes} == no ]] || { mkdir -p \$stage/src/Docs/.next/server && cp /opt/deploy/test/stub/docs.mjs \$stage/src/Docs/server.mjs && echo $version >\$stage/src/Docs/.next/server/pages; }
cp -a ${tools:-/opt/deploy} \$stage/src/Ansekai/deploy && find \$stage/src/Ansekai/deploy/test -delete
echo '# of release $version' >>\$stage/src/Ansekai/deploy/scripts/os-check.sh
chown -R 1234:1234 \$stage
chmod 755 \$stage
tar -czf /opt/ansekai/releases/ansekai-$version.tar.gz -C \$stage .
ldd --version | head -1 | grep -oE '[0-9]+\.[0-9]+\$' >/opt/ansekai/releases/ansekai-$version.glibc
rm -rf \$stage
bash /opt/deploy/release.sh announce $version >/dev/null"
}

current() { on node 'readlink /opt/ansekai/current'; }
# What the server of the node would say it runs: the sequence of the manifest in the folder of its release, and the one root keeps
says() { on node 'python3 -c "import json; print(json.load(open(\"/opt/ansekai/current/manifest.json\"))[\"sequence\"], json.load(open(\"/var/lib/ansekai-release/manifest.json\"))[\"sequence\"])"'; }
state() { on node "cat /var/lib/ansekai-release/$1 2>/dev/null || true"; }
# The power goes and comes back: nothing gets a chance to clean up
boots() {
    docker kill node >/dev/null && docker start node >/dev/null
    for _ in $(seq 1 90); do on node 'systemctl is-active --quiet ansekai-backend' 2>/dev/null && break; sleep 1; done
    on node 'systemctl is-active --quiet ansekai-backend' || fail "the server didn't start with the machine: $(on node 'journalctl -u ansekai-release-check -u ansekai-backend -n 30 -o cat')"
}
# What a start does about releases ends in the background: the check of one that never had it, then the look for the one of the network and its install
settles() {
    sleep 2
    for _ in $(seq 1 300); do
        on node 'test ! -e /var/lib/ansekai-release/trying && ! systemctl list-jobs --no-legend | grep -q ansekai-release &&
            [[ $(systemctl show -p ActiveState --value ansekai-release-confirm ansekai-release-take | tr "\n" " ") != *activating* ]]' && return 0
        sleep 2
    done
    fail "what a start does never ended: $(on node 'journalctl -u ansekai-release-confirm -u ansekai-release-take -n 30 -o cat')"
}
# Whether the units and scripts around the server came with the release it runs
whole() {
    local version
    version=$(current)
    version=${version#releases/}
    [[ $(state system) == "$(says | cut -d' ' -f1) $version" && $(on node 'tail -n 1 /usr/local/sbin/ansekai-os-check') == "# of release $version" ]] ||
        fail "the node runs $version with the scripts of $(on node 'tail -n 1 /usr/local/sbin/ansekai-os-check') after $1, it says $(state system)"
}

say "A new server from nothing, as a user with sudo"
release 20260101-000001 0
# Somebody with an account on the server, who made the folder ship.sh once copied into
on node 'useradd -u 1234 -m other && runuser -u other -- mkdir -m 777 /tmp/ansekai-ship && runuser -u other -- touch /tmp/ansekai-ship/release.sh'
shipped=$(on main 'bash /opt/deploy/ship.sh --new admin@node -- --domain node.test --docs docs.node.test --email test@example.com --no-firewall --local-certs --region Test') || {
    echo "$shipped"
    on node 'tail -30 /var/lib/ansekai-release/ship.log' || true
    fail "the new server wasn't set up"
}
echo "$shipped"
[[ $(current) == releases/20260101-000001 ]] || fail "the node runs $(current)"
on node 'systemctl is-active ansekai-backend ansekai-panel' >/dev/null || fail "the services don't run"
on node 'test ! -e /var/lib/ansekai/update/request.json' || fail "a new server was left without rooms"

# The setup page asks for a code, who set the server up gets it from ship.sh and nobody else reads it
token=$(on node 'sed -n "s/^ANSEKAI_SETUP_TOKEN=//p" /etc/ansekai/ansekai.env')
[[ $token =~ ^[0-9a-f]{48}$ && $shipped == *"$token"*  && $shipped == *localhost:3000/setup* ]] || fail "ship.sh didn't end with the code of the setup page: $token"
[[ $(on node 'stat -c "%U:%G %a" /etc/ansekai/ansekai.env /var/lib/ansekai-release/ship.log' | tr '\n' ' ') == "root:ansekai 640 root:root 600 " ]] || fail "others read the code of the setup page"

# What runs as root is root's, whoever packed the release or the archive of Node.js; only the pages own their cache
[[ -z $(on node 'find /opt/ansekai /etc/ansekai /usr/local/sbin /etc/systemd/system ! -user root ! -path "*/.next*"') ]] ||
    fail "files that root runs are somebody else's: $(on node 'find /opt/ansekai /etc/ansekai /usr/local/sbin /etc/systemd/system ! -user root ! -path "*/.next*" -printf "%u %p\n" | head')"
[[ $(on node 'stat -c %U /opt/ansekai/current/src/Ansekai/frontend/.next /opt/ansekai/current/src/Docs/.next' | tr '\n' ' ') == "ansekai-web ansekai-docs " ]] || fail "the pages don't own their cache"
[[ $(on node 'ls /tmp/ansekai-ship; stat -c %U /tmp/ansekai-ship; ls -d /tmp/ansekai-ship.* 2>/dev/null') == $'release.sh\nother' ]] || fail "ship.sh copied into a folder of somebody else or left its own: $(on node 'ls -la /tmp /tmp/ansekai-ship')"

# Caddy and the panel send one secret, the server believes the visitor they name only with it; no one else reads it
secrets=$(on node 'for file in /etc/ansekai/ansekai.env /etc/ansekai/panel.env; do sed -n "s/^ANSEKAI_FRONTEND_SECRET=//p" $file; done; grep -o "X-Ansekai-Frontend [0-9a-f]*" /etc/caddy/Caddyfile | cut -d" " -f2 | sort -u')
[[ $(sort -u <<<"$secrets" | wc -l) == 1 && $(head -1 <<<"$secrets") =~ ^[0-9a-f]{64}$ ]] || fail "the secret of the frontend isn't one in every file: $secrets"

# The docs name their visitors without the secret: Caddy adds it to their pages, on this machine and to nothing else
on node 'grep -q FRONTEND_SECRET /etc/ansekai/docs.env' && fail "docs.env holds the secret of the frontend"
[[ $(on node 'curl -s -H "X-Forwarded-For: 203.0.113.7" http://127.0.0.1:3001/') == "{\"Client\": \"203.0.113.7\", \"Frontend\": \"$(head -1 <<<"$secrets")\"}" ]] ||
    fail "the docs don't reach the server as themselves: $(on node 'curl -s http://127.0.0.1:3001/')"
door=$(on node 'for path in /api/site /api/setup /api/docs/../site /api/docs/page/x; do curl -s -o /dev/null -w "%{http_code} " --path-as-is http://127.0.0.1:3002$path; done
    curl -s -o /dev/null -w "%{http_code}" -X POST http://127.0.0.1:3002/api/docs')
[[ $door == "404 404 404 404 404" ]] || fail "more than the pages of the docs go through their door: $door"
[[ $(on node 'ss -Hltn "sport = :3002" | awk "{ print \$4 }"') == 127.0.0.1:3002 ]] || fail "the door of the docs is open to other machines: $(on node 'ss -ltn')"
[[ $(on node 'stat -c "%U:%G %a" /etc/ansekai/panel.env /etc/ansekai/docs.env /etc/caddy/Caddyfile' | sort -u | tr '\n' ' ') == "root:caddy 640 root:root 600 " ]] ||
    fail "the files with the secret are readable by others: $(on node 'stat -c "%n %U:%G %a" /etc/ansekai/panel.env /etc/ansekai/docs.env /etc/caddy/Caddyfile')"

whole "a first install"
[[ $(says) == "1 1" && -z $(state trying) && $(state release) == 1 ]] || fail "the node says it runs $(says), it saw $(state release) and tries $(state trying)"
[[ $(on node 'stat -c "%U %a" /var/lib/ansekai-release/manifest.json /var/lib/ansekai-release/release /opt/ansekai/current/manifest.json' | sort -u) == "root 644" ]] || fail "the server can't read which release it runs"

say "An update waits for the rooms of the server"
release 20260101-000002 0
on node 'sudo -u ansekai bash -c "echo 2 >/opt/ansekai/current/src/Ansekai/backend/build/rooms"' 2>/dev/null || on node 'echo 2 >/opt/ansekai/current/src/Ansekai/backend/build/rooms'
on node 'systemctl restart ansekai-backend'
# A Caddyfile somebody could have opened before it held the secret, like the one of the package
caddyfile=$(on node 'chmod 644 /etc/caddy/Caddyfile && stat -c %i /etc/caddy/Caddyfile')
started=$SECONDS
on main 'bash /opt/deploy/ship.sh admin@node' || fail "the update failed"
[[ $(on node 'stat -c "%i %U:%G %a" /etc/caddy/Caddyfile') != "$caddyfile "* && $(on node 'stat -c "%U:%G %a" /etc/caddy/Caddyfile; ls -A /etc/caddy') == $'root:caddy 640\nCaddyfile' ]] ||
    fail "the secret went into a file that was open to others: $(on node 'ls -lai /etc/caddy')"
[[ $(on node 'sed -n "s/^ANSEKAI_SETUP_TOKEN=//p" /etc/ansekai/ansekai.env') == "$token" ]] || fail "an update changed the code of the setup page"
((SECONDS - started >= 30)) || fail "the update didn't wait for the rooms, it took $((SECONDS - started)) seconds"
[[ $(current) == releases/20260101-000002 ]] || fail "the node runs $(current)"
on node 'test ! -e /var/lib/ansekai/update/request.json' || fail "the node still takes no rooms after the update"
on node 'grep -q "no room is left" /var/lib/ansekai-release/ship.log' || fail "the log doesn't say the rooms ended"

# The migrations of the release ran with its own program before anything switched to it, while the server before it still answered
migrated() { on node "cd / && runuser -u postgres -- psql -d ansekai -tAc \"SELECT count(*) FROM stub_migrated WHERE folder LIKE '%/$1/%'\""; }
[[ $(migrated 20260101-000002) == 1 && $(on node "cd / && runuser -u postgres -- psql -d ansekai -tAc \"SELECT alive FROM stub_migrated WHERE folder LIKE '%/20260101-000002/%'\"") == t ]] ||
    fail "the migrations didn't run while the server before still served: $(on node 'cd / && runuser -u postgres -- psql -d ansekai -c "SELECT * FROM stub_migrated"')"

# The user of the server reaches no lock of root: who can open its file or has it open can hold an install or a backup away for good
on node 'grep -q "stub migrates .* holds nothing" /var/lib/ansekai-release/ship.log' || fail "the migrations hold a lock of root: $(on node 'grep "stub migrates" /var/lib/ansekai-release/ship.log')"
on node 'for lock in install database; do test -e /var/lib/ansekai-release/locks/$lock && ! runuser -u ansekai -- flock -n /var/lib/ansekai-release/locks/$lock true 2>/dev/null || exit 1; done' ||
    fail "the server can take a lock of root: $(on node 'ls -laR /var/lib/ansekai-release/locks')"
[[ -z $(on node 'find /var/lib/ansekai-release /opt/ansekai /etc/ansekai -name "*lock" -perm /066 -not -path "*/node/*"') ]] || fail "a lock file is open to others: $(on node 'find /var/lib/ansekai-release -name "*lock*" -ls')"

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
went_back() {
    [[ $(current) == releases/20260101-000003 && $(says) == "3 3" ]] || fail "the node runs $(current) and says $(says) after $1"
    on node 'systemctl is-active ansekai-backend' >/dev/null || fail "the server doesn't run after $1"
    [[ -z $(state trying) && $(state release) == 3 && $(state went-back) == "$2" ]] || fail "after $1 the node tries $(state trying), saw $(state release) and went back from $(state went-back)"
    [[ $(on node 'tail -n 1 /var/lib/ansekai-release/ship.log') == *"failed its health check, 20260101-000003 runs again"* ]] || fail "the last line doesn't say why: $(on node 'tail -n 3 /var/lib/ansekai-release/ship.log')"
}
went_back "a broken release" 4

# One that comes up, answers and dies again, over and over: an answer in between isn't health
release 20260101-000041 0 crashes
if on main 'bash /opt/deploy/ship.sh --now admin@node'; then fail "a release that dies after five seconds shipped as good"; fi
went_back "a release that keeps dying" 5

# The admin tries the same one again: it is unpacked again and goes through the whole install, a try isn't refused for what happened before
on node 'touch /opt/ansekai/releases/20260101-000041/old-files'
if on main 'bash /opt/deploy/ship.sh --now admin@node'; then fail "a release that dies after five seconds shipped as good"; fi
went_back "a second try" 5
on node 'test ! -e /opt/ansekai/releases/20260101-000041/old-files' || fail "the second try used the files of the first"

say "A migration that doesn't run changes nothing"
release 20260101-000042 0 migration
if on main 'bash /opt/deploy/ship.sh --now admin@node'; then fail "a release whose migrations don't run shipped as good"; fi
pid=$(on node 'systemctl show -p MainPID --value ansekai-backend')
[[ $(current) == releases/20260101-000003 && $(says) == "3 3" && -z $(state trying) ]] || fail "the node runs $(current), says $(says) and tries $(state trying) after a migration that failed"
[[ $(migrated 20260101-000042) == 1 ]] || fail "the migrations of the release never ran"
on node 'grep -q "the migrations of release 20260101-000042 didn.t run, this server keeps 20260101-000003" /var/lib/ansekai-release/ship.log' || fail "the log doesn't say why: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"

say "An install that stops half way leaves the release that ran"
# After the release is in place Caddy refuses its settings, and later the install is killed: nobody checked the release in between
release 20260101-000043 0
on node 'mv /usr/bin/caddy /usr/bin/caddy.real && printf "#!/bin/sh\n[ \"\$1\" != validate ] || exit 1\nexec /usr/bin/caddy.real \"\$@\"\n" >/usr/bin/caddy && chmod 755 /usr/bin/caddy'
if on main 'bash /opt/deploy/ship.sh --now admin@node'; then fail "an install that stopped at Caddy counted as good"; fi
on node 'mv /usr/bin/caddy.real /usr/bin/caddy'
[[ $(current) == releases/20260101-000003 && $(says) == "3 3" && -z $(state trying) ]] || fail "the node runs $(current), says $(says) and tries $(state trying) after half an install"
[[ $(on node 'systemctl show -p MainPID --value ansekai-backend') == "$pid" ]] || fail "the server restarted although it never left its release"
[[ $(on node 'tail -n 1 /var/lib/ansekai-release/ship.log') == *"stopped before the release was checked: Caddy doesn't take the settings"* ]] || fail "the last line doesn't say why: $(on node 'tail -n 3 /var/lib/ansekai-release/ship.log')"

# ship.sh watches from the main, an install that went with its machine is one that failed
wait_for_ship() {
    for _ in $(seq 1 60); do on main 'pgrep -f "[s]hip.sh --now" >/dev/null' || return 0; sleep 2; done
    fail "ship.sh still waits for an install that is gone: $(on main 'cat /tmp/killed.log')"
}
# Killed with no chance to clean up, like by a power cut: the next start of the machine is the first on the release, it checks it
on main 'bash /opt/deploy/ship.sh --now admin@node >/tmp/killed.log 2>&1 &'
for _ in $(seq 1 120); do [[ -n $(state trying) && $(current) == releases/20260101-000043 ]] && break; sleep 1; done
[[ $(state trying) == "7 20260101-000043" ]] || fail "the release isn't on trial while it is installed: $(state trying)"
boots
settles
wait_for_ship
[[ $(current) == releases/20260101-000043 && $(says) == "7 7" && $(state release) == 7 ]] || fail "the node runs $(current), says $(says) and saw $(state release) after the machine went down in an install"
whole "an install that went with its machine"
# This one was the server's own and its log is in the journal too: the code of the setup page is only where root reads
on node 'grep -q "ANSEKAI_SETUP_TOKEN, only root reads it" /var/lib/ansekai-release/start.log' || fail "the start didn't install, or shows the code: $(on node 'tail -n 20 /var/lib/ansekai-release/start.log')"
on node "journalctl -o cat | grep -q '$token'" && fail "the journal has the code of the setup page"
[[ $(on node 'stat -c "%U %a" /var/lib/ansekai-release/start.log') == "root 600" ]] || fail "others read the log of a start"
on node 'journalctl -b -u ansekai-release-confirm -o cat | grep -q "release 20260101-000043 answers"' || fail "nobody checked the release after the start: $(on node 'journalctl -u ansekai-release-confirm -n 20 -o cat')"

# The same with a release that doesn't answer: the start takes it back
release 20260101-000044 0 yes
on main 'bash /opt/deploy/ship.sh --now admin@node >/tmp/killed.log 2>&1 &'
for _ in $(seq 1 120); do [[ -n $(state trying) && $(current) == releases/20260101-000044 ]] && break; sleep 1; done
boots
settles
wait_for_ship
[[ $(current) == releases/20260101-000043 && $(says) == "7 7" && $(state went-back) == 8 ]] || fail "the node runs $(current), says $(says) and went back from $(state went-back) after a start on a broken release"
on node 'systemctl is-active --quiet ansekai-backend' || fail "the server doesn't run after the start took the release back"

# By hand it goes back too, once, and says what it runs; the next start stays there
release 20260101-000045 0
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "an update after all that failed"
[[ $(current) == releases/20260101-000045 && $(says) == "9 9" && -z $(state went-back) ]] || fail "the node runs $(current), says $(says)"
on node 'ansekai-release rollback' || fail "the node can't go back by hand"
[[ $(current) == releases/20260101-000043 && $(says) == "7 7" && $(state went-back) == 9 ]] || fail "after a rollback the node runs $(current) and says $(says)"
on node 'ansekai-release rollback' >/dev/null 2>&1 && fail "a second rollback went to a release that was no step back"
[[ $(current) == releases/20260101-000043 ]] || fail "a second rollback moved the node to $(current)"
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "the release the node went back from by hand can't come again"
[[ $(current) == releases/20260101-000045 ]] || fail "the node runs $(current)"

say "A restart starts with rooms, a request from before is over"
on node 'mkdir -p /var/lib/ansekai/update && echo "{\"deadline\": 1}" >/var/lib/ansekai/update/request.json'
boots
on node 'test ! -e /var/lib/ansekai/update/request.json' || fail "the request from before the restart stayed"
[[ $(current) == releases/20260101-000045 ]] || fail "the node runs $(current) after a restart"

say "A second run of the same release"
release 20260101-000005 0
on main 'bash /opt/deploy/ship.sh admin@node' || fail "an update failed"
on main 'bash /opt/deploy/ship.sh admin@node' || fail "shipping the same release again failed"
[[ $(current) == releases/20260101-000005 ]] || fail "the node runs $(current)"

say "push.sh leaves a server that installs releases alone"
# It copied over the release that runs before install.sh could refuse
before=$(on node 'cd /opt/ansekai/current/ && find . -type f -not -path "*/.next/*" -printf "%p %s %T@\n" | sort | sha256sum')
on main 'mkdir -p /Ansekai/deploy /Tsunagi /Kura && echo new >/Ansekai/deploy/release.sh; status=0; bash /opt/deploy/push.sh admin@node >/tmp/push.log 2>&1 || status=$?; test $status -eq 42 && grep -q "installs releases, update it with ship.sh" /tmp/push.log' ||
    fail "push.sh didn't refuse: $(on main 'cat /tmp/push.log')"
[[ $(on node 'cd /opt/ansekai/current/ && find . -type f -not -path "*/.next/*" -printf "%p %s %T@\n" | sort | sha256sum') == "$before" ]] || fail "push.sh wrote into the release that runs"

say "One block of v6 counts as one address"
# A home has a whole /64: every address of it had limits of its own. The packets come from another network namespace, like from outside
on node 'sysctl -q -w net.ipv6.conf.all.disable_ipv6=0 net.ipv6.conf.default.disable_ipv6=0 && ip netns add outside && ip link add out0 type veth peer name out1 netns outside &&
    ip link set out0 up && ip addr add 2001:db8:ffff::1/64 dev out0 nodad && ip -n outside link set lo up && ip -n outside link set out1 up &&
    ip -n outside addr add 2001:db8:ffff::2/64 dev out1 nodad && ip -n outside -6 route add local 2001:db8:1::/48 dev lo' || fail "no second network"
# A new link takes a few seconds before it carries anything, SSH answers through it once it does
on node 'for _ in $(seq 1 30); do ip netns exec outside timeout 1 bash -c "exec 3<>/dev/tcp/2001:db8:ffff::1/22" 2>/dev/null && exit 0; sleep 1; done; exit 1' || fail "the second network doesn't reach the node"
knock() {
    on node "systemctl restart ansekai-guard && sleep 1 && ip netns exec outside python3 -c '
import socket
for number in range(400):
    knock = socket.socket(socket.AF_INET6, socket.SOCK_STREAM)
    knock.setblocking(False)
    knock.setsockopt(socket.IPPROTO_IPV6, 78, 1)
    knock.bind(($1, 0))
    knock.connect_ex((\"2001:db8:ffff::1\", 4001))
' && nft list table inet ansekai_guard | grep -E '@new(6|48) ' | grep -oE 'counter packets [0-9]+' | grep -oE '[0-9]+' | tr '\n' ' '"
}
read -r one_block bigger <<<"$(knock 'f"2001:db8:1:5::{number + 16:x}"')"
((one_block >= 200 && bigger == 0)) || fail "400 connections from one /64 weren't held back: $one_block and $bigger dropped"
read -r one_block bigger <<<"$(knock 'f"2001:db8:1:{number + 16:x}::5"')"
((one_block == 0 && bigger == 0)) || fail "400 homes with a connection each were held back: $one_block and $bigger dropped"
on node 'ip link del out0; ip netns del outside'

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
# Nor does it wait for a FIFO, and what only looks like an address keeps no member out
on node 'rm /var/lib/ansekai/members && runuser -u ansekai -- mkfifo /var/lib/ansekai/members && timeout 30 /usr/local/sbin/ansekai-firewall' || fail "a FIFO held the firewall"
on node "rm /var/lib/ansekai/members && printf '1.2.3\n*\n%s\n9.9.9.9/99999999999999999999\n' $main_ip >/var/lib/ansekai/members && cd / && /usr/local/sbin/ansekai-firewall" >/dev/null 2>&1 ||
    fail "a line that isn't an address stopped the firewall"
[[ $(rules | grep -c "$main_ip ") -eq 3 ]] || fail "a line that isn't an address kept a member out: $(rules)"
on node 'rm -f /var/lib/ansekai/members /var/lib/ansekai/real && ufw --force disable >/dev/null'

say "A rollout of the main: the node takes the newest release once its rooms ended"
# The node knows its network like the server keeps it, in tables of its own role; the stand-in of the main gives the release like the server does
# The server keeps the network secret locked with the key install.sh made, release.sh opens it
sealed=$(on node "python3 -c 'import os; from cryptography.hazmat.primitives.ciphers.aead import AESGCM; key = bytes.fromhex(open(\"/etc/ansekai/secret.key\").read().strip()); nonce = os.urandom(12); print(\"enc1:\" + (nonce + AESGCM(key).encrypt(nonce, b\"secret\", None)).hex())'")
[[ $sealed == enc1:* ]] || fail "install.sh made no secret key or no python3-cryptography: $sealed"
on node "runuser -u postgres -- psql -q -d ansekai -c \"SET ROLE ansekai; CREATE TABLE site_settings (network_id TEXT, network_secret TEXT, role TEXT, node_name TEXT, setup_done BOOLEAN);
INSERT INTO site_settings VALUES ('test', '$sealed', 'node', 'node.test', true);
CREATE TABLE network_members (name TEXT, role TEXT, last_seen TIMESTAMPTZ DEFAULT now());
INSERT INTO network_members (name, role) VALUES ('http://main:8080', 'main');\""
docker exec -d main python3 /opt/deploy/test/stub/main.py
# The members of this test have no certificate, plain HTTP only goes where the settings allow it
on node 'ansekai-release update >/tmp/plain.log 2>&1 && grep -q "http://main:8080 is no address of a member" /tmp/plain.log' || fail "the node asked a member over plain HTTP: $(on node 'cat /tmp/plain.log')"
on node 'echo ANSEKAI_INSECURE_NETWORK=true >>/etc/ansekai/ansekai.env'
# The restart checks the release of the network before the server starts, there is nothing newer yet
on node 'echo 2 >/opt/ansekai/current/src/Ansekai/backend/build/rooms && systemctl restart ansekai-backend'
settles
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
python3 -c 'import json, sys; s = json.loads(sys.argv[1]); sys.exit(0 if s["id"] == 77 and s["state"] == "done" and s["sequence"] == 13 else 1)' "$state" || {
    on node 'tail -20 /var/lib/ansekai-release/take.log' || true
    fail "the take didn't install the newest release: $state"
}
[[ $(current) == releases/20260101-000008 ]] || fail "the node runs $(current)"
whole "a rollout"
on node 'grep -q "no room is left" /var/lib/ansekai-release/take.log' || fail "the take didn't wait for the rooms"
on node 'test ! -e /var/lib/ansekai/update/request.json -a ! -e /var/lib/ansekai/update/take.json' || fail "the node still takes no rooms after the take"
on node 'grep -q "setup code" /var/lib/ansekai-release/take.log' && fail "a server that is set up already was told to set itself up"

# A file of the server that never ends: the take reads nothing of it and is over, the next one of the main isn't kept waiting
on node 'runuser -u ansekai -- mkfifo /var/lib/ansekai/update/take.json'
for _ in $(seq 1 30); do on node 'test ! -e /var/lib/ansekai/update/take.json && ! systemctl is-active --quiet ansekai-release-take && [[ $(systemctl show -p ActiveState --value ansekai-release-take) != activating ]]' && break; sleep 1; done
on node 'test ! -e /var/lib/ansekai/update/take.json && [[ $(systemctl show -p ActiveState --value ansekai-release-take) != activating ]]' || fail "a FIFO holds the take: $(on node 'systemctl status ansekai-release-take')"

say "A start takes only a release the main approved, whole and checked"
restarts() { on node 'systemctl restart ansekai-backend' || fail "the server didn't restart"; }
log_of_start() { on node 'journalctl -u ansekai-release-check -n 12 -o cat; cat /var/lib/ansekai-release/start.log'; }
# Its canary still runs it, or the admin stopped it: no member stands in for the main on that
release 20260101-000081 0
on main ': >/tmp/approved'
restarts
settles
[[ $(current) == releases/20260101-000008 && $(says) == "13 13" ]] && log_of_start | grep -q "has no release for this server now" || fail "a start took a release nobody approved: $(current), $(log_of_start)"
# A renewed certificate restarts the server too, that is no reason for another release
on main 'rm /tmp/approved'
on node 'touch /run/ansekai-keep-release'
restarts
settles
[[ $(current) == releases/20260101-000008 ]] && on node 'test ! -e /run/ansekai-keep-release' || fail "a restart about a certificate took a release: $(current)"
# Another install that runs looks after its release itself
on node 'flock /var/lib/ansekai-release/locks/install sleep 10 & sleep 1; systemctl restart ansekai-backend; wait'
settles
[[ $(current) == releases/20260101-000008 ]] || fail "a start in the middle of an install took a release of its own"
# The server starts on what it has and takes the release then like in a rollout, with its scripts and units: only its install.sh brings those
restarts
[[ $(current) == releases/20260101-000008 ]] || fail "a start put a release in place before anybody could check it: $(current)"
settles
[[ $(current) == releases/20260101-000081 && $(says) == "14 14" && $(state release) == 14 ]] || fail "a start didn't take the approved release: $(current), $(log_of_start)"
whole "a start"
on node 'test ! -e /var/lib/ansekai/update/request.json' || fail "the node takes no rooms after a start took a release"

# One that doesn't answer goes back by itself, and the next start leaves it alone
release 20260101-000082 0 yes
restarts
settles
[[ $(current) == releases/20260101-000081 && $(says) == "14 14" && $(state went-back) == 15 ]] || fail "a start on a broken release: $(current), $(says), $(log_of_start)"
on node 'systemctl is-active --quiet ansekai-backend' || fail "the server doesn't run after a start on a broken release"
restarts
settles
[[ $(current) == releases/20260101-000081 && -z $(state trying) ]] && log_of_start | grep -q "went back from release" || fail "the next start took the broken release again: $(log_of_start)"

say "A take the main asked for survives the machine going down"
take_state() { on node 'cat /var/lib/ansekai/update/take-state.json'; }
# Whether the take with this id ended: its state and the sequence it reached
ended() {
    for _ in $(seq 1 120); do
        python3 -c 'import json, sys; s = json.loads(sys.argv[1]); sys.exit(0 if s["id"] == int(sys.argv[2]) and s["state"] in ("done", "failed", "nothing", "held") else 1)' "$(take_state)" "$1" && break
        sleep 3
    done
    python3 -c 'import json, sys; s = json.loads(sys.argv[1]); print(s["id"], s["state"], s["sequence"])' "$(take_state)"
}
drains() {
    for _ in $(seq 1 60); do on node 'grep -q draining /var/lib/ansekai/update/take-state.json' && return 0; sleep 1; done
    fail "the take doesn't wait for the rooms: $(take_state)"
}
on node 'echo 4 >/opt/ansekai/current/src/Ansekai/backend/build/rooms'
restarts
settles
release 20260101-000083 0
# The canary is asked, no start would take the release yet
on main ': >/tmp/approved'
on node 'echo "{\"sequence\": 16, \"id\": 78}" >/var/lib/ansekai/update/take.json'
drains
boots
[[ $(ended 78) == "78 done 16" && $(current) == releases/20260101-000083 && $(says) == "16 16" ]] || fail "the take was lost with the machine: $(take_state), the node runs $(current)"

# The release that runs here with a new number, like after an announce: nothing is installed, and the main hears that the node has it
pid=$(on node 'systemctl show -p MainPID --value ansekai-backend')
on main 'bash /opt/deploy/release.sh announce 20260101-000083 >/dev/null'
on node 'echo "{\"sequence\": 17, \"id\": 79}" >/var/lib/ansekai/update/take.json'
[[ $(ended 79) == "79 done 17" && $(says) == "17 17" && $(on node 'systemctl show -p MainPID --value ansekai-backend') == "$pid" ]] || fail "the same release with a new number: $(take_state), $(says)"

say "Two updates at once"
# The take waits for the rooms when ship.sh brings the same release at once: the rooms aren't cut by the take, and it ends well too
on node 'echo 50 >/opt/ansekai/current/src/Ansekai/backend/build/rooms'
restarts
settles
release 20260101-000084 0
on node 'echo "{\"sequence\": 18, \"id\": 80}" >/var/lib/ansekai/update/take.json'
drains
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "--now had to wait for another update"
[[ $(ended 80) =~ ^80\ (done|nothing)\ 18$ && $(current) == releases/20260101-000084 && $(says) == "18 18" ]] || fail "the take beside ship.sh ended wrong: $(take_state)"
on node 'test ! -e /var/lib/ansekai/update/request.json' || fail "the node takes no rooms after two updates"
# Letting the server take rooms again under a drain that still waits doesn't end the wait with players in their rooms
on node 'echo 3 >/opt/ansekai/current/src/Ansekai/backend/build/rooms'
restarts
on node 'timeout 170 ansekai-release drain 1 >/tmp/undrained.log 2>&1 & sleep 5; rm -f /var/lib/ansekai/update/request.json /var/lib/ansekai/update/status.json; wait; grep -q "no room is left" /tmp/undrained.log' ||
    fail "a drain whose request went installed under its rooms: $(on node 'cat /tmp/undrained.log')"
on node 'ansekai-release undrain; echo 0 >/opt/ansekai/current/src/Ansekai/backend/build/rooms'
restarts
settles
on main 'rm -f /tmp/approved'

say "A server that starts again and again keeps no release away"
# Each start takes the request away: the wait for the rooms began anew every time, and what waited may be the release that mends the server
on node 'echo crashes >/opt/ansekai/current/src/Ansekai/backend/build/broken && systemctl restart ansekai-backend; timeout 200 ansekai-release drain 24 >/tmp/crashing.log 2>&1'
on node 'grep -qE "starts again and again|doesn.t run" /tmp/crashing.log' || fail "a drain waits for a server that keeps dying: $(on node 'cat /tmp/crashing.log')"
# One that lets no request stay is waited for until the deadline and no longer, whatever it says
on node 'unlink /opt/ansekai/current/src/Ansekai/backend/build/broken; systemctl restart ansekai-backend; ansekai-release undrain; echo 3 >/opt/ansekai/current/src/Ansekai/backend/build/rooms
    runuser -u ansekai -- timeout 200 bash -c "while :; do unlink /var/lib/ansekai/update/request.json 2>/dev/null; sleep 0.2; done" &
    timeout 200 ansekai-release drain 0 >/tmp/refused.log 2>&1; pkill -u ansekai -f "update/request.json"; ansekai-release undrain; true'
on node 'grep -q "the deadline passed" /tmp/refused.log' || fail "a server that takes the request away is waited for past the deadline: $(on node 'cat /tmp/refused.log')"
on node 'echo 0 >/opt/ansekai/current/src/Ansekai/backend/build/rooms'
restarts
settles

# systemd that doesn't answer for a moment, like while it starts itself anew, isn't a server that stopped: a drain asks again
on node 'mkdir -p /opt/stub && printf "#!/bin/sh\nif [ \"\$1\" = show ] && [ \$((\$(date +%%s) - \$(stat -c %%Y /opt/stub/since))) -lt 24 ]; then echo no answer >&2; exit 1; fi\nexec /usr/bin/systemctl \"\$@\"\n" >/opt/stub/systemctl && chmod 755 /opt/stub/systemctl && touch /opt/stub/since &&
    PATH=/opt/stub:$PATH timeout 170 ansekai-release drain 1 >/tmp/silent.log 2>&1; ansekai-release undrain; find /opt/stub -delete'
on node 'grep -q "no room is left" /tmp/silent.log' || fail "systemd without an answer ended a drain: $(on node 'cat /tmp/silent.log')"

say "A server systemd gave up on comes back, and stays whole under a new number"
release 20260101-000085 0
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "an update failed"
# It dies at once until systemd refuses to start it: the release before has to start all the same
limit() { on node "mkdir -p /etc/systemd/system/$1.d && printf '[Unit]\nStartLimitIntervalSec=600\nStartLimitBurst=$2\n' >/etc/systemd/system/$1.d/test.conf && systemctl daemon-reload"; }
unlimit() { on node "find /etc/systemd/system/$1.d -delete && systemctl daemon-reload"; }
limit ansekai-backend.service 3
on node 'printf "#!/bin/sh\nexit 1\n" >/opt/ansekai/current/src/Ansekai/backend/build/ansekai && systemctl reset-failed ansekai-backend; systemctl restart ansekai-backend;
    for _ in $(seq 1 60); do test "$(systemctl show -p ActiveState --value ansekai-backend)" = failed && exit 0; sleep 1; done; exit 1' || fail "the test didn't bring the server to its limit"
on node 'ansekai-release rollback >/tmp/back.log 2>&1' || fail "the release before didn't come back: $(on node 'tail -n 5 /tmp/back.log; systemctl status ansekai-backend | head -5')"
[[ $(current) == releases/20260101-000084 ]] && on node 'systemctl is-active --quiet ansekai-backend' || fail "after a rollback from a server that dies the node runs $(current)"
unlimit ansekai-backend.service
# Units and scripts that were left half done, and a release that can't be installed again because a newer one was here: no rooms end for that
units=$(state system)
on node 'echo none >/var/lib/ansekai-release/system'
restarts
settles
on node 'grep -q "can.t be installed again" /var/lib/ansekai-release/start.log && ! grep -q "takes no new rooms" /var/lib/ansekai-release/start.log' || fail "a start ended the rooms for an install that can't be: $(log_of_start)"
on node "echo '$units' >/var/lib/ansekai-release/system"
# The way the README takes the whole network back: the server that went back gets the new number and nothing else, also at its next start
pid=$(on node 'systemctl show -p MainPID --value ansekai-backend')
number=$(on main 'bash /opt/deploy/release.sh announce 20260101-000084 | sed "s/.*release-\([0-9]*\).json/\1/"')
on node 'echo "{\"sequence\": 1, \"id\": 81}" >/var/lib/ansekai/update/take.json'
[[ $(ended 81) == "81 done $number" && $(says) == "$number $number" && $(on node 'systemctl show -p MainPID --value ansekai-backend') == "$pid" ]] || fail "a node that went back takes the new number wrong: $(take_state), $(says)"
[[ $(state system) == "$number 20260101-000085" ]] || fail "the units of a node that went back aren't whole under the new number: $(state system)"
settles
restarts
settles
on node 'grep -q "nothing newer to take" /var/lib/ansekai-release/start.log && ! grep -q "installed once more" /var/lib/ansekai-release/start.log' || fail "a node that went back is installed again: $(log_of_start)"

say "A held server refuses an install before anything changes, and what the admin switched off stays off"
# A path unit that failed because its service reached its limit: no rollout reaches the node until something clears it, like the next install
limit ansekai-release-take.service 1
on node 'for _ in $(seq 1 60); do test "$(systemctl show -p ActiveState --value ansekai-release-take.path)" = failed && break; runuser -u ansekai -- touch /var/lib/ansekai/update/take.json; sleep 2; done
    test "$(systemctl show -p ActiveState --value ansekai-release-take.path)" = failed && unlink /var/lib/ansekai/update/take.json' || fail "the test didn't bring the path unit to its limit"
release 20260101-000086 0
around() { on node 'find /etc/ansekai /etc/caddy /etc/systemd/system /etc/sysctl.d /usr/local/sbin /opt/ansekai/releases -maxdepth 2 \( -type f -o -type l \) ! -name members -printf "%p %l %s %T@\n" | sort | sha256sum; readlink /opt/ansekai/current'; }
before=$(around)
on node 'touch -d "2020-01-01" /etc/ansekai/hold-release'
held=$(on main 'bash /opt/deploy/ship.sh --now admin@node 2>&1') && fail "an install on a held server counted as done"
[[ $held == *"this server keeps its release"* || $held == *"the server keeps its release"* ]] || fail "ship.sh doesn't say that the server is held: $held"
on node 'bash /opt/ansekai/current/src/Ansekai/deploy/install.sh --package /opt/ansekai/releases/latest.json >/tmp/held.log 2>&1' && fail "install.sh installed on a held server"
on node 'grep -q "this server keeps its release" /tmp/held.log' || fail "install.sh doesn't say that the server is held: $(on node 'tail -n 3 /tmp/held.log')"
on node 'unlink /etc/ansekai/hold-release'
[[ $(around) == "$before" ]] || fail "a refused install changed the server"
# A masked unit and a file that is a link to /dev/null
on node 'ln -sfn /dev/null /etc/sysctl.d/90-ansekai.conf; systemctl disable --now ansekai-backup.timer 2>/dev/null; ln -sfn /dev/null /etc/systemd/system/ansekai-backup.timer; systemctl daemon-reload'
# What apt starts is told to restart nothing, and the packages asked for stay as they are while rooms may run
on node 'printf "APT::Update::Post-Invoke {\"echo mode \$NEEDRESTART_MODE >>/tmp/apt-mode\";};\n" >/etc/apt/apt.conf.d/99-test'
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "an update beside a masked unit failed: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
[[ $(on node 'stat -c "%F" /dev/null; readlink /etc/sysctl.d/90-ansekai.conf /etc/systemd/system/ansekai-backup.timer; systemctl is-active ansekai-backup.timer') == $'character special file\n/dev/null\n/dev/null\ninactive' ]] ||
    fail "what was switched off isn't any more: $(on node 'ls -l /dev/null /etc/sysctl.d/90-ansekai.conf /etc/systemd/system/ansekai-backup.timer')"
[[ $(on node 'systemctl is-active ansekai-release-take.path') == active ]] || fail "a path unit that failed stays that way, no rollout reaches the node"
[[ $(on node 'sort -u /tmp/apt-mode') == "mode l" ]] || fail "apt may restart the server under its rooms: $(on node 'cat /tmp/apt-mode')"
[[ $(current) == releases/20260101-000086 ]] || fail "the node runs $(current)"
whole "an update beside what is switched off"
unlimit ansekai-release-take.service
on node 'unlink /etc/apt/apt.conf.d/99-test; unlink /etc/sysctl.d/90-ansekai.conf; unlink /etc/systemd/system/ansekai-backup.timer; systemctl daemon-reload'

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

# The names of members come from a database the server writes: one that is an option of curl would make root read a file of the server
members() { on node "runuser -u postgres -- psql -q -d ansekai -c \"SET ROLE ansekai; DELETE FROM network_members; INSERT INTO network_members (name, role, last_seen) VALUES $1;\""; }
on node 'mkdir -p "/var/lib/ansekai/c:/x/api/network" && printf "url = \"file:///etc/hostname\"\noutput = \"/root/pwned-curl\"\n" >"/var/lib/ansekai/c:/x/api/network/release" && chown -R ansekai:ansekai "/var/lib/ansekai/c:"'
members "('-K/var/lib/ansekai/c://x', 'main', now()), ('-o/root/pwned-curl', 'node', now()), ('http://main:8080/x --output /root/pwned-curl', 'node', now())"
on node 'ansekai-release update >/tmp/name.log 2>&1 || true; rm -rf "/var/lib/ansekai/c:"'
on node 'ls /root/pwned-curl 2>/dev/null' && fail "a name of a member reached curl as an option: $(on node 'cat /tmp/name.log')"
[[ $(on node 'grep -c "is no address of a member" /tmp/name.log') -eq 3 ]] || fail "a name that is no address was taken: $(on node 'cat /tmp/name.log')"

# While the main is away one member lies with a higher sequence and a package of its own, the release of the honest one is still found
docker exec -d -e PORT=8081 -e LIE=/tmp/lie-member.json main python3 /opt/deploy/test/stub/main.py
lie "{**$good, 'key': 'real'}" "None"
on main 'mv /tmp/lie.json /tmp/lie-member.json'
release 20260101-000010 0
members "('http://main:9', 'main', now()), ('http://main:8081', 'node', now()), ('http://main:8080', 'node', now() - interval '1 minute')"
on node 'ansekai-release update --approved >/tmp/liar.log 2>&1' || fail "the node took nothing: $(on node 'cat /tmp/liar.log')"
settles
[[ $(current) == releases/20260101-000010 ]] || fail "a member that lies kept the release of another away: $(on node 'cat /tmp/liar.log')"
on node 'grep -q "http://main:8081 gave a release that isn.t signed" /tmp/liar.log && grep -q "from http://main:8080" /tmp/liar.log' || fail "the liar was believed: $(on node 'cat /tmp/liar.log')"
members "('http://main:8080', 'main', now())"

# A release of a new release key brings the list that lets it sign, and the old key stops
on main 'set -e
cd /root/root-key
mv /etc/ansekai/release.key old.key && mv /etc/ansekai/release.pub old.pub
openssl genpkey -algorithm ed25519 -out /etc/ansekai/release.key && openssl pkey -in /etc/ansekai/release.key -pubout -out /etc/ansekai/release.pub
python3 - /etc/ansekai/release-keys.json "$(openssl pkey -pubin -in /etc/ansekai/release.pub -outform DER | sha256sum | cut -c1-16)" "$(grep -v -- ----- /etc/ansekai/release.pub | tr -d "\n")" <<EOF
import json, sys
path, key, public = sys.argv[1:]
keys = json.load(open(path))
keys["revoked"] = [entry["id"] for entry in keys["keys"]]
keys["keys"].append({"id": key, "public": public})
keys["sequence"] += 1
json.dump(keys, open(path, "w"))
EOF
openssl pkeyutl -sign -inkey root.key -rawin -in /etc/ansekai/release-keys.json -out /etc/ansekai/release-keys.json.sig'
release 20260101-000011 0
on node 'ansekai-release update --approved >/tmp/rotated.log 2>&1' || fail "the node took nothing of the new key: $(on node 'cat /tmp/rotated.log')"
settles
# Nobody restarted the server, the check did: what answers is the new release
on node 'readlink /proc/$(systemctl show -p MainPID --value ansekai-backend)/exe' | grep -q /releases/20260101-000011/ || fail "the server that was checked runs another release"
[[ $(current) == releases/20260101-000011 && $(on node 'grep -c "\"sequence\": 2" /etc/ansekai/release-keys.json') == 1 ]] || fail "the node didn't take the release of the new key: $(on node 'cat /tmp/rotated.log')"
on node 'systemctl restart ansekai-backend ansekai-panel ansekai-docs'

# The folder of updates is the server's: what it writes there is only read as whole numbers
on node 'echo "{\"rooms\": \"a[\$(touch /tmp/pwned-status)]\", \"at\": 1, \"deadline\": 1}" >/opt/ansekai/current/src/Ansekai/backend/build/lie-status'
on node 'timeout 120 ansekai-release drain 1 >/tmp/drain.log 2>&1; ansekai-release undrain >/dev/null 2>&1; rm -f /opt/ansekai/current/src/Ansekai/backend/build/lie-status'
on node 'test ! -e /tmp/pwned-status' || fail "a status of the server ran something as root: $(on node 'cat /tmp/drain.log')"
on node 'grep -q "can.t read" /tmp/drain.log' || fail "drain didn't refuse the status: $(on node 'cat /tmp/drain.log')"
# A server that puts its deadline off for good isn't waited for longer than the drain was asked for
on node 'echo "{\"rooms\": 5, \"at\": 9007199254740000, \"deadline\": 9007199254740000}" >/opt/ansekai/current/src/Ansekai/backend/build/lie-status'
on node 'timeout 240 ansekai-release drain 0 >/tmp/late.log 2>&1; ansekai-release undrain >/dev/null 2>&1; rm -f /opt/ansekai/current/src/Ansekai/backend/build/lie-status'
on node 'grep -q "the deadline passed with 5 rooms" /tmp/late.log' || fail "a server put the deadline of its own drain off: $(on node 'cat /tmp/late.log')"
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
folders, ending = ['/var/lib/ansekai/update', '/var/lib/ansekai'], time.time() + 60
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
# The check of the updates of the system writes in a folder of the server as root too
for _ in 1 2 3; do ansekai-os-check >/dev/null 2>&1; done; wait"
[[ $(on node 'stat -c "%a %U" /root/canary; cat /root/canary') == $'600 root\ncanary' ]] || fail "root wrote through a link of the server: $(on node 'stat -c "%a %U" /root/canary; head -c 40 /root/canary')"
on node 'test ! -L /var/lib/ansekai/os-updates.json -a -s /var/lib/ansekai/os-updates.json' || fail "the check didn't write its own file: $(on node 'ls -la /var/lib/ansekai')"
# What the server wrote there before isn't waited for either, nor believed
on node 'rm /var/lib/ansekai/os-updates.json && runuser -u ansekai -- mkfifo /var/lib/ansekai/os-updates.json && timeout 60 ansekai-os-check && test -f /var/lib/ansekai/os-updates.json' || fail "a FIFO held the check of the updates"

# A certificate the server never restarted on, because the run before was stopped or systemd didn't answer: this one does it
on node 'pid=$(systemctl show -p MainPID --value ansekai-backend); touch /run/ansekai-new-certificate; for _ in $(seq 1 40); do ansekai-sync-certs && break; sleep 5; done
    test ! -e /run/ansekai-new-certificate && test "$(systemctl show -p MainPID --value ansekai-backend)" != "$pid"' || fail "the server never restarts on its new certificate"
settles

# The certificate comes from a folder of Caddy: a link there gives the server no file of root
on node 'cert=$(find /var/lib/caddy -name node.test.crt | head -1); key=${cert%.crt}.key; test -n "$cert" && cmp -s "$key" /etc/ansekai/tls/key.pem &&
    mv "$key" /root/key && runuser -u caddy -- ln -s /root/canary "$key" && { ! ansekai-sync-certs; } 2>/dev/null && cmp -s /root/key /etc/ansekai/tls/key.pem &&
    rm "$key" && mv /root/key "$key" && ansekai-sync-certs' || fail "the certificate of Caddy was read through a link: $(on node 'ls -laR /var/lib/caddy/.local/share/caddy/certificates; ls -la /etc/ansekai/tls')"

say "Backups are root's, and one goes back as the server"
# The ones of before lay in a folder of the server, they go after their 14 days and the folder with them
on node 'mkdir -p /var/lib/ansekai/backups /var/backups/ansekai && touch -d "20 days ago" /var/lib/ansekai/backups/ansekai-2020-01-01.dump &&
    for day in 1 2 3 4 5; do touch -d "2$day days ago" /var/backups/ansekai/ansekai-2020-01-0$day.dump; done && touch /var/backups/ansekai/.part.killed && ansekai-backup' || fail "the backup failed"
# The newest three stay whatever their age, a clock that jumped ahead would have taken every one
[[ $(on node 'ls -A /var/backups/ansekai | tr "\n" " "') =~ ^ansekai-2020-01-01.dump\ ansekai-2020-01-02.dump\ ansekai-2020-01-03.dump\ ansekai-[0-9-]+.dump\ $ ]] ||
    fail "the old backups: $(on node 'ls -lA /var/backups/ansekai')"
on node 'rm /var/backups/ansekai/ansekai-2020-*'
[[ $(on node 'stat -c "%U %a" /var/backups/ansekai /var/backups/ansekai/*' | tr '\n' ' ') == "root 700 root 600 " ]] || fail "somebody else could change a backup: $(on node 'ls -laR /var/backups/ansekai')"
# How it ended is there for the server, which tells the admins
result() { on node 'python3 -c "import json; r = json.load(open(\"/var/lib/ansekai-release/backup.json\")); print(r[\"ok\"], r[\"good\"] > 0, r[\"at\"] == r[\"good\"], r[\"message\"])"'; }
[[ $(result) == "True True True " && $(on node 'stat -c "%U %a" /var/lib/ansekai-release/backup.json') == "root 644" ]] || fail "a good backup says: $(result)"
# Without room it writes nothing instead of filling the disk of the database: the last one was as big as no disk here
on node 'file=$(ls /var/backups/ansekai/ansekai-*.dump) && cp -p "$file" /root/good.dump && truncate -s 100T "$file" 2>/dev/null || truncate -s 8T "$file"; sleep 1; ! ansekai-backup 2>/dev/null' || fail "a backup without room ran"
[[ $(result) == "False True False the disk has room for "* ]] || fail "a backup without room says: $(result)"
on node 'mv /root/good.dump "$(ls /var/backups/ansekai/ansekai-*.dump)"; test "$(ls -A /var/backups/ansekai | wc -l)" = 1' || fail "a backup without room left something: $(on node 'ls -la /var/backups/ansekai')"
# An install that brings the database to its release isn't disturbed
on node 'flock /var/lib/ansekai-release/locks/database sleep 6 & sleep 1; started=$SECONDS; ansekai-backup && test $((SECONDS - started)) -ge 4' || fail "a backup started in the middle of the migrations"
[[ $(result) == "True True True " ]] || fail "the backup after them says: $(result)"
# The words of a program in another language, cut in the middle of a letter: the server reads the result only when it is a whole text
on node 'mv /usr/bin/pg_dump /usr/bin/pg_dump.real && printf "#!/bin/sh\npython3 -c \"import sys; sys.stderr.buffer.write((chr(120) * 159 + chr(287) * 500).encode()[:999])\"\nexit 1\n" >/usr/bin/pg_dump && chmod 755 /usr/bin/pg_dump;
    ansekai-backup 2>/dev/null; mv /usr/bin/pg_dump.real /usr/bin/pg_dump
    python3 -c "import json; r = json.load(open(\"/var/lib/ansekai-release/backup.json\")); r[\"message\"].encode(); assert not r[\"ok\"] and r[\"message\"].startswith(\"pg_dump failed (xxx\"), r"' ||
    fail "a backup that failed wrote a result no server reads: $(on node 'cat /var/lib/ansekai-release/backup.json')"
on node 'ansekai-backup' >/dev/null || fail "the backup after a failed one failed"
on node 'test ! -e /var/lib/ansekai/backups' || fail "the old folder of the backups stayed: $(on node 'ls -la /var/lib/ansekai/backups')"
# The way deploy/README.md tells: what is in a backup runs with the rights of the server only
on node 'cd / && runuser -u postgres -- createdb -O ansekai restored && export PGPASSWORD=$(sed -n "s|^DATABASE_URL=postgresql://ansekai:\([^@]*\)@.*|\1|p" /etc/ansekai/ansekai.env) &&
    pg_restore -h 127.0.0.1 -U ansekai -d restored --no-owner --exit-on-error /var/backups/ansekai/ansekai-*.dump && test "$(psql -h 127.0.0.1 -U ansekai -d restored -tAc "SELECT node_name FROM site_settings")" = node.test' ||
    fail "a backup doesn't go back as the user of the server"
on node 'cd / && runuser -u postgres -- dropdb restored'

say "An install that loses its terminal goes on, one that is stopped goes back"
# A person who installs by hand over SSH: the package is there, the install runs in the terminal of the session
sets_up() {
    release "$1" 0 "${2:-no}"
    on main 'cd /opt/ansekai/releases && manifest=$(readlink latest.json) && scp -q ansekai-'"$1"'.tar.gz $manifest $manifest.sig admin@node:/tmp/ &&
        ssh admin@node "sudo install -m 644 /tmp/ansekai-'"$1"'.tar.gz /tmp/$manifest /tmp/$manifest.sig /opt/ansekai/releases/" && echo $manifest >/tmp/by-hand'
}
by_hand() { echo 'ssh -tt admin@node "sudo bash /opt/ansekai/current/src/Ansekai/deploy/install.sh --package /opt/ansekai/releases/$(cat /tmp/by-hand)"'; }
reaches() {
    for _ in $(seq 1 400); do on node "grep -q '== $1' /var/lib/ansekai-release/install.log 2>/dev/null" && return 0; sleep 1; done
    fail "the install never came to $1: $(on node 'tail -n 20 /var/lib/ansekai-release/install.log')"
}
ends() {
    for _ in $(seq 1 200); do on node 'pgrep -f "[i]nstall.sh --package" >/dev/null' || return 0; sleep 2; done
    fail "the install by hand never ended: $(on node 'tail -n 20 /var/lib/ansekai-release/install.log')"
}
sets_up 20260101-000012
on node 'unlink /var/lib/ansekai-release/install.log 2>/dev/null; true'
docker exec -d main bash -c "sleep 1000 | $(by_hand) >/tmp/by-hand.log 2>&1"
reaches Health
on main 'pkill -KILL -x ssh; pkill -x sleep; true'
ends
[[ $(current) == releases/20260101-000012 && -z $(state trying) ]] && on node 'grep -q "the release answers" /var/lib/ansekai-release/install.log && grep -q "== Done" /var/lib/ansekai-release/install.log' ||
    fail "a lost SSH stopped the install in its health check: $(current), it tries $(state trying), $(on node 'tail -n 5 /var/lib/ansekai-release/install.log')"
whole "an install that lost its terminal"
[[ $(on node 'stat -c "%U %a" /var/lib/ansekai-release/install.log') == "root 600" ]] || fail "others read the log of an install"
# Ctrl+C in the health check: nobody looked at the release to the end, the one before comes back
sets_up 20260101-000013
on node 'unlink /var/lib/ansekai-release/install.log'
on main 'unlink /tmp/stop 2>/dev/null; true'
docker exec -d main bash -c "{ until test -e /tmp/stop; do sleep 1; done; printf '\003'; sleep 100; } | $(by_hand) >/tmp/by-hand.log 2>&1"
reaches Health
on main 'touch /tmp/stop'
ends
[[ $(current) == releases/20260101-000012 && -z $(state trying) ]] && on node 'tail -n 1 /var/lib/ansekai-release/install.log | grep -q "stopped before the release was checked"' ||
    fail "a stopped install left a release nobody checked: $(current), it tries $(state trying), $(on node 'tail -n 5 /var/lib/ansekai-release/install.log')"
on node 'systemctl is-active --quiet ansekai-backend' || fail "the server doesn't run after a stopped install"

say "An install cut off between the files and the scripts is finished by the next start"
settings=$(on node 'sort /etc/ansekai/ansekai.env | sha256sum; sha256sum </etc/ansekai/install.conf')
sets_up 20260101-000014
on node 'unlink /var/lib/ansekai-release/install.log'
# Caddy takes a minute for its settings, so the power goes in the middle of them. The real one keeps its name, install.sh knows it on its ports by that
on node 'mkdir -p /opt/slow && mv /usr/bin/caddy /opt/slow/caddy && printf "#!/bin/sh\n[ \"\$1\" != validate ] || sleep 60\nexec /opt/slow/caddy \"\$@\"\n" >/usr/bin/caddy && chmod 755 /usr/bin/caddy'
docker exec -d main bash -c "sleep 1000 | $(by_hand) >/tmp/by-hand.log 2>&1"
reaches Caddy
[[ $(state system) == none ]] || fail "scripts that change count as the ones of a release: $(state system)"
boots
on node 'mv /opt/slow/caddy /usr/bin/caddy'
on main 'pkill -KILL -x ssh; pkill -x sleep; true'
settles
[[ $(current) == releases/20260101-000014 && -z $(state trying) ]] || fail "the node runs $(current) and tries $(state trying) after half an install"
whole "half an install"
[[ $(on node 'sort /etc/ansekai/ansekai.env | sha256sum; sha256sum </etc/ansekai/install.conf') == "$settings" ]] || fail "the cut changed the settings of the server"
[[ -z $(on node 'find /etc/ansekai /etc/systemd/system /usr/local/sbin -type f -size 0') ]] || fail "an empty file was left: $(on node 'find /etc/ansekai /etc/systemd/system /usr/local/sbin -type f -size 0')"

say "A list of release keys whose install was cut off keeps no release away"
# An older release.sh wrote the list and its signature one after the other: the new list with the signature of the one before let nothing in, and the
# list itself wasn't newer than the one here
on main 'cd /root/root-key && python3 - /etc/ansekai/release-keys.json <<EOF
import json, sys
keys = json.load(open(sys.argv[1]))
keys["sequence"] += 1
json.dump(keys, open("/root/root-key/list.json", "w"))
EOF
openssl pkeyutl -sign -inkey root.key -rawin -in list.json -out list.json.sig && bash /opt/deploy/release.sh keys list.json list.json.sig' >/dev/null || fail "the main can't take a newer list"
[[ $(on main 'readlink /etc/ansekai/release-keys.json; readlink /etc/ansekai/release-keys.json.sig; ls /etc/ansekai | grep -c "^release-keys-"') == $'release-keys-3.json\nrelease-keys-3.json.sig\n2' ]] ||
    fail "the list and its signature aren't beside each other: $(on main 'ls -la /etc/ansekai')"
on main 'cat /etc/ansekai/release-keys.json' | docker exec -i node bash -c 'signature=$(readlink -f /etc/ansekai/release-keys.json.sig); cp $signature /tmp/before.sig;
    unlink /etc/ansekai/release-keys.json; unlink /etc/ansekai/release-keys.json.sig; cat >/etc/ansekai/release-keys.json; cp /tmp/before.sig /etc/ansekai/release-keys.json.sig'
on node 'ansekai-release verify $(ls /opt/ansekai/releases/release-*.json | tail -n 1)' >/dev/null 2>&1 && fail "the test left no broken list"
release 20260101-000015 0
on node 'ansekai-release update >/tmp/healed.log 2>&1' || fail "a broken list of keys kept a release away: $(on node 'tail -n 5 /tmp/healed.log')"
[[ $(current) == releases/20260101-000015 ]] || fail "the node runs $(current) after its list was broken"

say "Docs that stay bring no file of root with them"
# A release without docs keeps the ones of this server. Their pages own a folder of them, and may turn a part of it into a link while it is copied
on node 'runuser -u ansekai-docs -- bash -c "cd /opt/ansekai/current/src/Docs/.next && mkdir -p many/real && for number in \$(seq 1 3000); do echo page >many/real/\$number; done && ln -s /etc/ansekai many/link"'
docker exec -d node runuser -u ansekai-docs -- bash -c 'cd /opt/ansekai/releases/20260101-000015/src/Docs/.next/many && while :; do mv -T real away && mv -T link real; mv -T real link; mv -T away real; done'
docs=no release 20260101-000016 0
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "an update without docs failed: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
on node 'pkill -u ansekai-docs -f "mv -T real away"; true'
[[ $(current) == releases/20260101-000016 && $(on node 'cat /opt/ansekai/current/src/Docs/.next/server/pages') == 20260101-000015 ]] || fail "the docs didn't stay: $(on node 'ls -la /opt/ansekai/current/src/Docs')"
on node 'grep -rlE "DATABASE_URL|^[0-9a-f]{64}$" /opt/ansekai/current/src/Docs' && fail "the docs hold a file of root now"
[[ -z $(on node 'find /opt/ansekai/current/src/Docs -path "*/.next" -prune -o ! -user root -print') && -z $(on node 'find /opt/ansekai/current/src/Docs/.next ! -user ansekai-docs') ]] || fail "the docs have wrong owners"
on node 'systemctl is-active --quiet ansekai-docs' || fail "the docs don't run"

say "A server on 1.18.0 comes here by a rollout, by ship.sh, and after a start that took only the files"
# The real tools of that version, from git. They took the files of a release at a start and nothing of its scripts
if git -C "$deploy/.." rev-parse -q --verify v1.18.0 >/dev/null 2>&1; then
    on main 'mkdir -p /opt/deploy118'
    git -C "$deploy/.." archive "v1.18.0:deploy" | docker exec -i main tar -x -C /opt/deploy118
    old_server() {
        tools=/opt/deploy118 release "$1" 0
        on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "1.18.0 wasn't installed: $(on node 'tail -n 20 /var/lib/ansekai-release/ship.log')"
        # What a server of that version never had
        on node 'unlink /var/lib/ansekai-release/system; unlink /etc/systemd/system/ansekai-release-confirm.service; systemctl daemon-reload;
            chown -R ansekai-web:ansekai-web /opt/ansekai/current/src/Docs/.next; ! grep -q system_whole /usr/local/sbin/ansekai-release' || fail "the node isn't on 1.18.0"
    }
    # What the docs answer when they reach the server
    docs_answer() { [[ $(on node 'curl -s -m 5 http://127.0.0.1:3001/') == '{"Client": '* ]] || fail "the docs don't reach the server after $1: $(on node 'curl -s -m 5 http://127.0.0.1:3001/ | head -c 300; cat /etc/ansekai/docs.env')"; }
    old_server 20260101-000017
    # An install that stops at Caddy: its old file has no door for the docs, they go on with their old settings, also after a start
    release 20260101-000171 0
    on node 'mv /usr/bin/caddy /usr/bin/caddy.real && printf "#!/bin/sh\n[ \"\$1\" != validate ] || exit 1\nexec /usr/bin/caddy.real \"\$@\"\n" >/usr/bin/caddy && chmod 755 /usr/bin/caddy'
    on main 'bash /opt/deploy/ship.sh --now admin@node' >/dev/null 2>&1 && fail "an install that stopped at Caddy counted as good"
    on node 'mv /usr/bin/caddy.real /usr/bin/caddy; systemctl restart ansekai-docs; sleep 3'
    docs_answer "an install that stopped"
    on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "the install after it failed: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
    docs_answer "the update"
    # Back to 1.18.0 for the whole network: its docs run as another user, the folder of their pages goes back to that one
    on node 'ansekai-release rollback >/tmp/back.log 2>&1' || fail "no way back to 1.18.0: $(on node 'tail -n 5 /tmp/back.log')"
    docs_answer "a rollback to 1.18.0"
    on main 'bash /opt/deploy/release.sh announce 20260101-000017 >/dev/null'
    on node 'echo "{\"sequence\": 1, \"id\": 89}" >/var/lib/ansekai/update/take.json'
    [[ $(ended 89) == "89 done "* && $(current) == releases/20260101-000017 ]] || fail "an announce of 1.18.0: $(take_state), the node runs $(current)"
    on node '! grep -q system_whole /usr/local/sbin/ansekai-release' || fail "the announce of 1.18.0 left the scripts of the release after it"
    docs_answer "an announce of 1.18.0"
    [[ $(on node 'stat -c %U /opt/ansekai/current/src/Docs/.next; sed -n s/^User=//p /etc/systemd/system/ansekai-docs.service') == $'ansekai-web\nansekai-web' ]] || fail "the docs of 1.18.0 don't own their pages: $(on node 'ls -ld /opt/ansekai/current/src/Docs/.next')"

    docs=no release 20260101-000018 0
    on node 'echo "{\"sequence\": 1, \"id\": 90}" >/var/lib/ansekai/update/take.json'
    [[ $(ended 90) == "90 done "* && $(current) == releases/20260101-000018 ]] || fail "a rollout to 1.18.0: $(take_state), the node runs $(current), $(on node 'tail -n 5 /var/lib/ansekai-release/take.log')"
    whole "a rollout to 1.18.0"
    [[ $(on node 'cat /opt/ansekai/current/src/Docs/.next/server/pages; stat -c %U /opt/ansekai/current/src/Docs/.next') == $'20260101-000017\nansekai-docs' ]] || fail "the docs of 1.18.0 didn't come along"

    old_server 20260101-000019
    release 20260101-000020 0
    restarts
    [[ $(current) == releases/20260101-000020 && -z $(state system) ]] || fail "a start of 1.18.0 took $(current) and says $(state system)"
    on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "ship.sh doesn't bring the scripts to a server that has only the files: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
    whole "ship.sh to a server with only the files"
else
    echo "this clone has no tag v1.18.0, git fetch --tags brings it"
fi

say "A server that built its own code takes its first package"
# What install.sh of a clone leaves: src and deps are folders and there is no release
on node 'set -e; systemctl stop ansekai-backend ansekai-panel ansekai-docs; from=$(readlink -f /opt/ansekai/current); cd /opt/ansekai; unlink src; unlink deps; cp -a $from/src src; cp -a $from/deps deps; unlink current
    find releases -mindepth 1 -delete; cd /var/lib/ansekai-release; for file in manifest.json manifest.json.sig previous system release went-back trying finished; do test ! -e $file || unlink $file; done
    systemctl start ansekai-backend ansekai-panel ansekai-docs; sleep 2; systemctl is-active --quiet ansekai-backend' || fail "the test made no server built in place"
on main ': >/tmp/approved'
built() { on node 'test -d /opt/ansekai/src -a ! -L /opt/ansekai/src -a -d /opt/ansekai/deps -a ! -L /opt/ansekai/deps -a ! -e /opt/ansekai/current'; }
release 20260101-000021 0 migration
on main 'bash /opt/deploy/ship.sh --now admin@node' >/dev/null 2>&1 && fail "a release whose migrations don't run shipped as good"
built || fail "a package whose migrations failed changed a server built in place: $(on node 'ls -l /opt/ansekai')"
on node 'systemctl restart ansekai-backend; sleep 3; systemctl is-active --quiet ansekai-backend' || fail "a server built in place doesn't start after a package that failed"
# One that stops after the switch goes back to the tree the server built, which starts from its old places
release 20260101-000022 0 yes
on main 'bash /opt/deploy/ship.sh --now admin@node' >/dev/null 2>&1 && fail "a broken release shipped as good"
[[ $(current) == releases/built-* ]] && on node 'systemctl restart ansekai-backend; sleep 3; systemctl is-active --quiet ansekai-backend && test -x /opt/ansekai/src/Ansekai/backend/build/ansekai -a -d /opt/ansekai/deps/lib' ||
    fail "the server doesn't run on the tree it built: $(on node 'ls -l /opt/ansekai; readlink /opt/ansekai/current')"
# A cut between the move of a folder and its link: the next start mends it before the server needs it
on node 'unlink /opt/ansekai/src; unlink /opt/ansekai/deps'
boots
release 20260101-000023 0
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "a server built in place takes no package: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
settles
whole "the first package of a server built in place"
on main 'unlink /tmp/approved'

say "Caddy takes its admin API on a socket"
# On localhost:2019 any process of the machine could change the sites of Caddy, a reload still reaches it through the socket
on node 'ss -ltn | grep -q ":2019 "' && fail "the admin API of Caddy listens on a port"
on node 'test -S /var/lib/caddy/admin.sock && systemctl reload caddy && systemctl is-active --quiet caddy' || fail "Caddy doesn't reload through its socket: $(on node 'journalctl -u caddy -n 20 --no-pager')"

say "The pages run apart from the server"
# A hole in the panel or the docs would have read the settings of the server and the environment of its process: they run as a user of their own now
# The main of this test only builds releases, the node runs the pages
# What a hole in a unit would reach: a command as its user inside its namespaces, nsenter takes the user as a number
main_pid() { on node "systemctl show -p MainPID --value $1"; }
inside() {
    local pid
    pid=$(main_pid "$1")
    shift
    on node "nsenter -t $pid -m -p -r -w -S \$(stat -c %u /proc/$pid) -G \$(stat -c %g /proc/$pid) -- $*" 2>/dev/null
}
panel=$(main_pid ansekai-panel) docs=$(main_pid ansekai-docs) backend=$(main_pid ansekai-backend)
[[ $(on node "stat -c %U /proc/$panel /proc/$docs /proc/$backend" | tr '\n' ' ') == "ansekai-web ansekai-docs ansekai " ]] || fail "the services don't run as users of their own"
# Each reads itself, so what it can't read below isn't a command that failed
[[ $(inside ansekai-panel "grep -ac ANSEKAI_FRONTEND_SECRET=. /proc/$panel/environ") == 1 ]] || fail "the test can't look from inside the panel"
[[ $(inside ansekai-docs "grep -ac ANSEKAI_BACKEND_URL=. /proc/$docs/environ") == 1 ]] || fail "the test can't look from inside the docs"
for unit in ansekai-panel ansekai-docs; do
    inside $unit cat /etc/ansekai/ansekai.env >/dev/null && fail "$unit reads ansekai.env"
    inside $unit ls /var/lib/ansekai >/dev/null && fail "$unit sees the data of the server"
    inside $unit cat /proc/$backend/environ >/dev/null && fail "$unit reads the environment of the server"
done
# The panel holds the secret of the frontend, the docs neither hold it nor reach the panel
inside ansekai-docs cat /proc/$panel/environ >/dev/null && fail "the docs read the environment of the panel"
[[ $(on node 'stat -c "%U %a" /etc/ansekai/panel.env') == "root 600" ]] || fail "panel.env isn't root's alone"

say "The main gives a release to its nodes once it answers there itself"
# The real install.sh --release, only the container that builds is a stand-in: it leaves what a build leaves, broken when the test says so
docker exec -i main bash -c 'mkdir -p /root/code/Tsunagi /root/code/Kura /root/code/Ansekai/backend/migrations /root/code/Ansekai/frontend && cp -a /opt/deploy /root/code/Ansekai/deploy &&
    cp /opt/deploy/test/stub/server.mjs /root/code/Ansekai/frontend/ && cat >/usr/local/bin/podman && chmod 755 /usr/local/bin/podman' <<'EOF'
#!/usr/bin/env bash
set -e
cd /opt/ansekai/build
mkdir -p src/Ansekai/backend/build src/Ansekai/frontend/.next/standalone/.next src/Ansekai/frontend/.next/static src/Ansekai/frontend/public deps/lib
cp /opt/deploy/test/stub/ansekai src/Ansekai/backend/build/ansekai
cp -L /usr/bin/python3 src/Ansekai/backend/build/python3
# release.sh takes the program alone into its package, the stand-in finds the rest in its folder of migrations
echo 0 >src/Ansekai/backend/migrations/rooms
cp src/Ansekai/backend/build/python3 src/Ansekai/backend/migrations/python3
rm -f src/Ansekai/backend/migrations/broken
[[ ! -e /tmp/build-broken ]] || echo yes >src/Ansekai/backend/migrations/broken
ldd --version | head -1 | grep -oE '[0-9]+\.[0-9]+$' >src/.glibc
EOF
given() { on main 'readlink /opt/ansekai/releases/latest.json'; }
before=$(given)
# The mark of the Caddy step, this main has the Caddy of Debian
on main 'rm -f /etc/apt/sources.list.d/caddy-stable.list'
on main 'bash /root/code/Ansekai/deploy/install.sh --release --now --domain main.test --email test@example.com --no-firewall --local-certs --region Test >/tmp/release.log 2>&1' ||
    fail "the main can't build and install its release: $(on main 'tail -20 /tmp/release.log')"
good=$(given)
[[ $good != "$before" && $good == $(on main 'readlink /opt/ansekai/releases/built.json') ]] || fail "the release of the main isn't given to the nodes: $good"
version=$(on main 'readlink /opt/ansekai/current')
[[ $(on main 'python3 -c "import json; print(json.load(open(\"/opt/ansekai/releases/latest.json\"))[\"version\"])"') == "${version#releases/}" ]] || fail "the main gives another release than it runs"
[[ $(on main 'cut -d" " -f2 /var/lib/ansekai-release/system') == "${version#releases/}" ]] || fail "the scripts of the main aren't of its release: $(on main 'cat /var/lib/ansekai-release/system')"
# One that doesn't answer goes back on the main and nobody hears of it, not even by hand
on main 'touch /tmp/build-broken'
on main 'bash /root/code/Ansekai/deploy/install.sh --release --now >/tmp/release.log 2>&1' && fail "a broken release was installed on the main"
[[ $(given) == "$good" && $(on main 'readlink /opt/ansekai/current') == "$version" ]] || fail "a release that doesn't answer on the main went out: $(given), it runs $(on main 'readlink /opt/ansekai/current')"
on main 'readlink /opt/ansekai/releases/built.json' | grep -qv "^$good$" || fail "the broken release was never built"
broken=$(on main 'python3 -c "import json; print(json.load(open(\"/opt/ansekai/releases/built.json\"))[\"version\"])"')
on main "bash /opt/deploy/release.sh announce $broken" >/dev/null 2>&1 && fail "announce gave out a release that doesn't answer on the main"
[[ $(given) == "$good" ]] || fail "the refused announce changed what the main gives"
on main 'systemctl is-active --quiet ansekai-backend' || fail "the main doesn't run after it went back"

printf '\n\033[32mok\033[0m, the deploy works on %s with systemd and sudo\n' "${base%%@*}"
[[ ${keep:-yes} == yes ]] || docker rm -f main node >/dev/null
