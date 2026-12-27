import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { MailTemplates } from "./mail-templates";

export const metadata: Metadata = {
  title: "Mail · Ansekai",
};

async function Mail({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <div className={styles.titleRow}>
        <h1 className={styles.title}>Mail</h1>
      </div>

      <p className={styles.subtitle}>Mails {game.name} sends to its players.</p>

      <MailTemplates gameId={game.id} />
    </>
  );
}

export default function MailPage({ params }: PageProps<"/dashboard/games/[gameId]/mail">) {
  return (
    <Suspense fallback={null}>
      <Mail params={params} />
    </Suspense>
  );
}
