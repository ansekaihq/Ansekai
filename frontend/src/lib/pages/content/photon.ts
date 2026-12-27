import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  checked: "2026-12-26",
  answer:
    "Ansekai is an alternative to Photon Engine if you want rooms with your own server code, player accounts and saves in one open source backend. Photon is the better choice if you need finished netcode with prediction or rollback, console support or servers in more regions. We make Ansekai, so every statement about Photon has its source at the end of the page.",
  sections: [
    {
      heading: "The main difference",
      blocks: [
        { text: "Photon is a family of networking SDKs with a cloud behind it. Fusion and Quantum run inside your engine and keep the match in sync. Realtime is the layer below them, with rooms, matchmaking and messages." },
        { text: "Ansekai is a backend. It knows your players, keeps their saves and files, and runs the code of each match on the server in Luau. It gives you less netcode and more of everything around the match." },
        { text: "[Photon's own docs](https://doc.photonengine.com/fusion/v2/manual/connection-and-matchmaking/authentication/nakama-integration) show how to pair Fusion with a separate backend, Nakama, for accounts, friends and leaderboards. With Ansekai, accounts and saves are in the same server as the rooms." },
      ],
    },
    {
      heading: "Choose Photon when",
      blocks: [
        {
          list: [
            "you make a shooter, a racing or a sports game and want client-side prediction that already works",
            "you make a fighting game or an RTS that needs deterministic rollback: that is what Quantum is for",
            "your game goes to consoles or is made in Unreal",
            "many of your players are in Japan, Australia, South America or Africa",
            "you want paid support from engineers and a long record of released games",
          ],
        },
      ],
    },
    {
      heading: "Choose Ansekai when",
      blocks: [
        {
          list: [
            "you want accounts, saves, files, matchmaking and match code from one place",
            "the server should decide what happens, and you don't want to run dedicated servers or buy an enterprise plan for that",
            "you want to read the source, change it, or host it yourself without a licence server",
            "your matches are turn-based, co-op or casual, or you are fine with writing the action part in Luau",
            "you don't want a price counted in players online",
          ],
        },
      ],
    },
    {
      heading: "Side by side",
      blocks: [
        {
          table: {
            head: ["Topic", "Ansekai", "Photon"],
            rows: [
              ["Licence", "Open source. Server AGPL-3.0, SDKs MIT", "Proprietary"],
              ["Engines", "Godot 4.5 and newer, Unity 2021.3 and newer, web, C and C++. No Unreal plugin", "Fusion for Unity, Unreal, Godot 4.6 and newer, Defold and, since December 2026, JavaScript and TypeScript. Quantum for Unity, with a preview for Godot. Realtime for .NET, C++ and JavaScript"],
              ["Netcode", "Synced 3D objects whose moves the server checks, a physics engine and lag compensation that you call from Luau. No rollback", "Fusion: prediction, lag compensation, snapshot interpolation, interest management. Look in the docs of your engine for what it has of these. Quantum: deterministic predict and rollback"],
              ["Your code on the server", "Luau in rooms, on every plan", "C# plugins on Enterprise Cloud or your own Photon Server. With Fusion also a dedicated server that you host"],
              ["Accounts and saves", "Included", "Not included. Webhooks can send data to your own web server"],
              ["Matchmaking", "Fills a match by number of players, in the region with the best ping. No skill or party rules", "Random rooms, filters on room properties, reserved places for friends"],
              ["Hosted regions", "5: Singapore, Istanbul, N. Virginia and two in Germany", "[16](https://doc.photonengine.com/realtime/v5/connection-and-authentication/regions), also in Japan, Australia, South America and South Africa. China has conditions of its own"],
              ["Self hosting", "Yes, with no licence fee", "Photon Server, which needs a licence to run"],
              ["Consoles", "No", "PlayStation, Xbox and Nintendo Switch for approved developers. Not listed for Fusion on Godot"],
              ["Track record", "Young. We can't point to a big released game yet", "[Photon says](https://www.photonengine.com/) more than one million studios and developers use it"],
            ],
          },
        },
      ],
    },
    {
      heading: "Prices in December 2026",
      blocks: [
        { text: "Photon counts players who are online at the same time (CCU), these are the numbers of [its price page](https://www.photonengine.com/fusion/pricing). Ansekai counts games, open rooms, tick rate and the use of your server code, and has no price per player. More players still mean more rooms and more use. So the two lists can't be compared line by line." },
        {
          table: {
            head: ["Photon Fusion and Quantum", "A month"],
            rows: [
              ["20 CCU, for development only", "$0"],
              ["100 CCU, one game per account, new players are refused above it", "$0"],
              ["200 CCU", "$8"],
              ["500 CCU", "$125"],
              ["1,000 CCU", "$250"],
              ["2,000 CCU", "$500"],
              ["Premium Cloud", "$0.50 per CCU, $1,000 at least"],
            ],
          },
        },
        {
          table: {
            head: ["Ansekai", "A month"],
            rows: [
              ["Solo: 1 game, 5 open rooms, up to 8 ticks a second", "$0"],
              ["Studio: 5 games, 100 open rooms in each, up to 32 ticks", "$49"],
              ["Live: any number of games, 1,000 open rooms in each, up to 128 ticks", "$299"],
              ["On your own server", "Only the server"],
            ],
          },
        },
        { text: "Each [Ansekai plan](/#pricing) includes some use, worth $2, $20 or $75 a month. Above that you pay for use only up to a limit that you set. The paid plans can't be bought on the site yet, you write to us." },
        { text: "For a small action game the free 100 CCU of Photon are worth more than our free plan, because 8 ticks a second is slow for shooting or driving." },
      ],
    },
    {
      heading: "What moving from Photon means",
      blocks: [
        { text: "There is no converter. Networked properties and RPCs become messages and room state, and the rules of the match move into Luau. For a finished Fusion or Quantum game that is a rewrite of the network part, so it's rarely worth it. A new project, or one on plain Realtime rooms, is easier." },
      ],
    },
  ],
  questions: [
    { question: "Does Photon work with Godot?", answer: "Yes. Fusion 3 for Godot is an official SDK for Godot 4.6 and newer. Its release notes list the build of 16 December 2026 as the current one and the builds before it as previews. Pages that say Photon has no Godot support are out of date." },
    { question: "Can I host Photon myself?", answer: "Yes, as Photon Server. It needs a valid licence, and with a floating licence it has to reach Photon's licence monitor at least once in 24 hours. It has no layer for storing data." },
    { question: "Can I use Photon for the match and Ansekai for accounts?", answer: "Yes, the two SDKs don't depend on each other. We have no ready integration, so you connect the player ids yourself." },
    { question: "Is PUN 2 still a good start?", answer: "Photon says PUN 2 is in maintenance mode and gets no new features. For a new project it points to Fusion or Quantum." },
  ],
  related: ["/compare/nakama", "/compare/unity-gaming-services", "/engines/unity", "/engines/godot", "/guides/lag-compensation", "/guides/server-authoritative-movement"],
  sources: [
    { name: "Photon: Fusion", url: "https://www.photonengine.com/fusion" },
    { name: "Photon: Quantum", url: "https://www.photonengine.com/quantum" },
    { name: "Photon: prices of Fusion, checked 26 December 2026", url: "https://www.photonengine.com/fusion/pricing" },
    { name: "Photon: licence terms", url: "https://www.photonengine.com/terms/licenseterms" },
    { name: "Photon: Fusion for Godot, release notes", url: "https://doc.photonengine.com/fusion-godot/v3-shared-authority/getting-started/release-notes" },
    { name: "Photon: Fusion for Godot, requirements", url: "https://doc.photonengine.com/fusion-godot/v3-shared-authority/getting-started/sdk-download" },
    { name: "Photon: Fusion for Godot, dedicated servers", url: "https://doc.photonengine.com/fusion-godot/v3-shared-authority/getting-started/choose-topology" },
    { name: "Photon: Quantum preview for Godot", url: "https://doc.photonengine.com/quantum-godot-csharp/v3/getting-started/sdk-download" },
    { name: "Photon: engines of Fusion", url: "https://ai.photonengine.com/fusion.md" },
    { name: "Photon: Fusion for JavaScript and TypeScript", url: "https://ai.photonengine.com/web.md" },
    { name: "Photon: Realtime versions", url: "https://ai.photonengine.com/realtime.md" },
    { name: "Photon: server plugins", url: "https://doc.photonengine.com/server/v5/plugins/manual" },
    { name: "Photon: webhooks", url: "https://doc.photonengine.com/realtime/v5/gameplay/web-extensions/webhooks" },
    { name: "Photon: matchmaking", url: "https://doc.photonengine.com/realtime/v5/matchmaking/matchmaking-and-lobby" },
    { name: "Photon: regions", url: "https://doc.photonengine.com/realtime/v5/connection-and-authentication/regions" },
    { name: "Photon Server", url: "https://doc.photonengine.com/server/v5/getting-started/photon-server-intro" },
    { name: "Photon Server: licences", url: "https://doc.photonengine.com/server/v5/operations/licenses" },
    { name: "Photon: consoles", url: "https://doc.photonengine.com/quantum/v3/consoles/overview" },
    { name: "Photon: platforms of Fusion for Godot", url: "https://ai.photonengine.com/godot.md" },
    { name: "Photon: Fusion together with Nakama", url: "https://doc.photonengine.com/fusion/v2/manual/connection-and-matchmaking/authentication/nakama-integration" },
    { name: "Photon: paid support", url: "https://ai.photonengine.com/pricing.md" },
    { name: "Photon: PUN 2", url: "https://doc.photonengine.com/pun/current/getting-started/pun-intro" },
    { name: "Photon: number of users", url: "https://www.photonengine.com/" },
    { name: "Ansekai: source code and licence", url: "https://github.com/ansekaihq/Ansekai" },
    { name: "Ansekai docs: plans and billing", url: "https://docs.ansekai.dev/plans-and-billing" },
    { name: "Ansekai docs: rooms", url: "https://docs.ansekai.dev/rooms" },
    { name: "Ansekai: open regions", url: "https://ansekai.dev/api/site/regions" },
  ],
};

export default page;
