import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { PluginList } from "./plugin-list";
import { PluginSettings } from "./plugin-settings";

export const metadata: Metadata = {
  title: "Plugins · Anteiku",
};

async function Plugins({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <div className={styles.titleRow}>
        <h1 className={styles.title}>Plugins</h1>
        <PluginSettings gameId={game.id} config={game.modules.plugins} webSdk={game.sdks.includes("web")} />
      </div>

      <p className={styles.subtitle}>Luau code that runs on your server, players can&apos;t change it or cheat around it.</p>

      <PluginList gameId={game.id} />
    </>
  );
}

export default function PluginsPage({ params }: PageProps<"/dashboard/games/[gameId]/plugins">) {
  return (
    <Suspense fallback={null}>
      <Plugins params={params} />
    </Suspense>
  );
}
