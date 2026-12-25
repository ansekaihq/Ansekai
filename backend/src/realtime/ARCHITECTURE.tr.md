# Realtime: mimari

Realtime modülü, oyun başına bir ağaç veritabanıdır (`config/version` gibi yollarda JSON değerler) ve abone olan istemcilere değişiklikleri canlı iter. Ansekai oyun backend'idir. Tsunagi onun io_uring ağ motorudur. "Channel" (kanal) tek bir canlı istemci bağlantısıdır. "Plugin" bir oyunun sunucu tarafı Luau kodudur. "Room" canlı bir maçtır. "Loop" zamanlanmış bir iştir. "main" veritabanını tutan sunucudur.

Her fonksiyonun ayrıntısı `guide/tr/backend-realtime/part-1.md` içindedir. Dizin `guide/tr/backend-realtime/README.md` dosyasıdır.

## Parçalar ve birbirleriyle konuşmaları

| Parça | Dosyalar | İş |
|---|---|---|
| Hub | `include/ansekai/realtime/hub.hpp`, `hub.cpp` | oyun ve yol başına kanal kayıt defteri (bellekte); metni dağıtır |
| Store | `include/ansekai/realtime/realtime.hpp`, `realtime.cpp` | PostgreSQL okuma ve yazma, yol ve kural mantığı, revizyonlar, sync |
| Routes | `include/ansekai/realtime/routes.hpp`, `routes.cpp` | HTTP rotaları, `client_call`, `server_call`, sayfalama, mühürlü cursor, `HeldChanges` |

```
 taşıyıcılar (http/server.cpp WebSocket, link/server.cpp, webtransport/server.cpp)
      | hub().channel(game_id, push)       -> bağlantı başına tutulan shared_ptr<Channel>
      v
 players::socket_message / add_client_route
      v
 client_call --> parse_rules, session_player --> open_call | live_call
                                                    |             |
                                                    v             v
                                    write_value/remove_value   Channel::subscribe
                                           |                   read_page
                                       set_node / delete_node  (store, SQL)
                                           |
                                        announce  -- HeldChanges varsa kuyruğa, yoksa çalıştır:
                                           kullanım sayacı, rooms::watch::changed,
                                           hub().publish --> Channel::push_ --> taşıyıcı worker'ı
```

Hub veritabanına hiç dokunmaz. Store Hub'a hiç dokunmaz. İkisini yalnızca `routes.cpp` içindeki `announce` bağlar.

## Ana veri akışları

Bir istemcinin yazması:

```
client set {path,value,version?}
  open_call: yolun erişimi Shared olmalı (yoksa 403 read_only_path)
  write_value: data::storable, boyut <= 4096, set_node
     set_node: BEGIN; lock_game (game_storage, sonra realtime_games); version kontrolü;
               10000 düğüm limiti; next_revision (+ realtime_changes satırı, 1000'e kırp);
               realtime_nodes upsert; usage::fits_plan; COMMIT   (erken dönüş = rollback)
  announce -> publish(reader_of(access_of(path)))
```

Abone olma ve yakalama:

```
subscribe {path}: set_player(signed_in); channel.subscribe(path) ÖNCE;
                  revision = current_revision; read_page -> cevap
yolda veya altında yazma -> publish -> channel push_
yeniden bağlanma: sync {since} -> missed_changes -> changes veya reset:true
```

Önce abone olup sonra okumak, arada gelen bir yazmanın iki kez duyulması ama hiç kaybolmaması demektir.

`Hub::publish` dağıtımı: mutex altında, boş yolu, her üst öneki ve yolun kendisini dinleyen kanalları toplar (bir kanal id ile bir kez); sonra mutex dışında `push_` çağırır.

Tutulan değişiklikler (room, loop, plugin transaction'ları):

```
HeldChanges changes;   // bu thread artık duyuruları kuyruğa alır
... write_value ... (DB yazmaları, announce kuyruğa girer)
transaction.commit();
changes.release();     // kuyruktaki duyurular şimdi çalışır
// hata olursa: yıkıcı kuyruğu atar, commit edilmemiş değişikliği kimse duymaz
```

## Durum ve nerede durduğu

| Durum | Nerede | Not |
|---|---|---|
| Değerler | `realtime_nodes` tablosu (game_id, path COLLATE "C", value jsonb, version, updated_at) | migration `backend/migrations/013_realtime.sql` |
| Revizyon ve düğüm sayısı | `realtime_games` tablosu | satır aynı zamanda yazma kilididir |
| Son değişiklikler | `realtime_changes` tablosu | oyun başına son 1000, sync için |
| Kurallar | oyunun modül ayar JSON'u (`defaultAccess`, `paths`), `games::set_module_settings` ile | her çağrıda `parse_rules` ile okunur |
| Dinleyiciler | `Hub::games_` (oyun -> yol -> id -> `weak_ptr<Channel>`) | yalnızca bellek, yeniden başlatmada kaybolur; istemci yeniden abone olur ve sync yapar |
| Bağlantı sayıları | `Hub::open_`, `Hub::by_game_` | bellek |
| Tutulan kuyruk | `routes.cpp` içinde thread-local `t_held_changes` | thread başına |
| Dosyalar | yok | |

## Thread'ler ve kilitler

- `Hub::mutex_`, `games_`, `next_id_` ve her kanalın `paths_` kümesini korur. `Hub::count_mutex_`, `by_game_` sayacını korur (ayrı kilit). `Hub::open_` ve `Channel::player_until_` atomiktir.
- Hub mutex'i tutulurken `push_` asla çağrılmaz (ölen bir kanal yıkıcısında mutex'i tekrar alır). Hub yalnızca weak pointer tutar; böylece ölü bağlantıları hayatta tutmaz. Push fonksiyonları işi taşıyıcının worker döngüsüne gönderir (örneğin `http/server.cpp` içinde `worker.loop.post`), yani `push_` herhangi bir thread'den çağrılabilir.
- Veritabanı: her yazma `lock_game` üzerinden geçer (önce oyunun sayaçlarında, sonra satırında `FOR UPDATE`, verisinin her yazmasındaki sıra). Bir oyunun yazmaları sıraya girer ve revizyonlar atlamaz. Farklı oyunlar birbirini beklemez.
- `HeldChanges` thread'e özeldir. Bir thread'de iki tanesini iç içe kullanmak desteklenmez (kurucu kuyruğu temizler, içteki yıkıcı dıştaki tutmayı durdurur).

## Nasıl bozulur ve nasıl toparlanır

- `set_node` ve `delete_node` içinde erken dönüş (çakışma, çok fazla yol, depolama dolu, silinen yok) commit olmadığı anlamına gelir; `Transaction` rollback yapar.
- Sunucu yeniden başlarsa dinleyiciler kaybolur. İstemciler yeniden bağlanır ve `sync {since}` çağırır; değişiklikleri ya da `reset: true` alır.
- İstemci çok eskiyse (ilk kaçırılan değişiklik kırpılmış ya da 200'den fazla değişiklik): `reset: true`. İstemcinin revizyonu sunucununkinden büyükse (oyun yeniden başlamış): yine `reset`.
- Subscribe ile yazma yarışırsa: çift teslim olur, kayıp olmaz.
- Transaction başarısız olursa `HeldChanges` kuyruğunu atar. Kod `release()` çağırmayı unutursa bildirimler sessizce kaybolur.
- İptal edilen token, `Players` değişikliklerini en çok 60 sn daha duyar (`kPlayerGrace`).

## Güvenlik sınırları

- Oyun istemcisi çağrıları oyun anahtarı ister (`players::request_access`, yoksa 401 `invalid_key`) ve `players::check_gate` geçmelidir. HTTP gövdeleri JSON nesnesi olmalı.
- Yola göre `Access`: `Server` yolları istemciye yok gibi görünür (404) ve ona hiç yayınlanmaz; `Players` geçerli token ister; yazmak için `Shared` gerekir. Kurallar istisnasız ayrıştırılır; bilinmeyen isimler `Public` olur, yani yazım hatası bir yolu açar (panelin kural kaydetmesi bilinmeyen isimleri reddeder).
- Panel rotaları giriş yapmış panel kullanıcısı ve sahip olunan oyun ister (`games::find_game`). Panel ve plugin'ler (`server_call`) erişim kurallarını yok sayar.
- Girdi kontrolleri: `valid_path`, değer için `data::storable`, 4096 bayt boyut, en çok 200 kural, sayfa boyutu limitleri.
- Mühürlü cursor: sayfa oyuncunun okuyamadığı bir yolda durursa cursor, oyunun token secret'ından HMAC-SHA256 ile türetilen anahtarla AES-256-GCM şifrelenir, oyuna ve önek yoluna bağlanır. `~` ile başlar (yolda asla geçerli olmaz). Secret değişirse eski cursor'lar ölür.
- Plan depolaması: cloud saves dolunca `usage::fits_plan` yazmayı durdurur (403 `storage_full`).
- `rooms::watch::changed`, `Server` yolları dahil her değişikliği duyar (yalnızca sunucu tarafı). Modül istemcilere açık değilse (`sdk_access` false) hub'a hiçbir şey yayınlanmaz.

## Performans limitleri

Kanal başına 32 abone yol; oyun başına 10000 düğüm; değer başına 4096 bayt; yol 256 karakter, derinlik 16'nın altı; sync 1000 değişiklik hatırlar ve 200'den fazla kaçırılırsa vazgeçer; sayfa varsayılan 100, en çok 200, en çok 2000 yol tarar (200'lük gruplar); panel çocukları en çok 200 (her biri için bir ek sorgu, `list_children`); delete-tree çağrı başına 200 düğüm siler. Bir oyunda aynı anda tek yazıcı (satır kilidi). `publish` maliyeti üst önek sayısı artı bulunan dinleyicilerdir. Kullanım sayaçları yazılan baytı ve okunan baytı sayar (boyut çarpı ulaşılan dinleyici).

## Nasıl test edilir

- `backend/tests/realtime_test.cpp` (birim, `backend/tests/CMakeLists.txt` içinde kayıtlı): `test_paths` (`valid_path`), `test_rules` (`parse_rules`, `access_of`), `test_frames` (WebSocket çerçeve okuma; realtime kodunun kendisi değil), `test_hub` (publish, üst yollar, reader'lar, başka oyunlar), `test_hub_threads` (`Hub` üzerinde thread'ler, sanitizer'lar izler).
- `backend/tests/e2e/realtime.py`: `test_realtime` HTTP ve soket rotalarını gerçek sunucu ve veritabanıyla dener.
- Ona dokunan diğer e2e dosyaları: `usage.py`, `kumi.py`, `soak.py`, `latency.py`, `webtransport_browser.cjs`. Bkz. `backend/tests/ARCHITECTURE.md`.

## Nasıl eklenir veya değiştirilir

1. Yeni erişim seviyesi: `realtime.hpp` içinde `Access`; `realtime.cpp` içinde `access_from`, `known_access`, `reader_of`; `routes.cpp` içinde `access_name`, `can_read` ve `open_call` içindeki Shared kontrolü; panel arayüzü.
2. Yeni istemci metodu (örneğin `realtime.count`): `open_call` içine dal (kanal gerekiyorsa `live_call` ve adını `client_call` içindeki `live` testine ekle), `add_routes` içine rota satırı, `realtime.hpp` içinde bildirilen bir store fonksiyonu; `client_call` içinde ölçülüp ölçülmeyeceğine karar ver.
3. Limit değiştirme: sabitleri düzenle (`kMaxValueSize`, `kMaxPaths`, ...). Plan sayacını ve SDK dokümanlarını kontrol et. Eski migration'ı asla düzenleme; tablo değişikliği için yeni numaralı migration ekle.
4. Yeni transaction'lı koddan bildirim: yazmalardan önce `realtime::HeldChanges changes;`, sonra `transaction.commit()`, sonra `changes.release()`. Kendi yan etkilerin için `after_commit`, thread'in beklemesi gereken şeyler için `after_told` kullan.
5. Canlı bağlantılı yeni taşıyıcı: `hub().channel(game_id, push)`, `shared_ptr`'i bağlantı ömrü boyunca tut, `client_call`'a ver.
6. Dokunulan her repoda Unreleased altına bir CHANGELOG satırı ekle.

Bilinen keskin kenar: `server_call`, `realtime.get`, `realtime.list` veya `realtime.set` olmayan her metodu silme sayar; yalnızca dört bilinen adı ver.
