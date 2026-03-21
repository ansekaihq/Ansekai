import { AnteikuError, createClient } from "/dist/index.js";

const settingsKey = "anteiku.example";

const page = {
  setup: document.querySelector("#setup"),
  setupForm: document.querySelector("#setup-form"),
  signIn: document.querySelector("#sign-in"),
  authForm: document.querySelector("#auth-form"),
  authSubmit: document.querySelector("#auth-submit"),
  showLogin: document.querySelector("#show-login"),
  showRegister: document.querySelector("#show-register"),
  player: document.querySelector("#player"),
  email: document.querySelector("#player-email"),
  id: document.querySelector("#player-id"),
  expires: document.querySelector("#player-expires"),
  protocol: document.querySelector("#player-protocol"),
  check: document.querySelector("#check"),
  logout: document.querySelector("#logout"),
  forget: document.querySelector("#forget"),
  message: document.querySelector("#message"),
};

let anteiku = null;
let stopListening = () => {};
let registering = false;

function say(text, tone = "") {
  page.message.textContent = text;
  page.message.className = tone;
}

// The SDK writes a message for people, a wait from the rate limit is added here
function sayError(error) {
  if (!(error instanceof AnteikuError)) {
    say("Something went wrong.", "bad");
    return;
  }

  say(error.retryAfter > 0 ? `${error.message} Try in ${error.retryAfter} seconds.` : error.message, "bad");
}

function show(section) {
  page.setup.hidden = section !== "setup";
  page.signIn.hidden = section !== "sign-in";
  page.player.hidden = section !== "player";
  page.forget.hidden = section === "setup";
}

function chooseForm(register) {
  registering = register;

  page.showLogin.setAttribute("aria-pressed", String(!register));
  page.showRegister.setAttribute("aria-pressed", String(register));
  page.authSubmit.textContent = register ? "Create account" : "Sign in";
  say("");
}

function showPlayer(player) {
  if (!player) {
    show("sign-in");
    return;
  }

  page.email.textContent = player.email;
  page.id.textContent = player.id;
  page.expires.textContent = anteiku.auth.expiresAt?.toLocaleString() ?? "Unknown";
  page.protocol.textContent = anteiku.protocol.toUpperCase();
  show("player");
}

// Run a call with its button off, so a double click can't send it twice
async function busy(button, call) {
  button.disabled = true;

  try {
    await call();
  } catch (error) {
    sayError(error);
  }

  button.disabled = false;
}

function connect(settings) {
  stopListening();

  anteiku = createClient(settings);
  stopListening = anteiku.auth.onChange(showPlayer);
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

    await (registering ? anteiku.auth.register(email, password) : anteiku.auth.login(email, password));

    page.authForm.reset();
    say(registering ? "Welcome!" : "Welcome back!", "good");
  });
});

page.check.addEventListener("click", () => {
  busy(page.check, async () => {
    say("");

    const player = await anteiku.auth.me();

    if (player) {
      say("The server knows this player.", "good");
    }
  });
});

page.logout.addEventListener("click", () => {
  busy(page.logout, async () => {
    say("Signing out...");

    await anteiku.auth.logout();

    say("Signed out.");
  });
});

page.forget.addEventListener("click", () => {
  stopListening();
  localStorage.removeItem(settingsKey);
  anteiku = null;
  say("");
  show("setup");
});

const saved = localStorage.getItem(settingsKey);

if (saved) {
  connect(JSON.parse(saved));
} else {
  show("setup");
}
