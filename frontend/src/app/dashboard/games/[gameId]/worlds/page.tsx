import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { WorldList } from "./world-list";

export const metadata: Metadata = {
  title: "Worlds · Ansekai",
};

async function Worlds({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <h1 className={styles.title}>Worlds</h1>
      <p className={styles.subtitle}>
        The still collision of your levels: floors, walls, terrain. A room template opens its rooms with a world, and the server checks every move of a synced object against it.
      </p>

      <WorldList gameId={game.id} />
    </>
  );
}

export default function WorldsPage({ params }: PageProps<"/dashboard/games/[gameId]/worlds">) {
  return (
    <Suspense fallback={null}>
      <Worlds params={params} />
    </Suspense>
  );
}
