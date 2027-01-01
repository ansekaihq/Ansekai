# frontend-components-site: modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir: çevrimiçi oyunlar için oda, depolama, eklenti (plugin) ve daha fazlasını çalıştıran bir hizmettir. Herkese açık sitesi, yani karşılama sayfası, `Ansekai/frontend` içindeki bir Next.js (React) uygulamasıdır. Bu modül `Ansekai/frontend/src/components/site` klasörüdür. Karşılama sayfasının ve hata sayfalarının görsel parçalarını (widget) tutar: başlığın arkasındaki sahne (bir resim ve videosu), 3D meyhane, yağmurlu 2D sokak, killcam, grafikler, SSS, fiyat kartları ve birkaç küçük yardımcı.

Buradaki hemen her şey sadece gösterir. Sayfa metni ve veriyi prop olarak verir, widget çizer. Birkaç widget backend'den kendi başına küçük şeyler çeker (sayılar, durum, site dili, bölgeler).

Karşılaşacağın kelimeler. Tsunagi, backend'in altındaki io_uring ağ motorudur. Kura nesne deposudur. Kumi, Ansekai'nin görsel (düğüm grafiği) ve Luau betik sistemidir. "Main", veritabanını ve admin'i tutan merkez sunucudur; "node" bir bölgedeki ek sunucudur. "Oda" (room) canlı bir maçtır. "Client component" `"use client"` taşır ve tarayıcıda çalışır; "server component" sunucuda render edilir.

## Sistemdeki yeri

```
src/app/page.tsx  ----prop---->  components/site/*  ----fetch---->  backend (C++)
src/app/not-found.tsx -> MissingPage -> LostPage, useSite
src/app/error.tsx, global-error.tsx -> LostPage, useWords
components/legal/cookie-notice.tsx -> useWords
```

- Onu çağıranlar: `src/app/page.tsx` (`MissingPage`, `LostPage` ve kancalar dışındaki tüm widget'lar), `src/app/not-found.tsx` (`MissingPage`), `src/app/error.tsx`, `src/app/global-error.tsx` (`LostPage`, `useWords`) ve `src/components/legal/cookie-notice.tsx` (`useWords`).
- Onun çağırdıkları: `/api/site/status` (NetworkStatus), `/api/site/numbers` (StatStrip), `/api/site` (`useSite`), `src/lib/use-regions.ts` içindeki `useRegions` (ServerBrowser, NetworkStatus), `src/lib/auth` içindeki `getCurrentUser` (StartLink), `src/lib/hero.ts` (başlığın arkasındaki sahneler), `src/lib/site-data.ts` (kod örnekleri), `src/lib/billing` ve `src/lib/plans.ts` (fiyatlar ve planlar), `src/lib/i18n` (sözlükler) ve `public/` altındaki modeller ve resimler.

## Dosyalar

| Dosya | Ne tutar | Ayrıntı |
|---|---|---|
| `code-tabs.tsx` | `codeSamples` içinden örneklerle sekmeli kod penceresi | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitecode-tabstsx--karşılama-sayfası-için-sekmeli-kod-penceresi) |
| `connection-lanes.tsx` | Bağlantı kiplerini, paketleri ve ağ grafiğini gösteren canvas animasyonu | [part-1.md](part-1.md#ansekaifrontendsrccomponentssiteconnection-lanestsx--bağlantı-kiplerini-anlatan-canvas-animasyonu) |
| `engine-strip.tsx` | Hero altındaki oyun motoru adları şeridi | [part-1.md](part-1.md#ansekaifrontendsrccomponentssiteengine-striptsx--heronun-altındaki-oyun-motorları-şeridi) |
| `faq.tsx` | Soru ve cevap akordeonu | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitefaqtsx--soruların-akordeonu) |
| `game-marquee.tsx` | Sonsuz kayan oyun adları listesi | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitegame-marqueetsx--sonsuz-kayan-oyun-adları-listesi) |
| `gauge.tsx` | Görünür olunca yükselen yarış kadranı | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitegaugetsx--görünür-olunca-yükselen-yarış-kadranı) |
| `hero-scene.tsx` | Başlığın arkasındaki sahne: bir resim, sonra videosu | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitehero-scenetsx-başlığın-arkasındaki-resim-ve-video) |
| `kumi-preview.tsx` | Çizilmiş Kumi düğüm grafiği (kartlar, teller, pinler) | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitekumi-previewtsx--bir-editör-penceresi-içinde-çizilmiş-kumi-grafiği) |
| `kumi-tour.tsx` | KumiPreview'u `data-kumi-step` ile yöneten sekmeli tur | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitekumi-tourtsx--kumipreviewu-yöneten-sekmeli-tur) |
| `lost-page.tsx` | 404, hata ve genel hata için ortak düzen | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitelost-pagetsx--404-hata-ve-genel-hata-sayfaları-için-ortak-düzen) |
| `jam-cards.tsx` | Ana sayfanın game jam'leri, açılan şeritler olarak | [frontend-jams](../frontend-jams/part-1.md#ana-sayfadaki-şeritler) |
| `missing-page.tsx` | 404 sayfası: tarayıcının sorduğu yazılar ve doküman adresiyle `LostPage` | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitemissing-pagetsx-sitenin-dilinde-404-sayfası) |
| `network-status.tsx` | `/api/site/status` ile ping çubukları ve günlük uptime şeridi | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitenetwork-statustsx--canlı-ping-çubukları-ve-günlük-çalışma-süresi-uptime-şeridi) |
| `physics-2d.tsx` | Canvas üzerinde Box2D (wasm) fiziğiyle yağmurlu sokak | [part-1.md](part-1.md#ansekaifrontendsrccomponentssitephysics-2dtsx--box2d-ile-simüle-edilmiş-yağmurlu-gece-sokağı) |
| `physics-3d.tsx` | Jolt (wasm) fiziğiyle 3D meyhane, sandığa düşen para ve mücevher | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitephysics-3dtsx--madeni-paraların-ve-mücevherlerin-gerçek-jolt-fiziğiyle-bir-sandığın-içine-düştüğü-3d-korsan-meyhanesi) |
| `pricing-plans.tsx` | Paddle fiyatlı plan kartları ve ay/yıl anahtarı | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitepricing-planstsx--açılış-sayfasının-plan-kartları-paddle-fiyatlarıyla) |
| `rewind-shot.tsx` | Oda geri sarmasını anlatan piksel sanat killcam | [part-2.md](part-2.md#ansekaifrontendsrccomponentssiterewind-shottsx--bir-odanın-isabeti-kontrol-etmek-için-zamanı-nasıl-geri-sardığını-gösteren-piksel-sanat-killcam) |
| `save-slots.tsx` | Dosya deposunu gösteren kayıt yuvası kartları | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitesave-slotstsx--depoda-tutulan-dosyaları-kayıt-yuvaları-olarak-gösteren-oyun-yükleme-ekranı) |
| `server-browser.tsx` | Tarayıcıda ölçülen pinglerle bölge listesi | [part-2.md](part-2.md#ansekaifrontendsrccomponentssiteserver-browsertsx--ziyaretçinin-tarayıcısından-ölçülen-pinglerle-çok-oyunculu-menü-tarzı-bölge-listesi) |
| `remember-link.tsx` | Sitenin açıldığı adrese bakar, böylece bağlantının etiketi ilk tıklamayla kaybolmaz. Hiçbir şey çizmez | [`came-from.ts`](../frontend-lib/part-2.md#frontendsrclibcame-fromts--birinin-hangi-bağlantıyla-geldiği) |
| `start-link.tsx` | Oturum açıksa panel açan başla düğmesi | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitestart-linktsx--oturum-açmış-kişiler-için-kontrol-paneli-aç-olan-başla-düğmesi) |
| `stat-strip.tsx` | `/api/site/numbers` ile dört canlı sayı | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitestat-striptsx--açılış-sayfasının-dört-canlı-sayısı-çevrimiçi-maçlar-oyunlar-çalışma-süresi) |
| `stories.tsx` | Müşteri alıntı kartları | [part-2.md](part-2.md#ansekaifrontendsrccomponentssitestoriestsx--müşteri-alıntı-kartları) |
| `use-language.ts` | `useSite()` ve `useWords()`, sitenin dilini ve doküman adresini çeken kancalar | [part-2.md](part-2.md#ansekaifrontendsrccomponentssiteuse-languagets--sitenin-yazılarına-ihtiyaç-duyan-istemci-sayfaları-için-bir-kanca) |
| `world-layers.tsx` | Bir yarış pisti ve odanın onu kontrol ettiği şekiller, Worlds kartı | [part-2.md](part-2.md#ansekaifrontendsrccomponentssiteworld-layerstsx--bir-bölüm-iki-kez-oyuncuların-gördüğü-ve-odanın-kontrol-ettiği-haliyle) |

CSS modülleri (her widget için bir tane, aynı ad artı `.module.css`): `code-tabs`, `connection-lanes`, `engine-strip`, `faq`, `game-marquee`, `gauge`, `hero-scene`, `kumi-preview`, `kumi-tour`, `lost-page`, `network-status`, `physics-scenes` (shared by physics-2d and physics-3d), `pricing-plans`, `rewind-shot`, `save-slots`, `server-browser`, `stat-strip`, `stories`, `world-layers`. Her biri yalnızca kendi widget'ını biçimler. `physics-scenes.module.css` iki fizik sahnesinin ortak dosyasıdır.

## Temel kavramlar

- Sunumsal widget: metni ve veriyi sayfadan alır, iş mantığı tutmaz.
- Görününce çalışma: animasyonlu widget'lar `IntersectionObserver` ile yalnızca ekrandayken çalışır, boyut için `ResizeObserver`, hareketi azaltma isteyenler için `prefers-reduced-motion` ile durağan resim kullanır. Effect'ler her zaman temizlik yapar.
- Wasm fizik: Box2D (2D) ve Jolt (3D) tarayıcıda WebAssembly olarak çalışır; nesneleri elle serbest bırakılmalıdır.
- Admin yazıları: site sahibi karşılama metnini admin panelinde yazar; `LandingContent` olarak gelir.
- Statik sayfa kuralı: `StartLink`, async server component'i `Suspense` içine alır, böylece sayfa statik kalır.

## Yeni gelen için okuma sırası

1. [part-1.md](part-1.md): "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. Küçük widget'lar: `faq`, `game-marquee`, `engine-strip`, `gauge`, `stories`, `hero-scene`.
3. [part-2.md](part-2.md): `start-link`, `use-language`, `stat-strip`, `pricing-plans`.
4. Canvas sahneleri: `connection-lanes`, `rewind-shot`, sonra `physics-2d` ve `physics-3d`, sonra `world-layers`.
5. Her bölümün sonundaki "Can yakan noktalar" ve "Nasıl değiştirilir" kısımlarını oku.
6. Sonra mimari: [ARCHITECTURE.tr.md](../../../frontend/src/components/site/ARCHITECTURE.tr.md).

İngilizce sürüm: [../../en/frontend-components-site/README.md](../../en/frontend-components-site/README.md).
