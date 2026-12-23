// ansekai init, status, pull, push and whoami: the Luau of a repository and the code of a game kept the same
// The deploy key comes from ANSEKAI_DEPLOY_KEY, never from a file of the repository

import { Api, ApiError } from "./api.mjs";
import { ConfigError, configName, entriesOf, readConfig, writeConfig } from "./config.mjs";
import { FileError, readInside, writeInside } from "./files.mjs";
import { kinds, kindNames } from "./kinds.mjs";
import { knowsSite, rememberSite } from "./sites.mjs";

const usage = `Usage: ansekai <command> [options]

  init               Make ansekai.json from what the game has and pull its code
  status             What differs between the files here and the game
  push [names]       Save the files to the game, the live code stays
    --publish        Put what is saved live too
    --dry-run        Say what would happen and change nothing
    --replace-graph  Push over plugins, rooms and loops drawn in Kumi, their graph goes
  pull [names]       Write the code of the game into the files
    --all            Add what the game has and ansekai.json doesn't
    --force          Write over files that have changes here
  whoami             The game and the scopes of the key

  --url <site>       The site the key goes to. Named once, here or in ANSEKAI_URL, ansekai.json is enough after

The key comes from ANSEKAI_DEPLOY_KEY. The Settings page of the game on the panel makes one.`;

// A problem told in a sentence, no stack
class Stop extends Error {}

function parse(argv) {
  const flags = { publish: false, dryRun: false, replaceGraph: false, force: false, all: false, url: undefined, help: false };
  const names = [];
  const [command, ...rest] = argv;

  for (let index = 0; index < rest.length; index++) {
    const arg = rest[index];

    switch (arg) {
      case "--publish":
        flags.publish = true;
        break;
      case "--dry-run":
        flags.dryRun = true;
        break;
      case "--replace-graph":
        flags.replaceGraph = true;
        break;
      case "--force":
        flags.force = true;
        break;
      case "--all":
        flags.all = true;
        break;
      case "--url":
        flags.url = rest[++index];
        break;
      case "--help":
      case "-h":
        flags.help = true;
        break;
      default:
        if (arg.startsWith("--")) {
          throw new Stop(`Unknown option ${arg}\n\n${usage}`);
        }

        names.push(arg);
    }
  }

  return { command, flags, names };
}

// Line endings of Windows don't make a file differ from the code of the game
const same = (first, second) => first.replace(/\r\n/g, "\n") === second.replace(/\r\n/g, "\n");

async function readLocal(cwd, file) {
  const text = await readInside(cwd, file);

  return text === null ? null : text.replace(/\r\n/g, "\n");
}

const isLocal = (url) => ["localhost", "127.0.0.1", "[::1]"].includes(new URL(url).hostname);

// The site the key goes to. A repository can be changed by anyone who opens a pull request, so the url of its file never wins over the one
// the person named, and alone it is only enough for a site the person named before: a pull request that changes it would get the key.
// In CI nobody named one before. Plain HTTP only to this machine
async function siteFor(io, flags, config) {
  const named = flags.url ?? io.env.ANSEKAI_URL;
  const written = config?.url;
  const origin = (address) => {
    try {
      return new URL(address).origin;
    } catch {
      throw new Stop(`${address} isn't the address of a site.`);
    }
  };

  if (named && written && origin(named) !== origin(written)) {
    throw new Stop(`${configName} names ${written}, you named ${named}. The key only goes to the site you name: fix the one that is wrong.`);
  }

  if (!named && written && io.env.CI) {
    throw new Stop(`In CI set ANSEKAI_URL next to the key. The url of ${configName} alone isn't enough there: a pull request could change it and take the key.`);
  }

  const url = named ?? written;

  if (!url) {
    throw new Stop(`Name the site with --url, ANSEKAI_URL or "url" in ${configName}.`);
  }

  const parsed = new URL(origin(url));
  const local = isLocal(url);

  if (parsed.protocol !== "https:" && !(parsed.protocol === "http:" && local)) {
    throw new Stop(`${url} isn't HTTPS. The key goes only over HTTPS, plain HTTP only to this machine.`);
  }

  // What stays on this machine needs no name
  if (!named && !local && !(await knowsSite(io.env, parsed.origin))) {
    if (!(await io.confirm?.(`${configName} sends your key to ${parsed.origin}, a site you haven't named before. Is it yours?`))) {
      throw new Stop(`The key didn't go to ${parsed.origin}: only ${configName} names it. Name the site once with --url ${parsed.origin} if it is the right one.`);
    }
  }

  return url;
}

// The key is checked before anything else, a wrong game or a deleted key stops here
async function connect(io, flags, config) {
  const key = io.env.ANSEKAI_DEPLOY_KEY;

  if (!key) {
    throw new Stop("Set ANSEKAI_DEPLOY_KEY to a deploy key. The Settings page of the game on the panel makes one.");
  }

  const url = await siteFor(io, flags, config);
  const api = new Api(url, key, io.fetch);
  let who;

  try {
    who = await api.get("/api/deploy/whoami");
  } catch (error) {
    if (error instanceof ApiError && error.status === 401) {
      throw new Stop(`The key isn't one of ${url}, or it was deleted.`);
    }

    throw error;
  }

  // The person named this site or said yes to it and it knows the key, from now on ansekai.json may name it alone
  if (!isLocal(url) && !io.env.CI) {
    await rememberSite(io.env, new URL(url).origin);
  }

  if (config?.game && config.game !== who.gameId) {
    throw new Stop(`The key is for ${who.game} (${who.gameId}), ${configName} names the game ${config.game}.`);
  }

  return { api, who, game: who.gameId, url };
}

function needs(context, scope, what) {
  if (!context.who.scopes.includes(scope)) {
    throw new Stop(`The key "${context.who.key}" can't ${what}. Give it ${scope} on the Settings page of the game.`);
  }
}

async function remoteOf(context, kind) {
  const answer = await context.api.get(kinds[kind].list(context.game));

  return new Map(kinds[kind].listed(answer).map((item) => [item.name, item]));
}

async function detailOf(context, kind, id) {
  return kinds[kind].detailed(await context.api.get(kinds[kind].detail(context.game, id)));
}

// Settings written in ansekai.json that the game has another value for, the ones only a new item takes don't count
function changedSettings(entry, item) {
  const changed = {};

  for (const [key, value] of Object.entries(entry.settings)) {
    if (!kinds[entry.kind].createOnly.includes(key) && item?.[key] !== value) {
      changed[key] = value;
    }
  }

  return changed;
}

function pick(entries, names) {
  if (names.length === 0) {
    return entries;
  }

  const unknown = names.filter((name) => !entries.some((entry) => entry.name === name));

  if (unknown.length > 0) {
    throw new Stop(`${unknown.join(", ")} ${unknown.length === 1 ? "isn't" : "aren't"} in ${configName}`);
  }

  return entries.filter((entry) => names.includes(entry.name));
}

const title = (entry) => `${kinds[entry.kind].label} ${entry.name}`;

async function whoami(io, flags) {
  const config = await readConfig(io.cwd).catch(() => null);
  const context = await connect(io, flags, config);

  io.out.write(`${context.who.game} (${context.who.gameId}) on ${context.url}\nkey "${context.who.key}": ${context.who.scopes.join(", ")}\n`);

  return 0;
}

async function status(io, flags) {
  const config = await readConfig(io.cwd);
  const entries = entriesOf(config);
  const context = await connect(io, flags, config);

  needs(context, "read", "read the code of the game");

  for (const kind of kindNames) {
    const remote = await remoteOf(context, kind);

    for (const entry of entries.filter((item) => item.kind === kind)) {
      const local = await readLocal(io.cwd, entry.file);
      const item = remote.get(entry.name);
      const detail = item && (await detailOf(context, kind, item.id));
      let state;

      if (local === null) {
        state = `${entry.file} is missing`;
      } else if (!detail) {
        state = "new, push makes it";
      } else if (!same(local, detail.source) || Object.keys(changedSettings(entry, item)).length > 0) {
        state = "changed here";
      } else if (!detail.savedIsLive) {
        state = "saved, not live";
      } else {
        state = "live";
      }

      io.out.write(`${title(entry)}: ${state}${detail?.graph ? " (drawn in Kumi)" : ""}\n`);
    }

    for (const name of remote.keys()) {
      if (!entries.some((entry) => entry.kind === kind && entry.name === name)) {
        io.out.write(`${kinds[kind].label} ${name}: only on the game, pull --all brings it\n`);
      }
    }
  }

  return 0;
}

async function push(io, flags, names) {
  const config = await readConfig(io.cwd);
  const entries = pick(entriesOf(config), names);
  const context = await connect(io, flags, config);

  needs(context, "read", "read the code of the game");
  needs(context, "write", "save code");

  if (flags.publish) {
    needs(context, "publish", "publish");
  }

  // Everything is looked at before anything changes, one missing file or a graph stops the whole push
  const plan = [];
  const drawn = [];

  for (const kind of kindNames) {
    const mine = entries.filter((entry) => entry.kind === kind);
    const remote = mine.length > 0 ? await remoteOf(context, kind) : new Map();

    for (const entry of mine) {
      const source = await readLocal(io.cwd, entry.file);

      if (source === null) {
        throw new Stop(`${entry.file} of ${title(entry)} is missing`);
      }

      const item = remote.get(entry.name);
      const detail = item && (await detailOf(context, kind, item.id));

      if (detail?.graph && !flags.replaceGraph) {
        drawn.push(title(entry));
      }

      const settings = changedSettings(entry, item);
      const save = Boolean(detail) && (!same(source, detail.source) || Object.keys(settings).length > 0 || Boolean(detail.graph));
      const action = !detail ? "create" : save ? "save" : "none";

      plan.push({ entry, source, id: item?.id, action, settings, graph: Boolean(detail?.graph), publish: flags.publish && (action !== "none" || !detail.savedIsLive) });
    }
  }

  if (drawn.length > 0) {
    throw new Stop(`${drawn.join(", ")} ${drawn.length === 1 ? "is" : "are"} drawn in Kumi on the panel. Pushing code makes ${drawn.length === 1 ? "it" : "them"} code and the graph goes, run again with --replace-graph to do that.`);
  }

  const work = plan.filter((step) => step.action !== "none" || step.publish);

  if (work.length === 0) {
    io.out.write(flags.publish ? "Everything is saved and live.\n" : "Everything is saved. --publish puts it live.\n");
    return 0;
  }

  let failed = 0;

  for (const step of work) {
    const kind = kinds[step.entry.kind];
    const what = [step.action === "create" ? "make" : step.action === "save" ? "save" : "", step.publish ? "publish" : ""].filter(Boolean).join(" and ");

    if (flags.dryRun) {
      io.out.write(`would ${what} ${title(step.entry)}\n`);
      continue;
    }

    try {
      let id = step.id;

      if (step.action === "create") {
        id = (await context.api.post(kind.create, { gameId: context.game, name: step.entry.name, source: step.source, ...step.entry.settings })).id;
        io.out.write(`made ${title(step.entry)}\n`);
      } else if (step.action === "save") {
        const settings = Object.fromEntries(Object.entries(step.settings).filter(([key]) => !kind.createOnly.includes(key)));

        await context.api.post(kind.save, { gameId: context.game, [kind.idField]: id, source: step.source, ...settings, ...(step.graph ? { graph: null } : {}) });
        io.out.write(`saved ${title(step.entry)}\n`);
      }

      if (step.publish) {
        const answer = await context.api.post(kind.publish, { gameId: context.game, [kind.idField]: id });

        io.out.write(`published ${title(step.entry)}${answer.liveVersion ? `, version ${answer.liveVersion}` : ""}\n`);
      }
    } catch (error) {
      if (!(error instanceof ApiError)) {
        throw error;
      }

      failed++;
      io.err.write(`${title(step.entry)}: ${explain(error, context.url)}\n`);
    }
  }

  return failed > 0 ? 1 : 0;
}

async function pull(io, flags, names) {
  const config = await readConfig(io.cwd);
  const context = await connect(io, flags, config);

  needs(context, "read", "read the code of the game");

  let added = false;

  for (const kind of kindNames) {
    const remote = await remoteOf(context, kind);
    const group = (config[kind] ??= {});

    if (flags.all) {
      for (const name of remote.keys()) {
        if (!(name in group)) {
          group[name] = `server/${kind}/${name}.luau`;
          added = true;
        }
      }
    }
  }

  if (added) {
    await writeConfig(io.cwd, config);
    io.out.write(`added what the game has to ${configName}\n`);
  }

  let skipped = 0;

  for (const kind of kindNames) {
    const entries = pick(entriesOf(config), names).filter((entry) => entry.kind === kind);
    const remote = entries.length > 0 ? await remoteOf(context, kind) : new Map();

    for (const entry of entries) {
      const item = remote.get(entry.name);

      if (!item) {
        io.out.write(`${title(entry)}: not on the game yet, push makes it\n`);
        continue;
      }

      const detail = await detailOf(context, kind, item.id);
      const local = await readLocal(io.cwd, entry.file);

      if (local !== null && same(local, detail.source)) {
        continue;
      }

      if (local !== null && !flags.force) {
        skipped++;
        io.err.write(`${title(entry)}: ${entry.file} has changes here, --force writes over them\n`);
        continue;
      }

      await writeInside(io.cwd, entry.file, detail.source);
      io.out.write(`wrote ${entry.file}${detail.graph ? ", it is drawn in Kumi on the panel" : ""}\n`);
    }
  }

  return skipped > 0 ? 1 : 0;
}

async function init(io, flags) {
  if ((await readConfig(io.cwd).catch(() => null)) && !flags.force) {
    throw new Stop(`${configName} is already here, pull --all adds what the game has`);
  }

  const context = await connect(io, flags, null);

  needs(context, "read", "read the code of the game");

  const config = { url: context.url, game: context.game, plugins: {}, rooms: {}, loops: {} };

  for (const kind of kindNames) {
    for (const name of (await remoteOf(context, kind)).keys()) {
      config[kind][name] = `server/${kind}/${name}.luau`;
    }
  }

  await writeConfig(io.cwd, config);
  io.out.write(`made ${configName} for ${context.who.game}\n`);

  return pull(io, { ...flags, all: false }, []);
}

// What the server said, in a sentence a person can act on
function explain(error, url) {
  if (error.code === "unreachable") {
    return `can't reach ${url}: ${error.body.message}`;
  }

  if (error.code === "code_error") {
    return error.body.message;
  }

  if (error.status === 404) {
    return `the game said ${error.code}, the key may lack the scope for it`;
  }

  return `the game answered ${error.status} ${error.code}`;
}

export async function main(argv, io) {
  let parsed;

  try {
    parsed = parse(argv);

    if (!parsed.command || parsed.flags.help || parsed.command === "help") {
      io.out.write(`${usage}\n`);
      return parsed.command ? 0 : 2;
    }

    switch (parsed.command) {
      case "init":
        return await init(io, parsed.flags);
      case "status":
        return await status(io, parsed.flags);
      case "push":
        return await push(io, parsed.flags, parsed.names);
      case "pull":
        return await pull(io, parsed.flags, parsed.names);
      case "whoami":
        return await whoami(io, parsed.flags);
      default:
        throw new Stop(`Unknown command ${parsed.command}\n\n${usage}`);
    }
  } catch (error) {
    if (error instanceof Stop || error instanceof ConfigError || error instanceof FileError) {
      io.err.write(`${error.message}\n`);
      return 1;
    }

    if (error instanceof ApiError) {
      io.err.write(`${explain(error, parsed?.flags.url ?? "the site")}\n`);
      return 1;
    }

    throw error;
  }
}
