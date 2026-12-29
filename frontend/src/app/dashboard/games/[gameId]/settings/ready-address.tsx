"use client";

import Link from "next/link";
import { useEffect, useRef, useState, type FormEvent, type MouseEvent, type PointerEvent } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { Select } from "@/components/ui/select";

import styles from "../game.module.css";
import { readyErrors, saveErrors, stageText } from "../mail/words";
import type { Account, TestState } from "./mail-accounts";
import own from "./mail-accounts.module.css";
import { PickTester } from "./pick-tester";
import { readersOf, type ReadyMail, type Tester } from "./ready";

type ReadyAddressProps = {
  ready: ReadyMail;
  account?: Account;
  test?: TestState;
  error: string;
  pending: boolean;
  onSave: (body: { name: string; senderName: string; replyTo: string }) => Promise<string>; // What is wrong, empty when it worked
  onTest: (to: string) => void;
  onMain: () => void;
  onRemove: () => Promise<void>;
  onChange: (change: Partial<ReadyMail>) => void;
};

const number = (value: number) => value.toLocaleString("en");

async function post(route: string, body: object): Promise<{ ok: boolean; answer: Record<string, unknown> }> {
  try {
    const response = await fetch(`/api/mail/${route}`, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) });

    return { ok: response.ok, answer: await response.json() };
  } catch {
    return { ok: false, answer: {} };
  }
}

// The address of a game below our own domain: no mail account needed, paid by the mail
export function ReadyAddress({ ready, account, test, error, pending, onSave, onTest, onMain, onRemove, onChange }: ReadyAddressProps) {
  const [editing, setEditing] = useState(false);
  const [asking, setAsking] = useState(false);
  const [picking, setPicking] = useState(false);
  const [removing, setRemoving] = useState(false);
  const readers = readersOf(ready);
  const price = `$${ready.dollarsPerThousand.toFixed(2)}`;
  const taken = account !== undefined && ready.name === null; // The admin took the name away, nothing goes out from it any more
  const answers = readers.some((reader) => reader.address === account?.replyTo) ? account?.replyTo : "";

  return (
    <section className={styles.card}>
      <div className={styles.cardHead}>
        <h2>Address from Ansekai</h2>
        {!account && (
          <button className={own.add} type="button" onClick={() => setEditing(true)}>
            Get an address
          </button>
        )}
      </div>

      <p className={styles.hint}>
        {account
          ? `1,000 mails cost ${price}, taken from your credit as they go out.`
          : `Send from yourgame@${ready.domain} without a mail account of your own. 1,000 mails cost ${price}, taken from your credit as they go out.`}
        {ready.day === 0 && ready.stopped !== "all" && (
          <>
            {" "}
            On your plan it only sends tests, players get mails on <Link href="/dashboard/plans">a paid plan that has them</Link>.
          </>
        )}
      </p>

      {account && (
        <div className={own.account}>
          <div className={own.head}>
            <span className={own.who}>
              <b>{account.address}</b>
              <small>
                {account.senderName || "No sender name"}
                {answers ? `, answers go to ${answers}` : account.replyTo ? `, nobody reads answers since ${account.replyTo} left your testers` : ", nobody reads answers"}
              </small>
            </span>
            <span className={own.tags}>
              {account.main && ready.day > 0 && <i className={own.mainTag}>Sends the codes</i>}
              <State ready={ready} account={account} />
            </span>
          </div>

          {ready.day > 0 && <Day ready={ready} account={account} />}
          {!taken && ready.stopped !== "all" && <More ready={ready} onAsk={() => setAsking(true)} />}
          {taken && <p className={own.problem}>We took this name away, nothing goes out from it any more. Remove the address and get one with another name.</p>}
          {!taken && !ready.stopped && !ready.full && waits(account) && account.lastStage && <p className={own.note}>{stageText(account.lastStage, null)}</p>}
          {ready.stopped && <p className={own.problem}>{stoppedText(ready)}</p>}
          {!ready.stopped && ready.full && <p className={own.note}>Everybody together sent a lot today. Codes go on, other mails wait a little and go out by themselves.</p>}

          {test ? (
            <p className={test.state === "sent" ? own.ok : test.state === "waiting" ? own.note : own.problem} aria-live="polite">
              {test.state === "waiting" ? "Sending the test..." : test.state === "sent" ? `It is on its way${test.to ? ` to ${test.to}` : ""}. Look into the spam folder too.` : stageText(test.stage, test.code)}
            </p>
          ) : null}
          {error && <p className={own.problem}>{error}</p>}

          <div className={own.rowActions}>
            <button type="button" disabled={test?.state === "waiting"} onClick={() => (readers.length > 1 ? setPicking(true) : onTest(readers[0]?.address ?? ""))}>
              Send a test
            </button>
            <button type="button" onClick={() => setEditing(true)}>
              Edit
            </button>
            {!account.main && ready.day > 0 && (
              <button type="button" disabled={pending} onClick={onMain}>
                Send the codes from here
              </button>
            )}
            <button className={own.remove} type="button" onClick={() => setRemoving(true)}>
              Remove
            </button>
          </div>
        </div>
      )}

      {account && <Testers ready={ready} onChange={onChange} />}

      {editing && <NameForm ready={ready} account={account} pending={pending} onSave={onSave} onClose={() => setEditing(false)} />}
      {asking && <MoreForm ready={ready} onChange={onChange} onClose={() => setAsking(false)} />}
      {picking && <PickTester testers={readers} onPick={onTest} onClose={() => setPicking(false)} />}
      {removing && account && (
        <ConfirmDialog
          title="Remove this address?"
          subject={account.address}
          text={`${account.waiting === 0 ? "" : account.waiting === 1 ? "One mail that waits for it is gone with it. " : `${number(account.waiting)} mails that wait for it are gone with it. `}The name stays with this game, you can take it back later.`}
          action="Remove"
          pending={pending}
          onConfirm={async () => {
            await onRemove();
            setRemoving(false);
          }}
          onClose={() => setRemoving(false)}
        />
      )}
    </section>
  );
}

const waits = (account: Account) => account.restUntil !== null || (account.textsRestUntil ?? null) !== null;

function State({ ready, account }: { ready: ReadyMail; account: Account }) {
  const [text, good] = ready.name === null ? ["Taken away", false] : ready.stopped === "all" ? ["Stopped", false] : ready.stopped ? ["Only codes", false] : ready.day === 0 ? ["Only tests", false] : ready.sent >= ready.day ? ["Waits", false] : ready.sent >= ready.textsDay ? ["Only codes today", false] : waits(account) ? ["Waits", false] : ["Works", true];

  return <i className={good ? own.good : own.wait}>{text}</i>;
}

function stoppedText(ready: ReadyMail) {
  const what = ready.stopped === "all" ? "No mail goes out from it." : "Codes go on, mails of your code don't go out.";
  const why =
    ready.stoppedWhy === "complaints"
      ? "Too many players called your mails spam."
      : ready.stoppedWhy === "bounces"
        ? "Too many mails went to addresses that don't exist."
        : ready.stoppedWhy === "amazon"
          ? "Amazon, which carries these mails, stopped them. It goes on by itself once they allow it again."
          : "We stopped it by hand.";

  return `${why} ${what}${ready.stoppedWhy === "amazon" ? "" : " Write to us to go on."}`;
}

// Three quarters are for what the code of a game sends, the rest waits for codes. Both belong to all games of an account
function Day({ ready, account }: { ready: ReadyMail; account: Account }) {
  const kept = ready.day - ready.textsDay;
  const usedUp = ready.sent >= ready.textsDay;
  const elsewhere = ready.sent - ready.sentHere;

  return (
    <div className={own.quota}>
      <span className={own.wide} role="img" aria-label={`${ready.sent} of ${ready.day} mails in the last 24 hours, ${kept} of them kept for codes`}>
        <i className={own.kept} style={{ width: `${(kept / ready.day) * 100}%` }} />
        {ready.sent > 0 && <i className={own.gone} data-full={usedUp} style={{ width: `${Math.min(100, (ready.sent / ready.day) * 100)}%` }} />}
      </span>
      <div className={own.numbers}>
        <small>
          <b>{usedUp ? "Used up for now" : `${number(ready.sent)} of ${number(ready.textsDay)}`}</b>
          {usedUp ? `, ${number(ready.sent)} mails in the last 24 hours` : " in the last 24 hours"}
          {elsewhere > 0 && `, ${number(elsewhere)} from your other games`}
          {account.waiting > 0 && `, ${number(account.waiting)} waiting`}
        </small>
        <small className={own.keptWord}>{number(kept)} kept for codes</small>
      </div>
    </div>
  );
}

function More({ ready, onAsk }: { ready: ReadyMail; onAsk: () => void }) {
  if (ready.request?.status === "pending") {
    return <p className={own.more}>You asked for {number(ready.request.wanted)} a day. You get a mail once we decided.</p>;
  }

  return (
    <p className={own.more}>
      {ready.request?.status === "rejected" && "We couldn't give you more this time. "}
      <button type="button" onClick={onAsk}>
        {ready.day === 0 ? "Need to write to players?" : "Need more a day?"}
      </button>
    </p>
  );
}

function Testers({ ready, onChange }: { ready: ReadyMail; onChange: (change: Partial<ReadyMail>) => void }) {
  const [address, setAddress] = useState("");
  const [busy, setBusy] = useState("");
  const [error, setError] = useState("");

  async function send(route: "testers" | "testers/remove", who: string) {
    setBusy(who);

    const { ok, answer } = await post(route, { address: who });

    setBusy("");
    setError(ok ? "" : (readyErrors[String(answer.error)] ?? "That didn't work. Try again."));

    if (ok) {
      onChange({ testers: answer.testers as Tester[] });
    }

    return ok;
  }

  async function invite(event: FormEvent) {
    event.preventDefault();

    if (await send("testers", address.trim())) {
      setAddress("");
    }
  }

  return (
    <div className={own.testers}>
      <h3 className={styles.group}>Testers</h3>
      <p className={styles.hint}>
        Tests only go to people who said yes to them, five a day each. {number(ready.tests)} of {number(ready.testsDay)} tests in the last 24 hours.
      </p>

      <ul>
        {ready.testers.map((tester) => (
          <li key={tester.address}>
            <span>
              <b>{tester.address}</b>
              <small>{tester.own ? "You" : tester.state === "confirmed" ? "Gets tests" : tester.state === "invited" ? "Didn't answer the invitation yet" : "The invitation ran out"}</small>
            </span>
            {!tester.own && (
              <>
                {tester.again && (
                  <button type="button" disabled={busy !== ""} onClick={() => send("testers", tester.address)}>
                    Invite again
                  </button>
                )}
                <button type="button" disabled={busy !== ""} aria-label={`Remove ${tester.address}`} onClick={() => send("testers/remove", tester.address)}>
                  Remove
                </button>
              </>
            )}
          </li>
        ))}
      </ul>

      <form className={own.invite} onSubmit={invite}>
        <input type="email" required maxLength={254} placeholder="friend@example.com" aria-label="Address of a tester" value={address} onChange={(event) => setAddress(event.target.value)} />
        <button className={own.save} type="submit" disabled={busy !== ""}>
          Invite
        </button>
      </form>
      {error && <p className={styles.error}>{error}</p>}
    </div>
  );
}

// A dialog that is open from its first moment. A press beside it closes it, but not one that began inside, like marking a text
function useOpenDialog() {
  const dialog = useRef<HTMLDialogElement>(null);
  const pressed = useRef(false);

  useEffect(() => {
    dialog.current?.showModal();
  }, []);

  return {
    dialog,
    beside: {
      onPointerDown: (event: PointerEvent) => (pressed.current = event.target === dialog.current),
      onClick: (event: MouseEvent) => event.target === dialog.current && pressed.current && dialog.current?.close(),
    },
  };
}

type NameFormProps = Pick<ReadyAddressProps, "ready" | "account" | "pending" | "onSave"> & { onClose: () => void };

function NameForm({ ready, account, pending, onSave, onClose }: NameFormProps) {
  const { dialog, beside } = useOpenDialog();
  const [name, setName] = useState(ready.name ?? "");
  const [senderName, setSenderName] = useState(account?.senderName ?? "");
  const [replyTo, setReplyTo] = useState(readersOf(ready).some((tester) => tester.address === account?.replyTo) ? (account?.replyTo ?? "") : "");
  const [error, setError] = useState("");
  const answers = [{ value: "", label: "Nobody" }, ...readersOf(ready).map((tester) => ({ value: tester.address, label: tester.address }))];

  async function submit(event: FormEvent) {
    event.preventDefault();

    const wrong = await onSave({ name: name.trim().toLowerCase(), senderName, replyTo });

    if (wrong === "") {
      dialog.current?.close();
    } else {
      setError(readyErrors[wrong] ?? saveErrors[wrong] ?? "Saving didn't work. Try again.");
    }
  }

  return (
    <dialog ref={dialog} className={`${styles.modal} ${own.dialog}`} aria-label={account ? account.address : "Get an address"} {...beside} onClose={onClose}>
      <form className={styles.modalBox} onSubmit={submit} autoComplete="off">
        <div className={styles.cardHead}>
          <h2>{account ? "Edit the address" : "Get an address"}</h2>
          <button className={styles.close} type="button" aria-label="Close" onClick={() => dialog.current?.close()}>
            ×
          </button>
        </div>

        <div className={own.fields}>
          <label className={own.whole}>
            <span>Address players see</span>
            <span className={own.suffixed}>
              <input required minLength={3} maxLength={32} spellCheck={false} autoCapitalize="none" placeholder="yourgame" disabled={ready.used} value={name} onChange={(event) => setName(event.target.value)} />
              <i>@{ready.domain}</i>
            </span>
            <small>{ready.used ? "Players know this address already, so it stays." : "Letters, digits and single hyphens. It is fixed once the first mail went out."}</small>
          </label>
          <label>
            <span>Sender name</span>
            <input maxLength={60} placeholder="Your game" value={senderName} onChange={(event) => setSenderName(event.target.value)} />
          </label>
          <div className={own.ports}>
            <span>Answers go to</span>
            <Select label="Answers go to" value={replyTo} options={answers} onChange={setReplyTo} className={own.answers} />
            <small>You or one of your testers.</small>
          </div>
        </div>

        {error && <p className={styles.error}>{error}</p>}

        <div className={own.actions}>
          <button type="button" onClick={() => dialog.current?.close()}>
            Cancel
          </button>
          <button className={own.save} type="submit" disabled={pending}>
            {pending ? "Saving..." : "Save"}
          </button>
        </div>
      </form>
    </dialog>
  );
}

function MoreForm({ ready, onChange, onClose }: { ready: ReadyMail; onChange: (change: Partial<ReadyMail>) => void; onClose: () => void }) {
  const { dialog, beside } = useOpenDialog();
  const [wanted, setWanted] = useState("");
  const [purpose, setPurpose] = useState("");
  const [pending, setPending] = useState(false);
  const [error, setError] = useState("");

  async function submit(event: FormEvent) {
    event.preventDefault();
    setPending(true);

    const { ok, answer } = await post("limit", { wanted: Number(wanted), purpose });

    setPending(false);

    if (ok) {
      onChange({ request: answer.request as ReadyMail["request"] });
      dialog.current?.close();
    } else {
      setError(readyErrors[String(answer.error)] ?? "That didn't work. Try again.");
    }
  }

  return (
    <dialog ref={dialog} className={`${styles.modal} ${own.dialog}`} aria-label="More mails a day" {...beside} onClose={onClose}>
      <form className={styles.modalBox} onSubmit={submit}>
        <div className={styles.cardHead}>
          <h2>More mails a day</h2>
          <button className={styles.close} type="button" aria-label="Close" onClick={() => dialog.current?.close()}>
            ×
          </button>
        </div>
        <p className={styles.hint}>{ready.day === 0 ? "On your plan this address only sends tests." : `Your games send up to ${number(ready.day)} a day together.`} Tell us what you need, somebody looks at it and you get a mail.</p>

        <div className={own.fields}>
          <label>
            <span>Mails a day</span>
            <input type="number" required min={ready.day + 1} max={10000000} inputMode="numeric" placeholder={String(ready.day * 5 || 200)} value={wanted} onChange={(event) => setWanted(event.target.value)} />
          </label>
          <label className={own.whole}>
            <span>What are they for?</span>
            <textarea required maxLength={1000} rows={4} placeholder="A new season starts in June, and every player gets a mail about it" value={purpose} onChange={(event) => setPurpose(event.target.value)} />
          </label>
        </div>

        {error && <p className={styles.error}>{error}</p>}

        <div className={own.actions}>
          <button type="button" onClick={() => dialog.current?.close()}>
            Cancel
          </button>
          <button className={own.save} type="submit" disabled={pending}>
            {pending ? "Sending..." : "Ask"}
          </button>
        </div>
      </form>
    </dialog>
  );
}
