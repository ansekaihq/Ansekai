"use client";

import { useCallback, useEffect, useState } from "react";

import { ConfirmDialog } from "@/components/ui/confirm-dialog";
import type { dictionaries } from "@/lib/i18n";

import styles from "./admin.module.css";

type Words = (typeof dictionaries)["en"]["admin"];
type Environment = "sandbox" | "production";

// A plan and interval with the price of Paddle it is sold for, and the same price without its trial
type Place = { plan: string; interval: string; id: string; again: string };

type Offer = { id: string; name: string; cents: number; currency: string; interval: string; frequency: number; trial: { interval: string; frequency: number } | null };

type Prices = { environment: Environment; fromEnv: boolean; places: Place[]; available: Offer[]; keys: boolean };

async function readPrices(adminPath: string, environment: Environment) {
  try {
    const response = await fetch(`/api/admin/payments/prices?environment=${environment}`, { headers: { "X-Ansekai-Admin": adminPath }, cache: "no-store" });

    return response.ok ? ((await response.json()) as Prices) : null;
  } catch {
    return null;
  }
}

// The prices each plan is sold for, picked from the prices of Paddle instead of typed: the server asks Paddle about each before it keeps them
export function AdminPrices({ words, adminPath, running, onSaved }: { words: Words; adminPath: string; running: Environment; onSaved: (payments: unknown) => void }) {
  const [environment, setEnvironment] = useState<Environment>(running);
  const [prices, setPrices] = useState<Prices | null>(null);
  const [places, setPlaces] = useState<Place[]>([]);
  const [asking, setAsking] = useState<"save" | "env" | null>(null);
  const [pending, setPending] = useState(false);
  const [message, setMessage] = useState<{ text: string; problem: boolean } | null>(null);

  // Shown as they come, a failure says Paddle couldn't be read
  const show = useCallback(
    (body: Prices | null) => {
      if (body) {
        setPrices(body);
        setPlaces(body.places);
      } else {
        setMessage({ text: words.pricesPaddle, problem: true });
      }
    },
    [words.pricesPaddle],
  );

  useEffect(() => {
    void readPrices(adminPath, environment).then(show);
  }, [adminPath, environment, show]);

  function money(cents: number, currency: string) {
    return `${(cents / 100).toFixed(2)} ${currency}`;
  }

  function label(offer: Offer) {
    const trial = offer.trial ? ` · ${words.pricesTrial.replace("{length}", `${offer.trial.frequency} ${words.trialUnits[offer.trial.interval]?.[offer.trial.frequency === 1 ? 0 : 1] ?? offer.trial.interval}`)}` : "";

    return `${offer.name} · ${money(offer.cents, offer.currency)}${trial} · ${offer.id}`;
  }

  function change(index: number, field: "id" | "again", value: string) {
    setPlaces((known) => known.map((place, at) => (at === index ? { ...place, [field]: value, ...(field === "id" ? { again: "" } : {}) } : place)));
    setMessage(null);
  }

  async function save(sell: Place[] | null) {
    setPending(true);
    setMessage(null);

    try {
      const response = await fetch("/api/admin/payments", {
        method: "POST",
        headers: { "Content-Type": "application/json", "X-Ansekai-Admin": adminPath },
        body: JSON.stringify({ environment, sell }),
      });
      const body = (await response.json().catch(() => ({}))) as { error?: string; price?: string };

      if (response.ok) {
        onSaved(body);
        setMessage({ text: words.pricesSaved, problem: false });
        show(await readPrices(adminPath, environment));
      } else {
        const known: Record<string, string> = {
          price_not_sold: words.pricesNotSold,
          price_not_same: words.pricesNotSame,
          admin_email_required: words.paymentsNeedEmail,
          payments_not_configured: words.pricesNoKeys,
        };

        setMessage({ text: (known[body.error ?? ""] ?? words.failed).replace("{price}", body.price ?? ""), problem: true });
      }
    } catch {
      setMessage({ text: words.failed, problem: true });
    }

    setPending(false);
    setAsking(null);
  }

  const chosen = places.filter((place) => place.id !== "");
  const environmentName = environment === "production" ? words.pricesProduction : words.pricesSandbox;

  return (
    <div className={styles.group}>
      <h3 className={styles.subtitle}>{words.prices}</h3>
      <p className={styles.hint}>{words.pricesText}</p>

      <div className={styles.segmented} role="group" aria-label={words.prices}>
        {(["sandbox", "production"] as const).map((item) => (
          <button
            key={item}
            type="button"
            aria-pressed={environment === item}
            onClick={() => {
              setPrices(null);
              setMessage(null);
              setEnvironment(item);
            }}
          >
            {item === "production" ? words.pricesProduction : words.pricesSandbox}
          </button>
        ))}
      </div>

      {prices && <p className={styles.hint}>{!prices.keys ? words.pricesNoKeys : prices.fromEnv ? words.pricesFromEnv : words.pricesPicked}</p>}

      {prices?.keys &&
        places.map((place, index) => {
          const main = prices.available.find((offer) => offer.id === place.id);
          const fits = prices.available.filter((offer) => offer.interval === place.interval);
          const twins = fits.filter((offer) => offer.id !== place.id && offer.trial === null && main && offer.cents === main.cents && offer.currency === main.currency);
          const name = `${place.plan.charAt(0).toUpperCase() + place.plan.slice(1)} · ${words.priceIntervals[place.interval] ?? place.interval}`;

          return (
            <div className={styles.saveRow} key={`${place.plan}:${place.interval}`}>
              <label className={styles.field}>
                <span>{name}</span>
                <select value={place.id} onChange={(event) => change(index, "id", event.target.value)}>
                  <option value="">{words.pricesNone}</option>
                  {/* A price of the env file Paddle no longer lists as active still shows, so it isn't dropped unseen */}
                  {place.id && !main && <option value={place.id}>{place.id}</option>}
                  {fits.map((offer) => (
                    <option key={offer.id} value={offer.id}>
                      {label(offer)}
                    </option>
                  ))}
                </select>
              </label>
              {main?.trial && (
                <label className={styles.field}>
                  <span>{words.pricesWithout}</span>
                  <select value={place.again} onChange={(event) => change(index, "again", event.target.value)}>
                    <option value="">{words.pricesNoTwin}</option>
                    {place.again && !twins.some((offer) => offer.id === place.again) && <option value={place.again}>{place.again}</option>}
                    {twins.map((offer) => (
                      <option key={offer.id} value={offer.id}>
                        {label(offer)}
                      </option>
                    ))}
                  </select>
                </label>
              )}
            </div>
          );
        })}

      <div className={styles.saveRow}>
        <button className="button" type="button" disabled={pending || !prices?.keys || chosen.length === 0} onClick={() => setAsking("save")}>
          {words.pricesSave}
        </button>
        {prices && !prices.fromEnv && (
          <button className="button" type="button" disabled={pending} onClick={() => setAsking("env")}>
            {words.pricesUseEnv}
          </button>
        )}
        <span role={message?.problem ? "alert" : "status"} className={message?.problem ? styles.problem : undefined}>
          {message?.text ?? ""}
        </span>
      </div>

      {asking && (
        <ConfirmDialog
          title={asking === "save" ? words.pricesSave : words.pricesUseEnv}
          text={(asking === "save" ? words.pricesSaveText : words.pricesEnvText).replace("{environment}", environmentName)}
          action={asking === "save" ? words.pricesSave : words.pricesUseEnv}
          cancel={words.cancel}
          pending={pending}
          onClose={() => setAsking(null)}
          onConfirm={() => void save(asking === "save" ? chosen : null)}
        />
      )}
    </div>
  );
}
