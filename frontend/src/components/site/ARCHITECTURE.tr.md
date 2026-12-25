# components/site: mimari

Kapsam: `Ansekai/frontend/src/components/site` içindeki 22 `.tsx`/`.ts` dosyası ve CSS modülleri. Sembol başına ayrıntı: [part-1](../../../../guide/tr/frontend-components-site/part-1.md), [part-2](../../../../guide/tr/frontend-components-site/part-2.md). Dizin: [README](../../../../guide/tr/frontend-components-site/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Kısa sözlük. Ansekai = bu sitenin sattığı oyun backend'i. Main = veritabanı ve admin'i tutan merkez sunucu; node = bölgedeki ek sunucu. Oda (room) = canlı maç. Kumi = görsel düğüm grafiği betik sistemi. Rewind = odanın gecikme telafisi. Wasm = WebAssembly. "Client component" = `"use client"` taşır, tarayıcıda çalışır.

## Parçalar ve nasıl konuşurlar

Modülün ortak bir state'i ve merkezi bir yöneticisi yok. Her widget bağımsızdır. İhtiyaçlarına göre gruplanırlar.

- Statik gösterim (effect yok): `engine-strip`, `game-marquee`, `stories`, `save-slots`, `kumi-preview`, `lost-page`, `faq` (client, yalnızca açık olan soru), `code-tabs`, `kumi-tour`, `gauge`, `launch-chart`, `pricing-plans` (client, aralık anahtarı).
- Canvas ya da WebGL sahneleri: `connection-lanes` ve `rewind-shot` (2D canvas, kendi döngüsü), `physics-2d` (Box2D wasm), `physics-3d` (three.js + Jolt wasm), `hero-village` ve `world-layers` (three.js).
- Veri çeken widget'lar: `network-status` (`/api/site/status`, `useRegions`), `server-browser` (`useRegions`), `stat-strip` (`/api/site/numbers`), `use-language` (`/api/site`).
- Server component: `start-link` (oturumu `getCurrentUser` ile okur).
- Çiftler: `kumi-tour`, `kumi-preview`'u sarar ve `data-kumi-step` özniteliğiyle yönetir; `physics-2d` ve `physics-3d` `physics-scenes.module.css` dosyasını paylaşır.

Çağıranlar: `src/app/page.tsx`, `useWords` dışındaki tüm widget'ları kullanır; `app/not-found.tsx`, `app/error.tsx`, `app/global-error.tsx` `LostPage` kullanır; `error.tsx`, `global-error.tsx` ve `components/legal/cookie-notice.tsx` `useWords` kullanır.

## Ana veri akışları

Prop akışı (çoğu widget):

```
admin paneli -> backend -> /api/site (LandingContent) -> page.tsx (server) -> prop -> widget -> DOM / canvas
src/lib/site-data.ts (codeSamples, launchNight) -> page.tsx -> CodeTabs, LaunchChart
```

Ağır sahne (physics-2d, physics-3d, hero-village, world-layers):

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
useWords    -> önce İngilizce -> fetch /api/site -> dictionaries[language]
StartLink   -> Suspense -> Resolved -> getCurrentUser() -> /dashboard ya da /login
```

## State ve nerede durur

- Yalnızca bellekte (React state, ref, canvas, GPU, wasm belleği). Örnekler: `faq` açık sırası, `pricing-plans` aralığı (varsayılan `"month"`), `code-tabs` etkin sekme, veri çeken widget'ların yüklenen verisi.
- Veritabanı: burada yok. Sayılar, durum, bölgeler ve yazılar backend'den gelir; backend kendi veritabanında tutar.
- Dosyalar: `public/` altındaki statik varlıklar (köy `/models/village/village.glb`, meyhane `.glb` modelleri `public/models/tavern/` altında, killcam resimleri). Hiçbir şey yazılmaz.
- Cookie: burada set edilen yok; `StartLink` oturumu yalnızca sunucuda okur.

## Thread'ler ve kilitler

Her şey tarayıcının ana thread'inde çalışır. Kilit yok. Eşzamanlılık yalnızca asenkrondur: dinamik import, `fetch`, `requestAnimationFrame` ve observer'lar. Wasm motorları (Box2D, Jolt) kare döngüsünden sabit adımla (1/60 sn) ve kare başına 0.1 sn ile sınırlı bir biriktiriciyle eşzamanlı çağrılır. Geç gelen bir asenkron sonuç sökülmüş bir widget'a dokunmamalıdır: effect'ler iptal bayrağı, `AbortController` (`useWords`) ve temizlik fonksiyonları kullanır.

## Nasıl bozulur ve nasıl toparlanır

- Fetch hataları (durum, sayılar, bölgeler, site dili): widget'lar varsayılanını (boş ya da İngilizce) korur ve yeniden denemez. `useWords` İngilizce kalır.
- Sahne yükleme hataları (wasm, model, resim): çoğunlukla sessizdir (`.catch(() => {})` ya da catch yok); poster ya da boş çerçeve kalır, sayfa çalışmaya devam eder.
- WebGL ya da wasm yoksa: sahne görünmez (unclear: sahne başına tam yedek davranış, bölümlere bak).
- `prefers-reduced-motion`: sahneler tek bir durağan resim çizer.
- Toparlanma sayfayı yenilemektir. Gözetmen (supervisor) yok.
- Asıl risk sızıntıdır: wasm nesneleri (`jolt.destroy`, Box2D `.delete()`) ve three.js GPU nesneleri temizlikte serbest bırakılmalıdır.

## Güvenlik sınırları

- Widget'lar ziyaretçinin tarayıcısında çalışır ve yalnızca backend'in döndürdüğüne güvenir. Hiç sır kullanmazlar.
- Admin'den gelen metin (`LandingContent`) React tarafından metin olarak basılır, yani kaçışlanır. (unclear: herhangi bir widget `dangerouslySetInnerHTML` kullanıyor mu; yeni eklemeden önce grep yap.)
- `server-browser` ve `network-status`, backend'in `useRegions` ile verdiği `probe` adreslerine ping atar; sayfa bunları ayrıca doğrulamaz.
- `start-link` yalnızca düğmeyi belirler; gerçek erişim denetimi panel rotalarında ve `src/proxy.ts` içindedir, burada değil.
- `pricing-plans`, Paddle tekliflerinden fiyat gösterir, ama gerçek tahsilatı ödeme anında backend belirler.

## Başarım sınırları

- Sınırlar: canvas'larda cihaz piksel oranı 2, physics-3d ve world-layers'da 1.75, hero-village'da 1.5; hero-village en çok 30 fps çizer; köy paketi yaklaşık 280 KB, yarış pistininki 200 KB.
- physics-3d en çok `maxLoot` = 70 parça tutar ve her `dropEvery` = 0.28 sn'de bir parça düşürür.
- Ağır kütüphaneler yalnızca kart ekrana yaklaşınca (400px pay) dinamik `import()` ile yüklenir.
- Ekran dışındaki sahneler kare döngüsünü durdurur.
- Veri çeken widget'lar mount başına bir kez çeker; yani çok sayıda `useWords` kullanıcısı çok kez çeker.

## Nasıl test edilir

Bu klasörü kapsayan test dosyası yok. `frontend` içindeki tek testler `src/lib/kumi/layout.test.ts`, `import.test.ts` ve `compile.test.ts` dosyalarıdır; bunlar `src/lib` içindeki Kumi ile ilgilidir, bu widget'larla değil. Kontrol görseldir: frontend'i çalıştırıp karşılama sayfasına bak (hareketi azaltma ve dar telefon genişliği dahil). Tip ve lint, frontend'in `tsc` ve `eslint` araçlarıyla çalışır.

## Nasıl eklenir / değiştirilir

- Yeni widget: `name.tsx` (ve `name.module.css`) oluştur, `"use client"` yalnızca state, effect ya da tarayıcı API'si gerekiyorsa ekle, sonra `src/app/page.tsx` içinde import et ve metni `LandingContent` ile `src/lib/i18n` üzerinden geçir ki en/tr uyumlu kalsın.
- Yeni animasyonlu sahne: `rewind-shot` kalıbını kopyala: `ResizeObserver`, `IntersectionObserver`, hareket azaltma için durağan kare, kare ve observer temizliği. Her wasm ya da GPU nesnesini serbest bırak.
- Yeni kod sekmesi: `src/lib/site-data.ts` içindeki `codeSamples` dizisine `{ label, code }` ekle.
- Yeni bağlantı kipi: sayfanın `ConnectionLanes`'e verdiği `modes` listesine ekle (`name`, `text`, `browsers`, `lost`); `"HTTP"` ve `"drops"` birebir metin eşleşmesiyle aranır.
- Yeni köy ya da meyhane modeli: modeli glb paketine ekle, anahtarını `models` içine ekle, `build` içinde yerleştir (köy, `bake`'ten önce) ya da `run` içindeki `props`'a satır ekle (meyhane).
- Yeni Kumi resim ayrıntısı: `kumi-preview.tsx` içindeki `cards` ve `wires`'ı düzenle; tur noktalarını ve `data-kumi-step` CSS kurallarını uyumlu tut.
- Yeni hata sayfası yolu: sayfanın `ways` dizisine bir `Way` ekle; yeni ikon `lost-page.tsx` içindeki `Icon` ve `paths`'e girer.
- Yeni istatistik: `stat-strip.tsx` içinde `Labels` ve `Numbers`, `StatStrip` içinde bir satır, backend `/api/site/numbers` rotası ve karşılama içeriği.
- Fiyat sırası: `ids`, `words.plans` ile aynı sırada kalmalıdır.
- Her özellik için CHANGELOG.md'de Unreleased altına bir satır ekle.
