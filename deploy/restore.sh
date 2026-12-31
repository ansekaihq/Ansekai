#!/usr/bin/env bash
# The locked copies of your servers, on the computer of the owner and never on a server: it makes the keys that open them, tells each server whose copies
# it keeps, shows where they are, and opens one to prove that it is good
#
#   restore.sh keys [--second <folder>] [--later] root@<main> admin@<node> ...
#                      makes the two backup keys the first time, the second one in another folder like a USB stick. Then every server gets their public
#                      halves and the names of the servers whose copies it keeps, and makes its first copy, with --later the night does that.
#                      Name all of your servers the first time, the main first. The copy of each goes to the first two of them that aren't it, so name those
#                      that have room, at different providers. Later name only a new one, the ones of the last time stay: without a name it asks those again,
#                      after a server got a new name or a new key. The order is the one of the last time, until you name all of them in another one
#   restore.sh keys --gone <server>
#                      that server is gone for good and isn't asked any more, its copies stay and can still be opened
#   restore.sh list    which copies are where, how old they are and whether they are signed as they should be, with the number of each
#   restore.sh try [<server>] [--copy <number>] [--key <file>] [--folder <folder>] [--keep]
#                      fetches the newest copy of a server, opens it in memory, starts PostgreSQL on it without a network and counts what is in it.
#                      Without a name the main and one of the nodes, another one each time. --key names the second backup key, --folder a folder of an
#                      encrypted disk when it doesn't fit into memory, and --keep leaves the opened files there, to bring a server back by hand
#
# Everything is in ~/.ansekai/backup, or in ANSEKAI_BACKUP when it names another folder: backup.key.age (locked with your password), backup.pub, the servers
# with the keys they sign with, alarms, and the last copies in copies/. The servers are asked over SSH as root, or as a user with sudo like admin on AWS.
# A copy that nobody ever opened is no backup: run restore.sh try every week or two.

set -euo pipefail

HERE=${ANSEKAI_BACKUP:-$HOME/.ansekai/backup}
DEPLOY=$(cd "$(dirname "$0")" && pwd)
AGE=$HERE/age                    # The programs that make keys and open copies, the same version the servers lock with
COPIES=/usr/local/sbin/ansekai-copies
KEEP=8                           # Copies of each server that stay on this computer
MOST=$((4 * 1024 * 1024 * 1024)) # Bytes, no copy a server takes is that big
SOON=120                         # Seconds a server has for a short answer, the time somebody types a password for SSH is in there
SLOWEST=65536                    # Bytes a second, a server that gives a copy slower than that is left for the next one

say() { printf '\n\033[1m== %s\033[0m\n' "$*"; }
fail() { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

work=""                          # Lists and answers of the servers, nothing secret
opened=""                        # An opened copy, in memory
identity=""                      # The backup key itself, only ever in the memory of this script
keep=false                       # Whether the opened files stay
finish() {
    local code=$?
    trap - EXIT
    stop_postgres
    [[ -z $opened ]] || rm -rf "${opened:?}"
    [[ -z $work ]] || rm -rf "${work:?}"
    exit "$code"
}

# Ed25519 that signs a whole file needs OpenSSL 3 or newer, the openssl of macOS is LibreSSL
pick_openssl() {
    local candidate
    for candidate in "${OPENSSL:-}" openssl /opt/homebrew/opt/openssl@3/bin/openssl /usr/local/opt/openssl@3/bin/openssl; do
        [[ -n $candidate ]] && command -v "$candidate" >/dev/null || continue
        if "$candidate" version 2>/dev/null | grep -qE '^OpenSSL ([3-9]|[1-9][0-9])\.'; then
            echo "$candidate"
            return
        fi
    done

    fail "OpenSSL 3 or newer is needed. On macOS: brew install openssl@3"
}

hash_of() { if command -v sha256sum >/dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }

# age of this version and no other, by the sum in age.sha256: what opens every copy is no program this computer happens to have
get_age() {
    local system arch sum archive version
    system=$(uname -s | tr '[:upper:]' '[:lower:]')
    case "$(uname -m)" in
        x86_64) arch=amd64 ;;
        aarch64 | arm64) arch=arm64 ;;
        *) fail "there is no age for $(uname -m)" ;;
    esac
    read -r sum archive < <(grep -- "-$system-$arch\.tar\.gz$" "$DEPLOY/age.sha256") || fail "there is no age for $system on $arch"
    version=${archive#age-}
    version=${version%%-"$system"-*}
    [[ "$("$AGE/age" --version 2>/dev/null)" != "$version" ]] || return 0

    curl -fsSL --connect-timeout 15 --retry 3 "https://github.com/FiloSottile/age/releases/download/$version/$archive" -o "$work/$archive" || fail "age can't be fetched"
    [[ "$(hash_of "$work/$archive")" == "$sum" ]] || fail "$archive isn't the one that is named in age.sha256"
    mkdir -p "$AGE"
    tar -xzf "$work/$archive" -C "$AGE" --strip-components=1 age/age age/age-keygen age/LICENSE
    [[ "$("$AGE/age" --version)" == "$version" ]] || fail "age doesn't run on this computer"
}

# A command for so many seconds and with so many bytes of an answer: a server that was broken into may never answer, never stop, or write into its errors without
# an end. What it says there comes only when it fails, the last lines of it and nothing that writes on this terminal. In Python, macOS has no timeout
BOUNDED='
import os, re, select, subprocess, sys, time
seconds, left, *command = sys.argv[1:]
ending, left, said, noise = time.monotonic() + int(seconds), int(left), b"", 1 << 20
process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
answer, errors = process.stdout.fileno(), process.stderr.fileno()
open_ones = [answer, errors]

def give_up(why):
    process.kill()
    sys.exit(why)

try:
    # A connection that SSH keeps open for the next call holds the errors open longer than this one lasts
    while answer in open_ones or process.poll() is None:
        if time.monotonic() > ending:
            give_up(f"no whole answer in {seconds} seconds")
        for one in select.select(open_ones, [], [], 0.2)[0]:
            piece = os.read(one, 1 << 20)
            if not piece:
                open_ones.remove(one)
            elif one == errors:
                said, noise = (said + piece)[-1000:], noise - len(piece)
            else:
                left -= len(piece)
            if left < 0 or noise < 0:
                give_up("it says more than it may")
            if piece and one == answer:
                sys.stdout.buffer.write(piece)
    sys.stdout.buffer.flush()
except KeyboardInterrupt:
    give_up(130)
if process.returncode:
    sys.exit("\n".join(re.sub(r"[^ -~]", "?", line)[:300] for line in said.decode(errors="replace").splitlines()[-3:]) or f"it ended with {process.returncode}")
'

# One of the servers, for so many seconds and bytes. Nothing of this computer goes along, no agent and no display: a server that was broken into could use them
on() {
    local seconds=$1 bytes=$2 address=$3 sudo=""
    shift 3
    [[ $address == root@* || $address != *@* ]] || sudo="sudo "
    python3 -I -c "$BOUNDED" "$seconds" "$bytes" ssh -a -x -o ConnectTimeout=15 -o ServerAliveInterval=15 -o ServerAliveCountMax=8 -- "$address" "$sudo$*"
}

# --- the keys

# A key pair for the lock of the copies, the half that opens them only locked: it never is on a disk as it is. The password is asked by age itself
make_key() {
    local file=$1 what=$2 identity public
    identity=$("$AGE/age-keygen" 2>/dev/null) && public=$(printf '%s\n' "$identity" | "$AGE/age-keygen" -y) || fail "age can't make a key"
    [[ $public =~ ^age1pq1[0-9a-z]+$ ]] || fail "age made a key that doesn't hold against a quantum computer"

    say "The $what backup key"
    echo "It gets a password. Leave it empty and age makes a long one and shows it once. Write it down, apart from the key: without it no copy opens."
    printf '%s\n' "$identity" | "$AGE/age" -p -o "$file" || fail "the $what key isn't locked"
    chmod 600 "$file" 2>/dev/null || true # A USB stick may know no rights, the password is what protects it
    echo "The same password once more, so it is certain that you have it."
    [[ "$("$AGE/age" -d "$file" | "$AGE/age-keygen" -y)" == "$public" ]] || fail "that isn't its password, no key was made"
    echo "$public" >>"$HERE/backup.pub.part"
}

make_keys() {
    local second=$1 there
    if [[ -s $HERE/backup.pub ]]; then
        [[ -z $second ]] || fail "the backup keys are there already. New ones would leave every copy of before with the old ones: move $HERE away first if you want that"
        return 0
    fi

    [[ -n $second ]] || fail "the first time name a folder for the second key as well, like a USB stick: --second <folder>. With one key a lost password loses every copy"
    [[ -d $second && -w $second ]] || fail "$second isn't a folder to write in"
    there=$(cd "$second" && pwd -P)
    [[ $there/ != "$(cd "$HERE" && pwd -P)"/* ]] || fail "the second key goes to another place than the first one"
    [[ ! -e $there/second.key.age && ! -e $HERE/backup.key.age ]] || fail "$there/second.key.age or $HERE/backup.key.age is there from before, look at it and move it away first"

    # Each gets its name only once both are good: half a pair would lock copies for a key nobody has
    rm -f "$HERE"/*.part "$there/second.key.age.part"
    make_key "$HERE/backup.key.age.part" first
    make_key "$there/second.key.age.part" second
    mv "$there/second.key.age.part" "$there/second.key.age"
    mv "$HERE/backup.key.age.part" "$HERE/backup.key.age"
    mv "$HERE/backup.pub.part" "$HERE/backup.pub"
    echo
    echo "The first key is $HERE/backup.key.age, the second one $there/second.key.age. Take the second one away from this computer, and"
    echo "write both passwords down in another place than the keys. When both keys are lost, every copy is worth nothing."
}

# What each server is told, from the names of all of them and the addresses in alarms. In Python, a table of Bash can't hold it on every computer
plan() {
    python3 -I - "$HERE" "$work" <<'EOF'
import json, os, re, sys
here, work = sys.argv[1:]
servers = [line.split() for line in open(f"{work}/servers")]
pairs = {}                                                        # Whose copy, by whom: the first two that were named and aren't it
for _, name, *_ in servers:
    for taker in [other for _, other, *_ in servers if other != name][:2]:
        pairs[name, taker] = ""

# The addresses the owner wrote stay, also of a pair that isn't one any more
kept, path = [], f"{here}/alarms"
for line in open(path) if os.path.exists(path) else ():
    line = line.removeprefix("# not used now: ")
    found = re.fullmatch(r"(\S+) by (\S+)(?:\s+(\S+))?", line.strip())
    if line.startswith("#") or not line.strip():
        continue
    if not found or found[3] and not re.fullmatch(r"https://[A-Za-z0-9.-]+(:[0-9]{1,5})?/[!-~]*", found[3]):
        sys.exit(f"{path} has a line that can't be read: {line.strip()[:200]}")
    if (found[1], found[2]) in pairs:
        pairs[found[1], found[2]] = found[3] or ""
    elif found[3]:
        kept.append(f"# not used now: {found[1]} by {found[2]} {found[3]}\n")

with open(f"{path}.part", "w") as file:
    file.write("""# An address for each copy, a service like Healthchecks.io gives them: a check with a period of 1 day and a grace of 2 hours. The server that keeps
# the copy calls it when a new one came, and with /fail behind it when something is wrong. A day without a call is the alarm, whatever is broken.
# The service hears nothing but the call, so give the checks names that say nothing to others. Write each address at the end of its line, then
# run restore.sh keys once more.
""")
    file.writelines(f"{name} by {taker} {address}".rstrip() + "\n" for (name, taker), address in pairs.items())
    file.writelines(kept)
os.chmod(f"{path}.part", 0o600)
os.replace(f"{path}.part", path)

keys, publics = open(f"{here}/backup.pub").read(), {name: public for _, name, public, *_ in servers}
for index, (_, taker, *_) in enumerate(servers):
    lines = [f"{name} {publics[name]} {address}".rstrip() + "\n" for (name, by), address in pairs.items() if by == taker]
    takes = "# Whose copies this server keeps, written by restore.sh keys on the computer of the owner. A line `limit <MB>` gives them more room\n" + "".join(lines)
    json.dump({"keys": keys, "takes": takes}, open(f"{work}/{index}.set", "w"))
    print(f"  {taker} keeps the copies of {', '.join(name for name, by in pairs if by == taker) or 'nobody'}")
if len(servers) == 1:
    print("  With one server there is nobody else to keep its copies: restore.sh try brings the newest one to this computer, run it often")
missing = sum(1 for address in pairs.values() if not address)
if missing:
    print(f"\n  {missing} of {len(pairs)} copies have no address that rings when they stop coming. They go into {path}, it says how")
EOF
}

# The lines of the last time: address, name, the key it signs with, its role, and the keys it had before with the moment each was left. A server that is gone keeps
# its line with that as its role, without its keys nothing would prove its copies any more
known() { [[ ! -f $HERE/servers ]] || cat "$HERE/servers"; }

# What one server says of itself, as its line for the list. Whatever another one says about that name stays what it is
meet() {
    local address=$1 name public role before older answer
    [[ $address =~ ^[A-Za-z0-9_][A-Za-z0-9_.@:-]*$ ]] || fail "$address isn't an address for SSH"
    on $SOON 4096 "$address" "$COPIES" who </dev/null >"$work/who" ||
        fail "$address doesn't answer or knows nothing of copies: update it first, nothing was changed$(known | awk -v address="$address" -v me="$0" '$1 == address && $4 != "gone" { print ". When it is gone for good: " me " keys --gone " $2 }')"
    # A server that was broken into may answer anything: it goes into files and commands only when it is a name, a key and a role
    read -r name public role < <(python3 -I - "$work/who" <<'EOF'
import json, re, sys
try:
    who = json.load(open(sys.argv[1]))
    if re.fullmatch(r"(https?://)?([A-Za-z0-9][A-Za-z0-9.-]{0,252}|\[[0-9A-Fa-f:]{2,39}\])(:[0-9]{1,5})?", who["server"]) and re.fullmatch(r"[A-Za-z0-9+/]{59}=", who["public"]):
        print(who["server"], who["public"], who["role"] if who["role"] in ("main", "node") else "-")
except (ValueError, KeyError, TypeError, RecursionError):
    pass
EOF
    ) || fail "$address has no name in a network or no key that signs, install.sh makes one. Nothing was changed"
    ! cut -d' ' -f2 "$work/met" | grep -qxF -- "$name" || fail "$name was named twice"

    # The key a server signs with is what makes its copies its own: another one than last time is a server that was set up again, or somebody else
    # The one of before stays beside it for the copies from before this moment, whoever has it can sign no newer one
    read -r before older < <(known | awk -v name="$name" '$2 == name { print $3, $5 }') || true
    if [[ -n $before && $before != "$public" ]]; then
        printf '\033[33m%s signs with another key than last time.\033[0m When you did not set it up again, somebody else is in it.\n' "$name"
        read -r -p "Type its name to believe the new key: " answer
        [[ $answer == "$name" ]] || fail "nothing was changed"
        older=$before@$(date +%s)${older:+,$older}
    fi
    echo "$address $name $public $role${older:+ $older}" >>"$work/met"
    before=$(known | awk -v address="$address" '$1 == address && $4 != "gone" { print $2 }')
    echo "  $name ($address)$([[ -z $before || $before == "$name" ]] || echo ", the last time it was $before")"
}

keys() {
    local second="" later=false all=true whole=true address name role index=0
    local -a servers=() gone=()

    while [[ $# -gt 0 ]]; do
        case "$1" in
            --second) second="${2:?--second needs a folder}"; shift 2 ;;
            --later) later=true; shift ;;
            --gone) gone+=("${2:?--gone needs the name of a server}"); shift 2 ;;
            -*) fail "unknown option $1" ;;
            *) servers+=("$1"); shift ;;
        esac
    done

    [[ ${#servers[@]} -gt 0 || -s $HERE/servers ]] || fail "name your servers, the main first: $0 keys root@<main> admin@<node> ..."
    for name in ${gone[@]+"${gone[@]}"}; do known | cut -d' ' -f2 | grep -qxF -- "$name" || fail "$name isn't one of your servers: $(known | cut -d' ' -f2 | tr '\n' ' ')"; done

    get_age
    make_keys "$second"

    # The ones that are named first, one of the last time may have another address now. The others of the last time are asked as well: a list that forgets one
    # forgets the key that proves its copies
    say "Servers"
    : >"$work/met"
    for address in ${servers[@]+"${servers[@]}"}; do meet "$address"; done
    while read -r address name _ role _ <&4; do
        [[ $role != gone && " ${gone[*]-} " != *" $name "* ]] || continue
        ! cut -d' ' -f1 "$work/met" | grep -qxF -- "$address" && ! cut -d' ' -f2 "$work/met" | grep -qxF -- "$name" || continue
        meet "$address"
        all=false
    done 4< <(known)

    # In the order they were named, or in the one of the last time with the new ones behind it when not all of them were
    if $all; then
        cp "$work/met" "$work/servers"
    else
        known | awk -v met="$work/met" 'BEGIN { while ((getline line < met) > 0) { split(line, word, " "); lines[word[2]] = line; order[++count] = word[2] } }
            $2 in lines { print lines[$2]; delete lines[$2] } END { for (i = 1; i <= count; i++) if (order[i] in lines) print lines[order[i]] }' >"$work/servers"
    fi
    [[ -s $work/servers ]] || fail "no server is left, nothing was changed"

    # What isn't asked any more, its name is gone or another one has its address
    known | awk -v servers="$work/servers" 'BEGIN { while ((getline line < servers) > 0) { split(line, word, " "); names[word[2]] = 1 } } !($2 in names) { $4 = "gone"; print }' >"$work/gone"
    while read -r _ name _; do echo "  $name isn't asked any more, its copies stay and can still be opened"; done <"$work/gone"

    say "Copies"
    plan
    while read -r address name _ <&4; do
        on $SOON 65536 "$address" "$COPIES" set <"$work/$index.set" || fail "$name doesn't take it. The ones before it have theirs, run this again"
        index=$((index + 1))
    done 4<"$work/servers"
    cat "$work/servers" "$work/gone" >"$HERE/servers.part" && mv "$HERE/servers.part" "$HERE/servers"

    if ! $later; then
        say "First copies"
        while read -r address name _ <&4; do
            on 7200 65536 "$address" systemctl start ansekai-backup.service </dev/null || { whole=false; echo "$name made none, look there at: journalctl -u ansekai-backup"; }
        done 4<"$work/servers"
        while read -r address name _ <&4; do
            on 7200 65536 "$address" systemctl start ansekai-copies.service </dev/null || { whole=false; echo "$name didn't get all of them, look there at: journalctl -u ansekai-copies"; }
        done 4<"$work/servers"
        list || whole=false
    fi

    $whole || fail "the servers know whose copies they keep, but not all copies are there yet: the lines above say why. Run this again once that is mended"
    say "Done"
    echo "Every night each server locks a new copy and the others fetch it. Open one now: $0 try"
}

# --- the copies

# Every copy of every server as they say it, one file for each server in the order of the list. One that is gone isn't asked, the others have its copies
ask_all() {
    local address name role index=0
    [[ -s $HERE/servers ]] || fail "there are no servers yet: $0 keys root@<main> admin@<node> ..."
    while read -r address name _ role _ <&4; do
        : >"$work/$index.list"
        if [[ $role != gone ]] && ! on $SOON 16777216 "$address" "$COPIES" list </dev/null >"$work/$index.list"; then
            echo "$name doesn't answer" >&2
            echo "$name" >>"$work/silent"
        fi
        index=$((index + 1))
    done 4<"$HERE/servers"
}

# The labels whose signature holds with the key this computer knows, as good.json: nothing a server says of a copy counts without that, and of a label only what is
# known and plain goes on from here
check_all() {
    OPENSSL=$(pick_openssl) python3 -I - "$HERE" "$work" <<'EOF'
import itertools, json, os, re, subprocess, sys
here, work = sys.argv[1:]
servers = [line.split() for line in open(f"{here}/servers")]
# The key each server signs with, and the ones it had before: those count for the copies from before they were left
publics, known, good, odd = {}, {}, [], []
for _, name, public, _, *older in servers:
    publics[name] = [(public, 1 << 53), *((key, int(until)) for key, until in (one.split("@") for one in ",".join(older).split(",") if one))]
NUMBERS, WORDS = ("number", "bytes", "database", "postgres", "disk", "memory", "cores"), ("server", "sha256", "system", "arch")

def signed(public, text, signature):
    for ending, data in (("pub", f"-----BEGIN PUBLIC KEY-----\n{public}\n-----END PUBLIC KEY-----\n".encode()), ("text", text.encode()), ("sig", bytes.fromhex(signature))):
        open(f"{work}/check.{ending}", "wb").write(data)
    return subprocess.run([os.environ["OPENSSL"], "pkeyutl", "-verify", "-pubin", "-inkey", f"{work}/check.pub", "-rawin", "-in", f"{work}/check.text", "-sigfile", f"{work}/check.sig"],
                          capture_output=True).returncode == 0

def good_until(name, text, signature):
    # Below which number the key that signed it counts, nothing below 0. The same label comes from two servers, it is checked once
    if (name, text, signature) not in known:
        known[name, text, signature] = next((until for public, until in publics[name] if signed(public, text, signature)), 0)
    return known[name, text, signature]

for index, (address, here_name, *_) in enumerate(servers):
    # More than any server keeps, a list without an end isn't looked through
    for line in itertools.islice(open(f"{work}/{index}.list", errors="replace"), 4000):
        try:
            entry = json.loads(line)
            name, text, signature = entry["server"], entry["copy"], entry["signature"]
            if name not in publics:
                continue
            until = good_until(name, text, signature)
            if not until:
                odd.append(f"{here_name} has a copy of {name} that isn't signed with its key")
                continue
            whole = json.loads(text)
            label = {field: whole[field] for field in NUMBERS + WORDS}
            if (label["server"] != name or not all(type(label[field]) is int and 0 <= label[field] < 1 << 53 for field in NUMBERS) or not all(type(label[field]) is str for field in WORDS)
                    or len(str(label["number"])) != 10 or not re.fullmatch(r"[0-9a-f]{64}", label["sha256"])):
                raise ValueError
        except (ValueError, KeyError, TypeError, AttributeError, RecursionError):
            odd.append(f"{here_name} says something about a copy that can't be read")
            continue
        if label["number"] >= until:
            odd.append(f"{here_name} has a copy of {name} that is signed with a key it had before, and newer than that")
            continue
        good.append({"server": name, "on": here_name, "address": address, "own": name == here_name, "label": label, "text": text, "signature": signature})

# One number is one copy: two of them mean that a server signs different things for different ones
seen = {}
for entry in good:
    if seen.setdefault((entry["server"], entry["label"]["number"]), entry["text"]) != entry["text"]:
        odd.append(f"copy {entry['label']['number']} of {entry['server']} isn't the same everywhere")
json.dump({"good": good, "odd": sorted(set(odd))}, open(f"{work}/good.json", "w"))
EOF
}

list() {
    ask_all
    check_all
    python3 -I - "$HERE" "$work" <<'EOF'
import json, os, re, sys, time
here, work = sys.argv[1:]
servers = [line.split() for line in open(f"{here}/servers")]
answer, now, wrong = json.load(open(f"{work}/good.json")), time.time(), False
silent = open(f"{work}/silent").read().split() if os.path.exists(f"{work}/silent") else []
plain = lambda value: re.sub(r"[^ -~]", "?", str(value))[:60]     # Signed or not, it doesn't get to write on this terminal
alone = sum(1 for _, _, _, role, *_ in servers if role != "gone") == 1

for _, name, _, role, *_ in servers:
    copies = [entry for entry in answer["good"] if entry["server"] == name]
    others = [entry for entry in copies if not entry["own"]]
    print(f"\n\033[1m{name}\033[0m{', gone' if role == 'gone' else ''}")
    if role == "gone" and not copies:
        print(f"  no copies are left, its line in {here}/servers can go")
    elif not others:
        wrong |= not alone or not copies
        print("  \033[31mon no other server\033[0m" + (", the ones it has itself go with it" if copies else ""))
    for place in sorted({entry["on"] for entry in copies}, key=lambda place: place == name):
        there = [entry["label"]["number"] for entry in copies if entry["on"] == place]
        hours = (now - max(there)) / 3600
        late = hours > 26 and place != name and role != "gone"
        wrong |= late
        print(f"  on {'itself' if place == name else place}: {len(there)}, the newest {hours:.0f} hours old{'  LATE' if late else ''}")
    if copies:
        # The number is what try --copy takes
        labels = sorted({entry["label"]["number"]: entry["label"] for entry in copies}.values(), key=lambda label: -label["number"])
        for label in labels[:60]:
            print(f"    {label['number']}  {time.strftime('%Y-%m-%d %H:%M', time.localtime(label['number']))}  {label['bytes'] / 1048576:.1f} MB")
        if len(labels) > 60:
            print(f"    and {len(labels) - 60} older ones")
        label = labels[0]
        print(f"  its machine: {plain(label['system'])}, {plain(label['arch'])}, {label['cores']} cores, {label['memory'] / 2**30:.0f} GB, {label['disk'] / 2**30:.0f} GB of its disk in use,"
              f" PostgreSQL {label['postgres']}")

for line in answer["odd"]:
    print(f"\n\033[31m{line}\033[0m")
if silent:
    print(f"\n\033[31mno answer from {', '.join(silent)}\033[0m")
sys.exit(1 if wrong or answer["odd"] or silent else 0)
EOF
}

# The newest copy of a server, or the one with that number, as number, bytes, hash, version of PostgreSQL, size of the database and the servers that have it,
# others first. Its label and signature are written beside where it goes
pick() {
    python3 -I - "$work" "$1" "$2" "$3" <<'EOF'
import json, sys
work, name, number, into = sys.argv[1:]
copies = [entry for entry in json.load(open(f"{work}/good.json"))["good"] if entry["server"] == name and number in ("", str(entry["label"]["number"]))]
if not copies:
    sys.exit(1)
label = max((entry["label"] for entry in copies), key=lambda label: label["number"])
# The text that was signed is what the file is checked with, two with one number are told by restore.sh list
same = [entry for entry in copies if entry["label"] == label]
open(f"{into}/{label['number']}.json", "w").write(same[0]["text"])
open(f"{into}/{label['number']}.json.sig", "wb").write(bytes.fromhex(same[0]["signature"]))
print(label["number"], label["bytes"], label["sha256"], label["postgres"], label["database"], *[entry["address"] for entry in sorted(same, key=lambda entry: entry["own"])])
EOF
}

# Bring a copy to this computer, into fetched its path. A server that gives something else is left for the next one that has it
fetched=""
fetch() {
    local name=$1 number=$2 bytes=$3 sha=$4 folder=$5 address
    shift 5
    fetched=$folder/$number.age
    [[ ! -f $fetched || "$(hash_of "$fetched")" != "$sha" ]] || return 0
    ((bytes < MOST)) || fail "copy $number of $name says it has $((bytes / 1048576)) MB"

    for address in "$@"; do
        echo "copy $number of $name from $address, $((bytes / 1024)) KB"
        on $((SOON + bytes / SLOWEST)) "$bytes" "$address" "$COPIES" give "$name" "$number" </dev/null >"$fetched.part" || true
        if [[ "$(hash_of "$fetched.part")" == "$sha" ]]; then
            mv "$fetched.part" "$fetched"
            return 0
        fi
        echo "that isn't the copy it signed, the next one is asked" >&2
        rm -f "$fetched.part"
    done
    fail "nobody gave copy $number of $name whole"
}

# The files of a copy, from its tar on stdin: only the ones that are known, only plain files and only so big. What a server that was broken into puts into
# its copy, a link or a path that leaves the folder, never reaches the disk
UNPACK='
import re, shutil, sys, tarfile
into, most = sys.argv[1], int(sys.argv[2])
sizes = [(r"copy\.json", 1 << 16), (r"ansekai\.dump", most), (r"certificates\.tar", 1 << 24), (r"etc/[a-z][a-z.-]{0,40}", 1 << 20)]
with tarfile.open(fileobj=sys.stdin.buffer, mode="r|") as copy:
    for member in copy:
        size = next((size for name, size in sizes if re.fullmatch(name, member.name)), 0)
        if member.isdir() and member.name == "etc":
            continue
        if not size or not member.isreg() or member.size > size:
            sys.exit(f"it holds {member.name[:100]!r}, which is no part of a copy")
        with open(f"{into}/{member.name}", "xb") as file:
            shutil.copyfileobj(copy.extractfile(member), file, 1 << 20)
'

# PostgreSQL for an opened copy: in a container without a network where there is one, else the programs of this computer without a port. Either way what is
# in the copy only runs as a user without rights, a dump of a server that was broken into could start programs as a superuser
container="" engine="" programs="" data=""
pg() {
    if [[ -n $container ]]; then
        "$engine" exec -i "$container" "$@"
    else
        PGHOST=$opened/run "$programs/$1" "${@:2}"
    fi
}

stop_postgres() {
    if [[ -n $container ]]; then
        "$engine" rm -f "$container" >/dev/null 2>&1 || true
    elif [[ -n $programs && -d $data ]]; then
        "$programs/pg_ctl" -D "$data" -m immediate stop >/dev/null 2>&1 || true
    fi
    container="" programs=""
}

start_postgres() {
    local version=$1 candidate
    [[ $version =~ ^[1-9][0-9]$ ]] || fail "the copy doesn't say its version of PostgreSQL"

    for candidate in docker podman; do
        command -v "$candidate" >/dev/null && "$candidate" info >/dev/null 2>&1 || continue
        engine=$candidate
        container=$("$engine" run -d --rm --network none --read-only --cap-drop ALL --security-opt no-new-privileges --user 999:999 --tmpfs /data:uid=999,gid=999,mode=0700 \
            --tmpfs /var/run/postgresql:uid=999,gid=999 --tmpfs /tmp --entrypoint sleep "docker.io/library/postgres:$version" 7200) || { container=""; continue; }
        data=/data/ansekai
        break
    done

    if [[ -z $container ]]; then
        for candidate in "$(pg_config --bindir 2>/dev/null || true)" /usr/lib/postgresql/*/bin /opt/homebrew/opt/postgresql@*/bin /usr/local/opt/postgresql@*/bin; do
            [[ -x $candidate/initdb && -x $candidate/pg_restore ]] || continue
            [[ "$("$candidate/initdb" --version | grep -oE '[0-9]+' | head -1)" -ge $version ]] || continue
            programs=$candidate
        done
        [[ -n $programs ]] || fail "PostgreSQL $version or newer is needed to open it, or Docker or Podman"
        [[ $EUID -ne 0 ]] || fail "PostgreSQL doesn't start as root, run this as yourself"
        mkdir -m 700 "$opened/run"
        data=$opened/data
    fi

    # Only on a socket, in a folder nobody else reaches
    { pg initdb -D "$data" -U postgres --auth=trust --encoding=UTF8 --locale=C &&
        pg pg_ctl -D "$data" -w -l "$data/log" -o "-c listen_addresses='' -c unix_socket_directories='${programs:+$opened/run}${container:+/var/run/postgresql}' -c fsync=off" start &&
        pg createuser -U postgres --login ansekai && pg createdb -U postgres -O ansekai ansekai; } >"$work/postgres" 2>&1 </dev/null || { tail -n 5 "$work/postgres" >&2; fail "PostgreSQL doesn't start"; }
}

# How many rows a table of the opened database has, asked as the user without rights. Nothing when there is no such table
count() {
    pg psql -X -q -tA -U ansekai -d ansekai -v ON_ERROR_STOP=1 -c "SET statement_timeout = '10min'" -c "SELECT count(*) FROM $1" </dev/null 2>/dev/null | grep -xE '[0-9]{1,18}' || true
}

# Open a copy and look whether it is one: the lock, the tar, the label inside, every row of the database, and the key that opens the secrets in it
open_copy() {
    local name=$1 number=$2 bytes=$3 postgres=$4 database=$5 folder=$6 table label value tables last said=""
    [[ -d $folder && -w $folder ]] || fail "$folder isn't a folder to write in"
    local free needed=$(((bytes * 2 + database * 3 / 2) / 1024 + 262144))
    free=$(df -Pk "$folder" | awk 'NR == 2 { print $4 }')
    ((free >= needed)) || fail "$folder has room for $((free / 1024)) MB, the opened copy needs $((needed / 1024)) MB: name a folder of an encrypted disk with --folder"
    opened=$(umask 077 && mktemp -d "$folder/ansekai-try.XXXXXXXXXX")
    mkdir "$opened/etc"

    "$AGE/age" -d -i <(printf '%s\n' "$identity") "$fetched" | (umask 077 && python3 -I -c "$UNPACK" "$opened" "$bytes") || fail "copy $number of $name doesn't open"
    python3 -I -c '
import json, sys
inside = json.load(open(sys.argv[1]))
sys.exit(0 if inside["server"] == sys.argv[2] and inside["number"] == int(sys.argv[3]) else "inside it is another copy than its label says")' "$opened/copy.json" "$name" "$number" || fail "copy $number of $name isn't one"
    for value in ansekai.dump etc/secret.key etc/ansekai.env; do [[ -s $opened/$value ]] || fail "copy $number of $name lacks $value"; done

    start_postgres "$postgres"
    pg pg_restore -U ansekai -d ansekai --no-owner --no-privileges --exit-on-error <"$opened/ansekai.dump" >"$work/restored" 2>&1 || { tail -n 5 "$work/restored" | tr -cd '[:print:]\n' >&2; fail "the database in copy $number of $name doesn't go back"; }

    tables=$(count "pg_tables WHERE schemaname = 'public'")
    [[ -n $tables && $tables -gt 0 ]] || fail "copy $number of $name has no tables"
    said="$tables tables"
    for table in users:accounts games:games players:players player_data:"values of players" storage_files:files schema_migrations:migrations; do
        label=${table#*:}
        value=$(count "public.${table%%:*}")
        [[ -z $value ]] || said="$said, $value $label"
    done

    # The secrets in the database open only with the key that came along
    value=$(pg psql -X -tA -U ansekai -d ansekai -c "SELECT network_secret FROM site_settings LIMIT 1" </dev/null 2>/dev/null | head -c 1000 || true)
    if [[ $value == enc1:* ]]; then
        printf '%s' "$value" | python3 -I -c '
import sys
try:
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM
except ImportError:
    sys.exit(3)
raw = bytes.fromhex(sys.stdin.read().strip()[5:])
AESGCM(bytes.fromhex(open(sys.argv[1]).read().strip())).decrypt(raw[:12], raw[12:], None)' "$opened/etc/secret.key" 2>/dev/null && said="$said. Its secret.key opens the secrets in it" ||
            { [[ $? -eq 3 ]] && said="$said. Whether secret.key fits wasn't tried, this computer has no python3-cryptography"; } || fail "the secret.key in copy $number of $name doesn't open its secrets"
    fi

    last=$(awk -v name="$name" '$2 == name { $1 = ""; $2 = ""; print }' "$HERE/opened" | tail -n 1 | sed 's/^ *//')
    printf '\033[32mgood\033[0m  %s, copy %s: %s\n' "$name" "$number" "$said"
    [[ -z $last ]] || echo "      last time: $last"
    echo "$(date +%s) $name copy $number: $said" >>"$HERE/opened"

    stop_postgres
    if $keep; then
        rm -rf "${opened:?}/run" "${opened:?}/data"
        printf '\n\033[33mIts files lie open in %s:\033[0m the database, every password and every key of that server.\nWhen you are done: rm -rf %s\n' "$opened" "$opened"
        opened=""
    else
        rm -rf "${opened:?}"
        opened=""
    fi
}

try() {
    local copy="" key=$HERE/backup.key.age folder=/dev/shm name found number bytes sha postgres database turn
    local -a names=() rest=()

    while [[ $# -gt 0 ]]; do
        case "$1" in
            --copy) copy="${2:?--copy needs a number}"; shift 2 ;;
            --key) key="${2:?--key needs a file}"; shift 2 ;;
            --folder) folder="${2:?--folder needs a folder}"; shift 2 ;;
            --keep) keep=true; shift ;;
            -*) fail "unknown option $1" ;;
            *) names+=("$1"); shift ;;
        esac
    done

    [[ -s $HERE/servers ]] || fail "there are no servers yet: $0 keys root@<main> admin@<node> ..."
    [[ -s $key ]] || fail "$key is missing, --key names the second backup key"
    [[ -d $folder ]] || fail "this computer has no $folder, name a folder of an encrypted disk with --folder"
    [[ -z $copy || ( $copy =~ ^[0-9]{10}$ && ${#names[@]} -eq 1 ) ]] || fail "--copy takes a number of restore.sh list, with the name of its server"
    folder=$(cd "$folder" && pwd -P)
    touch "$HERE/opened"

    # The main each time, of the nodes the one that was opened longest ago
    if [[ ${#names[@]} -eq 0 ]]; then
        names=("$(awk '$4 == "main" { print $2; exit }' "$HERE/servers")")
        [[ -n ${names[0]} ]] || names=("$(awk '$4 != "gone" { print $2; exit }' "$HERE/servers")")
        turn=$(awk -v main="${names[0]}" 'FILENAME == ARGV[1] { last[$2] = $1; next } $2 != main && $4 != "gone" && (best == "" || last[$2] + 0 < last[best] + 0) { best = $2 } END { print best }' \
            "$HERE/opened" "$HERE/servers")
        [[ -z $turn ]] || names+=("$turn")
    fi
    for name in "${names[@]}"; do cut -d' ' -f2 "$HERE/servers" | grep -qxF -- "$name" || fail "$name isn't one of your servers: $(cut -d' ' -f2 "$HERE/servers" | tr '\n' ' ')"; done

    get_age
    ask_all
    check_all

    # The password once for all of them, the key stays in the memory of this script
    identity=$("$AGE/age" -d "$key") || fail "the backup key doesn't open"

    for name in "${names[@]}"; do
        mkdir -p "$HERE/copies/$name"
        found=$(pick "$name" "$copy" "$HERE/copies/$name") || fail "no server has ${copy:+copy $copy}${copy:-a copy} of $name that is signed as it should be"
        read -r number bytes sha postgres database found <<<"$found"
        read -ra rest <<<"$found"
        fetch "$name" "$number" "$bytes" "$sha" "$HERE/copies/$name" "${rest[@]}"
        open_copy "$name" "$number" "$bytes" "$postgres" "$database" "$folder"

        # The last ones stay here, locked: it is the one place no server reaches
        find "$HERE/copies/$name" -name '[0-9]*.age' | sort -r | tail -n +$((KEEP + 1)) | while read -r found; do rm -f "$found" "${found%.age}.json" "${found%.age}.json.sig"; done
    done
}

[[ $# -ge 1 ]] || { awk 'NR > 1 { if (!/^#/) exit; print }' "$0"; exit 2; }
command -v python3 >/dev/null || fail "python3 is needed"
command=$1
shift
umask 077
mkdir -p "$HERE"
chmod 700 "$HERE"
trap finish EXIT
work=$(mktemp -d)

case "$command" in
    keys) keys "$@" ;;
    list) [[ $# -eq 0 ]] || fail "list takes nothing"; list ;;
    try) try "$@" ;;
    *) fail "unknown command $command" ;;
esac
