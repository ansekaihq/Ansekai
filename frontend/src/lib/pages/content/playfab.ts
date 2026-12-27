import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  checked: "2026-12-26",
  answer:
    "Ansekai is an open source alternative to PlayFab for accounts, player data, matchmaking, remote config and match code on the server. If you leave PlayFab for it you lose the economy, leaderboards, friends, voice chat, analytics and the hosting of your own dedicated servers, because Ansekai has no modules for them. We make Ansekai, so every statement about PlayFab has its source at the end of the page.",
  sections: [
    {
      heading: "What you lose when you leave PlayFab",
      blocks: [
        {
          list: [
            "Dedicated servers. PlayFab starts your Unity or Unreal server build when a match needs one. On Ansekai the match has to be written in Luau.",
            "The economy. There is no catalog or inventory. You write a shop as a plugin over values that only the server can change.",
            "Leaderboards, friends and groups.",
            "Voice and text chat, with speech to text and translation.",
            "Matchmaking by skill and with teams.",
            "Sign in with Steam and console accounts.",
            "Player analytics and experiments.",
            "Support with a promised answer. PlayFab's Standard plan answers tickets within one business day.",
          ],
        },
      ],
    },
    {
      heading: "What you gain",
      blocks: [
        {
          list: [
            "The source. The server is under the AGPL-3.0, so you can read it, change it and run it on your own machine if our service ever ends.",
            "Server code without a second account. You write it in the panel, try it on real data and publish it.",
            "Matches where the server decides, without building and paying for dedicated servers.",
            "A Godot plugin for desktop, Android and iOS. PlayFab has samples for Godot, made for Xbox and for Xbox games on PC.",
            "No price for each read or write of player data.",
          ],
        },
      ],
    },
    {
      heading: "Choose PlayFab when",
      blocks: [
        {
          list: [
            "your game ships on Xbox, or on several consoles",
            "you already have a dedicated server build and want it hosted",
            "you need an economy, leaderboards, voice chat or analytics without writing them",
            "you want a large company behind the service",
          ],
        },
      ],
    },
    {
      heading: "Choose Ansekai when",
      blocks: [
        {
          list: [
            "you want to be able to host the backend yourself",
            "you make a Godot game, or a browser game whose matches run on the server",
            "your match logic fits in Luau and the server should decide",
            "accounts, saves, rooms and remote config are most of what you use",
          ],
        },
      ],
    },
    {
      heading: "Side by side",
      blocks: [
        {
          table: {
            head: ["Topic", "Ansekai", "PlayFab"],
            rows: [
              ["What it is", "Open source server with a panel, hosted by us or by you", "A managed service of Microsoft on Azure"],
              ["Engines", "Godot 4.5 and newer, Unity 2021.3 and newer, web, C and C++", "Unity and Unreal, and a JavaScript SDK for the web. For Godot there are samples for Xbox and for Xbox games on PC"],
              ["Sign in", "Email and password, Google, guest", "Also Steam, Xbox, PlayStation, Facebook and others"],
              ["Player data", "JSON values with versions. Private, public or written only by the server", "Key and value data, objects and files"],
              ["Server code", "Luau in the panel", "C#, JavaScript and others on Azure Functions, with your own Azure subscription"],
              ["The match", "Rooms that run your Luau, with physics and lag compensation", "Party, a relay network with voice for up to 128 devices, or your own dedicated servers"],
              ["Dedicated servers", "No", "Windows and Linux builds that scale on Azure"],
              ["Matchmaking", "By number of players and waiting time, in the region with the best ping", "Rules for skill, teams, regions and more, up to 100 players in a match, 32 with teams"],
              ["Economy, leaderboards, friends", "Not included", "Included"],
              ["Remote config and texts", "Included", "Title data"],
              ["Track record", "Young. We can't point to a big released game yet", "Run by Microsoft, also for its own Xbox platform"],
            ],
          },
        },
      ],
    },
    {
      heading: "Prices in December 2026",
      blocks: [
        { text: "PlayFab starts each new game in [Evaluation Mode](https://docs.xbox.com/services/playfab/pricing/evaluation-mode). It is free, holds 1,000 player accounts over the whole life of the game, and leaves out dedicated servers. After that you turn on billing by use, at the prices of [its price page](https://developer.microsoft.com/en-us/games/products/playfab/pricing/). New games that will ship on Xbox can get the basic services at no extra cost." },
        {
          table: {
            head: ["PlayFab", "Price"],
            rows: [
              ["Pay as you go", "$0 a month and the use"],
              ["Standard plan", "$99 a month, some use included"],
              ["Premium plan", "$1,999 a month, more use included"],
              ["Profile reads", "$0.33 a million"],
              ["Profile writes", "$7.15 a million"],
              ["Profile storage", "$1.54 a GB"],
              ["Matchmaking requests", "$9.90 a million"],
            ],
          },
        },
        {
          table: {
            head: ["Ansekai", "Price"],
            rows: [
              ["Solo: 1 game, 1 GB of saves, 5 open rooms", "$0 a month"],
              ["Studio: 5 games, 50 GB, 100 open rooms in each game", "$49 a month"],
              ["Live: any number of games, 500 GB, 1,000 open rooms in each game", "$299 a month"],
              ["CPU time of server code", "$0.00002 a second"],
              ["Realtime data", "$0.10 a GB read, $0.20 a GB written"],
              ["File downloads", "$0.08 a GB"],
            ],
          },
        },
        { text: "Each [Ansekai plan](/#pricing) includes use worth $2, $20 or $75 a month. More is only charged up to a limit that you set, and that limit is $0 at first. The paid plans can't be bought on the site yet, you write to us." },
      ],
    },
    {
      heading: "If you are moving",
      blocks: [
        { text: "There is no importer. You would copy player data with a script of your own, and players with a password sign up again, because we can't take over passwords. Move a game that isn't released yet, or start with the next one." },
        { text: "There is also a date to know if you stay. [Microsoft ends the older v1 SDKs](https://docs.xbox.com/services/playfab/sdks/sdk-products) on 30 April 2027, and the new SDK doesn't support iOS, Android, macOS and Linux yet. Check this first if you ship on phones." },
      ],
    },
  ],
  questions: [
    { question: "Can I host PlayFab myself?", answer: "We found no official way to do it. Microsoft describes PlayFab as a managed service on Azure." },
    { question: "Is Ansekai free on my own server?", answer: "Yes. There is no licence fee, and the setup has a switch that turns the plan limits off. You pay for the server and for your own time to run it." },
    { question: "Does PlayFab work with Godot?", answer: "Microsoft publishes two samples that use PlayFab from Godot. The newer one, a small arena game, is made for Windows and Xbox Series X|S and sends the RPCs of Godot through PlayFab Party. Microsoft calls them samples and not a product." },
    { question: "Can I check App Store or Steam purchases with Ansekai?", answer: "No. There is no module for it, and Luau code on the server can't call other web services." },
  ],
  related: ["/compare/nakama", "/compare/epic-online-services", "/compare/unity-gaming-services", "/guides/open-source-game-backend", "/guides/self-host-a-game-backend"],
  sources: [
    { name: "PlayFab: what it is", url: "https://docs.xbox.com/services/playfab/get-started/what-is-playfab" },
    { name: "PlayFab: prices, checked 26 December 2026", url: "https://developer.microsoft.com/en-us/games/products/playfab/pricing/" },
    { name: "PlayFab: Evaluation Mode", url: "https://docs.xbox.com/services/playfab/pricing/evaluation-mode" },
    { name: "PlayFab: included services for Xbox games", url: "https://docs.xbox.com/services/playfab/get-started/foundation-benefits" },
    { name: "PlayFab: sign in", url: "https://docs.xbox.com/services/playfab/identity/player-identity/login" },
    { name: "PlayFab: player data", url: "https://docs.xbox.com/services/playfab/player-progression/player-data" },
    { name: "PlayFab: server code on Azure Functions", url: "https://docs.xbox.com/services/playfab/live-service-management/service-gateway/automation/cloudscript-af" },
    { name: "PlayFab: Multiplayer Servers", url: "https://docs.xbox.com/services/playfab/multiplayer/servers/" },
    { name: "PlayFab: Party", url: "https://docs.xbox.com/services/playfab/multiplayer/networking/party-features" },
    { name: "PlayFab: matchmaking", url: "https://docs.xbox.com/services/playfab/multiplayer/matchmaking" },
    { name: "PlayFab: matchmaking limits", url: "https://docs.xbox.com/services/playfab/multiplayer/matchmaking/config-queues" },
    { name: "PlayFab: engines, an archived page", url: "https://learn.microsoft.com/en-us/xbox/playfab/sdks/game-engines/" },
    { name: "PlayFab: JavaScript SDK", url: "https://github.com/PlayFab/JavaScriptSDK" },
    { name: "Xbox: Godot samples", url: "https://docs.xbox.com/build/gdk-and-engines/godot" },
    { name: "PlayFab: SDKs and the end of v1", url: "https://docs.xbox.com/services/playfab/sdks/sdk-products" },
    { name: "PlayFab: support", url: "https://docs.xbox.com/services/playfab/pricing/support" },
    { name: "Ansekai: source code and licence", url: "https://github.com/ansekaihq/Ansekai" },
    { name: "Ansekai docs: plans and billing", url: "https://docs.ansekai.dev/plans-and-billing" },
    { name: "Ansekai docs: rooms", url: "https://docs.ansekai.dev/rooms" },
  ],
};

export default page;
