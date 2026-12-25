# backend-realtime — bölüm 1: gerçek zamanlı veritabanı (hub, store, routes)

## Bu bölüm nedir

Ansekai oyunlar için bir backend'dir. Oyun geliştiricisi panelde (yönetim web sitesi) bir oyun oluşturur, "modülleri" (özellikleri) açar ve oyun istemcisi sunucuyla bir SDK üzerinden konuşur. **Realtime** modülü küçük bir ağaç veritabanıdır: değerler (JSON) `config/version` veya `lobby/news` gibi yollarda (path) durur. İstemciler bunları okuyabilir, (kurallar izin veriyorsa) yazabilir ve bir yola **abone olabilir (subscribe)**; böylece canlı bir bağlantı (WebSocket, WebTransport veya "link") üzerinden her değişikliği anında duyar.

Bölüm üç katmandan oluşur:

1. **Hub** (`hub.hpp`, `hub.cpp`): yalnızca bellekte çalışır. Hangi canlı bağlantıların ("channel", kanal) hangi yolu dinlediğini bilir. Veritabanı işi yapmaz. Sadece dinleyicilere metin iter.
2. **Store** (`realtime.hpp`, `realtime.cpp`): PostgreSQL tarafı. `realtime_games`, `realtime_nodes`, `realtime_changes` tabloları. Okuma, yazma, silme ve "N numaralı revizyondan beri neyi kaçırdım" sorusunu yanıtlayan fonksiyonlar. Ayrıca yol doğrulama ve erişim kuralları.
3. **Routes** (`routes.hpp`, `routes.cpp`): oyun istemcileri (`/api/realtime/...`) ve panel (`/api/game/realtime...`) için HTTP rotaları, soketlerin de kullandığı ortak `client_call`, plugin'ler (sunucuda çalışan Luau betikleri) için `server_call` ve bir veritabanı transaction'ı güvenli olana kadar dinleyici mesajlarını geciktiren "held changes" (tutulan değişiklikler) aracı.

Burada kullanılan sözcükler. **Game** (oyun) = Ansekai'de bir oyun projesi. **Module** (modül) = oyun başına bir özellik anahtarı (burada "realtime"); ayar JSON'u erişim kurallarını tutar. **Path** (yol) = `a/b/c` gibi bir metin. **Node** (düğüm) = bir yolda saklanan tek değer. **Revision** (revizyon) = oyun başına, her yazma veya silmede bir artan sayaç. Bir düğümün **version**'ı (sürümü) = en son yazıldığı andaki revizyon. **Channel** (kanal) = hub içindeki tek bir canlı istemci bağlantısı. **Plugin** = bir oyunun sunucu tarafı Luau kodu. **Room** (oda) = canlı bir maç örneği (başka yerde ele alınır). **Loop** (döngü) = zamanlanmış bir iş (başka yerde). **Tsunagi** bağlantıları sunan io_uring ağ motorudur; **Kura** nesne deposudur (burada kullanılmaz).

## Baştan sona nasıl çalışır

Bir istemcinin yazması (HTTP veya soket):

```
client -> players::add_client_route / socket_message
       -> realtime::client_call(access, method, params, token, channel)
            parse_rules(access.settings)          (kim ne yapabilir)
            session_player(token)                 (oyuncu giriş yapmış mı)
            open_call  (get/list/sync/set/delete)  or  live_call (subscribe/unsubscribe/ping)
              set -> write_value -> set_node (transaction, row lock on the game)
                       -> announce(...) -> tell lambda
                              (held? queue it : run now)
                              usage meter write, rooms::watch::changed,
                              hub().publish(...) -> each channel push_(text)
```

Abone olma:

```
client sends realtime.subscribe {path}
  live_call: channel.subscribe(path)  (first!)
             revision = current_revision
             page = read_page(...)     -> client gets the current data + revision
  later a write on that path or below -> hub.publish -> push_ -> client
```

Önce abone ol, sonra oku: arada gerçekleşen bir yazma iki kez duyulur ama asla kaybolmaz. Yeniden bağlanan bir istemci kaçırdığı değişiklikleri almak için `realtime.sync {since: revision}` kullanır (veya "her şeyi yeniden oku" anlamına gelen `reset: true` döner).

Transaction'lar: tek bir veritabanı transaction'ında birden fazla şey yazan kod (rooms, loops, plugins) bir `HeldChanges` nesnesi oluşturur. Nesne thread üzerinde yaşadığı sürece "dinleyicilere haber ver" lambda'ları kuyruğa alınır. `commit()` sonrasında kod `release()` çağırır. Transaction başarısız olursa yıkıcı (destructor) kuyruğu atar ve gerçek olmamış bir şeyi kimse duymaz.

## Dosyalar

### `backend/include/ansekai/realtime/hub.hpp` — dinleyici kayıt defterinin başlığı

`Reader`, `Channel`, `Hub` ve `hub()` fonksiyonunu bildirir. Yalnızca gerekeni include eder.

#### `enum class Reader`
Bir değişikliği kimin duyduğu. `Anyone` = her kanal. `Players` = yalnızca istemcisi yakın zamanda geçerli bir token göstermiş kanallar (bkz. `Channel::is_player`). `Nobody` = kimse. Store içinde `reader_of(Access)` tarafından üretilir, `Hub::publish` tarafından tüketilir.

#### `class Channel` (`std::enable_shared_from_this<Channel>` türetir)
Tek bir canlı bağlantı. Sahibi `shared_ptr`'yi tuttuğu sürece yaşar; öldüğünde hub'dan ayrılır (yıkıcıda). Kopyalanamaz. Üyeler: `hub_` (hub'a referans), `id_`, `game_id_`, `push_` (istemciye veri gönderen callback), `paths_` (abone olunan yolların kümesi, hub'ın mutex'i ile korunur), `player_until_` (atomik milisaniye zaman damgası).

- `using Push = std::function<void(const std::string &data, bool binary)>`: gönderme callback'i. Herhangi bir thread'de çalışabilir. `binary` yalnızca ikili (binary) formatı isteyen oda istemcileri için true'dur.
- `Channel(Hub&, uint64_t id, std::string game_id, Push)`: kurucu (ayrıntılar hub.cpp'de).
- `~Channel()`, `Channel(const Channel&)=delete`, `operator=(const Channel&)=delete`.
- `bool subscribe(path)`: bir yolu ve altındaki her şeyi dinler. Kanalın zaten çok fazla yolu varsa false döner.
- `void unsubscribe(path)`, `void clear()`, `void send(text)`, `void send_binary(bytes)`, `void set_player(bool)`, `bool is_player() const`: bkz. hub.cpp.
- `friend class Hub`.

#### `class Hub`
Kayıt defteri. `channel(game_id, push)` bir kanal oluşturur, `publish(...)` teslim eder, `open()` tüm canlı bağlantıları sayar, `open_by_game()` oyun başına sayar. Özel (private) üyeler: `Listeners` (id'den `weak_ptr<Channel>`'a harita), `remove(...)` (çağıran mutex'i tutar), `mutex_` (`games_` ve `next_id_` korur), `games_` (oyun id'sinden yola, oradan dinleyicilere), `next_id_`, `open_` (atomik toplam), `count_mutex_` ve `by_game_` (oyun başına sayılar, ayrı bir kilit).

#### `Hub &hub()`
Sürecin tek hub'ını döndürür.

### `backend/include/ansekai/realtime/realtime.hpp` — store'un başlığı

Erişim modelini, veri struct'larını ve veritabanı fonksiyonlarını bildirir.

#### `enum class Access`
Oyun istemcileri için yol başına kural (panel sahibi bunu yok sayar): `Public` (oyun anahtarına sahip herkes okur), `Players` (giriş yapmış oyuncular okur), `Shared` (giriş yapmış oyuncular okur ve yazar), `Server` (istemciler görmez).

#### `struct Rules`
`default_access` (`Public` ile başlar), `paths` (yoldan `Access`'e harita) ve en yakın üst yolun kuralını döndüren `access_of(path)`.

#### `struct Node`
`path`, `value` (JSON metni), `version` (yazıldığı andaki revizyon, asla geri gitmez), `updated_at` (UTC ISO metni).

#### `struct Child`
Panel ağacının bir satırı: `name`, `paths` (kendisinde veya altında kaç düğüm olduğu), `node` (tam o yoldaki değer, varsa).

#### `struct Change`
`revision`, `path`, `value` (boş optional = silindi).

#### `struct Missed`
Bir sync'in yanıtı: `revision` (güncel), `reset` (istemcinin yeniden okuması gerekir), `changes`.

#### `enum class Write`
`set_node` sonucu: `Done`, `VersionConflict`, `TooManyPaths`, `StorageFull` (planın bulut kayıtları dolu).

#### Fonksiyon bildirimleri
`valid_path`, `known_access`, `parse_rules`, `reader_of`, `change_text`, `get_node`, `list_nodes`, `list_children`, `set_node`, `delete_node`, `current_revision`, `missed_changes`. Her biri realtime.cpp başlığı altında açıklanır.

### `backend/include/ansekai/realtime/routes.hpp` — rotaların başlığı

#### `class HeldChanges`
RAII yardımcısı. Kurucu bu thread'de tutmaya başlar; `release()` kuyruktaki dinleyicilere haber verir; yıkıcı tutmayı bırakır ve serbest bırakılmamış her şeyi atar. Kopyalanamaz. Çağıranlar: `rooms/network.cpp`, `rooms/rooms.cpp`, `loops/loops.cpp`, `plugins/routes.cpp` ve `realtime/routes.cpp` içindeki delete-tree rotası.

#### `void after_commit(std::function<void()>)`
Değişiklikler güvenli olunca bir fonksiyon çalıştırır. `rooms/watch.cpp`, `data/leases.cpp` ve kodun açtığı odalar için `rooms/rooms.cpp` tarafından kullanılır.

#### `void after_told(std::function<void()>)`
Aynısı, ama `after_commit`'in bütün işleri bittikten sonra çalışır. Bu thread'in beklediği şeyler içindir: onun yüzünden kimse bir değişikliği daha geç duymaz. Kodun başka yerde açtığı odalar için kullanılır (`rooms/rooms.cpp`).

#### `bool holding()`
Bu thread şu an değişikliklerini tutuyor mu: tutuyorsa `after_commit`'e verdiği iş sonra çalışır ya da iş geri alınırsa hiç çalışmaz.

#### `void add_routes(http::Router&)`
Tüm rotaları kaydeder. `src/main.cpp` içinden çağrılır.

#### `http::Response client_call(access, method, params, token, channel)`
Bir oyun istemcisi için tek bir realtime çağrısı çalıştırır. Düz HTTP'de `channel` null'dır. Çağıranlar: `players/routes.cpp` (kanal geçiren soket ve link mesaj yolu) ve bu dosyadaki `http_call` (kanalsız).

#### `http::Response server_call(access, method, params)`
Bir plugin için çağrı çalıştırır (`plugins/vm.cpp` içinden çağrılır). Kurallar uygulanmaz.

### `backend/src/realtime/hub.cpp` — hub'ın gerçeklemesi

Sabitler: `kMaxPaths = 32` (bir kanalın abone olabileceği yol sayısı) ve `kPlayerGrace = 60 s` (geçerli bir token'ın ne kadar süre geçerli sayılacağı). `Clock` = `steady_clock`.

#### `ticks(time_point)` (özel yardımcı)
Bir steady-clock zamanını, epoch'undan bu yana geçen milisaniyeye çevirir.

#### `Channel::Channel(...)`
Alanları saklar, `hub_.open_` değerini artırır ve `count_mutex_` altında oyun başına sayıyı artırır. Yani her kanal bir açık bağlantı olarak sayılır.

#### `Channel::~Channel()`
`clear()` çağırır (tüm yollardan ayrılır), `open_` değerini azaltır, sonra `count_mutex_` altında oyun sayısını azaltır ve sıfıra ulaşınca kaydı siler.

#### `bool Channel::subscribe(path)`
Hub mutex'i altında: zaten abone ise true döner; 32 yolda false döner; aksi halde yolu `paths_` içine ekler ve `games_[game][path]` içine bir weak pointer kaydeder. Hub yalnızca weak pointer tutar, bu yüzden ölü bir bağlantıyı asla hayatta tutmaz. `live_call` tarafından çağrılır.

#### `void Channel::unsubscribe(path)`
Yol oradaysa kaldırır ve kayıt defteri girdisini `Hub::remove` ile siler.

#### `void Channel::clear()`
Bu kanalın tüm yollarını kaldırır. Yıkıcı tarafından kullanılır.

#### `void Channel::set_player(bool signed_in)`
Giriş yapılmışsa `player_until_` değerini şimdi artı 60 s'ye, değilse 0'a ayarlar. `live_call` içinde her canlı çağrıda, token kontrolünün sonucuyla çağrılır. Böylece iptal edilmiş bir token 60 s içinde `Players` değişikliklerini duymayı bırakır.

#### `bool Channel::is_player() const`
Şimdi, `player_until_` değerinden önceyse true.

#### `Hub::channel(game_id, push)`
Mutex altında sıradaki id ile bir kanal oluşturur. Çağıranlar: `http/server.cpp` (WebSocket), `link/server.cpp`, `webtransport/server.cpp`.

#### `Hub::publish(game_id, path, reader, text)`
Kaç kanalın aldığını döndürür. `Nobody` hemen 0 döner. Mutex altında şu yolların dinleyicilerini id'ye göre bir haritada toplar: boş yol (kök), `path`'in her üst ön eki ve `path`'in kendisi (böylece hem `a` hem `a/b` yoluna abone olan bir kanal mesajı bir kez alır). Her weak pointer'ı kilitler; ölü olanlar atlanır. Sonra, kilidin dışında, reader'ın `Anyone` olduğu veya kanalın `is_player()` olduğu her kanal için `push_(text, false)` çağırır. Push kilidin dışındadır, çünkü orada ölen bir kanal yıkıcısında kilidi yeniden alırdı. Örnek: `a/b/c` üzerindeki bir değişiklik `""`, `a`, `a/b`, `a/b/c` abonelerine ulaşır.

#### `Hub::remove(game, path, id)` (özel)
Dinleyiciyi siler; boş yol haritalarını ve boş oyun haritalarını siler. Çağıran mutex'i tutar.

#### `Hub &ansekai::realtime::hub()`
Fonksiyon-yerel statik bir `Hub`.

#### `Channel::send(text)` / `Channel::send_binary(bytes)`
`push_` fonksiyonunu `binary` false veya true ile çağırır. `rooms/rooms.cpp` bunları oyuncularla konuşmak için kullanır (oyuncu ikili formatı istediyse binary).

#### `Hub::open() const`
Canlı kanalların atomik toplamı. `metrics/metrics.cpp` ve `site/numbers.cpp` tarafından kullanılır.

#### `Hub::open_by_game()`
`count_mutex_` altında oyun başına sayıların kopyası. `metrics/metrics.cpp` tarafından kullanılır.

### `backend/src/realtime/realtime.cpp` — store'un gerçeklemesi

Sabitler: `kMaxPathSize = 256`, `kMaxDepth = 16`, `kMaxPaths = 10000` (oyun başına düğüm), `kKeptChanges = 1000`, `kMaxMissed = 200`, `kMaxChildren = 200`. Makro `ANSEKAI_NODE_COLUMNS`: SELECT sütun listesi (path, metin olarak value, version, UTC ISO metni olarak updated_at); `node_from` ile eşleşmelidir.

#### `node_from(row)` (özel)
Makronun sırasındaki bir satırdan `Node` oluşturur.

#### `access_from(name)` (özel)
`players`, `shared`, `server` kendi enum değerlerine eşlenir; başka her şey `Public` olur.

#### `lock_game(database, game_id, nodes&)` (özel)
Oyunun sayaçlarını (`game_storage`), sonra `realtime_games` içindeki satırını kilitler, satır yoksa ekler, ve düğüm sayısını döndürür. Bir oyunun verisinin diğer bütün yazmalarında olduğu gibi (`data::line_up`) sayaçlar önce gelir: bir oyuncunun verisini yazmış bir çalışma onları zaten tutar ve sonra bu satırı ister, tersi sırada ikisi birbirini beklerdi. Her yazma buradan geçer; böylece bir oyuna yazmalar sıraya dizilir, revizyonlar atlamaz ve sayı doğru olur. Bir transaction içinde çalışmalıdır.

#### `next_revision(database, game_id, nodes_change, path, value)` (özel)
Revizyonu 1, düğüm sayısını `nodes_change` kadar artırır, `realtime_changes` içine bir satır ekler (value jsonb olarak, silme için null), son 1000'den eski değişiklik satırlarını siler. Yeni revizyonu döndürür.

#### `Rules::access_of(path)`
Yoldan yukarı yürür (`a/b/c`, `a/b`, `a`) ve bulduğu ilk kuralı döndürür, yoksa `default_access`.

#### `valid_path(path)`
Boşsa, 256'dan uzunsa, `/` ile başlıyor veya bitiyorsa, `//` içeriyorsa, 16 veya daha fazla eğik çizgi varsa ya da harf, rakam, `_ - . : /` dışında bir karakter varsa false. Örnek: `config/version` geçerli; `/x`, `a//b`, `a b` geçersiz.

#### `known_access(name)`
`public`, `players`, `shared`, `server` için true.

#### `parse_rules(settings)`
Modül ayar JSON'unu istisna (exception) atmadan ayrıştırır. Nesne olmayan girdi varsayılan kuralları verir (public). `defaultAccess` ve yoldan erişim adına bir `paths` nesnesi okur; metin olmayan girdiler atlanır; bilinmeyen adlar public'e düşer (hata değildir).

#### `reader_of(access)`
Public `Anyone`, Server `Nobody`, Players ve Shared `Players` verir.

#### `change_text(change)`
Dinleyicilere gönderilen JSON: `{"event":"realtime","path","revision","deleted","value"}`; silmede value null'dır.

#### `get_node(database, game, path)`
Bir satır veya boş.

#### `list_nodes(database, game, prefix, after, limit)`
`prefix` yolundaki veya altındaki düğümler, path'e göre sıralı, `path > after`, en fazla `limit`. Ön ek altı aralık hilesi: `/` sıralamada `0`'dan hemen önce gelir, bu yüzden `path >= prefix + "/" AND path < prefix + "0"` tam olarak "prefix/ ile başlar" demektir. Boş prefix tüm oyun demektir (`low=""`, `high="~"`).

#### `list_children(database, game, prefix)`
Panel için: prefix altındaki bir sonraki seviye. `split_part(...)` üzerinden bir SQL group by her çocuk adını ve kendisinde veya altında kaç düğüm olduğunu verir, "C" collation ile sıralı, en fazla 200; sonra her çocuğun kendi değeri için `get_node`. Not: çocuk başına bir ek sorgu.

#### `set_node(database, game, path, value, version, node&)`
Bir `Transaction` başlatır, `lock_game` yapar, mevcut satırı okur (sürüm ve bayt boyutu). Bir sürüm verilmişse ve mevcut olandan farklıysa (yoksa 0) `VersionConflict` döner (yani sürüm 0 "var olmamalı" demektir). Yol yeniyse ve oyunda 10000 düğüm varsa `TooManyPaths`. Sonra `next_revision`, `realtime_nodes` içine upsert (version = revision), `node` doldurulur. Sonra `usage::fits_plan(database, game, old_size, new_size)` planın depolamasını kontrol eder; false `StorageFull` verir ve commit olmadığı için transaction geri alınır. Aksi halde commit ve `Done`. Uç durum: erken dönüşler commit etmez, bu yüzden geri alınır.

#### `delete_node(database, game, path, version)`
Transaction, `lock_game`, isteğe bağlı sürüm kontrollü `DELETE ... RETURNING`. Hiçbir şey silinmediyse boş döner (yol yok veya sürüm yanlış). Aksi halde `next_revision(-1, null)`, commit, revizyonu döndürür.

#### `current_revision(database, game)`
Revizyon, oyunun satırı yoksa 0.

#### `missed_changes(database, game, since)`
Güncel revizyonu alır. `since >= revision` ise: kaçırılan bir şey yok ve `reset` yalnızca `since > revision` ise true'dur (gelecekten gelen istemci, oyun yeniden başlamış). Aksi halde `since` sonrası en fazla 201 değişiklik satırı okur. Hiç yoksa, ilki `since+1` değilse (eskileri kırpılmış) veya 200'den fazlaysa: değişiklik olmadan `reset = true`. Aksi halde değişiklikleri döndürür.

### `backend/src/realtime/routes.cpp` — rotalar, çağrılar ve held-changes aracı

Sabitler: `kMaxValueSize = 4096` bayt JSON metni, `kMaxRules = 200`, `kDefaultPage = 100`, `kMaxPage = 200`, `kTreePart = 200`, `kScanBatch = 200`, `kMaxScanned = 2000`, `kMaxCursorSize = 1024`. Thread-local'ler `t_held` (tutarken kuyruğa işaretçi, aksi halde null) ve `t_held_changes` (kuyruk).

#### `access_name(access)`
JSON yanıtları için enum'dan metne.

#### `text_field(body, name)`
Metin alanı veya boş metin.

#### `node_json(node, access)`
Bir düğümün JSON'u: `path`, `value` (ayrıştırılmış), `version`, `updatedAt`, `access`.

#### `read_version(params, version&)`
Yok veya null: tamam, kontrol yok. Tam sayı olmayan veya negatif: false (çağıran `invalid_version` yanıtlar). Aksi halde sürümü ayarlar.

#### `can_read(access, signed_in)`
Public herkes tarafından okunabilir; aksi halde giriş yapmış ve Server olmayan.

#### `announce(game, rules, sdk_access, change, written)`
"Haber ver" lambda'sını oluşturur ve ya kuyruğa alır (tutuluyorsa) ya da çalıştırır. Lambda: `written` baytı kullanım yazma sayacına ekler; `rooms::watch::changed` çağırır (oyunun verisinin kopyasını tutan oda sunucuları her zaman duyar); ve yalnızca `sdk_access` varsa (modül istemcilere açık), metni oluşturur, yolun kuralının reader'ı ile `hub().publish` çağırır ve okuma baytlarını boyut çarpı ulaşılan dinleyici sayısı olarak sayar.

#### `write_value(game, rules, sdk_access, path, params)`
`data::storable` kontrolünden geçen bir `value` gerekir; aksi halde 400 `invalid_value`. Kötü sürüm 400 `invalid_version` verir. Dökülmüş metin 4096'yı aşarsa 413 `value_too_large`. Thread'in bağlantısında `set_node` çağırır. Hatalar: 409 `version_conflict`, 403 `too_many_paths`, 403 `storage_full`. Başarıda duyurur ve `{node}` döndürür. İstemciler, panel ve plugin'ler tarafından kullanılır.

#### `remove_value(...)`
Sürümü okur; `delete_node` çağırır. Başarısızlık: sürüm verilmişse 409 `version_conflict`, yoksa 404 `path_not_found`. Başarıda duyurur (written 0), `{}` döndürür.

#### `hex_of(bytes)` / `bytes_of(hex)`
Küçük harfli hex kodlama; çözme (tek uzunluk veya küçük harfli hex olmayan girdide nullopt).

#### `cursor_key(access)`
32 baytlık anahtar: "realtime cursor" etiketinin, oyunun token secret'ı anahtar olarak kullanılarak HMAC-SHA256'sı. Yeni bir secret eski imleçleri (cursor) token'larla birlikte öldürür.

#### `seal_cursor(key, game, prefix, path)`
Bir sayfa, oyuncunun okuyamadığı bir yolda durduğunda kullanılır; adını vermek onu sızdırırdı. Yolu AES-256-GCM ile şifreler, rastgele 12 baytlık nonce, doğrulanmış ek veri olarak oyun ve prefix. `"~" + hex(nonce + ciphertext + 16-byte tag)` döndürür. Dönen değer `~` ile başlar, `valid_path` buna asla izin vermez, bu yüzden gerçek bir yolla karıştırılamaz.

#### `open_cursor(key, game, prefix, cursor)`
Tersi. 1024'ü aşan boyutu, bozuk hex'i, fazla kısa girdiyi, yanlış tag'i veya geçerli bir yol olmayan sonucu reddeder. Yolu veya nullopt döndürür. Başka bir oyun veya prefix için yapılmış imleç başarısız olur.

#### `read_page(access, rules, prefix, after, limit, signed_in)`
Sayfalama motoru. Döngüde: `list_nodes` ile 200'lük (+1, devamı olup olmadığını bilmek için) partiler okur, yalnızca okunabilir düğümleri (`can_read`) tutar, `limit` kadar girdi tutulunca veya 2000 yol taranınca durur. Çıktı `{entries, next}`. `next` iş bittiğinde null'dır; sayfa dolduğunda son girdinin yoludur (okunabilir bir yol, adını vermek güvenli); aksi halde mühürlü bir imleçtir (sınır taramayı okunamayabilir bir yolda kesti). "More" mantığına dikkat: dolu bir sayfada, parti son tutulan düğümden sonra hâlâ düğüm içeriyorsa `more` da true olur.

#### `valid_prefix(prefix)`
Boş veya geçerli bir yol.

#### `live_call(access, rules, method, params, signed_in, channel)`
`realtime.ping` / `unsubscribe` / `subscribe` için. Her zaman önce `channel.set_player(signed_in)` çağırır. Ping revizyonu döndürür. Kötü yol 400 `invalid_path`. Unsubscribe `{}` döndürür. Subscribe: doluysa 403 `too_many_subscriptions`; aksi halde güncel revizyon, sonra yoldan (boş yol tüm oyun demektir) en fazla 200 girdilik bir sayfa, `revision` ile birlikte. Çağıranların bir kanal tutması gerekir.

#### `open_call(access, rules, method, params, signed_in, no_player)`
Düz HTTP'de veya soketlerde çalışır.
- `realtime.sync {since}`: geçersiz since 400 `invalid_revision` verir; okunabilirliğe göre süzülmüş `{revision, reset, changes}` döndürür.
- `realtime.list {path, after, limit}`: mühürlü bir `after` (`~` ile başlar) önce açılır (başarısızlıkta 400 `invalid_cursor`); kötü yollar 400 `invalid_path`; kötü limit 400 `invalid_limit`; limit en fazla 200, varsayılan 100; bir sayfa döndürür.
- `realtime.get {path}`: Server yolları yokmuş gibi görünür (404 `path_not_found`); public olmayan yolda giriş yapılmamışsa `no_player` (401) döner; eksik olan 404.
- `realtime.set` / `realtime.delete`: yol `Shared` olmalı, yoksa 403 `read_only_path`; giriş yapılmamışsa `no_player`; sonra `write_value` / `remove_value`.
- başka her şey: 404 `unknown_method`.

#### `http_call(request, method)`
`/api/realtime/*` için: istek JSON content type'a (`auth::is_json`) ve JSON nesne gövdesine sahip olmalı, yoksa 400 `invalid_request`; `players::request_access(request, "realtime")` yoksa 401 `invalid_key`; `players::check_gate` isteği durdurabilir; sonra kanalsız `client_call`, `players::name_protocol` ile sarılmış.

#### `struct PanelGame` ve `panel_game(request, game_id)`
id, kurallar ve sdk_access tutar. `panel_game` giriş yapmış bir panel kullanıcısı ve bir uuid oyun id'si ister, oyunu `games::find_game` ile yükler (kullanıcı id'sine göre sahiplik kontrolü) ve modül ayarlarını ayrıştırır. Nullopt bulunamadı demektir.

#### `panel_list(request)`
GET: `path`'in çocukları artı yolun kendisindeki düğüm. 404 `game_not_found`, 400 `invalid_path`. Panel her şeyi görür.

#### `panel_write(request, remove)`
Panelden POST set veya delete; aynı kontroller, erişim kuralı kontrolü yok, `write_value` / `remove_value` çağırır.

#### `panel_delete_tree(request)`
Bir yoldaki ve altındaki en fazla 200 düğümü, bir `HeldChanges` ile tek transaction'da siler; böylece dinleyiciler commit sonrası duyar. `{more}` döndürür; panel false olana kadar tekrarlar. Küçük parçalar oyun satırı kilidini kısa tutar.

#### `change_rules(request)`
Kuralları kaydeder: gövde bir JSON nesnesi olmalı (400 `invalid_request`); giriş yapmış panel kullanıcısı yoksa 401 `not_signed_in`; geçerli `defaultAccess`, bir `paths` nesnesi (en fazla 200), her anahtar geçerli bir yol ve her değer bilinen bir erişim olmalı; aksi halde 400 `invalid_rules`. `games::set_module_settings(..., "realtime", ...)` ile saklar; oyun kullanıcıya ait değilse 404 `game_not_found`.

#### `HeldChanges::HeldChanges()` / `~HeldChanges()` / `release()`
Kurucu kuyrukları temizler ve `t_held` değerini ilkine yöneltir. Yıkıcı işaretçiyi ve kuyrukları temizler. `release()` önce `t_held` değerini null yapar (böylece haber verme doğrudan çalışır), kuyruktaki her lambda'yı, sonra `after_told`'unkileri çalıştırır, temizler.

#### `after_commit(tell)`
Tutuluyorsa kuyruğa alır, değilse hemen çalıştırır.

#### `after_told(last)`
Tutuluyorsa `t_held_last` kuyruğuna alır, değilse hemen çalıştırır.

#### `server_call(access, method, params)`
Plugin'ler için. `realtime.list` her şeyin okunabilmesi için sahte bir `Shared` varsayılan kural kullanır; list yolu boş olabilir. Diğer metotlar geçerli bir yol ister. `get` düğümü veya 404 döndürür; başka her metot adı, `realtime.set` ise set, değilse delete olarak ele alınır (not: bilinmeyen bir metot adı delete olur, çünkü son satır yalnızca `set` olup olmadığını sınar; çağıranlar yalnızca bilinen dört adı geçirmelidir).

#### `client_call(access, method, params, token, channel)`
Kuralları `access.settings` içinden ayrıştırır; token'ı `players::session_player` ile kontrol eder (durumlar: Missing, Active, Expired). `signed_in` Active demektir. `no_player` 401 `token_expired` veya `not_signed_in` olur. Kanalsız canlı metotlar 400 `live_connection_needed` verir. get / list / sync / subscribe başarılı olduktan sonra (status 200) yanıt boyutu okuma sayacına eklenir (ping'ler ve hatalar ücretlendirilmez).

#### `add_routes(router)`
İstemci rotaları (POST, `players::add_client_route` ile): `/api/realtime/get`, `list`, `set`, `delete`, `sync`. Panel rotaları (`RouteMode::Blocking`): GET `/api/game/realtime`, POST `/api/game/realtime/set`, `/delete`, `/delete-tree`, `/rules`.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxPaths` (hub.cpp) | 32 | kanal başına abone olunan yol |
| `kPlayerGrace` | 60 s | geçerli bir token'ın `Players` değişiklikleri için ne kadar geçerli sayıldığı |
| `kMaxPathSize` | 256 | yol uzunluğu |
| `kMaxDepth` | 16 | eğik çizgi sayısı bundan az olmalı |
| `kMaxPaths` (realtime.cpp) | 10000 | oyun başına düğüm |
| `kKeptChanges` | 1000 | sync için tutulan değişiklik satırı |
| `kMaxMissed` | 200 | sync bunun ötesinde vazgeçer (reset) |
| `kMaxChildren` | 200 | seviye başına panel çocuğu |
| `kMaxValueSize` | 4096 | bir değerin JSON'unun bayt sayısı |
| `kMaxRules` | 200 | oyun başına yol kuralı |
| `kDefaultPage` / `kMaxPage` | 100 / 200 | list sayfa boyutu |
| `kTreePart` | 200 | delete-tree çağrısı başına düğüm |
| `kScanBatch` | 200 | sayfa sorgusu başına satır |
| `kMaxScanned` | 2000 | bir sayfanın taradığı yol |
| `kMaxCursorSize` | 1024 | mühürlü bir imlecin karakter sayısı |
| modül ayarları | `defaultAccess`, `paths` | kurallar JSON'u |

Tablolar: `realtime_games` (game_id, revision, nodes), `realtime_nodes` (game_id, path, value jsonb, version, updated_at), `realtime_changes` (game_id, revision, path, value jsonb).

Görülen hata kodları: `invalid_value`, `invalid_version`, `value_too_large`, `version_conflict`, `too_many_paths`, `storage_full`, `path_not_found`, `invalid_path`, `invalid_cursor`, `invalid_limit`, `invalid_revision`, `read_only_path`, `unknown_method`, `too_many_subscriptions`, `live_connection_needed`, `invalid_request`, `invalid_key`, `not_signed_in`, `token_expired`, `game_not_found`, `invalid_rules`.

## Dikkat edilmesi gerekenler

- Yazmalar `lock_game` üzerinden bir transaction içinde çalışmalıdır; bunu atlamak revizyonları ve düğüm sayılarını bozar.
- Hub mutex'i tutulurken asla `push_` çağırmayın (`publish` bundan kaçınacak şekilde yazılmıştır).
- Dinleyiciler yalnızca commit edilmiş veriyi duymalıdır: herhangi bir dış transaction'ın çevresinde `HeldChanges` kullanın ve `commit()` sonrasında `release()` çağırın. `release()` unutulursa tüm bildirimler sessizce atılır.
- `HeldChanges` thread-local'dir: yalnızca onu oluşturan thread'de çalışır ve kurucu önceki kuyruğu temizler (iki tanesini iç içe kullanmak desteklenmez; iç yıkıcı dış tutmayı durdurur).
- İptal edilmiş token'lar `Players` değişikliklerini 60 s'ye kadar hâlâ duyar.
- `Server` yollarındaki değişiklikler istemcilere asla yayınlanmaz, ama `rooms::watch::changed` yine de duyar.
- `sdk_access` kapalıysa hub'a hiçbir şey yayınlanmaz.
- 0 sürümü "var olmamalı" demektir; eksik sürüm "kontrol yok" demektir.
- Sync yalnızca son 1000 değişikliği hatırlar; daha eski istemciler yeniden okumalıdır.
- Mühürlü imleçler `~` ile başlar; gerçek bir yolun `~` ile başlamasına izin vermeyin (zaten `valid_path`'ten geçemez).
- `server_call` delete için metot adını kontrol etmez (girdisine bakın).
- realtime.hpp içindeki `Node::version` yorumu asla geri gitmediğini söyler: bu oyun revizyonudur, bu yüzden silip yeniden yazmak daha yüksek bir sürüm verir.

## Nasıl değiştirilir

1. **Yeni bir erişim seviyesi eklemek**: `realtime.hpp` içindeki `Access`'e ekleyin; `realtime.cpp` içinde `access_from`, `known_access`, `reader_of` fonksiyonlarını güncelleyin; `routes.cpp` içinde `access_name`, `can_read` ve `open_call` içindeki Shared kontrolünü güncelleyin; panel arayüzünü güncelleyin.
2. **Bir istemci metodu eklemek (örn. `realtime.count`)**: `open_call` içine dalı ekleyin (kanal gerekiyorsa `live_call` içine ve adını `client_call` içindeki `live` testine ekleyin), `add_routes` içine bir rota satırı ekleyin, `realtime.cpp` içine bir store fonksiyonu ekleyip `realtime.hpp` içinde bildirin ve `client_call` içinde ölçülüp ölçülmeyeceğine karar verin.
3. **Limitleri değiştirmek**: yukarıda listelenen sabitleri düzenleyin. `kMaxValueSize` değiştirirseniz plan depolama sayacını ve SDK belgelerini kontrol edin. Eski SQL migration'larını asla düzenlemeyin; tablo değişiklikleri için yenisini ekleyin.
4. **Yeni transaction'lı koddan bildirim yapmak**: yazmalardan önce `realtime::HeldChanges changes;` oluşturun, yazma yardımcılarını çağırın, `transaction.commit()`, sonra `changes.release()`. Kendi yan etkileriniz için `after_commit` kullanın.
5. **Yeni bir transport'a canlı bağlantı vermek**: o istemciye metin gönderen bir push ile `hub().channel(game_id, push)` çağırın, `shared_ptr`'yi bağlantının ömrü boyunca tutun ve `client_call`'a geçirin.
