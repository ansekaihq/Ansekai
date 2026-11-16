import { AnsekaiError } from "/dist/index.js";

import { loadSave } from "./save.js";
import { busy, log, say } from "./ui.js";

// Calls any function of a live plugin for the signed in player, unlike Try it in the panel the changes stay
const page = {
  form: document.querySelector("#run-form"),
  button: document.querySelector("#run-button"),
  result: document.querySelector("#run-result"),
};

let ansekai = null;

export function startRunner(client) {
  ansekai = client;
  page.result.hidden = true;
}

function show(text, failed) {
  page.result.textContent = text;
  page.result.classList.toggle("failed", failed);
  page.result.hidden = false;
}

page.form.addEventListener("submit", (event) => {
  event.preventDefault();

  const form = new FormData(page.form);
  const name = form.get("name").trim();

  busy(page.button, async () => {
    say("");

    let params;

    try {
      params = JSON.parse(form.get("params") || "{}");
    } catch {
      show("The params aren't valid JSON.", true);
      return;
    }

    try {
      const result = await ansekai.plugins.call(name, params);

      log(`plugins.call("${name}") finished`);
      show(result === null ? "Finished, the changes are saved." : JSON.stringify(result, null, 2), false);
      await loadSave();
    } catch (error) {
      if (!(error instanceof AnsekaiError)) {
        throw error;
      }

      // The run was undone on the server, so the save on the screen is still right
      log(`plugins.call("${name}") stopped with ${error.code}`);
      show(`${error.code}: nothing was changed.`, true);
    }
  });
});
