# backend-http — mimari

İngilizce sürüm: [ARCHITECTURE.md](ARCHITECTURE.md). Fonksiyon fonksiyon okuma rehberi: [../../../guide/tr/backend-http/README.md](../../../guide/tr/backend-http/README.md) ve [part-1.md](../../../guide/tr/backend-http/part-1.md).

**Ansekai** C++ ile yazılmış bir oyun backend'idir. **Tsunagi** onun io_uring ağ motorudur. Bu modül, Tsunagi'nin üstündeki HTTP/1.1 ve WebSocket sunucusudur. Kelimeler: **main** = merkezi sunucu, **node** = filonun başka bir sunucusu, **room** = canlı oyun oturumu, **plugin** ve **loop** = bir oyunun Luau sunucu kodu, **worker** = kendi olay döngüsü olan ağ thread'i, **pool** = `core::ThreadPool`.

## 1. Parçalar ve birbirleriyle konuşmaları

```
 src/main.cpp
    | Server(ServerOptions) kurar, router().add(...), set_gate, set_guard, set_forward,
    | set_sockets, set_frontend_secret, run()
    v
 +--------------------------- server.cpp (motor) --------------------------------+
 |  Worker 1..N (jthread, kendi Loop'u)                                          |
 |    connections: id -> Connection                                              |
 |    on_recv -> [tls::Session] -> pending -> serve()                            |
 |                                  |                                            |
 |        request.cpp  <------------+  parse_head / parse_request                |
 |        router.cpp   <------------+  find / handle (gate, guard, handler)      |
 |        response.cpp <------------+  response_head, error_response ...         |
 |        stream.cpp   <------------+  Exchange (open_stream, pump, pull)        |
 |        websocket.cpp <-----------+  read_frame / make_frame / accept key      |
 +--------------------------------------------------------------------------------+
        |  yavaş iş                           |  WebSocket olayları
        v                                     v
   core::ThreadPool (blocking_)        Sockets fonksiyonları (main.cpp'den)
        |  loop.post(...)                     realtime::hub() kanalı
        +----> worker loop'una geri dön
```

- `request`, `response`, `range`, `websocket` saftır: bayt girer, değer çıkar; thread yok, durum yok. `range`, bir gövdenin parçalarını gönderenler için `Range` başlığını okur.
- `router` rota listesini, gate, guard ve forward fonksiyonlarını tutar. Bağlantılardan haberi yoktur.
- `stream` yalnızca bir arayüzdür (`Exchange`, `StreamContext`, `Returning`, `StreamOpen`). `file_stream` onu bu makinedeki bir dosya için gerçekler: release paketleri ve kilitli kopyalar. Özellik modülleri onu gerçekler (`storage/routes.cpp`, `network/releases.cpp`, `worlds/routes.cpp`).
- `server` durumu olan her şeyin sahibidir: soketler, zamanlayıcılar, havuz, TLS ve bağlantı kayıtları.

## 2. Ana veri akışları

### 2.1 Sıradan bir istek

```
accept: places_.take(adres) -> yok: soket geldiği gibi kapanır; varsa watch_line, Connection
istemci baytları
  -> on_recv (closing kontrolü, heard güncelle, TLS feed, kMaxPending boyut kontrolü)
  -> connection.pending
  -> serve(worker, id)
       parse_head -> eksik mi? bekle
       rota Stream mi?         -> open_stream (bkz. 2.2)
       parse_request           -> TooLarge 431 / Unsupported 501 / Invalid 400, sonra kapat
       upgrade başlıkları var? -> 2.3 / 2.4
       rota Blocking mi?       -> run_blocking:
                                    busy = true, baytları kopyala, pool.submit(lane)
                                    havuz: yeniden ayrıştır, Router::handle, metrics, sayaçlar
                                    loop.post -> busy = false, respond, tekrar serve
       değilse (Inline)        -> Router::handle burada, metrics, respond
  -> respond: başlık + gövde (varsa TLS'ten), keep-alive değilse finish_connection
```

`Router::handle` sırası: gate, rotayı bul, guard, forward (ikisi de yalnızca blocking rotalar), handler. Guard, handler'ın yerine cevap verebilir ya da handler'ın ne cevap verdiğini duyan bir fonksiyon döndürebilir; o, cevabı değiştiremez. Veritabanını kullanabildiği için `Inline` çalışan bir rota ona hiç sormaz. Hatalar (gate'inkiler de): bir handler'ın `Busy`'si 503 `busy` verir; `AnswerLost` 504 `connection_lost` verir; `passes()` olan `db::DatabaseError` 503 `database_unavailable` verir; başka her `std::exception` 500 `internal_error` verir; rota yoksa 404 ya da 405. Bir `HEAD`'in cevabı gövdesiz gider.

### 2.2 Akışlı yükleme ya da indirme

```
serve: parse_head "Stream rotası" der
  open_stream: busy = true, body_left = Content-Length
     havuz: başlığı yeniden ayrıştır, gate, guard, route.open(request, body_size, StreamContext)
     loop.post:
        reddedildi (Response) -> gönder; küçük gövde: boşa oku; çok büyük gövde: kapat
        kabul (Exchange)      -> limit_writes, on_drain = pull_answer
  pump_stream: pending -> exchange->write(parça <= kStreamPiece) ... body_left == 0 olana dek
  exchange->finish(answer) -> send_answer
        length yok: normal respond
        length var: başlığı gönder, sonra pull_answer: exchange->read(parça) -> gönder, next_tick
  pace(): okuma kStreamPause üstünde durur, kStreamResume altında devam eder
```

### 2.3 Bir WebSocket (`GET /api/socket`)

```
serve: wants_socket -> open_socket
   loop üzerinde accept_quick (yalnızca sürüm 13)  -- ya da --  havuz: sockets.accept
   finish_socket: ret -> HTTP cevabı + kapat
                  evet -> realtime::hub().channel(game_id, callback), 101 + Sec-WebSocket-Accept gönder
serve_socket: read_frame döngüsü
   Close -> close_socket   Ping -> Pong   Pong -> yoksay (duyuldu sayılır)
   veri çerçeveleri -> mesaj (<= kMaxSocketMessage)
   mesaj tamam: loop üzerinde sockets.quick, olmazsa havuzda run_socket_message
   havuz dolu -> sockets.refuse (bağlantı kalır)
sunucu -> istemci: hub callback -> loop.post -> send_socket -> make_frame
idle zamanlayıcısı: socket_quiet'in üçte biri boyunca ses yok -> Ping; socket_quiet boyunca -> kapat
```

### 2.4 Bir file socket (`GET /api/socket/file`)

İlk mesaj bir metin başlığıdır (JSON), sonra ikili çerçeveler gövdeyi taşır. Cevap, `status`, birkaç başlık ve JSON `body` içeren tek bir metin mesajıdır. İndirmede sonra ikili çerçeveler gelir ve Close ile biter. Fonksiyonlar: `open_file`, `serve_file_socket`, `pump_file`, `pull_file`, `file_answer`.

## 3. Durum ve nerede yaşadığı

| Durum | Nerede | Ömrü |
|---|---|---|
| `Router` rotaları, gate, guard, forward | `Server` içinde bellek | `run()` öncesi doldurulur, sonra sadece okunur |
| `Sockets` fonksiyonları | `Server` içinde bellek | `run()` öncesi konur |
| `frontend_secret` | `server.cpp` içinde dosya düzeyinde string | `run()` öncesi bir kez konur |
| `places_` (`core::Places`) | `Server` içinde bellek, worker'lar paylaşır | bir yer, bağlantısı kadar yaşar |
| `Worker::connections` (id'den `Connection`'a) | bellek, worker başına bir map | bağlantı düşene kadar |
| `Connection::pending`, WebSocket `message`, `file_in` | bellek | bağlantı başına, sınırlı (bkz. bölüm 7) |
| `Exchange` nesneleri | bellek (`shared_ptr`) | tek bir akış |
| `counted_requests`, `counted_failed`, `counted_slow` | dosya düzeyinde atomic'ler | `take_counts` okuyana kadar |
| TLS sertifikası ve anahtarı | `ServerOptions` içinde adı geçen dosyalar, `Server` kurucusunda `tls::Context` yükler | süreç boyunca |

Modülün kendisi veritabanına da dosyaya da yazmaz. Sertifika dosyalarını bir kez okur. Kalıcı veri, çağırdığı handler'lara aittir.

## 4. Thread'ler ve kilitler

- `Server::run` her worker için bir `std::jthread` başlatır. Sayı: `options.workers`, 0 ise `hardware_concurrency()/2`, 1..16 arasına kısılır (başlıktaki yorum "her fiziksel çekirdek için bir" der; kod donanım thread'lerinin yarısını kullanır).
- Her worker'ın kendi `tsunagi::Loop`'u ve aynı portlarda kendi dinleyicileri vardır (`PortMode::Shared`); çekirdek kabulleri worker'lara dağıtır. Bir bağlantı hiçbir zaman worker değiştirmez.
- Havuz (`blocking_`, varsayılan 8 thread, kuyruk 1024, şerit başına 64 bekleyen iş, grup başına kuyruğun çeyreği ve thread'lerin yarısı) `Blocking` rotaları, akış açılışlarını, WebSocket kabul ve mesajlarını ve file socket açılışlarını çalıştırır.
- Bu modülde mutex yoktur. Güvenlik şu kuraldan gelir: bir bağlantıya sadece kendi worker thread'i dokunur. Havuz kopyalar yakalar (istek baytlarının `shared_ptr<std::string>` kopyası) ve `loop.post` ile döner. Paylaşılan yalnızca atomic'lerdir: üç sayaç ve `server.cpp`'nin ve exchange'lerin (`StreamContext::jobs`) her işinin `Returning` ile artırıp azalttığı `Worker::jobs`. Biten bir worker o sıfır olana kadar bekler; hiçbir iş gitmiş bir worker'a dönmez.
- Birden çok thread'den kullanılan paylaşılan kaynaklar başka yerde korunur: rota tablosu başlangıçtan sonra salt okunurdur, `realtime::hub()` ve havuzun kendi kilitleri kendi modüllerindedir.
- Şeritler: `lane_of`, anahtar yakın zamanda kontrol edildiyse (`sockets.game_of`) ya da WebSocket açıksa (bir odanınki odanın oyununa sayılır, `sockets.counts_for`) `game:<id>` grubunda `game:<id>|<adres>`, değilse hem şerit hem grup olarak `visitor:<adres>` verir. Bir sel kendi arkasında bekler ve tek bir grup thread'lerin yarısından fazlasını alamaz.

## 5. Nasıl bozulur, nasıl toparlanır

| Durum | Ne olur |
|---|---|
| Bozuk istek ya da başlığın bir satırında kontrol karakteri | 400 `bad_request`, bağlantı kapanır |
| Çok büyük | 431 `bad_request`, kapanır |
| Chunked gövde | 501 `bad_request`, kapanır |
| Bir adresin yerleri ya da sürecin ayırabileceği tanımlayıcılar bitti | yeni soket hemen kapanır |
| Havuz kuyruğu, şerit ya da grup dolu | 503 `busy` ve `Retry-After: 1` (`busy_response`), yeni istekler için bağlantı kapanır; WebSocket mesajlarında `sockets.refuse` cevap verir, bağlantı kalır |
| İstemcisi 503'ü gönderdiğinin sonu sanan bir isteğe yer yok (`Router::set_unheard`) | cevap yok: bağlantı, istemci vazgeçene kadar thread tutmadan açık kalır, en çok 30 sn |
| Handler `Busy` fırlatır | 503 `busy` |
| Handler `AnswerLost` fırlatır: yazma başka bir sunucudaydı ve o cevap vermedi | 504 `connection_lost`, SDK'lar onu yeniden göndermez |
| Veritabanı yok, bir ifade çok uzun sürdü ya da geçebilecek başka bir hata | 503 `database_unavailable` |
| Başka istisna | stderr'e `METHOD PATH failed: what` yazılır, 500 `internal_error` |
| Bir worker'ın istemcilerini `kHeldHigh`'tan fazlası bekliyor (`make_room`) | `kHeldLow` kalana kadar en çok tutanlar düşer |
| Yazma belleği dolu (`send_raw`) | bağlantı düşer, en fazla saniyede bir log |
| Peer okumuyor (`!writable()`) | bağlantı düşer |
| TLS hatası | bağlantı düşer |
| Yavaş ya da boşta peer | `idle` zamanlayıcısı kapatır (`kRequestTime`, `kIdleTime`, `kDrainTime`, `kUploadQuiet`, `kReadQuiet`, `kCloseTime`) |
| Ping'e cevap vermeyen WebSocket | `idle` zamanlayıcısı `socket_quiet` sonra kapatır |
| Yavaş okuyan istemci | cevabının tamamını alır: aldığı baytlar `kCloseTime` ve ping için sayılır |
| Ağını kaybeden istemci | TCP keep-alive ve `TCP_USER_TIMEOUT` (`watch_line`) |
| Reddedilen yükleme gövdesi | `kMaxDiscard`'a kadar boşa okunur, proxy'ler bozulmasın diye; sonra kapanır |
| Exchange boş ya da fazla büyük parça verir | bağlantı silinir |
| Oyun silindi | `sockets.closed` her `kSocketSweep`'te sorulur; WebSocket'leri kapanır |
| Bozuk sertifika dosyaları | `Server` kurucusu fırlatır (açılış hatası) |
| Bir worker'da `std::exception` | loglanır, worker işleri geri dönünce biter |

Modülün içinde yeniden başlatma mantığı yoktur. Süreç donarsa `core` içindeki dış watchdog (`/api/health` sorar) systemd'nin yeniden başlatmasını sağlar. Handler'dan `std::exception` olmayan bir fırlatma `Router::handle` tarafından yakalanmaz.

## 6. Güvenlik sınırları

Neye güvenir: varsayılan olarak ağdan gelen hiçbir şeye. Tek istisna `X-Ansekai-Client`'tır; yalnızca `from_frontend` doğruysa inanılır: peer adresi yerel (`127.*`, `::1`, `::ffff:127.*`), sır konmuş ve `X-Ansekai-Frontend` ona sabit zamanlı karşılaştırmayla (`CRYPTO_memcmp`) eşit. Adres tek başına yetmez, çünkü yerel bir proxy ziyaretçilerinin başlıklarını iletir.

Neyi kontrol eder:
- gövdeleri okumadan önce boyut sınırları (`kMaxRequestSize`; `kMaxLargeRequestSize` yalnızca `kLargeRequestPaths` üzerindeki POST için);
- istek satırı ve başlık biçimi, ikisinde de sekme dışında kontrol karakteri olmaması, `std::from_chars` ile ve en çok `kMaxBodySize` (2^48) olan `Content-Length`, `Transfer-Encoding` yok;
- WebSocket: ayrılmış bitler, istemci maskesi, bilinen opcode'lar, kontrol çerçevesi en çok 125 ve parçalanmaz, mesaj ve çerçeve boyutu `kMaxSocketMessage`, mesaj içinde mesaj yok, sürüm 13;
- akış gövdeleri hiçbir zaman `body_left`'i aşmaz;
- bir adresin (`address_limit`, bir IPv6 /64'ü tek adrestir) ve hepsinin birlikte (`core::descriptors_for_connections`'ın yarısı) bağlantı sayısı;
- cevabın ek başlıkları: kontrol karakteri boşluğa çevrilir.

Neyi kontrol etmez (çağıranlar etmeli): `X-Ansekai-Key` (yalnızca şeridi bulmak için ve ancak önceden kontrol edildiyse kullanılır), `error_response` kodlarındaki kullanıcı metni, çözülmüş sorgu değerlerinin UTF-8 olması, bir rotanın sahibi kim (bunu gate ve handler'lar yapar: `site::gate`, özellik modüllerindeki auth).

## 7. Başarım sınırları

- Ayrıştırma maliyeti: `parse_head` başlığın sonunu arar. `serve`, `head_scanned` ve `request_size` önbelleklerini tutar; yavaş istemciler ikinci dereceden CPU harcatmaz.
- `Router::find` doğrusal taramadır ve `serve` istek başına iki kez çağırabilir. Maliyet rota sayısıyla büyür.
- `Request::header` doğrusal aramadır.
- Bağlantı başına bellek: normalde `kMaxPending` (2 x 640 KB), akışlar ve file socket'ler için `kMaxStreamPending` (16 MB).
- Akışlar en çok `kStreamPiece` (1 MB) parçalarla akar; 2 MB / 512 KB'ta durur/devam eder. Bir indirmenin sonraki parçadan önce en çok 1 MB'ı istemcisini bekler ve bir worker'ın indirmeleri bunun 8 MB'ını paylaşır (`limit_writes`).
- Bir `Inline` handler beklerse o worker'ın bütün bağlantıları durur.
- Bir oyun ya da adres seli şeridi ve grubuyla sınırlanır (bekleyen işler ve thread'ler), havuzun kalanı diğerlerine kalır.
- Yazma tamponları loop'un paylaşılan havuzundan gelir; `make_room` bitmesini önler, yine de yer bulamayan bir yazma bağlantıyı düşürür.
- `kEntries` = worker başına 256 loop girişi.

## 8. Nasıl test edilir

- `backend/tests/http_test.cpp`: `parses_a_whole_request`, `reads_the_body`, `waits_for_more_bytes`, `refuses_bad_requests`, `refuses_big_requests`, `reads_connection_close`, `router_finds_handlers_and_errors`, `router_asks_its_guard`, `writes_the_head`. `backend/tests/CMakeLists.txt` içinde `ansekai_add_test(http_test ...)` ile derlenir.
- Fuzzer'lar: `backend/tests/fuzz/http_request_fuzz.cpp` (`parse_request` ve yardımcılar) ve `backend/tests/fuzz/websocket_fuzz.cpp` (`read_frame` döngüsü).
- Uçtan uca (gerçek sunucu): `backend/tests/e2e/stress.py` içinde `test_http_stress` (açık bağlantılarda çok istemci), `backend/tests/e2e/fuzz.py` (düşman HTTP ve WebSocket baytları) ve WebSocket, akış ve dosya kullanan `realtime.py`, `storage.py`, `rooms.py`, `network.py`, `sync.py` gibi dosyalar. `security.py` içinde: `test_protocol_limits` (bir adres tam olarak yerleri kadar bağlantı alır), `test_slow_readers` (hiçbir şey okumayan çok istemci varken diğerleri cevap alır), `test_slow_downloads` (yavaş okuyan bir dosyanın tamamını alır, hiçbir şey almayan bırakılır) ve `test_quiet_sockets` (ping'ler, sessiz bir WebSocket kapanır).
- `backend/tests/realtime_test.cpp` HTTP başlıklarını içerir (belirsiz: bu modülü ne kadar çalıştırdığı).
- Birim testi olmayanlar (belirsiz): TLS yolları, boşta zamanlayıcıları ve `serve` kendisi; bunlar yalnızca e2e'de çalışır.

## 9. Nasıl eklenir ya da değiştirilir

1. **Normal rota ekle.** Özellik modülünün `routes.cpp` dosyasında: `server.router().add("POST", "/api/...", handler, RouteMode::Blocking)`. Veritabanı ya da özetleme için `Blocking`, yalnızca bellek işi için `Inline` kullan. `error_response(status, "code")` döndür. `src/http` içinde değişiklik gerekmez.
2. **Daha büyük gövdeye izin ver.** Yol önekini `request.hpp` içindeki `kLargeRequestPaths`'e ekle ve dizi boyutunu artır. Handler'ın kendi daha küçük kontrolünü koru. `server.cpp` içindeki `kMaxPending`'in `kMaxLargeRequestSize`'dan türediğini unutma.
3. **Akış rotası ekle.** `Exchange`'ten türet (gövde için `write`, `finish`, cevabın `length`'i varsa `read`) ve `router.add_stream` ile kaydet. `open` havuzda çalışır; reddetmek için `Response` döndür. Yavaş iş için `StreamContext` kullan, işe `Returning(context.jobs)` tutturup `loop.post` ile dön.
4. **Durum metni ekle.** `status_text` içine (`response.cpp`) yeni `case`. Listede olmayan durumlar "Unknown" yazar.
5. **Sınır ya da zaman aşımı değiştir.** `server.cpp` başındaki sabitler, varsayılanlar `ServerOptions` içinde. Not: `main.cpp` yalnızca adres, port, TLS ayarları, `address_limit` ve `socket_quiet` verir; havuz boyutu, kuyruk ve worker sayısı varsayılanları kullanır (belirsiz: ayarın ileride config'ten gelmesi mi amaçlanıyor).
6. **WebSocket'lerin yaptığını değiştir.** `main.cpp` içindeki `Sockets` fonksiyonlarını doldur. `serve_socket`'i yalnızca çerçeveleme kurallarını değiştirmek için düzenle.
7. **Asenkron yol ekle.** Önce istek baytlarını kopyala, işi havuza ver, işe bir `Returning` yakalat, `loop.post` ile dön ve bağlantıya dokunmadan önce `worker.connections.contains(id)` kontrol et.
8. **Her değişiklikten sonra** `http_test`'i, fuzzer'ları ve e2e stress adımını çalıştır.
