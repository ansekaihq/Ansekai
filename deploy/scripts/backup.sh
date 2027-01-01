#!/usr/bin/env bash
# A copy of the database every night, the last 14 days stay
# Files of players are in /var/lib/ansekai/storage and only in the locked copy, without one copy that folder to another machine as well
# How it ended goes into backup.json, the server reads it and tells the admins of one that failed
#
# With the backup keys of the owner in /etc/ansekai/backup.pub, which restore.sh keys puts there, the database goes into a locked copy as well, with the
# settings and the certificates of this server. The files of players lie beside it in packs, each is locked once and stays. The servers that keep them fetch
# them (ansekai-copies) and nobody but the owner opens one, neither a server that keeps it nor this one. Without that file no such copy is made and nothing
# leaves this server

set -euo pipefail

# Root's own folder: a backup is put back with the rights of whoever does it, so nobody but root may change one, the server neither
folder=/var/backups/ansekai
before=/var/lib/ansekai/backups # Where the backups were, a folder of the server
state=/var/lib/ansekai-release  # Root's as well, the server reads here
file="$folder/ansekai-$(date +%Y-%m-%d).dump"
KEEP=3                          # The newest ones stay however old they are: a clock that jumped ahead or weeks of failures leave these
SPARE=$((1024 * 1024 * 1024))   # Bytes that stay free beside the backup, PostgreSQL writes on the same disk

ETC=/etc/ansekai
COPIES=/usr/local/sbin/ansekai-copies
AGE=/opt/ansekai/age/age        # install.sh brings it, the one of the distributions knows no keys that hold against a quantum computer
CADDY=/var/lib/caddy/.local/share/caddy
out=/var/backups/ansekai-out    # The locked copies wait here for the servers that keep them. The server reads them and gives them away, it can't change one
OUT_KEEP=3                      # A server that was off for two nights still gets the one of each

part=""
written=false
why="it stopped, look at journalctl -u ansekai-backup"
errors=""
work=""                         # What goes into the locked copy beside the database, open in memory for a moment
half=""                         # The locked copy before it has its name
copy_why=""                     # Why there is no new locked copy, empty when there is one or none is wanted

# The result, written whole: when it ended, whether it is good and when the last good one was
finish() {
    local code=1
    trap - EXIT
    ! $written || code=0
    [[ -z $part ]] || rm -f "$part"
    [[ -z $work ]] || rm -rf "${work:?}"
    [[ -z $half ]] || rm -f "$half".*
    python3 -I - "$state/backup.json" "$code" "$why" "$(tail -n 1 "$errors" 2>/dev/null | head -c 1000 | tr -d '\0' || true)" "$copy_why" <<'EOF' || true
import json, os, sys, time
path, code, why, copy = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[5]
# A line of another program in the language of the machine: cut between letters, and what is none becomes a mark, the server reads whole ones only
error = os.fsencode(sys.argv[4]).decode(errors="replace")[:200]
error = f" ({error})" if error else ""
try:
    good = json.load(open(path)).get("good", 0)
except (OSError, ValueError, AttributeError):
    good = 0
now = int(time.time())
result = {"at": now, "ok": code == 0, "good": now if code == 0 else good if type(good) is int else 0,
          "message": "" if code == 0 else why + error, "copy": copy + error if copy else ""}
with open(path + ".part", "w") as file:
    json.dump(result, file)
    file.flush()
    os.fsync(file.fileno())
os.chmod(path + ".part", 0o644)
os.replace(path + ".part", path)
EOF
    rm -f "$errors"
    ((code == 0)) || echo "the backup failed: $why" >&2
    [[ -z $copy_why ]] || { echo "the locked copy for other servers failed: $copy_why" >&2; code=1; }
    exit "$code"
}
mkdir -p "$state"
trap finish EXIT

fail() { why=$*; exit 1; }
fail_copy() { copy_why=$*; exit 1; }

# The numbers of the locked copies that wait here, the newest first
made() { find "$out" -mindepth 1 -maxdepth 1 -type f -printf '%f\n' | sed -nE 's/^([0-9]{10})\..*/\1/p' | sort -rnu; }

# The label goes first, nobody is offered half a copy
drop() { rm -f "$out/$1.json" && rm -f "$out/$1.json.sig" "$out/$1.age" "$out/$1.files"; }

# The database that was just written, locked for the keys of the owner and signed by this server, ready for the ones that keep it
lock_copy() {
    copy_why="it stopped, look at journalctl -u ansekai-backup"
    : >"$errors"

    # Only keys that hold against a quantum computer: a copy somebody takes today would be opened with one later
    [[ -n "$("$COPIES" keys)" ]] || fail_copy "$ETC/backup.pub isn't a list of backup keys, run restore.sh keys on your computer"
    [[ -x $AGE ]] || fail_copy "$AGE is missing, install.sh brings it"
    [[ -s $ETC/backup-sign.key ]] || fail_copy "$ETC/backup-sign.key is missing, install.sh makes one, and restore.sh keys on your computer tells the other servers"
    [[ -s $ETC/secret.key && -s $ETC/ansekai.env ]] || fail_copy "$ETC/secret.key or $ETC/ansekai.env is missing, a copy without them brings nothing back"

    # What a run that was killed left goes first. The lock is still held, no other run is at work
    install -d -o root -g ansekai -m 750 "$out"
    find "$out" -mindepth 1 -maxdepth 1 -name '.part.*' -delete
    find /run -mindepth 1 -maxdepth 1 -type d -name 'ansekai-copy.*' -exec rm -rf {} +

    # Its number is the second it is made in, and higher than the last one: who keeps copies takes no older one. What a clock that ran ahead made goes,
    # nobody takes a copy from the future and it would stand in front of every good one
    local number last name
    number=$(date +%s)
    for last in $(made | tac); do
        if ((last > number + 600)); then drop "$last"; elif ((last >= number)); then number=$((last + 1)); fi
    done

    local needed=$(($(stat -c %s "$file") + 64 * 1048576 + SPARE)) free
    free=$(($(stat -f -c '%a * %S' "$out")))
    ((free >= needed)) || fail_copy "the disk has room for $((free / 1048576)) MB, a locked copy needs $((needed / 1048576)) MB"

    # In memory: open these lie nowhere but in /etc/ansekai. The key that signs releases is never in a copy
    work=$(mktemp -d /run/ansekai-copy.XXXXXXXXXX)
    mkdir "$work/etc"
    for name in secret.key ansekai.env install.conf backup.pub backup-sign.key copy-takes root.pub release-keys.json release-keys.json.sig release.sequence; do
        [[ ! -f $ETC/$name ]] || cp -L "$ETC/$name" "$work/etc/$name"
    done

    # With its certificates the site answers on another machine the moment its name leads there. The folder is Caddy's, so it is read with the rights of
    # that user, for a moment and only so much. A copy without them is still one, Caddy gets new ones
    local -a names=(copy.json etc)
    if (set -o pipefail; cd /; runuser -u caddy -- timeout 30 tar -c -C "$CADDY" certificates 2>/dev/null 9>&- | head -c 16777217 >"$work/certificates.tar") &&
        (($(stat -c %s "$work/certificates.tar") <= 16777216)); then
        names+=(certificates.tar)
    else
        echo "the certificates of Caddy can't be read, the copy goes without them"
    fi

    # The files of players that are new, after the dump: a file the dump names is still there, the bytes of a deleted one stay for two days
    local files
    half=$out/.part.$number
    files=$("$COPIES" pack "$number" 2>>"$errors" 9>&-) || files="its files of players can't be locked: $(tail -n 1 "$errors" | head -c 200)"
    [[ ! -e $half.files ]] || names+=(-C "$folder" files.index.gz)

    # What is said of it stands inside as well
    "$COPIES" label "$number" "$size" 9>&- >"$work/copy.json"

    # The dump comes from its own folder, the tar gives it the name that is looked for
    (umask 077 && tar -c --owner=0 --group=0 --numeric-owner --transform 's|^ansekai-[0-9-]*\.dump$|ansekai.dump|' -C "$work" "${names[@]}" -C "$folder" "${file##*/}" 2>>"$errors" |
        "$AGE" -R "$ETC/backup.pub" -o "$half.age" 2>>"$errors") || fail_copy "it can't be locked"
    rm -rf "${work:?}"
    work=""

    "$COPIES" label "$number" "$size" "$half.age" 9>&- >"$half.json"
    openssl pkeyutl -sign -inkey "$ETC/backup-sign.key" -rawin -in "$half.json" -out "$half.json.sig" 2>>"$errors" || fail_copy "it can't be signed"

    # On the disk before it gets its name, and the label last: the server gives away what has one
    chown root:ansekai "$half".*
    chmod 640 "$half".*
    sync "$half".*
    for name in age files json.sig json; do [[ ! -e $half.$name ]] || mv -T "$half.$name" "$out/$number.$name"; done

    for last in $(made | tail -n +$((OUT_KEEP + 1))); do drop "$last"; done

    echo "wrote $out/$number.age, $(($(stat -c %s "$out/$number.age") / 1048576)) MB, only the backup keys of the owner open it"
    # The copy is good, and what is wrong with its files is told like one that failed: nobody looks for them before the day they are needed
    : >"$errors"
    copy_why=${files:+the database is in it, but $files}
}

# Of a server that is half brought back, or that moved away, a copy would be the newest one there is. The very last one of a server that moves is asked for
[[ ! -e $ETC/restoring ]] || { why="this server is brought back out of a copy right now, it makes none before it runs"; exit 1; }
[[ ! -e $ETC/moved || -n ${ANSEKAI_LAST_COPY:-} ]] || { why="this server moved to another machine, that one makes the copies now"; exit 1; }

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
# The lines of the log of changes stay here: what somebody deleted or changed must not leave with a copy, and a database out of a backup begins a new log
runuser -u postgres -- pg_dump --format=custom --lock-wait-timeout=10min --exclude-table-data='office.log_*' ansekai >"$part" 2>"$errors" 9>&- || fail "pg_dump failed"
sync "$part"
mv "$part" "$file"
part=""
written=true
echo "wrote $file, $((${size:-0} / 1048576)) MB of database in $(($(stat -c %s "$file") / 1048576)) MB"

# Whatever comes of the locked copy, this dump is good: the copy has a word of its own in backup.json, and its own alert
if [[ -e $ETC/backup.pub ]]; then
    lock_copy
else
    # Without a key nothing leaves, what waited for the others goes too
    [[ ! -d $out ]] || find "$out" -mindepth 1 -delete
    rm -f /var/backups/ansekai/files.index.gz /var/backups/ansekai/files.accounts.json
    echo "there is no backup key, so no copy of it leaves this server: restore.sh keys on your computer sets that up"
fi
