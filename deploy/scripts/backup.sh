#!/usr/bin/env bash
# A copy of the database every night, the last 14 stay
# Files of the Storage module are in /var/lib/ansekai/storage, copy that folder to another machine as well

set -euo pipefail

folder=/var/lib/ansekai/backups
file="$folder/ansekai-$(date +%Y-%m-%d).dump"

# A new file renamed over the name: the folder is the server's, it can swap any name in it for a link.
# The dump goes into the file this opened, never through a name, and only root reads it
python3 - "$folder" "$(basename "$file")" <<'EOF'
import os, subprocess, sys

folder = os.open(sys.argv[1], os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
part = ".part." + os.urandom(8).hex()
descriptor = os.open(part, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600, dir_fd=folder)

try:
    subprocess.run(["runuser", "-u", "postgres", "--", "pg_dump", "--format=custom", "ansekai"], stdout=descriptor, check=True)
    os.fsync(descriptor)
except BaseException:
    os.unlink(part, dir_fd=folder)
    raise
finally:
    os.close(descriptor)

os.rename(part, sys.argv[2], src_dir_fd=folder, dst_dir_fd=folder)
EOF

# Only the dumps of this folder itself, the server can put folders and links in it
find "$folder" -maxdepth 1 -type f -name 'ansekai-*.dump' -mtime +14 -delete
