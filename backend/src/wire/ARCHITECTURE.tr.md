# ARCHITECTURE: wire

Fonksiyon fonksiyon ayrıntılar: [part-1.md](../../../guide/tr/backend-wire/part-1.md). Dizin: [README.md](../../../guide/tr/backend-wire/README.md).

## Amaç

Ansekai bir oyun backend'idir. **Oda**, ortak durumu olan canlı bir maçtır; **plugin**, oda için çalışan bir Luau betiğidir. **Wire** biçimi, odaların oyun istemcileriyle JSON yerine kullandığı küçük ikili biçimdir. Bu modül (`backend/include/ansekai/wire/wire.hpp`, `backend/src/wire/wire.cpp`, ad alanı `ansekai::wire`) sadece onu kodlar ve çözer.

## Parçalar ve nasıl konuşurlar

```
 Writer  (bayt üretir)                Reader  (baytları ayırır, sınır kontrollü)
   |  düşük seviye: byte varint f32 f64 text   |  byte varint f32 f64 text
   |  tag'li: nil boolean number integer       |  json  (bayt -> nlohmann::json)
   |    string vector list map json            |  skip  (bir değerin sonunu bulur)
   |  raw (hazır baytı ekler)                  |  done offset
   '-- take / bytes                            '-- yardımcılar: unzigzag utf8
 yardımcı: zigzag
 serbest fonksiyon: to_json(bytes) = Reader::json veya null
```

`Writer::json`, `number`, `integer`, `string`, `list`, `map`, `text` fonksiyonlarını özyinelemeli çağırır. `Reader::json` ve `Reader::skip`, `varint`, `f32`, `f64`, `text` ve kendilerini çağırır.

`{"hp": 10}` örneği:

```
07  Map       01  bir girdi
02 68 70      anahtar "hp" (uzunluk, bayt, tag yok)
03 14         Int, zigzag(10) = 20
```

## Ana veri akışları

```
Gönderme: Lua/JSON değeri -> Writer::json / number / vector ... -> Writer::take -> string -> istemci
Alma:     istemci baytı -> Reader(bayt) -> byte (tür) -> varint (id) -> text (type) -> json (data)
                            herhangi biri false => çağıran paketi atar
Replica:  oda durumunda tutulan değer baytı -> Writer::raw ile pakete (yeniden kodlama yok)
          durum değişikliği baytı -> to_json -> oda koduna JSON
```

Çağıranlar: `backend/src/rooms/rooms.cpp`, `backend/src/rooms/sync.cpp`, `backend/src/plugins/replica.cpp`; mail modülü yalnızca `utf8` kullanır. Paket türü baytları (`kCall`, `kReply`, `kEvent`) burada değil, `backend/include/ansekai/plugins/replica.hpp` içindedir.

## Durum ve nerede yaşar

Yok. `Writer` bir `std::string` (`out_`) tutar. `Reader` bir `std::string_view` ve bir offset tutar, yani tampon Reader'dan uzun yaşamalıdır. Veritabanına veya dosyaya hiçbir şey yazılmaz. Sabitler: `kMaxDepth` (başlık), `kMaxWhole`, `kMaxCount` (cpp).

## Thread'ler ve kilitler

Kilit yok, thread yok, global yok. Bir `Writer` veya `Reader` aynı anda tek çağırana göredir; görülen çağıranlar onları yerel oluşturur (unclear: herhangi bir çağıranın birini thread'ler arası paylaşıp paylaşmadığı).

## Nasıl bozulur ve nasıl toparlanır

- Okumalar şu durumlarda `false` döner: girdi kısa, tag geçersiz, varint 10 bayttan uzun, sayı `kMaxCount` üstünde, iç içelik `kMaxDepth` üstünde, UTF-8 geçersiz (sadece `json`). `false` sonrası değer ve offset yarım kalır; çağıran paketi atar.
- `to_json` bozuk girdide `null` döner. Gerçek Nil de `null` verir; ayırmak gerekiyorsa `Reader::json` kullanın.
- Toparlanacak durum yok. Bozuk paket sadece kendini etkiler.
- Writer bellek bitmesi dışında başarısız olamaz. `list`/`map` sayısının yazılan öğelerle eşleştiğini kontrol etmez.

## Güvenlik sınırları

Girdi baytları oyun istemcilerinden gelir, güvenilmezdir. Reader şunları kontrol eder:
- her okumayı kalan boyuta karşı (`text` uzunluğu kalan baytla karşılaştırır, dev bellek ayrılmaz);
- derinlik (32) ve öğe sayısı (1.048.576);
- `json` içinde sıkı UTF-8 (aşırı uzun biçim yok, surrogate yok, U+10FFFF üstü yok), çünkü nlohmann kötü UTF-8'de exception atar;
- NaN ve sonsuz, JSON'da null olur (float ve vektör parçaları için).

Kontrol etmedikleri: toplam paket boyutu (çağıranlar, örn. `replica.cpp` içinde `kMaxValueSize`), sondaki artık baytlar (`done()` kullanın), kanonik olmayan varint, 10. varint baytındaki taşan bitler, `skip` içinde UTF-8.

## Performans sınırları

Girdi boyutuyla doğrusal. 1.000.000 nil'lik paket (yaklaşık 1 MB) bilerek kabul edilir. `Reader::text` bir `std::string`'e kopyalar; `skip` de metni geçici bir değişkene kopyalar. `Writer::json`'da derinlik sınırı yok; derin JSON yazılır ama Reader 32'den sonra reddeder. İşaretsiz JSON tam sayıları double'dan geçer (2^53 üstünde hassasiyet kaybı).

## Nasıl test edilir

- `backend/tests/rooms_test.cpp`: `values_round_trip` ve benzeri kontroller (gidiş-dönüş, NaN'lı vektör, bozuk UTF-8, dev sayılar, bozuk uzunluk, JSON'dan küçük boyut).
- `backend/tests/fuzz/wire_fuzz.cpp`: `LLVMFuzzerTestOneInput`, rastgele baytlar `skip` ve `json` içinden geçer, ayrıca JSON yazılıp geri okunur.

## Nasıl eklenir / değiştirilir

1. **Yeni değer türü**: `wire.hpp` içinde `Tag` değeri ekle; bir `Writer` metodu ekle; `Reader::json` ve `Reader::skip` içine `case` ekle (doğru bayt boyutuyla); `replica.cpp` ve her istemci SDK'sını güncelle (unclear: SDK dosyalarının tam listesi); test ekle, fuzzer'a bak.
2. **Sınır değiştirmek**: `kMaxDepth` (başlık) veya `kMaxCount` (cpp). `replica.cpp` ve fuzzer da `kMaxDepth` kullanır; daha derin istemciler hata almaya başlar.
3. **Yazarken JSON eşlemesini değiştirmek**: `Writer::json` içindeki `switch`'i düzenle; `Reader::json` ve gidiş-dönüş fuzz testiyle uyumlu tut.
4. **Yeni paket**: bu modüle dokunma; `Writer` ile kur, `Reader` ile oku, her `false`'u "paketi at" say.

Tag numarasını veya düzeni değiştirmek her istemci SDK'sını bozar.
