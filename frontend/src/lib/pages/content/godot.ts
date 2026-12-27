import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  answer:
    "Ansekai is a backend for multiplayer games with a plugin for Godot 4.5 and newer. It has player accounts, saves, matchmaking and rooms that run your server code, and you call all of it from GDScript with await. The server is open source, so you can use the hosted one at ansekai.dev or run it yourself.",
  sections: [
    {
      heading: "Do you need a backend?",
      blocks: [
        { text: "Godot can connect players without one. Its high-level multiplayer has RPCs and the `MultiplayerSynchronizer`. For a game on one network or with a few friends that is often enough." },
        { text: "The rest is left to you. A player who hosts at home has to forward a UDP port. Godot connects peers but doesn't know who a player is, so there are no accounts and no saves. Strangers have no way to find each other. A backend is for those parts." },
      ],
    },
    {
      heading: "What a Godot game gets",
      blocks: [
        {
          table: {
            head: ["You need", "Ansekai has", "In GDScript"],
            rows: [
              ["Sign in", "Guests, email and password, Google", "`guest(), login(), register(), google()`"],
              ["Saves", "JSON values for each player, 12 KB each and up to 100 keys", "`request(\"data.set\", ...)`"],
              ["Values everybody shares", "A realtime database with paths", "`subscribe(path)`"],
              ["Files", "Uploads of players, like replays or levels", "`upload(), download()`"],
              ["Finding opponents", "A line for each game mode and region", "`find_match(template)`"],
              ["The match itself", "Rooms that run Luau on the server, 1 to 128 ticks a second", "`join(room_id)`"],
              ["Texts and remote config", "Changed in the panel, no new build needed", "`load_content(), text(), config()`"],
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
            "Web exports. A browser can't load the plugin, so a Godot game exported to the web can't use it.",
            "Godot 3, and Godot 4.0 to 4.4.",
            "`MultiplayerSynchronizer` and `@rpc` over Ansekai. Your game talks to rooms through the plugin.",
            "Running a headless Godot build. Server code is Luau.",
            "Matchmaking by skill or with a party. It counts players and waits, in the region with the best ping.",
            "Leaderboards, friends, chat and voice as ready modules, and sign in with Steam.",
          ],
        },
        { text: "If one of these decides it for you, look at the others. [Photon Fusion](/compare/photon) has an SDK for Godot 4.6 and newer that also exports to the web. [Nakama](/compare/nakama) has a GDScript client that keeps Godot's own RPCs working, with friends and leaderboards included. For client-side prediction in GDScript there is [netfox](https://github.com/foxssake/netfox), a free addon." },
      ],
    },
    {
      heading: "Connect from GDScript",
      blocks: [
        {
          steps: [
            "Make a game in the panel and pick the region closest to your players. The game stays in that region for good.",
            "Open Authentication and add Guest.",
            "Install the plugin. Download ansekai-godot from the [releases on GitHub](https://github.com/ansekaihq/Ansekai-Godot/releases), copy `addons/ansekai` into your project and turn it on in the Plugins tab of the project settings.",
            "Add an `AnsekaiClient` node to your scene and name it Ansekai.",
            "Copy the game key from the SDK page of the panel into this script.",
          ],
        },
        { label: "GDScript", code: `extends Node

@onready var ansekai: AnsekaiClient = $Ansekai

func _ready():
	ansekai.url = "https://ansekai.dev"
	ansekai.game_key = "key from the SDK page of the panel"

	# Who played on this device before is still signed in, only a new player becomes a guest
	var result = await ansekai.me().done

	if result.ok and result.body.player == null:
		result = await ansekai.guest().done

	if not result.ok:
		print(result.error)   # like "method_disabled" or "network_error"
		return

	await ansekai.request("data.set", {"key": "spot", "value": Vector3(1, 2, 3)}).done
	var spot = (await ansekai.request("data.get", {"key": "spot"}).done).body.entry.value   # a Vector3
	print(spot)` },
        { text: "Every call gives back a request. Await its done signal and you get a Dictionary with ok, error, status and body. The session is kept in `user://ansekai.json`, so a guest is the same player on the next start." },
        { text: "The plugin is in the AssetLib too, but the version there is older: 1.2.0 against 1.6.0 on GitHub in December 2026. Synced bodies came after 1.2.0." },
      ],
    },
    {
      heading: "Find a match and join a room",
      blocks: [
        { text: "A room runs the code of a room template. Make a template called duel under Rooms in the panel, paste this Luau and publish it. It counts points and ends when somebody has ten." },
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
        { text: "A new template puts two players together. If nobody else comes, the room opens after ten seconds with the one who waits, so you can test it alone. Add this to the script above:" },
        { label: "GDScript", code: `var room: AnsekaiRoom

func play():
	var matched = await ansekai.find_match("duel").done

	if not matched.ok:
		print(matched.error)
		return

	room = ansekai.join(matched.body.id)
	room.joined.connect(func(info, players): print("in the room"))
	room.message.connect(func(data): print(data))
	room.closed.connect(func(reason, result): print(reason, " ", result))
	room.failed.connect(func(error): print(error))

func score():
	room.send({"kind": "score"})` },
        { text: "This room believes every message, which is fine for a first test. In a real game the room decides who scored." },
      ],
    },
    {
      heading: "Movement that the server checks",
      blocks: [
        { text: "For 3D games there is a node called `AnsekaiSync`. Put it under the body of your character and add the scene to the list in the project settings. The other players then see the character move, without network code of yours. Then export your level to the server as a world and enter the shape and top speed of the character in the room template. The room takes back moves that go through a wall or are too fast. [The guide on movement](/guides/server-authoritative-movement) has every step." },
        { text: "`AnsekaiSync` is for 3D bodies. A 2D game sends its moves with `room.input()` and checks them in the Luau of the room." },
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
    { question: "Does Ansekai work with Godot 4.4 or older?", answer: "No. The plugin is a GDExtension built for Godot 4.5 and newer." },
    { question: "Do players have to forward a port?", answer: "No. Every player connects out to the server, and nobody connects to the computer of another player." },
    { question: "Can I use C# in Godot?", answer: "Plan with GDScript. Our docs and the demo use GDScript only, and we have no tested C# example for Godot." },
    { question: "Can I sell a closed source game with it?", answer: "Yes. The plugin is under the MIT licence, so your game keeps its code closed." },
    { question: "Is there an example project?", answer: "Yes. The repository of the plugin has Cube Party, a small arena game with synced bodies, a scoreboard and the room code." },
  ],
  related: ["/guides/godot-matchmaking", "/guides/godot-player-accounts", "/guides/godot-cloud-saves", "/guides/godot-multiplayer-without-port-forwarding", "/compare/nakama", "/compare/photon"],
  sources: [
    { name: "Ansekai docs: Godot SDK", url: "https://docs.ansekai.dev/godot-sdk" },
    { name: "Ansekai docs: rooms", url: "https://docs.ansekai.dev/rooms" },
    { name: "Ansekai docs: synced objects", url: "https://docs.ansekai.dev/sync" },
    { name: "Ansekai docs: plans and billing", url: "https://docs.ansekai.dev/plans-and-billing" },
    { name: "Ansekai for Godot on GitHub, with releases", url: "https://github.com/ansekaihq/Ansekai-Godot/releases" },
    { name: "Godot docs: high-level multiplayer", url: "https://docs.godotengine.org/en/stable/tutorials/networking/high_level_multiplayer.html" },
    { name: "Godot docs: ENetMultiplayerPeer, about port forwarding", url: "https://docs.godotengine.org/en/stable/classes/class_enetmultiplayerpeer.html" },
    { name: "Godot forum: multiplayer and user log in", url: "https://forum.godotengine.org/t/multiplayer-x-user-log-in/142052" },
    { name: "Photon: Fusion SDK for Godot", url: "https://doc.photonengine.com/fusion-godot/v3-shared-authority/getting-started/sdk-download" },
    { name: "Nakama client for Godot", url: "https://github.com/heroiclabs/nakama-godot" },
    { name: "Nakama features", url: "https://github.com/heroiclabs/nakama" },
    { name: "netfox for Godot", url: "https://github.com/foxssake/netfox" },
  ],
};

export default page;
