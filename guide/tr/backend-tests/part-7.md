# backend-tests — bölüm 7: sync, usage, website, wire, worlds (uçtan uca) ve fuzzer'lar

## Bu bölüm nedir

Bu bölümde iki grup test dosyası var, ikisi de `Ansekai/backend/tests/` altında.

Birinci grup Python ile yazılmış **uçtan uca (end-to-end) testlerdir** (`e2e/sync.py`, `e2e/usage.py`, `e2e/website.py`, `e2e/wire.py`, `e2e/worlds.py`). "Uçtan uca", testin gerçek bir Ansekai sunucusu başlatması ve ona gerçek bir geliştirici ya da oyuncu gibi HTTP ve soketler üzerinden bağlanması demektir (Ansekai = oyun backend'i; panelin ve veritabanının bulunduğu kontrol sunucusuna "main", yalnızca oyun çalıştıran sunucuya "node" denir). Hiçbir şey taklit edilmez (mock yok). Test cevapları, veritabanı satırlarını ve postaları (mail) kontrol eder. `wire.py` bir test dosyası değildir: odaların ikili (binary) mesaj biçimini yazan ve okuyan küçük bir yardımcı kütüphanedir ("oda" bir oyunun çalışan tek bir maçıdır; odanın "şablon" (template) denen, Luau adlı küçük bir betik dilinde yazılmış sunucu kodu vardır). `worlds.py` hem yardımcılara ("world" dosyasını üretmek; world bir oyun seviyesinin kaydedilmiş fizik sahnesidir) hem de testlere sahiptir.

İkinci grup **fuzzer'lardır** (`fuzz/`). Fuzzer, bellek hatası algılayıcıları (sanitizer) açıkken tek bir fonksiyona tekrar tekrar rastgele bayt veren ve çökmeleri arayan bir programdır. libFuzzer (clang'in parçası) kullanırlar. `FUZZ_CHECK` (`check.hpp` içinde) bir ayrıştırıcının (parser) bozulan sözünü, fuzzer fark etsin diye çökmeye çevirir. `fuzz/seeds/luau/*.luau` Luau fuzzer'ının başlangıç girdileridir: her biri tek bir küçük düşmanca betiktir.

Aşağıda kullanılan sözcükler: **Tsunagi** = Ansekai'nin altındaki io_uring ağ motoru. **Kura** = nesne deposu (dosyalar). **Kumi** = görsel/Luau betikleme. **plugin** = bir oyunun, her seferinde yeni bir kum havuzunda (sandbox) çalışan sunucu kodu. **loop** = her tick'te çalışan oyun betiği. **world** = Unity/Godot'tan dışa aktarılan fizik sahnesi (dosya magic'i `AWLD`). **sync** = oyuncuların nesneleri hareket ettirdiği ve sunucunun hareketleri denetlediği isteğe bağlı özellik (AnsekaiSync). **home** = bir oyunu barındıran tek node.

## Baştan sona nasıl çalışır

e2e çalıştırıcısı `e2e/__main__.py` dosyasıdır. Bir `Step` listesi kurar ve bunları sırayla çalıştırır. Bu bölümdeki adımlar, çalıştırıcının kullandığı sırayla:

```
test_setup (website)  -> gives "admin" = (cookie, hidden admin path)
...
test_usage, test_costs (usage)           (early, on their own)
test_site / test_docs / test_pre_registration / test_status / test_numbers
                                         (need "admin", run later)
test_worlds, test_room_worlds            (worlds)
test_sync, test_world_objects, test_interest, test_sync_cheats, test_sync_places, test_sync_beside, test_sync_calls, test_web_sync   (sync)
```

Her test `new_account` ile yeni hesaplar açar, `give_plan` ile plan verir, `create_game` ile oyun oluşturur ve sunucuyu `call(method, path, body, cookie=..., extra={headers})` ile çağırır. Bu yardımcılar (`call`, `check`, `new_account`, `sql`, `sql_count`, `main_sql`, `code_mails`, `mail_to`, ...) bu modülün diğer bölümleri olan `harness.py` / `clients.py` dosyalarından gelir. `check(condition, message)` koşul sağlanmazsa çalıştırmayı mesajla birlikte başarısız kılar.

Bir sync testinin akışı:

```
panel: create template + upload world -> save template with worldId -> publish -> open room
player: POST /api/rooms/join -> ticket -> Socket(ticket) -> Player.call("hello")
Player.call("sync.spawn") -> server replies with object number
Player.move(...) -> binary 0x85 packet -> server checks -> snapshots (0x95) go to others
                                        -> or sync.correction event goes back + "cheat" report
```

Fuzzer'lar ayrı çalışır; yalnızca clang ve `ANSEKAI_FUZZ` açıkken çalışır (bkz. `fuzz/CMakeLists.txt`) ve e2e çalıştırıcısında da `fuzz` adıyla anılır (çalıştırıcı bunları yalnızca adları verildiğinde çalıştırır).

## Dosyalar

### `Ansekai/backend/tests/e2e/sync.py` — senkronize nesnelerin testleri (hareketler, hile, sunucu sahipli nesneler, ilgi alanı, SDK)

`worlds` (world dosyaları için), `clients` içinden `Socket` ve wire yardımcılarını içe aktarır. Buradaki her şey canlı odalı bir plan gerektirir (`give_plan(owner, "live")`).

#### `rules(speed, prefab, center, **shape)`
Bir şablonun bir prefab hakkında söylediği, `syncObjects` için: başka bir şey söylenmezse ayakları üstünde duran bir kapsül.

#### `class Player`
Yerel SDK gibi ikili oda biçimini konuşan sahte bir oyun istemcisi. Bir oda biletiyle (ticket) açılan `Socket(None, ticket=ticket)` sarar. `calls` (istek sayacı), `events` (`(name, data)` listesi), `snapshots` (`{object: (position, rotation, velocity)}` listesi), `fulls` (her tam snapshot'taki nesne sayısı) ve `seq` (hareket sayacı) alanlarını tutar. Yalnızca bu dosyadaki testler kullanır.

#### `Player.__init__(self, ticket)`
Soketi açar ve boş listeleri kurar.

#### `Player.send(self, payload)`
Payload ile tek bir ikili çerçeve (frame) gönderir, opcode 2 (binary). Yan etki: ağa yazma.

#### `Player.take(self, payload)`
Bir sunucu paketini ilk baytına göre çözer. `0x92` = olay (event): bir ad ve bir değer okur ve `events` listesine ekler. `0x95` = snapshot: 9. bayt "tam" (1) ya da delta olduğunu söyler; tam olan toplam nesne sayısıyla başlar (`fulls` içine kaydedilir); sonra bir sayı, sonra her nesne için bir numara ve 10 little-endian float (konum 3, dönüş 4, hız 3 = 40 bayt). Tüm payload'ın tüketildiğini kontrol eder ("a snapshot is whole"). Diğer paket türleri yok sayılır.

#### `Player.call(self, kind, data=None)`
Bir çağrı numarası, bir tür ve bir değerle `0x81` istek paketi gönderir, sonra aynı çağrı numaralı `0x91` cevabı gelene kadar çerçeveleri okur. `(status, reply)` döndürür. Yolda gelen diğer türdeki çerçeveler `take` fonksiyonuna verilir, böylece olaylar kaybolmaz. Sınır durum: ikili olmayan çerçeve atlanır; cevap hiç gelmezse soket zaman aşımı (5 sn) hata fırlatır.

#### `Player.move(self, number, epoch, position, moment, rotation=(0,0,0,1), velocity=(0,0,0))`
`0x85` hareket paketini gönderir: nesne numarası, epoch (nesnenin konumunun "sürümü"; sunucu her düzeltme yaptığında artar ve eski epoch'lu hareketler atılır), bir sıra numarası, çift duyarlıklı (double) istemci zamanı `moment` ve 10 float. Cevap beklemez.

#### `Player.listen(self, seconds)`
50 ms soket zaman aşımıyla bir süre çerçeve okur ve paketleri `take` fonksiyonuna verir. Sonunda 5 sn zaman aşımını geri koyar. Zaman aşımları ve OSError bilerek yutulur.

#### `Player.events_named(self, name)`
O ada sahip tüm olayların verisini döndürür.

#### `Player.last_seen(self, number)`
Snapshot'lara geriye doğru bakar ve o nesnenin konumunu döndürür, yoksa `None`.

#### `course()`
Bir world dosyası kurar: üst yüzü y 0'da olan bir zemin, x 5'te x ekseni boyunca bir duvar (yakın yüzü 4.5) ve x -4'ün ötesinde alçak bir basamak (0.2 m). `worlds.world_file` kullanır.

#### `test_sync()`
Ana sync yolunu Alice, Bob ve Carol oyuncularıyla kanıtlar:
- Başta yalnızca oyuncu yetkisi (player authority) kabul edilir (`"server"` için `invalid_authority`).
- Kurallar şablondan gelir: Alice kahramanıyla minicik bir şekil ve 1000 m/s gönderir, yine de şablonunkilerle denetlenir. Sunucunun denetleyemeyeceği listeler (bilinmeyen bir şekil, hızsız, iki kez geçen ya da eksik bir ad, 65 prefab) `invalid_sync_objects`'tir ve şablon eskilerini korur.
- Bir kahraman (hero) oluşturmak (spawn) diğerlerine prefab ve veriyle birlikte `sync.spawned` ile bildirilir.
- Adil bir yürüyüş (4.5 m/s) ne düzeltilir ne raporlanır; Bob konumu snapshot'larda görür.
- Duvar boyunca kaymak ve 0.2 m'lik bir basamağa tırmanmak adildir.
- Duvarın içinden geçen bir hareket (hız tamam, ama yol duvarı kesiyor) eski yerde epoch 1 ile tek bir `sync.correction` olarak döner; şablon kodu bir `cheat` raporu alır (`kind == "wall"`, şüphe 0 ile 1 arasında); Bob onu duvarın ötesinde hiç görmez.
- Eski epoch'lu hareketler atılır; düzeltme bir kez daha gönderilir (UDP push gibi kaybolmuş olabilir); sonraki epoch yeniden hareket eder.
- 20 m'lik bir sıçrama, daha yüksek şüpheli bir `teleport` raporudur; oda günlüğü "cheat:" satırlarını içerir.
- `sync.list` odadaki nesneleri verir; tam snapshot'lar yalnızca başkalarının nesnelerini sayar (Alice kendininkilerden 0 görür).
- `sync.despawn` yalnızca sahibi için çalışır (başkaları için `404 object_not_found`); diğerleri `sync.despawned` duyar; ayrılmak oyuncunun nesnelerini kaldırır; tam snapshot'lar 0 nesneyle devam eder.
- Bir şablonun `kickSuspicion` değeri (0,1) aralığında olmalıdır (0, 1, 1.5, "high" `invalid_kick_suspicion` verir); 0.5 ile iki sıçrama Carol'a bir `room.kicked` olayı ve bir günlük satırı getirir.
- `/api/game/rooms/cheats` panel yolu raporları listeler (şablon, 36 karakterlik oda kimliği, şüphe, `by`, `at`, `kicked`) oyuncu e-postalarıyla; yabancı 404 alır; `read` kapsamlı bir dağıtım anahtarı (deploy key) raporları kimliklerle ama e-posta olmadan alır.
Yan etkiler: hesaplar, bir oyun, bir world, bir şablon, odalar ve soketler oluşturur. Oda saatinin sunucunun duvar saatine eşit olmasını gerektirir (aynı makine).

#### `playground()`
Zemini, dinamik bir `ball` (r 0.5 küre, 3 m yukarıdan başlar) ve x 6'da kinematik bir `door` olan world dosyası. `worlds.world_file_with_objects` kullanır.

#### `test_world_objects()`
Sunucu sahipli nesneleri kanıtlar:
- Bir mesh nesnesi yüklemede reddedilir ("can't move"); aynı anahtarlı iki nesne reddedilir ("key a is the key of another object").
- Şablon kodu nesneleri anahtarla bulur (`world:object("ball")`), topa vurur (`addImpulse`), kapıyı hareket ettirir (`moveTo`), topu sıfırlar ve kenara koyar; dinamik bir nesne kayamaz (`moveTo` `pcall` altında başarısız olur).
- İki nesne de `authority == "server"` ve anahtarlarıyla `sync.spawned` olarak gelir; top düşer ve zeminde durur.
- Kod topu okur; bir vuruş topu yuvarlar; kapı açılır ve kapanır.
- Topa dokunan bir kahraman yetki (authority) alır (sahip ve epoch'lu `sync.authority` olayı); Bob bunu duyar; kod tutanı `ball:owner()` ile görür.
- Topu taşımak çalışır; kapalı bir kapıdan fırlatmak düzeltilir (top kendi şekliyle denetlenir); yaklaşık bir saniye dokunulmayınca sunucu topu geri alır (`owner` null olur).
- Kapalı bir kapıya yürüyen kahraman durdurulur; kapı açıkken kahraman altından geçer.
- Kod Alice'in tuttuğu topu hareket ettirirse, o hemen bırakır ve eski epoch'lu hareketleri yok sayılır.
- Altında hiçbir şey olmadan kaldırılan top havada kalır ve geri getirilir; kod `float` türünde bir `cheat` duyar.
- Havada kahramanın yanına yapıştırılmış bir top yaklaşık iki saniye onundur (1.9 ile 3.2 sn arası kontrol edilir), sonra yaklaşık bir saniye boyunca onu yeniden alamaz.
- Topu zemin boyunca itmek onun kalmasını sağlar; yürürken geriye doğru ayaklarına yapıştırılan top alınır (bir gövde iter ama çekmez).
İç yardımcılar: `panel`, `read`, `tick`, `hero_to`, `gives`, `take_ball` (aşağıya bakın).

`test_world_objects` iç yardımcıları: `panel(path, body)` `/api/game/rooms/<path>` adresine gönderir; `read(path)` bir gerçek zamanlı (realtime) değeri okur (oda kodu sonuçları oraya `ansekai.realtime.set` ile yazar); `tick(seconds)` bir çerçeve dinler; `hero_to(x, speed)` kahramanı kare kare yürütür ve bir düzeltmede durur (yeni epoch'u alır); `gives()` topu Alice'e veren yetki olaylarını listeler; `take_ball()` topu sıfırlar ve bir dokunuş ona topu verene kadar kahramanı ona yürütür, epoch ve zamanı döndürür.

#### `test_interest()`
İlgi yarıçapını (`interestRadius`) kanıtlar: yalnızca bir oyuncunun yakınındakini gönderen bir şablon.
- 0.5 m reddedilir (`invalid_interest_radius`); 20 korunur.
- 25 m arayla duran oyuncular birbirini duymaz, snapshot almaz ve listede girdi görmez.
- Bob yaklaşık 10 m içine yürüdüğünde ikisi de `sync.spawned` duyar; 25 m'ye geri gittiğinde `sync.despawned` gelir ve liste onu kaybeder.
- Hiç nesnesi olmamış bir oyuncu, odanın kodu onun için `ansekai.room.spectate` çağırana kadar ne olaylarda ne listede bir nesne görür; sonra hepsini duyar.
- Bir top hakkındaki yetki olayları yalnızca ona yakın oyunculara gider: uzaktaki Dave, Carol'un topu aldığını hiç duymaz.
İç yardımcılar `player`, `panel`, `enter`, `tick`.

#### `test_sync_cheats()`
Değiştirilmiş bir istemcinin yapamadıkları; saniyede 8 tick'lik, üç oyunculu, kahramanları 6 m/s giden bir odada:
- Her biri yarım saniye iddia eden çok sayıda küçük hareket birlikte geçen zamanın izin verdiğinden uzağa gitmez, ötesindekiler düzeltilir.
- Kahramanı kaldırıp uzakta yeniden yapmak birkaç kez çalışır, sonra `too_soon` olur; son yerinin yakınında her zaman çalışır. Art arda 40 kahraman: en az 20'si `too_many_spawns` alır ve Bob, duymadığı bir nesnenin gittiğini hiç duymaz.
- Alice'ten aynı anda 2000 hello ve leave ile 3000 mesaj: Bob'un mesajı alınır ve cevaplanır, kod 200'den az join ve leave duyar.
- Son yer için iki bilet: ikinci hello 409 `room_full` olur. Yeni bir bilet öncekini geçersiz kılar (401).
- Carol topu tutarken atılır: kahramanı gider, top yeniden sunucunundur, `join` `kicked` der ve üç saniye sonra geri gelir.
- Şablonun anmadığı bir prefab üç kez `unknown_prefab` olur ve odanın logunda bir kez geçer.
- Bob'un istemcisinin saati önce yirmi saniye ileride, sonra doğrudur: kahramanının yürüyüşü hiç düzeltilmez.
- Bir kahramanın yanına bir kahraman, sonra ilki gider, beş saniye boyunca tekrar tekrar: serbest olanların dışında birlikte yürümekten hızlı değildir.
İç yardımcılar `player`, `panel`, `ticket`, `enter`.

#### `test_sync_places()`
Bir oyuncunun nerede nesne yapabileceği; birkaç çağrı iki adımın arasına düşsün diye 8 tick'lik odalarda:
- Serbest yerler kullanılır ve kahraman bir duvarın önünde durur. Duvarın arkasında ikinci bir kahraman ve onun yanında ya da ilk ikisi gittikten sonra yapılan üçüncüsü, hepsi sonraki adımdan önce: üçüncüsü duvarın önünde durur.
- Tam hızda koşan bir kahraman altı saniye boyunca her 0,6 saniyede bir önüne bir sandık atar: hiçbiri reddedilmez ve kahraman hiç düzeltilmez.
- Şablonu hiçbir prefab anmayan bir odada her ad zeminde yürür, 25 m'lik bir sıçrama düzeltilir.
İç yardımcılar `player`, `panel`, `open_room`, `enter`.

#### `test_sync_beside()`
Bir topun hemen yanında oyuna giren misafir: ilgi alanı olmayan bir odada üç kez, 10 m olan bir odada üç kez. Odalar 8 tick'liktir, böylece hello ile kahraman iki adımın arasına düşer ve kahraman ilk adımında topa dokunur: misafir önce topun `sync.spawned` olayını anahtarıyla ve sahipsiz olarak bir kez, ardından kendi kimliğiyle `sync.authority` olayını duyar. Kahraman gidince top sunucuya geri döner.
İç yardımcı `panel`.

#### `test_sync_calls()`
Oda kodunun senkronize nesneleri okuyabildiğini kanıtlar: `ansekai.room.sync.objects(player)`, `.objects()` (hepsi), `.position(player)` (kimse için ya da hiçbir şeyi olmayan oyuncu için nil döndürür), `first.prefab`, `first.owner`, `first.rotation.y` (radyan olarak okunur; çeyrek tur pi/2 verir). Önce boş odayı, sonra Alice oluşturup x boyunca 1.5 m hareket ettikten sonrasını kontrol eder. İç yardımcı `ask()` bir `message` çağrısı gönderir ve bir `room.message` olayı için 2 sn'ye kadar bekler.

#### `test_web_sync()`
Web SDK'sını Node içinde `e2e/sdk_sync.mjs` üzerinden çalıştırır. `node` ya da derlenmiş `SDKs/web/dist/index.js` yoksa atlanır (bir satır yazdırır). Bir duvar world'ü (`worlds.arena(5)`) ve bir top world'ü, iki şablon, iki oda oluşturur, iki oyuncu kaydeder ve betiği temel URL, anahtar, e-postalar ve oda kimlikleriyle çalıştırır; çıkış kodu 0 ve stdout `ok` ile bittiğinde geçer (zaman aşımı 90 sn).

### `Ansekai/backend/tests/e2e/usage.py` — kullanım sayıları ve depolama duvarı

Uzun bir modül listesini (çoğu kullanılmıyor; e2e dosyalarının ortak başlık stili) ve `harness`, `clients`, `wire` modüllerini yıldızlı (star) import ile içe aktarır.

#### `test_usage()`
Oyunların kullandığı şeylerin muhasebesini kanıtlar:
- Bir oyunun kullanımı sahibini gerektirir (yabancı için 404, hesapsız için 401).
- Yeni bir oyun boştur: depolama hep 0, `studio` planı için hesap sınırı 50000000000, canlı sayılar 0 ve `cacheMemoryLimit` 32000000, fatura (plan 49 dolar, harcama yok).
- Boyutlar: oyuncu verisi anahtar artı değeri kaydedildiği gibi sayar (`gold`=123 için 7 bayt, 123456 için 10); bir güncelleme farkı sayar; artırma (increment) ve silme çalışır, silme baytları geri verir.
- Gerçek zamanlı değerler sayılır (`config/v` = toplam 11); hesap tüm oyunları toplar (23); bir oyuncuyu silmek zincirleme siler ve baytları geri verir (13); bir oyun satırını silmek hesap toplamını doğru bırakır (11).
- Plan bir duvardır: `users.storage_bytes` sınıra yakın ayarlandığında daha büyük bir yazma `403 storage_full` verir (veri set, panel set ve increment hep aynı); reddedilen yazma hiçbir şeyi değiştirmez; bir değeri küçültmek, silmek ve aynı boyutta yazmak duvarın üstündeyken bile çalışır; daha büyük hiçbir şey çalışmaz. Sığmayan bir plana geçmek 409 verir.
- Trafik: bir yazma yol artı değer baytlarını sayar; reddedilen yazma (413) hiçbir şeye mal olmaz; bir okuma gönderilen baytları sayar; ıskalama (miss) ve panel okumaları ücretsizdir; bir WebSocket aboneliği döndürdüğünü sayar, ping ücretsizdir; üç dinleyici tarafından duyulan bir yazma üç okuma sayılır.
- Fatura baytları izler (`readDollars = readBytes / 1e9 * readDollarsPerGb`, toplam = okuma + yazma).

#### `test_costs()`
Costs sayfasını (`GET /api/costs`) kanıtlar. Biten bir ayı, bir kısmı günleriyle, tablolara yazar ve her hizmeti fiyatıyla karşılaştırır: günü olmayan kullanım, ayrı sayılmadan önceki loop ve odalar, o ayın planının ödediği ve ödemediği çalıştırmalar, silinen oyunlar, hesabın seçemeyeceği aylar. Sonra bir oyunda gerçekten bir loop ve bir oda çalışır: ikisi ayrı durur, günler ayla, sayfa faturayla aynıyı söyler. Dakikada 60'tan fazla bakış 429 alır.

#### `test_costs_nodes(admin, path)`
Admin ister ve bir node başlatır. Bir hesabın buradaki ve oradaki oyunları tek sayfada durur. Node sadece main'in bu amaçla verdiği bilete cevap verir, durdurulunca bölgesinin adı yazılır ve diğer oyunlar doğru kalır.
- 5.5 sn sonra sayılar `realtime_usage` veritabanı tablosundadır ve iki kez sayılmaz.
Yan etkiler: iç `sql` yardımcısı üzerinden doğrudan `psql` (`subprocess` ile `ADMIN` ve `DATABASE`), `users.storage_bytes` değerini düzenler, bir oyun satırı siler. Kırılgan nokta: sabit 5.5 sn uyku, sayaçların periyodik boşaltılmasını (flush) bekler.

### `Ansekai/backend/tests/e2e/shares.py` — ScyllaDB olmadan birçok sunucudaki kullanım

Hepsi admini ister. Koşuda ScyllaDB varsa `without_scylla` main'i onlar için onsuz, sonra yeniden onunla başlatır. `counted(user, server)`, `overage_use` içinde fiyatı olandır, `seen` main'in gördüğü, `counts` bir sunucunun artık sayılıp sayılmadığı. Bir milyon plugin çalıştırması yirmi senttir; testler `plugin_usage` yazar ve doları bilir.

#### `class Teller`
Testin oynadığı ve testin istediğini bildiren bir üye (`members.py` içindeki `Member`). `row(...)` bir satırı imzalar, başka bir ad ya da anahtarla da; `send(...)` onları bir üye gibi gönderir, `tells(...)` tam bir turdur.

#### `test_use_over_main(admin, path)`
Bir main ve iki node, her birinde oyunu olan bir hesap. 180 milyon çalıştırma tek faturada durur, her sunucu aynı doları söyler ve her birindeki oyun, hepsinin birlikte kullandığı için durdurulur. Bir oyunun bölgeleri main'e ulaşır, sunucusu kapalıyken değiştiyse de, ve oyun silinince kalır. Main'in ya da bir node'un yeniden başlamasından sonra hiçbir şey iki kez sayılmaz. Batıda dolu olan bir plan main'de de doludur; onu aşan bir hesap adminin sayfasında durur ve yine de daha azını kaydedebilir. Main bir süre durur, bu sırada yeniden başlayan bir node hesabı yine durdurur ve o sırada kullanılan ardından gelir. İki sunucu ayrılır, ayları kalır.

#### `test_use_that_waited(admin, path)`
Ödemeler kapalıdır ve bir üye 1.24.0 çalıştırır: uyarı yine gelir. Sonra üç kez altı yüz dolar bekler: ödemeler kapalıyken geleni, admin production'a geçmeden önce sandbox'ta geleni ve şimdiki. Geçirilince yalnızca sonuncunun fiyatı vardır.

#### `test_first_day(admin, path)`
Ödemeler baştan beri çalışır. Bir üye 1.24.0 çalıştırdığını söyler ve bir şey bildirmez: uyarı onu, sürümünü ve güncellemeyi söyler, kurallar onu dışarıda bırakır. Sonra güncellenir ve elli milyon çalıştırmayı parça parça bildirir: bunun hepsi olduğunu söylemeden önce de sonra da sayılmazlar. Üstüne gelen üç milyonun ikisi sayılır. İkinci bir hesabın o ilk turda yüz doları vardır: bekler, geçirilince o da gerisi kadar ücretsizdir.

#### `test_made_up_use(admin, path)`
Bir üyenin anahtarıyla yapabilecekleri. Her kötü satır veritabanını olduğu gibi bırakır. Bir kerede 500 dolar bekler; zaman ve küçük adımlar bunu değiştirmez, ötekiler bunu duymaz ve admin onu atar ya da geçirir: gördüğünden başka bir miktar için verilen karar reddedilir. Her şeyi ne zamana kadar söylediği ne çok eski ne de yarına ait bir an olabilir, ardına bir kerede bütün aylar sığmaz. Atılan ve geri alınan yer açmaz ve kullanım gizlemez: main'deki otuz dolar yirmi dolarlık bir planın üstünde kalır ve gerçek sayıların üstüne gelenin fiyatı vardır. Bir kez daha atılınca sunucu oradan saymaya devam eder. Aynı adla katılan başka bir üye, öncekinin söylediğini kullanamaz. Aynı anda kırk çağrı birer birer cevap alır ve bir kez sayılır. Yalnız kendi hesaplarını duyar.

#### `test_main_out_of_a_copy(admin, path)`
Bir sunucu çıkarılmadan önceki kopyada o sunucu yine üyedir. Main dururken üye, çıkarılmış diye yazılır; bir geri yükleme, öteki sunucuların söyledikleriyle aynısını yapar. İlk andan itibaren duyulmaz, gossip onu geri getirmez ve önceden imzaladıkları yine kontrol edilebilir.

#### `test_back_to_before(admin, path)`
`hand_back`'in SQL'ini `deploy/release.sh` içinden alır ve durmuş bir main'in satırlarında çalıştırır: her şey fiyatıyla adsız satırda durur, ikinci çalıştırma hiçbir şeyi değiştirmez, iki satır sayı sayı birleşir ve şimdiki sunucu oradan devam eder.

#### `test_new_name(admin, path)`
Satırlar, önceki bir sürümün bıraktığı hale getirilir; sonra main başlar, başka bir ad, eski adını ve yeniden öbür adı alır. Elli milyon çalıştırma elli kalır.

### `Ansekai/backend/tests/e2e/jams.py` — game jam'ler

Kendi itch.io'su vardır (`PORT + 46`'da `FakeItch`), içinde bir jam'in sayfası durur. Kapalı olabilir ya da sunucuyu sayfalarından uzak tutabilir.

#### `test_jams(admin, path)`
Admin bir jam oluşturur ve içindeki her yanlış reddedilir. Sonra tek giriş yolu olarak kod, yer sayısı, kapalı jam, yeni kod, çıkarma ve geri alma, değişen limitler, bitişten önceki mail (bir hafta sonu süren jam'de de), limitlerle ardından gelenler arasında duran bir sunucu, kapalı olan ya da sunucuyu sayfalarından uzak tutan bir itch.io ve bitiş. Katılmak bir oyunluk fazladan yer verir: içindeki oyun jam'in limitlerini, diğeri planın verdiğini alır ve üçüncüsü yoktur. Bittikten sonra planda yeri olmayan oyun bekler, hangisinin açık kalacağını sahibi seçer. Limitler loop ve oda sayfalarından okunur ve gerçek loop'larla denenir.

#### `test_jam_places(admin, path)`
Aynı anda, limitleri ayrı üç jam. Bir oyun bir yere girer, doğrudan bir jam'den diğerine ve plana geçer ve hemen bulunduğu yerin limitlerini alır: fazla loop'lar durur. Planda bir oyun fazla bırakacak olan, oyunun adıyla reddedilir ve hiçbir şey değişmez. Bir yere giren kilitli oyun açılır, silinen yeri boş bırakır. Aynı anda açılan sekiz oyun bir yeri bir kez doldurur, aynı anda plana dönen iki oyun orada tek yer bulur.

#### `test_jam_sign_up(admin, path)`
Ön kayıt açıkken: jam'in kodu hesabı hemen açar, e-postayla da Google'la da, ve hesap Join'e basmadan jam'dedir. Kod yoksa, yanlışsa, jam doluysa ya da admin e-postayı reddettiyse hiçbir şey değişmez. Bir kod yer sayısı kadar hesap açar, üç yere aynı anda sekiz kişi kayıt olsa da. Birinin boşalttığı yer bir hesap daha demektir, yeni kod ise hiçbir şey katmaz. Ön kayıt kapalıyken herkes hesap açar, kod da yer oldukça yanında bir yer verir. Zaten hesabı olan yine kendisi katılır.

#### `test_jam_gifts(admin, path)`
Hediyenin her alanı denetlenir. Sonra herkese, jam'de oyunu olanlara, tek kişiye ve jam'in sonunda verilen hediyeler gelir, sonuncusu bitiş değiştikten sonra da. Daha iyi planı olan ve yasaklı bir hesap atlanır, çıkarılan bir şey almaz. Her hediye için bir mail gider, plan için ayrıca gitmez. Başlamamış bir hediye iptal edilir. Bakiye diğerleri gibi harcanır ve gelir olduğu gibi kalır. Test, sunucu verdikten hemen sonra durmuş gibi, bir hediye hakkında yazılanı geri alır: kimse iki kez almaz. Bir trigger tek kişinin hediyesini reddeder, diğerleri kendininkini alır, o da biraz sonra. 120 kişiye bir sayfa yetmez.

#### `test_jam_nodes(admin, path)`
Başka sunucuda bir jam için açılan oyunun limitleri orada ilk andan vardır ve ayarları jam'leri bilir. Başka jam'e geçiş, yer değiştirme ve sahibinin çıkarılması kilitlerle birlikte sunucuya hemen ulaşır. Main ortada yokken limitleri kendisi bitirir ve planın üstündeki loop'lar durur.

### `Ansekai/backend/tests/e2e/plans.py` — adminin planları

`new_plan` veritabanına bir plan yazar, bazı sayıları değişmiş bir Studio kopyası, main de okumak için yeniden başlar.

#### `test_plan_store(admin, path)`
Derlemede sunucunun yanında duran `plan_store_test`'i çalışmanın veritabanında çalıştırır. Derlenmemişse atlanır.

`own_plans` bir teste Planlar sayfasını verir ve testin yaptığı her şeyi kaldırır. `look_again`, SQL ile yapılan bir değişiklikten sonra sunucuya planları ve fiyatları yeniden okutur.

#### `test_plan_page(admin, path)`
`GET /api/admin/plans`'ın gösterdiği, başka herkese kapalı her rota, ve yeni bir planın, sözlerinin, limitlerinin ve fiyatının reddedildiği her kelime. Tek bir kaydetme limitleri, fiyatı ve kodları alır, adı verilmeyen olduğu gibi kalır. Eski bir revision üzerinde, revision'sız ve SQL ile yapılan bir değişiklikten sonra kritik bir iş 409 `plans_changed` alır ve hiçbir şey yapmaz. Aynı revision üzerinde aynı anda altı değişiklik: biri yapılır. Limitler, plan birinde olana kadar değişir. Durdurmak ve silmek, planın kimde olduğuyla.

#### `test_plan_prices(admin, path)`
Paddle'daki haliyle bir kod. Kodlarıyla yapılan bir plan, biri yanlışsa hiç yapılmaz. Yalnızca yeni bir kod sorulur, kaldırılan sorulmaz, Paddle takılıyken de. Bir koda karşı her neden. Bir kod başka bir plana ya da aralığa asla geçmez, silinmiş bir plandan da. Gerçek parada ay, planın söylediği kadar tutar, planın fiyatı da koduyla birlikte tek kaydetmede taşınır, ileri ve geri. Anahtarı olmayan bir ortam.

#### `test_plan_checkouts(admin, path)`
Açık duran bir checkout, planı durdurulduktan ya da fiyatı değiştikten sonra bir gün boyunca düzgün biter, daha sonra bitmez. Beklenen gelir her aboneliğin ödediğini sayar. Hiçbir planda olmayan bir fiyata taşınan abonelik planını korur, böyle bir fiyatla gelen yenisi hiçbir şey vermez, admin ikisini de bir kez duyar. Hiç fiyat kalmayınca webhook, iptal ve kart sayfası sürer, ödemeler açılamaz ve oraya taşınamaz.

#### `test_plan_import(admin, path)`
Main'i bir sunucunun olabileceği her durumla başlatır: fiyat yok, bir kez env dosyasına dönmüş, kendininkiler var, hepsini kaldırmış, satılamayacak satırları olan bir env dosyası, herkes sınırsız, env dosyasında hiçbir şey yok.

#### `test_plan_gate()`
İkinci adımı açık bir sunucu. Her kritik değişikliğin kodlara kadar sözleri, İngilizce ve Türkçe. Paddle'ın ya da sunucunun reddettiği, bir kod gitmeden önce bilinir. Bu arada planlar değiştiyse doğru bir kod hiçbir şey yapmaz. Her değişiklik için bir mail, fiyat, bir limit ve iki ortamın kodları tek kaydetmede değişse de.

#### `test_plans(admin, path)`
`/api/site` ve `/api/admin/state`'in verdiği haliyle üç plan, sonra satılan bir plan ve satılmayan bir plan daha. Bir hesap ikisini de kendi alamaz, daha pahalı planı olan da. Admin verir ve her limit tutar: oyunlar, loop'lar, tick'ler, odalar, bulut kayıtları, önbellek, kendi mail hesapları, mailler giderken de. Maillerde ve `planInfo`'da adı yazar; `planInfo`'da limitleri de vardır, kimsenin satın alamadığı bir planınkiler de. Başvuru yalnızca satılanı alır. Hiçbir tabloda olmayan bir id Solo sayılır ve hiçbir şeyi durdurmaz. Herkes sınırsızken admin planları yine olduğu gibi görür.

#### `test_plans_nodes(admin, path)`
Başka bir sunucudaki oyun: plan hesapla birlikte, aynı sayılarla oradadır ve limitleri tutar. Başka bir plan ve herkes sınırsız da oraya ulaşır. Test, main gibi imzaladığı bir ticket ile bir sunucunun tutamayacağı sayılarda planlar gönderir: 409, hesap olduğu gibi kalır.

#### `test_plans_older_node(admin, path)`
`E2E_OLDER_NODE` ister, planlar tablosundan önceki bir sürümün (1.24.1 ya da daha eski) sunucusu, daha yenisini atlar. Bilmediği bir plan orada Live olur, hiçbir şey durmaz ve hesap teslim edilmemiş sayılır.

### `Ansekai/backend/tests/e2e/office_log.py` — değişiklik kaydı ve bir bağlantının etiketi

Bütün koşunun main'i kaydı tutar, iki saniyede bir kendine bakar ve tablolarını beş saniyede bir karşılaştırır (`environment()`). Böylece sonuncudan önceki her test, kaydın da testidir.

#### `settled(database)`, `undo(*words, answer, database)`, `shell(*words)`
`settled`, her satır numarasını ve her tablo gölgesini alana kadar bekler. `undo`, `ansekai --undo` komutunu root gibi çalıştırır; `answer` yazılan cevaptır.

#### `test_came_from(admin, path)`
Etiket; şifreyle, Google üzerinden ve ön kayıtla. Her türlü çöpten ne etiket ne hata çıkar, hiçbir çerezde yoktur, Google okuyamaz ve ne hesap ne de adminden başka biri görür.

#### `test_log_steps()`
`office_log_test`'i, `ansekai --migrate`'in yaptığı bir veritabanında çalıştırır. `E2E_LOG_SECONDS` rastgele bölümünün süresi (10), `E2E_LOG_SEED` tohumudur. Derlenmemişse atlanır.

#### `test_undo(admin, path)`
Üç hesabı silen bir `DELETE` ve `WHERE`'i unutulmuş bir `UPDATE`, iyi değişiklikler sürerken geri alınır. İkinci kez hiçbir şey yapmaz, evet denmezse hiçbir şey değişmez.

#### `test_undo_shown(admin, path)`
130 hesaplık bir `UPDATE`; üçü aynı dakikada başka bir şey yapmıştır: yalnızca ilk 50 satır ekranda olsa da bu üçü oradadır, diğerleri değişen sütunla sayılır. Sonra herkese verilen bir plan ve o iki saniyede başka bir plan alan biri: aynı sütundur, o satır da ekrandadır. Geri alınınca `plan_history` içinde hatadan bir şey kalmaz. Son olarak birlikte giden 59 docs sayfası ve tek başına giden bir sayfa.

#### `test_undo_harm(admin, path)`
Geri gelmemesi gerekenler, her biri için bir check: oturumlar ve anahtarlar, sahibinin kapattığı hesap, değiştirilmiş şifre, admin işareti, silinmiş oyun, hiç ödenmemiş tahsilat, bakışla evet arasında değişen satır, birinin değiştirdiği kayıt satırı. Kontrol karakterleriyle dolu bir ad terminale ulaşmaz.

#### `test_slow_log(admin, path)`
Bir trigger, kaydın bir adımını bir isteğin veritabanını bekleyebileceğinden uzun uyutur. Bu sırada her hesap değişikliği geçer: sunucunun vazgeçtiği bir bağlantı, bütün thread'lere gitmiş bir veritabanı gibi görünürdü.

#### `test_log_server(admin, path)`
Yedeğinin yaptığı gibi bir main kopyası; sonra üzerinde yazmalar sürerken dört kez öldürülen bir sunucu, sütun silen sonraki bir sürüm, geri dönen eski bir sürüm (`E2E_OLDER_NODE`), `overage_use`'un yazılamayan, adminlerin duyduğu ve `--undo`'nun zamanıyla söylediği bir satırı, yer kalmayan disk, kayıt istenmemesi ve bir node.

#### `test_log_of_the_run()`
Koşunun sonunda: hiçbir an bir şey eksik değildi ve hiçbir satır kaybolmadı.

### `Ansekai/backend/tests/e2e/website.py` — site: kurulum, yönetici tarafı, dokümanlar, durum, ön kayıt, sayılar

Birkaç test bir oturumu paylaşır: `test_setup` `(admin cookie, admin path)` döndürür ve çalıştırıcı bunları diğer testlere verir ("needs admin"). "Admin path", yöneticinin `X-Ansekai-Admin` başlığında göndermesi gereken gizli 16 onaltılık karakterlik bir dizgedir; onsuz yönetici yolları 404 cevaplar (yokmuş gibi görünürler). `X-Ansekai-Client` (ön yüzün bildirdiği ziyaretçi IP'si) ve `X-Ansekai-Frontend` (isteğin ön yüzden geldiğini kanıtlayan bir sır) başlıkları, testler tarafından internetten gelen bir yabancı gibi davranmak için sahte olarak gönderilir.

#### `test_setup()`
İlk çalıştırma kurulumunu kanıtlar:
- Yeni bir sunucu `/api/site` isteğine yerelde `setup: false, local: true` cevaplar; uzaktan bir ziyaretçi yalnızca `{"setup": false, "local": false, "public": false}` öğrenir; oyun API'si bile yabancılar için 404'tür; ön yüz sırrı olmayan yerel bir bağlantı yabancı sayılır.
- `POST /api/setup` yalnızca bu makineden (uzaktan 404) ve yalnızca kurulum koduyla (`SETUP_TOKEN`) çalışır: `/api/site`, `setupToken: true` der, eksik ya da yanlış bir `token`, node için de, 403 `wrong_setup_token` verir. Sonra kullanıcı adını (`invalid_username`), parolayı (`invalid_password`), e-postayı (`invalid_email`), dili (`de` için 400) ve `unlimited` değerinin boolean olduğunu kontrol eder.
- İyi bir kurulum 201 döndürür, yönetici kullanıcıyı (`isAdmin`), 16 onaltılık bir `adminPath` ve bir oturum çerezi oluşturur. Yalnızca bir kez çalışır (sonrasında 404).
- Yöneticinin e-postası ancak postalanan kod geri geldikten sonra saklanır: yanlış kodla `/api/account/email/code` `wrong_code` verir, doğrusu saklar, yeniden kullanmak `code_expired` verir. O zamana kadar `/api/admin/payments` üretime geçmeyi reddeder (`admin_email_required`).
`(admin, path)` döndürür. İç yardımcılar `site`, `setup`, `me`, `payments`, `email_code`.

#### `test_site(admin, path)`
En büyük website testi. Kanıtlar:
- Ayarlar: site kapanır (`public: False`) ve sonra açılır. Kötü ayarlar 400 verir (`language="xx"`); yalnızca yönetici değiştirir (kullanıcı için 404).
- E-posta değişikliği: başka bir hesaba ait adres, boş bir adres gibi 202 cevaplar, sahip bir `account_exists` postası alır ve kod almaz; bir kod yalnızca isteyen hesap için çalışır; kötü bir e-posta 400'dür; oturumsuzluk 401'dir; yönetici `new@ansekai.test` adresine geçer.
- Ödemeler: `/api/admin/payments` ortamı, denemeleri (trials) ve bayrakları gösterir; bilinmeyen ortam 400 verir; üretime geçmek `payments_changed` postalar; bir sandbox aboneliği üretimde plan vermez ve sandbox'ta geri verir; ödemeler kapatılabilir (`enabled` boolean olmalıdır), ödeme `note` alanı en fazla 500 karakterlik metindir ve `/api/billing` içinde görünür; kapalıyken `/api/billing/offers` `{"enabled": false}` gösterir.
- Plan istekleri (`/api/plan-requests`, `/api/admin/plan-requests`, `/decide`): varsayılan olarak kapalı; yönetici `requests` ayarını açtığında bir hesap tür, ad, şirket (şirket için gerekli), plan (yalnızca ücretli), amaç ile ister; beklerken yeniden istemek onu değiştirir; yöneticiye bir kez posta gider (`plan_requested`); yalnızca yönetici karar verir; onaylamak ay sayısını gerektirir ve seçilen planı verir; karara bağlanmış istek karar halinde kalır (409); zaten sahip olunan ya da daha düşük bir plan `invalid_plan` verir; bir ret isteyene posta gönderir.
- Özel site: panel ve giriş internetten 404'tür, oyun API'si yine de oyunculara ulaşır.
- Yönetici tarafı her şey doğru olmadıkça gizlidir: yol, oturum, yönetici olmak ve internetten gelmemek.
- Açık kaynak "unlimited": `unlimited=True` her sınırı kaldırır (plan `unlimited`, `gameLimit` None, plan değişikliğinde `plans_off`, daha çok oyuna izin, kimse hediye olarak unlimited alamaz). Kapatmak ücretsiz planın üstündeki oyunları kilitler (`lockedGames`).
- Hediyeler (`/api/admin/users/gift`): plan ve 1 ile 120 arası ay gerektirir; hesabın sahip olduğu ya da üstünde olduğu bir plan 409 verir; aynı plan yeniden verilirse uzatır; `/api/admin/users/plan` artık yoktur (404); `cancel-plan` bir planı bitirir, ücretsiz planın üstündeki oyunları kilitler (en eskisi kalır), ücretsiz hesap için 409.
- Kilitli oyunlar: değişiklikler 423 verir, silme yine çalışır, `/api/games/keep` sahibin hangi oyunun açık kalacağını seçmesini sağlar (zaten açıksa 404).
- Giriş / kayıt kapatılabilir (`login_disabled`, `signup_disabled`); yönetici her zaman adıyla giriş yapabilir.
- Açılış sayfası içeriği (`/api/admin/content`) kaydedilir ve `/api/site` içinde sunulur; çok büyük olan reddedilir (413 ya da 431); yolu yalnızca yönetici öğrenir.
- Kurulum sonradan değiştirilebilir (`/api/admin/setup`): bölge (düz ad, `invalid_region`), sunucu adı (`invalid_name`), dil, public, açılış sayfası. Sunucunun oyunları yeni bölgeyi ve yeni adı izler. Sonunda her şey geri ayarlanır.
`(admin, path)` döndürür.

#### `test_docs(admin, path)`
Doküman sistemini kanıtlar:
- İlk herkese açık doküman seti (introduction, getting-started, ai-assistants, how-it-works, artı rooms, player-data, errors); sunucu işletenler için sayfalar (admin-side, writing-docs, installing, configuration, cluster) yalnızca yöneticinin listeleyebildiği taslaklardır.
- Herkese açık sayfa okuma (`/api/docs/page?slug=rooms`, bölüm "Server code"); bilinmeyen slug 404.
- Yalnızca yönetici yazar: yabancı ve eksik yol 404 verir. Slug kuralları ("Bad Slug" ve "a--b" için `invalid_slug`), `invalid_title`, `slug_taken`.
- Oluşturma (201), yeni doküman bölümünün sonuna `# Title\n\n` gövdeli taslak olarak gider; yayınlayarak kaydet; kaydedilen slug da benzersizdir; 125000 karakteri aşan gövde 413 verir, 100000 sığar; yukarı/aşağı taşıma (başka yön 400); bir kez silme (ikincisi 404).
- `docsUrl` ayarı: bir web URL'si olmalıdır (kötüler ve metin olmayanlar 400), en fazla 300 karakter, belirtilmezse korunur, boş olması gizler.

#### `test_status(admin, path)`
Durum sayfasını ve olayları (incident) kanıtlar:
- `/api/site/status` 90 günü ve `operational` değerini gösterir. Main bölgesini her dakika sayar (testlerde bir saniye); bugünün `checked` değeri artar.
- Kontrollerdeki bir boşluk (test `status_checked_at` değerini 10 sn öncesine ayarlar) `stopped` nedenli, bitmiş, kapalı dakika olarak sayılan bir olay olur.
- Yönetici olay yazar (`/api/admin/incidents/save`): türler outage/maintenance/notice (`invalid_kind`), `title_and_start`, `invalid_time`, en fazla 120 karakterlik başlık (`too_long`); açık bir outage `operational` değerini false yapar; sözcükleri düzenleme; `close`; planlı bakım (maintenance) operational bırakır; `delete` bir kez.
- Gizli olaylar gösterilmez ve sayılmaz; yeniden gösterilince sayılır.
- "Açıklanmamış" kapalı dakikalar (test `Moon` bölgesi için `status_days` içine ekler) yöneticiye listelenir ve `clear-day` ile temizlenebilir (kötü gün 400, yalnızca yönetici, bir kez).
- Heartbeat URL ayarı: bir web URL'si olmalıdır (`ftp://` 400), `/api/site` içinde gizli, yöneticiye gösterilir ve main onu her dakika çağırır (test, sahte sunucunun `heartbeats` listesinde `token=secret` bekler).
Yardımcı `wait_for(condition, what, seconds=6)` her 0.2 sn'de yoklar (poll) ve mesajla başarısız olur.

#### `test_pre_registration(admin, path)`
Kayıtlar için bekleme listesini kanıtlar:
- Varsayılan olarak kapalı; ayar boolean olmalıdır; belirtilmeyen ayar kalır.
- Açık: kayıt, bekleyen `preRegistration` ile 202 cevaplar ve çerez koymaz; yeniden istemek yalnızca günceller; `pre_registered` postası gider; form normal kayıt gibi kontrol edilir; giriş `pre_registration_pending` der (yanlış parola hiçbir şey öğretmez, `invalid_credentials`); var olan hesap boş bir adres gibi cevap alır.
- Yönetici yolları `/api/admin/pre-registrations` ve `/decide` yönetici yolunu gerektirir; sayılar ve liste çalışır; karar approve ya da reject olmalıdır (400), bilinmeyen kimlik 404.
- Onaylamak, formdaki parolayla hesabı oluşturur ve `pre_approved` postalar; approved durumuna geçer; onaylanmış biri reddedilemez (`already_approved`). Reddetmek `pre_rejected` postalar, yeni bir isteği engeller (`pre_registration_rejected`), ama yönetici fikrini değiştirebilir.
- Yönetici bir plan hediye eder (posta `plan_changed`) ve bir hesabı askıya alır/bırakır (nedenle birlikte `account_held`, `account_released` postaları).
- Yeniden kapalıyken kayıt hemen bir çerezle hesap oluşturur (201).

#### `test_numbers(admin, path)`
Açılış sayfasındaki sayılar şeridini (`/api/site/numbers`) kanıtlar: main her dakika sayar (testlerde bir saniye); `games` hazır ve silinmemiş oyunların sayısına eşittir, `matches` bir tamsayıdır, `uptime` (0,1] aralığındadır; bağlı bir istemci `online` değerini artırır ve ayrılmak düşürür; `rooms` içine eklenen bir oda 25 saatten eski olana kadar bir maç sayılır; yönetici oyunları `/api/admin/games` adresinde yalnızca yönetici yolunda listeler; `/api/network/numbers` dışarıdakiler için 404'tür; test sonunda kendi oyununu siler.

#### `test_hero(admin, path)`
Landing başlığının arkasındaki sahneleri kanıtlar (`/api/admin/hero`, `/api/admin/hero/upload`, `/api/site/hero`):
- Yalnız admin girer: başka bir hesap, yolsuz bir istek ve giriş yapmamış biri 404, başka bir sitenin sayfası 403 alır.
- Video ya da resim olmayan şey, kendine ne derse desin ilk baytlarından reddedilir; çok büyük dosyalar da (413). Hiçbiri `hero_files`'ta satır bırakmaz.
- Bir sahnenin her alanı kontrol edilir: id, sözler, gökyüzü, odak, metinler ve dosyalar. Hiçbir sahne iki kez olmaz, en çok yirmi, biri gösterilir, sıra `turn` ya da `random`'dır.
- Ziyaretçi yalnız gösterilen sahneleri, admin hepsini alır. Bir dosya ancak kaydedilmiş bir sahnede olunca açılır.
- Videonun tamamı, `Range` ile bir parçası (206 ve 416), etag'iyle 304 ve tarayıcının onu başka bir şey olarak açmamasını sağlayan başlıklar.
- Açık olmayan bir sitede bir yabancı ne sahneleri ne dosyalarını alır.
- Hiçbir sahnenin taşımadığı bir dosya gider; yeni getirilen bir dosya sonraki kayıt için kalır ve bir gün sonra gider.

### `Ansekai/backend/tests/e2e/wire.py` — odaların ikili biçimi ve QUIC varint'leri, bir istemcinin yazdığı gibi

Bir test değildir. Testlerin `from wire import *` ile içe aktardığı bir yardımcıdır (burada `sync.py` ve `usage.py`, ayrıca başka dosyaların yanı sıra `rooms.py`). Üstteki uzun import bloğu diğer e2e dosyalarıyla ortak şablon koddur; gerçekten yalnızca `struct` gerekir.

#### `class WireVector`
Üç float `(x, y, z)` tutar. Bir değeri onunla sarmak, `wire_value` fonksiyonunun map yerine vektör etiketini yazmasını sağlar.

#### `wire_varint(number)`
İşaretsiz bir varint yazar: bayt başına 7 bit, düşük bitler önce, üst bit "devamı var" demektir. Bayt döndürür.

#### `wire_text(text)`
Önünde varint uzunluk olan UTF-8 metin yazar.

#### `wire_value(value)`
Bir değeri bir etiket baytıyla yazar: `0` null, `1` false, `2` true, `3` tamsayı (zigzag varint: negatif sayılar tek olur), `4` double (8 bayt little-endian), `5` metin, `6` liste (sayı, öğeler), `7` map (sayı, sonra anahtar metni ve değer), `8` vektör (üç float32). Kontrol sırası önemlidir: `True`/`False` `int`'ten önce gelir, çünkü Python'da bool bir int'tir. Önceki durumlara uymayan her şey map olarak ele alınır.

#### `wire_read_varint(data, index)`
Bir varint okur; `(number, next_index)` döndürür. Uzunluk sınırı yoktur (düşmanca bir sunucu yalnızca verinin bittiği yere kadar döngüye sokabilir; sonra IndexError).

#### `wire_read_text(data, index)`
Uzunluk önekli bir metin okur; `(text, next_index)` döndürür.

#### `wire_read(data, index)`
Etiketli bir değer okur, `wire_value` fonksiyonunun tersi; 0 ile 2 arası etiketler None/False/True verir, `3` zigzag çözer, `4` double, `5` metin, `8` vektör `{"x","y","z"}` olarak, `6` liste ve diğer her şey map.

#### `wire_quic_varint(data, index)`
QUIC değişken uzunluklu tamsayısını okur: ilk baytın üst 2 biti uzunluğu verir (1, 2, 4 ya da 8 bayt), geri kalanlar big-endian değer bitleridir. `(value, next_index)` döndürür.

#### `wire_quic_varint_bytes(value)`
Bir QUIC varint yazar, yalnızca 2^30 altındaki değerler için: 0x40 altında 1 bayt, 0x4000 altında 2 bayt, aksi halde `0x80000000` önekiyle 4 bayt. Daha büyük değerler desteklenmez (yanlış yazılırlar; belirsiz: hiçbir kontrol yok).

### `Ansekai/backend/tests/e2e/worlds.py` — world dosyaları, yüklemeler, sürümler ve world'lü odalar

#### `world_file(bodies, data=b"", source=None, magic=b"AWLD", form=1, json_size=None)`
Dışa aktarıcılar (exporter) gibi bir world dosyasının baytlarını kurar: 4 baytlık magic, iki little-endian uint32 (biçim ve JSON boyutu), `{"bodies": ..., "source": ...}` JSON'u, 4'ün katına dolgu (padding), sonra ikili `data`. `magic`, `form`, `json_size` parametreleri testlerin bozuk dosya yapmasını sağlar. Varsayılan source `{"engine": "unity", "scene": "Test"}`. Hemen hemen her world testi ve `sync.py` tarafından kullanılır.

#### `world_file_with_objects(bodies, objects, data=b"")`
`world_file` gibi ama ayrıca bir `objects` listesi (hareket eden şeyler; anahtarlar, hareket, kütle...) yazar ve source engine'i "godot" olur. Magic ve biçim sabittir.

#### `upload_raw(cookie, game_id, file, name)`
`/api/worlds/ticket` adresinden bir yükleme bileti ister, sonra dosyayı engine godot ile `/api/worlds/upload` adresine gönderir. Retler için bile `(status, json)` döndürür (HTTPError yakalanır ve JSON'u okunur).

#### `floats(*values)` / `uints(*values)`
Sayıları ikili veri bloğu için little-endian float32 / uint32 bayt olarak paketler.

#### `every_shape()`
`(bodies, data)` döndürür: yedi gövde, her şekilden bir tane (box, sphere, capsule, cylinder, convex hull, mesh, heightfield) ve hull noktalarını, mesh köşelerini (vertex) ve indekslerini ve 4x4 yükseklik ızgarasını tutan veri bloğu; ofsetler hesaplanır.

#### `watch_trash()`
`storage_trash` üzerine, oraya vadesi hemen gelmiş olarak giren her nesneyi `e2e_trashed` tablosuna yazan bir trigger koyar. Sunucunun süpürmesi böyle bir nesneyi bir an sonra, belki test çöpe bakmadan önce alır.

#### `unwatch_trash()`
Trigger'ı, fonksiyonunu ve tabloyu kaldırır.

#### `trashed(prefix)`
`watch_trash()`'ten beri önekin altındaki kaç farklı nesnenin çöpe girdiği, dize olarak.

#### `swept(prefix)`
Önekin altında `storage_trash`'te hiçbir nesne kalmayana, yani süpürme onu Kura'dan alana kadar 30 sn'ye kadar bekler. Hiçbiri kalmadıysa True.

#### `test_worlds()`
World depolamasını ve yüklemeyi kanıtlar:
- Başta boş liste; sınır `worlds` 20'dir; yalnızca sahibi onları görür. Panelde bir world oluşturmak (`engine == "panel"`, kilitli değil, sürüm 0); adlar benzersizdir (`name_taken`); kötü adlar (boş, baştaki boşluk, eğik çizgi, 65 karakter, `<script>`) `invalid_name` verir; yabancılar 404 alır.
- Yükleme bileti: `url` tek sunucuda boştur, `maxSize` 32 MB'tır; yalnızca sahibi (aksi halde 401/404); bilet yalnızca yüklemeyi açar, panel yollarını açmaz.
- `invalid_world` ile retler: yanlış magic, biçim 2, dosyadan uzun JSON ("cut off"), NaN, sonlu olmayan veri, çok uzak konum, birim olmayan bir kuaterniyon (quaternion), yarıçap 0, bilinmeyen şekil, köşeleri aşan mesh indeksi, veri dışında ya da hizası bozuk parçalar, yanlış sayılı heightfield, 16384'ten fazla gövde ve şekil oluşturmayan bir hull (mesaj `bodies[0] (Flat)` adını verir). Reddedilen dosya hiç bayt ve `storage_trash` satırı bırakmaz.
- Toplamlar: hepsi aynı küçük veriyi adlandıran 2000 heightfield, 2000 mesh ya da 5000 hull reddedilir ("more samples than", "more vertices than", "more points than"), heightfield'lar 5 saniye içinde.
- 32 MB'ı aşan bir dosya, gövde okunmadan başından reddedilir (`413 world_too_large`) (ham bir soket yalnızca büyük bir `Content-Length` ile başlıkları gönderir).
- Yanlış bilet `401 invalid_ticket` verir; engine unity/godot olmalıdır (`invalid_engine`); bir dışa aktarım hiçbir zaman bir panel world'ünün üzerine yazmaz (`world_of_the_panel`).
- Panel kendi world'ünü sonraki sürümler olarak kaydedebilir (`/api/game/worlds/save`, dosya base64 olarak); bozuk dosya sürüm olmaz; bir şekilde eksik alanlar çökme değil `invalid_world` verir; şekil türü olmayan nesneler de öyle; yabancılar 404 alır.
- Her şekille dışa aktarım: sürüm 1, `locked` true, 7 gövde, 2 üçgen, boyut baytlara eşit; aynı baytlar yeniden gönderilirse 200 `unchanged` verir; panel bir dışa aktarımın üzerine kaydedemez (`world_locked`); değişmiş bir sahne sürüm 2 olur; sürüm listesi en yeniyi önce ve source ile gösterir; her sürümün dosyası bayt bayt aynıdır; bilinmeyen sürüm 404.
- Yazma kapsamlı bir dağıtım anahtarı bilet alır ve yükleyebilir; salt okunur anahtar bilet alamaz (401) ama world'leri listeleyebilir.
- Durdurulmuş oyunlar: kilitli bir oyun bilet alamaz (`game_locked`), eski bir biletle world (423) ve panelden dosya almaz; askıdaki bir hesabın oyunu `until` ile `account_suspended` verir.
- Saatte 120 yükleme: tek biletle gönderilen 121 bozuk dosyanın sonuncusu 429'dur.
- Yeniden adlandırma (`name_taken` mümkün), silme (yalnızca sahibi) ve world'ün iki dosyası da vadesi hemen gelmiş olarak `storage_trash`'e girer, süpürme (sweep) onları alır. Sunucunun süpürmesi onları test bakmadan önce alabilir; bu yüzden `watch_trash()` `storage_trash` üzerine, vadesi gelen her nesneyi `e2e_trashed` tablosuna yazan bir trigger koyar. `trashed(prefix)` onları sayar, `swept(prefix)` çöpte hiçbiri kalmayana kadar 30 sn'ye kadar bekler. `unwatch_trash()` trigger'ı kaldırır.
İç yardımcılar `panel`, `ticket`, `upload`, `worlds`, `refused`, `save`, `file`.

#### `upload_world(cookie, game_id, file, name)`
Test yardımcısı: bir bilet alır ve engine unity ile yükler; JSON'u döndürür (HTTP hatasında hata fırlatır). `sync.py` tarafından kullanılır.

#### `arena(wall_x)`
Bir zemini (üst yüzü y 0'da) ve `wall_x` konumunda x ekseni boyunca bir duvarı olan world dosyası; yakın yüz duvardan yarım metre öncedir. `test_room_worlds` ve `sync.test_web_sync` tarafından kullanılır.

#### `test_room_worlds()`
Şablonları ve world'leri birlikte kanıtlar:
- Oda kodu `ansekai.room.world` değerini okuyan (world olmadan nil; world ile, aşağı raycast zemin 0'ı, duvara bir kapsül atışı (capsule cast) x 4.5'i, serbest bir yol nil verir) ve odayı sonuçla kapatan bir şablon. Yardımcı `played(template)` bir oda açar ve `rooms.result` değerini veritabanından okur (5 sn'ye kadar).
- World'süz şablonun `room.world` değeri yoktur. Başka bir oyunun world'ü ya da world olmayan bir şey `world_not_found` verir; sürümü olmayan bir panel world'ü yayınlanamaz (`world_empty`); `worldId: null` onu kaldırır.
- Taslak world'ü ve `liveVersion` değerini adlandırır; yayınlamak sürüm 1'i korur. Yeni bir dışa aktarım (duvar 8'de) şablon yeniden yayınlanana kadar odaları kımıldatmaz (yeni odalar hâlâ 4.5 görür, yayınladıktan sonra 7.5).
- Bir world sayfası onu kullanan şablonları listeler; kullanımdayken silmek şablon adlarıyla `409 world_in_use` verir.
- Başka bir world'e geçtikten sonra ilki silinebilir; world'ü gitmiş bir şablon sürümüne geri dönmek `world_gone` verir; world'süz bir sürüm çalışır.
- Temizleme (purge): bir oyunu silmek ve `deleted_at` değerini 61 gün yaşlandırmak, temizleme işinin `purged_at` ayarlamasına, `worlds`, `world_versions`, `cheat_logs`, içerik (`content_bytes` 0 olur) ve deploy anahtarı kayıtlarını kaldırmasına yol açar; dosyalar `storage_trash`'e girer (`watch_trash()` ile görülür) ve süpürme onları alır. Test her biri için 30 sn'ye kadar bekler. Sonra PostgreSQL'e `game_id` taşıyan her tabloyu sorar: kullanım tabloları (`kept`) dışında hiçbirinde oyunun satırı kalmış olamaz ve her birinin adı `games.cpp` içinde geçmelidir; böylece yeni bir tablo unutulamaz.

### `Ansekai/backend/tests/fuzz/CMakeLists.txt` — fuzzer'lar nasıl derlenir

Yalnızca clang ve `ANSEKAI_FUZZ` açıkken kullanılır. Yorumlar komutları gösterir. `ansekai_add_fuzzer(name)` CMake fonksiyonunu tanımlar: `name.cpp` dosyasından bir çalıştırılabilir, `ansekai_core` ile bağlı, uyarılar açık, `-fsanitize=fuzzer` ile bağlı. `http_request_fuzz`, `websocket_fuzz`, `wire_fuzz`, `physics_fuzz`, `luau_fuzz`, `world_fuzz`, `picture_fuzz` hedeflerini üretir. Yorum `luau.dict` ve `world.dict` sözlüklerinden ve bir `seeds/world` tohum klasöründen söz eder; sözlükler ve tohum klasörleri fuzzer'ların yanında bulunur (içerikleri burada ele alınmaz).

### `Ansekai/backend/tests/fuzz/check.hpp` — `FUZZ_CHECK` makrosu

#### `FUZZ_CHECK(condition)`
Koşul yanlışsa dosyayı, satırı ve koşul metnini stderr'e yazar ve `std::abort()` çağırır. Neden `assert` değil: release derlemelerinde de açık kalır. libFuzzer abort'a neden olan girdiyi kaydeder. Her fuzzer'da ve `machine.hpp` içinde kullanılır.

### `Ansekai/backend/tests/fuzz/http_request_fuzz.cpp` — HTTP istek ayrıştırıcısını fuzz eder

Anonim isim alanında (anonymous namespace) yardımcılar ve giriş noktası.

#### `inside(data, part)`
`part` görünümü (view) boşsa ya da tamamen `data` baytlarının içinde yer alıyorsa true.

#### `check_views(data, request)`
Yöntem (method), yol, sorgu, gövde ve her başlık adı ve değerinin girdinin içini gösterdiğini `FUZZ_CHECK` ile kontrol eder (kopyalama yok, sarkan işaretçi yok).

#### `use(request)`
Yolların çağırdığını, bir istemcinin denetlediği adlarla çağırır: `header`, birkaç ad için `cookie`, `query_value`, `header("Content-Length")`, `keep_alive`. Sonuçlar yok sayılır; amaç ASan'ın hiç kötü okuma görmemesidir.

#### `LLVMFuzzerTestOneInput(bytes, size)`
Girdiyi tam boyutunda bir `std::string` içine kopyalar (böylece sonun ötesine okuma yakalanır). `ansekai::http::parse_request` çalıştırır; `consumed <= size` kontrol eder; `ParseStatus::Done` durumunda `consumed > 0`, görünümleri ve `use` fonksiyonunu kontrol eder. Sonra `parse_head` çalıştırır (yalnızca baş kısım, akış (streaming) yollarının okuduğu gibi bir gövde boyutuyla) aynı kontrollerle. İkisi de Done ise baş kısım tüm istekle uyuşmalıdır (yöntem, yol, sorgu, başlık sayısı ve `head.consumed + body.size == whole.consumed`). 0 döndürür.

### `Ansekai/backend/tests/fuzz/luau_fuzz.cpp` — Luau kum havuzunu herhangi bir kodla fuzz eder

#### `LLVMFuzzerTestOneInput(data, size)`
4096 baytı aşan girdileri yok sayar. Baytları Luau kodu olarak ele alır ve `fuzz::run_loop` üzerinden iki-bir-arada çalıştırır: bir kez üst düzeyde ve bir kez `ansekai.tick(function(ctx, seconds) ... end)` içinde, 1/60 sn'lik 3 tick için. Söz: kod sunucuyu çökertmemeli, kum havuzundan kaçmamalı ya da zaman ve bellek sınırlarını aşmamalıdır. `-dict=tests/fuzz/luau.dict` ve tohumları kullanır.

### `Ansekai/backend/tests/fuzz/machine.hpp` — kod fuzzer'larının ortak döngü çalıştırıcısı

#### `fuzz::run_loop(source, ticks, seconds)`
Kaynağı bir oyun döngü makinesi (loop machine) gibi çalıştırır. Adımlar:
1. İlk kullanımda `ansekai::db::configure` veritabanını 1 sn zaman aşımıyla var olmayan bir sokete yönlendirir; böylece `ansekai.data` çağrıları, reddeden bir veritabanı gibi hemen başarısız olur (kod bir hata görür). Hiçbir şey gerçek bir veritabanına ulaşmaz.
2. `ansekai::plugins::compile(source)`; derleme hatası döndürür (`FUZZ_PRINT` ayarlıysa yazdırılır).
3. Bir `GameAccess` (tümü sıfır oyun kimliği, modül `"plugins"`) ve bir `LoopMachine` kurar; yükleme hatası döndürür.
4. `ticks` kadar tick çalıştırır: ilki için `start` aşaması, sonrasında `tick`; tick başına `seconds`, hız 60, bütçe 50 ms.
5. Her adımdan sonra: `FUZZ_CHECK(machine.memory() <= 17 MiB)` (makine sınırı kod ne yaparsa yapsın tutar) ve `FUZZ_CHECK(!result.code.starts_with("fuzz-"))` (Luau kodunun içinde verilen bir söz, örneğin `ansekai.fail("fuzz-physics-not-finite")`, bozuldu). `OutOfMemory` sonucu çalıştırmayı durdurur.
`luau_fuzz.cpp` ve `physics_fuzz.cpp` tarafından çağrılır.

### `Ansekai/backend/tests/fuzz/physics_fuzz.cpp` — oyun kodunun fizik API'sini fuzz eder

Girdi baytlarından bir Luau programı yazar ve çalıştırır. Anonim isim alanı yardımcıları:

#### `class Bytes`
Girdiyi bayt bayt okur. `empty()` sonda true olur; `next()` sonraki baytı ya da sonun ötesinde 0 döndürür (böylece üreticiler asla başarısız olmaz).

#### `number(bytes)`
Bir Luau sayı ifadesi seçer: 19 sabit kötü değerden biri (0, -0, 1e-300, 1e300, 3.4e38, 2^53+1...), `(0/0)`, `math.huge`, `(-math.huge)`, 4 bayttan herhangi bir float (NaN ve sonsuzluk Luau ifadelerine eşlenir) ya da küçük bir tamsayı.

#### `vec(bytes)`
Kodun yazabileceği biçimde bir vektör seçer: 2'li liste, bir `{x,y,z}` map'i, içinde bir dizge olan liste, çıplak bir sayı ya da `vector.create(...)`.

#### `motion(bytes)`, `flag(bytes)`
Bir hareket dizgesi (`static`, `dynamic`, `kinematic`, geçersiz biri, nil ya da bir sayı) ve `true`/`false` seçerler.

#### `options(bytes)`
Bir gövde seçenek tablosu kurar: bir maske baytı `size, position, rotation, velocity, spin, radius, height, length` değerlerinden hangilerinin olacağını seçer, ikinci bir bayt `motion`, `mass`, `friction` ve `restitution` ile `sensor`, `bullet`, `fixedRotation` ekleyebilir.

#### `world(bytes)`, `body(bytes)`
Üretilen programdaki world'ler ve gövdeler için tablolar olan `W[1..6]` ve `B[1..16]` referanslarını verir.

#### `call(bytes)`
22 API çağrısından birini seçer: 3B ya da 2B world yapmak (`ansekai.physics.world`, `ansekai.physics2d.world`), `addBox/addSphere/addCapsule/addCircle`, `step`, `raycast`, `contacts`, `body(id)`, `bodyCount`, `setPosition/Rotation/Angle/Velocity/Spin`, `addForce/addImpulse`, `moveTo`, `remove`, her getter'ın okunması (kaldırılmış bir gövde kullanarak da) ya da referansları bırakıp `collectgarbage()` çağırmak.

#### `LLVMFuzzerTestOneInput(data, size)`
Her biri `try(function() ... end)` içine sarılmış (bir `pcall`, yani hata yalnızca API'nin cevabıdır ve sonraki çağrı devam eder) en fazla 64 çağrı üretir. Her üçüncü çağrı tick başına bölüme gider, diğerleri en üste. Program, tick başına çağrıları çalıştıran, tüm world'leri tick saniyesiyle ilerleten ve sonra bir sözü kontrol eden bir `ansekai.tick(...)` ile biter: geçerli bir gövdenin her konumu, hızı ve dönüşü sonlu olmalı, aksi halde `ansekai.fail("fuzz-physics-not-finite")`. (Yorumdaki neden: konumdaki bir NaN odadaki her oyuncuya yayılırdı.) `FUZZ_PRINT` ortam değişkenini ayarlamak üretilen kaynağı yazdırır. `fuzz::run_loop(source, 4, 1.0/60)` çalıştırır.

### `Ansekai/backend/tests/fuzz/picture_fuzz.cpp` — maillerin resimlerini fuzz eder

Bir geliştirici, bir mail için herhangi bir dosyayı resim olarak yükleyebilir; bu yüzden PNG okuyucusu var olan her bayta dayanmalıdır.

#### `number(value)`, `chunk(name, data)`, `packed(lines)`
Dört baytlık bir sayı, doğru toplamıyla bir PNG parçası ve zlib ile sıkıştırılmış satırlar.

#### `file_of(input)`
Gerisinin ne olduğunu ilk bayta göre seçer: bütün bir dosya, toplamlarını burada alan parçaları ya da bir kenarı en çok 40 nokta olan küçük bir resmin başı ve satırları. Böylece fuzzer, rastgele baytların çoğunun takıldığı toplamları ve zlib'i geçer.

#### `LLVMFuzzerTestOneInput(data, size)`
Dosyayı `clean_png`'ye ve `read_png`'ye verir. Sözler: `clean_png`'nin tuttuğu şeyin bir kenarı en çok 1200 noktadır. `read_png`'nin aldığı bir resmin tam olarak kenarlarının söylediği kadar noktası vardır, `write_png`'den sonra aynı şekilde geri okunur ve `cut_to` en az bir noktası ve doğru sayıda baytı olan bir resim verir. Girdinin ilk baytları (`kMaxQrText`) aynı zamanda bir QR kodun metnidir. Aynı zamanda resim olan kısa bir girdide resim, o koda logosu olarak çizilir ve sonuç aynı şekilde geri okunur. Sözlük ve tohum yoktur: `file_of` iyi başları kendisi yazar.

### `Ansekai/backend/tests/fuzz/websocket_fuzz.cpp` — WebSocket çerçeve okuyucusunu fuzz eder

#### `LLVMFuzzerTestOneInput(bytes, size)`
Girdiyi kopyalar; `Done` olmayan bir `FrameStatus` gelene kadar `ansekai::http::read_frame` çağıran bir döngü çalıştırır. Her çerçeve için kontrol eder: `0 < consumed <= data.size()`; payload en fazla `kMaxSocketMessage`; payload tüketilenden küçük; kontrol çerçeveleri (Close, Ping, Pong) en fazla 125 bayt olmalı ve asla bölünmemelidir (`last`). Sonra `make_frame(opcode, payload)` (sunucunun maskesiz çerçevesi) en az payload + 2 bayt uzunlukta olmalı ve payload ile bitmelidir. Tüketilen öneki kaldırır ve devam eder.

### `Ansekai/backend/tests/fuzz/wire_fuzz.cpp` — oda ikili biçimi okuyucusunu ve yazıcısını fuzz eder

#### `has_nan(value)` / `depth_of(value)`
Bir JSON değeri üzerinde yardımcılar: içeride herhangi bir NaN var mı (NaN kendisine asla eşit değildir, bu yüzden böyle bir değer gidiş-dönüşten sonra karşılaştırılamaz); iç içelik derinliği.

#### `LLVMFuzzerTestOneInput(bytes, size)`
Aynı baytlar üzerinde `wire::Reader::skip` ve `wire::Reader::json` çalıştırır. Sözler: okuma çalışıyorsa atlama da çalışır; ikisi de aynı ofsette biter ve atlanan görünüm ilk baytlara eşittir. (Okuma UTF-8 olmayan metni reddeder; atlama baytları olduğu gibi geçirir, yani okuma başarısızken atlama başarılı olabilir.) Okunan bir değer `wire::Writer::json` ile yazılır ve `dump()` çalışır (okunan her metin UTF-8'dir, yani geçerli JSON'dur da). Değer `wire::kMaxDepth` değerinden derinse test durur (en derin bir değer bir kat fazla derin çıkar ve diğerleri gibi reddedilir). Aksi halde baytlar geri okunurken başarılı olmalı, bitmiş olmalı ve değere eşit olmalıdır (NaN değilse).

### `Ansekai/backend/tests/fuzz/world_fuzz.cpp` — world dosyası okuyucusunu fuzz eder

#### `data()`
Yalnızca JSON olan girdiler için sabit bir ikili blok yapar: 512 float (-2.0'dan adım adım artan değerler) sonra 512 küçük uint32 indeks (0 ile 5). Ayrıştırıcının ilk kontrollerini geçmesini sağlar.

#### `file(json, after)`
Tam bir world dosyası kurar: `AWLD`, biçim 1, JSON uzunluğu, JSON, 4'e dolgu ve ardından gelen `after` verisi.

#### `file_of(input)`
Girdinin ne olduğunu ilk baytından seçer: `w`, gerisi başlığıyla birlikte bütün bir dosyadır; `d`, aralarında satır sonu olan JSON ve veridir; başka her şey, sabit `data()`'dan önceki JSON'dur. Böylece fuzzer başlığa, ofsetlere ve veriyi paylaşan şekillere de ulaşır.

#### `within_limits(world)`
Kabul edilmiş bir world'ün gövdelerinin köşelerini, örneklerini ve noktalarını toplar, bunları ve üçgenlerini `kMaxVertices`, `kMaxSamples`, `kMaxHullPoints` ve `kMaxTriangles` ile karşılaştırır.

#### `LLVMFuzzerTestOneInput(input, size)`
`file_of(input)` üzerinde `ansekai::worlds::parse` çağırır. Bir ret boş olmayan bir mesaj taşımalıdır. Kabul edilirse world `within_limits` içinde olmalı ve `worlds::build` ya en fazla `kMaxShapeMemory` ile çalışmalı ya da boş olmayan bir mesaj vermelidir; ve world'ün `worlds::write` çıktısı aynı gövde ve nesne sayısıyla yeniden ayrıştırılmalıdır. `-dict=tests/fuzz/world.dict` ve `seeds/world` içindeki tohumları kullanır: yalnız JSON için `box.json`, `convex_mesh.json`, `heightfield.json` ve `objects.json`, `shared_data` (`d`: verisiyle bir JSON) ve `whole_file` (`w`).

### `Ansekai/backend/tests/fuzz/seeds/luau/*.luau` — `luau_fuzz` için başlangıç betikleri

Her biri tek satırlık düşmanca bir betiktir, fuzzer için bir başlangıç noktası:
- `api.luau`: API'yi çağırır (`ansekai.log`, kötü girdili `data.get`, `cache.set`, `rooms.list`, `ansekai.fail`).
- `buffer.luau`: 1024 baytlık bir buffer'ın sonuna yazar, sonu aşan bir yazma, 2^31'lik bir buffer.
- `coroutines.luau`: bir milyar kez yield eden bir coroutine, bir milyon kez çağrılır.
- `loop.luau`: `while true do end` (zaman bütçesini sınar).
- `memory.luau`: bir milyon adet 1 MB'lık dizge (bellek sınırını sınar).
- `metatables.luau`: giderek uzayan anahtarlarla sonsuza dek kendini çağıran bir `__index`.
- `physics.luau`: `maxBodies = 4` olan bir world, küre ekle, step, kaldır, sonra kaldırılan gövdeyi kullan.
- `recursion.luau`: `pcall` altında sonsuz özyineleme (recursion).
- `sandbox.luau`: `setfenv`, global ve kütüphane tablolarına yazma, `ansekai.data` değiştirme, `loadstring` dener.
- `strings.luau`: devasa `string.format` genişlikleri, `string.rep` 2^30, büyüyen yer değiştirmeli `gsub`.
- `tables.luau`: `table.create(1e7)` ve tutarsız bir karşılaştırıcıyla `table.sort`.
- `utf8.luau`: geçersiz kod noktaları ve geçersiz UTF-8 baytları.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| Sync/world testlerinin kullandığı plan | `live` | sync'li odalar için gerekli |
| Usage testinin kullandığı plan | `studio` (49 dolar, 50000000000 bayt hesap sınırı) | |
| `cacheMemoryLimit` (studio, yeni oyun) | 32000000 | canlı önbellek bellek sınırı |
| World yükleme azami boyutu | 32 MB (`33 * 1024 * 1024` 413 `world_too_large` ile reddedilir) | |
| Oyun başına world sınırı | 20 | `limits.worlds` |
| World başına gövde | 16384 | 16385 reddedilir |
| Durum günleri | 90 | `/api/site/status` tarafından gösterilen gün |
| Doküman gövde boyutu | 100000 sığar, 125000 reddedilir | |
| `docsUrl` | en fazla 300 karakter (bir host'tan sonra 300 `a` reddedilir) | |
| Olay (incident) başlığı | en fazla 120 karakter | |
| Ödeme notu | en fazla 500 karakter | |
| Hediye ayları | 1 ile 120 | 0 ve 121 reddedilir |
| Admin path | 16 onaltılık karakter | `X-Ansekai-Admin` içindeki gizli yol |
| Usage'ta boşaltma öncesi bekleme | 5.5 sn uyku | sayılar veritabanına ulaşır |
| Makine bellek sözü (fuzz) | 17 MiB | `FUZZ_CHECK(machine.memory() <= 17*1024*1024)` |
| Fuzz tick'i | bütçe 50 ms, hız 60, tick sayısı 3 ya da 4 | `run_loop` |
| `luau_fuzz` girdi sınırı | 4096 bayt | daha büyük olan 0 döndürür |
| `physics_fuzz` çağrıları | en fazla 64 | girdi başına |
| `picture_fuzz` çizimi | 60 bayttan kısa girdi | daha uzunu da bir QR kod yapar ama çizilmez |
| Wire etiketleri | 0 null, 1 false, 2 true, 3 int, 4 double, 5 metin, 6 liste, 7 map, 8 vektör | `wire_value` |
| Oda paketi türleri | `0x81` istek, `0x91` cevap, `0x92` olay, `0x85` hareket, `0x95` snapshot | Player sınıfı |
| `FUZZ_PRINT` | ortam değişkeni | üretilen ya da başarısız olan kodu yazdırır |

## Dikkat edilmesi gerekenler

- Testlerin sırası önemlidir. `test_setup` ilk çalışmalıdır (yöneticiyi o oluşturur); `test_site`, `test_docs`, `test_status`, `test_pre_registration`, `test_numbers` `(admin, path)` alır. `test_site` bölge, ad ve public ayarlarını geri koyarak biter; diğer testler bunları varsayar.
- `test_site` siteyi belirli bir durumda bırakır: public ve açılış sayfası açık, giriş ve kayıt bir noktada kapalı ve sonra yeniden açık. Ortaya bir adım eklerseniz, birkaç ayarın `settings(...)` ile yeniden belirtildiğini unutmayın, çünkü belirtilmeyen bir ayar eski değerini korur.
- Zamanlama testleri gerçek zaman kullanır: `test_usage` sayaç boşaltması için 5.5 sn uyur; `test_status` ve `test_numbers` main'in "her dakika" saymasının test kipinde bir saniye olmasına güvenir; sync testleri hareketleri gerçek zamanlı gönderir (`clock + frame/30`) çünkü sunucu bir istemcinin geçenden fazla zaman iddia etmesine asla izin vermez. Yavaş bir makinede kararsız (flaky) olabilirler.
- Sync testleri oda saatinin makinenin duvar saatine eşit olduğunu varsayar (test tek makinede çalışır).
- Eski epoch'lu hareketler bilerek atılır; bir düzeltmeden sonra test yeni epoch'a geçmelidir.
- `hero_to` ve `take_ball` bir düzeltmede durur; sonrasında epoch'u yeniden kullanmayın.
- `wire_quic_varint_bytes` yalnızca 2^30 altındaki değerleri destekler.
- `sql` ve `main_sql` `psql` kullanır ve doğrudan tablolara yazar (`users.storage_bytes`, `status_days`, `rooms`, `games.deleted_at`). Başarısız bir test bunları değişmiş bırakabilir; her test kendi hesaplarını kurduğu için testler arasında önemi olmamalıdır.
- Fuzzer'lar: herhangi bir `FUZZ_CHECK` hatası abort eder, bu yüzden yalnızca her zaman geçerli olması gereken şeyler için söz verin. `wire_fuzz` içinde okuma reddederken atlama geçersiz UTF-8'i geçirebilir, ilk kontrolün `skips || !reads` olmasının nedeni budur.
- `machine.hpp` veritabanını ölü bir sokete yönlendirir, bu yüzden bir fuzzer'da `ansekai.data` çalışmasına asla güvenmeyin.
- Bir tohumu veritabanı ya da ağ gerektirecek şekilde düzenlemeyin.
- Luau söz adları `fuzz-` ile başlar: `run_loop` bu önekli her sonuç kodunda başarısız olur.
- `test_web_sync` node ya da derlenmiş bir Web SDK yoksa sessizce atlanır, bu yüzden yeşil bir çalıştırma SDK'nın çalıştığını kanıtlamaz.
- `world_fuzz`, `parse` başarısız olduğunda bir hata metni vermesini bekler; boş bir hata mesajı bir bulgudur (finding).

## Nasıl değiştirilir

1. **Yeni bir e2e testi ekleme.** Doğru dosyaya (ya da `tests/e2e/` içinde yeni bir dosyaya) `def test_x():` yazın, `new_account`, `give_plan`, `create_game`, `call`, `check` kullanın. Sonra `e2e/__main__.py` içinde doğru yere `Step(module, module.test_x)` ekleyin (yöneticiye ihtiyaç duyan testler `needs="admin"` kullanır ve `(admin, path)` alır; yeni bir modülü orada içe aktarmayı unutmayın).
2. **Yeni bir sync kontrolü ekleme.** `e2e/sync.py` içinde bir Luau kaynağıyla bir şablon yapın (sonuçları iç `read` yardımcısıyla okumak için `ansekai.on("cheat", ...)` ve `ansekai.realtime.set` kullanın), onu `course()` ya da `playground()` ile (ya da `worlds.world_file` / `world_file_with_objects` kullanan yeni bir world fonksiyonuyla) bir world ile yayınlayın, bir oda açın, `enter` ile `Player`lar oluşturun ve `Player.call`, `move`, `listen`, `events_named`, `last_seen` kullanın.
3. **Yeni bir world ret durumu ekleme.** `test_worlds` içine bir `refused(world_file(...), "text of the message", "why")` satırı ekleyin. Kötü sayıları `floats` / `uints` ile kurun. Mesaj metni sunucunun `message` alanının bir parçasıyla eşleşmelidir.
4. **Yeni bir wire türü ekleme.** `e2e/wire.py` içinde `wire_value` ve `wire_read` fonksiyonlarını birlikte güncelleyin (ikisinde de yeni bir etiket) ve sunucunun `ansekai::wire` okuyucusu ve yazıcısı ile `wire_fuzz.cpp` ile uyumlu tutun.
5. **Yeni bir fuzzer ekleme.** `extern "C" int LLVMFuzzerTestOneInput(const uint8_t*, std::size_t)` ile `fuzz/<name>.cpp` oluşturun, `check.hpp` dosyasını include edin, sözler için `FUZZ_CHECK` kullanın, `fuzz/CMakeLists.txt` içine `ansekai_add_fuzzer(<name>)` ekleyin. Luau benzeri fuzzer'lar için `machine.hpp` içindeki `fuzz::run_loop` fonksiyonunu çağırın. `fuzz/seeds/<name>/` altına tohumlar ekleyin.
6. **Yeni bir Luau tohumu ekleme.** `fuzz/seeds/luau/` içine bir sınırı (zaman, bellek, özyineleme, kum havuzundan kaçış) hedefleyen tek satırlık bir `.luau` dosyası bırakın.
