# backend-kumi: modül dizini

## Bu modül nedir
Ansekai bir oyun backend'idir (sunucular, odalar, betikler ve oyun geliştiricileri için bir web admin paneli). Kumi onun görsel betik sistemidir: admin panelinde ("panel") geliştirici sunucu kodunu, çizgilerle bağlı kutular (node) olarak çizer. Bu çizime graph denir. Panel graph'ı Luau'ya çevirir, yani sunucunun çalıştırdığı küçük betik diline. Sunucu graph'ı hiç çalıştırmaz, yalnızca Luau metnini çalıştırır.

Modül çok küçüktür ve iki iş yapar:
1. `read_graph`: istek gövdesindeki isteğe bağlı `graph` alanını okur ve kontrol eder (JSON nesnesi olmalı, en fazla 512 KiB).
2. `graph_json`: veritabanı satırındaki saklı graph metnini panel için tekrar JSON'a çevirir.

Sunucu graph'ı yalnızca panel çizimi sonra yeniden açabilsin diye kodun yanında saklar. İçine hiç bakmaz.

Kullanılan kelimeler: plugin, oyun sahibinin yüklediği Luau betiğidir; loop, zamanlayıcıyla çalışan Luau kodudur; room template, canlı bir maçın (room) kodudur. Hepsinin bir `graph` sütunu vardır.

## Sistemdeki yeri
```
panel (tarayıcı) --"graph" içeren JSON gövde--> plugins, loops, rooms route'ları
                                                   |  çağırır
                                                   v
                                          kumi::read_graph / kumi::graph_json
                                                   |
                  route'lar SQL'i çalıştırır (graph sütunu, jsonb), veritabanı
```
- Kim çağırır: `backend/src/plugins/routes.cpp`, `backend/src/loops/loops.cpp`, `backend/src/rooms/routes.cpp`.
- Neyi çağırır: yalnızca `nlohmann::json` ve `ansekai/db/database.hpp` içindeki `db::Value` tipi (boş olabilen metin). Kendisi veritabanına, ağa ya da dosyaya dokunmaz.

## Dosyalar
| Dosya | Ne içerir | Rehberde nerede |
|---|---|---|
| `backend/include/ansekai/kumi/graph.hpp` | `kMaxGraphSize`, `struct GraphField`, `read_graph` ve `graph_json` bildirimleri | [part-1](part-1.md#ansekaibackendincludeansekaikumigraphhpp--declarations-for-the-graph-helpers) |
| `backend/src/kumi/graph.cpp` | `read_graph` ve `graph_json` gövdeleri | [part-1](part-1.md#ansekaibackendsrckumigraphcpp--the-two-function-bodies) |

(unclear: Türkçe bölüm dosyasındaki başlık bağlantıları, başlıklar İngilizce kalmışsa çalışır; Türkçe başlık varsa bağlantı kayabilir.)

Semboller: [`kMaxGraphSize`](part-1.md#kmaxgraphsize), [`GraphField`](part-1.md#struct-graphfield), [`read_graph`](part-1.md#ansekaikumiread_graphconst-json-body), [`graph_json`](part-1.md#ansekaikumigraph_jsonconst-dbvalue-text).

Modülün mimarisi: [`backend/src/kumi/ARCHITECTURE.tr.md`](../../../backend/src/kumi/ARCHITECTURE.tr.md).

## Ana kavramlar
- Graph: çizim; plugin, loop ve room template tablolarının (ve sürüm tablolarının) `graph` sütununda (jsonb) JSON olarak saklanır.
- `present` ile `text` farklıdır: istekte `graph` yoksa "eskisini koru"; `"graph": null` ise "sil"; nesne ise "değiştir".
- `valid`: graph nesne değilse ya da `kMaxGraphSize`'tan büyükse false olur. Çağıran taraf 400 `invalid_graph` döner.
- Sunucu graph ile Luau'nun uyuşup uyuşmadığına bakmaz. İkisini de panel gönderir.

## Okuma sırası
1. Bu dosya.
2. [part-1](part-1.md), "Baştan sona nasıl çalışır" bölümü.
3. part-1'deki iki dosya girdisi.
4. part-1'de "Dikkat edilecekler" ve "Nasıl değiştirilir" bölümleri.
5. [ARCHITECTURE.tr.md](../../../backend/src/kumi/ARCHITECTURE.tr.md).
