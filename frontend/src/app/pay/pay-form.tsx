"use client";

import { useEffect, useState } from "react";

import { LegalLinks } from "@/components/legal/legal-links";
import type { Dictionary, Language } from "@/lib/i18n";
import type { LegalDocument } from "@/lib/legal";
import { inlineCheckout, loadPaddle, onPaddleEvent } from "@/lib/paddle";
import type { PaymentLink } from "@/lib/site-fetch";

import styles from "./pay.module.css";

type PayFormProps = {
  id: string;
  link: PaymentLink;
  words: Dictionary["pay"];
  names: Record<LegalDocument, string>;
  language: Language;
  email: string; // Of who sells through this site, empty until the admin wrote it
};

const frame = "paddle-payment";

/** The payment behind a link: whose it is, and the checkout of Paddle under it. */
export function PayForm({ id, link, words, names, language, email }: PayFormProps) {
  const [opened, setOpened] = useState(false);
  const [received, setReceived] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const [round, setRound] = useState(0); // Goes up when somebody tries again
  const open = link.state === "open";
  const environment = open ? link.environment : null;
  const token = open ? link.clientToken : "";
  const { refused, blocked } = words;

  useEffect(
    () =>
      onPaddleEvent((event) => {
        if (event.name === "checkout.loaded") {
          setOpened(true);
        } else if (event.name === "checkout.completed") {
          setReceived(true);
        } else if (event.name === "checkout.error") {
          setProblem(refused);
        }
      }),
    [refused],
  );

  useEffect(() => {
    if (!environment) {
      return;
    }

    let gone = false;
    const address = new URL(window.location.href);

    // The address still opens this payment when the page is loaded again, under a name the script of Paddle doesn't look for
    if (address.searchParams.has("_ptxn")) {
      address.searchParams.delete("_ptxn");
      address.searchParams.set("payment", id);
      window.history.replaceState(null, "", address);
    }

    const checkout = loadPaddle(environment, token);

    checkout.then(
      (paddle) => !gone && paddle.Checkout.open({ transactionId: id, settings: inlineCheckout(frame) }),
      () => !gone && setProblem(blocked),
    );

    return () => {
      gone = true;
      void checkout.then(
        (paddle) => paddle.Checkout.close(),
        () => {},
      );
    };
  }, [id, environment, token, blocked, round]);

  const write = email ? words.write.replace("{email}", email) : words.writeNobody;

  if (received || link.state !== "open") {
    // A title and a sentence for each state, open is the one that was paid just now
    const [title, text] = link.state === "open" ? words.received : words[link.state];

    return (
      <section className={styles.card} role="status">
        <h1>{title}</h1>
        <p className={styles.lead}>{text}</p>
        {!received && link.state !== "paid" && <p className={styles.lead}>{write}</p>}
        {!received && link.state === "busy" && (
          <button className="button" type="button" onClick={() => window.location.reload()}>
            {words.again}
          </button>
        )}
      </section>
    );
  }

  // Whoever opens the link hears whose payment it is before a card is typed: a link can be sent to anybody
  const whose = link.yours ? words.yours : link.account ? words.account.replace("{account}", () => link.account ?? "") : `${words.nobody} ${write}`;

  return (
    <section className={styles.card}>
      <h1>{words.title}</h1>
      <p className={styles.lead}>{words.lead}</p>

      {link.environment === "sandbox" && <p className={styles.test}>{words.test}</p>}
      <p className={link.yours ? styles.yours : styles.whose}>{whose}</p>

      {!opened && !problem && (
        <p className={styles.fine} role="status">
          {words.loading}
        </p>
      )}

      {/* Paddle.js draws its checkout here, the card goes to Paddle and never to this site */}
      <div className={`${frame} ${styles.paddle}`} hidden={problem !== null} />

      {problem && (
        <>
          <p className={styles.problem} role="alert">
            {problem} {write}
          </p>
          <button
            className="button"
            type="button"
            onClick={() => {
              setProblem(null);
              setOpened(false);
              setRound((count) => count + 1);
            }}
          >
            {words.again}
          </button>
        </>
      )}

      <p className={styles.fine}>
        <LegalLinks text={words.legal} names={names} />
      </p>

      <nav className={styles.languages} aria-label={words.languages}>
        {(["en", "tr"] as const).map((item) => (
          <a key={item} href={`/pay?${new URLSearchParams({ payment: id, lang: item })}`} lang={item} aria-current={item === language ? "page" : undefined}>
            {item === "en" ? "English" : "Türkçe"}
          </a>
        ))}
      </nav>
    </section>
  );
}
