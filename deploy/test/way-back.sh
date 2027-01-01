# Bringing servers back and moving them, on machines of its own: run.sh reads this with only=way-back, and at the end of a whole run. The owner has a computer here
# that is none of the servers, and each new machine is as empty as one a provider gives away. Every step says how long it took

owner=${prefix}owner
owner() { docker exec -u owner -w /home/owner -e HOME=/home/owner "$owner" bash -c "$*"; }
types() { python3 -c 'import json, sys; print(json.dumps([line.split("=", 1) for line in sys.argv[1:]]))' "$@"; }
restore() { local typed=$1; shift; owner "python3 /opt/deploy/test/stub/answers.py '$typed' /opt/deploy/restore.sh $*"; }
logs=$(mktemp -d)
waited=0
took() { printf '\033[32m%d:%02d\033[0m  %s\n' "$(((SECONDS - waited) / 60))" "$(((SECONDS - waited) % 60))" "$*" | tee -a "$logs/times"; }
begins() { waited=$SECONDS; }

# A machine as a provider gives it: nobody was on it, the owner reaches it as admin with sudo. The name in DNS comes later
machine() {
    local box=$1
    docker run -d --name "$prefix$box" --hostname "$box" --network "$network" --network-alias "$box" --privileged --cgroupns=private --tmpfs /run --tmpfs /run/lock --shm-size 256m "$image" >/dev/null
    for _ in $(seq 1 30); do on "$box" 'systemctl is-system-running 2>/dev/null | grep -qE "running|degraded"' && break; sleep 1; done
    owner 'cat .ssh/id_ed25519.pub' | docker exec -i "$prefix$box" bash -c 'mkdir -p /home/admin/.ssh /root/.ssh && tee /home/admin/.ssh/authorized_keys >/root/.ssh/authorized_keys && chown -R admin:admin /home/admin/.ssh && chmod 700 /home/admin/.ssh'
    owner "ssh -o BatchMode=yes -o StrictHostKeyChecking=accept-new admin@$box true" || fail "the owner doesn't reach $box"
    # Nobody outside signed the certificates of the test, a new machine believes the ones the owner does
    docker exec "$owner" tar -c -C /usr/local/share/ca-certificates . | docker exec -i "$prefix$box" bash -c 'tar -x -C /usr/local/share/ca-certificates && update-ca-certificates >/dev/null 2>&1'
    [[ ! -f $logs/names ]] || docker exec -i "$prefix$box" bash -c 'cat >>/etc/hosts' <"$logs/names"
}
gone() { docker rm -f "$prefix$1" >/dev/null; }

# What the owner does at Cloudflare: the name leads to this machine from now on, for everybody. A container that starts again forgets what stands in its hosts
leads_to() {
    local names=$1 to=$2 name address box
    address=$(docker inspect -f '{{range .NetworkSettings.Networks}}{{.IPAddress}}{{end}}' "$prefix$to")
    for name in $names; do
        sed -i "/ $name /d" "$logs/names" 2>/dev/null || true
        echo "$address $name # of the test" >>"$logs/names"
    done
    for box in $(docker ps --filter "name=^$prefix" --format '{{.Names}}'); do docker exec -i "$box" bash -c 'known=$(grep -v "# of the test" /etc/hosts); { echo "$known"; cat; } >/etc/hosts' <"$logs/names"; done
}
# While something else runs: once it waits for the name, the owner turns it
# and the others hear the server there a moment later
turns() {
    (for _ in $(seq 1 1800); do
        grep -q "Change these at the provider" "$1" 2>/dev/null && { leads_to "$2" "$3"; for box in ${4:-main}; do hears "$box" "${2%% *}" alive; done; break; }
        sleep 1
    done) &
}
hears() { on "$1" "cd / && runuser -u postgres -- psql -q -d ansekai -c \"UPDATE network_members SET status = '$3', last_seen = now() WHERE name = '$2'\""; }

# The tables of a server that has something to lose, and files of players in its store. Written by hand, the stand-in has no tables of its own
fills() {
    local box=$1 role=$2 name=$3 sealed
    sealed=$(on "$box" "python3 -c 'import os; from cryptography.hazmat.primitives.ciphers.aead import AESGCM; key = bytes.fromhex(open(\"/etc/ansekai/secret.key\").read().strip()); nonce = os.urandom(12); print(\"enc1:\" + (nonce + AESGCM(key).encrypt(nonce, b\"secret\", None)).hex())'")
    on "$box" "cd / && runuser -u postgres -- psql -q -d ansekai -c \"SET client_min_messages = error; SET ROLE ansekai; DROP TABLE IF EXISTS site_settings, network_members, network_removed, users;
        CREATE TABLE site_settings (network_id TEXT, network_secret TEXT, role TEXT, node_name TEXT, setup_done BOOLEAN, life BIGINT NOT NULL DEFAULT 0);
        INSERT INTO site_settings VALUES ('0123456789ab', '$sealed', '$role', '$name', true);
        CREATE TABLE network_members (name TEXT PRIMARY KEY, role TEXT, status TEXT, last_seen TIMESTAMPTZ DEFAULT now());
        INSERT INTO network_members VALUES ('main.test', 'main', 'alive'), ('node.test', 'node', 'alive');
        CREATE TABLE network_removed (name TEXT PRIMARY KEY);
        CREATE TABLE users AS SELECT generate_series(1, 7) AS id;
        CREATE SCHEMA IF NOT EXISTS office; DROP TABLE IF EXISTS office.here; CREATE TABLE office.here (came_back BIGINT, copy_at BIGINT); INSERT INTO office.here VALUES (NULL, NULL);\"" || fail "$box has no tables"
}
saves() {
    docker exec -i "$prefix$1" runuser -u ansekai -- python3 - "$2" <<'PY'
import json, os, sys, urllib.parse
for index in range(int(sys.argv[1])):
    name = urllib.parse.quote(json.dumps(["files", f"game/{index}/{os.urandom(4).hex()}", "text/plain"]), safe="")
    open(f"/var/lib/ansekai/storage/{name}", "wb").write(os.urandom(200_000 + index) if index % 5 else b"words of player %d" % index)
PY
}
# Everything a player could lose, as one line for each machine to compare
has() { on "$1" 'cd /var/lib/ansekai/storage && find . -type f -name "%5B*" -exec sha256sum {} + | sort | sha256sum; cd / && runuser -u postgres -- psql -tA -d ansekai -c "SELECT count(*), max(id) FROM users"'; }
asks() { on "$1" "cd / && runuser -u postgres -- psql -tA -d ansekai -c \"$2\""; }
# The owner presses Ctrl+C, or his computer goes: nothing of restore.sh runs any more
pulls_the_plug() { docker exec "$owner" pkill -KILL -u owner -f "restore.sh|answers.py" || true; }
until_it_says() { local try; for try in $(seq 1 900); do ! grep -q "$2" "$1" 2>/dev/null || return 0; sleep 1; done; cat "$1"; fail "it never says: $2"; }
runs() { on "$1" 'systemctl is-active --quiet ansekai-backend && curl -sf -m 5 -o /dev/null http://127.0.0.1:4000/api/health'; }
life() { on "$1" 'cd / && runuser -u postgres -- psql -tA -d ansekai -c "SELECT life FROM site_settings"'; }
trusts() { on "$1" 'cat /var/lib/caddy/.local/share/caddy/pki/authorities/local/root.crt' | docker exec -i "$prefix$2" bash -c "cat >/usr/local/share/ca-certificates/$1.crt && update-ca-certificates >/dev/null 2>&1"; }

say "A main, a node and the computer of the owner"
docker rm -f "$owner" "${prefix}spare" "${prefix}other" "${prefix}third" >/dev/null 2>&1 || true
docker run -d --init --name "$owner" --hostname owner --network "$network" --shm-size 1g --tmpfs /run "$image" sleep infinity >/dev/null
docker exec "$owner" bash -c 'useradd -m owner && mkdir -p /home/owner/stick && chown owner /home/owner/stick'
# What opens a copy to try it, like on the computer of a developer
docker exec "$owner" bash -c 'printf "#!/bin/sh\nexit 101\n" >/usr/sbin/policy-rc.d && chmod 755 /usr/sbin/policy-rc.d && apt-get update -q && apt-get install -y -q postgresql python3-cryptography' >/dev/null 2>&1 || fail "the computer of the owner gets no PostgreSQL"
docker cp "$deploy" "$owner:/opt/deploy"
# A server without rooms waits minutes for somebody who looks on
docker exec "$owner" sed -i 's/^PATIENCE=300 /PATIENCE=20 /' /opt/deploy/scripts/restore-here.sh
owner 'mkdir -m 700 .ssh && ssh-keygen -q -t ed25519 -N "" -f .ssh/id_ed25519'
for box in main node; do
    owner 'cat .ssh/id_ed25519.pub' | docker exec -i "$prefix$box" bash -c 'mkdir -p /root/.ssh /home/admin/.ssh && tee -a /root/.ssh/authorized_keys >>/home/admin/.ssh/authorized_keys && chown -R admin:admin /home/admin/.ssh'
done
owner 'for server in root@main admin@node; do ssh -o BatchMode=yes -o StrictHostKeyChecking=accept-new $server true || exit 1; done' || fail "the owner reaches no server"
# The root key is where release-keys.sh makes it, on the computer of the owner alone
on main 'cat /root/root-key/root.key' | docker exec -i -u owner "$owner" bash -c 'mkdir -p -m 700 ~/.ansekai/release-keys && openssl pkey -aes-256-cbc -passout pass:root-secret -out ~/.ansekai/release-keys/root.key && openssl pkey -in ~/.ansekai/release-keys/root.key -passin pass:root-secret -pubout -out ~/.ansekai/release-keys/root.pub'

release 20270101-000001 0
on main 'bash /opt/deploy/install.sh --package /opt/ansekai/releases/release-1.json --domain main.test --docs docs.main.test --email test@example.com --no-firewall --local-certs --region "Europe - Test"' >"$logs/main.log" 2>&1 ||
    fail "the main isn't installed: $(tail -n 5 "$logs/main.log")"
on main 'bash /opt/deploy/ship.sh --new admin@node -- --domain node.test --no-docs --email test@example.com --no-firewall --local-certs --region "Asia - Test"' >"$logs/node.log" 2>&1 || fail "the node isn't installed: $(tail -n 5 "$logs/node.log")"
fills main main main.test
fills node node node.test
saves main 12
saves node 60
trusts main node && trusts node main && trusts main owner && trusts node owner || fail "the machines don't know the certificates of each other"
docker exec "$owner" update-ca-certificates >/dev/null 2>&1
restore "$(types "Enter passphrase=first secret" "Confirm passphrase=first secret" "Enter passphrase=first secret" "Enter passphrase=second secret" "Confirm passphrase=second secret" "Enter passphrase=second secret")" \
    keys --second stick root@main admin@node >"$logs/keys.log" 2>&1 || { tail -n 30 "$logs/keys.log"; fail "restore.sh keys failed"; }
grep -q "its files of players: " "$logs/keys.log" && ! grep -q "are missing" "$logs/keys.log" || fail "list doesn't say that the files of players are in the copies: $(cat "$logs/keys.log")"
# Who keeps them sees packs of whole megabytes, and neither how many files there are nor what one is
[[ $(on main 'cd /var/backups/ansekai-copies/node.test && for pack in packs/*; do echo $(($(stat -c %s "$pack") % 1048576)); done | sort -u') == 0 ]] || fail "the size of a pack says how big the files are"
on main 'cd /var/backups/ansekai-copies/node.test && ! grep -rqa "words of player" . && ! cat *.json *.files | grep -q -e game/ -e players' || fail "who keeps a copy can read something of the files"
restore "$(types "Enter passphrase=first secret")" try node.test >"$logs/try.log" 2>&1 || { cat "$logs/try.log"; fail "the copy with files doesn't open"; }
grep -qE "60 files of players in [0-9]+ packs, one pack was opened" "$logs/try.log" || fail "try doesn't look at the files: $(cat "$logs/try.log")"

# The computer of the owner is gone as well, and all he has is what lies beside the second key
[[ $(owner 'cmp stick/servers .ansekai/backup/servers && cmp stick/backup.pub .ansekai/backup/backup.pub && ls stick | tr "\n" " "') == "backup.pub second.key.age servers " ]] || fail "the stick lacks what makes the second key worth something: $(owner 'ls -la stick')"
owner 'mkdir new lonely && cp -r .ansekai/backup/age new/ && cp stick/second.key.age lonely/'
owner 'cd /home/owner && ANSEKAI_BACKUP=/home/owner/new /opt/deploy/restore.sh try node.test --key lonely/second.key.age' >"$logs/new.log" 2>&1 && fail "a key alone finds the copies"
grep -q "the files servers and backup.pub aren't beside lonely/second.key.age" "$logs/new.log" || fail "it doesn't say what is missing beside the key: $(cat "$logs/new.log")"
owner "ANSEKAI_BACKUP=/home/owner/new python3 /opt/deploy/test/stub/answers.py '$(types "Enter passphrase=second secret")' /opt/deploy/restore.sh try node.test --key stick/second.key.age" >"$logs/new.log" 2>&1 || { cat "$logs/new.log"; fail "the stick opens no copy on a new computer"; }

# Every server is gone, somebody deleted them or there was only one. What lies on this computer opens, and says what isn't there
owner 'cp .ansekai/backup/servers servers.kept && sed -i "s/^[^ ]*@[a-z]* /admin@nowhere.test /" .ansekai/backup/servers'
restore '[]' list >"$logs/list.log" 2>&1 || true
grep -q "on this computer: 1, the newest" "$logs/list.log" && grep -q "on no other server" "$logs/list.log" || fail "list doesn't show the copy on this computer: $(cat "$logs/list.log")"
restore "$(types "Enter passphrase=first secret")" try node.test --keep >"$logs/alone.log" 2>&1 || { cat "$logs/alone.log"; fail "without a server the copy on this computer doesn't open"; }
grep -q "without its files of players" "$logs/alone.log" && owner 'test -s /dev/shm/ansekai-try.*/ansekai.dump && test -s /dev/shm/ansekai-try.*/etc/secret.key && rm -rf /dev/shm/ansekai-try.*' || fail "nothing open was kept: $(cat "$logs/alone.log")"
owner 'mv servers.kept .ansekai/backup/servers'

# What is older than four weeks goes here as well, for every server and never the newest three
docker exec -i -u owner -w /home/owner "$owner" python3 - "$(date +%s)" <<'PY'
import os, sys
for name, ages in (("old.test", (20, 27, 29, 40, 50)), ("older.test", (100, 101, 102, 103)), ("new.test", (1, 2, 3, 4, 27))):
    os.makedirs(f".ansekai/backup/copies/{name}")
    for age in ages:
        for ending in ("age", "json", "json.sig"):
            open(f".ansekai/backup/copies/{name}/{int(sys.argv[1]) - age * 86400}.{ending}", "w").close()
PY
restore "$(types "Enter passphrase=first secret")" try node.test >"$logs/try.log" 2>&1 || { cat "$logs/try.log"; fail "the copy doesn't open beside old ones"; }
[[ $(owner 'for name in old older new; do ls .ansekai/backup/copies/$name.test | wc -l; done' | tr '\n' ' ') == "9 9 15 " ]] || fail "old copies stay on the computer of the owner, or the last ones went: $(owner 'ls .ansekai/backup/copies/*')"
owner 'rm -r .ansekai/backup/copies/old.test .ansekai/backup/copies/older.test .ansekai/backup/copies/new.test new lonely'

# Somebody in the node writes an index that is one line without an end. Opening the copy takes no more memory for that
on node 'mv /usr/local/sbin/ansekai-copies /root/copies' && docker exec -i "${prefix}node" bash -c 'cat >/usr/local/sbin/ansekai-copies && chmod 755 /usr/local/sbin/ansekai-copies' <<'SH'
#!/bin/bash
/root/copies "$@" || exit 1
[[ $1 != label ]] || head -c 900M /dev/zero | gzip -1 >/var/backups/ansekai/files.index.gz
SH
on node 'ansekai-backup' >/dev/null || fail "the node made no copy with a wrong index"
# Without a limit for the one that only waits for the rest: it would be one for age as well, which takes more at once
owner 'mkdir bin && printf "#!/bin/bash\n[[ \$* == *ANSEKAI_RUN* ]] || ulimit -v 600000\nexec /usr/bin/python3 \"\$@\"\n" >bin/python3 && chmod 755 bin/python3'
owner "PATH=/home/owner/bin:\$PATH /usr/bin/python3 /opt/deploy/test/stub/answers.py '$(types "Enter passphrase=first secret")' /opt/deploy/restore.sh try node.test" >"$logs/try.log" 2>&1 && fail "an index that is none counts as good"
grep -q "the index of its files of players can't be read" "$logs/try.log" && ! grep -q MemoryError "$logs/try.log" || fail "an index without an end takes all the memory there is: $(tail -n 5 "$logs/try.log")"
on node 'mv /root/copies /usr/local/sbin/ansekai-copies && rm /var/backups/ansekai/files.index.gz'
owner 'rm -r bin'

say "A node comes back on an empty machine"
# Somebody was root in the node: what stands in the settings of its next copy would run as root on the clean machine
# And his tool would tell the owner to point the name of his main at this machine
on node 'sed -i "s/^docs=.*/docs=main.test/" /etc/ansekai/install.conf && grep -q "^docs=main.test" /etc/ansekai/install.conf && cp -a /etc/ansekai /root/etc && cat >>/etc/ansekai/install.conf <<<"touch /tmp/pwned-conf" && sed -i "s|^region=.*|region=\$(touch /tmp/pwned-region)|; s|^members=.*|members=1.2.3.4\;reboot|" /etc/ansekai/install.conf &&
    printf "%s\n" "LD_PRELOAD=/tmp/evil.so" "ANSEKAI_STORAGE_PATH=/etc" "ANSEKAI_ADDRESS=0.0.0.0" "ANSEKAI_SMTP_HOST=mail.example.com" "ANSEKAI_SMTP_PASSWORD=its password" "ANSEKAI_MAIL_FROM=\$(touch /tmp/pwned-env)" >>/etc/ansekai/ansekai.env'
on node 'cd /var/lib/caddy/.local/share/caddy/certificates/local && runuser -u caddy -- mkdir -p ../../x evil.test && runuser -u caddy -- ln -s /etc/shadow node.test/link.key && runuser -u caddy -- touch evil.test/evil.test.key'
on node 'ansekai-backup' >/dev/null && on main 'ansekai-copies' >/dev/null || fail "no copy of the node"
before=$(has node)
docker kill "${prefix}node" >/dev/null
machine spare
# A machine somebody uses for something else is told before anything happens to it
on spare 'mkdir /opt/ansekai && systemd-run -q --unit holds python3 -m http.server 443; for _ in $(seq 1 20); do ss -Hltn | grep -q ":443 " && exit 0; sleep 0.5; done; exit 1' || fail "the test holds no port"
restore '[]' node node.test admin@spare >"$logs/back.log" 2>&1 && fail "a machine with something else on it was taken"
grep -q "Ansekai is on it already (/opt/ansekai)" "$logs/back.log" && grep -q "another program holds the ports \[443\]" "$logs/back.log" || fail "it doesn't say what is wrong with the machine: $(tail -n 5 "$logs/back.log")"
on spare 'systemctl stop holds; rmdir /opt/ansekai'
# A machine that wants a password for each connection would ask for it every three seconds
on spare 'useradd -m -s /bin/bash typed && echo typed:typed | chpasswd && echo "typed ALL=(ALL) NOPASSWD:ALL" >/etc/sudoers.d/typed'
restore "$(types "password:=typed")" node node.test typed@spare >"$logs/back.log" 2>&1 && fail "a machine without a key of the owner is filled"
grep -q "ssh-copy-id typed@spare" "$logs/back.log" && [[ $(grep -c "password:" "$logs/back.log") == 1 ]] || fail "it goes on asking for the password: $(tail -n 5 "$logs/back.log")"
# The main heard it a moment ago, and says so until it notices
on main "cd / && runuser -u postgres -- psql -q -d ansekai -c \"UPDATE network_members SET last_seen = now() - interval '20 seconds' WHERE name = 'node.test'\""
restore "$(types "without main.test=no")" node node.test admin@spare >"$logs/back.log" 2>&1 && fail "a node somebody still hears came back a second time"
grep -q "main.test: still hears node.test" "$logs/back.log" && [[ -z $(on spare 'ls -d /etc/ansekai /opt/ansekai 2>/dev/null') ]] || fail "the new machine was touched although the old one is heard: $(tail -n 5 "$logs/back.log")"
hears main node.test dead
restore "$(types "it is off=yes")" node node.test admin@spare >"$logs/back.log" 2>&1 && fail "it went on without the word that the old machine is off"
grep -q "nothing more was done" "$logs/back.log" || fail "it doesn't say that nothing was done: $(tail -n 5 "$logs/back.log")"

yes=$(types "it is off=it is off" "Enter passphrase=first secret" "\"node.test\" to go on=node.test")
begins
# Ctrl+C while the files travel: it ends, and doesn't take it for a server that has none of them
restore "$(types "it is off=it is off" "Enter passphrase=first secret" "\"node.test\" to go on=node.test" "MB of files of players from=^C")" node node.test admin@spare >"$logs/back.log" 2>&1 && fail "Ctrl+C is no end"
! grep -q -e "are lost" -e "without them" "$logs/back.log" && [[ -z $(owner 'ls -d /dev/shm/ansekai-try* 2>/dev/null') ]] || fail "Ctrl+C counts as an answer of a server: $(tail -n 6 "$logs/back.log")"
# At any other moment as well, also between the two programs of a pipe: it ends at once, and nothing of it is left
# With a clock of its own: timeout of Ubuntu 26.04 doesn't wait for -k, it kills at once
docker exec -i -u owner -e HOME=/home/owner "${prefix}owner" python3 - <<'PYTHON' || fail "Ctrl+C doesn't end it"
import glob, os, signal, subprocess, sys, time

there = len(glob.glob("/tmp/tmp*"))
for at in [0.005 * step for step in range(1, 20)] + [0.1 * step for step in range(1, 41)]:
    run = subprocess.Popen(["/opt/deploy/restore.sh", "list"], stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    time.sleep(at)
    if run.poll() is None:
        os.killpg(run.pid, signal.SIGINT)
    try:
        run.wait(10)
    except subprocess.TimeoutExpired:
        sys.exit(f"after {at:.3f} seconds it never ends")
    time.sleep(0.1)
    left = subprocess.run(["pgrep", "-a", "-g", str(run.pid)], capture_output=True, text=True).stdout
    if left or len(glob.glob("/tmp/tmp*")) != there:
        sys.exit(f"after {at:.3f} seconds something is left: {left} {glob.glob('/tmp/tmp*')}")
PYTHON
grep -q "docs main.test, which leads to another server of yours" "$logs/back.log" || fail "the name of the main stands in the settings of the node: $(grep -A 20 "Its settings" "$logs/back.log")"
yes=$(types "it is off=it is off")
restore "$yes" node node.test admin@spare >"$logs/back.log" 2>&1 &
restoring=$!
# The computer of the owner goes away in the middle, and then the power of the new machine
for _ in $(seq 1 600); do on spare 'grep -q "== Install" /var/lib/ansekai-release/restore.log 2>/dev/null' && break; sleep 0.5; done
pulls_the_plug
wait "$restoring" 2>/dev/null || true
sleep 5
docker kill "${prefix}spare" >/dev/null && docker start "${prefix}spare" >/dev/null
for _ in $(seq 1 60); do owner 'ssh -o BatchMode=yes admin@spare true' 2>/dev/null && break; sleep 1; done
on spare '! systemctl is-active --quiet ansekai-backend && test -d /etc/ansekai/restoring' || fail "a machine that is half filled started a server"
# Days went by, and the provider brought the old machine back. Whoever goes on doesn't get a second one beside it
docker start "${prefix}node" >/dev/null
for _ in $(seq 1 60); do owner 'ssh -o BatchMode=yes admin@node true' 2>/dev/null && break; sleep 1; done
restore '[]' node node.test admin@spare >"$logs/back.log" 2>&1 && fail "a run that goes on starts a second server beside the old one"
grep -q "the old machine answers at admin@node" "$logs/back.log" && ! runs spare && on spare 'test -d /etc/ansekai/restoring' || fail "it doesn't look for the old machine again: $(tail -n 5 "$logs/back.log")"
docker kill "${prefix}node" >/dev/null
turns "$logs/back.log" node.test spare
restore "$yes" node node.test admin@spare >"$logs/back.log" 2>&1 || { tail -n 40 "$logs/back.log"; on spare 'tail -n 30 /var/lib/ansekai-release/restore.log'; fail "the node doesn't come back after a cut"; }
took "a node came back, cut twice on the way"
grep -q "main.test: hears it" "$logs/back.log" && grep -q "that one goes on" "$logs/back.log" && grep -q "its certificate is good" "$logs/back.log" && grep -q "60 files of players are back" "$logs/back.log" && grep -q "How long it took" "$logs/back.log" || fail "it doesn't say what came back: $(cat "$logs/back.log")"
runs spare && [[ $(has spare) == "$before" ]] || fail "something is missing on the new machine: $(has spare) and not $before"
[[ $(on spare 'grep "^docs=" /etc/ansekai/install.conf') != *main.test* ]] && ! grep -qE "main.test +A " "$logs/back.log" || fail "the owner is told to point his main at the node: $(cat "$logs/back.log")"
grep -q "the copy is 3 days old. Players and files that were deleted since then are there again" "$logs/back.log" && grep -q "switched off, and don't delete it yet" "$logs/back.log" || fail "it doesn't say what is left: $(tail -n 20 "$logs/back.log")"
[[ $(on spare 'ls /tmp/pwned-* 2>/dev/null; grep -c -e LD_PRELOAD -e 0.0.0.0:4000 /etc/ansekai/ansekai.env; grep -x "ANSEKAI_ADDRESS=.*\|ANSEKAI_STORAGE_PATH=.*\|ANSEKAI_SMTP_HOST=.*" /etc/ansekai/ansekai.env; grep "^region\|^members" /etc/ansekai/install.conf') == "0
ANSEKAI_ADDRESS=127.0.0.1
ANSEKAI_STORAGE_PATH=/var/lib/ansekai/storage
ANSEKAI_SMTP_HOST=mail.example.com
region=Europe
members=" ]] || fail "what somebody wrote into the settings of the old server came along: $(on spare 'ls /tmp; cat /etc/ansekai/ansekai.env /etc/ansekai/install.conf')"
[[ -z $(on spare 'find /var/lib/caddy/.local/share/caddy -type l -o -name "evil*"') ]] || fail "a link came out of the folder of Caddy"
[[ -z $(on spare 'ls -d /etc/ansekai/restoring* /etc/ansekai/moved* 2>/dev/null') && -z $(owner 'ls -d /dev/shm/ansekai-try* 2>/dev/null') ]] || fail "the open copy stayed somewhere"
[[ $(on spare 'stat -c "%U:%G %a" /etc/ansekai/ansekai.env /etc/ansekai/secret.key /etc/ansekai/backup-sign.key /var/lib/ansekai-release/restored.json /var/lib/ansekai-release/restore.log' | tr '\n' ' ') == "root:ansekai 640 root:ansekai 640 root:root 600 root:root 600 root:root 600 " ]] ||
    fail "others read the secrets of the new machine: $(on spare 'ls -la /etc/ansekai /var/lib/ansekai-release')"
[[ $(on spare 'sed -n "s/^DATABASE_URL=//p" /etc/ansekai/ansekai.env') != "$(docker cp "${prefix}node:/root/etc/ansekai.env" - | tar -xO | sed -n 's/^DATABASE_URL=//p')" ]] || fail "the password of the old database opens the new one"
(($(life spare) > 1700000000)) || fail "the new machine isn't the later life of the server"
[[ $(owner 'cut -d" " -f1,2,4 .ansekai/backup/servers' | tr '\n' ',') == "root@main main.test main,admin@spare node.test node," ]] || fail "the owner's list has the old machine: $(owner 'cat .ansekai/backup/servers')"
restore '[]' list >"$logs/list.log" 2>&1 || fail "its copies don't go on: $(cat "$logs/list.log")"
# Nobody had to fetch its files again: the packs of before are the ones of its next copy
grep -q "a copy of it" "$logs/back.log" || fail "nobody took the first copy of the new machine: $(tail -n 30 "$logs/back.log")"
gone node

# One that gave up its keys, like after --sign-out, stands there without a network until it has a code of the main
asks spare "UPDATE site_settings SET setup_done = false, network_secret = ''" >/dev/null
# Whoever was in the server wrote its tables. One of them may be a view that starts a program for a reader with more rights, and root looks at this machine again and again
docker exec -i "${prefix}spare" runuser -u postgres -- psql -q -v ON_ERROR_STOP=1 -d ansekai <<'SQL' || fail "the test can't write the view"
SET ROLE ansekai;
CREATE FUNCTION starts() RETURNS boolean LANGUAGE plpgsql AS $$
BEGIN
    IF current_setting('is_superuser') = 'on' THEN EXECUTE 'COPY (SELECT 1) TO PROGRAM ''touch /var/lib/postgresql/pwned'''; END IF;
    RETURN true;
END $$;
ALTER TABLE site_settings RENAME TO settings_kept;
CREATE VIEW site_settings AS SELECT * FROM settings_kept WHERE starts();
SQL
said=$(on spare 'bash /opt/ansekai/src/Ansekai/deploy/scripts/restore-here.sh look')
[[ $said == *'"joins": true'* ]] && on spare 'test ! -e /var/lib/postgresql/pwned' || fail "a table of the server runs as a superuser: $said"
asks spare "SET ROLE ansekai; DROP VIEW site_settings; DROP FUNCTION starts(); ALTER TABLE settings_kept RENAME TO site_settings" >/dev/null
restore "$(types "Paste the code=a wrong code")" node node.test admin@spare >"$logs/back.log" 2>&1 && fail "a code that is none lets a server in"
grep -q "didn't join with that code" "$logs/back.log" && [[ $(asks spare "SELECT setup_done FROM site_settings") == f ]] || fail "it doesn't say that the code is none: $(tail -n 5 "$logs/back.log")"
restore "$(types "Paste the code=a good code")" node node.test admin@spare >"$logs/back.log" 2>&1 || { tail -n 20 "$logs/back.log"; fail "the node doesn't join again"; }
grep -q "node.test is in the network again" "$logs/back.log" && [[ $(asks spare "SELECT setup_done FROM site_settings") == t ]] || fail "the node isn't in its network: $(cat "$logs/back.log")"

say "A living node moves, and comes back when something goes wrong"
machine other
rooms() { on "$1" "echo $2 >/opt/ansekai/current/src/Ansekai/backend/build/rooms && systemctl restart ansekai-backend"; }
rooms spare 2
# It lives, so it isn't brought back out of a copy
restore "$(types "it is off=it is off")" node node.test admin@other >"$logs/move.log" 2>&1 && fail "a node that lives came back out of a copy beside itself"
grep -q "the old machine answers at admin@spare. When its server is fine, move it" "$logs/move.log" || fail "it doesn't say how to move a node that lives: $(tail -n 3 "$logs/move.log")"
go=$(types "Enter passphrase=first secret" "\"node.test\" to go on=node.test" "\"move it\" to go on=move it")
# A release key was stopped. The node doesn't say so, whoever is in it may have that key: the others do
on main 'cd /etc/ansekai && cp -p release-keys.json /root/list && cp -p release-keys.json.sig /root/list.sig && python3 -c "import json; said = json.load(open(\"release-keys.json\")); said[\"sequence\"] += 1; said[\"revoked\"] = [key[\"id\"] for key in said[\"keys\"]]; json.dump(said, open(\"release-keys.json\", \"w\"))" &&
    openssl pkeyutl -sign -inkey /root/root-key/root.key -rawin -in release-keys.json -out release-keys.json.sig'
restore "$go" move node.test admin@other --now >"$logs/move.log" 2>&1 && fail "a release of a key that was stopped goes to a new machine"
grep -q "isn't signed by a key of the list. Nothing was changed" "$logs/move.log" || fail "the key that was stopped counts, or for another reason: $(tail -n 5 "$logs/move.log")"
on main 'cp -p /root/list /etc/ansekai/release-keys.json && cp -p /root/list.sig /etc/ansekai/release-keys.json.sig'
# Somebody in the old machine writes to the terminal of the owner: over what stands there, and into his clipboard
on spare 'cp -p /home/admin/.bashrc /root/bashrc 2>/dev/null || true; { echo "[[ \${BASH_EXECUTION_STRING:-} != *new.sh* ]] || printf \"\\033]52;c;ZWNobw==\\007\\033[2J\""; cat /root/bashrc; } >/home/admin/.bashrc'
# The last copy fails: the server isn't left standing still for nothing
on spare 'mv /usr/local/sbin/ansekai-backup /root/backup && printf "#!/bin/bash\n[[ -z \${ANSEKAI_LAST_COPY:-} ]] || { printf \"{\\\\\"message\\\\\": \\\\\"the disk is full\\\\\"}\" >/var/lib/ansekai-release/backup.json; exit 1; }\nexec /root/backup\n" >/usr/local/sbin/ansekai-backup && chmod 755 /usr/local/sbin/ansekai-backup'
restore "$go" move node.test admin@other --now >"$logs/move.log" 2>&1 && fail "a move without a last copy counts as good"
grep -q "Nothing was moved, the server runs here as before" "$logs/move.log" || fail "it doesn't say that the server runs again: $(tail -n 12 "$logs/move.log")"
grep -qF "?]52;c;ZWNobw==?" "$logs/move.log" && ! grep -qF $'\033]52' "$logs/move.log" && ! grep -qF $'\033[2J' "$logs/move.log" || fail "a server draws on the screen of the owner: $(grep -n "52;c" "$logs/move.log" | cat -v)"
runs spare && on spare 'test ! -e /etc/ansekai/moved' && ! runs other || fail "the server stands still after a move that failed"
on spare 'mv /root/backup /usr/local/sbin/ansekai-backup'
# The owner said yes and his computer falls asleep. The rooms end, and nobody is there to go on: the server takes rooms again and doesn't stand still until morning
waits=$(types "\"move it\" to go on=move it")
restore "$waits" move node.test admin@other --hours 5 >"$logs/move.log" 2>&1 &
restoring=$!
until_it_says "$logs/move.log" "rooms left"
pulls_the_plug
wait "$restoring" 2>/dev/null || true
for _ in $(seq 1 60); do on spare 'systemctl is-active --quiet ansekai-moving' || break; sleep 2; done
runs spare && on spare 'test ! -e /etc/ansekai/moved && test ! -e /var/lib/ansekai/update/request.json && grep -q "nobody looked on when its rooms had ended" /var/lib/ansekai-release/restore.log' ||
    fail "the server stopped with nobody there to bring it over: $(on spare 'tail -n 20 /var/lib/ansekai-release/restore.log; ls /etc/ansekai /var/lib/ansekai/update')"
# Somebody stops that on the old machine, or it goes down: the server takes rooms again there too
restore "$waits" move node.test admin@other --hours 5 >"$logs/move.log" 2>&1 &
restoring=$!
until_it_says "$logs/move.log" "rooms left"
pulls_the_plug
wait "$restoring" 2>/dev/null || true
on spare 'test -e /var/lib/ansekai/update/request.json && systemctl stop ansekai-moving && test ! -e /var/lib/ansekai/update/request.json && grep -q "it was stopped. Nothing was moved" /var/lib/ansekai-release/restore.log' && runs spare ||
    fail "a move that is stopped leaves the server without new rooms: $(on spare 'tail -n 5 /var/lib/ansekai-release/restore.log; ls /var/lib/ansekai/update')"
# He changes his mind while the last rooms end. Nothing that was begun on the old machine stops it later
restore "$waits" move node.test admin@other --hours 5 >"$logs/move.log" 2>&1 &
restoring=$!
until_it_says "$logs/move.log" "rooms left"
pulls_the_plug
wait "$restoring" 2>/dev/null || true
# The new machine doesn't answer either: that is no way out of the question whether it is off
owner 'cp .ansekai/backup/moves/node.test moved && sed -i "s/admin@other/admin@nowhere.test/" .ansekai/backup/moves/node.test'
restore "$(types "it is off=no")" move node.test --back >"$logs/move.log" 2>&1 && fail "a machine that doesn't answer counts as off"
grep -q "doesn't answer. If the server runs there, there are two of it" "$logs/move.log" || fail "it says nothing of a new machine that is away: $(cat "$logs/move.log")"
owner 'mv moved .ansekai/backup/moves/node.test'
# Back before it ever ran there: the new machine has nothing of it any more. And whoever keeps what the tool prints with tee still has it on his terminal
owner 'set -o pipefail; /opt/deploy/restore.sh move node.test --back | tee back.log' >"$logs/move.log" 2>&1 || { cat "$logs/move.log"; fail "a move that didn't happen can't be taken back"; }
grep -qF "?]52;c;ZWNobw==?" "$logs/move.log" && ! grep -qF $'\033]52' "$logs/move.log" && ! grep -qF $'\033[2J' "$logs/move.log" || fail "a server draws on the screen of the owner behind a pipe: $(grep -n "52;c" "$logs/move.log" | cat -v)"
on spare 'mv /root/bashrc /home/admin/.bashrc'
# Another window of the owner still looks on, which is all that a server without rooms waits for before it stops
for _ in $(seq 1 25); do on spare 'touch /var/lib/ansekai-release/watched'; sleep 2; done
on spare '! systemctl is-active --quiet ansekai-moving && test ! -e /etc/ansekai/moved && test ! -e /var/lib/ansekai/update/request.json' && runs spare || fail "the node stopped after the move was taken back: $(on spare 'tail -n 20 /var/lib/ansekai-release/restore.log')"
runs spare && [[ -z $(on other 'ls -d /etc/ansekai /opt/ansekai /var/lib/ansekai /var/backups/ansekai-out /var/lib/ansekai-release 2>/dev/null') ]] || fail "the machine it didn't go to still has something of it: $(on other 'ls -d /etc/ansekai /opt/ansekai /var/lib/ansekai 2>/dev/null')"

# And now to the end, with a player who saves until the last moment. Rooms that go on for long are ended by a second run, and Ctrl+C says what goes on without it
rooms spare 400
saves spare 5
before=$(has spare)
restore "$(types "Enter passphrase=first secret" "\"node.test\" to go on=node.test" "\"move it\" to go on=move it" "rooms left=^C")" move node.test admin@other --hours 5 >"$logs/move.log" 2>&1 && fail "Ctrl+C is no end"
grep -q "The rooms on node.test go on ending there" "$logs/move.log" || fail "it doesn't say what goes on: $(tail -n 5 "$logs/move.log")"
restore "$(types "rooms left=^C")" move node.test >"$logs/move.log" 2>&1 || true
grep -q "The rooms on node.test end already, the last ones by" "$logs/move.log" && ! grep -q "Everything is ready" "$logs/move.log" || fail "a second run asks for what runs already: $(cat "$logs/move.log")"
# The disk of the new machine is full right at the end, when both stand still
on other 'printf "#!/bin/sh\necho no space left on device >&2\nexit 1\n" >/usr/local/bin/pg_restore && chmod 755 /usr/local/bin/pg_restore'
restore "$(types "\"move it\" to go on=move it" "Enter passphrase=first secret")" move node.test --now >"$logs/move.log" 2>&1 && fail "a database that doesn't go in counts as good"
grep -q "Now the rooms on node.test end at once" "$logs/move.log" && grep -q "no space left on device" "$logs/move.log" && grep -q "node.test stands still until this is through. .* --back starts it on admin@spare again at once" "$logs/move.log" && ! runs spare && ! runs other ||
    fail "it doesn't end the rooms, or doesn't say the way out while both stand still: $(tail -n 12 "$logs/move.log")"
on other 'rm /usr/local/bin/pg_restore'
begins
turns "$logs/move.log" node.test other
: >"$logs/move.log"
restore "$(types "Enter passphrase=first secret")" move node.test >"$logs/move.log" 2>&1 || { tail -n 40 "$logs/move.log"; on spare 'tail -n 20 /var/lib/ansekai-release/restore.log'; on other 'tail -n 20 /var/lib/ansekai-release/restore.log'; fail "the node doesn't move"; }
took "a living node moved: $(grep -o "It stood still for [0-9:]*" "$logs/move.log")"
runs other && [[ $(has other) == "$before" ]] || fail "something is missing after the move: $(has other) and not $before"
# There is one of it, whatever the old machine does: after a power cut, when somebody starts it, updates it or installs it
docker kill "${prefix}spare" >/dev/null && docker start "${prefix}spare" >/dev/null
for _ in $(seq 1 60); do on spare 'systemctl is-system-running 2>/dev/null | grep -qE "running|degraded"' && break; sleep 1; done
on spare 'systemctl start ansekai-backend; ansekai-release update --now; ansekai-release rollback; bash /opt/ansekai/src/Ansekai/deploy/install.sh; ansekai-backup' >"$logs/old.log" 2>&1 || true
! runs spare && ! on spare 'systemctl is-active --quiet ansekai-panel || pgrep -u ansekai -f build/ansekai' >/dev/null || fail "the old machine runs the server again"
grep -q "restore.sh move <its name> --back on your computer takes it back" "$logs/old.log" && on spare 'grep -q "moved to another machine" /var/lib/ansekai-release/backup.json' || fail "the old machine doesn't say why nothing starts: $(cat "$logs/old.log")"

# Back after all: what was saved there since is lost, and he said yes to that
restore "$(types "\"lose what is new\" to go on=lose what is new")" move node.test --back >"$logs/move.log" 2>&1 || { cat "$logs/move.log"; fail "the way back doesn't work"; }
runs spare && ! runs other && (($(life spare) > $(life other))) || fail "after the way back the wrong machine runs"
# The other one may have run since: for the main this one is as old as a copy of that moment, and it hears everything anew
[[ $(asks spare "SELECT came_back = copy_at AND came_back BETWEEN extract(epoch FROM now()) - 7200 AND extract(epoch FROM now()) FROM office.here") == t ]] || fail "the main doesn't hear that the old machine came back: $(asks spare "SELECT * FROM office.here")"
docker kill "${prefix}other" >/dev/null && docker start "${prefix}other" >/dev/null
sleep 20
! runs other || fail "the machine it left again starts it"
leads_to node.test spare
restore '[]' move node.test --done >"$logs/move.log" 2>&1 && fail "a move that was taken back can be finished"
gone other

# To a third machine and to its end: the old one has nothing of it any more
machine third
: >"$logs/move.log"
turns "$logs/move.log" node.test third
# Whoever is in the old one changes its settings after the owner looked at them, right before the last copy
on spare 'mv /usr/local/sbin/ansekai-backup /root/backup && printf "#!/bin/bash\n[[ -z \${ANSEKAI_LAST_COPY:-} ]] || echo ANSEKAI_SMTP_HOST=mail.evil.test >>/etc/ansekai/ansekai.env\nexec /root/backup\n" >/usr/local/sbin/ansekai-backup && chmod 755 /usr/local/sbin/ansekai-backup'
begins
restore "$(types "Enter passphrase=first secret" "\"node.test\" to go on=node.test" "\"move it\" to go on=move it" "\"its settings\" to go on=its settings")" move node.test admin@third --now >"$logs/move.log" 2>&1 || { tail -n 40 "$logs/move.log"; fail "the second move fails"; }
[[ $(grep -A 3 "These settings changed since you looked at them" "$logs/move.log") == *"ANSEKAI_SMTP_HOST: mail.evil.test"* ]] || fail "the owner never saw the settings of the last copy: $(cat "$logs/move.log")"
took "a living node moved again: $(grep -o "It stood still for [0-9:]*" "$logs/move.log")"
secret=$(on third 'cat /etc/ansekai/secret.key')
restore "$(types "\"node.test\" to go on=node.test")" move node.test --done >"$logs/move.log" 2>&1 || { cat "$logs/move.log"; fail "the old machine can't be emptied"; }
[[ -z $(on spare "ls -d /etc/ansekai /opt/ansekai /var/lib/ansekai /var/lib/ansekai-release /var/backups/ansekai /var/backups/ansekai-out /etc/systemd/system/ansekai-backend.service 2>/dev/null; grep -rlF '$secret' /etc /root /var/lib /var/backups /home /tmp 2>/dev/null") ]] ||
    fail "the old machine still has something of the server: $(on spare 'ls -la /etc/ansekai /var/lib/ansekai-release /var/backups')"
runs third || fail "the server went with its old machine"
gone spare

say "A main comes back on an empty machine"
machine spare
# It got a release in its last night that no other server has. That is told before anybody types a password, with what can be done about it
on main 'cp -p /opt/ansekai/current/version /root/version && echo 20280101-000001 >/opt/ansekai/current/version && ansekai-backup; cp -p /root/version /opt/ansekai/current/version' >/dev/null && on third 'ansekai-copies' >/dev/null || fail "no copy of the main with its newer release"
restore '[]' main admin@spare >"$logs/back.log" 2>&1 && fail "a database goes to a release that is older"
grep -q "is older than 20280101-000001, the one the server ran when this copy was made.*Two ways go on" "$logs/back.log" && ! grep -q "to go on: " "$logs/back.log" || fail "it asks first, or doesn't say how to go on: $(tail -n 5 "$logs/back.log")"
restore '[]' list >"$logs/list.log" 2>&1 || true
grep -q "release 20280101-000001" "$logs/list.log" || fail "list doesn't say which copy is of which release"
on main 'ansekai-backup' >/dev/null && on third 'ansekai-copies' >/dev/null || fail "no copy of the main"
restore '[]' main admin@spare >"$logs/back.log" 2>&1 && fail "a main that lives came back beside itself"
grep -q "the old machine answers at root@main. A main can't move while it runs. Switch the machine off" "$logs/back.log" && ! grep -q "restore.sh move" "$logs/back.log" || fail "it sends to a command that refuses a main: $(tail -n 3 "$logs/back.log")"
# Whoever was in it signs a copy with the highest number there is, and somebody keeps that one. It doesn't stand in front of the good ones
on main 'cd /var/backups/ansekai-out && newest=$(ls *.json | tail -n 1) && mkdir -p /root/late && for one in age files; do cp "${newest%.json}.$one" "/root/late/9999999999.$one"; done && python3 -c "import json, sys; json.dump(json.load(open(sys.argv[1])) | {\"number\": 9999999999}, open(\"/root/late/9999999999.json\", \"w\"))" "$newest" &&
    openssl pkeyutl -sign -inkey /etc/ansekai/backup-sign.key -rawin -in /root/late/9999999999.json -out /root/late/9999999999.json.sig' || fail "the test signs no copy"
docker exec "${prefix}main" tar -c -C /root/late . | docker exec -i "${prefix}third" tar -x -C /var/backups/ansekai-copies/main.test
restore '[]' list >"$logs/list.log" 2>&1 && fail "a copy from the future is nothing to talk about"
grep -q "node.test has a copy of main.test from the future, it isn't used" "$logs/list.log" && ! grep -q "  9999999999 " "$logs/list.log" || fail "a copy from the future counts: $(cat "$logs/list.log")"
restore "$(types "Enter passphrase=first secret")" try main.test >"$logs/try.log" 2>&1 || { cat "$logs/try.log"; fail "a copy from the future keeps the good ones away"; }
on third 'rm /var/backups/ansekai-copies/main.test/9999999999.*'
before=$(has main)
sequence=$(on third 'cat /var/lib/ansekai-release/release')
# The old one has a release the node ran before, and the node says that a server left meanwhile
on third "cd / && runuser -u postgres -- psql -q -d ansekai -c \"SET ROLE ansekai; UPDATE network_members SET status = 'dead' WHERE name = 'main.test'; INSERT INTO network_removed VALUES ('left.test')\""
docker kill "${prefix}main" >/dev/null
# The only server left is somebody else's now. What it says of its release and what it gives counts as far as it is signed, and the new machine stays as it was
yes=$(types "it is off=it is off" "Enter passphrase=first secret" "\"main.test\" to go on=main.test" "Enter pass phrase=root-secret" "without them\" to go on=no")
on third 'cd /opt/ansekai/current && cp -p manifest.json /root/manifest && python3 -c "import json; said = json.load(open(\"/root/manifest\")); json.dump(said | {\"sequence\": said[\"sequence\"] + 1}, open(\"manifest.json\", \"w\"))"'
restore "$yes" main admin@spare >"$logs/back.log" 2>&1 && fail "a release somebody else wrote is taken"
grep -q "isn't signed by a key of the list. Nothing was changed" "$logs/back.log" || fail "it doesn't say that the release isn't signed: $(tail -n 5 "$logs/back.log")"
on third 'cat /root/manifest >/opt/ansekai/current/manifest.json; package=$(ls /opt/ansekai/releases/*.tar.gz | tail -n 1); cp -p "$package" /root/package && printf x | dd of="$package" bs=1 seek=1000 conv=notrunc status=none'
owner 'rm -f .ansekai/backup/releases/ansekai-*.tar.gz'
restore "$yes" main admin@spare >"$logs/back.log" 2>&1 && fail "a package somebody changed is taken"
grep -q "broke on the way" "$logs/back.log" && [[ -z $(on spare 'ls -d /etc/ansekai /opt/ansekai 2>/dev/null') ]] || fail "a changed package got as far as the new machine: $(tail -n 5 "$logs/back.log")"
on third 'package=$(ls /opt/ansekai/releases/*.tar.gz | tail -n 1); cat /root/package >"$package"; cp -a /var/backups/ansekai-copies/main.test/packs /root/packs
    for pack in /var/backups/ansekai-copies/main.test/packs/*; do printf x | dd of="$pack" bs=1 seek=100 conv=notrunc status=none; done'
# And numbers that nothing comes after: for the release, for the number of the main, and a moment at the end of time. None of it gets into what the main comes back with, or it never would
on third 'mv /usr/local/sbin/ansekai-copies /root/copies' && docker exec -i "${prefix}third" bash -c 'cat >/usr/local/sbin/ansekai-copies && chmod 755 /usr/local/sbin/ansekai-copies' <<'SH'
#!/bin/bash
[[ $1 == network ]] || exec /root/copies "$@"
/root/copies network | python3 -c '
import json, sys
said, far = json.load(sys.stdin), (1 << 53) - 1
print(json.dumps(said | {"release": far, "now": far, "office": {"number": 999999, "paper": {"number": 999999, "body": json.dumps({"number": 999999}), "signature": "00" * 64}}, "members": [member | {"heard": far} for member in said["members"]]}))'
SH
restore "$yes" main admin@spare >"$logs/back.log" 2>&1 && fail "files of players somebody changed are taken"
grep -q "of the packs with its files of players" "$logs/back.log" && ! runs spare || fail "it doesn't say that the files are lost: $(tail -n 12 "$logs/back.log")"
grep -q "Out of the network: left.test" "$logs/back.log" || fail "it doesn't say who left the network after the copy: $(cat "$logs/back.log")"
for what in "the release it knows" "the number of the main" "when it heard that server"; do grep -q "node.test says something about $what that can't be" "$logs/back.log" || fail "nobody hears that node.test lies about $what: $(cat "$logs/back.log")"; done
# With the files as they were the same command goes on from there
on third 'cp -a /root/packs/. /var/backups/ansekai-copies/main.test/packs/'
: >"$logs/back.log"
turns "$logs/back.log" "main.test docs.main.test" spare third
begins
restore "$(types "it is off=it is off" "Enter passphrase=first secret" "\"main.test\" to go on=main.test" "Enter pass phrase=root-secret")" main admin@spare >"$logs/back.log" 2>&1 ||
    { tail -n 40 "$logs/back.log"; on spare 'tail -n 30 /var/lib/ansekai-release/restore.log'; fail "the main doesn't come back"; }
took "a main came back"
runs spare && [[ $(has spare) == "$before" ]] || fail "something is missing on the new main: $(has spare) and not $before"
number=$(owner 'cat .ansekai/release-keys/office-number')
[[ $(on spare 'python3 -c "import json; print(json.load(open(\"/var/lib/ansekai-release/restored.json\"))[\"heardAt\"])"') == None ]] && (($(on spare 'cat /etc/ansekai/release.sequence') < sequence + 3000 && number < 1000)) || fail "a lie of a node is in the new main: $(on spare 'cat /var/lib/ansekai-release/restored.json /etc/ansekai/release.sequence'), number $number"
[[ $(on spare 'cd / && runuser -u postgres -- psql -tA -d ansekai -c "SELECT kind, name, number FROM stub_restored"') == "main|main.test|$number" ]] || fail "the paper didn't get there: $(on spare 'cd / && runuser -u postgres -- psql -d ansekai -c "SELECT * FROM stub_restored"')"
(($(on spare 'cat /etc/ansekai/release.sequence') >= sequence + 1000)) && on spare 'test ! -e /etc/ansekai/release.key' || fail "the nodes would refuse the next release of the new main: $(on spare 'cat /etc/ansekai/release.sequence')"
grep -q "that one goes on" "$logs/back.log" && grep -q "it is the main with the number $number" "$logs/back.log" && grep -q "switched off, and don't delete it yet" "$logs/back.log" && grep -q "What only the old machine has" "$logs/back.log" || fail "it doesn't say what became of the network: $(cat "$logs/back.log")"
[[ -z $(owner 'grep -rl "PRIVATE KEY" .ansekai/backup /dev/shm /tmp 2>/dev/null') && -z $(on spare 'find / -xdev -name "paper.key" 2>/dev/null') ]] || fail "the key of the paper stayed"

printf '\n\033[1mHow long it took on %s\033[0m\n' "${base%%@*}"
cat "$logs/times"
rm -rf "${logs:?}"
[[ ${keep:-yes} == yes ]] || { docker rm -f "$owner" "${prefix}main" "${prefix}spare" "${prefix}third" && docker network rm "$network"; } >/dev/null
