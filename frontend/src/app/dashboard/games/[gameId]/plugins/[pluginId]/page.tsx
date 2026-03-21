import type { Metadata } from "next";
import { Suspense } from "react";

import { PluginEditor } from "./plugin-editor";

export const metadata: Metadata = {
  title: "Plugin · Anteiku",
};

async function Editor({ params }: { params: Promise<{ gameId: string; pluginId: string }> }) {
  const { gameId, pluginId } = await params;

  return <PluginEditor key={pluginId} gameId={gameId} pluginId={pluginId} />;
}

export default function PluginPage({ params }: PageProps<"/dashboard/games/[gameId]/plugins/[pluginId]">) {
  return (
    <Suspense fallback={null}>
      <Editor params={params} />
    </Suspense>
  );
}
