import type { Language } from "@/lib/i18n";

// The pages a search leads to: one for each engine, honest comparisons and guides. English only and the same for everybody
// This file stays small, the proxy reads it with every request. What the pages say is in content/, only the template imports that

// Every copy of Ansekai has these pages, the ones of this address are the original: canonical, sitemap and llms.txt name it
export const siteAddress = "https://ansekai.dev";
export const docsAddress = "https://docs.ansekai.dev";

// The plans these pages name with their price, as fixed text like everything on them. The page Plans of the admin side says so once the server sells them for another price
export const namedPlans = [
  { name: "Studio", cents: 4900 },
  { name: "Live", cents: 29900 },
];

export type PageGroup = "engines" | "compare" | "guides";

// Label is the short text of a link, title the whole <title> with 60 letters at most, description has 120 to 155
export type PageInfo = { path: string; group: PageGroup; label: string; title: string; heading: string; description: string; updated: string };

export const pages: PageInfo[] = [
  {
    path: "/engines/godot",
    group: "engines",
    label: "Godot",
    title: "Multiplayer backend for Godot • Ansekai",
    heading: "Multiplayer backend for Godot",
    description: "Player accounts, cloud saves, matchmaking and server rooms for Godot 4.5 and newer, called from GDScript. Open source, hosted or on your own server.",
    updated: "2026-12-26",
  },
  {
    path: "/engines/unity",
    group: "engines",
    label: "Unity",
    title: "Multiplayer backend for Unity • Ansekai",
    heading: "Multiplayer backend for Unity",
    description: "Player accounts, cloud saves, matchmaking and server rooms for Unity 2021.3 and newer in C#, WebGL included. Open source, hosted or on your own server.",
    updated: "2026-12-26",
  },
  {
    path: "/engines/web",
    group: "engines",
    label: "Web games",
    title: "Multiplayer backend for web games in TypeScript • Ansekai",
    heading: "Multiplayer backend for web games in TypeScript",
    description: "Add player accounts, saves, matchmaking and server rooms to a browser game in TypeScript or JavaScript. One npm package, open source, hosted or your own.",
    updated: "2026-12-26",
  },
  {
    path: "/compare/photon",
    group: "compare",
    label: "Photon",
    title: "Photon Engine alternative: Ansekai and Photon compared",
    heading: "Photon Engine alternative: Ansekai and Photon compared",
    description: "Photon Engine and Ansekai side by side: netcode, server code, accounts, regions, self hosting and prices in December 2026, and when Photon is better.",
    updated: "2026-12-26",
  },
  {
    path: "/compare/nakama",
    group: "compare",
    label: "Nakama",
    title: "Nakama alternative: Ansekai and Nakama compared",
    heading: "Nakama alternative: Ansekai and Nakama compared",
    description: "Two open source game servers you can host yourself. Licence, engines, matches, matchmaking, clusters and prices, and when Nakama is the better choice.",
    updated: "2026-12-26",
  },
  {
    path: "/compare/playfab",
    group: "compare",
    label: "PlayFab",
    title: "PlayFab open source alternative: Ansekai and PlayFab",
    heading: "PlayFab open source alternative: Ansekai and PlayFab compared",
    description: "An open source alternative to PlayFab: what Ansekai covers, what you lose when you leave PlayFab, and the prices of both in December 2026, with sources.",
    updated: "2026-12-26",
  },
  {
    path: "/compare/colyseus",
    group: "compare",
    label: "Colyseus",
    title: "Colyseus alternative: Ansekai and Colyseus compared",
    heading: "Colyseus alternative: Ansekai and Colyseus compared",
    description: "Colyseus or Ansekai for a room based multiplayer game? Server language, state sync, netcode, accounts, engines and prices compared, with sources.",
    updated: "2026-12-26",
  },
  {
    path: "/compare/epic-online-services",
    group: "compare",
    label: "Epic Online Services",
    title: "Epic Online Services alternative: Ansekai and EOS",
    heading: "Epic Online Services alternative: Ansekai and EOS compared",
    description: "Epic Online Services is free and strong at peer to peer, voice and anti-cheat. See where it stops, what Ansekai does instead, and when to take EOS.",
    updated: "2026-12-26",
  },
  {
    path: "/compare/firebase-and-supabase",
    group: "compare",
    label: "Firebase and Supabase",
    title: "Firebase or Supabase for a multiplayer game?",
    heading: "Firebase or Supabase for a multiplayer game?",
    description: "Firebase and Supabase work for turn based games, accounts and saves. See the limits for fast multiplayer, with prices of December 2026 and sources.",
    updated: "2026-12-26",
  },
  {
    path: "/compare/unity-gaming-services",
    group: "compare",
    label: "Unity Gaming Services",
    title: "Unity Multiplay hosting has ended: what to use now",
    heading: "Unity Multiplay hosting has ended: what to use now",
    description: "Unity stopped Multiplay server hosting on 1 April 2026. Relay, Lobby and Matchmaker stay. Here are the hosts and backends to use for servers now.",
    updated: "2026-12-26",
  },
  {
    path: "/guides/godot-matchmaking",
    group: "guides",
    label: "Matchmaking in Godot",
    title: "How to add matchmaking to a Godot game",
    heading: "How to add matchmaking to a Godot game",
    description: "Add matchmaking to a Godot 4 game step by step: a waiting line on the server, a room for two players, the full GDScript and Luau code, and the limits.",
    updated: "2026-12-26",
  },
  {
    path: "/guides/godot-player-accounts",
    group: "guides",
    label: "Player accounts in Godot",
    title: "How to add login and player accounts to a Godot game",
    heading: "How to add login and player accounts to a Godot game",
    description: "Add guest play, email login and Google sign in to a Godot 4 game. Full GDScript code, how guests keep their progress, and what you still do yourself.",
    updated: "2026-12-26",
  },
  {
    path: "/guides/godot-cloud-saves",
    group: "guides",
    label: "Cloud saves in Godot",
    title: "How to add cloud saves to a Godot game",
    heading: "How to add cloud saves to a Godot game",
    description: "Save player progress online in Godot and load it on another device. Full GDScript code with a local copy, version checks and a choice when saves clash.",
    updated: "2026-12-26",
  },
  {
    path: "/guides/godot-multiplayer-without-port-forwarding",
    group: "guides",
    label: "Godot without port forwarding",
    title: "Godot multiplayer without port forwarding",
    heading: "Godot multiplayer without port forwarding",
    description: "Why a friend can't join your Godot game over the internet, the ways around port forwarding compared, and a working example with room codes in GDScript.",
    updated: "2026-12-26",
  },
  {
    path: "/guides/server-authoritative-movement",
    group: "guides",
    label: "Server authoritative movement",
    title: "Server authoritative movement in Godot and Unity",
    heading: "Server authoritative movement in Godot and Unity",
    description: "Let the server check every move of a player: export the level, set the shape and the top speed, and take back moves through walls, in Godot and in Unity.",
    updated: "2026-12-26",
  },
  {
    path: "/guides/lag-compensation",
    group: "guides",
    label: "Lag compensation",
    title: "How to add lag compensation to a shooter",
    heading: "How to add lag compensation to a shooter",
    description: "How lag compensation works and how to add it: record hit shapes each tick, send the time the shooter saw, and check the shot in the past with Luau code.",
    updated: "2026-12-26",
  },
  {
    path: "/guides/websocket-webrtc-webtransport",
    group: "guides",
    label: "WebSocket, WebRTC or WebTransport",
    title: "WebSocket, WebRTC or WebTransport for a browser game?",
    heading: "WebSocket, WebRTC or WebTransport for a browser game?",
    description: "WebSocket works everywhere, WebRTC connects players directly, WebTransport brings UDP to browsers. What each needs, and which one fits your browser game.",
    updated: "2026-12-26",
  },
  {
    path: "/guides/self-host-a-game-backend",
    group: "guides",
    label: "Self host a game backend",
    title: "How to self host a game backend on your own server",
    heading: "How to self host a game backend on your own server",
    description: "What a game backend needs on your own server, the steps to install Ansekai on Debian or Ubuntu, and what you look after: backups, updates, ports and mail.",
    updated: "2026-12-26",
  },
  {
    path: "/guides/open-source-game-backend",
    group: "guides",
    label: "Open source game backends",
    title: "Open source game backends: licences, engines and hosting",
    heading: "Open source game backends: licences, engines and hosting",
    description: "Nakama, Colyseus, Talo, Elements, Ansekai and Supabase side by side: licence, engines, server code, self hosting and hosted prices, checked December 2026.",
    updated: "2026-12-26",
  },
];

export const pagePaths = new Set(pages.map((page) => page.path));

export const pageGroups: PageGroup[] = ["engines", "compare", "guides"];

// The pages are English, the names of the groups follow the language of the landing
export const groupNames: Record<Language, Record<PageGroup, string>> = {
  en: { engines: "Engines", compare: "Comparisons", guides: "Guides" },
  tr: { engines: "Motorlar", compare: "Karşılaştırmalar", guides: "Rehberler" },
};
