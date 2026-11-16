import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { RealtimeBrowser } from "./realtime-browser";
import { RealtimeSettings } from "./realtime-settings";

export const metadata: Metadata = {
  title: "Realtime Database · Ansekai",
};

async function Realtime({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <div className={styles.titleRow}>
        <h1 className={styles.title}>Realtime Database</h1>
        <RealtimeSettings gameId={game.id} config={game.modules.realtime} webSdk={game.sdks.includes("web")} />
      </div>

      <p className={styles.subtitle}>Values that everyone in {game.name} shares, a change reaches listening clients at once.</p>

      <RealtimeBrowser gameId={game.id} />
    </>
  );
}

export default function RealtimePage({ params }: PageProps<"/dashboard/games/[gameId]/realtime">) {
  return (
    <Suspense fallback={null}>
      <Realtime params={params} />
    </Suspense>
  );
}
