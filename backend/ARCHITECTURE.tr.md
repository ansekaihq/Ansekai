# Mimari: backend-root (derleme ve sunucu başlangıcı)

Sembol başına ayrıntı: [guide/tr/backend-root/part-1.md](../guide/tr/backend-root/part-1.md). İndeks: [README](../guide/tr/backend-root/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve nasıl konuşurlar

- `CMakeLists.txt`: `ansekai_core` (statik, `main.cpp` hariç tüm `src/*.cpp`) ve `ansekai` çalıştırılabilir dosyasını (`src/main.cpp`) üretir. Kardeş klasörlerden `tsunagi` (io_uring motoru) ve `kura` (nesne deposu), sistem kütüphaneleri (OpenSSL 3.2, libpq, libcurl, ngtcp2/nghttp3, cassandra, zlib) ve sabitlenmiş indirmeler: nlohmann_json 3.12.0, Luau 0.746, Jolt v5.3.0, Box2D v3.1.1.
- `cmake/luau-saturate.cmake`: her taze Luau indirmesinde bir kez çalışır. `VM/src/lnumutils.h` içindeki double'dan int ve int64'e çevirme makrolarını sınırlayan (clamp) inline fonksiyonlarla değiştirir (NaN 0 olur).
- `cmake/luau-time.cmake`: ondan sonra çalışır. Luau kütüphanesinin kendi uzun döngüleri olan fonksiyonları (`string.find`, desenler, `string.split`, `table.sort`) süreyi kod gibi sorar, böylece onunla birlikte biter.
- `cmake/box2d-pairs.cmake`, `cmake/box2d-hits.cmake`: her taze Box2D indirmesinde bir kez çalışır. Alabileceği bütün çiftleri almış bir 2B dünya o adımda daha fazlasını aramaz, duvarların ve platformların kendi çiftleri vardır ve hızlı bir cismin neye çarptığına bakışı adımın süresiyle biter.
- `cmake/jolt-trees.cmake`: her taze Jolt indirmesinde bir kez çalışır. Cisimlerin, bir bölümün parçalarının ve bir mesh'in ağaçları, cisimler nasıl dizilirse dizilsin, Jolt'un onları gezdiği dizilerin içinde kalır.
- `src/main.cpp`: sadece bağlar. Modüllerin `configure/start/open/add_routes/run` fonksiyonlarını çağırır, thread nesnelerine sahiptir, durma sırasına sahiptir.

## Başlangıç akışı

```
SIGTERM/SIGINT bloklanır
  -> load_env_file, load_config, set_frontend_secret
  -> network::life::set_aside   (/etc/ansekai/restoring ya da /etc/ansekai/moved oradaysa burada biter)
  -> office::papers::configure
  -> read_release, updating::configure, network::configure
  -> curl_global_init
  -> watchdog thread
  -> db::configure, wait_for_database
  -> office::papers::start   (diğer sunuculara sorar; main başkasıysa: serve_closed, yalnızca 503)
  -> run_migrations
  -> site::load, network::start, network::life::over, homes::load, office::round::begin, configure(billing, alerts, operations, metrics)
  -> crashes::watch   (sunucu önceki sefer öldüğünde kimin kodu çalışıyordu)
  -> scylla::start, storage::open, cache::open
  -> SessionTable, http::Server, route'lar, set_forward, set_sockets
  -> data::leases::load, rooms::forget_lost   (ilk port açılmadan önce)
  -> link::Server + thread, isteğe bağlı webtransport, peers tcp/quic
  -> işler: usage sharing, homes, rollouts, office, gossip
  -> loops::resume
  -> işler: billing, operations, jams, mail, oyun mailleri, Amazon'dan giden mailler, alerts, metrics, değişiklik kaydı, status, telegram, life, rooms net, remote data, watch, dosyalar, önbellek
  -> ticker thread, signal thread
  -> server.run()  (burada bloklanır)
```

## Socket yönlendirme akışı

```
istemci WebSocket / link mesajı
   |
   +-- query "ticket" boş değil mi?  evet -> rooms::socket_accept
   |                                 hayır -> players::socket_accept
   +-- game_id "room:" ile başlıyor mu (rooms::kSocketPrefix)?
          evet  -> rooms::socket_message / link_message / socket_closed
          hayır -> players::socket_message / link_call / clients_stopped
```

## Durma akışı

```
SIGTERM -> signal thread
  oyun mailleri request_stop, post::close_door   (yeni mail yok, yoldakilerin room'lar kadar süresi var)
  -> rooms::stop_all(20 sn) -> rooms::network::send_beats_now
  -> ticker request_stop + join
  -> write_waiting() (usage, loop logları, room logları), en fazla 4 deneme, 1100 ms arayla,
     sadece DatabaseError::passes() ise tekrar dener
  -> rooms::remote_data::flush_all (en çok 30 sn) -> rooms::network::send_beats_now
  -> site::alerts::stopping -> oyun mailleri join -> post::wait_until_quiet (en çok 6 sn, Amazon'a giden mailler)
  -> usage sayacı bir kez daha yazılır (bu son saniyelerin mailleri de bir şey tutar)
  -> varsa LSan sızıntı kontrolü -> cout.flush -> std::_Exit(0)
```

## Durum ve nerede yaşar

- Bellek: usage sayacı, loop ve room log tamponları, oturumlar (`link::SessionTable`), room'lar, loop'lar. Çökerse yaklaşık 5 saniyelik sayılar kaybolur (ticker ve son yazmanın sebebi budur).
- Veritabanı: PostgreSQL (migration'lar `backend/migrations` içinde), onu kullanan bir ağın usage ve logları için ScyllaDB (`backend/cql`); onsuz sunucular usage'ı main üzerinden paylaşır.
- Dosyalar: `.env` ve `migrations/` binary'ye gömülü mutlak yol `ANSEKAI_SOURCE_DIR` ile bulunur; `storage/` ve `cache/` varsayılan olarak onun altındadır, `config.storage_path`/`cache_path` verilmediyse. `<depolama yolu>.crashes`, sunucu öldüğünde kimin kodunun çalıştığını tutar (`core/crashes`).

## Thread'ler ve kilitler

`main` thread'i `server.run()` çalıştırır. Thread'ler (std::jthread): watchdog, link, webtransport (oluştuysa), peers_tcp, peers_quic, usage_sharing, network_jobs, rollouts, office, gossip, billing, operations, jams, mail (kendi dört göndericisini başlatır), oyun mailleri (`game_mail::run`: mail sunucuları için 72, bizim adreslerimizden giden mailler için 6 thread'i (bir node bunların 2'sini kullanır), kendi saati ve temizlikçisi vardır), Amazon'dan giden mailler (`game_mail::post::run`: main'de onlarla ilgilenir ve onlara ne olduğunu dinleyen bir thread'i vardır; bir node'da ve SES ayarları yokken hemen biter), alerts, metrics, değişiklik kaydı (`office::log::run`, yalnızca bir main tutar), status, telegram, life (`network::life::run`), rooms, remote_data, watch, dosyalar (`storage::run`), önbellek (`cache::run`), ticker, signal. Onları `background()` saklar. Yalnız ticker ve oyun mailleri durma dizisinde join edilir. `std::stop_token` alan thread'ler istenince biter; diğerleri (link, peers, webtransport, gossip) token ile durdurulmaz, `std::_Exit` ile ölür. Sinyal signal thread'i dışında her thread'de bloklanır (`sigwait` kullanır). Ticker, yerel bir `condition_variable_any` üzerinde bekler, bu yüzden durma isteğinde hemen uyanır. Ticker son yazmadan önce join edilir, ikisi asla aynı anda çalışmaz. Modülün başka kilidi yoktur. Her thread `db::thread_connection()` ile kendi veritabanı bağlantısını alır.

## Hata ve toparlanma
- İlk port açılmadan önce başlangıç istisnası: `startup failed: ...` yazar, `EXIT_FAILURE` döner. Ondan sonra: `the server ends: ...` yazar ve `std::_Exit(EXIT_FAILURE)` ile çıkar, systemd hemen yeniden başlatır.
- Başlangıç istisnası: `startup failed: ...` yazar, `EXIT_FAILURE` döner.
- WebTransport oluşturulamazsa: loglanır, sunucu onsuz devam eder. Link, peers, gossip hataları kendi thread'inde loglanır.
- Hata veren bir tick adımı loglanıp atlanır (`tick_step`, yalnız `std::exception` yakalar).
- Takılma: systemd watchdog (`WatchdogSec=60`) süreci yeniden başlatır.
- Başlangıçta veritabanı yoksa: `wait_for_database` bekler. Scylla yoksa: sunucu başlamaya devam eder.
- Durmada veritabanı kısa kopuksa: en fazla 4 deneme; yazma başarısız olursa bekleyen veri belleğe geri döner (kod yorumuna göre).
- Çökme: sonraki başlangıçta loop'lar devam ettirilir, kaybolan room'lar unutulur.

## Güvenlik sınırları

- `ANSEKAI_FRONTEND_SECRET` boşsa: uyarı yazılır; hiçbir istek "bu makine" sayılmaz, bu yüzden kurulum açılamaz.
- `ANSEKAI_SETUP_TOKEN` ayarlıysa: kurulum onu sorar, makinenin üstünde olmak yetmez.
- `router().set_gate(site::gate)` route'lardan önce çalışır: kurulumdan önce yalnız bu makineye cevap verilir.
- `set_forward` önce `auth::refuse_held` çağırır, böylece askıya alınmış hesap bir oyunun home'una iletilmez.
- Bağımlılık indirmeleri SHA256 ile doğrulanır. Gerçek bir game id asla `"room:"` ile başlamamalı, çünkü bu ön ek room'lara yönlendirir.
- Token ve limit gibi gerçek kontroller kendi modüllerindedir (unclear: burada okunmadı).

## Performans sınırları

- Ticker aralığı 5 sn. Box2D `B2_MAX_WORLDS=4096`. Jolt: SSE4.2, AVX yok, deterministik. Room'lara durmak için 20 sn verilir; systemd 90 sn bekler. Release derlemede LTO açık.

## Nasıl test edilir

`backend/tests/CMakeLists.txt`, `ansekai_core`'a bağlanan birim testleri tanımlar: `http_test.cpp`, `auth_test.cpp`, `limits_test.cpp`, `tokens_test.cpp`, `realtime_test.cpp`, `rooms_test.cpp`, `billing_test.cpp`, `office_test.cpp`, `thread_pool_test.cpp`, `link_test.cpp`, `shares_test.cpp`, `cache_test.cpp`, `members_test.cpp`, `code_test.cpp`, `game_mail_test.cpp`, `mail_pictures_test.cpp`, `docs_search_test.cpp`, `crashes_test.cpp`, `office_log_test.cpp` (veritabanı ister, `e2e/office_log.py` çalıştırır); ve `e2e` (Python, derlenmiş `ansekai`'yi çalıştırır, yerel PostgreSQL ister, zaman aşımı 900). `ANSEKAI_FUZZ=ON` ile `tests/fuzz` derlenir (fuzzer'lar: http_request, luau, physics, picture, websocket, wire, world). `main.cpp`'nin kendi birim testi yoktur; başlangıcı e2e kapsar. Ayrıca bkz. `tests/ARCHITECTURE.md`.

## Nasıl eklenir veya değiştirilir

- Sürüm artırma: `project(ansekai VERSION ...)` satırını düzenle. Önce sor; CHANGELOG satırı ekle.
- Route'lu yeni modül: `src/<m>/*.cpp` ve `include/ansekai/<m>/*.hpp` ekle, cmake'i yeniden çalıştır (glob), `main.cpp`'ye include et ve route bloğunda `add_routes` çağır.
- Yeni arka plan işi: ticker'dan önce `std::stop_token` alan bir `std::jthread`'i `background()`'a ver; ucuzsa bir `tick_step`. Durmada kaydedilecek veri tutuyorsa `write_waiting()` içine de ekle.
- Yeni bağımlılık: `pkg_check_modules` veya `URL_HASH` ile sabitlenmiş `FetchContent_Declare`, sonra `target_link_libraries(ansekai_core PUBLIC ...)` içine ekle.
- Luau yükseltme: URL ve hash'i değiştir; yama başarısız olursa iki `string(REPLACE ...)` satırını düzelt. Yalnız long çevirmesi doğrulanır, int olanı elle kontrol et.
- `main.cpp`'yi `list(REMOVE_ITEM ...)` düzeltmeden yeniden adlandırma, yoksa testlerde iki `main` olur.
