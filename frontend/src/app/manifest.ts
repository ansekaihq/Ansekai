import type { MetadataRoute } from "next";

// What a phone shows when the panel is added to its home screen
export default function manifest(): MetadataRoute.Manifest {
  return {
    name: "Ansekai",
    short_name: "Ansekai",
    description: "Open source backend for multiplayer games",
    start_url: "/dashboard",
    display: "standalone",
    background_color: "#f6f3ee",
    theme_color: "#5b4bff",
    icons: [{ src: "/icon.svg", sizes: "any", type: "image/svg+xml" }],
  };
}
