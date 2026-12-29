# frontend-lib — bölüm 1: auth, billing, color, countries, format, hero, i18n, initials, known-apps

## Bu bölüm nedir

`Ansekai/frontend/src/lib`, web sitesinin küçük alet çantasıdır. Frontend bir Next.js uygulamasıdır (oyun geliştiricilerinin giriş yaptığı, oyun oluşturduğu ve ödeme yaptığı panel ile açılış sayfası). **Ansekai**, oyun backend ürününün tamamıdır. **Main**, siteyi, paneli ve ağı çalıştıran tek sunucudur; **node** ise main'e katılan ve oyunları tutan ek bir sunucudur. Frontend, main'in backend'iyle yalnızca HTTP üzerinden konuşur.

Bu bölüm, alet çantasının dokuz dosyasını kapsar:

- `auth.ts` — backend'e "kim giriş yapmış?", "hangi oyunlarım var?" gibi soruları soran sunucu tarafı yardımcıları ve cevapların tipleri.
- `billing.ts` — abonelik, fiyat ve bakiye tipleri ile bunları `$12` ya da `12 December 2026` gibi metne çeviren küçük fonksiyonlar.
- `color.ts`: `#5b4bff` gibi bir rengi tona, güce ve ışığa çevirir, geri de çevirir; bir rengin başka bir renk üzerinde ne kadar okunabildiğini söyler.
- `countries.ts` — alıcının ödeme sırasında seçebileceği ülkelerin listesi ve tarayıcı dilinden ülke tahmini.
- `format.ts` — küçük gösterim yardımcıları: avatar renkleri, "3 hours ago", bayt cinsinden "1.5 MB".
- `hero.ts`: açılış sayfasının başlığının arkasındaki sahneler ve bunlardan birini seçen betik.
- `i18n.ts` — açılış sayfası dışındaki sitenin tüm metinleri, İngilizce ve Türkçe.
- `initials.ts` — resmi olmayan bir hesap için iki harf.
- `known-apps.ts` — MCP üzerinden Ansekai'ye bağlanan yapay zekâ uygulamalarının (Claude, Cursor...) logoları.

Klasördeki diğer dosyalar (`site-data.ts`, `site-fetch.ts`, `kumi/`, ...) bu kılavuzun başka bölümlerindedir. Bu bölüm onları yalnızca bu dosyaların içe aktardığı (import) yerlerde anar.

## Baştan sona nasıl çalışır

Panelin bir sayfası (bir Next.js sunucu bileşeni, server component) sunucuda render edilir. `auth.ts` içindeki yardımcıları çağırır. Bu yardımcılar tarayıcı çerezini (cookie) ve ziyaretçi başlığını backend'e giden bir `fetch` çağrısına kopyalar ve tipli JSON döndürür. Sonra sayfa veriyi istemci bileşenlerine (client components) verir; onlar da göstermek için `billing.ts`, `format.ts`, `initials.ts` ve `i18n.ts` dosyalarını kullanır.

```
browser request  ->  Next.js server page
                       |  getCurrentUser() / getGames() / getGame(id) / getBilling() ...
                       v
                   fetch  ${backendUrl}/api/...   (cookie + x-ansekai-client + secret headers)
                       v
                   backend answers JSON  -> typed value (User, Game, GameDetail, Billing ...)
                       v
        client components: priceText(), dayText(), bytes(), timeAgo(), initials(),
                           knownApp(), dictionaries[language].xxx
```

Bir sayfanın dili: `site-fetch.ts` site ayarlarını okur ve yalnızca `"en"` ya da `"tr"` değerini kabul etmek için `isLanguage()` kullanır. Sayfa sonra `dictionaries[language].<section>` değerini seçer ve bir bileşene `words` olarak verir.

## Dosyalar

### `Ansekai/frontend/src/lib/auth.ts` — backend cevap tipleri ve sunucu tarafı veri çekiciler (fetchers)

İlk satır `import "server-only"` olduğu için Next.js bu dosyayı tarayıcı koduna paketlemeyi reddeder. `next/headers` içinden `cookies` ve `headers`, `next/navigation` içinden `redirect`, `billing.ts` içinden `Billing` tipi, `site-fetch.ts` içinden `backendHeaders` ve `backendUrl`, `plans.ts` içinden `OwnPlan` tipi içe aktarılır.

#### `type User`
`/api/auth/me` tarafından döndürülen, giriş yapmış hesap. Alanlar: `id`, `email`, `displayName`, `avatar` (resmin adresi ya da null), `plan` (id, ya da yönetici herkes için tüm limitleri kaldırmışsa `"unlimited"`), `planInfo` (bir `OwnPlan`: ad, aylık fiyat, daha pahalısının satılıp satılmadığı ve limitleri; artık kimsenin satın alamadığı bir plan için de. `plans.ts` içindeki `ownPlan` ile okuyun), `gameLimit` (null, limit yok demektir), `isAdmin`, `adminPath` (yalnızca yönetici alır; yönetici sayfası gizli bir yoldadır), `lockedGames` (planın oyun limitini aşan, durdurulmuş oyunlar), `lockedByPayment` (son abonelik iptal yüzünden değil, ödeme başarısız olduğu için bitti), `paymentFailed` (Paddle ödemeyi alamadı; Paddle ödeme şirketidir), `hold` (null, ya da `{status: "suspended" | "banned", until}`; `until` null ise süresiz), `hasPassword` (yalnızca `/api/auth/me` söyler; yalnızca Google ile giriş yapan hesapta yoktur).

#### `type Game`
Oyun listesinin bir satırı: `id`, `name`, `locked` (isteğe bağlı; oyun limitinin üstünde, yani durdurulmuş ve ayarları değiştirilemez), `createdAt`, `region` (bir kez seçilir; oyun o bölgedeki bir sunucuda kalır), `down` (oyunu tutan sunucu cevap vermeyi bıraktı), `pending` (sunucusu oyunu henüz almadı; main bir süre denemeye devam eder).

#### `type Region`
`{ name, servers, healthy, probe }`. `servers` bölgedeki sunucu sayısı, `healthy` cevap veren sunucu sayısıdır. `probe`, tarayıcının ping süresi ölçebileceği sağlıklı bir sunucu adresidir; boş string sitenin kendisi, null ise hiçbirinin cevap vermediği anlamına gelir.

#### Modül ayar tipleri
Bunlar bir oyunun "modüllerinin" (her modül oyun backend'inin bir özelliğidir: auth, data, realtime, plugins, storage, cache, content) ayarlarını anlatır. Backend'in gönderdiği JSON'u yansıtırlar.
- `ModuleMode` — `"http" | "websocket" | "webtransport" | "tcp" | "udp"`: istemcilerin modüle nasıl bağlandığı.
- `ModuleDelivery` — `"reliable" | "reliable_unordered" | "sequenced" | "unreliable"`: paketlerin nasıl teslim edildiği.
- `ModuleEncryption` — `"chacha20_poly1305" | "aes_256_gcm" | "aes_128_gcm" | "aes_256_gcm_siv" | "aes_128_gcm_siv" | "aria_256_gcm"`.
- `ModuleKeyExchange` — `"tls" | "ml_kem_512" | "ml_kem_768" | "ml_kem_1024"`: oturum anahtarının nasıl kararlaştırıldığı (ML-KEM, kuantum sonrası (post-quantum) bir yöntemdir).
- `BrowserMode` — `"webtransport" | "websocket"`: bir tarayıcının kullanabileceği yöntem.
- `RateRule` — `{scope: "ip" | "any", windowSeconds, maxRequests, blockSeconds}`: tek bir hız sınırı (rate-limit) kuralı.
- `ModuleToken` — `{type: "opaque" | "jwt_hs256" | "jwt_eddsa" | "paseto_v4_public", days, publicKey}`: giriş token'larının türü ve ömrü.
- `ModuleLimits` — `{rules: RateRule[], allow: string[], block: string[]}`: hız kuralları ile izin ve engel listeleri.
- `ModuleConfig` — `mode`, `delivery`, `encryption`, `keyExchange`, `sdkAccess`, `exclusive` (şu anda yalnızca bu bağlantı cevap verir), `exclusiveFrom` (bunun başladığı an; şimdiden sonra olabilir ya da null), `browser` (modül TCP ya da UDP üzerindeyken tarayıcının kabul ettikleri, denediği sırayla), `limits`.
- `DataAccess` — `"private" | "public" | "server"`; `DataSettings` — isteğe bağlı `defaultAccess` ve anahtar başına erişimi tutan bir `keys` haritası.
- `RealtimeAccess` — `"public" | "players" | "shared" | "server"`; `RealtimeSettings` — isteğe bağlı `defaultAccess` ve bir `paths` haritası.
- `StorageAccess` — `"private" | "players" | "public"`.
- `FileRoad` — `"auto" | "http" | "websocket" | "webtransport"`: dosya baytlarının gittiği yol. `auto`, storage modülünün bağlantısını izler.
- `StorageSettings` — isteğe bağlı `playerUploads`, `maxFileSize`, `defaultAccess`, `maxFilesPerPlayer`, `fileRoad`.

#### `type GameDetail`
`Game` artı `apiKey`, `modules` (yedi modülü içeren bir nesne: `auth` (config artı `token`), `data` (artı `settings`), `realtime` (artı `settings`), `plugins`, `storage` (artı `settings`), `cache`, `content`), `authMethods` (`emailPassword`, `guest`, `guestDays` yani o kadar gündür görülmeyen misafirlerin silindiği gün sayısı ve 0 onları tutar, `google`, `googleClients`) ve `sdks` (isim listesi).

#### `backendRequest()` (özel, async)
Her backend çağrısının başlıklarını (headers) hazırlar: `cookie` bu isteğin tam çerez string'idir; buna ek olarak `x-ansekai-client` başlığı için `backendHeaders(...)` ne döndürürse o eklenir (özel sunucunun belirttiği gerçek ziyaretçi adresi ve backend'in buna inanmasını sağlayan gizli anahtar). İstek kapsamlı (request-scoped) durumu okuduğu için yalnızca bir istek render edilirken çalışır. Aşağıdaki her veri çekici tarafından çağrılır.

#### `getCurrentUser(): Promise<User | null>`
`GET /api/auth/me` çağrısını yapar. İstekte hiç çerez yoksa backend'i çağırmadan null döndürür. OK olmayan bir cevap ya da fırlatılan herhangi bir hata da null verir (asla fırlatmaz). `cache: "no-store"` olduğundan asla önbelleğe alınmaz. `app/login/page.tsx`, `app/dashboard/layout.tsx`, `app/dashboard/page.tsx` ve plan sayfaları tarafından kullanılır. Çağırana göre null "giriş yapılmamış" demektir.

#### `getBilling(): Promise<Billing>`
`GET /api/billing` çağrısını yapar. OK olmayan bir cevapta ya da hatada `{ enabled: false }` döndürür, yani "ödemeler kapalı". Dolayısıyla bir backend arızası "Paddle yok" gibi görünür. Plan, ödeme (checkout), hesap, bakiye ve oyun ayarları sayfalarında kullanılır.

#### `type PlanRequest`
Yöneticiye yapılan bir plan isteği: `id`, `kind` (`"individual" | "company"`), `name`, `company`, `plan`, `purpose`, `message`, `status` (`"pending" | "approved" | "rejected"`), `createdAt`, `decidedAt` (ya da null).

#### `getCosts(): Promise<Costs | null>`
Hesabın oyunlarının içinde bulunulan ayda ne tuttuğu, `GET /api/costs` cevabı. Backend reddederse ya da ulaşılamazsa null. Tipler `costs.ts` içindedir.

#### `getPlanRequest()`
`GET /api/plan-requests` çağrısını yapar. `{ open, request }` döndürür: yöneticiden plan isteyen formun açık olup olmadığı ve bu hesabın en son isteği. Hatada `{ open: false, request: null }` döndürür. `plans/apply` ve `plans/checkout` sayfalarında kullanılır.

#### `getGames(): Promise<Game[]>`
`GET /api/games` çağrısını yapar ve `body.games` döndürür. Yukarıdakilerden farklı olarak cevap OK değilse `Error("Loading games failed with <status>")` **fırlatır**. Dashboard, hesap, ödeme (checkout) ve "down" sayfasında kullanılır.

#### `getRegions()`
`GET /api/regions` çağrısını yapar. `{ regions: Region[], default: string }` döndürür (yeni bir oyun, kullanıcının seçtiği bölgedeki bir sunucuda açılır; `default` önceden seçili olandır). OK olmayan cevapta boş liste ve boş default döndürür. Ağ hatası burada yakalanmaz, **fırlatılır**. `app/dashboard/page.tsx` içinde kullanılır.

#### `getGame(id): Promise<GameDetail | null>`
`GET /api/game?id=<id>` çağrısını yapar (id, `encodeURIComponent`'ten geçer). 404 ya da 401 null verir (bu hesap için böyle bir oyun yok). 503, oyunun sunucusunun kapalı olduğu ya da oyunu henüz almadığı anlamına gelir: fonksiyon `redirect("/dashboard/games/<id>/down")` çağırır, bu da Next'in yönlendirme hatasını fırlatır, yani çağıran hiçbir değer almaz. Diğer her OK olmayan durum `Error("Loading the game failed with <status>")` fırlatır. `app/dashboard/games/[gameId]/` altındaki her sayfada kullanılır.

#### `type OAuthRequest`
Onay (consent) sayfasının gösterdiği şey: `client` (`name`, `uri`, `logo`, `redirectHost`), `scopes` (string listesi), `games` (kullanıcının seçebileceği `{id, name}` listesi), `previous` (önceki izin: `{scopes, games}`; games null ise hepsi demektir, hiç yoksa null), `user` (`email`, `name`). Buradaki OAuth, bir programın (MCP üzerinden bir yapay zekâ asistanı gibi) kullanıcının hesabını kullanmak için izin istediği giriş akışıdır.

#### `getOAuthRequest(id)`
`/connect` onay sayfası için. İstekte çerez yoksa ya da `id`, `/^[0-9a-f-]{36}$/` ile eşleşmiyorsa backend'i çağırmadan null döndürür (UUID biçimi; bu aynı zamanda tuhaf karakterleri URL'nin dışında tutar). Aksi halde `GET /api/oauth/request?id=<id>` çağrılır; OK olmayan cevap null verir. Ağ hatalarını yakalamaz. `app/connect/page.tsx` içinde kullanılır.

### `Ansekai/frontend/src/lib/billing.ts` — para ve abonelik tipleri ile metin yardımcıları

`plans.ts` içinden `freePlan`'i ve `Plan` tipini içe aktarır. Saf fonksiyonlardır, ağ yoktur. Sunucuda ve tarayıcıda kullanılabilir.

#### `type Interval`
`"month" | "year"`.

#### `type Subscription`
Backend'in tuttuğu haliyle bir Paddle aboneliği: `id`, `status` (`"active" | "trialing" | "past_due"`), `plan`, `planName`, `interval`, `cents` ve `currency` (gerçekte ne tuttuğu; bu, planın şimdi satıldığı fiyattan farklı olabilir, Paddle'a sorulana kadar yoktur), `periodEndsAt`, `cancelAt` (dönemin sonunu bekleyen bir iptal), `paidPlan`, `paidPlanName` ve `paidUntil` (daha ucuz bir plana geçildikten sonra `paidUntil` tarihine kadar ödenmiş olan daha pahalı bir plan; ikisi de null olabilir).

#### `type Offer`, `type Offers` ve `type Intervals`
`Offer` = Paddle'ın bir planı şu anda sattığı şey: `cents`, `currency` ve isteğe bağlı bir `trial` (`{interval: "day"|"week"|"month"|"year", frequency}`). Backend bunu Paddle'dan okur, böylece site ödeme ekranından farklı bir fiyat göstermez. `Offers` = plan -> interval -> `Offer` şeklinde kısmi bir harita. `Intervals` = plan -> satın alınabildiği aralıklar şeklinde kısmi bir harita; Paddle kodu olmayan bir planınki yoktur.

#### `type UsageCharge`
Planın kredisinin üstündeki kullanım; her hafta ve iptalden önce tahsil edilir. Alanlar: `at`, `cents`, `status` (`"charged" | "waiting" | "failed" | "uncollectible" | "unsure"`), `reason` (`"week" | "cancel" | "end"`), `months` (bunun ne kadarının hangi aya ait olduğu), `refundedCents` (Paddle'daki iadeler ve itirazlı ödeme iadeleri, chargeback), `fromBalance` (karttan değil bakiyeden ödendi).

#### `type Overage`
Hesabın bu ay nerede durduğu, cent cinsinden: `credit` (planın ödediği), `used`, `overage`, `reached`, `limit` (hesabın limiti, asla oyunların toplamının altında olmaz), `gamesLimit`, `chargeable` (ücretli bir abonelik çalışıyor; abonelik yoksa limitler hiçbir şeye izin vermez), `byBalance` (hiç abonelik yok: Solo'da ve hediye edilen bir planın üstünde bakiye öder; eski bir sunucunun cevabında yoktur), `unpaid` (kartın reddettiği tahsilatlar ve chargeback'ler; 0'dan büyükken planın üstünde hiçbir şey yok), `takenBack` (bunun banka üzerinden geri dönen kısmı), `asking` (Paddle bunun bir tahsilatına henüz yanıt vermedi), `games` (oyun başına `{id, name, limit}`).

#### `centsText(cents)`
`money(cents / 100)`. Örnek: `centsText(1250)` `"$12.50"` verir. `components/billing/spend-limit.tsx` içinde kullanılır.

#### `centsOf(text)`
Kullanıcının dolar alanına yazdığını tam cent'e çevirir. Boş ya da yalnızca boşluktan oluşan metin 0 sayılır. Virgül nokta gibi ele alınır (`"1,5"` -> 1.5). Sonlu bir sayı değilse, negatifse ya da 100000 dolardan büyükse null döndürür. Aksi halde `Math.round(value * 100)`. Örnek: `centsOf("2.5")` = 250, `centsOf("abc")` = null. `spend-limit.tsx` içinde kullanılır.

#### `pausedNote`
Sabit bir string: "Online purchases are paused for now. Contact us and we will set up {plan} for your account." Ödemeler kapalıyken ve yönetici not yazmamışken gösterilir. `{plan}`, çağıranlar tarafından `replaceAll` ile değiştirilir (bakiye sayfası "a balance" kullanır). Ödeme formunda, bakiye sayfasında ve yönetici ödemeler sekmesinde kullanılır.

#### `type Billing`
Bir birleşim (union). `{ enabled: false, note? }` — ödemeler kapalı; `note`, yöneticinin ödeme ekranı için yazdığı metindir (boş ya da eksikse `pausedNote` kalır). `{ enabled: true, environment: "sandbox" | "production", clientToken, intervals (plan -> satılan interval listesi), offers (Paddle'a ulaşılamadığı sürece null, bu durumda sitenin kendi fiyatları gösterilir), subscription (ya da null), otherSubscriptions (onun yanında çalışan başkaları), charges, overage, balance }`. Geri kalanını okumadan önce her zaman `enabled` kontrol edilmelidir.

#### `type Balance`
Önceden ödenmiş para (Solo plan oyunları bunu planlarının üstündeki bölgeler için harcar). `cents` (kullanım bunu aştıysa sıfırın altında), `stopRegionsCents` (ücretsiz olanların üstündeki bölgeler, bakiye bu seviyeye düştüğünde yeni oda almaz), `stopGameCents` (oyun bu seviyede yeni hiçbir şey almaz; çalışanlar kalanla biter), `amounts` (hazır tutarlar), `minCents` ve `maxCents` (aradaki herhangi bir tutar yazılabilir), `topups` (`{at, cents, refundedCents}`), `gifts` (`{at, cents}`, yöneticinin verdiği, kimsenin ödemediği).

#### `monthsInYear` (özel)
Sabit `10`. Bir yıl on ay tutar (iki ay bedavadır). Yalnızca Paddle fiyatının olmadığı zaman için bir tahmindir.

#### `buyable(plan, interval, intervals)`, `shownInterval(plan, wanted, intervals)`
Bir planın bir aralık için satın alınıp alınamayacağı: ücretsiz olan her zaman, `intervals` null iken de (ödemeler kapalı, liste fiyatlarından başkası yok) hepsi. `shownInterval` bir kartın gösterdiği aralıktır: yıllık satılmayan bir plan ayını korur, hiç satılmayan bir plan, örneğin birinde hâlâ duran ama satıştan kalkmış olan, aylık fiyatını gösterir. Onu `billing.test.ts` sınar.

#### `money(amount, currency = "USD")`
`Intl.NumberFormat("en-US", {style: "currency"})` ile biçimlendirir. Tam sayılar ondalık göstermez, diğerleri iki basamak gösterir (`minimumFractionDigits: amount % 1 === 0 ? 0 : 2`). Örnek: `money(12)` = `"$12"`, `money(12.5)` = `"$12.50"`.

#### `priceText(plan, interval, offers?)`
Paddle'ın `offers[plan][interval]` değeri varsa onun cent ve para birimini biçimlendirir. Yoksa planın kendi fiyatı (`plan.cents`), bir yıl on ay olarak. `plan`, `id` ve `cents` taşıyan bir plandır. Açılış sayfasının kartlarında, plan seçicide ve ödeme formunda kullanılır.

#### `twelveMonthsText(plan, offers?)`
Bir yılın ay ay ne tutacağı (aylık fiyatın 12 katı); yıllık fiyatın yanında üstü çizili gösterilir. Biliniyorsa Paddle aylık teklifini kullanır, yoksa `plan.cents`'in on iki katını.

#### `trialText(trial)`
Deneme yoksa `""` döndürür, varsa `for <frequency> <interval>` döndürür; frequency 1 değilse sonuna `s` eklenir. Örnekler: `for 14 days`, `for 1 month`. Yalnızca İngilizce.

#### `everyText(interval)`
`"per year"` ya da `"per month"`.

#### `dayText(iso)`
Bir ISO tarihini `en-GB` ve UTC saat dilimiyle `12 December 2026` olarak biçimlendirir. Null için `""` döndürür. Abonelik kartında ve bakiye görünümünde kullanılır.

### `Ansekai/frontend/src/lib/color.ts`: renkler ve ne kadar okunabildikleri

Hiçbir şey içe aktarmayan saf fonksiyonlar. Dışarıda bir renk her zaman küçük harflerle `#rrggbb` gibi bir metindir. `components/ui/color-picker.tsx` ve bir oyunun e-posta düzenleyicisi (`app/dashboard/games/[gameId]/mail/[templateId]`) kullanır.

#### `type Hsv`
`{ h, s, v }`: 0 ile 360 arasında ton, 0 ile 1 arasında güç (doygunluk) ve ışık (parlaklık). Bir el, alanda ve çizgide rengi böyle seçer.

#### `isHex(text)`
`#` ve `0-9` ile `a-f` arasından altı işaret için doğrudur. Büyük harfler ve `#fff` kısa biçimi reddedilir, önce küçük harfe çevirin.

#### `channels(hex)`, `light(hex)` (özel)
0 ile 1 arasında kırmızı, yeşil ve mavi; ve bir rengin gerçekte verdiği ışık (web kurallarındaki göreli parlaklık).

#### `fromHsv(hsv)` ve `toHsv(hex)`
Bir yönde ve öbür yönde çeviri. Grinin tonu, siyahın gücü yoktur, ikisi de 0 olur. Renk olmayan bir metin siyah olur.

#### `contrast(one, other)`
Bir rengin diğerinin üzerinde ne kadar okunabildiği, 1'den (hiç) 21'e (beyaz üzerinde siyah) kadar. Sunucu aynı hesabı `backend/src/game_mail/filling.cpp` içinde yapar ve kod taşıyan bir e-postada kimsenin okuyamayacağı sözleri bununla reddeder.

#### `lettersOn(color)`
Bir rengin üzerindeki harflerin rengi: koyu `#17151f` ya da beyaz, hangisi daha iyi okunuyorsa.

### `Ansekai/frontend/src/lib/countries.ts` — alıcı ülkeleri

#### `countryCodes`
246 adet ISO 3166 iki harfli kodun salt okunur dizisi (`as const`), A'dan Z'ye sıralı; Paddle'ın alıcı adresi olarak kabul edebildiği ülkeler. Paddle neredeyse her yerde satış yapar; yapamadığı birkaç ülke listede yoktur: Küba, İran, Kuzey Kore ve Suriye (yorum satırına göre). `guessCountry` ve ödeme formunun ülke listesinde kullanılır.

#### `guessCountry(): string`
Alıcının ülkesini `tr-TR` gibi tarayıcı dillerinden tahmin eder. `navigator.languages` değerini (ya da `[navigator.language]`) alır, her etiketin tireden sonraki kısmını alır, büyük harfe çevirir ve böyle bir kısmı olan ilk etiketi seçer. Sonra yalnızca o tek bölge `countryCodes` içinde aranır: listedeyse döndürülür, değilse `"US"` (sonraki diller denenmez). `navigator` yoksa (sunucu tarafı render) ya da hiçbir etiketin bölgesi yoksa `"US"` döndürür. Alıcı yine de değiştirebilir. `app/dashboard/plans/checkout/checkout-form.tsx` içinde kullanılır. Sınır durum: bölgesiz bir dil etiketi (`"en"`) hiçbir şey vermez ve `"US"` değerine düşer.

### `Ansekai/frontend/src/lib/format.ts` — küçük gösterim yardımcıları

#### `tones` (özel)
Avatarlar için kullanılan yedi pastel hex rengi.

#### `timeSteps` (özel)
Yıldan dakikaya kadar birimler ve saniye karşılıkları (yıl 31536000, ay 2592000, gün 86400, saat 3600, dakika 60).

#### `relativeTime` (özel)
"yesterday" gibi sözcükler veren tek bir `Intl.RelativeTimeFormat("en", {numeric: "auto"})`.

#### `playerName(player)`
`player.email`; misafir için (e-posta yok) `Guest ` artı id'nin ilk 8 karakteri. Veri tarayıcısında, plugin editöründe ve kullanıcı listesinde kullanılır.

#### `toneOf(text)`
Metnin karakter kodlarını toplar ve `tones[sum % 7]` seçer. Aynı metin her zaman aynı rengi alır. Liste sayfalarında (loops, data, worlds, users, plugins, files) kullanılır.

#### `timeAgo(date)`
Null/boş için `"Never"`. Aksi halde şimdiye göre saniyeyi hesaplar (negatif = geçmiş) ve `timeSteps` içinde kendisinin en az kadar büyük olduğu ilk adımı bulur, sonra `Math.round(seconds / size)` değerini o birimde biçimlendirir, örneğin "3 hours ago", "yesterday". Bir dakikanın altı `"Just now"` verir. Gelecek tarihler "in 2 days" tarzı metin verir. Geçersiz tarih string'leri NaN karşılaştırmaları üretir ve "Just now" ile biter (özel olarak ele alınmaz).

#### `typeOf(value)`
Bir JSON değerini oyun geliştiricileri için adlandırır: dizi `"list"`, null `"null"`, nesne `"object"`, string `"text"`, diğerleri JS `typeof` değerini korur (`number`, `boolean`...). Veri tarayıcısında ve `kumi/import.ts` içinde kullanılır.

#### `byteUnits` (özel)
GB 1e9, MB 1e6, KB 1e3. Bilerek ondalık (decimal) birimler.

#### `bytes(value)`
İnsan okuyabilir boyut. Binlik kullanır, böylece bir megabayt plan sayfasıyla uyuşur. Bir birimin yüzde 99,95'inde ya da üstünde olan değer zaten o birim olarak okunur (böylece 999.8 MB "1000 MB" olmaz). Bir ondalık basamak gösterir, sondaki `.0` kaldırılır ve birimin 100 ya da daha fazlasında hiç ondalık gösterilmez. 1 KB'ın altı `"<n> B"` verir. Örnekler: `bytes(1500000)` = `"1.5 MB"`, `bytes(500)` = `"500 B"`.

### `Ansekai/frontend/src/lib/hero.ts`: açılış sayfasının başlığının arkasındaki sahneler

Sahne, bir resim ve tam o resimle başlayan bir videodur; üstündeki sözlerin renkleri de onunla gelir. Üçü siteyle birlikte gelir; yönetici, yönetim tarafının Landing sayfasında başkalarını ekler, bazılarını gizler ve sıralarını belirler. Bu dosya kaydedileni sayfanın çizeceği hale getirir. İçinde React de istek de yoktur: onu `app/page.tsx`, `components/site/hero-scene.tsx` ve `app/[admin]/admin-hero.tsx` kullanır, `site-fetch.ts` ondan bir tip alır.

#### Tipler `SceneFiles`, `Scene`
Sayfanın ihtiyacı olan şey. `SceneFiles` bir resim (`still`) ve ona ait videolardır (`src` ve isteğe bağlı `type`). `Scene`: `id`, `alt` (ne gösterdiği), `focus` (pencere resimden darken nerenin görünür kalacağı, soldan yüzde olarak), `colors` (`sky` resim gelene kadar arkasında durur, `shade` sözlerin arkasındadır, ayrıca `title` ve `text`), `wide` ve `tall` ya da null.

#### Tipler `SavedScene`, `HeroOrder`, `SavedHero`
Sunucunun sakladığı şey. Bir `SavedScene`'in `id`'si ve `shown` değeri vardır; yöneticinin eklediği bir sahnede ayrıca `words` (`light` ya da `dark`), `sky`, `focus`, iki dilde `alt` ve dosyalarının id'leri bulunur: `wide`, `wideStill` ve dikey hali varsa `tallStill` ile birlikte `tall`. `HeroOrder`, `turn` (sırayla) ya da `random`'dır. `SavedHero`, `{ order, scenes }` biçimindedir ve ikisi de isteğe bağlıdır: yönetici bir şey değiştirmediyse boştur.

#### `heroTall`
`(max-width: 44rem) and (orientation: portrait)`: dikey dosyaları alan pencereler.

#### `light`, `dark`, `builtIn` (özel), `builtInScenes`
`light` ve `dark`, eklenen bir sahnenin üstündeki sözler için iki renk takımıdır. `builtIn`, sitenin kendi sahnelerini iki dildeki metinleri ve her biri için seçilmiş renkleriyle tutar: `fjord` (kuzey ışıkları altında bir liman), `valley` (karda bir kale, bir gemi, bir yarış pisti ve bir roket) ve `cave` (gün doğumunda bir buz mağarası). Dosyaları `public/landing/hero/` içindedir, adları `<id>-wide` ve `<id>-tall`'dır. `builtInScenes` bu id'lerin listesidir.

#### `isId(value)`, `fileOf(id)`, `sceneOf(saved, language)` (özel)
`sceneOf`, bir `SavedScene`'den bir `Scene` yapar. Sitenin kendi sahnesinde yollar id'den çıkar: resim WebP'dir, yatay video hem AV1 (`.av1.mp4`) hem H.264 olarak, dikey video H.264 olarak gelir. Eklenen bir sahnede her dosya `/api/site/hero?id=<id>` adresidir. Sunucu yalnızca eksiksiz sahneleri saklar, ama bu değerler sayfaya olduğu gibi girdiği için bir kez daha bakılır: UUID olmayan bir id ya da `#` ve altı hex harften oluşmayan bir `sky` null verir. `focus` 0 ile 100 arasında tutulur. Eksik bir metnin yerine öteki dildeki geçer.

#### `savedScenes(hero)`
Yöneticinin seçebileceği bütün sahneler, kaydedilen sırayla. Bu sürümde artık olmayan bir site sahnesi listeye girmez. Güncellemeyle gelen bir sahne sonda durur; henüz bir şey kaydedilmediyse gösterilir, yönetici kendi seçimini yaptıysa gizlidir.

#### `heroScenes(hero, language)`
Ziyaretçinin görebileceği sahneler: gösterilenler, `Scene` olarak. Her zaman en az bir tane vardır; geriye hiçbiri kalmazsa sitenin ilk sahnesi. Çağıran: `app/page.tsx`.

#### `sceneToShow(saved, language)`
Kaydedilmiş tek bir sahne, `Scene` olarak, ya da null. Yönetim tarafı önizlemeleri için kullanır, gizli sahneler için de.

#### `heroStyle(scenes)`
Metin olarak CSS. Hangi sahnenin gösterildiğini bölümün `data-hero` özniteliği söyler ve her sahne için iki kural vardır: `--hero-sky`, `--hero-shade`, `--hero-title`, `--hero-text` ve `--hero-focus` değişkenleri ile onun `<picture data-scene>`'ini gösteren kural. İlk sahne, bölümde `data-hero` yokken de geçerlidir; bu, betik çalıştırmayanlar içindir.

#### `heroPick(scenes, order)`
Metin olarak bir betik. İçinde durduğu bölümde, ondan hiçbir şey çizilmeden çalışır:

1. Bu sekmenin son sahnesini `sessionStorage`'dan (`hero`) okur. Cookie konmaz. Depolamayı engelleyen bir tarayıcı her seferinde baştan başlar.
2. `turn` ile listedeki sonrakini, `random` ile son gösterilen dışında herhangi birini alır.
3. Id'yi saklar, bölümün `data-hero` özniteliğine yazar ve o sahnenin resmi için yüksek öncelikli bir `<link rel="preload">` ekler; `heroTall` uyuyorsa dikey olanı. Ötekilerin resimleri hiç yüklenmez.

Liste betiğe JSON olarak ve her `<` kaçışlanmış halde girer, böylece hiçbir değer betiği kapatamaz.

### `Ansekai/frontend/src/lib/i18n.ts` — sitenin İngilizce ve Türkçe metinleri

Büyük bir veri dosyası. İki dil için açılış sayfası dışındaki her metni tutar. Açılış sayfası metinleri başka yerdedir (`landing.ts`).

#### `type Language`
`"en" | "tr"`.

#### `languages`
`[{id: "en", label: "English"}, {id: "tr", label: "Türkçe"}]`, dil seçiciler için (kurulum sihirbazı, setup wizard).

#### `english` (özel sabit)
İngilizce sözlük nesnesi. Üst düzey bölümleri:
- `login` — giriş ve kayıt formu: `errors` (`invalid_credentials`, `email_taken`, `rate_limited`, `wrong_code` gibi backend hata kodlarından mesajlara bir harita), `tabs`, etiketler, `legalNames` (şartlar, gizlilik, iadeler), ön kayıt metinleri (`pre*`), ikinci adım (kimlik doğrulayıcı uygulama kodu, TOTP) metinleri `second*`, e-posta kodu adımı `code*` ve şifremi unuttum metinleri.
- `setup` — ilk çalıştırma kurulum sihirbazı: dil, yönetici hesabı, e-posta doğrulama, erişim modu (`local` ya da `public`), açılış sayfası anahtarı, unlimited anahtarı, main ya da node rolü, bir kodla ağa katılma (`joinCode`, `invalid_code`, `wrong_join_code`, `main_unreachable`, `name_removed`, `protocol_unsupported` hataları), `members`, `region`, kurulum kodu (`setupToken`, `setupTokenHint`, `wrong_setup_token` hatası).
- `admin` — yönetici paneli, en büyük bölüm. Şunların metinlerini içerir: yönetici e-posta değişikliği (`adminEmail*`), ödemeler ve Paddle (`payments*`, `prices*`, `trial*`, `planRequestsSwitch`), metrikler (`metrics*`), ikinci faktör (`second*`), uyarılar (`alerts*`), yasal bilgiler (`legal*`), sunucu adı ve bölgesi, katılım kodları (`addServer*`, `code*`, `codeErrors`), yeni ortak anahtarlar (`renew*`), sunucuların veritabanları (`database*`), ScyllaDB girişi (`scylla*`), üyeler arası çağrılar (`transport*`, tcp, quic, http için `[name, description]` çiftlerinden oluşan `transports` haritası), üyeler (`roles`, `statuses`), kullanıcılar ve askıya almalar (`userStatuses`, `holdTitle`, `holdText`), istatistikler, dokümanlar (`docsWords`), sürümlerin kademeli dağıtımı (rollouts, `rollout*`), sunucu kaldırma, açılış sayfası ve erişim anahtarları, açılış sayfasının başlığının arkasındaki videolar (`hero`), ön kayıtlar (`preWords`), plan istekleri (`planRequestWords`), hediye planlar (`gift*`), gelir (`revenueWords`), operasyonlar (`operationWords`), olaylar (`incidentWords`) ve açılış sayfası editörü: `fields` (açılış sayfası editöründeki her alanın etiketi, bir harita) ve `sections` (hero, pricing, faq, footer gibi her açılış bölümünün etiketi; "Tsunagi" ve "Kura" adlarını içerir).
- `lost` — 404 ve hata sayfaları: başlıklar, metinler ve bağlantı kartları (home, panel, docs, retry).
- `cookies` — çerez bandı (yalnızca giriş çerezleri, izleme yok).
- `connect` — OAuth onay sayfası: `{app}` içeren başlık, `groups`, metinler ve `scopes`; kapsam adlarından (`games:read`, `games:write`, `code:read`, `code:write`, `code:publish`, `code:delete`, `data:read`, `data:write`, `players:read`, `players:write`, `metrics:read`, `logs:read`) sade sözlerle açıklamalara bir harita.
- `dashboard` — panel kabuğu: gezinme adları (games, plan, balance, account, admin, sign out), kilitli oyunlar ve başarısız ödemeler için bantlar (`gamesLocked`, `gamesLockedPayment`, `paymentFailed`, `payAgain`, `gameLocked`, `keepOpen`, `keepOpenFailed`) ve askıya alma metinleri `suspended`, `until`, `forGood`.

Yer tutucular (placeholders): metinler `{name}` tarzı işaretler kullanır (`{app}`, `{email}`, `{count}`, `{until}`, `{date}`, `{terms}`, `{privacy}`, `{calls}`, `{average}`). i18n dosyası bunları değiştirmez; metni gösteren bileşen yapmalıdır (örneğin `replaceAll` ile).

Çalışma anında string'lerle indekslenen haritalar `as Record<string, string>` (ya da `Record<string, [string, string]>`) olarak yazılır. Bu, tipi genişletir, böylece değişken anahtarlı bir arama derlenir. Örnekler: `trialUnits` (day, week, month, year -> tekil/çoğul çifti), `priceIntervals`, `roles`, `statuses`, `userStatuses`, `holdTitle`, `rolloutStates`, `rolloutMember`, `rolloutProgress`, `setupErrors`, `transports`, `fields`, `sections`, `connect.scopes`.

#### `type Dictionary`
`typeof english`. Her dilin şekli. Türkçe nesne `Dictionary` olarak tiplendiği için, Türkçede bir anahtar eksikse ya da fazladan bir anahtar varsa derleyici hata verir. Yani ana dil İngilizcedir.

#### `turkish` (özel sabit)
Türkçe sözlük, `english` ile aynı şekilde. `Dictionary` olarak tiplenmiş.

#### `dictionaries`
`Record<Language, Dictionary>` = `{ en: english, tr: turkish }`. Dış kodun metinlere ulaşmasının tek yolu. `app/login/page.tsx` içinde `dictionaries[site.language].login`, `app/dashboard/layout.tsx` ve oyun layout'unda (`.dashboard`), `app/setup/setup-form.tsx`, yönetici panelinde ve `components/site/use-language.ts` içinde bu şekilde kullanılır.

#### `isLanguage(value): value is Language`
Tip koruyucu (type guard): yalnızca `"en"` ya da `"tr"` için true. `site-fetch.ts` (kötü bir değerde `"en"` değerine dönmek için) ve 404 ile hata sayfalarına yazıları (`.lost`) veren `use-language.ts` tarafından kullanılır.

### `Ansekai/frontend/src/lib/initials.ts` — avatar için harfler

#### `initials(name, email)`
`name` kullanılır, ad boşsa e-posta. Boşluk, `@`, `.`, `_` ve `-` üzerinden böler, boş parçaları atar. İki ya da daha fazla parça varsa ilk ikisinin ilk harfini alır; tek parça varsa onun ilk iki harfini; hiç yoksa `"?"` verir. Sonucu büyük harfe çevirir. Örnekler: `initials("Ada Lovelace", "")` = `"AL"`, `initials("", "bob@example.com")` = `"BE"`, `initials("", "")` = `"?"`. `app/dashboard/layout.tsx` ve `account/profile-card.tsx` içinde kullanılır.

### `Ansekai/frontend/src/lib/known-apps.ts` — yapay zekâ uygulamalarının logoları

Onay sayfasında ve "Connected apps" bölümünde hangi uygulamanın bağlandığını gösterir. İkonlar Lobe Icons 1.104.0'dan (MIT), Zed, JetBrains, Raycast ve Warp için Simple Icons 16.39.0'dan (CC0) gelir. Markalar şirketlerine aittir. Kayıt olurken `logo_uri` gönderen bir program kendi logosunu gösterir; diğerleri bir harf alır.

#### `type KnownApp`
`{ name, color, svg }`. `svg`, 24'e 24'lük bir ikonun şekillerini tutar; metnin rengini alırlar.

#### `apps` (özel dizi)
52 girdi; her biri `KnownApp` artı bir `match` düzenli ifadesi (regular expression, büyük/küçük harf duyarsız). İlk eşleşen kazanır, bu yüzden daha uzun bir ad, içerdiği kısa adın önüne gelir: "Claude"dan önce "Claude Code", "Gemini"den önce "Gemini CLI" ve "Antigravity", "Copilot"tan önce "GitHub Copilot". Bazı girdiler birden fazla adla eşleşir: Claude ayrıca "anthropic" ile, ChatGPT "openai" ile, GitHub Copilot "vs code" ile, Windsurf "codeium" ile, Le Chat "mistral" ile, Grok "xai" ile, Kimi "moonshot" ile, JetBrains intellij, pycharm, webstorm, rider ve clion ile, MCP "model context protocol" ile eşleşir. `Make` yalnızca `make.com` ya da tam sözcük `make` ile eşleşir. Sıralı liste: Claude Code, Claude, Codex, ChatGPT, Gemini CLI, Antigravity, Gemini, GitHub Copilot, Copilot, Cursor, Windsurf, Zed, Junie, JetBrains, Cline, Roo Code, Kilo Code, Goose, Amp, OpenCode, Kiro, Trae, Qoder, CodeBuddy, OpenHands, Devin, Lovable, v0, Replit, Perplexity, Le Chat, Grok, Meta AI, DeepSeek, Kimi, Qwen, Manus, Poe, LM Studio, Ollama, Cherry Studio, Open WebUI, OpenClaw, Raycast, Warp, n8n, Make, Notion, Figma, Smithery, Glama, MCP.

#### `knownApp(name): KnownApp | null`
`match` değeri ada uyan ilk uygulamayı döndürür, yoksa null. `components/ui/app-mark.tsx` içinde kullanılır. Düzenli ifadelerde `g` bayrağı yoktur, bu yüzden `test` saklanan bir durum tutmaz ve yeniden kullanmak güvenlidir.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `monthsInYear` (billing.ts) | 10 | Paddle'da fiyatı yokken bir yıl on ay olarak fiyatlanır. |
| `centsOf` üst limit | 100000 dolar | Daha büyük yazılan tutarlar null verir. |
| `pausedNote` | "Online purchases are paused..." | Ödemeler kapalıyken varsayılan ödeme (checkout) metni. |
| `contrast` (color.ts) | 1 ile 21 | Hiç okunmazdan beyaz üzerinde siyaha kadar. |
| `countryCodes` | 246 kod | İzin verilen alıcı ülkeleri; Küba, İran, Kuzey Kore, Suriye hariç. |
| `guessCountry` yedeği | `"US"` | Tarayıcıdan bölge okunamadığında kullanılır. |
| `tones` (format.ts) | 7 renk | Avatar arka plan renkleri. |
| `timeSteps` | yıl, ay, gün, saat, dakika | `timeAgo`'nun kullanabileceği birimler. |
| `byteUnits` | GB 1e9, MB 1e6, KB 1e3 | `bytes` için ondalık boyutlar. |
| `bytes` yuvarlama sınırı | bir birimin 0.9995'i | Bunun altı küçük birimde kalır. |
| `heroTall` | `(max-width: 44rem) and (orientation: portrait)` | Bir sahnenin dikey dosyalarını alan pencereler. |
| `builtInScenes` | fjord, valley, cave | Siteyle birlikte gelen sahneler. |
| `languages` | en, tr | Desteklenen site dilleri. |
| `getOAuthRequest` id deseni | `/^[0-9a-f-]{36}$/` | Backend'e yalnızca UUID biçimli id'ler gider. |
| `getGame` yönlendirmesi | 503 -> `/dashboard/games/<id>/down` | Sunucusu kapalı bir oyunun sayfası. |
| fetch önbellek modu | `"no-store"` | auth.ts içindeki her backend çağrısı Next'in önbelleğini atlar. |

## Dikkat edilmesi gerekenler

- `auth.ts` `server-only`dir. Bunu asla `"use client"` bir dosyadan içe aktarmayın. İstemci koduna yalnızca **tiplerini** `import type` ile aktarın; `billing.ts` `Billing` için bunu yapar.
- Veri çekiciler hata durumunda farklı davranır. `getCurrentUser`, `getBilling`, `getPlanRequest` her hatayı yutar ve güvenli bir varsayılan verir. `getGames` ve `getGame` OK olmayan cevapta fırlatır. `getRegions` OK olmayan cevapta boş değer döndürür ama ağ hatasında fırlatır. `getOAuthRequest` OK olmayan cevapta null döndürür ama ağ hatasında fırlatır. Bu yüzden arızalı bir backend "çıkış yapılmış" ya da "ödemeler kapalı" gibi görünebilir.
- `getGame`, 503'te `redirect()` çağırır. Bu içeride bir hata fırlatır, bu yüzden onu hatayı yutan bir `try/catch` içine sarmayın.
- `getBilling`'in hatada `{enabled: false}` döndürmesi, geçici bir backend sorununun "ödemeler duraklatıldı" metnini göstermesi demektir.
- `Billing` bir birleşimdir (union): önce `billing.enabled` kontrol edin. `offers`, enabled olsa bile null olabilir (Paddle'a ulaşılamıyor); bu durumda yardımcılar (`priceText`, `twelveMonthsText`) planın kendi fiyatını kullanır.
- Sitenin gösterdiği fiyatlar ödeme ekranıyla uyuşmalıdır: canlı `offers` ile `priceText` kullanın. Bir aboneliğin ne tuttuğu aboneliğin kendisindedir (`cents`), asla planın şimdi satıldığı fiyatta değil.
- `color.ts` kontrol edilmiş bir renk bekler. `red` gibi bir metinde `contrast` ve `lettersOn` anlamsız sonuç verir; rengi bir kişi yazdıysa önce `isHex` sorun.
- `contrast` ve `lettersOn` sunucuda da vardır (`filling.cpp` içinde `contrast` ve `letters_on`). İki tarafı birlikte değiştirin.
- `i18n.ts`: `turkish`, `Dictionary` olarak tiplendiği için `english`e eklenen bir anahtarı `turkish`e eklememek (ya da tersi) derleme hatasıdır. Bu bilerek böyledir.
- Metinlerdeki `{placeholders}` i18n tarafından doldurulmaz. `replaceAll` unutulursa ham `{count}` görünür.
- Bakiye ya da bölgelerle ilgili bildirim metinleri bilerek yalnızca İngilizcedir (küresel kullanıcılar), ürün notlarına bakın; sormadan çevirmeyin.
- `timeAgo` ve `dayText` yalnızca İngilizcedir (`Intl` yerel ayarı `"en"` ve `"en-GB"`). `dayText` UTC kullanır, bu yüzden gece yarısına yakın bir tarih, kullanıcının saat diliminde komşu gün gibi okunabilir.
- `toneOf` ve `initials` saftır. `timeAgo` şu anki zamanı okur, bu yüzden hem sunucuda hem tarayıcıda render edilirse farklı metin verir (bir sınıra yakın metinde olası hydration uyuşmazlığı).
- `hero.ts`: `heroPick` bölümünü `document.currentScript.parentElement` ile bulur, bu yüzden betik bölümün doğrudan çocuğu olmalıdır. Yalnızca tam sayfa yüklemesinde çalışır; site içinde bir geçiş ilk sahneyi gösterir.
- `hero.ts`: sitenin kendi sahnesinin adı yalnızca küçük harflerden oluşur; sunucu ve `savedScenes` onu eklenen bir sahnenin UUID'sinden böyle ayırır.
- `known-apps.ts` sırası önemlidir: daha özel bir adı, içerdiği genel adın önüne koyun. Ayrıca her düzenli ifadeyi `g` bayrağından uzak tutun.
- İkonlar lisanslı üçüncü taraf markalarıdır; düzenlerken üst yorumu (kaynak ve lisans) koruyun.

## Nasıl değiştirilir

1. **Panele yeni bir metin eklemek.** Anahtarı `i18n.ts` içindeki `english` altında doğru bölüme ekleyin, sonra aynı anahtarı `turkish` içine de ekleyin (unutursanız derleyici söyler). Bileşende `dictionaries[language].<section>.<key>` ile okuyun (ya da sayfasının verdiği `words` prop'u üzerinden). Değişken anahtarla arıyorsanız haritayı `as Record<string, string>` yapın.
2. **Yeni bir dil eklemek.** `i18n.ts` içinde `Language`, `languages` ve `isLanguage` değerlerini genişletin, `Dictionary` olarak tiplenmiş yeni bir tam nesne ekleyin ve onu `dictionaries` içine kaydedin. Sonra `site-fetch.ts` ve `components/site/use-language.ts` dosyalarını (`isLanguage` kullanırlar) ve `languages` değerini listeleyen kurulum formunu kontrol edin.
3. **Yeni bir backend veri çekici eklemek.** `auth.ts` içine `backendUrl` kullanan, başlıklar için `await backendRequest()` çağıran ve `cache: "no-store"` kullanan dışa aktarılmış bir async fonksiyon ekleyin. Hata davranışına (null, varsayılan ya da fırlatma) karar verin ve cevap tipini onun üstüne yazın. Cevabın tipini diğerleriyle birlikte yanına koyun.
4. **Yeni bir billing yardımcısı ya da alanı eklemek.** Tipi `billing.ts` içine koyun (yalnızca ödemeler açıkken var oluyorsa `Billing`'in `enabled: true` dalına), fonksiyonları saf tutun ve her para metni için `money()` kullanın ki biçimlendirme aynı kalsın.
5. **Siteyle birlikte gelen bir sahne eklemek.** `<id>-wide.webp`, `<id>-wide.av1.mp4`, `<id>-wide.mp4`, `<id>-tall.webp` ve `<id>-tall.mp4` dosyalarını `public/landing/hero/` içine koyun. Yatay resim ve AV1 video 2560x1440, yatay H.264 video 1920x1080, dikey dosyalar 720x1280'dir. Her videonun ilk karesi resminin aynısı olmalıdır. Id'yi (küçük harfler, en çok 20) metinleri ve renkleriyle `hero.ts` içindeki `builtIn`'e, adını da `i18n.ts`'in iki sözlüğündeki `admin.hero.names`'e ekleyin. Sunucuda değişiklik gerekmez. Yöneticisi daha önce bir liste kaydetmiş bir sitede yeni sahne sonda ve gizli durur.
6. **Yeni bir bilinen yapay zekâ uygulaması eklemek.** `known-apps.ts` içinde `apps` dizisine `{ name, match, color, svg }` ekleyin. 24'e 24'lük bir ikon yolu kullanın (dış `<svg>` yok), düzenli ifadesi onun adıyla da eşleşebilecek herhangi bir girdinin önüne yerleştirin ve yeniyse ikon kaynağını ve lisansını üst yorumda belirtin.
7. **Yeni bir alıcı ülkesi eklemek.** ISO kodunu `countries.ts` içindeki `countryCodes` dizisine alfabetik konumuna ekleyin; `guessCountry` ve ödeme listesi onu alır. Ülke görünen adlarının sahibi ödeme formudur (`checkout-form.tsx` dosyasına bakın).
