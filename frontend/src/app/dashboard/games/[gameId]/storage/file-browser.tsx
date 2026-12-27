"use client";

import { createContext, useContext, useEffect, useRef, useState, type DragEvent, type MouseEvent } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { Select } from "@/components/ui/select";
import type { StorageAccess } from "@/lib/auth";
import { bytes, timeAgo, toneOf } from "@/lib/format";
import { storageAccess } from "@/lib/modules";

import styles from "../game.module.css";

export type StoredFile = {
  id: string;
  name: string;
  contentType: string;
  size: number;
  etag: string;
  access: StorageAccess;
  folder: string;
  ownerId: string | null;
  createdAt: string;
  updatedAt: string;
};

type StoredFolder = { name: string; path: string; files: number; bytes: number };

type Page = { folder: string; files: StoredFile[]; folders: StoredFolder[]; next: string | null; count: number; bytes: number };

type Upload = { key: number; name: string; loaded: number; total: number; problem: string | null };

const accessStyle: Record<StorageAccess, string> = {
  private: styles.accessTag,
  players: `${styles.accessTag} ${styles.accessPlayers}`,
  public: `${styles.accessTag} ${styles.accessPublic}`,
};

const problems: Record<string, string> = {
  file_too_large: "Bigger than this game allows.",
  storage_full: "The plan has no room left.",
  too_many_files: "Your games have as many files as your plan allows.",
  too_many_folders: "The game has 10,000 empty folders already.",
  game_locked: "The plan has no room for this game, nothing new goes into it.",
  invalid_file_name: "This name can't be used.",
  invalid_content_type: "The type of this file can't be used.",
  invalid_folder: "Use up to 16 folders of 1 to 100 characters, without . or .. as a name.",
  network: "The upload was cut off.",
};

const linkSeconds = 24 * 60 * 60;
const fileDrag = "application/x-ansekai-file"; // A file row that moves to a folder, files from the computer carry Files instead
const doneShownMs = 2500;

// A short label from the name, or from the type when the name has no extension
function kindOf(file: { name: string; contentType: string }) {
  const extension = file.name.includes(".") ? file.name.split(".").pop() : file.contentType.split("/").pop();

  return (extension ?? "file").slice(0, 4).toUpperCase();
}

function parentOf(path: string) {
  return path.includes("/") ? path.slice(0, path.lastIndexOf("/")) : "";
}

function cleanFolder(path: string) {
  return path
    .split("/")
    .map((part) => part.trim())
    .filter(Boolean)
    .join("/");
}

// The dialog element covers the whole screen behind its box, a click outside the box is a click on the backdrop
function closeOnBackdrop(event: MouseEvent<HTMLDialogElement>) {
  const box = event.currentTarget.getBoundingClientRect();

  if (event.target === event.currentTarget && (event.clientX < box.left || event.clientX > box.right || event.clientY < box.top || event.clientY > box.bottom)) {
    event.currentTarget.close();
  }
}

// Fetch can't tell how far an upload is, a request can
function send(url: string, ticket: string, file: Blob, onProgress: (loaded: number) => void): Promise<{ status: number; body: { file?: StoredFile; error?: string } }> {
  return new Promise((resolve) => {
    const request = new XMLHttpRequest();

    request.open("POST", url);
    request.setRequestHeader("Content-Type", file.type || "application/octet-stream");

    // An upload changes files, its ticket stays out of the address
    if (ticket) {
      request.setRequestHeader("X-Ansekai-Ticket", ticket);
    }

    request.upload.onprogress = (event) => onProgress(event.loaded);
    request.onload = () => {
      let body = {};

      try {
        body = JSON.parse(request.responseText) as object;
      } catch {}

      resolve({ status: request.status, body });
    };
    request.onerror = () => resolve({ status: 0, body: { error: "network" } });
    request.send(file);
  });
}

function Search({ value, onChange }: { value: string; onChange: (value: string) => void }) {
  return (
    <div className={styles.searchBox}>
      <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" aria-hidden="true">
        <circle cx="11" cy="11" r="7" />
        <path d="m20 20-3.5-3.5" />
      </svg>
      <input type="search" aria-label="Filter files" placeholder="Filter by name or id" value={value} onChange={(event) => onChange(event.target.value)} />
    </div>
  );
}

type Home = {
  origin: string; // The server of the game, empty when it is the main itself
  ticket: string;
  link: (path: string, params: Record<string, string>) => string; // A picture or a download can't send a header, its address holds the ticket
};

const HomeContext = createContext<Home>({ origin: "", ticket: "", link: (path, params) => `${path}?${new URLSearchParams(params)}` });

const ticketRefresh = 4 * 60 * 1000; // A ticket lives for 5 minutes

// Files move straight between the browser and the server of the game, the main can't carry a stream on to it
function useHome(gameId: string): Home | null {
  const [home, setHome] = useState<{ url: string; ticket: string } | null>(null);

  useEffect(() => {
    let active = true;

    const load = () =>
      fetch("/api/game/ticket", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ gameId }) })
        .then((response) => (response.ok ? (response.json() as Promise<{ url: string; ticket: string }>) : null))
        .then((answer) => {
          if (active && answer) {
            setHome(answer);
          }
        })
        .catch(() => {});

    void load();

    const timer = window.setInterval(() => void load(), ticketRefresh);

    return () => {
      active = false;
      window.clearInterval(timer);
    };
  }, [gameId]);

  if (!home) {
    return null;
  }

  return {
    origin: home.url,
    ticket: home.ticket,
    link: (path, params) => `${home.url}${path}?${new URLSearchParams(home.ticket ? { ...params, ticket: home.ticket } : params)}`,
  };
}

function FileDetail({ gameId, file, onClose, onChanged, onDeleted }: { gameId: string; file: StoredFile; onClose: () => void; onChanged: (file: StoredFile) => void; onDeleted: () => void }) {
  const modal = useRef<HTMLDialogElement>(null);
  const picker = useRef<HTMLInputElement>(null);
  const [name, setName] = useState(file.name);
  const [folder, setFolder] = useState(file.folder);
  const [pending, setPending] = useState(false);
  const [asking, setAsking] = useState(false); // A deleted id never comes back, so a delete asks first
  const [note, setNote] = useState<string | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const [replacing, setReplacing] = useState<{ loaded: number; total: number } | null>(null);
  const home = useContext(HomeContext);
  const address = home.link("/api/storage/file", { id: file.id });
  const kind = file.contentType.split("/")[0];

  useEffect(() => {
    modal.current?.showModal();
  }, []);

  async function post(path: string, body: object) {
    setPending(true);
    setProblem(null);

    try {
      const response = await fetch(`/api/game/storage/${path}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, fileId: file.id, ...body }),
      });
      const answer = (await response.json().catch(() => ({}))) as { file?: StoredFile; url?: string; error?: string };

      setPending(false);

      if (!response.ok) {
        setProblem(problems[answer.error ?? ""] ?? "Couldn't do that. Try again.");
        return null;
      }

      return answer;
    } catch {
      setPending(false);
      setProblem("Couldn't do that. Try again.");
      return null;
    }
  }

  async function copy(text: string, label: string) {
    try {
      await navigator.clipboard.writeText(text);
      setNote(label);
    } catch {
      setNote("Copying isn't allowed here.");
    }
  }

  async function change(changes: { name?: string; access?: StorageAccess; folder?: string }) {
    const answer = await post("update", changes);

    if (answer?.file) {
      onChanged(answer.file);
      setNote("Saved.");
    }
  }

  async function link() {
    const answer = await post("url", { expiresIn: linkSeconds });

    if (answer?.url) {
      await copy(`${home.origin || window.location.origin}${answer.url}`, "A link for 24 hours is copied.");
    }
  }

  async function replace(chosen: File) {
    setReplacing({ loaded: 0, total: chosen.size });
    setProblem(null);

    const result = await send(`${home.origin}/api/storage/upload?${new URLSearchParams({ gameId, id: file.id, name: "" })}`, home.ticket, chosen, (loaded) => setReplacing({ loaded, total: chosen.size }));

    setReplacing(null);

    if (result.status === 200 && result.body.file) {
      onChanged(result.body.file);
      setNote("New bytes, the same id.");
    } else {
      setProblem(problems[result.body.error ?? ""] ?? "Couldn't replace it. Try again.");
    }
  }

  async function remove() {
    if (await post("delete", {})) {
      onDeleted();
      modal.current?.close();
    }
  }

  return (
    <dialog ref={modal} className={`${styles.smallModal} ${styles.fileModal}`} aria-label={file.name} onClose={onClose} onClick={closeOnBackdrop}>
      <div className={styles.fileModalHead}>
        <h3>{file.name}</h3>
        <button className={styles.close} type="button" aria-label="Close" onClick={() => modal.current?.close()}>
          ×
        </button>
      </div>

      <div className={styles.filePreview}>
        {/* The optimizer of Next fetches without the cookie of the panel, a private file only answers this way */}
        {/* eslint-disable-next-line @next/next/no-img-element */}
        {kind === "image" && <img src={`${address}&v=${file.etag}`} alt={file.name} />}
        {kind === "audio" && <audio src={`${address}&v=${file.etag}`} aria-label={file.name} controls />}
        {kind === "video" && <video src={`${address}&v=${file.etag}`} aria-label={file.name} controls />}
        {kind !== "image" && kind !== "audio" && kind !== "video" && (
          <span className={styles.fileKindLarge} style={{ background: toneOf(file.contentType) }}>
            {kindOf(file)}
          </span>
        )}
      </div>

      <div className={styles.fileRename}>
        <input aria-label="Name" maxLength={255} spellCheck={false} value={name} onChange={(event) => setName(event.target.value)} />
        <button className={styles.quietButton} type="button" disabled={pending || name.trim() === file.name || name.trim() === ""} onClick={() => void change({ name: name.trim() })}>
          Rename
        </button>
      </div>

      <div className={styles.fileRename}>
        <input aria-label="Folder" placeholder="The root" maxLength={512} spellCheck={false} value={folder} onChange={(event) => setFolder(event.target.value)} />
        <button className={styles.quietButton} type="button" disabled={pending || cleanFolder(folder) === file.folder} onClick={() => void change({ folder: cleanFolder(folder) })}>
          Move
        </button>
      </div>

      <dl className={styles.fileFacts}>
        <div>
          <dt>ID</dt>
          <dd>
            <button className={styles.fileId} type="button" title="Copy the id" onClick={() => void copy(file.id, "The id is copied.")}>
              {file.id}
            </button>
          </dd>
        </div>
        <div>
          <dt>Size</dt>
          <dd>{bytes(file.size)}</dd>
        </div>
        <div>
          <dt>Type</dt>
          <dd>{file.contentType}</dd>
        </div>
        <div>
          <dt>Owner</dt>
          <dd>{file.ownerId ? <code>{file.ownerId}</code> : "The game"}</dd>
        </div>
        <div>
          <dt>Changed</dt>
          <dd>{timeAgo(file.updatedAt)}</dd>
        </div>
      </dl>

      <div className={`${styles.deliveries} ${styles.fileAccess}`} role="radiogroup" aria-label="Access">
        {storageAccess.map((item) => (
          <button key={item.id} type="button" role="radio" aria-checked={item.id === file.access} disabled={pending} onClick={() => item.id !== file.access && void change({ access: item.id })}>
            <b>{item.label}</b>
            <small>{item.text}</small>
          </button>
        ))}
      </div>

      {replacing !== null && (
        <div className={styles.uploadBar} role="progressbar" aria-label="Replacing" aria-valuemin={0} aria-valuemax={100} aria-valuenow={Math.round((replacing.loaded / Math.max(replacing.total, 1)) * 100)}>
          <i style={{ width: `${Math.min((replacing.loaded / Math.max(replacing.total, 1)) * 100, 100)}%` }} />
        </div>
      )}

      <p className={styles.fileNote} role="status">
        {problem ? <span className={styles.error}>{problem}</span> : note}
      </p>

      <input
        ref={picker}
        type="file"
        hidden
        onChange={(event) => {
          const chosen = event.target.files?.[0];

          event.target.value = "";

          if (chosen) {
            void replace(chosen);
          }
        }}
      />

      <div className={`${styles.modalActions} ${styles.fileActions}`}>
        <button className={`${styles.dangerButton} ${styles.pushLeft}`} type="button" disabled={pending} onClick={() => setAsking(true)}>
          Delete
        </button>

        <button className={styles.quietButton} type="button" disabled={pending || replacing !== null} onClick={() => picker.current?.click()}>
          Replace
        </button>

        <button className={styles.quietButton} type="button" disabled={pending} onClick={() => void link()}>
          Copy link
        </button>

        <a className="button" href={address} download={file.name}>
          Download
        </a>
      </div>

      {asking && (
        <ConfirmDialog
          title="Delete this file?"
          subject={file.name}
          text="Its id stops working everywhere it is kept, a deleted file can't come back."
          action="Delete file"
          onClose={() => setAsking(false)}
          onConfirm={() => {
            setAsking(false);
            void remove();
          }}
        />
      )}
    </dialog>
  );
}

function FolderDialog({ gameId, folder, parent, onClose, onDone }: { gameId: string; folder: StoredFolder | null; parent: string; onClose: () => void; onDone: () => void }) {
  const modal = useRef<HTMLDialogElement>(null);
  const [name, setName] = useState(folder?.name ?? "");
  const [pending, setPending] = useState(false);
  const [asking, setAsking] = useState(false); // Every file inside goes too, so a delete asks first
  const [problem, setProblem] = useState<string | null>(null);
  const target = cleanFolder(parent ? `${parent}/${name}` : name);

  useEffect(() => {
    modal.current?.showModal();
  }, []);

  async function post(path: string, body: object) {
    setPending(true);
    setProblem(null);

    try {
      const response = await fetch(`/api/game/storage/${path}`, {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, ...body }),
      });

      setPending(false);

      if (response.ok) {
        onDone();
        modal.current?.close();
      } else {
        const error = ((await response.json().catch(() => null)) as { error?: string } | null)?.error ?? "";

        setProblem(problems[error] ?? (response.status === 400 ? problems.invalid_folder : "Couldn't do that. Try again."));
      }
    } catch {
      setPending(false);
      setProblem("Couldn't do that. Try again.");
    }
  }

  function save() {
    if (!folder) {
      void post("folder", { path: target });
    } else if (target !== folder.path) {
      void post("folder/move", { from: folder.path, to: target });
    } else {
      modal.current?.close();
    }
  }

  return (
    <dialog ref={modal} className={styles.smallModal} aria-label={folder ? folder.name : "New folder"} onClose={onClose} onClick={closeOnBackdrop}>
      <h3>{folder ? "Folder" : "New folder"}</h3>

      <p className={styles.hint}>
        {folder
          ? `${folder.files.toLocaleString("en-US")} ${folder.files === 1 ? "file" : "files"} inside, ${bytes(folder.bytes)}. A new name with slashes moves it deeper, the files keep their ids.`
          : `Inside ${parent ? `/${parent}` : "the root"}. Slashes make folders inside folders.`}
      </p>

      <input
        aria-label="Name"
        placeholder="levels"
        maxLength={512}
        spellCheck={false}
        value={name}
        onChange={(event) => setName(event.target.value)}
        onKeyDown={(event) => {
          if (event.key === "Enter") {
            save();
          }
        }}
      />

      {problem && <p className={styles.error}>{problem}</p>}

      <div className={styles.modalActions}>
        {folder && (
          <button className={`${styles.dangerButton} ${styles.pushLeft}`} type="button" disabled={pending} onClick={() => setAsking(true)}>
            Delete
          </button>
        )}

        <button className={styles.quietButton} type="button" disabled={pending} onClick={() => modal.current?.close()}>
          Cancel
        </button>

        <button className="button" type="button" disabled={pending || target === ""} onClick={save}>
          {folder ? "Save" : "Make"}
        </button>
      </div>

      {folder && asking && (
        <ConfirmDialog
          title="Delete this folder?"
          subject={`/${folder.path}`}
          text={folder.files === 0 ? "The folder is empty." : `${folder.files.toLocaleString("en-US")} ${folder.files === 1 ? "file" : "files"} inside go with it, they can't come back.`}
          action="Delete folder"
          onClose={() => setAsking(false)}
          onConfirm={() => {
            setAsking(false);
            void post("folder/delete", { path: folder.path });
          }}
        />
      )}
    </dialog>
  );
}

export function FileBrowser({ gameId, defaultAccess }: { gameId: string; defaultAccess: StorageAccess }) {
  const home = useHome(gameId);

  // Until the server of the game is known an upload could go to the wrong one
  if (!home) {
    return null;
  }

  return (
    <HomeContext value={home}>
      <Files gameId={gameId} defaultAccess={defaultAccess} />
    </HomeContext>
  );
}

function Files({ gameId, defaultAccess }: { gameId: string; defaultAccess: StorageAccess }) {
  const home = useContext(HomeContext);
  const [folder, setFolder] = useState("");
  const [page, setPage] = useState<Page | null>(null);
  const [version, setVersion] = useState(0);
  const [loadingMore, setLoadingMore] = useState(false);
  const [failed, setFailed] = useState(false);
  const [filter, setFilter] = useState("");
  const [access, setAccess] = useState<StorageAccess>(defaultAccess);
  const [uploads, setUploads] = useState<Upload[]>([]);
  const [dragging, setDragging] = useState(false);
  const [target, setTarget] = useState<string | null>(null); // The folder a dragged file row is over
  const [chosen, setChosen] = useState<StoredFile | null>(null);
  const [editing, setEditing] = useState<StoredFolder | "new" | null>(null);
  const picker = useRef<HTMLInputElement>(null);
  const nextKey = useRef(0);

  // A page of another folder that is still loading must not show under the new one
  const current = page && page.folder === folder ? page : null;
  const wanted = filter.trim().toLowerCase();
  const shownFolders = current?.folders.filter((item) => item.name.toLowerCase().includes(wanted)) ?? [];
  const shown = current?.files.filter((file) => file.name.toLowerCase().includes(wanted) || file.id.startsWith(wanted)) ?? [];
  const crumbs = folder ? folder.split("/").map((name, index, parts) => ({ name, path: parts.slice(0, index + 1).join("/") })) : [];

  useEffect(() => {
    const controller = new AbortController();

    fetch(`/api/game/storage?${new URLSearchParams({ id: gameId, folder })}`, { signal: controller.signal })
      .then(async (response) => {
        if (!response.ok) {
          throw new Error(`Loading failed with ${response.status}`);
        }

        setPage((await response.json()) as Page);
        setFailed(false);
      })
      .catch((error: Error) => {
        if (error.name !== "AbortError") {
          setFailed(true);
        }
      });

    return () => controller.abort();
  }, [gameId, folder, version]);

  function open(path: string) {
    setFolder(path);
    setFilter("");
  }

  async function loadMore() {
    if (!current?.next) {
      return;
    }

    setLoadingMore(true);

    try {
      const response = await fetch(`/api/game/storage?${new URLSearchParams({ id: gameId, folder, after: current.next })}`);

      if (!response.ok) {
        throw new Error(`Loading failed with ${response.status}`);
      }

      const more = (await response.json()) as Page;

      setPage({ ...more, folders: current.folders, files: [...current.files, ...more.files.filter((file) => !current.files.some((known) => known.id === file.id))] });
    } catch {
      setFailed(true);
    }

    setLoadingMore(false);
  }

  function changeUpload(key: number, change: Partial<Upload>) {
    setUploads((list) => list.map((upload) => (upload.key === key ? { ...upload, ...change } : upload)));
  }

  // One after another, a game developer drops a folder of assets and the server gets them in a line
  async function upload(files: File[]) {
    const into = folder;
    const started = files.map((file) => ({ key: nextKey.current++, name: file.name, loaded: 0, total: file.size, problem: null }));

    setUploads((list) => [...list, ...started]);

    for (const [index, file] of files.entries()) {
      const key = started[index].key;
      const result = await send(`${home.origin}/api/storage/upload?${new URLSearchParams({ gameId, name: file.name, access, folder: into })}`, home.ticket, file, (loaded) => changeUpload(key, { loaded }));
      const added = result.body.file;

      if (result.status === 201 && added) {
        setPage((known) => (known ? { ...known, files: known.folder === added.folder ? [added, ...known.files] : known.files, count: known.count + 1, bytes: known.bytes + added.size } : known));
        changeUpload(key, { loaded: file.size });
        window.setTimeout(() => setUploads((list) => list.filter((item) => item.key !== key)), doneShownMs);
      } else {
        changeUpload(key, { problem: problems[result.body.error ?? ""] ?? "Couldn't upload this. Try again." });
      }
    }
  }

  async function moveFile(id: string, to: string) {
    setTarget(null);

    const response = await fetch("/api/game/storage/update", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ gameId, fileId: id, folder: to }),
    }).catch(() => null);

    if (response?.ok) {
      setVersion((count) => count + 1);
    } else {
      setFailed(true);
    }
  }

  // Files from the computer upload here, a file row only moves when it lands on a folder
  function dropped(event: DragEvent) {
    event.preventDefault();
    setDragging(false);

    const files = [...event.dataTransfer.files];

    if (files.length > 0) {
      void upload(files);
    }
  }

  function folderDrop(path: string) {
    return {
      onDragOver: (event: DragEvent) => {
        if (event.dataTransfer.types.includes(fileDrag)) {
          event.preventDefault();
          setTarget(path);
        }
      },
      onDragLeave: () => setTarget((known) => (known === path ? null : known)),
      onDrop: (event: DragEvent) => {
        const id = event.dataTransfer.getData(fileDrag);

        if (id) {
          event.preventDefault();
          event.stopPropagation();
          void moveFile(id, path);
        }
      },
    };
  }

  function replaced(file: StoredFile) {
    setPage((known) => {
      if (!known) {
        return known;
      }

      const old = known.files.find((item) => item.id === file.id);
      const files = file.folder === known.folder ? known.files.map((item) => (item.id === file.id ? file : item)) : known.files.filter((item) => item.id !== file.id);

      return { ...known, files, bytes: known.bytes - (old?.size ?? 0) + file.size };
    });
    setChosen(file);

    if (chosen && file.folder !== chosen.folder) {
      setVersion((count) => count + 1);
    }
  }

  function deleted(file: StoredFile) {
    setPage((known) => (known ? { ...known, files: known.files.filter((item) => item.id !== file.id), count: known.count - 1, bytes: known.bytes - file.size } : known));
  }

  const empty = current && current.files.length === 0 && current.folders.length === 0;

  return (
    <section
      className={`${styles.fileShell} ${dragging ? styles.fileDragging : ""}`}
      aria-label="Files"
      onDragOver={(event) => {
        if (event.dataTransfer.types.includes("Files")) {
          event.preventDefault();
          setDragging(true);
        }
      }}
      onDragLeave={(event) => {
        if (!event.currentTarget.contains(event.relatedTarget as Node | null)) {
          setDragging(false);
        }
      }}
      onDrop={dropped}
    >
      <div className={styles.fileHead}>
        <div>
          <h2>{page ? `${page.count.toLocaleString("en-US")} ${page.count === 1 ? "file" : "files"}` : "Files"}</h2>
          <p>{page ? `${bytes(page.bytes)} in this game` : "Loading"}</p>
        </div>

        <label className={styles.fileAccessPick}>
          <span>New files are</span>
          <Select small label="New files are" value={access} options={storageAccess.map((item) => ({ value: item.id, label: item.label }))} onChange={(picked) => setAccess(picked as StorageAccess)} />
        </label>

        <button className={styles.quietButton} type="button" onClick={() => setEditing("new")}>
          New folder
        </button>

        <button className="button" type="button" onClick={() => picker.current?.click()}>
          Upload
        </button>

        <input
          ref={picker}
          type="file"
          multiple
          hidden
          onChange={(event) => {
            const files = [...(event.target.files ?? [])];

            event.target.value = "";

            if (files.length > 0) {
              void upload(files);
            }
          }}
        />
      </div>

      <nav className={styles.fileCrumbs} aria-label="Folders">
        <button type="button" aria-current={folder === "" ? "page" : undefined} className={target === "" ? styles.fileTarget : undefined} onClick={() => open("")} {...folderDrop("")}>
          All files
        </button>

        {crumbs.map((crumb) => (
          <span key={crumb.path}>
            <i aria-hidden="true">/</i>
            <button type="button" aria-current={crumb.path === folder ? "page" : undefined} className={target === crumb.path ? styles.fileTarget : undefined} onClick={() => open(crumb.path)} {...folderDrop(crumb.path)}>
              {crumb.name}
            </button>
          </span>
        ))}
      </nav>

      {uploads.length > 0 && (
        <ul className={styles.uploadList} aria-label="Uploads">
          {uploads.map((item) => (
            <li key={item.key}>
              <span>
                <b>{item.name}</b>
                <small>{item.problem ? <span className={styles.error}>{item.problem}</span> : item.loaded >= item.total ? "Done" : `${bytes(item.loaded)} of ${bytes(item.total)}`}</small>
              </span>

              {item.problem ? (
                <button className={styles.ruleRemove} type="button" aria-label="Dismiss" onClick={() => setUploads((list) => list.filter((upload) => upload.key !== item.key))}>
                  ×
                </button>
              ) : (
                <div className={styles.uploadBar} role="progressbar" aria-label={item.name} aria-valuemin={0} aria-valuemax={100} aria-valuenow={Math.round((item.loaded / Math.max(item.total, 1)) * 100)}>
                  <i style={{ width: `${item.total === 0 ? 100 : Math.min((item.loaded / item.total) * 100, 100)}%` }} />
                </div>
              )}
            </li>
          ))}
        </ul>
      )}

      {current && !empty && <Search value={filter} onChange={setFilter} />}

      {empty && (
        <button className={styles.fileEmpty} type="button" onClick={() => picker.current?.click()}>
          <b>{folder ? "This folder is empty" : "Drop files here"}</b>
          <small>{folder ? "Drop files here or choose them, they land in this folder." : "Or choose them. Players add their own files through the SDK, each one gets an id for life."}</small>
        </button>
      )}

      {current && !empty && shown.length === 0 && shownFolders.length === 0 && <p className={styles.none}>Nothing matches this filter.</p>}

      {(shown.length > 0 || shownFolders.length > 0) && (
        <>
          <div className={`${styles.fileRow} ${styles.fileRowHead}`} aria-hidden="true">
            <span />
            <span>Name</span>
            <span>Size</span>
            <span>Access</span>
            <span>Owner</span>
            <span>Changed</span>
          </div>

          <ul className={styles.fileTable} aria-label="Files">
            {folder !== "" && wanted === "" && (
              <li>
                <button className={`${styles.fileRow} ${target === parentOf(folder) ? styles.fileTarget : ""}`} type="button" onClick={() => open(parentOf(folder))} {...folderDrop(parentOf(folder))}>
                  <span className={`${styles.fileKind} ${styles.folderKind}`} aria-hidden="true">
                    ↑
                  </span>
                  <span className={styles.fileName}>
                    <b>Up</b>
                    <code>/{parentOf(folder)}</code>
                  </span>
                </button>
              </li>
            )}

            {shownFolders.map((item) => (
              <li key={item.path} className={styles.folderItem}>
                <button className={`${styles.fileRow} ${target === item.path ? styles.fileTarget : ""}`} type="button" onClick={() => open(item.path)} {...folderDrop(item.path)}>
                  <span className={`${styles.fileKind} ${styles.folderKind}`} aria-hidden="true">
                    <svg viewBox="0 0 24 24" width="20" height="20" fill="none" stroke="currentColor" strokeWidth="2" strokeLinejoin="round">
                      <path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2Z" />
                    </svg>
                  </span>
                  <span className={styles.fileName}>
                    <b>{item.name}</b>
                    <code>
                      {item.files.toLocaleString("en-US")} {item.files === 1 ? "file" : "files"}
                    </code>
                  </span>
                  <small>{bytes(item.bytes)}</small>
                </button>

                <button className={styles.folderEdit} type="button" aria-label={`Change ${item.name}`} title="Rename, move or delete" onClick={() => setEditing(item)}>
                  ···
                </button>
              </li>
            ))}

            {shown.map((file) => (
              <li key={file.id}>
                <button
                  className={styles.fileRow}
                  type="button"
                  draggable
                  onDragStart={(event) => {
                    event.dataTransfer.setData(fileDrag, file.id);
                    event.dataTransfer.effectAllowed = "move";
                  }}
                  onDragEnd={() => setTarget(null)}
                  onClick={() => setChosen(file)}
                >
                  <span className={styles.fileKind} style={{ background: toneOf(file.contentType) }} aria-hidden="true">
                    {kindOf(file)}
                  </span>
                  <span className={styles.fileName}>
                    <b>{file.name}</b>
                    <code>{file.id}</code>
                  </span>
                  <small>{bytes(file.size)}</small>
                  <span className={accessStyle[file.access]}>{file.access}</span>
                  <small>{file.ownerId ? `Player ${file.ownerId.slice(0, 8)}` : "The game"}</small>
                  <small>{timeAgo(file.updatedAt)}</small>
                </button>
              </li>
            ))}
          </ul>
        </>
      )}

      {current?.next && (
        <button className={styles.fileMore} type="button" disabled={loadingMore} onClick={() => void loadMore()}>
          {loadingMore ? "Loading..." : "Show more"}
        </button>
      )}

      {failed && <p className={styles.error}>Couldn&apos;t load that. Try again.</p>}

      {dragging && (
        <div className={styles.fileDrop} aria-hidden="true">
          <b>Drop to upload</b>
          <small>
            {storageAccess.find((item) => item.id === access)?.label} files into {folder ? `/${folder}` : "the root"}
          </small>
        </div>
      )}

      {chosen && (
        <FileDetail
          key={chosen.id}
          gameId={gameId}
          file={chosen}
          onClose={() => setChosen(null)}
          onChanged={replaced}
          onDeleted={() => deleted(chosen)}
        />
      )}

      {editing && (
        <FolderDialog
          gameId={gameId}
          folder={editing === "new" ? null : editing}
          parent={editing === "new" ? folder : parentOf(editing.path)}
          onClose={() => setEditing(null)}
          onDone={() => setVersion((count) => count + 1)}
        />
      )}
    </section>
  );
}
