export type RoomConnection = { mode: "websocket" | "webtransport" | "tcp" | "udp"; delivery: "reliable" | "reliable_unordered" | "sequenced" | "unreliable"; encryption: string; keyExchange: string };

export type RoomTemplate = {
  id: string;
  name: string;
  tickRate: number;
  maxPlayers: number;
  emptyClose: number | null;
  lifetime: number;
  liveVersion: number | null;
  updatedAt: string;
  connection: RoomConnection;
  matchSize: number;
  matchWait: number;
  playersOpen: boolean;
};

export type RoomRecord = {
  id: string;
  template: string;
  node: string;
  region: string;
  tickRate: number;
  players: number;
  createdAt: string;
  closesAt: string;
  closedAt: string | null;
  closeReason: string | null;
};

export type RoomPlan = { maxTickRate: number; maxRooms: number };

// Seconds as people say them, a room lives from ten seconds to a day
export function duration(seconds: number) {
  if (seconds < 60) {
    return `${seconds} s`;
  }

  if (seconds < 3600) {
    const minutes = Math.round(seconds / 60);

    return `${minutes} min`;
  }

  const hours = seconds / 3600;

  return `${Number.isInteger(hours) ? hours : hours.toFixed(1)} h`;
}

// What is left of a room, it moves with the clock of the browser
export function timeLeft(closesAt: string, now: number) {
  return duration(Math.max(0, Math.round((new Date(closesAt).getTime() - now) / 1000)));
}

// A server is named by its address, the host is enough in a row
export function nodeName(node: string) {
  try {
    return new URL(node).host;
  } catch {
    return node;
  }
}

const reasons: Record<string, string> = {
  code: "Closed by its code",
  panel: "Closed from the panel",
  empty: "Empty",
  lifetime: "Its time was up",
  "the game is stopped": "The game stopped",
  "the server stopped": "The server stopped",
  "the game is gone": "The game is gone",
};

export function closeReason(reason: string | null) {
  if (!reason) {
    return "";
  }

  return reasons[reason] ?? (reason.startsWith("error: ") ? `Error: ${reason.slice(7)}` : reason);
}
