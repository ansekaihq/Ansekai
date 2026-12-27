import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import { OpenEditor } from "./open-editor";

export const metadata: Metadata = {
  title: "Mail template · Ansekai",
};

async function Template({ params }: { params: Promise<{ gameId: string; templateId: string }> }) {
  const { gameId, templateId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return <OpenEditor gameId={game.id} templateId={templateId} />;
}

export default function TemplatePage({ params }: PageProps<"/dashboard/games/[gameId]/mail/[templateId]">) {
  return (
    <Suspense fallback={null}>
      <Template params={params} />
    </Suspense>
  );
}
