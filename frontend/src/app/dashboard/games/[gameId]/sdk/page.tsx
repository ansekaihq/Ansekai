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

  const mode = game.modules.auth.mode;

  const login = `curl -X POST $ANTEIKU_URL/api/players/login \\
  -H "Content-Type: application/json" \\
  -H "X-Anteiku-Key: ${game.apiKey}" \\
  -d '{"email":"player@example.com","password":"a good password"}'`;

  const link = `curl -X POST https://$ANTEIKU_HOST:4443/api/link/session \\
  -H "Content-Type: application/json" \\
  -H "X-Anteiku-Key: ${game.apiKey}" \\
  -d '{}'`;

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
        <h2>{mode === "http" ? "Sign in a player" : "Open a session"}</h2>
        <p className={styles.hint}>
          {mode === "http"
            ? "Engine SDKs aren't out yet, any game can call the API over HTTP."
            : `Engine SDKs aren't out yet. This call gives a session id and a key, then the client talks to the ${mode.toUpperCase()} port with sealed messages.`}
        </p>
        <pre className={styles.snippet}>
          <code>{mode === "http" ? login : link}</code>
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
