# frontend-app-root — 1. bölüm: açılış sayfası ve app/ klasörünün kök dosyaları

## Bu bölüm nedir

Ansekai, çok oyunculu oyunlar için bir backend ile bir web panelidir. `frontend` klasörü bir Next.js uygulamasıdır (React, App Router). `frontend/src/app` altındaki her şey bir rota (route) ya da özel bir dosyadır. Bu bölüm `app/` klasörünün kökündeki beş dosyayı kapsar: açılış sayfası (`page.tsx`), kök yerleşim (root layout, `layout.tsx`), arama motoru kuralları (`robots.ts`), "sayfa bulunamadı" sayfası (`not-found.tsx`) ve "bir şey bozuldu" sayfası (`error.tsx`).

Açılış sayfası sitenin herkese açık ön kapısıdır. Üzerindeki her söz, yöneticinin (admin) düzenleyebildiği bir içerik nesnesinden gelir ve her bölüm gizlenebilir. Sayfanın kendisinde neredeyse hiç metin yoktur. Hangi bölümlerin gösterileceğine karar verir ve sözleri küçük bileşenlere (component) aktarır. Diğer dosyalar sayfayı sarar (yazı tipleri, kaydırma, çerez bildirimi), arama motorlarına neyin dizinleneceğini söyler ve bir sayfa eksik olduğunda ya da çöktüğünde dostça ekranlar gösterir.

Burada iki kelime kullanılıyor. "Site", frontend'in backend'den `getSite()` ile aldığı site ayarları nesnesidir (dil, içerik, herkese açık bayrağı, docs adresi). "Açılış içeriği" (landing content), `landingContent(language, site.content)` fonksiyonunun döndürdüğü nesnedir: yöneticinin düzenlediği sözlerle varsayılanların birleşimi, her bölüm için bir blok ve her blokta bir `visible` bayrağı.

## Baştan sona nasıl çalışır

```
browser asks "/"
  -> layout.tsx (fonts, the script of the picture placeholders, SmoothScroll, IrisTransition, CookieNotice)
     -> page.tsx LandingPage
        -> Suspense -> SiteLanding (async server component)
             getSite()  +  publicOffers(x-ansekai-client header)   (parallel)
             landingContent(language, site.content)
             if listed(site): <StructuredData/>   (JSON-LD for search engines)
             <Landing/>   (all sections, each only if visible)
  generateMetadata() runs for the <head> (title, Open Graph, Twitter, robots meta)

crawler asks "/robots.txt" -> robots.ts
unknown URL            -> not-found.tsx -> MissingPage -> LostPage
exception while render -> error.tsx     -> LostPage
```

## Dosyalar

### `Ansekai/frontend/src/app/error.tsx` — bir rotanın hata sayfası

Bir istemci bileşenidir (`"use client"`). Bir rotanın render edilmesi hata fırlattığında Next.js bunu gösterir. Geçerli dilin sözlerini okur ve üç çıkış yoluyla `LostPage` render eder.

#### `Error({ retry })` (varsayılan export)
- Parametre: `retry`, Next.js'in render'ı yeniden denemek için verdiği fonksiyon. `error` prop'u `unknown` olarak tiplenmiştir ve kullanılmaz.
- Metinler için `useWords().lost` kullanır (`components/site/use-language` içindeki hook): `errorCode`, `errorTitle`, `errorText`, `go`, `retry`, `retryText`, `home`, `homeText`, `panel`, `panelText`.
- `LostPage`'e `warm` verir (hatalar için daha sıcak görünüm, düz bir 404 için değil).
- Üç yol: "retry" (marka tonu, `retry()` çağırır), "home" (yeşil, `/` bağlantısı), "panel" (pembe, `/dashboard` bağlantısı).
- Kendine ait yan etkisi yoktur. Yalnızca Next.js çağırır.
- Not: yanında kök layout'taki hatalar için `global-error.tsx` de vardır (bu parçanın kapsamında değil).

### `Ansekai/frontend/src/app/layout.tsx` — her sayfanın çevresindeki kök yerleşim

Tüm sayfaları sarar. İki yazı tipi yükler, sayfa başlığını ve telefon tarayıcı çubuğunun rengini ayarlar, resim yer tutucularının betiğini `<head>` içine koyar ve site genelinde üç parça bağlar (mount).

#### `display` (sabit)
`next/font/local` ile gelen, Fredoka adlı yerel bir yazı tipi; ağırlıkları 300, 400, 500, 600, 700, dosyaları `./fonts/fredoka-*.woff2`. `--font-display` CSS değişkenini sunar. Yorum satırı, Fredoka'da ş, ğ ve İ (Türkçe harfler) olmadığını söyler; bu yüzden yazı tipi dosyaları bu harfler eklenerek üretilmiştir (`fonts/build.py` betiği).

#### `body` (sabit)
Google Fonts'tan DM Sans, alt kümeler (subset) `latin` ve `latin-ext`, CSS değişkeni `--font-body`. (Adı `body`'dir, `<body>` etiketiyle karıştırılmamalı.)

#### `metadata` (export edilen sabit)
Varsayılan başlık `Ansekai`, açıklama `siteDescription` (`lib/site-data` içinden, iki cümlede Ansekai'nin ne olduğu), uygulama adı `Ansekai`. Açılış sayfası bunu `generateMetadata` ile geçersiz kılar.

#### `viewport` (export edilen sabit)
`themeColor: "#5b4bff"`. Bu, telefonlarda tarayıcı çubuğunu ve Discord'da paylaşılan bağlantının kenarını boyar.

#### `pictures` (sabit)
Metin olarak duran küçük bir betik. Sitenin her resminin, gelene kadar yumuşak bir yer tutucusu vardır; resmin ne zaman geldiğini bu betik söyler. `<html>`'e `data-pictures` koyar ve belgede `load` ile `error` olaylarını yakalama (capture) aşamasında dinler, çünkü bir resmin bu olayları yukarı çıkmaz. Yüklenen bir `<img>` `data-there="yes"`, yüklenemeyen `data-there="no"` alır. Hepsini tek bir dinleyici duyar: React çalışmadan önce yüklenenleri de, sonradan gelenleri de. Betik çalışmıyorsa `data-pictures` olmaz, böylece takılıp kalacak bir yer tutucu da olmaz.

Görünüş `globals.css` içindedir: resimde `data-there` yokken duracağı yerin üstünden bir ışık geçer (`picture-waits`, 1.5 sn) ve alternatif metni saydamdır, ekran okuyucu onu yine söyler. Resim gelince belirir (`picture-comes`, 420 ms). `.svg` ile biten dosyaların ve `data:` ya da `blob:` adreslerinin yer tutucusu yoktur. `prefers-reduced-motion` ayarında hiçbir şey hareket etmez.

#### `RootLayout({ children })` (varsayılan export)
Her iki yazı tipi değişkenini sınıf adı olarak taşıyan `<html lang="en">` render eder. `<head>` içinde `pictures` betiği durur; `<html>` üzerindeki `suppressHydrationWarning`, bu betik React'ten önce bir öznitelik eklediği içindir. Sonra `<body>` gelir: bir `Suspense` (fallback boş) içinde `SmoothScroll` ve `IrisTransition` (hareket bileşenleri, ikisi de yolu okur), sonra `children`, sonra `CookieNotice`. Kenar durum: site dili `tr` olsa bile `lang` burada her zaman `"en"`.

### `Ansekai/frontend/src/app/not-found.tsx` — 404 sayfası

#### `metadata` (export edilen sabit)
Başlık `Page not found · Ansekai`.

#### `NotFound()` (varsayılan export)
`components/site/missing-page.tsx` içindeki `MissingPage`'i çizer: ana sayfaya, panele ve dokümanlara giden yolları olan bir istemci bileşeni. İngilizce başlar, dili ve doküman adresini tarayıcıda `/api/site`'tan alır. Bilinmeyen bir URL'de ya da kod `notFound()` çağırdığında Next.js çağırır. Neden sunucuda değil: 404 her rotaya aittir ve `headers()` okuyan bir 404 (`getSite()` bunu yapar), `lib/pages` sayfalarının düz HTML olarak derlenmesini engeller.

### `Ansekai/frontend/src/app/page.tsx` — açılış sayfası

En büyük dosya. Açılış sayfasının tüm yerleşimini tek bir bileşende tutar; ayrıca bir metadata fonksiyonu, bir yapısal veri (structured data) bileşeni ve giriş bileşeni vardır. Stiller `page.module.css` dosyasından gelir (CSS modülü, `styles` adıyla içe aktarılır).

#### `Landing({ content, docsUrl, language, offers, hero })` (özel)
Saf render. `content` açılış içeriğidir (`c` olarak yeniden adlandırılır), `docsUrl` docs adresi ya da boş string, `language` sitenin `Language` değeri, `offers` herkese açık fiyat teklifleri ya da null, `hero` yöneticinin başlığın arkasındaki sahneler için kaydettiği şeydir (`site.hero`). Önce `lib/hero` içindeki `heroScenes(hero, language)` ile sahnelerin listesini kurar. Sonra `c.stories.items` listesini süzer; alıntısı ya da adı trim sonrası boş olan satırları çıkarır ("adminde boş bırakılmış bir satır hikâye değildir"). Sonra şu sırayla, her blok yalnızca `visible` bayrağı true ise render eder:

1. **Nav** (`c.nav.visible`): `Logo`, `#games`, `#worlds`, `#features`, `#rooms`, `#panel`, `#engine`, `#developers` bağlantılarını taşıyan bir `<nav aria-label="Sections">`, bir docs bağlantısı (yalnızca `docsUrl` varsa), `#pricing`, `#faq`; her biri yalnızca kendi bölümü görünürse gösterilir; ve `StartLink` (düğme, etiketler `nav.start` ve `nav.open`).
2. **Hero** (`c.hero`): `data-scenes` özniteliğini taşıyan bir bölüm ve içinde sırasıyla dört şey:
   - `heroStyle(scenes)` kurallarını taşıyan bir `<style>`: her sahnenin renkleri ve hangi resmin görüneceği,
   - `heroPick(scenes, order)` ile bir `<script>`: bölümden hiçbir şey çizilmeden çalışır, bu ziyaretin sahnesini seçer ve id'sini bölümün `data-hero` özniteliğine yazar. Bölümdeki `suppressHydrationWarning` bu öznitelik içindir,
   - `HeroScene`, resimler ve video,
   - `h1` başlık ve metinle bir `Reveal` (kaydırınca beliren animasyon). Renkleri `--hero-title` ve `--hero-text`'tir, sahneyle birlikte gelirler.
3. `<main>` içinde:
   - **Stats** (`c.stats`): etiketler ve dille `StatStrip`.
   - **Highlights** (`c.highlights` ve en az bir engine): `c.engines.items` ile `EngineStrip`.
   - **Quickstart** (`c.quickstart`): adımların sıralı listesi; her adım index+1 ile numaralanır, başlık, metin ve isteğe bağlı `code` içerir; her hücre belirmesini 80 ms çarpı index kadar geciktirir.
   - **Marquee** (`c.marquee`, oyun gerekir): `GameMarquee`.
   - **World** (`c.world`): duraklar olarak `c.world.steps` ile `ScrollWorld`.
   - **Worlds** (`#worlds`): `c.worlds` sözleriyle `WorldLayers`, bir bölümü ve bir odanın kontrol ettiği şekilleri gösteren kart.
   - **Games** (`#games`): kartlar. Her kart resmini `crew[index % crew.length]` (`lib/site-data` içinden) ile alır: "resimler kodda kalır, son resmi geçen bir kart baştan başlar". `TiltCard` ve `next/image` kullanır; alt metin `lib/site-data` içindeki `pictureAlt[language][member.picture]`'dır.
   - **Features** (`#features`): beş hücreli bir "bento" ızgarası: matchmaking (sabit, sahte bir maç "KAYRA 1,842 VS MOONWORM 1,851", koda gömülü, içerikten gelmez), regions (`ServerBrowser`), saves (can ve mana çubukları, süs), live ops (`tiers` dizisinden bir iz; ilk ikisi `tierDone` bitti stilini alır), economy (üç süslü kartlı `TiltCard`).
   - **Rooms** (`#rooms`): `RewindShot` (saw/now sözleri), 32 tick çubuğu (her biri `--tick` CSS değişkenini index olarak alır) ve bir delta boyut karşılaştırması (JSON çubuğu 52 B, ikili çubuk 14 B; bu sayılar koda gömülü, etiketler içerikten gelir).
   - **Physics** (`#physics`): `[card, style, Scene]` demet (tuple) dizisinden iki kart: `Physics3d` ve `Physics2d`, her biri bir engine etiketiyle; sonra bir "live" satırı ve bir olgu listesi.
   - **Kumi** (`c.kumi`): içinde `KumiPreview` bulunan `KumiTour` (Kumi, Ansekai'nin görsel/Luau betik sistemidir); `c.kumi.mistake` gösterir.
   - **Connections** (`#connections`): metin, güvenlik başlığı, şifre (cipher) listesi ve bağlantı modlarıyla `ConnectionLanes`.
   - **Panel** (`#panel`): web panelinin sahte, çizilmiş bir önizlemesi (aria-label'lı `role="img"`). Koda gömülü: stüdyo adı "Blackwell Forge", sayılar 184,392 online, 12,806 maç, 19 ms ping. Yan liste `panelGames`'ten gelir ve ilki aktif işaretlenir; çubuklar `panelChart` değerlerinden yüzde yükseklik olarak gelir.
   - **Network** (`#network`): `NetworkStatus`.
   - **Engine** (`#engine`): göstergeler (gauge). `Gauge`, `value`, `label` ve `gaugeFills[index % 3]`'ten bir `fill` alır. Sonra bir dipnot.
   - **Files** (`#files`): `SaveSlots`; her slot `slotScenes[index % 3]`'ten bir `scene` alır.
   - **Testing** (`#testing`): sayı/etiket çiftlerinden oluşan bir `<dl>` ve bir dipnot.
   - **Developers** (`#developers`): metin, `Arrow` ile isteğe bağlı docs bağlantısı ve `CodeTabs` (`fill`).
   - **Engines** (`#engines`): her oyun motoru öğesi için kartlar. Durum `ready`, `progress` ya da başka herhangi bir şey (soon) üç stilden birini seçer. `<code>` içinde isteğe bağlı kurulum komutu ve isteğe bağlı dış bağlantı (`target="_blank"`, `rel="noopener noreferrer"`).
   - **Demos** (`#demos`, öğe gerekir): her demo için `/landing/inkpop.svg` resmini taşıyan bir article (hep aynı resim, `unoptimized`, alt metni `pictureAlt`'tan), adı 3. karakterden bölerek yapılan bir logo (ilk 3 düz, kalanı `<em>` içinde), etiketler, metin, isteğe bağlı `uses`, isteğe bağlı indirme bağlantısı (`download` özniteliği), isteğe bağlı mağaza metni.
   - **Stories** (`#stories`, en az bir geçerli hikâye gerekir): `Stories`.
   - **Pricing** (`#pricing`): `PricingPlans`. Plan id'leri ve öne çıkarma bayrakları, `lib/site-data` içindeki statik `plans` listesinden index ile gelir (`plans[index]?.id`, `Boolean(plans[index]?.featured)`). `offers` yalnızca `offers?.enabled` ise geçirilir. Ödemeler açıksa ve herhangi bir planın `"year"` aralığı varsa `yearly` true olur.
   - **FAQ** (`#faq`): `Faq`.
   - **Closing** (`c.closing`): bir başlık ve bir `StartLink` daha (etiket `c.closing.button`, açık metni `c.nav.open`).
   Üç adımdan sonra admin'in ana sayfada gösterdiği game jam'ler gelir: `fetchShownJams`'in okuduğuyla `JamCards`, sadece en az bir tane varsa ([frontend-jams](../frontend-jams/part-1.md#ana-sayfadaki-şeritler)).
4. **Footer** (`c.footer.visible`): `components/pages/page-links.tsx` içindeki `PageLinks`; motor sayfalarının, karşılaştırmaların ve rehberlerin altında duran da odur. Dili, docs adresini ve fiyat bölümünün görünüp görünmediğini alır (`pricing={c.pricing.visible}`, yoksa bağlantısı boşa giderdi). Logoyu, sitenin bağlantılarını, `lib/pages` içindeki her sayfayı üç grupta ve yasal bağlantıları çizer. İçeriğin isteğe bağlı notu ve künyesi (credit) onun çocuklarıdır, en altta küçük yazı olarak durur.

Kenar durumlar: nav'daki bölüm id'leri aşağıdaki bölüm id'leriyle eşleşmelidir. Physics bölümünün `physics` id'si var ama nav bağlantısı yok. `connections`, `network`, `files`, `testing`, `engines`, `demos`, `stories` için de nav bağlantısı yok.

#### `gaugeFills` (sabit)
`[0.72, 0.9, 0.56]`. Her engine kadranının ne kadar dolu görüneceği. İçerik değil, tasarım değerleri. Engine bölümü kullanır.

#### `slotScenes` (sabit)
`["meadow", "peaks", "lake"]`. Kayıt slotlarının resimleri. Files bölümü kullanır.

#### `generateMetadata()` (export edilen async)
Next.js `<head>` için çağırır. `getSite()` ve `siteOrigin()` alır, sonra açılış içeriğinden `seo`'yu çeker. `{origin}/share-image` adlı bir paylaşım resmi kurar (1200x630 PNG). Döndürür: `metadataBase`, mutlak başlık, açıklama, canonical `/`, robots index/follow yalnızca `site.public && seo.visible` iken (aksi halde noindex, nofollow), OpenGraph (`type: website`, `url: /`, `siteName: Ansekai`, dil `tr` ise locale `tr_TR` değilse `en_US`) ve bir Twitter `summary_large_image` kartı. Yan etki: siteyi almak için bir çağrı (backend'e ağ isteği, muhtemelen önbellekli; belirsiz).

#### `StructuredData({ content, offers, docsUrl })` (özel, async)
Arama motorlarının olguları okuması için bir `<script type="application/ld+json">` (schema.org verisi) üretir. Grafikte şunlar var: `WebSite`, `Organization` (logo `/icon.svg`, ayarlıysa `sameAs` docs), `SoftwareApplication` (kategori `DeveloperApplication`, OS `Linux`, `image` paylaşım resmi, `publisher` organizasyon, ayarlıysa `softwareHelp` docs url'si, `solo`, `studio`, `live` planları için teklifler; her biri `lib/site-data` içindeki `plans` listesinden adlandırılır (yoksa id'ye düşer), fiyat `monthlyPrice(plan, offers)` ile (`lib/listing.ts` içinden aylık dolar fiyatı) 2 ondalıkla biçimlenir, para birimi, URL `/#pricing`, fiyat 0 ise kategori `free` değilse `subscription`) ve yalnızca FAQ görünür ve öğeleri varsa `FAQPage`. JSON'daki her `<`, `<` metniyle değiştirilir; böylece bir yöneticinin sözündeki `<` script etiketini kapatamaz (enjeksiyon koruması). Bu yüzden `dangerouslySetInnerHTML` kullanılır; kaçışı (escape) koruyun.

#### `SiteLanding()` (özel, async)
`getSite()` ve `publicOffers(header "x-ansekai-client")` çağrılarını `Promise.all` ile aynı anda yükler. Header istemci adresini taşır (proxy ayarlar; tam olarak belirsiz, bkz. `lib/listing.ts`). Açılış içeriğini hesaplar. `StructuredData`'yı yalnızca `listed(site)` ise (herkese açık, açılış sayfası açık, seo görünür) render eder, sonra `hero={site.hero}` ile `Landing`. `docsUrl` yoksa `""` olur.

#### `LandingPage()` (varsayılan export)
`/` için rota bileşeni. `SiteLanding`'i null fallback'li `Suspense` içine sarar (yüklenene kadar boş).

### `Ansekai/frontend/src/app/robots.ts` — robots.txt

#### `robots()` (varsayılan export, async)
`/robots.txt`'i kurar. Site herkese açık değilse, açılış sayfası yoksa ya da SEO visible bayrağı kapalıysa tüm ajanlar için `disallow: "/"` döndürür (özel bir site hiçbir şey listelemez). Aksi halde `/`'ye izin verir ve `/api/`, `/dashboard`, `/login`, `/setup` yollarını yasaklar, `sitemap: {origin}/sitemap.xml` ve `host: origin` ekler. `getSite`, `siteOrigin`, `landingContent` kullanır. Sitemap rotası `app/sitemap.xml/route.ts` içinde durur.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `viewport.themeColor` | `#5b4bff` | telefon tarayıcı çubuğu ve Discord bağlantı kenar rengi |
| `display` yazı tipi ağırlıkları | 300-700 | Fredoka dosyaları, değişken `--font-display` |
| `body` yazı tipi alt kümeleri | latin, latin-ext | DM Sans, değişken `--font-body` |
| `gaugeFills` | 0.72, 0.9, 0.56 | engine kadran seviyeleri |
| `slotScenes` | meadow, peaks, lake | kayıt slotu resimleri |
| bir resmin yer tutucusu | ışık 1.5 sn, belirme 420 ms | `globals.css` içindeki `picture-waits` ve `picture-comes` |
| paylaşım resmi | `/share-image`, 1200x630 | Open Graph ve Twitter resmi |
| Tick çubukları | 32 | Rooms içindeki süs çubukları |
| Delta boyutları | 52 B vs 14 B | Rooms içindeki koda gömülü çubuklar |
| Reveal gecikmeleri | index x 60/80/90 ms | her listede kademeli gecikme |
| JSON-LD'de satılabilir planlar | solo, studio, live | arama için listelenen fiyatlar |
| Robots disallow | /api/, /dashboard, /login, /setup | tarayıcılardan (crawler) gizli |

## Isıran şeyler

- Gizli bölümler: nav bağlantıları, bölümlerle aynı `visible` bayraklarını kontrol eder. Bir bölüm eklerseniz ikisini de ekleyin.
- `index % length` kullanan listeler (crew, gaugeFills, slotScenes) resimleri tekrarlar; daha fazla öğe olsa bile çökmez.
- Pricing, `c.pricing.plans` (sözler) ile `lib/site-data` içindeki `plans` (id'ler) arasındaki index eşleşmesine dayanır. Admin'in `plans` girişlerinden daha fazla plan kartı varsa id `undefined` olur.
- `StructuredData` içindeki `<` kaçışı kalmalıdır. `heroPick` de sahne listesi için aynısını yapar.
- Hero'nun `<style>`, `<script>` ve `HeroScene`'i birbirine aittir ve bu sırayla durur: betik bölümünü `document.currentScript.parentElement` ile bulur, kurallar olmadan da hiçbir sahnenin resmi görünmez.
- Yeni bir `<img>` ya da `Image` yer tutucuyu kendiliğinden alır. Asla almaması gerekenin `src`'si `.svg`, `data:` ya da `blob:` olmalıdır.
- "Bu site listelenmiş mi" kararını üç yer verir (`generateMetadata`, `robots`, `listed`). Aynı fikirde olmalıdırlar: herkese açık, açılış sayfası açık, `seo.visible`.
- `error.tsx` bir istemci bileşenidir; içinde yalnızca sunucuya özgü çağrılar kullanmayın. `not-found.tsx` sunucuda `headers()`, cookie ya da backend okumamalıdır: `lib/pages` sayfalarının derlemesi o zaman hata verir.
- Koda gömülü demo sayıları (Panel önizlemesi, matchmaking isimleri) admin içeriğinden gelmez.
- Demo resmi, demo adı ne olursa olsun her zaman `inkpop.svg`'dir.

## Nasıl değiştirilir

- **Yeni bir açılış bölümü eklemek:** bloğunu (`visible` ile) `lib/landing.ts` içindeki içerik tipine ve varsayılanlara (ve admin düzenleyicisine) ekleyin, gerekirse sözleri `lib/i18n` içine ekleyin, sonra `page.tsx` içindeki `Landing`'e bir `{c.x.visible && (<section id="x" ...>)}` bloğu, `page.module.css` içine stiller ve isterseniz nav bloğuna bir nav bağlantısı ekleyin.
- **Hata ya da 404 sayfasına başka bir çıkış yolu eklemek:** `error.tsx` içindeki ya da `components/site/missing-page.tsx` içindeki `MissingPage`'in `ways` dizisine bir öğe, metinleri de `lib/i18n` içindeki `dictionaries[...].lost`'a ekleyin.
- **Tarayıcıların neyi okuyabileceğini değiştirmek:** `robots.ts` içindeki `disallow` listesini düzenleyin.
- **Başlığın arkasındaki sahneleri değiştirmek:** bunu yönetici, yönetim tarafının Landing sayfasında yapar (`[admin]/admin-hero.tsx`). Siteyle gelenler `lib/hero.ts` içindedir.
- **Resimlerin yer tutucusunu değiştirmek:** görünüşü `globals.css`'te, ne zaman bittiği `layout.tsx` içindeki `pictures` betiğindedir.
- **Yazı tiplerini ya da telefon çubuğu rengini değiştirmek:** `layout.tsx` içindeki `display`, `body` ya da `viewport`'u düzenleyin.
- **Arama motoru fiyatlarına bir plan eklemek:** id'sini `StructuredData` içindeki `sellable`'a ekleyin (bir `PlanId` olmalı).
