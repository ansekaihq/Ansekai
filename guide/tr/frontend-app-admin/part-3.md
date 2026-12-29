# frontend-app-admin — 3. bölüm: admin tarafını açmak, kodlar ve Planlar sayfası

## Bu bölüm nedir

Bu bölüm birbirine ait iki şeyi anlatır. Önce **kapı** (gate): bir oturumun admin tarafını parola, authenticator uygulamasının kodu ve e-postayla gelen bir kodla nasıl açtığı, zarar verebilecek bir değişikliğin de üçünü birden nasıl yeniden istediği. Sonra en çok kritik değişikliği olan sayfa, **Planlar**: bu sunucunun planları, limitleri ve fiyatları, Paddle fiyat kodları.

Kodlar hakkında panel hiçbir şeye karar vermez. Hangi değişikliğin **kritik** olduğunu yalnızca sunucu bilir (`backend/src/site/critical.cpp`, bkz. [backend-site, 2. bölüm](../backend-site/part-2.md)). Panel her değişikliği olduğu gibi gönderir. Sunucu kod istediğini söylerse panel kodları sorar ve aynı değişikliği yeniden gönderir.

## Baştan sona nasıl çalışır

```
/<admin>/<tab> -> AdminPage (admin-page.tsx): GET /api/admin/state
   null                -> 404
   locked: true        -> UnlockScreen (unlock.tsx)
   secondStep: false   -> SecondStepGate (part 1)
   else                -> AdminPanel inside AdminCalls + PlansContext

useAdmin().post("/api/admin/<x>", body)
   -> sendChange (change.ts)
   404 and the state says locked      -> UnlockDialog over the page, then the same change again
   409 admin_email_required           -> EmailFirst, the answer is cancelled
   403 confirm_required { words }     -> ConfirmChange:
          password + six digits  -> POST /api/admin/confirm { path, body, password, second } -> { ticket, words, email, minutes }
          code of the mail       -> the change again with X-Ansekai-Confirm: <ticket>.<code>
   anything else                      -> the caller gets it
```

Çağıran, arada soru yokmuş gibi tek bir cevap bekler. Admin bir soruyu kapatırsa cevapta `cancelled: true` olur: hiçbir şey olmamıştır ve bileşen hiçbir şey söylemez.

## Dosyalar

### admin-page.tsx — her sayfanın gösterdiği

#### `AdminPage({ params, tab })`
Async sunucu bileşeni; klasördeki her `page.tsx` yalnızca bunu çizer. Çerezlerle ve ziyaretçinin adresiyle (`x-ansekai-client`, onu `server.mjs` koyar) `adminState`'e sorar ve ne görüneceğini seçer:

| Cevap | Ne görünür |
|---|---|
| hiçbir şey | `notFound()`, bildik 404. Proxy yabancıları zaten oraya gönderdi, bu ikinci duvardır |
| `locked` | `UnlockScreen`. Cevapta sayfadan hiçbir şey yoktur |
| `secondStep` `false` | `site` sekmesinde `SecondStepGate`, diğer her sekme oraya yönlendirir |
| diğer | `AdminPanel`. `network` sekmesi için `adminNetwork` de yüklenir, boşsa 404 verilir |

### admin-calls.tsx — admin tarafındaki her değişiklik

#### `useAdmin()`
Klasördeki her bileşenin sunucuyla konuştuğu nesneyi verir, `AdminCalls` dışında hata fırlatır:

| Alan | Ne yapar |
|---|---|
| `path` | Gizli yol, bağlantılar için |
| `gate` | Bu sunucu kod istiyor mu. Panel onsuz "Kilitle"yi gizler |
| `get(path, signal)` | Bir şey okur, `signal` onu geri çağırır |
| `poll(path)` | Zamanlayıcılar için aynısı. Kilit diyaloğunu hiç beklemez, ikinci kez de açmaz |
| `post(path, body)` | Bir şeyi değiştirir, aradaki bütün sorularla |
| `upload(path, file, options)` | Bir dosya için aynısı; `onProgress` kaç baytın yolda olduğunu duyar |

Her biri bir `AdminAnswer` ile cevap verir ve hiç hata fırlatmaz.

#### `AdminCalls({ path, gate, language, children })`
Sayfanın tek diyaloğunu ve soruların sırasını tutar: aynı anda iki değişiklik art arda sorar (`line`), admin tarafını kilitli bulan birkaç istek tek bir kilit diyaloğunu paylaşır (`opening`). `AdminPanel` ve `SecondStepGate` çizer.

- `throughLock(call, timer)`: sekiz saati dolan bir oturum her şey için 404 alır. Bir 404'te durumu sorar, o `locked` diyorsa kilit diyaloğunu açar ve sonra isteği yeniden gönderir. Bir zamanlayıcının okuması (`timer`) diyalog açıkken hemen vazgeçer, yoksa gece boyu açık kalan bir sayfa kilit açıldığı anda binlerce istek gönderirdi. Admin diyaloğu kapattıysa zamanlayıcı onu yeniden açmaz, adminin sonra yaptığı her şey açar.
- `send(change)`: 409 `admin_email_required`, `EmailFirst`'i, 403 `confirm_required`, cevabın sözleriyle `ConfirmChange`'i açar. Saatler bir değişikliğin kodları yazılırken dolarsa taraf yeniden açılır ve değişiklik baştan sorar.

### change.ts — sorusuz tek bir istek

Admin tarafında istek yapan tek dosya. `lib/admin-calls.test.ts` panelin içinde başka hiçbirinin yapmadığına, sorusuz gönderenlerin yalnızca diyaloglar olduğuna ve admin tarafının dışında hiçbir şeyin onun route'larını çağırmadığına bakar (yalnızca `lib/site-fetch.ts` çağırır, sayfalar durumu onunla sorar). `npm test` dosyanın adıyla başarısız olur.

#### `type AdminAnswer`, `type Change`, `cancelledAnswer`
`AdminAnswer`: `ok`, `cancelled`, `status` (kimse cevap vermediyse 0) ve `body` (ayrıştırılmış JSON ya da null). `Change`: `path`, `body` (bir nesne ya da dosya), dosya için `type` ve `onProgress`.

#### `sendRead(adminPath, path, signal)`
`X-Ansekai-Admin` ile GET eder, asla önbelleğe alınmaz. Geri çağrılan bir okuma `cancelled` olur.

#### `sendChange(adminPath, change, confirm)`
Değişikliği `X-Ansekai-Admin` ile, `confirm` verildiyse `X-Ansekai-Confirm` ile POST eder. `onProgress` taşıyan bir dosya `XMLHttpRequest` ile gider, çünkü `fetch` bir yüklemenin nereye vardığını söylemez.

#### `lockedState(adminPath)`
Bir 404'ten sonra `GET /api/admin/state`'e admin tarafının kilitli olup olmadığını sorar. Kilitli durumu, 404 başka bir şey demekse null verir.

### confirm-change.tsx — kritik bir değişiklikten önceki soru

#### `ConfirmChange({ adminPath, language, change, words, onDone })`
İki adımlı bir `<dialog>`. İkisinin de üstünde `words` listesi durur: değişikliğin ne yaptığı. Onu sunucu yazar, e-posta da aynısını söyler. Uzun bir liste kendi içinde kayar, böylece alanlar ve düğmeler ekranda kalır.

1. Parola ve uygulamanın altı rakamı. `ask` bunları değişikliğin yolu ve gövdesiyle birlikte `/api/admin/confirm`'e gönderir. Gövde tam olarak değişikliğinki olmalıdır: bilet yalnızca bu istek içindir.
2. E-postadaki kod. `confirm` değişikliğin kendisini bilet ve kodla gönderir. Bir dakika sonra yeni bir e-posta istenebilir (`useMailWait`), bunun için uygulamanın bir sonraki kodu gerekir.

Cevaplar ne yapar:

| Cevap | Ne olur |
|---|---|
| `wrong_password`, `wrong_code` | Diyalog kalır ve hangisi olduğunu söyler, odak o alandadır |
| `too_many_tries`, `too_many_mails` | Ne zaman yeniden denenebileceğini söyler (`retryAfter`) |
| `code_expired`, `confirm_changed`, `confirm_required` | 1. adımdan yeniden başlar, parola hâlâ oradadır |
| `confirm_done` | Değişiklik daha önce gönderildi, cevabı kayboldu. Diyalog bunu söyler (`ranBefore`); ya sayfayı yeniden yükler, sayfa da yapılıp yapılmadığını gösterir, ya da yazılıp kaydedilmeyenler için olduğu yerde kalır |
| cevap yok | Bunu söyler, hiçbir şey kaybolmaz |
| başka her şey | Diyalog kapanır ve cevabı çağıran alır, sözcüğü onun formu bilir |

İkinci adımı kapatmak için (`/api/admin/second-factor/disable`) ilk adım bir kurtarma kodunu da kabul eder: telefonunu kaybedenin başka bir şeyi yoktur. Bir istek sürerken Escape diyaloğu kapatmaz.

### unlock.tsx — admin tarafını açmak

#### `UnlockForm({ state, onOpen, onTyping, leave })` (özel)
`state`, sunucunun `LockedState`'idir: `needs` neyin eksik olduğunu söyler, `email` yalnızca ilk harfi görünen adrestir. `needs` içinde `password` ve `second` varsa ikisini ister ve `/api/admin/unlock`'a gönderir; altıncı rakam gönderir. İkinci adımlı bir girişten sonraki on dakika içinde `needs` yalnızca `mail` içerir, o zaman e-postayı bir düğme gönderir. Düğmeye basılana kadar on dakika geçtiyse sunucu diğer ikisini de ister: form oradan sonra üçünü birden sorar (`first`) ve nedenini söyler. Sonra e-postadaki kod gelir, `POST /api/admin/unlock/code { ticket, code }`. E-postası olmayan bir admin ilk adımdan sonra içeridedir.

#### `UnlockScreen({ state })`
Admin tarafının her sayfasının yerinde durur; girişin görünüşünde, onun `CodeBoxes` ve `CodeWindow` parçalarıyla. Açılınca sayfanın kendisini `router.refresh()` yükler.

#### `UnlockDialog({ state, onDone })`
Sekiz saatten uzun açık kalmış bir sayfanın üstünde aynı form. Sayfada yazılanlar kalır.

### gate-parts.tsx — ikisinin ortak parçaları

`AppCodeInput` altı rakamı `000 000`, `MailCodeInput` harf ve rakamları `K7QM 4TXP` gibi gösterir; ikisi de çağırana düz kodu verir. `useMailWait(sentAt)` yeni bir e-postaya kadarki 60 saniyeyi sayar, `waitText(seconds, language)` "5 dakika içinde" gibi yazar.

### `lib/app-code.ts` — uygulamanın kullanılmış bir kodu

Uygulamanın her kodu bir kez çalışır ve bir sonraki yarım dakika uzakta olabilir. `spendCode` bu sekmenin son kodunu 90 saniye `sessionStorage`'da tutar, sayfa yeniden yüklenince de, `isSpent` yazılanın o olup olmadığını, `secondsToNextCode` ne kadar bekleneceğini söyler. Böylece onu yeniden yazan bunu hemen öğrenir ve bir deneme harcamaz. Giriş, iki diyalog, e-posta kartı ve ikinci adımın kurulumu onu kullanır; `app-code.test.ts` onu sınar.

### email-first.tsx — e-postası olmayan bir admin

#### `EmailFirst({ adminPath, language, onDone })`
Kritik değişikliklerin e-postayla onaylandığını söyleyen, Kurulum sayfasına bağlantısı olan bir diyalog.

### forms.tsx — kartların küçük parçaları

`Mark` (çizilmiş bir onay ya da çarpı, asla bir harf değil: ekran okuyucu adını okurdu), `Tag` (tek sözcükle bir durum, `tone` good, wait ya da bad), `WaitingCard` (henüz gelmemiş ya da hiç gelmeyen bir cevabın kartı) ve `Said` (son basıştan ne çıktığı, düğmesinin yanında). Sınıfları `forms.module.css` içindedir, onu kurulum kartları ve Planlar sayfası paylaşır.

### plans.tsx — Planlar sayfası

#### `Plans({ words, title, text, language, onChanged })`
`GET /api/admin/plans`'i yükler ve planları fiyat sırasıyla ya da birinin editörünü gösterir. Her değişiklik bütün sayfayla cevap verir; `keep` onu alır ve `onChanged`'i çağırır, o da diğer bütün sayfaların bildiği planları yeniler. State: `known`, `failed`, `open` (`{ plan, fresh }`, editör), `asking` (stop ya da delete), `pending`, `problem`, `said`.

- "Yeni plan" ve "Kopyala" editörü bir kopyayla, "Düzenle" planın kendisiyle açar. Sunucuda alabildiği kadar plan varken (`most`, 8) ilk ikisi kapalıdır.
- "Satıştan kaldır" ve "Sil" bir `ConfirmDialog` ile sorar. "Sil" yalnızca satıştan kalkmış bir planda vardır ve ondan sonra kodları da ister.
- `whyNot(answer, words, language)` bir planın neden gidemediğini yazar: hâlâ kimde olduğu (`plan_in_use`, sayılar ve en fazla beş adla) ya da bir ödeme ekranının ne zamana kadar açık olabileceği (`plan_sold_lately`).
- `readAgain()`: bu arada başkası bir şeyi değiştirdi ya da sildi. Sayfa planları yeniden okur ve bunu söyler, giden planın adını yazar. Yazılmakta olan bir kopya sürer.
- Arama motorları için olan sayfalar bir planı artık geçerli olmayan bir fiyatla anıyorsa üstte bir not durur. Onların metni sabittir, neyi andıklarını `lib/pages/index.ts` içindeki `namedPlans` söyler.

#### `PlanRow(...)` (özel)
Bir plan: ad, fiyat, etiketler (ücretsiz, en popüler, satışta ya da değil, production ve sandbox için kod), altı sayı, kimde olduğu ve düğmeler. Ücretsiz planda satış etiketi ve durdurma düğmesi yoktur.

### plan-editor.tsx — tek bir plan

#### `PlanEditor({ plan, fresh, known, words, language, onKept, onMade, onMoved, onCopy, onStop, onBack, said })`
Bir `Draft` üstünde çalışır. `canCount` fiyatın ve limitlerin değişip değişemeyeceğini söyler: yeni bir planda ve hiç kimsenin almadığı birinde (`used` false). Aksi halde bu alanlar kapalıdır ve sayfa onu kopyalamayı söyler.

- `make()`: yeni bir plan her şeyiyle, kodlarıyla da, `POST /api/admin/plans/create`'e gider. "Satışta" anahtarı, admin açana kadar kapalıdır.
- `keep()`: var olan bir plan. Limitler, fiyat, süreler ve değişen her ortamın kodları birlikte tek bir `POST /api/admin/plans/save` ile gider; böylece ne kadar çok şey değişirse değişsin kodlar bir kez sorulur ve yeni bir fiyat koduyla birlikte tek seferde taşınabilir. Ondan sonra ad, notlar ve etiket `change`'e gider, bu kod istemez. Soruyu kapatmak bütün planı olduğu gibi bırakır.
- `refuse(answer)`: sunucunun nedenini ilgili alana (`fieldOfError`), bir koda ya da düğmenin yanına koyar. `plans_changed` ve `plan_used`'da önce planlar yeniden okunur.
- Var olan bir planda satış ve deneme anahtarları hemen çalışır (`turn`, durdurmayı önce bir `ConfirmDialog` sorar): `sell` (kritik), `stop` ve `trial`.
- Sondaki çubuk, kaydetmeden önce kod isteyip istemeyeceğini söyler.
- Yazılmış bir şey varken çıkmak önce sorar.

Her kritik gövde `revision` taşır: sayfanın gördüğü bütün planların ve fiyatların durumu. Bu arada başkası birini değiştirdiyse sunucu `409 plans_changed` ile cevap verir ve hiçbir şey yapmaz: `onMoved` planları yeniden okur, `moved` yazılanı korur ve diğer her alanın planı izlemesini sağlar, sayfa bunu söyler, bir sonraki kayıt da baştan sorar.

### plan-codes.tsx — Paddle fiyat kodları

#### `useLooks(draft, plan, keys)` (özel), `useJudgedCodes(...)`
Son tuştan yarım saniye sonra her yeni kod `GET /api/admin/plans/price?environment&interval&id` ile bir kez sorulur. Sunucunun aynı anda üç isteği Paddle'ı bekler, bir fazlası 503 `paddle_busy` alır: o kod biraz sonra yeniden sorulur (`busyPause`, `busyTries`). `cents`'i olmayan bir fiyat, sunucunun Paddle'a henüz sormadığıdır, örneğin bir env dosyasının kodları alındıktan sonra; o da yeni bir kod gibi sorulur. `useJudgedCodes` her kodun altına Paddle'ın orada ne sattığını ya da neden bu olamayacağını yazar: arşivlenmiş, başka bir aralık, dolar değil, denemesi ya da başka bir fiyatı olan bir ikiz. Production'da ay, planın söylediği kadar tutmalıdır; sandbox'ta fark yalnızca söylenir. Planın fiyatı değişebildiği sürece bir düğme Paddle'ın tutarını alır. Her yeni kodu sunucu yeniden kontrol eder. Kodları kayıtlı olanlarla aynı olan bir ay ya da yıl (`codesOf`) olduğu gibi kalır, sunucu ona bakmaz: tuhaf bir yanı varsa söylenir ve başka hiçbir şeyi durdurmaz.

#### `PlanCodes(...)`
Her ortam için dört alan: ay, denemesiz ay, yıl, denemesiz yıl. Ücretsiz deneme anahtarı altlarında durur.

### plan-draft.ts — yazılırken bir plan

Her sayı, bir insanın düşündüğü birimde bir metindir.

- `draftOf(plan)`, `copyOf(plan)`: bir planın ve bir kopyanın taslağı; kopya limitleri alır, adı, id'yi, notları, fiyatı ve kodları almaz, satışta da değildir.
- `moved(draft, before, now)`: bu arada değişen bir planın üstünde yazılanlar.
- `idOf(name)`: bir adın önerdiği kısa kod.
- `limitsOf`, `budgetsOf`, `centsOfDraft`, `pricesOf`: sunucunun aldığı hale geri çevirir. Null, limit yok demektir.
- `wrongIn(...)`: neyin yanlış olduğu, her alan için bir satır, başka bir planda olan bir ad da. `ranges`, `backend/src/auth/plans.cpp` içindeki `check_limits` ile aynı sınırları tutar; son söz sunucunundur.
- `changesIn(draft, kept)`: hangi parçaların değiştiği: sözler, sayılar, bir ortamın kodları.

### plan-cards.tsx — açılış sayfasındaki kartların metinleri

#### `PlanCards({ pricing, plans, language, words, onChange })`
Açılış sayfası editörünün parçası, fiyatlar bölümünde. Bir kartın adı ve fiyatı her zaman plandan gelir. Admin satıştaki her plan için notu, düğmeyi ve özellikleri başka sözlerle yazabilir; boş bir alan, planın kendiliğinden ne verdiğini placeholder olarak gösterir. Sözler planın adıyla bulunur. Hiçbir planın adı olmayanlar sonda listelenir ve kaldırılabilir. Bir kartın nasıl kurulduğu [`lib/plan-cards.ts`](../frontend-lib/part-2.md#frontendsrclibplan-cardsts--açılış-sayfasının-kartları) içindedir.

### plans-context.tsx ve plan-choice.tsx

`PlansContext` yaşayan her planı tutar, artık kimsenin satın alamadıklarını da: hesaplar, hediyeler ve başvurular onları hâlâ anar. `usePlans()` onu okur, `useGivable()` ücretli olanları en ucuzu önce verir. `PlanChoice` bir hediyenin planı için alandır: üç plana kadar haplar, daha çoğu için bir liste.

### CSS modülleri

- `gate.module.css`: kapının diyalogları.
- `forms.module.css`: kurulum sayfasının ve Planlar sayfasının kartları, satırları, alanları, etiketleri ve düğmeleri.
- `plans.module.css`: Planlar sayfasının listesi ve sayıları.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| Admin tarafı açık kalır | 8 saat | sunucu belirler, `kAdminHours` |
| E-postadaki kod | 10 dakika | sunucu `minutes` olarak söyler |
| `waitForMail` | 60 s | yeni bir e-posta istenene kadar |
| `pause` (plan-codes) | 500 ms | Paddle'a sorulmadan önce tuşsuz geçen süre |
| `busyPause`, `busyTries` (plan-codes) | 1,5 s, 8 | Paddle meşgulken bir kod yeniden sorulana kadar, ve kaç kez |
| `life` (app-code) | 90 s | uygulamanın kullanılmış bir kodu ne kadar hatırlanır |
| `mostPills` | 3 | bundan çok plan bir listedir |
| Planlar | en fazla 8 | sunucu `most` olarak söyler |
| Ad, kısa kod, not | 2-24, 2-24, 80 | `wrongIn` ve sunucu |

## Isıran şeyler

- `/api/admin/confirm`'in gövdesi ile değişikliğinki aynı olmalıdır. Onu bir kez, sorudan önce kur ve içine asla bir zaman ya da rastgele sayı koyma.
- Bir cevap `cancelled` ise hiçbir şey söyleme ve yazılanı bırak.
- Her sayfanın gösterdiği planlar sunucu sayfasından gelir (`state.plans`). Bir bileşenin state'indeki yeni bir liste diğer sayfalarda eski kalırdı.
- Bir planı yeniden adlandırmak, adminin açılış sayfasındaki kartına yazdığı sözleri geride bırakır; onlar adla bulunur.
- `plan-draft.ts` içindeki `ranges` ile sunucununkiler aynı olmalıdır, yoksa admin reddedilecek bir sayı için kodları yazar.

## Nasıl değiştirilir

1. **Bir değişikliği kritik yapmak ya da artık yapmamak.** Yalnızca `backend/src/site/critical.cpp` içindeki `kTable`'da, sözleriyle. Panel kendiliğinden uyar.
2. **Bir plana limit eklemek.** Önce sunucu (bkz. [backend-auth, 1. bölüm](../backend-auth/part-1.md)). Sonra `lib/plans.ts` içinde `PlanLimits` ve `perksOf`'ta bir satır, `plan-draft.ts` içinde bir aralık, `plan-editor.tsx` içinde bir alan ve `planWords.fields` içinde adı, iki dilde.
3. **Bir ret için sözcük eklemek.** `lib/i18n.ts` içinde `planWords.errors`, tek bir alanla ilgiliyse `fieldOfError`.
