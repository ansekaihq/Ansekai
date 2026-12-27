# frontend-components-site — bölüm 2: açılış sayfasının sahneleri, fiyatlandırma, istatistikler ve küçük yardımcılar

## Bu bölüm nedir

Ansekai bir oyun arka ucudur (backend; hesaplar, odalar, dosyalar, eklentiler ve daha fazlası). Herkese açık açılış sayfası (landing page), `Ansekai/frontend/src/app/page.tsx` dosyasındaki bir Next.js (React) sayfasıdır. `Ansekai/frontend/src/components/site` klasörü bu sayfanın yapı taşlarını barındırır. Bu bölüm o klasördeki on dosyayı alfabetik sırayla ele alır: 3D bir meyhane sahnesi (`physics-3d.tsx`), fiyat kartları (`pricing-plans.tsx`), canvas üzerinde bir killcam animasyonu (`rewind-shot.tsx`), kayıt yuvalarından oluşan bir "yükleme ekranı" (`save-slots.tsx`), gerçek bölgelere ping atan bir sunucu listesi (`server-browser.tsx`), "başla" düğmesi (`start-link.tsx`), sayı şeridi (`stat-strip.tsx`), müşteri alıntıları (`stories.tsx`), bir dil kancası (`use-language.ts`) ve bir yarış pistini hem oyuncuların gördüğü hem de odanın kontrol ettiği haliyle gösteren kart (`world-layers.tsx`).

Burada kullanılan terimler. "Region" (bölge) = Ansekai düğümlerinin (node) çalıştığı yer, örneğin Frankfurt. "Main" = veritabanına ve yönetim paneline sahip merkezi Ansekai sunucusu; "node" (düğüm) = bir bölgedeki ek sunucu. "Room" (oda) = oyuncuların katıldığı canlı maç oturumu. "Rewind" (geri sarma) = odanın gecikme telafisi (lag compensation): bir atış geldiğinde oda, oyuncunun pingi kadar zamanda geriye bakar ve isabeti hedefin o andaki yerine göre kontrol eder. "Paddle" = planları satan ödeme sağlayıcısı. "Jolt" = Jolt Physics fizik motoru; burada tarayıcıda çalışması için WebAssembly olarak derlenmiştir. "Three" = three.js, bir 3D kütüphanesi. "Admin" = site sahibi; açılış sayfasındaki yazıları yönetim panelinde yazar (bu yazılar `LandingContent` olarak gelir).

Dosyaların çoğu salt görüntüdür. Yalnızca birkaçı sunucuyla konuşur: `stat-strip.tsx` `/api/site/numbers` adresini çağırır, `use-language.ts` `/api/site` adresini çağırır, `server-browser.tsx` ortak `useRegions` kancasını (`@/lib/use-regions` içinde, bu bölümün dışında) kullanır; bu kanca `/api/site/regions` adresini çağırır ve her bölgenin `/api/network/ping` adresine ping atar, `start-link.tsx` ise oturumu sunucuda okur. İki büyük sahne dosyası (`physics-3d.tsx`, `rewind-shot.tsx`) resimlerini ve modellerini yüklemek dışında ağa hiç dokunmaz.

## Baştan sona nasıl çalışır

`app/page.tsx`, buradaki tüm bileşenlerin tek çağıranıdır; yalnızca kancalar bunun dışındadır: `useWords`'ü `app/error.tsx`, `app/global-error.tsx` ve `components/legal/cookie-notice.tsx`, `useSite`'ı 404 sayfası (`missing-page.tsx`, bölüm 1) kullanır.

```
page.tsx (server component, static page)
 |- StartLink (nav + closing)  -> Suspense -> Resolved -> getCurrentUser() -> /dashboard or /login
 |- StatStrip                  -> browser fetch /api/site/numbers -> compact numbers
 |- ServerBrowser              -> useRegions() -> list + ping per region
 |- RewindShot                 -> canvas, own requestAnimationFrame loop, 6.4 s round
 |- Physics3d                  -> when near screen: load three + Jolt + 13 glb models -> run()
 |- WorldLayers                -> when near screen: load three + one glb pack -> run(), a round of ten seconds
 |- SaveSlots                  -> static SVG cards from admin words
 |- Stories                    -> static quote list
 '- PricingPlans               -> admin words + Paddle offers, month/year toggle

error pages / cookie notice -> useWords() -> fetch /api/site -> dictionary of the site language
404 page                    -> useSite()  -> fetch /api/site -> dictionary and address of the docs
```

İki animasyonlu sahne aynı kalıbı paylaşır: bir `ResizeObserver` boyutu doğru tutar, bir `IntersectionObserver` kart ekran dışındayken çizimi durdurur ve `prefers-reduced-motion: reduce` (azaltılmış hareket tercihi) animasyon yerine tek bir durağan resim çizdirir. `useEffect` içinden dönen temizlik (cleanup) fonksiyonu kareyi iptal eder ve gözlemcileri keser.

## Dosyalar

### `Ansekai/frontend/src/components/site/physics-3d.tsx` — madeni paraların ve mücevherlerin gerçek Jolt fiziğiyle bir sandığın içine düştüğü 3D korsan meyhanesi

Bir istemci bileşenidir (client component, `"use client"`). Ansekai'nin fizik özelliğinin neye benzediğini gösterir: ganimet açık bir sandığın içine düşer, çarpışır, zıplar ve yığılır. Hepsi ziyaretçinin tarayıcısında yapılır. three.js ve Jolt, en üstte yalnızca tür (type) olarak içe aktarılır; gerçek kütüphaneler sonradan dinamik `import()` ile yüklenir, böylece kart ekrana yaklaşana kadar hiçbir maliyetleri olmaz. Stiller `physics-scenes.module.css` dosyasından gelir (`scene` ve `tavern` sınıfları).

#### türler `Three`, `Jolt`, `Post`, `Kit`
`Three` ve `Jolt`, three.js ve Jolt'un modül türleridir. `Post`, parlama (glow) için kullanılan dört son işlem (post-processing) sınıfını adlandırır (EffectComposer, RenderPass, UnrealBloomPass, OutputPass). `Kit`, `{ three, jolt, post }` değerlerini bir araya getirir; böylece `run` her şeyi tek bir argümanla alır.

#### sabitler `step`, `dropEvery`, `maxLoot`, `fadeTime`
`step` = 1/60 saniye, sabit fizik adımı (tick). `dropEvery` = yeni ganimet parçaları arasında 0,28 sn. `maxLoot` = 70, en eski parça küçülüp kaybolmaya başlamadan önce kalabilecek parça sayısı. `fadeTime` = 0,4 sn, bu küçülmenin sürdüğü süre.

#### sabit `models` ve tür `Models`
Kısa bir adı, `/models/tavern/` altındaki bir `.glb` 3D modelinin yoluna eşleyen bir harita (varil, şişeler, sandık, madeni paralar, tezgah, üç mücevher, lavta, şişe, tabure, masa, raflar). Yorum satırı bunların CC0 olduğunu söyler (Quaternius Pirate Kit ve Sushi Restaurant Kit). `Models`, aynı anahtarların yüklenmiş three.js nesnelerine eşlenmiş halidir. `as const`, anahtar adlarını tam olarak korur; böylece `props` tür denetiminden geçebilir.

#### sabitler `staticLayer` (0) ve `movingLayer` (1)
Jolt "nesne katmanları" (object layers). Sabit şeyler (oda, mobilya) 0. katmandadır, ganimet 1. katmandadır. Kimin kiminle çarpışacağını belirtmek için kullanılır.

#### `canvasTexture(three, width, height, paint)`
Bir 2D canvas'tan doku (texture) üretir. Bir canvas oluşturur, 2D bağlam (context) varsa `paint(context)` çağırır, onu `three.CanvasTexture` içine sarar ve sRGB renk uzayını ayarlar. Dokuyu döndürür. Ağ kullanmaz. Bağlam yoksa doku boş kalır.

#### `paintWindows(context, glowOnly)`
Mavi bir denize bakan, merkezleri x 300 ve 760 olan iki kemerli pencere çizer: bir su geçişi (gradient), üç ışık huzmesi, bir kaya tepesi. `glowOnly` doğruysa burada durur (emisif "parlama" haritası için kullanılır; böylece su kendi kendine ışık veriyormuş gibi görünür). Aksi halde her kemerin etrafına yuvarlak taşları da çizer (kemerde 13, her yanda 6). Salt çizimdir, bir şey döndürmez.

#### `wallTextures(three)`
İki adet 1024x512 doku üretir: `color` (pembe sıva geçişi, birkaç taş ve `paintWindows(..., false)`) ve `glow` (siyah zemin üzerine `paintWindows(..., true)`). `{ color, glow }` döndürür. Arka duvar malzemesinde (map ve emissiveMap) kullanılır.

#### `floorTexture(three)`
512x512 bir tahta doku: iki dönüşümlü turuncu tonunda sekiz tahta, her tahtanın altında koyu bir çizgi ve `((plank * 197) % 400) + 40` ile belirlenen sabit bir noktada bir derz. Tekrar (repeat) sarmalamasını ayarlar, tekrar 2 x 1,4. Dokuyu döndürür.

#### `place(three, model, height)`
Bir modeli yüksekliği `height` olacak şekilde ölçekler, sonra yeni bir `Group`'un ("holder", tutucu) orijininde ortası olacak ve zeminde duracak şekilde taşır. Her mesh için `castShadow` ve `receiveShadow` özelliklerini açar. Tutucuyu döndürür. Çağıranlar sonra tutucuyu konumlandırır. Klonlama yapmaz: çağıranlar `.clone()` işlemini kendileri geçirir. Sınır durum: yüksekliği sıfır olan bir model sıfıra bölmeye yol açar (korunmuyor, gönderilen modeller sorunsuz).

#### `run(host, { three, jolt, post }, loaded)`
Dosyanın kalbi. Tüm sahneyi, fizik dünyasını ve döngüyü kurar ve bir temizlik fonksiyonu döndürür. Sırasıyla:
1. Renderer: WebGL, piksel oranı 1,75 ile sınırlı, ACES ton eşleme (tone mapping), yumuşak gölgeler; canvas'ı `host` içine eklenir.
2. Sahne ve ışıklar: koyu mor arka plan, yarım küre (hemisphere) ışığı, gölgeli (1024 harita) sıcak bir "ana" yönlü ışık, arkadan mavi bir "deniz" ışığı.
3. Oda: zemin kutusu, duvar dokularıyla arka duvar düzlemi (emisif 0,4), iki sütun, üç kiriş.
4. Eşyalar: `[model, height, x, y, z, turn]` biçiminde bir `props` tablosu. Her model klonlanır, `place` ile boyutlandırılır, eklenir. `y === 0` olan ve "coins" olmayan her şeyin sınırlayıcı kutusu (bounding box) `solids` içine itilir; sandık kutusu, açık kapak düşen ganimeti engellemesin diye yüksekliğinin yüzde 42'sine kısaltılır.
5. Üç fener: her birinde zincir, cam, şapka, uç ve bir nokta ışığı vardır; y 4,15'te asılıdır; daha sonra `draw` içinde sallanırlar.
6. Jolt kurulumu: iki nesne katmanı; sabit-hareketli ve hareketli-hareketli çarpışır, sabit-sabit çarpışmaz. Katman tabloları iki geniş faz (broad phase) katmanına eşlenir. Bir `JoltInterface` (dünya) oluşturulur ve `settings` nesnesi hemen yok edilir. Jolt nesneleri WebAssembly belleğinden gelir ve çöp toplayıcı (garbage collector) tarafından toplanmaz; bu yüzden devredilmeyen her `new` işlemi `jolt.destroy` ile yok edilmelidir.
7. Yardımcılar: `addBody` bir gövde (body) üretir (sürtünme 0,55, esneklik 0,25), onu aktif olarak ekler ve döndürür. `fixed(box)`, bir three.js `Box3` nesnesinden sabit bir kutu gövdesi üretir. Sonra zemin, arka duvar ve tüm `solids` sabit olarak oluşturulur.
8. `hullOf(model, height)`: bir mücevher için, mesh başına örneklenen en çok yaklaşık 40 köşe noktasından, ortalanmış bir dışbükey gövde (convex hull) şekli kurar; ayarları yok etmeden önce `AddRef` ile kendi referansını tutar ve resmi, ortası gövde konumunda olacak şekilde kaydırır. `{ shape, picture }` döndürür. Üç mücevher üretilir. Madeni paralar bir `CylinderShape` ile ortak bir geometri ve altın malzeme kullanır.
9. `drop()`: her çağrı bir parça üretir. Her üçüncü parça (`dropped % 3 === 2`) bir mücevherdir (cins üç mücevher arasında döner), diğerleri madeni paradır. Konum, sandığın üzerinde küçük bir çemberdir; `dropped * 2.39` açısı (yaklaşık altın açı, böylece parçalar eşit dağılır) ve `0.25 + (dropped % 5) * 0.08` yarıçapı kullanılır. Rastgele görünen ama belirlenimci (deterministic) bir eğim verir, dinamik gövdeyi ekler, mesh'i ekler ve `maxLoot` değerinden fazla parça kalıyorsa en eski kalan parçayı ayrılıyor olarak işaretler.
10. `advance()`: bir adım (tick). `time` değerine `step` ekler, `time >= nextDrop` olduğunda parça düşürür, `world.Step(step, 1)` çağırır, sonra ayrılan parçaları yaşlandırır: `fadeTime` sonra gövde Jolt'tan çıkarılıp yok edilir ve mesh sahneden kaldırılır.
11. Son işlem: bir render geçişi, bir bloom geçişi (güç 0,45, yarıçap 0,55, eşik 0,9) ve bir çıkış geçişi olan bir composer.
12. `draw()`: her gövdenin konumunu ve dönüşünü mesh'ine kopyalar, ayrılanları küçültür, fenerleri sinüs dalgalarıyla sallar, composer üzerinden çizer.
13. `size()`: renderer ve composer boyutunu host'tan ve kamerayı ayarlar. Kart 1,9 en-boy oranından darsa kamera `1.9 / aspect` kadar geri çekilir, böylece sandık ve tezgah yine sığar. Bir kez `draw()` çağırır.
14. Döngü: `render(now)`, geçen süreyi (en çok 0,1 sn ile sınırlı, böylece gizli bir sekme ani bir yığılmaya yol açmaz) `pending` değerine ekler ve her tam `step` için `advance()` çalıştırır (sabit zaman adımlı bir biriktirici, accumulator), sonra `draw()` çağırır, ardından yalnızca `visible` ise sonraki kareyi ister.
15. Azaltılmış hareket: kullanıcı daha az hareket tercih ediyorsa baştan 900 adım (15 saniye) simüle edilir, böylece bitmiş bir yığın görünür ve hiçbir döngü başlatılmaz.
16. Gözlemciler: `ResizeObserver` `size` çağırır, `IntersectionObserver` döngüyü duraklatır ve yeniden başlatır.
Temizlik fonksiyonunu döndürür: kareyi iptal eder, gözlemcileri keser, dünyayı ve üç geçici Jolt nesnesini (`position`, `rotation`, `vector`) yok eder, composer ve renderer'ı serbest bırakır (dispose), bağlam kaybını zorlar (GPU bağlamını serbest bırakır) ve canvas'ı kaldırır. Eksik: temizlikte mücevher şekilleri, para şekli ve tek tek gövdeler yok edilmez, ancak dünyayı yok etmek gövdeleri serbest bırakır (belirsiz: şekillerin wasm belleğinin serbest kalıp kalmadığı; kod bunlar üzerinde destroy çağırmıyor).

#### `loadKit()`
Asenkron bir fonksiyon. Paralel olarak three.js'i, Jolt wasm modülünü ve postprocessing ile GLTF yükleyici modüllerini yükler. Sonra yine paralel olarak Jolt'u başlatır (`joltModule.default()`) ve `models` içindeki her model adresini `GLTFLoader.loadAsync` ile yükler. `[Kit, Models]` döndürür. Herhangi bir hata reddedilir (reject); çağıran bunu yutar.

#### `Physics3d({ label })` (dışa aktarılan)
React bileşeni. `scene` ve `tavern` sınıflı, `role="img"` ve `aria-label={label}` (ekran okuyucular için metin) olan bir `div` çizer. `useEffect` içinde div'i `rootMargin: "400px"` ile bir `IntersectionObserver` ile izler; böylece yükleme, kart görünmeden 400 px önce başlar. İlk kesişmede gözlemciyi keser ve `loadKit()` çağırır; hazır olduğunda ve bileşen henüz kaldırılmamışsa (`gone`), `run` çağırır ve dönen temizliği `stop` içinde tutar. Hatalar sessizce yok sayılır (kart boş kalır). Temizlik `gone` değerini ayarlar, gözlemciyi keser ve `stop` çağırır. Çağıran: `app/page.tsx` içinde fizik kartları listesinde (`[c.physics.three, styles.three, Physics3d]`); burada `label` kartın metni olarak geçirilir.

### `Ansekai/frontend/src/components/site/pricing-plans.tsx` — açılış sayfasının plan kartları; admin'in yazılarının üzerinde Paddle fiyatları

Bir istemci bileşeni. Admin kart metinlerini (ad, fiyat, not, avantajlar, eylem) yazar ve planlar bu sırayla gösterilir. Paddle teklifleri biliniyorsa, gerçek fiyat admin'in fiyatının yerini alır. Stiller: `page.module.css` (açılış sayfasıyla ortak) ve `pricing-plans.module.css` (`intervals`, `picked`, `struck`).

#### tür `Words`
`LandingContent["pricing"]` için takma ad (alias); admin'in yazdığı fiyatlandırma yazıları (`plans`, `monthly`, `yearly`, `perMonth`, `perYear`, `popular`, `trial`, `day`, `days`, `week`, `weeks`, `month`, `months`).

#### tür `Props`
`words`; `ids` = `words.plans` ile aynı sırada her kartın plan kimliği (planı olmayan bir kart için `undefined` olabilir, bu durumda admin'in fiyatı kalır); `featured` = "popüler" rozeti için boolean değerler; `offers` = Paddle teklifleri veya `null` (bu durumda admin fiyatları korunur); `yearly` = ay/yıl anahtarının gösterilip gösterilmeyeceği.

#### `trialTime(trial, words)`
`{ interval: "day", frequency: 7 }` gibi bir deneme süresini "7 days" gibi bir metne çevirir. Gün, hafta veya ay için tekil ya da çoğul kelimeyi `words` içinden seçer (bunların dışındaki her şey ay sayılır). Yalnızca `PricingPlans` kullanır.

#### `PricingPlans({ words, ids, featured, offers, yearly })` (dışa aktarılan)
`interval` durumunu (state) tutar (varsayılan `"month"`). `yearly` doğruysa iki düğmeli (aylık, yıllık) bir `radiogroup` gösterir. Sonra her planı bir karta eşler:
- `offer = offers[id][interval]` ve aylık teklifi arar.
- Teklifte deneme (trial) varsa: üstü çizili fiyat = tam fiyat, gösterilen fiyat = ücretsiz (`money(0, currency)`), not = `{time}`, `{price}` ve `{every}` yer tutucuları değiştirilmiş `words.trial`.
- Değilse ve bir teklif varsa: gösterilen fiyat = teklif fiyatı; yıl anahtarında üstü çizili fiyat aylık fiyatın on iki katıdır (on iki ayın tutacağı tutar); not = "per month" veya "per year".
- Teklif yoksa: admin'in `price` ve `note` değerleri olduğu gibi kullanılır.
Her kart `Reveal` içine sarılır (kaydırma animasyonu, gecikme `index * 90` ms); ad, isteğe bağlı bir "popüler" rozeti, fiyat (üstü çizili olan için `<s>` ile), not, avantaj listesi ve eylem metni ile bir `Arrow` içeren `/login` bağlantısını gösterir. `money` (`@/lib/billing` içinden) `Intl.NumberFormat("en-US", { style: "currency" })` ile biçimlendirir ve tutar tam sayıysa ondalık göstermez (örneğin `$10`, ama `$9.99`); bu yüzden fiyatlar her zaman İngilizce biçimindedir. Çağıran: `app/page.tsx` (fiyatlandırma bölümü). Sınır durum: bir aralıkta teklifi olup diğerinde olmayan bir plan, o aralık için basitçe admin yazılarına döner.

### `Ansekai/frontend/src/components/site/rewind-shot.tsx` — bir odanın isabeti kontrol etmek için zamanı nasıl geri sardığını gösteren piksel sanat killcam

`<canvas>` üzerine çizen bir istemci bileşeni. Odanın "geri sarmasını" (rewind, gecikme telafisi) açıklar: bir rakip nişancıya doğru koşar, atış çıkar, oda donar, ping artı gecikme kadar geri sarar, o andaki isabet kutularını (hit boxes) kontrol eder ve bir kafadan isabet (headshot) gösterir. Resimler kamu malı piksel sanattır (Warped City, ansimuz) ve `/landing/rewind/` altındadır. Stiller: `rewind-shot.module.css` (`scene`).

#### tür `Labels`
`{ saw, now }`: iki etiket için metinler ("sunucunun gördüğü" ve "şimdi"); sayfa tarafından `c.rooms.rewind` içinden geçirilir.

#### sabit `files` ve tür `Pictures`
Beş resmin yolları: `run` (rakibin koşu sayfası, sprite sheet), `shoot` (nişancı), `sky`, `far`, `near` (üç şehir katmanı). `Pictures`, her anahtar için bir `HTMLImageElement` ve ek olarak `ghost` içerir; `ghost`, rakibin tek bir düz renkle çizildiği bir canvas'tır.

#### sabitler
`frameWidth` 71, `frameHeight` 67, `frames` 8 (koşu sayfasındaki kare sayısı); renkler `brand`, `hitColor`, `warm`; `loop` = tur başına 6,4 sn; `slow` = 0,25 (tekrar dörtte bire yavaşlatılır); `history` = odanın tuttuğu 1 sn; `trail` = hayalet olarak çizilen geçmişin 0,25 sn'si; `ping` = 0,068 sn; `delay` = 0,05 sn; `rewind` = `ping + delay` (0,118 sn), odanın ne kadar geriye baktığı.

#### `runnerX(time, width, pixel)`
Rakibin oyun zamanı `time` anında yatay konumu. Genişliğin yüzde 88'inden, genişliğin en az yüzde 40'ı ve en az `8 + frameWidth * pixel * 1.6` olan bir durma noktasına doğru yumuşatarak (ease in out quad) ilerler; koşu `2.6 * slow` saniye sürer. Rakibin şimdiki, görülen ve geri sarma sırasındaki konumu için kullanılır.

#### `phases(time)`
Tur zamanı için hikâye anlarını döndürür: `shotAt` 1,9 sn; `frozen` atıştan itibaren 2,6 sn; `rewound` 0'dan 1'e (atıştan 0,35 sn sonra başlar, 0,9 sn sürer); `ray` (atış çizgisi) atıştan 1,35 sn sonradan donmanın sonuna kadar doğrudur, `hit` (çarpma işareti) ise atıştan 1,55 sn sonradan donmanın sonuna kadar.

#### `roundRect(context, x, y, width, height, radius)`
Yuvarlak köşeli bir dikdörtgenin yolunu (path) başlatır (`context.roundRect`). Çağıran sonra doldurur veya çizgiyle çevirir.

#### `drawRunner(context, picture, x, ground, pixel, frame, alpha)`
Koşu sayfasından bir kareyi, rakip sola baksın diye yatay çevirerek, verilen opaklıkla ve `ground` üzerinde duracak şekilde çizer. Bağlamı kaydeder ve geri yükler. Gerçek rakip ve hayalet izi için kullanılır.

#### `partsOf(x, ground, pixel)`
Rakibin `x` konumundaki isabet kutularını canvas pikselleriyle hesaplar: kare içindeki sabit kaymalardan (baş kare kayması 22, yarıçap 8; gövde 25,28 konumunda 20x26) bir baş çemberi ve bir gövde yuvarlak kutusu, `drawRunner` ile uyması için çevrilmiş. `{ head, body }` döndürür.

#### `drawHitboxes(context, x, ground, pixel, color, dashed)`
`partsOf` içinden baş çemberini ve gövde kutusunu çizgiyle çizer; kesikli veya düz.

#### `label(context, text, x, y, background, color)`
Ortalanmış metinli hap biçimli bir etiket çizer (kalın 12px sistem yazı tipi); genişlik `measureText` ile bulunur.

#### `drawLayer(context, picture, width, bottom, scale, offset)`
Bir arka plan resmini genişlik boyunca döşenmiş (tiled), alttan hizalı ve `offset` kadar kaydırılmış olarak çizer (negatif kaymalar da çalışsın diye güvenli bir modülo ile sarılır). Paralaks etkisini bu yapar.

#### `draw(context, width, height, time, labels, pictures)`
Tur zamanı `time` için tüm bir kareyi çizer:
- `pixel` boyutunu (en az 2, `height / 110`), zemin çizgisini ve oyun saatini `now` hesaplar. Donma sırasında saat atışta durur; donmadan sonra, donma süresi çıkarılarak devam eder; her şey `slow` ile çarpılır.
- `seen` = `now - rewind` (sunucunun baktığı yer), `lookingAt`, `rewound` 0'dan 1'e giderken şimdiden görülene doğru geçiş yapar.
- Arka plan dolgusu, üç paralaks katmanı (oyun saniyesi başına 20, 60, 160 px hız), donukken soğuk mavi bir kaplama, sokak ve pembe bir çizgi.
- Rakip: geçmişten sekiz hayalet kare (eskiler daha soluk), gerçek rakip, solda nişancı.
- Donukken: rakibin şu an olduğu yerde kesikli beyaz isabet kutuları, sunucunun baktığı yerde renkli bir isabet kutusu (marka rengi, `hit` olunca kırmızı) ve iki etiket (başın üstünde `saw`, rakibin altında `now`).
- Atışta 0,18 sn namlu alevi; namludan başa 0,2 sn içinde büyüyen parlak bir ışın; dört beyaz çarpma çizgisi ve bir "HEADSHOT" etiketi.
- Altta bir zaman çizelgesi çubuğu: 128 adım için işaretler (her 32'de bir uzun işaret), geri sarmayla geri giden bir kafa, dolu bir alan ve "-118 ms · ping 68 + 50" gibi metinli bir etiket.
- Bir köşe rozeti: donukken duraklatma simgesi, aksi halde "x0.25".
`pictures` null ise (henüz yüklenmemiş) yalnızca düz şekiller ve çubuklar görünür. Not: "HEADSHOT" kelimesi ve ping metni koda gömülü İngilizcedir, çevrilmez.

#### `load(source)`
`new Image()` için Promise sarmalayıcısı; yüklenince resimle çözülür (resolve), hatada reddedilir.

#### `RewindShot({ saw, now })` (dışa aktarılan)
Bileşen; `<canvas aria-hidden="true">` çizer. `useEffect` içinde: 2D bağlamı alır; azaltılmış hareketi kontrol eder; `size()`, canvas piksel boyutunu istemci boyutu çarpı bir oran (en çok 2) ve bir dönüşüm olarak ayarlar. `render(at)` tur zamanını `((at - started) / 1000) % loop` olarak hesaplar (azaltılmış harekette sabit 3,6 sn, donmuş bir headshot resmi), `draw` çağırır ve animasyonlu ve görünür olduğunda sonraki kareyi ister. Beş resmin hepsini yükler, `ghost` canvas'ını kurar (koşu sayfası `source-in` ve açık mor bir renkle yeniden boyanır, böylece yalnızca şekli kalır) ve `pictures` değerini ayarlar, sonra çizer. Bir `ResizeObserver` `size` çağırır ve çizer; bir `IntersectionObserver` ekran dışındayken duraklatır. Efekt `[saw, now]` değerlerine bağlıdır; bu yüzden bir etiket değişimi onu yeniden başlatır. Resim yükleme hatası: `Promise.all` için catch yoktur, bu yüzden eksik bir resim, yakalanmamış bir ret (unhandled rejection) ile düz şekilli sürümü bırakır (belirsiz: bunun kasıtlı olup olmadığı). Çağıran: `app/page.tsx` içinde odalar bölümü.

### `Ansekai/frontend/src/components/site/save-slots.tsx` — depoda tutulan dosyaları kayıt yuvaları olarak gösteren oyun "yükleme ekranı"

Sunucuyla uyumlu bir bileşen (`"use client"` yok). Dosya deposunu (Kura) bir oyunun kayıt yuvaları olarak gösterir. Stiller: `save-slots.module.css` (`screen`, `heading`, `list`, `slot`, `scene`, `text`, `state`, `done`).

#### tür `Slot`
`{ name, value, label, scene }`; burada `scene` `"meadow" | "peaks" | "lake"` değerlerinden biridir.

#### sabit `scenes`
Sahne adından bir parça satır içi SVG'ye (160x100 görünüm kutusu) bir kayıt: güneşli bir çayır, karlı zirveler ve ay ile yıldızlı gece gölü. Bunlar her yuva için küçük önizlemelerdir.

#### `SaveSlots({ heading, files, saved, slots })` (dışa aktarılan)
Başlığı `"{slots.length} {files}"` biçiminde bir sayıyla gösterir, sonra sıralı bir liste. Her yuva SVG önizlemesini (`aria-hidden`), küçük adı, kalın değeri, etiketi ve `saved` kelimesiyle yeşil bir onay işaretini gösterir. Çağıran: `app/page.tsx`; `scene` değerini `slotScenes[index % slotScenes.length]` ile dönüşümlü atar. Anahtar (key) olarak dizi dizinini kullanır (liste sabit olduğu için sorun yok).

### `Ansekai/frontend/src/components/site/server-browser.tsx` — ziyaretçinin tarayıcısından ölçülen pinglerle çok oyunculu menü tarzı bölge listesi

İstemci bileşeni. `@/lib/use-regions` içindeki `useRegions()` kancasını kullanır (bu bölümün dışında). Bu kanca `/api/site/regions` adresini bir kez çağırır, sonra her bölgenin probunu 5 kez pingler ve bölgeleri pinge göre, en düşük önce, ölçülmeyenler en sonda olacak şekilde sıralı döndürür (böylece "en yakın" dizin 0'dır; sıralama burada değil kancadadır). Her ölçüm turların medyanıdır ve `jitter`, turlar arasındaki ortalama farktır. Stiller: `server-browser.module.css`.

#### tür `Labels`
Metinler: closest, server, servers, measuring, connection, jitter, webtransport, ready, missing.

#### sabit `signalBars` (4) ve `strength(ping)`
`strength`, 4 çubuktan kaçının yandığını döndürür: 30 ms'ye kadar 4, 60'a kadar 3, 120'ye kadar 2, aksi halde 1.

#### `ServerBrowser({ labels })` (dışa aktarılan)
- `regions === null` ise (hâlâ yükleniyor): üç boş yer tutucu satır (`aria-hidden`).
- Aksi halde: herhangi bir bölgenin pingi varsa `measured` doğrudur; ölçülmüşse `closest` = ilk bölge. Kaydırmalı bir kutu her bölgeyi listeler: ad, ilk satır için isteğe bağlı "closest" kelimesi, "{healthy} server(s)" ve ms cinsinden ping veya "measuring" kelimesi, sinyal çubuklarıyla birlikte.
- Sonra iki satırlı bir "connection" başlığı: en yakın bölgenin jitter değeri (veya "measuring") ve bu tarayıcıda `WebTransport` olup olmadığı (`typeof WebTransport !== "undefined"`: ready veya missing).
Render sırasında `WebTransport` okumak, sunucu render'ı ile tarayıcının ilk render'ının farklı olabileceği anlamına gelir; ancak bileşen `useRegions` yanıt verene kadar yer tutucuyu döndürür, bu yüzden pratikte güvenlidir. Çağıran: `app/page.tsx` içinde özellikler bölümü (`c.features.regions`).

### `Ansekai/frontend/src/components/site/start-link.tsx` — oturum açmış kişiler için "kontrol paneli aç" olan "başla" düğmesi

Bir sunucu bileşeni (yönerge yok). Açılış sayfası statiktir, ancak birinin oturum açıp açmadığı yalnızca istek anında bilinir. Bu yüzden bağlantı `Suspense` içine sarılır: statik sayfa yedeği (fallback; etiketli bir `/login` bağlantısı) gönderir ve gerçek yanıt sonradan akar (stream).

#### `Resolved({ label, open })` (özel, async)
`getCurrentUser()` çağrısını bekler (`@/lib/auth` içinden: istek çerezlerini okur ve varsa arka ucun `/api/auth/me` adresine sorar; çerez yoksa veya çağrı başarısızsa null döndürür). Kullanıcı varsa `open` metniyle `/dashboard` adresine, yoksa `label` ile `/login` adresine, `button` sınıflı bir bağlantı döndürür.

#### `StartLink({ label, open })` (dışa aktarılan)
`<Resolved>` etrafında `<Suspense fallback={login link}>` döndürür. Çağıranlar: `app/page.tsx` iki kez (üst gezinme ve kapanış bölümü).

### `Ansekai/frontend/src/components/site/stat-strip.tsx` — açılış sayfasının dört canlı sayısı (çevrimiçi, maçlar, oyunlar, çalışma süresi)

İstemci bileşeni. Stiller: `stat-strip.module.css` (`strip`).

#### türler `Labels` ve `Numbers`
`Labels`: dört başlık. `Numbers`: sunucunun saydığı değerler: `online` ve `matches`, main her üyeye bir kez sorana kadar `null` olabilir, `games` bir sayıdır, `uptime` (çalışma süresi) bir kesirdir (0 ile 1 arası) veya `null`.

#### `compact(value, language)`
Bir sayıyı skor tabelası gibi kısa biçimlendirir (2.4M, 38K, 412); `Intl.NumberFormat` kompakt gösterimi ve bir ondalık kullanır. `null` veya `undefined` için uzun tire (em dash) döndürür.

#### `StatStrip({ labels, language })` (dışa aktarılan)
Bağlanınca (mount) `/api/site/numbers` adresini `cache: "no-store"` ile çağırır; yanıt başarılıysa JSON'u saklar. Hatalar yok sayılır (tireler kalır). Bir `alive` bayrağı, kaldırıldıktan sonra durum güncellemesini engeller. Çalışma süresi yüzde cinsinden iki ondalığa aşağı yuvarlanır (`Math.floor(uptime * 10000) / 10000`; böylece 99,999 asla 100,00'e yuvarlanmaz) ve site dilinde yüzde olarak biçimlendirilir. Dört değer/başlık çiftinden oluşan bir `<dl>` çizer. Çağıran: `app/page.tsx`, yalnızca `c.stats.visible` ise (admin gizleyebilir), `language` sayfadan gelir.

### `Ansekai/frontend/src/components/site/stories.tsx` — müşteri alıntı kartları

Sunucuyla uyumlu. Stiller: `stories.module.css` (`stories`).

#### `Stories({ items })` (dışa aktarılan)
Her öğe `{ quote, name, role, studio }` biçimindedir. Bir liste çizer; her girişte bir `blockquote` ve altta, adın ilk harfini gösteren yuvarlak bir rozet (`name.slice(0, 1)`) ile "role, studio" yazılı ad bulunur. Boş bir ad boş bir rozet verir. Çağıran: `app/page.tsx`; `stories` listesini `c.stories.items` içinden, yalnızca `quote` ve `name` değeri boş olmayan öğeleri tutarak kurar ve bölümü yalnızca `c.stories.visible` doğruysa ve en az bir öğe kaldıysa gösterir (bu yüzden pratikte rozet asla boş olmaz).

### `Ansekai/frontend/src/components/site/use-language.ts` — sitenin yazılarına ihtiyaç duyan istemci sayfaları için bir kanca

#### `useSite()` (dışa aktarılan)
`{ words, docsUrl }` döndürür: bir `Dictionary` (`@/lib/i18n` içinden) ve dokümanların adresi. İngilizce ve doküman adresi olmadan başlar, sonra bir `AbortController` ile `/api/site` adresini çağırır; yanıtta `isLanguage` kontrolünden geçen bir `language` varsa o sözlüğe geçer. Hatalar yok sayılır, böylece İngilizce kalır. Temizlik isteği iptal eder. Çağıran: `missing-page.tsx` içindeki `MissingPage`, 404 sayfası. Tarayıcıda sorar, çünkü ayarları sunucuda okuyan bir 404, `lib/pages` sayfalarının düz HTML olmasını engellerdi.

#### `useWords()` (dışa aktarılan)
`useSite()`'ın `words` alanı. Çağıranlar: `app/error.tsx` ve `app/global-error.tsx` (`lost` yazıları) ile `components/legal/cookie-notice.tsx` (`cookies` yazıları). Tuzak: yavaş bir yanıtta kullanıcı önce İngilizce görür, sonra metin site diline sıçrar.

### `Ansekai/frontend/src/components/site/world-layers.tsx` — bir bölüm iki kez, oyuncuların gördüğü ve odanın kontrol ettiği haliyle

Worlds bölümünün istemci bileşeni. Stiller: `world-layers.module.css`. Sözler `c.worlds`'ten gelir; sahne süstür ve ekran okuyuculardan gizlidir.

Bir yarış pistini iki sahne ve tek kamerayla çizer. Üstteki, modelleriyle bölümün kendisidir; alttaki yalnızca şekilleridir, panelin Worlds sayfasındaki çizgilerle. Bir tur yaklaşık on saniye sürer: pist tek parçadır, şekilleri altından çıkar, kırmızı bir araba pit alanından kestirmeye kalkar ve geri alınır, eve sürer ve ikisi yeniden birleşir. Yanındaki adımlar turu izler.

#### `WorldLayers({ content })` (dışa aktarılan)
Başlığı, metni ve adımları gösterir, arka planı olan adımı tutar. Kart ekrana yaklaşınca önce `load()`, sonra `run()` çağırır.

#### `load()`
three.js'i içe aktarır ve `/models/race/track.glb` dosyasını okur: Kenney'nin Starter Kit Racing paketinden (CC0) sekiz model, yaklaşık 200 KB'lık tek dosyada. Bir model eksikse hata fırlatır, kart o zaman sözleriyle kalır.

#### `road(three, points, closed)` ve `lane(three, out)`
Pist üzerinde yumuşak bir eğri olarak bir yol: `place(meters)` arabanın nerede olduğunu ve nereye baktığını söyler. `lane`, ortanın belirli metre dışından geçen tam bir turdur.

#### `build(three, merge, loaded)`
Sahneleri kurar: bölüm, şekiller ve bölümün üstüne çizilen iddialar. Duran bütün şekiller tek mesh ve tek çizgi kümesi olur; yalnızca çarpılan bariyer kızarabilmek için ayrı kalır (`blush`). Üstteki arabanın dönen tekerlekleri ve yatan bir gövdesi vardır, altta bir kutudur.

#### `run(labels, words, tell, three, merge, loaded)`
Renderer'ın ve döngünün sahibidir. `draw(total)` her şeyi turun saniyesinden hesaplar, bu yüzden her tur aynı görünür: kırmızı araba nerede, istemcisi ne iddia ediyor (`claimed`) ve katmanlar ne kadar ayrık. `aim(offset)` kamerayı aralığın yarısı kadar yukarı ya da aşağı kaydırır, bir sahneyi ötekinin üstüne bu koyar. Zaman yalnızca kart ekrandayken geçer. Azaltılmış harekette tek bir resim çizer: iki katman ayrık ve geri çevrilen iddia.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `step` (physics-3d) | 1/60 sn | sabit fizik adımı |
| `dropEvery` | 0,28 sn | ganimet düşüşleri arası süre |
| `maxLoot` | 70 | en eski parça kaybolmadan önce tutulan parça sayısı |
| `fadeTime` | 0,4 sn | ayrılan bir parçanın küçülme süresi |
| piksel oranı sınırı (physics-3d) | 1,75 | renderer çözünürlük sınırı |
| `IntersectionObserver` rootMargin | 400px | meyhane görünmeden önce yüklenir |
| kare süresi sınırı | 0,1 sn | kare başına eklenen azami süre |
| azaltılmış hareket ön ısıtması | 900 adım | daha az hareket tercih edenler için durağan yığın |
| sürtünme / esneklik | 0,55 / 0,25 | ganimet gövdeleri |
| `loop` (rewind-shot) | 6,4 sn | bir tur |
| `slow` | 0,25 | tekrar hızı |
| `history` | 1 sn | odanın tuttuğu süre (çubukta 128 adım çizilir) |
| `trail` | 0,25 sn | hayalet izi uzunluğu (8 hayalet) |
| `ping`, `delay`, `rewind` | 0,068, 0,05, 0,118 sn | gösterilen gecikme telafisi |
| `frameWidth/Height/frames` | 71 / 67 / 8 | koşu sayfası düzeni |
| durağan resim zamanı | 3,6 sn | azaltılmış hareket bu anı gösterir |
| canvas oran sınırı | 2 | rewind canvas çözünürlüğü |
| `signalBars` | 4 | çubuk sayısı; eşikler 30, 60, 120 ms |
| aralık varsayılanı (fiyatlandırma) | `"month"` | anahtarın başlangıç konumu |
| reveal gecikmesi | `index * 90` ms | kart animasyonu kademesi |
| istatistik uç noktası | `/api/site/numbers` | no-store çağrısı |
| site dili uç noktası | `/api/site` | varsayılan dil `en` |

## Isıran şeyler

- Jolt nesneleri WebAssembly belleğinde yaşar. `new jolt.X` ile oluşturulan her şey (ayarlar, `RVec3`, `Quat`, `Vec3`, oluşturma ayarları, hull ayarları) `jolt.destroy` ile yok edilmelidir, yoksa bellek sızar. `run` buna uyar; düzenlerken bunu koruyun.
- `ConvexHullShapeSettings` ile yapılmış bir hull şekli, ayarlar yok edilmeden önce `AddRef()` ister; yoksa şekil mücevherin altından serbest bırakılır.
- `scene.remove` geometriyi serbest bırakmaz; ganimet mesh'leri geometriyi ve malzemeleri paylaşır, bu yüzden tek tek dispose edilmemelidir.
- `rotation` (ortak bir `Quat`), eğimli bir ganimet için `addBody` öncesinde ayarlanır ve hemen sonra sıfırlanır; arada kod eklerseniz sıfırlamayı koruyun.
- Fizik adımı, kare başına 0,1 sn ile sınırlı bir biriktirici kullanır; sınırı kaldırmayın, yoksa arka plandan dönen bir sekme birçok adımı bir anda çalıştırır.
- Her iki animasyonlu sahne de ekran dışındayken durur ve kare istemeden önce `visible` kontrolüne dayanır. Yeni bir döngü aynı kurala uymalıdır.
- `StartLink`, async bir sunucu bileşeni etrafında bir Suspense olarak kalmalıdır; `getCurrentUser()` çağrısını doğrudan sayfada yapmak tüm açılış sayfasını dinamik hale getirir.
- `PricingPlans`, `ids` değerinin `words.plans` ile aynı sırada olmasına bağlıdır; `ids` değişmeden admin'in kart sırasını değiştirmek yanlış fiyatlar gösterir.
- `money`, site dili ne olursa olsun her zaman en-US olarak biçimlendirir.
- `rewind-shot` içindeki "HEADSHOT" metni ve ping etiketi yalnızca İngilizcedir.
- `useWords` her istemci bağlanışında (mount) çağrı yapar; onu kullanan çok sayıda bileşen çok sayıda çağrı yapar (belirsiz: `/api/site` yanıtının tarayıcı tarafından önbelleğe alınıp alınmadığı).
- Her iki büyük sahne de `.catch(() => {})` kullanır veya hiç catch kullanmaz, bu yüzden hatalar sessizdir.

## Nasıl değiştirilir

1. Meyhaneye yeni bir eşya eklemek için: `public/models/tavern/` altına bir `.glb` ekleyin, `physics-3d.tsx` içindeki `models` içine bir anahtar ekleyin, sonra `run` içindeki `props` dizisine bir satır ekleyin (model anahtarı, yükseklik, x, y, z, dönüş). `y` değeri 0 ise eşya katı bir engel olur (sandık otomatik kısaltılır; "coins" atlanır).
2. Ganimet hızını veya sayısını değiştirmek için: `physics-3d.tsx` dosyasının başındaki `dropEvery` ve `maxLoot` değerlerini düzenleyin; yeni bir mücevher için model anahtarını ekleyin, `hullOf` çağırın ve `gems` dizisine ekleyin (`dropped % 3` ve `% gems.length` mantığı diziyi izler).
3. Killcam hikâyesini değiştirmek için: `rewind-shot.tsx` içindeki `phases` (atış, donma, geri sarma, ışın, isabet zamanları) ve `loop` değerlerini düzenleyin; `loop` değerini `shotAt + 2.6` süresinden uzun tutun. Gösterilen gecikmeyi değiştirmek için `ping` ve `delay` değerlerini düzenleyin.
4. Yeni bir kayıt yuvası resmi eklemek için: `save-slots.tsx` içindeki `Slot["scene"]` türüne bir anahtar ve `scenes` içine yeni bir SVG ekleyin, sonra adı `app/page.tsx` içindeki `slotScenes` listesine ekleyin.
5. Şeride yeni bir istatistik eklemek için: `stat-strip.tsx` içindeki `Labels` ve `Numbers` türlerine ekleyin, `StatStrip` içindeki diziye bir satır ekleyin, alanı `/api/site/numbers` rotasına (bu bölümün dışında) ve başlığı açılış içeriğine (`LandingContent` stats) ekleyin.
