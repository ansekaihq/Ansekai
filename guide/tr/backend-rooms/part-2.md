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
                       immediate()  (held data, copy)  --- hit -->  answer now
                                                       |
                  later==false or answer_now()  ----> run_call()  (inline, caller thread)
                  other write/cache/etc, later  ----> ask_later()  (future, next trip)
                  read or data, later           ----> waiting_pool() thread runs run_call()

run_call():
  module=="data"  -> held? run_held()      else take_lease() (one trip) then run_held()
  read            -> copy? return it       else ask() (trip) then store a copy
  simple write    -> apply() to copies, push into game.waiting (merge_set may fold it)
  anything else   -> ask() (trip with all writes before it)

background thread remote_data::run():  every 20 ms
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
Aşağıdaki tabloya bakın. Şunlardır: `kRound`, `kFresh`, `kPushedFresh`, `kForgetAfter`, `kMaxCopies`, `kMaxWaiting`, `kMaxBatch`, `kRenewEvery`, `kRefusedFor`, `kRefusedPause`, `kFlushFor`, `kFailedTrips`, `kTripThreads`, `kTripsToHome`, `kIdleLease`, `kCooldown`, `kMaxHeldBytes`.

#### `struct Copy`
Önbelleğe alınmış bir okuma cevabı. Alanlar: `answer` (json cevap), `read_at` (bir odanın onu son okuduğu zaman; unutma ve çıkarma (evict) için kullanılır), `written` (bu sunucunun ona dokunan son yazmasının numarası; home'dan gelen ve bu yazmadan eski olan bir cevap onun üzerine yazmamalıdır), `revision` (kopya yapıldığı andaki Realtime Database revizyonu ya da Cache/Data damgası (stamp); itilen bir değişiklik ancak bunun üstündeyse daha yenidir), `pulled_at` (home'dan en son yeniden okunma zamanı). `apply` ve `run_call` tarafından oluşturulur; `trip` ve `changed` tarafından değiştirilir.

#### `struct Write`
Home'u bekleyen bir yazma. Alanlar: `number` (bu oyunda genel sıra numarası, 1'den başlar), `room`, `module`, `name`, `arguments`. `Game::waiting` içinde yaşar. Tutulan veride bir değişiklik de bir `Write`'tır (module `data`, name `change`), bkz. `add_change`.

#### `struct Held`
Bu sunucunun tuttuğu tek bir oyuncunun verisi. `token` (home'dan gelen lease id'si), `entries` (anahtar -> (değer, sürüm)), `used_at` (son dokunuş), `next_change` (sayaç; home her değişikliği bununla bir kez ve sırayla yazar; lease'in `seq` değerinden sonra başlar), `bytes` (girdilerinin boyutu).

#### `held_bytes` (atomic int64)
Bu sunucuda tüm oyunlar için tutulan toplam bayt. `take_lease` içinde `kMaxHeldBytes` ile karşılaştırılır; `drop_held`, `run_held`, `take_lease` içinde ayarlanır.

#### `trips`, `failed_trips`, `slowest_trip`, `given_up` (atomik)
Son `report()`'tan beri sayaçlar. `trip` artırır; `report` onları `exchange(0)` ile sıfırlar. `slowest_trip` milisaniyedir ve compare-exchange döngüsüyle güncellenir (en büyüğü tutar). `given_up`, bir home'un çok uzun süre reddettiği yazmaları sayar.

#### `whole(answer, name, otherwise)`
Bir cevabın tam sayısı ya da alan yoksa veya başka türdense yerine geçen değer.

#### `size_of(key, value)`
`key.size() + value.dump().size()` değerini bayt olarak döndürür. Bu dosya depolamayı böyle sayar. Maliyet: her seferinde değeri serileştirir.

#### `struct Game`
Bir oyunun bu sunucudaki her şeyi. Alanlar:
- `home`, `id`: `game_of` içinde bir kez yazılır, sonra kilitsiz okunur.
- `mutex`: kopyaları, waiting'i, held'i ve geri kalanı korur.
- `copies` (map anahtar -> Copy), `waiting` (Write deque'su), `next_number`, `arrived` (bu numaraya kadar her yazma home'a ulaştı), `refreshed_at`.
- `held` (oyuncu -> Held), `cooldown` (oyuncu -> oyuncunun verisine ağ üzerinden ulaşılacağı zamana kadar; çünkü home onu geri aldı), `renewed_at`.
- `sending_upto`: bu numaraya kadar olan yazmalar bir yolculuktadır ve artık değiştirilmemelidir.
- `last_change` (slot "token key" -> bekleyen change'in numarası), `last_set` (yol -> bekleyen `realtime.set`'in numarası): yazmaları birleştirmek için kullanılır.
- `struct Asked { json call; shared_ptr<promise<json>> answer; }` ve `asked` (cevap isteyen çağrılar) ile `leases` (lease istekleri, bunlar da `Asked`) deque'leri.
- `revoked` (token -> bitiş zamanı): home'un, cevap buraya ulaşmadan önce geri aldığı lease'ler.
- `space`: home'un son lease ile bildirdiği, hesabın hâlâ kaydedebileceği bayt; hiç lease olmadan önce -1.
- `taken` (oyuncu -> (sayı, son zaman)): home'un oyuncunun verisini son zamanlarda kaç kez geri aldığı.
- `releasing`: geri verilecek lease'lerin token'ları, son yazmaları taşıyan yolculukla giderler.
- `refused_since`: home'un ne zamandan beri cevap verip yolculukları almadığı; `pause_until`: bir retten sonra düzenli yolculuklar o ana kadar bekler.
- `working` (atomik): bir thread bu oyunun düzenli yolculuğunu yapıyor.
- `trip` (mutex): aynı anda tek yolculuk, böylece yazmalar sırayla ulaşır.

#### `games_mutex`, `games`
Genel kayıt defteri, anahtar `game_key`'den gelir. Yorum satırı home'un neden anahtarın parçası olduğunu açıklar: home olduğu konusunda yalan söyleyen bir üye, gerçek home ile hiçbir şey paylaşmaz.

#### `game_key(home, game_id)`
`home + "\n" + game_id`. Özel yardımcı fonksiyon.

#### `game_of(home, game_id)`
`Game`'i `games_mutex` altında bulur ya da oluşturur ve bir `shared_ptr` döndürür. Çağıranlar: `call`, `run_call`. Shared pointer önemlidir: `run` yalnızca kimsenin tutmadığı bir oyunu siler (`use_count() > 1` kontrolü).

#### `copy_key(module, name, arguments)`
Bir kopyanın anahtarını üretir: `module.name <arguments dumped>`, örneğin `realtime.get ["players/1"]`. Başka kod bunu `find('.')` ve `find(' ')` ile geri ayrıştırır (bkz. `trip`, `apply`, `changed`), bu yüzden biçim aynı kalmalıdır.

#### `is_read(module, name)`
`realtime.get`, `realtime.list`, `data.get`, `data.list`, `cache.get` için true. Kopyalardan yalnızca bunlar karşılanır.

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
- Bir lambda `change(values, key, value)` bir nesnede bir anahtarı siler ya da ayarlar (yazma bir delete ise siler).
- 0. argümanda string yol olan `realtime`: `realtime.get [path]`'e dokunur (delete'te ya da değer yoksa null). Sonra diğer her `realtime.` kopyasını dolaşır: parent'ı yolu kapsayan bir `realtime.list`'te anahtar nesnesinde değiştirilir ve `written` ayarlanır; yolun üstündeki ya da altındaki bir `realtime.get`'te yalnızca `written` ayarlanır (değeri bilinmez, bu yüzden home bu yazmadan sonra cevap verene kadar eski değeri tutar; `trip`, home'un cevabını yalnızca `written <= max(last, arrived_before)` iken kabul eder).
- 2+ argümanlı `data`: `data.get [player,key]`'e dokunur ve varsa `data.list [player]`'ı düzenler.
- 1+ argümanlı `cache`: oyuncu, delete için 1. argümandan, set için options nesnesinden (`player`) gelir; `cache.get [key]` ya da `[key, player]`'a dokunur.
Uç durum: anahtarlarda `core::parse_json` kullanılır, böylece kötü bir anahtar atılmış (discarded) bir değer verir ve exception fırlatmaz.

#### `is_change(write)`
`data.change` için true: tutulan verinin bir değişikliği. Home bunları diğer yazmalardan önce alır.

#### `trip(Game&, json extra, bool refresh)`
Dosyanın kalbi. Home'a tek bir yolculuk. Home'un cevap json'unu, yolculuk başarısız olduysa `{"error": ...}` ya da gönderecek bir şey yoksa boş bir nesne döndürür.
Adımlar:
1. `game.trip`'i alır (oyun başına aynı anda tek yolculuk). Cevapsız çağrılardan sonra dinlenen bir home'a (`network::homes::may_ask`) sorulmaz: bekleyen çağrılar ve lease'ler cevap vermediğini hemen duyar, yazmalar sırada kalır.
2. `game.mutex` altında: bekleyen yazmaları `changes` (data change'leri) ve `writes` (geri kalanı; room/module/name/arguments olarak) içine kopyalar; en çok `kMaxBatch` tane ve en çok `network::kMaxCallList` bayt, böylece yolculuk HTTP üzerinden bir çağrıya da sığar; `last` alınan son yazmanın numarasıdır. `sending_upto` değerini en az `last` yapar, böylece artık birleştirilmezler. `asked` çağrılarını (ve promise'lerini) aynı sınırlarla taşır. İki şey yalnızca bekleyen tüm yazmalar bu yolculuktaysa (`all_writes`) gider: geri verilecek lease'ler, çünkü home biten bir lease'in değişikliğini almaz; ve lease istekleri, çünkü bir lease ondan önce yapılan her yazmadan sonra gitmelidir. Lease geri veren bir yolculuk yenisini istemez, yoksa home aynısını yeniden verip hemen ardından bitirirdi. `refresh` ise: `kForgetAfter` süredir okunmayan kopyaları bırakır ve `pulled_at` değeri `kPushedFresh`'ten eski olan her kopyayı `reads`'e ekler (module, name ve argümanları anahtardan geri ayrıştırır), sonra `refreshed_at` ayarlanır.
3. Gönderecek bir şey yok: boş bir nesne döndürür.
4. `extra`'yı `game`, `changes`, `writes`, `reads`, `calls`, `leases` ile doldurur ve `ansekai::rooms::network::call(game.home, "/api/network/rooms/batch", extra)` çağırır. `extra` `renew` taşıyabilir ({keep, release} token listeleri). Home'un cevap verip vermediğini `network::homes::asked`'a söyler.
5. Sayaçları günceller. `settle` lambda'sı promise'leri çözer: bekleyen her çağrı `answers[index]` ya da `{"error": ...}` alır; her lease `leases[index]` ya da null alır.
6. Başarısızlıkta: hepsini gövdedeki hata metniyle (ya da "the home of the game didn't answer") çözer ve bırakılan token'ları sıraya geri koyar. Cevap yok (durum 0) ve 503 (meşgul ya da veritabanı yok): yazmalar sonraki yolculuk için kalır. Başka bir ret: onlar da kalır, home fikrini değiştirmek üzere olabilir (yeni anahtarlar, saatler, bir anlık hata). İlk ret loglanır, düzenli yolculuklar bir saniye durur (`kRefusedPause`) ve yalnızca retle geçen bir dakikadan (`kRefusedFor`) sonra yazmalardan vazgeçilir, bu loglanır ve bir uyarı için sayılır. `{"error": ...}` döndürür.
7. Başarıda: çözer, token'ı `gone` içinde olan tutulan veriyi bırakır (home o veriye kendisi ihtiyaç duydu, buradaki kopya eskidir), gönderilen yazmaları ve `last`'e kadarki `last_set`/`last_change` yuvalarını kaldırır, `arrived`'ı ilerletir, sonra yeniden okunan cevapları kopyalara yalnızca kopya bu yolculuktan sonra yazılmadıysa (`written <= max(last, arrived_before)`), cevapta hata yoksa ve revizyon (cevapta realtime için `revision`, diğerleri için `stamp`) kopyanınkinden eski değilse saklar.
Çağıranlar: `ask`, `take_lease`, `look_after`, `flush_all`.
Ters gidebilecekler: bir anahtar bozuksa anahtarın `json::parse`'ı fırlatır (çağıranlar exception'ları yakalar). Ağ çağrısı thread'i bloklar (`game.mutex` altında değil, ama `game.trip` altında).

#### `ask_later_locked(game, call)` / `ask_later(game, call)`
Bir çağrıyı yeni bir promise ile `game.asked` içine koyar ve onun `shared_future`'ını döndürür. `_locked` biçimi çağıranın `game.mutex`'i tuttuğunu bekler; diğeri kendisi alır. Cevap bir sonraki yolculukla gelir.

#### `run_held` (ileri bildirim, sonra tanımlanır)
Gerekli, çünkü `ask` onu tanımından önce çağırır.

#### `with_plain_ids(module, name, arguments)`
Bir çağrının argümanları, oyuncu id'leri küçük harfle (`db::id`): `data`'nın ilk argümanı, `cache`'in oyuncusu. Bir oyuncunun burada tek adı vardır; iki ad altında verisi iki kez tutulur ve sonuncusu kazanırdı. Id olmayan bir şey hiç kimsenin id'si olur ve `call` onun için yolculuk yapmadan "no such player in this game" cevabını verir.

#### `ask(game, call)`
Burada bekleyen bir çağrı. String oyunculu `data` modülü için: kilit altında, oyuncunun verisi şimdi burada tutuluyorsa hemen `run_held` çalıştırır (göndermek yerine). Aksi halde çağrıyı kuyruğa alır, sonra `trip(game, {}, false)`'i kendisi çağırır (başka kimse yolculukta değilse çağıran thread yolculuğu yapar; başka bir yolculuk sürüyorsa `game.trip` üzerinde bekler ve o yolculuk ya da sonraki çağrıyı alır) ve future'ı bekler. Diğer modüller için: kuyruğa al, yolculuk yap, bekle. Çağıranlar: `run_call`.

#### `error_of(text)`
`{"error": text}` döndürür.

#### `add_change(game, room, player, held, key, value)` (çağıran mutex'i tutar)
Tutulan veri değişikliğini home için kaydeder. `{token, seq, player, key, op: "set"|"delete", value?}` oluşturur; burada `seq = held.next_change++`. Birleştirme kuralı: aynı slot (`token + " " + key`) hâlâ bekleyen ve `sending_upto`'dan yeni (yolculukta olmayan) bir change'e sahipse, onun argümanları bu yeni change ile değiştirilir (`waiting` üzerinde `Write::number`'a göre `lower_bound` ile ikili arama). Bu yüzden her tick değişen bir anahtar yalnızca son değerini gönderir. Aksi halde `next_number++` ile yeni bir `Write` eklenir ve `last_change`'e kaydedilir.
Değiştirilen bir change yeni `seq`'i alır, yani eski seq atlanır (home yalnızca numaranın o anahtar için yazdığı sonuncudan büyük olmasına bakar).

#### `merge_set(game, write)`
Aynı yolun `realtime.set`'i için aynı fikir: aynı yolun sonraki bir set'i bekleyen set'in yerini alır. Birleştiği yazmanın numarasını ya da `nullopt` döndürür.
Reddettiği durumlar: string yollu `realtime.set` değilse; yol için bekleyen set yoksa ya da zaten yolculukta ise (`last <= sending_upto`); önceki yazma bulunamıyorsa ya da ondan sonra `kMaxLook` (256) yazmadan fazlası duruyorsa; ya da ondan sonraki herhangi bir yazma, onun üstündeki ya da altındaki bir yolun realtime yazması ise (home bunları sırayla görmelidir). Birleştirince önceki yazmanın `room` ve `arguments` alanlarını değiştirir ve onun numarasını döndürür.

#### `drop_held(game, held)`
Tutulan bir oyuncuyu `game.held`'den çıkarır (veri eve gider), baytlarını `held_bytes`'tan düşer, `last_change` slotlarını (anahtarı `token + " "` ile başlayanları) kaldırır, sonraki iterator'ı döndürür. Çağıranlar mutex'i tutmalıdır. Çağıranlar: `take_lease`, `take`, `run`, `flush_all`.

#### `run_held(game, room, player, held, name, arguments)`
Tutulan veri üzerinde bellekte `ansekai.data`, home ile aynı kurallarla; böylece kod bir fark görmez. Çağıran mutex'i tutar. `held.used_at` ayarlanır.
- `list`: tüm girdileri nesne olarak döndürür.
- Anahtar 1. argümandan gelir ve `ansekai::data::valid_key`'i geçmelidir, yoksa `invalid_key_name`.
- `get`: değer ya da boş.
- `game.waiting.size() >= kMaxWaiting` ise: "the home of the game is too far behind, the write was dropped" hatası.
- `delete`: 2. argümanda isteğe bağlı sürüm; yalnızca sürüm eşleşirse (ya da verilmediyse) siler. Baytları serbest bırakır (biliniyorsa `game.space`'ten de), `add_change(... nullopt)` çağırır. `{"n":1,"values":{"1": removed}}` döndürür.
- `set`: değer 2. argümandan; `data::storable`'ı geçmeli ve dump edildiğinde en fazla `data::kMaxValueSize` olmalı, yoksa `value_too_large`. 3. argümanda isteğe bağlı sürüm: 0 "yalnızca yoksa", bir sayı "yalnızca sürüm eşitse" demektir, aksi halde `version_conflict`. Sayı olmayan bir sürüm -1 sayılır, bu hiçbir gerçek sürümle eşleşmez, yani her zaman `version_conflict` verir.
- `increment`: miktar 2. argümandan (varsayılan 1), sonlu olmalı (`invalid_amount`); mevcut değer bir sayı olmalı (`not_a_number`); hiçbir double'ın tutamayacağı bir toplam da `not_a_number` verir; sonuç tam sayıysa ve 9e15'ten küçükse integer, değilse double olarak saklanır.
- Başka herhangi bir ad: "there is no such call".
- `data::kMaxKeysPerPlayer`'ı aşan yeni bir anahtar `too_many_keys` verir.
- Sürüm yeni anahtar için 1, eskisi için eski+1'dir. `grown` = boyut değişimi; `game.space >= 0` ise (home'un en son bildirdiği hesap kotası) ve büyüme `space`'ten fazlaysa `storage_full` hatası; aksi halde `space` azaltılır (veri küçülürse artırılır). Home değişiklik ulaştığında yeniden kontrol eder.
- `held.bytes`, `held_bytes` günceller, girdiyi saklar, `add_change` çağırır. increment için yeni değeri, diğerleri için `{"n":0,"values":{}}` döndürür.
Çağıranlar: `ask`, `immediate`, `run_call`, public `apply`.

#### `take_lease(game, room, player)`
Bir oyuncunun verisini home'dan alır. Artık `game.held` içindeyse true döndürür.
1. `held_bytes > kMaxHeldBytes` ise: `cooldown[player]` değerini şimdi + `kCooldown` yapar ve false döndürür (oyuncuya ağ üzerinden ulaşılır).
2. `{room, player}` değerini bir promise ile `game.leases` içine iter ve bir yolculuk çalıştırır (önce ondan öncekilerin yazmalarını, sonra lease'i gönderir), sonra cevabı bekler.
3. Cevabın `token`'ında metin yoksa: cooldown ve false.
4. Değişiklik numaraları cevabın `seq` değerinden sonra devam eder. Cevaptaki `space` tam sayıysa okur. Token `game.revoked` içindeyse (home, cevap yoldayken onu geri aldı) silinir, cooldown ayarlanır, false.
5. `entries` ({key, value, version}) değerlerini yeni bir `Held` içine yükler; anahtarsız bir girdi dışarıda kalır.
6. Onun üzerine, `game.waiting` içinde o oyuncu için bekleyen yazmaları (`data.change` ya da o oyuncuyla düz `data.set`/`data.delete`) sırayla yeniden oynatır; çünkü home onlara henüz sahip değildir. Her biri, home yazarken sayacağı gibi bir sürüm sayar.
7. Oyuncu zaten aynı token ile tutuluyorsa (başka bir çağrı bu arada aldıysa) daha yeni girdileri tutar ve true döndürür. Farklı eski bir token `drop_held` ile bırakılır.
8. `held_bytes`'a baytları ekler ve `Held`'i saklar.
Yalnızca `run_call`'dan çağrılır. Bloklayan: çağıran thread bir yolculuğu bekler.

#### `immediate(game, room_id, module, name, arguments)`
Home olmadan cevap, kilit altında: string oyunculu `data` için: tutuluyorsa `run_held`; tutulmuyor ama cooldown'da ise (home şimdilik onu tutuyor) okuma kontrolüne düşer; tutulmuyor ve cooldown yoksa `nullopt` döndürür (bir lease yolculuğu gerekir). Okumalar için: bir kopya varsa `read_at` yenilenir ve cevabı döndürülür. Aksi halde `nullopt`.

#### `waiting_pool()`
8 thread'li ve 1024 kuyruklu, fonksiyon-yerel statik bir `ThreadPool`. Odanın cevabına şu anda ihtiyaç duymadığı çağrıları (`later` okumalar ve data çağrıları) çalıştırır. Kuyruk doluysa `submit` false döndürür; o zaman çağıran çağrıyı inline çalıştırır.

#### `run_call` (bildirim, sonra tanım)
`call`'dan önce bildirilir, ondan sonra (ikinci bir anonim namespace bloğunda) tanımlanır. Bir çağrının asıl işini her zaman çağıran thread üzerinde yapar. Bkz. "Baştan sona nasıl çalışır". Ayrıntı:
- String oyunculu `data`: tutuluyorsa `run_held`. Değilse ve cooldown'da değilse `take_lease` (beklenen süreyi mikrosaniye olarak ölçer), sonra tutulan veri üzerinde çalıştırır. Lease başarısız olursa devam eder ve çağrı ağ üzerinden normal bir çağrı olur.
- Okuma: kopya isabeti onu döndürür. Iskalama (miss): `ask` (bir yolculuk) ve cevap `error`'suz bir nesneyse kopya saklanır; `copies.size() >= kMaxCopies` ise önce en az yakın zamanda okunan kopya çıkarılır (`read_at`'e göre `min_element`). Bu arada gelen bu sunucuya ait bir yazma daha yenidir: cevap kopyanın yerini yalnızca kopya yeniyse ya da `written <= game->arrived` ise alır. Kopyanın cevabını ve beklenen süreyi döndürür.
- `answer_now` yazmaları: verinin bu arada burada alınmadığını yeniden kontrol eder (alındıysa onun yerine tutulan veri üzerinde çalıştırır). `waiting.size() >= kMaxWaiting` ise: hata, yazma atıldı. Bir `Write` oluşturur (numara 0), `merge_set` dener; birleşirse birleşilen numarayla yazmayı `apply` eder ve döner. Değilse `next_number++` alır, `apply` eder, `realtime.set` için `last_set`'i kaydeder, `waiting`'e iter. Anlık cevabı döndürür.
- Başka her şey: oda ve çağrıyla `ask`, bu ondan önceki tüm bekleyen yazmaları gönderir. Cevabı ve beklenen mikrosaniyeyi döndürür.
Uç durum: `answer_now` dalında `realtime.set` için `arguments[0]` okunur; `merge_set` ve `apply` string olmayana karşı korunur, ama bu satır muhtemelen boş bir dizinin `arguments[0]`'ında `is_string()` kontrol eder (belirsiz: `realtime.set`'te boş `arguments`, bir json dizisinde tanımsız erişim olurdu; bu, çağıranın her zaman bir yol vermesine bağlı bir risktir).

#### `ansekai::rooms::remote_data::call(...)` (public)
Bir odadan giriş noktası. Id'leri küçük harfle yazar (`with_plain_ids`), oyunu alır, `immediate` dener (`{value, 0, {}}` döndürür). `later` false ise ya da çağrı anlık bir yazma ise `run_call`'ı inline çalıştırır. `later` ise ve çağrı bir okuma değilse ve `data` değilse (yani home'a ihtiyaç duyuyorsa): `ask_later`'dan `Answer{nullptr, 0, future}` döndürür (cevabı bir sonraki yolculuk getirir; odanın kodu devam eder). Aksi halde (okumalar ve data) `run_call`'ı `waiting_pool`'a gönderir ve bir future döndürür; havuz doluysa inline çalıştırır. Havuz işi içindeki bir exception `{"error": "the call failed: ..."}` olur.
Çağıran: `rooms.cpp` içindeki `call_home`.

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
Kendi thread'inde arka plan döngüsü (`main.cpp` içinde bir `jthread`). Stop token'lı bir `condition_variable_any` kullanarak her `kRound`'da (20 ms) uyanır. Her turda:
1. Her dakika (try/catch): `report()`'u yazdırır, eskiyen lease'leri unutur (`leases::forget_stale`) ve `ansekai::data::leases::report()`'u (lease sahibi tarafın satırları) boş değilse stderr'e yazdırır.
2. `games_mutex` altında: kimsenin tutmadığı (`use_count() <= 1`), bekleyeni, kopyası, tutulan verisi, çağrısı ve alınacak ya da geri verilecek lease'i olmayan oyunları siler; kalanları toplar.
3. Her oyunun `look_after`'ını, zaten biri yolda değilse (`working`), `kTripThreads` thread'lik bir havuza verir. Şeritler oyunlar, grup home'dur ve bir home'un aynı anda `kTripsToHome` thread'i vardır: yavaş ya da gitmiş biri yalnızca kendi oyunlarını bekletir. Exception'lar loglanır ("copies of rooms failed").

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
| `kMaxBatch` | 512 | Yolculuk başına çağrı/change/yazma/lease/okuma |
| `kRenewEvery` | 10 s | Lease yenileme periyodu (lease'ler home'da 30 sn yaşar) |
| `kRefusedFor` | 60 s | Bir home yazmaları bu kadar reddedebilir, sonra onlardan vazgeçilir |
| `kRefusedPause` | 1 s | Bir retten ya da 503'ten sonra düzenli yolculukların arası |
| `kFlushFor` | 30 s | `flush_all`'ın durdurmada ne kadar sürdüğü |
| `kTripThreads` / `kTripsToHome` | 16 / 3 | Aynı anda düzenli yolculuk, ve tek home'a |
| `network::kMaxCallList` | 400 KB | Bir yolculuktaki yazma, değişiklik ve çağrılar |
| `kIdleLease` | 30 s | Bu süre dokunulmayan tutulan veri eve gider |
| `kCooldown` | 1 s | Home veriyi geri aldıktan sonra odalar ona bu süre boyunca ağ üzerinden ulaşır (her tekrarda ikiye katlanır, en fazla 32 katı) |
| `kMaxHeldBytes` | 256,000,000 | Bu sunucudaki tüm oyunlar için tutulan oyuncu verisinin baytı |
| `kMaxLook` (`merge_set` içinde yerel) | 256 | Birleştirme için önceki set'ten sonraki kaç bekleyen yazmanın incelendiği |
| waiting pool | 8 thread, kuyruk 1024 | `later` okumalar ve data çağrıları için thread'ler |
| `taken` penceresi | 1 dakika, en fazla üs 5 | Tekrarlanan geri almalar cooldown'u uzatır |
| `revoked` belleği | 1 dakika | İptal edilen bir token bu süre boyunca hatırlanır |
| uyarı eşiği | dakikada 3 başarısız yolculuk (`kFailedTrips`) | "trips home" uyarısını yükseltir |
| Rapor periyodu | 60 s | `run`'dan log satırları |

## Isıran şeyler

- **Kilit sırası.** `games_mutex`, sonra `Game::mutex`. `report` ve `run` buna uyar. `trip` önce `game.trip`'i, sonra kısa süreliğine `game.mutex`'i alır; ağ çağrısı sırasında `game.mutex`'i asla tutmaz. `game.mutex` tutarken `trip` çağırmayın (başka bir yolculukla kilitlenir (deadlock) ve ağ çağrısı herkesi bloklar). Veri tutulurken `ask`, bilerek kilidin içinden döner.
- **Yazma sırası sözleşmedir.** Yazmalar numara taşır; bir lease isteği yalnızca önceki tüm bekleyen yazmalardan sonra gider (`all_writes`); bir `ask` kendinden önceki yazmalarla gider. Bir lease ancak son değişikliğinden sonra geri verilir (`releasing`). Bir yazmayı asla `trip` dışında göndermeyin.
- **`sending_upto`.** Bir yazma yolculuğa çıktıktan sonra birleştirilmemeli ya da düzenlenmemelidir. `add_change` ve `merge_set` ikisi de bunu kontrol eder.
- **`written` ve `arrived`.** Bu sunucunun bir yazmasının dokunduğu bir kopya, o yazmadan eski bir home cevabıyla üzerine yazılmamalıdır. Bir cevabı saklayan her yeni kodda `written <= arrived` (ya da `trip` içinde `<= max(last, arrived_before)`) kontrol edin.
- **Kopya anahtar biçimi** birkaç yerde geri ayrıştırılır. `trip`, `apply`, `changed`'i değiştirmeden `copy_key`'i değiştirmeyin.
- **Delete kontrol etmeden true cevaplar** (`answer_now`) ve sürümsüz bir set hemen `n: 0` cevaplar. Home yazmayı sonradan reddederse (örneğin kota yüzünden) oda bunu asla öğrenmez; yalnızca yolculuğun logları gösterir. `kMaxWaiting` yüzünden atılan yazmalar ise hata döndürür.
- **Bir ret son değildir.** Home cevap vermediğinde, reddettiğinde de bir dakika boyunca yazmalar sırada kalır. Kapalı bir home, `waiting`'in `kMaxWaiting`'e kadar büyümesine yol açar.
- **Bir metin UTF-8 olmayabilir.** Bir oyunun kodu bir harfi ortasından kesebilir. Değerleri `core::text_size` ile ölçün; düz bir `dump()` onlarda fırlatır ve sırayı durdururdu.
- **Tutulan veriye hem oda hem home yazar.** Home `take` ya da `apply` ister; `release` ile `take` ayrıca bir cooldown koyar, böylece odalar lease'i ileri geri oynatmaz (ping-pong).
- **`revoked` map'i** bir yarış durumunu (race) ele alır: bir `take`, lease cevabından önce gelebilir. `take_lease`'i değiştirirseniz revoked kontrolünü cevabı okuduktan sonra tutun.
- **`run` oyunları** yalnızca kimse `shared_ptr`'ı tutmuyorsa siler. Uçuştaki bir oda çağrısı bir tane tutar, bu yüzden bir oyun onun altından silinmez.
- **`flush_all` kapanışta bir kez çalışır**, en çok 30 saniye; daha uzun süre uzakta kalan bir home bekleyen yazmaları hiç almaz.
- `run_held` kotayı `game.space` ile yalnızca bir ipucu olarak kontrol eder; yanlış olabilir (home karar verir).
- **`data` için `ask`**, lease bu arada geldiyse tutulan veri üzerinde çalışabilir; kuyruğa alınmış bir data çağrısının home'a gittiğini varsaymayın.

## Nasıl değiştirilir

1. **Yeni bir önbelleğe alınmış okuma ekleme** (diyelim yeni bir `foo.get` modülü): `is_read`'e ekleyin; `foo` modülünün bir yazması yapıldığında (özel) `apply`'ın kopyasını güncellemesini sağlayın, ya da home cevap verene kadar eski değerini korumasına izin verin (home cevabı kontrol edilsin diye `written` ayarlayın); home onu itiyorsa `changed`'e bir dal ekleyin; `trip`'in onu yeniden okuyabildiğinden emin olun (anahtarı `module.name <json>` olmalı).
2. **Yeni bir anlık yazma ekleme** (home'dan önce cevaplayan): `answer_now`'a oda kodunun beklediği cevap şekliyle bir case ekleyin ve kopyalar onu göstersin diye özel `apply`'a bir case ekleyin. Tekrarları katlanabiliyorsa (realtime.set gibi) `merge_set` gibi bir birleştirme yazın ve `last_set` benzeri bir muhasebe kullanın; yolculuktan sonra numaraları `trip`'in `last_set` için yaptığı gibi kaldırın.
3. **Yeni bir tutulan veri işlemi ekleme** (`increment` gibi): `run_held`'e bir dal ekleyin: doğrulayın, yeni değeri hesaplayın, `bytes`, `held_bytes`, `game.space`'i güncelleyin, `add_change` çağırın. Sonra home onu çağırabiliyorsa public `apply`'da buna izin verin (`name != "set" && ...` kontrolü).
4. **Bir sınırı değiştirme**: dosyanın başındaki sabiti düzenleyin; `kMaxBatch`'in home rotası `/api/network/rooms/batch`'in kabul ettiği değer olması gerektiğini unutmayın: `network.cpp` içindeki `home_batch`'in kendi `kMaxBatch = 512`'si vardır ve `writes`, `reads`, `changes`, `calls` ya da `leases` dizisi daha büyük olan isteği reddeder. İkisini birlikte yükseltin.
5. **Yolculuğa bir alan ekleme**: `trip` içinde (ya da `look_after`'ın `extra`'sında) `extra`'ya koyun, `network::call`'dan sonra cevabını okuyun ve `network.cpp` içindeki home'un `home_batch` rotasına karşılık gelen okumayı ekleyin.
