# frontend-dashboard-plans — bölüm 1: planlar sayfası, ödeme, başvuru formu, abonelik kartı

## Bu bölüm nedir

Ansekai, çok oyunculu oyunlar için bir backend servisidir. Web sitesinde bir müşteri paneli (dashboard) vardır (`Ansekai/frontend` içinde bir Next.js uygulaması). Bu bölüm, panelin `/dashboard/plans` adresindeki "Plan" alanıdır. Bir oyun geliştiricisi burada planını (Solo ücretsiz olandır, sonra ücretli planlar gelir, bir de bütün limitleri kaldırmış sunucularda "unlimited" plan vardır), Paddle aboneliğini görür ve plan değiştirir.

Paddle, kart ödemelerini alan, vergileri hesaplayan ve fatura gönderen şirkettir. Site kartı hiçbir zaman görmez. Üç ekran vardır:

1. `/dashboard/plans` abonelik kartını (varsa) ve her plan için bir kutu içeren bir seçiciyi (picker) gösterir.
2. `/dashboard/plans/checkout?plan=...&interval=...` ödeme sayfasıdır. Ücretli bir plan için Paddle ödemesini sayfanın içinde açar. Ücretsiz plan için (daha ucuza geçiş, yani "downgrade") sunucudan sadece geçişi yapmasını ister.
3. `/dashboard/plans/apply?plan=...` ödeme yapmadan admin'den plan istemek için bir formdur (örneğin bir oyun jam'i veya okul projesi için). Admin başvuruyu inceler ve cevabı e-postayla gönderir.

Buradaki bütün dosyalar front-end kodudur. `/api/...` altındaki backend rotalarını çağırırlar (`/api/plan-requests`, `/api/billing`, `/api/billing/checkout`, `/api/billing/portal`, `/api/billing/cancel`, `/api/billing/resume`, `/api/plan`). Bu rotalar bu klasörde değildir. Grep, `frontend/src/app/api` altında eşleşen bir rota klasörü bulmadı; yani başka bir yolla sunulurlar: `next.config` içinde `/api/:path*` isteklerini backend adresine yönlendiren bir rewrite vardır.

## Baştan sona nasıl çalışır

Her `page.tsx` bir sunucu bileşenidir (server component). Kullanıcı ve ödeme verisini backend'den okur (`@/lib/auth` içinde `getCurrentUser`, `getBilling`, `getGames`, `getPlanRequest`), sayfanın anlamlı olup olmadığına karar verir, değilse yönlendirir, değilse etkileşimli kısmı tutan bir istemci bileşenini (client component) çizer.

```
/dashboard/plans (page.tsx)
   |-- SubscriptionCard  --POST /api/billing/portal|cancel|resume--> backend
   '-- PlanPicker  --link--> /dashboard/plans/checkout?plan=&interval=
                                  |
                      checkout/page.tsx (checks, redirects)
                                  |
                           CheckoutForm
          paid plan:  tick terms box -> POST /api/billing/checkout
                      -> Paddle.js inline checkout -> "checkout.completed"
                      -> poll GET /api/billing until the webhook set the plan
                      -> go back to /dashboard/plans
          free plan:  button -> POST /api/plan -> /dashboard
          can't pay:  link -> /dashboard/plans/apply?plan=
                                  |
                      apply/page.tsx -> ApplyForm -> POST /api/plan-requests
```

Bir plan, seçicide tek tıkla asla değişmez: her değişiklik ödeme sayfasından geçer. Çalışan bir abonelik planını ve aralığını (interval) korur. Değiştirmek için kullanıcı planlar sayfasında aboneliği iptal eder, dönem bitene kadar tutar, sonra başka bir tane satın alır.

Paddle ödemeyi aldıktan sonra planı tarayıcı açmaz. Paddle bir webhook gönderir (Paddle'dan backend'e yapılan bir çağrı) ve planı sonra backend ayarlar. Tarayıcı yalnızca bekler ve bakar.

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/plans/page.tsx` — planlar sayfası (sunucu bileşeni)

`PlanPicker`, `SubscriptionCard` ve `plans.module.css` stillerini içe aktarır. Next.js tarafından `/dashboard/plans` rotası için çağrılır. Ona giden bağlantılar panel ana sayfasından, panel düzeninden (layout), gezinmeden (nav), oyunlar panelinden, hesap sayfasından ve harcama limiti bileşeninden gelir.

#### `metadata`
Tarayıcı sekmesi başlığını "Plan · Ansekai" yapar.

#### `Plans()` (özel async fonksiyon)
Kullanıcıyı, ödeme bilgisini ve siteyi paralel yükler (`Promise.all`).
- Kullanıcı yoksa: `/login` sayfasına yönlendirir.
- `user.plan === "unlimited"` ise: `/dashboard` sayfasına yönlendirir, çünkü bütün limitleri kaldırmış bir sunucuda satın alınacak bir şey yoktur.
- `subscription`, ödeme açıksa `billing.subscription`'dır, değilse `null`.
- `own`, `ownPlan(user, site.plans)`'dır: hesabın planı, adı, fiyatı ve limitleriyle; artık kimse satın alamasa da.
- `SubscriptionCard` yalnızca ödeme açıkken çizilir, sonra `PlanPicker` çizilir; satılan planlar (`site.plans`), `own`, abonelik, `intervals` ve `offers` (ödeme kapalıysa ikisi de `null`) ve sitenin oyunların mailleri için adresleri varsa doğru olan `mails` verilir.
Yan etkiler: üç backend okuması. Sınır durum: `getBilling` içinde backend çağrısı başarısız olursa davranış o fonksiyona bağlıdır (belirsiz: burada okunmadı).

#### `PlansPage()` (varsayılan export)
Sayfanın kendisi. "Choose your plan" başlığını, kısa bir giriş satırını çizer ve `Plans` bileşenini boş fallback'li bir `Suspense` içine sarar; böylece veri yüklenirken iskelet görünür.

### `Ansekai/frontend/src/app/dashboard/plans/plan-picker.tsx` — her plan için bir kutu (istemci bileşeni)

Seçilen ödeme aralığını state içinde tuttuğu için `"use client"` kullanır.

#### `PlanPickerProps` (tip)
- `plans`: satılan planlar.
- `own`: hesabın planı (`OwnPlan`). Artık satılmasa da kutusu vardır, bunu söyleyen bir satırla.
- `subscription`: çalışan abonelik veya `null`.
- `intervals`, `offers`: Paddle'ın ne sattığı ve gerçek fiyatlarıyla denemeleri (trial), veya `null`.
- `mails`: oyunlar bizim bir adresimizden yazabilir; bir planın kutusu o zaman günde kaç mail verdiğini de söyler.

#### `PlanPicker(props)`
`wanted` başlangıçta aboneliğin aralığıdır, yoksa `"month"`. `shown`, kutusu olan planlardır, fiyat sırasıyla: satılanlar ve hesabınki. Ödemeler açıkken Paddle kodu olmayan ücretli bir plan görünmez, hiçbir yere götürmezdi. Bir sırada kaçının durduğunu `columnsFor` belirler. Ay ve yıl anahtarı, biri yıllık satın alınabiliyorsa oradadır.

Her plan için şunları hesaplar:
- `free`: plan `freePlan` (`solo`) ise.
- `interval`: `shownInterval`, yıllık satılmayan bir plan ayını korur, artık kimsenin satın alamadığı kendi planı aylık fiyatını gösterir. Plan için ödeyen, seçili aralığı görür.
- `active`: mevcut plandır ve (ücretsizdir, ya da onun için bir abonelik yoktur, ya da abonelik aralığı gösterilen aralığa eşittir). Yani yıllık abonelikte aylık görünüm o planı sizin planınız olarak işaretlemez.
- `trial`: ücretsiz plan için veya zaten bir abonelik varsa boştur (deneme ilk abonelik içindir). Aksi halde `trialText(offers[plan][interval].trial)`.
- `label`: "Your plan", daha pahalı bir plan için "Upgrade to X", daha ucuz biri için "Move to X".
- Avantajlar: `perksOf(plan, "en", mails)`, hesabın planı için kendi limitlerinden.

Fiyat çizimi: bir plan için ödeyen, aboneliğin gerçekte ne tuttuğunu görür (`subscription.cents`); plan artık başka bir fiyata satılıyor olabilir. Birine verilen plan, aboneliğin ödediğinden başka bir plan olabilir (`paid` o zaman null'dur), o kendi fiyatını gösterir. Deneme varsa gerçek fiyat üstü çizili gösterilir ve sıfır yazılır (`money(0, currency)`); yıllık görünümde ve deneme yoksa "on iki ay" fiyatı üstü çizili, yıllık fiyat yanında gösterilir. Alttaki satır "<trial>, then <price> <every>" der ya da yalnızca every metnini gösterir, planın notu onun altında durur.

Düğme: plan aktifse veya herhangi bir abonelik varsa tıklanamayan bir span gösterilir ("Your plan" veya "After your subscription ends"). Aksi halde bir `Link`, `/dashboard/plans/checkout?plan=<id>&interval=<interval>` adresine gider; ücretsiz plan aralık göndermez. Alt metin Paddle'ı, vergileri ve plan üstündeki kullanımın, bir doları geçince her hafta ücretlendirildiğini açıklar. Abonelik varsa önce iptal etmekle ilgili cümleyi ekler.

Sınır durum: "Yearly" seçiliyken yalnızca aylık satılan bir plan ayını gösterir ve oraya götürür.

### `Ansekai/frontend/src/app/dashboard/plans/subscription-card.tsx` — abonelik kutusu (istemci bileşeni)

#### `chargeWords` (sabit)
Bir kullanım ücreti (usage charge) durumunu cümleye eşler: `charged` "Charged", `waiting` "Waiting for the payment to go through", `failed` "Couldn't charge, tried again soon", `uncollectible` "Not charged", `unsure` "On its way to Paddle".

#### `reasonWords` (sabit)
Ücret nedenini eşler: `week` "Weekly", `cancel` "Before the cancel", `end` "Before the subscription ended".

#### `monthText(month)` (özel)
"2026-12" değerini, `${month}-01T00:00:00Z` ile bir tarih oluşturarak "December 2026" yapar (en-GB, UTC). Bir ücretin kapsadığı ayları listelemek için kullanılır.

#### `SubscriptionCard({ subscription, others, charges, plans })`
Hesabın ne ödediğini, ne zaman yenilendiğini veya bittiğini gösterir; Paddle portalını (kart ve faturalar) açmak, iptal etmek veya devam ettirmek için düğmeler sunar. "Kullanım ücreti" (usage charge), planın içerdiğinin üstündeki kullanım için alınan paradır (seçicinin alt metnine bakın).

State: `pending` (hangi istek çalışıyor: portal, cancel, resume veya hiçbiri), `problem` (hata metni), `confirming` (kullanıcı "Cancel subscription" düğmesine bir kez bastı).

##### `post(path)` (iç async fonksiyon)
`POST /api/billing/<portal|cancel|resume>` isteğini `{}` gövdesiyle gönderir. OK olmayan bir cevapta gövdedeki `message` değerini veya "Paddle didn't answer. Try again in a moment." metnini gösterir. `url` içeren bir `portal` cevabında o URL'yi `noopener` ile yeni sekmede açar. Diğer her durumda `confirming` değerini temizler ve sunucu sayfası verisini yeniden yüklesin diye `router.refresh()` çağırır. Ağ hataları "Can't reach the server. Check your connection." gösterir. Sonunda her zaman `pending` temizlenir. Not: `url` içermeyen başarılı bir `portal` cevabı refresh dalına düşer.

Çizim:
- Abonelik ve ücret yoksa `null` döner.
- Başlık: plan adı (varsa `paidPlanName`, yoksa `planName`) artı yıllık/aylık. Adları henüz söylemeyen bir sunucuda `plans`'ten gelirler.
- Fiyat, aboneliğin gerçekte ne tuttuğudur (`cents`, `currency`), asla planın şimdi satıldığı fiyat değil. Paddle'a sorulmadan önce kimse bilmez, o zaman cümle fiyatsız kurulur.
- Altındaki cümlenin sırayla dört durumu vardır: `cancelAt` ayarlıysa (o gün biter, sonra Solo); `paidPlan` ayarlıysa (pahalı plan `paidUntil` tarihine kadar ödenmiştir, sonra ucuz plan kendi fiyatıyla); durum `trialing` ise (dönem sonuna kadar ücretsiz deneme, sonra fiyat); aksi halde fiyat ve yenilenme tarihi.
- Düğmeler: "Card and invoices" her zaman; `cancelAt` ayarlıysa "Keep <plan>" (resume); değilse `confirming` varsa kırmızı "Yes, cancel"; yoksa "Cancel subscription". Herhangi bir istek çalışırken hepsi devre dışıdır.
- `confirming` iken küçük bir not, planın dönem sonuna kadar kalacağını ve planın üstündeki ödenmemiş kullanımın, 1 doları aşıyorsa şimdi ücretlendirileceğini açıklar (yalnızca metin; kuralın kendisi backend'dedir).
- Durum `past_due` ise başarısız ödeme hakkında bir uyarı gösterir.
- `others`, ilkinin yanında çalışan aboneliklerdir, örneğin aynı anda açık iki checkout yüzünden. İptali olmayanlar için adlarını yazan bir uyarı gösterilir: iptal hepsini bitirir, "Keep" kartın gösterdiğiyle devam eder, onun kimliğini `subscriptionId` olarak gönderir.
- Ücretler: tarih, kapsanan aylar, tutar (`cents / 100`, iki ondalıkla), neden, "Paid from your balance" veya durum sözcükleri ve `refundedCents > 0` ise iade edilen tutar içeren bir liste.
Sınır durumlar: liste anahtarı `charge.at` olduğundan, aynı zaman damgasına sahip iki ücret çakışır.

### `Ansekai/frontend/src/app/dashboard/plans/plans.module.css` — planlar sayfasının stilleri
Sayfa, seçici ve abonelik kartı için tek bir CSS modülü: sayfa düzeni, plan kutuları (`.plans`, `.plan`, `.active`, `.price`, `.note`, `.struck`, `.perks`, `.choose`, `.chosen`, `.up`), aylık/yıllık anahtarı (`.intervals`, `.picked`), kullanım ücreti listesi (`.charges`), ödeme alt metni (`.billing`), abonelik kutusu (`.subscription`, `.subscriptionHead`, `.subscriptionActions`, `.quiet`, `.danger`) ve mesajlar (`.message`, `.notice`, `.error`, `.fine`, `.warning`). Bazı sınıflar iki kez listelenir, çünkü ikinci bir kural media query içindedir (`.plans` için `max-width: 860px`, `.choose` için `prefers-reduced-motion`). Bazı sınıflar (`.message`, `.notice`) bu bölümdeki dosyalarda kullanılmaz.

### `Ansekai/frontend/src/app/dashboard/plans/checkout/page.tsx` — ödeme geçidi (sunucu bileşeni)

#### `metadata`
Başlık "Checkout · Ansekai".

#### `Checkout({ searchParams })` (özel)
Kullanıcıyı, ödeme bilgisini, siteyi ve sorguyu (`plan`, `interval`) birlikte okur. Kullanıcı yoksa: `/login`. İstenen `plan`'ı satılanlar (`site.plans`) arasında bulur, hesabınki `ownPlan(user, sold)`'dur. `interval`, yalnızca sorgu öyle diyorsa `"year"`, aksi halde `"month"` olur. `subscribed`, ödemenin açık olduğu ve bir aboneliğin bulunduğu anlamına gelir.

Şunlardan biri doğruysa yönlendirir (unlimited plan için `/dashboard`, aksi halde `/dashboard/plans`): plan satılmıyor, plan mevcut plana eşit, bir abonelik çalışıyor, ya da plan o aralık için satın alınamıyor (`buyable`). Aksi halde oyunları ve plan isteğini yükler ve `gameCount = games.length` ile o istekteki planın adı olan `askedFor` ile `CheckoutForm` çizer.

Neden: URL elle yazılsa bile kimsenin çalışamayacak bir ödeme sayfasına düşmemesi için. Bu kontrolün, ödeme kapalıyken daha ucuz plana geçişi (downgrade) engellemediğini unutmayın; backend de limitleri uygulamalıdır (aşağıdaki `too_many_games` bölümüne bakın).

#### `CheckoutPage()` (varsayılan export)
`Checkout` bileşenini `Suspense` içine sarar; `searchParams` değerini (Next 15+ içinde bir promise) beklenen şekle çevirip geçirir.

### `Ansekai/frontend/src/app/dashboard/plans/checkout/checkout-form.tsx` — ödeme sayfası (istemci bileşeni)

#### `CheckoutFormProps` (tip)
`plan` (istenen), `interval`, `current` (hesabın planı, limitleriyle), `gameCount`, `billing`, `asking` (`open`: başvuru formu açık mı; `request`: hesabın son plan isteği), `askedFor`.

#### `frame` (sabit)
`"paddle-checkout"`. Paddle.js'in satır içi (inline) ödemesini çizdiği div'in CSS sınıfı. `Checkout.open` içinde `frameTarget` olarak kullanılır.

#### `subscribeNever` (sabit)
`useSyncExternalStore` için hiçbir şey yapmayan bir subscribe: tarayıcı dili sayfa açıkken değişmez, dinlenecek bir şey yoktur.

#### `legalNames` (sabit)
Yasal bağlantıların adları: terms "Terms of Service", privacy "Privacy Policy", refunds "Refund Policy". Cümledeki `{terms}`, `{refunds}`, `{privacy}` yuvalarını dolduran `LegalLinks` bileşenine geçirilir.

#### `CheckoutForm(props)`
Ana bileşen. Türetilmiş değerler: `free` (plan solo), `up` (fiyat mevcuttan yüksek), `offers`, bu plan ve aralık için `offer`.

State ve ref'ler: `pending`, `opened` (Paddle çerçevesi açıldı), `paid`, `problem`, `accepted` (şartlar kutusu), `guessed` (tarayıcı dilinden tahmin edilen ülke, `useSyncExternalStore(subscribeNever, guessCountry, () => "")` ile; hydration eşleşsin diye sunucu snapshot'ı boştur), `totals` (para birimi, bugünkü toplamlar, tekrarlayan toplamlar; Paddle'dan), `waiting` ref'i (polling başladı, ikinci başlamayı engeller), `buyer` ref'i (backend'in döndürdüğü müşteri id'si, fiyat id'si, kullanıcı id'si ve proof; kutuyu tekrar işaretlemek yeni bir müşteri oluşturmasın diye tutulur).

##### İlk `useEffect` (toplamlar)
`onPaddleEvent` ile abone olur. `data.totals` içeren `checkout.loaded` veya `checkout.updated` olayında para birimini (varsayılan "USD"), bugünkü toplamları ve tekrarlayan toplamları saklar. Abonelikten çıkma fonksiyonunu döndürür. Bu toplamlar, Paddle'ın alıcının ülkesi için hesapladığı vergiyi içerir.

##### İkinci `useEffect` (ödemeden sonra)
`checkout.completed` olayında (bir kez, `waiting` ile korunur): `paid` ayarlanır, sonra `look()` her 1500 ms'de `cache: "no-store"` ile `GET /api/billing` çağırarak polling yapar. Aboneliğin planı satın alınan plana eşit olunca ya da her halükarda 60 saniye sonra durur ve `/dashboard/plans` sayfasına gider (push ve refresh). `plan.id` ve `router` değerlerine bağlıdır. Sınır durum: 60 saniye sonra webhook henüz gelmemiş olsa bile kullanıcı geri gönderilir, yani plan geç görünebilir. Başarısız bir fetch "henüz değil" sayılır.

##### `send(path, body)` (iç)
JSON POST eder. `pending` ayarlar, `problem` temizler. OK olmayan bir cevapta `error` kodlarını mesajlara eşler: `too_many_games` (`gameCount` ve plan adını kullanır), `too_much_data`, `already_subscribed`, `email_required` (Paddle'ın faturalar için bir e-postaya ihtiyacı var; admin bunu admin tarafındaki Setup sayfasında ekler), aksi halde `message` veya "Something went wrong. Try again.". Başarıda ayrıştırılmış cevabı, başarısızlıkta `null` döndürür (`pending` yalnızca başarısızlıkta temizlenir; başarıda çağıran karar verir).

##### `openCheckout(countryCode)` (iç)
Ödeme kapalıysa veya ülke yoksa hiçbir şey yapmaz. `buyer` boşsa `send("/api/billing/checkout", { plan, interval, acceptTerms: true })` çağırır ve geri `customerId`, `priceId` ve `userId` bekler; yanında checkout'un `proof` değeri gelir. Sonra `loadPaddle(environment, clientToken)` ve tek fiyat, müşteri, ülke, `customData: { user_id, proof }` (webhook yeni bir aboneliği yalnızca bu proof ile alır, sunucu onu bu müşteri ve bu hesap için üretti) ve şu ayarlarla `paddle.Checkout.open` çağrılır: `frame` hedefinde satır içi gösterim, başlangıç yüksekliği 450, saydam stil, açık tema, `one-page` varyantı, çıkış (logout) yok, indirim kutusu yok. `opened` ayarlanır. Bir hata fırlatılırsa Paddle'ın yüklenmediğini ve `cdn.paddle.com` adresinin engellenmediğinin kontrol edilmesini söyleyen bir mesaj gösterir. `setPending(false)` ile biter. Kart yalnızca Paddle'a gider.

##### `accept(event)` (iç)
Şartlar onay kutusunun işleyicisi. Durumu saklar; işaretlenince ve zaten açık veya beklemede değilse, ödemeyi hemen `guessed || "US"` ile açar. Kabulü backend saklar (`acceptTerms: true` gönderilir). `opened` olduktan sonra kutu devre dışı bırakılır, böylece işaret kaldırılamaz.

##### `confirm()` (iç)
Ücretsiz plan için: `{ plan }` ile `POST /api/plan`; başarıda `/dashboard` sayfasına gider ve yeniler.

Çizim: `price`, `before`, `after` (mevcut ve istenen planın limitlerinden yazılan `statsOf` satırları), `needsCheckout = !free`, `trial` metni, `title` ("Upgrade to X" veya "Move to X") ve `lead` (üç varyant: ödenecek bir şey yok; ücretsiz deneme sonra fiyat; bugün fiyat sonra her dönem).

Sol sütun, dalların şu sırasıyla: (1) ücretli plan ve bekleyen bir plan isteği: incelendiğine dair bildirim; (2) ücretli plan ve ödeme kapalı: admin notu (`billing.note` veya `pausedNote`, `{plan}` değiştirilmiş) ve başvuru formu açıksa ve bu bir yükseltmeyse "Apply for X" bağlantısı; (3) ödeme açık ücretli plan: şartlar kutusu, "Getting the payment ready...", boş Paddle çerçevesi div'i (`opened` olana ve `paid` olmayana kadar gizli), sorun uyarısı ve Paddle notu; `paid` olunca kutunun yerine "Payment received. Turning on X..." gelir; (4) ücretsiz plan: açıklama ve bir "Move to X" düğmesi. Bunun altında, ödeme açıkken, form açıkken, bu bir yükseltmeyken ve bekleyen istek yokken "Can't pay online? Apply for X instead" bağlantısı.

Sağ sütun ("Order"): `/characters/mage.webp` kahraman görseli, plan adı, seçicideki gibi üstü çizme kurallarıyla fiyat, eski değerin üstü çizili ve yeni değerin yazıldığı bir istatistik listesi ve bir toplam listesi: Tax (yalnızca Paddle toplamlarında vergi 0'dan büyükse), Today (Paddle toplamı, yoksa deneme sıfırı, yoksa fiyat; ücretsiz için "$0") ve tekrarlayan satır (Paddle tekrarlayan toplamı veya fiyat).

### `Ansekai/frontend/src/app/dashboard/plans/checkout/checkout.module.css` — ödeme stilleri
Sayfa, geri bağlantısı, iki sütunlu düzen, ana kart, lead, form, şartlar kutusu (`.accept`), üstü çizili fiyat, Paddle çerçevesi (`.paddle`), mesajlar (`.problem`, `.notice`, `.fine`, `.plain`), ödeme düğmesi (`.pay`), sipariş özeti (`.summary`, `.hero`, `.price`, `.stats`, `.total`) ve başvuru bağlantısı (`.apply`). Başvuru formu da bu dosyayı `checkout` adıyla içe aktarır ve `.page`, `.back`, `.main`, `.lead`, `.notice`, `.spaced`, `.problem` ve `.pay` sınıflarını yeniden kullanır.

### `Ansekai/frontend/src/app/dashboard/plans/apply/page.tsx` — başvuru geçidi (sunucu bileşeni)

#### `metadata`
Başlık "Apply for a plan · Ansekai".

#### `Apply({ searchParams })` (özel)
Kullanıcıyı, plan isteği durumunu, siteyi ve sorguyu yükler. Kullanıcı yoksa: `/login`. Form kapalıysa (`asking.open` false) veya plan `unlimited` ise `/dashboard/plans` sayfasına yönlendirir. `choices`, satılan, ücretsiz olmayan ve kullanıcınınkinden daha pahalı planlardır, en ucuzu önce; hiç yoksa yönlendirir. Varsayılan `plan`, sorgudaki plan seçenekler arasındaysa o, değilse ilk seçenektir. Her seçeneğin yalnızca `id` ve `name` alanlarıyla `ApplyForm` çizer.

#### `ApplyPage()` (varsayılan export)
Diğerleri gibi Suspense sarmalayıcısı.

### `Ansekai/frontend/src/app/dashboard/plans/apply/apply-form.tsx` — istek formu (istemci bileşeni)

#### `ApplyFormProps` (tip)
`user`, `plan` (varsayılan istenen), `choices`, `request` (son istek veya `null`).

#### `errors` (sabit)
Backend hata kodlarını metne eşler: `invalid_name`, `invalid_plan`, `invalid_text`, `plan_requests_closed`. Diğer kodlar "Couldn't send it. Try again." metnine döner.

#### `ApplyForm(props)`
`waiting`, durumu `pending` ise istektir. State ondan başlar; böylece bekleyen bir istek dolu olarak geri gelir ve yeniden göndermek onu değiştirir: tür (bireysel veya şirket), ad (varsayılan `user.displayName`), şirket, istenen plan, amaç, mesaj. Ayrıca `pending`, `sent`, `problem`.

##### `send(event)` (iç)
Varsayılan submit'i engeller, `{ kind, name, company, plan, purpose, message }` ile `POST /api/plan-requests` yapar. `request` içeren OK cevabında onu `sent` içinde saklar; aksi halde eşlenmiş hatayı gösterir. Ağ hatası: "Can't reach the server. Check your connection.". E-posta gönderilmez: sunucuda hesaptan alınır.

##### `nameOf(id)` (iç)
Bir seçeneğin adı. Bir istek artık satılmayan bir planı hâlâ anabilir, o zaman metin adsız kurulur.

Çizim: geri bağlantısı, başlık, lead; `sent` olduktan sonra durum bildirimi; Individual/Company segmentli kontrolü; ad (en fazla 120 karakter, zorunlu); yalnızca şirketler için şirket adı (o zaman zorunlu); salt okunur e-posta; plan için bir `Select`; amaç (en fazla 500, zorunlu); isteğe bağlı mesaj (en fazla 2000, textarea); hata uyarısı; gönder düğmesi ("Send the request" veya "Update the request"). Sınır durum: kullanıcı tekrar Individual'a geçse bile şirket metni state içinde kalır ve yine gönderilir (belirsiz: backend'in bunu yok sayıp saymadığı).

### `Ansekai/frontend/src/app/dashboard/plans/apply/apply.module.css` — başvuru formunun stilleri
Dört sınıf: `.card` (form kartı), `.form` (dikey düzen), `.row` (yan yana iki alan) ve `.field` (etiket artı girdi).

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `frame` (checkout-form) | `"paddle-checkout"` | Paddle'ın ödemeyi çizdiği div'in sınıfı |
| polling aralığı | 1500 ms | Ödemeden sonra `/api/billing` kontrolleri arasındaki bekleme |
| polling sınırı | 60 000 ms | Sonra her halükarda planlar sayfasına dön |
| `frameInitialHeight` | `"450"` | Paddle çerçevesinin ilk yüksekliği |
| Paddle varyantı, teması | `one-page`, `light` | Ödeme görünümü |
| varsayılan ülke | `"US"` | Tarayıcı dili ülke vermediğinde kullanılır |
| ad / şirket en fazla | 120 | Başvuru formu |
| amaç en fazla | 500 | Başvuru formu |
| mesaj en fazla | 2000 | Başvuru formu |
| `chargeWords`, `reasonWords` | yukarıya bakın | Kullanım ücretleri için metinler |
| `pausedNote` (lib/billing) | "Online purchases are paused..." | Ödeme kapalıyken varsayılan metin |
| `monthsInYear` (lib/billing) | 10 | Paddle'da fiyatı yokken bir yıl: ayın on katı, yani iki ay bedava |

## Dikkat edilecekler

- Sayfadaki `redirect()` çağrıları tek korumadır. Backend de aynı kuralları denetlemelidir (oyun sayısı, veri boyutu, mevcut abonelik); form bu yüzden `too_many_games`, `too_much_data` ve `already_subscribed` kodlarını eşler.
- Planı tarayıcı değil, Paddle'ın webhook'u açar. Webhook yavaşsa kullanıcı 60 saniye sonra eski plan hâlâ görünürken geri gönderilebilir.
- `buyer` bir ref içinde tutulur; böylece kutuyu tekrar işaretlemek ikinci bir müşteri oluşturmaz. `waiting` ikinci bir polling döngüsünü engeller.
- Özetteki vergi yalnızca Paddle `checkout.loaded`/`checkout.updated` gönderdikten sonra görünür; o zamana kadar sitenin fiyatı gösterilir.
- `guessed` sunucu çiziminde boştur, istemcide dolar. Dili çizim sırasında doğrudan okumayın, yoksa hydration uyuşmazlığı olur.
- Başvuru formu `checkout.module.css` dosyasını yeniden kullanır; oradaki bir sınıfı yeniden adlandırmak onu bozar.
- `searchParams` bir promise'tir; `Promise.all` içinde await edilir.
- Fiyatlar Paddle'dan gelir (`offers`), planın fiyatı yalnızca yedektir. Bir aboneliğin ne tuttuğu abonelikte yazar.
- Hesabın planı `site.plans` içinde olmayabilir: artık satılmıyordur ya da onu admin vermiştir. Onu orada aramayın, `ownPlan`'ı alın.
- Metinleri metin okları olmadan yazın; proje bunun yerine `Arrow` ikon bileşenini kullanır.

## Nasıl değiştirilir

1. Yeni bir ücretli plan eklemek: burada yapılacak bir şey yok. Admin onu admin tarafının Planlar sayfasında yapar ([frontend-app-admin, bölüm 3](../frontend-app-admin/part-3.md#planstsx--planlar-sayfası)); seçici, ödeme ve başvuru formu onu hemen gösterir.
2. Ödemede yeni bir backend hata mesajı eklemek: `checkout/checkout-form.tsx` içindeki `send` fonksiyonuna bir dal ekleyin (`answer.error` kontrolleri zinciri).
3. Yeni bir başvuru alanı eklemek: `apply/apply-form.tsx` içine state ve bir input ekleyin, `send` içindeki JSON gövdesine ekleyin, `errors` içine bir hata metni ekleyin, `apply.module.css` ile stilleyin ve backend rotasını ile `@/lib/auth` içindeki `PlanRequest` tipini güncelleyin.
4. Ödeme sonrası beklemeyi değiştirmek: `checkout-form.tsx` içindeki ikinci `useEffect`'teki `1500` ve `60_000` değerlerini düzenleyin.
5. Bir abonelik eylemi eklemek (örneğin "pause"): adını `subscription-card.tsx` içindeki `post` birleşim tipine (union) ve `pending` state'ine ekleyin, `subscriptionActions` içine bir düğme ekleyin ve `/api/billing/<name>` backend rotasını ekleyin.
