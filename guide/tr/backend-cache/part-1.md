# backend-cache — bölüm 1: hibrit key/value önbellek ve rotaları

## Bu bölüm nedir

Ansekai, oyunlar için bir backend'dir. Bir oyun geliştiricisi Ansekai panelinde bir "oyun" oluşturur ve o oyunun oyuncuları Ansekai sunucusuyla konuşur. Bu modül **cache** (önbellek) modülüdür: küçük bir key/value deposu. Bir oyun (ya da bir plugin, yani sunucuda çalışan bir Luau betiği) bir isim altında JSON değeri kaydedebilir, ona bir yaşam süresi (TTL, time to live) verebilir ve sonra geri okuyabilir. Tipik kullanım: bir sayaç, kısa ömürlü bir token, bir skor tablosu anlık görüntüsü.

Önbellek **hibrittir**. Her key iki **katmandan** (tier) birinde durur ve katmanı her key için oyun seçer:

- `Memory`: hızlı ve küçük. Hesabın planı, sunucu belleğinin bir kısmına sahip olur.
- `Disk`: daha büyük ve biraz daha yavaş. Bir **Kura** deposunda saklanır (Kura = Ansekai nesne deposu; io_uring tabanlı ağ/dosya motoru olan **Tsunagi** üzerine kuruludur). Önbelleğin diskteki baytları hesabın **cloud saves** (bulut kayıtları: Player Data, Realtime Database ve dosyalar) kotasından sayılır. Yani diskteki önbellek aynı alan bütçesini kullanır.

Önbellek yeniden başlatmadan sonra yaşamaz. Başlangıçta disk deposu boşaltılır. Bu bir önbellektir, veritabanı değildir.

Bölüm dört dosyadan oluşur. `cache.hpp` / `cache.cpp` deponun kendisini barındırır (HTTP yok). `routes.hpp` / `routes.cpp` ise oyun istemcileri için (`/api/cache/...`) ve panel için (`/api/game/cache...`) HTTP rotalarını ve bir oyun id'sini hesaba ve plan limitlerine çeviren yardımcıları barındırır.

Aşağıda kullanılan kelimeler: **main** = merkezi sunucu; **node** = filodaki tek bir sunucu (bu önbellek süreç başınadır, yani her node'un kendi önbelleği vardır); **plugin** = sandbox içinde çalışan Luau betiği; **account** (hesap) = oyunlara sahip olan kullanıcı; **plan** = hesabın aboneliği, içinde `cache_memory` ve `cache_disk` sayıları vardır.

## Baştan sona nasıl çalışır

```
startup (main.cpp)           open(path, memory_budget)   -> opens Kura store, wipes old objects
                             add_routes(router)          -> registers HTTP routes
main.cpp (own thread)        run()                       -> removes expired keys, deletes thrown away objects, compacts now and then

client / plugin call
  HTTP POST /api/cache/set  -> http_call -> client_call -> run_call -> cache::set
  WebSocket/other transport -> players/routes.cpp calls client_call directly
  plugin (Luau) in plugins/vm.cpp -> calls cache::get / set / remove / increment directly

cache::set
  lock the stripe of the key (keys written one at a time)
  if only_new and key exists -> Exists
  store_value:
     disk tier? write object into Kura FIRST (no lock held)
     take the big mutex
       find old item, compute size, make room (fit_memory or fit_game + fit_disk)
       cannot fit -> Full, new object deleted
       else make/update the item, counters, expiry
     release the mutex, delete the objects of the write that nobody needs from Kura
  tell rooms::watch::cache_changed (so watchers see the change)
```

`cache.cpp` içindeki veri yapıları (hepsi tek bir global `mutex` altında):

```
items         id -> Item (the owner of every item)
accounts[a]   memory, disk, guarantee, orders (its keys of each tier, the one used last first)
games[g]      usage (memory, disk, keys), orders (the same for the keys of one game)
players[p]    the keys of one player of one game
node          Usage of the whole server
expiries      multimap end-time -> Item (sorted, so the sweep only looks at the front)
garbage       names of disk objects that the thread of run() deletes, under a mutex of its own
```

İki kilit seviyesi vardır: 64 **stripe** (key id'sinin her hash kovası için bir mutex) aynı key'e yapılan yazmaların birbirini beklemesini sağlar; tek `mutex` ise tüm tabloları korur. Kural: disk çalışırken büyük mutex asla tutulmaz. Silinmesi gereken disk nesneleri bir `objects` vektöründe toplanır ve kilit bırakıldıktan sonra silinir (`forget`). Çok sayıda key birden gittiğinde kilit her 500 key'de bir bırakılır (`take_out`) ve nesneleri `run()` thread'ine gider.

## Dosyalar

### `backend/include/ansekai/cache/cache.hpp` — deponun genel API'si

Bu başlık dosyası limitleri, veri tiplerini ve fonksiyonları bildirir. Yalnızca `<cstdint>`, `<optional>`, `<stop_token>`, `<string>`, `<string_view>` include eder. `ansekai::cache` namespace'i içindedir.

#### `kMaxValueSize`
`12 * 1024` bayt. Bir istemcinin yazabileceği en büyük JSON değeri (metin olarak). Bir istek, Player Data gibi 16 KB'tır; bu yüzden 12 KB isteğin geri kalanı için yer bırakır. `routes.cpp` içinde (`run_call`) kullanılır ve 413 `value_too_large` döner.

#### `kMaxTtlSeconds`
30 günün saniye cinsinden değeri. Bir istemcinin isteyebileceği en büyük TTL. `read_write` içinde (routes.cpp) kontrol edilir.

#### `kEntryOverhead`, `kIndexOverhead` ve `kDiskOverhead`
Bir key'in kayıt tutma (bookkeeping) maliyeti, ölçülmüş hali. `kEntryOverhead` (440 bayt) bellekteki bir key içindir. `kIndexOverhead` (580 bayt), diskteki bir key'in yine de bellekte tuttuğudur; deponun onun yerini hatırlaması da içindedir. `kDiskOverhead` (96 bayt), diskteki bir key'in orada adı ve değeri dışında tuttuğudur. `store_value` ve `memory_of` içinde eklenirler, böylece limitler bir key'in gerçekten tuttuğunu sayar.

#### `kMaxPlayerKeys`
1000. Bir oyuncunun bir oyundaki key sayısı. Bunun üstündeki yeni bir key, oyuncunun ilk yaptığı key'in yerini alır.

#### `enum class Tier`
`Memory` ya da `Disk`. Yukarıya bakın. Oyun, her key için bunu seçer.

#### `struct Key`
Üç string: `game` (oyun id'si), `player` (oyuncu id'si; boşsa "tüm oyun" demektir, yani paylaşılan bir key), `name` (key adı). `routes.cpp` içindeki `run_call` ve `plugins/vm.cpp` içinde oluşturulur.

#### `struct Entry`
Bir okuma ya da yazmanın geri verdiği şey: `key` (ad), `value` (JSON metni), `tier`, `expires_at` (1970'ten beri milisaniye, 0 = asla).

#### `struct Owner`
Bir yazmanın hangi hesaba sayıldığı ve planının neye izin verdiği: `account` (kullanıcı id'si), `memory` (garanti edilen bellek payı), `disk` (planın disk payı), `disk_room` (hesabın cloud saves alanında kalan boş yer, diskteki önbellek sayılmadan), `game_disk` (oyunun kendi disk limiti; -1 "planın tamamı" demektir). `owner_of` tarafından oluşturulur.

#### `struct Write`
Bir yazmanın istediği şey: `value` (JSON metni), `tier`, `ttl_seconds` (0 = asla bitmez), `only_new` (key varsa hiçbir şey yapma).

#### `enum class Result`
`Done`, `Exists` (only_new ama key vardı), `NotANumber` (sayı olmayan değerde increment), `Full` (eski key'ler atıldıktan sonra bile yer yok), `Failed` (disk yazımı başarısız).

#### `struct Usage`
`memory`, `disk`, `keys`: sayaçlar (bayt, bayt, adet). `memory`, bellekteki key'leri ve diskteki key'lerin bellekte tuttuğunu içerir.

#### Fonksiyon bildirimleri
`open`, `tier_named`, `tier_name`, `get`, `set`, `increment`, `remove`, `drop_game`, `drop_player`, `game_usage`, `shrink_account`, `shrink_game`, `disk_bytes`, `make_room`, `node_usage`, `memory_budget`, `keeps_promises`, `run`. Her biri aşağıda `cache.cpp` içindeki tanımında açıklanır.

### `backend/include/ansekai/cache/routes.hpp` — rotaların genel API'si

Cache başlığını, `db/database.hpp`, `http/router.hpp`, `players/players.hpp` dosyalarını include eder ve nlohmann json'ı forward-declare eder. Dört fonksiyon bildirir: `add_routes`, `owner_of`, `expiry_json`, `client_call`. `routes.cpp` içinde tanımlanır.

### `backend/src/cache/cache.cpp` — depo

Tüm durumu, anonim bir namespace içindeki dosyaya yerel global değişkenlerde tutar; bir de genel fonksiyonları barındırır. `core/disk.hpp` (`thread_loop`, `wait_for`: bir Kura async çağrısını çalıştırır ve bitene kadar mevcut thread'i bloklar) ve `rooms/watch.hpp` (`cache_changed`) kullanır.

Dosya düzeyindeki sabitler (namespace'in dışında):
- `kBucket` = `"cache"`: önbellek nesneleri için Kura bucket adı.
- `kStripes` = 64: key mutex'lerinin sayısı.
- `kInline` = 8: bir çağrının kendisinin sildiği nesne sayısı, fazlası `run` thread'ine gider.
- `kAtOnce` = 500: kilit tutulurken giden key sayısı, sonra sıra herkese gelir.
- `kSweepPeriod` = 5 saniye: iki sweep arasındaki süre.
- `kCompactPeriod` = 10 dakika: disk deposu bu sıklıkta sıkıştırılır (compact) (dosya deposuyla aynı fikir).
- `kCompactPause` = 30 saniye: bir neden varken iki sıkıştırma arasındaki en kısa süre, bkz. `run`.
- `kCompactBelow` = 0.5: Kura `compact` fonksiyonuna verilen eşik; canlı baytlarının payı bundan az olan segment yeniden yazılır.
- `kSegmentSize` = 64 MB: bu deponun segmentleri. Kura o an yazdığı segmenti hiç sıkıştırmaz, bu yüzden burada küçüktür.
- `kDeadBytes` = 256 MB: disk, değerlerin iki katından ve üstüne bundan fazlasını tutuyorsa bu sıkıştırmak için bir nedendir.
- `kBrokenFor` = 10 dakika: `keeps_promises`'ın bir payın küçülmek zorunda kaldığını hatırladığı süre.
- `kNoObject`: diskte nesnesi olmayan bir item'ın numarası.

#### `Order` ve `Expiries` (özel takma adlar)
`Order`, `std::list<Item *>` tipindedir; bir yakınlık (recency) listesidir. `Expiries`, `std::multimap<int64_t, Item *>` tipindedir; bitiş zamanından item'a eşler (birçok key aynı milisaniyede bitebilir). Dosyanın başında ayrıca `Entry`, `Key`, `Owner`, `Result`, `Tier`, `Usage`, `Write`, `thread_loop`, `wait_for` ve `json` isimlerini kapsama getiren `using` satırları vardır. `routes.cpp` içinde de aynı türden bir `using` bloğu vardır (`error_response`, `Request`, `Response`, `RouteMode`, `Router`, `GameAccess`, `Player`, `SessionState`, `json`).

#### `struct Item` (özel)
Saklanan tek bir key. Milyonlarcası olabilir, bu yüzden hiçbir şeyi iki kez adlandırmaz: `account` ve `game` aşağıdaki haritaların girdilerini gösterir, key'in adı da `id`'nin `player_size` bayttan sonraki sonudur. Alanlar: `id`, `value` (yalnız bellek için), `account`, `game`, `object` (bir numara, yalnız disk için; her yazma yenisini alır, böylece geç gelen bir silme yeni değere asla dokunamaz), `size` (kendi katmanında), `expires_at`, `player_size`, `tier`, `used` (her kullanımda büyüyen bir sayı, iki key'den hangisinin son kullanıldığını söyler), `in_account`, `in_game` ve `in_player` (üç sıradaki yerleri, sonuncusu yalnız bir oyuncunun key'i için), `expiry` (`expiries` içine iterator, süresi hiç dolmuyorsa `end()`).

#### `struct Orders` (özel)
Bir tier'ın key'leri, son kullanılandan başlayarak; bellek için bir, disk için bir liste. `of(tier)` doğru olanı verir. Her hesabın ve her oyunun kendi sıraları vardır; birinin en eski key'ini isteyen onu sondan alır ve başkalarının key'lerine hiç bakmaz.

#### `struct Account` ve `struct Game` (özel)
Hesap başına: `id`, kullanılan `memory` (diskteki key'lerinin bellekte tuttuğuyla) ve `disk` baytları, `guarantee` (planın bellek payı, son yazma yeniler) ve `orders`. Oyun başına: `id`, `usage` ve `orders`.

#### Global değişkenler (özel)
`mutex` (disk çalışırken asla, çok sayıda key giderken de yalnız `kAtOnce` key boyunca tutulur), `items` (her item'ın içindeki `id`'ye göre), `expiries`, `accounts` (key'i kalmayan bir sonraki sweep ile gider), `games`, `players` (id'nin başına göre), `node`, `uses` (`Item::used`'ın sayacı), `budget` (bu sunucunun bellek sınırı), `broke_promise_at` (bir payın planın dediğinden küçük kaldığı an), `store` (Kura deposu), `next_object` (`o17` gibi nesne adlarının sayacı), `short_of_room` (disk bir değeri almadı), `stripes`. `garbage_mutex` altında: `garbage` ve `run`'ı uyandıran `garbage_there`.

#### `now_ms()`
1970'ten beri milisaniye olarak şu anki zaman.

#### `id_of(key)`
Oyunu, oyuncuyu ve adı bir sıfır karakteriyle birleştirir. Sıfır karakteri bir id'nin ya da key adının parçası olamaz; bu yüzden iki farklı key asla aynı id'yi üretmez. (Key adları routes içinde `data::valid_key` ile doğrulanır.)

#### `player_of(item)`
Bir id'nin oyunu ve oyuncuyu adlandıran bölümü; bütün oyunun key'i için boştur. `players` tablosunun anahtarıdır.

#### `memory_of(item)` ve `object_name(object)`
Bir item'ın bellekte tuttuğu: orada yaşıyorsa boyutu, diskteyse adı ve `kIndexOverhead`. `object_name` bir nesnenin numarasından adını yapar.

#### `stripe_of(id)`
Id'nin hash'inin 64'e göre modülü mutex'i verir. İki key tesadüfen bir stripe'ı paylaşabilir; bu sadece birbirlerini bekletir, zararsızdır.

#### `expired(item, now)`
`expires_at` ayarlıysa ve gelecekte değilse true döner.

#### `count(item, sign)`
Item'ı hesabın, oyunun ve node'un toplamlarına ekler (`+1`) ya da çıkarır (`-1`): iki katman için de `memory_of`, yalnız diskteki bir key için diskteki boyutu, ve bir key.

#### `throw_away(objects)`
Nesne adlarını `run` thread'ine verir, kimse diski beklemez.

#### `unlink(item, objects)`
Bir item'ı her şeyden çıkarır: sayaçlar, hesabının, oyununun ve oyuncusunun sıraları, süre haritası, `items` tablosu. Disk nesnesi adları, kilit açıldıktan sonra çağıranın silmesi için `objects` içine gider. Key sayısı sıfıra inince oyun girdisini siler. Id, `items` tablosunun anahtarıdır; bu yüzden item oradaki yerinden daha uzun yaşar. Çağıran `mutex`'i tutmalıdır.

#### `delete_objects(objects)`
Disk nesnelerini Kura'dan tek tek siler ve her birini bekler. Başarısızlıklar yalnızca loglanır (çöp bir sonraki başlangıca kadar kalır; key tablodan zaten çıkmıştır). `store` açık değilse hiçbir şey yapmaz. `mutex` **olmadan** çağrılmalıdır.

#### `forget(objects)`
Tek bir çağrının yerine yenisini koyduğu nesneler. En çok `kInline` tanesi burada silinir, böylece yazmalar diskin silmesinden hızlı gelemez; fazlası `throw_away` ile gider. `mutex` **olmadan** çağrılmalıdır.

#### `find(id, objects)`
Canlı bir item arar. Süresi dolmuşsa hemen unlink edilir ve `nullptr` döner. Çağıran `mutex`'i tutar.

#### `set_expiry(item, expires_at)`
Item'ı `expiries` haritasında taşır: eski girişi kaldırır, yeni zamanı ayarlar, sıfırdan farklıysa ekler.

#### `touch(item)`
Item'ı hesabının ve oyununun sırasında başa taşır ve ona yeni bir `used` numarası verir.

#### `oldest(order, keep)`
Bir sıranın en uzun süre önce kullanılmış key'i, ama asla şu an yazılan `keep` değil. Yoksa `nullptr`.

#### `fair_share(writer, grow)`
Bellek doluyken her hesabın planının ne kadarına kesin sahip olduğu, 1 tamamıdır. Yalnızca bir hesabın payından gerçekten kullandığı sayılır, yazanın eklemek üzere olduğuyla birlikte; bu yüzden birkaç key'i olan büyük bir plan ötekilerden bir şey almaz. Hesaplar paylarının `budget`'tan fazlasını kullanıyorsa pay, olabileceği en küçük değerden yukarı çıkar, en çok `kShareRounds` tur: payından azına ihtiyacı olan hesaplar kalanını ötekilere bırakır. O anı `broke_promise_at` içine yazar. Her hesaba sorar, bu yüzden `fit_memory` payı bir süre saklar: belleğin 256'da biri yazılana (`kSharesAMemory`), bir saniye geçene (`kShareFor`) ya da saklanan paya göre kimsenin fazlası kalmayana kadar.

#### `oldest_lent(keep, share)`
Payından fazlasını tutan hesaplar arasında en uzun süre önce kullanılmış key, iki katmandan herhangi birinde: diskteki bir key de bellek tutar. Pay, planın garantisi çarpı `fair_share`'in verdiği orandır.

#### `fit_memory(account, grow, keep, objects)`
Node belleğinde `grow` bayt için yer açar. `node.memory + grow > budget` olduğu sürece `oldest_lent`'in verdiğini düşürür, `keep`'i (yeniden yazılan key) asla. Kimse payından fazlasını tutmuyorsa yazan hesap kendine yer açar: kendi en eski key'i gider. Hiç key'i yoksa false döner. Anlamı: payının içindeki bir hesap ötekilerden güvendedir.

#### `fit_player(player, objects)`
Oyuncunun `kMaxPlayerKeys` key'i olduğu sürece ilk yaptığını düşürür.

#### `fit_disk(account, grow, cap, keep, objects)`
Hesabın disk kullanımı artı `grow`, `cap` değerinin üstünde olduğu sürece hesabın en eski disk item'ını atar (`keep` hariç). Hiç kalmadıysa false.

#### `fit_game(game, grow, cap, keep, objects)`
Aynısı, ama sınır oyunun toplam disk kullanımıdır ve kurbanlar o oyunun sırasından gelir. Oyun son key'iyle birlikte gider, bu yüzden her seferinde yeniden aranır.

#### `make_item(owner, key, id, tier)`
Yeni, boş bir `Item` oluşturur, onu hesabının, oyununun ve bir oyuncunun key'iyse oyuncusunun sırasında başa koyar ve `items`'a kaydeder. Ham işaretçiyi döndürür. Sayaçlara henüz dokunulmaz.

#### `entry_of(item, value)`
Bir item'dan ve bir değer metninden `Entry` oluşturur.

#### `read_object(object)`
Tüm bir disk nesnesini Kura'dan bir string'e okur: bir reader açar, `remaining()` bayt dolana kadar `reader->read` döngüsünü çalıştırır. Nesne yoksa, okuma başarısız olursa ya da 0 bayt dönerse nullopt döner.

#### `read(id)`
Okuma yolu. `mutex` altında: find (süresi dolanı atar), `touch`; memory item'ları hemen döner. Disk item'ları için `object` ve metadata kopyalanır. Sonra kilit bırakılır ve süresi dolmuş key'lerin disk nesneleri, key bulunmuş olsun olmasın, ancak bundan sonra silinir: yavaş bir disk yalnızca bu okuyanı bekletir. En son değer Kura'dan okunur. Yeni bir yazma nesneyi o arada silse bile reader çalışmaya devam eder (açık reader nesneyi hâlâ tutar; açma başarısız olursa okuma nullopt = ıskalama (miss) döner).

#### `store_value(owner, key, id, value, tier, expires_at, entry)`
Yazma yolu; key'in stripe'ı tutulmuş olmalıdır. Adımlar:
1. `size = id.size() + value.size()`, üstüne bellek için `kEntryOverhead`, disk için `kDiskOverhead`.
2. Disk için: yeni nesne adı `"o" + counter`, kilitten **önce** Kura'ya yazılır. Hata `Failed` döner.
   Sonra `shrink_account` ve `shrink_game`, küçülmüş bir sınırın üstünde kalanı birkaç key'lik adımlarla indirir; böylece yazma yalnız kendi değeri için yer açar.
3. `mutex` altında: eski item bulunur, `owner.memory` hesap garantisi olarak saklanır, eski boyut alınır (yalnızca aynı katmansa). Bir oyuncunun yeni key'i `fit_player`'dan geçer. Disk: önce oyun limiti (`fit_game`, yalnızca `owner.game_disk >= 0` ise), sonra hesap limiti (`fit_disk`, cap = min(plan diski, max(disk_room, 0))). İki katman için de: key'in bellekte tuttuğu kadar `fit_memory`.
4. Sığmazsa: `Full` döner ve yeni yazılmış nesne silinmek üzere kuyruğa alınır.
5. Aksi halde: diğer katmana geçen bir key unlink edilip yeniden yapılır; aynı katmandaki mevcut bir key sayaçtan düşülür, touch edilir ve eski nesnesi silinmek üzere kuyruğa alınır. Sonra boyut, değer/nesne, sayaçlar ve bitiş ayarlanır ve `entry` doldurulur.
6. Kilit açıldıktan sonra kuyruktaki nesneler silinir.
Uç durum: aynı katman durumunda eski item `keep` olduğu için asla kendi kurbanı olmaz.

#### `expiry_of(ttl_seconds)`
ms cinsinden `now + ttl*1000`, ttl pozitif değilse 0.

#### `open(path, memory_budget)`
Başlangıçta `main.cpp` içinde bir kez çağrılır (path yapılandırmadan gelir, varsayılan `<source dir>/cache`; budget `config.cache_memory`'den). Bütçeyi kaydeder, sonra önceki çalışmanın deposundan kalan dosyaları bu yolun altından siler: `data/*.seg`, `log/*.log`, `snapshot` ve `snapshot.tmp` (Kura'nın dosyaları, diğerleri kalır). Key'leri teker teker silmek önbellek ne kadar büyükse o kadar sürerdi. Ardından geçici bir Tsunagi `Loop` oluşturur (64 giriş), artık boş olan Kura deposunu açar, `cache` bucket'ını oluşturur ve depoyu saklar. Depo açılamazsa ya da bucket oluşturulamazsa `std::runtime_error` fırlatır.

#### `tier_named(name)`
`"memory"` -> Memory, `"disk"` -> Disk, aksi halde nullopt. `read_write` ve plugin'ler tarafından kullanılır.

#### `tier_name(tier)`
Tersi: `"memory"` ya da `"disk"` verir.

#### `get(key)`
Genel okuma: `read(id_of(key))`. Key yoksa ya da süresi dolmuşsa nullopt döner. Çağıranlar: `routes.cpp` `run_call`, `plugins/vm.cpp`.

#### `set(owner, key, write, entry)`
Stripe'ı alır, `only_new` durumunu ele alır (mutex altında kontrol, süresi dolmuş çöpü siler, `Exists` döner), `store_value`'u çağırır ve `Done` durumunda `rooms::watch::cache_changed(game, player, name, value)` çağırır. Not: `only_new` kontrolü ve yazma stripe ile birlikte korunur; bu yüzden iki "yalnızca yoksa" yazması birlikte kazanamaz.

#### `increment(owner, key, amount, write, entry)`
Bir sayıyı tek adımda artırır. Stripe'ı tutar, mevcut değeri okur. Eksik key 0'dan başlar. Sayı olmayan (ya da geçersiz JSON) değer `NotANumber` verir. Mevcut değer tamsayıysa ve `amount` tam sayıysa ve ikisi de mutlak değerce 9e15'in altındaysa tamsayı matematiği kullanılır (böylece tam sayaçlar tam kalır); aksi halde double matematiği kullanılır ve sonlu olmayan bir toplam `NotANumber` verir. Mevcut bir key katmanını korur; yeni bir key `write.tier` kullanır. `write.ttl_seconds > 0` yeni bir bitiş vermedikçe bitiş zamanı aynı kalır. Sonra `store_value` ve bir `cache_changed` bildirimi gelir. Not: stripe okuma ve yazma boyunca tutulur, böylece iki increment bir güncellemeyi kaybedemez.

#### `remove(key)`
Stripe'ı alır, item canlıysa unlink eder, nesnesini siler ve `cache_changed(..., nullopt)` bildirir. Orada değilse false döner.

#### `take_out(next)` (özel)
`next` fonksiyonu bir key verdiği sürece key'leri birer birer çıkarır. Her `kAtOnce` key'de bir kilidi bırakır, böylece sıra herkese gelir; nesneler `run` thread'ine gider. Çok key kaldıran her fonksiyon bunu kullanır.

#### `drop_game(game)`
Bir oyunun o anda sahip olduğu her key'i unutur; yazmaya devam eden bir oyun çağrıyı meşgul tutmaz. İzleyicilere haber verilmez. Çağıranlar: `network/homes.cpp`, `games/routes.cpp` (oyun durduruldu ya da silindi) ve `panel_clear`.

#### `drop_player(game, player)`
Bir oyuncunun her key'ini unutur, onları `players` tablosuyla bulur. Süresi olmayan bir key, oyuncu gittikten sonra sonsuza kadar kalırdı. Çağıranlar: `players::delete_player` ve `players::delete_idle_guests`.

#### `game_usage(game)`
Oyunun `Usage` kopyası, ya da sıfırlar. Çağıranlar: `usage/usage.cpp`, `panel_usage`.

#### `shrink_account(account, disk_bytes)`
Hesabın disk kullanımı sınırın üstünde olduğu sürece en eski disk key'ini çıkarır. Bir plan küçülünce `loops::apply_plan` kullanır, bir de diske yapılan her yazmadan önce çağrılır.

#### `shrink_game(game, disk_bytes)`
Oyunun disk kullanımı sınırın üstünde olduğu sürece oyunun en eski disk key'ini çıkarır. `panel_settings` kullanır, bir de diske yapılan her yazmadan önce çağrılır.

#### `disk_bytes(account)`
Hesabın önbelleğinin bu node'da kullandığı disk baytları. `usage/accounts.cpp` tarafından kullanılır; böylece önbellek cloud saves'in bir parçası olarak sayılır.

#### `make_room(account, bytes)`
En az `bytes` bayt boşalana kadar hesabın en eski disk item'larını `take_out` ile düşürür. Yeterince boşaldıysa true döner. Bulut kaydı yer istediğinde `usage/accounts.cpp` içinde kullanılır ("bulut kaydı önbellekten önce gelir").

#### `node_usage()` ve `memory_budget()`
Tüm node'un `Usage` kopyası ve `open`'a verilen bütçe.

#### `keeps_promises()`
Son `kBrokenFor` içinde bir pay planının dediğinden küçük kalmak zorunda kaldıysa false. `main.cpp` her beş saniyede bir bakar ve adminlere haber verir; onlar önbelleğe `ANSEKAI_CACHE_MEMORY` ile daha fazlasını verebilir.

#### `sweep()`, `mostly_dead()` ve `compact()` (özel)
`sweep`, süresi dolan her key'i `take_out` ile çıkarır, sonra burada artık hiçbir şey tutmayan hesapları: planlarının onlara verdiği ötekilere kalır. `mostly_dead`, diskin değerlerin iki katından ve üstüne `kDeadBytes`'tan fazlasını tutup tutmadığını Kura'ya sorar; tekrar tekrar yazılan bir key'den sonra olduğu gibi. `compact`, Kura'ya çoğu çöp olan segmentleri yeniden yazdırır; bir hata loglanır.

#### `run(stop)`
Depoya bakan thread'in döngüsü, `main.cpp` başlatır. Bir şey atılana kadar, en çok 5 saniye uyur ve o nesneleri siler. Her 5 saniyede bir `sweep` çağırır. `compact`'ı on dakikada bir, disk bir değeri almadıysa ya da `mostly_dead` ise 30 saniye sonra çağırır. Bir istisna yazdırılır ve döngü devam eder; stop token ile biter.

### `backend/src/cache/routes.cpp` — HTTP rotaları ve limit sorgusu

Anonim namespace içindeki her şey özeldir; dört genel fonksiyon ardından gelir.

#### `game_disk_limit(database, game_id)` (özel)
Oyunun `cache` modül ayarlarını okur (`games::find_module`), JSON'u ayrıştırır ve `maxDisk` tamsayıysa onu döner, değilse nullopt (yani "planın tamamı").

#### `text_field(body, name)` (özel)
Bir JSON nesnesinin string alanı; eksikse ya da string değilse boş string.

#### `entry_json(entry)` (özel)
JSON `{key, value (ayrıştırılmış), tier, expiresAt}`. Değer `core::stored_json` ile okunur: okunamayan bir değer null görünür.

#### `result_answer(result, entry)` (özel)
`Result`'ı HTTP'ye eşler: Exists -> 409 `key_exists`, NotANumber -> 409 `not_a_number`, Full -> 403 `cache_full`, Failed -> 503 `cache_unavailable`, Done -> `{"entry": ...}`.

#### `read_write(params, write)` (özel)
İsteğe bağlı `tier` (string `memory`/`disk`), `ttl` (0..`kMaxTtlSeconds` arası tamsayı) ve `onlyIfAbsent` (boolean) değerlerini okur. Null yok sayılır. Herhangi bir kötü değerde false döner.

#### `run_call(access, player, method, params)` (özel)
Bir istemci çağrısının kalbi. Adımlar:
1. `key`, `data::valid_key` kontrolünden geçmeli, yoksa 400 `invalid_key_name`.
2. `shared: true` oyun genelinde bir key yapar (oyuncu boş); aksi halde key oyuncunun kendisine aittir.
3. `cache.get`: yoksa 404 `key_not_found`; bir okumayı ölçer (`usage::meter().add_read`); entry'yi döner.
4. Paylaşılan bir key üzerinde diğer her metot: 403 `read_only_key` (oyun genelindeki key'leri yalnızca plugin gibi sunucu kodu yazar).
5. `cache.delete`: yoksa 404, aksi halde `{}`.
6. Seçenekleri oku (400 `invalid_options`).
7. `cache.set`: `value` zorunlu ve `data::storable` kontrolünden geçmeli (400 `invalid_value`); 12 KB'tan büyükse 413 `value_too_large`; bir yazmayı ölçer; seçilen katman için `owner_of` ile limitleri sorar, sonra `cache::set`.
8. `cache.increment`: isteğe bağlı `by` (varsayılan 1), sonlu bir sayı olmalı (400 `invalid_amount`). `owner_of`'u her zaman `Tier::Disk` ile sorar; çünkü mevcut bir key katmanını korur ve key diskteyse disk alanının bilinmesi gerekir.
9. Aksi halde 404 `unknown_method`.
Not: `increment` bir yazmayı ölçmez (belirsiz: bunun kasıtlı olup olmadığı).

#### `http_call(request, method)` (özel)
Düz HTTP rotaları için: gövdeyi JSON nesnesi olarak ayrıştırır ve content type'ı kontrol eder (`auth::is_json`), yoksa 400 `invalid_request`; `players::request_access(request, "cache")` oyunu belirler (değilse 401 `invalid_key`); `players::check_gate` isteği durdurabilir (örneğin engellenmiş ya da limitlenmiş bir oyun); sonra `players::request_token`'dan gelen oturum token'ı ile `client_call`. Cevap `players::name_protocol` üzerinden geçer.

#### `panel_usage(request)` (özel)
Panel için GET. Oturum açmış bir kullanıcı gerekir (401); `id` sorgusu, o kullanıcının sahip olduğu bir oyunun UUID'si olmalıdır (404 `game_not_found`). Oyunun memory, disk, keys değerlerini, `accountDisk`'i, plan limitleri `memoryLimit` ve `diskLimit`'i, `gameDiskLimit`'i (kendi limiti planla sınırlı, yoksa plan) ve `ownDiskLimit`'i (oyunun kendi limitini ayarlayıp ayarlamadığı) döner. Key'leri listelemez: çok hızlı gelip gidiyorlar.

#### `panel_settings(request)` (özel)
POST: oyunun kendi disk limitini ayarlar. Gövde `gameId` ve `maxDisk`. `maxDisk` null ya da eksikse tekrar planın tamamı olur; tamsayı ise 0 ile planın `cache_disk` değeri arasında olmalıdır (400 `invalid_limit`). Modül ayarı `cache` olarak kaydeder (`games::set_module_settings`); sonra bir sayı ayarlandıysa `shrink_game` en eski disk key'lerini hemen atar. `{"maxDisk": value-or-null}` cevabını verir.

#### `panel_clear(request)` (özel)
POST: sahibi oyunun tüm key'lerini temizler (`drop_game`). `{}` cevabını verir.

#### `owner_of(database, game_id, tier)`
`games` ve `users` tablolarını birleştiren tek bir SQL sorgusu çalıştırır: hesap id'sini, planı ve `storage_bytes + file_bytes` (kullanılan cloud saves) değerini alır. Planın `cache_memory` ve `cache_disk` değerleriyle `Owner` oluşturur. Yalnızca disk katmanı için `disk_room = usage::account_limit(...) - saves used` ayarlar ve oyun kendi limitini belirlediyse `game_disk = min(own limit, plan disk)` ayarlar. Sorgunun `.front()` çağrısı oyunun var olduğunu varsayar (belirsiz: yoksa ne olur; çağıranlar oyunu zaten key ile bulmuştur). Çağıranlar: `run_call`, `plugins/vm.cpp`.

#### `expiry_json(expires_at)`
0 ise null, aksi halde `2026-12-21T10:00:00Z` gibi bir ISO metni (saniye hassasiyetinde, UTC).

#### `client_call(access, method, params, token)`
Oyuncu oturumunu arar (`players::session_player`): Missing -> 401 `not_signed_in`, Expired -> 401 `token_expired`; Active -> `run_call`. `http_call` ve `players/routes.cpp` tarafından çağrılır (her bağlantı modu burada biter).

#### `add_routes(router)`
`POST /api/cache/get`, `/set`, `/delete`, `/increment` rotalarını `players::add_client_route` ile kaydeder; her biri kendi metot adına bağlıdır. Panel rotaları: `GET /api/game/cache`, `POST /api/game/cache/clear`, `POST /api/game/cache/settings`; hepsi `RouteMode::Blocking` (veritabanını kullanırlar). `main.cpp` içinde çağrılır.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxValueSize` | 12 KB | en büyük JSON değer metni |
| `kMaxTtlSeconds` | 30 gün | en uzun TTL |
| `kEntryOverhead` / `kIndexOverhead` | 440 / 580 bayt | bellekteki ve diskteki bir key'in adı ve değeri dışında bellekte tuttuğu |
| `kDiskOverhead` | 96 bayt | diskteki bir key'in orada adı ve değeri dışında tuttuğu |
| `kMaxPlayerKeys` | 1000 | bir oyuncunun bir oyundaki key sayısı |
| `kBucket` | `cache` | Kura bucket'ı |
| `kStripes` | 64 | key başına yazma mutex'leri |
| `kSweepPeriod` | 5 sn | sweep'ler arası süre |
| `kInline` / `kAtOnce` | 8 / 500 | bir çağrının kendisinin sildiği nesne, kilit tutulurken giden key |
| `kCompactPeriod` / `kCompactPause` | 10 dk / 30 sn | sıkıştırmalar arası süre, bir neden varken en kısası |
| `kSegmentSize` / `kDeadBytes` | 64 MB / 256 MB | deponun segmentleri, sıkıştırmaya neden olan ölü baytlar |
| `kCompactBelow` | 0.5 | Kura'ya verilen sıkıştırma eşiği |
| `config.cache_path` | varsayılan `<source>/cache` | disk deposunun yaşadığı yer (main.cpp) |
| `config.cache_memory` | sunucu bellek bütçesi | `open`'a `memory_budget` olarak verilir |
| plan `cache_memory` / `cache_disk` | plana göre | bir hesabın garanti edilen bellek payı / disk payı |
| oyun ayarı `maxDisk` | tamsayı ya da yok | oyunun kendi disk limiti, `cache` modül ayarlarının içinde |

## Dikkat edilecek tuzaklar

- Kilit sırası: önce stripe, sonra büyük `mutex`. `mutex` tutulurken asla `forget` ya da herhangi bir Kura çağrısı yapılmaz.
- `unlink` yalnızca disk nesnelerini toplar; kilit açıldıktan sonra `forget(objects)` ya da `throw_away(objects)` çağırmayı unutursan çöp bir sonraki başlangıca kadar kalır.
- Bir key en çok üç sırada durur. Key ekleyen ya da kaldıran kod hepsini doğru tutmalıdır: bunu yapan yalnız `make_item` ve `unlink`'tir.
- Disk nesneleri kilitten önce yazılır ve sonra silinir. Yazma `Full` ile biterse yeni nesne silinmek üzere kuyruğa alınır; bunu koru.
- Bellek tahliyesi payının üstündeki hesapların key'lerini kaldırır; böyle bir hesap yoksa yazan hesabın kendi en eski key'ini. Bir yazma bellekte yalnızca hesabının başka key'i yoksa `Full` alır.
- Diskteki bir key de bellek tutar. `Usage::memory` içinde sayılır ve bellek gerektiğinde gidebilir.
- Bir hesabın garantisi yalnızca son yazmasıyla yenilenir (`account.guarantee = owner.memory`). Hiç yazmamış bir hesabın garantisi 0'dır, key'i kalmayan bir hesap da bir sonraki sweep ile tablodan çıkar.
- `increment`, `owner_of`'u her zaman `Tier::Disk` ile çağırır; bu yüzden memory key'leri için bile ek disk alanı hesabını çalıştırır.
- Paylaşılan (oyun genelindeki) key'leri istemciler okuyabilir ama yalnızca sunucu kodu (plugin'ler) yazabilir; istemciler 403 `read_only_key` alır.
- `drop_game`, `drop_player`, `shrink_game` ve sweep, `cache_changed` çağırmadan key kaldırır; bu yüzden oda izleyicilerine (watchers) haber verilmez.
- Önbellek node başına ve süreç başınadır; başlangıçta silinir.
- `disk_room` negatif olabilir; `store_value` bunu `max(..., 0)` ile sınırlar.
- Key id'leri ayırıcı olarak sıfır karakteri kullanır. Bir oyun id'sinin, oyuncu id'sinin ya da key adının sıfır karakteri içermesine asla izin verme.

## Nasıl değiştirilir

1. **Yeni bir istemci metodu eklemek (örneğin `cache.exists`)**: `add_routes` içine (routes.cpp) bir `add("/api/cache/exists", "cache.exists")` satırı ekle; okuma ise `run_call` içinde yazma-only kısmından önce bir `if (method == "cache.exists")` dalı ekle ve diğer transport'lar metot adlarını kullanıyorsa `players/routes.cpp` dosyasını kontrol et (`client_call`'u o çağırır). Depo buna ihtiyaç duyuyorsa `cache.hpp`/`cache.cpp` içine bir fonksiyon ekle.
2. **Bir limiti değiştirmek (değer boyutu, TTL)**: `cache.hpp` içinde `kMaxValueSize` ya da `kMaxTtlSeconds` değerini düzenle. `kMaxValueSize`'ı istek limitinin altında tut.
3. **Yeni bir yazma seçeneği eklemek (örneğin bir "TTL'yi koru" bayrağı)**: `cache.hpp` içinde `Write`'a bir alan ekle, `read_write` içinde (routes.cpp) ayrıştır ve `cache.cpp` içinde `set` ya da `increment` içinde kullan.
4. **Yeni bir sonuç eklemek**: `enum class Result`'a ekle, depodan döndür ve `result_answer` içinde bir duruma eşle. Plugin'lerin onun için bir mesaj alması için `plugins/vm.cpp` (`check_cache`) dosyasını da kontrol et.
5. **Tahliyenin kurbanları nasıl seçtiğini değiştirmek**: `cache.cpp` içinde `fit_memory`, `fit_disk` ya da `fit_game` fonksiyonlarını düzenle; "`keep`'i asla tahliye etme" kuralını koru ve her şeyi `mutex` altında tut.
