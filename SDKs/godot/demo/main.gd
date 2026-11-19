extends Control

# Fill these from the SDK page of the panel, then run the scene
@export var url := "http://127.0.0.1:4000"
@export var game_key := "191fff09b93b44169e4ede128a14f965"

@onready var ansekai: AnsekaiClient = $Ansekai
@onready var log_label: RichTextLabel = $Log


func say(line: String) -> void:
	log_label.append_text(line + "\n")
	print(line)


func _ready() -> void:
	if game_key.is_empty():
		say("Put the game key of your game in the game_key of the Main node.")
		return

	ansekai.url = url
	ansekai.game_key = game_key
	ansekai.session_changed.connect(func(reason, player, error): say("session: %s %s %s" % [reason, player, error]))

	# A guest keeps its id on this device, the session file is in user://
	var me = (await ansekai.me().done).body
	var player = me.get("player") if me is Dictionary else null

	if player == null:
		var signed = await ansekai.guest().done

		if not signed.ok:
			say("guest failed: %s, turn on Guest in Auth of the game" % signed.error)
			return

		player = signed.body.player

	say("playing as %s" % player.id)

	# Player Data keeps a Vector3 as it is, data.get answers with the entry of the key
	var saved = await ansekai.request("data.set", {"key": "spot", "value": Vector3(1, 2, 3)}).done

	if not saved.ok:
		say("data.set failed: %s" % saved.error)
		return

	var spot = await ansekai.request("data.get", {"key": "spot"}).done

	if not spot.ok:
		say("data.get failed: %s" % spot.error)
		return

	say("spot: %s, a %s" % [spot.body.entry.value, type_string(typeof(spot.body.entry.value))])

	# The Realtime Database: what is there now and every change, a path the players write is shared in the panel
	var feed := ansekai.subscribe("demo")
	feed.changed.connect(func(path, value, deleted, revision): say("realtime %s = %s" % [path, value]))

	var written = await ansekai.request("realtime.set", {"path": "demo/hello", "value": "from Godot"}).done

	if not written.ok:
		say("realtime.set failed: %s, make demo a shared path in Realtime of the game" % written.error)
