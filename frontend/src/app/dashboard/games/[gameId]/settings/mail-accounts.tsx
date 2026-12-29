"use client";

import { useEffect, useRef, useState, type FormEvent } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { Segmented } from "@/components/ui/segmented";
import { timeAgo } from "@/lib/format";

import styles from "../game.module.css";
import { guessPerDay, readyErrors, saveErrors, stageText, testErrors } from "../mail/words";
import own from "./mail-accounts.module.css";
import { ReadyAddress } from "./ready-address";
import { askReady, type ReadyMail } from "./ready";

export type Account = {
  id: string;
  address: string;
  senderName: string;
  host: string;
  port: number;
  username: string;
  perDay: number;
  main: boolean;
  tested: boolean;
  overPlan: boolean;
  restUntil: string | null;
  lastStage: string | null;
  lastCode: number | null;
  lastErrorAt: string | null;
  lastSentAt: string | null;
  sentToday: number;
  waiting: number;
  kind?: "own" | "ready"; // Ours below our domain, or the mail account of the developer. Older servers only know the second
  replyTo?: string;
  textsRestUntil?: string | null;
};

type Page = { accounts: Account[]; most: number; testTo: string; ready?: boolean };
type Form = { accountId: string; address: string; senderName: string; host: string; port: string; username: string; password: string; perDay: string };
export type TestState = { state: "waiting" | "sent" | "unsure" | "failed"; stage: string; code: number | null; to?: string };

const empty: Form = { accountId: "", address: "", senderName: "", host: "", port: "465", username: "", password: "", perDay: "" };
const ports = ["465", "587", "2525"];
const askEvery = 700; // Milliseconds between two looks at a test
const looks = 290; // A mail server that takes its time has two minutes, and a little for the way

export function MailAccounts({ gameId }: { gameId: string }) {
  const [page, setPage] = useState<Page | null>(null);
  const [ready, setReady] = useState<ReadyMail | null>(null);
  const [missing, setMissing] = useState(false);
  const [form, setForm] = useState<Form | null>(null);
  const [removing, setRemoving] = useState<Account | null>(null);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState("");
  const [readyError, setReadyError] = useState("");
  const [tests, setTests] = useState<Record<string, TestState>>({});
  const dialog = useRef<HTMLDialogElement>(null);

  useEffect(() => {
    let here = true;

    fetch(`/api/game/mail?id=${gameId}`)
      .then(async (response) => {
        const body: Page | null = response.ok ? await response.json() : null;
        const ours = body?.ready ? await askReady(gameId) : null;

        if (here) {
          setReady(ours);
          setPage(body);
          setMissing(!body);
        }
      })
      .catch(() => here && setMissing(true));

    return () => {
      here = false;
    };
  }, [gameId]);

  useEffect(() => {
    if (form && !dialog.current?.open) {
      dialog.current?.showModal();
    }
  }, [form]);

  const ours = page?.accounts.find((account) => account.kind === "ready");
  const tellOurs = (word: string) => setReadyError(readyErrors[word] ?? saveErrors[word] ?? "That didn't work. Try again.");

  // Send a change, the answer is the page as it is now
  async function change(route: "save" | "ready" | "delete" | "main", body: object, tell?: (wrong: string) => void): Promise<boolean> {
    setPending(true);
    setError("");

    try {
      const response = await fetch(`/api/game/mail/${route}`, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ gameId, ...body }) });
      const answer = await response.json();

      if (!response.ok) {
        (tell ?? ((wrong) => setError(saveErrors[wrong] ?? readyErrors[wrong] ?? "Saving didn't work. Try again.")))(String(answer.error));
        return false;
      }

      setPage(answer);
      return true;
    } catch {
      (tell ?? (() => setError("Saving didn't work. Try again.")))("");
      return false;
    } finally {
      setPending(false);
    }
  }

  // What the main server says about our address changes with every mail and every change of it
  async function lookAgain() {
    const ours = await askReady(gameId);

    setReady((current) => ours ?? current);
  }

  async function test(account: Account, to?: string) {
    const tell = account === ours ? setReadyError : setError;
    const show = (state: TestState) => setTests((current) => ({ ...current, [account.id]: { ...state, to } }));

    show({ state: "waiting", stage: "", code: null });

    try {
      const response = await fetch("/api/game/mail/test", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId, accountId: account.id, language: "en", ...(to ? { to } : {}) }),
      });
      const body = await response.json();

      if (!response.ok) {
        tell(testErrors[body.error] ?? "The test didn't start.");
        setTests((current) => Object.fromEntries(Object.entries(current).filter(([id]) => id !== account.id)));
        return;
      }

      tell("");

      for (let look = 0; look < looks; look++) {
        await new Promise((resolve) => setTimeout(resolve, askEvery));

        const answer = await fetch(`/api/game/mail/test?id=${gameId}&test=${body.test}`);
        const state: TestState = answer.ok ? await answer.json() : { state: "waiting", stage: "", code: null };

        if (state.state !== "waiting") {
          show(state);

          const now = await fetch(`/api/game/mail?id=${gameId}`);

          if (now.ok) {
            setPage(await now.json());
          }

          if (to) {
            await lookAgain();
          }

          return;
        }
      }

      show({ state: "failed", stage: "late", code: null });
    } catch {
      show({ state: "failed", stage: "late", code: null });
    }
  }

  async function submit(event: FormEvent) {
    event.preventDefault();

    if (form && (await change("save", { ...form, port: Number(form.port), perDay: Number(form.perDay) }))) {
      setTests((current) => Object.fromEntries(Object.entries(current).filter(([id]) => id !== form.accountId)));
      dialog.current?.close();
    }
  }

  if (missing) {
    return <p className={styles.error}>The mail page didn&apos;t load. The server of this game may be updating, try again in a few minutes.</p>;
  }

  if (!page) {
    return <div className={own.loading} aria-hidden="true" />;
  }

  const set = (change: Partial<Form>) => setForm((current) => current && { ...current, ...change });
  const editing = page.accounts.find((account) => account.id === form?.accountId);
  const moved = !!editing && !!form && (editing.host !== form.host.trim().toLowerCase() || String(editing.port) !== form.port || editing.username !== form.username);
  const accounts = page.accounts.filter((account) => account !== ours);
  const full = accounts.length >= page.most;

  return (
    <>
      {ready && (
        <ReadyAddress
          ready={ready}
          account={ours}
          test={ours && tests[ours.id]}
          error={readyError}
          pending={pending}
          onTest={(to) => ours && test(ours, to)}
          onMain={() => {
            setReadyError("");

            if (ours) {
              void change("main", { accountId: ours.id }, tellOurs);
            }
          }}
          onChange={(change) => setReady((current) => current && { ...current, ...change })}
          onRemove={async () => {
            setReadyError("");

            if (ours && (await change("delete", { accountId: ours.id }, tellOurs))) {
              await lookAgain();
            }
          }}
          onSave={async (body) => {
            let wrong = "";

            if (await change("ready", body, (word) => (wrong = word || "failed"))) {
              setReadyError("");
              await lookAgain();
            }

            return wrong;
          }}
        />
      )}

      {!ready && ours && (
        <section className={styles.card}>
          <h2>Address from Ansekai</h2>
          <div className={own.account}>
            <div className={own.head}>
              <span className={own.who}>
                <b>{ours.address}</b>
                <small>Addresses from Ansekai are turned off right now, so nothing goes out from it. Mails that wait go out if they are turned on again within three days.</small>
              </span>
              <span className={own.tags}>
                <i className={own.wait}>Turned off</i>
              </span>
            </div>
            <div className={own.rowActions}>
              <button className={own.remove} type="button" onClick={() => setRemoving(ours)}>
                Remove
              </button>
            </div>
          </div>
        </section>
      )}

      <section className={styles.card}>
        <div className={styles.cardHead}>
          <h2>{ready || ours ? "Your own mail accounts" : "Addresses"}</h2>
          <button
            className={own.add}
            type="button"
            disabled={full}
            onClick={() => {
              setError("");
              setForm(empty);
            }}
          >
            Connect an address
          </button>
        </div>

        <p className={styles.hint}>
          {accounts.length === 0
            ? "Connect the mail account you have, its provider decides how many mails it takes. We set no monthly limit and they cost nothing here."
            : full
              ? `Your plan connects ${page.most === 1 ? "one address" : `${page.most} addresses`} in a game.`
              : "One address for each job, like no-reply for codes and another one for gifts."}
        </p>

        {accounts.length > 0 && (
          <ul className={own.list}>
            {accounts.map((account) => (
              <Row
                key={account.id}
                account={account}
                test={tests[account.id]}
                testTo={page.testTo}
                pending={pending}
                onTest={() => test(account)}
                onMain={() => change("main", { accountId: account.id })}
                onRemove={() => setRemoving(account)}
                onEdit={() => {
                  setError("");
                  setForm({ ...account, accountId: account.id, port: String(account.port), perDay: String(account.perDay), password: "" });
                }}
              />
            ))}
          </ul>
        )}

        {error && !form && <p className={styles.error}>{error}</p>}
      </section>

      {form && (
        <dialog
          ref={dialog}
          className={`${styles.modal} ${own.dialog}`}
          aria-label={editing ? editing.address : "Connect an address"}
          onClick={(event) => event.target === dialog.current && dialog.current.close()}
          onClose={() => {
            setForm(null);
            setError("");
          }}
        >
          <form className={styles.modalBox} onSubmit={submit} autoComplete="off">
            <div className={styles.cardHead}>
              <h2>{editing ? "Edit the address" : "Connect an address"}</h2>
              <button className={styles.close} type="button" aria-label="Close" onClick={() => dialog.current?.close()}>
                ×
              </button>
            </div>

            <div className={own.fields}>
              <label>
                <span>Address players see</span>
                <input type="email" required maxLength={254} placeholder="no-reply@yourgame.com" value={form.address} onChange={(event) => set({ address: event.target.value })} />
              </label>
              <label>
                <span>Sender name</span>
                <input maxLength={60} placeholder="Your game" value={form.senderName} onChange={(event) => set({ senderName: event.target.value })} />
              </label>
            </div>

            <h3 className={styles.group}>Mail server</h3>
            <p className={styles.hint}>Your provider calls this SMTP. The connection is always encrypted.</p>

            <div className={own.fields}>
              <label>
                <span>Server</span>
                <input
                  required
                  maxLength={253}
                  spellCheck={false}
                  placeholder="smtp.example.com"
                  value={form.host}
                  onChange={(event) => set({ host: event.target.value })}
                  onBlur={() => {
                    const guess = guessPerDay(form.host);

                    if (guess && !form.perDay) {
                      set({ perDay: String(guess) });
                    }
                  }}
                />
              </label>
              <div className={own.ports}>
                <span>Port</span>
                <Segmented label="Port" value={form.port} options={ports.map((port) => ({ id: port, label: port }))} onChange={(port) => set({ port })} />
              </div>
              <label>
                <span>User name</span>
                <input required maxLength={256} spellCheck={false} autoComplete="off" value={form.username} onChange={(event) => set({ username: event.target.value })} />
              </label>
              <label>
                <span>Password</span>
                <input
                  type="password"
                  required={!editing || moved}
                  maxLength={256}
                  autoComplete="new-password"
                  placeholder={editing && !moved ? "Saved, leave it empty to keep it" : ""}
                  value={form.password}
                  onChange={(event) => set({ password: event.target.value })}
                />
                <small>Kept locked and never shown again. Better than the password of a mailbox is a key that can only send, like the SMTP key of Brevo.</small>
              </label>
              <label>
                <span>Mails a day your provider takes</span>
                <input type="number" required min={1} max={10000000} inputMode="numeric" placeholder="300" value={form.perDay} onChange={(event) => set({ perDay: event.target.value })} />
                <small>The last fifth of it stays free for the codes of your players.</small>
              </label>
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
      )}

      {removing && (
        <ConfirmDialog
          title="Remove this address?"
          subject={removing.address}
          text={removing.waiting > 0 ? `${removing.waiting} mails that wait for it are gone with it.` : removing.kind === "ready" ? "Your game can't send from it any more. The name stays with this game." : "Your game can't send from it any more. The account at your provider stays as it is."}
          action="Remove"
          pending={pending}
          onConfirm={async () => {
            await change("delete", { accountId: removing.id });
            setRemoving(null);
          }}
          onClose={() => setRemoving(null)}
        />
      )}
    </>
  );
}

type RowProps = { account: Account; test?: TestState; testTo: string; pending: boolean; onTest: () => void; onMain: () => void; onEdit: () => void; onRemove: () => void };

function Row({ account, test, testTo, pending, onTest, onMain, onEdit, onRemove }: RowProps) {
  const resting = account.restUntil !== null;
  const works = account.tested && !resting && !account.overPlan;
  const state = account.overPlan ? "Your plan has no room for it" : resting ? "Waits" : account.tested ? "Works" : "Not tested yet";
  const share = Math.min(100, (account.sentToday / account.perDay) * 100);

  return (
    <li className={own.account}>
      <div className={own.head}>
        <span className={own.who}>
          <b>{account.address}</b>
          <small>
            {account.senderName ? `${account.senderName}, ` : ""}
            {account.host}
          </small>
        </span>

        <span className={own.tags}>
          {account.main && <i className={own.mainTag}>Sends the codes</i>}
          <i className={works ? own.good : own.wait}>{state}</i>
        </span>
      </div>

      <div className={own.day}>
        <span className={own.bar} role="img" aria-label={`${account.sentToday} of ${account.perDay} mails in the last 24 hours`}>
          {account.sentToday > 0 && <i style={{ width: `${share}%` }} />}
        </span>
        <small>
          {account.sentToday.toLocaleString("en")} of {account.perDay.toLocaleString("en")} today
          {account.waiting > 0 && `, ${account.waiting.toLocaleString("en")} waiting`}
          {account.lastSentAt && `, last one ${timeAgo(account.lastSentAt)}`}
        </small>
      </div>

      {test ? (
        <p className={test.state === "sent" ? own.ok : test.state === "waiting" ? own.note : own.problem} aria-live="polite">
          {test.state === "waiting" ? "Sending the test..." : test.state === "sent" ? `Your mail server took it. Look into ${testTo}.` : stageText(test.stage, test.code)}
        </p>
      ) : (
        account.lastStage && <p className={own.problem}>{stageText(account.lastStage, account.lastCode)}</p>
      )}

      <div className={own.rowActions}>
        <button className={account.tested ? undefined : own.save} type="button" disabled={test?.state === "waiting"} onClick={onTest}>
          Send a test
        </button>
        <button type="button" onClick={onEdit}>
          Edit
        </button>
        {!account.main && (
          <button type="button" disabled={pending} onClick={onMain}>
            Send the codes from here
          </button>
        )}
        <button className={own.remove} type="button" onClick={onRemove}>
          Remove
        </button>
      </div>
    </li>
  );
}
