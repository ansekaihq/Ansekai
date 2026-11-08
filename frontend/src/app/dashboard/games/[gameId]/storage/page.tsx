import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { FileBrowser } from "./file-browser";
import { StorageSettings } from "./storage-settings";

export const metadata: Metadata = {
  title: "Storage · Anteiku",
};

async function Storage({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <div className={styles.titleRow}>
        <h1 className={styles.title}>Storage</h1>
        <StorageSettings gameId={game.id} config={game.modules.storage} webSdk={game.sdks.includes("web")} />
      </div>

      <p className={styles.subtitle}>Files of {game.name}, every file keeps its id for life and the SDK reaches it by that id.</p>

      <FileBrowser gameId={game.id} defaultAccess={game.modules.storage.settings.defaultAccess ?? "private"} />
    </>
  );
}

export default function StoragePage({ params }: PageProps<"/dashboard/games/[gameId]/storage">) {
  return (
    <Suspense fallback={null}>
      <Storage params={params} />
    </Suspense>
  );
}
