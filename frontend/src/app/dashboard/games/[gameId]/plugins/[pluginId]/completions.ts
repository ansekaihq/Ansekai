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

const anteikuMembers: Completion[] = [
  call("rpc", 'rpc("${name}", function(ctx, params)\n\t${}\nend)', "(name, function, options?)", "A function that game clients call. Add { public = true } to allow calls without a player."),
  call("on", 'on("${player.registered}", function(ctx, event)\n\t${}\nend)', "(hook, function)", "Runs by itself when something happens."),
  call("every", 'every("${name}", ${seconds}, function()\n\t${}\nend)', "(name, seconds, function)", "Runs by itself, every 60 seconds at most."),
  call("fail", 'fail("${code}")', "(code)", "Stops the run, undoes its writes and gives the client this code. Small letters, digits and _."),
  call("log", "log(${})", "(...)", "Writes a line to the logs in the panel."),
  { label: "data", detail: "Player Data", info: "What each player keeps.", type: "namespace" },
  { label: "realtime", detail: "Realtime Database", info: "What the whole game shares.", type: "namespace" },
];

const ctxMembers: Completion[] = [
  { label: "player", detail: "string?", info: "The id of the player, nil in a public rpc without a player and in a timer.", type: "property" },
  { label: "plugin", detail: "string", info: "The name of this plugin.", type: "property" },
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
];

const blocks: Completion[] = [
  snippetCompletion('anteiku.rpc("${name}", function(ctx, params)\n\t${}\nend)', { label: "rpc", detail: "new call", info: "A function that game clients call.", type: "keyword" }),
  snippetCompletion('anteiku.on("${player.registered}", function(ctx, event)\n\t${}\nend)', { label: "hook", detail: "new event", info: "Runs when something happens.", type: "keyword" }),
  snippetCompletion('anteiku.every("${name}", ${seconds}, function()\n\t${}\nend)', { label: "job", detail: "new timer", info: "Runs by itself on a timer.", type: "keyword" }),
  snippetCompletion("if ${condition} then\n\t${}\nend", { label: "if", detail: "block", type: "keyword" }),
  snippetCompletion("for ${key}, ${value} in ${items} do\n\t${}\nend", { label: "for", detail: "block", type: "keyword" }),
  snippetCompletion("function ${name}(${})\n\t\nend", { label: "function", detail: "block", type: "keyword" }),
  snippetCompletion("local function ${name}(${})\n\t\nend", { label: "local function", detail: "block", type: "keyword" }),
];

const topLevel: Completion[] = [
  ...blocks,
  { label: "anteiku", detail: "plugin API", type: "namespace", boost: 10 },
  ...Object.keys(libraries).map((label) => ({ label, detail: "library", type: "namespace" })),
  ...globals.map((label) => ({ label, type: "function" })),
  ...keywords.filter((label) => !blocks.some((block) => block.label === label)).map((label) => ({ label, type: "keyword" })),
];

const members: Record<string, Completion[]> = {
  anteiku: anteikuMembers,
  "anteiku.data": dataMembers,
  "anteiku.realtime": realtimeMembers,
  ctx: ctxMembers,
  event: eventMembers,
  ...Object.fromEntries(Object.entries(libraries).map(([library, names]) => [library, names.map((label) => ({ label, type: "function" }))])),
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

export function luauCompletions(context: CompletionContext): CompletionResult | null {
  const node = syntaxTree(context.state).resolveInner(context.pos, -1);

  if (node.name.includes("comment")) {
    return null;
  }

  // Inside the quotes of anteiku.on( only a hook name makes sense
  const line = context.state.doc.lineAt(context.pos);
  const hook = /anteiku\.on\(\s*"([\w.]*)$/.exec(line.text.slice(0, context.pos - line.from));

  if (hook) {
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

  return { from: word.from, options: [...namesIn(context.state.doc.toString(), word.from), ...topLevel], validFor: /^\w*$/ };
}
