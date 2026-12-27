import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  answer:
    "You need a server that keeps waiting players in a line and opens a match when enough of them are there. Godot connects players who already know an address, it doesn't find them for each other. With Ansekai your game calls `find_match`, waits, and joins the room that opened. This page builds a small duel for two players that way.",
  sections: [
    {
      heading: "What you need",
      blocks: [
        {
          list: [
            "Godot 4.5 or newer, for desktop, Android or iOS. The plugin doesn't load in a web export.",
            "An account on ansekai.dev, or Ansekai on your own server. A new account on ansekai.dev is a request first, and we let people in by hand at the moment.",
            "The plugin. Take ansekai-godot from [the newest release on GitHub](https://github.com/ansekaihq/Ansekai-Godot/releases), copy `addons/ansekai` into your project and turn it on in Project Settings, Plugins. It is in the AssetLib too, but the version there can be older.",
          ],
        },
      ],
    },
    {
      heading: "Step 1: Set up the game in the panel",
      blocks: [
        {
          steps: [
            "Press Create game and pick the region closest to your players. The game stays in that region.",
            "Open Authentication and add Guest, so players can start without an account.",
            "Open Rooms, press New template and call it duel.",
            "In the Matching card set Players in a match to 2 and Wait at most to 600 seconds.",
            "Paste the code of step 2 and press Publish.",
            "Copy the game key from the SDK page. It names your game and is not a secret.",
          ],
        },
      ],
    },
    {
      heading: "Step 2: Write the match",
      blocks: [
        { text: "Every match runs its own copy of this Luau on the server. The first player with ten points wins. The server counts, so a player can't send a score." },
        { label: "Luau", code: `local scores = {}
local alone = 0

ansekai.on("join", function(ctx, player)
  scores[player] = 0
  ansekai.room.broadcast({ scores = scores })
end)

ansekai.on("leave", function(ctx, player)
  scores[player] = nil
end)

ansekai.on("message", function(ctx, player, message)
  -- Nothing counts until both are here
  if message.kind == "score" and #ansekai.room.players() == 2 then
    scores[player] += 1
    ansekai.room.broadcast({ scores = scores })
  end

  if scores[player] >= 10 then
    ansekai.room.close({ winner = player })
  end
end)

-- The other one left or never came: whoever is alone for ten seconds wins
ansekai.tick(function(ctx, seconds)
  local here = ansekai.room.players()
  alone = #here == 1 and alone + seconds or 0

  if alone > 10 then
    ansekai.room.close({ winner = here[1] })
  end
end)` },
      ],
    },
    {
      heading: "Step 3: Find a match from Godot",
      blocks: [
        { text: "Make a Control scene with an `AnsekaiClient` node called Ansekai, three buttons called Play, Cancel and Hit, and a `Label` called Status. Put this script on the root." },
        { label: "GDScript", code: `extends Control

@onready var ansekai: AnsekaiClient = $Ansekai

var room: AnsekaiRoom

func _ready():
	ansekai.url = "https://ansekai.dev"
	ansekai.game_key = "key from the SDK page of the panel"

	$Play.pressed.connect(play)
	$Cancel.pressed.connect(ansekai.cancel_match)
	$Hit.pressed.connect(hit)

func play():
	$Play.disabled = true
	$Status.text = "Signing in..."

	# The session stays on the device, only a new player becomes a guest
	var player = await ansekai.me().done

	if player.ok and player.body.player == null:
		player = await ansekai.guest().done

	if not player.ok:
		return stop(player.error)

	$Status.text = "Looking for an opponent..."
	var matched = await ansekai.find_match("duel").done

	if not matched.ok:
		return stop(matched.error)   # "aborted" after Cancel

	room = ansekai.join(matched.body.id)
	room.message.connect(on_message)
	room.closed.connect(on_closed)
	room.failed.connect(stop)
	room.lost.connect(func(): stop("The connection dropped"))

func hit():
	if room != null:
		room.send({"kind": "score"})

func on_message(data):
	$Status.text = "Scores: %s" % [data.scores.values()]

func on_closed(reason, result):
	if result == null:
		return stop(reason)

	stop("You won" if result.winner == ansekai.player().id else "You lost")

func stop(why):
	$Status.text = why
	$Play.disabled = false
	room = null` },
        { text: "We ran this code in Godot 4.7.2 with two clients against Ansekai 1.20.1 in December 2026." },
      ],
    },
    {
      heading: "Step 4: Try it with two windows",
      blocks: [
        { text: "Two windows on one machine share the session file, so they would be the same player. Give the second one a file of its own. Add this at the top of `_ready` and start the second window with `--profile=2`." },
        { label: "GDScript", code: `for argument in OS.get_cmdline_user_args() + OS.get_cmdline_args():
	if argument.begins_with("--profile="):
		ansekai.storage_path = "user://ansekai-%s.json" % argument.substr(10)` },
      ],
    },
    {
      heading: "How the line works",
      blocks: [
        {
          list: [
            "There is one line for each template and region. Whoever came first is matched first.",
            "The SDK pings a server in each region of your game and waits in the fastest one. A second parameter of `find_match` names a region instead.",
            "When the wait is over, a room opens with whoever is there. The default is 10 seconds, so a lone player gets a room alone. That is right for a game with bots.",
            "A player leaves the line after two minutes and the SDK asks again by itself. That is why 600 seconds means that a room only opens when it is full.",
          ],
        },
      ],
    },
    {
      heading: "What it doesn't do",
      blocks: [
        { text: "There is no skill rating, no party and no team in the line, and it never fills a match that already runs. A game that needs this writes its own matching in Luau with `ansekai.rooms.create` and `ansekai.rooms.add`. If you need rules for skill today, look at [Nakama](/compare/nakama): [its matchmaker](https://heroiclabs.com/docs/nakama/concepts/multiplayer/matchmaker/) works with properties and queries." },
        { text: "For an arena that players enter at any time you don't need a line. Call its template arena and turn on Players can open rooms there, then take the first room with a free place, or open one:" },
        { label: "GDScript", code: `var listed = await ansekai.request("rooms.list", {"template": "arena"}).done
var room_id := ""

if listed.ok:
	for info in listed.body.rooms:
		if info.players < info.maxPlayers:
			room_id = info.id
			break

if room_id.is_empty():
	var made = await ansekai.request("rooms.create", {"template": "arena"}).done

	if not made.ok:
		print(made.error)
		return

	room_id = made.body.room.id

room = ansekai.join(room_id)` },
      ],
    },
  ],
  questions: [
    { question: "Do I need a dedicated Godot server for this?", answer: "No. The match runs as Luau in a room, and your players only run the game. If you already have a headless Godot server and want to keep it, take a host for dedicated servers such as Edgegap. It has [a matchmaking addon](https://store.godotengine.org/asset/edgegap-godot/matchmaking-and-server-browser-lobbies-for-godot/) for Godot 4.3 and newer." },
    { question: "Can I keep my @rpc functions and MultiplayerSynchronizer?", answer: "No. The plugin talks to rooms through its own calls and doesn't plug into the multiplayer API of Godot. For a game that is already built on RPCs, a relay or a dedicated server is less work." },
    { question: "Does it work in a web export?", answer: "Not today. The plugin has no library for the browser. A game written for the web in TypeScript can use [the Web SDK](/engines/web) and meet the same players." },
    { question: "How many matches fit in the free plan?", answer: "Five rooms at the same time, at 8 ticks a second. For this duel that is ten players in matches at once. Studio has 100 rooms and Live 1,000, see [Pricing](/#pricing)." },
  ],
  related: ["/engines/godot", "/guides/godot-player-accounts", "/guides/godot-multiplayer-without-port-forwarding", "/guides/server-authoritative-movement", "/compare/nakama"],
  sources: [
    { name: "Ansekai docs: rooms and matching", url: "https://docs.ansekai.dev/rooms" },
    { name: "Ansekai docs: Godot SDK", url: "https://docs.ansekai.dev/godot-sdk" },
    { name: "Releases of the Godot plugin", url: "https://github.com/ansekaihq/Ansekai-Godot/releases" },
    { name: "Godot docs: high level multiplayer", url: "https://docs.godotengine.org/en/stable/tutorials/networking/high_level_multiplayer.html" },
    { name: "Nakama docs: matchmaker with properties and queries", url: "https://heroiclabs.com/docs/nakama/concepts/multiplayer/matchmaker/" },
    { name: "Edgegap: matchmaking addon for Godot", url: "https://store.godotengine.org/asset/edgegap-godot/matchmaking-and-server-browser-lobbies-for-godot/" },
  ],
};

export default page;
