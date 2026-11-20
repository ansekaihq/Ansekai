#pragma once

#include "request.hpp"
#include "room.hpp"
#include "subscription.hpp"

#include <ansekai/ansekai.h>

#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>

#include <functional>
#include <map>
#include <set>

// Ansekai for one game: a node that runs the callbacks of the SDK every frame, so signals and awaits come on the main thread
//   ansekai.url = "https://play.example.com"
//   ansekai.game_key = "key from the SDK page of the panel"
//   var result = await ansekai.guest().done
class AnsekaiClient : public godot::Node
{
    GDCLASS(AnsekaiClient, godot::Node)

public:
    ~AnsekaiClient();

    void _ready() override;
    void _process(double delta) override;
    void _exit_tree() override;

    // The client of the SDK, made with the settings on the first call
    ansekai_client *native();

    // Start a call of the SDK with a request that hears its answer
    using Launch = std::function<uint64_t(ansekai_client *client, ansekai_callback done, void *user)>;
    godot::Ref<AnsekaiRequest> begin(bool bytes, const Launch &launch);

    void forget(AnsekaiSubscription *subscription);

    // Settings, read when the first call makes the client
    void set_url(const godot::String &url);
    godot::String get_url() const;
    void set_game_key(const godot::String &key);
    godot::String get_game_key() const;
    void set_storage_path(const godot::String &path);
    godot::String get_storage_path() const;
    void set_timeout_ms(int64_t timeout);
    int64_t get_timeout_ms() const;
    void set_ca_pem(const godot::String &pem);
    godot::String get_ca_pem() const;
    void set_insecure_tls(bool insecure);
    bool get_insecure_tls() const;
    void set_threads(int64_t threads);
    int64_t get_threads() const;

    // The version of the native SDK inside the plugin, like "0.1.0"
    static godot::String version();

    // Auth, the session stays on the device
    godot::Ref<AnsekaiRequest> register_player(const godot::String &email, const godot::String &password);
    godot::Ref<AnsekaiRequest> login(const godot::String &email, const godot::String &password);
    godot::Ref<AnsekaiRequest> guest();
    godot::Ref<AnsekaiRequest> upgrade(const godot::String &email, const godot::String &password);
    godot::Ref<AnsekaiRequest> logout();
    godot::Ref<AnsekaiRequest> me();
    godot::Variant player();

    // Any method of a module, like data.set with {"key": "level", "value": 3}
    godot::Ref<AnsekaiRequest> request(const godot::String &method, const godot::Dictionary &params);

    // websocket, webtransport, tcp, udp or http
    godot::String protocol(const godot::String &module);

    godot::Ref<AnsekaiSubscription> subscribe(const godot::String &path);

    // Rooms
    godot::Ref<AnsekaiRequest> find_match(const godot::String &template_name, const godot::String &region);
    void cancel_match();
    godot::Ref<AnsekaiRoom> join(const godot::String &room_id, bool binary);
    void listen_assigned(bool listen);

    // Files, a path of the disk may be user:// or anything the game can write
    godot::Ref<AnsekaiRequest> upload(const godot::PackedByteArray &bytes, const godot::Dictionary &options);
    godot::Ref<AnsekaiRequest> upload_file(const godot::String &path, const godot::Dictionary &options);
    godot::Ref<AnsekaiRequest> download(const godot::String &file_id, int64_t offset, int64_t length);
    godot::Ref<AnsekaiRequest> download_file(const godot::String &file_id, const godot::String &path);
    godot::Dictionary transfer_progress(const godot::Ref<AnsekaiRequest> &request);

    // Stop any call, it ends with "aborted"
    void cancel(const godot::Ref<AnsekaiRequest> &request);

protected:
    static void _bind_methods();

private:
    struct Pending
    {
        AnsekaiClient *owner;
        godot::Ref<AnsekaiRequest> request;
        bool bytes;
    };

    static void on_done(void *user, const ansekai_result *result);
    static void on_session(void *user, const ansekai_session_change *change);
    static void on_assigned(void *user, const char *room);
    void close();

    ansekai_client *client_ = nullptr;
    godot::String url_;
    godot::String game_key_;
    godot::String storage_path_ = "user://ansekai.json";
    int64_t timeout_ms_ = 10000;
    godot::String ca_pem_;
    bool insecure_tls_ = false;
    int64_t threads_ = 3; // Calls that can wait on the network at once
    bool failed_ = false; // The settings couldn't make a client, every call fails until they change

    std::set<Pending *> pending_;
    std::set<godot::Ref<AnsekaiRoom>> rooms_;
    std::map<uint64_t, godot::Ref<AnsekaiSubscription>> subscriptions_;
};
