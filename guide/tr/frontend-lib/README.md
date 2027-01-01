# frontend-lib: modül dizini

## Düz kelimelerle nedir

Ansekai, çok oyunculu oyunlar için bir backend'dir. Önce bilmen gereken kelimeler:

- **main**: merkezdeki Ansekai sunucusu. Siteyi, paneli (giriş yapılan kontrol ekranı) ve ağı çalıştırır. **node**, main'e katılan ve oyunları tutan ek bir sunucudur; sitesi yoktur.
- **Tsunagi**: Ansekai'nin üzerine kurulduğu io_uring ağ motoru. **Kura**: Tsunagi üzerine kurulu nesne deposu.
- **room**: kısa ömürlü bir oyun oturumu. **plugin**, **loop**, **room template**: oyun sahibinin yazdığı Luau betikleri (Luau, sunucunun çalıştırdığı betik dili). **Kumi**: bu betikleri düğümler olarak çizmenin görsel yolu.
- **world**: odaların kullandığı kayıtlı fizik sahnesi (duvar, zemin, kutu). **Paddle**: planları satan ve kartı alan şirket.

`frontend/src/lib` **sitenin alet çantasıdır**. Site, `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Bu klasörde sayfaların ve bileşenlerin içe aldığı (import) düz TypeScript dosyaları var. İçinde sunucu yok, veritabanı yok. Dört tür iş yapar:

1. HTTP ile **backend'e sormak** (`auth.ts`, `site-fetch.ts`, `site.ts`, `listing.ts`) ve tipli cevap vermek.
2. **Metin ve veri tutmak**: İngilizce ve Türkçe tüm metinler (`i18n.ts`, `landing.ts`, `legal.ts`), motor sayfaları, karşılaştırmalar ve rehberler (`pages/`), başlığın arkasındaki sahneler (`hero.ts`), seçenek listeleri (`modules.ts`, `countries.ts`), demo veri (`site-data.ts`), başlangıç betikleri (`starter-code.ts`).
3. **Gösterim için biçimlendirmek**: para, tarih, bayt, avatar harfleri, grafik sayıları, renkler (`billing.ts`, `format.ts`, `initials.ts`, `metrics.ts`, `color.ts`).
4. **Küçük tarayıcı aletleri**: Paddle.js yüklemek, ping ölçmek, bölgeleri bulmak, bir dünya dosyasını okumak, girişten sonra güvenli dönüş adresi tutmak, Markdown'ı güvenli HTML'e çevirmek (`paddle.ts`, `ping.ts`, `use-regions.ts`, `world-file.ts`, `return-to.ts`, `markdown.ts`).

`kumi/` alt klasörü (Kumi grafik derleyicisi) ayrı bir modüldür, bkz. [frontend-kumi](../frontend-kumi/README.md). Burada anlatılmaz.

## Sistemde nerede durur

```
tarayıcı
  |  HTTP
  v
server.mjs (özel Next sunucusu, x-ansekai-client = ziyaretçi adresi başlığını ekler)
  |
  v
proxy.ts --------> lib/site-fetch.ts (fetchSite, adminState), lib/pages (hangi sayfalar var), lib/listing.ts (listed)
  |
  v
app/*  sayfalar ve route'lar  ------>  lib/*  (bu modül)
components/*  ----------------------->  lib/*
                                          |
                                          |  fetch (cookie + x-ansekai-client + x-ansekai-frontend sırrı)
                                          v
                                   main'in backend'i  (/api/site, /api/auth/me, /api/games, /api/billing ...)

sadece tarayıcıda:  lib/paddle.ts -> cdn.paddle.com     lib/ping.ts, use-regions.ts -> /api/network/ping
```

Kim çağırır: `app/` altındaki sayfalar ve `components/` altındaki bileşenler. Birçok dosya sadece bir iki yerde kullanılır (örneğin `known-apps.ts` sadece `components/ui/app-mark.tsx` tarafından, `world-file.ts` sadece dünya sayfaları tarafından).

Ne çağırır: main'in backend'i (HTTP), `cdn.paddle.com` (script), tarayıcı (`sessionStorage`, `performance`, `navigator`) ve `marked` kütüphanesi. Dosyalar birbirini içe alır (bkz. ARCHITECTURE.tr.md) ve `metrics.ts`, `components/metric-chart`'tan bir tip alır.

## Dosyalar

Bölüm 1 [part-1.md](part-1.md), bölüm 2 [part-2.md](part-2.md). Başlıkların çapaları (anchor) bu dosyalardaki başlıkları izler.

| Dosya | Ne tutar | Nerede |
|---|---|---|
| `auth.ts` | Backend cevap tipleri (`User`, `Game`, `GameDetail`, modül ayar tipleri) ve sadece sunucuda çalışan veri çekiciler (`getCurrentUser`, `getGames`, `getGame`, ...) | [part-1](part-1.md#ansekaifrontendsrclibauthts--backend-cevap-tipleri-ve-sunucu-tarafı-veri-çekiciler-fetchers) |
| `billing.ts` | Abonelik, teklif, bakiye tipleri; para ve tarih metin yardımcıları; bir kartın gösterdiği aralığı `billing.test.ts` sınar | [part-1](part-1.md#ansekaifrontendsrclibbillingts--para-ve-abonelik-tipleri-ile-metin-yardımcıları) |
| `costs.ts` | Costs sayfasının tipleri, renkleriyle hizmetler ve metinleri: para, aylar, miktarlar ve fiyatlar | [Costs](../frontend-dashboard-costs/part-1.md#ansekaifrontendsrclibcoststs) |
| `color.ts` | `isHex`, `fromHsv`, `toHsv`, `contrast`, `lettersOn`: renk seçicinin ve e-posta düzenleyicisinin kullandığı haliyle renkler | [part-1](part-1.md#ansekaifrontendsrclibcolorts-renkler-ve-ne-kadar-okunabildikleri) |
| `countries.ts` | `countryCodes` (izin verilen alıcı ülkeleri) ve `guessCountry` | [part-1](part-1.md#ansekaifrontendsrclibcountriests--alıcı-ülkeleri) |
| `format.ts` | `toneOf`, `timeAgo`, `playerName`, `typeOf`, `bytes` | [part-1](part-1.md#ansekaifrontendsrclibformatts--küçük-gösterim-yardımcıları) |
| `hero.ts` | Açılış sayfasının başlığının arkasındaki sahneler, kuralları ve birini seçen betik: `heroScenes`, `savedScenes`, `sceneToShow`, `heroStyle`, `heroPick` | [part-1](part-1.md#ansekaifrontendsrclibherots-açılış-sayfasının-başlığının-arkasındaki-sahneler) |
| `i18n.ts` | Panelin tüm metinleri İngilizce ve Türkçe, `Language`, `isLanguage` | [part-1](part-1.md#ansekaifrontendsrclibi18nts--sitenin-ingilizce-ve-türkçe-metinleri) |
| `initials.ts` | Resmi olmayan hesap için iki harf | [part-1](part-1.md#ansekaifrontendsrclibinitialsts--avatar-için-harfler) |
| `known-apps.ts` | MCP ile bağlanan yapay zekâ uygulamalarının logoları, `knownApp` | [part-1](part-1.md#ansekaifrontendsrclibknown-appsts--yapay-zekâ-uygulamalarının-logoları) |
| `jams.ts`, `jam-scenes.ts` | Game jam'lerin tipleri ve metinleri, resimleri | [frontend-jams](../frontend-jams/part-1.md#libjamsts) |
| `landing.ts` | Açılış sayfasının her kelimesi, iki dil, ve yönetici düzenlemelerinin birleştirilmesi | [part-2](part-2.md#frontendsrcliblandingts--açılış-sayfasının-her-kelimesi-ingilizce-ve-türkçe-ve-birleştirme-mantığı) |
| `legal.ts` | Şartlar, gizlilik ve iade metni, iki dil, `legalVersion`, `legalText` | [part-2](part-2.md#frontendsrcliblegalts--kullanım-şartları-gizlilik-politikası-ve-iade-politikası-ingilizce-ve-türkçe) |
| `listing.ts` | `publicOffers`, `listed`, `monthlyPrice`, `plansOnShow` | [part-2](part-2.md#frontendsrcliblistingts--paddleın-ne-sattığı-ve-arama-motorlarının-siteyi-listeleyip-listeleyemeyeceği) |
| `markdown.ts` | `renderMarkdown` ve `renderInline`: Markdown'dan güvenli HTML'e | [part-2](part-2.md#frontendsrclibmarkdownts--docs-markdownını-güvenli-htmle-çevirir) |
| `metrics.ts` | Grafik tipleri ve sayı biçimlendiricileri | [part-2](part-2.md#frontendsrclibmetricsts--grafikler-için-tipler-ve-sayı-biçimlendiriciler) |
| `modules.ts` | Oyun modülleri menüsü ve modül ayarlarının seçenek listeleri | [part-2](part-2.md#frontendsrclibmodulests--modül-ayarlarının-seçenek-listeleri) |
| `pages/` | Motor sayfaları, karşılaştırmalar ve rehberler: liste, içerikleri, tipleri ve her birinin yeri (resimler ve renkler) | [part-2](part-2.md#frontendsrclibpages-motor-sayfaları-karşılaştırmalar-ve-rehberler) |
| `paddle.ts` | `loadPaddle`, `onPaddleEvent`, ödeme tipleri | [part-2](part-2.md#frontendsrclibpaddlets--paddlejsi-yükler-ve-olaylarını-paylaşır) |
| `ping.ts` | `timePing`, `speedOf` | [part-2](part-2.md#frontendsrclibpingts--bu-tarayıcıdan-bir-sunucuya-ping-ölçer) |
| `plan-cards.ts` | `cardsOf`, `editableWords`: açılış sayfasındaki plan kartları ve adminin onlardaki sözleri | [part-2](part-2.md#frontendsrclibplan-cardsts--açılış-sayfasının-kartları) |
| `plans.ts` | `Plan`, `OwnPlan`, `perksOf`, `statsOf`, `ownPlan` ve sayıların metinleri; `plans.test.ts` onu sınar | [part-2](part-2.md#frontendsrclibplansts--planlar-ve-limitlerinden-yazılan-metinleri) |
| `app-code.ts` | Authenticator uygulamasının bu sekmede en son kullanılan kodunu hatırlar | [admin tarafının kapısı](../frontend-app-admin/part-3.md#libapp-codets--uygulamanın-kullanılmış-bir-kodu) |
| `came-from.ts` | `cameFrom` | [part-2](part-2.md#frontendsrclibcame-fromts--birinin-hangi-bağlantıyla-geldiği) |
| `return-to.ts` | `safeReturn`, `invitation`, `keptReturn`, `takeReturn`, `returnKey` | [part-2](part-2.md#frontendsrclibreturn-tots--bir-oturum-açmanın-devam-ettiği-yer) |
| `site-data.ts` | `siteDescription`, `pictureAlt`, demo resimler, grafik sayıları, `codeSamples` | [part-2](part-2.md#frontendsrclibsite-datats--resimler-grafik-sayıları-kod-örnekleri) |
| `site-fetch.ts` | `Site`, `fetchSite`, `adminState`, `adminNetwork`, `backendHeaders`, `fallbackSite` | [part-2](part-2.md#frontendsrclibsite-fetchts--backende-site-ve-yönetici-durumunu-sorar) |
| `site.ts` | Sayfa tarafı `getSite`, `siteOrigin`, `originOf` | [part-2](part-2.md#frontendsrclibsitets--fetchsiteın-sayfa-tarafı-sürümü) |
| `sitemaps.ts` | Elle yazılmış site haritası XML yardımcıları | [part-2](part-2.md#frontendsrclibsitemapsts--elle-yazılmış-site-haritaları) |
| `starter-code.ts` | Yeni bir plugin, loop veya room'un başlangıç kodu | [part-2](part-2.md#frontendsrclibstarter-codets--yeni-bir-betiğin-başlangıç-hâli) |
| `use-regions.ts` | React hook'u `useRegions`: bu tarayıcının ping'iyle bölgeler | [part-2](part-2.md#frontendsrclibuse-regionsts--react-hooku-ağın-bölgeleri-ve-bu-tarayıcının-pingleri) |
| `world-file.ts` | `AWLD` dünya dosyası için `readWorld`, `writeWorld` | [part-2](part-2.md#frontendsrclibworld-filets--bir-dünyanın-dosyasını-okur-ve-yazar) |

Her bölüm dosyası ayrıca üç bölümle biter: "Ayarlar, sabitler ve limitler", "Dikkat edilmesi gerekenler" (bölüm 2'de "Isıran şeyler") ve "Nasıl değiştirilir".

## Ana kavramlar

- **Sadece sunucu / istemci için güvenli.** `auth.ts` ve `site.ts` `import "server-only"` ile başlar; bir istemci bileşeni onları içe almamalı (sadece tipler, `import type` ile). `site-fetch.ts`'te bu koruma yok, çünkü `proxy.ts` onu kullanır.
- **Varsayılan kapalı.** Backend'e ulaşılamazsa `fetchSite` `fallbackSite` döner: kapalı bir site. Özel bir site, sunucusu çöktü diye asla açılmaz.
- **Ziyaretçi adresi ve sır.** Özel sunucu ziyaretçi adresini `x-ansekai-client` başlığına koyar. `backendHeaders` bunu `ANSEKAI_FRONTEND_SECRET` sırrıyla gönderir; böylece backend "bu makine" ile "internet"i ayırır.
- **Çekiciler farklı şekillerde hata verir.** Bazıları hatayı yutup güvenli bir varsayılan döner, bazıları fırlatır. Bölüm 1'deki "Dikkat edilmesi gerekenler"e bak.
- **İki dil, iki kopya.** `i18n.ts` tip denetimlidir (eksik anahtar derleme hatasıdır). `landing.ts` ve `legal.ts` elle eşit tutulan iki ayrı kopyadır.
- **Açılış metni birleştirme.** Yönetici sadece değişeni kaydeder (`changedFrom`); sayfa onu varsayılanların üstüne koyar (`merge`, `landingContent`).
- **Planlar sunucudan gelir.** Admin onları orada yapar. `plans.ts` metinlerini limitlerden yazar, böylece hiçbir metin başka bir sayı söylemez. Yalnızca arama motorları için olan sayfalar fiyatları sabit metin olarak anar.
- **Güvenli Markdown.** `markdown.ts` ham HTML'i kaçırır (escape) ve link ile resim adreslerini izin listesine bağlar.
- **Dönüş adresi.** Girişten sonra yalnızca üç hedefe izin vardır (`safeReturn`): `/connect?request=<uuid>`, `?code=` olan ya da olmayan `/jam/<ad>` ve `?jam=` ile `&code=` olan ya da olmayan `/dashboard/jams`.

## Yeni gelen için okuma sırası

1. Bu sayfa, sonra büyük resim için [ARCHITECTURE.tr.md](../../../frontend/src/lib/ARCHITECTURE.tr.md).
2. [part-1](part-1.md): "Baştan sona nasıl çalışır", sonra `auth.ts` ve `billing.ts`.
3. [part-2](part-2.md): "Baştan sona nasıl çalışır", sonra `site-fetch.ts`, `site.ts`, `listing.ts`.
4. `i18n.ts`, sonra `landing.ts` (birleştirme mantığı).
5. Küçük yardımcılar ihtiyaç oldukça (`format.ts`, `paddle.ts`, `use-regions.ts`, `world-file.ts`).
6. Bir şeyi değiştirmeden önce her bölümün sonundaki "Dikkat edilmesi gerekenler" / "Isıran şeyler" ve "Nasıl değiştirilir".

İngilizce sürüm: [../../en/frontend-lib/README.md](../../en/frontend-lib/README.md).
