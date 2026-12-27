import { snippetCompletion, type Completion, type CompletionContext, type CompletionResult } from "@codemirror/autocomplete";
import { syntaxTree } from "@codemirror/language";

// What the editor knows about the code of a plugin, only what really exists in the sandbox is listed here

function call(label: string, template: string, detail: string, info: string): Completion {
  return snippetCompletion(template, { label, detail, info, type: "function" });
}

const dataMembers: Completion[] = [
  call("get", "get(${player}, ${key})", "(player, key)", "Reads a value of a player, nil if there is none."),
  call("list", "list(${player})", "(player)", "Reads every key of a player as a table."),
  call("set", "set(${player}, ${key}, ${value})", "(player, key, value, version?)", "Saves a value. With a version it fails if the key changed, version 0 only creates."),
  call("delete", "delete(${player}, ${key})", "(player, key)", "Deletes a key, the result says if it was there."),
  call("increment", "increment(${player}, ${key}, ${amount})", "(player, key, amount?)", "Adds to a number in one step and gives the new value."),
];

const realtimeMembers: Completion[] = [
  call("get", "get(${path})", "(path)", "Reads a value that the whole game shares, nil if there is none."),
  call("list", "list(${path})", "(path?)", "Reads the values at and under a path as a table."),
  call("set", "set(${path}, ${value})", "(path, value, version?)", "Saves a value, listening clients hear it when the run ends well."),
  call("delete", "delete(${path})", "(path)", "Deletes a value, the result says if it was there."),
];

const storageMembers: Completion[] = [
  call("info", "info(${id})", "(id)", "Reads the name, size, type, access and owner of a file, nil if there is none."),
  call("list", "list(${player})", "(player?, after?, folder?)", "Reads a page of files from the newest, of one player or of the whole game. A folder (\"\" is the root) also gives the folders under it. next gives the following page."),
  call("read", "read(${id})", "(id)", "Reads the bytes of a file of 1 MB at most as a string, nil if there is none."),
  call("url", "url(${id})", "(id, seconds?)", "A link that reads the file without a key, for an hour or the given seconds, a week at most."),
  call("setAccess", 'setAccess(${id}, "${public}")', "(id, access)", "Makes a file private, players or public."),
  call("delete", "delete(${id})", "(id)", "Deletes a file, the result says if it was there."),
];

const cacheMembers: Completion[] = [
  call("get", 'get("${key}")', "(key, player?)", "Reads a key of the game, or of a player. nil when it isn't there or ran out."),
  call("set", 'set("${key}", ${value}, { ttl = ${60} })', "(key, value, options?)", "Keeps a value. Options: player, tier (\"memory\" or \"disk\"), ttl in seconds, onlyIfAbsent. false when onlyIfAbsent found the key."),
  call("delete", 'delete("${key}")', "(key, player?)", "Deletes a key, the result says if it was there."),
  call("increment", 'increment("${key}", ${1})', "(key, by?, options?)", "Adds to a number in one step and gives the new number."),
];

const physicsMembers: Completion[] = [
  call(
    "world",
    "world({ maxBodies = ${64} })",
    "(options?)",
    "A world of Jolt Physics. Options: gravity (vector, -9.81 down), maxBodies (1024, 4096 at most). A world has addBox, addSphere, addCapsule, step, raycast, castShape (a box, sphere or capsule moved from one place to another, its first hit with depth), contacts, body and bodyCount, a body has position, rotation, velocity, setPosition, setVelocity, addForce, addImpulse, moveTo and remove. Its memory counts against the loop.",
  ),
];

const physics2dMembers: Completion[] = [
  call(
    "world",
    "world({ maxBodies = ${64} })",
    "(options?)",
    "A world of Box2D. Options: gravity (vector, -9.81 down), maxBodies (1024, 4096 at most). A world has addBox, addCircle, addCapsule, step, raycast, contacts, body and bodyCount, a body has position, angle, velocity, setPosition, setAngle, setVelocity, addForce, addImpulse, moveTo and remove. Its memory counts against the loop.",
  ),
];

const roomsMembers: Completion[] = [
  call("create", 'create("${template}", { players = { ${} } })', "(template, options?)", "Opens a room from a published template and gives its id. Options: players (only they can join), lifetime in seconds, data (the room reads it as ansekai.room.data), region."),
  call("add", "add(${room}, ${player})", "(room, player)", "Sends a player to an open room, the player finds it with rooms.current. false when the room isn't open."),
  call("close", "close(${room})", "(room, result?)", "Ends an open room, the result is kept with its record."),
  call("list", "list()", "()", "The open rooms of the game, each with id, template, players and region."),
];

const roomMembers: Completion[] = [
  { label: "id", detail: "string", info: "The id of this room.", type: "property" },
  { label: "data", detail: "any", info: "What the room was opened with.", type: "property" },
  call("players", "players()", "()", "The players that are in the room now."),
  call("send", "send(${player}, ${message})", "(player, message)", "Sends a table to one player, false when the player isn't in the room."),
  call("broadcast", "broadcast(${message})", "(message)", "Sends a table to every player in the room."),
  call("kick", "kick(${player})", "(player)", "Sends a player out, its socket closes. It can join again."),
  call("close", "close(${result})", "(result?)", "Ends the room after this step, the stop function runs and the result is kept with its record."),
  { label: "sync", detail: "Synced objects", info: "Where the synced objects are, as the room last accepted them.", type: "namespace" },
];

const syncMembers: Completion[] = [
  call("position", "position(${player})", "(player)", "Where the first synced object of a player is, nil while it has none."),
  call("objects", "objects(${player})", "(player?)", "The synced objects of a player, or of everyone: id, owner, prefab, key, position, rotation in radians and velocity."),
];

const pluginMembers: Completion[] = [
  call("rpc", 'rpc("${name}", function(ctx, params)\n\t${}\nend)', "(name, function, options?)", "A function that game clients call. Add { public = true } to allow calls without a player."),
  call("on", 'on("${player.registered}", function(ctx, event)\n\t${}\nend)', "(hook, function)", "Runs by itself when something happens."),
  call("every", 'every("${name}", ${seconds}, function()\n\t${}\nend)', "(name, seconds, function)", "Runs by itself, every 60 seconds at most."),
];

const sharedMembers: Completion[] = [
  call("fail", 'fail("${code}")', "(code)", "Stops this run, undoes its writes and reports this code. Small letters, digits and _."),
  call("log", "log(${})", "(...)", "Writes a line to the logs in the panel."),
  { label: "data", detail: "Player Data", info: "What each player keeps.", type: "namespace" },
  { label: "realtime", detail: "Realtime Database", info: "What the whole game shares.", type: "namespace" },
  { label: "storage", detail: "Storage", info: "Files of the game, found by their ids.", type: "namespace" },
  { label: "cache", detail: "Cache", info: "Fast values that are gone after a restart.", type: "namespace" },
  { label: "physics", detail: "Jolt Physics", info: "Worlds with boxes, spheres and capsules. Keep a world at the top of a loop and step it in the tick.", type: "namespace" },
  { label: "physics2d", detail: "Box2D", info: "Flat worlds with boxes, circles and capsules, for platformers and top down games.", type: "namespace" },
  { label: "rooms", detail: "Rooms", info: "Open rooms from templates and send players to them.", type: "namespace" },
  { label: "mail", detail: "Mail", info: "Send the templates of the Mail page to players.", type: "namespace" },
];

const mailMembers: Completion[] = [
  call(
    "send",
    'send(${player}, { template = "${gift-code}", params = { ${} } })',
    "(player, options)",
    "Sends a template to a player with a proven email. Options: template, params, language (one the template has, its first one without it), from (a connected address, the one for codes without it) and key (the same key sends once). Gives true, or false and why.",
  ),
];

const loopMembers: Completion[] = [
  call("tick", "tick(function(ctx, seconds)\n\t${}\nend)", "(function)", "Runs at the tick rate. Variables outside of it stay between ticks. seconds is the time since the last tick."),
  call("start", "start(function(ctx)\n\t${}\nend)", "(function)", "Runs once when the loop starts."),
  call("stop", "stop(function(ctx)\n\t${}\nend)", "(function)", "Runs once when the loop stops, a crash skips it."),
];

const roomEvents: Completion[] = [
  call("on", 'on("${join}", function(ctx, player)\n\t${}\nend)', "(event, function)", "Runs when a player joins or leaves, or with (ctx, player, message) when a player sends something."),
  { label: "room", detail: "Room", info: "This room, its players and its messages.", type: "namespace" },
];

const pluginContext: Completion[] = [
  { label: "player", detail: "string?", info: "The id of the player, nil in a public rpc without a player and in a timer.", type: "property" },
  { label: "plugin", detail: "string", info: "The name of this plugin.", type: "property" },
];

const loopContext: Completion[] = [
  { label: "tick", detail: "number", info: "How many ticks ran before this one.", type: "property" },
  { label: "rate", detail: "number", info: "Ticks in a second, it can change while the loop runs.", type: "property" },
  { label: "loop", detail: "string", info: "The name of this loop.", type: "property" },
];

const roomContext: Completion[] = [
  { label: "tick", detail: "number", info: "How many ticks ran before this one.", type: "property" },
  { label: "rate", detail: "number", info: "Ticks in a second.", type: "property" },
  { label: "room", detail: "string", info: "The id of this room.", type: "property" },
];

const eventMembers: Completion[] = [{ label: "player", detail: "string", info: "The id of the player this event is about.", type: "property" }];

export const libraries: Record<string, string[]> = {
  string: ["byte", "char", "find", "format", "gmatch", "gsub", "len", "lower", "match", "pack", "packsize", "rep", "reverse", "split", "sub", "unpack", "upper"],
  table: ["clear", "clone", "concat", "create", "find", "freeze", "insert", "isfrozen", "maxn", "move", "pack", "remove", "sort", "unpack"],
  math: ["abs", "acos", "asin", "atan", "atan2", "ceil", "clamp", "cos", "cosh", "deg", "exp", "floor", "fmod", "frexp", "huge", "ldexp", "lerp", "log", "log10", "max", "min", "modf", "noise", "pi", "pow", "rad", "random", "randomseed", "round", "sign", "sin", "sinh", "sqrt", "tan", "tanh"],
  os: ["clock", "date", "difftime", "time"],
  bit32: ["arshift", "band", "bnot", "bor", "btest", "bxor", "countlz", "countrz", "extract", "lrotate", "lshift", "replace", "rrotate", "rshift"],
  coroutine: ["close", "create", "isyieldable", "resume", "running", "status", "wrap", "yield"],
  utf8: ["char", "charpattern", "codepoint", "codes", "len", "offset"],
};

export const globals = ["assert", "error", "getmetatable", "ipairs", "next", "pairs", "pcall", "print", "rawequal", "rawget", "rawlen", "rawset", "select", "setmetatable", "tonumber", "tostring", "type", "typeof", "xpcall"];

const keywords = ["and", "break", "continue", "do", "else", "elseif", "end", "false", "for", "function", "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"];

const hooks: Completion[] = [
  { label: "player.registered", detail: "hook", info: "After a player signs up.", type: "constant" },
  { label: "player.signed_in", detail: "hook", info: "After a player signs in.", type: "constant" },
  { label: "player.verified", detail: "hook", info: "After a player proved the email with a code.", type: "constant" },
];

const codeBlocks: Completion[] = [
  snippetCompletion("if ${condition} then\n\t${}\nend", { label: "if", detail: "block", type: "keyword" }),
  snippetCompletion("for ${key}, ${value} in ${items} do\n\t${}\nend", { label: "for", detail: "block", type: "keyword" }),
  snippetCompletion("function ${name}(${})\n\t\nend", { label: "function", detail: "block", type: "keyword" }),
  snippetCompletion("local function ${name}(${})\n\t\nend", { label: "local function", detail: "block", type: "keyword" }),
];

const pluginBlocks: Completion[] = [
  snippetCompletion('ansekai.rpc("${name}", function(ctx, params)\n\t${}\nend)', { label: "rpc", detail: "new call", info: "A function that game clients call.", type: "keyword" }),
  snippetCompletion('ansekai.on("${player.registered}", function(ctx, event)\n\t${}\nend)', { label: "hook", detail: "new event", info: "Runs when something happens.", type: "keyword" }),
  snippetCompletion('ansekai.every("${name}", ${seconds}, function()\n\t${}\nend)', { label: "job", detail: "new timer", info: "Runs by itself on a timer.", type: "keyword" }),
];

const loopBlocks: Completion[] = [
  snippetCompletion("ansekai.tick(function(ctx, seconds)\n\t${}\nend)", { label: "tick", detail: "at the tick rate", info: "Runs at the tick rate.", type: "keyword" }),
  snippetCompletion("ansekai.start(function(ctx)\n\t${}\nend)", { label: "start", detail: "once", info: "Runs once when the loop starts.", type: "keyword" }),
  snippetCompletion("ansekai.stop(function(ctx)\n\t${}\nend)", { label: "stop", detail: "once", info: "Runs once when the loop stops.", type: "keyword" }),
];

const roomBlocks: Completion[] = [
  snippetCompletion('ansekai.on("join", function(ctx, player)\n\t${}\nend)', { label: "join", detail: "a player came", info: "Runs when a player joins the room.", type: "keyword" }),
  snippetCompletion('ansekai.on("message", function(ctx, player, message)\n\t${}\nend)', { label: "message", detail: "a player sent", info: "Runs for every message of a player.", type: "keyword" }),
  snippetCompletion('ansekai.on("leave", function(ctx, player)\n\t${}\nend)', { label: "leave", detail: "a player went", info: "Runs when a player leaves or its connection drops.", type: "keyword" }),
  ...loopBlocks,
];

function topLevel(blocks: Completion[]): Completion[] {
  const all = [...blocks, ...codeBlocks];

  return [
    ...all,
    { label: "ansekai", detail: "API", type: "namespace", boost: 10 },
    ...Object.keys(libraries).map((label) => ({ label, detail: "library", type: "namespace" })),
    ...globals.map((label) => ({ label, type: "function" })),
    ...keywords.filter((label) => !all.some((block) => block.label === label)).map((label) => ({ label, type: "keyword" })),
  ];
}

const shared: Record<string, Completion[]> = {
  "ansekai.data": dataMembers,
  "ansekai.realtime": realtimeMembers,
  "ansekai.storage": storageMembers,
  "ansekai.cache": cacheMembers,
  "ansekai.physics": physicsMembers,
  "ansekai.physics2d": physics2dMembers,
  "ansekai.rooms": roomsMembers,
  "ansekai.mail": mailMembers,
  ...Object.fromEntries(Object.entries(libraries).map(([library, names]) => [library, names.map((label) => ({ label, type: "function" }))])),
};

const kinds = {
  plugin: { top: topLevel(pluginBlocks), members: { ...shared, ansekai: [...pluginMembers, ...sharedMembers], ctx: pluginContext, event: eventMembers } as Record<string, Completion[]> },
  loop: { top: topLevel(loopBlocks), members: { ...shared, ansekai: [...loopMembers, ...sharedMembers], ctx: loopContext } as Record<string, Completion[]> },
  room: { top: topLevel(roomBlocks), members: { ...shared, ansekai: [...loopMembers, ...roomEvents, ...sharedMembers], "ansekai.room": roomMembers, "ansekai.room.sync": syncMembers, ctx: roomContext } as Record<string, Completion[]> },
};

// The names that this file made itself, a function parameter counts too
function namesIn(text: string, skip: number) {
  const names = new Set<string>();
  const before = text.slice(0, skip);

  for (const match of before.matchAll(/\blocal\s+(?:function\s+)?([A-Za-z_]\w*)|\bfunction\s+([A-Za-z_]\w*)|\bfor\s+([A-Za-z_]\w*)(?:\s*,\s*([A-Za-z_]\w*))?|\bfunction\s*\(([^)]*)\)/g)) {
    for (const part of match.slice(1)) {
      part?.split(",").forEach((name) => names.add(name.trim()));
    }
  }

  names.delete("");

  return [...names].map((label) => ({ label, type: "variable", boost: 5 }));
}

// A loop, a room and a plugin offer different things, the editor only shows what will work
export function luauCompletions(kind: keyof typeof kinds) {
  const { top, members } = kinds[kind];

  return (context: CompletionContext): CompletionResult | null => {
    const node = syntaxTree(context.state).resolveInner(context.pos, -1);

    if (node.name.includes("comment")) {
      return null;
    }

    // Inside the quotes of ansekai.on( only a hook name makes sense
    const line = context.state.doc.lineAt(context.pos);
    const hook = /ansekai\.on\(\s*"([\w.]*)$/.exec(line.text.slice(0, context.pos - line.from));

    if (hook && kind !== "room") {
      return { from: context.pos - (hook[1]?.length ?? 0), options: hooks, validFor: /^[\w.]*$/ };
    }

    if (node.name.includes("string")) {
      return null;
    }

    const word = context.matchBefore(/[A-Za-z_][\w.]*\.?/);

    if (!word) {
      return null;
    }

    const dot = word.text.lastIndexOf(".");

    if (dot >= 0) {
      const options = members[word.text.slice(0, dot)];

      return options ? { from: word.from + dot + 1, options, validFor: /^\w*$/ } : null;
    }

    // Waits for a letter, a list that opens on every key would only get in the way
    if (word.from === word.to && !context.explicit) {
      return null;
    }

    return { from: word.from, options: [...namesIn(context.state.doc.toString(), word.from), ...top], validFor: /^\w*$/ };
  };
}
