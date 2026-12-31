# frontend-components-small — bölüm 1: billing, legal, motion, pages, ui ve world bileşenleri

## Bu bölüm nedir

Ansekai, bu depodaki oyun backend platformudur. Web sitesi ve paneli (oyun sahibinin oyununu yönettiği kontrol ekranı) `Ansekai/frontend` içinde Next.js ve React ile yazılmıştır. Bu bölüm, `Ansekai/frontend/src/components` altındaki altı küçük bileşen klasörünü kapsar: `billing` (harcama limiti kartı), `legal` (çerez bildirimi, yasal bağlantılar, yasal sayfalar), `motion` (sayfa geçişi, belirme efekti, yumuşak kaydırma, eğilen kart), `pages` (motor sayfalarının, karşılaştırmaların ve rehberlerin şablonu ile sitenin alt kısmı), `ui` (küçük, yeniden kullanılabilir kontroller) ve `world` (açılış sayfasındaki 3B parçacık küresi).

Her klasör aşağıda ayrı bir bölümdür. Bunlar tek bir özellik değildir. Daha büyük sayfaların kullandığı küçük ortak parçalardır. Neredeyse her dosya bir React bileşenidir (component). Bileşen, neyin çizileceğini döndüren bir fonksiyondur. `"use client"` ile başlayan dosyalar tarayıcıda çalışır. Bu satırı taşımayanlar sunucuda çalışır (Next.js "server components") ya da her iki yerde de çalışabilir.

Stil dosyaları CSS Modules'tur (`*.module.css`). Bir CSS Module her sınıfa benzersiz bir ad verir, böylece stiller bileşenler arasında karışmaz. Bileşenler bunları `styles` olarak içe aktarır ve `styles.card` biçiminde kullanır. CSS dosyaları, genel stillerde başka bir yerde tanımlanmış `--card`, `--page`, `--ink`, `--ink-soft`, `--brand`, `--line`, `--display`, `--ease-out` gibi tema değişkenlerini kullanır.

## Baştan sona nasıl çalışır

Parçaların çoğu birbirinden bağımsızdır. Bilinmesi gereken tek zincirler şunlardır.

İris efektiyle sayfa değişimi:

```
click on <a href="/x">  --> IrisTransition.click handler
   --> leave(): ink circle grows from the click point (closeMs)
   --> router.push(href)  (Next.js changes the page under the ink)
   --> pathname changes --> second effect: ink drains (openMs)

code calls irisNavigate("/x") --> window event "ansekai:iris"
   --> IrisTransition.request handler --> leave() --> router.replace + router.refresh
```

Açılış sayfasındaki küre:

```
ScrollWorld (measures scroll, writes progress ref 0..1, picks the stop text)
   --> ParticleStage (WebGL scene, reads progress ref each frame)
         --> buildField() in particle-field.ts (110000 points + GLSL shaders)
```

Harcama limiti:

```
SpendLimit (initial Overage from the server page)
   --> user types or clicks a quick amount --> save(cents)
   --> POST /api/billing/limit  (account)  or /api/billing/game-limit (one game)
   --> response.overage replaces local state
```

Yasal sayfalar: `app/terms`, `app/privacy`, `app/refunds` sayfaları `LegalPage` ve `legalMetadata` fonksiyonlarını çağırır. Bunlar metni `lib/legal` içinden, site kurulumunu ise `lib/site` içinden okur.

Motor sayfaları, karşılaştırmalar ve rehberler: `app/engines`, `app/compare` ve `app/guides` içindeki sayfalar `Article`, `articleMetadata` ve `articleSlugs` fonksiyonlarını çağırır, bunlar da `lib/pages`'i okur. Bu, derlemede bir kez olur. Tarayıcıda yalnızca `Slider` ve `Fold` çalışır.

## Dosyalar

## billing

### `Ansekai/frontend/src/components/billing/spend-limit.tsx` — bir hesap ya da tek bir oyun için harcama limiti kartı

Burada "Overage" (aşım), planın içerdiğinin üstündeki kullanım demektir. Ücretli bir plan aylık kredi verir. Bu kredinin üstünde hesap kullanıma devam edebilir, ama yalnızca sahibinin koyduğu limite kadar. Bu bileşen sayıları gösterir ve sahibin limiti değiştirmesine izin verir. Hesap sayfasında (`app/dashboard/account/page.tsx`, `gameId` yok) ve bir oyunun ayarlar sayfasında (`app/dashboard/games/[gameId]/settings/page.tsx`, `gameId` var) kullanılır. `gameId` ile o oyunun kendi limiti düzenlenir ve bu limit, hesabın geriye bıraktığı miktarın içine sığmalıdır.

#### `kAccountSteps`
Hesap için hızlı tutar düğmeleri, sent cinsinden: 0, 1000, 2500, 5000, 10000 (Kapalı, 10 $, 25 $, 50 $, 100 $). 0, Kapalı demektir.

#### `kGameSteps`
Tek bir oyun için hızlı tutarlar, sent cinsinden: 0, 500, 1000, 2500. Hesabın geriye bıraktığından büyük olanlar elenir.

#### `problems`
Hata kodundan kullanıcı mesajına giden bir eşlemedir (map). `limit_below_games` ("önce onların limitlerini düşürün") ve `invalid_limit` ("Dolar cinsinden bir tutar yazın, en fazla 100.000 $") `save` içindir; `rate_limited` ("bir saat bekleyin") ve `not_subscribed` ("önce bir plan seçin") `retry` içindir. `limit_above_account` kodu bu eşlemede yoktur, çünkü mesajı bir sayı gerektirir; bu yüzden `save` onu elle kurar.

#### `SpendLimit({ initial, gameId })`
Parametreler: `initial` bir `Overage` nesnesidir (tipi `lib/billing.ts` içinde: `credit`, `used`, `overage`, `reached`, `limit`, `gamesLimit`, `chargeable`, `byBalance`, `unpaid`, `takenBack`, `asking`, `games[]`; tüm para değerleri sent cinsindendir). `gameId` isteğe bağlıdır. Kartı döndürür; `gameId` verilmiş ama `overage.games` içinde bulunamamışsa `null` döndürür.

State: `overage` (yerel bir kopya, her başarılı kayıttan ya da yeniden denemeden sonra değiştirilir), `text` (girdi alanındaki metin, dolar cinsinden, `current / 100` ile başlar), `pending` (bir kayıt ya da yeniden deneme sürüyor), `message` (bir not ya da hata satırı).

Türetilen değerler:
- `game`: varsa `gameId` için olan kayıt.
- `current`: düzenlenen limit (oyunun ya da hesabın).
- `left`: bir oyun için `max(account limit - (gamesLimit - game.limit), 0)`. Yani hesabın izin verdiği miktardan diğer oyunların zaten tuttuğu miktar çıkarılır. Hesap için bu doğrudan hesap limitidir.
- `steps`: hızlı tutarlar; bir oyun için `<= left` olanlara süzülür.
- `typed`: `centsOf(text)`, girdinin sent cinsinden değeri, geçersizse `null`.
- `state`: `!chargeable` ise (ücretli abonelik yok) `locked`, değilse limit dolmuşsa `reached`, değilse `current === 0` olduğunda `off`, değilse `on`. `stateText` rozet metnidir ("Needs a subscription", "Limit reached", "Off", "On") ve rozet, CSS rengi için `data-state` alır.

Hook notu: tüm `useState` çağrıları erken `return null` satırından önce yapılır; bu, hook sırasını sabit tutar.

Çubuk hesabı: `scale = max(credit + limit, used, 1)`; `included = min(used, credit)`; `above = max(used - credit, 0)`. Çubuğun iki dolgusu (dahil olan, plan üstü) ve kredi konumunda ince bir işareti vardır. Ekran okuyucular için `role="meter"` taşır. Kullanım bloğu yalnızca hesap için çizilir, oyun için çizilmez.

`overage.takenBack` 0'ın üstündeyken bir bildirim, banka üzerinden ne kadarının geri döndüğünü ve banka geri verene kadar oyunların planın içerdiği yerde durduğunu söyler. Düğmesi yoktur, onu bir kart ödeyemez. Ödenmemiş tutar bundan fazlaysa (`unpaid > takenBack`) ikinci bir bildirim, plan üstü kullanımın ne kadarının ödenmediğini söyler; kartı kontrol etmek için `/dashboard/plans` bağlantısı ve `retry` çağıran bir **Try again** düğmesi vardır.

`overage.reached` true olduğunda ve ödenmemiş bir şey yokken bir uyarı, eklentilerin (plugin), döngülerin (loop), odaların (room), Realtime Database'in, önbelleğin ve dosya indirmelerinin gelecek aya ya da daha yüksek bir limite kadar beklediğini, oturum açma ve Player Data'nın ise devam ettiğini söyler. (Plugin, loop, room: Ansekai sunucu özellikleri; Realtime Database: oyun başına bir veri deposu.)

Form `save(typed)` ile gönderilir. Kaydet düğmesi, `pending` iken, `chargeable` değilken ya da `typed === current` iken devre dışıdır. Girdi alanı `chargeable` değilse devre dışıdır. Hızlı tutar düğmeleri doğrudan `save(cents)` çağırır. Bir oyun için, `left > 0` ve `left` adımlardan biri değilse ek bir "All X" düğmesi görünür.

Alt satır, varsa `message` değerini gösterir; yoksa duruma göre bir yardım metni gösterir: `byBalance` ise (abonelik yok: planın üstü, durduğu yere kadar bakiyeden ödenir, `/dashboard/balance` bağlantısı), ücretli değilse (`/dashboard/plans` bağlantısı), oyun ise (hesap limitini ve açık kalan miktarı gösterir, `/dashboard/account` bağlantısı) ya da hesap notu ("1 $'ı geçtiğinde her hafta tahsil edilir"). Oyunlar varsa, hesap için oyunların limitleriyle birlikte bir listesi görünür; her biri `/dashboard/games/<id>/settings` adresine bağlanır.

#### `save(cents)` (iç fonksiyon)
`cents` `null` ise (geçersiz girdi) `invalid_limit` mesajını gösterir ve durur. Aksi halde girdi metnini ayarlar, `pending` yapar, mesajı temizler, ardından `{ gameId, cents }` ile `/api/billing/game-limit` adresine ya da `{ cents }` ile `/api/billing/limit` adresine JSON olarak POST eder. `response.ok` ve `body.overage` varsa state'i değiştirir ve "Saved." gösterir. `limit_above_account` hatasında hesabın ne kadar bıraktığını söyler (`body.left`). Diğer hatalarda `problems` ya da "Couldn't save that. Try again." kullanılır. Ağ hatasında "Can't reach the server. Check your connection." gösterilir. Her zaman `pending` false olarak biter. Yan etki: limiti saklayan backend'e tek bir ağ çağrısı. Gerçek hakem sunucudur; istemci kontrolleri yalnızca kolaylık içindir.

#### `retry()` (iç fonksiyon)
Kart yeniden çalışıyor, o yüzden reddettiği tutar bir kez daha çekilir. `pending` yapar, mesajı temizler ve `/api/billing/retry` adresine `{}` POST eder. Başarıda `overage` yerine yanıtı koyar ve ona bakar: `asking` ise "Paddle didn't answer yet. We look again in ten minutes, you don't need to do anything."; `unpaid > takenBack` ise "The card refused it again."; aksi halde ödenmiştir, "Paid, use above the plan goes on." ya da `takenBack` 0'ın üstündeyken "Paid, only the payment your bank took back is open now." gösterir. Diğer hatalarda `problems` ya da "Couldn't try that. Try again." kullanılır. Ağ hatası `save` içindeki gibi söylenir.

### `Ansekai/frontend/src/components/billing/spend-limit.module.css`
Harcama limiti kartını biçimlendirir: başlık ve durum rozeti renkleri, iki dolgulu ve kredi işaretli kullanım çubuğu, açıklama (legend), düzenleme formu ve hızlı tutar düğmeleri, bildirimler ve oyun listesi.

## legal

### `Ansekai/frontend/src/components/legal/cookie-notice.tsx` — tek seferlik çerez bildirimi

#### `seenKey`
`"ansekai-cookie-notice"`, bildirimin kapatıldığını hatırlayan `localStorage` anahtarı.

#### `CookieNotice()`
Prop almaz. Yalnızca bildirimin açılıp açılmayacağına karar verir, onu aşağıdaki `Notice` çizer. Yalnızca bilgi verir, onay istemez: site yalnızca oturum açmak için gereken çerezleri koyar. `app/layout.tsx` içinde bir kez bağlanır (mount).

Bir effect, `localStorage` değerini okur (try/catch içinde, çünkü depolama engellenmiş olabilir). Görülmemişse bildirimi ilk çizimi bozmamak için 1200 ms sonra açar. Görülmüşse aynı zamanlayıcı 0 gecikmeyle çalışır ve `open` değerini false yapar (kapalı kalsın diye). Zamanlayıcı, bileşen kaldırılırken (unmount) temizlenir. Kapalıyken `null` döndürür.

#### `close()`
Bildirimi gizler ve `seenKey` altına `"1"` yazar (try/catch içinde). Depolama engelliyse bir sonraki ziyarette yeniden görünür.

#### `Notice({ onClose })` (özel)
`role="region"` taşıyan bir `div`: metin, `/privacy` bağlantısı ve `onClose` çağıran bir OK düğmesi. Metinler `useWords().cookies` (`text`, `more`, `ok`) üzerinden gelir, yani site diline uyar. Ayrı bir bileşen olmasının nedeni `useWords`'ün sunucuya sormasıdır: bildirimi kapatmış bir tarayıcı onu hiç çizmez ve hiç sormaz.

### `Ansekai/frontend/src/components/legal/cookie-notice.module.css`
Çerez bildiriminin `.notice` çubuğunu biçimlendirir.

### `Ansekai/frontend/src/components/legal/legal-links.tsx` — bir cümledeki `{terms}`, `{privacy}`, `{refunds}` ifadelerini bağlantıya çevirir

#### `LegalLinks({ text, names })`
`text`, "I accept the {terms} and {privacy}" gibi bir cümledir. `names`, her `LegalDocument` (`terms`, `privacy`, `refunds`) için bağlantı etiketini eşler. Metni, belirteçleri (token) koruyan bir regex ile böler; `lib/legal` içindeki `legalPaths` içinde bilinen bir anahtar olan her belirteç için `target="_blank"` ve `rel="noopener"` ile bir `<a>` üretir; böylece kullanıcının doldurduğu form kaybolmaz. Diğer parçalar `Fragment` içinde düz metin olur. Bir fragment döndürür. `app/login/auth-form.tsx`, `app/dashboard/plans/checkout/checkout-form.tsx` ve `app/dashboard/balance/balance-view.tsx` içinde kullanılır.
Uç durum: `{` ile başlayan ama bilinen bir anahtar olmayan bir parça (örneğin `{foo}`) metin olarak gösterilir. Kontrol `document in legalPaths` ile yapılır.

### `Ansekai/frontend/src/components/legal/legal-page.tsx` — ortak yasal sayfa (server component)

#### `names`
Üç belgenin `en` ve `tr` görünen adları.

#### `updated`
"Last updated" ifadesi, `en` ve `tr` olarak.

#### `legalMetadata(document, asked?)`
Async. Bir yasal sayfa için Next.js `Metadata` nesnesini kurar: başlık `"<name> · Ansekai"`, açıklama sayfanın giriş (lead) metninden, canonical bağlantı, dil alternatifleri (`x-default` dahil) ve Open Graph verisi. Dil, `"en"` ya da `"tr"` ise `asked`, değilse site dilidir (`getSite()`). `getSite()` ve `siteOrigin()` paralel okunur. Metin `legalText(language, document, site.legal ?? {}, host)` ile gelir. `?lang=` eki canonical adrese yalnızca dil, site varsayılanından farklıysa eklenir. Terms, privacy ve refunds sayfalarının `generateMetadata` fonksiyonundan çağrılır.

#### `LegalPage({ document, asked? })`
Async server component. `site.role === "node"` ise `notFound()` çağırır (node, oyunculara hizmet veren ve sitesi olmayan bir sunucudur; "role", bu makinenin main mi node mu olduğunu söyler). Dili yukarıdaki gibi seçer, host'u `siteOrigin()` ile alır, metni `legalText` ile üretir ve `legalVersion` tarihini (`lib/legal` içinde bir sabit) gün kaymasın diye `timeZone: "UTC"` ile dile göre biçimlendirir. Logolu bir başlık ve English/Türkçe anahtarı (`?lang=` bağlantıları), makaleyi (başlık, son güncelleme, giriş metni, paragraflı bölümler) ve diğer iki belge için bir nav çizer. `aria-current="page"` geçerli dili ve belgeyi işaretler. Satıcının kim olduğu yönetici kurulumundan gelir (`site.legal`).

### `Ansekai/frontend/src/components/legal/legal-page.module.css`
Yasal sayfayı biçimlendirir: sayfa, başlık, dil anahtarı, main, makale kartı, güncelleme satırı, giriş metni ve diğer belgeler nav'ı.

## motion

### `Ansekai/frontend/src/components/motion/iris-navigate.ts` — iris'ten koddan sayfa değiştirmesini ister

#### `irisEvent`
`"ansekai:iris"`, window olayının adı.

#### `IrisRequest`
`{ href: string }` tipi, olay ayrıntısı (detail).

#### `irisNavigate(href)`
`window` üzerinde bir `CustomEvent` gönderir. `IrisTransition` bunu dinler, mürekkep efektiyle sayfadan ayrılır, sonra URL'yi değiştirir ve sunucu verisini yeniler (böylece oturum durumu, örneğin giriş yapılmış olması, yeniden yüklenir). `app/dashboard/sign-out-button.tsx` ve `app/login/auth-form.tsx` içinden çağrılır. `IrisTransition` bağlı değilse hiçbir şey olmaz (yalnızca tarayıcı; sunucuda kullanılmaz).

### `Ansekai/frontend/src/components/motion/iris-transition.tsx` — mürekkep sayfa geçişi

#### Sabitler
`closeMs = 480` (mürekkep büyür, ardından gezinme başlar), `openMs = 560` (mürekkep çekilir), `stuckMs = 8000` (güvenlik zaman aşımı).

#### `IrisTransition()`
Sabit konumlu tek bir `div` çizer (aria-hidden). Ref'ler: `iris` (div), `closed` (mürekkep kaplıyor), `stuck` (güvenlik zamanlayıcısı kimliği), `pointer` (son pointer-down konumu).

İlk effect (`router`'a bağlı) üç dinleyici kurar ve şunları tanımlar:
- `leave(x, y, go)`: daireyi, noktadan ekranın en uzak köşesine ulaşacak boyuta getirir (`radius = ceil(hypot(across, down)) + 2`), konumlandırır, `data-state="closing"` yapar, `closed` işaretler, `closeMs` sonra `go` çalıştırır ve yeni sayfa hiç gelmezse durumu temizleyen `stuckMs` zamanlayıcısını başlatır; böylece ekran asla siyah kalmaz.
- `reduced()`: kullanıcı azaltılmış hareketi (reduced motion) tercih ediyorsa true.
- `click` (document): en yakın `<a>` öğesini bulur. href `/` ile başlamıyorsa, `/api` ile başlıyorsa, tıklama sade bir sol tık değilse (meta, ctrl, shift), mürekkep zaten kapalıysa, azaltılmış hareket açıksa, bağlantıda `data-iris="off"` varsa (yerinde değişen sekmeler için kullanılır) ya da hedef yol mevcut yola eşitse hiçbir şey yapmaz (tarayıcıya bırakır). Aksi halde `preventDefault` çağırır ve `leave(..., () => router.push(href))` çalıştırır.
- `request` (window olayı `irisEvent`): `go`, `router.replace(href)` ve ardından `router.refresh()` yapar. Zaten kapalıysa ya da azaltılmış hareket varsa doğrudan gider. Değilse son pointer konumundan, hiç yoksa ekranın ortasından ayrılır.
- `press` (document `pointerdown`): pointer konumunu hatırlar.
Temizleme (cleanup) tüm dinleyicileri kaldırır.

İkinci effect (`pathname`'e bağlı): yol değiştiğinde ve mürekkep kapalıysa güvenlik zamanlayıcısını temizler, `closed` değerini false yapar, `data-state="opening"` ayarlar ve `openMs` sonra hâlâ "opening" ise durumu kaldırır.
Uç durum: aynı yola farklı query/hash ile giden bağlantı yok sayılır (yalnızca pathname karşılaştırılır). `app/layout.tsx` içinde bir kez bağlanır.

### `Ansekai/frontend/src/components/motion/iris-transition.module.css`
`.iris`, daire ve kapanma ile açılma animasyonlarını biçimlendirir.

### `Ansekai/frontend/src/components/motion/return-after-sign-in.tsx`

#### `ReturnAfterSignIn()`
Hiçbir şey çizmez. Bağlandığında `lib/return-to` içindeki `takeReturn()` fonksiyonunu çağırır (kaydedilmiş dönüş adresini okur ve siler, anahtar `ansekai-return`) ve adres varsa `window.location.replace(back)` yapar. Amaç: OAuth onay sayfasında (`/connect` sayfası) bekleyen bir programın, panelde biten bir Google girişinden sonra kullanıcısını geri alması. `app/dashboard/layout.tsx` içinde bağlanır. `replace`, paneli geri geçmişinin dışında tutar.

### `Ansekai/frontend/src/components/motion/reveal.tsx`

#### `RevealProps`
`children`, isteğe bağlı `className`, isteğe bağlı `delay` (ms).

#### `Reveal({ children, className, delay })`
İçeriği, ekrana ilk girdiğinde yerine yükselen bir `div` içine sarar. `rootMargin: "0px 0px -8% 0px"` ile bir `IntersectionObserver` kullanır (alt kenardan biraz önce görünür sayılır). İlk kesişmede `visible` değerini true yapar ve bağlantıyı keser (disconnect), böylece yalnızca bir kez oynar. `delay`, `transitionDelay` olur. `app/page.tsx` ve `components/site/pricing-plans.tsx` içinde kullanılır. Uç durum: içerik, JS çalışana kadar gizli durumda kalır (azaltılmış harekette CSS onu geçişsiz, hemen gösterir).

### `Ansekai/frontend/src/components/motion/reveal.module.css`
`.reveal` (gizli, kaydırılmış) ve `.visible` (yerinde) sınıflarını biçimlendirir.

### `Ansekai/frontend/src/components/motion/smooth-scroll.tsx`

#### `SmoothScroll()`
Hiçbir şey çizmez. Tekerlek adımlarını yumuşak harekete çevirmek için `lenis` kitaplığını kullanır. Azaltılmış harekette her şeyi atlar. Seçenekler: `lerp: 0.085`, `anchors: { offset: -90 }` (bölüm bağlantıları kayarak gider ve yapışkan başlık için 90px üstte durur), `allowNestedScroll: true` (kendi kendine kayan bir kod bloğu ya da editör tekerleği önce alır; öğeler `data-lenis-prevent` ile de dışarıda kalabilir, `Select` bunu yapar). Lenis'i bir `requestAnimationFrame` döngüsüyle sürer ve `cancelAnimationFrame` ile `destroy` ile temizler. `pathname` üzerindeki ikinci bir effect, yeni sayfa en üstten başlasın diye `resize()` ve `scrollTo(0, { immediate: true, force: true })` çağırır. Adres `/#pricing` gibi bir bölümü adlandırıyorsa onun yerine o bölüme gider, üstten `sectionOffset` (-90) kadar aşağıda durur. Açılış sayfası, yol değiştikten sonra akarak gelir; bu yüzden bir `MutationObserver` bölümü en çok beş saniye bekler, Next'in gizli tuttuğu eski sayfa sayılmaz. Lenis yokken (azaltılmış hareket) bunu `scrollIntoView` yapar. `app/layout.tsx` içinde bir kez bağlanır.

### `Ansekai/frontend/src/components/motion/tilt-card.tsx`

#### `maxDegrees`
`7`. Eğim, bir eksende `(0.5 - y) * 14` derece, diğerinde `(x - 0.5) * 14` derecedir; yani kenarda en fazla 7 derece olur.

#### `TiltCard({ children, className })`
Folyo koleksiyon kartı gibi eğilen ve pointer'ı izleyen bir parlaması olan kart. `--tilt-x`, `--tilt-y`, `--shine-x`, `--shine-y`, `--shine` CSS değişkenlerini doğrudan öğe üzerine yazar (React state yok, yani her harekette yeniden çizim olmaz). Değersiz bir `data-hop` özniteliği vardır (`frontend` içinde bunu okuyan yok: hiçbir CSS seçicisi ya da betik kullanmıyor, bu yüzden kullanılmayan bir işaret gibi görünüyor). Sınıf `styles.card` artı isteğe bağlı `className`'dir ve çocuklardan sonra bir `span.shine` eklenir. `app/page.tsx` içinde kullanılır.

#### `move(event)` (iç)
Dokunma pointer'larını yok sayar. Kutuyu `getBoundingClientRect` ile okur ve değişkenleri pointer konumundan 0..1 aralığında ayarlar.

#### `leave()` (iç)
Eğimi 0deg'e ve `--shine` değerini 0'a sıfırlar.

### `Ansekai/frontend/src/components/motion/tilt-card.module.css`
`.card` (değişkenlerden perspektif dönüşümü) ve `.shine` (hareketli vurgu) sınıflarını biçimlendirir.

## pages

Motor sayfaları, karşılaştırmalar ve rehberler (`/engines/*`, `/compare/*`, `/guides/*`). Ne söyledikleri `lib/pages` içindedir, bu klasör onları çizer. `article.tsx` yalnızca derlemede çalışır, ziyaretçi hazır HTML alır. `page-links.tsx` de bir server component'tir, açılış sayfası onu her istekte çizer. `slider.tsx` ve `fold.tsx` client component'tir: betik çalışmazsa sürgü resimleriyle yerinde durur, açılır kutu da düz bir `details` öğesidir.

Her sayfanın kendine ait bir yeri, bir dünyası vardır (`lib/pages/worlds.ts`): en üstte, gökyüzünde başlığıyla geniş bir resim, aşağıda yakın resimler ve altındaki her şeye yayılan renkler.

### `Ansekai/frontend/src/components/pages/article.tsx`: bu sayfaların tek şablonu

#### `articleSlugs(group)`
`generateStaticParams` için bir grubun slug'ları, `lib/pages` içindeki listeden.

#### `articleMetadata(group, slug)`
`<head>`: listede yazdığı gibi başlık, açıklama, canonical, Open Graph (`article`) ve Twitter kartı. Adresler her zaman `siteAddress` (`https://ansekai.dev`) ile başlar, yani başka bir sunucudaki kopya aslını gösterir. Robots alanı yoktur: sitenin bulunmak isteyip istemediği derlemede bilinmez, bunu proxy `X-Robots-Tag` ile söyler.

#### `Article({ group, slug })`
Sayfanın tamamı. Dünyanın renklerini CSS değişkenlerine koyar (`--words`, `--accent`, `--accent-soft` ve resmin altındaki renk olan `--behind`; böylece başlık resim gelmeden de okunur) ve sırasıyla şunları çizer:

1. **Başlık çubuğu**: logo, dokümanlar, fiyatlar, başla. Resmin üstünde yüzer ve sayfa kayarken üstte kalır.
2. **Resim ve başlık**: eni boyundan küçük pencereler için `-phone` dosyası (`max-aspect-ratio: 1/1`), dar pencereler için `-small` (1280 piksel) ve tam boy dosya (2400) ile bir `<picture>`. `fetchPriority="high"` taşıyan düz bir `<img>`'dir: dosyalar zaten kendi boylarındadır, optimizer yalnızca bir adım eklerdi. `flags` olan bir karşılaştırmada iki tarafın adı kendi yakasında durur; başlık onları zaten söylediği için ekran okuyuculardan gizlidir.
3. **Cevap**: sorunun cevabını baştan veren iki üç cümle, sonra son değişiklik günü. İçerikteki `checked`, başkalarına ait bilgi ve fiyatların okunduğu günü ekler.
4. **Seçimler**: başlığı "Choose Photon when" gibi olan bölümler, aşağıya bakın. Yalnızca dünyasında `choices` olan sayfalarda.
5. **Bölümler**: geri kalanlar, her biri bir `Part`. Dünyanın yakın resmi (`view`), adını verdiği bölümün üstünde durur.
6. **Sorular**: her soru için cevabıyla bir kart.
7. **Okumaya devam**: üç ya da altı ilgili sayfaya bağlantı, her birinde o sayfanın dünyasına bir bakış.
8. **Kaynaklar**: başlığında kaynak sayısı yazan bir `Fold`.
9. **Alt kısım**: `PageLinks`.

#### `Choices({ sections, sides })`, `isChoice(section)` (özel)
`isChoice`, "Choose ... when" biçimindeki bir başlık için doğrudur. `Choices` Ansekai'yi başa, ötekileri sayfadaki sıralarıyla arkasına koyar. Her tarafın yakın resmini taşıyan tek bir `Slider` çizer, altına da her taraf için onu seçme nedenlerini yazan bir kâğıt koyar. İki taraf yan yana durur, üç taraf daha küçük kâğıtlar alır, dar bir pencerede alt alta gelirler.

#### `Part({ section })` (özel)
Başlığı solda, metinleri sağda duran bir bölüm. İlk tablo ya da kod penceresi ve ondan sonraki her şey yer ister ve altlarında bütün genişliğe yayılır. Bunların ilki kodsa ve ondan önce metin varsa, başlık ve metin solda, o kod sağda durur. İki sütunlu iki tablo bir satırı paylaşır.

#### `Piece({ block, heading })` ve `Table({ head, rows, label })` (özel)
`Piece` tek bir bloğu çizer: paragraf, liste, numaraları noktalı bir çizgide duran adımlar, tablo ya da üstünde dili yazan bir kod penceresi. Kod penceresi yana kayar ve klavyeyle de kaydırılabilsin diye `tabIndex` taşır.

Bir `Table`'da her satır, sütunların küçük adlarının altında kendi kartıdır. İkiden çok sütunlu bir tablo `wide`'dır: telefonda bir satırın hücreleri alt alta gelir, her birinin üstünde sütununun adı yazar (`data-head`). `role` nitelikleri onu orada ekran okuyucular için tablo olarak bırakır. İki sütunlu olan `small`'dur ve tablo olarak kalır.

#### `Picture({ view, sizes, className })` (özel)
Pencerenin ihtiyacı olan boyda, `next/image` ile bir yakın resim (`/worlds/<file>.webp`, 1600x898).

#### `StructuredData({ page, content })` (özel)
JSON-LD: sayfanın geniş resmi ve paylaşım resmiyle, karşılaştırma için `Article`, diğerleri için `TechArticle`, soruları sayfada göründüğü gibi taşıyan `FAQPage` ve açılış sayfasından gelen bir `BreadcrumbList`. Puan yoktur, çünkü öyle bir şey yok. `<`, açılış sayfasındaki gibi kaçışlanır.

#### `pageOf(group, slug)`, `inline(text)`, `plain(text)`, `anchor(heading)`, `dayText(day)` (özel)
Listedeki kayıt ya da `notFound()`, tek satırlık Markdown'dan HTML (`renderInline`), aynı metnin JSON-LD için Markdown'sız hâli, bir bölümün `id`'si ve "26 December 2026" biçiminde gün.

### `Ansekai/frontend/src/components/pages/slider.tsx`: iki ya da üç tarafın resimleri tek çerçevede

#### `Slider({ sides, label })`
Client component. `sides`, `{ name, picture }` listesidir. Bütün resimler üst üste durur ve her biri çerçevenin yalnızca kendi parçasını gösterir (`--from` ile `--to` arasında `clip-path`). İkisinin arasında, birine daha çok, ötekine daha az yer veren bir tutamaç vardır. State: `cuts`, her tutamacın yüzde olarak yeri; başta eşit parçalar.

- `move(index, to)`: bir tutamacı yerleştirir. Komşularından ve kenarlardan yüzde 10 (`least`) uzakta kalır, böylece hiçbir taraf tümüyle kaybolmaz.
- `take(event)`: resimlerin herhangi bir yerine basmak en yakın tutamacı alır, bırakılana kadar imleci izler. Yalnızca ana düğme sayılır. Parmak sayfayı yine yukarı aşağı kaydırır (`touch-action: pan-y`).
- `step(event, index)`: ok tuşları odaktaki tutamacı yüzde 4 oynatır, Home ve End gidebildiği yere kadar götürür. Tutamaç, değeri ve arasında durduğu iki adla `role="slider"` taşır.
- Yüzde 60'ı ilk kez göründüğünde tutamaçlar 1,7 saniye hafifçe sallanır, böylece oynadıkları anlaşılır. Dokunmak bunu bitirir, `prefers-reduced-motion` ayarında hiç olmaz.
- Genişliğin yüzde 22'sinden az yeri kalan bir tarafın adı gizlenir, yoksa ortasından kesilirdi.

### `Ansekai/frontend/src/components/pages/fold.tsx`: hareketle açılıp kapanan uzun bir şey

#### `Fold({ id, head, children })`
Bir `<details>` çevresinde client component. Özete tıklamak `turn`'ü çalıştırır: önceki ve sonraki yüksekliği ölçer ve ikisinin arasında canlandırır (420 ms), içerik bu sırada belirir. Kapanırken öğe `open` kalır ve `data-closing="true"` taşır; `open` ancak sonda kalkar. Yoldayken ikinci bir tıklama, bulunduğu yerden geri döndürür. `prefers-reduced-motion` ayarında ya da betik çalışmıyorken tarayıcı onu kendisi açıp kapatır. Bir sayfanın kaynakları için kullanılır.

### `Ansekai/frontend/src/components/pages/page-links.tsx`: sitenin alt kısmı

#### `PageLinks({ language, current, docs, pricing, legalLanguage, children })`
Açılış sayfasının ve `lib/pages` içindeki her sayfanın alt kısmı. Bu sayfaların dizin sayfası yoktur, onlara buradan gidilir.

- Ansekai'yi anlatan bir satırla logo ve dört liste: sitenin kendisi (başla, dokümanlar, fiyatlar) ve `pages`'in her grubu için bir tane. Sayfaların bağlantı yazıları sayfalar gibi İngilizcedir, geri kalan her şey `language`'a uyar (verilmezse İngilizce).
- `current` bulunulan sayfayı işaretler (`aria-current`). `docs` dokümanların adresidir, boşsa bağlantı çıkmaz. `pricing={false}`, `/#pricing` bağlantısını çıkarır.
- Altlarında kullanım şartları, gizlilik politikası ve iade politikası durur; ödeme şirketi bir site için satış yapmadan önce bunları arar. Ziyaretçinin dilinde ya da verildiyse `legalLanguage` dilinde açılırlar; İngilizce sayfalar `"en"` verir.
- `children`, sayfanın kendi küçük yazısıdır; açılış sayfası notunu ve künyesini oraya koyar.

### `Ansekai/frontend/src/components/pages/*.module.css`
`article.module.css` sayfayı, `slider.module.css` tutamaçlarıyla çerçeveyi, `fold.module.css` açılan kutuyu, `page-links.module.css` alt kısmı biçimlendirir. Her liste bir sütundur ve en uzun adı kadar geniştir; 46rem altında ikişer ikişer dizilirler.

## ui

### `Ansekai/frontend/src/components/ui/app-mark.tsx`

#### `AppMark({ name, logo, size })`
OAuth ile bağlanan bir programın (örneğin bir yapay zeka uygulaması) işareti. `size`, `"large"` (varsayılan) ya da `"small"`. Öncelik sırası: (1) `logo` varsa, `referrerPolicy="no-referrer"` ve "Logo of" ile adından oluşan alternatif metniyle onun `<img>` öğesi, düz bir img (lint kuralı bilerek kapatılmıştır: adres programın kendi adresidir ve Next'in görsel optimize edicisi her siteyi çekerdi); (2) `knownApp(name)` (`lib/known-apps` içinden) eşleşirse, o uygulamanın yerleşik SVG şekilleriyle renkli bir kutucuk, `dangerouslySetInnerHTML` ile; bu güvenlidir çünkü şekiller o dosyadaki sabitlerdir, bir programın gönderdiği bir şey değildir; (3) aksi halde adın büyük harfe çevrilmiş ilk harfi, ad boşsa `?`. `app/dashboard/account/connected-apps.tsx` ve `app/connect/consent-form.tsx` içinde kullanılır.

### `Ansekai/frontend/src/components/ui/app-mark.module.css`
`.tile`, `.small`, `.letter` sınıflarını biçimlendirir.

### `Ansekai/frontend/src/components/ui/arrow.tsx`

#### `Arrow({ to })`
Bir SVG oku. `to`, `"left"` (varsayılan) ya da `"right"`. Çevresindeki metnin rengini ve boyutunu alır. Geri bağlantıları, sayfalayıcılar ve ileri düğmeleri için ve `SideMenu` tarafından kullanılır. Metin okları yerine simgeler bilerek kullanılır (proje kuralı).

### `Ansekai/frontend/src/components/ui/arrow.module.css`
`.arrow`, `.left`, `.right` sınıflarını biçimlendirir.

### `Ansekai/frontend/src/components/ui/check.tsx`

#### `CheckProps`
`label`, `checked`, isteğe bağlı `hideLabel` (etiketi yalnızca ekran okuyucular duyar), `onChange(checked)`.

#### `Check(props)`
`aria-checked` taşıyan bir `<button role="checkbox">` olarak kurulmuş özel bir onay kutusu. Tıklama `onChange(!checked)` çağırır. `nodrag` sınıfı, buna tıklanınca düğüm tuvalinin (görsel editör) sürüklenmesini engeller. Tik işareti, CSS ile kendini çizen bir SVG yoludur. `app/dashboard/games/[gameId]/kumi-area.tsx` içinde kullanılır. `hideLabel` ile etiket `aria-label` olur.

### `Ansekai/frontend/src/components/ui/check.module.css`
`.check` ve `.box` sınıflarını biçimlendirir (sıçramalı dolgu, tik çizimi).

### `Ansekai/frontend/src/components/ui/color-picker.tsx`

#### `ColorPickerProps`
`label`, `value` (`#5b4bff` gibi bir renk), isteğe bağlı `swatches` (zaten kullanılan renkler), `warning` (kodun altında bir metin, örneğin harflerin zor okunduğu), `onChange(color)`.

#### `EyeDropperWindow`, `width`, `height`
Bazı tarayıcılarda bulunan damlalığın türü ve panelin boyu: 268 nokta genişlik, yaklaşık 340 nokta yükseklik; hangi yana açılacağı buna göre bulunur.

#### `ColorPicker(props)`
Sitenin görünümünde bir renk seçici. Tarayıcınınki her makinede başka görünür. Düğme rengi ve kodunu gösterir. Basınca, `createPortal` ile `document.body` içine çizilen bir panel açılır:

- bir alan: soldan sağa renk güçlenir, aşağıdan yukarıya açılır;
- tonu taşıyan bir çizgi;
- okunacak, kopyalanacak ya da yazılacak kod. Tam bir renk olduğu anda geçerli olur, `#` ile ya da onsuz. Damlalığı olan bir tarayıcıda yanındaki düğme ekrandan bir renk alır;
- varsa `warning` ve `swatches`.

State: `open`, `place`, `hsv` ve `typed` (yazılırken kod). `onChange` her harekette çağrılır, rengi çağıran tutar. Grinin tonu, siyahın gücü yoktur; bu yüzden seçici, elin son seçtiği tonu (`hsv`), gösterilen rengi verdiği sürece korur.

- `open` üzerindeki layout effect: paneli, düğmenin çevresindeki en yakın `data-panel` öğesinin yanına koyar, böylece o panelin hiçbir yerini örtmez. Yanlarda yer yoksa düğmenin altına iner.
- `open` üzerindeki effect: düğmenin ve panelin dışına basmak onu kapatır. Escape de kapatır, orada durur ve odağı düğmeye geri verir.
- `drag(event, take)`: alan ve çizgi işaretçiyi tutar (`setPointerCapture`), böylece el sürüklerken dışarı çıkabilir. Renk o zaman kenarda kalır.
- `step(event, moves)`: ok tuşları gücü ve ışığı yüzde 2, tonu 3 derece oynatır. İkisi de `role="slider"` taşır.

E-posta düzenleyicisinin bileşenlerinde ve ayarlarında kullanılır (`app/dashboard/games/[gameId]/mail/[templateId]` içinde `inspector.tsx`, `drawers.tsx`). Renk hesapları `lib/color` içindedir.

### `Ansekai/frontend/src/components/ui/color-picker.module.css`
`.trigger`, `.panel`, `.field`, `.hue`, `.code`, `.warning` ve `.swatches` (bir sırada yedi tane) sınıflarını biçimlendirir. Az hareket isteyen biri için panel birden açılır.

### `Ansekai/frontend/src/components/ui/confirm-dialog.tsx`

#### `ConfirmDialogProps`
`title`, isteğe bağlı `subject` (gidecek olan şey, kendi satırında), `text`, `points` (o zaman ne olacağı, metnin üstünde her biri bir satır), `calm` (istendiği an geri alınabilir, bu yüzden düğmesi kırmızı değildir), `action` (onay düğmesinin sözcükleri), `pending`, `cancel` (varsayılan "Cancel"), `waiting` (varsayılan "One moment..."), `onConfirm`, `onClose`.

#### `ConfirmDialog(props)`
Geri alınamayacak ya da başkalarının hissedeceği bir şeyden önce sorar. Yerel `<dialog>` kullanır: bir effect, bağlanınca `showModal()` çağırır; yani üst bileşen onu çizerek gösterir ve kapanınca ağaçtan çıkarır. `onClose`, yerel close olayında tetiklenir (Escape ya da Cancel'ın `modal.close()` çağrısı). Cancel düğmesi `autoFocus` taşır, böylece Enter yanlışlıkla onaylamaz. `pending` iken iki düğme de devre dışıdır; onay düğmesi o zaman `waiting` gösterir. `useId`, başlığı `aria-labelledby` ile bağlar. Onay, pencereyi kendisi kapatmaz; işi bitirdikten sonra üst bileşen karar verir. Value editor, script area, realtime browser, plugin editor, loop editor, file browser ve `app/dashboard/games/[gameId]` altındaki diğer yerlerde kullanılır.

### `Ansekai/frontend/src/components/ui/confirm-dialog.module.css`
`.modal`, `.subject`, `.points`, `.text`, `.actions`, `.cancel`, `.calm`, `.danger` sınıflarını biçimlendirir.

### `Ansekai/frontend/src/components/ui/empty.tsx`

#### `EmptyProps`
`icon` (24'lük ızgarada bir simgenin yolları), `title`, `children` (burada ne olacağı ve buraya nasıl geleceği), isteğe bağlı `action` (bir düğme ya da bağlantı, görünümünü buradan alır), `card` (varsayılan false; bir kartın içinde durmayıp kartın kendisi olduğunda true).

#### `Empty(props)`
İçinde henüz bir şey olmayan bir yer. Oraya ne geleceğini söyler ve sonraki adımı sunar: yuvarlak köşeli bir kutuda simge, `h3` olarak başlık, metin ve düğme ya da bağlantı, hepsi ortada. State'i yoktur. Oyuncusu olmayan bir oyunda (`user-list.tsx`, `data-browser.tsx`), kayıtlı anahtarı olmayan bir oyuncuda (`data-browser.tsx`) ve deploy key'i olmayan bir oyunda (`deploy-keys.tsx`) kullanılır. Bir şey bulamayan arama ya da süzgeç böyle bir yer değildir, orada bir satır metin yeter.

### `Ansekai/frontend/src/components/ui/empty.module.css`
`.empty` ve `.icon` sınıflarını biçimlendirir. `data-card` ona kart rengini ve en az `24rem` yükseklik verir. Doğrudan `.empty` içindeki bir bağlantı ya da düğme koyu bir hap olur.

### `Ansekai/frontend/src/components/ui/more-icon.tsx`

#### `MoreIcon()`
SVG daireleriyle çizilmiş üç nokta, 18x18, kutuda ortalanmış (metin "..." metin taban çizgisine oturur ve hiçbir zaman ortalanmış görünmez). `user-list.tsx` ve `admin-panel.tsx` içinde kullanılır. CSS dosyası yoktur.

### `Ansekai/frontend/src/components/ui/segmented.tsx`

#### `SegmentedProps<Value>`
`label` (ekran okuyucular için), `value`, `options` (`{ id, label }[]`), `onChange(value)`. Kimliklerin string tipi üzerinde geneldir (generic).

#### `Segmented(props)`
Yerel select yerine bir hap (pill) sırası. `radio` düğmelerinden oluşan bir `radiogroup`'tur. Seçili hap, CSS değişkenleri `--count` (seçenek sayısı) ve `--index` (seçilenin sırası; `max(findIndex, 0)`, yani bilinmeyen bir değer ilkini gösterir) ile konumlandırılan kayan bir `thumb` öğesiyle gösterilir. Yönetici panelinde ve sekmelerinde (`admin-panel.tsx`, `incidents.tsx`, `pre-registrations.tsx`, `plan-requests.tsx`, `operations.tsx`), plan başvuru formunda ve dünya editöründe kullanılır.

### `Ansekai/frontend/src/components/ui/segmented.module.css`
`.segmented` ve kayan `.thumb` sınıflarını biçimlendirir. Telefonda uzun adlar birden çok satıra geçer.

### `Ansekai/frontend/src/components/ui/select.tsx`

#### `SelectOption`
`{ value, label, color?, font? }`. `color`, küçük bir renk örneği (swatch) çizer. `font` bir CSS `font-family` değeridir; etiket hem listede hem düğmede onunla yazılır.

#### `SelectProps`
`label`, `value`, `options`, `placeholder` (varsayılan "Choose…"), `small`, `className`, `onChange(value)`.

#### `Place`
`{ left, top, width, up }` tipi; listenin nereye gideceği.

#### `listHeight`
`260`. Düğmenin altında bundan az yer varsa ve üstünde daha çok yer varsa, liste yukarı doğru açılır.

#### `Select(props)`
Tarayıcınınkinin yerine geçen, siteye göre biçimlendirilmiş bir select. Liste `document.body` içine `createPortal` ile çizilir; böylece her şeyin üstünde yüzer ve yakınlaştırılmış bir tuvaldeki düğüm onu tam gösterebilir. Açık bir `<dialog>` içinde listenin yeri o penceredir, çünkü onun arkasındaki hiçbir şeye ulaşılamaz. Düğme `combobox` rolünü ve `nodrag nowheel` sınıflarını taşır (tuval sürüklenmesin ve yakınlaşmasın diye). State: `open`, `active` (vurgulanan sıra), `place`.

Effect'ler:
- `open` üzerindeki layout effect: tetikleyiciyi ölçer ve `place` değerini ayarlar (6px boşluk; genişlik en az 140; `host`, listenin içine girdiği öğe).
- `open` üzerindeki effect: açıkken tetikleyicinin ve listenin ikisinin de dışında bir pointerdown ya da wheel ve her pencere yeniden boyutlandırması listeyi kapatır (liste asla uçup gitmesin diye).
- `active`/`open` üzerindeki effect: etkin öğeyi görünür alana kaydırır (`block: "nearest"`).

İç fonksiyonlar:
- `show()`: `active` değerini seçili sıraya (ya da 0'a) ayarlar ve açar.
- `choose(next)`: kapatır, odağı düğmeye geri verir ve `onChange` fonksiyonunu yalnızca değer gerçekten değiştiyse çağırır.
- `keys(event)`: ArrowDown, ArrowUp, Home, End etkin öğeyi taşır (liste kapalıysa açar); Enter ya da Space seçer (ya da açar); Escape kapatır ve yayılmayı durdurur (böylece üstteki bir pencere de kapanmaz); Tab kapatır.

Liste, yumuşak kaydırma tekerleğine karışmasın diye `data-lenis-prevent` ayarlar. Seçenek yoksa "Nothing to choose yet" gösterir. Öğeler `aria-selected` ve `aria-activedescendant` için `${id}-${index}` kimliklerini kullanır. Modül limitleri, apply form, access rules, exclusive switch, Kumi area, plugin editor, e-posta düzenleyicisi (yazı tiplerinde `font` ile) ve daha fazlasında kullanılır.
Uç durum: "Nothing to choose yet" liste metni ve varsayılan placeholder yalnızca İngilizcedir (burada çevrilmemiştir).

### `Ansekai/frontend/src/components/ui/select.module.css`
`.trigger`, `.small`, `.placeholder`, `.swatch`, `.chevron`, `.list`, `.up`, `.tick`, `.none`, `.active` sınıflarını biçimlendirir.

### `Ansekai/frontend/src/components/ui/side-menu.tsx`

#### `icons`
Simge adından, 24'lük ızgara üzerindeki SVG yol içeriğine giden bir kayıt (record): home, sdk, auth, data, realtime, storage, cache, mail, content, plugins, loops, rooms, worlds, setup, site, docs, landing, network, users, plans, waitlist, requests, jams, incidents, stats, operations, observe, lock. Metin rengini kullanırlar.

#### `SideMenuItem`, `SideMenuGroup`
`SideMenuItem`, `{ href, icon, label, exact? }` tipidir. `SideMenuGroup`, `{ label?, items }` tipidir.

#### `SideMenu({ label, back, groups, action })`
Bir oyun sayfasının ve yönetici tarafının sol menüsü. Bir geri bağlantısı (`Arrow` ile) ve bir `nav` gösterir. `label` taşıyan bir grup başlıklı blok olarak çizilir; taşımayan bir grubun öğeleri doğrudan yerleştirilir. Açık sayfayı bulmak için `usePathname` kullanır. İsteğe bağlı `action` (`{ icon, label, onClick }`) sayfaların altında, onlardan ayrı duran bir düğmedir: admin tarafında "Kilitle" oradadır. `game-menu.tsx` ve `admin-panel.tsx` tarafından kullanılır.

#### `MenuLink({ item, pathname })` (özel)
Tek bir bağlantı çizer. Yol, href'e eşitse ya da `href + "/"` ile başlıyorsa geçerlidir (`aria-current="page"`); `exact` ile yalnızca eşitlik sayılır (oyun ana sayfası gibi bir kök için kullanın; yoksa tüm alt sayfalarla eşleşirdi). Bilinmeyen bir simge adı için `icons[item.icon]` undefined olur, yani svg boş kalır (hata yok).

### `Ansekai/frontend/src/components/ui/side-menu.module.css`
`.menu`, `.back`, `.menuGroup` ve bağlantıları biçimlendirir.

### `Ansekai/frontend/src/components/ui/switch.tsx`

#### `SwitchProps`
`label`, isteğe bağlı `text` (küçük açıklama), `checked`, `onChange(checked)`.

#### `Switch({ label, checked, disabled, onChange })`
Yalnızca anahtar; satırları neyle ilgili olduğunu söyleyen bir liste için, örneğin Ağ sayfasının sunucuları. `label`, satırı göremeyenler için adıdır.

#### `SwitchRow(props)`
Tamamı tıklanabilen bir satır: solda sözcükler, sağda bir ray (track) ve düğme (knob) olan bir `<button role="switch">`; tıklama satırın her yerinde çalışır. Yönetici ödeme panelinde, yönetici panelinde, docs editöründe ve kurulum formunda kullanılır.

### `Ansekai/frontend/src/components/ui/switch.module.css`
`.bare`, `.row`, `.words`, `.track` sınıflarını biçimlendirir.

## world

### `Ansekai/frontend/src/components/world/particle-field.ts` — 110000 noktayı ve gölgelendiricilerini (shader) kurar

Shader, grafik kartında (GPU) çalışan küçük bir programdır. Vertex shader her noktayı hareket ettirir; fragment shader her pikseli renklendirir. Noktalar üç şekil arasında dönüşür: yağmur, bir galaksi diski ve bir küre. Tüm dönüşüm GPU'da olur, bu yüzden tarayıcı her karede yalnızca birkaç sayıyı günceller. `three` kullanır (bir WebGL kitaplığı).

#### `count`, `radius`, `land`
`110000` nokta, küre yarıçapı `1.3` ve `-0.06`: bunun üstündeki arazi gürültüsü (noise) karadır.

#### `vertexShader` (GLSL string)
Uniform'lar: `uTime`, `uFall`, `uDisk`, `uGlobe`, `uTurn`, `uPixel`. Nokta başına öznitelikler (attribute): `aRain`, `aDisk`, `aTone`, `aColor`, `aSeed`, artı yerleşik `position` (küre konumu). `aroundY` ve `aroundX` yardımcıları dönüş matrisleri kurar. `main` içinde: `toDisk` ve `toGlobe`, `uDisk`/`uGlobe` değerlerinin noktanın seed'iyle kaydırılmış smoothstep'leridir (böylece tüm noktalar birlikte hareket etmez). Yağmur, `mod` ile başa sararak düşer. Disk zamanla döner. Küre `uTurn` ile döner. Son yer, yağmurdan diske, diskten küreye karıştırılarak bulunur. Bir sinüs kayması (`flight`), noktaları şekiller arasında çizgilerinden uzağa iter. `facing`, kürenin arka yüzünü soluk bir parıltıya kadar karartır. `vColor`, ton ile küre rengini karıştırır. `gl_PointSize`, `uPixel` ve mesafeyle ölçeklenir.

#### `fragmentShader` (GLSL string)
Noktaları yuvarlak yapar: merkezden 0.5'ten uzak pikselleri atar (discard) ve kenara doğru solar. Çıkış rengi 0.85 ile çarpılır. Toplamalı karıştırma (additive blending) ile birleşince üst üste binen noktalar parlar.

#### `tones`, `sea`, `shore`, `peak`, `regionLight`
Renkler. `tones`, galaksinin dört rengidir (turuncu, pembe, mor-mavi, camgöbeği). `sea`, `shore`, `peak` küreyi renklendirir (koyu mavi, camgöbeği, açık mor). `regionLight`, sunucu bölgelerini temsil eden birkaç nokta için parlak bir turuncudur (3 ile çarpılmış).

#### `tone(along)`
0..1 aralığını `tones` gradyanı boyunca bir renge eşler (indeks taşmasın diye 0.999'a sıkıştırılır). Galaksi rengi için, merkeze uzaklığa göre kullanılır.

#### `terrain(x, y, z)`
Bir küre üzerinde kıta gibi okunan katmanlı sinüs/kosinüs dalgaları. Bir yükseklik sayısı döndürür; `land` ile karşılaştırılır. Gerçek coğrafya değildir.

#### `buildField()`
Dışa aktarılır. `{ points, material }` döndürür. Her nokta için adımlar: noktayı küre üzerinde bir spirale yerleştirir (altın açı `2.39996`); denize düşerse konumu en fazla 12 kez, her seferinde yüzde 90 olasılıkla yeniden çeker, böylece çoğu nokta karada biter; küre konumunu ve rengini hesaplar (deniz rengi ya da yüksekliğe göre kıyıdan zirveye karışım); karada `0.0012` olasılıkla onu parlak bir bölge noktası yapar; rastgele yağmur konumu; üç kollu, spiral açılı ve ince kalınlıklı galaksi konumu; mesafeden ton; rastgele seed. Ardından bu özniteliklerle bir `BufferGeometry` ve bir `ShaderMaterial` kurar (saydam, `depthWrite: false`, toplamalı karıştırma, `uPixel` 1 olmak üzere tüm uniform'lar 0 ile başlar). `frustumCulled = false` olur, çünkü shader, noktaları CPU'nun bildiği sınır kutusunun dışına taşır. Maliyet: 110000 noktayı kurmak biraz zaman alır; bu yüzden `ParticleStage` yalnızca bölüm yakınken kurar. Çağıran taraf geometry ve material'i dispose etmelidir. `Math.random` kullanır, yani her ziyarette farklı bir gezegen çıkar.

### `Ansekai/frontend/src/components/world/particle-stage.tsx` — WebGL tuvali ve kare döngüsü

#### `distance`, `sideShift`, `ramp`
`distance = 5.6` (kamera mesafesi), `sideShift = 0.2` (geniş karelerde küreyi yana ne kadar iteceği), `ramp`, `THREE.MathUtils.smoothstep` fonksiyonudur.

#### `ParticleStage({ progress })`
`progress`, 0..1 arasında bir sayıya ref'tir (kaydırma ilerlemesi, `ScrollWorld` tarafından yazılır). Tuvali tutan `aria-hidden` bir div döndürür.

Bir effect, `IntersectionObserver` ile (`rootMargin: "100% 0px"`, yani bir ekran erken) bekler ve `start` fonksiyonunu bir kez çağırır. `start`:
1. try/catch içinde bir `WebGLRenderer` oluşturur (alpha, antialias yok); WebGL yoksa sessizce durur (küre yok, sayfa yine çalışır).
2. Azaltılmış hareketi kontrol eder. Sahne, `PerspectiveCamera(35)`, bir `THREE.Timer` ve pointer bakış değerlerini kurar.
3. Piksel oranı 1.75 ile sınırlanır. Tuvali tutucuya ekler. Alanı (field) kurar.
4. `resize()`: boyutu, en-boy oranını ve `reach` değerini ayarlar (dar karelerde kamera mesafesi büyür). `setViewOffset`, küreyi geniş karelerde (oran 1.2'nin üstünde) bir yana, uzun karelerde yukarı koyar ve sözcüklere yer bırakır. `uPixel` değerini piksel oranından ve yükseklikten ayarlar.
5. `draw()`: zamanlayıcıyı günceller; `eased`, `progress.current` değerini üstel yumuşatmayla izler (`1 - exp(-delta*6)`), azaltılmış harekette ise 1 kalır (son küre, hareket yok); kamera bakışı pointer'a doğru yumuşar; uniform'ları ayarlar: `uTime` artar, `uFall = eased*6`, `uDisk = ramp(eased, 0.12, 0.42)`, `uGlobe = ramp(eased, 0.56, 0.86)`, `uTurn = eased*2.6 + time*0.05`; kamerayı konumlandırır ve çizer.
6. `loop()`: çizer ve bir sonraki kareyi yalnızca `visible` iken ister.
7. `pointer(event)`: pointer'ı -0.5..0.5 hedefi olarak saklar (window üzerinde passive dinleyici).
8. Bir `IntersectionObserver`, ekran dışındayken döngüyü duraklatır ve geri dönünce yeniden başlatır. Bir `ResizeObserver`, `resize()` çağırır (azaltılmış harekette döngü olmadığı için bir kez de yeniden çizer).
9. `stop`, kareyi iptal eder, gözlemcilerin bağlantısını keser, dinleyiciyi kaldırır, geometry, material ve renderer'ı dispose eder, bağlam kaybını zorlar (GPU bağlamını serbest bırakır) ve tuvali kaldırır.
Cleanup, `nearby.disconnect()` ve `stop()` çalıştırır. `stop` boş bir fonksiyonla başlar, yani `start`'tan önce temizlik yapmak güvenlidir.

### `Ansekai/frontend/src/components/world/particle-stage.module.css`
Tuvalin tutucusu olan `.stage` sınıfını biçimlendirir.

### `Ansekai/frontend/src/components/world/scroll-world.tsx`

#### `cuts`
`[0.2, 0.6]`: metin duraklarının değiştiği kaydırma ilerleme noktaları. İki kesimle üç durak olur, dolayısıyla `stops` üç öğe içermelidir (kod bunu zorlamaz; (belirsiz: açılış sayfası tam üç tane geçiriyor)).

#### `clamp(value)`
Bir sayıyı 0..1 aralığına sınırlar.

#### `ScrollWorld({ stops })`
`stops`, `{ title, text }` listesidir. Uzun bir `section` (iz, track), bir arka plan ve içinde `ParticleStage` ile durakların sıralı bir listesi bulunan sabitlenmiş (sticky) bir alan çizer; sırası `stop`'a eşit olan liste öğesi `current` sınıfını alır. `app/page.tsx` içinde bir kez kullanılır.

Bir effect, `measure()` fonksiyonunu tanımlar ve başlangıçta, `scroll` (passive) ve `resize` olaylarında çalıştırır:
- `passed = clamp(-top / (height - viewportHeight))`, iz içindeki kaydırma ilerlemesi; `progress.current` içine yazılır (bir ref, yani kare başına yeniden çizim yok).
- `arriving` ve `leaving`, bölüm gelirken ve giderken sayfayı karartır; sonuç bölüm üzerinde `--dark` CSS değişkeni olarak yazılır (`arriving * (1 - leaving)`).
- `setStop(geçilen kesim sayısı)` (React state, yalnızca değer değiştiğinde yeniden çizer).
`room`, sıfıra bölmeyi önlemek için `max(..., 1)` kullanır.

### `Ansekai/frontend/src/components/world/scroll-world.module.css`
`.track` (uzun), `.backdrop` (`--dark` ile yönlendirilen koyu katman), `.pin` (sticky), `.field` (tuval alanı), `.stops` ve `.current` sınıflarını biçimlendirir.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `kAccountSteps` | 0, 1000, 2500, 5000, 10000 sent | Hesap için hızlı limitler |
| `kGameSteps` | 0, 500, 1000, 2500 sent | Bir oyun için hızlı limitler |
| yazılabilen en yüksek limit | 100.000 $ (`lib/billing` içindeki `centsOf`) | Bunun üstünde girdi geçersizdir |
| `seenKey` | `ansekai-cookie-notice` | Çerez bildirimi için localStorage anahtarı |
| çerez gecikmesi | 1200 ms | Bildirimi göstermeden önce bekleme |
| `irisEvent` | `ansekai:iris` | Window olay adı |
| `closeMs` / `openMs` / `stuckMs` | 480 / 560 / 8000 ms | İris zamanlamaları |
| Reveal rootMargin | `0px 0px -8% 0px` | Alt kenardan biraz önce tetikler |
| Lenis `lerp` | 0.085 | Kaydırmanın yumuşaklığı |
| Lenis anchor offset | -90 px | Bölüm bağlantıları başlığın üstünde durur |
| `maxDegrees` | 7 | `TiltCard` eğimi |
| `listHeight` | 260 px | Select, bu kadar yer yoksa yukarı açılır |
| Select en küçük genişlik | 140 px | Listenin en küçük genişliği |
| `width` / `height` (renk seçici) | 268 / 340 px | Panelin boyu, yükseklik yeri için bir tahmindir |
| `least` (slider) | yüzde 10 | Bir karşılaştırmada her tarafa kalan yer |
| ok tuşlarının adımı (slider) | yüzde 4 | Bir tutamacın ne kadar oynadığı |
| `slow` (fold) | 420 ms | Açılma ve kapanma |
| `count` | 110000 | Parçacıklar |
| `radius` | 1.3 | Küre yarıçapı |
| `land` | -0.06 | Kara için gürültü eşiği |
| `distance` / `sideShift` | 5.6 / 0.2 | Kamera mesafesi ve yan kaydırma |
| piksel oranı sınırı | 1.75 | Renderer piksel oranı |
| `cuts` | 0.2, 0.6 | Metin durakları için kaydırma noktaları |

## Tuzak olan yerler

- `SpendLimit` kendi `overage` kopyasını tutar. Üst bileşen yeni bir `initial` ile yeniden çizilirse kopya güncellenmez (`useState` yalnızca ilk değeri kullanır). Sıfırlamak için sayfayı yeniden yükleyin ya da bir `key` ekleyin.
- `SpendLimit` sayıları sent cinsindendir, ama girdi dolar cinsindendir. Her zaman `centsOf` ve `centsText` üzerinden geçin.
- `SpendLimit` metin dizeleri burada yalnızca İngilizcedir; çevirileri kullanan `CookieNotice`'tan farklıdır.
- `IrisTransition`, `/api` bağlantılarını, aynı yola giden bağlantıları ve `data-iris="off"` taşıyan bağlantıları atlar. Sekmeleri yerinde değiştiren her bağlantıya `data-iris="off"` ekleyin, yoksa sayfa değişmediği halde mürekkep oynar.
- `IrisTransition` yalnızca bağlıyken (`app/layout.tsx` içinde) dinler. `irisNavigate` onsuz hiçbir şey yapmaz.
- `ReturnAfterSignIn`, kaydedilmiş adresi tüketen `takeReturn()` çalıştırır. Yalnızca bir kez bağlayın; ikinci kopya hiçbir şey görmez.
- `Select`, kendi dışındaki her wheel olayında ve yeniden boyutlandırmada kapanır. `Escape`, altındaki bir pencere açık kalsın diye `stopPropagation` çağırır.
- `ColorPicker`, elin her hareketinde `onChange` çağırır. Geri alınacak adımları olan bir çağıran onları birleştirmelidir; e-posta düzenleyicisi bunu bir grupla yapar.
- `ColorPicker` yalnızca `#5b4bff` gibi renkler verir. `value` da bu biçimde olmalıdır, başka her metin alanda siyah sayılır.
- `ConfirmDialog` var olarak gösterilir. Üst bileşen onu kapandıktan sonra bağlı tutarsa yeniden açılmaz (`showModal` yalnızca bağlanırken çalışır). Koşullu olarak çizin.
- `ParticleStage` ve shader: her öznitelik adı `buildField` ile `vertexShader` arasında eşleşmelidir. Buffer'lar dispose edilmelidir (`stop` içinde yapılır).
- `ScrollWorld`: `stops` sayısı `cuts.length + 1` olmalıdır.
- `Article` derlemede çalışır. İçindeki herhangi bir şey başlık, cookie ya da backend isterse bütün bu sayfaların derlemesi durur; yalnızca kullandığı bir bileşen olsa bile.
- `Choices` resimleri sayfadaki bölüm sırasına göre alır. `lib/pages/worlds.ts` içindeki `theirs` aynı sırada olmalıdır.
- `AppMark`, `dangerouslySetInnerHTML` kullanır; içine yalnızca `lib/known-apps` içindeki sabit SVG girebilir.
- `LegalPage`, node üzerinde bulunamadı döndürür; yasal metin ve satıcı bu dosyadan değil, yönetici kurulumundan gelir.
- Azaltılmış harekete saygı gösterin: `IrisTransition`, `SmoothScroll`, `Slider`, `Fold` ve `ParticleStage` `prefers-reduced-motion` değerini kontrol eder. Yeni hareket kodu da bunu yapmalıdır.

## Nasıl değiştirilir

1. Hızlı bir limit tutarı eklemek: `billing/spend-limit.tsx` içindeki `kAccountSteps` ya da `kGameSteps` değerini düzenleyin (değerler sent cinsinden). Gerçek üst sınıra yine sunucu karar verir.
2. Bir menü simgesi eklemek: `ui/side-menu.tsx` içindeki `icons` nesnesine bir anahtar ve SVG yolu ekleyin (24'lük ızgara, çizgi (stroke) stili), sonra bu anahtarı `game-menu.tsx` ya da `admin-panel.tsx` içindeki `SideMenuItem` öğesinde `icon` olarak kullanın.
3. Bir yasal belge eklemek: anahtarı `LegalDocument`, `legalPaths` ve `lib/legal` içindeki metne ekleyin; adını `legal/legal-page.tsx` içindeki `names` nesnesine ekleyin; regex belirtecini `legal/legal-links.tsx` içine ekleyin; `LegalPage` ve `legalMetadata` çağıran bir `app/<name>/page.tsx` ekleyin.
4. Bilinen bir yapay zeka uygulaması işareti eklemek: `lib/known-apps.ts` içindeki `apps` listesine bir kayıt ekleyin (bir `match` regex, `color`, `name`, `svg`); `AppMark` bunu değişiklik gerektirmeden alır.
5. Küreyi değiştirmek: şekiller ve renkler `world/particle-field.ts` içindeki `buildField` ve shader'larda; kaydırma zamanlaması `ParticleStage.draw` içinde (`ramp` aralıkları) ve `scroll-world.tsx` içindeki `cuts` değerinde durur. `cuts.length + 1` değerini, `app/page.tsx` içinden gönderilen durak sayısına eşit tutun.
6. Sayfalara yeni bir blok türü eklemek: `lib/pages/types.ts` içindeki `Block`'a ekleyin ve `pages/article.tsx` içindeki `Piece`'te çizin. Bütün genişliği istiyorsa `Part` içindeki `isWide`'da da adını verin.
7. Geçiş hızını değiştirmek: `motion/iris-transition.tsx` içindeki `closeMs`, `openMs` değerleri; ve `iris-transition.module.css` içindeki CSS animasyon sürelerini aynı tutun.
