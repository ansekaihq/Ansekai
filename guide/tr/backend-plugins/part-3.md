# backend-plugins — 3. bölüm: eklenti HTTP rotaları, çalıştırmalar, işler (job) ve kancalar (hook)

## Bu bölüm nedir

Bu bölüm tek bir dosyadır: `backend/src/plugins/routes.cpp` (açık bildirimleri `backend/include/ansekai/plugins/routes.hpp` içindedir). Dış dünya ile eklenti sanal makinesi arasındaki yapıştırıcı katmandır.

Önce birkaç kelime. **Ansekai** oyun backend'idir. **Game** (oyun), bir müşterinin oyunudur. **Plugin** (eklenti), oyun geliştiricisinin sunucuda kod çalıştırmak için yazdığı küçük bir Luau betiğidir (ya da Luau'ya dönüşen görsel bir **Kumi** grafiğidir). Bir eklenti üç türde **handler** (işleyici) sunar: `rpc` (istemci adıyla çağırır), `hook` (bir şey olunca çalışır, örneğin `player.signed_in`) ve `job` (her N saniyede bir çalışır). **Version** (sürüm), kaynağın yayımlanmış bir kopyasıdır. **Live version** (canlı sürüm), çalışan sürümdür. **Bytecode**, kaynağın derlenmiş halidir. **Panel**, oyun sahibinin eklentileri düzenlediği yönetim web sitesidir. **Self packet**, **node** ve **main** taşıma (transport) terimleridir ve burada önemli değildir.

Dosyanın üç işi vardır. Birincisi, eklentileri listelemek, oluşturmak, kaydetmek, yayımlamak, geri almak, açıp kapatmak, silmek, test etmek ve ayarlarını değiştirmek için panel rotalarıdır (`/api/game/plugins/...`). İkincisi, istemci rotası (`/api/plugins/call`) ile bir oyuncu adına rpc çalıştıran ortak `client_call` fonksiyonudur. Üçüncüsü, küçük bir iş parçacığı havuzunda (thread pool) çalıştırma kuyruğa alan arka plan işleridir: `fire` (kancalar) ve `run_due_jobs` (işler).

## Baştan sona nasıl çalışır

```
Panel editor --save--> plugins.source/graph (draft, not running)
Panel editor --publish--> put_live: compile + inspect -> new plugin_versions row
                          -> plugin_handlers rebuilt -> plugins.live_version set
Client --POST /api/plugins/call--> http_call
          call_access (own settings?) -> check_gate -> client_call
          client_call: find rpc handler -> session check -> bytecode_of (cached)
                       -> execute (transaction + VM) -> answer_of -> HTTP reply
Player signs in --> players routes call fire() --> run_later --> thread pool --> execute
Main loop tick "jobs" --> run_due_jobs --> moves next_run, run_later --> execute
```

`execute` işin kalbidir. Tek bir veritabanı işlemi (transaction) açar, VM'yi (`ansekai::plugins::run`) çalıştırır ve yalnızca çalıştırma `Done` ile bittiyse ve deneme çalıştırması (dry run) değilse commit eder. Gerçek zamanlı değişiklikler (`HeldChanges`) tutulur ve ancak başarılı commit'ten sonra bırakılır; böylece geri alınan değişiklikleri kimse duymaz. Bundan sonra loglar yazılır ve kullanım ölçülür.

## Dosyalar

### `backend/src/plugins/routes.cpp` — eklentilerin rotaları, çalıştırılması ve zamanlanması

Dosya dışındaki çağıranlar: `src/main.cpp` açılışta `add_routes` çağırır ve "jobs" tick adımının içinde `run_due_jobs` çağırır. `src/players/routes.cpp` kayıt ya da girişten sonra `fire` çağırır; ayrıca başka bağlantılardan gelen çağrılar (genel istemci çağrı yolu) için `call_access`, `lane_of` ve `client_call` çağırır.

#### Sabitler (dosyanın başı, genel kapsam)
- `kMaxSourceSize` = 64 KiB. Kabul edilen en uzun eklenti kaynağı.
- `kMaxNameSize` = 64. En uzun eklenti adı.
- `kMaxPlugins` = 50. Oyun başına eklenti sayısı.
- `kKeptVersions` = 30. En yeni sürümün bu kadar gerisinden eski sürümler yayımda silinir.
- `kMaxHandlers` = 1000. Panelin bir eklentiden okuduğu işleyiciler, bir sürümde olabilecekten fazla.
- `kBackgroundThreads` = 8. Arka plan havuzunun iş parçacığı sayısı.
- `kBackgroundQueue` = 8192. Havuzun kuyruk boyu.
- `kBackgroundLane` = 256. Bir oyunun bekleyen kancaları, yanlarında da bir o kadar işi.
- `kBackgroundRunning` = 2. Bir oyunun kanca ve işlerini aynı anda çalıştıran iş parçacıkları.

#### `struct Target` (anonim isim alanı)
Bir çağrının hangi eklentiye düştüğünü söyler: `id`, `name`, `version` (hangi kod), `public_call` (rpc giriş yapmadan çağrılabiliyorsa true). `client_call`, `fire` ve `run_due_jobs` içinde kurulur.

#### `is_uuid(text)`
Metin 36 karakterliyse, 8, 13, 18, 23. konumlarda tire, diğer yerlerde onaltılık (hex) rakam varsa true döner. Kötü id'leri veritabanına varmadan reddetmek için kullanılır. Örnek: `"123e4567-e89b-12d3-a456-426614174000"` geçer, `"abc"` geçmez.

#### `text_field(body, name)`
JSON'dan bir metin alanı okur. Alan yoksa ya da metin değilse `""` döner. Asla hata fırlatmaz.

#### `params_of(body)`
`body["params"]` değerini döner; yoksa ya da null ise boş bir JSON nesnesi döner. Bunlar eklentiye verilen argümanlardır.

#### `bytecode_of(database, target)`
Yayımlanmış bir sürümün derlenmiş bytecode'unu paylaşımlı işaretçi (shared pointer) olarak döner; sürüm satırı yoksa ya da kaynak derlenmiyorsa `nullptr` döner. `plugins::compiled`'a `plugin <id> <sürüm>` anahtarıyla sorar; o da `plugin_versions.source`'u yalnızca sunucunun önbelleğinde yoksa okur. Nedeni: yayımlanmış bir sürüm asla değişmez, bu yüzden bir kez derlenir. Çağıranlar: `client_call`, `run_later` içindeki lambda.

#### `write_logs(database, game_id, plugin, result)`
Çalıştırmanın log satırlarını `ansekai::logs::write` ile `plugin` log tablosuna yazar. Her `result.logs` satırı normal bir satırdır. Sonuç `Done` ya da `Failed` değilse (yani zaman aşımı, bellek yetersizliği ya da çökme), `result.error` ile hata olarak işaretlenmiş fazladan bir satır ekler. `Failed` sonucu (eklentinin bilerek verdiği hata kodu) hata satırı sayılmaz. İşlem kapatıldıktan sonra çalışır; bu yüzden geri alınan bir çalıştırmanın logları yine de saklanır. Satır yoksa hiçbir şey yazılmaz.

#### `execute(access, plugin, bytecode, kind, name, params, player, dry)`
Bir işleyiciyi çalıştırır ve bir `RunResult` döner. Adımlar: oyun için bir CPU ölçer kapsamı başlatır (`usage::cpu::Scope`; işlerin ve kancaların çevresinde HTTP isteği olmadığı için gerekir); iş parçacığının veritabanı bağlantısını alır; `plugins::run_limits()` ile bir `Transaction` açar (bir ifadeye üç saniye, başka bir çalıştırmanın tuttuğu satıra bir saniye); `realtime::HeldChanges` oluşturur; `plugins::run` çağırır. Sonuç `Done` ise ve `dry` değilse commit eder ve tutulan değişiklikleri bırakır. Commit `DatabaseError` fırlatırsa sonuç, "the database refused the changes" hatasıyla `Crashed` olur. İşlem nesnesi commit edilmeden kapsamdan çıkarsa geri alınır (yani Failed, TimedOut vb. ve dry çalıştırmalar hiçbir şey yazmaz). `dry` değilse: logları yazar ve kullanım ölçere bir çalıştırma ekler (sonuç Done ya da Failed değilse "bad" bayrağıyla; ayrıca mikrosaniye, CPU mikrosaniyesi ve bayt-saniye). Dry çalıştırmalar loglanmaz ve ölçülmez. Çağıranlar: `client_call`, `run_later`'ın işi, `panel_test` (dry = true).

#### `answer_of(result)`
Bir `RunResult` değerini HTTP yanıtına çevirir. `Done` için `{"result": value}` ile 200 döner. `Failed` için eklentinin kendi hata koduyla 422 döner. `TimedOut` için 500 `plugin_timeout`. `OutOfMemory` için 500 `plugin_out_of_memory`. Geri kalan her şey (`Crashed`; `vm.hpp` içinde koddaki bir hata demektir) ayrıntısız 500 `plugin_error` döner: nedeni yalnızca sahibi, loglarda okur.

#### `http_call(request)`
`POST /api/plugins/call` işleyicisidir. JSON gövdeyi ayrıştırır (içerik türü JSON değilse ya da nesne değilse 400 `invalid_request`). `players::request_access(request, "plugins")` ile oyun erişimini alır (yoksa 401 `invalid_key`). Sonra `call_access`, rpc'nin uyduğu ayarları seçer, `lane_of` şerit adını verir. İçteki `answer` lambdası, şerit boş değilse `X-Ansekai-Lane` başlığını ekler ve `players::name_protocol` çalıştırır. Ardından `players::check_gate` (hız, limitler, eş kuralları) çağrıyı durdurabilir; durdurmazsa `"plugins.call"` yöntemi ve oyuncunun token'ı ile `client_call` çağrılır.

#### `background()`
`kBackgroundThreads` iş parçacıklı, `kBackgroundQueue` kuyruklu statik `core::ThreadPool` döner. Bir şerit `kBackgroundLane` bekleyen çalıştırma tutar, bir oyunun şeritleri birlikte `kBackgroundRunning` iş parçacığında çalışır. Nedeni: bir oyunun işleri kuyruğu dolduramaz ya da her iş parçacığını alıp diğer oyunların giriş kancalarını engelleyemez.

#### `run_later(game_id, target, kind, name, params, player)`
Bir kanca ya da işi kuyruğa alır. Önce oyun aşım limitini geçtiyse (`usage::over_limit`) çalıştırma sessizce atlanır. Aksi halde havuza bir görev gönderir; şerit, tür ile oyundur (`hook <oyun>` ya da `job <oyun>`), grup oyundur; böylece çok sayıda iş aynı oyunun kancalarının yerini almaz. Görev, bir havuz iş parçacığında: bağlantıyı alır, `players::find_access_by_id(..., "plugins")` ile oyunun erişimini bulur, bytecode'u alır ve ikisi de varsa `execute` çağırır (dry değil). İstisnalar yakalanır ve stderr'e yazılır. `submit` false dönerse (şerit ya da kuyruk doludur) çalıştırma kaybolur ve geliştiriciye söyleyen bir log satırı yazılır, ama oyun başına dakikada en fazla bir kez (son söyleme zamanlarının statik bir mutex'i ve haritası ile). Dikkat: bu log yazımı çağıranın iş parçacığında olur (giriş iş parçacığı ya da iş tick'i).

#### `panel_game(request, game_id)`
Panel bekçisi. Giriş yapmış panel kullanıcısı varsa, `game_id` bir UUID ise ve kullanıcı o oyunun sahibiyse (`games::find_game`) oyun id'sini döner. Aksi halde `nullopt`. Her panel rotası buradan başlar.

#### `handlers_json(database, plugin_id)`
Eklentinin işleyicilerinin JSON dizisini döner: `kind`, `name`, `public` (bool), `everySeconds` (job olmayanlar için 0). Önce kind'a sonra name'e göre sıralıdır, en çok `kMaxHandlers` tane.

#### `plugin_json(database, row)`
`ANSEKAI_PLUGIN_COLUMNS` satırından bir eklentinin JSON'unu kurar: `id`, `name`, `enabled`, `updatedAt`, `ownSettings`, `handlers` ve `liveVersion` (tam sayı, hiç yayımlanmadıysa null).

#### `ANSEKAI_PLUGIN_COLUMNS` (makro)
Liste ve ayrıntı sorgularında kullanılan sütun listesi: id, name, enabled, live_version, UTC ISO metni olarak biçimlenmiş updated_at, own_settings. `plugin_json` içindeki satır sırası bu sıraya bağlıdır.

#### `panel_list(request)`
`GET /api/game/plugins?id=<gameId>`. Sahibi değilse 404 `game_not_found`. `plugins` (oyunun tüm eklentileri, ada göre sıralı) ve `logs` (son eklenti logları; her logun `name` alanı `plugin` olarak yeniden adlandırılır) döner.

#### `panel_detail(request)`
`GET /api/game/plugin?id=<gameId>&pluginId=<id>`. Kötü id ya da başka oyunun eklentisi için 404 `plugin_not_found`. Eklenti JSON'una ek olarak şunları döner: `source`, `graph` (`kumi::graph_json` ile), `savedIsLive` (kaydedilmiş kaynak canlı sürümün kaynağına eşitse true; çünkü CLI gibi araçlar yalnızca değişeni yayımlar), `webSdk` (oyun `web` SDK'sını listeliyorsa), `settings` (modül ayarları; `ownSettings` ise kendi `plugin:<id>` ayarları, değilse `plugins` modülünün ayarları) ve `versions` (en yeni önce; her biri `version`, `createdAt` ve sürümün bir grafiği olduğunu belirten `kumi` bayrağıyla).

#### `struct PanelCall`
Tek bir eklenti üzerinde çalışan panel rotaları için ayrıştırılmış `body`'yi, denetlenmiş `game` id'sini ve denetlenmiş `plugin` id'sini tutar.

#### `read_panel_call(request, call)`
save, publish, rollback, enable, settings, delete ve test için ortak başlangıçtır. Başarıda `nullopt` döner (ve `call`'ı doldurur), aksi halde hazır bir hata yanıtı döner: 400 `invalid_request`, 404 `game_not_found`, 404 `plugin_not_found` (UUID değil ya da bu oyunda değil).

#### `code_error(message)`
Derleme ya da inceleme (inspect) hataları için `{"error":"code_error","message":...}` içeren 400 yanıtı kurar; böylece editör mesajı gösterebilir.

#### `panel_create(request)`
`POST /api/game/plugins/create`; `gameId`, `name`, `source` ve isteğe bağlı graph ile. Denetimler: geçerli ad (uzunluk en fazla 64 ve `data::valid_key`), değilse 400 `invalid_name`; kaynak boyutu, değilse 413 `source_too_large`; graph'ın `kumi::read_graph` ile geçerliliği, değilse 400 `invalid_graph`; `kMaxPlugins`'ten az eklenti, değilse 403 `too_many_plugins`. Ekler ve 201 `{id}` döner. Benzersizlik ihlali 409 `name_taken` verir. Kaynak burada derlenmez; hatalar yayımda görünür. Sayma ve ekleme, `db::line_up("plugins:" + game)` sonrasında tek bir transaction'dır; limit çok istek aynı anda geldiğinde de tutar.

#### `panel_save(request)`
`POST /api/game/plugins/save`. `source` ve graph'ı taslak olarak saklar, `updated_at` değerini ayarlar. Gövdede graph yoksa (`graph.present` false) mevcut graph korunur; böylece eski bir panel Kumi eklentisini düz koda çeviremez. Kaydetmek çalışanı değiştirmez. `{}` döner.

#### `put_live(database, game, plugin, name, source, version)`
Bir sürümü canlı yapar. `version` boşsa yayımlamak (yeni sürüm), bir sayıysa o saklı sürüme geri dönmek demektir. Adımlar: derle (hata `code_error` verir), işleyicileri bulmak için bytecode'u `inspect` et (hata `code_error` verir), bir işlem aç. Yayımda: yeni numara max+1'dir, eklentinin güncel graph'ı ile bir `plugin_versions` satırı eklenir ve `live - kKeptVersions`'a kadar olan sürümler silinir. Sonra her işin `next_run` değerini hatırlar, eklentinin tüm `plugin_handlers` satırlarını siler ve yeni işleyicileri yeniden ekler. Var olan bir iş eski `next_run` değerini korur; böylece yayım, gecelik bir ödülü yeniden çalıştırmaz; yeni bir iş şimdi artı aralığı ile başlar. Son olarak `live_version` değerini (ve `updated_at`) ayarlar, commit eder ve `liveVersion` ile `handlers` döner. Benzersizlik ihlali (oyunun başka bir eklentisi bu rpc adına zaten sahip; rpc işleyicileri için oyun ve ad üzerindeki benzersiz indeks `plugin_handlers_rpc`) 409 `rpc_taken` verir. Geri almada sürüm ekleme ve eski sürüm temizliği atlanır. Geri alma notu: saklı kaynak yeniden derlenir ve sürüm satırının graph'ı `plugins.graph` içine geri kopyalanmaz.

#### `panel_publish(request)`
`POST /api/game/plugins/publish`. Kayıtlı adı ve kaynağı veritabanından okur ve sürümsüz `put_live` çağırır. Kaydedilmiş taslağı yayımlar, bu yüzden önce kaydedin.

#### `panel_rollback(request)`
`POST /api/game/plugins/rollback`; tam sayı `version` ile. Tam sayı değilse 400 `invalid_version`, satır yoksa 404 `version_not_found`, aksi halde o sürümle `put_live`.

#### `panel_enable(request)`
`POST /api/game/plugins/enable`; boolean `enabled` ile. Bayrağı ayarlar. Kapalı bir eklentinin işleyicileri rpc aramasında, `fire` içinde ve `run_due_jobs` içinde atlanır. Aksi halde 400 `invalid_request`.

#### `panel_settings(request)`
`POST /api/game/plugins/settings`; boolean `own` ile. Tek bir işlemde: `plugin:<id>` `game_modules` satırını siler; `own` true ise oyunun `plugins` modül satırının (mod, teslimat, şifreleme, anahtar değişimi, limitler, ayarlar, sdk erişimi, exclusive_from) bir kopyasını o anahtarla ekler; `own_settings` değerini ayarlar. Şu an geçerli olan ayarları döner. Kendi ayarlarını kapatmak onları çöpe atar.

#### `panel_delete(request)`
`POST /api/game/plugins/delete`. Eklenti satırını siler (sürümlerin ve işleyicilerin veritabanının yabancı anahtarlarıyla (foreign key) birlikte gitmesi beklenir; `migrations/015_plugins.sql`, `plugin_versions` ve `plugin_handlers` üzerinde `ON DELETE CASCADE` bildirir).

#### `panel_test(request)`
`POST /api/game/plugins/test`. Editörün metnini (kayıtlı olanı değil) deneme çalıştırması (dry run) olarak çalıştırır: derle, incele, isteğe bağlı `playerId` (bu oyunun bir oyuncusu olmalı, değilse 404 `player_not_found`), `kind` (varsayılan `rpc`), `name`, `params`. `dry = true` ile `execute`, işlemin asla commit edilmediği ve hiçbir şeyin loglanmadığı ya da ölçülmediği anlamına gelir. `outcome` (`done`, `failed`, `timeout`, `memory`, `crashed`), `value`, `code`, `error`, `logs`, `micros` döner. Gerçek yoldan farklı olarak tam hata metni döner, çünkü çağıran sahiptir. Uç durum: `find_access_by_id` sonucunu denetlemeden kullanır; bu yalnızca oyunun bir `plugins` modül erişim satırı olduğu sürece sorun olmaz.

#### `ansekai::plugins::call_access(general, params)`
Açık. `params["name"]` içindeki adlı rpc'ye sahip, kendi ayarları olan etkin bir eklenti arar. Bulursa `plugin:<id>` modülünün erişimini döner (`general`'a geri düşerek). Aksi halde `general` döner. Kapıdan (gate) önce çağrılır; böylece kendi ayarları olan bir eklenti kendi kurallarıyla içeri alınır.

#### `ansekai::plugins::lane_of(access)`
Açık. `access.module` bir eklenti anahtarıysa (`games::plugin_key`) onu, değilse boş metin döner. İstemci, bu tür eklentilerin çağrılarını ayrı bir yoldan gönderir.

#### `ansekai::plugins::client_call(access, method, params, token)`
Açık. Her bağlantı buraya biter. Yalnızca `"plugins.call"` bilinir (değilse 404 `unknown_method`). Oyunun etkin rpc işleyicisini ada göre bulur (yoksa 404 `rpc_not_found`). Bir token verildiyse ya da rpc genel (public) değilse oturum gerekir: `Missing` 401 `not_signed_in`, `Expired` 401 `token_expired` verir, `Active` oyuncu id'sini sağlar. Bytecode'u alır (yoksa 500 `plugin_error`) ve `answer_of(execute(...))` döner. Not: hiç yayımlanmamış bir eklentinin `live_version` değeri null'dır ve üzerinde `std::stoi` başarısız olabilir; ama yayımlanmamış bir eklentinin işleyici satırı yoktur (işleyiciler yayımda oluşturulur).

#### `ansekai::plugins::fire(game_id, hook, player_id)`
Açık. Oyunun o kanca adına sahip etkin kanca işleyicilerini bulur ve her birini `{"player": player_id}` parametreleriyle `run_later` ile kuyruğa alır. `src/players/routes.cpp` içinden `player.registered` ve `player.signed_in` ile çağrılır (oyuncunun az önce oluşturulup oluşturulmadığına göre bir rota ikisi arasında seçer). Sonuçları beklemez.

#### `ansekai::plugins::run_due_jobs()`
Açık. Tek bir SQL `UPDATE ... RETURNING`, etkin bir eklentinin zamanı gelmiş her işi için `next_run` değerini `every_seconds` kadar ileri alır, sonra her birini `run_later` ile kuyruğa alır. Sıra çalıştırmadan önce ilerler: bir çökme, iki kez ödemek yerine bir çalıştırmayı kaybettirir. Ana tick'in "jobs" adımı tarafından çağrılır.

#### `ansekai::plugins::add_routes(router)`
Açık. `POST /api/plugins/call` rotasını `players::add_client_route` ile ve panel rotalarını `RouteMode::Blocking` olarak (veritabanını kullanırlar) kaydeder: GET `/api/game/plugins`, GET `/api/game/plugin`, ve `/api/game/plugins/` altında POST `create`, `save`, `publish`, `rollback`, `enable`, `delete`, `settings`, `test`.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxSourceSize` | 65536 bayt | En büyük kaynak boyutu (üstünde 413) |
| `kMaxNameSize` | 64 | En uzun eklenti adı |
| `kMaxPlugins` | 50 | Oyun başına eklenti |
| `kKeptVersions` | 30 | En yeninin gerisinde tutulan sürümler |
| `kMaxHandlers` | 1000 | Panelin bir eklentiden okuduğu işleyiciler |
| `kBackgroundThreads` | 8 | Kanca ve iş iş parçacıkları |
| `kBackgroundQueue` | 8192 | Havuz kuyruğu |
| `kBackgroundLane` | 256 | Bir oyunun bekleyen kancaları ve bekleyen işleri |
| `kBackgroundRunning` | 2 | Bir oyunun aynı anda aldığı iş parçacıkları |
| "full queue" logu | oyun başına dakikada bir | Geliştiriciye bildirim |
| Modül anahtarı `plugins` | modül | Varsayılan ayarlar; kendi ayarları için `plugin:<id>` |
| Başlık `X-Ansekai-Lane` | şerit adı | İstemciye bir çağrının kendi yolu olduğunu söyler |

## Isıran şeyler

- Bir çalıştırma bir işlemdir. Yalnızca `Done` commit eder. `Failed` bir çalıştırma (bilerek verilen hata) da geri alınır.
- Gerçek zamanlı değişiklikler commit'e kadar tutulur; bu yüzden `execute` içinde `HeldChanges` ve `Transaction` bu sırada kalmalıdır.
- Bytecode önbelleğinin geçersiz kılma (invalidation) mekanizması yoktur; bu yalnızca bir sürüm asla değişmediği için güvenlidir. Geri alma eski bir sürüm numarasını yeniden kullanır; o da değişmezdir.
- `put_live` tüm işleyicileri silip yeniden kurar. İşlerin sırası yalnızca ada göre korunur; bir işin adını değiştirmek zamanlayıcısını yeniden başlatır.
- Oyun limitini aştığında ya da şeridi dolduğunda kancalar ve işler düşürülür. Hiçbir şey yeniden denemez.
- `run_due_jobs` önce `next_run` değerini ilerletir: başarısız bir iş bir sonraki sırasına kadar yeniden denenmez.
- Panel yanıtları tam hata metni taşır; istemci yanıtları asla taşımaz.
- `http_call` içindeki denetim sırası: erişim, sonra `call_access`, sonra kapı (gate), sonra çağrı. Kapıyı `call_access`'ten önceye taşımayın.
- `ANSEKAI_PLUGIN_COLUMNS` içindeki sütun sırası, `plugin_json` ve `panel_detail` içindeki indekslerle eşleşmelidir.

## Nasıl değiştirilir

1. **Yeni bir panel rotası ekleyin.** Anonim isim alanında, `read_panel_call` ile başlayan (tek eklentilik rotalar için) ve bir `Response` dönen bir fonksiyon yazın; `add_routes` içinde `add("/api/game/plugins/<name>", handler)` ile kaydedin.
2. **Yeni bir kanca adı ekleyin.** Olayın gerçekleştiği yerden `ansekai::plugins::fire(game_id, "<hook.name>", player_id)` çağırın (bkz. `src/players/routes.cpp`). Luau tarafı o adla bir kanca işleyicisi bildirmelidir ve ad `src/plugins/vm.cpp` içindeki sabit `kHooks` listesinde olmalıdır; aksi halde `add_hook` "there is no hook with this name" hatası verir.
3. **Bir limiti değiştirin.** `routes.cpp` başındaki sabitleri düzenleyin (`kMaxPlugins`, `kMaxSourceSize`, `kKeptVersions`, havuz boyutları). Panel editörü kaynak limitinin kendi kopyasını gösteriyor olabilir; web panel kodunu kontrol edin.
4. **Eklenti JSON'una bir alan ekleyin.** Sütunu indeksler sabit kalsın diye `ANSEKAI_PLUGIN_COLUMNS` sonuna ekleyin, sonra `plugin_json` içinde okuyun. Yeni bir sütun yeni bir migration gerektirir (eskisini asla düzenlemeyin).
5. **Yeni bir sonuç (outcome) ekleyin.** `vm.hpp` içindeki `Outcome`'u genişletin, sonra `answer_of`, `write_logs`, `execute` içindeki "bad run" testi ve `panel_test` içindeki outcome metnini güncelleyin.
