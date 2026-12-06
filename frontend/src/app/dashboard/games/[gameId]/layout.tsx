import { Suspense } from "react";

import { getGame } from "@/lib/auth";
import { dictionaries } from "@/lib/i18n";
import { getSite } from "@/lib/site";

import styles from "./game.module.css";
import { GameMenu } from "./game-menu";
import { DeleteGame } from "./delete-game";
import { KeepOpen } from "./keep-open";

export default function GameLayout({ children, params }: LayoutProps<"/dashboard/games/[gameId]">) {
  return (
    <div className={styles.shell}>
      <Suspense fallback={<aside />}>
        <Menu params={params} />
      </Suspense>

      <div className={styles.content}>
        <Suspense fallback={null}>
          <Content params={params}>{children}</Content>
        </Suspense>
      </div>
    </div>
  );
}

async function Menu({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;

  return <GameMenu gameId={gameId} />;
}

// A game over the game limit of the plan opens, but every button and field in it is off and its players are cut
// The notice stays outside of that, it is where the owner picks the game that stays open
async function Content({ params, children }: { params: Promise<{ gameId: string }>; children: React.ReactNode }) {
  const { gameId } = await params;
  const [site, game] = await Promise.all([getSite(), getGame(gameId)]);

  if (!game?.locked) {
    return children;
  }

  const words = dictionaries[site.language].dashboard;

  return (
    <>
      <div className={styles.lockedTop}>
        <div className={styles.lockedNotice} role="alert">
          <p>{words.gameLocked}</p>
          <KeepOpen gameId={gameId} label={words.keepOpen} failed={words.keepOpenFailed} />
        </div>
        <DeleteGame gameId={gameId} name={game.name} />
      </div>
      <fieldset className={styles.locked} disabled>
        {children}
      </fieldset>
    </>
  );
}
