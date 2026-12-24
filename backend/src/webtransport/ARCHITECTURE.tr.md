# ARCHITECTURE: webtransport (tarayıcılar ve üyeler için QUIC / HTTP/3 sunucusu)

Önce kelimeler. **Ansekai** oyun backend'idir. **Tsunagi**, onun üstünde durduğu io_uring ağ motorudur (olay döngüsü, UDP soketi). **Oda** (room) çalışan bir maçtır. **Modül** (module) bir oyunun tek bir özelliğidir (`data`, `realtime`, `storage`, `rooms`...). **main** ve **node** filodaki sunucu rolleridir; filodaki her sunucu bir **member**'dır (üye). **Kanal** (channel), bir istemciye mesaj iten realtime hub nesnesidir. Burada **oturum** (session), bir WebTransport oturumudur (bir HTTP/3 CONNECT isteği). **Datagram**, güvenilir olmayan bir QUIC mesajıdır. **CID**, QUIC bağlantı kimliğidir. **ALPN**, TLS el sıkışmasında seçilen protokol adıdır.

WebTransport = QUIC üstünde HTTP/3, o da UDP üstünde. Bu modül tarayıcılara güvenilir akış + kaybolabilen datagram verir, üyelerin birbirini QUIC ile çağırmasını da sağlar. Fonksiyon fonksiyon ayrıntılı notlar: [guide/tr/backend-webtransport/part-1.md](../../../guide/tr/backend-webtransport/part-1.md). Dizin: [guide/tr/backend-webtransport/README.md](../../../guide/tr/backend-webtransport/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Dosyalar: [../../include/ansekai/webtransport/server.hpp](../../include/ansekai/webtransport/server.hpp) (genel yüz) ve [server.cpp](server.cpp) (geri kalan her şey).

## 1. Parçalar ve nasıl konuşurlar

```
 UDP soketi (Tsunagi loop) -> take_datagram
        |
        +-- sürüm pazarlığı / bilinmeyen sürüm -> cevap
        +-- bilinen CID, aynı adres -> read_packet(connection)
        '-- bilinmeyen CID -> accept_connection (önce belki send_retry, sonra adresinin bir yeri)
                               |
                        ngtcp2 + OpenSSL nesneleri
                               |
   ngtcp2 callback'leri (quic_*) --> quic_recv_stream_data
                               |      |-- ALPN ansekai-peer/2 -> take_peer_data (önce take_hello)
                               |      '-- ALPN h3 ----------> open_h3 + take_stream_data
                               |             |-- Http akışı -> nghttp3 (h3_* callback'leri)
                               |             |       '-> h3_end_headers -> oda oturumu
                               |             |                           -> accept_modules -> modül oturumu
                               |             '-- WebTransport akışı -> take_webtransport_data
                               |                     |-- dosya akışı -> take_file_data / open_file / pump_file
                               |                     '-- paketler -> take_room_packet
                               '--> quic_recv_datagram -> take_room_packet

 flush(connection) her şeyi geri yazar: nghttp3 verisi, kendi akışlar (Outgoing), datagramlar
        -> ngtcp2_conn_writev_* -> send_packet -> UDP; arm_timer
```

Parçalar:
- **Server / Server::State**: loop'un, UDP soketinin, TLS bağlamının, sırların, haritaların (`by_cid`, `connections`, `sessions`, `by_id`), bağlantıların yerlerinin (`core::Places`) ve bir thread havuzunun sahibi.
- **Connection**: bir QUIC bağlantısı; ngtcp2, nghttp3 ve SSL nesneleri, akışları ve oturumları.
- **Stream**: bir QUIC akışı; türü (`Unknown`, `Http`, `WebTransport`, `Ignored`, `Peer`) ilk baytlarından belirlenir.
- **Session**: bir WebTransport oturumu. Oda oturumu (bileti `rooms::socket_accept` kontrol eder) ya da modül oturumu (oyun anahtarını `players::socket_accept` kontrol eder).
- **Outgoing**: kendi akışlar için yer değiştirmeyen bayt tamponu.
- **Callback'ler**: ngtcp2 için `quic_*`, nghttp3 için `h3_*`.
- **Options::files**: dosya aktarımını açan fonksiyon (`storage::open_tunnel`).
- **Options::peers**: üye çağrılarını alan bir `http::Router`. **Options::member** kimin yolladığını doğrular.

Kim kullanır: `main.cpp` (oyuncular), `network::peers::serve_quic` (yalnız üyeler), `rooms.cpp` ve `players/routes.cpp` (`info()`).

## 2. Ana veri akışları

### 2.1 Tarayıcı bir odaya girer

```
 tarayıcı                      sunucu (loop thread'i)                     rooms
   |-- QUIC el sıkışma (h3) ------>|  take_datagram, accept_connection
   |-- CONNECT /api/rooms/webtransport?ticket... -->|  h3_end_headers
   |                             |-- rooms::socket_accept (loop thread'inde) -->|
   |                             |<-- oyun anahtarı ya da ret (401/404) --------|
   |<-- 200 + bitmeyen gövde -----|  Session kurulur, hub kanalı açılır, respond()
   |-- ilk çift yönlü akış (0x41 + oturum id) --> data_stream olur
   |-- paketler (durum/ping/sync datagram, diğerleri akışta çerçeveli)
   |                             |-- girdi, move, ack, pong: rooms::socket_quick, loop'ta gelen kutusuna
   |                             |-- odanın bir çağrısı: kuyruk -> run_call -> havuz: rooms::session_message -> loop->post -> deliver
```

### 2.2 Bir modül çağrısı

```
 istemci -> akış paketi -> take_webtransport_data -> take_room_packet
    -> çağrıyı kuyruğa al (en çok 256 çağrı, kMaxCallBytes) -> run_call (birer birer)
    -> havuz thread'i: players::socket_message(game, ip, channel, call, "webtransport")
    -> loop->post -> deliver(cevap) -> flush -> run_call (sıradaki)
```
Realtime hub'dan gelen itmeler (Realtime Database değişiklikleri) başka thread'lerden gelir: kanal callback'i `loop->post` yapar, sonra `deliver` çalışır.

### 2.3 Akışta dosya aktarımı

```
 çift yönlü istemci akışında ilk bayt 0 -> take_file_data: başı topla (varint uzunluk + baş)
   -> open_file: havuz options.files(head, ip, secure, {loop,pool}, size) çalıştırır
   -> exchange saklanır; yükleme baytları -> pump_file -> exchange->write (akış kontrolü disk baytları aldıktan sonra geri verilir)
   -> exchange->finish -> file_answer (varint ile çerçeveli JSON baş)
   -> indirme: pump_file parça okur, kFileAhead bayt ack bekleyince durur, quic_acked pump_file'ı yeniden postalar
```

### 2.4 Bir üye çağrısı

```
 üye --QUIC ALPN ansekai-peer/2--> take_peer_data
   -> take_hello: [boyut 1][ad][imza 128]; bağlantının ilkini options.member, dışa verilen TLS gizli değeri üzerinden doğrular
   -> FIN gelene dek tüm akışı topla
   -> havuz, member:<ad> şeridi: network::peers::answer_request(router, request, ip)
   -> loop->post: cevabı + FIN'i aynı akışa ekle, pencereyi geri ver (answered), flush
```

### 2.5 Yük altında yeni bağlantı

`accept_connection`, `kMaxConnections`'ta paketleri yok sayar; aynı anda `kRetryAbove` el sıkışmanın üstünde ya da tek adresten `kHandshakesPerAddress` el sıkışmada, hiçbir durum tutmadan önce bir Retry token'ı yollar (adrese ve `retry_secret`'e bağlı, `kRetryTimeout` yaşar). Sonra bağlantı, adresinin `address_limit` yerinden birini alır; yer yoksa paket yok sayılır. 15 saniyede (`kHandshakeTime`) tamamlanmayan bir el sıkışma biter.

## 3. Durum ve nerede durur

- **Yalnız bellekte.** Her şey `Server::State` içinde (bağlantı, CID, oturum haritaları, el sıkışma sayaçları), `Connection` ve `Stream` içinde. Bu modül hiçbir şey kaydetmez.
- **Süreç çapında**: `running_info` (`port` ve `certificateHash` içeren JSON), `info_mutex` ile korunur. Yalnız bir rooms sunucusunun bunu yayınlaması beklenir.
- **Dosyalar**: yalnız TLS sertifikası ve anahtarı (`Server::Server` okur, özetini `certificate_hash` okur). Kendi veritabanı yok; havuz thread'leri veritabanı kullanan modülleri çağırır.
- **Sırlar**: `reset_secret` (stateless reset token'ları) ve `retry_secret` (Retry token'ları), her çalışmada rastgele 32 bayt. Yeniden başlatma bunları geçersiz kılar.
- **Kendi yaptığı sertifika**: `options.certificate` boşsa `make_certificate` bu çalışma için P-256 kendinden imzalı bir sertifika üretir (14 gün).

## 4. Thread'ler ve kilitler

- **Loop thread'i** (`run()`'ı çağıran thread): her `Connection`, `Stream` ve `Session`'ın sahibi. io_uring bu thread'e aittir, o yüzden `Loop` `run()` içinde kurulur.
- **Havuz** (8 thread, kuyruk 4096, şerit başına 256, grup başına 1024 bekleyen iş ve 4 thread): veritabanını ya da bir odanın adımını bekleyen işler (`accept_modules`, `run_call`, `open_file`, `take_peer_data`). Her adres bir şerit, bir oyun ya da üye bir gruptur (`lane_of`); bir odanın oturumu odanın oyununa sayılır (`Session::counts_for`). Sonuç `state.loop->post` ile döner ve bağlantı id ile yeniden aranır (`by_id`, `state.sessions`, `file_stream`). `Connection*` bir thread atlamasında asla saklanmaz.
- **Hub itme thread'leri**: kanal callback'leri loop'a postalar, sonra `deliver` çağırır.
- **Kilitler**: yalnız `info_mutex` (`running_info` için). `stopped`, `stop()`'un her thread'den kurduğu atomik bayraktır.
- **Geç serbest bırakma**: `drop` bağlantıyı hemen unutur ama nesnelerini postalanmış bir işte serbest bırakır, çünkü aynı turdaki bir callback işaretçiyi hâlâ tutuyor olabilir.
- **Okuma callback'inde yazma yok**: örneğin `open_file` meşgul cevabını sonraki tura postalar ve `connection.reading` kuruluyken `flush` hemen döner.
- **Sıralar**: bir `flush` en çok `kMaxRounds` paket yazar, gerisi diğer bağlantıların arkasına postalanır.

## 5. Nasıl bozulur, nasıl toparlanır

- **Sınırlar bağlantıyı kapatır** (`closing` kurulur, sonraki `flush` CONNECTION_CLOSE yollar ve düşürür): çok fazla kuyrukta çağrı, `kMaxRoomPacket` üstü paket, `kMaxStreamBuffer` (onaylanmayanlarla birlikte `kMaxUnacked`) üstü akış tamponu, `kMaxFileHead + 16` üstü dosya başı, bildirilenden fazla yükleme baytı, `kMaxPeerBuffer` üstü üye tamponu, üye bilinmeden önce `kMaxStrangerBuffer`'dan fazlası ya da kötü bir selam.
- **Toplamda çok bellek**: `let_heaviest_go` 2 sn'de bir bütün bağlantılar için tutulanı toplar; `kMaxHeld` (512 MB) üstünde, yarısı kalana kadar en çok tutanlar kapanır.
- **Havuz, şerit ya da grup dolu**: modülün ya da odanın çağrısı düşer (istemci zaman aşımı görür); modül oturumu başlatma 503 döner; dosya açma meşgul döner; üye çağrısı `peers::busy_answer(...)` döner, ya da üyesinin hiçbir şey duymaması daha iyiyse hiçbir şey.
- **İstisnalar**: `options.files` içindekiler yakalanır, loglanır, 500 `internal_error` olarak cevaplanır; oturum açılırken olan 503 döner, bir çağrıdaki yalnızca cevabını kaybettirir.
- **Karşı taraf kapattı**: `read_packet` bağlantıyı, ölümcül hatalarda olduğu gibi, onu bekleyen her şeyle birlikte hemen düşürür. Geç paketler bir bağlantı bulmaz ve bırakılır.
- **Karşı taraf bir akıştan vazgeçti**: bu sunucunun tarafı da biter ve akış unutulur. İstemcinin biten her akışı ona bir yenisini açtırır.
- **İstemci bir oturumun CONNECT'ini bitirir** (`h3_end_stream`): oturum hemen biter ve akışları sıfırlanır, bağlantı diğer oturumları için kalır.
- **Boşta kalma**: QUIC idle zaman aşımı `kIdleTimeout` (30 sn); `run()` içindeki 2 saniyelik kontrol zamanlayıcısı, odası bitmiş ya da oyunu durmuş bağlantıları da kapatır (`rooms::socket_closed`, `players::clients_stopped`).
- **Datagramlar tasarım gereği kayıplıdır**: kuyrukta `kMaxDatagrams` üstü olunca en eskisi atılır.
- **Başlangıç**: sertifika yüklenemezse ya da ngtcp2 OpenSSL'i kullanamazsa `Server::Server` `std::runtime_error` fırlatır; `main.cpp` yakalar ve `webtransport failed` loglar. (unclear: `run()` içinde `UdpSocket::bind` başarısız olursa ne olur; orada yakalanmıyor.)
- **Yeniden başlatma**: tüm bağlantılar kaybolur; istemciler yeniden bağlanmalı. Diskten toparlanacak bir şey yok.
- **stop()**, `kCheckEvery` (2 sn) içinde fark edilir.

## 6. Güvenlik sınırları

- **Güvenir**: ağdan gelen hiçbir şeye. TLS sertifika ve anahtar dosyaları operatörden gelir.
- **Kontrol eder**: en az TLS 1.3; ALPN `h3` (yalnız `rooms` ise) ya da `ansekai-peer/2` (yalnız `peers` ayarlıysa) olmalı, yoksa ölümcül alarm. CONNECT; yöntem `CONNECT`, protokol `webtransport`, yol `kPath` ya da `kModulePath`, `options.rooms` doğru ve oturum sayısı `kMaxSessions` altında olmalı; yoksa 404.
- Oda biletini `rooms::socket_accept`, modül anahtarını `players::socket_accept` kontrol eder (ret durumunda 401/403/400). Modül çağrısı yolu sonra kapıyı uygulayan `players::socket_message`'dan geçer.
- **Adres kanıtı**: istemci adresine bağlı Retry token'ları. Bir adresin (bir IPv6 /64'ü tek adrestir) aynı anda `address_limit` bağlantısı olur ve bir bağlantının paketleri yalnızca açıldığı adresten sayılır.
- **Stateless reset**: `reset_secret`'ten türetilen token'lar.
- **Üyeler**: bir çağrı, üyesinin adı ve bu TLS bağlantısından dışa verilen gizli bir değer üzerindeki imzayla başlar; `options.member` onu gossip'in bildiği anahtarla doğrular (`network/peers.cpp`). Başkası 64 KB'yi geçemez ve `kHelloTime`'dan (5 sn) uzun kalamaz. Çıkarılan ya da artık başka bir anahtarla imzalayan bir üye bağlantılarını iki saniye içinde kaybeder (`options.member_keys`). Çağrıların kendisi `network::peers::answer_request`'e gider.
- **Sertifika özeti** yalnız sertifika kendinden imzalı, EC ve en çok 14 gün geçerliyse yayınlanır (tarayıcının özetle sabitlemeye kabul ettiği).
- **Çerçeve sınırları**: istemciden okunan her boyut kullanılmadan önce kontrol edilir.

## 7. Performans sınırları

| Sınır | Değer |
|---|---|
| Aynı anda bağlantı | `kMaxConnections` 20000, bir adresin `address_limit` 256 |
| Bağlantı başına oturum | `kMaxSessions` 4 |
| Akış / bağlantı penceresi | 1 MiB / 4 MiB |
| İstemcinin aynı anda açık tutabileceği akış | `kMaxStreams` 64 |
| En büyük oyuncu paketi | 64 KiB |
| Oda paketi için datagram sınırı | 1100 bayt (`kMaxDatagram`) |
| Kuyrukta datagram | 256 |
| Oturum başına kuyruktaki çağrı | 256 çağrı ve 4 MiB |
| Bir akıştaki bayt, gönderilmemiş / onaylanmayanlarla | 1 MiB / 4 MiB |
| Bağlantı başına üye çağrısı tamponu | 32 MiB, selamdan önce 64 KiB ve 5 sn; çalışan çağrılar 16 MiB'ı geçince pencere bekler |
| Bütün bağlantıların belleği | 512 MiB, sonra 256 MiB'a inene kadar en ağırlar gider |
| Havuz | 8 thread, kuyruk 4096; bir oyunun ya da üyenin 4 thread'i olur |
| Loop | 1024 giriş, 2048 baytlık 1024 tampon |
| `flush` | çağrı başına en çok 1024 tur, tur başına bir paket |

Bir oturumun çağrıları sıralıdır, bir odanınkiler de; yavaş bir çağrı arkasındakileri geciktirir. Oda bileti kontrolü loop thread'inde çalışır, yavaşlarsa loop durur.

## 8. Nasıl test edilir

Bu modül için C++ birim test dosyası yok (`backend/tests/*_test.cpp` içinde hiçbiri bunu anlatmaz). Uçtan uca `backend/tests/e2e` içinde test edilir:
- `rooms.py`: `test_webtransport` (`aioquic` ister, yoksa atlanır).
- `native.py`: native SDK ile WebTransport üzerinden odalar, datagram olarak girdiler, WebTransport üzerinden her şifre, hibrit anahtar değişimi `X25519MLKEM768` ve oturum sürdürme, WebTransport akışında dosyalar.
- `storage.py`: WebTransport akışında dosya baytları ve yol seçimi.
- `connections.py`: `webtransport` içeren modül kipi listeleri.
- `content.py`: `webtransport` içeren kip döngüsü.
- `storage.py`: `test_file_tunnels` tek oturumda `kMaxStreams`'ten fazla dosya taşır, akışlardan ve yüklemelerden ortasında vazgeçer.
- `security.py`: `test_protocol_limits` (çok el sıkışmada Retry, bir adresten tam 256 bağlantı, üye portunda bir yabancı ve eski bir üye).
- `webtransport_browser.cjs`: gerçek tarayıcı koşusu (`ANSEKAI_E2E_CHROMIUM` ve `playwright-core` ister).
Test koşucusu: `backend/tests/e2e/__main__.py` (bkz. [../../tests/ARCHITECTURE.tr.md](../../tests/ARCHITECTURE.tr.md)).

## 9. Nasıl eklenir / değiştirilir

1. **Yeni sınır ya da ayar**: `server.cpp`'nin başına bir `constexpr` ekle, uygulandığı yerde kullan (çağrılar için `take_room_packet`, tamponlar için `deliver`). Tarayıcıya söylenecekse `kSettings`'e bir çift ekle ve dizi boyutunu değiştir.
2. **Kaybolabilen yeni paket türü**: `plugins/replica.hpp`'de ona bir tür baytı ver, `deliver`'daki koşula ekle, `kMaxDatagram` altında tut. Mutlaka ulaşması gereken paketler bu listeye girmez.
3. **Yeni CONNECT yolu (yeni oturum türü)**: `server.hpp`'ye bir `constexpr` yol ekle, `h3_end_headers`'a ekle, `accept_modules` gibi bir kabul fonksiyonu yaz (veritabanı işi için havuz, sonra `Session`, `state.sessions`'a kayıt, loop'a postalayan hub kanalı, `session = true` ile `respond`), `Server::run`'daki kontrol zamanlayıcısına bitmiş oturumlarını buldur, `take_room_packet`'te ele al.
4. **Yeni ALPN**: `select_alpn`'i genişlet, `quic_recv_stream_data`'nın bağlantıyı sınıflama biçimini değiştir (`peer` şimdi -1/0/1), `take_peer_data` gibi bir işleyici yaz.
5. **Yeni yerden dosya aktarımı**: `Options::files` imzasında bir fonksiyon yaz ve `Server` kurulan yerde (`main.cpp`) `.files` olarak ver. Çerçeveleme, akış kontrolü ve cevaplar `take_file_data`, `pump_file`, `file_answer` içinde zaten var.
6. **Korunacak kurallar**: bağlantılara yalnız loop thread'inde dokun; alınan her baytı akış kontrolüne geri ver; `Outgoing` içinde baytları oynatma; `drop`'ta geç serbest bırak; Unreleased altına `CHANGELOG.md` satırı ekle.
