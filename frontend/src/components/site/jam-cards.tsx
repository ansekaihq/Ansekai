import { Strips } from "@/components/jams/strips";
import { Reveal } from "@/components/motion/reveal";
import { Arrow } from "@/components/ui/arrow";
import type { Language } from "@/lib/i18n";
import { sceneOf } from "@/lib/jam-scenes";
import type { JamLimits, ShownJams } from "@/lib/jams";
import type { LandingContent } from "@/lib/landing";

import styles from "./jam-cards.module.css";

const order = ["roomTicks", "loops", "loopTicks", "rooms"] as const satisfies (keyof JamLimits)[];

// The game jams the admin put on the landing, six at most, as strips of their places. Each leads to its page
export function JamCards({ jams: { jams, free }, words, language }: { jams: ShownJams; words: LandingContent["jams"]; language: Language }) {
  const locale = language === "tr" ? "tr-TR" : "en-GB";
  const day = (iso: string) => new Date(iso).toLocaleDateString(locale, { day: "numeric", month: "long", year: "numeric", timeZone: "UTC" });

  const strips = jams.map((jam) => {
    const gives = [...order.filter((limit) => jam.limits[limit] > free[limit]).map((limit) => words[limit].replace("{count}", jam.limits[limit].toLocaleString(locale))), words.game];
    const until = words.until.replace("{date}", day(jam.endsAt));

    return {
      id: jam.slug,
      name: jam.name,
      scene: sceneOf(jam),
      line: gives[0],
      label: `${jam.name}. ${gives.join(", ")}. ${until}`,
      href: `/jam/${jam.slug}`,
      sheet: (
        <>
          <span className={styles.title}>
            {/* eslint-disable-next-line @next/next/no-img-element -- Small already, and it changes with its address */}
            {jam.logo && <img className={styles.logo} src={jam.logo} alt="" loading="lazy" decoding="async" />}
            <span className={styles.name}>{jam.name}</span>
          </span>
          {jam.about && <span className={styles.about}>{jam.about}</span>}
          <span className={styles.gives}>
            {gives.map((line) => (
              <b key={line}>{line}</b>
            ))}
          </span>
          <span className={styles.foot}>
            {until}
            <span className={styles.more}>
              {words.more}
              <Arrow to="right" />
            </span>
          </span>
        </>
      ),
    };
  });

  return (
    <section id="jams" className={styles.section}>
      <Reveal>
        <h2>{words.title}</h2>
        <p className={styles.text}>{words.text}</p>
      </Reveal>

      <Reveal delay={80} className={styles.strips}>
        <Strips strips={strips} />
      </Reveal>
    </section>
  );
}
