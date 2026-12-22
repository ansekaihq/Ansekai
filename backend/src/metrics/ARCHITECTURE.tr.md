# `metrics` ARCHITECTURE

English: [ARCHITECTURE.md](ARCHITECTURE.md). Okuma rehberi: [guide/tr/backend-metrics/README.md](../../../guide/tr/backend-metrics/README.md) ve [part 1](../../../guide/tr/backend-metrics/part-1.md).

Dosyalar: `src/metrics/metrics.cpp`, `include/ansekai/metrics/metrics.hpp`, `migrations/091_metrics.sql`. İsim alanı `ansekai::metrics`. Her şey serbest fonksiyonlar ve dosyaya özel global değişkenlerdir; oluşturulacak bir sınıf yoktur.

Kelimeler: **Ansekai** oyun backend'idir. **Tsunagi** altındaki io_uring ağ motorudur. **Kura** nesne deposudur. **main** merkezi sunucu, **node** (veya member) ağdaki başka bir sunucu, **home** bir oyunun yaşadığı sunucu, **room** (oda) canlı bir maç, **loop** zamanlı bir plugin adımı, **plugin** bir oyunun Luau betiği, **tick** bir oda veya loop'un tek adımı, **ticket** (bilet) node'lar arası kısa imzalı geçiş, **point** (nokta) bir dakikanın veya saatin sayılarını tutan tek JSON nesnesi.

## 1. Parçalar ve birbirleriyle konuşmaları

```
 olay tarafı (sıcak, çok thread)                zaman tarafı (tek thread)           okuma tarafı (HTTP işleyicileri)
 -------------------------------                -------------------------           --------------------------------
 request()  query()  tick()                     run(stop)                           prometheus()       -> metin
 game_call() game_error() game_run()              |  tam dakikayı bekle             admin_metrics()    -> JSON (kendi veya member)
 game_bytes() remote_ticks()                      |  take(last, dakika başı)        member_metrics()   -> JSON
 remote_room_bytes()                              |  sum_hour(saat başı) saatte 1   game_metrics()     -> JSON
        |                                         v
        v                                      PostgreSQL
 atomikler + Histogram + games haritası (mutex) metric_server, metric_games
        ^                                         ^
        +---------- take() / prometheus() okur    +---- series() okur
```

`metrics.cpp` içindeki parçalar:

- Sayma: `Histogram`, `GameCounts`, global atomikler, `games` haritası, `count_game`.
- Süreci okuma: `process` (`/proc`), `disk_used`, `live_games` (hub ve odalar).
- Nokta üretme: `server_point`, `take`, `Last`, `quantile`, `minus`.
- Katlama: `fold`, `sum_hour`, `kServerKeys`, `kGameKeys`.
- Sunma: `range_of`, `series`, `may_scrape`, `prometheus`, `admin_metrics`, `member_metrics`, `game_metrics`.
- Bağlama: `configure`, `run`, `add_routes`.

Genel API'yi kim çağırır (grep ile kontrol edildi):

| Fonksiyon | Çağıran |
|---|---|
| `request` | `http/server.cpp` (iki yer) |
| `query` | `db/database.cpp` |
| `game_call`, `game_error` | `players/routes.cpp` |
| `game_run`, `game_bytes` | `usage/usage.cpp` |
| `tick` | `loops/loops.cpp`, `rooms/rooms.cpp` (uzak oda için boş oyun id'si) |
| `remote_ticks`, `remote_room_bytes` | `rooms/network.cpp` |
| `configure`, `add_routes`, `run` | `main.cpp` (`run`, bir `std::jthread` içinde) |

Route'ların dış kullanıcıları: `/api/game/metrics` ayrıca `frontend/src/app/dashboard/games/[gameId]/activity-panel.tsx`, `mcp/mcp.cpp` tarafından okunur ve `oauth/oauth.cpp` içinde `metrics:read` kapsamına sahiptir. `/api/admin/metrics` yolunu `frontend/src/app/[admin]/admin-metrics.tsx` okur. `network/homes.cpp`, main üzerindeki `/api/game/...` isteklerini oyunun home'una iletir (yani `game_metrics` home'da çalışır).

## 2. Ana veri akışları

### 2.1 Sayma (sıcak yol)

```
HTTP cevabı      -> metrics::request(status, took)
                      requests++, server_errors/client_errors++, request_times.add(took)   (sadece atomik)
plugin çalışması -> metrics::game_run(game, failed) -> runs++, run_errors++, count_game(...)
oda/loop adımı   -> metrics::tick(game, took, late, failed) -> ticks++, late_ticks++, tick_times.add,
                                                               oyun id'si boş değilse count_game(...)
count_game: boş id -> çık; games_mutex kilitle; games.size() < kMaxGames veya id biliniyorsa -> kaydı değiştir
```

### 2.2 Bir dakika (`run` -> `take`)

```
run:  next = duvar saatinin sonraki tam dakikası; bekle (condition_variable_any, stop ile uyanır)
take(last, at = next - minute):
  live = live_games()               hub().open_by_game() (sadece uuid anahtarlar) + rooms::counts_here()
  room_bytes = rooms::take_bytes()  son seferden beri baytlar (rooms içinde sıfırlanır)
  point = server_point(...)         toplamlar eksi son toplamlar; bucket farklarından quantile
  room_sent/room_received += room_bytes
  games_mutex kilitle: oyun başına oda baytlarını ekle; counted.swap(games)   (harita yeni sayım için boşalır)
  INSERT metric_server (resolution=dakika saniyesi, at, values) ON CONFLICT DO UPDATE
  counted içinden game_points
  başka node'lardaki açık odaları SELECT et (rooms tablosu, beat_at son 30 sn) -> live[game] += rooms, players
  her live oyun için: yoksa sıfır nokta; connections, rooms, roomPlayers doldur
  her uuid oyun için INSERT metric_games, sadece oyun hâlâ varsa, ON CONFLICT DO UPDATE
```

### 2.3 Bir saat (`sum_hour`)

```
hour_start != summed ise: summed = hour_start; sum_hour(hour_start)
  server: saat satırı yoksa -> [hour_start, +1 saat) dakika satırlarını oku -> fold(kServerKeys) -> INSERT ... DO NOTHING
  oyunlar: saat satırı olmayan dakika satırları -> oyuna göre grupla -> fold(kGameKeys) -> INSERT ... DO NOTHING
  kMinutesKept dakikadan eski dakika satırlarını, kHoursKept saatten eski saat satırlarını sil (iki tablo)
```

### 2.4 Okuma

```
Prometheus --GET /metrics--> may_scrape (yerel, ya da Bearer token) --> canlı atomiklerden + process() + live_games() metin
Yönetim paneli --GET /api/admin/metrics?range=&node=--> admin_of? -> kendi series(range)
                                                    veya call_member(node, GET /api/network/metrics, ticket "-"/"-", 60 sn)
Main --GET /api/network/metrics--> member_metrics: user "-" ve game "-" ile read_ticket -> series(range)
Sahip --GET /api/game/metrics?id=&range=--> giriş yapmış mı? uuid mi? sahibi mi? -> series(range, game_id)
```

## 3. Durum ve nerede durduğu

| Durum | Nerede | Ömrü |
|---|---|---|
| `requests`, `server_errors`, `client_errors`, `queries`, `failed_queries`, `query_micros`, `ticks`, `late_ticks`, `runs`, `run_errors`, `room_sent`, `room_received` | bellek, `std::atomic<uint64_t>` | süreç başından beri toplamlar |
| `request_times`, `tick_times` | bellek, `Histogram` (atomik bucket'lar + `micros`) | süreç başından beri |
| `games` (oyun id'si başına `GameCounts`) | bellek, `games_mutex` altında `std::unordered_map` | bir dakika, `take` dışarı takas eder |
| `minute`, `disk_folder`, `token` | bellek, `configure` bir kez ayarlar | süreç |
| `Last` | `run` içinde yerel değişken | süreç (thread) |
| `summed` | `run` içinde yerel değişken | süreç |
| Noktalar | PostgreSQL `metric_server (resolution, at, values)` ve `metric_games (game_id, resolution, at, values)`, indeks `metric_games_at` | dakika satırları 48 saat, saat satırları 90 gün |
| Dosyalar | yazılan yok; `/proc/self/*` ve `storage_path` disk alanını okur | |

Bellekteki bütün durum yeniden başlatmada kaybolur; çöken dakika kaybolur, PostgreSQL'e yazılmış satırlar kalır. Her node kendi satırlarını tutar; main member'lara sorar.

## 4. Thread'ler ve kilitler

- Olay fonksiyonları herhangi bir thread'de çalışır (HTTP worker'ları, loop ve oda thread'leri). Sadece atomik veya `games_mutex` kullanırlar.
- `games_mutex` `games` haritasını korur. Sadece harita değişirken tutulur. `take`, oda baytlarını kilit altında haritaya ekler ve haritayı takas eder; bütün veritabanı işini kilitsiz yapar. Kilit tutarken asla dışarı çağrı yapma (veritabanı, başka modüller).
- `run` bir thread'e sahiptir (`main.cpp`'den `std::jthread`). Sadece condition variable için kendi özel `wait_mutex`'ini tutar; başka kimse onu almaz.
- `Histogram::read` ve sayaç okumaları tek bir atomik görüntü değildir; bir nokta bucket'larla toplamlar arasında birkaç olay kadar sapabilir.
- `/api/...` route'ları `RouteMode::Blocking` kullanır (veritabanı kullandıkları için bloklayan havuzda çalışır). `/metrics` varsayılan modu kullanır ve veritabanına dokunmaz.
- Her thread `db::thread_connection()` kullanır; hiçbir bağlantı paylaşılmaz.

## 5. Nasıl hata verir, nasıl toparlanır

- `run`, `take` ve `sum_hour` etrafında `std::exception` yakalar, stderr'e "metrics failed: ..." yazar ve sonraki dakikayı bekler. Başarısız dakika sadece eksik bir noktadır.
- `take` içinde oyun başına try bloğu yoktur: bir oyunun satırı yazılırken istisna olursa o dakikanın kalan oyun satırları yazılmaz (koddaki yorum bir oyunun hatası diğerlerini durdurmamalı der, ama kod bunu yapmaz. Belirsiz: `database.query` istisna mı atar, hata mı döner).
- `summed`, `sum_hour`'dan önce ayarlanır; `sum_hour` istisna atarsa o saat yeniden başlatmaya kadar tekrar denenmez.
- Saat satırları hiç güncellenmez (`ON CONFLICT DO NOTHING`); saati toplandıktan sonra yazılan dakika satırı saat satırında olmaz.
- Bu arada silinen oyun satır almaz (INSERT `games`'i kontrol eder).
- Bir dakikada `kMaxGames` aşılırsa fazla oyunlar o dakika için sessizce atılır.
- `process()`, tuhaf `/proc` metninde `std::stod`/`std::stoll` ile istisna atabilir; `take` içinde bunu `run` yakalar. `prometheus` içinde burada yakalanmaz (belirsiz: route katmanı yakalar mı).
- Kapalı node: `admin_metrics`, `call_member` hatasını döner; 200 olmayan veya nesne olmayan cevapta 502 `node_failed` verir.
- Saat sıçramaları: `run` dakika sınırları için duvar saatini kullanır; saat atlarsa boşluk veya tekrar olur (tekrar, `ON CONFLICT DO UPDATE` ile satırın üstüne yazar).

## 6. Güvenlik sınırları

- `/metrics`: `site::is_local(request)` doğruysa veya `Authorization: Bearer <token>` başlığı `ANSEKAI_METRICS_TOKEN`'a eşitse (`auth::same_text` ile karşılaştırılır) izin verilir. Boş token asla eşleşmez. Diğer herkes 404 `not_found` alır; route kendini gizler.
- `/api/admin/metrics`: `site::admin_of(request)` ister (gizli admin yolu ve giriş), yoksa 404. `node`, `network_members` içinden biri (veya bu node) olmalı, değilse 404 `node_not_found`.
- `/api/network/metrics`: `homes::read_ticket`'ın kabul ettiği, user `-` ve game `-` olan bir bilet ve geçerli aralık ister; yoksa 404. Main bu bileti 60 sn ömürlü üretir.
- `/api/game/metrics`: giriş yapmış kullanıcı ister (`auth::request_user`, yoksa 401), uuid biçiminde `id` ve o kullanıcı için `games::find_game` (sadece sahip) ister, yoksa 404 `game_not_found`.
- `range`, `range_of` ile kontrol edilir (sabit adlar), değilse 400 `invalid_range`. SQL her zaman bağlı parametre kullanır; biçimlenen tek SQL, `sum_hour` içinde sabit iki öğeli listeden gelen tablo adıdır.
- Güvenilen girdi: diğer modüllerin ittiği sayılar ve `rooms` tablosu. Çağıranlardan gelen oyun id'leri sadece harita anahtarı olarak kullanılır ve satır yazılmadan önce `is_uuid` ile kontrol edilir. `is_uuid` gevşek bir kontroldür (36 karakter hex ve tire); katı olan SQL'deki `::uuid` dönüşümüdür.
- `admin_metrics`, ham `range` metnini member URL'sine kodlamadan ekler; `range_of` zaten doğruladığı için sadece sabit adlar geçer.

## 7. Performans sınırları

- Saymak birkaç atomik toplamaya mal olur; oyun başına sayım kısa bir mutex kilidi ister.
- Bellek: `games`, dakikada en fazla `kMaxGames` (10000) kayıt tutar.
- Bir dakika 1 sunucu satırı + aktif oyun başına en fazla bir satır yazar. Sorgular sıralıdır, oyun başına bir tane.
- Saklama: 48 saat dakika satırı ve 90 gün saat satırı, saatte bir `sum_hour` ile silinir.
- `quantile` sadece bucket kadar kesindir: 0.25 ms ile 10000 ms arası 15 sınır; taşma kovası 20000 ms bildirir.
- `process()`, `/metrics` her taranışında ve her dakika `/proc` okur ve `/proc/self/fd` girdilerini sayar.
- `/metrics`, her taramada `live_games()` (hub ve odalar) okur.
- `ansekai_room_sent_bytes_total` ve `ansekai_room_received_bytes_total` sadece dakikada bir büyür.
- Sadece Linux (`/proc`, `sysconf`).

## 8. Nasıl test edilir

- `backend/tests/e2e/metrics.py` (`test_metrics`, `environment`): `ANSEKAI_METRICS_MINUTE=1` ve bir token ile çalışır. `/metrics` içeriğini, yerel erişimi, yabancıya 404'ü, yanlış ve doğru token'ı, istek ve sorgu içeren noktaları, çağrı içeren oyun noktalarını, sadece admin grafiklerini (admin değilse 404), geçersiz aralıkta 400'ü, başka hesapta 404'ü, `7d`'nin resolution 60 saat noktaları verdiğini kontrol eder.
- `backend/tests/e2e/rooms.py`: oyun grafikleri bir odanın baytlarını iki yönde sayar (`roomSent`, `roomReceived`).
- `backend/tests/e2e/network.py`: main, bir node üzerinde çalışan odayı sayar (`rooms`, `roomPlayers`, beat'lerden `ticks`, oda baytları).
- `backend/tests/e2e/__main__.py` adımı kaydeder ve `metrics.environment()` değerlerini geçirir.
- `backend/tests/*_test.cpp` içinde metrics için birim test yok (grep eşleşme bulmadı).

## 9. Nasıl eklenir / değiştirilir

1. **Yeni sunucu sayısı** (örneğin cache hits): anonim isim alanına atomik, `metrics.hpp` ve `metrics.cpp` içine genel fonksiyon, `Last` içine alan ve `server_point` içine `difference` ile satır, `kServerKeys` içine bir `Fold` ile anahtar, `prometheus` içine `counter(...)` ekle ve olayı gören modülden çağır. Frontend'e yeni anahtarı öğret (`frontend/src/lib/metrics.ts`, admin ve activity panelleri).
2. **Yeni oyun başına sayı**: `GameCounts` içine alan, `take` içindeki haritaya koy (hem sayılan döngü hem live döngüsündeki sıfır varsayılan), `kGameKeys`'e ekle, `count_game` kullanan genel fonksiyon ekle.
3. **Yeni aralık**: `range_of` içine dal ekle; süreyi saklama süresinin içinde tut (`kHoursKept`, `kMinutesKept`).
4. **Saklamayı değiştir**: `kMinutesKept` veya `kHoursKept` düzenle.
5. **Yeni Prometheus metriği**: `prometheus` içine `counter(...)`/`gauge(...)`, yeni bir `Histogram` için `histogram(...)` ekle.
6. **Şema değişikliği**: migration'lar sadece eklenir. `091_metrics.sql`'e asla dokunma; sonraki numarayı ekle.
7. Her değişiklikten sonra `backend/tests/e2e` içindeki metrics adımını çalıştır.
