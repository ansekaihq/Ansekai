#!/usr/bin/env bash
# The locked copies of your servers, on the computer of the owner and never on a server: it makes the keys that open them, tells each server whose copies
# it keeps, shows where they are, and opens one to prove that it is good
#
#   restore.sh keys [--second <folder>] [--later] root@<main> admin@<node> ...
#                      makes the two backup keys the first time, the second one in another folder like a USB stick, with the list of your servers beside it: that
#                      folder alone opens every copy. Then every server gets their public halves and the names of the servers whose copies it keeps, and makes
#                      its first copy, with --later the night does that.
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
# A machine is gone, and a new and empty one with Debian 13 or Ubuntu 26.04 takes its place. A run that was cut goes on with the same command:
#   restore.sh main <user@new>         the main comes back out of its newest copy. It needs the root key of release-keys.sh
#   restore.sh node <name> <user@new>  a node does
#                      --copy <number> takes an older copy, --sign-out is for a server somebody was in: everybody is signed out, no certificate and no key that
#                      signs copies goes along, and a node joins the network again with new keys and a code of your main. --throw-out when somebody else
#                      plays that server and can't be switched off. --key and --folder like try
#
# A server that lives gets another machine:
#   restore.sh move <name> <user@new> [--now | --hours <number>]
#                      the new machine is prepared while the server runs. Then its rooms end, in 24 hours at most or in that many or --now, it stops for good, and
#                      starts there with everything it had. This computer has to stay on and connected until the end
#   restore.sh move <name> --back      it runs on the old machine again
#   restore.sh move <name> --done      all is well, nothing of it stays on the old machine
#
# Everything is in ~/.ansekai/backup, or in ANSEKAI_BACKUP when it names another folder: backup.key.age (locked with your password), backup.pub, the servers
# with the keys they sign with, alarms, and the last copies in copies/. The servers are asked over SSH as root, or as a user with sudo like admin on AWS.
# A copy that nobody ever opened is no backup: run restore.sh try every week or two.

set -euo pipefail

HERE=${ANSEKAI_BACKUP:-$HOME/.ansekai/backup}
DEPLOY=$(cd "$(dirname "$0")" && pwd)
RELEASE_KEYS=${ANSEKAI_KEYS:-$HOME/.ansekai/release-keys} # The root key of release-keys.sh, its public half says which release is the owner's
AGE=$HERE/age                    # The programs that make keys and open copies, the same version the servers lock with
COPIES=/usr/local/sbin/ansekai-copies
KEEP=8                           # Copies of each server that stay on this computer
LEAST=3                          # So many stay however old they are
FAR=5000                         # Numbers of releases above the last one that is proven. Each release is one, and a main that came back leaves out 1000
OLDEST=$((28 * 24 * 3600))       # Seconds, the others go after that like on the servers
MOST=$((4 * 1024 * 1024 * 1024)) # Bytes, no copy a server takes is that big
SOON=120                         # Seconds a server has for a short answer, the time somebody types a password for SSH is in there
SLOWEST=65536                    # Bytes a second, a server that gives a copy slower than that is left for the next one

say() { printf '\n\033[1m== %s\033[0m\n' "$*"; }
fail() { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

work=""                          # Lists and answers of the servers, nothing secret
opened=""                        # An opened copy, in memory
identity=""                      # The backup key itself, only ever in the memory of this script
keep=false                       # Whether the opened files stay
unfinished=""                    # What somebody has to know when this ends right now: what goes on without it, or what stands still
# One of these has to be known when this run is over, and somebody else ends it: see KEEPER
remember() { printf -v "$1" '%s' "$2"; printf '%s' "$2" >"$work/ends.$1"; }

# After a run, however it ended: nothing of an opened copy stays, and nothing that was started for it
finish() {
    local code=$1 one
    for one in container engine programs data opened unfinished; do
        [[ ! -f $work/ends.$one ]] || printf -v "$one" '%s' "$(cat "$work/ends.$one")"
    done
    [[ -z $unfinished || $code == 0 ]] || printf '\n\033[33m%s\033[0m\n' "$unfinished" >&2 || true
    stop_postgres
    [[ -z $opened ]] || rm -rf "${opened:?}"
    rm -rf "${work:?}"
}

# Ctrl+C reaches every program of this terminal, and Bash may be anywhere then: between the two programs of a pipe it would wait for one that never starts, with
# the open copy in memory, and after a server that was asked it would go on as if that one had said nothing. So a second Bash does the work and has no say in it.
# This one ends it at once, and then looks after what it left
KEEPER='
import os, signal, subprocess, sys, tempfile
bash, script, *command = sys.argv[1:]
signals, run, code, work = (signal.SIGINT, signal.SIGTERM, signal.SIGHUP), None, 0, None

class Ended(Exception):
    pass

def ends(number, _):
    for one in signals:
        signal.signal(one, signal.SIG_IGN)
    raise Ended(128 + number)

try:
    for one in signals:
        signal.signal(one, ends)
    work = tempfile.mkdtemp()
    run = subprocess.Popen([bash, script, *command], env={**os.environ, "ANSEKAI_RUN": work})
    code = run.wait()
    ends(-code, None) if code < 0 else [signal.signal(one, signal.SIG_IGN) for one in signals]
except Ended as why:
    code = why.args[0]
    if run:
        run.kill()
        run.wait()
if work:
    subprocess.run([bash, script, "ended", str(code)], env={**os.environ, "ANSEKAI_RUN": work})
sys.exit(code)
'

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
# an end. What it says there comes only when it fails, the last lines of it. Nothing of either moves the cursor of this terminal or reaches the clipboard behind it, also
# when somebody keeps what this prints with tee or in a file: 9 is where that goes, and ANSEKAI_RAW stands in front of the one call whose bytes go on to another server.
# In Python, macOS has no timeout
BOUNDED='
import os, re, select, stat, subprocess, sys, time
seconds, left, *command = sys.argv[1:]
ending, left, said, noise = time.monotonic() + int(seconds), int(left), b"", 1 << 20
process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
answer, errors = process.stdout.fileno(), process.stderr.fileno()
open_ones, out = [answer, errors], os.fstat(1)
shown = "ANSEKAI_RAW" not in os.environ and (not stat.S_ISREG(out.st_mode) or os.path.samestat(out, os.fstat(9)))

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
                sys.stdout.buffer.write(re.sub(rb"[^ -~\n]", b"?", piece) if shown else piece)
    sys.stdout.buffer.flush()
except KeyboardInterrupt:
    give_up(130)
if process.returncode:
    said = re.sub(rb"\x1b\[[0-9;]*m", b"", said)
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
        # The folder the second key is in already, for the list beside it
        if [[ -n $second && -s $second/second.key.age ]]; then (cd "$second" && pwd -P) >"$HERE/second"; return 0; fi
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
    echo "$there" >"$HERE/second"
    echo
    echo "The first key is $HERE/backup.key.age, the second one $there/second.key.age. Take the second one away from this computer, and"
    echo "write both passwords down in another place than the keys. When both keys are lost, every copy is worth nothing."
}

# The second key is for the day this computer is gone as well. Which servers there are and what proves their copies has to lie beside it then, neither is secret
beside_second() {
    local folder
    folder=$(cat "$HERE/second" 2>/dev/null || true)
    if [[ -n $folder && -s $folder/second.key.age && -w $folder ]]; then
        cp "$HERE/servers" "$HERE/backup.pub" "$folder/"
        echo "The list of your servers is beside the second key as well, in $folder"
    else
        printf '\033[33mPut the list of your servers beside the second key:\033[0m copy %s and %s into its folder. Without them that key finds no copy.\n' "$HERE/servers" "$HERE/backup.pub"
    fi
}

# On a new computer the folder with the second key brings that list
know_servers() {
    local key=$1 folder
    [[ ! -s $HERE/servers ]] || return 0
    [[ $key != "$HERE/backup.key.age" && -s $key ]] ||
        fail "this computer knows no servers yet: $0 keys root@<main> admin@<node> ... makes the copies this needs, while the servers live. When another computer did that, name its key or the second one with --key"
    folder=$(cd "$(dirname "$key")" && pwd -P)
    [[ -s $folder/servers && -s $folder/backup.pub ]] ||
        fail "this computer knows no servers yet, and the files servers and backup.pub aren't beside $key. They are in ~/.ansekai/backup of the computer you had before, put both into $HERE"
    cp "$folder/servers" "$folder/backup.pub" "$HERE/"
    echo "Your servers, as $folder knows them: $(cut -d' ' -f2 "$HERE/servers" | tr '\n' ' ')"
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
    beside_second

    if ! $later; then
        say "First copies"
        while read -r address name _ <&4; do
            on 7200 65536 "$address" systemctl start ansekai-backup.service </dev/null || { whole=false; echo "$name made none, or one without all files of players, look there at: journalctl -u ansekai-backup"; }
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
    [[ -s $HERE/servers ]] || fail "there are no servers yet: $0 keys root@<main> admin@<node> ... On a new computer $0 try --key <the second key> brings the list that lies beside it"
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
# known and plain goes on from here. The copies on this computer are looked at in the same way, they are the only ones once every server is gone
check_all() {
    OPENSSL=$(pick_openssl) python3 -I - "$HERE" "$work" <<'EOF'
import glob, itertools, json, os, re, subprocess, sys, time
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

def lines_here():
    for name in publics:
        folder = f"{here}/copies/{name}"
        for path in sorted(glob.glob(f"{glob.escape(folder)}/[0-9]*.age")):
            try:
                text, signature = open(f"{path[:-4]}.json").read(1 << 20), open(f"{path[:-4]}.json.sig", "rb").read(4096)
            except (OSError, ValueError):
                continue
            yield json.dumps({"server": name, "copy": text, "signature": signature.hex()})

# More than any server keeps, a list without an end isn't looked through
lists = [(address, name, itertools.islice(open(f"{work}/{index}.list", errors="replace"), 4000)) for index, (address, name, *_) in enumerate(servers)]
for address, here_name, lines in [*lists, ("", "this computer", lines_here())]:
    for line in lines:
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
            if re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._+-]{0,63}", str(whole.get("release", ""))):
                label["release"] = whole["release"]
            # Of the files of players only how many packs they are, one of an older release says nothing
            if "files" in whole:
                label |= {field: whole[field] for field in ("packs", "packed") if type(whole[field]) is int and 0 <= whole[field] < 1 << 53}
            if (label["server"] != name or not all(type(label[field]) is int and 0 <= label[field] < 1 << 53 for field in NUMBERS) or not all(type(label[field]) is str for field in WORDS)
                    or len(str(label["number"])) != 10 or not re.fullmatch(r"[0-9a-f]{64}", label["sha256"])):
                raise ValueError
        except (ValueError, KeyError, TypeError, AttributeError, RecursionError):
            odd.append(f"{here_name} says something about a copy that can't be read")
            continue
        if label["number"] >= until:
            odd.append(f"{here_name} has a copy of {name} that is signed with a key it had before, and newer than that")
            continue
        # The newest one is what a server comes back from: whoever has its key could put one in front of every good copy for good
        if label["number"] > time.time() + 600:
            odd.append(f"{here_name} has a copy of {name} from the future, it isn't used. When that is no surprise look at the clock of this computer")
            continue
        lacks = entry.get("lacks")
        good.append({"server": name, "on": here_name, "address": address, "own": name == here_name, "label": label, "text": text, "signature": signature,
                     "lacks": lacks if type(lacks) is int else None})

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
    others = [entry for entry in copies if not entry["own"] and entry["address"]]
    print(f"\n\033[1m{name}\033[0m{', gone' if role == 'gone' else ''}")
    if role == "gone" and not copies:
        print(f"  no copies are left, its line in {here}/servers can go")
    elif not others:
        wrong |= not alone or not copies
        print("  \033[31mon no other server\033[0m" + (", the ones it has itself go with it" if copies else ""))
    for place in sorted({entry["on"] for entry in copies}, key=lambda place: place == name):
        there = [entry["label"]["number"] for entry in copies if entry["on"] == place]
        hours = (now - max(there)) / 3600
        late = hours > 26 and place not in (name, "this computer") and role != "gone"
        wrong |= late
        # The copy that counts is the newest one, and the files of players are half of it
        missing = next((entry["lacks"] for entry in copies if entry["on"] == place and entry["label"]["number"] == max(there)), None)
        wrong |= bool(missing) and place != name
        print(f"  on {'itself' if place == name else place}: {len(there)}, the newest {hours:.0f} hours old{'  LATE' if late else ''}"
              f"{f'  {missing} packs of its files of players are missing' if missing else ''}")
    if copies:
        # The number is what --copy takes, and a server comes back only on a release that isn't older than the one it ran then
        labels = sorted({entry["label"]["number"]: entry["label"] for entry in copies}.values(), key=lambda label: -label["number"])
        for label in labels[:60]:
            print(f"    {label['number']}  {time.strftime('%Y-%m-%d %H:%M', time.localtime(label['number']))}  {label['bytes'] / 1048576:.1f} MB" + (f"  release {label['release']}" if "release" in label else ""))
        if len(labels) > 60:
            print(f"    and {len(labels) - 60} older ones")
        label = labels[0]
        print(f"  its files of players: {label['packed'] / 1048576:.1f} MB in {label['packs']} packs" if "packed" in label else "  its files of players are in no copy, its release is from before that")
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
print(label["number"], label["bytes"], label["sha256"], label["postgres"], label["database"], *[entry["address"] for entry in sorted(same, key=lambda entry: entry["own"]) if entry["address"]])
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
    [[ $# -gt 0 ]] || fail "copy $number of $name on this computer isn't whole any more, and no server has it"
    fail "nobody gave copy $number of $name whole"
}

# The files of a copy, from its tar on stdin: only the ones that are known, only plain files and only so big. What a server that was broken into puts into
# its copy, a link or a path that leaves the folder, never reaches the disk
UNPACK='
import re, shutil, sys, tarfile
into, most = sys.argv[1], int(sys.argv[2])
sizes = [(r"copy\.json", 1 << 16), (r"ansekai\.dump", most), (r"files\.index\.gz", most), (r"certificates\.tar", 1 << 24), (r"etc/[a-z][a-z.-]{0,40}", 1 << 20)]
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
    remember container ""
    remember programs ""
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
    for candidate in container engine programs data; do remember "$candidate" "${!candidate}"; done

    # Only on a socket, in a folder nobody else reaches
    { pg initdb -D "$data" -U postgres --auth=trust --encoding=UTF8 --locale=C &&
        pg pg_ctl -D "$data" -w -l "$data/log" -o "-c listen_addresses='' -c unix_socket_directories='${programs:+$opened/run}${container:+/var/run/postgresql}' -c fsync=off" start &&
        pg createuser -U postgres --login ansekai && pg createdb -U postgres -O ansekai ansekai; } >"$work/postgres" 2>&1 </dev/null || { tail -n 5 "$work/postgres" >&2; fail "PostgreSQL doesn't start"; }
}

# How many rows a table of the opened database has, asked as the user without rights. Nothing when there is no such table
count() {
    pg psql -X -q -tA -U ansekai -d ansekai -v ON_ERROR_STOP=1 -c "SET statement_timeout = '10min'" -c "SELECT count(*) FROM $1" </dev/null 2>/dev/null | grep -xE '[0-9]{1,18}' || true
}

# Take the lock off a copy, in a folder in memory: the tar holds nothing but the files of a copy, and it is the copy its label says
unlock() {
    local name=$1 number=$2 bytes=$3 needed=$4 folder=$5 value free
    [[ -d $folder && -w $folder ]] || fail "$folder isn't a folder to write in"
    free=$(df -Pk "$folder" | awk 'NR == 2 { print $4 }')
    ((free >= needed)) || fail "$folder has room for $((free / 1024)) MB, the opened copy needs $((needed / 1024)) MB: name a folder of an encrypted disk with --folder"
    opened=$(umask 077 && mktemp -d "$folder/ansekai-try.XXXXXXXXXX")
    remember opened "$opened"
    mkdir "$opened/etc"

    "$AGE/age" -d -i <(printf '%s\n' "$identity") "$fetched" | (umask 077 && python3 -I -c "$UNPACK" "$opened" "$bytes") || fail "copy $number of $name doesn't open"
    python3 -I -c '
import json, sys
inside = json.load(open(sys.argv[1]))
sys.exit(0 if inside["server"] == sys.argv[2] and inside["number"] == int(sys.argv[3]) else "inside it is another copy than its label says")' "$opened/copy.json" "$name" "$number" || fail "copy $number of $name isn't one"
    for value in ansekai.dump etc/secret.key etc/ansekai.env; do [[ -s $opened/$value ]] || fail "copy $number of $name lacks $value"; done
}

# Whoever opens a copy to use it takes what there is, for everybody else a copy without its files is none
lacks_files() { $keep || fail "$1"; printf '\033[33m%s\033[0m\n' "$1"; }

# One of the packs with files of players, another one each time: it is the one that was signed, and the index in the copy opens the files in it
try_files() {
    local name=$1 number=$2 one size found
    shift 2
    list_of_files "$name" "$number" "$@" || { [[ $# -eq 0 ]] || lacks_files "nobody gave the list of files of copy $number of $name"
        echo "      without its files of players: those are on the servers alone, this computer keeps the database and the settings"; }
    [[ -s $work/files.list ]] || return 0
    read -r one size < <(python3 -I -c 'import random, sys; print(random.choice(open(sys.argv[1]).read().splitlines()))' "$work/files.list")
    for found in "$@"; do
        printf '%s\n' "$one" | on $((SOON + size / SLOWEST)) "$size" "$found" "$COPIES" give-packs "$name" >"$work/pack" 2>/dev/null || true
        [[ "$(hash_of "$work/pack")" != "$one" ]] || break
    done
    [[ "$(hash_of "$work/pack")" == "$one" ]] || { lacks_files "nobody gave a pack with files of players of $name whole, the database in the copy is good"; return 0; }
    python3 -I - "$opened/files.index.gz" "$work/pack" "$one" "$(wc -l <"$work/files.list")" >"$work/said" <<'EOF' || fail "copy $number of $name: the files of players aren't good"
import gzip, hashlib, json, sys
index, pack, name, packs = sys.argv[1:]
data, count, tried = open(pack, "rb").read(), 0, 0
try:
    from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
except ImportError:
    Cipher = None
try:
    with gzip.open(index, "rb") as lines:
        # No longer and no more than ansekai-copies reads: who was in the server could have written one line without an end
        while line := lines.readline(1 << 22):
            count += 1
            if count > 1 << 20:
                raise ValueError
            _, _, size, _, sha256, parts = json.loads(line)
            # The ones that lie in this pack whole
            if Cipher and tried < 1000 and len(parts) == 1 and parts[0][0] == name:
                _, begin, length, secret = parts[0]
                opened = Cipher(algorithms.AES(bytes.fromhex(secret)), modes.CTR(bytes(16))).decryptor().update(data[begin:begin + length])
                if hashlib.sha256(opened).hexdigest() != sha256:
                    sys.exit("a file of players in it isn't the one it was")
                tried += 1
except (OSError, EOFError, ValueError, TypeError, RecursionError):
    sys.exit("the index of its files of players can't be read")
print(f"{count} files of players in {int(packs)} packs, one pack was opened" + (f" and {tried} files in it are good" if Cipher else ". What is in it wasn't tried, this computer has no python3-cryptography"))
EOF
    rm -f "$work/pack"
    echo "      $(<"$work/said")"
}

# The last ones of every server stay here, locked: it is the one place no server reaches. What is older than any copy on a server goes, but never the newest ones
thin_out() {
    local folder found number
    find "$HERE/copies" -name '[0-9]*.age' | sed 's|/[^/]*$||' | sort -u | while read -r folder; do
        number=0
        find "$folder" -name '[0-9]*.age' | sort -r | while read -r found; do
            number=$((number + 1))
            ((number > KEEP || (number > LEAST && $(date +%s) - $(basename "$found" .age) > OLDEST))) || continue
            rm -f "$found" "${found%.age}.json" "${found%.age}.json.sig"
        done
    done
}

# Open a copy and look whether it is one: the lock, the tar, the label inside, every row of the database, the key that opens the secrets in it, and some of its
# files of players
open_copy() {
    local name=$1 number=$2 bytes=$3 postgres=$4 database=$5 folder=$6 table label value tables last said=""
    shift 6
    unlock "$name" "$number" "$bytes" "$(((bytes * 2 + database * 3 / 2) / 1024 + 262144))" "$folder"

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
    stop_postgres
    printf '\033[32mgood\033[0m  %s, copy %s: %s\n' "$name" "$number" "$said"
    try_files "$name" "$number" "$@"
    [[ -z $last ]] || echo "      last time: $last"
    echo "$(date +%s) $name copy $number: $said" >>"$HERE/opened"

    if $keep; then
        rm -rf "${opened:?}/run" "${opened:?}/data"
        printf '\n\033[33mIts files lie open in %s:\033[0m the database, every password and every key of that server.\nWhen you are done: rm -rf %s\n' "$opened" "$opened"
        remember opened ""
    else
        rm -rf "${opened:?}"
        remember opened ""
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

    know_servers "$key"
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
        found=$(pick "$name" "$copy" "$HERE/copies/$name") || fail "neither a server nor this computer has $([[ -z $copy ]] && echo "a copy" || echo "copy $copy") of $name that is signed as it should be"
        read -r number bytes sha postgres database found <<<"$found"
        read -ra rest <<<"$found"
        fetch "$name" "$number" "$bytes" "$sha" "$HERE/copies/$name" ${rest[@]+"${rest[@]}"}
        open_copy "$name" "$number" "$bytes" "$postgres" "$database" "$folder" ${rest[@]+"${rest[@]}"}
    done
    thin_out
}

# --- bringing a server back

# What takes how long, told once more at the end: the next time somebody has to know how long this takes there may be no time to try it
stage="" since=0
stage() { end_stage; stage=$*; since=$SECONDS; say "$*"; }
end_stage() { [[ -z $stage ]] || printf '  %3d:%02d  %s\n' "$(((SECONDS - since) / 60))" "$(((SECONDS - since) % 60))" "$stage" >>"$work/times"; stage=""; }

# Something only a person knows or may decide. Anything else than the words ends it, and nothing went further than it was
agree() {
    local words=$1 answer
    read -r -p "Type \"$words\" to go on: " answer
    [[ $answer == "$words" ]] || fail "you didn't type it, so nothing more was done. Run the same command again when you want to go on"
}

# restore-here.sh is the half of this that runs on a server: brought there once in a run, and called by root alone
bring() {
    on $SOON 4096 "$1" sh -c "'umask 077; mkdir -p /root/ansekai-restore && cat >/root/ansekai-restore/new.sh && mv /root/ansekai-restore/new.sh /root/ansekai-restore/restore-here.sh'" \
        <"$DEPLOY/scripts/restore-here.sh" || fail "$1 can't be reached over SSH as root, or as a user with sudo that asks for no password. Try: ssh $1"
    # Each step after this is a short connection of its own, and while the machine works there is one every few seconds
    ssh -a -x -o BatchMode=yes -o ConnectTimeout=15 -- "$1" true </dev/null >/dev/null 2>&1 ||
        fail "$1 wants a password for each connection, and this makes hundreds of them. Put your key there first: ssh-copy-id $1. A key that has a password of its own goes into ssh-add. Then run the same command again"
}
here() {
    local seconds=$1 bytes=$2 address=$3
    shift 3
    on "$seconds" "$bytes" "$address" bash /root/ansekai-restore/restore-here.sh "$@"
}

# A field of an answer of a server that is a plain word of the kind that is asked for, nothing when it is anything else
word() {
    python3 -I - "$1" "$2" "$3" <<'EOF'
import json, re, sys
path, names, kind = sys.argv[1:]
kinds = {"id": r"[0-9a-f]{16}", "number": r"[0-9]{1,15}", "name": r"(https?://)?([A-Za-z0-9][A-Za-z0-9.-]{0,252}|\[[0-9A-Fa-f:]{2,39}\])(:[0-9]{1,5})?", "word": r"[a-z]{1,20}", "package": r"ansekai-[0-9A-Za-z][0-9A-Za-z._+-]{0,63}\.tar\.gz", "flag": r"True|False", "network": r"[0-9a-f]{1,64}"}
try:
    value = json.load(open(path))
    for name in names.split("."):
        value = value[name]
    if re.fullmatch(kinds[kind], str(value)):
        print(value)
except (OSError, ValueError, KeyError, TypeError, RecursionError):
    pass
EOF
}

# What a server does by itself, until it ends: its steps come on this terminal as plain text. 1 when it failed, with its last lines. Who ends this meanwhile hears
# what becomes of it there, in the words that come along
watch() {
    local code=0 before=$unfinished
    remember unfinished "${3:-What was begun on $1 goes on there without this computer. Run the same command again, it takes up where that is.}"
    see_it_end "$1" "$2" || code=$?
    remember unfinished "$before"
    return "$code"
}

see_it_end() {
    local address=$1 id=$2 lost=0 gone=0 step="" rooms="" state now told=""
    while :; do
        if here $SOON 262144 "$address" progress "$id" </dev/null >"$work/progress" 2>"$work/lost"; then
            lost=0
        else
            lost=$((lost + 1))
            ((lost < 40)) || fail "$address doesn't answer any more. What it does goes on there without this computer: run the same command again once it answers"
            sleep 5
            continue
        fi
        python3 -I - "$work/progress" >"$work/said" <<'EOF'
import json, re, sys
plain = lambda value: re.sub(r"[^ -~]", "?", str(value))[:300]
try:
    now = json.load(open(sys.argv[1]))
    ended = str(now["exit"]) if re.fullmatch(r"[0-9]{1,3}", str(now["exit"])) else "gone"
    print("running" if now["running"] is True else ended, plain(now["rooms"]).split()[0] if type(now["rooms"]) is int else "-", plain(now["step"]))
    print("\n".join("    " + plain(line) for line in now["lines"][-6:]))
except (ValueError, KeyError, TypeError, IndexError, RecursionError):
    print("gone - an answer that can't be read")
EOF
        read -r state rooms now <"$work/said" || true
        [[ $now == "$step" || -z $now ]] || { step=$now; echo "  $step"; }
        [[ $rooms == "$told" || $rooms == - || $step != "Its rooms end" ]] || { told=$rooms; echo "    $rooms rooms left"; }
        case "$state" in
            running) gone=0 ;;
            0) return 0 ;;
            # Its end is written as the last thing, so one look without it may come in between. Twice the machine went down with it
            gone) gone=$((gone + 1)); ((gone < 3)) || { echo "    it stopped without an end, like with a machine that started again"; return 1; } ;;
            *) tail -n +2 "$work/said"; return 1 ;;
        esac
        sleep 3
    done
}

# Is this machine one to fill, and which run is it in already. What it says of itself is believed as far as it goes: a machine that lies hurts nobody but itself
machine() {
    local new=$1 name=$2 kind=$3 label=$4
    here $SOON 65536 "$new" look </dev/null >"$work/machine" || fail "$new doesn't say what it is, is python3 there?"
    python3 -I - "$work/machine" "$name" "$kind" "$label" <<'EOF'
import json, re, sys, time
path, name, kind, label = sys.argv[1:]
plain = lambda value: re.sub(r"[^ -~]", "?", str(value))[:200]
try:
    it = json.load(open(path))
    old = json.load(open(label)) if label else {}
    postgres = {"debian 13": 17, "ubuntu 26.04": 18}.get(it["system"], 0)
    print(f"  {plain(it['system'])}, {plain(it['arch'])}, {int(it['cores'])} cores, {it['memory'] / 2**30:.1f} GB of memory, {it['free'] / 2**30:.0f} GB free")
    ours = [run for run in (it["filling"], it["filled"]) if isinstance(run, dict) and run.get("name") == name and run.get("kind") == kind]
    wrong = []
    if it["left"] is not None:
        wrong.append(f"{plain((it['left'] or {}).get('name'))} left this machine, it isn't empty. Take another one")
    elif it["filling"] is not None and not ours:
        wrong.append(f"it is half filled with {plain((it['filling'] or {}).get('name'))}. Finish that, or give this machine back to its provider and take an empty one")
    elif it["there"] and not ours:
        wrong.append(f"Ansekai is on it already ({plain(', '.join(it['there']))}). Take an empty machine, nothing on this one was changed")
    if not postgres:
        wrong.append("it needs Debian 13 or Ubuntu 26.04")
    elif postgres < int(old.get("postgres") or 0):
        wrong.append(f"the copy is of PostgreSQL {int(old['postgres'])} and this system has {postgres}: take a machine with {plain(old.get('system'))}")
    if not it["systemd"]:
        wrong.append("it runs no systemd")
    if abs(it["at"] - time.time()) > 60:
        wrong.append(f"its clock is {it['at'] - time.time():+.0f} seconds off this computer. On it: timedatectl set-ntp true, and look at the clock of this computer")
    if not ours:
        # The database once as it comes, once beside its empty place and with its indexes, the files once locked and once open, and the system with a release
        needed = 4 * 2**30 + 3 * int(old.get("database") or 0) + 2 * int(old.get("packed") or 0)
        if it["free"] < needed:
            wrong.append(f"it has {it['free'] / 2**30:.1f} GB free, this needs {needed / 2**30:.1f} GB: take a bigger disk")
        if set(it["ports"]) & {80, 443, 4000, 4001, 4443, 5432}:
            wrong.append(f"another program holds the ports {sorted(set(it['ports']) & {80, 443, 4000, 4001, 4443, 5432})}: stop it, or take an empty machine")
    if it["memory"] < 900 * 2**20:
        wrong.append("it has less than 1 GB of memory, an install doesn't fit")
    if wrong:
        sys.exit("\n".join(wrong))
except (ValueError, KeyError, TypeError, OSError, AttributeError, RecursionError):
    sys.exit("it says something about itself that can't be read")
EOF
}

# Whether somebody outside gets through to the machine. The firewall of a provider closes nearly everything on a new one, and nobody sees that before players
# try: they get no answer while everything on the server is fine
KNOCK='
import concurrent.futures, socket, sys
host, tcp, udp = sys.argv[1:]

def closed(door):
    kind, port = door
    for _ in range(3):
        try:
            with socket.socket(socket.AF_INET, kind) as one:
                one.settimeout(3)
                one.connect((host, int(port)))
                if kind == socket.SOCK_DGRAM:
                    one.send(b"hello")
                if one.recv(100) == b"ansekai":
                    return ""
        except OSError:
            pass
    return port + ("/tcp" if kind == socket.SOCK_STREAM else "/udp")

doors = [(socket.SOCK_STREAM, port) for port in tcp.split(",")] + [(socket.SOCK_DGRAM, port) for port in udp.split(",")]
with concurrent.futures.ThreadPoolExecutor(16) as pool:
    print(" ".join(filter(None, pool.map(closed, doors))))
'
doors() {
    local new=$1 address=$2 other=$3 options=$4 tls=4443 tcp=4001 udp=4002 name value knocking closed="" inside="" try
    while read -r name && read -r value; do
        case "$name" in --tls-port) tls=$value ;; --tcp-port) tcp=$value ;; --udp-port) udp=$value ;; esac
    done < <(grep -A1 -E '^--(tls|tcp|udp)-port$' "$options" | grep -v '^--$' || true)

    # The machine answers as long as this holds the line open
    rm -f "$work/knocked"
    (while [[ -d $work && ! -e $work/knocked ]]; do sleep 1; done) | here 150 4096 "$new" doors "80,443,$tls,$tcp,4006" "$tls,$udp,4004,4006" >"$work/doors" 2>/dev/null &
    knocking=$!
    for try in 1 2 3 4 5 6 7 8 9 10; do ! grep -q ready "$work/doors" || break; sleep 1; done
    closed=$(python3 -I -c "$KNOCK" "$address" "80,443,$tls,$tcp" "$tls,$udp")
    # Gossip and the calls of servers come from the other servers, for this computer they may well be closed
    [[ -z $other ]] || inside=$(printf '%s\n' "$KNOCK" | on 60 4096 "$other" python3 -I - "$address" 4006 4004,4006 2>/dev/null | tr -cd '0-9a-z/ ' || true)
    : >"$work/knocked"
    wait "$knocking" || true

    [[ -z $inside ]] || printf '\033[33mThe other servers don'"'"'t reach it on %s.\033[0m Open that for their addresses in the firewall of the provider, before or after this.\n' "$inside"
    if [[ -n $closed ]]; then
        printf '\033[33mFrom this computer it isn'"'"'t reached on %s.\033[0m\n' "$closed"
        echo "Players would get no answer. Open these ports for everybody in the firewall of the provider, in the panel where you made the machine, and run this again."
        echo "When you know that they are open and only the network you are in now keeps them closed, you can go on."
        agree "go on"
    else
        echo "  it is reached on 80, 443, $tls, $tcp and $udp"
    fi
}

# The settings of a copy as this computer writes them anew: the names that are known, each with a value that can be one. Somebody who was in the old server may
# have written anything there, and install.conf is run as a script by install.sh. What leads somewhere is shown, the owner knows best whether it is his
settings_of() {
    python3 -I - "$opened" "$DEPLOY/ansekai.env.template" "$1" "$2" "$HERE/servers" <<'EOF'
import ipaddress, json, os, re, shlex, shutil, socket, sys, tarfile
opened, template, name, sign_out, servers = sys.argv[1:]
into, left, shown = f"{opened}/new", [], []
os.makedirs(f"{into}/etc", exist_ok=True)
host = r"(?=.{1,253}\Z)([A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?\.)*[A-Za-z0-9]([A-Za-z0-9-]{0,61}[A-Za-z0-9])?"
port, yes = r"[1-9][0-9]{0,4}", r"true|false"
text = lambda path, most=1 << 20: open(path, errors="replace").read(most) if os.path.exists(path) else ""

# install.conf: each line becomes an option
conf = {}
for line in text(f"{opened}/etc/install.conf").splitlines():
    key, equals, value = line.partition("=")
    if equals and re.fullmatch(r"[a-z_]{1,20}", key):
        try:
            words = shlex.split(value)
        except ValueError:
            words = ["", ""]
        conf[key] = words[0] if len(words) == 1 else "" if not words else None
rules = {"domain": host, "docs": host, "game_domain": host, "email": rf"[A-Za-z0-9._%+-]{{1,64}}@{host}", "region": r"[\w .,()&-]{1,64}", "firewall": yes, "cloudflare": yes, "local_certs": yes,
         **{f"{which}_port": port for which in ("panel", "docs", "docs_api", "server", "tls", "tcp", "udp")}}
good = {}
for key, value in conf.items():
    if value == "":
        continue
    if key == "members":
        try:
            good[key] = ",".join(str(ipaddress.ip_network(one, strict=False)) for one in value.split(","))
        except (ValueError, AttributeError):
            left.append(key)
    elif value is not None and key in rules and re.fullmatch(rules[key], value) and (not key.endswith("_port") or int(value) < 65536):
        good[key] = value
    else:
        left.append(key)

# This tool tells the owner to let these names lead to the new machine. One of another server of his would take that one off the internet
def addresses_of(where):
    try:
        return {one[4][0] for one in socket.getaddrinfo(where, None)}
    except (OSError, UnicodeError):
        return set()

bare = lambda one: one.split("://")[-1].split(":")[0].lower()
others = [words for words in map(str.split, open(servers)) if words[1] != name and words[3] != "gone"]
taken, theirs = {bare(words[1]) for words in others}, set().union(*(addresses_of(words[0].split("@")[-1]) for words in others))
for key in ("domain", "docs", "game_domain"):
    if key in good and good[key].lower() != bare(name) and (good[key].lower() in taken or addresses_of(good[key]) & theirs):
        left.append(f"{key} {good.pop(key)}, which leads to another server of yours")

if "domain" not in good or "email" not in good:
    sys.exit("install.conf in the copy names another server of yours as the domain of this one, somebody changed it. Take an older copy with --copy" if any(one.startswith("domain ") for one in left) else
             "install.conf in the copy names no domain or no email, set the machine up by hand with what restore.sh try --keep leaves open")
if name.split("://")[-1].split(":")[0] not in (good["domain"], good.get("game_domain")):
    sys.exit("install.conf in the copy is the one of another server")
options = ["--domain", good["domain"], "--email", good["email"], *(["--docs", good["docs"]] if "docs" in good else ["--no-docs"]), "--region", good.get("region", "Europe")]
for key in ("panel_port", "docs_port", "docs_api_port", "server_port", "tls_port", "tcp_port", "udp_port", "members"):
    options += [f"--{key.replace('_', '-')}", good[key]] if key in good else []
options += ["--no-firewall"] if good.get("firewall") == "false" else []
options += ["--cloudflare", "--game-domain", good["game_domain"]] if good.get("cloudflare") == "true" and "game_domain" in good else []
options += ["--local-certs"] if good.get("local_certs") == "true" else []
open(f"{into}/options", "w").write("".join(f"{option}\n" for option in options))
open(f"{into}/names", "w").write("".join(f"{one}\n" for one in dict.fromkeys(good[key] for key in ("domain", "game_domain", "docs") if key in good)))
shown += [f"{key}: {good[key]}" for key in ("domain", "docs", "game_domain", "email", "region", "members") if key in good]

# ansekai.env: into the template of this computer, with the comments it has. What a machine sets itself is left to install.sh. One that opens something, like
# ANSEKAI_INSECURE_NETWORK or an admin side without its second step, isn't known here: the owner reads that it was left out and sets it again when it is his
own = {"DATABASE_URL", "ANSEKAI_PORT", "ANSEKAI_TLS_PORT", "ANSEKAI_TCP_PORT", "ANSEKAI_UDP_PORT", "ANSEKAI_PUBLIC_URL", "ANSEKAI_NODE_NAME", "ANSEKAI_FRONTEND_SECRET", "ANSEKAI_SETUP_TOKEN", "ANSEKAI_ADDRESS",
       "ANSEKAI_LINK_ADDRESS", "ANSEKAI_STORAGE_PATH", "ANSEKAI_CACHE_PATH"}
lines = open(template).read().replace("@DOMAIN@", good["domain"]).replace("@REGION@", good.get("region", "Europe")).splitlines()
known = {line.split("=", 1)[0].lstrip("#") for line in lines if re.match(r"#?[A-Z][A-Z0-9_]*=", line)}
known |= {"ANSEKAI_COPY_FILES_MB", "ANSEKAI_GOSSIP_PORT", "ANSEKAI_PEER_PORT", "ANSEKAI_WEBTRANSPORT_PORT", "ANSEKAI_SITE_LIMIT", "ANSEKAI_AUTH_LIMIT", "ANSEKAI_ADDRESS_LIMIT", "ANSEKAI_SCYLLA_PORT",
          "ANSEKAI_SCYLLA_KEYSPACE", "ANSEKAI_SCYLLA_REPLICATION", "ANSEKAI_SCYLLA_DATACENTER", "ANSEKAI_LOGIN", "ANSEKAI_PADDLE_API_KEY", "ANSEKAI_PADDLE_WEBHOOK_SECRET",
          "ANSEKAI_PADDLE_CLIENT_TOKEN", "ANSEKAI_PADDLE_USAGE_PRODUCT", "ANSEKAI_PADDLE_SANDBOX_PRICES", "ANSEKAI_PADDLE_PRODUCTION_PRICES", "ANSEKAI_PADDLE_PRICES"}
defaults, values = {line.split("=", 1)[0]: line.split("=", 1)[1] for line in lines if re.match(r"[A-Z][A-Z0-9_]*=", line)}, {}
for line in text(f"{opened}/etc/ansekai.env").splitlines():
    key, equals, value = line.strip().partition("=")
    if not equals or key.startswith("#") or key in own and value in ("", defaults.get(key)):
        continue
    if key in own - {"ANSEKAI_ADDRESS", "ANSEKAI_LINK_ADDRESS", "ANSEKAI_STORAGE_PATH", "ANSEKAI_CACHE_PATH"}:
        continue
    if key not in known - own or len(value) > 2000 or any(ord(letter) < 32 or ord(letter) == 127 for letter in value) or key.endswith("_PORT") and not re.fullmatch(port + "|", value):
        left.append(re.sub(r"[^ -~]", "?", key)[:60])
        continue
    values[key] = value
result = []
for line in lines:
    key = line.split("=", 1)[0].lstrip("#")
    result.append(f"{key}={values.pop(key)}" if re.match(r"#?[A-Z][A-Z0-9_]*=", line) and key in values else line)
result += [f"{key}={value}" for key, value in values.items()]
open(f"{into}/ansekai.env", "w").write("\n".join(result) + "\n")
after = dict(line.split("=", 1) for line in result if re.match(r"[A-Z][A-Z0-9_]*=", line))
open_ones = {"ANSEKAI_REGION", "ANSEKAI_SMTP_HOST", "ANSEKAI_SMTP_USERNAME", "ANSEKAI_MAIL_FROM", "ANSEKAI_MAIL_REPLY_TO", "ANSEKAI_SCYLLA_HOSTS", "ANSEKAI_SES_DOMAIN", "ANSEKAI_SES_QUEUE", "ANSEKAI_PADDLE_ENVIRONMENT"}
shown += [f"{key}: {after[key] if key in open_ones else 'is set'}" for key in after if key not in own and after[key] and after[key] != defaults.get(key)]
if after.get("ANSEKAI_SCYLLA_CA"):
    shown.append("ANSEKAI_SCYLLA_CA names a file that is in no copy: bring it to the new machine before the server needs ScyllaDB")

# The keys. The one that opens the secrets in the database has to stay, whoever has the old database has it as well
secret = text(f"{opened}/etc/secret.key", 200).strip()
if not re.fullmatch(r"[0-9a-f]{64}", secret):
    sys.exit("secret.key in the copy isn't a key, its database can't be used without it")
open(f"{into}/etc/secret.key", "w").write(secret + "\n")
sign = text(f"{opened}/etc/backup-sign.key", 4096)
if sign_out != "true" and re.fullmatch(r"-----BEGIN PRIVATE KEY-----\n[A-Za-z0-9+/=\n]{20,400}-----END PRIVATE KEY-----\n?", sign):
    open(f"{into}/etc/backup-sign.key", "w").write(sign)

# The certificates of its names and nothing else out of the folder of Caddy, no link and no other path
names = set(open(f"{into}/names").read().split())
if sign_out != "true" and os.path.exists(f"{opened}/certificates.tar"):
    try:
        with tarfile.open(f"{opened}/certificates.tar") as tar:
            for count, member in enumerate(tar):
                found = re.fullmatch(r"(?:\./)?certificates/([A-Za-z0-9.-]{1,100})/([A-Za-z0-9.-]{1,253})/([A-Za-z0-9.-]{1,253})\.(crt|key|json)", member.name)
                if count > 10000:
                    break
                if found and member.isreg() and member.size < 1 << 16 and found[2] == found[3] and found[2] in names and ".." not in found[1] and found[1] != ".":
                    folder = f"{into}/certificates/{found[1]}/{found[2]}"
                    os.makedirs(folder, exist_ok=True)
                    with open(f"{folder}/{found[3]}.{found[4]}", "wb") as file:
                        shutil.copyfileobj(tar.extractfile(member), file)
    except (tarfile.TarError, OSError, EOFError):
        left.append("certificates.tar")

plain = lambda value: re.sub(r"[\x00-\x1f\x7f-\x9f]", "?", str(value))[:200]
print("Its settings. Look through them: when somebody was in the old server, what leads somewhere may be his")
print("".join(f"  {plain(line)}\n" for line in shown), end="")
if left:
    print(f"\033[33mNot taken over, these aren't known or have a value they can't have:\033[0m {plain(', '.join(left))}")
EOF
}
settings_sum() { cat "$opened/new/options" "$opened/new/ansekai.env" >"$opened/sum" && hash_of "$opened/sum"; }

# The newest release one of these servers has, checked with the root key on this computer: a server that was broken into gives an old one or none, and nothing
# of what it says counts without the signature. Only the first so many of them may give it, the others say which release keys were stopped: who has one of those
# in the server that moves wouldn't tell. Of a release before the one the server ran nothing starts on its database. What proves it goes into release.new, its
# number into proven, and a newer release that another server has into newer
release="" package="" proven="" newer=""
pick_release() {
    local least=$1 givers=$2 index=0 address
    shift 2
    [[ -s $RELEASE_KEYS/root.pub ]] || fail "$RELEASE_KEYS/root.pub isn't there, it proves which release is yours. It is on the computer or the stick where release-keys.sh made the root key: copy the folder here, or name it with ANSEKAI_KEYS"
    rm -rf "${work:?}/releases" "${work:?}/release.new"
    mkdir -p "$work/releases" "$work/release.new" "$HERE/releases"
    for address in "$@"; do
        on $SOON 1048576 "$address" "$COPIES" release </dev/null >"$work/releases/$index" 2>/dev/null || rm -f "$work/releases/$index"
        index=$((index + 1))
    done
    OPENSSL=$(pick_openssl) python3 -I - "$work/releases" "$RELEASE_KEYS/root.pub" "$work/release.new" "$least" "$work/machine" "$givers" >"$work/release" <<'EOF' || fail "no server that answers has a release that can be used: $(tail -n 1 "$work/release"). Nothing was changed"
import json, os, re, subprocess, sys
folder, root, into, least, machine, givers = sys.argv[1:]

def signed(public, text, signature):
    for ending, data in (("pub", public), ("text", text), ("sig", signature)):
        open(f"{folder}/check.{ending}", "wb").write(data)
    return subprocess.run([os.environ["OPENSSL"], "pkeyutl", "-verify", "-pubin", "-inkey", f"{folder}/check.pub", "-rawin", "-in", f"{folder}/check.text", "-sigfile", f"{folder}/check.sig"],
                          capture_output=True).returncode == 0

whole = lambda value: type(value) is int and 0 <= value < 1 << 53
found, lists, why = [], [], "none of them gave one"
for name in sorted(os.listdir(folder)):
    if not name.isdigit():
        continue
    try:
        said = json.load(open(f"{folder}/{name}"))
        keys, keys_signature = said["keys"].encode(), bytes.fromhex(said["keysSignature"])
        if not signed(open(root, "rb").read(), keys, keys_signature):
            why = "the list of release keys of one isn't signed by your root key"
            continue
        if whole(json.loads(keys).get("sequence")):
            lists.append((json.loads(keys), keys, keys_signature))
        manifest, signature = said["manifest"].encode(), bytes.fromhex(said["signature"])
        found.append((json.loads(manifest), manifest, signature, int(name), said["bytes"]))
    except (OSError, ValueError, KeyError, TypeError, AttributeError, RecursionError):
        why = "one says something that can't be read"
# A key that was stopped is stopped in the newest list, whoever still has an older one
newest = max(lists, key=lambda entry: entry[0]["sequence"], default=None)
if not newest:
    sys.exit(print(why) or 1)
public = {key["id"]: key["public"] for key in newest[0]["keys"] if key["id"] not in newest[0].get("revoked", [])}
arch, best, newer = json.load(open(machine))["arch"], None, None
for manifest, text, signature, index, size in found:
    version = manifest.get("version")
    if manifest.get("key") not in public or not signed(f"-----BEGIN PUBLIC KEY-----\n{public[manifest['key']]}\n-----END PUBLIC KEY-----\n".encode(), text, signature):
        why = "the release of one isn't signed by a key of the list"
    elif not (whole(manifest.get("sequence")) and isinstance(version, str) and re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._+-]{0,63}", version) and ".." not in version
              and manifest.get("package") == f"ansekai-{version}.tar.gz" and re.fullmatch(r"[0-9a-f]{64}", str(manifest.get("sha256"))) and whole(size) and 0 < size <= 1 << 30):
        why = "the release of one isn't one"
    elif manifest.get("arch") != arch:
        why = f"their releases are for {re.sub(r'[^0-9a-z_]', '?', str(manifest.get('arch')))[:20]} and the new machine is {re.sub(r'[^0-9a-z_]', '?', str(arch))[:20]}, take one of the same kind as the old one"
    elif index >= int(givers):
        newer = manifest if newer is None or manifest["sequence"] > newer["sequence"] else newer
    elif version < least:
        why = (f"release {version} is older than {least}, the one the server ran when this copy was made, and it can't read that database. Two ways go on: an older copy, `restore.sh list` shows the release of "
               "each and --copy takes its number. Or bring the newer release to a server that lives first")
    elif best is None or manifest["sequence"] > best[0]["sequence"]:
        best = (manifest, text, signature, index, size)
if best is None:
    sys.exit(print(why) or 1)
manifest, text, signature, index, size = best
for name, data in (("release.json", text), ("release.json.sig", signature), ("release-keys.json", newest[1]), ("release-keys.json.sig", newest[2]), ("root.pub", open(root, "rb").read())):
    open(f"{into}/{name}", "wb").write(data)
print(index, manifest["package"], manifest["sha256"], size, manifest["version"], manifest["sequence"], newer["version"] if newer and newer["sequence"] > manifest["sequence"] else "")
EOF
    read -r index package version proven newer < <(cut -d' ' -f1,2,5,6,7 "$work/release") || true
    shift "$index"
    package="$1 $package"
    echo "  release $version, number $proven"
}

# The package of the release that was picked, into release its path. It stays here, the next server takes the same
get_package() {
    local address name sha size
    read -r address name <<<"$package"
    read -r _ _ sha size _ <"$work/release"
    release=$HERE/releases/$name
    if [[ ! -f $release || "$(hash_of "$release")" != "$sha" ]]; then
        echo "  its package comes from $address, $((size / 1048576)) MB"
        on $((SOON + size / SLOWEST)) "$size" "$address" "$COPIES" package </dev/null >"$release.part" || true
        [[ "$(hash_of "$release.part")" == "$sha" ]] || { rm -f "$release.part"; fail "the package from $address broke on the way. Run the same command again, it goes on here"; }
        mv "$release.part" "$release"
    fi
    # Two stay
    find "$HERE/releases" -name 'ansekai-*.tar.gz' | sort -r | tail -n +3 | while read -r name; do rm -f "$name"; done
}

# What the other servers know: which of them hears the server that is brought back, who was taken out, the highest number of a main. None of them alone is
# believed: one that was broken into could keep the owner from bringing his site back
others() {
    local without=$1 index=0 address name role
    rm -rf "${work:?}/network"
    mkdir "$work/network"
    while read -r address name _ role _ <&4; do
        if [[ $role != gone && $name != "$without" ]]; then
            on $SOON 1048576 "$address" "$COPIES" network </dev/null >"$work/network/$index" 2>/dev/null || { rm -f "$work/network/$index"; echo "$name" >>"$work/network/silent"; }
            echo "$index $name" >>"$work/network/names"
        fi
        index=$((index + 1))
    done 4<"$HERE/servers"
}

# hearing: the servers that hear it right now. known: the highest number of a main, the highest release, and when it was heard last. network: which one they are in.
# out: who was taken out, by whom. A number that can't be is left out and its server named, each of them would keep a main from ever starting: a number of a main
# counts with the paper the root key signed for it, a release only some above the one that was proven, and nobody heard anything after now
from_others() {
    OPENSSL=$(pick_openssl) python3 -I - "$work/network" "$RELEASE_KEYS/root.pub" "$FAR" "$@" <<'EOF'
import json, os, re, subprocess, sys, time
folder, root, far, what, name, proven = (sys.argv[1:] + ["0"])[:6]
NAME = r"(https?://)?([A-Za-z0-9][A-Za-z0-9.-]{0,252}|\[[0-9A-Fa-f:]{2,39}\])(:[0-9]{1,5})?"
names = dict(line.split() for line in open(f"{folder}/names")) if os.path.exists(f"{folder}/names") else {}
hearing, heard, number, release, out, networks = [], 0, 1, 0, {}, []
whole = lambda value: value if type(value) is int and 0 <= value < 1 << 53 else 0

def believed(who, about, value, most):
    if value <= most:
        return value
    if what == "known":
        print(f"\033[33m{who} says something about {about} that can't be, so that was left out.\033[0m Look whether somebody is in it", file=sys.stderr)
    return 0

def signed_number(office):
    paper = office.get("paper") if isinstance(office, dict) else None
    if what != "known" or not isinstance(paper, dict) or not os.path.exists(root):
        return 1
    try:
        with open(f"{folder}/paper", "w") as body, open(f"{folder}/paper.sig", "wb") as signature:
            body.write(paper["body"])
            signature.write(bytes.fromhex(paper["signature"]))
        good = subprocess.run([os.environ["OPENSSL"], "pkeyutl", "-verify", "-pubin", "-inkey", root, "-rawin", "-in", f"{folder}/paper", "-sigfile", f"{folder}/paper.sig"], capture_output=True)
        return whole(json.loads(paper["body"])["number"]) if good.returncode == 0 else 1
    except (OSError, ValueError, KeyError, TypeError, RecursionError):
        return 1

for index, who in names.items():
    try:
        said = json.load(open(f"{folder}/{index}"))
        for member in said.get("members", []):
            if member.get("name") == name:
                # A server that stands still knows nothing of now
                alive = member.get("alive") is True and said.get("runs") is True
                hearing += [who] if alive else []
                last = whole(said.get("now")) if alive else min(whole(member.get("heard")), whole(said.get("now")))
                heard = max(heard, min(believed(who, "when it heard that server", last, time.time() + 600), int(time.time())))
        office = said.get("office")
        number = max(number, believed(who, "the number of the main", whole(office.get("number")) if isinstance(office, dict) else 0, signed_number(office)))
        release = max(release, believed(who, "the release it knows", whole(said.get("release")), int(proven or 0) + int(far)))
        networks += re.findall(r"\A[0-9a-f]{1,64}\Z", str(said.get("network")))
        for one in said.get("out", []):
            if isinstance(one, str) and re.fullmatch(NAME, one):
                out.setdefault(one, []).append(who)
    except (OSError, ValueError, AttributeError, TypeError, RecursionError):
        continue
if what == "hearing":
    print(*hearing)
elif what == "known":
    print(number, release, heard)
elif what == "network":
    # What most of them say
    print(max(sorted(networks), key=networks.count, default=""))
else:
    print("".join(f"{one} {','.join(by)}\n" for one, by in sorted(out.items())), end="")
EOF
}

# Two machines that are one server would each take the saves of players and the money of customers. Nothing here can switch the old one off, so its silence is
# looked for from every side, and the owner says what only he can know. Looked for once more right before the new one starts, that may be days later
without=" "
is_off() {
    local name=$1 address=$2 new=$3 throw_out=$4 kind=$5 ask=$6 hearing try who
    # The new machine may have the address of the old one by now, and answers for the server itself once that is installed
    if [[ -n $address && "$(address_of "$address" 2>/dev/null || true)" != "$(address_of "$new")" ]] && on 40 4096 "$address" "$COPIES" who </dev/null >"$work/old" 2>/dev/null && [[ $(word "$work/old" server name) == "$name" ]]; then
        fail "the old machine answers at $address. $([[ $kind == main ]] && echo "A main can't move while it runs. Switch" || echo "When its server is fine, move it: $0 move $name $new. When it is broken, switch") the machine off in the panel of its provider and run this again"
    fi
    for try in 1 2; do
        others "$name"
        hearing=$(from_others hearing "$name")
        [[ -n $hearing && $try == 1 ]] || break
        echo "  $hearing: still hears $name. Once more in half a minute"
        sleep 30
    done
    [[ ! -s $work/network/silent ]] || echo "  no answer from $(tr '\n' ' ' <"$work/network/silent"), so nobody asked there"
    if [[ $hearing == *" "* && $throw_out == false ]]; then
        fail "$name runs: $hearing hear it. Switch its machine off in the panel of its provider and run this again. When somebody else plays it and you can't switch him off, add --throw-out"
    fi
    for who in $hearing; do
        [[ $without != *" $who "* ]] || continue
        printf '\033[33m%s says that it hears %s.\033[0m One server may be wrong, or lie when somebody is in it.\n' "$who" "$name"
        agree "without $who"
        without+="$who "
    done
    [[ $ask == true ]] || return 0
    echo "Is the old machine switched off in the panel of its provider, and will it stay off? If it runs, players save on two servers and one of the two is lost."
    agree "it is off"
}

# What a server needs of the open copy and of this computer, sent in one piece. Nothing of it was written by the server but the database and the index of its
# files, and those two are only ever read as data
hand_over() {
    local new=$1 id=$2 number=$3 name=$4 file
    for file in ansekai.dump files.index.gz; do [[ ! -f $opened/$file ]] || mv "$opened/$file" "$opened/new/$file"; done
    [[ ! -f $work/files.list ]] || cp "$work/files.list" "$opened/new/files.list"
    [[ ! -s $HERE/backup.pub ]] || cp "$HERE/backup.pub" "$opened/new/backup.pub"
    cp "$DEPLOY/release.sh" "$opened/new/release.sh"
    rm -f "$opened/new/names"
    python3 -I -c '
import sys, tarfile
with tarfile.open(fileobj=sys.stdout.buffer, mode="w|") as tar:
    tar.add(sys.argv[1], arcname=".")' "$opened/new" | here 7200 4096 "$new" begin "$id" || fail "$new didn't take copy $number of $name whole. Run the same command again"
}

# The package and the packs, what is there from a run that was cut isn't sent again
send_release() { here 7200 4096 "$1" package "$2" <"$release" || fail "the release didn't reach $1 whole. Run the same command again, it goes on here"; }

send_files() {
    local new=$1 id=$2 name=$3 source size before="" lost
    shift 3
    while :; do
        here $SOON 16777216 "$new" lacks "$id" </dev/null >"$work/lacks" || fail "$new doesn't say which files it lacks. Run the same command again"
        [[ -s $work/lacks ]] || return 0
        # Once around without anything new: nobody has the rest
        [[ $(hash_of "$work/lacks") != "$before" ]] || break
        before=$(hash_of "$work/lacks")
        for source in "$@"; do
            here $SOON 16777216 "$new" lacks "$id" </dev/null >"$work/lacks" || fail "$new doesn't say which files it lacks. Run the same command again"
            [[ -s $work/lacks ]] || return 0
            size=$(awk '$2 ~ /^[0-9]+$/ { sum += $2 } END { printf "%d", sum }' "$work/lacks")
            echo "  $((size / 1048576)) MB of files of players from $source, over this computer"
            cut -d' ' -f1 "$work/lacks" | ANSEKAI_RAW=yes on $((SOON + size / SLOWEST)) "$size" "$source" "$COPIES" give-packs "$name" | here $((SOON + size / SLOWEST)) 4096 "$new" packs "$id" || true
        done
    done
    lost=$(wc -l <"$work/lacks" | tr -d ' ')
    printf '\033[33mNo server has %s of the packs with its files of players.\033[0m The files in them are lost, everything else comes back.\n' "$lost"
    echo "When a server that keeps copies is only away for the moment, stop here, wait for it and run the same command again."
    agree "without them"
}

# The newest copy of a server, or the one with that number, open in memory with everything the new machine needs. Its number, when it was made and the servers
# that have it stay in picked
picked=() version=""
take_copy() {
    local name=$1 number=$2 key=$3 folder=$4 found
    mkdir -p "$HERE/copies/$name"
    found=$(pick "$name" "$number" "$HERE/copies/$name") || fail "$(no_copy "$name" "$number")"
    read -ra picked <<<"$found"
    version=$(release_of "$HERE/copies/$name/${picked[0]}.json")
    fetch "$name" "${picked[0]}" "${picked[1]}" "${picked[2]}" "$HERE/copies/$name" ${picked[5]+"${picked[@]:5}"}
    if ! list_of_files "$name" "${picked[0]}" ${picked[5]+"${picked[@]:5}"}; then
        [[ ! -e $HERE/moves/$name ]] || fail "$name doesn't give the list of its files of players, so it can't leave its machine. Run the same command again"
        printf '\033[33mNobody has the list of its files of players any more.\033[0m Those files are lost then, everything else comes back.\n'
        echo "When a server that keeps copies is only away for the moment, stop here, wait for it and run the same command again."
        agree "without them"
    fi
    [[ -n $identity ]] || { say "The password of the backup key"; identity=$("$AGE/age" -d "$key") || fail "the backup key doesn't open. The second key opens it as well: --key <file>"; }
    unlock "$name" "${picked[0]}" "${picked[1]}" $(((picked[1] * 3) / 1024 + 65536)) "$folder"
    thin_out
}
no_copy() { echo "neither a server nor this computer has $([[ -z $2 ]] && echo "a copy" || echo "copy $2") of $1 that is signed as it should be: $0 list shows what there is"; }
# The release a server ran when it made a copy, out of its label
release_of() { python3 -I -c 'import json, re, sys; found = str(json.load(open(sys.argv[1])).get("release", "")); print(found if re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._+-]{0,63}", found) else "")' "$1"; }

# The packs that belong to a copy, as it was signed, 1 when nobody has that list. Who signed it may be in the server: only names and sizes go on from here
list_of_files() {
    local name=$1 number=$2 want address
    shift 2
    rm -f "$work/files.list"
    want=$(python3 -I -c 'import json, re, sys; found = str(json.load(open(sys.argv[1])).get("files", "")); print(found if re.fullmatch(r"[0-9a-f]{64}", found) else "")' "$HERE/copies/$name/$number.json")
    [[ -n $want ]] || { echo "  it has no files of players, its server ran an older release"; return 0; }
    for address in "$@"; do
        on $SOON 16777216 "$address" "$COPIES" give-files "$name" "$number" </dev/null >"$work/files.part" 2>/dev/null || true
        if [[ "$(hash_of "$work/files.part")" == "$want" ]]; then
            python3 -I -c '
import re, sys
lines = open(sys.argv[1], errors="replace").read().splitlines()
sys.exit(0 if all(re.fullmatch(r"[0-9a-f]{64} [1-9][0-9]{0,8}", line) for line in lines) else 1)' "$work/files.part" || fail "the list of files of copy $number of $name can't be read"
            mv "$work/files.part" "$work/files.list"
            return 0
        fi
    done
    return 1
}

when() { python3 -I -c 'import sys, time; print(time.strftime("%Y-%m-%d %H:%M", time.localtime(int(sys.argv[1]))))' "$1"; }
new_id() { python3 -I -c 'import secrets; print(secrets.token_hex(8))'; }
# Where an address for SSH leads, as an IP of v4
address_of() { python3 -I -c 'import socket, sys; print(socket.getaddrinfo(sys.argv[1].split("@")[-1], None, socket.AF_INET)[0][4][0])' "$1" 2>/dev/null || fail "$1 leads to no address"; }

write_run() {
    # id kind name address copy signOut heardAt network, and who is out on stdin
    python3 -I -c '
import json, sys, time
into, id, kind, name, address, copy, sign_out, heard, network = sys.argv[1:]
out = sys.stdin.read().split()
json.dump({"id": id, "kind": kind, "name": name, "network": network, "address": address, "copy": int(copy), "copyAt": int(copy), "out": out, "signOut": sign_out == "true", "heardAt": int(heard) or None,
           "at": int(time.time())}, open(into, "w"))' "$opened/new/restore.json" "$@"
}

# Whether the names of a server lead to its new machine, asked until they do. Everything else runs already, so this may be left at any point
names_lead() {
    python3 -I - "$@" <<'EOF'
import socket, sys
address, *names = sys.argv[1:]
for name in names:
    try:
        found = {one[4][0] for one in socket.getaddrinfo(name, None)}
    except OSError:
        found = set()
    if found != {address}:
        print(f"{name} leads to {', '.join(sorted(found)) or 'nowhere'}", end="  ")
EOF
}
# The names of a server that lead to its machine itself, and with "behind" the ones that lead to Cloudflare in front of it
names_of() {
    python3 -I - "$work/machine" "$1" "${2:-}" <<'EOF'
import json, re, sys
path, name, behind = sys.argv[1:]
said = json.load(open(path))
names, proxied = ([one for one in map(str, said.get(kind) or []) if re.fullmatch(r"[A-Za-z0-9.-]{1,253}", one)] for kind in ("names", "behind"))
print(*(proxied if behind else dict.fromkeys(one for one in [name.split("://")[-1].split(":")[0], *names] if one not in proxied)), sep="\n")
EOF
}

wait_for_names() {
    local address=$1 left="" told=0
    shift
    echo "Change these at the provider of your domain, like in the DNS of Cloudflare with the grey cloud, not proxied:"
    printf '  %-40s A  '"$address"'\n' "$@"
    echo "Take an AAAA record of these names away when there is one. The server runs already, players and the other servers find it as soon as the names lead to it."
    echo "This waits for that. Ctrl+C stops only the waiting: run the same command again for the rest."
    while :; do
        left=$(names_lead "$address" "$@")
        [[ -n $left ]] || { echo "  they lead to $address"; return 0; }
        ((told % 6 != 0)) || echo "  not yet: $left"
        told=$((told + 1))
        sleep 10
    done
}

# Caddy asks for a certificate less and less often while it fails. Once the name leads here a start tries at once
certificate() {
    local new=$1 name=$2 address=$3 port=$4 try
    for try in 1 2 3 4 5 6 7 8 9 10 11 12; do
        # The game ports take the one Caddy has, without waiting for their timer
        ((try == 1)) || on $SOON 4096 "$new" systemctl start ansekai-certs.service </dev/null 2>/dev/null || true
        if python3 -I -c '
import socket, ssl, sys
name, address, port = sys.argv[1:]
with socket.create_connection((address, int(port)), 5) as line, ssl.create_default_context().wrap_socket(line, server_hostname=name):
    pass' "$name" "$address" "$port" 2>/dev/null; then
            on $SOON 4096 "$new" systemctl start ansekai-certs.service </dev/null 2>/dev/null || true
            echo "  its certificate is good"
            return 0
        fi
        ((try != 1)) || on $SOON 4096 "$new" systemctl restart caddy </dev/null || true
        sleep 10
    done
    echo "  it has no certificate this computer believes yet. Caddy goes on trying, look on the machine at: journalctl -u caddy"
}

# The others find a server that moved by its name, and open their firewall for it by themselves. The firewall of a provider in front of them doesn't hear of that
heard_there() {
    local name=$1 address=$2 try hearing=""
    for try in 1 2 3 4 5 6 7 8 9 10 11 12; do
        others "$name"
        hearing=$(from_others hearing "$name")
        [[ -z $hearing ]] || break
        ((try == 12)) || sleep 15
    done
    if [[ -n $hearing ]]; then
        echo "  $hearing: hears it"
    else
        printf '\033[33mNo other server hears it yet.\033[0m The firewall of a provider in front of them may know only the old address.\n'
    fi
    echo "  Where such a firewall lets only your servers into 4004/udp, 4006/tcp and 4006/udp, like a security group of Amazon EC2, put $address in place of the old address"
    echo "  on every other server, and the addresses of the others into the one of this machine."
}

# The server runs on its new machine: this computer and the others get to know that, and its copies go on
settle() {
    local name=$1 new=$2 id=$3 public address index=0 taker who role proxied port=""
    local -a names=()
    here $SOON 262144 "$new" progress "$id" </dev/null >"$work/came" || fail "$new doesn't answer. The server runs there, run the same command again for the rest"

    # The key it signs its copies with is the one of before, a new one when somebody was in the old server
    on $SOON 4096 "$new" "$COPIES" who </dev/null >"$work/who" || fail "$new doesn't say who it is. The server runs there, run the same command again for the rest"
    [[ $(word "$work/who" server name) == "$name" ]] || fail "$new says that it is another server than $name"
    public=$(python3 -I -c 'import json, re, sys; found = json.load(open(sys.argv[1])).get("public", ""); print(found if re.fullmatch(r"[A-Za-z0-9+/]{59}=", found) else "")' "$work/who")
    [[ -n $public ]] || fail "$new has no key that signs its copies, install.sh makes one there"
    role=$(word "$work/who" role word)
    awk -v name="$name" -v address="$new" -v public="$public" -v role="${role:--}" -v now="$(date +%s)" \
        '$2 == name { if ($3 != public) $5 = $3 "@" now ($5 == "" ? "" : "," $5); $1 = address; $3 = public; $4 = role } { print }' \
        "$HERE/servers" >"$HERE/servers.part" && mv "$HERE/servers.part" "$HERE/servers"

    stage "Its name"
    address=$(address_of "$new")
    here $SOON 65536 "$new" look </dev/null >"$work/machine" || fail "$new doesn't answer. The server runs there, run the same command again for the rest"
    while read -r who; do names+=("$who"); done < <(names_of "$name")
    [[ ${#names[@]} -gt 0 && -n ${names[0]} ]] || fail "$new has no name in its settings that leads to it"
    proxied=$(names_of "$name" behind | tr '\n' ' ')
    if [[ -n ${proxied// /} ]]; then
        echo "In Cloudflare these lead to $address from now on, proxied like before. That can't be seen from here: ${proxied% }"
        # 443 lets only Cloudflare in there, the game ports have the same certificate
        port=$(word "$work/machine" tls number)
    fi
    wait_for_names "$address" "${names[@]}"
    certificate "$new" "${names[0]}" "$address" "${port:-443}"

    if [[ $(word "$work/machine" joins flag) != True ]] || join_again "$name" "$new" "$id"; then
        stage "The other servers"
        heard_there "$name" "$address"
    fi

    stage "Its copies"
    # Who keeps whose copies stays as it was, the new machine hears it like the old one did
    awk '$4 != "gone"' "$HERE/servers" >"$work/servers"
    plan >/dev/null
    while read -r _ who _ <&4; do
        if [[ $who == "$name" ]]; then
            on $SOON 65536 "$new" "$COPIES" set <"$work/$index.set" && on 7200 65536 "$new" systemctl start ansekai-copies.service </dev/null ||
                echo "  it doesn't have the copies it keeps for others yet, it tries again every hour. Look there at: journalctl -u ansekai-copies"
        fi
        index=$((index + 1))
    done 4<"$work/servers"
    if on 7200 65536 "$new" systemctl start ansekai-backup.service </dev/null; then
        # The first two that aren't it keep its copies, like plan says
        while read -r taker who <&4; do
            on 7200 65536 "$taker" systemctl start ansekai-copies.service </dev/null 2>/dev/null && echo "  $who has a copy of it" || echo "  $who didn't get one yet, it tries again every hour"
        done 4< <(awk -v name="$name" '$2 != name && count < 2 { count++; print $1, $2 }' "$work/servers")
    else
        echo "  it made no copy, look there at: journalctl -u ansekai-backup"
    fi
    on $SOON 4096 "$new" rm -rf /root/ansekai-restore </dev/null || true
    end_stage

    python3 -I - "$work/came" <<'EOF'
import json, re, sys
plain = lambda value: re.sub(r"[\x00-\x1f\x7f-\x9f]", "?", str(value))[:500]
# What the server did with the database of the copy, and what it leaves to the owner, as ansekai --after-restore names it
words = {"number": "it is the main with the number {number}, every machine with a lower one stays closed", "out": "out of the network as before: {servers}", "keys": "the network has new keys, the ones in old copies open nothing any more",
         "mails": "{count} mails that waited in the copy were thrown away, most of them went out before", "held": "nothing is charged until the server compared with Paddle what was paid since the copy. The Network page of the admin side shows it",
         "signed_out": "everybody is signed out", "came_back": "the main hears that this server came back out of a copy", "before": "a run before this one did all of it",
         "no_paper": "the other servers can't be told that this is the main now, make a root key with release-keys.sh",
         "sessions": "who was signed in when the copy was made is signed in again. If somebody was in the old server, do this again with --sign-out",
         "closed": "the copy is {age} old. Accounts you deleted for their owners since then are there again, and so are players who were deleted. No other server knows which ones: look through "
                   "the mails of that time and delete those accounts once more. What the old machine still knows of them, and everything else only that one has: deploy/README.md, What only the old machine has",
         "players": "the copy is {age} old. Players and files that were deleted since then are there again, no other server knows which ones",
         "joins": "it gave up its keys, somebody else may have them. Its games stand still until it joined the network again with a code of your main"}

def line(entry):
    if not isinstance(entry, dict) or entry.get("kind") not in words:
        return plain(json.dumps(entry))
    values = {name: ", ".join(map(plain, value)) if isinstance(value, list) else plain(value) for name, value in entry.items()}
    values["age"] = {"0": "less than a day", "1": "a day"}.get(values.get("days"), f"{values.get('days')} days")
    try:
        return words[entry["kind"]].format_map(values)
    except KeyError:
        return plain(json.dumps(entry))

try:
    came = json.load(open(sys.argv[1])).get("came") or {}
    files, after = came.get("files") or {}, came.get("after") or {}
    if type(files.get("files")) is int:
        print(f"\n{files['files']} files of players are back" + (f", {plain(files['lost'])} are lost" if files.get("lost") else "") + (f", {plain(files['wrong'])} weren't what they should be and were left out" if files.get("wrong") else ""))
    for title, entries in (("Done with the database:", after.get("did")), ("Left for you:", after.get("byHand"))):
        if isinstance(entries, list) and entries:
            print(f"\n{title}")
            print("".join(f"  {line(entry)}\n" for entry in entries[:50]), end="")
except (OSError, ValueError, AttributeError, TypeError, RecursionError):
    pass
EOF
    beside_second
}

# A node somebody was in has no keys of the network any more. He is that server for the others until the main forgets the old ones, and that is a press of the owner.
# 1 when that waits
join_again() {
    local name=$1 new=$2 id=$3 code
    stage "It joins the network again"
    echo "On the Network page of your main, under Add a server, make a code for the name $name. It says that this server is there already: press that it joins again."
    echo "From then on its old keys open nothing, whoever has them. Its games stand still until it joined, they stay on it."
    read -r -p "Paste the code, or press Enter for later: " code
    [[ -n $code ]] || { echo "  run the same command again for it"; return 1; }
    printf '%s\n' "$code" | here $SOON 4096 "$new" join "$id" || fail "$name didn't join with that code. Make another one and run the same command again, everything else is done"
}

# main <user@new> and node <name> <user@new>: a server that is gone for good comes back out of its newest copy
bring_back() {
    local kind=$1 name=$2 new=$3 number=$4 sign_out=$5 throw_out=$6 key=$7 folder=$8 old id="" step="" cut=false public highest sequence heard who by address
    local -a living=()
    old=$(awk -v name="$name" '$2 == name { print $1 }' "$HERE/servers")
    while read -r who; do living+=("$who"); done < <(awk -v name="$name" '$4 != "gone" && $2 != name { print $1 }' "$HERE/servers")
    [[ ${#living[@]} -gt 0 ]] || fail "no other server is left that has your release. Open the copy with $0 try $name --keep, then deploy/README.md says how to set the machine up by hand"
    [[ $kind != main || -s $RELEASE_KEYS/root.key ]] || fail "$RELEASE_KEYS/root.key isn't there. Only the root key makes a new machine the main: take the stick it is on and name its folder with ANSEKAI_KEYS"

    stage "The new machine"
    bring "$new"
    address=$(address_of "$new")
    : >"$work/nothing"
    here $SOON 65536 "$new" look </dev/null >"$work/machine" || fail "$new doesn't say what it is, is python3 there?"
    if [[ $(word "$work/machine" filled.name name) == "$name" && $(word "$work/machine" runs flag) == True && -z $(word "$work/machine" filling.id id) ]]; then
        echo "$name runs there already, this does the rest"
        settle "$name" "$new" "$(word "$work/machine" filled.id id)"
        return
    fi
    if [[ $(word "$work/machine" filled.name name) == "$name" && -z $(word "$work/machine" filling.id id) ]]; then id=$(word "$work/machine" filled.id id) step=filled number=$(word "$work/machine" filled.copy number); fi
    if [[ $(word "$work/machine" filling.name name) == "$name" && $(word "$work/machine" filling.kind word) == "$kind" ]]; then id=$(word "$work/machine" filling.id id) step=filling number=$(word "$work/machine" filling.copy number); fi
    [[ -z $id ]] || { cut=true; echo "it holds copy $number of $name from a run that was cut, that one goes on"; }

    if [[ $step != filled ]]; then
        stage "The copies of $name"
        ask_all
        check_all
        if [[ -z $id ]]; then
            mkdir -p "$HERE/copies/$name"
            pick "$name" "$number" "$work" >"$work/picked" || fail "$(no_copy "$name" "$number")"
            read -r number _ <"$work/picked"
            stage "Is this machine good for it"
            machine "$new" "$name" "$kind" "$work/$number.json" || fail "$new can't take $name, the lines above say why"
            stage "The release"
            pick_release "$(release_of "$work/$number.json")" "${#living[@]}" "${living[@]}"
            stage "Is the old one off"
            is_off "$name" "$old" "$new" "$throw_out" "$kind" true
            stage "The copy"
            take_copy "$name" "$number" "$key" "$folder"
            [[ $kind == main || $(word "$HERE/copies/$name/$number.json" role word) != main ]] || fail "$name is your main: $0 main $new"
            settings_of "$name" "$sign_out"
            doors "$new" "$address" "${living[0]}" "$opened/new/options"

            # Who was taken out after the copy was made is a member in it again. Each server names them, and each could lie
            : >"$work/out"
            while read -r who by <&4; do
                grep -qxF -- "$who" <(cut -d' ' -f2 "$HERE/servers") || { echo "$who" >>"$work/out"; continue; }
                printf '%s was taken out of the network, says %s. ' "$who" "$by"
                read -r -p "Keep it out? yes or no: " public
                [[ $public != yes ]] || echo "$who" >>"$work/out"
            done 4< <(from_others out "$name")
            read -r highest sequence heard < <(from_others known "$name" "$proven")

            stage "Its package"
            cp "$work"/release.new/* "$opened/new/"
            get_package

            id=$(new_id)
            # The network it is the server of: the copy says it since 1.27, for one from before the others do
            who=$(word "$opened/copy.json" network network)
            [[ -n $who ]] || who=$(from_others network "$name")
            write_run "$id" "$kind" "$name" "$address" "$number" "$sign_out" "$heard" "$who" <"$work/out"
            [[ ! -s $work/out ]] || echo "Out of the network: $(tr '\n' ' ' <"$work/out")"
            printf '\n%s comes back at %s as it was on %s. What happened there after that is on the old machine and nowhere else.\n' "$name" "$address" "$(when "$number")"
            [[ $sign_out == false ]] || echo "Everybody is signed out, and it gets a new certificate and a new key for its copies.$([[ $kind == main ]] || echo " It gives up its keys of the network as well, and joins again with a code of your main at the end.")"
            agree "$name"

            if [[ $kind == main ]]; then
                # The nodes take no release with a lower number than the last one, and nobody knows whether the old main gave one after the last a node saw. Its own
                # number is in the copy, and somebody who was in it may have written one there that nothing comes after
                public=$(tr -cd '0-9' <"$opened/etc/release.sequence" 2>/dev/null | head -c 15 || true)
                python3 -I -c 'import sys; proven, far, *said = (int(value or 0) for value in sys.argv[1:]); print(max(proven, *(one for one in said if one <= proven + far)) + 1000)' \
                    "$proven" "$FAR" "$public" "$sequence" >"$opened/new/release.sequence"
                say "The paper that makes it the main, signed with the root key"
                bash "$DEPLOY/paper.sh" make "$opened/new/restore.json" "$highest" || fail "no paper was made, so nothing was changed. Run the same command again"
            fi

            stage "To the new machine"
            hand_over "$new" "$id" "$number" "$name"
            rm -rf "${opened:?}"
            remember opened ""
        else
            pick "$name" "$number" "$work" >"$work/picked" || fail "nobody has copy $number of $name any more, and the new machine is only half filled. Take an empty one and begin anew"
            here $SOON 1048576 "$new" lacks "$id" </dev/null >/dev/null || fail "$new doesn't go on with it, take an empty machine"
            release=$HERE/releases/$(word "$work/machine" package package)
            [[ -f $release ]] || release=/dev/null
            stage "To the new machine"
        fi
        read -ra picked <"$work/picked"
        send_release "$new" "$id"
        send_files "$new" "$id" "$name" ${picked[5]+"${picked[@]:5}"}

        stage "The install"
        run_there "$new" "$id" install
    fi
    # Minutes went by since that was asked, or days when a run was cut. The old machine may be back
    is_off "$name" "$old" "$new" "$throw_out" "$kind" "$cut"
    stage "The database, the files and the first start"
    run_there "$new" "$id" finish
    printf '\033[32m%s runs on its new machine.\033[0m\n' "$name"
    settle "$name" "$new" "$id"
}

run_there() {
    here $SOON 4096 "$1" work "$2" "$3" </dev/null || fail "$1 doesn't begin. Run the same command again"
    watch "$1" "$2" || fail "that didn't work, the lines above are the last ones of $1. All of them are there in /var/lib/ansekai-release/restore.log. Once it is mended run the same command again, it goes on at this step"
}

# --- moving a server that lives

# move <name> <user@new>: its machine is given up. First everything that takes time, while the server runs: the new machine gets the release and nearly all files.
# Then its rooms end, it stops for good, one last copy is made of it, and it starts on the new machine under the same name. Players wait for that last part alone
move() {
    local name=$1 new=$2 hours=$3 key=$4 folder=$5 file=$HERE/moves/$1 old id="" from address last
    local -a others=()
    mkdir -p "$HERE/moves"
    if [[ -s $file ]]; then
        read -r id old from _ <"$file"
        [[ -z $new || $new == "$from" ]] || fail "$name went to $from the last time. End that first: $0 move $name --done when all is well there, or --back"
        new=$from
        echo "$name is on its way from $old to $new, this goes on where it stopped"
    else
        [[ -n $new ]] || fail "name the new machine: $0 move $name admin@<address>"
        old=$(awk -v name="$name" '$2 == name && $4 != "gone" { print $1 }' "$HERE/servers")
        [[ -n $old ]] || fail "$name is gone, there is nothing to move: $0 node $name $new brings it back out of a copy"
        [[ $old != "$new" ]] || fail "$name is on $new already"
        [[ $(awk -v name="$name" '$2 == name { print $4 }' "$HERE/servers") != main ]] || fail "this moves nodes. A main can't move yet while it runs: switch its machine off and bring it back with $0 main $new"
    fi

    stage "Both machines"
    bring "$new"
    address=$(address_of "$new")
    here $SOON 65536 "$new" look </dev/null >"$work/machine" || fail "$new doesn't say what it is, is python3 there?"
    if [[ -n $id && $(word "$work/machine" filled.id id) == "$id" && $(word "$work/machine" runs flag) == True ]]; then
        echo "$name runs there already, this does the rest"
        settle "$name" "$new" "$id"
        moved "$name" "$old" "$new"
        return
    fi
    bring "$old"
    here $SOON 65536 "$old" look </dev/null >"$work/leaving" || fail "$old doesn't answer. When that machine is gone for good, $0 node $name brings the server back out of its newest copy, on another empty machine"
    on $SOON 4096 "$old" "$COPIES" who </dev/null >"$work/old" || fail "$old doesn't say who it is"
    [[ $(word "$work/old" server name) == "$name" ]] || fail "$old is another server than $name. When it got a new name, run $0 keys first"
    on $SOON 1048576 "$old" "$COPIES" network </dev/null >"$work/network.json" || fail "$name runs a release from before 1.27, update it first: only that one can make a whole copy of its files"
    [[ $(word "$work/network.json" role word) == node ]] || fail "this moves nodes, and $name says that it is none"

    if [[ $(word "$work/machine" step word) != installed && $(word "$work/machine" filled.id id) != "${id:-none}" ]]; then
        stage "A copy while it runs"
        on 7200 65536 "$old" systemctl start ansekai-backup.service </dev/null ||
            fail "$name can't make a whole copy of itself, so it stays where it is. Look there at: journalctl -u ansekai-backup. Nothing was changed"
        copies_of "$name" "$old"
        take_copy "$name" "" "$key" "$folder"
        machine "$new" "$name" move "$HERE/copies/$name/${picked[0]}.json" || fail "$new can't take $name, the lines above say why. Nothing was changed"
        settings_of "$name" false >"$work/settings"
        cat "$work/settings"
        doors "$new" "$address" "$(awk -v name="$name" '$4 != "gone" && $2 != name { print $1; exit }' "$HERE/servers")" "$opened/new/options"
        # The one it runs itself: another one could be older than its database
        while read -r last; do others+=("$last"); done < <(awk -v name="$name" '$4 != "gone" && $2 != name { print $1 }' "$HERE/servers")
        pick_release "$version" 1 "$old" ${others[@]+"${others[@]}"}
        if [[ -n $newer ]]; then
            printf '\033[33mOther servers of yours have release %s already.\033[0m An older one may have a hole that is closed there. Update %s first, unless you know why it is behind.\n' "$newer" "$name"
            agree "older release"
        fi
        cp "$work"/release.new/* "$opened/new/"
        get_package

        [[ -n $id ]] || id=$(new_id)
        printf '\n%s goes from %s to %s. It runs on while the new machine is prepared, that takes some minutes.\n' "$name" "$old" "$address"
        echo "The new machine needs an address that stays when it is switched off and on again, like a static IP at Lightsail or an Elastic IP at EC2. Has it none, stop here and give it one."
        echo "Set the TTL of its name to 1 minute now, or to the lowest there is: then players find the new machine a minute after you changed it."
        agree "$name"
        echo "$id $old $new $(date +%s)" >"$file"

        stage "The new machine is prepared, the server runs on"
        write_run "$id" move "$name" "$address" "${picked[0]}" false 0 "$(word "$opened/copy.json" network network)" </dev/null
        mkdir -p "$HERE/moves/$name.release"
        cp "$work"/release.new/* "$work/settings" "$HERE/moves/$name.release/"
        settings_sum >"$HERE/moves/$name.release/settings.sum"
        # The database follows once nothing changes in it any more
        rm -f "$opened/ansekai.dump"
        hand_over "$new" "$id" "${picked[0]}" "$name"
        rm -rf "${opened:?}"
        remember opened ""
        send_release "$new" "$id"
        # Before the install: a run that is cut here comes back to this point, and not to the one where players wait for these
        send_files "$new" "$id" "$name" "$old"
        run_there "$new" "$id" install
    fi

    if [[ -z $(word "$work/machine" filled.id id) || $(word "$work/machine" filled.id id) != "$id" ]]; then
        if [[ $(word "$work/leaving" left.id id) != "$id" || $(word "$work/leaving" last number) == "" ]]; then
            last=$(ends_sooner "$work/leaving" "$id" "$hours")
            if [[ -z $last ]]; then
                printf '\nEverything is ready. Now the rooms on %s end%s, then it stops for good and comes back at %s. That takes some minutes.\n' "$name" \
                    "$([[ $hours == now ]] && echo " at once" || echo " by themselves, in $hours hours at most")" "$address"
                echo "This computer has to stay on and connected until the end: only it can bring the last copy over. When it is gone once the rooms ended, $name takes new ones again and doesn't move."
                echo "Have the DNS of its name open in your browser. When something goes wrong before the end it starts again where it was."
                agree "move it"
                # An update of the old one since then would leave the new one with a program that is older than the database
                python3 -I -c 'import json, sys; print(json.dumps({"id": sys.argv[1], "name": sys.argv[2], "to": sys.argv[3], "release": json.load(open(sys.argv[4]))["version"]}))' "$id" "$name" "$address" \
                    "$HERE/moves/$name.release/release.json" | here 300 4096 "$old" work "$id" leave "$hours" || fail "$old doesn't begin. Nothing was moved, run the same command again"
            else
                printf '\nThe rooms on %s end already, the last ones by %s. %s move %s --now ends them at once, --hours with a lower number earlier.\n' "$name" "$last" "$0" "$name"
            fi
            stage "Its rooms end, and the last copy"
            watch "$old" "$id" "The rooms on $name go on ending there. It stops only while this computer looks on: run the same command again within minutes after the last one ended, or it takes new ones. $0 move $name --back ends it." ||
                fail "$name can't leave its machine, the lines above are the last ones there. Run the same command again once that is mended"
            remember unfinished "$name may have stopped already, and stands still then. Run the same command again, or $0 move $name --back: it starts on $old again at once and nothing is lost."
            here $SOON 65536 "$old" look </dev/null >"$work/leaving" || fail "$old doesn't answer. It stopped there for good: run the same command again, or take it back with $0 move $name --back"
        fi
        # The one thing that must never happen is two of them. So the old one says it once more right before, and what it says has to belong to this run
        last=$(word "$work/leaving" last number)
        [[ $(word "$work/leaving" left.id id) == "$id" && $(word "$work/leaving" runs flag) == False && -n $last ]] || fail "$old didn't stop for good, so it doesn't start anywhere else. Run the same command again"
        remember unfinished "$name stands still until this is through. $0 move $name --back starts it on $old again at once, nothing is lost."

        stage "To the new machine"
        copies_of "$name" "$old"
        take_copy "$name" "$last" "$key" "$folder"
        [[ ${picked[0]} == "$last" ]] || fail "the last copy of $name isn't there. Take it back with $0 move $name --back"
        # Somebody in the old server could have waited with what is his until the owner had looked
        settings_of "$name" false >"$work/settings"
        if [[ "$(settings_sum)" != "$(cat "$HERE/moves/$name.release/settings.sum" 2>/dev/null || true)" ]]; then
            cat "$work/settings"
            printf '\033[33mThese settings changed since you looked at them:\033[0m\n'
            grep -vxF -f "$HERE/moves/$name.release/settings" "$work/settings" || echo "  a password or a key, those aren't shown"
            agree "its settings"
        fi
        for from in release.json release.json.sig release-keys.json release-keys.json.sig root.pub; do cp "$HERE/moves/$name.release/$from" "$opened/new/$from"; done
        write_run "$id" move "$name" "$address" "$last" false "$(word "$work/leaving" left.at number)" "$(word "$opened/copy.json" network network)" </dev/null
        hand_over "$new" "$id" "$last" "$name"
        rm -rf "${opened:?}"
        remember opened ""
        send_files "$new" "$id" "$name" "$old"
    fi

    remember unfinished "$name stands still until this is through. $0 move $name --back starts it on $old again at once, nothing is lost."
    stage "The database, the files and the first start"
    run_there "$new" "$id" finish
    remember unfinished ""
    end_stage
    last=$(here $SOON 262144 "$old" progress "$id" </dev/null 2>/dev/null >"$work/came" && word "$work/came" stopped number || true)
    printf '\033[32m%s runs on its new machine.\033[0m%s\n' "$name" "$([[ -z $last ]] || python3 -I -c 'import sys, time; away = int(time.time()) - int(sys.argv[1]); print(f" It stood still for {away // 60}:{away % 60:02d} minutes, and for players until its name leads there.")' "$last")"
    settle "$name" "$new" "$id"
    moved "$name" "$old" "$new"
}

# Until when the rooms of a server that leaves have time, when that runs already and nothing earlier is asked for now. Nothing when it has to be told
ends_sooner() {
    python3 -I - "$@" <<'EOF'
import json, sys, time
path, run, hours = sys.argv[1:]
try:
    leaving = json.load(open(path)).get("leaving") or {}
    until = float(leaving["until"])
    if leaving["id"] == run and until <= (0 if hours == "now" else time.time() + int(hours) * 3600) + 60:
        print(time.strftime("%H:%M on %Y-%m-%d", time.localtime(until)) if until > time.time() else "now")
except (OSError, ValueError, KeyError, TypeError, AttributeError, OverflowError, RecursionError):
    pass
EOF
}

# The copies of one server, asked from itself alone: the others don't have the one it made a moment ago
copies_of() {
    local index=0 other
    while read -r _ other _ <&4; do
        : >"$work/$index.list"
        [[ $other != "$1" ]] || on $SOON 16777216 "$2" "$COPIES" list </dev/null >"$work/$index.list" || fail "$2 doesn't say which copies it has"
        index=$((index + 1))
    done 4<"$HERE/servers"
    check_all
}

moved() {
    cat <<EOF

$1 lives on $3 now. The old machine at $2 stands still: nothing of the server starts there, also not after a restart, and it still has everything.
Look for a day whether all is well: its games, its health on the Network page of the admin side, and $0 list.
  To go back while the old machine is there:   $0 move $1 --back
  When all is well:                            $0 move $1 --done     deletes the server from the old machine
If it kept copies of your other servers, it begins anew with the newest one of each. The older ones are on the old machine and on the second server that keeps them.
EOF
}

# Whether the machine it went to runs it right now
back() {
    local name=$1 file=$HERE/moves/$1 id old new
    [[ -s $file ]] || fail "$name isn't on its way anywhere, there is nothing to take back"
    read -r id old new _ <"$file"
    stage "Both machines"
    bring "$old"
    # What waits there for the last rooms would stop the server for good hours after this
    here 300 4096 "$old" halt "$id" </dev/null || fail "what was begun on $old doesn't end. Run this again"
    here $SOON 65536 "$old" look </dev/null >"$work/leaving" || fail "$old doesn't answer, so $name can't go back there"

    if (bring "$new") 2>/dev/null; then
        here $SOON 65536 "$new" look </dev/null >"$work/machine" || fail "$new doesn't say what it is. Switch it off in the panel of its provider and run this again"
        if [[ $(word "$work/machine" filled.id id) == "$id" ]]; then
            printf '\033[33m%s runs on its new machine already.\033[0m What players saved there since then stays there and is gone for them once it is back on the old one.\n' "$name"
            agree "lose what is new"
            stage "The new one stops for good"
            python3 -I -c 'import json, sys; print(json.dumps({"id": sys.argv[1], "name": sys.argv[2], "to": sys.argv[3]}))' "$id" "$name" "$(address_of "$old")" |
                here $SOON 4096 "$new" work "$id" stop || fail "$new doesn't stop it. Switch that machine off in the panel of its provider and run this again"
            watch "$new" "$id" || fail "$new doesn't stop it. Switch that machine off in the panel of its provider and run this again"
            here $SOON 65536 "$new" look </dev/null >"$work/machine"
            [[ $(word "$work/machine" left.id id) == "$id" && $(word "$work/machine" runs flag) == False ]] || fail "$new didn't stop it for good, so it doesn't start on the old one"
        elif [[ $(word "$work/machine" filling.id id) == "$id" ]]; then
            stage "The new machine is emptied"
            here 600 65536 "$new" wipe "$id" </dev/null || fail "$new can't be emptied, it still holds the settings of $name. Delete that machine and run this again"
        fi
    else
        echo "$new doesn't answer. If the server runs there, there are two of it once this one starts."
        echo "Switch that machine off in the panel of its provider first."
        agree "it is off"
    fi

    stage "The old one runs again"
    here 900 65536 "$old" stay "$id" </dev/null || fail "$name doesn't run on $old, look there at: journalctl -u ansekai-backend. Then run this again"
    awk -v name="$name" -v address="$old" '$2 == name { $1 = address } { print }' "$HERE/servers" >"$HERE/servers.part" && mv "$HERE/servers.part" "$HERE/servers"
    rm -f "$file"
    rm -rf "${HERE:?}/moves/$name.release"
    end_stage
    printf '\033[32m%s runs on %s again.\033[0m\n' "$name" "$old"
    echo "Let its name lead to $(address_of "$old") when you changed it already. The new machine still holds every secret of the server when it ran there: delete it at its provider."
}

done_moving() {
    local name=$1 file=$HERE/moves/$1 id old new hearing one
    local -a names=()
    [[ -s $file ]] || fail "$name isn't on its way anywhere"
    read -r id old new _ <"$file"
    stage "Does it run on its new machine"
    bring "$new"
    here $SOON 65536 "$new" look </dev/null >"$work/machine" || fail "$new doesn't answer, so the old machine keeps everything"
    [[ $(word "$work/machine" filled.id id) == "$id" && $(word "$work/machine" runs flag) == True ]] || fail "$name doesn't run on $new, so the old machine keeps everything"
    while read -r one; do names+=("$one"); done < <(names_of "$name")
    hearing=$(names_lead "$(address_of "$new")" "${names[@]}")
    [[ -z $hearing ]] || fail "its name doesn't lead there yet: $hearing"
    others "$name"
    hearing=$(from_others hearing "$name")
    [[ -n $hearing ]] || fail "no other server hears $name, so the old machine keeps everything. Look at the Network page of the admin side"
    echo "  $hearing hears it"

    stage "The old machine is emptied"
    echo "This deletes the server from $old for good: its database, the files of players, its settings and its own backups. Going back isn't possible after it."
    if on 40 4096 "$old" true </dev/null 2>/dev/null; then
        agree "$name"
        bring "$old"
    else
        echo "$old doesn't answer. Did you delete that machine at its provider already?"
        agree "it is deleted"
        rm -f "$file"
        rm -rf "${HERE:?}/moves/$name.release"
        return
    fi
    here 900 65536 "$old" wipe "$id" </dev/null || fail "$old isn't empty. Run this again"
    rm -f "$file"
    rm -rf "${HERE:?}/moves/$name.release"
    end_stage
    echo "Now delete the machine at its provider, with its disk and every snapshot of it: what was deleted may still be read out of those."
}

# What becomes of the old machine. Deleted at once it takes along what only it has
last_words() {
    local kind=$1 copy=$2
    printf '\n\033[33mKeep the old machine switched off, and don'"'"'t delete it yet.\033[0m Its disk is the only place with what happened after %s.\n' "$([[ -n $copy ]] && when "$copy" || echo "the copy")"
    if [[ $kind == main ]]; then
        echo "Accounts, games and players of that time are in no copy. deploy/README.md says how to see them and take them over: What only the old machine has."
    else
        echo "When players miss something of that time, it is there and nowhere else."
    fi
    echo "Then delete it at its provider, with every snapshot: that disk holds every secret of the server as well."
}

# main, node and move: what they are given, checked before anything is asked or done
away() {
    local kind=$1 number="" sign_out=false throw_out=false key=$HERE/backup.key.age folder=/dev/shm hours=24 way="" name="" new=""
    local -a words=()
    shift
    while [[ $# -gt 0 ]]; do
        case "$1" in
            --copy) number=${2:?--copy needs a number}; shift 2 ;;
            --key) key=${2:?--key needs a file}; shift 2 ;;
            --folder) folder=${2:?--folder needs a folder}; shift 2 ;;
            --sign-out) sign_out=true; shift ;;
            --throw-out) throw_out=true; shift ;;
            --now) hours=now; shift ;;
            --hours) hours=${2:?--hours needs a number}; shift 2 ;;
            --back | --done) way=$1; shift ;;
            -*) fail "unknown option $1" ;;
            *) words+=("$1"); shift ;;
        esac
    done
    know_servers "$key"
    [[ $kind == move || $hours == 24 && -z $way ]] || fail "--now, --hours, --back and --done are for move"
    [[ $kind != move || -z $number && $sign_out == false && $throw_out == false ]] || fail "--copy, --sign-out and --throw-out are for a server that is gone. Move takes a new copy of one that lives"
    [[ -z $number || $number =~ ^[0-9]{10}$ ]] || fail "--copy takes a number of $0 list"
    [[ $hours == now || $hours =~ ^[1-9][0-9]?$ ]] || fail "--hours takes a number from 1 to 99"

    # The main of the list needs no name
    if [[ $kind == main && ${#words[@]} -eq 1 ]]; then
        name=$(awk '$4 == "main" { print $2; exit }' "$HERE/servers") new=${words[0]}
        [[ -n $name ]] || fail "no server of your list is the main, name it: $0 main <its name> $new"
    else
        name=${words[0]:-} new=${words[1]:-}
        [[ ${#words[@]} -le 2 && -n $name && ( -n $new || $kind == move ) ]] || fail "it is: $0 $kind $([[ $kind == main ]] && echo "[<name>]" || echo "<name>") <user@new machine>"
    fi
    cut -d' ' -f2 "$HERE/servers" | grep -qxF -- "$name" || fail "$name isn't one of your servers: $(cut -d' ' -f2 "$HERE/servers" | tr '\n' ' ')"
    [[ -z $new || $new =~ ^[A-Za-z0-9_][A-Za-z0-9_.@:-]*$ ]] || fail "$new isn't an address for SSH, it is like admin@203.0.113.30"
    pick_openssl >/dev/null

    case "$way" in
        --back) back "$name"; return ;;
        --done) done_moving "$name"; return ;;
    esac
    [[ -s $key ]] || fail "$key is missing, --key names the second backup key"
    [[ -d $folder ]] || fail "this computer has no $folder, name a folder of an encrypted disk with --folder"
    get_age
    folder=$(cd "$folder" && pwd -P)

    if [[ $kind == move ]]; then
        move "$name" "$new" "$hours" "$key" "$folder"
    else
        bring_back "$kind" "$name" "$new" "$number" "$sign_out" "$throw_out" "$key" "$folder"
        # It may have died on its way somewhere else
        rm -f "$HERE/moves/$name"
        rm -rf "${HERE:?}/moves/$name.release"
        last_words "$kind" "$(word "$work/machine" filled.copy number)"
        [[ $sign_out == false ]] || echo "It signs its copies with a new key. Tell the servers that keep them: $0 keys"
        [[ $kind != main ]] || echo "The key that signs releases is in no copy. Make a new one before your next release, deploy/README.md says how: When the release key leaks"
    fi
    printf '\nHow long it took:\n'
    cat "$work/times"
}

[[ $# -ge 1 ]] || { awk 'NR > 1 { if (!/^#/) exit; print }' "$0"; exit 2; }
command -v python3 >/dev/null || fail "python3 is needed"
command=$1
shift
umask 077
mkdir -p "$HERE"
chmod 700 "$HERE"
[[ -n ${ANSEKAI_RUN:-} ]] || exec python3 -I -c "$KEEPER" "$BASH" "$0" "$command" "$@"
work=$ANSEKAI_RUN
exec 9>&1

case "$command" in
    ended) finish "$1" ;;
    keys) keys "$@" ;;
    list) [[ $# -eq 0 ]] || fail "list takes nothing"; list ;;
    try) try "$@" ;;
    main | node | move) away "$command" "$@" ;;
    *) fail "unknown command $command" ;;
esac
