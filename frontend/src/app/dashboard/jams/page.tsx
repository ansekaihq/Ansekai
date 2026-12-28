import type { Metadata } from "next";
import { redirect } from "next/navigation";
import { Suspense } from "react";

import { JamsView } from "@/components/jams/jams-view";
import { getCurrentUser, getJam, getJams } from "@/lib/auth";
import { planName } from "@/lib/billing";
import { isJamCode, isSlug, jamScreen } from "@/lib/jams";

import styles from "./jams-page.module.css";

export const metadata: Metadata = {
  title: "Game Jams · Ansekai",
};

// What the way over itch.io can come back with
const outcomes = ["done", "failed", "taken", "not_ready"];

async function GameJams({ searchParams }: { searchParams: Promise<Record<string, string | string[] | undefined>> }) {
  const query = await searchParams;
  const jam = isSlug(query.jam) ? query.jam : null;
  const code = jam && isJamCode(query.code) ? query.code : "";
  const itch = typeof query.itch === "string" && outcomes.includes(query.itch) ? query.itch : null;
  const [user, answer] = await Promise.all([getCurrentUser(), getJams()]);

  // Their jam waits for them behind the sign in
  if (!user) {
    redirect(jam ? `/login?next=${encodeURIComponent(jamScreen(jam, code))}` : "/login");
  }

  // Nothing is left to lift on a server that lifted every limit
  if (user.plan === "unlimited") {
    redirect("/dashboard");
  }

  if (!answer) {
    return <p className={styles.away}>The game jams can&apos;t be shown right now. Try again in a minute.</p>;
  }

  // The list has only jams that take people. The one of a link stands there all the same and says that it is full or over
  const listed = answer.jams.find((item) => item.slug === jam);
  const other = jam && !listed ? await getJam(jam) : undefined;
  const asked = listed ?? (other ? { ...other, joined: null } : null);
  const jams = asked ? [asked, ...answer.jams.filter((item) => item !== asked)] : answer.jams;

  return <JamsView answer={{ ...answer, jams }} plan={planName(user.plan)} arrival={{ jam, code, itch }} lost={other === null} />;
}

export default function JamsPage({ searchParams }: PageProps<"/dashboard/jams">) {
  return (
    <div className={styles.page}>
      <h1>Game Jams</h1>
      <p className={styles.lead}>Join a jam for one more game with the limits of the jam, until it ends. Your plan stays as it is and nothing is charged.</p>

      <Suspense fallback={null}>
        <GameJams searchParams={searchParams} />
      </Suspense>
    </div>
  );
}
