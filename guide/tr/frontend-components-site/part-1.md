# frontend-components-site — bölüm 1: karşılama sayfası bileşenleri (code-tabs'tan physics-2d'ye)

## Bu bölüm nedir

Ansekai bir oyun backend'idir (game backend): çevrimiçi oyunlar için oda, depolama, eklenti (plugin) ve daha fazlasını çalıştıran bir hizmettir. Herkese açık web sitesi ("karşılama sayfası", landing page), `Ansekai/frontend` içinde bulunan bir Next.js uygulamasıdır. `Ansekai/frontend/src/components/site` klasörü bu karşılama sayfasının görsel parçalarını (widget) barındırır. Bu bölüm alfabetik sırayla ilk 13 dosyayı kapsar: `code-tabs`, `connection-lanes`, `engine-strip`, `faq`, `game-marquee`, `gauge`, `hero-village`, `kumi-preview`, `kumi-tour`, `launch-chart`, `lost-page`, `network-status` ve `physics-2d`.

Hemen hepsi "sunumsal"dır (presentational): sayfa (`src/app/page.tsx`) ya da hata sayfaları metni ve veriyi prop olarak verir, bileşen yalnızca çizer. Birkaçı elle bir `<canvas>` üzerine (connection-lanes, physics-2d) ya da three.js ile WebGL'de (hero-village) çizer. Kumi, Ansekai'nin görsel (düğüm grafiği, node graph) betik düzenleyicisidir; `kumi-preview` ve `kumi-tour` yalnızca onun bir resmini gösterir. Her bileşenin yanında bir CSS modülü vardır (aynı ad artı `.module.css`).

Aşağıda geçen iki terim: "client component", en üstünde `"use client"` bulunan, tarayıcıda çalışan ve state ile effect kullanabilen bir React bileşenidir. "Server component" ise bu satırı taşımaz ve sunucuda render edilir. Burada `"use client"` olan dosyalar: code-tabs, connection-lanes, faq, gauge, hero-village, kumi-tour, launch-chart, network-status, physics-2d. Olmayanlar: engine-strip, game-marquee, kumi-preview, lost-page.

## Baştan sona nasıl çalışır

```
src/app/page.tsx (landing)           src/app/not-found.tsx, error.tsx, global-error.tsx
   |                                       |
   | passes text + data (props)            | LostPage(code,title,text,ways,go)
   v                                       v
 EngineStrip, Faq, GameMarquee,         lost-page.tsx
 Gauge, KumiTour(+KumiPreview),
 NetworkStatus, ConnectionLanes,
 CodeTabs, LaunchChart, Physics2d, HeroVillage
   |
   +-- data from src/lib/site-data.ts  (codeSamples, launchNight)
   +-- data from /api/site/status      (NetworkStatus; route added by add_status_routes in backend/src/site/status.cpp)
   +-- regions from src/lib/use-regions (NetworkStatus ping bars)
```

Animasyonlu bileşenler aynı deseni paylaşır: animasyon yalnızca bileşen ekrandayken çalışsın diye bir `IntersectionObserver` oluşturulur; canvas'ı yeniden boyutlandırmak için bir `ResizeObserver` kullanılır; ve daha az hareket isteyen kişilere hareketsiz bir görüntü göstermek için `prefers-reduced-motion` kontrol edilir. Hepsi effect temizliğinde (cleanup) kendi arkasını toplar (animation frame iptal edilir, observer'lar bağlantıdan koparılır, GPU veya fizik nesneleri serbest bırakılır, dispose).

## Dosyalar

### `Ansekai/frontend/src/components/site/code-tabs.tsx` — karşılama sayfası için sekmeli kod penceresi

Her dil için bir sekme ve altında örnek kod bulunan bir pencere gösterir. Örnekler `@/lib/site-data` içindeki `codeSamples`'tan gelir (Web SDK'nın ve bir odanın gerçek kodu). Stil: `code-tabs.module.css`.

#### `CodeTabs({ fill = false })`
Client component. `active` state'i seçilen örneğin indeksidir (0'dan başlar). `aria-label="Language"` taşıyan bir düğme grubu çizer; etkin düğmede `aria-pressed` vardır. Ardından kodu içeren `<pre key={active}><code>` gelir. `key={active}` sekme değişince React'in bloğu yeniden oluşturmasını (remount) sağlar; böylece CSS bir animasyonu yeniden oynatabilir (belirsiz: CSS'in bunu gerçekten animasyonlu yapıp yapmadığı; TSX'te yalnızca key görünüyor). `fill`, `fill` sınıfını ekler: pencere çevresindeki kutunun yüksekliğini alır ve kod içeride kayar, böylece pencere satırının yüksekliğini hiçbir zaman belirlemez. `app/page.tsx` içinden çağrılır. Ağ ya da depolama kullanmaz.

### `Ansekai/frontend/src/components/site/connection-lanes.tsx` — bağlantı kiplerini anlatan canvas animasyonu

Bir bağlantı kipi seçici (örneğin HTTP, WebSocket, WebTransport; gerçek adlar `modes` prop'undan gelir) ve bir oyuncudan (gamepad simgesi) bir odaya (sunucu rafı simgesi) giden paketleri gösteren bir canvas sunar; yolların altında nişancı oyunlardaki gibi bir "net graph" vardır. Tek bir fikri öğretir: TEK bir güvenilir yolda kaybolan bir paket, arkasındaki her paketi bekletir (head-of-line blocking); AYRI yollarda (datagram tarzı) kaybolan paket basitçe düşer ve kimse beklemez. Stil: `connection-lanes.module.css`.

#### Tipler `Mode`, `Labels`
`Mode = { name, text, browsers, lost }`. `browsers` "yes" ya da başka bir şeydir (tarayıcılarda çalışır ya da çalışmaz). `lost`, kip kayıp paketleri düşürüyorsa "drops" dizgisidir; başka her değer kipin beklediği anlamına gelir. `Labels = { browsers, lost, waits, drops }` çevrilmiş sözcüklerdir.

#### Sabitler
`brand` (#7b6dff, normal paket), `lostColor` (#ff5f6d), `resentColor` (#ffb37a, yeniden gönderilen paket), `replyColor` (#5fd1b0, HTTP yanıtı ve raf ışığı). `every = 0.16` saniye iki paket arası süredir; `travel = 1.05` saniye oyuncudan odaya yolculuk süresidir; `resend = 0.55` saniye güvenilir yolun kaybı fark edip yeniden göndermesine kadar geçen süredir; `graphSeconds = 3.2` grafiğin zaman cinsinden genişliğidir.

#### `jitter(index)`
Saf (pure) fonksiyon. `sin(index*12.9898)*43758.5453` ifadesinden (bilinen shader hilesi) 0 ile 0.12 arasında deterministik bir sözde rastgele sayı üretir. Paketler her seferinde aynıdır, "böylece grafik nefes alır". `packet` tarafından kullanılır.

#### `isLost(index)`
Saf. `index % 11 === 5` olduğunda true döner: her 11. paket kaybolur, hep aynı olanlar.

#### `type Packet`
`{ index, sent, arrives, delivered, lane, lost }`. Paket hiçbir zaman teslim edilmiyorsa `delivered` null olur.

#### `packet(index, separate, ordered)`
Tek bir paketin zamanlamasını hesaplar. `sent = index*every`; `arrives = sent + travel + jitter`. `separate` ise ve paket kayıpsa: `delivered = null`. Güvenilir yolda kayıpsa: `delivered = sent + resend + travel + jitter(index+7)`. Aksi halde `delivered = arrives`. Güvenilir (separate olmayan) yolda teslimat sıralıdır: `delivered = max(delivered, ordered(index-1) ?? 0)`; yani bir paket, önündeki paketten önce teslim edilemez. `lane`, ayrı yollarda `(index % 3)`, aksi halde hep 1'dir (orta). Packet döndürür. `ordered`, daha önceki bir paketin teslim zamanını döndüren bir callback'tir (`draw` içindeki önbellek üzerinden özyineleme).

#### `pointOn(lane, progress, width, top, height, separate)`
Saf. Bir yol üzerindeki konum: x, `progress` (0..1) ile soldan 64px'ten sağdan 64px'e gider; y, şeridin ortası artı bir sinüs eğrisidir (`sin(progress*PI)*offset`), böylece ayrı yollar harita rotaları gibi kavis yapar. `separate` ise `offset = (lane-1)*height*0.3`, değilse 0.

#### `drawNode(context, x, y, kind)`
52x52 yuvarlatılmış koyu bir kare çizer. `kind "player"` beyaz bir gamepad ekler (yuvarlak gövde, iki koyu başparmak). `kind "room"` yeşil ışıklı üç sunucu rafı çubuğu ekler. `save/restore` kullanır.

#### `draw(context, width, height, time, separate, replies)`
`time` (saniye) anı için bir kare çizer. Sırasıyla adımlar: temizle; kesikli yollar (separate değilse yalnızca şerit 1, separate ise üç şerit); `floor((time-6)/every)` ile `floor(time/every)` arasındaki indeksler için bir paket önbelleği oluştur, `ordered` özyinelemesi ile (`time-8`'den eski önceki paketleri izlemeyi bırakır ve null döndürür); her paket için: kayıp paket yolun %45'ine kadar ilerleyerek çizilir, sonra 0.45 sn içinde 7 kırmızı parçaya dağılır; güvenilir yolda yeniden gönderimi (turuncu) `sent+resend` anından itibaren yeniden uçar; normal paket uçar, ve varmış ama henüz teslim edilmemişse kapıda bekler (`34 + waiting*30` px sola kaymış, yanıp sönen bir halkayla), `waiting` ile sayılır; `replies` (HTTP) ise teslimattan sonra `0.9*travel` saniye boyunca geri uçan yeşil bir yanıt paketi çizilir. Sonra iki düğümü çizer (oyuncu yol başlangıcının 30px solunda, oda yol sonunun 30px sağında) ve net graph'ı: yarı saydam bir panel, son `graphSeconds` içindeki her paket için 4px'lik bir çubuk; düşen paket grafikte `sent + travel*0.6` konumunda altta kısa bir kırmızı işaret olarak yer alır; çubuk yüksekliği `min(46, max(6, 8 + (took - travel - 0.12)*70))` olup `took = delivered - sent`; `took > travel + 0.2` ise çubuklar kırmızıdır (bekledi), değilse marka rengindedir. Canvas dışında yan etkisi yoktur. `ConnectionLanes`'in render döngüsü tarafından çağrılır.

#### `drawRing(context, x, y)`
Bekleyen paketin etrafında yanıp sönen turuncu bir çerçeve; alfa `0.5 + sin(performance.now()/120)*0.4`.

#### `drawPacket(context, x, y, color, alpha, size = 1)`
Parlayan yuvarlatılmış bir dikdörtgen (26x16 çarpı `size`), gölge bulanıklığı (shadow blur) 12.

#### `ConnectionLanes({ modes, labels })`
Dışa aktarılan client component. `picked` state'i `min(2, modes.length-1)` ile başlar (varsayılan olarak üçüncü kip). `drops = mode.lost === "drops"`, `replies = mode.name === "HTTP"` (ad karşılaştırması; yani veride o kipin adını değiştirmek yanıtları sessizce kapatır). Bir effect (`drops` veya `replies` değişince yeniden çalışır) 2d context'i alır; reduced-motion'a göre `still` hesaplar; `started = now - 4000` olduğundan animasyon zaten 4 saniye ilerlemiş başlar (yollar dolu); `size()` canvas piksel boyutunu en çok 2 ile sınırlanmış bir device pixel ratio ile ayarlar; `render(at)` `(at-started)/1000` saniyede çizer, reduced motion'da sabit 6.3 zamanında çizer, ve `requestAnimationFrame`'i yalnızca görünürken ve still değilken yeniden planlar; bir `ResizeObserver` yeniden boyutlandırıp tekrar çizer; bir `IntersectionObserver` duraklatır/sürdürür. Cleanup frame'i iptal eder ve ikisinin bağlantısını keser. `mode` yoksa (boş liste) null döner. Çizdikleri: radio-group düğmeleri (`role="radio"`, grubun `aria-label`'ı `labels.lost`), canvas (`aria-hidden`), kipin metni ve bir olgu listesi: tarayıcı desteği (onay işareti ya da tire) ve kayıpta ne olduğu (`labels.drops` veya `labels.waits`). Uç durum: `modes` boşsa `picked = -1`... `Math.min(2, -1)` -1'dir, `modes[-1]` undefined olur, dolayısıyla null döner (güvenli).

### `Ansekai/frontend/src/components/site/engine-strip.tsx` — hero'nun altındaki oyun motorları şeridi

Sunucu için güvenli (server-safe) bileşen. Stil: `engine-strip.module.css`.

#### `type Engine`
`{ name, status, state }`.

#### `EngineStrip({ label, engines })`
Bir etiket span'i ve bir liste içeren `<nav aria-label={label}>` çizer; her motor `#engines` adresine (sayfada daha fazlasını anlatan bölüm) giden bir bağlantıdır ve `data-status={status}` taşır (CSS duruma göre renklendirir), ad `<b>` içindedir, yanında küçük bir nokta (`<i>`) ve `state` metni vardır. Tüm bağlantılar aynı çapaya (anchor) gider. `app/page.tsx` içinde `c.highlights.visible` ise ve motor listesi boş değilse çağrılır.

### `Ansekai/frontend/src/components/site/faq.tsx` — soruların akordeonu

Stil: `faq.module.css`.

#### `Faq({ items })`
Client component. `open` state'i açık öğenin indeksi ya da null'dır; aynı anda yalnızca bir yanıt açıktır; açık olana tıklamak onu kapatır. Her öğe: `<h3><button aria-expanded aria-controls="faq-N">` ve yanıtı içeren bir `div#faq-N`. `opened` sınıfı, CSS'in satır yüksekliğini kaydırmak için kullandığı şeydir. Yanıt her zaman DOM'dadır (arama ve ekran okuyucular için iyi; gizleme CSS ile yapılır). Id'ler `faq-0`, `faq-1`... şeklindedir, bu yüzden aynı sayfada iki Faq bileşeni çakışır (belirsiz: bu parçaya bakılırsa sayfa yalnızca bir tane kullanıyor).

### `Ansekai/frontend/src/components/site/game-marquee.tsx` — sonsuz kayan oyun adları listesi

Stil: `game-marquee.module.css`.

#### `GameMarquee({ label, games })`
Listeyi iki kez çizer (`[...games, ...games]`); böylece genişliğin yarısı kadar hareket eden bir CSS animasyonu dikişsiz döner. İkinci kopya `aria-hidden` alır, böylece ekran okuyucular her oyunu bir kez okur. Key olarak indeks kullanılır. Her öğe: ad `<b>` içinde, tür bir span içinde. Animasyonun kendisi CSS'tedir.

### `Ansekai/frontend/src/components/site/gauge.tsx` — görünür olunca yükselen yarış kadranı

Stil: `gauge.module.css`.

#### Sabitler `circumference`, `sweep`
`circumference = 2*PI*88` (200x200 viewBox içinde yarıçap 88); `sweep = 0.75` — kadran, devir saati gibi dairenin dörtte üçünü kaplar.

#### `type GaugeProps`
`{ value: string, label: string, fill: number }`. `fill` 0..1 arasıdır, ibrenin ne kadar yükseleceğini belirtir.

#### `Gauge({ value, label, fill })`
Client component. `running` state'i (başta false). Bir effect `IntersectionObserver` oluşturur; öğe ilk kez görülünce `running`'i true yapar ve bağlantıyı keser, yani bir kez oynar. `track = circumference*0.75`; `offset = track*(1 - (running ? fill : 0))`. 135 derece döndürülmüş iki daire çizer (boşluk altta kalsın diye): gri iz (track) ve renkli dolgu (`track circumference` stroke-dasharray, dashoffset `offset`); ve çalışırken `135 + fill*270` derece döndürülen bir ibre grubu. CSS geçişleri (transition) değişimi canlandırır. SVG'nin altında: büyük `value` metni ve `label`. SVG `aria-hidden`'dır; anlamı metin taşır. `app/page.tsx` içinde `gaugeFills`'ten gelen dolgu değerleriyle çağrılır.

### `Ansekai/frontend/src/components/site/hero-village.tsx` — hero'nun arkasındaki 3B karlı köy

En büyük dosya. Alacakaranlıkta düşük poligonlu (low-poly) karlı bir köyü, sıcak ışıklı pencereleri, yağan karı ve oyuncak bir treni three.js (bir WebGL kütüphanesi) ile çizer. Modeller Kenney Holiday Kit'tendir (CC0) ve hepsi tek bir `/models/village/village.glb` dosyasında birleştirilmiştir (38 dosya yerine yaklaşık 280 KB). 3B hazır olana kadar hareketsiz bir poster resmi görünür. Stil: `hero-village.module.css`.

#### Sabitler
`pack = "/models/village/village.glb"`. `posters = { desktop: "/landing/village-desktop.webp", phone: "/landing/village-phone.webp" }`. `models`, kısa adları (wall, corner, window, windowB, doorway, roofSlope, chimney, roofGreen, chimneyGreen, porch, logs, locomotive, tender, wagon, presentB, patch, ridge, gable, pine, pineB, pineC, festive, snowman, lantern, reindeer, sled, present, presentRound, rocks, rocksLarge, rocksSmall, fir, pile, bunker, fence, bench, wreath, lights) glb içindeki sahne adlarına eşler (örneğin `cabin-wall`, `tree-snow-a`). `sky` (üst/orta/ufuk renkleri) ve `fog` (0xe8cbe3). `frameMs = 1000/30`: saniyede en çok 30 kare çizer ("fazlası makineyi yalnızca ısıtırdı").

#### Tipler `Three`, `Object3D`, `Model`, `Asset`, `Merge`
Tip takma adları (type alias). Three en üstte yalnızca tip olarak içe aktarılır; gerçek kütüphane dinamik olarak yüklenir, böylece ilk JS paketinin (bundle) dışında kalır.

#### `HeroVillage({ className })`
Client component. `ready` state'i. react-dom'dan `preload(pack, {as:"fetch", ...low priority})` çağırır, böylece dosya sayfayla birlikte inmeye başlar. Bir effect `three`, `GLTFLoader`, `SkeletonUtils`, `BufferGeometryUtils` ve meshopt kod çözücüsünü paralel yükler (dosya meshopt ile sıkıştırılmıştır); glb'yi yükler; istenen her sahneyi adıyla bularak `assets`'i oluşturur (biri yoksa `the pack has no <name>` hatası fırlatır ve catch sessizce posteri bırakır); iptal edilmemişse `start(...)` çağırır ve `ready`'yi ayarlar. Cleanup `cancelled`'ı ayarlar ve `stop()` çağırır. `data-ready={ready}` taşıyan (CSS posterden canvas'a çapraz geçiş yapar), `aria-hidden` olan bir div çizer; içinde uzun ekranlar için (`max-aspect-ratio: 1/1`) telefon posterli bir `<picture>` ve düz bir `<img>` masaüstü posteri (`fetchPriority="high"`, düz img olduğundan optimizer ek bir adım eklemez) vardır. Hatalar bilerek yutulur.

#### `start(element, three, clone, merge, assets)`
Sahneyi kurar ve çalıştırır; bir durdurma fonksiyonu döndürür. Bir WebGLRenderer oluşturur (antialias, piksel oranı en çok 1.5, VSM gölgeler, `autoUpdate = false` ve bir kez `needsUpdate = true`: köy hareket etmediği için gölgeler bir kez çizilir, ACES tone mapping). Sahne: gradyan arka plan, 30..95 doğrusal sis, hemisphere ışığı, 1536 gölge haritalı, bias -0.0008 ve normalBias 0.04 olan (çizgili öz-gölgelenmeyi önler) tek bir ay yönlü ışığı. `build` ve `snowfall` çağrılır. Kamera: perspektif, near 8, far 140 (near düzlemini en yakın nesneye yakın tutmak derinliği hassas tutar, böylece değen yüzler titremez). `resize()`: boyutu, en-boy oranını ayarlar; dar ekranlarda (oran 1'in altında) fov 44 ve bakış yüksekliği 8.6, aksi halde 36 ve 6.5; sonra render eder. `render(time, delta)`: kamera (-4,10,40) noktasında sabittir ve (-3, look, -4) noktasına bakar (herhangi bir kayma ince kütükleri titretir), hareketlileri ve karı günceller, render eder. `loop(stamp)`: requestAnimationFrame; görünür değilse ya da `frameMs`'ten az süre geçmişse atlar; bir three Timer kullanır; delta 0..0.1 aralığına sıkıştırılır. Bir ResizeObserver ve bir IntersectionObserver (görünürlük bayrağı). Reduced motion'da yalnızca tek bir hareketsiz kare render eder ve döngü yoktur. Durdurma fonksiyonu: frame'i iptal eder, observer'ları keser, her Mesh ve Points'in geometri ve materyallerini, arka plan dokusunu ve renderer'ı dispose eder, canvas'ı kaldırır.

#### `gradient(three)`
`sky` kullanarak (0, 0.5, 0.72, 1 duraklarıyla) dikey gradyanlı 4x256'lık bir canvas yapar ve sRGB bir CanvasTexture döndürür. Alacakaranlık göğü.

#### `snowfall(three, scene)`
`Points` nesnesi olarak 900 kar tanesi. Başlangıç konumları x'te (-30..30), y'de (0..18), z'de (-30..28) rastgeledir; hızlar 0.5..1.3. Kar tanesi dokusu 32px'lik radyal gradyanlı bir canvas'tır. `{ update(delta) }` döndürür: her tanesini x'te sinüs rüzgarı ve sürüklenmeyle hareket ettirir, `speed*delta` kadar düşürür; y = 0'ın altına inince y = 18'de yeni rastgele bir x ile yeniden başlar; `needsUpdate` bayrağını ayarlar. Math.random kullanır, dolayısıyla kar her ziyarette farklıdır.

#### `bake(three, merge, scene, apart)`
Performans adımı. Hareketsiz her mesh'i materyal başına tek bir mesh'te birleştirir (birkaç yüz draw call bir avuca iner). Atası `apart` içinde olan mesh'leri (hareketli şeyler ve zemin) atlar. Tüm modeller tek bir renk haritası materyalini paylaşır, bu yüzden `map` içeren ilk materyal paylaşılan "atlas" anahtarı olur. Her mesh için: geometriyi kopyala (indekssiz, non-indexed), küçük normalize tamsayı öznitelikleri (position/normal/uv) Float32'ye çevir (dünya koordinatları tamsayıya sığmaz), dünya matrisini uygula, aynalanmış parçaları (negatif determinant) her üçgenin iki köşesini değiştirerek düzelt, position/normal/uv dışındaki tüm öznitelikleri at, eksikse boş uv ekle ya da normalleri hesapla. Sonra özgün mesh'leri kaldırır, her grubu birleştirir, geçici nesneleri dispose eder ve birleşmiş mesh'leri cast ve receive shadow ile ekler. Dizi (array) materyalli mesh'leri atlar.

#### `build(three, clone, merge, assets, scene)`
Köyü kurar ve hareketliler için `{ update(time) }` döndürür. Adımlar: tüm asset materyallerinde gölgeleri aç ve roughness 0.85 / metalness 0 ayarla; bir `warmth` emissive materyali (ışıklı odalar); yardımcı `piece(name, parent, x, y, z, turn, scale)` bir asset'i klonlar ve yerleştirir; yardımcı `cabin(x, z, long, turn, scale, lodge)` kat başına wall, window, corner, doorway parçalarından bir ev kurar (lodge: iki kat, kütük köşeler, sundurma, yeşil çatı), 1. hücrede ridge ve bacası olan bir çatı sırası (çakışmalar z-fight yapmasın diye dönüşümlü hücreler 0.012 yükseltilir), dört gable (0.03 içeri alınmış, aynalı yarılar `scale.x = -1` ile), bir çelenk ve pencereler parlasın diye içte emissive bir kutu. Sonra: 200x200 kar zemin düzlemi; sabit noktalarda sekiz kulübe; 17 sabit ağaç (rastgele dönüşlü); tohumlu bir üreteçten (`seed = 7`, Park-Miller `*16807 % 2147483647`, böylece her ziyarette aynı) 110 dağınık ağaç ve kaya; açık meydandaki (`abs(x)<13 && z>-16`), bir eve yakın (< 4.5) ya da önde (`z > 9 - abs(x)*0.1`) noktalar reddedilir; meydan: süslü bir ağaç, iki torus ray, 40 travers, `[0, 0.36, 0.7, 1.08]` boşluklarıyla 0.35 rad/s hızla 2.7 yarıçaplı bir daire üzerinde hareket eden dört vagonlu tren (`locomotive, tender, wagon, wagon`), beş hediye; altı kar yaması; kardan adam, bank, kızak, hediyeler, yönü sallanan bir ren geyiği, kayalar, yığın (pile), sığınak (bunker), çitler, ışıklar, dört fener. Tren, ren geyiği ve zemin `apart` kümesine konur, gölge atmaları kapatılır (bir kez çizilen gölge haritası eski bir gölge bırakırdı), sonra `bake` çalışır. Not: ağaçlardan kaçınmak için kullanılan `houses` listesi kulübe listesinden biraz farklıdır (ikinci ev (2.6,-1.8) iken kulübe (3.4,-2.4); beşinci ev -10.6 yerine (-2.6,-10)), yani yaklaşıktır.

### `Ansekai/frontend/src/components/site/kumi-preview.tsx` — bir editör penceresi içinde çizilmiş Kumi grafiği

Kumi editörünün bir Box2D oda tick'ini gösterdiği statik bir SVG: "On tick" önce "Step" (fizik adımı), ardından "Set state" çalıştırır. Stil: `kumi-preview.module.css`. Sunucu için güvenli, state yok. Hangi parçanın yanacağına CSS, `KumiTour`'un çevresindeki section'a koyduğu `data-kumi-step` özniteliğinden karar verir (`.card[data-physics]`, `.wire[data-gone]`, `.flow`, `.mistake` CSS sınıfları kullanılır; kesin kurallar CSS'tedir, burada okunmadı).

#### Renkler
`ink`, `blue`, `pink`, `grey`, `world`, `body`, `gold`, `physics`: veri tipine göre pin renkleri. `ink` rengi "flow" pin'idir (çalışma sırası); diğer renkler değer tipleridir.

#### `type PinLook`, `type Card`
Pin `{id,label,color}`'dır. Kart (düğüm) `{id,title,dot,x,y,width,inputs,outputs,symbol?}`'dır. `symbol`, başlıklı kart yerine küçük simge tarzı bir kart yapar.

#### `cards`
Altı düğüm: On tick (çıkışlar next, Seconds), Get world, Step (girişler run, World, Seconds), Get ball, Position (giriş Body), Set state (girişler run, Key "ball", Value). Başlıklar koda gömülü İngilizcedir (çevrilmez).

#### `wires`
Altı bağlantı `[fromCard, outPin, toCard, inPin]`: tick->step run, step->state run, tick seconds->step seconds, getWorld->step world, getBall->position body, position->state value. Sonuncusu (`at` ile `state` arası) `data-gone` alır: turun son noktası, bir "kayıp tel" hatası göstermek için onu gizler.

#### `headHeight = 34`, `rowHeight = 24`
Yerleşim sayılarıdır.

#### `pinAt(card, id, side)`
Bir pin'in x,y değerini döndürür: x, girişler için kartın sol kenarı, çıkışlar için sağ kenarıdır; y, başlığın altı artı `index*rowHeight`'tır (symbol kartları sabit bir nokta kullanır). Pin id'si bulunamazsa indeks -1'e göre bir y döndürür (koruma yok).

#### `heightOf(card)`
Symbol kartları için 60, aksi halde başlık + 14 + satır * 24; satır, girişler ve çıkışlardan büyük olanın sayısıdır.

#### `physicsCards`
`step` ve `at` id'lerinin kümesi: fizik düğümleri, turun ilk noktası tarafından vurgulanır ("düğümler sunucunun API'sidir").

#### `KumiPreview({ mistake })`
Pencereyi çizer: üç ışıklı bir çubuk, "bounce" başlığı, bir "room" tür etiketi; sonra bir SVG (viewBox 916x220, `role="img"`, aria-label "On tick → Step → Set state") noktalı bir arka plan deseniyle, kübik bezier yolları olarak teller (kontrol çekimi `max(40, dx/2)`; kaynak pin'e göre renklendirilir; flow telleri daha kalın), kartlar (beyaz yuvarlatılmış dikdörtgenler, nokta, başlık, ayırıcı, küçük yuvarlatılmış dikdörtgen pinler, etiketler) ve hata grubu: "Set state" üzerinde kırmızı bir çerçeve, Value pin'inde kırmızı bir daire ve prop'lardan gelen çevrilmiş `mistake` metnini taşıyan açık kırmızı bir hap (dolgu `#fde8e8`). Bir tel bilinmeyen bir kart ya da pin'i adlandırırsa fırlatır (null olmayan iddialar, non-null assertion), ama buradaki veri sabittir.

### `Ansekai/frontend/src/components/site/kumi-tour.tsx` — KumiPreview'u yöneten sekmeli tur

Stil: `kumi-tour.module.css`.

#### `type Point`
`{ title, text }`.

#### `KumiTour({ title, text, points, children })`
Client component. `step` state'i (başta 0). `<section id="kumi" data-kumi-step={step}>` çizer (`#kumi` çapası sayfadaki bağlantılar için kullanılır; öznitelik CSS tarafından okunur ve `page.tsx` içinde `children` olan `KumiPreview`'un parçalarını yakar). Başlığı ve metni, numaralı düğmeli ("01", "02"...) bir tablist'i, `points[step].text` gösteren `aria-live="polite"` taşıyan `role="tabpanel"` bir paragrafı ve children için bir sahne div'ini gösterir. Sekmelerde `aria-selected` vardır, ancak `aria-controls` / roving focus yoktur.

### `Ansekai/frontend/src/components/site/launch-chart.tsx` — lansman gecesinde çevrimiçi oyuncuların çizgi grafiği

Stil: `launch-chart.module.css`. Veri: `@/lib/site-data` içinden `launchNight` (25 sayı, binlerce oyuncu, 18:00'den başlayıp yarım saatte bir).

#### Sabitler
`ceiling = 500` (grafiğin tepesi, K olarak), `gridLines = [100,200,300,400]`, `axisHours` etiketleri (18:00, 21:00, 00:00, 03:00, 06:00), `peak`, `peakIndex`, `last` (veriden hesaplanır).

#### `x(index)`, `y(value)`
Yüzdeye çevirir: x `index/last*100`, y `100 - value/ceiling*100`.

#### `line`
Modül yüklenirken bir kez oluşturulan SVG yol dizgisi (M ve L komutları).

#### `hour(index)`
Bir nokta için etiket: başlangıç 18:00, indeks başına 30 dakika, saat mod 24, dakika "00" ya da "30".

#### `LaunchChart({ peakText, caption, online })`
Client component. `hovered` state'i (indeks ya da null). `move` (çizim alanında işaretçi hareketi) işaretçinin x'ini en yakın indekse eşler ve 0..last aralığına sıkıştırır. Etkin `point`, üzerine gelinen ya da tepe noktasıdır. Çizdikleri: `{peak}K` tepesi ve `peakText` içeren bir figcaption; ızgara etiketleri olan çizim alanı, bir SVG (viewBox 100x100, `preserveAspectRatio="none"`, mor #5b4bff çizginin altında gradyan dolgu, ölçeklenmeyen stroke), dikey bir çapraz çizgi, bir nokta ve bir tooltip (`x(point) > 72` olunca sola döner); bir eksen satırı; ve ekran okuyucular için görsel olarak gizli bir tablo (`caption`, her nokta için saat ve değer). İşaretçi ayrılınca tepe noktasına döner. `launch-fill` gradyan id'si geneldir: bir sayfadaki iki grafik onu paylaşırdı.

### `Ansekai/frontend/src/components/site/lost-page.tsx` — 404, hata ve genel hata sayfaları için ortak düzen

Stil: `lost-page.module.css`. `Logo` ve `Arrow` bileşenlerini kullanır. `app/not-found.tsx`, `app/error.tsx` ve `app/global-error.tsx` tarafından içe aktarılır.

#### `type Icon`, `type Way`
Icon şunlardan biridir: home, panel, docs, retry, mail. `Way` dışa aktarılır (hata sayfaları ondan diziler kurar). `Way = { title, text, icon, tone: "brand"|"green"|"pink", href?, onClick? }`: bir çıkış yolu, ya bir bağlantı ya da bir düğme (örneğin "tekrar dene").

#### `paths`
Her simge için SVG yol çizimlerinin kaydı (record).

#### `Card({ way, go })`
Özel (private). Kart içeriğini çizer (`data-tone` taşıyan simge, başlık, küçük metin, `aria-label={go}` olan bir ok). `way.onClick` varsa bir `<button>`; yoksa `href` "/" ile başlıyorsa bir Next `Link` (istemci tarafı gezinme); aksi halde düz bir `<a>` (harici ya da mailto). Uç durum: ne onClick ne href olan bir Way, `<a href={undefined}>` çizer.

#### `LostPage({ code, title, text, ways, go, warm = false })`
Logolu (`"/"` adresine bağlanır) ve köşede hata `code`'u olan bir başlık; h1 başlık, bir metin ve `way.title` ile key verilmiş kartlardan oluşan bir nav (`aria-label={title}`) içeren main (başlıklar benzersiz olmalıdır). `data-warm`, `warm` bayrağıdır (CSS daha sıcak bir görünüm seçer). `app/error.tsx` ve `app/global-error.tsx` `warm` geçirir; `app/not-found.tsx` geçirmez. İçe aktarımlar: `Logo` `@/components/logo`'dan, `Arrow` `@/components/ui/arrow`'dan.

### `Ansekai/frontend/src/components/site/network-status.tsx` — canlı ping çubukları ve günlük çalışma süresi (uptime) şeridi

İki kart gösterir: bu tarayıcının ölçtüğü her bölgenin pingi ve olaylarla birlikte bir uptime geçmişi. Stil: `network-status.module.css`. Veri: `useRegions` hook'u (`@/lib/use-regions` içinden, `ping`'i olan ya da null olan bölgeler verir) ve `GET /api/site/status` (no-store fetch).

#### `type Labels`
Tüm çevrilmiş dizgiler; bazılarında `{n}` (dakika, saat) ve `{region}` (regionDown) yer tutucuları vardır.

#### `type Incident`, `type Status`
Incident: `{id, kind: outage|maintenance|notice, cause, title, region, startedAt, endedAt|null}`. Status: `days [{day, checked, down}]` (gün başına kontrol edilen ve kesinti olan dakika sayıları), `uptime` (0..1 ya da null), `incidents`, `outages`, `longestSeconds`, `operational`, `fetchedAt` (istemci tarafından `Date.now()` ile eklenir; süren olaylar o ana kadar sürer).

#### `badShare = 0.05`
Günde yüzde 5'in altındaki kesinti dakikası bir aksama (hiccup) olarak okunur (degraded stili); eşit ya da üstü kesinti (outage) olarak okunur (down stili).

#### `useStatus()`
Hook. Mount olunca `/api/site/status`'u `cache: "no-store"` ile bir kez getirir; OK olmayan yanıt null verir; hatalar yutulur; bir `alive` bayrağı unmount sonrası setState'i engeller. Status ya da null döndürür (hâlâ yükleniyor ya da başarısız).

#### `duration(labels, seconds)`
Dakikaya yuvarlar (en az 1); 120 dakikanın altında `{n}` ile `labels.minutes` gösterir; aksi halde saat.

#### `incidentTitle(labels, incident)`
Ayarlıysa `incident.title` kullanır; değilse `region_down` nedeni için bölgeyle `regionDown` şablonunu; `stopped` nedeni için `stopped` etiketini; yoksa boş dizgi.

#### `NetworkStatus({ labels })`
Ping kartı: `slowest = max(1, all pings)`; her bölge satırı adı, `"<ping> ms"` ya da null iken "…" ve genişliği yüzde `max(4, ping/slowest*100)` olan bir çubuk gösterir (null iken 0). Durum kartı: `state` yüklenirken null, operasyonel değilse "degraded", başlamış süren bir bakım olayı varsa "maintenance", aksi halde "operational"; bir simge (onay, "!" ya da çark) ve metin gösterir. Zaman çizelgesinde her gün için `kind`'e göre renklendirilmiş bir düğme vardır: empty (kontrol yok), down (pay >= badShare), degraded (pay > 0) ya da none; `aria-label` tarihi ve iki ondalıklı uptime yüzdesini içerir. Üzerine gelme (hover), odaklanma (focus) ve blur `hovered`'ı ayarlar; tooltip UTC tarihini, günün uptime'ını (ya da noData) ve o güne değen en fazla 3 olayı gösterir (`incidentsOf(day)` UTC gün sınırlarını kullanır, süren olaylar `now`'da biter), hiç yoksa `quiet` etiketini (yalnızca kontrolü olan gün için) gösterir. Tooltip konumu `--at` CSS değişkenini kullanır. Olgular: uptime (iki ondalığa aşağı yuvarlanır, null ise "—"), olay sayısı (`outages`), en uzun kesinti bir süre olarak. `app/page.tsx` içinden çağrılır.

### `Ansekai/frontend/src/components/site/physics-2d.tsx` — Box2D ile simüle edilmiş yağmurlu gece sokağı

Arabaların iki şeritte gittiği, geçitlerde yayalar için yavaşladığı ve yola düşen kutuların kenara itildiği bir canvas. Fizik WebAssembly'ye derlenmiş Box2D v3'tür (`box2d3-wasm/compat`); görseller knekko'nun Future City 27 çalışmasıdır (CC0), üç PNG. Stil: `physics-scenes.module.css` (3B fizik kartıyla paylaşılır, onun dosyası diğer bölümdedir). Kart ekrana 400px yaklaşana kadar hiçbir şey başlamaz.

#### Sabitler
`step = 1/60` (sabit fizik adımı), `meter = 8` (dünya metresi başına harita pikseli), `files` (`/landing/physics/` altındaki city, cars, people PNG yolları), `road` (şerit x konumları ve kenarlar: merkez 202, aşağı 193, yukarı 211, sol 183, sağ 222), `crossings = [121, 186]` (yaya geçitlerinin y'si), `focus = 150`, `carFrames` (sprite sayfasındaki sekiz araba sprite'ının x ofseti ve genişliği), `peopleColumns`, `lamps`, `neon` (parlayan tabelaların konumu ve rengi), `boxSpots` (sandıkların yerleştirildiği yerler).

#### `load(source)`
Bir `HTMLImageElement` Promise'i döndürür; yükleme hatasında reddeder (reject).

#### `run(canvas, box2d, pictures)`
Tüm simülasyonu başlatır ve bir durdurma fonksiyonu döndürür. İçinde:
- Sıfır yerçekimli bir dünya oluşturur (yukarıdan görünüm). Wasm nesneleri (`b2Vec2`, def'ler, şekiller) `.delete()` ile serbest bırakılmalıdır; kod bunu kullanımdan hemen sonra yapar.
- `body(type, x, y, halfWidth, halfHeight, options)`: piksel konumunda (metreye çevrilmiş) bir daire ya da yuvarlatılmış kutu şekilli (sürtünme 0.4) gövde yapar; seçenekler `round`, `damping` (doğrusal ve açısal), `locked` (dönmeyi kilitler). Gövde id'sini döndürür.
- `where(id)`: piksel cinsinden konum; `push(id, x, y)`: hızı saniyedeki piksel cinsinden ayarlar.
- State: `cars`, `walkers`, `crates`, `ripples`, `time`, zamanlayıcılar `nextCar`, `nextWalker`, `nextCrates`, sayaç `made` (çeşitliliği de deterministik biçimde yönlendirir), `view` (haritanın görünür üstü ve altı).
- `placeCrates()`: eski sandıkları yok eder ve damping 2.2 olan üç dinamik sandık yapar. Başta ve her 30 saniyede bir çağrılır.
- `addCar()`: `made % 3 === 1` değilse şerit 1 (aşağı gider); seyir hızı `26 + (made*7 % 5)*4`; görünümün hemen dışında doğar; dönme kilitlidir.
- `addWalker()`: kinematik daire gövde, yön dönüşümlüdür, y bir geçitte; 9 px/s ile karşıdan karşıya geçerler.
- `advance()`: bir sabit adım. Arabaları (her 1.4 ile yaklaşık 3 sn'de bir), yayaları (her 5 ile 8 sn'de bir) doğurur, sandıkları sıfırlar; yayaları hareket ettirir ve yoldan çıkınca yok eder; her araba, kendi şeridinde 26'dan az öndeki başka bir araba varsa ya da 11 px yanda ve 4..30 öndeki bir kişi varsa sıfıra yavaşlar, aksi halde hızını seyir hızına doğru yumuşatır (`step*2.4`), sonra şerit x'ine geri yönlendirilir; görünüm kenarını 24 aşan arabalar yok edilir; sandık belirme efekti (fade-in); `b2World_Step(world, step, 4)`; adım başına 3 yağmur dalgası ekler; dalgalar 0.7 sn yaşar.
- `glow(...)`: radyal gradyanlı bir ışık.
- `draw()`: ölçek `pixel = max(2, round(height/focus), ceil(width/mapWidth))`, harita ofseti harita kartı doldururken yolu ortada tutar; `view`'ı ayarlar; haritayı, dalgaları, sandıkları (gövde dönüşünden döndürülmüş), yayaları (sprite karesi `walked*6 % 3` ile), sonra toplamalı (additive) ışıkları (farlar, nefes alan lambalar, ters fazda neon), sonra arabaları (aşağı giderken 180 derece döndürülmüş), bir pus gradyanını ve 40 yağmur çizgisini çizer. Piksel sanatı görünümü için görüntü yumuşatma kapalıdır.
- `size()`: oranı en çok 2 ile sınırlanmış canvas boyutu, yeniden çizim.
- Döngü: `render(now)` zamanı biriktirir (her kare en çok 0.1 sn ile sınırlı) ve `advance`'i 1/60'lık parçalarla çalıştırır, sonra `draw`. Reduced motion'da bir kez 420 adım ilerler ve hareketsiz bir kare çizer. Döngünün ilk karesini IntersectionObserver callback'i başlatır (observe edilince bir kez tetiklenir); resize ve görünürlük observer'ları döngüyü ekran dışındayken duraklatır.
- Durdurma: frame'i iptal eder, observer'ları keser, sıfır vektörünü siler ve dünyayı yok eder. (Gövdeler dünyayla birlikte ölür.)
- 2d context yoksa `() => {}` döndürür.

#### `Physics2d({ label })`
Dışa aktarılan client component. `rootMargin: "400px"` olan bir `IntersectionObserver` kartın yaklaşmasını bekler; sonra bağlantıyı keser ve Box2D modülünü (`default()` wasm'ı başlatır) ve üç resmi paralel yükler; hazır olunca ve henüz unmount edilmemişse (`gone`), `run` çağırır ve durdurma fonksiyonunu saklar. Hatalar yutulur (boş bir canvas kalır). Cleanup `gone`'u ayarlar, bağlantıyı keser ve `stop` çağırır. `role="img"` ve `aria-label={label}` taşıyan, `scene` ve `night` sınıflı bir `<canvas>` çizer.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `pack` (hero-village) | `/models/village/village.glb` | Birleştirilmiş tek model dosyası, yaklaşık 280 KB |
| `frameMs` (hero-village) | 1000/30 | Köy saniyede en çok 30 kare render eder |
| pixel ratio cap (hero-village) | 1.5 | Renderer çözünürlük sınırı |
| snow `count` | 900 | Kar taneleri |
| scatter placed | 110 | Ağaçlar ve kayalar, seed 7 |
| `ceiling` (launch-chart) | 500 | Grafiğin tepesi, K oyuncu |
| `badShare` (network-status) | 0.05 | Kesinti dakikası yüzde 5 ya da üstü olan gün "down" sayılır |
| `/api/site/status` | bir kez getirilir, no-store | Uptime verisinin kaynağı |
| `every`, `travel`, `resend` (connection-lanes) | 0.16, 1.05, 0.55 sn | Paket aralığı, uçuş süresi, yeniden gönderim gecikmesi |
| `graphSeconds` | 3.2 | Net graph genişliği |
| lost packet rule | `index % 11 === 5` | Her 11. paket kaybolur |
| `step`, `meter` (physics-2d) | 1/60 sn, 8 px | Sabit fizik adımı ve ölçek |
| Box2D substeps | 4 | `b2World_Step` argümanı |
| crate reset | 30 sn | Sandıklar yerlerine döner |
| IntersectionObserver margin (physics-2d) | 400px | Görünmeden önce yüklemeye başlar |
| `sweep` (gauge) | 0.75 | Kadran 270 dereceyi kaplar |
| device pixel ratio cap (canvas widgets) | 2 | Netlik ile maliyet dengesi |

## Can yakan noktalar

- Her animasyonlu bileşen effect'inde kendi arkasını toplamalıdır: frame'leri iptal et, observer'ları kes ve (hero-village, physics-2d) GPU ya da wasm nesnelerini serbest bırak. Box2D wasm nesneleri açık bir `.delete()` ister; unutmak wasm belleğini sızdırır.
- hero-village: glb sahne adları `models` eşlemesiyle birebir uyuşmalıdır, yoksa 3B sessizce hiç görünmez (poster kalır). Gölgeler bir kez çizilir, bu yüzden hareket eden her şeyin `castShadow`'u false olmalı ve `apart` kümesinde olmalıdır. Kamera bilerek sabittir.
- `bake`, tüm parçalar yerleştirildikten sonra çalışmalıdır; sonradan eklenen parçalar birleştirilmez.
- connection-lanes: `replies`, tam olarak `"HTTP"` adlı bir kipe, "drops" ise `lost` dizgisinin tam olarak `"drops"` olmasına bağlıdır.
- Sayfada genel olan id'ler: `faq-N` (Faq), `launch-fill` (LaunchChart gradyanı), `kumi-dots` (KumiPreview deseni), `#kumi` ve `#engines` çapaları. Bir bileşeni aynı sayfada çoğaltmak çakışmaya yol açar.
- KumiPreview parçaları yalnızca CSS ve KumiTour'un section'ındaki `data-kumi-step` özniteliği ile renklendirir; bunlar sayfa içeriğindeki nokta sayısıyla uyumlu kalmalıdır.
- network-status: günler UTC olarak sayılır (sunucuyla aynı). Bilinmeyen nedenlerde olay başlıkları boş olabilir.
- Reduced-motion kullanıcıları her yerde hareketsiz bir kare alır; döngüleri değiştirirken bu yolu koru.
- KumiPreview kartlarındaki metin ("On tick", "Step") çevrilmez.

## Nasıl değiştirilir

- Kod sekmelerine bir dil eklemek için: `src/lib/site-data.ts` içindeki `codeSamples`'a bir `{ label, code }` girdisi ekle; `CodeTabs` hiçbir değişiklik olmadan bunu alır.
- Yeni bir bağlantı kipi eklemek için: karşılama sayfasının `ConnectionLanes`'e verdiği `modes` listesine ekle (sayfa içeriği; `name`, `text`, `browsers`, `lost` ile); datagram benzeri davranış için `lost: "drops"` ayarla. Kip HTTP gibi yanıt göstermeliyse `ConnectionLanes` içindeki `replies` kuralını değiştir.
- Köye model eklemek için: modeli glb paketine ekle, `hero-village.tsx` içindeki `models`'e kısa bir anahtar ve sahne adı ekle, sonra `bake` çalışmadan önce `build` içinde `piece(...)` ile yerleştir (hareket ediyorsa `apart`'a da ekle).
- Kumi resmini değiştirmek için: `kumi-preview.tsx` içindeki `cards` ve `wires`'ı düzenle; bir tur noktasının vurgulaması gereken bir düğüm eklersen id'sini `physicsCards`'a ekle ya da `kumi-preview.module.css` içinde `data-kumi-step`'e bağlı bir CSS kuralı ekle.
- Hata sayfasına yeni bir yol eklemek için: sayfanın (`app/not-found.tsx`, `app/error.tsx`, `app/global-error.tsx`) `ways` dizisine bir `Way` nesnesi (title, text, icon, tone, href veya onClick) ekle; yeni bir simge için onu `Icon` tipine ve `lost-page.tsx` içindeki `paths` kaydına ekle.
