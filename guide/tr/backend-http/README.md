# backend-http — modül dizini

`Ansekai/backend/src/http` ve `Ansekai/backend/include/ansekai/http` için okuma rehberi. İngilizce sürüm: [../../en/backend-http/README.md](../../en/backend-http/README.md). Modülün tasarımı: [ARCHITECTURE.tr.md](../../../backend/src/http/ARCHITECTURE.tr.md).

## Bu modül nedir

**Ansekai** bir oyun backend'idir: oyun istemcilerinin (Godot, Unity, web, native) konuştuğu tek bir C++ sunucu programı ve oyun yapanlar için bir web paneli. `backend-http` bu programın kapısıdır. Sıfırdan yazılmış küçük bir HTTP/1.1 sunucusudur. Düz HTTP, TLS üzerinden HTTP ve WebSocket konuşur.

Projenin kendi io_uring ağ motoru olan **Tsunagi** üzerinde çalışır (io_uring, Linux'ta az sistem çağrısıyla ağ ve disk işi yapma yoludur). Hiçbir HTTP kütüphanesi kullanmaz.

Karşılaşacağın proje kelimeleri:

- **main**: merkezi sunucu süreci. **node**, filonun oyun çalıştıran başka bir sunucusudur.
- **game**, **room**, **plugin**, **loop**: bir oyunun odaları (canlı oturumlar), plugin'leri ve loop'ları vardır (Luau ile yazılan sunucu kodu; Luau küçük bir betik dilidir).
- **Kumi**: Luau'ya derlenen görsel betik sistemi. **Kura**: dosyalar için kullanılan nesne deposu.
- **worker**: kendi Tsunagi olay döngüsü olan ağ thread'i. Asla beklememelidir.
- **thread pool**: `core::ThreadPool`, yavaş işi (veritabanı, parola özetleme) yapan thread'ler.
- **handler**: tek bir rotayı cevaplayan `Response(const Request &)` fonksiyonu.

Modülün altı küçük, bir de büyük parçası vardır:

- `request`: bayt girer, `Request` nesnesi çıkar (elle yazılmış, boyut sınırlı ayrıştırıcı).
- `response`: `Response` nesnesi, başlık metni ve sık kullanılan cevaplar için yardımcılar.
- `router`: "method + path" ikilisini bir handler'a eşler; gate (ilk kontrol) ve forward kancası vardır.
- `stream`: belleğe sığmayacak gövdeler ve cevaplar için `Exchange` arayüzü.
- `websocket`: WebSocket çerçevelerini (RFC 6455) okur ve yazar.
- `server`: motor. Bağlantıları kabul eder, her istemci için bir `Connection` tutar, her isteğin nerede çalışacağına karar verir ve cevabı gönderir.

## Sistemin neresinde

```
 panel (tarayıcı) / Caddy (proxy) / oyun SDK'ları / diğer node'lar
              |   düz HTTP portu, TLS portu, WebSocket
              v
        +-------------+   Router::handle    +-------------------------+
        | backend-http| ------------------> | modüllerin handler'ları |
        +-------------+  (gate, forward)    | auth, games, storage,   |
         |      |   |                       | network, worlds, mcp ...|
         |      |   +-- Sockets fonksiyonları +-----------------------+
         |      |        (main.cpp koyar)
         |      +-- core::ThreadPool (yavaş iş)
         +-- tsunagi (io_uring), tls::Session, realtime::hub, metrics
```

Kim çağırır: `src/main.cpp` `Server`'ı kurar, rotaları ekler ve `run()` çağırır. Her özellik modülü (`auth`, `games`, `players`, `plugins`, `storage`, `network`, `worlds`, `oauth`, `mcp`, `site` ve diğerleri) `request.hpp`/`response.hpp`/`router.hpp` dosyalarını içerir ve `server.router().add(...)` ile rota kaydeder. `site/alerts.cpp` `take_counts` çağırır. `webtransport/server.cpp` ve `link/server.cpp` de HTTP tiplerini içerir.

Neyi çağırır: Tsunagi (loop, TCP akışları, zamanlayıcılar), `core::ThreadPool`, `tls` modülü (bir `tls::Context` ve TLS bağlantısı başına bir `tls::Session`), `realtime::hub()` (WebSocket kanalları), `metrics::request`, OpenSSL (SHA1, base64, sabit zamanlı karşılaştırma), `db::DatabaseError` (router'da yakalanır) ve `nlohmann::json` (file socket cevapları).

## Dosyalar

| Dosya | Ne içerir | Nerede okunur |
|---|---|---|
| `include/ansekai/http/request.hpp` | `kMaxRequestSize`, `kMaxBodySize`, `kMaxLargeRequestSize`, `kLargeRequestPaths`, `ParseStatus`, `Request`, `ParseResult`, `parse_request`, `parse_head` | [bölüm 1](part-1.md#backendincludeansekaihttprequesthpp--istek-tipi-boyut-sınırları-ayrıştırma-fonksiyonları) |
| `src/http/request.cpp` | ayrıştırıcı ve özel yardımcıları, `Request::header/keep_alive/cookie/query_value`, `size_limit` | [bölüm 1](part-1.md#backendsrchttprequestcpp--ayrıştırıcı) |
| `include/ansekai/http/response.hpp` | `Response`, `error_response`, `redirect_response`, `busy_response`, `Busy`, `status_text`, `response_head` | [bölüm 1](part-1.md#backendincludeansekaihttpresponsehpp--cevap-tipi) |
| `src/http/response.cpp` | yukarıdakilerin tanımları | [bölüm 1](part-1.md#backendsrchttpresponsecpp--gerçeklemeler) |
| `include/ansekai/http/collect.hpp`, `src/http/collect.cpp` | `Collected`, `collect`: başka bir sunucunun cevabı, bir sınırla | [bölüm 1](part-1.md#backendincludeansekaihttpcollecthpp-ve-backendsrchttpcollectcpp--başka-bir-sunucunun-cevabı) |
| `include/ansekai/http/range.hpp`, `src/http/range.cpp` | `Range`, `parse_range`: bir `Range` başlığının istediği gövde parçası | [bölüm 1](part-1.md#backendincludeansekaihttprangehpp-ve-backendsrchttprangecpp-bir-gövdenin-bir-parçası) |
| `include/ansekai/http/router.hpp` | `Handler`, `RouteMode`, `Route`, `Router` | [bölüm 1](part-1.md#backendincludeansekaihttprouterhpp--rotalar) |
| `src/http/router.cpp` | `Router::add`, `add_stream`, `find`, `handle`, `set_gate`, `set_forward`, `gate` | [bölüm 1](part-1.md#backendsrchttproutercpp--router-kodu) |
| `include/ansekai/http/stream.hpp` | `Exchange`, `StreamContext`, `Returning`, `StreamOpen` | [bölüm 1](part-1.md#backendincludeansekaihttpstreamhpp--akış-arayüzü) |
| `src/http/stream.cpp` | `Exchange::write` ve `Exchange::read` varsayılanları | [bölüm 1](part-1.md#backendsrchttpstreamcpp--varsayılan-davranış) |
| `include/ansekai/http/file_stream.hpp`, `src/http/file_stream.cpp` | `stream_file`: cevap olarak bu makinedeki bir dosya | [bölüm 1](part-1.md#backendincludeansekaihttpfile_streamhpp-ve-backendsrchttpfile_streamcpp-cevap-olarak-bir-dosya) |
| `include/ansekai/http/websocket.hpp` | `kMaxSocketMessage`, `Opcode`, `FrameStatus`, `Frame`, `socket_accept_key`, `read_frame`, `make_frame` | [bölüm 1](part-1.md#backendincludeansekaihttpwebsockethpp--websocket-çerçeveleri) |
| `src/http/websocket.cpp` | çerçeve sabitleri, `byte_at`, `known_opcode` ve üç fonksiyon | [bölüm 1](part-1.md#backendsrchttpwebsocketcpp--websocket-kodu) |
| `include/ansekai/http/server.hpp` | `ServerOptions`, `Sockets`, `peer_address`, `Counts`, `take_counts`, `set_frontend_secret`, `from_frontend`, `visitor`, `Server` | [bölüm 1](part-1.md#backendincludeansekaihttpserverhpp--sunucu) |
| `src/http/server.cpp` | motor: `Connection`, `Worker`, gönderme/`respond`, akışlar, WebSocket'ler, file socket'ler, `serve`, `Server::run`, `Server::work` | [bölüm 1](part-1.md#backendsrchttpservercpp--motor) |

Bütün dosyalar tek belgede anlatılır: [part-1.md](part-1.md). Orada ayrıca bir ayar tablosu ([sabitler ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar)), [dikkat edilecekler](part-1.md#dikkat-edilmesi-gerekenler) ve [nasıl değiştirilir](part-1.md#nasıl-değiştirilir) vardır.

Testler: `backend/tests/http_test.cpp` (ayrıştırıcı, boyut sınırları, router, cevap başlığı), fuzzer'lar `backend/tests/fuzz/http_request_fuzz.cpp` ve `backend/tests/fuzz/websocket_fuzz.cpp`, ve uçtan uca testler (`backend/tests/e2e/stress.py` içinde `test_http_stress`, `backend/tests/e2e/fuzz.py`, ayrıca WebSocket ve akış kullanan realtime ve storage e2e dosyaları).

## Anahtar kavramlar

- **Her şey worker'ın loop thread'inde çalışır.** Havuz sadece hesaplar, sonra `loop.post(...)` ile geri döner.
- **`RouteMode`**: `Inline` (ağ thread'i, asla beklemez), `Blocking` (havuz), `Stream` (havuzda açılır, baytlar ağ thread'inde akar).
- **Kopya değil görünüm.** `Request`, girdi baytlarına işaret eden `string_view`'lar tutar. Asenkron işe geçmeden önce baytları kopyala.
- **Bağlantı id'si.** Id'ler asla yeniden kullanılmaz; böylece havuzdan geç gelen cevap yeni bir istemciye ulaşamaz.
- **`busy`.** Bir bağlantının isteği çalışırken sonraki (pipeline) istekler bekler. Böylece cevap sırası korunur.
- **Gate ve forward.** Gate isteği hemen reddedebilir. Forward kancası, başka sunucuda yaşayan oyunların blocking isteklerini o sunucuya gönderir.
- **Frontend güveni.** `X-Ansekai-Client` ancak peer yerelse ve `X-Ansekai-Frontend` sırra eşitse (`from_frontend`) inanılır.
- **Geri basınç (back pressure).** Yüklemelerde okuma bir sınırın üstünde durur; cevapları okumayan istemci düşürülür, bir worker'ın bütün istemcileri birlikte çok şey tutuyorsa en çok tutanlar gider (`make_room`).
- **Yerler (places).** Bir adresin aynı anda `address_limit` bağlantısı olur, yer bulamayan bağlantı geldiği gibi kapanır.
- **Şeritler ve gruplar.** `lane_of` her adresi kendi sırasına, bir oyunun bütün sıralarını tek bir gruba koyar; grup havuzun thread'lerinin en çok yarısını alır.
- **Sessizlik.** `idle` zamanlayıcısı sessiz bir WebSocket'e ping ile sorar; zamanında ne gönderen ne okuyan istemcileri kapatır.
- **Sınırlar.** Normal istekler 16 KB, listedeki POST yolları 640 KB, WebSocket mesajı 16 KB; chunked gövde yok, başlıkta kontrol karakteri yok.

## Yeni gelen için okuma sırası

1. Bu dosya, sonra [bölüm 1](part-1.md#bu-bölüm-nedir)'in ilk iki başlığı ("Bu bölüm nedir" ve "Baştan sona nasıl çalışır").
2. Bölüm 1'de `request`, `response`, `router`: küçük ve saf parçalar.
3. `websocket` ve `stream`: motorun ihtiyaç duyduğu iki biçim.
4. Ayar tablosu ve "Dikkat edilmesi gerekenler".
5. Bölüm 1'de `server.cpp`, şu sırayla: `Connection`, `Worker`, `send_raw`, `respond`, `run_blocking`, `serve`, sonra akışlar, sonra WebSocket'ler, sonra `Server::work`.
6. Şemalar, thread'ler, hatalar ve tarifler için [ARCHITECTURE.tr.md](../../../backend/src/http/ARCHITECTURE.tr.md).
7. `backend/tests/http_test.cpp` dosyasını oku; kısadır ve parçaların nasıl kullanıldığını gösterir.
