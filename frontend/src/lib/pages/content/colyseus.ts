import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  checked: "2026-12-26",
  answer:
    "Choose Colyseus if your team writes TypeScript and wants the game server as its own Node.js project. Choose Ansekai if you want a finished server with a panel, where a room is a Luau script next to accounts, saves, files and physics. We make Ansekai, so every statement about Colyseus has its source at the end of the page.",
  sections: [
    {
      heading: "The main difference",
      blocks: [
        { text: "The two think alike. A match is a room, the room runs on the server, and players get only the state that changed. Both are open source, and both have accounts and saves. In Colyseus the saves are new: [the database package](https://docs.colyseus.io/database) for them came with version 0.18." },
        { text: "What differs is who owns the server. Colyseus is a framework: you write a Node.js program, add packages from npm and deploy it. Ansekai is a server that already runs: you paste a script into the panel, press publish, and new rooms use it." },
      ],
    },
    {
      heading: "Choose Colyseus when",
      blocks: [
        {
          list: [
            "you want client and server in one language and one repository",
            "you need npm packages or calls to other services in your room code",
            "you want prediction and reconciliation from the framework",
            "you want an MIT licence for the server",
            "players join and leave running rooms all the time, as in an io game, and you want matchmaking to fill them",
            "you need a location near players that we don't have",
          ],
        },
      ],
    },
    {
      heading: "Choose Ansekai when",
      blocks: [
        {
          list: [
            "you don't want to write and deploy a server program of your own",
            "your game is made in Godot and you want an SDK that isn't marked as alpha or beta",
            "you need physics and the collision of your level on the server",
            "you want UDP in native games and WebTransport in browsers",
            "you want players, saves, files, rooms and logs of several games in one panel",
          ],
        },
      ],
    },
    {
      heading: "Side by side",
      blocks: [
        {
          table: {
            head: ["Topic", "Ansekai", "Colyseus"],
            rows: [
              ["Licence", "Server AGPL-3.0, SDKs MIT", "MIT"],
              ["Server code", "Luau, or a graph drawn in the panel", "TypeScript or JavaScript on Node.js, with any npm package"],
              ["State", "Keys and values, only changes are sent", "Typed schemas, only changes are sent"],
              ["Prediction", "Your own object moves at once and the server checks it. No replay of inputs", "[Prediction and reconciliation](https://docs.colyseus.io/netcode) since 0.18"],
              ["Lag compensation", "Included, you record the shapes and check the shot in Luau", "Included since 0.18"],
              ["Physics", "Jolt for 3D and Box2D for 2D in the server", "You add a package"],
              ["Matchmaking", "Opens a new room for each match. Game code can list open rooms and join one", "Joins an open room that fits or makes one. A queue room groups by rank and team"],
              ["Accounts", "Email and password, Google, guest", "Email and password, anonymous, over 200 OAuth providers, password reset"],
              ["Saves and leaderboards", "Saves included, leaderboards not", "Both in the database package"],
              ["Engines", "Godot 4.5 and newer, Unity 2021.3 and newer, web, C and C++", "TypeScript, React, Unity, Defold, Haxe and Construct 3. Its site lists Godot, GameMaker and C as alpha, the Godot docs say beta"],
              ["Connections", "WebSocket, WebTransport, TCP, UDP", "WebSocket. WebTransport is experimental"],
              ["Several servers", "Join another server with a code", "Redis, a load balancer and an address for each process"],
              ["Track record", "Young. We can't point to a big released game yet", "[Colyseus says](https://colyseus.io/) teams with millions of players use it"],
            ],
          },
        },
      ],
    },
    {
      heading: "What a room looks like in Ansekai",
      blocks: [
        { text: "This is a whole room. You paste it into a template in the panel and players join it from any of the SDKs." },
        { label: "Luau", code: `local scores = {}

ansekai.on("join", function(ctx, player)
  scores[player] = 0
  ansekai.room.broadcast({ joined = player })
end)

ansekai.on("message", function(ctx, player, message)
  if message.kind == "score" then
    scores[player] += 1
    ansekai.room.send(player, { score = scores[player] })
  end

  if scores[player] >= 10 then
    ansekai.room.close({ winner = player })
  end
end)

ansekai.tick(function(ctx, seconds)
end)` },
        { text: "The code runs in a sandbox. It can't open a network connection, load a package or call another web service, and a step has a limit for time and memory. In Colyseus your code is a normal Node.js program and can do all of that." },
      ],
    },
    {
      heading: "Prices in December 2026",
      blocks: [
        {
          table: {
            head: ["Topic", "Ansekai", "Colyseus"],
            rows: [
              ["On your own server", "$0", "$0"],
              ["Hosted", "Solo $0, Studio $49, Live $299 a month, see [Pricing](/#pricing)", "[Colyseus Cloud](https://colyseus.io/cloud-managed-hosting/) from $15 a month for each location"],
              ["Free hosted plan", "Yes: 1 game, 5 open rooms, up to 8 ticks a second", "No"],
              ["Locations", "5", "32"],
              ["Limit on players online", "None by price, rooms and use are limited", "None by price, the size of the server decides"],
            ],
          },
        },
        { text: "Running more than one process on Colyseus Cloud is in beta and costs $100 a month more. Our paid plans can't be bought on the site yet, you write to us." },
      ],
    },
  ],
  questions: [
    { question: "Is Colyseus free?", answer: "Yes. The framework is under the MIT licence, also for commercial games. You pay only for a server or for Colyseus Cloud." },
    { question: "Can I write Ansekai rooms in TypeScript?", answer: "No, only in Luau or as a graph in the panel. The client side of a web game is TypeScript in both." },
    { question: "Which one is better for a browser game?", answer: "Colyseus, if your team knows Node.js. It is made for that. Ansekai fits a browser game if you would rather not run a server, or if the same game also has a Unity or Godot version." },
    { question: "Can I move Colyseus rooms to Ansekai?", answer: "Only by writing them again. The ideas carry over: join, leave, message and a tick exist in both. Schemas become keys in the room state." },
  ],
  related: ["/engines/web", "/compare/nakama", "/guides/websocket-webrtc-webtransport", "/guides/open-source-game-backend", "/guides/lag-compensation"],
  sources: [
    { name: "Colyseus: licence and SDKs", url: "https://colyseus.io/" },
    { name: "Colyseus docs: state", url: "https://docs.colyseus.io/state" },
    { name: "Colyseus docs: netcode", url: "https://docs.colyseus.io/netcode" },
    { name: "Colyseus docs: matchmaking", url: "https://docs.colyseus.io/matchmaker" },
    { name: "Colyseus docs: queue room", url: "https://docs.colyseus.io/matchmaker/queue" },
    { name: "Colyseus docs: accounts", url: "https://docs.colyseus.io/auth" },
    { name: "Colyseus docs: database, saves and leaderboards", url: "https://docs.colyseus.io/database" },
    { name: "Colyseus docs: packages for physics and more", url: "https://docs.colyseus.io/3rd-party-packages" },
    { name: "Colyseus docs: Godot", url: "https://docs.colyseus.io/getting-started/godot" },
    { name: "Colyseus docs: WebTransport", url: "https://docs.colyseus.io/server/transport/webtransport" },
    { name: "Colyseus docs: more than one process", url: "https://docs.colyseus.io/scalability" },
    { name: "Colyseus Cloud: prices, checked 26 December 2026", url: "https://colyseus.io/cloud-managed-hosting/" },
    { name: "Ansekai: source code and licence", url: "https://github.com/ansekaihq/Ansekai" },
    { name: "Ansekai docs: plans and billing", url: "https://docs.ansekai.dev/plans-and-billing" },
    { name: "Ansekai docs: rooms", url: "https://docs.ansekai.dev/rooms" },
    { name: "Ansekai: physics in the server", url: "https://github.com/ansekaihq/Ansekai/blob/main/docs/physics.md" },
    { name: "Ansekai docs: connections", url: "https://docs.ansekai.dev/connections" },
  ],
};

export default page;
