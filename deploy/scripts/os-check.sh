#!/usr/bin/env bash
# Counts the security updates of the system that wait, with the day each was first seen; the server raises an alert after a week
# The lists come from apt-daily.timer, nothing is installed here: updates go in with a release, while the rooms are gone

set -euo pipefail

file=/var/lib/ansekai/os-updates.json
mapfile -t waiting < <(apt-get -s -o Debug::NoLocking=1 upgrade 2>/dev/null | awk '/^Inst / && /-security/ { print $2 }' | sort -u)

python3 -I - "$file" "${waiting[@]}" <<'EOF'
import json, os, stat, sys, time

path, names = sys.argv[1], sys.argv[2:]
name = os.path.basename(path)

# The folder is the server's, it can swap any name in it for a link or a FIFO: every call goes through the folder and the open file,
# none follows a link or waits for a writer
folder = os.open(os.path.dirname(path), os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)

try:
    with os.fdopen(os.open(name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=folder)) as file:
        seen = json.loads(file.read(1 << 20)).get("packages", {}) if stat.S_ISREG(os.fstat(file.fileno()).st_mode) else {}
except (OSError, ValueError, AttributeError, RecursionError):
    seen = {}

if not isinstance(seen, dict):
    seen = {}

# A day that isn't one, like a word or tomorrow, counts as today
now = int(time.time())
first = lambda day: day if type(day) is int and 0 < day <= now else now
packages = {package: first(seen.get(package)) for package in names}
part = ".part." + os.urandom(8).hex()
descriptor = os.open(part, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW, 0o600, dir_fd=folder)

with os.fdopen(descriptor, "w") as file:
    json.dump({"security": len(packages), "since": min(packages.values()) if packages else 0, "packages": packages}, file)
    os.fchmod(file.fileno(), 0o644)

os.rename(part, name, src_dir_fd=folder, dst_dir_fd=folder)
EOF
