#include "request.hpp"

#include "wire.hpp"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

#include <cstring>

/**
 * Usings
 */
using godot::Dictionary;
using godot::String;

int64_t AnsekaiRequest::get_id() const
{
    return id_;
}

void AnsekaiRequest::set_id(int64_t id)
{
    id_ = id;
}

bool AnsekaiRequest::is_finished() const
{
    return finished_;
}

Dictionary AnsekaiRequest::get_result() const
{
    return result_;
}

void AnsekaiRequest::finish(const Dictionary &result)
{
    finished_ = true;
    result_ = result;
    emit_signal("done", result);
}

void AnsekaiRequest::fail_later(const String &error)
{
    call_deferred("finish", failure(error));
}

Dictionary AnsekaiRequest::result_of(const ansekai_result *result, bool bytes)
{
    Dictionary out;

    out["ok"] = result->error == nullptr;
    out["error"] = result->error ? String::utf8(result->error) : String();
    out["status"] = result->status;
    out["retry_after"] = result->retry_after;
    out["protocol"] = result->protocol ? String::utf8(result->protocol) : String();

    // A download into memory gives its bytes as they are, everything else is JSON
    if (bytes && result->error == nullptr)
    {
        godot::PackedByteArray data;

        data.resize(static_cast<int64_t>(result->body_size));

        if (result->body_size > 0)
        {
            std::memcpy(data.ptrw(), result->body, result->body_size);
        }

        out["body"] = data;
    }
    else
    {
        out["body"] = ansekai_godot::from_json(result->body);
    }

    return out;
}

Dictionary AnsekaiRequest::failure(const String &error)
{
    Dictionary out;

    out["ok"] = false;
    out["error"] = error;
    out["status"] = 0;
    out["retry_after"] = 0;
    out["protocol"] = String();
    out["body"] = godot::Variant();
    return out;
}

void AnsekaiRequest::_bind_methods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("get_id"), &AnsekaiRequest::get_id);
    godot::ClassDB::bind_method(godot::D_METHOD("is_finished"), &AnsekaiRequest::is_finished);
    godot::ClassDB::bind_method(godot::D_METHOD("get_result"), &AnsekaiRequest::get_result);
    godot::ClassDB::bind_method(godot::D_METHOD("finish", "result"), &AnsekaiRequest::finish);

    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::INT, "id"), "", "get_id");
    ADD_SIGNAL(godot::MethodInfo("done", godot::PropertyInfo(godot::Variant::DICTIONARY, "result")));
}
