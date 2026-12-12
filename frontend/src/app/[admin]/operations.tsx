"use client";

import Link from "next/link";
import { useCallback, useEffect, useState } from "react";

import { Segmented } from "@/components/ui/segmented";
import type { Dictionary, Language } from "@/lib/i18n";

import adminStyles from "./admin.module.css";
import styles from "./incidents.module.css";

type Words = Dictionary["admin"]["operationWords"];
type Kind = "npm" | "godot_assetlib" | "godot_store" | "unity";

type Listing = { id: string; name: string; kind: Kind; url: string; github: string; version: string; latest: string; problem: string; checkedAt: string; behindSince: string };

type Server = {
  id: string;
  name: string;
  provider: string;
  region: string;
  address: string;
  monthlyCost: number;
  currency: string;
  renewsOn: string;
  panelUrl: string;
  notes: string;
  awsRegion: string;
  awsMonth?: number;
};

type Costs = { configured: boolean; checkedAt: string; problem: string; currency: string; month: number; lastMonth: number; days: { day: string; amount: number }[]; regions: { region: string; month: number }[] };

type Overview = { listings: Listing[]; behind: number; servers: Server[]; costs: Costs };

type ListingDraft = { id: string | null; name: string; kind: Kind; url: string; github: string; version: string };
type ServerDraft = Omit<Server, "id" | "monthlyCost" | "awsMonth"> & { id: string | null; monthlyCost: string };

const kinds: Kind[] = ["npm", "godot_assetlib", "godot_store", "unity"];
const emptyListing = (): ListingDraft => ({ id: null, name: "", kind: "npm", url: "", github: "", version: "" });
const emptyServer = (): ServerDraft => ({ id: null, name: "", provider: "", region: "", address: "", monthlyCost: "0", currency: "USD", renewsOn: "", panelUrl: "", notes: "", awsRegion: "" });

function load(adminPath: string) {
  return fetch("/api/admin/operations", { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" }).then((response) => (response.ok ? (response.json() as Promise<Overview>) : null));
}

// On every page of the admin side: a store that shows an older SDK than GitHub
export function StoresBehind({ words, adminPath }: { words: Words; adminPath: string }) {
  const [behind, setBehind] = useState(0);

  useEffect(() => {
    void load(adminPath)
      .then((body) => setBehind(body?.behind ?? 0))
      .catch(() => setBehind(0));
  }, [adminPath]);

  if (!behind) {
    return null;
  }

  return (
    <p className={adminStyles.note} role="status">
      <Link href={`/${adminPath}/operations`}>{words.behindBanner.replace("{count}", String(behind))}</Link>
    </p>
  );
}

// The stores the SDKs are on against GitHub, what AWS costs and every server the admin pays for
export function Operations({ adminPath, words, language }: { adminPath: string; words: Words; language: Language }) {
  const [overview, setOverview] = useState<Overview | null>(null);
  const [listing, setListing] = useState<ListingDraft>(emptyListing);
  const [server, setServer] = useState<ServerDraft>(emptyServer);
  const [busy, setBusy] = useState(false);
  const [problem, setProblem] = useState<{ part: "stores" | "servers"; text: string } | null>(null);

  const refresh = useCallback(async () => {
    const body = await load(adminPath);

    if (!body) {
      throw new Error("Loading failed");
    }

    setOverview(body);
  }, [adminPath]);

  useEffect(() => {
    const first = window.setTimeout(() => void refresh().catch(() => setProblem({ part: "stores", text: words.errors.load ?? "" })), 0);

    return () => window.clearTimeout(first);
  }, [refresh, words]);

  async function send(part: "stores" | "servers", path: string, body: object) {
    setBusy(true);
    setProblem(null);

    try {
      const response = await fetch(`/api/admin/operations/${path}`, {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify(body),
      });
      const answer = (await response.json().catch(() => null)) as (Overview & { error?: string }) | null;

      if (!response.ok || !answer) {
        setProblem({ part, text: words.errors[answer?.error ?? ""] ?? words.errors.failed ?? "" });
        return false;
      }

      setOverview(answer);
      return true;
    } catch {
      setProblem({ part, text: words.errors.failed ?? "" });
      return false;
    } finally {
      setBusy(false);
    }
  }

  async function saveListing() {
    const { id, ...fields } = listing;

    if (await send("stores", "listings", { ...(id ? { id } : {}), ...fields })) {
      setListing(emptyListing());
    }
  }

  async function saveServer() {
    const { id, monthlyCost, ...fields } = server;

    if (await send("servers", "servers", { ...(id ? { id } : {}), ...fields, monthlyCost: Number(monthlyCost.replace(",", ".")) })) {
      setServer(emptyServer());
    }
  }

  const locale = language === "tr" ? "tr-TR" : "en-US";
  const money = (amount: number, currency: string) => new Intl.NumberFormat(locale, { style: "currency", currency }).format(amount);
  const when = (iso: string) => (iso ? new Date(iso).toLocaleString(locale, { day: "numeric", month: "short", hour: "2-digit", minute: "2-digit" }) : words.never);
  const costs = overview?.costs;
  const lastDay = costs?.days.at(-1);

  // What the servers cost a month in each currency, AWS as much as it went this month
  const totals = new Map<string, number>();

  for (const item of overview?.servers ?? []) {
    totals.set(item.currency, (totals.get(item.currency) ?? 0) + item.monthlyCost);
  }

  if (costs?.configured && costs.month > 0) {
    totals.set(costs.currency, (totals.get(costs.currency) ?? 0) + costs.month);
  }

  return (
    <>
      <section className={styles.card}>
        <h2>{words.stores}</h2>
        <p className={styles.hint}>{words.storesText}</p>

        {overview?.listings.length === 0 && <p className={styles.hint}>{words.noListings}</p>}

        <ul className={styles.list}>
          {overview?.listings.map((item) => (
            <li key={item.id} className={styles.item}>
              <div className={styles.head}>
                <span className={styles.kind}>{words.kinds[item.kind]}</span>
                {item.behindSince ? (
                  <span className={styles.kind} data-kind="outage">
                    {words.behind}
                  </span>
                ) : item.version && item.latest ? (
                  <span className={styles.kind} data-kind="notice">
                    {words.upToDate}
                  </span>
                ) : null}
              </div>

              <b>
                <a href={item.url} target="_blank" rel="noreferrer">
                  {item.name}
                </a>
              </b>
              <p>
                {words.shows} {item.version || "—"} · {words.latest} {item.latest || "—"} ({item.github})
              </p>
              {item.problem && <p className={styles.problem}>{item.problem}</p>}
              <small>
                {words.checked} {when(item.checkedAt)}
              </small>

              <div className={styles.actions}>
                <button
                  className={styles.plain}
                  type="button"
                  onClick={() => setListing({ id: item.id, name: item.name, kind: item.kind, url: item.url, github: item.github, version: item.kind === "unity" ? item.version : "" })}
                >
                  {words.edit}
                </button>
                <button className={styles.danger} type="button" disabled={busy} onClick={() => void send("stores", "listings/delete", { id: item.id })}>
                  {words.remove}
                </button>
              </div>
            </li>
          ))}
        </ul>

        <h2>{listing.id ? words.editListing : words.newListing}</h2>

        <Segmented label={words.store} value={listing.kind} options={kinds.map((id) => ({ id, label: words.kinds[id] }))} onChange={(kind) => setListing({ ...listing, kind })} />

        <div className={styles.row}>
          <label className={styles.field}>
            <span>{words.name}</span>
            <input value={listing.name} maxLength={100} placeholder="Ansekai for Godot" onChange={(event) => setListing({ ...listing, name: event.target.value })} />
          </label>

          <label className={styles.field}>
            <span>{words.url}</span>
            <input value={listing.url} maxLength={500} placeholder={words.urlExamples[listing.kind]} onChange={(event) => setListing({ ...listing, url: event.target.value })} />
          </label>

          <label className={styles.field}>
            <span>{words.github}</span>
            <input value={listing.github} maxLength={200} placeholder="ansekaihq/Ansekai-Godot" onChange={(event) => setListing({ ...listing, github: event.target.value })} />
          </label>
        </div>

        {listing.kind === "unity" && (
          <label className={styles.field}>
            <span>{words.version}</span>
            <input value={listing.version} maxLength={40} placeholder="1.1.0" onChange={(event) => setListing({ ...listing, version: event.target.value })} />
          </label>
        )}
        {listing.kind === "unity" && <p className={styles.hint}>{words.unityHint}</p>}

        <div className={styles.actions}>
          <button className="button" type="button" disabled={busy} onClick={() => void saveListing()}>
            {listing.id ? words.save : words.add}
          </button>
          {listing.id && (
            <button className={styles.plain} type="button" onClick={() => setListing(emptyListing())}>
              {words.cancel}
            </button>
          )}
          <button className={styles.plain} type="button" disabled={busy} onClick={() => void send("stores", "check", {})}>
            {words.checkNow}
          </button>
          {problem?.part === "stores" && (
            <span className={styles.problem} role="alert">
              {problem.text}
            </span>
          )}
        </div>
      </section>

      <section className={styles.card}>
        <h2>{words.costs}</h2>

        {costs && !costs.configured && <p className={styles.hint}>{words.costsOff}</p>}

        {costs?.configured && (
          <>
            <div className={styles.row}>
              <div className={styles.item}>
                <small>{words.thisMonth}</small>
                <b>{money(costs.month, costs.currency)}</b>
              </div>
              <div className={styles.item}>
                <small>{words.lastMonth}</small>
                <b>{money(costs.lastMonth, costs.currency)}</b>
              </div>
              <div className={styles.item}>
                <small>{lastDay ? new Date(`${lastDay.day}T00:00:00Z`).toLocaleDateString(locale, { day: "numeric", month: "short", timeZone: "UTC" }) : words.lastDay}</small>
                <b>{money(lastDay?.amount ?? 0, costs.currency)}</b>
              </div>
            </div>

            {costs.regions.length > 0 && (
              <p className={styles.hint}>{costs.regions.map((region) => `${region.region}: ${money(region.month, costs.currency)}`).join(" · ")}</p>
            )}
            {costs.problem && <p className={styles.problem}>{costs.problem}</p>}
            <small className={styles.hint}>
              {words.checked} {when(costs.checkedAt)} · {words.costsText}
            </small>
          </>
        )}
      </section>

      <section className={styles.card}>
        <h2>{words.servers}</h2>

        {overview?.servers.length === 0 && <p className={styles.hint}>{words.noServers}</p>}
        {totals.size > 0 && (
          <p className={styles.hint}>
            {words.total}: {[...totals].map(([currency, amount]) => money(amount, currency)).join(" + ")}
          </p>
        )}

        <ul className={styles.list}>
          {overview?.servers.map((item) => (
            <li key={item.id} className={styles.item}>
              <div className={styles.head}>
                <span className={styles.kind}>{item.provider}</span>
                {item.region && <span className={styles.kind}>{item.region}</span>}
                {item.awsRegion && <span className={styles.kind}>EC2 · {item.awsRegion}</span>}
              </div>

              <b>{item.name}</b>
              <p>
                {item.monthlyCost > 0 && `${money(item.monthlyCost, item.currency)} ${words.perMonth}`}
                {item.awsMonth !== undefined && `${item.monthlyCost > 0 ? " · " : ""}${words.awsThisMonth} ${money(item.awsMonth, costs?.currency ?? "USD")}`}
              </p>
              {item.notes && <p>{item.notes}</p>}
              <small>
                {[item.address, item.renewsOn && `${words.renews} ${item.renewsOn}`].filter(Boolean).join(" · ")}
                {item.panelUrl && (
                  <>
                    {" · "}
                    <a href={item.panelUrl} target="_blank" rel="noreferrer">
                      {words.panel}
                    </a>
                  </>
                )}
              </small>

              <div className={styles.actions}>
                <button className={styles.plain} type="button" onClick={() => setServer({ ...item, monthlyCost: String(item.monthlyCost) })}>
                  {words.edit}
                </button>
                <button className={styles.danger} type="button" disabled={busy} onClick={() => void send("servers", "servers/delete", { id: item.id })}>
                  {words.remove}
                </button>
              </div>
            </li>
          ))}
        </ul>

        <h2>{server.id ? words.editServer : words.newServer}</h2>

        <div className={styles.row}>
          <label className={styles.field}>
            <span>{words.name}</span>
            <input value={server.name} maxLength={100} placeholder="fra-1" onChange={(event) => setServer({ ...server, name: event.target.value })} />
          </label>
          <label className={styles.field}>
            <span>{words.provider}</span>
            <input value={server.provider} maxLength={60} placeholder="AWS, Hetzner, DigitalOcean" onChange={(event) => setServer({ ...server, provider: event.target.value })} />
          </label>
          <label className={styles.field}>
            <span>{words.region}</span>
            <input value={server.region} maxLength={60} placeholder="Frankfurt" onChange={(event) => setServer({ ...server, region: event.target.value })} />
          </label>
        </div>

        <div className={styles.row}>
          <label className={styles.field}>
            <span>{words.monthlyCost}</span>
            <input value={server.monthlyCost} inputMode="decimal" onChange={(event) => setServer({ ...server, monthlyCost: event.target.value })} />
          </label>
          <label className={styles.field}>
            <span>{words.currency}</span>
            <input value={server.currency} maxLength={3} placeholder="USD" onChange={(event) => setServer({ ...server, currency: event.target.value.toUpperCase() })} />
          </label>
          <label className={styles.field}>
            <span>{words.renewsOn}</span>
            <input type="date" value={server.renewsOn} onChange={(event) => setServer({ ...server, renewsOn: event.target.value })} />
          </label>
        </div>

        <div className={styles.row}>
          <label className={styles.field}>
            <span>{words.address}</span>
            <input value={server.address} maxLength={200} placeholder="203.0.113.10" onChange={(event) => setServer({ ...server, address: event.target.value })} />
          </label>
          <label className={styles.field}>
            <span>{words.panelUrl}</span>
            <input value={server.panelUrl} maxLength={500} placeholder="https://" onChange={(event) => setServer({ ...server, panelUrl: event.target.value })} />
          </label>
          <label className={styles.field}>
            <span>{words.awsRegion}</span>
            <input value={server.awsRegion} maxLength={30} placeholder="eu-central-1" onChange={(event) => setServer({ ...server, awsRegion: event.target.value })} />
          </label>
        </div>

        <label className={styles.field}>
          <span>{words.notes}</span>
          <textarea value={server.notes} maxLength={2000} rows={2} onChange={(event) => setServer({ ...server, notes: event.target.value })} />
        </label>
        <p className={styles.hint}>{words.awsRegionHint}</p>

        <div className={styles.actions}>
          <button className="button" type="button" disabled={busy} onClick={() => void saveServer()}>
            {server.id ? words.save : words.add}
          </button>
          {server.id && (
            <button className={styles.plain} type="button" onClick={() => setServer(emptyServer())}>
              {words.cancel}
            </button>
          )}
          {problem?.part === "servers" && (
            <span className={styles.problem} role="alert">
              {problem.text}
            </span>
          )}
        </div>
      </section>
    </>
  );
}
