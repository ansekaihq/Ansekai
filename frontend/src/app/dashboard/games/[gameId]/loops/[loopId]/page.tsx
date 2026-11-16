import type { Metadata } from "next";
import { Suspense } from "react";

import { LoopEditor } from "./loop-editor";

export const metadata: Metadata = {
  title: "Loop · Ansekai",
};

async function Editor({ params }: { params: Promise<{ gameId: string; loopId: string }> }) {
  const { gameId, loopId } = await params;

  return <LoopEditor key={loopId} gameId={gameId} loopId={loopId} />;
}

export default function LoopPage({ params }: PageProps<"/dashboard/games/[gameId]/loops/[loopId]">) {
  return (
    <Suspense fallback={null}>
      <Editor params={params} />
    </Suspense>
  );
}
