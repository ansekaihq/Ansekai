import type { Metadata } from "next";
import Image from "next/image";
import Link from "next/link";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getCurrentUser, getGames, getRegions } from "@/lib/auth";
import { everyText, money } from "@/lib/billing";
import { dictionaries } from "@/lib/i18n";
import { freePlan, ownPlan } from "@/lib/plans";
import { getSite } from "@/lib/site";
import { pictureAlt } from "@/lib/site-data";

import styles from "./dashboard.module.css";
import { GamesPanel } from "./games-panel";

export const metadata: Metadata = {
  title: "Games · Ansekai",
};

async function Overview() {
  const user = await getCurrentUser();

  if (!user) {
    redirect("/login");
  }

  const [games, regions, site] = await Promise.all([getGames(), getRegions(), getSite()]);
  const unlimited = user.plan === "unlimited";
  const plan = ownPlan(user, site.plans);
  const free = plan.id === freePlan;
  const about = free ? (site.plans?.find((item) => item.id === plan.id)?.note?.en ?? "") : everyText("month"); // What stands beside the price
  const jams = user.custom ? (user.custom.jams.length > 1 ? `${user.custom.jams.length} game jams` : user.custom.jams[0]?.name) : null; // Who is in jams has them beside the plan
  const { regionClosed, newGamesClosed, firstGameLater } = dictionaries[site.language].dashboard;
  const used = user.gameLimit === null ? 0 : Math.min(games.length / user.gameLimit, 1);

  return (
    <>
      <div className={styles.greeting}>
        <h1>Welcome, {user.displayName}</h1>
        <p>{user.email}</p>
      </div>

      <div className={styles.overview}>
        <GamesPanel
          games={games}
          gameLimit={user.gameLimit}
          places={user.jamPlaces ?? []}
          plan={unlimited ? "Unlimited" : plan.name}
          regions={regions.regions}
          defaultRegion={regions.default}
          closed={regions.open === false}
          words={{ regionClosed, newGamesClosed, firstGameLater }}
        />

        <aside className={styles.planCard}>
          <Image className={styles.guide} src="/characters/mage.webp" width={720} height={900} alt={pictureAlt.en.mage} priority />

          <small>Your plan</small>
          <h2>{unlimited ? "Unlimited" : (jams ?? plan.name)}</h2>
          <p className={styles.planPrice}>
            {unlimited ? (
              <>
                Free <span>every limit of this server is lifted</span>
              </>
            ) : (
              <>
                {money(plan.cents / 100)} <span>{jams ? `${free ? "" : `${about}, `}beside ${plan.name}` : about}</span>
              </>
            )}
          </p>

          {user.gameLimit === null ? (
            <p className={styles.usage}>{games.length} games, no limit</p>
          ) : (
            <>
              <p className={styles.usage}>
                {games.length} of {user.gameLimit} games used
              </p>
              <div className={styles.meter} role="img" aria-label={`${games.length} of ${user.gameLimit} games used`}>
                <i style={{ width: `${used * 100}%` }} />
              </div>
            </>
          )}

          {!unlimited && (
            <Link className={`button ${styles.planLink}`} href="/dashboard/plans">
              {plan.dearer ? "Upgrade plan" : "Change plan"}
            </Link>
          )}
        </aside>
      </div>
    </>
  );
}

export default function DashboardPage() {
  return (
    <Suspense fallback={null}>
      <Overview />
    </Suspense>
  );
}
