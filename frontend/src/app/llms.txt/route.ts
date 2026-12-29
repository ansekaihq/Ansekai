import { headers } from "next/headers";

import { landingContent } from "@/lib/landing";
import { legalPaths } from "@/lib/legal";
import { listed, monthlyPrice, plansOnShow, publicOffers } from "@/lib/listing";
import { groupNames, pageGroups, pages, siteAddress } from "@/lib/pages";
import { cardsOf } from "@/lib/plan-cards";
import { freePlan } from "@/lib/plans";
import { getSite, siteOrigin } from "@/lib/site";

const legalNames = { terms: "Terms of Service", privacy: "Privacy Policy", refunds: "Refund Policy" } as const;

// What a language model reads first about this site, as llmstxt.org describes: what Ansekai is, its plans and where the rest is written
export async function GET() {
  const [site, origin, offers] = await Promise.all([getSite(), siteOrigin(), publicOffers((await headers()).get("x-ansekai-client"))]);

  if (!listed(site)) {
    return new Response("Not found\n", { status: 404, headers: { "Content-Type": "text/plain; charset=utf-8", "Cache-Control": "no-store" } });
  }

  const { seo, pricing } = landingContent("en", site.content);
  const cards = cardsOf(pricing, plansOnShow(site, offers), "en");
  const docs = (site.docsUrl ?? "").replace(/\/+$/, "");
  const lines = [
    "# Ansekai",
    "",
    `> ${seo.description}`,
    "",
    "Ansekai is a backend for multiplayer games: accounts, player saves, a realtime database, files, a cache, texts in every language and remote config, Luau code on the server, rooms with lag compensation and physics that check every move of a player against a level exported from Unity or Godot, and a web panel. It runs on one server or on many servers in many regions, rooms open in the region of their players. A game can connect its own mail account: players get codes for a forgotten password and a proven email from it, and code on the server sends mails from templates made in the panel. Game clients reach it with the SDKs for Godot, Unity, the web and C. The server is open source under the AGPL-3.0, the SDKs under MIT.",
    "",
    "Content, the texts in every language and the remote config, only answers over HTTP: a game asks once at its start and the ETag of the answer turns an unchanged version into a 304 with nothing more, a cache that HTTP has by itself and a socket would have to build again. It has the settings of every module: SDK access, rate limits and lists of addresses. Players read it with the game key before signing in, so it holds nothing secret.",
    "",
  ];

  if (docs) {
    lines.push(
      "## Documentation",
      "",
      `- [Documentation for models](${docs}/llms.txt): every page of the docs in a line, each one also as Markdown`,
      `- [The whole documentation](${docs}/llms-full.txt): every page in one file`,
      `- [Docs](${docs}/): the documentation for people`,
      "",
    );
  }

  if (cards.length > 0) {
    lines.push(
      "## Plans",
      "",
      "Every plan includes some use a month, above it only what the developer allows in the overage limits, charged every week.",
      "",
      ...cards.map((card) => {
        const price = monthlyPrice(card, offers);

        return `- **${card.name}**: ${card.id === freePlan ? "free" : `${price.amount} ${price.currency} a month`}. ${card.perks.join(", ")}.`;
      }),
      "",
      `More on the plans: [Pricing](${origin}/#pricing)`,
      "",
    );
  }

  lines.push(
    "## Site",
    "",
    `- [Ansekai](${origin}/): the landing, what Ansekai does and its plans`,
    `- [Sign in](${origin}/login): the panel where games are made and run`,
    ...Object.entries(legalPaths).map(([document, path]) => `- [${legalNames[document as keyof typeof legalNames]}](${origin}${path})`),
    "",
    ...pageGroups.flatMap((group) => [`## ${groupNames.en[group]}`, "", ...pages.filter((page) => page.group === group).map((page) => `- [${page.heading}](${siteAddress}${page.path}): ${page.description}`), ""]),
  );

  return new Response(lines.join("\n"), { headers: { "Content-Type": "text/plain; charset=utf-8", "Cache-Control": "public, max-age=60" } });
}
