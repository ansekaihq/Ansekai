# backend-webtransport: modül dizini

## Bu modül nedir, basitçe

**Ansekai** bir oyun backend'idir: oyun istemcilerinin hesap, veri, oda, dosya gibi işler için konuştuğu sunucu. **Oda** (room), oyuncuların katıldığı çalışan bir maçtır. **Modül** (module), bir oyunun tek bir özelliğidir (data, realtime, storage, plugins, rooms...). **Tsunagi**, Ansekai'nin üstünde durduğu io_uring ağ motorudur; bu modüle olay döngüsünü (loop) ve UDP soketini o verir. **main** ve **node**, bir sunucu filosundaki rollerdir; filodaki her sunucuya **member** (üye) de denir.

Bu modül sunucuya ulaşmanın bir yolu daha ekler: **WebTransport**. WebTransport = HTTP/3, HTTP/3 QUIC üstünde, QUIC de UDP üstünde çalışır. Tarayıcı bunu kullanabilir. Böylece tarayıcı oyunu, yerel (native) oyunun TCP + UDP ile aldığını alır: güvenilir bir akış (stream) ve kaybolabilen datagramlar.

Modül iki dosyadır: küçük bir genel başlık (`server.hpp`) ve büyük bir gerçekleme (`server.cpp`). **ngtcp2** (QUIC), **nghttp3** (HTTP/3) ve **OpenSSL** (TLS 1.3) kullanır.

Aynı `Server` sınıfı üç iş yapar:

1. **Oda oturumları** (CONNECT yolu `/api/rooms/webtransport`): tarayıcıdaki oyuncu bir bilet (ticket) ile odaya girer. Durum, ping ve sync paketleri datagram olarak gider; gerisi tek bir akışta.
2. **Modül oturumları** (CONNECT yolu `/api/webtransport`): WebSocket `/api/socket`'in ikizi. İstemci çağrı yollar, sunucu onları sırayla birer birer çalıştırır, cevabı akışta döner. Realtime Database değişiklikleri de buraya gelir. Dosyalar ek akışlarda taşınabilir.
3. **Üye çağrıları** (ALPN `ansekai-peer/2`): filodaki diğer sunucular bu sunucuyu düz QUIC ile çağırır. Bir çağrı = başında üyenin adı ve imzası olan bir tam akış, cevap aynı akışta döner.

## Sistemde nerede durur

```
  tarayıcı (WebTransport)           diğer üyeler (ALPN ansekai-peer/2)
          |  UDP/QUIC                         |  UDP/QUIC
          v                                   v
   +--------------------- webtransport::Server ----------------------+
   |   bir Tsunagi loop thread'i  +  8 thread'lik havuz (veritabanı) |
   +--+----------+-----------+------------+------------+-------------+
      |          |           |            |            |
      v          v           v            v            v
 rooms::socket_  players::   players::   storage::    network::peers::
 accept /        socket_     socket_     open_tunnel  answer_request
 session_message accept      message     (dosyalar)   (üye çağrıları)
 (oda oturumu)   (modül      (modül
                 oturumu)    çağrısı)
```

Modülü kim çağırır:
- `main.cpp`, bir TLS sertifikası ve `webtransport_port` ayarlıysa oyuncular için bir `Server` kurar (rooms açık, files açık).
- `network::peers::serve_quic` (`network/peers.cpp` içinde) yalnız-üye bir `Server` kurar (`rooms = false`, `peers = &router`, `member` bir çağrının imzasını doğrular).
- `rooms.cpp` ve `players/routes.cpp` (route `GET /api/link/webtransport`), istemciye port ve sertifika özetini (hash) söylemek için `webtransport::info()` çağırır.

Modülün çağırdıkları: `rooms::socket_accept`, `rooms::socket_quick`, `rooms::session_message`, `rooms::socket_closed`, `players::socket_accept`, `players::socket_message`, `players::clients_stopped`, `network::peers::answer_request`, `network::peers::busy_answer`, seçeneklerdeki `files` fonksiyonu (`main.cpp`'de `storage::open_tunnel`), `auth::sha256_hex`, `limits::source_of`, `core::Places` ve realtime hub (kanallar).

## Dosyalar

| Dosya | İçinde ne var | Ayrıntılı notlar |
|---|---|---|
| `backend/include/ansekai/webtransport/server.hpp` | Genel yüz: `kPath`, `kModulePath`, `Options`, `Server`, `info()` | [part-1.md, başlık](part-1.md#kpath), [Options](part-1.md#struct-options), [Server](part-1.md#class-server), [info](part-1.md#nlohmannjson-info) |
| `backend/src/webtransport/server.cpp` | Sunucunun tamamı: sabitler, yardımcılar, veri yapıları, QUIC ve HTTP/3 callback'leri, dosya akışları, üye çağrıları, yazıcı `flush`, bağlantı kurulumu | [part-1.md](part-1.md#baştan-sona-nasıl-çalışır) ve aşağıdaki girdiler |
| `backend/src/webtransport/ARCHITECTURE.tr.md` | Modül nasıl kurulu, akışlar, thread'ler, hatalar, testler, tarifler | [../../../backend/src/webtransport/ARCHITECTURE.tr.md](../../../backend/src/webtransport/ARCHITECTURE.tr.md) |

`server.cpp` içindeki girdiler (hepsi [part-1.md](part-1.md) içinde):

| Semboller | İçinde ne var | Bağlantı |
|---|---|---|
| Sabitler, `kSettings`, `kFakeControlStream` | Sınırlar ve HTTP/3 sayıları | [sabitler](part-1.md#dosyanın-başındaki-sabitler), [tablo](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| `put_varint`, `take_varint`, `cid_key`, `random_bytes`, `now_ns` | Küçük yardımcılar | [put_varint](part-1.md#put_varintout-value), [take_varint](part-1.md#take_varintdata-position-value) |
| `Outgoing`, `Session`, `Stream`, `Connection`, `Server::State` | Veri yapıları | [Outgoing](part-1.md#struct-outgoing), [Session](part-1.md#struct-session-isim-alanı-ansekaiwebtransport), [Stream](part-1.md#struct-stream), [Connection](part-1.md#struct-connection), [State](part-1.md#struct-serverstate) |
| `deliver`, `take_room_packet`, `end_session`, `session_of` | Oyuncuya giden ve gelen paketler, oturumlar | [deliver](part-1.md#deliverconnection-session-packet), [take_room_packet](part-1.md#take_room_packetconnection-session-packet) |
| `file_stream`, `file_answer`, `pump_file`, `open_file`, `take_file_data` | Akışlarda dosya aktarımı | [pump_file](part-1.md#pump_fileconnection-stream_id), [open_file](part-1.md#open_fileconnection-stream_id-stream-head) |
| `take_webtransport_data`, `take_stream_data` | Akış baytları: akışın türü, çerçeveleme | [take_stream_data](part-1.md#take_stream_dataconnection-stream_id-data-size-fin) |
| `h3_*`, `respond`, `open_h3`, `accept_modules`, `run_call` | HTTP/3 ve iki oturum türü | [h3_end_headers](part-1.md#h3_end_headers), [accept_modules](part-1.md#accept_modulesconnection-stream_id-query), [run_call](part-1.md#run_callstate-session_id) |
| `take_hello`, `answered`, `take_peer_data` | Üye çağrıları | [take_hello](part-1.md#take_helloconnection-stream), [take_peer_data](part-1.md#take_peer_dataconnection-stream_id-data-size-fin) |
| `lane_of`, `held_by`, `let_heaviest_go` | Havuzdaki ve bellekteki paylar | [lane_of](part-1.md#lane_ofip-game), [let_heaviest_go](part-1.md#let_heaviest_gostate) |
| `quic_*` callback'leri, `quic_callbacks`, `get_conn` | ngtcp2 callback'leri | [QUIC callback'leri](part-1.md#quic-callbackleri-quic_recv_stream_data--quic_handshake_completed), [quic_callbacks](part-1.md#quic_callbacks) |
| `path_of`, `arm_timer`, `flush`, `drop`, `read_packet` | Yazıcı ve bağlantının ömrü | [flush](part-1.md#flushconnection), [drop](part-1.md#dropconnection), [read_packet](part-1.md#read_packetconnection-data) |
| `send_retry`, `accept_connection`, `take_datagram`, `select_alpn` | Yeni bağlantılar ve ALPN | [accept_connection](part-1.md#accept_connectionstate-data-from), [take_datagram](part-1.md#take_datagramstate-data-from), [select_alpn](part-1.md#select_alpn) |
| `make_certificate`, `certificate_hash` | Kendinden imzalı sertifika ve özeti | [make_certificate](part-1.md#make_certificatecontext), [certificate_hash](part-1.md#certificate_hashfile) |
| `Server::Server`, `~Server`, `run`, `stop`, `info` | Genel üyeler | [Server::Server](part-1.md#serverserveroptions), [run](part-1.md#serverrun), [stop](part-1.md#serverstop) |
| Tuzaklar ve tarifler | Isıran şeyler, nasıl değiştirilir | [Isıran şeyler](part-1.md#ısıran-şeyler), [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir) |

## Anahtar kavramlar

- **Oturum (session)**: bir WebTransport oturumu bir HTTP/3 CONNECT isteğidir. O akış açık kaldığı sürece yaşar. Bir bağlantı en çok `kMaxSessions` (4) oturum taşır.
- **Datagram**: güvenilir olmayan bir QUIC mesajı. Yalnız durum, ping ve sync paketleri bunu kullanır.
- **Veri akışı (data stream)**: oyuncunun oturum içinde açtığı ilk çift yönlü akış; güvenilir paketler buraya gider, varint uzunlukla çerçevelenir.
- **CID**: QUIC bağlantı kimliği. Sunucu CID'den bağlantıya bir harita tutar.
- **ALPN**: TLS'te konuşulan protokol adı: tarayıcı için `h3`, üyeler için `ansekai-peer/2`.
- **Retry**: istemcinin adresinin gerçekten kendisinin olduğunu durum tutmadan doğrulayan kontrol; aynı anda çok el sıkışma varken istenir.
- **Üyenin selamı (hello)**: bir çağrının başındaki ad ve imza; yalnızca bağlantının iki ucunun paylaştığı bir gizli değer üzerindedir. Ondan önce bağlantı en çok 64 KB tutar ve selamsız 5 sn sonra kapanır.
- **Paylar**: bir adresin 256 bağlantısı, bir oyunun ya da üyenin havuz thread'lerinin yarısı vardır; bütün bağlantılar birlikte 512 MB'tan fazla tutunca en ağırlar gider.
- **Outgoing**: baytları yer değiştirmeyen tampon; çünkü QUIC yolladığı baytlara işaretçi tutar.
- **Her şeyin sahibi tek thread**: loop thread'i. Diğer thread'ler `loop->post` kullanır ve nesneyi id ile yeniden arar.
- **Akış kontrolü elle**: alınan her bayt QUIC'e geri verilmeli, yoksa bağlantı kilitlenir.
- **Sertifika özeti (hash)**: kısa ömürlü kendinden imzalı sertifikayı tarayıcı özetle sabitleyebilir; `info()` bunu yayınlar.

## Yeni gelen için okuma sırası

1. Bu README, sonra [part-1.md](part-1.md#baştan-sona-nasıl-çalışır) içinde "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. Akışlar, thread'ler ve hata yönetimi için [../../../backend/src/webtransport/ARCHITECTURE.tr.md](../../../backend/src/webtransport/ARCHITECTURE.tr.md).
3. Başlık girdileri: [Options](part-1.md#struct-options), [Server](part-1.md#class-server).
4. Veri yapıları: [Outgoing](part-1.md#struct-outgoing), [Session](part-1.md#struct-session-isim-alanı-ansekaiwebtransport), [Stream](part-1.md#struct-stream), [Connection](part-1.md#struct-connection).
5. Bir paketin giriş yolu: [take_datagram](part-1.md#take_datagramstate-data-from), [accept_connection](part-1.md#accept_connectionstate-data-from), [read_packet](part-1.md#read_packetconnection-data), [take_stream_data](part-1.md#take_stream_dataconnection-stream_id-data-size-fin).
6. Oturumlar: [h3_end_headers](part-1.md#h3_end_headers), [accept_modules](part-1.md#accept_modulesconnection-stream_id-query), [take_room_packet](part-1.md#take_room_packetconnection-session-packet), [deliver](part-1.md#deliverconnection-session-packet).
7. Yazıcı: [flush](part-1.md#flushconnection), [drop](part-1.md#dropconnection).
8. Dosyalar ve üye çağrıları: [pump_file](part-1.md#pump_fileconnection-stream_id), [take_peer_data](part-1.md#take_peer_dataconnection-stream_id-data-size-fin).
9. Bir şeyi değiştirmeden önce [Isıran şeyler](part-1.md#ısıran-şeyler), sonra [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir).

İngilizce sürüm: [../../en/backend-webtransport/README.md](../../en/backend-webtransport/README.md).
