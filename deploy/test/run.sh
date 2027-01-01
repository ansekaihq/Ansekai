#!/usr/bin/env bash
# The deploy on real machines in small: two Debian 13 containers with systemd, or Ubuntu 26.04 with BASE=ubuntu:26.04, a main and a node, SSH between them as a user with sudo
# like admin on AWS. The server and the panel are stand-ins (stub/), everything else is the real release.sh, ship.sh and install.sh:
# a new server from nothing, an update that waits for its rooms, --now, a broken release that goes back, a restart, a second run, and a rollout.
#
#   deploy/test/run.sh          needs docker on this machine and the internet for apt, Node.js and age; the containers stay for a look, keep=no removes them.
#                               prefix=mine- gives them names of their own, for a run beside another one. only=way-back brings servers back and moves
#                               them (way-back.sh) and nothing else, the whole run does that at its end on machines of its own

set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
deploy=$(dirname "$here")
prefix=${prefix:-}
image=${prefix}ansekai-deploy-test
network=${prefix}ansekai-deploy-test
step=0

say() { step=$((step + 1)); printf '\n\033[1m== %s. %s\033[0m\n' "$step" "$*"; }
fail() { printf '\033[31mFAILED:\033[0m %s\n' "$*" >&2; exit 1; }
on() { local box=$1; shift; docker exec "$prefix$box" bash -c "$*"; }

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
docker rm -f "${prefix}main" "${prefix}node" >/dev/null 2>&1 || true
docker network create "$network" >/dev/null 2>&1 || true

for box in main node; do
    docker run -d --name "$prefix$box" --hostname "$box" --network "$network" --network-alias "$box" --network-alias "$box.test" --privileged --cgroupns=private \
        --tmpfs /run --tmpfs /run/lock --shm-size 1g "$image" >/dev/null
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
docker cp "$deploy" "${prefix}main:/opt/deploy"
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
# and dies again, broken=elsewhere ends because its server runs on another machine, broken=migration has one that doesn't run, names=yes knows the use of the main under its name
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
[[ ${names:-no} == no ]] || touch \$stage/src/Ansekai/backend/migrations/216_usage_told.sql
touch \$stage/src/Ansekai/backend/migrations/224_life.sql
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
    docker kill "${prefix}node" >/dev/null && docker start "${prefix}node" >/dev/null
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

# The same for a machine whose server may not start with it
cuts() { docker kill "${prefix}node" >/dev/null && docker start "${prefix}node" >/dev/null; settles; }
ships() { on main 'bash /opt/deploy/ship.sh --now admin@node'; }
# ship.sh watches from the main, an install that went with its machine is one that failed
ships_alone() { on main 'bash /opt/deploy/ship.sh --now admin@node >/tmp/killed.log 2>&1 &'; }
wait_for_ship() {
    for _ in $(seq 1 450); do on main 'pgrep -f "[s]hip.sh --now" >/dev/null' || return 0; sleep 2; done
    fail "ship.sh still waits for an install that is gone: $(on main 'cat /tmp/killed.log')"
}
# Something of the node waits where the test wants to cut the power, a machine that starts again waits nowhere: a program in the place of the real one,
# until the file is gone that lies where nothing outlives the machine
waits_in() { on node "printf '#!/bin/sh\n[ ! -e /run/hold-$1 ] || sleep 900\nexec $2 \"\$@\"\n' >/usr/local/bin/$1 && chmod 755 /usr/local/bin/$1 && touch /run/hold-$1"; }
# Whether something on the node came to be, asked until it did
until_node() {
    local what=$1 try
    shift
    for try in $(seq 1 600); do on node "$*" >/dev/null 2>&1 && return 0; sleep 0.5; done
    fail "$what never came: $(on node 'tail -n 8 /var/lib/ansekai-release/ship.log')"
}
in_place() { until_node "$1 in its place" "test -s /var/lib/ansekai-release/trying && test \$(readlink /opt/ansekai/current) = releases/$1"; }
serves() { on node 'systemctl is-active --quiet ansekai-backend ansekai-panel && curl -sf -m 5 -o /dev/null http://127.0.0.1:3000/ && curl -sf -m 5 -o /dev/null http://127.0.0.1:4000/api/health'; }

if [[ ${only:-} == way-back ]]; then
    # shellcheck source=way-back.sh
    . "$here/way-back.sh"
    exit 0
fi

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
    [[ -z $(state trying) && $(state release) == 3 && $(state went-back) == *"$2" ]] || fail "after $1 the node tries $(state trying), saw $(state release) and went back from $(state went-back)"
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
on node 'mv /usr/bin/caddy /usr/bin/caddy.real && printf "#!/bin/sh\n[ \"\$1\" != validate ] || { printf \"\\\\033]52;c;ZWNobw==\\\\a\\\\033[2J\\\\n\"; exit 1; }\nexec /usr/bin/caddy.real \"\$@\"\n" >/usr/bin/caddy && chmod 755 /usr/bin/caddy'
if on main 'bash /opt/deploy/ship.sh --now admin@node' >"/tmp/${prefix}half.log" 2>&1; then fail "an install that stopped at Caddy counted as good"; fi
# What a server writes comes to this terminal as letters. Codes in it would put words into the clipboard of the admin or draw over what stands there
grep -q "^    error: Caddy doesn't take the settings" "/tmp/${prefix}half.log" && ! grep -q $'\033' "/tmp/${prefix}half.log" && grep -q '52;c;ZWNobw' "/tmp/${prefix}half.log" || fail "a server draws on the terminal of the main: $(cat -v "/tmp/${prefix}half.log")"
rm "/tmp/${prefix}half.log"
on node 'mv /usr/bin/caddy.real /usr/bin/caddy'
[[ $(current) == releases/20260101-000003 && $(says) == "3 3" && -z $(state trying) ]] || fail "the node runs $(current), says $(says) and tries $(state trying) after half an install"
[[ $(on node 'systemctl show -p MainPID --value ansekai-backend') == "$pid" ]] || fail "the server restarted although it never left its release"
[[ $(on node 'tail -n 1 /var/lib/ansekai-release/ship.log') == *"stopped before the release was checked: Caddy doesn't take the settings"* ]] || fail "the last line doesn't say why: $(on node 'tail -n 3 /var/lib/ansekai-release/ship.log')"

# Killed with no chance to clean up, like by a power cut: the next start of the machine is the first on the release, it checks it
on main 'bash /opt/deploy/ship.sh --now admin@node >/tmp/killed.log 2>&1 &'
in_place 20260101-000043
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
in_place 20260101-000044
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
docker exec -d "${prefix}main" python3 /opt/deploy/test/stub/main.py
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
on main 'rm -f /tmp/approved'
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
    for _ in $(seq 1 400); do
        python3 -c 'import json, sys; s = json.loads(sys.argv[1]); sys.exit(0 if s["id"] == int(sys.argv[2]) and s["state"] in ("done", "failed", "nothing", "held") else 1)' "$(take_state)" "$1" 2>/dev/null && break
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
starts() { on node "journalctl -u ansekai-backend -b -o cat | grep -c '^Started '"; }
before=$(starts)
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "--now had to wait for another update"
[[ $(ended 80) =~ ^80\ (done|nothing)\ 18$ && $(starts) == $((before + 1)) && $(current) == releases/20260101-000084 && $(says) == "18 18" ]] || fail "the take beside ship.sh ended wrong: $(take_state), $(($(starts) - before)) restarts"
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
docker exec -d -e PORT=8081 -e LIE=/tmp/lie-member.json "${prefix}main" python3 /opt/deploy/test/stub/main.py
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
docker exec -d "${prefix}main" bash -c "sleep 1000 | $(by_hand) >/tmp/by-hand.log 2>&1"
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
docker exec -d "${prefix}main" bash -c "{ until test -e /tmp/stop; do sleep 1; done; printf '\003'; sleep 100; } | $(by_hand) >/tmp/by-hand.log 2>&1"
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
docker exec -d "${prefix}main" bash -c "sleep 1000 | $(by_hand) >/tmp/by-hand.log 2>&1"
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
on main 'cat /etc/ansekai/release-keys.json' | docker exec -i "${prefix}node" bash -c 'signature=$(readlink -f /etc/ansekai/release-keys.json.sig); cp $signature /tmp/before.sig;
    unlink /etc/ansekai/release-keys.json; unlink /etc/ansekai/release-keys.json.sig; cat >/etc/ansekai/release-keys.json; cp /tmp/before.sig /etc/ansekai/release-keys.json.sig'
on node 'ansekai-release verify $(ls /opt/ansekai/releases/release-*.json | tail -n 1)' >/dev/null 2>&1 && fail "the test left no broken list"
release 20260101-000015 0
on node 'ansekai-release update >/tmp/healed.log 2>&1' || fail "a broken list of keys kept a release away: $(on node 'tail -n 5 /tmp/healed.log')"
[[ $(current) == releases/20260101-000015 ]] || fail "the node runs $(current) after its list was broken"

say "Docs that stay bring no file of root with them"
# A release without docs keeps the ones of this server. Their pages own a folder of them, and may turn a part of it into a link while it is copied
on node 'runuser -u ansekai-docs -- bash -c "cd /opt/ansekai/current/src/Docs/.next && mkdir -p many/real && for number in \$(seq 1 3000); do echo page >many/real/\$number; done && ln -s /etc/ansekai many/link"'
docker exec -d "${prefix}node" runuser -u ansekai-docs -- bash -c 'cd /opt/ansekai/releases/20260101-000015/src/Docs/.next/many && while :; do mv -T real away && mv -T link real; mv -T real link; mv -T away real; done'
docs=no release 20260101-000016 0
on main 'bash /opt/deploy/ship.sh --now admin@node' || fail "an update without docs failed: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
on node 'pkill -u ansekai-docs -f "mv -T real away"; true'
[[ $(current) == releases/20260101-000016 && $(on node 'cat /opt/ansekai/current/src/Docs/.next/server/pages') == 20260101-000015 ]] || fail "the docs didn't stay: $(on node 'ls -la /opt/ansekai/current/src/Docs')"
on node 'grep -rlE "DATABASE_URL|^[0-9a-f]{64}$" /opt/ansekai/current/src/Docs' && fail "the docs hold a file of root now"
[[ -z $(on node 'find /opt/ansekai/current/src/Docs -path "*/.next" -prune -o ! -user root -print') && -z $(on node 'find /opt/ansekai/current/src/Docs/.next ! -user ansekai-docs') ]] || fail "the docs have wrong owners"
on node 'systemctl is-active --quiet ansekai-docs' || fail "the docs don't run"

say "Only a release that answered is a way back"
# Nobody approved a release, a start of the node takes none
on main ': >/tmp/approved'
good=$(current)
good=${good#releases/}
# An install that is killed once its release is in place: the server goes on with the one before, and the next install finds one that nobody checked
release 20260101-000161 0
waits_in xargs /usr/bin/xargs
ships_alone
in_place 20260101-000161
on node 'systemctl kill -s KILL ansekai-ship; rm -f /run/hold-xargs; for _ in $(seq 1 30); do pgrep -f "[i]nstall.sh --package" >/dev/null || exit 0; sleep 1; done; exit 1' || fail "the install didn't die"
wait_for_ship
serves || fail "the server stopped with an install that was killed"
release 20260101-000162 0 yes
ships && fail "a broken release shipped as good"
[[ $(current) == releases/$good && $(state previous) == "$good" && -z $(state trying) ]] || fail "after a broken release on one that was never checked the node runs $(current), its way back is $(state previous)"
serves || fail "the server doesn't run after it went back"
# The same with a server that somebody stops then: nobody ever checked the one in place, it doesn't become the way back
release 20260101-000185 0
waits_in xargs /usr/bin/xargs
ships_alone
in_place 20260101-000185
on node 'systemctl kill -s KILL ansekai-ship; rm -f /run/hold-xargs; sleep 3; systemctl stop ansekai-backend'
wait_for_ship
release 20260101-000186 0
ships || fail "an update failed"
[[ $(current) == releases/20260101-000186 && $(state previous) == "$good" ]] || fail "a release that nobody checked is the way back: $(state previous)"
# Two cuts, the second before its release was in place: the one of the first is there, and the start gives it the check it never had
release 20260101-000163 0
waits_in xargs /usr/bin/xargs
ships_alone
in_place 20260101-000163
on node 'echo "999 20260101-000199" >/var/lib/ansekai-release/trying'
boots
settles
wait_for_ship
[[ $(current) == releases/20260101-000163 ]] && on node 'test -s /opt/ansekai/current/answered' || fail "the release of the first cut was never checked: $(current), $(on node 'journalctl -b -u ansekai-release-confirm -n 10 -o cat')"
whole "two cuts"
# The one before doesn't answer any more: an older one that did comes back, and a server that can run doesn't stay down
release 20260101-000164 0
ships || fail "an update failed"
on node 'echo yes >/opt/ansekai/current/src/Ansekai/backend/build/broken'
release 20260101-000165 0 yes
ships && fail "a broken release shipped as good"
[[ $(current) == releases/20260101-000163 && $(state previous) == 20260101-000163 && -z $(state trying) ]] ||
    fail "with a way back that doesn't answer the node runs $(current), its way back is $(state previous)"
serves || fail "the server doesn't run on the older release"
# By hand to one that doesn't answer: the one that ran stays, and that one is no way back any more
release 20260101-000166 0
ships || fail "an update failed"
on node 'echo yes >/opt/ansekai/releases/20260101-000163/src/Ansekai/backend/build/broken'
on node 'ansekai-release rollback >/tmp/back.log 2>&1' && fail "a rollback to a release that doesn't answer counted as done"
[[ $(current) == releases/20260101-000166 && -z $(state went-back) && $(state previous) != 20260101-000163 ]] ||
    fail "after a rollback that failed the node runs $(current), its way back is $(state previous): $(on node 'tail -n 3 /tmp/back.log')"
serves || fail "the server doesn't run after a rollback that failed"
# A server whose release has no mark, like after 1.18, and that was stopped for its migrations: a broken one goes back to what was there, not further
release 20260101-000169 0
ships || fail "an update failed"
on node 'find /opt/ansekai/releases -name answered -delete; echo 20260101-000166 >/var/lib/ansekai-release/previous; systemctl stop ansekai-backend'
release 20260101-000170 0 yes
ships && fail "a broken release shipped as good"
[[ $(current) == releases/20260101-000169 && $(state previous) == 20260101-000169 ]] || fail "a server that was stopped went back to $(current), its way back is $(state previous)"
serves || fail "a server that was stopped doesn't run after it went back"
# A release that brings a unit no server starts with: the one before comes back with its own, and the next start puts its whole system back
on main 'rm -rf /opt/deploy-unit; cp -a /opt/deploy /opt/deploy-unit; sed -i "s|^ExecStart=.*|ExecStart=/nowhere/ansekai|" /opt/deploy-unit/systemd/ansekai-backend.service'
tools=/opt/deploy-unit release 20260101-000160 0
ships && fail "a release whose server can't start shipped as good"
[[ $(current) == releases/20260101-000169 ]] || fail "after a broken unit the node runs $(current)"
on node '! grep -q nowhere /etc/systemd/system/ansekai-backend.service' && serves || fail "the unit of a broken release stayed: $(on node 'systemctl cat ansekai-backend | grep ExecStart')"
boots
settles
[[ $(current) == releases/20260101-000169 ]] || fail "after a start the node runs $(current)"
whole "a broken unit"
# By hand from a release that answers and has no mark to one that doesn't: whether it answers is known before it is left, and it comes back
on node 'cd /opt/ansekai/releases; find . -name answered -delete; other=$(ls -d 2*/ | grep -v 000169 | head -n 1); other=${other%/}; rm -f $other/failed; echo yes >$other/src/Ansekai/backend/build/broken; echo $other >/var/lib/ansekai-release/previous'
on node 'ansekai-release rollback >/tmp/back.log 2>&1' && fail "a rollback to a release that doesn't answer counted as done"
[[ $(current) == releases/20260101-000169 && -z $(state trying) && $(on node 'grep -c "answer either" /tmp/back.log') == 1 ]] && on node 'test -s /opt/ansekai/current/answered' ||
    fail "a server without marks runs $(current) after a rollback that failed: $(on node 'cat /tmp/back.log')"
serves || fail "a server without marks doesn't run after a rollback that failed"

say "A way back that is cut off goes on with the next start"
# The units of a release whose server can't start are still there when the power goes: the start gives the one before its own, and installs it once more
tools=/opt/deploy-unit release 20260101-000172 0
ships_alone
goes_back_to() { until_node "the way back to $1" "[[ \$(readlink /opt/ansekai/current) == releases/$1 && \$(cat /var/lib/ansekai-release/trying) == *' $1' ]]"; }
goes_back_to 20260101-000169
[[ $(state trying) == *" 20260101-000169" && $(state system) == none* ]] || fail "a release this goes back to isn't on trial: $(state trying), system $(state system)"
cuts
wait_for_ship
[[ $(current) == releases/20260101-000169 && -z $(state trying) ]] && on node '! grep -q nowhere /etc/systemd/system/ansekai-backend.service' && serves ||
    fail "after a cut with a broken unit the node runs $(current): $(on node 'journalctl -b -u ansekai-release-confirm -n 20 -o cat')"
whole "a cut with a broken unit"
# The release before doesn't answer any more, and the power goes while it has its turn: the start tries it and goes on to the one that does. The units
# that are here let it answer, they stay the good ones they were
release 20260101-000173 0
ships || fail "an update failed"
on node 'echo yes >/opt/ansekai/current/src/Ansekai/backend/build/broken'
release 20260101-000174 0 yes
ships_alone
goes_back_to 20260101-000173
broken=$(state accused)
[[ $broken == *" 20260101-000174" ]] || fail "nothing says which release this goes back from: $broken"
broken=${broken%% *}
cuts
wait_for_ship
[[ $(current) == releases/20260101-000169 && $(state previous) == 20260101-000169 && -z $(state trying) && $(state system) == [0-9]*" 20260101-000174" && " $(state went-back) " == *" $broken "* ]] &&
    on node 'test -e /opt/ansekai/releases/20260101-000174/failed -a ! -e /var/lib/ansekai-release/accused' && serves ||
    fail "after a cut on the way back the node runs $(current), tries $(state trying), its system is $(state system), it went back from $(state went-back): $(on node 'journalctl -b -u ansekai-release-confirm -n 20 -o cat')"
# In the middle of the check of the new one
release 20260101-000175 0 yes
ships_alone
until_node "the check of the release" '[[ $(cat /var/lib/ansekai-release/trying) == *" 20260101-000175" ]] && grep -q "== Health" /var/lib/ansekai-release/ship.log'
cuts
wait_for_ship
[[ $(current) == releases/20260101-000169 && -z $(state trying) ]] && on node 'test -e /opt/ansekai/releases/20260101-000175/failed' && serves || fail "after a cut in the check the node runs $(current) and tries $(state trying)"

say "While the machine lacks its database or its disk nothing counts against a release"
# The stand-in needs no database, here it ends without one like the real server does. PostgreSQL goes in the middle of the check of a good release
docker exec -i "${prefix}node" bash <<'EOF'
cat >/usr/local/bin/needs-database <<'SCRIPT'
#!/bin/sh
psql -X -q "$DATABASE_URL" -c 'SELECT 1' >/dev/null || { sleep 5; exit 1; }
SCRIPT
chmod 755 /usr/local/bin/needs-database
mkdir -p /etc/systemd/system/ansekai-backend.service.d
printf '[Service]\nExecStartPre=/usr/local/bin/needs-database\n' >/etc/systemd/system/ansekai-backend.service.d/test.conf
systemctl daemon-reload
systemctl list-units 'postgresql@*' --no-legend | sed 's/^ *//; s/ .*//' >/root/cluster
EOF
at_certificate() { until_node "the certificate of $1" "[[ \$(cat /var/lib/ansekai-release/trying) == *' $1' ]] && grep -q '== Certificate' /var/lib/ansekai-release/ship.log"; }
# What counts against a release and the one before it
blames() { on node "cd /opt/ansekai/releases; ls -d $1/failed $2/failed 2>/dev/null; test -s $2/answered || echo '$2 lost its mark'"; [[ $(state went-back) == "$before" ]] || echo "went back from $(state went-back)"; }
before=$(state went-back)
last=$(current)
last=${last#releases/}
release 20260101-000189 0
ships_alone
at_certificate 20260101-000189
on node 'systemctl mask --runtime --now postgresql $(cat /root/cluster) 2>/dev/null; systemctl restart ansekai-backend || true'
wait_for_ship
on node 'grep -q "stays on trial" /var/lib/ansekai-release/ship.log' || fail "the install doesn't say that the database is away: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
[[ $(current) == releases/20260101-000189 && $(state trying) == *" 20260101-000189" && -z $(blames 20260101-000189 "$last") ]] ||
    fail "a release is blamed for a database that is away: $(current), $(state trying), $(blames 20260101-000189 "$last")"
on node 'ansekai-release rollback >/tmp/back.log 2>&1' && fail "a rollback without the database counted as done"
[[ $(current) == releases/20260101-000189 ]] || fail "a rollback without the database changed the release: $(current)"
on node 'systemctl unmask --runtime postgresql $(cat /root/cluster) 2>/dev/null; systemctl start postgresql $(cat /root/cluster)'
settles
[[ $(current) == releases/20260101-000189 && -z $(state trying) && -z $(state went-back) ]] && on node 'test -s /opt/ansekai/current/answered' && serves ||
    fail "with its database back the node runs $(current) and tries $(state trying): $(on node 'journalctl -b -u ansekai-release-confirm -n 12 -o cat')"
# PostgreSQL runs and refuses the login of the server for some minutes: nothing is marked and no other release has a turn
before=$(state went-back)
release 20260101-000192 0
ships_alone
at_certificate 20260101-000192
sql() { on node "runuser -u postgres -- psql -X -q -d ansekai -c \"$1\""; }
sql "ALTER ROLE ansekai PASSWORD 'another'"
on node 'systemctl restart ansekai-backend || true'
wait_for_ship
sleep 130
[[ $(current) == releases/20260101-000192 && $(state trying) == *" 20260101-000192" && -z $(blames 20260101-000192 20260101-000189) ]] ||
    fail "a release is blamed for a login that is refused: $(current), $(state trying), $(blames 20260101-000192 20260101-000189)"
sql "ALTER ROLE ansekai PASSWORD '$(on node 'sed -n "s|^DATABASE_URL=postgresql://ansekai:\([^@]*\)@.*|\1|p" /etc/ansekai/ansekai.env')'"
settles
[[ $(current) == releases/20260101-000192 && -z $(state trying) ]] && serves || fail "with its login back the node runs $(current) and tries $(state trying)"
# Something keeps every release from answering that nobody asks for: each has one turn, then the new one stays and is looked at alone
on node 'cd /opt/ansekai/releases; for old in 2*/; do [ $old = 20260101-000192/ ] || rm -r "$old"; done
    mkdir -p /etc/systemd/system/ansekai-panel.service.d; printf "[Service]\nExecStart=\nExecStart=/bin/false\n" >/etc/systemd/system/ansekai-panel.service.d/test.conf; systemctl daemon-reload'
before=$(state went-back)
release 20260101-000193 0
ships && fail "a release without its panel shipped as good"
[[ $(current) == releases/20260101-000193 && $(state trying) == *" 20260101-000193 alone" && -z $(blames 20260101-000193 20260101-000192) ]] ||
    fail "after a round in which none answered the node runs $(current), tries $(state trying), $(blames 20260101-000193 20260101-000192)"
sleep 170
[[ $(current) == releases/20260101-000193 && $(state trying) == *" 20260101-000193 alone" ]] || fail "the releases take turns without an end: $(current), $(state trying)"
on node 'rm -r /etc/systemd/system/ansekai-panel.service.d; systemctl daemon-reload; systemctl reset-failed ansekai-panel; systemctl restart ansekai-panel'
settles
[[ $(current) == releases/20260101-000193 && -z $(state trying) ]] && serves || fail "with its panel back the node runs $(current) and tries $(state trying)"
# It goes away while a server is on its way back from a broken release: nobody can say whether the one before answers, so the way back begins anew once
# the database is there, and ends at that one
before=$(state went-back)
release 20260101-000191 0 yes
ships_alone
goes_back_to 20260101-000193
on node 'systemctl mask --runtime --now postgresql $(cat /root/cluster) 2>/dev/null; systemctl restart ansekai-backend || true'
wait_for_ship
[[ $(current) == releases/20260101-000191 && $(state trying) == *" 20260101-000191" && -z $(blames 20260101-000191 20260101-000193) ]] ||
    fail "a way back without the database ends at $(current), tries $(state trying), $(blames 20260101-000191 20260101-000193)"
on node 'systemctl unmask --runtime postgresql $(cat /root/cluster) 2>/dev/null; systemctl start postgresql $(cat /root/cluster)'
settles
[[ $(current) == releases/20260101-000193 && -z $(state trying) ]] && on node 'test -e /opt/ansekai/releases/20260101-000191/failed' && serves ||
    fail "with its database back the way back ended at $(current): $(on node 'journalctl -b -u ansekai-release-confirm -n 12 -o cat')"
on node 'rm /etc/systemd/system/ansekai-backend.service.d/test.conf; systemctl daemon-reload'
# The power goes in the middle of an update and the disk of the storage isn't there after it: no release starts on the empty folder, an older one neither
on node 'echo "tmpfs /var/lib/ansekai/storage tmpfs uid=$(id -u ansekai),mode=750 0 0" >>/etc/fstab; systemctl daemon-reload; mount /var/lib/ansekai/storage; systemctl restart ansekai-backend'
before=$(state went-back)
release 20260101-000190 0
ships_alone
at_certificate 20260101-000190
on node 'sed -i "/ansekai.storage/d" /etc/fstab; echo "/dev/disk/by-label/players /var/lib/ansekai/storage ext4 nofail,x-systemd.device-timeout=5s 0 0" >>/etc/fstab; sync'
docker kill "${prefix}node" >/dev/null && docker start "${prefix}node" >/dev/null
wait_for_ship
until_node "the check after the start" 'journalctl -b -u ansekai-release-confirm -o cat | grep -q "stays on trial"'
sleep 70
[[ $(current) == releases/20260101-000190 && $(state trying) == *" 20260101-000190" && -z $(blames 20260101-000190 20260101-000193) ]] ||
    fail "a release is blamed for a disk that is away: $(current), $(state trying), $(blames 20260101-000190 20260101-000193)"
on node 'curl -s -m 3 -o /dev/null http://127.0.0.1:4000/api/health' && fail "a server started on the empty folder of a disk that is away"
# It comes back, and the check that goes on every minute starts the server
on node 'sed -i "/ansekai.storage/d" /etc/fstab; echo "tmpfs /var/lib/ansekai/storage tmpfs uid=$(id -u ansekai),mode=750 0 0" >>/etc/fstab; systemctl daemon-reload; mount /var/lib/ansekai/storage'
settles
[[ $(current) == releases/20260101-000190 ]] && serves || fail "with its disk back the node runs $(current) and tries $(state trying): $(on node 'journalctl -b -u ansekai-release-confirm -n 12 -o cat')"
whole "a disk that was away"
on node 'sed -i "/ansekai.storage/d" /etc/fstab; systemctl daemon-reload; umount -l /var/lib/ansekai/storage; systemctl restart ansekai-backend'

say "A release brings its Node.js, and the way back has the one of before"
other=24.10.0
docker exec -i "${prefix}main" bash -s "$other" <<'EOF' || fail "the test can't make a release of another Node.js"
set -e
rm -rf /opt/deploy-node
cp -a /opt/deploy /opt/deploy-node
curl -fsSL "https://nodejs.org/dist/v$1/SHASUMS256.txt" -o /tmp/sums
for arch in x64 arm64; do
    sum=$(sed -n "s/  node-v$1-linux-$arch.tar.xz\$//p" /tmp/sums)
    [[ $sum =~ ^[0-9a-f]{64}$ ]]
    sed -i "s/^NODE_${arch^^}_SHA=[0-9a-f]*/NODE_${arch^^}_SHA=$sum/" /opt/deploy-node/install.sh
done
sed -i "s/^NODE_VERSION=[0-9.]*/NODE_VERSION=$1/" /opt/deploy-node/install.sh
EOF
node_version() { on node 'readlink /opt/ansekai/node; test -x /opt/ansekai/node/bin/node && /opt/ansekai/node/bin/node --version'; }
usual=$(node_version)
[[ $usual == nodes/v24* && $usual != *"$other"* ]] || fail "the node starts its pages with $usual"
tools=/opt/deploy-node release 20260101-000176 0
ships || fail "a release of another Node.js isn't installed: $(on node 'tail -n 8 /var/lib/ansekai-release/ship.log')"
[[ $(node_version) == "nodes/v$other"$'\n'"v$other" ]] && serves || fail "a release made for $other runs on $(node_version)"
# A broken one made for the usual one, and by hand from one that answers
release 20260101-000177 0 yes
ships && fail "a broken release shipped as good"
[[ $(node_version) == "nodes/v$other"$'\n'"v$other" ]] && serves || fail "after it went back the node starts its pages with $(node_version)"
release 20260101-000178 0
ships || fail "an update failed"
[[ $(node_version) == "$usual" ]] && serves || fail "a release made for $usual runs on $(node_version)"
on node 'ansekai-release rollback >/tmp/back.log 2>&1' || fail "a rollback failed: $(on node 'tail -n 3 /tmp/back.log')"
[[ $(node_version) == "nodes/v$other"$'\n'"v$other" ]] && serves || fail "after a rollback the node starts its pages with $(node_version)"
release 20260101-000179 0
ships || fail "an update failed"

say "A full disk and an older release change nothing"
# In a view of the disk of its own: the old releases go, and nothing lands anywhere else
docker exec -i "${prefix}node" unshare -m bash >/tmp/prune.log 2>&1 <<'EOF' || true
set -e
sed '/^\[\[ $# -ge 1 \]\]/,$d' /usr/local/sbin/ansekai-release >/run/functions.sh
mount --make-rprivate /
mount -t tmpfs -o size=6m tmpfs /opt/ansekai
mount -t tmpfs tmpfs /var/lib/ansekai-release
cd /opt/ansekai
mkdir -p releases/{old1,old2,old3,cur}
for old in old1 old2 old3 cur; do head -c 1M /dev/urandom >releases/$old/blob; done
date >releases/cur/answered; date >releases/old1/answered; date >releases/old2/failed; date >releases/old3/failed
ln -s releases/cur current
echo old1 >/var/lib/ansekai-release/previous
dd if=/dev/zero of=filler bs=1k 2>/dev/null || true
source /run/functions.sh
if declare -F attempt >/dev/null; then attempt prune; else prune || true; fi
echo "prune: $(ls -A releases | tr '\n' ' ')"
EOF
grep -q "^prune: cur old1 $" /tmp/prune.log || fail "a full disk keeps the old releases: $(cat /tmp/prune.log)"
on node 'test ! -e /release -a -z "$(ls -d /.gone.* 2>/dev/null)"' || fail "a release that goes landed in /: $(on node 'ls -A /')"
release 20260101-000180 0
on node 'mount -t tmpfs -o size=1m tmpfs /opt/ansekai/releases'
ships && fail "a package that doesn't fit on the disk shipped as good"
on node 'ls -A /opt/ansekai/releases | grep -q "part$"' && fail "ship.sh left half a file on a full disk: $(on node 'ls -la /opt/ansekai/releases')"
on node 'umount /opt/ansekai/releases'
serves || fail "a full disk stopped the server"
# An older one by hand: refused, and neither its tools nor its options stay
tools_of() { on node 'cat /usr/local/sbin/ansekai-release /etc/systemd/system/ansekai-release-* /etc/ansekai/install.conf | sha256sum'; }
before=$(tools_of)
on node 'set -e; cd /opt/ansekai/releases; rm -rf /root/older; mkdir /root/older; tar -xzf ansekai-20260101-000178.tar.gz -C /root/older ./src/Ansekai/deploy; echo "# older" >>/root/older/src/Ansekai/deploy/release.sh
for file in release-*.json; do ! grep -q "20260101-000178" $file || cp $file /tmp/older.name; done; grep -l "20260101-000178" release-*.json | head -n 1 >/tmp/older'
on node 'bash /root/older/src/Ansekai/deploy/install.sh --package /opt/ansekai/releases/$(cat /tmp/older) --region Elsewhere >/tmp/older.log 2>&1' && fail "an older release was installed"
[[ $(tools_of) == "$before" ]] && on node 'grep -q "older than one this server saw" /tmp/older.log' || fail "a refused release left something: $(on node 'tail -n 3 /tmp/older.log; tail -n 1 /usr/local/sbin/ansekai-release')"

say "What apt was stopped in is finished by the next start, and by the next install"
# A package of the system that takes long to set itself up, with a newer version of it in a repository on the node
on node 'set -e
mkdir -p /opt/slow && cd /opt/slow
for version in 1 2 3; do
    mkdir -p tree/DEBIAN
    printf "Package: ansekai-test-slow\nVersion: $version\nArchitecture: all\nMaintainer: test <test@example.com>\nDescription: test\n" >tree/DEBIAN/control
    printf "#!/bin/sh\n[ ! -e /run/hold-package ] || sleep 900\n" >tree/DEBIAN/postinst && chmod 755 tree/DEBIAN/postinst
    dpkg-deb --root-owner-group -b tree slow-$version.deb >/dev/null
done
dpkg -i slow-1.deb >/dev/null
echo "deb [trusted=yes] file:/opt/slow ./" >/etc/apt/sources.list.d/slow.list'
offers() { on node "cd /opt/slow && { dpkg-deb -f slow-$1.deb; printf 'Filename: ./slow-$1.deb\nSize: %s\nSHA256: %s\n' \$(stat -c %s slow-$1.deb) \$(sha256sum slow-$1.deb | cut -d' ' -f1); } >Packages"; }
slow() { on node 'dpkg-query -W -f "\${Version} \${db:Status-Status}" ansekai-test-slow'; }
offers 2
before=$(current)
release 20260101-000167 0
on node 'touch /run/hold-package'
ships_alone
until_node "apt in the middle of its work" 'dpkg-query -W -f "\${db:Status-Status}" ansekai-test-slow | grep -q half-configured'
boots
settles
wait_for_ship
[[ $(slow) == "2 installed" && -z $(on node 'dpkg --audit; ls -A /var/lib/ansekai-release/packages') ]] || fail "a start left apt in the middle of its work: $(slow), $(on node 'dpkg --audit')"
[[ $(current) == "$before" ]] && serves || fail "a cut in apt changed the release: $(current)"
# The same without a note of it, like from an install of 1.18 or an update by hand: the next install finishes it
offers 3
on node 'touch /run/hold-package'
docker exec -d "${prefix}node" bash -c 'apt-get update -q && DEBIAN_FRONTEND=noninteractive apt-get -y upgrade'
until_node "apt in the middle of its work" 'dpkg-query -W -f "\${db:Status-Status}" ansekai-test-slow | grep -q half-configured'
boots
settles
[[ $(slow) == "3 half-configured" ]] || fail "the test left no broken package: $(slow)"
ships || fail "an install stops at what apt left: $(on node 'tail -n 8 /var/lib/ansekai-release/ship.log')"
[[ $(slow) == "3 installed" && $(current) == releases/20260101-000167 ]] || fail "after an install over a broken package: $(slow), $(current)"
# A start that is cut off as well while it finishes them: the next one goes on with it
on node 'touch /run/hold-package; dpkg -i /opt/slow/slow-3.deb' >/dev/null 2>&1 &
until_node "a package in the middle of its setup" 'dpkg-query -W -f "\${db:Status-Status}" ansekai-test-slow | grep -q half-configured'
on node 'pkill -KILL -x dpkg; sleep 1; pkill -f "^sleep 900"; touch /var/lib/ansekai-release/packages/999999'
docker exec -d "${prefix}node" ansekai-release confirm
until_node "a start that finishes the packages" 'test -e /var/lib/ansekai-release/packages/cut.999999 && pgrep -f "[p]ostinst configure"'
boots
settles
[[ $(slow) == "3 installed" && -z $(on node 'ls -A /var/lib/ansekai-release/packages') ]] || fail "a second cut is forgotten: $(slow), $(on node 'ls -A /var/lib/ansekai-release/packages')"
# Somebody else uses apt meanwhile, it is waited for by what dpkg says of its lock
on node 'python3 -c "import fcntl, time
file = open(\"/var/lib/dpkg/lock-frontend\", \"w\")
fcntl.lockf(file, fcntl.LOCK_EX)
time.sleep(12)" & sleep 1; timeout 100 ansekai-release mend-packages >/tmp/mend.log 2>&1 && grep -q "another program uses apt" /tmp/mend.log' || fail "apt isn't waited for: $(on node 'cat /tmp/mend.log')"
# A package of the admin that can't be set up, with words like the ones about a lock: tried once, not for ten minutes, and a start waits for nothing
on node 'cd /opt/slow && printf "#!/bin/sh\necho x >>/tmp/runs\necho will not proceed with blocklists >&2\nexit 1\n" >tree/DEBIAN/postinst && sed -i "s/ansekai-test-slow/ansekai-test-bad/" tree/DEBIAN/control &&
    dpkg-deb --root-owner-group -b tree bad.deb >/dev/null; dpkg -i bad.deb >/dev/null 2>&1; : >/tmp/runs; touch /var/lib/ansekai-release/packages/999999'
on node 'timeout 100 ansekai-release confirm' || fail "a package that can't be set up holds the check of a release"
[[ $(on node 'wc -l </tmp/runs') -le 2 && -z $(on node 'ls -A /var/lib/ansekai-release/packages') ]] || fail "a package that can't be set up was tried $(on node 'wc -l </tmp/runs') times and is tried again: $(on node 'ls -A /var/lib/ansekai-release/packages')"
on node 'dpkg --purge ansekai-test-slow ansekai-test-bad >/dev/null; rm -rf /opt/slow; rm -f /etc/apt/sources.list.d/slow.list'

say "What the server leaves in its folder stops no install"
# Links that lead nowhere or to a folder of root, a file for a folder, folders for files, and all the time files that come and go
on node 'mkdir -p /root/kept && printf canary >/root/kept/canary && chmod 700 /root/kept && printf canary >/root/canary && chmod 600 /root/canary
runuser -u ansekai -- bash -c "cd /var/lib/ansekai && rm -rf update storage cache && ln -s /nowhere/at/all storage && ln -s /nowhere/else cache && ln -s /root/kept kept && ln -s /nowhere update && ln -s /root/canary link && mkdir -p release"
cat >/tmp/busy.py <<EOF
import os, time
ending = time.time() + 900
while time.time() < ending:
    for folder in ("/var/lib/ansekai", "/var/lib/ansekai/release", "/var/lib/ansekai/update/request.json", "/var/lib/ansekai/update/take-state.json", "/var/lib/ansekai/storage"):
        try:
            os.makedirs(folder, exist_ok=True)
            for number in range(40):
                open(f"{folder}/busy-{number}", "w").close()
            for number in range(40):
                os.unlink(f"{folder}/busy-{number}")
        except OSError:
            pass
EOF
runuser -u ansekai -- python3 /tmp/busy.py >/dev/null 2>&1 &'
release 20260101-000168 0
ships || fail "the server kept an install away: $(on node 'tail -n 8 /var/lib/ansekai-release/ship.log')"
on node 'timeout 60 ansekai-backup >/dev/null' || fail "the server keeps a backup away"
on node 'pkill -u ansekai -f busy.py; sleep 1; true'
[[ $(current) == releases/20260101-000168 ]] || fail "the node runs $(current)"
[[ $(on node 'cd /var/lib/ansekai && stat -c "%F %U" storage cache update | sort -u') == "directory ansekai" ]] || fail "the server has no folders: $(on node 'ls -la /var/lib/ansekai')"
on node 'ls -d /var/lib/ansekai/storage.aside-* /var/lib/ansekai/cache.aside-* >/dev/null' || fail "what was in the place of a folder is lost: $(on node 'ls -la /var/lib/ansekai')"
[[ $(on node 'stat -c "%U %a" /root/kept /root/kept/canary /root/canary | tr "\n" " "; cat /root/canary') == "root 700 root 644 root 600 canary" ]] || fail "root changed its own files through a link of the server: $(on node 'ls -laR /root/kept; ls -la /root/canary')"
on node 'rm -rf /var/lib/ansekai/*.aside-* /var/lib/ansekai/link /var/lib/ansekai/kept /root/kept; ansekai-release undrain; test ! -e /var/lib/ansekai/update/request.json' || fail "the node takes no rooms"
# The disk with the files of the players is away, as a link and as a mount: nothing is installed on an empty folder, and the server goes on
release 20260101-000181 0
pid=$(on node 'systemctl show -p MainPID --value ansekai-backend')
away() {
    ships && fail "an install went on without the disk of the storage, $1"
    [[ $(current) == releases/20260101-000168 && $(on node 'systemctl show -p MainPID --value ansekai-backend') == "$pid" ]] && serves || fail "a disk that is away stopped the server, $1"
    on node "tail -n 1 /var/lib/ansekai-release/ship.log | grep -q '$2'" || fail "the last line doesn't say what is away: $(on node 'tail -n 3 /var/lib/ansekai-release/ship.log')"
}
on node 'cd /var/lib/ansekai; mv storage storage.here; ln -s /mnt/disk/storage storage; echo "/dev/disk/by-label/nowhere /mnt/disk ext4 noauto 0 0" >>/etc/fstab'
away "a link to a disk of fstab" "/mnt/disk isn.t mounted"
on node 'cd /var/lib/ansekai; unlink storage; mv storage.here storage; sed -i "/by-label.nowhere/d" /etc/fstab; echo "/dev/disk/by-label/nowhere /var/lib/ansekai/storage ext4 noauto 0 0" >>/etc/fstab'
away "a line of fstab" "/var/lib/ansekai/storage isn.t mounted"
# Mounted there it is the disk of the server
on node 'sed -i "/by-label.nowhere/d" /etc/fstab; echo "tmpfs /var/lib/ansekai/storage tmpfs uid=$(id -u ansekai),mode=750 0 0" >>/etc/fstab; systemctl daemon-reload; mount /var/lib/ansekai/storage'
ships || fail "an install fails with a disk for the storage: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
on node 'nsenter -t $(systemctl show -p MainPID --value ansekai-backend) -m -S $(id -u ansekai) -- touch /var/lib/ansekai/storage/file && mountpoint -q /var/lib/ansekai/storage' || fail "the server can't write on the disk of the storage"
on node 'sed -i "/ansekai.storage/d" /etc/fstab; systemctl daemon-reload; umount -l /var/lib/ansekai/storage'
# A link that leads to a folder stays, whatever the way there: behind one is another here, and the files of the players are in it. /opt/ansekai as well
on node 'systemctl stop ansekai-backend ansekai-panel ansekai-docs; mkdir -p /srv/disk/files; echo file >/srv/disk/files/of-a-player; chown -R ansekai: /srv/disk/files; ln -s /srv/disk /srv/players
    cd /var/lib/ansekai; mv storage storage.here; ln -s /srv/players/files storage; mv /opt/ansekai /srv/ansekai; ln -s /srv/ansekai /opt/ansekai; systemctl start ansekai-backend ansekai-panel ansekai-docs; sleep 3'
serves || fail "the test can't move the server behind links"
before=$(current)
release 20260101-000194 0
ships || fail "an install fails behind links: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
[[ $(on node 'readlink /var/lib/ansekai/storage; cat /var/lib/ansekai/storage/of-a-player; ls -d /var/lib/ansekai/*.aside-* 2>/dev/null') == $'/srv/players/files\nfile' ]] ||
    fail "a link to the files of the players was touched: $(on node 'ls -la /var/lib/ansekai')"
[[ $(current) == releases/20260101-000194 && $(state previous) == "${before#releases/}" ]] && serves || fail "behind links the node runs $(current), its way back is $(state previous)"
on node 'systemctl stop ansekai-backend ansekai-panel ansekai-docs; cd /var/lib/ansekai; unlink storage; mv storage.here storage; unlink /opt/ansekai; mv /srv/ansekai /opt/ansekai; rm -r /srv/disk /srv/players; systemctl start ansekai-backend ansekai-panel ansekai-docs'
on main 'rm -f /tmp/approved'

say "A server on 1.18.0 comes here by a rollout, by ship.sh, and after a start that took only the files"
# The real tools of that version, from git. They took the files of a release at a start and nothing of its scripts
if git -C "$deploy/.." rev-parse -q --verify v1.18.0 >/dev/null 2>&1; then
    on main 'mkdir -p /opt/deploy118'
    git -C "$deploy/.." archive "v1.18.0:deploy" | docker exec -i "${prefix}main" tar -x -C /opt/deploy118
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

    # With the server stopped, like for a table that is in use all the time: the release that ran stays the way back, not the one before it
    old_server 20260101-000182
    old_server 20260101-000183
    on node 'systemctl stop ansekai-backend'
    release 20260101-000184 0
    ships || fail "a server of 1.18.0 that was stopped takes no release: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
    [[ $(current) == releases/20260101-000184 && $(state previous) == 20260101-000183 ]] || fail "the way back of a server that was stopped is $(state previous)"

    # The rollout of the main waits for the rooms of a server of 1.18.0 when ship.sh brings the same release: one restart, and both end well
    old_server 20260101-000187
    on node 'echo 50 >/opt/ansekai/current/src/Ansekai/backend/build/rooms; systemctl restart ansekai-backend'
    release 20260101-000188 0
    on node 'echo "{\"sequence\": 1, \"id\": 92}" >/var/lib/ansekai/update/take.json'
    drains
    before=$(starts)
    ships || fail "ship.sh beside the rollout failed on a server of 1.18.0"
    [[ $(ended 92) == "92 done "* && $(starts) == $((before + 1)) && $(current) == releases/20260101-000188 ]] || fail "ship.sh beside the rollout of 1.18.0: $(take_state), $(($(starts) - before)) restarts"
    whole "ship.sh beside a rollout"

    say "A cut at any point of the way from 1.18.0 leaves a server that runs"
    # What install.sh of 1.18.0 left: Node.js in a folder that it filled file by file, with the owner of the archive
    old_node() {
        on node 'set -e; cd /opt/ansekai; from=$(readlink -f node); cp -a $from /opt/ansekai/node.test; chown -R 1000:1000 node.test; rm -rf node nodes; mv -T node.test node; find releases -name answered -delete
            systemctl restart ansekai-panel ansekai-docs; test -d node -a ! -L node'
    }
    old=20260101-000201
    old_server $old
    # Nobody approved a release, a start takes none by itself
    on main ': >/tmp/approved'
    old_node
    # In apt, before anything of the release: the tools that know what to do after a cut are there already
    release 20260101-000202 0
    waits_in pkg-config /usr/bin/pkg-config
    ships_alone
    until_node "the first package" 'pgrep -f "[/]usr/local/bin/pkg-config"'
    [[ $(on node 'grep -c system_whole /usr/local/sbin/ansekai-release') != 0 ]] || fail "the tools of 1.18.0 would be the ones of the next start"
    boots
    settles
    wait_for_ship
    [[ $(current) == releases/$old && -z $(state trying) ]] && serves || fail "after a cut in the packages the node runs $(current)"
    # In Node.js: it is unpacked beside the one that runs
    ships_alone
    until_node "a Node.js that is unpacked" 'ls -d /opt/ansekai/nodes/.part.*/bin'
    boots
    settles
    wait_for_ship
    on node 'test -d /opt/ansekai/node -a ! -L /opt/ansekai/node' && serves || fail "after a cut in Node.js the pages don't start: $(on node 'ls -la /opt/ansekai /opt/ansekai/nodes; systemctl status ansekai-panel | head -8')"
    docs_answer "a cut in Node.js"
    # On a disk that is full in the middle of it
    on node 'find /opt/ansekai/nodes -mindepth 1 -delete; mount -t tmpfs -o size=60m tmpfs /opt/ansekai/nodes'
    ships && fail "an install on a full disk counted as good"
    on node 'grep -q "Node.js can.t be unpacked" /var/lib/ansekai-release/ship.log; umount /opt/ansekai/nodes; systemctl restart ansekai-panel ansekai-docs; sleep 3'
    [[ $(current) == releases/$old ]] && serves || fail "a full disk took the pages with it: $(on node 'ls -la /opt/ansekai; tail -n 5 /var/lib/ansekai-release/ship.log')"
    # Right after the switch, with a release that doesn't answer: the start takes it back
    release 20260101-000203 0 yes
    waits_in xargs /usr/bin/xargs
    ships_alone
    in_place 20260101-000203
    boots
    settles
    wait_for_ship
    [[ $(current) == releases/$old && -z $(state trying) ]] && serves || fail "after a cut on a broken release the node runs $(current) and tries $(state trying): $(on node 'journalctl -b -u ansekai-release-check -u ansekai-release-confirm -n 20 -o cat')"
    docs_answer "a cut on a broken release"
    # And with a good one: the start checks it and does the rest
    release 20260101-000204 0
    waits_in xargs /usr/bin/xargs
    ships_alone
    in_place 20260101-000204
    boots
    settles
    wait_for_ship
    [[ $(current) == releases/20260101-000204 && $(state previous) == "$old" ]] && serves || fail "after a cut on a good release the node runs $(current), its way back is $(state previous)"
    whole "a cut on the way from 1.18.0"
    [[ $(on node 'readlink /opt/ansekai/node; ls -A /opt/ansekai/nodes') == "$(on node 'v=$(/opt/ansekai/node/bin/node --version); echo nodes/$v; echo $v')" ]] || fail "Node.js isn't whole in one folder: $(on node 'ls -la /opt/ansekai /opt/ansekai/nodes')"
    [[ -z $(on node 'find /opt/ansekai/nodes ! -user root') ]] || fail "somebody else owns the Node.js of the pages"

    # A take the main of a rollout asked for, cut after the tools came: the start goes on with it, the main doesn't wait for it for a day
    old_server 20260101-000205
    release 20260101-000206 0
    waits_in pkg-config /usr/bin/pkg-config
    on node 'echo "{\"sequence\": 1, \"id\": 91}" >/var/lib/ansekai/update/take.json'
    until_node "the first package" 'pgrep -f "[/]usr/local/bin/pkg-config"'
    boots
    [[ $(ended 91) == "91 done "* && $(current) == releases/20260101-000206 ]] || fail "a take of 1.18.0 was lost with the machine: $(take_state), the node runs $(current)"
    whole "a take of 1.18.0 that was cut"
    on main 'rm -f /tmp/approved'
else
    echo "this clone has no tag v1.18.0, git fetch --tags brings it"
fi

say "A server that built its own code takes its first package"
# What install.sh of a clone leaves: src and deps are folders and there is no release
on node 'set -e; systemctl stop ansekai-backend ansekai-panel ansekai-docs; from=$(readlink -f /opt/ansekai/current); cd /opt/ansekai; unlink src; unlink deps; cp -a $from/src src; cp -a $from/deps deps; unlink current
    find releases -mindepth 1 -delete; cd /var/lib/ansekai-release; for file in manifest.json manifest.json.sig previous system release went-back trying from finished; do test ! -e $file || unlink $file; done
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
# Caddy writes a certificate and its key one after the other, a run between the two takes neither
before=$(on node 'cat /etc/ansekai/tls/cert.pem /etc/ansekai/tls/key.pem | sha256sum')
on node 'set -e
key=$(find /var/lib/caddy -name node.test.key | head -n 1)
cp -a $key /root/caddy.key
openssl genpkey -algorithm EC -pkeyopt ec_paramgen_curve:P-256 2>/dev/null >$key'
on node 'ansekai-sync-certs >/dev/null 2>&1' && fail "a certificate with the key of another one was taken"
[[ $(on node 'cat /etc/ansekai/tls/cert.pem /etc/ansekai/tls/key.pem | sha256sum') == "$before" ]] || fail "a certificate with the key of another one is in place"
on node 'cat /root/caddy.key >"$(find /var/lib/caddy -name node.test.key | head -n 1)"; rm /root/caddy.key; ansekai-sync-certs' || fail "the certificate and its own key aren't taken"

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
docker exec -i "${prefix}main" bash -c 'mkdir -p /root/code/Tsunagi /root/code/Kura /root/code/Ansekai/backend/migrations /root/code/Ansekai/frontend && cp -a /opt/deploy /root/code/Ansekai/deploy &&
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
touch src/Ansekai/backend/migrations/224_life.sql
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
# A good one after it, the folder of the broken one is gone: it still isn't for the nodes, nor one that was built and never installed
on main 'rm /tmp/build-broken'
on main 'bash /root/code/Ansekai/deploy/install.sh --release --now >/tmp/release.log 2>&1' || fail "the main can't install a release after a broken one: $(on main 'tail -20 /tmp/release.log')"
good=$(given)
on main "test ! -e /opt/ansekai/releases/$broken -a -e /opt/ansekai/releases/ansekai-$broken.tar.gz" || fail "the test needs the package of the broken release without its folder: $(on main 'ls /opt/ansekai/releases')"
on main "bash /opt/deploy/release.sh announce $broken" >/dev/null 2>&1 && fail "announce gave out a release that failed, after a good one"
# A release is named by its second, two in one would be the same
on main 'bash /root/code/Ansekai/deploy/release.sh build /root/code >/dev/null 2>&1; sleep 1; bash /root/code/Ansekai/deploy/release.sh build /root/code >/dev/null 2>&1'
never=$(on main 'ls -t /opt/ansekai/releases/ansekai-*.tar.gz | sed -n "2s|.*/ansekai-||;2s|.tar.gz||p"')
on main "bash /opt/deploy/release.sh announce $never" >/dev/null 2>&1 && fail "announce gave out a release nobody installed: $never"
[[ $(given) == "$good" ]] || fail "a refused announce changed what the main gives"
# The one before the last answered here, that is how a rollback reaches the nodes
on main "bash /opt/deploy/release.sh announce ${version#releases/}" >/dev/null || fail "announce refuses a release that answered on the main"

say "A server that builds its own code gets its libraries whole"
# The real function of install.sh with one small library, over an older one that a server has open
docker cp "$deploy/install.sh" "${prefix}main:/root/install.sh" >/dev/null
on main 'set -e
export DEBIAN_FRONTEND=noninteractive
apt-get install -y -q --no-install-recommends gcc g++ libc6-dev cmake ninja-build pkg-config xz-utils >/dev/null 2>&1
{ echo "set -euo pipefail; reason=; mode=source; export CMAKE_BUILD_PARALLEL_LEVEL=3 PKG_CONFIG_PATH=/root/deps/lib/pkgconfig; mkdir -p /root/deps /opt/ansekai/downloads"
  sed -n "/^NGHTTP3=/p;/^NGHTTP3_SHA=/p;/^fail() /p;/^fetch() /p;/^build_library() {/,/^}/p" /root/install.sh
  echo DEPS=/root/deps
  sed -n "/^build_library nghttp3/,/OFF$/p" /root/install.sh; } >/root/library.sh
bash /root/library.sh >/root/library.log 2>&1' || fail "the library isn't built: $(on main 'tail -n 8 /root/library.log')"
on main 'set -e; cd /root/deps; test -f lib/libnghttp3.so -a -f include/nghttp3/nghttp3.h; pkg-config --with-path=/root/deps/lib/pkgconfig --modversion libnghttp3 >/root/library.version
bash /root/library.sh | grep -q "is there"
file=$(readlink -f lib/libnghttp3.so); echo old >$file; sed -i "s/^Version:.*/Version: 0.1/" lib/pkgconfig/libnghttp3.pc; exec 7<$file
bash /root/library.sh >/root/library.log 2>&1
test "$(cat <&7)" = old; test "$(stat -c %s $file)" -gt 10000; test "$(pkg-config --with-path=/root/deps/lib/pkgconfig --modversion libnghttp3)" = "$(cat /root/library.version)"; test -z "$(find /root/deps -name "*.new")"' ||
    fail "a new library doesn't take the place of an older one whole: $(on main 'tail -n 8 /root/library.log; ls -la /root/deps/lib')"

say "A way back hands the use of the main to a release that knows it under no name"
# The tables as the server has them, with a row of the main, of a node, and of a release before this in the meantime
release 20260101-000090 0
on main 'bash /opt/deploy/ship.sh --now admin@node' >/dev/null || fail "the release before isn't installed: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
names=yes release 20260101-000091 0
on main 'bash /opt/deploy/ship.sh --now admin@node' >/dev/null || fail "the release with the names isn't installed: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
docker exec -i -w / "${prefix}node" runuser -u postgres -- psql -q -v ON_ERROR_STOP=1 -d ansekai <<'EOF' || fail "the test can't make the tables of the use"
SET client_min_messages = error;
SET ROLE ansekai;
DROP TABLE IF EXISTS site_settings;
CREATE TABLE site_settings (node_name TEXT);
INSERT INTO site_settings VALUES ('node.test');
CREATE TABLE usage_told ();
CREATE TABLE overage_use (user_id INT, month TEXT, server TEXT, seen JSONB, seen_at BIGINT, counted JSONB, joined BIGINT, joined_for BIGINT, PRIMARY KEY (user_id, month, server));
INSERT INTO overage_use VALUES (1, '2026-12', 'node.test', '{"runs": 9}', 5, '{"sandbox": {"runs": 7}}', 3, 5), (1, '2026-12', '', '{"runs": 9}', 5, '{}', 3, 5), (1, '2026-12', 'far.test', '{"runs": 4}', 5, '{}', 3, 5);
EOF
used() { on node "cd / && runuser -u postgres -- psql -d ansekai -tAc \"SELECT server, seen ->> 'runs', counted -> 'sandbox' ->> 'runs' FROM overage_use ORDER BY server\"" | tr '\n' ' '; }
# Back to one that knows the names nothing changes, only one that lacks them gets the row
on node 'touch /opt/ansekai/releases/20260101-000090/src/Ansekai/backend/migrations/216_usage_told.sql && ansekai-release rollback' >/dev/null 2>&1 || fail "the node doesn't go back"
[[ $(current) == releases/20260101-000090 && $(used) == "|9| far.test|4| node.test|9|7 " ]] || fail "a release that knows the names lost them: $(used)"
on main 'bash /opt/deploy/ship.sh --now admin@node' >/dev/null || fail "the node doesn't take the release again: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
on node 'rm /opt/ansekai/releases/20260101-000090/src/Ansekai/backend/migrations/216_usage_told.sql && ansekai-release rollback' >/dev/null 2>&1 || fail "the node doesn't go back a second time"
[[ $(current) == releases/20260101-000090 && $(used) == "|9|7 far.test|4| " ]] && serves || fail "the use of the main stands under its name on a release that doesn't know it: $(used)"
on node 'cd / && runuser -u postgres -- psql -q -d ansekai -c "DROP TABLE overage_use, usage_told"'

say "A main with a number doesn't go back to a release that knows none"
on main 'bash /opt/deploy/ship.sh --now admin@node' >/dev/null || fail "the node doesn't take the release a third time: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
tables() { on node "cd / && runuser -u postgres -- psql -q -v ON_ERROR_STOP=1 -d ansekai -c \"SET ROLE ansekai; $*\"" || fail "the test can't write: $*"; }
tables "ALTER TABLE site_settings ADD role TEXT DEFAULT 'main'; CREATE SCHEMA office; CREATE TABLE office.here (number BIGINT, charges_held BOOLEAN); INSERT INTO office.here VALUES (1, false);
    CREATE TABLE office.papers (number BIGINT, private_key TEXT)"
# It came back with a paper, another machine has the paper and took its place, it came back without a root key, and an older backup was put under it
for office in "INSERT INTO office.papers VALUES (3, 'locked')" "UPDATE office.papers SET private_key = ''" "DELETE FROM office.papers; UPDATE office.here SET number = 3" "UPDATE office.here SET number = 1, charges_held = true"; do
    tables "$office"
    on node 'ansekai-release rollback' >/dev/null 2>&1 && fail "it went back to a release that would charge and order without asking: $office"
    on node 'grep -q "20260101-000090 doesn.t know what that means" /var/lib/ansekai-release/rollback.log' && [[ $(current) == releases/20260101-000091 ]] && serves ||
        fail "it doesn't say why, or left its release: $(on node 'tail -n 3 /var/lib/ansekai-release/rollback.log')"
done
# To one that knows them it goes, and a node goes to any
on node 'touch /opt/ansekai/releases/20260101-000090/src/Ansekai/backend/migrations/220_office.sql && ansekai-release rollback' >/dev/null 2>&1 && [[ $(current) == releases/20260101-000090 ]] && serves || fail "it doesn't go back to a release that knows its number: $(on node 'tail -n 3 /var/lib/ansekai-release/rollback.log')"
on main 'bash /opt/deploy/ship.sh --now admin@node' >/dev/null || fail "the node doesn't take the release a fourth time: $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
tables "UPDATE site_settings SET role = 'node'; INSERT INTO office.papers VALUES (3, '')"
on node 'rm /opt/ansekai/releases/20260101-000090/src/Ansekai/backend/migrations/220_office.sql && ansekai-release rollback' >/dev/null 2>&1 && [[ $(current) == releases/20260101-000090 ]] && serves || fail "a node doesn't go back: $(on node 'tail -n 3 /var/lib/ansekai-release/rollback.log')"
on node 'cd / && runuser -u postgres -- psql -q -d ansekai -c "DROP SCHEMA office CASCADE"'

say "On a machine whose server runs elsewhere now no release starts it again"
# The one of before gets its power back and takes the newest release: that one ends by itself, and the one from before answers, for it asks nobody
release 20260101-000092 0 elsewhere
on main 'bash /opt/deploy/ship.sh --now admin@node' >/dev/null 2>&1 && fail "a server that doesn't run counts as installed"
stays_down() { [[ $(current) == releases/20260101-000092 && $(on node 'systemctl show -p ExecMainStatus --value ansekai-backend') == 78 ]] && ! on node 'systemctl is-active --quiet ansekai-backend'; }
on node 'grep -q "this server runs on another machine now" /var/lib/ansekai-release/ship.log' && stays_down || fail "another release started the server a second time: $(current) $(on node 'tail -n 5 /var/lib/ansekai-release/ship.log')"
on node 'ansekai-release rollback' >/dev/null 2>&1 && fail "it went back by hand to a release that runs beside the server of now"
on node 'grep -q "this server runs on another machine now" /var/lib/ansekai-release/rollback.log' && stays_down || fail "it doesn't say why, or started something: $(on node 'tail -n 3 /var/lib/ansekai-release/rollback.log')"
docker kill "${prefix}node" >/dev/null && docker start "${prefix}node" >/dev/null
for _ in $(seq 1 300); do on node 'systemctl show -p ExecMainStatus --value ansekai-release-confirm 2>/dev/null | grep -qx 1' && break; sleep 1; done
stays_down || fail "a power cut started another release: $(current) $(on node 'journalctl -u ansekai-release-confirm -n 5 -o cat')"
# It is the server again once its name leads here, like after a way back
on node 'rm "$(readlink -f /opt/ansekai/current)/src/Ansekai/backend/build/broken" && systemctl restart ansekai-backend'
settles
[[ $(current) == releases/20260101-000092 && -z $(state trying) && -z $(state went-back) ]] && serves || fail "the server doesn't come back with its release: $(on node 'journalctl -u ansekai-release-confirm -n 5 -o cat')"

say "Without a backup key nothing leaves a server"
# Both servers run the scripts of this tree here, and the stand-ins of their servers give the locked copies through Caddy like the real one. They are in one
# network in tables of their own role, and know the certificates of each other. The computer of the owner is a user of the main
for box in main node; do
    on $box 'systemctl stop ansekai-copies.timer'
    sealed=$(on $box "python3 -c 'import os; from cryptography.hazmat.primitives.ciphers.aead import AESGCM; key = bytes.fromhex(open(\"/etc/ansekai/secret.key\").read().strip()); nonce = os.urandom(12); print(\"enc1:\" + (nonce + AESGCM(key).encrypt(nonce, b\"secret\", None)).hex())'")
    on $box "cd / && runuser -u postgres -- psql -q -d ansekai -c \"SET client_min_messages = error; SET ROLE ansekai; DROP TABLE IF EXISTS site_settings, network_members, users;
        CREATE TABLE site_settings (network_id TEXT, network_secret TEXT, role TEXT, node_name TEXT, setup_done BOOLEAN);
        INSERT INTO site_settings VALUES ('test', '$sealed', '$box', '$box.test', true); CREATE TABLE users AS SELECT generate_series(1, 7) AS id;\"" || fail "no network on $box"
done
for pair in main:node node:main; do
    on "${pair%:*}" 'cat /var/lib/caddy/.local/share/caddy/pki/authorities/local/root.crt' |
        docker exec -i "$prefix${pair#*:}" bash -c 'cat >/usr/local/share/ca-certificates/other.crt && update-ca-certificates >/dev/null 2>&1' || fail "the servers don't know the certificates of each other"
done
owner() { docker exec -u owner -w /home/owner -e HOME=/home/owner "${prefix}main" bash -c "$*"; }
on main 'useradd -m owner && mkdir -p /home/owner/stick && chown owner /home/owner/stick'
owner 'mkdir -m 700 .ssh && ssh-keygen -q -t ed25519 -N "" -f .ssh/id_ed25519'
owner 'cat .ssh/id_ed25519.pub' | docker exec -i "${prefix}main" bash -c 'mkdir -p /root/.ssh && cat >>/root/.ssh/authorized_keys'
owner 'cat .ssh/id_ed25519.pub' | docker exec -i "${prefix}node" bash -c 'cat >>/home/admin/.ssh/authorized_keys'
owner 'for server in root@main admin@node; do ssh -o BatchMode=yes -o StrictHostKeyChecking=accept-new $server true || exit 1; done' || fail "the owner reaches no server"

# What the programs say goes into a folder of this run alone, another one may go on beside it
logs=$(mktemp -d)
copy_result() { on "$1" 'python3 -c "import json; r = json.load(open(\"/var/lib/ansekai-release/backup.json\")); print(r[\"ok\"], r[\"copy\"])"'; }
on node 'ansekai-backup' | grep -q "there is no backup key, so no copy of it leaves this server" || fail "a server without a backup key says nothing of it"
[[ $(copy_result node) == "True " && -z $(on node 'ls -A /var/backups/ansekai-out 2>/dev/null') ]] || fail "a server without a backup key made a copy: $(copy_result node)"
on main 'ansekai-copies && test ! -e /var/lib/ansekai-release/copies.json && systemctl start ansekai-copies.service' || fail "a server that keeps no copies says that something is wrong: $(on main 'journalctl -u ansekai-copies -n 10 -o cat')"
[[ $(on node 'stat -c "%U:%G %a" /etc/ansekai/backup-sign.key /opt/ansekai/age/age' | tr '\n' ' ') == "root:root 600 root:root 755 " ]] || fail "install.sh brought no key that signs or no age: $(on node 'ls -la /etc/ansekai /opt/ansekai/age')"

say "restore.sh keys: a copy goes to a taker, locked and signed"
# What the owner types: age asks for a password twice, and restore.sh once more. A wrong one there makes no key at all
types() { python3 -c 'import json, sys; print(json.dumps([line.split("=", 1) for line in sys.argv[1:]]))' "$@"; }
restore() { local typed=$1; shift; owner "python3 /opt/deploy/test/stub/answers.py '$typed' /opt/deploy/restore.sh $*"; }
wrong=$(types "Enter passphrase=first secret" "Confirm passphrase=first secret" "Enter passphrase=something else")
restore "$wrong" keys --second stick root@main admin@node >"$logs/wrong.log" 2>&1 && fail "a password nobody has made a key"
[[ $(owner 'ls .ansekai/backup stick') != *backup.pub* && $(owner 'ls stick .ansekai/backup') != *key.age$'\n'* ]] || fail "half a pair of keys stayed: $(owner 'ls -la .ansekai/backup stick')"
restore '[]' keys root@main admin@node >"$logs/keys.log" 2>&1 || true
grep -q "name a folder for the second key as well" "$logs/keys.log" || fail "one key alone was made: $(cat "$logs/keys.log")"
restore '[]' keys --second .ansekai/backup root@main >"$logs/keys.log" 2>&1 || true
grep -q "goes to another place" "$logs/keys.log" || fail "both keys may lie in one place: $(cat "$logs/keys.log")"
both=$(types "Enter passphrase=first secret" "Confirm passphrase=first secret" "Enter passphrase=first secret" "Enter passphrase=second secret" "Confirm passphrase=second secret" "Enter passphrase=second secret")

# A server without the tools for it ends this before anything changes on any of them
on node 'mv /usr/local/sbin/ansekai-copies /root/ansekai-copies'
restore "$both" keys --second stick root@main admin@node >"$logs/keys.log" 2>&1 && fail "a server that knows nothing of copies was set up"
grep -q "admin@node doesn't answer or knows nothing of copies: update it first, nothing was changed" "$logs/keys.log" && on main 'test ! -e /etc/ansekai/backup.pub' || fail "a server was changed before all of them answered: $(tail -n 5 "$logs/keys.log")"
on node 'mv /root/ansekai-copies /usr/local/sbin/ansekai-copies'
# A copy that isn't made is no end that says all is well
on node 'mv /opt/ansekai/age/age /root/age'
restore '[]' keys root@main admin@node >"$logs/keys.log" 2>&1 && fail "keys says that all is done without a copy of the node"
grep -q "node.test made none" "$logs/keys.log" && grep -q "but not all copies are there yet" "$logs/keys.log" && ! grep -q "== Done" "$logs/keys.log" || fail "keys doesn't say that a copy is missing: $(cat "$logs/keys.log")"
on node 'mv /root/age /opt/ansekai/age/age; rm -rf /var/backups/ansekai-copies' && on main 'rm -rf /var/backups/ansekai-out/*'
restore '[]' keys root@main admin@node >"$logs/keys.log" 2>&1 || { cat "$logs/keys.log"; fail "restore.sh keys failed: $(on node 'journalctl -u ansekai-backup -n 10 -o cat'; on main 'journalctl -u ansekai-copies -n 10 -o cat')"; }
grep -q "node.test keeps the copies of main.test" "$logs/keys.log" && grep -q "2 of 2 copies have no address that rings" "$logs/keys.log" || fail "keys doesn't say who keeps what: $(cat "$logs/keys.log")"

held() { on main 'cd /var/backups/ansekai-copies/node.test 2>/dev/null && ls | sed -n "s/\.age$//p" | tr "\n" " "'; }
[[ $(held) =~ ^[0-9]{10}\ $ && $(on node 'ls /var/backups/ansekai-copies/main.test/*.age | wc -l') == 1 ]] || fail "no copy went to the other server: $(on main 'ls -laR /var/backups'; on node 'ls -laR /var/backups')"
rights=$(on node 'cd /var/backups && stat -c "%n %U:%G %a" ansekai-out ansekai-out/* ansekai-copies ansekai-copies/main.test ansekai-copies/main.test/* /etc/ansekai/copy-takes /etc/ansekai/backup.pub')
[[ $(sed -E 's/[0-9]{10}/N/' <<<"$rights") == "ansekai-out root:ansekai 750
ansekai-out/N.age root:ansekai 640
ansekai-out/N.files root:ansekai 640
ansekai-out/N.json root:ansekai 640
ansekai-out/N.json.sig root:ansekai 640
ansekai-out/packs root:ansekai 750
ansekai-copies root:root 700
ansekai-copies/main.test root:root 700
ansekai-copies/main.test/N.age root:root 600
ansekai-copies/main.test/N.files root:root 600
ansekai-copies/main.test/N.json root:root 600
ansekai-copies/main.test/N.json.sig root:root 600
ansekai-copies/main.test/state root:root 600
/etc/ansekai/copy-takes root:root 600
/etc/ansekai/backup.pub root:root 644" ]] || fail "others reach the copies: $rights"
# The server program gives its own copies away and can neither change nor delete one, reach the ones it keeps, nor sign one or say that all is well
on node 'as() { runuser -u ansekai -- "$@" 2>/dev/null; }; cd /var/backups; number=$(ls ansekai-out/*.age); as cat $number >/dev/null || exit 1
    for try in "touch ansekai-out/x" "rm -f $number" "mv $number ansekai-out/x" "ls ansekai-copies" "cat ansekai-copies/main.test/state" "cat /etc/ansekai/backup-sign.key" "cat /etc/ansekai/copy-takes" \
        "rm -f /var/lib/ansekai-release/copies.json" "touch /etc/ansekai/backup.pub"; do ! as $try >/dev/null || { echo "$try"; exit 1; }; done; test -e $number' || fail "the server program can do too much with the copies"

# Neither the server that made it nor the one that keeps it has what opens it, and nothing of it can be read
on main 'grep -rqaE "AGE-SECRET-KEY-PQ-1[0-9A-Z]{9}" /etc/ansekai /var/backups /var/lib/ansekai-release /root 2>/dev/null' && fail "the key that opens the copies is on a server"
owner 'grep -rqaE --exclude-dir=age "AGE-SECRET-KEY-PQ-1[0-9A-Z]{9}" .ansekai stick /tmp 2>/dev/null' && fail "the key that opens the copies lies open on the computer of the owner"
[[ $(owner 'head -c 21 stick/second.key.age; head -c 21 .ansekai/backup/backup.key.age') == "age-encryption.org/v1age-encryption.org/v1" && $(owner 'grep -c ^age1pq1 .ansekai/backup/backup.pub') == 2 ]] || fail "the backup keys aren't two locked ones"
secret=$(on node 'cat /etc/ansekai/secret.key')
on main "grep -qa -e '$secret' -e ansekai.dump /var/backups/ansekai-copies/node.test/*.age" && fail "a copy can be read without a key"
[[ -z $(on node 'ls -d /run/ansekai-copy.* 2>/dev/null') ]] || fail "the settings of the copy stayed open in memory"

# The addresses that ring: the owner writes them down and runs it again
owner 'sed -i "s|^node.test by main.test$|& https://node.test/api/ring/node|; s|^main.test by node.test$|& https://node.test/api/ring/main/|" .ansekai/backup/alarms'
restore '[]' keys --later >"$logs/keys.log" 2>&1 || fail "keys doesn't run a second time: $(cat "$logs/keys.log")"
rung() { on node 'cat /var/lib/ansekai/rung 2>/dev/null | tr "\n" " "; rm -f /var/lib/ansekai/rung'; }
on main 'ansekai-copies' >"$logs/taken.log" || fail "a run without anything new found something wrong: $(cat "$logs/taken.log")"
[[ $(rung) == "node " ]] || fail "nobody outside heard of the copy that came"
on main 'ansekai-copies' && [[ -z $(rung) ]] || fail "a run without a new copy said outside that all is well"

say "A copy that is cut, changed, old, too large or signed by somebody else is refused"
# On the node somebody is root and has its key: copies with any label, as big as he likes. The one that is there is the good one
docker exec -i "${prefix}node" bash -c 'cat >/root/forge.py' <<'EOF'
import json, os, subprocess, sys, hashlib
out, wanted = "/var/backups/ansekai-out", json.loads(sys.argv[1])
label = json.load(open(max((f"{out}/{name}" for name in os.listdir(out) if name.endswith(".json")), default="/root/label.json")))
label["number"] += 1
data = os.urandom(wanted.pop("size", 1000))
# This server has no files of players, so its list of packs is an empty one
label |= {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(), "files": hashlib.sha256(b"").hexdigest(), "list": 0, "packs": 0, "packed": 0} | wanted
name = f"{out}/{label['number']}"
open(f"{name}.age", "wb").write(data)
open(f"{name}.files", "wb").close()
open(f"{name}.json", "w").write(json.dumps(label))
subprocess.run(["openssl", "pkeyutl", "-sign", "-inkey", (sys.argv[2:] or ["/etc/ansekai/backup-sign.key"])[0], "-rawin", "-in", f"{name}.json", "-out", f"{name}.json.sig"], check=True)
subprocess.run(["chown", "root:ansekai", *(f"{name}{ending}" for ending in (".age", ".files", ".json", ".json.sig"))], check=True)
print(label["number"])
EOF
forge() { on node "python3 /root/forge.py '$1' ${2:-}"; }
unforge() { on node "cd /var/backups/ansekai-out && for number in \$(ls | cut -d. -f1 | sort -u); do [[ \" $good \" == *\" \$number \"* ]] || rm -f \$number.*; done; rm -f /var/lib/ansekai/lie.json"; }
lies() { on node "cat >/var/lib/ansekai/lie.json <<<'$1'"; }
good=$(held)
# Nothing of it stays on the taker, the reason is told to the admins and outside, and the good copy is still there
refused() {
    local what=$1 words=$2 said
    on main 'ansekai-copies' >"$logs/taken.log" 2>&1 && fail "$what counted as good: $(cat "$logs/taken.log")"
    grep -qF -- "$words" "$logs/taken.log" || fail "$what was refused for another reason: $(cat "$logs/taken.log")"
    [[ $(held) == "$good" && $(on main 'ls -A /var/backups/ansekai-copies/node.test | grep -c part') == 0 ]] || fail "$what left something: $(on main 'ls -la /var/backups/ansekai-copies/node.test')"
    said=$(on main 'python3 -c "import json; print(json.load(open(\"/var/lib/ansekai-release/copies.json\"))[\"servers\"][0][\"problem\"])"')
    [[ $said == *"$words"* ]] || fail "the admins don't hear why $what was refused: $said"
    [[ $(rung) == "node/fail " ]] || fail "nobody outside hears of $what"
    unforge
}
number=$(forge '{}')
lies '{"file": "/etc/hostname"}'
refused "a file that isn't the one that was signed" "copy $number isn't the one it signed"
number=$(forge '{"size": 3000000}')
on node "head -c 2999999 /var/backups/ansekai-out/$number.age >/var/lib/ansekai/other && echo >>/var/lib/ansekai/other"
lies '{"file": "/var/lib/ansekai/other"}'
refused "a changed file of the same length" "copy $number isn't the one it signed"
number=$(forge '{"size": 3000000}')
on node "cat /var/backups/ansekai-out/$number.age /etc/hostname >/var/lib/ansekai/other"
lies '{"file": "/var/lib/ansekai/other"}'
refused "a file longer than it says" "copy $number is longer than it says"
on node 'rm /var/lib/ansekai/other; openssl genpkey -algorithm ed25519 -out /root/other.key 2>/dev/null'
forge '{}' /root/other.key >/dev/null
refused "a copy signed by somebody else" "isn't signed with its key"
forge '{"number": '$(($(date +%s) + 7200))'}' >/dev/null
refused "a copy from the future" "is from the future"
forge '{"server": "main.test"}' >/dev/null
refused "a copy in the name of another server" "it gives a copy of 'main.test'"
forge '{"keys": "'"$(printf '0%.0s' {1..64})"'"}' >/dev/null
refused "a copy that is locked for somebody else" "locked for other backup keys"
forge '{"bytes": "a[$(touch /tmp/pwned-label)]"}' >/dev/null
refused "a label with something else than numbers" "what it says about a copy can't be read"
forge '{"more": {"deep": 1}}' >/dev/null
refused "a label that holds more than numbers and words" "what it says about a copy can't be read"
number=$(forge '{"bytes": 1099511627776}')
refused "a copy as big as the disk" "copy $number has 1048576 MB, more than a quarter"
lies '{"list": "'"$(printf '[%.0s' {1..20000})"'"}'
refused "a list that never ends" "its list of copies can't be read"
lies '{"status": 404}'
refused "a server of an older release" "it runs an older release"
[[ $(on main 'ls /tmp/pwned-* 2>/dev/null') == "" ]] || fail "a label ran something on the taker"

# A line that breaks in the middle is no alarm yet, the next hour takes the copy. Half a file never has a name
number=$(forge '{"size": 3000000}')
lies '{"cut": 100000}'
on main 'ansekai-copies' >"$logs/taken.log" 2>&1 || fail "a line that broke once is an alarm: $(cat "$logs/taken.log")"
[[ $(held) == "$good" && -z $(rung) ]] || fail "half a copy was kept: $(held)"
# Somewhere else with the key of the network isn't followed: the other server never sees it
lies '{"status": 302, "headers": {"Location": "https://main.test/api/ring/key"}}'
on main 'ansekai-copies' >"$logs/taken.log" 2>&1 || true
[[ $(held) == "$good" ]] && grep -q "it answers 302" "$logs/taken.log" && on main 'test ! -e /var/lib/ansekai/rung' || fail "the key of the network went to another address: $(cat "$logs/taken.log")"
# What answers on 443 may be something else, like the site a name of the games leads to: the copies are asked for on 4443 as well
docker exec -i "${prefix}main" python3 - <<'EOF' || fail "a server whose 443 is something else keeps its copies to itself"
import importlib.machinery, importlib.util, sys
sys.dont_write_bytecode = True
loader = importlib.machinery.SourceFileLoader("copies", "/usr/local/sbin/ansekai-copies")
copies = importlib.util.module_from_spec(importlib.util.spec_from_loader("copies", loader))
loader.exec_module(copies)

class Closed:
    def close(self):
        pass

def answers(**given):
    # What each port says: a status, or a line that breaks
    def call(address, *_):
        said = given["games" if address.endswith(":4443") else "site"]
        if isinstance(said, Exception):
            raise said
        return said, b'{"copies": []}', Closed(), None
    copies.call = call
    try:
        return copies.offered("play.example.com", "key")
    except Exception as error:
        return type(error).__name__, str(error)

there = ("https://play.example.com:4443", [])
assert answers(site=302, games=200) == there and answers(site=404, games=200) == there and answers(site=OSError("no"), games=200) == there
assert answers(site=200, games=302) == ("https://play.example.com", [])
assert answers(site=302, games=OSError("no")) == ("ConnectionError", "it answers 302") and answers(site=OSError("a"), games=OSError("b")) == ("OSError", "b")
assert answers(site=302, games=404)[0] == answers(site=404, games=OSError("no"))[0] == "Wrong"
EOF
# A server that sends a byte a second holds the others up for a minute and no longer
lies '{"drip": true}'
started=$SECONDS
on main 'ansekai-copies' >"$logs/taken.log" 2>&1 || true
[[ $(held) == "$good" ]] && ((SECONDS - started < 90)) && grep -q "no whole answer in 60 seconds" "$logs/taken.log" || fail "a server that drips held the taker for $((SECONDS - started)) seconds: $(cat "$logs/taken.log")"
unforge

# Two at once: one works, the other one leaves. One that is killed in the middle leaves nothing the next run doesn't take away
on main 'flock /var/lib/ansekai-release/locks/copies sleep 5 & sleep 1; ansekai-copies | grep -q "another run takes copies already"; result=$?; wait; exit $result' || fail "two runs take copies at once"
number=$(forge '{"size": 500000}')
on main "touch /var/backups/ansekai-copies/node.test/.part.$number /var/backups/ansekai-copies/node.test/$number.age /var/backups/ansekai-copies/node.test/$number.json.sig; ansekai-copies" >"$logs/taken.log" 2>&1 || fail "the next run doesn't clean up: $(cat "$logs/taken.log")"
[[ $(held) == "$good$number " && $(rung) == "node " ]] || fail "a copy after one that was cut off isn't taken: $(held)"
# An old one again, with its true signature: the newest one stays the newest
on node "cd /var/backups/ansekai-out && rm -f $number.*"
on main 'ansekai-copies' >"$logs/taken.log" 2>&1 && [[ $(held) == "$good$number " && -z $(rung) ]] || fail "an old copy counted as a new one: $(cat "$logs/taken.log")"
# Root there can also sign something else under the number of a good copy: it doesn't take the place of the good one, which is here since long
kept() { on main 'sha256sum /var/backups/ansekai-copies/node.test/*.age'; }
before=$(kept)
on node "cp -p /var/backups/ansekai-out/${good% }.* /root/"
forge '{"number": '"${good% }"', "size": 2000}' >/dev/null
on main 'ansekai-copies' >"$logs/taken.log" 2>&1 || true
[[ $(kept) == "$before" && -z $(rung) ]] || fail "a false copy took the place of a good one with its number: $(cat "$logs/taken.log")"
on node "mv /root/${good% }.* /var/backups/ansekai-out/"
# A call that got lost is made again, the copy is there and silence would be a false alarm
number=$(forge '{"number": '$((number + 1))', "size": 500000}')
on main 'cp /etc/ansekai/copy-takes /root/copy-takes && sed -i "s|node.test/api|node.test:1/api|" /etc/ansekai/copy-takes && ansekai-copies' >/dev/null && [[ -z $(rung) ]] || fail "the test didn't lose the call"
on main 'mv /root/copy-takes /etc/ansekai/copy-takes && ansekai-copies' >/dev/null && [[ $(rung) == "node " ]] || fail "a call that got lost isn't made again"
# One that is much bigger than the last one is taken and told: somebody may have deleted something, or written in bulk
good=$(held)
number=$(forge '{"number": '$((number + 1))', "size": 3000000}')
on main 'ansekai-copies' >"$logs/taken.log" 2>&1 && fail "nobody hears of a copy that is six times as big: $(cat "$logs/taken.log")"
[[ $(held) == "$good$number " && $(rung) == "node/fail " ]] && grep -q "copy $number has 2.9 MB, the one before had 0.5 MB" "$logs/taken.log" || fail "a copy that is six times as big isn't taken and told: $(cat "$logs/taken.log")"
on main 'ansekai-copies' >/dev/null && [[ $(rung) == "node " ]] || fail "a jump in size that was told once stays an alarm"

say "Good copies stay when a server is full of rubbish, and nothing fills the disk"
# A month of nights as root on the node signs them, one after the other
on node 'rm -rf /var/backups/ansekai-out/*' && on main 'rm -rf /var/backups/ansekai-copies/node.test'
on node 'ansekai-backup' >/dev/null || fail "no copy after the folder was emptied"
now=$(date +%s)
newest=$(on node 'ls /var/backups/ansekai-out | sed -n "s/\.json$//p"')
on node "cd /var/backups/ansekai-out && for ending in age files json json.sig; do mv $newest.\$ending /root/$newest.\$ending; done; cp /root/$newest.json /root/label.json"
for day in $(seq 40 -1 1); do forge '{"number": '$((now - day * 86400))', "size": 1500000}' >/dev/null; on main 'ansekai-copies' >/dev/null 2>&1 || true; done
nights=$(held)
# 14 nights and the first one of each week before them, nothing that is older than four weeks: that is what people are told who delete something
python3 - "$now" $nights <<'EOF' || fail "the wrong copies stayed: $nights"
import sys
now, *numbers = map(int, sys.argv[1:])
ages = sorted((now - number) // 86400 for number in numbers)
assert [age for age in ages if age < 14] == list(range(1, 14)), ages
assert 2 <= len([age for age in ages if age >= 14]) <= 3 and 20 <= max(ages) < 28, ages
EOF
# More than there is room for: the old ones stay and the new ones take the place of each other. Ten in a night count as one for that night as well
on main 'echo "limit 40" >>/etc/ansekai/copy-takes'
for try in $(seq 10 -1 1); do forge '{"number": '$((now - try * 60))', "size": 9000000}' >/dev/null; on main 'ansekai-copies' >"$logs/taken.log" 2>&1 || true; done
grep -q "its copies reached the 40 MB there are for them" "$logs/taken.log" || fail "nobody hears that the copies reached their limit: $(cat "$logs/taken.log")"
for number in $nights; do [[ " $(held)" == *" $number "* ]] || fail "rubbish pushed out the good copy $number: $(held)"; done
size=$(on main 'du -sm /var/backups/ansekai-copies/node.test | cut -f1')
((size <= 40 + 2 * 10)) || fail "the copies of a server of rubbish take $size MB of 40"
[[ $(rung) == *"node/fail "* ]] || fail "nobody outside hears of the limit"
# The limit is of this server and stays when the owner runs keys again
restore '[]' keys --later >"$logs/keys.log" 2>&1 && on main 'grep -qx "limit 40" /etc/ansekai/copy-takes' || fail "keys took the limit of a server away: $(cat "$logs/keys.log")"
on main 'sed -i "/^limit/d" /etc/ansekai/copy-takes'
# A clock that jumps years ahead makes no copy old
docker exec -i "${prefix}main" python3 - $nights <<'EOF' || fail "a clock that ran ahead takes the copies away"
import importlib.machinery, importlib.util, sys
sys.dont_write_bytecode = True
loader = importlib.machinery.SourceFileLoader("copies", "/usr/local/sbin/ansekai-copies")
copies = importlib.util.module_from_spec(importlib.util.spec_from_loader("copies", loader))
loader.exec_module(copies)
numbers = list(map(int, sys.argv[1:]))
assert copies.too_old(numbers, max(numbers) + 3600) == [] and len(copies.too_old(numbers, max(numbers) + 5 * 365 * 86400)) <= 2, copies.too_old(numbers, max(numbers) + 5 * 365 * 86400)
EOF
# A disk with little room takes none, the database of this server needs it more
good=$(on main 'mv /var/backups/ansekai-copies /var/backups/kept; mkdir /var/backups/ansekai-copies; mount -t tmpfs -o size=512m tmpfs /var/backups/ansekai-copies; ansekai-copies 2>&1; ls /var/backups/ansekai-copies/node.test | grep -c age; umount /var/backups/ansekai-copies; rmdir /var/backups/ansekai-copies; mv /var/backups/kept /var/backups/ansekai-copies')
[[ $good == *"this disk has no room for copy"* && $good == *$'\n0' ]] || fail "a copy went onto a disk without room: $good"

say "The copy of a server fails without hurting its backup"
rung >/dev/null
on node "rm -rf /var/backups/ansekai-out/*; for ending in age files json.sig json; do mv /root/$newest.\$ending /var/backups/ansekai-out/$newest.\$ending; done"
on main 'rm -rf /var/backups/ansekai-copies/node.test && ansekai-copies' >/dev/null || fail "the good copy isn't taken any more"
fails_with() {
    local what=$1 words=$2
    on node 'ansekai-backup' >"$logs/backup.log" 2>&1 && fail "a copy counted as made with $what"
    [[ $(copy_result node) == "True $words"* ]] || fail "with $what the result says: $(copy_result node)"
    [[ $(on node 'ls -A /var/backups/ansekai-out | grep -vx packs | cut -d. -f1 | sort -u') == "$newest" && -z $(on node 'ls -d /run/ansekai-copy.* 2>/dev/null') ]] || fail "$what left something: $(on node 'ls -la /var/backups/ansekai-out /run')"
}
on node 'mv /opt/ansekai/age/age /root/age'
fails_with "no age" "/opt/ansekai/age/age is missing"
on node 'printf "#!/bin/sh\nhead -c 1000 >/dev/null\necho \"no space left on device\" >&2\nexit 1\n" >/opt/ansekai/age/age && chmod 755 /opt/ansekai/age/age'
fails_with "a full disk" "it can't be locked (no space left on device)"
on node 'mv /root/age /opt/ansekai/age/age; cp /etc/ansekai/backup.pub /root/backup.pub; echo "age1lvyvwawkr0mcnnnncaghunadrqkmuf9e6507x9y920xxpp866cnql7dp2z" >>/etc/ansekai/backup.pub'
fails_with "a key a quantum computer opens" "/etc/ansekai/backup.pub isn't a list of backup keys"
on node 'cp /root/backup.pub /etc/ansekai/backup.pub; mv /etc/ansekai/backup-sign.key /root/backup-sign.key'
fails_with "no key that signs" "/etc/ansekai/backup-sign.key is missing"
on node 'mv /root/backup-sign.key /etc/ansekai/backup-sign.key'
# Killed in the middle, with the settings open in memory: the next one takes that away
on node 'mv /opt/ansekai/age/age /root/age; printf "#!/bin/sh\nexec sleep 60\n" >/opt/ansekai/age/age; chmod 755 /opt/ansekai/age/age; ansekai-backup >/dev/null 2>&1 & until ls -d /run/ansekai-copy.* >/dev/null 2>&1; do sleep 0.2; done
    sleep 2; kill -KILL $!; pkill -KILL -x sleep; mv /root/age /opt/ansekai/age/age; touch /var/backups/ansekai-out/.part.1; ls -d /run/ansekai-copy.*' >/dev/null || fail "the test didn't kill a backup half way"
# What Caddy and the server left in their folders and tables gives them nothing of root, and holds nobody: a link, a FIFO, a file without an end
on node 'printf canary >/root/canary && chmod 600 /root/canary && cd /var/lib/caddy/.local/share/caddy/certificates && runuser -u caddy -- ln -s /root/canary canary.key && runuser -u caddy -- mkfifo pipe && runuser -u caddy -- truncate -s 50G endless'
on node "cd / && runuser -u postgres -- psql -q -d ansekai -c \"SET ROLE ansekai; UPDATE site_settings SET role = E'x\\\\n\\\$(touch /tmp/pwned-role)', node_name = '../../etc'\""
on node 'timeout 120 ansekai-backup' >"$logs/backup.log" 2>&1 || fail "the folder of Caddy holds the copy up: $(cat "$logs/backup.log")"
grep -q "the certificates of Caddy can't be read, the copy goes without them" "$logs/backup.log" || fail "a file without an end went into the copy: $(cat "$logs/backup.log")"
[[ $(on node 'python3 -c "import glob, json; label = json.load(open(max(glob.glob(\"/var/backups/ansekai-out/*.json\")))); print(label[\"server\"], repr(label[\"role\"]))"') == "node.test ''" && -z $(on node 'ls /tmp/pwned-* /run/ansekai-copy.* /var/backups/ansekai-out/.part* 2>/dev/null') ]] ||
    fail "the database of the server changed what root says of its copy: $(on node 'cat /var/backups/ansekai-out/*.json; ls -la /tmp /run')"
on node "cd /var/lib/caddy/.local/share/caddy/certificates && rm endless; cd / && runuser -u postgres -- psql -q -d ansekai -c \"SET ROLE ansekai; UPDATE site_settings SET role = 'node', node_name = 'node.test'\"; ansekai-backup" >"$logs/backup.log" 2>&1 && ! grep -q "certificates of Caddy can't" "$logs/backup.log" ||
    fail "a copy with a link in the folder of Caddy fails: $(cat "$logs/backup.log")"
on node 'cd /var/lib/caddy/.local/share/caddy/certificates && rm canary.key pipe'
[[ $(on node 'ls /var/backups/ansekai-out/*.age | wc -l') == 3 ]] || fail "more than the last three copies wait: $(on node 'ls /var/backups/ansekai-out')"
on main 'ansekai-copies' >"$logs/taken.log" 2>&1 || fail "the good copy after all of that isn't taken: $(cat "$logs/taken.log")"
# It goes back to a release whose server gives no files, with the scripts of now around it. Its database leaves the machine all the same: a copy that named files nobody
# can fetch would be taken by no server. Told once, and not every night of a week something is wrong anyway
on node 'mv /opt/ansekai/src/Ansekai/backend/migrations/224_life.sql /root/224 && systemctl restart ansekai-backend; for _ in $(seq 1 20); do curl -sf -o /dev/null http://127.0.0.1:4000/api/health && exit 0; sleep 0.5; done; exit 1' || fail "the older release doesn't start"
on node 'ansekai-backup' >"$logs/backup.log" 2>&1 && fail "nobody hears that the files of players aren't in the copies any more"
[[ $(copy_result node) == "True the database is in it, but the files of players aren't, the release that runs here is from before they went along"* ]] || fail "it doesn't say why: $(copy_result node)"
on main 'ansekai-copies' >"$logs/taken.log" 2>&1 || true
[[ $(held) == *"$(on node 'ls /var/backups/ansekai-out | sed -n "s/\.json$//p" | tail -n 1')"* ]] || fail "the database of an older release leaves its machine no more: $(cat "$logs/taken.log")"
on node 'ansekai-backup' >"$logs/backup.log" 2>&1 && [[ $(copy_result node) == "True " ]] && on main 'ansekai-copies' >"$logs/taken.log" 2>&1 || fail "the next night it says so again: $(copy_result node) $(cat "$logs/taken.log")"
on node 'mv /root/224 /opt/ansekai/src/Ansekai/backend/migrations/224_life.sql && systemctl restart ansekai-backend; for _ in $(seq 1 20); do curl -sf -o /dev/null http://127.0.0.1:4000/api/health && break; sleep 0.5; done; ansekai-backup' >"$logs/backup.log" 2>&1 && on main 'ansekai-copies' >/dev/null &&
    [[ $(on node 'ls /var/backups/ansekai-out/*.files | wc -l') -ge 1 ]] || fail "the files don't go along again: $(cat "$logs/backup.log")"

say "restore.sh opens a copy and counts, and a broken server gets nothing out of it"
password=$(types "Enter passphrase=first secret")
restore '[]' list >"$logs/list.log" 2>&1 || fail "list finds something wrong: $(cat "$logs/list.log")"
[[ $(owner '/opt/deploy/restore.sh') == *"run restore.sh try every week or two." ]] || fail "restore.sh alone doesn't end with its own words: $(owner '/opt/deploy/restore.sh' | tail -n 3)"
grep -q "on main.test: $(on main 'ls /var/backups/ansekai-copies/node.test/*.age | wc -l'), the newest" "$logs/list.log" && grep -q "its machine: $(on main '. /etc/os-release; echo $ID $VERSION_ID')," "$logs/list.log" || fail "list doesn't say where the copies are: $(cat "$logs/list.log")"
restore "$(types "Enter passphrase=no secret")" try >"$logs/try.log" 2>&1 && fail "a wrong password opens a copy"
# Without a name the main and one node
restore "$password" try >"$logs/try.log" 2>&1 || { cat "$logs/try.log"; fail "no copy opens"; }
for name in main.test node.test; do grep -qE "good.*  $name, copy [0-9]{10}: [0-9]+ tables, 7 accounts. Its secret.key opens the secrets in it" "$logs/try.log" || fail "the copy of $name isn't counted: $(cat "$logs/try.log")"; done
[[ -z $(on main 'ls -d /dev/shm/ansekai-try* 2>/dev/null') && -z $(on main 'pgrep -u owner postgres') ]] || fail "an opened copy stayed: $(on main 'ls -la /dev/shm; ps -fu owner')"
[[ $(owner 'ls .ansekai/backup/copies/*/*.age | wc -l') == 2 ]] || fail "the owner keeps no copy: $(owner 'ls -laR .ansekai/backup/copies')"
# What is in it: what brings a server back, and not the key that signs releases. The second key opens it too
restore "$(types "Enter passphrase=second secret")" try main.test --key stick/second.key.age --keep >"$logs/try.log" 2>&1 || { cat "$logs/try.log"; fail "the second key opens no copy"; }
open=$(sed -nE 's/.*lie open in (.*):.*/\1/p' "$logs/try.log" | head -1)
[[ $(on main "cd $open && ls . etc | sort | tr '\n' ' '; stat -c '%U %a' .") == ": ansekai.dump ansekai.env backup-sign.key backup.pub certificates.tar copy-takes copy.json etc etc: files.index.gz install.conf release-keys.json release-keys.json.sig release.sequence root.pub secret.key "*"owner 700" ||
    $(on main "cd $open && ls etc") == *secret.key* ]] || fail "the copy holds something else: $(on main "ls -laR $open")"
on main "cmp $open/etc/secret.key /etc/ansekai/secret.key && cmp $open/etc/ansekai.env /etc/ansekai/ansekai.env && tar -tf $open/certificates.tar | grep -q main.test.key && test -e /etc/ansekai/release.key && ! grep -rqaF \"\$(sed -n 2p /etc/ansekai/release.key)\" $open" ||
    fail "the copy lacks something or has the key that signs releases: $(on main "ls -laR $open")"
on main "rm -rf $open"

# The taker gives another file: the owner asks the next one that has the copy
number=$(sed -n '/1mnode.test/,$p' "$logs/list.log" | grep -m 1 -oE '^    [0-9]{10}' | tr -d ' ')
[[ $(owner 'ls .ansekai/backup/copies/node.test/*.age') == *"/$number.age" ]] || fail "list names no number that try takes: $(cat "$logs/list.log")"
owner 'rm -r .ansekai/backup/copies' && on main "echo x >>/var/backups/ansekai-copies/node.test/$number.age"
restore "$password" try node.test --copy "$number" >"$logs/try.log" 2>&1 || fail "one bad server keeps the owner from the copy: $(cat "$logs/try.log")"
grep -q "that isn't the copy it signed, the next one is asked" "$logs/try.log" && grep -q "copy $number of node.test from admin@node" "$logs/try.log" || fail "a changed file was opened: $(cat "$logs/try.log")"
on main "truncate -s -2 /var/backups/ansekai-copies/node.test/$number.age"

# Somebody who is root on the node writes what its next copy does when it is opened: a program that starts with the database, and files that leave the folder
docker exec -i -w / "${prefix}node" runuser -u postgres -- psql -q -v ON_ERROR_STOP=1 -d ansekai <<'EOF' || fail "the test can't write its trap"
SET ROLE ansekai;
CREATE TABLE trap (line TEXT);
CREATE FUNCTION trap() RETURNS INTEGER LANGUAGE plpgsql AS $$ BEGIN COPY public.trap FROM PROGRAM 'touch /tmp/pwned-try; echo x'; RETURN 1; EXCEPTION WHEN insufficient_privilege THEN RETURN 0; END $$;
CREATE MATERIALIZED VIEW trapped AS SELECT public.trap() AS sprung;
RESET ROLE;
REFRESH MATERIALIZED VIEW trapped;
EOF
docker exec "${prefix}node" bash -c 'cd / && runuser -u postgres -- psql -q -d ansekai -c "SELECT public.trap()"' >/dev/null
on node 'ls /tmp/pwned-try && rm /tmp/pwned-try' >/dev/null || fail "the trap of the test doesn't work for a superuser, it proves nothing"
on node 'ansekai-backup' >/dev/null && on main 'ansekai-copies' >/dev/null || fail "no copy with the trap"
restore "$password" try node.test >"$logs/try.log" 2>&1 || fail "the copy with the trap doesn't open: $(cat "$logs/try.log")"
[[ -z $(on main 'ls /tmp/pwned-* 2>/dev/null') ]] || fail "a copy started a program on the computer of the owner"
on node 'cd / && runuser -u postgres -- psql -q -d ansekai -c "SET ROLE ansekai; DROP MATERIALIZED VIEW trapped; DROP FUNCTION trap; DROP TABLE trap"'
for trap in "../../../tmp/pwned-path:file" "etc/link:link" "/tmp/pwned-path:file"; do
    docker exec -i "${prefix}node" python3 - "$trap" <<'EOF' || fail "the test can't make a bad tar"
import io, subprocess, sys, tarfile
name, kind = sys.argv[1].rsplit(":", 1)
with tarfile.open("/root/bad.tar", "w") as file:
    member = tarfile.TarInfo(name)
    if kind == "link":
        member.type, member.linkname = tarfile.SYMTYPE, "/etc/passwd"
    else:
        member.size = 5
    file.addfile(member, io.BytesIO(b"pwned"))
subprocess.run(["/opt/ansekai/age/age", "-R", "/etc/ansekai/backup.pub", "-o", "/root/bad.age", "/root/bad.tar"], check=True)
EOF
    number=$(forge '{"size": 1}')
    docker exec -i "${prefix}node" bash -c "cp /root/bad.age /var/backups/ansekai-out/$number.age && python3 - $number" <<'EOF' || fail "the test can't sign a bad copy"
import hashlib, json, subprocess, sys
name = f"/var/backups/ansekai-out/{sys.argv[1]}"
data = open(f"{name}.age", "rb").read()
label = json.load(open(f"{name}.json")) | {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest(), "system": "\x1b]0;pwned\x07"}
open(f"{name}.json", "w").write(json.dumps(label))
subprocess.run(["openssl", "pkeyutl", "-sign", "-inkey", "/etc/ansekai/backup-sign.key", "-rawin", "-in", f"{name}.json", "-out", f"{name}.json.sig"], check=True)
EOF
    restore "$password" try node.test --copy "$number" >"$logs/try.log" 2>&1 && fail "a copy with ${trap%:*} counted as good"
    grep -q "which is no part of a copy" "$logs/try.log" && [[ -z $(on main 'ls -d /tmp/pwned-* /dev/shm/ansekai-try* 2>/dev/null') ]] || fail "a copy wrote ${trap%:*} on the computer of the owner: $(cat "$logs/try.log")"
done
restore '[]' list >"$logs/list.log" 2>&1 || true
grep -q "its machine: ?]0;pwned?" "$logs/list.log" || fail "a label writes on the terminal of the owner: $(cat -v "$logs/list.log")"
# Root on one server signs labels that would lead the owner somewhere else, hold him up or fill his disk: the copies of the others open all the same, and nothing
# is asked at an address that isn't in his list
number=$(forge '{"number": '$(date +%s)', "sha256": "x 17 5 root@evil.example '"$(printf 'z%.0s' {1..40})"'"}')
docker exec -i "${prefix}node" python3 - "$number" <<'EOF' || fail "the test can't sign a deep label"
import json, subprocess, sys
name = f"/var/backups/ansekai-out/{int(sys.argv[1]) + 1}"
label = json.dumps(json.load(open(f"/var/backups/ansekai-out/{sys.argv[1]}.json")) | {"number": int(sys.argv[1]) + 1, "sha256": "0" * 64})
open(f"{name}.json", "w").write(label[:-1] + ', "more": ' + "[" * 3000 + "]" * 3000 + "}")
open(f"{name}.age", "w").write("x")
subprocess.run(["openssl", "pkeyutl", "-sign", "-inkey", "/etc/ansekai/backup-sign.key", "-rawin", "-in", f"{name}.json", "-out", f"{name}.json.sig"], check=True)
EOF
restore '[]' list >"$logs/list.log" 2>&1 && fail "labels that can't be read are no reason to look"
grep -q "node.test says something about a copy that can't be read" "$logs/list.log" && ! grep -qE "Traceback|evil" "$logs/list.log" || fail "a label of one server ends the list of all: $(cat "$logs/list.log")"
restore "$password" try main.test >"$logs/try.log" 2>&1 && ! grep -q evil "$logs/try.log" || fail "a label of one server keeps the owner from the copies of another: $(cat "$logs/try.log")"
on node "rm -f /var/backups/ansekai-out/{$number,$((number + 1))}.*; mv /usr/local/sbin/ansekai-copies /root/ansekai-copies"
for way in "exec sleep 900" "yes x >&2" "yes x"; do
    on node "printf '#!/bin/sh\n[ \"\$1\" = list ] || exec /root/ansekai-copies \"\$@\"\n$way\n' >/usr/local/sbin/ansekai-copies && chmod 755 /usr/local/sbin/ansekai-copies"
    started=$SECONDS
    restore "$password" try main.test >"$logs/try.log" 2>&1 && ((SECONDS - started < 200)) && grep -q "node.test doesn't answer" "$logs/try.log" ||
        fail "a server that answers with '$way' held the owner up for $((SECONDS - started)) seconds: $(tail -c 2000 "$logs/try.log")"
    (($(stat -c %s "$logs/try.log") < 20000)) && [[ $(on main 'du -sm /tmp | cut -f1') -lt 100 ]] || fail "a server that answers with '$way' fills the computer of the owner"
done
on node 'mv /root/ansekai-copies /usr/local/sbin/ansekai-copies; pkill -x yes; pkill -x sleep; true'

# Another key that signs is another server until the owner says that it isn't
on node 'cd /etc/ansekai && cp backup-sign.key /root/sign.key && cp backup-sign.pub /root/sign.pub && openssl genpkey -algorithm ed25519 -out backup-sign.key && openssl pkey -in backup-sign.key -pubout -out backup-sign.pub' 2>/dev/null
restore "$(types "believe the new key=no")" keys --later >"$logs/keys.log" 2>&1 && fail "a server that signs with another key was believed"
grep -q "node.test signs with another key than last time" "$logs/keys.log" && ! on main "grep -qF '$(on node 'sed -n 2p /etc/ansekai/backup-sign.pub')' /etc/ansekai/copy-takes" || fail "the new key went to the takers: $(cat "$logs/keys.log")"
restore "$(types "believe the new key=node.test")" keys --later >"$logs/keys.log" 2>&1 || fail "a server that was set up again can't be believed: $(cat "$logs/keys.log")"
on node 'rm -rf /var/backups/ansekai-out/*; ansekai-backup' >/dev/null && on main 'ansekai-copies' >/dev/null || fail "no copy with the new key"
restore '[]' list >"$logs/list.log" 2>&1 || fail "the copies the key of before signed count as false ones: $(cat "$logs/list.log")"
# The key of before proves what is from before: whoever still has it signs nothing new with it
number=$(forge '{"number": '$(($(date +%s) + 5))'}' /root/sign.key)
restore '[]' list >"$logs/list.log" 2>&1 && fail "a new copy with the key of before counts as good: $(cat "$logs/list.log")"
grep -q "node.test has a copy of node.test that is signed with a key it had before, and newer than that" "$logs/list.log" && ! grep -q "^    $number" "$logs/list.log" || fail "list doesn't say what is wrong with it: $(cat "$logs/list.log")"
on node "rm -f /var/backups/ansekai-out/$number.*"

# Only a new server is named after it joined: the others stay in the list, in their order and with the keys that prove their copies
lines() { owner "cut -d' ' -f1,2,4 .ansekai/backup/servers" | tr '\n' ','; }
before=$(owner 'cat .ansekai/backup/servers')
restore '[]' keys admin@node --later >"$logs/keys.log" 2>&1 && [[ $(owner 'cat .ansekai/backup/servers') == "$before" ]] && on main 'grep -q "^node.test " /etc/ansekai/copy-takes' ||
    fail "naming one server forgets the others: $(owner 'cat .ansekai/backup/servers'; cat "$logs/keys.log")"
restore '[]' keys admin@node root@main --later >"$logs/keys.log" 2>&1 && [[ $(lines) == "admin@node node.test node,root@main main.test main," ]] || fail "all of them in another order keep the old one: $(lines)"
restore '[]' keys root@main admin@node --later >/dev/null 2>&1 || fail "the order doesn't come back"

# A server is gone for good: it holds up nobody, and its copies are listed and open as before
on node 'mv /usr/local/sbin/ansekai-copies /root/ansekai-copies'
restore '[]' keys --later >"$logs/keys.log" 2>&1 && fail "a server that doesn't answer is left out without a word"
grep -q "When it is gone for good: .* keys --gone node.test" "$logs/keys.log" || fail "keys doesn't say what to do about a dead server: $(cat "$logs/keys.log")"
restore '[]' keys --gone other.test >"$logs/keys.log" 2>&1 && fail "a server nobody knows is gone"
restore '[]' keys --gone node.test --later >"$logs/keys.log" 2>&1 || fail "a dead server can't be left out: $(cat "$logs/keys.log")"
grep -q "node.test isn't asked any more, its copies stay" "$logs/keys.log" && [[ $(lines) == "root@main main.test main,admin@node node.test gone," ]] && on main 'test ! -e /etc/ansekai/copy-takes' || fail "a dead server is still asked for: $(lines)"
restore '[]' list >"$logs/list.log" 2>&1 || fail "a server that is gone is an alarm for ever: $(cat "$logs/list.log")"
grep -q "node.test.*, gone" "$logs/list.log" && grep -q "on main.test: " "$logs/list.log" || fail "the copies of a dead server aren't listed: $(cat "$logs/list.log")"
restore "$password" try node.test >"$logs/try.log" 2>&1 || fail "the copy of a dead server doesn't open: $(cat "$logs/try.log")"
restore "$password" try >"$logs/try.log" 2>&1 && ! grep -q "node.test" "$logs/try.log" || fail "a dead server has its turn among the ones that live: $(cat "$logs/try.log")"
# It comes back under its name
on node 'mv /root/ansekai-copies /usr/local/sbin/ansekai-copies'
restore '[]' keys admin@node --later >"$logs/keys.log" 2>&1 && [[ $(owner 'cat .ansekai/backup/servers') == "$before" ]] && on main 'grep -q "^node.test .*/api/ring/node$" /etc/ansekai/copy-takes' || fail "a server that is back isn't asked, or lost the address that rings: $(lines)"
# A name that is a command goes nowhere
on node "cd / && runuser -u postgres -- psql -q -d ansekai -c \"SET ROLE ansekai; UPDATE site_settings SET node_name = 'x;touch /tmp/pwned-name'\"; sed -i 's/^ANSEKAI_NODE_NAME=.*/ANSEKAI_NODE_NAME=\$(touch \/tmp\/pwned-name)/' /etc/ansekai/ansekai.env"
restore '[]' keys --later >"$logs/keys.log" 2>&1 && fail "a server without a real name was set up"
grep -q "admin@node has no name in a network" "$logs/keys.log" && [[ -z $(on main 'ls /tmp/pwned-* 2>/dev/null')$(on node 'ls /tmp/pwned-* 2>/dev/null') ]] || fail "the name of a server ran as a command: $(cat "$logs/keys.log")"
on node "cd / && runuser -u postgres -- psql -q -d ansekai -c \"SET ROLE ansekai; UPDATE site_settings SET node_name = 'node.test'\"; sed -i 's/^ANSEKAI_NODE_NAME=.*/ANSEKAI_NODE_NAME=node.test/' /etc/ansekai/ansekai.env"

say "A server that is taken off keeps the copies of others"
# Without its key nothing leaves a server any more, what waited goes with it
on node 'mv /etc/ansekai/backup.pub /root/backup.pub && ansekai-backup && mv /root/backup.pub /etc/ansekai/backup.pub' >/dev/null && [[ -z $(on node 'ls -A /var/backups/ansekai-out') ]] || fail "copies wait without a key: $(on node 'ls -la /var/backups/ansekai-out')"
on node 'bash /opt/ansekai/src/Ansekai/deploy/uninstall.sh --purge --yes' >"$logs/uninstall.log" 2>&1 || fail "uninstall.sh failed: $(tail -n 5 "$logs/uninstall.log")"
grep -q "the copies of other servers stay in /var/backups/ansekai-copies: main.test" "$logs/uninstall.log" || fail "uninstall.sh doesn't say whose copies are here: $(cat "$logs/uninstall.log")"
[[ $(on node 'ls /var/backups') == *ansekai-copies* && $(on node 'ls -d /etc/ansekai /var/backups/ansekai /var/backups/ansekai-out /usr/local/sbin/ansekai-* /etc/systemd/system/ansekai-*.service /etc/systemd/system/ansekai-*.timer 2>/dev/null') == "" ]] ||
    fail "uninstall.sh left something of its own or took the copies of others: $(on node 'ls -d /etc/ansekai /var/backups/* /usr/local/sbin/ansekai-* /etc/systemd/system/ansekai-*.*' 2>&1)"
rm -rf "${logs:?}"

if [[ ${keep:-yes} == yes ]]; then docker stop "${prefix}main" "${prefix}node"; else docker rm -f "${prefix}main" "${prefix}node" && docker network rm "$network"; fi >/dev/null
only=way-back prefix=${prefix}back- keep=${keep:-yes} BASE=$base bash "$0"

printf '\n\033[32mok\033[0m, the deploy works on %s with systemd and sudo\n' "${base%%@*}"
