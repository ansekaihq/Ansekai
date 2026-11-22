#!/usr/bin/env bash
# A copy of the database every night, the last 14 stay
# Files of the Storage module are in /var/lib/ansekai/storage, copy that folder to another machine as well

set -euo pipefail

folder=/var/lib/ansekai/backups
file="$folder/ansekai-$(date +%Y-%m-%d).dump"

runuser -u postgres -- pg_dump --format=custom ansekai >"$file.part"
mv "$file.part" "$file"
chmod 600 "$file"

find "$folder" -name 'ansekai-*.dump' -mtime +14 -delete
