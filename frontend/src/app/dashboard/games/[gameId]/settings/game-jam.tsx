"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

import { JamChoice } from "@/components/jams/jam-choice";
import { dayText, placeText, type GameJams } from "@/lib/jams";

import styles from "../game.module.css";
import own from "./settings.module.css";

type GameJamProps = GameJams & { gameId: string; name: string; plan: string };

const problems: Record<string, string> = {
  unknown_jam: "That jam is over or you aren't in it any more. Load the page again.",
  account_suspended: "Your account is suspended, nothing can change here.",
  too_many_requests: "That was many changes. Try again in a minute.",
};

// The page stays alive behind the others, whoever comes back sees what the server says now
export function GameJam(props: GameJamProps) {
  return <Choice key={useRouter().bfcacheId} {...props} />;
}

// Which game jam this game is for. A jam gives its limits to one game, so another game may have to leave its place
function Choice({ gameId, name, plan, jam, jams, planLimits, planFull }: GameJamProps) {
  const router = useRouter();
  const [saved, setSaved] = useState(jam);
  const [picked, setPicked] = useState(jam);
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState("");
  const [done, setDone] = useState(false);

  const place = jams.find((item) => item.slug === picked);
  const leaves = place?.game && place.game.id !== gameId ? place.game.name : null;

  function pick(slug: string | null) {
    setPicked(slug);
    setProblem("");
    setDone(false);
  }

  async function save() {
    setPending(true);
    setProblem("");

    try {
      const response = await fetch("/api/jams/game", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ gameId, slug: picked }) });
      const answer = (await response.json().catch(() => ({}))) as { error?: string; game?: { name: string } | null };

      if (response.ok) {
        setSaved(picked);
        setDone(true);
        router.refresh();
      } else if (answer.error === "game_limit") {
        setProblem(`${plan} has no room for ${answer.game?.name ?? name}. Delete a game or move up a plan first.`);
      } else {
        setProblem(problems[answer.error ?? ""] ?? "Couldn't save that. Try again.");
      }
    } catch {
      setProblem("Can't reach the server. Check your connection.");
    }

    setPending(false);
  }

  return (
    <section className={styles.card}>
      <h2>Game jam</h2>
      <p className={styles.hint}>A jam gives its limits to one game. Pick the one {name} is for.</p>

      <div className={own.jams}>
        <JamChoice
          name="game-jam"
          label="This game is for"
          places={jams.map((item) => ({ ...item, note: item.game && item.game.id !== gameId ? `${placeText(item.limits)}. ${item.game.name} is there now` : undefined }))}
          none={{ text: saved !== null && planFull ? `${plan} is full. Delete a game or move up a plan first` : `${placeText(planLimits)}, like every game of ${plan}`, full: saved !== null && planFull }}
          value={picked}
          disabled={pending}
          onPick={pick}
        />
      </div>

      <p className={styles.hint}>
        {place ? `${name} has these limits until ${dayText(place.endsAt)}. Then it counts as a game of ${plan} again.` : `${name} counts as a game of ${plan}.`}
        {leaves && ` ${leaves} goes back to ${plan}.`}
      </p>

      {problem && (
        <p className={own.problem} role="alert">
          {problem}
        </p>
      )}

      <div className={own.save}>
        <button className="button" type="button" disabled={pending || picked === saved} onClick={() => void save()}>
          {pending ? "Saving..." : "Save"}
        </button>
        <span role="status">{done ? "Saved." : ""}</span>
      </div>
    </section>
  );
}
