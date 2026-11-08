"use client";

import { useEffect, useRef, useState, type DragEvent } from "react";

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
  ownerId: string | null;
  createdAt: string;
  updatedAt: string;
};

type Page = { files: StoredFile[]; next: string | null; count: number; bytes: number };

type Upload = { key: number; name: string; loaded: number; total: number; problem: string | null };

const accessStyle: Record<StorageAccess, string> = {
  private: styles.accessTag,
  players: `${styles.accessTag} ${styles.accessPlayers}`,
  public: `${styles.accessTag} ${styles.accessPublic}`,
};

const problems: Record<string, string> = {
  file_too_large: "Bigger than this game allows.",
  storage_full: "The plan has no room left.",
  invalid_file_name: "This name can't be used.",
  invalid_content_type: "The type of this file can't be used.",
  network: "The upload was cut off.",
};

const linkSeconds = 24 * 60 * 60;
const doneShownMs = 2500;

// A short label from the name, or from the type when the name has no extension
function kindOf(file: { name: string; contentType: string }) {
  const extension = file.name.includes(".") ? file.name.split(".").pop() : file.contentType.split("/").pop();

  return (extension ?? "file").slice(0, 4).toUpperCase();
}

// Fetch can't tell how far an upload is, a request can
function send(url: string, file: Blob, onProgress: (loaded: number) => void): Promise<{ status: number; body: { file?: StoredFile; error?: string } }> {
  return new Promise((resolve) => {
    const request = new XMLHttpRequest();

    request.open("POST", url);
    request.setRequestHeader("Content-Type", file.type || "application/octet-stream");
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

function FileDetail({ gameId, file, onClose, onChanged, onDeleted }: { gameId: string; file: StoredFile; onClose: () => void; onChanged: (file: StoredFile) => void; onDeleted: () => void }) {
  const modal = useRef<HTMLDialogElement>(null);
  const picker = useRef<HTMLInputElement>(null);
  const [name, setName] = useState(file.name);
  const [pending, setPending] = useState(false);
  const [sure, setSure] = useState(false); // A deleted id never comes back, so it takes two clicks
  const [note, setNote] = useState<string | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const [replacing, setReplacing] = useState<{ loaded: number; total: number } | null>(null);
  const address = `/api/storage/file?${new URLSearchParams({ id: file.id })}`;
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
        setProblem(answer.error === "invalid_file_name" ? problems.invalid_file_name : "Couldn't do that. Try again.");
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

  async function change(changes: { name?: string; access?: StorageAccess }) {
    const answer = await post("update", changes);

    if (answer?.file) {
      onChanged(answer.file);
      setNote("Saved.");
    }
  }

  async function link() {
    const answer = await post("url", { expiresIn: linkSeconds });

    if (answer?.url) {
      await copy(`${window.location.origin}${answer.url}`, "A link for 24 hours is copied.");
    }
  }

  async function replace(chosen: File) {
    setReplacing({ loaded: 0, total: chosen.size });
    setProblem(null);

    const result = await send(`/api/storage/upload?${new URLSearchParams({ gameId, id: file.id, name: "" })}`, chosen, (loaded) => setReplacing({ loaded, total: chosen.size }));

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
    <dialog ref={modal} className={`${styles.smallModal} ${styles.fileModal}`} aria-label={file.name} onClose={onClose}>
      <div className={styles.filePreview}>
        {/* The optimizer of Next fetches without the cookie of the panel, a private file only answers this way */}
        {/* eslint-disable-next-line @next/next/no-img-element */}
        {kind === "image" && <img src={`${address}&v=${file.etag}`} alt="" />}
        {kind === "audio" && <audio src={`${address}&v=${file.etag}`} controls />}
        {kind === "video" && <video src={`${address}&v=${file.etag}`} controls />}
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
        <button className={`${styles.dangerButton} ${styles.pushLeft}`} type="button" disabled={pending} onClick={() => (sure ? void remove() : setSure(true))}>
          {sure ? "Delete for good" : "Delete"}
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
    </dialog>
  );
}

export function FileBrowser({ gameId, defaultAccess }: { gameId: string; defaultAccess: StorageAccess }) {
  const [page, setPage] = useState<Page | null>(null);
  const [loadingMore, setLoadingMore] = useState(false);
  const [failed, setFailed] = useState(false);
  const [filter, setFilter] = useState("");
  const [access, setAccess] = useState<StorageAccess>(defaultAccess);
  const [uploads, setUploads] = useState<Upload[]>([]);
  const [dragging, setDragging] = useState(false);
  const [chosen, setChosen] = useState<StoredFile | null>(null);
  const picker = useRef<HTMLInputElement>(null);
  const nextKey = useRef(0);

  const wanted = filter.trim().toLowerCase();
  const shown = page?.files.filter((file) => file.name.toLowerCase().includes(wanted) || file.id.startsWith(wanted)) ?? [];

  useEffect(() => {
    const controller = new AbortController();

    fetch(`/api/game/storage?${new URLSearchParams({ id: gameId })}`, { signal: controller.signal })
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
  }, [gameId]);

  async function loadMore() {
    if (!page?.next) {
      return;
    }

    setLoadingMore(true);

    try {
      const response = await fetch(`/api/game/storage?${new URLSearchParams({ id: gameId, after: page.next })}`);

      if (!response.ok) {
        throw new Error(`Loading failed with ${response.status}`);
      }

      const more = (await response.json()) as Page;

      setPage({ ...more, files: [...page.files, ...more.files.filter((file) => !page.files.some((known) => known.id === file.id))] });
    } catch {
      setFailed(true);
    }

    setLoadingMore(false);
  }

  function changeUpload(key: number, change: Partial<Upload>) {
    setUploads((current) => current.map((upload) => (upload.key === key ? { ...upload, ...change } : upload)));
  }

  // One after another, a game developer drops a folder of assets and the server gets them in a line
  async function upload(files: File[]) {
    const started = files.map((file) => ({ key: nextKey.current++, name: file.name, loaded: 0, total: file.size, problem: null }));

    setUploads((current) => [...current, ...started]);

    for (const [index, file] of files.entries()) {
      const key = started[index].key;
      const result = await send(`/api/storage/upload?${new URLSearchParams({ gameId, name: file.name, access })}`, file, (loaded) => changeUpload(key, { loaded }));
      const added = result.body.file;

      if (result.status === 201 && added) {
        setPage((current) => (current ? { ...current, files: [added, ...current.files], count: current.count + 1, bytes: current.bytes + added.size } : current));
        changeUpload(key, { loaded: file.size });
        window.setTimeout(() => setUploads((current) => current.filter((item) => item.key !== key)), doneShownMs);
      } else {
        changeUpload(key, { problem: problems[result.body.error ?? ""] ?? "Couldn't upload this. Try again." });
      }
    }
  }

  function dropped(event: DragEvent) {
    event.preventDefault();
    setDragging(false);

    const files = [...event.dataTransfer.files];

    if (files.length > 0) {
      void upload(files);
    }
  }

  function replaced(file: StoredFile) {
    setPage((current) => {
      if (!current) {
        return current;
      }

      const old = current.files.find((item) => item.id === file.id);

      return { ...current, files: current.files.map((item) => (item.id === file.id ? file : item)), bytes: current.bytes - (old?.size ?? 0) + file.size };
    });
    setChosen(file);
  }

  function deleted(file: StoredFile) {
    setPage((current) => (current ? { ...current, files: current.files.filter((item) => item.id !== file.id), count: current.count - 1, bytes: current.bytes - file.size } : current));
  }

  return (
    <section
      className={`${styles.fileShell} ${dragging ? styles.fileDragging : ""}`}
      aria-label="Files"
      onDragOver={(event) => {
        event.preventDefault();
        setDragging(true);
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
          <select value={access} onChange={(event) => setAccess(event.target.value as StorageAccess)}>
            {storageAccess.map((item) => (
              <option key={item.id} value={item.id}>
                {item.label}
              </option>
            ))}
          </select>
        </label>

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

      {uploads.length > 0 && (
        <ul className={styles.uploadList} aria-label="Uploads">
          {uploads.map((item) => (
            <li key={item.key}>
              <span>
                <b>{item.name}</b>
                <small>{item.problem ? <span className={styles.error}>{item.problem}</span> : item.loaded >= item.total ? "Done" : `${bytes(item.loaded)} of ${bytes(item.total)}`}</small>
              </span>

              {item.problem ? (
                <button className={styles.ruleRemove} type="button" aria-label="Dismiss" onClick={() => setUploads((current) => current.filter((upload) => upload.key !== item.key))}>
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

      {page && page.files.length > 0 && <Search value={filter} onChange={setFilter} />}

      {page?.files.length === 0 && (
        <button className={styles.fileEmpty} type="button" onClick={() => picker.current?.click()}>
          <b>Drop files here</b>
          <small>Or choose them. Players add their own files through the SDK, each one gets an id for life.</small>
        </button>
      )}

      {page && page.files.length > 0 && shown.length === 0 && <p className={styles.none}>No file matches this filter.</p>}

      {shown.length > 0 && (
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
            {shown.map((file) => (
              <li key={file.id}>
                <button className={styles.fileRow} type="button" onClick={() => setChosen(file)}>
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

      {page?.next && (
        <button className={styles.fileMore} type="button" disabled={loadingMore} onClick={() => void loadMore()}>
          {loadingMore ? "Loading..." : "Show more"}
        </button>
      )}

      {failed && <p className={styles.error}>Couldn&apos;t load that. Try again.</p>}

      {dragging && (
        <div className={styles.fileDrop} aria-hidden="true">
          <b>Drop to upload</b>
          <small>{storageAccess.find((item) => item.id === access)?.label} files</small>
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
    </section>
  );
}
