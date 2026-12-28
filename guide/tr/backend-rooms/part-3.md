# backend-rooms — bölüm 3: rooms.cpp (oda sunucusu, biletler, soketler ve sunucular arası odalar)

## Bu bölüm nedir

Bu bölüm tek bir dosyadır: `Ansekai/backend/src/rooms/rooms.cpp` (dışa açık yüzü `include/ansekai/rooms/rooms.hpp`). "Rooms" (odalar) özelliğinin kalbidir.

Önce bazı kelimeler.

- **Ansekai** oyun backend'idir (bu projenin tamamı). **Game** (oyun), bunun üzerinde çalışan tek bir müşteri oyunudur.
- **Room** (oda), bir oyunun tek bir canlı oturumudur, örneğin 8 oyunculu bir maç. Bir oda bir **template** (şablon) çalıştırır: bir Luau betiği (Luau projenin küçük betik dilidir; **Kumi** onun üstündeki görsel/Luau betik katmanıdır). Betiğin `start`, `join`, `message`, `leave`, `tick` ve `stop` adlı kancaları (hook) vardır. "Plugin" bu türden sunucu tarafı bir betiktir, "loop" ise oyuncu olmadan bir zamanlayıcıyla çalışan betiktir. Oda, oyuncusu olan, loop'a benzeyen şeydir.
- **Node** (düğüm), ağdaki tek bir sunucu sürecidir. **main**, ana veritabanını tutan düğümdür. Bir oyunun **home**'u (ev sunucusu), oyunun kayıtlarını (veritabanı satırları, kullanım, loglar) tutan sunucudur. Bir oda home'da ya da başka bir bölgedeki başka bir düğümde çalışabilir (**remote room**, uzak oda).
- **Tsunagi**, HTTP ve soket sunucularının altındaki io_uring ağ motorudur. Bu dosya onu doğrudan çağırmaz. Sunucular bu dosyayı `main.cpp` içinde bağlanan callback'ler (geri çağırımlar) üzerinden çağırır.
- **Self packet** (Self paketi) ve **Kura** (nesne deposu) bu dosyada görünmez. **World** (dünya), bir template ile birlikte yayımlanan bir seviyedir (fizik kontrolleri için kullanılan şekiller). **Sync** (`ansekai::rooms::Sync`, başka bir bölümdeki `sync.cpp` içinde), oyuncuya ait nesneleri eşit tutan ve hareketlerini dünyaya karşı kontrol eden (hile önleme) isteğe bağlı sistemdir.

Bu dosyanın yaptığı işler:

1. Bu sunucunun çalışan her odasını `Room` adlı bir sınıfta bellekte tutar.
2. Odaları bir `Host` nesnesi çalıştırır. Tek bir zamanlayıcı thread'i her odanın ne zaman sırasının geldiğine karar verir. Bir thread havuzu (thread pool) odanın adımını çalıştırır. Çok hızlı tick atan bir oda kendi thread'ini alır.
3. Odaları açar, odalara katılır, kapatır ve tanımlar. Bu fonksiyonları HTTP route'ları, Luau kodu ve düğümler arası ağ kullanır.
4. Oyuncularla WebSocket, WebTransport ve TCP/UDP "link" oturumları üzerinden JSON metin olarak ya da kompakt ikili (binary) biçimde konuşur.
5. Bir home'un başka sunucularda oda başlatmasını ve onlardan "beat"leri (kullanım, loglar, biten odalar) geri toplamasını sağlar.

Her şey bellekte yaşar. Home veritabanındaki `rooms` tablosu yalnızca kayıttır. `forget_lost`, sunucu durduğunda açık olan odaların kayıtlarını bir sonraki başlangıçta ve ilk port açılmadan önce kapatır.

## Baştan sona nasıl çalışır

Bir oda açmak:

```
HTTP route / Luau code / matching  -->  rooms::open(database, game, template, options)
    reads template + plan, checks region, limits, players
    place()  -> picks the node that will run it (this one or another)
    INSERT INTO rooms (...)                       (the record, lives in the home database)
    if node is another server:  network::call(node, "/api/network/rooms/start", spec)
         -> that server runs start_remote(spec, home)  -> host().start(room)
    else: build Room object -> host().start(room)
```

Katılmak ve oynamak:

```
client: rooms::join()  -> gives a ticket (60 s, one use)
client: opens WebSocket with ?ticket=...  -> socket_accept() takes the ticket,
        sets socket_game = "room:<room>:<player>"
   (WebTransport: the CONNECT shows the ticket to socket_accept too)
   (TCP/UDP: POST /api/rooms/link -> open_link() takes the ticket, makes a link session
        keyed by the same "room:<room>:<player>")
client sends "hello"  -> answer(): the player is "connected", a "join" event is queued
every later message   -> socket_message / session_message / link_message  -> answer()
        or (inputs, acks, pongs, moves) socket_quick() on the network thread -> inbox
```

Bir odayı çalıştırmak, sırası her geldiğinde:

```
timer thread (Host::schedule) -> pool_.submit(lane, work_in_turn(room))     (or run_own thread)
work_in_turn(room): the rooms of the game have time left on the threads? work(room), else this turn is skipped
work(room):
   first time: build world, history, LoopMachine, run "start"
   take_inbox(), drop expired/silent players, take up to 256 events
   run join/leave/message events (each is one step, one DB transaction)
   decide if the room must close (code asked, lifetime, empty, update)
       yes: run "stop", finish()  -> tell players, delete from memory,
            UPDATE rooms ... (home) or queue an "end" for the beat (remote)
   ping players every second
   run "tick"
   sync_step() -> cheats are logged/kicked;  sync_state() -> send the state delta
```

Uzak odalar (bir home bir odayı başka bir sunucuya devreder):

```
home:   open() ... network::call(.../rooms/start)        <-- spec JSON with the Luau source
remote: start_remote() compiles the source (cached by hash), fetches the world by hash,
        makes Room with remote_room = true, home = <home name>
remote: every step counts usage in beat_* counters, logs go to beat_logs
        every second: collect_beats() -> network.cpp sends them to the homes
        if the call fails: return_beat() puts the numbers back
        when the room ends: its last data goes in ends[home] and rides the next beat
```

## Dosyalar

### `Ansekai/backend/src/rooms/rooms.cpp` — oda sunucusu: bellekteki odalar, onları çalıştıran saat, biletler ve her soket giriş noktası

Dosyanın dört katmanı vardır. (1) Sabitler ve özel `Room`, `Host` ile yardımcıları içeren adsız bir namespace. (2) `ansekai::rooms` içinde yaşayan "kontrol" fonksiyonları (`open`, `join`, `close`, ...). (3) Mesaj işlemeyi içeren ikinci bir adsız namespace (`answer`, `binary_answer`, ...). (4) Soket ve link giriş noktaları ile küçük periyodik işler (`flush_logs`, `meter_memory`).

Aşağıda "mutex altında" denen her yer, başka bir kilit anılmadıkça `Room::mutex` demektir; yani odanın tek kilidi.

#### `using` satırları

`Database`, `DatabaseError`, `Transaction`, `Request`, `Response`, `error_response`, `LoopMachine`, `Outcome`, `Tick`, `TickResult`, `Channel`, `Clock` (= `std::chrono::steady_clock`) ve `json` (= `nlohmann::json`) kısayollardır. `Channel`, bağlı tek bir istemciye mesaj gönderen nesnedir (`send` metin için, `send_binary` baytlar için).

#### Sabitler (dosyanın başı)

Hepsi, sona yakın tabloda değerleriyle listelenmiştir. Kaynak sırasına göre kısa notlar: `kThreads` ve `kQueue` thread havuzunun boyutunu belirler, `kThreadsOfGame` bir oyunun ondan aynı anda aldığıdır; `kMaxRemoteRooms` ve `kMaxRemoteRoomsOfHome`, bu sunucunun başka home'lar için çalıştırdığı odaları sınırlar; `kMaxEvents`, `kLeastMessages`, `kMaxMessageBytes`, `kNotesOfPlayer`, `kInboxOfPlayer`, `kMaxNotes`, `kEventsInStep`, `kEventsTime` bir odanın, bütün olarak ve tek oyuncudan, kaç oyuncu olayı alacağını sınırlar; `kKickedFor` atılan bir oyuncunun ne kadar beklediğidir; `kMaxStrikes` bir odayı öldüren art arda çökme sayısıdır; `kMaxTickBudget`, `kEventBudget`, `kStartBudget` Luau adımlarının zaman bütçeleridir; `kQuietCheck`, tick'siz bir odanın oyuncularına ne sıklıkla baktığıdır; `kTicketLife` soket biletinin ömrüdür; `kMaxWaitingLogs`, `kMaxWaitingLogsOfGame` ve `kLogsInSecond` log satırlarını sınırlar; `kOwnThreadRate` ve `kSpin` kendi thread'i olan odalar içindir; `kPingEvery`, `kPingsKept`, `kSilentFor`, `kMaxPing`, `kPingSmoothing` ping sistemidir; `kSyncFullEvery`, sync'in ne sıklıkla tam anlık görüntü (snapshot) gönderdiğidir; `kRemoteBudget` ve `kMostBudget` uzak odaların thread'lerdeki zamanıdır, `kTellSlowEvery` logun bir oyunun zamanını aştığını ne sıklıkla söylediği, `kQuietTurn` bir odanın öne geçmeden önce ne kadar sıra almadan durabileceğidir.

#### Adsız namespace, bölüm 1

##### `sessions` (atomik pointer)
Odaların TCP ve UDP istemcilerini tutan `link::SessionTable`'a işaret eder. `watch_sessions` tarafından bir kez ayarlanır. O zamana kadar null'dır. `run_drops` ve `open_link` tarafından okunur.

##### `socket_key(room, player)`
`room:<room>:<player>` metnini üretir (header'daki `kSocketPrefix` öneki). Bu metin, bir oyuncunun soketinin "game id"sidir. Ağ katmanı, bir soketin bir oyunun modüllerine değil bir odaya ait olduğunu anlamak için `starts_with("room:")` kontrolü yapar. `room_kick`, `drop_sessions`, `socket_accept`, `open_link` içinde kullanılır.

##### `drops_mutex`, `drops`, `drop_sessions(room, players)`, `run_drops()`
Bir WebSocket, `socket_closed` öyle dediğinde kendiliğinden kapanır, ama bir TCP ya da UDP oturumu bilerek kaldırılmalıdır. `drop_sessions` hemen kaldırmaz: her oyuncunun anahtarını bir saniye sonrası bir zamanla kuyruğa koyar. Nedeni (koddaki yorumda): son push (örneğin `room.closed` ya da `room.kicked`) hâlâ link sunucusunda bekliyor olabilir ve oturuma ihtiyaç duyar. `run_drops` (`flush_logs` içinden çağrılır, yani yaklaşık her ticker turunda) vakti gelen tüm anahtarları `drops_mutex` altında listeden çıkarır ve kilidin dışında `table->remove_game(key)` çağırır. `sessions` null ise hiçbir şey kaldırılmaz. `drop_sessions` çağıranlar: `room_kick`, `Host::finish`, `Host::work` (sessiz oyuncular).

##### `wall_seconds()`
Sistem saatinden, 1970'ten beri geçen saniyeyi double olarak verir. Oda bu saati oyuncularına söyler, böylece ağdaki her sunucu aynı zamanı söyler. Ping'ler, geçmiş (history), sync ve hareketin varış zamanı için kullanılır.

##### `event_bytes(name, data)`
Tek bir ikili olay üretir: `replica::kEvent` baytı, sonra ad, sonra JSON. İkili modda hello diyen bir oyuncunun `room.message`, `room.closed`, `room.kicked`, `sync.spawned` gibi olaylar için aldığı şey budur.

##### `struct Event`
Odanın kodunun duyması gereken tek bir şey: `phase` ("join", "leave", "message" ya da "cheat"), `player`, `message` (bir JSON metni). `Room::events` içinde bekler.

##### `struct Note`
Bir ağ thread'inde gelen bir girdi, bir ack ya da bir pong. Alanlar: `type` ("message", "ack", "pong", "move"), `player`, `message` (bir girdinin JSON'u), `seq` (bir ack'in), `time` (bir pong'un; istemcinin yankıladığı ping zamanı), `came` (pong'un sunucuya ulaştığı an, böylece inbox'ta beklemek ping sayılmaz), `move` (senkronlanan bir nesnenin `rooms::Move`'u). Odanın sonraki adımına kadar `Room::inbox` içinde bekler.

##### `class Room` (final, `plugins::RoomLink` uygular)
Çalışan tek bir oda. Hem odanın verisidir hem de Luau kodunun konuştuğu nesnedir (`RoomLink`, Luau VM'inin kullandığı arayüzdür: `room.send`, `room.broadcast`, `room.kick`, ...). `Host` içinde, zamanlayıcı kuyruğunda ve işlerde `shared_ptr` ile tutulur.

Public veriler (kaynak sırasıyla). Düz ayarlar: `id`, `game_id`, `template_name`, `region`, `bytecode` (paylaşılan derlenmiş Luau), `data` (kodun `ansekai.room.data` olarak okuduğu JSON metni, varsayılan "null"), `rate` (saniyedeki tick sayısı), `max_players` (varsayılan 16), `empty_close` (isteğe bağlı; boş bir odanın kapanacağı saniye), `connection` (oyuncuların onunla nasıl konuştuğu), `closes_at` (ömrün sonu), `budget_ms` (oyununun bütün odalarının paylaşılan thread'lerde bir saniyede sahip olduğu zaman), `access` (oyununun `GameAccess`'i).

Uzak oda verileri: `remote_room`, `home` ve atomik sayaçlar `beat_ticks`, `beat_errors`, `beat_micros`, `beat_cpu_micros`, `beat_byte_seconds`, `beat_late`, `beat_sent`, `beat_received`. Bunlar home için kullanımı toplar; home bunları `collect_beats` içinde `exchange(0)` ile okuyup sıfırlar. `sent_bytes` ve `received_bytes`, buradaki her oda için aynı sayımdır ve bu sunucunun grafikleri için `take_bytes` tarafından alınır. `beat_logs` ve `beat_cheats` mutex altındaki satır listeleridir. `waited_calls` ve `waited_micros`, home'u beklemek zorunda kalan çağrıları sayar.

Yalnızca iş verileri (yalnızca `busy` bayrağını tutan iş dokunur): `world_shapes` (paylaşılan kurulu dünya), `world` (bir `RoomWorld`; bilerek `machine`'den önce bildirilmiştir, böylece ona referans veren machine önce yok edilir), `machine` (Luau'yu çalıştıran `LoopMachine`), `started`, `strikes`, `late_worlds` (dünyanın süresi biten, üst üste adımları), `ticks`, `last_tick`, `log_window`, `log_lines`, `history`, `pinged_at`, `replica`, `cheat_logged`, `last_turn` (paylaşılan bir thread'de en son ne zaman sıra aldığı).

Bayraklar: `busy` (şu an bu odayı bir iş çalıştırıyor), `finished` (oda bitti), `quiet` (kodun tick'i yok; iş tarafından ayarlanır, zamanlayıcı tarafından okunur), `memory` ve `metered_at` (bellek faturalama için).

Kilitler: `mutex` (oda kilidi) ve `inbox_mutex` (yalnızca `inbox`, `inbox_of`, `greeted` ve `out` için ikinci bir kilit). Bunların kendi kilidi vardır; böylece ağ thread'leri odanın bir adımının arkasında hiç beklemez. `inbox_of` her oyuncudan ne beklediğini sayar (`Waits`: not ve bayt), `out` soketleri kapanan atılmış oyuncuları tutar.

Mutex altındaki durum: `allowed` (boş olması, oyunun her oyuncusunun katılabileceği anlamına gelir), `connected` (oyuncu id'sinden `weak_ptr<Channel>`'a; weak olması kapanan bir soketin kendiliğinden geçersiz olması içindir), `kicked` (oyuncudan ne zamana), `events` ve içinde bekleyenlerin sayıları (`messages`, `message_bytes`, `messages_of`, `cheats_waiting`), `empty_since`, `closing`, `close_reason`, `close_result` (JSON metni, varsayılan "null"), `pings`, `lowest_pings`, `heard`, `ping_times`, `seats`, `sync`, `sync_greet`, `sync_full_at`, `sync_stepped_at`, `kick_suspicion`.

##### `Room::count_bytes(sent, received)`
`sent_bytes` ve `received_bytes` değerlerine ekler; uzak odada ayrıca `beat_sent` ve `beat_received` değerlerine de ekler. `deliver` ve mesaj işleyicileri tarafından çağrılır.

##### `Room::deliver(channel, binary, data)`
Bir oyuncuya tek bir mesaj gönderir (`send_binary` ya da `send`) ve gönderilen baytları sayar. Bu dosyadaki her gönderim bunun üzerinden geçer. Kanalın hâlâ açık olup olmadığını kontrol etmez; bunu kanal nesnesi kendisi halleder (belirsiz: kapalı bir kanalda `Channel::send`'in ne yaptığı realtime modülündedir).

##### `Room::greet(player, in)`
`inbox_mutex` altında, oyuncuyu `greeted` içine ekler ya da çıkarır. Yalnızca `greeted` içindeki oyuncular hızlı yolu (`socket_quick`) kullanabilir. Bir oyuncu hello dediğinde (`in = true`), ayrıldığında, atıldığında ya da süresi dolduğunda (`in = false`) çağrılır.

##### `struct Seat` ve `seats`
Bir oyuncunun odayla nasıl konuştuğu: `binary` (hello'yu ikili modda dedi), `acked` (onayladığı en yeni değişiklik numarası), `viewer` (`replica::Viewer`; o oyuncunun odanın durumundan şimdiden sahip olduğu kısım; datagram oturumlarında `viewer.reliable` false'tur, yani bir durum yalnızca ack'lendiğinde "alınmış" sayılır).

##### `room_id()`, `room_data()`
Arayüz metotları: `id` ve `data` döndürür.

##### `room_players()`
Mutex'i kilitler, `connected` içindeki oyuncuların id'lerini döndürür. Luau, `finish`, `counts`, `open_rooms`, `describe`, `collect_beats` tarafından kullanılır.

##### `room_send(player, text)`
Bir oyuncuya `text` (zaten JSON) ile `room.message` gönderir. Kanalı kilit altında arar, kilidin dışında gönderir. Metin biçiminde `{"event":"room.message","data":<text>}` üretir; ikili biçimde `text`'i JSON olarak ayrıştırır ve `event_bytes` kullanır. Oyuncu bağlı değilse false, kanal hâlâ canlıysa true döndürür. Uç durum: ikili durumda metin JSON değilse `json::parse(text)` fırlatabilir (belirsiz: Luau tarafının geçerli JSON vermesi beklenir; istisna adımı bir çökme olarak bitirir).

##### `room_broadcast(text)`
Aynı mesajı herkese gönderir. İkili ve metin sürümünü en fazla birer kez (tembel olarak) üretir ve yeniden kullanır. `targets()` kullanır.

##### `room_kick(player)`
Oyuncuyu ve zamanı `kicked` içine yazar, `gone` çağırır ve ağ thread'leri için `out` içine yazar, sonra (kilidin dışında) `room.kicked` gönderir ve oturum düşürmeyi planlar. Oyuncu bağlı değilse false döndürür. `join`, `kKickedFor` sonra oyuncuyu yeniden içeri alır. Çağıranlar: arayüz üzerinden Luau ve şüphe çok yükseldiğinde `Host::cheat`.

##### `gone(player)`
Dışarıda olan bir oyuncunun geride bıraktığı her şey: `connected`, `seats`, `heard`, `pings`, `lowest_pings`, `sync_greet` ve senkronlanan nesneleri (`sync.forget`, tuttuğu şey sunucuya döner), `greet(false)` ve kod için bir "leave". Atma, ayrılma ve kopan bağlantı kullanır. Mutex'i çağıran tutar.

##### `tell(phase, player)`
Bir "join" ya da "leave" kuyruğa koyar. Aynısı art arda iki kez gelirse bir kez söylenir; bir leave, aralarında oyuncudan bir şey gelmediyse hâlâ bekleyen join'i geri alır: kod onu hiç duymamıştır. Böylece hızla girip çıkan bir oyuncunun bunlardan en fazla iki tanesi bekler.

##### `takes_message(player, size)`, `add_message(player, text)`, `took(event)`
Mesajların payı. Bir oda toplamda `kMaxEvents` mesaj ve `kMaxMessageBytes` tutar, bir oyuncu bunların `kMaxEvents / (oyuncular + 1)` tanesini, en az `kLeastMessages` tane alır: taşıran biri kendi mesajlarının arkasında bekler, diğerleri yine yer bulur. Join, leave ve hileler sayılmaz. `add_message` bir mesajı kuyruğa koyar ve sayar, `took` bir adımın aldığı olayı sayımdan düşer. Mutex'i çağıran tutar.

##### `room_close(result)`
Luau'dan: zaten kapanmıyorsa, `closing`'i "code" nedeni ve sonuç JSON'u ile ayarlar. Gerçek kapanma `work` içinde olur.

##### `remote()`, `room_time()`, `room_ping(player)`
`remote()` bunun uzak oda olup olmadığını söyler. `room_time()`, `wall_seconds()`'tır. `room_ping`, yumuşatılmış ping'i (saniye, gidiş ve dönüş) ya da hiçbir şey döndürür.

##### `room_history()`, `room_state()`, `room_world()`
Luau tarafı için `history`, `replica` ve `world`'e ham pointer döndürür (history, gecikme telafisi (lag compensation) tarzı geri sarma içindir, `replica` oyunculara çoğaltılan durumdur, `world` ışın/şekil atışları (cast) içindir). Template'in dünyası yoksa `room_world()` null'dır.

##### `room_object_holder(key)`, `room_object_reclaim(index)`, `room_synced(owner)`, `room_spectate(player, on)`
`Sync`'e geçiş fonksiyonlarıdır (`holder`, `reclaim`, `listing`, `spectate`); her biri mutex altındadır. `room_object_reclaim` dünya yoksa hiçbir şey yapmaz, `room_spectate` bağlı olmayan bir oyuncu için false döndürür.

##### `targets()`
Mutex altında, açık kanalları ve her oyuncunun istediği biçimi (ikili ya da değil) döndürür. Ölü (süresi dolmuş) weak pointer'lar atlanır.

##### `sync_state()`
İş tarafından adımlarından sonra çağrılır. Replica'yı boşaltır (flush), sonra canlı kanalı olan her seat için: oyuncunun `acked` değişikliğini replica'ya onaylar, replica'dan oyuncunun viewer'ından bu yana olan deltayı ister ve bir paket varsa onu kuyruğa koyar. Gönderimler kilit bırakıldıktan sonra yapılır.

##### `ping_players()`
Yaklaşık her `kPingEvery` sürede çağrılır. Güncel zamanı `ping_times` içine kaydeder (son `kPingsKept` tanesini tutar). Bağlı her oyuncuya oda saatini ve o oyuncunun güncel ping'ini (`rtt`) gönderir: ikili olarak iki f64 ile `kPing` (henüz ping yoksa NaN), metin olarak `{"event":"room.ping","time":..,"rtt":..}`. İstemci aynı `time` değerini taşıyan bir pong ile yanıt vermelidir.

##### `take_inbox()`
(Kaynakta üstündeki pong'lar hakkındaki yorum artık geçerli olmayan bir kalıntıdır; yok sayın.) Çağıran mutex'i tutmalıdır. Inbox'ı `inbox_mutex` altında dışarı takas eder, `inbox_of`'u temizler ve her not için: oyuncu bağlı değilse ya da atılmışsa atlar; "message", `takes_message` izin verirse `events` içine gider; "ack", `seats[player].acked` değerini yükseltir (maksimum, 32 bite kırpılarak); "pong", `take_pong` çağırır; "move", `sync.move` çağırır.

##### `sync_step()`
Tick'ten sonra çalışır. Mutex altında: sync boştaysa ve kimse bir karşılama (greeting) beklemiyorsa hemen döner. Aksi halde son sync adımından bu yana geçen `seconds`'ı hesaplar (0..0.25'e kırpılır), `sync.step(world, now, seconds, pings, lowest_pings)` çalıştırır, dünyasının süresi üst üste `kMaxStrikes` adımda biten odayı bitirir ("error: the world of the room takes too long to move"), bu turun "tam" tur olup olmadığına karar verir (`kSyncFullEvery` geçti mi) ve her ikili oyuncu için `sync.view(...)` ister ve kuyruğa koyar: `sync.spawned` ve `sync.despawned` olayları, o oyuncunun gördüğü nesneler için `sync.authority` olayları ve durum paketleri. Sahipler ayrıca `sync.correction` olayları alır. Sync yalnızca ikili modda çalışır; metin oyuncuları hiçbir şey almaz. Sonra `sync.sent()` çağırır, `sync_greet`'i temizler ve her hile raporu için bir "cheat" olayı iter (en fazla `kMaxEvents` tanesi bekler); böylece odanın Luau kodu bunu duyar (ve bir hilenin neye mal olacağına karar verir). Raporları döndürür. Gönderimler kilitten sonra yapılır.

##### `take_pong(player, time, came)`
Çağıran mutex'i tutar. Bir pong yalnızca `time`, son `ping_times` değerlerinden biriyse ve `0 <= came - time <= kMaxPing` ise kabul edilir. Sonra oyuncuyu `heard` olarak işaretler, `lowest_pings`'i (min) ve `pings`'i günceller (ilk örnek olduğu gibi, sonra `kPingSmoothing` çarpanıyla üstel ortalama).

##### `call_home(module, name, arguments, later)`
Uzak odalar için: oyuncu verisi / veritabanı modüllerine yapılan bir Luau çağrısı `remote_data::call` (bölüm 2) üzerinden home'a gider. Çağrı beklemek zorunda kaldıysa (`waited_micros > 0`), `waited_calls/waited_micros` içine sayılır; `tell_waits` bunu sonra bir log satırına çevirir. Değeri ve `later` belirtecini (token) döndürür.

##### `channels()`
Açık kanalları döndürür (biçimsiz). (belirsiz: bu dosyada çağıran bulunamadı; kullanılmıyor olabilir.)

#### Adsız namespace, bölüm 1 (devam)

##### `struct Ticket`
`room`, `player`, `expires`. Bir soket açmak için tek kullanımlık geçiş.

##### `clock_milliseconds()`
Steady clock'un milisaniyesi.

##### `meter_room(room)`
Bellek faturalama. `metered_at`'i şimdiye takas eder (atomik `exchange`, böylece düzenli bir sayım ile bir odanın son sayımı aynı anı hiç iki kez saymaz) ve `memory * elapsed_ms / 1000` bayt-saniye ekler: uzak odada `beat_byte_seconds` içine, aksi halde `usage::meter().add_loop_memory(game, ...)` içine. `collect_beats`, `meter_memory`, `finish` tarafından çağrılır.

##### `tell_waits(room)`
`waited_calls` ve `waited_micros`'u alıp sıfırlar; çağrı varsa, oyunun home sunucusunu kaç çağrının beklediğini ve ne kadar süre beklediğini söyleyen bir log satırı ekler (`kMaxWaitingLogsOfGame`'den az satır bekliyorsa). Metin ayrıca hangi çağrıların beklediğini açıklar (bir anahtarın ilk okunuşu, artırmalar (increment), sürümler, onlyIfAbsent, depolama, odalar). `collect_beats` tarafından ve uzak odalar için `finish` tarafından çağrılır.

##### `ends_mutex`, `ends`
Home adından, burada biten uzak odaların JSON "end kayıtları" listesine bir harita. `collect_beats` bunu boşaltır; `return_beat` yeniden doldurur.

##### `class Host`
Zamanlayıcı (scheduler). `host()` üzerinden tek bir global örnek. Üyeler: `pool_` (`kThreads` thread'li, kuyruk boyutu `kQueue`, şerit (lane) başına sınırı `kQueue/4`, grup başına sınırı `kQueue/2`, bir şeride `kThreadsOfGame` thread veren bir `core::ThreadPool`), `held_` (bir `core::Allowance`: bir oyunun odalarının thread'leri tuttuğu zaman), `slow_told_` (logun, bir oyunun odalarının fazlasını aldığını en son ne zaman söylediği, `log_mutex_` altında), `timer_` (`schedule` çalıştıran bir `jthread`), `queue_` (vade zamanından odaya bir multimap), `rooms_` (id'den odaya), ağ thread'leri odaları sürekli aradığı ve zamanlayıcının arkasında beklememesi gerektiği için paylaşımlı bir mutex olan `rooms_mutex_` altında; `tickets_`, `ticket_of_` (oda ve oyuncudan biletine) ve `given_` (bitiş zamanına göre biletler) `tickets_mutex_` altında; log listeleri, her oyunun içlerinde ne kadarı olduğu (`logs_of_`, `cheats_of_`) ve mutex'leri, `own_` (kendi thread'i olan odalar), `max_own_` (= max(2, donanım thread'leri)).

- `Host()` havuzu kurar ve zamanlayıcı thread'ini başlatır.
- `start(room)`: sunucu durmaya başladıysa (`stopping_`) false; diğerlerine haber verildikten sonra açılan bir oda `stop`'u olmadan biterdi. Yoksa odayı `rooms_` içine kaydeder, sonra `mutex_` altında: biten `Own` kayıtlarını siler (bu, thread'lerini join eder); `room->rate >= kOwnThreadRate` ise ve `max_own_`'dan az kendi thread'i varsa, `run_own` çalıştıran bir kendi thread'i başlatır; aksi halde odayı şimdi vadesi gelmiş olarak kuyruğa koyar ve zamanlayıcıyı uyandırır. `open` ve `start_remote` tarafından çağrılır.
- `stop()`: bundan sonra `start` her odayı reddeder; var olanları döndürür. `stop_all` tarafından çağrılır.
- `find(id)`: oda ya da null. Her yerde kullanılır.
- `of_game(game_id)`: bir oyunun odaları (bu dosyada çağıran bulunamadı; başka yerde kullanılıp kullanılmadığı belirsiz, özel namespace içindeki bir sınıf olduğundan muhtemelen kullanılmıyor).
- `remote(home*)`: bitmemiş uzak odaları sayar; tek bir home'un ya da (null ise) hepsinin. Sınırlar için `start_remote` tarafından kullanılır.
- `all()`: her oda pointer'ının bir kopyası. `collect_beats`, `take_bytes`, `running`, `stop_all`, `meter_memory` tarafından kullanılır.
- `give_ticket(room, player)`: 24 baytlık rastgele bir belirteç üretir (`auth::random_token(24)`), `given_`'in başındaki süresi dolmuş biletleri siler (süpürücü thread yok: eskiler yenisi üretilirken gider), `kTicketLife` süreyle geçerli bir bilet saklar, belirteci döndürür. Bir oyuncunun bir oda için tek bileti vardır, yenisi öncekinin yerini alır.
- `take_ticket(ticket)`: bileti bulur, yoksa ya da süresi dolmuşsa hiçbir şey döndürmez, değilse siler (tek kullanım) ve döndürür. Tek kullanım garantisi budur. Biletler sunucu başınadır ve bellektedir: yeniden başlatma onları kaybeder. Özel `forget_ticket(ticket)` bir bileti `tickets_` ve `ticket_of_` içinden çıkarır.
- `cheat(room, report)`: iş tarafından her sync raporu için çağrılır. Template'in `kick_suspicion` değeri varsa ve raporun şüphesi ona ulaşıyorsa ve `room_kick` işe yarıyorsa, "kicked ..." loglar, `kicked = true` olan bir hile raporu saklar ve döner. Aksi halde panel için oyuncu başına saniyede en fazla bir hile raporu saklar ve onun için bir log satırı yazar. Satır odanın `kLogsInSecond`'ına sayılır (`log_lines`), rapor sayılmaz; tick'i olmayan bir oda bir saniyelik pencereyi burada açar.
- `tell_unknown(room)`: bir oyuncunun ürettiği ya da üretmek istediği ve şablonun hakkında bir şey söylemediği her prefab için loga bir satır (`Sync::take_unknown`), odanın ömründe bir kez. Satır, oyuncuların onu yapamadığını ya da yalnızca hızının denetlendiğini söyler.
- `keep_cheat(room, report, kicked)`: mesajı bir JSON metni olan bir `logs::Line` üretir (room, player, object, kind, by, 2 ondalığa yuvarlanmış suspicion, kicked). Uzak oda onu `beat_cheats` içine koyar (oda mutex'i altında, `kMaxWaitingLogsOfGame`'e kadar); yerel oda onu `cheats_` içine koyar (`log_mutex_` altında, `log` ile aynı sınırlarla).
- `take_cheats()`, `take_logs()`: listeleri dışarı takas eder. `flush_logs` tarafından kullanılır.
- `log(room, failed, message)`: uzak oda: `beat_logs` içine; yerel: `logs_` içine. Bir oda `beat_logs` içinde `kMaxWaitingLogsOfGame` (1000) ötesindeki satırları atar, bir oyun `logs_` içinde o kadar, bütün oyunlar birlikte `kMaxWaitingLogs` (10000) satır tutar: bir oyun diğerlerinin satırlarını dışarı itemez.
- `counts()`: odaları kilit altında kopyalar, sonra oyun başına oda ve oyuncuları sayar. `counts_here` tarafından kullanılır.
- özel `struct Own { room, thread }`: bir oda ve ona ayrılmış `jthread`.
- özel `ends_now(room)`: odanın biteceği bir şey var mı: kapatıldı, ömrü doldu ya da sunucu yeni bir sürüm alıyor ve son tarih geçti ya da odada kimse yok.
- özel `tells_slow(game)`: bir oyunun bütün odaları için birlikte `kTellSlowEvery` içinde bir kez true; daha önce söylediği oyunları unutur.
- `run_own`, `schedule`, `work_in_turn`, `work`, `step`, `finish` için özel bildirimler; aşağıda tanımlanır.

##### `host()`
Fonksiyon-yerel static `Host`. İlk kullanımda kurulur (zamanlayıcı thread'i o zaman başlar).

##### `period_of(room)`
İki çalıştırma arasındaki süre: `1 / rate` saniye; `quiet` bir oda (tick'siz) için en fazla `kQuietCheck` (250 ms), böylece tick'siz bir oda yine de oyuncularını sık sık duyar.

##### `Host::schedule(stop)`
Zamanlayıcı thread'i. `mutex_` altında döner: kuyruk boşsa bekler; ilk vade zamanına kadar bekler (ve daha erken biri eklenirse uyanır); vakti gelince odayı çıkarır. Biten odalar atılır. Aksi halde `work_in_turn(room, lane)`'i havuza gönderir, ama yalnızca `busy` zaten ayarlı değilse (oda çalışmıyorsa); "lane" (şerit), yerel odalar için oyun id'si, uzak odalar için grubu home olan `home <home> <oyun>`'dur (bir şerit aynı anda `kThreadsOfGame` thread alır, şeritler sırayla ilerler ve tek bir home çok oyunla kuyruğu dolduramaz). Havuz reddederse (kuyruk dolu) `busy` sıfırlanır ve o tick atlanır. Sonra odayı `due + period` vadesiyle yeniden kuyruğa koyar; bu zaten geçmişteyse (sunucu geride), `now + period` ile. Geç kalan tick'ler atılır, asla tekrar oynatılmaz.

##### `Host::run_own(room, stop)`
Kendi thread'i olan bir odanın döngüsü: vade zamanından `kSpin` (300 mikrosaniye) öncesine kadar uyur, sonra kalan süre için `yield()` ile dönerek bekler (yalnızca uyku bir milisaniyeye kadar geç uyanır), busy değilse `work` çalıştırır (zamanı `held_` içinde sayılmaz, thread kendisinindir), `next`'i periyot kadar ilerletir ve geç kalınca yetişmeye çalışmaz. Durdurulunca ya da `finished` olunca biter.

##### `Host::step(room, tick)`
Bir Luau adımı, bir veritabanı transaction'ıdır. `Tick.before_data` callback'i thread'in DB bağlantısını alır; `plugins::step_limits(phase)` ile `Transaction`'ı (bir ifade, bir satırı beklemesi dahil en çok bir saniye, bir kez gelen "leave" ve "stop" içinde dört saniye sürer) ve bir `HeldChanges`'i (realtime değişiklikleri tutulur) yalnızca kod veriye ilk kez dokunduğunda açar. `machine->step`'ten sonra, sonuç `Done` idiyse ve bir transaction varsa commit eder ve tutulan değişiklikleri bırakır; bir `DatabaseError` sonucu `Crashed` yapar ("the database refused the changes"), veritabanı yavaş ya da uzaktaysa `waited_for_data` ile. Veriye hiç dokunmayan bir adım veritabanının uzakta olduğunu fark etmez. Sonra:

- `crashed` = sonuç ne Done ne de Failed. `late` = zaman aşımına uğrayan ya da bütçesinden uzun süren bir "tick" fazı.
- Kullanımı sayar: uzak oda kendi `beat_*` sayaçlarına; yerel oda `usage::meter().add_tick(...)`. "tick" fazları için ayrıca `metrics::tick` (uzak odalar için boş bir oyun id'siyle, böylece yalnızca bu sunucunun grafiği onu sayar).
- `room->memory` değerini yeniler (machine + history + replica + world).
- Log hız sınırı: bir saniyelik pencere; oda başına saniyede en fazla `kLogsInSecond` (20) satır. Kod logları, bir "fail: <code>" satırı ve hata satırının hepsi bu sınıra sayılır.
- Çökmediyse: `strikes = 0`. Veritabanı ya da oyunun home'u yavaş ya da uzakta olduğu için, ya da veriyi başka bir çalıştırma tuttuğu için kaybolan bir adım (`waited_for_data`): loglanır, strike sayılmaz, oda devam eder. Çöktüyse: `OutOfMemory` odayı hemen kapatır; diğerleri art arda `kMaxStrikes` kez olunca kapatır. Kapatma `closing`'i ve "error: <text>" nedenini ayarlar; gerçek son sonraki `work` içindedir.

##### `Host::finish(room, reason, result)`
Bir odayı bitirir. Her oyuncuya doğru biçimde `room.closed` (neden ve sonuç) gönderir, oturum düşürmelerini planlar, son bellek sayımını yapar, machine'i yok eder (`machine.reset()`), `finished` ayarlar, odayı `rooms_` içinden siler, "closed: <reason>" loglar. Uzak oda için: id, neden, sonuç, kalan loglar ve hile raporları ve kullanım sayaçlarıyla bir "end" JSON'u üretir, onu `ends[home]` içine ekler (home bunu sonraki beat ile duyar) ve döner. Yerel oda için: `UPDATE rooms SET open = false, closed_at = now(), close_reason, result, players = 0`; bir başarısızlık yalnızca stderr'e yazdırılır. Sonuç metni sunucunun kendi yaptığı JSON'dur; `core::parse_json` ile okunur.

##### `Host::work_in_turn(room, game)`
Havuzun işi. Oyunun odalarının paylaşılan thread'lerde hâlâ zamanı olup olmadığını `held_`'e sorar: bir saniyede `budget_ms` thread zamanı, iş ve veritabanı beklemeleri birlikte. Zaman kalmadıysa bu sıra atlanır ve tick geç gelir; oyunun logu bunu söyler (`tells_slow`). `kQuietTurn` boyunca sıra almamış bir odanın (`last_turn`) çizgisi iki katıdır, böylece yoğun olanların önüne geçer; başlayan ya da biten (`ends_now`) bir oda her zaman sırasını alır. Değilse `work` çalıştırır ve thread'in ne kadar tutulduğunu `held_`'e söyler.

##### `Host::work(room)`
Bir odanın tek adımının işi. Bir CPU ölçer kapsamı `usage::cpu::Scope(game_id)` ile ve `try/catch` içinde sarılıdır: her istisna odayı "error: <what>" olarak bitirir.

1. İlk çalışma: `world_shapes`'ten `RoomWorld`'ü kurar (ve hareketli nesnelerini sunucu nesneleri olarak sync'e ekler), `History`'yi (hızla birlikte), bytecode'dan `LoopMachine`'i kurar. Machine'in hatası varsa: loglar, odayı "error: ..." ile bitirir, döner. Aksi halde `quiet = !has("tick")` ayarlar, belleği ayarlar, ölçeri başlatır, "opened" loglar ve "start" adımını `kStartBudget` ile çalıştırır.
2. Mutex altında: `take_inbox`; `connected` üzerinde gezer: kanalı süresi dolmuş olan ya da daha önce ping'lere yanıt verip `kSilentFor` (10 s) boyunca sessiz kalan ("lost") bir oyuncu, `gone` ile çıkarılır; kayıp oyuncular `silent` içinde toplanır ve oturumları düşürülür. Kuyruktan en fazla `kEventsInStep` (256) olay alır. Birisi bağlıysa `empty_since`'i sıfırlar.
3. Olayları tek tek çalıştırır (yalnızca kodda o kanca varsa), her biri `kEventBudget` ile, ama adım başına `kEventsTime` (20 ms) sonra durur (ilki her zaman çalışır). Sığmayan olaylar sırayla kuyruğun önüne ve sayılarına geri döner. Bu, bir taşkının havuz thread'ini tutmasını engeller.
4. Bir join ya da leave çalıştıysa ve oda yerelse, veritabanında `rooms.players`'ı günceller. Burada hata veren bir veritabanı yalnızca stderr'e bir satır yazdırır, gelen ya da giden sonraki oyuncu sayıyı yeniden yazar.
5. Kapanması gerekip gerekmediğine şu sırayla karar verir: `closing` ayarlı (neden ayarlandığı gibi), ömür doldu ("lifetime"), çok uzun süre boş ("empty"), sunucu güncelleniyor ve son tarih geçti ya da oda güncellemenin `empty_close` süresi boyunca boş kaldı ("update"). Öyleyse: kodda varsa "stop" çalıştırır (bütçe `kStartBudget`), `finish`, döner.
6. `kPingEvery` geçtiyse oyunculara ping atar.
7. `history->begin(now)` bir kare (frame) başlatır. Kodda "tick" varsa: son tick'ten bu yana geçen saniyeyi hesaplar ve onu yarım tick periyodu bütçesiyle, en fazla `kMaxTickBudget` (50 ms) olacak şekilde çalıştırır. Tick yoksa ve odanın handler'ları oyunun home'unu bekliyorsa (`LoopMachine::waiting`) oda bir "wait" adımı alır, böylece cevapları gelince devam ederler.
8. `sync_step()` ve her rapor için `cheat()`; `tell_unknown()`; `sync_state()`.
9. `quiet`'i yeniden hesaplar: tick'i olmayan ama senkronlanan nesneleri olan bir oda sık sık adım atar (quiet değil), aksi halde quiet.
10. Sonunda `busy = false` (`finish`'ten sonra da).
Hepsi oyunun ve hesabının adına çalışır (`core::crashes::Running`): yalnızca kod değil, odanın dünyası ve senkron nesneleri de. Kodu bu sunucuda dinlenen bir oyunun odası, dünyası kurulmadan, başlangıcında biter ve nedenini log'da söyler.

#### Adsız namespace, bölüm 1 (son)

##### `compiled(database, template_id, version)`
Bir template'in bir sürümünün derlenmiş Luau bytecode'unu döndürür (başarısızlıkta null); `plugins::compiled` üzerinden, `room <template> <sürüm>` anahtarıyla. `room_template_versions.source` yalnızca sunucunun önbelleğinde yoksa okunur. Anahtar sürümü içerir, bu yüzden yeniden yayımlama eski kodu asla sunmaz. Null şu anlama gelir: böyle bir sürüm yok ya da derlenmiyor.

##### `socket_target(socket_game)`
`room:<room>:<player>` metnini (room, player) olarak böler; önek ya da ikinci iki nokta eksikse hiçbir şey döndürmez.

##### `server_in(database, region)`
Bir bölgede şimdi oda açan düğüm adı: `region` bu sunucunun bölgesiyse ve güncelleniyor değilse bu sunucu; aksi halde `network::pick(database, region)` (bölgenin sağlıklı bir üyesi).

##### `place(database, regions, region)`
Odanın nerede çalışacağını seçer: (node, region) ya da bir hata kodu döndürür. İstenen bölgeyi dener. Orada sunucu yoksa, bölgenin yalnızca "updating" (güncelleniyor) olup olmadığına bakar (sağlıklı sunucuları var ama hiçbiri açık değil); değilse `region_unavailable` hatası (oyuncular eskisi gibi bekler). Güncelleniyorsa, oyunun seçtiği diğer bölgeleri dener (seçmediği bir bölgeyi asla); hiçbiri işe yaramazsa `region_updating`.

#### `ansekai::rooms` içindeki public fonksiyonlar (kontrol)

##### `regions_of(database, game_id)`
Bir oyunun oda açtığı bölgeleri döndürür: oyunun seçtiği liste (`games.room_regions`), sahibinin planının izin verdiği kadarına (`plan.max_room_regions`) kısaltılmış; hesabın bu oyun için "extra regions" hakkı varsa (o zaman hepsi). Düşürülmüş bir plan ilk bölgeleri tutar. Liste boşsa bu sunucunun bölgesi. Oyun yoksa boş döndürür. Çağıranlar: `open`, matching, route'lar. Not: `*find_plan(...)` kontrol edilmeden dereference edilir (bilinmeyen bir plan adına sahip bir kullanıcı çökmeye yol açar; bunun olup olamayacağı belirsiz).

##### `extra_regions(database, game_id)`
Sahibin `rules_of(...).extra_regions` değeri bu oyunu içeriyorsa true (her bölgede oda açan ve bakiyeden ödeyen bir Solo oyun). Oda sınırı için `open` ve route'lar tarafından kullanılır.

##### `struct Placed`, `class Place`, `take_place(database, game_id, max_rooms)` (özel)
`take_place`, oyunun yeri varsa yeni bir odanın id'sini, yoksa boş metin verir. Bir oyunun bütün odalarını home'u açar, bu yüzden onları bu süreç sayar: veritabanındaki bir kilit, odayı açan plugin çalıştığı sürece tutulurdu. Oyuna göre seçilen 64 mutex'ten biri, bir oyunun aynı anda tek bir open'ının saymasını sağlar. `rooms` içindeki açık satırlara, verilmiş ve satırını bu bağlantının henüz görmediği yerleri ekler (`Placed`: id ve ne zamana kadar, en çok `kPlaceHeld`), çünkü bir plugin satırını ancak çalışmasının sonunda commit eder. Sonra PostgreSQL'in ürettiği yeni id'yi hatırlar. Bir `Place` giderken yeri geri verir: opening ile birlikte, böylece geri alınan bir çalıştırma yerlerini hemen boşaltır. Çağıran: `open`.

##### `struct Opening`, `struct Batch`, `t_batch`, `opening_here(room_id, game_id)` (private)
Bir `Opening` yoldaki bir odadır: id'leri ve template adı, `Place`'i, bir `OnItsWay` (o yaşarken id'si `starting` içindedir: odanın kaydından öncesinden, başlatması bitene, oda yeniden kapatılana ya da onu açan çalıştırma geri alınana kadar), sonra ya burada başlayacak `Room` ya da `node` ile alacağı `spec` ve cevabı için `patience`. `closed`, onu açan kodun yeniden kapattığını söyler. Bir `Batch`, transaction'ı henüz kaydedilmemiş tek bir kod çalıştırmasının opening'lerini ve o çalıştırmanın ne zaman bittiğini (`give_up`) tutar. `t_batch` bu thread'inkidir, zayıf bir işaretçi: batch'i `HeldChanges` kuyruğundaki fonksiyonlar tutar, böylece geri alınan bir çalıştırma odalarını da götürür. `opening_here` bunlardan birini bulur; `add_player` ve `close` önce ona sorar.

##### `close_record(database, id, reason, result)` (private)
Başlamayan bir odanın kaydını kapatır. Sunucusu bu arada ondan söz etmiş bir oda (oluşturulmasından sonraki bir beat) yine de çalışıyordur, yalnızca başlatmanın cevabı kaybolmuştur: kaydı kalır ve fonksiyon false verir.

##### `start_opening(opening)`, `start_saved(opening, possible)` (private)
`start_opening` odayı burada başlatır (`host().start`, sunucu duruyorsa `region_updating`) ya da spec'i `/api/network/rooms/start` adresine gönderir; diğer sunucunun hata metnini ya da `region_unavailable` döndürür. Cevap gelip gelmediğini `homes::asked` ve `network::set_quiet`'e söyler, sessiz bir sunucuya sormaz. Ulaşan ve bir dakikası içinde cevap almayan world'lü bir başlatma yalnızca kendi oyunu için söylenir. `start_saved` bunu, kodu id'sini çoktan almış bir oda için yapar: başlamayan odanın kaydı hemen kapanır ve oyunun loglarına bir satır yazılır. Oda orada yine de başladıysa sonraki beat'i kapatıldığını duyar.

##### `starters()`, `start_batch(batch)`, `wait_for_batch(batch)`, `wait_for_start(room_id, until)` (private)
`start_batch` commit'ten sonra çalışır. Kodun yeniden kapattığı oda başlamaz, bu sunucununki hemen başlar, diğerlerinin her biri `starters()`'a gider: `kStarters` (24) thread'lik, bir sunucu için aynı anda 6 (`kStartersOfNode`) ve bunlardan tek bir oyun için 3 (`kStartersOfGame`) kullanan bir havuz. World'lü başlatmalar kendi havuzlarına gider (`kWorldStarters` 12, bir sunucu için 3, bir oyun için 1): bir dakika sürebilirler. `wait_for_batch` commit'in diğer her işinden sonra çalışır: bir odanın id'sini çalıştırmadan duyan, odayı çalışır bulur. Batch'in bütün odalarını birlikte bekler, en çok `kStartWait` (2 sn) ve çalıştırmanın süresinden uzun olmamak üzere. Boşuna beklediği bir sunucu `kSlowFor` (10 sn) boyunca `slow_until` içindedir, o oyunun sonraki çalıştırmaları onu beklemez. Bunu yalnızca o sürenin çoğunda çalışmış bir başlatma söyler, çalıştırmasının başka birçok odasının arkasındaki bir oda söylemez. `wait_for_start` tek bir odayı, `wait_for_room` ise sıradayken daha uzun bekler (`kLineWait`, 6 sn). `starting`, her oda için başlatmasının ne zamandan beri çalıştığını ve bu arada birinin istediği kapatmayı tutar; `start_is_over` onu çıkarır ve bu sunucunun bir odası için bunu yerine getirir.

##### `is_on_its_way(room_id, game_id)`, `wait_for_room(room_id, in_line)`, `class Seat` (private)
Bir odayı beklemeye değer mi, `join` ve `add_player` için: bir eşleşmenin oyuncusu odanın kaydını oda çalışmadan önce görür. Yolda olmayan bir id, bu çalıştırmanın kendi açtığı bir oda (`opening_here`) ve kaydı henüz kaydedilmemiş bir oda için değmez: onu duyan bir çalıştırma, ötekinin ihtiyaç duyduğu satırları tutuyor olabilir. `wait_for_room`, başlatma çalışmaya başladıktan sonra `kStartWait` (2 sn), sıradayken ise `in_line` kadar bekler: bir join için `kLineWait` (6 sn), kod için bir başlatmadan fazlası değil. Katılan herkes `kShortWait` (200 ms) bekler, daha uzun bir bekleme bir `Seat` alır: isteklerin thread'lerinin yarısı kadar, `kSeats` (4) tane vardır, bir oyuna `kSeatsOfGame` (2). Yer yoksa `join` `busy` verir ve rota `Retry-After: 2` ile 503 cevaplar.

##### `ask_to_close(node, game_id, room_id, reason)` (private)
Bir sunucuya, bir odasının biteceğini bir havuzda hemen söyler (`kClosers` 4, bir sunucu için 2, orada bir oyun için 1). Onu kimse beklemez. Bu oyunun son kapatma ya da ekleme isteğine cevap vermeyen bir sunucuya (`Unanswered`) sorulmaz: istek kayıttadır ve bir sonraki beat onu taşır.

##### `class Unanswered` (özel)
Bir oyunun kapatma ya da ekleme isteğine cevap vermeyen sunucular ve oyunun onları ne zamana kadar rahat bıraktığı (`kLeaveAlone`, 10 sn), sunucuya ve oyuna göre. `homes::may_ask`'tan ayrıdır: bir oyunun cevap alamaması sunucuyu diğerleri için sessiz saydırmaz.

##### `open(database, game_id, template_name, options)`
Bir oda açar ve id'sini ya da bir hata kodunu (string) döndürür. Adımlar:

1. Template'i ada göre okur; sahibin planı ve bir game jam'in ona ekledikleri ([`jams::lifted`](../backend-jams/part-1.md#liftedplan-extra)), bağlantı ayarları, canlı sürümün dünya hash'i, `kick_suspicion`, `interest_radius` ve `sync_objects` ile birlikte. Hatalar: `template_not_found`, `template_not_published` (canlı sürüm yok).
2. Bölge: `options.region` ya da `regions_of`'un ilki; aralarında değilse: `region_not_allowed`.
3. Açık oda sınırı: `plan.max_rooms`, ekstra bölgeleri olan bir oyun için bölge sayısıyla çarpılır. Oyun için `rooms` içindeki `open` satırlarını sayar. Hata `too_many_rooms`. Yeri olmayan bir oda için yavaş bir şey başlamasın diye burada, bir kez de 9. adımda sorulur.
4. Ömür: `options.lifetime_seconds` ya da template'inki; 10..`kMaxLifetimeSeconds` (24 saat) olmalı, aksi halde `invalid_lifetime`.
5. `options.players` içindeki kimlikler önce `db::id`'den geçer, oda oyuncularını bunlarla tanır. Her biri oyunun `players` tablosunda bulunmalı: aksi halde `player_not_found`.
6. `place(...)`; hatalar olduğu gibi geçer. Başka yerdeki bir sunucu son başlatmaya cevap vermediyse (`network::is_quiet`) hemen `region_unavailable` döner.
7. Bu sunucu çalıştırıyorsa: `compiled` ile derler (null `template_not_published` verir); dünyayı `worlds::shared(game, hash)` ile yükler (başarısızlık `world_unavailable` verir, oyunun açık odalarının dünyaları bu sunucuda 256 MB tutuyorsa da; nedeni logdadır).
8. Hız = min(template hızı, `plan.max_room_tick_rate`).
9. `take_place(...)` yeniden sayar ve id'yi verir (yer yoksa `too_many_rooms`); böylece aynı anda gelen çok sayıda open planı aşamaz. Tek bir transaction içinde oda satırını bu id ve `closes_at = now() + lifetime` ile INSERT eder ve davet edilen oyuncuları `room_players` içine ekler; böylece bir eşleşmenin oyuncuları odalarını aynı anda bulur.
10. Oyunun plugin erişimini arar (`players::find_access_by_id(..., "plugins")`); yoksa kaydı yeniden kapatır ve `template_not_found` verir.
11. Bir `Opening` doldurur. Başka bir düğümse: kaynağı okur ve bir spec JSON'u kurar (id, game, account, template, source, region, tickRate, maxPlayers, emptyClose, lifetime, data, players, `budgetMs` (`plan.room_budget_ms`), connection, `syncObjects` ve isteğe bağlı olarak world hash, kickSuspicion, interestRadius); zaman aşımı 10 s'dir (dünya varsa 60 s, çünkü diğer sunucu onu getirir ve kurar). Bytecode asla yolculuk etmez; diğer sunucu kaynağı kendisi derler. Yerelse: `Room`'u kurar ve doldurur (`sync.set_interest`, `sync.set_prefabs` ve planın `budget_ms` değeri dahil).
12. Odayı oyunun kodu kendi transaction'ı içinde açıyorsa (`transaction_depth` ve `realtime::holding`): oda çalıştırmanın `Batch`'ine girer ve id şimdi döner. Commit'ten sonra `start_batch` batch'in bütün odalarını başlatır (`realtime::after_commit` üzerinden), `wait_for_batch` ise başka yerdekileri kısa bir süre bekler (`realtime::after_told` üzerinden). O ana kadar kaydını yalnızca bu bağlantı görür: odanın düğümü ne dünyayı ne veriyi bulur, ilk beat'i odayı kapatır ve geri alınan bir çalıştırma arkasında bir oda bırakırdı. Oda, çalıştırmanın yazdıklarını bulur.
13. Diğer herkes için: `start_opening` hemen çalışır; başarısızlıkta kayıt "the server of the region refused it" (ya da "the server stopped") nedeniyle kapanır ve hata geri döner.

Yan etkiler: veritabanı yazmaları; belki bir ağ çağrısı. Çağıranlar: `routes.cpp` (panel ve istemci), `matching.cpp`, `vm.cpp` içindeki Luau `rooms.create`.

##### `start_remote(spec, home)`
`open`'ın öbür tarafı; odayı alan sunucuda çalışır. Önce sınırlar: bu home'un burada zaten `kMaxRemoteRoomsOfHome` odası varsa ya da tüm home'ların `kMaxRemoteRooms` odası varsa `server_full`. Sonra kaynağı `plugins::compiled` ile derler (anahtar `source <kaynağın SHA-256'sı>`), derlenmezse `template_not_published` hatası. `Room`'u kurar; her alan JSON'dan savunmacı biçimde okunur (hız 1..128'e kırpılır, oyuncular 1..1000, ömür 10..24 saat, `budgetMs` 100..`kMostBudget`, home söylemezse `kRemoteBudget`, bağlantı için varsayılanlar). `remote_room = true` ve `home` ayarlar. `kickSuspicion` yalnızca 0 ile 1 arasında (açık aralık) kabul edilir, `interestRadius` 1 ile 10000 arasında, `syncObjects` `read_prefabs`'ten geçer. Doğrular: id ve game UUID olmalı ve oda id'si burada zaten var olmamalı, aksi halde `invalid_request`. Dünya hash'i 64 onaltılık karakter olmalı (aksi halde `invalid_request`); dünya, yalnızca daha önce önbellekte değilse `network::fetch_world` ile home'dan getirilir (başarısızlık `world_unavailable` verir). Küçük bir `access` kurar (game, "plugins" modülü, bağlantı alanları), çünkü her veri çağrısı home'a gider. `emptyClose` ve izin verilen oyuncuları ekler, sonra `host().start`. Çağıran: `/api/network/rooms/start` için `network.cpp` işleyicisi. Not: id ve game id'si diğer işlerden (derleme vb.) sonra kontrol edilir; var olan oda kontrolü `start` ile atomik değildir, bu yüzden aynı id'yle iki eşzamanlı başlatma kuramsal olarak mümkündür.
Spec içindeki `account` oyunun kime ait olduğudur, yalnızca ölüm kaydı (`core::crashes`) içindir; bundan önceki bir home onu göndermez, o zaman bir ölüm yalnızca oyunu suçlar. İkisi önce okunur: burada dinlenen bir oyunun kaynağı derlenmez, home `template_not_published` duyar.

##### `shapes_for(game_id, account, hash, fetch)` (özel)
`open` ve `start_remote` için oyunun adına `worlds::shared`. Kodu bu sunucuda dinlenen bir oyunun bölümü kurulmaz, oda `world_unavailable` cevaplar.

##### `close_here(room_id, reason)`
Oda burada çalışıyorsa `close(room->game_id, room_id, reason)` çağırır. Bir home istediğinde ağ işleyicileri tarafından çağrılır.

##### `homed_by(room_id, home)`
Oda burada çalışıyorsa, uzaksa ve home'u o adsa true. Ağ işleyicileri bunu, bir odaya yalnızca home'unun oyuncu alabilmesi ya da onu kapatabilmesi için kullanır.

##### `collect_beats(busy)`
Home'u `busy` içinde olmayan, bitmemiş her uzak oda için: bellek sayımını ve `tell_waits`'i yapar ve id, oyuncu sayısı, kullanım sayaçları (`exchange(0)` ile okunup sıfırlanır), loglar ve hile raporları (oda mutex'i altında dışarı taşınır) ile bir girdi üretir. Girdiler `beats[home]["rooms"]` içine gider. Sonra aynı home'ların `ends`'ini `beats[home]["ended"]` içine taşır. Home adından beat JSON'una bir harita döndürür. Çağıran: `network.cpp` (beat gönderici).

##### `return_beat(home, beat)`
Bir beat teslim edilemediğinde: kullanım sayılarını burada hâlâ açık olan odalara geri ekler ve "ended" girdilerini `ends` içine geri koyar. Kaybolan bir beat'in logları bilerek atılır (bunlar "bir yardımdır ve gidebilir").

##### `add_player(database, game_id, room_id, player_id)`
Aynı kodun kendi transaction'ında açtığı bir oda (`opening_here`) oyuncuyu başlamadan önce alır; kod odayı yeniden kapattıysa false. Yoksa: bir oyuncuyu açık bir odanın listesine alır. Yoldaki bir başlatma beklenir (`is_on_its_way`). Oda burada çalışmıyorsa `rooms.node`'a bakar; orada açıksa o düğüme sorar (`/api/network/rooms/add`) ve başarıda oyuncuyu `room_players` içine kaydeder (upsert). Burada çalışıyorsa: yanlış oyun ya da bitmiş oda false verir; yerel oda için satır upsert edilir; sonra mutex altında oyuncu yalnızca `allowed` boş değilse `allowed` içine eklenir (herkese açık bir oda açık kalır). true/false döndürür. Çağıranlar: Luau (`vm.cpp`) ve ağ işleyicisi.

##### `close(game_id, room_id, reason, result)`
Bir odadan bitmesini ister. Aynı kodun kendi transaction'ında açtığı bir oda (`opening_here`) kaydını hemen kapatır ve hiç başlamaz. Burada değilse: bu oyunun açık ve başka bir düğümde olan bir odası için `rooms.close_request` ayarlar, o düğümün `/api/network/rooms/close` adresini çağırır (başarısız bir çağrı yok sayılır; sonraki beat isteği taşır), böyle bir satır yoksa false döndürür. Buradaysa: yanlış oyun false verir; aksi halde mutex altında `closing`'i neden ve sonuçla ayarlar (bir kez; ikinci çağrı, bir şey değiştirmeden true döndürür). Gerçek son, odanın sonraki `work`'ünde olur. Çağıranlar: route'lar, `close_here`, `stop_game`, Luau.

##### `open_rooms(game_id)`
Bir oyunun açık odalarını veritabanından listeler; burada olan odalar için canlı oyuncu sayılarıyla, diğerleri için son kaydedilen sayıyla. `Summary` öğeleri döndürür. `stop_game` ve Luau `rooms.list` tarafından kullanılır.

##### `take_bytes()`
Her odanın bayt sayaçlarını okur ve sıfırlar; toplamları ve oyun başına olanları döndürür (yalnızca yerel odalar; uzak odalar home'larına beat ile söyler). Çağıran: `metrics.cpp`.

##### `counts_here()`
`host().counts()`: bu sunucudaki oyuna göre oda ve oyuncular (uzak odalar dahil, oyun id'sine göre). Çağıran: `metrics.cpp`.

##### `stop_game(game_id)`
Bir oyunun her açık odasını "the game is stopped" nedeniyle kapatır. Çağıran: `loops::stop_game`.

##### `forget_lost(database)`
Başlangıçta: bu düğüm durduğunda açık olan odaların kayıtlarını kapalı olarak işaretler (neden "the server stopped"). İlk port açılmadan önce çalışır, böylece şimdi açılan bir oda asla onlardan biri değildir. Çağıran: `main.cpp`.

##### `running()`
Burada bellekteki oda sayısı. "updating" durumu için kullanılır.

##### `stop_all(at_most)`
Kapatma (shutdown) için: `Host::stop`'u çağırır, böylece artık hiçbir oda başlamaz (`open` ve `start_remote` `region_updating` verir, eşleşme bekleyen bir oyuncu sırada kalır), var olan her odada `closing`'i "the server stopped" nedeniyle ayarlar, sonra tüm odalar gidene ya da `at_most` geçene kadar 20 ms'lik adımlarla uyur ve kaçının bittiğini yazdırır. Odalar kendi thread'lerinde biter (olağan bütçeyle "stop" çalıştırarak).

##### `join(game_id, room_id, player_id)`
Bir oyuncuya soket bileti verir. Yoldaki bir başlatma beklenir (`is_on_its_way`). Burada değilse: veritabanına bakar; oda başka bir düğümdeyse ona sorar (`/api/network/rooms/join`) ve o düğümün biletini, düğümün adresini ve WebTransport bilgisini döndürür (bu çağrı başarısız olursa diğer düğümün `error` metnini, ya da yoksa `room_unavailable` döndürür); satır bu düğümde olduğunu söylüyor ama bellekte değilse: `room_not_found`. Buradaysa: oyunu, bitmiş olmayı, closing'i (`room_not_found`), `allowed`'ı (`not_invited`) boyutu (`room_full`, zaten bağlı bir oyuncu yeniden bağlanabilir) ve son `kKickedFor` içindeki bir atmayı (`kicked`; daha eskisi unutulur, oyuncu geri gelebilir) kontrol eder. Bilet `give_ticket`'ten, WebTransport bilgisi `webtransport::info()`'dan gelir. Not: kontrol bir rezervasyon değildir; iki oyuncu aynı anda geçebilir, hello yeniden sayar.

##### `describe(game_id, room_id)`
Bir istemci için JSON metni: id, template, region, tick rate, players, max players, `closesIn` saniye, `url` (bu sunucu için boş, aksi halde düğümün adresi), `connection` ayarları (template satırı gittiğinde varsayılanlarla). Oda açık değilse boş.

##### `socket_accept(request, socket_game)`
Bir WebSocket'in yükseltmesi (upgrade) için çağrılır (ve CONNECT için WebTransport sunucusu tarafından). `ticket` sorgu değerini alır; geçersizse 401 `invalid_ticket`; oda yoksa ya da bittiyse 404. Başarıda `socket_game`'i `room:<room>:<player>` yapar ve `status = 0` döndürür ("kabul et" anlamında). Bilet harcanır.

#### Adsız namespace, bölüm 2 (mesaj işleme)

##### `text_field(body, name)`
Bir alanın string değeri, ya da eksikse ya da string değilse boş string (yorum, `json::value`'nun başka bir türde fırlatacağını ve bunun sunucuyu bitireceğini söyler).

##### `guarded(socket_game, size, run)`
Bir mesaj işleyicisini `try/catch` içinde çalıştıran şablon; böylece fırlatan bir mesaj yalnızca kendi yanıtını kaybeder. Sonrasında odadaki baytları sayar (gelen `size` ve yanıt boyutu). Yanıtı döndürür.

##### `read_move(reader, move)`
Bir hareketin ikili gövdesini okur: varint object, epoch, seq; f64 time; sonra 10 f32 (konum 3, rotasyon 4, hız 3). Kısa veri, 32 biti aşan id'ler, sonlu olmayan sayılar ya da büyüklüğü 100000'i aşan herhangi bir bileşen için false döndürür. (Üstünde "bir oyuncunun odasına söylediği" hakkında başıboş bir yorum vardır; o `answer`'a aittir.)

##### `take_move(socket_game, move)`
Bir hareket için yavaş yol (havuz üzerinden geldiğinde): odayı bulur, mutex altında oyuncunun bağlı ve atılmamış olduğunu kontrol eder, `came` damgasını vurur ve `sync.move`'a verir.

##### `answer(socket_game, channel, type, data, binary, datagrams)`
Bir oyuncunun söylediği şeyin ana işleyicisi. `{status, body}` JSON'u döndürür. Adımlar: oda bulunamadı ya da bitti: 404 `room_not_found`. Mutex altında: atılmış: 403 `kicked`. Sonra `type`'a göre:

- `hello`: bilet verildikten sonra oda dolduysa 409 `room_full` (zaten bağlı bir oyuncu yeniden bağlanabilir). Değilse kanalı `connected` içine koyar, `greet` çağırır, seat'i sıfırlar (biçim, `acked = 0`, taze viewer, `viewer.reliable = !datagrams`), eski pong zamanını unutur, yalnızca bu yeni bir oyuncuysa (yeniden bağlanma değilse) `tell` ile bir "join" kuyruğa koyar, oyuncuyu `sync_greet` içinde işaretler ki her nesneyi alsın ve oda id'si ile bağlı oyuncuların listesiyle 200 döndürür.
- Hello'dan önce, başka her şey 409 `say_hello_first` verir.
- `ack`: `acked`'i `data.seq`'ten yükseltir (işaretsiz). 200.
- `pong`: `take_pong(player, data.time, now)`. 200.
- `message`: data var olmalı, `data::storable` olmalı ve `data::kMaxValueSize`'dan büyük olmamalı; aksi halde 400 `invalid_message`. `takes_message` hayır derse: 429 `room_busy`. Aksi halde `add_message` ve 202.
- `leave`: `gone(player)`; 200. Oyuncu artık odada başka bir bağlantıyla duruyorsa geç kalmış bir ayrılma hiçbir şeyi değiştirmez. (`kicked`'e eklemez.)
- `sync.spawn`: yalnızca ikili seat'ler için (400 `sync_needs_binary`); `sync.spawn(player, data, now)` çağırır; nesne id'sini ya da sync'ten gelen hata metnini döndürür.
- `sync.list`: bu oyuncuya görünen her nesne (`sync.everything(player)`), bir snapshot içinde bilinmeyen bir nesne gören istemci için (bir UDP olayı kaybolabilir, bir çağrı yeniden denenir).
- `sync.despawn`: tamsayı bir `object` >= 0 gerekir (32 bite kırpılır); `sync.despawn` kabul ettiyse 200, aksi halde 404 `object_not_found`.
- başka her şey: 404 `unknown_type`.

##### `binary_answer(socket_game, channel, message, datagrams)`
Bir ikili paketi çözer. İlk bayt türdür. `kCall`: varint id, tür metni, JSON data; `answer` çalıştırır ve `kReply` yazar (id, varint status, body JSON). Diğerleri yanıt almaz: `kInput`, `answer(..., "message")` çalıştırır; `kMove`, `read_move` + `take_move` çalıştırır; `kAck` ve `kPong`, üretilmiş veriyle `answer` çalıştırır. Hatalı ya da kısa paketler boş string döndürür.

#### Public soket fonksiyonları

##### `socket_message(socket_game, channel, message, binary)`
WebSocket mesajları için havuz yolu. İkili, `binary_answer`'a gider. Metin: JSON'u ayrıştırır; `id` (herhangi), `type` (string), `data`; `{"id": id, "reply": {status, body}}` ile yanıtlar. Nesne olmayan bir gövde "" türünü, dolayısıyla 404 `unknown_type` verir. `guarded` içinde sarılıdır. Çağıran: `main.cpp` (soket oyunu `room:` ile başladığında).

##### `socket_accept_quick(request, socket_game)`
Yükseltmenin ağ thread'i sürümü: `ticket` sorgu değeri yoksa hiçbir şey (böylece normal yol çalışır); aksi halde `socket_accept` ile aynı. `main.cpp` içinde bilet boşken genel oyuncu kabulü kullanılır, yani bu hız içindir.

##### `socket_quick(socket_game, message, binary)`
Girdiler, ack'ler, pong'lar ve hareketler için ağ thread'i hızlı yolu (thread havuzu yok). Dönüş değerleri: hiçbir şey (`nullopt`) "bunun havuza ihtiyacı var" demektir (bir hello, bir call, bir leave, başka herhangi bir tür, karşılanmamış ya da atılmış bir oyuncu, hatalı bir paket); boş bir string "işlendi, yanıt yok" demektir; bir metin "bu yanıtı gönder" demektir. Bir `Note` üretir: ikili türü okur (input, move, ack, pong; hareketler ve pong'lar için `came` damgalar); metin yalnızca message, ack, pong türlerini kabul eder ve bir metin mesajının `data`'sı olmalıdır. Bir message için JSON'un geçerli, `storable` ve `kMaxValueSize` içinde olduğunu kontrol eder (değilse 400 `invalid_message`). Sonra odayı bulur (404 `room_not_found`) ve `inbox_mutex` altında: oyuncu `greeted` içinde değilse reddeder (havuza geri), bu oyuncunun `kNotesOfPlayer` notu ya da `kInboxOfPlayer` baytı bekliyorsa ya da inbox'ta `kMaxNotes` varsa 429 `room_busy` ile reddeder, aksi halde notu iter ve `inbox_of` içinde sayar. Alınan baytları sayar. Id'li bir metin notu hemen yanıt alır (message için 202, diğerleri için 200). Oda notu sonraki adımında alır.

##### `socket_refusal(message, binary)`
Sunucunun bir mesajı kuyruğa koyacak yeri olmadığında, id'li bir çağrıya `busy` (durum 503) ile yanıt verir (ikili: bir `kCall` paketi 503'lü bir `kReply` alır; metin: `id`'si olan herhangi bir nesne). Geri kalan her şey boş string alır.

##### `session_message(socket_game, channel, message)`
WebTransport yolu: her zaman ikili, `datagrams = true` ile (yani `viewer.reliable = false`). `guarded` içinde sarılıdır. Çağıran: `webtransport/server.cpp` içindeki `run_call`, kendi thread havuzunda; `socket_quick`'in aldıkları önce ona, loop thread'inde gider.

##### `link_message(socket_game, channel, message)`
TCP/UDP yolu. 0x80 ya da daha büyük bir ilk bayt ikili biçim demektir; aksi halde bir modül çağrısı biçiminde JSON: `{"method": <type>, "params": {"data": ...}}` (method, türdür) ve yanıt `{status, body}` JSON'udur. `guarded` içinde sarılıdır.

##### `link_turn(message)`
Bir link mesajının sırada nasıl duracağı (`link::Turn`), ilk baytına göre: bir hareket, ack ve pong her şeyi geçer, bir girdi önünde duran, gelmiş çağrıları izler, başka her şey sıralıdır. JSON'da metnin başına yakın bir `ack` ya da `pong` izler, bir girdi ise çağrı gibi görünür ve onun gibi bekler; yanlış bir tahmin yalnızca mesajın ne kadar beklediğini değiştirir.

##### `link_quick(socket_game, message)`
Bir link'in hareketi, ack'i ya da pong'u için `socket_quick`, diğerleri için hiçbir şey. Bir girdinin okunması daha uzun sürer ve çağrılarla aynı sırada kalır, bu yüzden havuzdan geçer. Link sunucusunun tek thread'inde çalışır; bu yüzden `socket_quick`'in fırlattığını yakalar, loglar ve boş bir metinle cevaplar.

##### `link_refusal(message)`
TCP üzerinde yer bulamayan bir link mesajı için meşgul (503): ikili biçimde `socket_refusal`, JSON'da `{status, body}`. Modüller de onu kullanır.

##### `game_of_socket(socket_game)`
`room:<oda>:<oyuncu>` içinden odayı alır (`socket_target`) ve o odanın `game_id`'sini döndürür; bir odanın soketi olmayan id olduğu gibi döner, gitmiş bir oda kendi id'sini verir. Bir odanın bütün oyuncularının çağrıları bununla odanın oyunu olarak sıraya girer. Çağıranlar: HTTP sunucusunun `Sockets::counts_for`'u (`main.cpp`) ve `webtransport/server.cpp`'nin oda oturumları.

##### `socket_closed(socket_game)`
Soketin kapanması gerekiyorsa true: oda gitti ya da bitti, ya da oyuncu atıldı ve geri dönmedi (`out`, `inbox_mutex` altında: ağ thread'leri bunu her soket için sorar ve bir adımı beklemez). (Hatalı biçimli bir `socket_game` için de true döndürür.) Çağıran: `main.cpp` ve bunu yoklayan (poll) WebTransport sunucusu.

##### `meter_memory()`
Her oda için `meter_room` yapar. `main.cpp` içindeki ticker tarafından çağrılır.

##### `flush_logs(database)`
`run_drops` çalıştırır, sonra bekleyen oda loglarını `logs::write(database, "room", lines)` ile ve bekleyen hile raporlarını `logs::write(database, "cheat", ...)` ile yazar. Ticker tarafından çağrılır (ve kapatmada bir kez `main.cpp` içinde).

##### `open_link(config, request)`
`POST /api/rooms/link`: bir TCP ya da UDP istemcisi için bilet. `config.insecure_link` değilse TLS gerekir (403 `tls_required`; bilet kullanılmadan önce kontrol edilir, böylece istemci yeniden deneyebilir). JSON gövdesinden `ticket` okur, onu alır (geçersizse ya da oturum tablosu yoksa 401 `invalid_ticket`), oda yoksa 404, modu websocket ya da webtransport olan oda için 409 `room_wants_websocket`. Sonra odanın `access`'ini odanın bağlantı ayarlarıyla kopyalar ve `socket_key` ile `players::link_session(...)` çağırır; bu da anahtar değişimini yapar ve oturumu oluşturur.

##### `watch_sessions(table)`
Oturum tablosu pointer'ını saklar. Route'lar eklendiğinde çağrılır (`routes.cpp`).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kThreads` | 8 | Odalar için havuz thread'leri (kendi thread'leri, API'den ayrı) |
| `kThreadsOfGame` | 4 | Bunlardan bir oyunun aynı anda aldığı en çok |
| `kQueue` | 4096 | Havuz kuyruk boyutu; bir oyun dörtte birini, bir home'un oyunları yarısını kullanabilir |
| `kMaxRemoteRooms` | 10000 | Bu sunucunun diğer home'lar için çalıştırdığı odalar, hepsi birlikte |
| `kMaxRemoteRoomsOfHome` | 5000 | Aynısı, tek bir home için |
| `kMaxEvents` / `kMaxMessageBytes` | 1024 / 8 MiB | Bir odada bekleyen mesajlar; bunun üstünde atılır / `room_busy` ile reddedilir |
| `kLeastMessages` | 16 | Bir oyuncunun en az mesajı, yoksa `kMaxEvents`'ten payı |
| `kNotesOfPlayer` / `kInboxOfPlayer` | 512 / 512 KiB | Bir oyuncunun hızlı yolun inbox'ındaki notları, girdilerinin baytı; bunun üstünde `room_busy` |
| `kMaxNotes` | 65536 | Bütün oyuncuların oradaki notları |
| `kKickedFor` | 3 s | Atılan bir oyuncunun yeniden katılabilmesinden önce |
| `kEventsInStep` | 256 | Bir tick'ten önce alınan olaylar |
| `kEventsTime` | 20 ms | Olay çalıştırma, adım başına bu süreden sonra durur |
| `kMaxStrikes` | 5 | Oda bitmeden önce art arda çökme ya da dünyasının geç kalan adımı |
| `kMaxTickBudget` | 50000 us | Tick bütçesinin üst sınırı (bütçe = yarım tick periyodu, en fazla bu) |
| `kEventBudget` | 20000 us | Bir join / leave / message adımının bütçesi |
| `kStartBudget` | 100000 us | start ve stop adımlarının bütçesi |
| `kQuietCheck` | 250 ms | Tick'siz bir odanın en uzun beklemesi |
| `kTicketLife` | 60 s | Bir soket biletinin ömrü (tek kullanım) |
| `kMaxWaitingLogs` / `kMaxWaitingLogsOfGame` | 10000 / 1000 | Liste başına bekleyen log satırları (ve hile satırları), bütün oyunların ve birinin |
| `kLogsInSecond` | 20 | Oda başına saniyede log satırı |
| `kOwnThreadRate` | 128 | Bu hızda ya da daha yüksek hızdaki bir oda kendi thread'ini alabilir |
| `max_own_` | max(2, donanım thread'leri) | En çok kendi thread'i |
| `kSpin` | 300 us | Kendi thread'i beklemesinin sonunda dönerek bekleme (spin-wait) |
| `kPingEvery` | 1 s | Oda ping'leri bu sıklıkla gönderir |
| `kSyncFullEvery` | 1 s | Senkronlanan her nesnenin tam snapshot'ı |
| `kPingsKept` | 4 | Pong'larla eşleştirmek için hatırlanan gönderilmiş ping'ler |
| `kSilentFor` | 10 s | Ping'lere yanıt verip sonra bu kadar süre sessiz kalan oyuncu yerini kaybeder |
| `kMaxPing` | 5.0 s | Bundan geç gelen bir pong yok sayılır |
| `kPingSmoothing` | 0.2 | Yeni bir ping örneğinin ağırlığı |
| `room_budget_ms` (plan) | 500 / 2000 / 4000 ms | Bir oyunun odalarının bir sunucuda, bir saniyede paylaşılan thread'lerdeki zamanı |
| `kRemoteBudget` | 2000 ms | Home'u söylemeyen bir uzak oda için aynısı |
| `kMostBudget` | 4000 ms | Bir home'un isteyebileceği en çok, bir oyunun bütün thread'leri |
| `kQuietTurn` | 1 sn | Bu kadar sıra almayan bir odanın çizgisi iki katıdır |
| `kTellSlowEvery` | 1 dk | Logun bir oyunun zamanını aştığını ne sıklıkla söylediği |
| drop delay | 1 s | Bir TCP/UDP oturumu, oda oyuncusuna veda ettikten bir saniye sonra kaldırılır |
| `kTickRates` (header) | 1,2,4,8,16,32,64,128 | İzin verilen tick hızları (plan maksimumu düşürür) |
| `kMaxPlayers` (header) | 1000 | Bir odanın en çok oyuncusu |
| `kPlaceHeld` | 90 s | Yeni bir oda, satırı onu açanın commit'ini beklerken yerini bu kadar tutar; başka sunucudaki bir odanın başlaması bir dakika sürebilir |
| `kStarters` / `kStartersOfNode` / `kStartersOfGame` | 24 / 6 / 3 | Kodun başka sunucularda açtığı odaların aynı anda başlatılanları, bunlardan bir sunucudakiler ve bunlardan bir oyununkiler |
| `kWorldStarters` / `kWorldStartersOfNode` | 12 / 3 | World'lü odalar için aynısı, bir sunucuda her oyun için bir |
| `kStartWait` | 2 sn | Başka yerde oda açan bir çalıştırma hepsini birlikte bu kadar bekler, başlamakta olan bir odaya katılan da |
| `kSlowFor` | 10 sn | Boşuna bekleyen bir çalıştırmadan sonra o oyunun çalıştırmaları o sunucuyu beklemez |
| `kMaxLifetimeSeconds` (header) | 86400 | En uzun oda ömrü; en kısası 10 s |
| `kDefaultLifetimeSeconds` (header) | 3600 | Spec'te yoksa bir uzak odanın varsayılan ömrü |
| `kSocketPrefix` (header) | `room:` | Bir odanın soket oyununun öneki |
| move number limit | 1e5 | Bir hareket bileşeninin en büyük mutlak değeri |
| 429 / 503 / 409 / 403 | | `room_busy` / `busy` / `say_hello_first` ya da `room_wants_websocket` / `kicked` ya da `tls_required` |

## Isıran şeyler

- **Kilitler.** `Room::mutex` durumun çoğunu korur. `inbox_mutex` yalnızca `inbox`, `inbox_of`, `greeted` ve `out`'u korur. Host'un `rooms_mutex_`, `tickets_mutex_` ve `mutex_`'i asla birlikte ya da bir odanın kilidiyle tutulmaz. Bir kanala gönderim, oda kilidi bırakıldıktan sonra yapılır (önce topla, sonra gönder); böyle kalmalı. `take_inbox` ve `take_pong`, çağıranın `mutex`'i tutmasını gerektirir (kontrol yok). `greet`, çağıran `mutex`'i tutuyor olabilirken `inbox_mutex` alır: kilitleri her zaman bu sırayla alın (mutex sonra inbox_mutex), asla tersini değil.
- **`busy` aynı anda tek iş demektir.** `work`, "yalnızca iş" üyelerine (`machine`, `world`, `history`, `replica`) yalnızca bir thread'in dokunduğunu varsayar. Onlara başka thread'lerden dokunmayın. `quiet` yalnızca zamanlayıcı onu okuduğu için atomiktir.
- **`Room` içindeki üye sırası.** `world`, `machine`'den önce bildirilmiştir; böylece machine (dünyayı kullanan) önce yok edilir.
- **Geç kalan tick'ler atılır.** `schedule` ya da `run_own` içinde yetişme yoktur. Yavaş bir oda tick kaybeder; birlikte `budget_ms`'yi aştıklarında oyununun diğer odaları da kaybeder.
- **Bir adım bir transaction'dır.** Luau'nun veri değişiklikleri yalnızca adımdan sonraki commit'te görünür olur (ve realtime değişiklikleri yalnızca o zaman çıkar).
- **Atılan oyuncular.** `join` oyuncuya yeni bir bilet verene kadar, en erken atmadan `kKickedFor` sonra, `answer` 403 `kicked` döndürür. `kicked` (mutex altında) ve `out` (`inbox_mutex` altında) aynı şeyi farklı thread'lere söyler: ikisini de değiştirin.
- **Kapanış iki adımdır.** `close`, `room_close`, bir çökme ya da `stop_all` yalnızca `closing`'i ayarlar; oda gerçekten sonraki `work`'ünde biter. Bir daha hiç çalışmayan bir oda (örneğin havuz işleri reddettiğinde) asla bitmez.
- **Biletler tek bir sunucunun belleğinde yaşar.** Uzak bir düğümde join, o düğümden bir bilet verir; bilet başka bir sunucuda işe yaramaz.
- **Uzak odalar home'a asla doğrudan veri göndermez.** Kullanım, loglar ve bitişler beat'lerle yolculuk eder. Başarısız bir gönderimden sonra `return_beat` çağrılmazsa, kullanım ve bitişler kaybolur.
- **`open` sıralaması.** `rooms` satırı, erişim aramasından ve uzak çağrıdan önce eklenir; bundan sonraki her başarısızlığın kendi temizliği gerekir (uzak başarısızlığın vardır; erişim başarısızlığının yoktur).
- **Odalar yerlerini bu süreçte alır.** `take_place` bütün oyun için sayabilir, çünkü bütün odalarını home açar. Oda açan yeni bir yol `open` üzerinden geçmelidir.
- **İkili ve metin.** Sync yalnızca hello'yu ikili modda diyen oyuncular için çalışır. İkili biçimde `room_send`, metni JSON olarak ayrıştırır.
- **JSON güvenliği.** Oyuncunun sağladığı JSON için her zaman `text_field` ya da `is_string()` kontrollerini kullanın; yanlış türde `json::value` ve `get<std::string>` fırlatır. İşleyiciler ayrıca `guarded` içinde sarılıdır.
- **Hızlı yol kuralları.** `socket_quick` ucuz kalmalıdır (ağ thread'inde çalışır) ve kilit ağırlıklı bir karar gerektiren her şey için `nullopt` döndürmelidir, böylece havuz yanıt verir (hello, atılmış oyuncular, çağrılar).
- **Başıboş yorumlar.** `take_inbox` üstündeki pong'lar hakkındaki yorum ve `read_move` üstündeki hello/message/leave hakkındaki yorum, taşınmış kodun kalıntılarıdır.

## Nasıl değiştirilir

1. **Bir oyuncunun söyleyebileceği yeni bir şey ekleme (`answer`'ın yeni bir `type`'ı).** `answer` içine bir `if (type == "...")` dalı ekleyin (`connected` kontrolünden sonra, oda mutex'i altında, `status(code, body)` döndürün). Otomatik olarak WebSocket metni, TCP/UDP metni (`method` olarak) ve ikili çağrılar (`kCall`) üzerinden kullanılabilir olur. Hızlı olması ve yanıt gerektirmemesi gerekiyorsa, ayrıca `binary_answer` ve `socket_quick` içine bir tür ekleyin (yeni bir `Note` türü ekleyin, `take_inbox` içinde işleyin). Paket türünü `replica` sabitlerine ekleyin (`plugins/replica` bölümüne bakın).
2. **Template'ten yeni bir oda ayarı ekleme (`kick_suspicion` gibi).** Sütunu `open` içindeki `SELECT`'e ve alanı `Room`'a ekleyin; `open`'ın yerel dalında ayarlayın; `spec` JSON'una ekleyin; `start_remote` içinde (tür ve aralık kontrolleriyle) okuyun. Ayrıca `routes.cpp` içindeki template route'larını (başka bir bölüm) düzenleyin ve bir migration yazın.
3. **Home'un bir uzak odadan öğrenmesi gereken yeni bir şey ekleme.** `Room`'a atomik bir sayaç (`beat_...`) ekleyin, `Host::step` içinde (ya da olduğu yerde) sayın, onu `use_of`'a ekleyin; `collect_beats`, `Host::finish` (`tell_use`) ve `return_beat` (`keep_use`) oradan geçer. Sonra adını `fresh_use`'a ekleyin ve home tarafında `network.cpp` içinde okuyun.
4. **Bir sınırı değiştirme.** En üstteki `constexpr`'ı düzenleyin; `kTickRates`, `kMaxPlayers` ve ömür sınırları `rooms.hpp` içindedir. `kMaxTickBudget` ve `kEventBudget`'ı `kEventsTime` ile uyumlu tutun (20 ms'lik olaylar tick'i aç bırakmamalıdır).
5. **Bir odayı kapatmak için yeni bir neden ekleme.** `Host::work` içindeki "odanın kapanması gerekip gerekmediğine karar ver" bloğuna bir dal ekleyin (`reason`'ı ayarlayın; sonuç varsayılan olarak "null"dır). `finish` onu kayda yazar ve oyunculara `room.closed` olarak gönderir.
