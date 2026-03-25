import type { ModuleDelivery, ModuleEncryption, ModuleMode } from "@/lib/auth";

// The menu of a game, every new module adds a line here
export const gameModules: { id: string; label: string; path: string; deliveries: ModuleDelivery[] }[] = [
  { id: "auth", label: "Auth", path: "/auth", deliveries: ["reliable", "reliable_unordered"] },
];

export const modes: { id: ModuleMode; label: string; text: string }[] = [
  { id: "http", label: "HTTP", text: "Simple requests, nothing to keep open." },
  { id: "tcp", label: "TCP (Self)", text: "A live connection on our own message protocol." },
  { id: "udp", label: "UDP", text: "The lowest delay, on our own message protocol." },
];

export const encryptions: { id: ModuleEncryption; label: string; text: string }[] = [
  { id: "chacha20_poly1305", label: "ChaCha20-Poly1305", text: "The default, fast on every device." },
  { id: "aes_256_gcm", label: "AES-256-GCM", text: "Fast on chips with AES support." },
];

export const deliveries: { id: ModuleDelivery; label: string; text: string }[] = [
  { id: "reliable", label: "Reliable", text: "Always arrives, in the order it was sent." },
  { id: "reliable_unordered", label: "Reliable unordered", text: "Always arrives, the order can change." },
  { id: "sequenced", label: "Sequenced", text: "Only the newest message counts, old ones are dropped." },
  { id: "unreliable", label: "Unreliable", text: "The fastest, but a message can be lost." },
];

// Methods that are not ready show up in the list but can not be added
export const authMethods = [
  { id: "email_password", label: "Email and password", text: "Players sign up with an email address and a password.", ready: true },
  { id: "google", label: "Google", text: "Players sign in with their Google account.", ready: false },
  { id: "guest", label: "Guest", text: "Players start without an account.", ready: false },
];
