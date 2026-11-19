#pragma once

#include <ansekai/ansekai.h>

#include <godot_cpp/classes/ref_counted.hpp>

class AnsekaiClient;

// What is at a path of the Realtime Database now and every change at and under it, as signals inside the poll of the client
class AnsekaiSubscription : public godot::RefCounted
{
    GDCLASS(AnsekaiSubscription, godot::RefCounted)

public:
    void attach(AnsekaiClient *owner, uint64_t handle);
    void detach();

    static void on_change(void *user, const ansekai_change *change);

    int64_t get_handle() const;

    // Stop hearing, a change still on its way isn't delivered
    void stop();

protected:
    static void _bind_methods();

private:
    AnsekaiClient *owner_ = nullptr;
    uint64_t handle_ = 0;
};
