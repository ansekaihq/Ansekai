"use client";

import Link from "next/link";
import { useRouter } from "next/navigation";
import { useEffect, useRef, useState, type CSSProperties, type ReactNode, type Ref } from "react";
import { flushSync } from "react-dom";

import { Arrow } from "@/components/ui/arrow";
import { Empty } from "@/components/ui/empty";
import { sceneOf, scenePicture, type JamScene } from "@/lib/jam-scenes";
import { dayText, endText, gains, type Jam, type Jams } from "@/lib/jams";

import { problemText } from "./ask";
import { JamJoin, type Arrival } from "./jam-join";
import styles from "./jams.module.css";

type JamsViewProps = {
  answer: Jams;
  plan: string; // The name of the plan of the account
  arrival: Arrival & { jam: string | null };
  lost: boolean; // The link they came with names a jam that isn't there
};

const pad = (
  <>
    <rect x="2.5" y="6.5" width="19" height="11" rx="5.5" />
    <path d="M6.5 12h4M8.5 10v4M15.2 13.4h.01M17.6 10.6h.01" />
  </>
);

// The page stays alive behind the others. Whoever comes back over a link sees what the server says now and nothing of the last visit
export function JamsView(props: JamsViewProps) {
  return <Screen key={useRouter().bfcacheId} {...props} />;
}

// The one to start with: a jam the account is in, or one it can join
function first(jams: Jam[]) {
  return (jams.find((jam) => jam.joined && jam.state !== "over") ?? jams.find((jam) => jam.state === "open") ?? jams[0])?.slug ?? null;
}

// The game jams an account can join and those it is in. One stands on the stage, the others wait below it as pictures
function Screen({ answer, plan, arrival, lost }: JamsViewProps) {
  const router = useRouter();
  const [jams, setJams] = useState(answer.jams);
  const [itch, setItch] = useState(answer.itch);
  const [picked, setPicked] = useState(arrival.jam ?? first(answer.jams));
  const [fresh, setFresh] = useState(""); // The jam that was joined just now
  const [turns, setTurns] = useState(0); // How often another jam came to the stage
  const name = useRef<HTMLHeadingElement>(null);
  // A way over itch.io that took too long comes back without its jam, so no jam can say what happened
  const astray = arrival.jam === null && arrival.itch !== null && arrival.itch !== "done" ? problemText({ error: arrival.itch, retryAfter: 0 }) : "";
  const holds = jams.some((jam) => jam.itch && jam.joined && jam.state !== "over");
  const jam = jams.find((item) => item.slug === picked) ?? jams[0];
  const others = jams.filter((item) => item !== jam);

  // What the link brought is on the page now. A reload would join again, and nobody needs the code in the address
  useEffect(() => {
    if (window.location.search) {
      window.history.replaceState(null, "", window.location.pathname);
    }
  }, []);

  // The picture that was pressed is gone, its jam stands above now
  useEffect(() => {
    if (turns > 0) {
      name.current?.focus();
    }
  }, [turns]);

  // Another jam comes to the stage: its picture grows out of its card, and the one before goes back into its own. How they move is in globals.css
  function bring(slug: string) {
    const change = () => {
      setPicked(slug);
      setTurns((count) => count + 1);
    };

    if (!document.startViewTransition || window.matchMedia("(prefers-reduced-motion: reduce)").matches) {
      change();
    } else {
      document.startViewTransition(() => flushSync(change));
    }
  }

  return (
    <div className={styles.jams}>
      {(lost || astray) && (
        <p className={styles.notice} role="alert">
          {astray || "There is no jam behind your link. Compare it with the one in the mail of the host."}
        </p>
      )}

      {!jam && (
        <Empty card icon={pad} title="No game jam right now" action={<Link href="/dashboard">Your games</Link>}>
          A jam that works with Ansekai shows up here. Who joins it gets one more game with higher limits, for free until the jam ends.
        </Empty>
      )}

      {jam && (
        <Stage key={jam.slug} jam={jam} plan={plan} answer={answer} fresh={fresh === jam.slug} name={name}>
          <JamJoin
            jam={jam}
            itch={itch}
            arrival={arrival.jam === jam.slug ? arrival : null}
            holds={holds}
            onItch={setItch}
            onJoined={(joined) => {
              setJams((list) => list.map((item) => (item.slug === jam.slug ? { ...item, joined } : item)));
              setFresh(jam.slug);
              router.refresh(); // The plan and the games have a place more now
            }}
          />
        </Stage>
      )}

      {others.length > 0 && (
        <ul className={styles.others} aria-label="Other jams">
          {others.map((item) => {
            const scene = sceneOf(item);

            return (
              <li key={item.slug}>
                <button
                  type="button"
                  style={{ "--deep": scene.deep, "--sky": scene.sky, ...moving(item) } as CSSProperties}
                  onClick={() => bring(item.slug)}
                >
                  <Place scene={scene} height={66} sizes="(max-width: 760px) 100vw, 36rem" />
                  <b>{item.name}</b>
                  <span>{stateText(item)}</span>
                </button>
              </li>
            );
          })}
        </ul>
      )}
    </div>
  );
}

// The name a jam keeps on its way between its card and the stage. It stands here because the styles of a module get names of their own
const moving = ({ slug }: Jam) => ({ viewTransitionName: `jam-${slug}`, viewTransitionClass: "jam" });

// The picture of a jam. A card and the stage take the same small file, so a jam that comes to the stage has its picture there at once
function Place({ scene, height, sizes }: { scene: JamScene; height: number; sizes: string }) {
  return (
    // eslint-disable-next-line @next/next/no-img-element -- It comes in its sizes already
    <img
      src={scenePicture(scene, "-small")}
      srcSet={`${scenePicture(scene, "-small")} 1280w, ${scenePicture(scene)} 2400w`}
      sizes={sizes}
      style={{ objectPosition: `${scene.middle}% ${height}%` }}
      alt=""
      width={2400}
      height={1347}
      decoding="async"
    />
  );
}

function stateText(jam: Jam) {
  if (jam.state === "over") {
    return "Over";
  }

  if (jam.joined) {
    return jam.joined.game ? `You are in with ${jam.joined.game.name}` : "You are in";
  }

  return jam.state === "open" ? `Until ${dayText(jam.endsAt)}` : jam.state === "full" ? "Full" : "Closed";
}

const shut = {
  full: "Every place in this jam is taken, so nobody else can join.",
  closed: "This jam doesn't take anybody new any more.",
  over: "This jam is over, so nobody can join it any more.",
};

type StageProps = {
  jam: Jam;
  plan: string;
  answer: Jams;
  fresh: boolean;
  name: Ref<HTMLHeadingElement>;
  children: ReactNode; // The way in, it only shows while there is one
};

// One jam: its place, its name, what it gives, and below that the one thing to do
function Stage({ jam, plan, answer, fresh, name, children }: StageProps) {
  const scene = sceneOf(jam);
  const more = answer.gameLimit !== null; // A plan without a limit has room for every game already
  const list = gains(jam.limits, answer.plan);
  const numbers = [
    ...(more ? [{ key: "game", value: "+1", what: "game", beside: `${plan} has ${answer.gameLimit}` }] : []),
    ...list.map((gain) => ({ key: gain.key, value: gain.value.toLocaleString("en-US"), what: gain.short, beside: `${plan} has ${gain.had.toLocaleString("en-US")}` })),
  ];

  return (
    <section className={styles.stage} style={{ "--deep": scene.deep, "--sky": scene.sky } as CSSProperties} aria-labelledby="jam-name">
      <div
        className={styles.picture}
        style={{ backgroundImage: `url(${scenePicture(scene, "-small")})`, backgroundPosition: `${scene.middle}% 62%`, ...moving(jam) } as CSSProperties}
      >
        <Place scene={scene} height={62} sizes="(max-width: 1200px) 100vw, 72rem" />
      </div>

      <div style={{ viewTransitionName: "jam-words" }}>
        <div className={styles.top}>
          <div className={styles.name}>
            {/* eslint-disable-next-line @next/next/no-img-element -- Small already, and it changes with its address */}
            {jam.logo && <img className={styles.logo} src={jam.logo} alt="" />}
            <div>
              <h2 id="jam-name" ref={name} tabIndex={-1}>
                {jam.name}
              </h2>
              <p className={styles.facts}>
                <span>
                  {jam.state === "over" ? "Ended" : "Until"} {endText(jam.endsAt)}
                </span>
                {jam.page && (
                  <a href={jam.page} target="_blank" rel="noreferrer">
                    Page of the jam
                  </a>
                )}
              </p>
            </div>
          </div>

          {jam.state !== "over" && numbers.length > 0 && (
            <ul className={styles.numbers} aria-label="What the jam gives">
              {numbers.map((number) => (
                <li key={number.key}>
                  <b>{number.value}</b>
                  <span>{number.what}</span>
                  <small>{number.beside}</small>
                </li>
              ))}
            </ul>
          )}
        </div>

        <div className={styles.band}>
          {jam.joined ? <Joined jam={jam} plan={plan} more={more} gives={numbers.length > 0} fresh={fresh} /> : jam.state === "open" ? children : <p>{shut[jam.state]}</p>}
          {!jam.joined && jam.state === "open" && (
            <p className={styles.note}>{numbers.length > 0 ? "It is free, also after the jam. Your plan stays as it is." : `${plan} gives as much as this jam or more, so joining changes nothing for you right now.`}</p>
          )}
        </div>
      </div>
    </section>
  );
}

// The account is in. Which game the jam is for is picked where games are made, this only says it
function Joined({ jam, plan, more, gives, fresh }: { jam: Jam; plan: string; more: boolean; gives: boolean; fresh: boolean }) {
  const title = useRef<HTMLHeadingElement>(null);
  const over = jam.state === "over";
  const had = jam.joined?.game ?? null;
  const game = over ? null : had;

  // The button that was pressed is gone, the title that took its place says why
  useEffect(() => {
    if (fresh) {
      title.current?.focus();
    }
  }, [fresh]);

  const text = over
    ? had
      ? `What this jam gave has ended. ${had.name} counts as a game of ${plan} again, and nothing was charged.`
      : "What this jam gave has ended. Your games stay as they are, and nothing was charged."
    : !gives
      ? `${plan} gives as much as this jam or more, so nothing changes for you right now.`
      : game
        ? `${game.name} is your game for this jam, only it has these limits. You can pick another one in the settings of a game.`
        : more
          ? "You have room for one more game now, and that one gets the limits of the jam. Create it with your games, or pick this jam in the settings of a game you have."
          : "One game gets the limits of the jam. Pick this jam when you create it, or in the settings of a game you have.";

  return (
    <div className={styles.joined} data-fresh={fresh}>
      {!over && (
        <span className={styles.mark} aria-hidden="true">
          <svg viewBox="0 0 24 24">
            <path d="m5 12.5 4.5 4.5L19 7.5" />
          </svg>
        </span>
      )}
      <div>
        <h3 ref={title} tabIndex={-1}>
          {over ? "This jam is over" : "You are in"}
        </h3>
        <p>{text}</p>
      </div>
      <Link className={`button ${styles.go}`} href={game ? `/dashboard/games/${game.id}` : "/dashboard"}>
        {game ? `Open ${game.name}` : "Go to your games"}
        <Arrow to="right" />
      </Link>
    </div>
  );
}
