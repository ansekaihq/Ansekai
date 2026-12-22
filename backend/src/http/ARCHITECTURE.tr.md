# backend-http — mimari

İngilizce sürüm: [ARCHITECTURE.md](ARCHITECTURE.md). Fonksiyon fonksiyon okuma rehberi: [../../../guide/tr/backend-http/README.md](../../../guide/tr/backend-http/README.md) ve [part-1.md](../../../guide/tr/backend-http/part-1.md).

**Ansekai** C++ ile yazılmış bir oyun backend'idir. **Tsunagi** onun io_uring ağ motorudur. Bu modül, Tsunagi'nin üstündeki HTTP/1.1 ve WebSocket sunucusudur. Kelimeler: **main** = merkezi sunucu, **node** = filonun başka bir sunucusu, **room** = canlı oyun oturumu, **plugin** ve **loop** = bir oyunun Luau sunucu kodu, **worker** = kendi olay döngüsü olan ağ thread'i, **pool** = `core::ThreadPool`.

## 1. Parçalar ve birbirleriyle konuşmaları

```
 src/main.cpp
    | Server(ServerOptions) kurar, router().add(...), set_gate, set_forward,
    | set_sockets, set_frontend_secret, run()
    v
 +--------------------------- server.cpp (motor) --------------------------------+
 |  Worker 1..N (jthread, kendi Loop'u)                                          |
 |    connections: id -> Connection                                              |
 |    on_recv -> [tls::Session] -> pending -> serve()                            |
 |                                  |                                            |
 |        request.cpp  <------------+  parse_head / parse_request                |
 |        router.cpp   <------------+  find / handle (gate, forward, handler)    |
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

- `request`, `response`, `websocket` saftır: bayt girer, değer çıkar; thread yok, durum yok.
- `router` rota listesini, gate fonksiyonunu ve forward fonksiyonunu tutar. Bağlantılardan haberi yoktur.
- `stream` yalnızca bir arayüzdür (`Exchange`, `StreamContext`, `StreamOpen`). Özellik modülleri onu gerçekler (`storage/routes.cpp`, `network/releases.cpp`, `worlds/routes.cpp`).
- `server` durumu olan her şeyin sahibidir: soketler, zamanlayıcılar, havuz, TLS ve bağlantı kayıtları.

## 2. Ana veri akışları

### 2.1 Sıradan bir istek

```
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
  -> respond: başlık + gövde (varsa TLS'ten), keep-alive değilse shutdown
```

`Router::handle` sırası: gate, rotayı bul, forward (yalnızca blocking rotalar), handler. Hatalar: `Busy` 503 `busy` verir; `unavailable()` olan `db::DatabaseError` 503 `database_unavailable` verir; başka her `std::exception` 500 `internal_error` verir; rota yoksa 404 ya da 405.

### 2.2 Akışlı yükleme ya da indirme

```
serve: parse_head "Stream rotası" der
  open_stream: busy = true, body_left = Content-Length
     havuz: başlığı yeniden ayrıştır, gate, route.open(request, body_size, StreamContext)
     loop.post:
        reddedildi (Response) -> gönder; küçük gövde: boşa oku; çok büyük gövde: kapat
        kabul (Exchange)      -> yazma sınırlarını koy, on_drain = pull_answer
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
   Close -> close_socket   Ping -> Pong   Pong -> yoksay
   veri çerçeveleri -> mesaj (<= kMaxSocketMessage)
   mesaj tamam: loop üzerinde sockets.quick, olmazsa havuzda run_socket_message
   havuz dolu -> sockets.refuse (bağlantı kalır)
sunucu -> istemci: hub callback -> loop.post -> send_socket -> make_frame
```

### 2.4 Bir file socket (`GET /api/socket/file`)

İlk mesaj bir metin başlığıdır (JSON), sonra ikili çerçeveler gövdeyi taşır. Cevap, `status`, birkaç başlık ve JSON `body` içeren tek bir metin mesajıdır. İndirmede sonra ikili çerçeveler gelir ve Close ile biter. Fonksiyonlar: `open_file`, `serve_file_socket`, `pump_file`, `pull_file`, `file_answer`.

## 3. Durum ve nerede yaşadığı

| Durum | Nerede | Ömrü |
|---|---|---|
| `Router` rotaları, gate, forward | `Server` içinde bellek | `run()` öncesi doldurulur, sonra sadece okunur |
| `Sockets` fonksiyonları | `Server` içinde bellek | `run()` öncesi konur |
| `frontend_secret` | `server.cpp` içinde dosya düzeyinde string | `run()` öncesi bir kez konur |
| `Worker::connections` (id'den `Connection`'a) | bellek, worker başına bir map | bağlantı düşene kadar |
| `Connection::pending`, WebSocket `message`, `file_in` | bellek | bağlantı başına, sınırlı (bkz. bölüm 7) |
| `Exchange` nesneleri | bellek (`shared_ptr`) | tek bir akış |
| `counted_requests`, `counted_failed`, `counted_slow` | dosya düzeyinde atomic'ler | `take_counts` okuyana kadar |
| TLS sertifikası ve anahtarı | `ServerOptions` içinde adı geçen dosyalar, `Server` kurucusunda `tls::Context` yükler | süreç boyunca |

Modülün kendisi veritabanına da dosyaya da yazmaz. Sertifika dosyalarını bir kez okur. Kalıcı veri, çağırdığı handler'lara aittir.

## 4. Thread'ler ve kilitler

- `Server::run` her worker için bir `std::jthread` başlatır. Sayı: `options.workers`, 0 ise `hardware_concurrency()/2`, 1..16 arasına kısılır (başlıktaki yorum "her fiziksel çekirdek için bir" der; kod donanım thread'lerinin yarısını kullanır).
- Her worker'ın kendi `tsunagi::Loop`'u ve aynı portlarda kendi dinleyicileri vardır (`PortMode::Shared`); çekirdek kabulleri worker'lara dağıtır. Bir bağlantı hiçbir zaman worker değiştirmez.
- Havuz (`blocking_`, varsayılan 8 thread, kuyruk 256, şerit sınırı `max(queue/4, 1)`) `Blocking` rotaları, akış açılışlarını, WebSocket kabul ve mesajlarını ve file socket açılışlarını çalıştırır.
- Bu modülde mutex yoktur. Güvenlik şu kuraldan gelir: bir bağlantıya sadece kendi worker thread'i dokunur. Havuz kopyalar yakalar (istek baytlarının `shared_ptr<std::string>` kopyası) ve `loop.post` ile döner. Paylaşılan yalnızca üç atomic vardır (sayaçlar).
- Birden çok thread'den kullanılan paylaşılan kaynaklar başka yerde korunur: rota tablosu başlangıçtan sonra salt okunurdur, `realtime::hub()` ve havuzun kendi kilitleri kendi modüllerindedir.
- Şeritler: `lane_of` `key:<X-Ansekai-Key>` ya da `visitor:<adres>` verir; böylece bir sel kendi arkasında bekler.

## 5. Nasıl bozulur, nasıl toparlanır

| Durum | Ne olur |
|---|---|
| Bozuk istek | 400 `bad_request`, bağlantı kapanır |
| Çok büyük | 431 `bad_request`, kapanır |
| Chunked gövde | 501 `bad_request`, kapanır |
| Havuz kuyruğu dolu | 503 `busy` ve `Retry-After: 1` (`busy_response`), yeni istekler için bağlantı kapanır; WebSocket mesajlarında `sockets.refuse` cevap verir, bağlantı kalır |
| Handler `Busy` fırlatır | 503 `busy` |
| Veritabanı yok | 503 `database_unavailable` |
| Başka istisna | stderr'e `METHOD PATH failed: what` yazılır, 500 `internal_error` |
| Yazma belleği dolu (`send_raw`) | bağlantı düşer, en fazla saniyede bir log |
| Peer okumuyor (`!writable()`) | bağlantı düşer |
| TLS hatası | bağlantı düşer |
| Yavaş ya da boşta peer | `idle` zamanlayıcısı kapatır (`kRequestTime`, `kIdleTime`, `kDrainTime`, `kUploadQuiet`) |
| Reddedilen yükleme gövdesi | `kMaxDiscard`'a kadar boşa okunur, proxy'ler bozulmasın diye; sonra kapanır |
| Exchange boş ya da fazla büyük parça verir | bağlantı silinir |
| Oyun silindi | `sockets.closed` her `kSocketSweep`'te sorulur; WebSocket'leri kapanır |
| Bozuk sertifika dosyaları | `Server` kurucusu fırlatır (açılış hatası) |
| Worker başlatırken `std::system_error` | loglanır |

Modülün içinde yeniden başlatma mantığı yoktur. Süreç donarsa `core` içindeki dış watchdog (`/api/health` sorar) systemd'nin yeniden başlatmasını sağlar. Handler'dan `std::exception` olmayan bir fırlatma `Router::handle` tarafından yakalanmaz.

## 6. Güvenlik sınırları

Neye güvenir: varsayılan olarak ağdan gelen hiçbir şeye. Tek istisna `X-Ansekai-Client`'tır; yalnızca `from_frontend` doğruysa inanılır: peer adresi yerel (`127.*`, `::1`, `::ffff:127.*`), sır konmuş ve `X-Ansekai-Frontend` ona sabit zamanlı karşılaştırmayla (`CRYPTO_memcmp`) eşit. Adres tek başına yetmez, çünkü yerel bir proxy ziyaretçilerinin başlıklarını iletir.

Neyi kontrol eder:
- gövdeleri okumadan önce boyut sınırları (`kMaxRequestSize`; `kMaxLargeRequestSize` yalnızca `kLargeRequestPaths` üzerindeki POST için);
- istek satırı ve başlık biçimi, `std::from_chars` ile `Content-Length`, `Transfer-Encoding` yok;
- WebSocket: ayrılmış bitler, istemci maskesi, bilinen opcode'lar, kontrol çerçevesi en çok 125 ve parçalanmaz, mesaj ve çerçeve boyutu `kMaxSocketMessage`, mesaj içinde mesaj yok, sürüm 13;
- akış gövdeleri hiçbir zaman `body_left`'i aşmaz.

Neyi kontrol etmez (çağıranlar etmeli): `X-Ansekai-Key` (yalnızca şerit adı için kullanılır), `response_head` içinde başlık değerlerindeki satır sonları, `error_response` kodlarındaki kullanıcı metni, çözülmüş sorgu değerlerinin UTF-8 olması, bir rotanın sahibi kim (bunu gate ve handler'lar yapar: `site::gate`, özellik modüllerindeki auth).

## 7. Başarım sınırları

- Ayrıştırma maliyeti: `parse_head` başlığın sonunu arar. `serve`, `head_scanned` ve `request_size` önbelleklerini tutar; yavaş istemciler ikinci dereceden CPU harcatmaz.
- `Router::find` doğrusal taramadır ve `serve` istek başına iki kez çağırabilir. Maliyet rota sayısıyla büyür.
- `Request::header` doğrusal aramadır.
- Bağlantı başına bellek: normalde `kMaxPending` (2 x 640 KB), akışlar ve file socket'ler için `kMaxStreamPending` (16 MB).
- Akışlar en çok `kStreamPiece` (1 MB) parçalarla akar; 2 MB / 512 KB'ta durur/devam eder.
- Bir `Inline` handler beklerse o worker'ın bütün bağlantıları durur.
- Bir oyun ya da adres seli, havuzun tamamı değil şeritlerle sınırlanır.
- Yazma tamponları loop'un paylaşılan havuzundan gelir; biterse bağlantı düşer.
- `kEntries` = worker başına 256 loop girişi.

## 8. Nasıl test edilir

- `backend/tests/http_test.cpp`: `parses_a_whole_request`, `reads_the_body`, `waits_for_more_bytes`, `refuses_bad_requests`, `refuses_big_requests`, `reads_connection_close`, `router_finds_handlers_and_errors`, `writes_the_head`. `backend/tests/CMakeLists.txt` içinde `ansekai_add_test(http_test ...)` ile derlenir.
- Fuzzer'lar: `backend/tests/fuzz/http_request_fuzz.cpp` (`parse_request` ve yardımcılar) ve `backend/tests/fuzz/websocket_fuzz.cpp` (`read_frame` döngüsü).
- Uçtan uca (gerçek sunucu): `backend/tests/e2e/stress.py` içinde `test_http_stress` (açık bağlantılarda çok istemci), `backend/tests/e2e/fuzz.py` (düşman HTTP ve WebSocket baytları) ve WebSocket, akış ve dosya kullanan `realtime.py`, `storage.py`, `rooms.py`, `network.py`, `sync.py` gibi dosyalar.
- `backend/tests/realtime_test.cpp` HTTP başlıklarını içerir (belirsiz: bu modülü ne kadar çalıştırdığı).
- Birim testi olmayanlar (belirsiz): TLS yolları, boşta zamanlayıcıları ve `serve` kendisi; bunlar yalnızca e2e'de çalışır.

## 9. Nasıl eklenir ya da değiştirilir

1. **Normal rota ekle.** Özellik modülünün `routes.cpp` dosyasında: `server.router().add("POST", "/api/...", handler, RouteMode::Blocking)`. Veritabanı ya da özetleme için `Blocking`, yalnızca bellek işi için `Inline` kullan. `error_response(status, "code")` döndür. `src/http` içinde değişiklik gerekmez.
2. **Daha büyük gövdeye izin ver.** Yol önekini `request.hpp` içindeki `kLargeRequestPaths`'e ekle ve dizi boyutunu artır. Handler'ın kendi daha küçük kontrolünü koru. `server.cpp` içindeki `kMaxPending`'in `kMaxLargeRequestSize`'dan türediğini unutma.
3. **Akış rotası ekle.** `Exchange`'ten türet (gövde için `write`, `finish`, cevabın `length`'i varsa `read`) ve `router.add_stream` ile kaydet. `open` havuzda çalışır; reddetmek için `Response` döndür. Yavaş iş için `StreamContext` kullan ve `loop.post` ile dön.
4. **Durum metni ekle.** `status_text` içine (`response.cpp`) yeni `case`. Listede olmayan durumlar "Unknown" yazar.
5. **Sınır ya da zaman aşımı değiştir.** `server.cpp` başındaki sabitler, varsayılanlar `ServerOptions` içinde. Not: `main.cpp` yalnızca adres, port ve TLS ayarlarını verir; havuz boyutu, kuyruk ve worker sayısı varsayılanları kullanır (belirsiz: ayarın ileride config'ten gelmesi mi amaçlanıyor).
6. **WebSocket'lerin yaptığını değiştir.** `main.cpp` içindeki `Sockets` fonksiyonlarını doldur. `serve_socket`'i yalnızca çerçeveleme kurallarını değiştirmek için düzenle.
7. **Asenkron yol ekle.** Önce istek baytlarını kopyala, işi havuza ver, `loop.post` ile dön ve bağlantıya dokunmadan önce `worker.connections.contains(id)` kontrol et.
8. **Her değişiklikten sonra** `http_test`'i, fuzzer'ları ve e2e stress adımını çalıştır.
