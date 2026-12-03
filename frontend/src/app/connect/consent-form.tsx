"use client";

import { useState, type ReactNode } from "react";

import type { OAuthRequest } from "@/lib/auth";
import type { Dictionary } from "@/lib/i18n";
import { knownApp } from "@/lib/known-apps";

import styles from "./connect.module.css";

type Words = Dictionary["connect"];

// Scopes shown together, in the order the user reads them
const groups: { id: string; icon: ReactNode; scopes: string[] }[] = [
  {
    id: "games",
    icon: <path d="M6 9h4M8 7v4M15 10h.01M18 8h.01M7 4h10a5 5 0 0 1 5 5v2a5 5 0 0 1-8.6 3.5L12 13l-1.4 1.5A5 5 0 0 1 2 11V9a5 5 0 0 1 5-5Z" />,
    scopes: ["games:read", "games:write"],
  },
  { id: "code", icon: <path d="m8 7-5 5 5 5M16 7l5 5-5 5M14 4l-4 16" />, scopes: ["code:read", "code:write", "code:publish", "code:delete"] },
  {
    id: "data",
    icon: <path d="M4 6c0-1.7 3.6-3 8-3s8 1.3 8 3-3.6 3-8 3-8-1.3-8-3Zm0 0v12c0 1.7 3.6 3 8 3s8-1.3 8-3V6M4 12c0 1.7 3.6 3 8 3s8-1.3 8-3" />,
    scopes: ["data:read", "data:write"],
  },
  { id: "players", icon: <path d="M16 20v-1a4 4 0 0 0-4-4H6a4 4 0 0 0-4 4v1M9 11a4 4 0 1 0 0-8 4 4 0 0 0 0 8ZM22 20v-1a4 4 0 0 0-3-3.9M16 3.1a4 4 0 0 1 0 7.8" />, scopes: ["players:read", "players:write"] },
  { id: "insights", icon: <path d="M3 3v18h18M7 15l4-4 3 3 5-6" />, scopes: ["metrics:read", "logs:read"] },
];

// What can change a live game or its players, the page marks these
const changing = new Set(["games:write", "code:publish", "code:delete", "data:write", "players:write"]);

// "Claude Code (ansekai-dev)" reads as the app and, smaller, the name it was given here
function splitName(name: string) {
  const match = /^(.*?)\s*\(([^)]+)\)\s*$/.exec(name);

  return match ? { main: match[1], tag: match[2] } : { main: name, tag: "" };
}

function AppMark({ name, logo }: { name: string; logo: string }) {
  const known = knownApp(name);

  if (logo) {
    return (
      <span className={styles.tile}>
        {/* eslint-disable-next-line @next/next/no-img-element -- the address is the program's own, the optimizer would fetch any site */}
        <img src={logo} alt="" width={44} height={44} referrerPolicy="no-referrer" />
      </span>
    );
  }

  if (known) {
    return (
      <span className={styles.tile} style={{ background: known.color }}>
        <svg viewBox="0 0 24 24" width={34} height={34} fill="#fff" aria-hidden="true">
          <path d={known.path} />
        </svg>
      </span>
    );
  }

  return <span className={`${styles.tile} ${styles.letter}`}>{name.trim().slice(0, 1).toUpperCase() || "?"}</span>;
}

// Every scope the program asked for starts on, or what the user gave it the last time
export function ConsentForm({ request, detail, words }: { request: string; detail: OAuthRequest; words: Words }) {
  const previous = detail.previous;
  const [scopes, setScopes] = useState<string[]>(() => {
    const kept = previous ? detail.scopes.filter((scope) => previous.scopes.includes(scope)) : [];

    return kept.length > 0 ? kept : detail.scopes;
  });
  const [every, setEvery] = useState(!previous?.games);
  const [games, setGames] = useState<string[]>(previous?.games ?? []);
  const [pending, setPending] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const { main, tag } = splitName(detail.client.name);
  const asked = groups.map((group) => ({ ...group, scopes: group.scopes.filter((scope) => detail.scopes.includes(scope)) })).filter((group) => group.scopes.length > 0);

  function toggle(list: string[], item: string) {
    return list.includes(item) ? list.filter((value) => value !== item) : [...list, item];
  }

  // The program gets its code or its refusal on its own address, which may be an app on this machine
  async function decide(allow: boolean) {
    if (allow && scopes.length === 0) {
      setError(words.pickScope);
      return;
    }

    if (allow && !every && games.length === 0) {
      setError(words.pickGame);
      return;
    }

    setPending(true);
    setError(null);

    try {
      const response = await fetch(allow ? "/api/oauth/approve" : "/api/oauth/deny", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify(allow ? { request, scopes, games: every ? "all" : games } : { request }),
      });
      const answer = (await response.json().catch(() => null)) as { redirect?: string } | null;

      if (response.ok && answer?.redirect) {
        window.location.assign(answer.redirect);
        return;
      }
    } catch {}

    setError(words.failed);
    setPending(false);
  }

  return (
    <section className={styles.card}>
      <div className={styles.bridge} aria-hidden="true">
        <AppMark name={main} logo={detail.client.logo} />
        <span className={styles.wire}>
          <span className={styles.lock}>
            <svg viewBox="0 0 24 24" width={14} height={14} fill="none" stroke="currentColor" strokeWidth={2.4} strokeLinecap="round" strokeLinejoin="round">
              <path d="M7 11V8a5 5 0 0 1 10 0v3M5 11h14v10H5z" />
            </svg>
          </span>
        </span>
        <span className={`${styles.tile} ${styles.ansekai}`}>
          <svg viewBox="0 0 24 24" width={34} height={34} fill="none">
            <path d="M4.5 19.5 12 4.5l7.5 15" stroke="#5b4bff" strokeWidth={4} strokeLinecap="round" strokeLinejoin="round" />
          </svg>
        </span>
      </div>

      <h1 className={styles.title}>{words.title.split("{app}").flatMap((part, index) => (index === 0 ? [part] : [<b key={index}>{main}</b>, part]))}</h1>

      <div className={styles.chips}>
        {tag && <span className={styles.chip}>{tag}</span>}
        <span className={styles.chip}>{words.returns.replace("{host}", detail.client.redirectHost)}</span>
      </div>

      <p className={styles.lead}>{words.lead}</p>

      <div className={styles.account}>
        <span className={styles.avatar}>{(detail.user.name || detail.user.email).slice(0, 1).toUpperCase()}</span>
        <span>{words.signedAs.replace("{email}", detail.user.email)}</span>
      </div>

      <h2 className={styles.heading}>{words.scopesTitle}</h2>
      <div className={styles.groups}>
        {asked.map((group) => (
          <div key={group.id} className={styles.group}>
            <div className={styles.groupHead}>
              <svg viewBox="0 0 24 24" width={18} height={18} fill="none" stroke="currentColor" strokeWidth={2} strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
                {group.icon}
              </svg>
              {words.groups[group.id]}
            </div>
            {group.scopes.map((scope) => (
              <label key={scope} className={styles.scope}>
                <span className={styles.scopeText}>
                  {words.scopes[scope] ?? scope}
                  {changing.has(scope) && <em className={styles.changes}>{words.changes}</em>}
                </span>
                <input type="checkbox" role="switch" className={styles.switch} checked={scopes.includes(scope)} onChange={() => setScopes(toggle(scopes, scope))} disabled={pending} />
              </label>
            ))}
          </div>
        ))}
      </div>

      <h2 className={styles.heading}>{words.gamesTitle}</h2>
      {detail.games.length === 0 ? (
        <p className={styles.meta}>{words.noGames}</p>
      ) : (
        <>
          <div className={styles.segments} role="radiogroup" aria-label={words.gamesTitle}>
            <button type="button" role="radio" aria-checked={every} className={every ? styles.segmentOn : styles.segment} onClick={() => setEvery(true)} disabled={pending}>
              {words.allGames}
            </button>
            <button type="button" role="radio" aria-checked={!every} className={!every ? styles.segmentOn : styles.segment} onClick={() => setEvery(false)} disabled={pending}>
              {words.someGames}
            </button>
          </div>
          {!every && (
            <div className={styles.gameChips}>
              {detail.games.map((game) => (
                <button
                  key={game.id}
                  type="button"
                  aria-pressed={games.includes(game.id)}
                  className={games.includes(game.id) ? styles.gameOn : styles.game}
                  onClick={() => setGames(toggle(games, game.id))}
                  disabled={pending}
                >
                  {game.name}
                </button>
              ))}
            </div>
          )}
        </>
      )}

      <p className={styles.warning}>
        <svg viewBox="0 0 24 24" width={16} height={16} fill="none" stroke="currentColor" strokeWidth={2} strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
          <path d="M12 3 4 6v6c0 4.5 3.4 8.3 8 9 4.6-.7 8-4.5 8-9V6l-8-3Z" />
        </svg>
        {words.unverified}
      </p>
      {error && <p className={styles.problem}>{error}</p>}

      <div className={styles.actions}>
        <button type="button" className={styles.quiet} onClick={() => decide(false)} disabled={pending}>
          {words.deny}
        </button>
        <button type="button" className={styles.primary} onClick={() => decide(true)} disabled={pending}>
          {pending ? words.working : words.allow}
        </button>
      </div>
    </section>
  );
}
