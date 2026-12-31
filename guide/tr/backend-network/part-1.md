# backend-network — bölüm 1: ağ başlıkları, gossip.cpp ve homes.cpp

## Bu bölüm nedir

Ansekai bir oyun backend'idir. Bir Ansekai kurulumu bir **sunucudur** (server). Sunucular bir **ağda** (network) birleştirilebilir. Bir ağda tam olarak bir **main** (yönetim paneli, ana veritabanı ve bir şeyleri imzalayan özel anahtar olan sunucu) ve istenen sayıda **node** (ek sunucular, genellikle başka ülkelerde) bulunur. Her sunucunun bir adı (`eu-1.example.com` gibi) ve bir **bölgesi** (region, `Europe` gibi) vardır. Her oyun ömür boyu tek bir sunucuda yaşar: o oyunun **home**'u (ev sunucusu). Oyunun home'u oyun oluşturulurken seçilir (`place`). Tsunagi bunların hepsinin altındaki io_uring ağ motorudur (bu repodaki, olay döngüsünü, UDP soketlerini ve zamanlayıcıları sağlayan bir C++ kütüphanesi). Kura nesne deposudur (object store), burada kullanılmaz.

Bu bölüm `backend/include/ansekai/network/` içindeki dokuz başlığı (bunların .cpp dosyaları, tamamı bu bölümde olan `gossip.cpp` ve `homes.cpp` dışında, rehberin başka bölümlerindedir) ve iki büyük kaynak dosyasını, `backend/src/network/gossip.cpp` ile `backend/src/network/homes.cpp` dosyalarını kapsar.

- **gossip** "hangi sunucular ayakta?" sorusunu yanıtlar. Her sunucu diğerlerine küçük UDP ping'leri gönderir (SWIM tarzı bir protokol: ping, yanıt yoksa başkalarından ping atmalarını iste, şüpheli (suspect), sonra ölü (dead)). Üyelerle ilgili haberler ping'lerin üzerinde taşınır. Paketler ortak bir anahtarla ("gossip anahtarı") doğrulanır ve format 2'de her üyenin kendi anahtarıyla imzalanır.
- **homes** "bir oyun nerede yaşıyor ve o sunucuyla nasıl konuşuruz?" sorusunu yanıtlar. Yeni oyunları yerleştirir, **ticket**'ları (main'in panelinin bir node üzerinde işlem yapmasına izin veren, imzalı, kısa ömürlü metinler) imzalar, panel isteklerini oyunun home'una iletir, yanlış sunucuya gelen oyun istemcilerini yönlendirir (HTTP 421) ve main'in arka plan işlerini çalıştırır (bekleyen oyunları yeniden dene, hesap değişikliklerini node'lara ilet, silinen oyunları durdur).
- Diğer başlıklar ağ modülünün geri kalanının neler sunduğunu anlatır: `network.hpp` (kurulum, sertifikalar, route'lar), `peers.hpp` (HTTP/TCP/QUIC üzerinden üyeden üyeye çağrılar), `protocol.hpp` (format numaraları), `quic_client.hpp`, `releases.hpp`, `rollouts.hpp`, `updating.hpp`.

## Baştan sona nasıl çalışır

```
main.cpp
  homes::load(db)            remember api keys of games that live on other members
  homes::add_routes(router)  /api/regions, /api/game/ticket, /api/network/...
  router.set_forward(...)    -> homes::forward   (main only, panel requests)
  jthread homes::run(stop)   10 s job loop of the main
  jthread gossip::run(cfg)   UDP loop, one thread, blocks until stopped
  tick: updating::refresh(rooms)

site.cpp (every HTTP request)
  protocol::of(request) not readable -> 426
  node + ticket check via homes::read_ticket / request_game
  game client at main -> homes::misdirected -> 421 wrong_home

Creating a game (games/routes.cpp, on the main)
  homes::place(db, region)  -> {member, region}   row written as 'pending'
  homes::hold(db, placement) still true in the transaction that writes the row
  homes::open_remote(...)   -> POST /api/network/games on the home (ticket "create")
        ok  -> games.state='ready'
        fail-> stays 'pending', sweep_pending() in homes::run retries, drops after 2 min
```

`gossip::run` içinde gossip (tek thread, tek Tsunagi döngüsü):

```
every 1 s   round(): start() once, apply settings changes, suspect/dead timeouts,
                     find_members() looks where they are, pick() one member, send "ping";
                     after 400 ms ask 3 helpers "req"
every 30 s  send the whole list ("sync") to one random alive member
on packet   receive(): check format, MAC, replay, time, signature -> apply() each update
                     -> reply ack / forward ack / relay ping / send "synced"
other threads call admit / forget / drop / health (they post to the loop or read a copy)
Worker thread: database writes, and one thread for each DNS lookup, so the loop never blocks
```

## Dosyalar

### `backend/include/ansekai/network/gossip.hpp` — gossip'in genel yüzü

Küçük bir başlık: bir struct ve dört fonksiyon. Geri kalan her şey `gossip.cpp`'ye özeldir.

#### `struct Health`
Bu sunucunun bir üye hakkında şu anda bildikleri. Alanlar: `status` ("alive", "suspect" veya "dead"); `last_seen` (duyulan son paketin 1970'ten beri milisaniye cinsinden zamanı, 0 = hiç); `software` (çalıştırdığı build, kendisi söyleyene kadar boş); `oldest` / `newest` (okuduğu protokol formatlarının aralığı, kendisi söyleyene kadar 0); `peer` (üyeden üyeye TCP ve QUIC çağrıları için portu, kendisi söyleyene kadar 0); `update` (güncellemesinin ms cinsinden son zamanı, güncellenmiyorsa 0; güncellenen bir üye yeni oda almaz); `rooms` (güncellenirken hâlâ çalıştırdığı odalar); `key` (sertifikasındaki imza anahtarı, üye anahtarlarından önceki bir üye için boş). `homes::place`, `homes::down`, `protocol::sending`, `peers.cpp`, `rooms/network.cpp`, `site/observe.cpp` tarafından kullanılır.

#### `void run(const core::Config &config)`
Döngü durana kadar gossip'i mevcut thread üzerinde çalıştırır. Bu sunucu bir ağa girene kadar içeride bekler. `main.cpp` tarafından bir jthread içinde bir kez çağrılır; istisnalar orada yakalanır ve "gossip failed" olarak yazdırılır.

#### `void admit(name, role, region, port, certificate)`
Bir üye, main'in verdiği sertifikayla HTTP üzerinden kabul edildi (main aracılığıyla katılım). Gossip bunu sonra diğerlerine duyurur. Bir node katıldığında `network.cpp` tarafından çağrılır.

#### `void forget(const std::string &name)`
Main'in çıkardığı bir üyeyi dinlemeyi bırakır. O isimle ilgili haberler bundan sonra yok sayılır. `network.cpp` tarafından çağrılır (üyeyi kaldırırken ve bir anahtar listesi kaldırılmış üyeleri andığında).

#### `void drop(const std::string &name)`
Main'in unuttuğu bir üyeyi düşürür. `forget`'ten farklı olarak ad engellenmez: yeni bir sertifikayla tekrar katılabilir. `network.cpp` tarafından çağrılır.

#### `std::map<std::string, Health> health()`
Her üyenin, bu sunucu dahil, en son yayımlanan sağlık bilgisinin bir kopyası. Thread güvenlidir (bir mutex alır). Çağıranlar: `homes.cpp`, `protocol.cpp`, `peers.cpp`, `rooms/network.cpp`, `site/observe.cpp`.

### `backend/include/ansekai/network/homes.hpp` — homes'un genel yüzü

Oyunların nerede yaşayacağına ve main'in üyelerle nasıl konuşacağına karar veren yapıları ve fonksiyonları bildirir.

#### `struct Placement` — yeni bir oyunun gittiği üyenin `name` ve `region` bilgisi; oyun ömür boyu orada kalır.
#### `struct Ticket` — `user`, `game` ve `person`. Bir ticket'ın izin verdiği şey: bir kullanıcının, bir üyenin bir oyunu üzerinde, kısa bir süre için işlem yapması. user veya game yerine tire `-` "main'in kendisi" anlamına gelir (kullanım sayılarını sormak gibi). `person` paneldeki biri için true'dur. Bir deploy key, bir programın token'ı ve resim adreslerinde duran dosya tarayıcısı ticket'ı için false'tur: bunlar daha az şey okur (oyuncuların e-postaları yok) ve bir oyunun mail sayfasını açmaz.
#### `struct Answer` — bir üyenin yanıtının `status`, `content_type`, `body` alanları. `status` 0 yanıt yok demektir.
#### `call_member(home, method, path, body, content_type, ticket)`
Main'den bir üyeyi çağırır. `std::expected<Answer, http::Response>` döndürür; hata tarafı panele verilecek yanıttır (503 node_down veya node_busy). Yanıt vermeyi bırakan bir üye bir süre kendi hâline bırakılır ve aynı anda yalnızca birkaç çağrı onu bekler. Çağıranlar: `rollouts.cpp`, `network.cpp`, `site/numbers.cpp`, `metrics/metrics.cpp` ve `homes.cpp`'nin kendisi.
#### `struct CallStats` ve `call_stats()`
Başlangıçtan beri üye başına sayaçlar: `calls`, `failed`, `average_ms` (yalnızca yanıt alan çağrılar), `in_flight`, `left_alone` (main'in tekrar denemesine kalan saniye, 0 = şimdi), `last_failure` (1970'ten beri ms, 0 = yok). Gözlem sayfası (`site/observe.cpp`) tarafından kullanılır.
#### `ticket(user_id, game_id, home, life, person = true)` — bir üye için panel ticket'ı imzalar. Özel anahtar yalnızca main'dedir, aksi hâlde fırlatır (throw).
#### `read_ticket(request)` — bir isteğin ticket'ını okur (`X-Ansekai-Ticket` başlığı veya dosya route'unda `ticket` sorgusu) ve main'in genel anahtarına göre doğrular. Başka bir üye için olan veya eski bir ticket sadece "ticket yok" sayılır (boş döner); isteği tek başına engellemez.
#### `member_ticket(purpose, user_id, game_id, home, life)` — main'in bir üye üzerindeki tek bir çağrısı için ticket imzalar (create, drop, stop, user ve `worlds/routes.cpp` içindekiler). Panel bunlardan hiçbirini almaz, bu yüzden bir panel ticket'ı bunların hiçbirini açmaz.
#### `read_member_ticket(request, purpose)` — tam olarak bu amaç için olan ticket; başka her tür için boş.
#### `request_game(request)` — bir panel isteğinin ilgili olduğu oyun (sorgu `id`, sorgu `gameId` veya JSON gövdesindeki `gameId`). Hiçbiri yoksa ya da iki ad farklıysa boş.
#### `games_differ(request)` — istek iki farklı oyunu adlandırıyorsa true. İkisi de, bir oyun için yapılan izin kontrolünün bir handler'ın başka bir oyun üzerinde çalışmasına asla izin vermemesi için vardır.
#### `forward(request)` — main üzerinde: başka bir üyenin oyunu için gelen panel isteğini onun home'una gönderir. Boş, "burada çalışır" demektir. Bir oyunun ayarlarına (`GET /api/game`) oyunun hangi jam'ler için olabileceğini ekler (`jams::choice_of`), bunları sadece main bilir.
#### `misdirected(request)` — main üzerinde: başka bir üyede yaşayan bir oyun için gelen oyun istemcisine home'u söylenir (HTTP 421, dosya bağlantıları için yönlendirme). Başka durumlarda asla engellemez.
#### `load(database)` — başlangıçta, başka üyelerde yaşayan oyunların API anahtarlarını hatırlar.
#### `place(database, region)` — bir bölgenin yeni oyun kabul eden üyeleri arasından en az oyuna sahip sağlıklı olanı seçer. Boş bölge `default_region` demektir. Hata, bölgenin kapalı olduğunu (409 `region_closed`, açık olanlarla birlikte) ya da hepsinin kapalı olduğunu (409 `new_games_closed`) söyler.
#### `hold(database, placement)` — üye bu bölgede hâlâ yeni oyun kabul ediyor mu; oyunu yazan transaction içinde sorulur ve satırı o bitene kadar tutar. Böylece anahtar oyunu bekler ve kapatılmış bir sunucuya asla oyun düşmez.
#### `default_region(database)` — bölge söylemeyen bir oyunun bölgesi: açık olduğu sürece main'inki, yoksa açık olan ve ağda en uzun süredir duran sunucununki; hiçbir sunucu yeni oyun kabul etmiyorsa boş.
#### `open_remote(database, home, game_id)` — bekleyen (pending) bir oyunu home'una yazar; boş dönüş başarılı demektir. Home yanıt vermezse oyun pending kalır ve `run` içindeki işler yeniden dener, sonunda düşürür.
#### `stop_remote(database, home, game_id, owner_id)` — silinen bir oyunun home'una onu durdurmasını söyler; false, yeniden denemeyi `run`'a bırakır.
#### `push_user(database, user_id)` — bu hesabın oyunlarına sahip her üyeye hesabın yeni planını veya askıya alınmasını (hold) bildirir.
#### `deliver_account(database, user_id, home)` — bir home'a hesabı şu anki hâliyle verir; home almadıysa false.
#### `down(home)` — home, gossip'in bildiği kadarıyla ölü mü.
#### `run(std::stop_token)` — durdurulana kadar mevcut thread üzerinde main'in işleri.
#### `add_routes(router)` — `/api/regions`, `/api/game/ticket` ve üyelerin birbirini çağırdığı route'ları ekler.

### `backend/include/ansekai/network/network.hpp` — kurulum, sertifikalar, adresler (uygulama: `network.cpp`, başka bir bölüm)

Hepsi `ansekai::network` ad alanında (namespace). Girdiler:
- `configure(config)`: üyelerin adreslerinin nereye gittiğini hatırlar.
- `write_members(database)`: root olarak çalışan `ansekai-firewall`'un gossip ve üye çağrılarını onlara açması için diğer her üyenin adreslerini bir dosyaya yazar. Sonradan katılan bir sunucu bir dakika içinde içeri alınır; cevap vermeyen bir ad sunucusu hiçbir şeyi kapatmaz. `homes::run`'ın her 6. turunda çağrılır.
- `open_addresses(seen, found, listed, now)`: bir üyenin hangi adreslerinin o dosyada kalacağı.
- `Answered`, `plain_ip`, `trim_answered`, `answered_text`, `answered_from`, `answering_elsewhere`: bir üyenin son bir günde bu sunucunun ping'ine nereden cevap verdiği, `network_members.addresses` içinde saklandığı hâliyle. Gossip yazar; `write_members` ve gossip'in bir sonraki başlangıcı okur.
- `start(database, config)`: ayarlar yüklendikten sonra başlangıçta çalışır. Ağlardan önceki bir main'e bir ağ verilir; `.env` içinde katılım kodu olan yeni bir sunucu kurulum sayfası olmadan katılır.
- `create(database, config, region, takes_games)`: yeni kurulmuş bir main'in ağını, kurulum transaction'ı içinde oluşturur. Boş bölge `.env` içindekini alır; `takes_games`, kurulumda verilen cevaptır: yeni oyunlar bu sunucuda açılsın mı.
- `url_of(name)`: bir üyenin adresi; yalın bir ad, TLS arkasındaki bir domain demektir. Bir üye çağrılan her yerde kullanılır.
- `clean_region(text)`: insanların yazdığı hâliyle bir bölgeyi normalleştirir (`Europe` veya `Türkiye (İstanbul)` gibi); boş, "geçerli bir bölge değil" demektir.
- `certify(private_key, name, role, region, key="", before=null)`: bir üye için main'den JSON metin sertifikası (ad, rol, bölge, zaman), ticket özel anahtarıyla imzalanır; verilmişse üyenin kendi genel anahtarını içerir ve üyenin önceki sertifikası `before`'dan her zaman sonradır.
- `certified(certificate, name, role, region, public_key)`: bu, tam olarak bu üye için main'in verdiği bir sertifika mı. Kimsenin imzalamadığı bir üye üye değildir.
- `certificate_key(certificate)`: kontrol edilmiş bir sertifikanın içindeki üye anahtarı, eski üyeler için boş.
- `member_key(name)`: bu sunucunun bildiği kadarıyla bir üyenin imzaladığı anahtar; anahtarı olmadığı sürece boş (o zaman hâlâ eski yöntemle konuşur).
- `known_member(name)`: ad ağın parçası mı (gossip duydu veya veritabanı sakladı).
- `allowed_address(name, config)`: üyeler HTTPS ve kendi alt alan adlarını (subdomain) kullanır; bir IP veya düz HTTP yalnızca `.env` bir geliştirici makinesi için izin verdiğinde kabul edilir.
- `certify_members(database)`: main üzerinde, sertifikası eksik veya eski olan her üyeyi imzalar (örneğin bir bölge yeniden adlandırmasından sonra).
- `refresh_key(database)`: bir node üzerinde, main'den gossip anahtarını, çıkardığı ve unuttuğu üyeleri ve ScyllaDB girişini ister; node'un sırrı ve kendi anahtarıyla attığı imza soranın kim olduğunu kanıtlar. `homes::run` tarafından çağrılır.
- `setup_node(body, config)`: bir node kurar: main'in admininin yaptığı bir kodla katılır ve main'in söylediklerini saklar.
- `is_network_key(text)`: ağ anahtarı mı (her üye bilir ve bir sürüm isterken gösterir; kimseyi ağa almaz).
- `add_routes(router, config)`: `/api/network` route'ları ve yönetici ağ sayfası; config router'dan uzun yaşamalıdır.

### `backend/include/ansekai/network/peers.hpp` — düz HTTP olmadan üyeden üyeye çağrılar (uygulama: `peers.cpp`, başka bir bölüm)

Her üyeye açık kalan tek bir bağlantı; çağrılar yan yana ilerler. Bir çağrı, imza ve ticket ile HTTP üzerindeki aynı istektir, bu yüzden route'lar farkı anlayamaz. Bir üyeye bu yolla ulaşılamazsa çağıran o çağrı için HTTP kullanır.
- `enum class Transport { Http, Tcp, Quic }`: Http = açık tutulan bağlantılarla HTTP; Tcp = gossip anahtarından türetilen bir anahtarla mühürlenmiş tek TCP bağlantısı; Quic = tek QUIC bağlantısı, her çağrı kendi stream'inde.
- `name_of(transport)` / `transport_from(name)`: metin <-> enum (ikincisi bilinmeyen metin için boş döndürür).
- `transport()` / `set_transport(t)`: ağın transport'u. Main bunu ağ sayfasında seçer; her üye bunu gossip anahtarıyla birlikte öğrenir.
- `struct Answer` ve `using Headers = vector<pair<string,string>>`.
- `enum class Missed { Unsent, Unanswered }`: bir çağrının neden cevapsız kaldığı. Unsent: üye onun tamamını hiç almadı, HTTP üstlenmelidir. Unanswered: orada çalışmış olabilir, yalnızca iki kez çalışabilen bir çağrı HTTP'den de gider.
- `call(member, method, target, headers, body, content_type, timeout = 15 s)`: ağın transport'u üzerinden gönderir; bir cevap ya da bir `Missed` verir. `target`, sorgusuyla birlikte yoldur. Üyeyi bulmak, bağlanmak ve yazmak `timeout`'un içindedir. `homes::call_member` ve `rooms::network::call` çağırır.
- `drop(member)`: main onu çıkardı, bir üyeye giden bağlantıları bırakır.
- `struct Counts { calls, fell_back, average_us }` ve `counts(transport)`: ağ sayfası için transport başına istatistikler. `fell_back` = transport çalışmadığı için HTTP üzerinden gitti.
- `answer_request(router, request, peer)`: bir çağrının baytlarını çalıştırır ve yanıt baytlarını döndürür, 32 MiB'ın üstündeki bir yanıt yerine 507 `answer_too_large`; TCP ve QUIC sunucuları bunu her çağrı için kullanır. `busy_answer(router, request, peer)`: sunucu çok meşgul olduğunda verilen yanıt. Üyesinin hiçbir şey duymamasının daha iyi olduğu bir çağrı için ikisi de boştur (`Router::set_unheard`).
- `serve_tcp(address, port, router)`: TCP çağrılarını mevcut thread üzerinde alır; router sunucudan uzun yaşamalıdır.
- `serve_quic(address, port, certificate, key, router)`: aynısı QUIC üzerinden. Bir sertifika gerekir; çağıran üye kendini her çağrının başında, üye anahtarıyla attığı imzayla kanıtlar.

### `backend/include/ansekai/network/protocol.hpp` — format numaraları (uygulama: `protocol.cpp`, başka bir bölüm)

Sunucuların birbirine gönderdiği şeyler (gossip paketleri, çağrılar, ticket'lar, sertifikalar) numaralı bir formata sahiptir. Bir sunucu bir format aralığını okur ve her üyenin okuduğu en yeni formatı gönderir. Bir formatı değiştirmek iki sürüm alır: birincisi yeniyi okur ama hâlâ eskiyi gönderir, ikincisi herkes okuduğunda yeniyi gönderir; sonraki bir sürüm eskiyi okumayı bırakır.
- `kOldest = 2`, `kNewest = 2`. Format 2: her üye gossip'i, çağrılarını ve bağlantılarının hello'sunu kendi anahtarıyla imzalar; main bu anahtarı sertifikasına imzalar. `kOldest` 2 olduğu için bu build artık format 1'i hiç okumaz: `gossip.cpp` bir format-1 paketini `receive` içinde düşürür (`readable` false). Format 1 için kod iki sürüm kuralı gereği hâlâ duruyor, ancak `kOldest` 2 olduğu sürece ölüdür.
- `kHeader = "X-Ansekai-Protocol"`.
- `readable(format)`: constexpr, oldest <= format <= newest ise true.
- `overlaps(oldest, newest)`: constexpr, iki aralığın ortak bir formatı var mı. `network.cpp` içinde kullanılır.
- `sending()`: gönderilecek format: ölü olmayan her üyenin en küçük `newest` değeri (hiç söylemeyen bir üye 1 sayılır), ancak asla `kOldest` altına inmez, bu yüzden bugün her zaman 2 verir.
- `software()`: bu sunucunun çalıştırdığı build (sürüm, bir release çalıştırıyorsa artı numarası); arada bir yeniden okunur.
- `read_release(state_path)`: bu sunucunun çalıştırdığı release'i, programının bulunduğu klasörden bulur; başlangıçta bir kez çağırın.
- `release_of(software)`: bir sunucunun build'i için söylediği metindeki release numarası, yoksa -1.
- `is_older(software, than)`: bir build'in ötekinden eski bir sürüm olup olmadığı.
- `of(request)`: bir çağrının kendisinin olduğunu söylediği format; başlık yoksa 1; okunamayan başlık metni 0 verir.

### `backend/include/ansekai/network/quic_client.hpp` — bir üyeye QUIC istemcisi (uygulama: `quic_client.cpp`, başka bir bölüm)
- `kAlpn = "ansekai-peer/2"`: üye protokolünün ALPN adı. İmzalı çağrılardan önceki sunucular onu numarasız adlandırırdı; ikisi ortak bir protokol bulamaz ve HTTP kullanır.
- `kSecretLabel` (`EXPORTER-ansekai-peer`), `kSecretSize` 32, `kSignatureSize` 128 (hex olarak Ed25519): bir çağrının başının yapıldığı şeyler. `webtransport/server.cpp` içindeki sunucu tarafı da aynılarını kullanır.
- `kMaxWaiting` = 64 MiB: bağlantıyı bekleyebilecek çağrı baytları, sonrakiler HTTP'den gider.
- `Client::Hello`: bağlantının iki ucunun paylaştığı gizli değerden her çağrının başını yapan fonksiyon; bu sunucu imzalayamıyorsa boş döner.
- `class Client`: bir üyeye QUIC bağlantısı, her çağrı kendi stream'inde olduğundan yavaş bir çağrı hiçbir şeyi geride tutmaz. Kendi thread'inde çalışır ve karşı taraf sustuğunda sona erer; bir sonraki çağrı yeni bir tane yapar. Constructor `Client(host, port, verify, hello)`: `verify` sertifikayı HTTPS gibi kontrol eder (geliştirici makinesinde yoktur). Kopyalanamaz. `alive()` bağlantının hâlâ yaşayıp yaşamadığını söyler. `call(request_bytes, timeout)` isteği stream sonu ile gönderir ve yanıt baytlarını döndürür, zamanında gelmezse hiçbir şey döndürmez. `struct State` gizli paylaşılan durumdur (`shared_ptr` ile tutulur).

### `backend/include/ansekai/network/releases.hpp` — release route'ları (uygulama: `releases.cpp`)
- `add_routes(router, config)`: bir üyeye bu sunucunun release'ini ve paketini veren route'lar, yalnızca ağ anahtarını bilen üyeye. Soran hiçbir şeye güvenmez: `release.sh` imzaları kendi root anahtarına göre kontrol eder.

### `backend/include/ansekai/network/rollouts.hpp` — release'leri node'lara taşımak (uygulama: `rollouts.cpp`)
Main, imzalayıp kendisi de çalıştırdığı her release'i node'larına götürür: önce bir node (canary), sonra aynı anda birkaçı. Node'a bir çağrıyla sorulur, odaları bitince en yeni release'i root olarak alır ve sağlık kontrolünden geçtiğini söylediğinde iş biter. Başarısız olan bir node, yönetici yeniden deneyene veya atlayana kadar rollout'u durdurur; daha yeni bir release rollout'un yerini alır.
- `approved(database)`: canary'nin yeterince uzun çalıştırdığı en yeni release; bir node'un kendi açılışında aldığı budur. `releases.cpp` kullanır.
- `asking(database)`: en yeni rollout sürüyor ve son dakikalarda bir node'dan sürümü istenmiş ama henüz bitmemiş mi. `releases.cpp` kullanır.
- `run(stop, config)`: release'leri izler ve durdurulana kadar mevcut thread üzerinde taşır; yalnızca bir main bir şey yapar. `main.cpp` tarafından bir jthread içinde çağrılır.
- `add_routes(router)`: yönetici ağ sayfasındaki rollout route'ları.

### `backend/include/ansekai/network/updating.hpp` — "bu sunucu güncelleniyor" durumu (uygulama: `updating.cpp`)
Yeni bir release almak üzere olan sunucu yeni oda açmaz ve elindekilerin bitmesine izin verir. `release.sh` bir dosyayla ister; sunucu bunu her tick'te okur ve kaç oda kaldığını geri yazar. Boş odalar bir süre sonra, diğerleri son zamanda kapanır, sonra `release.sh` kurar ve sunucu temiz başlar.
- `struct State { active, deadline (1970'ten beri ms), rooms }`.
- `configure(config)`: `release.sh`'in nerede istediği ve boş bir odanın ne kadar kalacağı. Herhangi bir thread durum sormadan önce.
- `state()`: bu sunucu şu anda güncelleniyor mu.
- `empty_close()`: güncellenen bir sunucuda boş bir odanın kapanmadan önce ne kadar kalacağı (`rooms/rooms.cpp` tarafından kullanılır).
- `refresh(rooms)`: `release.sh`'in istediğini okur ve kalan odaları bildirir; `main.cpp` içindeki ticker bunu çağırır.
- `set_deadline(deadline)`: son zamanı daha erkene ya da şimdiye çeker; güncelleme yoksa false.

### `backend/src/network/gossip.cpp` — gossip döngüsü (UDP üzerinden SWIM benzeri üye izleyici)

Tek thread üzerindeki tek bir Tsunagi döngüsü tüm gossip durumuna (`State`) sahiptir. Diğer thread'ler ona asla dokunmaz; döngüye closure'lar `post` eder veya `shared_mutex` altında yayımlanmış kopyayı okur. Veritabanı işleri bir `Worker` thread'ine gider ve sonucu döngüye geri post eder, adlar `sockets::lookup`'a gider.

**Sabitler (dosyanın başı):**

#### `kProbePeriod` = 1 s — her turda bir üyeye ping gider.
#### `kAckTimeout` = 400 ms — ack yoksa başkalarından denemelerini iste.
#### `kSuspectTimeout` = 5 s — bu kadar sessiz kalan bir suspect ölüdür.
#### `kSyncPeriod` = 30 s — tüm listeyi başka bir üyeyle değiş tokuş et.
#### `kIndirectProbes` = 3 — dolaylı probe'da istenen yardımcı sayısı.
#### `kDeadProbeEvery` = 5 — her 5. tur, geri dönmüş olabilir diye ölü bir üyeye ping atar.
#### `kMaxPacket` = 1400 bayt — çoğu bağlantının bir frame'ine sığar.
#### `kMacSize` = 16 — tutulan HMAC baytı.
#### `kSignatureSize` = 128 — hex olarak Ed25519 imzası, format 2'de.
#### `kMaxSkew` = 60000 ms — bundan eski/yeni paketler replay veya bozuk saattir.
#### `kAccusationWindow` = 30 s ve `kAccusers` = 2 — diğerlerinin inanması için, iki farklı üyenin pencere içinde bir üyenin düştüğünü söylemesi gerekir.
#### `kOldKeyFor` = 2 dakika — yeni bir gossip anahtarından sonra eski anahtar bu süre boyunca paketleri hâlâ açar.
#### `kMaxSeen` = 200000 — replay belleği boyut sınırı.
#### `kEntries` = 256, `kBufferCount` = 64, `kBufferSize` = 2048 — Tsunagi döngüsü ve buffer boyutları.

**Özel tipler ve durum (anonim namespace):**

#### `enum class Status { Alive, Suspect, Dead }`.
#### `struct Member`
Uzak bir üye: rol, bölge, gossip `port`, `status`, `incarnation` (yalnızca üyenin kendisinin artırdığı bir sayaç; yüksek olan daha yeni haber demektir), ping atıldığı `address`, `named` (adının götürdüğü yerler, en çok `kMaxNamed`), `tries` ile `tried` (kullanılanın yanında sorulan başka adresler), `answered` (son bir günde cevap verdiği yerler), `lookup` ile `looked` (yolda olan ad araması ve zamanı), `heard` (son paketi), `greet` (başlangıçtan önce biliniyordu, adresi olunca tüm listeyi alır), `suspect_since`, `last_seen`, `certificate` JSON'u ve ondan alınan `key`, `stamp` (üyenin o incarnation'da hayatta olduğuna dair kendi imzası, haberlerle birlikte iletilir), `accusers` (kimin düştüğünü söylediği ve ne zaman) ve kendisi hakkında söyledikleri: `software`, `oldest`, `newest`, `peer`, `update`, `rooms`. `holds`, bu sunucunun o üyede kesinlikle bulunan sertifikasıdır: onunla giden bir ping'e cevap vermiştir.
#### `struct Try`
Bir üyenin olabileceği bir adres, oraya giden ping'in numarası ve cevap verilip verilmediği.
#### `struct Update`
Bir üye hakkında bir bilgi; en yenisi kazanır. `Member` gibi alanlar, artı `certificate` (alıcının üyeyi bilmesi beklendiğinde boş), `stamp`.
#### `struct Broadcast`
Bir update artı kaç paketin onu taşıdığı (`sent`).
#### `struct Relay`
Başka bir üye adına gönderilen ping ("req" durumu): kimin istediği (`requester`), adı, sıra numarası, ne zaman başladığı. Yanıt isteyene geri gider.
#### `class Worker`
Görev kuyruğu olan bir thread (`push(task)`; thread döngüsü `work`). Veritabanını döngüden uzakta çalıştırır; adlar, her biri için ayrı bir thread'i olan `sockets::lookup`'a gider. Fırlatan bir görev "gossip work failed" olarak yazdırılır. `std::jthread` en son bildirilir, böylece kuyruk yok edilmeden önce durur.
#### `struct State`
Tüm gossip durumu: döngü, soket, zamanlayıcı, worker referansları; `ready` (sunucu bir ağa girene kadar false); bu sunucunun `name`, `role`, `network` id'si, gossip `key`, `region`, `certificate` alanları; `public_key` (main'in, sertifikaları kontrol eder), `private_key` (bu sunucunun, paketleri imzalar), `signs` (sertifika kendi anahtarını taşıyor), önbelleğe alınmış `stamp`/`stamped`; `port` ve `peer` portları; `previous_until` ile `previous_key`; `removed` adlar; `seen` + `seen_order` (replay koruması); `admitted` (ready olmadan önce HTTP ile kabul edilen üyeler); `incarnation`; `members`; `broadcasts`; `order`/`next`/`rounds` (karıştırılmış ping sırası); `seq` (rastgele bir sayıdan başlar, böylece başka bir sunucunun ping'ine verilen cevap burada cevap sayılmaz), mevcut `probe` ile `probed_at` (ping'inin gittiği yer), `acked`, `relays`; bir rastgele üreteç.
#### Globaller `shared_mutex`, `active_loop`, `active_state`, `published`
`active_loop`/`active_state`, `admit/forget/drop` fonksiyonlarının çalışan döngüye ulaşmasını sağlar; `published`, `health()` tarafından döndürülen kopyadır. Hepsi `shared_mutex` ile korunur.
#### Üstteki takma adlar (alias): `Config`, `Health`, `Address`, `UdpSocket`, `json`, `Clock` (= `std::chrono::steady_clock`, zamanlayıcılar ve timeout'lar için kullanılır; duvar saati `now_ms`'ten gelir).
#### `now_ms()` — 1970'ten beri duvar saati milisaniyesi.
#### `status_text(Status)` — "alive" / "suspect" / "dead".
#### `parse_status(text)` — tersi; diğer metinler için boş döndürür.
#### `update_json(Update)`
Bir update'i tel (wire) JSON'una çevirir. Anahtarlar: `n` ad, `r` rol, `g` bölge, `p` port, `s` status, `i` incarnation, `c` sertifika (varsa), `k` stamp (varsa), `v` (yalnızca `newest != 0` iken) içinde `software`, `oldest`, `newest`, `peer`, ve yalnızca güncellenirken `update`/`rooms` (güncellemeyi hiç bilmeyen eski bir üye bunu atlayarak okur).
#### `parse_update(json)`
Yukarıdakinin tersi, sıkı kontrollerle: ad boş olmayan bir string, rol `main` veya `node` olmalı, port en fazla 65535, status geçerli, incarnation işaretsiz bir sayı. Stamp yalnızca tam 128 karakterse tutulur. Kötü girdi boş döndürür. Yanlış tipteki build alanları 0 ya da boş olur; bir derlemenin adı 64 baytını korur ve bütün bir harfte kesilir (`core::start_of`): yarım harf UTF-8 değildir ve ağ sayfası onunla yazılamazdı.
#### `stamp_text(state, name, incarnation, port)`
Bir üyenin "hayattayım" demek için imzaladığı metin: `ansekai-alive`, ağ id'si, ad, incarnation, port, satır sonlarıyla ayrılmış. Port içeride olduğu için kimse başkalarını başka bir yere gönderemez.
#### `self_update(state, port)`
Bu sunucunun kendi güncel bilgisi. Incarnation değiştiğinde stamp'i oluşturur ve önbelleğe alır (`signs` gerekir). Software, formatlar, peer portu ve `updating::state()` içinden update deadline'ı/odaları içerir.
#### `host_of(name)`
`n1.example.com`, `http://10.0.0.5:4000` veya `https://[::1]:4000` içindeki host kısmı (scheme, path, port, köşeli parantezleri soyar).
#### `same(left, right)`, `is_named(member, address)`, `reachable(ip, port, v6)`
Aynı IP ve porta sahip iki adres; üyenin adının bir adrese götürüp götürmediği; bir IP'nin, gossip soketinin ulaşabileceği bir adres hâli (IPv6 soketi için IPv4 eşlenir, IPv4 soketi için IPv6 adresi yoktur).
#### `mac(state, body, key)`
Ağ id'si + gövde üzerinde verilen anahtarla HMAC-SHA256, 16 bayta kesilmiş. Gossip anahtarı yabancıları dışarıda tutar.
#### `format_for(state, target)`
Bir üyeyle hangi formatta konuşulacağı: bu sunucunun imza anahtarı yoksa (`signs` false) veya hedef yalnızca 1 okuduğunu söylediyse 1; aksi hâlde `min(2, kNewest)`. Hiç söylemeyen bir üye 2 alır. (Not: `kOldest` = 2 iken alıcı format 1'i düşürür, bu yüzden böyle bir paket güncel bir build tarafından anlaşılmaz.)
#### `send(state, port, to, message, target, news)`
Bir UDP paketi oluşturur ve gönderir. Her zaman bu sunucunun kendi durumuyla başlar; hedefin ayakta olmadığına inanılıyorsa kendisi hakkındaki bu bilgiyi de alır (böylece çürütebilir); sayı çok ilerideyse (`far_ahead`) kendi stamp'iyle birlikte: onu bir zamanlar söylediğini hatırlamıyor olabilir. `f` (from) ve `ts` (zaman) ekler. Bu sunucunun sertifikası paketin yarısını kaplar: hedefte kesinlikle varsa (`holds_ours`) ve yerine konacak haber de varsa gitmez, yoksa hep gider. `news` true ise kalan yeri (`kMaxPacket`'e kadar) en az gönderilmiş broadcast'lerle doldurur; sığmayan bir haber daha boş bir paketi bekler ve arkasındakileri tutmaz; sertifikası hiçbir pakete sığmayacak olan onsuz gider. log2(üye sayısı) kadar kereden fazla anlatılmış broadcast'ler kaldırılır (`limit` 3'ten başlar ve her yarılamada 2 artar). Yerleşim: 1 bayt format, 16 bayt MAC, (format 2: 128 bayt hex imza), JSON gövde. İmza ağ id'sini + format baytını + gövdeyi kapsar, böylece kimse formatı düşüremez. MAC formatı + imzayı + gövdeyi kapsar. Sonucu yok sayan bir callback ile gönderir. Sertifikanın gidip gitmediğini döner. Çok uzun bir `who` daha az ad sorar; sığmayan bir `told` ise bu sunucunun sertifikası olmadan gider: soran onun bir paketini açabilmiştir, yani sertifika onda vardır.
#### `holds_ours(state, target)` — bir üyede bu sunucunun sertifikası kesinlikle var mı; varsa paketleri onsuz da açar.
#### `send_all(state, port, to, target, type)`
Tüm üye listesini gerektiği kadar pakette gönderir (her paketin başında duranlar dahil, her biri yaklaşık 1400 bayt). `sync`/`synced` için kullanılır. Ayakta olan üyeler ve çok ilerideki sayılar için stamp koyar, sertifika koymaz.
#### `send_told(state, port, to, target, names)`
`who`'nun cevabı: burada ayakta olan her ad için, en çok sekiz tane, durumu, stamp'i ve sertifikasıyla bir `told` paketi.
#### `publish(state)`
Üye sağlığını (ve bu sunucuyu her zaman alive olarak) mutex altında `published` içine kopyalar, `health()` için. Her turun sonunda ve `apply` bir üyenin durumunu değiştirdiğinde hemen; böylece bir anda giderilen bir şüphe bir sonraki tura kadar sayılmaz.
#### `persist(state, update)`
Worker üzerinde `network_members` tablosuna bir veritabanı upsert'ü kuyruğa alır. Ad `network_removed` içindeyse ya da sertifikanın anahtarı `network_forgotten` içindeyse insert atlanır. Yine de satırı kaldıran transaction'ı bekleyip satırı hemen ardından geri koyabilir; bu yüzden aynı transaction'daki ikinci bir komut böyle bir satırı yeniden siler: unutulan bir ad serbest kalır. Yeni değer boşsa bölge ve sertifika korunur; port 0 ise korunur. `takes_games` hiç değiştirilmez. Henüz olmayan bir satır false alır: katılan bir sunucunun satırı, kurulumunda söylenenle birlikte zaten vardır; demek ki bu satır veritabanının daha eski bir kopyası geri konduktan sonra gelmiştir ve önce admin evet demelidir.
#### `write_incarnation(state)`
Güncel incarnation'ı Worker üzerinde `site_settings.gossip_incarnation` için kuyruğa koyar, bir sonraki başlangıç oradan devam eder.
#### `suspect(state, name)` (önceden bildirilmiş, sonra tanımlanır)
Üye alive ise "no answer from" yazdırır ve mevcut incarnation'ında bir Suspect update uygular.
#### `try_address(state, name, address)`
Bir adrese, üyenin orada olup olmadığını kendi numarası olan bir ping ile sorar; ilkiyle birlikte kullanılan adrese de sorar. Bir adın götürdüğü yer ve bir paketin geldiği yer yalnızca ipucudur; cevap veren, üyenin anahtarını taşır. Aynı anda en çok `kMaxTries`; zaten sorulmuş olan, `settle`'a kadar yeniden sorulmaz.
#### `settle(state, name, member)`
`kTryTime` sonra cevap veren adresler arasından seçer: önce adın götürdüğü, sonra kullanılan, başka biri ancak ikisi de tek kelime etmediyse. Böylece başka bir üyenin paketlerini aktaran bir üye onun adresi olamaz. Bir taşınmayı loglar ("gossip: X answers at ...") ve cevabı not eder.
#### `note_answer(state, name, member, from)`
Üyenin buradan cevap verdiğini `answered` içinde hatırlar; yeniyse ya da `kWriteAnswered` kadar eskidiyse `network_members.addresses` sütununa yazar.
#### `look_up(state, name, member)`, `learn_address(state, name)`
Bir adın aramasını başlatır. `learn_address` bunu adresi olmayan bir üye için, `kLookAgain`'de bir yapar. Port yok: suspect işaretle (ping atılamaz).
#### `take_lookup(state, name, found)`
Ad sunucusunun cevabı. Adresi olmayan bir üye, adının ya da `answered`'ın ilk adresini alır. Üye sessizse (ya da kullanılan adres adının adreslerinden değilse) diğerleri, son bir günde cevap verdikleriyle birlikte denenir. Hiçbir yere çıkmayan ad: suspect işaretle (yoksa sonsuza dek alive kalırdı). Başlangıçtan önce bilinen bir üye tüm listeyi ("sync") şimdi alır.
#### `find_members(state)`
Turda bir: her üye için `settle`, biten ya da `kLookupTimeout`'tan uzun süren aramalar ve sıradaki ad: en uzun bekleyen, turda en çok bir tane. `kSilent` süresince sessiz kalan bir üyenin adı `kLookAgain`'de bir, duyulan birininki `kLookAtAll`'da bir aranır. Böylece taşınan bir üye 90 saniye içinde bulunur; kendi paketleri, bu sunucu ona yazmadan önce içeri giremese bile.
#### `take_away(state, name)`
Bir üye `members`'tan çıkar. Onun bir adresi artık başka bir üyenin adresi değildir, o üyenin adı oraya götürmüyorsa.
#### `tell(state, update)`
Bir update'i broadcast için kuyruğa alır, aynı ad için eski olanın yerini alır.
#### `certified(state, update)`
Update'in sertifikasını `network::certified` aracılığıyla main'in genel anahtarına göre kontrol eder.
#### `key_in(certificate)`
Bir sertifika metnindeki üye anahtarı.
#### `newer_certificate(current, offered)`
Sunulan bir sertifika bilineni değiştirmeli mi? Bilinen eksikse veya `issued` zamanı yoksa true. Aksi hâlde sunulanın en az o kadar yeni bir `issued` değeri olmalı ve anahtarlı bir sertifika anahtarsız bir tanesiyle asla değiştirilmez (eski bir sertifika hâlâ imzalıdır ve üye anahtarsızmış gibi konuşmak için kullanılabilirdi).
#### `set_certificate(member, certificate)` — sertifikayı ve anahtarını saklar.
#### `stamped(state, key, update)` — üye bu incarnation ve portta "alive" imzasını kendisi attı mı.
#### `apply(state, update, reporter="")`
Gossip'in kalbi: bir bilgi bilinenden yeniyse alır, sonra iletir. Adımlar sırayla:
1. `removed` içindeki adlar yok sayılır.
2. Bu sunucuyla ilgiliyse: biri mevcut ya da daha yüksek bir incarnation'da ayakta olmadığını söylerse, onun bir üstüne çık ve bunu yaz (çürüt); her paket bu sunucuyla başladığı için herkes duyar. Diğerleri, buradaki saatin ileri olduğu zamandan daha yüksek bir sayı biliyor olabilir. Saatin bir haftadan (`kMaxAhead`) fazla üstündeki (`far_ahead`) bir sayı uydurmadır ve yok sayılır; ancak bu sunucunun şu anki sayısıysa ya da bu sunucunun onun için imzaladığı stamp'i taşıyorsa (ve `kHighest`'in, 2^62'nin altındaysa) kabul edilir.
3. Kimsenin bilmediği bir üye geçerli bir sertifika ister; bilinen üyeler için değişen rol veya bölge de sertifika ister.
4. Üye için hangi anahtarın imzaladığını bul (haberdeki daha yeni bir sertifika yeni bir tane taşıyor olabilir).
5. Bir reporter ilettiyse: bilinmeyen üyeler yalnızca alive olarak girer; anahtarlı bir üye alive iddiası için geçerli bir stamp'e sahip olmalı; üyenin hiç kullanmadığı kadar yüksek bir incarnation'daki "düştü" iddiası uydurmadır ve yok sayılır.
6. Reporter'dan gelen down/suspect iddiaları 30 s içinde iki farklı suçlayıcı (`accusers`) ister.
7. Girdiyi oluştur veya güncelle; sertifikayı sakla; üyenin kendi build bilgisi yalnızca üyenin kendisinden kabul edilir.
8. Yenilik testi: alive daha yüksek incarnation ister; suspect (alive ve incarnation >=) veya (suspect ve incarnation >) ister; dead zaten dead olmamayı ve incarnation >= ister. Aksi hâlde dön.
9. Portu güncelle (değişirse adresi sıfırla), durum değişikliklerini logla ("gossip: X is dead, it was alive"), rol, status, bölge, incarnation; alive olunca accusers'ı temizle ve stamp'i koru.
10. Haberi `tell` et, sertifikayla yalnızca o yeniyken; status/bölge/sertifika/yeni ise `persist`; `learn_address`. Yeni bir sertifika, başka hiçbir şey yeni olmasa da yazılır.
#### `start(state)`
Sunucu hazır olana kadar her turda çalışır. Ayarları okur; `setup_done`, ağ id'si, gossip anahtarı ve node adı gerekir, yoksa hiçbir şey yapmaz. Kimliği, anahtarları ve `signs` değerini ayarlar, sonra `remember`'ı Worker'a verir. Veritabanı cevap vermezse bir sonraki tur yeniden dener (`starting`).
#### `remember(state, name)`
Worker üzerinde. `site_settings.gossip_incarnation`'ı saate, orada duran daha yüksekse onun bin (`kUnwritten`) üstüne yükseltir ve `network_members` (`addresses` ile birlikte) ile `network_removed` içindekileri yükler. Döngüye dönünce bu sunucu o incarnation ile hazırdır; erken kabul edilen üyeleri uygular, `members`'ı doldurur, bütün adları aynı anda arar ve yayımlar. `suspect` olarak saklanan bir üye alive başlar: ne zamandan beri şüpheli olduğunu kimse bilmez, bu yüzden cevap vermek için diğerleri kadar zamanı olur.
#### `pick(state)`
Kime ping atılacağını seçer: her 5. turda adresi olan rastgele bir ölü üye; aksi hâlde karıştırılmış sıradaki bir sonraki (adresi olmayan üyelerden bir adres öğrenmeleri istenir; ölüler atlanır). Seçilebilecek kimse yoksa boş döndürür.
#### `round(state, port)`
1 saniyelik tick. Ready olmadan önce `start`'ı çağırır. Sonra: ayarlarda bölge, ad veya sertifika değiştiyse bunları güncelle, incarnation'ı artır ve yaz (yönetici bölgeyi yeniden adlandırdı; ya da bu sunucunun anahtarıyla bir sertifika geldi, artık imzalıyor). Gossip anahtarı değiştiyse eskisini 2 dakika sakla ve üyelerin nereden cevap verdiğini unut: her biri bunu yeni anahtar altında yeniden gösterir. Main'in genel anahtarını yenile. Son probe hiç ack almadıysa (yardımcılar aracılığıyla bile) o üyeyi suspect işaretle. 5 s suspect olan üyeler dead olur. Probe periyodundan eski relay'leri bırak. `find_members` herkesin nerede olduğuna bakar. Bir hedef `pick` et, `ping` gönder ve 400 ms sonra hâlâ ack yoksa en fazla 3 rastgele alive yardımcıya `req` ("lütfen benim için X'e ping at") gönderen bir kontrol zamanla. `publish` ile biter. Ack 400 ms içinde gelmezse hedefin sertifikamızı taşıdığı unutulur, onu kaybetmiş olabilir.
#### `sender_key(state, from, message)`
Paketi imzalamış olması gereken anahtar: gönderen için bilinen, ya da gönderenin ilk update'te taşıdığı kendi sertifikasındaki daha yeni bir anahtar (sertifikalı ve yeniyse).
#### `receive(state, port, packet)`
Bir UDP datagram'ını işler. Sırayla reddeder: ready değil, kesilmiş, çok kısa; okunamayan format (`protocol::readable`, yani `kOldest` 2 iken format 1 düşürülür); yanlış MAC (güncel anahtar veya 2 dakika içinde eski anahtar); replay (format baytı + MAC etiketi yaklaşık iki skew penceresi boyunca hatırlanır, `kMaxSeen` ile sınırlı); `t`, `f`, `ts` içeren bir JSON nesnesi değil; zaman 60 s'den fazla sapmış; kendisinden gelen paket; bilinmeyen bir addan format 1; yanlış imza (format 2 bir anahtar ve geçerli bir imza ister; format 1 yalnızca anahtarı olmayan bir üyeden kabul edilir; `kOldest` 2 iken iki format-1 kontrolüne de ulaşılamaz). Sonra `u` ve `x` içindeki her update'i gönderen reporter olarak uygular, `heard` ve `last_seen` değerlerini kaydeder, henüz adres yoksa paketin geldiği yeri adres olarak alır, başka bir yerse orayı `try_address` ile sorar ve `t`'ye göre davranır: `ping` -> `ack`; `ack` -> cevap verdiği denemeyi işaretle (aynı numara, sorulan adresten), acked işaretle veya relay isteyene ilet; `req` -> hedefe ping at ve bir `Relay` hatırla; `sync` -> tüm listeyle `synced` yanıtla, gönderen yeni başlamış olabilir ve sertifikamızı yeniden alır; `who` -> `send_told`. Listelerde burada bilinmeyen ve sertifikasız gelen, ayakta bir üye `who` ile sorulur, en çok sekiz ad. Hedefin, sertifikamızla giden bir ping'e kendi verdiği ack `holds`'u ayarlar.

**Genel fonksiyonlar:**

#### `gossip::run(config)`
Tsunagi döngüsünü (`kEntries`, `kBufferCount`, `kBufferSize`) oluşturur, `gossip_address:gossip_port` üzerinde bir UDP soketi bind eder, zamanlayıcıları, Worker'ı ve State'i yapar (adreste iki nokta üst üste varsa v6). `peer`/`port` değerlerini ayarlar. Receive callback'ini, `probes.every(1 s, round)` ve `syncs.every(30 s)` kaydeder (rastgele bir alive üye tüm listeyi alır). `active_loop`/`active_state` yayımlar, "gossip on udp ..." yazdırır, döngüyü çalıştırır ve sonunda pointer'ları temizler. Bind başarısız olursa fırlatır (`main.cpp` içinde yakalanır). Alma callback'inde hata atan bir paket loglanır ve kaybolur, gossip sürer; soketin bir hatası en çok `kTellErrors`'ta (10 sn) bir loglanır ve Tsunagi almaya devam eder.
#### `gossip::admit(...)`
Mutex altında döngüye post eder: ready ise incarnation 0'da bir Alive update'i `apply` eder ve yayımlar; henüz ready değilse kaybolmasın diye `admitted` içine kuyruğa alır. Gossip çalışmıyorsa hiçbir şey yapmaz.
#### `gossip::forget(name)`
Post eder: `removed` içine ekle, members ve broadcasts içinden sil, yayımla.
#### `gossip::drop(name)`
Post eder: members ve broadcasts içinden sil, yayımla; ad geri dönebilir.
#### `gossip::health()`
`published` kopyasını mutex altında döndürür.

### `backend/src/network/homes.cpp` — oyunların nerede yaşadığı ve main'in üyelerle nasıl konuştuğu

#### Sabitler
`kTicketHeader` = `X-Ansekai-Ticket`; `kFileRoute` = `/api/storage/file` (adresinde ticket alan tek route, çünkü resimler ve indirmeler başlık gönderemez); `kTicketPrefix` = `t2` (geliştiricinin elindeki panel ticket'ı); `kProgram` = `p` (bir programın istediği ticket'ta zamanın arkasında durur), `kProgramFormat` = 3 (bu biçimdeki üyeler bunu bilir); `kMemberTicketPrefix` = `t3` (main'in bir amaçlı tek çağrı için ticket'ı); `kMainTicket` = `-`; `kNodeHashSize` = 16 (bir ticket üyesini adının hash'inin ilk 16 hex karakteriyle adlandırır); `kForwardTicket` = 60 s; `kPanelTicket` = 5 dakika; `kConnectTimeout` = 3 s; `kTimeout` = 15 s, bir çağrının tuttuğu bütün yollar için toplam; `kLeast` = 100 ms, bundan az süre kaldıysa ikinci yol denenmez; `kMaxInFlight` = 16; `kFailuresToOpen` = 3; `kOpenFor` = 10 s; `kJobPeriod` = 10 s; `kKeyRounds` = 6 (bir node main'den her dakika anahtarı ister); `kPendingGiveUp` = "2 minutes"; `kPurgeAfter` = "60 days" (silinen bir oyunun sakladıkları bu kadar kalır; kaydı ve faturaları sonsuza dek kalır).

Ticket metin formatları: panel ticket'ı = `t2.<user>.<game>.<memberhash>.<expiry seconds>.<signature>` (6 parça), bir program istediyse imzadan önce `.p` ile (7 parça); üye ticket'ı = `t3.<purpose>.<user>.<game>.<memberhash>.<expiry>.<signature>` (7 parça). İmza, son noktadan önceki her şeyi kapsar.

#### Özel durum
- `keys_mutex`, `remote_keys`: bir oyunun API anahtarı -> onu çalıştıran üyenin adı. `misdirected` tarafından kullanılır.
- `members`: `network_members` içindeki adlar, aynı mutex altında; veritabanına ilk kez sorulana kadar boştur.
- `struct Breaker`: üye başına devre kesici (circuit breaker) ve istatistikler (`in_flight`, `failures`, `opened`, `open_until`, `calls`, `failed`, `milliseconds`, `last_failure`).
- `breakers_mutex`, `breakers`: üye adına göre breaker'lar. `asking`, `may_ask` kullanan çağrılar için ikinci bir map'tir: yavaş bir oda bir oyunun panelini kapatmamalı, tersi de olmamalıdır.
- `count_failure(breaker, started)`: bir çağrı cevap almadı. Arka arkaya üçüncüsü üyeyi `kOpenFor` kadar dinlendirir, ondan sonra tek bir tanesi yeter; dinlenmeden önce başlamış bir çağrı yeni bir şey söylemez.
- `seems_out(home)`: `members`'ın bildiği kadarıyla bu sunucu üye değil mi, veritabanına sormadan. `out(home)`: aynısı, ama birini geri çevirmeden önce son sözü veritabanı söyler; az önce katılan bir üye listede henüz olmayabilir. Bu sunucunun kendisi hiçbir zaman dışarıda değildir.

#### `wall_ms()` / `now_seconds()` — 1970'ten beri duvar saati ms / saniye.
#### `text_field(body, name)` — bir JSON nesnesinin string alanı veya boş string.
#### `node_hash(name)` — bir üye adının SHA-256'sının ilk 16 hex karakteri: bir ticket'ın hangi üye için olduğu.
#### `split(text, separator)` — bir string_view'ı tek karakter üzerinden parçalara böler (her zaman en az bir parça).
#### `handle()`
Thread başına (thread_local) bir curl handle, her kullanımda sıfırlanır, böylece bağlantılar açık kalır ve her çağrıda TLS ödenmez.
#### `call(method, url, body, content_type, ticket, timeout)`
libcurl ile HTTP çağrısı: `X-Ansekai-Ticket` ve `X-Ansekai-Protocol` başlıkları (`protocol::sending()`'den), isteğe bağlı `Content-Type`; bağlanma süresi 3 s, toplamda çağrıdan kalan süre; GET ve HEAD dışında gövde gönderilir. Cevap `http::collect` üzerinden okunur, 32 MiB'ı aşan bir cevap cevap sayılmaz. Yönlendirmeler izlenmez. curl başarısız olursa status'u 0 olan bir `Answer` döner. İçerik türü varsayılan olarak `application/json`'dır. `call_member` içinde yedek yol olarak kullanılır.
#### `repeatable(method, path)` — bir çağrı iki kez varabilir mi: GET, HEAD ve üyeler arasındaki route'lar (`/api/network/`); bunların işleri onları zaten yeniden gönderir. Sahibinin panelde yaptığı bir değişiklik öyle değildir.
#### `passed_on(answer)`
Bir node'un cevabı, sahibinin tarayıcısının aldığı haliyle: yalnızca veri. Yalnızca `application/json`, `application/octet-stream` ve `image/png` (bir mailin resmi) geçer; başka bir tür, 200'ün altında ya da 599'un üstünde bir status ya da bir yönlendirme 502 `node_failed` olur. Cevap `X-Content-Type-Options: nosniff` ve `Content-Security-Policy: default-src 'none'; sandbox` taşır, bir dosyanın baytları ayrıca `Content-Disposition: attachment`. Bir resim `Cache-Control: private, max-age=86400, immutable` alır, adresi onu kalıcı olarak adlandırır. Node'un gönderdiği başka hiçbir şey geçmez, ne bir başlık ne bir çerez.
#### `node_down(home)` — 503 `{"error":"node_down","node":home}`.
#### `user_json(database, user_id)`
Bir node'un tuttuğu hâliyle hesap, parolasız (node üzerinde kimse giriş yapmaz): id, email, displayName, username, `planId` (`auth::find_plan`'in id'si, herkes sınırsızken `unlimited`; kimsenin bilmediği biri olduğu gibi gider, node hesabı reddeder ve elindekini korur), `planLimits` (`plan_store::definition`, yalnızca derlemedekilerden olmayan bir plan için), `plan` (eski derlemedeki bir node için aynısı: o üç plan bilir, bu yüzden diğer her plan orada `live` olur, bir süre için fazla ama hiçbir şey kaybolmaz), status, statusUntil, statusReason, spendRules, `lockedGames` (planın oyun sınırı yüzünden kilitli oyunların id'leri), `jamGames` (bir game jam'in yerindeki her oyun için planın üstüne ne aldığı ve bittiği saniye) ve `mail` (bizim adreslerimizden giden mailler için: `limit`, adminin onayladığı günlük mail sayısı, yoksa 0; `plan`, onaylandığı plan, yukarıdaki gibi `planLimits` ile; `stopped`, `texts`, `all` ya da boş). Maillerin neden durduğu main'de kalır. Kullanıcı yoksa null JSON döndürür. Hold da birlikte gider, böylece node askıya alınmış bir hesabın oyunlarını kendisi durdurur.
#### `plan_of(user)`, `learn_plans(database, user)`
Main'in söylediği plan; eski derlemedeki bir main `planId` demiyorsa `plan`. Bir de hesabın planları: hesaptan hiçbir şey saklanmadan önce saklanır (`plan_store::learn`) ve belleğe okunur, çünkü burada kimsenin bilmediği bir planla loop'ları durur ve önbelleği giderdi. Bir plan eksikse ya da sayıları aralığının dışındaysa false.
#### `store_user(database, user)`
O kullanıcıyı node'un `users` tablosuna upsert eder. `suspended`/`banned` dışındaki status `active` olur. Eksik `spendRules` `{}` olur.
#### `store_jam_games(database, user_id, user)`
`games.extra_limits` alanını `jamGames`'ten yazar, orada adı geçmeyen bir oyunun planının üstünde bir şeyi yoktur. Alanı olmayan bir hesap hiçbir şeyi değiştirmez.
#### `store_mail(database, user_id, user)`
`mail` alanını node'un `users` tablosundaki `mail_day_limit`, `mail_day_plan` ve `mail_stopped` sütunlarına yazar. Yanlış türdeki değerler yok sayılır, limit 0 ile 10^9 arasında tutulur. Sonra `game_mail::try_again`: bu hesabı bekleyen mailler hemen yeniden sorulur. Alanı olmayan bir hesap hiçbir şeyi değiştirmez.
#### `took_everything(user, answer)`
Bir node hesabın hepsini aldı mı. Cevabında `jamGames`, `mail` ve `plans` der, eski sürümdeki biri demez. Hesabın orada bir şeyi ya da derlemedekilerden olmayan bir planı varsa bu teslim edilmemiş sayılır ve node güncellenene kadar hesap yeniden gider.
#### `node_create(request)` (route `POST /api/network/games`)
Yalnızca bir node üzerinde, bir `create` üye ticket'ı ile. Gövde, id'leri ticket ile eşleşen `game` ve `owner` nesnelerini içermelidir (aksi hâlde 400 invalid_request; node değilse veya ticket yoksa 404). Önce hesabın planları gelir (409 `unknown_plan`, o zaman hiçbir şey saklanmaz). Tek bir transaction'da sahibi saklar, oyunu ekler, game jam'inin eklediğini ve hesabın ne kadar mail atabileceğini yazar (`ON CONFLICT DO NOTHING`, bu yüzden kaybolan bir yanıttan sonra yeniden deneme sorun değildir). 201 `{jamGames: true, mail: true, plans: true}` döndürür.
#### `node_drop(request)` (`POST /api/network/games/drop`)
Yalnızca node, `drop` ticket'ı, oyun bir UUID olmalıdır. O sahibin oyun satırını siler: main'in vazgeçtiği ve kimsenin hiç ready görmediği bir oyun.
#### `node_stop(request)` (`POST /api/network/games/stop`)
Yalnızca node, `stop` ticket'ı. Oyunu silinmiş işaretler, döngülerini (`loops::stop_game`), istemcilerini (`players::stop_clients`) ve cache'ini (`cache::drop_game`) durdurur, mail hesaplarının parolalarını boşaltır (`game_mail::forget_logins`). Sakladıkları daha sonra `purge_deleted` tarafından temizlenir.
#### `purge_deleted(database)`
60 günden fazla önce silinmiş ve henüz temizlenmemiş oyunlar için: döngüleri durdur ve `games::purge_game` çağır, önce silinen önce gelir. Bir tur en çok `kPurgeFor` çalışır, büyük bir oyun birçok tur sürer. Gidemeyen biri stderr'e yazılır ve sırayı kendinden sonrakilere bırakır. Her sunucuda kendi oyunları için çalışır.
#### `node_user(request)` (`POST /api/network/users`)
Yalnızca node, game `-` ile `user` ticket'ı. Gövde hesap JSON'udur; id ticket ile eşleşmelidir. Önce hesabın planları gelir (409 `unknown_plan`, o zaman hiçbir şey saklanmaz ve main yeniden gönderir). Hesabı, game jam'lerin oyunlarına eklediğini ve ne kadar mail atabileceğini saklar, planı döngülere uygular (`loops::apply_plan`), sonra sahibin oyunlarının `locked_at` değerini `lockedGames`'e göre günceller ve kilitli oyunların döngülerini durdurur. Hesap askıdaysa (status active değil ve süresi dolmamış) kullanıcının tüm döngülerini durdurur. Son olarak `players::follow_hold` bağlı istemcileri keser. Bu sürümün aldıklarını söyleyen `{jamGames: true, mail: true, plans: true}` cevabını verir.
#### `regions(request)` (`GET /api/regions`)
Giriş yapmış bir kullanıcı ister (aksi hâlde 401). Yeni oyun kabul eden bir sunucusu olan her bölgeyi (`network_members` içinden, bölgesi ve `takes_games`'i olan satırlar) bu sunucuların sayısı, sağlıklı sayısı ve bir `probe` adresiyle listeler (tarayıcının ping ile zamanladığı URL'si olan sağlıklı bir sunucu; boş string bu sunucu demektir; bölgenin hiçbir sunucusu sağlıklı değilse JSON null). Ayrıca `default` bölgeyi (`default_region`) ve hiçbir sunucu yeni oyun kabul etmiyorsa false olan `open`'ı verir.
#### `panel_ticket(request)` (`POST /api/game/ticket`)
Dosyaları home'un kendisiyle taşıyan panel dosya tarayıcısı için. Kullanıcı giriş yapmış ve oyunun sahibi olmalıdır (aksi hâlde 404 game_not_found). Oyun buradaysa boş url ve ticket döndürür. Oyun pending ise veya home'u ölüyse 503 node_down. Aksi hâlde home URL'sini ve 5 dakikalık bir ticket döndürür. Bu ticket resimlerin adreslerinde durur, bu yüzden içinde `person` false'tur: onu elinde tutan, sahibin kendisi değildir.
#### `home_of(request)` (`GET /api/network/home`, istemci route'u)
Herhangi bir üye bir oyunun nerede yaşadığını yanıtlar, API anahtarıyla seçilir (`X-Ansekai-Key` başlığı veya `key` sorgusu). `{home, region}` döndürür; `home` home'un URL'sidir (`network::url_of`) veya boştur (sorduğun yerde kal), home'u olmayan ya da home'u bu main olan oyun için. Bilinmeyen anahtar 404 game_not_found verir. `players::add_client_route` ile kaydedilir. Ağdan çıkarılmış bir home 503 node_down verir.
#### `forget_key(key)` — bir anahtarı `remote_keys` içinden kaldırır.
#### `sweep_pending(database)`
Her `pending` oyun için `open_remote` dener. Başarılıysa (boş sonuç) oyun ready olur ve döngü sonrakine geçer. Başarısız olduysa ve oyun 2 dakikadan eskiyse (SQL bayrağı `created_at < now() - 2 minutes`), satır silinir (`WHERE state = 'pending'`), anahtarı unutulur ve home'a bir `drop` ticket'ı ile onu da düşürmesi söylenir (oyunu yine de yazmış olabilir). Bir log satırı "game X was dropped, Y never took it" der. Daha genç başarısız oyunlar pending kalır ve sonraki turda yeniden denenir.

**Genel fonksiyonlar:**

#### `homes::call_member(...)`
Devre kesici + transport seçimi. Ağın dışındaki bir sunucuya (`out`) hiçbir şey gitmez: 503 node_down. Çağrıyı sayar. Üye "kendi hâline bırakılmışsa" (`open_until` gelecekteyse) 503 node_down döner; 16 çağrı yoldaysa 503 node_busy döner; ikisi de başarısız sayılır. Aksi halde `in_flight`'ı artırır ve önce `peers::call`'ı dener (başlıklar: ticket ve protokol formatı). Üye çağrıyı hiç almadıysa (`Unsent`) ya da çağrı `repeatable` ise kalan süreyle libcurl `call`'a döner; varmış olabilecek bir değişiklik yeniden gönderilmez. Bir koruyucu (`InFlight`), çağrı nasıl biterse bitsin, bir şey fırlatsa bile `in_flight`'ı azaltır. Status != 0: hataları sıfırlar, süreyi ekler, cevabı döner (4xx/5xx de cevaptır). Status 0: `count_failure` ve 503 node_down.
#### `homes::in_network(member)`
Ağın bir üyesi mi, bellekteki listeden: liste, sunucu dinlemeye başlamadan önce ve veritabanı yokken de oradadır. `rooms/network.cpp` eski sunucuların yolculukları için sorar.

#### `homes::may_ask(member)` / `homes::asked(member, answered)`
`call_member` üzerinden gitmeyen sunucular arası çağrılar için aynı dinlenme, örneğin odaların verisi ve sinyalleri: önce sor, sonra nasıl gittiğini söyle.
#### `homes::ticket(...)`
`t2...` metnini, `person` false ise `.p` ile, oluşturur ve `settings->ticket_private` ile imzalar. Gossip'teki en yeni biçimi `kProgramFormat`'ın altında olan bir node, güncellenene kadar bildiği ticket'ı, `.p` olmadan alır. Özel anahtar boşsa (node'larda) `runtime_error("only the main signs tickets")` fırlatır.
#### `homes::member_ticket(...)` — aynısı, `t3` ve amaçla.
#### `homes::read_member_ticket(request, purpose)`
Kontroller: 7 parça, önek `t3`, amaç eşit, genel anahtar biliniyor, user ve game her biri `-` veya bir UUID, üye hash'i bu sunucunun `node_name` hash'ine eşit, expiry ayrıştırılmış ve geçmemiş, imza `ticket_public`'e göre geçerli. `Ticket{user, game}` veya boş döndürür.
#### `homes::read_ticket(request)`
`t2` için aynısı (6 parça ya da imzadan önce `p` ile 7 parça: o zaman `person` false'tur). Yalnızca `/api/storage/file` üzerinde GET/HEAD için ticket `ticket` sorgusundan gelebilir (loglarda veya bağlantılarda kalabilir, bu yüzden başka hiçbir route bunu kabul etmez).
#### `homes::request_game(request)`
`games_differ` ise boş; aksi hâlde sorgu `id`, sorgu `gameId`, gövde `gameId` içinden boş olmayan ilki.
#### `homes::games_differ(request)`
`id`, `gameId` veya gövde `gameId` farklı oyunları adlandırıyorsa ya da gövde `gameId` bir string değilse true.
#### `homes::forward(request)`
Yalnızca main; yalnızca `/api/game` yolları veya `/api/game/` altındakiler, `/api/game/ticket` ve `/api/game/delete` hariç. Bir UUID oyun ve giriş yapmış bir sahip ister (aksi hâlde boş = burada işle). Oyunun home'u başka bir üyeyse: pending -> 503 game_pending; dead -> node_down. Kendi mail hesabını kaydetmek (`/api/game/mail/save`), adres bizim adreslerimizin alan adında ya da altındaysa 400 `address_of_site` verir: bir node bu alan adını bilmez. Aksi hâlde home'u aynı method, path, sorgu, gövde ve content type ile ve 60 s'lik bir ticket ile çağırır ve onun status, content type ve gövdesini döndürür. `main.cpp` içinde `router.set_forward` ile kaydedilir. Cevap tarayıcıya `passed_on` üzerinden gider. Her çağrıdan sonra `game_mail::tell_owner`'a sorar; o da oyunun mail hesapları değiştiyse sahibe yazar, orada cevap gelmemesi evet gibi sayılır.
#### `homes::misdirected(request)`
Yalnızca main, `/api/network/*` ve `/api/rooms/link` için atlanır. API anahtarını okur (başlık veya `/api/` yolları için `key` sorgusu) ve `remote_keys` içinde arar. `/api/storage/file` için bir GET home'a yönlendirme alır; başka her şey `home` ile 421 `wrong_home` alır, istemci CORS başlıklarıyla. Oyun istekleri için `site/site.cpp` tarafından çağrılır. Ağdan çıkarılmış bir home 503 node_down verir, kimse oraya gönderilmez.
#### `homes::load(database)` — `load_members`, sonra `remote_keys` tablosunu home'u başka bir node olan oyunlardan doldurur.
#### `homes::load_members(database)` — `network_members` içindeki adları `members`'a okur; aynı anda tek yükleme, eski bir cevap yenisinin yerine geçmesin diye. Başlangıçta, bir üye katılınca ya da çıkarılınca ve `run`'ın her turunda çağrılır.
#### `homes::place(database, region)`
Henüz ağ yok: bu sunucu oyunu tutar. Aksi hâlde bölge temizlenir (400 invalid_region); bölgenin yeni oyun kabul eden üyeleri en az oyun, sonra katılım zamanı, sonra ada göre sıralanır. Hiç yoksa: hiçbir yerde kabul eden sunucu yoksa 409 `new_games_closed`, bölge varsa açık bölgelerle birlikte 409 `region_closed`, bölge yoksa 400 unknown_region. İlk seçim: bu sunucu, veya gossip'in alive gördüğü ve paket duyduğu bir üye (`last_seen > 0`). Aksi hâlde ilk "şüpheli" (doubtful) üye (suspect, veya alive ama hiç duyulmamış). Aksi hâlde 503 region_down. Gossip'in hiç tanımadığı bir üye asla seçilmez.
#### `homes::open_remote(database, home, game_id)`
Oyunu okur (satır yoksa 404 game_not_found), anahtarını hemen `remote_keys` içine hatırlar (bir istemci beklerken onun için main'e ulaşamaz), oyunu ve sahip JSON'unu bir `create` ticket'ı ile POST eder. 201 dışında bir hatada bir hata yazdırır ve 503'ü (veya çağrı hatasını) döndürür. Başarıda `state='ready'` yapar ve home her şeyi aldıysa (`took_everything`) teslim edilen hesap revizyonunu `account_deliveries` içine kaydeder.
#### `homes::call_stats()` — breaker'lardan `CallStats` oluşturur; `average_ms` = toplam ms / yanıt alan çağrılar; `left_alone` açıkken yukarı yuvarlar (+1).
#### `homes::stop_remote(...)` — `stop` ticket'ı ile POST `/api/network/games/stop`; status 200 olunca `home_stopped = true` yapar.
#### `homes::push_user(database, user_id)` — kullanıcının oyunlarının ölü olmayan her ayrı uzak home'u için `deliver_account` çağırır.
#### `homes::deliver_account(...)` — önce hesap revizyonunu okur, `user_json`'ı bir `user` ticket'ı (game `-`) ile POST eder ve 200'de, node her şeyi aldıysa (`took_everything`), `GREATEST(eski, çağrıdan önce okunan revizyon)` değerini `account_deliveries` içine kaydeder. Çağrı sırasındaki bir değişiklik sonraki turda yakalanır.
#### `homes::down(home)` — gossip status'u "dead" ya da sunucu ağın dışında. Gossip'in henüz bilmediği bir üye down değildir.
#### `homes::run(stop)`
Her 10 s'de bir try/catch içinde döngü ("network jobs failed"). Ağı olan main üzerinde: `sweep_pending`; `account_deliveries.revision` değeri `users.account_revision`'dan eski olan home'lara hesapları teslim et (ready, temizlenmemiş, down değil); silinmiş ve `home_stopped` olmayan uzak oyunları durdur. Herhangi bir sunucuda setup tamamsa: `load_members` ve `purge_deleted`. Her 6. turda (yaklaşık bir dakika, ilkiyle başlayarak): bir node `network::refresh_key` çağırır; her sunucu `network::write_members` çağırır. Durdurulunca uyanan bir condition variable ile bekler.
#### `homes::add_routes(router)`
Kaydeder: `GET /api/regions`, `POST /api/game/ticket`, `POST /api/network/games`, `.../games/drop`, `.../games/stop`, `.../users` (hepsi `RouteMode::Blocking`), istemci route'u `GET /api/network/home` ve tarayıcıların bir bölgeye uzaklığı ölçmek için zamanladığı küçük `GET /api/network/ping` (gövde `{}`, `Cache-Control: no-store`, bir CORS preflight ile).

#### `homes::answered_since(member, moment)`
`asked`'in duyduğu bir çağrı, o andan beri üyeden cevap aldı mı. Bir home'a yolculukları cevapsız kalan bir oyun buna kadar dinlenir: beat'ler bu arada devam eder ve cevaplanan ilki home'un geri geldiğini söyler.

## Ayarlar, sabitler ve sınırlar

| Name | Value | Meaning |
|---|---|---|
| `kProbePeriod` | 1 s | tur başına bir ping |
| `kAckTimeout` | 400 ms | yardımcılara sormadan önce bekleme |
| `kSuspectTimeout` | 5 s | suspect, dead olur |
| `kSyncPeriod` | 30 s | tam liste değişimi |
| `kIndirectProbes` | 3 | başarısız ping başına yardımcı sayısı |
| `kDeadProbeEvery` | 5 rounds | ölü bir üyeyi dene |
| `kMaxPacket` | 1400 | paket boyutu sınırı |
| `kMacSize` / `kSignatureSize` | 16 / 128 | MAC baytı / hex imza uzunluğu |
| `kMaxSkew` | 60000 ms | izin verilen saat farkı |
| `kAccusationWindow` / `kAccusers` | 30 s / 2 | "down"a inanmak için gereken üye sayısı |
| `kOldKeyFor` | 2 min | eski gossip anahtarı tolerans süresi |
| `kMaxSeen` | 200000 | replay bellek sınırı |
| `kMaxAsked` | 8 | bir `who` içindeki adlar ve ona verilen cevaplar |
| `kUnwritten` / `kMaxAhead` | 1000 / 1 hafta | bir başlangıcın atladığı incarnation / saatin ne kadar üstüne inanılacağı |
| `kHighest` | 2^62 | imzalı bir numaraya da bunun üstünde inanılmaz |
| `kTellErrors` | 10 sn | soketin hataları logda en çok bu sıklıkla |
| `kLookupTimeout` | 5 s | ad sunucusu için süre |
| `kSilent` / `kLookAgain` | 30 s / 20 s | bir üyeden bu kadar süre hiçbir şey duyulmadı / o zaman adı bu sıklıkta aranır |
| `kLookAtAll` | 10 dk | duyulan bir üyenin adının ne sıklıkta arandığı |
| `kTryTime` / `kMaxTries` / `kMaxNamed` | 1 s / 8 / 3 | bir üyenin adreslerinin yan yana cevap vermek için süresi / aynı anda kaç tane / bir addan kaç tane |
| `kWriteAnswered` | 5 dk | sürekli cevap veren bir adresin ne sıklıkta yazıldığı |
| `kEntries`, `kBufferCount`, `kBufferSize` | 256, 64, 4096 | Tsunagi döngüsü boyutlandırması |
| `protocol::kOldest` / `kNewest` | 2 / 2 | okunabilir formatlar |
| ticket prefixes | `t2`, `t3` | panel / üye ticket'ı |
| `kNodeHashSize` | 16 | bir ticket'ta üyeyi adlandıran hex karakter sayısı |
| `kForwardTicket` / `kPanelTicket` | 60 s / 5 min | ticket ömürleri |
| `kConnectTimeout` / `kTimeout` | 3 s / 15 s | bağlanma / bir çağrı, bütün yollarıyla |
| `kMaxInFlight` | 16 | bir üyeye aynı anda çağrı sayısı |
| `kFailuresToOpen` / `kOpenFor` | 3 / 10 s | devre kesici |
| `kJobPeriod` | 10 s | main iş döngüsü |
| `kKeyRounds` | 6 | yaklaşık dakikada bir: anahtar yenileme ve `write_members` |
| `kPendingGiveUp` | 2 minutes | bekleyen oyunun düşürülmeden önceki yaşı |
| `kPurgeAfter` / `kPurgeFor` | 60 days / 10 s | silinen oyun verisinin saklanma süresi, ve bir turun silme süresi |
| `peers::call` default timeout | 15 s | üye çağrısı bekleme süresi |
| `quic::kAlpn` | `ansekai-peer/2` | QUIC protokol adı |
| `quic::kMaxWaiting` | 64 MiB | Tek bir QUIC bağlantısını bekleyen çağrılar |
| header `X-Ansekai-Protocol` / `X-Ansekai-Ticket` / `X-Ansekai-Key` | | format, ticket, oyun API anahtarı |

## Dikkat edilmesi gerekenler

- Tüm gossip `State` döngü thread'ine aittir. Ona asla başka bir thread'den dokunmayın: `loop.post` kullanın (`admit` gibi) veya `health()` okuyun.
- Bir adres, orada biri cevap verene kadar yalnızca bir ipucudur. `member.address`'i bir paketten ya da ad sunucusundan doğrudan yazmayın, `try_address`'i çağırın: bir paket her yerden yeniden gönderilebilir ve bir ad bir saatliğine başka birine götürebilir.
- Gossip döngüsünü asla bloklamayın. Veritabanı `Worker` üzerinden, adlar `sockets::lookup` üzerinden gider ve onun cevabını `find_members` alır; sonuçlar `state.loop.post` ile geri gelir. Worker `&state`'i yakalar; state onu aşmalıdır (Worker `run` içinde önce oluşturulur ve sonra yok edilir).
- `forget` bir adı sonsuza dek engeller (veritabanı kaydı değişene kadar), `drop` engellemez. Doğrusunu kullanın.
- Incarnation "en yeni" kuralıdır: yalnızca üyenin kendisi artırır. Yeniden başlatma onu ms cinsinden mevcut zamana ayarlar, bu yüzden öncesindeki haberler daha eskidir. Başkaları için daha yüksek sayılar uydurmayın.
- Format değişiklikleri iki sürüm alır (bkz. `protocol.hpp`). `format_for` ve `receive` içindeki `format < 2` kontrolleri iki sürüm kuralı için bırakılmıştır; bugün `kOldest` 2 olduğu için hiçbir şey yapmazlar. Format planını yükseltmeden değiştirmeyin.
- Paket MAC'i imzayı ve gövdeyi kapsar; imza format baytını kapsar. Yerleşimi `send` ve `receive` içinde birlikte değiştirin.
- Replay koruması format baytı + MAC (17 bayt) üzerinden anahtarlanır. Hatırlanan küme zaman ve sayıyla sınırlıdır.
- Anahtarlı bir üye, başkaları onu ilettiğinde "alive" olduğunu kendi stamp'iyle kanıtlamalıdır; "down" iddiaları iki farklı suçlayıcı ister.
- Ticket'lar: bir `t2` ticket'ı asla `t3` route'larını açmaz ve tersi de geçerlidir. Her zaman üye hash'ini (`node_hash`), expiry'yi ve imzayı kontrol edin. Yalnızca dosya route'u bir ticket'ı sorgudan okuyabilir.
- Oyun id'lerini ticket'larda veya sorgularda kullanmadan önce her zaman `is_uuid` ile doğrulayın.
- `call_member` hem üye ölü olduğunda hem de bu sunucu kendini korurken bir hata (503) döndürür; üyeden gelen 4xx/5xx yanıtı normal bir yanıttır ve aynen iletilir.
- `remote_keys` `keys_mutex` ile korunur; `misdirected` yanıtını oluştururken kilidi tutar. O kodu kısa tutun.
- `place` gossip'in tanımadığı bir üyeyi asla seçmez. Yepyeni bir üyenin önce duyulması veya tek "şüpheli" olması gerekir.
- `forward` `/api/game/ticket` ve `/api/game/delete` yollarını bilerek atlar; bunları main'in kendisi işler.
- `open_remote` başarıda boş, başarısızlıkta bir yanıt döndürür; `sweep_pending` bu ters anlama dayanır.
- Migration'lar yalnızca eklenir (append-only): burada kullanılan yeni sütunlar (`home_stopped`, `account_deliveries`, `network_removed`) migration 031 ile 033 içindedir; yazılmış bir migration'ı asla düzenlemeyin.

## Nasıl değiştirilir

1. **Yeni bir üyeden üyeye çağrı ekleme (main'in bir node üzerinde çağırdığı bir route).** `homes.cpp` içinde `node_stop` gibi bir handler yazın: ticket'ı `read_member_ticket(request, "yourpurpose")` ile okuyun, `settings->role == "node"` kontrol edin, id'leri `is_uuid` ile doğrulayın, işi yapın, `{.body = "{}"}` döndürün. Onu `homes::add_routes` içinde `/api/network/` altında bir `RouteMode::Blocking` route olarak kaydedin. Main üzerinde `call_member(home, "POST", path, body, type, member_ticket("yourpurpose", user, game, home, kForwardTicket))` ile çağırın.
2. **Node'lara gönderilen hesaba bir alan ekleme.** Onu `user_json`'a ekleyin ve `store_user` içinde ya da `store_mail` gibi kendi fonksiyonunda okuyun (ve node'ların `users` tablosu yeni numaralı bir migration ister). Değiştiği her yerde `users.account_revision` değerini artırın ki `homes::run` yeniden teslim etsin. Eski sürümdeki bir node güncellendikten sonra bunu duymalıysa, `node_create` ve `node_user` aldıklarını söylesin, `took_everything` de bunu sorsun.
3. **Hata tespitini ayarlama.** `gossip.cpp` başındaki `kProbePeriod`, `kAckTimeout`, `kSuspectTimeout`, `kIndirectProbes` değerlerini değiştirin. `kAckTimeout` değerini `kProbePeriod`'un çok altında tutun ve tüm üyelerin zamanlama konusunda kabaca anlaşması gerektiğini unutmayın.
4. **Bir üyenin kendisi hakkında söylediklerine alan ekleme.** Onu `Health` (başlık), `Member`, `Update`, `update_json` (`v` içinde), `parse_update`, `self_update`, `apply` içindeki kopya ve `publish` içine ekleyin. Eski üyeler bilinmeyen anahtarları yok sayar; varsayılanları 0 tutun. Format uyumsuz hâle gelirse `protocol.hpp` içindeki iki sürüm kuralını izleyin.
5. **Oyunların yerleştirilme biçimini değiştirme.** `homes::place` içindeki SQL'i ve döngüyü düzenleyin (örneğin yüke göre ağırlıklandırma). Bu sunucunun ve gossip'in alive duyduğu üyelerin önce geldiği kuralı koruyun.
