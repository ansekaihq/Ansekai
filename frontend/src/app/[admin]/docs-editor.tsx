"use client";

import { useCallback, useEffect, useMemo, useRef, useState, type FormEvent } from "react";

import { Arrow } from "@/components/ui/arrow";
import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { SwitchRow } from "@/components/ui/switch";
import type { Dictionary, Language } from "@/lib/i18n";
import { renderMarkdown } from "@/lib/markdown";

import { useAdmin } from "./admin-calls";
import type { AdminAnswer } from "./change";
import styles from "./docs-editor.module.css";

type Words = Dictionary["admin"]["docsWords"];

type DocSummary = { id: string; slug: string; title: string; section: string; position: number; published: boolean; updatedAt: string };
type Doc = DocSummary & { body: string };
type View = "write" | "split" | "preview";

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

function ArrowIcon({ down }: { down?: boolean }) {
  return (
    <svg viewBox="0 0 24 24" width="14" height="14" fill="none" stroke="currentColor" strokeWidth="2.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      <path d={down ? "M6 9l6 6 6-6" : "M6 15l6-6 6 6"} />
    </svg>
  );
}

// Why a change didn't happen, nothing when the admin closed the question for the codes
function refusalOf(answer: AdminAnswer, words: Words, otherwise: string) {
  return answer.cancelled ? null : answer.status === 0 ? "Can't reach the server. Check your connection." : (words.errors[answer.body?.error ?? ""] ?? otherwise);
}

// The pages of the docs, a page opens in an editor that takes the whole screen like the editor of a plugin
// docsUrl is the address of the docs site from the settings of the site, the link of a page opens it there
export function DocsEditor({ docsUrl: given, words, language }: { docsUrl: string; words: Words; language: Language }) {
  const docsUrl = (given || "http://localhost:3001").replace(/\/+$/, "");

  const [docs, setDocs] = useState<DocSummary[] | null>(null);
  const [doc, setDoc] = useState<Doc | null>(null);
  const [changed, setChanged] = useState(false);
  const [view, setView] = useState<View>("split");
  const [pending, setPending] = useState(false);
  const [notice, setNotice] = useState<string | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const [asking, setAsking] = useState<"delete" | "leave" | null>(null);
  const [draft, setDraft] = useState({ title: "", slug: "", section: "", typed: false });
  const modal = useRef<HTMLDialogElement>(null);
  const admin = useAdmin();

  const loadList = useCallback(async () => {
    const { ok, body } = await admin.get<{ docs: DocSummary[] }>("/api/admin/docs");

    if (ok && body) {
      setDocs(body.docs);
    }
  }, [admin]);

  const open = useCallback(
    async (id: string) => {
      const { ok, body } = await admin.get<{ doc: Doc }>(`/api/admin/doc?${new URLSearchParams({ id })}`);

      if (ok && body) {
        setDoc(body.doc);
        setChanged(false);
        setNotice(null);
        setProblem(null);
      }
    },
    [admin],
  );

  const post = useCallback((path: string, body: object) => admin.post<{ id?: string }>(`/api/admin/docs/${path}`, body), [admin]);

  useEffect(() => {
    const first = window.setTimeout(() => void loadList(), 0);

    return () => window.clearTimeout(first);
  }, [loadList]);

  // The page behind the editor doesn't scroll while it is open
  useEffect(() => {
    if (!doc) {
      return;
    }

    const before = document.documentElement.style.overflow;

    document.documentElement.style.overflow = "hidden";

    return () => {
      document.documentElement.style.overflow = before;
    };
  }, [doc]);

  function edit(change: Partial<Doc>) {
    setDoc((current) => (current ? { ...current, ...change } : current));
    setChanged(true);
    setNotice(null);
  }

  const save = useCallback(
    async (change: Partial<Doc> = {}) => {
      if (!doc) {
        return;
      }

      const next = { ...doc, ...change };

      setPending(true);
      setProblem(null);

      const answer = await post("save", { id: next.id, slug: next.slug, title: next.title, section: next.section, body: next.body, published: next.published });

      if (answer.ok) {
        setDoc(next);
        setChanged(false);
        setNotice(words.saved);
        await loadList();
      } else {
        setProblem(refusalOf(answer, words, "Couldn't save. Try again."));
      }

      setPending(false);
    },
    [doc, loadList, post, words],
  );

  const close = useCallback(() => {
    setAsking(null);
    setDoc(null);
    setChanged(false);
  }, []);

  // Ctrl or Cmd and S saves like in any editor, Escape goes back to the list
  useEffect(() => {
    if (!doc) {
      return;
    }

    const keydown = (event: KeyboardEvent) => {
      // A question over the editor has the keys for itself
      if (event.target instanceof Element && event.target.closest("dialog")) {
        return;
      }

      if ((event.ctrlKey || event.metaKey) && event.key.toLowerCase() === "s") {
        event.preventDefault();
        void save();
      } else if (event.key === "Escape" && !asking) {
        event.preventDefault();

        if (changed) {
          setAsking("leave");
        } else {
          close();
        }
      }
    };

    window.addEventListener("keydown", keydown);

    return () => window.removeEventListener("keydown", keydown);
  }, [asking, changed, close, doc, save]);

  async function create(event: FormEvent) {
    event.preventDefault();
    setPending(true);
    setProblem(null);

    const answer = await post("create", { title: draft.title.trim(), slug: draft.slug, section: draft.section.trim() });

    if (answer.ok && answer.body?.id) {
      modal.current?.close();
      await loadList();
      await open(answer.body.id);
    } else {
      setProblem(refusalOf(answer, words, "Couldn't create it. Try again."));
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

    const answer = await post("delete", { id: doc.id });

    if (answer.ok) {
      close();
      await loadList();
    } else {
      setAsking(null);
      setProblem(refusalOf(answer, words, "Couldn't delete it. Try again."));
    }
  }

  const updatedOn = (date: string) => words.updated.replace("{date}", new Date(date).toLocaleDateString(language === "tr" ? "tr-TR" : "en-US", { dateStyle: "medium" }));
  const preview = useMemo(() => (doc && view !== "write" ? renderMarkdown(doc.body) : ""), [doc, view]);

  if (!docs) {
    return null;
  }

  return (
    <>
      <div className={styles.head}>
        <button
          className="button"
          type="button"
          onClick={() => {
            setDraft({ title: "", slug: "", section: "", typed: false });
            setProblem(null);
            modal.current?.showModal();
          }}
        >
          + {words.new}
        </button>
      </div>

      {docs.length === 0 && <p className={styles.empty}>{words.empty}</p>}

      <div className={styles.sections}>
        {grouped(docs, words.noSection).map((section) => (
          <section key={section.name} className={styles.section}>
            <h2>{section.name}</h2>

            <ul>
              {section.docs.map((item) => (
                <li key={item.id}>
                  <button className={styles.row} type="button" onClick={() => void open(item.id)}>
                    <span className={styles.rowMain}>
                      <b>{item.title}</b>
                      <small>/{item.slug}</small>
                    </span>
                    <span className={item.published ? styles.live : styles.draft}>{item.published ? words.published : words.draft}</span>
                    <small className={styles.when}>{updatedOn(item.updatedAt)}</small>
                  </button>

                  <span className={styles.moves}>
                    <button type="button" aria-label={words.up} title={words.up} onClick={() => void move(item.id, "up")}>
                      <ArrowIcon />
                    </button>
                    <button type="button" aria-label={words.down} title={words.down} onClick={() => void move(item.id, "down")}>
                      <ArrowIcon down />
                    </button>
                  </span>
                </li>
              ))}
            </ul>
          </section>
        ))}
      </div>

      {doc && (
        <div className={styles.screen} role="dialog" aria-modal="true" aria-label={doc.title}>
          <section className={styles.writer} aria-label={words.write}>
            <div className={styles.bar}>
              <button className={styles.back} type="button" onClick={() => (changed ? setAsking("leave") : close())}>
                <Arrow />
                {words.back}
              </button>

              <span className={styles.file}>
                <i className={doc.published ? styles.on : ""} aria-hidden="true" />
                {doc.slug || "untitled"}.md
                <small role="status">{problem ?? notice ?? (changed ? words.unsaved : "")}</small>
              </span>

              <span className={styles.views} role="group" aria-label={words.preview}>
                {(["write", "split", "preview"] as const).map((mode) => (
                  <button key={mode} type="button" aria-pressed={view === mode} onClick={() => setView(mode)}>
                    {mode === "write" ? words.write : mode === "split" ? words.split : words.preview}
                  </button>
                ))}
              </span>

              <button className={styles.save} type="button" disabled={pending || !changed} onClick={() => void save()}>
                {pending ? words.saving : words.save}
              </button>
              <button className={styles.publish} type="button" disabled={pending} onClick={() => void save({ published: !doc.published })}>
                {doc.published ? words.unpublish : words.publish}
              </button>
            </div>

            <div className={`${styles.panes} ${styles[view]}`}>
              {view !== "preview" && (
                <textarea className={styles.text} aria-label={words.write} value={doc.body} spellCheck={false} autoFocus data-lenis-prevent onChange={(event) => edit({ body: event.target.value })} />
              )}
              {view !== "write" && <article className={styles.preview} data-lenis-prevent dangerouslySetInnerHTML={{ __html: preview }} />}
            </div>
          </section>

          <aside className={styles.side} data-lenis-prevent>
            <section className={styles.card}>
              <h2>{words.page}</h2>

              <label className={styles.field}>
                <span>{words.title}</span>
                <input value={doc.title} maxLength={120} onChange={(event) => edit({ title: event.target.value })} />
              </label>
              <label className={styles.field}>
                <span>{words.slug}</span>
                <span className={styles.slug}>
                  <i>/</i>
                  <input value={doc.slug} maxLength={80} spellCheck={false} onChange={(event) => edit({ slug: event.target.value.toLowerCase() })} />
                </span>
              </label>
              <label className={styles.field}>
                <span>{words.section}</span>
                <input value={doc.section} maxLength={60} placeholder={words.noSection} list="doc-sections" onChange={(event) => edit({ section: event.target.value })} />
              </label>

              <SwitchRow label={doc.published ? words.published : words.draft} checked={doc.published} onChange={(published) => edit({ published })} />

              <p className={styles.hint}>{updatedOn(doc.updatedAt)}</p>

              {doc.published && (
                <a className={styles.link} href={`${docsUrl}/${doc.slug}`} target="_blank" rel="noreferrer">
                  {words.open}
                </a>
              )}
            </section>

            <section className={styles.card}>
              <button className={styles.danger} type="button" onClick={() => setAsking("delete")}>
                {words.delete}
              </button>
            </section>
          </aside>

          {asking === "delete" && <ConfirmDialog title={words.deleteTitle} subject={doc.title} text={words.deleteText} action={words.delete} cancel={words.cancel} onClose={() => setAsking(null)} onConfirm={() => void remove()} />}
          {asking === "leave" && <ConfirmDialog title={words.leaveTitle} subject={doc.title} text={words.leaveText} action={words.leave} cancel={words.stay} onClose={() => setAsking(null)} onConfirm={close} />}
        </div>
      )}

      <datalist id="doc-sections">
        {[...new Set(docs.map((item) => item.section).filter(Boolean))].map((section) => (
          <option key={section} value={section} />
        ))}
      </datalist>

      <dialog ref={modal} className={styles.modal} aria-label={words.new}>
        <form onSubmit={create}>
          <h3>{words.new}</h3>

          <label className={styles.field}>
            <span>{words.title}</span>
            <input
              required
              maxLength={120}
              value={draft.title}
              onChange={(event) => setDraft((current) => ({ ...current, title: event.target.value, slug: current.typed ? current.slug : slugOf(event.target.value) }))}
            />
          </label>
          <label className={styles.field}>
            <span>{words.slug}</span>
            <input required maxLength={80} spellCheck={false} value={draft.slug} onChange={(event) => setDraft((current) => ({ ...current, slug: event.target.value.toLowerCase(), typed: true }))} />
          </label>
          <label className={styles.field}>
            <span>{words.section}</span>
            <input maxLength={60} value={draft.section} list="doc-sections" placeholder={words.sectionHint} onChange={(event) => setDraft((current) => ({ ...current, section: event.target.value }))} />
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
    </>
  );
}
