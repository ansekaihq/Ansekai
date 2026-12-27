import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  checked: "2026-12-26",
  answer:
    "Ansekai is an open source alternative to Nakama that you can host yourself or use hosted at ansekai.dev. Nakama is the better choice if you want friends, chat, leaderboards and tournaments ready to use, server code in Go or TypeScript, or a server with years in production. We make Ansekai, so every statement about Nakama has its source at the end of the page.",
  sections: [
    {
      heading: "The main difference",
      blocks: [
        { text: "Both are servers with accounts, storage, matchmaking and matches that run your code. Nakama is strong in what happens between matches: friends, groups, chat, leaderboards, tournaments, parties and checks of store purchases." },
        { text: "Ansekai has none of those as modules. It puts more into the match itself: 3D and 2D physics in the server, the collision of your level, checked movement and lag compensation. It also has a panel where you write, test and publish the server code." },
      ],
    },
    {
      heading: "Choose Nakama when",
      blocks: [
        {
          list: [
            "your game depends on friends, clans, chat, leaderboards or tournaments",
            "you match players by skill or other properties, or as a party",
            "your team writes Go or TypeScript",
            "you use Unreal, Defold, Godot 3 or a console",
            "you need a cluster with failover and a support contract",
          ],
        },
      ],
    },
    {
      heading: "Choose Ansekai when",
      blocks: [
        {
          list: [
            "the server has to check movement, shots or physics, and you don't want to build that yourself",
            "you want to write and publish server code in a browser, or draw it as a graph",
            "you want a small hosted plan with a public price",
            "you want to join servers in several regions without a commercial licence",
            "you ship a browser game and want WebTransport beside the WebSocket",
          ],
        },
      ],
    },
    {
      heading: "Side by side",
      blocks: [
        {
          table: {
            head: ["Topic", "Ansekai", "Nakama"],
            rows: [
              ["Licence", "Server AGPL-3.0, SDKs MIT", "Server and clients Apache 2.0"],
              ["Engines", "Godot 4.5 and newer, Unity 2021.3 and newer, web, C and C++", "Unity, Unreal, Godot 3 and 4, JavaScript, C++, Defold, Swift, Java, Flutter and more"],
              ["Consoles", "No", "PlayStation, Xbox and Switch for approved developers, with Unity and Unreal or C++"],
              ["Server code", "Luau, or a graph drawn in the panel", "Go, TypeScript or JavaScript, and Lua"],
              ["Matches", "Rooms with your code, 1 to 128 ticks a second", "Matches with your code at 1 to 60 ticks a second, or relayed ones without code"],
              ["Physics, movement checks, lag compensation", "Included, for the code of a room", "Not described in the multiplayer docs we read. You write or add them"],
              ["Matchmaking", "By number of players and waiting time, in the region with the best ping", "By properties and queries that you choose, with a smallest and a largest size"],
              ["Sign in", "Email and password, Google, guest", "Device, email, Apple, Google, Facebook, Steam, consoles and your own"],
              ["Social", "Not included", "Friends, groups, chat, parties, notifications"],
              ["Leaderboards and tournaments", "Not included, you write them in Luau", "Included"],
              ["Install", "A script that builds it on Debian 13 or Ubuntu 26.04, with PostgreSQL", "Docker or one program, with CockroachDB or a Postgres database"],
              ["Several servers", "Included. Each game lives on one server, rooms can open on others", "A cluster needs [Nakama Enterprise](https://heroiclabs.com/enterprise/) or Heroic Cloud"],
              ["Track record", "Young. We can't point to a big released game yet", "In development since 2015. [Heroic Labs says](https://heroiclabs.com/nakama/) it has served over one billion players"],
            ],
          },
        },
      ],
    },
    {
      heading: "Hosting it yourself",
      blocks: [
        { text: "Nakama is easier to try. You start it with Docker on almost any machine. Ansekai has no Docker image: [its script](/guides/self-host-a-game-backend) wants a clean Debian 13 or Ubuntu 26.04 server with 4 cores and 8 GB of memory for the build, and sets up the database, the certificate and a nightly backup of the database." },
        { text: "The two grow in different ways. The open source version of Nakama runs as one node, and the cluster is part of the commercial Enterprise version. Ansekai lets you join more servers in other regions for free. But a game isn't copied live between them. If the server of a game is down, that game is down until the server is back. If you need failover, Nakama Enterprise has it and we don't." },
        { text: "The licence matters if you change the server. With Apache 2.0 you may keep your changes to yourself. With the AGPL, whoever offers a changed Ansekai to others over a network has to share those changes. Your game isn't affected, because the SDKs are MIT." },
      ],
    },
    {
      heading: "Prices in December 2026",
      blocks: [
        {
          table: {
            head: ["Topic", "Ansekai", "Nakama"],
            rows: [
              ["On your own server", "$0", "$0 for the open source version, Enterprise on request"],
              ["Hosted", "Solo $0, Studio $49, Live $299 a month, see [Pricing](/#pricing)", "Heroic Cloud: $600 a month for the smallest production setup in the calculator on [its pricing page](https://heroiclabs.com/pricing/)"],
              ["What the price follows", "Rooms, tick rate, saves and use of server code", "CPUs of the server and the database"],
              ["Price per player", "No", "No"],
            ],
          },
        },
        { text: "Heroic Cloud also has a smaller tier for development, without a public price. For that price you get dedicated hardware, backups and the Enterprise version, and support is sold on top. Our paid plans can't be bought on the site yet, you write to us." },
      ],
    },
  ],
  questions: [
    { question: "Is Nakama free?", answer: "The open source server is free under Apache 2.0, also for commercial games. Clusters, long-term releases and automatic failover are in the paid Enterprise version." },
    { question: "Which one is better for Godot?", answer: "Nakama if you want to keep Godot's own multiplayer API and RPCs, need Godot 3, or want leaderboards. Ansekai if you use Godot 4.5 or newer and want the server to check 3D movement. The Ansekai plugin can't be exported to the web." },
    { question: "Can I move my Nakama modules to Ansekai?", answer: "Not as they are. Lua modules are close to Luau, but every call to the server is different. There is no importer for accounts or storage either." },
    { question: "Can I build a leaderboard in Ansekai?", answer: "Yes, with your own Luau: a plugin keeps a sorted list and players read it. If leaderboards are a big part of your game, Nakama saves you that work." },
  ],
  related: ["/guides/open-source-game-backend", "/guides/self-host-a-game-backend", "/compare/colyseus", "/compare/photon", "/engines/godot"],
  sources: [
    { name: "Nakama on GitHub: features, licence, install", url: "https://github.com/heroiclabs/nakama" },
    { name: "Nakama: product page, licence and history", url: "https://heroiclabs.com/nakama/" },
    { name: "Nakama docs: clusters are a feature of Enterprise", url: "https://heroiclabs.com/docs/nakama/getting-started/architecture/" },
    { name: "Nakama Enterprise", url: "https://heroiclabs.com/enterprise/" },
    { name: "Nakama docs: client libraries", url: "https://heroiclabs.com/docs/nakama/client-libraries/" },
    { name: "Nakama docs: consoles", url: "https://heroiclabs.com/docs/nakama/client-libraries/consoles/" },
    { name: "Nakama docs: server code", url: "https://heroiclabs.com/docs/nakama/server-framework/introduction/" },
    { name: "Nakama docs: matches with server code", url: "https://heroiclabs.com/docs/nakama/concepts/multiplayer/authoritative/" },
    { name: "Nakama docs: relayed matches", url: "https://heroiclabs.com/docs/nakama/concepts/multiplayer/relayed/" },
    { name: "Nakama docs: matchmaker", url: "https://heroiclabs.com/docs/nakama/concepts/multiplayer/matchmaker/" },
    { name: "Nakama docs: sign in", url: "https://heroiclabs.com/docs/nakama/concepts/authentication/" },
    { name: "Nakama client for Godot", url: "https://github.com/heroiclabs/nakama-godot" },
    { name: "Heroic Cloud: prices, checked 26 December 2026", url: "https://heroiclabs.com/pricing/" },
    { name: "Ansekai: source code and licence", url: "https://github.com/ansekaihq/Ansekai" },
    { name: "Ansekai docs: plans and billing", url: "https://docs.ansekai.dev/plans-and-billing" },
    { name: "Ansekai docs: rooms", url: "https://docs.ansekai.dev/rooms" },
    { name: "Ansekai: running it on a server", url: "https://github.com/ansekaihq/Ansekai/blob/main/deploy/README.md" },
    { name: "Ansekai: how several servers work", url: "https://github.com/ansekaihq/Ansekai/blob/main/docs/cluster.md" },
  ],
};

export default page;
