extends Control

# Fill these from the SDK page of the panel, then run the scene
@export var url := "http://127.0.0.1:4000"
@export var game_key := ""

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

	# Player Data keeps a Vector3 as it is
	await ansekai.request("data.set", {"key": "spot", "value": Vector3(1, 2, 3)}).done
	var spot = await ansekai.request("data.get", {"key": "spot"}).done
	say("spot: %s" % [spot.body.value])

	# The Realtime Database: what is there now and every change
	var feed := ansekai.subscribe("demo")
	feed.changed.connect(func(path, value, deleted, revision): say("realtime %s = %s" % [path, value]))
	await ansekai.request("realtime.set", {"path": "demo/hello", "value": "from Godot"}).done
