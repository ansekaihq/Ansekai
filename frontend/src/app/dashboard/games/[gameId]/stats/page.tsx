import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import { ActivityPanel } from "../activity-panel";
import styles from "../game.module.css";

export const metadata: Metadata = {
  title: "Stats · Ansekai",
};

async function Stats({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <h1 className={styles.title}>Stats</h1>
      <p className={styles.subtitle}>What the players of {game.name} did, a point a minute for two days and a point an hour for three months.</p>

      <ActivityPanel gameId={game.id} />
    </>
  );
}

export default function StatsPage({ params }: PageProps<"/dashboard/games/[gameId]/stats">) {
  return (
    <Suspense fallback={null}>
      <Stats params={params} />
    </Suspense>
  );
}
