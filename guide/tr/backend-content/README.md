# backend-content: çok dilli metinler ve uzaktan yapılandırma

## Bu modül nedir

Ansekai bir oyun backend platformudur. Oyun geliştiricisi oyununu bir web panelinden yönetir. **content** modülü her oyuna iki şey verir:

- **Birçok dilde metinler.** Örneğin `menu.play` anahtarı İngilizcede "Play", Türkçede "Oyna" olur.
- **Uzaktan yapılandırma (remote config).** `max_lives = 3` gibi adlı değerler. Geliştirici bunları yeni bir oyun sürümü yayınlamadan değiştirir.

Çalışma biçimi "önce taslak, sonra yayın":

1. Geliştirici panelde bir **taslağı (draft)** düzenler. Oyuncular henüz hiçbir şey görmez.
2. Geliştirici yayınla düğmesine basar. Taslak numaralı bir **sürüme (version)** dondurulur ve bu sürüm **canlı (live)** olur.
3. Oyun istemcisi canlı sürümü kendi dilinde ister ve tek bir JSON cevabı alır. Cevapta bir **etag** (gövdenin kısa parmak izi) vardır. İstemci bir sonraki sefer etag'i geri yollar. Sürüm değişmediyse sunucu gövdesiz `304` verir.

Kod küçüktür: iki kaynak dosya ve iki başlık dosyası.

## Sistemde nerede durur

```
Panel (yönetim sitesi, giriş yapmış sahip) --HTTP--> content rotaları --> content.cpp --> PostgreSQL
Oyun SDK'sı (web, native, Godot, Unity) --HTTP GET /api/content--> content rotaları --> content.cpp --> PostgreSQL
MCP araçları (read_content, save_content, ...) --> aynı panel rotaları (bkz. backend/src/mcp/mcp.cpp)
```

- **Kim çağırır.** `src/main.cpp` başlangıçta `ansekai::content::add_routes` fonksiyonunu bir kez çağırır. Sonra HTTP yönlendirici (router) işleyicileri çağırır. Panel ve MCP sunucusu (`src/oauth/oauth.cpp` içinde listelenen `data:read` ve `data:write` OAuth izinleriyle) panel rotalarını kullanır. Oyun SDK'ları `GET /api/content` rotasını kullanır.
- **Neyi çağırır.** `db::Database` ve `db::Transaction` (PostgreSQL), `auth::sha256_hex` (etag), `usage::fits_plan` ve `usage::meter()` (depolama sınırı ve okuma sayımı), `players::request_access`, `players::check_gate` ve `players::add_client_route` (oyun anahtarı, hız/yasak kapısı), `auth::request_user` (giriş yapmış kullanıcı) ve `games::find_game` (bu kullanıcı oyunun sahibi mi).
- **Diğerleri gibi bir modül.** "content", oyun modüllerinden biridir (`src/games/modules.cpp` içindeki `kModules`). Yalnızca HTTP'dir (`games::http_only`), yani WebSocket, WebTransport, TCP ya da UDP kipi yoktur.

## Bilmeniz gereken kelimeler

- **Ansekai**: tüm platform. **Tsunagi**: altındaki io_uring ağ motoru. **Kura**: nesne deposu. **Kumi**: görsel ve Luau betik sistemi. Content modülü bunların hiçbirini kullanmaz; düz HTTP ve SQL'dir.
- **Panel**: Ansekai web yönetim sitesi. **game_id**: bir oyunun UUID'si. **Oyun anahtarı (game key)**: oyun istemcisinin hangi oyun olduğunu kanıtlamak için gönderdiği gizli değer.
- **Taslak (draft)**: düzenlenebilen kopya (`content_texts`, `content_config`, `content_settings` tabloları).
- **Sürüm (version)**: taslağın dondurulmuş, numaralı kopyası. **Canlı sürüm**: oyuncuların aldığı sürüm.
- **Bundle**: bir sürümün tek bir dili; JSON metni olarak önceden hazırlanıp saklanır, bu yüzden sunmak düz bir okumadır.
- **Etag**: bir bundle gövdesinin SHA-256 değerinin ilk 32 hex karakteri.
- **Transaction**: veritabanı koruyucusu. `commit()` olmadan çıkarsanız tüm değişiklikler geri alınır.
- **Cloud saves / plan depolaması**: oyunun planının depolama sınırı. Content de buna sayılır.

## Dosyalar

| Dosya | Ne tutar | Rehberde nerede |
|---|---|---|
| `backend/include/ansekai/content/content.hpp` | Sınırlar, `Save` ve `Publish` enum'ları, `Bundle`, fonksiyon bildirimleri | [bölüm 1](part-1.md#ansekaibackendincludeansekaicontentcontenthpp--herkese-açık-tipler-sınırlar-ve-fonksiyon-listesi) |
| `backend/include/ansekai/content/routes.hpp` | `add_routes` bildirimi | [bölüm 1](part-1.md#ansekaibackendincludeansekaicontentrouteshpp--rotaları-kaydeden-tek-fonksiyon) |
| `backend/src/content/content.cpp` | Tüm mantık ve SQL: doğrulama, `draft`, `save`, `publish`, `rollback`, `delete_version`, `live_bundle` | [bölüm 1](part-1.md#ansekaibackendsrccontentcontentcpp--tüm-içerik-mantığı-ve-sql) |
| `backend/src/content/routes.cpp` | İstemci rotası ve beş panel rotası için HTTP işleyicileri | [bölüm 1](part-1.md#ansekaibackendsrccontentroutescpp--istemciler-ve-panel-için-http-işleyicileri) |

[Bölüm 1](part-1.md) içindeki diğer başlıklar: [nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır), [ayarlar ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar), [dikkat edilmesi gerekenler](part-1.md#dikkat-edilmesi-gerekenler), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir).

Tabloları oluşturan migration'lar: `backend/migrations/128_content.sql` (tablolar), `129_content_docs.sql` (Content belge sayfası), `143_content_storage.sql` (depolama sayımı) ve `177_count_by_statement.sql` (bugünkü tetikleyicileri). Modülün mimarisi [ARCHITECTURE.tr.md](../../../backend/src/content/ARCHITECTURE.tr.md) dosyasındadır. e2e testi `backend/tests/e2e/content.py` dosyasıdır.

## Ana kavramlar

- **Önce taslak, sonra yayın.** Düzenlemeler yayına kadar oyunculara ulaşmaz.
- **Sürüm numaraları yalnızca büyür.** `last_version` geri gitmez, bu yüzden silinmiş bir numara yeniden kullanılmaz. En fazla 50 sürüm saklanır (`kKeptVersions`).
- **Oyun başına bir kilit.** Her yazıcı önce oyunun `content_settings` satırını kilitler; böylece aynı oyunda iki panel işlemi birlikte çalışmaz.
- **Dil geri dönüşü.** Aynı dil, sonra tabanı (`tr-TR` için `tr`), sonra aynı tabanın herhangi bir dili, sonra varsayılan dil. Bir dilde eksik metin, yayın sırasında varsayılan dilin metniyle doldurulur.
- **Etag ve 304.** İstemci gövdeyi ve etag'i saklar. Aynı etag demek `304`, gövde yok, okuma sayılmaz demektir.
- **Depolamayı veritabanı sayar.** İfade başına çalışan tetikleyiciler (migration 143 ve 177) `game_storage.content_bytes` değerini tutar; kod yalnızca `usage::fits_plan` ile önce ve sonrayı karşılaştırır.

## Yeni başlayan için okuma sırası

1. [Bu bölüm nedir](part-1.md#bu-bölüm-nedir) ve [nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır).
2. [content.hpp](part-1.md#ansekaibackendincludeansekaicontentcontenthpp--herkese-açık-tipler-sınırlar-ve-fonksiyon-listesi): sınırlar ve sonuç enum'ları.
3. [content.cpp](part-1.md#ansekaibackendsrccontentcontentcpp--tüm-içerik-mantığı-ve-sql): önce doğrulayıcıları, sonra `save`, `publish`, `live_bundle` fonksiyonlarını okuyun.
4. [routes.cpp](part-1.md#ansekaibackendsrccontentroutescpp--istemciler-ve-panel-için-http-işleyicileri): sonuçların HTTP kodlarına nasıl döndüğünü görün.
5. [Dikkat edilmesi gerekenler](part-1.md#dikkat-edilmesi-gerekenler) ve [nasıl değiştirilir](part-1.md#nasıl-değiştirilir).
6. Bütün resim için [ARCHITECTURE.tr.md](../../../backend/src/content/ARCHITECTURE.tr.md), sonra `backend/tests/e2e/content.py`.
