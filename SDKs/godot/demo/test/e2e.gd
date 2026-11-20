extends SceneTree

# The plugin against a real server, the end to end tests of the backend run it:
#   godot --headless --path SDKs/godot/demo --script res://test/e2e.gd -- <url> <game key> <template>
# It prints "ok" and quits with 0, or prints the step that failed and quits with 1

var ansekai: AnsekaiClient


func fail(step: String, detail = "") -> void:
	print("FAILED %s: %s" % [step, detail])
	quit(1)


func _initialize() -> void:
	var args := OS.get_cmdline_user_args()

	ansekai = AnsekaiClient.new()
	ansekai.url = args[0]
	ansekai.game_key = args[1]
	ansekai.storage_path = ""
	ansekai.threads = 2
	root.add_child(ansekai)

	if AnsekaiClient.version().is_empty() or ansekai.threads != 2:
		fail("settings", [AnsekaiClient.version(), ansekai.threads])
		return
	run(args[2])


func run(template: String) -> void:
	await process_frame

	# Nobody signed in yet, me says so
	var nobody = await ansekai.me().done

	if not nobody.ok or nobody.body.player != null:
		return fail("me before guest", nobody)

	var heard := []
	ansekai.session_changed.connect(func(reason, player, error): heard.append(reason))

	var guest = await ansekai.guest().done

	if not guest.ok or ansekai.player() == null or ansekai.player().id != guest.body.player.id:
		return fail("guest", guest)

	await process_frame

	if not heard.has(AnsekaiClient.ANSEKAI_SIGNED_IN):
		return fail("session signal", heard)

	# A Vector3 goes to Player Data and comes back one, whole numbers come back as ints
	await ansekai.request("data.set", {"key": "spot", "value": {"at": Vector3(1.5, 2, -3), "count": 3}}).done
	var spot = await ansekai.request("data.get", {"key": "spot"}).done

	if not spot.ok or spot.body.entry.value.at != Vector3(1.5, 2, -3) or typeof(spot.body.entry.value.count) != TYPE_INT:
		return fail("a vector in data", spot)

	var missing = await ansekai.request("data.get", {"key": "nothing"}).done

	if missing.ok or missing.error != "key_not_found" or missing.status != 404:
		return fail("an error of the server", missing)

	# Realtime: a change of the path comes as a signal
	var changes := []
	var feed := ansekai.subscribe("godot")
	feed.changed.connect(func(path, value, deleted, revision): changes.append([path, value]))
	await ansekai.request("realtime.set", {"path": "godot/one", "value": 7}).done

	for frame in 300:
		if changes.any(func(change): return change[0] == "godot/one" and change[1] == 7):
			break
		await process_frame

	if not changes.any(func(change): return change[0] == "godot/one" and change[1] == 7):
		return fail("a realtime change", changes)

	feed.stop()

	# Files: bytes up and back, a part of them, a file of the disk
	var bytes := PackedByteArray()
	for index in 70000:
		bytes.append(index % 251)

	var up = await ansekai.upload(bytes, {"name": "godot.bin"}).done

	if not up.ok:
		return fail("upload", up)

	var down = await ansekai.download(up.body.file.id).done
	var part = await ansekai.download(up.body.file.id, 10, 5).done

	if not down.ok or down.body != bytes or part.body != bytes.slice(10, 15):
		return fail("download", [down.error, part.error])

	var saved = await ansekai.download_file(up.body.file.id, "user://godot.copy").done

	if not saved.ok or FileAccess.get_file_as_bytes("user://godot.copy") != bytes:
		return fail("download to the disk", saved)

	# A call that is stopped ends with aborted
	var stopped := ansekai.upload(bytes, {"name": "stopped.bin"})
	ansekai.cancel(stopped)
	var gone = await stopped.done

	if gone.error != "aborted":
		return fail("cancel", gone)

	# A room: matching opens it, joining gives its state, the timeline draws a value between two snapshots
	var matched = await ansekai.find_match(template).done

	if not matched.ok:
		return fail("match", matched)

	var room := ansekai.join(matched.body.id)
	var joined := [false]
	var states := []
	room.joined.connect(func(info, players): joined[0] = true)
	room.state_changed.connect(func(change): states.append(change))
	room.failed.connect(func(error): fail("join", error))

	for frame in 600:
		if joined[0] and states.size() > 0:
			break
		await process_frame

	if not joined[0] or states.is_empty():
		return fail("join and state", [joined, states])

	var line := AnsekaiTimeline.create(2)
	line.push(10.0, PackedFloat64Array([0.0, 0.0]))
	line.push(11.0, PackedFloat64Array([4.0, 2.0]))
	var middle := line.sample(10.5)

	if middle.size() != 2 or not is_equal_approx(middle[0], 2.0) or not is_equal_approx(middle[1], 1.0):
		return fail("timeline", middle)

	if absf(room.time() - room.render_time() - 0.1) > 0.01 or room.protocol().is_empty():
		return fail("room clock", [room.time(), room.render_time(), room.protocol()])

	var reply = await room.send({"kind": "hello", "at": Vector3(1, 2, 3)}).done

	if not reply.ok:
		return fail("a message to the room", reply)

	room.leave()
	print("ok")
	quit(0)
