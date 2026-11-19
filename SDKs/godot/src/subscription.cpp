#include "subscription.hpp"

#include "client.hpp"
#include "wire.hpp"

#include <godot_cpp/core/class_db.hpp>

/**
 * Usings
 */
using godot::String;
using godot::Variant;

void AnsekaiSubscription::attach(AnsekaiClient *owner, uint64_t handle)
{
    owner_ = owner;
    handle_ = handle;
}

void AnsekaiSubscription::detach()
{
    owner_ = nullptr;
}

void AnsekaiSubscription::on_change(void *user, const ansekai_change *change)
{
    auto *subscription = static_cast<AnsekaiSubscription *>(user);

    subscription->emit_signal("changed", String::utf8(change->path), ansekai_godot::from_json(change->value), change->deleted != 0, change->revision);
}

int64_t AnsekaiSubscription::get_handle() const
{
    return static_cast<int64_t>(handle_);
}

void AnsekaiSubscription::stop()
{
    if (owner_)
    {
        owner_->forget(this);
    }
}

void AnsekaiSubscription::_bind_methods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("get_handle"), &AnsekaiSubscription::get_handle);
    godot::ClassDB::bind_method(godot::D_METHOD("stop"), &AnsekaiSubscription::stop);

    ADD_PROPERTY(godot::PropertyInfo(Variant::INT, "handle"), "", "get_handle");
    ADD_SIGNAL(godot::MethodInfo("changed", godot::PropertyInfo(Variant::STRING, "path"), godot::PropertyInfo(Variant::NIL, "value"), godot::PropertyInfo(Variant::BOOL, "deleted"),
                                 godot::PropertyInfo(Variant::INT, "revision")));
}
