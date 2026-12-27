import type { BrowserMode, DataAccess, ModuleDelivery, ModuleEncryption, ModuleKeyExchange, ModuleMode, ModuleToken, RealtimeAccess, StorageAccess } from "@/lib/auth";

// Parts of the menu, a module names the one it sits in
export const moduleGroups = [
  { id: "auth", label: "Auth" },
  { id: "storage", label: "Storage" },
  { id: "server", label: "Server" },
] as const;

// The menu of a game, every new module adds a line here
// A module that streams, like the bytes of files, takes no TCP or UDP, and one that is only HTTP shows no choice of connection
export const gameModules: { id: string; label: string; path: string; group: (typeof moduleGroups)[number]["id"]; deliveries: ModuleDelivery[]; streams?: boolean; httpOnly?: boolean }[] = [
  { id: "auth", label: "Authentication", path: "/auth", group: "auth", deliveries: ["reliable", "reliable_unordered"] },
  { id: "data", label: "Player Data", path: "/data", group: "storage", deliveries: ["reliable", "reliable_unordered"] },
  { id: "realtime", label: "Realtime Database", path: "/realtime", group: "storage", deliveries: ["reliable", "reliable_unordered"] },
  { id: "storage", label: "Files", path: "/storage", group: "storage", deliveries: ["reliable", "reliable_unordered"], streams: true },
  { id: "cache", label: "Cache", path: "/cache", group: "storage", deliveries: ["reliable", "reliable_unordered"] },
  { id: "content", label: "Content", path: "/content", group: "storage", deliveries: ["reliable"], httpOnly: true },
  { id: "plugins", label: "Plugins", path: "/plugins", group: "server", deliveries: ["reliable", "reliable_unordered"] },
  { id: "loops", label: "Loops", path: "/loops", group: "server", deliveries: [] },
  { id: "rooms", label: "Rooms", path: "/rooms", group: "server", deliveries: [] },
  { id: "worlds", label: "Worlds", path: "/worlds", group: "server", deliveries: [] },
  { id: "mail", label: "Mail", path: "/mail", group: "server", deliveries: [] },
];

export const modes: { id: ModuleMode; label: string; text: string }[] = [
  { id: "http", label: "HTTP", text: "Simple requests, nothing to keep open." },
  { id: "websocket", label: "WebSocket", text: "A live connection that works in browsers too." },
  { id: "webtransport", label: "WebTransport", text: "UDP in browsers, the WebSocket where UDP is blocked." },
  { id: "tcp", label: "TCP", text: "A live connection that keeps the order." },
  { id: "udp", label: "UDP", text: "The lowest delay, for fast moving games." },
];

// A browser can't open TCP or UDP, these stand in for them
export const browserModes: { id: BrowserMode; label: string; text: string }[] = [
  { id: "webtransport", label: "WebTransport", text: "UDP in the browser, the closest to what native clients get." },
  { id: "websocket", label: "WebSocket", text: "Works on every network, also where UDP is blocked." },
];

export const encryptions: { id: ModuleEncryption; label: string; text: string }[] = [
  { id: "chacha20_poly1305", label: "ChaCha20-Poly1305", text: "The default, fast on every device." },
  { id: "aes_256_gcm", label: "AES-256-GCM", text: "Fast on chips with AES support." },
  { id: "aes_128_gcm", label: "AES-128-GCM", text: "A little faster, a shorter key." },
  { id: "aes_256_gcm_siv", label: "AES-256-GCM-SIV", text: "Stays safe if a nonce ever repeats." },
  { id: "aes_128_gcm_siv", label: "AES-128-GCM-SIV", text: "The same with a shorter key." },
  { id: "aria_256_gcm", label: "ARIA-256-GCM", text: "The Korean standard, for local rules." },
];

export const keyExchanges: { id: ModuleKeyExchange; label: string; text: string }[] = [
  { id: "tls", label: "TLS", text: "The key travels inside TLS, nothing more to do." },
  { id: "ml_kem_512", label: "ML-KEM-512 (Kyber512)", text: "Level 1, the smallest messages." },
  { id: "ml_kem_768", label: "ML-KEM-768 (Kyber768)", text: "Level 3, the recommended balance." },
  { id: "ml_kem_1024", label: "ML-KEM-1024 (Kyber1024)", text: "Level 5, the strongest." },
];

export const tokenTypes: { id: ModuleToken["type"]; label: string; text: string }[] = [
  { id: "opaque", label: "Opaque", text: "Random text that only this server can read. The safe default." },
  { id: "jwt_hs256", label: "JWT (HS256)", text: "Holds the player inside, signed with a secret of this server." },
  { id: "jwt_eddsa", label: "JWT (EdDSA)", text: "Your game servers can check it with the public key." },
  { id: "paseto_v4_public", label: "PASETO v4", text: "Like JWT (EdDSA) with a stricter format." },
];

export const deliveries: { id: ModuleDelivery; label: string; text: string }[] = [
  { id: "reliable", label: "Reliable", text: "Always arrives, in the order it was sent." },
  { id: "reliable_unordered", label: "Reliable unordered", text: "Always arrives, the order can change." },
  { id: "sequenced", label: "Sequenced", text: "Only the newest message counts, old ones are dropped." },
  { id: "unreliable", label: "Unreliable", text: "The fastest, but a message can be lost." },
];

export const dataAccess: { id: DataAccess; label: string; text: string }[] = [
  { id: "private", label: "Private", text: "Only the player reads and writes it." },
  { id: "public", label: "Public", text: "Every player reads it, only its player writes." },
  { id: "server", label: "Server", text: "The player only reads it. For gold, ranks and anything players could cheat." },
];

export const realtimeAccess: { id: RealtimeAccess; label: string; text: string }[] = [
  { id: "public", label: "Public", text: "Everyone with the game key reads it, even before signing in." },
  { id: "players", label: "Players", text: "Signed in players read it." },
  { id: "shared", label: "Shared", text: "Signed in players read and write it." },
  { id: "server", label: "Server", text: "Clients can't see it." },
];

export const storageAccess: { id: StorageAccess; label: string; text: string }[] = [
  { id: "private", label: "Private", text: "Only the player who uploaded it." },
  { id: "players", label: "Players", text: "Every signed in player of the game." },
  { id: "public", label: "Public", text: "Anyone with the game key, it can sit in an img tag." },
];

// Methods that are not ready show up in the list but can not be added
export const authMethods = [
  { id: "email_password", label: "Email and password", text: "Players sign up with an email address and a password.", ready: true },
  { id: "google", label: "Google", text: "Players sign in with their Google account. A guest can add it later and keep everything.", ready: true },
  { id: "guest", label: "Guest", text: "Players start without an account. With email and password on, a guest can add them later and keep everything.", ready: true },
];
