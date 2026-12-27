"use client";

import { useEffect, useState } from "react";

import styles from "../game.module.css";
import own from "./mail.module.css";
import { pictureOf } from "./picture";
import { framed, templateErrors, type Look } from "./templates";

const previewAfter = 300; // Milliseconds

// The mails with codes have the words of this server, a player has to be able to trust them. The game gives its color and its logo
export function MailLook({ gameId, start }: { gameId: string; start: Look }) {
  const [saved, setSaved] = useState(start);
  const [look, setLook] = useState(start);
  const [html, setHtml] = useState("");
  const [pending, setPending] = useState(false);
  const [error, setError] = useState("");
  const changed = look.accent !== saved.accent || look.logo !== saved.logo;

  useEffect(() => {
    const stop = new AbortController();
    const timer = setTimeout(async () => {
      try {
        const response = await fetch("/api/game/mail/preview", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ gameId, look: { accent: look.accent, logo: look.logo ?? "" } }),
          signal: stop.signal,
        });

        if (response.ok) {
          setHtml(framed((await response.json()).html));
        }
      } catch {
        // The next change asks again
      }
    }, previewAfter);

    return () => {
      clearTimeout(timer);
      stop.abort();
    };
  }, [gameId, look]);

  async function send(route: "look" | "image", body: object): Promise<{ image?: string } | null> {
    setError("");

    const response = await fetch(`/api/game/mail/${route}`, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ gameId, ...body }) });
    const answer = await response.json();

    if (!response.ok) {
      setError(templateErrors[answer.error] ?? "Saving didn't work. Try again.");
      return null;
    }

    return answer;
  }

  async function pick(file: File | undefined) {
    if (!file) {
      return;
    }

    try {
      const answer = await send("image", { data: await pictureOf(file, 480) });

      if (answer?.image) {
        setLook((current) => ({ ...current, logo: answer.image! }));
      }
    } catch {
      setError("This file is no picture a browser can read.");
    }
  }

  async function save() {
    setPending(true);

    try {
      if (await send("look", { accent: look.accent, logo: look.logo ?? "" })) {
        setSaved(look);
      }
    } catch {
      setError("Saving didn't work. Try again.");
    } finally {
      setPending(false);
    }
  }

  return (
    <section className={styles.card}>
      <div className={styles.cardHead}>
        <h2>Mails with codes</h2>
        <button className={own.save} type="button" disabled={!changed || pending} onClick={save}>
          {pending ? "Saving..." : "Save"}
        </button>
      </div>
      <p className={styles.hint}>For a forgotten password and a new email. The words are ours, in English or Turkish. The color and the logo are yours.</p>

      <div className={own.codeLook}>
        <div className={own.codeFields}>
          <label>
            <span>Color</span>
            <input type="color" value={look.accent} onChange={(event) => setLook({ ...look, accent: event.target.value })} />
          </label>
          <div>
            <span>Logo</span>
            <label className={own.file}>
              {look.logo ? "Pick another logo" : "Pick a logo"}
              <input type="file" accept="image/*" onChange={(event) => pick(event.target.files?.[0])} />
            </label>
            {look.logo && (
              <button className={own.drop} type="button" onClick={() => setLook({ ...look, logo: null })}>
                Without a logo
              </button>
            )}
          </div>
        </div>

        <iframe title="Preview of a mail with a code" sandbox="" referrerPolicy="no-referrer" srcDoc={html} />
      </div>

      {error && <p className={styles.error}>{error}</p>}
    </section>
  );
}
