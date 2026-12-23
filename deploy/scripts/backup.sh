#!/usr/bin/env bash
# A copy of the database every night, the last 14 stay
# Files of the Storage module are in /var/lib/ansekai/storage, copy that folder to another machine as well

set -euo pipefail

# Root's own folder: a backup is put back with the rights of whoever does it, so nobody but root may change one, the server neither
folder=/var/backups/ansekai
before=/var/lib/ansekai/backups # Where the backups were, a folder of the server
file="$folder/ansekai-$(date +%Y-%m-%d).dump"

mkdir -p "$folder"
chown root:root "$folder"
chmod 700 "$folder"

# Renamed over the name once it is whole, a dump that failed leaves the last one. A table the server holds locked fails it, tomorrow tries again
part=$(mktemp "$folder/.part.XXXXXXXXXX")
trap 'rm -f "$part"' EXIT
runuser -u postgres -- pg_dump --format=custom --lock-wait-timeout=10min ansekai >"$part"
sync "$part"
mv "$part" "$file"

# The ones in the folder of before go after 14 days too, and the folder with the last of them; only the dumps of the folder itself
for place in "$folder" "$before"; do
    [[ ! -d "$place" ]] || find "$place" -maxdepth 1 -type f -name 'ansekai-*.dump' -mtime +14 -delete
done
[[ ! -d "$before" ]] || rmdir --ignore-fail-on-non-empty "$before" 2>/dev/null || true
