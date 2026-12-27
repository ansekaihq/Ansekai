# backend-rooms — bölüm 2: remote_data.cpp (başka sunucudaki oyunlar için oda tarafındaki önbellek ve yolculuk motoru)

## Bu bölüm nedir

Önce sözcükler.

- **Ansekai** oyun backend'idir (bu proje). **Tsunagi** onun altındaki io_uring ağ motorudur. **Kura** nesne deposudur (object store).
- **Oyun (game)**, bir müşterinin oyunudur. Her oyunun bir **home**'u (ev sunucusu) vardır: oyunun verisine sahip olan sunucu (kümenin "üyesi", main ya da node). Veri; Realtime Database (`players/1/x` gibi yollar), Player Data (`ansekai.data`, oyuncu başına anahtarlar) ve Cache'ten oluşur.
- **Oda (room)**, bir oyunun çalışan tek bir maçıdır (içinde bir Luau plugin/döngüsü çalışır, saniyede birçok kez tick atar). Bir oda, oyununun home'undan farklı bir sunucuda çalışabilir. O sunucuya "oda sunucusu" denir.
- **Plugin**, bir oyunun Luau kodudur. `ansekai.realtime.set(...)`, `ansekai.data.get(...)`, `ansekai.cache.get(...)` gibi çağrılar yapar. Her çağrının bir **modülü** (`realtime`, `data`, `cache`), bir **adı** (`get`, `set`, ...) ve **argümanları** (bir JSON dizisi) vardır.

Oda, home'dan başka bir sunucuda çalışırken bu tür her çağrı home'a bir ağ yolculuğu (trip) gerektirirdi. Bir yolculuk bir tick'ten yavaştır. Bu yüzden `remote_data.cpp` yolculuğu gizleyen katmandır. Dört iş yapar:

1. **Yazmalar hemen cevap verir** ve home'a biraz sonra, sırayla, gruplar halinde gider.
2. **Okumalar yerel bir kopyadan cevap verir**; bu sunucu kopyayı taze tutar (home'u belli aralıklarla yeniden okur, home da değişiklikleri kendisi iter).
3. **Bir oyuncunun verisi "tutulur" (held)**: oda sunucusu home'dan o oyuncunun tüm verisinin *kirasını (lease)* alır ve her `ansekai.data` çağrısını, `increment` ve sürümler (version) dahil, bellekte cevaplar. Değişiklikler home'a, her biri numaralı "changes" olarak geri gider. Home bir süre uzaktaysa odalar devam eder, değişiklikleri burada bekler.
4. Yalnızca home'un cevabına gerçekten ihtiyaç duyan çağrı bekler. Ondan önceki yazmalar aynı yolculukta gider, böylece home onları önce görür.

Bu dosya yalnızca oda sunucusu tarafıdır. Home tarafı (`/api/network/rooms/batch` rotası, `ansekai/data/leases.hpp` içindeki lease sahibi) başka yerdedir.

## Baştan sona nasıl çalışır

```
Luau in a room  ->  rooms.cpp call_home(...)  ->  remote_data::call(home, game, room, module, name, args, later)
                                                       |
                       run_call()  (held data, copy, simple write)  --- answer now
                                                       |  waits for a trip, its `done` hears the answer
                  later                         ----> future, the room goes on
                  no later, or answer_now()     ----> the caller makes trip()s itself, 10 s at most

run_call():
  module=="data"  -> held? run_held()      else wait in game.coming; arrive() runs all of them on the held data
  otherwise over_network():
  read            -> copy? return it       else ask(), its answer becomes a copy
  simple write    -> write_later(): apply() to copies, push into game.waiting (merge_set may fold it)
  anything else   -> ask() (goes once the writes before it went)

background thread remote_data::run():  every 20 ms
  per game: give_up_late()  (calls that waited 10 s)
  per game, on a pool (3 at once for one home): look_after()
            trip(refresh) = send waiting writes + asked calls + leases + re-read copies
            every 10 s: renew leases ("keep"), release idle ones
  every 60 s: log report(), raise/clear an alert, forget_stale of the leases

home -> this server:
  /api/network/rooms/changed   -> remote_data::changed()  (update copies)
  /api/network/data/take       -> remote_data::take()     (home takes a lease back)
  /api/network/data/apply      -> remote_data::apply()    (home writes on held data)
shutdown (main.cpp): flush_all()
```

Çağıranlar (grep ile kontrol edildi): `rooms.cpp` (oda sınıfındaki `call_home`, `call`'u çağırır), `network.cpp` (rotalar `changed`, `take`, `apply`'ı çağırır; home tarafı bu rotalara take ve apply için `data/leases.cpp` içinden, changed için `rooms/watch.cpp` içinden gönderir), `main.cpp` (bir `std::jthread` `run`'ı çalıştırır; kapanışta `flush_all`).

Tüm durum, `games` adlı global bir map'tedir (anahtar = home + yeni satır + oyun id'si). Her (home, oyun) için bir `Game` nesnesi vardır. Kilitler, dıştan içe: `games_mutex`, sonra `Game::mutex`. `Game::trip` ayrı bir mutex'tir; yolculukları sıraya dizer ve `trip` içinde `Game::mutex`'ten önce alınır.

## Dosyalar

### `Ansekai/backend/src/rooms/remote_data.cpp` — kopyalar, tutulan veri ve home'a yolculuklar

Genel (public) header `Ansekai/backend/include/ansekai/rooms/remote_data.hpp` dosyasıdır (namespace `ansekai::rooms::remote_data`). `Answer`, `call`, `take`, `apply`, `changed`, `report`, `flush_all`, `run` burada tanımlıdır. Geri kalan her şey anonim namespace içinde özeldir. Dosya, anonim namespace'in dışında tanımlanan public fonksiyonlarla biter.

#### Usings: `Answer`, `json`, `Clock`
`Answer` header'daki struct'tır (alanlar: `value` = home'un cevabı olarak vereceği `{"n": count, "values": {"1": ...}}` ya da `{"error": text}`; `waited_micros` = home'u beklemekle geçen süre, bir kopya cevap verdiyse 0; `later` = cevap sonra gelecekse değer yerine konan bir `shared_future<json>`). `json` nlohmann json'dır. `Clock` `steady_clock`'tur.

#### Sabitler (dosyanın başı)
Aşağıdaki tabloya bakın. Şunlardır: `kRound`, `kFresh`, `kPushedFresh`, `kForgetAfter`, `kMaxCopies`, `kMaxWaiting`, `kMaxCalls`, `kMaxWaitingBytes`, `kMaxCopyBytes`, `kMaxHeldOfGame`, `kMaxBytes`, `kShareOfGame`, `kMaxBatch`, `kCallsBeside`, `kBytesBeside`, `kCallWait`, `kRenewEvery`, `kRefusedFor`, `kRefusedPause`, `kFlushFor`, `kFailedTrips`, `kTripThreads`, `kTripsToHome`, `kIdleLease`, `kCooldown`, `kMaxHeldBytes`, `kMaxRevoked`. Metinler, bir odanın kodunun duyduğu hatalardır: `kNoAnswer`, `kFarBehind`, `kTooManyCalls`, `kTooMuchHeld`.

#### `struct Copy`
Önbelleğe alınmış bir okuma cevabı. Alanlar: `answer` (json cevap), `read_at` (bir odanın onu son okuduğu zaman; unutma ve çıkarma (evict) için kullanılır), `written` (bu sunucunun ona dokunan son yazmasının numarası; home'dan gelen ve bu yazmadan eski olan bir cevap onun üzerine yazmamalıdır), `revision` (kopya yapıldığı andaki Realtime Database revizyonu ya da Cache/Data damgası (stamp); itilen bir değişiklik ancak bunun üstündeyse daha yenidir), `pulled_at` (home'dan en son yeniden okunma zamanı). `bytes` cevabın bellekteki yeridir. `apply` ve `over_network` oluşturur; `trip`, `changed` değiştirir, hep `set_answer` ya da `put_in_list` üzerinden, böylece baytlar doğru kalır.

#### `struct Write`
Home'u bekleyen bir yazma. Alanlar: `number` (bu oyundaki genel sıra numarası, 1'den başlar), `room`, `module`, `name`, `arguments`, `text` (argümanların yolculuktaki baytı) ve `bytes` (burada kapladığı bellek). `Game::waiting` içinde yaşar. Tutulan verinin bir değişikliği de bir `Write`'tır (modül `data`, ad `change`), bkz. `add_change`.

#### `struct Call`
Bir odanın yolculuk bekleyen çağrısı ve cevabını kimin duyacağı. Alanlar: `room`, `module`, `name`, `arguments`, `done` (cevapla ya da `{"error": ...}` ile bir kez çağrılır, asla `Game::mutex` altında değil), `until` (ne zaman vazgeçtiği), `after` (ondan önce yapılan son yazmanın numarası, home önce onları görür), `Write`'taki gibi `text` ve `bytes`. `done`'ı olan bir çağrıyı hiçbir thread beklemez: yalnızca listedeki bir kayıttır.

#### `struct Coming`
Buraya gelmekte olan bir oyuncunun verisi: `room` (ilk soran çağrının odası), `asked` (bir yolculuk onunla yolda), `until` ve `calls`, bu arada o oyuncu için gelen bütün çağrılar.

#### `struct Held`
Bu sunucunun tuttuğu tek bir oyuncunun verisi. `token` (home'dan gelen lease id'si), `entries` (anahtar -> (değer, sürüm)), `used_at` (son dokunuş), `next_change` (sayaç; home her değişikliği bununla bir kez ve sırayla yazar; lease'in `seq` değerinden sonra başlar), `bytes` (girdilerinin boyutu).

#### `held_bytes` (atomic int64)
`held_bytes` bu sunucuda bütün oyunlar için tutulan oyuncu verisinin belleğidir, `kept_bytes` ise bekleyen yazmaların, bekleyen çağrıların ve kopyaların. Her oyunun bunlarda kendi payı vardır (`Game::held_bytes`, `waiting_bytes`, `copy_bytes`). Bunları yalnızca `count_held`, `count_waiting` ve `count_copies` değiştirir.

#### `trips`, `failed_trips`, `slowest_trip`, `given_up` (atomik)
Son `report()`'tan beri sayaçlar. `trip` artırır; `report` onları `exchange(0)` ile sıfırlar. `slowest_trip` milisaniyedir ve compare-exchange döngüsüyle güncellenir (en büyüğü tutar). `given_up`, bir home'un çok uzun süre reddettiği yazmaları sayar.

#### `whole(answer, name, otherwise)`
Bir cevabın tam sayısı ya da alan yoksa veya başka türdense yerine geçen değer.

#### `size_of(key, value)`
Bir kaydın planın bulut kayıtlarında kaç bayt sayıldığı: `key.size() + core::text_size(value)`. Yalnızca `game.space` kullanır. Maliyeti: değeri her seferinde serileştirir.

#### `memory_of(value)`, `memory_of(key, value)`
Bir değerin burada yaklaşık kapladığı bellek; ikincisi bir nesnenin kaydı için, anahtarıyla. Değerin metni bunu pek göstermez: küçük sayılardan oluşan bir liste metninin sekiz katını kaplar. Değeri bir kez gezer.

#### `struct Released`
Home'a geri dönen bir lease: `token`'ı ve `player`'ı.

#### `struct Game`
Bu sunucuda bir oyunun her şeyi. Alanlar:
- `home`, `id`, `name`: `game_of` içinde bir kez yazılır, sonra kilitsiz okunur. `name` rastgeledir ve bir yolculuğun numaralarının kimin olduğunu home'a söyler: yeniden başlayan bir sunucu yeni bir adla birden sayar.
- `mutex`: kopyaları, bekleyenleri, tutulanları ve gerisini korur.
- `copies` (anahtar -> Copy), `waiting` (Write kuyruğu), `next_number`, `arrived` (bu numaraya kadar her yazma home'a ulaştı), `refreshed_at`.
- `held` (oyuncu -> Held), `cooldown` (oyuncu -> verisine ne zamana kadar ağ üzerinden ulaşılacağı, çünkü home onu geri aldı), `renewed_at`.
- `sending_upto`: bu numaraya kadarki yazmalar yolda, artık değiştirilmemeli.
- `last_change` ("token key" yuvası -> bekleyen değişikliğin numarası), `last_set` (yol -> bekleyen `realtime.set`'in numarası): yazmaları birleştirmek için.
- `waiting_bytes`, `copy_bytes`, `held_bytes`: parçaların belleği, bkz. `count_waiting`.
- `asked` (Call kuyruğu: cevap isteyen çağrılar), `coming` (oyuncu -> Coming) ve `next_coming` (henüz hiçbir yolculuğun istemediği oyuncular, sırayla).
- `revoked` (token -> zaman: cevabı buraya gelmeden home'un geri aldığı lease'ler), `space` (hesabın daha ne kadar kaydedebileceği, bilinmiyorsa -1), `taken` (oyuncu -> home'un veriyi son zamanda kaç kez geri aldığı), `releasing` (geri verilecek lease'ler).
- `refused_since`, `pause_until`: home cevap veriyor ama yolculuk almıyor. `working`: bir thread bu oyunun düzenli yolculuğunu yapıyor.
- `trip` (bir `timed_mutex`): aynı anda tek yolculuk, böylece yazmalar sırayla ulaşır. `trips`: kaç yolculuk oldu, bir yolculuğun numarası.

#### `count_waiting(game, bytes)`, `count_copies(game, bytes)`, `count_held(game, held, bytes)`
Bir parçanın belleğine ekler (ya da ondan düşer), hem oyununkine hem sunucununkine. `waiting`, `asked`, `coming`, `copies` ya da `held`'e bir şey koyan ya da oradan alan her yer bunlardan birini çağırır.

#### `has_place(game, bytes)`, `may_hold(game)`
Bekleyecek yeni bir şeye ve bir oyuncunun daha verisine yer var mı. Bir oyunun 32 MB bekleyen yazması ve çağrısı, 128 MB tutulan verisi olabilir. Sunucunun tamamı sınırının üstündeyken bir oyuna bir megabayt kalır; belleği dolduran birkaç oyun diğerlerinden bir şey almaz.

#### `set_answer(game, copy, answer)`, `put_in_list(game, copy, key, value)`
Bir kopyayı baytlarıyla birlikte değiştirir: cevabın tamamını ya da bir listenin tek kaydını (değer yoksa kayıt çıkar).

#### `trim_copies(game)`
Bir oyunun 4096'dan çok kopyası ya da 32 MB'tan çok kopya belleği varsa, en uzun süredir okunmayanlar dörtte bir yer boşalana kadar gider. Giden bir kopya yalnızca bir sonraki okumaya bir yolculuğa mal olur.

#### `games_mutex`, `games`
Genel kayıt defteri, anahtar `game_key`'den gelir. Yorum satırı home'un neden anahtarın parçası olduğunu açıklar: home olduğu konusunda yalan söyleyen bir üye, gerçek home ile hiçbir şey paylaşmaz.

#### `game_key(home, game_id)`
`home + "\n" + game_id`. Özel yardımcı fonksiyon.

#### `game_of(home, game_id)`
`Game`'i `games_mutex` altında bulur ya da oluşturur ve bir `shared_ptr` döndürür. Çağıran: `call`. Shared pointer önemlidir: `run` yalnızca kimsenin tutmadığı bir oyunu siler (`use_count() > 1` kontrolü).

#### `copy_key(module, name, arguments)`
Bir kopyanın anahtarını üretir: `module.name <arguments dumped>`, örneğin `realtime.get ["players/1"]`. Başka kod bunu `find('.')` ve `find(' ')` ile geri ayrıştırır (bkz. `trip`, `apply`, `changed`), bu yüzden biçim aynı kalmalıdır.

#### `is_read(module, name)`
`realtime.get`, `realtime.list`, `data.get`, `data.list`, `cache.get` için true. Kopyalardan yalnızca bunlar karşılanır.

#### `is_copy_of(key, player)`
Bu, bu oyuncunun Player Data'sının bir kopyasının anahtarı mı; tek bir değer ya da liste.

#### `given(arguments, index)`
`arguments`'ın `index` konumunda bir elemanı varsa ve null değilse true. İsteğe bağlı bir argümanın verilip verilmediğini görmek için kullanılır.

#### `answer_now(module, name, arguments)`
Sonucu kodun kullanamayacağı yazmalar için bir cevap döndürür; böylece hemen cevap verip home'a sonra gidebilirler. Home karar vermeliyse `nullopt` döndürür.
- 2. argümansız `realtime.set` (bir sürüm/koşul): `{"n":0,"values":{}}`.
- 3. argümansız (sürüm) `data.set`: aynısı.
- options'ta `onlyIfAbsent` true olmadıkça `cache.set`: `{"n":1,"values":{"1":true}}`.
- realtime/data/cache `delete`: `{"n":1,"values":{"1":true}}` (anahtar olmasa bile her zaman true der; belirsiz: home'un farklı cevap verip vermediği, buradaki kod bunu hiç kontrol etmez).
Sürümlü ya da `onlyIfAbsent`'li bir yazma, olup olmadığını cevaplar; bunu yalnızca home bilir, o yüzden `nullopt` döndürür.

#### `one_value(value)`
Tek bir değeri cevap şekline sarar: null `{"n":1,"values":{}}` verir (yok), aksi halde `{"n":1,"values":{"1":value}}`.

#### `under(path, parent)`
`parent` boşsa, ya da `path == parent` ise, ya da `path`, `parent`'ın çocuğuysa (parent ile başlayıp ardından `/` geliyorsa) true. Örnek: `under("a/b/c","a/b")` true, `under("a/bc","a/b")` false.

#### `apply(Game&, const Write&)` (özel, çağıran mutex'i tutar)
Bir yazmayı kopyalarda hemen görünür kılar, böylece oda yazdığını okur. Public `apply` ile aynı değildir.
- Bir lambda `touch(key, value)` kopya yoksa onu oluşturur (`read_at` şimdi ile), cevabını ve `written = write.number` değerini ayarlar.
- Listelerin kayıtları `put_in_list` üzerinden değişir (bir delete kaydı çıkarır).
- 0. argümanda string yol olan `realtime`: `realtime.get [path]`'e dokunur (delete'te ya da değer yoksa null). Sonra diğer her `realtime.` kopyasını dolaşır: parent'ı yolu kapsayan bir `realtime.list`'te anahtar nesnesinde değiştirilir ve `written` ayarlanır; yolun üstündeki ya da altındaki bir `realtime.get`'te yalnızca `written` ayarlanır (değeri bilinmez, bu yüzden home bu yazmadan sonra cevap verene kadar eski değeri tutar; `trip`, home'un cevabını yalnızca `written <= max(last, arrived_before)` iken kabul eder).
- 2+ argümanlı `data`: `data.get [player,key]`'e dokunur ve varsa `data.list [player]`'ı düzenler.
- 1+ argümanlı `cache`: oyuncu, delete için 1. argümandan, set için options nesnesinden (`player`) gelir; `cache.get [key]` ya da `[key, player]`'a dokunur.
Uç durum: anahtarlarda `core::parse_json` kullanılır, böylece kötü bir anahtar atılmış (discarded) bir değer verir ve exception fırlatmaz.

#### `is_change(write)`
`data.change` için true: tutulan verinin bir değişikliği. Home bunları diğer yazmalardan önce alır.

#### `player_of(write)`
Player Data'nın düz bir yazmasının hangi oyuncuya ait olduğu; diğer bütün yazmalarda ve değişikliklerde boş.

#### `forget_writes(game, last)`
Home bu numaraya kadarki her yazmaya sahip ya da onları hiç almayacak: `waiting`, `last_set` ve `last_change`'den çıkarlar, `arrived` yükselir. Kaç tane olduklarını döndürür.

#### `error_of(text)`
`{"error": text}` döndürür.

#### `tell(answers)`
Her çağrının `done`'ını cevabıyla, hiçbir kilit olmadan çağırır. Birinin istisnası loglanır, diğerleri kendi cevabını yine duyar.

#### `take_calls(game, error)` (çağıran mutex'i tutar)
Sıradaki her çağrıyı bu hatayı cevap yaparak sıradan çıkarır: `asked` ve henüz hiçbir yolculuğun istemediği oyunculara ait çağrılar (sonraki çağrı onları yeniden ister). Şu an yolculuk almayan bir home için; kimse onu boşuna beklemez.

#### `give_up_late(game)`
`until`'i geçen çağrılar, yolculuklar ne yaparsa yapsın `kNoAnswer` alır. `run` bunu her turda her oyun için çağırır; böylece bir çağrı, oyununun yolculukları asılı kalsa ya da dursa bile zamanında biter.

#### `struct Aboard`
Bir yolculuğun çağrıları ve oyuncuları. `fail(error)` hepsini hatayla cevaplar; yıkıcı da aynısını yapar, böylece yolculuk nasıl biterse bitsin bir çağrı bir şey duyar.

#### `trip(Game&, json extra, bool refresh, until)`
Dosyanın kalbi. Home'a bir yolculuk. Home'un cevap json'unu döndürür; yolculuk başarısızsa `{"error": ...}`, gönderilecek bir şey yoksa boş nesne.
Adımlar:
1. `game.trip`'i alır (oyun başına aynı anda tek yolculuk), en çok `until`'e kadar bekler. Cevapsız çağrılardan sonra dinlenen bir home'a (`network::homes::may_ask` ya da yalnızca bu oyun için `rested_at`) sorulmaz: bekleyen çağrılar cevap vermediğini hemen duyar, yazmalar sırada kalır.
2. `game.mutex` altında: bekleyen yazmaları `changes`'a (veri değişiklikleri) ve `writes`'a (geri kalanı, room/module/name/arguments/number olarak) kopyalar; en çok `Game::batch` kayıt ve `Game::most` bayt (`kMaxBatch` ve `network::kMaxCallList`, bir home bir yolculuğu fazla uzun bulduktan sonra ikisinin yarısı), böylece yolculuk HTTP üzerinden bir çağrıya da sığar; daha büyük tek bir kayıt yalnız gider. `last` alınan son yazmanın numarasıdır, `sending_upto` ona yükselir. Home bir yolculuğun değişikliklerini diğer yazmalarından önce alır; bu yüzden aynı oyuncunun düz bir yazmasından sonra yapılan değişiklik listeyi bitirir ve sonraki yolculuğu bekler.
3. `asked` çağrıları, onlardan önce yapılan her yazma (`after`) gittiğinde ya da bu yolculukta olduğunda gider. İlki hazırsa yazmalar ona 64 yer ve 100 KB, ya da ne kadar gerekiyorsa o kadar bırakır: her yolculuğu yazmayla dolduran bir oda çağrıları bekletemez.
4. `releasing` içindeki lease'ler, geride onlara ait bir değişiklik kalmadığında gider (`renew.release` olarak). `next_coming`'deki oyuncular, haklarında geride hiçbir şey kalmadığında istenir (`leases` olarak): ne yazma, ne çağrı, ne de geri dönen bir lease. Home veriyi ödünç vermeden önce bunların hepsini görmelidir.
5. `refresh` ile: `kForgetAfter` süresince kimsenin okumadığı kopyaları unutur, sonra son çekilişi `kPushedFresh`'ten eski kopyaları `reads`'e toplar, en çok `kMaxBatch`.
6. Yapacak bir şey yoksa `{}` döner. Yoksa `game`'i, listeleri ve `trip`'i (`from` = `Game::name`, `number` ve `parts`: bu sunucu yazmalarının bir parçası için de cevap kabul eder) ekler ve `network::call(home, "/api/network/rooms/batch")`'i `game.mutex` olmadan çağırır. Numaralar home'un her yazmayı bir kez yazmasını ve geç gelen bir yolculuğu dışarıda bırakmasını sağlar.
7. Başarısızlıkta: yolculuğun çağrıları ve sıradaki diğerlerinin hepsi hatayı duyar, lease'ler `releasing`'e geri döner, yazmalar kalır. Cevap yoksa ya da 503 ise yeniden gelirler, 503'te `kRefusedPause` sonra; başka her durum bir rettir, `kRefusedFor` sonunda bu yolculuğun yazmalarından bir log satırı ve bir uyarıyla vazgeçilir.
8. Başarıda, kilit altında: `gone` içinde adı geçen tutulan veriyi bırakır, `last`'e kadarki yazmaları unutur, okumaların cevaplarını saklar (yalnızca kopyaya daha yeni bir yazma ya da itme dokunmadıysa) ve verilen her lease'i `arrive`'a verir. Sonra, kilit olmadan, herkes cevabını duyar.
9. `written` taşıyan bir cevap bir parça içindir: home'da bir yazmanın yolunda bir şey vardır. Yalnızca o numaraya kadarki yazmalar unutulur, sonraki yolculuk `kPartPause` sonra gelir ve ötekileri yeniden getirir. Null ile cevaplanan bir çağrı onlardan birini görmek zorundadır: süresi dolana kadar `asked`'in önüne geri döner. Geri verilecek lease'ler `releasing` içinde kalır.

#### `run_held` (ileri bildirim, sonra tanımlanır)
Gerekli, çünkü `arrive` onu tanımından önce çağırır; `arrive`'ın kendisi de aynı nedenle `trip`'ten önce bildirilir.

#### `with_plain_ids(module, name, arguments)`
Bir çağrının argümanları, oyuncu id'leri küçük harfle (`db::id`): `data`'nın ilk argümanı, `cache`'in oyuncusu. Bir oyuncunun burada tek adı vardır; iki ad altında verisi iki kez tutulur ve sonuncusu kazanırdı. Id olmayan bir şey hiç kimsenin id'si olur ve `call` onun için yolculuk yapmadan "no such player in this game" cevabını verir.

#### `add_write(game, write)`, `replace_arguments(game, write, arguments)`
`waiting`'e giden yalnızca iki yol: argümanları ölçer (`text`, `bytes`) ve sayarlar.

#### `add_change(game, room, player, held, key, value)` (çağıran mutex'i tutar)
Tutulan veri değişikliğini home için kaydeder. `{token, seq, player, key, op: "set"|"delete", value?}` oluşturur; burada `seq = held.next_change++`. Birleştirme kuralı: aynı slot (`token + " " + key`) hâlâ bekleyen ve `sending_upto`'dan yeni (yolculukta olmayan) bir change'e sahipse, onun argümanları bu yeni change ile değiştirilir (`waiting` üzerinde `Write::number`'a göre `lower_bound` ile ikili arama). Bu yüzden her tick değişen bir anahtar yalnızca son değerini gönderir. Aksi halde `next_number++` ile yeni bir `Write` eklenir ve `last_change`'e kaydedilir.
Değiştirilen bir change yeni `seq`'i alır, yani eski seq atlanır (home yalnızca numaranın o anahtar için yazdığı sonuncudan büyük olmasına bakar).

#### `merge_set(game, write)`
Aynı yolun `realtime.set`'i için aynı fikir: aynı yolun sonraki bir set'i bekleyen set'in yerini alır. Birleştiği yazmanın numarasını ya da `nullopt` döndürür.
Reddettiği durumlar: string yollu `realtime.set` değilse; yol için bekleyen set yoksa ya da zaten yolculukta ise (`last <= sending_upto`); önceki yazma bulunamıyorsa ya da ondan sonra `kMaxLook` (256) yazmadan fazlası duruyorsa; ya da ondan sonraki herhangi bir yazma, onun üstündeki ya da altındaki bir yolun realtime yazması ise (home bunları sırayla görmelidir). Birleştirince önceki yazmanın `room` ve `arguments` alanlarını değiştirir ve onun numarasını döndürür. Daha büyük bir değer yer bulamazsa da (`has_place`) birleştirmez.

#### `drop_held(game, held)`
Tutulan bir oyuncuyu `game.held`'den çıkarır (veri eve gider), baytlarını `held_bytes`'tan düşer, `last_change` slotlarını (anahtarı `token + " "` ile başlayanları) kaldırır, sonraki iterator'ı döndürür. Çağıranlar mutex'i tutmalıdır. Çağıranlar: `trip`, `take_in`, `take`, `look_after`, `flush_all`.

#### `run_held(game, room, player, held, name, arguments)`
Tutulan veri üzerinde bellekte `ansekai.data`, home ile aynı kurallarla; böylece kod bir fark görmez. Çağıran mutex'i tutar. `held.used_at` ayarlanır.
- `list`: tüm girdileri nesne olarak döndürür.
- Anahtar 1. argümandan gelir ve `ansekai::data::valid_key`'i geçmelidir, yoksa `invalid_key_name`.
- `get`: değer ya da boş.
- `kMaxWaiting` yazma zaten bekliyorsa ya da `has_place` yer bulamazsa: `kFarBehind` hatası. Oyunun tutulan verisini `kMaxHeldOfGame`'in iki katından büyük yapan bir yazma `kTooMuchHeld` alır.
- `delete`: 2. argümanda isteğe bağlı sürüm; yalnızca sürüm eşleşirse (ya da verilmediyse) siler. Baytları serbest bırakır (biliniyorsa `game.space`'ten de), `add_change(... nullopt)` çağırır. `{"n":1,"values":{"1": removed}}` döndürür.
- `set`: değer 2. argümandan; `data::storable`'ı geçmeli ve dump edildiğinde en fazla `data::kMaxValueSize` olmalı, yoksa `value_too_large`. 3. argümanda isteğe bağlı sürüm: 0 "yalnızca yoksa", bir sayı "yalnızca sürüm eşitse" demektir, aksi halde `version_conflict`. Sayı olmayan bir sürüm -1 sayılır, bu hiçbir gerçek sürümle eşleşmez, yani her zaman `version_conflict` verir.
- `increment`: miktar 2. argümandan (varsayılan 1), sonlu olmalı (`invalid_amount`); mevcut değer bir sayı olmalı (`not_a_number`); hiçbir double'ın tutamayacağı bir toplam da `not_a_number` verir; sonuç tam sayıysa ve 9e15'ten küçükse integer, değilse double olarak saklanır.
- Başka herhangi bir ad: "there is no such call".
- `data::kMaxKeysPerPlayer`'ı aşan yeni bir anahtar `too_many_keys` verir.
- Sürüm yeni anahtar için 1, eskisi için eski+1'dir. `grown` = boyut değişimi; `game.space >= 0` ise (home'un en son bildirdiği hesap kotası) ve büyüme `space`'ten fazlaysa `storage_full` hatası; aksi halde `space` azaltılır (veri küçülürse artırılır). Home değişiklik ulaştığında yeniden kontrol eder.
- `held.bytes`, `held_bytes` günceller, girdiyi saklar, `add_change` çağırır. increment için yeni değeri, diğerleri için `{"n":0,"values":{}}` döndürür.
Çağıranlar: `run_call`, `arrive`, public `apply`.

#### `take_in(game, player, lease)` (çağıran mutex'i tutar)
Bir oyuncunun verisi home'dan geldi. Artık `game.held` içindeyse true döner.
1. Cevabın `token`'ında metin yoksa ya da token `game.revoked` içindeyse (cevap yoldayken home onu geri aldı) false.
2. Değişiklik numaraları cevabın `seq`'inden sonra devam eder. Tamsayıysa `space`'i okur. `entries`'i ({key, value, version}) yeni bir `Held`'e yükler; anahtarı olmayan kayıt dışarıda kalır.
3. O oyuncu için `game.waiting`'de hâlâ bekleyen yazmaları (`data.change`, düz `set` ya da `delete`) sırayla üstüne uygular, her biri bir sürüm sayar: home onları yazınca aynısını sayacak. `trip`, home'da olan yazmaları bunu çağırmadan önce unutur.
4. Bu oyuncunun verisinin kopyalarını bırakır (`is_copy_of`): bundan sonra tutulan veriden okunur ve kimse onları sonrası için taze tutmaz.
5. Baytları sayar ve saklar.

#### `arrive(game, player, lease)` (çağıran mutex'i tutar)
Home `coming`'deki bir oyuncu için cevap verdi. Bekleyen çağrılar tutulan veri üzerinde sırayla çalışır (`run_held`); veri home'da kalıyorsa oyuncu bir cooldown alır ve çağrılar tek tek `over_network` ile devam eder. Cevabı şimdi olan çağrıları döndürür, çağıran onları kilit olmadan söyler.

#### `ask(game, call)` (çağıran mutex'i tutar)
Bir çağrıyı sonraki yolculuk için sıraya koyar: ölçer, `after`'ı şimdiye kadar yapılan son yazmaya ayarlar ve `asked`'e ekler. 4096 çağrı bekliyorsa ya da yer yoksa `kTooManyCalls` hatası.

#### `write_later(game, call, now)` (çağıran mutex'i tutar)
Cevabı belli olan bir yazma (`answer_now`): `merge_set` onu bekleyen birine katmayı dener; olmazsa sıradaki numarayı alır, `waiting`'e girer ve kopyalarda hemen görünür (`apply`). Çok fazla şey bekliyorsa `kFarBehind` hatası.

#### `over_network(game, call)` (çağıran mutex'i tutar)
Burada tutulmayan bir şeye çağrı. Okuma: kopya, yoksa `ask`; cevabı, çağıran duymadan önce bir kopya olur (bu arada bu sunucunun daha yeni bir yazması kopyaya dokunmadıysa ve oyuncunun verisi artık burada tutulmuyorsa). Cevabı belli yazma: `write_later`. Geri kalan her şey: `ask`. Çağrı bekliyorsa boş döner.

#### `run_call(game, call)` (çağıran mutex'i tutar)
Bir odanın çağrısını, yolculuk gerekmeden gidebildiği yere kadar çalıştırır. Metin oyuncuyla `data`: tutuluyorsa `run_held`; veri yoldaysa çağrı `coming`'deki diğerlerine katılır; yolda değilse ve home onu şimdilik kendinde tutmuyorsa (`cooldown` ya da `may_hold`'un hayır demesi) oyuncu `coming` ve `next_coming`'e girer. Geri kalan her şey `over_network`'e gider. Çağrı bekliyorsa boş döner, cevabı `done` duyar.

#### `ansekai::rooms::remote_data::call(...)` (public)
Bir odadan giriş noktası. Id'leri küçük harfle yazar (`with_plain_ids`), oyunu alır, `done`'ı bir promise dolduran bir `Call` kurar ve `run_call`'u kilit altında çalıştırır. Cevap varsa hemen döner. `later` ile oda bir future alır ve devam eder, çağrıyı sonraki düzenli yolculuk alır; hiçbir thread onu beklemez. `later` olmadan, yani kendi başına bekleyemeyen kod için, çağıran thread cevap gelene kadar bekler, en çok `kCallWait` (10 sn). Yolculuk düzenli olandır: `hurry`, `run`'ı onun için hemen uyandırır. Eski sürümlü bir home `mail`'i tanımaz: hatası, mail hesabı olmayan bir oyundaki gibi `false` ve `mail_off` ile log satırına çevrilir. 1.21.0 olan bir home `mail`'i tanır ama `language`'i tanımaz: hatası `false` ve `no_language` ile loglar için bir uyarıya çevrilir ve o sunucu güncellenene kadar böyle bir mail gitmez.
Çağıran: `rooms.cpp` içindeki `call_home`.

#### `hurry()` (private)
`run`'ı sonraki turunun zamanı gelmeden uyandırır; `round_mutex` altında `wanted` ve `next_round` ile.

#### `ansekai::rooms::remote_data::report()` (public)
Dakikada bir yazılan log satırını oluşturur ve uyarıyı (alert) yönetir. Oyunları, bekleyen yazmaları, bekleyen çağrı+lease'leri, tutulan oyuncuları, kopyaları sayar (`games_mutex`'i, sonra her oyunu kilitler). Yolculuk sayaçlarını sıfırlar. Vazgeçilen yazmalar bir uyarı olur. Dakikada 3 ya da daha fazla yolculuk başarısız olduysa (`kFailedTrips`; cevap vermeyen bir home arada dinlenir) `ansekai::site::alerts::raise("trips home", ...)` çağırır, değilse `clear("trips home")`. Oyun ve yolculuk yoksa boş string döndürür; aksi halde biçimlendirilmiş satırı (tutulan kilobayt yukarı yuvarlanır).
Çağıranlar: `run`.

#### `ansekai::rooms::remote_data::changed(home, game_id, changes)` (public)
Home değişiklik iter. Bilinmeyen oyunları yok sayar. Her change için:
- `kind` `realtime` değilse (`data` ya da `cache`): `data.get [player,key]`'i (ya da `cache.get [key]`/`[key,player]`'ı) bulur ve data için ayrıca `data.list [player]` kopyasını bulur; itilen `stamp` kopyanın `revision`'ından yeniyse ve kopyada `arrived`'dan yeni bir yazma yoksa bunları günceller. Silinmiş null demektir.
- Değilse (realtime): bu sunucunun gönderilmemiş yazması olmayan ve revizyonu daha düşük olan her `realtime.` kopyası için, aynı yolun `realtime.get`'ini ve parent'ı yolu kapsayan `realtime.list` kopyalarını günceller (anahtarı ayarla ya da sil).
Çağıran: `network.cpp` içindeki `changed` rotası. Anahtarlar `core::parse_json` ile okunur.

#### `ansekai::rooms::remote_data::take(home, game_id, player, token, release, with_answer)` (public)
Home oyuncunun verisini (ya da yalnızca change'leri) geri ister. Bir nesne ya da `{"error": ...}` döndürür. `with_answer` ile (istekte `inline`) değişiklikler `changes` içinde döner ve burada da sırada kalır: home onları, veriye ihtiyaç duyan transaction'da kendisi yazar ve sonraki yolculukla geldiklerinde tanır. Bundan önceki bir home bunu istemez ve onları ayrı yolculuklarla alır.
- Bilinmeyen oyun ya da `game->home != home` boş bir nesne verir.
- Bu lease'in bekleyen değişikliklerini token'ıyla toplar (yolda olanları da, home her birini seq ile bir kez yazar); veri artık tutulmuyorsa da: geri verilen bir lease son yazmalarını bekler.
- Oyuncu bu token ile tutulmuyorsa ve ondan hiçbir şey beklemiyorsa, token bir dakika için `revoked`'a kaydedilir (lease'in cevabı hâlâ yolda olabilir) ve süresi dolan girdiler kaldırılır.
- `release` ise: `drop_held`, sonra `taken` güncellenir: son take bir dakikadan önceyse sayaç 0'dan yeniden başlar, değilse 5'e kadar büyür; `cooldown[player] = now + kCooldown * 2^times` (yani en fazla 32 sn).
- Change'ler varsa onları kendilerine ait yolculuklarla gönderir (`/api/network/rooms/batch`'e yalnızca change'lerle `network::call`, `network::parts` böler) ve başarısız olduysa hata döndürür. Bu dönmeden önce home change'lere sahip olmalıdır.
Çağıran: `/api/network/data/take` rotası (`network.cpp` içindeki `take_data`).

#### `ansekai::rooms::remote_data::apply(home, game_id, player, token, name, arguments)` (public)
Home burada tutulan veriye yazar (örneğin dashboard bir oyuncunun anahtarını düzenler). Oyunu, aynı token ile tutulan oyuncuyu, aynı home'u ve `name`'in `set`, `delete`, `increment`'ten biri olmasını gerektirir; aksi halde boş bir nesne döndürür. Boş bir room ile `run_held` çalıştırır ve `{answer, value, version}` döndürür; value/version, anahtarın sonraki durumudur (yoksa null ve 0).
Çağıran: `/api/network/data/apply` rotası (`apply_data`).

#### `look_after(game)`
Bir oyunun ara sıra yapması gerekenler, havuzun bir thread'inde. Oyun bir retten sonra duruyorsa hiçbir şey yapmaz. Yoksa `refresh` (kopyası var ve son yenilemeden beri `kFresh` geçti) ve `writes` (bekleyen bir şey var, geri verilecek bir lease de sayılır) kararını verir. Her `kRenewEvery`'de ve tutulan veri varsa: `kIdleLease`'ten uzun süredir dokunulmayan veri bırakılır ve token'ı `releasing`'e girer, diğerleri `extra["renew"]` içindeki `keep`'tedir. Süresi dolan cooldown'lar silinir. Yapılacak bir şey varsa: `trip`. Cevapta `kept` varsa, sorulmuş (`keep` içinde) ama `kept` içinde olmayan her lease home'da kaybolmuştur: bırakılır, böylece oyuncunun verisine yeniden ağ üzerinden ulaşılır. Yolculuk sürerken alınan bir lease `asked` içinde değildir, o yüzden kalır.

#### `ansekai::rooms::remote_data::run(std::stop_token)` (public)
Kendi thread'inde arka plan döngüsü (`main.cpp` içinde bir `jthread`). Stop token'lı bir `condition_variable_any` kullanarak her `kRound`'da (20 ms), `hurry`'den sonra ise hemen uyanır. Her turda:
1. Her dakika (try/catch): `report()`'u yazdırır, eskiyen lease'leri unutur (`leases::forget_stale`) ve `ansekai::data::leases::report()`'u (lease sahibi tarafın satırları) boş değilse stderr'e yazdırır.
2. `games_mutex` altında: kimsenin tutmadığı (`use_count() <= 1`), bekleyeni, kopyası, tutulan verisi, çağrısı ve alınacak ya da geri verilecek lease'i olmayan oyunları siler; kalanları toplar.
3. Her oyun için önce `give_up_late` çağrılır. Sonra: Her oyunun `look_after`'ını, zaten biri yolda değilse (`working`), `kTripThreads` thread'lik bir havuza verir. Şeritler oyunlar, grup home'dur ve bir home'un aynı anda `kTripsToHome` thread'i vardır: yavaş ya da gitmiş biri yalnızca kendi oyunlarını bekletir. Son yolculuğu `kSlowTrip` (2 sn) süren ya da cevap almayan bir oyun, biri yeniden hızlı olana kadar `kSlowTripThreads` (16) thread'lik, bir home için yine üç yeri olan ikinci bir havuza gider: ilk üçü ötekilere bırakır ve herkese yavaş olan bir home bundan kötü etkilenmez. Exception'lar loglanır ("copies of rooms failed").

#### `ansekai::rooms::remote_data::flush_all()` (public)
Kapanışta, en çok `kFlushFor` (30 s) boyunca, her home için ayrı bir thread'de. Tutulan tüm veriyi bırakır (token'lar `releasing`'e girer), sonra home'un oyunları üzerinde tur tur döner ve hâlâ yazması ya da geri verecek lease'i olan her biri için bir yolculuk yapar. Bir yolculuğun başarısız olduğu turdan sonra bir saniye dinlenir: tam o anda yeniden başlayan bir home yazmaları biraz sonra alır ve reddettiği bir oyun diğerlerini bekletmez. Sonda kalanlar oyun oyun loglanır. Exception'lar loglanır ("the last changes of rooms didn't leave"). Çağıran: durdurmada `main.cpp`.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kRound` | 20 ms | Arka plan döngüsünün ne sıklıkta uyandığı; bekleyen yazmaların ne sıklıkta çıktığı ve bir kopyanın en erken ne zaman yeniden okunduğu |
| `kFresh` | 100 ms | Bir oyunun kopyaları en fazla bu sıklıkla yeniden okunur |
| `kPushedFresh` | 2 s | Home değişiklikleri iter, bu yüzden bir kopya yalnızca bundan eskiyse yeniden okunur (güvenlik) |
| `kForgetAfter` | 30 s | Bu süre boyunca hiçbir odanın okumadığı kopya bırakılır |
| `kMaxCopies` | 4096 | Oyun başına kopya; en az yakın zamanda okunan önce gider |
| `kMaxWaiting` | 10000 | Oyun başına bekleyen yazma; fazlası home'un çok geride olduğu anlamına gelir, yeni yazmalar hata verir |
| `kMaxCalls` | 4096 | Bir oyunun cevap bekleyen çağrıları ve yoldaki oyuncuları |
| `kMaxWaitingBytes` / `kMaxCopyBytes` | 32 MB / 32 MB | Bir oyunun bekleyen yazma ve çağrılarının, ve kopyalarının belleği |
| `kMaxHeldOfGame` | 128 MB | Bir oyunun tutulan oyuncu verisi bunun üstündeyken yeni oyuncu gelmez; tutulan veri bunun iki katına kadar büyüyebilir |
| `kMaxBytes` / `kShareOfGame` | 512 MB / 1 MB | Bütün oyunların bekleyen yazma, çağrı ve kopyaları; üstündeyken bir oyuna payı kalır |
| `kCallsBeside` / `kBytesBeside` | 64 / 100 KB | Bir yolculuğun yazmalarının hazır bir çağrıya bıraktığı yer |
| `kCallWait` | 10 s | Bu kadar cevapsız kalan bir çağrı hata alır |
| `kMaxBatch` | 512 | Yolculuk başına çağrı/change/yazma/lease/okuma |
| `kRenewEvery` | 10 s | Lease yenileme periyodu (lease'ler home'da 30 sn yaşar) |
| `kRefusedFor` | 60 s | Bir home yazmaları bu kadar reddedebilir, sonra onlardan vazgeçilir |
| `kRefusedPause` | 1 s | Bir retten ya da 503'ten sonra düzenli yolculukların arası |
| `kFlushFor` | 30 s | `flush_all`'ın durdurmada ne kadar sürdüğü |
| `kPartPause` | 500 ms | Home'un yazmalarının bir parçasını yaptığı (`written`) bir yolculuktan sonraki düzenli yolculuğa kadar: ötekiler ve null ile cevapladığı çağrılar yeniden gelir |
| `kTripThreads` / `kTripsToHome` | 16 / 3 | Aynı anda düzenli yolculuk, ve tek home'a |
| `kSlowTripThreads` / `kSlowTrip` | 16 / 2 sn | Son yolculuğu bu kadar süren oyunların yolculukları, bir home'a `kTripsToHome` tane |
| `kUnansweredTrips` / `kRestFor` | 3 / 10 sn | Üst üste bu kadar yolculuğu ulaşıp cevap almayan oyun, home birine cevap verene kadar (`homes::answered_since`) ve en çok bu süre dinlenir. Home'un kendisi için (`tell_home`) her oyun, home birine cevap verene kadar bir kez sayılır |
| `network::kMaxCallList` | 400 KB | Bir yolculuktaki yazma, değişiklik ve çağrılar |
| `kIdleLease` | 30 s | Bu süre dokunulmayan tutulan veri eve gider |
| `kCooldown` | 1 s | Home veriyi geri aldıktan sonra odalar ona bu süre boyunca ağ üzerinden ulaşır (her tekrarda ikiye katlanır, en fazla 32 katı) |
| `kMaxHeldBytes` | 512 MB | Bu sunucudaki tüm oyunlar için tutulan oyuncu verisinin belleği; üstündeyken bir oyuna bir megabayt kalır |
| `kMaxLook` (`merge_set` içinde yerel) | 256 | Birleştirme için önceki set'ten sonraki kaç bekleyen yazmanın incelendiği |
| `taken` penceresi | 1 dakika, en fazla üs 5 | Tekrarlanan geri almalar cooldown'u uzatır |
| `revoked` belleği | 1 dakika, `kMaxRevoked` = 10000 token | İptal edilen bir token bu süre boyunca hatırlanır |
| uyarı eşiği | dakikada 3 başarısız yolculuk (`kFailedTrips`) | "trips home" uyarısını yükseltir |
| Rapor periyodu | 60 s | `run`'dan log satırları |

## Isıran şeyler

- **Kilit sırası.** `games_mutex`, sonra `Game::mutex`. `report` ve `run` buna uyar. `trip` önce `game.trip`'i, sonra kısa süreliğine `game.mutex`'i alır; ağ çağrısı sırasında `game.mutex`'i asla tutmaz. `game.mutex` tutarken `trip` çağırmayın (başka bir yolculukla kilitlenir (deadlock) ve ağ çağrısı herkesi bloklar). Bir çağrının `done`'ı da asla `game.mutex` altında çağrılmaz: onu kendisi alabilir (`over_network` içinde bir kopya saklar). Cevapları toplayın ve `tell`'e verin.
- **Yazma sırası sözleşmedir.** Yazmalar numara taşır; bir oyuncu ancak hakkında geride hiçbir şey kalmadığında istenir; bir çağrı kendinden önceki yazmalarla ya da onlardan sonra gider (`after`) ve sonrakileri beklemez. Bir lease ancak son değişikliğinden sonra geri verilir (`releasing`). Bir yazmayı asla `trip` dışında göndermeyin.
- **Tuttuğunuzu sayın.** `waiting`, `asked`, `coming`, `copies` ve `held` içindeki her şey bayt sayımlarındadır. `add_write`, `set_answer` ve diğerlerini kullanın; elle değiştirilen bir map sayımları kalıcı olarak bozar.
- **`sending_upto`.** Bir yazma yolculuğa çıktıktan sonra birleştirilmemeli ya da düzenlenmemelidir. `add_change` ve `merge_set` ikisi de bunu kontrol eder.
- **`written` ve `arrived`.** Bu sunucunun bir yazmasının dokunduğu bir kopya, o yazmadan eski bir home cevabıyla üzerine yazılmamalıdır. Bir cevabı saklayan her yeni kodda `written <= arrived` (ya da `trip` içinde `<= max(last, arrived_before)`) kontrol edin.
- **Kopya anahtar biçimi** birkaç yerde geri ayrıştırılır. `trip`, `apply`, `changed`'i değiştirmeden `copy_key`'i değiştirmeyin.
- **Delete kontrol etmeden true cevaplar** (`answer_now`) ve sürümsüz bir set hemen `n: 0` cevaplar. Home yazmayı sonradan reddederse (örneğin kota yüzünden) oda bunu asla öğrenmez; yalnızca yolculuğun logları gösterir. Çok fazla şey beklediği ya da çok bellek kapladığı için atılan yazmalar ise hata döndürür.
- **Bir ret son değildir.** Home cevap vermediğinde, reddettiğinde de bir dakika boyunca yazmalar sırada kalır. Kapalı bir home, `waiting`'in `kMaxWaiting`'e ya da `kMaxWaitingBytes`'a kadar büyümesine yol açar. Çağrılar onunla beklemez: yolculukla birlikte ya da `kCallWait` sonra hata alırlar.
- **Bir metin UTF-8 olmayabilir.** Bir oyunun kodu bir harfi ortasından kesebilir. Değerleri `core::text_size` ile ölçün; düz bir `dump()` onlarda fırlatır ve sırayı durdururdu.
- **Tutulan veriye hem oda hem home yazar.** Home `take` ya da `apply` ister; `release` ile `take` ayrıca bir cooldown koyar, böylece odalar lease'i ileri geri oynatmaz (ping-pong).
- **`revoked` map'i** bir yarış durumunu (race) ele alır: bir `take`, lease cevabından önce gelebilir. `take_in`'i değiştirirseniz revoked kontrolünü cevabı okuduktan sonra tutun.
- **`run` oyunları** yalnızca kimse `shared_ptr`'ı tutmuyorsa siler. Uçuştaki bir oda çağrısı bir tane tutar, bu yüzden bir oyun onun altından silinmez.
- **`flush_all` kapanışta bir kez çalışır**, en çok 30 saniye; daha uzun süre uzakta kalan bir home bekleyen yazmaları hiç almaz.
- `run_held` kotayı `game.space` ile yalnızca bir ipucu olarak kontrol eder; yanlış olabilir (home karar verir).
- **Bekleyen bir `data` çağrısı**, lease gelince tutulan veri üzerinde çalışır; kuyruğa alınmış bir data çağrısının home'a gittiğini varsaymayın.

## Nasıl değiştirilir

1. **Yeni bir önbelleğe alınmış okuma ekleme** (diyelim yeni bir `foo.get` modülü): `is_read`'e ekleyin; `foo` modülünün bir yazması yapıldığında (özel) `apply`'ın kopyasını güncellemesini sağlayın, ya da home cevap verene kadar eski değerini korumasına izin verin (home cevabı kontrol edilsin diye `written` ayarlayın); home onu itiyorsa `changed`'e bir dal ekleyin; `trip`'in onu yeniden okuyabildiğinden emin olun (anahtarı `module.name <json>` olmalı).
2. **Yeni bir anlık yazma ekleme** (home'dan önce cevaplayan): `answer_now`'a oda kodunun beklediği cevap şekliyle bir case ekleyin ve kopyalar onu göstersin diye özel `apply`'a bir case ekleyin. Tekrarları katlanabiliyorsa (realtime.set gibi) `merge_set` gibi bir birleştirme yazın ve `last_set` benzeri bir muhasebe kullanın; yolculuktan sonra numaraları `trip`'in `last_set` için yaptığı gibi kaldırın.
3. **Yeni bir tutulan veri işlemi ekleme** (`increment` gibi): `run_held`'e bir dal ekleyin: doğrulayın, yeni değeri hesaplayın, baytları `count_held` ile ve `game.space`'i güncelleyin, `add_change` çağırın. Sonra home onu çağırabiliyorsa public `apply`'da buna izin verin (`name != "set" && ...` kontrolü).
4. **Bir sınırı değiştirme**: dosyanın başındaki sabiti düzenleyin; `kMaxBatch`'in home rotası `/api/network/rooms/batch`'in kabul ettiği değer olması gerektiğini unutmayın: `network.cpp` içindeki `home_batch`'in kendi `kMaxBatch = 512`'si vardır ve `writes`, `reads`, `changes`, `calls` ya da `leases` dizisi daha büyük olan isteği reddeder. İkisini birlikte yükseltin.
5. **Yolculuğa bir alan ekleme**: `trip` içinde (ya da `look_after`'ın `extra`'sında) `extra`'ya koyun, `network::call`'dan sonra cevabını okuyun ve `network.cpp` içindeki home'un `home_batch` rotasına karşılık gelen okumayı ekleyin.
