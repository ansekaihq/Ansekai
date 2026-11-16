import { readFile } from "node:fs/promises";
import { join } from "node:path";

import { ImageResponse } from "next/og";

import { landingContent } from "@/lib/landing";
import { fetchSite } from "@/lib/site";

// Read once, every card draws with the same font and the same island
const files = Promise.all([
  readFile(join(process.cwd(), "src/app/fonts/fredoka-500.woff")),
  readFile(join(process.cwd(), "src/app/fonts/fredoka-700.woff")),
  readFile(join(process.cwd(), "public/landing/share-world.jpg")),
]);

// The picture of a shared link, 1200 by 630 like Discord, X and the rest expect, with the words of the landing
export async function GET(request: Request) {
  const site = await fetchSite(request.headers.get("x-ansekai-client"));
  const c = landingContent(site.language, site.content);
  const [medium, bold, world] = await files;
  const pills = [c.features.matchmaking.title, c.rooms.rewind.title, c.features.saves.title];

  return new ImageResponse(
    (
      <div style={{ display: "flex", width: "100%", height: "100%", background: "#f6f3ee", fontFamily: "Fredoka", color: "#17151f" }}>
        <div style={{ display: "flex", flexDirection: "column", width: 580, padding: "56px 0 52px 64px" }}>
          <div style={{ display: "flex", alignItems: "center", gap: 14 }}>
            <svg width="44" height="44" viewBox="0 0 24 24">
              <rect width="24" height="24" rx="6" fill="#5b4bff" />
              <path d="M6.5 17.5 12 6.5l5.5 11" stroke="#fff" strokeWidth="3" strokeLinecap="round" strokeLinejoin="round" fill="none" />
            </svg>
            <span style={{ fontSize: 32, fontWeight: 700 }}>Ansekai</span>
          </div>

          <div style={{ display: "flex", marginTop: 40, fontSize: 60, fontWeight: 700, lineHeight: 1.04, letterSpacing: -1 }}>{c.hero.title}</div>

          <div style={{ display: "flex", flexWrap: "wrap", gap: 10, marginTop: "auto" }}>
            {pills.map((pill) => (
              <span key={pill} style={{ padding: "9px 18px", borderRadius: 999, background: "#ffffff", fontSize: 20, fontWeight: 500 }}>
                {pill}
              </span>
            ))}
          </div>
        </div>

        {/* The island of the hero, peeking out of the corner like a window that goes on */}
        <div style={{ display: "flex", position: "absolute", left: 610, top: 196, width: 680, height: 442, borderRadius: 44, overflow: "hidden", background: "#b3e0f0" }}>
          {/* eslint-disable-next-line @next/next/no-img-element -- satori draws plain img elements */}
          <img src={`data:image/jpeg;base64,${world.toString("base64")}`} width={680} height={442} style={{ objectFit: "cover" }} alt="" />
        </div>
      </div>
    ),
    {
      width: 1200,
      height: 630,
      fonts: [
        { name: "Fredoka", data: medium, weight: 500, style: "normal" },
        { name: "Fredoka", data: bold, weight: 700, style: "normal" },
      ],
      headers: { "Cache-Control": "public, max-age=600" },
    },
  );
}
