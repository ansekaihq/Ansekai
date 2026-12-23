// The files of the repository: a pull request can bring any path and any link, so what is read and written stays inside the repository

import { lstat, mkdir, readFile, realpath, writeFile } from "node:fs/promises";
import { dirname, isAbsolute, join, normalize, relative, sep } from "node:path";

export class FileError extends Error {}

// Where a path of the repository really is, null when nothing is there yet. Every link on the way is followed here, before anything is opened:
// one that leads out is refused, and so is one that leads nowhere, a write through it would make a file outside
async function placeOf(cwd, file) {
  const root = await realpath(cwd);
  let place = root;

  for (const part of normalize(file).split(sep)) {
    const path = join(place, part);
    const entry = await lstat(path).catch(() => null);

    if (!entry) {
      return null;
    }

    place = entry.isSymbolicLink() ? await realpath(path).catch(() => null) : path;

    if (!place) {
      throw new FileError(`${file} goes through a link that leads nowhere`);
    }

    const where = relative(root, place);

    if (where === ".." || where.startsWith(`..${sep}`) || isAbsolute(where)) {
      throw new FileError(`${file} leads outside of the repository`);
    }
  }

  return place;
}

export async function readInside(cwd, file) {
  const place = await placeOf(cwd, file);

  return place && readFile(place, "utf8");
}

export async function writeInside(cwd, file, text) {
  const place = await placeOf(cwd, file);

  if (place) {
    return writeFile(place, text);
  }

  // Every folder that is there was looked at on the way, the ones that are missing are made. Only a new file: a link isn't followed anymore
  await mkdir(dirname(join(cwd, file)), { recursive: true });
  await writeFile(join(cwd, file), text, { flag: "wx" });
}
