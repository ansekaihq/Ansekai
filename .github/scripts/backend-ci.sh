#!/usr/bin/env bash
# The backend in CI, inside a Debian 13 container: its OpenSSL 3.5 is what the server needs, the runners of GitHub have 3.0
# The workflow mounts the folder that holds Ansekai, Tsunagi and Kura side by side at /work, what it keeps between runs is in /work/.ci
#
#   backend-ci.sh e2e    build the server and run the end to end tests, only those E2E_TESTS names when it names some, or the groups of a part like
#                        E2E_PART=1/3 (tests/e2e/groups.py), each on a server of its own. Without either all of them after one another
#   backend-ci.sh tsan   the same with ThreadSanitizer, a race fails the run
#   backend-ci.sh asan   the same with AddressSanitizer and UndefinedBehaviorSanitizer, a bad access, a leak or undefined behavior fails the run
#   backend-ci.sh fuzz   build the fuzzers and run each of them for FUZZ_SECONDS

set -euo pipefail

WORK=/work
KEEP=$WORK/.ci
DEPS=$KEEP/deps
ANSEKAI=$WORK/Ansekai
BACKEND=$ANSEKAI/backend
mode=${1:?e2e, tsan, asan or fuzz}
GODOT_RELEASE=4.5-stable # The API the plugin is built on, see SDKs/godot/CMakeLists.txt; the sums of its archives, of its SHA512-SUMS.txt
GODOT_X86_64_SHA=b5bd5d8a4dd3f44de1d123361beabaafa4825dd05b5e20fd2bfa540f32594f81d82e7c4e86fae420f4faee77d9def573b570f8b156e9c84a4dc2d5123d09e852
GODOT_ARM64_SHA=36a9f21358f3521832d83e692f0f5364e0486f7ddeb1008a99973774a3fc26953ebf80965e9140ae6a2595b6a568b8e0d5f8efb7cb37609b01ea8f8e16b8b3c4

say() { printf '\n\033[1m== %s\033[0m\n' "$*"; }

say "Packages"
export DEBIAN_FRONTEND=noninteractive
apt-get update -q
apt-get install -y -q --no-install-recommends build-essential cmake ninja-build pkg-config git curl ca-certificates xz-utils python3 python3-venv \
    clang llvm ccache openssl libssl-dev libpq-dev libcurl4-openssl-dev liburing-dev libuv1-dev zlib1g-dev postgresql-client unzip

# The tests ask ScyllaDB through docker exec, the socket of the runner is mounted in
apt-get install -y -q --no-install-recommends docker-cli || apt-get install -y -q --no-install-recommends docker.io

# The link time optimization of a release needs llvm-ar, the package llvm has it
# The same libraries and versions install.sh builds on a server, it is the one place that names them
eval "$(grep -E '^(NGHTTP3|NGTCP2|CASSANDRA|NODE_VERSION|NODE_X64|NODE_ARM64)(_SHA)?=' "$ANSEKAI/deploy/install.sh" | sed 's/ *#.*//')"
export PKG_CONFIG_PATH="$DEPS/lib/pkgconfig"
mkdir -p "$DEPS" "$KEEP/downloads"

build_library() {
    local name=$1 version=$2 url=$3 sha=$4 module=$5
    shift 5

    if [[ "$(pkg-config --modversion "$module" 2>/dev/null)" == "$version" ]]; then
        echo "$name $version is there"
        return
    fi

    local archive="$KEEP/downloads/$name-$version.tar"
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

say "Libraries"
build_library nghttp3 "$NGHTTP3" "https://github.com/ngtcp2/nghttp3/releases/download/v$NGHTTP3/nghttp3-$NGHTTP3.tar.xz" "$NGHTTP3_SHA" libnghttp3 \
    -DENABLE_LIB_ONLY=ON -DENABLE_STATIC_LIB=OFF -DBUILD_TESTING=OFF
build_library ngtcp2 "$NGTCP2" "https://github.com/ngtcp2/ngtcp2/releases/download/v$NGTCP2/ngtcp2-$NGTCP2.tar.xz" "$NGTCP2_SHA" libngtcp2_crypto_ossl \
    -DENABLE_OPENSSL=ON -DENABLE_STATIC_LIB=OFF -DBUILD_TESTING=OFF
build_library cassandra "$CASSANDRA" "https://codeload.github.com/datastax/cpp-driver/tar.gz/$CASSANDRA" "$CASSANDRA_SHA" cassandra \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_CXX_FLAGS=-Wno-error -DCASS_BUILD_STATIC=OFF

export CCACHE_DIR=$KEEP/ccache
export CCACHE_MAXSIZE=2G

# libFuzzer and the sanitizers come in a package of their own
[[ "$mode" == "e2e" ]] || apt-get install -y -q --no-install-recommends libclang-rt-dev

if [[ "$mode" == "fuzz" ]]; then
    say "Fuzzers"
    cmake -S "$BACKEND" -B "$KEEP/build-fuzz" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
        -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DANSEKAI_FUZZ=ON
    cmake --build "$KEEP/build-fuzz" --target http_request_fuzz websocket_fuzz wire_fuzz physics_fuzz luau_fuzz world_fuzz picture_fuzz

    # The corpus grows night by night, a finding goes to findings/ for the workflow to keep
    mkdir -p "$WORK/findings"

    # Known findings of the libraries, the same lists the sanitizer builds use
    export LSAN_OPTIONS="suppressions=$BACKEND/tests/lsan.supp"
    export UBSAN_OPTIONS="suppressions=$BACKEND/tests/ubsan.supp print_stacktrace=1"
    failed=0

    for fuzzer in http_request_fuzz websocket_fuzz wire_fuzz physics_fuzz luau_fuzz world_fuzz picture_fuzz; do
        corpus="$KEEP/corpus/${fuzzer%_fuzz}"
        extra=()
        mkdir -p "$corpus"
        [[ "$fuzzer" != luau_fuzz ]] || extra=(-dict="$BACKEND/tests/fuzz/luau.dict" "$BACKEND/tests/fuzz/seeds/luau")
        [[ "$fuzzer" != world_fuzz ]] || extra=(-dict="$BACKEND/tests/fuzz/world.dict" "$BACKEND/tests/fuzz/seeds/world")

        say "$fuzzer"
        "$KEEP/build-fuzz/tests/fuzz/$fuzzer" -max_total_time="${FUZZ_SECONDS:-300}" -timeout=10 -rss_limit_mb=4096 -max_len=2048 \
            -artifact_prefix="$WORK/findings/$fuzzer-" -print_final_stats=1 "$corpus" "${extra[@]}" 2>&1 | grep -vE "^#[0-9]+.*(NEW|REDUCE|pulse)" || failed=1
    done

    # A slow unit is a busy runner, only crashes, timeouts and leaks fail the night
    find "$WORK/findings" -name '*slow-unit-*' -delete

    if [[ $failed -ne 0 || -n "$(ls -A "$WORK/findings")" ]]; then
        echo "a fuzzer found something, the inputs are in the findings of this run"
        exit 1
    fi

    exit 0
fi

say "Node.js"
case "$(uname -m)" in
    x86_64) node_arch=x64 node_sha=$NODE_X64_SHA ;;
    aarch64) node_arch=arm64 node_sha=$NODE_ARM64_SHA ;;
esac

# The tests run the TypeScript of the panel as it is, the Node.js of Debian is too old for that
if [[ ! -x "$KEEP/node/bin/node" || "$("$KEEP/node/bin/node" --version)" != "v$NODE_VERSION" ]]; then
    node_archive="$KEEP/downloads/node-v$NODE_VERSION-linux-$node_arch.tar.xz"
    curl -fsSL "https://nodejs.org/dist/v$NODE_VERSION/${node_archive##*/}" -o "$node_archive"
    echo "$node_sha  $node_archive" | sha256sum -c -
    rm -rf "$KEEP/node"
    mkdir -p "$KEEP/node"
    tar -xJf "$node_archive" -C "$KEEP/node" --strip-components=1
fi

export PATH="$KEEP/node/bin:$PATH"
(cd "$ANSEKAI/SDKs/web" && npm ci --no-audit --no-fund && npm run build)
(cd "$ANSEKAI/frontend" && npm ci --no-audit --no-fund)

say "Server"
# As install.sh builds it on a server, or with a sanitizer in a folder of its own
build=$BACKEND/build
flags=(-DCMAKE_BUILD_TYPE=Release)

case "$mode" in
    tsan)
        build=$KEEP/build-tsan
        flags=(-DCMAKE_BUILD_TYPE=RelWithDebInfo "-DCMAKE_C_FLAGS=-fsanitize=thread -fno-omit-frame-pointer" "-DCMAKE_CXX_FLAGS=-fsanitize=thread -fno-omit-frame-pointer"
               -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread -DCMAKE_SHARED_LINKER_FLAGS=-fsanitize=thread)
        ;;
    asan)
        build=$KEEP/build-asan
        flags=(-DCMAKE_BUILD_TYPE=RelWithDebInfo -DTSUNAGI_SANITIZE=ON)
        ;;
esac

cmake -S "$BACKEND" -B "$build" -G Ninja -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ "${flags[@]}" \
    -DCMAKE_LINKER_TYPE=SYSTEM -DCMAKE_BUILD_RPATH="$DEPS/lib" -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
# The two programs that try the log of changes and the store of plans on a database, the end to end tests run them
cmake --build "$build" --target ansekai office_log_test plan_store_test

# The plugin for Godot and a Godot without a screen, the end to end tests play a guest, data, files and a room in it
# Only with the release build, the sanitizers would need a Godot built with them
if [[ "$mode" == "e2e" ]]; then
    say "Godot"
    case "$(uname -m)" in
        x86_64) godot_arch=x86_64 godot_sha=$GODOT_X86_64_SHA ;;
        aarch64) godot_arch=arm64 godot_sha=$GODOT_ARM64_SHA ;;
    esac

    godot_zip="Godot_v${GODOT_RELEASE}_linux.${godot_arch}.zip"
    godot="$KEEP/godot/Godot_v${GODOT_RELEASE}_linux.${godot_arch}"

    if [[ ! -x "$godot" ]]; then
        mkdir -p "$KEEP/godot"
        curl -fsSL "https://github.com/godotengine/godot/releases/download/$GODOT_RELEASE/$godot_zip" -o "$KEEP/godot/$godot_zip"
        echo "$godot_sha  $KEEP/godot/$godot_zip" | sha512sum -c -
        unzip -o -q "$KEEP/godot/$godot_zip" -d "$KEEP/godot"
        chmod +x "$godot"
    fi

    cmake -S "$ANSEKAI/SDKs/godot" -B "$KEEP/build-godot" -G Ninja -DCMAKE_BUILD_TYPE=Release -DGODOTCPP_TARGET=template_debug \
        -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache
    cmake --build "$KEEP/build-godot"
    export ANSEKAI_E2E_GODOT="$godot"
    export ANSEKAI_E2E_REQUIRE_GODOT=1
fi

say "Tests"
python3 -m venv "$KEEP/venv"
"$KEEP/venv/bin/pip" install -q --require-hashes -r "$ANSEKAI/.github/scripts/e2e-requirements.txt"

for _ in $(seq 1 60); do
    pg_isready -h localhost -U postgres -q && break
    sleep 2
done

# ScyllaDB takes a while the first time, the tests need its port answering
for _ in $(seq 1 90); do
    docker exec ansekai-scylla-dev cqlsh -e "SELECT now() FROM system.local" >/dev/null 2>&1 && break
    sleep 2
done

# A sanitizer writes what it saw into findings/, the tests may pass while it found something
mkdir -p "$WORK/findings"
find "$WORK/findings" -mindepth 1 -delete
export TSAN_OPTIONS="suppressions=$BACKEND/tests/tsan.supp log_path=$WORK/findings/tsan halt_on_error=0 second_deadlock_stack=1"
# AddressSanitizer and UndefinedBehaviorSanitizer write to the output: a log file is a new descriptor, a server with every descriptor
# in use couldn't open it and died without telling what it saw. Their reports go to findings/ from the output after the run
export ASAN_OPTIONS="detect_leaks=1 halt_on_error=0"
export LSAN_OPTIONS="suppressions=$BACKEND/tests/lsan.supp"
export UBSAN_OPTIONS="suppressions=$BACKEND/tests/ubsan.supp print_stacktrace=1 halt_on_error=0"
# The sanitizers slow the server down, a test that must stop in time gives it this many times longer
[[ "$mode" == "e2e" ]] || export E2E_SLOWER=3

cd "$BACKEND"
read -ra picked <<< "${E2E_TESTS:-}"
play() { "$KEEP/venv/bin/python" tests/e2e "$build/ansekai" "$@" 2>&1 | tee -a "$WORK/e2e.log"; }
: >"$WORK/e2e.log"

if [[ -n "${E2E_PART:-}" && ${#picked[@]} -eq 0 ]]; then
    groups=$("$KEEP/venv/bin/python" tests/e2e --part "$E2E_PART")

    # The other groups of the part are played as well when one fails, each answer is worth having
    lost=()
    for group in $groups; do
        say "The group $group"
        play "group:$group" || lost+=("$group")
    done
    [[ ${#lost[@]} -eq 0 ]] || { echo "failed: ${lost[*]}"; exit 1; }
else
    play "${picked[@]}"
fi

report="runtime error:\|UndefinedBehaviorSanitizer\|AddressSanitizer\|LeakSanitizer"

if grep -q "$report" "$WORK/e2e.log"; then
    grep -B2 -A30 "$report" "$WORK/e2e.log" > "$WORK/findings/sanitizers" || true
fi

if [[ -n "$(ls -A "$WORK/findings")" ]]; then
    say "Findings"
    head -c 20000 "$WORK"/findings/*
    exit 1
fi
