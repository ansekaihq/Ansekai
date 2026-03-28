import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { AuthSettings } from "./auth-settings";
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
      <div className={styles.titleRow}>
        <h1 className={styles.title}>Auth</h1>
        <AuthSettings gameId={game.id} config={game.modules.auth} />
      </div>

      <p className={styles.subtitle}>How players sign in to {game.name}.</p>

      <SignInMethods gameId={game.id} emailPassword={game.authMethods.emailPassword} />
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
