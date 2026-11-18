import { AnsekaiError, Timeline, createClient } from "/dist/index.js";

import { fireEvery, range } from "./arena.js";
import { Arena } from "./game.js";

// Everything that talks to Ansekai lives here, game.js only draws and walks
const settingsKey = "ansekai.ridgeline";
const template = "arena"; // The room template in the panel
const sendEvery = 1 / 30; // Seconds between two moves sent to the room

const page = {
  front: document.querySelector("#front"),
  form: document.querySelector("#connect"),
  url: document.querySelector("#url"),
  key: document.querySelector("#key"),
  name: document.querySelector("#name"),
  play: document.querySelector("#play"),
  message: document.querySelector("#message"),
  record: document.querySelector("#record"),
  hud: document.querySelector("#hud"),
  hint: document.querySelector("#hint"),
  hp: document.querySelector("#hp"),
  hpBar: document.querySelector("#hp-bar"),
  score: document.querySelector("#score"),
  ping: document.querySelector("#ping"),
  feed: document.querySelector("#feed"),
  marker: document.querySelector("#marker"),
  banner: document.querySelector("#banner"),
  board: document.querySelector("#board"),
  rows: document.querySelector("#rows"),
  view: document.querySelector("#view"),
};

const problems = {
  invalid_key: "That game key isn't right.",
  method_disabled: "Turn on the Guest method in Auth of the game.",
  template_not_found: 'The game has no room template called "arena", the README says how to add it.',
  template_not_published: "Publish the arena template in the panel first.",
  players_cant_open: 'Turn on "Players can open rooms" for the arena template.',
  function_not_found: "Publish the profile plugin in the panel first.",
  too_many_rooms: "The plan of the game can't keep more rooms open.",
  room_full: "That arena is full, try again.",
  network_error: "Can't reach the server.",
};

let ansekai = null;
let arena = null;
let room = null;
let me = null;
const timelines = new Map(); // Player id to the snapshots of the room
const names = new Map();
let last = performance.now();
let sinceSend = 0;
let sinceShot = 0;
let alive = false;

function problemOf(error) {
  return error instanceof AnsekaiError ? (problems[error.code] ?? `Something went wrong: ${error.code}`) : "Something went wrong.";
}

function loadSettings() {
  try {
    return JSON.parse(localStorage.getItem(settingsKey) ?? "{}");
  } catch {
    return {};
  }
}

function saveSettings(settings) {
  try {
    localStorage.setItem(settingsKey, JSON.stringify(settings));
  } catch {
    // A private window keeps nothing, the fields stay filled for this visit
  }
}

// Player Data counts kills, deaths and wins, the profile plugin made in Kumi reads them back
async function showRecord() {
  try {
    const record = await ansekai.plugins.call("profile");

    page.record.textContent = `${record.kills} kills · ${record.deaths} deaths · ${record.wins} rounds won`;
  } catch (error) {
    page.record.textContent = problemOf(error);
  }
}

// An arena with a free place, or a new one when every arena is full
async function findArena() {
  const open = await ansekai.rooms.list({ template });
  const free = open.find((info) => info.players < info.maxPlayers);

  return free ?? (await ansekai.rooms.create(template));
}

function nameOf(id) {
  return id === me ? "You" : (names.get(id) ?? "Player");
}

function feed(text, tone) {
  const line = document.createElement("li");

  line.textContent = text;
  line.className = tone ?? "";
  page.feed.prepend(line);
  setTimeout(() => line.remove(), 5000);

  while (page.feed.children.length > 5) {
    page.feed.lastChild.remove();
  }
}

function banner(text, seconds) {
  page.banner.textContent = text;
  page.banner.hidden = !text;
  clearTimeout(banner.timer);

  if (seconds) {
    banner.timer = setTimeout(() => (page.banner.hidden = true), seconds * 1000);
  }
}

function scoreboard() {
  const rows = [...room.state.entries()]
    .filter(([key]) => key.startsWith("players/"))
    .map(([key, value]) => ({ id: key.slice(8), ...value }))
    .sort((a, b) => b.kills - a.kills || a.deaths - b.deaths);

  page.rows.replaceChildren(
    ...rows.map((row) => {
      const line = document.createElement("tr");

      line.className = row.id === me ? "me" : "";

      for (const value of [row.name ?? "Player", row.kills, row.deaths, row.alive ? "" : "down"]) {
        const cell = document.createElement("td");

        cell.textContent = value;
        line.append(cell);
      }

      return line;
    }),
  );
}

// The state of the room: every player with where it stands and its score, only what changed comes
function onState(change) {
  for (const [key, value] of Object.entries(change.set)) {
    if (!key.startsWith("players/")) {
      continue;
    }

    const id = key.slice(8);

    names.set(id, value.name);

    if (id === me) {
      // The room puts the player at a spawn when it comes back, the client walks from there
      if (value.alive && !alive) {
        arena.place(value.at);
        banner("", 0);
      }

      if (!value.alive && alive) {
        banner("You are down, back in a moment", 0);
      }

      alive = value.alive;
      arena.alive = alive;
      page.hp.textContent = value.hp;
      page.hpBar.style.width = `${value.hp}%`;
      page.hpBar.className = value.hp > 60 ? "" : value.hp > 30 ? "low" : "critical";
      page.score.textContent = `${value.kills} / ${value.deaths}`;
      continue;
    }

    if (!timelines.has(id)) {
      timelines.set(id, new Timeline());
    }

    timelines.get(id).push(change.time, value);
  }

  for (const key of change.removed) {
    const id = key.slice(8);

    timelines.delete(id);
    arena.forget(id);
  }

  if (!page.board.hidden) {
    scoreboard();
  }
}

function onMessage(message) {
  if (message.kind === "shot" && message.by !== me) {
    arena.tracer(message.from, message.to, false);
  }

  if (message.kind === "hit") {
    page.marker.className = message.head ? "head" : "";
    page.marker.hidden = false;
    clearTimeout(onMessage.marker);
    onMessage.marker = setTimeout(() => (page.marker.hidden = true), 160);
  }

  if (message.kind === "kill") {
    const tone = message.by === me ? "mine" : message.victim === me ? "lost" : "";

    feed(`${nameOf(message.by)} ${message.head ? "◎" : "→"} ${nameOf(message.victim)}`, tone);
  }

  if (message.kind === "round") {
    banner(message.winner === me ? "You won the round" : `${nameOf(message.winner)} won the round`, 4);
    void showRecord();
  }
}

function frame(now) {
  const dt = Math.min((now - last) / 1000, 0.05);

  last = now;
  requestAnimationFrame(frame);

  if (!room) {
    arena.draw(dt);
    return;
  }

  arena.move(dt);

  // Others are drawn a little in the past, the same moment a shot is checked at
  const at = room.renderTime();

  for (const [id, timeline] of timelines) {
    const moment = timeline.at(at);

    if (moment) {
      arena.show(id, moment, names.get(id));
    }
  }

  sinceSend += dt;
  sinceShot += dt;

  const player = arena.player;

  if (alive && sinceSend >= sendEvery) {
    sinceSend = 0;
    room.input({ kind: "move", at: { x: player.position.x, y: player.position.y, z: player.position.z }, yaw: player.yaw, pitch: player.pitch });
  }

  // The shot shows at once, the room checks it against what this player saw and answers with hits and kills
  if (alive && arena.firing && arena.locked && sinceShot >= fireEvery) {
    sinceShot = 0;

    const direction = arena.aim();
    const from = arena.eye();

    room.input({ kind: "shoot", at: room.renderTime(), direction: { x: direction.x, y: direction.y, z: direction.z } });
    arena.fire();
    arena.tracer(from, from.clone().addScaledVector(direction, range), true);
  }

  page.ping.textContent = room.ping === null ? "" : `${Math.round(room.ping * 1000)} ms`;
  page.hint.hidden = arena.locked;
  arena.draw(dt);
}

async function play(event) {
  event.preventDefault();

  const settings = { url: page.url.value.trim().replace(/\/+$/, ""), key: page.key.value.trim(), name: page.name.value.trim() || "Player" };

  saveSettings(settings);
  page.play.disabled = true;
  page.message.textContent = "";

  try {
    ansekai = createClient({ url: settings.url, gameKey: settings.key });

    // A guest keeps its id on this browser, its kills stay with it
    if (!(await ansekai.auth.me())) {
      await ansekai.auth.guest();
    }

    me = (await ansekai.auth.me()).id;
    await showRecord();

    const info = await findArena();

    room = await ansekai.rooms.join(info.id);
    room.on("state", onState);
    room.on("message", onMessage);
    room.on("closed", () => leave("The arena closed."));
    room.on("lost", () => leave("The connection to the arena dropped."));
    room.on("kicked", () => leave("The arena sent you out."));
    await room.send({ kind: "hello", name: settings.name });

    page.front.hidden = true;
    page.hud.hidden = false;
    arena.canvas.requestPointerLock();
  } catch (error) {
    page.message.textContent = problemOf(error);
    room = null;
  } finally {
    page.play.disabled = false;
  }
}

function leave(why) {
  room = null;
  alive = false;
  arena.alive = false;
  timelines.clear();

  for (const id of [...arena.others.keys()]) {
    arena.forget(id);
  }

  document.exitPointerLock();
  page.hud.hidden = true;
  page.front.hidden = false;
  page.message.textContent = why;

  if (ansekai) {
    void showRecord();
  }
}

addEventListener("keydown", (event) => {
  if (event.code === "Tab" && room) {
    event.preventDefault();
    page.board.hidden = false;
    scoreboard();
  }

  if (event.code === "Escape" && room && !arena.locked) {
    void room.leave().finally(() => leave("You left the arena."));
  }
});

addEventListener("keyup", (event) => {
  if (event.code === "Tab") {
    page.board.hidden = true;
  }
});

addEventListener("beforeunload", () => void room?.leave());

const saved = loadSettings();

page.url.value = saved.url ?? "http://127.0.0.1:4000";
page.key.value = saved.key ?? "";
page.name.value = saved.name ?? "";
page.form.addEventListener("submit", play);

arena = new Arena(page.view);
requestAnimationFrame(frame);
