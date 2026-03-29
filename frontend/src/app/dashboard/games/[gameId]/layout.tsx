import { Suspense } from "react";

import styles from "./game.module.css";
import { GameMenu } from "./game-menu";

export default function GameLayout({ children, params }: LayoutProps<"/dashboard/games/[gameId]">) {
  return (
    <div className={styles.shell}>
      <Suspense fallback={<aside className={styles.menu} />}>
        <Menu params={params} />
      </Suspense>

      <div className={styles.content}>{children}</div>
    </div>
  );
}

async function Menu({ params }: { params: Promise<{ gameId: string }> }) {
  const { gameId } = await params;

  return <GameMenu gameId={gameId} />;
}
