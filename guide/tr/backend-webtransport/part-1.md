# backend-webtransport — bölüm 1: WebTransport / QUIC sunucusu

## Bu bölüm nedir

Ansekai bir oyun backend'idir. Bir oyunun odaları vardır (oda = oyuncuların katıldığı, çalışan bir maç) ve oyuncular odayla bir aktarım yolu (transport) üzerinden konuşur. Bu modül bir aktarım yolu daha ekler: **WebTransport**. WebTransport, QUIC üzerinde çalışan HTTP/3'tür; QUIC de UDP üzerinde çalışır. Tarayıcı bunu kullanabilir; böylece tarayıcı oyunu, yerel (native) bir oyunun TCP ve UDP ile elde ettiği "güvenilir akış + kayıplı datagram" karışımını elde eder.

Modül iki dosyadan oluşur: genel başlık dosyası `server.hpp` ve gerçekleştirme dosyası `server.cpp`. Üç kütüphane kullanır: **ngtcp2** (QUIC protokolü), **nghttp3** (QUIC üzerinde HTTP/3) ve **OpenSSL** (TLS 1.3). UDP soketi ve olay döngüsü (event loop) **Tsunagi**'den gelir (projenin io_uring ağ motoru). Sunucu tek iş parçacığında (thread) ve tek bir Tsunagi döngüsüyle çalışır. Veritabanı gerektiren işler kendi iş parçacığı havuzuna (thread pool) gider ve `loop->post` ile döngüye geri döner.

Aynı sunucu sınıfı üç iş yapar; hangisi olduğu seçeneklerle ve istemcinin TLS el sıkışması (handshake) sırasında sunduğu ALPN adıyla belirlenir:

1. **Oda oturumları** (yol `/api/rooms/webtransport`): tarayıcıdaki bir oyuncu bir bilet (ticket) ile odaya katılır. Durum (state), ping ve senkronize nesneler datagram olarak gider (kaybolabilirler); geri kalan her şey tek bir çift yönlü (bidirectional) akıştan gider.
2. **Modül oturumları** (yol `/api/webtransport`): WebSocket `/api/socket`'in oyun modülleri için yaptığının aynısı. İstemci çağrı gönderir, sunucu bunları havuzda tek tek çalıştırır ve cevabı akıştan verir. Realtime Database değişiklikleri de buraya metin olarak gelir. Bu türden bir oturum, kendi akışlarında dosya yükleme/indirme de taşıyabilir.
3. **Üye çağrıları** (ALPN `ansekai-peer/2`): aynı filonun (fleet) diğer sunucuları ("üyeler", node'lar) bu sunucuyu düz QUIC üzerinden çağırır. Bir çağrı = bir bütün akış; cevap aynı akışta geri döner. Bu, `rooms = false` ve `peers` içinde bir router ile kullanılır.

Aşağıda kullanılan sözcükler: **main** ve **node** filonun sunucu rolleridir. Burada **oturum** (session) bir WebTransport oturumu demektir (bir CONNECT isteği). **Kanal** (channel), istemciye mesaj iten gerçek zamanlı hub nesnesidir. **Datagram** güvenilir olmayan bir QUIC mesajıdır. **CID** bir QUIC bağlantı kimliğidir (connection id).

## Baştan sona nasıl çalışır

```
Startup (main.cpp or network/peers.cpp)
  Server(Options)  -> loads/makes TLS cert, sets ALPN callback, makes pool(8 threads, 4096 queue, half of them for one game), places by address, random secrets
  Server::run()    -> makes Loop + UDP socket, publishes info(), starts 2 s check timer, loop->run()

UDP packet arrives
  take_datagram
    version negotiation?  -> answer with versions v1, v2
    known CID?            -> same address as before? read_packet(connection), else ignore
    else                  -> accept_connection (maybe send_retry first, then a place of its address)
                               -> make ngtcp2 + SSL objects -> read_packet

read_packet -> ngtcp2_conn_read_pkt -> callbacks:
  quic_recv_stream_data
     ALPN "ansekai-peer/2" ? take_peer_data (hello of the member first, whole stream = one call, answer on pool)
     else                   open_h3, take_stream_data:
          first bytes of a stream decide:
             0x41 (bidi) / 0x54 (uni) + session id -> WebTransport stream -> take_webtransport_data
                  zero byte first + files option   -> take_file_data / open_file / pump_file
                  else varint-framed room packets  -> take_room_packet
             anything else -> HTTP/3 (nghttp3): headers -> h3_end_headers
                  CONNECT webtransport to kPath       -> rooms::socket_accept -> Session
                  CONNECT webtransport to kModulePath -> accept_modules (pool) -> Session
  quic_recv_datagram -> take_room_packet (datagram form of a packet)
  quic_acked, quic_stream_close, ... housekeeping

flush(connection)  <- called after almost everything
  1. HTTP/3 data from nghttp3 (SETTINGS of ours replace the ones of nghttp3)
  2. own streams (Outgoing buffers of sessions, files, peer answers)
  3. datagrams
  (after 1024 rounds the rest waits for the next turn of the loop)
  -> ngtcp2_conn_writev_* -> send_packet -> UDP
  -> arm_timer
```

Oyuncuya giden paketler `deliver(connection, session, packet)` ile geri döner: küçük bir durum/ping/senkron paketi datagram olur; geri kalan her şey çerçevelenir (varint uzunluk + baytlar) ve veri akışının sonuna eklenir.

Başka bir iş parçacığından bir şey geldiğinde (hub push'u, havuz sonucu) her seferinde `state.loop->post(...)` yapılır ve ardından bağlantı/oturum **kimliğiyle** (`by_id`, `sessions`) yeniden aranır; çünkü bağlantı o arada gitmiş olabilir.

## Dosyalar

### `Ansekai/backend/include/ansekai/webtransport/server.hpp` — genel yüz: seçenekler, Server sınıfı, info()

Başlık dosyası yalnızca ihtiyacı olanı include eder (`Exchange`, `StreamContext`, `Response` için `http/stream.hpp`) ve `http::Router`'ı ileri bildirir (forward-declare). `ansekai::webtransport` isim alanını (namespace) tanımlar.

#### `kPath`
`"/api/rooms/webtransport"`. Oda oturumları için CONNECT yolu. server.cpp'deki `h3_end_headers` tarafından kullanılır. İstemciler bunu odaya katılma cevabından öğrenir.

#### `kModulePath`
`"/api/webtransport"`. Modül oturumları için CONNECT yolu; WebSocket `/api/socket`'in ikizi. `h3_end_headers` ve `accept_modules` tarafından kullanılır (bu yolla sahte bir `Request` kurar).

#### `struct Options`
Sunucunun başlaması için gereken her şey.
- `address`, `port`: bağlanılacak (bind) UDP adresi ve portu. `port` varsayılan olarak 0'dır.
- `certificate`, `key`: TLS'nin PEM dosyaları (HTTPS'in kullandıklarının aynısı). `certificate` boşsa sunucu bu çalışma için kendi kendine imzalı (self-signed) bir sertifika üretir (üyeler bunu doğrulamaz).
- `rooms` (varsayılan `true`): oyunculara hizmet verir (oda ve modül oturumları, ALPN `h3`). `false` ise sunucu yalnızca üye çağrılarını alır.
- `peers` (varsayılan null): bir `http::Router`. Ayarlıysa ALPN `ansekai-peer/2` kabul edilir ve üye çağrıları ona gider.
- `address_limit` (varsayılan 256): bir adresin aynı andaki bağlantıları.
- `member` (varsayılan null): bir çağrının adını verdiği üyeden gelip gelmediğini sorar: `name`, `signature` ve `secret`, yani yalnızca bu bağlantının iki ucunun paylaştığı gizli değer. İmzayı atan anahtarı döndürür, başkaları için boştur; o olmadan hiçbir üye çağrısı alınmaz. `network::peers::serve_quic`, imzayı gossip'in o üye için bildiği anahtarla doğrulayan bir tane verir.
- `member_keys` (varsayılan null): her üyenin şimdiki anahtarı, adına göre. İçinde olmayan ya da kendini başka bir anahtarla kanıtlamış bir üyenin bağlantısı iki saniye içinde kapanır.
- `files`: bir dosya aktarımı açan isteğe bağlı `std::function`. Parametreleri: head (istemcinin ilk gönderdiği metin), eş (peer) ip'si, bir `secure` bayrağı, bir `StreamContext` (loop + pool) ve bir çıkış parametresi `body_size`. Ya bir `Exchange` (açık aktarım) ya da bir hata `Response`'u döndürür. İş parçacığı havuzunda çalışır. main.cpp'de bu `ansekai::storage::open_tunnel`'dır.
Oluşturanlar: `main.cpp` (oda sunucusu, `files` ile) ve `network::peers::serve_quic` (`rooms=false`, `peers=&router`, `member`).

#### `class Server`
- `explicit Server(Options)`: sertifika yüklenemezse veya ngtcp2 OpenSSL'i kullanamazsa `std::runtime_error` fırlatır. (Başlık "port bağlanamazsa" da der, ama bağlama aslında `run()` içinde yapılır; bkz. Isıran şeyler.)
- `~Server()`: her şeyi serbest bırakır (aşağıya bakın).
- Kopyalama silinmiştir.
- `void run()`: `stop()` çağrılana kadar mevcut iş parçacığında hizmet verir. Bloklar.
- `void stop()`: her iş parçacığından çağrılabilir; yalnızca bir bayrak koyar, döngü bunu 2 saniye içinde fark eder.
- `struct State`: adı herkese açıktır ama yalnızca server.cpp'de tanımlanır (pimpl). `state_` bir `unique_ptr<State>`'tir.

#### `nlohmann::json info()`
Bir istemcinin bu sunucuya ulaşması için gerekenler: `{"port": ..., "certificateHash": ...}`; sunucu çalışmıyorsa JSON null. Çağıranlar: `rooms.cpp` (katılma cevabına ekler) ve `players/routes.cpp` (rota `GET /api/link/webtransport`).

### `Ansekai/backend/src/webtransport/server.cpp` — sunucunun tamamı

Tek dosya, şu sırayla: sabitler, anonim yardımcılar, `ansekai::webtransport` içindeki veri yapıları, callback'lerin ve mantığın bulunduğu büyük bir anonim isim alanı, sonra herkese açık `Server` üyeleri ve `info()`.

#### Dosyanın başındaki sabitler
Tüm değerler için aşağıdaki "Ayarlar, sabitler ve sınırlar" tablosuna bakın. Burada bir açıklama gerektirenler yalnızca şunlardır: `kFakeControlStream` hiçbir zaman var olamayacak bir akış kimliğidir; nghttp3 kendi SETTINGS'ini sahip olduğunu sandığı kontrol akışına yazar, biz de bunu bu sahte kimliğe yönlendirip baytları atarız, çünkü bizim kendi SETTINGS'imiz (WebTransport değerleriyle) gerçek bir kontrol akışına elle yazılır. `kSettings`, (id, değer) çiftlerinin listesidir; eski tarayıcıların çalışması için eski taslaklardan (draft) gelen değerleri de içerir. Veri ve akış sınırları bir oturumun bütün ömrü boyunca sayılır, bu yüzden olabildiğince büyüktür; geçerli olan sınırlar QUIC'inkilerdir.

#### `info_mutex`, `running_info` (anonim isim alanı)
Bir mutex ve bir JSON değeri. `run()` `running_info`'yu yazar, `info()` okur, yıkıcı (destructor) onu null'a sıfırlar. Süreç genelinde tek bir değerdir: bunu yalnızca bir oda sunucusunun yayımlaması beklenir.

#### `now_ns()`
Nanosaniye cinsinden sabit saat (steady clock), `ngtcp2_tstamp` olarak. Zaman isteyen her ngtcp2 çağrısında kullanılır.

#### `put_varint(out, value)`
Bir QUIC değişken uzunluklu tam sayısını (varint) ekler (1, 2, 4 veya 8 bayt; en üstteki iki bit boyutu söyler). Örnek: 5 tek bayt `0x05` olur; 300 `0x41 0x2c` olur. Paketleri, datagramları ve SETTINGS'i çerçevelemek için kullanılır.

#### `take_varint(data, position, value)`
`position` konumundaki bir varint'i okur. Baytların hepsi henüz gelmediyse false döner (ve hiçbir şeyi değiştirmez); aksi halde `value`'yu ayarlar, `position`'ı ilerletir ve true döner. Kısmi akış verisi bu şekilde ele alınır: false ise daha fazla bayt beklenir.

#### `cid_key(data, size)`
CID baytlarını harita anahtarı (`by_cid`) olarak kullanılacak bir `std::string`'e çevirir.

#### `struct Outgoing`
Bu sunucunun bir QUIC akışına yazdığı baytlar. Yorumdaki önemli kural: QUIC gönderdiği baytlara işaretçi tutar ve onlardan yeniden gönderebilir; bu yüzden baytlar asla yer değiştirmemelidir. Baytlar `std::deque<std::string> chunks` içinde yaşar; yalnızca son parça (chunk) büyüyebilir, o da yalnızca QUIC ona dokunmadıysa.
Alanlar: `at` ve `inside` (sonraki baytların geldiği parça ve içindeki yeri), `base` (ilk parçanın ilk baytının akış ofseti), `size` (parçalardaki bayt sayısı), `written` (QUIC'e verilen bayt sayısı, base'den itibaren), `blocked` (akış kontrolü dur dedi), `fin`, `fin_written`.
- `append(bytes)`: bayt ekler; `written <= size - last.size()` ise (QUIC son parçayı görmemişse) son parçayı büyütür, yoksa yeni parça ekler. Boş girdi yok sayılır.
- `unsent()`: `size - written`.
- `waiting()`: yazılmamış bayt varsa veya henüz yazılmamış bir FIN varsa true.
- `next()`: QUIC için sonraki baytların bir görünümü (view), yalnızca tek bir parçadan. `at`/`inside`'dan başlar; onay bekleyen çok sayıda parça bir şeye mal olmaz.
- `wrote(count)`: QUIC'in `count` bayt kabul ettiğini kaydeder ve `at` ile `inside`'ı ilerletir; her şey yazılmış ve `fin` ayarlıysa `fin_written`'ı ayarlar.
- `acked(offset, length)`: karşı taraf `offset+length`'e kadar onayladı (ack); tamamen onaylanmış (ve tamamen yazılmış) parçalar serbest bırakılır ve `base/size/written` küçülür.

#### `struct Session` (isim alanı `ansekai::webtransport`)
Bir WebTransport oturumu = bir CONNECT akışı. Alanlar: `id` (sunucu genelinde, diğer iş parçacıklarından kullanılır), `connect_stream`, `data_stream` (oyuncunun açtığı ilk çift yönlü akış; güvenilir şeyler oraya gider; o ana kadar -1), `socket_game` (modül oturumu için: oyun kimliği; oda oturumu için: `rooms::socket_accept`'ten gelen anahtar), `counts_for` (çağrılarının iş parçacıklarında payını aldığı oyun, oda oturumu için `rooms::game_of_socket`), `channel` (gerçek zamanlı hub kanalı), `waiting` + `waiting_bytes` (oyuncu veri akışını açmadan önce kuyruğa alınan çerçevelenmiş paketler), `module` (true = modül oturumu), `ip`, `busy` (havuzda bir çağrı çalışıyor), `calls` + `call_bytes` (kuyruktaki çağrılar, modüllerin ya da odanın).

#### `struct Stream`
Burada görüldüğü haliyle bir QUIC akışı. `Kind`: `Unknown` (tür henüz belli değil), `Http` (nghttp3'e ait), `WebTransport`, `Ignored` (bizim kendi kontrol akışımız), `Peer` (bir üye çağrısı). Alanlar: `head` (tür belli olana kadarki baytlar), `in` (eksik oda paketi, veya bir dosyanın head'i + baytları, veya bir üye çağrısının isteği), `session` (bu akışın ait olduğu CONNECT akış kimliği), `credited` (bir dosyanın `in` içindeki, payı akış kontrolüne zaten geri verilmiş baytları), `said_hello` (bir üye çağrısının başındaki selam okundu), `out` (bir `Outgoing`). Dosya alanları: `file`, `file_head` (head geldi, gerisi bayt), `feeding` (exchange'e yapılan bir çağrı henüz cevap vermedi), `answering` (cevabın head'i gönderildi, indirme baytları sırada), `skip` (exchange artık bayt istemiyor; at gitsin), `body_left`, `answer_left`, `exchange` (paylaşılan `http::Exchange`).

#### `struct Connection`
Bir QUIC bağlantısı. ngtcp2 `conn`, nghttp3 `h3`, OpenSSL `ssl`, `crypto` bağlamı ve `ref` (ngtcp2'yi `get_conn` ile bize geri bağlar) tutar; ayrıca istemci `address`/`peer_ip`, yerel/uzak `sockaddr`, kendi `cids`'i, `streams` (kimliğe göre harita), `sessions` (CONNECT akışına göre harita), `opening` (havuzda kontrol edilen modül oturumları; oturum sınırına sayılırlar), `done` (istemcisinin bitirdiği CONNECT akışları), `requests/protocols/methods` (başlıkları gelirken bir CONNECT'in parçaları), `control_stream`, `datagrams` (her birinin önünde çeyrek-akış-kimliği varint'i ile), `timer`, `closing`, `peer` (-1 bilinmiyor, 0 tarayıcı, 1 üye), `id`, `error`, `handshaking`, `peer_buffered` (sonunu bekleyen üye çağrılarının baytları), `peer_running` (çalışan ya da thread bekleyen çağrıların baytları), `peer_owed` (onlar cevaplanınca geri verilecek bağlantı penceresi), `member` ve `member_key` (hangi üye olduğu ve bunu hangi anahtarla kanıtladığı, o zamana kadar boş), `opened` (geldiği an; bir yabancının ondan sonra `kHelloTime` süresi vardır), `place` (adresin bağlantıları arasındaki yeri) ve `reading` (ngtcp2'nin içinde; o sırada yazma kabul etmez).

#### `struct Server::State`
Sunucunun sahip olduğu şeyler: `options`, `loop` (opsiyonel, çünkü io_uring onu oluşturan iş parçacığına, yani `run()`'ın iş parçacığına aittir), `socket`, `tls` (SSL_CTX), `reset_secret` ve `retry_secret` (rastgele 32 bayt), `handshaking` sayısı ve `handshakes_of` (adrese göre), `by_cid`, `connections` (her Connection'ın sahibi), `sessions` (oturum kimliğine göre, bağlantıya + connect akışına), `next_session`, `local` adres, `stopped` (atomik), `pool` (ThreadPool, çünkü çağrılar veritabanını kullanır), `places` (adrese göre ve toplamda bağlantılar), `by_id` ve `next_connection`.

#### `random_bytes(data, size)`
`RAND_bytes`'ı sarar. CID'ler, gizli anahtarlar ve rand callback'leri için kullanılır.

#### `send_packet(state, to, packet)`
Bir döngü tamponu (loop buffer) ayırır, paketi kopyalar, adrese `send_to` yapar. Ayırma başarısız olursa sessizce hiçbir şey yapmaz.

#### `control_bytes()`
Kendi HTTP/3 kontrol akışımızın baytlarını kurar: akış türü 0, `kSettings` içindeki her çifti içeren bir SETTINGS çerçevesi. `open_h3` içinde bir kez yazılır.

#### `deliver(connection, session, packet)`
Oyuncuya bir paket gönderir. İlk baytı `replica::kState`, `kPing` veya `kSync` ise ve en fazla `kMaxDatagram` bayt ise datagram olur (çeyrek-akış-kimliği varint'i + paket) ve `connection.datagrams` içinde kuyruğa alınır; kuyrukta `kMaxDatagrams` üstüne çıkarsa en eskisi atılır. Aksi halde çerçevelenir (varint uzunluk + baytlar): veri akışı henüz açık değilse `session.waiting` içinde bekler (`kMaxStreamBuffer`'dan fazla bekleyen bağlantıyı kapatır); açıksa veri akışının `out`'una eklenir (`kMaxStreamBuffer`'dan fazla gönderilmemiş bayt ya da giden ama onaylanmayanlarla birlikte `kMaxUnacked`'den fazlası bağlantıyı kapatır). Kapatma `connection.closing` ayarlanarak yapılır; sonraki `flush` kapatır. Çağıranlar: `take_room_packet`, `accept_modules` push işleyicisi, `run_call`, `h3_end_headers` push işleyicisi.

#### `end_session(connection, connect_stream)`
Oturumu sunucunun `sessions` haritasından ve bağlantıdan siler. Bilinmiyorsa işlem yapmaz. `h3_stream_close` tarafından çağrılır.

#### `passes(packet)`
Bir odanın move, ack ve pong paketi için true (`replica::kMove`, `kAck`, `kPong`): bekleyen çağrıların önüne geçebilirler. Bir girdi (input), kendinden önceki çağrının arkasında kalır.

#### `take_room_packet(connection, session, packet)`
Oyuncudan gelen tek bir tam paket (akıştan veya datagramdan). Oda oturumunda `rooms::socket_quick`, oturumda bekleyen bir şey yoksa ya da paket `passes` ise bir girdiyi, move'u, ack'i ya da pong'u hemen burada odanın gelen kutusuna koyar; boş olmayan cevap `deliver` edilir. Geri kalan her şey, modüllerin ve bir odanın çağrıları, kuyruğa girer (256'dan fazla çağrı veya `kMaxCallBytes` bağlantıyı kapatır) ve `busy` değilse `run_call` başlar. Döngü iş parçacığı her bağlantıya hizmet eder, bu yüzden adımının ortasındaki bir odayı asla beklemez.

#### `session_of(connection, connect_stream)`
Bir oturum bulur veya null döndürür.

#### `file_stream(state, connection_id, stream_id, connection**)`
Bir dosya akışını kimliklerle bulur (asenkron cevap geldiğinde bağlantı gitmiş olabilir). Bağlantı yoksa, akış yoksa veya bu bir dosya akışı değilse null döndürür. Başarıda `*connection`'ı ayarlar. Havuzdan dönen her callback'te kullanılır.

#### `lane_of(ip, game)`
Bir havuz işinin nerede sıraya girdiği: `game:<oyun>` grubunda `game:<oyun>|<adres>`; oyun bilinmiyorsa hem şerit hem grup olarak `visitor:<adres>`. Adres `limits::source_of`'tan geçer.

#### `file_answer(connection, stream_id, response)`
Bir dosya exchange'inin cevabını gönderir. Varint ile çerçevelenmiş bir JSON head `{status, headers, body, length?}` yazar; yalnızca `ETag` ve `Content-Range` başlıkları ile içerik türü kopyalanır. `response.length` 0'ın üstündeyse indirme baytları arkadan gelir (`answer_left`, `answering = true`, `pump_file`); değilse exchange serbest bırakılır ve akış FIN alır. Her zaman `flush` çağırır.

#### `pump_file(connection, stream_id)`
Bir dosya akışının durum makinesi (state machine). Exchange yoksa veya `feeding` iken hiçbir şey yapmaz. Sırasıyla:
1. Bir indirmeyi cevaplıyorsa: geriye bir şey kalmadıysa FIN. `kFileAhead` bayttan fazlası onaysız bekliyorsa dur (akış kontrolü: sonraki parça onayları bekler). Aksi halde `exchange->read` ile sonraki parçayı oku; boş veya fazla büyük bir parça akışı sıfırlar (`ngtcp2_conn_shutdown_stream`, hata internal); iyi bir parça eklenir ve `pump_file` yeniden çalışır.
2. Yükleme: `in` içinde bayt bekliyorsa bunları `exchange->write`'a ver; o cevap verdiğinde akış kontrolü payı `ngtcp2_conn_extend_max_stream_offset` ile geri verilir (böylece hızlı bir yükleyici diski bekler); head ile birlikte gelen ve payı geldiklerinde geri verilen `credited` baytlar bunun dışındadır. Exchange `more == false` derse kalanı atılır (`skip`).
3. Hâlâ gövde baytları bekleniyorsa (`body_left > 0` ve atlamıyorsa) dön ve bekle.
4. Değilse `exchange->finish` ve cevabını `file_answer` ile gönder.

#### `open_file(connection, stream_id, stream, head)`
Head bir dosyayı adlandırdı. Havuza (oturumun oyununun grubunda, oyuncunun adresinin şeridine) gönderir: try/catch içinde `options.files(head, ip, true, {loop, pool}, size)` çağırır (istisna loglanır ve 500 `internal_error` verir). Sonuç `loop->post` ile geri gelir. Başarısız olduysa `skip` ayarlanır, bekleyen baytlar akış kontrolüne geri verilir ve hata cevap olur. Önceden gelmiş baytlar bildirilen boyutu aşarsa bağlantı kapatılır. Aksi halde exchange saklanır, `body_left = size - in.size()`, `pump_file`, `flush`. Havuz işi reddederse akış atlanır ve bir sonraki döngü turunda `busy_response()` cevaplanır (hemen değil, çünkü bu bir ngtcp2 okuma callback'inin içindedir ve orada aynı bağlantıya yazmak yasaktır).

#### `take_file_data(connection, stream_id, stream, data)`
Bir dosya akışının baytları. `file`'ı işaretler. Atlıyorsa yok sayar. Head tamamlanmadan önce: `in` içinde toplar, `kMaxFileHead + 16`'dan fazlası bağlantıyı kapatır; ilk bayt sıfır işaretçisi, sonra bir varint uzunluk, sonra head; tamamlanınca arkasındaki baytlar `credited`'a yazılır ve `open_file` çağrılır. Head'den sonra: exchange varsa ve `body_left`'ten fazla bayt gelirse kapat; yoksa çıkar, `in`'e ekle, `pump_file`.

#### `take_webtransport_data(connection, stream_id, stream, data)`
Bir WebTransport akışının baytları. Oturumu bulur (gitmişse yok sayar). Bunun bir dosya akışı olup olmadığına karar verir: zaten `file` ise, veya `files` seçenekli bir modül oturumuysa, veri akışı değilse, `in` boşsa, istemcinin açtığı bir bidi akışsa (`stream_id & 3 == 0`) ve ilk bayt 0 ise (hiçbir gerçek paket sıfırla başlamaz). Sonra: ilk istemci bidi akışı `data_stream` olur ve `waiting` paketleri onun üzerine taşınır. Sonra `in`'e ekle (`2 * kMaxRoomPacket`'tan fazlası kapatır) ve döngü: bir varint boyut oku; paket tam değilse bekle; boyut > `kMaxRoomPacket` ise kapat; değilse `take_room_packet`. Tüketilen baytlar sonunda silinir.

#### `take_stream_data(connection, stream_id, data, size, fin)`
Üye olmayan akış verisi için giriş. Akış türü Unknown ise head toplanır ve ilk varint (akış türü) okunur: 0x41'li bidi veya 0x54'lü uni WebTransport demektir (sonra ikinci bir varint = oturum kimliği; baytların geri kalanı `take_webtransport_data`'ya gider); eksik varint'ler baytları akış kontrolüne geri verir ve bekler; başka her şey HTTP/3 olur ve tüm head `nghttp3_conn_read_stream2`'ye verilir. Http akışlarında veri nghttp3'e gider ve tüketilen baytlar akış kontrolüne geri verilir. WebTransport akışlarında akış kontrolü hemen geri verilir; yükleme dosyası baytları hariç (bunlar ancak disk aldığında geri verilir, bkz. `pump_file`). 0 veya `NGTCP2_ERR_CALLBACK_FAILURE` döndürür.

#### HTTP/3 callback'leri (`h3_acked`, `h3_deferred_consume`, `h3_recv_data`, `h3_recv_header`, `h3_until_done`)
- `h3_acked`: yapacak bir şey yok, 0 döndürür.
- `h3_deferred_consume`: nghttp3 baytları sonradan tüketti; bunları QUIC akış kontrolüne geri verir.
- `h3_recv_data`: CONNECT akışındaki capsule'lar (oturum kapatma gibi). Yok sayılır ama akış kontrolü geri verilir.
- `h3_recv_header`: akışın `:path`, `:protocol` ve `:method` değerlerini `requests`, `protocols`, `methods` içinde saklar.
- `h3_until_done`: bir CONNECT cevabının veri okuyucusu. WOULDBLOCK der, böylece akış bütün oturum boyunca açık kalır; istemci kendi tarafını bitirince (`Connection::done`) gövdeyi bitirir.

#### `h3_end_stream(...)`
İstemci bir akışın kendi tarafını bitirdi. Bir oturumun CONNECT'i için bu, oyuncunun oturumu kapatıp bağlantıyı tutmasının yoludur: oturum şimdi biter (kanalı gider, böylece oyuncu odadan çıkar), ona ait akışlar `kSessionGone` ile sıfırlanır ve CONNECT bu taraftan da biter, böylece bir yenisi açılabilir.

#### `respond(connection, stream_id, status, session)`
`:status` ve `sec-webtransport-http3-draft: draft02` başlığıyla bir HTTP/3 cevabı gönderir. `session = true` ile bitmeyen okuyucuyu da bağlar (oturum kabul edildi); false ile biter (bir hata). nghttp3 sonucunu döndürür.

#### `accept_modules(connection, stream_id, query)`
Bir modül oturumu başlatır. `connection.opening`'i artırır, sonra havuzda sahte bir GET `Request` kurar (yol `kModulePath`, sorgu, secure, eş ip'si) ve `players::socket_accept`'i çağırır (oyun anahtarını kontrol eder ve veritabanına ihtiyaç duyar); bir istisna loglanır ve 503 sayılır. Döngüye dönünce: bağlantı gitmişse dur; `opening`'i azalt; oyuncu akışı bu arada kapattıysa dur; reddedildiyse duruma göre 401, 403, 503 veya 400, oyuncu CONNECT'i bu arada bitirdiyse 400 cevapla; değilse Session'ı oluştur (`module = true`), `state.sessions` içine kaydet, callback'i metin push'larını (Realtime Database değişiklikleri) döngüye geri post eden ve `deliver` eden bir hub kanalı oluştur, sonra bir oturumla 200 `respond` et ve `flush`. Havuz işi reddederse `opening` geri alınır ve 503 cevaplanır. 0 veya `NGHTTP3_ERR_CALLBACK_FAILURE` döndürür.

#### `run_call(state, session_id)`
Bir oturumun kuyruktaki sonraki çağrısını, tek seferde bir tane olacak şekilde çalıştırır (WebSocket gibi). Oturumu arar; yoksa veya kuyruk boşsa `busy`'yi temizler. Değilse `busy`'yi ayarlar, çağrıyı çıkarır, `call_bytes`'ı azaltır ve havuza, oyuncunun adresinin şeridine ve oturumun sayıldığı oyunun (`counts_for`) grubuna gönderir: modül oturumu için `players::socket_message(game, ip, channel, call, "webtransport")`, oda oturumu için `rooms::session_message(game, channel, call)`. Fırlatan bir çağrı loglanır ve yalnızca cevabını kaybeder. Cevap geri post edilir, boş değilse teslim edilir, flush edilir ve sonraki çağrı için `run_call` yeniden çağrılır. Havuz reddederse çağrı atılır (istemci zaman aşımı görür) ve sonraki başlar.

#### `h3_end_headers(...)`
Bir isteğin başlıkları tamamlandığında çağrılır. Kaydedilen yol/protokol/metodu alır, sorguyu ayırır. Şunlardan biri sağlanmazsa 404 ile reddeder: `kPath` veya `kModulePath`'e `webtransport` protokolüyle `CONNECT` olması, oturum sayısının (`sessions + opening`) `kMaxSessions`'ın altında olması ve `options.rooms`'un true olması. Modül yolu `accept_modules`'a gider. Oda yolu: sahte bir `Request` kurar ve `rooms::socket_accept`'i çağırır (katılma bileti, WebSocket'tekinin aynısı); ret 401 veya 404 cevaplar; başarıda Session oluşturulur, kaydedilir, bir kanal oluşturulur (yalnızca ikili push'lar kullanılır; döngüye post edilir ve teslim edilir) ve oturumla 200 cevaplanır. Not: oda yolu bileti doğrudan döngü iş parçacığında kontrol eder (havuz yok).

#### `h3_stream_close(...)`
nghttp3'te bir akış kapandı: kısmi başlık haritalarını ve `done` içindeki yerini sil (sıfırlanmış bir akış bunları sonsuza dek bırakırdı) ve `end_session`'ı çağır (kapanan bir CONNECT akışı oturumu bitirir).

#### `h3_rand(dest, size)`
nghttp3 için rastgele callback.

#### `open_h3(connection)`
HTTP/3'ü ilk akışta başlatır. Callback'leri ve ayarları koyar (QPACK tablosu yok, bloklanan akış yok, connect protokolü ve h3 datagram açık), nghttp3 sunucu bağlantısını oluşturur, üç uni akış açar (kontrol, QPACK encoder, QPACK decoder), kontrol akışını `Ignored` işaretler ve `control_bytes()`'ı oraya yazar, istemci azami akış sayısını ayarlar, sahte kontrol akışını ve QPACK akışlarını bağlar. Bir şey başarısız olursa false döndürür (çağıran bu durumda callback'i başarısız kılar).

#### `get_conn(ref)`
`ngtcp2_crypto_conn_ref` kancası (hook): `Connection`'ımızın `ngtcp2_conn`'unu döndürür.

#### `take_hello(connection, stream)`
Her üye çağrısının başı: adın boyutunu taşıyan bir bayt, ad ve `network::quic::kSignatureSize` baytlık bir imza. Tamamı gelmediyse 0, okunduysa 1 (baytları `in`'den çıkar), üye olmayan biri için 0'ın altında döner. Bir bağlantının ilk selamı doğrulanır: `SSL_export_keying_material`, `network::quic::kSecretLabel` etiketiyle, yalnızca bu TLS bağlantısının iki ucunun paylaştığı gizli değeri verir ve `options.member` bunun üzerindeki imzayı doğrular. Bu yüzden başka bir bağlantıdan kopyalanan bir selam işe yaramaz. Ondan sonra `connection.member` ve `member_key` bilinir, sonraki çağrıların selamı yalnızca kesilip alınır. `kHelloTime` boyunca selam vermeyen bir bağlantıyı `run`'ın zamanlayıcısı kapatır.

#### `answered(connection, held)`
Bir üye çağrısı cevaplandı: baytları `peer_running`'den çıkar; o en çok `kMaxPeerRunning` olunca `peer_owed` içindeki bağlantı penceresi üyeye geri verilir.

#### `take_peer_data(connection, stream_id, data, size, fin)`
Üye çağrıları. Tamponlanan baytlar `kMaxPeerBuffer`'ı, ya da bağlantı hangi üye olduğunu henüz kanıtlamadıysa `kMaxStrangerBuffer`'ı (64 KB) geçecekse callback'i başarısız kılar (bağlantıyı kapatır). Akışı `Peer` işaretler, baytları ekler, akışın penceresini geri verir; bağlantının penceresi de geri gider, ama çağrılarının `kMaxPeerRunning`'den fazlası çalışıyorsa `peer_owed`'a yazılır. Selamı okur (`take_hello`); kötü bir selam ya da selamından önce biten bir çağrı callback'i başarısız kılar. FIN geldiğinde baytlar `peer_buffered`'dan `peer_running`'e geçer, sonra havuzda, `member:<ad>` şeridinde `network::peers::answer_request(*options.peers, request, ip)` çalışır. Cevap geri post edilir: `answered`, sonra üye çağrıdan vazgeçmediyse akışa FIN ile ekle ve flush. Havuz reddederse cevap FIN'li `peers::busy_answer(...)` olur (normal akışla sonradan flush edilir). İkisinden biri cevap vermezse akış, üye çağrıdan vazgeçene kadar cevapsız açık kalır.

#### QUIC callback'leri (`quic_recv_stream_data` ... `quic_handshake_completed`)
- `quic_recv_stream_data`: ilk seferde müzakere edilen ALPN'yi okur; `network::quic::kAlpn` (`ansekai-peer/2`) üye demektir (`peer = 1`), değilse tarayıcı (0). Üyeler `take_peer_data`'ya gider; tarayıcılar `open_h3`, sonra `take_stream_data` üzerinden geçer.
- `quic_acked`: Http olmayan akışlar için `out.acked` çağırır ve bir indirme cevaplanıyorsa bir `pump_file` post eder (sonraki parça artık gidebilir); Http akışları için nghttp3'e ack ofsetini bildirir.
- `quic_stream_close`: akış istemcinin açtıklarındansa önce onun bir yenisini açmasına izin verir (`ngtcp2_conn_extend_max_streams_bidi` ya da `_uni`); `kMaxStreams` bağlantının ömrü boyunca değil, aynı anda açık akışları sayar. Kapanan bir WebTransport akışı yalnızca o akış ise `data_stream`'i temizler ve akışı siler (oturumu bitirmez, onu CONNECT akışı bitirir). Bir Peer akışı tamponladığı baytları geri verir. Diğer akışlar silinir ve nghttp3'e bildirilir (`STREAM_NOT_FOUND` sorun değildir).
- `quic_stream_reset`: istemci bir akıştan vazgeçti. Bu sunucunun tarafını da bitirir (`ngtcp2_conn_shutdown_stream_write`), yarı açık kalan bir akış sonsuza kadar aynı anda açık olanlar arasında sayılırdı; nghttp3'e de o akışı okumayı bırakmasını söyler.
- `quic_extend_max_stream_data`: karşı taraf daha fazla pencere verdi; kendi akışımızdaki `blocked`'ı temizler ve nghttp3'te engelini kaldırır.
- `quic_extend_max_remote_bidi`: yeni bidi akış sınırını nghttp3'e iletir. Yalnızca büyür, `open_h3` onu `kMaxStreams` ile başlatır.
- `quic_recv_datagram`: çeyrek-akış-kimliği varint'ini okur, oturumu bulur (`quarter * 4` CONNECT akışıdır) ve geri kalanla `take_room_packet`'i çağırır. Hatalı veya bilinmeyen girdi yok sayılır.
- `quic_rand`: rastgele callback.
- `quic_new_cid`: durumsuz sıfırlama (stateless reset) belirteciyle (`reset_secret`'ten) yeni bir rastgele CID üretir, `by_cid` ve bağlantının `cids`'ine kaydeder.
- `quic_remove_cid`: CID'yi ikisinden de kaldırır.
- `end_handshake(connection)`: hâlâ el sıkışıyorsa bayrağı temizler ve sunucu genelindeki ve adres başına el sıkışma sayaçlarını azaltır (0 olunca adres girişini siler). İki kez çağırmak güvenlidir.
- `quic_handshake_completed`: `end_handshake`'i çağırır.

#### `quic_callbacks()`
`ngtcp2_callbacks` tablosunu kurar: standart ngtcp2 crypto callback'leri artı yukarıdakiler.

#### `path_of(connection)`
Yerel ve uzak adreslerden `ngtcp2_path` kurar.

#### `arm_timer(connection)`
Bağlantının zamanlayıcısını ngtcp2 son kullanma zamanına ayarlar. Tetiklendiğinde: `ngtcp2_conn_handle_expiry` (`read_packet`'teki gibi `reading` ayarlıyken); hata `drop` demektir; değilse `flush`.

#### `flush(connection)`
Yazıcı. `reading` ise hiçbir şey yapmaz: ngtcp2'nin bir callback'i içinde yazılamaz, ngtcp2'yi çağıran onun ardından flush eder. `closing` ise: bir CONNECTION_CLOSE yaz (uygulama hatası "no error"), gönder, `drop`. Aksi halde her biri en fazla bir paket üreten en çok `kMaxRounds` (1024) tur döner:
1. nghttp3 varsa ve bağlantı penceresi varsa nghttp3'ten akış verisi iste (`nghttp3_conn_writev_stream`); negatif = drop. Sahte kontrol akışı için olan veri kabul edilir ve atılır.
2. nghttp3'te bir şey yoksa kendi akışlarımızdan ilkini seç (Http değil, bloklu değil, bekleyen baytı olan) ve `Outgoing::next()`'ini kullan; FIN'i hesapla.
3. Akışlar için bir şey yoksa ve datagramlar varsa ilk datagramı yaz (kabul edilince veya hiçbir zaman sığmayacaksa çıkarılır); yoksa akış verisi yaz.
4. Hataları ele al: STREAM_DATA_BLOCKED / STREAM_SHUT_WR akışı bloklu işaretler veya nghttp3'e bildirir; WRITE_MORE kabul edilen baytları kaydeder ve devam eder; başka her şey bağlantıyı drop eder.
5. Kabul edilen baytları kaydet (`wrote` veya `nghttp3_conn_add_write_offset`); `written == 0` döngüyü bitirir; değilse `send_packet`.
Turlar bundan önce biterse, akışsız son bir `ngtcp2_conn_writev_stream` belki yarı dolu olan paketi gönderir, çünkü ngtcp2 paket çıkana kadar onun içine yazmayı sürdürür; ardından yeni bir `flush` post edilir, araya diğer bağlantılar girer. Sonunda `arm_timer`. Hemen hemen her yoldan çağrılır.

#### `drop(connection)`
Bir bağlantıyı unutur. El sıkışma sayımını bitirir, sahipliği `connections`'tan çıkarır, `by_id`'yi, CID'leri ve tüm oturum kimliklerini siler, zamanlayıcıyı durdurur. Asıl serbest bırakma (nghttp3, ngtcp2, SSL, crypto bağlamı, nesnenin kendisi) döngüye post edilir, çünkü döngü işaretçiyi tutan bir callback'i hâlâ çalıştırıyor olabilir. Bir oturumun kanalını bırakmak, oyuncunun odadan ayrılma yoludur. İki kez çağırmak güvenlidir (ikinci çağrı hiçbir şey bulamaz).

#### `read_packet(connection, data)`
`ngtcp2_conn_read_pkt`; çalışırken `reading` ayarlıdır. DRAINING (karşı taraf kapattı), `DROP_CONN` ve `CRYPTO` bağlantıyı hemen drop eder: kapatan artık hiçbir şey okumaz, onu bekleyenler gider ve geç kalan paketleri bir bağlantı bulmaz. Diğer hatalar `closing` ve liberr'i ayarlar. Sonra `flush`.

#### `send_retry(state, header, from)`
İstemci adresine bağlı bir Retry belirteci (`retry_secret`) yapar ve bir Retry paketi gönderir. Başarısızlıkta sessizdir. Sunucu bir şey tutmadan önce bir adresi kanıtlamak için kullanılır.

#### `accept_connection(state, data, from)`
Yeni bağlantı. Paket kabul edilebilir değilse (`ngtcp2_accept`) veya `kMaxConnections`'a ulaşıldıysa sessizce döner. Geçerli bir Retry belirteci taşıyan paket (`kRetryTimeout` içinde) kanıtlanmış olarak kabul edilir; geçersiz belirteç yok sayılır; belirteç yoksa, aynı anda el sıkışanlar `kRetryAbove`'daysa veya bu adres `kHandshakesPerAddress`'e ulaştıysa `send_retry` ve dön. Sonra bağlantı, kanıtlanmış olsun olmasın, adresinin yerlerinden birini alır (`places->take`); yer yoksa paket yok sayılır. Sonra `Connection`'ı (kimlik, zamanlayıcı, adresler), ngtcp2 ayarlarını (bir el sıkışma `kHandshakeTime` sonra biter) ve taşıma parametrelerini (akış pencereleri, bağlantı penceresi, akış sınırları, boşta kalma zaman aşımı, datagram boyutu 65535, aktif taşınma yok, özgün dcid, kanıtlandıysa retry bilgisi), `ngtcp2_conn_server_new`'u, bir SSL nesnesini, ALPN/TLS bağlantısını kurar; iki CID'yi, `by_id`'yi, el sıkışma sayaçlarını kaydeder, nesneyi `connections` içine taşır ve ilk paketi okur. Başarısızlıklar yapılanı serbest bırakır ve döner.

#### `take_datagram(state, data, from)`
Her UDP paketi için giriş. Sürümü ve CID'leri çözer. Sürüm müzakeresi: v1 ve v2 sürümleriyle cevap ver. Çözme hatası: yok say. Bilinen hedef CID: `read_packet`, ama yalnızca bağlantının adresinden geldiyse; başka bir adresten gelen paket yok sayılır, yeni bir ağa geçen istemci yeni bir bağlantı kurar. Değilse `accept_connection`.

#### `held_by(connection)`
Sunucunun bir bağlantı için tuttuğu baytlar: bekleyen ya da çalışan üye çağrıları, akışlarındaki her şey (gönderilmemiş, onaylanmamış, henüz tam olmayan), oturumlarında bekleyen paketler ve çağrılar, bir de datagramları.

#### `let_heaviest_go(state)`
Bütün bağlantıların `held_by` değerlerini toplar. `kMaxHeld` (512 MB) üstünde bir satır loglar ve `kHeldAfter` (bunun yarısı) kalana kadar en çok tutan bağlantıları kapatır. Her bağlantının kendi sınırları vardır, bu binlercesinin birlikte olan sınırıdır. `run` içindeki 2 saniyelik zamanlayıcı çağırır.

#### `select_alpn(...)`
OpenSSL ALPN callback'i. İstemcinin listesini gezer; `options.rooms` ise `h3`'ü, `options.peers` ayarlıysa `ansekai-peer/2`'yi seçer. Hiçbiri uymazsa ölümcül (fatal) bir uyarı (alert): eski sürümdeki bir üye burada protokol bulamaz ve HTTP ile çağırır.

#### `make_certificate(context)`
Bir P-256 anahtarı ve kendi kendine imzalı bir sertifika üretir (CN `ansekai`, 60 saniye öncesinden başlayarak 14 gün geçerli, seri 1), SHA-256 ile imzalar ve SSL_CTX'e yükler. Bir şey başarısız olursa false döndürür. `options.certificate` boşken kullanılır.

#### `certificate_hash(file)`
PEM sertifikasını okur; okunamazsa JSON null döndürür. Kendi kendine imzalıysa, EC anahtarlıysa ve en fazla 14 gün geçerliyse (tarayıcının hash ile sabitlemek (pinning) için kabul ettiği tam olarak budur) DER'in SHA-256 hex'ini döndürür (`auth::sha256_hex`), yoksa null. `info()`'yu doldurmak için `run()` içinde kullanılır.

#### `Server::Server(Options)`
Seçenekleri saklar, ngtcp2 OpenSSL'i başlatır, SSL_CTX'i oluşturur, sertifika zincirini ve anahtarı yükler (veya bir tane üretir), en az TLS 1.3 şart koşar, ALPN callback'ini ayarlar (`state_->options`'a bir işaretçi alır), havuzu (`kThreads` 8, kuyruk 4096, şerit başına 256 ve grup başına 1024 bekleyen iş, bir grubun çalışan işleri için `kThreadsOfGame` 4 iş parçacığı) ve yerleri (`address_limit`, toplamda `kMaxConnections`) oluşturur, rastgele reset ve retry gizli anahtarlarını ve yerel adresi üretir. Başarısızlıkta `std::runtime_error` fırlatır.

#### `Server::~Server()`
`running_info`'yu null'a sıfırlar; kalan her bağlantı için nghttp3, ngtcp2, SSL ve crypto bağlamını serbest bırakır; haritayı temizler; SSL_CTX'i serbest bırakır. (Yıkıcı `stop` çağırmaz; döngü zaten bitmiş olmalıdır.)

#### `Server::run()`
Döngüyü oluşturur (1024 giriş, her biri 2048 baytlık 1024 tampon) ve UDP soketini bu iş parçacığında bağlar. `rooms` açıksa port ve `certificateHash` ile `running_info`'yu yayımlar. Alma callback'ini ayarlar (bir hata en çok `kTellErrors`'ta, 10 sn'de, bir loglanır ve Tsunagi almaya devam eder; kesilmiş bir paket dışarıda kalır, diğerleri `take_datagram`'a gider). 2 saniyelik bir zamanlayıcı başlatır: `stopped` ise döngüyü durdur; değilse üye portunda `kHelloTime` içinde hangi üye olduğunu söylemeyen bağlantıları, çıkarılmış ya da artık başka bir anahtarla imzalayan bir üyenin bağlantılarını (`Options::member_keys`) ve odası bitmiş / oyunu durmuş bir oturumu olanları bul (odalar için `rooms::socket_closed`, modüller için `players::clients_stopped`) ve kapat, ardından `let_heaviest_go`. Sonra `loop->run()`.

#### `Server::stop()`
Atomik `stopped`'ı ayarlar.

#### `ansekai::webtransport::info()`
`info_mutex`'i kilitler ve `running_info`'yu döndürür.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kCidSize` | 18 | Bu sunucunun ürettiği CID'lerin uzunluğu |
| `kMaxPacket` | 1452 | Yazılan tek bir UDP paketinin baytı |
| `kMaxDatagram` | 1100 | Bunun üstündeki oda paketi datagram olarak değil akıştan gider |
| `kMaxStreamBuffer` | 1 MiB | Bir akışta gönderilmemiş bayt (veya akış açılmadan önce bekleyen); fazlası oyuncuyu düşürür |
| `kMaxUnacked` | 4 MiB | Bir akıştaki baytlar, giden ama onaylanmayanlarla birlikte; fazlası oyuncuyu düşürür |
| `kMaxCallBytes` | 4 MiB | Oturum başına kuyruktaki çağrılar |
| (satır içi) çağrı sayısı | 256 | Oturum başına kuyruktaki çağrılar (`take_room_packet` içinde) |
| `kMaxRoomPacket` | 64 KiB | Oyuncudan gelen en büyük paket |
| `kMaxFileHead` | 16 KiB | Bir dosya akışının en büyük head'i (çerçeveleme için +16 bayt izinli) |
| `kFileAhead` | 512 KiB | Sonraki parça beklemeye geçmeden önce onay bekleyen indirme baytı |
| `kMaxSessions` | 4 | Bağlantı başına oturum (SETTINGS'te de duyurulur) |
| `kStreamWindow` | 1 MiB | Akış başına ilk akış penceresi |
| `kConnectionWindow` | 4 MiB | Bağlantı başına ilk akış penceresi |
| `kMaxStreams` | 64 | Bir istemcinin aynı anda açık tutabileceği akış, bidi ve uni; biten biri yenisine yer açar |
| `kIdleTimeout` | 30 s | QUIC boşta kalma zaman aşımı |
| `kHandshakeTime` | 15 s | En uzun el sıkışma, hiçbir yere varmayan paketler onu canlı tutmaz |
| `kMaxConnections` | 20000 | Aynı anda bağlantı; yenileri yok sayılır |
| `kRetryAbove` | 64 | Bunun üstündeki eşzamanlı el sıkışmada Retry zorunludur |
| `kHandshakesPerAddress` | 16 | Bir adresin, kanıtlamak zorunda kalmadan önceki el sıkışması |
| `kRetryTimeout` | 10 s | Retry belirtecinin ömrü |
| `kMaxDatagrams` | 256 | Bir paketi bekleyen datagramlar; önce en eskisi atılır |
| `kMaxPeerBuffer` | 32 MiB | Bağlantı başına bekleyen üye çağrısı baytı |
| `kMaxPeerRunning` | 16 MiB | Çalışan üye çağrılarının, üstünde bağlantı penceresinin beklediği baytı |
| `kMaxStrangerBuffer` | 64 KiB | Bağlantı hangi üye olduğunu söylemeden önceki sınır |
| `kHelloTime` | 5 s | Bunu söylemek için süresi |
| `kMaxHeld` / `kHeldAfter` | 512 MiB / 256 MiB | Bütün bağlantılar için tutulan bayt: ilkinin üstünde en ağırlar, ikincisine inene kadar gider |
| `kMaxRounds` | 1024 | Sıra diğerlerine geçmeden önce bir `flush`'ın turları |
| `Options.address_limit` | 256 | Bir adresin aynı andaki bağlantıları, bir IPv6 /64'ü tek adrestir |
| `kCheckEvery` | 2 s | Biten oturumların ne sıklıkla kapatıldığı ve `stop`'un fark edildiği |
| `kTellErrors` | 10 sn | Soketin hataları logda en çok bu sıklıkla |
| `kFakeControlStream` | 2^60 + 3 | nghttp3'ün kendi SETTINGS'inin atıldığı akış kimliği |
| `kStreamTypeControl` | 0x00 | HTTP/3 kontrol akışı türü |
| `kStreamTypeWebTransport` | 0x54 | WebTransport taşıyan uni akış |
| `kWebTransportBidi` | 0x41 | WebTransport taşıyan bidi akış |
| `kFrameSettings` | 0x04 | HTTP/3 SETTINGS çerçeve türü |
| `kSettings` | 11 çift | QPACK 0/0, ENABLE_CONNECT_PROTOCOL, H3_DATAGRAM (iki id), ENABLE_WEBTRANSPORT, azami oturum (iki id), ilk azami veri, azami uni akış, azami bidi akış |
| `kPath` | `/api/rooms/webtransport` | Oda CONNECT yolu |
| `kModulePath` | `/api/webtransport` | Modül CONNECT yolu |
| `kThreads` / `kThreadsOfGame` | 8 / 4 | Havuz iş parçacıkları ve bir oyunun ya da bir üyenin aynı anda kullanabildiği |
| Havuz kuyruğu | 4096, şerit başına 256, grup başına 1024 | `Server::Server` içinde |
| Loop | 1024 giriş, 1024 tampon x 2048 B | `Server::run` içinde |
| Kendi ürettiği sertifika | P-256, 14 gün | `make_certificate` |
| `max_datagram_frame_size` | 65535 | Taşıma parametresi |
| WebTransport taslak başlığı | `draft02` | `respond` içinde |

## Isıran şeyler

- **Her şeye tek bir iş parçacığı sahip.** Bağlantılara, akışlara ve oturumlara yalnızca döngü iş parçacığında dokunulur. Havuzdan veya bir hub push'undan her zaman `state.loop->post` yapılır ve bağlantı kimlikle yeniden aranır (`by_id`, `state.sessions`, `file_stream`). Bir `Connection*`'ı asla bir iş parçacığı geçişi boyunca tutmayın.
- **Bilerek geç serbest bırakılır.** `drop`, nesneleri post edilmiş bir işte serbest bırakır, çünkü aynı turdaki bir callback işaretçiyi hâlâ tutuyor olabilir. Daha erken serbest bırakmayın.
- **Okuma callback'inin içinde asla yazmayın.** `open_file` bu yüzden busy cevabını bir sonraki tura post eder. ngtcp2 çalışırken `connection.reading` ayarlıdır ve `flush` hemen döner; `read_packet` ve zamanlayıcı onun ardından flush eder.
- **Giden baytlar asla yer değiştirmemeli.** QUIC işaretçi tutar. Yalnızca QUIC yazmadıysa son parçaya eklenir; parça serbest bırakma tam bir ack'i bekler.
- **Akış kontrolü elle yapılır.** Alınan her bayt tüm yollarda geri verilmelidir (`ngtcp2_conn_extend_max_stream_offset` ve `ngtcp2_conn_extend_max_offset`), yoksa bağlantı takılır. Yüklemeler akış pencerelerini yalnızca disk baytları aldıktan sonra, bir üye de çok çağrısı çalışırken bağlantı penceresini ancak onlar cevaplanınca geri alır (geri basınç (backpressure) budur). Payı bir kez geri verilmiş baytlar `credited` içinde sayılır; iki kez vermek pencereyi fazla açardı.
- **Sahte kontrol akışı.** nghttp3, WebTransport'a hazır yapamadığı SETTINGS'i yazar; bunlar atılır ve `control_bytes()` elle yazılır. Bir ayar eklerseniz `kSettings`'e ekleyin.
- **Bir oturum için CONNECT akışı açık olmalıdır.** `h3_never` okuyucusu onu açık tutar. O akışı kapatmak oturumu bitirir; bir veri akışını kapatmak bitirmez.
- **Sınırlar bağlantıyı kapatır.** Çok fazla kuyruklanmış çağrı, çok büyük paket, okunmayan akış, çok büyük head: hepsi `closing`'i ayarlar ve oyuncu gider.
- **`h3_end_headers` içindeki kontrol sırası.** `options.rooms` false ise her CONNECT 404 alır (yalnızca üyelere açık sunucu asla oturum vermez).
- **Oda biletleri döngü iş parçacığında kontrol edilir** (`rooms::socket_accept`), modül anahtarları ve bir odanın çağrıları ise havuza gider. Oda kontrolü yavaşlarsa döngü takılır.
- **Datagramlar tasarım gereği kayıplıdır.** Yalnızca durum, ping ve senkron paketleri onları kullanır; ulaşması gereken yeni bir paket türü eklerseniz bunu `deliver` içindeki listeye eklemeyin.
- **Datagram sınırı ve boyutu.** `kMaxDatagram`'ın üstündeki bir datagram akıştan gider, yoksa tek bir pakete sığmayabilir.
- **Retry sunucuyu korur.** 64'ün üstünde el sıkışmada veya tek adresten 16'da istemciler adreslerini kanıtlamak zorundadır. Kötü bir belirteç sessizce atılır.
- **Sertifika hash'i yalnızca sabitlenebilir bir sertifika için yayımlanır** (kendi kendine imzalı, EC, en fazla 14 gün). Aksi halde `certificateHash` null olur ve tarayıcılar normal, güvenilir bir sertifikaya ihtiyaç duyar.
- **Bind hataları.** Başlık, port bağlanamazsa yapıcının (constructor) fırlattığını söyler, ama bağlama `run()` içinde olur (belirsiz: `UdpSocket::bind`'ın başarısızlıkta ne yaptığı; `run` içinde yakalanmaz).
- **`info()` globaldir.** Süreç genelinde tek bir değer; yalnızca üyelere açık sunucu (`rooms = false`) onu yayımlamaz.
- **`stop()` biraz yavaştır.** 2 saniyelik zamanlayıcı tarafından fark edilir.
- **Çağrı kuyruğu oturum başınadır ve seridir**, modüller için de odalar için de. Yavaş bir çağrı arkasındakileri geciktirir, yalnızca bir odanın move, ack ve pong paketleri geçer; dolu bir havuz çağrıyı atar.

## Nasıl değiştirilir

1. **Yeni bir ayar veya sınır ekleme.** `server.cpp`'nin başına bir `constexpr` ekleyin, sınırın uygulandığı yerde kullanın (örneğin çağrılar için `take_room_packet`, tamponlar için `deliver`). Tarayıcıya bildirilmesi gerekiyorsa `kSettings`'e bir çift ekleyin (tipindeki `11` dizi boyutu da değiştirilmelidir).
2. **Kaybolabilen yeni bir paket türü ekleme (datagram).** Paketi `plugins/replica.hpp` içinde bir tür baytıyla tanımlayın, sonra `deliver` içindeki koşula ekleyin. `kMaxDatagram`'ın altında tutun.
3. **Yeni bir CONNECT yolu ekleme (yeni bir oturum türü).** `server.hpp`'ye bir `constexpr` yol ekleyin, `h3_end_headers` içindeki kontrole ekleyin, `accept_modules` gibi bir kabul fonksiyonu yazın (veritabanı işi için havuz, sonra `Session` oluştur, `state.sessions` içine kaydet, döngüye post eden bir hub kanalı yap, `session = true` ile `respond` et) ve `Server::run`'ın kontrol zamanlayıcısına biten oturumları bulmayı öğretin. Yeni oturumu `take_room_packet` içinde ele alın.
4. **Yeni bir ALPN ekleme (başka türde bir istemci).** `select_alpn`'i genişletin, bağlantının `quic_recv_stream_data` içinde nasıl sınıflandırılacağına karar verin (`peer` şimdi -1/0/1'dir, yani yeni bir değere veya bir bayrağa ihtiyacınız var) ve `take_peer_data` gibi bir işleyici yazın.
5. **Dosya aktarımlarını yeni bir yerden sunma.** `Options::files` imzasına (head, peer, secure, `StreamContext`, `body_size`) sahip, bir `Exchange` veya hata `Response`'u döndüren bir fonksiyon yazın ve `Server`'ın oluşturulduğu yerde (`main.cpp`) `.files` olarak verin. Çerçeveleme, akış kontrolü ve cevap mantığı zaten `take_file_data`, `pump_file` ve `file_answer` içindedir.
