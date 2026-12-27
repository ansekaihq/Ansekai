import type { PageContent } from "@/lib/pages/types";

import colyseus from "./content/colyseus";
import epicOnlineServices from "./content/epic-online-services";
import firebaseAndSupabase from "./content/firebase-and-supabase";
import godot from "./content/godot";
import godotCloudSaves from "./content/godot-cloud-saves";
import godotMatchmaking from "./content/godot-matchmaking";
import godotMultiplayerWithoutPortForwarding from "./content/godot-multiplayer-without-port-forwarding";
import godotPlayerAccounts from "./content/godot-player-accounts";
import lagCompensation from "./content/lag-compensation";
import nakama from "./content/nakama";
import openSourceGameBackend from "./content/open-source-game-backend";
import photon from "./content/photon";
import playfab from "./content/playfab";
import selfHostAGameBackend from "./content/self-host-a-game-backend";
import serverAuthoritativeMovement from "./content/server-authoritative-movement";
import unity from "./content/unity";
import unityGamingServices from "./content/unity-gaming-services";
import web from "./content/web";
import websocketWebrtcWebtransport from "./content/websocket-webrtc-webtransport";

// What each page says, only the template imports it: the proxy and the footer need the list alone
export const pageContent: Record<string, PageContent> = {
  "/engines/godot": godot,
  "/engines/unity": unity,
  "/engines/web": web,
  "/compare/photon": photon,
  "/compare/nakama": nakama,
  "/compare/playfab": playfab,
  "/compare/colyseus": colyseus,
  "/compare/epic-online-services": epicOnlineServices,
  "/compare/firebase-and-supabase": firebaseAndSupabase,
  "/compare/unity-gaming-services": unityGamingServices,
  "/guides/godot-matchmaking": godotMatchmaking,
  "/guides/godot-player-accounts": godotPlayerAccounts,
  "/guides/godot-cloud-saves": godotCloudSaves,
  "/guides/godot-multiplayer-without-port-forwarding": godotMultiplayerWithoutPortForwarding,
  "/guides/server-authoritative-movement": serverAuthoritativeMovement,
  "/guides/lag-compensation": lagCompensation,
  "/guides/websocket-webrtc-webtransport": websocketWebrtcWebtransport,
  "/guides/self-host-a-game-backend": selfHostAGameBackend,
  "/guides/open-source-game-backend": openSourceGameBackend,
};
