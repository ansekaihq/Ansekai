import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { LoopList } from "./loop-list";

export const metadata: Metadata = {
  title: "Loops · Anteiku",
};

async function Loops({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <h1 className={styles.title}>Loops</h1>
      <p className={styles.subtitle}>Luau code that keeps running at a tick rate, for worlds, bosses and anything that moves by itself.</p>

      <LoopList gameId={game.id} />
    </>
  );
}

export default function LoopsPage({ params }: PageProps<"/dashboard/games/[gameId]/loops">) {
  return (
    <Suspense fallback={null}>
      <Loops params={params} />
    </Suspense>
  );
}
