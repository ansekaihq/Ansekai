# backend-kumi — bölüm 1: graph.hpp ve graph.cpp (kaydedilen Kumi grafiği)

## Bu bölüm nedir
Ansekai oyun backend'idir. Kumi onun görsel betik (visual scripting) sistemidir: admin panelinde geliştirici sunucu kodunu, çizgilerle bağlanmış kutular (node) olarak çizer. Bu çizime graph (grafik) denir. Panel grafiği Luau'ya çevirir (sunucunun çalıştırdığı küçük betik dili). Sunucu grafiği hiçbir zaman çalıştırmaz. Yalnızca Luau metnini çalıştırır.

Bu modül çok küçüktür ve yalnızca iki iş yapar. Birincisi, istek gövdesindeki isteğe bağlı `graph` alanını okur ve doğrular. İkincisi, panel bir satır istediğinde saklanan grafik metnini tekrar JSON'a çevirir. Sunucu grafiği kodun "yanında" saklar, böylece panel çizimi daha sonra yeniden açabilir. Sunucu grafiğin içine hiç bakmaz.

Burada kullanılan terimler: plugin, oyun sahibinin yüklediği bir Luau betiğidir. Loop, bir zamanlayıcıyla (tick) çalışan Luau kodudur. Room, kendi koduna (room template) sahip canlı bir maçtır. Bunların her birinin tablosunda bir `graph` sütunu vardır. Panel, admin web arayüzüdür.

## Baştan sona nasıl çalışır
```
panel save/create request (JSON body, may have "graph")
        |
        v
route handler (plugins, loops, rooms) -> kumi::read_graph(body)
        |                                   |
        | valid == false -> 400 "invalid_graph"
        | valid == true  -> SQL uses graph.text, graph.present
        v
database column "graph" (jsonb)

panel opens a row -> route reads the column -> kumi::graph_json(text) -> JSON for the panel
```
Oluşturma (create): handler `read_graph` çağırır, `valid` false ise 400 `invalid_graph` ile reddeder, aksi halde `graph.text` değerini `$n::jsonb` olarak ekler. Grafik yoksa ya da null ise `text` boş olur, bu da SQL NULL demektir.

Kaydetme (update): handler `graph.present` ve `graph.text` değerlerini verir. SQL şudur: `graph = CASE WHEN $3 THEN $4::jsonb ELSE graph END` (parametre numaraları tabloya göre değişir: room template'lerde `$14` ve `$15` kullanılır; `present` bayrağı "true" ya da "false" metni olarak gönderilir). Yani istekte `graph` anahtarı yoksa eski grafik kalır. İstekte `"graph": null` varsa sütun NULL olur (kod yeniden düz Luau olur). İstekte bir nesne varsa sütuna yeni nesne yazılır.

Okuma (read): SELECT `graph::text` ister (sütun metin olarak gelir), sonra handler `graph_json(row column)` çağırır ve sonucu `graph` anahtarının altına koyar (kodda `plugin`, `loop` ya da `item`). Yeni bir sürüm yayımlandığında route, mevcut grafiği `(SELECT graph FROM ...)` ile sürüm tablosuna da kopyalar (`plugin_versions`, `loop_versions`, `room_template_versions`). Sürüm listesi yalnızca grafiğin var olup olmadığını bildirir (`graph IS NOT NULL`). Bu kopyalamayı bu modül değil, route'lar yapar.

## Dosyalar

### `Ansekai/backend/include/ansekai/kumi/graph.hpp` — grafik yardımcılarının bildirimleri
Başlık dosyası `ansekai/db/database.hpp` (`db::Value` için; bu `std::optional<std::string>`'dir, yani null olabilen metin), `nlohmann/json.hpp` ve `<string>` dosyalarını include eder. Her şey `ansekai::kumi` namespace'indedir. Çağıranlar: `src/plugins/routes.cpp`, `src/loops/loops.cpp`, `src/rooms/routes.cpp` (her biri bu başlığı include eder). `src/mcp/mcp.cpp` grafikten yalnızca araç metninde söz eder ve bu fonksiyonları çağırmaz (belirsiz: grafiği nasıl okuduğu bu modülün parçası değil).

#### `kMaxGraphSize`
`inline constexpr std::size_t`, değeri 512 * 1024 bayt (512 KiB). Kabul edilen en büyük grafik boyutudur ve `dump()` ile üretilen sıkıştırılmış (compact) JSON metni üzerinden ölçülür. Yalnızca `read_graph` içinde kullanılır. Neden: bir çizim büyük olabilir, ama bu sınır veritabanı satırının ve isteğin sınırsız büyümesini engeller.

#### `struct GraphField`
`read_graph` fonksiyonunun cevabıdır. Üç alanı vardır.
- `bool present = false`: istek gövdesinde `graph` anahtarı hiç varsa (null olsa bile) true olur. False, "saklanan grafiğe dokunma" demektir.
- `bool valid = true`: grafik yanlışsa (nesne değilse ya da çok büyükse) false olur. Çağıran bu durumda 400 döndürmelidir.
- `db::Value text`: grafiğin sıkıştırılmış JSON metni. "Grafik yok" ya da null için boştur (`std::nullopt`). Doğrudan SQL parametresi olarak geçirilir; orada boş optional NULL olur.

Küçük örnek: `{"source":"..."}` gövdesi present=false, valid=true, text boş verir. `{"graph":null}` gövdesi present=true, valid=true, text boş verir. `{"graph":{"nodes":[]}}` gövdesi present=true, valid=true, text `{"nodes":[]}` verir. `{"graph":[1]}` gövdesi present=true, valid=false verir.

#### `read_graph(const nlohmann::json &body)`
Burada bildirilir, `graph.cpp` içinde tanımlanır. Bir `GraphField` döndürür. cpp girişine bakın.

#### `graph_json(const db::Value &text)`
Burada bildirilir, `graph.cpp` içinde tanımlanır. `nlohmann::json` döndürür. cpp girişine bakın.

### `Ansekai/backend/src/kumi/graph.cpp` — iki fonksiyonun gövdeleri
Dosya düzeyinde `using json = nlohmann::json;` kullanır. Veritabanı, ağ, dosya, kilit (lock) ve thread yoktur. İki fonksiyon da saftır (pure: yalnızca girdilerini okur ve bir sonuç üretir), bu yüzden her thread'den güvenle çağrılabilirler.

#### `ansekai::kumi::read_graph(const json &body)`
Ne yapar: istek gövdesinde `graph` anahtarını arar.
Adımlar, sırasıyla:
1. Varsayılan bir `GraphField` oluşturur (present false, valid true, text boş).
2. `body.find("graph")`. Yoksa varsayılanı döndürür. Bu, "saklananı koru" demektir.
3. `present = true` yapar.
4. Değer JSON null ise hemen döner. text boş kalır, bu yüzden sütun temizlenir (kaydetmede) ya da NULL bırakılır (oluşturmada).
5. Aksi halde değeri `dump()` ile sıkıştırılmış metne çevirir. `valid` yalnızca değer `is_object()` ise ve metin en fazla `kMaxGraphSize` bayt ise true olur. Metni `field.text` içine taşır.
Not: `valid` false olsa bile `text` doldurulur, ama çağıranlar bu durumda onu kullanmamalıdır; 400 `invalid_graph` döndürürler.
Parametreler: ayrıştırılmış JSON olarak istek gövdesinin tamamı. Dönüş: `GraphField`.
Çağıranlar (hepsi `valid` değerini kontrol eder, sonra `present` ve `text` kullanır):
- `src/plugins/routes.cpp`: plugin oluşturma ve plugin kaydetme (`read_graph(body)`, `read_graph(call.body)`).
- `src/loops/loops.cpp`: loop oluşturma ve loop kaydetme.
- `src/rooms/routes.cpp`: iki yer, room template oluşturma ve kaydetme (ikisi de `call.body` ile).
Sınır durumlar: JSON nesnesi olmayan bir gövde burada korunmaz (nesne olmayan bir değerde `find`, `end()` döndürür, yani "grafik yok" gibi davranılır). Boyut, `dump()` sonrasında kontrol edilir; yani kontrol yapıldığında değerin tamamı zaten ayrıştırılmış ve bellekte durur. Gövde boyutu sınırı daha önce HTTP katmanında uygulanmalıdır (belirsiz: tam gövde sınırı bu modülde yok). Dizi, metin ve sayılar geçersiz diye reddedilir. Nesnenin içeriği hiçbir zaman kontrol edilmez.

#### `ansekai::kumi::graph_json(const db::Value &text)`
Ne yapar: bir satırın saklanan metnini panel için JSON'a çevirir.
- `text` bir değer taşıyorsa: `json::parse(*text, nullptr, false)`. Üçüncü argüman olan `false`, "bozuk JSON'da exception fırlatma" demektir. Bozuk metin, exception yerine "discarded" (atılmış) bir JSON değeri verir.
- `text` boşsa (veritabanında NULL): `json(nullptr)` döndürür, böylece panel `"graph": null` görür ve kodu düz Luau sayar.
Çağıranlar: `src/plugins/routes.cpp` içindeki plugin okuma, `src/loops/loops.cpp` içindeki loop okuma, `src/rooms/routes.cpp` içindeki room template okuma. Her biri ilk sonuç satırının graph sütununu verir.
Sınır durum: ayrıştırma hataları fırlatılmadığı için, bozuk saklanmış bir grafik discarded bir değer döndürür (belirsiz: çağıran bunu dump ettiğinde değerin metne nasıl çevrildiği; nlohmann discarded bir değeri `<discarded>` metni olarak dump eder). `read_graph` yalnızca `dump()` çıktısını sakladığı ve Postgres jsonb onu yeniden serileştirdiği için, bunun pratikte olmaması gerekir.

## Ayarlar, sabitler ve sınırlar
| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxGraphSize` | 512 * 1024 bayt | Oluşturma ya da kaydetmede kabul edilen en büyük grafik (sıkıştırılmış JSON metni) |
| error `invalid_graph` | HTTP 400 | `valid` false olduğunda çağıranlar tarafından gönderilir (nesne değil ya da sınırı aşıyor) |

## Dikkat edilecek tuzaklar
- `present` ve `text` iki farklı şeydir. Yok bırakmak = eski grafiği koru; `null` = temizle. Çağıranlar `present` değerini SQL'e geçirmelidir (`CASE WHEN $3` hilesi); yoksa grafiksiz bir kaydetme grafiği siler.
- `text` kullanmadan önce her zaman `valid` değerini kontrol edin.
- Grafik bir JSON nesnesi olmalıdır. Dizi ya da metin reddedilir.
- Sunucu, grafiğin Luau kaynağıyla uyumlu olup olmadığını kontrol etmez. İkisi birbirinden ayrışabilir; ikisini birlikte göndermek panelin sorumluluğundadır.
- Boyut sınırı, özgün istek baytlarını değil, sıkıştırılmış dump'ı sayar (istekteki boşluklar sayılmaz).
- Graph sütunu `jsonb` olduğu için Postgres anahtarların sırasını değiştirebilir ve yinelenen anahtarları silebilir. Panel anahtar sırasına bağlı olmamalıdır.
- Yalnızca koda ihtiyacınız varsa grafiği okumayın: grafik büyüktür. (MCP okuma aracı, `withGraph` true olmadıkça grafiği dışarıda bırakır.)

## Nasıl değiştirilir
1. Boyut sınırını değiştirmek için: `include/ansekai/kumi/graph.hpp` içindeki `kMaxGraphSize` değerini düzenleyin. Hiçbir çağıranın değişmesi gerekmez. HTTP katmanındaki istek gövdesi sınırının bundan küçük olmadığını kontrol edin.
2. Grafiği daha derin kontrol etmek için (örneğin bir `version` anahtarı): kontrolü `src/kumi/graph.cpp` içindeki `read_graph` fonksiyonuna ekleyin ve `field.valid` içine katın. Tüm çağıranlar değişiklik olmadan bunu alır.
3. Yeni bir kod türüne (graph sütunlu yeni bir tablo) grafik vermek için: yeni bir migration ile `graph jsonb` sütunu ekleyin (eski bir migration'ı asla düzenlemeyin), oluşturma ve kaydetme route'larında `ansekai::kumi::read_graph(body)` çağırın, geçerli değilse 400 `invalid_graph` döndürün, eklemede `$n::jsonb`, güncellemede `CASE WHEN` desenini kullanın ve okurken `graph_json(row[column])` kullanın.
4. Bozuk saklanmış grafiği kesin bir hata yapmak için: `graph_json` içindeki `json::parse(*text, nullptr, false)` çağrısını fırlatacak şekilde değiştirin ve çağıranların bunu yakalamasını sağlayın.
