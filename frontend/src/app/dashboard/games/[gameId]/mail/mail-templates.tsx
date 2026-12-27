"use client";

import Link from "next/link";
import { useEffect, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { timeAgo } from "@/lib/format";

import styles from "../game.module.css";
import { MailLook } from "./mail-look";
import own from "./mail.module.css";
import { templateErrors, type Listed, type TemplatesPage } from "./templates";

export function MailTemplates({ gameId }: { gameId: string }) {
  const [page, setPage] = useState<TemplatesPage | null>(null);
  const [removing, setRemoving] = useState<Listed | null>(null);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState("");

  useEffect(() => {
    let here = true;

    fetch(`/api/game/mail/templates?id=${gameId}`)
      .then(async (response) => here && response.ok && setPage(await response.json()))
      .catch(() => undefined); // The addresses above say already that the page didn't load

    return () => {
      here = false;
    };
  }, [gameId]);

  async function remove(template: Listed) {
    setPending(true);

    try {
      const response = await fetch("/api/game/mail/template/delete", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, templateId: template.id }),
      });
      const answer = await response.json();

      setError(response.ok ? "" : (templateErrors[answer.error] ?? "Deleting didn't work. Try again."));

      if (response.ok) {
        setPage(answer);
      }
    } catch {
      setError("Deleting didn't work. Try again.");
    } finally {
      setPending(false);
      setRemoving(null);
    }
  }

  if (!page) {
    return null;
  }

  return (
    <>
      <section className={styles.card}>
        <div className={styles.cardHead}>
          <h2>Templates</h2>
          <Link className={own.add} href={`/dashboard/games/${gameId}/mail/new`}>
            New template
          </Link>
        </div>

        <p className={styles.hint}>
          {page.templates.length === 0
            ? "Design a mail here, then your code or Kumi sends it by its name and fills in the parameters."
            : "Below every one of them a player can turn off mails of that kind, or everything from that address."}
        </p>

        {page.reach.players > 0 && (
          <p className={own.reach}>
            {page.reach.verified >= page.reach.players
              ? "Every player with an email can get them."
              : `${page.reach.verified.toLocaleString("en")} of ${page.reach.players.toLocaleString("en")} players can get them. The others didn't prove their email yet, your game asks for it with the SDK.`}
          </p>
        )}

        {page.templates.length > 0 && (
          <ul className={own.templates}>
            {page.templates.map((template) => (
              <li key={template.id}>
                <Link href={`/dashboard/games/${gameId}/mail/${template.id}`}>
                  <i style={{ background: template.accent }} aria-hidden="true" />
                  <span className={own.who}>
                    <b>{template.name}</b>
                    <small>{template.subject}</small>
                  </span>
                  <small className={own.when}>
                    {timeAgo(template.updatedAt)}
                    {template.optedOut > 0 && `, ${template.optedOut.toLocaleString("en")} turned it off`}
                  </small>
                </Link>
                <button className={own.drop} type="button" aria-label={`Delete ${template.name}`} onClick={() => setRemoving(template)}>
                  Delete
                </button>
              </li>
            ))}
          </ul>
        )}

        {error && <p className={styles.error}>{error}</p>}

        {removing && (
          <ConfirmDialog
            title="Delete this template?"
            subject={removing.name}
            text="Code that sends it gets unknown_template from now on, and mails that wait with it don't go out."
            action="Delete"
            pending={pending}
            onConfirm={() => remove(removing)}
            onClose={() => setRemoving(null)}
          />
        )}
      </section>

      <MailLook gameId={gameId} start={page.look} />
    </>
  );
}
