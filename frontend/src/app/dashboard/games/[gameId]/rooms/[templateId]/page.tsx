import type { Metadata } from "next";
import { Suspense } from "react";

import { TemplateEditor } from "./template-editor";

export const metadata: Metadata = {
  title: "Room template · Ansekai",
};

async function Editor({ params }: { params: Promise<{ gameId: string; templateId: string }> }) {
  const { gameId, templateId } = await params;

  return <TemplateEditor key={templateId} gameId={gameId} templateId={templateId} />;
}

export default function TemplatePage({ params }: PageProps<"/dashboard/games/[gameId]/rooms/[templateId]">) {
  return (
    <Suspense fallback={null}>
      <Editor params={params} />
    </Suspense>
  );
}
