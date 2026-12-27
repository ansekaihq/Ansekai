import type { Metadata } from "next";
import Link from "next/link";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import { Designer } from "./designer";
import own from "./designer.module.css";

export const metadata: Metadata = {
  title: "Mail template · Ansekai",
};

async function Template({ params }: { params: Promise<{ gameId: string; templateId: string }> }) {
  const { gameId, templateId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <Link className={own.back} href={`/dashboard/games/${game.id}/mail`}>
        <svg viewBox="0 0 24 24" width="18" height="18" fill="none" stroke="currentColor" strokeWidth="2.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
          <path d="M15 5l-7 7 7 7" />
        </svg>
        Mail
      </Link>
      <Designer gameId={game.id} templateId={templateId} />
    </>
  );
}

export default function TemplatePage({ params }: PageProps<"/dashboard/games/[gameId]/mail/[templateId]">) {
  return (
    <Suspense fallback={null}>
      <Template params={params} />
    </Suspense>
  );
}
