"use client";

import { useEffect, useLayoutEffect, useRef, useState, type MouseEvent } from "react";

import { Logo } from "@/components/logo";
import { Arrow } from "@/components/ui/arrow";
import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import { MoreIcon } from "@/components/ui/more-icon";
import { Segmented } from "@/components/ui/segmented";
import { SideMenu } from "@/components/ui/side-menu";
import { SwitchRow } from "@/components/ui/switch";
import { toneOf } from "@/lib/format";
import { dictionaries, languages, type Dictionary, type Language } from "@/lib/i18n";
import { changedFrom, defaultContent, landingContent, sectionOrder, type LandingContent, type SectionId, type StoredContent } from "@/lib/landing";
import { plans } from "@/lib/site-data";
import type { AdminState, NetworkState, PeerTransport } from "@/lib/site-fetch";

import panel from "../dashboard/dashboard.module.css";
import game from "../dashboard/games/[gameId]/game.module.css";
import { DashboardNav } from "../dashboard/dashboard-nav";
import { SignOutButton } from "../dashboard/sign-out-button";
import { AdminEmail, AdminEmailMissing } from "./admin-email";
import { AdminHero } from "./admin-hero";
import { AdminLegal } from "./admin-legal";
import { AdminAlerts } from "./admin-alerts";
import { AdminMail } from "./admin-mail";
import { AdminMetrics } from "./admin-metrics";
import { AdminSecurity } from "./admin-security";
import { AdminPayments } from "./admin-payments";
import { Revenue } from "./revenue";
import { AdminRollout } from "./admin-rollout";
import { AddServer, DatabasePills, Rests, ScyllaLogin, useDatabases } from "./admin-servers";
import styles from "./admin.module.css";
import { DocsEditor } from "./docs-editor";
import { AdminPathContext, GamePicker } from "./game-picker";
import { Incidents } from "./incidents";
import { Jams } from "./jams";
import { Operations, StoresBehind } from "./operations";
import { PlanRequests } from "./plan-requests";
import { PreRegistrations } from "./pre-registrations";

type Tab = "setup" | "site" | "landing" | "docs" | "network" | "users" | "pre-registrations" | "plan-requests" | "mail" | "jams" | "incidents" | "operations" | "observe" | "stats";

type Observed = {
  server: { name: string; role: string; region: string; software: string; format: number; uptime: number };
  games: { active: number; pending: number; deleted: number; purged: number; held: number; homeNotTold: number };
  accounts: { total: number; suspended: number; banned: number };
  scylla: { enabled: boolean; connected: boolean; lastShared: number };
  members: {
    name: string;
    role: string;
    region: string;
    self: boolean;
    status: string;
    software: string;
    games: number;
    calls?: { total: number; failed: number; averageMs: number; inFlight: number; leftAlone: number; lastFailure: number };
  }[];
};

type Account = {
  id: string;
  email: string;
  displayName: string;
  username: string;
  plan: string;
  isAdmin: boolean;
  createdAt: string;
  status: "active" | "suspended" | "banned";
  statusUntil: string | null;
  statusReason: string;
  games: number;
  deletedGames: number;
  gift: { plan: string; endsAt: string } | null;
};

type AccountMenu = { account: Account; x: number; y: number };

const menuEdge = 8;

// The menu of a row, like the menu of a player in a game: it opens at the pointer and stays inside the window
function AccountActions({ menu, words, onClose, onGift, onCancelPlan, onHold, onLift }: {
  menu: AccountMenu;
  words: Words;
  onClose: () => void;
  onGift: (account: Account) => void;
  onCancelPlan: (account: Account) => void;
  onHold: (account: Account, status: "suspended" | "banned") => void;
  onLift: (account: Account) => void;
}) {
  const box = useRef<HTMLDivElement>(null);
  const { account } = menu;
  const held = account.status !== "active";

  useLayoutEffect(() => {
    const node = box.current;

    if (!node) {
      return;
    }

    const size = node.getBoundingClientRect();

    node.style.left = `${Math.max(menuEdge, Math.min(menu.x, window.innerWidth - size.width - menuEdge))}px`;
    node.style.top = `${Math.max(menuEdge, Math.min(menu.y, window.innerHeight - size.height - menuEdge))}px`;
    node.querySelector("button")?.focus({ preventScroll: true });
  }, [menu]);

  useEffect(() => {
    const close = (event: Event) => {
      if (!(event.target instanceof Node) || !box.current?.contains(event.target)) {
        onClose();
      }
    };
    const key = (event: KeyboardEvent) => event.key === "Escape" && onClose();

    window.addEventListener("pointerdown", close);
    window.addEventListener("scroll", close, true);
    window.addEventListener("resize", onClose);
    window.addEventListener("keydown", key);

    return () => {
      window.removeEventListener("pointerdown", close);
      window.removeEventListener("scroll", close, true);
      window.removeEventListener("resize", onClose);
      window.removeEventListener("keydown", key);
    };
  }, [onClose]);

  return (
    <div ref={box} className={game.rowActions} role="menu" aria-label={words.actionsFor.replace("{name}", account.displayName || account.username)} style={{ left: menu.x, top: menu.y }}>
      <button type="button" role="menuitem" onClick={() => (onClose(), onGift(account))}>
        {words.giftPlan}
      </button>
      {account.plan !== "solo" && (
        <button className={game.danger} type="button" role="menuitem" onClick={() => (onClose(), onCancelPlan(account))}>
          {words.cancelPlan}
        </button>
      )}
      <hr />
      <button
        type="button"
        role="menuitem"
        onClick={() => {
          onClose();
          void navigator.clipboard.writeText(account.id).catch(() => {});
        }}
      >
        {words.copyId}
      </button>
      {!account.isAdmin && !held && (
        <>
          <button type="button" role="menuitem" onClick={() => (onClose(), onHold(account, "suspended"))}>
            {words.suspend}
          </button>
          <button className={game.danger} type="button" role="menuitem" onClick={() => (onClose(), onHold(account, "banned"))}>
            {words.ban}
          </button>
        </>
      )}
      {held && (
        <button type="button" role="menuitem" onClick={() => (onClose(), onLift(account))}>
          {words.lift}
        </button>
      )}
    </div>
  );
}

type UserPage = { users: Account[]; total: number; perPage: number; stats?: { accounts: number; held: number; newThisWeek: number; games: number } };

const holdDays = [1, 7, 30, null] as const; // Null holds for good

// The first words of a section, so a closed row still tells what it holds
function previewOf(value: Json): string {
  if (typeof value === "string") {
    return value;
  }

  if (Array.isArray(value)) {
    return value.length > 0 ? previewOf(value[0]) : "";
  }

  if (typeof value === "object") {
    for (const inner of Object.values(value)) {
      const text = previewOf(inner);

      if (text) {
        return text;
      }
    }
  }

  return "";
}

type Words = Dictionary["admin"];

type Json = string | boolean | Json[] | { [key: string]: Json };

function labelOf(words: Words, key: string) {
  return words.fields[key] ?? key.replace(/([A-Z])/g, " $1").replace(/^./, (letter) => letter.toUpperCase());
}

// A new row of a list takes the shape of the first one, with every word empty
function blank(sample: Json): Json {
  if (typeof sample === "string") {
    return "";
  }

  if (typeof sample === "boolean") {
    return sample;
  }

  if (Array.isArray(sample)) {
    return [];
  }

  return Object.fromEntries(Object.entries(sample).map(([key, value]) => [key, blank(value)]));
}

// Draws an input for every word of a value, lists can grow and shrink
function Field({ name, value, words, onChange }: { name: string; value: Json; words: Words; onChange: (value: Json) => void }) {
  if (typeof value === "boolean") {
    return null;
  }

  if (typeof value === "string") {
    const long = value.length > 70 || value.includes("\n");

    return (
      <label className={`${styles.field} ${long ? styles.wide : ""}`}>
        <span>{labelOf(words, name)}</span>
        {long ? <textarea rows={3} value={value} onChange={(event) => onChange(event.target.value)} /> : <input value={value} onChange={(event) => onChange(event.target.value)} />}
      </label>
    );
  }

  // The games of the landing come from this server, not from a free list
  if (Array.isArray(value) && name === "games") {
    return (
      <GamePicker
        label={labelOf(words, name)}
        value={value as { name: string; genre: string }[]}
        words={{ genre: labelOf(words, "genre"), remove: words.remove, pickGame: words.pickGame, noGames: words.noGames }}
        onChange={onChange}
      />
    );
  }

  if (Array.isArray(value)) {
    const sample = value[0] ?? "";

    return (
      <fieldset className={styles.list}>
        <legend>{labelOf(words, name)}</legend>

        {value.map((item, index) => (
          <div key={index} className={typeof item === "string" ? styles.row : styles.item}>
            <Field name={typeof item === "string" ? `${index + 1}` : `${labelOf(words, name)} ${index + 1}`} value={item} words={words} onChange={(next) => onChange(value.map((old, position) => (position === index ? next : old)))} />
            <button className={styles.remove} type="button" aria-label={words.remove} title={words.remove} onClick={() => onChange(value.filter((_, position) => position !== index))}>
              ×
            </button>
          </div>
        ))}

        <button className={styles.add} type="button" onClick={() => onChange([...value, blank(sample)])}>
          + {words.add}
        </button>
      </fieldset>
    );
  }

  return (
    <div className={styles.group}>
      {name && <b>{labelOf(words, name)}</b>}
      {Object.entries(value).map(([key, inner]) => (
        <Field key={key} name={key} value={inner} words={words} onChange={(next) => onChange({ ...value, [key]: next })} />
      ))}
    </div>
  );
}

// Codes for new servers, and every member this server heard of with its databases
function Network({ network: first, adminPath, words, language }: { network: NetworkState; adminPath: string; words: Words; language: Language }) {
  const [network, setNetwork] = useState(first);
  const [now, setNow] = useState(() => Date.now());
  const { databases, again } = useDatabases(adminPath);

  // Gossip changes every second, the page asks again every few
  useEffect(() => {
    const timer = window.setInterval(async () => {
      try {
        const response = await fetch("/api/admin/network", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" });

        if (response.ok) {
          setNetwork((await response.json()) as NetworkState);
          setNow(Date.now());
        }
      } catch {
        // The last answer stays until the next one
      }
    }, 3000);

    return () => window.clearInterval(timer);
  }, [adminPath]);

  function ago(time: number) {
    const seconds = Math.max(0, Math.round((now - time) / 1000));
    const format = new Intl.RelativeTimeFormat(language, { numeric: "auto" });

    return seconds < 60 ? format.format(-seconds, "second") : seconds < 3600 ? format.format(-Math.round(seconds / 60), "minute") : format.format(-Math.round(seconds / 3600), "hour");
  }
  const [note, setNote] = useState<string | null>(null);
  const [asking, setAsking] = useState<{ kind: "remove" | "forget" | "end" | "renew"; name: string } | null>(null);

  // The rooms of a server that updates end sooner, the deadline only moves closer
  async function endUpdate(name: string, deadline: number) {
    setAsking(null);

    try {
      const response = await fetch("/api/admin/network/update", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ name, deadline }),
      });

      if (!response.ok) {
        setNote(words.failed);
      }
    } catch {
      setNote(words.failed);
    }
  }

  // The keys every server shares are made new, each node gets them at once
  async function renew() {
    setAsking(null);

    try {
      const response = await fetch("/api/admin/network/renew", { method: "POST", headers: { "X-Ansekai-Admin": adminPath } });

      setNote(response.ok ? words.renewed : words.failed);
    } catch {
      setNote(words.failed);
    }
  }

  // A node taken out never comes back under its name, the others get new keys that it never sees
  // A forgotten one leaves the same way, but its name stays free for a fresh install
  async function remove(name: string, forget: boolean) {
    setAsking(null);

    try {
      const response = await fetch("/api/admin/network/remove", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ name, forget }),
      });
      const body = (await response.json().catch(() => null)) as { error?: string; games?: number } | null;

      if (response.ok) {
        setNetwork({ ...network, members: network.members.filter((member) => member.name !== name) });
        setNote(forget ? words.forgotten : body?.games ? words.removedGames.replace("{count}", String(body.games)) : words.removed);
      } else if (body?.error === "member_has_games") {
        setNote(words.forgetHasGames.replace("{count}", String(body.games ?? 0)));
      } else {
        setNote(words.failed);
      }
    } catch {
      setNote(words.failed);
    }
  }

  // The main picks how members call each other, the nodes follow
  async function pickTransport(transport: PeerTransport) {
    const before = network.transport;

    setNetwork({ ...network, transport });

    try {
      const response = await fetch("/api/admin/network/transport", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ transport }),
      });

      if (!response.ok) {
        throw new Error(`Saving failed with ${response.status}`);
      }
    } catch {
      setNetwork((current) => ({ ...current, transport: before }));
      setNote(words.failed);
    }
  }

  function average(micros: number) {
    return micros >= 1000 ? `${(micros / 1000).toFixed(1)} ms` : `${micros} µs`;
  }

  return (
    <>
      <AddServer invites={network.invites} adminPath={adminPath} words={words} language={language} />

      <section className={styles.card}>
        <h2>{words.transport}</h2>
        <p className={styles.hint}>{words.transportText}</p>

        <div className={styles.transports} role="radiogroup" aria-label={words.transport}>
          {(["tcp", "quic", "http"] as const).map((transport) => {
            const counts = network.transports?.[transport];
            const [label, text] = words.transports[transport] ?? [transport, ""];

            return (
              <button key={transport} type="button" role="radio" aria-checked={network.transport === transport} onClick={() => network.transport !== transport && void pickTransport(transport)}>
                <b>{label}</b>
                <small>{text}</small>
                {counts && counts.calls > 0 && (
                  <small className={styles.transportCounts}>
                    {words.transportCalls.replace("{calls}", String(counts.calls)).replace("{average}", average(counts.averageUs))}
                    {counts.fellBack > 0 ? ` · ${words.transportFellBack.replace("{count}", String(counts.fellBack))}` : ""}
                  </small>
                )}
              </button>
            );
          })}
        </div>
        <p className={styles.hint}>{words.transportNodes}</p>
      </section>

      {network.format < network.newestFormat && (
        <p className={styles.behind} role="status">
          {words.behind
            .replace("{format}", String(network.format))
            .replace("{newest}", String(network.newestFormat))
            .replace(
              "{members}",
              network.members
                .filter((member) => (member.protocol?.[1] ?? 1) < network.newestFormat)
                .map((member) => member.name)
                .join(", "),
            )}
        </p>
      )}

      <section className={styles.membersCard}>
        <h2>{words.members}</h2>
        {note && (
          <p className={styles.hint} role="status">
            {note}
          </p>
        )}
        <ul className={styles.sections}>
          {network.members.map((member) => (
            <li key={member.name} className={`${styles.section} ${styles.member}`}>
              <div>
                <b>{member.name}</b>
                <small>
                  {member.region ? `${member.region} · ` : ""}
                  {member.name === network.name ? `${words.thisServer} · ` : ""}
                  {words.joined} {new Date(member.joinedAt).toLocaleDateString(language)}
                  {member.software ? ` · v${member.software}` : ""}
                  {member.name !== network.name && member.lastSeen > 0 ? ` · ${words.heard} ${ago(member.lastSeen)}` : ""}
                </small>
                <DatabasePills state={databases ? (databases.members[member.name] ?? null) : undefined} words={words} />
                <Rests member={member.name} state={databases?.members[member.name]} adminPath={adminPath} words={words} language={language} onLifted={again} />
                {member.status === "dead" && <small className={styles.problem}>{words.problem}</small>}
                {!member.signs && <small className={styles.updating}>{words.unsigned}</small>}
                {member.update && (
                  <small className={styles.updating}>
                    {words.updating
                      .replace("{rooms}", String(member.update.rooms))
                      .replace("{time}", new Date(member.update.deadline).toLocaleString(language, { dateStyle: "short", timeStyle: "short" }))}
                  </small>
                )}
              </div>
              <span className={styles.badges}>
                <span className={styles.health} data-status={member.status}>
                  {words.statuses[member.status] ?? member.status}
                </span>
                <span className={member.role === "main" ? styles.roleMain : styles.roleNode}>{words.roles[member.role] ?? member.role}</span>
                {member.update && member.update.deadline > now + 3600000 && (
                  <button className={styles.removeMember} type="button" onClick={() => void endUpdate(member.name, now + 3600000)}>
                    {words.endHour}
                  </button>
                )}
                {member.update && (
                  <button className={styles.removeMember} type="button" onClick={() => setAsking({ kind: "end", name: member.name })}>
                    {words.endNow}
                  </button>
                )}
                {member.name !== network.name && (
                  <button className={styles.removeMember} type="button" onClick={() => setAsking({ kind: "forget", name: member.name })}>
                    {words.forget}
                  </button>
                )}
                {member.name !== network.name && (
                  <button className={styles.removeMember} type="button" onClick={() => setAsking({ kind: "remove", name: member.name })}>
                    {words.remove}
                  </button>
                )}
              </span>
            </li>
          ))}
        </ul>
      </section>

      {network.members.length > 1 && (
        <section className={styles.card}>
          <h2>{words.renewHead}</h2>
          <p className={styles.hint}>{words.renewHint}</p>
          <div className={styles.saveRow}>
            <button className={styles.reset} type="button" onClick={() => setAsking({ kind: "renew", name: "" })}>
              {words.renew}
            </button>
          </div>
        </section>
      )}

      <ScyllaLogin databases={databases} adminPath={adminPath} words={words} onSaved={again} />

      <AdminRollout words={words} adminPath={adminPath} language={language} />

      {asking && (
        <ConfirmDialog
          title={{ remove: words.removeTitle, forget: words.forgetTitle, end: words.endNowTitle, renew: words.renewTitle }[asking.kind]}
          subject={asking.name || undefined}
          text={{ remove: words.removeText, forget: words.forgetText, end: words.endNowText, renew: words.renewText }[asking.kind]}
          action={{ remove: words.remove, forget: words.forget, end: words.endNow, renew: words.renew }[asking.kind]}
          cancel={words.cancel}
          onClose={() => setAsking(null)}
          onConfirm={() => void (asking.kind === "renew" ? renew() : asking.kind === "end" ? endUpdate(asking.name, Date.now()) : remove(asking.name, asking.kind === "forget"))}
        />
      )}
    </>
  );
}

// Every account with its games, the admin suspends or bans one for a while or for good
function Users({ adminPath, words, language }: { adminPath: string; words: Words; language: Language }) {
  const modal = useRef<HTMLDialogElement>(null);
  const [search, setSearch] = useState("");
  const [page, setPage] = useState(0);
  const [list, setList] = useState<UserPage | null>(null);
  const [version, setVersion] = useState(0);
  const [holding, setHolding] = useState<{ account: Account; status: "suspended" | "banned" } | null>(null);
  const [days, setDays] = useState<number | null>(7);
  const [reason, setReason] = useState("");
  const [failed, setFailed] = useState(false);
  const [cancelFailed, setCancelFailed] = useState(false);
  const [gifting, setGifting] = useState<Account | null>(null);
  const [giftPlanId, setGiftPlanId] = useState("studio");
  const [giftAmount, setGiftAmount] = useState(1);
  const [giftUnit, setGiftUnit] = useState<"month" | "year">("month");
  const [giftProblem, setGiftProblem] = useState("");
  const giftModal = useRef<HTMLDialogElement>(null);
  const [menu, setMenu] = useState<AccountMenu | null>(null);

  function openMenu(event: MouseEvent, account: Account) {
    event.preventDefault();
    event.stopPropagation();
    setMenu({ account, x: event.clientX, y: event.clientY });
  }

  useEffect(() => {
    const controller = new AbortController();
    const timer = window.setTimeout(() => {
      fetch(`/api/admin/users?${new URLSearchParams({ search, page: String(page) })}`, { headers: { "X-Ansekai-Admin": adminPath }, signal: controller.signal })
        .then((response) => (response.ok ? (response.json() as Promise<UserPage>) : null))
        .then((body) => body && setList(body))
        .catch(() => {});
    }, 200);

    return () => {
      window.clearTimeout(timer);
      controller.abort();
    };
  }, [adminPath, search, page, version]);

  async function change(account: Account, status: Account["status"], holdFor: number | null, why: string) {
    setFailed(false);

    try {
      const response = await fetch("/api/admin/users/hold", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ userId: account.id, status, days: holdFor, reason: why }),
      });

      if (!response.ok) {
        setFailed(true);
        return;
      }

      modal.current?.close();
      setVersion((known) => known + 1);
    } catch {
      setFailed(true);
    }
  }

  // The admin gives a paid plan for a number of months or years, it ends by itself
  async function giftPlan(account: Account) {
    setGiftProblem("");

    try {
      const response = await fetch("/api/admin/users/gift", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ userId: account.id, plan: giftPlanId, months: giftAmount * (giftUnit === "year" ? 12 : 1) }),
      });

      if (!response.ok) {
        const code = ((await response.json().catch(() => ({}))) as { error?: string }).error;

        setGiftProblem(code === "not_above" ? words.giftNotAbove : words.giftFailed);
        return;
      }

      giftModal.current?.close();
      setVersion((known) => known + 1);
    } catch {
      setGiftProblem(words.giftFailed);
    }
  }

  // The paid plan ends now: gifts end, a subscription is canceled at once, games above the free plan are stopped
  async function cancelPlan(account: Account) {
    if (!window.confirm(words.cancelPlanConfirm.replace("{name}", account.displayName || account.email))) {
      return;
    }

    setCancelFailed(false);

    try {
      const response = await fetch("/api/admin/users/cancel-plan", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ userId: account.id }),
      });

      setCancelFailed(!response.ok);
      setVersion((known) => known + 1);
    } catch {
      setCancelFailed(true);
    }
  }

  function startGift(account: Account) {
    setGifting(account);
    setGiftPlanId("studio");
    setGiftAmount(1);
    setGiftUnit("month");
    setGiftProblem("");
    giftModal.current?.showModal();
  }

  function startHold(account: Account, status: "suspended" | "banned") {
    setHolding({ account, status });
    setDays(status === "suspended" ? 7 : null);
    setReason("");
    setFailed(false);
    modal.current?.showModal();
  }

  const pages = list ? Math.max(1, Math.ceil(list.total / list.perPage)) : 1;
  const first = list && list.users.length > 0 ? page * list.perPage + 1 : 0;
  const last = list ? first + list.users.length - 1 : 0;
  const stats = list?.stats;

  return (
    <>
      <dl className={`${game.stats} ${game.statsFour}`}>
        {(
          [
            [stats?.accounts, words.statAccounts],
            [stats?.newThisWeek, words.statNew],
            [stats?.held, words.statHeld],
            [stats?.games, words.statGames],
          ] as const
        ).map(([value, label]) => (
          <div key={label}>
            <dd>{value ?? "–"}</dd>
            <dt>{label}</dt>
          </div>
        ))}
      </dl>

      <section className={game.card}>
        <div className={game.searchBox}>
          <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" aria-hidden="true">
            <circle cx="11" cy="11" r="7" />
            <path d="m20 20-3.5-3.5" />
          </svg>
          <input
            type="search"
            value={search}
            placeholder={words.searchUsers}
            aria-label={words.searchUsers}
            onChange={(event) => {
              setSearch(event.target.value);
              setPage(0);
            }}
          />
        </div>

        {cancelFailed && (
          <p className={game.error} role="alert">
            {words.cancelPlanFailed}
          </p>
        )}

        {!list && (
          <ul className={game.userList} aria-hidden="true">
            {Array.from({ length: 4 }, (_, index) => (
              <li key={index} className={game.skeleton} />
            ))}
          </ul>
        )}

        {list && list.users.length === 0 && <p className={game.none}>{words.noUsers}</p>}

        {list && list.users.length > 0 && (
          <>
            <ul className={game.userList} aria-label={words.users}>
              {list.users.map((account) => {
                const name = account.displayName || account.username;
                const held = account.status !== "active";

                return (
                  <li key={account.id} className={`${game.userRow} ${styles.accountRow}`} onContextMenu={(event) => openMenu(event, account)}>
                    <span className={game.avatar} style={{ background: toneOf(name) }} aria-hidden="true">
                      {name[0]?.toUpperCase()}
                    </span>

                    <span className={game.userMain}>
                      <b>
                        {name}
                        {account.isAdmin && <em className={styles.adminTag}>{words.adminTag}</em>}
                      </b>
                      <small>
                        {account.email || account.username} · {words.joinedOn.replace("{date}", new Date(account.createdAt).toLocaleDateString(language, { day: "numeric", month: "short", year: "numeric" }))}
                      </small>
                      {/* The end of a gift goes under the email, in the plan column it broke the row */}
                      {account.gift && (
                        <small className={styles.giftNote}>
                          {words.giftUntil.replace("{date}", new Date(account.gift.endsAt).toLocaleDateString(language, { day: "numeric", month: "short", year: "numeric" }))}
                        </small>
                      )}
                      {held && (
                        <small className={styles.holdNote}>
                          {account.statusUntil ? words.holdUntil.replace("{date}", new Date(account.statusUntil).toLocaleDateString(language)) : words.holdForGood}
                          {account.statusReason ? ` · ${account.statusReason}` : ""}
                        </small>
                      )}
                    </span>

                    {/* Deleted games only show on hover, the row stays one line */}
                    <span className={styles.gameCount} title={account.deletedGames > 0 ? words.deletedCount.replace("{count}", String(account.deletedGames)) : undefined}>
                      {account.games === 1 ? words.gameOne : words.gamesCount.replace("{count}", String(account.games))}
                    </span>

                    <span className={styles.planTag}>
                      {plans.find((plan) => plan.id === account.plan)?.name ?? account.plan}
                    </span>

                    <span className={`${game.status} ${held ? (account.status === "banned" ? styles.statusBanned : styles.statusHeld) : game.statusOn}`}>
                      <i aria-hidden="true" />
                      {words.userStatuses[account.status]}
                    </span>

                    <button className={game.rowMenu} type="button" aria-label={words.actionsFor.replace("{name}", name)} aria-haspopup="menu" onClick={(event) => openMenu(event, account)}>
                      <MoreIcon />
                    </button>
                  </li>
                );
              })}
            </ul>

            <div className={game.pager}>
              <span>{words.shown.replace("{first}", String(first)).replace("{last}", String(last)).replace("{total}", String(list.total))}</span>

              <div>
                <button type="button" aria-label={words.previous} disabled={page === 0} onClick={() => setPage(page - 1)}>
                  <Arrow />
                </button>
                <button type="button" aria-label={words.next} disabled={page + 1 >= pages} onClick={() => setPage(page + 1)}>
                  <Arrow to="right" />
                </button>
              </div>
            </div>
          </>
        )}
      </section>

      {menu && (
        <AccountActions
          menu={menu}
          words={words}
          onClose={() => setMenu(null)}
          onGift={startGift}
          onCancelPlan={(account) => void cancelPlan(account)}
          onHold={startHold}
          onLift={(account) => void change(account, "active", null, "")}
        />
      )}

      <dialog ref={giftModal} className={styles.holdModal} aria-labelledby="gift-title">
        {gifting && (
          <form
            onSubmit={(event) => {
              event.preventDefault();
              void giftPlan(gifting);
            }}
          >
            <h3 id="gift-title">{words.giftTitle.replace("{name}", gifting.displayName || gifting.email)}</h3>
            <p className={styles.hint}>{words.giftText}</p>

            <b>{words.planLabel}</b>
            <Segmented
              label={words.planLabel}
              value={giftPlanId}
              options={plans.filter((plan) => plan.id !== "solo").map((plan) => ({ id: plan.id, label: plan.name }))}
              onChange={setGiftPlanId}
            />

            <b>{words.giftLength}</b>
            <Segmented
              label={words.giftLength}
              value={giftUnit}
              options={[
                { id: "month", label: words.giftMonths },
                { id: "year", label: words.giftYears },
              ]}
              onChange={(value) => setGiftUnit(value === "year" ? "year" : "month")}
            />

            <label className={styles.field}>
              <span>{giftUnit === "year" ? words.giftYears : words.giftMonths}</span>
              <input
                type="number"
                min={1}
                max={giftUnit === "year" ? 10 : 120}
                value={giftAmount}
                onChange={(event) => setGiftAmount(Math.max(1, Math.min(giftUnit === "year" ? 10 : 120, Math.floor(Number(event.target.value)) || 1)))}
              />
            </label>

            {giftProblem && <p className={styles.problem}>{giftProblem}</p>}

            <div className={styles.saveRow}>
              <button className={styles.add} type="button" onClick={() => giftModal.current?.close()}>
                {words.cancel}
              </button>
              <button className="button" type="submit">
                {words.giftPlan}
              </button>
            </div>
          </form>
        )}
      </dialog>

      <dialog ref={modal} className={styles.holdModal} aria-labelledby="hold-title">
        {holding && (
          <form
            onSubmit={(event) => {
              event.preventDefault();
              void change(holding.account, holding.status, days, reason);
            }}
          >
            <h3 id="hold-title">{words.holdTitle[holding.status].replace("{name}", holding.account.displayName || holding.account.email)}</h3>
            <p className={styles.hint}>{words.holdText[holding.status]}</p>

            <b>{words.duration}</b>
            <Segmented
              label={words.duration}
              value={String(days)}
              options={holdDays.map((count) => ({
                id: String(count),
                label: count === null ? words.forGood : count === 1 ? words.oneDay : words.days.replace("{count}", String(count)),
              }))}
              onChange={(value) => setDays(value === "null" ? null : Number(value))}
            />

            <label className={styles.field}>
              <span>{words.reason}</span>
              <input value={reason} maxLength={300} onChange={(event) => setReason(event.target.value)} />
            </label>

            {failed && <p className={styles.problem}>{words.failed}</p>}

            <div className={styles.saveRow}>
              <button className={styles.add} type="button" onClick={() => modal.current?.close()}>
                {words.cancel}
              </button>
              <button className="button" type="submit">
                {holding.status === "banned" ? words.ban : words.suspend}
              </button>
            </div>
          </form>
        )}
      </dialog>
    </>
  );
}

// Numbers of this server and of every member, asked again every few seconds
function Observe({ adminPath, words, language }: { adminPath: string; words: Words; language: Language }) {
  const [seen, setSeen] = useState<Observed | null>(null);
  const [now, setNow] = useState(() => Date.now());

  useEffect(() => {
    let active = true;

    const load = () =>
      fetch("/api/admin/observe", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" })
        .then((response) => (response.ok ? (response.json() as Promise<Observed>) : null))
        .then((body) => {
          if (active && body) {
            setSeen(body);
            setNow(Date.now());
          }
        })
        .catch(() => {});

    void load();

    const timer = window.setInterval(() => void load(), 5000);

    return () => {
      active = false;
      window.clearInterval(timer);
    };
  }, [adminPath]);

  if (!seen) {
    return null;
  }

  const format = new Intl.RelativeTimeFormat(language, { numeric: "auto" });
  const ago = (time: number) => {
    const seconds = Math.max(0, Math.round((now - time) / 1000));

    return seconds < 60 ? format.format(-seconds, "second") : format.format(-Math.round(seconds / 60), "minute");
  };
  const uptime = seen.server.uptime < 3600 ? `${Math.floor(seen.server.uptime / 60)} min` : `${Math.floor(seen.server.uptime / 3600)} h ${Math.floor((seen.server.uptime % 3600) / 60)} min`;
  const numbers = (pairs: [number, string][]) =>
    pairs.map(([value, label]) => (
      <span key={label}>
        <b>{value}</b> {label}
      </span>
    ));

  return (
    <>
      <div className={styles.observeGrid}>
        <section className={styles.observeCard}>
          <h2>{words.thisServerCard}</h2>
          <p className={styles.observeBig}>v{seen.server.software}</p>
          <p className={styles.hint}>
            {words.roles[seen.server.role] ?? seen.server.role} · {seen.server.region} · {words.uptime.replace("{time}", uptime)} ·{" "}
            {words.format.replace("{format}", String(seen.server.format))}
          </p>
        </section>

        <section className={styles.observeCard}>
          <h2>{words.gamesCard}</h2>
          <div className={styles.observeNumbers}>
            {numbers([
              [seen.games.active, words.active],
              [seen.games.pending, words.pending],
              [seen.games.deleted, words.deleted],
              [seen.games.purged, words.purged],
              [seen.games.held, words.heldGames],
              [seen.games.homeNotTold, words.notTold],
            ])}
          </div>
        </section>

        <section className={styles.observeCard}>
          <h2>{words.accountsCard}</h2>
          <div className={styles.observeNumbers}>
            {numbers([
              [seen.accounts.total, words.total],
              [seen.accounts.suspended, words.suspendedCount],
              [seen.accounts.banned, words.bannedCount],
            ])}
          </div>
        </section>

        <section className={styles.observeCard}>
          <h2>{words.scyllaCard}</h2>
          {seen.scylla.enabled ? (
            <>
              <span className={styles.health} data-status={seen.scylla.connected ? "alive" : "dead"}>
                {seen.scylla.connected ? words.connected : words.notConnected}
              </span>
              {seen.scylla.lastShared > 0 && <p className={styles.hint}>{words.shared.replace("{time}", ago(seen.scylla.lastShared))}</p>}
            </>
          ) : (
            <p className={styles.hint}>{words.off}</p>
          )}
        </section>
      </div>

      <section className={styles.membersCard}>
        <h2>{words.members}</h2>
        <ul className={styles.sections}>
          {seen.members.map((member) => (
            <li key={member.name} className={`${styles.section} ${styles.member}`}>
              <div>
                <b>{member.name}</b>
                <small>
                  {member.region} · {words.gamesOn.replace("{count}", String(member.games))}
                  {member.software ? ` · v${member.software}` : ""}
                  {member.self ? ` · ${words.thisServer}` : ""}
                </small>
                {!member.self && (
                  <small>
                    {member.calls
                      ? words.callsOf
                          .replace("{calls}", String(member.calls.total))
                          .replace("{failed}", String(member.calls.failed))
                          .replace("{average}", String(member.calls.averageMs))
                      : words.noCalls}
                  </small>
                )}
                {member.calls && member.calls.leftAlone > 0 && (
                  <small className={styles.problem}>{words.leftAlone.replace("{seconds}", String(member.calls.leftAlone))}</small>
                )}
              </div>
              <span className={styles.badges}>
                <span className={styles.health} data-status={member.status}>
                  {words.statuses[member.status] ?? member.status}
                </span>
              </span>
            </li>
          ))}
        </ul>
      </section>
    </>
  );
}

export function AdminPanel({ state, tab, network }: { state: AdminState; tab: Tab; network?: NetworkState }) {
  const [settings, setSettings] = useState({ public: state.public, landing: state.landing, signIn: state.signIn, signUp: state.signUp, unlimited: state.unlimited ?? false, preRegistration: state.preRegistration ?? false, docsUrl: state.docsUrl ?? "", heartbeatUrl: state.heartbeatUrl ?? "", language: state.language });
  const [stored, setStored] = useState<StoredContent>((state.content ?? {}) as StoredContent);
  const [editing, setEditing] = useState<Language>(state.language);
  const [content, setContent] = useState<LandingContent>(() => landingContent(state.language, state.content));
  const [open, setOpen] = useState<SectionId | null>(null);
  const [server, setServer] = useState({ region: state.region, name: state.nodeName });
  const [status, setStatus] = useState<"saving" | "saved" | "failed" | null>(null);
  const [problem, setProblem] = useState<string | null>(null);
  const words = dictionaries[settings.language].admin;

  async function post(path: string, body: object) {
    setStatus("saving");

    try {
      const response = await fetch(`/api/admin/${path}`, {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": state.adminPath },
        body: JSON.stringify(body),
      });

      setStatus(response.ok ? "saved" : "failed");

      return response.ok;
    } catch {
      setStatus("failed");
      return false;
    }
  }

  function switchLanguage(language: Language) {
    setEditing(language);
    setContent(landingContent(language, stored));
    setStatus(null);
  }

  function changeSection(id: SectionId, value: Json) {
    setContent({ ...content, [id]: value } as LandingContent);
    setStatus(null);
  }

  // What the setup asked, the admin account stays as it is
  async function saveSetup() {
    setStatus("saving");
    setProblem(null);

    try {
      const response = await fetch("/api/admin/setup", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": state.adminPath },
        body: JSON.stringify({ language: settings.language, public: settings.public, landing: settings.landing, region: server.region, name: server.name }),
      });
      const body = (await response.json().catch(() => null)) as { error?: string } | null;

      setStatus(response.ok ? "saved" : "failed");
      setProblem(response.ok ? null : ((body?.error && words.setupErrors[body.error]) ?? null));
    } catch {
      setStatus("failed");
    }
  }

  async function saveContent() {
    const next = { ...stored, [editing]: changedFrom(defaultContent[editing], content) ?? {} };

    if (await post("content", { content: next })) {
      setStored(next);
    }
  }

  return (
    <div className={panel.page}>
      <header className={panel.header}>
        <Logo href="/dashboard" />
        <DashboardNav words={dictionaries[settings.language].dashboard} adminPath={state.adminPath} plans={!settings.unlimited} />
        <SignOutButton label={dictionaries[settings.language].dashboard.signOut} />
      </header>

      <main className={panel.main}>
        <div className={styles.shell}>
          <SideMenu
            label={words.title}
            back={{ href: "/dashboard", label: dictionaries[settings.language].dashboard.games }}
            groups={[
              {
                items: [
                  { href: `/${state.adminPath}`, icon: "site", label: words.site, exact: true },
                  { href: `/${state.adminPath}/setup`, icon: "setup", label: words.setup },
                  { href: `/${state.adminPath}/landing`, icon: "landing", label: words.landing },
                  { href: `/${state.adminPath}/docs`, icon: "docs", label: words.docs },
                ],
              },
              {
                label: words.serverGroup,
                items: [
                  { href: `/${state.adminPath}/network`, icon: "network", label: words.network },
                  { href: `/${state.adminPath}/users`, icon: "users", label: words.users },
                  { href: `/${state.adminPath}/pre-registrations`, icon: "waitlist", label: words.preRegistrations },
                  { href: `/${state.adminPath}/plan-requests`, icon: "requests", label: words.planRequests },
                  { href: `/${state.adminPath}/mail`, icon: "mail", label: words.mail },
                  { href: `/${state.adminPath}/jams`, icon: "jams", label: words.jams },
                  { href: `/${state.adminPath}/incidents`, icon: "incidents", label: words.incidents },
                  { href: `/${state.adminPath}/operations`, icon: "operations", label: words.operations },
                  { href: `/${state.adminPath}/observe`, icon: "observe", label: words.observe },
                  { href: `/${state.adminPath}/stats`, icon: "stats", label: words.stats },
                ],
              },
            ]}
          />

          <div className={styles.content}>
            <h1 className={styles.title}>{tab === "network" ? words.network : tab === "setup" ? words.setup : tab === "users" ? words.users : tab === "observe" ? words.observe : tab === "stats" ? words.stats : tab === "landing" ? words.landing : tab === "docs" ? words.docs : tab === "pre-registrations" ? words.preRegistrations : tab === "plan-requests" ? words.planRequests : tab === "mail" ? words.mail : tab === "jams" ? words.jams : tab === "incidents" ? words.incidents : tab === "operations" ? words.operations : words.site}</h1>
            <p className={styles.lead}>{tab === "network" ? words.networkText : tab === "setup" ? words.setupText : tab === "users" ? words.usersText : tab === "observe" ? words.observeText : tab === "stats" ? words.statsText : tab === "docs" ? words.docsText : tab === "pre-registrations" ? words.preRegistrationsText : tab === "plan-requests" ? words.planRequestsText : tab === "mail" ? words.mailText : tab === "jams" ? words.jamsText : tab === "incidents" ? words.incidentsText : tab === "operations" ? words.operationsText : words.text}</p>

            {tab !== "setup" && <AdminEmailMissing words={words} adminPath={state.adminPath} />}
            {tab !== "operations" && <StoresBehind words={words.operationWords} adminPath={state.adminPath} />}

            {tab === "docs" && <DocsEditor adminPath={state.adminPath} docsUrl={settings.docsUrl} words={words.docsWords} language={settings.language} />}
            {tab === "pre-registrations" && <PreRegistrations adminPath={state.adminPath} words={words.preWords} language={settings.language} open={settings.preRegistration} />}
            {tab === "plan-requests" && <PlanRequests adminPath={state.adminPath} words={words.planRequestWords} language={settings.language} open={state.planRequests ?? false} />}
            {tab === "mail" && <AdminMail adminPath={state.adminPath} words={words.mailWords} language={settings.language} />}
            {tab === "jams" && <Jams adminPath={state.adminPath} words={words.jamWords} language={settings.language} />}
            {tab === "incidents" && <Incidents adminPath={state.adminPath} words={words.incidentWords} language={settings.language} />}
            {tab === "operations" && <Revenue adminPath={state.adminPath} words={words.revenueWords} language={settings.language} />}
            {tab === "operations" && <Operations adminPath={state.adminPath} words={words.operationWords} language={settings.language} />}
            {tab === "users" && <Users adminPath={state.adminPath} words={words} language={settings.language} />}
            {tab === "observe" && <Observe adminPath={state.adminPath} words={words} language={settings.language} />}
            {tab === "stats" && <AdminMetrics adminPath={state.adminPath} words={words} language={settings.language} />}

            {tab === "setup" && <AdminEmail words={words} language={settings.language} />}
            {tab === "setup" && <AdminSecurity words={words} adminPath={state.adminPath} />}
            {tab === "setup" && <AdminAlerts words={words} adminPath={state.adminPath} />}
            {tab === "setup" && <AdminPayments words={words} adminPath={state.adminPath} />}
            {tab === "setup" && <AdminLegal words={words} adminPath={state.adminPath} initial={state.legal ?? {}} />}

            {tab === "setup" && (
              <section className={styles.card}>
                <div className={styles.inline}>
                  <b>{words.language}</b>
                  <Segmented label={words.language} value={settings.language} options={languages} onChange={(language) => setSettings({ ...settings, language })} />
                </div>

                <h2>{words.access}</h2>
                <Segmented
                  label={words.access}
                  value={settings.public ? "public" : "local"}
                  options={[
                    { id: "local", label: words.local },
                    { id: "public", label: words.public },
                  ]}
                  onChange={(value) => setSettings({ ...settings, public: value === "public" })}
                />
                <SwitchRow label={words.landingSwitch} checked={settings.landing} onChange={(checked) => setSettings({ ...settings, landing: checked })} />

                <label className={styles.field}>
                  <span>{words.region}</span>
                  <input value={server.region} maxLength={40} onChange={(event) => setServer({ ...server, region: event.target.value })} />
                  <small className={styles.hint}>{words.regionHint}</small>
                </label>

                <label className={styles.field}>
                  <span>{words.serverName}</span>
                  <input value={server.name} disabled={state.nameLocked} spellCheck={false} onChange={(event) => setServer({ ...server, name: event.target.value })} />
                  <small className={styles.hint}>{state.nameLocked ? words.nameLocked : words.serverNameHint}</small>
                </label>

                <div className={styles.address}>
                  <b>{words.role}</b>
                  <p className={styles.hint}>{words.roleMain}</p>
                </div>

                <div className={styles.saveRow}>
                  <button className="button" type="button" disabled={status === "saving"} onClick={() => void saveSetup()}>
                    {status === "saving" ? words.saving : words.save}
                  </button>
                  <span role="status">{status === "saved" ? words.saved : status === "failed" ? (problem ?? words.failed) : ""}</span>
                </div>
              </section>
            )}

            {tab === "network" && network && <Network network={network} adminPath={state.adminPath} words={words} language={settings.language} />}

            {tab === "site" && (
              <section className={styles.card}>
                {(
                  [
                    ["signIn", words.signIn, words.signInText],
                    ["signUp", words.signUp, words.signUpText],
                    ["preRegistration", words.preRegistration, words.preRegistrationText],
                    ["unlimited", words.unlimited, words.unlimitedText],
                  ] as const
                ).map(([key, label, text]) => (
                  <SwitchRow key={key} label={label} text={text} checked={settings[key]} onChange={(checked) => setSettings({ ...settings, [key]: checked })} />
                ))}

                <label className={styles.field}>
                  <span>{words.docsUrl}</span>
                  <input type="url" value={settings.docsUrl} maxLength={300} spellCheck={false} placeholder="https://docs.ansekai.app" onChange={(event) => setSettings({ ...settings, docsUrl: event.target.value.trim() })} />
                  <small className={styles.hint}>{words.docsUrlHint}</small>
                </label>

                <label className={styles.field}>
                  <span>{words.heartbeatUrl}</span>
                  <input type="url" value={settings.heartbeatUrl} maxLength={300} spellCheck={false} placeholder="https://hc-ping.com/…" onChange={(event) => setSettings({ ...settings, heartbeatUrl: event.target.value.trim() })} />
                  <small className={styles.hint}>{words.heartbeatUrlHint}</small>
                </label>

                <div className={styles.address}>
                  <b>{words.address}</b>
                  <code>/{state.adminPath}</code>
                </div>

                <div className={styles.saveRow}>
                  <button className="button" type="button" disabled={status === "saving"} onClick={() => void post("settings", settings)}>
                    {status === "saving" ? words.saving : words.save}
                  </button>
                  <span role="status">
                    {status === "saved" ? words.saved : status === "failed" ? words.failed : ""}
                  </span>
                </div>
              </section>
            )}

            {tab === "landing" && !settings.landing && <p className={styles.note}>{words.landingOff}</p>}

            {tab === "landing" && settings.landing && (
              <>
                <AdminHero adminPath={state.adminPath} words={words} language={settings.language} content={content.hero} />

                <div className={styles.toolbar}>
                  <div className={styles.inline}>
                    <b>{words.editing}</b>
                    <Segmented label={words.editing} value={editing} options={languages} onChange={switchLanguage} />
                  </div>

                  <span role="status">
                    {status === "saved" ? words.saved : status === "failed" ? words.failed : ""}
                  </span>

                  <button className="button" type="button" disabled={status === "saving"} onClick={() => void saveContent()}>
                    {status === "saving" ? words.saving : words.save}
                  </button>
                </div>

                <ol className={styles.sections}>
                  {sectionOrder.map((id) => {
                    const section = content[id];
                    const expanded = open === id;
                    const name = words.sections[id] ?? id;

                    return (
                      <li key={id} className={`${styles.section} ${expanded ? styles.opened : ""}`}>
                        <div className={styles.sectionHead}>
                          <button className={styles.expand} type="button" aria-expanded={expanded} onClick={() => setOpen(expanded ? null : id)}>
                            <b>{name}</b>
                            <small>{section.visible ? previewOf(section as unknown as Json) : words.hidden}</small>
                          </button>

                          <button
                            className={styles.toggle}
                            type="button"
                            role="switch"
                            aria-checked={section.visible}
                            aria-label={`${name}: ${words.visible}`}
                            title={section.visible ? words.visible : words.hidden}
                            onClick={() => changeSection(id, { ...section, visible: !section.visible } as Json)}
                          >
                            <i />
                          </button>
                        </div>

                        {expanded && (
                          <div className={styles.sectionBody}>
                            <AdminPathContext value={state.adminPath}>
                              <Field name="" value={section as unknown as Json} words={words} onChange={(value) => changeSection(id, value)} />
                            </AdminPathContext>
                            <button className={styles.reset} type="button" onClick={() => changeSection(id, { ...defaultContent[editing][id], visible: section.visible } as unknown as Json)}>
                              {words.reset}
                            </button>
                          </div>
                        )}
                      </li>
                    );
                  })}
                </ol>
              </>
            )}
          </div>
        </div>
      </main>
    </div>
  );
}
