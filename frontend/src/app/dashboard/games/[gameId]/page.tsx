import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getCurrentUser, getGame } from "@/lib/auth";
import { ownPlan } from "@/lib/plans";

import styles from "./game.module.css";
import { UsagePanel } from "./usage-panel";

export const metadata: Metadata = {
  title: "Game · Ansekai",
};

async function Home({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const [game, user] = await Promise.all([getGame(gameId), getCurrentUser()]);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <h1 className={styles.title}>{game.name}</h1>
      <p className={styles.subtitle}>{game.region}</p>

      <UsagePanel gameId={game.id} plan={user ? ownPlan(user).name : ""} />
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
