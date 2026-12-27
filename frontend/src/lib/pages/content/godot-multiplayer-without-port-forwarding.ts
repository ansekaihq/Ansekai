import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  answer:
    "Your friend can't connect because your router drops connections from outside that nobody at home asked for. You get around it when both of you connect out to something with a public address: a relay, a rented server, or a room on a backend. This page compares the ways, then builds a game where a friend joins with a short code.",
  sections: [
    {
      heading: "Why it works at home and not over the internet",
      blocks: [
        { text: "At home your computer has an address such as `192.168.1.20`. It only counts inside your network. The internet sees the address of your router, and the router doesn't know which computer a stranger wants. Port forwarding is the rule that tells it." },
        {
          list: [
            "The high level multiplayer of Godot uses UDP. A rule for TCP does nothing, and a website that tests TCP ports says closed even when your rule is right.",
            "Some internet providers put many customers behind one address. Then your router isn't the last one, and forwarding a port on it usually doesn't help.",
            "Even when it works, every player who wants to host has to do it.",
          ],
        },
      ],
    },
    {
      heading: "The ways around it",
      blocks: [
        {
          table: {
            head: ["Way", "What it does", "What to know"],
            rows: [
              ["[UPNP class](https://docs.godotengine.org/en/stable/classes/class_upnp.html) of Godot", "Asks the router to open the port by itself", "Not every router allows it. The calls block, so run them in a thread"],
              ["[netfox](https://github.com/foxssake/netfox) with [noray](https://github.com/foxssake/noray)", "Helps two players reach each other, with a relay when that fails", "Free and open source, keeps your RPCs. The public server is for tests, so run your own for a release"],
              ["[Epic Online Services](/compare/epic-online-services) with [EOSG](https://github.com/3ddelano/epic-online-services-godot)", "Peer to peer through Epic, with relays", "Free, keeps your RPCs. A community plugin"],
              ["WebRTC", "Direct connections, built into web exports", "Needs a signaling server, and a plugin outside the browser"],
              ["A rented server", "Runs your game with `--headless` on a public address", "Keeps your RPCs. You pay for it and look after it"],
              ["[Nakama](/compare/nakama)", "Sends the RPCs of Godot through its server", "Open source, you host it or pay for hosting"],
              ["Rooms of Ansekai", "The match runs as Luau on the server", "No RPCs of Godot, you use the calls of the plugin"],
            ],
          },
        },
      ],
    },
    {
      heading: "Which one fits you",
      blocks: [
        { text: "If your game already works on your home network with `@rpc` and `MultiplayerSynchronizer`, don't rewrite it. Take noray, EOSG or a rented server, because they keep the code you have." },
        { text: "Ansekai fits a game that starts now, and one where the server should have the last word. Nobody hosts, so the match goes on when the first player leaves. Accounts and saves come from the same place." },
      ],
    },
    {
      heading: "Step 1: A room for friends",
      blocks: [
        {
          steps: [
            "Create a game on ansekai.dev or on your own server, and add Guest in Authentication.",
            "In Rooms make a template called friends, turn on Close when it stays empty and set it to 60 seconds, paste the first code and publish it.",
            "In Plugins make a plugin called codes, paste the second code and publish it.",
          ],
        },
        { label: "Luau", code: `ansekai.on("message", function(ctx, player, message)
  if message.kind == "move" then
    ansekai.room.state.set("players/" .. player, { at = message.at })
  end
end)

ansekai.on("leave", function(ctx, player)
  ansekai.room.state.delete("players/" .. player)
end)` },
        { text: "The plugin opens a room and gives it a code. Only players it lets in can join, so a stranger who finds the id of the room stays out." },
        { label: "Luau", code: `local LETTERS = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789"

ansekai.rpc("host", function(ctx)
  local code = ""

  for index = 1, 6 do
    local at = math.random(#LETTERS)
    code ..= string.sub(LETTERS, at, at)
  end

  -- Only the players named here can join
  local room = ansekai.rooms.create("friends", { players = { ctx.player } })
  ansekai.cache.set("code-" .. code, room, { ttl = 3600 })

  return { room = room, code = code }
end)

ansekai.rpc("enter", function(ctx, params)
  local code = string.match(string.upper(tostring(params.code)), "^%s*(%w+)%s*$")
  local room = code and ansekai.cache.get("code-" .. code)

  if not room then
    ansekai.fail("wrong_code")
  end

  ansekai.rooms.add(room, ctx.player)

  return { room = room }
end)` },
      ],
    },
    {
      heading: "Step 2: Host and join from Godot",
      blocks: [
        { text: "Install the plugin from the [releases on GitHub](https://github.com/ansekaihq/Ansekai-Godot/releases). It needs Godot 4.5 or newer. Make a `Node2D` scene with an `AnsekaiClient` called Ansekai, two buttons called Host and Join, a `LineEdit` called Code and a `Sprite2D` called Me that your own code moves." },
        { label: "GDScript", code: `extends Node2D

@onready var ansekai: AnsekaiClient = $Ansekai

var room: AnsekaiRoom
var friends := {}   # The id of a player and its sprite

func _ready():
	ansekai.url = "https://ansekai.dev"
	ansekai.game_key = "key from the SDK page of the panel"

	var player = await ansekai.me().done

	if player.ok and player.body.player == null:
		await ansekai.guest().done

	$Host.pressed.connect(host)
	$Join.pressed.connect(join_friend)

func host():
	var made = await ansekai.request("plugins.call", {"name": "host"}).done

	if made.ok:
		$Code.text = made.body.result.code   # The player reads this to the friend
		enter(made.body.result.room)

func join_friend():
	var found = await ansekai.request("plugins.call", {"name": "enter", "params": {"code": $Code.text}}).done

	if found.ok:
		enter(found.body.result.room)
	else:
		print(found.error)   # "wrong_code"

func enter(id: String):
	room = ansekai.join(id)
	room.state_changed.connect(on_state)
	room.failed.connect(func(error): print(error))

func _physics_process(_delta):
	if room != null:
		room.input({"kind": "move", "at": $Me.position})

func on_state(change):
	for key in change.set:
		var id: String = key.trim_prefix("players/")

		if id == ansekai.player().id:
			continue

		if not friends.has(id):
			friends[id] = $Me.duplicate()
			add_child(friends[id])

		var at = change.set[key].at
		friends[id].position = Vector2(at.x, at.y)

	for key in change.removed:
		var id: String = key.trim_prefix("players/")

		if friends.has(id):
			friends[id].queue_free()
			friends.erase(id)` },
        { text: "We ran this in Godot 4.7.2 with two clients against Ansekai 1.20.1 in December 2026. No port is opened on either side, because both clients only connect out." },
      ],
    },
    {
      heading: "Before you ship it",
      blocks: [
        {
          list: [
            "Friends jump from place to place here, because the room sends 8 states a second in the free plan. Draw them a little late and blend between two states. The plugin has `AnsekaiTimeline` for that.",
            "The room believes every position. That is fine among friends. For a game against strangers [let the server check the moves](/guides/server-authoritative-movement).",
            "The free plan has five rooms open at once. A code works for an hour, as long as a room lasts by default.",
          ],
        },
      ],
    },
  ],
  questions: [
    { question: "Why does my game work on LAN but not online?", answer: "On the same network the computers reach each other directly. From outside the router is in the way. The address `192.168.x.x` that works at home means nothing on the internet." },
    { question: "Is a room slower than a direct connection?", answer: "It can be. Everything goes through the server, so what counts is how close it is to both players. Two neighbours are faster with a direct connection. The hosted network has servers in Singapore, Germany, Istanbul and N. Virginia." },
    { question: "Can a Godot web export join these rooms?", answer: "Not today, the plugin has no library for the browser. A web export can use WebSocket or WebRTC from Godot itself. ENet doesn't work there." },
    { question: "Is it safe to forward a port?", answer: "It opens one port of your computer to everybody, and whoever joins sees your home address. For an evening with friends many people accept that. For a game with strangers use a server or a relay." },
  ],
  related: ["/guides/godot-matchmaking", "/engines/godot", "/compare/epic-online-services", "/guides/websocket-webrtc-webtransport", "/guides/server-authoritative-movement"],
  sources: [
    { name: "Godot docs: high level multiplayer, UDP and port forwarding", url: "https://docs.godotengine.org/en/stable/tutorials/networking/high_level_multiplayer.html" },
    { name: "Godot docs: UPNP class and its pitfalls", url: "https://docs.godotengine.org/en/stable/classes/class_upnp.html" },
    { name: "Godot docs: WebRTC and signaling", url: "https://docs.godotengine.org/en/stable/tutorials/networking/webrtc.html" },
    { name: "Godot docs: networking in web exports", url: "https://docs.godotengine.org/en/stable/tutorials/export/exporting_for_web.html" },
    { name: "Godot docs: dedicated servers and --headless", url: "https://docs.godotengine.org/en/stable/tutorials/export/exporting_for_dedicated_servers.html" },
    { name: "Godot forum: a friend can't reach the server", url: "https://forum.godotengine.org/t/server-cant-be-acessed-by-different-computers/115562" },
    { name: "Wikipedia: providers that share one address, carrier-grade NAT", url: "https://en.wikipedia.org/wiki/Carrier-grade_NAT" },
    { name: "netfox, and the note on its public noray server", url: "https://github.com/foxssake/netfox" },
    { name: "noray, punch-through and relay", url: "https://github.com/foxssake/noray" },
    { name: "EOSG, Epic Online Services for Godot", url: "https://github.com/3ddelano/epic-online-services-godot" },
    { name: "Nakama for Godot and its multiplayer bridge", url: "https://github.com/heroiclabs/nakama-godot" },
    { name: "Ansekai docs: rooms", url: "https://docs.ansekai.dev/rooms" },
    { name: "Ansekai docs: Godot SDK", url: "https://docs.ansekai.dev/godot-sdk" },
  ],
};

export default page;
