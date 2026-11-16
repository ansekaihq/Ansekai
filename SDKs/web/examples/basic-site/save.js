import { AnsekaiError } from "/dist/index.js";

import { busy, element, log, say } from "./ui.js";

// Player Data: what one player keeps, it follows them to every device
const page = {
  gold: document.querySelector("#gold"),
  dig: document.querySelector("#dig"),
  buyTorch: document.querySelector("#buy-torch"),
  buyPickaxe: document.querySelector("#buy-pickaxe"),
  heroForm: document.querySelector("#hero-form"),
  heroSave: document.querySelector("#hero-save"),
  keys: document.querySelector("#keys"),
  keyForm: document.querySelector("#key-form"),
  keySave: document.querySelector("#key-save"),
  visitForm: document.querySelector("#visit-form"),
  visitOpen: document.querySelector("#visit-open"),
  visitKeys: document.querySelector("#visit-keys"),
};

let ansekai = null;
let heroVersion = 0; // Version zero means that the key must not exist yet

function showKey(list, entry, onDelete) {
  const line = element("li");

  line.append(element("code", "", entry.key), element("code", "soft", JSON.stringify(entry.value)), element("span", `tag ${entry.access}`, entry.access));

  if (onDelete) {
    const remove = element("button", "remove", "×");

    remove.type = "button";
    remove.setAttribute("aria-label", `Delete ${entry.key}`);
    remove.addEventListener("click", () => busy(remove, () => onDelete(entry)));
    line.append(remove);
  }

  list.append(line);
}

async function removeKey(entry) {
  await ansekai.data.delete(entry.key);
  log(`data.delete("${entry.key}")`);
  await loadSave();
}

export async function loadSave() {
  const entries = await ansekai.data.list();
  const hero = entries.find((entry) => entry.key === "hero");
  const gold = entries.find((entry) => entry.key === "gold");

  heroVersion = hero?.version ?? 0;
  page.heroForm.elements.name.value = hero?.value.name ?? "";
  page.heroForm.elements.level.value = hero?.value.level ?? 1;
  page.gold.textContent = gold?.value ?? 0;
  page.keys.replaceChildren();

  for (const entry of entries) {
    showKey(page.keys, entry, removeKey);
  }

  log(`data.list() gave ${entries.length} keys`);
}

export function heroName() {
  return page.heroForm.elements.name.value.trim() || "A miner";
}

export function startSave(client) {
  ansekai = client;
}

// The rules live in mine.luau on the server, the client only asks
page.dig.addEventListener("click", () => {
  busy(page.dig, async () => {
    say("");

    const answer = await ansekai.plugins.call("dig");

    page.gold.textContent = answer.gold;
    log(`plugins.call("dig") gave ${answer.gold} gold`);
  });
});

function buy(button, item) {
  button.addEventListener("click", () => {
    busy(button, async () => {
      say("");

      try {
        const answer = await ansekai.plugins.call("buy", { item });

        log(`plugins.call("buy") sold a ${item}`);
        say(`You bought a ${item}.`, "good");
        page.gold.textContent = answer.gold;
        await loadSave();
      } catch (error) {
        // What the plugin passed to ansekai.fail is the code here
        if (!(error instanceof AnsekaiError) || error.code !== "not_enough_gold") {
          throw error;
        }

        say("You need more gold.", "bad");
      }
    });
  });
}

buy(page.buyTorch, "torch");
buy(page.buyPickaxe, "pickaxe");

page.heroForm.addEventListener("submit", (event) => {
  event.preventDefault();

  const form = new FormData(page.heroForm);

  busy(page.heroSave, async () => {
    say("");

    try {
      // The version stops a second tab from silently writing over this one
      const entry = await ansekai.data.set("hero", { name: form.get("name"), level: Number(form.get("level")) }, { version: heroVersion });

      heroVersion = entry.version;
      log(`data.set("hero") is version ${entry.version} now`);
      say("Hero saved.", "good");
      await loadSave();
    } catch (error) {
      if (!(error instanceof AnsekaiError) || error.code !== "version_conflict") {
        throw error;
      }

      log("data.set refused an old version");
      say("Another device saved this hero first, here is the newer one.", "bad");
      await loadSave();
    }
  });
});

page.keyForm.addEventListener("submit", (event) => {
  event.preventDefault();

  const form = new FormData(page.keyForm);

  busy(page.keySave, async () => {
    say("");

    let value;

    try {
      value = JSON.parse(form.get("value"));
    } catch {
      say("That value isn't valid JSON.", "bad");
      return;
    }

    await ansekai.data.set(form.get("key").trim(), value);
    log(`data.set("${form.get("key").trim()}")`);
    page.keyForm.reset();
    await loadSave();
  });
});

page.visitForm.addEventListener("submit", (event) => {
  event.preventDefault();

  const playerId = new FormData(page.visitForm).get("player").trim();

  busy(page.visitOpen, async () => {
    say("");
    page.visitKeys.replaceChildren();

    // Only public keys answer, private ones look like they aren't there
    const entries = await ansekai.data.list({ playerId });

    for (const entry of entries) {
      showKey(page.visitKeys, entry);
    }

    log(`data.list({ playerId }) gave ${entries.length} public keys`);
    say(entries.length ? "" : "This player shows nothing to others.");
  });
});
