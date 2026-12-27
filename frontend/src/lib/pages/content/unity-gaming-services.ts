import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  checked: "2026-12-26",
  answer:
    "Only the server hosting ended: since 1 April 2026 Multiplay Game Server Hosting by Unity takes no new servers, while Relay, Lobby, Matchmaker, Cloud Save and the other services go on. For your servers you can move the same build to another host, let a player host through Relay, or write the match as a room on a backend such as Ansekai.",
  sections: [
    {
      heading: "What happened",
      blocks: [
        {
          list: [
            "3 December 2025: [Unity wrote to its customers](https://discussions.unity.com/t/end-of-services/1698428) that Multiplay hosting is supported until 31 March 2026. The same mail says that Matchmaker, Relay, Lobby and Distributed Authority are not affected.",
            "29 January 2026: [Unity Matchmaker became independent of Multiplay](https://discussions.unity.com/t/unity-matchmaker-third-party-hosting-support-is-now-generally-available/1706478). It can now ask other hosts for a server.",
            "1 April 2026: [no new servers and no new allocations](https://status.unity.com/info_notices/362941). Customers who had already arranged to move to Multiplay by Rocket Science could go on until their move was done.",
            "Unity 6.3: the Multiplayer Services package 2.0.0 has nothing of Multiplay hosting in it anymore.",
          ],
        },
      ],
    },
    {
      heading: "Way 1: keep your server build and change the host",
      blocks: [
        { text: "This is the shortest way if you already have a dedicated server. Unity Matchmaker stays, and a Cloud Code module asks the new host for a server. Unity has example modules for PlayFab, GameLift, Agones and Multiplay by Rocket Science, and says most other hosts can work too." },
        {
          list: [
            "[Multiplay by Rocket Science](https://www.rocketscience.gg/services/hosting) goes on with the old service. Its page shows no price. It says that bandwidth is part of the hardware cost.",
            "Edgegap starts your server as a container near the players, in more than 615 locations. On demand [it costs](https://edgegap.com/pricing) $0.00115 for a vCPU and minute, about $0.07 an hour, plus $0.10 for a GB of traffic.",
            "Hathora is no longer an option. It is ending its work for games and moves its customers to [GameFabric by Nitrado](https://www.gamespress.com/Nitrado-and-Hathora-collaborate-on-customer-transition-to-GameFabric).",
          ],
        },
      ],
    },
    {
      heading: "Way 2: let a player host",
      blocks: [
        { text: "Small co-op games often need no server. One player hosts, and Unity Relay carries the traffic. The first 50 average users at once are free, and each one above [costs $0.16 a month](https://unity.com/products/gaming-services/pricing). Each user brings 3 GiB of free traffic, up to 150 GiB a month in total. At most 150 players can join a host. The host's machine decides what is true, so this suits games among friends better than ranked ones." },
      ],
    },
    {
      heading: "Way 3: write the match on a backend",
      blocks: [
        { text: "Unity has a way of its own for this. Since version 3.2 of Cloud Code, [Cloud Behaviours](https://docs.unity.com/en-us/cloud-code/3.2/cloudbehaviours) run C# classes in the cloud and keep their state in sync with the players. They need Unity 6.7 or newer. A turn based match is the first use Unity names for them, so look there first if you make one." },
        { text: "With Ansekai you don't upload a server build. You write the rules of the match in Luau, and the backend runs one copy for each match. Your Unity game talks to it through [the SDK](/engines/unity). Here client is the `client` of the `AnsekaiBehaviour` in your scene, with a player signed in." },
        { label: "C#", code: `client.rooms.match("duel", matched =>
{
    if (!matched.ok) { Debug.Log(matched.error); return; }

    Room room = null;

    room = client.rooms.join(matched.value.id, change =>
    {
        // A message before Joined doesn't reach the room
        if (change.type == RoomEventType.Joined) { room.send(JsonValue.make_object().set("kind", "ready")); }
        if (change.type == RoomEventType.State) { /* room.state has it already */ }
        if (change.type == RoomEventType.Message) { Debug.Log(change.data); }
    });
});` },
        { text: "What changes every frame, like a move, goes with `room.input`, which waits for no answer." },
        { text: "This is real work for a finished game. Ansekai can't run a Unity server build, and Netcode for GameObjects and Mirror don't run over it. The network part is written new. It fits a new project, or a game whose rules on the server are small." },
      ],
    },
    {
      heading: "Which one to choose",
      blocks: [
        { text: "Choose Unity Gaming Services when:" },
        {
          list: [
            "Your game is only in Unity and a player hosts. Relay, Lobby and Matchmaker are free for small games and part of the editor.",
            "You need voice, friends, leaderboards or sign in from consoles.",
            "Your game is turn based and you want its rules in C#. Cloud Behaviours are made for that.",
            "You have a server build that works. Keep Matchmaker and change only the host.",
          ],
        },
        { text: "Choose Ansekai when:" },
        {
          list: [
            "You start a new game and don't want to build, upload and scale server builds.",
            "Players in Unity, Godot and the browser should meet in the same match.",
            "You want the backend as open source, on your own server if you like.",
          ],
        },
        { text: "Ansekai is young and has few live games so far. Unity's services have been used far longer and by many more games. If that matters more to you than the points above, stay with Unity." },
      ],
    },
    {
      heading: "Unity Gaming Services and Ansekai side by side",
      blocks: [
        {
          table: {
            head: ["", "Ansekai", "Unity Gaming Services"],
            rows: [
              ["Dedicated server builds", "No, matches are Luau rooms", "No longer hosted by Unity, other hosts plug in"],
              ["Where a match runs", "In a room on the server", "On a player's machine through Relay, on a server of another host, or in Cloud Behaviours for turn based games"],
              ["Matchmaking", "A line for each template and region, no skill, no parties", "Queues and pools you set up. Free under fair use"],
              ["Server code", "Luau, or drawn as nodes", "C# or JavaScript in Cloud Code, with state in sync through Cloud Behaviours"],
              ["Sign in", "Email, Google, guest", "Anonymous, platform and custom sign in"],
              ["Saves of a player", "100 keys of 12 KB each, and files", "2,000 keys and 5 MiB for each access class"],
              ["Voice", "No", "Vivox, free up to 5,000 players at once"],
              ["Friends, leaderboards", "No module", "Yes, free under fair use"],
              ["Engines", "Unity 2021.3+, Godot 4.5+, web, C and C++", "Unity first. Relay is engine agnostic"],
              ["Source code", "Open, and you can host it yourself", "A Unity service"],
              ["Price", "$0, $49 or $299 a month, plus use above the credit, see [Pricing](/#pricing)", "Free amounts for each service, then by use"],
            ],
          },
        },
        { text: "Prices and limits were looked at on 26 December 2026." },
      ],
    },
  ],
  questions: [
    { question: "Did Unity Gaming Services shut down?", answer: "No. Only Multiplay Game Server Hosting ended. Unity said in December 2025 that its other multiplayer services are not affected." },
    { question: "Does Unity Matchmaker still work without Multiplay?", answer: "Yes. A pool either lets a player host, or uses a Cloud Code module that asks your hosting provider for a server." },
    { question: "Can Ansekai run my Unity dedicated server?", answer: "No. It runs Luau rooms, not builds of an engine. For an existing build take a host such as Multiplay by Rocket Science or Edgegap." },
    { question: "Does the Ansekai SDK work in WebGL builds?", answer: "Yes. A WebGL build uses the Web SDK inside the page, with the same C# calls. Files go up and down as bytes there, because a browser has no disk to read from." },
  ],
  related: ["/engines/unity", "/compare/playfab", "/compare/photon", "/guides/server-authoritative-movement", "/guides/self-host-a-game-backend"],
  sources: [
    { name: "Unity status: Multiplay hosting deprecated as of 1 April 2026", url: "https://status.unity.com/info_notices/362941" },
    { name: "Unity forum: the mail of December 2025 and the answer of the staff", url: "https://discussions.unity.com/t/end-of-services/1698428" },
    { name: "Unity forum: Matchmaker with third-party hosting, 29 January 2026", url: "https://discussions.unity.com/t/unity-matchmaker-third-party-hosting-support-is-now-generally-available/1706478" },
    { name: "Unity docs: hosting providers for Matchmaker", url: "https://docs.unity.com/en-us/matchmaker/multiplay-hosting-migration" },
    { name: "Unity docs: upgrade guide for Unity 6.3", url: "https://docs.unity.com/en-us/engine/6000.3/manual/upgrade-guides/upgrade-guide-unity63" },
    { name: "Unity: prices of Relay, Lobby, Matchmaker, Vivox and the others", url: "https://unity.com/products/gaming-services/pricing" },
    { name: "Unity docs: limits of Relay", url: "https://docs.unity.com/en-us/relay/limitations" },
    { name: "Unity docs: limits of Cloud Save", url: "https://docs.unity.com/en-us/cloud-save/concepts/player-data" },
    { name: "Unity docs: Cloud Code", url: "https://docs.unity.com/en-us/cloud-code" },
    { name: "Unity docs: Cloud Behaviours", url: "https://docs.unity.com/en-us/cloud-code/3.2/cloudbehaviours" },
    { name: "Unity docs: when to use Cloud Behaviours", url: "https://docs.unity.com/en-us/cloud-code/3.2/cloudbehaviours-or-modules" },
    { name: "Unity docs: Authentication", url: "https://docs.unity.com/en-us/authentication" },
    { name: "Multiplay by Rocket Science", url: "https://www.rocketscience.gg/services/hosting" },
    { name: "Edgegap: prices and locations", url: "https://edgegap.com/pricing" },
    { name: "Nitrado: Hathora ends its work for games, 4 March 2026", url: "https://www.gamespress.com/Nitrado-and-Hathora-collaborate-on-customer-transition-to-GameFabric" },
    { name: "Ansekai: Unity SDK", url: "https://docs.ansekai.dev/unity-sdk" },
    { name: "Ansekai: plans and prices", url: "https://docs.ansekai.dev/plans-and-billing" },
  ],
};

export default page;
