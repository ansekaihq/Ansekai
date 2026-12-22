# backend-metrics — bölüm 1: metrics.hpp ve metrics.cpp

## Bu bölüm nedir

Ansekai bir oyun backend'idir: oyun istemcilerinin konuştuğu bir sunucu. Tsunagi, altındaki io_uring ağ motorudur. Kura, nesne deposudur. Bu modül sunucunun "sayaç ve grafik" kısmıdır. Sunucunun yaptıklarını sayar (istekler, veritabanı sorguları, oyun çağrıları, plugin çalıştırmaları, oda ve loop adımları, baytlar) ve sayıları grafiğe çevirir.

Ondan iki şey çıkar. Birincisi, her dakika sayılar PostgreSQL'de saklanan bir "nokta"ya (point) dönüşür (`metric_server` ve `metric_games` tabloları, `migrations/091_metrics.sql` ile oluşturulur). Yönetim tarafı ve her oyun sahibi bu noktaları grafik olarak okur. İkincisi, `/metrics` route'u ham sayıları Prometheus metin biçiminde gösterir; bunu tarayan (scrape) bir Prometheus sunucusu içindir.

Terimler: "node" veya "member", ağdaki tek bir sunucudur. "main", ağı yöneten node'dur; diğerleri ona sorar ya da ona cevap verir. "Room" (oda), oyuncuların bulunduğu canlı bir maçtır. "Loop" (döngü), bir zamanlayıcıyla çalışan plugin adımıdır. "Plugin", bir oyunun Luau betiğidir. "Tick", bir oda veya loop'un tek adımıdır. "Home" (ev), bir oyunun üzerinde yaşadığı sunucudur. "Ticket" (bilet), bir node'un diğerine gönderdiği kısa, imzalı bir geçiştir.

Saymak ucuzdur: birkaç atomik toplama. Oyun başına sayım, kısa bir mutex kilidi alır.

## Baştan sona nasıl çalışır

```
other modules                    metrics (this module)                      PostgreSQL
-------------                    ---------------------                      ----------
http/server  -> request()  --+
db/database  -> query()    --+-> atomic counters + histograms
usage        -> game_*()   --+-> games map (mutex) of GameCounts
loops/rooms  -> tick()     --+
rooms/network-> remote_*() --+

main.cpp: configure(config) once, add_routes(router), jthread run(stop)

run() every whole minute:
   take()      -> difference to last point -> INSERT metric_server (1 row)
                                           -> INSERT metric_games (1 row per game)
   once per hour: sum_hour() -> fold minute rows into an hour row, delete old rows

Readers:
   GET /metrics               -> prometheus()      (raw totals)
   GET /api/admin/metrics     -> admin_metrics()   (this node, or asks another node)
   GET /api/network/metrics   -> member_metrics()  (answers the main, ticket needed)
   GET /api/game/metrics      -> game_metrics()    (game owner)
```

Bir dakikanın ayrıntıları: `take` canlı durumu okur (oyun başına açık soketler, buradaki odalar), odalardan son seferden beri biriken baytları ister (`take_bytes`), `server_point` ile sunucu noktasını kurar (sayaçlar başlangıçtan beri toplamdır, yani bir dakika "şimdi eksi son" demektir), oyun başına haritayı kilit altında dışarı takas eder (swap) ki sayım devam edebilsin, sunucu satırını yazar, başka sunucularda çalışan odaları (`rooms` tablosundan) ekler ve her oyun için bir satır yazar.

Bir saatin ayrıntıları: yeni bir saat geçtiğinde `sum_hour` o saatin dakika satırlarını okur, anahtar başına katlar (toplam, ortalama veya en büyük) ve bir saat satırı yazar. Sonra 48 saatten eski dakika satırlarını ve 90 günden eski saat satırlarını siler.

## Dosyalar

### `Ansekai/backend/include/ansekai/metrics/metrics.hpp` — genel API

Başlık yalnızca `core/config.hpp` (`Config` için) ve `http/router.hpp` (`Router` için) dosyalarını include eder. Tüm fonksiyonlar `ansekai::metrics` namespace'indedir. Hepsi serbest (free) fonksiyondur; oluşturulacak bir nesne yoktur.

#### `void request(int status, std::chrono::microseconds took)`
Cevaplanan bir isteği sayar. `status` HTTP durum kodudur, `took` isteğin okunmasından beri geçen süredir. Çağıranlar: `http/server.cpp` (iki yerde: kuyruk süreli normal yol ve `started` sonrasındaki ikinci yol). Yan etkiler: yalnızca atomikler.

#### `void query(std::chrono::microseconds took, bool failed)`
Bir PostgreSQL sorgusunu sayar. Çağıran: `db/database.cpp`, her sorgudan sonra.

#### `void game_call(const std::string &game_id, bool refused)`
Bir oyun istemcisinden gelen çağrı bir modüle ulaştı. `refused`, bir limit hayır dediğinde true olur. Çağıran: `players/routes.cpp` (`verdict.status != 0` geçirir).

#### `void game_error(const std::string &game_id)`
Bir oyun için bir şey ters gitti (plugin çökmesi, başarısız çağrı). Çağıran: `players/routes.cpp`.

#### `void game_run(const std::string &game_id, bool failed)`
Bir plugin çalıştırması. Çağıran: `usage/usage.cpp`.

#### `void tick(const std::string &game_id, std::chrono::microseconds took, bool late, bool failed)`
Bir oda veya loop'un tek adımı. `late`, adımın kendisine verilen süreden uzun sürdüğü anlamına gelir. Boş `game_id` yalnızca sunucu için sayılır (rooms bunu `remote_room` için kullanır). Çağıranlar: `loops/loops.cpp`, `rooms/rooms.cpp`.

#### `void remote_ticks(const std::string &game_id, int64_t ticks, int64_t late, int64_t failed)`
Bu oyunun bir odasının başka bir sunucuda çalıştırdığı adımlar; odanın beat'i (periyodik mesaj) ile bildirilir. Yalnızca oyun için sayılırlar; diğer sunucu bunları kendisi için sayar. Çağıran: `rooms/network.cpp`.

#### `void remote_room_bytes(const std::string &game_id, int64_t sent, int64_t received)`
Uzak bir odanın oyuncularının gönderdiği ve aldığı baytlar. Çağıran: `rooms/network.cpp`.

#### `void game_bytes(const std::string &game_id, int64_t read, int64_t written)`
Oyun istemcilerinden okunan ve onlara yazılan baytlar. Çağıran: `usage/usage.cpp` (bir kez yalnızca read ile, bir kez yalnızca written ile çağrılır).

#### `void configure(const core::Config &config)`
Ayarları okur. Çağıran: `main.cpp`, başlangıçta bir kez.

#### `void run(std::stop_token stop)`
Her dakika bir nokta alan döngü. Durdurma istenene kadar mevcut thread'i bloke eder. Çağıran: `main.cpp` bunu bir `std::jthread` içinde çalıştırır.

#### `void add_routes(http::Router &router)`
Dört route'u kaydeder. Çağıran: `main.cpp`.

### `Ansekai/backend/src/metrics/metrics.cpp` — tüm kod

Global sabitler anonim namespace'in dışında durur; yardımcılar içinde; genel fonksiyonlar en altta, `ansekai::metrics::name` olarak tanımlanır.

#### Sabitler `kBuckets`, `kBucketMs`, `kMinutesKept`, `kHoursKept`, `kMaxGames`
Aşağıdaki tabloya bakın. `kBucketMs`, histogram üst sınırlarıdır (milisaniye cinsinden); sonuncudan sonra, daha büyük her şeyi tutan bir ekstra kova (bucket) vardır.

#### `enum class Fold { Sum, Average, Max }`
60 dakikanın sayılarının bir saat sayısına nasıl dönüşeceği. Örnek: istekler toplanır, bellek en büyüğü alır, p50 ortalamayı alır.

#### `kServerKeys` ve `kGameKeys`
Sunucu noktası ve oyun noktası için (anahtar, Fold) listeleri. `fold` bunları kullanır; bu yüzden burada olmayan bir anahtar saat satırlarında kaybolur. Sunucu anahtarları: requests, errors, clientErrors, p50, p95, p99, queries, queryFailed, queryMs, cpu, memory, fds, threads, disk, connections, rooms, roomPlayers, ticks, lateTicks, tickP95, runs, runErrors, roomSent, roomReceived. Oyun anahtarları: calls, refused, errors, runs, ticks, lateTicks, read, written, connections, rooms, roomPlayers, roomSent, roomReceived.

#### `struct Histogram`
Sürelerin kovalardaki sayıları; Prometheus histogram'ı ile aynı sınırlara sahiptir. Üyeler: `counts` (atomik dizisi, kBuckets+1) ve `micros` (tüm sürelerin toplamı).
- `add(took)`: süreyi ms'ye çevirir, sınırı değerden büyük veya eşit olan ilk kovayı bulur (`upper_bound` ile `value <= bound`), onu artırır ve `micros`'a mikrosaniyeyi ekler (negatif değerler toplam için 0 olur). Kilitsizdir (lock free).
- `read()`: tüm sayıları düz bir diziye kopyalar. Tek bir atomik anlık görüntü değildir; bu yüzden kovalar arasında sayılar çok az farklı olabilir.

#### `double quantile(counts, share)`
Kova sayılarından bir dakikanın nicelini (quantile) verir (örneğin 0.95). İstenen sıranın düştüğü kovanın üst sınırını döndürür. Yani p95 kesin bir süre değil, bir kova sınırıdır. Boş sayılar 0 döndürür. Taşma kovası `kBucketMs.back() * 2` (20000 ms) döndürür. Örnek: 100 istek, 95'i 5 ms altında: p95 5 olur.

#### `struct GameCounts`
Geçerli dakika için oyun başına düz int64 sayaçlar: calls, refused, errors, runs, ticks, late_ticks, read, written, room_sent, room_received. Oda gönderilen/alınan baytları, odalarının oyuncuları için, nerede çalışırlarsa çalışsınlar geçerlidir.

#### Global durum
`request_times`, `tick_times` (histogramlar); atomikler `requests`, `server_errors`, `client_errors`, `queries`, `failed_queries`, `query_micros`, `ticks`, `late_ticks`, `runs`, `run_errors`, `room_sent`, `room_received`. Bunlar süreç başlangıcından beri toplamlardır (Prometheus toplam ister). `games_mutex`, `games` haritasını korur. `minute` (varsayılan 60 sn), `disk_folder` ("storage") ve `token`, `configure` tarafından ayarlanır.

#### `GameCounts &game(const std::string &game_id)`
`games` içindeki girdiyi döndürür (yoksa oluşturur). Çağıran `games_mutex`'i tutmalıdır.

#### `template count_game(game_id, change)`
Boş id'yi atlar. Kilitler ve `change`'i, oyunun girdisi üzerinde yalnızca harita `kMaxGames` girdiden azsa veya bu oyun zaten varsa çalıştırır. Böylece sahte oyun id'lerinin seli haritayı sınırsız büyütemez; fazla oyunlar o dakika için atılır.

#### `struct Process` ve `Process process()`
Süreç durumunu Linux `/proc` üzerinden okur: CPU saniyeleri (`/proc/self/stat` içindeki utime + stime, `sysconf(_SC_CLK_TCK)`'e bölünür), thread sayısı, resident bellek (`/proc/self/statm` sayfaları çarpı sayfa boyutu) ve açık dosya tanıtıcısı (file descriptor) sayısı (`/proc/self/fd` girdileri). Program adı boşluk içerebileceği için stat satırı son `)` işaretinden sonra ayrıştırılır. Ayrıştırma başarısız olursa değerler 0 kalır. `std::stod/stoll` tuhaf girdide fırlatabilir (throw); `take` bir try bloğunun içindedir, ama `prometheus` değildir (belirsiz: route katmanının bunu yakalayıp yakalamadığı).

#### `double disk_used()`
`disk_folder`'ın bulunduğu diskin kullanılan yüzdesi, `std::filesystem::space` ile. Hata veya sıfır kapasitede 0 döndürür.

#### `bool is_uuid(std::string_view)`
36 karakterlik, onaltılık rakam ve tirelerden oluşan bir metin için true döndürür (gevşek bir kontrol, katı bir UUID ayrıştırması değil). Oyun olmayan anahtarları oyun satırlarından uzak tutmak ve `id` sorgusunu doğrulamak için kullanılır.

#### `struct Live` ve `live_games()`
`Live`, bir oyun için connections, rooms, room_players değerlerini tutar. `live_games`, `realtime::hub().open_by_game()` (yalnızca uuid anahtarlar; bir odanın soketinin anahtarı oda ve oyuncudan oluşur, uuid değildir, bu yüzden atlanır ve odayla birlikte sayılır) ve `rooms::counts_here()` ile bir harita doldurur.

#### `struct Last`
Önceki noktanın gördükleri: son toplamlar, iki kova dizisi, son CPU saniyeleri ve bir steady clock zamanı. Bir dakika, aradaki farktır.

#### `minus(now, before)`
Kova dizilerinin eleman eleman çıkarılması.

#### `double rounded(double)`
İki ondalığa yuvarlar.

#### `json server_point(Last &last, live, room_bytes)`
Bir sunucu dakikasının JSON'unu kurar. `now - last` döndüren ve `last`'ı aynı adımda güncelleyen (`std::exchange`) `difference` lambda'sını kullanır. CPU yüzdesi, kullanılan CPU saniyesi bölü geçen saniye bölü çekirdek sayısıdır (`hardware_concurrency`, en az 1). `queryMs` ortalama sorgu süresidir (ms), sorgu yoksa 0. Odalar ve oda oyuncuları `live` içinden toplanır. `connections`, `hub().open()` ile gelir. Kova dizileri, CPU ve zaman en sonda `last` içine kaydedilir. Dikkat: kova ve CPU alanları en sonda güncellenir, sayaçlar ise okundukça güncellenir.

#### `std::string timestamp(Clock::time_point)`
Epoch saniyelerini metin olarak verir; `to_timestamp($n)` parametresi olarak kullanılır.

#### `void take(Last &last, Clock::time_point at)`
Bir dakikanın noktasını yazar (akışa bakın). Adımlar: canlı oyunlar; `rooms::take_bytes()`; sunucu noktası; oda baytlarını global oda sayaçlarına ve her oyunun girdisine ekle (`kMaxGames`'e uyarak); kilit altında `games.swap` ile yerel bir haritaya al; `metric_server` içine `ON CONFLICT (resolution, at) DO UPDATE` ile INSERT; sayılan her oyun için bir oyun noktası kur; `rooms` tablosunda bu node'dan farklı bir `node`'a sahip, node'u boş olmayan ve `beat_at`'i son 30 sn içinde olan açık odaları sorgula, oyuna göre grupla ve `live`'a ekle (bunlar yalnızca oyun için sayılır, sunucu için değil); `live` içindeki her oyunun bir noktası (sıfırlanmış) olduğundan emin ol ve connections, rooms, roomPlayers alanlarını doldur; sonra oyun hâlâ varsa (`WHERE EXISTS (SELECT 1 FROM games ...)`) `metric_games` içine oyun başına INSERT yap, çakışmada upsert. Uuid olmayan id'ler atlanır. `db::thread_connection()` kullanılır. Bir yorum, başarısız bir oyunun diğerlerini durdurmaması gerektiğini söyler (belirsiz: kodda oyun başına try bloğu yoktur; bu yüzden fırlatılan bir istisna o dakikanın geri kalanını durdurur ve `run` içinde yakalanır).

#### `json fold(points, keys)`
Birçok noktayı tek noktaya katlar. Her anahtar için toplar, en yükseği izler, görülen sayıların adedini tutar. Sum toplamı, Max en yükseği, Average ortalamayı verir (ortalama 2 ondalığa yuvarlanır; diğerleri tamsayıya). Anahtarı olmayan noktalar yok sayılır.

#### `void sum_hour(Clock::time_point hour_start)`
`hour_start`'ta başlayan saat için saat satırını oluşturur. Sunucu: saat satırı yoksa, saatin dakika satırlarını oku, `kServerKeys` ile kat, `ON CONFLICT DO NOTHING` ile ekle. Oyunlar: henüz saat satırı olmayan oyunların dakika satırlarını seç, oyuna göre grupla, `kGameKeys` ile kat, ekle. Sonra sil: iki tabloda da `kMinutesKept` dakikadan eski dakika satırları ve `kHoursKept` saatten eski saat satırları. Tablo adı, sabit iki öğelik bir listeden SQL'e biçimlendirilir; yani kullanıcı girdisi değildir. `json::parse(..., false)` kötü metinde fırlatmaz; atılmış (discarded) bir değer verir (`fold` bunu yok sayar).

#### `struct Range` ve `std::optional<Range> range_of(name)`
Bir aralık adını bir çözünürlüğe ve bir süreye eşler. "1h": dakika noktaları, 1 saat. "24h" veya boş: dakika noktaları, 24 saat. "7d", "30d", "90d": saat noktaları. Başka her şey `nullopt` verir. Not: `minute` yapılandırmayla değiştirilebilir (testler bunu bir saniye yapar), bu yüzden "bir saat" `minute * 60`'tır.

#### `json series(const Range &range, const std::string &game_id = "")`
Şimdi eksi süre'den beri olan noktaları zaman sırasıyla `metric_server` (oyun id'si yok) veya `metric_games` (tek oyun) tablosundan okur. Her noktaya epoch milisaniye cinsinden `at` verilir. `{resolution, span, points}` döndürür.

#### `bool may_scrape(const Request &)`
İstek yerelse (`site::is_local`) veya `Authorization: Bearer <token>` yapılandırılmış token'a eşitse true döndürür; karşılaştırma `auth::same_text` ile yapılır (adından anlaşıldığı kadarıyla sabit zamanlı tarzda karşılaştırma). Boş token asla eşleşmez.

#### `Response prometheus(const Request &)`
`/metrics` route'u. İzin yoksa 404 `not_found` döndürür (route kendini göstermesin diye). Metni `line` (HELP ve TYPE satırları), `histogram`, `counter`, `gauge` lambda'larıyla kurar. Metrik adları: `ansekai_requests_total{class=ok|4xx|5xx}`, `ansekai_request_duration_seconds`, `ansekai_tick_duration_seconds` (kova sınırları saniyeye çevrilir, `+Inf`, `_sum`, `_count` ile), `ansekai_db_queries_total`, `ansekai_db_query_failures_total`, `ansekai_db_query_seconds_total`, `ansekai_ticks_total`, `ansekai_late_ticks_total`, `ansekai_plugin_runs_total`, `ansekai_plugin_failures_total`, `ansekai_room_sent_bytes_total`, `ansekai_room_received_bytes_total` (bu ikisi dakikada yalnızca bir kez artar), gauge'lar `ansekai_connections`, `ansekai_rooms`, `ansekai_room_players`, `ansekai_disk_used_ratio` (0 ile 1 arası), `process_cpu_seconds_total`, `process_resident_memory_bytes`, `process_open_fds`, `ansekai_threads`. İçerik türü `text/plain; version=0.0.4; charset=utf-8`'dir. "ok" sınıfı, toplamdan 4xx ve 5xx çıkarılarak bulunur; yani 1xx/3xx de ok sayılır.

#### `Response admin_metrics(const Request &)`
`/api/admin/metrics` route'u, Blocking modu. `site::admin_of(request)` gerekir, yoksa 404. `range` sorgusu (bilinmiyorsa 400 `invalid_range`) ve isteğe bağlı `node`. Node adlarını `network_members` tablosundan listeler (role, joined_at, name sırasıyla); boşsa bu node'un adını kullanır. `node` boşsa veya bu node ise, yerel veriden `{node, nodes, series}` döndürür. Node listede yoksa 404 `node_not_found`. Aksi halde o üyeyi `network::homes::call_member` ile, `GET /api/network/metrics?range=...` ve user `-`, game `-` olan 60 sn'lik bir ticket ile çağırır. Başarısız bir çağrı kendi hatasını döndürür; 200 olmayan durum veya nesne olmayan gövde 502 `node_failed` verir. Not: range metni verildiği gibi iletilir (URL kodlaması yapılmaz).

#### `Response member_metrics(const Request &)`
`/api/network/metrics` route'u, Blocking. Main'in bir üyeye sormasında kullanılır. `homes::read_ticket`'ten geçerli bir ticket gerekir (user ve game ikisi de `-`) ve geçerli bir range; aksi halde 404. Bu node'un `series` verisini JSON olarak döndürür.

#### `Response game_metrics(const Request &)`
`/api/game/metrics` route'u, Blocking. User yoksa (`auth::request_user`) 401 `not_signed_in`. `id` uuid biçiminde olmalı ve kullanıcıya ait olmalı (`games::find_game`), yoksa 404 `game_not_found`. Geçersiz range 400 verir. O oyunun series verisini döndürür. Yorum, main'in isteği oyunun home'una gönderdiğini söyler (yönlendirme başka yerde yapılır; belirsiz: nerede).

#### `metrics::request`, `query`, `game_call`, `game_error`, `game_run`, `tick`, `remote_ticks`, `remote_room_bytes`, `game_bytes`
Yukarıdaki API'nin tanımları. Önemli ayrıntılar: `request`, status >= 500 için `server_errors`'a ve 400-499 için `client_errors`'a ekler. `game_run` ayrıca global `runs` ve `run_errors` değerlerini artırır, başarısızsa oyuna bir hata ekler. `tick` global ticks, late ticks ve tick histogram'ını her zaman artırır; oyun sayımı yalnızca `game_id` boş değilse yapılır; başarısız bir tick oyuna bir hata ekler. `remote_*` yalnızca oyun haritasına dokunur. Diğerleri yalnızca oyun için sayar.

#### `metrics::configure`
`minute` değerini `config.metrics_minute_seconds`'tan, `disk_folder` değerini `storage_path`'ten (varsayılan "storage"), `token` değerini `metrics_token`'dan ayarlar.

#### `metrics::run`
Döngü: duvar saatinden bir sonraki tam dakika sınırını hesapla (böylece tüm node'lar hizalanır), durdurmada uyanan bir condition variable ile o ana kadar bekle; durdurulduysa dön. Sonra `take(last, next - minute)` (nokta, az önce biten dakikanın başlangıcıyla damgalanır). Sonra son tam saatin başlangıcını hesapla; `summed`'dan farklıysa `sum_hour` çağır. Her `std::exception` stderr'e "metrics failed: ..." olarak yazılır ve döngü devam eder. Not: `summed` değişkeni `sum_hour` çalışmadan önce ayarlanır; bu yüzden `sum_hour` fırlatırsa o saat yeniden başlatmaya kadar tekrar denenmez (eksik saat satırı, yeniden başlatma olmadıkça oluşturulmaz).

#### `metrics::add_routes`
`GET /metrics` (varsayılan mod) ve üç `/api/...` route'unu `RouteMode::Blocking` ile kaydeder (veritabanını kullanırlar).

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `kBuckets` | 15 | Sınırlı histogram kovalarının sayısı (bir de taşma kovası var) |
| `kBucketMs` | 0.25 ... 10000 ms | Kovaların üst sınırları |
| `kMinutesKept` | 48*60 | Dakika noktaları iki gün saklanır |
| `kHoursKept` | 90*24 | Saat noktaları üç ay saklanır |
| `kMaxGames` | 10000 | Bir dakikada sayılan en fazla oyun |
| `ANSEKAI_METRICS_MINUTE` (`metrics_minute_seconds`) | 60, en az 1 | Bir "dakika"nın saniye cinsinden uzunluğu; testler bunu 1 yapar |
| `ANSEKAI_METRICS_TOKEN` (`metrics_token`) | boş | Uzak bir Prometheus için Bearer token; boş, yalnızca yerel demektir |
| `storage_path` | boşsa "storage" | Disk kullanımı raporlanan klasör |
| Uzak oda penceresi | 30 sn | Yalnızca son 30 sn içinde beat'i olan odalar sayılır |
| Üye ticket ömrü | 60 sn | Üye metrik çağrıları için ticket |
| Range adları | 1h, 24h (varsayılan), 7d, 30d, 90d | 1h ve 24h dakika noktalarını, diğerleri saat noktalarını kullanır |

## Dikkat edilecek tuzaklar

- Sayaçlar başlangıçtan beri toplamdır; bir nokta farktır. Yeniden başlatmadan sonra `Last` sıfırdan başlar, sayaçlar da yeniden başlar; yani sorun yok. Ama `Last`, `run` içinde oluşturulur; bu yüzden ilk dakikadan önceki sayımlar ilk noktaya girer.
- `quantile` bir kova sınırı verir; bu yüzden hızlı isteklerin p50'si her zaman 0.25, 0.5 gibi değerlerdir, gerçek bir süre değil. Saatlik p50 bu değerlerin ortalamasıdır.
- `kServerKeys` ve `kGameKeys`, `take`'in yazdığı her anahtarı içermelidir, yoksa saat satırları onu kaybeder. Bir noktaya anahtar eklerseniz, doğru Fold ile listeye de ekleyin.
- Migration'lar yalnızca eklenir (append-only): `091_metrics.sql`'i asla düzenlemeyin; şema değişiklikleri için yeni bir numara kullanın.
- `games_mutex` yalnızca harita değişikliklerinin etrafında tutulur; kilit tutulurken asla dışarı (veritabanı, diğer modüller) çağrı yapmayın. `take`, sorgular sırasında kilit tutmamak için önce haritayı dışarı takas eder.
- Bir dakikada `kMaxGames`'i aşan oyunlar sessizce sayılmaz.
- Başka sunucudaki odalar oyun için `rooms` tablosu üzerinden sayılır, ama tick/baytları `remote_ticks`/`remote_room_bytes` ile gelir; sunucu toplamları bunları içermez.
- `room_sent`/`room_received` global sayaçları dakikada yalnızca bir kez artar, çünkü odalar baytlarını o zaman verir.
- `/proc` okuma yalnızca Linux'ta çalışır.
- Bu arada silinen bir oyun satır almaz (INSERT `games` tablosunu kontrol eder).
- Saat toplamı, saat sınırında yapılan `take` ile aynı döngü turunda, saatin son dakika satırı yazıldıktan hemen sonra çalışır; bu yüzden normalde eksik bir şey olmaz. Ama saat satırı asla güncellenmez (`ON CONFLICT DO NOTHING`); bu yüzden sonradan yazılan bir dakika satırı (örneğin başarısız bir turdan veya geç bir yeniden başlatmadan sonra) kaçırılır. Ayrıca `summed` boş başlar; bu yüzden bir başlangıçtan sonraki ilk tur her zaman önceki saati toplar (saat satırı zaten varsa etkisizdir).
- `/metrics`, dışarıdan gelenlere bilerek 401/403 değil 404 cevabı verir.

## Nasıl değiştirilir

1. Yeni bir sunucu sayısı ekleme (örneğin "cache hits"): anonim namespace'e atomik bir global ekleyin, `metrics.hpp`'ye genel bir fonksiyon ekleyip `metrics.cpp`'de tanımlayın; `Last`'a bir alan ve `server_point`'e `difference` kullanan bir satır ekleyin; anahtarı bir `Fold` ile `kServerKeys`'e ekleyin; `prometheus`'a bir sayaç ekleyin; fonksiyonu olayı gören modülden çağırın. Yönetim Docs/frontend grafiğine yeni anahtar öğretilmelidir (belirsiz: frontend'in anahtarları nerede okuduğu).
2. Yeni bir oyun başına sayı ekleme: `GameCounts`'a bir alan ekleyin, `take` içinde kurulan haritaya ekleyin (hem sayılan döngüye hem de `live` döngüsündeki sıfırlanmış varsayılana), `kGameKeys`'e ekleyin ve `count_game` çağıran genel bir fonksiyon ekleyin.
3. Yeni bir range ekleme (örneğin "14d"): `range_of` içine çözünürlük ve süreyle bir dal ekleyin; süreyi saklama süresinin içinde tutun (saat noktaları için `kHoursKept`, dakika noktaları için `kMinutesKept`).
4. Saklama süresini değiştirme: `kMinutesKept` veya `kHoursKept` değerini düzenleyin; `sum_hour` silmeyi bunlara göre yapar.
5. Prometheus metriği ekleme: `prometheus` içine bir `counter(...)` veya `gauge(...)` çağrısı ekleyin; yeni bir `Histogram` için `histogram` lambda'sını kullanın.
