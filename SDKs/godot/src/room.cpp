#include "room.hpp"

#include "client.hpp"
#include "wire.hpp"

#include <godot_cpp/core/class_db.hpp>

#include <string>

/**
 * Usings
 */
using godot::Dictionary;
using godot::String;
using godot::Variant;

void AnsekaiRoom::attach(AnsekaiClient *owner, uint64_t handle)
{
    owner_ = owner;
    handle_ = handle;
}

void AnsekaiRoom::detach()
{
    owner_ = nullptr;
}

ansekai_client *AnsekaiRoom::native() const
{
    return owner_ ? owner_->native() : nullptr;
}

void AnsekaiRoom::on_event(void *user, const ansekai_room_event *event)
{
    auto *room = static_cast<AnsekaiRoom *>(user);
    Variant data = ansekai_godot::from_json(event->data);

    switch (event->type)
    {
    case ANSEKAI_ROOM_JOINED:
    {
        Dictionary joined = data;

        room->emit_signal("joined", joined.get("info", Variant()), joined.get("players", godot::Array()));
        break;
    }
    case ANSEKAI_ROOM_MESSAGE:
        room->emit_signal("message", data);
        break;
    case ANSEKAI_ROOM_STATE:
        room->emit_signal("state_changed", data);
        break;
    case ANSEKAI_ROOM_CLOSED:
    {
        Dictionary closed = data;

        room->emit_signal("closed", closed.get("reason", String()), closed.get("result", Variant()));
        break;
    }
    case ANSEKAI_ROOM_KICKED:
        room->emit_signal("kicked");
        break;
    case ANSEKAI_ROOM_LOST:
        room->emit_signal("lost");
        break;
    case ANSEKAI_ROOM_FAILED:
        room->emit_signal("failed", event->error ? String::utf8(event->error) : String("network_error"));
        break;
    default:
        break;
    }
}

int64_t AnsekaiRoom::get_handle() const
{
    return static_cast<int64_t>(handle_);
}

godot::Ref<AnsekaiRequest> AnsekaiRoom::send(const Variant &message)
{
    if (!owner_)
    {
        godot::Ref<AnsekaiRequest> request;

        request.instantiate();
        request->fail_later("room_not_found");
        return request;
    }

    std::string text = ansekai_godot::to_json(message).utf8().get_data();
    uint64_t handle = handle_;

    return owner_->begin(false, [handle, text](ansekai_client *client, ansekai_callback done, void *user) { return ansekai_room_send(client, handle, text.c_str(), done, user); });
}

bool AnsekaiRoom::input(const Variant &message)
{
    ansekai_client *client = native();

    return client && ansekai_room_input(client, handle_, ansekai_godot::to_json(message).utf8().get_data()) != 0;
}

void AnsekaiRoom::leave()
{
    if (ansekai_client *client = native())
    {
        ansekai_room_leave(client, handle_);
    }
}

Dictionary AnsekaiRoom::state() const
{
    ansekai_client *client = native();

    if (!client)
    {
        return Dictionary();
    }

    std::string text(ansekai_room_state(client, handle_, nullptr, 0), '\0');

    if (text.empty())
    {
        return Dictionary();
    }

    ansekai_room_state(client, handle_, text.data(), text.size());
    return ansekai_godot::from_json(text.c_str());
}

double AnsekaiRoom::time() const
{
    ansekai_client *client = native();

    return client ? ansekai_room_time(client, handle_) : 0.0;
}

double AnsekaiRoom::render_time(double delay) const
{
    ansekai_client *client = native();

    return client ? ansekai_room_render_time(client, handle_, delay) : 0.0;
}

double AnsekaiRoom::ping() const
{
    ansekai_client *client = native();

    return client ? ansekai_room_ping(client, handle_) : -1.0;
}

String AnsekaiRoom::protocol() const
{
    ansekai_client *client = native();
    const char *name = client ? ansekai_room_protocol(client, handle_) : nullptr;

    return name ? String::utf8(name) : String();
}

void AnsekaiRoom::_bind_methods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("get_handle"), &AnsekaiRoom::get_handle);
    godot::ClassDB::bind_method(godot::D_METHOD("send", "message"), &AnsekaiRoom::send);
    godot::ClassDB::bind_method(godot::D_METHOD("input", "message"), &AnsekaiRoom::input);
    godot::ClassDB::bind_method(godot::D_METHOD("leave"), &AnsekaiRoom::leave);
    godot::ClassDB::bind_method(godot::D_METHOD("state"), &AnsekaiRoom::state);
    godot::ClassDB::bind_method(godot::D_METHOD("time"), &AnsekaiRoom::time);
    godot::ClassDB::bind_method(godot::D_METHOD("render_time", "delay"), &AnsekaiRoom::render_time, DEFVAL(0.0));
    godot::ClassDB::bind_method(godot::D_METHOD("ping"), &AnsekaiRoom::ping);
    godot::ClassDB::bind_method(godot::D_METHOD("protocol"), &AnsekaiRoom::protocol);

    ADD_PROPERTY(godot::PropertyInfo(Variant::INT, "handle"), "", "get_handle");
    ADD_SIGNAL(godot::MethodInfo("joined", godot::PropertyInfo(Variant::NIL, "info"), godot::PropertyInfo(Variant::ARRAY, "players")));
    ADD_SIGNAL(godot::MethodInfo("message", godot::PropertyInfo(Variant::NIL, "data")));
    ADD_SIGNAL(godot::MethodInfo("state_changed", godot::PropertyInfo(Variant::DICTIONARY, "change")));
    ADD_SIGNAL(godot::MethodInfo("closed", godot::PropertyInfo(Variant::STRING, "reason"), godot::PropertyInfo(Variant::NIL, "result")));
    ADD_SIGNAL(godot::MethodInfo("kicked"));
    ADD_SIGNAL(godot::MethodInfo("lost"));
    ADD_SIGNAL(godot::MethodInfo("failed", godot::PropertyInfo(Variant::STRING, "error")));
}
