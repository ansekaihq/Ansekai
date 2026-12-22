# frontend-dashboard-game-content: modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir. Web paneli ("dashboard"), `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Bu modül panelin tek bir sayfasıdır: bir oyunun **Content** sayfası, adresi `/dashboard/games/<gameId>/content`.

Bu sayfada oyun sahibi **metinleri** (her anahtar için her dilde bir yazı, örneğin `menu.play`) ve **config'i** (türü olan uzak ayarlar, örneğin `shop.gem_price` = 100) düzenler. Düzenlemeler bir **taslağa (draft)** gider. Sadece **Publish** numaralı bir **sürüm (version)** üretir ve oyuncular onu bir sonraki açılışta alır. Eski bir sürümü yeniden canlı yapabilir (rollback) ya da canlı olmayan bir sürümü silebilirsiniz.

Modülün kendi saklama veya doğrulama mantığı yoktur. `/api/game/content/...` backend route'larının üstünde ince bir ekrandır.

## Sistemde nerede durur

```
tarayıcı --> Next.js page.tsx (sunucu)  --> @/lib/auth içinden getGame()
               |
               +--> ContentEditor (istemci, content-editor.tsx)
                       |  fetch GET/POST /api/game/content/...
                       v
               next.config.ts rewrite /api/:path* --> backend (C++, Ansekai/backend/src/content/routes.cpp)
```

- Onu kim çağırır: kişi bir oyunun Content sekmesini açınca Next.js yönlendirmesi. Oyun menüsü (`../game-menu.tsx`) ona bağlanır.
- O neyi çağırır: `getGame` (sunucu tarafı), `../module-settings` içinden `ModuleSettings`, ortak arayüz parçaları `ConfirmDialog` ve `Select`, `@/lib/format` içinden `timeAgo` ve backend route'ları `GET /api/game/content`, `POST /api/game/content/save|publish|rollback|versions/delete`.
- Backend tarafı `Ansekai/backend/src/content/ARCHITECTURE.md` içinde anlatılır.

Sözler: **main** = paneli ve API'yi sunan merkezi Ansekai sunucusu. **draft** = sunucudaki düzenlenebilir kopya. **live** = oyuncuların aldığı sürüm.

## Dosyalar

| Dosya | Ne tutar | Bölüm ve bağlantı |
|---|---|---|
| `page.tsx` | Sunucu sayfası: `metadata`, `Content`, `ContentPage` | [part-1](part-1.md#dosyalar) |
| `content-editor.tsx` | Tüm istemci editörü: tipler, desenler, CSV yardımcıları, `TextCell`, `ConfigRow`, `ContentEditor` | [part-1](part-1.md#dosyalar) |
| `content.module.css` | CSS modülü `own`: anahtar ve dil ekleme formları, dil çubuğu, tablo, config satırları, sürüm listesi, boş durumlar, araç çubuğu ve filtrelerin stilleri | [part-1](part-1.md#bu-bölüm-nedir) (yalnız kullanımı anılır) |
| `ARCHITECTURE.tr.md` | Modülün mimarisi | [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/[gameId]/content/ARCHITECTURE.tr.md) |

## Temel kavramlar

- **Draft ve publish**: her düzenleme hemen taslağa kaydedilir; Publish'e kadar oyuncu bir şey görmez.
- **Version ve live**: her publish N numaralı sürümü yapar. Biri canlıdır. Rollback eskisini canlı yapar; taslak korunur.
- **Sunucu cevabı taslağın tamamıdır**: her POST'tan sonra editör `draft` state'ini cevapla değiştirir. Ekrandaki tüm sayılar her render'da ondan hesaplanır.
- **Yedek dil**: varsayılan dil. Oyuncu önce kendi dilini, sonra lehçesi olduğu dili, sonra varsayılanı alır.
- **Boş metin silmek demektir**: boş hücreyi kaydetmek o dil için `null` gönderir.
- **CSV içe aktarma asla silmez**: boş hücreler atlanır; satırlar 1000'erlik gruplarla gider.
- **Buradaki doğrulama sadece kolaylık içindir**: `languagePattern` ve `keyPattern` kullanıcıya yardım eder, asıl kontrol backend'dedir.

## Yeni biri için okuma sırası

1. Bu README, sonra [part-1](part-1.md) içindeki "Bu bölüm nedir" ve akış şeması.
2. `page.tsx` (43 satır, kolay).
3. `content-editor.tsx` içindeki küçük yardımcılar: `readValue`, `shownValue`, `parseCsv`, `csvCell`.
4. `TextCell` ve `ConfigRow`, sonra `ContentEditor` (önce `send`).
5. Akışlar, hata durumları ve tarifler için [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/[gameId]/content/ARCHITECTURE.tr.md).
