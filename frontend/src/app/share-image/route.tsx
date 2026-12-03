import { readFile } from "node:fs/promises";
import { join } from "node:path";

import { ImageResponse } from "next/og";

import { landingContent } from "@/lib/landing";
import { fetchSite, originOf } from "@/lib/site";

// Read once, every card draws with the same font
const fonts = Promise.all([readFile(join(process.cwd(), "src/app/fonts/fredoka-500.woff")), readFile(join(process.cwd(), "src/app/fonts/fredoka-700.woff"))]);

// The picture of a shared link, 1200 by 630 like Discord, X and the rest expect, only words: the title, a sentence and the engines
export async function GET(request: Request) {
  const site = await fetchSite(request.headers.get("x-ansekai-client"));
  const c = landingContent(site.language, site.content);
  const [medium, bold] = await fonts;
  const host = new URL(originOf(request.headers)).host;
  const sentence = c.seo.description.split(/(?<=\.)\s/)[0];
  const engines = c.engines.items.slice(0, 4);

  return new ImageResponse(
    (
      <div style={{ display: "flex", flexDirection: "column", width: "100%", height: "100%", padding: "56px 64px", background: "#f6f3ee", fontFamily: "Fredoka", color: "#17151f" }}>
        <div style={{ display: "flex", alignItems: "center", justifyContent: "space-between" }}>
          <div style={{ display: "flex", alignItems: "center", gap: 14 }}>
            <svg width="44" height="44" viewBox="0 0 24 24">
              <rect width="24" height="24" rx="6" fill="#5b4bff" />
              <path d="M6.5 17.5 12 6.5l5.5 11" stroke="#fff" strokeWidth="3" strokeLinecap="round" strokeLinejoin="round" fill="none" />
            </svg>
            <span style={{ fontSize: 32, fontWeight: 700 }}>Ansekai</span>
          </div>
          <span style={{ fontSize: 24, fontWeight: 500, color: "#5d5966" }}>{host}</span>
        </div>

        <div style={{ display: "flex", marginTop: 52, maxWidth: 980, fontSize: 76, fontWeight: 700, lineHeight: 1.02, letterSpacing: -1.5 }}>{c.hero.title}</div>
        <div style={{ display: "flex", marginTop: 22, maxWidth: 920, fontSize: 27, fontWeight: 500, lineHeight: 1.35, color: "#5d5966" }}>{sentence}</div>

        {/* The engines, the same row the landing shows under the hero */}
        <div style={{ display: "flex", gap: 14, marginTop: "auto" }}>
          {engines.map((item) => (
            <div key={item.name} style={{ display: "flex", flexDirection: "column", flex: 1, padding: "18px 22px", borderRadius: 26, background: "#ffffff" }}>
              <span style={{ fontSize: 40, fontWeight: 700, lineHeight: 1.05, color: item.status === "ready" ? "#17151f" : "#a8a3b3" }}>{item.name}</span>
              <span style={{ marginTop: 6, fontSize: 18, fontWeight: 500, lineHeight: 1.25, color: item.status === "ready" ? "#1d6b34" : "#5d5966" }}>{item.state}</span>
            </div>
          ))}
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
