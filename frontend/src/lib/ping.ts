// How long a ping takes from this browser to a server, the panel and the regions of rooms show it
const pingRounds = 3; // The best of a few, after one that opens the connection

// A region is the closest only when it is clearly faster, a few milliseconds are noise
export const closestMargin = 10; // Milliseconds

export async function timePing(probe: string): Promise<number | null> {
  const address = `${probe}/api/network/ping`;

  try {
    await fetch(address, { cache: "no-store" });

    let best = Number.POSITIVE_INFINITY;

    for (let round = 0; round < pingRounds; round++) {
      const start = performance.now();
      const response = await fetch(address, { cache: "no-store" });

      if (!response.ok) {
        return null;
      }

      best = Math.min(best, performance.now() - start);
    }

    return Math.max(1, Math.round(best));
  } catch {
    return null;
  }
}

export function speedOf(ping: number) {
  return ping < 80 ? "fast" : ping < 180 ? "ok" : "slow";
}

