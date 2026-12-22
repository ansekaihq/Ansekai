# frontend-app-root: mimari

Kapsam: `Ansekai/frontend/src/app` içindeki `page.tsx`, `layout.tsx`, `robots.ts`, `not-found.tsx`, `error.tsx`. Sembol ayrıntıları: [part-1](../../../guide/tr/frontend-app-root/part-1.md). Dizin: [README](../../../guide/tr/frontend-app-root/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve nasıl konuşurlar

- `layout.tsx` her sayfayı sarar: yazı tipleri, `Suspense` içinde `SmoothScroll` ve `IrisTransition`, sonra çocuklar, sonra `CookieNotice`.
- `page.tsx` açılış sayfasıdır. `LandingPage` -> `Suspense` -> `SiteLanding` -> `StructuredData` + `Landing`. `generateMetadata` `<head>` kısmını doldurur.
- `robots.ts` `/robots.txt` isteğine cevap verir.
- `not-found.tsx` ve `error.tsx` ikisi de `LostPage` (`components/site/lost-page`) çizer, içine bir "çıkış yolları" listesi verir.
- Kullandıkları yardımcılar: `getSite`, `siteOrigin` (`src/lib/site.ts`), `landingContent` (`src/lib/landing.ts`), `publicOffers`, `listed`, `monthlyPrice` (`src/lib/listing.ts`), `plans`, `crew` (`src/lib/site-data`), `dictionaries` (`src/lib/i18n`).

## Ana veri akışları

Açılış sayfası çizimi:

```
GET /  -> server.mjs x-ansekai-client koyar -> proxy.ts kapısı -> app/page.tsx
  SiteLanding:
    Promise.all( getSite()  -> backend /api/site
               , publicOffers(client) -> backend /api/billing/offers, no-store )
    landingContent(language, site.content)
    listed(site) ? <StructuredData/> : hiçbir şey
    <Landing content docsUrl language offers/>
```

Arama botu:

```
GET /robots.txt -> robots(): getSite + siteOrigin + landingContent
   public değil || landing yok || !seo.visible -> Disallow: /
   değilse Allow: /, Disallow: /api/ /dashboard /login /setup, Sitemap + Host
```

Hatalar:

```
bilinmeyen adres -> NotFound -> Suspense( yedek: İngilizce Lost )
                                  -> InLanguage: getSite -> sitenin dilinde Lost (+ docs yolu)
rota çizimi hata verir  -> error.tsx (istemci, useWords) -> LostPage warm
yerleşim hata verir     -> global-error.tsx (kendi <html>)   (bu modülde değil)
```

## Durum ve nerede durduğu

- Kendi durumu yok. Veritabanı, yazılan dosya veya bellek önbelleği yok.
- Site ayarları ve fiyat teklifleri backend'de durur ve her çizimde çekilir (teklifler `cache: "no-store"` kullanır; `fetchSite` önbellekliyor mu belirsiz, `src/lib/site-fetch.ts`'e bak).
- Yazı tipleri `app/fonts/` içindeki dosyalardır (`fredoka-*.woff2`), `next/font/local` paketler.
- `page.tsx` içindeki koda gömülü tasarım verisi: `gaugeFills`, `slotScenes`, sahte Panel önizleme sayıları, eşleşme örneği, 52 B ve 14 B çubukları, 32 tik çubuğu.

## Thread ve kilitler

Bu kodda yok. Server component'ler async fonksiyonlardır, `Promise.all` ile paralel bekler. `error.tsx` tarayıcıda çalışır.

## Nasıl bozulur, nasıl toparlanır

- Rota çizerken hata olursa `error.tsx` görünür; "yeniden dene" düğmesi Next.js'in verdiği `retry` fonksiyonunu çağırır.
- Kök yerleşimde hata olursa `global-error.tsx` görünür.
- Bilinmeyen adreste `not-found.tsx` görünür. `getSite()` yavaşsa önce İngilizce yedek görünür.
- Site özel veya listelenmemişse `robots.ts` ve `generateMetadata` ikisi de "indeksleme" der.
- Adminin boş bıraktığı satırlar atılır (boş alıntı veya isimli hikayeler). Adminde gizlenen bölüm hiç çizilmez.
- (belirsiz: backend kapalıyken `getSite()` ne döndürür; `src/lib/site-fetch.ts` içindeki `fallbackSite`'a bak.)

## Güvenlik sınırları

- Adminin yazdığı kelimelere güvenilmez. `StructuredData` her `<` karakterini `<` yapar, böylece bir kelime script etiketini kapatamaz. Bunu koru.
- Dışarı giden bağlantılar `target="_blank"` ile `rel="noopener noreferrer"` kullanır.
- `robots.ts` `/api/`, `/dashboard`, `/login`, `/setup` yollarını gizler. Bu sadece botlardan rica eder; gerçek erişim denetimi `proxy.ts` içindedir.
- `error.tsx` `error` nesnesini kullanmaz, bu yüzden hata metni sayfaya sızmaz.
- İstemci adresi başlığı `x-ansekai-client`'i `server.mjs` koyar ve fiyat teklifleri için backend'e iletilir.

## Performans sınırları

- İki backend çağrısı paralel çalışır ama açılış ikisini de bekler.
- Sayfa büyük (tek uzun `Landing` bileşeni); listeler `index % length` kullanır, kaç öğe olursa olsun güvenlidir.
- Resimler `next/image` kullanır; demo resmi `unoptimized`'dır.

## Nasıl test edilir

Bu modülü kapsayan test dosyası yok (`frontend` içindeki tek testler Kumi ile ilgili `src/lib/kumi/layout.test.ts`, `import.test.ts`, `compile.test.ts`). (belirsiz: başka yerde çalışan bir tarayıcı e2e testi.)

## Nasıl eklenir / değiştirilir

- Yeni açılış bölümü: bloğunu `visible` ile birlikte `src/lib/landing.ts` içindeki içerik tipine ve varsayılanlara ekle (ve admin editörüne), gerekirse yazıları `src/lib/i18n`'e, sonra `Landing` içine `{c.x.visible && (<section id="x">)}` bloğu, stilleri `page.module.css`'e, istersen nav bağlantısını (aynı `visible` kontrolüyle).
- 404 veya hata sayfasına yeni çıkış yolu: `not-found.tsx` içindeki `Lost`'ta veya `error.tsx`'te `ways` listesine bir öğe ekle, yazıları `dictionaries[...].lost` içine koy.
- Bot kuralları: `robots.ts` içindeki `disallow` listesini düzenle.
- Yazı tipi veya telefon çubuğu rengi: `layout.tsx` içindeki `display`, `body`, `viewport`.
- Arama fiyatlarına yeni plan: kimliğini `StructuredData` içindeki `sellable` listesine ekle (`PlanId` olmalı).
- "Listed" kuralını değiştirmek: `generateMetadata`, `robots` ve `listed` üçünü birlikte değiştir.
