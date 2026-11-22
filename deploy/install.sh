#!/usr/bin/env bash
# Sets up Ansekai on a server or updates it, run as root after push.sh copied the code to /opt/ansekai/src
# Every step can run again: what is there stays, the settings in /etc/ansekai keep what was edited by hand
#
#   install.sh --domain play.example.com --email admin@example.com [--docs docs.example.com] [--region Europe] [--no-firewall]

set -euo pipefail

SRC=/opt/ansekai/src           # Ansekai, Tsunagi, Kura and Docs side by side, as on the machine of a developer
DEPS=/opt/ansekai/deps         # Libraries built here, the ones of the distribution are too old or missing
NODE=/opt/ansekai/node
DATA=/var/lib/ansekai
ETC=/etc/ansekai
DEPLOY="$SRC/Ansekai/deploy"

CLANG=21                       # From apt.llvm.org, the code is C++23
NGHTTP3=1.18.0
NGHTTP3_SHA=aad782c23d3f01bd4bb52c8bac7a553b631ef8115fd1612703df6183449fef19
NGTCP2=1.25.0
NGTCP2_SHA=2a34d2484ba17847a5d11965704e9dd0fac4c6d8efc75ffe1ec7de66d8c6b6fb
CASSANDRA=2.17.1
CASSANDRA_SHA=e6ab5f5c60a916dd6c0dd9a19a883a4a1ab3d6b4e95cab925a186fecff08344e
NODE_LINE=latest-v24.x         # The LTS line of Node.js, the panel needs 20.9 or newer

domain=""
email=""
docs=""
region="Europe"
firewall=true

say() { printf '\n\033[1m== %s\033[0m\n' "$*"; }
fail() { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --domain) domain="$2"; shift 2 ;;
        --email) email="$2"; shift 2 ;;
        --docs) docs="$2"; shift 2 ;;
        --region) region="$2"; shift 2 ;;
        --no-firewall) firewall=false; shift ;;
        *) fail "unknown option $1" ;;
    esac
done

[[ $EUID -eq 0 ]] || fail "run as root"
[[ -n "$domain" && -n "$email" ]] || fail "--domain and --email are needed"

# Run from a clone somewhere else, like a home folder: the code goes to SRC first, the services can't read a home folder
here=$(cd "$(dirname "$(readlink -f "$0")")/../.." && pwd)

if [[ "$here" != "$SRC" ]]; then
    command -v rsync >/dev/null || { apt-get update -q && apt-get install -y -q rsync; }
    mkdir -p "$SRC"

    # A clone of the docs from GitHub is named Ansekai-Docs, here it is Docs either way
    for repository in Ansekai Tsunagi Kura Docs:Docs Ansekai-Docs:Docs; do
        from=${repository%%:*}
        to=${repository##*:}
        [[ -d "$here/$from" ]] || continue
        echo "copying $here/$from to $SRC/$to"
        rsync -a --delete --exclude=.git/ --exclude=build/ --exclude=node_modules/ --exclude=.next/ --exclude=.env --exclude=.env.local \
            --exclude=automation/ --exclude=build.sh --exclude=/SDKs/ --exclude=/backend/storage/ --exclude=/backend/cache/ \
            --exclude=tsconfig.tsbuildinfo "$here/$from/" "$SRC/$to/"
    done
fi
[[ -d "$SRC/Ansekai" && -d "$SRC/Tsunagi" && -d "$SRC/Kura" ]] || fail "$SRC needs Ansekai, Tsunagi and Kura, push.sh copies them"
[[ -z "$docs" || -d "$SRC/Docs" ]] || fail "--docs needs the docs next to Ansekai, as Docs or Ansekai-Docs"

# The machine
. /etc/os-release
codename="${VERSION_CODENAME:-}"
[[ "$ID" == "debian" || "$ID" == "ubuntu" ]] || fail "this script knows Debian 13 and Ubuntu 26.04, this is $PRETTY_NAME"

# io_uring with multishot receives came in 6.0
kernel=$(uname -r | cut -d. -f1-2)
[[ $(printf '%s\n6.0\n' "$kernel" | sort -V | head -1) == "6.0" ]] || fail "Linux 6.0 or newer is needed for io_uring, this is $kernel"

say "Packages"
export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -y -q build-essential cmake ninja-build pkg-config git curl ca-certificates gnupg rsync xz-utils python3 \
    libssl-dev libpq-dev libcurl4-openssl-dev liburing-dev libuv1-dev zlib1g-dev \
    postgresql caddy

# Argon2 needs OpenSSL 3.2, QUIC of OpenSSL itself came in 3.5
openssl_version=$(pkg-config --modversion openssl)
[[ $(printf '%s\n3.5\n' "$openssl_version" | sort -V | head -1) == "3.5" ]] || fail "OpenSSL 3.5 or newer is needed, this is $openssl_version: use Debian 13 or Ubuntu 26.04"

# apt.llvm.org has a new release of the distribution some months after it came out, until then its own clang builds
if ! command -v "clang++-$CLANG" >/dev/null; then
    if curl -fsI "https://apt.llvm.org/$codename/dists/llvm-toolchain-$codename-$CLANG/Release" >/dev/null; then
        curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key | gpg --dearmor --yes -o /usr/share/keyrings/llvm.gpg
        echo "deb [signed-by=/usr/share/keyrings/llvm.gpg] https://apt.llvm.org/$codename/ llvm-toolchain-$codename-$CLANG main" >/etc/apt/sources.list.d/llvm.list
        apt-get update -q
        apt-get install -y -q "clang-$CLANG"
    else
        apt-get install -y -q clang
        CLANG=$(clang --version | sed -n 's/.*clang version \([0-9]*\).*/\1/p' | head -1)
        [[ $CLANG -ge 19 ]] || fail "clang 19 or newer is needed for C++23, this is $CLANG"
    fi
fi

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
    curl -fsSL "$url" -o "$archive"
    echo "$sha  $archive" | sha256sum -c -

    local work
    work=$(mktemp -d)
    tar -xf "$archive" -C "$work" --strip-components=1
    cmake -S "$work" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$DEPS" -DCMAKE_INSTALL_LIBDIR=lib \
        -DCMAKE_INSTALL_RPATH="$DEPS/lib" "$@"
    cmake --build "$work/build"
    cmake --install "$work/build"
    rm -rf "$work"
}

build_library nghttp3 "$NGHTTP3" "https://github.com/ngtcp2/nghttp3/releases/download/v$NGHTTP3/nghttp3-$NGHTTP3.tar.xz" "$NGHTTP3_SHA" libnghttp3 \
    -DENABLE_LIB_ONLY=ON -DENABLE_STATIC_LIB=OFF -DBUILD_TESTING=OFF
build_library ngtcp2 "$NGTCP2" "https://github.com/ngtcp2/ngtcp2/releases/download/v$NGTCP2/ngtcp2-$NGTCP2.tar.xz" "$NGTCP2_SHA" libngtcp2_crypto_ossl \
    -DENABLE_OPENSSL=ON -DENABLE_STATIC_LIB=OFF -DBUILD_TESTING=OFF
build_library cassandra "$CASSANDRA" "https://codeload.github.com/datastax/cpp-driver/tar.gz/$CASSANDRA" "$CASSANDRA_SHA" cassandra \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_CXX_FLAGS=-Wno-error -DCASS_BUILD_STATIC=OFF

pkg-config --exists libngtcp2_crypto_ossl || fail "ngtcp2 was built without its OpenSSL backend"

say "Node.js"
case "$(uname -m)" in
    x86_64) node_arch=x64 ;;
    aarch64) node_arch=arm64 ;;
    *) fail "no Node.js for $(uname -m)" ;;
esac

sums=$(curl -fsSL "https://nodejs.org/dist/$NODE_LINE/SHASUMS256.txt")
node_file=$(awk -v arch="$node_arch" '$2 ~ "^node-v[0-9.]+-linux-" arch ".tar.xz$" { print $2 }' <<<"$sums")
node_version=${node_file#node-}
node_version=${node_version%%-linux*}

if [[ "$("$NODE/bin/node" --version 2>/dev/null)" != "$node_version" ]]; then
    curl -fsSL "https://nodejs.org/dist/$NODE_LINE/$node_file" -o "/opt/ansekai/downloads/$node_file"
    (cd /opt/ansekai/downloads && grep " $node_file\$" <<<"$sums" | sha256sum -c -)
    rm -rf "$NODE"
    mkdir -p "$NODE"
    tar -xJf "/opt/ansekai/downloads/$node_file" -C "$NODE" --strip-components=1
fi

export PATH="$NODE/bin:$PATH"
echo "node $(node --version)"

say "Account and folders"
id ansekai >/dev/null 2>&1 || useradd --system --home-dir "$DATA" --shell /usr/sbin/nologin ansekai
mkdir -p "$DATA/storage" "$DATA/cache" "$DATA/backups" "$ETC/tls"
chown -R ansekai:ansekai "$DATA"
chmod 750 "$DATA"
chown root:ansekai "$ETC" "$ETC/tls"
chmod 750 "$ETC" "$ETC/tls"

say "PostgreSQL"
systemctl enable --now postgresql

if [[ ! -f "$ETC/ansekai.env" ]]; then
    password=$(openssl rand -hex 24)

    if runuser -u postgres -- psql -tAc "SELECT 1 FROM pg_roles WHERE rolname = 'ansekai'" | grep -q 1; then
        runuser -u postgres -- psql -qc "ALTER ROLE ansekai PASSWORD '$password'"
    else
        runuser -u postgres -- psql -qc "CREATE ROLE ansekai LOGIN PASSWORD '$password'"
    fi

    runuser -u postgres -- psql -tAc "SELECT 1 FROM pg_database WHERE datname = 'ansekai'" | grep -q 1 || runuser -u postgres -- createdb -O ansekai ansekai

    # Written once, the mail server and Google go in here by hand and stay
    umask 027
    sed -e "s|@DOMAIN@|$domain|g" -e "s|@REGION@|$region|g" -e "s|@PASSWORD@|$password|g" "$DEPLOY/ansekai.env.template" >"$ETC/ansekai.env"
    umask 022
    chown root:ansekai "$ETC/ansekai.env"
    chmod 640 "$ETC/ansekai.env"
    echo "wrote $ETC/ansekai.env, put the mail server in it"
fi

# The panel and the docs only know addresses, they are written again every time
docs_url=${docs:+https://$docs}
cat >"$ETC/panel.env" <<EOF
PORT=3000
HOSTNAME=127.0.0.1
ANSEKAI_BACKEND_URL=http://127.0.0.1:4000
ANSEKAI_TRUST_PROXY=true
NEXT_PUBLIC_DOCS_URL=$docs_url
EOF
cat >"$ETC/docs.env" <<EOF
PORT=3001
HOSTNAME=127.0.0.1
ANSEKAI_BACKEND_URL=http://127.0.0.1:4000
ANSEKAI_TRUST_PROXY=true
ANSEKAI_SITE_URL=https://$domain
EOF

say "Server"
# The linker is named, a build folder of an earlier run would keep the one it named
cmake -S "$SRC/Ansekai/backend" -B "$SRC/Ansekai/backend/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="clang-$CLANG" -DCMAKE_CXX_COMPILER="clang++-$CLANG" -DCMAKE_LINKER_TYPE=SYSTEM -DCMAKE_BUILD_RPATH="$DEPS/lib"
cmake --build "$SRC/Ansekai/backend/build" --target ansekai

# Next.js reads its settings while it builds, NEXT_PUBLIC ones end up in the pages
build_site() {
    local folder=$1 settings=$2

    (
        cd "$folder"
        set -a
        . "$settings"
        set +a
        npm ci --no-audit --no-fund
        npm run build
    )
}

say "Panel"
build_site "$SRC/Ansekai/frontend" "$ETC/panel.env"

if [[ -n "$docs" ]]; then
    say "Docs"
    build_site "$SRC/Docs" "$ETC/docs.env"
fi

# The pages write their own cache while they run
chown -R ansekai:ansekai "$SRC/Ansekai/frontend/.next"
[[ -z "$docs" ]] || chown -R ansekai:ansekai "$SRC/Docs/.next"

say "Services"
install -m 755 "$DEPLOY/scripts/sync-certs.sh" /usr/local/sbin/ansekai-sync-certs
install -m 755 "$DEPLOY/scripts/backup.sh" /usr/local/sbin/ansekai-backup
echo "$domain" >"$ETC/domain"

for unit in "$DEPLOY"/systemd/*; do
    install -m 644 "$unit" /etc/systemd/system/
done

systemctl daemon-reload
systemctl enable ansekai-backend ansekai-panel ansekai-certs.timer ansekai-backup.timer
[[ -z "$docs" ]] || systemctl enable ansekai-docs

say "Caddy"
{
    sed -e "s|@DOMAIN@|$domain|g" -e "s|@EMAIL@|$email|g" "$DEPLOY/Caddyfile.template"

    if [[ -n "$docs" ]]; then
        sed -e "s|@DOCS@|$docs|g" "$DEPLOY/Caddyfile.docs.template"
    fi
} >/etc/caddy/Caddyfile
caddy validate --config /etc/caddy/Caddyfile --adapter caddyfile
systemctl enable caddy
systemctl reload-or-restart caddy

if $firewall; then
    say "Firewall"
    apt-get install -y -q ufw

    # SSH first, a firewall that shuts out the session that turns it on is the worst way to lose a server
    ssh_ports=$(sshd -T 2>/dev/null | awk '$1 == "port" { print $2 }')

    for port in ${ssh_ports:-22}; do
        ufw allow "$port/tcp"
    done

    ufw allow 80/tcp       # Caddy, certificates and the redirect to HTTPS
    ufw allow 443/tcp      # The site, the panel and the API
    ufw allow 443/udp      # HTTP/3 of Caddy
    ufw allow 4443/tcp     # HTTPS of game clients, it hands out the keys of TCP and UDP
    ufw allow 4443/udp     # WebTransport
    ufw allow 4001/tcp     # Game clients on TCP
    ufw allow 4002/udp     # Game clients on UDP
    ufw --force enable
fi

say "Certificate"
# Caddy gets it once the domain points here, the game ports start with it
for _ in $(seq 1 36); do
    /usr/local/sbin/ansekai-sync-certs && break
    sleep 5
done

[[ -f "$ETC/tls.env" ]] || echo "no certificate yet: check that $domain points to this server, ansekai-certs.timer tries again every hour"

systemctl restart ansekai-backend
systemctl restart ansekai-panel
[[ -z "$docs" ]] || systemctl restart ansekai-docs
systemctl start ansekai-certs.timer ansekai-backup.timer

say "Done"
cat <<EOF
The site: https://$domain${docs:+
The docs: https://$docs}

Until the setup is done the site only answers this machine. From your computer:
  ssh -L 3000:127.0.0.1:3000 root@<this server>
then open http://localhost:3000, pick Main and keep the address of the admin side it shows.

Signing in sends a code by mail: put the mail server in $ETC/ansekai.env, then
  systemctl restart ansekai-backend
Until then the codes are in: journalctl -u ansekai-backend
EOF
