# backend-http — bölüm 1: HTTP ve WebSocket sunucusu (request, response, router, server, stream, websocket)

## Bu bölüm nedir

Ansekai bir oyun arka ucudur (game backend). "main" merkezi sunucu sürecidir, "node" oyunları çalıştıran filonun (fleet) başka bir sunucusudur, bir "game" ise "rooms" (odalar), "plugins" ve "loops" içerir (Luau ile yazılan sunucu kodu; Luau küçük bir betik dilidir). Bu bölüm bütün bunların kapısıdır: sıfırdan yazılmış küçük bir HTTP/1.1 sunucusu. Düz HTTP, TLS üzerinden HTTP ve WebSocket konuşur. Projenin kendi io_uring ağ motoru olan **Tsunagi** üzerinde çalışır (io_uring, Linux'ta çok sayıda sistem çağrısı yapmadan ağ ve disk işi yapmanın bir yoludur). Kod `backend/include/ansekai/http` (başlıklar) ve `backend/src/http` (kaynaklar) altındadır, isim alanı (namespace) `ansekai::http`.

Bölümün altı küçük, bir de büyük parçası vardır. `request` bir isteğin baytlarını `Request` nesnesine okur. `response` bir `Response` ve başlığının metnini üretir. `router` "method + path" ikilisini bir işleyici (handler) fonksiyonuna eşler. `stream`, belleğe sığmayacak kadar büyük gövdeler ya da cevaplar (dosya yükleme ve indirme) için `Exchange` arayüzünü tanımlar. `websocket` WebSocket çerçevelerini (frame) okur ve yazar (RFC 6455). `server` motordur: bağlantıları kabul eder, her istemci için bir `Connection` kaydı tutar, her isteğin nerede çalışacağına karar verir (ağ iş parçacığı ya da iş parçacığı havuzu) ve cevapları gönderir.

İki tür iş parçacığı (thread) önemlidir. **worker**, kendi Tsunagi olay döngüsüne (event loop) sahip bir ağ iş parçacığıdır; asla beklememelidir (veritabanı yok, parola özetleme yok). **Thread pool** (`core::ThreadPool`, `Server` içinde `blocking_` adıyla geçer) yavaş işi çalıştırır. Bir işleyici nerede çalışmak istediğini `RouteMode` ile söyler: `Inline` (ağ iş parçacığı), `Blocking` (havuz) ya da `Stream` (havuzda açılır, sonra parça parça ağ iş parçacığında taşınır). Havuz cevabı `loop.post(...)` ile ağ iş parçacığına geri gönderir.

## Baştan sona nasıl çalışır

```
main.cpp builds Server(ServerOptions), fills server.router() with routes,
        calls set_gate / set_forward / set_sockets / set_frontend_secret, then run()

run(): starts N worker threads (jthread), each runs work()
work(): own Loop, own listener (plain port, + TLS port if certificate set,
        PortMode::Shared so all workers listen on the same port), two timers

client bytes -> on_recv -> (TLS feed) -> connection.pending
   -> serve(worker,id)
        parse_head -> Stream route?  -> open_stream  -> pump_stream / pull_answer
        parse_request (size limits)
        GET /api/socket/file + Upgrade -> file socket mode -> serve_file_socket
        GET /api/socket + Upgrade      -> open_socket -> finish_socket -> serve_socket
        Blocking route -> run_blocking -> pool: router.handle -> loop.post -> respond
        Inline route   -> router.handle right here -> respond
```

Sıradan bir istek için adım adım:

1. Dinleyici (listener) bir soket kabul eder. `Connection`, yeni bir `id` ile `worker.connections` içinde saklanır (id'ler asla yeniden kullanılmaz, böylece havuzdan gelen geç bir cevap yeni bir istemciye ulaşamaz). Port TLS portuysa bir `tls::Session` bağlanır.
2. Baytlar `on_recv` içinde gelir. TLS varsa `tls->feed` içinden geçerler; bu fonksiyon geri gönderilecek el sıkışma (handshake) baytlarını da üretir. Baytlar `connection.pending` sonuna eklenir. Çok fazla bayt birikirse bağlantı düşürülür.
3. `serve`, `pending` içine bakar. Önce başlığı (`parse_head`), sonra tüm isteği (`parse_request`) ayrıştırır. İstek henüz tam değilse daha fazla bayt bekler.
4. Router rotayı bulur. `Inline` işleyiciler hemen çalışır. `Blocking` olanlar havuza bir "şerit" (lane) içinde gider (bkz. `lane_of`). Bir blocking istek çalışırken `connection.busy` true olur ve sonraki boru hattındaki (pipelined) istekler bekler; böylece cevaplar isteklerin sırasını korur.
5. `Router::handle` önce gate'e sorar (isteği hemen reddedebilen bir fonksiyon), sonra blocking rotalar için forward fonksiyonuna sorar (main, başka sunucularda yaşayan oyunların isteklerini oraya gönderir), sonra işleyiciyi çalıştırır. İstisnalar (exception) 503/500 cevaplarına dönüşür.
6. `respond` başlığı ve gövdeyi yazar (gerekirse TLS üzerinden). İstemci keep-alive istemediyse bağlantı yazmadan sonra kapanır.

Hatalı istekler 431 (çok büyük), 501 (desteklenmiyor, örneğin chunked gövdeler) ya da 400 cevabı verir ve bağlantıyı kapatır.

## Dosyalar

### `backend/include/ansekai/http/request.hpp` — istek tipi, boyut sınırları, ayrıştırma fonksiyonları

İstek tarafının başlığı. Bir `Request` içindeki her şey, ayrıştırılan baytlara işaret eden bir `string_view`'dır; bu yüzden o baytlar `Request` kullanıldığı sürece canlı kalmalıdır.

#### `kMaxRequestSize`
Sabit, 16 KB. Normal rotalarda kabul edilen en büyük istek (başlık + gövde); ayrıca her rotada kabul edilen en büyük başlık. Daha büyüğü `ParseStatus::TooLarge` verir. `request.cpp` içinde kullanılır (`parse_head`, `size_limit`).

#### `kMaxLargeRequestSize`
Sabit, 640 KB. `kLargeRequestPaths` içindeki yollara yapılan POST'lar için sınır. Yorum, 64 KB kod ve 512 KB Kumi grafiğinin sığdığını söylüyor (Kumi, Luau'ya derlenen görsel betik sistemidir). Ayrıca `server.cpp` içinde `kMaxPending` hesabında kullanılır.

#### `kLargeRequestPaths`
Büyük gövde taşıyabilen yol önekleri (prefix) için `std::array<std::string_view, 8>`: `/api/game/plugins`, `/api/game/loops`, `/api/game/rooms`, `/api/game/content`, `/api/admin/content`, `/api/admin/docs`, `/api/account/avatar` (rotanın kendisi en fazla 256 KB alır), `/mcp`. Önek eşleşmesi kullanılır, yani `/api/game/plugins/anything` de büyük sınırı alır. Yalnızca POST istekleri sayılır.

#### `enum class ParseStatus`
Ayrıştırma sonucu: `Done` (tam bir istek hazır), `Incomplete` (daha fazla bayt lazım), `Invalid` (HTTP değil), `TooLarge` (sınırın üstünde), `Unsupported` (geçerli HTTP ama bu sunucunun konuşmadığı, örneğin `Transfer-Encoding: chunked`).

#### `struct Request`
Alanlar: `method`, `path` (sorgu olmadan), `query`, `body`, `headers` (ad/değer çiftlerinin vektörü, sıralı), `secure` (TLS ile geldi; sunucu ayrıştırmadan sonra ayarlar), `peer` (istemcinin adresi; ayrıştırmadan sonra sunucu ayarlar, zaten `visitor`'dan geçmiştir). Metotlar:
- `header(name)` bir başlık değeri döndürür, ad karşılaştırması büyük/küçük harfe duyarsızdır, yoksa boş view döner.
- `keep_alive()` `Connection: close` yoksa true. (HTTP sürümüne bakmaz; HTTP/1.0 da 1.1 gibi ele alınır.)
- `cookie(name)` `Cookie` başlığından bir değer döndürür.
- `query_value(name)` çözülmüş (decoded) bir sorgu değerini `std::string` olarak döndürür.

#### `struct ParseResult`
`status` ve `consumed`: girdinin kaç baytının bu isteğe ait olduğu (Done değilse 0).

#### `parse_request`
Bir bayt view'ındaki ilk isteği okur. `ParseResult` döndürür.

#### `parse_head`
Yalnızca istek satırını ve başlıkları okur; `body_size`, `Content-Length` değerini alır. Gövdesinin boyut sınırı olmayan akış (streaming) rotaları içindir. `consumed` başlık uzunluğudur.

### `backend/src/http/request.cpp` — ayrıştırıcı

Kütüphanesiz, düz el yapımı ayrıştırıcı. Özel yardımcılar anonim bir isim alanındadır.

#### `kLineEnd`, `kHeaderEnd`
`"\r\n"` ve `"\r\n\r\n"`. Satır sonu ve başlık sonu.

#### `equals_ignore_case` (özel)
İki view'ı `std::tolower` ile ASCII büyük/küçük harfini yok sayarak karşılaştırır. `header` ve `keep_alive` kullanır.

#### `trim` (özel)
Bir view'ın iki ucundaki boşlukları ve sekmeleri keser. Başlık değerleri ve cookie çiftleri için kullanılır.

#### `hex_value` (özel)
Tek bir onaltılık (hex) rakamı 0-15'e çevirir; hex rakamı değilse -1 verir.

#### `percent_decode` (özel)
`%41` biçimindeki kaçışları (escape) çözer ve `+` işaretini boşluğa çevirir. Bozuk kaçışlar olduğu gibi kalır. Örnek: `a%20b+c` olur `a b c`. Uç durum: bir kaçış yalnızca `%` işaretinden sonra iki karakter varsa çözülür (kontrol `index + 2 < text.size()`), yani en sonda tek başına duran `%` ya da `%4` metin olarak kalır; hex olmayan bir rakamın izlediği `%` de kalır. Çözülen baytların geçerli UTF-8 olup olmadığı kontrol edilmez.

#### `parse_request_line` (özel)
`GET /path?query HTTP/1.1` satırını okur. İlk ve son boşluğu kullanır. İki boşluktan azı varsa, method boşsa, hedef `/` ile başlamıyorsa ya da sürüm `HTTP/1.` ile başlamıyorsa başarısız olur. Hedefi ilk `?` işaretinden `path` ve `query` olarak böler. Yan etki: isteğin `method`, `path`, `query` alanlarını doldurur.

#### `parse_headers` (özel)
Satırları `\r\n` ile, her satırı ilk `:` ile böler. İki nokta olmayan ya da adı boş olan bir satır ayrıştırmayı başarısız kılar. Değerler kırpılır (trim). Başlık adları başka bir doğrulamadan geçmez.

#### `Request::header`, `Request::keep_alive`
Yukarıya bakın. Vektörde doğrusal arama; az başlık için yeterli.

#### `Request::cookie`
`Cookie: a=1; b=2` satırını gezer, her çifti kırpar, adı tam olarak karşılaştırır (büyük/küçük harfe duyarlı), ham değeri döndürür (çözme yok).

#### `Request::query_value`
`a=1&b=2` satırını gezer, ad karşılaştırması tam eşleşmedir, yüzde-çözülmüş (percent-decoded) değeri döndürür. `=` işareti olmayan bir anahtar asla bulunmaz. Yoksa boş string döner (yani "yok" ile "boş" aynı görünür).

#### `size_limit` (özel)
Verinin ilk baytlarına bakar: `POST ` ile başlıyorsa ve yol `kLargeRequestPaths` öneklerinden biriyle başlıyorsa `kMaxLargeRequestSize`, yoksa `kMaxRequestSize` döndürür. Not: `POST ` sonrasındaki ham veriye bakar, o da yol ile başlar.

#### `parse_head` (tanım)
1. `\r\n\r\n` arar. Yoksa: 16 KB'den fazla bayt geldiyse `TooLarge`, değilse `Incomplete`.
2. Başlığın kendisi 16 KB'den büyükse: `TooLarge`.
3. `request`'i sıfırlar, istek satırını ve başlıkları ayrıştırır (hata olursa `Invalid`).
4. Herhangi bir `Transfer-Encoding` başlığı `Unsupported` verir.
5. `Content-Length`, `std::from_chars` ile ayrıştırılır; anlamsız değer ya da sondaki fazladan karakterler `Invalid` verir.
Yorumu not edin: sunucu yavaş bir gövdenin her parçasında başlığı yeniden ayrıştırır, bu yüzden ucuz kalmalıdır.

#### `parse_request` (tanım)
`parse_head` çağırır, sonra `body_size` değerini sınırla karşılaştırır (başlık boyutu düşülerek, alttan taşmayı önlemek için `std::min` ile), sonra tüm gövdenin gelip gelmediğine bakar (gelmediyse `Incomplete`), sonra `request.body` değerini ayarlar ve `consumed = head + body` döndürür. `serve`, `run_blocking`, `open_socket` tarafından çağrılır.

### `backend/include/ansekai/http/response.hpp` — cevap tipi

#### `struct Response`
`status` (varsayılan 200), `content_type` (varsayılan `application/json`), `body`, `headers` (ek ad/değer çiftleri), `length` (isteğe bağlı; yalnızca bir akış rotası ayarlar, bu durumda gövde başlıktan sonra parçalar halinde gelir ve `Content-Length` bu sayıyı kullanır).

#### `error_response`
Verilen durumla JSON `{"error":"<code>"}` üretir. `code` programlar içindir ve boşluk içermez. Kod, kaçışsız (escape edilmeden) metne yerleştirilir; bu yüzden tırnak içeren metin asla verilmemelidir.

#### `redirect_response`
302 durumu ve bir `Location` başlığı (boş gövde, varsayılan content type). `auth/routes.cpp` içindeki Google giriş rotaları, `oauth/oauth.cpp` (onay sayfası yönlendirmeleri) ve `network/homes.cpp` (bir isteği oyunun ev (home) sunucusuna göndermek) tarafından kullanılır.

#### `busy_response`
`Retry-After: 1` ile 503 `busy`. Anlamı: sunucuda şu an yer yok, istek çalışmadı, istemci tekrar gönderebilir.

#### `struct Busy`
Bir istisna (`std::runtime_error`). Yer bulamayan işler fırlatır, örneğin bir parola özeti için boş yuva (slot) kalmadığında `auth/crypto.cpp`. `Router::handle` bunu yakalar ve `busy_response` cevabı verir.

#### `status_text`
Bir durumun neden ifadesi (reason phrase). Bilinenler: 200, 201, 302, 400, 401, 404, 405, 409, 431, 500, 501, 503. Başka her şey `"Unknown"` verir (yani 403, 429 vb. "Unknown" olarak gönderilir; istemciler bunu kabul eder ama tuhaf görünür).

#### `response_head`
`HTTP/1.1 <status> <text>`, `Content-Type`, `Content-Length` (`length` ayarlıysa o, yoksa gövde boyutu), `Connection: keep-alive|close`, sonra ek başlıklar, sonra boş bir satır üretir. Başlık değerlerinde satır sonu kontrolü yapılmaz; bu yüzden `\r\n` içeren kullanıcı girdisi bir başlığa asla konmamalıdır.

### `backend/src/http/response.cpp` — gerçeklemeler

`status_text`, `error_response`, `redirect_response`, `busy_response`, `response_head` tanımlarını içerir; yukarıda anlatıldığı gibidir. `busy_response` için bir yorum var: yüzlerce oyuncunun aynı anda başladığı bir lansmanda oyuncular hata görmek yerine bir saniye bekler.

### `backend/include/ansekai/http/router.hpp` — rotalar

#### `using Handler`
`std::function<Response(const Request &)>`.

#### `enum class RouteMode`
- `Inline`: ağ iş parçacığında çalışır, hiçbir şey için asla beklememelidir.
- `Blocking`: iş parçacığı havuzunda çalışır; veritabanını kullanabilir ya da parola özetleyebilir.
- `Stream`: havuzda açılır, sonra gövde ve cevap ağ iş parçacığında parça parça taşınır.

#### `struct Route`
`method`, `path`, `handler`, `mode`, `open` (bir `StreamOpen`, yalnızca akış rotaları için).

#### `class Router`
Rotalar sunucu başlamadan önce eklenir ve başladıktan sonra yalnızca okunur (kilit yok, bu yüzden sunucu hizmet verirken asla rota eklenmemelidir). Eşleşme method ve path üzerinde tam eşleşmedir: joker karakter yok, yol parametresi yok. Metotlar:
- `add(method, path, handler, mode = Inline)`
- `add_stream(method, path, open)`
- `find(request)` `const Route *` ya da null döndürür
- `handle(request)` tüm hattı çalıştırır ve her zaman bir `Response` döndürür
- `set_gate(fn)`, `gate(request)`: ilk kontrol; dolu bir optional cevabın kendisidir. Bloklamamalıdır (inline rotalar için ağ iş parçacığında da çalışır).
- `set_forward(fn)`: yalnızca blocking rotalar için; bir cevap döndürürse işleyici atlanır. `main.cpp` bunu ayarlar, böylece başka bir sunucuda yaşayan oyunların istekleri oraya gönderilir.

### `backend/src/http/router.cpp` — router kodu

#### `Router::add`
Verilen modla bir rota ekler.

#### `Router::add_stream`
`RouteMode::Stream`, boş bir işleyici ve `open` fonksiyonuyla bir rota ekler. Koddaki akış rotaları: `POST /api/storage/upload` ve `GET /api/storage/file` (`storage/routes.cpp` içinde), `GET /api/network/release/package` (`network/releases.cpp` içinde) ve `POST /api/worlds/upload` (`worlds/routes.cpp` içinde).

#### `Router::find`
Doğrusal tarama, ilk eşleşme kazanır. Maliyet rota sayısıyla artar (istek başına bir tarama; `serve` içinde iki kez çalışabilir).

#### `Router::handle`
Sıra: gate; rotayı bul; (blocking ise ve forward ayarlıysa) forward; işleyici. İstisnalar: `Busy` 503 busy olur; `unavailable()` olan `db::DatabaseError` 503 `database_unavailable` olur; diğer `DatabaseError` ve her `std::exception` stderr'e `METHOD PATH failed: what` yazar ve 500 `internal_error` verir. Rota yoksa: aynı yola sahip başka methodlu bir rota varsa 405 `method_not_allowed`; yoksa 404 `not_found`. Not: Bir Stream rotasının işleyicisi boştur, bu yüzden `handle` hiçbirine çağrılmamalıdır; `serve` bunları daha önce `open_stream` fonksiyonuna gönderir (boş bir `std::function` çağırmak `bad_function_call` fırlatır, bu da 500 olur). Ayrıca `std::exception` olmayan bir fırlatma yakalanmaz.

#### `Router::set_gate`, `Router::set_forward`, `Router::gate`
Ayarlayıcılar (setter) ve gate sorgusu. Gate ayarlı değilse `gate`, `nullopt` döndürür.

### `backend/include/ansekai/http/stream.hpp` — akış arayüzü

Belleğe sığmayan gövdeler ya da cevaplar için (nesne deposuna dosya yükleme, dosya indirme).

#### `class Exchange`
Tek bir akış isteği. Sunucu bunu loop iş parçacığında, her seferinde tek bir çağrı olarak çağırır.
- `write(bytes, done)`: gövdenin bir parçasını al; `done(false)` okumayı durdurur ve ardından `finish()` cevabı verir. Varsayılan gerçekleme (`stream.cpp` içinde) yalnızca `done(true)` çağırır, yani gövde almayan bir rota gövdeyi atar.
- `finish(answer)`: saf sanal (pure virtual). Gövde bitti, cevabı ver. `Response` içinde `length` varsa gövdesini `read()` sağlar.
- `read(piece)`: cevabın sonraki parçasını ver; boş parça başarısızlık demektir ve bağlantı kapanır. Varsayılan `piece({})` çağırır.

#### `struct StreamContext`
`tsunagi::Loop` ve `core::ThreadPool` referansları; böylece bir exchange havuza iş gönderebilir ve loop'a bir post ile geri dönebilir.

#### `using StreamOpen`
`std::function<std::expected<std::shared_ptr<Exchange>, Response>(const Request &, uint64_t body_size, StreamContext)>`. Havuzda yalnızca başlıkla çalışır. Bir `Response` döndürmek (unexpected tarafı) "hayır" demektir ve gövdenin hiçbir kısmı rota tarafından okunmaz.

### `backend/src/http/stream.cpp` — varsayılan davranış

#### `Exchange::write`
Varsayılan: `done(true)`. Parçayı atar.

#### `Exchange::read`
Varsayılan: `piece({})`. Başarısızlık bildirir; uzun cevabı olmayan bir rota buna asla ulaşmaz.

### `backend/include/ansekai/http/websocket.hpp` — WebSocket çerçeveleri

#### `kMaxSocketMessage`
16 KB. İstemcinin en büyük mesajı ve (bkz. `read_frame`) aynı zamanda tek bir çerçevenin en büyük yükü (payload).

#### `enum class Opcode`
`Continuation=0, Text=1, Binary=2, Close=8, Ping=9, Pong=10`.

#### `enum class FrameStatus`
`Done`, `Incomplete`, `Invalid` (kuralları bozuyor ya da çok büyük; bağlantı gitmeli).

#### `struct Frame`
`opcode`, `last` (FIN biti), `payload` (maskesi zaten kaldırılmış), `consumed` (girdide kullanılan bayt sayısı).

#### `socket_accept_key`, `read_frame`, `make_frame`
Burada bildirilir (declared); aşağıda açıklanır.

### `backend/src/http/websocket.cpp` — WebSocket kodu

SHA1 ve base64 için OpenSSL kullanır.

#### Sabitler
`kSocketGuid` (RFC 6455'in sabit GUID'i), `kMaskSize` 4, `kMaxControl` 125 (en büyük kontrol çerçevesi yükü), `kLastBit` 0x80, `kReservedBits` 0x70, `kOpcodeBits` 0x0f, `kMaskBit` 0x80, `kSizeBits` 0x7f, `kSize16` 126, `kSize64` 127.

#### `byte_at` (özel)
Bir baytı `uint8_t` olarak okur.

#### `known_opcode` (özel)
0, 1, 2, 8, 9, 10 için true.

#### `socket_accept_key`
İstemcinin `Sec-WebSocket-Key` değerini alır, GUID'i ekler, SHA1 uygular, sonra base64 (`EVP_EncodeBlock`). `Sec-WebSocket-Accept` başlığı için metni döndürür. Örnek: sunucunun yükseltme (upgrade) isteğini anladığını kanıtlama yoludur.

#### `read_frame`
`data` başından bir çerçeve okur. En az 2 bayt gerekir. Reddeder (Invalid): ayrılmış bitler (reserved bits) ayarlıysa, istemci çerçevesi maskelenmemişse (yorum: bir istemci her çerçeveyi maskelemelidir, yoksa yoldaki bir proxy kandırılabilir), bilinmeyen opcode. Uzunluğu okur (7 bit, 126 ise 16 bit, 127 ise 64 bit). Boyut `kMaxSocketMessage` üstündeyse ya da bir kontrol çerçevesinin boyutu 125 üstündeyse veya parçalıysa (fragmented) da Invalid. Başlık + 4 maske baytı + yük tamamen gelene kadar Incomplete. Sonra yükü kopyalar ve maskesini kaldırır (`mask[i % 4]` ile XOR). Uç durum: boyut kontrolü yükü beklemeden önce yapılır, bu yüzden devasa bir iddia edilen uzunluk erken reddedilir ve bunun için hiç bellek ayrılmaz. Devam (continuation) çerçevelerinin anlamlı olup olmadığını kontrol etmediğine dikkat edin; bunu sunucu yapar (`serve_socket`).

#### `make_frame`
Sunucudan istemciye bir çerçeve üretir: FIN ayarlı, maskesiz. 126'dan küçük uzunluk 1 bayt, 65535'e kadar 126 + 2 bayt, daha fazlası 127 + 8 bayt kullanır. Yükü ekler. `send_socket` ve `close_socket` tarafından kullanılır.

### `backend/include/ansekai/http/server.hpp` — sunucu

#### `struct ServerOptions`
Ayarlar tablosuna bakın. Düz HTTP için `address`/`port`, TLS portu için `tls_*`, `workers`, `blocking_threads`, `blocking_queue`.

#### `struct Sockets`
WebSocket istemcilerine hizmet edenler. Aksi söylenmedikçe her fonksiyon iş parçacığı havuzunda çalışır:
- `accept(request, game_id)`: bir yükseltmeyi cevaplar. `game_id` doldurulmuş Status 0 evet demektir; başka her şey HTTP olarak geri gönderilen reddir.
- `message(game_id, ip, channel, message, binary)`: bir mesajı çalıştırır ve geri gönderilecek şeyi döndürür (boş, hiçbir şey demektir). Binary bir mesaj bir odaya aittir; ilk baytı >= 0x80 olan bir cevap da binary olarak geri gönderilir.
- `closed(game_id)` (isteğe bağlı): bu oyunun soketleri şimdi kapanmalı mı, örneğin oyun silindikten sonra. Worker'lar bunu birkaç saniyede bir kontrol eder.
- `file(head, peer, secure, context, body_size)` (isteğe bağlı): `/api/socket/file` adresindeki dosya soketi. İlk mesaj başlıktır, sonra baytlar bir HTTP gövdesi gibi gelir. `body_size` yükleme boyutuna ayarlanır; bir cevap döndürmek hayır demektir.
- `accept_quick(request, game_id)` (isteğe bağlı): iş parçacığı gerektirmeyen bir yükseltme (örneğin bellekte kontrol edilen bir oda bileti). Ağ iş parçacığında çalışır; boş optional havuza gönderir.
- `quick(game_id, message, binary)` (isteğe bağlı): iş parçacığı gerektirmeyen bir mesaj (oda girdisi). Ağ iş parçacığında çalışır ve asla beklememelidir. Boş optional havuza gönder demektir; dolu boş bir string, hiçbir şey geri gitmez demektir.
- `refuse(game_id, message, binary)` (isteğe bağlı): havuzda yer olmadığında verilen cevap: bir çağrı için busy, bir girdi, pong ya da ack için hiçbir şey. Bağlantı kalır.

#### `peer_address`
Bir soket fd'sinin karşı tarafının adres metni; bilinmiyorsa boş.

#### `struct Counts`, `take_counts`
Son çağrıdan beri havuzda çalışan isteklerin `requests` (istek sayısı), `failed` (5xx), `slow` (bir saniyeden uzun) değerleri. `take_counts` bunları sıfırlar (atomik değişim). Uyarılar için `site/alerts.cpp` tarafından çağrılır.

#### `set_frontend_secret`, `from_frontend`, `visitor`
Aşağıdaki kod bölümüne bakın.

#### `class Server`
`Server(options)`, `router()`, `set_sockets(sockets)`, `run()`. Özel: `work()`, `options_`, `router_`, `sockets_`, `blocking_`, `tls_`. Router ve sockets `run()` öncesinde hazır olmalıdır.

### `backend/src/http/server.cpp` — motor

En uzun dosya. Neredeyse tamamı, bir `Worker &` ve bir bağlantı `id` alan, anonim bir isim alanındaki özel fonksiyonlardır. Hatırlanacak kural: **buradaki her şey worker'ın kendi loop iş parçacığında çalışır**. Havuz yalnızca hesaplar, sonra geri dönmek için `worker.loop.post(...)` çağırır. Bağlantıyı düşürebilecek her çağrıdan sonra kod, ona yeniden dokunmadan önce `worker.connections.contains(id)` kontrolü yapar.

#### Sabitler
Aşağıdaki tabloya bakın. Kısaca: `kEntries` (loop kuyruk boyutu), `kMaxWorkers`, `kMaxPending`, akış hızlandırma (pacing) sabitleri (`kStreamPiece`, `kStreamPause`, `kStreamResume`, `kStreamHighWater`, `kStreamLowWater`, `kMaxStreamPending`), `kMaxDiscard`, `kSlowRequest`, soket yolları ve zaman aşımları `kSocketSweep`, `kIdleSweep`, `kRequestTime`, `kIdleTime`, `kDrainTime`, `kUploadQuiet`.

#### `counted_requests`, `counted_failed`, `counted_slow`
Uyarılar için atomik sayaçlar. Yalnızca havuzdaki blocking istekler bunları günceller. `take_counts` tarafından okunur ve sıfırlanır.

#### `struct Connection`
Bir istemci. Ana alanlar:
- `stream` (Tsunagi TCP akışı), `peer` (adres), `tls` (düz portta null).
- `pending`: bir isteğin kalanını bekleyen baytlar.
- `closing`: son cevap gidiyor, sonraki baytların anlamı yok.
- `busy`: bu bağlantı için bir şey çalışıyor (blocking istek, yükseltme kontrolü, soket mesajı); cevapları sırada tutar.
- `game_id`, `message`, `binary`, `channel`: WebSocket durumu. `message`, henüz tam olmayan bir mesajın çerçevelerini tutar. `channel` (`realtime::hub()` içinden) yalnızca bir WebSocket için null değildir; `serve` modu anlamak için bunu kullanır.
- `exchange`, `body_left`, `answer_left`, `feeding`, `answering`, `stream_keep_alive`: akış durumu.
- `draining`: reddedilen bir gövde atılıyor, sonra kapanış.
- `file_socket`, `file_head`, `file_skip`, `file_answered`, `file_in`: dosya soketi durumu.
- boşta tarama (idle sweep) için kullanılan zaman noktaları `opened`, `heard`, `waiting_since`, `changed`.
- `head_scanned`, `request_size`: yavaş istemciler CPU'ya mal olmasın diye önbellekler (bkz. `serve`).
- `spoke`: ilk bir istek geldi; ondan önce zaman sınırı açılıştan itibaren sayılır.

#### `struct Worker`
Bir ağ iş parçacığının her şeyi: `Loop`, router, havuz, sockets (referanslar), `connections` haritası, `next_id` ve `quiet_until` ("bellek dolu" log satırı en fazla saniyede bir görünsün diye).

#### `drop`
Bir bağlantıyı siler ve bir istek yoldayken cevapsız kaldıysa (closing değil, draining değil, zaten cevaplamıyor), ya da `always` true ise ve bir saniyelik sessizlik süresi geçtiyse bir neden loglar. `Connection` silinince soket kapanır. Bir bağlantının gitmesi gereken her yerde çağrılır. Uç durum: istemci yalnızca kapanışı görür, bu yüzden nedenin göründüğü tek yer logdur.

#### `send_raw`
Loop'tan bir yazma tamponu ayırır (paylaşılan bir yazma belleği havuzu), baytları kopyalar ve yazmayı kuyruğa alır. Bellek doluysa bağlantı düşürülür ve false döner. Tsunagi memcpy kullandığı için boş view'ları atlar. false döndürmek = bağlantı gitti.

#### `send_bytes`
Düz: `send_raw`. TLS ile: `tls->write(bytes)` sonra `tls->output()` gönderilir. TLS başarısız olursa (drop) ya da ham gönderim başarısız olursa false.

#### `pace`
Yüklemeler için geri basınç (back-pressure). Bağlantı akış yapıyorsa (exchange, dosya soketi, kalan gövde ya da draining) ve bekleyen baytlar (`pending` + `file_in`) `kStreamPause` değerini aşarsa okumayı duraklatır, böylece TCP karşı tarafı yavaşlatır. Bekleyen miktar `kStreamResume` altına düştüğünde (ya da hiçbir şey akmıyorsa) devam eder. Bayt geldikten sonra ve exchange çağrılarından sonra çağrılır.

#### `respond`
Tam bir cevap gönderir ve keep-alive değilse kapatır. Önce `stream.writable()` kontrol eder: art arda istek gönderip cevap okumayan bir istemci paylaşılan yazma belleğini doldurur, bu yüzden düşürülür. TLS ile başlık ve gövde oturuma yazılır, kapanırken `close_notify` kuyruğa alınır ve çıktı gönderilir. Sonra keep-alive yoksa: `closing = true` ve `shutdown`; geri çağrısı (callback) bağlantıyı siler. Hemen her şey tarafından çağrılır.

#### `lane_of`
Bir istek için havuz şeridini seçer: başlık varsa `key:<X-Ansekai-Key>` (bir oyun istemcisi; bir oyun bir şerit), yoksa `visitor:<address>`. Tek bir oyundan ya da adresten gelen sel kendi arkasında bekler, diğerleri devam eder. (Havuzun şerit mantığı bu modülde değil, `core::ThreadPool` içindedir.) Not: key başlığı burada doğrulanmaz; bir istemci şeritlere yayılmak için anahtar uydurabilir. (Havuzun bunu sınırlayıp sınırlamadığı belirsiz.)

#### `run_blocking`
Bağlantıyı `busy` işaretler, istek baytlarını kopyalar (iş çalışırken pending değişir) ve şeritte havuza bir iş gönderir. İş isteği yeniden ayrıştırır, `secure` ve `peer` değerlerini ayarlar (`visitor` üzerinden), `router.handle` çalıştırır, sonra sayaçları ve metrikleri (`metrics::request`) günceller, bir saniyeden uzun sürdüyse "slow request" loglar (bir iş parçacığı için ne kadar beklediğini ve ne kadar çalıştığını söyleyerek) ve geri post eder. Loop'ta `busy` temizlenir, `respond` çağrılır ve keep-alive ise tekrar `serve` çağrılır (daha fazla boru hattındaki istek bekliyor olabilir). İstemci bu arada ayrıldıysa hiçbir şey olmaz. Havuz reddederse (`submit` false) istemci `busy_response` alır ve bağlantı kapanır.

#### `end_stream`
Bir akış exchange'ini bitirir: exchange durumunu sıfırlar, `pace`, sonra kapatır (TLS ile close_notify) ya da bir sonraki isteğe `serve` ile geçer.

#### `drain_body`
Reddedilen bir gövde için: `body_left` kadar bekleyen baytı atar; hepsi okunduğunda `end_stream(..., false)` (kapat) ile biter. Neden: proxy'ler hâlâ gövde gönderirken bağlantı altlarından kapanırsa bozulur.

#### `pull_answer`
Bir exchange'in cevabını parçalar halinde gönderir. `answering` değilse ya da `feeding` ise hiçbir şey yapmaz. `answer_left` 0 olunca `end_stream`. Akış yazılabilir değilse döner ve `on_drain` geri çağrısını bekler. Aksi halde `exchange->read` ister; boş bir parça ya da kalandan büyük bir parça bağlantıyı siler (uzunluk zaten başlıktadır, bu yüzden kısa bir cevap ancak bağlantıyla bitebilir). Değilse parçayı gönderir ve yığın (stack) büyümesin diye sonraki çekmeyi `loop.next_tick` ile planlar.

#### `send_answer`
Bir exchange'in son `Response` değerini verir. `length` yoksa: normal bir `respond`, keep-alive ise sonra `serve`. `length` varsa: başlığı gönderir, `answer_left` ve `answering` ayarlar, `pull_answer` başlatır. Keep-alive yalnızca gövde tamamen okunduysa (`body_left == 0`) korunur.

#### `pump_stream`
Exchange'i besler. Gövde baytı kaldıysa ve bir kısmı bekliyorsa, en fazla `kStreamPiece` alır ve `exchange->write` çağırır. Geri çağrısında: `more` false ise ve gövde baytı hâlâ kalmışsa (`body_left > 0`) ve kalan en fazla `kMaxDiscard` ise hemen `finish` çağırır, bu cevabı gönderir (kapatarak) ve gövdenin kalanını boşaltır (drain) ki istemci cevabı duysun; kalan daha büyükse (ya da zaten sıfırsa) bağlantı cevaptan sonra kapanır (`stream_keep_alive = false`, pending temizlenir). Aksi halde yine pompalar. Gövde tamamlandığında `exchange->finish` çağırır, sonra `send_answer`.

#### `open_stream`
Bir Stream rotası için. Busy işaretler, `body_left` ayarlar ve havuza gönderir: başlığı yeniden ayrıştırır, gate'i çalıştırır (bir ret unexpected tarafı olur), sonra `route.open(...)` fonksiyonunu try/catch içinde çalıştırır (istisna loglar ve 500 verir). Loop'a dönüldüğünde: reddedildiyse ve gövde yeterince küçükse, reddi gönderir ve gövdeyi boşaltır (`draining`, zamanlayıcı için `changed` ayarlanır). Reddedildiyse ve gövde kalmadıysa cevap verir ve `serve` ile devam eder (keep-alive yalnızca istemci istediyse ve gövde tamamen okunduysa korunur). Reddedildiyse ve gövde `kMaxDiscard` değerinden büyükse cevap gönderilir ve bağlantı kapanır. Kabul edildiyse exchange'i saklar, yazma sınırlarını (`kStreamHighWater`, `kStreamLowWater`) ayarlar, `on_drain` fonksiyonunu `pull_answer`'a kaydeder ve `pump_stream` çağırır. Havuz doluysa: busy cevabı ve kapanış. Not: rota referansı havuz işi tarafından yakalanır; rotalar başlangıçtan sonra asla değişmez, bu yüzden geçerli kalır.

#### `send_socket`
Tek bir WebSocket çerçevesi gönderir. Okumayan bir karşı taraf (`!writable()`) silinir. Sunucudan istemciye her mesaj için kullanılır.

#### `wants_socket`
`Sec-WebSocket-Key` başlığı olan `GET /api/socket` için true.

#### `finish_socket`
Yükseltme kararı verildiğinde çağrılır (loop'ta). `busy` temizler. Bir ret (`refused.status != 0`) HTTP olarak gönderilir ve bağlantı kapanır. Bir evet, `peer` (visitor), `game_id` ayarlar ve geri çağrısı mesajları loop'a post edip çerçeve olarak gönderen bir `realtime::hub().channel(game_id, ...)` aboneliği oluşturur. Sonra `Sec-WebSocket-Accept` ile `101 Switching Protocols` cevabını gönderir. `later` true ise çerçeveler sonraki loop turunda okunur (çağıran yine de yükseltme baytlarını `pending` içinden kaldırmalıdır).

#### `open_socket`
Bir WebSocket başlatır. Önce ağ iş parçacığında `sockets.accept_quick` dener (yalnızca sürüm başlığı `13` ise); karar verirse `finish_socket` fonksiyonunu `later = true` ile çağırır. Aksi halde havuza gönderir; havuz `sockets.accept` çalıştırır (sürüm `13` değilse 400 `bad_request`) ve `finish_socket` post eder. Havuz doluysa: busy ve kapanış.

#### `run_socket_message`
Tam bir mesajı havuzda çalıştırır (`sockets.message`), bu sırada `busy` true olur, böylece bir istemcinin mesajları teker teker çalışır. Cevap geri post edilir; ilk baytı >= 0x80 ise binary, değilse text olarak gönderilir. Havuz doluysa saniyede bir loglar ve busy/boş bir cevap göndermek için `sockets.refuse` kullanır; bağlantı kalır (eski sürümler yüzlerce oyuncuyu aynı anda düşürüyordu).

#### `close_socket`
Bir Close çerçevesi gönderir, `closing` ayarlar, kapatır (shutdown), bitince siler.

#### `wants_file_socket`
Anahtarlı `GET /api/socket/file` için true.

#### `file_answer`
Bir dosya soketi alışverişinin sonu. Tek bir metin mesajı gönderir: JSON `{"status", "headers", "body"}` (indirmeler için ayrıca `"length"`). Yalnızca `ETag`, `Content-Range` ve `Content-Type` başlıkları kopyalanır. Gövde JSON olarak ayrıştırılır; JSON değilse null olur. Uzun gövde yoksa kapanır (ya da istemci hâlâ bayt gönderiyorsa `file_answered` ve `file_skip` işaretlenir, böylece geri kalan önce çöpe okunur). Uzun gövde varsa `answering` ayarlar ve `serve_file_socket` başlatır.

#### `pull_file`
`pull_answer` gibi ama bir dosya soketi için: her parça bir binary çerçevede gider. Sonunda: `close_socket`.

#### `pump_file`
Dosya soketleri için `pump_stream` gibi: `file_in` baytlarını exchange'e parçalar halinde verir, sonra `finish`. Exchange daha fazla bayt reddettiğinde (`more` false) `file_skip` ayarlar ve cevap nedenini söyler. Bir parçadan sonra, duraklatılmış okumanın arkasında bekleyen çerçeveleri işlemeye devam eder.

#### `open_file`
Başlığı alır (ilk mesajın metni), havuzda `sockets.file(...)` çalıştırır, sonra loop'ta exchange'i ve `body_left` değerini saklar, sınırları ve `on_drain` ayarlar ve `serve_file_socket` çağırır. Reddedilirse `file_answer` ile cevap verir. Havuz doluysa: busy cevabı.

#### `serve_file_socket`
Çerçeveleri okur. Kurallar: Close kapatır; Ping, Pong ile cevaplanır; ilk mesaj `kMaxSocketMessage` boyutuna kadar tek bir metin mesajı olmalıdır (parçalara izin var) ve `open_file` başlatır; bundan sonra yalnızca binary mesajlar gelir, toplamda asla `body_left` değerinden fazla değil (aksi halde bağlantı silinir). Binary baytlar, atlama (skip) yoksa `file_in` içine girer. Sonunda tüketilen pending'i siler, `pace` çağırır ve pompalar ya da çeker.

#### `serve_socket`
Normal WebSocket döngüsü. `busy` iken durur. Close/Ping/Pong işleme. Veri çerçeveleri: yeni bir mesaj başka birinin içinde başlayamaz (`first != message.empty()` bozuk demektir, sil) ve mesaj `kMaxSocketMessage` değerini aşamaz. Son çerçeve geldiğinde: önce `sockets.quick` (bu iş parçacığında); bir değer döndürürse mesaj tamamdır (ve boş olmayan bir cevap gönderilir); aksi halde `run_socket_message` onu havuza gönderir.

#### `serve`
Bir bağlantının baytları için ana yönlendirici. Bir WebSocket ise (`channel`) `serve_socket` fonksiyonuna gider; bir dosya soketi `serve_file_socket` fonksiyonuna gider. Aksi halde `busy` değilken `pending` içindeki tam istekler üzerinde döner:
- Optimizasyon 1: `request_size`, başlığı okunmuş bir isteğin boyutunu hatırlar, böylece yavaş bir gövde her parça için yeniden ayrıştırma yapmaz.
- Optimizasyon 2: `head_scanned`, `\r\n\r\n` aramasının ne kadar ilerlediğini hatırlar, böylece bayt bayt gelen bir başlık karesel (quadratic) CPU'ya mal olmaz.
- Stream rotası: `open_stream` ve döngüyü durdur.
- Ayrıştırma hataları: çok büyük için 431, desteklenmeyen için 501, diğerleri 400 (üçü de aynı JSON kodunu `bad_request` taşır) ve kapanış (baytların geri kalanına güvenilemez).
- Dosya soketi yükseltmesi (`sockets.file` ayarlıysa): sürüm `13` olmalı, sonra 101 gönderir ve mod değiştirir.
- WebSocket yükseltmesi (`sockets.accept` ayarlıysa): `open_socket`.
- Blocking rota: `run_blocking`.
- Yoksa inline: `router.handle`, metrikler, `respond`.
Döngüden sonra işlenen baytları siler ve tarama önbelleklerini sıfırlar.
Dikkat: `done` yalnızca bir istek başlatıldıktan sonra ilerler; bir blocking isteğin arkasındaki boru hattındaki istekler, cevaptan sonraki `serve` çağrısını bekler.

#### `frontend_secret`, `set_frontend_secret`
Dosya düzeyinde bir string. `main.cpp`, sunucu başlamadan önce bir kez `set_frontend_secret(config.frontend_secret)` çağırır (sonradan değiştirmek iş parçacığı güvenli değildir). Sır, bu makinedeki Caddy'nin (öndeki ters proxy, reverse proxy), panelin ve dokümantasyon sitesinin `X-Ansekai-Frontend` başlığında gönderdiği değerdir (install.sh bunu oluşturur). Boşsa kimseye güvenilmez.

#### `from_frontend`
Yalnızca peer yerel ise (`127.*`, `::1`, `::ffff:127.*`), sır ayarlıysa ve başlık sabit zamanlı bir karşılaştırmayla (`CRYPTO_memcmp`, uzunlukların eşitliği kontrol edildikten sonra) sırra eşitse true. Adres tek başına asla yeterli değildir, çünkü bu makinedeki bir proxy ziyaretçilerinin başlıklarını iletir.

#### `visitor`
İstek `from_frontend` ise `X-Ansekai-Client` başlığını, değilse bağlantının adresini döndürür. Böylece sınırlar ve adres listeleri proxy'yi değil, proxy'nin arkasındaki her oyuncuyu görür.

#### `take_counts`, `peer_address`
Yukarıdaki gibi. `peer_address`, `getpeername` ve Tsunagi'nin `Address::ip()` fonksiyonunu kullanır.

#### `Server::Server`
Seçenekleri saklar; havuzu `blocking_threads`, `blocking_queue` ve üçüncü bir argüman olan `max(queue/4, 1)` ile oluşturur (`core::ThreadPool` içindeki `lane_limit`: bir şerit bekleyen kuyruğun en fazla bu kadarını alabilir). Bir sertifika yolu ayarlıysa `tls::Context(cert, key)` oluşturur; bozuk dosyalarda fırlatabilir.

#### `Server::router`, `Server::set_sockets`
Erişimci (accessor) ve ayarlayıcı.

#### `Server::run`
Worker sayısını belirler: `options.workers`, ya da 0 ise `hardware_concurrency()/2`, 1..`kMaxWorkers` (16) aralığına sıkıştırılır. Her worker için `work()` çalıştıran bir `std::jthread` başlatır; `std::system_error` loglanır. `jthread` vektörü `run` sonunda yok edilir ve bu onları bekler (join), yani `run()` worker'lar bitene kadar bloklar (normalde asla).

#### `Server::work`
`kEntries` girişli bir `tsunagi::Loop` ve bir `Worker` oluşturur. `accept` lambda'sını tanımlar: `Connection` oluşturur, TLS bağlar, `on_recv` kaydeder. `on_recv` içinde: kapanmış ya da başarısız bir okuma bağlantıyı düşürür; `closing` iken baytları yok sayar; `heard` günceller; TLS'i besler (ve el sıkışma çıktısını gönderir; başarısızlık düşürür); pending boyutunu uygular (`kMaxPending`, akış için `kMaxStreamPending`); sonra duruma göre dağıtır: dosya soketi, exchange (`pump_stream`), draining (`drain_body`) ya da busy değilse `serve`. Sonra düz dinleyiciyi ve `tls_` varsa TLS dinleyicisini açar, ikisi de `PortMode::Shared` ile. İki zamanlayıcı:
- `sweep` (her `kSocketSweep`, yalnızca `sockets.closed` ayarlıysa): durmuş oyunların WebSocket'lerini kapatır.
- `idle` (her `kIdleSweep`): çok uzun boşaltan bağlantıları (`kDrainTime`), `kRequestTime` içinde başlık göndermemiş ya da `kUploadQuiet` süresince yüklemeyi durdurmuş dosya soketlerini, `kRequestTime` içinde hiç konuşmamış bağlantıları, `kIdleTime` boyunca sessiz bağlantıları ve `kRequestTime` süresinden uzun yarım bir istek tutan bağlantıları kapatır. WebSocket'ler, akışlar ve çalışan istekler atlanır (kendi sınırları vardır).
Son olarak `loop.run()`.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxRequestSize` | 16 KB | En büyük normal istek; her yerdeki en büyük başlık |
| `kMaxLargeRequestSize` | 640 KB | `kLargeRequestPaths` yollarına POST için sınır |
| `kMaxSocketMessage` | 16 KB | En büyük WebSocket mesajı ve çerçevesi |
| `kMaxControl` | 125 | En büyük kontrol çerçevesi yükü |
| `ServerOptions.address` / `port` | `127.0.0.1` / 4000 | Düz dinleyici (frontend'in arkasında) |
| `ServerOptions.tls_address` / `tls_port` | `127.0.0.1` / 4443 | TLS dinleyicisi, yalnızca `tls_certificate` ayarlıysa açık (yorum: oyun istemcileri bu porta dışarıdan ulaşır, bu yüzden main herkese açık bir adres ayarlar) |
| `ServerOptions.workers` | 0 | 0 = `hardware_concurrency()` değerinin yarısı, 1..16 aralığına sıkıştırılır (`server.hpp` içindeki yorum "her fiziksel çekirdek için bir" der, ama `Server::run` donanım iş parçacıklarının yarısını kullanır) |
| `ServerOptions.blocking_threads` | 8 | Havuz iş parçacıkları (veritabanı, özetleme) |
| `ServerOptions.blocking_queue` | 256 | Bekleyen blocking istekler; sonrakiler 503 alır |
| `kEntries` | 256 | Worker başına Tsunagi loop kuyruk girişleri |
| `kMaxWorkers` | 16 | Worker sayısı üst sınırı |
| `kMaxPending` | 2 x 640 KB | Bir istek çalışırken izin verilen bekleyen bayt |
| `kMaxStreamPending` | 16 MB | Akışlar ve dosya soketleri için izin verilen bekleyen bayt |
| `kStreamPiece` | 1 MB | Bir exchange'e tek seferde verilen en fazla bayt |
| `kStreamPause` / `kStreamResume` | 2 MB / 512 KB | Okuma üstünde duraklar, altında devam eder |
| `kStreamHighWater` / `kStreamLowWater` | 1 MB / 256 KB | Cevaplar için yazma sınırları |
| `kMaxDiscard` | 256 MB | Reddedilen bir gövde bu kadarına kadar çöpe okunur |
| `kSlowRequest` | 1 s | Bunun üstündeki blocking istek loglanır ve yavaş sayılır |
| `kSocketPath` / `kFileSocketPath` | `/api/socket`, `/api/socket/file` | WebSocket uç noktaları |
| `kSocketVersion` | "13" | Kabul edilen tek WebSocket sürümü |
| `kSocketSweep` | 2 s | Soketleri kapanması gereken oyunların kontrolü |
| `kIdleSweep` | 5 s | Boşta zamanlayıcısı periyodu |
| `kRequestTime` | 30 s | Başlamış bir istek bu süreye kadar tam olmalı |
| `kIdleTime` | 5 dk | Keep-alive boşta sınırı (Caddy'nin 2 dakikasının üstünde) |
| `kDrainTime` | 2 dk | Reddedilen bir gövdeyi okumak için en fazla süre |
| `kUploadQuiet` | 60 s | Bu kadar süre sessiz kalan bir dosya soketi yüklemesi düşürülür |

## Dikkat edilmesi gerekenler

- `Request` içindeki her şey girdi baytlarına işaret eden bir `string_view`'dır. `run_blocking` bu yüzden baytları bir `shared_ptr<string>` içine kopyalar; yeni bir asenkron yol eklerseniz aynı şekilde kopyalayın.
- Havuz işi `worker.loop.post` üzerinden geri dönmelidir, havuzdan asla `worker.connections` yapısına dokunmayın. Her send/respond sonrasında `worker.connections.contains(id)` kontrolünü yeniden yapın; bağlantı gitmiş olabilir.
- `connection.busy` cevap sırasını korur. Temizlemeyi unutursanız bağlantı takılır; çok erken temizlerseniz boru hattındaki cevaplar karışır.
- Rotalar kilitli değildir: `run()` öncesinde ekleyin. `set_gate` bloklamamalıdır. Bekleyen bir `Inline` işleyici, o worker'ın her bağlantısını dondurur.
- Bir `Stream` rotasının `handler` değeri yoktur. Ona yalnızca `serve` ulaşabilir (`open_stream` üzerinden).
- `Router::handle` yalnızca `std::exception` yakalar. `Busy` ve `DatabaseError::unavailable()` 503 verir (yeniden denenebilir); diğer hatalar 500 ve bir stderr satırı verir.
- `error_response` ve `response_head` kaçış (escape) yapmaz. Bir kod ya da başlık değerine asla kullanıcı metni koymayın.
- Yalnızca listelenen `kLargeRequestPaths` büyük gövde kabul eder, o da yalnızca POST'ta. Büyük gövdeli yeni bir rota orada bir girdi gerektirir (önek eşleşmesi), yoksa 431 alır.
- Chunked gövdeler (`Transfer-Encoding`) desteklenmez: 501.
- `X-Ansekai-Client` / `X-Ansekai-Frontend` güven kuralı: `from_frontend` söylemedikçe istemci adresi başlığına asla güvenmeyin.
- İstemcilerden gelen WebSocket çerçeveleri maskeli olmalıdır; parçalı kontrol çerçeveleri ve büyük kontrol çerçeveleri reddedilir.
- Reddedilen yarı açık bir yükleme, proxy'ler bozulmasın diye çöpe okunur (256 MB'a kadar); bu bant genişliğine mal olur ve `kDrainTime` ile sınırlıdır.
- `status_text`, listesinde olmayan durumlar için (örneğin 403, 429) "Unknown" döndürür.
- Uyarı sayaçları yalnızca blocking istekleri sayar (inline istekler yalnızca `metrics::request` besler).

## Nasıl değiştirilir

1. **Normal bir rota ekleme.** Özelliğin sahibi olan modülde (örneğin `src/<module>/routes.cpp`), `server.router().add("POST", "/api/...", handler, RouteMode::Blocking)` çağırın. Veritabanına dokunuyorsa ya da özetleme yapıyorsa `Blocking` kullanın; `Inline` yalnızca sadece bellekte yapılan iş için. Hatalar için `error_response(status, "code")` döndürün. `src/http` içinde değişiklik gerekmez.
2. **Daha büyük bir gövdeye izin verme.** Yol önekini `request.hpp` içindeki `kLargeRequestPaths` dizisine ekleyin ve dizi boyutunu artırın (`std::array<..., 8>` içindeki `8`). Sınır `kMaxLargeRequestSize` değeridir (`server.cpp` içindeki `kMaxPending` değerinin onunla birlikte büyüdüğünü kontrol edin). İşleyiciniz yine de kendi daha küçük sınırını kontrol etmelidir.
3. **Akış rotası ekleme (büyük yükleme ya da indirme).** `Exchange` sınıfından türeyen bir sınıf yazın (gövde alıyorsanız `write`, `finish` ve cevabın bir `length` değeri varsa `read` üzerine yazın), sonra `storage/routes.cpp` gibi `router.add_stream(method, path, open)` ile kaydedin. `open` havuzda çalışır; reddetmek için bir `Response` döndürün. Yavaş işi `blocking` üzerinde yapmak ve `loop.post` ile loop'a dönmek için `StreamContext` kullanın.
4. **Bir durum kodu metni ekleme.** `response.cpp` içindeki `status_text` fonksiyonuna bir `case` ekleyin.
5. **Bir sınırı ya da zaman aşımını değiştirme.** `server.cpp` başındaki sabitleri (zaman aşımları, akış hızlandırma) ya da `server.hpp` içindeki `ServerOptions` varsayılanlarını düzenleyin. Havuz boyutu ve kuyruk `ServerOptions`'tan gelir ve `main.cpp` tarafından config'ten doldurulur.
6. **WebSocket'lerin ne yaptığını değiştirme.** `server.cpp` dosyasını düzenlemeyin; `main.cpp` içindeki `Sockets` fonksiyonlarını doldurun (`server.set_sockets({...})`). `serve_socket` fonksiyonunu yalnızca çerçeveleme kurallarını değiştirmek için düzenleyin.
