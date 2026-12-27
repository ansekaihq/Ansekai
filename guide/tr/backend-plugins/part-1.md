# backend-plugins — bölüm 1: plugin makinesinin başlık dosyaları, oda geçmişi (gecikme telafisi)

## Bu bölüm ne anlatıyor

Ansekai bir oyun backend'idir. Oyun sahibi Luau (hızlı, sandbox içinde çalışan bir Lua türü) ile küçük programlar yazar. Ansekai bu programlara **plugin** der ve onları istemci çağrılarını cevaplarken (rpc), olaylara tepki verirken (hook) ya da bir zamanlayıcıyla (job) çalıştırır. **Loop**, adımlar arasında canlı kalan bir plugin'dir; **room** (oda) ise böyle bir loop tarafından yürütülen bir oyunun tek bir maçıdır ("room template", yani oda şablonu, onun kodudur). **Main** merkezi sunucudur, **node** oda barındıran ek bir sunucudur, bir oyunun **home**'u (ev sunucusu) ise oyunun veritabanını tutan sunucudur. **Tsunagi** bunların hepsinin altındaki io_uring tabanlı ağ motorudur. **Kumi** Luau üreten görsel katmandır.

Bu bölüm, `backend/src/plugins` ve `backend/include/ansekai/plugins` klasörlerinden altı başlık dosyasını ve bir kaynak dosyasını kapsar:

- `history.hpp` ve `history.cpp`: bir odanın "son bir saniyedeki vuruş şekilleri". Nişancı (shooter) tipi bir oyun, her tick'te her oyuncunun vuruş kutularının (hit box) nerede olduğunu kaydeder. Bir atış geç geldiğinde kod "o oyuncu tetiği çektiğinde her şey neredeydi?" diye sorabilir. Buna gecikme telafisi (lag compensation, rewind) denir.
- `code_cache.hpp`: plugin, loop ve odaların derlenmiş kodu, baytına göre tutulur. `.cpp` sonraki bir bölümdedir.
- `physics.hpp`: Jolt (3D) ve Box2D (2D) fizik yapıştırma katmanının arayüzü. `.cpp` dosyaları sonraki bölümlerdedir.
- `replica.hpp`: oyuncuların gördüğü, delta (fark) güncellemeli oda durum tablosu. `.cpp` sonraki bir bölümdedir.
- `routes.hpp`: plugin'ler için HTTP route'ları ve giriş noktaları. `.cpp` sonraki bir bölümdedir.
- `vm.hpp`: Luau makinesinin arayüzü (derleme, inceleme, çalıştırma, LoopMachine, RoomLink). `.cpp` sonraki bir bölümdedir.

Bu bölümde yalnızca `history.cpp` dosyasının gövdesi vardır. Diğerleri için bu bölüm sözleşmeyi (her bildirimin ne vaat ettiğini) ve onu kimin kullandığını anlatır.

## Baştan sona nasıl çalışır

Bir odanın geçmişle (history) yaşam döngüsü:

```
room starts (rooms.cpp)
  -> History(rate)                    ring of rate*1s + 1 frames
  -> history->begin(wall_seconds())   first frame
  -> LoopMachine(..., room link)      Luau code loads; vm.cpp sees room_history() != nullptr
        and calls history::open(state, room)   -> table ansekai.history
every tick (rooms.cpp)
  -> history->begin(now)              new frame = copy of the last frame
  -> Luau tick:  ansekai.history.record(id, {head = {sphere=..., radius=..}, body = {...}})
a shot message comes
  -> Luau: ansekai.history.raycast(shot_time, origin, dir, dist, {player = shooter})
        read_lookup clamps the time -> History::raycast -> cast -> at(time) -> ray_shape per shape
        returns {id, part, point, normal, distance, at}
```

Halka (ring): `frames_` sabit boyutlu bir vektördür. `next_` bir sonraki karenin (frame) gideceği yerdir. `count_` zaman tutan kare sayısıdır. Yaş (age) 0 en yeni kare, yaş `count_-1` en eski karedir. Bir zamana geri sarmak, o zamanın iki yanındaki iki kareyi bulur ve onları karıştırır (blend).

## Dosyalar

### `backend/include/ansekai/plugins/history.hpp` — oda geçmişinin herkese açık tipleri ve sınıfı

Başlık dosyası `lua_State` ve `RoomLink` tiplerini önceden bildirir (forward-declare), bu yüzden Luau include'una ihtiyaç duymaz. Her şey `ansekai::plugins::history` içinde yaşar.

#### Sabitler `kMaxBodies`, `kMaxParts`, `kMaxPartNames`, `kKeptSeconds`, `kDefaultRewind`, `kRewindSlack`, `kDefaultDelay`
Sınırlar ve varsayılanlar. Kare başına 128 gövde (body), gövde başına 8 parça (head ve body gibi), oda başına 32 farklı parça adı, 1.0 saniye saklama, varsayılan geri sarma 0.5 sn, ping artı gecikmenin üstüne 0.05 sn pay (slack), SDK'nın varsayılan çizim gecikmesi 0.1 sn. Yalnızca `history.cpp` kullanır, başka yerde kullanılmaz. Aşağıdaki tabloya bakın.

#### `using Vector = std::array<float, 3>`
3B bir nokta ya da yön. 2B oyunlar x ve y'yi kullanır, z'yi yok sayar.

#### `enum class Kind : uint8_t { Sphere, Capsule, Box }`
Üç şekil tipi. `Shape::kind` içinde saklanır.

#### `struct Shape`
Tek bir vuruş şekli. Alanlar: `kind`, `part` (belleği azaltmak için adın kendisi değil, odanın parça adı listesindeki indeks), `flat` (2B bir `circle` ya da `rect`'ten geldiyse true), `radius` ve iki vektör `a` ile `b`. `a` ve `b`'nin anlamı tipe göre değişir: küre (sphere) merkezini `a`'da tutar; kapsül (capsule) `a`'dan `b`'ye uzanır ve bir `radius`'u vardır; kutu (box) merkezini `a`'da, boyutunun **yarısını** `b`'de tutar. 2B circle ve rect, z'nin hiçbir anlam taşımadığı düz bir küre ve düz bir kutudur.

#### `struct Hit`
Bir raycast'in sonucu: gövde `id`, `part` adı (gerçek bir string), `point`, `normal`, ışın boyunca `distance`.

#### `struct Touch`
Bir overlap'in sonucu: gövde `id` ve `part` adı.

#### `struct Pose`
Bir anın tek gövdesi: `id` ve onun `shapes` listesi. `at` döndürür.

#### `class History`
Halka tampon (ring buffer). Oda başına bir tane. Kendi başına thread-safe değildir. Oda kodu onu odanın, aynı anda tek olan işinden çağırır ("Isıran noktalar" bölümüne bakın).

- `explicit History(int rate)`: halkayı odanın tick hızına göre boyutlandırır.
- `void begin(double time)`: yeni bir kare açar.
- `bool record(const std::string &id, std::vector<Shape> shapes)`: bir gövdeyi en yeni kareye koyar. Kare doluysa ya da henüz hiç kare yoksa false döner.
- `void forget(const std::string &id)`: bir gövdeyi en yeni kareden çıkarır.
- `std::optional<uint8_t> part_index(const std::string &name)` ve `const std::string &part_name(uint8_t index) const`: parça adlarını küçük sayılara, sayıları da tekrar adlara çevirir.
- `double oldest() const`, `double newest() const`: en eski ve en yeni karelerin zamanları, boşken 0.
- `std::vector<Pose> at(double time) const`: bir zamandaki tüm gövdeler (karıştırılmış).
- `raycast`, `overlap`, `raycast2d`, `overlap2d`: bir zamandaki geçmişe karşı yapılan testler.
- `std::size_t memory() const`: tutulan yaklaşık bayt sayısı, odanın bellek ölçeri için kullanılır.

Özel (private) kısım: `struct Body {id, first, count}` bir karedeki bir girdidir (şekillerinin karenin şekil listesinde nerede başladığı ve kaç tane olduğu). `struct Frame {time, bodies, shapes}` bir tick'tir. `frame_at(age)`, `cast(...)`, `touch(...)` ortak işçi fonksiyonlardır. Üyeler: `frames_`, `next_`, `count_`, `part_names_`.

#### `void open(lua_State *state, RoomLink &room)`
Burada bildirilir, `history.cpp` içinde tanımlanır. `ansekai.history` tablosunu iter (push). Yalnızca `vm.cpp` tarafından, makinenin `room_history()` değeri null olmayan bir odası olduğunda çağrılır.

### `backend/src/plugins/history.cpp` — geçmiş halkası, şekil matematiği ve Lua fonksiyonları

Tek dosyada üç katman: (1) küçük vektör matematiği ve ışın/overlap testleri içeren anonim bir namespace, (2) `History` metotları, (3) Lua bağlama fonksiyonlarını ve `open`'ı içeren ikinci bir anonim namespace.

Dosya düzeyi sabitler (hiçbir namespace'in dışında, global kapsamda):

- `kMaxCoordinate = 1e6f`: mutlak değeri bundan büyük her koordinat Lua okuyucusu tarafından reddedilir.
- `kMaxRadius = 1e4f`: kabul edilen en büyük yarıçap.
- `kFlatDepth = kMaxCoordinate`: 2B bir `rect`'in derinliğinin yarısı. Dünya kadar derindir, böylece z hiçbir zaman ıskalayamaz.
- `kMaxDistance = 1e6f`: varsayılan ve en büyük ışın uzunluğu.
- `kTiny = 1e-8f`: "neredeyse sıfır", sıfıra bölmeyi önlemek için kullanılır.

#### Matematik yardımcıları (anonim namespace)

- `add`, `sub`, `scale`, `dot`: sade vektör işlemleri.
- `normalized(a)`: birim vektör. Uzunluk çok küçükse NaN yerine `{0,1,0}` döndürür.
- `lerp(a, b, amount)`: a ile b arasındaki nokta.
- `nearest_on_segment(point, a, b)`: a-b doğru parçasının `point`'e en yakın noktası (uçlara sıkıştırılır, clamp). Uzunluğu sıfır olan bir parça `a` döndürür.
- `ray_sphere(origin, direction, center, radius)`: ışın boyunca mesafe ya da hiçbir şey. Kürenin içinde başlayan bir ışın (c <= 0) 0 mesafesinde vurur. Işının gerisinde kalan bir küre (b > 0) ıskadır. Direction birim uzunlukta olmalıdır.
- `ray_capsule(origin, direction, a, b, radius)`: önce origin'in zaten içeride olup olmadığına bakar (0 döndürür). Sonra silindir yanını ikinci dereceden denklemle (qa, qb, qc) test eder; vuruş yalnızca t >= 0 ise ve nokta uçların arasındaysa sayılır. Aksi halde iki uç küresini test eder ve yakın olanı alır. Parça bir noktaysa (qa çok küçük) yalnızca uç küre yolu çalışır.
- `ray_box(origin, direction, center, half)`: eksenlere hizalı bir kutu için üç eksenin slab testi (kutu asla dönmez). Bir eksene paralel bir ışın, o slab'in düzlemleri arasında başlamalıdır. 0'dan başlayan `near` değerini döndürür, bu yüzden kutunun içindeki bir origin 0 döndürür.
- `normal_of(shape, point, direction)`: bir vuruş noktasındaki yüzey normali. Küre: merkezden. Kapsül: eksendeki en yakın noktadan. Kutu: noktanın yarı boyuta göre en derin olduğu eksen, kaymanın (offset) işaretiyle. Son satır (direction'ın negatifi) gerçek hiçbir tipin ulaşmadığı bir yedektir (fallback).
- `ray_shape(shape, origin, direction)`: tipler üzerinde switch yapıp doğru ışın testine gider.
- `sphere_touches(shape, center, radius)`: bir test küresi bir şekle değiyor mu. Küre ve kapsül: merkezden şeklin çekirdeğindeki en yakın noktaya olan mesafe, `radius + shape.radius` ile karşılaştırılır. Kutu: en yakın noktayı bulmak için merkez kutunun içine sıkıştırılır, sonra `radius` ile karşılaştırılır (bir kutunun kendi yarıçapı yoktur).
- `on_plane(shape)`: 2B testler için bir şekle yukarıdan bakar. `a`'nın z'sini 0 yapar. Kutu için `b[2] = kFlatDepth`, diğerleri için `b[2] = 0` yapar.
- `same_shapes(first, second)`: bir gövdenin iki pozu, ancak aynı sayıda, aynı tiplerde, aynı parçalarda ve aynı flat bayraklarıyla aynı konumlarda ise karıştırılabilir.
- `ignored(ignore, id)`: id yok sayma listesinde mi.

#### `History::History(int rate)`
`frames_` dizisini `max(1, ceil(rate * kKeptSeconds)) + 1` girdiyle oluşturur. 128 Hz'lik bir oda 129 kare alır (fazladan biri tam bir saniyenin kapsandığı anlamına gelir). Bir oda başlarken `rooms.cpp` tarafından (`room->rate`) ve `rooms/routes.cpp` içindeki `Draft` tarafından 1 hızıyla (bir şablon yalnızca denetlenirken kullanılan yedek oda) çağrılır.

#### `History::begin(double time)`
`next_` konumundaki yuvayı alır. Bir önceki kare varsa (ve aynı yuva değilse; halka tek yuvalıysa bu olur) gövdelerini ve şekillerini kopyalar, çünkü "kod yeni bir şey söyleyene kadar gövdeler oldukları yerde kalır". Yoksa temizler. Zamanı ayarlar, `next_`'i ilerletir, `count_`'u halka boyutuna kadar artırır. Halka dolduğunda en eski kare basitçe ezilir. `rooms.cpp` tarafından oda başlangıcında ve her tick'te çağrılır (tick fonksiyonu olmayan bir oda için de oyunculara her baktığında).

#### `History::record(id, shapes)`
Kare yoksa (`count_ == 0`) false döner. En yeni kareyi bulur. Gövde yeniyse ve karede zaten `kMaxBodies` kadar gövde varsa false döner. Aksi halde aynı gövdenin eski girdisini silmek için `forget(id)` çağırır, gövdeyi ekler (`first` = mevcut şekil sayısı, `count` = şekil sayısı) ve şekilleri ekler. `first`'ün `uint16_t`, `count`'un `uint8_t` olduğuna dikkat edin; parçaların gövde başına 8 ile, gövdelerin 128 ile sınırlı olmasının nedeni budur (128*8 = 1024 şekil, sığar). Lua `record` tarafından çağrılır.

#### `History::forget(id)`
Bir gövdeyi yalnızca en yeni kareden kaldırır. Eski kareler onu tutmaya devam eder, böylece eski bir zamana yapılan atış, o sırada ölmüş bir oyuncuyu yine de vurabilir. Şekillerini siler ve sonradan saklanan her gövdenin `first` değerini `count` kadar aşağı kaydırır. Kare yoksa ya da gövde orada değilse hiçbir şey yapmaz. `record` ve Lua `forget` tarafından çağrılır.

#### `History::part_index(name)`
`part_names_` içinde doğrusal arama. İndeksi döndürür, yer varsa adı ekler, 32 ad varsa hiçbir şey döndürmez. Ad ekleyebildiği için const değildir. Lua katmanındaki `read_shape` tarafından çağrılır.

#### `History::part_name(index)`
Adı döndürür. Sınır kontrolü yoktur: indeks `part_index`'ten gelmelidir. Sonuçlar oluşturulurken çağrılır.

#### `History::oldest()` / `History::newest()`
`frame_at(count_-1)` ve `frame_at(0)` karelerinin zamanı. Kare yokken 0 döner.

#### `History::frame_at(age)` (private)
`age >= count_` ise null döndürür. Aksi halde `frames_[(next_ + size*2 - 1 - age) % size]`. `size*2`, çıkarmanın negatife düşmesini engeller.

#### `History::at(time)`
Zamandaki her gövdeyi döndürür.
1. Kare yok: boş liste.
2. `after = before = newest` ile başla. `time < newest.time` ise yaş 1'den eski karelere doğru yürü ve `time <= wanted` olan ilk kareyi ara. O kare `before`, ondan bir yeni olan `after` olur. Yeterince eski kare yoksa ikisi de en eski karedir (yani saniyenin dışında bir zaman en yakın kenar karesini verir).
3. `span = after.time - before.time`; `amount` aralarında ne kadar ilerlendiğidir (0..1), span 0 ise 1.
4. **Daha yakın** kareyi taban al (böylece yalnızca yakın karede olan gövdeler görünür; yalnızca uzak karede olan gövdeler atılır). Her gövde için, diğer karede `same_shapes` ile aynı gövde varsa `a`, `b` ve `radius` iki kare arasında interpole edilir. Şekiller farklıysa yakın karenin şekillerini karıştırmadan korur.
Maliyet: her gövde için diğer karenin gövdelerinde doğrusal arama (yani çağrı başına en fazla 128*128 karşılaştırma). `cast`, `touch` ve Lua `at` tarafından çağrılır.

#### `History::raycast` / `raycast2d` / `cast`
`raycast` ve `raycast2d`, `cast(..., plane=false/true)` çağırır. `cast` içinde, `plane` ise origin ve direction'ın z'si sıfırlanır; bundan sonra sıfıra yakın kalan bir direction (z boyunca düz giden bir ışın) hiçbir şey döndürmez. Direction normalize edilir. Yok sayılmayan her poz ve her şekil için (2B'de `on_plane` ile düzleştirilir) `ray_shape` çalışır. Bir vuruş yalnızca `t <= distance` ise ve şimdiye kadarki en iyiden yakınsa tutulur. `Hit` şunları alır: point = origin + direction*t, normal ve `t`. Hiçbir şeye çarpılmadıysa hiçbir şey döndürür.

#### `History::overlap` / `overlap2d` / `touch`
Aynı desen. `touch`, değen her şekil için (her gövde için değil) bir `Touch` döndürür; bir gövde birkaç kez, her parça için bir kez görünebilir.

#### `History::memory()`
`frames_.capacity() * sizeof(Frame)`, kare başına gövde ve şekil kapasitelerini her gövde id'sinin kapasitesini ve parça adlarını toplar. `rooms.cpp` içinde `room->memory` hesaplanırken çağrılır.

#### Lua katmanı (ikinci anonim namespace)
Her fonksiyon `RoomLink`'i 1. upvalue olarak alır.

- `room_of(state)`: RoomLink işaretçisini `lua_upvalueindex(1)`'den okur.
- `history_of(state)`: `*room_of(state).room_history()`. Null kontrolü yapmaz, çünkü `open` yalnızca null olmadığında çağrılır.
- `finite(state, value, limit, what)`: değer NaN, sonsuz ya da mutlak değerce limitten büyükse Lua hatası fırlatır; aksi halde float olarak döndürür. NaN/devasa sayıların matematiği bozmasına karşı korumadır.
- `read_vector(state, index, what)`: bir Luau vector'ünü ya da `x`, `y`, `z` alanlı (hepsi sayı) bir tabloyu kabul eder. Her bileşen `kMaxCoordinate` ile sınırlıdır. Hata: "`<what>` must be a vector".
- `read_point(state, index, what)`: aynısı ama yalnızca x ve y, z 0'dır. 2B çağrılarda kullanılır.
- `push_vector(state, v)`: bir Luau vector'ü iter.
- `read_radius(state, shape, part)`: şekil tablosunun `radius` alanını okur. Zorunludur, `kMaxRadius` ile sınırlıdır, negatif olamaz.
- `read_shape(state, history, part, shape)`: bir parça tablosunu ayrıştırır. Tablo olduğunu kontrol eder, parça indeksini alır (hata: "a room has 32 part names at most"), sonra anahtarları sırayla arar: `sphere` (+ `radius`), `capsule` (iki vektörlük bir tablo, kendisi bir vector değil, + `radius`), `box` (+ `size`, mutlak değerlerin yarı boyutları olarak saklanır), `circle` (düz küre + `radius`), `rect` (düz kutu + genişlik ve yükseklik olarak `size`; derinlik `kFlatDepth`). Hiçbiri yoksa hata verir. Bulunan ilk anahtar kazanır. 3B `box` merkezinin `read_vector`, `rect`'in ise `read_point` kullandığına dikkat edin.
- `push_shapes(state, history, shapes)`: tersi: `partname = {sphere/circle = pos, radius}` gibi bir tablo kurar. Kutu boyutları tekrar ikiye katlanır, böylece Lua'nın aldığı şey yazdığıyla aynı olur. 2B bir rect'in size'ının z'si 0'dır. İki şekil aynı parça adını paylaşıyorsa sonraki öncekini ezer (parça adları tablo anahtarı olduğu için `record` üzerinden mümkün değildir).
- `read_id(state, index)`: 1 ile 128 karakter arası bir string (`kMaxIdSize`), değilse Lua hatası.
- `text_of(state, index)`: bir ad ya da bir id. Olabileceğinden uzun bir metin hiçbir şeyi adlandırmaz ve boş döner.
- `struct Lookup { double time; std::vector<std::string> ignore; }`.
- `read_lookup(state, time_index, options)`: gecikme telafisi kurallarının kalbi. İstenen zamanı okur (sonlu olmalı). Varsayılan en fazla geri sarma 0.5 sn. Bir options tablosu verilmişse: `maxRewind` (0..1 sn'ye sıkıştırılır); `ignore` (tek bir string ya da 256'ya kadar string'lik bir dizi, string olmayan ilk elemana kadar okunur); `player` (bir string): atıcı yok sayma listesine eklenir ve geri sarma `min(rewind, ping(player) + delay + kRewindSlack)` ile sınırlanır; buradaki `delay`, `options.delay` (0..0.5'e sıkıştırılır) ya da `kDefaultDelay`'dir; henüz ping bilinmiyorsa ping 0 sayılır. Son zaman `clamp(wanted, now - rewind, now)` olur, burada `now = room.room_time()`. Yani hile yapan bir istemci kendi pinginin izin verdiğinden daha eski bir zaman isteyemez.
- `record` (Lua `ansekai.history.record(id, parts)`): id'yi okur, ada göre anahtarlanmış bir parça tablosu ister (string olmayan anahtar da 128 karakterden uzun ad da hatadır), en fazla 8 parça, her biri `read_shape` ile ayrıştırılır. Her tick'in aynı sırada olması için (karıştırma için gereklidir) şekilleri parça indeksine göre sıralar. `History::record` çağırır; false, "the history holds 128 bodies at most" hatasına dönüşür. Hiçbir şey döndürmez.
- `forget` (Lua `forget(id)`): `History::forget` çağırır.
- `cast(state, plane)`: `raycast` ve `raycast2d` tarafından paylaşılır. Argümanlar: time, origin, direction, isteğe bağlı distance (varsayılan `kMaxDistance`), isteğe bağlı options. Iskalarsa nil, vuruş için `{id, part, point, normal, distance, at}` tablosu döndürür; `at` sıkıştırmadan sonra kullanılan gerçek zamandır. Örnek: `ansekai.history.raycast(shot.time, eye, aim, 100, {player = shooter})`.
- `raycast`, `raycast2d`: ince sarmalayıcılar.
- `touch(state, plane)`: argümanlar: time, center, radius, options. `{id, part}` dizisi döndürür.
- `overlap`, `overlap2d`: sarmalayıcılar.
- `at` (Lua `at(time, id?, options?)`): id olmadan her gövde id'sinin parçalarına eşlendiği bir tablo döndürür; id ile o gövdenin parçalarını ya da nil döndürür. Options argümanı 3. argümandır.
- `oldest`, `newest`: kare zamanlarını sayı olarak iter.

#### `void ansekai::plugins::history::open(lua_State *state, RoomLink &room)`
Dokuz fonksiyonlu tabloyu oluşturur: `record`, `forget`, `raycast`, `overlap`, `raycast2d`, `overlap2d`, `at`, `oldest`, `newest`. Her biri, upvalue'su odaya işaret eden bir light userdata olan bir C closure'dır. Tablo salt okunur yapılır (`lua_setreadonly`). Tabloyu yığında (stack) bırakır; `vm.cpp` sonra onu `ansekai` tablosunun `history` alanı olarak, `ansekai.room`'un yanına koyar (yani Lua adı `ansekai.history`'dir, `ansekai.room.history` değil).

### `backend/include/ansekai/plugins/code_cache.hpp` — tutulan derlenmiş kod

#### `using Bytecode = std::shared_ptr<const std::string>`
Birkaç çalıştırmanın paylaştığı derlenmiş kod. Her çalıştırma kendi işaretçisini tutar; önbellekten çıkan kod, onu kullanan son çalıştırma bitene kadar yaşar.

#### `class CodeCache`
Yayımlanmış bir sürüm gibi, hiçbir zaman başka bir şey anlamına gelmeyen bir anahtarın altındaki kod. `CodeCache(limit)` en çok kaç bayt tutacağını alır; `find(key)` kodu ya da boş döndürür ve onu yeni kullanılmış sayar; `keep(key, code)` saklar ve en uzun bekleyenleri bırakır; `bytes()` şu an tuttuğudur. Tek mutex, her thread'den. Özel alanlar: `entries_` (liste, son kullanılan önde), `places_` (anahtardan listedeki yerine; anahtarlar kayıtların içine bakan view'lardır), `limit_`, `bytes_`.

#### `Bytecode compiled(key, source)`
Bir anahtarın bytecode'u, sunucunun tek önbelleğinden; `source` yalnızca orada yoksa sorulur. Kaynak yoksa ya da derlenmiyorsa boştur. Kullananlar: `plugins/routes.cpp`, `loops/loops.cpp`, `rooms/rooms.cpp`.

### `backend/include/ansekai/plugins/physics.hpp` — fizik yapıştırma katmanının arayüzü

#### Sabitler
- `kMaxWorlds = 4`: makine başına dünya sayısı (2B ve 3B birlikte).
- `kGameWorlds2D = 256`: bir oyunun tüm süreçte sahip olabileceği 2B dünya sayısı (Box2D herkes için 4096 ile derlenir).
- `kMaxBodies = 4096`: bir dünyadaki gövde sayısı. `kDefaultBodies = 1024`. Bir dünya `maxBodies` ile daha azını isteyebilir.
- `kMaxStepSeconds = 0.25`: daha uzun bir adım kesilir, böylece tek bir çağrı thread'i tutamaz.
- `kMaxCollisionSteps = 4`.

#### `struct Host`
Bir makinenin fiziğe verdiği şeyler: `lua_memory` ve `max_memory` işaretçileri (fizik Luau belleğini ve paylaşılan limiti görebilsin diye), `std::atomic<int64_t> bytes` (Jolt ve Box2D'nin tuttuğu), `code_end` ve `run_end` (şu an çalışan kodun süresinin bittiği anlar, `deadline()` ikisinden ilkini verir), `worlds` (sayı) ve `game` (makine kimin; 2B dünyaları o oyun için sayılır). Makine kadar yaşar. `vm.cpp` onu bir `unique_ptr` içinde tutar; `worlds/shapes.cpp` kendi kullanımı için statik bir tane tutar.

#### `void start()`
Jolt'u süreç başına bir kez kurar (belleği `allocate` üzerinden geçer). `worlds/shapes.cpp` içinde çağrılır ve `physics.cpp` içinde tanımlanır.

#### `class Tree`
Bir Jolt sisteminin ağacını biçimde tutar. Jolt neyin neye değdiğini, düğüm sayısı sabit bir ağaçla bulur ve hiç düğüm kalmayınca süreci bitirir; tek başına katılan bir gövde ağacı derinleştirir, ayrılan gövdelerin düğümleri de ancak ağaç yeniden kurulunca geri gelir. `room_for(bodies)`, o kadar gövde tutabilecek bir sistemin yapılacağı sayıdır; sistemi yapan, gövde sayısını istenenin altında tutar. `joined(system)` katılan her gövde için çağrılır ve 96 tanesinden sonra ağacı yeniden kurar. Kodun dünyaları ve bir odanın dünyası kullanır.

#### `void open(lua_State*, Host&)` / `open_2d(...)`
`ansekai.physics` (Jolt) ve `ansekai.physics2d` (Box2D) tablolarını iter. Oluşturulan her dünya host'a karşı sayılır.

#### `void open_room_world(lua_State*, RoomLink&)` / `open_room_sync(...)`
`ansekai.room.world` (odanın dünyasına karşı raycast ve castShape) ve `ansekai.room.sync` (senkronize nesnelerin, odanın en son kabul ettiği haliyle nerede olduğu) tablolarını iter. `vm.cpp` birincisini yalnızca odanın bir dünyası varsa, ikincisini her oda için çağırır.

#### `void *allocate(size, alignment)` / `void release(block)`
İki motorun tüm belleği buradan geçer ve her blok hangi makinenin ödediğini hatırlar. `physics_memory.cpp` içinde tanımlanır.

#### `class Paying`
RAII: yaşadığı sürece bu thread'de yapılan bloklar verilen host'a faturalanır. Kurucu bir `Host&` alır, önceki host'u hatırlar (`before_`) ve yıkıcı onu geri yükler. Kopyalama silinmiştir. `worlds/shapes.cpp` içinde ve fizik .cpp dosyalarında kullanılır.

### `backend/include/ansekai/plugins/replica.hpp` — delta güncellemeli oda durum tablosu

"Replica", oda kodunun yazdığı ve her oyuncunun gördüğü, string anahtarlardan string değerlere bir haritadır. Oyuncular yalnızca sahip oldukları durumdan sonra değişenleri alır. İlk seferden sonra bir anahtar küçük bir sayı olarak yol alır.

#### Sabitler
`kMaxKeySize = 200`, `kMaxValueSize = 16 KiB`, `kMaxKeys = 10000`, `kMaxBytes = 2 MiB`, `kKeptRemovals = 512` (bir silmenin kaç değişiklik boyunca hatırlandığı), `kMaxRemovals = 10000` ve `kMaxRemovedBytes = 1 MiB` (aynı anda ne kadarının hatırlandığı, önce en eskisi gider). Artık kimsenin hatırlamadığı bir silmeyi kaçıran oyuncu durumun tamamını alır.

İkili (binary) oda protokolünün paket tipi baytları (bir oyuncunun paketi bunlardan biriyle başlar, JSON ise bir süslü parantezle başlar): istemciden sunucuya `kCall 0x81` (id, type, data, arkasından bir cevap gelir), `kInput 0x82` (mesaj, cevap yok), `kAck 0x83` (sahip olduğu en yeni durum), `kPong 0x84` (bir pingin zamanı), `kMove 0x85` (senkronize nesnelerinden birinin şimdi nerede olduğu); sunucudan istemciye `kReply 0x91`, `kEvent 0x92`, `kState 0x93`, `kPing 0x94`, `kSync 0x95`. `rooms.cpp` ve `webtransport/server.cpp` tarafından kullanılır.

#### `struct Viewer`
Bir oyuncunun sahip olduğu: `base` (sahip olduğu değişiklik, 0 hiçbir şey demek; o anda var olan her anahtarın numarasını bilir) ve `reliable` (her paket ulaşır, yani gönderilen sahip olunmuş sayılır; değilse bir değişikliğe onu ack'lediğinde sahip olur).

#### `class Replica`
- `bool set(key, value)`: bir değer yazar (ikili format); bir limite takılınca false.
- `const std::string *get(key) const`, `bool remove(key)`.
- `std::vector<std::string> keys(prefix) const`: bir öneke sahip anahtarlar; boş önek hepsi demek.
- `uint32_t flush()`: son çağrıdan beri yapılan yazmaları yeni bir değişiklik olarak kapatır, numarasını döndürür. Oda tarafından adım başına bir kez çağrılır (`rooms.cpp`).
- `uint32_t current() const`: en yeni değişikliğin numarası (`seq_`).
- `std::string delta(Viewer&, double time, bool binary) const`: bir oyuncunun eksik olan kısmı; her şeye sahipse boş. İkili paketler `kState` ile başlar, JSON bir `room.state` olayıdır; ikisi de oda zamanını taşır.
- `void ack(Viewer&, uint32_t seq) const`: güvenilmez bir oyuncu bir değişikliği onaylar.
- `std::size_t memory() const`: anahtarlar değerleriyle ve silmelerden hatırlananlar, oda bellek ölçerinde kullanılır.
Özel kısım: `Entry {id, born, seq, value}`, `Removal {seq, id, born, key}`, `forget_removal()`, `entries_` (map), `removed_` (deque), `removed_bytes_`, `forgotten_` (artık listede olmayan bir silmenin bulunduğu en yeni değişiklik), `bytes_`, `seq_`, `next_id_` (1'den başlar), `dirty_`.
(Gövdeler daha sonraki bir bölüm olan `replica.cpp` içindedir.)

#### `void open(lua_State*, RoomLink&)`
Oda kodu için `ansekai.room.state` tablosunu iter.

### `backend/include/ansekai/plugins/routes.hpp` — plugin'lerin route'ları ve giriş noktaları

HTTP router ve players başlıklarını include eder.

- `void add_routes(http::Router&)`: `/api/plugins` (oyun istemcileri için) ve `/api/game/plugins` (panel için) route'larını ekler. Başlangıçta `main.cpp` içinden bir kez çağrılır (`ansekai::plugins::add_routes(server.router())`), `cache` route'larından sonra. İşleyiciler (handler) `plugins/routes.cpp` içindedir (sonraki bir bölüm).
- `players::GameAccess call_access(const GameAccess &general, const nlohmann::json &params)`: bir rpc çağrısının uyduğu ayarlar. Kendi ayarları olan bir plugin onları `plugin:<id>` altında tutar. Her bağlantı bunu kapıdan (gate) önce sorar. `players/routes.cpp` içinde çağrılır.
- `std::string lane_of(const GameAccess&)`: istemciye bu çağrının kendi yolu (lane) olduğunu söyler; modülü izliyorsa boştur. `players/routes.cpp` içinde çağrılır.
- `http::Response client_call(access, method, params, token)`: bir oyun istemcisinin çağrısını çalıştırır; "her bağlantı burada biter". `players/routes.cpp` içinde, `data`, `realtime`, `storage`, `cache` ve `rooms` yanındaki bir dağıtımda (dispatch) çağrılır.
- `void fire(game_id, hook, player_id)`: plugin'lere bir olayı bildirir. Kendi thread'lerinde çalışırlar, böylece yavaş biri bir girişi (sign in) tutamaz. `players/routes.cpp` içinde `player.registered`, `player.signed_in` ve `player.verified` ile çağrılır.
- `void run_due_jobs()`: zamanı gelen job'ları başlatır. `main.cpp` içinde "jobs" adlı bir adımdan çağrılır.

### `backend/include/ansekai/plugins/vm.hpp` — Luau makinesi

#### `struct Handler`
`kind` (rpc, hook ya da job), `name`, `public_call` (istemciler çağırabilir), `every_seconds` (job periyodu).

#### `struct Compiled`
`bytecode` ve `error` (kod iyiyse boş).

#### `struct Inspection`
`handlers` ve `error`: kodun üst kısmının sunduğu şeyler.

#### `enum class Outcome`
`Done`, `Failed` (plugin `ansekai.fail` çağırdı; bir hata değil, bir cevaptır), `Crashed` (koddaki hata), `TimedOut`, `OutOfMemory`.

#### `struct Run`
Tek bir çalıştırmanın isteği: `access` (referans; kodun dokunabileceği tek oyunun modülü), `plugin` ve `bytecode` (referanslar, bu yüzden çağrıdan uzun yaşamalıdır), `kind`, `name`, `params` (JSON), `player_id` (isteğe bağlı).

#### `struct RunResult`
`outcome` (varsayılan `Crashed`), `value`, `code` (`ansekai.fail`'in söylediği), `error` (yalnızca oyun sahibi görür), `logs`, `micros` (kodun içinde geçen süre, veritabanı beklemeleri sayılmaz), `cpu_micros` (faturalanan), `byte_seconds` (tepe bellek çarpı çalışma süresi).

#### `struct Tick`
Bir loop'un tek adımı: `phase` (start, tick, stop; bir odanın ayrıca join, leave, message aşamaları vardır), `player`, `message` (bir oyuncunun gönderdiğinin JSON'u), son tick'ten bu yana geçen `seconds`, `count`, `rate`, `budget` (kodun içinde izin verilen mikrosaniye), `before_data` (veriye ulaşan ilk çağrıdan önce çalışan callback, böylece hiç ulaşmayan bir adım bir transaction'a mal olmaz).

#### `struct TickResult`
`outcome`, `code`, `error`, `logs`, `micros`, `cpu_micros`, `waited_for_data` (veritabanı ya da oyunun home'u yavaş ya da uzakta olduğu için, ya da veriyi başka bir çalıştırma tuttuğu için başarısız oldu; loop'lar ve odalar bunu koda karşı saymaz).

#### `class RoomLink`
Bir odanın kodunun kendi odasında neye ulaşabildiğinin soyut arayüzü. Rooms modülü onu uygular (`rooms.cpp`), bir de `rooms/routes.cpp` içindeki `Draft` (bir şablonu denetlemek için kullanılan, hiçbir şeyin odaya ulaşmadığı yedek). Saf sanal (pure virtual) fonksiyonlar: `room_id`, `room_data` (odanın açıldığı JSON), `room_players`, `room_send(player, json)` (orada değilse false), `room_broadcast`, `room_kick`, `room_close(result_json)` (odayı bu adımdan sonra kapatır), `room_time` (1970'ten beri saniye; SDK bunu ping'lerden öğrenir), `room_ping(player)` (saniye cinsinden gidiş-dönüş süresi, ilk cevaptan önce boş). Varsayılanlı sanal fonksiyonlar: `room_history()` (null), `room_state()` (null), `room_world()` (null), `room_object_holder(id)` (boş string), `room_object_reclaim(index)` (hiçbir şey), `room_synced(owner)` (boş JSON dizisi), `room_spectate(player, on)` (false), `remote()` (false), `call_home(...)` (`{"error": "this room has no home to call"}` döndürür).
İç içe `struct HomeAnswer { json value; std::shared_future<json> later; }`: bir çağrı home sunucusuna gidiş-dönüş gerektirdiğinde `later` ayarlanır ve oda devam ederken kod bekler. `call_home`, home üzerinde argümanlarla `ansekai.<module>.<name>` çalıştırır; cevap `{"n": count, "values": {"1": ...}}` ya da `{"error": text}` olur.

#### `class LoopMachine`
Tick'ler arasında kalan bir makine, yani değişkenler yaşar. Aynı anda tek thread, ama adımlar arasında thread değiştirebilir. Kurucu `(GameAccess access, std::string name, const std::string &bytecode, RoomLink *room = nullptr)` kodu yükler ve üst kısmını çalıştırır. Bir oda kendi link'ini verir. `error()` yükleme hatasıdır. `has(phase)` kodun bir aşama sunup sunmadığını söyler. `step(tick)` bir adım çalıştırır; kodda olmayan bir aşama hiçbir şey yapmaz. `memory()` tutulan baytları döndürür. Kopyalanamaz. Durum, bir `unique_ptr<State>` arkasında gizlidir (pimpl). Kullanıcıları: `loops/loops.cpp` ve `rooms/rooms.cpp`.

#### `Compiled compile(const std::string &source)`
Kaynaktan bytecode'a. Luau bytecode'u doğrulamadığı için bytecode yalnızca buradan gelmelidir. Çağıranlar: `code_cache.cpp` ve kod denetimleri için `plugins/routes.cpp`, `loops/loops.cpp`, `rooms/routes.cpp`.

#### `Inspection inspect(name, bytecode, game_id)`
Kodun neler sunduğunu bulmak için kodun üst kısmını çalıştırır. Veriye dokunamaz.

#### `RunResult run(const Run&)`
Bir handler'ı yepyeni bir makinede çalıştırır; hiçbir şey kalmaz ve hiçbir şey başka bir çalıştırmaya ulaşmaz. `plugins/routes.cpp` içinde çağrılır.

#### `db::Limits run_limits()` / `step_limits(phase)` / `write_limits()`
Çağıranın, bir çalıştırmanın ya da bir loop veya oda adımının `db::Transaction`'ına verdiği limitler: bir ifadenin ne kadar sürebileceği ve başka bir çalıştırmanın tuttuğu bir satırı ne kadar bekleyebileceği. Bir çalıştırmanın ifadesi üç, bir adımınki bir saniye alır; ikisi de bir satırı bir saniye bekler. `leave` ve `stop` bir kez gelir ve bir oyuncunun ya da odanın son sözünü saklar, onlarınki dört saniyedir. `write_limits`, cevabını çoktan almış olan başka sunucudaki bir odanın yazmaları içindir: dört buçuk. Makine zamana yalnızca çağrıların arasında bakar, çağrının kendisini bunlar bitirir.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| history `kMaxBodies` | 128 | bir karedeki gövde sayısı |
| history `kMaxParts` | 8 | bir gövdenin parça sayısı |
| history `kMaxPartNames` | 32 | oda başına farklı parça adı |
| history `kKeptSeconds` | 1.0 | karelerin ne kadar saklandığı |
| history `kDefaultRewind` | 0.5 s | varsayılan en uzak geriye bakış |
| history `kRewindSlack` | 0.05 s | ping + delay üzerine eklenir |
| history `kDefaultDelay` | 0.1 s | diğer oyuncuların SDK çizim gecikmesi |
| `kMaxCoordinate` | 1e6 | en büyük koordinat |
| `kMaxRadius` | 1e4 | en büyük yarıçap |
| `kFlatDepth` | 1e6 | 2B bir rect'in yarı derinliği |
| `kMaxDistance` | 1e6 | varsayılan ışın uzunluğu |
| `kTiny` | 1e-8 | sıfır koruması |
| id uzunluğu | 1 ile 128 | Lua'daki gövde id'si |
| ignore listesi | 256 | okunan en fazla girdi |
| `maxRewind` seçeneği | 0..1 s | sıkıştırma (clamp) |
| `delay` seçeneği | 0..0.5 s | sıkıştırma (clamp) |
| physics `kMaxWorlds` | 4 | makine başına |
| physics `kGameWorlds2D` | 256 | süreçte oyun başına 2B dünya |
| physics `kMaxBodies` / `kDefaultBodies` | 4096 / 1024 | dünya başına |
| physics `kMaxStepSeconds` | 0.25 | adım kesme |
| physics `kMaxCollisionSteps` | 4 | çarpışma adımları |
| replica `kMaxKeySize` | 200 | bir anahtarın baytı |
| replica `kMaxValueSize` | 16 KiB | bir değerin baytı |
| replica `kMaxKeys` | 10000 | anahtar sayısı |
| replica `kMaxBytes` | 2 MiB | toplam |
| replica `kKeptRemovals` | 512 | bir silmenin hatırlandığı değişiklik sayısı |
| replica `kMaxRemovals` / `kMaxRemovedBytes` | 10000 / 1 MiB | aynı anda hatırlanan silmeler |
| history `kMaxIdSize` | 128 | bir id'nin ve bir parça adının baytı |
| paket baytları | 0x81-0x85 istemci, 0x91-0x95 sunucu | replica bölümüne bakın |

## Isıran noktalar

- History canlı veriyi değil, kopyaları tutar. Bir gövde **her tick** `record` ile kaydedilmelidir. `begin` son kareyi kopyalar, bu yüzden kaydedilmeyen bir gövde eski yerinde kalır ve yeni karelerden çıkarmanın tek yolu `forget`'tir (eski kareler onu bilerek tutmaya devam eder).
- İlk `begin`'den önce `record` false döner (`count_ == 0`), Lua bunu "holds 128 bodies at most" hatası olarak bildirir. Odalar başlangıçta `begin` çağırır, bu yüzden bu yalnızca yeni çağıranlar için önemlidir.
- `Body` içinde `first` `uint16_t`, `count` `uint8_t`'dir. `kMaxBodies` ya da `kMaxParts` yeterince yükseltilirse taşarlar.
- `at` yalnızca `same_shapes` true ise karıştırır ve şekiller `record` içinde parça indeksine göre sıralanır. Bir gövde tick'ler arasında parça kümesini değiştirirse karıştırma yerine sıçrar (snap).
- Karıştırma **daha yakın** kareyi izler: yalnızca uzak karede olan bir gövde sonuçta yoktur.
- `part_index` yalnızca ad ekleyebilir; adlar odanın ömrü boyunca asla serbest bırakılmaz ve limit (32) oda başınadır.
- `history_of`, `room_history()`'yi null kontrolü olmadan dereference eder. `open` yalnızca null olmadığında çağrılmalıdır (`vm.cpp` kontrol eder).
- Zaman her zaman `[now - rewind, now]` aralığına sıkıştırılır. Gelecekte bir atış zamanı iddia eden istemci now'a geri çekilir; çok eski bir zaman ileri alınır. Atışlar için her zaman `{player = shooter}` verin; yoksa oyuncu vuruş testinden hariç tutulmaz ve ping limiti uygulanmaz.
- 2B çağrılar (`raycast2d`, `overlap2d`) `circle`/`rect` ile yapılmış şekillerde çalışır, ama 3B bir şekil de `on_plane` ile düzleştirilir. İkisini bir odada karıştırmak çalışır ama nadiren istenir.
- `luaL_errorL` Lua fonksiyonunu bir C++ exception'ıyla geri sararak (unwinding) iptal eder, bu yüzden o anda yaşayan C++ nesnelerinin (`std::string`, `Lookup`, `std::vector<Shape>`) yıkıcıları çalışır, örneğin `record` ve `read_lookup` içinde.
- `RunResult::error` yalnızca oyun sahibi içindir. Oyunculara göndermeyin.
- `Run` referans tutar; string'ler `run`'dan uzun yaşamalıdır.
- `LoopMachine` aynı anda tek bir thread'e aittir. `step`'i iki thread'den birlikte çağırmayın.
- `History::memory` kapasiteleri sayar, bu yüzden bir odanın ömrü boyunca yalnızca büyür.

## Nasıl değiştirilir

1. **History'ye yeni bir şekil tipi eklemek (örneğin yönlü bir kutu).** `history.hpp` içinde `Kind`'a bir değer ekleyin. `history.cpp` içinde `ray_shape`, `normal_of`, `sphere_touches` içine bir dal ve `read_shape` ile `push_shapes` içine bir anahtar ekleyin. `same_shapes` ve `History::at` içindeki karıştırmayı kontrol edin (yalnızca `a`, `b` ve `radius`'u lerp eder; bir dönüş için `Shape` içinde kendi alanı gerekir).
2. **`ansekai.history`'ye yeni bir Lua fonksiyonu eklemek.** `history.cpp` dosyasının ikinci anonim namespace'ine `history_of(state)` kullanan bir `static int` fonksiyonu yazın, girdiyi `read_id`, `read_vector`, `finite` ile doğrulayın. `open` içindeki `functions` dizisine `{"name", function}` ekleyin. Lua tip tanımlarını ya da dokümanları başka yerde güncelleyin (belirsiz: Luau tip taslaklarının nerede durduğu; bu bölümde yoklar).
3. **Bir atışın ne kadar geriye bakabileceğini değiştirmek.** `history.hpp` içinde `kDefaultRewind`, `kKeptSeconds`, `kRewindSlack` ya da `kDefaultDelay` değerini düzenleyin. `kKeptSeconds` büyürse bellek de büyür, çünkü `History(rate)` `rate * kKeptSeconds + 1` kare ayırır; ayrıca `maxRewind`'ı `kKeptSeconds`'a sıkıştıran `read_lookup`'ı da gözden geçirin.
4. **Bir room link'e yeni bir yetenek vermek.** `vm.hpp` içindeki `RoomLink`'e zararsız bir varsayılanı olan bir sanal fonksiyon ekleyin, `rooms/rooms.cpp` içindeki oda sınıfında override edin, sonra `vm.cpp`'nin `ansekai.room`'u kuran kısmında bir Lua fonksiyonu olarak açın. `rooms/routes.cpp` içindeki `Draft` sınıfının varsayılan üzerinden çalışmaya devam etmesini sağlayın.
5. **Oda protokolüne yeni bir paket tipi eklemek.** `replica.hpp` içine bayt sabitini ekleyin (istemci 0x8x, sunucu 0x9x), paketlerin okunduğu `rooms.cpp` içinde ve tiplerin kontrol edildiği `webtransport/server.cpp` içinde işleyin.
