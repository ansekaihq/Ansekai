import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { SpendLimit } from "@/components/billing/spend-limit";
import { getBilling, getGame } from "@/lib/auth";

import { DeleteGame } from "../delete-game";
import styles from "../game.module.css";
import { DeployKeys } from "./deploy-keys";
import { RoomRegions } from "./room-regions";

export const metadata: Metadata = {
  title: "Settings · Ansekai",
};

function createdOn(date: string) {
  return new Date(date).toLocaleDateString("en-US", { dateStyle: "long", timeZone: "UTC" });
}

async function Settings({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const [game, billing] = await Promise.all([getGame(gameId), getBilling()]);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <h1 className={styles.title}>Settings</h1>
      <p className={styles.subtitle}>What holds for the whole game.</p>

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

        <p className={styles.hint}>The game and its saves stay in its region for good. Rooms can run in more regions, pick them below.</p>
      </section>

      {billing.enabled && <SpendLimit gameId={game.id} initial={billing.overage} />}
      <RoomRegions gameId={game.id} />
      <DeployKeys gameId={game.id} />
      <DeleteGame gameId={game.id} name={game.name} />
    </>
  );
}

export default function SettingsPage({ params }: PageProps<"/dashboard/games/[gameId]/settings">) {
  return (
    <Suspense fallback={null}>
      <Settings params={params} />
    </Suspense>
  );
}
