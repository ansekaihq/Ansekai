import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  checked: "2026-12-26",
  answer:
    "Take Epic Online Services when a player hosts the match and you want free peer to peer, voice, friends and anti-cheat on PC, phones and consoles. Look for another backend when your own code has to run the match on a server, when the game runs in a browser, or when you want to read and host the backend yourself.",
  sections: [
    {
      heading: "What each one is",
      blocks: [
        { text: "Epic Online Services, or EOS, is a set of services that Epic runs for games: accounts, friends, lobbies, sessions, peer to peer connections, voice, stats, leaderboards, achievements, storage for players and anti-cheat. [Epic says](https://onlineservices.epicgames.com/licensing) it has no royalty or hosting fees and no limit on the number of player accounts. You pick the parts you want." },
        { text: "Ansekai is a game backend with a server that runs your code. It has player accounts, saves, a realtime database, files, matchmaking and rooms. A room is a match on the server, written in Luau. The server is open source under the AGPL-3.0. You can use it at ansekai.dev or put it on a server of your own." },
        { text: "So they solve different problems. With EOS the match runs on the machine of a player or on a server you bring. With Ansekai the match runs in a room on the server." },
      ],
    },
    {
      heading: "Choose Epic Online Services when",
      blocks: [
        {
          list: [
            "A player hosts the match and you only need the players to reach each other. That costs nothing with EOS.",
            "You want voice chat, friends, invites or achievements. Ansekai has no module for any of them.",
            "Your players come from Steam or a console. Ansekai has no sign in for those and no console library.",
            "You work in Unreal. Epic makes a plugin for it, Ansekai has only a C library there.",
            "You need client anti-cheat for a competitive PC game.",
            "The bill must stay at zero, whatever the number of players.",
          ],
        },
      ],
    },
    {
      heading: "Choose Ansekai when",
      blocks: [
        {
          list: [
            "The server has to decide who hit whom, who won and what dropped. With a player as host, that player's machine decides.",
            "The game runs in a browser. Ansekai has a TypeScript SDK. The EOS download page lists C, C#, Android, iOS and consoles, and the docs add a Web API.",
            "Players press Play and a match should open by itself, without a lobby screen.",
            "Saves, shop and match should share one place. A plugin can take gold and give an item in one database transaction.",
            "You want to read the backend, change it, or keep running it without us.",
          ],
        },
      ],
    },
    {
      heading: "Side by side",
      blocks: [
        {
          table: {
            head: ["", "Ansekai", "Epic Online Services"],
            rows: [
              ["Price", "$0, $49 or $299 a month, plus use above the credit of the plan, see [Pricing](/#pricing). Free to host yourself", "Free. Extra anti-cheat support and features need a paid agreement"],
              ["Source code", "Open: server AGPL-3.0, SDKs MIT", "A service run by Epic under its own terms"],
              ["Where a match runs", "In a room on the server", "On a player's machine over peer to peer, or on a server you bring"],
              ["Your code on the server", "Luau, or drawn as nodes", "Not in the list of services"],
              ["Finding players", "A waiting line for each room template and region, first come first served", "[Lobbies of up to 64 players](https://dev.epicgames.com/docs/epic-online-services/multiplayer/lobbies-and-sessions/lobby-interface/lobby-interface-reference), and sessions"],
              ["Player sign in", "Email and password, Google, guest", "Steam, Google and other providers, or an Epic account"],
              ["Friends, presence, invites", "No module", "Yes, with Epic accounts"],
              ["Voice chat", "No", "Yes"],
              ["Anti-cheat", "Checks of moves in rooms with a 3D level. Nothing is installed on the player's machine", "Easy Anti-Cheat for client-server and peer to peer games"],
              ["Leaderboards, achievements", "No module, you write them in Luau", "Yes"],
              ["Saves of a player", "JSON values up to 12 KB, 100 keys, and files", "[Files up to 200 MB](https://dev.epicgames.com/docs/epic-online-services/player-and-game-data/player-data-storage-interface/player-data-storage-overview), 400 MB and 1,000 files a player"],
              ["Engines", "Godot 4.5+, Unity 2021.3+, web, C and C++. No Unreal plugin", "SDK in C and C#, Epic's own Unreal plugin, community plugins for others"],
              ["Platforms", "Windows, macOS, Linux, Android, iOS, browsers", "PC, Android, iOS and consoles"],
              ["Track record", "Young, few live games so far", "[Epic says](https://onlineservices.epicgames.com/) the services come from Fortnite and hundreds of games use them"],
            ],
          },
        },
        { text: "Prices and limits were looked at on 26 December 2026. The sources are at the end of the page." },
      ],
    },
    {
      heading: "What free means here",
      blocks: [
        { text: "EOS is free to use and Epic runs it. [The terms](https://onlineservices.epicgames.com/services/terms/agreements) let Epic end support for a live service with three years' written notice. Data of a service you haven't used for a year may be deleted after 30 days' notice. Three years are a long time to react, so for most games this is no reason to stay away." },
        { text: "Ansekai has a free plan with one game and five rooms open at once. The limits you set for use above the plan start at $0. If you [host it yourself](/guides/self-host-a-game-backend) there is no fee to us. You pay for the server and you look after it." },
      ],
    },
    {
      heading: "Using both",
      blocks: [
        { text: "Epic says there are no restrictions on using EOS next to other providers. A game can take voice and friends from EOS and run its matches in Ansekai rooms. The accounts stay separate: Ansekai can't check a login of Epic or Steam today, so a player has two ids and your game keeps them together." },
      ],
    },
  ],
  questions: [
    { question: "Is Epic Online Services really free?", answer: "Yes. Epic's licensing page says there are no royalty or hosting fees and no limit on player accounts. Extra anti-cheat support and features need a paid enterprise agreement. It may only be used for video games." },
    { question: "Does EOS work with Godot?", answer: "Through a community plugin called [EOSG](https://github.com/3ddelano/epic-online-services-godot). It needs Godot 4.2 or newer, has the MIT licence and brings a multiplayer peer, so the RPCs of Godot run over EOS. Epic doesn't make it." },
    { question: "Do players need an Epic account?", answer: "Not for the game services such as lobbies, peer to peer and storage. Players can sign in with Steam, Google and other providers there. Friends, presence and the overlay do need an Epic account." },
    { question: "Does EOS host my game server?", answer: "The overview of the services lists no hosting for your own server code. You run a dedicated server somewhere else, or a player hosts the match." },
    { question: "Does Ansekai have an anti-cheat?", answer: "Not one that watches the player's machine. In a room with a 3D level the server can check moves and take back a step through a wall or one that is too fast. It doesn't find aim bots." },
  ],
  related: ["/compare/photon", "/compare/nakama", "/compare/unity-gaming-services", "/guides/godot-multiplayer-without-port-forwarding", "/guides/server-authoritative-movement"],
  sources: [
    { name: "Epic: licensing, no royalty or hosting fees, no limit on accounts, paid anti-cheat extras", url: "https://onlineservices.epicgames.com/licensing" },
    { name: "Epic: overview of the services and which ones need an Epic account", url: "https://dev.epicgames.com/docs/epic-online-services/eos-overview" },
    { name: "Epic: FAQ on engines, plugins, Fortnite and use next to other services", url: "https://onlineservices.epicgames.com/faq" },
    { name: "Epic: SDK downloads for PC, Android, iOS and consoles", url: "https://onlineservices.epicgames.com/" },
    { name: "Epic: terms, three years' notice and unused services", url: "https://onlineservices.epicgames.com/services/terms/agreements" },
    { name: "Epic: lobby limits", url: "https://dev.epicgames.com/docs/epic-online-services/multiplayer/lobbies-and-sessions/lobby-interface/lobby-interface-reference" },
    { name: "Epic: player storage limits", url: "https://dev.epicgames.com/docs/epic-online-services/player-and-game-data/player-data-storage-interface/player-data-storage-overview" },
    { name: "Epic: anti-cheat for client-server and peer to peer", url: "https://dev.epicgames.com/docs/epic-online-services/trust-and-safety/anti-cheat-interfaces/anti-cheat-interfaces" },
    { name: "EOSG, the community plugin for Godot", url: "https://github.com/3ddelano/epic-online-services-godot" },
    { name: "Ansekai: plans and prices", url: "https://docs.ansekai.dev/plans-and-billing" },
    { name: "Ansekai: synced objects and what the server checks", url: "https://docs.ansekai.dev/sync" },
  ],
};

export default page;
