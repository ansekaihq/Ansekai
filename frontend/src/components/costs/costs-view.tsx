"use client";

import { useEffect, useMemo, useRef, useState } from "react";
import { flushSync } from "react-dom";

import { Empty } from "@/components/ui/empty";
import { costOf, dated, factsOf, letterOf, monthName, monthOnly, services, sumOf, usd, type Costs, type CostsGame, type ServiceId } from "@/lib/costs";
import { toneOf } from "@/lib/format";

import styles from "./costs.module.css";
import { CostsIcon } from "./costs-icon";
import { CostsPicker } from "./costs-picker";
import { CostsPlot } from "./costs-plot";

const everyone = "all"; // The choice of all games, no id of a game looks like it
const few = 6;

function Badge({ game }: { game: CostsGame }) {
  return (
    <span className={styles.badge} data-badge style={{ background: toneOf(game.name) }}>
      {letterOf(game.name)}
    </span>
  );
}

function place(game: CostsGame, silent: string[]) {
  return game.deleted ? "Deleted" : silent.includes(game.region) ? `${game.region} doesn't answer` : game.region || "This server";
}

// What one game used, a card for each service: the cost first, then what it was for and its price
function GameUse({ game }: { game: CostsGame }) {
  const used = services.filter((service) => game.services[service.id]).sort((one, other) => costOf(game, other.id) - costOf(game, one.id));

  if (used.length === 0) {
    return (
      <Empty card icon={<path d="M4 20V10M10 20V4M16 20v-7M22 20H2" />} title="Nothing used">
        {game.name} used nothing in this month that costs something.
      </Empty>
    );
  }

  return (
    <div className={styles.uses}>
      {used.map((service, index) => {
        const cost = costOf(game, service.id);
        const share = game.dollars > 0 ? (cost / game.dollars) * 100 : 0;

        return (
          <section key={service.id} className={styles.use} style={{ "--c": service.color, "--i": index } as React.CSSProperties}>
            <header>
              <span className={styles.mark}>
                <CostsIcon name={service.id} size={22} />
              </span>
              <div>
                <h3>{service.name}</h3>
                <small>{service.id === "mixed" ? "From before they were counted apart" : `${share > 0 && share < 1 ? "Less than 1" : Math.round(share)}% of ${game.name}`}</small>
              </div>
              <strong>{usd(cost)}</strong>
            </header>
            <div className={styles.share}>
              <i style={{ width: `${share}%` }} />
            </div>
            <dl>
              {factsOf(game.services, service.id).map((fact) => (
                <div key={fact.what}>
                  <dt>{fact.what}</dt>
                  <dd>
                    <b>{fact.free ? "Free" : usd(fact.dollars)}</b>
                    <span>{fact.used}</span>
                    <small>{fact.price}</small>
                  </dd>
                </div>
              ))}
            </dl>
          </section>
        );
      })}
    </div>
  );
}

// What the games of an account cost in a month: day by day, by service and by game. With an only one it stands in the settings of that game
export function CostsView({ initial, only }: { initial: Costs; only?: string }) {
  const [given, setGiven] = useState(initial);
  const [costs, setCosts] = useState(initial);
  const [loading, setLoading] = useState(false);
  const [problem, setProblem] = useState<string | null>(null);
  const [picked, setPicked] = useState(everyone);
  const [more, setMore] = useState(false);
  const [home, setHome] = useState<string | null>(null); // The row a badge just flew back to, it stands still
  const [off, setOff] = useState<ReadonlySet<ServiceId>>(new Set());
  const asked = useRef(0);
  const below = useRef<HTMLElement>(null);
  const flight = useRef<{ stop: () => void } | null>(null);

  // The page stays alive behind the others: who comes back over the menu brings new numbers and sees those
  if (given !== initial) {
    setGiven(initial);
    setCosts(initial);
    setPicked(everyone);
    setHome(null);
    setProblem(null);
  }

  const who = only ?? picked;
  const game = costs.games.find((one) => one.id === who);
  const list = services.filter((service) => service.id !== "mixed" || costs.games.some((one) => costOf(one, "mixed") > 0));
  const total = (one: CostsGame) => sumOf(list.filter((service) => !off.has(service.id)).map((service) => costOf(one, service.id)));
  const chosen = useMemo(() => costs.games.filter((one) => who === everyone || one.id === who), [costs, who]);
  const sum = sumOf(chosen.map(total));
  const undated = sumOf(
    chosen.map((one) =>
      sumOf(list.filter((service) => !off.has(service.id)).map((service) => {
        const index = dated.indexOf(service);

        return Math.max(costOf(one, service.id) - (index < 0 ? 0 : sumOf(one.days.map((day) => day[index + 1]))), 0);
      })),
    ),
  );

  const rows = useMemo(() => {
    const days = Array.from({ length: costs.today ?? costs.days }, () => dated.map(() => 0));

    for (const one of chosen) {
      for (const [day, ...dollars] of one.days) {
        dated.forEach((service, index) => {
          if (days[day - 1] && !off.has(service.id)) {
            days[day - 1][index] += dollars[index];
          }
        });
      }
    }

    return days;
  }, [chosen, costs, off]);

  const sorted = [...costs.games].sort((one, other) => total(other) - total(one));
  const most = Math.max(...sorted.map(total), 0.0001);
  const rest = sorted.slice(few);
  const estimate = costs.estimatedDollars === null ? null : costs.dollars > 0 ? (sum * costs.estimatedDollars) / costs.dollars : 0;
  const left = costs.plan ? costs.plan.creditDollars - costs.plan.usedDollars : 0;

  useEffect(() => () => flight.current?.stop(), []);

  async function look(month: string) {
    const turn = ++asked.current;

    setLoading(true);
    setProblem(null);

    const response = await fetch(`/api/costs?month=${month}`, { cache: "no-store" }).catch(() => null);
    const next = response?.ok ? ((await response.json().catch(() => null)) as Costs | null) : null;

    // Only the last month that was asked for counts
    if (turn !== asked.current) {
      return;
    }

    setLoading(false);

    if (!next) {
      setProblem(response?.status === 429 ? "That was a lot at once. Try again in a minute." : "Can't reach the server. Try again in a moment.");
      return;
    }

    flight.current?.stop();
    setHome(null);
    setCosts(next);

    setPicked((now) => (next.games.some((one) => one.id === now) ? now : everyone));

    // What is left on may not be there in this month, an empty chart says nothing
    setOff((now) => (dated.every((service) => now.has(service.id)) && !next.games.some((one) => costOf(one, "mixed") > 0) ? new Set() : now));
  }

  function toggle(service: ServiceId) {
    const next = new Set(off);

    // One always stays, an empty chart says nothing
    if (!next.delete(service) && list.length - next.size > 1) {
      next.add(service);
    }

    setOff(next);
  }

  // The badge of the row that was pressed flies to the heading as one piece, and back to its row. It is a copy that lies over the page:
  // its end is where the real one stands without any movement, so nothing jumps when they change places
  function change(next: string) {
    const area = below.current;

    if (next === who || !area) {
      return;
    }

    flight.current?.stop();

    const forth = next !== everyone;
    const swap = () => {
      const held = area.contains(document.activeElement);

      flushSync(() => {
        setPicked(next);
        setHome(forth ? null : who);

        if (!forth && rest.some((one) => one.id === who)) {
          setMore(true);
        }
      });

      // The button that was pressed is gone, its way back takes the focus
      if (held) {
        area.querySelector<HTMLElement>(forth ? "h2 button" : `[data-row="${who}"]`)?.focus({ preventScroll: true });
      }
    };

    if (matchMedia("(prefers-reduced-motion: reduce)").matches) {
      swap();
      return;
    }

    const badge = (id: string) => area.querySelector<HTMLElement>(id === everyone ? "h2 [data-badge]" : `[data-row="${id}"] [data-badge]`);
    const start = badge(forth && who === everyone ? next : everyone);
    const from = start?.getBoundingClientRect();
    const scrolled = { x: scrollX, y: scrollY };
    const fade = area.animate([{ opacity: 1 }, { opacity: 0 }], { duration: 110, easing: "ease-out", fill: "forwards" });
    let copy: HTMLElement | null = null;
    let done = false;

    if (start && from) {
      copy = start.cloneNode(true) as HTMLElement;
      copy.dataset.flying = "";
      copy.style.left = `${from.left + scrolled.x}px`;
      copy.style.top = `${from.top + scrolled.y}px`;
      document.body.append(copy);
      start.style.visibility = "hidden";
    }

    const land = () => {
      if (!done) {
        done = true;
        copy?.remove();
        area.querySelectorAll<HTMLElement>("[data-badge]").forEach((one) => (one.style.visibility = ""));
        delete area.dataset.calm;
        flight.current = null;
      }
    };
    const mine = {
      stop: () => {
        land();
        fade.cancel();
      },
    };

    flight.current = mine;
    fade.finished.then(
      () => {
        if (flight.current !== mine) {
          return;
        }

        area.dataset.calm = "";
        swap();
        fade.cancel();

        const top = area.getBoundingClientRect().top;

        if (top < 12) {
          scrollTo({ top: scrollY + top - 12, behavior: "instant" });
        }

        const end = badge(forth ? everyone : who);
        const to = end?.getBoundingClientRect();

        delete area.dataset.calm;

        if (!copy || !from || !end || !to) {
          land();
          return;
        }

        const x = from.left + scrolled.x - to.left - scrollX;
        const y = from.top + scrolled.y - to.top - scrollY;

        end.style.visibility = "hidden";
        copy.style.left = `${to.left + scrollX}px`;
        copy.style.top = `${to.top + scrollY}px`;
        copy
          .animate([{ transform: `translate(${x}px, ${y}px)` }, { transform: "translate(0, 0)" }], { duration: Math.min(520, 300 + Math.hypot(x, y) * 0.35), easing: "cubic-bezier(0.3, 0.7, 0.2, 1)" })
          .finished.then(land, land);
      },
      () => undefined,
    );
  }

  const heading = game ? `Day by day, for ${game.name}.` : only ? "Day by day, for this game." : "Day by day, for all of your games.";

  return (
    <div className={styles.costs} aria-busy={loading}>
      <div className={styles.head}>
        {only ? (
          <p>{heading}</p>
        ) : (
          <div>
            <h1>Costs</h1>
            <p>{heading}</p>
          </div>
        )}
        <div className={styles.pickers} data-alone={only !== undefined}>
          {!only && (
            <CostsPicker
              label="Game"
              value={who}
              find="Find a game"
              choices={[
                { id: everyone, name: "All games", badge: { text: `${costs.games.length}`, tone: "var(--tint)" }, aside: usd(costs.dollars) },
                ...[...costs.games].sort((one, other) => other.dollars - one.dollars).map((one) => ({ id: one.id, name: one.name, badge: { text: letterOf(one.name), tone: toneOf(one.name) }, aside: usd(one.dollars) })),
              ]}
              onPick={change}
            >
              {game && (
                <span className={styles.badge} data-tiny style={{ background: toneOf(game.name) }}>
                  {letterOf(game.name)}
                </span>
              )}
              <span className={styles.name}>{game?.name ?? "All games"}</span>
            </CostsPicker>
          )}
          <CostsPicker label="Month" value={costs.month} choices={costs.months.map((month) => ({ id: month, name: monthName(month) }))} onPick={(month) => month !== costs.month && look(month)}>
            <span className={styles.long}>{monthName(costs.month)}</span>
            <span className={styles.short}>{monthName(costs.month, "short")}</span>
          </CostsPicker>
        </div>
      </div>

      {problem && (
        <p className={styles.note} role="alert">
          {problem}
        </p>
      )}
      {costs.silent.length > 0 && (
        <p className={styles.note} role="status">
          <span>
            {new Intl.ListFormat("en").format(costs.silent.map((region) => region || "A region"))} {costs.silent.length > 1 ? "don't" : "doesn't"} answer right now, so what the games there cost is missing here.
          </span>
          <button type="button" disabled={loading} onClick={() => look(costs.month)}>
            Try again
          </button>
        </p>
      )}

      <div className={styles.top}>
        <CostsPlot month={costs.month} days={costs.days} today={costs.today} rows={rows} sum={sum} estimate={estimate} />
        <aside className={styles.side}>
          <section className={styles.card} data-tight>
            <h3>Services</h3>
            <div className={styles.services}>
              {list.map((service) => (
                <button key={service.id} type="button" aria-pressed={!off.has(service.id)} onClick={() => toggle(service.id)}>
                  <i style={{ background: service.color }} />
                  {service.name}
                  <span>{usd(sumOf(chosen.map((one) => costOf(one, service.id))))}</span>
                </button>
              ))}
            </div>
          </section>
          {costs.plan && (
            <section className={styles.card} data-tight>
              <p className={styles.soft}>{left < 0 ? `Above the ${usd(costs.plan.creditDollars)} in your plan` : `Left of the ${usd(costs.plan.creditDollars)} in your plan`}</p>
              <p className={styles.left}>{usd(Math.abs(left))}</p>
              <div className={styles.meter}>
                <i style={{ width: `${costs.plan.creditDollars > 0 ? Math.min((costs.plan.usedDollars / costs.plan.creditDollars) * 100, 100) : 100}%` }} />
              </div>
              {only && <p className={styles.soft}>All of your games share it.</p>}
              {costs.plan.freeDollars > 0 && <p className={styles.soft}>{usd(costs.plan.freeDollars)} from before payments were on is free.</p>}
            </section>
          )}
          {costs.free && (
            <section className={styles.card} data-tight>
              <h3>Free for now</h3>
              <p className={styles.soft}>Payments are off, so nothing of this is charged. It shows what it would cost.</p>
            </section>
          )}
        </aside>
      </div>

      {undated >= 0.01 && (
        <p className={styles.note}>
          {usd(undated)} of {monthOnly(costs.month)} has no day in the chart, it was used before we started to count day by day.
        </p>
      )}

      <section ref={below} className={styles.bottom}>
        <h2>
          {game && !only && (
            <button key="back" className={styles.back} type="button" aria-label="Back to all games" onClick={() => change(everyone)}>
              <CostsIcon name="back" />
            </button>
          )}
          {game && <Badge key={game.id} game={game} />}
          <span key="words">{game ? `What ${game.name} used` : only ? "What this game used" : "By game"}</span>
        </h2>

        {game ? (
          <GameUse key={`${game.id} ${costs.month}`} game={game} />
        ) : only || sorted.length === 0 ? (
          <Empty card icon={<path d="M4 20V10M10 20V4M16 20v-7M22 20H2" />} title={only ? "Nothing used" : "No games yet"}>
            {only ? `This game used nothing in ${monthName(costs.month)}.` : "Once your games run, you see here what each of them costs."}
          </Empty>
        ) : (
          <>
            <ul className={styles.games}>
              {(more ? sorted : sorted.slice(0, few)).map((one, index) => (
                <li key={one.id} data-home={home === one.id} style={{ "--i": index < few ? index : index - few } as React.CSSProperties}>
                  <button type="button" data-row={one.id} onClick={() => change(one.id)}>
                    <Badge game={one} />
                    <span className={styles.who}>
                      {one.name}
                      <small>{place(one, costs.silent)}</small>
                    </span>
                    <span className={styles.room}>
                      <span className={styles.split} style={{ width: `${(total(one) / most) * 100}%` }}>
                        {list.map((service) => costOf(one, service.id) > 0 && !off.has(service.id) && <i key={service.id} style={{ background: service.color, flexGrow: (costOf(one, service.id) / total(one)) * 100 }} />)}
                      </span>
                    </span>
                    <b>{usd(total(one))}</b>
                  </button>
                </li>
              ))}
            </ul>
            {rest.length > 0 && (
              <button className={styles.more} type="button" onClick={() => setMore(!more)}>
                {more ? "Show fewer" : `Show ${rest.length} more, ${usd(sumOf(rest.map(total)))} together`}
              </button>
            )}
          </>
        )}
      </section>
    </div>
  );
}
