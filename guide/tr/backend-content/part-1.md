# backend-content — bölüm 1: metinler ve uzaktan yapılandırma (content.hpp, routes.hpp, content.cpp, routes.cpp)

## Bu bölüm nedir

Ansekai, oyun backend platformudur. Oyun geliştiricisi bir oyunu web paneli üzerinden yönetir. Bu modül her oyuna iki şey verir: **birçok dilde metinler** (örneğin `menu.play` = İngilizcede "Play", Türkçede "Oyna") ve **uzaktan yapılandırma** (remote config; `max_lives = 3` gibi adlandırılmış değerler, geliştirici bunları yeni bir oyun sürümü yayınlamadan değiştirebilir).

Model "taslak, sonra yayın" (draft, then publish) şeklindedir. Geliştirici panelde bir **taslağı** (draft) düzenler. Taslak düzenlenirken oyuncular için hiçbir şey değişmez. Geliştirici yayınla (publish) düğmesine bastığında taslak, numaralı bir **sürüme** (version) dondurulur. Bu sürüm **canlı** (live) sürüm olur. Oyun istemcileri (oyuncunun cihazında çalışan oyun) canlı sürümü kendi dillerinde ister ve tek bir JSON cevabı alır. Cevap bir **etag** taşır (gövdenin kısa bir parmak izi). İstemci bir sonraki seferde etag'i geri gönderir. Hiçbir şey değişmediyse sunucu gövdesiz "304 Not Modified" cevabı verir ve bu bant genişliğinden tasarruf sağlar.

Burada kullanılan proje terimleri. **Panel** = oyun sahibinin çalıştığı Ansekai web yönetim sitesi. **game_id** = bir oyunun UUID'si. **Database** = projenin PostgreSQL sarmalayıcısı (`ansekai::db::Database`). **Transaction** = bir veritabanı işlemi (transaction) koruyucusu: `commit()` çağrılmadan kapsamdan çıkılırsa her şey geri alınır (rollback). **Cloud saves / plan storage** = her oyunun planından gelen bir depolama sınırı vardır; Content (içerik) de Player Data gibi bu sınıra sayılır. **Bundle** = bir sürümün tek bir dili; JSON metni olarak önceden hazırlanıp veritabanında saklanır, bu yüzden sunmak düz bir okumadır.

Modülün dört dosyası vardır: herkese açık başlık `content.hpp` (tipler, sınırlar, fonksiyon bildirimleri), `routes.hpp` (rotaları kaydeden tek bir fonksiyon), `content.cpp` (tüm mantık ve SQL) ve `routes.cpp` (HTTP işleyicileri).

## Baştan sona nasıl çalışır

```
PANEL (signed-in owner)                      GAME CLIENT (SDK, uses a game key)
  GET  /api/game/content?id=GAME               GET /api/content?language=tr-TR
  POST /api/game/content/save                     + If-None-Match: "etag"
  POST /api/game/content/publish                         |
  POST /api/game/content/rollback                        v
  POST /api/game/content/versions/delete       client_content()
        |                                        - request_access(request,"content")
        v                                        - check_gate
  panel_game()  (user owns game?)                - normalize language
  panel_body()  (JSON, signed in, owns game)     - live_bundle()  -> 404 / 304 / 200
        |                                        - meter().add_read(bytes)
        v
  content::save / publish / rollback / delete_version
        |   (each: Transaction + lock_settings row lock)
        v
  tables: content_settings, content_texts, content_config,
          content_versions, content_bundles
```

Normal bir akışın sırası:

1. Sahip `save` fonksiyonunu metinler, yapılandırma ve dillerle çağırır. Taslak tabloları (`content_texts`, `content_config`) ve `content_settings` değişir. `changed` true yapılır.
2. Sahip `publish` fonksiyonunu çağırır. Kod tüm taslağı okur, her dil için bir JSON bundle üretir, bunları `content_bundles` içine yazar, `content_versions` tablosuna bir satır ekler, `live_version` değerini ayarlar, `changed = false` yapar ve eski sürümleri siler.
3. Bir istemci `GET /api/content` çağırır. `live_bundle` en uygun dili seçer ve saklanan gövdeyi döndürür; istemcide zaten varsa yalnızca etag'i döndürür.
4. `rollback` eski bir sürümü yeniden canlı yapar (taslağa dokunulmaz, `changed` true olur). `delete_version` canlı olmayan eski bir sürümü siler.

Her yazıcı (writer) önce oyunun `content_settings` satırında bir satır kilidi alır (`lock_settings`); böylece aynı oyun üzerindeki iki panel işlemi asla aynı anda çalışmaz.

## Dosyalar

### `Ansekai/backend/include/ansekai/content/content.hpp` — herkese açık tipler, sınırlar ve fonksiyon listesi

Başlık yorumu: bir oyunun birçok dildeki metinleri ve uzaktan yapılandırması; panel bir taslağı düzenler, yayın onu bir sürüme dondurur, her istemci kendi dilinin canlı sürümünü tek cevapta alır. Yalnızca `ansekai/db/database.hpp` dosyasını include eder ve nlohmann json'u ileri bildirir (forward declare, `json_fwd.hpp`), bu yüzden include etmek ucuz kalır. Her şey `namespace ansekai::content` içindedir.

#### `kMaxTexts`
`inline constexpr int` = 5000. Bir oyunun taslağında olabilecek en fazla metin anahtarı. `save` içinde kontrol edilir; aşılırsa `Save::TooManyKeys` verir.

#### `kMaxConfig`
`inline constexpr int` = 500. Oyun başına en fazla yapılandırma anahtarı. Kontrol yukarıdakiyle aynıdır.

#### `kMaxLanguages`
`std::size_t` = 50. Bir oyunun dil listesindeki en fazla dil sayısı. `read_languages` tarafından kullanılır.

#### `kMaxTextSize`
`std::size_t` = 4 * 1024 (4 KiB). Tek bir metnin (bir anahtarın bir dildeki değeri) en büyük boyutu. `check_texts` tarafından kullanılır; aşılırsa `Save::TooLarge` verir.

#### `kMaxConfigSize`
`std::size_t` = 16 * 1024 (16 KiB). Tek bir yapılandırma değerinin en büyük boyutu; JSON dökümünün uzunluğuyla ölçülür. `check_config` tarafından kullanılır.

#### `kMaxBundleSize`
`std::size_t` = 2 MiB. Bir sürümün tek bir dili; bir oyunun indirdiği en büyük parça budur. `publish` içinde kontrol edilir; aşılırsa `Publish::TooLarge` verir.

#### `kKeptVersions`
`int` = 50. Kaç sürümün saklandığı. Bir yayında `<= newVersion - 50` numaralı sürümler silinir. Başlık yorumu canlı sürümün her zaman kaldığını söyler. Bu doğrudur: `publish` yeni sürümü canlı yapar ve yeni sürüm hiçbir zaman `<= newVersion - 50` olmaz; `delete_version` canlı olanı reddeder; `rollback` hiçbir şey silmez.

#### `enum class Save`
`save` fonksiyonunun sonucu. Değerler: `Done`, `InvalidKey` (kötü anahtar adı), `InvalidLanguage`, `InvalidValue` (metin olmayan bir metin ya da tipine uymayan bir yapılandırma değeri), `TooLarge`, `TooManyKeys`, `StorageFull` (taslak planın cloud saves sınırını aştı). `save` tarafından döndürülür; `panel_save` tarafından HTTP hatalarına çevrilir.

#### `enum class Publish`
`publish`, `rollback` ve `delete_version` fonksiyonlarının sonucu (üç işlem tek bir enum'u paylaşır). Değerler: `Done`, `Empty` (yayınlanacak bir şey yok), `TooLarge` (bir dil bundle'ı `kMaxBundleSize` değerinden büyük), `NoSuchVersion`, `Live` (canlı sürüm silinemez), `StorageFull` (yeni bundle'lar plana sığmıyor). `publish_answer` tarafından HTTP hatalarına çevrilir.

#### `struct Bundle`
Bir oyun istemcisinin aldığı şey. Alanlar: `language` (gerçekte sunulan dil, her zaman istenen dil değildir), `etag`, `body` (sürüm, dil, metinler ve yapılandırmayı içeren JSON; istemcide bu etag zaten varsa boştur). `live_bundle` tarafından döndürülür.

#### `valid_key(std::string_view)`
Bildirim. Metin, bir metin ya da yapılandırma değeri için iyi bir anahtar mı. content.cpp içinde tanımlanır.

#### `valid_language(std::string_view)`
Bildirim. Metin, `en`, `tr`, `pt-BR` gibi iyi bir dil mi.

#### `known_type(std::string_view)`
Bildirim. Metin yapılandırma tiplerinden biri mi.

#### `draft(Database&, const std::string& game_id)`
Bildirim. Taslağı, sürümleri ve hangisinin canlı olduğunu panel için JSON olarak döndürür.

#### `save(...)`
Bildirim. Taslağı tek adımda değiştirir; bir parça yanlışsa hiçbir şey değişmez. Başlık şekilleri belgeler: `texts` `{key: {language: text or null}}` ya da anahtarı silmek için `{key: null}` biçimindedir (null yapılan bir dil yalnızca o dili siler); `config` `{key: {type, value}}` ya da `{key: null}` biçimindedir; `languages` listedir ve `default_language` onlardan biridir. İkisi de eksik (null) olabilir.

#### `publish(Database&, game_id, int& version)`
Bildirim. Taslağı yeni bir sürüme dondurur ve canlı yapar. `version` yeni numarayı alan bir çıkış parametresidir (out parameter).

#### `rollback(Database&, game_id, int version)`
Bildirim. Eski bir sürümü yeniden canlı yapar.

#### `delete_version(Database&, game_id, int version)`
Bildirim. Canlı olmayan bir sürümü siler.

#### `live_bundle(Database&, game_id, language, known_etag)`
Bildirim. `std::optional<Bundle>` döndürür: dil için canlı sürüm, ya da hiçbir şey yayınlanmamışsa boş. Dil geri dönüş sırası (başlıktan): aynı dil, sonra onun tabanı (`tr-TR` için `tr` gibi), sonra aynı tabanın herhangi bir dili, sonra varsayılan dil. Gövde yalnızca `known_etag` cevabın etag'i değilse okunur.

### `Ansekai/backend/include/ansekai/content/routes.hpp` — rotaları kaydeden tek fonksiyon

`ansekai/http/router.hpp` dosyasını include eder.

#### `add_routes(http::Router&)`
Bildirim. İstemci rotası `/api/content` ve `/api/game/content` altındaki panel rotalarını ekler. `src/main.cpp` içinden bir kez çağrılır (`ansekai::content::add_routes(server.router())`).

### `Ansekai/backend/src/content/content.cpp` — tüm içerik mantığı ve SQL

Dosya using bildirimleriyle başlar (`Bundle`, `Publish`, `Save`, `Database`, `Row`, `Transaction`, `json`). `ansekai/auth/crypto.hpp` (`sha256_hex` için) ve `ansekai/usage/usage.hpp` (`fits_plan` için) dosyalarını include eder. Dosya düzeyinde üç sabiti ve özel yardımcılardan oluşan iki anonim isim alanını (anonymous namespace) içerir, ardından herkese açık fonksiyonlar gelir.

Kullanılan SQL tabloları (adlar yalnızca kodda göründüğü gibi): `content_settings` (oyun başına bir satır: `languages` metin dizisi, `default_language`, `live_version`, `last_version`, `changed`), `content_texts` (`game_id`, `key`, dilden metne `"values"` jsonb, `updated_at`), `content_config` (`game_id`, `key`, `type`, `value` jsonb, `updated_at`), `content_versions` (`game_id`, `version`, `default_language`, `texts` sayısı, `config` sayısı, `created_at`), `content_bundles` (`game_id`, `version`, `language`, `body`, `etag`) ve `game_storage.content_bytes` (burada yalnızca okunur). Bunları oluşturan migration'lar `Ansekai/backend/migrations/128_content.sql` (tablolar; `content_bundles` tablosunun `content_versions` için `ON DELETE CASCADE` yabancı anahtarı (foreign key) vardır; `content_config.type` için beş tipe CHECK vardır; `languages` varsayılanı `{en}`, `live_version` varsayılanı 0'dır) ve `Ansekai/backend/migrations/143_content_storage.sql` (`game_storage.content_bytes` alanını ve `content_texts`, `content_config` ile `content_bundles` üzerinde bunu güncel tutan satır tetikleyicilerini (trigger) ekler; `content_versions` satırlarının kendisi sayılmaz).

#### `kMaxKeySize`
`constexpr std::size_t` = 128. En uzun anahtar adı.

#### `kMaxLanguageSize`
`constexpr std::size_t` = 20. En uzun dil etiketi.

#### `kEtagSize`
`constexpr std::size_t` = 32. Etag, gövdenin SHA-256 değerinin ilk 32 hex karakteridir.

#### `lower(std::string_view)` (özel)
Metnin küçük harfli bir kopyasını döndürür; ASCII için `std::tolower` kullanılır. `read_languages`, `base_of` ve `live_bundle` tarafından kullanılır.

#### `base_of(std::string_view language)` (özel)
İlk tireden önceki kısmı küçük harfli olarak döndürür. `base_of("en-US")` sonucu `"en"` olur. Tire yoksa metnin tamamı küçük harfli döner. `live_bundle` tarafından kullanılır.

#### `fits(std::string_view type, const json& value)` (özel)
Bir yapılandırma değeri bildirilen tipine uyuyor mu. `bool` bir JSON boolean ister; `int` bir tam sayı ister; `float` sonlu (NaN ya da sonsuz olmayan) herhangi bir sayı ister; `string` bir metin ister; diğer tüm tip adları (yani `json`) null dışında her şeyi kabul eder. `known_type` sonrasında `check_config` tarafından çağrılır. Örnek: tip `int`, değer `3.5` reddedilir; değer `3` kabul edilir.

#### `lock_settings(Database&, game_id)` (özel)
Oyunun bir `content_settings` satırı olduğundan emin olur (`INSERT ... ON CONFLICT DO NOTHING`, böylece ilk kez gelen oyun varsayılanları alır) ve sonra bu satırda `SELECT ... FOR UPDATE` çalıştırır. Bir transaction içinde bu bir kilittir: aynı oyunun diğer yazıcıları bekler. `save`, `publish`, `rollback`, `delete_version` içinde ilk olarak çağrılır. Bir `Transaction` içinde çağrılmalıdır.

#### `check_texts(const json& texts)` (özel)
`texts` yamasını (patch) herhangi bir veritabanı işinden önce doğrular. Null sorun değildir (yapılacak bir şey yok). Bir nesne olmalıdır, yoksa `InvalidValue`. Her anahtar için: `valid_key` ya da `InvalidKey`. Null değer (anahtarı sil) sorun değildir. Aksi halde bir nesne olmalıdır (`InvalidValue`); her dil için: `valid_language` ya da `InvalidLanguage`; metin null ya da string olmalıdır (`InvalidValue`); `kMaxTextSize` baytı aşan bir string `TooLarge` verir. Her şey iyiyse `Save::Done` döndürür.

#### `check_config(const json& config)` (özel)
Yapılandırma için aynı fikir. Null sorun değildir; nesne olmayan `InvalidValue` verir. Her anahtar `valid_key` kontrolünü geçmelidir. Null bir öğe anahtarı siler. Aksi halde öğe, `known_type` kontrolünü geçen string bir `type` ve `fits` kontrolünü geçen bir `value` içeren nesne olmalıdır, yoksa `InvalidValue`. Değerin JSON dökümü `kMaxConfigSize` değerini aşarsa `TooLarge`.

#### `read_languages(const json& languages)` (özel)
Dillerin JSON listesini `std::optional<std::vector<std::string>>` değerine çevirir. Boş optional yanlış demektir. Yanlış durumlar: dizi olmaması, boş dizi, `kMaxLanguages` değerinden fazla öğe, string olmayan bir öğe, `valid_language` kontrolünde başarısız bir öğe ya da bir kopya (bir `std::set` ile küçük harfe çevrilerek karşılaştırılır). Orijinal yazım listede korunur (`pt-BR` `pt-BR` olarak kalır). Not: `valid_language` küçük harfli bir taban ister, bu yüzden `PT-br` başarısız olur, ama `pt-BR` geçer.

#### `pg_array(const std::vector<std::string>&)` (özel)
`{en,tr,pt-BR}` gibi bir PostgreSQL metin dizisi değişmezi (literal) üretir. Tırnak eklemez; bu yalnızca diller `valid_language` ile (harfler, rakamlar, tire) kontrol edildiği için güvenlidir. Kontrol edilmemiş metin vermeyin.

#### `split_array(const std::string&)` (özel)
Tersi: `{en,tr}` metnini bir vektöre çevirir. İlk ve son karakteri (süslü parantezleri) hiçbir kontrol yapmadan keser, bu yüzden girdi PostgreSQL'den gelen gerçek bir dizi metni olmalıdır. Boş dizi `{}` boş vektör verir. Tırnaklı öğeler işlenmez (diller hiçbir zaman tırnak gerektirmez).

#### `content_bytes(Database&, game_id)` (özel, ikinci anonim isim alanı)
Oyun için `game_storage.content_bytes` değerini okur: Content'in kaç bayt kullandığı, "veritabanının tetikleyicilerinin saydığı gibi" (veritabanı bunu kendisi sayar; bu kod yalnızca okur). Satır yoksa 0 döndürür. `save` ve `publish` tarafından önce ve sonra karşılaştırmak için kullanılır.

#### `valid_key(std::string_view key)`
İyi bir anahtar: boş değil, en fazla 128 karakter, ilk karakter harf ya da rakam, ve her karakter harf, rakam, `_`, `.` ya da `-`. Örnekler: `menu.play` olur, `.hidden` olmaz, `a b` olmaz. `check_texts`, `check_config` tarafından çağrılır. Karakter testlerinin unsigned char üzerinde `std::isalnum` kullandığına dikkat edin (kuramsal olarak yerel ayara (locale) bağlı, pratikte ASCII).

#### `valid_language(std::string_view language)`
İyi bir dil etiketi. Boş değil ve en fazla 20 karakter. Taban (ilk tireden önceki metin) 2 ya da 3 karakter olmalı ve hepsi `a` ile `z` arası küçük harf olmalıdır. Sonra tireyle ayrılmış her parça 2 ile 8 karakter arası harf ya da rakam olmalıdır. Örnekler: `en`, `tr`, `pt-BR`, `zh-Hans-CN` geçer; `EN`, `e`, `en-`, `en-U` başarısız olur. Kontroller, `read_languages`, `save` ve `client_content` tarafından çağrılır.

#### `known_type(std::string_view type)`
`bool`, `int`, `float`, `string`, `json` için true. Bunlar yapılandırma tipleridir.

#### `draft(Database&, game_id)`
Panelin oyun görünümünü JSON olarak üretir. `content_settings`, tüm `content_texts` (anahtara göre sıralı), tüm `content_config` (anahtara göre sıralı) ve tüm `content_versions` (en yeni önce) tablolarını okur. Çıktı alanları: `languages` (dizi, oyunun henüz bir ayar satırı yoksa `["en"]`), `defaultLanguage` (satır yoksa `"en"`), `liveVersion` (yoksa 0), `changed` (ayarlardaki `changed` bayrağı `t` ise true), `texts` (`{key, values}` listesi), `config` (`{key, type, value}` listesi), `versions` (`{version, texts, config, createdAt, live}` listesi; `createdAt` UTC olarak `YYYY-MM-DDTHH:MM:SSZ` biçiminde yazılır; `live` canlı olan için true). Yan etkiler: yalnızca veritabanı okumaları. Çağıranlar: `panel_draft` ve her panel yazma rotası taze bir taslakla cevap verir. Sınır durum: veritabanı bozuk JSON tutsaydı saklanan metnin `json::parse` işlemi hata fırlatabilirdi; bu jsonb olduğu için olmamalıdır.

#### `save(Database&, game_id, texts, config, languages, default_language)`
Taslağı atomik olarak değiştirir.

1. Veritabanına dokunmadan her şeyi doğrula: `check_texts`, `check_config`, dil listesi (null değilse `read_languages`) ve varsayılan dil (null ya da geçerli bir dil metni). Başarısızlıklar uygun `Save` değeriyle erken döner.
2. Bir `Transaction` aç, `lock_settings` çağır, `before = content_bytes(...)` değerini hatırla.
3. Bir liste ya da varsayılan dil verildiyse: mevcut ayarları oku, yeni listeyi (verilen ya da eski) ve seçilen varsayılanı (verilen ya da eski) hesapla. Seçilen varsayılan listede yoksa: varsayılan açıkça adlandırılmışsa çağrı `InvalidLanguage` ile başarısız olur; aksi halde (eski varsayılan listeden düştüyse) listenin ilk dili varsayılan olur. Sonra `pg_array` ile `UPDATE content_settings` yapılır.
4. Metin yaması (boş olmayan bir nesneyse): üç SQL adımı. Önce değeri JSON null olan anahtarlar silinir. Sonra nesneler eklenir/birleştirilir: `ON CONFLICT DO UPDATE SET "values" = old || new` ile diller anahtar başına birleştirilir. Sonra dokunulan anahtarlarda `jsonb_strip_nulls` çalışır, böylece null yapılan diller kaybolur.
5. Yapılandırma yaması: null anahtarları sil, sonra nesneler için upsert yap (tip ve değer değiştirilir).
6. Anahtarları say; metinler > `kMaxTexts` ya da yapılandırma > `kMaxConfig` ise `TooManyKeys` döndür (transaction commit edilmeden bırakılır, yani geri alınır).
7. `ansekai::usage::fits_plan(database, game_id, before, after)`; false ise `StorageFull` (geri alınır). Veritabanı tetikleyicileri yeni baytları zaten saydı, bu yüzden kontrol bunları sonradan okur.
8. `changed = true` yap ve commit et.

Başarıda `Save::Done` döndürür. Önemli: transaction açıldıktan sonraki her erken dönüş geri alır, bu yüzden "bir parça yanlışsa hiçbir şey değişmez" doğrudur. Örnek: `save(db, g, {"menu.play": {"tr": "Oyna"}}, null, null, null)` o anahtara Türkçeyi ekler ve diğer dillerini korur.

#### `publish(Database&, game_id, int& version)`
Taslağı dondurur.

1. `Transaction`, `lock_settings`, `before` baytları, `languages` ve `default_language` (buna `fallback` denir) okunur, tüm metinler ve tüm yapılandırma okunur.
2. İkisi de boşsa `Publish::Empty` döndür.
3. `config` tek bir JSON nesnesi olarak (anahtardan değere) kurulur ve her metin satırının değerleri `parsed` içine ayrıştırılır.
4. Yeni numara alınır: `UPDATE content_settings SET last_version = last_version + 1 ... RETURNING last_version`. `version` bu değere ayarlanır. `last_version` yalnızca büyüdüğü için numaralar silmelerden sonra bile asla tekrar etmez.
5. `content_versions` satırı, varsayılan dil ile metin ve yapılandırma sayılarıyla eklenir.
6. Listedeki her dil için `bundle_texts` kurulur: her anahtar için dilin metni kullanılır; yoksa varsayılan dilin metni; ikisinde de yoksa anahtar dışarıda bırakılır. Gövde, `{"version", "language", "texts", "config"}` nesnesinin string'e dökülmesidir. `kMaxBundleSize` değerinden uzunsa `Publish::TooLarge` döndürülür (geri alınır). `content_bundles` içine, etag = gövdenin SHA-256 değerinin ilk `kEtagSize` hex karakteri olacak şekilde eklenir.
7. `live_version` yeni sürüme ayarlanır ve `changed = false` yapılır. `<= version - kKeptVersions` olan sürümler silinir (bundle'ları migration 128'deki `ON DELETE CASCADE` yabancı anahtarıyla birlikte gider ve migration 143'ün bundle tetikleyicisi `content_bytes` değerini düşürür).
8. Önceki ve sonraki baytlarla `fits_plan`; false ise `StorageFull` (geri alınır, yani yeni sürüm de yok olur). Aksi halde commit edilir ve `Done` döner.

`version` çıkış parametresi 4. adımda ayarlanır, bu yüzden sonraki bir adım `TooLarge` ya da `StorageFull` döndürse bile yeni numarayı tutar (ve transaction geri alındığı için bu numara kullanılmaz; `last_version` da geri alınır). Yapılandırmanın her dil bundle'ında aynı olduğuna dikkat edin. Maliyet: tüm taslağı belleğe okur, yani maliyet anahtar sayısı çarpı dil sayısıyla büyür.

#### `rollback(Database&, game_id, int version)`
Kilidi alır, sürümün var olduğunu kontrol eder (yoksa `NoSuchVersion`), sonra `live_version` değerini ona ayarlar ve `changed = true` yapar (çünkü taslak artık canlı olandan farklıdır). Taslağın kendisine dokunulmaz. Commit edilir, `Done` döner. Zaten canlı olan sürüme geri dönmeye izin verilir ve yalnızca `changed` ayarlanır.

#### `delete_version(Database&, game_id, int version)`
Kilidi alır. Sürüm canlı olansa `Publish::Live` döndürür. Sonra `DELETE FROM content_versions ... RETURNING 1`; satır dönmediyse `NoSuchVersion`. Commit, `Done`. Sürümün bundle'ları burada SQL ile silinmez; `content_bundles` tablosunun `ON DELETE CASCADE` yabancı anahtarı onları kaldırır (migration 128).

#### `live_bundle(Database&, game_id, language, known_etag)`
Bir istemciye hizmet verir.

1. Tek bir join sorgusu: `content_settings`, canlı `content_versions` satırına ve onun `content_bundles` satırlarına bağlanır. Dil başına bir satır döner (sütunlar: dil, etag, sürümün varsayılan dili, sürüm numarası). Satır yoksa (hiç yayınlanmamış ya da canlı sürüm yok) `std::nullopt` döndürülür.
2. `wanted` = istenenin küçük harfli hali, `base` = onun tabanı hesaplanır. Satırlar üzerinde döngü yapılır ve her kural için ilk eşleşme hatırlanır: `same` (dil wanted'a eşit), `same_base` (dil wanted'ın tabanına eşit, örneğin wanted `tr-TR`, eldeki `tr`), `of_base` (kendi tabanı wanted tabanına eşit bir dil, örneğin eldeki `tr-CY`) ve `fallback` (sürümün varsayılanı olan dil; bunda "ilk" koruması yoktur, yani son eşleşen satır kazanır, ama varsayılana yalnızca bir satır eşittir).
3. Sırayla seçilir: `same`, `same_base`, `of_base`, `fallback`, yoksa ilk satır. Boş bir `language` metni boş bir taban verir, bu yüzden `of_base` asla eşleşmez ve varsayılan dil kullanılır.
4. `Bundle{language, etag, ""}` oluşturulur. Yalnızca etag'i `known_etag` ile farklıysa `body` değerini okumak için ikinci bir sorgu çalıştırılır.
5. Bundle döndürülür. Dolayısıyla sonuçtaki boş gövde "istemcide zaten var" demektir.

Yan etkiler: yalnızca okumalar. Çağıran: `client_content`. Sınır durum: gövde satırı iki sorgu arasında kaybolursa gövde boş olur ve çağıran 304 cevabı verir (küçük bir yarış durumu, race).

### `Ansekai/backend/src/content/routes.cpp` — istemciler ve panel için HTTP işleyicileri

Auth rotalarını (`request_user`, `is_json` için), players rotalarını (`request_access`, `check_gate`, `add_client_route`), `games/modules.hpp` (`find_game`) ve `usage/usage.hpp` (sayaç, meter) dosyalarını include eder. Tüm işleyiciler anonim bir isim alanındadır; yalnızca `add_routes` herkese açıktır. Panel rotaları `RouteMode::Blocking` kullanır (yavaş veritabanı işlerini ağ döngüsünde değil bir işçi thread'inde çalıştırabilirler). `ansekai::db::thread_connection()` kullanırlar; bu, geçerli thread'in veritabanı bağlantısıdır.

#### `is_uuid(std::string_view)` (özel)
Metin 36 karakterse, 8, 13, 18, 23. konumlarda tire ve diğer yerlerde hex rakamlar varsa true. Yalnızca şekli kontrol eder, sürüm bitlerini değil. `panel_game` tarafından kullanılır, böylece çöp bir id asla SQL'e ulaşmaz.

#### `text_field(const json& body, const char* name)` (özel)
Alanı string olarak döndürür; eksikse ya da string değilse boş string döndürür. `gameId` okumak için kullanılır.

#### `field_or_null(const json& body, const char* name)` (özel)
Alanı JSON olarak döndürür; eksikse JSON null döndürür. `save` bir parçanın "gönderilmediğini" bu şekilde anlar.

#### `known_etag(const Request&)` (özel)
`If-None-Match` başlığını okur ve baştaki `W/` (zayıf işaret, weak marker) ile çevreleyen çift tırnakları kaldırır. Çıplak etag'i döndürür. Tırnaksız bir başlık olduğu gibi döner.

#### `client_content(const Request&)` (özel)
İstemci rotası işleyicisi.

1. `players::request_access(request, "content")` oyun anahtarını ve oyunun "content" modülüne (modül, bir oyunun özellik anahtarıdır) sahip olduğunu kontrol eder. Erişim yoksa 401 `invalid_key` verilir.
2. `players::check_gate(*access, request.peer)` (eş başına hız ya da yasak kapısı; iç işleyişi bu parçada yok). Sıfır olmayan durumlu bir cevap olduğu gibi döndürülür.
3. Sorgudan `language` okunur. Boş değilse ve geçerli bir etiket değilse ilk `_` ya da `-` karakterinde kesilir ve küçük harfe çevrilir (böylece `en_US` `en` olur). Not: bu, `EN-us` değerini de `en` olarak keser.
4. Oyunun bağlantısıyla `live_bundle` çağrılır. Bundle yoksa 404 `no_content` verilir.
5. Başlıklar: `ETag: "<etag>"` ve `Cache-Control: no-cache` (istemci saklayabilir ama her seferinde yeniden doğrulamalıdır).
6. Gövde boşsa gövdesiz 304 durumu döndürülür. Aksi halde gövde boyutu kullanım sayacında bir okuma olarak sayılır (`meter().add_read(game_id, bytes)`) ve gövdeyle birlikte 200 döndürülür. 304 cevapları sayılmaz.

#### `panel_game(const Request&, const std::string& game)` (özel)
Oturum açmış kullanıcı oyunun sahibiyse oyun id'sini döndürür. Oturum açmış bir kullanıcı (`auth::request_user`), UUID şeklinde bir id ve bunu bulacak `games::find_game(connection, user->id, game)` gerekir. Aksi halde boş.

#### `panel_body(const Request&, Response& refused)` (özel)
Her panel POST isteğinin ortak başlangıcı. Gövdeyi istisnasız (exception) olarak JSON diye ayrıştırır. İstek JSON içerik tipinde değilse (`auth::is_json`) ya da gövde bir nesne değilse 400 `invalid_request` ile başarısız olur; 401 `not_signed_in`; 404 `game_not_found` (`gameId` alanı üzerinden `panel_game` ile). Başarısızlıkta `refused` doldurulur ve boş döndürülür; başarıda JSON gövdesi döndürülür. (Not: kontrol sırası, bozuk JSON'un eksik girişten önce geldiği anlamına gelir.)

#### `panel_draft(const Request&)` (özel)
`GET /api/game/content?id=GAME`. Oturum açılmamışsa 401, oyun kullanıcıya ait değilse 404, aksi halde `content::draft` çıktısı olan taslak JSON'u.

#### `panel_save(const Request&)` (özel)
`POST /api/game/content/save`. Gövde alanları: `gameId` ve isteğe bağlı `texts`, `config`, `languages`, `defaultLanguage`. `content::save` çağrılır ve sonuçlar eşlenir: `InvalidKey` 400 `invalid_key_name`; `InvalidLanguage` 400 `invalid_language`; `InvalidValue` 400 `invalid_value`; `TooLarge` 413 `value_too_large`; `TooManyKeys` 403 `too_many_keys`; `StorageFull` 403 `storage_full`. `Done` durumunda taze taslakla cevap verir.

#### `publish_answer(Publish)` (özel)
`Done` olmayan bir `Publish` değerini hataya eşler: `Empty` 409 `nothing_to_publish`; `TooLarge` 413 `content_too_large`; `NoSuchVersion` 404 `version_not_found`; `Live` 409 `version_live`; `StorageFull` 403 `storage_full`. `Done` boş varsayılan bir `Response` döndürür (çağıranlar bu yolu hiç kullanmaz).

#### `panel_publish(const Request&)` (özel)
`POST /api/game/content/publish`, gövde `{gameId}`. `content::publish` çağrılır. Done olunca yeni taslakla (canlı sürümü içerir) cevap verir, aksi halde `publish_answer`.

#### `version_of(const json& body)` (özel)
`version` değerini 1 ile `INT32_MAX` arasında bir tam sayı olarak okur. Aksi halde boş döner (eksik, kayan nokta, string, 0, negatif, çok büyük).

#### `panel_version(const Request&, Publish (*change)(Database&, const std::string&, int))` (özel)
Rollback ve silme için ortak kod. `panel_body` sonrasında sürümü okur (yanlışsa 400 `invalid_version`), `change` fonksiyonunu çağırır ve Done olunca taslakla, aksi halde `publish_answer` ile cevap verir. Fonksiyon göstericisi `content::rollback` ya da `content::delete_version` olur.

#### `panel_rollback(const Request&)` ve `panel_delete_version(const Request&)` (özel)
`panel_version` fonksiyonunu `content::rollback` ya da `content::delete_version` ile çağıran tek satırlık sarmalayıcılar.

#### `add_routes(Router&)`
Rotaları kaydeder (başlangıçta `main.cpp` içinden bir kez çağrılır):

| Method | Path | Handler | Mode |
|---|---|---|---|
| GET | `/api/content` | `client_content`, `players::add_client_route` aracılığıyla | `add_client_route` tarafından ayarlanır (bu parçada yok) |
| GET | `/api/game/content` | `panel_draft` | Blocking |
| POST | `/api/game/content/save` | `panel_save` | Blocking |
| POST | `/api/game/content/publish` | `panel_publish` | Blocking |
| POST | `/api/game/content/rollback` | `panel_rollback` | Blocking |
| POST | `/api/game/content/versions/delete` | `panel_delete_version` | Blocking |

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxTexts` | 5000 | Oyun başına en fazla metin anahtarı |
| `kMaxConfig` | 500 | Oyun başına en fazla yapılandırma anahtarı |
| `kMaxLanguages` | 50 | Oyun başına en fazla dil |
| `kMaxTextSize` | 4 KiB | Tek bir metnin en büyük boyutu |
| `kMaxConfigSize` | 16 KiB | Tek bir yapılandırma değerinin en büyük boyutu (JSON dökümü) |
| `kMaxBundleSize` | 2 MiB | Bir sürümün tek bir dil bundle'ının en büyük boyutu |
| `kKeptVersions` | 50 | Saklanan sürümler; eskileri yayında silinir |
| `kMaxKeySize` (cpp) | 128 | En uzun anahtar adı |
| `kMaxLanguageSize` (cpp) | 20 | En uzun dil etiketi |
| `kEtagSize` (cpp) | 32 | Etag olarak kullanılan SHA-256'nın hex karakter sayısı |
| Config types | bool, int, float, string, json | İzin verilen `type` değerleri |
| Module name | `"content"` | İstemciler için `request_access` tarafından kontrol edilen ad |

## Dikkat edilmesi gerekenler

- **Önce kilit.** Her yazıcı `Transaction` açtıktan hemen sonra `lock_settings` çağırır. Yeni bir yazıcı eklerseniz aynısını yapın, yoksa publish ile yarışırsınız (race).
- **Commit yoksa rollback.** Bir transaction içindeki erken `return` geri alır. `publish` içinde `StorageFull` ve `TooLarge` dönüşleri tüm yeni sürümü bilerek atar.
- **Depolamayı değişiklikten sonra kontrol edin.** `fits_plan`, SQL çalıştıktan sonra çağrılır, çünkü baytları veritabanı tetikleyicileri (migration 143) sayar; `before` okuması herhangi bir değişiklikten önce yapılmalıdır.
- **`pg_array` tırnak koymaz.** Yalnızca `valid_language` kontrolünü geçmiş dilleri verin.
- **`split_array` girdisine güvenir** ve ilk ile son karakteri atar; PostgreSQL dizi metni dışında hiçbir şey vermeyin.
- **Dil harf büyüklüğü.** `valid_language` küçük harfli taban ister. `live_bundle` içindeki aramalar büyük/küçük harfe duyarsızdır, ama saklanan liste verilen yazımı korur. `read_languages` kopyaları harf büyüklüğünü yok sayarak reddeder, ama `save` varsayılanı `std::ranges::find` ile (büyük/küçük harfe duyarlı) karşılaştırır, bu yüzden `default_language` listenin yazımıyla tam olarak eşleşmelidir.
- **Eksik metin, varsayılan dile yayın zamanında düşer,** okuma zamanında değil. Varsayılan dili sonradan değiştirmek eski bundle'ları değiştirmez.
- **Yapılandırma her dil bundle'ında tekrarlanır,** bu yüzden büyük bir yapılandırma çarpı çok dil `kMaxBundleSize` değerine ulaşabilir.
- **Yayın ve 50 sürüm kuralı.** Bir yayın `<= new - 50` olan sürümleri siler. Yeni sürüm o anda canlıdır, bu yüzden canlı olan asla silinmez. Silme rotası canlı olanı reddeder ve rollback hiçbir şey silmez. Rollback yalnızca hâlâ var olan bir sürümü hedefleyebilir.
- **Üç işlem için tek enum.** `Publish`, publish, rollback ve delete tarafından döndürülür, bu yüzden `Empty` ve `TooLarge` yalnızca `publish` kaynaklıdır.
- **Küçük 304 yarışı** `live_bundle` içinde (girdisine bakın).
- **Panel kontrol sırası** `panel_body` içinde: JSON şekli girişten önce kontrol edilir, bu yüzden oturumsuz bozuk bir istek 401 değil 400 alır.
- **`client_content` içindeki dil temizleme** bozuk etiketleri küçük harfe çevirir ve yalnızca ilk parçayı tutar; SDK `en_US` tarzı cihaz yerel ayarları gönderebilir.
- **Blocking rotalar** `thread_connection()` kullanır; bu referansı thread'ler arasında tutmayın.

## Nasıl değiştirilir

1. **Yeni bir yapılandırma tipi ekleme** (örneğin `"color"`): adı `content.cpp` içindeki `known_type` fonksiyonuna ekleyin, `fits` fonksiyonuna kendi kontrolüyle bir dal ekleyin, panel arayüzünü ve belgeleri güncelleyin. Mevcut saklanan satırlar etkilenmez. `content_config` tablosunun `type` sütununda `migrations/128_content.sql` içinde bir CHECK kısıtı (`bool`, `int`, `float`, `string`, `json`) vardır, bu yüzden yeni bir tip yeni bir migration gerektirir (128'i asla düzenlemeyin; sonraki numarayı ekleyin).
2. **Bir sınırı değiştirme** (daha fazla metin, daha büyük bundle): `content.hpp` içindeki sabitleri düzenleyin. Plan depolamasına etkisini ve SDK indirme boyutunu kontrol edin. `kKeptVersions` da depolamayı etkiler, çünkü her sürüm tüm dil bundle'larını saklar.
3. **Yeni bir panel işlemi ekleme** (örneğin "bir sürümü kopyala"): `content.cpp` içine bir `Transaction` açan, `lock_settings` çağıran, işi yapan ve commit eden bir fonksiyon ekleyin; onu `content.hpp` içinde bildirin; yeni bir hata gerekiyorsa bir `Publish` değeri ekleyin; değeri `publish_answer` içinde eşleyin; `routes.cpp` içinde `panel_body` (sürüm alıyorsa `panel_version`) ile bir işleyici yazın; `add_routes` içinde `RouteMode::Blocking` ile kaydedin.
4. **Dil geri dönüş sırasını değiştirme**: `live_bundle` içindeki seçim satırlarını (`same`, `same_base`, `of_base`, `fallback`) ve `content.hpp` içindeki ilgili yorumu düzenleyin. Modülü test eden `Ansekai/backend/tests/e2e/content.py` dosyasını güncelleyin.
5. **İstemci cevabına alan ekleme**: `publish` içinde kurulan JSON'u (`body`) değiştirin. Eski bundle'lar yeniden yayınlanana kadar eski şeklini korur ve etag yalnızca bir sonraki yayında değişir.
