import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { DataBrowser } from "./data-browser";
import { DataSettings } from "./data-settings";

export const metadata: Metadata = {
  title: "Player Data · Ansekai",
};

async function Data({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <div className={styles.titleRow}>
        <h1 className={styles.title}>Player Data</h1>
        <DataSettings gameId={game.id} config={game.modules.data} webSdk={game.sdks.includes("web")} />
      </div>

      <p className={styles.subtitle}>What {game.name} saves for each player.</p>

      <DataBrowser gameId={game.id} />
    </>
  );
}

export default function DataPage({ params }: PageProps<"/dashboard/games/[gameId]/data">) {
  return (
    <Suspense fallback={null}>
      <Data params={params} />
    </Suspense>
  );
}
