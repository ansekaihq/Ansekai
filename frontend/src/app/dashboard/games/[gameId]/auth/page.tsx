import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { getGame } from "@/lib/auth";

import { GoogleClients } from "./google-clients";
import { GuestCleanup } from "./guest-cleanup";
import { SignInMethods } from "./sign-in-methods";

export const metadata: Metadata = {
  title: "Auth · Ansekai",
};

async function Auth({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;
  const game = await getGame(gameId);

  if (!game) {
    redirect("/dashboard");
  }

  return (
    <>
      <SignInMethods gameId={game.id} methods={game.authMethods} />
      {(game.authMethods.google || game.authMethods.googleClients.length > 0) && <GoogleClients gameId={game.id} clients={game.authMethods.googleClients} />}
      {(game.authMethods.guest || game.authMethods.guestDays > 0) && <GuestCleanup gameId={game.id} days={game.authMethods.guestDays} />}
    </>
  );
}

export default function AuthPage({ params }: PageProps<"/dashboard/games/[gameId]/auth">) {
  return (
    <Suspense fallback={null}>
      <Auth params={params} />
    </Suspense>
  );
}
