"use client";

import { useCallback, useEffect, useMemo, useRef, useState, type FormEvent } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { Segmented } from "@/components/ui/segmented";
import { SwitchRow } from "@/components/ui/switch";
import type { Dictionary } from "@/lib/i18n";
import { renderMarkdown } from "@/lib/markdown";

import styles from "./docs-editor.module.css";

type Words = Dictionary["admin"]["docsWords"];

type DocSummary = { id: string; slug: string; title: string; section: string; position: number; published: boolean; updatedAt: string };
type Doc = DocSummary & { body: string };

// Where the docs site runs, the link of a page opens it there
const docsUrl = (process.env.NEXT_PUBLIC_TAKATSUKI_URL ?? "http://localhost:3001").replace(/\/+$/, "");

// The address of a new page follows its title until it is changed by hand
function slugOf(title: string) {
  return title
    .toLowerCase()
    .normalize("NFKD")
    .replace(/[̀-ͯ]/g, "")
    .replace(/ı/g, "i")
    .replace(/[^a-z0-9]+/g, "-")
    .replace(/^-+|-+$/g, "")
    .slice(0, 80);
}

// Pages in their order, a section shows up where its first page is
function grouped(docs: DocSummary[], other: string) {
  const sections: { name: string; docs: DocSummary[] }[] = [];

  for (const doc of docs) {
    const name = doc.section || other;
    const found = sections.find((section) => section.name === name);

    if (found) {
      found.docs.push(doc);
    } else {
      sections.push({ name, docs: [doc] });
    }
  }

  return sections;
}

export function DocsEditor({ adminPath, words }: { adminPath: string; words: Words }) {
  const [docs, setDocs] = useState<DocSummary[] | null>(null);
  const [doc, setDoc] = useState<Doc | null>(null);
  const [changed, setChanged] = useState(false);
  const [view, setView] = useState<"write" | "preview">("write");
  const [pending, setPending] = useState(false);
  const [notice, setNotice] = useState<string | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const [asking, setAsking] = useState(false);
  const [draft, setDraft] = useState({ title: "", slug: "", section: "", typed: false });
  const modal = useRef<HTMLDialogElement>(null);
  const headers = useMemo(() => ({ "X-Anteiku-Admin": adminPath }), [adminPath]);

  const loadList = useCallback(async () => {
    const response = await fetch("/api/admin/docs", { headers, cache: "no-store" });

    if (response.ok) {
      setDocs(((await response.json()) as { docs: DocSummary[] }).docs);
    }
  }, [headers]);

  const open = useCallback(
    async (id: string) => {
      const response = await fetch(`/api/admin/doc?${new URLSearchParams({ id })}`, { headers, cache: "no-store" });

      if (response.ok) {
        setDoc(((await response.json()) as { doc: Doc }).doc);
        setChanged(false);
        setNotice(null);
        setProblem(null);
      }
    },
    [headers],
  );

  useEffect(() => {
    const first = window.setTimeout(() => void loadList(), 0);

    return () => window.clearTimeout(first);
  }, [loadList]);

  const post = useCallback(
    async (path: string, body: object) => {
      const response = await fetch(`/api/admin/docs/${path}`, {
        method: "POST",
        headers: { ...headers, "Content-Type": "application/json" },
        body: JSON.stringify(body),
      });

      return { response, answer: (await response.json().catch(() => null)) as { id?: string; error?: string } | null };
    },
    [headers],
  );

  function edit(change: Partial<Doc>) {
    setDoc((current) => (current ? { ...current, ...change } : current));
    setChanged(true);
    setNotice(null);
  }

  const save = useCallback(async () => {
    if (!doc) {
      return;
    }

    setPending(true);
    setProblem(null);

    try {
      const { response, answer } = await post("save", { id: doc.id, slug: doc.slug, title: doc.title, section: doc.section, body: doc.body, published: doc.published });

      if (response.ok) {
        setChanged(false);
        setNotice(words.saved);
        await loadList();
      } else {
        setProblem(words.errors[answer?.error ?? ""] ?? "Couldn't save. Try again.");
      }
    } catch {
      setProblem("Can't reach the server. Check your connection.");
    }

    setPending(false);
  }, [doc, loadList, post, words]);

  // Ctrl or Cmd and S saves like in any editor
  useEffect(() => {
    const keydown = (event: KeyboardEvent) => {
      if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === "s") {
        event.preventDefault();
        void save();
      }
    };

    window.addEventListener("keydown", keydown);

    return () => window.removeEventListener("keydown", keydown);
  }, [save]);

  async function create(event: FormEvent) {
    event.preventDefault();
    setPending(true);
    setProblem(null);

    const { response, answer } = await post("create", { title: draft.title.trim(), slug: draft.slug, section: draft.section.trim() });

    if (response.ok && answer?.id) {
      modal.current?.close();
      await loadList();
      await open(answer.id);
    } else {
      setProblem(words.errors[answer?.error ?? ""] ?? "Couldn't create it. Try again.");
    }

    setPending(false);
  }

  async function move(id: string, direction: "up" | "down") {
    await post("move", { id, direction });
    await loadList();
  }

  async function remove() {
    if (!doc) {
      return;
    }

    setAsking(false);
    await post("delete", { id: doc.id });
    setDoc(null);
    await loadList();
  }

  const preview = useMemo(() => (doc && view === "preview" ? renderMarkdown(doc.body) : ""), [doc, view]);

  if (!docs) {
    return null;
  }

  return (
    <div className={styles.layout}>
      <aside className={styles.list} aria-label="Pages">
        <button
          className={styles.newPage}
          type="button"
          onClick={() => {
            setDraft({ title: "", slug: "", section: doc?.section ?? "", typed: false });
            setProblem(null);
            modal.current?.showModal();
          }}
        >
          + {words.new}
        </button>

        {docs.length === 0 && <p className={styles.hint}>{words.empty}</p>}

        {grouped(docs, words.noSection).map((section) => (
          <div key={section.name} className={styles.section}>
            <small>{section.name}</small>

            <ul>
              {section.docs.map((item) => (
                <li key={item.id} className={item.id === doc?.id ? styles.current : ""}>
                  <button className={styles.pageButton} type="button" onClick={() => void open(item.id)}>
                    <span>{item.title}</span>
                    {!item.published && <em>{words.draft}</em>}
                  </button>

                  <span className={styles.moves}>
                    <button type="button" aria-label={words.up} title={words.up} onClick={() => void move(item.id, "up")}>
                      <svg viewBox="0 0 24 24" width="14" height="14" fill="none" stroke="currentColor" strokeWidth="2.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
                        <path d="M6 15l6-6 6 6" />
                      </svg>
                    </button>
                    <button type="button" aria-label={words.down} title={words.down} onClick={() => void move(item.id, "down")}>
                      <svg viewBox="0 0 24 24" width="14" height="14" fill="none" stroke="currentColor" strokeWidth="2.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
                        <path d="M6 9l6 6 6-6" />
                      </svg>
                    </button>
                  </span>
                </li>
              ))}
            </ul>
          </div>
        ))}
      </aside>

      {!doc ? (
        <section className={styles.blank}>
          <p>{words.pick}</p>
        </section>
      ) : (
        <section className={styles.editor} aria-label={doc.title}>
          <div className={styles.fields}>
            <input className={styles.titleInput} aria-label={words.title} value={doc.title} maxLength={120} onChange={(event) => edit({ title: event.target.value })} />

            <div className={styles.meta}>
              <label>
                <span>{words.slug}</span>
                <span className={styles.slug}>
                  <i>/</i>
                  <input value={doc.slug} maxLength={80} spellCheck={false} onChange={(event) => edit({ slug: event.target.value.toLowerCase() })} />
                </span>
              </label>
              <label>
                <span>{words.section}</span>
                <input value={doc.section} maxLength={60} placeholder={words.noSection} onChange={(event) => edit({ section: event.target.value })} />
              </label>
            </div>

            <SwitchRow label={doc.published ? words.published : words.draft} checked={doc.published} onChange={(published) => edit({ published })} />
          </div>

          <div className={styles.bar}>
            <Segmented
              label={words.write}
              value={view}
              options={[
                { id: "write", label: words.write },
                { id: "preview", label: words.preview },
              ]}
              onChange={setView}
            />

            <small role="status">{problem ?? notice ?? (changed ? words.unsaved : "")}</small>

            {doc.published && (
              <a className={styles.quiet} href={`${docsUrl}/${doc.slug}`} target="_blank" rel="noreferrer">
                {words.open}
              </a>
            )}
            <button className="button" type="button" disabled={pending || !changed} onClick={() => void save()}>
              {pending ? words.saving : words.save}
            </button>
          </div>

          {view === "write" ? (
            <textarea className={styles.body} aria-label={words.write} value={doc.body} spellCheck={false} onChange={(event) => edit({ body: event.target.value })} />
          ) : (
            <article className={styles.preview} dangerouslySetInnerHTML={{ __html: preview }} />
          )}

          <div className={styles.footer}>
            <button className={styles.danger} type="button" onClick={() => setAsking(true)}>
              {words.delete}
            </button>
          </div>

          {asking && <ConfirmDialog title={words.deleteTitle} subject={doc.title} text={words.deleteText} action={words.delete} cancel={words.cancel} onClose={() => setAsking(false)} onConfirm={() => void remove()} />}
        </section>
      )}

      <dialog ref={modal} className={styles.modal} aria-label={words.new}>
        <form onSubmit={create}>
          <h3>{words.new}</h3>

          <label>
            <span>{words.title}</span>
            <input
              required
              maxLength={120}
              value={draft.title}
              onChange={(event) => setDraft((current) => ({ ...current, title: event.target.value, slug: current.typed ? current.slug : slugOf(event.target.value) }))}
            />
          </label>
          <label>
            <span>{words.slug}</span>
            <input required maxLength={80} spellCheck={false} value={draft.slug} onChange={(event) => setDraft((current) => ({ ...current, slug: event.target.value.toLowerCase(), typed: true }))} />
          </label>
          <label>
            <span>{words.section}</span>
            <input maxLength={60} value={draft.section} list="doc-sections" placeholder={words.sectionHint} onChange={(event) => setDraft((current) => ({ ...current, section: event.target.value }))} />
            <datalist id="doc-sections">
              {[...new Set(docs.map((item) => item.section).filter(Boolean))].map((section) => (
                <option key={section} value={section} />
              ))}
            </datalist>
          </label>

          {problem && <p className={styles.problem}>{problem}</p>}

          <div className={styles.actions}>
            <button className={styles.quiet} type="button" onClick={() => modal.current?.close()}>
              {words.cancel}
            </button>
            <button className="button" type="submit" disabled={pending}>
              {words.create}
            </button>
          </div>
        </form>
      </dialog>
    </div>
  );
}
