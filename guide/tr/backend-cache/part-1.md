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
ticker (main.cpp)            sweep()                     -> removes expired keys, compacts disk now and then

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
     release the mutex, delete garbage objects from Kura
  tell rooms::watch::cache_changed (so watchers see the change)
```

`cache.cpp` içindeki veri yapıları (hepsi tek bir global `mutex` altında):

```
items         id -> Item (the owner of every item)
memory_order  list of memory items, newest first (all accounts together)
accounts[a]   memory, disk, guarantee, disk_order (newest first)
games[g]      Usage (memory, disk, keys)
node          Usage of the whole server
expiries      multimap end-time -> Item (sorted, so sweep only looks at the front)
```

İki kilit seviyesi vardır: 64 **stripe** (key id'sinin her hash kovası için bir mutex) aynı key'e yapılan yazmaların birbirini beklemesini sağlar; tek `mutex` ise tüm tabloları korur. Kural: disk çalışırken büyük mutex asla tutulmaz. Silinmesi gereken disk nesneleri bir `objects` vektöründe toplanır ve kilit bırakıldıktan sonra silinir (`forget`).

## Dosyalar

### `backend/include/ansekai/cache/cache.hpp` — deponun genel API'si

Bu başlık dosyası limitleri, veri tiplerini ve fonksiyonları bildirir. Yalnızca `<cstdint>`, `<optional>`, `<string>`, `<string_view>` include eder. `ansekai::cache` namespace'i içindedir.

#### `kMaxValueSize`
`12 * 1024` bayt. Bir istemcinin yazabileceği en büyük JSON değeri (metin olarak). Bir istek, Player Data gibi 16 KB'tır; bu yüzden 12 KB isteğin geri kalanı için yer bırakır. `routes.cpp` içinde (`run_call`) kullanılır ve 413 `value_too_large` döner.

#### `kMaxTtlSeconds`
30 günün saniye cinsinden değeri. Bir istemcinin isteyebileceği en büyük TTL. `read_write` içinde (routes.cpp) kontrol edilir.

#### `kEntryOverhead`
96 bayt. Bir key'in kayıt tutma (bookkeeping) maliyetinin tahmini. `store_value` içinde her key'in boyutuna eklenir; böylece çok sayıda minik key limitleri atlatamaz.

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
`memory`, `disk`, `keys`: sayaçlar (bayt, bayt, adet).

#### Fonksiyon bildirimleri
`open`, `tier_named`, `tier_name`, `get`, `set`, `increment`, `remove`, `drop_game`, `game_usage`, `shrink_game`, `disk_bytes`, `make_room`, `node_usage`, `memory_budget`, `sweep`. Her biri aşağıda `cache.cpp` içindeki tanımında açıklanır.

### `backend/include/ansekai/cache/routes.hpp` — rotaların genel API'si

Cache başlığını, `db/database.hpp`, `http/router.hpp`, `players/players.hpp` dosyalarını include eder ve nlohmann json'ı forward-declare eder. Dört fonksiyon bildirir: `add_routes`, `owner_of`, `expiry_json`, `client_call`. `routes.cpp` içinde tanımlanır.

### `backend/src/cache/cache.cpp` — depo

Tüm durumu, anonim bir namespace içindeki dosyaya yerel global değişkenlerde tutar; bir de genel fonksiyonları barındırır. `core/disk.hpp` (`thread_loop`, `wait_for`: bir Kura async çağrısını çalıştırır ve bitene kadar mevcut thread'i bloklar) ve `rooms/watch.hpp` (`cache_changed`) kullanır.

Dosya düzeyindeki sabitler (namespace'in dışında):
- `kBucket` = `"cache"`: önbellek nesneleri için Kura bucket adı.
- `kStripes` = 64: key mutex'lerinin sayısı.
- `kSweepBatch` = 10000: tek bir `sweep` çağrısının kaldırdığı en fazla key sayısı.
- `kCompactEvery` = 120: her 120. sweep disk deposunu da sıkıştırır (compact) (dosya deposuyla aynı fikir).
- `kCompactBelow` = 0.5: Kura `compact` fonksiyonuna verilen sıkıştırma eşiği (belirsiz: tam anlamı Kura içinde tanımlı, canlı veri oranı gibi görünüyor).

#### `Order` ve `Expiries` (özel takma adlar)
`Order`, `std::list<Item *>` tipindedir; bir yakınlık (recency) listesidir. `Expiries`, `std::multimap<int64_t, Item *>` tipindedir; bitiş zamanından item'a eşler (birçok key aynı milisaniyede bitebilir). Dosyanın başında ayrıca `Entry`, `Key`, `Owner`, `Result`, `Tier`, `Usage`, `Write`, `thread_loop`, `wait_for` ve `json` isimlerini kapsama getiren `using` satırları vardır. `routes.cpp` içinde de aynı türden bir `using` bloğu vardır (`error_response`, `Request`, `Response`, `RouteMode`, `Router`, `GameAccess`, `Player`, `SessionState`, `json`).

#### `struct Item` (özel)
Saklanan tek bir key. Alanlar: `id`, `game`, `account`, `name`, `tier`, `value` (yalnızca memory için), `object` (yalnızca disk için; her yazma yeni bir nesne adı alır, böylece geç kalmış bir silme yeni bir değere asla denk gelemez), `size`, `expires_at`, `order` (yakınlık listesine iterator), `expiry` (`expiries` içine iterator, ya da hiç bitmiyorsa `end()`).

#### `struct Account` (özel)
Hesap başına: kullanılan `memory` ve `disk` baytları, `guarantee` (planın bellek payı, son yazmayla yenilenir), `disk_order` (hesabın disk item'ları, yeniden eskiye).

#### Global değişkenler (özel)
`mutex` (disk çalışırken asla tutulmaz), `items`, `memory_order`, `expiries`, `accounts`, `games`, `node`, `budget` (bu sunucunun bellek limiti), `store` (Kura deposu), `next_object` (`o17` gibi nesne adları için sayaç), `stripes`.

#### `now_ms()`
1970'ten beri milisaniye olarak şu anki zaman.

#### `id_of(key)`
Oyunu, oyuncuyu ve adı bir sıfır karakteriyle birleştirir. Sıfır karakteri bir id'nin ya da key adının parçası olamaz; bu yüzden iki farklı key asla aynı id'yi üretmez. (Key adları routes içinde `data::valid_key` ile doğrulanır.)

#### `stripe_of(id)`
Id'nin hash'inin 64'e göre modülü mutex'i verir. İki key tesadüfen bir stripe'ı paylaşabilir; bu sadece birbirlerini bekletir, zararsızdır.

#### `expired(item, now)`
`expires_at` ayarlıysa ve gelecekte değilse true döner.

#### `count(item, sign)`
Item'ın boyutunu ve key sayısını, doğru katmanda hesabın, oyunun ve node'un toplamlarına ekler (`+1`) ya da çıkarır (`-1`). Not: `accounts[...]` ve `games[...]` eksikse giriş oluşturur.

#### `order_of(item)`
Item'ın yakınlık listesini döner: memory için `memory_order`, disk için hesabın `disk_order`'ı.

#### `unlink(item, objects)`
Bir item'ı her yerden kaldırır: sayaçlar, yakınlık listesi, bitiş haritası, `items` tablosu. Disk nesne adları, çağıranın kilit açıldıktan sonra silmesi için `objects` içine konur. Key sayısı sıfıra ulaşınca oyun girişini siler. Silme item'ı serbest bıraktığı için önce id'yi kopyalar. Çağıran `mutex`'i tutuyor olmalıdır.

#### `forget(objects)`
Disk nesnelerini Kura'dan teker teker siler, her birini bekler. Hatalar yalnızca loglanır (çöp bir sonraki başlangıca kadar kalır; key zaten tablodan çıkmıştır). `store` açık değilse hiçbir şey yapmaz. `mutex` **tutulmadan** çağrılmalıdır.

#### `find(id, objects)`
Canlı bir item arar. Süresi dolmuşsa hemen unlink edilir ve `nullptr` döner. Çağıran `mutex`'i tutar.

#### `set_expiry(item, expires_at)`
Item'ı `expiries` haritasında taşır: eski girişi kaldırır, yeni zamanı ayarlar, sıfırdan farklıysa ekler.

#### `touch(item)`
Item'ı kendi yakınlık listesinin başına taşır (en son kullanılan).

#### `fit_memory(grow, keep)`
Node belleğinde `grow` bayt için yer açar. `node.memory + grow > budget` olduğu sürece `memory_order` listesini en eskiden başlayarak gezer ve hesabı garantisinden fazla kullanan (`account.memory > account.guarantee`) ilk item'ı atar; `keep` (yeniden yazılan key) atlanır. Böyle bir kurban yoksa false döner. Anlamı: garanti edilen payı içindeki bir hesap güvendedir; yalnızca payın üstündeki hesaplar tahliye edilebilir. Atılan memory item'larının disk nesnesi yoktur, bu yüzden geçici bir `none` vektörü kullanırlar.

#### `fit_disk(account, grow, cap, keep, objects)`
Hesabın disk kullanımı artı `grow`, `cap` değerinin üstünde olduğu sürece hesabın en eski disk item'ını atar (`keep` hariç). Hiç kalmadıysa false.

#### `fit_game(account, game, grow, cap, keep, objects)`
Aynısı, ama limit oyunun disk toplamıdır (`games[game].disk`) ve kurbanlar yalnızca o oyunun item'larıdır.

#### `make_item(owner, key, id, tier)`
Yeni, boş bir `Item` oluşturur, yakınlık listesinin başına koyar, `items` içine kaydeder. Ham pointer'ı döner. Sayaçlara henüz dokunulmaz.

#### `entry_of(item, value)`
Bir item'dan ve bir değer metninden `Entry` oluşturur.

#### `read_object(object)`
Tüm bir disk nesnesini Kura'dan bir string'e okur: bir reader açar, `remaining()` bayt dolana kadar `reader->read` döngüsünü çalıştırır. Nesne yoksa, okuma başarısız olursa ya da 0 bayt dönerse nullopt döner.

#### `read(id)`
Okuma yolu. `mutex` altında: find (süresi dolanı atar), `touch`; memory item'ları hemen döner. Disk item'ları için `object` ve metadata kopyalanır. Sonra kilit bırakılır ve süresi dolmuş key'lerin disk nesneleri, key bulunmuş olsun olmasın, ancak bundan sonra silinir: yavaş bir disk yalnızca bu okuyanı bekletir. En son değer Kura'dan okunur. Yeni bir yazma nesneyi o arada silse bile reader çalışmaya devam eder (açık reader nesneyi hâlâ tutar; açma başarısız olursa okuma nullopt = ıskalama (miss) döner).

#### `store_value(owner, key, id, value, tier, expires_at, entry)`
Yazma yolu; key'in stripe'ı tutulmuş olmalıdır. Adımlar:
1. `size = id.size() + value.size() + kEntryOverhead`.
2. Disk için: yeni nesne adı `"o" + counter`, kilitten **önce** Kura'ya yazılır. Hata `Failed` döner.
3. `mutex` altında: eski item bulunur, `owner.memory` hesap garantisi olarak saklanır, eski boyut alınır (yalnızca aynı katmansa). Memory: `fit_memory`. Disk: önce oyun limiti (`fit_game`, yalnızca `owner.game_disk >= 0` ise), sonra hesap limiti (`fit_disk`, cap = min(plan diski, max(disk_room, 0))).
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

#### `drop_game(game)`
Bir oyunun tüm key'lerini unutur (kilit altında tüm item'ları tarar; oyunun girişi yoksa erken döner). Watch bildirimi yoktur. Çağıranlar: `network/homes.cpp`, `games/routes.cpp` (oyun durduruldu ya da silindi) ve `panel_clear`.

#### `game_usage(game)`
Oyunun `Usage` kopyası, ya da sıfırlar. Çağıranlar: `usage/usage.cpp`, `panel_usage`.

#### `shrink_game(game, disk_bytes)`
Oyunun disk kullanımı limitin üstünde olduğu sürece oyunun en eski disk item'ını bulur (her hesabın `disk_order` listesini eski uçtan tarar; bir oyun tek hesapta yaşar) ve unlink eder. Kurban yoksa durur. `panel_settings` tarafından kullanılır.

#### `disk_bytes(account)`
Hesabın önbelleğinin bu node'da kullandığı disk baytları. `usage/accounts.cpp` tarafından kullanılır; böylece önbellek cloud saves'in bir parçası olarak sayılır.

#### `make_room(account, bytes)`
En az `bytes` kadar yer boşalana kadar hesabın en eski disk item'larını atar. Yeterince boşaldıysa true döner (hesap bilinmiyorsa ve `bytes <= 0` ise de true). Cloud saves'in yere ihtiyacı olduğunda `usage/accounts.cpp` içinde kullanılır ("cloud saves önbellekten önce gelir").

#### `node_usage()` ve `memory_budget()`
Tüm node'un `Usage` kopyası ve `open`'a verilen bütçe.

#### `sweep()`
`main.cpp` içindeki ticker tarafından çağrılır (adım adı `cache`). Depo açık değilse hiçbir şey yapmaz. `expiries` önünden en fazla 10000 süresi dolmuş key'i kaldırır, nesnelerini siler ve her 120. çağrıda Kura deposunu sıkıştırır (hata loglanır). Statik `sweeps` sayacı yalnızca ticker thread'i tarafından kullanılır.

### `backend/src/cache/routes.cpp` — HTTP rotaları ve limit sorgusu

Anonim namespace içindeki her şey özeldir; dört genel fonksiyon ardından gelir.

#### `game_disk_limit(database, game_id)` (özel)
Oyunun `cache` modül ayarlarını okur (`games::find_module`), JSON'u ayrıştırır ve `maxDisk` tamsayıysa onu döner, değilse nullopt (yani "planın tamamı").

#### `is_uuid(text)` (özel)
8, 13, 18, 23. konumlarda tire, diğer yerlerde hex rakam bulunan 36 karakterlik metin için true.

#### `text_field(body, name)` (özel)
Bir JSON nesnesinin string alanı; eksikse ya da string değilse boş string.

#### `entry_json(entry)` (özel)
JSON `{key, value (parsed), tier, expiresAt}`. Not: `json::parse(entry.value)` no-throw bayrağı olmadan çağrılır; bu yüzden bozuk saklanmış bir değer exception fırlatır (değerler yazma sırasında `data::storable` ile kontrol edilir).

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
| `kEntryOverhead` | 96 bayt | her key'e eklenen kayıt tutma maliyeti |
| `kBucket` | `cache` | Kura bucket'ı |
| `kStripes` | 64 | key başına yazma mutex'leri |
| `kSweepBatch` | 10000 | sweep başına kaldırılan süresi dolmuş key sayısı |
| `kCompactEvery` | 120 | sıkıştırmalar arasındaki sweep sayısı |
| `kCompactBelow` | 0.5 | Kura'ya verilen sıkıştırma eşiği |
| `config.cache_path` | varsayılan `<source>/cache` | disk deposunun yaşadığı yer (main.cpp) |
| `config.cache_memory` | sunucu bellek bütçesi | `open`'a `memory_budget` olarak verilir |
| plan `cache_memory` / `cache_disk` | plana göre | bir hesabın garanti edilen bellek payı / disk payı |
| oyun ayarı `maxDisk` | tamsayı ya da yok | oyunun kendi disk limiti, `cache` modül ayarlarının içinde |

## Dikkat edilecek tuzaklar

- Kilit sırası: önce stripe, sonra büyük `mutex`. `mutex` tutulurken asla `forget` ya da herhangi bir Kura çağrısı yapılmaz.
- `unlink` yalnızca disk nesnelerini toplar; kilit açıldıktan sonra `forget(objects)` çağırmayı unutursan çöp bir sonraki başlangıca kadar kalır.
- Disk nesneleri kilitten önce yazılır ve sonra silinir. Yazma `Full` ile biterse yeni nesne silinmek üzere kuyruğa alınır; bunu koru.
- Bellek tahliyesi yalnızca garantisinin üstündeki hesapların key'lerini kaldırır. Tüm node garanti edilmiş bellekle doluysa bir yazma `Full` alır.
- Bir hesabın garantisi yalnızca son yazmasıyla yenilenir (`account.guarantee = owner.memory`). Hiç yazmamış bir hesabın garantisi 0'dır.
- `increment`, `owner_of`'u her zaman `Tier::Disk` ile çağırır; bu yüzden memory key'leri için bile ek disk alanı hesabını çalıştırır.
- Paylaşılan (oyun genelindeki) key'leri istemciler okuyabilir ama yalnızca sunucu kodu (plugin'ler) yazabilir; istemciler 403 `read_only_key` alır.
- `drop_game`, `shrink_game` ve `sweep`, `cache_changed` çağırmadan key kaldırır; bu yüzden oda izleyicilerine (watchers) haber verilmez.
- Önbellek node başına ve süreç başınadır; başlangıçta silinir.
- `disk_room` negatif olabilir; `store_value` bunu `max(..., 0)` ile sınırlar.
- Key id'leri ayırıcı olarak sıfır karakteri kullanır. Bir oyun id'sinin, oyuncu id'sinin ya da key adının sıfır karakteri içermesine asla izin verme.

## Nasıl değiştirilir

1. **Yeni bir istemci metodu eklemek (örneğin `cache.exists`)**: `add_routes` içine (routes.cpp) bir `add("/api/cache/exists", "cache.exists")` satırı ekle; okuma ise `run_call` içinde yazma-only kısmından önce bir `if (method == "cache.exists")` dalı ekle ve diğer transport'lar metot adlarını kullanıyorsa `players/routes.cpp` dosyasını kontrol et (`client_call`'u o çağırır). Depo buna ihtiyaç duyuyorsa `cache.hpp`/`cache.cpp` içine bir fonksiyon ekle.
2. **Bir limiti değiştirmek (değer boyutu, TTL)**: `cache.hpp` içinde `kMaxValueSize` ya da `kMaxTtlSeconds` değerini düzenle. `kMaxValueSize`'ı istek limitinin altında tut.
3. **Yeni bir yazma seçeneği eklemek (örneğin bir "TTL'yi koru" bayrağı)**: `cache.hpp` içinde `Write`'a bir alan ekle, `read_write` içinde (routes.cpp) ayrıştır ve `cache.cpp` içinde `set` ya da `increment` içinde kullan.
4. **Yeni bir sonuç eklemek**: `enum class Result`'a ekle, depodan döndür ve `result_answer` içinde bir duruma eşle. Plugin'lerin onun için bir mesaj alması için `plugins/vm.cpp` (`check_cache`) dosyasını da kontrol et.
5. **Tahliyenin kurbanları nasıl seçtiğini değiştirmek**: `cache.cpp` içinde `fit_memory`, `fit_disk` ya da `fit_game` fonksiyonlarını düzenle; "`keep`'i asla tahliye etme" kuralını koru ve her şeyi `mutex` altında tut.
