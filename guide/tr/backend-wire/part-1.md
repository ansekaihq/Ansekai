# backend-wire — bölüm 1: oda ikili biçimi (wire.hpp, wire.cpp)

## Bu bölüm nedir

Ansekai bir oyun backend'idir. Oyuncular bir **odaya** (paylaşılan durumu olan canlı bir maç) katılır. **Plugin**, bir oda için sunucuda çalışan bir Luau betiğidir. Odalar ve oyun istemcileri birbirine mesaj gönderir. Mesajlar JSON metni olabilir, ama JSON büyüktür. Bu yüzden küçük bir **ikili biçim** (binary format) de vardır; buna **wire** biçimi denir. Bu bölüm, bu ikili biçimi yazan ve okuyan koddur.

Biçim kendi kendini tanımlar: her değer bir baytla başlar, buna **tag** denir ve arkasından ne tür bir değerin geldiğini söyler (hiçbir şey, bool, tamsayı, kayan nokta, metin, liste, harita ya da 3B vektör). Tam sayılar **varint** olarak saklanır (küçük sayılar az bayt kullanır). Bir vektör (x, y, z) tag dışında 12 bayt yük (payload) tutar; JSON'daki `{"x":1.5,"y":2,"z":3}` ifadesinden çok daha küçüktür.

İşi iki sınıf yapar. `Writer` bayt üretir. `Reader` baytları ayrıştırır ve onlara asla güvenmez: baytlar bir oyun istemcisinden gelir, bu yüzden her okuma sınır kontrolüyle yapılır ve bayt bozuksa `false` döner. Serbest fonksiyon `to_json` baytları bir JSON değerine çevirir. Kod `ansekai::wire` ad alanındadır. Durumu (state) ve thread'i yoktur; her Writer ya da Reader aynı anda tek bir çağıran tarafından kullanılır (belirsiz: bir çağıranın bunları thread'ler arasında paylaşıp paylaşmadığı; görülen çağıranlar bunları yerel olarak oluşturuyor).

## Baştan sona nasıl çalışır

Gönderme (sunucudan istemciye):

```
Lua value / JSON value
        |
   Writer::json / number / string / vector / list / map ...
        |
   std::string of bytes  (Writer::take)
        |
   sent to the client (room code, replica code)
```

Alma (istemciden sunucuya):

```
bytes from client
   |
Reader(bytes)  -- byte() reads the "kind" (call, ...)
   |-- varint(id), text(type)       (header fields, no tag)
   |-- json(data)                   (a tagged value -> nlohmann::json)
   '-- any false = broken packet, caller drops it
```

Çağıranlar (grep ile kontrol edildi):
- `backend/src/rooms/rooms.cpp`: `event_bytes` bir olay yazar (kind baytı, ad, JSON verisi); çağrı işleyicileri `kCall` paketlerini okur (`Reader`: byte, varint id, text type, json data) ve `kReply` paketlerini yazar; `read_move` bir hamleyi `varint` ve `f64` ile okur.
- `backend/src/rooms/sync.cpp`: senkron paketlerini `Writer` ile kurar (`varint`, `f32`, `raw`, `take`).
- `backend/src/plugins/replica.cpp`: çoğaltılan (replicated) oda durumu. Lua değerlerini `nil/boolean/number/string/vector/list/map/text` ile yazar, `Reader` ile geri okur, sınır olarak `kMaxDepth` kullanır ve durum değişiklikleri için `to_json` çağırır. Kind baytları (`kCall` 0x81, `kReply` 0x91, `kEvent` 0x92) burada tanımlı değildir: `backend/include/ansekai/plugins/replica.hpp` dosyasında, `ansekai::plugins::replica` ad alanında yaşarlar.
- Testler: `backend/tests/rooms_test.cpp` (gidiş-dönüş ve bozuk girdi) ve `backend/tests/fuzz/wire_fuzz.cpp` (fuzzer: rastgele baytlar `skip` ve `json` üzerinden geçer, ayrıca JSON yazılıp geri okunur).

Küçük bir örnek. `{"hp": 10}` JSON'unu yazmak:

```
07        Tag::Map
01        one entry
02 68 70  key "hp": length 2, then 'h' and 'p'
03 14     Tag::Int, zigzag(10) = 20 = 0x14
```
Yani baytlar `07 01 02 'h' 'p' 03 14` olur. Anahtarın tag'i olmadığına dikkat edin; yalnızca bir varint uzunluk ve baytları vardır.

## Dosyalar

### `backend/include/ansekai/wire/wire.hpp` — genel arayüz

Başlık dosyası tag enum'unu, derinlik sınırını, `Writer` ve `Reader` sınıflarını, `to_json` ve `utf8`'i bildirir. `nlohmann/json.hpp` (imzalar `nlohmann::json` kullandığı için gerekli), `<cstdint>`, `<string>` ve `<string_view>` dosyalarını include eder. En üstteki yorum fikri anlatır: JSON'dan küçük, bir vektör on iki bayt, bir değer kendi tag'iyle başlar, tam sayılar varint'tir, metin ve listeler uzunluklarıyla başlar.

#### `enum class Tag : uint8_t`
Bir değerin tek baytlık türü. Değerler:
- `Nil = 0`: yük yok (null).
- `False = 1`, `True = 2`: yük yok.
- `Int = 3`: zigzag varint (işaretli tamsayı).
- `Float = 4`: 8 bayt, little endian (bir double).
- `Text = 5`: varint uzunluk, sonra UTF-8 baytları.
- `List = 6`: varint sayı, sonra o kadar etiketli (tagged) değer.
- `Map = 7`: varint sayı, sonra her kayıt için bir anahtar (varint uzunluk ve bayt, tag YOK) ve etiketli bir değer.
- `Vector = 8`: üç adet 4 baytlık float, little endian (x, y, z).
Writer tarafından (tag baytını koymak için) ve Reader tarafından (üzerinde switch yapmak için) kullanılır. `replica.cpp` de değerleri Lua'ya okurken `Tag`'i doğrudan kullanır. 0..8 dışındaki bir tag baytı okuyucu için "bozuk"tur.

#### `inline constexpr int kMaxDepth = 32`
Listelerin/haritaların en fazla ne kadar iç içe olabileceği. Derinlik bunu aşarsa `Reader::json` ve `Reader::skip` başarısız olur. Neden: kötü niyetli bir istemci binlerce iç içe liste göndererek stack'i patlatabilir. `replica.cpp` aynı sabiti Lua tablo derinliğini sınırlamak için kullanır, fuzzer ise çok derin girdileri atlamak için kullanır.

#### `class Writer`
Bayt dizisini özel (private) üye `out_` içinde kurar. İki grup metot vardır: düşük seviyeli (tag yok) ve etiketli (tam bir değer).

Düşük seviyeli, tag yok:
- `void byte(uint8_t)`: bir bayt ekler.
- `void varint(uint64_t)`: işaretsiz bir varint ekler.
- `void f32(float)`, `void f64(double)`: bir float/double ekler, little endian.
- `void text(std::string_view)`: bir varint uzunluk ve baytları ekler. Tag yok. Harita anahtarları ve olay adı gibi başlık alanları için kullanılır.

Etiketli değerler:
- `void nil()`, `void boolean(bool)`, `void number(double)`, `void integer(int64_t)`, `void string(std::string_view)`, `void vector(float, float, float)`, `void list(std::size_t count)`, `void map(std::size_t count)`, `void json(const nlohmann::json&)`.
- `list` ve `map` yalnızca tag'i ve sayıyı yazar. Çağıran bundan sonra tam olarak o kadar değer yazmalıdır (harita için: anahtar `text` ile, sonra değer). Bunu hiçbir şey kontrol etmez: yanlış sayı yazarsanız okuyucu başarısız olur ya da yanlış okur.

`void raw(std::string_view)`: önceden yazılmış baytları ekler, örneğin bir odanın durumunda tutulan bir değer. Hiçbir şey kontrol edilmez; çağıran eksiksiz ve geçerli bir değer vermelidir.

`const std::string &bytes() const`: şimdiye kadarki baytlara bakar (bir referanstır, sonraki yazma ya da `take` işlemine kadar geçerlidir). `replica.cpp` bunu boyutu `kMaxValueSize` ile karşılaştırmak için kullanır.

`std::string take()`: baytları dışarı taşır (move). Sonrasında Writer boş kalır (moved-from).

#### `class Reader`
Bir `std::string_view` üzerinden okur (kopyalamaz, bu yüzden baytlar Reader yaşadığı sürece canlı kalmalıdır). `offset_` değerini tutar; bu, okunmamış sonraki baytın konumudur. Kurucu: `explicit Reader(std::string_view)`.

Her okuma metodu `bool` döner: başarıda `true`, yeterli bayt yoksa ya da veri geçersizse `false`. Bir `false` sonrasında offset ilerlemiş olabilir (kısmen okunmuş), bu yüzden çağıranlar paketin tamamını atar.
- `bool byte(uint8_t&)`, `bool varint(uint64_t&)`, `bool f32(float&)`, `bool f64(double&)`, `bool text(std::string&)`: Writer'ın düşük seviyeli metotlarının karşılıkları.
- `bool json(nlohmann::json&, int depth = 0)`: etiketli bir değeri JSON olarak okur. Bir vektör `{"x","y","z"}` olur. `depth` özyineleme (recursion) içindir; çağıranlar varsayılanı bırakır.
- `bool skip(std::string_view &bytes, int depth = 0)`: etiketli bir değerin üzerinden atlar ve tam baytlarını `bytes` içinde geri verir. Bir değeri çözmeden kesip çıkarmak için tasarlanmıştır. (belirsiz: bu modülün dışında `backend/src` ya da `backend/include` içinde hiçbir çağıranı yok; yalnızca `wire_fuzz.cpp` fuzzer'ı çağırıyor.)
- `bool done() const`: her bayt okunduysa true. Çağıranlar, sonda artık bayt kalan paketleri reddetmek için kullanır. `rooms_test.cpp` ve `wire_fuzz.cpp` testleri kullanır; `backend/src` içinde `.done()` çağrısı bulunmadı, yani üretim kodu sondaki baytları bununla reddetmiyor.
- `std::size_t offset() const`: şimdiye kadar tüketilen bayt sayısı.

#### `nlohmann::json to_json(std::string_view bytes)`
Burada bildirilir, .cpp dosyasında tanımlanır. Baytlardaki bir değeri JSON olarak verir; bozuksa `null` döner.

### `backend/src/wire/wire.cpp` — gerçekleştirme

Yardımcıları (zigzag, UTF-8 kontrolü), tüm Writer ve Reader metotlarını ve `to_json`'ı içerir. `Reader`, `Tag`, `Writer` için `using` satırları ekler.

#### `constexpr double kMaxWhole = 9007199254740992.0`
2^53. Bunun üstünde bir double artık her tam sayıyı birebir tutamaz, bu yüzden `Writer::number` daha büyük sayıları tamsayıya çevirmez.

#### `constexpr std::size_t kMaxCount = 1 << 20`
Bir liste ya da haritada en fazla 1.048.576 öğe. Daha büyük bir sayı bozuk paket sayılır. Neden: sayı istemciden gelir ve sınır olmasa minik bir paket devasa bir döngü isteyebilirdi.

#### `uint64_t zigzag(int64_t)` (anonim ad alanı)
İşaretliyi işaretsize eşler, böylece küçük negatifler küçük kalır: 0->0, -1->1, 1->2, -2->3. Formül: bir bit sola kaydır, işaretin yayılmış haliyle (`value >> 63`) XOR'la. Bu olmasa -1 varint olarak 10 bayt tutardı.

#### `int64_t unzigzag(uint64_t)`
Tersi: `(value >> 1) ^ -(value & 1)`.

#### `bool ansekai::wire::utf8(std::string_view)` (herkese açık)
Katı UTF-8 kontrolü. Neden: nlohmann, kötü UTF-8 ile JSON yazarken exception fırlatır, bu yüzden kötü metin bir json değerine asla girmemelidir. Uzunluğu ilk bayttan çıkarır (1 ile 4; başıboş bir 0x80 baytı ya da 0xF8+ gibi diğer başlangıçlar boyut 0 = false verir), yeterli bayt olup olmadığına bakar, sonraki her baytın `10xxxxxx` biçiminde olduğunu kontrol eder, sonra kod noktasını (code point) kontrol eder: gereğinden uzun kodlama (overlong; o uzunluk için asgariden küçük) yok, U+10FFFF üstü yok, vekil (surrogate) yok (U+D800 ile U+DFFF arası). Boş metin için true döner. `Reader::json` tarafından Text değerleri ve harita anahtarları için, mail modülünün `greeting_name` fonksiyonu tarafından bir ad için çağrılır.

#### `Writer::byte`
Bir char'ı `push_back` yapar.

#### `Writer::varint`
Klasik LEB128: değer 0x80 ya da daha büyük olduğu sürece düşük 7 biti, yüksek bit kurulu olarak yaz, 7 kaydır; sonra son baytı yaz. 64 bitlik bir değer için en fazla 10 bayt. Örnek: 300 -> `AC 02`.

#### `Writer::f32` / `Writer::f64`
Float'ı `std::bit_cast` ile tamsayıya çevirir ve baytları en düşük önce olacak şekilde yazar (little endian); her makinede aynıdır. NaN ve sonsuz olduğu gibi yazılır; okuyucu bunları JSON'da null yapar (aşağıya bakın).

#### `Writer::text`
`value.size()` değerinin varint'i, ardından baytlar eklenir. UTF-8'i kontrol etmez.

#### `Writer::nil`, `Writer::boolean`
Yalnızca tag baytını yazar (`Nil` ya da `True`/`False`).

#### `Writer::number(double)`
Lua sayıları double'dır, bu yüzden en küçük biçimi seçer. Değer sonluysa, kesri yoksa (`trunc(value) == value`), büyüklüğü en fazla 2^53 ise ve negatif sıfır değilse `integer` çağırır. Aksi halde `Tag::Float` ve `f64` yazar. Yani NaN ve sonsuz Float olarak gider. Negatif sıfır, işareti kaybolmasın diye Float olarak korunur. Örnek: `3.0` -> `03 06`; `3.5` -> `04` + 8 bayt.

#### `Writer::integer(int64_t)`
Tag `Int`, ardından zigzag değerinin varint'i.

#### `Writer::string`
Tag `Text`, ardından `text(value)`.

#### `Writer::vector`
Tag `Vector`, ardından üç `f32`.

#### `Writer::list`, `Writer::map`
Tag, ardından bir varint sayı. Tam olarak `count` öğe yazılmasıyla ilgili yukarıdaki uyarıya bakın.

#### `Writer::json(const nlohmann::json&)`
Özyinelemelidir. Eşleme: boolean -> `boolean`; işaretli tamsayı -> `integer`; işaretsiz tamsayı -> double değerinin `number`'ı (yani 2^53 üstündeki değerler hassasiyet kaybeder ve float olur); float -> `number` (yani `2.0` bir Int olur); string -> `string`; dizi (array) -> `list` + her öğe; nesne (object) -> `map` + her anahtar için `text(key)` sonra değer; geri kalan her şey (null, binary, discarded) -> `nil`. Yazma tarafında derinlik sınırı yoktur: çok derin bir JSON sorunsuz yazılır ama Reader onu `kMaxDepth` üstünde reddeder (fuzzer bu yüzden `depth_of` değerini `kMaxDepth` ile karşılaştırır). Nesne sırası nlohmann'ın `items()` sırasını izler; varsayılan json türü için bu, anahtara göre sıralıdır.

#### `Writer::raw`
Baytları değiştirmeden ekler.

#### `Reader::byte`
`offset_` sonu geçtiyse false döner; değilse bir bayt okur ve ilerler.

#### `Reader::varint`
En fazla 10 grup okur (kaydırma 0,7,...,63). Her grup düşük 7 biti kendi kaydırmasında ekler. Yüksek bit temiz olduğunda true ile durur. 10 baytın hepsinde yüksek bit kuruluysa false döner (çok uzun). Not: 10. bayt 64 biti aşan bitler taşıyabilir; bunlar sessizce kaybolur (kod bunları reddetmez). Kanonik olmayan kodlamalar (fazladan sıfır grupları) kabul edilir.

#### `Reader::f32` / `Reader::f64`
4 (ya da 8) baytın kaldığını kontrol eder (`data_.size() - offset_`), little endian olarak birleştirir, float/double'a `bit_cast` yapar. NaN dahil her bit deseni kabul edilir.

#### `Reader::text(std::string&)`
Varint uzunluğu okur. Okuma başarısız olursa ya da uzunluk kalan baytlardan büyükse başarısız olur (bu kontrol devasa bir bellek ayırmayı ve taşmayı önler). Sonra baytları `value` içine kopyalar (`assign`) ve ilerler. UTF-8'i kontrol etmez (böylece `Reader::skip` onu rahatça kullanabilir); `json` bunu sonradan kontrol eder.

#### `Reader::json(nlohmann::json&, int depth)`
`depth > kMaxDepth` ise ya da hiç bayt kalmadıysa başarısız olur. Tag'i okur ve switch yapar:
- `Nil` -> null; `False`/`True` -> bool.
- `Int` -> varint sonra `unzigzag` -> işaretli tamsayı.
- `Float` -> f64; sonlu değilse değer null olur (JSON, NaN/sonsuzu tutamaz ve oda kodu bunları asla görmemelidir).
- `Text` -> text ve `utf8` geçmek zorundadır, yoksa false.
- `List` -> sayı (<= `kMaxCount` olmalı), boş bir dizi, sonra `depth + 1` ile okunan o kadar değer.
- `Map` -> sayı için aynısı, sonra her kayıt için bir anahtar (`text` ve `utf8`) ve bir değer. Tekrarlanan bir anahtar öncekini ezer (`value[key] = ...`). JSON nesneleri sıralı olduğu için çıktı sırası wire sırasını izlemez.
- `Vector` -> üç f32 -> `{"x","y","z"}` nesnesi; sonlu olmayan her parça null olur.
- Enum'da olmayan bir tag değeri switch'ten düşer ve false döner.
Uç durum: liste döngüsü her seferinde bir öğe okur, bu yüzden "1.000.000 öğe" diyen ama az bayt taşıyan bir paket, baytlar bitince hızla başarısız olur. Çok sayıda minik öğeli bir paket (1.000.000 nil = 1 MB) tasarım gereği kabul edilir. false durumunda `value` yarım dolu olabilir; çağıranlar onu kullanmamalıdır.

#### `Reader::skip(std::string_view &bytes, int depth)`
`json` gibidir ama hiçbir şey kurmaz. `start` değerini hatırlar, bir değeri yürür (aynı derinlik sınırı, aynı `kMaxCount`) ve sonra `bytes` değerini `start` ile yeni offset arasındaki dilime ayarlar; sonuç false olsa bile (yani başarısızlıkta `bytes` kısmi dilimi tutar; kullanmayın). Boyutlar: Nil/False/True yük yok; Int bir varint; Float 8 bayt ister; Text, `text` kullanır (geçici bir string'e kopya ayırır, biraz savurgan); Vector 12 ister; List: sayı, sonra her biri için `skip`; Map: sayı, sonra her kayıt için `text` (anahtar) ve `skip`. Bilinmeyen tag -> false. `json`'dan önemli fark: `skip` UTF-8'i KONTROL ETMEZ. Yani `skip`'in kabul ettiği bir değer `json` tarafından sonradan reddedilebilir.

#### `ansekai::wire::to_json(std::string_view)`
Bir Reader oluşturur, `json` çağırır; başarıda değeri döner, yoksa JSON null. `done()` kontrol etmez, bu yüzden ilk değerden sonraki artık baytlar yok sayılır. Gerçek bir `Nil` de null verdiği için, yalnızca bu fonksiyonla "bozuk" ile "nil" arasındaki farkı anlayamazsınız. `replica.cpp` tarafından durum değişiklikleri için ve testlerde kullanılır.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxDepth` | 32 | Okurken listelerin/haritaların en fazla iç içeliği (replica tarafından Lua tabloları için de kullanılır) |
| `kMaxCount` | 1 << 20 (1.048.576) | Bir liste ya da haritadaki en fazla öğe |
| `kMaxWhole` | 2^53 = 9007199254740992.0 | `number`'ın Int olarak yazdığı en büyük büyüklük |
| `Tag::Nil` .. `Tag::Vector` | 0 .. 8 | Wire üzerindeki değer türleri |
| Varint uzunluğu | en fazla 10 bayt | Daha uzunu reddedilir |
| Vector yükü | 12 bayt | 3 x float32 little endian |
| Float yükü | 8 bayt | float64 little endian |

Burada toplam paket boyutuna sınır yoktur; boyutları çağıranlar kontrol eder (örneğin `replica.cpp`, `kMaxValueSize` ile).

## Isıran noktalar

- `Writer::list`/`map` metoduna, yazdığınız öğe sayısından farklı bir sayı asla vermeyin. Yazma tarafında bunu hiçbir şey yakalamaz.
- `Reader::skip` UTF-8'i kontrol etmez, `Reader::json` eder. `skip` ile saklanan bir değer sonradan `to_json` içinde yine de başarısız olabilir.
- `to_json`, hem gerçek bir Nil hem de bozuk baytlar için null döner. İkisini ayırmanız gerekiyorsa `Reader::json` kullanın ve bool'una bakın.
- `to_json` ve `Reader::json`, girdinin bitmesini şart koşmaz. Sondaki artık bayt hata sayılacaksa `Reader::done()` kullanın.
- NaN/sonsuz, düz float'lar için wire üzerinde korunur ama JSON'da null olur. NaN içeren vektörler `{"x":null,...}` olur.
- Tam sayı değerli double'lar Int olur, yani geri okunan `2.0`, `2` tamsayısıdır; 2^53 üstündeki bir double ise Float kalır. Negatif sıfır Float kalır.
- İşaretsiz JSON tamsayıları double'dan geçer: 2^53 üstündeki değerler yuvarlanır.
- Wire harita anahtarları JSON'dan çıkarken sıralanır, girerken tekilleştirilir; anahtar sırasına güvenmeyin.
- `Reader` bir görünüm (view) tutar, kopya değil: tamponu canlı tutun.
- `Writer::take()` writer'ı boşaltır; ondan sonra `bytes()` çağırmak boş string verir.
- Derinlik sınırı yalnızca okuma anında kontrol edilir. 32 seviyeden derin JSON yazmak, hiçbir sunucunun okumayacağı bir paket üretir.
- Bir tag numarasını ya da düzeni değiştirmek, bu biçimi konuşan her istemci SDK'sını bozar (SDK'lar bu modülün dışındadır; (belirsiz: SDK dosyalarının tam listesi)).

## Nasıl değiştirilir

1. **Yeni bir değer türü eklemek (örneğin bir quaternion).** `wire.hpp` içinde `Tag`'e bir yorumla `Quaternion = 9` ekleyin. Bir `Writer` metodu ekleyin (önce tag'i, sonra float'ları yazın). `wire.cpp` içinde `Reader::json` için bir `case` ekleyin (JSON şeklini seçin, sonlu olmayan parçaları null yapın) ve `Reader::skip` için doğru bayt boyutuyla bir `case` ekleyin, yoksa atlayıcı "bozuk" der. `replica.cpp` dosyasını güncelleyin (`push_value` tag'leri kendisi okur, ayrıca Lua'dan bayta kod) ve her istemci SDK'sını güncelleyin. `backend/tests/rooms_test.cpp` içine testler ekleyin ve `backend/tests/fuzz/wire_fuzz.cpp` içindeki fuzzer'ın hâlâ uyuştuğunu kontrol edin.
2. **Bir sınırı değiştirmek.** `wire.cpp` içinde `kMaxCount` ya da `wire.hpp` içinde `kMaxDepth` değerini düzenleyin. `replica.cpp` ve fuzzer'ın da `kMaxDepth` kullandığını ve daha derin iç içe geçen istemcilerin başarısız olmaya başlayacağını unutmayın.
3. **Writer tarafında yeni bir JSON eşlemesi yazmak.** `Writer::json` içindeki `switch`'i düzenleyin; okuyucunun `json`'ı ve gidiş-dönüş fuzz testi (`wire_fuzz.cpp`) ile uyumlu tutun.
4. **Biçimi kullanan yeni bir paket eklemek.** Bu modüle dokunmazsınız: onu bir `Writer` ile kurun (kind baytı sabiti `plugins/replica.hpp` içinden (`ansekai::plugins::replica`), başlık alanları `varint`/`text` ile, yük `json` ile) ve bir `Reader` ile ayrıştırın; `rooms.cpp`'nin `kCall` için yaptığı gibi her `false` değerini "paketi at" olarak ele alın.
