import { Strips } from "@/components/jams/strips";
import { Arrow } from "@/components/ui/arrow";
import { sceneOf } from "@/lib/jam-scenes";
import { dayText, gains, type CustomPlan } from "@/lib/jams";
import { plans, type PlanId } from "@/lib/site-data";

import styles from "./plans.module.css";

// The jams an account is in, below the plans: each stands under its own name with the game it is for. Together with the plan they are what the account has
export function PlanJams({ custom, current }: { custom: CustomPlan; current: PlanId }) {
  const plan = plans.find((item) => item.id === current) ?? plans[0];

  const strips = custom.jams.map((jam) => {
    const gives = ["One more game", ...gains(jam.limits, custom.plan).map(({ value, short }) => `${value.toLocaleString("en-US")} ${short}`)];
    const game = jam.game ? `Your game: ${jam.game.name}` : "No game yet";
    const until = `Until ${dayText(jam.endsAt)}`;

    return {
      id: jam.slug,
      name: jam.name,
      scene: sceneOf(jam),
      line: jam.game?.name ?? "No game yet",
      label: `${jam.name}, current plan beside ${plan.name}. ${gives.join(", ")}. ${game}. ${until}`,
      href: jam.game ? `/dashboard/games/${jam.game.id}` : "/dashboard",
      sheet: (
        <>
          <span className={styles.jamTag}>Current plan</span>
          <span className={styles.jamName}>{jam.name}</span>
          <span className={styles.jamPrice}>
            <b>$0</b> beside {plan.name}
          </span>
          <span className={styles.jamGives}>
            {gives.map((line) => (
              <span key={line}>{line}</span>
            ))}
          </span>
          <span className={styles.jamFoot}>
            {until}
            <b>
              {jam.game ? jam.game.name : "Create a game"}
              <Arrow to="right" />
            </b>
          </span>
        </>
      ),
    };
  });

  return (
    <section className={styles.jams} aria-label="Your game jams">
      <Strips strips={strips} small />
    </section>
  );
}
