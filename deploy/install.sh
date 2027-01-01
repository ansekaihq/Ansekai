#!/usr/bin/env bash
# Sets up Ansekai on a server or updates it, run as root after push.sh copied the code to /opt/ansekai/src
# Every step can run again: what is there stays, the settings in /etc/ansekai keep what was edited by hand
# A run without options takes the ones of the run before, an update is install.sh alone
#
#   install.sh --domain play.example.com --email admin@example.com [--docs docs.example.com | --no-docs] [--region Europe]
#              [--panel-port 3000] [--docs-port 3001] [--docs-api-port 3002] [--server-port 4000] [--tls-port 4443] [--tcp-port 4001]
#              [--udp-port 4002]
#              [--no-firewall] [--take-ports] [--cloudflare --game-domain play.example.com | --no-cloudflare]
#              [--members 203.0.113.20,198.51.100.7] [--local-certs]
#
# Releases, so that one server builds and the others only install (see release.sh):
#   install.sh --release [--now]           on the main, from a clone: builds in a Debian 13 container, signs and installs the release;
#                                          its rooms end first like on every server (see release.sh), --now installs at once
#   install.sh --package <manifest>        on any server: installs a signed release, nothing is built; ship.sh runs it for you
#   install.sh --build-only                inside the container of release.sh: builds the libraries, the server and the sites, nothing else
#
# Caddy of the distribution is too old for keys a quantum computer can't open later (X25519MLKEM768 came in 2.10):
#   install.sh [--release] --update-caddy  removes it and installs the newest from the repository of Caddy, which updates it from then on;
#                                          the releases the main signs after it carry that, every server that installs one does the same

set -euo pipefail
# A & in a value bash puts into text stays a &, bash 5.2 would put the text it replaces there
shopt -u patsub_replacement 2>/dev/null || true

SRC=/opt/ansekai/src           # Ansekai, Tsunagi, Kura and Docs side by side, as on the machine of a developer
DEPS=/opt/ansekai/deps         # Libraries built here, the ones of the distribution are too old or missing
NODE=/opt/ansekai/node         # Leads to one of the folders in NODES, release.sh turns it with the release
NODES=/opt/ansekai/nodes
DATA=/var/lib/ansekai
ETC=/etc/ansekai
CONF="$ETC/install.conf"       # The options of the last run
DEPLOY="$SRC/Ansekai/deploy"

CLANG=21                       # From apt.llvm.org, the code is C++23
NGHTTP3=1.18.0
NGHTTP3_SHA=aad782c23d3f01bd4bb52c8bac7a553b631ef8115fd1612703df6183449fef19
NGTCP2=1.25.0
NGTCP2_SHA=2a34d2484ba17847a5d11965704e9dd0fac4c6d8efc75ffe1ec7de66d8c6b6fb
CASSANDRA=2.17.1
CASSANDRA_SHA=e6ab5f5c60a916dd6c0dd9a19a883a4a1ab3d6b4e95cab925a186fecff08344e
NODE_VERSION=24.24.0           # The LTS line of Node.js, the panel needs 20.9 or newer; the sums are of its SHASUMS256.txt, whose signature
NODE_X64_SHA=e18f625c59096773a08eabc889e41a9b44a265478ca3ad36441b66f8216dde17   # was checked before they came here, see deploy/ARCHITECTURE.md
NODE_ARM64_SHA=1d72b6c0f94bed300f455af7a57c373b1b899cf6768c51176b336a200db5de31

# The keys of the repositories apt takes packages from, each comes from its repository and counts only when it is this one
LLVM_KEY=6084F3CF814B57C1CF12EFD515CF4D18AF4F7421
CADDY_KEY=65760C51EDEA2017CEA2CA15155B6D79CA56EA34

domain=""
email=""
docs=""
region="Europe"
firewall=true
cloudflare=false               # The site behind the proxy of Cloudflare, game clients and members on game_domain straight to this server
game_domain=""
panel_port=3000                # The site and the panel, behind Caddy
docs_port=3001                 # Ansekai Docs, behind Caddy
docs_api_port=3002             # Caddy gives the docs their pages here, on this machine only
server_port=4000               # The server, Caddy sends /api to it
tls_port=4443                  # Game clients: HTTPS on TCP, WebTransport on UDP, open to everyone
tcp_port=4001
udp_port=4002
members=""                     # Addresses of the other servers of the network, only they reach gossip and the calls of members
local_certs=false              # Certificates of Caddy's own CA instead of Let's Encrypt, for a test or a private network where no ACME can reach

# shellcheck source=/dev/null
[[ ! -f "$CONF" ]] || . "$CONF"

take_ports=false               # Stop a web server that holds 80 and 443, only when asked, never remembered
now=false                      # A release installs without letting the rooms end first, only when asked, never remembered
filling=false                  # restore.sh fills this machine with a server out of its copy: everything is installed and nothing starts, the database isn't there yet
[[ ! -d $ETC/restoring ]] || filling=true
update_caddy=false             # Caddy from its own repository, asked once: the repository stays and a release carries it to the others
mode=source                    # source builds here, release builds once and installs the package, package installs one, build only builds
manifest=""
plain=$([[ $# -eq 2 && $1 == --package ]] && echo true || echo false) # Only the release, no options that have to go in as well

# The terminal may go at any point, like with a lost SSH, and the run goes on to its end: the work writes to a log, and only the program that shows
# the log knows of the terminal. Ctrl+C still stops the work itself, which then cleans up. What a unit or ship.sh started has no terminal to lose
if [[ $EUID -eq 0 && " $* " != *" --build-only "* && -z ${ANSEKAI_LOGGED:-}${INVOCATION_ID:-} && ! -f /dev/stdout ]]; then
    log=/var/lib/ansekai-release/install.log
    mkdir -p "${log%/*}"
    [[ ! -f $log ]] || mv -f "$log" "$log.1"
    # A new server is told its setup code at the end, only root reads it
    install -m 600 /dev/null "$log"
    export ANSEKAI_LOGGED=1
    trap '' HUP
    set +e
    bash "$0" "$@" 2>&1 | (trap '' INT TERM; exec tee --output-error=warn -a "$log" 2>/dev/null)
    exit "${PIPESTATUS[0]}"
fi

# The game ports of the last run, the firewall closes them when they move
old_tls_port=$tls_port
old_tcp_port=$tcp_port
old_udp_port=$udp_port

say() { printf '\n\033[1m== %s\033[0m\n' "$*"; }
fail() { reason=$*; printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

# However this run ends: a release that is in place and was never checked goes, the release before comes back, and the server takes rooms again
# Without it the next start of the server would be the first on a release nobody looked at
reason=""
drained=false                  # The server was asked to take no new rooms
unchecked=false                # The new release is in place and its health check didn't come yet
notes=""                       # What the admin has to see once more at the end
packages_ready=false           # Nothing of apt is left from a run that was cut off
PACKAGES=/var/lib/ansekai-release/packages # A file with the number of this run while it may use apt, a start after a cut finds it and finishes what apt began
finish() {
    local code=$?
    trap - EXIT

    # One that failed before it was in place said why itself
    if $unchecked && [[ -f /var/lib/ansekai-release/trying ]]; then
        "$RELEASE" abandon "$manifest" || true
        # The last line is what the admin of the main reads about a node that failed
        printf '\033[31merror:\033[0m the install stopped before the release was checked: %s\n' "${reason:-the lines above say why}" >&2
        ((code != 0)) || code=1
    fi

    ! $drained || "$RELEASE" undrain || true
    # apt is done with everything it began, a start has nothing to finish
    ! $packages_ready || [[ -n "$(dpkg --audit 2>/dev/null || true)" ]] || ! command -v caddy >/dev/null || unlink "$PACKAGES/$$" 2>/dev/null || true
    exit "$code"
}
trap finish EXIT

# Write stdin to a file whole, with its mode and its owner before it gets its name: a run that is cut off anywhere, by a power cut too, leaves the file
# of before or the new one, never half of one. A file the admin made a link stays one, and one that leads to /dev/null is switched off, like a masked
# unit, and stays that
put() {
    local path=$1 part

    if [[ -L $path ]]; then
        path=$(readlink -f "$1" || true)
        [[ $path != /dev/null ]] || { cat >/dev/null; echo "$1 is switched off with a link to /dev/null, it stays off"; return 0; }
        [[ -f $path ]] || fail "$1 is a link to ${path:-nothing}, which is no file"
    fi

    part=$(mktemp "$path.XXXXXXXXXX")
    # Nothing to write is a program before the pipe that failed
    cat >"$part" && [[ -s "$part" ]] && chown "$3" "$part" && chmod "$2" "$part" && sync "$part" && mv -T "$part" "$path" && return 0
    unlink "$part"
    fail "$path can't be written, the lines above say why or the disk is full"
}

# A download that ends: a line that carries nothing for a minute is a failed one. One that broke is tried again, whatever broke it
fetch() { curl -fsSL --connect-timeout 15 --retry 4 --retry-delay 3 --retry-all-errors --speed-limit 1000 --speed-time 60 "$@"; }

# The system looks for its own updates at any time, most of all after a start: the lock of apt is waited for, not a failed install
# On Ubuntu needrestart restarts what uses a library that changed, PostgreSQL and the server under every game too: it only lists it here
# A run that was cut off in the middle of apt leaves packages that no other call of apt goes past, the first one here finishes them
apt-get() {
    local try said
    local -x NEEDRESTART_MODE=l

    if [[ $mode != build ]] && ! $packages_ready; then
        packages_ready=true
        mkdir -p "$PACKAGES"
        : >"$PACKAGES/$$"
        "$RELEASE" mend-packages || echo "apt can't finish what it was stopped in, the lines above say why"
    fi

    [[ "$1" == update ]] || { command apt-get -o DPkg::Lock::Timeout=600 "$@" 8>&-; return; }
    # Its own lock has no time to wait: another program that reads the lists now is waited for as long, a network that is away for two minutes
    for try in $(seq 1 40); do
        said=$(LC_ALL=C.UTF-8 command apt-get "$@" 2>&1 8>&-) && { echo "$said"; return 0; }
        echo "$said"
        ((try < 8)) || grep -q '^E: Could not get lock' <<<"$said" || return 1
        echo "the lists of packages can't be read now, once more in a moment"
        sleep 15
    done
    return 1
}

# Units of systemd: one the admin masked stays off, and what systemd counted of the starts before goes, after a few it refuses the next one
masked() { [[ "$(systemctl is-enabled "$1" 2>/dev/null || true)" == masked* ]]; }

turn_on() {
    local unit
    local -a now=()
    [[ $1 != --now ]] || { $filling || now=(--now); shift; }

    for unit in "$@"; do
        ! masked "$unit" || { echo "$unit is masked, it stays off"; continue; }
        systemctl reset-failed "$unit" 2>/dev/null || true
        systemctl enable "${now[@]}" "$unit"
    done
}

start_anew() {
    ! masked "$1" || { echo "$1 is masked, it stays off"; return 0; }
    ! $filling || [[ $1 == ansekai-guard ]] || return 0
    systemctl reset-failed "$1" 2>/dev/null || true
    systemctl restart "$1"
}

# Programs that run as another user start without the lock of the install (8): what holds an open file holds its lock
as_postgres() { runuser -u postgres -- "$@" 8>&-; }

# The program that listens on a port as "name pid", empty when none does, TCP unless udp is given
port_owner() {
    local flags=-Hltnp
    [[ ${2:-tcp} != udp ]] || flags=-Hlunp
    # A free port finds nothing, which must not stop the script
    ss "$flags" "sport = :$1" 2>/dev/null | grep -o 'users:(("[^"]*",pid=[0-9]*' | head -1 | sed 's/users:(("\([^"]*\)",pid=\([0-9]*\)/\1 \2/' || true
}

# The ports of Ansekai itself, one another program holds is told with the option that moves it
check_own_ports() {
    local entry label port proto option owner name pid unit
    local -a lines=()

    for entry in "panel:$panel_port:tcp:--panel-port" "docs:$docs_port:tcp:--docs-port" "docs API:$docs_api_port:tcp:--docs-api-port" \
        "server:$server_port:tcp:--server-port" "game HTTPS:$tls_port:tcp:--tls-port" "WebTransport:$tls_port:udp:--tls-port" "game TCP:$tcp_port:tcp:--tcp-port" "game UDP:$udp_port:udp:--udp-port"; do
        IFS=: read -r label port proto option <<<"$entry"
        [[ "$label" != docs* || -n "$docs" ]] || continue

        owner=$(port_owner "$port" "$proto")
        [[ -n "$owner" ]] || continue
        name=${owner% *}
        pid=${owner#* }

        # Caddy itself holds the one it gives the docs their pages on
        [[ "$label" != "docs API" || "$name" != caddy ]] || continue

        # A run before this one left its services there, they restart on the new build
        unit=$(ps -o unit= -p "$pid" 2>/dev/null | tr -d ' ' || true)
        [[ "$unit" != ansekai-* ]] || continue

        lines+=("  $port/$proto, the $label: $name (pid $pid${unit:+, $unit}). Another port: $option <port>")
    done

    [[ ${#lines[@]} -gt 0 ]] || return 0

    printf '\n\033[33mPorts of Ansekai are taken by other programs.\033[0m\n'
    printf '%s\n' "${lines[@]}"
    echo
    echo "Stop those programs, or give Ansekai other ports with the options above and run this again."
    echo "The ports are remembered, the next runs need no options."
    exit 1
}

# Caddy needs 80 and 443 for the site and its certificate, another web server there is told with a way out instead of a failed start
check_ports() {
    local port owner name pid service
    local -a lines=() services=() unknown=()

    for port in 80 443; do
        owner=$(port_owner "$port")
        [[ -n "$owner" ]] || continue
        name=${owner% *}
        pid=${owner#* }
        [[ "$name" != caddy ]] || continue

        case "$name" in
            nginx) service=nginx ;;
            apache2 | httpd) service=apache2 ;;
            lighttpd) service=lighttpd ;;
            *) service="" ;;
        esac

        lines+=("  port $port: $name (pid $pid)${service:+, the service $service}")

        if [[ -n "$service" ]]; then
            [[ " ${services[*]} " == *" $service "* ]] || services+=("$service")
        else
            unknown+=("$name")
        fi
    done

    [[ ${#lines[@]} -gt 0 ]] || return 0

    if $take_ports && [[ ${#unknown[@]} -eq 0 ]]; then
        for service in "${services[@]}"; do
            echo "stopping $service, --take-ports gave 80 and 443 to Caddy"
            systemctl disable --now "$service"
        done

        return 0
    fi

    printf '\n\033[33mPorts 80 and 443 are taken.\033[0m Caddy needs them: the site, the panel and the API are on 443, and Let'"'"'s Encrypt checks the domain on 80.\n'
    printf '%s\n' "${lines[@]}"

    for service in "${services[@]}"; do
        if [[ "$service" == nginx && -d /etc/nginx/sites-enabled ]]; then
            echo
            echo "Sites nginx serves now: $(ls /etc/nginx/sites-enabled | tr '\n' ' ')"
            echo "Only \"default\" there is the page nginx comes with, nothing of yours."
        fi
    done

    echo
    if [[ ${#services[@]} -gt 0 ]]; then
        echo "If nothing else on this server needs ${services[*]}, stop it and run this again:"
        echo "  systemctl disable --now ${services[*]}"
        echo "or run this again with --take-ports, which does that for you."
        echo
        echo "If ${services[*]} serves other sites, they can't share 80 and 443 with Caddy. Move them behind Caddy, or keep this server for Ansekai alone."
    fi

    if [[ ${#unknown[@]} -gt 0 ]]; then
        echo "${unknown[*]} isn't a web server this script knows, it stays as it is. Stop it or move it to other ports, then run this again."
    fi

    exit 1
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --domain) domain="$2"; shift 2 ;;
        --email) email="$2"; shift 2 ;;
        --docs) docs="$2"; shift 2 ;;
        --no-docs) docs=""; shift ;;
        --region) region="$2"; shift 2 ;;
        --panel-port) panel_port="$2"; shift 2 ;;
        --docs-port) docs_port="$2"; shift 2 ;;
        --docs-api-port) docs_api_port="$2"; shift 2 ;;
        --server-port) server_port="$2"; shift 2 ;;
        --tls-port) tls_port="$2"; shift 2 ;;
        --tcp-port) tcp_port="$2"; shift 2 ;;
        --udp-port) udp_port="$2"; shift 2 ;;
        --no-firewall) firewall=false; shift ;;
        --cloudflare) cloudflare=true; shift ;;
        --no-cloudflare) cloudflare=false; game_domain=""; shift ;;
        --game-domain) game_domain="$2"; shift 2 ;;
        --take-ports) take_ports=true; shift ;;
        --now) now=true; shift ;;
        --update-caddy) update_caddy=true; shift ;;
        --members) members="$2"; shift 2 ;;
        --local-certs) local_certs=true; shift ;;
        --release) mode=release; shift ;;
        --package) mode=package; manifest=$(readlink -f "$2"); shift 2 ;;
        --build-only) mode=build; shift ;;
        *) fail "unknown option $1" ;;
    esac
done

[[ $EUID -eq 0 ]] || fail "run as root"
[[ $mode == build || ! -d $ETC/moved ]] || fail "this server moved to another machine and doesn't run here any more. restore.sh move <its name> --back on your computer takes it back"
# Before anything is written: the settings of the next release around the one that stays would fit neither
[[ $mode != release && $mode != package || ! -f $ETC/hold-release ]] || fail "$ETC/hold-release is there, this server keeps its release: take the file away first"
[[ $mode == build || -n "$domain" && -n "$email" ]] || fail "--domain and --email are needed the first time"

# The release tools next to this script, the copy of the release about to be installed when ship.sh runs it
RELEASE="$(dirname "$(readlink -f "$0")")/release.sh"
RELEASED=/usr/local/sbin/ansekai-release

# A package this server refuses changes nothing here, not its options either. A server that never had a release may not have what this takes to check
# one: it is checked before it goes in place either way
[[ $mode != package || ! -e $RELEASED ]] || "$RELEASE" verify "$manifest" >/dev/null || exit 1
# The disk with the files of the players is away: the server goes on with what it has open, one that starts now would begin with an empty folder
[[ $mode == build ]] || "$RELEASE" storage || exit 1
# Cloudflare carries only HTTPS on 443: game ports, WebTransport and the calls of members need a name that isn't proxied
! $cloudflare || [[ -n "$game_domain" && "$game_domain" != "$domain" ]] || fail "--cloudflare needs --game-domain, a name of this server that Cloudflare doesn't proxy"

for port in "$panel_port" "$docs_port" "$docs_api_port" "$server_port" "$tls_port" "$tcp_port" "$udp_port"; do
    [[ "$port" =~ ^[0-9]+$ ]] && ((port >= 1 && port <= 65535)) || fail "$port isn't a port"
    [[ "$port" != 80 && "$port" != 443 ]] || fail "80 and 443 are for Caddy, pick another port"
done

# An address of a member is an IP of v4 or v6, with a range if it has one; a name would need DNS each time the firewall reads it
for address in ${members//,/ }; do
    [[ "$address" =~ ^[0-9a-fA-F.:]+(/[0-9]+)?$ ]] || fail "--members takes IP addresses split by commas, $address isn't one"
done

# TCP ports of their own, UDP may share the number of a TCP port. The one of --docs-api-port counts only where the docs run
tcp_ports=("$panel_port" "$docs_port" "$server_port" "$tls_port" "$tcp_port")
[[ -z "$docs" ]] || tcp_ports+=("$docs_api_port")
[[ $(printf '%s\n' "${tcp_ports[@]}" | sort -u | wc -l) -eq ${#tcp_ports[@]} ]] ||
    fail "the panel, the docs, the server, --tls-port, --tcp-port and with docs --docs-api-port need a TCP port each"
[[ "$udp_port" != "$tls_port" ]] || fail "--udp-port and --tls-port can't share a number, WebTransport is on UDP of the TLS port"

# A server that installs releases has its code in a release folder, building in place would write into that release
[[ $mode != source || ! -L "$SRC" ]] || fail "this server installs releases, update it with ship.sh from the main or install.sh --package"

if [[ $mode != build ]]; then
mkdir -p "$ETC"
put "$CONF" 644 root:root <<EOF
# The options of the last run of install.sh, the next run without options takes them
domain=$domain
email=$email
docs=$docs
region=$(printf '%q' "$region")
firewall=$firewall
cloudflare=$cloudflare
game_domain=$game_domain
panel_port=$panel_port
docs_port=$docs_port
docs_api_port=$docs_api_port
server_port=$server_port
tls_port=$tls_port
tcp_port=$tcp_port
udp_port=$udp_port
members=$members
local_certs=$local_certs
EOF
fi

# Run from a clone somewhere else, like a home folder: the code goes to SRC first, the services can't read a home folder
here=$(cd "$(dirname "$(readlink -f "$0")")/../.." && pwd)

if [[ $mode == source && "$here" != "$SRC" ]]; then
    command -v rsync >/dev/null || { apt-get update -q && apt-get install -y -q rsync; }
    mkdir -p "$SRC"

    # A clone of the docs from GitHub is named Ansekai-Docs, here it is Docs either way
    for repository in Ansekai Tsunagi Kura Docs:Docs Ansekai-Docs:Docs; do
        from=${repository%%:*}
        to=${repository##*:}
        [[ -d "$here/$from" ]] || continue
        echo "copying $here/$from to $SRC/$to"
        rsync -a --chown=root:root --delete --exclude=.git/ --exclude=build/ --exclude=node_modules/ --exclude=.next/ --exclude=.env --exclude=.env.local \
            --exclude=automation/ --exclude=build.sh --exclude=/SDKs/ --exclude=/backend/storage/ --exclude=/backend/cache/ \
            --exclude=tsconfig.tsbuildinfo "$here/$from/" "$SRC/$to/"
    done
fi

# Root builds and runs this code, nobody else may change it: the files of a clone have the owner of the clone, who is someone else here
# Pages that run write into it meanwhile, a file of theirs that goes while this looks at it is no reason to stop
[[ $mode != source ]] || chown -R root:root "$SRC" || echo "the lines above are files that went meanwhile"

if [[ $mode == source || $mode == build ]]; then
    [[ -d "$SRC/Ansekai" && -d "$SRC/Tsunagi" && -d "$SRC/Kura" ]] || fail "$SRC needs Ansekai, Tsunagi and Kura, push.sh copies them"
fi

[[ $mode != source || -z "$docs" || -d "$SRC/Docs" ]] || fail "--docs needs the docs next to Ansekai, as Docs or Ansekai-Docs"
[[ $mode != release || -z "$docs" || -d "$here/Docs" || -d "$here/Ansekai-Docs" ]] || fail "--docs needs the docs next to Ansekai, as Docs or Ansekai-Docs"

# The ports before anything is built, a taken one would only show after the long builds
if [[ $mode != build ]]; then
    check_ports
    check_own_ports
fi

# The machine
. /etc/os-release
codename="${VERSION_CODENAME:-}"
[[ "$ID" == "debian" || "$ID" == "ubuntu" ]] || fail "this script knows Debian 13 and Ubuntu 26.04, this is $PRETTY_NAME"

# io_uring with multishot receives came in 6.0
kernel=$(uname -r | cut -d. -f1-2)
[[ $(printf '%s\n6.0\n' "$kernel" | sort -V | head -1) == "6.0" ]] || fail "Linux 6.0 or newer is needed for io_uring, this is $kernel"

waited=false                   # Another install was at work

# From the switch to the health check one install runs at a time. A folder of root alone, whoever can open a lock file can hold its lock
one_at_a_time() {
    install -d -m 755 /var/lib/ansekai-release
    install -d -m 700 /var/lib/ansekai-release/locks
    exec 8>/var/lib/ansekai-release/locks/install
    flock -n 8 || { waited=true; echo "another install runs here, this one waits for it"; flock -w 7200 8 || fail "the other install doesn't end"; }
    export ANSEKAI_INSTALL_LOCK=1

    # The one it waited for brought the same release, or ship.sh did while the rollout of the main waited for the rooms: a second restart helps nobody
    if $plain && { $waited || [[ -n ${TAKE_ID:-} ]]; } && "$RELEASE" here "$manifest" 2>/dev/null; then
        echo "another install brought this release meanwhile, it runs here and is whole"
        exit 0
    fi
}

# What looks after a release comes before anything else on this server changes: from here on whatever stops this run, a power cut too, the next start
# knows a release on trial, takes one that doesn't answer back, finishes apt and goes on with a take the main asked for. The tools of a server up to 1.18
# know nothing of that, and theirs would be the ones that start. Only for a release this server takes, looked at once no other install is at work: the
# tools of one that is refused would stay. The units first, ansekai-release starts them by name
bring_tools() {
    local unit
    one_at_a_time
    "$RELEASE" verify "$manifest"
    for unit in "${RELEASE%/*}"/systemd/ansekai-release-*; do
        put "/etc/systemd/system/${unit##*/}" 644 root:root <"$unit"
    done
    put "$RELEASED" 755 root:root <"$RELEASE"
    systemctl daemon-reload
    # Another install may go on while the rooms end here
    unset ANSEKAI_INSTALL_LOCK
    exec 8>&-
}

# A new server has no older tools and nothing to go back to
[[ $mode != package || ! -e $RELEASED ]] || bring_tools

say "Packages"
export DEBIAN_FRONTEND=noninteractive
apt-get update -q
case "$mode" in
    # Only what builds, the container is thrown away after
    build) apt-get install -y -q build-essential cmake ninja-build pkg-config git curl ca-certificates gnupg xz-utils python3 \
        libssl-dev libpq-dev libcurl4-openssl-dev liburing-dev libuv1-dev zlib1g-dev ;;
    # Only what runs, the release brings what was built; the development packages pull the libraries the server links with
    # What is there already stays at its version: rooms may still run here, a newer PostgreSQL would restart under them. It comes with the updates below
    package | release) apt-get install -y -q --no-upgrade curl ca-certificates gnupg rsync xz-utils python3 python3-cryptography \
        libssl-dev libpq-dev libcurl4-openssl-dev liburing-dev libuv1-dev zlib1g-dev postgresql caddy ;;
    *) apt-get install -y -q --no-upgrade build-essential cmake ninja-build pkg-config git curl ca-certificates gnupg rsync xz-utils python3 python3-cryptography \
        libssl-dev libpq-dev libcurl4-openssl-dev liburing-dev libuv1-dev zlib1g-dev postgresql caddy ;;
esac

# Argon2 needs OpenSSL 3.2, QUIC of OpenSSL itself came in 3.5
openssl_version=$(pkg-config --modversion openssl)
[[ $(printf '%s\n3.5\n' "$openssl_version" | sort -V | head -1) == "3.5" ]] || fail "OpenSSL 3.5 or newer is needed, this is $openssl_version: use Debian 13 or Ubuntu 26.04"

# The key of a repository for apt, only when the file holds that one key and no other
apt_key() {
    local url=$1 fingerprint=$2 file=$3 key found
    key=$(mktemp)
    fetch "$url" -o "$key"
    found=$(gpg --show-keys --with-colons "$key" 2>/dev/null | awk -F: '$1 == "pub" { key = 1 } $1 == "fpr" && key { print $10; key = 0 }')
    [[ "$found" == "$fingerprint" ]] || fail "$url gives the key ${found:-of nobody}, this script knows $fingerprint"
    gpg --dearmor <"$key" | put "$file" 644 root:root
    rm -f "$key"
}

# Caddy from its own repository once it was asked for here or in the release, removed and installed again only on the first switch
CADDY_LIST=/etc/apt/sources.list.d/caddy-stable.list
CADDY_KEYRING=/usr/share/keyrings/caddy-stable-archive-keyring.gpg

if [[ $mode == package ]] && "$RELEASE" verify "$manifest" >/dev/null &&
    [[ $(python3 -I -c 'import json, sys; print(json.load(open(sys.argv[1])).get("caddy", ""))' "$manifest") == upstream ]]; then
    update_caddy=true
fi

if [[ $mode != build ]] && $update_caddy && [[ ! -f $CADDY_LIST ]]; then
    say "Caddy"
    apt_key https://dl.cloudsmith.io/public/caddy/stable/gpg.key "$CADDY_KEY" "$CADDY_KEYRING"
    echo "deb [signed-by=$CADDY_KEYRING] https://dl.cloudsmith.io/public/caddy/stable/deb/debian any-version main" | put "$CADDY_LIST" 644 root:root
    apt-get update -q
    # Downloaded first, a server without the network after the removal would stay without its site
    apt-get install -y -q --download-only caddy
    apt-get remove -y -q caddy
    apt-get install -y -q -o Dpkg::Options::=--force-confold caddy
elif [[ $mode != build ]] && $update_caddy; then
    apt-get install -y -q -o Dpkg::Options::=--force-confold caddy
fi

if [[ $mode != build ]] && [[ -f $CADDY_LIST ]]; then
    caddy_version=$(caddy version | grep -oE '^v[0-9]+\.[0-9]+' | tr -d v || true)
    [[ $(printf '%s\n2.10\n' "$caddy_version" | sort -V | head -1) == "2.10" ]] || fail "Caddy 2.10 or newer is needed for X25519MLKEM768, this is $(caddy version)"
fi

# apt.llvm.org has a new release of the distribution some months after it came out, until then its own clang builds
if [[ $mode == source || $mode == build ]] && ! command -v "clang++-$CLANG" >/dev/null; then
    if curl -fsI --max-time 30 "https://apt.llvm.org/$codename/dists/llvm-toolchain-$codename-$CLANG/Release" >/dev/null; then
        apt_key https://apt.llvm.org/llvm-snapshot.gpg.key "$LLVM_KEY" /usr/share/keyrings/llvm.gpg
        echo "deb [signed-by=/usr/share/keyrings/llvm.gpg] https://apt.llvm.org/$codename/ llvm-toolchain-$codename-$CLANG main" | put /etc/apt/sources.list.d/llvm.list 644 root:root
        apt-get update -q
        apt-get install -y -q "clang-$CLANG"
    else
        apt-get install -y -q clang
        CLANG=$(clang --version | sed -n 's/.*clang version \([0-9]*\).*/\1/p' | head -1)
        [[ $CLANG -ge 19 ]] || fail "clang 19 or newer is needed for C++23, this is $CLANG"
    fi
fi

if [[ $mode == source || $mode == build ]]; then
say "Libraries"
mkdir -p "$DEPS" /opt/ansekai/downloads
export PKG_CONFIG_PATH="$DEPS/lib/pkgconfig"

# The libraries stay out of the paths of the system, curl of the distribution may load an ngtcp2 of its own
# The programs that need them find them by the path written into them
rm -f /etc/ld.so.conf.d/ansekai.conf

# Download a release, check it and build it with CMake into DEPS, a version that is already there is left alone
build_library() {
    local name=$1 version=$2 url=$3 sha=$4 module=$5
    shift 5

    if [[ "$(pkg-config --modversion "$module" 2>/dev/null)" == "$version" ]]; then
        echo "$name $version is there"
        return
    fi

    local archive="/opt/ansekai/downloads/$name-$version.tar"
    fetch "$url" -o "$archive"
    echo "$sha  $archive" | sha256sum -c -

    local work
    work=$(mktemp -d)
    tar -xf "$archive" -C "$work" --strip-components=1 --no-same-owner
    cmake -S "$work" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$DEPS" -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_INSTALL_RPATH="$DEPS/lib" "$@"
    cmake --build "$work/build"

    # A server that was built here may run on the libraries of before. Each new file is written beside the one of its name, and once all of them are on the
    # disk each takes its name with one rename. What says the version comes last, a run that is cut off in between builds the library again
    DESTDIR="$work/new" cmake --install "$work/build"
    local file
    local -a files
    mapfile -t files < <(cd "$work/new$DEPS" && { find . ! -type d ! -path './lib/pkgconfig/*' -printf '%P\n'; find lib/pkgconfig ! -type d; })
    [[ ${#files[@]} -gt 0 && ${files[-1]} == lib/pkgconfig/* ]] || fail "$name $version was built and installs nothing"
    for file in "${files[@]}"; do
        mkdir -p "$DEPS/$(dirname "$file")"
        cp -P --preserve=mode,links --remove-destination "$work/new$DEPS/$file" "$DEPS/$file.new"
    done
    sync -f "$DEPS"
    for file in "${files[@]}"; do mv -T "$DEPS/$file.new" "$DEPS/$file"; done
    find "$DEPS" -name '*.new' -delete
    rm -rf "${work:?}"
}

build_library nghttp3 "$NGHTTP3" "https://github.com/ngtcp2/nghttp3/releases/download/v$NGHTTP3/nghttp3-$NGHTTP3.tar.xz" "$NGHTTP3_SHA" libnghttp3 \
    -DENABLE_LIB_ONLY=ON -DENABLE_STATIC_LIB=OFF -DBUILD_TESTING=OFF
build_library ngtcp2 "$NGTCP2" "https://github.com/ngtcp2/ngtcp2/releases/download/v$NGTCP2/ngtcp2-$NGTCP2.tar.xz" "$NGTCP2_SHA" libngtcp2_crypto_ossl \
    -DENABLE_OPENSSL=ON -DENABLE_STATIC_LIB=OFF -DBUILD_TESTING=OFF
build_library cassandra "$CASSANDRA" "https://codeload.github.com/datastax/cpp-driver/tar.gz/$CASSANDRA" "$CASSANDRA_SHA" cassandra \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_CXX_FLAGS=-Wno-error -DCASS_BUILD_STATIC=OFF

pkg-config --exists libngtcp2_crypto_ossl || fail "ngtcp2 was built without its OpenSSL backend"
fi

say "Node.js"
case "$(uname -m)" in
    x86_64) node_arch=x64 node_sha=$NODE_X64_SHA ;;
    aarch64) node_arch=arm64 node_sha=$NODE_ARM64_SHA ;;
    *) fail "no Node.js for $(uname -m)" ;;
esac

# The container of release.sh has a mount of the main there, which keeps what the last build left
[[ $mode != build ]] || NODES=$NODE

# Node.js whole in a folder of its version or not at all: unpacked beside it, tried, on the disk, and then named. The pages of this server run on theirs
# until a release that was built for the new one is put in place. Root builds with it, so its files are root's: the archive names an owner of its own, who
# may be somebody on this server
get_node() {
    local home=$NODES/v$NODE_VERSION archive=/opt/ansekai/downloads/node-v$NODE_VERSION-linux-$node_arch.tar.xz part
    local -a less=()
    [[ ! -O "$home/bin/node" || "$("$home/bin/node" --version 2>/dev/null)" != "v$NODE_VERSION" ]] || return 0

    # A new server installed from a package has no folder of downloads, only a build makes it before this
    install -d -m 755 /opt/ansekai/downloads "$NODES"
    fetch "https://nodejs.org/dist/v$NODE_VERSION/${archive##*/}" -o "$archive"
    echo "$node_sha  $archive" | sha256sum -c -

    # What a run that was cut off left goes first, it has the room this needs. One that is at work keeps its own, its number is in the name
    for part in "$NODES"/.part.*; do
        [[ ! -d $part || "$(tr '\0' ' ' 2>/dev/null <"/proc/$(cut -d. -f3 <<<"${part##*/}")/cmdline" || true)" == *install.sh* ]] || rm -rf "${part:?}"
    done
    part=$(mktemp -d "$NODES/.part.$$.XXXXXXXXXX")
    # What compiles against Node.js is a third of it and for a server that builds, the old one and this one share the disk for a while
    [[ $mode == source || $mode == build ]] || less=(--exclude='*/include')
    # On a full disk tar has a line for every file, the first ones say it. The rest is read as well: nobody there to read them would end tar
    if ! tar -xJf "$archive" -C "$part" --strip-components=1 --no-same-owner "${less[@]}" 2> >(sed -n 1,3p >&2) || ! chmod 755 "$part" ||
        [[ "$("$part/bin/node" --version)" != "v$NODE_VERSION" ]] || ! sync -f "$part"; then
        rm -rf "${part:?}"
        fail "Node.js can't be unpacked or doesn't run here, this server keeps the one it has: is the disk full?"
    fi

    # One of that name that isn't it goes out of the way first, like the one an install of 1.18 wrote over. The next start still finds it when this is cut
    # off right here, and it goes with the next release
    [[ ! -e "$home" ]] || mv -T "$home" "$NODES/v0.$$"
    # Another install may have brought the same meanwhile
    if ! mv -T "$part" "$home" 2>/dev/null; then
        rm -rf "${part:?}"
        [[ "$("$home/bin/node" --version 2>/dev/null)" == "v$NODE_VERSION" ]] || fail "$home can't be made"
    fi
    sync "$NODES"
}
get_node

# age locks the copies of this server that others keep (scripts/backup.sh). The systems come with one that is too old: its keys don't hold against a quantum
# computer. The version and the sums are in age.sha256, restore.sh on the computer of the owner reads them there too
get_age() {
    local home=/opt/ansekai/age archive version sum part
    read -r sum archive < <(grep -E -- "-linux-(${node_arch/x64/amd64})\.tar\.gz$" "${RELEASE%/*}/age.sha256")
    version=${archive#age-}
    version=${version%%-linux-*}
    [[ ! -O $home/age || "$("$home/age" --version 2>/dev/null)" != "$version" ]] || return 0

    install -d -m 755 /opt/ansekai/downloads "$home" || return 1
    fetch "https://github.com/FiloSottile/age/releases/download/$version/$archive" -o "/opt/ansekai/downloads/$archive" || return 1
    echo "$sum  /opt/ansekai/downloads/$archive" | sha256sum -c - || return 1

    # Only the program that locks, tried before it gets its name
    part=$(mktemp "$home/.part.XXXXXXXXXX") || return 1
    if ! tar -xzOf "/opt/ansekai/downloads/$archive" age/age >"$part" || ! chmod 755 "$part" || [[ "$("$part" --version)" != "$version" ]] || ! sync "$part" ||
        ! mv -T "$part" "$home/age"; then
        rm -f "$part"
        return 1
    fi
    echo "age $version"
}

if [[ $mode != build ]]; then
    # A server goes on without it, and no install waits for it. Where copies are locked the next one fails and the admins hear it, here they read why
    get_age || { [[ ! -e $ETC/backup.pub ]] || notes+="age isn't here, the copies of this server for others can't be locked: run this again"$'\n'; echo "age can't be brought here, the lines above say why"; }
fi

if [[ $mode == build ]]; then
    # Only the one this build uses stays in the folder of the main
    find "$NODES" -mindepth 1 -maxdepth 1 ! -name "v$NODE_VERSION" -exec rm -rf {} +
fi

export PATH="$NODES/v$NODE_VERSION/bin:$PATH"
echo "node $(node --version)"

# The server and the sites, built here or in the container of release.sh; a site is built standalone, a release takes only what runs
build_code() {
    say "Server"
    # The linker is named, a build folder of an earlier run would keep the one it named
    cmake -S "$SRC/Ansekai/backend" -B "$SRC/Ansekai/backend/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_C_COMPILER="clang-$CLANG" -DCMAKE_CXX_COMPILER="clang++-$CLANG" -DCMAKE_LINKER_TYPE=SYSTEM -DCMAKE_BUILD_RPATH="$DEPS/lib"
    cmake --build "$SRC/Ansekai/backend/build" --target ansekai

    say "Panel"
    build_site "$SRC/Ansekai/frontend" "$ETC/panel.env"

    if [[ -n "$docs" || ( $mode == build && -d "$SRC/Docs" ) ]]; then
        say "Docs"
        build_site "$SRC/Docs" "$ETC/docs.env"
    fi
}

# Next.js reads its settings while it builds, a file that isn't there leaves the ones the container was given
# The pages wrote into the last build as a user of their own, root starts a new one instead of building on what they left there.
# In the container nobody else writes there, its cache makes the next release faster
build_site() {
    local folder=$1 settings=$2 aside
    # Out of its name first, the pages that run may still write there while it is deleted
    if [[ $mode != build && -e $folder/.next ]]; then
        aside=$(mktemp -d "$folder/.gone.XXXXXXXXXX")
        mv -T "$folder/.next" "$aside/next"
        rm -rf "${aside:?}" 2>/dev/null || true
    fi

    (
        cd "$folder"
        set -a
        # shellcheck source=/dev/null
        [[ ! -f "$settings" ]] || . "$settings"
        set +a
        npm ci --no-audit --no-fund
        npm run build
    )
}

if [[ $mode == build ]]; then
    build_code
    exit 0
fi

say "Account and folders"
id ansekai >/dev/null 2>&1 || useradd --system --home-dir "$DATA" --shell /usr/sbin/nologin ansekai
# The panel and the docs each run as a user of their own: a hole in a page would reach neither the settings nor the data nor the server,
# and one in the docs not the panel
for user in ansekai-web ansekai-docs; do
    id "$user" >/dev/null 2>&1 || useradd --system --home-dir /nonexistent --no-create-home --shell /usr/sbin/nologin "$user"
done
# The folder of the server is made here, what is in it is made with the rights of the server: whatever it left there, a link that leads nowhere or a file
# in the place of a folder, stops nothing of root and gives it nothing. Files come and go there while the server runs, one that went is no error
install -d -m 750 -o ansekai -g ansekai "$DATA"
timeout 1800 chown -R ansekai:ansekai "$DATA" 2>/dev/null || echo "some files in $DATA went while they were looked at, or it has too many to look at each"
for folder in storage cache update; do
    # A link that leads to a folder is never touched, whoever made it: there may be files in it
    [[ ! -L $DATA/$folder || ! -d $DATA/$folder ]] || continue

    # A folder stays. Anything else keeps the server from starting: it goes out of the way under another name. A link of storage to a disk that is away
    # doesn't come here when fstab, a mount unit or the settings name the disk, it ended this run at its beginning
    note=$(timeout 60 runuser -u ansekai -- bash -c '
        [[ ! -d $1 || -w $1 && -x $1 ]] || chmod u+rwx "$1"
        [[ ! -d $1 ]] || exit 0
        if [[ -e $1 || -L $1 ]]; then
            aside=$1.aside-$(date -u +%Y%m%d%H%M%S)
            mv -T "$1" "$aside" || exit 1
            echo "$1 was no folder, it is $aside now and the server has a new empty one"
        fi
        mkdir "$1"' - "$DATA/$folder" 2>&1 8>&- | head -c 2000 | tr -dc '[:print:]\n') || note="$note
$DATA/$folder can't be made, the server says what is wrong with it"
    [[ -z $note ]] || { echo "$note"; notes+="$note"$'\n'; }
done
mkdir -p "$ETC/tls"
chown root:ansekai "$ETC" "$ETC/tls"
chmod 750 "$ETC" "$ETC/tls"

# The key that locks the secrets in the database. An existing one stays: what it locked can't be opened without it. Back it up, but not next to the
# backups of the database: a backup that leaks with its key gives both
if [[ ! -s "$ETC/secret.key" ]]; then
    openssl rand -hex 32 | put "$ETC/secret.key" 640 root:ansekai
    echo "wrote $ETC/secret.key, back it up apart from the backups of the database"
fi
chown root:ansekai "$ETC/secret.key"
chmod 640 "$ETC/secret.key"

# The key this server signs its locked copies with. Who keeps them knows its public half from the owner, not from this server: a new one is a stranger to
# them until restore.sh keys ran again, so an existing one stays
if [[ ! -s "$ETC/backup-sign.key" ]]; then
    openssl genpkey -algorithm ed25519 | put "$ETC/backup-sign.key" 600 root:root
fi
if openssl pkey -in "$ETC/backup-sign.key" -noout 2>/dev/null; then
    openssl pkey -in "$ETC/backup-sign.key" -pubout | put "$ETC/backup-sign.pub" 644 root:root
else
    notes+="$ETC/backup-sign.key isn't a key, no copy of this server can be signed. Delete it, run this again, and then restore.sh keys on your computer"$'\n'
fi

if [[ $mode == release ]]; then
    say "Release"
    "$RELEASE" build "$here"
    # The nodes don't see it yet, latest.json moves to it once it answers here
    manifest=$(readlink -f /opt/ansekai/releases/built.json)
    [[ ! -e $RELEASED ]] || bring_tools

    # The rooms of the main end before it installs like on any server, it takes rooms again whatever happens next
    if [[ $now == false ]]; then
        say "Rooms"
        drained=true
        "$RELEASE" drain
    fi
fi

# The system takes its updates now, the rooms ended and everything restarts after this anyway; nothing restarts on its own
if [[ $mode != build ]]; then
    say "Updates of the system"
    apt-get -y -q -o Dpkg::Options::=--force-confold upgrade
    ! command -v /usr/local/sbin/ansekai-os-check >/dev/null || /usr/local/sbin/ansekai-os-check || true
fi

# From here to the health check a restart of the server takes no release of its own
[[ $mode != release && $mode != package ]] || one_at_a_time

say "PostgreSQL"
systemctl enable --now postgresql

if [[ ! -f "$ETC/ansekai.env" ]]; then
    # Written once, the mail server and Google go in here by hand and stay
    # A secret is never an argument of a program: ps shows those to every user of the server. Bash puts it in, a builtin isn't a process
    env_text=$(sed -e "s|@DOMAIN@|$domain|g" -e "s|@REGION@|$region|g" "$(dirname "$RELEASE")/ansekai.env.template")
    printf '%s\n' "${env_text//@PASSWORD@/$(openssl rand -hex 24)}" | put "$ETC/ansekai.env" 640 root:ansekai
    echo "wrote $ETC/ansekai.env, put the mail server in it"
fi

# The role takes the password of the file on every run, an ansekai role from before or a database put back from a backup can't keep the server out
password=$(sed -n 's|^DATABASE_URL=postgresql://ansekai:\([^@]*\)@.*|\1|p' "$ETC/ansekai.env")
[[ -n "$password" ]] || fail "DATABASE_URL in $ETC/ansekai.env isn't postgresql://ansekai:<password>@..., install.sh only looks after its own role"

# The password goes to psql on its input, as an argument ps would show it
if as_postgres psql -tAc "SELECT 1 FROM pg_roles WHERE rolname = 'ansekai'" | grep -q 1; then
    as_postgres psql -q -v ON_ERROR_STOP=1 <<<"ALTER ROLE ansekai LOGIN PASSWORD '$password'"
else
    as_postgres psql -q -v ON_ERROR_STOP=1 <<<"CREATE ROLE ansekai LOGIN PASSWORD '$password'"
fi

as_postgres psql -tAc "SELECT 1 FROM pg_database WHERE datname = 'ansekai'" | grep -q 1 || as_postgres createdb -O ansekai ansekai

# After the database, the release brings it to its build before anything switches: the server that runs goes on until then
if [[ $mode == release || $mode == package ]]; then
    say "Install the release"
    # Another install may have tidied it away while the rooms ended
    get_node
    unchecked=true
    "$RELEASE" apply "$manifest" --no-restart
    # The settings, scripts and units around the server change from here on. Until they are done they are of no release: whatever stops this run, the next
    # start of the server or the next update does them again
    "$RELEASE" system changes
fi

# The address and the ports follow the options, everything else in the file stays as it was written.
# The value goes through the environment of awk, not its arguments: the secret of the frontend is one of them
set_env() {
    local text

    if grep -q "^$1=" "$ETC/ansekai.env"; then
        text=$(NAME="$1" VALUE="$2" awk 'index($0, ENVIRON["NAME"] "=") == 1 { print ENVIRON["NAME"] "=" ENVIRON["VALUE"]; next } { print }' "$ETC/ansekai.env")
    else
        text=$(cat "$ETC/ansekai.env")
        text+=$'\n'"$1=$2"
    fi

    # The mail server and the keys of Paddle are in it and nowhere else
    [[ "$text" == "$(cat "$ETC/ansekai.env")" ]] || printf '%s\n' "$text" | put "$ETC/ansekai.env" 640 root:ansekai
}

set_env ANSEKAI_PUBLIC_URL "https://$domain"
set_env ANSEKAI_NODE_NAME "${game_domain:-$domain}"
set_env ANSEKAI_PORT "$server_port"
set_env ANSEKAI_TLS_PORT "$tls_port"
set_env ANSEKAI_TCP_PORT "$tcp_port"
set_env ANSEKAI_UDP_PORT "$udp_port"

# Caddy and the panel send it: only with it the server believes the visitor they name, or that a request is of this machine.
# A proxy of its own that passes the headers of its visitors on can't make the internet look local. Made once and kept
frontend_secret=$(sed -n 's|^ANSEKAI_FRONTEND_SECRET=\(.*\)|\1|p' "$ETC/ansekai.env")

if [[ -z "$frontend_secret" ]]; then
    frontend_secret=$(openssl rand -hex 32)
    set_env ANSEKAI_FRONTEND_SECRET "$frontend_secret"
fi

# A yes or no of the database, t or f, empty when it doesn't answer. Asked as the role of the server, never as postgres, like release.sh does
answer_of() {
    local url
    url=$(sed -n 's|^DATABASE_URL=||p' "$ETC/ansekai.env")
    PGPASSWORD="$password" PGCONNECT_TIMEOUT=10 timeout 30 psql -X -tAc "$1" "${url/":$password@"/@}" 2>/dev/null | head -c 1 || true
}

# Whether this server still waits for its setup page, one that has no tables yet does
waits_for_setup() {
    [[ "$(answer_of "SELECT to_regclass('site_settings') IS NULL")" == t || "$(answer_of "SELECT setup_done FROM site_settings LIMIT 1")" == f ]]
}

# The setup page asks for this code: only who reads the settings of this server has it, not everyone with an account on it. Made once and kept
setup_token=$(sed -n 's|^ANSEKAI_SETUP_TOKEN=\(.*\)|\1|p' "$ETC/ansekai.env")

if [[ -z "$setup_token" ]] && waits_for_setup; then
    setup_token=$(openssl rand -hex 24)
    set_env ANSEKAI_SETUP_TOKEN "$setup_token"
fi

# The panel and the docs only know addresses, they are written again every time, the ones of the docs once Caddy has their door.
# The panel holds the secret of the frontend: systemd reads the file as root before it starts the pages, nothing else needs it.
put "$ETC/panel.env" 600 root:root <<EOF
PORT=$panel_port
HOSTNAME=127.0.0.1
ANSEKAI_BACKEND_URL=http://127.0.0.1:$server_port
ANSEKAI_TRUST_PROXY=true
ANSEKAI_FRONTEND_SECRET=$frontend_secret
EOF

if [[ $mode == source ]]; then
    build_code

    say "Database"
    bash "$DEPLOY/scripts/migrate.sh" /opt/ansekai

    # The pages write their own cache while they run
    chown -R ansekai-web:ansekai-web "$SRC/Ansekai/frontend/.next" || true
    [[ -z "$docs" ]] || chown -R ansekai-docs:ansekai-docs "$SRC/Docs/.next" || true
    "$RELEASE" node "v$NODE_VERSION"
fi

say "Services"
# The release tool and the units come first, now the ones of the release itself
put /usr/local/sbin/ansekai-release 755 root:root <"$DEPLOY/release.sh"
for unit in "$DEPLOY"/systemd/*; do
    put "/etc/systemd/system/${unit##*/}" 644 root:root <"$unit"
done
put /usr/local/sbin/ansekai-sync-certs 755 root:root <"$DEPLOY/scripts/sync-certs.sh"
put /usr/local/sbin/ansekai-backup 755 root:root <"$DEPLOY/scripts/backup.sh"
put /usr/local/sbin/ansekai-copies 755 root:root <"$DEPLOY/scripts/copies.py"
put /usr/local/sbin/ansekai-os-check 755 root:root <"$DEPLOY/scripts/os-check.sh"
put /usr/local/sbin/ansekai-firewall 755 root:root <"$DEPLOY/scripts/firewall.sh"
put "$ETC/domain" 644 root:root <<<"$domain"

# The certificate of the game ports is the one of the name game clients reach them on
if [[ -n "$game_domain" ]]; then
    put "$ETC/game-domain" 644 root:root <<<"$game_domain"
else
    rm -f "$ETC/game-domain"
fi

# The addresses of Cloudflare, read again on every run; the last list stays when they can't be read or aren't addresses
if $cloudflare; then
    for family in v4 v6; do
        if curl -fsS --max-time 20 "https://www.cloudflare.com/ips-$family" -o "$ETC/cloudflare-ips-$family.new" && [[ -s "$ETC/cloudflare-ips-$family.new" ]] &&
            ! grep -qvE '^([0-9a-fA-F.:]+/[0-9]{1,3})?$' "$ETC/cloudflare-ips-$family.new"; then
            put "$ETC/cloudflare-ips-$family" 644 root:root <"$ETC/cloudflare-ips-$family.new"
        fi

        [[ -s "$ETC/cloudflare-ips-$family" ]] || fail "the addresses of Cloudflare can't be read from https://www.cloudflare.com/ips-$family"
    done
fi

cloudflare_ranges() { cat "$ETC/cloudflare-ips-v4" "$ETC/cloudflare-ips-v6" | tr -s ' \n' ' '; }

# The kernel holds up under floods, one address can't take the game ports for itself
put /etc/sysctl.d/90-ansekai.conf 644 root:root <"$DEPLOY/guard/sysctl.conf"
sysctl -q --system >/dev/null || true
{
    sed -e "s|@TLS_PORT@|$tls_port|g" -e "s|@TCP_PORT@|$tcp_port|g" -e "s|@UDP_PORT@|$udp_port|g" "$DEPLOY/guard/guard.nft.template"

    if $cloudflare; then
        echo "add element inet ansekai_guard cloudflare4 { $(paste -sd, "$ETC/cloudflare-ips-v4") }"
        echo "add element inet ansekai_guard cloudflare6 { $(paste -sd, "$ETC/cloudflare-ips-v6") }"
    fi
} | put "$ETC/guard.nft" 644 root:root

# The nights count from here, a timer that never runs is told to the admins as well
[[ -f /var/lib/ansekai-release/backup.json ]] ||
    { mkdir -p /var/lib/ansekai-release && printf '{"at": 0, "ok": true, "good": %s, "message": ""}\n' "$(date +%s)" | put /var/lib/ansekai-release/backup.json 644 root:root; }

systemctl daemon-reload
turn_on ansekai-backend ansekai-panel ansekai-certs.timer ansekai-backup.timer ansekai-copies.timer ansekai-guard ansekai-release-check
# The rollout of the main asks a node for its release through a file, a unit of root takes it
systemctl reset-failed ansekai-release-take.service 2>/dev/null || true
turn_on --now ansekai-release-take.path

# Updates of the system go in with a release, after the rooms ended: unattended-upgrades restarted PostgreSQL and the server
# under every game at once. apt-daily.timer still fetches the lists, ansekai-os-check counts the security updates that wait
# and the server alerts the admins when one waits a week
rm -f /etc/systemd/system/apt-daily-upgrade.timer.d/ansekai.conf
systemctl disable --now apt-daily-upgrade.timer 2>/dev/null || true
systemctl daemon-reload
turn_on --now ansekai-os-check.timer ansekai-firewall.timer
command -v nft >/dev/null || apt-get install -y -q nftables
start_anew ansekai-guard

# --no-docs after a run with docs stops them
if [[ -n "$docs" ]]; then
    turn_on ansekai-docs
else
    systemctl disable --now ansekai-docs 2>/dev/null || true
fi

say "Caddy"

# The page Caddy shows while the panel or the server is away, with the docs when this server has them
mkdir -p /opt/ansekai/errors
sed -e "s|@DOCS_URL@|${docs:+https://$docs}|g" "$DEPLOY/errors/502.html" | put /opt/ansekai/errors/502.html 644 root:root

# It holds the secret of the frontend, only Caddy reads it. A new file beside the old one: that one came with the package of Caddy and is
# open to everyone, and it stays in use until Caddy says the new one is good
caddyfile=$(mktemp /etc/caddy/.Caddyfile.XXXXXXXXXX)
chown root:caddy "$caddyfile"
chmod 640 "$caddyfile"
{
    # Behind Cloudflare the visitor is in CF-Connecting-IP, only an address of Cloudflare may say so
    trusted=""
    ! $cloudflare || trusted="trusted_proxies static $(cloudflare_ranges)\n\t\tclient_ip_headers CF-Connecting-IP"

    # The secret goes in by bash, as an argument of sed ps would show it
    caddy_text=$(sed -e "s|@DOMAIN@|$domain|g" -e "s|@EMAIL@|$email|g" -e "s|@SERVER_PORT@|$server_port|g" -e "s|@PANEL_PORT@|$panel_port|g" -e "s|@TRUSTED@|$trusted|" -e "s|@LOCAL_CERTS@|$($local_certs && echo local_certs)|" "$DEPLOY/Caddyfile.template")
    printf '%s\n' "${caddy_text//@FRONTEND_SECRET@/$frontend_secret}"

    # Only for its certificate, game clients reach this name on the game ports
    if [[ -n "$game_domain" ]]; then
        printf '\n%s {\n\tredir https://%s{uri}\n}\n' "$game_domain" "$domain"
    fi

    if [[ -n "$docs" ]]; then
        caddy_text=$(sed -e "s|@DOCS@|$docs|g" -e "s|@DOCS_PORT@|$docs_port|g" -e "s|@DOCS_API_PORT@|$docs_api_port|g" -e "s|@SERVER_PORT@|$server_port|g" "$DEPLOY/Caddyfile.docs.template")
        printf '%s\n' "${caddy_text//@FRONTEND_SECRET@/$frontend_secret}"
    fi
} >"$caddyfile"
caddy validate --config "$caddyfile" --adapter caddyfile || { rm -f "$caddyfile"; fail "Caddy doesn't take the settings made for it, the lines above say why"; }
sync "$caddyfile"
mv "$caddyfile" /etc/caddy/Caddyfile
check_ports
systemctl enable caddy

# A reload can take Caddy down with it, it did once on the main, so a failed one gets a real restart
# Neither may hang the install: a reload waited forever on a certificate ACME kept refusing
if ! timeout 120 systemctl reload-or-restart caddy || ! systemctl is-active --quiet caddy; then
    echo "Caddy didn't reload in time, it restarts"
    systemctl reset-failed caddy 2>/dev/null || true
    timeout 120 systemctl restart caddy || true
fi

if ! systemctl is-active --quiet caddy; then
    echo
    echo "Caddy didn't start, its last lines:"
    journalctl -u caddy --no-pager -n 15 -o cat
    fail "the lines above say why, fix that and run this again: the builds are done and go fast now"
fi

# The docs hold no secret: they read their pages through a door of Caddy, which adds it to that and nothing else, see Caddyfile.docs.template. Their
# settings change only once Caddy has the door, the ones of before lead to the server itself or to the same door and work until then
put "$ETC/docs.env" 600 root:root <<EOF
PORT=$docs_port
HOSTNAME=127.0.0.1
ANSEKAI_BACKEND_URL=http://127.0.0.1:$docs_api_port
ANSEKAI_TRUST_PROXY=true
ANSEKAI_SITE_URL=https://$domain
EOF

if $firewall; then
    say "Firewall"
    apt-get install -y -q ufw

    # SSH first, a firewall that shuts out the session that turns it on is the worst way to lose a server
    ssh_ports=$(sshd -T 2>/dev/null | awk '$1 == "port" { print $2 }' || true)

    for port in ${ssh_ports:-22}; do
        ufw allow "$port/tcp"
    done

    # Game ports that moved since the last run are closed again
    [[ "$old_tls_port" == "$tls_port" ]] || { ufw delete allow "$old_tls_port/tcp" || true; ufw delete allow "$old_tls_port/udp" || true; }
    [[ "$old_tcp_port" == "$tcp_port" ]] || ufw delete allow "$old_tcp_port/tcp" || true
    [[ "$old_udp_port" == "$udp_port" ]] || ufw delete allow "$old_udp_port/udp" || true

    ufw allow 80/tcp              # Caddy, certificates and the redirect to HTTPS

    # The rules of Cloudflare go and come back with the list of this run
    ufw status numbered | sed -n 's/^\[ *\([0-9]*\)\].*ansekai-cloudflare.*/\1/p' | sort -rn | while read -r rule; do
        ufw --force delete "$rule" >/dev/null
    done

    if $cloudflare; then
        # The site only through Cloudflare, an attacker who knows the address of this server can't go around it
        ufw delete allow 443/tcp >/dev/null 2>&1 || true
        ufw delete allow 443/udp >/dev/null 2>&1 || true

        for range in $(cloudflare_ranges); do
            ufw allow proto tcp from "$range" to any port 443 comment ansekai-cloudflare >/dev/null
        done
    else
        ufw allow 443/tcp         # The site, the panel and the API
        ufw allow 443/udp         # HTTP/3 of Caddy
    fi

    ufw allow "$tls_port/tcp"     # HTTPS of game clients, it hands out the keys of TCP and UDP
    ufw allow "$tls_port/udp"     # WebTransport
    ufw allow "$tcp_port/tcp"     # Game clients on TCP
    ufw allow "$udp_port/udp"     # Game clients on UDP

    ufw --force enable

    # The other servers of the network: gossip and the calls of members, from their addresses only. The server writes where the
    # members are and ansekai-firewall follows it every minute, --members adds addresses on top; this run opens what is known now
    /usr/local/sbin/ansekai-firewall 8>&-
fi

say "Certificate"
# Caddy gets it once the domain points here, the game ports start with it. The name of a server that is brought back still leads somewhere else
for _ in $(seq 1 "$($filling && echo 1 || echo 36)"); do
    /usr/local/sbin/ansekai-sync-certs 8>&- && break
    $filling || sleep 5
done

[[ -f "$ETC/tls.env" ]] || echo "no certificate yet: check that $domain points to this server, ansekai-certs.timer tries again every hour"

[[ $mode != release && $mode != package ]] || "$RELEASE" system done

# Of a release the health check below decides, it takes the one before back
for unit in ansekai-backend ansekai-panel ${docs:+ansekai-docs}; do
    start_anew "$unit" || [[ $mode == release || $mode == package ]] || fail "$unit doesn't start, look at journalctl -u $unit"
done
turn_on --now ansekai-certs.timer ansekai-backup.timer ansekai-copies.timer

# The first start has the check of the release then, like after a power cut in the middle of an install
if $filling; then
    unchecked=false
    say "Done"
    echo "everything is installed and nothing was started: restore.sh brings the database and the files, then the server starts"
    exit 0
fi

# A release that doesn't answer goes back to the one before, the server never stays down on a bad release
if [[ $mode == release || $mode == package ]]; then
    say "Health"
    # It goes back by itself and says so, and on the main the nodes get the release from here on. A run that is stopped before that ended takes the
    # release back like at any point before
    # Its last line says how that ended, there is nothing left to take back. With 75 the release stays on trial until the machine has its disk or its
    # database again
    "$RELEASE" confirm || { [[ ! $? =~ ^(1|75)$ ]] || unchecked=false; exit 1; }
    unchecked=false
    echo "the release answers"
fi

say "Done"
cat <<EOF
The site: https://$domain${docs:+
The docs: https://$docs}

EOF
[[ -z $notes ]] || printf 'Look at this:\n%s\n' "$notes"

if [[ -n "$setup_token" ]] && waits_for_setup; then
    # The code goes to who installs, and to logs of root alone. An install the server started itself writes to the journal as well
    shown=$setup_token
    [[ -z "${ANSEKAI_HIDE_CODE:-}" && ( -z "${INVOCATION_ID:-}" || -f /dev/stdout ) ]] || shown="(ANSEKAI_SETUP_TOKEN, only root reads it)"
    cat <<EOF
Until the setup is done the site only answers this machine. From your computer:
  ssh -L $panel_port:127.0.0.1:$panel_port root@<this server>
then open http://localhost:$panel_port/setup. The page asks for the setup code of this server:
  $shown
It is ANSEKAI_SETUP_TOKEN in $ETC/ansekai.env. Pick Main and keep the address of the admin side it shows, or Node with a one-time code
from the Network page of the main for a server that joins its network.

EOF
fi

[[ -e $ETC/backup.pub ]] || printf 'The backups stay on this server, a disk that dies takes them along. To keep locked copies on others: deploy/restore.sh keys on your computer\n\n'

cat <<EOF
Game clients reach HTTPS and WebTransport on ${game_domain:-$domain}:$tls_port, TCP on $tcp_port and UDP on $udp_port.
An update is: $(case $mode in
    release) echo "git pull here, then $0 --release; the other servers: ship.sh" ;;
    package) echo "ship.sh on the main, or ansekai-release update here" ;;
    *) echo "$0" ;;
esac)

Signing in sends a code by mail: put the mail server in $ETC/ansekai.env, then
  systemctl restart ansekai-backend
Until then the codes are in: journalctl -u ansekai-backend
EOF
