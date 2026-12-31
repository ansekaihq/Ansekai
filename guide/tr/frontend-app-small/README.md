# frontend-app-small: web uygulamasının küçük route klasörleri

## Nedir, basitçe

Ansekai, çok oyunculu oyunlar için bir backend'dir (hesaplar, kayıtlar, gerçek zamanlı veritabanı, odalar, plugin'ler) ve bir web paneli vardır. Panel ve tanıtım sitesi `Ansekai/frontend` içindeki tek bir Next.js uygulamasıdır. Next.js'te `src/app` altındaki her klasör bir URL olur. `page.tsx` bir HTML sayfası çizer. `route.ts` / `route.tsx` bir HTTP isteğine istenen içerikle (metin, XML, resim) cevap verir.

Bu modül, o uygulamanın on bir küçük klasörüdür. Hepsi incedir: site ayarlarını ya da `lib` içindeki bir listeyi okur ve sonucu döndürür.

- `connect`: OAuth onay sayfası. Dışarıdaki bir program (örneğin uzak MCP sunucusu üzerinden Claude Code) kullanıcısını buraya gönderir ve "bu uygulama Ansekai hesabını kullanabilir mi?" diye sorar.
- `engines/[slug]`, `compare/[slug]`, `guides/[slug]`: insanların arama ile bulduğu sayfalar, örneğin "Multiplayer backend for Godot" ya da Nakama ile bir karşılaştırma.
- `llms.txt`: yapay zeka modelleri için sitenin düz metin özeti.
- `terms`, `privacy`, `refunds`: üç hukuki sayfa.
- `share-image`: site bağlantısı Discord, X vb. yerlere yapıştırılınca görünen 1200x630 resim.
- `sitemap.xml` ve `sitemaps/[name]`: arama motorları için site haritası.

## Sistemde nerede durur

```
tarayıcı / arama motoru / yapay zeka modeli / dış program
        |
   src/proxy.ts   (kapı: kurulu değilse, node ise ya da herkese açık değilse 404; "pages" kümesi izin verilen ilk yol parçalarını listeler)
        |
   bu route klasörleri
        |
   getSite / fetchSite / siteOrigin / publicOffers / getOAuthRequest   (src/lib)
        |
   backend HTTP API (/api/billing/offers, /api/oauth/request, /api/oauth/approve, /api/oauth/deny)
```

Onları kim çağırır: tarayıcılar, tarayıcı botları ve (`/connect` için) backend'in `/oauth/authorize` yönlendirmesi. Onlar neyi çağırır: `src/lib` ve `src/components` içindeki yardımcılar; onay formu ise iki OAuth API ucunu çağırır (kodları bu modülün dışındadır).

## Dosyalar

| Dosya | Ne tutar | Nerede okunur |
|---|---|---|
| `connect/consent-form.tsx` | İstemci formu: scope anahtarları, oyun seçimi, İzin ver / Reddet | [part-1](part-1.md#ansekaifrontendsrcappconnectconsent-formtsx--istemci-tarafı-onay-formu) |
| `connect/page.tsx` | Sunucu sayfası: isteği, girişi, süre dolmasını kontrol eder | [part-1](part-1.md#ansekaifrontendsrcappconnectpagetsx--connect-sunucu-sayfası) |
| `jam/[slug]/page.tsx` | Bir game jam'in sayfası | [frontend-jams](../frontend-jams/part-1.md#bir-jamin-sayfası) |
| `engines`, `compare`, `guides`: `[slug]/page.tsx` | Motor sayfalarının, karşılaştırmaların ve rehberlerin üç rotası | [part-1](part-1.md#ansekaifrontendsrcappenginescompareguidesslugpagetsx-motor-sayfaları-karşılaştırmalar-ve-rehberler) |
| `pay/page.tsx`, `pay/pay-form.tsx` | Paddle'ın bir ödeme bağlantısının sayfası, onu maille alan herkes için | [part-1](part-1.md#ansekaifrontendsrcapppay--bir-ödeme-bağlantısının-sayfası) |
| `llms.txt/route.ts` | Modeller için metin: planlar, fiyatlar, bağlantılar | [part-1](part-1.md#ansekaifrontendsrcappllmstxtroutets--dil-modelleri-için-metin) |
| `privacy/page.tsx` | Gizlilik sayfası | [part-1](part-1.md#ansekaifrontendsrcappprivacypagetsx--gizlilik-sayfası) |
| `refunds/page.tsx` | İade politikası sayfası | [part-1](part-1.md#ansekaifrontendsrcapprefundspagetsx--iade-politikası-sayfası) |
| `terms/page.tsx` | Kullanım şartları sayfası | [part-1](part-1.md#ansekaifrontendsrcapptermspagetsx--kullanım-şartları-sayfası) |
| `share-image/route.tsx` | Bağlantı önizleme PNG'si | [part-1](part-1.md#ansekaifrontendsrcappshare-imageroutetsx--bağlantı-önizleme-resmi) |
| `sitemap.xml/route.ts` | Site haritası indeksi | [part-1](part-1.md#ansekaifrontendsrcappsitemapxmlroutets--site-haritası-indeksi) |
| `sitemaps/[name]/route.ts` | `pages`, `jams` ve `legal` harita parçaları | [part-1](part-1.md#ansekaifrontendsrcappsitemapsnameroutets--site-haritasının-bir-parçası) |

[part-1](part-1.md) içindeki diğer bölümler: [genel bakış](part-1.md#bu-bölüm-nedir), [akış](part-1.md#baştan-sona-nasıl-çalışır), [sabitler ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar), [tuzaklar](part-1.md#dikkat-edilecek-tuzaklar), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir).

Modülün mimarisi: [ARCHITECTURE-small.tr.md](../../../frontend/src/app/ARCHITECTURE-small.tr.md). İngilizce: [README](../../en/frontend-app-small/README.md).

## Temel kavramlar

- **Route klasörü**: `src/app` altında URL'ye dönüşen klasör.
- **Proxy** (`src/proxy.ts`): her istekten önce çalışır. `pages` kümesi, buradaki her route'un ilk yol parçasını içermelidir. Motor sayfaları, karşılaştırmalar ve rehberler onun yerine `lib/pages` listesiyle kontrol edilir.
- **Derlenmiş sayfa**: motor sayfaları, karşılaştırmalar ve rehberler derlemede bir kez üretilir ve herkes için aynıdır.
- **`listed(site)`**: site herkese açıksa, tanıtım sayfası varsa ve tanıtım SEO ayarı görünürse true olur. `llms.txt`, `sitemap.xml` ve `sitemaps/*` yalnızca o zaman cevap verir.
- **Scope**: `games:read` gibi tek bir izin metni. Onay formu scope'ları gruplar halinde gösterir.
- **Suspense**: sorguyu veya cookie'leri okuyan async sunucu component'lerini sarar.
- **`ImageResponse`** (`next/og`): JSX'i PNG'ye çevirir.

## Yeni gelen için okuma sırası

1. [Bu bölüm nedir](part-1.md#bu-bölüm-nedir) ve [akış](part-1.md#baştan-sona-nasıl-çalışır).
2. Üç hukuki sayfa (en basit dosyalar), sonra `sitemap.xml` ve `sitemaps/[name]`.
3. `llms.txt`, `share-image` ve motor sayfaları, karşılaştırmalar ve rehberlerin üç klasörü.
4. `connect/page.tsx`, sonra `connect/consent-form.tsx` (en büyük dosya).
5. [Tuzaklar](part-1.md#dikkat-edilecek-tuzaklar) ve [nasıl değiştirilir](part-1.md#nasıl-değiştirilir).
6. Sonra [ARCHITECTURE-small.tr.md](../../../frontend/src/app/ARCHITECTURE-small.tr.md).
