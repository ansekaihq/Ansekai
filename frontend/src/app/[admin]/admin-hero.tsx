"use client";

import { useEffect, useId, useRef, useState, type CSSProperties } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { Segmented } from "@/components/ui/segmented";
import { savedScenes, sceneToShow, type HeroOrder, type SavedHero, type SavedScene, type Scene } from "@/lib/hero";
import type { Dictionary, Language } from "@/lib/i18n";
import type { LandingContent } from "@/lib/landing";

import styles from "./admin-hero.module.css";
import admin from "./admin.module.css";
import { readVideo, sendFile, type ReadVideo } from "./video-file";

type Words = Dictionary["admin"];
type Draft = { wide: ReadVideo | null; tall: ReadVideo | null; words: "light" | "dark"; focus: number; alt: Record<Language, string> };

const emptyDraft: Draft = { wide: null, tall: null, words: "light", focus: 50, alt: { en: "", tr: "" } };
const mostScenes = 20;

// The headline over the scene like a visitor sees it, on a computer and on a phone
function Preview({ scene, words, content }: { scene: Scene; words: Words; content: LandingContent["hero"] }) {
  const colors = { "--sky": scene.colors.sky, "--shade": scene.colors.shade, "--title": scene.colors.title, "--text": scene.colors.text, "--focus": `${scene.focus}%` } as CSSProperties;

  return (
    <div className={styles.previews} style={colors}>
      {(["wide", "phone"] as const).map((size) => (
        <figure key={size} className={size === "phone" ? styles.phone : styles.wide}>
          <div>
            {/* eslint-disable-next-line @next/next/no-img-element -- a file of the admin, or one that is still in this browser */}
            <img src={size === "phone" ? (scene.tall ?? scene.wide).still : scene.wide.still} alt="" />
            <p>
              <b>{content.title}</b>
              <span>{content.text}</span>
            </p>
          </div>
          <figcaption>{words.hero[size]}</figcaption>
        </figure>
      ))}
    </div>
  );
}

// What can be set for a scene that isn't one of the site's own
function Settings({ scene, words, tall, onChange }: { scene: Pick<Draft, "words" | "focus" | "alt">; words: Words; tall: boolean; onChange: (change: Partial<Pick<Draft, "words" | "focus" | "alt">>) => void }) {
  const note = useId();

  return (
    <div className={styles.settings}>
      {(["en", "tr"] as const).map((language) => (
        <label key={language} className={admin.field}>
          <span>{language === "en" ? words.hero.altEn : words.hero.altTr}</span>
          <input value={scene.alt[language]} maxLength={300} aria-describedby={note} onChange={(event) => onChange({ alt: { ...scene.alt, [language]: event.target.value } })} />
        </label>
      ))}
      <p id={note} className={styles.hint}>
        {words.hero.altText}
      </p>

      <div className={styles.line}>
        <span>{words.hero.words}</span>
        <Segmented
          label={words.hero.words}
          value={scene.words}
          options={[
            { id: "light", label: words.hero.light },
            { id: "dark", label: words.hero.dark },
          ]}
          onChange={(value) => onChange({ words: value })}
        />
      </div>

      {/* An upright video of its own needs no part of the wide one */}
      {!tall && (
        <label className={styles.line}>
          <span>{words.hero.focus}</span>
          <input type="range" min={0} max={100} value={scene.focus} onChange={(event) => onChange({ focus: Number(event.target.value) })} />
        </label>
      )}
    </div>
  );
}

function PickVideo({ label, video, tall, words, onPick, onProblem }: { label: string; video: ReadVideo | null; tall: boolean; words: Words; onPick: (video: ReadVideo) => void; onProblem: (word: string | null) => void }) {
  const input = useRef<HTMLInputElement>(null);
  const [reading, setReading] = useState(false);

  async function read(file: File | undefined) {
    if (!file) {
      return;
    }

    setReading(true);
    onProblem(null);

    try {
      onPick(await readVideo(file, tall));
    } catch (error) {
      onProblem(error instanceof Error ? error.message : "unreadable");
    }

    setReading(false);
  }

  return (
    <div className={styles.pick}>
      <input ref={input} type="file" accept="video/mp4,video/webm" hidden onChange={(event) => { void read(event.target.files?.[0]); event.target.value = ""; }} />
      <button className={admin.add} type="button" disabled={reading} onClick={() => input.current?.click()}>
        {reading ? words.hero.reading : video ? words.hero.change : label}
      </button>
      {video && (
        <small>
          {video.file.name}, {video.width}x{video.height}, {(video.file.size / 1024 / 1024).toFixed(1)} MB
        </small>
      )}
    </div>
  );
}

/** The scenes behind the headline of the landing: which ones are shown, in which order, and new ones. */
export function AdminHero({ adminPath, words, language, content }: { adminPath: string; words: Words; language: Language; content: LandingContent["hero"] }) {
  const [order, setOrder] = useState<HeroOrder>("turn");
  const [scenes, setScenes] = useState<SavedScene[] | null>(null);
  const [open, setOpen] = useState<string | null>(null);
  const [draft, setDraft] = useState<Draft | null>(null);
  const [sent, setSent] = useState<number | null>(null); // Of the files on their way, in percent
  const [changed, setChanged] = useState(false);
  const [saving, setSaving] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const [saved, setSaved] = useState(false);
  const [removing, setRemoving] = useState<SavedScene | null>(null);
  const [fresh, setFresh] = useState<Record<string, Pick<Scene, "wide" | "tall">>>({}); // Pictures the server gives nobody before the list is saved
  const text = words.hero;

  useEffect(() => {
    let gone = false;

    fetch("/api/admin/hero", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" })
      .then(async (response) => (response.ok ? ((await response.json()) as { hero: SavedHero }) : Promise.reject(new Error())))
      .then(({ hero }) => {
        if (!gone) {
          setOrder(hero.order === "random" ? "random" : "turn");
          setScenes(savedScenes(hero));
        }
      })
      .catch(() => !gone && setProblem("not_loaded"));

    return () => {
      gone = true;
    };
  }, [adminPath]);

  function change(next: SavedScene[]) {
    setScenes(next);
    setChanged(true);
    setSaved(false);
    setProblem(null);
  }

  function patch(id: string, part: Partial<SavedScene>) {
    change((scenes ?? []).map((scene) => (scene.id === id ? { ...scene, ...part } : scene)));
  }

  function move(index: number, by: number) {
    const next = [...(scenes ?? [])];

    next.splice(index + by, 0, ...next.splice(index, 1));
    change(next);
  }

  // The files go first, the scene is on the site once the list is saved
  async function insert() {
    if (!draft?.wide || !scenes) {
      return;
    }

    if (!draft.alt.en.trim() && !draft.alt.tr.trim()) {
      setProblem("alt_missing");
      return;
    }

    const files: { body: Blob; kind: "video" | "picture" }[] = [
      { body: draft.wide.still, kind: "picture" },
      { body: draft.wide.file, kind: "video" },
      ...(draft.tall ? [{ body: draft.tall.still, kind: "picture" as const }, { body: draft.tall.file, kind: "video" as const }] : []),
    ];
    const total = files.reduce((sum, { body }) => sum + body.size, 0);
    const ids: string[] = [];
    let before = 0;

    setProblem(null);
    setSent(0);

    try {
      for (const { body, kind } of files) {
        ids.push(await sendFile(body, kind, adminPath, (now) => setSent(Math.min(99, Math.round(((before + now) / total) * 100)))));
        before += body.size;
      }

      const scene: SavedScene = {
        id: ids[0], // Its picture has a name nobody else has
        shown: true,
        words: draft.words,
        sky: draft.wide.sky,
        focus: draft.focus,
        alt: { en: draft.alt.en.trim(), tr: draft.alt.tr.trim() },
        wideStill: ids[0],
        wide: ids[1],
        ...(draft.tall ? { tallStill: ids[2], tall: ids[3] } : {}),
      };

      setFresh({ ...fresh, [scene.id]: { wide: { still: draft.wide.preview, videos: [] }, tall: draft.tall ? { still: draft.tall.preview, videos: [] } : null } });
      change([...scenes, scene]);
      setDraft(null);
    } catch (error) {
      setProblem(error instanceof Error ? error.message : "failed");
    }

    setSent(null);
  }

  async function save() {
    setSaving(true);
    setProblem(null);

    try {
      const response = await fetch("/api/admin/hero", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ order, scenes }),
      });
      const body = (await response.json().catch(() => null)) as { hero?: SavedHero; error?: string } | null;

      if (response.ok && body?.hero) {
        setScenes(savedScenes(body.hero));
        setChanged(false);
        setSaved(true);
      } else {
        setProblem(body?.error ?? "failed");
      }
    } catch {
      setProblem("failed");
    }

    setSaving(false);
  }

  const draftScene: Scene | null = draft?.wide
    ? {
        ...(sceneToShow({ id: blankId, shown: true, wide: blankId, wideStill: blankId, sky: draft.wide.sky, words: draft.words, focus: draft.focus }, language) as Scene),
        wide: { still: draft.wide.preview, videos: [] },
        tall: draft.tall ? { still: draft.tall.preview, videos: [] } : null,
      }
    : null;
  const count = scenes?.filter((scene) => scene.shown).length ?? 0;

  return (
    <section className={`${admin.card} ${styles.card}`}>
      <div className={styles.head}>
        <div>
          <h2>{text.title}</h2>
          <p>{text.text}</p>
        </div>
        <button className="button" type="button" disabled={!changed || saving || scenes === null} onClick={() => void save()}>
          {saving ? words.saving : words.save}
        </button>
      </div>

      <p className={styles.status} role="status">
        {problem ? (text.errors[problem] ?? words.failed) : saved && !changed ? words.saved : changed ? text.unsaved : ""}
      </p>

      {scenes && (
        <>
          <div className={styles.line}>
            <span>{text.order}</span>
            <Segmented
              label={text.order}
              value={order}
              options={[
                { id: "turn", label: text.turn },
                { id: "random", label: text.random },
              ]}
              onChange={(value) => {
                setOrder(value);
                setChanged(true);
                setSaved(false);
              }}
            />
          </div>

          <ol className={styles.scenes}>
            {scenes.map((scene, index) => {
              const known = sceneToShow(scene, language);
              const view = known && { ...known, ...fresh[scene.id] };
              const own = scene.wide === undefined;
              const name = own ? (text.names[scene.id] ?? scene.id) : (view?.alt ?? "");

              return (
                <li key={scene.id} data-off={!scene.shown}>
                  <div className={styles.row}>
                    {/* eslint-disable-next-line @next/next/no-img-element -- a small look at a picture that is there in one size */}
                    {view && <img src={view.wide.still} alt="" loading="lazy" />}
                    <div className={styles.name}>
                      <b>{name}</b>
                      <small>{own ? text.own : text.added}</small>
                    </div>

                    <div className={styles.moves}>
                      <button type="button" aria-label={`${text.up}: ${name}`} title={text.up} disabled={index === 0} onClick={() => move(index, -1)}>
                        <Chevron />
                      </button>
                      <button type="button" aria-label={`${text.down}: ${name}`} title={text.down} disabled={index === scenes.length - 1} onClick={() => move(index, 1)}>
                        <Chevron down />
                      </button>
                    </div>

                    <button className={admin.add} type="button" aria-expanded={open === scene.id} onClick={() => setOpen(open === scene.id ? null : scene.id)}>
                      {open === scene.id ? text.done : text.edit}
                    </button>

                    <button
                      className={admin.toggle}
                      type="button"
                      role="switch"
                      aria-checked={scene.shown}
                      aria-label={`${name}: ${text.shown}`}
                      title={scene.shown && count === 1 ? text.last : text.shown}
                      onClick={() => (scene.shown && count === 1 ? setProblem("nothing_shown") : patch(scene.id, { shown: !scene.shown }))}
                    >
                      <i />
                    </button>
                  </div>

                  {open === scene.id && view && (
                    <div className={styles.open}>
                      <Preview scene={view} words={words} content={content} />
                      {!own && (
                        <>
                          <Settings
                            scene={{ words: scene.words ?? "light", focus: scene.focus ?? 50, alt: { en: scene.alt?.en ?? "", tr: scene.alt?.tr ?? "" } }}
                            words={words}
                            tall={view.tall !== null}
                            onChange={(part) => patch(scene.id, part)}
                          />
                          <button className={styles.delete} type="button" onClick={() => (scene.shown && count === 1 ? setProblem("nothing_shown") : setRemoving(scene))}>
                            {text.remove}
                          </button>
                        </>
                      )}
                    </div>
                  )}
                </li>
              );
            })}
          </ol>

          {draft === null ? (
            <button className={admin.add} type="button" disabled={scenes.length >= mostScenes} onClick={() => { setProblem(null); setDraft(emptyDraft); }}>
              + {text.add}
            </button>
          ) : (
            <div className={styles.draft}>
              <h3>{text.add}</h3>
              <p className={styles.hint}>{text.addText}</p>

              <PickVideo label={text.pick} video={draft.wide} tall={false} words={words} onProblem={setProblem} onPick={(wide) => setDraft((now) => now && { ...now, wide, words: wide.words })} />

              {draft.wide && draftScene && (
                <>
                  <PickVideo label={text.pickTall} video={draft.tall} tall words={words} onProblem={setProblem} onPick={(tall) => setDraft((now) => now && { ...now, tall })} />
                  <Preview scene={draftScene} words={words} content={content} />
                  <Settings scene={draft} words={words} tall={draft.tall !== null} onChange={(part) => setDraft((now) => now && { ...now, ...part })} />
                </>
              )}

              <div className={styles.actions}>
                <button className="button" type="button" disabled={!draft.wide || sent !== null} onClick={() => void insert()}>
                  {sent !== null ? text.sending.replace("{percent}", String(sent)) : text.insert}
                </button>
                <button className={admin.add} type="button" disabled={sent !== null} onClick={() => { setDraft(null); setProblem(null); }}>
                  {text.cancel}
                </button>
              </div>
            </div>
          )}
        </>
      )}

      {removing && (
        <ConfirmDialog
          title={text.remove}
          subject={sceneToShow(removing, language)?.alt}
          text={text.removeText}
          action={text.remove}
          cancel={text.cancel}
          onClose={() => setRemoving(null)}
          onConfirm={() => {
            change((scenes ?? []).filter((scene) => scene.id !== removing.id));
            setRemoving(null);
          }}
        />
      )}
    </section>
  );
}

// Stands for files that are still in this browser
const blankId = "00000000-0000-0000-0000-000000000000";

function Chevron({ down = false }: { down?: boolean }) {
  return (
    <svg viewBox="0 0 24 24" width="18" height="18" aria-hidden="true" style={down ? { transform: "rotate(180deg)" } : undefined}>
      <path d="M6 15l6-6 6 6" fill="none" stroke="currentColor" strokeWidth="2.4" strokeLinecap="round" strokeLinejoin="round" />
    </svg>
  );
}
