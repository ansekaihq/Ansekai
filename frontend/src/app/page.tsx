import Link from "next/link";
import { Suspense } from "react";

import { Achievements } from "@/components/landing/achievements";
import { BossFight } from "@/components/landing/boss-fight";
import { CheatCodes } from "@/components/landing/cheat-codes";
import { ContinueScreen } from "@/components/landing/continue-screen";
import { Difficulty } from "@/components/landing/difficulty";
import { GameHud } from "@/components/landing/game-hud";
import { GenreSelect } from "@/components/landing/genre-select";
import { Inventory } from "@/components/landing/inventory";
import { Leaderboard } from "@/components/landing/leaderboard";
import { NpcDialog } from "@/components/landing/npc-dialog";
import { Overworld } from "@/components/landing/overworld";
import { PacketPanic } from "@/components/landing/packet-panic";
import { PatchNotes } from "@/components/landing/patch-notes";
import { QuestLog } from "@/components/landing/quest-log";
import { Section } from "@/components/landing/section";
import { Ticker } from "@/components/landing/ticker";
import { Reveal } from "@/components/motion/reveal";
import { getCurrentUser } from "@/lib/auth";

import styles from "./page.module.css";

// The session is only known at request time, so this streams into the static page
async function StartLink({ label }: { label: string }) {
  const user = await getCurrentUser();

  return (
    <Link className="button" href={user ? "/dashboard" : "/login"}>
      {user ? "CONTINUE" : label}
    </Link>
  );
}

function FallbackLink({ label }: { label: string }) {
  return (
    <Link className="button" href="/login">
      {label}
    </Link>
  );
}

export default function LandingPage() {
  return (
    <>
      <GameHud
        action={
          <Suspense fallback={<FallbackLink label="START" />}>
            <StartLink label="START" />
          </Suspense>
        }
      />

      <Achievements />

      <main>
        <section data-stage="TITLE SCREEN" className={styles.title}>
          <Reveal className={styles.logo}>
            <p className={styles.kicker}>GAME BACKEND // WEB PANEL</p>
            <h1>ANTEIKU</h1>
            <p className={styles.lead}>Every game needs a server that doesn&apos;t rage quit.</p>
          </Reveal>

          <Reveal delay={150} className={styles.game}>
            <PacketPanic />
          </Reveal>

          <Reveal delay={260} className={styles.start}>
            <Suspense fallback={<FallbackLink label="PRESS START" />}>
              <StartLink label="PRESS START" />
            </Suspense>
            <a className={styles.manual} href="#genre">
              READ THE MANUAL ▼
            </a>
          </Reveal>
        </section>

        <Ticker />

        <Section
          id="genre"
          stage="SELECT YOUR GENRE"
          eyebrow="CHAPTER 1"
          title="Select your genre"
          intro="A shooter and a card battler don't want the same server. Pick yours and see the loadout."
        >
          <GenreSelect />
        </Section>

        <Section
          id="inventory"
          paper
          stage="INVENTORY"
          eyebrow="CHAPTER 2"
          title="Your inventory"
          intro="Everything a live game needs, already looted. Equip what you use."
        >
          <Inventory />
        </Section>

        <Section
          id="boss"
          stage="BOSS FIGHT"
          eyebrow="CHAPTER 3"
          title="Final boss: launch day"
          intro="Every studio meets it once. Press attack and see how this one ends."
          demo={false}
        >
          <BossFight />
        </Section>

        <Section
          id="world"
          paper
          stage="OVERWORLD"
          eyebrow="CHAPTER 4"
          title="The overworld"
          intro="Players connect to the nearest stage. Fast travel is included."
        >
          <Overworld />
        </Section>

        <Section
          id="scores"
          stage="HIGH SCORES"
          eyebrow="CHAPTER 5"
          title="High scores"
          intro="Fictional studios, fictional games, very real respect."
        >
          <Leaderboard />
        </Section>

        <Section id="quests" paper stage="QUEST LOG" eyebrow="CHAPTER 6" title="Your quest log" intro="Five quests between you and a live game.">
          <QuestLog />
        </Section>

        <Section
          id="codes"
          stage="CHEAT CODES"
          eyebrow="CHAPTER 7"
          title="Cheat codes"
          intro="The only ones we allow. This is how the SDK should feel, it isn't out yet."
        >
          <CheatCodes />
        </Section>

        <Section id="tavern" paper stage="THE TAVERN" eyebrow="CHAPTER 8" title="Word in the tavern" intro="Click the box. They have a lot to say.">
          <NpcDialog />
        </Section>

        <Section id="difficulty" stage="DIFFICULTY" eyebrow="CHAPTER 9" title="Choose your difficulty" intro="No refunds on Nightmare.">
          <Difficulty />
        </Section>

        <Section id="patch" paper stage="PATCH NOTES" eyebrow="CHAPTER 10" title="Patch notes" demo={false}>
          <PatchNotes />
        </Section>

        <ContinueScreen href="/login" />
      </main>

      <footer className={styles.footer}>
        <span>ANTEIKU — 1 PLAYER SO FAR</span>
        <span>INSERT COIN NOT REQUIRED</span>
      </footer>
    </>
  );
}
