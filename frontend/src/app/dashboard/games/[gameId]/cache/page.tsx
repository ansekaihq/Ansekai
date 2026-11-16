import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { ModuleSettings } from "../module-settings";
import { CachePanel } from "./cache-panel";

export const metadata: Metadata = {
  title: "Cache · Ansekai",
};

async function Cache({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <div className={styles.titleRow}>
        <h1 className={styles.title}>Cache</h1>
        <ModuleSettings gameId={game.id} module="cache" config={game.modules.cache} webSdk={game.sdks.includes("web")} />
      </div>

      <p className={styles.subtitle}>Fast values of {game.name} that don&apos;t have to last, a restart of the server empties it.</p>

      <CachePanel gameId={game.id} />
    </>
  );
}

export default function CachePage({ params }: PageProps<"/dashboard/games/[gameId]/cache">) {
  return (
    <Suspense fallback={null}>
      <Cache params={params} />
    </Suspense>
  );
}
