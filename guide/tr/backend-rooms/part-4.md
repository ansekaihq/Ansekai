# backend-rooms — bölüm 4: routes.cpp, sync.cpp, watch.cpp (HTTP rotaları, hile korumalı nesne eşitleme, değişiklik izleme)

## Bu bölüm nedir

Bu bölüm, `Ansekai/backend/src/rooms/` içindeki üç dosyayı kapsar. Birlikte rooms özelliğinin "dış kenarını" ve iki yardımcısını oluştururlar.

Önce birkaç kelime. **Ansekai** oyun backend'idir (projenin tamamı). **Game** (oyun), onun üzerinde çalışan tek bir müşteri oyunudur. **Room** (oda), bir oyunun canlı bir oturumudur (örneğin 8 oyunculu bir maç). **Template** (şablon), bir odanın tarifidir: bir Luau betiği (Luau, projenin kullandığı küçük betik dilidir; **Kumi** ise bu tür betikleri görsel olarak yapma yoludur, "graph" olarak kaydedilir) ile tick hızı ve en fazla oyuncu gibi sayılar. **Tick**, bir odanın döngüsünün tek adımıdır; **tick rate** (tick hızı) saniyedeki adım sayısıdır. **Plugin** (eklenti), sunucuda çalışan müşteri Luau kodudur. **main**, veritabanını tutan merkez sunucudur; **node**, başka bir bölgedeki ek sunucudur; bir oyunun **home**'u (ana sunucusu) o oyunun verisini tutan sunucudur. **World** (dünya), Unity/Godot'tan dışa aktarılmış bir seviyedir (duvarlar, kapılar, toplar) ve sunucu bunun üzerinde fizik çalıştırabilir. **Sync** (eşitleme), nesnelerin her istemcide aynı görünmesini sağlayan özelliktir. **Tsunagi**, HTTP sunucusunun altındaki io_uring ağ motorudur.

1. `routes.cpp` rooms'un HTTP tarafını tutar. İki rota grubu vardır: **panel** rotaları (bir oyun sahibi için web sitesindeki yönetim sekmesi: odaları listele, şablon oluştur/kaydet/yayınla/geri al/sil, oda aç ve kapat, bölge seç, hile raporlarını gör) ve **client** (istemci) rotaları (oyun SDK'sının çağırdığı şeyler: bir odaya katıl, hangi odada olduğumu sor, eşleştirme sırasına gir, iptal et, oluştur, listele, bölgeleri listele). Girdiyi doğrular, veritabanını okur ve yazar, gerçek işi yapan `rooms.cpp` (`open`, `join`, `close`, `describe`) ve `matching.cpp` içindeki fonksiyonları çağırır.
2. `sync.cpp`, `Sync` sınıfıdır: tek bir odanın nesne eşitleme motoru. Oyuncular nesne üretir (bir karakter, bir top) ve hareketlerini gönderir. Sunucu bu hareketlere güvenmez; her prefab'ın ne kadar büyük ve hızlı olduğunu istemci değil odanın şablonu söyler. Her hareketi hız, ışınlanma, duvardan geçme, duvarın içinde durma ve havada süzülme açısından denetler; bir kural bozulursa düzeltme (correction) gönderir. Ayrıca dünyanın "sunucu nesnelerini" (bir top, bir kapı) kendilerine dokunan oyuncuya verir ve geri alır. Her oyuncunun aldığı snapshot paketlerini oluşturur.
3. `watch.cpp` küçük bir itme (push) servisidir. Bir oyunun verisinin kopyalarını tutan sunucular (Realtime Database yolları, Player Data, Cache anahtarları) "bu konunun bir kopyasını tutuyorum" der. Home bu veriyi değiştirdiğinde `watch` değişiklikleri toplar ve bu sunuculara her 20 ms'de bir gönderir; sunucuların sürekli sormasına gerek kalmaz.

## Baştan sona nasıl çalışır

Panel akışı (oyun sahibi bir şablonu düzenler):

```
browser panel -> POST /api/game/rooms/templates/save   -> panel_save   (DB: room_templates)
              -> POST /api/game/rooms/templates/publish -> panel_publish -> put_live
                      compile Luau, dry-run in a Draft room, copy source into room_template_versions,
                      set live_version
              -> POST /api/game/rooms/open  -> panel_open -> rooms::open (rooms.cpp)
```

İstemci akışı (oyun SDK'sı):

```
SDK -> POST /api/rooms/<name> -> http_call -> request_access (key) -> check_gate
    -> rooms::client_call (also called by the players module for its own channel)
    -> session_player (token must be signed in)
    -> join_room / match_room / match_state / create_room / list_rooms / room_regions
```

Sync akışı (çalışan tek bir odanın içinde, `rooms.cpp` tarafından, oda kilidi altında yürütülür):

```
sync.spawn / sync.move   (from client messages)  -> stored, moves wait in object.waiting
every tick: Sync::step -> check each waiting move -> accept or report + correction
                       -> world physics step -> give/take_back objects of the world
            Sync::view per player -> spawned / despawned / snapshot packets
            Sync::sent            -> clears "changed" flags
```

Watch akışı:

```
data/cache/realtime code changes a value -> watch::changed / data_changed / cache_changed
      -> tell(): put the change in member.waiting for every member whose topic matches
watch::run (every 20 ms): take all waiting changes -> each member on a thread of its own -> network::call(member, "/api/network/rooms/changed")
member reads again -> network.cpp calls watch::want (renews the topic for 30 s) and watch::stamp
```

## Dosyalar

### `Ansekai/backend/src/rooms/routes.cpp` — rooms'un HTTP rotaları: sahipler için panel, oyuncular için istemci çağrıları

Bu dosya tek büyük bir çeviri birimidir (translation unit). Yardımcıların çoğu anonim bir namespace içinde durur (dosyaya özel). Tek herkese açık semboller `ansekai::rooms::client_call` ve `ansekai::rooms::add_routes`'tur. Her rota `RouteMode::Blocking` olarak kaydedilir (istemci rotaları `players::add_client_route` üzerinden, bu fonksiyon ayrıca CORS ve bir OPTIONS ön kontrol (preflight) rotası ekler); yani işleyici veritabanında bekleyebilir (ağ döngüsünde değil, bir worker thread üzerinde çalışır). Veritabanı erişimi `ansekai::db::thread_connection()` ile yapılır, yani geçerli thread'in bağlantısıyla.

Hata yanıtları `error_response(status, code)` kullanır: code, panelin ve SDK'nın okuduğu `game_not_found` gibi kısa bir metindir.

#### Üstteki sabitler

- `kMaxSourceSize` = 64 KiB: bir şablonun sahip olabileceği en büyük kod.
- `kMaxNameSize` = 64: en uzun şablon adı.
- `kMaxTemplatesInGame` = 50: oyun başına şablon sayısı.
- `kKeptVersions` = 30: yayınlanmış kaç sürümün saklandığı (daha eskileri yayın sırasında silinir).
- `kRecentRooms` = 20: panel listesinin gösterdiği kapanmış oda sayısı.
- `kMaxSyncObjects` = 64 KiB: bir şablonun eşitlenen prefab'ları hakkında söylediklerinin metni.

#### `class Draft` (`ansekai::plugins::RoomLink` sınıfından türer)

Sahte bir oda. `RoomLink`, Luau kodunun odasıyla konuşmak için kullandığı arayüzdür (`ansekai.room.*`). Bir şablon yayınlanırken sunucu kodu bir kez yükleyip en azından hatasız yüklendiğine bakar. Gerçek hiçbir şeye dokunulmamalıdır, bu yüzden `Draft` her şeye boş değerlerle cevap verir: `room_id` "" döner, `room_data` "null" döner, `room_players` boş liste döner, `room_send` ve `room_kick` false döner, `room_broadcast` ve `room_close` hiçbir şey yapmaz, `room_time` 0 döner, `room_ping` değer döndürmez. Yalnızca `room_history` gerçek bir `History` nesnesi döndürür (kapasite 1, üye `history_`), böylece yükleme anında `ansekai.history` kullanan kod gerçek bir odadaki gibi çalışır. Yalnızca `put_live` tarafından kullanılır.

#### `text_field(body, name)`

Bir JSON nesnesinden metin alanını okur. Alan yoksa veya metin değilse boş metin döner. Asla hata fırlatmaz. Örnek: `{"name": 5}` "" verir.

#### `plan_of(database, game_id)`

Oyunun sahibinin planını bulur (`games` ve `users` birleşimi) ve `ansekai::auth::find_plan` içinden gelen `Plan` struct'ını döndürür. `find_plan` sonucunu doğrudan, sorgunun sonucunu da `.front()` ile kullanır; yani oyunun ve geçerli bir plan adının var olduğunu varsayar (belirsiz: koruma yok; kaybolmuş bir oyun çökmeye/hataya yol açar). Çağıranlar oyunu her zaman daha önce denetlemiştir.

#### `panel_game(request, game_id)`

Panelin erişim denetimi. İstekten giriş yapmış kullanıcıyı alır (`auth::request_user`), id'nin UUID'ye benzediğini denetler ve oyunun o kullanıcıya ait olduğunu denetler (`games::find_game`). Oyun id'sini veya hiçbir şey döndürür. Hiçbir şey döndürdüğünde tüm panel rotaları 404 `game_not_found` yanıtlar (böylece yabancı biri oyunun var olup olmadığını anlayamaz).

#### `plan_json(plan)`

Panel için plandan `{maxTickRate, maxRooms}` üretir.

#### `code_error(message)`

Luau derleme veya yükleme hataları için 400 yanıtı `{"error":"code_error","message":...}` üretir; böylece panel mesajı yazara gösterebilir.

#### `ANSEKAI_TEMPLATE_COLUMNS` ve `ANSEKAI_TIME(column)` makroları

`ANSEKAI_TEMPLATE_COLUMNS`, `template_json`'un okuduğu `room_templates` tablosunun 15 sütununu sabit sırada içeren bir metindir (id, name, tick_rate, max_players, empty_close, lifetime, live_version, ISO UTC metni olarak updated_at, mode, delivery, encryption, key_exchange, match_size, match_wait, players_open). `template_json` bu sıraya bağlıdır. `ANSEKAI_TIME(column)` bir sütunu `to_char(... AT TIME ZONE 'UTC', 'YYYY-MM-DD"T"HH24:MI:SS"Z"')` ile sarar; böylece zamanlar veritabanından ISO metni olarak çıkar.

#### `template_json(row)`

Bu sütunların bir satırını JSON'a çevirir: id, name, tickRate, maxPlayers, emptyClose (boşsa null), lifetime, liveVersion (hiç yayınlanmadıysa null), updatedAt, bir `connection` nesnesi (mode, delivery, encryption, keyExchange), matchSize, matchWait, playersOpen. `std::stoi` kullanır, yani sayı olmayan bir değer hata fırlatır; sayı olması veritabanı tarafından garanti edilir.

#### `room_json(row)`

Bir oda satırının JSON'u: id, template, node, region, tickRate, players, createdAt, closesAt, closedAt (açıkken null), closeReason (açıkken null). Sütun sırası `panel_list` içindeki `kRoomColumns` ile sabitlenmiştir.

#### `struct Settings`

Bir şablonun varsayılanlı sayıları: tick_rate 8, max_players 16, empty_close (isteğe bağlı, yok), lifetime `kDefaultLifetimeSeconds` (1 saat), bir `Connection`, match_size 2, match_wait 10, players_open false. Kaydetme sırasında önce saklanan değerlerle doldurulur, böylece istekte eksik olan alanlar değerlerini korur.

#### `read_connection(body, connection)`

İsteğe bağlı `connection` nesnesini ("oyuncular odalara nasıl ulaşır") okur. Yoksa hata döndürmez ve hiçbir şeyi değiştirmez. Varsa ama nesne değilse: 400 `invalid_connection`. `mode`, `delivery`, `encryption`, `keyExchange` alanlarını alır; her biri varsayılan olarak mevcut değeri kullanır. İzin verilen mode: websocket, webtransport, tcp, udp. İzin verilen delivery: reliable, reliable_unordered, sequenced, unreliable. Encryption ve key exchange `games::known_encryption` ve `games::known_key_exchange` ile denetlenir. Hatalar: `invalid_mode`, `invalid_delivery`, `invalid_encryption`, `invalid_key_exchange`. Başarıda dört değeri `Connection` içine yazar. `std::optional<Response>` döndürür: bir değer "bu hatayla dur" demektir.

#### `read_settings(body, plan, settings)`

Sayı alanlarını okur ve her birini doğrular (yalnızca tam sayı JSON sayıları geçerlidir; diğer türler "verilmemiş" sayılır):

- `tickRate`: `rooms::kTickRates` içinde olmalı (yoksa 400 `invalid_tick_rate`) ve `plan.max_room_tick_rate` değerini aşmamalı (yoksa 403 `tick_rate_over_plan`).
- `maxPlayers`: 1 ile `kMaxPlayers` (1000) arası, yoksa `invalid_max_players`.
- `emptyClose`: anahtar varsa null onu temizler; aksi halde 1 ile `kMaxLifetimeSeconds` (24 saat) arası, yoksa `invalid_empty_close`. Tam sayı olmayan, null olmayan bir değerin de başarısız olduğuna dikkat.
- `lifetime`: 10 ile `kMaxLifetimeSeconds` arası, yoksa `invalid_lifetime`.
- `matchSize`: 1 ile `kMaxPlayers` arası, yoksa `invalid_match_size`.
- `matchWait`: 0 ile 600 saniye arası, yoksa `invalid_match_wait`.
- `playersOpen`: boolean olmalı, yoksa `invalid_players_open`.

Sonra `read_connection` çağrılır. İlk hatayı veya hiçbirini döndürür.

#### `optional_text(value)`

İsteğe bağlı bir int'i isteğe bağlı bir metne çevirir, SQL parametreleri için (boşsa null).

#### `panel_list(request)` — GET `/api/game/rooms`

Sorgu `id` = oyun id'si. Tüm rooms sekmesini tek bir JSON olarak döndürür: `templates` (hepsi, ada göre), `open` (açık odalar, en yeni önce), `recent` (kapanan son `kRecentRooms` oda), `logs` (`logs::recent(database, "room", game)` sonucundan, `name` alanı `template` olarak yeniden adlandırılmış), `tickRates`, `regions` (`rooms::regions_of` sonucundan), `plan` ve `usage` içinden iki fiyat: `dollarsPerMegabyteMinute` ve `dollarsPerMillionTicks`. Salt okunurdur.

#### `panel_cheats(request)` — GET `/api/game/rooms/cheats`

Oyunun hile raporlarını döndürür. "cheat" türündeki her log satırı bir JSON mesajı taşır (`Sync` bir kuralın bozulduğunu bildirdiğinde oda kodu tarafından yazılır). Metin türünde `player` alanı olan bir nesne olmayan satırlar atlanır. Her rapora `template` ve `at` eklenir. Oyuncu id'lerini toplar ve yalnızca paneldeki bir kişi için (`Authorization` başlığı yok ve bir node üzerinde main'in ticket'ında `person` true; deploy anahtarı veya program token'ı değil) `players` tablosundan e-postaları arar ve id'den e-postaya (misafirler için null) bir `players` haritası döndürür. Kod yorumundaki sebep: e-posta, bir CI aracının ihtiyaç duymadığı kişisel veridir. Id'ler bir Postgres dizi değişmezine `{id,id}` konur; yalnızca `is_uuid` denetiminden geçen id'ler eklenir, dolayısıyla enjeksiyon olmaz.

#### `panel_detail(request)` — GET `/api/game/room-template`

Sorgu `id` (oyun) ve `templateId`. Oyun veya şablon bulunamazsa 404 `template_not_found`. Tek bir şablonu döndürür: `source`, Kumi `graph` (`kumi::graph_json` ile), `savedIsLive` (kayıtlı kaynak, canlı sürümün kaynağına eşitse true; CLI gibi araçların yalnızca değişeni yayınlamasını sağlar), `versions` listesi (version, createdAt, kumi = graph'ı var mı), bağlı `world` (id, name, version, liveVersion veya null), `kickSuspicion`, `interestRadius`, `syncObjects`, ayrıca `tickRates` ve `plan`. Dünyanın `liveVersion` değeri, canlı şablon sürümünün açıldığı dünya sürümüdür; daha yeni bir dünya sürümü odalara ancak sonraki yayınla ulaşır.

#### `struct PanelCall`

Ayrıştırılmış `body`'yi, denetlenmiş `game` id'sini ve denetlenmiş `item`'ı (şablon id'si) tutar.

#### `read_call(request, call, needs_template)`

Her POST panel rotasının ortak başlangıcı. JSON gövdeyi ayrıştırır (hata fırlatmadan: `parse(..., nullptr, false)`), JSON içerik türünü (`auth::is_json`) ve bir nesne olmasını ister, yoksa 400 `invalid_request`. `gameId`'yi `panel_game` ile denetler (404 `game_not_found`). `needs_template` true ise `templateId`'nin bir UUID olduğunu ve oyuna ait olduğunu denetler (404 `template_not_found`). Döndürülecek bir hata yanıtı veya başarıda hiçbir şey döndürür.

#### `panel_create(request)` — POST `/api/game/rooms/templates/create`

Bir şablon oluşturur. Denetimler: ad uzunluğu en fazla 64 ve `data::valid_key(name)` (yoksa 400 `invalid_name`); kaynak en fazla 64 KiB (413 `source_too_large`); Kumi graph geçerli (`kumi::read_graph`, yoksa 400 `invalid_graph`). Varsayılan tick hızı 8 ile planın maksimumundan küçük olandır. Sonra `read_settings`. Oyun başına 50 şablon sınırı (403 `too_many_templates`). Satırı ekler ve 201 `{id}` döndürür. Bir benzersizlik ihlali (oyunda aynı ad) 409 `name_taken` olur; diğer veritabanı hataları yeniden fırlatılır. Sayma ve ekleme, `db::line_up("templates:" + game)` sonrasında tek bir transaction'dır; sınır çok istek aynı anda geldiğinde de tutar.

#### `panel_save(request)` — POST `/api/game/rooms/templates/save`

Kodu ve sayıları birlikte kaydeder. Saklanan ayarları yükler, tick hızını plana göre sınırlar (düşen bir plan kodun kaydedilmesini engellemez, yalnızca daha yüksek hız istenmesi reddedilir), `read_settings` uygular, verilmişse yeni `source`'u yoksa eskisini kullanır, boyutu ve graph'ı denetler. Sonra dört isteğe bağlı alan gelir, her biri ana UPDATE'ten önce kendi UPDATE'ini yapar:

- `kickSuspicion`: null veya 0 ile 1 arasında kesin bir sayı (yoksa `invalid_kick_suspicion`). Şüphesi bunu geçen bir oyuncu oda tarafından atılır; null kimseyi atmaz.
- `interestRadius`: null veya 1 ile 10000 metre arası (yoksa `invalid_interest_radius`). Null her nesneyi herkese gönderir.
- `syncObjects`: `rooms::read_prefabs`'in listesi, eşitlenen her prefab'ın şekli ve hızı. Yalnızca bir odanın okuduğu alanlar saklanır, metin en fazla `kMaxSyncObjects` olabilir (yoksa `invalid_sync_objects`). Bir sürümde değil şablondadır: yeni odalar onu yayın olmadan alır.
- `worldId`: null dünyayı kaldırır; bir metin, aynı oyunun bir dünyasının UUID'si olmalıdır (404 `world_not_found`).

Sonra tüm sütunların tek bir UPDATE'i yapılır; graph yalnızca istekte varsa değiştirilir (`graph.present`). `updated_at` ayarlanır. Önemli: bu güncellemeler tek bir transaction içine sarılmamıştır, bu yüzden `kickSuspicion` yazıldıktan sonra bir hata olursa o kısım kayıtlı kalır. Zaten açık olan odalar başladıkları şeyi korur (kod bellekte). Kaydetmek yayınlamaz; yayın ayrıdır.

#### `put_live(database, call, name, source, version)`

Yayınlamanın ve geri almanın çekirdeği. Adımlar:
1. `plugins::compile(source)`; hata olursa `code_error` yanıtla.
2. Bir `Draft` ve bir `LoopMachine` (plugin VM) oluştur, oyunun "plugins" erişimini kullanarak (`players::find_access_by_id`); yüklemede hata bildirirse `code_error`. Bu deneme çalıştırmasıdır (dry run): kod en azından yüklenmelidir.
3. Bir `Transaction` aç. `version` boşsa (bir yayın): bağlı dünyayı ve onun güncel sürüm hash'ini oku; bir dünya bağlı ama henüz sürümü yoksa 409 `world_empty` yanıtla. Yeni sürüm = en büyük sürüm + 1. `room_template_versions` içine kaynağı, şablonun mevcut graph'ını ve dünya id/sürüm/hash değerlerini ekle. `live - kKeptVersions` değerinden eski sürümleri sil.
4. `live_version` ve `updated_at` değerlerini ayarla, commit et. `{liveVersion}` döndür.

Geri almada `version` verilir, yani yeni satır eklenmez; yalnızca `live_version` kayar. Yeni odalar canlı sürümü kullanır; açık odalar başladıkları kodla biter.

#### `panel_publish(request)` — POST `/api/game/rooms/templates/publish`

Şablonun kayıtlı adını ve kaynağını okur ve `put_live`'ı sürüm vermeden çağırır (yeni sürüm oluştur).

#### `panel_rollback(request)` — POST `/api/game/rooms/templates/rollback`

Gövdedeki `version` bir tam sayı olmalıdır (400 `invalid_version`). O sürüm yoksa 404 `version_not_found`. Sürüm, sürümü sonradan silinmiş bir dünya kullanıyorsa 409 `world_gone`. Sonra o sürümle `put_live`. `version->get<int>()` bir int64'ü int'e daraltır; çok büyük bir sayı zaten arama aşamasında başarısız olurdu.

#### `panel_delete(request)` — POST `/api/game/rooms/templates/delete`

Şablon satırını siler (sürümler veritabanı tarafından gider, belirsiz: yabancı anahtar cascade'i olduğu varsayılıyor, burada görünmüyor). Açık odalar çalışmaya devam eder, çünkü kodları bellektedir.

#### `open_status(code)`

`rooms::open` veya matching'in bir hata kodunu HTTP durumuna eşler: `template_not_found` ve `player_not_found` 404; `too_many_rooms`, `region_not_allowed`, `players_cant_open` 403; `template_not_published` 409; `line_full` 429; `region_unavailable`, `region_updating` 503; geri kalan her şey 400.

#### `panel_open(request)` — POST `/api/game/rooms/open`

Sahip bir odayı elle açar. İsteğe bağlı `lifetime` (tam sayı veya null, yoksa 400 `invalid_lifetime`), isteğe bağlı `data` (`data::storable` tarafından kabul edilen ve dökümü en fazla `data::kMaxValueSize` olan herhangi bir JSON, yoksa 400 `invalid_data`), `region` ve `template` (ad). `rooms::open` çağrılır. 201 `{id}` veya eşlenen hatayı döndürür.

#### `panel_regions(request)` — GET `/api/game/rooms/regions`

Bölge resmini döndürür: `selected` (`games.room_regions` içinde saklanan dizi), `active` (`regions_of`'un gerçekten kullandığı), `available` (`network::regions` içindeki tüm bölgeler), `home` (bu sunucunun bölgesi, site ayarlarından), `max` (planın oyuna kaç tane seçtirdiği; `extra_regions` açıksa hepsi) ve `extraRegions`.

#### `panel_save_regions(request)` — POST `/api/game/rooms/regions`

Gövdedeki `regions` bir dizi olmalıdır (400 `invalid_regions`); her biri bilinen bir bölgeyi adlandıran metin olmalıdır (400 `unknown_region`); tekrarlar atılır. Oyunun ek bölgeleri yoksa, planın `max_room_regions` değerinden fazlası 403 `too_many_regions` verir. Diziyi `games.room_regions` içine yazar ve yeni `active` listesini döndürür.

#### `panel_close(request)` — POST `/api/game/rooms/close`

Gövde `roomId`. `rooms::close(game, room, "panel")` çağrılır. UUID değilse veya böyle açık bir oda yoksa: 404 `room_not_found`.

#### `current_room(access, player)`

Bu oyuncunun gönderildiği en yeni açık oda (`added_at`'e göre son 5 `room_players` satırı, oyunun açık odalarıyla birleştirilmiş). `rooms::describe`'ın tarif edebildiği ilk oda `{"room": <json>}` olarak döner, yoksa `{"room": null}`. Describe sonucu bir JSON metnidir ve gövdeye metin olarak yerleştirilir.

#### `join_room(access, player, params)`

Parametre `room`. UUID değilse 404 `room_not_found`. `rooms::join` çağrılır. Hatada: `room_not_found` 404, `room_full` 409, `room_unavailable` 503, geri kalan her şey 403. Başarıda `{ticket, url, room, webtransport}` döndürür: ticket (bilet), istemcinin soketi açarken gösterdiği tek kullanımlık geçiştir, url nereye bağlanılacağını söyler.

#### `match_room(access, player, params)`

Bir şablon ve bölge için eşleştirme sırasına (`matching::enter`) girer. `{waiting:true, region}` veya `open_status` ile eşlenmiş bir hata döndürür. Oyuncu, matching onun için bir oda açana kadar bekler.

#### `match_state(access, player)`

Oyuncunun nerede durduğu: `current_room` artı `matching::waiting`'den `waiting`. `rooms.current` metodu için kullanılır.

#### `create_room(access, player, params)`

Oyuncular bir oda ancak şablonda `players_open` varsa açabilir (şablon yoksa 404 `template_not_found`, aksi halde 403 `players_cant_open`). `region` ve `data` okunur (panel_open ile aynı denetimler). `rooms::open` çağrılır. Oluşturanı `room_players` içine `invited = false` ile ekler (böylece odayı gönderilmiş bir kod gibi bulur), çakışmayı yok sayar. 201 `{room}` döndürür.

#### `list_rooms(access, player, params)`

Oyunun en fazla 50 açık odasını listeler, en yeni önce, isteğe bağlı olarak `template` ve `region` ile filtrelenmiş; yalnızca dolu olmayan odalar (`players < max_players`, şablon silinmişse 1000) ve yalnızca hiç davetli oyuncusu olmayan veya bu oyuncunun bir `room_players` satırı bulunan odalar (ikinci durum için sorgu `invited` bayrağına değil `p.player_id`'ye bakar). Her biri `describe` ile JSON'a çevrilir; tarif edilemeyen odalar atılır.

#### `room_regions(access)`

SDK için: bu oyunun izin verdiği, en az bir açık sunucusu olan bölgeler (`open > 0`, yani tüm sunucuları güncellenen bir bölge dışarıda kalır), her biri `{name, probe}` olarak; `probe` ping atılacak bir sunucudur. Ayrıca `default`, izin verilen ilk bölge (`allowed.front()`, listenin asla boş olmadığını varsayar).

#### `http_call(request, method)`

İstemci çağrıları için HTTP sarmalayıcısı. Gövdeyi ayrıştırır (boş `{}` demektir), bir nesne olmasını ister (400 `invalid_request`). `players::request_access(request, "plugins")` oyunu anahtarıyla tanır (401 `invalid_key`). `players::check_gate` oyun başına kapıları (hız/IP kuralları) eş adresini kullanarak uygular. Sonra `players::request_token`'dan gelen bearer token ile `client_call` çalıştırılır. Her iki sonuç da `players::name_protocol` üzerinden geçer (oyun için protokol adı başlığını ekler).

#### `ansekai::rooms::client_call(access, method, params, token)` (herkese açık)

Dağıtıcı (dispatcher). Önce oturumu çözer: `players::session_player`; `Missing` 401 `not_signed_in`, `Expired` 401 `token_expired` verir. Sonra metoda göre: `rooms.join`, `rooms.current`, `rooms.match`, `rooms.cancel` (`{waiting:false, was: <matching::leave sonucu>}` döndürür), `rooms.create`, `rooms.list`, `rooms.regions`; geri kalan her şey 404 `unknown_method`. Çağıranlar: buradaki `http_call` ve `players/routes.cpp` (aynı metodlar oyuncunun kendi kanalı üzerinden).

#### `ansekai::rooms::add_routes(router, config, sessions)` (herkese açık)

`main.cpp` tarafından çağrılır. Önce `watch_sessions(sessions)` çağırır (oturum tablosuna bağlanır; rooms.cpp içinde tanımlı). Sonra kaydeder: `players::add_client_route` üzerinden istemci rotaları `/api/rooms/join|current|match|cancel|create|list|regions`, ayrıca `open_link(config, request)` (rooms.cpp) fonksiyonuna bağlı `/api/rooms/link`; panel GET rotaları `/api/game/rooms`, `/api/game/room-template`, `/api/game/rooms/cheats`, `/api/game/rooms/regions`; panel POST rotaları `/api/game/rooms/templates/create|save|publish|rollback|delete`, `/api/game/rooms/open`, `/api/game/rooms/close`, `/api/game/rooms/regions`. En sonunda `network::add_routes(router)` çağrılır (network.cpp içindeki sunucudan sunucuya rotalar).

### `Ansekai/backend/src/rooms/sync.cpp` — hile korumalı nesne eşitleme motoru (`class Sync`)

Başlık dosyası `include/ansekai/rooms/sync.hpp`'dir. Bir `Sync` bir odaya aittir. Ona yalnızca odayı tutan iş (job), odanın kilidi altında dokunur; bu yüzden sınıfın kendi kilitleri yoktur. Çağıranların hepsi `rooms.cpp` içindedir: istemci mesajlarından `spawn`, `despawn`, `move`, `forget`, `everything`; oda döngüsünden ve odanın Luau API'sinden `step`, `view`, `sent`, `sees`, `holder`, `reclaim`, `listing`, `idle`, `add_world`, `set_interest`, `set_prefabs`, `take_unknown`, `spectate` (`Sync::suspicion`'ın kodda çağıranı yoktur; rooms.cpp içindeki atma kuralı her `Report`'un `suspicion` alanını kullanır).

İki tür nesne vardır. **Oyuncu nesnesi** bir oyuncu tarafından üretilir, ona aittir, onun tarafından hareket ettirilir (`authority = "player"`). **Sunucu nesnesi** (`server = true`) dünyadan gelir (bir top, bir kapı); sunucu onu fizikle hareket ettirir, ancak bir oyuncu onu "tutuyorsa" (holding) yani ona dokunmuş ve şimdi hareketlerini gönderiyorsa, hareketleri herhangi bir oyuncununki gibi denetlenir.

Kabul edilen her durumun bir **epoch**'u ve bir **seq**'i vardır. Bir hareket bir kuralı bozduğunda epoch artar, sunucu bir **correction** (düzeltme, son iyi yer) gönderir ve istemci yeni epoch ile hareket göndererek onu onaylayana kadar eski epoch'a ait hareketleri yok sayar.

#### Sabitler (cpp) ve başlık sabitleri

cpp içinde:

- `kCorrectAgain` 0.5 s: reddedilen yerden hâlâ hareket eden bir istemciye bir düzeltmenin yeniden gönderilmesi için en az bekleme.
- `kFarewellSeconds` 5: son nesne gittikten sonra tam snapshot'lar bu kadar süre devam eder (despawn kaybolmuş olabilir).
- `kDistanceSlack` 0.25 m: bir nesnenin hızının ne kadar ötesinde olabileceği; sonraki hareketler bunu geri öder.
- `kSpeedSlack` 1.1: hızın yüzde 10 fazlası.
- `kTeleport` 3.0: sınırını bu kadar kat (artı 1 m) aşan bir hareket "speed" değil "teleport" (ışınlanma) sayılır.
- `kFadeSeconds` 30: şüphe bu zaman sabitiyle sönümlenir.
- `kMaxPrefab` 128: en uzun prefab adı. `kMaxData` 1024: bir nesnenin en büyük `data` JSON metni. `kMaxSize` 20: en büyük şekil boyutu/yarıçapı. `kMaxCoordinate` 100000: en büyük koordinat. `kMaxSpeed` 1000: bir prefab'ın en büyük `maxSpeed` değeri.
- `kMaxMakers` 2000: son yeri saklanan oyuncular. `kMaxUnknown` 64: geliştiricinin duyduğu kuralsız prefab'lar, adları istemcilerden gelir.

Başlıkta (`ansekai::rooms`): `kMaxObjectsOfPlayer` 8, `kMaxObjects` 256, `kMovesInStep` 8 (adım başına bir nesneden alınan hareketler; fazlası bekler), `kMaxPrefabs` 64 (bir şablonun), `kSpawnsAtOnce` 16 ve `kSpawnsInSecond` 2, `kRelocateAfter` 5 s, `kNearOwn` 5 m, `kMaxSources` 4, `kTimeAhead` 0.25 s, `kTimeSaved` 2 s, `kMaxSnapshotSize` 1000 bayt (bir WebTransport datagram'ına sığar), `kTouchMargin` 0.1 m, `kHoldSeconds` 1.0, `kTakeAfter` 0.25, `kTakeBelow` 2 m/s, `kHeldSpeed` 30 m/s, `kSettled` 0.2, `kWallRtt` 0.3, `kAirMost` 2.0, `kHoldRest` 1.0, `kGravity` 9.81, `kFloatSlack` 0.3, `kKickUp` 10, `kPullNear` 0.5, `kPullMost` 1.0, `kPullFade` 0.5. Anlamları aşağıdaki tabloda.

#### Başlık türleri: `Move`, `Report`, `Prefab`, `SyncOutput`, `View`, `Sync::Object`, `Sync::Maker`, `Sync::Suspicion`

- `Move`: ikili 0x85 paketinden bir hareket: nesne id'si, epoch, seq, istemci `time`, konum (3 float), dönüş (quaternion, 4 float), hız ve `came` (sunucunun ne zaman aldığı).
- `Report`: bozulmuş bir kural: player, object, `kind` (speed, teleport, wall, inside, float), `by` (sınırın kaç metre ötesi), `suspicion` (bu rapordan sonra 0 ile 1 arası).
- `Prefab`: odanın bir nesneyi neyle denetlediği: `shape`, `center`, `max_speed`, `step`, `skin`. Prefab'ın adıyla şablondan gelir; eksik alanlar 0.4'e 1 m'lik, 10 m/s giden bir kapsülünkilerdir. Bazı prefab'ları anan bir şablon hepsini anmış olur, oyuncular başkasını yapamaz. Hiçbirini anmayan bir şablonun yalnızca bu hızı denetlenir (`Object::ruled` false'tur): nesnelerinin ne kadar büyük olduğunu ya da yerlerinin neresinde durduğunu kimse söylememiştir, bu yüzden yoldaki bir duvar hiçbir şey kanıtlamaz.
- `SyncOutput`: bir adımın gönderilmek üzere bıraktığı şeyler: `owner_events` (tek bir oyuncuya düzeltmeler), `spawned` ve `despawned` (herkese), `authority` (sunucu nesnelerini şu anda kimin tuttuğu), `reports`.
- `View`: bir oyuncunun aldığı şey: `spawned`, `despawned`, `packets` (snapshot baytları).
- `Object`: nesne başına tüm durum (owner, key, dünyadaki index, bayraklar, `rules` (bir `Prefab`) ve `ruled` (şablon onu anıyor), `made_at` (yapıldığı ya da bir oyuncunun onu tuttuğu an), `from` (gelmiş olabileceği `Source`'lar; her biri bir yer, `place`, ve o zaman nesnenin zamanının ne olacağı, `passed`; sonraki adım yolları denetleyene kadar), konum, dönüş, hız, kabul edilen seq/epoch, hareketlerinin saati `time` ve `came` ile kalan saniyeleri `claimed` ve `passed`, son düzeltme, `waiting` kuyruğu ve tutma için muhasebe: `touched_at`, `air_since`, `last_holder`, `rest_player`, `rest_until`, `lift_*`, `pull`, `pull_from`, `step_from` ve `went` (gerçekte ne kadar hızlı gittiği), `moved_at`, `changed`).
- `Maker`: bir oyuncunun son zamanlarda nasıl nesne ürettiği: kalan `spawns`, kalan `relocations`, sonuncusunun zamanı `at` ve giden son nesnenin yeri `last`, zamanı `gone_at` ve kalan zamanı `passed`.
- `Suspicion`: `score` ve son güncellemenin zamanı `at`.

#### `plus(first, second)` (özel yardımcı)

İki 3-float vektörü toplar.

#### `distance(first, second)` (özel yardımcı)

İki 3B nokta arasındaki Öklid mesafesi.

#### `number(data, name, low, high, fallback)` (özel yardımcı)

Bir JSON nesnesinden tek bir float okur. Yoksa `fallback` verir. Var ama sonlu bir sayı değilse veya `[low, high]` dışındaysa değer vermez (çağıran bunu `invalid_object`'e çevirir). Örnek: `number(shape, "radius", 0.01, 20, 0.4)`.

#### `numbers<Count>(data, name, limit, fallback)` (özel şablon)

Tam olarak `Count` float'lık bir dizi okur; her biri sonlu ve mutlak değeri en fazla `limit` olmalıdır. Yoksa fallback verir; yanlış boyut veya kötü öğe değer vermez. Konum (3), dönüş (4), boyut (3), merkez (3) için kullanılır.

#### `checked_shape(shape, skin, step, lift)` (özel yardımcı)

Sunucunun bir hareketi sınamak için kullandığı şekli oluşturur. **Skin** (kabuk payı) kadar küçültülür (böylece bir duvara sadece değmek çarpma sayılmaz) ve **step** (basamak) kadar yukarı kaldırılır (böylece merdivenler çarpma sayılmaz). Bir kapsül için: lift, step ile kapsül yüksekliğinden küçük olanın yarısıdır; yarıçap eksi skin (en az 0.01); yarım yükseklik eksi lift. Bir kutu için: lift, step ile kutunun yarım yüksekliğinden (y) küçük olanın yarısıdır; x ve z yarım boyutları skin kaybeder, y lift ve skin kaybeder (her biri en az 0.01). Bir küre için: yarıçap eksi skin. Lift'i `lift` çıkış parametresine yazar ve değiştirilmiş kopyayı döndürür.

#### `slower(velocity, most)` (özel yardımcı)

Aynı yönde, `most`'tan uzun olmayan bir hız. Bir istemci hareketiyle her hızı söyleyebilir, bu yüzden saklanan hız nesnenin sınırına kesilir.

#### `vector_json(value)` (özel yardımcı)

3 float'ı bir JSON dizisine çevirir.

#### `read_prefabs(list)` (herkese açık)

Bir şablonun prefab'ları hakkında söylediklerini okur: `[{"prefab", "shape": {"kind", "radius", "height", "size"}, "center", "maxSpeed", "step", "skin"}]`. Addan `Prefab`'a bir harita verir; bir kayıt olamayacaksa hiçbir şey: liste değilse, `kMaxPrefabs`'tan fazlaysa, ad yoksa, boşsa, 128'den uzunsa ya da iki kez varsa, tür bilinmiyorsa, `radius` ya da `size`'ın bir kenarı 0.01'in altındaysa, bir değer aralığının dışındaysa (`radius`, `height`, `size` ve `center` 20, `maxSpeed` 0.1 ile 1000, `step` 2, `skin` 0.5). Eksik alanlar `Prefab`'ın varsayılanlarını alır. Denetlemek için `panel_save`, oda için `rooms::open` ve `start_remote` çağırır.

#### `Sync::set_prefabs(prefabs)`

Şablonun kurallarını saklar, oda açılırken bir kez.

#### `Sync::take_unknown()`

Son çağrıdan beri oyuncuların ürettiği ve kaydı olmayan prefab'ların adları, her biri odanın ömründe bir kez (en fazla `kMaxUnknown`). `Host::tell_unknown` bunları loga yazar.

#### `Sync::names_prefabs()` (const)

Şablonun herhangi bir prefab'ı anıp anmadığı. Anıyorsa oyuncular başkasını yapamaz.

#### `Sync::time_left(object, now)` (özel, statik)

Bir nesnenin şu an sahip olduğu hareket saniyeleri, en fazla `kTimeSaved`. Son hareketinden ya da yapılmasından beri geçen süre `passed`'e eklenir ve saat ilerler, böylece bir kez sayılır.

#### `Sync::remember_place(object, now)` (özel)

Şimdi giden bir nesnenin nerede olduğunu ve ne kadar zamanı kaldığını sahibinin `Maker`'ına yazar. Kendi yolu henüz denetlenmemiş biri (`from` boş değil) hiçbir şeyi değiştirmez, ondan önceki yer sonuncu olarak kalır. `kMaxMakers` oyuncu saklanıyorsa bir dakikadır bir şey yapmayanlar önce gider.

#### `Sync::spawn(player, data, now)`

Bir oyuncu nesne üretir. Yeni nesne id'sini veya bir hata metnini döndürür.

- `data` bir nesne olmalıdır (`invalid_object`). `authority` yalnızca "player" olabilir (yoksa `invalid_authority`; sunucu tarafından hareket ettirilen oyuncu nesneleri burada uygulanmamıştır).
- Oyuncu başına en fazla 8 nesne (`too_many_objects`) ve oda başına 256 (`room_full_of_objects`).
- `position` ve `rotation` (her değer en fazla 2; varsayılan birim), `prefab` (en fazla 128 karakterlik metin) ve `data` (en fazla 1024 baytlık saklanabilir JSON) okunur. Herhangi bir kötü değer `invalid_object` verir.
- Kurallar (`Prefab`) prefab'ın adıyla şablondan gelir. İstemcinin gönderdiği şekil ya da hız hiçbir şey ifade etmez. Kaydı olmayan bir ad `take_unknown` için yazılır. Şablon başkalarını anıyorsa `unknown_prefab` olur, hiçbirini anmayan bir şablonda yalnızca hızı denetlenir.
- Aynı anda `kSpawnsAtOnce` nesne, sonra saniyede `kSpawnsInSecond`; üstünde `too_many_spawns`.
- Yer: oyuncunun `kNearOwn` içindeki bir nesnesinden ya da sonuncusunun gittiği yerden gelen yol bir hareket gibi sayılır. `from`, kalan zamanlarıyla (`time_left`) gelmiş olabileceği yerleri toplar; en fazla `kMaxSources` tane, en yakın nesne önde, son yer sonda; kendi yolu henüz denetlenmemiş bir nesne bunlardan değildir. Bedeli yeni nesne taşır: ilkinin zamanından kalanla başlar, en fazla `kTimeAhead`, yanındaki nesne kendininkini korur. Böylece koşan biri istediği gibi atar, bir nesneden diğerine sıçrama ise öder, sonraki yeni nesneden başlar. Böyle bir yer yoksa `relocations`'tan bir tane alır; ilk başta 8, sonra `kRelocateAfter` içinde bir tane; yoksa `too_soon`.
- `made_at`'i yazar, id'yi `spawned_` içine ekler (sonraki adımda söylenir) ve döndürür (`next_++`).

rooms.cpp içindeki `sync.spawn` mesajı tarafından çağrılır.

#### `Sync::despawn(player, object, now)`

Oyuncunun sahip olduğu bir nesneyi kaldırır. Yoksa, başkasına aitse veya bir sunucu nesnesiyse false döner. Aksi halde yerini hatırlar, onu siler ve id'sini `despawned_` içine kuyruğa alır. Son adımdan beri üretilmiş olan yalnızca `spawned_`'dan çıkarılır: onu kimse duymamıştır.

#### `Sync::forget(player, now)`

Oyuncu ayrıldı ya da atıldı. Onun `seen_` kümesini siler ve onu izleyicilerden çıkarır. Sahip olduğu her nesne için: tuttuğu bir sunucu nesnesi `released_` içine gider (sonraki adım onu sunucuya geri verir); normal bir nesne silinir, yeri hatırlanır ve henüz kimsenin duymadığı biri değilse id'si `despawned_` içine kuyruğa alınır.

#### `Sync::move(player, move)`

Bir hareketi kuyruğa alır. Nesne yoksa veya sahibi bu oyuncu değilse yok sayılır. Nesne başına kuyruk en fazla `2 * kMovesInStep` hareket tutar; eskileri atılır (taşıran bir istemci en yenisini korur). Henüz denetim yapmaz; o `step` içindedir.

#### `Sync::check(object, move, world, rtt, wall_rtt, now)` (const)

Tek bir hareketi yargılar. Bir `Report` veya hiçbir şey döndürür (hareket sorunsuz).

1. Zaman ve hız: `check_speed`; ondan gelen rapor cevaptır.
2. Dünya yoksa hareket kabul edilir.
3. Aksi halde `walls` listesini alır (bu oyuncunun gidiş-dönüş süresi kadar yeterince uzun süre duran kapılar). Tutulan bir **sunucu nesnesi** için: kendi şeklinin eski konumdan yeni konuma bir cast'i (şekil taraması); yolun kesin olarak içinde bir çarpma "wall" sayılır. Sonra yeni konumda küçük bir yukarı doğru cast; skin'den daha derin bir şekilde zaten içindeyse "inside". Sonra **float** (süzülme) denetimi: son dokunuştan beri kinematik olmayan bir nesne, son dokunuşta yukarı atılmış ve yerçekimi etkisindeki bir top kadar yüksekte olabilir (`lift_from.y + lift_speed*t - 0.5*g*t*t + kFloatSlack`). Bundan daha yüksekteyse ve altında hiçbir şey yoksa (6 cm aşağı bir cast hiçbir şey bulmaz), "float" olur. `t` süresi, istemciye adil davranmak için gidiş-dönüş süresi ve 0.1 s kadar azaltılır.
4. Şablonun prefab'ını andığı (`ruled`) bir **oyuncu nesnesi** için: `check_way`.

Uç durumlar: `lift_at` 0 ise (hiç dokunulmamış) `float` denetimi atlanır.

#### `Sync::check_way(object, from, to, rotation, world, wall_rtt, now)` (const)

Bir oyuncunun nesnesinin yolunda bir duvar var mı ya da yolun sonu birinin içinde mi. Şekil, prefab'ının kurallarıyla `checked_shape`'den gelir, merkez ve lift kadar kaydırılır. Bir yerden diğerine bir cast: kesirli kısmı kesin olarak 0 ile 1 arasında olan bir çarpma "wall" sayılır (0 kesri başlangıcın zaten değdiği anlamına gelir, bu yüzden yalnızca son nokta sayılır). Sonra son nokta denetimi: skin'den derindeyse "inside". Bir hareket için ve `arrive` tarafından kullanılır.

#### `Sync::check_speed(object, move, went)` (const)

Nesnenin bu kadar uzağa gidecek zamanı var mıydı. Yanında saniye tutan iki hesap yürür ve bir hareket ikisine de ihtiyaç duyar: `claimed`, istemcisinin geçtiğini söylediği zaman (`move.time`), ve `passed`, gerçekten geçen zaman (`move.came`). Her hareket bir öncekinden beri geçeni ekler, geri giden bir zaman hiçbir şey eklemez (bir istemci odanın saatini ilk ping'iyle öğrenir). Geçen bir hareket ikisinden de `went / speed` alır, kullanmadığı sonrakilere kalır. Bir hareket eklemeden önce `claimed` en fazla `kTimeAhead` tutar; `passed` en fazla `kTimeSaved` tutar, böylece ağın duraklamasından sonra birlikte gelen hareketler duraklamanın zamanına sahiptir. Sınır, tutulan bir sunucu nesnesi için `kHeldSpeed`, aksi halde kurallarının `max_speed`'idir, yüzde on fazlasıyla. Bir hareket olandan `kDistanceSlack` fazlasını alabilir, sonrakiler geri öder: çok sayıda küçük hareket tek bir uzun hareketten uzağa gitmez. Aşarsa, yol izin verilenin üç katından ve bir metreden fazlaysa "teleport", değilse "speed" verir; `by` aşılan metredir.

#### `Sync::refuse(object, seq, now, output)` (özel)

Sahip son kabul edilen yere döner ve sonrasında gönderdiklerini bırakır: epoch++, seq ayarlanır, hız sıfırlanır, kuyruk temizlenir, düzeltme JSON'u (object, epoch, seq, konum, dönüş, hız) nesnede saklanır ve `owner_events` içine itilir.

#### `Sync::arrive(object, world, now, output)` (özel)

Oyuncusunun başka yerlerinin yakınında yapılan yeni bir nesnenin yolları; yapıldıktan sonraki ilk adımda `check_way` ile denetlenir, dünyaya yalnızca orada dokunulur. `from` içinde yolu açık olan ilk kaynak geldiği yerdir ve orada kalan zamanla devam eder. Hepsinde duvar varsa, varsa serbest `relocations`'tan bir tane alır. Yoksa nesne ilk kaynakta durur; bir rapor, 0.35 şüphe ve bir düzeltmeyle. Dünya yoksa ya da şablon hiçbir prefab'ı anmıyorsa hiçbir şey denetlenmez.

#### `Sync::blame(report, weight, now)`

Oyuncunun şüphesine ekler. Eski skor `exp(-(now - at)/30)` ile sönümlenir, sonra `weight` eklenir; `report.suspicion = 1 - exp(-score)`, yani her zaman [0,1) aralığındadır. Ağırlıklar `step` içinde seçilir.

#### `Sync::add_world(world)`

Dünyalı bir oda açıldığında bir kez çağrılır. Her dünya nesnesi (toplamda en fazla `kMaxObjects`) bir sunucu nesnesi olur: editörden gelen key, index, kinematik bayrağı, skin 0.05, dünya durumundan başlangıç konumu/dönüşü/hızı. Her biri `spawned_` içine eklenir.

#### `Sync::step(world, now, seconds, pings, lowest)`

Kalp. Tick başına bir çağrı. `pings` her oyuncunun gidiş-dönüş süresi, `lowest` her birinin gördüğü en düşük gidiş-dönüş süresidir (kapılar için kullanılır, böylece sahte yüksek ping zaman kazandırmaz).

1. `spawned_` içindeki her id için: yakınındaki bir yerden geldiyse (`from` boş değilse) `arrive`, sonra tarifi çıktıya girer. `despawned_` ve `reclaimed_` içeriğini çıktıya taşır (`std::exchange` onları boşaltır).
2. Dünya varsa: despawn edilmiş nesnelerin gövdeleri dünyadan çıkar (`drop_player`); `released_` içindeki nesneler (tutan ayrıldı) `take_back` ile geri alınır.
3. Son nesne az önce gittiyse `emptied_at_` hatırlanır.
4. Bir oyuncunun hareket ettirdiği her nesne için (sahibi olmayan sunucu nesnelerini atla): bekleyen en fazla 8 hareketi al. Her biri için: epoch'u nesneninkinden eskiyse ve bir düzeltme varsa, düzeltmeyi en fazla her `max(0.5 s, 2*ping)` aralıkla yeniden gönder (bir UDP itmesi tekrarlanmaz, bu yüzden kaybolan bir düzeltme yeniden gönderilmelidir). Başka bir epoch'a sahip veya `seq`'i daha yeni olmayan hareketleri atla. Bir nesnenin saati `made_at`'ten işler: ilk hareketinin yolu, istemci ne derse desin o zamandan beri geçen süreye sahipti. `check` çağır. Sorun yoksa: kabul et (konum, dönüş, `slower` ile kesilmiş hız, seq, `changed = true`) ve tutulan sunucu nesneleri için dünyaya `hold` ile bildir. Bir kural bozulduysa: ağırlık teleport için 0.5, wall için 0.35, inside veya float için 0.25, diğerleri için `0.05 + 0.15*min(by,1)`; `blame`; `refuse`; `reports` içine itilir; bu adımda bu nesnenin hareketlerini almayı bırak.
5. Dünya yoksa: şimdi dön.
6. Her oyuncu nesnesinin gövdesini dünyaya koy (`put_player`), fiziği `seconds` kadar ilerlet, sonra sahibi olmayan her sunucu nesnesinin durumunu geri oku; konum, dönüş veya hız küçük eşiklerin ötesinde değiştiyse güncelle, `moved_at` ve `changed` ayarla.
7. Kinematik olmayan sunucu nesneleri için tutma mantığı. Önce `went`, istemcisi ne derse desin son adımdan beri gerçekte ne kadar hızlı gittiği:
   - Tutuluyorsa: altında `kAirMost` (2 s) süresinden fazla hiçbir şey yoksa, sunucu onu geri alır ve tutan `kHoldRest` süresince dinlenir (böylece bir gövdeye yapışmış top düşer). Ayrıca `pull` izlenir: nesnenin tutanın gövdesine yatay olarak ne kadar yaklaştığı; saniyede `kPullFade` kadar söner; `kPullMost` üzerinde sunucu onu geri alır (ayaklara yapışmış bir top).
   - Dokunanları bul: nesneye `kTouchMargin` içindeki oyuncu gövdeleri (dinlenen hariç).
   - Sahipsizse: ilk dokunan onu alır (`give`).
   - Tutuluyorsa: tutan hâlâ dokunuyorsa `touched_at` ve lift verisini tazele; değilse başkası dokunuyorsa ve tutan `kTakeAfter` süredir dokunmamışsa ve nesne, hızına ya da `went`'e göre `kTakeBelow` değerinden yavaşsa, diğerine ver; değilse dokunmadan `kHoldSeconds` sonra sunucu onu geri alır.

`SyncOutput` döndürür.

#### `Sync::give(object, player, now, output, world)`

Bir oyuncu bir sunucu nesnesini tutmaya başlar. Önceki tutanı hatırlar, sahibi ayarlar, air/pull/lift verisini sıfırlar, epoch++, seq/time/came 0, `made_at` şimdi ve `kTimeAhead` kadar zaman, düzeltmeyi ve kuyruğu temizler, `world.hold` çağırır ve bir authority mesajı iter.

#### `Sync::take_back(object, output, world)`

Sunucu onu yeniden hareket ettirir: önceki tutan hatırlanır, sahip temizlenir, epoch++, düzeltme ve kuyruk temizlenir, `changed = true`, `world.let_go(index, velocity)` (fizik son hızla devam eder), authority mesajı itilir.

#### `Sync::reclaim(index, world)`

Odanın Luau kodu bir dünya nesnesini hareket ettirdi, bu yüzden her tutan hemen bırakır ("kod kazanır"). Bu dünya index'ine sahip tutulan her sunucu nesnesi için: geçici bir çıktıya `take_back` yapılır ve authority mesajları `reclaimed_` içinde tutulur, böylece sonraki adım herkese bildirir. rooms.cpp içindeki oda API'sinden çağrılır.

#### `Sync::sees(viewer, id)` (const)

Nesne varsa ve izleyici ona sahipse, onu bu adıma kadar tuttuysa (`last_holder`, böylece bıraktığını duyar; `sent` onu temizler) veya `seen_` kümesinde varsa true. Authority mesajları gönderilmeden önce kullanılır.

#### `Sync::authority_json(object)` (const)

Bir authority değişikliği için JSON `{object, owner (veya null), epoch, position, rotation, velocity}`.

#### `Sync::walls(rtt, now)` (const)

Kimsenin tutmadığı ve `min(rtt, kWallRtt) + kSettled` saniyedir hareket etmemiş kinematik sunucu nesnelerinin (kapıların) index'leri. Bunlar denetimlerde duvar sayılır. Az önce hareket etmiş bir kapı henüz duvar değildir, çünkü istemcinin görüntüsü bir gidiş-dönüş süresi geridedir.

#### `Sync::holder(key)` (const)

Bu editör anahtarına sahip sunucu nesnesinin sahibi. Sunucu onu hareket ettiriyorsa veya anahtar yoksa boş. Luau API'si tarafından kullanılır.

#### `Sync::set_interest(radius)`

İlgi yarıçapını ayarlar; negatif 0 olur. 0, herkesin her şeyi gördüğü anlamına gelir. Bir oda açılırken (şablonun `interest_radius` değerinden) ve spec öyle dediğinde çağrılır.

#### `Sync::spectate(player, on)`

Bir oyuncunun, ilgi yarıçapı olan bir odanın her nesnesini görmesini sağlar ya da bunu geri alır. Odanın kodu onu `ansekai.room.spectate` üzerinden çağırır, `forget` ayrılan oyuncuyu çıkarır.

#### `Sync::visible(viewer)` (const)

Bir oyuncunun görmesi gereken nesne id'lerinin kümesi. Kendi nesneleri dışındaki her nesne. Bir ilgi yarıçapı varsa, yalnızca kendi nesnelerinden birinin yarıçapı içindeki nesneler, izleyen (spectator) için hepsi; zaten gördüğü bir nesne yüzde 10 daha geniş erişim alır (histerezis, böylece kenardaki bir nesne yanıp sönmez). Nesneleri giden bir oyuncu sonuncusunun yerinin çevresini görür (`Maker::last`), hiç nesnesi olmamış biri hiçbir şey görmez.

#### `Sync::view(viewer, greeted, output, now, full)`

Bir adımdan sonra bir oyuncunun aldığı şeyi oluşturur. `greeted` ise (az önce merhaba dedi) görünen her nesne için bir spawn alır. Aksi halde görebildiği adımın spawn'larını, ayrıca yeni yaklaşan nesneler için spawn'lar alır (`seen_` içinde olmayanlar). `despawned`, çıktıdakilerden gördüklerini taşır, artı görüşten çıkan nesneler (gösterilmeyen, tutulmayan, hâlâ var olan). Oyuncunun tuttuğu bir dünya nesnesi gösterilen kümede yoktur. Oyuncu onu hiç duymadıysa (geldiği adımda ona dokunduysa) ya da `greeted` ise onun için de sahibi boş bir spawn alır; oyuncunun onu tuttuğunu ardından gelen `sync.authority` olayı söyler. Sonra `seen_`, yeni gösterilen küme artı tutulanlarla değiştirilir. Paketler `snapshot`'tan gelir (`full` veya `greeted` ise tam). Not: `objects_.at(id)` kullanılır; bir id haritada yoksa hata fırlatır, ama id'ler yalnızca var olanları listeleyen `visible`'dan gelir.

#### `Sync::listing(owner)` (const)

Tüm nesnelerin (veya yalnızca bir sahibin) JSON listesi: id, owner, prefab, konum, dönüş, hız ve sunucu nesneleri için `key`. Odanın Luau kodu için.

#### `Sync::everything(viewer)` (const)

Bir oyuncunun görebildiği tüm nesnelerin spawn JSON'u (`sync.list` mesajı için).

#### `Sync::snapshot(viewer, now, full, shown, entering)` (const)

İkili paketler oluşturur. Her paket: bayt `replica::kSync`, f64 `now`, bayt tam bayrağı, (tamsa) varint toplam, varint sayı, sonra girdiler: varint id, 3 konum float'ı, 4 dönüş float'ı, 3 hız float'ı (her biri en fazla 45 bayt). İzleyicinin kendi nesnelerini, gösterilmeyen nesneleri ve (tam değilse) entering olmadıkça değişmemiş nesneleri atlar. `count*45 + 20 > kMaxSnapshotSize` olduğunda bir paket kapanır. İçinde hiçbir şey olmayan tam bir snapshot da (bir kez) gider; böylece son despawn'ı kaçıran bir istemci öğrenir. Tam bir snapshot'ta her paket toplamı taşır, böylece tüm parçaları alan bir istemci odada olmayan nesneleri bırakır, bir parçayı kaçıran ise hiçbir şey bırakmaz.

#### `Sync::sent()`

Tüm snapshot'lar çıktıktan sonra tüm nesnelerdeki `changed` ve `last_holder` alanlarını temizler.

#### `Sync::suspicion(player, now)` (const)

Güncel şüphe 0 ile 1 arası: `1 - exp(-score * exp(-(now-at)/30))`. Bilinmeyen bir oyuncu için 0. Şu anda hiçbir kod bunu çağırmıyor (belirsiz: Luau API'si veya gelecekte kullanım için tutuluyor). rooms.cpp içindeki atma kuralı `report.suspicion` değerini şablonun `kickSuspicion` değeriyle karşılaştırır (büyük veya eşit olduğunda atar).

#### `Sync::idle(now)` (const)

Nesne yoksa, kuyrukta bir şey yoksa ve son nesne en az 5 s önce gittiyse true. Odanın işi atlayıp "sessiz" hale gelmesini sağlar.

#### `Sync::spawned_json(object)` (const)

Spawn JSON'u: object, owner, prefab, data, `authority` ("server" veya "player"), konum, dönüş ve dünya nesneleri için `key` (istemci sahne nesnesini bu key ile bulur).

### `Ansekai/backend/src/rooms/watch.cpp` — veri değişikliklerini kopya tutan sunuculara itme

Başlık dosyası `include/ansekai/rooms/watch.hpp`'dir. Bir **member** (üye), home'a ait verinin kopyalarını tutan başka bir sunucudur (bir node). Bu olmadan üyeler tekrar tekrar sormak zorunda kalırdı. Bununla home iter. Bir itme kaybolursa hiçbir şey bozulmaz: "ulaşmayan bir değişiklik, kopyanın bir sonraki okunmasında bulunur".

Durum (anonim namespace): `paths` (oyuna, sonra konuya göre, bir bitiş zamanına) ve `waiting` (oyuna göre, gönderilecek değişikliklerin bir JSON dizisi) içeren `struct Member`; global `mutex`; `members` haritası; atomik `last_stamp`.

Konular metindir: `realtime <path>` (bir Realtime Database yolu ve altındaki her şey), `data <player>`, `cache <key> <player>`.

#### Sabitler

- `kRound` 20 ms: `run`'ın ne sıklıkla gönderdiği.
- `kWantedFor` 30 s: üye yenilemezse bir konu unutulur (üye her okumada yeniler).
- `kMaxWaiting` 4096: üye başına, oyun başına bekleyen değişiklikler; bunun ötesinde yeni değişiklikler atılır ve üyenin sonraki okuması onları bulur.

#### `tell(game_id, matches, change)` (özel şablon)

Mutex altında, bu oyunu izleyen her üye için: konularına bakar; `matches`'in kabul ettiği süresi dolmamış ilk konu için değişikliği `waiting[game]` içine ekler (4096 altındaysa) ve sonraki üyeye geçer (`break`, böylece iki konu eşleşse bile bir üye değişikliği bir kez alır).

#### `related(path, other)` (özel yardımcı)

Bir yol diğeriyle aynıysa veya onun altındaysa true. "Altında", çocuğun ebeveynle ve ardından `/` ile başlaması demektir; boş bir ebeveyn her şeyle eşleşir. Yani `a/b`, `a` ve `a/b/c` ile ilişkilidir, `a/bc` ile değil.

#### `watch::want(member, game_id, topic)`

Bir konuyu 30 saniyeliğine kaydeder veya yeniler. Bir üye veri okuduğunda `network.cpp` içinden çağrılır (realtime, data veya cache modülü). Mutex'i kilitler.

#### `watch::stamp()`

Yalnızca büyüyen bir sayı döndürür: mikrosaniye duvar saati veya saat ilerlemediyse ya da geri gittiyse last+1. `last_stamp` üzerinde bir compare-exchange döngüsü kullanır. Saate dayalı olduğundan, yeniden başlayan bir home önceki sayıların üzerinden devam eder. data/cache değişiklik mesajlarında ve network.cpp yanıtlarında (`reply["stamp"]`) kullanılır. (Küçük bir ayrıntı: fonksiyon, döngüden sonra kalan `last` değerinden hesaplanan `max(last+1, now)` döndürür; bu saklanan değere eşittir.)

#### `watch::changed(game_id, change)`

Bir Realtime Database yolu değişti. `{kind:"realtime", revision, path, value (ayrıştırılmış JSON veya null), deleted}` oluşturur ve yolla ilişkili bir `realtime <topic>` konusu olan her üyeye bildirir. `realtime/routes.cpp` içinden, transaction bittikten sonra çağrılır.

#### `watch::data_changed(game_id, player, key, value)`

Bir Player Data anahtarı değişti (boş değer silindi demektir). Hemen bildirmez: `realtime::after_commit` kullanır, böylece mesaj yalnızca thread'in veritabanı transaction'ı commit edildikten sonra oluşturulur ve gönderilir; geri alınmış bir yazma hiçbir kopyaya ulaşmaz. Mesajda `kind:"data"`, taze bir `stamp`, player, key, value, deleted vardır. `data <player>` konusuyla eşleşir. `data/data.cpp` içinden çağrılır.

#### `watch::cache_changed(game_id, player, key, value)`

Bir Cache anahtarı değişti. Hemen yapılır (cache'in transaction'ı yoktur). Mesaj türü "cache". `cache <key> <player>` konusuyla eşleşir. `cache/cache.cpp` içinden write, set ve delete sırasında çağrılır.

#### `watch::run(stop)`

Gönderici döngü, `main.cpp` içinde bir `jthread` olarak başlatılır. Her 20 ms'de (stop'ta da uyanan bir `condition_variable_any` beklemesi): mutex altında, her üye için tüm `waiting` değişikliklerini yerel bir `sends` listesine taşır, onları temizler, süresi dolmuş konuları kaldırır, boş oyunları kaldırır ve konusu olmayan üyeleri kaldırır. Sonra, kilidin dışında, boş olmayan her girdi 8 thread'lik bir havuza (`kThreads`) gider; orada bir üyenin aynı anda tek thread'i vardır: yavaş biri diğerlerini bekletmez ve değişiklikleri sırasında kalır. Oradan `network::call(member, "/api/network/rooms/changed", {game, changes})` ile çıkar, uzunsa `network::parts` böler. Cevapsız çağrılardan sonra dinlenen bir üyeye (`network::homes::may_ask`) bu arada bir şey gitmez ve biri için en çok 64 girdi bekler. Ulaşmayan bir değişikliği kopyanın sonraki okuması bulur.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxSourceSize` (routes) | 64 KiB | En büyük şablon kodu |
| `kMaxNameSize` (routes) | 64 | En uzun şablon adı |
| `kMaxTemplatesInGame` | 50 | Oyun başına şablon |
| `kKeptVersions` | 30 | Şablon başına saklanan yayınlanmış sürümler |
| `kRecentRooms` | 20 | Panelde gösterilen kapanmış odalar |
| lifetime aralığı | 10 ile 86400 s | Bir şablonun oda ömrü |
| emptyClose aralığı | 1 ile 86400 s veya null | Bir oda boşaldıktan bu kadar süre sonra kapat |
| matchWait aralığı | 0 ile 600 s | Matching'in ne kadar beklediği |
| kickSuspicion | (0,1) veya null | Bir oyuncuyu atan şüphe |
| interestRadius | 1 ile 10000 m veya null | Bir oyuncunun eşitlenen nesneleri ne kadar uzağa kadar gördüğü |
| syncObjects | 64 prefab, 64 KiB | Eşitlenen her prefab'ın şekli ve hızı |
| oyunculara listelenen odalar | 50 | `list_rooms` içindeki sınır |
| `kMaxObjectsOfPlayer` | 8 | Oyuncu başına nesne |
| `kMaxObjects` | 256 | Oda başına nesne |
| `kMovesInStep` | 8 | Adım başına nesne başına alınan hareket |
| `kMaxSnapshotSize` | 1000 bayt | Paket boyutu sınırı (bir datagram) |
| `kTimeAhead` | 0.25 s | Bir istemcinin önde olabileceği hareket, her harekette değil bir kez |
| `kTimeSaved` | 2 s | Ağın duraklamasından sonra sayılan en çok zaman |
| `kSpawnsAtOnce` / `kSpawnsInSecond` | 16 / 2 | Bir oyuncunun ürettiği nesneler |
| `kRelocateAfter` / `kNearOwn` | 5 s / 5 m | Diğerlerinden ve son yerden uzak bir nesne, ve neyin yakın sayıldığı: oradaki yol zaman alır ve içinde duvar olamaz |
| `kMaxSources` | 4 | Yeni bir nesnenin gelmiş olabileceği yerler, tek bir açık yol yeter |
| `kMaxPrefabs` / `kMaxUnknown` | 64 / 64 | Bir şablonun prefab'ları, söylenen kayıtsız adlar |
| `kCorrectAgain` | 0.5 s | Bir düzeltmenin yeniden gönderilmesinden önceki en az süre |
| `kDistanceSlack` / `kSpeedSlack` | 0.25 m / 1.1 | Hız sınırındaki pay |
| `kTeleport` | 3.0 | Işınlanma için aşma çarpanı |
| `kFadeSeconds` | 30 s | Şüphenin sönme süresi |
| `kFarewellSeconds` | 5 s | Son nesne gittikten sonra tam snapshot'lar devam eder |
| `kMaxPrefab` / `kMaxData` | 128 / 1024 | Bir nesnenin prefab adı ve data boyutu |
| `kMaxSize` / `kMaxCoordinate` | 20 / 100000 | Şekil boyutu ve konum sınırları |
| `kTouchMargin` | 0.1 m | Dokunma sayılan mesafe |
| `kHoldSeconds` | 1.0 s | Son dokunuştan sonra tutma |
| `kTakeAfter` / `kTakeBelow` | 0.25 s / 2 m/s | Başka bir oyuncunun tutulan nesneyi ne zaman alabileceği |
| `kHeldSpeed` | 30 m/s | Tutulan bir nesnenin hız sınırı |
| `kSettled` / `kWallRtt` | 0.2 s / 0.3 s | Hareket etmiş bir kapının ne zaman duvar sayılacağı |
| `kAirMost` / `kHoldRest` | 2 s / 1 s | Havada en uzun tutma / sonrasındaki dinlenme |
| `kGravity` / `kFloatSlack` / `kKickUp` | 9.81 / 0.3 / 10 | Süzülme (float) denetimi sayıları |
| `kPullNear` / `kPullMost` / `kPullFade` | 0.5 / 1.0 / 0.5 | Ayaklara yapışma denetimi |
| `kRound` (watch) | 20 ms | Gönderim periyodu |
| `kWantedFor` (watch) | 30 s | Yenilenmeyen bir konunun ömrü |
| `kMaxWaiting` (watch) | 4096 | Üye başına, oyun başına bekleyen değişiklikler |

## Isıran şeyler

- `Sync`'in kilidi yoktur. Ona yalnızca oda kilidi altında, odanın işinden dokunun. Onu asla bir HTTP thread'inden çağırmayın.
- `ANSEKAI_TEMPLATE_COLUMNS` ve `template_json` aynı sütun sırasını korumalıdır. `panel_detail`, onlardan sonra 15. ve 16. sütun olarak `source` ve `graph::text` ekler.
- `panel_save` bir transaction olmadan birkaç ayrı UPDATE yapar (`kickSuspicion`, `interestRadius`, `syncObjects`, `worldId`, sonra ana olan). Ortada bir hata kısmi bir kayıt bırakır.
- `put_live` deneme çalıştırmasını bir `Draft` içinde tutmalıdır: yüklemede çöken koda karşı korur. Yayın, dünyanın sürüme dondurulduğu yerdir (id, sürüm, hash); sürümü olmayan bir dünya 409 `world_empty` verir.
- Dünya sürümü silinmiş bir sürüme geri alma 409 `world_gone` verir.
- Panel rotaları, kullanıcının sahip olmadığı oyunlar için asla 403 değil, her zaman 404 `game_not_found` yanıtlamalıdır; böylece id'ler açığa çıkmaz.
- `panel_cheats` içindeki e-postalar yalnızca bir kişiye gösterilir (`Authorization` başlığı yok, bir node üzerinde de bir kişinin ticket'ı). Bu kuralı koruyun.
- `Sync::step` içinde bozuk bir hareket o nesne için döngüyü bitirir (`break`) ve kuyruğunu temizler; eski hareketleri zararsız yapan epoch değişimidir. Epoch yönetimini değiştirirseniz, istemcinin düzeltme mantığı da değişmelidir.
- `Sync::take_back` ve `give` ikisi de epoch'u artırır ve seq'i sıfırlar; istemci authority mesajını izlemelidir.
- `watch::data_changed` commit'ten sonraya ertelenir; `cache_changed` ve `changed` burada ertelenmez (`changed`, başlık yorumuna göre realtime kodu tarafından transaction'ından sonra çağrılır).
- `watch::tell` tüm üyeleri dolaşırken global mutex'i tutar; `matches` geri çağrılarını ucuz tutun.
- Duvar saati `stamp()`, saatin çok geriye atlamadığını varsayar; compare-exchange yalnızca küçük geri adımlara karşı korur.
- `room_regions` `allowed.front()` kullanır; `regions_of` asla boş bir liste döndürmemelidir.
- Veritabanından gelen tüm zamanların saat dilimi, `ANSEKAI_TIME` aracılığıyla UTC metnidir.

## Nasıl değiştirilir

1. **Yeni bir istemci oda metodu ekleme** (örneğin `rooms.leave`): `routes.cpp` dosyasının anonim namespace'inde `static` tarzı bir işleyici yazın (imzası `join_room(access, player, params)` gibi), `client_call` içine bir `if (method == "rooms.leave")` dalı ekleyin ve `add_routes` içine `http_call(request, "rooms.leave")` çağıran bir `add_client_route(router, "POST", "/api/rooms/leave", ...)` satırı ekleyin. Gerçek iş rooms.cpp'ye aitse, fonksiyonu `rooms.hpp`'ye ekleyin ve onu çağırın. 400 dışı bir durum gerekiyorsa hata kodlarını `open_status`'a ekleyin.
2. **Yeni bir şablon ayarı ekleme** (örneğin bir sayı): yeni bir migration ile bir sütun ekleyin (eski olanı asla düzenlemeyin), onu `ANSEKAI_TEMPLATE_COLUMNS`'a ekleyin (15'in sonuna ve `panel_detail` index'lerini 15 ve 16 olarak kaydırın), `template_json`'a, `Settings`'e, `read_settings`'e, `panel_create` içindeki INSERT'e ve `panel_save` içindeki SELECT/UPDATE'e ekleyin. Sonra `rooms.cpp`'nin bir oda açarken bunu okumasını sağlayın.
3. **Hile korumasına yeni bir hile kuralı ekleme**: denetimi `Sync::check` içine (zaman ve hız için `Sync::check_speed`) ekleyin ve yeni bir `kind` ile bir `Report` döndürün; ağırlığını `Sync::step` içindeki `weight` ifadesinde seçin; `sync.hpp` içindeki `Report::kind` yorumunu güncelleyin. Gerekirse sabiti `sync.hpp`'ye ekleyin (ve yukarıdaki tabloya).
4. **Eşitlenen bir nesneye alan ekleme** (örneğin bir renk): onu `Sync::spawn` içinde okuyup doğrulayın, `Object` içinde saklayın (`sync.hpp`) ve `spawned_json`'a ekleyin (Luau okumalıysa `listing`'e de). Boyut sınırlarını koruyun. Sunucunun denetlerken kullandığı bir şey ise `Prefab` ve `read_prefabs` içine girer, ona bir istemci karar vermemelidir.
5. **Yeni bir tür veriyi izleme**: `watch.cpp` içine `cache_changed` gibi bir fonksiyon ekleyin (JSON'u bir `kind` ile oluşturun, konu metniniz için bir eşleştiriciyle `tell` çağırın), onu `watch.hpp` içinde bildirin, veriyi değiştiren modülden çağırın (transaction kullanıyorsa commit'ten sonra, `realtime::after_commit` ile) ve üyeler onu okurken `network.cpp`'nin konu metninizle `watch::want` çağırmasını sağlayın. Üye tarafı da yeni `kind`'ı anlamalıdır (belirsiz: üye tarafı bu dosyalarda değil).
