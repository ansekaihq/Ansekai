# frontend-app-small — bölüm 1: connect, engines, compare, guides, llms.txt, privacy, refunds, share-image, sitemap.xml, sitemaps, terms

## Bu bölüm nedir

Ansekai, çok oyunculu oyunlar için bir backend'dir (hesaplar, kayıtlar, gerçek zamanlı veritabanı, odalar, eklentiler ve bir web paneli). Web paneli ve tanıtım sitesi `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Next.js'te `src/app` altındaki her klasör bir URL'dir. `page.tsx` dosyası bir HTML sayfası çizer. `route.ts` veya `route.tsx` dosyası bir HTTP isteğine istenen içerikle (metin, XML, resim) cevap verir.

Bu bölüm, uygulamanın küçük route klasörlerini kapsar: `/connect` (kullanıcının dışarıdaki bir programa, örneğin MCP üzerinden Claude Code'a, Ansekai hesabını kullanma izni verdiği sayfa; yani bir OAuth onay sayfası), `/engines/<slug>`, `/compare/<slug>` ve `/guides/<slug>` (insanların arama ile bulduğu sayfalar), `/llms.txt` (yapay zeka modelleri için düz metin özet), `/terms`, `/privacy` ve `/refunds` (üç hukuki sayfa), `/share-image` (site bağlantısı Discord, X gibi yerlere yapıştırıldığında görünen 1200x630 resim) ve `/sitemap.xml` ile `/sitemaps/<name>.xml` (arama motorları için site haritası). Her klasör aşağıda ayrı bir bölümdür.

Bu dosyaların hiçbirinde büyük bir mantık yoktur. İnceltilmiş (thin) dosyalardır: site ayarlarını okurlar (`getSite`, `fetchSite`, `siteOrigin`), `src/lib` ve `src/components` içindeki yardımcı kütüphaneleri kullanırlar ve sonucu döndürürler. Motor sayfalarının, karşılaştırmaların ve rehberlerin, hukuki sayfaların ve onay sayfasının metni başka yerdedir (`lib/pages`, `lib/legal`, `lib/i18n`); bu bölüm yalnızca bunları birbirine bağlar.

## Baştan sona nasıl çalışır

Bu route'lardan herhangi biri çalışmadan önce `src/proxy.ts` (Next.js proxy'si, her istekten önce çalışan bir kapı) backend'e site hakkında sorar. İçinde `pages` adlı bir küme vardır; `connect`, `share-image`, `sitemap.xml`, `sitemaps`, `llms.txt`, `terms`, `privacy`, `refunds` bu kümededir. Bunlar gerçek sayfa sayılan ilk yol parçalarıdır. `engines`, `compare` ve `guides` için orada ayrı bir kontrol vardır: listedeki bir yol geçer, başka her yol 404 alır. Sunucu kurulmamışsa, bir node ise (yalnızca oyun çalıştıran makine) ya da herkese açık değilse proxy 404 gösterir ve aşağıdaki route'lar hiç çalışmaz.

```
/connect?request=<id>
   page.tsx -> Consent()
      no request / error  -> Problem card
      not logged in       -> redirect /login?next=/connect?request=...
      getOAuthRequest(id) -> null -> "expired" Problem card
      else                -> ConsentForm (client side)
            Allow -> POST /api/oauth/approve {request, scopes, games}
            Deny  -> POST /api/oauth/deny    {request}
            answer {redirect} -> browser goes to the program's own address

/engines/* /compare/* /guides/* -> finished HTML from the build, the proxy only asks whether the site and its landing are open
/terms /privacy /refunds  -> LegalPage(document, ?lang=)
/llms.txt                 -> text built from site + plans + offers
/share-image              -> ImageResponse PNG
/sitemap.xml              -> index listing /sitemaps/pages.xml, /sitemaps/jams.xml (while there is a jam) and /sitemaps/legal.xml
/sitemaps/pages.xml|jams.xml|legal.xml -> urlset
```

Makine tarafından okunan üç herkese açık route (`llms.txt`, `sitemap.xml`, `sitemaps/*`) tek bir kuralı paylaşır: yalnızca `listed(site)` doğruysa cevap verirler; yani site herkese açıktır, bir tanıtım sayfası vardır ve tanıtım SEO ayarı görünürdür. Aksi halde 404 (veya boş bir index) döndürürler.

## Dosyalar

### `Ansekai/frontend/src/app/connect/consent-form.tsx` — istemci tarafı onay formu

Bir React client component'idir (en üstte `"use client"` vardır, yani tarayıcıda çalışır). Kimin istekte bulunduğunu (uygulama adı ve logosu), istenen izinleri ("scope"), konuya göre gruplanmış anahtarlar olarak, tüm oyunlar veya bazı oyunlar seçimini, bir uyarıyı ve İzin ver / Reddet düğmelerini gösterir. Stillerini `connect.module.css` dosyasından alır (bu sayfanın CSS modülü: kartı, köprü resmini, chip'leri, anahtarları, segmentleri ve düğmeleri biçimlendirir). "Scope", `games:read` gibi tek bir izin dizesidir.

Diğer import'lar: `components/ui/app-mark` içindeki `AppMark` isteyen uygulamanın logo kutusunu çizer (`name`, `logo`), `OAuthRequest` `lib/auth` içinden gelen bir tiptir ve `ReactNode` her grubun SVG `icon` alanının tipini belirler.

#### `Words` (tip)
`Dictionary["connect"]` için takma addır; `lib/i18n` içindeki connect sayfasının çevrilmiş metinleridir. `words` prop'u için kullanılır.

#### `groups` (sabit)
Kullanıcının okuduğu sırayla scope gruplarının listesi. Her birinin bir `id` değeri (`games`, `code`, `data`, `players`, `insights`), bir SVG `icon` yolu ve içindeki scope'ları vardır: `games:read`, `games:write`; `code:read`, `code:write`, `code:publish`, `code:delete`; `data:read`, `data:write`; `players:read`, `players:write`; `metrics:read`, `logs:read`. Grup başlığı `words.groups[id]` içinden gelir. Bu listede olmayan bir scope, program istese bile asla gösterilemez (form bu listeye göre filtreler).

#### `changing` (sabit)
Canlı bir oyunu veya oyuncularını değiştirebilen scope'ların bir `Set`'i: `games:write`, `code:publish`, `code:delete`, `data:write`, `players:write`. Bu scope'lara sahip satırlar ek bir etiket alır (`words.changes`).

#### `splitName(name)`
Özel yardımcı. `Claude Code (ansekai-dev)` gibi bir istemci adını bir regex ile `main` ("Claude Code") ve `tag` ("ansekai-dev", kullanıcının buraya verdiği ad) olarak ayırır. Parantez yoksa adın tamamını `main` olarak, `tag` olarak boş değer döndürür. `ConsentForm` içinde bir kez çağrılır.

#### `leavesThePage(address)`
Özel yardımcı. Adres, şeması tarayıcıyı başka bir yere götüren geçerli bir URL ise true: `javascript:`, `data:`, `vbscript:`, `blob:`, `file:` ve `about:` reddedilir, tarayıcı bunları bu sayfanın içinde çalıştırır ya da gösterirdi. Sunucu adresi zaten kontrol etmiştir. `decide` içinde çağrılır.

#### `ConsentForm({ request, detail, words })` (dışa aktarılan component)
Parametreler: `request` bekleyen OAuth isteğinin id dizesidir, `detail` `lib/auth` içinden bir `OAuthRequest`'tir (istemci adı/logosu/yönlendirme host'u, istenen scope'lar, kullanıcının oyunları, önceki izin, kullanıcı), `words` metinlerdir. Kartı döndürür.

State (durum):
- `scopes`: istenen scope'lardan, `detail.previous.scopes` içinde de bulunanlarla başlar (kullanıcının geçen sefer verdikleri); bu boşsa veya önceki bir izin yoksa istenen tüm scope'lar açık başlar.
- `every` (true = tüm oyunlar): önceki izinde bir `games` listesi yoksa true başlar.
- `games`: seçilen oyunların id'leri; önceki izinden veya boş başlar.
- `pending`: bir istek yoldadır (tüm kontrolleri devre dışı bırakır).
- `error`: gösterilecek mesaj.

`asked`, `groups` listesinin programın gerçekten istediği scope'lara (`detail.scopes`) göre filtrelenmiş halidir; boş gruplar atılır.

İç `toggle(list, item)`: öğe listedeyse onsuz listeyi, değilse onunla listeyi döndürür. Anahtarlar ve oyun chip'leri tarafından kullanılır.

İç `decide(allow)`:
- İzin verirken hiç scope seçilmemişse `words.pickScope` ayarlar ve durur. İzin verirken "bazı oyunlar" seçilmiş ama hiçbiri işaretlenmemişse `words.pickGame` ayarlar ve durur.
- `pending` ayarlar, hatayı temizler, sonra `/api/oauth/approve` adresine `{ request, scopes, games: every ? "all" : games }` ile ya da `/api/oauth/deny` adresine `{ request }` ile JSON POST eder.
- Cevap ok ise ve `leavesThePage`'in kabul ettiği bir `redirect` içeriyorsa `window.location.assign(redirect)` çağrılır. Program kodunu (veya reddini) kendi adresinde alır; bu adres kullanıcının makinesindeki bir uygulama olabilir. Bu durumda sayfa `pending` durumundan hiç çıkmaz.
- Başka her sonuç (kötü durum kodu, `redirect` yok ya da kabul edilmedi, ağ hatası; boş bir `catch` ile yakalanır) `words.failed` gösterir ve `pending` değerini false yapar.
İki API uç noktası backend/Next API katmanındadır, bu bölümde değildir (belirsiz: kodları bu parçanın dışındadır).

Çizim (render): bir "köprü" resmi (uygulama işareti, bir tel üzerinde kilit, Ansekai işareti), `words.title` içindeki `{app}` yerine kalın uygulama adının konduğu bir başlık, chip'ler (etiket ve "ana makineye döner"; `words.returns` içindeki `{host}` yerine `detail.client.redirectHost` konur), bir giriş metni, giriş yapmış hesap (ad veya e-postanın ilk harfi), `role="switch"` checkbox'larıyla scope grupları, oyunlar bölümü (kullanıcının oyunu yoksa `words.noGames` gösterir; varsa iki düğmeli bir radyo grubu ve "bazı" için her oyuna bir chip), `words.unverified` uyarısı (uygulama doğrulanmamıştır), hata satırı ve iki düğme. Uç durum: avatar `detail.user.name || detail.user.email` kullanır.

### `Ansekai/frontend/src/app/pay/` — bir ödeme bağlantısının sayfası

`https://<site>/pay`, Paddle'daki varsayılan ödeme bağlantısıdır; Paddle maillerinde arkasına `?_ptxn=<işlem>` koyar. Burada kimse giriş yapmaz.

#### `PayPage`, `Payment` (`page.tsx`)
Server component'ler. İşlemi `_ptxn` ya da `payment` parametresinden, dili `lang`'den (yoksa sitenin dili) okur, `getPaymentLink` ile backend'e sorar ve ikisini `PayForm`'a verir. `robots` arama motorlarını dışarıda tutar.

#### `PayForm({ id, link, words, names, language, email })` (`pay-form.tsx`)
Client component. `open` olmayan bir bağlantı, durumuna göre bir başlık ve bir cümle gösterir ve Paddle'dan hiçbir şey yüklemez. Açık olan önce ödemenin kimin olduğunu söyler: senin, e-postasının ilk harfiyle bir hesabın ya da bu sitede kimsenin; sorular için satanın adresiyle birlikte. Sonra adresteki `_ptxn`'i `payment` yapar, böylece sayfa yeniden yüklenince de çalışır ve Paddle.js onu kendiliğinden açmaz; ve işlemi `paddle-payment` öğesinde açar (`inlineCheckout`). `checkout.completed` teşekkürü, `checkout.error` Paddle'ın bunu açamadığını yeniden deneme düğmesiyle gösterir. Sandbox'ta bir satır, gerçek para çekilmediğini söyler.

### `Ansekai/frontend/src/app/connect/page.tsx` — /connect sunucu sayfası

Server component. `metadata` ayarlar (başlık "Connect an app · Ansekai", `robots: { index: false }` ile arama motorları atlar).

#### `metadata` (sabit)
Başlık ve noindex.

#### `Consent({ searchParams })` (özel async component)
Sözlüğü `(await getSite()).language` ile seçer ve `.connect` kısmını alır. Sorgudan `request` ve `error` okur. Sırayla kurallar:
1. `error` var veya `request` yok: `errorTitle`/`errorText` ile `Problem` gösterir.
2. Geçerli kullanıcı yok (`getCurrentUser()`): `/login?next=` artı kodlanmış `/connect?request=<request>` adresine `redirect` yapar; böylece giriş sonrası kullanıcı geri döner.
3. `getOAuthRequest(request)` (kullanıcının cookie'siyle backend `/api/oauth/request?id=` adresini çağırır; cookie yoksa, id 36 karakterlik onaltılık-ve-tire id değilse veya cevap ok değilse null döndürür): null ise "süresi doldu" problem kartını gösterir.
4. Aksi halde `ConsentForm` çizer.
Çağıran, kullanıcısını backend `/oauth/authorize` adresinden (genel OAuth 2.1 sunucusu; `/mcp` adresindeki uzak MCP sunucusu onun ilk istemcisidir) buraya gönderen bir programdır.

#### `Problem({ title, text, home })` (özel component)
Bir başlık, bir metin ve `/dashboard` adresine bir bağlantı (etiketi `home`) içeren kart.

#### `ConnectPage({ searchParams })` (varsayılan export)
Sayfa kabuğu: `Logo` içeren bir header, bir `main` ve `Consent` etrafında `Suspense` (fallback boş bir kart). `Consent` istek verisini (cookie'ler, sorgu) asenkron okuduğu için Suspense gerekir.

### `Ansekai/frontend/src/app/{engines,compare,guides}/[slug]/page.tsx`: motor sayfaları, karşılaştırmalar ve rehberler

Yalnızca gruplarının adı farklı olan üç dosya. Birlikte 19 sayfa ederler: 3 motor, 7 karşılaştırma, 9 rehber. Sayfaların ne söylediği ve her birinin hangi yere sahip olduğu `lib/pages` içinde, nasıl göründüğü `components/pages/article.tsx` içindedir.

#### `ensureStatic` (sabit)
`"navigation"`: Next bütün sayfayı düz HTML olarak derler ve üzerindeki bir şey başlık, cookie ya da backend isterse derlemeyi durdurur. Böylece ziyaretçi hazır bir dosya, arama botu da betik çalıştırmadan bütün metni ve `<head>` içindeki başlığı alır.

#### `instant` (sabit)
`false`: bir tıklama hazır sayfayı bekler. Next'in sunduğu diğer yol yer tutuculu bir `Suspense`'tir ve metni bir betiğin arkasına koyardı.

#### `generateStaticParams()`, `generateMetadata({ params })`, `Page({ params })`
Grubu ve slug'ı `articleSlugs`, `articleMetadata` ve `Article`'a verir. Bilinmeyen bir slug `notFound()` ile biter; proxy onu daha önce 404 ile cevaplar. Tek başına `/engines`, `/compare` ya da `/guides` adresinde sayfa yoktur.

### `Ansekai/frontend/src/app/llms.txt/route.ts` — dil modelleri için metin

llmstxt.org fikrini izler: bir yapay zekanın sitenin ne olduğunu önce okuduğu tek bir düz metin dosyası.

#### `legalNames` (sabit)
`as const` tiplidir, anahtarları `terms`, `privacy`, `refunds`. Üç hukuki belgenin İngilizce adları: Terms of Service, Privacy Policy, Refund Policy.

#### `GET()`
Site, origin ve herkese açık teklifleri (offers) paralel alır (`getSite`, `siteOrigin`, `publicOffers(header x-ansekai-client)`; offers çağrısı backend `/api/billing/offers` adresine sorar ve her hatada null döndürür). `!listed(site)` ise 404 "Not found" metni döndürür. Aksi halde satırları oluşturur:
- `# Ansekai`, İngilizce SEO açıklamasıyla bir alıntı satırı (`landingContent("en", site.content).seo.description`), Ansekai'nin ne olduğunu anlatan bir paragraf ve Content'in (metinler ve uzak yapılandırma) yalnızca HTTP üzerinden ETag ve 304 ile cevap verdiğini, sır içermediğini ve oyun anahtarıyla okunduğunu açıklayan bir paragraf.
- `site.docsUrl` ayarlıysa (sondaki eğik çizgiler kaldırılır): `/llms.txt`, `/llms-full.txt` ve dokümantasyon sitesinin kökünü içeren bir "Documentation" listesi.
- "Plans": açılış sayfasının her kartı (`cardsOf(pricing, plansOnShow(site, offers), "en")`) için bir satır; fiyat `monthlyPrice(card, offers)` ile gelir (ücretsiz plan için "free", değilse tutar artı para birimi aylık) ve avantajlar (perks). Ödemeler etkinse fiyatlar Paddle fiyatlarıdır, değilse planların fiyatlarıdır. Ardından fiyatlara bir bağlantı. Hiç plan yoksa bütün bu kısım yoktur.
- Bir "Site" listesi: tanıtım sayfası, giriş ve her `legalPaths` girdisi için bir satır.
- "Engines", "Comparisons" ve "Guides": `lib/pages` içindeki her sayfa için açıklamasıyla bir satır, her zaman aslının durduğu ansekai.dev adresiyle.
Cevap: `text/plain; charset=utf-8`, `Cache-Control: public, max-age=60`. Metin her zaman İngilizcedir.

### `Ansekai/frontend/src/app/privacy/page.tsx` — gizlilik sayfası
### `Ansekai/frontend/src/app/refunds/page.tsx` — iade politikası sayfası
### `Ansekai/frontend/src/app/terms/page.tsx` — kullanım şartları sayfası

Üç dosya, belge adı dışında (`"privacy"`, `"refunds"`, `"terms"`) aynıdır. Her birinde aynı üç parça vardır.

#### `generateMetadata({ searchParams })`
Next.js bunu `<head>` oluşturmak için çağırır. Sorgudan `lang` okur ve `components/legal/legal-page` içinden `legalMetadata(<document>, lang)` döndürür. Bu yardımcı dili seçer (istenirse `en` veya `tr`, yoksa site dili) ve başlık, açıklama, canonical bağlantı, `hreflang` alternatifleri ve OpenGraph verisini üretir.

#### `Page({ searchParams })` (varsayılan export)
Sorgu asenkron okunduğu için `Document`'ı `Suspense` içine sarar (fallback null).

#### `Document({ searchParams })` (özel)
`lang` değerini await eder ve `<LegalPage document="..." asked={lang} />` çizer. `LegalPage`, site rolü `node` ise 404 döndürür, dili seçer, metni sitenin `legal` ayarları ve host ile `legalText(...)` içinden alır ve tarihi `legalVersion` içinden gösterir.

### `Ansekai/frontend/src/app/share-image/route.tsx` — bağlantı önizleme resmi

`app/page.tsx` içinden (OpenGraph resmi) ve `pages` site haritası bölümünden bağlanır.

#### `fonts` (sabit)
`src/app/fonts/fredoka-500.woff` ve `fredoka-700.woff` dosyalarını modül yüklenirken bir kez okuyan bir promise'tir (`process.cwd()` göreli); her istek bunu yeniden kullanır.

#### `GET(request)`
Siteyi `fetchSite(header x-ansekai-client)` ile yükler; site dili için tanıtım içeriğini, host'u `originOf(request.headers)` ile, SEO açıklamasının ilk cümlesini (noktadan ve ardından boşluktan bölünerek) ve ilk dört `engines.items` öğesini alır. 1200x630 boyutunda bir `ImageResponse` döndürür (`next/og` içinden, JSX'i PNG'ye çevirir): üstte Ansekai logosu ve host, büyük hero başlığı, cümle ve altta dört motor kutusu; motorun `status` değeri `ready` ise ad koyu, değilse gridir ve durum metni ready için yeşildir. Renkler sabit hex değerleridir. Header: `Cache-Control: public, max-age=60`. Yalnızca kelimeler vardır, fotoğraf yoktur. Not: site haritası route'larından farklı olarak `listed(site)` kontrolü yapmaz.

### `Ansekai/frontend/src/app/sitemap.xml/route.ts` — site haritası indeksi

#### `GET()`
Site ve origin'i alır. `listed(site)` ise `sitemapParts` (`pages`, `jams`, `legal`; `jams` sadece ana sayfa bir jam gösterirken) her girdisi için `<origin>/sitemaps/<part>.xml` adresine işaret eden bir `<sitemap><loc>` üretir; aksi halde indeks boştur. `xml()` üzerinden döndürür. Dokümantasyon sitesinin kendi site haritası vardır ve kendi `robots.txt` dosyası onu adıyla belirtir.

### `Ansekai/frontend/src/app/sitemaps/[name]/route.ts` — site haritasının bir parçası

`[name]` klasörü dinamik bir segmenttir: `/sitemaps/pages.xml` için `name = "pages.xml"` olur.

#### `GET(request, { params })`
Addan `.xml` uzantısını çıkarır. Ad `sitemapParts` içinde değilse veya site `listed` değilse 404 metni döndürür. `pages` parçası: tek bir URL, tanıtım sayfası `/`, `weekly`, öncelik 1.0, `/share-image` adresine işaret eden bir `image:image` ile; ardından `lib/pages` içindeki her sayfa `<lastmod>` ve resimlerinin her biri için bir `image:image` ile (`worldOf`: geniş olan ve yakın olanlar), ama yalnızca origin `siteAddress` (`https://ansekai.dev`) ise: başka bir sunucuda bu sayfalar, canonical'ı oraya giden kopyalardır. `jams` parçası: ana sayfanın gösterdiği game jam'ler (`fetchShownJams`), her biri kodu olmadan `/jam/<ad>` adresinde, `daily`, öncelik 0.8, resmiyle; hiç yoksa 404 döner. Bir jam, admin onu ana sayfaya koyunca kendiliğinden girer, bitince çıkar. `legal` parçası: `legalPaths` içindeki her yol için iki URL; sade adreste site dili, `?lang=<other>` adresinde diğer dil; her biri iki dil için `xhtml:link` alternatifleri artı `x-default` taşır (sade adres); `yearly`, öncelik 0.3. Tüm URL'ler `escape()` üzerinden geçer.

### Kullanılan yardımcılar (bu parçada değil, bilgi için)
`src/lib/sitemaps.ts` içinde `xml(body)` (XML başlığını, `application/xml` ve `max-age=60` ekler), `escape(text)` (`& < > "` karakterlerini varlıklara (entity) çevirir) ve `sitemapParts` bulunur. `src/lib/listing.ts` içinde `listed`, `publicOffers`, `monthlyPrice`, `plansOnShow`, `src/lib/plan-cards.ts` içinde `cardsOf` bulunur.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `groups` | 5 grup, 12 scope | Onay formunun gösterebildiği scope'lar |
| `changing` | 5 scope | Bir oyunu değiştirebilen olarak işaretlenen scope'lar |
| llms.txt önbelleği | `max-age=60` | 1 dakika |
| share-image önbelleği | `max-age=60` | 1 dakika |
| site haritası önbelleği (`xml`) | `max-age=60` | 1 dakika |
| paylaşım resmi boyutu | 1200 x 630 | Discord, X'in beklediği boyut |
| resimdeki motorlar | ilk 4 | `slice(0, 4)` |
| `sitemapParts` | `pages`, `jams`, `legal` | Site haritası parçaları |
| hukuki changefreq / öncelik | yearly / 0.3 | Site haritasında |
| tanıtım sayfası changefreq / öncelik | weekly / 1.0 | Site haritasında |
| istek id kontrolü | `/^[0-9a-f-]{36}$/` | `getOAuthRequest` içinde |

## Dikkat edilecek tuzaklar

- `src/proxy.ts` içindeki `pages` kümesi, buraya eklenen her yeni route'un ilk yol parçasını içermelidir; yoksa route bir yönetici sayfası gibi ele alınır.
- `/connect` bir cookie gerektirir: `getOAuthRequest` cookie olmadan null döndürür ve bu "süresi doldu" gibi görünür.
- Form `games: "all"` veya bir id listesi gönderir; backend her ikisini de anlamalıdır (belirsiz: backend kodu bu parçanın dışındadır).
- Başarılı bir approve/deny sonrasında form, tarayıcı sayfadan ayrılana kadar bilerek `pending` durumunda kalır.
- `.xml` uzantısı bir cast ile addan kesilir ve başka adları dışarıda tutan şey `sitemapParts` ile yapılan kontroldür.
- `share-image`, font dosyalarını `process.cwd()` altından okur; uygulama başka bir klasörden çalışırsa okuma yükleme sırasında başarısız olur.
- `llms.txt` bilerek yalnızca İngilizcedir; hukuki sayfalar ve onay sayfası çevrilir.
- `sitemapParts` listesine bir parça ekleyip `sitemaps/[name]/route.ts` içinde işlememek, onun legal dalına düşmesine yol açar.

## Nasıl değiştirilir

1. Onay sayfasına yeni bir scope eklemek için: `consent-form.tsx` içindeki `groups` içinde bir gruba ekleyin (veri değiştirebiliyorsa `changing` içine de), sonra metnini iki dil için `lib/i18n` içindeki `words.scopes` alanına ekleyin.
2. Yeni bir hukuki belge eklemek için: `legalPaths` ve `lib/legal.ts` içindeki metin tablolarına ekleyin, `terms/page.tsx` dosyasını kopyalayarak bir `page.tsx` içeren klasör oluşturun, klasör adını `src/proxy.ts` içindeki `pages` kümesine ekleyin. Site haritası ve `llms.txt` bunu `legalPaths` içinden alır (adını `llms.txt/route.ts` içindeki `legalNames` alanına ekleyin).
3. Yeni bir site haritası parçası eklemek için: adı `lib/sitemaps.ts` içindeki `sitemapParts` listesine ekleyin ve `sitemaps/[name]/route.ts` içindeki `GET` fonksiyonuna bir dal ekleyin.
4. Paylaşım resmini değiştirmek için: `share-image/route.tsx` içindeki `GET` fonksiyonunun JSX'ini düzenleyin; kelimeler için `lib/landing` içindeki tanıtım içeriğini değiştirin.
5. Bir motor sayfası, karşılaştırma ya da rehber eklemek için: burada bir şey yok, klasörler gruplarının her sayfasını `lib/pages` içindeki listeden üretir. `lib` rehberinin 2. bölümüne bakın.
6. Modellerin planlar hakkında okuduğunu değiştirmek için: `llms.txt/route.ts` içindeki `GET` fonksiyonunda metin satırlarını düzenleyin; planlar sunucudan, `/api/site`'tan gelir.
