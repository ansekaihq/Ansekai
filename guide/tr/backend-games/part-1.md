# backend-games — bölüm 1: oyunlar, modüller, limitler ve /api/game rotaları

## Bu bölüm ne anlatıyor

Ansekai, oyun geliştiricileri için bir backend'dir. Tsunagi onun io_uring tabanlı ağ motorudur. Kura onun nesne deposudur (dosyalar). Kumi onun görsel/Luau betik sistemidir. **Oyun** (game), bir geliştiricinin Ansekai içindeki tek bir projesidir. Oyuncuları, kaydedilmiş verisi, odaları, dosyaları, eklentileri (plugin: sunucuda çalışan betikler) ve döngüleri (loop: zamanlayıcıyla çalışan betikler) vardır. Oyunun sahibi olan geliştiriciye **owner** (sahip) denir (`users` tablosunda bir satır). Sahip web panelinde çalışır ve panel, bu bölümdeki HTTP rotaları üzerinden backend ile konuşur.

Bu modül (`backend-games`) dört iş yapar. Birincisi, oyunları oluşturur, listeler, kilitler ve siler; ayrıca sahibin planındaki *oyun limitini* uygular. İkincisi, her oyunun **modül** ayarlarını saklar (auth, data, realtime, plugins, storage, cache, content; her biri kendi bağlantı ayarları olan bir özellik alanıdır). Üçüncüsü, bunları `/api/games`, `/api/game/...` ve `/api/plan` altında HTTP rotaları olarak sunar. Dördüncüsü, diğer modüllere `ANSEKAI_GAME_STOPPED` SQL makrosu ve `plugin_key` gibi küçük yardımcılar verir.

Aşağıda kullanılan sözcükler. **main**, hesap veritabanını tutan merkez sunucudur. **node**, filodaki (fleet) herhangi bir sunucudur. Bir oyunun **home**'u (ev), o oyunu çalıştıran tek node'dur; oluşturulurken bölgeye göre bir kez seçilir ve ömür boyu kalır. İsteği karşılayan node'dan başka bir node'daki oyun **remote**'dur (uzak). **Plan**, bir hesabın fiyat seviyesidir (oyun limiti ve depolama limiti vardır). **Locked** (kilitli), oyunun planın oyun limitini aştığı anlamına gelir: oyun durdurulmuştur ve ayarları değiştirilemez. **Held** (hold, askıya alma), tüm hesabın askıya alındığı veya kısıtlandığı anlamına gelir.

## Baştan sona nasıl çalışır

```
Panel (browser)
   |  POST /api/games {name, region}
   v
routes.cpp  create()
   |-- clean_name, homes::place (pick the home node)
   |-- Transaction
   |      games.cpp create_game():  lock the user row, count games, INSERT
   |      UPDATE games SET home, region, state
   |-- commit
   |-- if remote: homes::open_remote (it writes the game on the home; if it fails, the state stays "pending")
   +-- mail "game created"

Panel changes a module setting
   POST /api/game/module -> change_module() -> validators in modules.cpp
        -> set_module() -> INSERT ... ON CONFLICT UPDATE into game_modules

Plan changes
   POST /api/plan -> set_plan() -> change_plan() (checks game count and data size)
        -> loops::apply_plan, billing::refresh_limits, homes::push_user, mail
   (game limit then enforced by enforce_game_limit: from billing.cpp and site.cpp too)
```

Her rota işleyicisi (handler) aynı kalıbı izler: JSON'u ayrıştırır, `is_json`'u kontrol eder, giriş yapmış kullanıcıyı `auth::request_user` ile bulur, her alanı doğrular, `games.cpp` veya `modules.cpp` içindeki bir fonksiyonu çağırır ve JSON ile cevap verir. Hatalar `error_response(status, "code")` ile döner. Her sorgu, geçerli worker thread'inin veritabanı bağlantısı olan `db::thread_connection()` üzerinden geçer. Tüm rotalar `RouteMode::Blocking` ile kaydedilir; yani thread'i veritabanında bloke edebilirler (bu yüzden ağ döngüsünün dışında çalışırlar).

Sahiplik kuralı: `modules.cpp` içinde bir şeyi değiştiren her fonksiyon `owner_id` alır ve o hesap, bu id'ye sahip silinmemiş bir oyunun sahibi değilse reddeder (false veya nullopt döner). Başkasının oyunu ile var olmayan bir oyun aynı cevabı verir; böylece kimse id'leri yoklayamaz.

## Dosyalar

### `Ansekai/backend/include/ansekai/games/games.hpp` — oyun yaşam döngüsünün başlığı

`Game` struct'ını, iki sonuç enum'unu ve `games.cpp` ile `limit.cpp` fonksiyonlarını bildirir. Yalnızca veritabanı başlığını ve standart tipleri include eder.

#### `ANSEKAI_GAME_STOPPED(game, user)` (makro)
Bir SQL metni üretir. İki argüman, sorgudaki `games` ve `users` tablolarının *takma adlarıdır* (alias). Şuna açılır: oyun silinmiştir, veya kilitlidir, veya hesap durumu `active` değildir ve hold'un bitişi yoktur (`status_until IS NULL`) ya da bitiş hâlâ gelecektedir. Süresi geçmiş bir hold yine aktif sayılır. `players/players.cpp` (erişim sorgusu ve misafir temizliği), `loops/loops.cpp` (hangi döngüler çalışabilir) ve `site/observe.cpp` (askıdaki oyunların sayısı) tarafından kullanılır. Örnek: `"... WHERE NOT " ANSEKAI_GAME_STOPPED("g", "u")`. Bu bir string literal birleştirmesidir, bu yüzden argümanlar literal olmak zorundadır.

#### `struct Game`
Listenin gösterdiği haliyle tek bir oyun. Alanlar: `id`, `name`, `created_at` (ISO 8601 UTC), `home` (oyunu ömür boyu tutan node'un adı), `region`, `state` (başka bir sunucudaki oyunun home'u da onu yazana kadar `pending`, sonra `ready`), `locked` (planın oyun limitini aşmış), `jam` (yerinde durduğu game jam'in adı, planın oyunu için boş).

#### `enum class CreateGame { Done, NameTaken, LimitReached, UnknownJam, JamPlaceTaken }`
`create_game` sonucu. Son ikisi sadece bir jam adıyla gelir: hesap jam'de değil ya da jam bitti, veya yerinde başka bir oyun var.

#### `enum class ChangePlan { Done, UnknownPlan, TooManyGames, TooMuchData }`
`change_plan` sonucu. `UnknownPlan`: böyle bir plan yok ya da admin onu az önce sildi. `TooManyGames`: hesabın, yeni planın izin verdiğinden fazla oyunu var, jam'lerindekiler sayılmaz. `TooMuchData`: kayıtlı değerler yeni planın depolamasından büyük.

#### `list_games`, `create_game`, `purge_game`, `apply_game_limit`, `enforce_game_limit`, `refuse_stopped`, `change_plan`
Bildirimler; `games.cpp` ve `limit.cpp` altında açıklanır.

### `Ansekai/backend/include/ansekai/games/modules.hpp` — modül ayarlarının başlığı

#### `struct ModuleConfig`
Bir oyunun tek bir modülünün ayarları. `mode` (bağlantı modu: http, websocket, webtransport, tcp, udp), `delivery` (teslim garantisi), `encryption`, `key_exchange`, `limits` (hız limiti kurallarının ve IP listelerinin JSON metni), `settings` (JSON metni, yalnızca bu modüle özel olanlar), `sdk_access` (varsayılan true), `exclusive` (şu anda "Only this connection answers" açıksa true), `exclusive_from` (bunun ne zaman başlayacağı, kapalıysa boş), `browser_modes` (bir tarayıcının TCP veya UDP yerine denediği modlar; varsayılan önce `webtransport`, sonra `websocket`).

#### `struct GameDetail`
Panelin bir oyun hakkında gösterdiği her şey: `id`, `name`, `created_at`, `api_key`, `auth`, `data`, `realtime`, `plugins`, `storage`, `cache`, `content` için birer `ModuleConfig`; `token_type`, `token_days`, `token_public_key` (hex); `email_password` (bool), `sdks`, `guest` (oyuncular hesapsız başlayabilir), `guest_days` (bu süredir görülmeyen misafirler silinir, 0 onları tutar), `google` (bool) ve `google_clients` (token'ları geçerli sayılan Google OAuth istemci id'leri).

#### Fonksiyon bildirimleri
`known_module`, `http_only`, `plugin_key`, `module_in_game`, `find_module`, `known_mode`, `allowed_mode`, `allowed_delivery`, `known_encryption`, `known_key_exchange`, `browser_modes_of`, `known_auth_method`, `find_game`, `set_module`, `set_module_limits`, `set_token_settings`, `set_guest_days`, `count_idle_guests`, `known_sdk`, `engine_sdk`, `set_sdks`, `set_module_settings`, `set_google_clients`, `set_auth_method`. Ayrıntılar `modules.cpp` altında. `set_module`'ün varsayılan değeri `browser_modes = {}` olup "mevcut olanları koru" demektir. `set_google_clients`, id'ler olduğu gibi bir diziye girdiği için çağıranın onları kontrol etmesi gerektiğini belgeler.

### `Ansekai/backend/include/ansekai/games/routes.hpp` — HTTP rotalarının başlığı

#### `add_routes(http::Router &)`
Rotaları kaydeder. Başlangıçta `main.cpp` tarafından bir kez çağrılır.

#### `module_json(const ModuleConfig &)`
Bir `ModuleConfig`'i panelin gördüğü JSON'a çevirir. Ayrıca bir eklentinin kendi ayarları için `plugins/routes.cpp` tarafından da kullanılır.

### `Ansekai/backend/src/games/games.cpp` — oluşturma, listeleme, limit, plan değişikliği, purge

`db::Database`, `Transaction` (RAII: `commit()` çağrılmadıkça geri alır), `auth::plan_or_free`, `auth::plan_store::hold` ve `usage::account_totals` kullanır.

#### `ANSEKAI_GAME_COLUMNS` (makro)
`id, name, created_at (UTC text), home, region, state, locked_at IS NOT NULL` ve oyunun yerinde durduğu, süren game jam'in adından oluşan sütun listesi. `game_from`'un okuduğu sıraya uyar.

#### `game_from(row)` (özel)
Bu sütun sırasındaki bir satırdan `Game` oluşturur. `locked` sütunu Postgres'ten `"t"` veya `"f"` gelir, bu yüzden `"t"` ile karşılaştırır. Son sütun jam'in adıdır, plandaki bir oyun için NULL'dır ve boş bir `jam` olur.

#### `plan_game_count(database, owner_id)`
Bir hesabın planının taşıması gereken oyunlar: silinmemiş olanlar, süren bir game jam'in yerinde duranlar hariç (`ANSEKAI_GAME_OF_A_JAM`). Oyunları oyun limitiyle karşılaştıran her şey bununla sayar.

#### `locked_game_count(database, owner_id, plan_id)`
`SELECT plan FROM users WHERE id = $1 FOR UPDATE` çalıştırır; bu, transaction bitene kadar **kullanıcı satırını kilitler**. Plan id'sini `plan_id`'ye yazar, sonra `plan_game_count` değerini döndürür. Neden: iki istek son boş yeri birlikte alamaz, çünkü ikincisi kilitte bekler. Bir `Transaction` içinde çağrılmalıdır. Kullanıcı yoksa, boş bir sonuçta `.front()` bir hatadır (belirsiz: çağıranlar her zaman giriş yapmış bir kullanıcı verir, bu yüzden beklenmez).

#### `list_games`
Bir sahibin silinmemiş oyunlarını, en yeniden başlayarak döndürür. Yalnızca okur. `list` rotası tarafından çağrılır.

#### `create_game`
Bir transaction açar ve hesabı kilitler. Bir jam'in kısa adı verilirse oyun, planda yer olsun olmasın, o jam'in verdiği yere girer (`jams::place_of`, `jams::put`) ve limitleri baştan yerindedir. Jam yoksa: planın oyun limiti varsa ve sayı limite zaten ulaşmışsa `LimitReached` ile reddeder (`plan_or_free(plan_id).game_limit` bir optional'dır; değer yoksa sınırsız demektir). Aksi hâlde oyunu `INSERT ... RETURNING` ile ekler ve `game`'i doldurur. Benzersizlik ihlali (aynı sahip için aynı ad) `NameTaken` verir; diğer her veritabanı hatası yeniden fırlatılır. Sonunda commit eder. Not: `create` rotası bu çağrının çevresinde kendi dış `Transaction`'ını da açar, yani bu iç içedir (bkz. Isıran şeyler).

#### `change_plan`
Hesabı bir plana taşır. Bir transaction içinde planı tutar (`plan_store::hold`, plan gittiyse `UnknownPlan`), hesabı kilitler, sayı yeni limitin üstündeyse `TooManyGames` ile reddeder (not: `>`, `>=` değil), sonra kullanımı `usage::account_totals` ile toplar (bu, diğer sunuculardaki oyunları da, sunucularının son bildirdiği değerlerle kapsar) ve toplam yeni planın `storage_bytes` değerinden fazlaysa `TooMuchData` ile reddeder. Aksi hâlde `users.plan`'ı günceller ve `account_revision`'ı bir artırır (böylece home'lar değişikliği fark eder), commit eder. `Done` döndürür.

#### `apply_game_limit`
Hesabı kilitler, silinmemiş tüm oyunları `preferred_at DESC NULLS LAST, created_at, id` sırasıyla okur. Bunların ilk `limit` tanesi açık kalır; geri kalanlara `locked_at = now()` verilir. Yeniden sığan bir oyun `locked_at = NULL` alır. Süren bir game jam'in yerindeki oyun açık kalır ve plandan yer almaz. Yani sıra şöyledir: önce sahibin seçtiği oyunlar (`preferred_at`, `keep_open` tarafından ayarlanır), sonra en eskiler. Bir şey değiştiyse `account_revision`'ı artırır. Bir kilidin değişip değişmediğini döndürür. Limit yoksa hiçbir şey kilitlenmez ve tüm kilitler kaldırılır. Bu sunucunun bilmediği bir plan için hiçbir şey değişmez. İstemcileri kesmez: bu `enforce_game_limit`'in işidir.

#### `purge_game`
Bir oyunun sakladığı her şeyi 1000'er satır (`kPurgeStep`), her adımı kendi başına, siler: tek ifadede büyük bir oyun hesabının satırını dakikalarca tutar, zamanında bitmeyeni baştan başlardı. Verilen süreye kadar devam eder ve bir şey kaldıysa false verir; giden gitmiştir, sonraki bir çağrı oradan devam eder. Sabit bir 38 tablolu listede (`kTables`) döner: `storage_files`, `storage_folders`, `room_logs`, `cheat_logs`, `rooms`, `room_templates`, `worlds`, `player_data`, `player_codes`, `mail_refusals`, `mail_links`, `players`, `realtime_changes`, `realtime_nodes`, `realtime_games`, `plugin_handlers`, `plugin_logs`, `plugins`, `loop_logs`, `loops`, `game_modules`, `game_auth_methods`, `game_tokens`, `content_versions`, `content_texts`, `content_config`, `content_settings`, `deploy_keys`, `data_leases`, `room_writes`, `game_mails`, `game_mail_accounts`, `mail_template_versions`, `mail_template_names`, `mail_looks`, `mail_code_designs`, `mail_templates`, `mail_images`; her birinden, oyundan bir şey kalmayana kadar siler (önce çocuk tablolar). Sonra `games.purged_at` değerini ayarlar ve true verir. Oyun kaydı ve kullanım sayaçları faturalar için kalır. Dosya satırları kaldırılır ve dosyalar Storage'ın çöp kutusuna gider; sonraki süpürme (sweep) baytları Kura'dan siler. 60 günlük beklemeden sonra `network/homes.cpp` tarafından çağrılır. Tablo adları `std::format` ile eklenir; bu yalnızca sabit listeden geldikleri için güvenlidir.

#### `refuse_stopped(database, game_id)`
Durdurulmuş bir oyuna yeni bir şey girmez: `ANSEKAI_GAME_STOPPED` ile tek bir sorgu. Boş sonuç devam et demektir (ya da böyle bir oyun yoktur, bunu çağıran daha önce sorar). Kilitli bir oyun 423 `game_locked`, hesabı askıda olan bir oyun, `refuse_held` gibi, `until` ile (süresizse null) 403 `account_suspended` verir. `auth::refuse_held` kullanan iletme kancasının kapsamadığı yollar içindir: `worlds/routes.cpp` (`upload_ticket`, `keep_upload`) ve `storage/routes.cpp` içindeki panel yüklemesi.

### `Ansekai/backend/src/games/limit.cpp` — oyun limitini bu sunucuda uygula

#### `enforce_game_limit`
`apply_game_limit`'i çağırır. Hiçbir şey değişmediyse döner. Aksi hâlde `stop_locked_games` çağırır: sahibin kilitli ve silinmemiş her oyunu için `loops::stop_game(id)` (döngülerini burada durdurur), sonra `players::follow_hold(database, owner_id)` çağırır (artık durdurulmuş oyunların istemcilerini keser, yeniden sığanlarınkini geri alır). Çağıranlar: `site.cpp` (hesap işi), `billing.cpp` (ödemeden gelen plan değişikliğinden sonra) ve `keep_open`, `delete_game` rotaları. Yan etkiler: veritabanı yazmaları, yalnızca bu node'daki döngülerin ve ağ istemcilerinin durdurulması. Diğer node'lar yeni `account_revision` sayesinde öğrenir.

### `Ansekai/backend/src/games/modules.cpp` — modül ayarları ve kimin neye sahip olduğu

#### Sabitler
`kModules` (7 ad: auth, data, realtime, plugins, storage, cache, content). `kSafeDeliveries` (`reliable`, `reliable_unordered`: kaybolan bir giriş ya da kayıt bir sonraki mesajla düzeltilemez). `kAuthMethods` (`email_password`, `google`, `guest`). `kSdks` (`web`, `native`, `godot`, `unity`, `unity-webgl`; Unreal sonra). `kEngineSdks` (`godot`, `unity`, `unity-webgl`: motor eklentileri her çağrıda adlarını söyler, bu yüzden sahip onları kapatabilir). `kModes` (`http`, `websocket`, `webtransport`, `tcp`, `udp`). `kEncryptions` (`chacha20_poly1305`, `aes_256_gcm`, `aes_128_gcm`, `aes_256_gcm_siv`, `aes_128_gcm_siv`, `aria_256_gcm`). `kKeyExchanges` (`tls`, `ml_kem_512`, `ml_kem_768`, `ml_kem_1024`). `kOwnedGame`: silinmemiş bir oyunun sahipliğini kontrol eden tek sorgu.

#### `owns_game` (özel)
Sahip, o silinmemiş oyuna sahipse true. Neredeyse her setter tarafından kullanılır.

#### `list_of` (özel)
Virgülle ayrılmış bir metni (`array_to_string(..., ',')`'in verdiği), boş parçaları atlayarak bir vektöre böler.

#### `array_of` (özel)
Bir vektörden `{a,b}` gibi bir Postgres dizi literali (array literal) oluşturur. **Kaçış (escaping) yapmaz**, bu yüzden değerler daha önce kontrol edilmelidir (SDK adları ve tarayıcı modları sabit listelerden gelir; Google id'lerini rota kontrol eder).

#### `module_config` (özel)
(oyun, modül) için bir `game_modules` satırını okur ve bir `ModuleConfig` oluşturur. `exclusive`, `exclusive_from <= now()` demektir, yani zamanı gelince kendiliğinden true olur. Satır yoksa varsayılanları döndürür: mod `http`, delivery `reliable`, encryption `chacha20_poly1305`, key exchange `tls`, limits `{"rules":[],"allow":[],"block":[]}`, settings `{}`, sdk_access true, exclusive false, zaman yok, varsayılan tarayıcı modları.

#### `known_module`
Ad `kModules` içindeyse true.

#### `http_only`
Yalnızca `content` için true: bunun için istemci soket açmaz. `players/routes.cpp` tarafından kullanılır.

#### `known_mode`
Mod `kModes` içindeyse true.

#### `allowed_mode(module, mode)`
Yalnızca `content` için `http`'ye izin verilir (cevabı etag ile önbelleğe alınır). Aksi hâlde mod bilinen bir mod olmalıdır ve `storage`, `tcp` veya `udp` kullanamaz (dosyalar akar ve paketler çağrıları taşır).

#### `known_encryption`, `known_key_exchange`
`kEncryptions` ve `kKeyExchanges` içinde üyelik kontrolleri.

#### `browser_modes_of(modes)`
TCP veya UDP modülleri için tarayıcı listesini kontrol eder: bir veya iki öğe, yalnızca `webtransport` ve `websocket`, tekrar yok. Onları sabit sırayla döndürür (önce webtransport, çünkü UDP'yi engelleyen bir ağda da WebSocket çalışır). Yanlışsa boş döndürür. Örnek: `{"websocket","webtransport"}` şunu verir: `{"webtransport","websocket"}`; `{"tcp"}` şunu verir: `{}`.

#### `allowed_delivery(module, delivery)`
Modül bilinen bir modül veya bir plugin anahtarı olmalı ve delivery `kSafeDeliveries` içinde olmalıdır.

#### `plugin_key`
Ad `plugin:<uuid>` gibi görünüyorsa true (önek artı tam 36 karakter, tireler 8, 13, 18, 23. konumlarda, diğer yerlerde hex). Yalnızca biçim kontrol edilir; veritabanına bakmaz. `players/routes.cpp` ve `plugins/routes.cpp` tarafından kullanılır.

#### `module_in_game`
Bilinen bir modül için true. Bir plugin anahtarı için, oyunda o uuid'li bir eklenti olup olmadığına ve onun `own_settings`'inin açık olup olmadığına bakar. `module.substr(7)` kullanır (`plugin:`'dan sonraki kısım).

#### `find_module`
`module_config`'in herkese açık sarmalayıcısı (wrapper). Çağıranlar: `plugins/routes.cpp` (bir eklentinin kendi ayarları), `cache/routes.cpp` (`cache` ayarları JSON'u).

#### `known_auth_method`
`kAuthMethods` içinde üyelik kontrolü.

#### `find_game`
Sahibin tek bir oyununu okur (`email_password`, `guest`, `google` için `game_auth_methods` ile join'lerle), sonra `players::token_settings`'ten token ayarlarını, hex olarak genel anahtarı ve her modülün ayarını okur. Böyle bir oyun yoksa `nullopt` döndürür. Panel rotasının yanında, `data/routes.cpp`, `storage/routes.cpp`, `realtime/routes.cpp`, `cache/routes.cpp`, `plugins/routes.cpp`, `loops/loops.cpp`, `rooms/routes.cpp`, `worlds/routes.cpp`, `content/routes.cpp`, `metrics/metrics.cpp`, `billing/billing.cpp`, `usage/usage.cpp`, `auth/deploy_keys.cpp` içinde ve bu modülün `player_list` ile `player_action` fonksiyonlarında "bu sahip bu oyuna sahip mi" kontrolü olarak çalışır. Basit bir kontrol için oldukça ağırdır (yaklaşık 9 sorgu).

#### `set_module`
`game_modules` içinde bir satırı upsert eder. Sahip oyuna sahip değilse false döndürür. `exclusive_in`: negatif = kapat (`exclusive_from` NULL olur), bir sayı = o kadar saniye sonra aç, boş = koru. Boş `browser_modes` mevcut olanları korur (`COALESCE`). Değerleri kontrol etmez: rota eder.

#### `set_module_limits`
Yalnızca `limits` JSON sütununu upsert eder (`::jsonb` cast). Rota politikayı zaten kontrol etmiştir.

#### `known_sdk`, `engine_sdk`
`kSdks` ve `kEngineSdks` içinde üyelik kontrolleri.

#### `set_sdks`
`games.sdks`'i günceller. Bir satırın değişip değişmediğini döndürür (`RETURNING id`). `owns_game` çağrısı yok: `WHERE` içinde sahip ve silinmemiş koşulu var.

#### `set_module_settings`
`owns_game`'den sonra bir modülün `settings` JSON'unu upsert eder (`::jsonb` cast). Sahip oyuna sahip değilse false döndürür. `src/games` içinde çağrılmaz; çağıranlar `data/routes.cpp`, `realtime/routes.cpp`, `storage/routes.cpp` ve `cache/routes.cpp` içindeki ayar rotalarıdır.

#### `set_token_settings`
Sahiplik kontrolünden sonra `players::set_token_settings`'e yönlendirir (token türü ve gün sayısı).

#### `set_guest_days`
Sahiplik kontrolünden sonra `players::set_guest_days`'e yönlendirir.

#### `count_idle_guests`
Sahiplik kontrolünden sonra `players::count_idle_guests`'e yönlendirir. Oyun sahibin değilse `nullopt` döndürür.

#### `set_google_clients`
Dizi literalini elle oluşturur (`array_of` ile aynı) ve `game_auth_methods`'in `google` satırını upsert eder. Yeni bir satırda `enabled` false'tur; çakışmada yalnızca `client_ids`'i değiştirir.

#### `set_auth_method`
Bir yöntem için `enabled`'ı upsert eder.

### `Ansekai/backend/src/games/routes.cpp` — HTTP rotaları

#### Sabitler
Aşağıdaki tabloya bakın.

#### `game_json`
Bir oyunun liste girdisi: `id`, `name`, `createdAt`, `region`, `pending` (state `pending`), `locked`, `down`. `down`, oyun remote olduğunda ve gossip home'unu kaybettiğinde true'dur (`homes::down`), bu yüzden sayfaları bekler.

#### `text_field(body, name)`
Bir JSON nesnesinin string alanı; yoksa veya string değilse `""`.

#### `clean_name`
Baştaki ve sondaki boşlukları kırpar. Sonuç boşsa veya herhangi bir kontrol karakteri (32'nin altı veya 127) varsa `""` döndürür.

#### `list` (GET `/api/games`)
Kullanıcı yoksa 401 `not_signed_in`. Aksi hâlde `{games: [...]}`.

#### `tell_security_change`
Oyun adını okur ve verilen değerlerle sahibe e-posta gönderir (`mail::templates::kSecurityChanged`). Token, misafir temizliği, Google istemcileri veya auth yöntemi ayarları değiştiğinde kullanılır.

#### `create` (POST `/api/games`)
Gövde `{name, region, jam}`, `jam` bir game jam'in kısa adıdır ya da yoktur. Hatalar: 400 `invalid_request`, 401, 400 `invalid_name` (boş veya 60'tan uzun), `homes::place`'in verdiği her şey (o bölgede sunucu yok; hiçbiri yeni oyun kabul etmiyorsa 409 `region_closed` ya da `new_games_closed`), 409 `name_taken`, 403 `game_limit`, 404 `unknown_jam`, 409 `jam_place_taken`. Başarı: bir transaction açar, `create_game`'i çağırır, `homes::hold` ile sunucunun hâlâ yeni oyun kabul edip etmediğini sorar (sunucu, oyun hesabını beklemeden önce seçilmişti; etmiyorsa başka biri seçilir), `home`, `region`, `state` yazar (home başka bir node ise `pending`, değilse `ready`), commit eder (böylece hesap kilidi uzak çağrıdan önce serbest kalır), sonra remote bir home için `homes::open_remote`'u çağırır. `open_remote` bir `std::optional<Response>` döndürür: boş, işin başarılı olduğu anlamına gelir (o zaman ayrıca veritabanında satırı `ready` yapar), bir değer ise başarısız olduğu anlamına gelir. Yani başarılıysa cevap `ready` der (201). Başarısızsa durum satırda ve cevapta `pending` kalır (202); main bir süre yeniden dener ve home hiç gelmezse oyunu bırakır (`homes.hpp` içindeki yorum). `kGameCreated` e-postasını gönderir.

#### `detail` (GET `/api/game?id=`)
Tam oyunu döndürür: modüller (`auth` olanın ayrıca `type`, `days`, `publicKey` içeren bir `token` bloğu vardır), `authMethods` (`emailPassword`, `guest`, `guestDays`, `google`, `googleClients`), `sdks`, `apiKey`, `region`, `locked`. Ek sorgular `region` ve `locked`'ı okur. 404 `game_not_found`.

#### `keep_open` (POST `/api/games/keep`)
(Üstündeki yorum bloğu delete hakkındadır; bu bir artıktır.) Gövde `{gameId}`. Sahip, kilitli bir oyunun açık kalmasını seçer: `preferred_at = now()` ayarlar, sonra `enforce_game_limit` çağırır; böylece son açık oyun kilitlenir. Hold `suspended` ise 403 `account_suspended`. Oyun sahibin değilse, silinmişse veya kilitli değilse (ya da id bir uuid değilse) 404 `game_not_found`.

#### `delete_game` (POST `/api/game/delete`)
Gövde `{gameId, name}`; ad eşleşmelidir (400 `name_mismatch`). Yumuşak silme (soft delete): `deleted_at = now()`, ve `home_stopped` yerel için true, remote için false. Remote: `homes::stop_remote`. Yerel: `loops::stop_game`, `players::stop_clients`, `cache::drop_game`, `game_mail::forget_logins` (mail hesaplarının parolaları hemen gider). Sonra oyun nerede yaşadıysa yaşasın, main bizdeki adresini `game_mail::post::release_name` ile bırakır: o adresten kimse mail almadıysa isim hemen boşalır, aldıysa 90 gün bekler. İçinde olduğu game jam'in yeri yeniden boşalır. Sonra `enforce_game_limit` (bir yer açıldı, en eski kilitli oyun bırakılır), `kGameDeleted` e-postası, `{deletedAt, purgeAt}` cevabı. Oyuncular, veri ve dosyalar 60 gün sonra gider (`purge_game` ile); kayıt ve kullanım kalır.

#### `change_module` (POST `/api/game/module`)
Gövde: `gameId`, `module`, `mode`, `delivery`, `encryption`, `keyExchange`, isteğe bağlı `sdkAccess` (bool), `exclusive` (bool), `exclusiveIn` (tam sayı saniye, 0 ile 30 gün), `browser` (dizi). Kontroller sırasıyla: modül (bilinen veya oyunda bulunan bir plugin anahtarı), mod, delivery, encryption, key exchange, sonra isteğe bağlılar; 400 kodları `invalid_module`, `invalid_mode`, `invalid_delivery`, `invalid_encryption`, `invalid_key_exchange`, `invalid_sdk_access`, `invalid_exclusive`, `invalid_exclusive_in`, `invalid_browser`. `exclusive:false` -1 verir (kapalı); `exclusiveIn` olmadan `exclusive:true` 0 verir (hemen). `sdkAccess` eksikse true demektir (bu, onu atlayan her kayıtta true'ya sıfırlar). Sonra `set_module`; 404 `game_not_found`.

#### `change_limits` (POST `/api/game/limits`)
Gövde `{gameId, module, limits}`. `limits`, `limits::parse_policy`'den geçmelidir, yoksa 400 `invalid_limits`. `limits->dump()` değerini saklar.

#### `player_list` (GET `/api/game/players?id=&search=&page=`)
Sahiplik `find_game` ile. `search` en çok 254 karakter, `page` 1 ile 1.000.000 arası, yoksa 400 `invalid_request`. `players::list_players`'ı offset ve sayfa başına 25 ile çağırır. Her satır: `id`, `email` (misafirler için null), `guest`, `google`, `verified` (e-postasını kanıtladı), `createdAt`, `lastSignInAt`, `activeSessions`. Ayrıca `total`, `page`, `perPage`, `stats {players, signedIn, newThisWeek}`.

#### `player_action`
Dört oyuncu eyleminin ortak kontrolleri: JSON gövdesi, kullanıcı, sahip olunan `gameId` (404 `game_not_found`), uuid olan `playerId` ve `run` callback'inin true döndürmesi (yoksa 404 `player_not_found`). Cevap `{}`.

#### `change_player_email` (POST `/api/game/player/email`)
Posta kutusunu kaybeden ya da adresini yanlış yazan bir oyuncuyu başka bir adrese koyar. Önce e-posta normalleştirilir (400 `invalid_email`), sonra `players::set_email` ile `player_action`. Yeni adresi kimse kanıtlamamıştır ve oyuncunun bütün oturumları kapanır. Oyunun başka bir oyuncusundaysa 409 `email_taken`. Sahip zaten her parolayı koyabilir, yani bu bir hesap üzerinde yeni bir güç vermez.

#### `change_player_password` (POST `/api/game/player/reset-password`)
Parola uzunluğunu (8 ile 128, yoksa 400 `invalid_password`) auth kontrollerinden *önce* kontrol eder, sonra `player_action`'ı `players::reset_password` ile çağırır. Diğer iki oyuncu rotası (`players::delete_player` ile `/player/delete`, `players::reset_sessions` ile `/player/reset-sessions`) `add_routes` içindeki lambdalardır.

#### `change_tokens` (POST `/api/game/tokens`)
Gövde `{gameId, type, days}`. `players::known_token_type`, gün sayısı 0 ile 3650 arası tam sayı, yoksa 400 `invalid_token_settings`. Sahibe e-posta gönderir.

#### `guest_days_valid`
0 (kapalı) veya 30 ile 3650. Kısa bir süre, yalnızca ara vermiş oyuncuları silerdi.

#### `change_guest_cleanup` (POST `/api/game/guest-cleanup`)
Gövde `{gameId, days}`. 400 `invalid_guest_days`. Sahibe e-posta gönderir.

#### `idle_guests` (GET `/api/game/idle-guests?id=&days=`)
Bir temizliğin şimdi sileceği misafirleri sayar (days tam sayı, geçerli ve 0 olmayan olmalı, yoksa 400 `invalid_guest_days`; oyun sahibin değilse 404 `game_not_found`). Sonuç `{guests: n}`. Panel bunu temizliği açmadan önce gösterir.

#### `google_client_valid`
Id `.apps.googleusercontent.com` ile bitmeli, öncesinde bir şey olmalı, en çok 200 karakter olmalı ve yalnızca harf, rakam, `-`, `.`, `_` kullanmalıdır. Bu önemlidir, çünkü metin bir Postgres dizi literaline kaçışsız girer.

#### `change_google_clients` (POST `/api/game/google-clients`)
Gövde `{gameId, clientIds}`; en çok 10 geçerli id'den oluşan bir dizi, tekrarlar kaldırılır. 400 `invalid_google_clients`. Sahibe e-posta gönderir.

#### `change_auth_method` (POST `/api/game/auth-method`)
Gövde `{gameId, method, enabled}`. 400 `invalid_method`. Sahibe e-posta gönderir.

#### `change_sdks` (POST `/api/game/sdks`)
Gövde `{gameId, sdks}`; her biri bilinen bir SDK olmalı; tekrarlar kaldırılır. 400 `invalid_sdks`. `{sdks}` cevabı verir. E-posta yok.

#### `set_plan` (POST `/api/plan`)
Gövde `{plan}`. Kontrol sırası: `auth::sellable_plan` (400 `invalid_plan`, var olup satılmayan bir plan için de), `auth::everyone_unlimited` (403 `plans_off`), `billing::subscribed` (409 `subscription_active`: Paddle değiştirir), daha pahalı bir plan (402 `payment_required`: ödeme sayfasında satın alınır; burada yalnızca aynı veya daha ucuz plana geçilir), sonra `change_plan` (400 `invalid_plan`, 409 `too_many_games` veya `too_much_data`). Başarıdan sonra: `loops::apply_plan`, `billing::refresh_limits`, `homes::push_user`, `kPlanChanged` e-postası. `enforce_game_limit`'i kendisi çağırmaz (oyun sayısının sığdığı kontrol edildi, bu yüzden kilitlenecek bir şey yok).

#### `module_json` (herkese açık)
Bir modülün JSON'unu oluşturur: `mode`, `delivery`, `encryption`, `keyExchange`, `sdkAccess`, `exclusive`, `exclusiveFrom` (boşsa null), `browser`, `limits` ve `settings` (ayrıştırılmış JSON). `json::parse` no-throw bayrağı olmadan çağrılır: kayıtlı bozuk bir JSON exception fırlatır.

#### `add_routes` (herkese açık)
Şunları kaydeder: GET `/api/games`, POST `/api/games`, POST `/api/games/keep`, GET `/api/game`, GET `/api/game/players`, POST `/api/game/module`, `/api/game/delete`, `/api/game/sdks`, `/api/game/limits`, `/api/game/player/delete`, `/api/game/player/reset-sessions`, `/api/game/player/email`, `/api/game/player/reset-password`, `/api/game/tokens`, `/api/game/guest-cleanup`, GET `/api/game/idle-guests`, POST `/api/game/auth-method`, `/api/game/google-clients`, `/api/plan`. Hepsi `RouteMode::Blocking`.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxNameSize` | 60 | En uzun oyun adı |
| `kMaxTokenDays` | 3650 | Gün olarak en uzun token ömrü |
| `kMinGuestDays` / `kMaxGuestDays` | 30 / 3650 | Misafir temizliği aralığı (0 = kapalı) |
| `kPlayersPerPage` | 25 | Oyuncu listesinin sayfa boyutu |
| `kMinPlayerPassword` / `kMaxPlayerPassword` | 8 / 128 | Sahip bir parolayı sıfırlarken parola uzunluğu |
| `kMaxGoogleClients` | 10 | Oyun başına Google OAuth istemcisi |
| `kMaxGoogleClientSize` | 200 | En uzun Google istemci id'si |
| `kGoogleClientEnd` | `.apps.googleusercontent.com` | Bir istemci id'sinin zorunlu sonu |
| `kMaxPlayerPage` | 1,000,000 | En yüksek sayfa numarası |
| `kMaxSearchSize` | 254 | En uzun oyuncu arama metni |
| `kMaxExclusiveDelay` | 30 gün (saniye olarak) | "Only this connection" için en uzun gecikme |
| delete wait | 60 gün (SQL içinde) | Silmeden purge'e kadar geçen süre |
| `kModules` | auth, data, realtime, plugins, storage, cache, content | Modül adları |
| `kSdks` | web, native, godot, unity, unity-webgl | Bir oyunun açabileceği SDK'lar |
| `kModes` | http, websocket, webtransport, tcp, udp | Bağlantı modları |
| `kSafeDeliveries` | reliable, reliable_unordered | Bir modülün isteyebileceği tek teslim türleri |
| `kEncryptions` / `kKeyExchanges` | yukarıya bakın | İzin verilen kripto adları |
| `kTables` (`purge_game` içinde) | 38 tablo | Bir purge'ün sildikleri |
| `kPurgeStep` | 1000 | Bir purge'ün tek ifadesinin sildiği satır |

## Isıran şeyler

- `locked_game_count`, kullanıcı satırında `FOR UPDATE` alır. Yalnızca bir `Transaction` içinde çağırın ve transaction'ı kısa tutun. `create` rotası bir dış transaction ve iç içe `create_game` transaction'ı tutar; `Transaction` (`db/database.cpp` içinde) güvenle iç içe geçer: dış olan `BEGIN` gönderir, iç olan `SAVEPOINT` kullanır. Satır kilidi dış commit'e kadar sürer. `create_game` erken dönerse (`LimitReached`), savepoint'i geri alınır ve rota döner, böylece dış olan da geri alınır.
- Kilit sırası: `apply_game_limit`, `preferred_at DESC NULLS LAST, created_at, id` ile sıralar. Bunu değiştirmek hangi oyunların duracağını değiştirir.
- `array_of` ve `set_google_clients` kaçış yapmaz. Her zaman önce doğrulayın (`google_client_valid`, `known_sdk`, `browser_modes_of`).
- `purge_game` tablo sırası önemlidir (önce çocuklar) ve `game_id` taşıyan yeni bir tablo `kTables`'a eklenmelidir, yoksa satırları sonsuza kadar kalır. `e2e/worlds.py` içindeki `test_room_worlds`, `game_id` taşıyan her tabloya bakar; ne burada ne de kendi kullanım tabloları listesinde olan bir tablo için başarısız olur.
- `change_plan` oyunlar için `>` kullanır ama `apply_game_limit` `>=` tarzı bir indeks kullanır; ikisi de "limite kadar sorun yok" anlamına gelir.
- `enforce_game_limit` istemcileri yalnızca bu node'da keser. `apply_game_limit` tek başına hiçbir şeyi durdurmaz.
- `change_module`, gövde `sdkAccess`'i atlarsa onu true'ya sıfırlar.
- `set_plan` ve `create`, çağıranın mesaj kodlarına dayanır; panel bu string'lerle eşleşir, bu yüzden bir kodu yeniden adlandırmak paneli bozar.
- `find_game` pahalıdır (çok sorgu); yalnızca sahiplik kontrolü için sık çalışan bir yolda (hot path) kullanmayın.
- Migration'lar yalnızca eklemelidir (append-only): yazılmış birini asla düzenlemeyin; buradaki bir sütun değişirse sonraki numarayı ekleyin.
- `keep_open` yorum bloğu keep'i değil, delete'i anlatır.

## Nasıl değiştirilir

1. **Bir modül ekleme (örneğin "chat"):** adını `modules.cpp` içindeki `kModules`'a ekleyin; `modules.hpp` içindeki `GameDetail`'e bir `ModuleConfig chat;` alanı ekleyin; `find_game` içinde doldurun; `routes.cpp` içindeki `detail`'e `{"chat", module_json(game->chat)}` ekleyin; kısıtlamaları varsa `allowed_mode`'u kontrol edin; yalnızca yeni bir sütun gerekiyorsa migration ekleyin (`game_modules` tablosu `module` metniyle anahtarlanır).
2. **Bir SDK ekleme:** `kSdks`'e ekleyin (ve adını gönderen bir motor eklentisiyse `kEngineSdks`'e de). `engine_sdk`'nin kullanıldığı `players/routes.cpp`'yi kontrol edin.
3. **Yeni bir encryption veya key exchange ekleme:** adı `kEncryptions` veya `kKeyExchanges`'e ekleyin; gerçek destek önce transport kodunda bulunmalıdır, çünkü bu liste yalnızca panelin neyi kaydedebileceğini sınırlar.
4. **Oyun başına yeni bir tablo ekleme:** `purge_game` içindeki `kTables`'a, bağlı olduğu tablolardan önce ekleyin.
5. **Yeni bir panel rotası ekleme:** `routes.cpp`'nin anonim namespace'inde `change_sdks`'i izleyen bir işleyici yazın (JSON kontrolü, `request_user`, doğrulama, `user->id` ile bir setter çağrısı), setter'ı `modules.cpp` içinde `owns_game` ile başlayarak yazın ve `add_routes` içinde kaydedin.
