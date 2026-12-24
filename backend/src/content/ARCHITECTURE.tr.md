# content modülünün mimarisi

Content, her oyuna birçok dilde metin ve uzaktan yapılandırma (geliştiricinin yeni oyun sürümü olmadan değiştirdiği adlı değerler) verir. Yeni başlayanlar için rehber [guide/tr/backend-content/README.md](../../../guide/tr/backend-content/README.md) dosyasındadır; her fonksiyon [bölüm 1](../../../guide/tr/backend-content/part-1.md) içinde anlatılır. Bu sayfa haritadır: parçalar, akışlar, durum, kilitler, hatalar, güvenlik, sınırlar, testler, tarifler.

Kelimeler: **Ansekai** oyun backend platformudur. **Panel** onun web yönetim sitesidir. **game_id** bir oyunun UUID'sidir. **Taslak (draft)** düzenlenebilen kopyadır, **sürüm (version)** dondurulmuş numaralı kopyadır, **canlı sürüm** oyuncuların aldığı sürümdür, **bundle** bir sürümün tek bir dilinin hazır JSON olarak saklanmış halidir. **Transaction**, `commit()` çağrılmazsa geri alan veritabanı koruyucusudur.

## 1. Parçalar

| Parça | Dosya | İş |
|---|---|---|
| Herkese açık başlık | `backend/include/ansekai/content/content.hpp` | Sınırlar (`kMaxTexts`, ...), `Save` ve `Publish` enum'ları, `Bundle` yapısı, bildirimler |
| Rota başlığı | `backend/include/ansekai/content/routes.hpp` | `add_routes(http::Router&)` |
| Mantık ve SQL | `backend/src/content/content.cpp` | Doğrulayıcılar, `draft`, `save`, `publish`, `rollback`, `delete_version`, `live_bundle` |
| HTTP katmanı | `backend/src/content/routes.cpp` | İşleyiciler, hata eşleme, altı rota kaydı |

Katmanlar, yukarıdan aşağıya:

```
HTTP yönlendirici (src/http)                işleyicileri çağırır
   |
routes.cpp (anonim isim alanı)              giriş, sahiplik, JSON okuma, durum kodları
   |
content.cpp (namespace ansekai::content)    doğrulama, SQL, transaction; HTTP bilmez
   |
db::Database / db::Transaction (src/db)     PostgreSQL
```

`content.cpp` HTTP'yi bilmez. `routes.cpp` SQL'i bilmez. Aralarında `Save` ve `Publish` enum'ları, `nlohmann::json` ve `std::optional<Bundle>` konuşur.

Modülün dışında: `src/main.cpp` `add_routes` fonksiyonunu bir kez çağırır. `src/oauth/oauth.cpp` panel rotalarını `data:read` (GET) ve `data:write` (POST) izinleriyle listeler. `src/mcp/mcp.cpp` panel rotalarını çağıran araçlara (`read_content`, `save_content`, ...) sahiptir. `src/games/modules.cpp` `content` adını `kModules` ve `games::http_only` içinde listeler. `src/site/site.cpp`, özel bir sitenin yine de sunduğu rotalar arasında `/api/content` yolunu listeler. Web, native, Godot ve Unity SDK'ları `GET /api/content` çağırır (örneğin `SDKs/web/src/content.ts`).

## 2. Ana veri akışları

### 2.1 İstemci okuması (sık kullanılan yol)

```
SDK: GET /api/content?language=tr_TR   If-None-Match: "abc..."   (oyun anahtarı)
  |
players::add_client_route  -> client_content()
  |  request_access(request, "content")   anahtar yok/yanlış ya da modül kapalı -> 401 invalid_key
  |  check_gate(access, peer)             hız sınırı / ip yasağı               -> kendi cevabı (örn. 429, 403)
  |  dili temizle ("tr_TR" geçerli değil -> "_" ya da "-" yerinde kes -> "tr")
  v
content::live_bundle(thread_connection(), game_id, "tr", "abc...")
  |  sorgu 1: ayarlar JOIN canlı sürüm JOIN bundle'lar  (dil başına bir satır)
  |  seç: same -> same_base -> of_base -> varsayılan -> ilk satır
  |  etag known_etag'e eşit mi ?  evet: gövde boş kalır
  |                               hayır: sorgu 2 gövdeyi okur
  v
  yok             -> 404 no_content
  gövde boş       -> 304, ETag + Cache-Control: no-cache başlıkları, sayılmaz
  gövde var       -> usage::meter().add_read(game_id, bayt), 200 + aynı başlıklar
```

### 2.2 Panel yazması: save

```
POST /api/game/content/save {gameId, texts?, config?, languages?, defaultLanguage?}
  |
panel_save -> panel_body: JSON nesnesi mi? giriş yapılmış mı? oyunun sahibi mi?  (400 / 401 / 404)
  |
content::save
  1. her şeyi doğrula (veritabanı yok)           -> InvalidKey / InvalidLanguage / InvalidValue / TooLarge
  2. Transaction + lock_settings (satır kilidi) ; before = content_bytes
  3. diller / varsayılan dil UPDATE
  4. metin yaması: null anahtarları sil, upsert birleştir, null dilleri temizle
  5. yapılandırma yaması: null anahtarları sil, upsert
  6. anahtarları say                             -> TooManyKeys   (geri alınır)
  7. usage::fits_plan(before, after)             -> StorageFull   (geri alınır)
  8. changed = true ; commit
  |
200 + taze taslak JSON      (ya da enum değerine göre error_response)
```

### 2.3 Panel yazması: publish, rollback, delete

```
publish:  kilit -> taslağı oku -> Empty? -> last_version+1 -> sürüm INSERT
          -> her dil için: gövdeyi kur, > kMaxBundleSize ? TooLarge ; bundle INSERT (etag = sha256 ilk 32 hex)
          -> live_version = yeni, changed = false, <= yeni - kKeptVersions sürümlerini sil (bundle'lar cascade)
          -> fits_plan ? commit : StorageFull
rollback: kilit -> sürüm var mı? -> live_version = v, changed = true -> commit
delete:   kilit -> canlı mı? Live -> DELETE ... RETURNING -> yoksa NoSuchVersion -> commit (bundle'lar cascade)
```

Her rota başarıda taze bir `draft(...)` JSON'u ile cevap verir, böylece panelin ikinci bir çağrıya ihtiyacı kalmaz.

## 3. Durum ve nerede durduğu

Modül bellekte hiçbir şey tutmaz. Önbellek (cache), global değişken ya da thread yoktur. Tüm durum PostgreSQL içindedir (tablolar `backend/migrations/128_content.sql` ile, depolama sayımı `143_content_storage.sql` ve `177_count_by_statement.sql` ile yapılır).

| Tablo | Ne tutar | Not |
|---|---|---|
| `content_settings` | Oyun başına bir satır: `languages` (metin dizisi, varsayılan `{en}`), `default_language`, `live_version` (varsayılan 0), `last_version`, `changed` | `lock_settings` tarafından ilk kullanımda oluşturulur. Kilit bu satırdır. |
| `content_texts` | Taslak metinler: `game_id`, `key`, `"values"` jsonb (dilden metne), `updated_at` | |
| `content_config` | Taslak yapılandırma: `game_id`, `key`, `type` (CHECK: bool, int, float, string, json), `value` jsonb | |
| `content_versions` | Sürüm satırları: numara, varsayılan dil, sayılar, `created_at` | Depolamaya sayılmaz |
| `content_bundles` | `game_id`, `version`, `language`, `body`, `etag` | Sürümlere `ON DELETE CASCADE` yabancı anahtarı |
| `game_storage.content_bytes` | Metin, yapılandırma ve bundle baytları | Üç tablodaki tetikleyicilerle, ifade başına bir kez tutulur; modül yalnızca okur |

Dosya ve nesne deposu (Kura) kullanılmaz. Özelliğin belge sayfası bir SQL satırıdır (`129_content_docs.sql`).

## 4. Thread'ler ve kilitler

- İstemci rotası `add_client_route` ile çalışır (modu orada belirlenir; bu modülden belli değil). Beş panel rotası `RouteMode::Blocking` ile kaydedilir, yani ağ döngüsünde değil işçi thread'lerinde çalışırlar.
- Her thread `db::thread_connection()`, yani kendi veritabanı bağlantısını kullanır. Modül bağlantıyı thread'ler arasında paylaşmaz ve mutex tutmaz.
- Tek kilit bir PostgreSQL satır kilididir: `lock_settings` önce `INSERT ... ON CONFLICT DO NOTHING`, sonra oyunun `content_settings` satırında `SELECT ... FOR UPDATE` yapar. `save`, `publish`, `rollback`, `delete_version` hepsi önce bunu alır. Aynı oyundaki iki yazıcı sıraya girer. Farklı oyunların yazıcıları birbirini engellemez.
- `live_bundle` ve `draft` kilit almaz. `live_bundle` transaction olmadan iki sorgu çalıştırır; aralarına giren bir publish boş gövde bırakabilir (304 olarak cevaplanır, zararsızdır; istemci sonra yine sorar).
- Kilit tutulurken hiçbir callback çalışmaz; modül kilit içinde SQL ve `usage::fits_plan` dışında hiçbir şey çağırmaz.

## 5. Nasıl bozulur ve nasıl düzelir

- **Transaction içinde erken dönüş = rollback.** `Transaction` açıldıktan sonraki her hata (`TooManyKeys`, `StorageFull`, `TooLarge`, varsayılan için `InvalidLanguage`) `commit()` çağırmadan döner. Taslak ya da yeni sürüm hiç olmamış gibi yok olur. `last_version` da geri alınır.
- **Veritabanından önce doğrulama.** `save` transaction açmadan önce tüm girdiyi kontrol eder, bu yüzden kötü bir istek veritabanı işi yapmaz.
- **Veritabanı istisnaları.** Modül bunları yakalamaz. Yönlendirici `DatabaseError` hatasını 503 `database_unavailable` (PostgreSQL yoksa) ya da 500 `internal_error` yapar. Açık bir `Transaction` yıkıcısında geri alır.
- **Ortada çökme.** PostgreSQL bitmemiş transaction'ı geri alır. Yarım yayınlanmış sürüm olmaz.
- **Kötü yayını geri alma.** Yanlışlıkla bir yayın canlı olduysa `rollback` eski bir sürümü yeniden canlı yapar (taslağa dokunulmaz, `changed` true olur).
- **Eski cevaplar.** İstemciler etag değişene kadar eski gövdeyi tutar. Rollback sonrası etag eski sürümün etag'ine döner.

## 6. Güvenlik sınırları

| Kim | Neye güvenilir | Ne kontrol edilir |
|---|---|---|
| Oyun istemcisi | Hiçbir şeye | Oyun anahtarı ve modül anahtarı (`request_access`), hız/yasak kapısı (`check_gate`), `language` sorgusu temizlenir ve yalnızca değer olarak kullanılır |
| Panel kullanıcısı | `auth::request_user` ile oturum çerezi | JSON içerik tipi (`auth::is_json`), gövde nesne mi, `gameId` UUID şeklinde mi (`is_uuid`), kullanıcı oyunun sahibi mi (`games::find_game`); yabancı biri 404 `game_not_found` alır |
| MCP / OAuth | `src/oauth/oauth.cpp` içindeki izin | Aynı panel rotaları, aynı kontroller |
| Saklanan veri | Veritabanı | `jsonb` sütunlar, yani yeniden ayrıştırma başarısız olmamalı |

Girdi kontrolleri: `valid_key` (1 ile 128 karakter, harf, rakam, `_`, `.`, `-`, ilki harf ya da rakam), `valid_language` (küçük harfli 2 ya da 3 harfli taban, 2 ile 8 harf/rakamlık parçalar, en fazla 20 karakter), `known_type`, `fits` (değer tipine uyar, kayan noktalar sonlu), boyut sınırları. Değerler SQL'e bağlama parametresi olarak gider; tek istisna `pg_array`'dir: tırnaksız bir dizi değişmezi kurar ve yalnızca diller `valid_language` geçtiği için güvenlidir. `split_array` girdisinin PostgreSQL'den geldiğine güvenir.

Bundle içinde gizli bir şey yoktur: anahtarı olan her oyun kendi canlı içeriğini okuyabilir. Taslak içerik istemcilere asla sunulmaz.

## 7. Başarım ve sınırlar

| Sınır | Değer |
|---|---|
| `kMaxTexts` | oyun başına 5000 metin anahtarı |
| `kMaxConfig` | oyun başına 500 yapılandırma anahtarı |
| `kMaxLanguages` | 50 dil |
| `kMaxTextSize` | metin başına 4 KiB |
| `kMaxConfigSize` | yapılandırma değeri başına 16 KiB (JSON dökümü) |
| `kMaxBundleSize` | sürüm başına dil başına 2 MiB |
| `kKeptVersions` | 50 sürüm |
| anahtar / dil / etag | 128 / 20 / 32 karakter (`content.cpp` içindeki özel sabitler) |

- Okuma ucuzdur: bir join sorgusu, ek olarak yalnızca etag farklıysa bir gövde sorgusu. İstemci başlangıçlarının çoğu 304 ile biter ve gövde okumaz.
- Yayın tüm taslağı belleğe okur ve dil başına bir gövde kurar, bu yüzden maliyet anahtar sayısı çarpı dil sayısıyla büyür. Yapılandırma her dil bundle'ında tekrarlanır.
- Depolama: saklanan her sürüm tüm bundle'larını tutar, yani bundle boyutunun 50 katına kadar cloud saves'e sayılır.
- Bu modülde süreç içi önbellek yoktur. (Belirsiz: üstteki bir katmanın `GET /api/content` cevabını önbelleğe alıp almadığı.)

## 8. Nasıl test edilir

- `backend/tests/e2e/content.py` (çalışan backend'e karşı Python uçtan uca test):
  - `test_content`: tüm yaşam: erişim hataları, doğrulama hataları (anahtar, dil, değer, boyut, tip, dil listesi), reddedilen save'in atomikliği, save, publish, dil geri dönüşü, etag ve 304, zayıf etag, dil/anahtar silme, ikinci sürüm, rollback, sürüm silme, sürüm numarasının tekrar kullanılmaması, varsayılan dil değişimi.
  - `test_content_module`: modül olarak content (varsayılanlar, yalnızca HTTP, hız kuralları 429, ip yasağı/izni 403, `sdkAccess` kapalı).
  - `test_content_storage`: taslak ve bundle'lar `game_storage.content_bytes` içinde sayılır, silme baytları boşaltır, plan dolunca 403 `storage_full`.
  - Yardımcı: `draft_texts(owner, game_id)`.
- `backend/tests/e2e/native.py` içerik yayınlar ve native SDK ile okur.
- SDK tarafı: `SDKs/web/test/content.test.mjs`.
- Test rehberi: [backend-tests](../../../guide/tr/backend-tests/README.md). Modülün kendi C++ birim testi yoktur (belirsiz: `backend/tests` içinde bulunamadı).

## 9. Nasıl eklenir ya da değiştirilir

1. **Yeni yapılandırma tipi** (örneğin `color`): `content.cpp` içinde `known_type` fonksiyonuna ekleyin ve `fits` fonksiyonuna bir dal ekleyin. `type` sütununda migration 128'de CHECK vardır, bu yüzden sonraki numarayla yeni bir migration ekleyin (128'i asla düzenlemeyin). Paneli ve belgeleri güncelleyin.
2. **Sınırı değiştirmek**: `content.hpp` içindeki sabitleri düzenleyin. Plan depolamasını ve indirme boyutunu düşünün.
3. **Yeni panel işlemi**: `content.cpp` içinde önce `Transaction`, sonra `lock_settings` olan bir fonksiyon yazın, `content.hpp` içinde bildirin, gerekirse bir enum değeri ekleyin, `publish_answer` içinde (ya da `Save` switch'inde) eşleyin, `routes.cpp` içinde `panel_body` ya da `panel_version` kullanan bir işleyici ekleyin, `add_routes` içinde `RouteMode::Blocking` ile kaydedin. MCP veya OAuth ulaşacaksa rotayı ve iznini `src/oauth/oauth.cpp` dosyasına da ekleyin.
4. **Dil geri dönüşünü değiştirmek**: `live_bundle` içindeki seçimi ve `content.hpp` içindeki yorumu düzenleyin, sonra `tests/e2e/content.py` dosyasını güncelleyin.
5. **İstemci cevabına alan eklemek**: `publish` içinde kurulan gövdeyi değiştirin. Eski bundle'lar yeniden yayınlanana kadar eski şeklini korur.
6. **Sütun ya da tablo eklemek**: sonraki numarayla yeni migration. Depolamaya sayılacaksa migration 177 gibi ifade başına tetikleyiciler ekleyin.
7. Her özellik için `CHANGELOG.md` dosyasında Unreleased altına bir satır ekleyin.
