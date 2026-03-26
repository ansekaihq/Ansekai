import styles from "../game.module.css";

export type LoopStats = { ticks: number; skipped: number; errors: number; averageMicros: number; memory: number };

export type LoopSummary = {
  id: string;
  name: string;
  tickRate: number;
  running: boolean;
  liveVersion: number | null;
  lastError: string | null;
  updatedAt: string;
  stats: LoopStats | null;
};

export type LoopPlan = { maxLoops: number; maxTickRate: number; budgetMs: number };

export function LoopState({ loop }: { loop: LoopSummary }) {
  if (loop.lastError) {
    return (
      <span className={`${styles.loopState} ${styles.loopFailed}`}>
        <i aria-hidden="true" />
        Stopped by an error
      </span>
    );
  }

  return (
    <span className={`${styles.loopState} ${loop.running ? styles.loopOn : ""}`}>
      <i aria-hidden="true" />
      {loop.running ? "Running" : loop.liveVersion === null ? "Draft" : "Stopped"}
    </span>
  );
}

const minutesInMonth = 30 * 24 * 60;

// What the memory of a loop would cost if it stayed like this for a whole month
export function monthlyCost(bytes: number, dollarsPerMegabyteMinute: number) {
  return `$${((bytes / 1e6) * minutesInMonth * dollarsPerMegabyteMinute).toFixed(2)}`;
}

export function megabytes(bytes: number) {
  return `${(bytes / 1e6).toFixed(1)} MB`;
}
