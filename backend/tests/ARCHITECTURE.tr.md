# ARCHITECTURE: backend/tests

Bu dosya Ansekai backend'inin test klasörünün nasıl kurulduğunu, parçaların birbiriyle nasıl konuştuğunu ve nasıl değiştirileceğini anlatır. Fonksiyon fonksiyon ayrıntı guide'ın part dosyalarındadır, bkz. [modül indeksi](../../guide/tr/backend-tests/README.md). İngilizce sürüm: [ARCHITECTURE.md](ARCHITECTURE.md).

Önce kısa sözlük. **Ansekai** oyun backend'idir (`ansekai` sunucu programı). **Tsunagi** onun io_uring ağ motorudur. **Kura** nesne deposudur. **Kumi** Luau'ya dönüşen görsel betiklemedir. **main** bir filonun ilk sunucusu, **node** ona katılan başka bir sunucu, **home** bir oyunun yaşadığı sunucudur. **Module (modül)** oyunun açılıp kapanabilen bir özelliği, **link** bir oyun istemcisinin doğrudan şifreli TCP/UDP bağlantısı (**Self packet** biçimini konuşur), **room (oda)** canlı bir maç, **world** yüklenmiş bir fizik sahnesi, **sync** isteğe bağlı nesne eşitlemesidir.

## 1. Parçalar ve birbirleriyle konuşmaları

```
CTest ---------------------------+       .github/scripts/backend-ci.sh
  |                              |         (modlar e2e | tsan | asan | fuzz)
  v                              v                    |
23 birim programı          e2e çalıştırıcı <----------+
(http_test, auth_test,     e2e/__main__.py            |
 limits_test, tokens_test,   |                        v
 realtime_test, rooms_test,  |                  fuzz/*_fuzz.cpp (libFuzzer)
 billing_test, link_test,    |                  fuzz/machine.hpp, check.hpp
 shares_test, cache_test,    |
 members_test, code_test,    |
 crashes_test,               |
 game_mail_test,             |
 mail_pictures_test,         |
 docs_search_test,           |
 critical_test, prices_test, |
 plans_test,                 |
 plan_store_test,            |
 office_test,                |
 office_log_test,            |
 thread_pool_test)           |
   |                         +--> harness.py   ortak taban: portlar, call(), check(), SQL, node'lar, sahte Google, sahte SMTP
   v                         +--> clients.py   Link/TcpLink/UdpLink (mühürlü), Socket (WebSocket), CliKem
 ansekai_core                +--> wire.py      ikili oda biçimi, QUIC varint'leri
 (sunucu kütüphanesi)        +--> faultproxy.py  FaultProxy (up | down | hang)
                             +--> mailserver.py  kötü alışkanlıkları olan bir müşteri mail sunucusu
                             +--> amazon.py    testlerin Amazon SES'i, kuyruğuyla birlikte
                             +--> 39 takım dosyası  accounts, billing, connections, rooms, sync, network, ...
                             +--> *.mjs        Web SDK'yı oynayan Node betikleri
                                  (kumi.mjs, load_room.mjs, sdk_cubes, sdk_files, sdk_fps, sdk_room, sdk_sync)
```

- **Birim testleri** düz `main()` programlarıdır. `ansekai_core` ile bağlanırlar (`CMakeLists.txt` içindeki `ansekai_add_test`'e bakın) ve `ANSEKAI_CHECK` kullanırlar. Bu makro `file:line: check failed: <metin>` yazar ve `std::abort()` çağırır (aynı makro `billing_test.cpp` başında yeniden yazılmıştır; her dosyanın kendi kopyası vardır). Okuma: [part 1](../../guide/tr/backend-tests/part-1.md#ansekaibackendtestscmakeliststxt--birim-testlerini-ve-e2e-testini-cteste-kaydeder).
- **e2e çalıştırıcı** bir çalışmanın tüm ömrünü yönetir: adımları seçer, veritabanlarını hazırlar, sahteleri ve sunucuyu başlatır, adımları koşar, temizler. Okuma: [part 1](../../guide/tr/backend-tests/part-1.md#ansekaibackendtestse2e__main__py--e2e-çalıştırıcı-plan-ad-seçimi-ortam-sunucu-başlatma-ve-durdurma).
- **`harness.py`** alet çantasıdır. Her takım `from harness import *` yapar. Portları tanımlar, slot başına yüz tane (`E2E_SLOT`, varsayılan 0; sayılar slot 0'ındır: `PORT` 4100 main HTTP, `GOOGLE_PORT` 4101, `TLS_PORT` 4102, `TCP_PORT` 4103, `UDP_PORT` 4104, `GOSSIP_PORT` 4105, `SMTP_PORT` 4106, `PEER_PORT` 4107, `PADDLE_PORT` 4108, `DATABASE_PROXY_PORT` 4117, `SCYLLA_PROXY_PORT` 4118), HTTP çağırıcı `call`'u, `check`'i, hesap yardımcılarını (`new_account`, `give_plan`, `create_game`, `game_detail`), SQL yardımcılarını (`sql`, `main_sql`, `node_sql`, `cql`, `scylla_rows`) ve node başlatıcıları (`start_node`, `stop_node`, `start_node_again`, `forget_member`). Okuma: [part 2](../../guide/tr/backend-tests/part-2.md#ansekaibackendtestse2eharnesspy--her-e2e-dosyasının-ortak-tabanı).
- **`clients.py`** test istemcilerini tutar. Bunlar araçtır, test değildir. Okuma: [part 1](../../guide/tr/backend-tests/part-1.md#ansekaibackendtestse2eclientspy--test-istemcileri-mühürlü-tcp-ve-udp-linkleri-websocket-istemcisi-ml-kem-yardımcısı-limit-yardımcıları).
- **Takımlar** `test_*` fonksiyonları olan dosyalardır. Sıraları ve bağımlılıkları `PLAN` içindedir.
- **Gruplar** yeni bir sunucuda kendi başına çalışan testlerdir, `e2e/groups.py` içinde. CI onları üç işte oynatır (`PARTS`).
- **Node betikleri** (`*.mjs`) bir takım tarafından alt süreç olarak başlatılır (örneğin `sdk_room.mjs`'i `rooms.py`, `sdk_sync.mjs`'i `sync.py`, `sdk_files.mjs`'i `storage.py`, `load_room.mjs`'i `load.py`, `kumi.mjs`'i `kumi.py`). Python testi, bastıklarını ya da çıkış kodunu kontrol eder.
- **Fuzzer'lar** sadece clang ve `-DANSEKAI_FUZZ=ON` ile derlenen ayrı programlardır (`fuzz/CMakeLists.txt`, `ansekai_add_fuzzer` fonksiyonu). `FUZZ_CHECK`'i (`check.hpp`) ve kod fuzzer'ları için `fuzz::run_loop`'u (`machine.hpp`) paylaşırlar. Okuma: [part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestsfuzzcmakeliststxt--fuzzerlar-nasıl-derlenir).

## 2. Ana veri akışları

### 2.1 Bir e2e çalışması

```
python3 tests/e2e <ansekai programı> [adlar...]
   |
   v
pick(names)         adlar: bir takım ("rooms"), bir test ("test_webtransport" ya da "webtransport"); ad yoksa named=True olmayan tüm adımlar;
   |                istenen adımların "needs" dediği şeyi veren adımlar önce eklenir (needs "admin" -> website.test_setup)
   v
main(): dropdb/createdb (PostgreSQL), ScyllaDB keyspace ansekai_test silinir (E2E_SLOT için adlar _1, _2 ... ile biter)
   |    thread'ler başlar: FakeGoogle, FakePaddle, alerts Receiver, operations sahtesi, sahte itch.io, FakeAmazon, FakeSmtp
   |    FaultProxy 4117 -> PostgreSQL 5432, FaultProxy 4118 -> ScyllaDB
   |    environment kurulur (DATABASE_URL proxy üzerinden, portlar, sırlar, geçici klasörler, kendi yapılmış TLS sertifikası)
   |    Popen([program], env=environment); server_environment = onun kopyası
   v
wait_for_server() -> run(steps): her adım = bir test_xxx(); running["test"] = ad; süre ölçülür; bir satır basılır
   |
   v
finally: stop_nodes(); main durdurulur (server_process içindeki, yeniden başlatılmış olabilir); sahteler kapanır; dropdb --force; keyspace silinir
```

### 2.2 Tipik bir e2e testi

```
test_xxx()
  new_account("a@example.com")        -> POST /api/auth/register, sahte SMTP'den mail kodu, POST .../code -> oturum cookie'si
  give_plan(cookie, "live")           -> UPDATE users SET plan=..., account_revision = account_revision + 1   (doğrudan SQL, çünkü ödeme frontend'de yaşar)
  create_game(cookie, "ad")           -> POST /api/games
  game_detail(cookie, id)["apiKey"]   -> oyun anahtarı
  call(method, path, body, cookie=..., extra={"X-Ansekai-Key": key})  -> (status, headers, text)
  check(condition, "ne kanıtlar")     -> yanlışsa: "FAILED in <test>: <ad>", çıkış 1
```

`call` her zaman "panel başlıklarını" ekler (`X-Ansekai-Frontend` sırrı ve `X-Ansekai-Client: 127.0.0.1`), çünkü sunucu ziyaretçi adresine sadece frontend sırrı doğruysa güvenir. `extra` bunları ezebilir. Zaman aşımı 5 sn; zaman aşımında `dump_stacks` (main'in gdb stack dökümü) çalışır ve hata fırlatılır.

### 2.3 Bir hata testi

```
test -> proxies["database"].set("down")  -> FaultProxy açık her çifti kapatır, yenilerini reddeder
     -> call(...) -> sunucu hata cevabı verir (takılmaz, çökmez)    [timed() takılmayı bir cevap sayar]
     -> proxies["database"].set("up")    -> back(cookie) /api/games 200 verene kadar bekler
```

### 2.4 Fuzzing

```
libFuzzer baytları -> LLVMFuzzerTestOneInput(data, size)
   http_request_fuzz -> parse_request + route'ların kullandığı yardımcılar; websocket_fuzz -> read_frame döngüsü; wire_fuzz -> wire::Reader skip/json;
   world_fuzz -> worlds::parse; picture_fuzz -> clean_png, read_png, write_png ve bir QR kod; luau_fuzz / physics_fuzz -> gerçek sandbox içinde fuzz::run_loop(source, ticks, seconds)
   bozulan kural -> FUZZ_CHECK -> std::abort() -> libFuzzer girdiyi findings/ içine kaydeder
```

## 3. Durum ve nerede yaşadığı

| Durum | Nerede | Ömrü |
|---|---|---|
| Test PostgreSQL veritabanı `ansekai_test` (+ node'lar için `ansekai_test_node1..3`) | localhost PostgreSQL, kullanıcı `postgres` | başta silinip yaratılır, sonda `dropdb --force` |
| ScyllaDB keyspace `ansekai_test` | `ansekai-scylla-dev` ScyllaDB konteyneri (env `E2E_SCYLLA_CONTAINER`, port `E2E_SCYLLA_PORT` varsayılan 9142) | başta ve sonda silinir; `E2E_NO_SCYLLA` ile kapanır |
| `running["test"]`, `server_process`, `server_environment`, `nodes`, `proxies`, `mails`, `heartbeats`, `google_claims`, `google_keys` | `harness.py` içindeki modül düzeyi dict ve listeler (Python sürecinin belleği) | bir çalışma |
| Sahte servis durumu (sahte Paddle abonelikleri, uyarıların `received` mesajları, tutulan mailler, sahte Amazon'un mailleri, tenant'ları ve kuyruğu) | sahte sunucuların belleği (daemon thread'ler) | bir çalışma |
| Geçici klasörler (releases, sertifika, dosyalar, cache, members dosyası, node başına klasörler) | `main` içindeki yerel değişkenlerin canlı tuttuğu Python `tempfile` klasörleri | `main` dönünce silinir |
| Stack dökümleri | `E2E_STACKS` ya da geçici klasörde `ansekai-stacks-<pid>.txt` | çalışmadan sonra kalır |
| Fuzz corpus ve bulgular | `corpus/...` klasörleri ve `findings/` (CI) | corpus CI cache'inde gece gece büyür |
| Python `__pycache__` | `e2e/__pycache__` | derleme artığı, kaynak değil |

Çalıştırıcının anahtarları (ortam değişkenleri): `E2E_ONLY` (tek test), `E2E_SLOT` (yan yana çalışan birkaç koşunun her birine bir numara; portları, veritabanları, keyspace'i ve anahtar dosyası kendisinindir), `E2E_NO_SCYLLA`, `E2E_SCYLLA_PORT`, `E2E_SCYLLA_CONTAINER`, `E2E_SCYLLA_LOGIN`, `E2E_STACKS`, `E2E_SLOWER` (bir sunucunun tutması gereken süre bununla çarpılır, sanitizer'larda 3), `ANSEKAI_E2E_CHROMIUM` (WebTransport için gerçek tarayıcı, `NODE_PATH` içinde playwright-core ister). İsteğe bağlı parçalar kendini atlar: `aioquic` yoksa WebTransport, `SDKs/native/build/ansekai_smoke` yoksa native SDK testleri, ScyllaDB yoksa ScyllaDB testleri.

## 4. Thread'ler ve kilitler

- **Test kodu tek thread'lidir.** `run(steps)` adımları Python sürecinin ana thread'inde tek tek koşar.
- **Sahteler daemon thread'lerde çalışır** (`allow_reuse_address` ile `ThreadingHTTPServer` ya da `ThreadingTCPServer`). Paylaşılan listeler korunur: `mails`, `mails_lock` ile (sahte SMTP ekler, testler `mail_to` ile yoklar). Alerts `Receiver`'ı ve sahte Paddle, listelerini testin yoklaması için tutar (`waited`, `wait_until`).
- **`FaultProxy`**'nin bir accept thread'i ve her bağlantı çifti için bir `pump` thread'i vardır; hepsi `mode` ve `connections`'ı koruyan bir `lock` altındadır. `set("down")` her çiftin iki ucunu da bu kilit altında kapatır.
- **Alt süreçler**: main sunucu, node'lar (`start_node`), Node.js betikleri, `psql`, `openssl`, `docker exec`. Node'lar `nodes` içinde izlenir, böylece `stop_nodes` `finally` içinde bitirebilir.
- **Thread'li birim testleri**: `realtime_test::test_hub_threads` (dört thread, her biri 2000 tur, `Hub` üzerinde), `thread_pool_test` (`lanes_take_turns`, `lane_limit`, `group_limits`, `lane_threads`, `std::promise`/`std::future` kapıları kullanır), `limits_test::a_flood_keeps_blocks` (`Limiter` üzerinde büyük bir sel). ThreadSanitizer ve AddressSanitizer'ın izlediği yerler bunlardır.
- **Sanitizer derlemeleri** (`backend-ci.sh`'in `tsan`, `asan` modları) aynı e2e planını koşar. TSan, Cassandra sürücüsünü, libuv'yi ve OpenSSL 3'ün tablolarını kilitsiz okuduğu libcrypto'yu yok sayar (`tsan.supp`). `backend-ci.sh` onlar için `E2E_SLOWER=3` verir.

## 5. Nasıl bozulur, nasıl toparlanır

- **Bir kontrolün başarısızlığı**: hemen çıkış kodu 1, mesaj `FAILED in <test>: <ad>`. "Hatadan sonra devam" yoktur. `main` içindeki `finally` yine de node'ları ve sunucuyu durdurur, veritabanlarını siler.
- **Takılan sunucu**: `call` 5 sn sonra hata fırlatır ve `dump_stacks` çalışma başına bir kez `gdb -p <pid> -batch ... thread apply all bt` çalıştırır, tüm thread'lerin stack'lerini bir dosyaya yazar.
- **Veritabanı kesintileri** simüle edilir, gerçek değildir (`FaultProxy`). `faults.py` şunları kapsar: PostgreSQL kapalı, ScyllaDB kapalı, takılan proxy'nin arkasında sessiz oyuncu, veritabanından önce başlayan node, descriptor sınırı (`prlimit`), dolu disk (kullanıcı namespace'inde küçük disk) ve öldürülmüş main (`SIGKILL`, sonra `restart_main`). `test_main_crash` ve `test_disk_full` planın sonunda çalışır, çünkü main başka bir süreç olur.
- **Testlerde sunucu zaman aşımı**: `faults.environment()` `ANSEKAI_DATABASE_TIMEOUT`'u 3 saniyeye ayarlar, böylece takılma çabuk cevap olur.
- **Sanitizer'lar**: bir sanitizer bulgusu `findings/` içine yazılır ve testler geçse bile CI işini düşürür (TSan/UBSan için `halt_on_error=0` her şeyi toplamak için koşuyu sürdürür).
- **Fuzzer'lar**: libFuzzer, bir kuralı bozan ya da `-timeout=10` veya `-rss_limit_mb=4096` sınırına çarpan girdiyi `findings/` içine kaydeder; yavaş birimleri betik siler.

## 6. Güvenlik sınırları

Testler, ürünün sınırlarının kontrol edildiği yerdir; kendileri bir sınır değildir. Testlerin neye güvendiği ve neyi kontrol ettiği:

- **Testlerin güvendikleri**: yerel makine, parolasız PostgreSQL kullanıcısı `postgres` (`ADMIN` argümanları), kendi yapılmış bir günlük TLS sertifikası (`tls_context`'te doğrulama kapalı), `ANSEKAI_INSECURE_NETWORK=true` (üyeler arasında her test sunucusu düz HTTP konuşur), sahte frontend sırrı `test-frontend-secret`.
- **Testlerin kontrol ettikleri** (örnekler; tam liste aşağıdaki katalogdadır): parola hash'i ve salt'lar (`auth_test`), token sahteciliği ve `alg:none` numaraları (`tokens_test`), SQL enjeksiyonu (`accounts.test_sql_injection`), CORS, e-posta kodu deneme saldırısı ve spam sınırları (`test_codes`, `security.py`), UDP link'lerinde tekrar oynatma, sahtecilik ve amplifikasyon (`connections.test_links`, `test_link_new_address`), modül başına hız sınırları ve IP izin/engel listeleri (`limits_test`, `connections.test_limits`), ikinci faktör, yavaş ve sessiz istemciler, bir adresin bağlantıları ve üye portundaki yabancılar (`security.py`), bir link oturumunun neyi tutabildiği (`link_test`), paylaşılan bir sunucuda tek oyunun zamanı ve kodu (`shares_test`, `rooms.test_room_fairness`), birbirini bekleyen çalıştırmalar (`server_code.check_waits`), webhook imzaları ve para saldırıları (`billing.test_payment_attacks`), düşman Luau kodu ve düşman argümanlar (`server_code.py`, `luau_fuzz`, `physics_fuzz`), sahte peer ve gossip çağrıları (`network.py`), bizim adreslerimizin adları ve sınırları (`ready_mail.py`, `game_mail_test`), senkron nesnelerde hile (`sync.py`), düşman world dosyaları (`world_fuzz`, `worlds.py`), maillerin düşman resimleri (`picture_fuzz`, `mail_pictures_test`), düşman HTTP ve WebSocket baytları (`http_request_fuzz`, `websocket_fuzz`, `e2e/fuzz.py`).
- **Ürün davranışı olmayan, sadece teste özel kestirmeler**: `give_plan` planı doğrudan PostgreSQL'e yazar; sahte Google sadece `code=good` ve `client_secret=test-secret` kabul eder; `FakeSmtp` her maili tutar; `ready_mail.py` içindeki `calm()` adreslerin dinlenmesini SQL ile bitirir.

## 7. Performans sınırları

- CTest, `e2e` testini `TIMEOUT 900` saniye ile koşar (`CMakeLists.txt` içinde).
- `named=True` adımlar uzun ya da ağırdır ve sadece istenince çalışır: `fuzz` (`test_network_fuzz`), `soak` (sızıntı izlemeli saatlerce karışık trafik), `load` (`test_room_load`, `load_room.mjs` botları 40'lık gruplarla girer), `latency` (`test_remote_latency`, loopback portlarında `tc netem` kullanır), `stress` (`test_http_stress`, açık bağlantılarda 64 istemci).
- CI (`backend.yml`): e2e işi (zaman aşımı 120 dakika) `backend/**` ya da `frontend/**` dosyalarına dokunan `main` push'unda ve gece cron'u `23 2 * * *` ile çalışır; fuzz işi (zaman aşımı 90 dakika) gece cron'unda ve elle çalışır; sanitizer işleri (TSan ve ASan+UBSan, her biri 180 dakika) haftalık cron `41 3 * * 0` ile ve elle çalışır.
- Fuzzer'lar her biri `FUZZ_SECONDS` (varsayılan 300) süre, `-timeout=10 -rss_limit_mb=4096 -max_len=2048` ile koşar.
- Cache belleği 3 MB (`ANSEKAI_CACHE_MEMORY=3`), durum ve misafir süpürmeleri 1 dakikaya (`ANSEKAI_STATUS_MINUTE=1`, `ANSEKAI_GUEST_SWEEP=1`) ayarlıdır; böylece testler şeyleri çabuk doldurup görebilir. Silinen dosyaların baytları sonraki süpürmeyle gider (`ANSEKAI_KEEP_DELETED=0`) ve dosyalar 5 saniyede bir veritabanıyla karşılaştırılır (`ANSEKAI_FILE_CHECK=5`).

## 8. Testlerin kendisi nasıl test edilir

(unclear: testlerin testi yoktur.) Onları koruyan şeyler: çalıştırıcı ilk yanlış kontrolde yüksek sesle düşer; `named=True` ağır testleri varsayılan çalışmadan uzak tutar; CI işleri tüm planı her gece temiz bir Debian 13 konteynerinde koşar; sanitizer işleri aynı planın üstüne yarış ve bellek kontrolü ekler. Test dosyaları çeşidine göre:

- C++ birim testleri: `auth_test.cpp`, `billing_test.cpp`, `cache_test.cpp`, `code_test.cpp`, `critical_test.cpp`, `crashes_test.cpp` (sanitizer ile değil), `docs_search_test.cpp`, `game_mail_test.cpp`, `http_test.cpp`, `limits_test.cpp`, `link_test.cpp`, `mail_pictures_test.cpp`, `members_test.cpp`, `office_log_test.cpp` (veritabanı ister, `e2e/office_log.py` çalıştırır), `office_test.cpp`, `plan_store_test.cpp` (veritabanı ister, `e2e/plans.py` çalıştırır), `plans_test.cpp`, `prices_test.cpp`, `realtime_test.cpp`, `rooms_test.cpp`, `shares_test.cpp`, `thread_pool_test.cpp`, `tokens_test.cpp`.
- Python e2e: `accounts`, `admin_gate`, `alerts`, `billing`, `connections`, `content`, `faults`, `fuzz`, `game_mail`, `games`, `jams`, `kumi`, `latency`, `load`, `members`, `metrics`, `native`, `network`, `new_games`, `oauth`, `office`, `office_log`, `operations`, `plans`, `players`, `ready_mail`, `realtime`, `rooms`, `security`, `server_code`, `shares`, `soak`, `storage`, `stress`, `sync`, `usage`, `way_back`, `website`, `worlds` (`e2e/` içindeki tüm `.py` dosyaları).
- Node betikleri: `kumi.mjs`, `load_room.mjs`, `sdk_cubes.mjs`, `sdk_files.mjs`, `sdk_fps.mjs`, `sdk_room.mjs`, `sdk_sync.mjs`.
- Fuzzer'lar: `http_request_fuzz`, `websocket_fuzz`, `wire_fuzz`, `physics_fuzz`, `luau_fuzz`, `world_fuzz`, `picture_fuzz`; tohumlar `fuzz/seeds/` içinde, sözlükler `luau.dict` ve `world.dict`.

## 9. Nasıl eklenir ya da değiştirilir

**C++ birim testi ekleme.** (1) Uygun `*_test.cpp` içine bir `static void my_check()` koyun (ya da yeni dosya açın) ve `main()` içinden çağırın. (2) `ANSEKAI_CHECK(...)` kullanın. (3) Yeni dosya için `CMakeLists.txt`'e `ansekai_add_test(my_test my_test.cpp)` ekleyin. (4) Derleyin ve `ctest -R my_test` çalıştırın. Unutmayın: sunucu yok, veritabanı yok; sadece `ansekai_core` ile bağlanın.

**Var olan bir e2e takımına test ekleme.** (1) Takım dosyasına `def test_my_thing():` yazın. `new_account`, `give_plan`, `create_game`, `game_detail`, `call`, `check("...")` kullanın. Her `check`'e neyi kanıtladığını söyleyen bir ad verin, çünkü hata olunca bu ad basılır. (2) `e2e/__main__.py` içindeki `PLAN`'a `Step(suite, suite.test_my_thing)` olarak kaydedin. Admin cookie'si ve gizli yol gerekiyorsa `needs="admin"` ekleyin (`test_setup` bunları verir). Network testlerinden önce koyun (network kurulumu her isteğin gördüğünü değiştirir). (3) Ağır ya da yavaşsa `named=True` ekleyin. (4) `e2e/groups.py` içinde bir gruba, üzerine kurulduğu testlerin yanına koyun: GitHub grupları yan yana işlerde oynatır ve bir test hiçbirinde değilse her koşu hemen durur. (5) Önce sadece onu koşun: `python3 tests/e2e build/ansekai my_thing`, sonra grubunu: `python3 tests/e2e build/ansekai group:money`.

**Yeni takım dosyası ekleme.** `from harness import *` ile (gerekirse `clients`/`wire` ile) `e2e/my_suite.py` yazın, `__main__.py` içinde `import my_suite` yapın, `Step`'leri ekleyin. Sahte bir dış servis gerekiyorsa `alerts.py` (`start_receiver`, `environment`) ya da `billing.py` (`start_paddle`, `environment`) kalıbını kopyalayın: sahte bir daemon `ThreadingHTTPServer` başlatır, `environment()` ona işaret eden ek sunucu env'i döner, `main()` bunu birleştirir.

**Hata ekleme.** `proxies["database"]` ya da `proxies["scylla"]` kullanın ve `.set("down" | "hang" | "up")` çağırın; takılabilecek çağrıları `timed(...)` içine alın; modu her zaman `up`'a geri çevirin ve toparlanmayı beklemek için `back(cookie)` kullanın. `test_disk_full` ve `test_main_crash`'ten önce koyun.

**Node testi ekleme.** `start_node(index, **env)` `(process, url)` döner; her zaman `stop_node(process)` çağırın (ya da `finally` içindeki `stop_nodes()`'a güvenin). Bir node adı yeniden kullanılacaksa `forget_member` kullanın.

**Node betiği ekleme.** `sdk_x.mjs` dosyasını diğerlerinin yanına koyun, Python testinden `subprocess` ile çalıştırın, JSON basın ve çıktıyı Python'da kontrol edin.

**Fuzzer ekleme.** `LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)` ile `fuzz/my_fuzz.cpp` yazın, `check.hpp`'yi include edin ve `FUZZ_CHECK` kullanın; `fuzz/CMakeLists.txt` içine `ansekai_add_fuzzer(my_fuzz)` ekleyin; adını `backend-ci.sh`'teki (fuzz modu) `cmake --build ... --target` listesine ve `for fuzzer` döngüsüne ekleyin. Girdi anahtar kelimeler içeriyorsa `fuzz/seeds/` altına tohumlar ve bir `.dict` ekleyin.

**Bastırma ekleme.** Sadece üçüncü taraf kod için ve nedenini söyleyen bir yorumla: `lsan.supp` (`leak:`), `tsan.supp` (`called_from_lib:`), `ubsan.supp` (`float-cast-overflow:` vb.). Tek istisna `ubsan-no-descriptors.supp`, yalnızca `test_file_limit`'in sunucusu için: her descriptor kullanımdayken UBSan bir tipi kontrol edemez ve her birini yanlış bildirir.

**Port ya da sabit değiştirme.** Portlar `harness.py` içindedir; çalıştırıcı ve `start_node` oradan okur. Tek yerde değiştirin ve diğer takımlarda düz yazılmış sayıları arayın (örneğin `latency.py` node portlarında `tc netem` kullanır). Bir takımın portu `PORT + n` olarak yazılır, böylece `E2E_SLOT` onu da taşır.

## 10. Açık noktalar

- CI, C++ birim testlerini kendi başına koşmaz: `backend-ci.sh` sunucuyu, uçtan uca testlerin çalıştırdığı `office_log_test` ve `plan_store_test` ile birlikte derler ve `ctest` çağrısı yoktur. Diğerlerini push'tan önce sen koş.
- (unclear: her takım dosyasında yıldızla içe aktarılan adlardan hangilerinin kullanılmadığı; part dosyaları bunu `accounts.py` için not eder.)

## Test kataloğu

Her test fonksiyonu için bir satır: ne kanıtladığı. Sıra dosyaları izler. Her birinin daha uzun anlatımı bağlantılı part'tadır. (Bu kısa biçimdir; her satır, part dosyasındaki anlatımın açılışıdır.)

### `auth_test.cpp`

- `passwords_verify`: `hash_password("correct horse")` çıktısının `argon2id$` ile başlayan bir dize olduğunu (hash biçimi `argon2id$` ardından parametreler, salt ve hash'tir), düz parolanın hash'in içinde geçmediğini, doğru parolanın doğrulandığını, bir harf farklı bir parolanın ve boş parolanın doğrulanmadığını ...
- `same_password_gets_a_new_salt`: Aynı parolayı iki kez hash'lemek iki farklı dize vermelidir. Bu, her seferinde rastgele bir salt kullanıldığını kanıtlar (böylece aynı parolaya sahip iki kullanıcının saklanan hash'i aynı olmaz).
- `broken_hashes_do_not_verify`: `verify_password`, bozuk saklanmış hash'ler için çökmemeli, false döndürmelidir: boş dize, başka bir algoritma adı (`bcrypt$...`), eksik alanlar (`argon2id$1`) ve doğru görünen ama salt/hash'i geçerli hex olmayan bir dize (`zz`).
- `tokens_are_unique_hex`: `random_token(32)` 32 rastgele baytı hex olarak, yani 64 karakter döndürür; iki çağrı birbirinden farklıdır.
- `emails_are_normalized`: `normalize_email` geçerli bir adresi küçük harfe çevirir (`Admin@Example.COM` `admin@example.com` olur) ve kötü adresler için boş dize döndürür: boş, `@` yok, `@` öncesinde hiçbir şey yok, alan adında nokta yok (`a@b`), sonda nokta (`a@b.`), içinde boşluk ve içinde satır başı/yeni satır karakteri ...
- `cookies_and_queries_are_read`: Elle bir `Request` kurar: `theme=dark; ansekai_session=abc; other=1` değerli bir `Cookie` başlığı ve `code=4%2F0A%20b&state=xyz&empty=` sorgu dizesi.
- `env_file_is_read`: Geçici bir `ansekai_env_test` dosyası yazar: bir yorum, düz bir `KEY=value`, boşluklu ve tırnaklı bir `KEY = "two words"`, `=` içermeyen bir satır ("broken line") ve süreçte de tanımlı olan bir anahtar.

[part 1](../../guide/tr/backend-tests/part-1.md#ansekaibackendtestsauth_testcpp--parolalar-tokenlar-e-postalar-cookieler-ve-env-dosyası-için-birim-testleri)

### `billing_test.cpp`

- `owed_months`: `owed_for_month` argümanları: kullanılan sent, dahil olan (kredi) sent, limit sent, zaten tahsil edilmiş sent.
- `plans_of_months`: `plan_of_month(hesabın o ayda sahip olduğu planlar, şimdiki plan)` kredisi sayılacak planı seçer.
- `plans_with_the_same_credit`: kredisi aynı olan ikisinden, hangi sırayla gelirse gelsin, daha çok çalıştırması olan, sonra daha pahalı olan sayılır ve silinmiş bir plan yine sayılır.
- `ranges`: `month_range("2026-12")` `("2026-12-01T00:00:00Z", "2027-01-01T00:00:00Z")` çiftini verir: Aralık bir sonraki yıla taşar.
- `balances`: `pay_oldest_first(borç haritası, bakiye)` önceden ödenmiş bakiyeyi önce en eski aya harcar.
- `moves`, `moves_from_the_release_before`, `moves_with_another_moment`, `names`, `old_copies`, `rollbacks`, `first_days`: küçük bir ağın satırları üzerinde `billing::steps` (`Bill`, onun `round_before`'u 1.25 gibi sayar). Sunuculara ne olursa olsun bir ay faturada bir kez durur, ücretsiz olan ücretsiz kalır.
- `brakes`: `usage::brake::look`, bir sunucunun bir sürede bir hesap için ne kadar kullanım bildirebileceği.
- `outcomes`: `charge_outcome(http status)` 200 ve 201 için `Outcome::Charged` döndürür; 0 (cevap yok), 408 (zaman aşımı) ve 502 (Paddle hatası) için `Outcome::Unknown` döndürür, çünkü Paddle tahsilatı zaten yapmış olabilir ve idempotency anahtarları yoktur, bu yüzden tahsilat körü körüne tekrar gönderilmez; 400 ...

[part 1](../../guide/tr/backend-tests/part-1.md#ansekaibackendtestsbilling_testcpp--faturalamanın-para-kuralları-için-birim-testleri)

### `e2e/accounts.py`

- `test_mails`: Hesap maillerini kanıtlar. `mail.owner@example.com` ile kayıt olur (`sign_up` yardımcısı e-posta kodu adımını tamamlar) ve şunları kontrol eder: konusu `Welcome to Ansekai` olan bir `welcome` maili, From `Ansekai <no-reply@ansekai.test>` ve Reply-To `support@ansekai.test` (yapılandırma adresleri) ...
- `test_accounts`: Temel hesap kuralları. `Player@Example.com` kaydeder ve şunları kontrol eder: 201, e-posta küçük harfe normalize edilmiş, cookie'de `HttpOnly` ve `SameSite=Lax` var, `/api/auth/me` cookie ile çalışır (200), cookie olmadan (401) ve sahte token ile (401) başarısız olur.
- `test_codes`: E-posta kodu adımı. İç yardımcı `first(path, body, kind)`: o türden mailleri sayar, post eder, 202 ve `Set-Cookie` olmamasını bekler, ticket'ı ve mailden gelen yeni kodu döndürür.
- `test_access_ends`: Yeni bir parola ve yeni bir e-posta, hesabı daha önce açan her şeyi bitirir: bekleyen kodları, yoldaki bir girişi, diğer oturumları. Deploy anahtarı çalışmaya devam eder.
- `test_cors`: CORS, başka sitelerden yapılan çağrılar için tarayıcı kurallarıdır. Oyun oyuncu uç noktaları tarayıcı oyunlarına açık olmalı, panel uç noktaları olmamalıdır.
- `test_sql_injection`: İçinde `' OR 1=1; DROP TABLE users; --` bulunan bir e-postayla giriş gönderir ve 401 bekler (200 değil, çökme değil), ve `/api/auth/me` hâlâ 401 cevaplar (yani sunucu ve tablolar hâlâ ayaktadır).
- `test_google`: Harness'in sahte Google sunucusunu kullanarak Google ile giriş (`google_claims`, o sahte sunucunun id token'ına koyduğu claim'lerin dict'idir; `CLIENT_ID` test client id'sidir).
- `test_order`: HTTP pipelining: tek bir TCP bağlantısı panel başlıklarıyla dört isteği bir anda gönderir (bir giriş POST'u, bir `GET /api/hello`, bir başka giriş POST'u ve `Connection: close` ile bir `GET /api/hello`).
- `test_profile`: Bir hesabın adı ve avatarı, her biri yalnızca kendi sahibi için. İki hesap kullanır (`owner`, `stranger`).

[part 1](../../guide/tr/backend-tests/part-1.md#ansekaibackendtestse2eaccountspy--panel-hesaplarının-e2e-testleri-kayıt-mailler-kodlar-cors-sql-enjeksiyonu-google-sıralama-profil)

### `e2e/alerts.py`

- `test_alerts`: `website.test_setup` içinden admin cookie'sini ve gizli admin yolunu (`path`) alır; admin istekleri `X-Ansekai-Admin: <path>` başlığına ihtiyaç duyar.
- `test_database_alert`: PostgreSQL'i giden ya da takılan bir node bunu main'e söyler, adminler bunu ve bittiğini duyar.
- `test_watchdog`: systemd bir servise bir Unix datagram soketi (`NOTIFY_SOCKET`) ve bir süre (`WATCHDOG_USEC`) verir; servis ona düzenli olarak `WATCHDOG=1` göndermelidir, aksi halde systemd onu yeniden başlatır.
- `test_telegram`: Bir geliştiricinin Telegram'ını hesabına bağlama. `telegram.developer@example.com` hesabını oluşturur, bot token'ını ve chat'i admin API'siyle ayarlar.

[part 1](../../guide/tr/backend-tests/part-1.md#ansekaibackendtestse2ealertspy--apihealth-uyarı-kanalları-discord-telegram-e-posta-node-bekçisi-watchdog-ve-telegram-bağlama-için-e2e-testleri)

### `e2e/billing.py`

- `test_billing`: Büyük olan. `billing(path, body, cookie)` kullanır (`/api/billing...` için bir iç yardımcı).
- `test_plan_ends`: Ücretli bir plan bittiğinde ne olur (admin gerekir). İç yardımcılar: `me`, `subscribe(email, sub_id)` (bir hesap, ödeme, abonelik ve 3 oyun yapar), `locked_ids`.
- `test_balance`: Önceden ödenmiş bakiye ("top-up"). Varsayılanlar: `cents` 0, `stopRegionsCents` 200, `stopGameCents` 50, `amounts` `[1000, 2500, 5000]`.
- `test_solo_balance`: Top-up yapan ücretsiz bir `solo` hesap. Duraklar (stops): 100'ün altında `regionsCents` veya 50'nin altında `gameCents` `invalid_amount` verir; regions game'in altındaysa `regions_below_game` verir; (300, 100) kaydedilir.
- `test_gifted_balance`: Hediye edilmiş bir planın arkasında kart yoktur: üstündeki kullanım, Solo'daki gibi bakiyeden gelir ve kredisi, bittiği ayın sonuna kadar sayılır.
- `test_balance_after_subscription`: Bir abonelik ay içinde biter: ondan sonra bakiye öder, ayın kredisi kalır ve üstüne verilen bir hediye kimin ödediğini değiştirmez.
- `test_revenue`: Admin gelir sayfası. Admin başlığı olmadan `GET /api/admin/revenue` 404'tür; başlıkla ortam `sandbox`'tır.
- `test_payment_attacks`: Para üzerinde düşmanca istekler. İç `billing(cookie, route, body, extra, content_type)`.
- `test_billing_fixes`: Düzeltilmiş para hataları için gerileme (regression) testleri. İç yardımcılar: `billing(cookie, ...)`, `subscribe(cookie, sub_id, plan, status, price)`, `runs(game, count, months_back)` (bu ay veya daha önceki bir ay için `plugin_usage` içine SQL insert/ekleme), `charges(user_id)` (`transaction_id` ...
- `test_overage_escapes`: Planın üstünde kullanılan ödenir ve yalnızca bu sunucunun bir checkout'u plan verir: düşen bir limit, reddeden bir kart, `/retry`, bankanın geri aldığı bir ödeme, son gün, başka yerden gelen checkout'lar, çağrı sınırı.
- `test_payment_orders`: Olaylar ve tıklamalar her sırada: ödemesinden önce gelen bir iade, aynı anda bir aboneliğin bitişi ve bir hediye, bir hesabın iki aboneliği, iptal edilen bir deneme.
- `test_payments_switched`: Ödemeler kapanır ve açılır, bir anda üç kez de: kapalıykenki kullanımın fiyatı yoktur, önceki borç tam bir kez borçtur ve o sırada bakiye verilmez.
- `test_paddle_hangs`: Çağrıları alıp hiçbir şey söylemeyen bir Paddle: fiyatlar onsuz cevaplanır, üç top-up bekler, diğerleri `paddle_busy` duyar ve başka herkese hizmet verilir.
- `test_payments_on_servers`: Main ya da bir node ScyllaDB'ye ulaşamazken ödemeler durur ve başlar: oyun hiç 403 vermez, aradaki kullanımın fiyatı yoktur ve bir sunucu payını söyleyene kadar `waiting` onun adını taşır. ScyllaDB ister.
- `test_use_of_members`: Eski bir sürüme dönen, yeniden ileri gelen ve aynı adla yeniden katılan bir sunucu: her çalıştırma bir kez sayılır. ScyllaDB ister.
- `test_use_of_two_rows`: Art arda aynı adı taşıyan iki sunucu: loop satırı ilkinindir ve bir kez sayılır, planın çalıştırmaları ikisinde birlikte ücretsizdir. ScyllaDB ister.
- `test_use_that_waits_with_scylla`: Bir sunucunun kullanımı admini beklerken ScyllaDB geldi: orada da hiçbir faturada ve limitte değildir, susan bir sunucu da fark edilir. ScyllaDB ister.
- `test_use_counted_twice`: 1.19.0'ın iki kez saydığı, sunucusunun sürümü bilinince gider; yalnızca öncekinden azını söyleyen bir sunucuda sayılmış olan kalır. ScyllaDB ister.
- `test_payment_links`: Paddle'ın bir ödeme bağlantısının sayfası ne öğrenir: adını söylemeden kimin olduğunu; başka satıcılardan ve ortamlardan hiçbir şey; ve bağlantı deneyen yabancılar ne Paddle'a ne de satın alanlara yük olur.
- `test_payments_of_many`: 1500 hesap: ödemelerin değişimi saniyeler içinde cevaplanır, onlar ölçülürken kimse beklemez ve işin ortasında silinebilirler.
- `test_trials`: Admin bir planın denemesini kapatır ve açar: fiyatlar, bir checkout ve yine de başlayan bir deneme onu izler, süren bir deneme kalır.
- `test_prices`: Studio için başka bir kod ve geri dönüş: sitenin gösterdiği, bir checkout'un sattığı, ve fiyatını koruyan bir abonelik.

[part 1](../../guide/tr/backend-tests/part-1.md#ansekaibackendtestse2ebillingpy--sahte-bir-paddle-ile-ödenen-planların-e2e-testleri-ödeme-checkout-webhook-iptal-aşım-tahsilatları-bakiye-denemeler-trial-fiyatlar)

### `e2e/connections.py`

- `test_tls`: `TLS_PORT` üzerinde HTTPS'in çalıştığını, engelleyen (blocking) bir route'un (kayıt) ve bir oturumun HTTPS üzerinden çalıştığını, `openssl s_client -groups X25519MLKEM768` komutunun hibrit kuantum sonrası grupta anlaştığını ve TLS portuna gönderilen düz metin HTTP'nin "Hello" almadığını kanıtlar.
- `test_links`: Büyük link testi. Sırayla şunları kanıtlar: Her oyun HTTPS üzerinden link açabilir (201); UDP modüllü bir oyunda düz HTTP üzerinden cevap 403 `tls_required` ("anahtarlar TLS olmadan asla çıkmaz"); anahtar yoksa 401.
- `test_link_new_address`: UDP için amplifikasyon önleme kuralını kanıtlar. Gerçek bir oturumun paketi yeni bir adresten gelirse, o adres paketin bayt sayısının en fazla 3 katını ve bir probe (tür 4, 16 bayt) alır.
- `test_limits`: Modül başına limitler. Şunları kanıtlar: doğrulama (bilinmeyen scope, boş pencere, kötü adres, 10'dan fazla kural, nesne olmayan değer 400 verir; yabancı 404 alır; oturumsuz 401 alır); `N requests per window` kuralı 429 `rate_limited` ve `Retry-After` ile engeller; engel modülü tüm route'larda ...
- `test_exclusive_connections`: SDK anahtarlarını ve `exclusive` anahtarını kanıtlar. Kapsadıkları: yeni oyunda SDK'lar `web, godot, unity, unity-webgl` olur; yalnızca bilinen SDK adları kabul edilir; kapatılmış bir SDK'nın `X-Ansekai-SDK` başlığı 403 `sdk_off` alır (adın her harf büyüklüğü; native SDK ve tarayıcılar devam eder); ...

[part 2](../../guide/tr/backend-tests/part-2.md#ansekaibackendtestse2econnectionspy--tls-tcpudp-linkleri-limitler-exclusive-bağlantılar)

### `e2e/content.py`

- `test_content`: İç yardımcılar: `save(body, cookie)` `/api/game/content/save` adresine gönderir; `post(route, body, cookie)` diğer içerik route'larına gönderir; `fetch(language, etag, game_key)` herkese açık route'u oyun anahtarı ve `If-None-Match` ile okur.
- `test_content_module`: Content'in "diğerleri gibi bir modül" olduğunu kanıtlar: varsayılanlar (mode http, sdkAccess true, boş limitler); yalnızca HTTP'ye izin verilir (websocket, webtransport, tcp, udp 400 verir ve bunun için `/api/link/session` 400 verir); bir kural seli 429 ile durdurur; engel ve izin listeleri 403 ...
- `test_content_storage`: Content'in bulut kayıtları (cloud saves) depolamasına sayıldığını kanıtlar. Taslak ve saklanan her sürüm paketi `game_storage.content_bytes` ve `users.storage_bytes` içinde sayılır; bir metni silmek baytlarını serbest bırakır; kullanım route'u `storage.content` gösterir; hesap dolduğunda (SQL ile 1 ...

[part 2](../../guide/tr/backend-tests/part-2.md#ansekaibackendtestse2econtentpy--yerelleştirme-metinleri-ve-uzaktan-config)

### `e2e/faults.py`

- `test_database_outage`: PostgreSQL `down` olur: panel ve bir oyuncunun kaydı 2 sn'den kısa sürede 503 `database_unavailable` alır; `/api/health`, `failing` içinde `database` listeleyerek 503 verir; adminler Discord'da "Problem: PostgreSQL doesn't answer" mesajını duyar; sunucu yaşar.
- `test_slow_statement`: Bir tabloyu çok uzun bekleyen bir ifade 503 `database_unavailable` ile biter, bu sırada diğer herkes devam eder.
- `test_ended_connections`: PostgreSQL boştaki bağlantıları bitirir, sonraki istekler hiçbir şey olmamış gibi cevaplanır.
- `test_refused_upload`: Veritabanı bir yüklemenin sonunda gider: dosya yoktur ve baytları sonraki süpürmelerle gider.
- `test_scylla_outage`: ScyllaDB yoksa atlanır (bir satır yazdırır). `down` ve `hang` için: oyuncular yine 2 sn'nin altında kaydolur (kullanım ve loglar için asla beklemezler), adminler sorunu duyar, health `scylla` listeler, panel yine çalışır, sonra "Resolved" gelir.
- `test_main_crash`: Bir oda sırasında main'e SIGKILL gönderilir, `server_environment` ile yeniden başlatılır; adminler "started again after it stopped without a shutdown" mesajını duyar; ölen sürecin odası SQL'de kapatılır (`rooms.open = f`) ve ona katılmak 404 `room_not_found` verir; kayıtlar veritabanında olanla ...
- `test_silent_player`: `hang` olan bir `FaultProxy` arkasındaki oyuncu (telefonun sinyali kesilmiş gibi). Diğer oyuncu oynamaya devam eder (5 sn içinde 20 tick daha).
- `test_main_restart_keeps_regions`: Main, bir bölgenin sunucusunu `suspect` olarak hatırlarken yeniden başlar: bölge için olay açılmaz ve orada hemen oda açılır.
- `test_start_waits_for_database`: Veritabanı proxy'si `down` olan bir node başlatır: 3 sn sonra hâlâ yaşıyordur (bekler); `up` olunca başlar.
- `test_migrations_wait`: Kendi veritabanında `ansekai --migrate`: bir dosya tablosunu bekler ve başka kimseyi tutmaz, zamanında vazgeçer ve aynı anda iki tanesi başlayınca bir kez çalışır.
- `test_file_limit`: Node 1'i başlatır, `prlimit` ile descriptor limitini mevcut+40'a düşürür, 300'e kadar bağlantı açar, sonra sunucunun yaşadığını, 3 sn'de 1 sn'den az CPU kullandığını (boşa dönmediğini) ve sel kapandıktan sonra `/api/site`'a tekrar cevap verdiğini kanıtlar. Node'u UBSan'ın vptr kontrolü olmadan çalışır (`ubsan-no-descriptors.supp`), o kontrolün pipe'ı için bir descriptor gerekir.
- `test_disk_full`: Kullanıcı isim alanları (user namespaces) gerekir: `unshare -Urm ... mount tmpfs` başarısız olursa atlanır.

[part 2](../../guide/tr/backend-tests/part-2.md#ansekaibackendtestse2efaultspy--sunucu-çalışırken-veritabanları-disk-descriptorlar-ve-süreçler-arızalanır)

### `e2e/fuzz.py`

- `test_network_fuzz`: Çıktı klasörünü oluşturur, fuzzer'ı çalıştırır, sayıları ve durumları yazdırır, sonra sunucunun cevap vermeyi hiç bırakmadığını ve hiçbir route'un 500 cevaplamadığını kontrol eder.

[part 2](../../guide/tr/backend-tests/part-2.md#ansekaibackendtestse2efuzzpy--rastgele-düşmanca-istekler)

### `e2e/game_mail.py`

- `test_game_mail_accounts`: Bir mail hesabı için ne yazılabileceği, onu kimin görebileceği ve bir planın kaç tane olduğu. Parola veritabanında kilitlidir, başka bir sunucu onu yeniden ister ve bunların hiçbiri için bağlantı kurulmaz.
- `test_game_mail_sending`: Bir deneme TLS üzerinden ve girişle gider, her ret olduğu gibi söylenir. Bu makineye çıkan bir ad bağlantı açmaz ve hiçbir şey demeyen bir sunucu başkasını bekletmez.
- `test_game_mail_logins`: Bir müşterinin bir saatte beş reddedilen girişi. Değiştirilmiş bir satır ya da kayıp bir anahtar parola açmaz, silinen bir oyun girişlerini unutur.
- `test_game_mail_reset`: Unutulan bir parola için kod: her adres için aynı cevap, beş deneme, bir kod bir kez çalışır, her oturum kapanır.
- `test_game_mail_addresses`: Bir oyuncu adresini kanıtlar ve başka birine geçer, kanıtlanmış bir posta kutusu onay vermelidir.
- `test_game_mail_templates`: Şablonlar, resimler, önizleme ve bir mailin gitmemesinin her sebebiyle `ansekai.mail.send`.
- `test_game_mail_languages`: Birçok dilde tek tasarım, kodun istediği dil ve şablonda o dil yoksa ne olduğu.
- `test_game_mail_code_looks`: Oyunun tasarımındaki kodlu mailler: sözler durur ve okunur, başka bir oyunun resmi resim değildir.
- `test_game_mail_pictures`: Logolu ve her oyuncu için ayrı QR kodlar, kesilen resimler, bir adresten gelen resimler ve yazı tipleri; hiçbir değer başka yere götürmez.
- `test_game_mail_choices`: Bir mailin altındaki sayfa: açmak hiçbir şeyi değiştirmez, uydurma linkler hiçbir şey açmaz, bir hayır yeni bir ad ve yeni bir adres için de geçerlidir.
- `test_game_mail_sdks`: Aynı çağrılar Node'da Web SDK ve C fonksiyonlarıyla native SDK üzerinden.
- `test_game_mail_takeover`: Başkasının eline geçmiş bir hesap sahibine döner ve kimse bir posta kutusunun günde on mailini aşamaz.
- `test_game_mail_nodes`: Başka sunucudaki bir oyun kendi maillerini gönderir, sahibi değişiklikleri main üzerinden duyar ve başka yerdeki bir oda home'a sorar.
- `test_game_mail_unlimited`: Limitsiz bir sunucunun yüz adresi vardır ve Solo hızına bağlı değildir.
- `test_game_mail_stop`: Main maillerinin ortasında durur ve her biri bir kez ulaşır.
- `test_game_mail_lanes`: Bir müşterinin sahip olduğu, yaptığı ya da başına gelen şey başkasının maillerini bekletmez.
- `test_game_mail_removed`: Bir adres, mailleri yoldayken kaldırılır.
- `test_game_mail_names`: İkisi de duran iki şablon, önceden adları ne olursa olsun iki ayrı şeydir.

[part 2](../../guide/tr/backend-tests/part-2.md#ansekaibackendtestse2egame_mailpy-oyunların-oyuncularına-mailleri)

### `e2e/games.py`

- `test_games`: Şunları kanıtlar: oyun route'ları oturum ister; hesaplar `solo` ile ve oyun limiti 1 ile başlar; ad doğrulama (boş, 60 karakterden uzun, kontrol karakterleri, JSON olmayan content type hepsi 400); oluşturma adı kırpar; solo limiti 403 `game_limit` verir; bilinmeyen plan 400; başka site türünden ...
- `test_game_limit_race`: Sekiz thread solo bir hesapta aynı anda oyun oluşturur: tam olarak biri 201, yedisi 403 alır ve yalnızca bir oyun vardır.
- `test_modules`: Oyun detayını ve modül ayarlarını kanıtlar: auth gerekir; başkasının oyunu 404; kötü id 404; varsayılanlar (reliable, http, chacha20_poly1305, metotlar kapalı, 32 karakterlik anahtar); yabancı değiştiremez; geçersiz delivery'ler (`smoke`; auth kaybolamaz veya düşürülemez olduğu için `unreliable` ve ...
- `test_players`: Şunları kanıtlar: kapalı metot 403 verir; anahtar gerekir (hiç yok veya yanlış 401 verir); JSON olmayan 400; kötü e-posta veya kısa parola 400; kayıt e-postayı küçük harfe çevirir ve hash'i asla döndürmez; `/api/players/me` oyuncu token'ı ister (panel cookie'si token değildir); çift e-posta 409 ...
- `test_sdk_access`: Bir modül üzerindeki `sdkAccess`'i kanıtlar: varsayılan true; boolean olmalı; false iken giriş, kayıt, `me` 403 `sdk_disabled` verir, link anahtarı yok, ama panel oyuncuları yine okur; UDP'de de aynısı; oturumlar kapatılmış modülden sağ çıkar.

[part 2](../../guide/tr/backend-tests/part-2.md#ansekaibackendtestse2egamespy--oyunlar-modüller-oyuncular-sdk-erişimi)

### `e2e/kumi.mjs`

- Node script (test fonksiyonu yok; tüm betik bir kontroldür, bir Python takımı başlatır): panelin Kumi derleyicisine Node köprüsü. [part 2](../../guide/tr/backend-tests/part-2.md#ansekaibackendtestse2ekumimjs--panelin-kumi-derleyicisine-node-köprüsü)

### `e2e/jams.py`

- `test_jams`: Game jam'leri kanıtlar: admin oluşturur, tek giriş yolu olarak kod, verdikleri bir oyunluk yer ve bitişleri.
- `test_jam_places`: Aynı anda birkaç jam; hangi oyunun hangisi için olduğunu sahibi seçer, planda asla fazla oyun kalmaz.
- `test_jam_sign_up`: Bir jam'in koduyla kayıt olan hemen içindedir, ön kayıt açık da olsa kapalı da olsa, ve hesap sayısı yeri asla geçmez.
- `test_jam_gifts`: Bir jam'in katılımcılarına plan ve bakiye, arada ne olursa olsun her birine bir kez, ve bunlar gelir sayılmaz.
- `test_jam_nodes`: Limitler başka sunucudaki oyuna ulaşır ve orada biter.

[bölüm 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestse2ejamspy--game-jamler)

### `e2e/office_log.py`

- `test_came_from`: Bir hesabın nereden geldiği: bağlantının etiketi şifreyle, Google üzerinden ve ön kayıtla; içine başka bir şey yazılamadığı ve başkasının okuyamadığı.
- `test_log_steps`: `office_log_test`'i çalıştırır: tabloların listesi, değişiklik kaydının her adımı, her kaza, sonra yan yana yazarlar, kesintiler ve durmalar.
- `test_undo`: Yanlış bir `DELETE` ve yanlış bir `UPDATE`, çalışan main'de satır satır geri alınır ve başka hiçbir şeye dokunulmaz.
- `test_undo_shown`: 130 hesabı yanlış değiştiren bir `UPDATE`; aralarında aynı dakikada alınmış bir plan, bir limit ve bir yasak: bunlar ekrandadır; bir hata planları değiştirirken alınan bir plan da öyle. Herkese verilip geri alınan bir plan, planların geçmişinden de çıkar.
- `test_undo_harm`: Geri gelmemesi gerekenler ve hiçbir şeyi geri getirememesi gerekenler.
- `test_slow_log`: Kaydın bir adımı, bir isteğin sürebileceğinden uzun sürer: başka kimse bunu fark etmez.
- `test_log_server`: Kaydın çevresindeki sunucu: yedek, öldürülme, migration, eski sürüm, yazılamayan ve karşılaştırılmayan bir satır, yer kalmaması, kayıt istenmemesi, node.
- `test_log_of_the_run`: Koşunun yaptığı her şey main'inin kaydındadır ve hiçbir an bir şey eksik değildi.

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestse2eoffice_logpy--değişiklik-kaydı-ve-bir-bağlantının-etiketi)

### `e2e/plans.py`

- `test_plan_store`: Plan tablosunun her değişikliği, reddettiği her kelime ve aynı andaki değişiklikler.
- `test_plan_page`: Planlar sayfasının her rotası, reddettiği her kelime, daha eski bir durum üzerinde bir değişiklik, aynı anda altı tane.
- `test_plan_prices`: Paddle kodları: hangileri alınır, kimindir, hangileri sorulur, ve anahtarı olmayan bir ortam.
- `test_plan_checkouts`: Planlar durdurulup fiyatlar değişirken checkout'ta duran ya da zaten ödeyen, artık hiçbir şey satılmadığında da.
- `test_plan_import`: Env dosyasındaki fiyatlar bir kez veritabanına gider, bir sunucuda o ana kadar ne olursa olsun.
- `test_plan_gate`: İkinci adım açıkken: her kritik değişikliğin sözleri, ve mail yoldayken değişen bir durum.
- `test_plans`: Adminin yaptığı bir planın limitleri main'de tutar ve hiçbir hesap bedava plan alamaz.
- `test_plans_nodes`: Ağın başka bir sunucusunda da tutarlar, herkes sınırsızken de.
- `test_plans_older_node`: Eski sürümdeki bir node bildiği en büyük planı alır ve hiçbir şey kaybetmez.

[bölüm 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestse2eplanspy--adminin-planları)

### `e2e/kumi.py`

- `test_kumi`: İç yardımcılar `panel`, `detail`, `rpc`. Şunları kanıtlar: dokümanlarda bir `kumi` sayfası vardır ve `luau` sayfası ona işaret eder; `SUM` sorunsuz derlenir; bir grafikten oluşturulan plugin, grafiği ve kaynağı kaydedildiği gibi tutar; yayın `sum` handler'ını üretir; sürümde `kumi: True` vardır; ...

[part 2](../../guide/tr/backend-tests/part-2.md#ansekaibackendtestse2ekumipy--kaydedilen-yayınlanan-ve-çalıştırılan-kumi-grafikleri)

### `e2e/latency.py`

- `test_remote_latency`: Neyi kanıtlar: home'a yavaş bir bağlantısı olan bir node üzerindeki oda tick hızını korur, hiçbir tick bir gidiş-dönüşü beklemez, home'daki bir değişiklik node kopyasına bir saniye içinde push ile ulaşır ve hiçbir oyuncu adımı kaybolmaz ya da iki kez sayılmaz.
- `test_remote_shutdown`: Neyi kanıtlar: temiz biçimde duran bir node, çıkmadan önce son değişikliklerini gönderir ve ödünç aldığı oyuncu verisini home'a geri verir.
- `test_remote_crash`: Neyi kanıtlar: bir node oyuncu verisini tutarken ölürse (SIGKILL), home'a yapılan bir yazma uzun beklemez (4 sn altında), veriyi geri alır, yazmayı saklar ve oyuncu home'daki bir odada devam edebilir.
- `test_remote_hang`: Neyi kanıtlar: cevap vermeyi bırakan bir node (SIGSTOP, bozuk bir ağ gibi), uyandığında home'un daha yeni yazmasının üzerine yazamaz.
- `test_remote_move`: Neyi kanıtlar: önce Europe'ta sonra Asia'da oynayan bir oyuncu hiç steps kaybetmez; veri node'dan node'a home üzerinden taşınır.
- `test_home_away`: Neyi kanıtlar: bir oyunun home'u ölür ve bir lease'in ömründen uzun süre uzak kalır; node'daki odası oynamaya devam eder, açık kalır ve home dönünce saydığı her şey ulaşır.
- `test_node_comes_back`: Neyi kanıtlar: ölüp hemen geri gelen bir node aynı lease'i tutar ve ilk değişiklikleri diğerleri gibi sayılır; kod id'sini hangi harflerle yazarsa yazsın bir oyuncu tek oyuncudur.
- `test_remote_gift`: Neyi kanıtlar: önce bir oyuncuyu, sonra bir node'da oynayan başka birini yazan home kodu her seferinde geçer ve ne hediye ne de odanın bir adımı kaybolur.
- `test_remote_open`: Neyi kanıtlar: kodun kendi transaction'ı içinde, burada ya da bir node'da açtığı bir oda o kaydedilince başlar, kodun önceden yazdıklarını bulur, kodun eklediği oyuncuları alır ve açık kalır; kod hata verirse ya da odayı yeniden kapatırsa oda yoktur; hemen biten ya da başlayamayan odanın kaydı kapalıdır ve loglarda bir satırı vardır.
- `test_remote_flood`: Neyi kanıtlar: bir oda cache'e olabildiğince hızlı yazarken, aynı node'daki başka bir oyunun odası da aynı oyunun başka bir odası da home'un cevaplarını alır; home sessizken node'un belleği 150 MB'tan az büyür ve sonra odalar devam eder.
- `test_blocked_call`: Neyi kanıtlar: arka planda bekleyemeyen bir çağrı, home sessizken on saniye sonra biter.
- `test_older_node`: `E2E_OLDER_NODE` ile, eski bir sürümün gerçek bir sunucusuyla çalışır. Neyi kanıtlar: odalarının hiçbir yazması şimdiki main'in yanında TCP, QUIC ve HTTP üzerinden kaybolmaz.

[part 3](../../guide/tr/backend-tests/part-3.md#ansekaibackendtestse2elatencypy--yavaş-ağda-uzak-nodelardaki-odalar-ve-node-arızaları)

### `e2e/load.py`

- `test_room_load`: Neyi kanıtlar: oyuncular her aşamada katılabilir (tek sert denetim her satır için `joined > 0`); gerisi bir rapordur.

[part 3](../../guide/tr/backend-tests/part-3.md#ansekaibackendtestse2eloadpy--oda-yük-testi-sürücüsü)

### `e2e/load_room.mjs`

- Node script (test fonksiyonu yok; tüm betik bir kontroldür, bir Python takımı başlatır): `load.py` için tek bir bot süreci. [part 3](../../guide/tr/backend-tests/part-3.md#ansekaibackendtestse2eload_roommjs--loadpy-için-tek-bir-bot-süreci)

### `e2e/metrics.py`

- `test_metrics`: Sırayla kanıtlar: 1. Bu makineden `GET /metrics`, `text/plain` içerik türüyle 200 döndürür ve şu seri adlarını içerir: `ansekai_requests_total{class="5xx"}`, `ansekai_request_duration_seconds_bucket{le="+Inf"}`, `ansekai_db_queries_total`, `process_resident_memory_bytes`, `ansekai_connections`, ...

[part 3](../../guide/tr/backend-tests/part-3.md#ansekaibackendtestse2emetricspy--grafikler-ve-prometheus-metrics)

### `e2e/native.py`

- `test_native_sdk`: Neyi kanıtlar: tüm istemci oturumu (kayıt, veri vb., `ansekai_smoke` içinde yapılır) düz HTTP üzerinden, test sertifikasıyla TLS üzerinden, "insecure" (güvensiz; geliştirici sunucusu, denetim yok) TLS üzerinden çalışır ve güvenilmeyen bir sertifika reddedilir.
- `test_native_rooms`: Neyi kanıtlar: odalar C API üzerinden her bağlantı kipinde, ML-KEM çeşidiyle çalışır ve düz HTTP üzerindeki bir UDP odası websocket'e geri düşer (fallback).
- `test_native_sync`: Neyi kanıtlar: C API üzerinden senkronlanan nesneler: bir kahraman (hero) bir duvara yürür ve içinden geçer, başka bir oyuncu bunu anlık görüntülerden çizer; websocket, webtransport ve udp üzerinde ve %25 paket kaybıyla UDP üzerinde.
- `test_native_links`: Neyi kanıtlar: data ve realtime modülleri sunucunun sunduğu her şifre ve anahtar değişimi birleşimiyle çalışır ve yalnızca UDP olan bir modül tarayıcı kipine geri düşer.
- `test_native_faults`: Neyi kanıtlar: bir test kütüphanesinin (`libansekai_netfault.so`, `LD_PRELOAD` ile yüklenir) yarattığı ağ arızaları doğru ele alınır.
- `test_native_tls`: Neyi kanıtlar: SDK'nın TLS'i önce X25519MLKEM768'i (kuantum sonrası (post-quantum) hibrit anahtar değişimi) sunar, sunucuda yoksa X25519 kullanır, eski bir sunucuda TLS 1.2 kullanır; güvenilmeyen bir sertifika reddedilir; `insecure` kipi yalnızca bu makinedeki bir sunucu için çalışır; oturum ...
- `test_native_files`: Neyi kanıtlar: depolama modülü yalnızca bir WebSocket'e izin verse ve oyun Web SDK göndermese bile dosya (storage) baytları HTTP üzerinden gider; çeşitli yollar çalışır; dokümanlar native SDK'dan söz eder.
- `test_native_timeline`: Neyi kanıtlar: C API'nin zaman çizelgesi (timeline) oda anlık görüntülerini harmanlar ve açıları kısa yoldan döndürür.
- `test_godot`: Neyi kanıtlar: Godot eklentisi gerçek bir başsız (headless) Godot içinde uçtan uca çalışır.
- `test_unity`: Neyi kanıtlar: Unity paket çekirdeği (editör dışında `dotnet` ile derlenir) gerçek native kütüphaneye ve bu sunucuya karşı geçer.
- `test_native_siv`: Neyi kanıtlar: SDK içindeki AES-GCM-SIV kodu başka bir gerçeklemeyle (Python `cryptography` kütüphanesinin `AESGCMSIV` sınıfı) uyuşur.
- `test_native_reconnect`: Neyi kanıtlar: bir istemcinin gerçek zamanlı aboneliği, sunucunun oyunun her soketini kesmesinden sağ çıkar.

[part 3](../../guide/tr/backend-tests/part-3.md#ansekaibackendtestse2enativepy--native-sdk-godot-ve-unity-uçtan-uca-testleri)

### `e2e/members.py`

- `test_broken_member`: Test bir üyeyi kendisi oynar (`Member`): bir kodla katılmıştır, kendi anahtarı vardır, HTTP üzerinden cevap verir, gossip konuşur ve bağlantı alır. Main'in ondan ne çıkardığını kanıtlar: bir node'un sayfaları, betikleri ve yönlendirmeleri tarayıcıya hiç ulaşmaz, bitmeyen bir cevap kesilir, okumayı bırakan bir üyeye giden çağrılar zamanında biter ve iki kez gönderilmez, gossip'te başka türde alanlar hiçbir şeyi bitirmez, haberler sertifikayla gelir ve bilinmeyen adlar sorulur, main kendisi hakkındaki daha yüksek bir sayının üstünden devam eder, bir üyenin 16 bağlantısı olur ve çıkarılan bir üye ne çağrı, ne ticket, ne oyuncu, ne de bağlantı alır.
- `test_member_trips`: Test bir odanın sunucusunu oynar ve yolculuklarını gönderir. Neyi kanıtlar: bir çağrıyı alıp giden bir sunucuya çağrı yeniden gönderilmez, bir yazma kaç kez gelirse gelsin bir kez sayılır, geç gelen ya da bir başlangıçtan öncesine ait bir yolculuk bir şey yapmaz, aynı anda gelen iki yolculuk sırayla çalışır, 15.000 kez yazılmış bir lease bir kez yenilenir ve iyi bir anahtarı ya da değeri olmayan bir değişiklik hiçbir şeyi durdurmaz.
- `test_older_member`: Test 1.18'deki bir sunucuyu oynar. Neyi kanıtlar: home ona meşgul olduğunu hiç söylemez, yazmaları bir beklemeden ve veritabanının yokluğundan sonra ulaşır.
- `test_silent_region`: Kod, sunucusu hiç cevap vermeyen bir bölgede odalar açar. Neyi kanıtlar: kod hepsini birlikte kısa bir süre bekler, sunucuya her biri için sorulmaz, hiçbir kayıt açık kalmaz.
- `test_failing_writes`: Bir odanın yazmasının kaydedildiğinde bittiğini kanıtlar: tutulan bir satır, her zaman çok yavaş olan bir yazma, uzakta olan ya da bağlantılarını bitiren bir veritabanı.
- `test_calls_beside`, `test_writes_in_parts`: Tutulan bir satırın tek bir yazmayı durdurduğunu ve oyununun geri kalanını durdurmadığını, eski bir sunucunun hiçbir şeyinin iki kez yapılmadığını iki tarafta kanıtlar.
- `test_busy_row`: Çoğunun istediği bir satır için yazmaların sırasının geldiğini kanıtlar.
- `test_silent_server`: Hiçbir şey söylemeyen bir sunucuda oda kapatmanın ve oyuncu eklemenin kimseyi bekletmediğini kanıtlar.
- `test_close_and_write`: Bir odayı bitirip yazan kodun, o odanın yazmalarını beklemediğini kanıtlar.
- `test_many_starts`: Başka yerde birçok odanın yan yana başladığını ve giden bir oyunun onları beklemediğini kanıtlar.
- `test_lost_answers`: Bir cevap kaybolduğunda sayan bir yazmanın ve bir odanın kullanımının bir kez sayıldığını, sessiz bir sunucunun oyuncularına ihtiyaç duyan kimseyi bekletmediğini kanıtlar.
- `test_slow_games`, `test_slow_worlds`: Yavaş bir oyunun yolculuklarının ve başlatmalarının ötekileri rahat bıraktığını kanıtlar.
- `test_home_starts_again`: Home yeniden başladıktan sonra yeniden gelen bir yolculuğun ve bir beat'in bir kez sayıldığını kanıtlar.
- `test_join_while_it_starts`: Bir oyuncunun başka yerdeki bir odanın başlamasını beklediğini, bir tahminin ise hiçbir şey beklemediğini kanıtlar.
- `test_home_takes_less`: Oda yazmalarının, tek çağrıda daha azını alan bir home'a da ulaştığını kanıtlar.
- `test_member_quic`: Neyi kanıtlar: bir üye QUIC üzerinden cevabını alır ve bağlantısını korur, admin onu çıkarınca saniyeler içinde kaybeder. `aioquic` yoksa atlanır.
- `test_far_clock`: Neyi kanıtlar: saati bir zamanlar bir ay ileri olan bir main, hatırladığı numarayla da yalnızca imzaladığı bir numarayla da kendisi için cevap verir, birinin uydurduğu numarayla vermez.
- `test_forgotten_member`: Neyi kanıtlar: main'in sustuğunu yazdığı anda admin'in unuttuğu bir üye unutulmuş kalır ve temiz bir sunucu onun adıyla katılır.
- `test_member_addresses`: Neyi kanıtlar: bir üyeyi yalnızca main'in ping'ine verilen imzalı bir cevap taşır ve firewall'da bir adresi açık tutar. Yeniden gönderilen ya da aktarılan paketler bunu yapmaz ve çıkarılan bir üye hiçbir adresini açık bırakmaz.

[part 4](../../guide/tr/backend-tests/part-4.md#ansekaibackendtestse2ememberspy--bozuk-ya-da-yanlış-ellerdeki-bir-üye)

### `e2e/network.py`

- `test_network`: Büyük hikâye testi. `admin` yönetici çerezidir, `path` gizli yönetici yoludur (`X-Ansekai-Admin` başlığında gönderilir).
- `test_main_moves`: Neyi kanıtlar: main'in adı bir süre başka yere götürür ve main üçüncü bir adreste geri gelir; her üye onu yeniden başlatmadan 90 saniye içinde bulur ve öteki adreste dinleyen hiçbir şey elde etmez. `unshare` ya da bir konteynerde root ister.
- `test_updates`: "Update drain" (güncelleme boşaltma) mekanizmasının çalıştığını kanıtlar. Yeni bir sürüm almak istenen node yeni oda açmaz, çalışan odaların bitmesine izin verir ve odalar bitince kurulum yapar.
- `test_peer_transports`: Üyelerin birbirini TCP, QUIC ya da HTTP üzerinden çağırabildiğini ve rotaların bunu umursamadığını kanıtlar. QUIC üzerinden 150 çağrı gider, bir bağlantının başta açtığı stream'den fazla.
- `test_peer_strangers`: Peer portunun yabancılara karşı güvenli olduğunu kanıtlar. Hello göndermeden 300 düz TCP bağlantısı açar; 256'dan fazlası açık kalamaz (`held <= 256`); HTTP çöpü gönderen bir bağlantı hemen kapatılır; üyeler birbirine hâlâ ulaşır; tüm sessiz bağlantılar birkaç saniye sonra kapatılır.
- `test_room_network`: En uzun test: main'in bir oyunu, başka bir bölgedeki bir node üzerinde oda çalıştırır.
- `test_homes`: `{"local": id, "remote": id}` döndürür. Yöneticiye `live` planı verir.
- `test_quotas`: Bulut kayıt kotasının sunucular arasında sayıldığını kanıtlar. Her sunucu ScyllaDB `signed_usage` tablosuna kendi imzalı satırını yazar; kimsenin imzalamadığı satırlar sayılmaz.
- `test_scylla_login`: ScyllaDB girişi, giriş isteyen bir kümeye karşı, yalnızca `E2E_SCYLLA_LOGIN` ile: yanlış bir şifre söylenir, doğrusu yeniden başlatmadan bağlanır, sonradan yazılan yanlış bir şifre bağlantıyı olduğu gibi bırakır.
- `test_databases`: Ağ sayfası her sunucunun hangi veritabanlarına ulaştığını söyler ve orada yazılan ScyllaDB girişi her node'a ulaşır.
- `test_member_keys`: Her üyenin kendi imza anahtarı olduğunu ve ele geçirilmiş bir üyenin başkası adına konuşamayacağını kanıtlar.
- `test_gossip_attacks`: Gossip'in paylaşılan anahtarla bile taklit edilemeyeceğini kanıtlar. Uydurma üyeler (`http://evil.test`, sahte imzalı sahte bir sertifika) yok sayılır; bir üye başka birini ölü ilan edemez (`alive` kalır); iki uydurma ad iki suçlayan değildir (node 2 saniyelik sorgulama boyunca `alive` kalır); ...
- `test_delete_games`: Oyun silmeyi kanıtlar. Yardımcılar `create` (bir oyun yapar ve e-posta/şifreyi açar), `wait_until`, `delete`.
- `test_holds`: Hesaplar üzerindeki yönetici hold'larını (suspend, ban) kanıtlar. Node'u döndürür (yeniden başlamış olabilir).
- `test_releases`: Node'lar için sürüm indirme rotalarını kanıtlar. `/api/network/release`, `X-Ansekai-Network-Key` içinde ağ anahtarı gerektirir (yoksa ya da yanlışsa 403, sürüm yoksa 404).
- `test_copies`: Kilitli kopyaların rotalarını kanıtlar ve gerçek `deploy/scripts/copies.py` programını onlara karşı çalıştırır. Yalnızca ağ anahtarıyla, admin'in oturumu yetmez. En yeni önce ve bayt bayt, bütün olmayan kopya atlanır, hiçbir ad başka dosyaya ulaşmaz, silen bir şey yoktur ve çok fazla alan adres 429 alır.
- `test_rollouts`: İmzalı bir sürümün node'lar arasında otomatik dağıtımını (rollout) kanıtlar. Yardımcılar `rollout`, `change`, `wait_for`, `sign(sequence)` (sahte bir `latest.json` yazar), `member`, `answer` (root update unit yanıtlamış gibi `take-state.json` yazar).

[part 4](../../guide/tr/backend-tests/part-4.md#ansekaibackendtestse2enetworkpy--üyeler-gossip-sunucular-arası-odalar-kotalar-holdlar-sürümler-rolloutlar)

### `e2e/new_games.py`

- `test_new_games`: Hangi sunucular yeni oyun kabul eder: kurulumun cevabı, anahtar ve onu kimin çevirebileceği, açık sunucusu olmayan bir bölge ve ağ; panel, jam'ler, programlar ve asistanlar için; sunucusu tam kapatılırken yapılan bir oyun ve ağın kendiliğinden geri getirdiği bir sunucu.

[part 4](../../guide/tr/backend-tests/part-4.md#ansekaibackendtestse2enew_gamespy--hangi-sunucular-yeni-oyun-kabul-eder)

### `e2e/office.py`

Kök anahtarı, bir main'i ve node'ları olan, veritabanlarını testlerin kopyaladığı, sildiği ve geri koyduğu ayrı bir ağ.

- `test_office_papers`: main'in başka bir makine olduğunu kim söyleyebilir. Başka her anahtarla yapılan, başka bir ağın ya da main'in olan, değiştirilmiş ya da daha eski kağıtlar hiçbir şeydir; doğrusu main'i kapatır, yeniden başlayınca da kapalı kalır ve bir node yalnızca ondaki anahtarla emir alır.
- `test_office_restore`: bir main ölür ve daha eski bir kopyadan geri gelir. Yanlış ya da eksik bir kağıt hiçbir şeyi değiştirmez, ikinci bir çalışma da. Paddle önce yoktur ve hiçbir ücret alınmaz; sonra hiçbir hafta iki kez ödenmez, kopyadan beri gelen müşteriler, oyunlar, engeller ve silmeler yeniden bilinir. Kopyadan önce kapatılmış bir hesap, bir node ve Paddle onu hâlâ bilse de kapalı kalır. Eski makine kapalı kalır, listesi adı verilen tek bir hesabı şifresiz ve daha düşük bir limiti geri getirir, bakiyeyi ve o zamandan beri kapatılmış bir hesabı adıyla söyler.
- `test_office_late_events`: kopyadan saatler önce yapılmış ama Paddle'ın ancak sonra söyleyebildiği bir ödeme, main listeyi beklerken yeniden gelen webhook'lar, satın alıp kaybolan ve yeniden kaydolan biri: hiçbir şey kaybolmaz, hiçbir şey iki kez sayılmaz. Olayları okuyamayan bir anahtar söylenir, artık okuyabildiği de bir tur sonra.
- `test_office_own_name`: diğer bütün sunucular da gitmiştir, yani eski makineye söyleyebilecek kimse yoktur. Kağıdı, yeni makineye götüren kendi adında duyar ve biter.
- `test_office_cut_off`: kimseyi ya da ağının yarısını duymayan bir main kimseden ücret almaz; aynı diske sahip iki makine de almaz; yalnızca bağlantısı kopmuş olan, bir node yeni main'i bilince biter.
- `test_office_alone`: kök anahtarı olmayan tek bir sunucu. Elle geri konan veritabanı fark edilir ve hiçbir hafta iki kez ödenmez. Başka bir makinede sunucunun daha sonraki ömrü olur ve önceki makine durur.
- `test_office_late_server`: kopyadan sonra katılmış bir sunucunun adı yazılır ve kendiliğinden anahtar almaz; bir kodla yeniden katılır ve oyunları geri gelir.
- `test_office_node`: kopyadan gelen bir node ve `E2E_OLDER_NODE` varsa geri gelen bir main'in yanında daha eski sürümden gerçek bir node.
- `test_office_signed_out`: biri bir node'un anahtarlarını götürmüştür. Admin o ad için yeni bir kod yapana kadar geçerlidirler, ondan sonra hiçbir işe yaramazlar. Node o kodla katılır ve oyunları üzerindedir.
- `test_office_slow_node`: bir node'un yerindeki biri kopyadan geldiğini söyler ve oyunlarını tek tek ya da dolu sayfalarla yavaşça anlatır. Main yine de herkese zamanında sorar.

[part 4](../../guide/tr/backend-tests/part-4.md#ansekaibackendtestse2eofficepy--kopyadan-geri-gelen-bir-main)

### `e2e/way_back.py`

- `test_files_in_copies`: Oyuncu dosyalarının kilitli bir kopyaya giden ve boş bir depoya dönen yolu, gerçek `deploy/scripts/copies.py` ve gerçek programla: onları root'tan başka kimse okumaz, bir paket onlar hakkında bir şey söylemez, silinen biri anahtarını kaybeder, başka bir sunucu yalnızca imzalananı ve sığanı alır, her gece her şeyi yeniden yazan bir hesap başkasının yerini doldurmaz, bir indeks paketlerinde olandan çoğunu adlandıramaz, yanlış bir dosya ya da satır diğerlerini engellemez.
- `test_two_of_one_server`: Tek bir sunucu olan iki makine. Daha sonraki ömür sürer, diğeri durur; sunucunun anahtarı olmadan kimse onu durduramaz, ve root sunucunun orada olmadığını söylüyorsa hiçbir şey başlamaz.

[part 4](../../guide/tr/backend-tests/part-4.md#ansekaibackendtestse2eway_backpy--bir-sunucunun-başka-bir-makinede-geri-gelmesi-için-gerekenler)

### `e2e/oauth.py`

- `test_oauth`: İddialar, sırayla: Metadata: `/.well-known/oauth-authorization-server` içinde `issuer`, `token_endpoint`, `code_challenge_methods_supported == ["S256"]` vardır; `/.well-known/oauth-protected-resource/mcp` kaynağı `PUBLIC/mcp` olarak adlandırır.
- `test_oauth_ends`: Yoldaki bir kod ya da token çifti yeni bir paroladan, bir iptalden ya da programın geri alınmasından sonra ölüdür, geri gelen bir yenileme token'ı zincirini bitirir.
- `test_mcp`: İddialar: token olmadan `/mcp` 401 verir ve `WWW-Authenticate` kaynak metadata'sını gösterir; ölü bir token `error="invalid_token"` verir; `GET /mcp` 405 verir.
- `test_docs_mcp`: `/mcp/docs` girişsiz, iki araçla cevap verir ve yanında hangi token gelirse gelsin başka hiçbir şeyi yoktur; bir adresin ve bir IPv6 hattının limiti, gövdenin boyutu; gerçek sorular doğru sayfayı bulur; değişen bir sayfa; bir sayfanın tek başlığı; kapalı bir sitede bir yabancı için doküman yoktur.

[part 4](../../guide/tr/backend-tests/part-4.md#ansekaibackendtestse2eoauthpy--oauth-21-ve-mcp-sunucusu)

### `e2e/operations.py`

- `test_operations`: İddialar: sayfa yalnızca yöneticiye açıktır (yönetici yolu olmadan 404). AWS maliyetleri başlangıçta bir kez geldi (`configured`, `problem` yok); istekte filtre yoktu ve REGION'a göre gruplandı; bu ay toplamı 2.0, her iki bölgeyle.

[part 4](../../guide/tr/backend-tests/part-4.md#ansekaibackendtestse2eoperationspy--sahte-bir-dış-dünyayla-yönetici-operations-sayfası)

### `e2e/players.py`

- `test_tokens`: Üç token türünü ve ömür ayarını kanıtlar. Ayarlar `opaque`, `days` 30, açık anahtar uzunluğu 64 hex ile başlar ve panel ayrıntısı asla "secret" ya da "private" içermez.
- `test_guests`: Misafir hesaplarını kanıtlar. Misafirler varsayılan olarak kapalıdır (403 `method_disabled`); panel `emailPassword`, `guest`, `guestDays`, `google`, `googleClients` içeren `authMethods` görür.
- `test_google_players`: Google ile girişi kanıtlar. Test, `google_id_token(claims, kid, signer, alg)` ile ve `google_key` anahtarlarıyla kendi sahte Google ID token'larını üretir; sunucu Google anahtarlarını bir sahteden alır (`google_key_fetches` alımları sayar).
- `test_guest_cleanup`: Boşta kalmış misafirlerin temizliğini (sweep) kanıtlar. Yardımcılar `new_guest`, `players_left`, `age(player_id, days)` (veritabanında `created_at`, `last_seen_at`, `last_sign_in_at` değerlerini yeniden yazar), `idle(days)` (`GET /api/game/idle-guests`), `cleanup(days)` (`POST ...
- `test_player_list`: `GET /api/game/players` yolunu kanıtlar. Oturum gerektirir (401), yalnızca kendi oyunu (404), kötü id 404, `page=0` ve `page=abc` 400 verir, 254 karakterden uzun arama 400 verir.
- `test_player_actions`: `/api/game/player/` altındaki `delete`, `reset-sessions`, `reset-password` panel eylemlerini kanıtlar.
- `test_player_data`: Player Data'yı (`/api/data/get|set|increment|list|delete`), oyuncu başına anahtar-değer kayıtlarını kanıtlar.
- `test_player_goes_while_it_writes`: Yazarken silinen oyuncular: her cevap düz bir cevaptır ve oyunun baytları sıfıra döner.

[part 4](../../guide/tr/backend-tests/part-4.md#ansekaibackendtestse2eplayerspy--tokenlar-misafirler-google-misafir-temizliği-oyuncu-listesi-ve-eylemleri-player-data)

### `e2e/ready_mail.py`

- `test_ready_mail_check`: Bir geri dönüş ve bir şikâyet yolunu bulup gelmeden bizim bir adresimizden hiçbir şey gitmez, sayfayı da yalnızca admin görür.
- `test_ready_mail_names`: @ işaretinin önündeki ad: oyun başına bir tane, başkasının olmayan ve bir mail gittikten sonra ömür boyu aynı.
- `test_ready_mail_testers`: Solo'da yalnızca deneme gönderir, onu da yalnızca evet demiş kişilere.
- `test_ready_mail_sending`: Kodlar ve kodun gönderdiği mailler: içlerinde ne olduğu, kaça geldikleri ve her birinin bir kez gittiği.
- `test_ready_mail_proof`: Bir geliştiricinin sunucusu üzerinden kanıtlanmış bir posta kutusu bizim adreslerimiz için kanıtlanmış değildir, bunun için bizden gelen bir kod gerekir.
- `test_ready_mail_moves`: Adres planı, anahtarı ve adı izler. Yanındaki kendi hesabı işi, zaten bekleyen bir kod için de devralır; yeni bir hesap kodları kimseden almaz.
- `test_ready_mail_limits`: Bir günün dörtte üçü kodun maillerine, kalanı kodlara aittir. İstek üzerine fazlası ve bütün oyunlar birlikte çok gönderdiğinde ne olduğu.
- `test_ready_mail_trouble`: Amazon hayır der, hiçbir şey demez ya da maili aldıktan sonra cevap verir: hiçbir mail kaybolmaz ve kodun gönderdiği hiçbir mail iki kez gitmez.
- `test_ready_mail_stops`: Geri dönen ya da spam denen çok fazla mail bir geliştiriciyi durdurur, bir yabancı bunu başkasına yapamaz. Tek bir oyun herkesi asla durdurmaz, birçoğu birlikte durdurur.
- `test_ready_mail_nodes`: Başka sunucudaki bir oyunun mailleri main üzerinden gider, admin'in durdurması ve verdiği sayı node'a ulaşır.

[part 2](../../guide/tr/backend-tests/part-2.md#ansekaibackendtestse2eready_mailpy-bizim-adreslerimizden-giden-mailler)

### `e2e/realtime.py`

- `test_realtime`: Tüm Realtime modülünü tek uzun bir senaryoda kanıtlar. `__main__.py` içinden `Step(realtime, realtime.test_realtime)` olarak çağrılır.
- `test_realtime_and_data`: Realtime Database'e yazan istemcilerle, bir oyuncunun verisini ve sonra veritabanını yazan kodun birbirini hiç beklemediğini kanıtlar: her yazma çalışır ve PostgreSQL hiç deadlock saymaz.

[part 5](../../guide/tr/backend-tests/part-5.md#ansekaibackendtestse2erealtimepy--realtime-database-ve-ittiği-değişiklikler)

### `e2e/rooms.py`

- `test_rooms`: Bu bölümdeki en büyük test. `Step(rooms, rooms.test_rooms)` ile çağrılır.
- `test_room_fairness`: Odalarını dolduran ya da odaları bütün zamanını alan bir oyunun başka bir oyunun odalarını durdurmadığını kanıtlar.
- `test_limit_races`: Oda, şablon, plugin, loop ve deploy anahtarı limitlerinin çok istek aynı anda geldiğinde de tuttuğunu kanıtlar.
- `test_join_at_once`: Eşleşmesi kaydedildiği an katılan bir oyuncunun içeri girdiğini kanıtlar.
- `test_lost_messages`: UDP ya da TCP üzerinde kaybolan bir hareketin, girdinin ya da çağrının arkasındaki hiçbir şeyi durdurmadığını, çağrılarla girdilerin sırasını koruyup bir kez çalıştığını ve iş parçacıkları doluyken hiçbir çağrının unutulmadığını kanıtlar.
- `test_fps_example`: FPS örneğini `SDKs/web/examples/fps` içinden yükler (`arena.luau`, `arena.kumi.json`, `profile.luau`, `profile.kumi.json`), arena'yı bir oda şablonu olarak yayımlar (tick 32, en fazla 12 oyuncu, `playersOpen`) ve profile'ı bir eklenti olarak yayımlar, Player Data kurallarını ayarlar (`kills`, ...
- `test_cubes_example`: Godot demo odası Cube Party için aynı fikir (`SDKs/godot/demo/cubes.luau` ve `cubes.kumi.json`): tick 16, en fazla 16, `emptyClose` 60, `playersOpen` olan bir şablon.
- `test_webtransport`: Odaları ve modülleri WebTransport (bir tarayıcıda QUIC/HTTP3) üzerinden `aioquic` Python kitaplığıyla test eder; kurulu değilse atlanır.

[part 5](../../guide/tr/backend-tests/part-5.md#ansekaibackendtestse2eroomspy--odalar-şablonlar-eşleştirme-gecikme-telafisi-durum-biçimleri-webtransport)

### `e2e/sdk_cubes.mjs`

- Node script (test fonksiyonu yok; tüm betik bir kontroldür, bir Python takımı başlatır): iki Web SDK oyuncusu Cube Party oynar. [part 5](../../guide/tr/backend-tests/part-5.md#ansekaibackendtestse2esdk_cubesmjs--iki-web-sdk-oyuncusu-cube-party-oynar)

### `e2e/sdk_files.mjs`

- Node script (test fonksiyonu yok; tüm betik bir kontroldür, bir Python takımı başlatır): depolama yolunda Web SDK dosya aktarımı. [part 5](../../guide/tr/backend-tests/part-5.md#ansekaibackendtestse2esdk_filesmjs--depolama-yolunda-web-sdk-dosya-aktarımı)

### `e2e/sdk_fps.mjs`

- Node script (test fonksiyonu yok; tüm betik bir kontroldür, bir Python takımı başlatır): iki oyuncu FPS örneğini oynar. [part 5](../../guide/tr/backend-tests/part-5.md#ansekaibackendtestse2esdk_fpsmjs--iki-oyuncu-fps-örneğini-oynar)

### `e2e/sdk_room.mjs`

- Node script (test fonksiyonu yok; tüm betik bir kontroldür, bir Python takımı başlatır): bir odanın içinde Web SDK, gördüğünü yazdırır. [part 5](../../guide/tr/backend-tests/part-5.md#ansekaibackendtestse2esdk_roommjs--bir-odanın-içinde-web-sdk-gördüğünü-yazdırır)

### `e2e/sdk_sync.mjs`

- Node script (test fonksiyonu yok; tüm betik bir kontroldür, bir Python takımı başlatır): Web SDK'nın senkronize nesneleri. [part 5](../../guide/tr/backend-tests/part-5.md#ansekaibackendtestse2esdk_syncmjs--web-sdknın-senkronize-nesneleri)

### `e2e/admin_gate.py`

Her testin her şeyi soran kendi sunucusu vardır, ortak olan ikinci adım olmadan çalışır. [part 5](../../guide/tr/backend-tests/part-5.md#ansekaibackendtestse2eadmin_gatepy--admin-tarafının-kapısı)

- `test_admin_unlock`: admin tarafını üçüyle açmak, her birinin eksik ya da yanlış olması, ne kadar açık kaldığı ve neyin bitirdiği.
- `test_admin_confirm`: kritik bir iş ve kodunun çalışmadığı her yol, aynı anda iki kez ve yapıldıktan sonra bir kez daha, bu arada değişen bir ayar, fazla deneme ve fazla posta.
- `test_admin_guesses`: on yanlış parola ya da kod, kimin duyduğu, açık kalan giriş ve giriş kapalıyken unutulan bir parola.
- `test_admin_lost_things`: e-posta yok, posta gelmiyor (`ansekai --admin-code`), telefon yok.
- `test_admin_table`: `critical.cpp` içindeki tablonun her kritik route'u kodunu bekler ve iki dilde de şeyinin adını söyler.
- `test_every_mail`: her tür postanın iki dilde konusu ve metni vardır.

### `e2e/security.py`

- `test_secrets_locked`: Veritabanı ağın sırlarını yalnızca kilitli tutar, main'inkileri de node'larınkileri de.
- `test_second_factor`: Yöneticinin ikinci adımını (TOTP artı kurtarma kodları) ve `users.totp_secret`'ın kilitli (`enc1:`) saklandığını kanıtlar. İç `admin_call(route, body)` `/api/admin/second-factor<route>` adresini `X-Ansekai-Admin: <path>` başlığıyla çağırır.
- `test_account_steps`: Bir kimlik doğrulayıcı sırrı olan normal bir hesap için (`users.totp_secret` üzerinde doğrudan `main_sql` ile ayarlanmış): `/api/auth/forgot` ve `/api/auth/reset` ile parola sıfırlama bir ikinci faktör bileti döndürür ve oturum vermez; TOTP kodu onu tamamlar.
- `test_email_move_ends_sessions`: Hesabın ikinci bir oturumu e-posta taşındıktan sonra çalışmayı bırakmalıdır (401), taşımayı yapan oturum ise devam eder.
- `test_hash_fairness`: Parola özetleme (hashing) pahalıdır, bu yüzden onun için bir havuz vardır. 96 thread, `Flooded` oyununun anahtarıyla `/api/players/login` adresini doldurur.
- `test_local_needs_secret`: `/api/site` içindeki "local" bayrağı yalnızca doğru frontend sırrına sahip bir bağlantı için doğrudur.
- `test_protocol_limits`: Bir adresin 40 el sıkışmasının hepsi bağlanır, bazıları Retry'dan sonra; 300 bağlantının tam 256'sı kalır; çağrısının başı yanlış olan bir yabancı ve eski protokoldeki bir üye üye portunda bir şey alamaz; sessiz soketler kapanır.
- `test_site_limits`: Panel ziyaretçisini `X-Ansekai-Client` ile adlandırır. Tek bir adresten dakikada yaklaşık otuz oturum açma denemesine izin verilir (31. deneme 429'dur; ilk 25 değildir); sonra `Retry-After` 60'ın üstündedir.
- `test_account_limits`: Tek bir adresten bir hesap için on yanlış parola 401'dir, on birincisi `too_many_logins` ile 429'dur ve `Retry-After` 600'ün üzerindedir.
- `test_player_guesses`: Kendi limiti olmayan bir oyun da oyuncularının yanlış parolalarını sayar: tek bir adresten bir oyuncu için on, oyun için elli; doğrular sayılmaz.
- `test_foreign_origin`: `/api/account/name` adresine `Origin: https://sg-1.public.test` ya da `Origin: null` taşıyan bir çerezli istek 403 verir.
- `test_slow_clients`: `PORT`a açılmış sessiz bir soket ve yarım yazılmış bir istek sunucu tarafından kapatılır (50 sn zaman aşımıyla kontrol edilir); normal bir istek yine çalışır.
- `test_slow_body`: `/mcp` üzerinde 20 KB'lık bir baş 431 alır. Sınırına yakın bir baş (15000 dolgu) ve ardından her seferinde 20 bayt gönderilen 600.000 baytlık bir gövde yine de bütün olarak ulaşır ve 431 olmayan bir 4xx cevabı alır (eklentileri kaydetme rotası).
- `test_unread_answers`: Hiçbir cevap okunmadan 3000 boru hattıyla `GET /api/site` isteği gönderilir. Diğer istemciler yine de `/api/hello` için 200 almalıdır ve dolduran bağlantı sunucu tarafından 6 sn içinde kapatılmalıdır (okunmamış cevapları bağlantı başına sınırı geçtiğinde).
- `test_slow_readers`: 400 istemci çok sayfa ister ve hiçbir şey okumaz. `/api/hello` bu sırada hep 200 vermelidir: en çok tutanlar gider.
- `test_slow_downloads`: 3 MB'lık bir dosya; sonuna kadar yavaş okuyan tamamını alır, hiçbir şey almayan istemci bırakılır.
- `test_quiet_sockets`: `ANSEKAI_SOCKET_QUIET=15` ile bir node. Ping'lerine cevap veren WebSocket açık kalır, vermeyen kapatılır.
- `test_code_race`: Tek bir biletin 40 yanlış sıfırlama kodu aynı anda gönderilir (bir `threading.Barrier`).
- `test_reset_spam`: Tek bir adres için altı sıfırlama isteğinin her biri 202'dir; sahip yine de girişte bir `sign_in_code` alır (202) ve oturum açabilir.
- `test_known_device`: Bir oturum açma, `HttpOnly` ile bir `ansekai_device` çerezi koyar. Beş adresten elli yanlış parola sonrası yeni bir adresin üç denemesi olur, sahibi kendi adresinden yine girer ve çerezli tarayıcının denemelerinin hepsi durur.

[part 5](../../guide/tr/backend-tests/part-5.md#ansekaibackendtestse2esecuritypy--ikinci-faktör-hız-sınırları-ve-yavaş-istemci-savunmaları)

### `e2e/server_code.py`

- `test_plugins`: En büyük test. `PLAN` tarafından billing testlerinden sonra `Step(server_code, server_code.test_plugins)` olarak çağrılır.
- `test_loops`: Loop'ları kanıtlar: `ansekai.start`, `ansekai.tick(ctx, seconds)` ve `ansekai.stop` içeren, sahibi tarafından başlatılan ve sunucu tarafından bir tick hızında (saniyede 1 ile 60, plana göre sınırlı) çalıştırılan Luau betikleri.
- `test_physics`: Luau içindeki fizik API'sini kanıtlar: `ansekai.physics.world` (Jolt, 3D) ve `ansekai.physics2d.world` (Box2D, 2D).
- `test_hostile_arguments`: Ücretsiz bir planda bile bir oyunun, host fonksiyonlarına kötü argümanlar vererek sunucuyu çökertemeyeceğini kanıtlar.
- `check_waits`: `test_hostile_arguments` çağırır. Başkasının tuttuğu bir satırı bekleyen çalıştırma bir saniye sonra biter, log nedenini söyler ve sonraki çalıştırma sorunsuzdur.
- `test_lost_transaction`: Bir çalışmanın ortasında kopan bir veritabanı bağlantısının, kodu ne yakalarsa yakalasın çalışmadan hiçbir şey bırakmadığını ve sunucunun devam ettiğini kanıtlar.
- `test_code_rests`: Sunucunun iki kez birlikte bittiği bir oyunun kodunun dinlendiğini, loop'unun beklediğini, nedenini söylediğini ve kendiliğinden geri geldiğini, üç ölümlü bir hesabın bütün oyunlarıyla dinlendiğini ve bir dinlenmeyi yalnızca yöneticinin görüp kaldırabildiğini kanıtlar.
- `test_plugin_settings`: Plugin başına modül ayarlarını kanıtlar: bir plugin normalde `plugins` modülünün ayarlarını izler, ama `plugin:<pluginId>` modül anahtarı altında kendi ayarlarını alabilir.
- `test_deploy_keys`: Deploy key'leri kanıtlar: bir oyun sahibinin CLI ya da CI gibi araçlar için yaptığı, tek bir oyuna bağlı, `read`, `write`, `publish`, `delete` kapsamlarına (scope) sahip gizli anahtarlar (ön ek `ansekai_dk_`).
- `test_cli`: `SDKs/cli/bin/ansekai.mjs` komut satırı aracını (`node` ile çalıştırılır) bu sunucuya karşı kanıtlar.

[part 6](../../guide/tr/backend-tests/part-6.md#ansekaibackendtestse2eserver_codepy--plugin-loop-fizik-düşmanca-kod-plugin-ayarları-deploy-key-ve-cli-testleri)

### `e2e/storage.py`

- `test_storage`: Files modülünü HTTP ve panel üzerinden kanıtlar. `PLAN` tarafından `test_exclusive_connections`'tan sonra çağrılır.
- `test_file_tunnels`: Dosya baytlarının kendi WebSocket'inde (`/api/socket/file`) ve bir WebTransport stream'inde HTTP ile aynı kontrollerle taşınabildiğini kanıtlar. Hiçbir diskte olmayan boyutlar her yolda reddedilir ve tek oturum, aynı anda açabileceği akıştan fazla dosya taşır.
- `test_file_check`: Deponun veritabanıyla karşılaştırılmasını kanıtlar: hiçbir satırın adlandırmadığı baytlar gider, bir satırın ihtiyaç duyduğu baytlar çöpte ne yazarsa yazsın kalır.
- `test_cache`: Cache modülünü kanıtlar: oyuncu başına (ve `shared` ile oyun başına) bir anahtar/değer deposu, bir bellek katmanı ve bir disk katmanıyla.

[part 6](../../guide/tr/backend-tests/part-6.md#ansekaibackendtestse2estoragepy--dosyalar-storage-modülü-ve-cache-testleri)

### `e2e/soak.py`

- `test_soak`: Test (yalnızca adıyla). Ortamı okur, `Soak`'ı kurar, `server_process["pid"]` (`harness` içinden; çalışan sunucunun pid'i) kullanarak `rate` hızında `seconds` kadar çalışır, toplamları, sayıya göre sıralı hataları ve eylem başına durum sayılarını yazdırır.

[part 6](../../guide/tr/backend-tests/part-6.md#ansekaibackendtestse2esoakpy--sızıntı-izlemeli-saatlerce-süren-sabit-karışık-trafik)

### `e2e/stress.py`

- `test_http_stress`: Yalnızca adıyla çalışan test. Bir sahip ve bir oyun kurar, `email_password`'ü açar, 64 oyuncu kaydeder (`stress0..63@example.com`) ve token'larını tutar.

[part 6](../../guide/tr/backend-tests/part-6.md#ansekaibackendtestse2estresspy--kalıcı-bağlantılarda-64-istemci-hiçbir-istek-asılı-kalmamalı)

### `e2e/sync.py`

- `test_sync`: Ana sync yolunu Alice, Bob ve Carol oyuncularıyla kanıtlar: Başta yalnızca oyuncu yetkisi (player authority) kabul edilir (`"server"` için `invalid_authority`); şekil ve hız istemciden değil şablondan gelir.
- `test_world_objects`: Sunucu sahipli nesneleri kanıtlar: Bir mesh nesnesi yüklemede reddedilir ("can't move"); aynı anahtarlı iki nesne reddedilir ("key a is the key of another object").
- `test_interest`: İlgi yarıçapını (`interestRadius`) kanıtlar: yalnızca bir oyuncunun yakınındakini gönderen bir şablon.
- `test_sync_cheats`: Değiştirilmiş bir istemcinin yapamadıkları: çok sayıda küçük hareketle hızlanmak, kahramanını yeniden yaparak yolculuk etmek, odayı olaylarla doldurmak, dolu bir yeri almak, atıldıktan sonra topu tutmak.
- `test_sync_places`: Bir oyuncunun nerede nesne yapabileceği: tek adım içindeki sıçramalar duvarda durur, koşan biri istediği gibi atar, prefab'sız bir şablon yalnızca hızı denetler.
- `test_sync_beside`: Bir topun hemen yanında oyuna giren oyuncu önce topun orada olduğunu anahtarıyla, sonra onu tuttuğunu duyar.
- `test_sync_calls`: Oda kodunun senkronize nesneleri okuyabildiğini kanıtlar: `ansekai.room.sync.objects(player)`, `.objects()` (hepsi), `.position(player)` (kimse için ya da hiçbir şeyi olmayan oyuncu için nil döndürür), `first.prefab`, `first.owner`, `first.rotation.y` (radyan olarak okunur; çeyrek tur pi/2 verir).
- `test_web_sync`: Web SDK'sını Node içinde `e2e/sdk_sync.mjs` üzerinden çalıştırır. `node` ya da derlenmiş `SDKs/web/dist/index.js` yoksa atlanır (bir satır yazdırır).

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestse2esyncpy--senkronize-nesnelerin-testleri-hareketler-hile-sunucu-sahipli-nesneler-ilgi-alanı-sdk)

### `e2e/usage.py`

- `test_usage`: Oyunların kullandığı şeylerin muhasebesini kanıtlar: Bir oyunun kullanımı sahibini gerektirir (yabancı için 404, hesapsız için 401).
- `test_costs`: Costs sayfasını kanıtlar: günler ve hizmetler ayı ve faturayı tutar, o ayın planının çalıştırmaları, silinen oyunlar, ayrı duran bir loop ve bir oda.
- `test_costs_nodes`: Başka sunucudaki oyunlar aynı sayfada durur, cevap vermeyen sunucunun adı yazılır. Admin ister ve bir node başlatır.

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestse2eusagepy--kullanım-sayıları-ve-depolama-duvarı)

### `e2e/shares.py`

ScyllaDB'si olmayan bir ağın sunucularında hesapların ne kullandığı. Koşuda ScyllaDB varsa `without_scylla` bunların her biri için main'i onsuz başlatır. `Teller`, testin kendi anahtarıyla oynadığı bir üyedir.

- `test_use_over_main`: Üç sunucu. Hepsi için tek fatura ve planın tek yeri, ötekilerde kullanılan için her sunucuda tutan limitler, odaların bölgeleri, main'in ve bir node'un yeniden başlaması, main'in uzakta olması, ayrılan bir sunucu.
- `test_use_that_waited`: Hiçbir şey söylemeyen bir sunucu ödemeler kapalıyken de fark edilir. Onlar kapalıyken ya da sandbox'ta gelip bekleyen, geçirilince ücretsizdir; şimdiki kullanım ücretlendirilir.
- `test_first_day`: Eski sürümdeki bir üye bir şey söylemez, uyarı onu ve neyin eksik olduğunu söyler. Güncellenince o zamana kadar kullandığı ücretsizdir, sonra gelenin fiyatı vardır.
- `test_made_up_use`: Yanlış ellerdeki bir üye: orada oyunu olmayan hesaplar, başkalarının satırları, gelecekten ve eski satırlar, fazlası, bir sel, olmayan bölgeler. Adminin bekleyenler hakkında verdiği karar. Her şeyi ne zamana kadar söylediği ne geri ne ileri gider, geri aldığı yer açmaz ve onun adıyla gelen biri sıfırdan başlar.
- `test_main_out_of_a_copy`: Main'in kopyası yapıldıktan sonra çıkarılmış bir sunucu, o kopyada yine üyedir. İlk açılıştan önce çıkarılmış diye yazılınca dışarıda kalır.
- `test_back_to_before`: Main'in kullanımını, onu yalnızca adsız bilen bir sürüme teslim eden `release.sh` SQL'i ve yeniden ileri gidiş.
- `test_new_name`: Main başka bir ad alır ve geri döner, önceki sürümün bıraktığı satırlardan. Hiçbir şey iki kez sayılmaz.

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestse2esharespy--scylladb-olmadan-birçok-sunucudaki-kullanım)

### `e2e/website.py`

- `test_setup`: İlk çalıştırma kurulumunu kanıtlar: Yeni bir sunucu `/api/site` isteğine yerelde `setup: false, local: true` cevaplar; uzaktan bir ziyaretçi yalnızca `{"setup": false, "local": false, "public": false}` öğrenir; oyun API'si bile yabancılar için 404'tür; ön yüz sırrı olmayan yerel bir bağlantı ...
- `test_site`: En büyük website testi. Kanıtlar: Ayarlar: site kapanır (`public: False`) ve sonra açılır.
- `test_docs`: Doküman sistemini kanıtlar: İlk herkese açık doküman seti (introduction, getting-started, ai-assistants, how-it-works, artı rooms, player-data, errors); sunucu işletenler için sayfalar (admin-side, writing-docs, installing, configuration, cluster) yalnızca yöneticinin listeleyebildiği taslaklardır.
- `test_status`: Durum sayfasını ve olayları (incident) kanıtlar: `/api/site/status` 90 günü ve `operational` değerini gösterir.
- `test_pre_registration`: Kayıtlar için bekleme listesini kanıtlar: Varsayılan olarak kapalı; ayar boolean olmalıdır; belirtilmeyen ayar kalır.
- `test_numbers`: Açılış sayfasındaki sayılar şeridini (`/api/site/numbers`) kanıtlar: main her dakika sayar (testlerde bir saniye); `games` hazır ve silinmemiş oyunların sayısına eşittir, `matches` bir tamsayıdır, `uptime` (0,1] aralığındadır; bağlı bir istemci `online` değerini artırır ve ayrılmak düşürür; `rooms` ...
- `test_hero`: Landing başlığının arkasındaki sahneleri kanıtlar: yalnız admin yükler ve kaydeder, yalnız gerçek videolar ve resimler girer, her alan kontrol edilir, ziyaretçi yalnız gösterileni alır, `Range` ile bir dosyanın parçaları ve hiçbir sahnenin taşımadığı dosyaların gitmesi.

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestse2ewebsitepy--site-kurulum-yönetici-tarafı-dokümanlar-durum-ön-kayıt-sayılar)

### `e2e/worlds.py`

- `test_worlds`: World depolamasını ve yüklemeyi kanıtlar: Başta boş liste; sınır `worlds` 20'dir; yalnızca sahibi onları görür.
- `test_room_worlds`: Şablonları ve world'leri birlikte kanıtlar: Oda kodu `ansekai.room.world` değerini okuyan (world olmadan nil; world ile, aşağı raycast zemin 0'ı, duvara bir kapsül atışı (capsule cast) x 4.5'i, serbest bir yol nil verir) ve odayı sonuçla kapatan bir şablon.

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestse2eworldspy--world-dosyaları-yüklemeler-sürümler-ve-worldlü-odalar)

### `fuzz/http_request_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Girdiyi tam boyutunda bir `std::string` içine kopyalar (böylece sonun ötesine okuma yakalanır).

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestsfuzzhttp_request_fuzzcpp--http-istek-ayrıştırıcısını-fuzz-eder)

### `fuzz/luau_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: 4096 baytı aşan girdileri yok sayar. Baytları Luau kodu olarak ele alır ve `fuzz::run_loop` üzerinden iki-bir-arada çalıştırır: bir kez üst düzeyde ve bir kez `ansekai.tick(function(ctx, seconds) ... end)` içinde, 1/60 sn'lik 3 tick için.

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestsfuzzluau_fuzzcpp--luau-kum-havuzunu-herhangi-bir-kodla-fuzz-eder)

### `fuzz/physics_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Her biri `try(function() ... end)` içine sarılmış (bir `pcall`, yani hata yalnızca API'nin cevabıdır ve sonraki çağrı devam eder) en fazla 64 çağrı üretir.

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestsfuzzphysics_fuzzcpp--oyun-kodunun-fizik-apisini-fuzz-eder)

### `fuzz/picture_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Bir PNG, onun parçaları ya da satırları olarak herhangi baytlar, ilk bayta göre seçilir. Alınan bir resmin tam olarak kenarlarının söylediği kadar noktası vardır, yazıldıktan sonra aynı şekilde geri okunur, kesilebilir ve bir QR koda çizilebilir.

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestsfuzzpicture_fuzzcpp--maillerin-resimlerini-fuzz-eder)

### `fuzz/websocket_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Girdiyi kopyalar; `Done` olmayan bir `FrameStatus` gelene kadar `ansekai::http::read_frame` çağıran bir döngü çalıştırır.

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestsfuzzwebsocket_fuzzcpp--websocket-çerçeve-okuyucusunu-fuzz-eder)

### `fuzz/wire_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: Aynı baytlar üzerinde `wire::Reader::skip` ve `wire::Reader::json` çalıştırır. Sözler: okuma çalışıyorsa atlama da çalışır; ikisi de aynı ofsette biter ve atlanan görünüm ilk baytlara eşittir.

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestsfuzzwire_fuzzcpp--oda-ikili-biçimi-okuyucusunu-ve-yazıcısını-fuzz-eder)

### `fuzz/world_fuzz.cpp`

- `LLVMFuzzerTestOneInput`: İlk bayta göre sabit verili bir JSON, kendi verisiyle bir JSON ya da bütün bir dosya üzerinde `ansekai::worlds::parse` çağırır. Bir ret boş olmayan bir mesaj taşımalı, kabul edilen world toplamların ve belleğin içinde kalmalıdır.

[part 7](../../guide/tr/backend-tests/part-7.md#ansekaibackendtestsfuzzworld_fuzzcpp--world-dosyası-okuyucusunu-fuzz-eder)

### `cache_test.cpp`

- `shrinks_one_game`: Küçülen bir limitin o oyunun en uzun süredir kullanılmayan key'lerini aldığını, başka bir oyundan hiçbirini almadığını ve `make_room`'un hesabın en eski key'lerini boşalttığını kanıtlar.
- `drops_games_and_players`: `drop_player`'ın bir oyuncunun, `drop_game`'in bir oyunun key'lerini bellekte ve diskte aldığını, başka hiçbir şeye dokunmadığını kanıtlar.
- `keeps_the_part_of_an_account`: Bellek doluyken bir hesabın planının payını koruduğunu ve diğerlerinin en eski key'lerinin gittiğini kanıtlar.
- `keys_on_disk_take_memory`: Diskteki bir key, değeri dışındaki her şeyle bellekte sayılır.
- `a_player_has_its_own_limit`: Bir oyuncunun 1000 key'i olur, yenisi kendi en eskisinin yerini alır, başkasınınkinin değil.
- `shrinks_an_account`: Küçülen bir disk en yeni key'leri bırakır, 0 ile `shrink_account` hiçbirini.
- `shares_what_there_is`: Planlar var olandan fazla bellek verdiğinde her pay, kim önce gelirse gelsin, o kadar küçülür.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestscache_testcpp--önbellek-küçülünce-ne-gider)

### `code_test.cpp`

- `the_library_keeps_the_time`: Luau kütüphanesinin fonksiyonları kodun süresiyle biter.
- `the_library_finds_the_same`: Yine aynısını bulur, böler ve sıralarlar.
- `bodies_come_and_go`: On binlerce gövde bir dünyaya adım olmadan katılır ve ayrılır, sınırı `maxBodies`'tir ve bir arama her gövdeyi bulur.
- `trees_stay_shallow`: Cisimler ve bölüm parçaları nasıl durursa dursun Jolt'un ağaçları dizilerinin içinde kalır.
- `fast_bodies_end_in_time_and_hit`: 2B mermiler kodun süresiyle biter. Çiftler bittiğinde de bir mermi duvarda, bir yığın zemininde durur.
- `pairs_fit_into_the_memory`: Duvarların üstündeki cisimlerle dolu dört 2B dünya makinenin belleğine yakın kalır.
- `a_step_ends_in_time`: Kodun bir dünyasının adımı kodun süresiyle, bir odanınki `kMaxStepTime` sonra biter ve `late()` bunu söyler. Çiftlerini almış bir 2B dünya daha fazlasını aramaz.
- `a_full_machine_goes_too`: Belleğini dolduran kod hatasını söyler ve geride hiçbir şey bırakmaz. Bir hata asla boş değildir ve her zaman UTF-8'dir.
- `a_value_keeps_the_time`: Kodun bir değerini JSON'a çevirmek kodun süresiyle biter.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestscode_testcpp--zamanında-biten-kod-gövdeler-ve-adımlar)

### `office_test.cpp`

`office/rules` kuralları ve hangi ödemenin hangi ücret olduğu (`billing/catch_up`): neyin kağıt olmadığı, aynı diske sahip iki makine, bir ağın iki yarısının asla aynı anda ücret alamaması, iki sunucunun sahiplendiği oyunlar, bir satırın sözlerindeki ay.

### `crashes_test.cpp`

- `a_game_it_died_with_twice_rests`: Bir oyunun kodu bir gün içindeki iki ölümden sonra, başka bir derlemeye kadar dinlenir. Bir ölüm bir kez söylenir, başka bir oyun çalışır.
- `a_rest_ends_and_gets_longer`: Bir dinlenme bir gün, sonra iki, sonra en çok dört gün sürer; ileride olan bir saat kimseyi yıllarca dinlendirmez.
- `an_account_rests_with_all_of_its_games`: Bir hesabın oyunlarının üç ölümü bütün oyunlarını dinlendirir.
- `a_signal_from_outside_ends_it_too`: Birinin gönderdiği bir sinyal sunucuyu bitirir ve kimseye yazılmaz.
- `a_death_without_code_blames_nobody`: Kod çalışmıyorken gelen bir ölüm kimseyi suçlamaz.
- `a_full_stack_is_written_too`: Yığın doluyken de kod yazılır.
- `an_admin_lifts_a_rest`: Bir oyun ya da hesap yeniden çalışır, şimdi ve sonraki açılıştan sonra; diğerleri dinlenmeye devam eder.
- `code_that_rests_says_why`: `LoopMachine` ve `inspect` böyle bir kodu düz bir metinle reddeder, başka bir oyunun aynı kodu çalışır.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestscrashes_testcpp--sunucunun-birlikte-öldüğü-kod)

### `game_mail_test.cpp`

- `addresses_are_strict`: Her adres için tek biçim, içindeki hiçbir şey bir başlığı bitirmez ya da ikinci bir adres başlatmaz.
- `hosts_are_names`: Bir mail sunucusu bir addır, asla bir adresin sayısı değil.
- `texts_are_clean`: Gizli harfler gider, bayraklar ve birleştiriciler kalır, bayt değil harf sayılır, içinde adres olan bir ad ad değildir.
- `headers_stay_one`: İçeri ne girerse girsin tek başlık çıkar.
- `only_public_addresses`: IPv4'ün özel aralıklarının iki ucu ve komşuları.
- `the_test_server_is_one_name`: `ANSEKAI_MAIL_TEST` tek bir adı bu makinenin tek bir adresine götürür, diğer her ayar fırlatır.
- `templates_take_only_what_they_know`: Yanlış her alan kendi kelimesini verir ve kaydedilen bir şablon aynı şekilde geri okunur.
- `templates_speak_languages`: Eksik bir metin orada ilk dilde durur; istenen dil için bir mailin hangi dili aldığı.
- `parts_look_as_they_are_told`: Her görünüm HTML'e girer, Arapça sağdan başlar ve sınırının dışındaki her görünüm kendi kelimesini verir.
- `codes_keep_their_words`: Bir tasarımda kodlu bir mailin her sözü bir kez ve okunur durur, başka metin yoktur.
- `nothing_typed_is_html`: Değerlerdeki etiketler ve tırnaklar metin kalır, bir değer adlar için yeniden okunmaz.
- `links_stay_with_the_developer`: Bir düğmenin nereye gidebileceği ve bir oyuncunun adının tıklanacak bir şey olmadığı.
- `mails_have_an_end`: Bir mailin ve değerlerinin boyutu ve bir linkin neyi reddettiği.
- `pictures_are_only_pictures`: Herhangi bir baytı değişmiş ya da kesilmiş bir PNG resim değildir, sonundan sonraki hiçbir şey kalmaz.
- `only_known_headers_go_out`: Bir mail dışarıdan üç başlık alır, her biri tek satırdır, başka her başlığı reddeder.
- `names_are_nobody_else`: Hiçbir adres ve gönderen adı bize, bir göreve ya da bir markaya benzemez, o yerine 0 yazılsa da.
- `a_day_has_its_number`: Bir geliştiricinin bir günde ne kadar gönderebileceği: planın sayısı, admin'in onayladığı bir sayı, durdurulunca hiç.
- `amazon_knows_the_signature`: Amazon'a giden bir çağrının imzası AWS'in kendi örneğindekiyle, bizimki gibi bir çağrıda da başka bir programın yaptığıyla aynıdır.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestsgame_mail_testcpp-bir-maile-ne-girebilir-ve-nereye-gidebilir)

### `docs_search_test.cpp`

- `pages_in_parts`: Bir sayfanın nerede bölündüğü, hangi satırların başlık olmadığı ve doküman sitesinin anchor'ları.
- `one_heading`: Bir başlık altındakileri getirir, kelimeleriyle de anchor'ıyla da.
- `questions`: Kelimeler, bütün cümleler, bir kelimenin başı ve kod adları doğru bölüme götürür, bir şey söylemeyen kelimeler hiçbirine.
- `many_parts`: Bir sayfanın bir cevapta en çok üç yeri vardır ve cevabın bir boyutu vardır.
- `pieces`: Parça kelimenin çevresindedir, en çok 600 bayttır ve iki ucunda da bütün harfler vardır.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestsdocs_search_testcpp-dokümanlarda-arama)

### `mail_pictures_test.cpp`

- `pictures_come_back`: `write_png`'nin yazdığı şey aynı şekilde geri okunur.
- `broken_pictures_are_none`: Toplamları doğru, içeriği yanlış dosyalar; `read_png` hiçbirini almaz.
- `pictures_get_a_shape`: Bir resmin ortası ve şeklini koruyarak bir kutuya sığan bir resim.
- `codes_are_right`: Kare kare, başka bir kütüphanenin yaptığı gibi bir QR kod ve her uzunlukta metinler.
- `codes_can_be_seen`: Her şekil, logolu ve logosuz, bir kameranın baktığı yerde koyudur.
- `mails_carry_them`: Bir mailin resimleri adlarıyla; başka yere götüren değerler `bad_param` olur.
- `only_what_a_camera_can_read`: Bir QR kodun, bir yazı tipinin, bir yüksekliğin ve bir adresin her yanlış alanı kelimesini verir.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestsmail_pictures_testcpp-maillerin-qr-kodları-ve-resimleri)

### `http_test.cpp`

- `parses_a_whole_request`: Eksiksiz bir GET isteğinin `ParseStatus::Done` olarak ayrıştığını ve `consumed` değerinin tüm uzunluğa eşit olduğunu kanıtlar.
- `reads_the_body`: `Content-Length: 5` olan ve ardından `helloGET` gelen bir POST. Gövdenin tam olarak `hello` olduğunu ve `consumed` değerinin toplamdan 3 fazla baytın (`GET`) çıkarılmış hali olduğunu kanıtlar.
- `waits_for_more_bytes`: Kesik bir istek satırının (`GET / HT`) ve `Content-Length` değerinden kısa bir gövdenin hata değil `Incomplete` verdiğini kanıtlar.
- `refuses_bad_requests`: Şunların `Invalid` olduğunu kanıtlar: HTTP sürümü yok (`NOT HTTP`), `/` ile başlamayan yol, iki noktası olmayan başlık satırı, sayı olmayan `Content-Length`.
- `refuses_big_requests`: Boyut sınırlarını kanıtlar. `ansekai::http::kMaxRequestSize` (16 KiB) değerinden uzun ve başlık sonu olmayan veri `TooLarge` verir.
- `reads_connection_close`: `Connection: Close` (büyük C, herhangi bir harf biçimi) değerinin `keep_alive()` sonucunu false yaptığını kanıtlar.
- `router_finds_handlers_and_errors`: `/ok` (gövde olarak `fine` döndürür) ve `/bad` (`std::runtime_error` fırlatır) ile bir `Router` kurar.
- `writes_the_head`: Gövdesi `abc` olan varsayılan bir yanıt için `response_head(response, true)` çıktısının `HTTP/1.1 200 OK` ile başladığını, `Content-Length: 3` ve `Connection: keep-alive` içerdiğini ve boş satırla (`\r\n\r\n`) bittiğini kanıtlar.
- `refuses_a_huge_body`: `kMaxBodySize` üstündeki bir `Content-Length`'in, işaretli bir sayı ondan ne yapacak olursa olsun `TooLarge` ve 0 boyut verdiğini kanıtlar.
- `reads_json_of_a_depth`: `core::parse_json`'un 64 seviyeyi alıp 65'i attığını, bir metnin içindeki parantezleri saymadığını ve `core::stored_json`'un okunamayan için null verdiğini kanıtlar.
- `answers_a_head_without_a_body`: Var olan ve olmayan bir yol için, bir `HEAD`'in cevabında gövde olmadığını kanıtlar.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestshttp_testcpp--http-parser-router-ve-response-head)

### `limits_test.cpp`

- `networks_match`: `network_contains` için IPv4'ü (`/8`, `/25`, önek olmayan tam adres, her şeyi eşleyen `/0`), IPv6'yı (`/32`), IPv4'e eşlenmiş IPv6'yı (`::ffff:1.2.3.9` bir IPv4 ağıyla eşleşir) ve olumsuzları kanıtlar: bir IPv6 adresi hiçbir zaman IPv4 ağıyla eşleşmez, anlamsız metin (`not an ip`) false verir ve ...
- `bad_policies_are_refused`: Yerel lambda `rule(scope, window, max, block)` tek kurallı bir JSON politikası kurar.
- `block_time_is_kept`: Politika: aynı IP kapsamı, pencere 10 sn, en çok 3, engel 60 sn. 100. saniyedeki üç istek geçer (`status == 0`).
- `scopes_count_differently`: `Scope::SameIp` adres başına saydığını (iki IP'nin her biri kendi sayacını alır) ve `Scope::AnyIp` tüm adresleri birlikte saydığını (tek hak ilk IP tarafından kullanılınca ikinci IP reddedilir) kanıtlar.
- `games_do_not_share_counts`: `check` fonksiyonunun ilk argümanı bir oyun anahtarıdır. Aynı IP ve aynı politikaya sahip iki oyunun ayrı sayaçları olduğunu kanıtlar.
- `the_window_slides`: Politika: 10 sn pencere, en çok 4. 109.0'daki dört istek geçer.
- `lists_win_over_rules`: `10.0.0.0/8` izin listesiyle, içerideki adres geçer, dışarıdaki `ip_blocked` koduyla 403 alır.
- `a_flood_keeps_blocks`: Büyük bellek güvenliği testi. Limiter IP tabloları tutar; milyonlarca yeni adres belleği doldurur, bu yüzden eski girişleri en uzun süredir görülmeyenden başlayarak atar.
- `guesses_count_the_wrong_ones`: `Guesses` yalnızca yanlış denemeleri sayar: bir adresten on, hesap elli yanlış aldıktan sonra her adresten üç; sahibinin geri verdikleri yabancıların denemelerini boşaltmaz.
- `lines_are_wide`: `line_of` bir /48'in adreslerini birleştirir.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestslimits_testcpp--rate-limiter-ve-ip-kuralları)

### `link_test.cpp`

- `messages_wait_for_their_turn`: Bir modülün sırasından önce gelen mesajları bekler, en çok 64 KB, sırayla çıkar ve istemcileri 10 saniye hiçbir şey demezse gider.
- `a_lost_move_holds_up_nothing`: Bir odada bir çağrı eksik mesajı 350 ms bekler, girdiler ve pong'lar beklemez, geç gelen bir kez çalışır.
- `gaps_stay_small`: Bir istemci ne gönderirse göndersin boşluklar, atlanan id'ler ve bekleyenler az kalır.
- `one_lost_input`: Bin girdiden yalnızca kaybolan eksiktir.
- `a_bad_network`: Kaybeden, geciktiren ve tekrarlayan bir ağdaki yüzlerce mesajın her biri tam bir kez çalışır.
- `answers_are_kept`: Son 64 cevap ve 128 KB kalır, en yenisi, id'si en küçük olsa da, her zaman kalır; giden bir oturum hiçbir şey tutmaz.
- `the_table_is_shared`: Bir adresin (bir IPv6 /64'ü tek adrestir) 512, bir oyunun 20000 oturumu olur; `remove_game` ikisini de geri verir.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestslink_testcpp--tcp-ve-udp-oturumları-ve-sınırları)

### `realtime_test.cpp`

- `test_paths`: `valid_path` fonksiyonunu kanıtlar: `config/version` ve `a.b:c-d_e/1` kabul edilir (harfler, rakamlar, `. : - _ /`).
- `test_rules`: `defaultAccess` ve bir `paths` haritası olan JSON kurallarını ayrıştırır. `access_of(path)` fonksiyonunu kanıtlar: listede olmayan yol varsayılanı alır (`Players`); bir kural kendi yoluna ve altındaki her şeye uygulanır (`a`, `a/z` için geçerlidir; `a/b`, `a/b/c` için geçerlidir; en uzun eşleşme ...
- `test_frames`: WebSocket kodunu kanıtlar: `socket_accept_key`, RFC 6455'teki örnek için doğru cevabı verir (`dGhlIHNhbXBsZSBub25jZQ==` girdisi `s3pPLMBiTxaQ9kYGzzhZRbK+xOo=` verir).
- `test_hub`: Tek thread'li Hub testi. `hub.channel(game, callback)` bir kanal döndürür; callback metni ve bir bool alır.
- `test_hub_threads`: Dört thread, her biri 2000 tur yapar: bir kanal oluştur, `a`'ya abone ol, `a/b`'ye publish et.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestsrealtime_testcpp--gerçek-zamanlı-yollar-erişim-kuralları-websocket-çerçeveleri-hub)

### `rooms_test.cpp`

- `values_round_trip`: İkili biçimi kanıtlar: Metin (`Ömer`), tamsayılar, bir ondalık sayı, negatif ve büyük sayı içeren bir dizi, bir bool ve null içeren bir JSON nesnesi `Writer` ve `to_json` üzerinden birebir gidip gelir ve baytlar `value.dump()` çıktısından kısadır.
- `reliable_players_get_only_changes`: Güvenilir bir izleyicisi (TCP benzeri) olan oda. `replica.set(key, bytes)` değişiklikleri hazırlar (stage); `flush()` onları işler (commit); `delta(viewer, time, binary)` o izleyici için paketi yapar.
- `unreliable_players_resend_until_acked`: `reliable = false` olan izleyici (UDP benzeri, paketler kaybolabilir). İlk paket "kaybolur".
- `removals_have_a_size`: Silinen anahtarlardan hatırlananlar küçük kalır, çok şey kaçıran bir oyuncu durumun tamamını alır.
- `a_removal_reaches_a_player_before_its_ack`: Bir silme, oyuncunun henüz ack'lemediği bir anahtar için de söylenir.
- `history_looks_back`: `History(4)` 4 kare tutar (argüman kare sayısıdır; test, 0.25 sn aralıkla 0 ile 2.25 arasındaki karelerden sonra tutulan en eskinin 1.25 olduğunu gösterir).

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestsrooms_testcpp--wire-formatı-oda-durumu-replicası-vuruş-kontrolü-geçmişi)

### `members_test.cpp`

- `writes_end_in_time`, `slow_readers_end_too`, `writes_break_and_arrive`, `reads_end_in_time`, `connects`: `network/sockets.hpp` fonksiyonları süreleri bitince biter, karşı taraf arada bir bayt alıp verse bile; ayrılan bir tarafı fark eder ve bir sorun yoksa her şeyi taşır.
- `answers_have_a_limit`: `http::collect` sınırının ötesinde bayt almaz.
- `headers_stay_one_line`: Bir gövdenin türündeki ya da bir başlıktaki satır sonu yeni bir başlık başlatmaz.
- `members_rest`: Cevapsız üç çağrı bir üyeyi dinlendirir, diğerleri devam eder.
- `older_builds`: İki sürümün sayılarına göre `protocol::is_older`, sürüm olmayan hiçbir zaman eski değildir.
- `certificates`: Yanlış türde bir alan sertifika olmaz ve yeni bir sertifika öncekinden sonradır.
- `addresses_stay`: Bir üyenin adresleri ad sunucusu cevap vermezken ve bir değişiklikten sonra on dakika açık kalır.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestsmembers_testcpp--üyeler-arasında-zamanında-biten-çağrılar)

### `shares_test.cpp`

- `a_second_of_threads`: Bir `Allowance`'taki saniyesini alan, geri ödenene kadar bekler, en çok üç saniye; diğerleri beklemez, uzun süre sıra almamış bir adım da yine sıra alır.
- `code_by_its_bytes`: `CodeCache` en uzun bekleyen kodu bırakır; çalışan kod onu çalıştıranda kalır.
- `compiled_once`: `plugins::compiled` kaynağı bir kez ister; derlenmeyen kod `nullptr`'dır.
- `names_of_a_plugin`: 256 rpc olur, bir fazlası yayımlanamaz; daha önce fazlasıyla yayımlanmış sürüm yine çalışır.
- `ids`: `db::id` bir kimliği küçük harflerle yazar, kimlik olmayan bir metni hiçbir satırda olmayan kimliğe çevirir.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendtestsshares_testcpp--bir-oyunun-sunucudan-aldığı)

### `thread_pool_test.cpp`

- `lanes_take_turns`: 1 thread'li ve 16'lık kuyruklu pool. Tek thread, başladığını bildirdikten sonra bir kapıda (`shared_future`) bekleyen ilk `flood` işiyle meşgul tutulur.
- `lane_limit`: Pool `(1, 8, 2)`: 1 thread, kuyruk 8, şerit başına en çok 2 bekleyen iş. Thread tutulurken `flood` 2 iş kuyruğa alabilir ve üçüncü `submit` false döndürür; `quiet` hâlâ sığar, şeritsiz işler de kuyruk dolana kadar.
- `group_limits`: 4 thread'li pool, bir grup 2 iş çalıştırıp 8 iş bekletebilir. Bir grubun on şeridi ikisini de doldurur, başka bir grup yine hemen çalışır.
- `lane_threads`: 4 thread'li pool, bir şerit 2 iş çalıştırabilir. Altı işlik bir selin yanında aynı grubun başka bir şeridi yine çalışır.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendteststhread_pool_testcpp--şeritli-adil-thread-pool)

### `tokens_test.cpp`

- `every_type_expires_on_time`: Her token türü için: 1999 zamanında geçerli, tam 2000'de ve 9999'da `Expired`. Yani bitiş anının kendisi zaten süresi dolmuş sayılır.
- `zero_never_ends`: Bitişi 0 olan claim'ler: her tür için 4.000.000.000 zamanında bile geçerlidir. Farklı bir oyun id'si için kontrol `Invalid` verir.
- `other_games_and_changed_tokens_fail`: Her tür için: yanlış oyun id'si `Invalid` verir; başka bir `make_token_keys()` çağrısından gelen anahtarlar `Invalid` verir; her 7. konumdaki tek bir karakteri değiştirmek hiçbir zaman `Valid` vermez.
- `a_forged_old_token_is_invalid`: Başka anahtarlarla imzalanmış ve zamanı 9999 olan (bitişi geçmiş) bir token `Expired` değil `Invalid` olmalıdır.
- `no_algorithm_tricks`: Bir EdDSA token'ının başlığını `{"alg":"none","typ":"JWT"}` (base64) ile değiştirir: `Invalid`.

[part 8](../../guide/tr/backend-tests/part-8.md#ansekaibackendteststokens_testcpp--oyuncu-tokenları-jwt-ve-paseto)

