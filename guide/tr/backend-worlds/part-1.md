# backend-worlds — bölüm 1: dünya dosyaları, şekiller, oda fiziği ve panel rotaları

## Bu bölüm nedir

Ansekai, oyun geliştiricileri için bir backend'dir. Tsunagi, onun io_uring tabanlı ağ motorudur. Kura, nesne deposudur (dosyaların tutulduğu yer; bu kodda `storage::get_object` ve `storage::put_object` ile erişilir). Kumi, görsel/Luau betik sistemidir. Bir **game** (oyun), bir geliştiricinin tek projesidir. Bir **room** (oda), bir oyunun tek bir sunucuda çalışan tek maçıdır. Bir **home** (ev), bir oyunu çalıştıran tek düğümdür (sunucudur). **main**, hesap veritabanını tutan merkezi sunucudur; bir **node** (düğüm) ise filonun herhangi bir sunucusudur. Bir **template** (şablon), oda açmak için kaydedilmiş bir tariftir (oda şablonu). Bir **plugin** (eklenti), sunucuda çalışan bir Luau betiğidir. **Sync** (senkronizasyon), hareket eden nesnelerin oyuncular ile sunucu arasında aynı adımda tutulmasını sağlayan isteğe bağlı özelliktir (AnsekaiSync).

Bir **world** (dünya), bir seviyenin hareketsiz çarpışma yapısıdır: duvarlar, zeminler, mesh'ler (üçgen ağları), arazi ve hareket eden nesnelerin kısa bir listesi (toplar, kapılar, asansörler). Sihirli değeri `AWLD` olan tek bir ikili (binary) dosyadır. Unity veya Godot içindeki bir dışa aktarıcı (exporter) dosyayı yazar ve sunucuya yükler, bir oda şablonu da bir dünyayı adıyla belirtebilir. Bu şablonla açılan odalar, dünyanın çarpışma yapısını bir Jolt fizik sistemi içinde alır (Jolt burada kullanılan C++ fizik kütüphanesidir). Sunucu bunu oyuncu hareketlerini denetlemek (hile önleme cast'leri) ve hareket eden nesneleri simüle etmek için kullanır.

Bu modülün dört işi vardır. (1) `file.cpp`: bir dünya dosyasını okumak ve sıkı biçimde denetlemek, ayrıca bir tane yazmak. (2) `shapes.cpp`: denetlenmiş bir dünyayı sunucu başına bir kez Jolt şekillerine çevirmek, odalar arasında paylaşmak ve önbelleğe almak. (3) `room_world.cpp`: oda başına Jolt sistemi (`RoomWorld`); ışın atışları (raycast), şekil atışları (shape cast), hareket eden nesneler ve gövde olarak oyuncular. (4) `routes.cpp`: panelin HTTP rotaları (liste, ayrıntı, dosya, oluşturma, kaydetme, yeniden adlandırma, silme) ve dışa aktarıcının yükleme akışı (önce bilet, sonra akış halinde yükleme).

## Baştan sona nasıl çalışır

```
Exporter (Unity/Godot)                         Panel (browser)
   |  POST /api/worlds/ticket {gameId}            |  GET /api/game/worlds, /world, /world/file
   v                                              |  POST /api/game/worlds/create|save|rename|delete
upload_ticket(): main answers {url, ticket}       v
   |                                         routes.cpp handlers (Blocking)
   |  POST <home>/api/worlds/upload?name=&engine=       |
   v                                                    |
open_upload(): checks ticket, name, engine, size  <-- save_world() base64 --+
   |  Upload::write() collects bytes                    |
   |  Upload::finish() -> thread pool -> keep_upload() <-+
   v
keep_upload(): game stopped? 120 an hour? room for the bytes? -> parse() -> build() -> storage_trash row
   -> bytes there already? else put_object() -> add_version(), a transaction: world row, world_versions row, prune old

Room opens (rooms.cpp)
   worlds::shared(game, hash [, fetch])  -> cache, or fetch bytes, sha256 check, parse(), build(), keep()
   RoomWorld(shared Built)               -> Jolt PhysicsSystem with still bodies + moving objects
   room loop: step(seconds), cast(), raycast(), touching(), hold()/let_go(), place(), move_to()...
```

Bilet (ticket) akışı: dışa aktarıcı önce main'e (`/api/worlds/ticket`) oyunun nerede yaşadığını sorar. Cevap, home adresini (bu sunucunun kendisi home ise boş string) ve imzalı bir bilet verir. Yükleme işlemi home'a gider. Home bileti okur, bir bayt akışını kabul eder ve her şeyi yeniden denetler (dışa aktarıcıya asla güvenmez).

Bir dünya dosyasının yerleşimi (`parse` ve `write` kodundan):

```
bytes 0-3   "AWLD"
bytes 4-7   format number (uint32, now 1)
bytes 8-11  size of the JSON in bytes (uint32)
12 ...      JSON text  (bodies, objects, source)
padding     zeros up to a multiple of 4
rest        binary data: floats and uint32 that the bodies point into
```

Büyük diziler gerektiren her şekil (convex noktaları, mesh köşe ve indeksleri, heightfield örnekleri) bir **Part** (parça) belirtir: `offset` (ikili verinin başından itibaren bayt cinsinden uzaklık) ve `count` (kaç değer olduğu).

## Dosyalar

### `Ansekai/backend/include/ansekai/worlds/worlds.hpp` — dünya dosyasının herkese açık tipleri ve limitleri

Bu başlık dosyası limitleri, şekil tiplerini, ayrıştırılmış yapıları (`Body`, `WorldObject`, `World`) ve `parse`, `write`, `object_name` ile `add_routes` bildirimlerini tanımlar. HTTP yönlendiricisini ve nlohmann JSON'u içerir. Her şey `ansekai::worlds` isim alanındadır.

#### Sabitler `kMaxFileSize`, `kMaxBodies`, `kMaxObjects`, `kMaxKeySize`, `kMaxTriangles`, `kMaxVertices`, `kMaxHullPoints`, `kMaxSamples`, `kMaxConvexPoints`, `kMaxHeightfieldSize`, `kMaxWorlds`, `kKeptVersions`, `kMaxGameBytes`
Limitler. Değerler aşağıdaki sabitler tablosundadır. Üçgenler, köşeler, hull noktaları ve örnekler bir dosyanın bütün gövdeleri ve nesneleri için birlikte sayılır: birçoğu verinin aynı parçasını adlandırabilir, her biri yine kendi işini ve belleğini tutar. `parse`, `read_body`, `read_object`, rotalar ve `shapes.cpp` tarafından kullanılır.

#### `enum class ShapeType`
`Box, Sphere, Capsule (along y), Cylinder (along y), Convex, Mesh, Heightfield`. Tek bir gövdenin şekli. Mesh ve Heightfield yalnızca hareketsiz olabilir.

#### `struct Part`
İkili verinin içine işaret eden `offset` ve `count` (ikisi de uint64). `Reader::part` tarafından oluşturulur.

#### `struct Body`
Tek bir gövde: `name`, `position` (x,y,z), `rotation` (kuaterniyon x,y,z,w, varsayılan birim), `friction` (sürtünme, varsayılan 0.6), `restitution` (sekme, varsayılan 0), `type` ve şekil alanları: `half_extents` (box), `radius`, `half_height` (sphere, capsule, cylinder), `points` (convex, xyz float'ları), `vertices` ve `indices` (mesh), `samples`, `size` ve `scale` (heightfield; samples size x size yüksekliktir, scale x, y, z yönündeki adımdır).

#### `enum class Motion`
`Dynamic` (düşer ve itilir) ya da `Kinematic` (yalnızca oda kodunun gönderdiği yere hareket eder, kapı veya asansör gibi).

#### `struct WorldObject`
Hareket eden bir nesne: `key` (editörün verdiği kimlik; istemciler nesneyi bununla bulur), `body` (şekil ve başlangıç yeri), `motion`, `mass` (kütle, varsayılan 1).

#### `struct World`
Tüm denetimlerden geçmiş bir dosya: `bodies`, `objects`, `data` (ikili kısım), `source` (panelin göstermesi için engine, version, scene içeren JSON), `triangles` (tüm mesh'lerdeki toplam sayı).

#### `parse(std::string_view file)` -> `expected<World, string>`
Bir dosyayı okur ve denetler. Hata metni neyin yanlış olduğunu söyler. `file.cpp` içinde tanımlıdır. Çağıranlar: `keep_upload` (routes.cpp) ve `shared` (shapes.cpp).

#### `write(const World &)` -> `string`
Bir dünyanın dosya baytlarını üretir. `file.cpp` içinde tanımlıdır. Bulunan tek çağıran fuzz testi `tests/fuzz/world_fuzz.cpp`'dir (`parse(write(w))` çalışıyor mu diye bakar); sunucunun kendisi bunu hiç çağırmaz.

#### `object_name(game_id, hash)` -> `string`
Bir sürümün Kura nesne adı: `worlds/<game_id>/<hash>`. `world_file`, `keep_upload`, `shared` ve `rooms/network.cpp` tarafından kullanılır (uzak bir home dosyayı başka bir düğüme sunarken).

#### `add_routes(http::Router &)`
Rotaları kaydeder. `src/main.cpp` içinde bir kez çağrılır.

### `Ansekai/backend/include/ansekai/worlds/shapes.hpp` — bir dünyanın paylaşılan Jolt şekilleri

Denetlenmiş bir dünyanın, tüm odalarca paylaşılan değişmez Jolt şekillerine (`Built`) nasıl dönüştüğünü bildirir. `JPH::PhysicsSystem` için ileri bildirim (forward declaration) yapar, böylece başlık dosyası Jolt'u içermez.

#### `kMaxShapeMemory`, `kMaxTotalShapes`, `kKeptBuilt`, `kBuildsAtOnce`
Bir sürümün şekilleri ve bir oyunun bir sunucudaki bütün sürümleri için bellek sınırı; bir sunucudaki her oyunun toplam sınırı; hiçbir oda kullanmadığında bellekte kalan oluşturulmuş sürüm sayısı; aynı anda şekil üreten thread sayısı, böylece sunucunun geri kalanı işine devam eder.

#### `struct Built` (burada opak)
Bir sürümün şekilleri. Jolt bir şekli oluşturulduktan sonra asla değiştirmez, bu yüzden birçok thread üzerindeki odalar aynı `Built`'i aynı anda okur. Gövdesi `shapes.cpp` içindedir.

#### `build(const World &)` -> `expected<shared_ptr<const Built>, string>`
Şekilleri üretir. Hata, Jolt'un neden yapamadığını söyler (örnek: tüm noktaları tek bir düzlemde olan bir convex hull).

#### `using Fetch = std::function<std::optional<std::string>()>`
Bu sunucu dosya baytlarını tutmuyorsa onları döndüren bir geri çağrım (callback) (başka bir home'a ait oda dosyayı home'dan getirir).

#### `shared(game_id, hash, fetch = {})`
Bir sürüm için önbellekteki yapı. `fetch` olmadan dosya bu sunucunun deposundan okunur.

#### `memory(const Built &)`, `body_count(const Built &)`
Şekillerin kapladığı bayt sayısı ve `add_bodies`'in kaç hareketsiz gövde oluşturacağı.

#### `add_bodies(PhysicsSystem &, const Built &, uint16_t layer)`
Dünyanın hareketsiz gövdelerini bir sisteme ekler.

#### `struct MovingObject`
Bir odanın bildiği haliyle hareket eden bir nesnenin `key`, `name` ve `motion` alanları.

#### `moving_objects(const Built &)`
Hareket eden nesnelerin dosya sırasıyla listesi.

#### `add_objects(PhysicsSystem &, const Built &, uint16_t layer)` -> `vector<uint32_t>`
Hareket eden nesneleri (uyanık olarak) ekler ve gövde kimliklerini 32 bitlik değerler (Jolt `BodyID` indeksi artı sıra numarası) olarak dosya sırasıyla döndürür.

#### `total_memory()` -> `int64_t`
Bu sunucudaki tüm dünyaların şekillerinin şu anda kapladığı bayt sayısı. (Grep, `total_memory` veya `memory` için bu modül dışında çağıran bulmadı; `body_count`, `RoomWorld` kurucusu tarafından çağrılır.)

### `Ansekai/backend/include/ansekai/worlds/room_world.hpp` — oda başına fizik sistemi

`CastShape`, `Hit`, `ObjectState` ve `RoomWorld` sınıfını bildirir. Jolt iç yapıları `struct State` arkasında gizlidir (pimpl, `unique_ptr` ile tutulur). `plugins/physics.cpp` (Luau API'si), `rooms/rooms.cpp` (oluşturur ve sahiplenir), `rooms/sync.cpp` (hile önleme denetimleri ve nesne sahipliği) tarafından kullanılır.

#### `struct CastShape`
Bir cast'in hareket ettirdiği şekil, örneğin bir oyuncu. `Kind` değeri `Box`, `Sphere` veya `Capsule` (y boyunca) olur. Alanlar: `kind` (varsayılan Sphere), `half_extents` (her biri 0.5), `radius` (0.5), `half_height` (0.5).

#### `struct Hit`
Bir ışının ya da cast'in sonucu: `point`, `normal`, `fraction` (hareket boyunca 0..1), `depth` (bir şeyin içinde başlayan şeklin onun ne kadar içinde olduğu).

#### `struct ObjectState`
`position`, `rotation` (x,y,z,w), `velocity`, `asleep`.

#### `class RoomWorld`
Kopyalama silinmiştir. Üyeler `room_world.cpp` başlığı altında anlatılır.

### `Ansekai/backend/src/worlds/file.cpp` — dünya dosyasını okuma, denetleme ve yazma

Elle yazılmış, sıkı bir ayrıştırıcıdır. Her sayı sonlu (finite) olması ve aralığı açısından denetlenir. Okuma ilk sorunda durur ve hata gövdeyi ile alanı belirtir, örneğin `bodies[3]: radius must be more than 0`.

#### Sabitler `kMagic`, `kFormat`, `kHeaderSize`, `kMaxCoordinate`, `kMaxExtent`, `kMaxStep`, `kMaxFriction`, `kMaxNameSize`, `kMaxSourceText`
Dosyaya özel limitler (tabloya bakın).

#### `read_u32(bytes, at)` (özel)
`memcpy` ile little-endian bir uint32 okur. Çağıranlar `at + 4`'ün baytların içinde olduğundan emin olmalıdır (çağıranlar bunu yapar: önce başlık boyutu denetlenir; mesh indeksleri `part` tarafından aralık denetiminden geçer).

#### `class Reader` (özel)
Tek bir gövde JSON'unun alanlarını okur. İkili veriye bir referans ve `bodies[2]` gibi bir metin tutar. `error` ilk sorundur (sonraki sorunlar `fail` tarafından yok sayılır).
- `number(body, name, low, high, fallback)`: tek bir sayı. Eksikse ve yedek değer (fallback) varsa onu döndürür. Yedek değer yokken eksikse, sayı değilse, sonlu değilse ya da aralık dışındaysa hatayı ayarlar ve 0 döndürür.
- `size(body, name)`: 0..`kMaxExtent` üzerinde `number` gibidir ama 0'dan büyük olmalıdır (Jolt hiçbir şeyden şekil yapamaz).
- `numbers<Count>(body, name, low, high, fallback)`: tam olarak `Count` sayılı bir dizi, her biri denetlenir. Örnek: `position` 3 sayı, `rotation` 4 sayı ister.
- `part(body, name, stride)`: `{offset, count}` okur. Anahtarları `find` ile arar (sabit bir JSON'da sonun ötesini okuyabilecek `[]` ile asla). İkisi de işaretsiz tamsayı olmalıdır. Offset 4'ün katı olmalı ve `offset + count*stride` verinin içinde kalmalıdır. Denetimler taşma (overflow) olmasın diye bölme ve çıkarma ile yazılmıştır.
- `check_floats(part, per_value, limit, name)`: parçadaki her float sonlu ve `limit` içinde olmalıdır; ilk hatada durur.
- `fail(problem)`: yalnızca ilk hatayı, gövdenin yeri öneki ile kaydeder.

#### `shape_type(name)` (özel)
Metni (`box`, `sphere`, `capsule`, `cylinder`, `convex`, `mesh`, `heightfield`) `ShapeType`'a eşler; bilinmiyorsa `nullopt`.

#### `type_name(type)` (özel)
Ters eşleme, `body_json` tarafından kullanılır.

#### `struct Totals`, `add(read, total, count, limit, what)` (özel)
`Totals`, bir dosyanın gövdelerinin birlikte adlandırdığını tutar: `triangles`, `vertices`, `points`, `samples`. `add` bunlardan birine ekler ve sınırını aşınca okuyucuyu hatayla bitirir ("the heightfields have more samples than ..."). Bir gövdenin verisine bakılmadan önce çalışır; böylece aynı veriyi binlerce kez adlandıran küçük bir dosya hemen reddedilir.

#### `read_body(item, index, data, totals)` (özel)
Tek bir gövdeyi okur. Adımlar: bir nesne (object) olmalı; isteğe bağlı `name` (metin, en fazla 128 bayt); `position` (zorunlu, 100000 içinde); `rotation` (varsayılan birim, her bileşen -2..2); `friction` (0..10, varsayılan 0.6); `restitution` (0..1, varsayılan 0). Rotasyon uzunluğu 1'e 0.01 kadar yakın olmalı, sonra tam 1 olması için uzunluğuna bölünür. Ardından `shape.type` denetimleri seçer:
- Box: `halfExtents` üç sayı, hepsi 0'dan büyük.
- Sphere: `radius`.
- Capsule/Cylinder: `radius` ve `halfHeight`.
- Convex: `points` parçası (stride 12), 4 ila 256 nokta, bütün gövdelerde en fazla 1.000.000, float'lar 10000 içinde.
- Mesh: `vertices` (stride 12) ve `indices` (stride 4); en az 3 köşe, indeks sayısı 3'ün katı; bütün gövdelerde en fazla 6.000.000 köşe ve 2.000.000 üçgen; sonra float'lar 100000 içinde ve her indeks köşe sayısının altında.
- Heightfield: `size` 4..2049 arası işaretsiz tamsayı, `samples` parçası, `scale` üç sayı (0..1000, hepsi 0'dan büyük), örnek sayısı size x size olmalı, bütün gövdelerde en fazla `kMaxSamples` (en büyüklerinden dört tane), float'lar 100000 içinde.
`Body`'yi ya da hatayı döndürür.

#### `read_object(item, index, data, totals, keys)` (özel)
Hareket eden bir nesneyi okur. `read_body`'yi gövdelerle aynı `totals` ile yeniden kullanır, hata önekini `bodies[`'dan `objects[`'a çevirir ve Mesh ile Heightfield'ı reddeder. `key` 1 ila 64 karakter, harf, rakam, `-` ve `_` olmalı ve benzersiz olmalıdır (`keys` kümesine karşı denetlenir). İsteğe bağlı `motion` (`dynamic` veya `kinematic`) ve `mass` (0.01 ila 100000, varsayılan 1).

#### `put_u32(bytes, value)` (özel)
Bir uint32'yi makine sırasıyla (little endian) ekler.

#### `part_json(part)`, `body_json(body)` (özel)
Bir parçanın ve bir gövdenin JSON'unu üretir (`read_body`'nin tersi). `name` yalnızca boş değilse yazılır.

#### `parse(file)`
Sırayla denetler: boyut en fazla 32 MB; en az 12 bayt ve `AWLD` sihirli değeri; format 1'e eşit; JSON boyutu sığıyor; veri başlangıcı (başlık + 4'ün katına yuvarlanmış JSON) dosyanın içinde; JSON ayrışıyor (istisna yok: `core::parse_json`) ve en fazla 16384 elemanlı bir `bodies` dizisi var; her gövde `read_body` ile; isteğe bağlı `objects` (dizi, en fazla 256, `read_object` ile); isteğe bağlı `source` içinde yalnızca en fazla 100 baytlık `engine`, `version`, `scene` metinleri kopyalanır. İkili veri `World::data` içine kopyalanır. Yan etki: yok. Çağıranlar: `keep_upload`, `shared`.

#### `write(world)`
JSON'u üretir (`bodies`, `source` ve yalnızca varsa `objects`), sonra sihirli değeri, formatı, JSON boyutunu, JSON'u, 4'ün katına kadar sıfır dolgusunu, ardından ikili veriyi yazar. `parse(write(w))` eşit bir dünyayı geri vermelidir.

#### `object_name(game_id, hash)`
`"worlds/" + game_id + "/" + hash` döndürür, id küçük harfle (`db::id`); böylece çağıran ne yazmış olursa olsun her sürümün tek adı vardır.

### `Ansekai/backend/src/worlds/shapes.cpp` — Jolt şekillerini üretme ve önbelleğe alma

Bir `World`'ü `Built`'e çevirir ve birçok odanın tek bir yapıyı paylaşması için süreç genelinde bir önbellek tutar.

#### `kConvexRadius` (0.05)
Jolt convex şekillerin köşelerini bu kadar yuvarlar; ince bir kutu daha azını alır (bu değer ile en küçük yarı boyutunun küçüğü).

#### `struct Built`
`parts` (hareketsiz gövdeler: şekil, konum, rotasyon, sürtünme, sekme), `objects` (hareketli: şekil, konum, rotasyon, kütle, sürtünme, sekme), `moving` (aynı sırayla `MovingObject` listesi) ve `bytes` (kullanılan bellek) tutar.

#### `worlds_host()` (özel)
Statik bir `plugins::physics::Host`. Oluşturma sırasındaki Jolt bellek ayırmaları (`Paying` aracılığıyla) ona yazılır, böylece paylaşılan bir şeklin belleği, onu tesadüfen üreten odaya değil sunucuya ait olur. `total_memory()` onun `bytes` değerini okur.

#### `vec(...)`, `quat(...)`, `floats_of(data, part, per_value)` (özel)
Dizileri Jolt tiplerine çevirir (kuaterniyon normalize edilir) ve verinin bir parçasını `vector<float>` içine kopyalar.

#### `made(result, what)` (özel)
Bir Jolt `ShapeResult`'ı değere ya da `"<what>: <jolt error>"` hatasına çevirir.

#### `convex_shape(body, data, what)` (özel)
Bir ilkel (primitive) ya da convex hull üretir. Diğer tipler `"<what>: not a convex shape"` döndürür. `make` tarafından ve nesneler için kullanılır.

#### `Material`, `struct Group` (özel)
Her (sürtünme, sekme) çifti için bir grup. Her grubun ilkeller için bir compound'u, mesh'ler için bir köşe listesi ve bir üçgen listesi vardır.

#### `make(world)` (özel)
`plugins::physics::start()` çağırır (Jolt kurulumu). Her gövde için: bir mesh, köşelerini (konum ve rotasyonla dünya uzayına taşınmış) ve indekslerini kendi malzeme grubuna ekler, böylece binlerce mesh birkaç gövdeye dönüşür; bir heightfield kendi parçası olur; geri kalan her şey grubunun compound'una eklenir. Döngüden sonra her grup bir compound parçası ve bir mesh parçası olur (Jolt sıfır alanlı üçgenleri atar, bu yüzden yalnızca onlardan oluşan bir mesh hatayla başarısız olur). Her nesne kendi merkezi etrafında kendi şeklini alır. Ardından bellek, ziyaret edilen şekiller üzerinde `GetStatsRecursive` ile sayılır (paylaşılan şekiller bir kez sayılır) ve toplam en fazla `kMaxShapeMemory` (256 MB) olmalıdır, aksi halde hata döner.

#### `struct Cache`, `cache()` (özel)
Bir mutex ve üç map: `made` (zayıf işaretçiler: bir oda tuttuğu sürece canlı), `making` (paylaşılan future'lar: aynı dünyayla açılan iki oda tek bir yapıyı bekler), `kept` (son 8 oluşturulmuş sürüme, her biri oyunuyla birlikte, güçlü işaretçilerin deque'si).

#### `total_limit()` (özel)
Her oyunun şekillerinin bu makinede birlikte tutabileceği bellek: `kMaxTotalShapes` (4 GB) ya da makinenin belleğinin dörtte biri, hangisi küçükse. Bir kez okunur.

#### `memory_of(cache, game_id)` (özel)
Bir oyunun bu sunucudaki canlı sürümlerinin, odaların tuttuklarının ve saklananların, kapladığı bayt.

#### `keep(cache, game_id, key, built)` (özel)
Mutex tutulurken yeni bir sürümü önbelleğe koyar; dönen metin neden koyamadığıdır. Önce `made` içindeki süresi dolmuş girdiler gider. Oyun `kMaxShapeMemory`'yi aşacaksa `kept` içindeki sürümleri gider; hâlâ fazlaysa, yani açık odalar tutuyorsa, "the worlds of the open rooms take more than 256 MB on this server" döner. Sonra 8'den az kalana ve sunucu `total_limit()` altına inene kadar `kept`'in en eskileri gider; hâlâ üstündeyse "this server has no memory left for worlds" döner. Aksi halde sürüm `made` ve `kept` içine girer.

#### `build(world)`
`kBuildsAtOnce` (2) yerden birini bekler (bir semaphore), `worlds_host()` için bir `Paying` açar, `make` çağırır ve `std::bad_alloc`'ı `"its shapes don't fit in memory"` hatasına çevirir. `keep_upload` (bir dosyanın saklanmadan önce üretilebildiğini kanıtlamak için) ve `shared` tarafından çağrılır.

#### `shared(game_id, hash, fetch)`
Anahtar `game_id/hash`'tir. Kilit altında: canlı bir önbellekli `Built` varsa onu döndürür; yoksa ya zaten süren yapımı bekler ya da bir promise kaydeder. Yapıcı baytları getirir (verilmişse `fetch()`, yoksa `storage::get_object(object_name, kMaxFileSize)`), `sha256_hex(bytes) == hash` olmasını şart koşar (diskte değişmiş bir dosya farklı bir hash'tir), sonra `parse` ve `build` yapar. Her istisna bir hata sonucuna dönüşür. İyi bir sonuç `keep`'ten geçer; oyunun ya da sunucunun ona yer verecek belleği yoksa sonuç bu nedene dönüşür. `making` silinir ve promise her zaman tamamlanır, böylece bekleyenler asla takılı kalmaz. Hatalar önbelleğe alınmaz; varsayılan hata metni "the file of the world is missing"dir. Oda açılırken `rooms.cpp` tarafından çağrılır (yerel home: fetch yok; uzak: `rooms::network::fetch_world` ile getirme).

#### `memory(built)`, `body_count(built)`
`bytes` ve `parts.size()` döndürür.

#### `add_bodies(system, built, layer)`
Her parça için, sürtünmesi ve sekmesiyle Static bir gövde oluşturur, etkinleştirilmez. Kilitsiz gövde arayüzünü kullanır (tek kullanıcı odanın thread'idir).

#### `moving_objects(built)`
`moving` döndürür.

#### `add_objects(system, built, layer)`
Her nesne için Kinematic veya Dynamic bir gövde oluşturur; kütle geçersiz kılma (atalet hesaplanır), `LinearCast` hareket kalitesi (hızlı bir top iki adım arasında ince bir duvarın içinden geçmemeli) ve etkinleştirilmiş olarak. Kimlikleri döndürür.

#### `total_memory()`
`worlds_host().bytes`.

### `Ansekai/backend/src/worlds/room_world.cpp` — tek bir odanın Jolt sistemi

Bir dünya ile açılan her oda bir `RoomWorld` sahiplenir. Odanın kendi thread'inden kullanılır (kilit yok; kilitsiz Jolt arayüzleri bilerek kullanılır). Bellek ayıran her herkese açık çağrı bir `Paying` açar, böylece bellek bu odanın `Host`'una yazılır.

#### Sabitler `kMovingBodies`, `kMinPairs`, `kStepLength`, `kMaxCollisionSteps`, `kMaxStepTime`
Tabloya bakın. Katmanlar ve kuralları `plugins/physics_step.hpp` dosyasından gelir, Luau'nun dünyalarındakiler aynıdır.



#### `vec`, `array_of`, `quat`, `shape_of` (özel)
Dönüştürücüler. `quat`, uzunluk sıfıra yakınsa birim kuaterniyona düşer (burada hatalı bir kuaterniyon asla çökmeye yol açmaz). `shape_of(CastShape)` bir Box (convex yarıçapı en küçük yarı boyutun yarısından fazla değil), Capsule veya Sphere üretir.

#### `class Walls` (özel gövde filtresi)
Bu filtreli bir cast yalnızca hareketsiz gövdelere ve listelenen nesnelere çarpar.

#### `struct RoomWorld::State`
Şu sırayla tutar: `host` (ilk sırada, böylece en son yok edilir), `world` (paylaşılan `Built`), `tree` ve `max_bodies`, bir adımın `time`'ı ile ona soran iki filtre ve dinleyici, Jolt `system`, bir malloc geçici ayırıcısı (temp allocator), tek thread'li bir iş sistemi (job system), `objects` (dosya sırasıyla BodyID'ler), `glides` (bir hedefe giden kinematic nesneler: konum, rotasyon, kalan saniye), `players` (nesne kimliğinden gövdeye ve son kabul edilen yere), `held` (bir oyuncunun tuttuğu nesneler). Ayrıca özel `cast` yardımcısı vardır.

#### `RoomWorld::RoomWorld(world)`
Jolt'u başlatır, bir `Paying` açar, sistemi boyutlandırır: gövde kapasitesi hareketsiz gövde sayısı artı 256'dır (`kMovingBodies`), çiftler bunun iki katıdır (en az 64). Sistemin kendisi daha fazlası için yer alır (`Tree::room_for`), gerçek sınır `max_bodies`'tir. Hareketsiz gövdeleri ve hareket eden nesneleri ekler ve `OptimizeBroadPhase` çağırır. `rooms.cpp` çağıranı bunu `make_unique` ile oluşturur.

#### `RoomWorld::~RoomWorld()`
Durumu bir `Paying` altında sıfırlar, böylece her blok, bedelini ödeyen host'a karşı serbest bırakılır.

#### `raycast(from, to)`
Bir noktadan diğerine bir ışının ilk çarpışması (`to - from` ışının yönü ve uzunluğudur). Nokta, fraction ve yüzey normalini döndürür (gövde kilidi başarısız olursa normal sıfır kalır).

#### `State::cast(moved, from, to, turn, filter)`
Arka yüzlerin sayıldığı (tek taraflı bir duvar iki taraftan da sayılır) ve en derin noktanın döndürüldüğü şekil cast'i. En yakın çarpışmayı döndürür: temas noktası, normal (penetrasyon ekseninin tersi; eksen çok küçükse sıfırlar), fraction, depth (asla negatif değil). Çarpışma yoksa `nullopt`.

#### `cast(shape, from, to, rotation, walls)`
Şekli üretir ve cast eder. `walls == nullptr` ise her gövde sayılır. Aksi halde yalnızca hareketsiz gövdeler ve listelenen nesneler (hareket eden nesnelere indeksler) sayılır. Sync denetimlerinde, biraz önce hareket etmiş bir top veya kapı oyuncuyu engellemesin diye kullanılır.

#### `cast_object(index, from, to, rotation, walls)`
Aynısı, bir dünya nesnesinin şekliyle (bir oyuncunun tuttuğu nesneler için). Nesnenin kendisi walls dışında bırakılır. Aralık dışı bir indeks denetlenmez (belirsiz: çağıranlar geçerli indeks vermelidir).

#### `touching(index, margin)`
`margin` içinde nesneyle çarpışan gövdeleri toplar ve aralarındaki oyuncuların (`put_player`'dan) kimliklerini tekrarsız döndürür.

#### `hold(index, position, rotation)` ve `let_go(index, velocity)`
`hold`: henüz tutulmuyorsa glide'ını iptal eder ve kinematic yapar; odanın kabul ettiği yeri kaydeder. `let_go`: tutulmuyorsa hiçbir şey yapmaz; kinematic olmayan bir nesne yeniden dynamic olur; sonra hızı ayarlar.

#### `objects()`, `key(index)`, `kinematic(index)`, `find(key)`
Hareket eden nesnelerin sayısı, anahtarı, hareket tipi ve anahtarla arama (`find` hiçbiri yoksa `nullopt` döndürür).

#### `state(index)`
Güncel konum, rotasyon, hız ve uyuyor (asleep) bayrağı.

#### `place(index, position, rotation)`
Bir nesneyi ışınlar, glide'ını iptal eder ve uyandırır.

#### `set_velocity(index, velocity)`
Doğrusal hızı ayarlar ve gövdeyi etkinleştirir.

#### `add_impulse(index, impulse)`
Dynamic bir nesneye vuruş uygular; kinematic nesneler yok sayılır.

#### `move_to(index, position, rotation, seconds)`
Yalnızca kinematic nesneler için: o süre içinde bir hedefe glide kaydeder (en az 1/240 sn). `step` sırasında yoldaki şeyleri iter. Dynamic nesneler üzerinde etkisi yoktur.

#### `put_player(object, shape, position, rotation)`
Bir oyuncunun senkronize nesnesi için kinematic bir gövde üretir (ya da günceller). Capsule ve sphere dik kalır (birim rotasyon); yalnızca box rotasyonu kullanır. Dünya `max_bodies` gövde tutuyorsa sessizce hiçbir şey yapmaz. Her yeni gövde `tree`'ye söylenir.

#### `drop_player(object)`
O oyuncunun gövdesini kaldırır ve yok eder.

#### `step(seconds)`
Pozitif olmayan süreyi yok sayar. Adım uzunluğu 0.25 sn'ye kısaltılır. Her glide, gövdesini `MoveKinematic` ile yolun bir payı kadar hareket ettirir, böylece gerçek hızla iter; biten glide'lar kaldırılır ve hızları sonradan sıfırlanır. Oyuncular ve tutulan nesneler kabul edilen yerlerine taşınır. Çarpışma adımları `ceil(length / (1/60))` olup 1..4 arasına sıkıştırılır. Sonra `system.Update`, en çok `kMaxStepTime` (200 ms): süre bitince bu adımda artık hiçbir şey birbirine değmez ve adım biter.

#### `late()`
Son adımın süresi bitti mi. O zaman birbirine değen bazı şeyler birbirinin içinden geçmiştir. `rooms.cpp`, dünyası üst üste beş kez geç kalan bir odayı bitirir.

#### `memory()`
Bu odanın host'una yazılan bayt sayısı (paylaşılan şekiller hariç).

### `Ansekai/backend/src/worlds/routes.cpp` — panel rotaları ve dışa aktarıcı yüklemesi

Tüm JSON rotaları `RouteMode::Blocking`'dir (veritabanı kullandıkları için thread havuzunda çalışırlar). Yükleme rotası bir akış (stream) rotasıdır.

#### Sabitler `kMaxNameSize` (64), `kMaxPanelFile`, `kMaxUploads`, `kUploadsOfGame`, `kUploadTicket`, `kUploadPurpose`
Tabloya bakın.

#### `uploads`, `uploads_mutex`, `begin_upload(game_id)`, `end_upload(game_id)`
Dışa aktarıcı yüklemeleri bu sunucuda süren oyunlar. `begin_upload` bir yer alır; 4 yer doluysa ya da bu oyunun zaten bir yüklemesi varsa false döner: her yükleme, denetlenene kadar dosyasını bellekte tutar. `end_upload` yeri geri verir.

#### `struct Uploader`
Bir biletten okunan kullanıcı kimliği ve oyun kimliği.

#### `local_key()`, `now_seconds()`, `local_ticket(user, game)`, `read_local_ticket(ticket)`
Oyunun home'u bu sunucu olduğunda bilet `world.<user>.<game>.<until>.<hmac>` biçimindedir ve süreç başlangıcında üretilen rastgele bir anahtarla imzalanır (süreç kadar yaşar; bir bilet yalnızca 10 dakika yaşar). Okuyucu öneki, sabit zamanlı `same_text` ile HMAC'i, biçimi ve süresinin dolmadığını denetler. Ağı olmayan bir sunucunun main anahtarı yoktur, bu yüzden bu yerel anahtarı kullanır.

#### `text_field(body, name)`, `valid_name(name)`, `known_engine(engine)`
`text_field`: string alan ya da boş. `valid_name`: 1 ila 64 karakter, harf, rakam, boşluk, `-`, `_`, `.`; başta ya da sonda boşluk yok. `known_engine`: `unity` veya `godot`.

#### `panel_game(request, game_id)`
Kullanıcı oturum açmışsa, kimlik bir UUID ise ve `games::find_game` bu kullanıcının oyunun bu sunucudaki sahibi olduğunu söylüyorsa oyun kimliğini küçük harfle döndürür; aksi halde `nullopt` (rotalar başka oyunları ele vermemek için 404 yanıtlar).

#### `world_json(row)`, `kWorldColumns`, `world_query(where)`
Satırdan JSON'a: id, name, engine, `locked` (engine `panel` değilse true: dışa aktarılmış bir dünya panelde düzenlenemez), version, updatedAt, geçerli sürümün size/bodies/triangles değerleri (yoksa null). Sorgu, `world_versions`'ı geçerli sürümde LEFT JOIN yapar.

#### `list_worlds` — `GET /api/game/worlds?id=<game>`
Oyunun dünyalarını küçük harfli ada göre listeler, ayrıca `bytes` (farklı dosyaların toplamı) ve `limits` (worlds, bytes, fileSize). 404 `game_not_found`.

#### `world_detail` — `GET /api/game/world?id=&worldId=`
Tüm `versions` ile (en yeni önce; `source` ve `hash` dahil) tek bir dünya ve onu adıyla belirten, canlı sürümleriyle birlikte `templates`. 404 `world_not_found`.

#### `world_file` — `GET /api/game/world/file?id=&worldId=&version=`
Bir sürümün ham baytlarını döndürür (`application/octet-stream`, önbellek başlığı `private, max-age=31536000, immutable`, bir hash asla değişmediği için güvenlidir). Sürüm en fazla 9 haneli olmalıdır. Bu sunucudaki Kura'yı okur (yorum, büyük bir dosyanın home'dan bir panel biletiyle geldiğini söyler; rotanın kendisi yalnızca yerel depoyu okur). Yoksa 404.

#### `create_world` — `POST /api/game/worlds/create {gameId, name}`
Boş bir panel dünyası oluşturur (engine `panel`, sürüm satırı yok). Oyun sizin değilse 404 `game_not_found`, ad kötüyse 400 `invalid_name`. Bir transaction içinde oyun satırını kilitler (`FOR UPDATE`), 20 dünya limitini denetler (409 `too_many_worlds`) ve `ON CONFLICT DO NOTHING` ile ekler (409 `name_taken`). 201 döndürür.

#### `rename_world` — `POST /api/game/worlds/rename {gameId, worldId, name}`
Adı denetler (400 `invalid_name`) ve başka hiçbir dünyanın onu kullanmadığını denetler (409 `name_taken`), sonra günceller ve `{}` yanıtlar. Neden: bir dışa aktarım dünyasını adıyla bulur, bu yüzden yeni bir ad, sonraki dışa aktarımı yeni bir dünya yapar.

#### `delete_world` — `POST /api/game/worlds/delete {gameId, worldId}`
Bir şablon dünyayı adıyla belirtiyorsa ya da canlı sürümü onunla açılıyorsa 409 `world_in_use` ve şablon adları listesiyle reddeder. Aksi halde satırı siler; sürümler onunla birlikte gider (cascade) ve bir dosyanın son kullanıcısı onu çöpe gönderir (bir veritabanı trigger'ı, kod yorumlarında anılır).

#### `upload_ticket` — `POST /api/worlds/ticket {gameId}`
Yalnızca main (bir düğüm 404 yanıtlar). Oturum açmayı (401) ve sahip olunan, silinmemiş bir oyunu (404) şart koşar, durdurulmuş olanı reddeder (`games::refuse_stopped`: 423 `game_locked`, 403 `account_suspended`). Home başka bir düğümse ve beklemede ya da kapalıysa: 503 `node_down`. `{url, ticket, maxSize}` yanıtlar: bu sunucu home ise `url` boştur; bilet yereldir ya da `world_upload` amacıyla `network::homes::member_ticket` tarafından verilen bir üye biletidir. Kod yorumu nedenini açıklar: bir panel bileti, oyunun home'undaki tüm rotaları açardı; yalnızca dünya yazabilen bir deploy anahtarı onu almamalıdır.

#### `add_version(database, game, name, engine, object, hash, size, world)`
Baytları depoda olan bir sürümün satırı; oyun satırını kilitleyen tek bir transaction içinde, böylece dünyalarının yüklemeleri tek sırada durur. Panel kaydetmeleri mevcut bir panel dünyası ister (409 `world_locked`); yeni bir ad, sürüm 1 ile dünyayı oluşturur (limit 20); mevcut bir panel dünyası bir dışa aktarımı reddeder (409 `world_of_the_panel`); aksi halde sürüm eski + 1'dir. En yeni sürüm aynı hash'e sahipse hiçbir şey değişmez: çöp satırı kaldırılır ve cevap `{unchanged: true}` olur. Aksi halde `world_versions` ekler, `worlds`'ü günceller ve çöp satırını kaldırır. Bu onu kilitler, buradan sonra hiçbir süpürme baytlara dokunmaz; yine de gitmişlerse cevap 500 `storage_failed` olur ve hiçbir şey saklanmaz. Son olarak `version - 30` ve altındaki sürümleri, bir şablon sürümü onlarla açılmıyorsa siler. Dünya ve sürümle 201 döndürür.

#### `keep_upload(user, game, name, engine, file)`
Çekirdek. Thread havuzunda çalışır. Bir şeye mal olmayan her şey, dosyaya bakılmadan önce gelir: oyunu bul (404), `games::refuse_stopped` (423, 403; kilitten önce alınmış bir bilet işe yaramaz), bir oyunun saatte 120 yüklemesi (`Retry-After` ile 429 `rate_limited`, `kUploadsOfGame`; panelin kayıtları da sayılır). Sonra hash. Bu hash oyun için henüz saklanmadıysa `storage::reserve`, sürüm satırını alana kadar baytların yerini tutar: boş diske (507 `disk_full`) ve oyunun 512 MB'ına (413 `worlds_full`) göre; böylece aynı anda gelen yüklemeler birbirini sayar. Ardından `parse` (mesajla 400 `invalid_world`) ve `build` (yine 400: Jolt'un üretemediği bir dosya asla bir odaya ulaşmaz). Sonra 1 gün sonra vadesi dolan `storage_trash` satırı: aradaki bir çökme geride hiçbir şey bırakmaz ve eski bir sürümün aynı baytlarını o anda çıkaran bir süpürme beklenir. Ancak ondan sonra depoya baytların gerçekten ve doğru boyutta orada olup olmadığını sorar, değilse `put_object` ile getirir (500 `storage_failed`). En son `add_version`. O reddederse çöp satırının vadesi hemen gelir (`-infinity`); başka bir sürüm baytları adlandırıyorsa süpürme onlara yine dokunmaz.
Dosyanın okunması ve kurulması oyunun adına çalışır (`core::crashes::Running`); kodu bu sunucuda dinlenen bir oyunun bölümü kurulmaz, nedenini 400 `invalid_world` söyler.

#### `from_base64(text)`
OpenSSL `EVP_DecodeBlock` ile çözer; uzunluk 4'ün katı olmalıdır; dolgu baytlarını çıkarır.

#### `save_world` — `POST /api/game/worlds/save {gameId, worldId, file(base64)}`
Panel editörü kendi dünyasını kaydeder. Base64 metni yaklaşık `kMaxPanelFile / 3 * 4 + 4` karakteri aşamaz (512 KB dosya). Sonra dünyanın güncel adıyla `keep_upload(..., "panel", ...)` çağrılır. Hatalı base64 için 400 `invalid_world`.

#### `class Upload` (bir `http::Exchange`)
Akış halindeki bir gövdeyi toplar. Kurucu `size` bayt ayırır. `write`, başlığın duyurduğundan fazla baytı reddeder (`done(false)`). `finish` tam olarak `size` bayt ister (400 `incomplete_upload`), sonra `keep()`'i engelleyici (blocking) thread havuzuna, `game:<oyun>` grubunun `worlds:<oyun>` şeridine, bir `http::Returning` ile gönderir; cevap döngüye geri gönderilir. Havuz reddederse: `busy_response`. Yıkıcı `end_upload` çağırır. `keep()`, `keep_upload`'ı çağırır ve istisnaları 500 `server_error`'a çevirir (ve stderr'e kaydeder).

#### `open_upload(request, body_size, context)`
Bileti `X-Ansekai-Ticket` başlığından okur (önce yerel, sonra üye bileti), UUID'leri şart koşar, `name`, `engine`, boyutu denetler (0 için 400, 32 MB üstü için 413 `world_too_large`) ve `begin_upload` ile bir yer alır (yer yoksa `busy_response`: sunucuda 4, bir oyunun bir). `Upload`'ı döndürür. Eksik ya da kötü bilet 401 `invalid_ticket` verir; kötü `name` 400 `invalid_name`; unity/godot dışında bir engine 400 `invalid_engine`. Yer, `Upload` var olmadan önce alınır: yıkıcısı onu geri verir; `Upload` oluşturulamazsa (dosyaya bellek yoksa) yeri `open_upload` geri verir ve hatayı yeniden fırlatır.

#### `add_routes(router)`
Kaydeder: GET `/api/game/worlds`, GET `/api/game/world`, GET `/api/game/world/file`, POST `/api/game/worlds/create`, `/save`, `/rename`, `/delete`, POST `/api/worlds/ticket` ve akış POST'u `/api/worlds/upload`.

## Ayarlar, sabitler ve limitler

| Name | Value | Meaning |
|---|---|---|
| `kMaxFileSize` | 32 MB | en büyük dünya dosyası |
| `kMaxBodies` | 16384 | dünya başına hareketsiz gövde |
| `kMaxObjects` | 256 | dünya başına hareket eden nesne (bir odanın senkronize nesneleri için de geçerli) |
| `kMaxKeySize` | 64 | nesne anahtarının uzunluğu |
| `kMaxTriangles` | 2,000,000 | toplam mesh üçgeni |
| `kMaxVertices` | 6,000,000 | toplam mesh köşesi, üçgen başına üç |
| `kMaxHullPoints` | 1,000,000 | convex şekillerin toplam noktası |
| `kMaxSamples` | 4 x 2049 x 2049 | toplam heightfield örneği |
| `kMaxConvexPoints` | 256 | convex bir şeklin noktaları (en az 4) |
| `kMaxHeightfieldSize` | 2049 | heightfield kenarı (en az 4) |
| `kMaxWorlds` | 20 | oyun başına dünya |
| `kKeptVersions` | 30 | dünya başına tutulan sürüm, bir şablon sürümünün adını verdikleri hariç |
| `kMaxGameBytes` | 512 MB | oyun başına farklı dosyaların toplamı |
| `kMaxShapeMemory` | 256 MB | bir sürümün şekillerinin ve bir oyunun bir sunucudaki bütün sürümlerinin Jolt belleği |
| `kMaxTotalShapes` | 4 GB ya da makinenin dörtte biri | bir sunucudaki her oyunun şekillerinin Jolt belleği |
| `kKeptBuilt` | 8 | odası olmadan bellekte tutulan oluşturulmuş sürüm |
| `kBuildsAtOnce` | 2 | aynı anda şekil üreten thread |
| `kMagic`, `kFormat`, `kHeaderSize` | `AWLD`, 1, 12 | dosya başlığı |
| `kMaxCoordinate` | 100000 | konum ve mesh/örnek limiti (float hassasiyeti) |
| `kMaxExtent` | 10000 | boyutlar, convex noktalar |
| `kMaxStep` | 1000 | heightfield ölçeği |
| `kMaxFriction` | 10 | sürtünme limiti (sekme 0..1) |
| `kMaxNameSize` (file.cpp) | 128 | gövde adı baytı |
| `kMaxSourceText` | 100 | her source metninin baytı |
| `kConvexRadius` | 0.05 | Jolt convex yuvarlama |
| `kStill`, `kMoving` | layer 0, 1 | nesne katmanları |
| `kMovingBodies` | 256 | hareket eden nesneler ve oyuncular için yedek gövde yuvası |
| `kMinPairs` | 64 | en az gövde çifti |
| `kStepLength` | 1/60 s | en uzun çarpışma adımı |
| `kMaxCollisionSteps` | 4 | `step` başına çarpışma adımı |
| `kMaxStepTime` | 200 ms | bir `step`'in süresi, bir sahne en çok birkaç milisaniye ister |
| step cap | 0.25 s | `step` daha uzun süreyi keser |
| `kMaxNameSize` (routes.cpp) | 64 | dünya adı |
| `kMaxPanelFile` | 512 KB | panelde kaydedilen dosya |
| `kMaxUploads` | 4, bir oyunun bir | sunucu başına aynı anda yükleme |
| `kUploadsOfGame` | saatte 120 | bir oyunun yüklemeleri ve panel kayıtları |
| `kUploadTicket` | 10 minutes | bilet ömrü |
| `kUploadPurpose` | `world_upload` | üye bileti amacı |
| trash delay | 1 day | sürüm satırı var olmadan önce `storage_trash` vade süresi |

## Dikkat edilmesi gereken tuzaklar

- Saklanan bir dosya `parse` ve `build`'den geçmiş olmalıdır. Bunu öyle tutun; odalar `shared`'i çağırır, o da yeniden ayrıştırır ve üretir ve sha256'yı hash'e karşı denetler.
- Önbellek hataları önbelleğe alınmaz: bozuk bir sürümle açılan her oda yapımı yeniden dener.
- `RoomWorld` thread-safe değildir. Kilitsiz Jolt arayüzlerini kullanır ve odanın thread'inden kullanılmalıdır. `Built` içindeki şekiller paylaşılır ve salt okunurdur.
- Bellek muhasebesi: bellek ayıran her Jolt çağrısının etrafında daima `Paying` bulundurun. `host` üyesi `State` içinde bilerek ilk sırada bildirilir, böylece en son yok edilir. Sırasını değiştirmeyin.
- Oyuncu gövdesi sayısı: sistem doluysa `put_player` sessizce hiçbir şey yapmaz (hareket eden nesnelerle paylaşılan 256 yedek yuva).
- `RoomWorld` metotlarına (`state`, `place`, ...) verilen indeksler burada aralık denetiminden geçmez.
- `parse` içinde fazladan bilinmeyen JSON alanları yok sayılır; bilinmeyen şekil tipleri hatadır.
- Bir dosyanın limitleri oda açılırken yeniden denetlenir, çünkü `shared` ayrıştırır ve üretir. Bir limiti aşan saklı bir sürüm oda açmaz.
- Dosyadan veri alan yeni bir şekil tipi `Totals` içinde bir toplam ister, yoksa birçok gövde aynı veriyi sınırsız adlandırabilir.
- `keep_upload` içinde yükleme sırası önemlidir: önce yer ayırma ve çöp satırı, sonra depoya bakış ve `put_object`, sonra sürüm satırı ve çöp satırının kaldırılması. Bir çökmeyi güvenli yapan ve süpürmeyi yeniden gelen baytlardan uzak tutan budur.
- Kilitler: 20 dünya limitini ve sürüm numaralarını doğru tutmak için `create_world` ve `keep_upload` içinde oyun satırı `FOR UPDATE` kilidi tutulur.
- Migration'lar yalnızca eklemelidir (proje kuralı): `worlds`, `world_versions` tablolarını değiştirmek yeni bir migration demektir (migration'lar bu bölümde değildir).
- `write`, sunucu rotaları ya da başka herhangi bir sunucu kodu tarafından çağrılmaz; dosyaları dışa aktarıcılar yazar ve onu yalnızca `tests/fuzz/world_fuzz.cpp` çağırır.

## Nasıl değiştirilir

1. **Yeni bir şekil tipi ekleme** (örneğin bir koni): `worlds.hpp` içinde `ShapeType`'a ekleyin; gerekirse `Body`'ye alan ekleyin; `shape_type` ve `type_name` içine metni, `read_body` ve `body_json` içine (file.cpp) bir `case`, `convex_shape` içine (shapes.cpp) bir `case` ekleyin. Hareket edemiyorsa `read_object` içindeki reddedilenlere ekleyin. `kFormat`'ı yalnızca eski dosyalar yanlış okunacaksa artırın.
2. **Bir limiti değiştirme**: sabiti `worlds.hpp` içinde (paylaşılan limitler) ya da `file.cpp` / `routes.cpp` başında düzenleyin. `list_worlds` üç herkese açık limiti panele gönderir, bu yüzden panel kendiliğinden uyar.
3. **Yeni bir dünya rotası ekleme**: `routes.cpp` içinde isimsiz isim alanına bir `Response fn(const Request &)` yazın, sahip denetimleri için `panel_game` kullanın ve `add_routes` içine `RouteMode::Blocking` ile ekleyin.
4. **Luau ya da sync için yeni bir fizik sorgusu ekleme**: `room_world.hpp` içinde bildirin, `room_world.cpp` içinde (bellek ayırıyorsa en başta bir `Paying` ile) uygulayın ve `plugins/physics.cpp` ya da `rooms/sync.cpp` içinden çağırın.
5. **Yeni bir dışa aktarıcı engine ekleme**: adını `routes.cpp` içindeki `known_engine`'e ekleyin (ve panel/SDK tarafına, bu bölümün dışında).
