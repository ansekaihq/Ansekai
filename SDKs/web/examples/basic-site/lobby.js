import { heroName } from "./save.js";
import { busy, element, log, say } from "./ui.js";

// A shared path: players write here themselves, everyone else hears it at once
const page = {
  messages: document.querySelector("#lobby"),
  form: document.querySelector("#lobby-form"),
  send: document.querySelector("#lobby-send"),
};

const maxMessages = 30;
const messages = new Map();
let ansekai = null;
let playerId = null;

function show() {
  page.messages.replaceChildren();

  // The time starts the path, so the order of the paths is the order of the messages
  const newest = [...messages].sort(([one], [two]) => one.localeCompare(two)).slice(-maxMessages);

  for (const [path, value] of newest) {
    const line = element("li");

    line.append(element("b", "", value.from), element("span", "", value.text));

    if (value.playerId === playerId) {
      const remove = element("button", "remove", "×");

      remove.type = "button";
      remove.setAttribute("aria-label", "Delete message");
      remove.addEventListener("click", () => busy(remove, () => ansekai.realtime.delete(path)));
      line.append(remove);
    }

    page.messages.append(line);
  }

  page.messages.scrollTop = page.messages.scrollHeight;
}

function hear(change) {
  if (change.deleted) {
    messages.delete(change.path);
  } else {
    messages.set(change.path, change.value);
  }

  show();
}

export function startLobby(client) {
  ansekai = client;
  messages.clear();
  show();

  return ansekai.realtime.subscribe("lobby", hear);
}

export function setLobbyPlayer(id) {
  playerId = id;
  show();
}

page.form.addEventListener("submit", (event) => {
  event.preventDefault();

  const text = new FormData(page.form).get("text").trim();

  if (!text) {
    return;
  }

  busy(page.send, async () => {
    say("");

    const path = `lobby/${Date.now()}-${crypto.randomUUID().slice(0, 8)}`;

    await ansekai.realtime.set(path, { from: heroName(), playerId, text });
    log(`realtime.set("${path}")`);
    page.form.reset();
  });
});
