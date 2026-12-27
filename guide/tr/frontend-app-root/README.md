# frontend-app-root: açılış sayfası ve app/ klasörünün kök dosyaları

## Nedir, basitçe

Ansekai, çok oyunculu oyunlar için bir backend ve bir web paneli. Panel, `Ansekai/frontend` içindeki bir Next.js uygulaması (React, App Router). App Router'da `frontend/src/app` altındaki her klasör bir adres olur. `layout.tsx`, `error.tsx`, `not-found.tsx`, `robots.ts` gibi özel dosyaların sabit görevleri vardır.

Bu modül `app/` klasörünün köküdür. İçinde şunlar var:

- `/` adresindeki herkese açık açılış sayfası (`page.tsx`),
- her sayfayı saran yerleşim (`layout.tsx`),
- `/robots.txt` kuralları (`robots.ts`),
- "sayfa bulunamadı" ekranı (`not-found.tsx`),
- "bir şey bozuldu" ekranı (`error.tsx`).

Açılış sayfasında neredeyse hiç yazı yok. Yazılar, adminin düzenlediği bir içerik nesnesinden gelir ve her bölüm gizlenebilir. Sayfa sadece neyin gösterileceğine karar verir.

## Sistemde nerede durur

```
tarayıcı / tarayıcı-bot / Caddy
        |
   server.mjs + src/proxy.ts   (kapı, frontend-root modülüne bak)
        |
   src/app (bu modül)
        |-- getSite(), siteOrigin()          src/lib/site.ts -> backend GET /api/site
        |-- publicOffers()                   src/lib/listing.ts -> backend GET /api/billing/offers
        |-- landingContent(), heroScenes(), plans   src/lib içinde
        |-- bileşenler: Landing bölümleri, LostPage, SmoothScroll, IrisTransition, CookieNotice
```

Kim çağırır: sadece Next.js (rotalar ve özel dosyalar). Bu modül yukarıdaki lib yardımcılarını ve arayüz bileşenlerini çağırır. C++ backend ile doğrudan konuşmaz, sadece o yardımcılar üzerinden.

## Dosyalar

| Dosya | Ne içerir | Nerede |
|---|---|---|
| `error.tsx` | Bir rotanın istemci hata sayfası, `LostPage` ile yeniden dene, ana sayfa, panel | [part-1](part-1.md) |
| `layout.tsx` | `display` ve `body` yazı tipleri, `metadata`, `viewport`, `pictures` (resim yer tutucularının betiği), `RootLayout` | [part-1](part-1.md) |
| `not-found.tsx` | 404 sayfası: `NotFound`, `components/site` içindeki `MissingPage`'i gösterir | [part-1](part-1.md) |
| `page.tsx` | Açılış: `Landing`, `gaugeFills`, `slotScenes`, `generateMetadata`, `StructuredData`, `SiteLanding`, `LandingPage` | [part-1](part-1.md) |
| `robots.ts` | `/robots.txt` için `robots()` | [part-1](part-1.md) |

Bu modülde olmayan ama yanında duran dosyalar: `global-error.tsx` (kök yerleşimdeki hata, kendi `<html>` etiketini getirir), `manifest.ts` (ana ekrana eklenen uygulama bilgisi, `/dashboard` ile başlar), `globals.css` (tema değişkenleri, ortak öğeler, resimlerin yer tutucuları), `page.module.css` (açılış stilleri), `icon.svg` ve rota klasörleri (`dashboard`, `login`, `setup`, `connect`, `[admin]`, `engines`, `compare`, `guides`, yasal sayfalar, `llms.txt`, `sitemap.xml`, `sitemaps`, `share-image`).

## Temel kavramlar

- **Site**: `getSite()` ile gelen site ayarları nesnesi (dil, içerik, public bayrağı, docs adresi).
- **Landing content**: `landingContent(language, site.content)` sonucu. Adminin yazıları ile varsayılanların birleşimi. Her bölüm bir blok, her blokta bir `visible` bayrağı.
- **Sahne**: başlığın arkasında duran şey, bir resim ve videosu. `lib/hero.ts` listeyi yöneticinin kaydettiğinden kurar, sayfadaki bir betik bu ziyaretin sahnesini seçer.
- **Listed (listelenmiş)**: Site arama motorlarına ancak public, landing'i açık ve `seo.visible` açıksa gösterilir. Üç yer bunu kontrol eder (`generateMetadata`, `robots`, `listed`).
- **Server component**: Sunucuda çalışan React kodu. `SiteLanding` async'tir ve veriyi bekler.
- **Suspense**: Async bir parça yüklenirken yedek bir görünüm gösterir.
- **JSON-LD**: Arama motorları için `<script type="application/ld+json">` içindeki bilgiler.
- **Reveal / TiltCard / ScrollWorld**: Kaydırınca beliren ve eğilen hareket bileşenleri.

## Yeni biri için okuma sırası

1. `layout.tsx` (küçük, her şeyi neyin sardığını gösterir).
2. `robots.ts` ("listed" kuralını gösterir).
3. `not-found.tsx` sonra `error.tsx` (`LostPage` kullanan iki dosya).
4. `page.tsx`: önce en alttaki `LandingPage` ve `SiteLanding`, sonra `generateMetadata`, `StructuredData`, en son uzun `Landing`.
5. Akışlar, hata durumları ve tarifler için [ARCHITECTURE.tr.md](../../../frontend/src/app/ARCHITECTURE.tr.md).

İngilizce: [README.md](../../en/frontend-app-root/README.md).
