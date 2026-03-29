import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { ModuleSettings } from "../module-settings";
import { SignInMethods } from "./sign-in-methods";

export const metadata: Metadata = {
  title: "Auth · Anteiku",
};

async function Auth({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <h1 className={styles.title}>Auth</h1>
      <p className={styles.subtitle}>How players sign in to {game.name}.</p>

      <SignInMethods gameId={game.id} emailPassword={game.authMethods.emailPassword} />

      <section className={styles.card}>
        <h2>Game key</h2>
        <p className={styles.hint}>Your game client sends this key to say which game it belongs to.</p>
        <code className={styles.key}>{game.apiKey}</code>
      </section>

      <ModuleSettings gameId={game.id} module="auth" protocol={game.modules.auth.protocol} />
    </>
  );
}

export default function AuthPage({ params }: PageProps<"/dashboard/games/[gameId]/auth">) {
  return (
    <Suspense fallback={null}>
      <Auth params={params} />
    </Suspense>
  );
}
