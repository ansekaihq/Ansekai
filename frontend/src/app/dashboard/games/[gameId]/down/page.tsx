import type { Metadata } from "next";
import Link from "next/link";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGames } from "@/lib/auth";

import styles from "../game.module.css";

export const metadata: Metadata = {
  title: "Game · Anteiku",
};

// The list of games lives on the main, so this page opens even when the server of the game doesn't answer
async function Down({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = (await getGames()).find((item) => item.id === gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <h1 className={styles.title}>{game.name}</h1>
      <p className={styles.subtitle}>
        {game.genre} · {game.region}
      </p>

      <div className={styles.downCard} role="status">
        {game.pending ? (
          <>
            <b>This game is still opening.</b>
            <p>The server in {game.region} picked for it didn&apos;t answer yet. Anteiku keeps trying for two minutes, if the server doesn&apos;t come back the game is dropped and you can create it again.</p>
          </>
        ) : (
          <>
            <b>This node has a problem, we are working on it.</b>
            <p>The server in {game.region} that holds this game stopped answering. Nothing of the game is lost, its pages come back with the server.</p>
          </>
        )}
        <Link className="button" href={`/dashboard/games/${game.id}`}>
          Try again
        </Link>
      </div>
    </>
  );
}

export default function DownPage({ params }: PageProps<"/dashboard/games/[gameId]/down">) {
  return (
    <Suspense fallback={null}>
      <Down params={params} />
    </Suspense>
  );
}
