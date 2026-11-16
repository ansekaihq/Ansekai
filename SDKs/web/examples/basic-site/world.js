import { busy, element, log, say } from "./ui.js";

// Realtime Database: what the whole game shares, a change in the panel lands here at once
const clientVersion = "1.0.0";

const page = {
  update: document.querySelector("#update"),
  maintenance: document.querySelector("#maintenance"),
  version: document.querySelector("#world-version"),
  motd: document.querySelector("#motd"),
  events: document.querySelector("#events"),
  read: document.querySelector("#world-read"),
  all: document.querySelector("#world-all"),
};

const events = new Map();
let ansekai = null;

function showEvents() {
  page.events.replaceChildren();

  for (const [path, value] of [...events].sort()) {
    page.events.append(element("li", "", `${path.replace("events/", "")}: ${JSON.stringify(value)}`));
  }

  if (events.size === 0) {
    page.events.append(element("li", "soft", "No events right now."));
  }
}

function hearConfig(change) {
  log(`${change.path} ${change.deleted ? "was deleted" : `is ${JSON.stringify(change.value)}`}`);

  if (change.path === "config/version") {
    page.version.textContent = change.value ?? "Unknown";
    page.update.hidden = change.deleted || change.value === clientVersion;
  }

  if (change.path === "config/maintenance") {
    page.maintenance.hidden = change.value !== true;
  }

  if (change.path === "config/motd") {
    page.motd.textContent = change.value ?? "";
  }
}

function hearEvent(change) {
  log(`${change.path} ${change.deleted ? "was deleted" : `is ${JSON.stringify(change.value)}`}`);

  if (change.deleted) {
    events.delete(change.path);
  } else {
    events.set(change.path, change.value);
  }

  showEvents();
}

// Public paths need no player, this runs before anyone signs in
export function startWorld(client) {
  ansekai = client;
  events.clear();
  showEvents();

  const stops = [ansekai.realtime.subscribe("config", hearConfig), ansekai.realtime.subscribe("events", hearEvent)];

  return () => stops.forEach((stop) => stop());
}

page.read.addEventListener("click", () => {
  busy(page.read, async () => {
    say("");

    // One read without listening, null means that the path has no value
    const node = await ansekai.realtime.get("config/version");

    log(`realtime.get("config/version") gave ${node ? JSON.stringify(node.value) : "nothing"}`);
  });
});

page.all.addEventListener("click", () => {
  busy(page.all, async () => {
    say("");

    let after;
    let count = 0;

    // A big game comes in pages, next says where the following page starts
    do {
      const page = await ansekai.realtime.list("", { after, limit: 50 });

      count += page.entries.length;
      after = page.next ?? undefined;
    } while (after);

    log(`realtime.list() gave ${count} values`);
  });
});
