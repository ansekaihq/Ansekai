"use client";

import { createContext, use, useCallback, useMemo, useRef, useState, type ReactNode } from "react";

import type { Language } from "@/lib/i18n";
import type { LockedState } from "@/lib/site-fetch";

import { cancelledAnswer, lockedState, sendChange, sendRead, type AdminAnswer, type Change } from "./change";
import { ConfirmChange } from "./confirm-change";
import { EmailFirst } from "./email-first";
import { UnlockDialog } from "./unlock";

type Admin = {
  path: string; // The hidden path, every request for the admin side carries it
  gate: boolean; // The server asks for the password and both codes. Off on a server of its own at home, there is nothing to lock either
  get: <Body>(path: string, signal?: AbortSignal) => Promise<AdminAnswer<Body>>;
  poll: <Body>(path: string) => Promise<AdminAnswer<Body>>; // What a timer reads. It never waits for the question to open the side again, the next one comes anyway
  post: <Body>(path: string, body?: object) => Promise<AdminAnswer<Body>>;
  upload: <Body>(path: string, file: Blob, options?: Pick<Change, "type" | "onProgress">) => Promise<AdminAnswer<Body>>;
};

const AdminContext = createContext<Admin | null>(null);

// Everything on the admin side that reads or changes something goes through this: a change that needs the codes asks for them by itself, and so does a session whose hours ended
export function useAdmin(): Admin {
  const admin = use(AdminContext);

  if (!admin) {
    throw new Error("useAdmin needs AdminCalls around it");
  }

  return admin;
}

type Asked =
  | { kind: "confirm"; change: Change; words: string[]; done: (answer: AdminAnswer) => void }
  | { kind: "unlock"; state: LockedState; done: (opened: boolean) => void }
  | { kind: "email"; done: () => void };

/** Holds the one dialog for the codes. A caller waits for its answer as if there were no question in between. */
export function AdminCalls({ path, gate, language, children }: { path: string; gate: boolean; language: Language; children: ReactNode }) {
  const [asked, setAsked] = useState<Asked | null>(null);
  const line = useRef<Promise<unknown>>(Promise.resolve());
  const opening = useRef<Promise<boolean> | null>(null);
  const leftClosed = useRef(false); // The admin closed the question to open the side again: a timer doesn't ask a second time, everything else does

  // Two changes at once ask one after the other
  const ask = useCallback(<Result,>(open: (done: (result: Result) => void) => Asked): Promise<Result> => {
    const next = line.current.then(
      () =>
        new Promise<Result>((resolve) => {
          setAsked(
            open((result) => {
              setAsked(null);
              resolve(result);
            }),
          );
        }),
    );

    line.current = next;

    return next;
  }, []);

  // A session that is open for longer than its hours finds nothing under any path. Whatever was typed on the page stays there, the side only has to be opened again
  const throughLock = useCallback(
    async <Body,>(call: () => Promise<AdminAnswer<Body>>, timer: boolean): Promise<AdminAnswer<Body>> => {
      if (timer && opening.current) {
        return cancelledAnswer;
      }

      const answer = await call();

      if (answer.status !== 404) {
        leftClosed.current &&= !answer.ok;
        return answer;
      }

      const state = timer && leftClosed.current ? null : await lockedState(path);

      if (!state || (timer && (leftClosed.current || opening.current))) {
        return answer;
      }

      opening.current ??= ask<boolean>((done) => ({ kind: "unlock", state, done })).finally(() => {
        opening.current = null;
      });

      const opened = await opening.current;

      leftClosed.current = !opened;

      return opened ? call() : cancelledAnswer;
    },
    [ask, path],
  );

  const send = useCallback(
    async <Body,>(change: Change): Promise<AdminAnswer<Body>> => {
      for (;;) {
        const answer = await throughLock(() => sendChange<Body>(path, change), false);

        if (answer.status === 409 && answer.body?.error === "admin_email_required") {
          await ask<void>((done) => ({ kind: "email", done }));

          return cancelledAnswer;
        }

        if (answer.status !== 403 || answer.body?.error !== "confirm_required") {
          return answer;
        }

        const { words = [] } = answer.body as { words?: string[] };
        const confirmed = (await ask<AdminAnswer>((done) => ({ kind: "confirm", change, words, done }))) as AdminAnswer<Body>;

        // The hours can end while the codes are typed: it is opened again, and the change asked anew
        if (confirmed.status !== 404 || !(await lockedState(path))) {
          return confirmed;
        }
      }
    },
    [ask, path, throughLock],
  );

  const admin = useMemo<Admin>(
    () => ({
      path,
      gate,
      get: (from, signal) => throughLock(() => sendRead(path, from, signal), false),
      poll: (from) => throughLock(() => sendRead(path, from), true),
      post: (to, body = {}) => send({ path: to, body }),
      upload: (to, file, options) => send({ path: to, body: file, ...options }),
    }),
    [path, gate, send, throughLock],
  );

  return (
    <AdminContext value={admin}>
      {children}
      {asked?.kind === "confirm" && <ConfirmChange adminPath={path} language={language} change={asked.change} words={asked.words} onDone={asked.done} />}
      {asked?.kind === "unlock" && <UnlockDialog state={asked.state} onDone={asked.done} />}
      {asked?.kind === "email" && <EmailFirst adminPath={path} language={language} onDone={asked.done} />}
    </AdminContext>
  );
}
