# frontend-app-root: mimari

Kapsam: `Ansekai/frontend/src/app` içindeki `page.tsx`, `layout.tsx`, `robots.ts`, `not-found.tsx`, `error.tsx`. Sembol ayrıntıları: [part-1](../../../guide/tr/frontend-app-root/part-1.md). Dizin: [README](../../../guide/tr/frontend-app-root/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve nasıl konuşurlar

- `layout.tsx` her sayfayı sarar: yazı tipleri, `<head>` içinde gelen her resmi işaretleyen bir betik (yer tutucusu `globals.css`'te), `Suspense` içinde `SmoothScroll` ve `IrisTransition`, sonra çocuklar, sonra `CookieNotice`.
- `page.tsx` açılış sayfasıdır. `LandingPage` -> `Suspense` -> `SiteLanding` -> `StructuredData` + `Landing`. `generateMetadata` `<head>` kısmını doldurur.
- `robots.ts` `/robots.txt` isteğine cevap verir.
- `not-found.tsx` ve `error.tsx` ikisi de `LostPage` (`components/site/lost-page`) çizer, içine bir "çıkış yolları" listesi verir.
- Kullandıkları yardımcılar: `getSite`, `siteOrigin` (`src/lib/site.ts`), `landingContent` (`src/lib/landing.ts`), `publicOffers`, `listed`, `monthlyPrice`, `plansOnShow` (`src/lib/listing.ts`), `cardsOf` (`src/lib/plan-cards.ts`), `heroScenes`, `heroStyle`, `heroPick` (`src/lib/hero.ts`), `crew`, `pictureAlt` (`src/lib/site-data`).

## Ana veri akışları

Açılış sayfası çizimi:

```
GET /  -> server.mjs x-ansekai-client koyar -> proxy.ts kapısı -> app/page.tsx
  SiteLanding:
    Promise.all( getSite()  -> backend /api/site
               , publicOffers(client) -> backend /api/billing/offers, no-store )
    landingContent(language, site.content)
    listed(site) ? <StructuredData/> : hiçbir şey
    <Landing content docsUrl language offers hero/>
```

Başlığın arkasındaki sahne:

```
site.hero (sıra ve gösterilen sahneler, yönetici bir şey değiştirmediyse {})
  -> heroScenes(hero, language)     en az bir tane, hiçbir şey kaydedilmediyse sitenin kendi sahneleri
  -> bölümün içinde: <style> heroStyle | <script> heroPick | <HeroScene>
tarayıcıda, bölüm çizilmeden önce:
  heroPick: bu sekmenin son sahnesi (sessionStorage "hero") + sıra -> sonraki sahne -> bölümde data-hero + resminin preload'u
```

Sitenin herhangi bir yerindeki resim:

```
<head> betiği: <html data-pictures>, her <img>'in load ve error olayı için tek dinleyici
  data-there yok     -> yer tutucu (globals.css)
  load               -> data-there="yes" -> belirir
  error              -> data-there="no"  -> yer tutucu yok, alternatif metin görünür
```

Arama botu:

```
GET /robots.txt -> robots(): getSite + siteOrigin + landingContent
   public değil || landing yok || !seo.visible -> Disallow: /
   değilse Allow: /, Disallow: /api/ /dashboard /login /setup, Sitemap + Host
```

Hatalar:

```
bilinmeyen adres -> NotFound -> MissingPage (istemci, useSite) -> önce İngilizce, sonra sitenin dilinde LostPage (+ docs yolu)
rota çizimi hata verir  -> error.tsx (istemci, useWords) -> LostPage warm
yerleşim hata verir     -> global-error.tsx (kendi <html>)   (bu modülde değil)
```

## Durum ve nerede durduğu

- Sunucuda kendi durumu yok. Veritabanı, yazılan dosya veya bellek önbelleği yok. Tarayıcıda: `sessionStorage` anahtarı `hero`, bu sekmenin son sahnesi. Bunun için cookie konmaz.
- Site ayarları ve fiyat teklifleri backend'de durur ve her çizimde çekilir (teklifler `cache: "no-store"` kullanır; `fetchSite` önbellekliyor mu belirsiz, `src/lib/site-fetch.ts`'e bak).
- Yazı tipleri `app/fonts/` içindeki dosyalardır (`fredoka-*.woff2`), `next/font/local` paketler.
- `page.tsx` içindeki koda gömülü tasarım verisi: `gaugeFills`, `slotScenes`, sahte Panel önizleme sayıları, eşleşme örneği, 52 B ve 14 B çubukları, 32 tik çubuğu.

## Thread ve kilitler

Bu kodda yok. Server component'ler async fonksiyonlardır, `Promise.all` ile paralel bekler. `error.tsx` tarayıcıda çalışır.

## Nasıl bozulur, nasıl toparlanır

- Rota çizerken hata olursa `error.tsx` görünür; "yeniden dene" düğmesi Next.js'in verdiği `retry` fonksiyonunu çağırır.
- Kök yerleşimde hata olursa `global-error.tsx` görünür.
- Bilinmeyen adreste `not-found.tsx` görünür. Tarayıcıda `/api/site` cevap verene kadar İngilizce düz HTML'dir. `headers()` okumadan kalmalıdır: her rotaya aittir ve başlık okuyan bir 404, `lib/pages` sayfalarının düz HTML olarak derlenmesini engeller (derleme o zaman hata verir).
- Betik çalışmıyorsa ilk sahnenin resmi görünür ve resimlerin yer tutucusu olmaz.
- Site özel veya listelenmemişse `robots.ts` ve `generateMetadata` ikisi de "indeksleme" der.
- Adminin boş bıraktığı satırlar atılır (boş alıntı veya isimli hikayeler). Adminde gizlenen bölüm hiç çizilmez.
- (belirsiz: backend kapalıyken `getSite()` ne döndürür; `src/lib/site-fetch.ts` içindeki `fallbackSite`'a bak.)

## Güvenlik sınırları

- Adminin yazdığı kelimelere güvenilmez. `StructuredData` her `<` karakterini `\u003c` metni yapar, böylece bir kelime script etiketini kapatamaz. Bunu koru.
- Yöneticinin sahneleri sayfanın bir `<style>` ve bir `<script>`'ine girer. `heroScenes` yalnızca UUID olan id'leri ve altı hex harfli bir rengi bırakır, sunucu aynı alanları kaydetmeden önce kontrol eder, `heroPick` da `<` karakterini kaçışlar.
- Dışarı giden bağlantılar `target="_blank"` ile `rel="noopener noreferrer"` kullanır.
- `robots.ts` `/api/`, `/dashboard`, `/login`, `/setup` yollarını gizler. Bu sadece botlardan rica eder; gerçek erişim denetimi `proxy.ts` içindedir.
- `error.tsx` `error` nesnesini kullanmaz, bu yüzden hata metni sayfaya sızmaz.
- İstemci adresi başlığı `x-ansekai-client`'i `server.mjs` koyar ve fiyat teklifleri için backend'e iletilir.

## Performans sınırları

- İki backend çağrısı paralel çalışır ama açılış ikisini de bekler.
- Sayfa büyük (tek uzun `Landing` bileşeni); listeler `index % length` kullanır, kaç öğe olursa olsun güvenlidir.
- Resimler `next/image` kullanır; demo resmi `unoptimized`'dır. Alt metinleri yöneticinin sözlerinden değil, `lib/site-data` içindeki `pictureAlt`'tan gelir.
- Bir ziyaret tek bir sahne yükler: betik onun resmini önden ister, ötekilerin resimleri gizli ve lazy'dir, video hydration'dan sonra başlar.
- Alt kısım `PageLinks`'tir (`components/pages`): her motor sayfasının, karşılaştırmanın ve rehberin yolu.

## Nasıl test edilir

Bu modülü kapsayan test dosyası yok (`npm test`, `src/lib` testlerini, onlarla birlikte admin tarafında yardımcısının dışından geçen istekleri arayan bir bakışı, ve Kumi testlerini çalıştırır). (belirsiz: başka yerde çalışan bir tarayıcı e2e testi.)

## Nasıl eklenir / değiştirilir

- Yeni açılış bölümü: bloğunu `visible` ile birlikte `src/lib/landing.ts` içindeki içerik tipine ve varsayılanlara ekle (ve admin editörüne), gerekirse yazıları `src/lib/i18n`'e, sonra `Landing` içine `{c.x.visible && (<section id="x">)}` bloğu, stilleri `page.module.css`'e, istersen nav bağlantısını (aynı `visible` kontrolüyle).
- 404 veya hata sayfasına yeni çıkış yolu: `MissingPage` içinde (`components/site/missing-page.tsx`) veya `error.tsx`'te `ways` listesine bir öğe ekle, yazıları `dictionaries[...].lost` içine koy.
- Başlığın arkasındaki sahneler: yönetim tarafı, siteyle gelenler için `src/lib/hero.ts` içindeki `builtIn`.
- Resimlerin yer tutucusu: `globals.css` ve `layout.tsx` içindeki `pictures` betiği.
- Bot kuralları: `robots.ts` içindeki `disallow` listesini düzenle.
- Yazı tipi veya telefon çubuğu rengi: `layout.tsx` içindeki `display`, `body`, `viewport`.
- Planlar ve fiyatları; sayfada, arama motorlarının verisinde ve `llms.txt`'te: üçü de `cardsOf(plansOnShow(...))` kartlarını gösterir, yani yöneticinin sattığı bir plan hepsindedir. Kart yoksa bölüm, `offers` ve `llms.txt`'in o kısmı da yoktur.
- "Listed" kuralını değiştirmek: `generateMetadata`, `robots` ve `listed` üçünü birlikte değiştir.
