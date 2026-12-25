# backend-plugins — bölüm 2: fizik (Jolt 3D, Box2D 2D), fizik belleği, oda durumu (replica)

## Bu bölüm nedir

Önce sözcükler. **Ansekai** oyun backend'idir. **Plugin**, bir oyun geliştiricisinin yüklediği bir Luau betiğidir (Luau, Lua'nın küçük ve güvenli bir lehçesidir); sunucu bunu **machine** adı verilen bir sandbox içinde çalıştırır (bellek sınırı olan tek bir Luau VM). **Room (oda)**, oyuncuların katıldığı canlı bir maçtır; bir oda plugin'ini kendi machine'inde çalıştırır. **Node**, sunucu filosundaki tek bir sunucudur, **main** merkezi sunucudur. **Tsunagi** io_uring ağ motorudur, **Kura** nesne deposudur, **Kumi** görsel/Luau betiklemesidir; bunların hiçbirine burada dokunulmaz. Buradaki **world (dünya)**, bir fizik dünyasıdır (yerçekimi altında hareket eden cisimlerle dolu bir kutu). Bunu odanın `RoomWorld` yapısıyla ("sahne" dünyası, `ansekai/worlds/room_world.hpp`) karıştırmayın; o ayrı bir şeydir ve bu bölüm ona yalnızca çağrı yapar. **Sync (eşitleme)**, fizik eşitleme özelliğidir: bir odanın, istemcilerin hareket ettirdiği ve sunucunun denetlediği nesneleri. **Self packet** bu bölümde kullanılmaz.

Bu bölümde dört dosya vardır:

1. `physics.cpp`, 3D fizik motoru **Jolt**'u Luau'ya `ansekai.physics` olarak sunar. Odalar için iki küçük tablo da kurar: `ansekai.room.world` (odanın sahne dünyasına ışın ve şekil atışları, ayrıca eşitlenen nesneleri hareket ettirmek için tutamaçlar) ve `ansekai.room.sync` (eşitlenen nesnelerin nerede olduğunu okuma). Bir odanın dünyasıyla paylaştıkları `physics_step.hpp` (katmanlar) ve `step_time.hpp` (bir adımın süresi) içindedir.
2. `physics2d.cpp`, 2D motor **Box2D** için aynı işi `ansekai.physics2d` olarak yapar.
3. `physics_memory.cpp`, iki motorun ortak ayırıcısıdır (allocator). Motorların ayırdığı her blok, onu isteyen machine'in hesabına yazılır; böylece fizik, machine'in sınırı fark etmeden bellek yiyemez.
4. `replica.cpp` **oda durumudur (room state)**: odanın plugin'inin `ansekai.room.state.set(...)` ile yazdığı ve odadaki her oyuncunun küçük deltalar (yalnızca değişenler) olarak aldığı bir anahtar/değer haritası. İçinde `Replica` sınıfı (veri ve delta mantığı) ile Luau fonksiyonları bulunur.

Fizik tarafının herkese açık başlığı `include/ansekai/plugins/physics.hpp`, durum için `include/ansekai/plugins/replica.hpp` dosyasıdır. .cpp dosyaları bunları gerçekleştirdiği için ikisi de bu parçanın bir parçası olarak okunur.

## Baştan sona nasıl çalışır

Bir plugin'in gözünden fizik:

```
vm.cpp (building the machine)
  context.physics = new Host        (one Host per machine)
  Host.lua_memory / max_memory      -> point at the machine's counters
  physics::open(state, host)        -> ansekai.physics   (Jolt, 3D)
  physics::open_2d(state, host)     -> ansekai.physics2d (Box2D, 2D)
  (rooms only) physics::open_room_world / open_room_sync

Luau:  local w = ansekai.physics.world({maxBodies = 100})
         -> make_world: checks memory, checks world count, builds World
       w:addBox({size = vector.create(1,1,1), position = ...})
         -> add_box -> add_body: makes a body, returns a Body userdata
       w:step(1/60)   -> World::system.Update(...)
       body:position()
```

Motorlarda bellek ayırabilecek her fonksiyon, işe önce bir `Paying paying(host)` nesnesi oluşturarak başlar. `Paying`, thread-local bir işaretçiyi host'a ayarlar; `physics_memory.cpp` içindeki `allocate()` bu işaretçiyi okur, sahibi bloğun önündeki küçük bir başlığa (header) yazar ve blok boyutunu `host.bytes` değerine ekler. `release()` başlığı okur ve çıkarır. Böylece blok sonradan başka bir çağrıda ya da bir yıkıcıdan (destructor) serbest bırakılsa bile sayım doğru kalır. `vm.cpp`, machine sınırını denetlerken `host.bytes` değerini Luau'nun kendi belleğine ekler (ayırıcı geri çağrısı ve bellek raporu), fizik dosyalarındaki `check_room` ise ikisinin toplamı sınıra eşit ya da sınırın üstündeyse çağrıyı erkenden durdurur.

Oda durumu:

```
plugin: ansekai.room.state.set("score", {a = 1})
   -> state_set -> write_value (Luau value -> binary bytes) -> Replica::set
room tick (rooms.cpp):  replica.flush()            -> close the writes into change number N
per player seat:        replica.ack(viewer, acked) -> (unreliable players only)
                        replica.delta(viewer, time, binary) -> packet or "" (nothing new)
```

`flush`, değişiklik sayacını yalnızca bir şey yazılmışsa artırır. `delta`, oyuncunun `Viewer.base` değerini (elindeki değişiklik numarası) güncel numarayla karşılaştırır ve yalnızca daha yeni girdileri gönderir. Anahtarlar, ilk seferden sonra küçük sayılar olarak taşınır (binary mod). JSON istemciler, anahtar adlarını içeren bir `room.state` olayı alır.

## Dosyalar

### `include/ansekai/plugins/physics.hpp` — fizik kodunun herkese açık yüzü

Sınırları, `Host`'u, open fonksiyonlarını, ayırıcıyı ve `Paying`'i bildirir.

#### Sabitler `kMaxWorlds`, `kGameWorlds2D`, `kMaxBodies`, `kDefaultBodies`, `kMaxStepSeconds`, `kMaxCollisionSteps`
Aşağıdaki ayarlar tablosunda listelenen sınırlar. `physics.cpp` ve `physics2d.cpp` tarafından kullanılır.

#### `struct Host`
Bir machine'in fiziğe verdiği şey. Machine ile aynı süre yaşar. Alanlar: `lua_memory` ve `max_memory`, machine'in sayaçlarına işaret eden işaretçilerdir (`open`'dan önce `vm.cpp` ayarlar); `bytes`, bu machine için Jolt ve Box2D'nin tuttuğu bayt sayısının atomik sayacıdır (atomiktir, çünkü bir blok başka bir thread'de serbest bırakılabilir); `code_end` ve `run_end`, şu an çalışan kodun bitmesi gereken anlara işaret eder, `deadline()` ikisinden ilkini verir; `worlds`, machine'in kaç dünyası olduğunu gösterir (2D ve 3D birlikte); `game`, oyun kimliğidir ve oyun başına 2D dünyaları saymak için kullanılır. `vm.cpp` içinde oluşturulur (`std::make_unique<Host>`); `game`, bir machine yapılırken ya da çalıştırılırken `vm.cpp` içinde ayarlanır. `worlds/shapes.cpp` içindeki `worlds_host()`, sahne şekilleri için kendi statik Host'una sahiptir.

#### `start()`, `open()`, `open_room_world()`, `open_room_sync()`, `open_2d()`
Bildirimler; aşağıda tanımlarının altında açıklanır.

#### `allocate(size, alignment)` ve `release(block)`
Ortak ayırıcının bildirimleri.

#### `class Paying`
RAII koruyucusu: kurucu, bu thread için ödeyen host'u ayarlar, yıkıcı bir öncekini geri yükler. Kopyalanamaz.

### `include/ansekai/plugins/step_time.hpp` — bir adımın sonu

#### `class StepTime`
Bir adımın süresi, Jolt'un ve Box2D'nin dünyaları için. Bir adımın kendi sonu yoktur: tek bir yerdeki binlerce cismin hepsi birbirine değer. `start(end)` ne zaman bittiğini ayarlar. `ask()` her çift, Jolt'un her teması ve hızlı bir 2B cismin baktığı her şey için çağrılır, saate her 64. çağrıda bakar; `over()` sürenin bitip bitmediğini söyler.

### `include/ansekai/plugins/physics_step.hpp` — katmanlar ve bir adımın sonu

Kodun dünyalarının (`physics.cpp`) ve bir odanın dünyasının (`worlds/room_world.cpp`) Jolt'a birlikte verdiği şeyler.

#### `kStill`, `kMoving`, `kStillLayer`, `kMovingLayer` ve `class Layers`
İki nesne katmanı ve eşleşen broad-phase katmanları. Statik cisimler "still" (durağan), geri kalan her şey "moving" (hareketli) sayılır. `Layers`, Jolt'a hangisinin hangisine ait olduğunu söyler. `GetBroadPhaseLayerName` yalnızca Jolt profil makroları tanımlıysa vardır.

#### `class LayerVsBroadPhase`, `class LayerPairs`
Çarpışma kuralları: iki cisim, ikisi de durağan olmadıkça çarpışır; hiç hareket etmeyen şey kendisiyle çarpışmaz. Süre bittiğinde cevap her şey için hayırdır, böylece adım kısa süre sonra biter. Her dünyanın kendi ikisi ve kendi `StepTime`'ı vardır.

#### `class ContactTime` (ContactListener)
`OnContactValidate`, süre bitene kadar her teması kabul eder, sonra çiftin kalanını reddeder: bütün bir sahne tek bir cisimdir, iki cismin binlerce teması olabilir.

### `src/plugins/physics.cpp` — Luau için Jolt 3D fiziği ve oda world/sync tabloları

Dosya sabitlerle başlar, ardından yardımcıların ve Luau fonksiyonlarının bulunduğu anonim bir namespace gelir, en sonda herkese açık `open` fonksiyonları yer alır. Buradaki Luau fonksiyonları Luau C API'sini izler: bir `lua_State *` alırlar, argümanları yığından (stack) okurlar, sonuçları yığına iterler ve kaç sonuç ittiklerini döndürürler. `luaL_errorL` bir Luau hatası fırlatır (çağrıyı geri sarar; asla dönmez).

#### Sabitler `kWorldTag`, `kBodyTag`
41 ve 42 numaralı userdata etiketleri. Bir etiket, Luau'ya bir userdata değerinin hangi metatable'a (yöntem tablosuna) sahip olduğunu söyler. Başka etiketlerle çakışmamalıdır (2D, 43 ve 44'ü kullanır).

#### `kMaxSize`
10000 metre. Bunun ötesindeki her koordinat ya da boyut hata sayılıp reddedilir (NaN ve çok büyük değerlerin Jolt'u bozmasını engeller).

#### `kStepLength`
1/60 saniye. Bir adım, yaklaşık bu uzunlukta çarpışma adımlarına bölünür.

#### `kMaxContacts`
1024. Adım başına yalnızca bu kadar "yeni temas" çifti tutulur; fazlası sessizce atılır.

#### `kMinPairs`
64. Bir dünyanın çift tablosu boyutunun alt sınırı.

#### `kJoinedAtOnce`
96. Bir dünyanın ağacı, bu kadar cisim katıldıktan sonra yeniden kurulur (`Tree::joined`). Çok daha derin bir ağaçta yapılan arama yığınını bitirir ve cisimleri kaçırırdı.

#### `allocate_block(size)` / `reallocate_block(block, old_size, new_size)`
Jolt'a verilen adaptörler (`JPH::Allocate`, `JPH::Reallocate`). 16 baytlık hizalamayla `physics::allocate`/`release`'e yönlendirirler. `reallocate_block` yeni bir blok ayırır, `min(old, new)` bayt kopyalar, eskisini serbest bırakır; ayırma başarısız olursa null döndürür (bu durumda eski blok yine de serbest bırakılır; kod böyle yazılmıştır).



#### `class Contacts` (bir `ContactTime`)
Jolt, ilk kez temas eden çiftler için `OnContactAdded` çağırır. Liste `kMaxContacts` altında olduğu sürece iki cisim kimliğini `added` içine saklar. Kilit yoktur: adım tek bir thread'de çalışır (tek thread'li iş sistemi).

#### `struct World`
Bir fizik dünyası: `host`, bir malloc geçici ayırıcısı, tek thread'li bir iş sistemi, iki filtresiyle `StepTime`, `Contacts` dinleyicisi, `last_contacts` (son adımın ürettiği), `max_bodies` (kodun istediği), `Tree` ve `JPH::PhysicsSystem`. Sistem bilerek en son bildirilir: üyeler ters sırayla yıkılır, bu yüzden sistem, dinleyici hâlâ yaşarken ilk yıkılır. Yıkıcı `host->worlds--` yapar. Kopyalanamaz. `make_world` tarafından bir `shared_ptr` içinde oluşturulur.

#### `struct WorldHandle`, `struct BodyHandle`
Luau userdata'sının içinde saklanan veri. `WorldHandle`, bir `shared_ptr<World>` tutar. `BodyHandle`, bir `shared_ptr<World>` ile `JPH::BodyID` tutar. Dolayısıyla plugin dünya değişkenini bıraksa bile bir cisim dünyasını ayakta tutar.

#### `start_jolt()`
Süreç başına bir kez çalışır (`std::call_once`). Jolt'un ayırıcı fonksiyonlarını sayan sürümlerle değiştirir, `JPH::Factory::sInstance` oluşturur, `JPH::RegisterTypes()` çağırır. `open` ve `physics::start` tarafından çağrılır.

#### `host_of(state)`
Çalışmakta olan C fonksiyonunun 1 numaralı upvalue'sundan Host işaretçisini okur (upvalue, bir C closure oluşturulurken ona eklenen değerdir).

#### `check_room(state, host)`
Luau belleği artı fizik baytları machine sınırına eşit ya da üstündeyse "physics ran out of memory" hatasını fırlatır. Bir dünya, cisim ya da atış şekli yapan her şeyin başında çağrılır.

#### `finite(state, value, what)`
Bir sayının sonlu ve +-`kMaxSize` içinde olduğunu denetler; float döndürür, aksi halde `what` adını anan bir hata fırlatır.

#### `read_vector(state, index, what)`
Yığından 3D bir vektör okur. Bir Luau vektörünü ya da `x`,`y`,`z` alanlı veya 1..3 öğeli bir tabloyu kabul eder. Bilerek ham okuma (raw read) kullanır; böylece `__index` metatable'ı olan bir tablo, çağrının ortasında plugin kodu çalıştıramaz (az önce denetlenen cismi silebilirdi). İki biçimden de biri değilse ya da bir değer sonlu değilse hata verir.

#### `push_vector(state, vec)`
Bir `JPH::Vec3`'ten Luau vektörü iter.

#### `has_option(state, options, name)`
`{mass = 3}` gibi seçenek tabloları için. Argüman yoksa/nil ise false döndürür. Tablo değilse "options must be a table" hatası fırlatır. Aksi halde alanı iter ve true döndürür, **değeri yığında bırakarak**; çağıran onu çıkarmalıdır (pop). Alan nil ise pop eder ve false döndürür.

#### `vector_option`, `number_option`, `flag_option`
`has_option` üstüne sarmalayıcılar: bir vektör, `[low, high]` aralığına göre denetlenen bir sayı ya da bir boolean alırlar. Her biri ittiğini pop eder ve değer yoksa bir yedek değer döndürür. `number_option`, sayı olmayan, NaN ya da aralık dışı değerde hata verir.

#### `motion_option(state, options)`
`motion` alanını `"dynamic"` (varsayılan), `"static"` veya `"kinematic"` olarak okur ve Jolt hareket türünü döndürür; aksi halde hata fırlatır.

#### `world_at(state, index)`
Bir dünya userdata'sından `World&` döndürür ya da bir tür hatası ("world") fırlatır.

#### `body_at(state, index)`
`BodyHandle&` döndürür ya da bir tür hatası ("body") fırlatır.

#### `live_body(state, index)`
`body_at` gibidir, ayrıca cisim artık sisteme ekli değilse "this body was removed" hatasını verir.

#### `push_body(state, world, id)`
Cisim metatable'ıyla bir cisim userdata'sı oluşturur (`BodyHandle`'ın placement-new ile kurulması).

#### `shared_world(state, index)`
`world_at` gibidir ama `shared_ptr` döndürür (böylece bir fonksiyon çalışırken dünyayı ayakta tutabilir; örneğin dünyayı tutan cisimleri iterken).

#### `make_world(state)` (Lua: `ansekai.physics.world(options)`)
Bir dünya oluşturur. Adımlar: `Paying`; `check_room`; `host.worlds >= kMaxWorlds` ise reddet; `maxBodies` (1 ile `kMaxBodies` arası, varsayılan `kDefaultBodies`) ve `gravity` (varsayılan 0,-9.81,0) oku; `World`'ü yap, `host.worlds++`; `system.Init(Tree::room_for(bodies), 0, pairs, pairs, ...)` (burada pairs = max(2*bodies, `kMinPairs`)); yerçekimini ve temas dinleyicisini ayarla; bir `WorldHandle` it. 1 değer döndürür. Örnek: `local w = ansekai.physics.world({maxBodies = 200, gravity = vector.create(0,-20,0)})`.

#### `add_body(state, shape_settings)`
`addBox/addSphere/addCapsule` için ortak kısım. 2. argümandan okur: `motion`, `position`, `rotation` (radyan cinsinden Euler açıları), `friction` (0 ile 10, varsayılan 0.2), `restitution` (zıplama, 0 ile 1), `sensor` (sensör teması bildirir ama itmez), `velocity`, `mass` (0.001 ile 1e6; verildiğinde Jolt eylemsizliği ondan hesaplar). Şekli oluşturur (Jolt yapamazsa hata), cismi oluşturur ve ekler. Statik cisimler etkinleştirilmez. Dünya zaten `max_bodies` cisim tutuyorsa "this world is full, ask for more with maxBodies" hatasını fırlatır. `Tree`'ye bir cismin katıldığını söyler. Cismi iter. `Paying` ve `check_room` içerir.
Uç durum: `mass` varsa kod, `number_option` onu yeniden okumadan önce `has_option`'ın yığında bıraktığı değeri pop eder.

#### `size_of(state, value, what)`
`0.001 < value <= kMaxSize` olduğunu denetler ve float döndürür. Boyutlar, yarıçap ve yükseklik için kullanılır.

#### `add_box`, `add_sphere`, `add_capsule` (Lua: `world:addBox/addSphere/addCapsule(options)`)
2. argümanın bir tablo olmasını şart koşarlar. Kutu: `size` vektörü (varsayılan 1,1,1), yarı genişliklere çevrilir; yuvarlatılmış kenar yarıçapı, en küçük yarı genişliğin yarısıyla sınırlanır. Küre: `radius` (varsayılan 0.5). Kapsül: `radius` (0.5) ve `height` (1); burada `height` düz kısmın tamamıdır, Jolt yarısını ister, bu yüzden 2'ye bölünür. Hepsi `add_body` çağırır.

#### `step_world(state)` (Lua: `world:step(seconds)`)
Simülasyonu çalıştırır. Saniye sonlu değilse ya da sıfırın üstünde değilse hata verir. Saniye `kMaxStepSeconds` (0.25) ile sınırlanır, çarpışma adımları = ceil(seconds / 1/60), 1..`kMaxCollisionSteps` aralığına kıstırılır. `contacts.added` temizlenir, `StepTime` kodun kalan süresiyle (`Host::deadline`) başlatılır, `system.Update` çağrılır, ardından yeni temaslar `last_contacts`'a taşınır. Dünya durumunu değiştirir. Örnek: `w:step(1/60)`.

#### `cast_ray(state)` (Lua: `world:raycast(from, to)`)
`from`'dan `to`'ya bir ışın atar. Hiçbir şeye çarpmazsa nil, aksi halde `{body, point, normal, fraction}` tablosu döndürür. Normal, bir cisim okuma kilidinden gelir; kilit başarısız olursa sıfır kalır. Not: `Paying` içerir (oluşturduğu cisim userdata'sı Lua belleğidir, Paying yalnızca güvenlik içindir).

#### `read_cast_shape(state, options)`
`{shape = "box"|"sphere"|"capsule", ...}` alanını bir `worlds::CastShape`'e okur (`room_world.hpp` içindeki düz bir struct). Kutu `size` kullanır; küre `radius` kullanır; kapsül `radius` ve `height` kullanır (`half_height` olarak saklanır). `shape` ham okunur. Başka her tür için hata verir.

#### `cast_shape_of(state, options)`
`read_cast_shape` çağırır ve gerçek Jolt şeklini kurar. Jolt başarısız olursa "the shape can't be made" hatasını verir.

#### `room_world_of(state)`
Oda tabloları için: 1 numaralı upvalue bir `RoomLink*`'tir; ondan `RoomWorld`'ünü ister; null ise "the room has no world" hatasını verir.

#### `array_of(vec)`, `vec_of(array)`
`JPH::Vec3` ile `std::array<float,3>` arasında dönüşüm yapar.

#### `push_world_hit(state, hit)`
Çarpma yoksa nil, aksi halde `{point, normal, fraction, depth}` tablosu iter.

#### `room_world_raycast(state)` (Lua: `ansekai.room.world:raycast(from, to)`)
`RoomWorld`'den bir ışın çarpması ister. `:` çağrısı, argümanların 2. indeksten başladığı anlamına gelir.

#### `room_world_cast(state)` (Lua: `ansekai.room.world:castShape(shape, from, to)`)
Şekil tablosunu ve isteğe bağlı `rotation` alanını okur, dönüşü bir kuaterniyon dizisi olarak `RoomWorld::cast`'e verir.

#### `room_object_index(state)`
Nesne indeksini 2 numaralı upvalue'dan okur.

#### `turn_of(angles)` / `angles_of(rotation)`
Euler açılarını (x, y, z etrafında radyan) kuaterniyon dizisine ve geri çevirir.

#### `room_object_position`, `room_object_rotation`, `room_object_velocity`
Nesnenin güncel durumunu `RoomWorld::state(index)` üzerinden bir vektör olarak döndürürler.

#### `room_world_taken(state)`
Plugin bir nesneyi hareket ettirmeden önce oda bağlantısında `room_object_reclaim(index)` çağırır: nesneyi tutan (kontrol eden) bir oyuncu önce bırakır. "Kod, hareketlerine üstün gelir." Oda dünyasını döndürür.

#### `room_object_set_position`, `room_object_set_rotation`, `room_object_set_velocity`, `room_object_add_impulse`
`room_world_taken` kullanır, sonra dünyada `place`, `set_velocity` veya `add_impulse` çağırır. 0 değer döndürürler.

#### `room_object_move_to(state)` (Lua: `obj:moveTo(position, seconds, rotation?)`)
Yalnızca kinematik nesneler için (aksi halde hata anahtarı anar). Saniye 0..3600 olmalıdır. `RoomWorld::move_to` çağırır. Not: `room_world_taken` çağırmaz, yani tutan oyuncudan geri almaz (belirsiz: bunun kasıtlı olup olmadığı).

#### `room_object_key`, `room_object_owner`
`key`, nesnenin anahtar metnini döndürür. `owner`, nesneyi tutan oyuncu kimliğini (`room_object_holder`) döndürür ya da sunucu onu hareket ettirirken nil döndürür.

#### `room_world_object(state)` (Lua: `ansekai.room.world:object(key)`)
Bir nesneyi anahtarıyla bulur (`RoomWorld::find`). Yoksa nil döndürür. Aksi halde 10 yöntemli (`kMethods`: position, rotation, velocity, setPosition, setRotation, setVelocity, addImpulse, moveTo, key, owner) yeni, salt okunur bir tablo kurar. Her biri iki upvalue'lu bir C closure'dır: oda bağlantısı ve nesne indeksi. Her çağrıda yeni bir tablo yapılır; sık çağırıyorsanız önbelleğe alın.

#### `cast_shape(state)` (Lua: `world:castShape(shape, from, to)`)
Bir şekli Jolt dünyasında hareket ettirir ve ilk çarpmayı `{body, point, normal, fraction, depth}` olarak ya da nil olarak döndürür. `CollideWithBackFaces` ve `mReturnDeepestPoint` kullanır; böylece bir şeyin içinde başlayan şekil fraction 0 ve bir derinlik bildirir. Normal, nüfuz ekseninin tersidir (eksen çok küçükse sıfır). Derinlik 0 ya da daha büyük olacak şekilde kıstırılır. `Paying` ve `check_room` geçerlidir.

#### `list_contacts(state)` (Lua: `world:contacts()`)
Son adımda ilk kez temas eden çiftler için `{a = body, b = body}` listesi döndürür. Her biri için cisim userdata'sı oluşturur (en fazla 1024 tane).

#### `find_body(state)` (Lua: `world:body(id)`)
Bir cismi `body:id()` numarasıyla bulur. 0..4294967295 dışındaki bir sayı (NaN dahil) ya da sistemde olmayan bir cisim nil döndürür.

#### `count_bodies(state)` (Lua: `world:bodyCount()`)
Sistemdeki cisim sayısı.

#### `body_id`, `body_valid`
`id`, Jolt'un indeks-ve-sıra numarasını bir Lua sayısı olarak döndürür. `valid`, cismin hâlâ ekli olup olmadığını söyler.

#### `body_position`, `body_rotation`, `body_velocity`, `body_spin`, `body_active`
`live_body` üzerinden salt okunur getter'lar. Dönüş Euler açılarıdır. `active` = uyumuyor.

#### `body_set_position`, `body_set_rotation`, `body_set_velocity`, `body_set_spin`, `body_add_force`, `body_add_impulse`
`live_body` ve `read_vector` üzerinden setter'lar. Konum ve dönüş cismi uyandırır.

#### `body_move_to(state)` (Lua: `body:moveTo(position, seconds)`)
Yalnızca kinematik cisimler. Saniye 1/240 ile 3600 arasında olmalıdır (çok küçük bir süre sonsuz hız verirdi). `MoveKinematic` kullanır; cisim bir sonraki adımda oraya varır ve yoldaki şeyi iter. Mevcut dönüşü korur.

#### `body_remove(state)`
Cisim hâlâ ekliyse kaldırır ve yok eder; değilse bir şey yapmaz. `body_at` kullanır (`live_body` değil), dolayısıyla iki kez kaldırmak sorun değildir.

#### `body_equal`, `body_text`
`__eq` (aynı dünya ve kimlik) ve `__tostring` (`"body <number>"`).

#### `make_type(state, tag, name, methods)`
Kilitli bir metatable kurar: `__index` yöntemlerin salt okunur tablosudur, `__type` addır, `__metatable` "locked"tır (böylece plugin onu okuyamaz ya da değiştiremez), cisimler için ayrıca `__eq` ve `__tostring` vardır. `lua_setuserdatametatable` ile kaydedilir.

#### `physics::open(state, host)`
`start_jolt` çağırır, iki etiket için userdata yıkıcılarını ayarlar (böylece Luau bir tutamacı topladığında ya da kapandığında `shared_ptr`'ler serbest kalır), "World" ve "Body" türlerini yapar ve upvalue'su host olan tek bir fonksiyonlu (`world`) salt okunur bir tablo iter. `vm.cpp` bunu `ansekai.physics` olarak saklar.

#### `sync_room_of`, `vector_of(json)`
Sync tablosu için yardımcılar: 1 numaralı upvalue'dan oda bağlantısı; üç sayılık bir JSON dizisinden Vec3.

#### `push_synced(state, object)`
Eşitlenen bir nesnenin JSON'unu Luau tablosuna çevirir: `id`, `owner` (yalnızca boş değilse), `prefab`, `key` (yalnızca varsa), `position`, `rotation` (açılar), `velocity`. Nesnede beklenen alanlar yoksa bir JSON hatası fırlatır (belirsiz: nesneyi oda sağlıyor, dolayısıyla olmaması gerekir).

#### `room_sync_objects(state)` (Lua: `ansekai.room.sync.objects(owner?)`)
`RoomLink::room_synced(owner)` çağırır ve tablolardan oluşan bir liste döndürür. Burada `:` yoktur: ilk argüman isteğe bağlı sahip kimliğidir.

#### `room_sync_position(state)` (Lua: `ansekai.room.sync.position(playerId)`)
O oyuncunun eşitlenen ilk nesnesinin konumu, ya da nil.

#### `physics::open_room_sync(state, room)`
`objects` ve `position` içeren tabloyu salt okunur olarak iter.

#### `physics::start()`
`start_jolt`'un herkese açık sarmalayıcısı. `worlds/shapes.cpp` ve `worlds/room_world.cpp` tarafından çağrılır; böylece sahne şekilleri ve oda dünyası plugin olmadan kurulabilir. Bu iki dosya ayrıca kendi Host'larıyla `Paying` kullanır (`shapes.cpp` içinde `worlds_host()`, `room_world.cpp` içinde `state_->host`); dolayısıyla onların belleği de sayılır.

#### `physics::open_room_world(state, room)`
`raycast`, `castShape`, `object` içeren tabloyu salt okunur olarak iter. Oda machine'leri için `vm.cpp` tarafından çağrılır.

### `src/plugins/physics2d.cpp` — Luau için Box2D 2D fiziği

3D dosyayla aynı yapıdadır, bu yüzden yalnızca farklar açıklanır. Vektörler 2D'dir (`z` okunurken atılır ve 0 olarak itilir). Dönüş, radyan cinsinden tek bir açıdır.

#### Sabitler
`kWorldTag` 43, `kBodyTag` 44, `kMaxSize` 10000, `kSubSteps` 4 (Box2D alt adımları), `kMaxContacts` 1024, `kMinPairs` 64, `kWallsOfBody` 8, `kPairBytes` 1200, `kSensorOverlaps` 65536 (sensör örtüşmeleri çift sınırının dışındadır, bu yüzden sensörler, sensör sayısı çarpı cisim sayısı bunun altında kalacak şekilde sınırlanır), `kMinSensors` 4, `kPi`.

#### `worlds_mutex`, `worlds_of_game`
Box2D tüm dünyalarını süreç genelinde tek bir dizide tutar, bu yüzden birini oluşturmak ve yok etmek yarışmamalıdır (mutex). `worlds_of_game`, oyun kimliği başına 2D dünyaları sayar; böylece tek bir oyun tüm yuvaları alamaz (sınır `kGameWorlds2D`, 256; Box2D'nin tüm oyunlar için 4096'sı vardır).

#### `struct World`
Alanlar: host, game, Box2D `b2WorldId`, `bodies`, `max_bodies`, `max_pairs` (2x cisim, en az 64), `sensors`, `max_sensors` (`kSensorOverlaps / limit`, en az 4), `pairs_left`, `last_contacts`. Yıkıcı mutex'i kilitler, Box2D dünyasını yok eder, oyunun sayısını azaltır (0 olunca siler), ardından `host->worlds--` yapar.

#### `struct WorldHandle`, `struct BodyHandle`
Userdata içerikleri; cisim bir `shared_ptr<World>` ve bir `b2BodyId` tutar.

#### `allocate_block(size, alignment)` ve `start_box2d()`
Sayan ayırıcıya adaptör ve bir kez yapılan `b2SetAllocator` çağrısı.

#### `allow_pair(shapeA, shapeB, context)`
Box2D özel filtre geri çağrısı. Box2D, kutuları örtüşen her iki şekil için bir temas oluşturur; tek bir noktadaki binlerce cisim, tek adımda milyonlarca temas yaratırdı. Bu fonksiyon her adımda yalnızca `pairs_left` kadar yeni çifte izin verir; diğerleri bazı çiftler ayrılana kadar reddedilir (Jolt aynısını çift sınırı üzerinden yapar). Fiziğin hareket ettirmediği bir şeyle, bir duvarla ya da platformla olan çiftler, dünyanın alabileceği her cisim için `kWallsOfBody` kadar fazladan yer alır: diğerlerini bitiren bir yığın yine zemininde durur ve duvarda duran bir mermi orada kalır. Makinenin kalan belleğine sığmayacak hiçbir çift oluşturulmaz (`room_left`, çift başına `kPairBytes`). Box2D onu ikinci bir yolla, bir cismin yakınındakilere bakmadan önce de çağırır (`cmake/box2d-pairs.cmake`), şekiller olmadan ya da duvar ve platform ararken yalnızca ilk şekille: o türün çiftleri bitince arama orada biter ve bu sorunun kendisi bir çift almaz. Bir üçüncü yol da yalnızca ikinci şekilledir (`cmake/box2d-hits.cmake`): uzağa giden bir cisim neye çarptığına bakmaya devam edebilir mi. Bu da çift almaz. Adımın süresi (`StepTime`) dolunca üçüne de hayır der.

#### `moved_by_physics(shape)`
Bu şeklin cismi dynamic mi. Static ve kinematic olanlar `allow_pair`'ın duvarları ve platformlarıdır.

#### `host_of`, `check_room`, `finite`, `read_vector`, `push_vector`, `has_option`, `vector_option`, `number_option`, `flag_option`, `motion_option`, `size_of`
3D'dekilerle aynıdır, 2D türleriyle. `motion_option`, `b2_dynamicBody`, `b2_staticBody`, `b2_kinematicBody` döndürür.

#### `shared_world`, `body_at`
Tür hataları `world2d` ve `body2d` adlarını anar.

#### `live_body(state, index)`
`b2Body_IsValid` denetler; Box2D eski bir kimlikte sunucuyu durdururdu, bu yüzden her çağrı önce denetler. "this body was removed" hatasını verir.

#### `push_body`, `number_of(id)`
`number_of`, cisim kimliğinden `index1 * 65536 + generation` biçiminde bir Lua sayısı üretir.

#### `make_world(state)` (Lua: `ansekai.physics2d.world(options)`)
3D ile aynı denetimler (bellek, `kMaxWorlds`), `maxBodies`, `gravity`. Userdata önce oluşturulur: Box2D bir yuva verdikten sonra Luau belleği biterse yuva sızardı. Mutex altında oyunun payını (`kGameWorlds2D`) denetler ve `b2CreateWorld` çağırır. Hatalar: oyun payı dolu ya da süreçte boş yuva yok. Sonra `host.worlds++`, `World` kurulur, `allow_pair` özel filtre olarak yüklenir.

#### `add_body(state, area, make_shape)` (şablon)
Şekiller için ortak kod. Dünyada `max_bodies` kadar cisim varsa hata verir. Seçenekler: `motion`, `position`, `angle` (+-1000 pi), `velocity`, `fixedRotation`, `bullet` (hızlı cisimler için sürekli çarpışma), `friction` (varsayılan 0.6), `restitution`, `sensor`, `mass`. Sensörler `max_sensors` ile sınırlıdır. Temas olayları açılır (Box2D'de varsayılan olarak kapalıdır), sensör olayları da. Yoğunluk = mass / area; böylece cisim istenen kütleye sahip olur (varsayılan kütle alana eşittir, yoğunluk 1). `bodies` ve `sensors` artırılır.

#### `add_box`, `add_circle`, `add_capsule`
Kutu: 2D vektör olarak `size` (varsayılan 1,1). Daire: `radius` (0.5). Kapsül: `radius` ve `length` (düz kısım, dik duran).

#### `step_world(state)`
`pairs_left = max_pairs - current contact count` yapar ve kodun süresiyle (`Host::deadline`) biten adım süresini başlatır, `min(seconds, kMaxStepSeconds)` ve `kSubSteps` ile adım atar, ardından begin olaylarını hemen okur (yalnızca bir sonraki adıma kadar yaşarlar ve kaldırılan bir cisim şekillerini de beraberinde götürürdü). Temas begin olayları ve sensör begin olayları birlikte `last_contacts`'a gider (en fazla 1024).

#### `cast_ray`
`b2World_CastRayClosest`; nil ya da `{body, point, normal, fraction}` döndürür. 2D'de `castShape` yoktur.

#### `list_contacts`, `find_body`, `count_bodies`
`find_body`, numaradan bir `b2BodyId` yeniden kurar ve geçerli olduğunu, bu dünyaya ait olduğunu denetler (kimliğin dünya kısmı eşleşmelidir). `count_bodies`, bu kodun tuttuğu sayacı döndürür.

#### Cisim fonksiyonları
`body_id`, `body_valid`, `body_position`, `body_angle`, `body_velocity`, `body_spin` (burada bir sayı), `body_active`, `body_set_position`, `body_set_angle`, `body_set_velocity`, `body_set_spin`, `body_add_force`, `body_add_impulse`, `body_move_to` (yalnızca kinematik, 1/240 ile 3600 saniye, `b2Body_SetTargetTransform`), `body_remove` (sensör yuvasını geri verir, yok eder, `bodies` azaltır), `body_equal`, `body_text` (`"body2d <n>"`). 3D olanlarla aynı kurallar.

#### `make_type`, `physics::open_2d(state, host)`
3D ile aynı. `open_2d`, `start_box2d` çağırır, yıkıcıları ayarlar, "World2D" ve "Body2D" türlerini yapar, `{world = ...}` iter. `vm.cpp` bunu `ansekai.physics2d` olarak saklar.

### `src/plugins/physics_memory.cpp` — sayan ayırıcı

İki motor da her blok için bu fonksiyonları çağırır. Her bloğun bir başlığı vardır; böylece `release` kimin ödediğini bilir.

#### `struct Header`
16 bayt hizalı: `base` (malloc'tan gelen işaretçi), `owner` (bir host'un `bytes` alanına işaretçi ya da null), `size` (sayım için kullanılan toplam bayt).

#### `thread_local Host *current`
Çağrısı bu thread'de çalışan host. Herhangi bir çağrının dışında yapılan bloklar (örneğin motor kurulurken) kimseye ait değildir (owner null).

#### `Paying::Paying(host)` / `Paying::~Paying()`
Kurucu eski işaretçiyi `std::exchange` ile hatırlar ve yenisini ayarlar; yıkıcı geri yükler. İç içe kullanım çalışır.

#### `physics::allocate(size, alignment)`
malloc ile `size + alignment + sizeof(Header)` ayırır, kullanıcı işaretçisini hizalar, başlığı hemen öncesine yazar, toplamı sahibin `bytes` alanına ekler. malloc başarısız olursa null döndürür. Hizalama en az başlığınki kadardır.

#### `physics::release(block)`
Null sorun değildir. Başlığı okur, boyutu sahibinden çıkarır, `free(base)` yapar. `allocate`'ten gelmeyen bir işaretçi vermek tanımsız davranıştır.

### `include/ansekai/plugins/replica.hpp` — oda durumunun herkese açık yüzü

Sınırları, paket tipi baytlarını, `Viewer` ve `Replica`'yı tanımlar.

#### Sabitler `kMaxKeySize` (200), `kMaxValueSize` (16 KB), `kMaxKeys` (10000), `kMaxBytes` (2 MB), `kKeptRemovals` (512), `kMaxRemovals` (10000), `kMaxRemovedBytes` (1 MB)
Ayarlar tablosuna bakın.

#### Paket baytları `kCall` 0x81, `kInput` 0x82, `kAck` 0x83, `kPong` 0x84, `kMove` 0x85 (istemciden sunucuya); `kReply` 0x91, `kEvent` 0x92, `kState` 0x93, `kPing` 0x94, `kSync` 0x95 (sunucudan istemciye)
Binary bir oda paketinin ilk baytı. JSON paketler `{` ile başlar, bu yüzden iki biçim birbirine karıştırılamaz. `rooms.cpp`, `rooms/sync.cpp` ve `webtransport/server.cpp` tarafından kullanılır.

#### `struct Viewer`
Bir oyuncunun elinde olanlar: `base` (elindeki değişiklik numarası, 0 = hiçbir şey) ve `reliable` (her paket ulaşıyorsa true; gönderilen, elde sayılır). Bir değişikliğe sahip olan oyuncu, o anda var olan her anahtarın numarasını bilir; bu yüzden onun için başka bir şey tutmak gerekmez.

#### `class Replica`
Veri: `entries_` (anahtardan `Entry{id, born, seq, value}`'ya, `born` anahtarı yapan değişikliktir), `removed_` (`Removal{seq, id, born, key}` deque'si), `removed_bytes_`, `forgotten_` (artık listede olmayan bir kaldırmanın bulunduğu en yeni değişiklik), `bytes_`, `seq_` (güncel değişiklik numarası), `next_id_` (sonraki anahtar numarası, 1'den başlar), `dirty_`. Herkese açık satır içi (inline) fonksiyonlar: `current()` `seq_` döndürür; `memory()` anahtarların, değerlerinin ve hatırlanan kaldırmaların tuttuğunu döndürür (oda onu `rooms.cpp` içindeki bellek raporuna ekler). `kNode` = 96, bir anahtarın metni ve değeri dışında tuttuğudur. Ona yalnızca odayı meşgul tutan iş dokunur (`rooms.cpp` içindeki yorum), bu yüzden kilit yoktur.

### `src/plugins/replica.cpp` — oda durumu ve Luau fonksiyonları

#### `Replica::set(key, value)`
`value` zaten binary biçimdedir. Yeni anahtar: `kMaxKeys` anahtar varsa ya da toplam bayt `kMaxBytes`'ı geçecekse reddedilir (false); aksi halde yeni bir kimlik ve `seq = seq_ + 1` (bir sonraki değişiklik) ile saklanır, `dirty_ = true`. Var olan anahtar: değer aynıysa true döndürür ve hiçbir şeyi değiştirmez (oyuncular onu yeniden almaz). Yeni toplam `kMaxBytes`'ı geçecekse false. Aksi halde değer ve seq değiştirilir. `seq_ + 1`'e dikkat: yazmalar, `flush`'ın kapatacağı değişikliğe aittir.

#### `Replica::get(key)`
Saklanan değer baytlarına işaretçi ya da null.

#### `Replica::remove(key)`
Yoksa false döndürür. Aksi halde baytları düşer, anahtarın kimliği ve bir sonraki seq ile bir `Removal` hatırlar, girdiyi siler, dirty ayarlar. Tek bir değişiklik içinde gelip giden bir anahtar kimseye gönderilmemiştir, ondan hiçbir şey hatırlanmaz. `kMaxRemovals` ya da `kMaxRemovedBytes` aşılınca en eski kaldırmalar gider. Kimlik asla yeniden kullanılmaz (`next_id_` yalnızca büyür).

#### `Replica::forget_removal()` (özel)
En eski kaldırmayı listeden çıkarır ve değişikliğini `forgotten_` içine yazar: elinde daha eskisi olan bir oyuncu durumun tamamını alır.

#### `Replica::keys(prefix)`
Önekle başlayan tüm anahtarlar, sıralı. Boş önek hepsini döndürür. Maliyet anahtar sayısıyla doğrusaldır.

#### `Replica::flush()`
Dirty ise: bayrağı temizler, `seq_++` yapar ve `kKeptRemovals` değişiklikten eski kaldırmaları unutur. `seq_` döndürür. `rooms.cpp` tarafından her oda tick'inde göndermeden önce bir kez çağrılır.

#### `Replica::delta(viewer, time, binary)`
Oyuncunun eksik olanını kurar; `viewer.base == seq_` ise "" döndürür. Bir oyuncu, `base == 0` ya da `base < forgotten_` ise "full"dür (kimsenin hatırlamadığı bir kaldırmayı kaçırmıştır, bu yüzden her şeyi alır). Değişiklikler `seq > base` olan girdilerdir (full ise hepsi). Kaldırmalar, `base` ile `seq_` arasındakilerdir. Güvenilir bir oyuncu yalnızca elindeki anahtarları duyar (`born <= base`); güvenilmez olan hepsini duyar, anahtarın olduğu ama henüz onaylamadığı bir paketi görmüş olabilir. İki çıktı biçimi:
- JSON: `{"event":"room.state","seq","full","time","set":{key: value-as-json},"removed":[keys]}`. `viewer.base = seq_` hemen yapılır.
- Binary: `kState`, varint seq, bayt full, f64 time, ardından şimdi tanımlanan anahtarların listesi (kimlik + metin), sonra tüm değişiklikler (kimlik + ham değer), sonra kaldırılan kimlikler. Bir anahtarın adı, oyuncu onun bulunduğu bir değişikliğe sahip olana kadar gönderilir (`born > base` ya da full), sonra yalnızca numarası.
Binary paketten sonra güvenilir oyuncu ona sahiptir: `base = seq_`. Güvenilmez oyuncu için hiçbir şey varsayılmaz, `base` bir ack geldiğinde ilerler.

#### `Replica::ack(viewer, seq)`
Yalnızca güvenilmez oyuncular için ve yalnızca `viewer.base < seq <= seq_` iken. `base = seq` yapar. `rooms.cpp` tarafından her `delta`'dan önce `seat.acked` ile çağrılır.

#### `replica_of(state)`
Odanın `Replica`'sını 1 numaralı upvalue'dan (bir `RoomLink`) `room_state()` üzerinden alır.

#### `read_key(state, index)`
Anahtar 1 ile 200 bayt arası UTF-8 bir metin olmalıdır, istemciler anahtarları metin olarak okur; değilse hata.

#### `is_list(state, index, length)`
Tablonun ham uzunluğu girdi sayısına eşitse true (yani anahtarlar 1..n). Tabloyu `lua_next` ile gezer.

#### `write_value(state, index, writer, depth)`
Bir Luau değerini binary tel biçimine (wire format) çevirir. Türler: nil, boolean, number, string, vector, table. Hatalar: derinlik `wire::kMaxDepth`'i aşarsa; çıktı zaten `kMaxValueSize`'dan büyükse (`check_size`; bir tablo aynı tabloyu birçok kez içerebileceği için yazarken, ve bir metin ya da bir tablonun adları kopyalanmadan önce sorulur); makinenin interrupt'ıyla her tabloda sorulan kodun süresi; Luau yığını için çok derinse; bir fonksiyon, userdata vb. varsa. Boş olmayan bir liste olan tablo liste olur; diğer her tablonun yalnızca metin anahtarları olmalıdır ve **sıralı** anahtarlarla bir harita olur; böylece aynı tablo her zaman aynı baytları verir ve yeniden yazmak hiçbir şeyi değiştirmez. Boş tablo boş harita olur.

#### `push_value(state, reader, depth)`
Tersi: baytlardan bir değer okur ve iter. Bozuk veri, aşırı derinlik ya da yığın alanı yoksa false döndürür. Nil, False, True, Int (zig-zag varint, sonra double'a), Float, Text, Vector, List, Map türlerini işler. Tablolar, en çok 1024 ile sınırlı bir boyut ipucuyla oluşturulur. Int ve Float'ın ikisinin de Luau sayısı olarak geri geldiğine dikkat.

#### `state_set(state)` (Lua: `ansekai.room.state.set(key, value)`)
Nil değer anahtarı kaldırır. Aksi halde baytlara yazar, boyutu denetler, `Replica::set` çağırır; reddedilirse anahtar/MB sınırlarını anan hata verir. 0 döndürür.

#### `state_get(state)` (Lua: `.get(key)`)
Değeri ya da nil döndürür; çözme başarısız olursa "a value of the state is broken" hatasını verir.

#### `state_delete(state)` (Lua: `.delete(key)`)
Anahtar varsa true döndürür.

#### `state_keys(state)` (Lua: `.keys(prefix?)`)
Anahtar adlarının sıralı bir listesini döndürür.

#### `replica::open(state, room)`
`set`, `get`, `delete`, `keys` içeren salt okunur bir tablo iter; her biri oda bağlantısını tutan bir closure'dır. `vm.cpp` bunu `ansekai.room.state` olarak yerleştirir (yalnızca oda machine'leri).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxWorlds` | 4 | Machine başına dünya, 2D ve 3D birlikte |
| `kGameWorlds2D` | 256 | Bir oyunun süreçte tutabileceği 2D dünya (Box2D'de toplam 4096 var) |
| `kMaxBodies` | 4096 | Dünya başına cisim (`maxBodies` seçeneği) |
| `kDefaultBodies` | 1024 | Varsayılan `maxBodies` |
| `kMaxStepSeconds` | 0.25 | En uzun adım; daha uzunu kesilir |
| `kMaxCollisionSteps` | 4 | Tek bir `step` içinde en çok Jolt çarpışma adımı |
| `kStepLength` (3D) | 1/60 | Bir çarpışma adımının hedef uzunluğu |
| `kSubSteps` (2D) | 4 | Box2D alt adımları |
| `kMaxSize` | 10000 | Metre cinsinden en büyük koordinat ya da boyut |
| `kMaxContacts` | 1024 | Adım başına tutulan temas çifti |
| `kMinPairs` | 64 | En küçük çift tablosu boyutu |
| `kSensorOverlaps` | 65536 | 2D: sensör sayısı çarpı cisim sayısı bunun altında kalmalı |
| `kMinSensors` | 4 | 2D: bir dünyanın sahip olabileceği en az sensör |
| `kWorldTag`/`kBodyTag` | 41/42 (3D), 43/44 (2D) | Luau userdata etiketleri |
| `kMaxKeySize` | 200 | En uzun durum anahtarı |
| `kMaxValueSize` | 16 KB | Kodlanmış en büyük durum değeri |
| `kMaxKeys` | 10000 | Oda başına en çok durum anahtarı |
| `kMaxBytes` | 2 MB | En çok durum baytı (anahtarlar artı değerler) |
| `kKeptRemovals` | 512 | Bir kaldırmanın hatırlandığı değişiklik sayısı; unutulan birini kaçıran tam durum alır |
| `kMaxRemovals` / `kMaxRemovedBytes` | 10000 / 1 MB | Aynı anda hatırlanan kaldırmalar |
| `kJoinedAtOnce` | 96 | Bir dünyanın ağacı yeniden kurulmadan önce katılan cisim |
| `moveTo` seconds | 1/240 ile 3600 (cisim), 0 ile 3600 (oda nesnesi) | İzin verilen süreler |
| seçenek aralıkları | friction 0 ile 10, restitution 0 ile 1, mass 0.001 ile 1e6 | Cisim seçenekleri |

## Dikkat edilecek noktalar

- `Paying`, ayırma yapabilecek her motor çağrısından önce yaşıyor olmalıdır. Olmazsa bloklar kimseye ait olmaz ve bellek sınırından kaçar. `body_set_velocity` gibi setter'lar ayırma yapmadıkları için onu atlar (belirsiz: Jolt'un orada ayırma yapıp yapamayacağı).
- Serbest bırakılan bloklar `physics::release` üzerinden geri dönmelidir, asla `free` ile değil. Motorlara yalnızca sayan fonksiyonlar verilir.
- `has_option` değeri yığında bırakır. Her okuyucu onu pop etmelidir. `mass` seçeneği bu yüzden iki kez okur.
- Seçenekler ve vektörler için ham okumalar (`lua_rawgetfield`) şarttır: bir plugin metatable'ı çağrı ortasında kod çalıştırıp az önce denetlenen cismi ya da dünyayı kaldırabilir.
- Bir `PhysicsSystem` yapan onu `Tree::room_for` ile yapar, cisim sayısını istenenin altında tutar ve her cisim için `Tree::joined` çağırır: ağacında düğüm kalmayınca Jolt süreci bitirir.
- Süresi biten bir adım dünyayı o anki haliyle bırakır: birbirine değen bazı şeyler birbirinin içinden geçmiştir. Kodun süresi de bitmiştir, yani tick'i başarısız olur.
- World üye sırası önemlidir: `PhysicsSystem` en sonda olur ki ilk o yıkılsın.
- Box2D dünyaları: tutamaç `b2CreateWorld`'den önce oluşturulur; mutex oluşturmayı ve yok etmeyi kapsar; oyun başına sayı tutarlı olmalıdır. `World`'ün yıkıcısı iki sayacı da azaltır.
- Bir 2D sensörü kaldırmak, sensör yuvasını geri vermelidir (`body_remove`).
- Temas listeleri uyarı vermeden 1024'te kesilir.
- `Replica::set`, `seq_ + 1` damgalar; `flush()` olmadan kimse yazmayı görmez. Bir tick içinde `delta`'yı `flush`'tan önce çağırmayın.
- Anahtar kimlikleri asla yeniden kullanılmaz, bu yüzden bir anahtarı kaldırıp yeniden eklemek adını yeniden gönderir.
- Güvenilmez oyuncular `base` değerini yalnızca `ack` ile ilerletir. Ack'ler durursa oyuncu `base`'inden beri olan her şeyi yeniden alır, kaçırdığı bir kaldırma unutulunca da durumun tamamını.
- `write_value` metatable'ları atar ve sayılar yalnızca double hassasiyetini korur; karışık tablolar (liste kısmı artı metin anahtarları) hatadır ve boş tablo boş harita olarak geri gelir (liste olarak değil).
- Binary yük için bir üst sınır vardır: bir durum değişikliği, taşıma katmanının paketlerine sığmalıdır; `webtransport/server.cpp` yalnızca `kState`, `kPing`, `kSync` için `kMaxDatagram`'a kadar datagram gönderir.
- `room_object_move_to`, diğer setter'ların aksine tutan oyuncudan geri almaz.

## Nasıl değiştirilir

1. **3D bir cisme yöntem eklemek** (örneğin `setFriction`): `physics.cpp` içindeki anonim namespace'te `live_body`, `read_vector` ya da `luaL_checknumber` ve `finite` kullanan `static int body_set_friction(lua_State *)` yazın; `physics::open` içindeki Body listesine `{"setFriction", body_set_friction}` ekleyin. 2D sürümünü `physics2d.cpp` içinde (`open_2d`) yapın. Çağrı ayırma yapabiliyorsa `Paying` ekleyin.
2. **3D dünyaya yeni şekil eklemek** (örneğin silindir): seçenek tablosunu denetleyen, bir `JPH::CylinderShapeSettings` kuran ve `add_body` çağıran `add_cylinder` yazın; `open` içindeki World listesine `addCylinder` kaydedin; Jolt başlığını en üste ekleyin. Atışlar için ayrıca `worlds::CastShape` ile `read_cast_shape`/`cast_shape_of` genişletilmelidir.
3. **Bir sınırı değiştirmek**: `physics.hpp` (dünyalar, cisimler, adım) ya da `replica.hpp` (anahtar, değer, toplam boyutlar) içindeki sabitleri düzenleyin. `kMaxWorlds`'ü artırmadan önce dünya başına belleği bir testte denetleyin.
4. **Oda durumu API'sine bir alan eklemek** (örneğin `count`): `replica.hpp`/`replica.cpp` içinde `Replica`'ya bir yöntem ekleyin, anonim namespace'te `state_count` yazın ve `replica::open` içindeki `functions[]` listesine ekleyin.
5. **Bir oda dünyası nesnesine yöntem eklemek**: `physics.cpp` içinde `room_object_<name>` yazın, nesneyi hareket ettiriyorsa `room_world_taken` kullanın, sonra çifti `room_world_object` içindeki `kMethods`'a ekleyin ve `std::array` boyutunu artırın (şu an `10`).
