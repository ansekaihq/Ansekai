import type { Metadata } from "next";
import { Suspense } from "react";

import { UserList } from "./user-list";

export const metadata: Metadata = {
  title: "Users · Anteiku",
};

async function Users({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;

  return <UserList gameId={gameId} />;
}

export default function UsersPage({ params }: PageProps<"/dashboard/games/[gameId]/auth/users">) {
  return (
    <Suspense fallback={null}>
      <Users params={params} />
    </Suspense>
  );
}
