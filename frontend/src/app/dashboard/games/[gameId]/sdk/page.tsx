import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";

export const metadata: Metadata = {
  title: "SDK · Anteiku",
};

async function Sdk({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  const login = `curl -X POST $ANTEIKU_URL/api/players/login \\
  -H "Content-Type: application/json" \\
  -H "X-Anteiku-Key: ${game.apiKey}" \\
  -d '{"email":"player@example.com","password":"a good password"}'`;

  return (
    <>
      <h1 className={styles.title}>SDK</h1>
      <p className={styles.subtitle}>Connect your game client to {game.name}.</p>

      <section className={styles.card}>
        <h2>Game key</h2>
        <p className={styles.hint}>Your game client sends this key to say which game it belongs to.</p>
        <code className={styles.key}>{game.apiKey}</code>
      </section>

      <section className={styles.card}>
        <h2>Sign in a player</h2>
        <p className={styles.hint}>Engine SDKs aren&apos;t out yet, any game can call the API over HTTP.</p>
        <pre className={styles.snippet}>
          <code>{login}</code>
        </pre>
      </section>
    </>
  );
}

export default function SdkPage({ params }: PageProps<"/dashboard/games/[gameId]/sdk">) {
  return (
    <Suspense fallback={null}>
      <Sdk params={params} />
    </Suspense>
  );
}
