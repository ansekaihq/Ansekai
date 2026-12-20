import type { Metadata } from "next";
import { Suspense } from "react";

import { WorldViewer } from "./world-viewer";

export const metadata: Metadata = {
  title: "World · Ansekai",
};

async function Viewer({ params }: { params: Promise<{ gameId: string; worldId: string }> }) {
  const { gameId, worldId } = await params;

  return <WorldViewer key={worldId} gameId={gameId} worldId={worldId} />;
}

export default function WorldPage({ params }: PageProps<"/dashboard/games/[gameId]/worlds/[worldId]">) {
  return (
    <Suspense fallback={null}>
      <Viewer params={params} />
    </Suspense>
  );
}
