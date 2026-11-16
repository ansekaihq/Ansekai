import { AnsekaiError, createClient } from "/dist/index.js";

import { World } from "./world.js";

// Everything that talks to Ansekai lives here, world.js only draws
const settingsKey = "ansekai.isles";
const characterKey = "ansekai.isles.character";
const template = "isles"; // The room template in the panel
const colors = ["#e8794a", "#e0b23c", "#5aa864", "#2f8fb3", "#7b6ad6", "#d65a8c", "#3b4a63"];

const page = {
  front: document.querySelector("#front"),
  connect: document.querySelector("#connect"),
  signIn: document.querySelector("#sign-in"),
  account: document.querySelector("#account"),
  guest: document.querySelector("#guest"),
  character: document.querySelector("#character"),
  colors: document.querySelector("#colors"),
  where: document.querySelector("#where"),
  signOut: document.querySelector("#sign-out"),
  message: document.querySelector("#message"),
  forget: document.querySelector("#forget"),
  hud: document.querySelector("#hud"),
  place: document.querySelector("#place"),
  people: document.querySelector("#people"),
  shells: document.querySelector("#shells"),
  crystals: document.querySelector("#crystals"),
  toasts: document.querySelector("#toasts"),
  lines: document.querySelector("#lines"),
  say: document.querySelector("#say"),
  gone: document.querySelector("#gone"),
  goneTitle: document.querySelector("#gone-title"),
  goneText: document.querySelector("#gone-text"),
  again: document.querySelector("#again"),
};

const problems = {
  invalid_key: "That game key isn't right.",
  invalid_credentials: "The email or the password is wrong.",
  email_taken: "That email has an account, sign in instead.",
  method_disabled: "The game doesn't allow this way of signing in, turn it on in the panel.",
  template_not_found: 'The game has no room template called "isles", the README says how to add it.',
  template_not_published: "Publish the isles template in the panel first.",
  players_cant_open: 'Turn on "Players can open rooms" for the isles template.',
  region_not_allowed: "That region isn't picked for rooms in the settings of the game.",
  too_many_rooms: "The plan of the game can't keep more rooms open.",
  room_full: "That isle is full, try again.",
  network_error: "Can't reach the server.",
};

let ansekai = null;
let world = null;
let room = null;
let region = "";
let character = loadCharacter();
const names = new Map(); // Player id to name, for the chat

function show(view) {
  page.connect.hidden = view !== "connect";
  page.signIn.hidden = view !== "sign-in";
  page.character.hidden = view !== "character";
  page.forget.hidden = view === "connect";
  page.front.hidden = view === "playing";
  page.hud.hidden = view !== "playing";
}

function say(text) {
  page.message.textContent = text ?? "";
}

function problemOf(error) {
  return error instanceof AnsekaiError ? (problems[error.code] ?? `Something went wrong: ${error.code}`) : "Something went wrong.";
}

async function busy(button, work) {
  button.disabled = true;
  say("");

  try {
    await work();
  } catch (error) {
    say(problemOf(error));
    console.error(error);
  } finally {
    button.disabled = false;
  }
}

function loadCharacter() {
  try {
    return JSON.parse(localStorage.getItem(characterKey)) ?? {};
  } catch {
    return {};
  }
}

function toast(text) {
  const line = document.createElement("p");

  line.textContent = text;
  page.toasts.append(line);
  setTimeout(() => line.remove(), 2700);
}

function chatLine(text, note = false) {
  const line = document.createElement("li");

  line.textContent = text;
  line.classList.toggle("note", note);
  page.lines.append(line);

  while (page.lines.children.length > 8) {
    page.lines.firstElementChild.remove();
  }
}

function setBag(kind, count) {
  const counter = kind === "crystal" ? page.crystals : page.shells;

  counter.textContent = String(count);
  counter.parentElement.classList.remove("bump");
  void counter.parentElement.offsetWidth;
  counter.parentElement.classList.add("bump");
}

function updatePeople() {
  const count = world?.playerCount ?? 0;

  page.people.textContent = `${count} ${count === 1 ? "drifter" : "drifters"} here`;
}

// Connecting to a game, the key and the server stay on this device
async function connect(settings) {
  ansekai = createClient(settings);

  const player = await ansekai.auth.me();

  if (player) {
    await pickCharacter(player);
  } else {
    show("sign-in");
  }
}

async function pickCharacter(player) {
  page.character.elements.name.value = character.name ?? (player.email ? player.email.split("@")[0] : `Guest ${player.id.slice(0, 4)}`);
  character.color ??= colors[Math.floor(Math.random() * colors.length)];
  drawColors();
  show("character");

  // The closest region of the game, from a ping to a server of each
  try {
    region = await ansekai.rooms.nearestRegion();
    page.where.textContent = `You'll land in ${region || "this server"}, the closest region to you.`;
  } catch (error) {
    page.where.textContent = problemOf(error);
  }
}

function drawColors() {
  page.colors.replaceChildren(
    ...colors.map((color) => {
      const button = document.createElement("button");

      button.type = "button";
      button.style.background = color;
      button.ariaLabel = color;
      button.ariaPressed = String(character.color === color);
      button.addEventListener("click", () => {
        character.color = color;
        drawColors();
      });

      return button;
    }),
  );
}

// The fullest isle of the region that still has room, a new one when there is none
async function findIsle() {
  const open = (await ansekai.rooms.list({ template, region })).filter((item) => item.players < item.maxPlayers).sort((first, second) => second.players - first.players);

  return open[0] ?? (await ansekai.rooms.create(template, { region, data: { seed: 7 } }));
}

async function setSail() {
  localStorage.setItem(characterKey, JSON.stringify(character));

  const isle = await findIsle();

  room = await ansekai.rooms.join(isle.id);
  world ??= new World(document.querySelector("#view"), {
    move: (x, z, a) => room?.send({ t: "move", x, z, a }).catch(() => {}),
    pick: (id) => room?.send({ t: "pick", id }).catch(() => {}),
  });

  page.place.textContent = `${isle.region || "This server"} · ${room.protocol}`;
  page.lines.replaceChildren();
  room.on("message", onMessage);
  room.on("closed", ({ reason }) => leftIsle("The tide took the isle", reason === "empty" ? "Everyone had left." : `The isle closed: ${reason}.`));
  room.on("kicked", () => leftIsle("You were sent ashore", "The isle sent you away."));
  room.on("lost", () => leftIsle("The line went quiet", "The connection to the isle dropped."));

  await room.send({ t: "hi", name: character.name, color: character.color });
  show("playing");
}

function leftIsle(title, text) {
  room = null;
  world?.clear();
  page.goneTitle.textContent = title;
  page.goneText.textContent = text;
  page.hud.hidden = true;
  page.gone.hidden = false;
}

// What the room sends, isles.luau writes these
function onMessage(message) {
  switch (message.t) {
    case "welcome":
      world.welcome(message, character);
      names.clear();

      for (const player of message.players ?? []) {
        names.set(player.id, player.name);
      }

      page.shells.textContent = String(message.bag.shell);
      page.crystals.textContent = String(message.bag.crystal);
      chatLine(`Welcome to the isles, ${character.name}. Shells lie on the beaches, crystals up on the hills.`, true);
      break;
    case "joined":
      names.set(message.id, message.name);
      world.addPlayer(message);

      if (message.id !== world.myId) {
        chatLine(`${message.name} washed ashore.`, true);
      }

      break;
    case "left":
      chatLine(`${names.get(message.id) ?? "Someone"} sailed away.`, true);
      world.removePlayer(message.id);
      break;
    case "state":
      world.state(message.p);
      break;
    case "item":
      world.addItem(message);
      break;
    case "picked":
      world.removeItem(message.id);

      if (message.by === world.myId) {
        setBag(message.kind, message.count);
        toast(message.kind === "crystal" ? "+1 crystal" : "+1 shell");
      }

      break;
    case "chat":
      chatLine(`${message.name}: ${message.text}`);
      world.say(message.from, message.text);
      break;
  }

  updatePeople();
}

page.connect.addEventListener("submit", (event) => {
  event.preventDefault();

  const form = new FormData(page.connect);
  const settings = { url: String(form.get("url")).trim(), gameKey: String(form.get("gameKey")).trim() };

  void busy(page.connect.querySelector("button"), async () => {
    await connect(settings);
    localStorage.setItem(settingsKey, JSON.stringify(settings));
  });
});

page.account.addEventListener("submit", (event) => {
  event.preventDefault();

  const form = new FormData(page.account);
  const register = event.submitter?.value === "register";

  void busy(event.submitter ?? page.guest, async () => {
    const email = String(form.get("email"));
    const password = String(form.get("password"));
    const player = register ? await ansekai.auth.register(email, password) : await ansekai.auth.login(email, password);

    await pickCharacter(player);
  });
});

page.guest.addEventListener("click", () => void busy(page.guest, async () => pickCharacter(await ansekai.auth.guest())));

page.character.addEventListener("submit", (event) => {
  event.preventDefault();
  character.name = page.character.elements.name.value.trim();
  void busy(page.character.querySelector('button[type="submit"]'), setSail);
});

page.signOut.addEventListener("click", () => void busy(page.signOut, async () => {
  await ansekai.auth.logout();
  show("sign-in");
}));

page.forget.addEventListener("click", () => {
  localStorage.removeItem(settingsKey);
  location.reload();
});

page.again.addEventListener("click", () => {
  page.gone.hidden = true;
  void busy(page.again, setSail).then(() => {
    if (!room) {
      page.gone.hidden = false;
    }
  });
});

// Enter opens the chat, Enter again sends, Escape goes back to walking
const chat = page.say.elements.text;

chat.addEventListener("focus", () => world && (world.typing = true));
chat.addEventListener("blur", () => world && (world.typing = false));
window.addEventListener("keydown", (event) => {
  if (event.key === "Enter" && document.activeElement !== chat && !page.hud.hidden) {
    event.preventDefault();
    chat.focus();
  } else if (event.key === "Escape") {
    chat.blur();
  }
});

page.say.addEventListener("submit", (event) => {
  event.preventDefault();

  const text = chat.value.trim();

  chat.value = "";
  chat.blur();

  if (text && room) {
    room.send({ t: "chat", text }).catch((error) => chatLine(problemOf(error), true));
  }
});

// A game that was connected before opens again by itself
const saved = (() => {
  try {
    return JSON.parse(localStorage.getItem(settingsKey));
  } catch {
    return null;
  }
})();

if (saved?.url && saved?.gameKey) {
  page.connect.elements.url.value = saved.url;
  page.connect.elements.gameKey.value = saved.gameKey;
  connect(saved).catch((error) => {
    say(problemOf(error));
    show("connect");
  });
} else {
  show("connect");
}
