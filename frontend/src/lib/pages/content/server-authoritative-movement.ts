import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  answer:
    "Never let a client alone decide where its player is. Either the server moves the player from the keys it gets, or the client moves at once and the server checks each move and takes a bad one back. This page explains both ways and sets up the second one with Ansekai, in Godot and in Unity.",
  sections: [
    {
      heading: "Two ways to do it",
      blocks: [
        {
          table: {
            head: ["", "The server plays the inputs", "The server checks the moves"],
            rows: [
              ["The client sends", "Its keys, each with a number", "Its new place and the time"],
              ["Who works out the movement", "The server, and the client predicts the same result", "The client, and the server tests the way there"],
              ["What the player feels", "No delay, a small correction when the prediction was wrong", "No delay, a correction only after a refused move"],
              ["What you write", "The same movement code on both sides, and a replay of inputs", "Normal movement code in the engine, and the rules of the check"],
              ["What a cheater can still do", "Only what the inputs allow", "Anything inside the rules, like always moving at top speed"],
              ["Fits", "Competitive shooters", "Co-op, party games, open worlds"],
            ],
          },
        },
        { text: "The first way is known as client-side prediction with server reconciliation. [Gabriel Gambetta explains it well](https://www.gabrielgambetta.com/client-side-prediction-server-reconciliation.html). Ansekai has no ready framework for it. If your game needs it, look at [netfox](https://github.com/foxssake/netfox) for Godot, or at [Photon Fusion](/compare/photon) for Unity, Unreal and Godot. The rest of this page is about the second way." },
      ],
    },
    {
      heading: "What the server checks",
      blocks: [
        { text: "In Ansekai a match runs in a room, and `AnsekaiSync` keeps the character of a player the same in every client of that room. The room looks at the moves of each character at its next tick:" },
        {
          list: [
            "Speed: the distance must fit in the time that really went by, at the top speed you set, with a little room for the jitter of the network.",
            "Path: the shape of the character is moved from the last accepted place to the new one through your level. A wall in between refuses the move. Slopes and low stairs are fine.",
            "Place: at the end the character must not stand inside a wall.",
          ],
        },
        { text: "A move that passes goes to the other players. One that fails goes to nobody, and the character is put back where the server last accepted it." },
      ],
    },
    {
      heading: "Give the server your level and your rules",
      blocks: [
        {
          steps: [
            "In the panel, create a room template under Rooms and set its tick rate. Solo goes up to 8 ticks a second, Studio to 32, Live to 128.",
            "Open Settings, Deploy keys, and make a key that writes.",
            "Export the level. In Godot, turn the plugin on, open the level and choose Ansekai: Export Scene in the Tools part of the Project menu. In Unity, choose Export Scene in the Ansekai menu. Fill in the server, the id of the game, the key and a name for the world.",
            "In the World card of the template, pick that world.",
            "In the Synced objects card, add an entry for the character. Its name is the path of the scene in Godot, like `res://hero.tscn`, or the name of the prefab in Unity. Set the shape, its center and the top speed.",
            "Publish the template.",
          ],
        },
        { text: "Don't skip the entry. Without any entry the server only checks a speed of 10 meters a second and no walls. The top speed includes falling and jumping, so set it higher than the walking speed. The height of a capsule is its straight part: a Godot capsule 1.8 m high with a radius of 0.4 m is 1.0 here." },
        { text: "From Godot the export takes every `CollisionShape3D` of a `StaticBody3D`. From Unity it takes every enabled collider that is no trigger and has no Rigidbody. After a change to the level, export again and publish the template again." },
      ],
    },
    {
      heading: "Set up the character in Godot",
      blocks: [
        {
          steps: [
            "Use Godot 4.5 or newer and version 1.5.0 of the plugin or newer. The version in the AssetLib is older, so take the zip from the [releases on GitHub](https://github.com/ansekaihq/Ansekai-Godot/releases) and copy `addons/ansekai` into your project.",
            "Put an `AnsekaiSync` node under the `CharacterBody3D` of your character scene.",
            "Add the nodes that only the own player needs to `only_mine`, like the one that reads the keys and the camera. They are off on the copies of other players.",
            "Register the scene before you join a room, or add it to the list in the project settings under Ansekai, Sync, Scenes.",
          ],
        },
        { label: "GDScript", code: `func _ready():
	AnsekaiSync.register("res://hero.tscn")   # or a PackedScene` },
        { text: "Then sign the player in and join a room. The character keeps walking with `move_and_slide` as before, and the node sends its place every frame." },
        { label: "GDScript", code: `var matched = await ansekai.find_match("duel").done
var room := ansekai.join(matched.body.id)` },
      ],
    },
    {
      heading: "Set up the character in Unity",
      blocks: [
        {
          steps: [
            "Use Unity 2021.3 or newer and add an `AnsekaiBehaviour` with the url and the game key to your scene.",
            "Put `AnsekaiSync` on the root of the character prefab.",
            "Add the prefab to Synced Prefabs of `AnsekaiBehaviour`. Copies of other players are only made from that list.",
            "Add the input script and the camera to Only Mine.",
            "Join a room and make the character with Instantiate.",
          ],
        },
        { label: "C#", code: `client.rooms.match("duel", matched =>
{
    if (!matched.ok) { Debug.Log(matched.error); return; }

    var room = client.rooms.join(matched.value.id, change =>
    {
        if (change.type == RoomEventType.State) { /* room.state has it already */ }
        if (change.type == RoomEventType.Message) { Debug.Log(change.data); }
    });
});` },
      ],
    },
    {
      heading: "Hear about players who break the rules",
      blocks: [
        { text: "Each refused move raises the suspicion of its player, a number from 0 to 1 that fades with time. The Luau code of the room can react to it. Nobody is kicked unless you set a level for it in the World card." },
        { label: "Luau", code: `ansekai.on("cheat", function(ctx, player, report)
  -- report.kind is "wall", "inside", "speed", "teleport" or "float", report.by is in meters
  if report.suspicion > 0.8 then
    ansekai.room.send(player, { warning = "moves the server can't follow" })
  end
end)` },
        { text: "Count goals and pickups in the room too. `ansekai.room.sync.position(player)` gives the last accepted place, so nobody wins one with a move through a wall." },
      ],
    },
    {
      heading: "What this doesn't do",
      blocks: [
        {
          list: [
            "It doesn't check shots, [lag compensation](/guides/lag-compensation) is for that. It doesn't find aim bots, or players who see through walls while every position goes to everyone.",
            "It doesn't protect values the client keeps, like health. Keep those in the code of the room.",
            "It is for 3D bodies. A 2D game sends its place with `room.input`, and your room code compares the distance with the time. [Ridgeline Arena](https://github.com/ansekaihq/Ansekai-Web/tree/main/examples/fps), our browser example, checks the speed of its players this way.",
          ],
        },
      ],
    },
  ],
  questions: [
    { question: "Does the player feel the check?", answer: "Not in normal play. The character moves at once on its own client and the check runs behind it. Only a refused move is felt, because the character is put back about a round trip later." },
    { question: "What happens on a bad connection?", answer: "A lost packet only makes the next move longer, and its time says so. After a pause of the network up to two seconds of movement count, so a short hiccup is not taken for a cheat." },
    { question: "Can I use MultiplayerSynchronizer from Godot with this?", answer: "No. `MultiplayerSynchronizer` and `@rpc` run over the multiplayer API of Godot, and Ansekai talks to its rooms through its own plugin. A game with a Godot server of its own can keep the engine's nodes and write the checks itself." },
    { question: "Does it work in the browser?", answer: "In Unity WebGL builds, yes, `AnsekaiSync` included. A game in TypeScript has the same as calls in the Web SDK. The Godot plugin has no web export." },
  ],
  related: ["/guides/lag-compensation", "/engines/godot", "/engines/unity", "/guides/godot-matchmaking"],
  sources: [
    { name: "Ansekai docs: Synced objects", url: "https://docs.ansekai.dev/sync" },
    { name: "Ansekai docs: Worlds", url: "https://docs.ansekai.dev/worlds" },
    { name: "Releases of the Ansekai plugin for Godot", url: "https://github.com/ansekaihq/Ansekai-Godot/releases" },
    { name: "Ansekai SDK for Unity", url: "https://github.com/ansekaihq/Ansekai-Unity" },
    { name: "Ridgeline Arena, the browser example", url: "https://github.com/ansekaihq/Ansekai-Web/tree/main/examples/fps" },
    { name: "Gabriel Gambetta: Client-Side Prediction and Server Reconciliation", url: "https://www.gabrielgambetta.com/client-side-prediction-server-reconciliation.html" },
    { name: "netfox, addons for Godot", url: "https://github.com/foxssake/netfox" },
    { name: "Photon Fusion", url: "https://www.photonengine.com/fusion" },
    { name: "Godot docs: MultiplayerSynchronizer", url: "https://docs.godotengine.org/en/stable/classes/class_multiplayersynchronizer.html" },
  ],
};

export default page;
