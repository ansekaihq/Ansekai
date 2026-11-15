"use client";

import { useEffect, useState } from "react";

// A region of the network as the server tells it, the probe is a server of it to ping and empty is the server of this site
type Region = { name: string; servers: number; healthy: number; probe: string | null };

// With what this browser measured: the median of the rounds and how much they wander
export type MeasuredRegion = Region & { ping: number | null; jitter: number | null };

const rounds = 5;

async function measure(probe: string): Promise<{ ping: number | null; jitter: number | null }> {
  const times: number[] = [];

  for (let round = 0; round < rounds; round++) {
    const started = performance.now();

    try {
      const response = await fetch(`${probe}/api/network/ping`, { cache: "no-store" });

      if (!response.ok) {
        break;
      }

      times.push(performance.now() - started);
    } catch {
      break;
    }
  }

  // The first round also opens the connection, it doesn't count when others came
  const settled = times.length > 1 ? times.slice(1) : times;

  if (settled.length === 0) {
    return { ping: null, jitter: null };
  }

  const sorted = [...settled].sort((first, second) => first - second);
  const middle = Math.floor(sorted.length / 2);
  const median = sorted.length % 2 === 1 ? sorted[middle]! : (sorted[middle - 1]! + sorted[middle]!) / 2;
  const differences = settled.slice(1).map((time, index) => Math.abs(time - settled[index]!));

  return {
    ping: Math.round(median),
    jitter: differences.length > 0 ? Math.round(differences.reduce((sum, value) => sum + value, 0) / differences.length) : null,
  };
}

// Asked once for the whole page, every part of it that shows regions shares the answer
let regions: Promise<MeasuredRegion[]> | null = null;
let listed: Promise<MeasuredRegion[]> | null = null;

function list(): Promise<MeasuredRegion[]> {
  listed ??= fetch("/api/site/regions", { cache: "no-store" })
    .then((response) => response.json() as Promise<{ regions: Region[] }>)
    .then((body) => body.regions.map((region) => ({ ...region, ping: null, jitter: null })))
    .catch(() => []);

  return listed;
}

function measured(): Promise<MeasuredRegion[]> {
  regions ??= list().then(async (all) => {
    const done = await Promise.all(all.map(async (region) => ({ ...region, ...(region.probe === null ? { ping: null, jitter: null } : await measure(region.probe)) })));

    return done.sort((first, second) => (first.ping ?? Infinity) - (second.ping ?? Infinity));
  });

  return regions;
}

// The regions of the network, first as they are listed and then with their pings, null while nothing came
export function useRegions(): MeasuredRegion[] | null {
  const [state, setState] = useState<MeasuredRegion[] | null>(null);

  useEffect(() => {
    let gone = false;

    void list().then((all) => !gone && setState((current) => current ?? all));
    void measured().then((all) => !gone && setState(all));

    return () => {
      gone = true;
    };
  }, []);

  return state;
}
