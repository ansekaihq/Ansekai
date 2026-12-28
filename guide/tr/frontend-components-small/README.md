# frontend-components-small: dizin

## Bu modül nedir

Ansekai, bu deponun oyun backend platformudur. Web sitesi ve paneli (oyun sahibinin oyununu yönettiği kontrol ekranı) `Ansekai/frontend` içindeki bir Next.js ve React uygulamasıdır. Bu modül, `Ansekai/frontend/src/components` altındaki altı küçük bileşen klasörüdür:

- `billing`: harcama limitini gösteren ve değiştiren tek bir kart.
- `legal`: çerez bildirimi, yasal belge bağlantıları ve ortak yasal sayfa.
- `motion`: sayfa geçişi, kaydırınca belirme, yumuşak kaydırma, eğilen kart.
- `pages`: motor sayfalarının, karşılaştırmaların ve rehberlerin şablonu, kullandığı sürgü ve açılır kutuyla birlikte, ve sitenin alt kısmı.
- `ui`: küçük, yeniden kullanılabilir kontroller (ok, onay kutusu, renk seçici, select, anahtar, diyalog, menü, boş bir yer...).
- `world`: açılış sayfasındaki 3B parçacık küresi.

Bunlar tek bir özellik değildir. Büyük sayfaların kullandığı küçük ortak parçalardır. Her klasör, bölüm dosyasında ayrı bir bölümdür.

## Sistemde nerede durur

```
app/layout.tsx          CookieNotice, IrisTransition, SmoothScroll bağlar
app/dashboard/layout    ReturnAfterSignIn bağlar
app/page.tsx (açılış)   ScrollWorld, Reveal, TiltCard, PageLinks kullanır
app/terms|privacy|refunds  LegalPage + legalMetadata çağırır
app/engines|compare|guides  Article + articleMetadata çağırır
hesap + oyun ayar sayfaları  SpendLimit kullanır
panel sayfaları, admin paneli  ui/* kontrollerini kullanır
        |
        v
bu modül  --çağırır-->  lib/billing, lib/legal, lib/site, lib/return-to,
                        lib/known-apps, lib/pages, lib/markdown, lib/i18n,
                        lib/color, components/site/use-language,
                        POST /api/billing/limit ve /api/billing/game-limit
```

Bu modülü sayfalar ve daha büyük bileşenler çağırır. Modül ise bazı `lib` yardımcılarını, tarayıcıyı (`localStorage`, `IntersectionObserver`, WebGL), `three` ve `lenis` kütüphanelerini ve iki billing API rotasını çağırır.

## Dosya ve bölüm haritası

Tüm ayrıntılar [part-1.md](part-1.md) içindedir.

| Dosya | Ne içerir | Bağlantı |
|---|---|---|
| `billing/spend-limit.tsx` | `SpendLimit`, `kAccountSteps`, `kGameSteps`, `problems`, `save`, `retry` | [billing](part-1.md#billing) |
| `billing/spend-limit.module.css` | kart, rozet, kullanım çubuğu stilleri | [billing](part-1.md#billing) |
| `legal/cookie-notice.tsx` | `CookieNotice`, `Notice`, `seenKey`, `close` | [legal](part-1.md#legal) |
| `legal/legal-links.tsx` | `LegalLinks` | [legal](part-1.md#legal) |
| `legal/legal-page.tsx` | `LegalPage`, `legalMetadata`, `names`, `updated` | [legal](part-1.md#legal) |
| `legal/*.module.css` | bildirim çubuğu ve yasal sayfa stilleri | [legal](part-1.md#legal) |
| `motion/iris-navigate.ts` | `irisNavigate`, `irisEvent`, `IrisRequest` | [motion](part-1.md#motion) |
| `motion/iris-transition.tsx` | `IrisTransition`, zamanlamalar | [motion](part-1.md#motion) |
| `motion/return-after-sign-in.tsx` | `ReturnAfterSignIn` | [motion](part-1.md#motion) |
| `motion/reveal.tsx` | `Reveal` | [motion](part-1.md#motion) |
| `motion/smooth-scroll.tsx` | `SmoothScroll` | [motion](part-1.md#motion) |
| `motion/tilt-card.tsx` | `TiltCard`, `maxDegrees` | [motion](part-1.md#motion) |
| `motion/*.module.css` | iris, reveal, tilt stilleri | [motion](part-1.md#motion) |
| `pages/article.tsx` | `Article`, `articleMetadata`, `articleSlugs`, `Choices`, `Part`, `Piece`, `Table`, `StructuredData` | [pages](part-1.md#pages) |
| `pages/slider.tsx` | `Slider`: aralarında tutamaçlarla iki ya da üç tarafın resimleri | [pages](part-1.md#pages) |
| `pages/fold.tsx` | `Fold`: hareketle açılan bir `details` | [pages](part-1.md#pages) |
| `pages/page-links.tsx` | `PageLinks`: açılış sayfasının ve bu sayfaların alt kısmı | [pages](part-1.md#pages) |
| `pages/*.module.css` | sayfa, sürgü, açılır kutu ve alt kısım | [pages](part-1.md#pages) |
| `ui/app-mark.tsx` | `AppMark` | [ui](part-1.md#ui) |
| `ui/arrow.tsx`, `ui/more-icon.tsx` | `Arrow`, `MoreIcon` | [ui](part-1.md#ui) |
| `ui/check.tsx` | `Check` | [ui](part-1.md#ui) |
| `ui/color-picker.tsx` | `ColorPicker`: bir renk alanı, ton, kod ve zaten kullanılan renkler | [ui](part-1.md#ui) |
| `ui/confirm-dialog.tsx` | `ConfirmDialog` | [ui](part-1.md#ui) |
| `ui/empty.tsx` | `Empty`: içinde henüz bir şey olmayan bir yer, sonraki adımla | [ui](part-1.md#ui) |
| `ui/segmented.tsx` | `Segmented` | [ui](part-1.md#ui) |
| `ui/select.tsx` | `Select`, `listHeight` | [ui](part-1.md#ui) |
| `ui/side-menu.tsx` | `SideMenu`, `icons`, `MenuLink` | [ui](part-1.md#ui) |
| `ui/switch.tsx` | `SwitchRow` | [ui](part-1.md#ui) |
| `ui/*.module.css` | her kontrol için bir stil dosyası | [ui](part-1.md#ui) |
| `world/particle-field.ts` | `buildField`, shader'lar, renkler, `terrain` | [world](part-1.md#world) |
| `world/particle-stage.tsx` | `ParticleStage` (WebGL tuvali, kare döngüsü) | [world](part-1.md#world) |
| `world/scroll-world.tsx` | `ScrollWorld`, `cuts`, `clamp` | [world](part-1.md#world) |
| `world/*.module.css` | sahne ve kaydırma pisti stilleri | [world](part-1.md#world) |

Ayrıca: [sabitler tablosu](part-1.md#ayarlar-sabitler-ve-limitler), [tuzaklar](part-1.md#tuzak-olan-yerler), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir). Mimari: [ARCHITECTURE-small.tr.md](../../../frontend/src/components/ARCHITECTURE-small.tr.md).

## Temel kavramlar

- Bileşen (component): neyin çizileceğini döndüren fonksiyon. `"use client"` dosyaları tarayıcıda çalışır.
- CSS Module: `*.module.css`, sınıf adları dosyaya özeldir.
- Overage (aşım): planın içerdiğinin üstündeki kullanım; yalnızca sahibin koyduğu limite kadar serbest. Para sent cinsindendir.
- Iris: sayfa değişirken ekranı kaplayan mürekkep dairesi.
- Azaltılmış hareket: kullanıcının `prefers-reduced-motion` ayarı; motion parçaları buna uyar.
- Node ve main: node oyunculara hizmet eder ve sitesi yoktur; bu yüzden `LegalPage` orada bulunamadı döndürür.
- Sayfanın dünyası: bir motor sayfasının, karşılaştırmanın ya da rehberin resimleri ve renkleri, `lib/pages/worlds.ts` içinden.
- Shader: ekran kartında çalışan küçük program; küre GPU üzerinde şekil değiştirir.

## Yeni biri için okuma sırası

1. [part-1.md](part-1.md) başındaki giriş ve akış şemaları.
2. `ui`: en kolay parçalar.
3. `motion`: iris, reveal, kaydırma.
4. `legal` ve `billing`: sunucuyla ya da site kurulumuyla konuşan parçalar.
5. `pages`: önce `page-links.tsx`, sonra yanında `lib/pages` ile `article.tsx`.
6. `world`: en zoru, en sonda.
7. Sonra [ARCHITECTURE-small.tr.md](../../../frontend/src/components/ARCHITECTURE-small.tr.md).

İngilizce sürüm: [../../en/frontend-components-small/README.md](../../en/frontend-components-small/README.md).
