"use client";

import Image from "next/image";
import { useEffect, useId, useRef, useState, type FormEvent, type KeyboardEvent, type ReactNode } from "react";

import drawer from "@/components/notifications/notifications.module.css";
import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { Select } from "@/components/ui/select";
import { SwitchRow } from "@/components/ui/switch";
import { jamScenes, sceneOf, scenePicture } from "@/lib/jam-scenes";
import type { AdminJam, JamLimits } from "@/lib/jams";

import { localValue } from "./incidents";
import type { Ask, JamWords } from "./jam-tools";
import styles from "./jams.module.css";

type Field = "page" | "about" | "logo" | "name" | "slug" | "limits" | "loops" | "loopTicks" | "rooms" | "seats" | "end";
type Problem = { field: Field | null; text: string };

// Everything as it stands in its field, the end in the time of this browser
type Draft = { page: string; about: string; shown: boolean; scene: string; name: string; slug: string; loops: string; loopTicks: string; roomTicks: string; rooms: string; seats: string; end: string; open: boolean };

const most = { loops: 20, loopTicks: 60, rooms: 1000 };
const mostSeats = 10000;
const roomTicks = [1, 2, 4, 8, 16, 32, 64, 128];

// Which field an answer of the server is about, the rest stands beside the button
const fieldOf: Record<string, Field> = {
  invalid_page: "page",
  not_a_jam_page: "page",
  itch_unreachable: "page",
  invalid_name: "name",
  invalid_about: "about",
  invalid_logo: "logo",
  logo_too_large: "logo",
  invalid_slug: "slug",
  slug_taken: "slug",
  invalid_limits: "limits",
  invalid_seats: "seats",
  invalid_end: "end",
};

function draftOf(jam: AdminJam | null): Draft {
  const typed = (value: number) => (value > 0 ? String(value) : "");

  return {
    page: jam?.page ?? "",
    about: jam?.about ?? "",
    shown: jam?.shown ?? false,
    scene: jam?.scene ?? "",
    name: jam?.name ?? "",
    slug: jam?.slug ?? "",
    loops: typed(jam?.limits.loops ?? 0),
    loopTicks: typed(jam?.limits.loopTicks ?? 0),
    roomTicks: String(jam?.limits.roomTicks ?? 0),
    rooms: typed(jam?.limits.rooms ?? 0),
    seats: String(jam?.seats ?? 100),
    end: jam ? localValue(jam.endsAt) : "",
    open: jam?.open ?? true,
  };
}

// An empty field is 0, anything that is no whole number is NaN
function numberOf(typed: string) {
  const text = typed.trim();

  return text === "" ? 0 : /^\d{1,9}$/.test(text) ? Number(text) : NaN;
}

// A logo as small as the pages need it, in its own shape and with what is see-through in it
async function smallLogo(file: File): Promise<Blob> {
  const bitmap = await createImageBitmap(file);
  const scale = Math.min(1, 640 / bitmap.width, 320 / bitmap.height);
  const canvas = document.createElement("canvas");

  canvas.width = Math.max(1, Math.round(bitmap.width * scale));
  canvas.height = Math.max(1, Math.round(bitmap.height * scale));
  canvas.getContext("2d")?.drawImage(bitmap, 0, 0, canvas.width, canvas.height);
  bitmap.close();

  return new Promise((resolve, reject) => canvas.toBlob((blob) => (blob ? resolve(blob) : reject(new Error("no picture"))), "image/webp", 0.92));
}

// "Spring Jam 2027" is spring-jam-2027 in the link
function slugOf(name: string) {
  return name
    .replace(/ı/g, "i")
    .normalize("NFD")
    .replace(/[\u0300-\u036f]/g, "")
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, "-")
    .replace(/^-/, "")
    .slice(0, 40)
    .replace(/-$/, "");
}

type RowProps = {
  field: Field;
  label: string;
  hint: string;
  problem: Problem | null;
  children: (input: { id: string; "data-field": Field; "aria-invalid": boolean; "aria-describedby": string }) => ReactNode;
};

// A field with its name above it and a line below it, that line says what is wrong when something is
function Row({ field, label, hint, problem, children }: RowProps) {
  const id = useId();
  const wrong = problem?.field === field;

  return (
    <div className={styles.field}>
      <label htmlFor={id}>{label}</label>
      {children({ id, "data-field": field, "aria-invalid": wrong, "aria-describedby": `${id}-hint` })}
      <small key={wrong ? "problem" : "hint"} className={wrong ? styles.problem : styles.hint} id={`${id}-hint`} role={wrong ? "alert" : undefined}>
        {wrong ? problem.text : hint}
      </small>
    </div>
  );
}

// The drawer that adds a jam or changes one. A jam on itch.io needs only its link, one from elsewhere is typed
export function JamEditor({ jam, free, ask, words, onKept, onSaved, onClose }: { jam: AdminJam | null; free: JamLimits; ask: Ask; words: JamWords; onKept: (jam: AdminJam) => void; onSaved: (jam: AdminJam) => void; onClose: () => void }) {
  const [first] = useState(() => draftOf(jam));
  const [draft, setDraft] = useState(first);
  const [ownSlug, setOwnSlug] = useState(jam !== null); // The address follows the name until somebody writes it
  const [busy, setBusy] = useState<"look" | "save" | null>(null);
  const [found, setFound] = useState(false);
  const [problem, setProblem] = useState<Problem | null>(null);
  const [leaving, setLeaving] = useState(false);
  const [closing, setClosing] = useState(false);
  const [made, setMade] = useState(jam); // A jam that was saved without its logo is there already, the next try changes that one
  const [logo, setLogo] = useState<{ blob: Blob; url: string } | null>(null); // Picked or taken away here and not saved yet, no url is no logo
  const picker = useRef<HTMLInputElement>(null);
  const box = useRef<HTMLElement>(null);
  const titleId = useId();
  const changed = logo !== null || JSON.stringify(draft) !== JSON.stringify(first);
  const logoUrl = logo ? logo.url : (jam?.logo ?? "");
  const zone = Intl.DateTimeFormat().resolvedOptions().timeZone;

  // The page under it stays where it is, and the button that opened the drawer has the focus again after it
  useEffect(() => {
    const before = document.activeElement;
    const overflow = document.body.style.overflow;

    document.body.style.overflow = "hidden";
    box.current?.querySelector<HTMLElement>('[data-field="page"]')?.focus({ preventScroll: true });

    return () => {
      document.body.style.overflow = overflow;

      if (before instanceof HTMLElement) {
        before.focus({ preventScroll: true });
      }
    };
  }, []);

  // The address of a picked logo holds its bytes until it is given back
  useEffect(() => {
    const url = logo?.url;

    return () => {
      if (url) {
        URL.revokeObjectURL(url);
      }
    };
  }, [logo]);

  // What is wrong gets the focus, so nobody looks for it
  useEffect(() => {
    if (problem) {
      box.current?.querySelector<HTMLElement>(`[data-field="${problem.field ?? "save"}"]`)?.focus();
    }
  }, [problem]);

  function change(part: Partial<Draft>) {
    setDraft((known) => ({ ...known, ...part }));
    setProblem(null);
    setFound(false);
  }

  async function pickLogo(file: File | undefined) {
    if (!file) {
      return;
    }

    try {
      const blob = await smallLogo(file);

      setLogo({ blob, url: URL.createObjectURL(blob) });
      setProblem(null);
    } catch {
      setProblem({ field: "logo", text: words.errors.invalid_logo });
    }
  }

  // The drawer slides out before it goes, as it came in
  function hide(after: () => void) {
    setClosing(true);
    window.setTimeout(after, 200);
  }

  function leave() {
    if (busy === "save" || closing) {
      return;
    }

    if (changed) {
      setLeaving(true);
    } else {
      hide(onClose);
    }
  }

  // Tab goes round inside the drawer, the page behind it is out of reach
  function keys(event: KeyboardEvent) {
    if (event.key === "Escape") {
      event.preventDefault(); // Else the same key closes the question it opens
      leave();
      return;
    }

    if (event.key !== "Tab" || !box.current) {
      return;
    }

    const stops = [...box.current.querySelectorAll<HTMLElement>("input, textarea, button:not(:disabled)")];
    const [start, end] = event.shiftKey ? [stops[0], stops.at(-1)] : [stops.at(-1), stops[0]];

    if (document.activeElement === start || (event.shiftKey && document.activeElement === box.current)) {
      event.preventDefault();
      end?.focus();
    }
  }

  async function look() {
    if (busy) {
      return;
    }

    setBusy("look");
    setProblem(null);
    setFound(false);

    const answer = await ask<{ name: string; slug: string; endsAt: string }>("/look", { page: draft.page.trim() });

    setBusy(null);

    if (!answer.ok) {
      setProblem({ field: "page", text: answer.text });

      // itch.io keeps this server off its page. The address of the jam says most of its name, the rest is typed
      if (answer.code === "itch_blocked") {
        const parts = /itch\.io\/jam\/([\w-]+)/i.exec(draft.page)?.[1].split("-") ?? [];
        const name = parts.map((word) => word.charAt(0).toUpperCase() + word.slice(1)).join(" ");

        setDraft((known) => ({ ...known, name: known.name || name, slug: jam || ownSlug ? known.slug : slugOf(known.name || name) }));
      }

      return;
    }

    const { name, slug, endsAt } = answer.body;

    // The address of a jam that exists stays, its link is out already
    setDraft((known) => ({ ...known, name, slug: jam ? known.slug : slug, end: endsAt ? localValue(endsAt) : "" }));
    setOwnSlug(true);
    setFound(true);
    box.current?.querySelector<HTMLElement>('[data-field="name"]')?.focus();
  }

  async function save(event: FormEvent<HTMLFormElement>) {
    event.preventDefault();

    if (busy) {
      return;
    }

    const limits = { loops: numberOf(draft.loops), loopTicks: numberOf(draft.loopTicks), roomTicks: Number(draft.roomTicks), rooms: numberOf(draft.rooms) };
    const seats = numberOf(draft.seats);
    const end = new Date(draft.end);

    // The server has one word for all limits, here each has its own
    const wrong = (["loops", "loopTicks", "rooms"] as const).find((limit) => !(limits[limit] <= most[limit]));

    if (wrong) {
      setProblem({ field: wrong, text: words.range.replace("{to}", String(most[wrong])) });
      return;
    }

    if (!(seats >= 1 && seats <= mostSeats)) {
      setProblem({ field: "seats", text: words.errors.invalid_seats });
      return;
    }

    if (Number.isNaN(end.getTime())) {
      setProblem({ field: "end", text: words.errors.invalid_end });
      return;
    }

    setBusy("save");
    setProblem(null);

    const answer = await ask<{ jam: AdminJam }>("/save", {
      ...(made ? { id: made.id } : {}),
      slug: draft.slug.trim(),
      name: draft.name.trim(),
      page: draft.page.trim(),
      about: draft.about.replace(/\s+/g, " ").trim(),
      shown: draft.shown,
      scene: draft.scene,
      limits,
      seats,
      endsAt: end.toISOString(),
      open: draft.open,
    });

    if (answer.ok) {
      // The logo goes after its jam, a new jam has no place for it before. The list has the jam by then, also when the logo doesn't arrive
      onKept(answer.body.jam);
      const withLogo = logo ? await ask<{ jam: AdminJam }>(`/logo?id=${answer.body.jam.id}`, logo.blob) : answer;

      if (withLogo.ok) {
        hide(() => onSaved(withLogo.body.jam));
        return;
      }

      setMade(answer.body.jam);
      setBusy(null);
      setProblem({ field: "logo", text: withLogo.text });
      return;
    }

    setBusy(null);
    setProblem(answer.text ? { field: fieldOf[answer.code] ?? null, text: answer.text } : null);
  }

  // A limit that isn't above Solo changes nothing for most people, the line under it says so
  function soloLine(limit: keyof JamLimits) {
    const given = numberOf(draft[limit]);

    return (given > 0 && given <= free[limit] ? words.soloMore : words.solo).replace("{count}", String(free[limit]));
  }

  const limitField = (limit: keyof typeof most, label: string) => (
    <Row field={limit} label={label} hint={soloLine(limit)} problem={problem}>
      {(input) => (
        <input {...input} className={styles.input} type="text" inputMode="numeric" autoComplete="off" maxLength={9} placeholder={words.likePlan} value={draft[limit]} onChange={(event) => change({ [limit]: event.target.value })} />
      )}
    </Row>
  );

  return (
    <div className={drawer.layer} data-closing={closing}>
      <div className={drawer.scrim} onClick={leave} aria-hidden="true" />

      <aside ref={box} className={drawer.drawer} role="dialog" aria-modal="true" aria-labelledby={titleId} tabIndex={-1} onKeyDown={keys}>
        <header className={drawer.head}>
          <h2 id={titleId}>{jam ? words.editTitle : words.add}</h2>
          <button type="button" className={drawer.close} onClick={leave} aria-label={words.close}>
            <svg width="14" height="14" viewBox="0 0 24 24" stroke="currentColor" strokeWidth="2.6" strokeLinecap="round" aria-hidden="true">
              <path d="M6 6l12 12M18 6 6 18" />
            </svg>
          </button>
        </header>

        <form className={styles.form} onSubmit={(event) => void save(event)} noValidate>
          <div className={styles.fields}>
            <Row field="page" label={words.page} hint={words.pageHint} problem={problem}>
              {(input) => (
                <span className={styles.together}>
                  <input
                    {...input}
                    className={styles.input}
                    type="url"
                    autoComplete="off"
                    spellCheck={false}
                    maxLength={300}
                    placeholder="https://itch.io/jam/"
                    readOnly={busy === "look"}
                    value={draft.page}
                    onChange={(event) => change({ page: event.target.value })}
                    onKeyDown={(event) => {
                      // Enter here looks the page up, there is nothing to save yet
                      if (event.key === "Enter" && draft.page.trim()) {
                        event.preventDefault();
                        void look();
                      }
                    }}
                  />
                  <button className={styles.plain} type="button" disabled={busy !== null || !draft.page.trim()} onClick={() => void look()}>
                    {busy === "look" ? words.looking : words.look}
                  </button>
                </span>
              )}
            </Row>

            <p className={styles.found} role="status">
              {found && (jam ? words.foundAgain : words.found)}
            </p>

            <Row field="name" label={words.name} hint="" problem={problem}>
              {(input) => (
                <input
                  {...input}
                  className={styles.input}
                  type="text"
                  autoComplete="off"
                  maxLength={80}
                  readOnly={busy === "look"}
                  value={draft.name}
                  onChange={(event) => change({ name: event.target.value, ...(ownSlug ? {} : { slug: slugOf(event.target.value) }) })}
                />
              )}
            </Row>

            <Row field="slug" label={words.slug} hint={jam && draft.slug.trim() !== jam.slug ? words.slugMoved : words.slugHint} problem={problem}>
              {(input) => (
                <span className={styles.address}>
                  <span aria-hidden="true">/jam/</span>
                  <input
                    {...input}
                    type="text"
                    autoComplete="off"
                    autoCapitalize="none"
                    spellCheck={false}
                    maxLength={40}
                    value={draft.slug}
                    onChange={(event) => {
                      setOwnSlug(event.target.value !== "");
                      change({ slug: event.target.value });
                    }}
                  />
                </span>
              )}
            </Row>

            <Row field="about" label={words.about} hint={words.aboutHint} problem={problem}>
              {(input) => <textarea {...input} className={`${styles.input} ${styles.about}`} rows={3} maxLength={300} value={draft.about} onChange={(event) => change({ about: event.target.value })} />}
            </Row>

            <div className={styles.field} data-field="logo" tabIndex={-1}>
              <span>{words.logo}</span>
              <div className={styles.logoRow}>
                {/* eslint-disable-next-line @next/next/no-img-element -- From this browser or small already */}
                <span className={styles.logoBox}>{logoUrl ? <img src={logoUrl} alt={words.logo} /> : <span>{words.noLogo}</span>}</span>
                <input
                  ref={picker}
                  type="file"
                  accept="image/png,image/jpeg,image/webp"
                  hidden
                  onChange={(event) => {
                    void pickLogo(event.target.files?.[0]);
                    event.target.value = "";
                  }}
                />
                <button className={styles.plain} type="button" onClick={() => picker.current?.click()}>
                  {logoUrl ? words.otherLogo : words.pickLogo}
                </button>
                {logoUrl && (
                  <button className={styles.plain} type="button" onClick={() => setLogo({ blob: new Blob([], { type: "image/webp" }), url: "" })}>
                    {words.noMoreLogo}
                  </button>
                )}
              </div>
              <small className={problem?.field === "logo" ? styles.problem : styles.hint} role={problem?.field === "logo" ? "alert" : undefined}>
                {problem?.field === "logo" ? problem.text : words.logoHint}
              </small>
            </div>

            <fieldset className={styles.scenes}>
              <legend>{words.scene}</legend>
              <p className={styles.hint}>{words.sceneHint}</p>
              <div>
                {jamScenes.map((scene) => (
                  <label key={scene.id} title={scene.alt}>
                    <input type="radio" name="scene" value={scene.id} aria-label={scene.alt} checked={(draft.scene || sceneOf({ scene: "", slug: draft.slug }).id) === scene.id} onChange={() => change({ scene: scene.id })} />
                    <Image src={scenePicture(scene, "-small")} alt="" width={240} height={135} sizes="8rem" />
                  </label>
                ))}
              </div>
            </fieldset>

            <fieldset className={styles.limits} data-field="limits" tabIndex={-1} aria-describedby={`${titleId}-limits`}>
              <legend>{words.limits}</legend>
              <p className={styles.hint} id={`${titleId}-limits`}>
                {words.limitsText}
              </p>

              {problem?.field === "limits" && (
                <p className={styles.problem} role="alert">
                  {problem.text}
                </p>
              )}

              <div className={styles.pairs}>
                {limitField("loops", words.loops)}
                {limitField("loopTicks", words.loopTicks)}
                {limitField("rooms", words.rooms)}

                <div className={styles.field}>
                  <span aria-hidden="true">{words.roomTicks}</span>
                  <Select
                    className={styles.select}
                    label={words.roomTicks}
                    value={draft.roomTicks}
                    options={[{ value: "0", label: words.likePlan }, ...roomTicks.map((ticks) => ({ value: String(ticks), label: words.ticks[ticks === 1 ? 0 : 1].replace("{count}", String(ticks)) }))]}
                    onChange={(ticks) => change({ roomTicks: ticks })}
                  />
                  <small className={styles.hint}>{soloLine("roomTicks")}</small>
                </div>
              </div>
            </fieldset>

            <Row field="seats" label={words.seats} hint={words.seatsHint} problem={problem}>
              {(input) => <input {...input} className={styles.input} type="text" inputMode="numeric" autoComplete="off" maxLength={9} value={draft.seats} onChange={(event) => change({ seats: event.target.value })} />}
            </Row>

            <Row field="end" label={words.ends} hint={words.endsHint.replace("{zone}", zone.replace(/_/g, " "))} problem={problem}>
              {(input) => <input {...input} className={styles.input} type="datetime-local" max="9999-12-31T23:59" value={draft.end} onChange={(event) => change({ end: event.target.value })} />}
            </Row>

            <SwitchRow label={words.open} text={words.openText} checked={draft.open} onChange={(open) => change({ open })} />
            <SwitchRow label={words.shown} text={words.shownText} checked={draft.shown} onChange={(shown) => change({ shown })} />
          </div>

          <footer className={styles.foot}>
            {problem?.field === null && (
              <p className={styles.problem} role="alert">
                {problem.text}
              </p>
            )}
            <button className={styles.dark} data-field="save" type="submit" disabled={busy !== null}>
              {busy === "save" ? words.saving : jam ? words.save : words.add}
            </button>
            <button className={styles.plain} type="button" disabled={busy === "save"} onClick={leave}>
              {words.cancel}
            </button>
          </footer>
        </form>
      </aside>

      {leaving && (
        <ConfirmDialog
          title={words.leaveTitle}
          text={words.leaveText}
          action={words.leave}
          cancel={words.stay}
          onConfirm={() => {
            setLeaving(false);
            hide(onClose);
          }}
          onClose={() => setLeaving(false)}
        />
      )}
    </div>
  );
}
