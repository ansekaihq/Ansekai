# `rooms` ARCHITECTURE

İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md). Okuma rehberi: [guide/tr/backend-rooms/README.md](../../../guide/tr/backend-rooms/README.md), yanında [part 1](../../../guide/tr/backend-rooms/part-1.md), [part 2](../../../guide/tr/backend-rooms/part-2.md), [part 3](../../../guide/tr/backend-rooms/part-3.md) ve [part 4](../../../guide/tr/backend-rooms/part-4.md).

Dosyalar: `src/rooms/{matching,network,remote_data,rooms,routes,sync,watch}.cpp` ve `include/ansekai/rooms/{matching,network,remote_data,rooms,sync,watch}.hpp`. Namespace `ansekai::rooms`; alt namespace'ler `matching`, `network`, `remote_data`, `watch`.

Kelimeler: **Ansekai** oyun backend'idir. **Tsunagi**, HTTP sunucusunun altındaki io_uring ağ motorudur. **Kura** nesne deposudur (burada doğrudan kullanılmaz). **Room** (oda) canlı bir maçtır; bir **template**'ten (Luau kodu, tick hızı, sınırlar) yapılır. **Kumi** görsel/Luau betik katmanıdır. **Plugin** oyun sahibinin Luau kodudur, **loop** zamanlayıcıyla çalışan plugin kodudur. **main** merkez sunucudur, **node** diğer her sunucudur, ikisi de **member**'dır (üye). Bir oyunun **home**'u, veritabanı verisinin sahibi olan üyedir. **Region** (bölge) odanın çalıştığı yerdir. **World** fizik kontrolleri için kullanılan seviye dosyasıdır. **Sync** hile önlemeli nesne eşitlemesidir. **Link** bir oyun istemcisinin TCP/UDP oturumudur. **Self packet** bu modülde kullanılmaz.

## 1. Parçalar ve nasıl konuşurlar

```
                    HTTP / soketler (main.cpp kancaları)
                              |
        +---------------------+----------------------+
        |                                            |
   routes.cpp                                  rooms.cpp  (Room, Host, biletler, socket_*)
   panel_* (sahip)  --open/close/describe-->     |  |  \
   client_call (oyuncu) --join/match-->          |  |   \--- sync.cpp (class Sync, her Room'un içinde)
        |                                        |  |
        v                                        |  +-- plugins (Luau VM, RoomLink, replica, physics)
   matching.cpp <--- enter/leave/waiting         |
        |  run (250 ms, network::run'dan)        |
        +----------> rooms::open ----------------+
                                                 |
                      network.cpp  <-------------+   (oda yerleştirme, beat'ler, world parçaları)
                      call / caller / pick / handler'lar
                          |        ^
        imzalı HTTP/peer  |        |  diğer üyelerden /api/network/...
                          v        |
                  remote_data.cpp  (oda sunucusu tarafı: kopyalar, lease'ler, toplu yollama)
                  watch.cpp        (home tarafı: değişiklik itme)
```

- `rooms.cpp` merkezdir. Diğerleri yardımcı ya da kenardır.
- `routes.cpp` hiçbir odayı çalıştırmaz. Doğrular, veritabanını okur ve yazar, `rooms::open`, `join`, `close`, `describe` ve `matching::*` fonksiyonlarını çağırır.
- `matching.cpp` sadece oyuncuları ve sıraları bilir. `rooms::open`'ı kilidi olmadan, kendi thread'lerinde çağırır.
- `network.cpp`, `network::run` thread döngüsünün (eşleştirme, kayıp oda denetimi), yanındaki beat thread'inin ve üyeler arası tüm handler'ların sahibidir.
- `remote_data.cpp` sadece uzak oda için oda sunucusunda kullanılır. `watch.cpp` sadece home'da kullanılır.
- `sync.cpp` geri kalanı bilmez. `rooms.cpp` onu sürer.

## 2. Ana veri akışları

Oda açmak ve oynamak:

```
rota / Luau / matching -> rooms::open(database, game, template, options)
   template + plan oku, bölgeyi ve sınırları kontrol et
   place(): bu üye, ya da network::pick(region)
   take_place(): açık odaları yeniden say, id'yi ver
   INSERT INTO rooms (kayıt, home'un veritabanında)
   uzak mı?  network::call(member, /api/network/rooms/start, spec) -> start_remote -> Host::start
   yerel mi? Room kur -> Host::start
oyuncu: rooms::join -> bilet (60 sn, tek kullanım, odanın sunucusunun belleğinde)
   WebSocket ?ticket= -> socket_accept     (WebTransport: aynı, CONNECT anında)
   TCP/UDP: POST /api/rooms/link -> open_link
   "hello" -> answer(): bağlandı, "join" olayı kuyruğa girer
Host zamanlayıcısı -> pool işi work_in_turn (oyunun zamanı kaldı mı?) ya da hızlı odalar için kendi thread'i -> work(room)
   inbox -> olaylar -> join/message/leave adımları -> tick -> sync adımı -> oyunculara durum farkı
```

Uzak oda ve beat'i:

```
oda sunucusu: adım beat_* sayaçlarını ve beat_logs'u doldurur
every 1 s:   beat thread -> collect_beats -> each home on a thread of its own: send_beat -> POST /api/network/rooms/beat
home:         home_beat: UPDATE rooms (beat_at, players), kullanımı ölçer (sınırlanmış), loglar, biten odalar
              cevap {"close":[...]} -> oda sunucusunda close_here
every 5 s:   home closes node rooms with no beat for 30 s ("lost"), 90 s for one that never sent a beat; only after it listened 30 s itself
çağrı düşerse: return_beat sayıları geri koyar; her beat odanın toplam kullanımını da söyler ("total"), kaybolanı almış bir home onu bir kez sayar
```

Uzak veri (uzak odada bir Luau çağrısı):

```
ansekai.data.get(...) -> Room::call_home -> remote_data::call
   tutulan veri / taze kopya var mı? hemen cevapla
   yazma: hemen cevapla, game.waiting kuyruğuna koy, set'leri birleştir
   lease'siz okuma ya da data: sonraki yolculuk için sırada, hiçbir thread onu beklemez (en çok 10 sn)
yolculuk -> network::call(home, /api/network/rooms/batch), kendi numarası ve her yazmanın numarasıyla
home_batch: bir üye ve oyunun yolculukları birbiri ardına, geç kalan bir şey yapmaz; changes, writes, calls, leases, renew, reads
background (20 ms): each game on a pool: trip(refresh); every 10 s renew leases; idle ones go home after their last writes
home -> üye: /changed (kopyalar), /data/take, /data/apply
```

Watch (home'un itmesi):

```
data/realtime/cache değişir -> watch::changed / data_changed (commit'ten sonra) / cache_changed
   tell(): bir konu eşleşen her üyenin member.waiting listesine ekle
watch::run every 20 ms: each member on a thread of its own: network::call(member, /api/network/rooms/changed)
üye okuyunca -> home_batch -> watch::want (konu 30 sn yenilenir)
```

Sync (oda kilidi altında):

```
sync.spawn / sync.move -> object.waiting
Sync::spawn: prefab'ın şeklini ve hızını şablon söyler; oyuncunun başka bir yerinin yakınında yol bir hareket gibi sayılır
Sync::step: her hareketi kontrol et -> kabul et, ya da blame + epoch++ + düzeltme (owner_events, reports)
            world fiziği, sunucu nesnelerinin give / take_back'i
Sync::view her oyuncu için -> spawned, despawned, snapshot paketleri;  Sync::sent changed bayraklarını temizler
```

## 3. Durum ve nerede yaşadığı

| Durum | Nerede | Yeniden başlatmada kaybolur mu? |
|---|---|---|
| Çalışan odalar, `Room` nesneleri, inbox, olaylar, sync nesneleri | odanın sunucusunun belleği (`Host`) | evet, `forget_lost` kayıtları sonraki başlangıçta kapatır |
| Oda kaydı, şablon, sürümler, loglar, `beat_at`, `ended_heard` | veritabanı (home): `rooms`, `room_templates`, `room_template_versions`, loglar | hayır |
| Biletler (60 sn, tek kullanım), `drops` | bellek | evet |
| Matching sıraları (`lines`, `waiting_players`) | home'un belleği | evet, oyuncular tekrar ister |
| Kopyalar, tutulan oyuncu verisi, bekleyen yazmalar (`remote_data.cpp` içindeki `games` map'i) | oda sunucusunun belleği | evet, bekleyen yazmalar kaybolur (`flush_all` kapanışta 30 saniye dener) |
| Watch konuları ve bekleyen değişiklikler | home'un belleği | evet, üyeler değişikliği sonraki okumada bulur |
| Derlenmiş Luau kodu (`plugins::compiled`, plugin ve loop'larla tek önbellek), her oyunun thread'lerdeki zamanı (`Host::held_`) | bellek | evet |
| World dosyası | home'dan hash ile 8 MiB'lık parçalarla alınır; `worlds` kodu saklar (unclear: tam yeri bu modülün dışında) | hayır |

Tabloları `backend/migrations` içindeki migration'lar yapar: `037_rooms.sql`, `038_room_logs.sql`, `039_room_connections.sql`, `040_room_network.sql`, `041_room_invites.sql`, `051_room_webtransport.sql`, `121_extra_regions.sql`, `146_room_ended_heard.sql`, `150_worlds.sql`, `151_room_worlds.sql`, `152_kick_suspicion.sql`, `156_cheat_logs.sql`, `157_interest_radius.sql`, `171_sync_objects.sql`. Adında "room" geçen diğerleri çoğunlukla dokümantasyon sayfası ekler. Eski bir migration'ı asla değiştirme: sıradaki numarayı yaz.

## 4. Thread'ler ve kilitler

Thread'ler:

- `main.cpp` içinde başlatılan üç `std::jthread`: `network::run` (250 ms'de bir), `remote_data::run` (20 ms'de bir), `watch::run` (20 ms'de bir). Her biri çağrılarını bir havuza verir, böylece yavaş ya da gitmiş bir üye yalnızca kendi oyunlarını bekletir: beat'ler 16 thread, her home için aynı anda tek çağrı; düzenli yolculuklar 16 thread, tek home için 3; son yolculuğu 2 sn süren ya da cevapsız kalan bir oyun, yolculuklarını biri hızlı olana kadar başka 16 thread'de yapar, yine tek home için 3; kopyaların değişiklikleri 8 thread, her üye için bir, üyenin oyunları sırayla.
- `Host`: bir zamanlayıcı thread'i (`timer_`) hangi odanın sırası geldiğine karar verir; `kThreads` = 8 thread'lik bir `ThreadPool` oda adımlarını çalıştırır (kuyruk `kQueue` 4096, bir oyunun şeridi bunun dörtte birini ve 4 thread'i, bir home'un oyunları kuyruğun yarısını kullanabilir); bir oyunun odaları bir saniyede `budget_ms` thread zamanına sahiptir, bir saniyedir sıra almayan öne geçer ve biten oda her zaman sırasını alır; 128 hızındaki bir oda kendi thread'ini alabilir (`max_own_` = max(2, donanım thread sayısı)).
- `remote_data`: bir odanın home'u bekleyen çağrısı bir thread değil, cevabı için bir fonksiyonu olan bir liste kaydıdır. Yalnızca kendi başına bekleyemeyen kodun thread'i bekler, en çok on saniye, ve bunun için sonraki turu uyandırır.
- Üyelerin ve panelin HTTP handler'ları `RouteMode::Blocking`'dir (bir işçi thread'i; çünkü `thread_connection()` kullanırlar).
- Hızlı yol `socket_quick` ve `socket_accept_quick` ağ thread'inde çalışır ve ucuz kalmalıdır. Bir thread havuzuna giden mesajlar odanın oyununa sayılır (`game_of_socket`).

Kilitler (dıştan içe):

- `Room::mutex`, sonra `Room::inbox_mutex` (asla tersi değil). Kanallara gönderme oda kilidi bırakıldıktan sonra yapılır.
- `remote_data`: `games_mutex`, sonra `Game::mutex`; `Game::trip` (aynı anda tek yolculuk) `Game::mutex`'ten önce alınır; ne ağ çağrısı ne de bir odanın çağrısının cevabı (`tell`) `Game::mutex` altında çalışır.
- `network.cpp`: `Trips::turn`, home'da bir üyenin bir oyun için aynı anda tek yolculuğunu çalıştırır, bir yolculuk onu 3 sn bekler. `Trips::mutex` en yeni yolculuğun numarasını tutar, adı olan her yolculuk onu gelir gelmez bildirir ve geçilen biri sonraki yazma run'ından ve sıradaki oyuncunun verisini ödünç vermeden önce durur. Yalnızca değişiklik taşıyan yolculuk sırayı almaz: home bir oyuncunun verisini geri alırken önceki yolculuğun beklediği şeyi tutuyor olabilir.
- `take_place`'in 64 mutex'i vardır; oyuna hash ile biri düşer ve veritabanındaki tek bir sayım boyunca tutulur. `placed_mutex` son 90 sn'de verilen yerleri korur. Veritabanında kilit yoktur: oda açan bir plugin oyunun diğer open'larını bekletmez.
- `matching`'in tek bir mutex'i vardır; ne bir veritabanı sorgusu ne de `rooms::open` sırasında tutulur; `rooms::open` 16 thread'lik bir havuzda, bir oyun için 2, her bölgesi için bir thread'de çalışır.
- `watch`'ın tek bir global mutex'i vardır; `tell` bunun altında bütün üyeleri gezer, ağ çağrıları kilit bırakıldıktan sonra yapılır.
- `Host`'ta `mutex_` (odaların saati), `rooms_mutex_` (paylaşımlı, bir odayı aramak için), `tickets_mutex_`, `log_mutex_` (panel için loglar ve hileler), `ends_mutex` (biten uzak odalar), `drops_mutex` (kaldırılacak oturumlar) vardır. (unclear: `Host::mutex_` ile `Room::mutex` arasındaki sıra; kod bunları ayrı bloklarda alıyor.)
- `Sync`'in kilidi yoktur. Sadece oda kilidi altında, odanın işi tarafından kullanılır.
- Bir odanın `busy` bayrağı vardır: aynı anda tek iş onu çalıştırır, bu yüzden sadece işe ait üyeler (`machine`, `world`, `history`, `replica`) kilit istemez.
- curl handle'ları thread'e özeldir (thread-local).

## 5. Nasıl bozulur ve nasıl toparlanır

- **Sunucu yeniden başlar**: bellek gider. `forget_lost` açık olan odaların kayıtlarını, ilk port yeniden açılmadan önce kapatır. Sunucu durmaya başladığı andan sonra hiçbir oda başlamaz (`region_updating`). Oyuncular yeniden bağlanır ve tekrar ister.
- **Oda kodu çöker**: bir "strike" yazılır; üst üste `kMaxStrikes` = 5 olunca oda biter.
- **Odanın dünyasının hareketi çok uzun sürer**: bir adım 200 ms sonra biter, üst üste beş geç adım odayı bitirir.
- **Bir adım veritabanını çok uzun bekler, onu ya da oyunun home'unu uzakta bulur**: adım kaybolur ve loglanır, strike yazılmaz (`TickResult::waited_for_data`). `leave` ve `stop` bir kez gelir, 5 sn alır.
- **Yavaş oda**: tick'ler atılır, yetişme yok. Olay çalıştırma adım başına `kEventsTime` = 20 ms'de durur. Oyunlar arası adalet: havuzda oyun başına bir şerit.
- **Kapanış iki adımdır**: `close` sadece `closing` koyar; odayı bir sonraki `work` bitirir.
- **Uzak sunucu ölür**: 30 s beat gelmez, home odayı kapatır ("the server of the room stopped answering").
- **Home ölür ve geri gelir**: odalar devam eder, yazmaları ve değişiklikleri `remote_data` içinde bekler. Home kayıp odaları ancak 30 saniye dinledikten sonra arar, veritabanı uzakta kaldıktan sonra da; böylece odalar açık kalır ve yaptıkları yerine ulaşır.
- **Beat çağrısı düşer**: `return_beat` kullanımı ve biten odaları geri koyar; sonraki beat yollar. Çağrılmazsa kaybolurlar. Home kaybolanı almış olabilir: her odanın toplam kullanımını tutar (`rooms.told_use`, hiçbir alanı geriye gitmez) ve onun üstündekini sayar (`fresh_use`). Bu toplam yalnızca son beat onu yazdıysa geçerlidir (`told_at`, `beat_at` ile aynıdır): arada 1.19.0'a dönmüş bir main beat'leri onsuz saymıştır. Daha eski bir sunucunun beat'inde `total` yoktur, sayıları olduğu gibi sayılır. Duran bir sunucu, kalanı son yazmalardan sonra bir kez daha yollar.
- **Home kapalı**: uzak verinin `waiting` yazmaları `kMaxWaiting` = 10000'e ya da bir oyun için 32 MB belleğe kadar büyür, sonra yeni yazmalar hata verir. Çağrılar onlarla beklemez: yolculukla birlikte ya da 10 sn sonra hata alırlar. Cevapsız çağrılardan sonra home bir an dinlenir ve bu arada kimse onu beklemez: hiç ulaşmayan bir yolculuk bunu herkes için söyler, ulaşıp cevap almayan biri, home birine cevap verene kadar oyunu için yalnızca bir kez sayılır (`tell_home`). Üst üste üç tane yaşayan bir oyun kendi başına en çok 10 sn dinlenir: home'un herhangi birine ilk cevabı bunu bitirir, bir beat'e verdiği de. Cevaplanmayan ya da 503 alan bir yolculuk yazmalarını korur; reddedilen de korur, home'u için fazla uzunsa (431 ya da 413, 1.18'e dönen bir main daha azını alır) sonraki sefer yarısını taşır, bir saniye durur ve bir dakika sonra bir log satırı ve bir uyarıyla onlardan vazgeçer. Kapanışta `flush_all` 30 saniye sürer.
- **Home bir oyuncunun verisine kendisi ihtiyaç duydu**: sonraki yolculuğun cevabı lease'i `gone` içinde adlandırır, buradaki kopya hemen bırakılır.
- **Başarısız itme** (`watch`): yok sayılır; kopyanın bir sonraki okuması değişikliği bulur.
- **Matching**: `region_unavailable`, `region_updating`, `too_many_rooms` oyuncuları sıraya geri koyar; başka hata onları düşürür. 2 dakika (`kGiveUp`) sonra oyuncu sıradan çıkar.
- **Batch**: commit etmeyen 64'lük bir yazma turu tek tek tekrarlanır, böylece bir kötü çağrı diğerlerini götürmez. Bir yazma kaydedildiğinde bitmiştir; kalıcı olarak yanlış olan, yolculuğu yeniden gelse de loglarda bir kez söylenir (`Trips::untold`). Bir yazmanın yolunda geçebilecek bir şey varsa (`DatabaseError::passes`: birinin tuttuğu satır, yavaş veritabanı, deadlock) yolculuğun yazmaları orada biter ve cevap hangisine kadar yapıldıklarını söyler (`written`): o yazma ve arkasındakiler yeniden gelir. Yolculuğun geri kalanı devam eder: kalan yazmalarla ilgisi olmayan çağrılar ve lease'ler cevabını alır, ötekiler kendi sunucularında yeniden sıraya girer (`follows`: aynı oyuncu ya da modül; `rooms`'un yaptığı ise hepsinin ardından gelir, yeni bir oda kodunun yazdığı her şeyi okuyabilir). Yeniden gelen bir yazma satırının boş olup olmadığına yalnızca yarım saniye bakar ve her üçüncü seferde ilk seferki kadar bekler (`kPatientTry`): çoğunun istediği bir satır, onun için sırada durana gider. 30 saniye sonra (`kStuckFor`), bir çağrı onu ya da arkasındakilerden birini bekliyorsa 7 saniye sonra (`kCallWaitsFor`), onu tutan bir şey yoksa ve çok büyük bir dalın silinmesi gibi yalnızca kendisi yavaşsa hemen vazgeçilir. Ödünç verilmiş verinin değişiklikleri, birinin tuttuğu bir oyuncuyu aynı şekilde bekler; o zaman yolculuğun hiçbir yazması yapılmaz (`written` 0'dır) ve geri kalanı devam eder. Veritabanı yoksa cevap 503'tür ve hepsi yeniden gelir. Çağrılar bir yolculuğu hiç durdurmaz: neyin ters gittiğini duyarlar. Cache çağrılarının kendi run'ları vardır ve hiçbiri yeniden yapılmaz: bir run geri alındığında cache'in yaptığı kalır.
- **Başka yerdeki bir odanın mailleri**: `ansekai.mail.send`, diğerleri gibi home'a giden bir çağrıdır. Kendi run'ı vardır, böylece gitmeyen bir mail hakkındaki satırlar `logs` içinde soran odaya döner. Eski sürümlü bir home mail tanımaz, kod o zaman `mail_off` duyar. 1.21.0 olan bir home maillerin dillerini tanımaz, `language` taşıyan bir çağrı `no_language` duyar (`remote_data::call`).
- **Bir cevap kaybolur**: ulaşmış olabilecek bir çağrı, ancak ikinci seferinde bir şey yapmıyorsa HTTP üzerinden gider (`repeatable`); bir yolculuk o zaman kendisinden sonraki numarayla gider (`second_way`): aynı numarayla home onu geç kalmış sanardı. Yolculuklar bunun için ikişer sayar. Yapılmış son yazmanın numarası yazmalarla birlikte, yalnızca o sunucunun o oyun için yaptığı yolculukların dokunduğu bir tabloya kaydedilir (`room_writes`), böylece home arada yeniden başlasa da aynı yazmalar bir kez sayılır. Bir yolculuk, yazmaları için aynı numaralarla yeniden gelir, home her birini bir kez yazar; çağrıları bir hata duyar.
- **Şimdiki bir home'un yanında 1.18 sunucusu**: iyi bir cevap dışındaki her cevapta yolculuğun yazmalarını bırakır. Home'un onun yolculuğuna yeri yoksa (503) hiçbir şey duymaz ve aynı yazmaları kendi süresi dolunca yeniden gönderir (`gives_up_writes`, `Response::unheard`). Hepsini yeniden gönderdiği için yazmaları tutulan bir satırı hiç beklemez: bir parçayı kabul ettiğini söylemeyen (`trip.parts`) bir sunucunun böyle bir yazması loglarda söylenir ve ötekiler, 1.18 ve 1.19'daki gibi devam eder.
- **Oda çalışmadan önce biri onun için gelir**: oyuncular kaydı kaydedildiği an görür, oda biraz sonra başlar. Id'si, kayıttan öncesinden başlatma nasıl biterse bitsin bitene kadar `starting` içindedir (`Opening` içindeki `OnItsWay`); `join` ve `add_player` bunu bekler (`is_on_its_way`, `wait_for_room`): en çok 2 sn, bir join oda kendi oyununun ötekilerinin arkasında sıradayken 6 sn'ye kadar daha. 200 ms'den uzun sürmesi gereken bir join 4 yerden birini alır (`Seat`, bir oyuna 2): isteklerin bir thread'ini tutar. Yer yoksa `Retry-After: 2` ile 503 `busy` duyar ve SDK'lar üç kez yeniden sorar. `close` hiçbir şey beklemez: bu sunucunun bir odasını başlatmasının sonu kapatır (`Start::close`), başka yerdeki isteği ilk beat'iyle duyar. Başka yerde çalışan bir odayı kapatan çağrı, bunu isteyen çalıştırma kaydedildikten sonra bir havuzda çıkar (`ask_to_close`). Onu kimse beklemez ve cevap vermeyen bir sunucuya her oda için sorulmaz: isteği sonraki beat taşır. Tahmin edilen bir id hiçbir şey beklemez; odayı açan çalıştırma ya da kaydı kaydedilmeden önce onu duyan başka bir çalıştırma da beklemez.
- **Kod, transaction'ı içinde bir oda açar**: çalıştırmanın odaları commit'ten sonra birlikte başlar (`start_batch`), başka yerdekiler kendi havuzlarında (`starters`); iş geri alınırsa hiç başlamazlar. Çalıştırma hepsini birlikte en çok 2 sn bekler. Başlamayan odanın kaydı hemen kapanır ve bu, oyunun loglarında söylenir; cevap vermeyen bir sunucuya 10 sn boyunca başka başlatma gitmez. Bir sunucu aynı anda altı başlatma alır, bunların üçü tek bir oyunun olabilir; böylece biri çok oda açtığında yarısı boş kalır. World'lü başlatmaların kendi havuzu vardır, bir sunucuda üç ve her oyun için bir. Ulaşan ve bir dakikada bitmeyen world'lü bir başlatma sunucu hakkında bir şey söylemez: yalnızca kendi oyunu onu rahat bırakır ve bölgenin başka bir sunucusuna yerleşir.
- **Başka bir sunucuda tick'i olmayan bir oda**: handler'ları home'u beklerken adım atar (`LoopMachine::waiting`).

## 6. Güvenlik sınırları

- **Üyeler birbirine sadece imzayla güvenir.** `network::caller` şunları kontrol eder: üye adı, gossip anahtarı, 60 sn içinde bir zaman, adın bizim olmaması, sonra üyenin kayıtlı anahtarı varsa Ed25519 imzası (paylaşılan HMAC'e geri dönüş yok); yoksa bilinen üye + okunabilir eski protokol + sabit zamanlı karşılaştırılan HMAC. Yanlış arayana 404 `not_found` verilir.
- **Home, oda sunucusuna ancak bir noktaya kadar güvenir.** Beat sayıları son beat'ten beri geçen süre bir sınırla çarpılarak kısılır, geç beat'ler için on saniye odanın ömrü boyunca bir kez vardır, bir oda bir beat'te bir kez sayılır, loglar 1000 satır ve satır başına 2000 karakterle sınırlıdır, hile metni bir JSON nesnesi olmalıdır. `home_beat` sadece açık olan ve o üyede çalışan odaları günceller. `home_batch` sadece o oyunun açık odası olan (ya da son 10 dakikada kapanmış) üyeyi, `kModules` içindeki modülleri ve `kReadCalls` içindeki okumaları kabul eder. Oyuncu verisinin değişiklikleri iyi bir anahtar ve oyunun saklayabileceği bir değer ister.
- **Bir oda sunucusu bir home'a yalnızca kendi odaları için güvenir.** Katılma, ekleme, kapatma ve bir beat'in `close` listesi `homed_by`'dan geçer. JSON nesnesi olmayan bir cevap ret sayılır.
- **Panel rotaları** kullanıcının sahibi olmadığı oyunlar için 404 `game_not_found` verir, asla 403 vermez. Hile raporlarındaki e-postalar sadece bir insana gösterilir (`Authorization` başlığı yok, node'da bir insanın ticket'ı).
- **İstemci rotaları** geçerli bir oyun anahtarı ve giriş yapmış bir oyuncu (`session_player`) ister. TLS isteyen odalar 403 `tls_required` verir.
- **Oyuncu girdisine güvenilmez**: JSON `text_field` ya da tip kontrolleriyle okunur; hareketler `Sync::check` ile kontrol edilir (zaman, hız, ışınlanma, duvar, içeride, havada kalma); sayıların üst sınırı vardır (`kMaxData` 1024, `kMaxCoordinate` 100000...). Senkronlanan bir nesnenin şekli ve hızı şablondan (`sync_objects`) gelir, asla bir istemciden değil. Bir prefab andığında oyuncular başkasını yapamaz; hiçbirini anmayan bir şablonda yalnızca hız denetlenir. Atılan bir oyuncu 3 saniye sonra yeniden katılabilir.
- **Şablon kodu** yayına girmeden önce derlenir ve bir `Draft` odada deneme çalıştırılır (`put_live`). Luau, plugin kum havuzunda zaman bütçeleriyle çalışır (`kEventBudget`, `kStartBudget`, `kMaxTickBudget`); çok bekleyen bir veritabanı ifadesini `plugins::step_limits` bitirir.
- **Biletler** tek kullanımlık, 60 sn, ve onları üreten sunucunun belleğindedir.

## 7. Performans sınırları

| Sınır | Değer |
|---|---|
| Tick hızları | 1, 2, 4, 8, 16, 32, 64, 128 (plan üst sınırı düşürebilir) |
| Odadaki oyuncu | 1000 (`kMaxPlayers`) |
| Oda ömrü | 10 sn ile 86400 sn, varsayılan 3600 |
| Bir oyunun odalarının bir sunucudaki thread zamanı | plana göre saniyede 500, 2000 ya da 4000 ms, iş ve beklemeler birlikte |
| Bir sunucudaki uzak oda | 10000, bir home için 5000 |
| Odada bekleyen mesaj | 1024 ve 8 MiB, bir oyuncu bundan payını alır; inbox bir oyuncudan 512, toplam 65536 not; tick başına 256 olay; adım başına 20 ms olay |
| Log satırı | oda başına saniyede 20, bir oyundan 1000 ve hepsinden 10000 bekleyen |
| Sync nesneleri | oyuncu başına 8, oda başına 256, aynı anda 16 ve sonra saniyede 2 üretim, bir şablonun 64 prefab'ı, adım başına nesne başına 8 hareket, snapshot 1000 bayt |
| Bir oyunun remote data'sı | 4096 kopya ve 32 MB, 10000 bekleyen yazma, 4096 çağrı ve 32 MB, yolculuk başına 512 çağrı ve 400 KB, 128 MB tutulan oyuncu |
| Bir sunucunun remote data'sı | 512 MB kopya ve bekleyen yazma, 512 MB tutulan oyuncu; üstündeyken her oyuna 1 MB kalır |
| Home'u bekleyen bir çağrı | 10 sn |
| Matching | sırada en çok 120 sn bekleme; bir sırada 5000, bir oyunda 10000 oyuncu; şablon `match_size` ve `match_wait` (0 ile 600 sn) belirler |
| Watch | üye ve oyun başına 4096 bekleyen değişiklik, her 20 ms'de itme |
| World parçası | çağrı başına 8 MiB, parça başına 20 sn |
| Beat | her saniye; 30 sn sonra kayıp, hiç gelmediyse 90 sn sonra |

Sıcak noktalar: bir adım sırasında oda kilidi ve `Host` liste taramaları (unclear: kodda ölçülmemiş).

## 8. Nasıl test edilir

- `backend/tests/rooms_test.cpp` (CMake hedefi `rooms_test`): `values_round_trip`, `reliable_players_get_only_changes`, `unreliable_players_resend_until_acked`, `removals_have_a_size`, `a_removal_reaches_a_player_before_its_ack`, `history_looks_back`. Rooms sınıflarını doğrudan değil, odaların kullandığı plugins modülündeki wire biçimini, `replica`'yı ve `history`'yi test eder.
- `backend/tests/e2e/rooms.py`: `test_rooms` (şablonlar, katılma, biletler, matching, bölgeler, link'ler), `test_room_fairness`, `test_limit_races` (çok istek aynı anda geldiğinde açık odalar ve şablonlar), `test_join_at_once` (oyuncular eşleşmelerini gördükleri an katılır), `test_fps_example`, `test_cubes_example`, `test_webtransport`.
- `backend/tests/e2e/sync.py`: `test_sync`, `test_world_objects`, `test_interest`, `test_sync_cheats`, `test_sync_places`, `test_sync_beside`, `test_sync_calls`, `test_web_sync`.
- `backend/tests/e2e/worlds.py`: `test_worlds`, `test_room_worlds`.
- `backend/tests/e2e/network.py`: `test_room_network` (uzak odalar), `test_holds` (tutulan veri), `test_member_keys`, `test_gossip_attacks`, `test_peer_strangers`.
- `backend/tests/e2e/faults.py`: diğerlerinin yanında `test_silent_player`.
- `latency.py`: odaları başka sunucularda çalışan oyunlar. `test_home_away`: home bir lease'in ömründen uzun süre uzak kalır, odası oynamaya devam eder, açık kalır ve saydığı her şey ulaşır. `test_node_comes_back`: hemen geri gelen bir node değişikliklerini saymaya devam eder ve bir oyuncu, id'si hangi harflerle yazılırsa yazılsın tek oyuncudur.
- Yine `latency.py`: `test_remote_open` (kodun transaction'ı içinde açtığı odalar), `test_remote_flood` (diğerlerinin yanında durmadan yazan bir oda ve sessizleşen bir home).
- `members.py`: `test_member_trips` bir odanın sunucusunu oynar: geç ve tekrarlanan yolculuklar, kaybolan bir cevap, bin kez yazılmış lease'ler, arada sunucunun yeniden başlaması. `test_older_member` 1.18'deki birini, `test_silent_region` bir başlatmaya hiç cevap vermeyen birini oynar. `test_failing_writes`: tutulan bir satır, uzakta olan ya da bağlantılarını bitiren bir veritabanı, her yazma bir kez. `test_lost_answers`: sayan bir yazma, bir beat'in kullanımı ve çok oyuncu tutup hiçbir şey söylemeyen bir sunucu. `test_slow_games` ve `test_slow_worlds`: ötekilerin yanında yavaş bir oyunun yolculukları ve başlatmaları. `test_home_starts_again`: home yeniden başladıktan sonra yeniden gelen bir yolculuk ve bir beat. `test_join_while_it_starts`: bir oda başka yerde başlarken gelen bir oyuncu.
- `load.py`, `fuzz.py`, `soak.py`, `kumi.py`, `realtime.py`, `native.py`, `billing.py` de odalara dokunur (unclear: her birinin odalar hakkında ne kontrol ettiği).
- `matching`, `watch`, `remote_data` ya da `Sync` için tek başına birim testi yoktur.

## 9. Nasıl eklenir / değiştirilir

1. **Yeni üye rotası**: `network.cpp` içinde anonim namespace'e handler yaz (önce `caller` çağır, yabancıya 404), `network::add_routes` içinde kaydet (POST, `RouteMode::Blocking`), öbür tarafta `network::call` ile çağır.
2. **Oda sunucusunda kopyalanacak yeni okuma çağrısı**: `kReadCalls`'a ekle, `home_batch` içindeki `watch` lambda'sına konusunu ekle, home'un doğru `watch::*_changed`'i çağırmasını sağla, `remote_data.cpp` içinde `is_read`, `apply` ve `changed`'i güncelle.
3. **Uzak odalar için yeni modül**: `network.cpp` içindeki `kModules`'a ekle. Çağrılarının loglara yazdığı şey tek bir odaya aittir: `run_all` içinde her birine `mail` gibi kendi run'ını ver, yoksa birkaç odanın satırları birbirine karışır.
4. **Beat'e yeni alan**: üretici `collect_beats`, `Host::finish` ve `return_beat` (`rooms.cpp`), tüketici `bounded` ile `home_beat`. Eski üyeler çalışsın diye alanı isteğe bağlı tut.
5. **Oyuncunun söyleyebileceği yeni şey**: `answer` içinde yeni `type` dalı (`rooms.cpp`); hızlı olacaksa `binary_answer` ve `socket_quick` de.
6. **Yeni şablon ayarı**: migration (yeni numara), `ANSEKAI_TEMPLATE_COLUMNS`, `template_json`, `Settings`, `read_settings`, `panel_create`, `panel_save`, `open` içindeki SELECT, `spec` JSON'u ve `start_remote`.
7. **Yeni istemci metodu**: `routes.cpp` içinde handler, `client_call` içinde dal, `add_routes` içinde bir `add_client_route` satırı, gerekiyorsa `open_status` içinde kod.
8. **Yeni hile kuralı**: `Sync::check` (zaman ve hız için `Sync::check_speed`) içinde yeni `kind` ile kontrol, `Sync::step` içinde ağırlık, `sync.hpp` içinde sabit.
9. **Yeni kapanış nedeni**: `Host::work` içindeki kapanış kararına bir dal.
10. **Matching kuralı**: `matching::run`'ın üçüncü adımını değiştir; geçebilecek yeni bir hata `open_for`'un `again`'ine girer.
11. **Her zaman**: `CHANGELOG.md` içinde Unreleased altına bir satır ekle, eski migration'ı asla değiştirme.
