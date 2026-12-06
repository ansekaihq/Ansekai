"use client";

import { useRouter } from "next/navigation";
import { useState } from "react";

// The owner picks this game to stay open, another game of the account is stopped instead
export function KeepOpen({ gameId, label, failed }: { gameId: string; label: string; failed: string }) {
  const router = useRouter();
  const [pending, setPending] = useState(false);
  const [problem, setProblem] = useState(false);

  async function keep() {
    setPending(true);
    setProblem(false);

    try {
      const response = await fetch("/api/games/keep", {
        method: "POST",
        headers: { "Content-Type": "application/json" },
        body: JSON.stringify({ gameId }),
      });

      if (response.ok) {
        router.refresh();
        return;
      }

      setProblem(true);
    } catch {
      setProblem(true);
    } finally {
      setPending(false);
    }
  }

  return (
    <>
      <button className="button" type="button" disabled={pending} onClick={() => void keep()}>
        {label}
      </button>
      {problem && <small role="alert"> {failed}</small>}
    </>
  );
}
