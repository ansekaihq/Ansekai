import { AnteikuError } from "/dist/index.js";

import { busy, element, log, say } from "./ui.js";

// The Storage module: every file has an id for life, the save keeps the id and the store keeps the bytes
const page = {
  portrait: document.querySelector("#portrait"),
  portraitEmpty: document.querySelector("#portrait-empty"),
  portraitInput: document.querySelector("#portrait-input"),
  portraitButton: document.querySelector("#portrait-button"),
  fileForm: document.querySelector("#file-form"),
  fileSave: document.querySelector("#file-save"),
  files: document.querySelector("#files"),
  folder: document.querySelector("#folder"),
};

const portraitKey = "portrait"; // A Player Data key that keeps the id of the picture

let anteiku = null;
let folder = "";

function size(bytes) {
  return bytes >= 1e6 ? `${(bytes / 1e6).toFixed(1)} MB` : bytes >= 1e3 ? `${(bytes / 1e3).toFixed(1)} KB` : `${bytes} B`;
}

// A public file can sit in an img tag with the game key, the link never expires
function showPortrait(id) {
  page.portrait.hidden = !id;
  page.portraitEmpty.hidden = Boolean(id);

  if (id) {
    page.portrait.src = `${anteiku.storage.publicUrl(id)}&v=${Date.now()}`;
  }
}

async function choosePortrait(file) {
  const saved = await anteiku.data.get(portraitKey);
  const id = typeof saved?.value === "string" ? saved.value : null;

  // The same id stays, so every place that shows the portrait keeps working
  const stored = id
    ? await anteiku.storage.replace(id, file, { name: file.name })
    : await anteiku.storage.upload(file, { name: file.name, folder: "portraits", access: "public" });

  if (!id) {
    await anteiku.data.set(portraitKey, stored.id);
    log(`data.set("${portraitKey}", "${stored.id}")`);
  }

  log(`storage.${id ? "replace" : "upload"}("${file.name}") gave ${stored.id}, ${size(stored.size)}`);
  showPortrait(stored.id);
  await loadFiles();
}

async function openFile(file) {
  // A private file needs a link with a signature, it works in a new tab for an hour
  const url = await anteiku.storage.url(file.id, { expiresIn: 3600 });

  log(`storage.url("${file.id}")`);
  window.open(url, "_blank", "noopener");
}

async function removeFile(file) {
  await anteiku.storage.delete(file.id);
  log(`storage.delete("${file.id}")`);

  const saved = await anteiku.data.get(portraitKey);

  if (saved?.value === file.id) {
    await anteiku.data.delete(portraitKey);
    showPortrait(null);
  }

  await loadFiles();
}

export async function loadFiles() {
  const page_ = await anteiku.storage.list({ folder });

  page.folder.textContent = folder ? `/${folder}` : "/";
  page.files.replaceChildren();

  if (folder) {
    const up = element("li", "folder");
    const button = element("button", "link", "..");

    button.type = "button";
    button.addEventListener("click", () => {
      folder = folder.includes("/") ? folder.slice(0, folder.lastIndexOf("/")) : "";
      loadFiles().catch((error) => say(error.message, "bad"));
    });
    up.append(button);
    page.files.append(up);
  }

  for (const child of page_.folders) {
    const line = element("li", "folder");
    const button = element("button", "link", `${child.name}/`);

    button.type = "button";
    button.addEventListener("click", () => {
      folder = child.path;
      loadFiles().catch((error) => say(error.message, "bad"));
    });
    line.append(button, element("span", "soft", `${child.files} · ${size(child.bytes)}`));
    page.files.append(line);
  }

  for (const file of page_.files) {
    const line = element("li");
    const open = element("button", "link", "Open");
    const remove = element("button", "link", "Delete");

    open.type = "button";
    remove.type = "button";
    open.addEventListener("click", () => busy(open, () => openFile(file)));
    remove.addEventListener("click", () => busy(remove, () => removeFile(file)));
    line.append(element("code", "", file.name), element("span", "soft", `${size(file.size)} · ${file.access}`), open, remove);
    page.files.append(line);
  }

  log(`storage.list({ folder: "${folder}" }) gave ${page_.folders.length} folders and ${page_.files.length} files`);
}

export async function loadStorage() {
  const saved = await anteiku.data.get(portraitKey);

  showPortrait(typeof saved?.value === "string" ? saved.value : null);
  await loadFiles();
}

export function startStorage(client) {
  anteiku = client;

  page.portraitButton.addEventListener("click", () => page.portraitInput.click());
  page.portraitInput.addEventListener("change", () => {
    const file = page.portraitInput.files?.[0];

    page.portraitInput.value = "";

    if (file) {
      busy(page.portraitButton, () => choosePortrait(file));
    }
  });

  // A note goes into the open folder as a text file, private unless the box says otherwise
  page.fileForm.addEventListener("submit", (event) => {
    event.preventDefault();

    const form = page.fileForm.elements;

    busy(page.fileSave, async () => {
      try {
        const stored = await anteiku.storage.upload(form.text.value, { name: `${form.name.value}.txt`, folder, access: form.shared.checked ? "players" : "private" });

        log(`storage.upload("${stored.name}") gave ${stored.id}`);
        page.fileForm.reset();
        await loadFiles();
      } catch (error) {
        if (error instanceof AnteikuError && error.code === "uploads_disabled") {
          say("Players can't upload in this game, turn uploads on in the Storage settings.", "bad");
          return;
        }

        throw error;
      }
    });
  });
}
