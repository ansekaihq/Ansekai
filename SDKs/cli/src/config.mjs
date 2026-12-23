// ansekai.json: the site, and which file of the repository is which plugin, room template and loop
// An entry is a path, or an object with "file" and the settings of its kind

import { readFile } from "node:fs/promises";
import { isAbsolute, join, normalize, win32 } from "node:path";

import { writeInside } from "./files.mjs";
import { kinds, kindNames } from "./kinds.mjs";

export const configName = "ansekai.json";

export class ConfigError extends Error {}

// A file of the repository stays in it: a repository anyone can open a pull request to could name ../../.ssh/id_ed25519, a push would send it
// to the game and a pull would write over it
export function insideRepository(file) {
  const path = normalize(file);

  return !isAbsolute(file) && !win32.isAbsolute(file) && !file.includes("\0") && path !== ".." && !path.startsWith("../") && !path.startsWith("..\\");
}

export async function readConfig(cwd) {
  let text;

  try {
    text = await readFile(join(cwd, configName), "utf8");
  } catch {
    throw new ConfigError(`No ${configName} here. Run "ansekai init" to make one from what the game has.`);
  }

  let config;

  try {
    config = JSON.parse(text);
  } catch (error) {
    throw new ConfigError(`${configName} isn't JSON: ${error.message}`);
  }

  if (typeof config !== "object" || config === null || Array.isArray(config)) {
    throw new ConfigError(`${configName} must be an object`);
  }

  return config;
}

// Every entry of the file in one list, the settings it may hold checked against its kind
export function entriesOf(config) {
  const entries = [];

  for (const kind of kindNames) {
    const group = config[kind] ?? {};

    if (typeof group !== "object" || Array.isArray(group)) {
      throw new ConfigError(`"${kind}" in ${configName} must map names to files`);
    }

    for (const [name, value] of Object.entries(group)) {
      const entry = typeof value === "string" ? { file: value } : value;

      if (typeof entry !== "object" || entry === null || typeof entry.file !== "string" || entry.file === "") {
        throw new ConfigError(`${kind}.${name} in ${configName} needs a file`);
      }

      if (!insideRepository(entry.file)) {
        throw new ConfigError(`${kind}.${name} in ${configName} is outside of the repository, a file is a path inside it`);
      }

      const settings = {};

      for (const [key, setting] of Object.entries(entry)) {
        if (key === "file") {
          continue;
        }

        if (!kinds[kind].settings.includes(key)) {
          const known = kinds[kind].settings.length ? kinds[kind].settings.join(", ") : "none";

          throw new ConfigError(`${kind}.${name} has "${key}", a ${kinds[kind].label} takes ${known}`);
        }

        settings[key] = setting;
      }

      entries.push({ kind, name, file: entry.file, settings });
    }
  }

  return entries;
}

export async function writeConfig(cwd, config) {
  await writeInside(cwd, configName, `${JSON.stringify(config, null, 2)}\n`);
}
