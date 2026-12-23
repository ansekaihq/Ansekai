// The sites a person named with --url or ANSEKAI_URL, kept in a file of the person and not in the repository: ansekai.json comes with the
// repository, and anyone who opens a pull request could put another site in it to take the key

import { mkdir, readFile, writeFile } from "node:fs/promises";
import { homedir } from "node:os";
import { dirname, join } from "node:path";

function fileOf(env) {
  return join(env.XDG_CONFIG_HOME || env.APPDATA || join(env.HOME || homedir(), ".config"), "ansekai", "sites.json");
}

async function readSites(env) {
  try {
    const { sites } = JSON.parse(await readFile(fileOf(env), "utf8"));

    return Array.isArray(sites) ? sites.filter((site) => typeof site === "string") : [];
  } catch {
    return [];
  }
}

export async function knowsSite(env, origin) {
  return (await readSites(env)).includes(origin);
}

// A home that can't be written to, like the one of a container, only means that the site has to be named again
export async function rememberSite(env, origin) {
  const sites = await readSites(env);

  if (sites.includes(origin)) {
    return;
  }

  try {
    await mkdir(dirname(fileOf(env)), { recursive: true });
    await writeFile(fileOf(env), `${JSON.stringify({ sites: [...sites, origin] }, null, 2)}\n`);
  } catch {
    // The next run asks again
  }
}
