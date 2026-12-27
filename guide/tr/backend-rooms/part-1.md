# backend-rooms — bölüm 1: oda başlık dosyaları, eşleştirme ve üyeden üyeye ağ çağrıları

## Bu bölüm nedir

Önce bazı kelimeler. **Ansekai** bir oyun backend'idir: oyun istemcilerinin (Unity, Godot, web) konuştuğu bir sunucu. **Oda** (room), bir oyunun çalışan tek bir maçıdır, örneğin 8 kişilik bir tur. Oda bir **şablondan** (template) yapılır; şablon kayıtlı bir tarifdir: kodu, tick hızı, kaç oyuncuya ihtiyaç duyduğu. **Tick**, odanın döngüsünün bir adımıdır; bir oda saniyede 1 ile 128 kez "tick atar". **Plugin**, oyun sahibinin yüklediği Luau script kodudur; odalar plugin kodunu çalıştırır. **World** (dünya), sunucunun oyuncu hareketlerini denetlemek için kullandığı bir seviye dosyasıdır (colliderlar, kapılar, toplar). **Sync** (eşitleme), bir odadaki nesnelerin her istemciye aynı görünmesini sağlayan özelliktir.

Ansekai birçok sunucuda çalışır. **Main**, tüm ağı bilen sunucudur. **Node**, diğer her sunucudur. Birlikte ağın **üyeleridir** (members). Her oyunun bir **home**'u (ana sunucusu) vardır: oyunun veritabanı verisinin sahibi olan tek sunucu. Bir oyunun odası home'da ya da başka bir üyede çalışabilir (oyunculara yakın olmak için, seçilen bir **bölgede** (region)). **Tsunagi**, HTTP sunucusunun altındaki io_uring ağ motorudur; **Kura** ise nesne deposudur (dosyalar); bu bölüm Kura'ya yalnızca `storage` üzerinden dokunur.

Bu bölümde sekiz dosya var. Altısı rooms modülünün API'sini anlatan başlık dosyalarıdır (header): `rooms.hpp` (merkezi API: oda açma, kapatma, odaya katılma), `matching.hpp` (bekleme sırası), `network.hpp` (üyeler arası imzalı çağrılar), `remote_data.hpp` (bir oda sunucusundaki oyun verisi kopyaları), `watch.hpp` (home'un kopya sahiplerine neyin değiştiğini söylemesi) ve `sync.hpp` (bir odanın eşitlenen nesneleri ve hile önleme). İkisi gerçek koddur: `src/rooms/matching.cpp` (eşleştirme kuyruğu) ve `src/rooms/network.cpp` (üyelerin odalar hakkında birbirine söylediği her şey). `rooms.hpp`, `sync.hpp`, `remote_data.hpp` ve `watch.hpp` dosyalarının gerçeklemeleri (implementation) aynı modülün başka `.cpp` dosyalarındadır (`rooms.cpp`, `routes.cpp`, `sync.cpp`, `remote_data.cpp`, `watch.cpp`); bunlar bu modülün rehberinin diğer bölümlerine aittir. Burada yalnızca sözleşme (contract) olarak anlatılırlar.

## Baştan sona nasıl çalışır

Eşleştirme ve uzak oda, sırayla:

```
player client
   | POST rooms.join / queue            (routes.cpp, other part)
   v
matching::enter  -- puts the player in a line in memory (game, template, region)
   ...
rooms thread: network::run  (every 250 ms)
   |-- matching::run  -- a line is ready? its group goes to a thread that opens rooms
   |        |
   |        v
   |     rooms::open (rooms.cpp)
   |        |-- the room's region is another server?
   |        |      network::pick   -> choose a healthy member of the region
   |        |      network::call "/api/network/rooms/start"  --signed-->  member: room_start -> rooms::start_remote
   |        v
   |     players get a ticket (rooms::join) and connect to the room's socket
   |-- every 20th round (5 s): rooms whose server went quiet 30 s are marked closed
   |
beat thread (started by network::run)
   |-- every second, each home on a thread of its own:
   |        collect_beats -> network::call "/api/network/rooms/beat" -> home: home_beat
   |        the home answers {"close":[...]} -> close_here on the room server, for rooms of that home
```

Bir uzak oda çalışırken, sunucusu veri için home'u da arar: `/api/network/rooms/batch` (home_batch) yazmaları, çağrıları, okumaları ve veri kiralarını (lease) taşır; home da geri `/api/network/rooms/changed`, `/api/network/data/take` ve `/api/network/data/apply` adreslerini çağırır. Bir world dosyası 8 MB'lık parçalar halinde `/api/network/worlds/piece` ile alınır.

Bir çağrı nasıl güvenceye alınır: her çağrıda `X-Ansekai-Member` (kim), `X-Ansekai-Member-Time` (ne zaman), `X-Ansekai-Receiver` (kimin için), `X-Ansekai-Nonce` (bir kez kullanılan sayı) başlıkları ve hepsinin, yolun ve gövdenin üzerinden bir imza bulunur. Alıcı zamanı (60 sn pencere), çağrının kendisi için olduğunu, imzayı ve sayının yeni olduğunu denetler (`caller`). Herhangi bir şey yanlışsa 404 `not_found` döner, böylece yabancı biri hiçbir şey öğrenmez.

## Dosyalar

### `backend/include/ansekai/rooms/matching.hpp` — bekleme sırasının API'si

`ansekai::rooms::matching` içindeki eşleştirme fonksiyonlarını bildirir. Sıra, oyunun home'unun belleğindedir; yeniden başlatmadan sonra SDK tekrar sorar.

#### `matching::enter(database, game_id, player_id, template_name, region)`
Bir oyuncuyu sıraya koyar. Oyuncunun beklediği bölgeyi ya da bir hata kodu metnini döndürür. `matching.cpp` içinde gerçeklenir. `routes.cpp` içinden çağrılır (oyun istemcileri için kuyruk route'u).

#### `matching::leave(game_id, player_id)`
Oyuncuyu sıradan çıkarır. Oyuncu bekliyorsa true döner. `routes.cpp` içinden çağrılır (ayrılma route'u).

#### `matching::waiting(game_id, player_id)`
Oyuncu şu an bir sırada mı. `routes.cpp` içinden, bir cevaba `waiting` bayrağı koymak için çağrılır.

#### `matching::run(database)`
Sıraların hazır olduğu odaları, onları açan thread'lere verir. `network::run` tarafından saniyede dört kez çağrılır, hiçbir odayı beklemez.

### `backend/include/ansekai/rooms/network.hpp` — üyeden üyeye çağrıların API'si

`ansekai::rooms::network` modülünü bildirir: çağrıları imzalamak ve göndermek, kimin çağırdığını denetlemek, bir oda için sunucu seçmek, bölgeleri listelemek ve route'ları eklemek. Veritabanını, HTTP isteğini ve router'ı, ayrıca nlohmann json'ı include eder.

#### `struct Failure`
Hayır diyen bir üyenin cevabı. Alanlar: `status` (HTTP durumu; 0 hiç cevap olmaması demektir, örneğin zaman aşımı ya da ağın kapalı olması), `body` (üyenin gönderdiği JSON ya da null) ve `may_have_run` (üye çağrıyı aldı, eksik olan yalnızca cevap; yani onu yapmış olabilir). `call` fonksiyonunun hata tipidir.

#### `network::call(member, path, body, timeout = 10 s)`
Bir çağrıyı imzalar ve gönderir. 2xx durumunda JSON gövdesini döndürür, aksi halde `Failure`. Zaman aşımı tüm çağrı içindir: ağ taşıması (transport) ve ardından gelen HTTP bunu paylaşır. Bir çağrı en çok bir kez çalışır: HTTP onu ancak üye hiç almadıysa ya da ikinci seferinde bir şey yapmıyorsa (`repeatable`) alır; ikinci yoldan giden bir yolculuk sonraki numarayı taşır (`second_way`), kendi numarasıyla home onu geç kalmış sanardı. `Failure::may_have_run`, üyenin çağrıyı aldığını ve yalnızca cevabın eksik olduğunu söyler: bunu alan, sayan bir yazmayı yeniden yapmaz ve üye hakkında başkalarına kötü bir şey söylemez. Çağıranlar: `rooms.cpp` (uzak odaların start, join, add, close işlemleri), `remote_data.cpp`, `watch.cpp`, `data/leases.cpp`, `site/alerts.cpp` ve `network.cpp` içinde (`is_home_of`, `send_beat`, `fetch_world`).

#### `network::parts(list)` ve `kMaxCallList`
HTTP üzerinden bir çağrı 640 KB taşır; bu, bir çağrının gidebileceği yolların en azıdır ve diğerleri başarısız olunca kalan yoldur. Bu yüzden bir yazma ya da değişiklik listesi tek çağrının en çok `kMaxCallList` (400 KB) kadarını alır. `parts` daha uzun bir listeyi sırasını koruyarak sığan parçalara böler; tek başına daha büyük olan bir öğe kendi parçasıdır. `remote_data::take` ve `watch::run` kullanır; `remote_data::trip` kendi sayar.

#### `network::caller(request)`
Bir isteği imzalayan üyenin adını döndürür; imza yanlışsa ya da çok eskiyse, çağrı başka bir üye içinse ya da daha önce geldiyse hiçbir şey döndürmez. Gossip'te format 3 konuşan bir üye alıcıyı yazmak zorundadır, önceki sürüme dönen biri yeniden o sürüm gibi imzalar; gossip onun hakkında bir şey bilmediği sürece daha önce yaptığı sayılır (`addresses`). Bu dosyadaki her handler onunla başlar. `site/alerts.cpp` tarafından da kullanılır.

#### `network::pick(database, region, game)`
Bir oyunun odası için bir bölgede, bu sunucu olmayan sağlıklı bir üye seçer. Bir ping'i kaçıran ya da bu oyun için sessiz olan (`is_quiet`) yalnızca başka kimse yoksa alınır. Hiç yoksa boştur. Oda açılırken `rooms.cpp` tarafından kullanılır.

#### `network::set_quiet(member, quiet, game = "")`, `network::is_quiet(member, game = "")`
Bir odanın başlatılmasına cevap vermeyen üye `kQuietFor` (10 sn) boyunca sessiz sayılır: oraya başka başlatma gitmez. Herhangi bir cevap bunu bitirir. Bir oyunla birlikte yalnızca o oyunun odaları için sessizdir: büyük bir world ile çok uzun süren bir başlatma sunucu hakkında bir şey söylemez.

#### `network::regions(database)`
Ağın bölgelerinin JSON listesi: ad, sunucu sayısı, sağlıklı sunucu sayısı, kaçının yeni odalara açık olduğu ve istemcilerin ping atabileceği bir "probe" adresi. `rooms.cpp`, `routes.cpp`, `site/site.cpp`, `site/status.cpp` tarafından kullanılır.

#### `network::address(member)`
İstemcilerin bir üyeye eriştiği yer (genel URL'si).

#### `network::run(stop)`
Rooms thread'inin döngüsü: eşleştirme, beat'ler, kaybolan odalar. `main.cpp` içinden bir `std::jthread` içinde başlatılır (`rooms_thread`).

#### `network::fetch_world(home, game_id, hash)`
Bir world dosyasını home'dan parça parça indirir. Bir oda sunucusunun seviyeye ihtiyacı olduğunda `rooms.cpp` tarafından kullanılır.

#### `network::send_beats_now()`
Beat'leri hemen, her home için ayrı bir thread'de gönderir ve onları bekler. `main.cpp` bunu kapanışta `stop_all`'dan sonra çağırır, böylece home'lar odaların bittiğini duyar; aynı anda yeniden başlayan bir home için son yazmalardan sonra bir kez daha çağırır.

#### `network::add_routes(router)`
On bir üyeden üyeye route'u kaydeder. `routes.cpp` tarafından çağrılır (`rooms::add_routes` içinde).

### `backend/include/ansekai/rooms/remote_data.hpp` — uzak bir odanın veri kopyalarının API'si

Oyunundan başka bir sunucudaki bir oda, oyunun verisine hızlı ulaşamaz (home'a gidip gelmek bir tick'ten uzun sürer). Bu yüzden odanın sunucusu kopyalar tutar. Yazmalar hemen cevaplanır ve biraz sonra sırayla home'a gider. Okumalar, bu sunucunun taze tuttuğu bir kopyadan cevaplanır. Yalnızca home'un cevabına gerçekten ihtiyaç duyan bir çağrı bekler. Burada bir odada olan oyuncunun verisi, oda onu kullandığı sürece burada bütün olarak tutulur (bir "lease", yani kira): artırmalar (increment) ve sürümler de hemen cevaplanır.

#### `struct Answer`
Bir çağrının sonucu: `value` (`{"n": count, "values": {"1": ...}}` ya da `{"error": text}`, köprü (bridge) script'inin ürettiği biçim), `waited_micros` (home'u beklerken geçen süre, bir kopya cevapladıysa 0), `later` (cevap sonradan geldiğinde değerin yerine ayarlanan bir `shared_future`).

#### `remote_data::call(home, game_id, room_id, module, name, arguments, later = false)`
Bir odanın `ansekai.<module>.<name>` çağrısını, oyunu için home üzerinde çalıştırır. `later` ile, gidiş gerektiren bir çağrı hemen bir future döndürür ve oda kodu devam eder; yalnızca çağrıyı yapan kodda bekler.

#### `remote_data::take(home, game_id, player, token, release, with_answer)`
Home bir oyuncunun verisini geri alır (ya da yalnızca burada yapılan değişiklikleri). Değişiklikler bu fonksiyon dönmeden önce home'a gider ya da onları kendisi yazan bir home için cevabın `changes` alanında döner. `take_data` route handler'ından çağrılır. JSON döndürür; `error` alanı başarısızlık demektir.

#### `remote_data::apply(home, game_id, player, token, name, arguments)`
Home'un burada tutulan veriye istediği bir yazma. Burada bir oda çağrısı gibi yapılır; sonrasında anahtarın değerini ve sürümünü döndürür (başarıda `answer` alanı olan bir JSON). `apply_data` içinden çağrılır.

#### `remote_data::changed(home, game_id, changes)`
Home, bu sunucunun kopyalarını tuttuğu yolların değişikliklerini gönderdi, her biri bir revizyonla. `changed` handler'ından çağrılır.

#### `remote_data::report()`
Log için metin: kaç kopya, bekleyen yazma ve gidiş olduğu. Hiçbir şey olmadıysa boştur.

#### `remote_data::flush_all()`
Kapanışta: bekleyen her şeyi gönderir ve oyuncu verisini geri verir, böylece home onu lease'ler bitmeden yazar; en çok 30 saniye sürer. `main.cpp` çağırır.

#### `remote_data::run(stop)`
Mevcut thread üzerinde bir döngü: stop gelene kadar bekleyen yazmaları gönderir ve kopyaları taze tutar. `main.cpp` içinden kendi `std::jthread`'inde başlatılır.

### `backend/include/ansekai/rooms/watch.hpp` — home'dan gelen "ne değişti" mesajlarının API'si

Home, kopya tutan sunuculara neyin değiştiğini söyler, böylece onlar sürekli sormaz (poll). Üç tür şey vardır: Realtime Database yolları, odada olmayan oyuncuların Player Data'sı ve Cache anahtarları.

#### `watch::want(member, game_id, topic)`
Bir üye bir konunun kopyasını tuttuğunu söyler: `"realtime <path>"` (yol ve altındaki her şey), `"data <player>"` ya da `"cache <key> <player>"`. Bunu her okumada tekrar söylemelidir; okumayı bıraktığı konu unutulur. Her okuma için `home_batch` içinden çağrılır.

#### `watch::stamp()`
Bu sunucuda yalnızca büyüyen bir sayı. Player Data ya da Cache kopyası, tuttuğu şeyin damgasını (stamp) saklar, böylece eski bir değişiklik daha yeni verinin üzerine yazamaz. `home_batch` bunu cevaba `stamp` olarak koyar.

#### `watch::changed(game_id, change)`
Bir Realtime yolu değişti (transaction'ı bittikten sonra çağırın). `realtime/routes.cpp` içinden çağrılır.

#### `watch::data_changed(game_id, player, key, value)`
Bir Player Data anahtarı değişti; boş bir `optional` silindi demektir. Çağıran thread'in transaction'ının bitmesini bekler. `data/data.cpp` içinden çağrılır.

#### `watch::cache_changed(game_id, player, key, value)`
Bir Cache anahtarı değişti; bir oyuncu anahtarı oyuncusunu adlandırır. `cache/cache.cpp` içinden çağrılır.

#### `watch::run(stop)`
Değişiklikleri, onları isteyen üyelere gönderir; stop gelene kadar mevcut thread üzerinde çalışır. `main.cpp` içinden kendi `std::jthread`'inde başlatılır.

### `backend/include/ansekai/rooms/rooms.hpp` — odaların merkezi API'si

En büyük başlık dosyası. config, veritabanı, router, link oturumlarını (TCP/UDP "link" bağlantıları) ve oyuncuları include eder. `realtime::Channel`'ı (WebSocket benzeri bir kanal) ileri bildirir (forward-declare).

#### `kTickRates`
`{1, 2, 4, 8, 16, 32, 64, 128}` dizisi: izin verilen tick hızları. Bir odanın ne kadar yükseğe çıkabileceğine oyunun planı karar verir.

#### `kMaxPlayers`
1000: bir odadaki en fazla oyuncu.

#### `kMaxLifetimeSeconds` ve `kDefaultLifetimeSeconds`
86400 (24 saat) ve 3600 (1 saat): bir odanın en uzun ve varsayılan ömrü.

#### `kSocketPrefix`
`"room:"`. Oyun adı bununla başlayan bir WebSocket bir odaya aittir, bir oyunun modüllerine değil (böylece socket kodu mesajları nereye göndereceğini bilir).

#### `struct Connection`
Oyuncuların bir odaya nasıl eriştiği; şablon bunu bir modülün ayarları gibi belirtir. Varsayılanlar: `mode = "websocket"` (ayrıca `tcp`, `udp`; tarayıcılar her zaman WebSocket alır), `delivery = "reliable"`, `encryption = "chacha20_poly1305"`, `key_exchange = "tls"`.

#### `struct Options`
Bir odanın nasıl açıldığı (koddan, panelden ya da eşleştirmeden): `lifetime_seconds` (boşsa şablonunkini kullanır), `data` (oda kodunun `ansekai.room.data` olarak okuduğu JSON metni, varsayılan `"null"`), `players` (boş değilse yalnızca bunlar katılabilir), `region` (boşsa oyunun seçtiği ilk bölge), `give_up` (odayı açan kod çalıştırmasının biteceği an; bölgenin sunucusu bundan uzun beklenmez).

#### `regions_of(database, game_id)`
Oyunun oda açtığı bölgeler: planının izin verdiği ölçüde seçtikleri ya da oyunun kendi bölgesi. `matching::enter` tarafından kullanılır.

#### `extra_regions(database, game_id)`
Bir Solo plan oyunu her bölgede oda açar mı (sahibi ekstraları bakiyeden öder).

#### `open(database, game_id, template_name, options)`
Bir şablonun canlı sürümünden oda açar. Oda id'sini ya da bir hata kodunu döndürür (örneğin `region_unavailable`, `region_updating`, `too_many_rooms`, `template_not_found`). `matching::run` ve panel/kod route'ları tarafından çağrılır.

#### `add_player(database, game_id, room_id, player_id)`
Bir oyuncuyu açık bir odaya alır ve oyuncuya haber verir. Böyle açık bir oda yoksa false.

#### `close(game_id, room_id, reason, result = "null")`
Bir odayı bitirir; `result` kaydında saklanan JSON metnidir. Oda açık değildiyse false.

#### `struct Summary` ve `open_rooms(game_id)`
`Summary` alanları: `id`, `template_name`, `players`, `region`, `node`. `open_rooms` bir oyunun açık odalarını listeler.

#### `struct Count`, `counts_here()`
`Count` içinde `rooms` ve `players` vardır. `counts_here`, grafikler için bu sunucuda şu an çalışan odaların oyundan Count'a bir map'ini döndürür.

#### `struct Bytes`, `take_bytes()`
`Bytes` içinde toplam `sent` ve `received` ile `Both{sent, received}` değerlerinden oluşan bir `games` map'i vardır. `take_bytes` son çağrıdan beri olan baytları döndürür (yani sayaçları sıfırlar).

#### `stop_game(game_id)`
Bir oyunun tüm odalarını bitirir (oyun silindi ya da hesap donduruldu).

#### `forget_lost(database)`
Odalar yalnızca bellekte yaşar. Başlangıçta, ilk port açılmadan önce, sunucu durduğunda açık olan odaların kayıtları kayıp olarak işaretlenir.

#### `running()`
Bu sunucuda çalışan oda sayısı, diğer sunucuların oyunlarının odaları dahil.

#### `stop_all(at_most)`
Kapanışta: artık hiçbir oda başlamaz, her oda kodunun `stop`'unu çalıştırır ve home'una söyler, en çok verilen süre kadar. `main.cpp` çağırır.

#### `struct Entry`, `join(game_id, room_id, player_id)`
`Entry`: `ticket`, `url` (bu sunucu değilse oda sunucusunun adresi), `webtransport` (port ve belki sertifika hash'i, ya da null). `join`, oyuncunun açık bir odaya katılıp katılamayacağını denetler ve socket'i için bir ticket verir; hata bir koddur (`room_not_found`, `room_full`, `kicked` gibi diğerleri `room_join` içinde 403'e eşlenir). Başka bir sunucudaki bir oda, ticket'ını orada verir.

#### `describe(game_id, room_id)`
Bir istemci için açık bir odanın JSON'u, açık değilse boş.

#### `start_remote(spec, home)`
Uzak bir odanın öbür tarafı: bu sunucu, home'un gönderdiğine göre başka bir sunucunun oyunu için bir oda başlatır. Hata, home için bir koddur. `room_start` tarafından çağrılır.

#### `close_here(room_id, reason)`
Bu sunucunun bir odasını, home istediği için id ile kapatır. `room_close` ve `send_beat` çağırır.

#### `homed_by(room_id, home)`
Bu sunucunun bir odası o home'un bir oyunu için çalışıyorsa true. Yalnızca home oyuncu alabilir ya da odayı kapatabilir. `from_home` ve `send_beat` tarafından kullanılır.

#### `collect_beats(busy = {})`
Home adından JSON'a bir harita: buradaki her odanın son seferden beri home'una söyledikleri (oyuncular, kullanım, loglar, biten odalar). `busy` içindeki home'lar dışarıda kalır, hâlâ son beat'leriyle uğraşıyorlardır; odalarının yaptıkları sonraki beat ile gelir. `beat` ve `send_beats_now` kullanır.

#### `return_beat(home, beat)`
Home'un almadığı bir beat'i geri koyar, böylece kullanım ve bitişler kaybolmaz.

#### `meter_memory()`, `flush_logs(database)`
Açık odaların belleğini sayar, loglarını yazar ve onların bıraktığı TCP/UDP oturumlarını atar. Ticker bunları çağırır.

#### `socket_accept`, `socket_message`
Bir odanın WebSocket'i: upgrade, `join`'den gelen bir ticket gösterir. İkili (binary) mesaj, rooms'un ikili biçiminde bir pakettir; cevap da ikilidir, yoksa boştur.

#### `socket_accept_quick`, `socket_quick`
Ağ thread'inde hızlı yol: ticket bellekte denetlenir; girdiler, ack'ler ve pong'lar thread pool'a uğramadan odaya gider. Boş sonuç "pool gerekir" demektir (hello ya da bir çağrı); boş string cevap, geri hiçbir şey gitmeyeceği anlamına gelir.

#### `game_of_socket`
Bir soketin hangi oyuna sayıldığı: bir odanın soketi için odanın oyunu, modüllerinki için kendi oyunu.

#### `socket_refusal`, `socket_closed`
`socket_refusal`, sunucunun bir mesaj için yeri olmadığında bir "busy" (meşgul) cevabı üretir (çağrı için id'li bir cevap, ihtiyacı olmayanlar için hiçbir şey; metin ya da ikili). `socket_closed` odaya bir socket'in kapandığını söyler.

#### `session_message`
`socket_message` ile aynıdır ama WebTransport üzerinden: CONNECT ticket'ı `socket_accept`'e gösterir, sonra paketler ikilidir ve durum datagram'larla gider.

#### `open_link`, `link_message`, `link_turn`, `link_quick`, `link_refusal`, `watch_sessions`
TCP ya da UDP üzerinden aynısı: bir ticket TLS üzerinden bir anahtar alır, sonra link sunucusu mesajları getirir. `link_turn` birinin sırada nasıl duracağını söyler, `link_quick` bir hareketi, ack'i ya da pong'u havuzsuz alır, `link_refusal` meşgul cevabıdır. `watch_sessions` oturum tablosunu izler.

#### `client_call(access, method, params, token)`
Giriş yapmış bir oyuncu için `rooms.join` ya da `rooms.current` fonksiyonunu HTTP veya oyun socket'i üzerinden çalıştırır.

#### `add_routes(router, config, sessions)`
Oyun istemcileri için `/api/rooms`'u, panel için `/api/game/rooms`'u ve (onun aracılığıyla) ağ route'larını ekler.

### `backend/include/ansekai/rooms/sync.hpp` — her istemcinin aynı gördüğü nesneler, hile önlemeyle

Bir odanın bir `Sync`'i vardır. Ona yalnızca odayı tutan iş (job), odanın kilidi altında dokunur (yani kendi başına thread-safe değildir). Sunucu, bir oyuncunun her hareketini odanın world'üne karşı denetler. Bkz. `docs/worlds.md` (burada okunmadı).

Sabitler (hepsi `inline constexpr`):
- `kMaxObjectsOfPlayer` = 8: bir oyuncunun sahip olabileceği nesneler.
- `kMaxObjects` = 256: bir odadaki nesneler; world'ün fizik sisteminde bunlar kadar yer var.
- `kMovesInStep` = 8: bir adımda kabul edilen tek nesnenin hareketleri; fazlası sonraki adımı bekler.
- `kMaxPrefabs` = 64: bir şablonun kural koyduğu prefab'lar.
- `kSpawnsAtOnce` = 16 ve `kSpawnsInSecond` = 2: bir oyuncunun aynı anda ve sonra bir saniyede ürettiği nesneler.
- `kRelocateAfter` = 5.0: bir oyuncunun diğer nesnelerinden ve son yerinden uzakta yeniden nesne üretmesinden önceki saniye; ilk 8 tanesi serbesttir.
- `kNearOwn` = 5.0: oyuncunun başka bir nesnesinden, attığı bir sandık gibi, yakın sayılan metre. Oradaki yol diğerleri gibidir: zaman alır ve içinde duvar olamaz.
- `kMaxSources` = 4: yeni bir nesnenin gelmiş olabileceği yerler, tek bir açık yol yeter.
- `kTimeAhead` = 0.25: bir istemcinin önde olabileceği hareket saniyesi, bir kez.
- `kTimeSaved` = 2.0: bir nesneden bir süre hiçbir şey gelmeyince sayılan en çok zaman.
- `kMaxSnapshotSize` = 1000: bir snapshot paketinin baytları; bir WebTransport datagram'ına sığar.
- `kTouchMargin` = 0.1: bir oyuncunun gövdesi bir world nesnesine bu kadar yakınsa ona dokunmuş sayılır.
- `kHoldSeconds` = 1.0: bir oyuncu, son dokunuşundan sonra bir world nesnesini bu kadar süre tutar.
- `kTakeAfter` = 0.25: tutan oyuncu ona bu kadar süre dokunmadıysa başka bir oyuncu onu alabilir.
- `kTakeBelow` = 2.0: ve yalnızca bundan yavaş gidiyorsa (m/s).
- `kHeldSpeed` = 30: tutulan bir nesnenin gidebileceği en yüksek hız (kaleye atılan bir top hızlıdır, ama zıplama değil).
- `kSettled` = 0.2: oyuncunun gidiş-dönüş süresi (round trip) artı bu kadar süre durmuş bir kapı, o oyuncu için duvardır.
- `kWallRtt` = 0.3: kapanan bir kapının, oyuncunun sahip olduğu en düşük gidiş-dönüş süresine göre beklediği en uzun gidiş-dönüş süresi.
- `kAirMost` = 2.0: bir oyuncunun altında hiçbir şey yokken bir nesneyi havada tutabileceği en uzun süre (bir gövdeye yapışmış top düşer).
- `kHoldRest` = 1.0: sonra o oyuncu onu bu kadar süre tekrar alamaz.
- `kGravity` = 9.81: hiçbir şeye değmeyen tutulan bir nesne, son dokunuştan sonra en az bu kadar hızla düşer.
- `kFloatSlack` = 0.3: tutulan bir nesnenin düşüşünün üstünde olabileceği metre.
- `kKickUp` = 10: bir dokunuşun yukarı verebileceği en fazla m/s; fazlası vuruş (kick) sayılmaz.
- `kPullNear` = 0.5: tutanın gövdesi bu kadar yakınsa, ona doğru gelen tutulan bir nesneyi çeker.
- `kPullMost` = 1.0: tutulan bir nesnenin tutanın gövdesine doğru gelebileceği metre (gövde yalnızca iter; fazlası ayaklara yapışmış bir toptur).
- `kPullFade` = 0.5: çekmenin saniyede sönme miktarı (metre).

#### `struct Move`
İkili paket 0x85'ten gelen, bir oyuncunun nesnesinin hareketi: `object` id, `epoch` (istemcinin aldığı düzeltmeler; daha eski bir epoch reddedilen bir yerden gelmiştir), `seq`, `time` (istemci yaptığında oda saati), `position` (3 float), `rotation` (kuaterniyon, varsayılan birim), `velocity`, `came` (sunucuya ulaştığı zaman).

#### `struct Report`
Kuralları bozan bir hareket: `player`, `object`, `kind` (`speed`, `teleport`, `wall`, `inside`), `by` (sınırı aşan metre), `suspicion` (şüphe). Odanın kodu, logu ve atma (kick) için.

#### `struct Prefab` ve `read_prefabs(list)`
Odanın bir oyuncunun nesnesini neyle denetlediği: `shape` (bir `worlds::CastShape`; söylenmezse yarıçapı 0.4, düz kısmı 1 m olan bir kapsül), `center`, `max_speed` (10 m/s), `step` (0.3), `skin` (0.08). Prefab'ın adıyla odanın şablonundan gelir, istemci yalnızca prefab'ın adını söyler. `read_prefabs` bir şablonun listesini okur ve bir kayıt olamayacaksa hiçbir şey vermez.

#### `struct SyncOutput`
Bir adımın gönderilmek üzere bıraktığı: `owner_events` (tek bir oyuncuya, düzeltmeler), `spawned` (herkese), `despawned`, `authority` (herkese: bir world nesnesini şu an kimin tuttuğu), `reports`.

#### `struct View`
Bir oyuncunun bir adımda aldığı: görüş alanına giren (`spawned`), çıkan (`despawned`) nesneler ve snapshot `packets`.

#### `class Sync` — public metotlar
- `set_interest(radius)`: bir oyuncu yalnızca kendi nesnelerinden birine bu kadar yakın nesneleri alır; 0 herkese hepsini gönderir. Nesneleri giden bir oyuncu son yerin çevresini görür, hiç nesnesi olmamış biri hiçbir şey görmez.
- `spectate(player, on)`: odanın kodu bir oyuncunun, yalnızca izleyen biri gibi, her nesneyi görmesini sağlar.
- `set_prefabs(prefabs)`: şablonun her prefab hakkında söyledikleri. Bazılarını anan hepsini anmış olur, oyuncular başkasını yapamaz; hiçbirini anmayan bir şablonda yalnızca hız denetlenir. Hangisi olduğunu `names_prefabs()` söyler. `take_unknown()`: son çağrıdan beri üretilen ve şablonun adını vermediği prefab'lar, her biri bir kez.
- `view(viewer, greeted, output, now, full)`: bir oyuncunun bir adımdan sonra aldığı. `greeted` = az önce hello dedi (gördüğü her şeyi alır); `full` = hepsinin snapshot'ı.
- `spawn(player, data, now)`: bir oyuncu, hareket ettireceği bir nesne yapar; nesne numarası hemen döner, diğerleri sonraki adımla duyar. Şekline ve hızına şablon karar verir. Başarısızlıkta bir hata metni döndürür (örneğin `too_many_objects`, `unknown_prefab`, `too_many_spawns`, `too_soon`).
- `despawn(player, object, now)`: oyuncu kendi nesnelerinden birini kaldırır; başarı bool'u.
- `forget(player, now)`: bir oyuncu ayrıldı, nesneleri gider.
- `move(player, move)`: bir hareketi sonraki adım için sıraya koyar.
- `add_world(world)`: hareket eden world nesneleri sunucu nesnesi olur, oda açıldığında bir kez.
- `step(world, now, seconds, pings, lowest)`: sıradaki hareketleri world'e karşı denetler, sonra world'ü ilerletir: oyuncu nesneleri iter, sunucu nesneleri düşer ve yuvarlanır. Her oyuncunun en düşük gidiş-dönüş süresi, hareket etmiş bir kapının onun için ne zaman duvar olacağına karar verir; böylece bilerek yükseltilmiş bir ping zaman kazandırmaz. `SyncOutput` döndürür.
- `reclaim(index, world)`: oda kodu bir world nesnesini hareket ettirdi: tutan oyuncu hemen bırakır; kod kazanır.
- `sees(viewer, object)`: oyuncu bu nesneyi duyar mı (interest ile ona yakın ya da onu bu adıma kadar tutan).
- `everything(viewer)`: bir oyuncunun gördüğü nesneler, `sync.list` için.
- `listing(owner)`: odanın en son kabul ettiği yerleriyle her nesne ya da yalnızca bir sahibin nesneleri, id'ye göre; oda kodunun okuduğu şey.
- `sent()`: tüm snapshot'lar gitti; hiçbir şey değişmiş, kimse son tutan sayılmaz.
- `suspicion(player, now)`: oyuncunun hareketlerinin son zamanlarda kuralları ne kadar bozduğuna dair 0 ile 1 arası değer.
- `holder(key)`: bir world nesnesini kim tutuyor; sunucu hareket ettirirken ya da böyle bir anahtar yokken boştur.
- `idle(now)`: denetlenecek ya da gönderilecek bir şey yok (nesne yok ve sonuncusu her istemcinin bildiği kadar uzun süre önce gitti; tam boş bir snapshot, bir despawn'ı kaçıran istemciye bunu söyler).

#### `class Sync` — private kısımlar
- `struct Object`: eşitlenen bir nesne. Ana alanlar: `id`, `owner` (boş = sunucu), `key` (bir world nesnesinin editör id'si), `index` (odanın fizik sistemindeki), `server`, `kinematic` (yalnızca kod hareket ettirir, kapı gibi), tutma durumu alanları (`touched_at`, `air_since`, `last_holder`, `rest_player`, `rest_until`, `lift_from`, `lift_speed`, `lift_at`, `pull`, `pull_from`), `moved_at`, `step_from` ve `went` (gerçekte ne kadar hızlı gittiği), `prefab`, `data`, `rules` (`Prefab`'ı), `ruled` (şablon onu anıyor), `made_at`, `from`, kabul edilen durum (`position`, `rotation`, `velocity`, `seq`, `epoch`), hareketlerinin saati (`time`, `came`) ve kalan hareket saniyeleri (`claimed`, `passed`), `correction` ve `corrected_at` (son düzeltme; eski epoch'lu hareketler gelmeye devam ettikçe yeniden gönderilir, çünkü kaybolmuş olabilir), `changed` bayrağı ve hareketlerin `waiting` deque'su.
- `struct Source`: yeni bir nesnenin gelmiş olabileceği bir yer (`place`) ve o zaman zamanının ne olacağı (`passed`); sonraki adıma kadar `Object::from` içindedirler.
- `struct Maker`: oyuncu başına, daha kaç nesne üretebileceği (`spawns`, `relocations`, `at`) ve sonuncusunun nereden gittiği (`last`, `gone_at` ve kalan zamanı `passed`).
- `struct Suspicion`: oyuncu başına `score` ve `at`.
- Yardımcılar: `spawned_json`, `visible`, `snapshot` (bir oyuncu için değişenlerin paketleri; kendi nesneleri içinde değildir), `check` (bir hareketin kural denetimi: bir `Report` ya da hiçbir şey döndürür), `check_speed` (zaman ve hız kısmı), `check_way` (duvar kısmı), `refuse` (bir düzeltme), `arrive` (yeni bir nesnenin yolu), `time_left`, `remember_place`, `walls` (verilen bir gidiş-dönüş süresi için duvar sayılan kapıların indeksleri), `give` / `take_back` (bir world nesnesini bir oyuncuya ya da sunucuya geri verir), `authority_json`, `blame` (bir oyuncunun şüphesine ağırlık ekler).
- Üyeler: `objects_`, `prefabs_`, `unknown_` ve `unknown_new_`, `makers_`, `spectators_`, `suspicion_`, `spawned_`, `despawned_`, `released_` (tutanı ayrılan world nesneleri; sonraki adım onları geri verir), `reclaimed_`, `interest_`, `seen_`, `next_` (sonraki id, 1'den başlar), `emptied_at_`.

(Fonksiyon gövdeleri bu modülün başka bir bölümü olan `sync.cpp` içindedir. Burada yalnızca sözleşme anlatılır.)

### `backend/src/rooms/matching.cpp` — bekleme sırasının gerçeklenmesi

Tüm durum anonim namespace içindedir: bir `std::mutex mutex`, bir `lines` map'i (anahtar = oyun id'si, şablon adı, bölge; değer = bir `Line`) ve `waiting_players` (oyun + oyuncudan bir `Place`'e). Hepsi tek mutex ile korunur; mutex hiçbir sorgu ve hiçbir açılış boyunca tutulmaz. Odalar kendi pool'larında açılır.

#### `kGiveUp`
2 dakika. Bu kadar süre oda bulamadan bekleyen bir oyuncu sıradan ayrılır; SDK tekrar sorar.

#### Diğer sabitler
`kMaxInLine` bir sırada 5000, `kMaxOfGame` bir oyunun bütün sıralarında 10000 oyuncu, üstünde `line_full`. `kOpensOfLine` bir sıranın aynı anda açılan 4 odası. `kRest`, oyununun yeri olmayan bir sıranın yeniden denemesinden önceki 2 saniye. `kOpeners` oda açan 16 thread, `kOpenersOfGame` bunlardan bir oyunun aldığı 2 tanesi, her bölgesi için bir tane.

#### `struct Waiting`
`player` ve `since` (katıldığı andaki steady-clock zamanı).

#### `LineKey`
`tuple<string,string,string>` için takma ad: oyun, şablon, bölge.

#### `struct Line` ve `struct Group`
Bir `Line`'da bekleyen oyuncular (`waiting`, ilk gelen önde), kaç grubunun şu an oda açtığı (`opening`) ve ne zamana kadar dinlendiği (`rests_until`) vardır. Bir `Group`, sırasının anahtarı ve odası açılan oyunculardır; `waiting`'den çıkmışlardır ama hâlâ `waiting_players` içindedirler, yani oda hazır olana kadar bekliyor sayılırlar.

#### `struct Place`
Bir oyuncunun beklediği sıra (`key`) ve ne zamandan beri beklediği (`since`). Kendisi için bir oda açılırken ayrılıp geri gelen bir oyuncu sırada başka biridir, onları `since` ayırır.

#### `remove_player(game_id, player_id)` (private)
Bir oyuncuyu sırasından ve `waiting_players`'tan kaldırır; sıra boşalırsa ve oda açmıyorsa onu siler. Çağıran mutex'i tutmalıdır. `enter` ve `leave` tarafından çağrılır.

#### `of_game(game_id)` (private)
Bir oyunun bütün sıralarında bekleyen oyuncular. Mutex'i çağıran tutar.

#### `finish(group, opened, again)` (private)
Bir grubun odası açıldı ya da açılmadı. Açıldıysa ya da tamamen başarısız olduysa oyuncuları `waiting_players`'tan çıkar. Sonra olabilecekse (`again`) bekledikleri zamana göre sıralarına geri girerler ve sıra `kRest` kadar dinlenir. Bu arada ayrılan, geri gelmiş olsa da, oyuncuya dokunulmaz (`since` farklıdır).

#### `open_for(group)` (private)
Bir grubun `openers` thread'indeki işi: oyuncuları ve bölgesiyle `rooms::open`, sonra `finish` çağırır. `region_unavailable`, `region_updating`, `too_many_rooms` ve bir exception sonra olabilir, diğer her hata stderr'e yazılır ve oyuncular yeniden sormalıdır.

#### `openers()` (private)
Odaları açan pool: bir oyunun her bölgesi için tek thread'lik bir şerit, oyun için `kOpenersOfGame` thread'lik bir grup. Yavaş bir bölge oyununun diğer bölgelerini bekletmez. Başka sunucudaki bir odanın açılması saniyeler sürebilir, hiçbir odanın beat'i onu beklemez.

#### `matching::enter`
1. `room_templates` içinden şablonun `live_version` değerini okur. Satır yoksa `template_not_found`; null bir `live_version` `template_not_published` verir.
2. İzin verilen bölgeleri alır (`regions_of`); boş bölge ilkini demektir; listede olmayan bir bölge `region_not_allowed` verir.
3. Kilit altında: oyuncu zaten aynı sırada bekliyorsa hemen döner ve yerini korur. Dolu bir sıra ya da oyun `line_full` verir. Aksi halde oyuncuyu başka herhangi bir sıradan çıkarır ve şimdiki zamanla `since` olarak ekler.
Bölgeyi döndürür. Veritabanı hataları fırlatır (burada yakalanmaz). Not: `regions.front()`, `regions_of`'un en az bir bölge döndürdüğünü varsayar (belirsiz: burada denetlenmiyor).

#### `matching::leave`
Kilit altında oyuncunun bekleyip beklemediğine bakar, onu çıkarır, eski durumu döndürür.

#### `matching::waiting`
Kilit altında `waiting_players.contains`.

#### `matching::run`
Dört adım, kilit yalnızca birincisinde ve üçüncüsünde tutulur.
1. Her sıra için: `kGiveUp`'tan eski oyuncuları at, sıra boşsa ve oda açmıyorsa sırayı da. Kalanların şablonlarını yaz.
2. Kilitsiz: canlı olan her şablonun `match_size` ve `match_wait` değerlerini sorgula.
3. Cevabı olan her sıra için: yok olmuş ya da taslağa dönmüş bir şablon sırayı temizler. Değilse, açılan grupları `kOpensOfLine`'dan azken, sıra dinlenmiyorken ve en az `match_size` oyuncusu varken ya da ilki `match_wait` saniye beklediyse, baştan en fazla `match_size` oyuncuyu bir `Group` içine al. Birinci adımla bunun arasında gelen bir sıranın turu sonraki roundda gelir.
4. Kilitsiz: her grubu oyununun ve bölgesinin şeridinde `openers`'a ver. Pool daha fazla almazsa `finish` oyuncularını geri koyar.

### `backend/src/rooms/network.cpp` — üyeler arası imzalı çağrılar ve handler'ları

Bu dosya, üyeler arasındaki oda protokolünün hem istemci tarafı (`call`, `fetch_world`, `send_beat`, `beat`) hem de sunucu tarafıdır (route handler'ları). Sabitleri ve iki Luau script'i, yardımcıların ve handler'ların anonim bir namespace'i ve ardından public fonksiyonları vardır.

#### Dosyanın sabitleri
Aşağıdaki tabloya bakın. Ana olanlar: başlık adları, `kSignatureLife`, `kRound`, beat ve kayıp turları.

#### `kBridge` (Luau script)
`bridge` adlı bir rpc kaydeder. `params.module`, `params.name`, `params.arguments`, `params.count` alır; `ansekai[module][name]`'i bulur; fonksiyon değilse `{error="there is no such call"}` döndürür; değilse `pcall` ile çağırır. Hatada `{error=text}` döndürür. Başarıda `{n=count, values={"1"=..., "2"=...}}` döndürür (anahtarlar string'dir çünkü JSON boşluk tutamaz). Bir plugin'in kuralları altında çalışır.

#### `kReads` (Luau script)
`calls` rpc'sini kaydeder. `kBridge` ile aynıdır ama bir `params.calls` listesi alır ve sırayla, çağrı başına bir cevap olacak şekilde `{answers=[...]}` döndürür. Tek bir run ve tek bir transaction içinde çok sayıda çağrı için kullanılır.

#### `kMaxBatch` = 512, `kWritesInRun` = 64
Tek gidişteki en fazla çağrı (daha fazlası olan bir sunucu geri kalanını sonraki gidişte gönderir); ve bir run/transaction'daki yazmalar (bir run'ın zaman sınırı vardır).

#### `kReadCalls` (set)
`realtime.get`, `realtime.list`, `data.get`, `data.list`, `cache.get`: bir kopyanın okuma olarak saklayabileceği tek çağrılar (hiçbir şeyi değiştirmezler).

#### `kModules` (set)
`data`, `realtime`, `storage`, `cache`, `rooms`, `mail`: uzak bir odanın çağrısının kullanabileceği tek modüller.

#### `now_seconds()`
Saniye cinsinden Unix zamanı. İmzalama ve yaş denetimi için kullanılır.

#### `signed_text(member, time, path, body)`
İmzalanan metin: dört değerin satır sonlarıyla birleştirilmesi. Aynı metin iki tarafta da kurulur.

#### `addressed_text(member, receiver, time, nonce, path, body)`
Tek bir üye için olan ve bir kez geçerli bir çağrının metni: `call`, alıcı, nonce, sonra `signed_text`. Çağrının gittiği üye onu başka biri içinmiş gibi iletemez.

#### `first_time(nonce)`
Son 120 sn'de (`kSignatureLife`'ın iki katı) gelen çağrıların nonce'larını bellekte, bir mutex altında hatırlar. Daha önce gelmiş biri için false.

#### `addresses(member, now)`
Bir kez alıcı için imzalı çağrı yapmış üyeleri hatırlar. Gossip böyle bir üyenin hangi formatı konuştuğunu bilmediği sürece onun adına alıcısız hiçbir şey kabul edilmez.

#### `handle()`
Thread-local bir curl handle'ı döndürür (her kullanımda sıfırlanır), böylece bağlantılar açık kalır ve çağrılar her seferinde TLS ödemez. Bir handle hiçbir zaman thread'ler arasında paylaşılmaz.

#### `text_field(body, name)`
JSON'un bir string alanını alır; yoksa ya da string değilse boş string. Güvenilmeyen gövdeleri güvenle okumak için her yerde kullanılır.

#### `bridge()`, `reads()`
`kBridge` / `kReads`'i bir kez (fonksiyon-yerel static) tüm çağrıların paylaştığı Luau bytecode'una derler.

#### `run_saved(database, run, limits, with_it)`, `run_one(database, access, plugin, module, name, arguments, limits, with_it)`, `end_of(...)`
`run_saved`, bu limitlerle kendi transaction'ında tek bir run'dır. Cevabı, nasıl bittiğini (`End`) ve kendisinin yavaş olup olmadığını verir: `Done`, `Never` (yanlış, sonraki sefer de aynı biter), `Later` (yolda bir şey var: tutulan bir satır, yavaş bir veritabanı, bir deadlock) ya da `Away` (veritabanı yok). Kod hatasını kendine saklar, bu yüzden `end_of`, `Database::failure()`'a sorar. `with_it` transaction'da en son, yalnızca run bittiyse ve cevabında `error` yoksa çalışır; sonra commit eder ve tutulan realtime değişikliklerini serbest bırakır. Commit'te bir `DatabaseError` `{"error":"the database refused the changes"}`, bitmeyen bir run `{"error": ...}` verir. Çağrının loglara yazdığı şey, örneğin bir mailin neden gitmediği, `logs` içinde birlikte gider: odaya aittir. `run_one` bunu köprü üzerinden tek bir oda çağrısı için yapar. `run_all` tarafından çağrılır.

#### `struct Trips`, `trips_of(member, game)`, `struct TripName`, `name_of(body)`, `number_in(body, name)` (private)
Bir üyenin bir oyun için yolculukları birbiri ardına çalışır (`turn`; bir yolculuk onu 3 saniye bekler, sonra 503 duyar ve yeniden gelir). Bir yolculuk `from`'u (üyenin oyunun kendi tarafına verdiği ad) ve numarasını taşır; `name_of` bunları bir `TripName` olarak okur. Home'un onlar hakkında hatırladıkları `mutex` altındadır, böylece bir yolculuk sırasını beklemeden onlara bakar. Numaralardan önceki bir üye yolculuğuna ad vermez, yolculukları yine sırayla çalışır. Liste bir oyunu son yolculuğundan on dakika sonraya kadar tutar.

#### `came(trips, name)`, `overtaken(trips, name)` (private)
`came`, ne taşırsa taşısın adı olan her yolculuğu gelir gelmez öğrenir. Geç kalana hayır der: son numaradan düşük bir numara ya da üyenin yeniden başlamasından önceki bir ad; üye ondan vazgeçmiş ve yazmalarını o zamandan beri yeniden göndermiştir. `overtaken` daha sonra, bu arada daha yeni bir yolculuk gelip gelmediğini sorar. Yalnızca lease taşıyan bir yolculuk da diğerleri gibi sayılır: ondan sonra gelen bir çağrı, üyenin o sırada tuttuğu veriye yazmamalıdır.

#### `written_before(trips, name, number)`, `write_done(trips, name, number)` (private)
`written` yapılmış son yazmanın numarasıdır. Sonraki bir yolculukla bir daha gelen yazma ikinci kez yapılmaz, böylece daha yeni bir değerin üstüne asla geçmez.

#### `gives_up_writes(request)` (private)
Bu, 1.18 ya da öncesi bir sunucunun yolculuğu mu? Öyle bir sunucu iyi bir cevap dışındaki her cevapta yolculuğun yazmalarını bırakır, yalnızca cevapsız kalan bir yolculuğunkileri yeniden gönderir. Nonce taşımayan çağrılarından ve adından (`homes::in_network`) tanınır. `add_routes` bu fonksiyonu `Router::set_unheard`'a verir: home'un böyle bir yolculuğa yeri yoksa üye HTTP, TCP ve QUIC üzerinden hiçbir şey duymaz.

#### `home_batch(request)` — route `/api/network/rooms/batch`
En büyüğü: odalar için kopya tutan bir üyenin home'a tek gidişte gönderdiği. Gövde alanları: `game`, `writes`, `reads`, `changes`, `calls`, `leases`, `renew` (`renew` bir nesnedir, geri kalanlar dizidir).
İş sırası:
1. Çağıranı ve JSON'u denetle (aksi halde 404; `core::parse_json`, yani en çok 64 seviye). `writes`, `reads` ve `changes`'in en fazla 512 öğeli diziler olduğunu denetle (aksi halde 400 `invalid_request`). `calls` ve `leases` çok büyük ya da dizi değilse reddedilmez: sessizce atlanır.
2. "Leases caller"ı üyeye ayarla (RAII struct `Caller`), böylece üyenin tuttuğu veri ona geri çağrı yapmaz. Sonunda temizlenir.
3. Üyenin oyunun açık bir odası ya da son 10 dakikada kapanmış bir odası olmalıdır (yazmalar hâlâ yolda olabilir); aksi halde 404 `room_not_found`. Oyunun plugin erişimi mevcut olmalıdır (`find_access_by_id`).
4. `came` yolculuğun geç kalıp kalmadığını söyler, oyun için bir CPU kapsamı (kullanım) başlar. Sonra `changes` yazılır (`leases::write_changes`), geç kalan bir yolculuğunkiler de: kendi numaraları vardır. Başarısızlıklar log satırı olur. Artık hiçbir şey almayan lease'lerin token'ları `gone` içinde döner, üye o kopyaları hemen bırakır.
5. Yazma, çağrı ya da (adı varsa) lease taşıyan bir yolculuk sırasını alır. Geç kaldıysa, sırayı alamadıysa ya da beklerken geçildiyse 503 duyar. Yalnızca değişiklik taşıyan biri hiç beklemez: home bir oyuncunun verisini almak üzere olup önceki yolculuğun beklediği şeyi tutuyor olabilir.
6. Önceki bir yolculuğun yaptığı yazmalar (`written_before`) dışarıda kalır. `run_all`, yazmaları 64'lük run'lar halinde yazar, her run `kReads` ile bir transaction'dır; bir run commit olmazsa her çağrı `run_one` ile tek başına tekrarlanır, böylece tek bir kötü çağrı diğerlerini götürmez. Her run'dan önce yolculuğun geçilip geçilmediğine bakar: geçildiyse durur ve cevap 503 olur, yapılmış olan yapılmış kalır. Yapılmış en yüksek numara, yazmaların kendi transaction'ında `room_writes` içine kaydedilir (`keep_written`) ve home yeniden başladıktan sonra ya da veritabanı bir transaction'ın sonunda gittiğinde okunur (`look_up_written`): aynı yazmalar o zaman yeniden gelir ve bir kez sayılır. `usable` yalnızca bilinen bir odası (`template_of` ile bulunur, önbelleğe alınır), `kModules` içinde bir modülü ve dizi olan bir `arguments`'i olan çağrıları kabul eder. Başarısız yazmalar odanın loglarına yazılır ("didn't reach the data of the game").
   `Later` ile biten bir yazma üyeye bağlıdır. Parça kabul eden biri (`trip.parts`, `TripName::parts`) yazmalarının nereye kadar geldiğini `written` içinde duyar, ötekileri yeniden getirir ve yolculuğun geri kalanı onlarsız devam eder. Bir şeyin beklettiği bir run'dan sonra yazmaları `kAloneFor` (1 dk) boyunca tek tek gider ve bir satırı çoğunlukla `kLookForRow` (yarım saniye), her üçüncü seferde (`kPatientTry`) ilk seferki kadar bekler (`lock_of`). `stuck_too_long`, birinden `kStuckFor` (30 sn) sonra, yolculuğun bir çağrısı onu ya da arkasındakilerden birini görmek zorundaysa (`waited_for`) `kCallWaitsFor` (7 sn) sonra vazgeçer, satırını da o zaman bu süre kadar bekler; yalnızca kendisi yavaş olandan ise ikinci denemesinde vazgeçer. `held_since` ilk denemeyle başlar ve yazma yapılınca biter. Parça kabul etmeyen bir üye bütün yazmalarını yeniden gönderirdi: orada yazma ikinci denemesinde loglarda söylenir ve ötekiler devam eder. `Away` ile cevap herkes için 503'tür.
7. `calls` (cevap bekleyen çağrılar) sırada sonra, sırayla çalışır ve `answers` içinde kendi yerlerine cevap verir; kullanılamayanlar `{"error":"room_not_found"}` olarak kalır. Lease'lerden önce çalışırlar, böylece daha önce yapılan bir çağrı, bir lease'in verdiği verinin içindedir.
8. `leases`: her oyuncu için, üyenin başlangıcı olarak yolculuğun adıyla `leases::grant`, cevaplar `leases` içinde (verilmediyse null).
9. `renew`: `leases::renew(member, keep, release)` `kept` verir.
10. Okumalar: her biri `kReadCalls` içinde olmalıdır, yoksa tüm istek 400 olur. Her okuma ve okuma olan her çağrı `watch::want` kaydeder. Not: `kReadCalls` içinde olmayan (ya da `arguments` dizisi olmayan) bir okuma tüm isteği 400 yapar, ama bu denetim yazmalar, çağrılar, lease'ler ve renew zaten çalıştıktan sonra gelir; yani üye bir hata alsa da bunlar yapılmıştır. Sonra okumalar tek bir transaction'da çalışır; `revision` (realtime revizyonu) ve `stamp` okumalardan önce alınır, böylece üyeye sonradan ulaşan bir değişiklik okuduğundan daha yenidir. Cevap `reads` taşır (run başarısızsa null).
Isıran şeyler: okuma transaction'ı hiçbir zaman commit edilmez (yalnızca destructor ile geri alınır); hiçbir şeyi değiştirmedikleri için sorun değildir.

#### `changed(request)` — route `/api/network/rooms/changed`
Home bu sunucuya neyin değiştiğini söyler. Bir üye ve bir `changes` dizisi gerekir; `remote_data::changed`'e iletir. `{}` cevaplar.

#### `take_data(request)` — route `/api/network/data/take`
Home, burada tutulan bir oyuncunun verisini geri alır. `remote_data::take` çağırır; cevapta bir `error` 502 `changes_not_taken` verir. `release` varsayılan olarak true'dur.

#### `apply_data(request)` — route `/api/network/data/apply`
Home, burada tutulan veriyi yazar. `arguments` dizisi gerekir. `remote_data::apply` çağırır; `answer` alanı yoksa 409 `not_held` verir.

#### `time_of_room(room, seconds, usage, rate, ended)`
Bir odanın bu sözüyle kaç saniyelik kullanımı faturalandırabileceği. Son sözünden beri geçen süre ile, geç gelen sözler için ayrılan on saniyeden (`kBeatSlack`) kalandır. Bu on saniye odanın bütün ömrü için bir kezdir: bir sözün ondan harcadığı, kullanılmayan süre geri getirene kadar gider. `usage`, sayıların kaç saniye gerektirdiğini söyler (hıza göre tick'ler, mikrosaniyeler, sınırlarına göre baytlar). Oda başına bellekte, bir mutex altında, son sözünden bir saat sonrasına ya da oda bitene kadar tutulur; harita dakikada bir temizlenir.

#### `home_beat(request)` — route `/api/network/rooms/beat`
Bu home'un oyunlarının odalarını çalıştıran bir sunucunun her saniye söylediği. Gövde: `rooms` (her biri: `id`, `players`, `usage`, `logs`, `cheats`) ve `ended` (her biri: `id`, `reason`, `result`, ayrıca usage, logs).
- Her oda girdisi için (bir oda bir beat'te bir kez sayılır, ikinci girdisi atlanır): bir SQL `UPDATE rooms ... FROM before` (satırı FOR UPDATE ile kilitler), yalnızca oda açıksa ve o üyedeyse `players` ve `beat_at = now()` ayarlar. Satır yoksa: home odanın kapanması gerektiğini söyler (`"the home closed it"`). Satırda bir `close_request` varsa, üyeye o sebeple kapatması söylenir.
- İç lambda `take`, kullanımı sayaçlara ekler: tick'ler, hatalar, mikrosaniyeler, cpu mikrosaniyeleri, döngü belleği, uzak tick'ler, oda baytları. Her sayı 0 ile bir maksimum arasında kıstırılır (clamp): `time_of_room` saniyeleri çarpı bir sınır; böylece bir üye bir hesabı saatin izin verdiğinden fazlası için faturalandıramaz. Loglar (en fazla `kMaxBeatLogs` satır, her biri `kMaxBeatLogSize` karakter) ve hile raporları (yalnızca mesaj geçerli bir JSON nesne metniyse) toplanır.
- Biten her oda için: bir `UPDATE` onu bir kez kapatır (`NOT ended_heard`), home onu önce kapattıysa home'un kendi sonucunu ve kapanış zamanını korur ve `ended_heard` ayarlar. Son kullanımı da onunla gelir.
- Loglar `logs::write(database, "room", ...)` ile, hileler `"cheat"` ile yazılır.
- Cevap: `{"close": [{id, reason}, ...]}`.
Uç durumlar: veritabanı değerlerinin `std::stod` / `std::stoll` dönüşümü; adımlar arasında kaybolan bir oda basitçe atlanır.

`home_batch` içinde dört küçük lambda vardır: `template_of(room)` (bu üyenin ve oyunun bir odasının şablon adını bulur ve önbelleğe alır, oda onların değilse boş), `run_all(list, of_writes, ran)` (çağrıları `kWritesInRun` run'ları halinde çalıştırır, `ran` biten her birini duyar; bir yazma yeniden gelebilir, bir çağrı hatasını duyar; her cache çağrısının hiç tekrarlanmayan kendi run'ı vardır, cache hiçbir şeyi geri almaz: yalnızca transaction'ın sonu başarısız olduysa cevabı yine geçerlidir; `mail` çağrısının da kendi run'ı vardır, böylece `logs`'u yalnız soran odaya ulaşır), `usable(call)` (6. adımda anlatılan denetim) ve `watch(call)` (bir okuma çağrısı için `watch::want` kaydeder).

#### `home_of_game(database, game)`
Bir id için `games.home` okur; bulunamazsa ya da bir `DatabaseError`'da boş string.

#### `is_home_of(member, game)`
Bu üye bu oyunun home'u mu? Statik bir mutex altında statik bir map'te sonsuza kadar önbelleğe alınır (bir home asla değişmez). Bir main'de: kendi veritabanını okur. Bir node'da: `call` kullanarak main'e sorar (`/api/network/rooms/home`). Boş cevaplar önbelleğe alınmaz ve false döndürür. Yanlış olarak home olduğunu söyleyen ve burada kendi kodunu çalıştıracak bir üyeye karşı korur.

#### `game_home(request)` — route `/api/network/rooms/home`
Yalnızca bir main cevaplar: `{"home": name}` ya da 404 `game_not_found` döndürür; diğerleri 404 `not_found` alır.

#### `kWorldPiece`
8 MiB (8*1024*1024). Tek çağrıda bir world parçası; base64 onu üçte bir büyütür ve bir çağrı 32 MB taşır.

#### `to_base64(bytes)`, `from_base64(text)`
OpenSSL `EVP_EncodeBlock` / `EVP_DecodeBlock` sarmalayıcıları (wrapper). `from_base64`, uzunluk 4'ün katı değilse ya da çözücü başarısız olursa hiçbir şey döndürmez; dolgunun (`=`, `==`) eklediği sıfır baytlarını kaldırır.

#### `world_piece(request)` — route `/api/network/worlds/piece`
Bir world dosyasının bir parçasını verir. `offset` (işaretsiz sayı), `game` (UUID olmalı), `hash` gerekir. Yalnızca bu oyunun, `world_hash` değeri o olan bir şablon sürümünü kullanan açık bir odası bulunan üye alır (`rooms` ve `room_template_versions` SQL join'i); diğerleri 404 alır, böylece seviye hakkında hiçbir şey öğrenmezler. Nesneyi `storage::object_size` ve `storage::get_object` (range) ile okur, `{"size", "bytes"(base64)}` döndürür. Offset boyutun ötesindeyse 404; okuma başarısız olursa 500 `storage_failed`.

#### `room_start(request)` — route `/api/network/rooms/start`
Home burada bir oda açar. Çağıranın oyunun home'u olması gerekir (`is_home_of`). `rooms::start_remote` çağırır; başarıda 201, başarısızlıkta hata koduyla 400.

#### `from_home(request, body)`
Çağıran, odanın home'u olan üyeyse true (`rooms::homed_by`). join, add ve close tarafından kullanılır.

#### `room_join(request)` — route `/api/network/rooms/join`
Bir katılma ticket'ı verir: `rooms::join` çağırır; hataları eşler: `room_not_found` 404, `room_full` 409, geri kalan her şey 403. Cevap `ticket` ve `webtransport` taşır.

#### `room_add(request)` — route `/api/network/rooms/add`
`rooms::add_player` çağırır; false ise 404 `room_not_found`.

#### `room_close(request)` — route `/api/network/rooms/close`
`rooms::close_here` çağırır; her zaman `{}`.

#### `send_beat(home, beat)`
Tek bir beat'i `/api/network/rooms/beat`'e gönderir. Home'un almadığı bir beat `return_beat` ile geri konur. Başarıda cevabın `close` içinde adını verdiği odaları kapatır, ama yalnızca bu home için çalışan odaları (`homed_by`). Cevapsız çağrılardan sonra dinlenen bir home'a (`network::homes::may_ask`) yine de söylenir, yoksa bu arada odaları kapatırdı; ulaşan ilk beat dinlenmeyi bitirir (`asked`).

#### `beat(stop)`
Beat thread'inin döngüsü. Her saniye (`kBeatEvery`) beat'leri toplar ve her birini 16 thread'lik bir havuza (`kBeatThreads`) verir. Son beat'i hâlâ yolda olan bir home `busy` içindedir ve bu arada yenisini almaz. Böylece yavaş ya da gitmiş bir home başka hiçbir home'u, eşleştirme de hiçbir beat'i bekletmez: bir odadan 30 saniye hiçbir şey duymayan home onu kapatır.

#### `total_of(entry)`, `fresh_use(entry, total, before)` (private)
Bu home'un en son saydığından beri bir odanın kullandığı. Cevabı kaybolan bir beat yeniden gelir: son beat'ten beri olan kullanımın (`usage`) yanında odanın toplamda ne kullandığını da söyler (`total`) ve home, bildiği son toplamın üstündekini sayar. O toplam `rooms.told_use` içinde durur ve beat ile birlikte, her alanı en yüksek değeriyle yazılır (`kTotalKept`); böylece home'un yeniden başlamasından ve geç gelen bir beat'ten sonra da doğrudur. Yalnızca son beat onu yazdıysa alınır (`told_at`, `beat_at` ile aynıdır, `kTotalBefore`): arada 1.19.0'da olan bir main beat'leri onsuz saymıştır. Bundan önceki bir üye yalnızca `usage` yollar, o olduğu gibi sayılır.

#### `follows(call, write)`, `alike(one, other)`, `player_in(call)` (private)
Bir çağrı, bir yazmanın yaptığını görmek zorunda mı: ikisi aynı oyuncu hakkındadır ya da hiçbir oyuncu hakkında olmadıklarında aynı modüldendir (`alike`). Bir `rooms` çağrısı her yazmanın ardından gelir, açılan bir oda kodunun önceden yazdığı her şeyi okuyabilir. Böyle bir çağrı, yeniden gelen yazmayla birlikte bekler ve o oyuncunun verisi bu arada ödünç verilmez (`lend_and_read`).

#### `repeatable(path, body)` (private)
Çağrı ikinci seferinde hiçbir şey yapmıyor mu: bir oyunun home'unu sormak, katılmak, oyuncu eklemek, kapatmak, dünya parçaları, itilen değişiklikler, veriyi geri almak ve yazmasız, çağrısız bir yolculuk. Bunları taşıyan yolculuklar, beat'ler, yeni odalar ve ödünç verilen veriye yazmalar bunların arasında değildir.

#### `finish(status, answer)`
Bir durum kodunu ve gövde metnini ya ayrıştırılmış JSON'a (2xx; boş gövde `{}` verir) ya da `Failure{status, ayrıştırılmış ya da null}` değerine çevirir. Burada herkes bir cevabın alanlarını okur; bu yüzden JSON nesnesi olmayan bir 2xx cevabı da 502 (`kNotAnAnswer`) durumlu bir `Failure`'dır. HTTP ve ağ taşıması için aynıdır.

#### `network::call`
1. Gövde metnini (`json::dump`, kötü UTF-8 fırlatmasın diye `replace` hata işleyicisiyle), zamanı ve iki imzayı kurar: gossip anahtarıyla eski HMAC (yalnızca `protocol::readable(1)` ise, yani eski üyelere hâlâ izin veriliyorsa) ve bu node'un özel anahtarıyla Ed25519 imzası (varsa). Çağrının gittiği her yol için `address_to` alıcıyı, 16 baytlık yeni bir nonce'u ve `addressed_text` üzerindeki imzayı ekler: yarı yolda başarısız olan bir çağrı ulaşmış olabilir, bu yüzden taşımadan sonraki HTTP'nin kendi sayısı vardır.
2. Önce ağın kendi taşımasını dener (`peers::call`). Cevap verirse `finish`.
3. Aksi halde kalan süre için libcurl ile HTTP (100 ms'den az kaldıysa `Failure{0}` ile başarısız olur). Bağlanma zaman aşımını (3 sn ile kalan sürenin küçüğü), toplam zaman aşımını, sinyalsiz çalışmayı ve gövdeyi ayarlar. Bir curl hatası `Failure{0, null}` verir.
Yan etkiler: ağ trafiği. Thread-local curl handle'ı yeniden kullanılır.

#### `network::caller`
Sırayla denetler: üye başlığı boş değil, bir gossip anahtarı var, zaman ayrıştırılıyor; zaman 60 sn içinde (`kSignatureLife`); ad bu sunucunun kendi adı değil (bizi adlandıran bir çağrı başkasından geldi); üyenin kayıtlı bir genel anahtarı (`member_key`) varsa onunla imzalar (HMAC'e geri dönüş yok, böylece anahtarlı bir üye paylaşılan gossip anahtarıyla taklit edilemez): alıcı bu sunucu olmalı, nonce 32 harf ve yeni olmalı (`first_time`), `X-Ansekai-Addressed` de `addressed_text` üzerinde geçerli bir imza olmalıdır. Alıcısı ve nonce'u olmayan bir çağrı yalnızca hiç göndermemiş ve en yeni biçimi 3'ün altında olan bir üyeden, `signed_text` üzerinde geçerli bir imzayla kabul edilir. Yoksa üye `known_member` olmalı, eski protokol okunabilir olmalı ve HMAC eşleşmeli (sabit zamanlı `same_text`). Üye adını ya da hiçbir şeyi döndürür.

#### `network::pick`
Bölgenin üyelerini (bu sunucu hariç) her birinin açık oda sayısıyla, `joined_at`'e göre sıralı okur. Güncellenen (`update != 0`) bir üye atlanır. `alive` olanlardan en az açık odası olan kazanır (sayı, o node'un bu veritabanındaki tüm açık odalarıdır; kod yorumu bunu "bu home'un odaları" olarak adlandırır). Hiçbiri alive değilse ilk `suspect` üye kullanılır. Bilinmeyen durum asla seçilmez.

#### `network::regions`
`network_members`'tan (bölgesi boş olmayan satırlar) artı gossip sağlığından bölge başına bir girdi kurar. Sunucuları, sağlıklı olanları ve açık olanları (sağlıklı ve güncellenmeyen) sayar. `probe`: bu sunucu için boş string (istemci adresini zaten bilir); diğerleri için ilk sağlıklı üyenin adresi. Bu sunucunun kendi bölgesi eksikse eklenir (adsız olsa bile), bu sunucu güncelleniyorsa kapalı, değilse açık.

#### `network::send_beats_now`
Beat'leri toplar, her birini ayrı bir thread'de gönderir, sonra hepsini bekler.

#### `network::address`
`network::url_of`'a devreder.

#### `network::run`
Beat thread'ini başlatır. Sonra `kRound` (250 ms) süreli, stop'ta uyanan bir `condition_variable_any` beklemesiyle döner. Her turda (hatalar stderr'e "rooms failed: ..." olarak gider): `matching::run`; her `kLostRounds` (20) turda, diğer node'larda açık olup `beat_at` değeri `kLostAfter`'dan (30 saniye) eski olan odaları "the server of the room stopped answering" nedeni ve `players = 0` ile kapatan bir `UPDATE`. Hiç haber vermemiş bir odanın 90 saniyesi vardır (`kNeverTold`), sunucusu hâlâ büyük bir dünya yüklüyor olabilir. Kayıp oda araması ancak bu sunucu 30 saniye dinledikten sonra başlar: `listening_since`, başlangıç ya da veritabanının en son uzakta olduğu andır. Ondan önce kimse duyulamazdı, bu yüzden odalar sürelerini yeniden alır.

#### `network::fetch_world`
Dosya bütün olana kadar, mevcut offset ile `/api/network/worlds/piece` çağıran bir döngü (her biri için 20 sn zaman aşımı). Reddeder: eksik bir alan, `worlds::kMaxFileSize`'tan büyük bir `size`, geçersiz base64 ya da sondan önce boş bir parça. Dosyayı ya da hiçbir şeyi döndürür; son boyut söylenen boyuta eşit olmalıdır.

#### `network::add_routes`
Tüm handler'ları `RouteMode::Blocking` ile POST olarak kaydeder (veritabanını kullandıkları için bir worker thread'de çalışırlar):
`/api/network/rooms/batch`, `/api/network/data/take`, `/api/network/rooms/changed`, `/api/network/data/apply`, `/api/network/rooms/beat`, `/api/network/rooms/start`, `/api/network/rooms/home`, `/api/network/rooms/join`, `/api/network/rooms/add`, `/api/network/rooms/close`, `/api/network/worlds/piece`.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kTickRates` | 1,2,4,8,16,32,64,128 | izin verilen saniyedeki tick sayıları |
| `kMaxPlayers` | 1000 | bir odadaki oyuncular |
| `kMaxLifetimeSeconds` | 86400 | en uzun oda ömrü |
| `kDefaultLifetimeSeconds` | 3600 | varsayılan oda ömrü |
| `kSocketPrefix` | `room:` | oda socket'lerinin oyun adı öneki |
| `kGiveUp` (matching) | 2 dk | bekleyen bir oyuncu sıradan ayrılır |
| `kMaxInLine` / `kMaxOfGame` | 5000 / 10000 | bir sıradaki, bir oyunun bütün sıralarındaki oyuncular |
| `kOpensOfLine` / `kRest` | 4 / 2 sn | bir sıranın aynı anda açılan odaları, biri yer bulamayınca dinlenmesi |
| `kOpeners` / `kOpenersOfGame` | 16 / 2 | oda açan thread'ler, bir oyununkiler, her bölge için bir tane |
| `kBeatSlack` | 10 sn | bir odanın geç gelen sözleri için süre, bütün ömrü için bir kez |
| `kMaxStepsInSecond` | 128*257 | bir beat'in iddia edebileceği saniyedeki en fazla tick hatası |
| `kMaxRoomBytes` | 32 MiB | bir beat'te bir odanın belleği (kod, geçmiş, replika) |
| `kMaxRoomBytesInSecond` | 125e6 | bir gigabit, bir beat'in iddia edebileceği saniyedeki en fazla bayt |
| `kMaxBeatLogs` | 1000 | beat başına log satırı |
| `kMaxBeatLogSize` | 2000 | log satırı başına karakter |
| `kSignatureLife` | 60 sn | hâlâ geçerli olan imzalı bir çağrının yaşı |
| `kConnectSeconds` | 3 | HTTP bağlanma zaman aşımı üst sınırı |
| `kRound` | 250 ms | rooms thread'inin adımı |
| `kBeatEvery` | 1 s | bir home'a iki beat arası |
| `kBeatThreads` | 16 | aynı anda haber verilen home sayısı |
| `kLostRounds` | 20 | beş saniyede bir kayıp oda denetimi |
| `kLostAfter` | 30 saniye | bu kadar beat göndermeyen node odası kayıptır; sunucu aramadan önce de bu kadar dinler |
| `kNeverTold` | 90 saniye | hiç beat göndermemiş bir oda için aynısı |
| `kMaxCallList` | 400 KB | tek çağrıdaki yazma ya da değişiklik listesi |
| `kNotAnAnswer` | 502 | JSON nesnesi olmayan iyi bir cevabın durumu |
| `kMaxBatch` | 512 | bir batch'te dizi başına çağrı |
| `kWritesInRun` | 64 | run/transaction başına yazma |
| `kTurnWait` | 3 sn | bir yolculuk öncekini bu kadar bekler |
| `kQuietFor` | 10 sn | bir odanın başlatılmasına cevap vermeyen üyeye başka başlatma gitmez |
| `kKeepTrips` | 10 dk | bir üyenin bir oyun için yolculuk numaraları son yolculuktan sonra bu kadar tutulur |
| `kMaxNamesBefore`, `kMaxTripName` | 8, 64 | bir üyenin son başlangıcından önceki adları, birinin harfleri |
| `kWorldPiece` | 8 MiB | çağrı başına world baytı |
| varsayılan `call` zaman aşımı | 10 sn | tüm çağrı; `fetch_world` parça başına 20 sn kullanır |
| başlık adları | `X-Ansekai-Member`, `-Time`, `-Sign` (HMAC), `-Signature` (Ed25519), `X-Ansekai-Receiver`, `X-Ansekai-Nonce`, `X-Ansekai-Addressed` (alıcı ve nonce üzerinde de Ed25519) | bir çağrının kimliği |
| `kNonceBytes` | 16 | bir nonce'un rastgele baytları |
| `kAddressedFormat` | 3 | bu biçimdeki üyeler her çağrıyı alıcısı için imzalar |
| `Sync` sabitleri | `sync.hpp` bölümüne bakın | hile önleme sınırları |

## Isıran şeyler

- Her üye handler'ı önce `caller` çağırmalı ve yabancılara 404 `not_found` cevaplamalıdır. Farklı bir hata döndürmeyin (route'un var olduğunu sızdırır).
- Kayıtlı anahtarı olan bir üye asla gossip HMAC'ine geri dönemez. `caller` içindeki bu sırayı zayıflatmayın.
- İmzalanan metin, alıcı tarafta `request.path`'i, gönderen tarafta ise `call`'a verilen `path`'i kullanır. Eşit olmaları gerekir, bu yüzden bir query string eklemeyin ya da route'u yeniden yazmayın.
- `home_batch` sırası önemlidir: lease değişiklikleri, yazmalar, calls (bekleyen), lease grant, renew, okumalar (son üçü `lend_and_read` içinde; o en çok `kLendFor`, 5 sn, ödünç verir ve yolculuk geçildiyse durur). Okumalar en sonda gelmeli ve `revision` ile `stamp` değerlerini çalışmadan hemen önce almalıdır.
- Leases `Caller` RAII'si thread-local bir caller ayarlar; destructor'ını atlayacak şekilde return etmeyin (zaten bir destructor olduğu için güvenlidir).
- `matching.cpp`, mutex'ini bir veritabanı sorgusu ya da (başka bir sunucuyu çağırabilen) `rooms::open` sırasında asla tutmaz. Böyle kalmalı, `enter`, `leave` ve `waiting` onu bekler.
- Odası açılan oyuncular `waiting_players` içinde kalır, onları yalnızca `finish` çıkarır. `open` geçmeyecek bir hatayla başarısız olursa oyuncular gitmiştir ve istemci tekrar sormalıdır.
- Beat'lerdeki kullanım kıstırılır: beat'e yeni bir alan eklediğinizde onu `bounded` ile kıstırın, yoksa bir üye bir oyunu her şey için faturalandırabilir.
- `home_beat`, bir CTE içinde `FOR UPDATE` satır kilitleri kullanır; id ve node koşullarını koruyun, yoksa bir üye başka birinin odalarına dokunabilir.
- Curl handle'ları thread-local'dir; `handle()` sonucunu asla başka bir thread'e vermeyin.
- Eşleştirme sıraları yalnızca bellekte yaşar. Home'un yeniden başlatılması onları boşaltır.
- `network::pick` bu sunucuyu bilerek dışarıda bırakır: bu sunucudaki bir oda `pick`'ten geçmez.
- Handler'lar `thread_connection()` kullandıkları için `RouteMode::Blocking`'dir; bloklamayan bir route veritabanı işini ağ thread'inde yapardı.
- Bir beat oda kapatabilir, ama yalnızca gittiği home'un odalarını. `send_beat` içindeki `homed_by` denetimini koruyun.

## Nasıl değiştirilir

1. **Yeni bir üyeden üyeye route ekleme.** `network.cpp` içinde, anonim namespace'te bir handler `Response my_route(const Request &request)` yazın: `caller` çağırın, gövdeyi `core::parse_json(request.body)` ile ayrıştırın, `is_object` denetleyin, alanları `text_field` ile okuyun, kötü çağıranlar için `error_response(404, "not_found")` ile cevaplayın. Onu `network::add_routes` içinde `add("/api/network/<area>/<name>", my_route)` ile kaydedin. Öbür taraftan `network::call(member, "/api/network/<area>/<name>", body)` ile çağırın. Yalnızca odanın home'u çağırabiliyorsa `from_home` ya da `is_home_of` kullanın.
2. **Bir oda sunucusunda kopyalanabilecek bir okuma çağrısı daha izin verme.** Onun `module.name` değerini `kReadCalls` içine ekleyin. `home_batch`'in `watch` lambda'sında, `watch::want`'ın alması gereken konu metnini ekleyin (bugün: `realtime <path>`, `data <player>`, `cache <key> <player>`). Home'un o veri değiştiğinde doğru `watch::*_changed` fonksiyonunu çağırdığından ve `remote_data.cpp`'nin kopyayı tutabildiğinden emin olun.
3. **Uzak odaların yeni bir modül kullanmasına izin verme.** Modül adını `kModules` içine ekleyin. `kBridge` ve `kReads`'in `ansekai.<module>.<name>`'i bulduğunu denetleyin (fonksiyonu adıyla ararlar, bu yüzden modül plugin VM'ine açılmış olmalıdır).
4. **Beat'e yeni bir alan ekleme.** Üretici: `rooms.cpp` içindeki `rooms::collect_beats` ve `return_beat`. Tüketici: `network.cpp` içindeki `home_beat` (`take` içinde, `bounded` ile). Alanı isteğe bağlı tutun, böylece eski üyeler çalışmaya devam eder.
5. **Eşleştirmenin nasıl karar verdiğini değiştirme.** `matching::run`'ın üçüncü adımını düzenleyin (`size`/`wait`, `room_templates`'in `match_size` ve `match_wait` sütunlarından gelir). Yeni bir yeniden denenebilir hata eklemek için onu `open_for` içindeki `again`'e ekleyin. Vazgeçme süresini değiştirmek için `kGiveUp`'ı düzenleyin.
6. **Sync hile önlemine bir kural ekleme.** `sync.hpp`'ye bir sabit, `Report` içine yeni bir `kind` ve `Sync::check` içine denetimi ekleyin (`sync.cpp` içinde, başka bir bölüm). `cheat` loglarının panel okuyucusu türleri listeliyorsa onu güncelleyin.
