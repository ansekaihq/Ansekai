import type { ModuleDelivery } from "@/lib/auth";

// The menu of a game, every new module adds a line here
export const gameModules: { id: string; label: string; path: string; deliveries: ModuleDelivery[] }[] = [
  { id: "auth", label: "Auth", path: "/auth", deliveries: ["reliable", "reliable_unordered"] },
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
