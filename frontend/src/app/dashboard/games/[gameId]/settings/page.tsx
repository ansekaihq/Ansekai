import type { Metadata } from "next";
import Link from "next/link";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { SpendLimit } from "@/components/billing/spend-limit";
import { CostsView } from "@/components/costs/costs-view";
import { getBilling, getCosts, getCurrentUser, getGame } from "@/lib/auth";
import { planName } from "@/lib/billing";

import { DeleteGame } from "../delete-game";
import styles from "../game.module.css";
import { DeployKeys } from "./deploy-keys";
import { GameJam } from "./game-jam";
import { MailAccounts } from "./mail-accounts";
import { RoomRegions } from "./room-regions";
import own from "./settings.module.css";

export const metadata: Metadata = {
  title: "Settings · Ansekai",
};

const tabs = [
  { id: "general", label: "General" },
  { id: "jam", label: "Game jam" },
  { id: "regions", label: "Room regions" },
  { id: "mail", label: "Mail" },
  { id: "keys", label: "Deploy keys" },
  { id: "costs", label: "Costs" },
];

type Asked = Promise<{ tab?: string | string[] }>;

function createdOn(date: string) {
  return new Date(date).toLocaleDateString("en-US", { dateStyle: "long", timeZone: "UTC" });
}

// The page of the account for this game alone
async function GameCosts({ gameId }: { gameId: string }) {
  const costs = await getCosts();

  return costs ? <CostsView initial={costs} only={gameId} /> : <p className={styles.hint}>What this game costs can&apos;t be shown right now. Try again in a minute.</p>;
}

async function Settings({ params, searchParams }: { params: Promise<{ gameId: string }>; searchParams: Asked }) {
  const [{ gameId }, { tab: asked }] = await Promise.all([params, searchParams]);
  const [game, billing, user] = await Promise.all([getGame(gameId), getBilling(), getCurrentUser()]);

  // Nothing costs anything on a server that lifted every limit, and only who is in a game jam has one to pick
  const limited = user?.plan !== "unlimited";
  const shown = tabs.filter((one) => (one.id === "costs" ? limited : one.id === "jam" ? limited && game && game.jams.length > 0 : true));
  const tab = shown.find((one) => one.id === asked)?.id ?? "general";

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <h1 className={styles.title}>Settings</h1>
      <p className={styles.subtitle}>What holds for the whole game.</p>

      <nav className={own.tabs} aria-label="Settings">
        {shown.map((one) => (
          <Link key={one.id} href={one.id === "general" ? `/dashboard/games/${game.id}/settings` : `/dashboard/games/${game.id}/settings?tab=${one.id}`} aria-current={one.id === tab ? "page" : undefined} scroll={false}>
            {one.label}
          </Link>
        ))}
      </nav>

      {tab === "general" && (
        <>
          <section className={styles.card}>
            <h2>Game</h2>

            <dl className={styles.facts}>
              <div>
                <dt>Name</dt>
                <dd>{game.name}</dd>
              </div>
              <div>
                <dt>Region</dt>
                <dd>{game.region || "This server"}</dd>
              </div>
              <div>
                <dt>Created</dt>
                <dd>{createdOn(game.createdAt)}</dd>
              </div>
            </dl>

            <p className={styles.hint}>The game and its saves stay in its region for good. Rooms can run in more regions, pick them on the next tab.</p>
          </section>

          {billing.enabled && <SpendLimit gameId={game.id} initial={billing.overage} />}
          <DeleteGame gameId={game.id} name={game.name} />
        </>
      )}
      {tab === "jam" && user && user.plan !== "unlimited" && <GameJam gameId={game.id} name={game.name} plan={planName(user.plan)} jam={game.jam} jams={game.jams} planLimits={game.planLimits} planFull={game.planFull} />}
      {tab === "regions" && <RoomRegions gameId={game.id} />}
      {tab === "mail" && <MailAccounts gameId={game.id} />}
      {tab === "keys" && <DeployKeys gameId={game.id} />}
      {tab === "costs" && (
        <Suspense fallback={<p className={styles.hint}>Adding up this game…</p>}>
          <GameCosts gameId={game.id} />
        </Suspense>
      )}
    </>
  );
}

export default function SettingsPage({ params, searchParams }: PageProps<"/dashboard/games/[gameId]/settings">) {
  return (
    <Suspense fallback={null}>
      <Settings params={params} searchParams={searchParams as Asked} />
    </Suspense>
  );
}
