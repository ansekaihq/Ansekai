import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { AuthSettings } from "./auth-settings";
import { AuthTabs } from "./auth-tabs";

async function Header({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <div className={styles.titleRow}>
        <h1 className={styles.title}>Auth</h1>
        <AuthSettings gameId={game.id} config={game.modules.auth} webSdk={game.sdks.includes("web")} />
      </div>

      <p className={styles.subtitle}>How players sign in to {game.name}.</p>

      <AuthTabs gameId={game.id} />
    </>
  );
}

export default function AuthLayout({ children, params }: LayoutProps<"/dashboard/games/[gameId]/auth">) {
  return (
    <>
      <Suspense fallback={null}>
        <Header params={params} />
      </Suspense>

      {children}
    </>
  );
}
