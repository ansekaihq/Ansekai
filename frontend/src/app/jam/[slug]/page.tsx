import type { Metadata } from "next";
import Link from "next/link";
import { notFound, redirect } from "next/navigation";
import { Suspense, type CSSProperties } from "react";

import { Logo } from "@/components/logo";
import { getCurrentUser, getJam } from "@/lib/auth";
import { endText, gains, isJamCode, isSlug, jamPage, jamScreen, type PublicJam } from "@/lib/jams";
import { sceneOf, scenePicture } from "@/lib/jam-scenes";
import { getSite, siteOrigin, type Site } from "@/lib/site";

import styles from "./jam.module.css";

type JamPageProps = PageProps<"/jam/[slug]">;

// A jam of the landing may be found, one that only its people have the link of may not. The address with a code never is
export async function generateMetadata({ params, searchParams }: JamPageProps): Promise<Metadata> {
  const [{ slug }, { code }] = await Promise.all([params, searchParams]);
  const jam = isSlug(slug) ? await getJam(slug) : null;

  if (!jam) {
    return { title: "Game jam · Ansekai", robots: { index: false, follow: false } };
  }

  const found = Boolean(jam.shown) && code === undefined;
  const description = jam.about || `Make a multiplayer game in ${jam.name}: one more game with higher limits on Ansekai, for free until ${endText(jam.endsAt)}.`;

  return {
    metadataBase: new URL(await siteOrigin()),
    title: `${jam.name} · Ansekai`,
    description,
    alternates: { canonical: jamPage(slug) },
    robots: { index: found, follow: found },
    openGraph: { type: "website", url: jamPage(slug), siteName: "Ansekai", title: jam.name, description, images: [scenePicture(sceneOf(jam), "-small")] },
  };
}

const shut = {
  full: "Every place Ansekai has for this jam is taken.",
  closed: "This jam doesn't take anybody new on Ansekai any more.",
  over: "This jam is over.",
};

// The whole page of a jam, for people of the jam who have never heard of Ansekai and for people of Ansekai who don't know the jam.
// The code of the link they came with only goes along in the links here, it never stands on the page
async function JamStory({ params, searchParams }: Pick<JamPageProps, "params" | "searchParams">) {
  const [{ slug }, query] = await Promise.all([params, searchParams]);

  // The proxy already sent a jam that isn't there to the 404 page, this asks again in case it ever doesn't
  if (!isSlug(slug)) {
    notFound();
  }

  const code = isJamCode(query.code) ? query.code : "";
  const [user, jam, site] = await Promise.all([getCurrentUser(), getJam(slug), getSite()]);

  if (jam === null) {
    notFound();
  }

  // Whoever has the code and an account came to join. Without a code the page is there to read
  if (user && code) {
    redirect(jamScreen(slug, code));
  }

  if (!jam) {
    return (
      <main className={styles.away}>
        <h1>This jam can&apos;t be shown right now</h1>
        <p>Open the link again in a minute.</p>
      </main>
    );
  }

  const open = jam.state === "open";

  // The code of a jam that takes nobody opens no account, the sign up shouldn't promise one
  const next = `next=${encodeURIComponent(jamPage(slug, open ? code : ""))}`;
  const way = user ? (open ? { href: jamScreen(slug), text: "Join in your panel" } : { href: "/dashboard", text: "Go to your games" }) : site.signUp ? { href: `/login?mode=signup&${next}`, text: "Create an account" } : { href: `/login?${next}`, text: "Sign in" };
  const fresh = !user && code !== "" && site.signUp; // Who signs up with the code has nothing left to do
  const list = gains(jam.limits, jam.free);
  const scene = sceneOf(jam);

  return (
    <div style={{ "--accent": scene.deep } as CSSProperties}>
      <header className={styles.header}>
        <Logo href="/" />
        <nav className={styles.links} aria-label="Site">
          {!user && site.signUp && <Link href={`/login?${next}`}>I have an account</Link>}
          <Link className="button" href={way.href}>
            {way.text}
          </Link>
        </nav>
      </header>

      <main>
        <div className={styles.hero} style={{ backgroundColor: scene.sky }}>
          <picture>
            <source media="(max-aspect-ratio: 1/1)" srcSet={scenePicture(scene, "-tall")} width={900} height={1200} />
            <img
              src={scenePicture(scene)}
              srcSet={`${scenePicture(scene, "-small")} 1280w, ${scenePicture(scene)} 2400w`}
              sizes="100vw"
              width={2400}
              height={1347}
              alt={scene.alt}
              fetchPriority="high"
              decoding="async"
            />
          </picture>
        </div>

        <div className={styles.body}>
          <section className={styles.sheet} data-plain={!open}>
            <div className={styles.words}>
              {/* eslint-disable-next-line @next/next/no-img-element -- Small already, and it changes with its address */}
              {jam.logo && <img className={styles.logo} src={jam.logo} alt="" />}
              <h1>{jam.name}</h1>
              {jam.about && <p className={styles.about}>{jam.about}</p>}
              {(open || jam.members > 0) && <p className={styles.members}>{joined(jam)}</p>}
              {!open && <p className={styles.shut}>{shut[jam.state as keyof typeof shut]} You can still make a game on Ansekai with Solo, the free plan.</p>}

              <div className={styles.actions}>
                <Link className="button" href={way.href}>
                  {way.text}
                </Link>
                {jam.page && (
                  <a className={styles.quiet} href={jam.page}>
                    {jam.itch ? "The jam on itch.io" : "Page of the jam"}
                  </a>
                )}
              </div>
            </div>

            {open && (
              <div className={styles.offer}>
                <h2>More than the free plan, for free</h2>
                <ul className={styles.numbers}>
                  <li>
                    <b>+1</b>
                    <span>game</span>
                    <small>Beside those of your plan. Only this one has the limits of the jam.</small>
                  </li>
                  {list.map((gain) => (
                    <li key={gain.key}>
                      <b>{gain.value.toLocaleString("en-US")}</b>
                      <span>{gain.short}</span>
                      <small>
                        Solo has {gain.had.toLocaleString("en-US")}. {gain.about}
                      </small>
                    </li>
                  ))}
                </ul>
                <p>Yours until {endText(jam.endsAt)}.</p>
              </div>
            )}
          </section>

          <section className={styles.part} aria-labelledby="what">
            <h2 id="what">What Ansekai does for your game</h2>
            <div>
              <p>
                It is an open source backend for multiplayer games: rooms on servers near your players, accounts, saves, and code of yours that runs on the server. You write the game, there is no server for you to
                rent or to look after.
              </p>
              <p className={styles.engines}>
                It works with <Link href="/engines/godot">Godot</Link>, <Link href="/engines/unity">Unity</Link> and <Link href="/engines/web">web games</Link>.
              </p>
            </div>
          </section>

          {open && (
            <section className={styles.part} aria-labelledby="join">
              <h2 id="join">How to join</h2>
              <ol className={styles.steps}>
                <li>
                  <h3>Join the jam</h3>
                  <p>
                    {jam.page ? (
                      <>
                        On <a href={jam.page}>{jam.itch ? "its page on itch.io" : "its own page"}</a>. A link there, or one from its host, opens your place here.
                      </>
                    ) : (
                      "Its host gives you a link that opens your place here."
                    )}
                  </p>
                </li>
                <li>
                  <h3>{user ? "Open your panel" : "Make an account"}</h3>
                  <p>{account(jam, code !== "", site, Boolean(user))}</p>
                </li>
                <li>
                  <h3>{fresh ? "You are in" : "Press Join"}</h3>
                  <p>
                    {fresh
                      ? "The link you came with has the code of the jam in it, so a new account has its place right away. With an account you have already, sign in and press Join."
                      : code
                        ? "The link you came with brings the code of the jam along, so there is nothing to type."
                        : "With the code of the jam. The link has it in it, so you may not even have to type it."}
                  </p>
                </li>
              </ol>
            </section>
          )}

          <section className={styles.part} aria-labelledby="after">
            <h2 id="after">When the jam is over</h2>
            <p>
              Your game counts as a game of your plan again. When the plan has no room for it, you pick which game stays open and the other one waits. Its saves and files stay, nothing is charged, and we mail you
              before it ends.
            </p>
          </section>

          <section className={styles.closing}>
            <h2>{open ? "Make something you can play together" : "Make a game with friends anyway"}</h2>
            <Link className="button" href={way.href}>
              {way.text}
            </Link>
          </section>
        </div>
      </main>

      <footer className={styles.footer}>
        <Link href="/">Ansekai</Link>
        <Link href="/privacy">Privacy</Link>
        <Link href="/terms">Terms</Link>
      </footer>
    </div>
  );
}

// How many came through this server, never who
function joined({ members, state }: PublicJam) {
  if (members === 0) {
    return "Be the first to join with Ansekai";
  }

  return (
    <>
      <b>{members.toLocaleString("en-US")}</b> {members === 1 ? "person" : "people"} {state === "over" ? "took part" : "joined"} with Ansekai
    </>
  );
}

// What the second step says: with pre-registration on only the code of the jam lets somebody in at once
function account(jam: PublicJam, hasCode: boolean, { signUp, preRegistration }: Site, signedIn: boolean) {
  if (signedIn) {
    return "You have an account already, Game Jams in the panel has this jam.";
  }

  if (!signUp) {
    return "New accounts are closed on this server right now.";
  }

  return preRegistration && !hasCode ? "It is free and asks for no card. New accounts are let in by hand right now, the link of the jam lets you in at once." : "It is free and asks for no card.";
}

export default function JamPage({ params, searchParams }: JamPageProps) {
  return (
    <div className={styles.page}>
      <Suspense fallback={<div className={styles.hero} />}>
        <JamStory params={params} searchParams={searchParams} />
      </Suspense>
    </div>
  );
}
