import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  answer:
    "Ansekai is a backend for multiplayer games with a C# package for Unity 2021.3 and newer. Add the package from its git address, put `AnsekaiBehaviour` on an object, and await the calls for accounts, saves, matchmaking and rooms. It works in WebGL builds with the same C#.",
  sections: [
    {
      heading: "Backend or netcode?",
      blocks: [
        { text: "Two different things are called multiplayer in Unity. Netcode moves objects between players during a match: Netcode for GameObjects, Mirror and Photon Fusion do that. A backend knows the players, keeps their progress and brings them together." },
        { text: "Ansekai is a backend, and it also runs the match: a room is Luau code on the server that your players join. It is no transport for Netcode for GameObjects or Mirror. A game that is already built on one of them can use Ansekai for accounts and saves and keep its netcode." },
      ],
    },
    {
      heading: "What a Unity game gets",
      blocks: [
        {
          table: {
            head: ["You need", "Ansekai has", "In C#"],
            rows: [
              ["Sign in", "Guests, email and password, Google", "`client.auth`"],
              ["Saves", "JSON values for each player, 12 KB each and up to 100 keys", "`client.data`"],
              ["Values everybody shares", "A realtime database with paths", "`client.realtime`"],
              ["Files", "Uploads of players, in folders", "`client.storage`"],
              ["Server code", "Luau functions your game calls", "`client.plugins.call(name, ...)`"],
              ["Matchmaking and matches", "Rooms that run Luau on the server, 1 to 128 ticks a second", "`client.rooms`"],
              ["Texts and remote config", "Changed in the panel, no new build needed", "`client.content`"],
            ],
          },
        },
      ],
    },
    {
      heading: "What it can't do",
      blocks: [
        {
          list: [
            "Run your headless Unity build. Server code is Luau, so a dedicated server in C# needs a hosting service.",
            "Consoles. The package has libraries for Windows, macOS, Linux, Android, iOS and WebGL.",
            "Client prediction with rollback. Your own character moves at once and the server checks it afterwards.",
            "Matchmaking by skill or with a party.",
            "Leaderboards, friends, chat, voice and store purchases as ready modules.",
          ],
        },
      ],
    },
    {
      heading: "When Unity's own services fit better",
      blocks: [
        { text: "If one of the players hosts the match, look at Unity's Relay, Lobby and Matchmaker first. They are made for that and free for small games: Relay includes 50 players online at once on average, [says its price page](https://unity.com/products/gaming-services/pricing). For a turn based match look at [Cloud Behaviours](https://docs.unity.com/en-us/cloud-code/3.2/cloudbehaviours) too, they run your C# in Unity's cloud and need Unity 6.7 or newer. Unity's hosting for dedicated servers is a different matter. Unity marked it deprecated on 1 April 2026, and new servers have to come from another company. [What to use now](/compare/unity-gaming-services) is a page of its own." },
      ],
    },
    {
      heading: "Install it and make the first call",
      blocks: [
        {
          steps: [
            "Make a game in the panel and pick the region closest to your players. The game stays in that region for good.",
            "Open Authentication and add Guest.",
            "On the SDK page see that Unity is on, and Unity WebGL if you ship a WebGL build. A new game has both on. Copy the game key.",
            "In the Package Manager of Unity press the plus button, choose Add package from git URL and enter the address below.",
            "Put `AnsekaiBehaviour` on an object and fill in the url `https://ansekai.dev` and the game key.",
            "Add the script below to an object and drag the `AnsekaiBehaviour` into its field.",
          ],
        },
        { label: "Git URL", code: `https://github.com/ansekaihq/Ansekai-Unity.git#upm/v1.5.0` },
        { label: "C#", code: `using ansekai;
using UnityEngine;

public class Game : MonoBehaviour
{
    [SerializeField] AnsekaiBehaviour ansekai_;

    async void Start()
    {
        var client = ansekai_.client;

        // Who played on this device before is still signed in, only a new player becomes a guest
        var signed = await client.auth.me_async();

        if (signed.ok && signed.player == null)
        {
            signed = await client.auth.guest_async();
        }

        if (!signed.ok)
        {
            Debug.Log(signed.error);   // like "method_disabled" or "network_error"
            return;
        }

        await client.data.set_async("level", JsonValue.of(3));
        var level = await client.data.get_async("level");

        Debug.Log(level.value.value.as_long());
    }
}` },
        { text: "Install the tag, not the main branch: only the tag has the native libraries inside. Every call also comes with a callback instead of a Task. A failed call is a result with ok and error, it doesn't throw." },
      ],
    },
    {
      heading: "Find a match and join a room",
      blocks: [
        { text: "Make a room template called duel under Rooms in the panel, paste this Luau and publish it. It counts points and ends when somebody has ten." },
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
        { text: "Then add this to the class above:" },
        { label: "C#", code: `Room room_;

public async void play()
{
    var client = ansekai_.client;
    var matched = await client.rooms.match_async("duel");

    if (!matched.ok)
    {
        Debug.Log(matched.error);
        return;
    }

    room_ = client.rooms.join(matched.value.id, change =>
    {
        if (change.type == RoomEventType.Joined) { Debug.Log("In the room"); }
        if (change.type == RoomEventType.Message) { Debug.Log(change.data); }
        if (change.type == RoomEventType.Closed) { Debug.Log("The room closed"); }
        if (change.type == RoomEventType.Failed) { Debug.Log(change.error); }
    });
}

public void score()
{
    room_.send(JsonValue.make_object().set("kind", "score"));
}` },
        { text: "A new template puts two players together, or opens the room after ten seconds with whoever waits. This room believes every message. In a real game the room decides who scored." },
      ],
    },
    {
      heading: "Movement that the server checks",
      blocks: [
        { text: "Put the `AnsekaiSync` component on the prefab of your character and add the prefab to Synced Prefabs of `AnsekaiBehaviour`. The other players then see it move, without network code of yours. Then send the still colliders of your level to the server with Export Scene in the Ansekai menu, and enter the shape and top speed of the prefab in the room template. The room takes back moves that go through a wall or are too fast. [The guide on movement](/guides/server-authoritative-movement) has every step." },
      ],
    },
    {
      heading: "What it costs",
      blocks: [
        { text: "The Solo plan is $0 with one game, 1 GB of saves and five rooms open at once at up to 8 ticks a second. Studio is $49 and Live $299 a month (December 2026). No plan has a price per player. New accounts on ansekai.dev wait for approval at the moment. [On your own server](/guides/self-host-a-game-backend) you can switch the plan limits off. What every plan has is under [Pricing](/#pricing)." },
      ],
    },
  ],
  questions: [
    { question: "Does it work in a WebGL build?", answer: "Yes, with the same C#. Rooms use a WebSocket there, or WebTransport where the browser has it. Uploading a file by its path doesn't work in a browser, uploading bytes does." },
    { question: "Can I keep Netcode for GameObjects or Mirror?", answer: "Yes, for the match. Ansekai then does accounts, saves and server functions. The rooms of Ansekai are not a transport for them." },
    { question: "Does it replace Multiplay hosting?", answer: "Only if you write the server part of the match in Luau. A Unity server build can't run on Ansekai." },
    { question: "Can I sell a closed source game with it?", answer: "Yes. The package is under the MIT licence." },
  ],
  related: ["/compare/unity-gaming-services", "/compare/photon", "/compare/playfab", "/guides/server-authoritative-movement", "/guides/lag-compensation"],
  sources: [
    { name: "Ansekai docs: Unity SDK", url: "https://docs.ansekai.dev/unity-sdk" },
    { name: "Ansekai docs: rooms", url: "https://docs.ansekai.dev/rooms" },
    { name: "Ansekai docs: synced objects", url: "https://docs.ansekai.dev/sync" },
    { name: "Ansekai docs: plans and billing", url: "https://docs.ansekai.dev/plans-and-billing" },
    { name: "Ansekai for Unity on GitHub", url: "https://github.com/ansekaihq/Ansekai-Unity" },
    { name: "Unity: prices of Relay, Lobby and Matchmaker, checked 26 December 2026", url: "https://unity.com/products/gaming-services/pricing" },
    { name: "Unity status: end of Multiplay hosting", url: "https://status.unity.com/info_notices/362941" },
    { name: "Unity docs: hosting for Matchmaker today", url: "https://docs.unity.com/en-us/matchmaker/multiplay-hosting-migration" },
    { name: "Unity docs: Cloud Behaviours", url: "https://docs.unity.com/en-us/cloud-code/3.2/cloudbehaviours" },
    { name: "Unity docs: Netcode for GameObjects", url: "https://docs-multiplayer.unity3d.com/netcode/current/about/" },
    { name: "Mirror on GitHub", url: "https://github.com/MirrorNetworking/Mirror" },
    { name: "Photon Fusion", url: "https://www.photonengine.com/fusion" },
  ],
};

export default page;
