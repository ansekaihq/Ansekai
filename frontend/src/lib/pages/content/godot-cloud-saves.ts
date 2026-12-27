import type { PageContent } from "@/lib/pages/types";

const page: PageContent = {
  answer:
    "Sign the player in, keep the save as one value on a server, and write it with the version you read last, so a second device can't overwrite it by accident. The script below does that with Ansekai. It keeps a copy on the device for the time without a connection, and asks the player when two devices saved.",
  sections: [
    {
      heading: "Only on Steam? Take Steam Cloud",
      blocks: [
        { text: "[Steam Cloud](https://partner.steamgames.com/doc/features/cloud) copies the save files of your game to the player's other computers. With Auto-Cloud you name the files on the Steamworks site and write no code. If your game is only on Steam, that is the better answer. You need a backend when the same player plays on a phone and a computer, or outside of Steam." },
      ],
    },
    {
      heading: "Step 1: Set up the game",
      blocks: [
        {
          steps: [
            "Create a game on ansekai.dev or on your own server, and add Guest and Email and password in Authentication.",
            "Install the plugin from the [releases on GitHub](https://github.com/ansekaihq/Ansekai-Godot/releases). It needs Godot 4.5 or newer and runs on desktop, Android and iOS, not in a web export.",
            "Sign the player in. A guest exists on one device only. To load the save on another one, the player needs an email or a Google account. [The guide on player accounts](/guides/godot-player-accounts) has that code.",
          ],
        },
      ],
    },
    {
      heading: "Step 2: The script",
      blocks: [
        { text: "Make a scene with a plain Node called Cloud and an `AnsekaiClient` called Ansekai under it. Add the scene to the autoloads, so the whole game uses one client. Then put this script on Cloud." },
        { label: "GDScript", code: `extends Node

signal two_saves(theirs)   # Another device saved too, ask the player which one to keep

@onready var ansekai: AnsekaiClient = $Ansekai

var state := {"save": {"level": 1}, "version": 0, "unsent": false}
var sending := false

# Call this after every sign in
func start():
	read_file()
	var found = await ansekai.request("data.get", {"key": "save"}).done

	if found.ok and found.body.entry.version != state.version:
		if state.unsent:
			two_saves.emit(found.body.entry)
		else:
			keep(found.body.entry, false)
	elif state.unsent:
		push()

# Call this when the player reached something
func store(save: Dictionary):
	state.save = save.duplicate(true)
	state.unsent = true
	write_file()
	push()

# The answer to two_saves: the save of this device or the one of the server
func keep(theirs: Dictionary, mine: bool):
	state.version = theirs.version
	state.unsent = mine

	if not mine:
		state.save = theirs.value

	write_file()
	push()

func push():
	if sending:
		return

	sending = true

	while state.unsent:
		state.unsent = false
		var sent = await ansekai.request("data.set", {"key": "save", "value": state.save, "version": state.version}).done

		if sent.ok:
			state.version = sent.body.entry.version
			continue

		state.unsent = true   # Stays in the file and goes out at the next save or start

		if sent.error == "version_conflict":
			var found = await ansekai.request("data.get", {"key": "save"}).done

			if found.ok:
				two_saves.emit(found.body.entry)
		break

	sending = false
	write_file()

func file_name() -> String:
	return "user://save-%s.dat" % ansekai.player().id

func write_file():
	FileAccess.open(file_name(), FileAccess.WRITE).store_var(state)

func read_file():
	state = {"save": {"level": 1}, "version": 0, "unsent": false}

	if FileAccess.file_exists(file_name()):
		state = FileAccess.open(file_name(), FileAccess.READ).get_var()` },
        { text: "We ran it in Godot 4.7.2 against Ansekai 1.20.1 in December 2026, with two clients of one player that saved against each other." },
      ],
    },
    {
      heading: "Step 3: Use it in the game",
      blocks: [
        { label: "GDScript", code: `# After the player signed in
await Cloud.start()
print("Level ", Cloud.state.save.level)

# At a checkpoint
Cloud.store({"level": 4, "at": Vector3(1, 2, 3)})` },
        { text: "Connect `two_saves` to a small dialog that shows both saves, for example the level of each. Then call `Cloud.keep(theirs, true)` for the save of this device or `Cloud.keep(theirs, false)` for the other one." },
      ],
    },
    {
      heading: "Why the version matters",
      blocks: [
        { text: "Every write raises the version of the value. The script sends the version it knows. If another device wrote in between, the server refuses the write with `version_conflict` and nothing is lost. Without this check the last device wins, and an old tablet can wipe out a week of progress. The version 0 means that the value may only be created, not replaced." },
        { text: "Without a connection the save goes to the file first and is marked as unsent. The next save or the next start sends it. The file has the id of the player in its name, so two players on one device don't mix." },
      ],
    },
    {
      heading: "Keep gold out of the save",
      blocks: [
        { text: "The client writes this save, so a player who changes the game can write level 99. For a game played alone that is often fine. Things that others see or that cost money belong in a key of their own. Give the key gold the access Server in the Keys tab of Player Data. The game can then only read it, and a plugin changes it:" },
        { label: "Luau", code: `ansekai.rpc("buy", function(ctx, params)
  local gold = ansekai.data.get(ctx.player, "gold") or 0

  if gold < 10 then
    ansekai.fail("not_enough_gold")
  end

  ansekai.data.set(ctx.player, "gold", gold - 10)

  return { gold = gold - 10 }
end)` },
        { label: "GDScript", code: `var bought = await ansekai.request("plugins.call", {"name": "buy", "params": {"item": "torch"}}).done

if bought.ok:
	print(bought.body.result.gold)
else:
	print(bought.error)   # "not_enough_gold"` },
      ],
    },
    {
      heading: "Limits and bigger saves",
      blocks: [
        {
          list: [
            "A value is 12 KB at most as JSON, and a player has up to 100 keys. Split a bigger save into several keys, such as hero, world and quests.",
            "A Vector3 comes back as a Vector3. Other Godot types, such as colors or resources, have to become numbers, text or lists first.",
            "A world of blocks or a replay goes to Files. The free plan takes files up to 50 MB and keeps 1 GB for the whole account. The setting for players starts at 10 MB.",
          ],
        },
        { label: "GDScript", code: `var sent = await ansekai.upload_file("user://world.bin", {"name": "world.bin", "folder": "saves"}).done
var id = sent.body.file.id   # Keep it in Player Data

await ansekai.upload_file("user://world.bin", {"id": id}).done   # New bytes, the same id
await ansekai.download_file(id, "user://world.bin").done` },
      ],
    },
  ],
  questions: [
    { question: "Does Godot have cloud saves built in?", answer: "No. Godot writes to `user://` on the device. Everything beyond that comes from a store such as Steam or from a backend." },
    { question: "How often should I save?", answer: "At moments that matter: a checkpoint, a finished level, a purchase. The script sends only the newest state when several saves come at once, but it isn't made for every frame." },
    { question: "Can a player lose the save by deleting the game?", answer: "A guest can, because the session is a file on the device. Ask for an email or Google after the first good moment. With that account the save is there after a new install." },
    { question: "Is there a backup?", answer: "The setup for your own server makes a backup of the database every night. For a player, each key holds the newest value only, so keep an older copy in a second key if you want an undo." },
  ],
  related: ["/guides/godot-player-accounts", "/engines/godot", "/guides/godot-matchmaking", "/compare/firebase-and-supabase", "/guides/self-host-a-game-backend"],
  sources: [
    { name: "Steam: Steam Cloud and Auto-Cloud", url: "https://partner.steamgames.com/doc/features/cloud" },
    { name: "Ansekai docs: Player Data, versions and rules", url: "https://docs.ansekai.dev/player-data" },
    { name: "Ansekai docs: files", url: "https://docs.ansekai.dev/files" },
    { name: "Ansekai docs: plugins", url: "https://docs.ansekai.dev/plugins" },
    { name: "Ansekai docs: Godot SDK", url: "https://docs.ansekai.dev/godot-sdk" },
    { name: "Releases of the Godot plugin", url: "https://github.com/ansekaihq/Ansekai-Godot/releases" },
  ],
};

export default page;
