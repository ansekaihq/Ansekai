# Kumi modülü: mimari

Kumi, Ansekai'nin görsel betik sistemidir. Panel (admin web arayüzü) sunucu kodunu node'lar halinde çizer, buna "graph" denir, sonra Luau'ya çevirir. Sunucu yalnızca Luau'yu çalıştırır. Bu modül (`backend/src/kumi/graph.cpp`, başlık `backend/include/ansekai/kumi/graph.hpp`) sadece isteklerdeki graph'ı kontrol eder ve satırlardan geri okur. Ayrıntılı girdiler: [guide/tr/backend-kumi/part-1.md](../../../guide/tr/backend-kumi/part-1.md).

## Parçalar ve birbirleriyle konuşması
```
 panel --JSON--> route handler (plugins / loops / rooms)
                    |-- read_graph(body) --> GraphField {present, valid, text}
                    |-- text/present ile SQL --> veritabanı (graph jsonb)
                    |-- SELECT graph::text --> graph_json(text) --> JSON --> panel
```
Parçalar: `kMaxGraphSize` (sınır), `GraphField` (sonuç), `read_graph` (girdiyi kontrol), `graph_json` (çıktıyı çevirme). Çağıranlar `src/plugins/routes.cpp`, `src/loops/loops.cpp`, `src/rooms/routes.cpp`. Başka çağıran yok. (`src/mcp/mcp.cpp` graph'ı araç metninde anar ama bu fonksiyonları çağırmaz; graph'ı nasıl okuduğu belirsiz.)

## Ana veri akışları
Oluşturma: `read_graph(body)` -> `!valid` ise 400 `invalid_graph` -> `text`, `$n::jsonb` olarak eklenir (boş text = SQL NULL).

Kaydetme: `read_graph(body)` -> `!valid` ise 400 -> SQL `graph = CASE WHEN <present> THEN <text>::jsonb ELSE graph END`.
```
 gövdede "graph" yok   -> present=false -> sütun değişmez
 "graph": null         -> present=true, text boş -> sütun NULL (düz Luau)
 "graph": {...}        -> present=true, text=dump -> sütun değişir
 "graph": [..] / büyük -> valid=false -> 400
```
Okuma: `SELECT graph::text` -> `graph_json` -> cevapta `"graph"` (NULL ise null).
Sürüm yayımlama: graph'ı `plugin_versions`, `loop_versions`, `room_template_versions` tablolarına kopyalayan bu modül değil route'lardır.

## Durum ve nerede durduğu
Modülün durumu yok: global değişken, önbellek ya da dosya yok. Graph yalnızca veritabanında, plugin, loop ve room template tablolarının (ve sürüm tablolarının) `graph` (jsonb) sütununda durur.

## Thread'ler ve kilitler
Yok. İki fonksiyon da saftır, bu yüzden her thread aynı anda çağırabilir.

## Hata ve toparlanma
- Yanlış graph: `valid=false`, çağıran 400 `invalid_graph` döner, hiçbir şey kaydedilmez.
- Bozuk saklı metin: `graph_json` istisna kapalı parse eder, çökmez, "discarded" bir JSON değeri döner (unclear: çağıranların bu değeri nasıl dump ettiği; olmamalı, çünkü `read_graph` `dump()` çıktısını saklar ve jsonb yeniden yazar).
- Toparlanacak durum yok.

## Güvenlik sınırları
- Güvenir: graph'ın içine hiç güvenmez, çünkü onu ne çalıştırır ne okur.
- Kontrol eder: JSON nesnesi mi ve sıkı `dump` metni en fazla `kMaxGraphSize` (512 KiB) mi.
- Burada kontrol edilmeyen: gövdenin nesne olmaması korunmaz (`find` "graph yok" gibi davranır); istek gövdesi boyut sınırı HTTP katmanındadır (unclear: kesin değer); satırı düzenleme yetkisini çağıranlar kontrol etmelidir.

## Performans sınırları
Boyut kontrolü `dump()` üzerinde yapıldığı için graph o anda zaten parse edilmiş ve bellektedir. Maliyet graph boyutuyla doğru orantılıdır, en fazla 512 KiB. Yalnızca koda ihtiyaç varsa graph'ı seçmeyin (MCP okuma aracı `withGraph` true değilse graph'ı çıkarır).

## Testler
Repoda `read_graph`, `graph_json` ya da `invalid_graph` geçen bir test dosyası yok (grep ile bakıldı). Modül yalnızca onu kullanan route'lar üzerinden kapsanır, o da varsa (unclear).

## Nasıl eklenir / değiştirilir
1. Sınırı değiştirmek: `kMaxGraphSize` değerini düzenle; HTTP gövde sınırının daha küçük olmadığına bak.
2. Daha derin kontrol (örneğin `version` anahtarı): `read_graph` içine ekle ve `field.valid` ile birleştir; tüm çağıranlar otomatik alır.
3. Yeni tür kod için graph: YENİ bir migration ile `graph jsonb` sütunu ekle (eski migration'a asla dokunma), create ve save'de `read_graph` çağır, geçersizse 400 `invalid_graph` dön, ekleme için `$n::jsonb`, güncelleme için `CASE WHEN` kalıbı, okuma için `graph_json` kullan.
4. Bozuk saklı graph'ı sert hata yapmak: `graph_json` içindeki parse'ı exception fırlatır yap ve çağıranlar yakalasın.
