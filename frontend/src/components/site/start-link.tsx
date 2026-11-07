import Link from "next/link";
import { Suspense } from "react";

import { getCurrentUser } from "@/lib/auth";

async function Resolved({ label }: { label: string }) {
  const user = await getCurrentUser();

  return (
    <Link className="button" href={user ? "/dashboard" : "/login"}>
      {user ? "Open panel" : label}
    </Link>
  );
}

// The session is only known at request time, so the link streams into the static page
export function StartLink({ label }: { label: string }) {
  return (
    <Suspense
      fallback={
        <Link className="button" href="/login">
          {label}
        </Link>
      }
    >
      <Resolved label={label} />
    </Suspense>
  );
}
