#!/usr/bin/env bash
# Runs the migrations of a release with its own program, before anything switches to it: the server that runs goes on, and one that can't get
# through changes nothing. release.sh runs it from the release it is about to install, install.sh from the code it built
#
#   migrate.sh <folder with src and deps>      ANSEKAI_MIGRATE_SECONDS is how long it waits for a table somebody else holds, half an hour

set -euo pipefail

folder=${1:?the folder of the release}
backend=$folder/src/Ansekai/backend
state=/var/lib/ansekai-release # Root's own folder
seconds=${ANSEKAI_MIGRATE_SECONDS:-1800}

fail() { printf '\033[31merror:\033[0m %s\n' "$*" >&2; exit 1; }

DATABASE_URL=$(sed -n 's|^DATABASE_URL=||p' /etc/ansekai/ansekai.env 2>/dev/null | tail -1)
[[ -n $DATABASE_URL ]] || { echo "no database yet, the server runs its migrations when it starts"; exit 0; }

# The backup reads every table for as long as it takes and holds each until its end: it isn't started in the middle of this, nor this in the middle of it
mkdir -p "$state"
exec 9>"$state/database.lock"
flock -n 9 || { echo "the backup of the database runs, the migrations wait for it"; flock -w "$seconds" 9 || fail "the backup of the database doesn't end"; }

# As the user of the server, its password stays in the environment: ps shows arguments to everyone. The libraries are the ones of this folder,
# the program looks in the ones of the release that runs otherwise
export DATABASE_URL ANSEKAI_MIGRATE_SECONDS=$seconds
runuser -u ansekai -- env "LD_LIBRARY_PATH=$folder/deps/lib" "$backend/build/ansekai" --migrate "$backend/migrations"
echo "the database is ready for the release"
