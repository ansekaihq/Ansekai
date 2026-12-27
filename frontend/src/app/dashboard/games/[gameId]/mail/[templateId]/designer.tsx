"use client";

import { useEffect, useRef, useState } from "react";

import { Segmented } from "@/components/ui/segmented";
import { Select } from "@/components/ui/select";

import styles from "../../game.module.css";
import type { Account } from "../mail-accounts";
import { pictureOf } from "../picture";
import { framed, kindNames, partNames, starters, templateErrors, type Content, type Parameter, type ParameterKind, type Part, type PartType, type Template } from "../templates";
import { stageText } from "../words";
import own from "./designer.module.css";

type Shown = { subject: string; html: string };
type Keyed<Kind> = Kind & { key: number }; // Rows keep their input while others move around them

const typesOfParts = Object.keys(partNames) as PartType[];
const previewAfter = 350; // Milliseconds without typing

let lastKey = 0;
const keyed = <Kind,>(item: Kind): Keyed<Kind> => ({ ...item, key: ++lastKey });

type Draft = Omit<Content, "parts" | "parameters"> & { parts: Keyed<Part>[]; parameters: Keyed<Parameter>[] };

const draftOf = (content: Content): Draft => ({ ...content, parts: content.parts.map(keyed), parameters: content.parameters.map(keyed) });

function contentOf(draft: Draft): Content {
  const plain = <Kind,>({ key, ...item }: Keyed<Kind>) => (void key, item);

  return { ...draft, parts: draft.parts.map((part) => plain(part) as unknown as Part), parameters: draft.parameters.map((parameter) => plain(parameter) as unknown as Parameter) };
}

export function Designer({ gameId, templateId }: { gameId: string; templateId: string }) {
  const fresh = templateId === "new";
  const [saved, setSaved] = useState<Template | null>(null);
  const [name, setName] = useState(fresh ? starters[0].name : "");
  const [draft, setDraft] = useState<Draft | null>(() => (fresh ? draftOf(starters[0].content) : null));
  const [accounts, setAccounts] = useState<Account[]>([]);
  const [shown, setShown] = useState<Shown | null>(null);
  const [wrong, setWrong] = useState(""); // What the preview says about the draft
  const [error, setError] = useState("");
  const [note, setNote] = useState("");
  const [pending, setPending] = useState(false);
  const [phone, setPhone] = useState("desk");
  const field = useRef<HTMLInputElement | HTMLTextAreaElement | null>(null); // Where a parameter goes that is pressed

  useEffect(() => {
    let here = true;

    fetch(`/api/game/mail?id=${gameId}`)
      .then(async (response) => here && response.ok && setAccounts((await response.json()).accounts))
      .catch(() => undefined);

    if (!fresh) {
      fetch(`/api/game/mail/template?id=${gameId}&template=${templateId}`)
        .then(async (response) => {
          const found = response.ok ? ((await response.json()).template as Template) : undefined;

          if (here && found) {
            setSaved(found);
            setName(found.name);
            setDraft(draftOf(found.content));
          } else if (here) {
            setError("This template is gone, or the server of this game doesn't answer right now.");
          }
        })
        .catch(() => here && setError("This template didn't load. Try again."));
    }

    return () => {
      here = false;
    };
  }, [gameId, templateId, fresh]);

  // The preview is written by the server, with the same code that writes the mail
  useEffect(() => {
    if (!draft) {
      return;
    }

    const stop = new AbortController();
    const timer = setTimeout(async () => {
      try {
        const response = await fetch("/api/game/mail/preview", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ gameId, content: contentOf(draft) }),
          signal: stop.signal,
        });
        const answer = await response.json();

        setWrong(response.ok ? "" : (templateErrors[answer.error] ?? "The preview didn't load."));

        if (response.ok) {
          setShown({ subject: answer.subject, html: framed(answer.html) });
        }
      } catch {
        // The next letter asks again
      }
    }, previewAfter);

    return () => {
      clearTimeout(timer);
      stop.abort();
    };
  }, [draft, gameId]);

  if (!draft) {
    return error ? <p className={styles.error}>{error}</p> : <div className={own.loading} aria-hidden="true" />;
  }

  const set = (change: Partial<Draft>) => {
    setNote("");
    setDraft((current) => current && { ...current, ...change });
  };
  const setPart = (key: number, change: Partial<Part>) => set({ parts: draft.parts.map((part) => (part.key === key ? { ...part, ...change } : part)) });
  const setParameter = (key: number, change: Partial<Parameter>) => set({ parameters: draft.parameters.map((one) => (one.key === key ? { ...one, ...change } : one)) });

  function move(index: number, by: number) {
    if (!draft) {
      return;
    }

    const parts = [...draft.parts];
    const [part] = parts.splice(index, 1);

    parts.splice(index + by, 0, part);
    set({ parts });
  }

  // Put {name} where the cursor was last, through the input itself so that undo works
  function insert(parameter: string) {
    const input = field.current;

    if (!input?.isConnected) {
      setNote("Click into a text first, then on the parameter.");
      return;
    }

    input.focus();
    document.execCommand("insertText", false, `{${parameter}}`);
  }

  async function save(): Promise<string | null> {
    if (!draft) {
      return null;
    }

    setPending(true);
    setError("");
    setNote("");

    try {
      const response = await fetch("/api/game/mail/template/save", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, templateId: saved?.id ?? "", name, content: contentOf(draft) }),
      });
      const answer = await response.json();

      if (!response.ok) {
        setError(templateErrors[answer.error] ?? "Saving didn't work. Try again.");
        return null;
      }

      const now = answer.template as Template;

      setSaved(now);
      setNote("Saved. Mails that wait keep the version they were written with.");

      if (fresh && !saved) {
        // Only the address changes: a navigation would start the page over, in the middle of a test
        window.history.replaceState(null, "", `/dashboard/games/${gameId}/mail/${now.id}`);
      }

      return now.id;
    } catch {
      setError("Saving didn't work. Try again.");
      return null;
    } finally {
      setPending(false);
    }
  }

  async function test() {
    const account = accounts.find((one) => one.main) ?? accounts[0];
    const id = account && (await save());

    if (!id) {
      return;
    }

    setPending(true);
    setNote("Sending it to you...");

    try {
      const response = await fetch("/api/game/mail/test", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, accountId: account.id, templateId: id, language: draft?.language }),
      });
      const body = await response.json();

      if (!response.ok) {
        setNote("");
        setError(body.error === "too_many_requests" ? "Ten tests an hour are the most. Try again later." : body.error === "test_waits" ? "The last test is still on its way." : "The test didn't start.");
        return;
      }

      for (let look = 0; look < 180; look++) {
        await new Promise((resolve) => setTimeout(resolve, 700));

        const answer = await fetch(`/api/game/mail/test?id=${gameId}&test=${body.test}`);
        const state = answer.ok ? await answer.json() : { state: "waiting" };

        if (state.state !== "waiting") {
          setNote(state.state === "sent" ? "Your mail server took it. Look into your inbox." : "");
          setError(state.state === "sent" ? "" : stageText(state.stage, state.code));
          return;
        }
      }

      setNote("It is still on its way.");
    } catch {
      setNote("");
      setError("The test didn't start.");
    } finally {
      setPending(false);
    }
  }

  async function pick(key: number, file: File | undefined) {
    if (!file) {
      return;
    }

    setError("");

    try {
      const response = await fetch("/api/game/mail/image", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, data: await pictureOf(file) }),
      });
      const answer = await response.json();

      if (response.ok) {
        setPart(key, { image: answer.image });
      } else {
        setError(templateErrors[answer.error] ?? "The picture didn't load up. Try again.");
      }
    } catch {
      setError("This file is no picture a browser can read.");
    }
  }

  const remember = (event: { currentTarget: HTMLInputElement | HTMLTextAreaElement }) => {
    field.current = event.currentTarget;
  };
  const chips = draft.parameters.filter((parameter) => parameter.name);

  return (
    <div className={own.designer}>
      <div className={own.editor}>
        {fresh && !saved && (
          <div className={own.starters}>
            <span>Start with</span>
            {starters.map((starter) => (
              <button
                key={starter.id}
                type="button"
                onClick={() => {
                  setName(starter.name);
                  setDraft(draftOf(starter.content));
                }}
              >
                {starter.label}
              </button>
            ))}
          </div>
        )}

        <section className={styles.card}>
          <div className={own.fields}>
            <label>
              <span>Name</span>
              <input value={name} maxLength={40} spellCheck={false} placeholder="gift-code" onChange={(event) => setName(event.target.value.toLowerCase().replace(/[^a-z0-9-]/g, "-"))} />
              <small>Your code and Kumi send it by this name.</small>
            </label>
            <label>
              <span>Subject</span>
              <input value={draft.subject} maxLength={150} placeholder="A gift for {player}" onFocus={remember} onChange={(event) => set({ subject: event.target.value })} />
            </label>
          </div>

          <div className={own.chips} role="group" aria-label="Put a parameter into the text">
            {chips.map((parameter) => (
              <button key={parameter.key} type="button" onMouseDown={(event) => event.preventDefault()} onClick={() => insert(parameter.name)}>
                {`{${parameter.name}}`}
              </button>
            ))}
            <small>{chips.length > 0 ? "Press one to put it where you type." : "Parameters come from your code, add one below."}</small>
          </div>
        </section>

        <section className={styles.card}>
          <h2>Content</h2>

          <ol className={own.parts}>
            {draft.parts.map((part, index) => (
              <li key={part.key}>
                <div className={own.partHead}>
                  <b>{partNames[part.type]}</b>
                  <button type="button" aria-label="Move up" disabled={index === 0} onClick={() => move(index, -1)}>
                    <Icon path="M6 15l6-6 6 6" />
                  </button>
                  <button type="button" aria-label="Move down" disabled={index === draft.parts.length - 1} onClick={() => move(index, 1)}>
                    <Icon path="M6 9l6 6 6-6" />
                  </button>
                  <button type="button" aria-label={`Remove ${partNames[part.type]}`} onClick={() => set({ parts: draft.parts.filter((one) => one.key !== part.key) })}>
                    <Icon path="M6 6l12 12M18 6L6 18" />
                  </button>
                </div>

                {part.type === "text" && (
                  <textarea aria-label="Text" rows={4} maxLength={5000} value={part.text ?? ""} onFocus={remember} onChange={(event) => setPart(part.key, { text: event.target.value })} />
                )}
                {(part.type === "heading" || part.type === "button" || part.type === "code") && (
                  <input aria-label={partNames[part.type]} maxLength={part.type === "button" ? 60 : part.type === "code" ? 100 : 150} value={part.text ?? ""} onFocus={remember} onChange={(event) => setPart(part.key, { text: event.target.value })} />
                )}
                {part.type === "button" && (
                  <input aria-label="Where the button leads" type="url" spellCheck={false} maxLength={500} placeholder="https://yourgame.com/gifts" value={part.url ?? ""} onFocus={remember} onChange={(event) => setPart(part.key, { url: event.target.value })} />
                )}
                {part.type === "image" && (
                  <>
                    <label className={own.file}>
                      {part.image ? "Pick another picture" : "Pick a picture"}
                      <input type="file" accept="image/*" onChange={(event) => pick(part.key, event.target.files?.[0])} />
                    </label>
                    <input aria-label="What the picture shows" maxLength={150} placeholder="What it shows, for who can't see it" value={part.text ?? ""} onChange={(event) => setPart(part.key, { text: event.target.value })} />
                  </>
                )}
              </li>
            ))}
          </ol>

          <div className={own.addRow} role="group" aria-label="Add a part">
            <span>Add</span>
            {typesOfParts.map((type) => (
              <button key={type} type="button" disabled={draft.parts.length >= 30} onClick={() => set({ parts: [...draft.parts, keyed<Part>({ type, ...(type === "line" || type === "space" ? {} : { text: "" }) })] })}>
                {partNames[type]}
              </button>
            ))}
          </div>
        </section>

        <section className={styles.card}>
          <div className={styles.cardHead}>
            <h2>Parameters</h2>
            <button
              className={own.quiet}
              type="button"
              disabled={draft.parameters.length >= 20}
              onClick={() => set({ parameters: [...draft.parameters, keyed<Parameter>({ name: "", kind: "text", sample: "", most: 2000 })] })}
            >
              Add a parameter
            </button>
          </div>
          <p className={styles.hint}>Your code fills them in when it sends the mail. The sample is only for the preview.</p>

          <ul className={own.parameters}>
            {draft.parameters.map((parameter) => (
              <li key={parameter.key}>
                <input aria-label="Name of the parameter" maxLength={40} spellCheck={false} placeholder="code" value={parameter.name} onChange={(event) => setParameter(parameter.key, { name: event.target.value.toLowerCase().replace(/[^a-z0-9_]/g, "_") })} />
                <Select
                  label="Where it comes from"
                  value={parameter.kind}
                  options={(Object.keys(kindNames) as ParameterKind[]).map((kind) => ({ value: kind, label: kindNames[kind] }))}
                  onChange={(kind) => setParameter(parameter.key, { kind: kind as ParameterKind })}
                />
                <input aria-label="Sample" maxLength={parameter.most} placeholder="Sample" value={parameter.sample} onChange={(event) => setParameter(parameter.key, { sample: event.target.value })} />
                <button type="button" aria-label={`Remove ${parameter.name || "the parameter"}`} onClick={() => set({ parameters: draft.parameters.filter((one) => one.key !== parameter.key) })}>
                  <Icon path="M6 6l12 12M18 6L6 18" />
                </button>
              </li>
            ))}
          </ul>
        </section>

        <section className={styles.card}>
          <h2>Look</h2>
          <div className={own.look}>
            <label>
              <span>Buttons</span>
              <input type="color" value={draft.accent} onChange={(event) => set({ accent: event.target.value })} />
            </label>
            <label>
              <span>Background</span>
              <input type="color" value={draft.background} onChange={(event) => set({ background: event.target.value })} />
            </label>
            <div>
              <span>Language of the last lines</span>
              <Segmented
                label="Language of the last lines"
                value={draft.language}
                options={[
                  { id: "en", label: "English" },
                  { id: "tr", label: "Türkçe" },
                ]}
                onChange={(language) => set({ language: language as "en" | "tr" })}
              />
            </div>
          </div>
        </section>
      </div>

      <aside className={own.side}>
        <div className={own.bar}>
          <Segmented
            label="Size of the preview"
            value={phone}
            options={[
              { id: "desk", label: "Computer" },
              { id: "phone", label: "Phone" },
            ]}
            onChange={setPhone}
          />
          <span className={own.actions}>
            <button className={own.quiet} type="button" disabled={pending || accounts.length === 0} title={accounts.length === 0 ? "Connect an address first" : undefined} onClick={test}>
              Send it to me
            </button>
            <button className={own.save} type="button" disabled={pending} onClick={save}>
              {pending ? "One moment..." : "Save"}
            </button>
          </span>
        </div>

        <p className={error || wrong ? own.problem : own.note} aria-live="polite">
          {error || wrong || note || "This is the mail as a player gets it, with your samples."}
        </p>

        <div className={own.window} data-phone={phone === "phone"}>
          <p className={own.subject}>{shown?.subject || "No subject yet"}</p>
          <iframe title="Preview of the mail" sandbox="" referrerPolicy="no-referrer" srcDoc={shown?.html ?? ""} />
        </div>
      </aside>
    </div>
  );
}

function Icon({ path }: { path: string }) {
  return (
    <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2.2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      <path d={path} />
    </svg>
  );
}
