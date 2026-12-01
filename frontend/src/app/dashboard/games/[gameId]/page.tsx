import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "./game.module.css";
import { ActivityPanel } from "./activity-panel";
import { UsagePanel } from "./usage-panel";

export const metadata: Metadata = {
  title: "Game · Ansekai",
};

async function Home({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <h1 className={styles.title}>{game.name}</h1>
      <p className={styles.subtitle}>{game.region}</p>

      <UsagePanel gameId={game.id} />
      <ActivityPanel gameId={game.id} />
    </>
  );
}

export default function GameHomePage({ params }: PageProps<"/dashboard/games/[gameId]">) {
  return (
    <Suspense fallback={null}>
      <Home params={params} />
    </Suspense>
  );
}
