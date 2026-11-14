import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import styles from "../game.module.css";
import { RoomList } from "./room-list";

export const metadata: Metadata = {
  title: "Rooms · Anteiku",
};

async function Rooms({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <h1 className={styles.title}>Rooms</h1>
      <p className={styles.subtitle}>Matches, lobbies and worlds that players join. A template holds the Luau code and its tick rate, every room runs its own copy.</p>

      <RoomList gameId={game.id} />
    </>
  );
}

export default function RoomsPage({ params }: PageProps<"/dashboard/games/[gameId]/rooms">) {
  return (
    <Suspense fallback={null}>
      <Rooms params={params} />
    </Suspense>
  );
}
