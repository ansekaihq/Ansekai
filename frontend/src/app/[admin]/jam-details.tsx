"use client";

import { useCallback, useEffect, useRef, useState } from "react";

import { Arrow } from "@/components/ui/arrow";
import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { toneOf } from "@/lib/format";
import type { Language } from "@/lib/i18n";
import type { AdminJam, JamMember } from "@/lib/jams";

import { CopyButton } from "./copy-button";
import { JamGifts, useJamGifts } from "./jam-gifts";
import { JamGive } from "./jam-give";
import { hostMail, useFocusBack, whenOf, type Ask, type JamWords } from "./jam-tools";
import { JamGives, JamPlaces, JamState } from "./jam-parts";
import styles from "./jams.module.css";

type People = { members: JamMember[]; page: number; more: boolean };
type Question = { kind: "code" } | { kind: "remove" } | { kind: "member"; member: JamMember } | { kind: "gift"; member: JamMember | null };

type DetailsProps = {
  jam: AdminJam;
  ask: Ask;
  words: JamWords;
  language: Language;
  onBack: () => void;
  onEdit: () => void;
  onChanged: (jam: AdminJam) => void;
  onRemoved: () => void;
  onMembers: () => void; // Somebody went out or came in again, the places are counted anew
};

const nameOf = (member: JamMember) => member.name || member.email;

// One jam: the link and the mail for its host, everybody who is in it, and what they get as a gift
export function JamDetails({ jam, ask, words, language, onBack, onEdit, onChanged, onRemoved, onMembers }: DetailsProps) {
  const [people, setPeople] = useState<People | null>(null);
  const [question, setQuestion] = useState<Question | null>(null);
  const [busy, setBusy] = useState<string | null>(null); // "code", "remove", "people" or the id of somebody
  const [problem, setProblem] = useState<{ place: "jam" | "people"; text: string } | null>(null);
  const [renewed, setRenewed] = useState(false);
  const title = useRef<HTMLHeadingElement>(null);
  const peopleTitle = useRef<HTMLHeadingElement>(null);
  const startedBy = useFocusBack(question !== null || busy !== null, peopleTitle);
  const mail = hostMail(jam);
  const gifts = useJamGifts(jam, ask);

  const load = useCallback(
    async (page: number) => {
      setBusy("people");
      setProblem(null);

      const answer = await ask<{ members: JamMember[]; more: boolean }>(`/members?${new URLSearchParams({ id: jam.id, page: String(page) })}`);

      setBusy(null);

      if (!answer.ok) {
        setProblem({ place: "people", text: answer.text });
        return;
      }

      const { members, more } = answer.body;

      // Somebody who joined meanwhile moves the pages, nobody stands in the list twice
      setPeople((known) => {
        const before = page === 0 || !known ? [] : known.members;

        return { members: [...before, ...members.filter((member) => !before.some((other) => other.userId === member.userId))], page, more };
      });
    },
    [ask, jam.id],
  );

  useEffect(() => {
    const first = window.setTimeout(() => void load(0), 0);

    title.current?.focus();

    return () => window.clearTimeout(first);
  }, [load]);

  async function newCode() {
    setBusy("code");
    setProblem(null);

    const answer = await ask<{ jam: AdminJam }>("/code", { id: jam.id });

    setBusy(null);
    setQuestion(null);

    if (answer.ok) {
      setRenewed(true);
      onChanged(answer.body.jam);
    } else {
      setProblem(answer.text ? { place: "jam", text: answer.text } : null);
    }
  }

  async function remove() {
    setBusy("remove");
    setProblem(null);

    const answer = await ask("/delete", { id: jam.id });

    if (answer.ok) {
      onRemoved();
      return;
    }

    setBusy(null);
    setQuestion(null);
    setProblem(answer.text ? { place: "people", text: answer.text } : null);

    // Somebody joined since the page was loaded
    if (answer.code === "has_members") {
      onMembers();
      await load(0);
      setProblem({ place: "people", text: answer.text });
    }
  }

  async function put(member: JamMember, removed: boolean) {
    setBusy(member.userId);
    setProblem(null);

    const answer = await ask("/member", { id: jam.id, userId: member.userId, removed });

    setBusy(null);
    setQuestion(null);

    if (!answer.ok) {
      setProblem({ place: "people", text: answer.text });
      return;
    }

    const removedAt = removed ? new Date().toISOString() : null;

    setPeople((known) => known && { ...known, members: known.members.map((other) => (other.userId === member.userId ? { ...other, removedAt } : other)) });
    onMembers();
  }

  return (
    <>
      <button className={styles.back} type="button" onClick={onBack}>
        <Arrow />
        {words.back}
      </button>

      <section className={styles.card}>
        <header className={styles.head}>
          <h2 ref={title} tabIndex={-1}>
            {jam.name}
          </h2>
          <button className={styles.plain} type="button" onClick={onEdit}>
            {words.edit}
          </button>
        </header>

        <p className={styles.gives}>
          <JamGives jam={jam} words={words} language={language} />
        </p>

        <div className={styles.facts}>
          <JamPlaces jam={jam} words={words} />
          <JamState jam={jam} words={words} language={language} />
          {jam.page && (
            <a className={styles.link} href={jam.page} target="_blank" rel="noreferrer">
              {words.page}
            </a>
          )}
        </div>
      </section>

      {!jam.over && (
        <section className={styles.card}>
          <header className={styles.head}>
            <h2>{words.linkTitle}</h2>
            <button
              className={styles.plain}
              type="button"
              disabled={busy === "code"}
              onClick={(event) => {
                startedBy(event.currentTarget);
                setQuestion({ kind: "code" });
              }}
            >
              {words.newCode}
            </button>
          </header>

          <p className={styles.hint}>{words.linkText}</p>

          <div className={styles.copied}>
            <code>{jam.link}</code>
            <CopyButton text={jam.link} label={words.copyLink} words={words} />
          </div>

          <p className={styles.good} role="status">
            {renewed && words.newCodeDone}
          </p>

          {problem?.place === "jam" && (
            <p className={styles.problem} role="alert">
              {problem.text}
            </p>
          )}

          <header className={styles.head}>
            <h3>{words.mailTitle}</h3>
            <CopyButton text={mail} label={words.copyMail} words={words} />
          </header>

          <p className={styles.hint}>{words.mailText}</p>
          <p className={styles.mail} lang="en">
            {mail}
          </p>
        </section>
      )}

      <section className={styles.card}>
        <header className={styles.head}>
          <h2 ref={peopleTitle} tabIndex={-1}>
            {words.people}
          </h2>
          {jam.members > 0 && (
            <button
              className={styles.plain}
              type="button"
              onClick={(event) => {
                startedBy(event.currentTarget);
                setQuestion({ kind: "gift", member: null });
              }}
            >
              {words.gift.give}
            </button>
          )}
        </header>

        {!people && !problem && (
          <ul className={styles.list} aria-hidden="true">
            {Array.from({ length: 3 }, (_, index) => (
              <li key={index} className={styles.skeleton} />
            ))}
          </ul>
        )}

        {people?.members.length === 0 && <p className={styles.hint}>{words.noPeople}</p>}

        {people && people.members.length > 0 && (
          <ul className={styles.list} aria-label={words.people}>
            {people.members.map((member) => {
              const name = nameOf(member);

              return (
                <li key={member.userId} className={styles.member} data-out={member.removedAt !== null}>
                  <span className={styles.avatar} style={{ background: toneOf(name) }} aria-hidden="true">
                    {name[0]?.toUpperCase()}
                  </span>

                  <span className={styles.who}>
                    <b>{name}</b>
                    {member.name && <small>{member.email}</small>}
                  </span>

                  <span className={styles.who}>
                    <small>
                      {member.game && `${words.withGame.replace("{game}", () => member.game ?? "")}, `}
                      {member.removedAt ? words.takenOut.replace("{date}", whenOf(member.removedAt, language)) : words.joined.replace("{date}", whenOf(member.joinedAt, language))}
                    </small>
                  </span>

                  <span className={styles.acts}>
                    {!member.removedAt && (
                      <button
                        className={styles.plain}
                        type="button"
                        aria-label={`${words.gift.give}: ${name}`}
                        onClick={(event) => {
                          startedBy(event.currentTarget);
                          setQuestion({ kind: "gift", member });
                        }}
                      >
                        {words.gift.short}
                      </button>
                    )}

                    <button
                      className={styles.plain}
                      type="button"
                      disabled={busy === member.userId}
                      aria-label={`${member.removedAt ? words.letIn : words.takeOut}: ${name}`}
                      onClick={(event) => {
                        startedBy(event.currentTarget);

                        if (member.removedAt) {
                          void put(member, false);
                        } else {
                          setQuestion({ kind: "member", member });
                        }
                      }}
                    >
                      {member.removedAt ? words.letIn : words.takeOut}
                    </button>
                  </span>
                </li>
              );
            })}
          </ul>
        )}

        {problem?.place === "people" && (
          <p className={styles.problem} role="alert">
            {problem.text}
          </p>
        )}

        {(people?.more || (!people && problem)) && (
          <button
            className={styles.more}
            type="button"
            disabled={busy === "people"}
            onClick={(event) => {
              startedBy(event.currentTarget);
              void load(people ? people.page + 1 : 0);
            }}
          >
            {busy === "people" ? words.loading : people ? words.more : words.again}
          </button>
        )}
      </section>

      <JamGifts jam={jam} gifts={gifts} ask={ask} words={words} language={language} />

      {jam.members === 0 ? (
        <button
          className={styles.remove}
          type="button"
          onClick={(event) => {
            startedBy(event.currentTarget);
            setQuestion({ kind: "remove" });
          }}
        >
          {words.remove}
        </button>
      ) : (
        !jam.over && <p className={styles.later}>{words.removeLater}</p>
      )}

      {question?.kind === "code" && (
        <ConfirmDialog
          title={words.newCodeTitle}
          text={words.newCodeText}
          action={words.newCode}
          cancel={words.cancel}
          waiting={words.waiting}
          pending={busy !== null}
          onConfirm={() => void newCode()}
          onClose={() => setQuestion(null)}
        />
      )}

      {question?.kind === "remove" && (
        <ConfirmDialog
          title={words.removeTitle}
          subject={jam.name}
          text={words.removeText}
          action={words.remove}
          cancel={words.cancel}
          waiting={words.waiting}
          pending={busy !== null}
          onConfirm={() => void remove()}
          onClose={() => setQuestion(null)}
        />
      )}

      {question?.kind === "member" && (
        <ConfirmDialog
          title={words.takeOutTitle.replace("{name}", () => nameOf(question.member))}
          text={words.takeOutText}
          action={words.takeOut}
          cancel={words.cancel}
          waiting={words.waiting}
          pending={busy !== null}
          onConfirm={() => void put(question.member, true)}
          onClose={() => setQuestion(null)}
        />
      )}

      {question?.kind === "gift" && (
        <JamGive
          jam={jam}
          person={question.member}
          balance={gifts.known?.balance ?? null}
          ask={ask}
          words={words}
          onGiven={() => {
            setQuestion(null);
            void gifts.load();
          }}
          onFailed={() => void gifts.load()}
          onClose={() => setQuestion(null)}
        />
      )}
    </>
  );
}
