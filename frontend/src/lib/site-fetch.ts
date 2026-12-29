import type { SavedHero } from "@/lib/hero";
import { isLanguage, type Language } from "@/lib/i18n";
import type { PublicJam, ShownJams } from "@/lib/jams";
import type { Legal } from "@/lib/legal";

// Kept apart from the helpers of pages, the proxy runs it before any page and can't read their headers

export type Site = {
  setup: boolean;
  local: boolean; // The request came from the machine the server runs on
  setupToken?: boolean; // The setup asks for the code install.sh printed
  language: Language;
  public: boolean;
  landing: boolean;
  signIn: boolean;
  signUp: boolean;
  content: unknown;
  hero?: SavedHero; // The scenes behind the headline of the landing, only those that are shown
  role: "main" | "node"; // A node has no site, every page of it is missing
  unlimited?: boolean; // Everyone has every limit lifted, there are no plans to buy
  preRegistration?: boolean; // A sign up leaves a request that the admin lets in
  planRequests?: boolean; // Accounts may ask the admin for a plan with a form
  readyMail?: boolean; // Games can write to their players from an address of ours
  docsUrl?: string; // The docs of this site, empty hides the link of the landing
  legal?: Legal; // Who sells through this site, the legal pages name it
};

export const backendUrl = process.env.ANSEKAI_BACKEND_URL ?? "http://127.0.0.1:4000";

// The backend believes the visitor a request of the panel names only with the secret install.sh wrote for this machine.
// A request without a visitor, like one of next start without server.mjs, sends neither: it is a stranger, never this machine
export function backendHeaders(client: string | null): Record<string, string> {
  return client ? { "x-ansekai-frontend": process.env.ANSEKAI_FRONTEND_SECRET ?? "", "x-ansekai-client": client } : {};
}

// A backend that can't be reached keeps the site closed, a private site must never open because its server is down
export const fallbackSite: Site = { setup: true, local: false, language: "en", public: false, landing: false, signIn: false, signUp: false, content: {}, role: "main" };

// Ask the backend, the address of the visitor goes along so it can tell this machine from the internet
export async function fetchSite(client: string | null): Promise<Site> {
  try {
    const response = await fetch(`${backendUrl}/api/site`, {
      headers: backendHeaders(client),
      cache: "no-store",
    });

    if (!response.ok) {
      return fallbackSite;
    }

    // A closed site only tells a stranger that it is closed, the rest stays at the closed defaults
    const site = { ...fallbackSite, ...((await response.json()) as Partial<Site>) };

    return { ...site, language: isLanguage(site.language) ? site.language : "en" };
  } catch {
    return fallbackSite;
  }
}

// The game jams the landing names. None when they can't be told right now, the landing is there without them
export async function fetchShownJams(client: string | null): Promise<ShownJams | null> {
  try {
    const response = await fetch(`${backendUrl}/api/jams/shown`, { headers: backendHeaders(client), cache: "no-store" });

    return response.ok ? ((await response.json()) as ShownJams) : null;
  } catch {
    return null;
  }
}

// What anyone may know of a game jam. Null means that there is no such jam, undefined that it can't be told right now
export async function fetchJam(slug: string, client: string | null): Promise<PublicJam | null | undefined> {
  try {
    const response = await fetch(`${backendUrl}/api/jam?slug=${encodeURIComponent(slug)}`, { headers: backendHeaders(client), cache: "no-store" });

    if (response.status === 404) {
      return null;
    }

    return response.ok ? ((await response.json()) as PublicJam) : undefined;
  } catch {
    return undefined;
  }
}

// The admin side answers only the admin that knows its path, anything else is a missing page
export async function adminState(path: string, cookie: string, client: string | null): Promise<AdminState | null> {
  try {
    const response = await fetch(`${backendUrl}/api/admin/state`, {
      headers: { cookie, "x-ansekai-admin": path, ...backendHeaders(client) },
      cache: "no-store",
    });

    return response.ok ? ((await response.json()) as AdminState) : null;
  } catch {
    return null;
  }
}

export type AdminState = Site & { adminPath: string; region: string; nodeName: string; nameLocked: boolean; heartbeatUrl?: string; secondStep?: boolean };

// What gossip heard of a member, lastSeen is in milliseconds and 0 means never
// Software is the build a member runs and protocol the formats it reads, both empty until it said so
export type NetworkMember = {
  name: string;
  role: string;
  region: string;
  joinedAt: string;
  status: "alive" | "suspect" | "dead" | "unknown";
  lastSeen: number;
  software: string;
  protocol: [number, number] | null;
  peerPort: number | null;
  // A member that takes a new release: no new rooms, the rooms it has end by the deadline, in milliseconds
  update: { deadline: number; rooms: number } | null;
  // Signs with a key of its own that the main signed into its certificate, a member from before only has the key of gossip
  signs: boolean;
};

export type PeerTransport = "http" | "tcp" | "quic";

// What the calls of this server to other members did on each transport since it started
export type TransportCounts = { calls: number; fellBack: number; averageUs: number };

// Format is what the network speaks now, newestFormat what this build could speak if every member read it
export type NetworkInvite = { id: string; name: string; expiresAt: string };

export type NetworkState = {
  network: string;
  invites: NetworkInvite[]; // Codes for new servers that are still good, a code itself is only shown once
  name: string;
  members: NetworkMember[];
  format: number;
  newestFormat: number;
  transport: PeerTransport;
  transports: Record<PeerTransport, TransportCounts>;
};

// The network page of the admin side, behind the same check as the rest of it
export async function adminNetwork(path: string, cookie: string, client: string | null): Promise<NetworkState | null> {
  try {
    const response = await fetch(`${backendUrl}/api/admin/network`, {
      headers: { cookie, "x-ansekai-admin": path, ...backendHeaders(client) },
      cache: "no-store",
    });

    return response.ok ? ((await response.json()) as NetworkState) : null;
  } catch {
    return null;
  }
}
