#!/usr/bin/env bash
# A copy of the database every night, the last 14 stay
# Files of the Storage module are in /var/lib/ansekai/storage, copy that folder to another machine as well

set -euo pipefail

folder=/var/lib/ansekai/backups
file="$folder/ansekai-$(date +%Y-%m-%d).dump"

# A new file renamed over the name: the folder is the server's, a fixed name could be a link it put there
part=$(mktemp "$folder/.part.XXXXXX")
runuser -u postgres -- pg_dump --format=custom ansekai >"$part"
mv -fT "$part" "$file"

find "$folder" -name 'ansekai-*.dump' -mtime +14 -delete
