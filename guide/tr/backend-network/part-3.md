# backend-network — bölüm 3: quic_client.cpp, releases.cpp, copies.cpp, life.cpp, rollouts.cpp, updating.cpp

## Bu bölüm ne anlatıyor

Ansekai bir oyun backend'idir. Bir Ansekai kurulumu bir **sunucudur** (server). Sunucular birleşerek bir **ağ** (network) oluşturur. **Main**, ağın sahibi olan ve sürümleri (release) imzalayan tek sunucudur. **Node**, ağdaki diğer her sunucudur. **Member** (üye), ağın herhangi bir sunucusudur (main veya node). **Home**, bir oyunun yaşadığı üyedir; **room** (oda) ise canlı bir oyun oturumudur. **Tsunagi**, Ansekai'nin üzerine kurulduğu io_uring ağ motorudur. **Release** (sürüm), Ansekai'nin imzalı ve numaralı bir yapısıdır (bir `.tar.gz` paketi ile imzalı bir manifest). **Gossip**, üyelerin birbirine sürekli gönderdiği küçük "yaşıyorum, şu sürümü çalıştırıyorum" mesajıdır.

Bu bölümde dört dosya var. Hepsi tek bir soruya cevap verir: "yeni bir Ansekai sürümü, çalışan oyunları öldürmeden main'den her node'a nasıl ulaşır?"

- `quic_client.cpp` küçük bir QUIC istemcisidir (client). Üyeler birbirine UDP üzerinden çağrı göndermek için bunu kullanır (bağlantıların sahibi olan `peers.cpp` için bölüm 2'ye bakın).
- `releases.cpp`, bir üyenin kendi güncel imzalı sürümünü (manifest, anahtarlar, paket) dağıttığı ve main'in bir node'dan sürümü almasını istediği HTTP route'larının kümesidir.
- `rollouts.cpp` yalnızca main üzerinde çalışır. Node'ları tek tek dolaşan (önce bir canary, sonra dalgalar halinde) ve her birinden en yeni sürümü almasını isteyen bir arka plan döngüsüdür.
- `updating.cpp`, tek bir sunucunun "güncelleme yapmak üzereyim" durumudur. `release.sh` / `ansekai-release` ile (dışarıdaki kurulum betikleri) küçük dosyalar üzerinden konuşur ve oda koduna yeni oda açmayı bırakmasını, eski odaları bir son tarihte (deadline) kapatmasını söyler.

Header dosyaları `backend/include/ansekai/network/` içindedir (`quic_client.hpp`, `releases.hpp`, `rollouts.hpp`, `updating.hpp`).

## Baştan sona nasıl çalışır

```
admin / install.sh --release on main
   |  writes latest.json (+ .sig) into releases_path
   v
rollouts::run (main only, every rollout_check_seconds)
   step(): latest() newer than rollouts table?  -> open_rollout()  (rollouts + rollout_members rows)
           for every open member: removed? done (gossip shows release for a while)? follow()?
           first the canary: ask() it
           later waves: ask() up to `wave` nodes at once
   ask() --POST /api/network/release/take (ticket "-","-")--> node: releases.cpp take()
                                                          writes update_path/take.json
                                                          the systemd unit runs `ansekai-release take` as root
                                                          it fetches GET /api/network/release and /release/package
                                                            (from releases.cpp, any member with the network key)
                                                          verifies signatures against its own root key, installs
   node: updating::refresh (every tick) reads update_path/request.json
        -> active: no new rooms, empty rooms close, rooms close at the deadline
        -> writes status.json (rooms left)
   follow() --GET /api/network/release/take--> take_state() (state of take-state.json)
   node restarts on the new release -> gossip says "1.x · release N" -> main marks it done
```

Adım adım:

1. Main bir sürümü imzalar. `install.sh --release`, releases klasöründeki `latest.json` dosyasını bu sürüme yönlendirir.
2. `rollouts::run` her `rollout_check_seconds` saniyede bir uyanır ve `step` çağırır. `latest.json` içindeki `sequence`, `rollouts` tablosundaki herhangi bir satırdan büyükse `open_rollout` yeni bir rollout (kademeli dağıtım) oluşturur. Node'lar, home oldukları oyun sayısına göre sıralanır (en azı önce), dolayısıyla ilk sıradaki canary olur.
3. Canary tek başına istenir. Gossip onun sürümü çalıştırdığını gösterdiğinde (software metni `· release N` içerir ve N en az sequence kadardır) `done` olur.
4. Canary `canary_minutes` kadar çalıştıktan sonra main aynı anda en fazla `wave` node ister.
5. Bir node, özel bir ticket (user `-`, game `-`) taşıyan bir çağrıyla istenir. Bunu yalnızca bir node kabul eder (`from_main`). Node `take.json` dosyasını yazar. Gerçek kurulumu dışarıdaki bir program (systemd unit) root olarak yapar. Sunucunun kendisi hiçbir şey kurmaz.
6. Node hazırlanırken `updating::refresh`, dışarıdaki betiğin yazdığı `request.json` dosyasını okur ve node "updating" (güncelleniyor) moduna girer.
7. Bir node başarısız olursa rollout `failed` olur ve admin o node'u yeniden deneyene ya da atlayana kadar durur. Daha yeni bir sürüm tüm rollout'un yerini alır.

## Dosyalar

### `backend/include/ansekai/network/sockets.hpp` ve `backend/src/network/sockets.cpp` — zamanında biten soketler

Üyeler arasındaki bir sokette bloke eden işler. Karşı taraf ya da bir ad sunucusu ne yaparsa yapsın her fonksiyonun biteceği bir zaman vardır. `peers.cpp`, `quic_client.cpp`, `gossip.cpp` ve `network.cpp` kullanır; `tests/members_test.cpp` içinde test edilir.

#### Sabitler (sockets.cpp)

- `kStalled` = 5 s: karşı taraf bu süre boyunca tek bayt almadıysa yazma vazgeçer.
- `kProbeAfter`, `kProbeEvery`, `kProbes` = 15 s, 5 s, 3: sessiz bir bağlantının keepalive ayarı.
- `kUnacknowledged` = 10.000 ms: gönderilen baytların karşı taraftan ses beklediği süre (`TCP_USER_TIMEOUT`).
- `kMaxLookups` = 256: aynı anda bir ad sunucusunu bekleyen thread.

#### `struct Address`, `Found`

`Address`, boyutuyla birlikte bir soket adresidir. `Found`, bir aramanın verdiğidir: adreslerin listesi; adın adresi yoksa boş; ad sunucusu cevap vermediyse hiçbir şey.

#### `lookup(host, port, type, family)`

Bir `Found` future'ı verir. Bir IP ad sunucusu istemez ve hemen hazırdır. Bir ad, kendi promise'inden başka hiçbir şeye dokunmayan ayrı bir thread'de `getaddrinfo` ile aranır; çağıran istediği kadar bekler ve ayrılır.

#### `connect(host, port, until)`

Host'u arar ve adreslerini bloke etmeyen bir connect ile sırayla dener; her birine kalan süreden bir pay düşer, böylece her şeyi yutan bir adres sonrakilere fırsat bırakır. `TCP_NODELAY` ve `watch` ayarlar. Tanımlayıcıyı ya da -1 döner.

#### `watch(fd)`

Keepalive ve `TCP_USER_TIMEOUT`: haber vermeden giden bir taraf fark edilir.

#### `write_all(fd, data, until)`

Her şeyi yazar. Süre bittiğinde, karşı taraf `kStalled` boyunca hiçbir şey almadığında ya da bağlantı koptuğunda false döner; o zaman baytların bir kısmı yolda olabilir ve arkalarından hiçbir şey gelemez.

#### `read_all(fd, data, size, until)`

Tam bu kadar bayt okur. Zaman verilmezse bağlantı yaşadıkça bekler, `shutdown` onu uyandırır.

#### `addresses`, `left`, `wait_for` (anonim namespace)

`Found` olarak `getaddrinfo`, bir zamana kadar kalan milisaniye (`poll` için) ve bir sinyalden sonra devam eden tek olaylık bir `poll`.

### `backend/src/network/quic_client.cpp` — kendi thread'inde çalışan QUIC istemcisi, çağrı başına bir stream

QUIC bağlantısı, UDP üzerinde aynı anda birçok bağımsız "stream" (akış) taşıyabilen şifreli bir bağlantıdır. Bu dosya TLS için OpenSSL ile birlikte `ngtcp2` kütüphanesini kullanır. Her `Client` nesnesi tek bir üyeye giden tek bir bağlantıya ve tek bir worker thread'e sahiptir. Bağlantıyla ilgili her şeyi (soketler, zamanlayıcılar, paketler) bu thread yapar. Diğer thread'ler yalnızca bir posta kutusuna (`outbox`) çağrı bırakır ve thread'i bir eventfd ile uyandırır. Her çağrı kendi stream'ini alır, bu yüzden yavaş bir çağrı diğerlerini geciktirmez. Karşı taraf 30 saniye sessiz kalırsa ya da el sıkışma (handshake) başarısız olursa istemci kendini ölü olarak işaretler ve çağıran bir sonraki çağrı için yenisini oluşturur.

ALPN adı (TLS içindeki protokol etiketi) `ansekai-peer/2` olup header'da `kAlpn` olarak tanımlıdır. `webtransport/server.cpp` içindeki sunucu tarafı, gelen ALPN'i `kAlpn` ile karşılaştırarak bunun bir tarayıcı/h3 istemcisi değil bir peer olduğunu anlar.

#### Sabitler (dosyanın başı)

- `kCidSize = 18`: istemcinin ürettiği QUIC bağlantı kimliklerinin (connection id) uzunluğu.
- `kMaxPacket = 1452`: istemcinin gönderdiği en büyük UDP yükü; aynı zamanda gönderim tamponunun boyutu.
- `kMaxAnswer = 32 MiB`: bundan büyük bir cevap atılır (çağrı hiçbir şey döndürmez).
- `kWindow = 16 MiB`: stream başına akış kontrolü penceresi (tüm bağlantı için bunun 4 katı).
- `kIdleTimeout = 30 s`: QUIC boşta kalma zaman aşımı.

#### `now_ns()` (anonim namespace)

`ngtcp2_tstamp` olarak, nanosaniye cinsinden sabit saat (steady-clock) zamanını döndürür. ngtcp2 zamanı çağıranın vermesini ister. Dosyanın her yerinde kullanılır.

#### `random_bytes(data, size)`

Belleği OpenSSL'in `RAND_bytes` fonksiyonuyla doldurur. Bağlantı kimlikleri, sıfırlama token'ları (reset token) ve `rand` callback'i için kullanılır.

#### `client_context(verify)`

Paylaşılan bir TLS bağlamı (`SSL_CTX`) döndürür. `std::call_once` ile bir kez oluşturulan iki tane vardır: `checking` (sunucu sertifikasını sistemin güven deposuna karşı doğrular) ve `trusting` (doğrulama yok; gerçek sertifikası olmayan bir geliştirici makinesi için). İkisi de en az TLS 1.3 ister. Ayrıca `ngtcp2_crypto_ossl_init()` fonksiyonunu bir kez çağırır. Bağlamlar hiçbir zaman serbest bırakılmaz (süreç boyunca yaşarlar).

#### `struct Call` (`ansekai::network::quic` içinde)

Cevabını bekleyen tek bir istek. Alanlar: `promise` (paylaşılan; cevabı ya da bir `peers::Missed` taşır, çağıran bunu bekler), `request` (gönderilecek baytlar), `written` (stream'e şimdiye kadar verilen bayt sayısı), `blocked` (stream penceresi dolu, karşı taraf büyütene kadar bekle), `over` (cevabını aldı ya da almayacak), `answer` (şimdiye kadar toplanan baytlar). İstek, stream kapanana kadar yerinde durur: ngtcp2 kaybolan bir paketi bu baytlardan yeniden gönderir, bu yüzden biten bir çağrı `streams`'ten daha erken çıkmamalıdır.

#### `struct Client::State`

Tek bir bağlantının tüm verisi: `host`, `port`, `verify`, atomik bir `alive` bayrağı, `full` (karşı taraf şu an başka stream'e izin vermiyor), UDP soketi `fd`, eventfd `wake`, worker `thread`, bir `mutex` ve `outbox` deque'si (diğer thread'lerin mutex altında dokunabildiği tek şeyler) ile isteklerinin toplamı `outbox_bytes`, `make_hello` (imzalayan fonksiyon) ve `hello` (bu bağlantı için yaptığı), `streams` (stream id'den `Call`'a harita, yalnızca worker dokunur), ngtcp2 bağlantısı `conn`, OpenSSL `ssl`, kripto yapıştırıcısı `crypto`, `ref` (ngtcp2'nin SSL nesnesinden bağlantıyı bulmak için kullandığı nesne), yerel ve uzak adresler ve `ready` (el sıkışma tamamlanınca ayarlanır).

Yıkıcı (destructor) ngtcp2 bağlantısını, SSL nesnesini (önce uygulama verisini temizleyerek), kripto bağlamını serbest bırakır ve iki dosya tanıtıcısını da kapatır. `State` bir `shared_ptr` ile tutulur ve worker thread de bir tane tutar, bu yüzden gerekirse `Client`'tan daha uzun yaşar.

#### `get_conn(ref)`

ngtcp2_crypto için callback: `ref` verildiğinde bağlantıyı (`State::conn`) döndürür. TLS katmanı yalnızca SSL nesnesini bildiği için gereklidir.

#### `settle(call, answer)`

Bir çağrıya cevabını ya da neden cevapsız kaldığını bir kez verir: stream'inde sonra ne gelirse gelsin hiçbir şey değişmez.

#### `on_stream_data(...)`

Bir cevabın baytları geldiğinde ngtcp2'nin çağırdığı callback. Önce akış kontrolü kredisini geri verir (`ngtcp2_conn_extend_max_stream_offset` ve `ngtcp2_conn_extend_max_offset`), böylece gönderen devam edebilir. Stream bitmemiş bir çağrıya aitse baytları ekler. Cevap `kMaxAnswer` değerini aşacaksa çağrı `Unanswered` olarak biter, baytları gider ve stream kapatılır (`ngtcp2_conn_shutdown_stream`). FIN bayrağı ayarlıysa (stream sonu) çağıran bütün cevabı alır. Çağrının kendisi `on_stream_close`'a kadar `streams` içinde kalır. Her zaman 0 döndürür.

#### `on_stream_close(...)`

Bir stream kapandığında çağrılan callback: iki taraf da bitmiştir ve her bayt onaylanmıştır, ya da stream sıfırlanmıştır. Çağrı yalnızca burada `streams`'ten çıkar ve isteği serbest kalır. Hâlâ bekleyen bir çağrı (FIN olmadan kapanmış) `Unanswered` olarak biter.

#### `on_extend_max_stream_data(...)`

Karşı taraf bir stream'in penceresini yükselttiğinde çağrılan callback. O çağrının `blocked` değerini temizler, böylece `flush` tekrar yazar.

#### `on_handshake_completed(...)`

`ready = true` yapar. `run`, bekleyen çağrılar için stream'leri ancak bundan sonra açar.

#### `on_rand(...)`, `on_new_cid(...)`

`on_rand`, ngtcp2'ye rastgele baytlar verir. `on_new_cid`, ngtcp2 istediğinde yeni bir rastgele bağlantı kimliği ve rastgele bir stateless-reset token üretir.

#### `connect_socket(state)`

Host'u `sockets::lookup` ile arar ve onu `kLookupStep` (50 ms) adımlarla, en çok `kLookupTimeout` (5 s) kadar bekler: bu sırada bırakılan bir istemci hemen biter, çünkü onu bırakan bu thread'i bekler. Her adres için bloklamayan, close-on-exec bir UDP soketi oluşturup `connect()` eder (UDP için bu yalnızca uzak adresi sabitler). Çalışan ilk adres kazanır; `state.remote` içinde tutulur. Ardından `getsockname`, `state.local` alanını doldurur. Arama, soket oluşturma veya connect tüm adreslerde başarısız olursa false döndürür.

#### `path_of(state)`

ngtcp2 çağrıları için `ngtcp2_path` yapısını (yerel ve uzak adres) oluşturur.

#### `start(state)`

Tüm istemci bağlantısını hazırlar. Soketi bağlar, callback tablosunu doldurur (çoğunlukla hazır `ngtcp2_crypto_*` callback'leri ile yukarıdakiler), rastgele bağlantı kimlikleri üretir, ayarları (1452 yük sınırı) ve taşıma parametrelerini (stream pencereleri 16 MiB, bağlantı penceresi 64 MiB, karşı tarafın bize doğru açabileceği stream sayısı **sıfır**, boşta kalma zaman aşımı 30 s) belirler, sonra QUIC sürüm 1 ile istemci bağlantısını oluşturur. Ardından SSL nesnesini oluşturur, ngtcp2 kriptosuyla bağlar, ALPN'i ayarlar (uzunluk baytı artı `kAlpn`) ve TLS kimlik kontrollerini kurar: host bir IP ise sunucu adı olarak gönderilmez ve (`verify` iken) sertifika IP'ye karşı kontrol edilir; bir isim ise SNI gönderilir ve sertifika host adına karşı kontrol edilir. Son olarak istemci oturumunu yapılandırır ve yerel TLS tanıtıcısını bağlantıya bağlar. Herhangi bir hatada false döndürür. Uç durum: `ngtcp2_conn_client_new` sonrasında hata olursa yarım kalmış durum daha sonra `State` yıkıcısı tarafından serbest bırakılır.

#### `flush(state)`

Bekleyen her şeyi yazar: önce el sıkışma paketleri, sonra istek baytları. En fazla 4096 tur döner. Her turda yazılmamış baytı olan ve bloklanmamış ilk stream'i seçer, `ngtcp2_conn_writev_stream` çağırır (FIN bayrağıyla, böylece stream istekten sonra biter) ve kabul edilen baytları sayar. `NGTCP2_ERR_WRITE_MORE` "bu pakete daha fazla yükle" demektir, bu yüzden devam eder. `STREAM_DATA_BLOCKED` veya `STREAM_SHUT_WR` çağrıyı bloklu olarak işaretler ve devam eder. Başka bir hata false döndürür (bağlantı bozuk). 0 yazılması, şimdilik gönderilecek başka bir şey olmadığı anlamına gelir, true döner. Aksi halde paket `send(..., MSG_NOSIGNAL)` ile gönderilir (`send` sonucu yok sayılır; UDP kaybını QUIC halleder). Turlar biterse, stream'siz son bir `ngtcp2_conn_writev_stream` belki yarı dolu olan paketi gönderir: ngtcp2 paket çıkana kadar onun içine yazmayı sürdürür ve ondan önce bağlantıdan başka bir şey istenemez.

#### `say_hello(state)`

El sıkışmadan sonra, ilk çağrıdan önce: bu TLS bağlantısının gizli değerini dışa verir (`kSecretLabel` ile `SSL_export_keying_material`, `kSecretSize` bayt) ve `make_hello`'ya verir. Sonuç `state.hello` içinde kalır. Gizli değer alınamıyorsa ya da bu sunucu imzalayamıyorsa false döner; bağlantı o zaman biter.

#### `fail_all(state)`

`alive = false` yapar ve bekleyen her çağrıyı bitirir: önce stream'lerdekiler `Unanswered` olarak (yalnızca worker'ın verisi), sonra mutex altında `outbox` içindekiler `Unsent` olarak; `outbox_bytes` da 0 olur. Bekleyen her çağıran bağlantının öldüğünü böyle öğrenir.

#### `run(shared)`

Worker thread'in gövdesi. `start` ve ilk `flush` çağrılır; biri başarısız olursa `fail_all` çağrılır ve thread biter. Sonra, `alive` iken döngü:

1. `ready` ise bir kez `say_hello` çağrılır; sonra mutex altında çağrılar `outbox`'tan `streams`'e taşınır; her biri yeni bir çift yönlü stream üzerindedir (`ngtcp2_conn_open_bidi_stream`) ve isteğinin önünde `hello` durur. Karşı taraf henüz daha fazla stream'e izin vermiyorsa durur ve bir sonraki turda tekrar dener. Sonra `full`, açılabilecek stream kalıp kalmadığını söyler.
2. `flush`. Başarısız olursa döngüden çıkılır.
3. Bekleme süresi `ngtcp2_conn_get_expiry` ile hesaplanır (en fazla 1000 ms) ve UDP soketi ile wake eventfd'si üzerinde `poll` yapılır.
4. Uyandırıldıysa eventfd sayacı boşaltılır.
5. Bekleyen tüm UDP datagram'ları `recv` ile okunur ve her biri `ngtcp2_conn_read_pkt` fonksiyonuna verilir. Buradaki bir hata bağlantıyı bitirir.
6. Zamanlayıcı dolduysa `ngtcp2_conn_handle_expiry` çağrılır; bir hata bağlantıyı bitirir.

Sonunda her zaman `fail_all` çağrılır. `Client` yıkıcısı `alive = false` yapar ve eventfd'ye yazar; bu da `poll`'u uyandırır.

#### `Client::Client(host, port, verify, hello)`

State'i oluşturur, çağrıların başı için `hello`'yu saklar, eventfd'yi yaratır (bloklamayan, close-on-exec) ve state'in kendi `shared_ptr`'ini tutan worker thread'i başlatır. `peers.cpp` içindeki `quic_link` tarafından çağrılır. Bağlantı hemen arka planda başlar; yapıcı el sıkışmayı beklemez. (Belirsiz: `eventfd` dönüş değeri kontrol edilmez; başarısız olursa `wake` -1 olur.)

#### `Client::~Client()`

İstemciyi ölü olarak işaretler, thread'i uyandırır ve join eder. Thread döngüsünden çıkana kadar bloklar; uyandırma sayesinde bu hızlıdır.

#### `Client::alive() const`

Bir çağrı daha alıp almadığı: `alive` ve `full` değil. Almıyorsa `peers.cpp` yeni bir istemci yapar; eskisindeki çağrılar bitene kadar sürer. 1.18'e kadar olan bir sunucu bir bağlantıya ömrü boyunca 64 stream verir, bu yüzden orada her 64 çağrı yeni bir bağlantıdan gider.

#### `Client::call(request, timeout)`

Göndermenin tek yolu. Mutex altında `alive` ve bekleyenlerin `kMaxWaiting`'i (64 MiB) aşmayacağı kontrol edilir (değilse hiçbir şey döndürmez) ve outbox'a bir `Call` konur, sonra eventfd'ye yazılır ve future üzerinde en fazla `timeout` kadar beklenir. Tam cevap baytlarını döndürür; zaman aşımı, ölü bağlantı, stream sıfırlanması veya 32 MiB'ı aşan cevap durumunda `std::nullopt` döndürür. İstek stream sonuyla birlikte gönderilir, bu yüzden bütün bir istek olmalıdır (baytları çağıran oluşturur). Uç durum: zaman aşımında çağrı, stream bitene ya da bağlantı ölene kadar worker'ın listelerinde kalır; promise paylaşıldığı için hiçbir şey askıda kalmaz.

### `backend/src/network/releases.cpp` — imzalı sürümü dağıtan ve main'in bir take (alma) emri vermesini sağlayan route'lar

Her üye, en yeni imzalı sürümünü diğer üyelere sunar. Burada hiçbir şeye soran taraf güvenmez: `release.sh` imzaları kendi root anahtarına karşı kendisi doğrular. Dosya ayrıca main'in rollout'unun çağırdığı node tarafındaki "take" route'larını da içerir. Route'lar `ansekai::network::releases::add_routes` ile eklenir (`main.cpp` tarafından çağrılır).

Sabitler: `kKeyHeader = "X-Ansekai-Network-Key"` (ağ anahtarını taşıyan header).

#### `file_text(path)`

Bir dosyanın tamamını ikili modda okur. Açılamazsa hiçbir şey döndürmez. Manifest, imzalar ve anahtarlar için kullanılır.

#### `hex_of(bytes)`

Baytları küçük harfli hex metnine çevirir. İkili imzaları JSON'a koymak için kullanılır.

#### `around(config)`

Bu sunucunun çevresindeki unit'lerin, betiklerin ve ayarların, çalıştırdığı sürümle gelip gelmediği. `install.sh` onları bitirince sürümlerinin sırasını `release_state_path/system` dosyasına yazar. `whole`: o sürüm ya da o zamandan beri geri dönülmüş daha yenisi, ya da sürümden gelmeyen bir sunucu. `unfinished`: dosya daha eskidir ya da `none` der; bir kurulum yarıda kesilmiştir, sonraki alım onu tamamlar. `files`: böyle bir dosya yoktur; daha eski bir `ansekai-release` oraya sürümün yalnızca dosyalarını koymuştur.

#### `signed_manifest(path)`, `most_run(path)`

`signed_manifest`: bir manifest ve `.sig` dosyası yerindeyse gerçek yolu. `latest.json` bağlantısı bir kez izlenir; böylece `release.sh` bağlantıyı çevirirken metin ve imza aynı sürümündür. Sürüm anahtarlarının listesi de aynı şekilde okunur. `most_run`: gossip'in bildiği sunucuların en az yarısı bir manifest'in sürümünü çalıştırıyor mu.

#### `manifest_path(request, config)`

Hangi manifest'in sunulacağını seçer. `want` sorgu değeri, soranın neye ihtiyacı olduğunu söyler: main'in ya da bir admin'in istediği kurulum için `latest`, açılan bir node için `approved`.

- Main'de (`releases_path/latest.json` vardır): `latest` onu alır. `approved`, `rollouts::approved` sonucunun `release-<n>.json` dosyasını alır, ya da hiçbir şey. 1.18'e kadarki bir `release.sh` bir şey söylemez ve başlangıçta bir sürümün yalnızca dosyalarını alır: `rollouts::asking` iken en yenisini alır, o kurulumlar bütündür; aksi halde hiçbir şey almaz.
- Node'da: `release_state_path/manifest.json`, yani kendi kurduğu. `trying` dosyası oradayken (sağlık kontrolü sürüyor) vermez, bir şey söylemeyen birine de; `approved` için yalnızca `most_run` ise verir: main yokken açılan bir node, ağın çalıştırdığını alır, canary'nin denediğini değil.

Hiçbiri yoksa hiçbir şey döndürmez, route 404 ile cevap verir.

#### `release(request, config)`

Route `GET /api/network/release`. Header'ı `network::is_network_key` ile kontrol eder (değilse 403 `wrong_key`). Manifest'i, imzasını, sürüm anahtarları dosyasını (`config.release_keys_path`) ve onun imzasını okur. Biri eksikse: 404 `no_release`. Aksi halde `{manifest, signature (hex), keys, keysSignature (hex)}` JSON'unu döndürür. Manifest tam metin olarak gönderilir, çünkü imza tam baytları kapsar. Mod: Blocking (dosya okuduğu için bir pool thread'inde çalışır).

#### `package(request, context, config)`

Route `GET /api/network/release/package?name=...` (bir stream route'u). Ağ anahtarını kontrol eder (403 `wrong_key`). İsim `ansekai-[A-Za-z0-9._-]+\.tar\.gz` ile eşleşmeli ve `..` içermemelidir (aksi halde 400 `invalid_package`); böylece releases klasörünün dışındaki hiçbir dosyaya ulaşılamaz. `releases_path` altındaki dosyanın boyutunu alır (yoksa 404 `no_package`). Bir `Package` exchange'i döndürür.

#### `from_main(request)`

Bu istek main'den gelen bir çağrı mı? Bu sunucunun rolü `node` ise ve istekte geçerli bir ticket varsa (`homes::read_ticket`) ve ticket'ın user ile game alanları ikisi de `-` ise true. `-`, main'in sistem çağrıları için kullandığı özel ticket'tır (bkz. `rollouts.cpp`, `ask`).

#### `take(request, config)`

Route `POST /api/network/release/take`. Main'den değilse: 404 `not_found` (route'u gizle). Gövde, tamsayı `sequence` ve `id` içeren bir JSON nesnesi olmalıdır (aksi halde 400 `invalid_request`). Gerekirse `update_path` oluşturulur, `{sequence, id}` ile `take.json.part` yazılır ve tek adımda `take.json` olarak yeniden adlandırılır (böylece okuyan yarım dosya görmez). Hata: 500 `not_written`. Başarı: `{}`. Sunucu başka hiçbir şey yapmaz; `take.json` dosyasını izleyen systemd unit, ağın en yeni sürümünü alan `ansekai-release take` komutunu root olarak başlatır. Not: `sequence` yalnızca kaydedilir, araç en yeni sürümü alır; yorum bunun "en fazla bir node'un zaten imzalı olan bir sürümü almasına yol açtığını" söyler.

#### `take_state(request, config)`

Route `GET /api/network/release/take`. Yalnızca main'den (aksi halde 404). `update_path/take-state.json` dosyasını okur (`ansekai-release take` komutunun en son yazdığı: durum, sürüm, son satır). Yoksa ya da JSON nesnesi değilse boş bir nesne kullanılır. `system` alanını `around` ile, `runs` alanını bu sunucunun çalıştırdığı sürümün numarasıyla, `asked` alanını `take.json` dosyasının hâlâ var olup olmadığına göre ayarlar (istenmiş ama henüz başlamamış). JSON'u döndürür.

#### `releases::add_routes(router, config)`

Şunları kaydeder: `GET /api/network/release` (Blocking), `POST /api/network/release/take` (Blocking), `GET /api/network/release/take` (Blocking) ve stream route'u `GET /api/network/release/package`. Lambda'lar `config` nesnesini referansla yakalar, bu yüzden `config` sunucu kadar yaşamalıdır.

### `backend/src/network/copies.cpp` — kilitli kopyaları veren route'lar

`ansekai-backup` her gece bu sunucunun sahibinin anahtarı için kilitlenmiş bir kopyasını `config.copies_path` içine bırakır: `<numara>.age`, hakkında söylenen `<numara>.json` ve imzası. Kopya saklayan sunucular her saat burada sorar (`ansekai-copies`). Bu sunucu bir kopyayı açamaz, değiştiremez, yapamaz ve söylediğine inanılmaz: soran, imzayı sahibinden aldığı bir anahtarla kontrol eder.

- `is_number(text)`: on rakam, başka hiçbir şey. Yalnızca rakamlardan oluşan bir ad klasörden çıkamaz.
- `is_pack(text)`: hex yazılmış bir hash'in 64 harfi, bir paketin adı.
- `refused(request, what, rules)`: ağ anahtarı olmadan 403 `wrong_key`, bir üyenin ihtiyacından sık soran adrese `retryAfter` ile 429. Anahtar her üyededir, içine girilmiş olan böyle tutulur.
- `list(request, folder)`: `GET /api/network/copies`, `{"copies": [{"copy": "<metin>", "signature": "<hex>"}]}`, en yeni önce. Metin bayt bayt gider, imza tam onun üzerindedir. 4 KB'ı aşan, imzası olmayan ya da JSON olmayan etiket atlanır. Kopyası olmayan sunucu boş liste verir.
- `file(request, context, folder, ending)`: `GET /api/network/copies/file?number=`, kilitli dosya, ve `GET /api/network/copies/files?number=`, oyuncu dosyalarını taşıyan paketlerinin listesi. Sayı olmayan her şey için 400 `invalid_copy`.
- `pack(request, context, folder)`: `GET /api/network/copies/pack?name=`, o paketlerden biri. Birçok kopya aynısını anar, bu yüzden bir üye her birini bir kez alır.
- `give(request, context, path)`: bunların herhangi biri stream olarak (`http::stream_file`). 404 `no_copy`, ve adres ya da herkes birlikte izin verilen kadarını alırken `busy`; yer, cevap bitince ya da bağlantı gidince geri verilir.

### `backend/src/network/life.cpp` — bu makine hâlâ sunucu mu

Kopyasından geri getirilmiş ya da taşınmış bir sunucu, eski makineye elektrik dönünce iki makinede birden vardır. İkisinde de adı ve anahtarları vardır ve her biri oyuncuların kayıtlarını alırdı. `ansekai --after-restore` bunun olduğu saniyeyi yenisinin `site_settings.life` alanına yazar. Yani daha sonraki ömür sunucudur.

- `set_aside(config)`: `config.root_path` içinde `restoring` ya da `moved` klasörü var mı. `main` içinde her şeyden önce sorulur; varsa süreç `kOver` (78) ile biter ve veritabanına dokunulmaz.
- `life_at(url, settings)`: tek bir adrese `GET /api/network/life` sorar, en çok 5 saniye ve 8 KB, yönlendirme izlemeden. Ömür yalnızca bu sunucunun kendi anahtarıyla imzalıysa sayılır (`signed_text`: ağ, ad ve ömür), yoksa 0'dır. Cevaptaki kağıt `office::papers::hear`'a gider: kopyadan geri gelen bir main'in anahtarları önceki makineninkilerden farklıdır.
- `moved_on()`: bu sunucunun adına, Cloudflare arkasındaki bir site için 4443 portuna da sorar. Kendisinden sonraki bir ömür log'a tek cümleyle yazılır. Bir kağıt bu main'i kapattıysa da doğru döner.
- `over(database)`: kendi ömrünü okur ve bir kez sorar. `main` onu ağ yüklendikten sonra, faturalama, mailler ve portlardan önce çağırır.
- `run(stop, every)`: tekrar tekrar sorar ve bu sürece bir SIGTERM gönderir; böylece her durdurmada olduğu gibi odalar biter ve bekleyen yazılır. systemd onu bir kez daha başlatır, o başlangıç da `over` içinde biter.
- `add_routes`: soran herkese cevap, bu sunucunun bildiği en yüksek kağıtla birlikte. Hiçbiri sır değildir ve imza ömürden başka bir şey söylemez.

### `backend/src/network/rollouts.cpp` — main'in bir sürümü node'lara taşıyan döngüsü

Yalnızca main üzerinde çalışır. Durumunu, `113_rollouts.sql` migration'ının oluşturduğu iki veritabanı tablosunda tutar:

- `rollouts`: her sürüm `sequence` için bir satır: `version`, `state` (`running`, `paused`, `failed`, `done`, `replaced`), `wave` (varsayılan 5), `canary_minutes` (varsayılan 30), başlangıç ve bitiş zamanları.
- `rollout_members`: rollout başına her node için bir satır: `position` (ilki canary), `state` (`waiting`, `asked`, `done`, `failed`, `skipped`), `progress` (node'un söylediği gibi checking, draining veya installing), `message`, `ask_id`, `asked_at`, `finished_at`.

Sabitler: `kMaxWave = 50`, `kMaxCanaryMinutes = 7 * 24 * 60` (bir hafta), `kSteadyChecks = 30` (kimsenin istemediği bir node, gossip onu bu kadar kontrol boyunca üst üste bu sürümde gösterince biter, yedi buçuk dakika: sağlık kontrolünden geçemeyen de geri dönene kadar sürümü çalıştırır ve o kontrol dakikalar sürebilir). `Health`, `gossip::health()` haritasının kısa adıdır.

#### `struct Release`, `struct Member`

`Release`, `latest.json` içinden `{sequence, version}` bilgisidir. `Member`, okunmuş bir `rollout_members` satırıdır: `name`, `state`, `progress`, `ask_id`, `finished_at` (1970'ten beri ms, bitene kadar 0).

#### `now_ms()`

1970'ten beri duvar saati milisaniyesi.

#### `number(value)`

İsteğe bağlı bir metni (bir veritabanı hücresi) `from_chars` ile `int64_t` değerine çevirir. Eksik ya da sayı olmayan değer 0 verir.

#### `runs(health, name, sequence)`, `steady(name, sequence, on_it)`

`runs`: gossip bir üyeyi duyuyor mu (`dead` değil) ve üye bu sürümü ya da daha yenisini çalıştırdığını söylüyor mu (`protocol::release_of`). `steady`, bunun bu sürüm için üst üste kaç kontrolde böyle olduğunu statik bir haritada sayar ve `kSteadyChecks` sayısından itibaren true döner.

#### `latest(config)`

`releases_path/latest.json` dosyasını okur; `release.sh` onu bir sürüme ancak o sürüm main'in kendisinde cevap verdikten sonra çevirir. Tamsayı `sequence` ve dize `version` içeren bir nesne olmalıdır; aksi halde hiçbir şey döndürmez. `Release` döndürür.

#### `open_rollout(database, release)`

Tek bir transaction içinde: `running`, `paused` veya `failed` olan her rollout'u `replaced` olarak işaretler; yeni bir rollout satırı ekler (`wave` ve `canary_minutes` değerlerini bir önceki en yeni rollout'tan kopyalar, varsayılanlar 5 ve 30); rolü `node` olan her ağ üyesi için bir `rollout_members` satırı ekler; satırlar, home oldukları oyun sayısına (en azı önce), sonra katılma zamanına, sonra isme göre sıralanan `row_number()` ile numaralandırılır. Commit eder ve bir satır yazdırır. Böylece daha yeni bir sürüm, admin'in wave ve canary ayarlarını korur.

#### `set_member(database, sequence, name, state, message)`

Tek bir üye satırını günceller. Yeni durum `done`, `failed` veya `skipped` ise `finished_at` şimdiye ayarlanır, aksi halde temizlenir.

#### `ask(database, sequence, name)`

Bir node'dan sürümü almasını ister: user `-`, game `-` için 60 saniyelik bir ticket ile `homes::call_member(name, "POST", "/api/network/release/take", {sequence, id}, ...)` çağırır. `id`, `now_ms()` değeridir ve bu isteği eski bir istekten ayırt etmek için sonradan kullanılır. Sonuçlar: durum 200 ise state `asked` olur, progress ve message temizlenir, `ask_id` ve `asked_at` saklanır. Durum 404 böyle bir route'u olmayan eski bir yapı demektir: üye `old_build` mesajıyla `failed` olur ve tüm rollout `failed` olur (yorum, `ship.sh` betiğinin sürümü o node'a bir kez götürmesi gerektiğini söyler). Diğer her şey (cevap yok, başka durum) yalnızca `unreachable` mesajını ayarlar; node bir sonraki adımda tekrar istenir.

#### `follow(database, sequence, member, on_it, stays)`

`asked` durumundaki bir node'a ve sürümde kalan her açık node'a (`stays`: üst üste `kSteadyChecks` kontrol) `GET /api/network/release/take` çağırır. Kullanılabilir bir cevap yoksa geri döner ve bekler (kurmak için yeniden başlayan bir node cevap vermez). Bir node ancak unit'leri ve betikleri de o sürümünse `done` olur: `system` alanı `whole`'dur, ya da önceki bir sunucu gibi bundan hiç söz etmez. O zaman:

- sürümde kalan bir node, onu oraya kim getirmiş olursa olsun, `done` olur;
- bu isteğin `id`'siyle gelen `done`, node'un sağlık kontrolünden geçtiği anlamına gelir: `sequence` bu sürüm ya da daha yenisiyse üye `done` olur. `nothing` de aynı şekilde sayılır, node'da sürüm zaten vardır; daha eski bir `release.sh` orada numara vermez, o zaman `on_it` karar verir: gossip onu bu sürümde gösteriyordur ya da kendi cevabı öyle diyordur (`runs`); yeniden başlamanın hemen ardından cevap daha günceldir.

Aksi halde üye ve onunla rollout `failed` olur: `failed` için node'un mesajıyla; sürümde yalnızca dosyalarıyla biten ya da kalan bir node için `ship.sh`'i söyleyen bir mesajla; `held`, `nothing` ve daha eski bir sürümle gelen `done` için (main node'a cevap vermedi, geride kalan bir üye verdi) o kelimeyle; ve node'dan 30 saat önce istenmiş (`kLongestTake`) ama kurulumu bitmiyorsa. Bunların hiçbiri değilse ve durum metni değiştiyse `progress` olarak saklanır. Bu alanları node yazar: başka türde bir alan yok sayılır, durum 40, mesaj 500 baytta `core::start_of` ile kesilir, asla bir harfin içinden değil.

#### `unblock(database, sequence)`

`failed` bir rollout'u, üyelerinden hiçbiri artık `failed` değilse `running` durumuna geri alır (bir retry, bir skip ya da sürüme kendi kendine gelmiş bir node'dan sonra).

#### `members_of(database, sequence)`

Bir rollout'un üyelerini `position` sırasıyla `Member` yapılarına okur.

#### `step(database, config)`

`run` tarafından çağrılan tek bir kontrol. Sırayla:

1. `latest.json` içindeki `sequence`, `rollouts` tablosundaki en büyük değerden yüksekse `open_rollout` çağrılır.
2. `running`, `paused` veya `failed` durumundaki en yeni rollout alınır. Yoksa: geri dön.
3. Gossip `health()` okunur. `waiting`, `asked` veya `failed` durumundaki her üye için: artık `network_members` içinde değilse `skipped` (`removed`) işaretlenir; değilse gossip onu `kSteadyChecks` kontrol boyunca üst üste bu sürümde ya da daha yenisinde gösterdiyse (`runs`, `steady`), ya da `asked` olup gossip'te `dead` değilse `follow` çağrılır. İstenmiş bir node için gossip tek başına beklemeyi hemen bitirmez, sağlık kontrolü sürerken de o sürümü gösterir. Oradaki bir istisna loglanır ve sıradaki üyeyle devam edilir.
4. `unblock` çağrılır.
5. Rollout durumu yeniden okunur; `running` değilse (paused veya failed) yalnızca izler ve geri döner.
6. Her üye `done` veya `skipped` ise rollout `done` işaretlenir ve bir satır yazdırılır.
7. Canary kuralı: henüz kimse `done` değilse, atlanmamış ilk üye `waiting` ise istenir ve geri dönülür.
8. İlk `done` olan üye `canary_minutes` süresinden daha az önce bitirdiyse geri dön (bekle). `done` üyelerden hiçbiri şu an sürümü çalıştırmıyorsa da geri dön: açılıp sonra ölen ya da elle geri alınan bir canary, devam etmek için sebep değildir.
9. Aksi halde `asked` üyelerin sayısı `wave` değerine ulaşana kadar `waiting` üyeler sırayla istenir.

Uç durumlar: `asked` olan bir canary için yalnızca beklenir. `wave` en az 1'dir (`std::max`). Tüm üyeler `skipped` ise all_of kontrolü rollout'u done olarak bitirir.

#### `member_name(body)`

Bir JSON gövdesinin `name` dizgisini okur, yoksa hiçbir şey döndürmez.

#### `admin_rollout(request)`

Route `GET /api/admin/network/rollout`, aynı zamanda değişikliklerin cevap biçimi. Admin değilse: 404. `role`, bu sunucunun `software` değeri ve en yeni rollout'un `rollout` bilgisini (yoksa null) içeren bir JSON döndürür: `sequence`, `version`, `state`, `wave`, `canaryMinutes`, `startedAt`, `finishedAt` ve `members`: her biri için `name`, `state`, `progress`, `message`, `askedAt`, `finishedAt` ve gossip'ten `software`, `status` (duyulmadıysa `unknown`) ve `update` (o node boşaltıyorsa `{deadline, rooms}`, değilse null).

#### `admin_change(request)`

Route `POST /api/admin/network/rollout`. Admin değilse: 404. Aktif (`running`, `paused`, `failed`) bir rollout gerekir, yoksa 409 `no_rollout`. JSON gövdesindeki `action` değerine göre:

- `pause` / `resume`: durumu `paused` / `running` yapar. `failed` bir rollout 409 `rollout_failed` verir (önce node'u düzeltin).
- `retry`: adı verilen node, yalnızca `failed` ise, `waiting` durumuna döner (progress ve message temizlenir). `skip`: adı verilen ve `waiting`, `asked` veya `failed` durumunda olan node `skipped` olur. İsim eksikse ya da eşleşen satır yoksa 404 `member_not_found`. İkisi de sonra `unblock` çağırır.
- `settings`: tamsayı `wave` (1 ile 50) ve `canaryMinutes` (0 ile 10080), aksi halde 400 `invalid_settings`. Mevcut rollout'a uygulanır.
- başka her şey: 400 `invalid_action`.

Sonra `admin_rollout(request)` ile cevap verir.

#### `rollouts::approved(database)`, `rollouts::asking(database)`

`approved`: onaydan geçmiş en yüksek sequence: en az bir `done` node'u olan (ya da hiç node'u olmayan) `done` durumunda bir rollout, ya da bir node'u `canary_minutes` süresinden beri `done` olan `running` durumunda bir rollout. Yoksa hiçbir şey. `asking`: en yeni rollout `running` ve node'larından biri son beş dakikada (`kMayAsk`) `asked` mi oldu, ya da `ask` tam bu anda birini mi çağırıyor: node sürümü veritabanı bilmeden önce isteyebilir. Eski bir araç odaları bitince yeniden gelir ama ilk aldığıyla devam eder, bu yüzden beş dakika yeter. İkisini de `releases.cpp` sorar.

#### `rollouts::run(stop, config)`

`main.cpp` içinde `std::jthread` olarak başlatılan thread gövdesi. Stop gelene kadar döner: kurulum tamamlandıysa, rol `main` ise ve bir ağ kimliği varsa bu thread'in veritabanı bağlantısında `step` çağırır; herhangi bir istisna yazdırılır ("rollout check failed") ve döngü devam eder. Sonra stop token'ı ile `condition_variable_any::wait_for` kullanarak `rollout_check_seconds` kadar uyur, böylece bir stop onu hemen uyandırır. Bir node ya da kurulumu yapılmamış bir sunucu uyumaktan başka bir şey yapmaz.

#### `rollouts::add_routes(router)`

`GET` ve `POST /api/admin/network/rollout` route'larını kaydeder (Blocking mod).

### `backend/src/network/updating.cpp` — "bu sunucu güncellenmek üzere" durumu

Bir sürüm kurulacağı zaman sunucu yeni oyun başlatmamalı ve eskileri bitirmelidir. `release.sh` (dışarıda), güncelleme klasöründe `request.json` yazarak bunu ister. Sunucu bunu her tick'te okur (`main.cpp` içinden: `tick_step("updating", ...)`, `refresh(rooms::running())` çağırır) ve kaç oda kaldığını içeren `status.json` dosyasını geri yazar. Oda kodu (`rooms.cpp`, `rooms/network.cpp`) ve gossip `state()` değerini okur.

Dosyaya yerel veriler: `folder` (güncelleme yolu), `empty_for` (varsayılan 600 s), atomikler `active`, `deadline`, `rooms_left` ve `file_mutex` (ticker ile deadline'ı değiştiren bir admin arasında istek dosyasını korur).

#### `now_ms()`

Duvar saati milisaniyesi.

#### `write_file(path, value)`

JSON'u `path.part` dosyasına yazar ve `path` üzerine yeniden adlandırır, böylece okuyan (`release.sh`) yarım dosya görmez. Yazma hatası sessizce döner (hiçbir şey bildirilmez).

#### `updating::configure(config)`

`update_path` ve `update_empty_seconds` değerlerini saklar. Herhangi bir thread durumu istemeden önce `main.cpp` içinde bir kez çağrılır. Bu olmadan `folder` boştur ve `refresh` hiçbir şey yapmaz.

#### `updating::state()`

Atomiklerden `State{active, deadline, rooms}` döndürür. `deadline`, 1970'ten beri ms'dir; o zaman hâlâ açık olan her oda kapatılır. `rooms.cpp`, `rooms/network.cpp`, `gossip.cpp` ve `network.cpp` tarafından kullanılır.

#### `updating::empty_close()`

Güncellenen bir sunucuda boş bir odanın kapanmadan önce ne kadar kalacağını döndürür (`empty_for`). `rooms.cpp` içinde kullanılır.

#### `updating::refresh(rooms)`

Çalışan oda sayısıyla her tick'te çağrılır. `folder` boşsa geri döner. Kilit altında `request.json` okunur. Tamsayı `deadline` içeren bir nesne değilse (istek yok ya da `release.sh` kurulumdan sonra geri aldı): aktifse inaktif olur ve `status.json` silinir; geri dön. Aksi halde `deadline`, `rooms_left` ayarlanır, `active = true` yapılır ve `rooms`, `deadline` ve `at` (şimdi, ms) ile `status.json` yazılır. `at` zamanı `release.sh` betiğine bu sunucunun hâlâ çalıştığını söyler; eski bir status durmuş bir sunucuya aittir.

#### `updating::set_deadline(value)`

Deadline'ı daha erkene çeker. `network.cpp` içindeki admin route'ları tarafından çağrılır. Aktif değilse ya da `request.json` bir nesne değilse false döndürür. Yeni değer `min(value, mevcut deadline)` olur: yalnızca daha erken, çünkü daha geç bir değer oyuncuları kendi sürümünü bekleyen bir sunucuda tutardı. `request.json` yeniden yazılır ve atomik güncellenir. True döndürür. (Not: "şimdi" değeri, çağıranın verdiği küçük bir sayı ya da mevcut zamandır.)

## Ayarlar, sabitler ve sınırlar

| Name | Value | Meaning |
|---|---|---|
| `kAlpn` | `ansekai-peer/2` | peer QUIC protokolünün TLS etiketi |
| `kSecretLabel` / `kSecretSize` | `EXPORTER-ansekai-peer` / 32 | bir üyenin imzaladığı, bağlantının gizli değeri |
| `kSignatureSize` | 128 | bir çağrının başındaki imza, hex |
| `kMaxWaiting` | 64 MiB | bağlantıyı bekleyen çağrılar |
| `kCidSize` | 18 | QUIC bağlantı kimliği uzunluğu |
| `kMaxPacket` | 1452 | en büyük UDP yükü ve gönderim tamponu |
| `kMaxAnswer` | 32 MiB | bir QUIC çağrısının kabul ettiği en büyük cevap |
| `kWindow` | 16 MiB | stream başına pencere (bağlantı: 4 katı) |
| `kIdleTimeout` | 30 s | QUIC boşta kalma zaman aşımı |
| flush rounds | 4096 | `flush` çağrısı başına en fazla yazma |
| receive buffer | 65536 bytes | tek UDP okuması |
| poll wait | max 1000 ms | worker'ın en uzun uyuyabildiği süre |
| `kKeyHeader` | `X-Ansekai-Network-Key` | release route'ları için ağ anahtarını taşıyan header |
| `kPieceBytes` (`http/file_stream.cpp`) | 256 KiB | bir paketin ya da kopyanın tek okuması |
| `kListsOfAddress`, `kFilesOfAddress` | saatte 240, 30 | bir adresin kilitli kopyalardan istediği |
| `kPacksOfAddress`, `kPacksOfAll` | günde 600, 2000 | bir adres ve herkes için oyuncu dosyalarını taşıyan paketler |
| `ANSEKAI_LIFE_CHECK` | 60 sn | bir sunucunun kendi adına ömrünü ne sıklıkla sorduğu |
| `ANSEKAI_ROOT_PATH` | `/etc/ansekai` | root'un `restoring` ve `moved` klasörlerini bıraktığı yer |
| `kDownloadsOfAddress`, `kDownloads` | 2, 16 | aynı anda giden kopyalar, bir adrese ve herkese |
| `ANSEKAI_COPIES_PATH` | `/var/backups/ansekai-out` | `config.copies_path` |
| `kSteadyChecks` | 30 | bir node'un bitmiş sayılması için gossip'in onu üst üste kaç kontrolde bu sürümde gösterdiği |
| `kMaxWave` | 50 | aynı anda istenen en çok node |
| `kMaxCanaryMinutes` | 10080 | bir hafta |
| default wave / canary | 5 / 30 min | `rollouts` sütun varsayılanları |
| `ANSEKAI_RELEASES_PATH` | `/opt/ansekai/releases` | `config.releases_path` |
| `ANSEKAI_RELEASE_STATE` | `/var/lib/ansekai-release` | `config.release_state_path` |
| `ANSEKAI_RELEASE_KEYS` | `/etc/ansekai/release-keys.json` | `config.release_keys_path` |
| `ANSEKAI_UPDATE_PATH` | `/var/lib/ansekai/update` | `config.update_path` |
| `ANSEKAI_UPDATE_EMPTY` | 600 (min 1) | güncelleme sırasında boş bir odanın kaldığı saniye |
| `ANSEKAI_ROLLOUT_CHECK` | 15 (min 1) | rollout kontrolleri arasındaki saniye |
| ticket for ask/follow | 60 s | `-`/`-` ticket'ının ömrü |

Güncelleme klasöründeki dosyalar: `request.json` (deadline, release.sh yazar), `status.json` (burada yazılır), `take.json` (bir sürümü alma emri), `take-state.json` (`ansekai-release take` yazar). Route listesi: `GET /api/network/release`, `GET /api/network/release/package`, `POST` ve `GET /api/network/release/take`, `GET` ve `POST /api/admin/network/rollout`.

## Dikkat edilmesi gerekenler

- QUIC istemcisi: `streams` ve ngtcp2 nesnelerine yalnızca worker thread dokunabilir. Diğer thread'ler mutex altında `outbox` ve eventfd üzerinden gider.
- Ölü bir istemci asla canlanmaz. Çağıran `alive()` kontrol etmeli ve yeni bir `Client` oluşturmalıdır; ölü bir istemcide `call` hemen hiçbir şey döndürmez.
- `call` birçok nedenle hiçbir şey döndürür (zaman aşımı, sıfırlama, çok büyük, ölü). Çağıran hangisi olduğunu ayırt edemez, bu yüzden bir yedek yola geçmelidir (peers.cpp HTTP'ye geçer).
- `verify` false iken istemci hiçbir zaman doğrulamaz. Bu yalnızca geliştirici makineleri için olmalıdır (peers.cpp bunu yalnızca üye URL'si `https://` ile başlıyorsa açar).
- İmzalar tam baytları kapsar: `release`, manifest'i ayrıştırılıp yeniden dump edilmiş JSON olarak değil, bir dizgi olarak gönderir. Onu "güzelleştirmeyin".
- Paket adı kontrolü (regex artı `..` kontrolü), yol kaçışını (path escape) durduran tek şeydir. Sıkı tutun.
- `-`/`-` ticket'ı (`from_main`) "main'den gelen sistem çağrısı" demektir. Bir node, başka hiçbir çağıran için `take` cevabı vermemelidir; route'u gizlemek için 404 döndürür.
- `take` yalnızca bir dosya yazar. Kurulum dışarıda, root olarak systemd unit tarafından yapılır. Sunucu hiçbir zaman kendisi bir şey kurmamalıdır.
- `ask_id` eşleşmelidir, aksi halde daha önceki bir isteğe ait eski bir `take-state.json` güncel olanla karıştırılırdı.
- `failed` işaretlenmiş bir rollout tüm istemeyi durdurur. Yalnızca `unblock` ile devam eder (retry, skip ya da node'un sürüme kendi kendine ulaşması).
- Yeni bir sürüm (daha yüksek sequence) çalışan rollout'un yerini alır, ancak zaten `done` olan node'lar yalnızca yeni sequence değerinin altındaysa yeniden istenir. `open_rollout` ayrıca eski failed rollout'ları `replaced` olarak işaretler.
- Migration'lar yalnızca eklenir (append-only): `113_rollouts.sql` dosyasını asla düzenlemeyin; yeni bir numara ekleyin.
- `set_deadline` deadline'ı yalnızca daha erkene çekebilir, asla daha geçe.
- `refresh`, istek kaybolduğunda `status.json` dosyasını siler; `release.sh` her iki dosyaya da bağlıdır.
- `updating.cpp` içindeki `write_file` hataları sessizdir.
- `rollouts::run`, `thread_connection()` kullanır, yani thread başına bir veritabanı bağlantısı; paylaşmayın.

## Nasıl değiştirilir

1. **Yeni bir rollout eylemi eklemek (örneğin "abort")**: `rollouts.cpp` içinde `admin_change` fonksiyonuna yeni `action` kelimesi için bir dal ekleyin, `rollouts` veya `rollout_members` üzerinde `UPDATE` yapın ve gerekirse `CHECK` kısıtına YENİ bir migration ile bir durum ekleyin (`113_rollouts.sql` dosyasını asla düzenlemeyin). Sonra yeni durumu `step` içinde ele alın (`IN ('running','paused','failed')` sorguları). Admin arayüzü JSON'u `admin_rollout` fonksiyonundan okur.
2. **Aynı anda giden node sayısını ya da canary süresini değiştirmek**: varsayılanlar `113_rollouts.sql` içindeki sütun varsayılanlarında ve `open_rollout` içindeki `COALESCE(..., 5)` ile `COALESCE(..., 30)` ifadelerinde bulunur; sınırlar `kMaxWave` ve `kMaxCanaryMinutes` değerleridir. Adminler bunları `action: "settings"` ile canlı olarak değiştirebilir.
3. **Bir sürümün dosyasını dağıtan yeni bir route eklemek**: `releases.cpp` içinde önce `is_network_key` kontrolü yapan, herhangi bir ismi sıkı biçimde doğrulayan bir fonksiyon yazın, sonra `releases::add_routes` içinde kaydedin (küçük cevaplar için Blocking modda `router.add`, büyük dosyalar için `add_stream` artı `Package` gibi bir `Exchange`).
4. **Node'un güncelleme sırasında bildirdiği bir alan eklemek**: `updating::refresh` içinde `status.json` dosyasına yazın (ve `release.sh` içinde okuyun); ağda göstermek için `updating.hpp` içindeki `State` yapısına ve gossip'e ekleyin (`gossip.cpp`, `updating::state()` değerini okur).
5. **QUIC sınırlarını (pencereler, boşta kalma süresi, en büyük cevap) değiştirmek**: `quic_client.cpp` dosyasının başındaki sabitleri düzenleyin. `kMaxPacket` değerini ağ yolunun izin verdiği bir boyutta tutun ve sunucu tarafının (`webtransport/server.cpp`) üye çağrıları için kendi sınırları olduğunu unutmayın.
