"use client";

import Link from "next/link";
import { useEffect, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";

import styles from "../game.module.css";
import type { Account } from "../settings/mail-accounts";
import { SmallMail, withSamples } from "./mail-view";
import own from "./mail.module.css";
import { codeNames, isOfToday, languageName, templateErrors, type Listed, type TemplatesPage } from "./templates";
import { stageText } from "./words";

type Page = TemplatesPage & { accounts: Account[] };

export function MailTemplates({ gameId }: { gameId: string }) {
  const [page, setPage] = useState<Page | null>(null);
  const [missing, setMissing] = useState(false);
  const [removing, setRemoving] = useState<Listed | null>(null);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState("");
  const root = `/dashboard/games/${gameId}/mail`;

  useEffect(() => {
    let here = true;

    Promise.all([fetch(`/api/game/mail/templates?id=${gameId}`), fetch(`/api/game/mail?id=${gameId}`)])
      .then(async ([list, mail]) => {
        if (!list.ok || !mail.ok) {
          throw new Error("not there");
        }

        const answer = await list.json();

        if (!isOfToday(answer)) {
          throw new Error("an older server");
        }

        const found = { ...answer, accounts: (await mail.json()).accounts };

        if (here) {
          setPage(found);
        }
      })
      .catch(() => here && setMissing(true));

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
        setPage((current) => current && { ...current, ...answer });
      }
    } catch {
      setError("Deleting didn't work. Try again.");
    } finally {
      setPending(false);
      setRemoving(null);
    }
  }

  if (missing) {
    return <p className={styles.error}>The mail page didn&apos;t load. The server of this game may be updating, try again in a few minutes.</p>;
  }

  if (!page) {
    return <div className={own.loading} aria-hidden="true" />;
  }

  return (
    <>
      <MailNote accounts={page.accounts} settings={`/dashboard/games/${gameId}/settings?tab=mail`} />

      <section className={own.group}>
        <h2>Your templates</h2>
        <p>
          Your code or Kumi sends them by name. Only players who proved their email get them
          {page.reach.players > 0 && page.reach.verified < page.reach.players ? `, ${page.reach.verified.toLocaleString("en")} of ${page.reach.players.toLocaleString("en")} right now` : ""}.
        </p>

        <ul className={own.cards}>
          {page.templates.map((template) => (
            <li key={template.id}>
              <Link className={own.card} href={`${root}/${template.id}`}>
                {template.card ? (
                  <SmallMail gameId={gameId} design={template.card} language={template.card.language} parameters={template.card.parameters} />
                ) : (
                  <span className={own.unread}>A newer server saved it, this one can&apos;t show it.</span>
                )}
                <h3>{template.name}</h3>
                <p>{template.card ? withSamples(template.card.subject[template.card.language] ?? "", template.card.parameters) : ""}</p>
                <span className={own.tags}>
                  {template.languages.slice(0, 3).map((language) => (
                    <i key={language}>{languageName(language)}</i>
                  ))}
                  {template.languages.length > 3 && <i>{template.languages.length - 3} more</i>}
                  {template.optedOut > 0 && <i className={own.off}>{template.optedOut.toLocaleString("en")} turned it off</i>}
                </span>
              </Link>
              <button className={own.drop} type="button" aria-label={`Delete ${template.name}`} onClick={() => setRemoving(template)}>
                <svg viewBox="0 0 24 24" aria-hidden="true">
                  <path d="M5 7h14M10 7V5h4v2M7 7l1 12h8l1-12" />
                </svg>
              </button>
            </li>
          ))}
          <li>
            <Link className={own.fresh} href={`${root}/new`}>
              <svg viewBox="0 0 24 24" aria-hidden="true">
                <path d="M12 5v14M5 12h14" />
              </svg>
              New template
            </Link>
          </li>
        </ul>

        {error && <p className={styles.error}>{error}</p>}
      </section>

      <section className={own.group}>
        <h2>Mails with codes</h2>
        <p>They go out by themselves when a player asks for one, also to an email nobody proved yet. The words are ours, the look is yours.</p>

        <ul className={own.cards}>
          {page.codes.map((code) => (
            <li key={code.kind}>
              <Link className={own.card} href={`${root}/${code.kind}`}>
                <SmallMail gameId={gameId} design={code.content} language="en" words={code.words.en} />
                <h3>{codeNames[code.kind]}</h3>
                <p>{code.words.en.subject}</p>
                <span className={own.tags}>
                  {Object.keys(code.words).map((language) => (
                    <i key={language}>{languageName(language)}</i>
                  ))}
                </span>
              </Link>
            </li>
          ))}
        </ul>
      </section>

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
    </>
  );
}

// Why no mail goes out right now, if none does
function MailNote({ accounts, settings }: { accounts: Account[]; settings: string }) {
  const main = accounts.find((account) => account.main);
  // An address of ours rests for a moment all the time, its page in the settings tells when something is wrong
  const stopped = accounts.find((account) => account.kind !== "ready" && account.tested && !account.overPlan && account.restUntil !== null);
  const say: { title: string; text: string; action: string } | null =
    accounts.length === 0
      ? { title: "No address is connected yet", text: "Design your templates already. Mails and codes go out once this game has an address to send from.", action: "Get an address" }
      : stopped
        ? {
            title: `${stopped.address} stopped`,
            text: `${stageText(stopped.lastStage ?? "", stopped.lastCode)}${stopped.waiting > 0 ? ` ${stopped.waiting.toLocaleString("en")} ${stopped.waiting === 1 ? "mail waits" : "mails wait"}.` : ""}`,
            action: "Open the settings",
          }
        : !main
          ? { title: "No address sends the codes yet", text: "The one you have only sends tests on your plan. Connect one of your own, or get a plan with mails.", action: "Open the settings" }
          : !main.tested
          ? { title: `${main.address} isn't tested yet`, text: "Nothing goes out through it before one test arrived.", action: "Send a test" }
          : null;

  if (!say) {
    return null;
  }

  return (
    <div className={own.note} data-stopped={accounts.length > 0}>
      <span>
        <svg viewBox="0 0 24 24" aria-hidden="true">
          <rect x="3" y="5" width="18" height="14" rx="4" />
          <path d="M4 8l8 6 8-6" />
        </svg>
      </span>
      <div>
        <h2>{say.title}</h2>
        <p>{say.text}</p>
      </div>
      <Link href={settings}>{say.action}</Link>
    </div>
  );
}
