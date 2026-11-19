#pragma once

#include "request.hpp"

#include <ansekai/ansekai.h>

#include <godot_cpp/classes/ref_counted.hpp>

class AnsekaiClient;

// A room this player joined, its events come as signals inside the poll of the client
//   room.state_changed.connect(func(change): ...)
//   room.input({"kind": "move", "at": position})
class AnsekaiRoom : public godot::RefCounted
{
    GDCLASS(AnsekaiRoom, godot::RefCounted)

public:
    void attach(AnsekaiClient *owner, uint64_t handle);

    // The client went away, the room answers nothing more
    void detach();

    static void on_event(void *user, const ansekai_room_event *event);

    int64_t get_handle() const;

    // A message the code of the room hears in ansekai.on("message"), done says when the room took it
    godot::Ref<AnsekaiRequest> send(const godot::Variant &message);

    // The same without waiting, for the inputs of every frame, false when the room is gone
    bool input(const godot::Variant &message);

    void leave();

    // Everything the code wrote with ansekai.room.state
    godot::Dictionary state() const;

    // The clock of the room, the moment others are drawn at, the round trip in seconds
    double time() const;
    double render_time(double delay) const;
    double ping() const;

    // websocket, webtransport, tcp or udp, empty for a room that is gone
    godot::String protocol() const;

protected:
    static void _bind_methods();

private:
    ansekai_client *native() const;

    AnsekaiClient *owner_ = nullptr;
    uint64_t handle_ = 0;
};
