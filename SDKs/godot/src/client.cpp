#include "client.hpp"

#include "wire.hpp"

#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/core/class_db.hpp>

#include <string>

/**
 * Usings
 */
using godot::Dictionary;
using godot::Ref;
using godot::String;
using godot::Variant;

namespace
{
    std::string text(const String &value)
    {
        return value.utf8().get_data();
    }

    // A path of Godot, like user://save.bin, as one of the disk
    std::string disk(const String &path)
    {
        return text(path.begins_with("res://") || path.begins_with("user://") ? godot::ProjectSettings::get_singleton()->globalize_path(path) : path);
    }

    Dictionary account(const String &email, const String &password)
    {
        Dictionary body;

        body["email"] = email;
        body["password"] = password;
        return body;
    }
} // namespace

AnsekaiClient::~AnsekaiClient()
{
    close();
}

void AnsekaiClient::_ready()
{
    set_process(true);
}

void AnsekaiClient::_process(double)
{
    if (client_)
    {
        ansekai_poll(client_);
    }
}

void AnsekaiClient::_exit_tree()
{
    close();
}

// Rooms and subscriptions stop answering, calls that still wait are dropped without their signals
void AnsekaiClient::close()
{
    for (const auto &room : rooms_)
    {
        room->detach();
    }

    for (const auto &[handle, subscription] : subscriptions_)
    {
        subscription->detach();
    }

    if (client_)
    {
        ansekai_destroy(client_);
        client_ = nullptr;
    }

    for (Pending *pending : pending_)
    {
        delete pending;
    }

    pending_.clear();
    rooms_.clear();
    subscriptions_.clear();
}

ansekai_client *AnsekaiClient::native()
{
    if (client_ || failed_)
    {
        return client_;
    }

    std::string url = text(url_);
    std::string key = text(game_key_);
    std::string storage = storage_path_.is_empty() ? std::string() : disk(storage_path_);
    std::string pem = text(ca_pem_);
    ansekai_options options;

    ansekai_options_init(&options);
    options.url = url.c_str();
    options.game_key = key.c_str();
    options.storage_path = storage.empty() ? nullptr : storage.c_str();
    options.timeout_ms = static_cast<int>(timeout_ms_);
    options.ca_pem = pem.empty() ? nullptr : pem.c_str();
    options.insecure_tls = insecure_tls_ ? 1 : 0;
    options.threads = static_cast<int>(threads_);

    client_ = ansekai_create(&options);
    failed_ = client_ == nullptr;

    if (client_)
    {
        ansekai_on_session(client_, on_session, this);
    }

    return client_;
}

Ref<AnsekaiRequest> AnsekaiClient::begin(bool bytes, const Launch &launch)
{
    Ref<AnsekaiRequest> request;

    request.instantiate();

    ansekai_client *client = native();

    if (!client)
    {
        request->fail_later(url_.is_empty() || game_key_.is_empty() ? "invalid_key" : "network_error");
        return request;
    }

    auto *pending = new Pending{this, request, bytes};
    uint64_t id = launch(client, on_done, pending);

    // The SDK never calls back for a call that didn't start
    if (id == 0)
    {
        delete pending;
        request->fail_later("invalid_request");
        return request;
    }

    pending_.insert(pending);
    request->set_id(static_cast<int64_t>(id));
    return request;
}

void AnsekaiClient::on_done(void *user, const ansekai_result *result)
{
    auto *pending = static_cast<Pending *>(user);
    Ref<AnsekaiRequest> request = pending->request;

    pending->owner->pending_.erase(pending);

    Dictionary answer = AnsekaiRequest::result_of(result, pending->bytes);

    delete pending;
    request->finish(answer);
}

void AnsekaiClient::on_session(void *user, const ansekai_session_change *change)
{
    auto *self = static_cast<AnsekaiClient *>(user);

    self->emit_signal("session_changed", change->reason, ansekai_godot::from_json(change->player), change->error ? String::utf8(change->error) : String());
}

void AnsekaiClient::on_assigned(void *user, const char *room)
{
    static_cast<AnsekaiClient *>(user)->emit_signal("assigned", ansekai_godot::from_json(room));
}

void AnsekaiClient::forget(AnsekaiSubscription *subscription)
{
    auto found = subscriptions_.find(static_cast<uint64_t>(subscription->get_handle()));

    if (found == subscriptions_.end())
    {
        return;
    }

    if (client_)
    {
        ansekai_unsubscribe(client_, found->first);
    }

    found->second->detach();
    subscriptions_.erase(found);
}

/**
 * Settings
 */
void AnsekaiClient::set_url(const String &url)
{
    url_ = url;
    failed_ = false;
}

String AnsekaiClient::get_url() const
{
    return url_;
}

void AnsekaiClient::set_game_key(const String &key)
{
    game_key_ = key;
    failed_ = false;
}

String AnsekaiClient::get_game_key() const
{
    return game_key_;
}

void AnsekaiClient::set_storage_path(const String &path)
{
    storage_path_ = path;
}

String AnsekaiClient::get_storage_path() const
{
    return storage_path_;
}

void AnsekaiClient::set_timeout_ms(int64_t timeout)
{
    timeout_ms_ = timeout;
}

int64_t AnsekaiClient::get_timeout_ms() const
{
    return timeout_ms_;
}

void AnsekaiClient::set_ca_pem(const String &pem)
{
    ca_pem_ = pem;
}

String AnsekaiClient::get_ca_pem() const
{
    return ca_pem_;
}

void AnsekaiClient::set_insecure_tls(bool insecure)
{
    insecure_tls_ = insecure;
}

bool AnsekaiClient::get_insecure_tls() const
{
    return insecure_tls_;
}

void AnsekaiClient::set_threads(int64_t threads)
{
    threads_ = threads > 0 ? threads : 3;
}

int64_t AnsekaiClient::get_threads() const
{
    return threads_;
}

String AnsekaiClient::version()
{
    return String::utf8(ansekai_version());
}

/**
 * Auth
 */
Ref<AnsekaiRequest> AnsekaiClient::register_player(const String &email, const String &password)
{
    return request("auth.register", account(email, password));
}

Ref<AnsekaiRequest> AnsekaiClient::login(const String &email, const String &password)
{
    return request("auth.login", account(email, password));
}

Ref<AnsekaiRequest> AnsekaiClient::guest()
{
    return request("auth.guest", Dictionary());
}

Ref<AnsekaiRequest> AnsekaiClient::upgrade(const String &email, const String &password)
{
    return request("auth.upgrade", account(email, password));
}

Ref<AnsekaiRequest> AnsekaiClient::logout()
{
    return request("auth.logout", Dictionary());
}

Ref<AnsekaiRequest> AnsekaiClient::me()
{
    return request("auth.me", Dictionary());
}

Variant AnsekaiClient::player()
{
    ansekai_client *client = native();

    if (!client)
    {
        return Variant();
    }

    std::string json(ansekai_player(client, nullptr, 0), '\0');

    if (json.empty())
    {
        return Variant();
    }

    ansekai_player(client, json.data(), json.size());
    return ansekai_godot::from_json(json.c_str());
}

Ref<AnsekaiRequest> AnsekaiClient::request(const String &method, const Dictionary &params)
{
    std::string name = text(method);
    std::string body = text(ansekai_godot::to_json(params));

    return begin(false, [name, body](ansekai_client *client, ansekai_callback done, void *user) { return ansekai_call(client, name.c_str(), body.c_str(), done, user); });
}

String AnsekaiClient::protocol(const String &module)
{
    ansekai_client *client = native();
    const char *name = client ? ansekai_protocol(client, text(module).c_str()) : nullptr;

    return name ? String::utf8(name) : String("http");
}

Ref<AnsekaiSubscription> AnsekaiClient::subscribe(const String &path)
{
    Ref<AnsekaiSubscription> subscription;
    ansekai_client *client = native();

    subscription.instantiate();

    if (!client)
    {
        return subscription;
    }

    uint64_t handle = ansekai_subscribe(client, text(path).c_str(), AnsekaiSubscription::on_change, subscription.ptr());

    if (handle != 0)
    {
        subscription->attach(this, handle);
        subscriptions_[handle] = subscription;
    }

    return subscription;
}

/**
 * Rooms
 */
Ref<AnsekaiRequest> AnsekaiClient::find_match(const String &template_name, const String &region)
{
    std::string name = text(template_name);
    std::string where = text(region);

    return begin(false, [name, where](ansekai_client *client, ansekai_callback done, void *user) {
        return ansekai_match(client, name.c_str(), where.empty() ? nullptr : where.c_str(), done, user);
    });
}

void AnsekaiClient::cancel_match()
{
    if (client_)
    {
        ansekai_cancel_match(client_);
    }
}

Ref<AnsekaiRoom> AnsekaiClient::join(const String &room_id, bool binary)
{
    Ref<AnsekaiRoom> room;
    ansekai_client *client = native();

    room.instantiate();

    if (!client)
    {
        room->call_deferred("emit_signal", "failed", "network_error");
        return room;
    }

    uint64_t handle = ansekai_join(client, text(room_id).c_str(), binary ? 1 : 0, AnsekaiRoom::on_event, room.ptr());

    if (handle == 0)
    {
        room->call_deferred("emit_signal", "failed", "invalid_request");
        return room;
    }

    // The client keeps every room it joined, the SDK may still call one back after it left
    room->attach(this, handle);
    rooms_.insert(room);
    return room;
}

void AnsekaiClient::listen_assigned(bool listen)
{
    if (ansekai_client *client = native())
    {
        ansekai_on_assigned(client, listen ? on_assigned : nullptr, this);
    }
}

/**
 * Files
 */
Ref<AnsekaiRequest> AnsekaiClient::upload(const godot::PackedByteArray &bytes, const Dictionary &options)
{
    std::string data(reinterpret_cast<const char *>(bytes.ptr()), static_cast<std::size_t>(bytes.size()));
    std::string settings = text(ansekai_godot::to_json(options));

    return begin(false, [data, settings](ansekai_client *client, ansekai_callback done, void *user) {
        return ansekai_upload(client, data.data(), data.size(), settings.c_str(), done, user);
    });
}

Ref<AnsekaiRequest> AnsekaiClient::upload_file(const String &path, const Dictionary &options)
{
    std::string file = disk(path);
    std::string settings = text(ansekai_godot::to_json(options));

    return begin(false, [file, settings](ansekai_client *client, ansekai_callback done, void *user) { return ansekai_upload_file(client, file.c_str(), settings.c_str(), done, user); });
}

Ref<AnsekaiRequest> AnsekaiClient::download(const String &file_id, int64_t offset, int64_t length)
{
    std::string id = text(file_id);

    return begin(true, [id, offset, length](ansekai_client *client, ansekai_callback done, void *user) {
        return ansekai_download(client, id.c_str(), static_cast<uint64_t>(offset), static_cast<uint64_t>(length), done, user);
    });
}

Ref<AnsekaiRequest> AnsekaiClient::download_file(const String &file_id, const String &path)
{
    std::string id = text(file_id);
    std::string file = disk(path);

    return begin(false, [id, file](ansekai_client *client, ansekai_callback done, void *user) { return ansekai_download_file(client, id.c_str(), file.c_str(), done, user); });
}

Dictionary AnsekaiClient::transfer_progress(const Ref<AnsekaiRequest> &request)
{
    Dictionary progress;
    uint64_t done = 0;
    uint64_t total = 0;
    bool running = client_ && request.is_valid() && ansekai_transfer_progress(client_, static_cast<uint64_t>(request->get_id()), &done, &total) != 0;

    progress["running"] = running;
    progress["done"] = static_cast<int64_t>(done);
    progress["total"] = static_cast<int64_t>(total);
    return progress;
}

void AnsekaiClient::cancel(const Ref<AnsekaiRequest> &request)
{
    if (client_ && request.is_valid() && request->get_id() != 0)
    {
        ansekai_cancel(client_, static_cast<uint64_t>(request->get_id()));
    }
}

void AnsekaiClient::_bind_methods()
{
    using godot::ClassDB;
    using godot::D_METHOD;
    using godot::PropertyInfo;

    ClassDB::bind_method(D_METHOD("set_url", "url"), &AnsekaiClient::set_url);
    ClassDB::bind_method(D_METHOD("get_url"), &AnsekaiClient::get_url);
    ClassDB::bind_method(D_METHOD("set_game_key", "key"), &AnsekaiClient::set_game_key);
    ClassDB::bind_method(D_METHOD("get_game_key"), &AnsekaiClient::get_game_key);
    ClassDB::bind_method(D_METHOD("set_storage_path", "path"), &AnsekaiClient::set_storage_path);
    ClassDB::bind_method(D_METHOD("get_storage_path"), &AnsekaiClient::get_storage_path);
    ClassDB::bind_method(D_METHOD("set_timeout_ms", "timeout"), &AnsekaiClient::set_timeout_ms);
    ClassDB::bind_method(D_METHOD("get_timeout_ms"), &AnsekaiClient::get_timeout_ms);
    ClassDB::bind_method(D_METHOD("set_ca_pem", "pem"), &AnsekaiClient::set_ca_pem);
    ClassDB::bind_method(D_METHOD("get_ca_pem"), &AnsekaiClient::get_ca_pem);
    ClassDB::bind_method(D_METHOD("set_insecure_tls", "insecure"), &AnsekaiClient::set_insecure_tls);
    ClassDB::bind_method(D_METHOD("get_insecure_tls"), &AnsekaiClient::get_insecure_tls);
    ClassDB::bind_method(D_METHOD("set_threads", "threads"), &AnsekaiClient::set_threads);
    ClassDB::bind_method(D_METHOD("get_threads"), &AnsekaiClient::get_threads);
    ClassDB::bind_static_method("AnsekaiClient", D_METHOD("version"), &AnsekaiClient::version);

    ADD_PROPERTY(PropertyInfo(Variant::STRING, "url"), "set_url", "get_url");
    ADD_PROPERTY(PropertyInfo(Variant::STRING, "game_key"), "set_game_key", "get_game_key");
    ADD_PROPERTY(PropertyInfo(Variant::STRING, "storage_path"), "set_storage_path", "get_storage_path");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "timeout_ms"), "set_timeout_ms", "get_timeout_ms");
    ADD_PROPERTY(PropertyInfo(Variant::STRING, "ca_pem", godot::PROPERTY_HINT_MULTILINE_TEXT), "set_ca_pem", "get_ca_pem");
    ADD_PROPERTY(PropertyInfo(Variant::BOOL, "insecure_tls"), "set_insecure_tls", "get_insecure_tls");
    ADD_PROPERTY(PropertyInfo(Variant::INT, "threads", godot::PROPERTY_HINT_RANGE, "1,32"), "set_threads", "get_threads");

    ClassDB::bind_method(D_METHOD("register", "email", "password"), &AnsekaiClient::register_player);
    ClassDB::bind_method(D_METHOD("login", "email", "password"), &AnsekaiClient::login);
    ClassDB::bind_method(D_METHOD("guest"), &AnsekaiClient::guest);
    ClassDB::bind_method(D_METHOD("upgrade", "email", "password"), &AnsekaiClient::upgrade);
    ClassDB::bind_method(D_METHOD("logout"), &AnsekaiClient::logout);
    ClassDB::bind_method(D_METHOD("me"), &AnsekaiClient::me);
    ClassDB::bind_method(D_METHOD("player"), &AnsekaiClient::player);
    ClassDB::bind_method(D_METHOD("request", "method", "params"), &AnsekaiClient::request, DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("protocol", "module"), &AnsekaiClient::protocol);
    ClassDB::bind_method(D_METHOD("subscribe", "path"), &AnsekaiClient::subscribe);
    ClassDB::bind_method(D_METHOD("find_match", "template", "region"), &AnsekaiClient::find_match, DEFVAL(String()));
    ClassDB::bind_method(D_METHOD("cancel_match"), &AnsekaiClient::cancel_match);
    ClassDB::bind_method(D_METHOD("join", "room_id", "binary"), &AnsekaiClient::join, DEFVAL(true));
    ClassDB::bind_method(D_METHOD("listen_assigned", "listen"), &AnsekaiClient::listen_assigned, DEFVAL(true));
    ClassDB::bind_method(D_METHOD("upload", "bytes", "options"), &AnsekaiClient::upload, DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("upload_file", "path", "options"), &AnsekaiClient::upload_file, DEFVAL(Dictionary()));
    ClassDB::bind_method(D_METHOD("download", "file_id", "offset", "length"), &AnsekaiClient::download, DEFVAL(0), DEFVAL(0));
    ClassDB::bind_method(D_METHOD("download_file", "file_id", "path"), &AnsekaiClient::download_file);
    ClassDB::bind_method(D_METHOD("transfer_progress", "request"), &AnsekaiClient::transfer_progress);
    ClassDB::bind_method(D_METHOD("cancel", "request"), &AnsekaiClient::cancel);

    ADD_SIGNAL(godot::MethodInfo("session_changed", PropertyInfo(Variant::INT, "reason"), PropertyInfo(Variant::NIL, "player"), PropertyInfo(Variant::STRING, "error")));
    ADD_SIGNAL(godot::MethodInfo("assigned", PropertyInfo(Variant::DICTIONARY, "room")));

    BIND_CONSTANT(ANSEKAI_SIGNED_IN);
    BIND_CONSTANT(ANSEKAI_SIGNED_OUT);
    BIND_CONSTANT(ANSEKAI_SESSION_ENDED);
    BIND_CONSTANT(ANSEKAI_UPGRADED);
}
