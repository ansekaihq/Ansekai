#pragma once

#include <ansekai/ansekai.h>

#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/dictionary.hpp>

// One call to the server: await its done signal, the result is a Dictionary of ok, error, status, retry_after and body
//   var result = await ansekai.guest().done
class AnsekaiRequest : public godot::RefCounted
{
    GDCLASS(AnsekaiRequest, godot::RefCounted)

public:
    int64_t get_id() const;
    void set_id(int64_t id);

    bool is_finished() const;
    godot::Dictionary get_result() const;

    // Keep the result and send done, it runs on the main thread inside the poll of the client
    void finish(const godot::Dictionary &result);

    // A call that couldn't start answers on the next frame, an await set up after the call still hears it
    void fail_later(const godot::String &error);

    static godot::Dictionary result_of(const ansekai_result *result, bool bytes);
    static godot::Dictionary failure(const godot::String &error);

protected:
    static void _bind_methods();

private:
    int64_t id_ = 0;
    bool finished_ = false;
    godot::Dictionary result_;
};
