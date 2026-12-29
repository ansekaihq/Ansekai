# components/site: mimari

Kapsam: `Ansekai/frontend/src/components/site` içindeki 24 `.tsx`/`.ts` dosyası ve CSS modülleri. Sembol başına ayrıntı: [part-1](../../../../guide/tr/frontend-components-site/part-1.md), [part-2](../../../../guide/tr/frontend-components-site/part-2.md). Dizin: [README](../../../../guide/tr/frontend-components-site/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Kısa sözlük. Ansekai = bu sitenin sattığı oyun backend'i. Main = veritabanı ve admin'i tutan merkez sunucu; node = bölgedeki ek sunucu. Oda (room) = canlı maç. Kumi = görsel düğüm grafiği betik sistemi. Rewind = odanın gecikme telafisi. Wasm = WebAssembly. "Client component" = `"use client"` taşır, tarayıcıda çalışır.

## Parçalar ve nasıl konuşurlar

Modülün ortak bir state'i ve merkezi bir yöneticisi yok. Her widget bağımsızdır. İhtiyaçlarına göre gruplanırlar.

- Statik gösterim (effect yok): `engine-strip`, `game-marquee`, `stories`, `save-slots`, `kumi-preview`, `lost-page`, `faq` (client, yalnızca açık olan soru), `code-tabs`, `kumi-tour`, `gauge`, `pricing-plans` (client, aralık anahtarı).
- Canvas ya da WebGL sahneleri: `connection-lanes` ve `rewind-shot` (2D canvas, kendi döngüsü), `physics-2d` (Box2D wasm), `physics-3d` (three.js + Jolt wasm), `world-layers` (three.js).
- Bir resim ve videosu: `hero-scene`, başlığın arkasında `src/lib/hero.ts` sahnelerinden biri. Çevresindeki bölümde sağ tıklama menüsü yoktur, tarayıcı orada videonun menüsünü açardı.
- Veri çeken widget'lar: `network-status` (`/api/site/status`, `useRegions`), `server-browser` (`useRegions`), `stat-strip` (`/api/site/numbers`), `use-language` (`/api/site`) ve onu kullanan 404 sayfası `missing-page`.
- Server component: `start-link` (oturumu `getCurrentUser` ile okur).
- Çiftler: `kumi-tour`, `kumi-preview`'u sarar ve `data-kumi-step` özniteliğiyle yönetir; `physics-2d` ve `physics-3d` `physics-scenes.module.css` dosyasını paylaşır.

Çağıranlar: `src/app/page.tsx`, `MissingPage`, `LostPage` ve kancalar dışındaki tüm widget'ları kullanır; `app/not-found.tsx` `MissingPage`, `app/error.tsx` ve `app/global-error.tsx` `LostPage` kullanır; `error.tsx`, `global-error.tsx` ve `components/legal/cookie-notice.tsx` `useWords` kullanır.

## Ana veri akışları

Prop akışı (çoğu widget):

```
admin paneli -> backend -> /api/site (LandingContent) -> page.tsx (server) -> prop -> widget -> DOM / canvas
src/lib/site-data.ts (codeSamples) -> page.tsx -> CodeTabs
```

Başlığın arkasındaki sahne:

```
yönetim tarafı -> backend -> /api/site (hero) -> page.tsx: heroScenes(hero, language)
   hero bölümünde:       <style> heroStyle(scenes)     data-hero'ya ait renkler ve resim
                         <script> heroPick(scenes)     hiçbir şey çizilmeden: sahneyi seçer, data-hero yazar, resmini önden ister
                         <HeroScene scenes>            gösterilen dışında her resim gizli ve lazy
   hydration sonrası:    HeroScene data-hero'yu okur -> o sahnenin <video>'su -> onPlaying -> resminin üstünde görünür
```

Ağır sahne (physics-2d, physics-3d, world-layers):

```
mount -> IntersectionObserver (rootMargin 400px)
   ekrana yaklaşınca -> dinamik import (box2d3-wasm / three + Jolt) + resimler ya da glb modelleri
   yüklenince -> run(): dünyayı kur -> requestAnimationFrame döngüsü
   ekran dışı -> döngü durur     unmount -> frame iptal, observer kapat, GPU / wasm nesnelerini serbest bırak
```

Canlı sayılar:

```
StatStrip   -> fetch /api/site/numbers (no-store) -> compact(value, language)
NetworkStatus -> fetch /api/site/status (no-store) + useRegions() -> ping çubukları + gün şeridi
ServerBrowser -> useRegions() -> /api/site/regions, sonra tarayıcıdan <probe>/api/network/ping
useSite     -> önce İngilizce, doküman adresi yok -> fetch /api/site -> { words, docsUrl }; useWords onun words alanı
StartLink   -> Suspense -> Resolved -> getCurrentUser() -> /dashboard ya da /login
```

## State ve nerede durur

- Yalnızca bellekte (React state, ref, canvas, GPU, wasm belleği). Örnekler: `faq` açık sırası, `pricing-plans` aralığı (varsayılan `"month"`), `code-tabs` etkin sekme, veri çeken widget'ların yüklenen verisi.
- Veritabanı: burada yok. Sayılar, durum, bölgeler ve yazılar backend'den gelir; backend kendi veritabanında tutar.
- Dosyalar: `public/` altındaki statik varlıklar (sahnelerin resim ve videoları `public/landing/hero/` altında, meyhane `.glb` modelleri `public/models/tavern/` altında, yarış pisti, killcam resimleri). Yöneticinin eklediği bir sahnenin dosyaları `/api/site/hero?id=` adresinden gelir. Hiçbir şey yazılmaz.
- Session storage: `hero`, bu sekmedeki son sahnenin id'si; `heroPick`'in betiği yazar.
- Cookie: burada set edilen yok; `StartLink` oturumu yalnızca sunucuda okur.

## Thread'ler ve kilitler

Her şey tarayıcının ana thread'inde çalışır. Kilit yok. Eşzamanlılık yalnızca asenkrondur: dinamik import, `fetch`, `requestAnimationFrame` ve observer'lar. Wasm motorları (Box2D, Jolt) kare döngüsünden sabit adımla (1/60 sn) ve kare başına 0.1 sn ile sınırlı bir biriktiriciyle eşzamanlı çağrılır. Geç gelen bir asenkron sonuç sökülmüş bir widget'a dokunmamalıdır: effect'ler iptal bayrağı, `AbortController` (`useSite`) ve temizlik fonksiyonları kullanır.

## Nasıl bozulur ve nasıl toparlanır

- Fetch hataları (durum, sayılar, bölgeler, site dili): widget'lar varsayılanını (boş ya da İngilizce) korur ve yeniden denemez. `useWords` İngilizce kalır.
- Sahne yükleme hataları (wasm, model, resim): çoğunlukla sessizdir (`.catch(() => {})` ya da catch yok); boş çerçeve kalır, sayfa çalışmaya devam eder. Başlamayan bir video, sahnesinin resmini bırakır.
- WebGL ya da wasm yoksa: sahne görünmez (unclear: sahne başına tam yedek davranış, bölümlere bak).
- `prefers-reduced-motion`: sahneler tek bir durağan resim çizer, `hero-scene` resminde kalır ve video yüklemez.
- Toparlanma sayfayı yenilemektir. Gözetmen (supervisor) yok.
- Asıl risk sızıntıdır: wasm nesneleri (`jolt.destroy`, Box2D `.delete()`) ve three.js GPU nesneleri temizlikte serbest bırakılmalıdır.

## Güvenlik sınırları

- Widget'lar ziyaretçinin tarayıcısında çalışır ve yalnızca backend'in döndürdüğüne güvenir. Hiç sır kullanmazlar.
- Admin'den gelen metin (`LandingContent`) React tarafından metin olarak basılır, yani kaçışlanır. Bu klasördeki hiçbir widget `dangerouslySetInnerHTML` kullanmaz.
- `server-browser` ve `network-status`, backend'in `useRegions` ile verdiği `probe` adreslerine ping atar; sayfa bunları ayrıca doğrulamaz.
- `start-link` yalnızca düğmeyi belirler; gerçek erişim denetimi panel rotalarında ve `src/proxy.ts` içindedir, burada değil.
- `pricing-plans`, Paddle tekliflerinden fiyat gösterir, ama gerçek tahsilatı ödeme anında backend belirler.

## Başarım sınırları

- Sınırlar: canvas'larda cihaz piksel oranı 2, physics-3d ve world-layers'da 1.75; yarış pistinin paketi yaklaşık 200 KB.
- `hero-scene`: bir ziyarette tek bir resim ve tek bir video yüklenir, başka sahneninki asla. Azaltılmış harekette ya da tarayıcı veri tasarrufu yapıyorsa hiç video yok. Görünmezken durur.
- physics-3d en çok `maxLoot` = 70 parça tutar ve her `dropEvery` = 0.28 sn'de bir parça düşürür.
- Ağır kütüphaneler yalnızca kart ekrana yaklaşınca (400px pay) dinamik `import()` ile yüklenir.
- Ekran dışındaki sahneler kare döngüsünü durdurur.
- Veri çeken widget'lar mount başına bir kez çeker; yani çok sayıda `useWords` kullanıcısı çok kez çeker.

## Nasıl test edilir

Bu klasörü kapsayan test dosyası yok. `npm test`'in çalıştırdıkları `src/lib` ile ilgilidir (Kumi ve `pricing-plans`'ın gösterdiği planların metinleri ve aralığı), bu widget'larla değil. Kontrol görseldir: frontend'i çalıştırıp karşılama sayfasına bak (hareketi azaltma ve dar telefon genişliği dahil). Tip ve lint, frontend'in `tsc` ve `eslint` araçlarıyla çalışır.

## Nasıl eklenir / değiştirilir

- Yeni widget: `name.tsx` (ve `name.module.css`) oluştur, `"use client"` yalnızca state, effect ya da tarayıcı API'si gerekiyorsa ekle, sonra `src/app/page.tsx` içinde import et ve metni `LandingContent` ile `src/lib/i18n` üzerinden geçir ki en/tr uyumlu kalsın.
- Yeni animasyonlu sahne: `rewind-shot` kalıbını kopyala: `ResizeObserver`, `IntersectionObserver`, hareket azaltma için durağan kare, kare ve observer temizliği. Her wasm ya da GPU nesnesini serbest bırak.
- Yeni kod sekmesi: `src/lib/site-data.ts` içindeki `codeSamples` dizisine `{ label, code }` ekle.
- Yeni bağlantı kipi: sayfanın `ConnectionLanes`'e verdiği `modes` listesine ekle (`name`, `text`, `browsers`, `lost`); `"HTTP"` ve `"drops"` birebir metin eşleşmesiyle aranır.
- Yeni meyhane modeli: `.glb` dosyasını `public/models/tavern/` altına, anahtarını `models` içine, bir satırı da `run` içindeki `props`'a ekle.
- Siteyle gelen, başlığın arkasında yeni bir sahne: dosyaları `public/landing/hero/` altına, kaydı `src/lib/hero.ts` içindeki `builtIn`'e, [lib](../../lib/ARCHITECTURE.tr.md)'e bak. Yönetici, kod değişmeden başkalarını ekler.
- Yeni Kumi resim ayrıntısı: `kumi-preview.tsx` içindeki `cards` ve `wires`'ı düzenle; tur noktalarını ve `data-kumi-step` CSS kurallarını uyumlu tut.
- Yeni hata sayfası yolu: sayfanın `ways` dizisine bir `Way` ekle; yeni ikon `lost-page.tsx` içindeki `Icon` ve `paths`'e girer.
- Yeni istatistik: `stat-strip.tsx` içinde `Labels` ve `Numbers`, `StatStrip` içinde bir satır, backend `/api/site/numbers` rotası ve karşılama içeriği.
- Fiyatlar: `pricing-plans` hazır kartlar alır, en ucuzu önce. Bir sırada kaç tane duracağını, iki ile sekiz arası için, `lib/plans` içindeki `columnsFor` söyler.
- Her özellik için CHANGELOG.md'de Unreleased altına bir satır ekle.
