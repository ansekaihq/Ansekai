# Mimari: küçük route klasörleri (compare, connect, engines, guides, llms.txt, privacy, refunds, share-image, sitemap.xml, sitemaps, terms)

Sembol sembol ayrıntılı anlatım: [guide/tr/frontend-app-small](../../../guide/tr/frontend-app-small/README.md) ([part-1](../../../guide/tr/frontend-app-small/part-1.md)). İngilizce: [ARCHITECTURE-small.md](ARCHITECTURE-small.md).

## Parçalar ve birbirleriyle konuşmaları

```
 src/proxy.ts  --(pages kümesi, site rolü, public bayrağı)-->  route klasörleri
   connect/page.tsx -> connect/consent-form.tsx (istemci) -> /api/oauth/approve | /api/oauth/deny
   pay/page.tsx -> pay/pay-form.tsx (istemci) -> backend GET /api/billing/link, sonra Paddle.js
   terms|privacy|refunds/page.tsx -> components/legal/legal-page (LegalPage, legalMetadata)
   engines|compare|guides/[slug]/page.tsx -> components/pages/article (Article, articleMetadata, articleSlugs) -> lib/pages
   llms.txt/route.ts -> getSite, siteOrigin, publicOffers, listed, monthlyPrice, landingContent, pages
   share-image/route.tsx -> fetchSite, landingContent, originOf, next/og ImageResponse
   sitemap.xml/route.ts, sitemaps/[name]/route.ts -> getSite, siteOrigin, listed, fetchShownJams, sitemapParts, xml, escape
```

Her klasör incedir. Motor sayfalarının, karşılaştırmaların ve rehberlerin metni, resimleri ve renkleri `lib/pages` içinde, görünüşleri `components/pages` içinde, hukuki sayfa metinleri `lib/legal` içinde, onay metinleri `lib/i18n` içinde, tanıtım metinleri `lib/landing` içindedir. Planlar sunucudan `/api/site` ile gelir.

## Ana veri akışları

Onay:
```
program -> backend /oauth/authorize -> tarayıcı /connect?request=<id>
  Consent(): hata/istek yok -> Problem
             kullanıcı yok  -> redirect /login?next=/connect?request=<id>
             getOAuthRequest -> null -> "süresi doldu" Problem
             değilse ConsentForm -> POST approve {request, scopes, games:"all"|[id'ler]} ya da deny {request}
                                 -> cevap {redirect} -> window.location.assign(redirect)
```

Makine tarafından okunanlar:
```
bot   -> /sitemap.xml -> /sitemaps/pages.xml, /sitemaps/jams.xml (tanıtım sayfasında bir game jam varken) ve /sitemaps/legal.xml indeksi
      -> /sitemaps/<name>.xml -> urlset (pages: "/" + share-image ve yalnızca ansekai.dev'de lastmod ve resimleriyle lib/pages sayfaları; jams: tanıtım sayfasındaki her jam'in sayfası, kodu olmadan, resmiyle; legal: her yol için hreflang'lı 2 dil)
model -> /llms.txt -> site + planlar (ödeme açıksa Paddle fiyatı, değilse sabit fiyat) + hukuki bağlantılar + lib/pages sayfaları
sohbet uygulaması -> /share-image -> 1200x630 PNG
```
`llms.txt`, `sitemap.xml` ve `sitemaps/*` yalnızca `listed(site)` iken cevap verir; yoksa 404 (indeks: boş). `share-image` `listed` kontrolü yapmaz.

## Durum ve nerede yaşadığı

Bu modül veritabanına ya da dosyaya yazmaz. Durum:
- Bellek (tarayıcı): `ConsentForm` durumu (`scopes`, `every`, `games`, `pending`, `error`).
- Okunan dosyalar: `share-image`, `fredoka-500.woff` ve `fredoka-700.woff` dosyalarını modül yüklenirken bir kez okuyup `fonts` promise'inde tutar.
- Geri kalan her şey istek başına backend'den okunur (site, teklifler, OAuth isteği).

## Thread'ler ve kilitler

Bu modülde yok. Next.js sunucusunda (async) ve tarayıcıda çalışır. `fonts` promise'ini tüm istekler paylaşır.

## Nasıl bozulur, nasıl toparlanır

- `publicOffers` her hatada null döndürür; fiyatlar planların kendi fiyatına döner.
- `getOAuthRequest`, cookie yoksa, id biçimi bozuksa veya cevap ok değilse null döndürür; sayfa "süresi doldu" gösterir.
- Form, kötü cevapta ya da ağ hatasında `words.failed` gösterir ve kontrolleri tekrar açar.
- Başarılı approve/deny sonrası form, tarayıcı ayrılana kadar bilerek `pending` kalır.
- `share-image`: font dosyaları okunamazsa (çalışma klasörü farklıysa) yükleme başarısız olur (belirsiz: tam hata davranışı Next.js çalışma zamanına bağlı).

## Güvenlik sınırları

- Proxy, sunucu kurulu değilse, node ise veya herkese açık değilse 404 verir.
- `/connect` `robots: { index: false }` taşır, giriş yapmış kullanıcı ister ve kullanıcının cookie'sini backend'e iletir.
- `/pay` `robots: { index: false }` taşır ve kimsenin giriş yapmasını istemez: bağlantıyı maille alan herkes orada öder. Kart yazılmadan önce hesabı e-postasının ilk harfiyle ya da ödemenin hiçbir hesaba ait olmadığını gösterir; tutar ve gerisi Paddle'ın checkout'unda durur.
- `getOAuthRequest` backend'i çağırmadan önce id biçimini (`/^[0-9a-f-]{36}$/`) kontrol eder.
- Form yalnızca `groups` içindeki scope'ları gösterebilir; asıl karar backend'dedir (belirsiz: backend kodu bu modülün dışında). `changing` içindeki scope'lar bir oyunu değiştirebilen olarak etiketlenir. Form, uygulamanın doğrulanmadığı uyarısını gösterir (`words.unverified`).
- Approve ya da deny sonrası yönlendirme, onu kontrol etmiş olan backend'in cevabından gelir; form onu yalnızca şeması sayfadan çıkıyorsa izler (`leavesThePage`: `javascript:`, `data:` ve benzerleri olmaz).
- Site haritası URL'leri `escape()` içinden geçer. Harita parçasının adı `sitemapParts` ile kontrol edilir.
- `llms.txt` sır içermez.
- `engines`, `compare` ve `guides` altındaki sayfalar herkes için aynıdır ve istekten hiçbir şey okumaz (`ensureStatic = "navigation"`, aksi halde derlemeyi hatayla durdurur). Kimin görebileceğine her istekte `src/proxy.ts` karar verir.

## Başarım sınırları

`lib/pages` sayfaları bir kez derlenir; bir istek yalnızca proxy'nin sitenin açık olup olmadığını sormasına mal olur. Cache-Control: bu sayfalar ortak önbelleklerde 60 sn (`next.config.ts` koyar), `llms.txt`, `share-image` ve haritalar (`xml()`) 60 sn; böylece adminin değişikliği bir dakika içinde görünür. `llms.txt` ya da bir haritanın 404'ü `no-store` olur. Paylaşım resmi yalnızca ilk 4 motoru gösterir. Teklifler `cache: "no-store"` ile alınır.

## Nasıl test edilir

`Ansekai/frontend` içinde bu route'ları kapsayan bir test dosyası yok (bunları anan testler arandı, bulunamadı). (belirsiz: repodaki başka e2e testlerinin bunlara dokunup dokunmadığı.)

## Nasıl eklenir veya değiştirilir

1. Yeni scope: `connect/consent-form.tsx` içindeki `groups` içinde bir gruba ekleyin (veri değiştiriyorsa `changing` içine de); metnini iki dilde `lib/i18n` içindeki `words.scopes` alanına ekleyin.
2. Yeni hukuki belge: `legalPaths` ve `lib/legal.ts` içindeki metin tablolarına ekleyin; `terms/page.tsx` dosyasını yeni klasöre kopyalayın; klasör adını `src/proxy.ts` içindeki `pages` kümesine ekleyin; adını `llms.txt/route.ts` içindeki `legalNames` alanına ekleyin.
3. Yeni harita parçası: `lib/sitemaps.ts` içindeki `sitemapParts` listesine ekleyin ve `sitemaps/[name]/route.ts` içine bir dal ekleyin (yoksa legal dalına düşer).
4. Paylaşım resmini değiştirmek: `share-image/route.tsx` içindeki `GET` fonksiyonunun JSX'ini düzenleyin; kelimeler `lib/landing` içinden gelir.
5. Model metnini değiştirmek: `llms.txt/route.ts` içindeki `GET` fonksiyonunu düzenleyin; planlar tanıtım sayfasının kartlarıdır.
6. Yeni motor sayfası, karşılaştırma ya da rehber: burada bir şey yok, [lib](../lib/ARCHITECTURE.tr.md)'e bakın. Klasörler gruplarının her sayfasını listeden üretir. Yeni bir grup, `pageGroups` içinde bir ad, bu üçü gibi bir klasör ve `next.config.ts` içindeki iki önbellek kuralında adını ister.
7. Yeni her route klasörü: ilk yol parçasını `src/proxy.ts` içindeki `pages` kümesine ekleyin.
