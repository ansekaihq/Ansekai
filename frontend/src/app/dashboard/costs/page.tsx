import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { CostsView } from "@/components/costs/costs-view";
import { getCosts, getCurrentUser } from "@/lib/auth";

import styles from "./costs-page.module.css";

export const metadata: Metadata = {
  title: "Costs · Ansekai",
};

async function AllCosts() {
  const [user, costs] = await Promise.all([getCurrentUser(), getCosts()]);

  if (!user) {
    redirect("/login");
  }

  // Nothing costs anything on a server that lifted every limit
  if (user.plan === "unlimited") {
    redirect("/dashboard");
  }

  return costs ? <CostsView initial={costs} /> : <p className={styles.away}>Your costs can&apos;t be shown right now. Try again in a minute.</p>;
}

export default function CostsPage() {
  return (
    <div className={styles.page}>
      <Suspense fallback={<p className={styles.wait}>Adding up your games…</p>}>
        <AllCosts />
      </Suspense>
    </div>
  );
}
