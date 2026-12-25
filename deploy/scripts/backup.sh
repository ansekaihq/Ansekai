#!/usr/bin/env bash
# A copy of the database every night, the last 14 days stay
# Files of the Storage module are in /var/lib/ansekai/storage, copy that folder to another machine as well
# How it ended goes into backup.json, the server reads it and tells the admins of one that failed

set -euo pipefail

# Root's own folder: a backup is put back with the rights of whoever does it, so nobody but root may change one, the server neither
folder=/var/backups/ansekai
before=/var/lib/ansekai/backups # Where the backups were, a folder of the server
state=/var/lib/ansekai-release  # Root's as well, the server reads here
file="$folder/ansekai-$(date +%Y-%m-%d).dump"
KEEP=3                          # The newest ones stay however old they are: a clock that jumped ahead or weeks of failures leave these
SPARE=$((1024 * 1024 * 1024))   # Bytes that stay free beside the backup, PostgreSQL writes on the same disk

part=""
written=false
why="it stopped, look at journalctl -u ansekai-backup"
errors=""

# The result, written whole: when it ended, whether it is good and when the last good one was
finish() {
    local code=1
    trap - EXIT
    ! $written || code=0
    [[ -z $part ]] || rm -f "$part"
    python3 -I - "$state/backup.json" "$code" "$why" "$(tail -n 1 "$errors" 2>/dev/null | head -c 1000 | tr -d '\0' || true)" <<'EOF' || true
import json, os, sys, time
path, code, why = sys.argv[1], int(sys.argv[2]), sys.argv[3]
# A line of another program in the language of the machine: cut between letters, and what is none becomes a mark, the server reads whole ones only
error = os.fsencode(sys.argv[4]).decode(errors="replace")[:200]
try:
    good = json.load(open(path)).get("good", 0)
except (OSError, ValueError, AttributeError):
    good = 0
now = int(time.time())
result = {"at": now, "ok": code == 0, "good": now if code == 0 else good if type(good) is int else 0,
          "message": "" if code == 0 else why + (f" ({error})" if error else "")}
with open(path + ".part", "w") as file:
    json.dump(result, file)
    file.flush()
    os.fsync(file.fileno())
os.chmod(path + ".part", 0o644)
os.replace(path + ".part", path)
EOF
    rm -f "$errors"
    ((code == 0)) || echo "the backup failed: $why" >&2
    exit "$code"
}
mkdir -p "$state"
trap finish EXIT

fail() { why=$*; exit 1; }

mkdir -p "$folder"
chown root:root "$folder"
chmod 700 "$folder"
errors=$(mktemp)

# An install brings the database to its release under this lock, neither waits for the tables of the other. Only root reaches the file, whoever can
# open it can hold the lock, and what runs as postgres below is started without it
install -d -m 700 "$state/locks"
exec 9>"$state/locks/database"
flock -w 7200 9 || fail "an install holds the database for hours"

# Parts of a run that was killed, nothing else writes here
find "$folder" -maxdepth 1 -type f -name '.part.*' -delete

# The ones older than 14 days go first, they may be the room this one needs; the newest stay whatever their age. The folder of before goes with
# the last of its own, only the dumps of the folder itself
find "$folder" -maxdepth 1 -type f -name 'ansekai-*.dump' -printf '%T@ %p\n' | sort -rn | tail -n +$((KEEP + 1)) | cut -d' ' -f2- |
    while read -r old; do find "$old" -maxdepth 0 -mtime +14 -delete; done
# That folder is the server's, nothing it does there keeps a backup away
if [[ -d "$before" && ! -L "$before" ]]; then
    timeout 60 find "$before" -maxdepth 1 -type f -name 'ansekai-*.dump' -mtime +14 -delete 2>/dev/null || true
    rmdir --ignore-fail-on-non-empty "$before" 2>/dev/null || true
fi

# As much room as the last one took and a quarter more, or half of the database when there is none yet: a dump is packed
last=$(find "$folder" -maxdepth 1 -type f -name 'ansekai-*.dump' -printf '%T@ %s\n' | sort -rn | head -n 1 | cut -d' ' -f2)
size=$(runuser -u postgres -- psql -X -tAc "SELECT pg_database_size('ansekai')" 2>"$errors" 9>&-) || fail "PostgreSQL doesn't answer"
needed=$(((${last:-0} > 0 ? last + last / 4 : size / 2) + SPARE))
free=$(($(stat -f -c '%a * %S' "$folder")))
((free >= needed)) || fail "the disk has room for $((free / 1048576)) MB, a backup needs $((needed / 1048576)) MB"

# Renamed over the name once it is whole, a dump that failed leaves the last one. A table somebody holds locked fails it, tomorrow tries again
part=$(mktemp "$folder/.part.XXXXXXXXXX")
runuser -u postgres -- pg_dump --format=custom --lock-wait-timeout=10min ansekai >"$part" 2>"$errors" 9>&- || fail "pg_dump failed"
sync "$part"
mv "$part" "$file"
part=""
written=true
echo "wrote $file, $((${size:-0} / 1048576)) MB of database in $(($(stat -c %s "$file") / 1048576)) MB"
