import { createClient } from "/dist/index.js";

import { setLobbyPlayer, startLobby } from "./lobby.js";
import { startRunner } from "./runner.js";
import { loadSave, startSave } from "./save.js";
import { loadStorage, startStorage } from "./storage.js";
import { busy, log, say, sayError } from "./ui.js";
import { startWorld } from "./world.js";

// Auth and the connection, the other modules live in their own files
const settingsKey = "ansekai.example";
const modules = ["auth", "data", "realtime", "storage"];
const statusMs = 1000;

const page = {
  setup: document.querySelector("#setup"),
  setupForm: document.querySelector("#setup-form"),
  game: document.querySelector("#game"),
  signIn: document.querySelector("#sign-in"),
  authForm: document.querySelector("#auth-form"),
  authSubmit: document.querySelector("#auth-submit"),
  showLogin: document.querySelector("#show-login"),
  showRegister: document.querySelector("#show-register"),
  guest: document.querySelector("#guest"),
  upgradeForm: document.querySelector("#upgrade-form"),
  upgradeSubmit: document.querySelector("#upgrade-submit"),
  player: document.querySelector("#player"),
  mine: document.querySelector("#mine"),
  email: document.querySelector("#player-email"),
  id: document.querySelector("#player-id"),
  expires: document.querySelector("#player-expires"),
  check: document.querySelector("#check"),
  logout: document.querySelector("#logout"),
  forget: document.querySelector("#forget"),
  roads: Object.fromEntries(modules.map((module) => [module, document.querySelector(`#road-${module}`)])),
};

let ansekai = null;
let stops = [];
let registering = false;

function showConnected(connected) {
  page.setup.hidden = connected;
  page.game.hidden = !connected;
  page.forget.hidden = !connected;
}

function chooseForm(register) {
  registering = register;

  page.showLogin.setAttribute("aria-pressed", String(!register));
  page.showRegister.setAttribute("aria-pressed", String(register));
  page.authSubmit.textContent = register ? "Create account" : "Sign in";
  say("");
}

function showPlayer(player) {
  page.signIn.hidden = player !== null;
  page.player.hidden = player === null;
  page.mine.hidden = player === null;

  setLobbyPlayer(player?.id ?? null);

  if (!player) {
    return;
  }

  // A guest has no email until it keeps its progress
  page.email.textContent = player.guest ? "Guest" : player.email;
  page.upgradeForm.hidden = !player.guest;
  page.id.textContent = player.id;
  page.expires.textContent = ansekai.auth.expiresAt?.toLocaleString() ?? "Never";

  loadSave().catch(sayError);
  loadStorage().catch(sayError);
}

// Every module has its own road, this shows what the SDK did by itself
function showRoads() {
  for (const module of modules) {
    const now = ansekai.protocolOf(module);
    const wanted = ansekai.preferredProtocolOf(module);

    page.roads[module].textContent = now === wanted || wanted === "http" ? now : `${now} (wants ${wanted})`;
  }
}

function disconnect() {
  stops.forEach((stop) => stop());
  stops = [];
  ansekai?.close();
  ansekai = null;
}

function connect(settings) {
  disconnect();

  ansekai = createClient(settings);

  startSave(ansekai);
  startRunner(ansekai);
  startStorage(ansekai);

  const timer = setInterval(showRoads, statusMs);

  stops = [ansekai.auth.onChange(showPlayer), startWorld(ansekai), startLobby(ansekai), () => clearInterval(timer)];

  showConnected(true);
  log(`Connected to ${settings.url}`);
}

page.setupForm.addEventListener("submit", (event) => {
  event.preventDefault();

  const form = new FormData(page.setupForm);
  const settings = { url: form.get("url").trim(), gameKey: form.get("gameKey").trim() };

  localStorage.setItem(settingsKey, JSON.stringify(settings));
  connect(settings);
  say("");
});

page.showLogin.addEventListener("click", () => chooseForm(false));
page.showRegister.addEventListener("click", () => chooseForm(true));

page.authForm.addEventListener("submit", (event) => {
  event.preventDefault();

  const form = new FormData(page.authForm);
  const email = form.get("email");
  const password = form.get("password");

  busy(page.authSubmit, async () => {
    say("");

    await (registering ? ansekai.auth.register(email, password) : ansekai.auth.login(email, password));

    log(registering ? "auth.register()" : "auth.login()");
    page.authForm.reset();
    say(registering ? "Welcome!" : "Welcome back!", "good");
  });
});

page.guest.addEventListener("click", () => {
  busy(page.guest, async () => {
    say("");

    await ansekai.auth.guest();

    log("auth.guest()");
    say("Welcome, guest!", "good");
  });
});

// The same player gets an email and a password, its id and everything it saved stay
page.upgradeForm.addEventListener("submit", (event) => {
  event.preventDefault();

  const form = new FormData(page.upgradeForm);

  busy(page.upgradeSubmit, async () => {
    say("");

    await ansekai.auth.upgrade(form.get("email"), form.get("password"));

    log("auth.upgrade()");
    page.upgradeForm.reset();
    say("Your progress is kept, sign in with this email anywhere.", "good");
  });
});

page.check.addEventListener("click", () => {
  busy(page.check, async () => {
    say("");

    const player = await ansekai.auth.me();

    log("auth.me()");

    if (player) {
      say("The server knows this player.", "good");
    }
  });
});

page.logout.addEventListener("click", () => {
  busy(page.logout, async () => {
    say("Signing out...");

    await ansekai.auth.logout();

    log("auth.logout()");
    say("Signed out.");
  });
});

page.forget.addEventListener("click", () => {
  disconnect();
  localStorage.removeItem(settingsKey);
  say("");
  showConnected(false);
});

chooseForm(false);

const saved = localStorage.getItem(settingsKey);

if (saved) {
  connect(JSON.parse(saved));
} else {
  showConnected(false);
}
