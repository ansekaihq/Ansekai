import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { ModuleSettings } from "../module-settings";
import { ContentEditor } from "./content-editor";

export const metadata: Metadata = {
  title: "Content · Ansekai",
};

async function Content({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <div className={styles.titleRow}>
        <h1 className={styles.title}>Content</h1>
        {game.modules.content && <ModuleSettings gameId={game.id} module="content" config={game.modules.content} webSdk={game.sdks.includes("web")} />}
      </div>

      <p className={styles.subtitle}>Texts in every language and remote config of {game.name}. Players get a publish at their next start, without a new build.</p>

      <ContentEditor gameId={game.id} />
    </>
  );
}

export default function ContentPage({ params }: PageProps<"/dashboard/games/[gameId]/content">) {
  return (
    <Suspense fallback={null}>
      <Content params={params} />
    </Suspense>
  );
}
