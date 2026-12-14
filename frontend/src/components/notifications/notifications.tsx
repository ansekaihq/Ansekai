"use client";

import { useCallback, useEffect, useMemo, useRef, useState } from "react";

import styles from "./notifications.module.css";
import { SpendCurve, type Spend } from "./spend-curve";

type Channels = { email: boolean; telegram: boolean };
type Settings = Record<string, Channels & { cents?: number; curve?: number[] }>;
type Telegram = { available: boolean; linked: boolean; username: string };
type Notice = { id: string; title: string; text: string; solo?: boolean; setting?: "amount" | "curve" };

// Every notification there is, in groups; a new one is a line here and its event on the server
const groups: { id: string; title: string; notices: Notice[] }[] = [
  {
    id: "balance",
    title: "Balance and spending",
    notices: [
      { id: "balance_low", title: "Balance runs low", text: "What you added drops to an amount", setting: "amount" },
      { id: "spend_fast", title: "Spending passes your curve", text: "More than your curve allows by then", setting: "curve" },
      { id: "topup", title: "Balance added", text: "A payment reaches your balance" },
      { id: "regions_stopped", title: "More regions stop", text: "Solo reached where regions stop", solo: true },
      { id: "game_stopped", title: "The game stops", text: "Nothing new starts for lack of balance", solo: true },
    ],
  },
];

function MailIcon() {
  return (
    <svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      <rect x="3" y="5" width="18" height="14" rx="3" />
      <path d="m4 7 8 6 8-6" />
    </svg>
  );
}

function PlaneIcon() {
  return (
    <svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
      <path d="M21 4 3 11l6 2 2 6 3-4 5 4z" />
      <path d="m9 13 12-9" />
    </svg>
  );
}

// A small box with the icon of its channel, green while the notification goes there
function Toggle({ on, label, children, onFlip }: { on: boolean; label: string; children: React.ReactNode; onFlip: () => void }) {
  return (
    <button type="button" role="switch" aria-checked={on} aria-label={label} title={label} className={styles.toggle} onClick={onFlip}>
      {children}
    </button>
  );
}

// The button of a page and the drawer it opens: the notifications of the account without leaving the page.
// What changes saves by itself a moment later, Telegram links from here too
// On a card it is a row of the card, on a page a button of its own
export function Notifications({ solo, email, row = false }: { solo: boolean; email: string; row?: boolean }) {
  const [open, setOpen] = useState(false);
  const [settings, setSettings] = useState<Settings | null>(null);
  const [telegram, setTelegram] = useState<Telegram | null>(null);
  const [spend, setSpend] = useState<Spend | null>(null);
  const [query, setQuery] = useState("");
  const [folded, setFolded] = useState<string[]>([]);
  const [editing, setEditing] = useState<string | null>(null);
  const [amount, setAmount] = useState("");
  const [state, setState] = useState<"saved" | "saving" | "failed">("saved");
  const [linking, setLinking] = useState(false);
  const [closing, setClosing] = useState(false);
  const close = useRef<HTMLButtonElement>(null);
  const timer = useRef<number | undefined>(undefined);

  const loadTelegram = useCallback(async () => {
    const response = await fetch("/api/account/telegram", { cache: "no-store" }).catch(() => null);
    const body = response?.ok ? ((await response.json()) as Telegram) : null;

    setTelegram(body);
    return body;
  }, []);

  useEffect(() => {
    void (async () => {
      const [notices, month] = await Promise.all(["/api/account/notifications", "/api/billing/spend"].map((path) => fetch(path, { cache: "no-store" }).catch(() => null)));
      const body = notices?.ok ? ((await notices.json()) as { notifications: Settings }) : null;
      const read = month?.ok ? ((await month.json()) as Spend) : null;

      if (body) {
        setSettings({ ...body.notifications, spend_fast: { ...body.notifications.spend_fast, curve: read?.curve ?? body.notifications.spend_fast.curve } });
        setAmount(((body.notifications.balance_low.cents ?? 0) / 100).toFixed(2));
      }

      setSpend(read);
      await loadTelegram();
    })();
  }, [loadTelegram]);

  // The drawer slides out before it goes, as it came in
  const hide = useCallback(() => {
    setClosing(true);
    window.setTimeout(() => {
      setOpen(false);
      setClosing(false);
    }, 200);
  }, []);

  // Escape closes, the page under it doesn't scroll meanwhile
  useEffect(() => {
    if (!open) {
      return;
    }

    const key = (event: KeyboardEvent) => event.key === "Escape" && hide();
    const overflow = document.body.style.overflow;

    document.body.style.overflow = "hidden";
    document.addEventListener("keydown", key);
    close.current?.focus();

    return () => {
      document.body.style.overflow = overflow;
      document.removeEventListener("keydown", key);
    };
  }, [open, hide]);

  const shown = useMemo(() => {
    const words = query.trim().toLowerCase();

    return groups
      .map((group) => ({ ...group, notices: group.notices.filter((notice) => (solo || !notice.solo) && (!words || `${notice.title} ${notice.text}`.toLowerCase().includes(words))) }))
      .filter((group) => group.notices.length > 0);
  }, [query, solo]);

  // Every change saves a moment after the last one
  function change(next: Settings, cents = amount) {
    setSettings(next);
    setState("saving");
    window.clearTimeout(timer.current);
    timer.current = window.setTimeout(() => {
      const wanted = { ...next, balance_low: { ...next.balance_low, cents: Math.max(0, Math.round(Number(cents) * 100) || 0) } };

      void fetch("/api/account/notifications", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ notifications: wanted }) })
        .then((response) => setState(response.ok ? "saved" : "failed"))
        .catch(() => setState("failed"));
    }, 600);
  }

  function flip(ids: string[], channel: keyof Channels) {
    if (!settings) {
      return;
    }

    const on = !ids.every((id) => settings[id]?.[channel]);

    change(Object.fromEntries(Object.entries(settings).map(([id, value]) => [id, ids.includes(id) ? { ...value, [channel]: ids.length === 1 ? !value[channel] : on } : value])));
  }

  // Telegram opens with a code, the drawer looks again until the bot linked the chat
  async function link() {
    setLinking(true);

    const response = await fetch("/api/account/telegram/link", { method: "POST", headers: { "Content-Type": "application/json" }, body: "{}" }).catch(() => null);
    const body = (await response?.json().catch(() => null)) as { url?: string } | null;

    if (!body?.url) {
      setLinking(false);
      return;
    }

    window.open(body.url, "_blank", "noopener");

    const started = Date.now();
    const look = async () => {
      const now = await loadTelegram();

      if (now?.linked || Date.now() - started > 600_000) {
        setLinking(false);
        return;
      }

      window.setTimeout(() => void look(), 2000);
    };

    void look();
  }

  async function unlink() {
    await fetch("/api/account/telegram/unlink", { method: "POST", headers: { "Content-Type": "application/json" }, body: "{}" }).catch(() => null);
    await loadTelegram();
  }

  const telegramOn = Boolean(telegram?.available);
  const count = settings ? groups.flatMap((group) => group.notices).filter((notice) => (solo || !notice.solo) && (settings[notice.id]?.email || (telegram?.linked && settings[notice.id]?.telegram))).length : 0;

  return (
    <>
      {row ? (
        <button type="button" className={styles.summary} onClick={() => setOpen(true)} disabled={!settings}>
          <span>
            <svg width="17" height="17" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
              <path d="M6 8a6 6 0 1 1 12 0c0 7 3 8 3 8H3s3-1 3-8" />
              <path d="M10 20a2 2 0 0 0 4 0" />
            </svg>
            {settings ? (count === 0 ? "None on" : `${count} on`) : "Loading"}
          </span>
          <b>Manage</b>
        </button>
      ) : (
        <button type="button" className={styles.open} onClick={() => setOpen(true)} disabled={!settings}>
          <svg width="17" height="17" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
            <path d="M6 8a6 6 0 1 1 12 0c0 7 3 8 3 8H3s3-1 3-8" />
            <path d="M10 20a2 2 0 0 0 4 0" />
          </svg>
          Notifications
          {settings && <small>· {count} on</small>}
        </button>
      )}

      {open && settings && (
        <div className={styles.layer} data-closing={closing}>
          <div className={styles.scrim} onClick={hide} aria-hidden="true" />

          <aside className={styles.drawer} role="dialog" aria-modal="true" aria-labelledby="notifications-title">
            <header className={styles.head}>
              <h2 id="notifications-title">Notifications</h2>
              <button ref={close} type="button" className={styles.close} onClick={hide} aria-label="Close">
                <svg width="14" height="14" viewBox="0 0 24 24" stroke="currentColor" strokeWidth="2.6" strokeLinecap="round" aria-hidden="true">
                  <path d="M6 6l12 12M18 6 6 18" />
                </svg>
              </button>
            </header>

            <div className={styles.channels}>
              <div className={styles.channel} data-channel="email">
                <i>
                  <MailIcon />
                </i>
                <span>
                  Email
                  <small>{email || "No email yet"}</small>
                </span>
              </div>

              {telegramOn && (
                <div className={styles.channel} data-channel="telegram">
                  <i>
                    <PlaneIcon />
                  </i>
                  <span>
                    Telegram
                    <small>{telegram?.linked ? (telegram.username ? `@${telegram.username}` : "Linked") : linking ? "Press Start in Telegram" : "Not linked"}</small>
                  </span>
                  {telegram?.linked ? (
                    <button type="button" onClick={() => void unlink()}>
                      Unlink
                    </button>
                  ) : (
                    <button type="button" onClick={() => void link()} disabled={linking}>
                      {linking ? "Waiting" : "Link"}
                    </button>
                  )}
                </div>
              )}
            </div>

            <label className={styles.search}>
              <svg width="15" height="15" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2.4" strokeLinecap="round" aria-hidden="true">
                <circle cx="11" cy="11" r="7" />
                <path d="m20 20-4-4" />
              </svg>
              <input type="search" placeholder="Search notifications" value={query} onChange={(event) => setQuery(event.target.value)} />
            </label>

            <div className={styles.list}>
              {shown.map((group) => {
                const closed = folded.includes(group.id) && !query;
                const ids = group.notices.map((notice) => notice.id);

                return (
                  <section key={group.id} aria-label={group.title}>
                    <div className={styles.group}>
                      <button type="button" aria-expanded={!closed} onClick={() => setFolded((now) => (now.includes(group.id) ? now.filter((id) => id !== group.id) : [...now, group.id]))}>
                        <svg className={styles.fold} width="12" height="12" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="3" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
                          <path d="m6 9 6 6 6-6" />
                        </svg>
                        {group.title} · {group.notices.length}
                      </button>
                      <span className={styles.columns}>
                        <button type="button" title={`Email for all of ${group.title}`} onClick={() => flip(ids, "email")}>
                          <MailIcon />
                        </button>
                        {telegramOn && (
                          <button type="button" title={`Telegram for all of ${group.title}`} onClick={() => flip(ids, "telegram")}>
                            <PlaneIcon />
                          </button>
                        )}
                      </span>
                    </div>

                    {!closed &&
                      group.notices.map((notice) => (
                        <div key={notice.id}>
                          <div className={styles.row} data-open={editing === notice.id}>
                            <span className={styles.text}>
                              <b>{notice.title}</b>
                              <small>{notice.text}</small>
                            </span>

                            {notice.setting && (
                              <button type="button" className={styles.chip} aria-expanded={editing === notice.id} onClick={() => setEditing(editing === notice.id ? null : notice.id)}>
                                {notice.setting === "amount" ? `$${Number(amount || 0).toFixed(2)}` : "Curve"}
                              </button>
                            )}

                            <span className={styles.columns}>
                              <Toggle on={settings[notice.id].email} label={`Email: ${notice.title}`} onFlip={() => flip([notice.id], "email")}>
                                <MailIcon />
                              </Toggle>
                              {telegramOn && (
                                <Toggle on={settings[notice.id].telegram} label={`Telegram: ${notice.title}`} onFlip={() => flip([notice.id], "telegram")}>
                                  <PlaneIcon />
                                </Toggle>
                              )}
                            </span>
                          </div>

                          {editing === notice.id && notice.setting === "amount" && (
                            <label className={styles.edit}>
                              When what you added drops to
                              <span className={styles.money}>
                                $
                                <input
                                  type="number"
                                  inputMode="decimal"
                                  min="0"
                                  step="1"
                                  value={amount}
                                  onChange={(event) => {
                                    setAmount(event.target.value);
                                    change(settings, event.target.value);
                                  }}
                                />
                              </span>
                            </label>
                          )}

                          {editing === notice.id && notice.setting === "curve" && spend && settings.spend_fast.curve && (
                            <div className={styles.edit}>
                              <SpendCurve spend={spend} curve={settings.spend_fast.curve} onChange={(curve) => change({ ...settings, spend_fast: { ...settings.spend_fast, curve } })} />
                            </div>
                          )}
                        </div>
                      ))}
                  </section>
                );
              })}

              {shown.length === 0 && <p className={styles.empty}>No notification matches.</p>}
            </div>

            <footer className={styles.foot} data-state={state} role="status">
              <i aria-hidden="true" />
              {state === "saving" ? "Saving..." : state === "failed" ? "Couldn't save, check the amount" : "Saved as you change them"}
            </footer>
          </aside>
        </div>
      )}
    </>
  );
}
