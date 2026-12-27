import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  checked: "2026-12-26",
  answer:
    "Nakama, Colyseus, Talo, Namazu Elements and Ansekai are open source backends made for games, and Supabase is a general one that some games use. Nakama fits most teams that want a long history and many engines, Colyseus fits TypeScript teams, Talo fits games that need accounts, leaderboards, saves or a friends list but no game server, and Ansekai fits games that want matches, physics and saves in one panel. We make Ansekai, so this page also says where the others are better.",
  sections: [
    {
      heading: "The backends side by side",
      blocks: [
        {
          table: {
            head: ["", "Licence", "Engines", "Your server code", "Run it yourself"],
            rows: [
              ["Nakama", "Apache 2.0", "Unity, Unreal, Godot, Defold, web and more", "Go, Lua, TypeScript or JavaScript", "Docker or one binary, with CockroachDB or a database that speaks the Postgres protocol"],
              ["Colyseus", "MIT", "Web, Unity, Defold, Haxe, Construct 3. Godot, GameMaker and C are listed as alpha", "TypeScript or JavaScript", "A Node.js app, with Redis for more than one process"],
              ["Talo", "MIT", "Godot, Unity, and an HTTP API for others", "Ready features, no match server", "Docker Compose"],
              ["Namazu Elements", "MPL 2.0 since version 3.8, AGPL-3.0 before", "Unity. Godot and GameMaker are marked as coming soon", "Java, Kotlin and other JVM languages", "Docker Compose"],
              ["Ansekai", "AGPL-3.0 for the server, MIT for the SDKs", "Godot 4.5, Unity 2021.3 and newer, web, C and C++", "Luau, as code or as a graph", "One command on Debian 13 or Ubuntu 26.04, no Docker image"],
              ["Supabase", "Apache 2.0", "No game engine of its own. C# client, and GDScript from the community", "SQL and functions", "Docker Compose"],
            ],
          },
        },
        { text: "We looked at every project on 26 December 2026. The links are at the end of the page." },
      ],
    },
    {
      heading: "What the licence means for your game",
      blocks: [
        {
          list: [
            "MIT and Apache 2.0: use it, change it and sell your game. You keep the notices of the authors, and you never have to share your changes.",
            "MPL 2.0: files of the project that you change and pass on stay under the MPL. Your own files can stay closed.",
            "AGPL-3.0: use it freely. If you change the server and let others use it over a network, you offer them the source of your changed server. A server you run without changes asks for nothing more.",
            "Business Source License: the code is public, but it is not open source, and the licence text says so itself. [SpacetimeDB](https://github.com/clockworklabs/SpacetimeDB/blob/master/LICENSE.txt) uses it. It allows one instance in production, and the version changes to an open source licence years later.",
          ],
        },
        { text: "Also look at the licence of the SDK, because that part ships inside your game. The SDKs of Ansekai are under MIT, and the client libraries of Nakama are under Apache 2.0. This is how we read the licences and no legal advice." },
      ],
    },
    {
      heading: "Which one fits",
      blocks: [
        {
          list: [
            "Choose [Nakama](/compare/nakama) when you want friends, chat, parties, leaderboards and tournaments ready to use, a client for Unreal, or a server with years of releases behind it. Heroic Labs says it has been in development since 2015.",
            "Choose [Colyseus](/compare/colyseus) when your team writes TypeScript and wants to write its own rooms. Since version 0.18 it has client-side prediction and lag compensation in the framework.",
            "Choose Talo when your game is single player or turn based and needs accounts, leaderboards, stats, saves, a friends list or chat, without server code of your own. Talo says itself that fast shooters are not ideal for it.",
            "Choose Elements when your team works in Java or Kotlin and builds for Unity. It has matchmaking, leaderboards and an inventory.",
            "Choose [Supabase](/compare/firebase-and-supabase) when you want a Postgres database with sign in for a slow or turn based game, and you will write the game part yourself.",
            "Choose Ansekai when you want accounts, saves, matchmaking and rooms with physics in one panel, for Godot, Unity or the web.",
          ],
        },
        { text: "Ansekai is the wrong choice if you need leaderboards, friends, chat or parties without writing them, sign in with Steam or Apple, server code in another language than Luau, or an Unreal plugin. It is also younger than Nakama and Colyseus, and they have far more games running on them." },
      ],
    },
    {
      heading: "What it costs when somebody hosts it for you",
      blocks: [
        { text: "All of these are free to run on your own server, and most makers also host them. Prices in US dollars, looked at on 26 December 2026:" },
        {
          table: {
            head: ["Service", "Price"],
            rows: [
              ["[Heroic Cloud](https://heroiclabs.com/pricing/), for Nakama", "$600 a month for the smallest production setup in the calculator on its pricing page"],
              ["[Colyseus Cloud](https://colyseus.io/cloud-managed-hosting/)", "From $15 a month for each location"],
              ["[Talo](https://trytalo.com/pricing)", "Free up to 10,000 players, then $24.99 a month up to 100,000"],
              ["[Supabase](https://supabase.com/pricing)", "A free plan, then from $25 a month"],
              ["[Ansekai](/#pricing)", "Solo $0, Studio $49 and Live $299 a month. Use above the plan is paid extra, up to a limit you set"],
            ],
          },
        },
        { text: "These numbers don't measure the same thing. Heroic Cloud gives you dedicated machines and counts no players. Colyseus Cloud sells servers. Ansekai counts the use of rooms, code and traffic. Work out your own case before you compare." },
      ],
    },
    {
      heading: "Open source tools for one part of the job",
      blocks: [
        {
          list: [
            "[Agones](https://github.com/agones-dev/agones), Apache 2.0, runs your own dedicated servers on Kubernetes.",
            "[Open Match](https://github.com/googleforgames/open-match), Apache 2.0, is a framework to build your own matchmaker.",
            "[netfox](https://github.com/foxssake/netfox), MIT, brings prediction and rollback to Godot. noray, also MIT, helps players connect to each other.",
          ],
        },
        { text: "They have no accounts and no saves, so you use them next to a backend." },
      ],
    },
    {
      heading: "Check this before you decide",
      blocks: [
        {
          steps: [
            "Look at the date of the last release and at the open issues.",
            "Look for your engine and its version in the list of SDKs, and read whether that SDK is called stable.",
            "Read which parts are missing in the open version. For Nakama, running several nodes as one cluster is part of the paid Enterprise version.",
            "Install it once on a small server, before your game depends on it.",
            "Find out how you get the data of your players out again. With your own server you have the whole database.",
          ],
        },
        { text: "And ask if you need a backend at all. A Godot game for a few friends or a local network can work with the multiplayer that is built into the engine." },
      ],
    },
  ],
  questions: [
    { question: "Is Nakama really free?", answer: "Yes. The server is under Apache 2.0 and you can run it for a commercial game. Clusters of several nodes, automatic failover and long term releases are part of Nakama Enterprise, which has a price on request." },
    { question: "Does the AGPL force me to open the code of my game?", answer: "Not for a game that talks to Ansekai through its SDKs, because those are under MIT. The AGPL is about the server. If you change it and offer it to others over a network, you share the source of the changed server with them." },
    { question: "Are Photon and PlayFab open source?", answer: "No. The licence terms of [Photon](/compare/photon) don't allow you to change its software or to look into its source code. [PlayFab](/compare/playfab) is a managed service that Microsoft runs on Azure." },
    { question: "Which one is best for Godot?", answer: "Nakama has an official client in GDScript that also works with the multiplayer API of Godot. Talo and Ansekai have plugins for Godot too, Ansekai from version 4.5 and not for web exports. Colyseus lists its Godot SDK as alpha on its site and as beta in its docs." },
  ],
  related: ["/compare/nakama", "/compare/colyseus", "/compare/firebase-and-supabase", "/guides/self-host-a-game-backend"],
  sources: [
    { name: "Nakama on GitHub", url: "https://github.com/heroiclabs/nakama" },
    { name: "Nakama: overview by Heroic Labs", url: "https://heroiclabs.com/nakama/" },
    { name: "Nakama client libraries", url: "https://heroiclabs.com/docs/nakama/client-libraries/" },
    { name: "Nakama client for Godot", url: "https://github.com/heroiclabs/nakama-godot" },
    { name: "Nakama docs: Architecture, clusters", url: "https://heroiclabs.com/docs/nakama/getting-started/architecture/" },
    { name: "Nakama Enterprise", url: "https://heroiclabs.com/enterprise/" },
    { name: "Heroic Cloud pricing", url: "https://heroiclabs.com/pricing/" },
    { name: "Colyseus", url: "https://colyseus.io/" },
    { name: "Colyseus docs: Godot", url: "https://docs.colyseus.io/getting-started/godot" },
    { name: "Colyseus docs: Netcode", url: "https://docs.colyseus.io/netcode" },
    { name: "Colyseus docs: Scalability", url: "https://docs.colyseus.io/scalability" },
    { name: "Colyseus Cloud", url: "https://colyseus.io/cloud-managed-hosting/" },
    { name: "Talo backend on GitHub", url: "https://github.com/TaloDev/backend" },
    { name: "Talo: Multiplayer", url: "https://trytalo.com/multiplayer" },
    { name: "Talo pricing", url: "https://trytalo.com/pricing" },
    { name: "Namazu Elements on GitHub", url: "https://github.com/NamazuStudios/elements" },
    { name: "Supabase on GitHub", url: "https://github.com/supabase/supabase" },
    { name: "Supabase pricing", url: "https://supabase.com/pricing" },
    { name: "SpacetimeDB licence", url: "https://github.com/clockworklabs/SpacetimeDB/blob/master/LICENSE.txt" },
    { name: "Agones on GitHub", url: "https://github.com/agones-dev/agones" },
    { name: "Open Match on GitHub", url: "https://github.com/googleforgames/open-match" },
    { name: "netfox on GitHub", url: "https://github.com/foxssake/netfox" },
    { name: "noray on GitHub", url: "https://github.com/foxssake/noray" },
    { name: "Photon licence terms", url: "https://www.photonengine.com/terms/licenseterms" },
    { name: "What is PlayFab, by Microsoft", url: "https://docs.xbox.com/services/playfab/get-started/what-is-playfab" },
    { name: "Ansekai on GitHub", url: "https://github.com/ansekaihq/Ansekai" },
    { name: "Ansekai docs: Plans and billing", url: "https://docs.ansekai.dev/plans-and-billing" },
  ],
};

export default page;
