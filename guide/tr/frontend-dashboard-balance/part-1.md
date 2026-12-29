# frontend-dashboard-balance — bölüm 1: Bakiye sayfası (page.tsx, balance-view.tsx)

## Bu bölüm nedir

Ansekai, oyun backend platformudur. Web paneli ("dashboard"), `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Bu bölüm, panelin `/dashboard/balance` yolundaki **Bakiye sayfasıdır**. Bakiye, Ansekai içindeki paradır ve cent olarak sayılır. İki tür para vardır: **plan kredisi** (planın verdiği aylık tutar, her ay yeniden başlar) ve **eklenen bakiye** (kullanıcının kendi yüklediği para, süresi dolmaz). Plan üstündeki kullanım (daha fazla bölgede oda, plan üstü kullanım) bunları şu sırayla harcar: önce plan kredisi, sonra eklenen bakiye, sonra (abonelikle) kart. Solo'nun kartı yoktur, yöneticinin verdiği ücretli bir planın da.

Bölüm iki dosyadan oluşur. `page.tsx` bir sunucu bileşenidir (server component): sunucuda çalışır, kullanıcı ve fatura verisini yükler, neyin gösterileceğine karar verir (yönlendirme, "durduruldu" notu veya gerçek sayfa). `balance-view.tsx` bir istemci bileşenidir (client component, `"use client"`): tarayıcıda çalışır, sayıları çizer, bakiye yükleme formunu, kartı olmayan hesapların "stops" (durma eşiği) formunu ve geçmiş listesini yönetir. Klasördeki üçüncü dosya `balance.module.css` bu parçanın dışındadır (iki dosyayı da biçimlendirir, bkz. "Dosyalar").

Ödemeler, kartı alan, vergileri halleden ve faturayı gönderen bir ödeme şirketi olan **Paddle** üzerinden yapılır. Kart hiçbir zaman Ansekai sunucusuna ulaşmaz. Sayfa sunucudan bir Paddle işlem kimliği (transaction id) ister, sonra bir Paddle overlay'i (sayfa üstünde açılan pencere) açar. Paddle ödemenin bittiğini bildirince bir webhook (Paddle'dan Ansekai sunucusuna yapılan çağrı) parayı ekler; sayfa yeni tutarı görene kadar yoklama (polling) yapar.

## Baştan sona nasıl çalışır

```
browser GET /dashboard/balance
  -> BalancePage (static shell: h1 + lead text)
      -> Suspense -> Balance (async server component)
           getCurrentUser() + getBilling()   (in parallel)
           no user            -> redirect /login
           plan "unlimited"   -> redirect /dashboard
           billing disabled   -> paused note
           else -> Notifications + BalanceView (client)
                     |
   user picks amount, ticks terms, clicks "Add $X"
     topUp(): POST /api/billing/topup {cents, acceptTerms:true}
        -> transactionId -> loadPaddle() -> Paddle.Checkout.open(overlay)
     Paddle event "checkout.completed"
        -> waiting=true, poll GET /api/billing every 1.5 s
           until balance.cents changed or 60 s passed
        -> router.refresh()  (server component runs again with new data)
   no card (Solo, a given plan): saveStops(): POST /api/billing/stops -> router.refresh()
```

Sunucu tarafında veri `@/lib/auth` içindeki `getBilling()` fonksiyonundan, tipler `@/lib/billing` içinden gelir. Bu sayfaya giden kenar çubuğu bağlantısı `app/dashboard/dashboard-nav.tsx` içinde yapılır (yalnızca planlar gösteriliyorsa). `BalanceView`'i başka hiçbir yer içe aktarmaz (import etmez).

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/balance/page.tsx` — sunucu sayfası: kontroller ve veri yükleme

Sayfa metadata'sını, varsayılan sayfa bileşenini dışa aktarır ve bir tane özel (private) async bileşen içerir. İçe aktarmalar: `redirect`, `Suspense`, `Notifications` bileşeni, `getBilling`, `getCurrentUser`, `pausedNote`, CSS modülü ve `BalanceView`.

#### `metadata`
Next.js `Metadata` nesnesi. Tarayıcı sekmesi başlığını "Balance · Ansekai" yapar. Next.js'in kendisi okur.

#### `Balance()` (özel async bileşen)
Kullanıcıyı ve fatura durumunu `Promise.all([getCurrentUser(), getBilling()])` ile yükler (iki istek aynı anda, böylece daha hızlı). Sonra şu sırayla ilerler:
1. Kullanıcı yoksa: `redirect("/login")`.
2. `user.plan === "unlimited"` ise: `redirect("/dashboard")`. Koddaki yorum: tüm sınırları kaldırmış bir sunucuda hiçbir şey ödenmez, bu yüzden sayfanın anlamı yoktur.
3. `billing.enabled` false ise: durdurulma metniyle bir paragraf döndürür. Metin, yöneticinin `billing.note` değeridir (kırpılmış) ya da boş/yoksa varsayılan `pausedNote` metnidir ("Online purchases are paused for now. Contact us and we will set up {plan} for your account."). `{plan}`, `replaceAll` ile "a balance" ifadesiyle değiştirilir.
4. Aksi halde, içinde `Notifications` bulunan bir `div.corner` çizer (props: `solo` = plan "solo" mu, ve kullanıcının `email` değeri), ardından `BalanceView`'i şu değerlerle çizer: `balance`, `overage`, `charges` (yalnızca `fromBalance` değeri true olanlar kalacak şekilde süzülmüş, yani karttan değil bakiyeden ödenen kullanım ücretleri), `plan`, `environment` (Paddle için "sandbox" veya "production") ve `clientToken` (Paddle'ın herkese açık istemci token'ı).
Yan etkiler: auth/billing yardımcıları aracılığıyla backend'e ağ çağrıları; yönlendirmeler. Yalnızca `BalancePage` tarafından çağrılır.
Uç durumlar: `billing.enabled` kontrolü tipi daralttığı için `billing.balance`, `billing.overage` vb. yalnızca etkin (enabled) dalında bulunur.

#### `BalancePage()` (varsayılan dışa aktarım)
Sayfanın kendisi. `div.page`, bir `h1` "Balance", bir giriş cümlesi ("Your plan gives credit every month, what you add never expires.") ve `Balance` etrafında `Suspense` çizer (`fallback={null}`, yani veri yüklenirken hiçbir şey görünmez). Next.js tarafından yol (route) için çağrılır.

### `Ansekai/frontend/src/app/dashboard/balance/balance-view.tsx` — istemci görünümü: sayılar, bakiye yükleme, stops, geçmiş

Bir istemci bileşeni. `useRouter`, `useEffect`, `useRef`, `useState`, `LegalLinks` bileşeni, `dayText` yardımcısını ve `@/lib/billing` içinden `Balance`/`Overage`/`UsageCharge` tiplerini, `@/lib/plans` içinden `freePlan`'i ve `OwnPlan` tipini, `@/lib/paddle` içinden `loadPaddle`/`onPaddleEvent` fonksiyonlarını kullanır.

#### `legalNames` (sabit)
`{ terms: "Terms of Service", privacy: "Privacy Policy", refunds: "Refund Policy" }`. `LegalLinks`'in "I have read and accept the {terms}, the {refunds} and the {privacy}." cümlesine yerleştirdiği üç bağlantının görünen adları.

#### `dollars(cents)` (özel)
Cent'i `$12.50` gibi metne çevirir. Mutlak değeri iki ondalıkla kullanır ve negatiflerde `-` işaretini `$` öncesine koyar (yani -250, `-$2.50` olur). Sayfanın her yerinde kullanılır. Yan etkisi yoktur.

#### `renewal()` (özel)
Gelecek ayın ilk gününün (UTC) metnini `dayText` aracılığıyla döndürür. Plan kredisinin yeniden başladığı gün budur. Tarayıcı saatini (`new Date()`) kullanır, yani kullanıcının makinesini izler, ancak hesabı UTC'de yapar.

#### `Props` (tip)
`balance: Balance`, `overage: Overage`, `charges: UsageCharge[]`, `plan: OwnPlan`, `environment`, `clientToken`. `Balance` tipi (`lib/billing.ts` içinden) şunları içerir: `cents` (kullanım bunu aştıysa sıfırın altına inebilir), `stopRegionsCents`, `stopGameCents` (kartı olmayan bir hesabın durduğu yerler), `amounts` (hızlı seçim tutarları), `minCents`/`maxCents` (elle yazılan tutar aralığı), `topups` (`{at, cents, refundedCents}` listesi), `gifts` (`{at, cents}` listesi, yöneticinin verdikleri; eski bir sunucunun cevabında yoktur). `Overage` içinde `credit` (bu ayki plan kredisi), `used` (bunun harcanan kısmı) ve `byBalance` (çalışan abonelik yok, planın üstünü bakiye öder; eski bir sunucunun cevabında yoktur) vardır; bu sayfanın kullanmadığı başka alanlar da vardır.

#### `BalanceView(props)` (dışa aktarılan bileşen)
Sayfanın tüm etkileşimli kısmı. Her render'da hesapladığı değerler:
- `solo`: plan "solo" mu. Ek bölgelerin stop'u yalnızca Solo'da vardır.
- `byBalance`: Solo ya da `overage.byBalance`. Böyle bir planın arkasında kart yoktur. "Önce ne ödenir" kartı yerine stops formunu (aşağıya bakın) alır ve metinleri karttan söz etmez.
- `creditLeft = max(overage.credit - overage.used, 0)` ve `creditShare`: kalan kredinin yüzdesi (kredi 0 ise 0), ölçer çubuğunun genişliği için kullanılır.

State (hepsi `useState`, aksi belirtilmedikçe):
- `typed`: tutar kutusundaki metin. İkinci hızlı seçim tutarıyla (`balance.amounts[1]`) başlar, ikinci yoksa birinciyle, 100'e bölünür.
- `amount = Math.round(Number(typed) * 100)`: cent cinsinden tutar.
- `fits`: tutar sonlu bir sayıdır ve `minCents` ile `maxCents` arasındadır (uçlar dahil).
- `accepted`: şartlar onay kutusu.
- `pending`: sunucuya giden istek sürüyor.
- `waiting`: ödeme Paddle'da tamamlandı ve sayfa webhook'u bekliyor.
- `problem`: bakiye yükleme için hata metni veya null.
- `before` (bir `useRef`): bakiye yükleme başladığındaki cent cinsinden bakiye. State değil ref'tir, böylece yoklama döngüsü yeniden render olmadan her zaman en yeni değeri okur.
- `stops`: iki stop tutarının dolar cinsinden, iki ondalıklı metinleri; `stopRegionsCents` ve `stopGameCents` değerlerinden başlatılır.
- `stopsNote`: stops kaydetme sonucunun `{ok, text}` mesajı veya null.

**Paddle'ı dinleyen `useEffect`.** `onPaddleEvent` ile abone olur ve abonelikten çıkma fonksiyonunu döndürür (böylece temizlik yapar). `checkout.completed` dışındaki tüm olayları yok sayar. Bu olay gelince: `setWaiting(true)`, başlangıç zamanını hatırlar, sonra `look()` çalıştırır. `look()`, `/api/billing` adresini `cache: "no-store"` ile çeker; ağ hatası null olur. Yanıt başarılıysa `{balance?: Balance}` okur. Yeni `balance.cents`, `before.current` değerinden farklı olunca ya da 60 saniyeden fazla geçince durur. Durmak, `setWaiting(false)` ve `router.refresh()` demektir (sunucu bileşenini yeniden çalıştırır, böylece tüm sayılar güncellenir). Aksi halde `setTimeout` ile 1500 ms sonra kendini yeniden çağırır. Neden: para Paddle webhook'u ile eklenir ve webhook overlay kapandıktan biraz sonra gelebilir. Bağımlılık listesi `[router]`'dır.
Uç durumlar: webhook 60 saniyeden uzun sürerse sayfa yine de yenilenir ve eski sayı, sonraki bir yeniden yüklemeye kadar görünür. Bakiye ilgisiz bir nedenle değiştiyse (örneğin aynı anda bir ücret kesilmesi), yoklama erken ya da geç durabilir. Zaman aşımı zincirinin temizliği yoktur; bileşen kaldırılırsa (unmount) bekleyen bir `setTimeout` bir kez daha çalışıp kaldırılmış bileşende state ayarlayıcılarını çağırabilir (React 18+ içinde zararsızdır, ama 60 saniyelik süre bitene kadar yoklamaya devam eder).

**`topUp()` (async iç fonksiyon).** `pending`'i ayarlar, `problem`'i temizler, `before.current = balance.cents` saklar. `/api/billing/topup` adresine JSON `{cents: amount, acceptTerms: true}` POST eder. Yanıtı `{error?, message?, transactionId?}` olarak okur (bozuk JSON gövdesi `{}` olur). Yanıt ok değilse veya `transactionId` yoksa, hata kodunu insan okuyabilir bir metne eşler:
- `email_required`: hesapta e-posta yok, Paddle faturaları bir e-postaya gönderir; yönetici bunu yönetici tarafındaki Setup sayfasından ekler.
- `balance_unavailable`: bu sunucuda henüz bakiye satın alınamaz.
- `too_many_topups`: bir saat içinde çok fazla bakiye yükleme; açık olanı bitirin veya sonra deneyin.
- diğer her şey: `answer.message` veya "Something went wrong. Try again."
Aksi halde `loadPaddle(environment, clientToken)` çağırır (Paddle betiğini cdn.paddle.com adresinden bir kez yükler) ve `paddle.Checkout.open`'ı `transactionId` ile şu ayarlarla çağırır: overlay görünümü, açık tema (light), `allowLogout: false`, `showAddDiscounts: false`. Fırlatılan bir hata (ağ ya da betik engellenmesi) "Can't reach the server or Paddle..." metnine dönüşür. Sonunda `setPending(false)` çağrılır. Ödeme düğmesinin `onClick`'inden çağrılır. Not: düğme `accepted` ve `fits` olmadıkça devre dışıdır, yani sunucu `acceptTerms: true` değerini ancak kutu işaretlendikten sonra alır. Sunucu yine de tutar aralığını kendisi kontrol etmelidir (belirsiz: sunucu tarafı kontroller backend'dedir, bu bölümde okunmadı).

**`saveStops()` (async iç fonksiyon, yalnızca `byBalance`).** Notu temizler, `{regionsCents, gameCents}` değerlerini (dolar metni çarpı 100, yuvarlanmış) `/api/billing/stops` adresine POST eder. Sunucu, bölgelerin stop'u oyununkinin altındaysa reddeder. Solo olmayan bir planda o alan görünmez; sayfa ikisinden yükseğini gönderir, böylece oyununkini izler. Ağ hatası null olur. Başarılıysa: "Saved." notu ve `router.refresh()`. Hata olursa şöyle eşler: `regions_below_game` için "More regions have to stop at the same amount as the game or before it."; `invalid_amount` için "More regions keep $1.00 at least and the game $0.50."; diğer her şey için "Couldn't save that. Try again." Koddaki yorum, iki stop'un da bakiyenin küçük bir kısmını sakladığını, böylece çalışan odaların kendiliğinden bitebildiğini söyler. Burada istemci tarafı doğrulama yoktur; kararı sunucu verir. Boş girdi 0 cent olur ve sunucu bunu invalid_amount olarak reddeder.

**`history`.** `balance.topups` (metin "Added", pozitif cent, `refundedCents > 0` ise `dollars(refundedCents)` ile "$X refunded" notu), `balance.gifts` (metin "Gift", pozitif cent) ve `charges` (bakiyeden ödenen kullanım ücretleri; metin Solo için "Use above the credit", diğerlerinde "Use above <PlanName>"; negatif cent) öğelerinden kurulan bir liste. ISO tarih metinleri `localeCompare` ile karşılaştırılarak en yeni önce olacak şekilde sıralanır (ISO metinleri zamana göre sıralandığı için işe yarar).

**Ne çizer.**
1. Üç kutulu `section.stats`: "Available" (`creditLeft + balance.cents`; Solo, kartı olmayan başka bir plan ve kartı olan bir plan için ayrı bir ipucuyla), "Plan credit" (`creditLeft`, erişilebilir bir `role="meter"` çubuğu, metin "Of $X this month, starts again on <renewal>. Goes first.") ve "Added" (`balance.cents`, "Never expires. Goes after the plan credit", abonelikle ek olarak ", before your card.").
2. "Add balance" kartını içeren `div.grid`: hızlı seçim düğmeleri (`role="radio"`, tutar düğmeyle eşitse işaretli; etiket ".00"ı atar, yani `$10.00`, `$10` görünür), herhangi bir tutar için sayı girişi (min/max balance'tan, step 1), `fits` değilse ve kutu boş değilse bir hata satırı ("From $min to $max at once."), `LegalLinks` ile şartlar onay kutusu, ödeme düğmesi, sorun satırı (`role="alert"`) ve ödemeyi Paddle'ın yaptığını, kartın bu sunucuya hiç ulaşmadığını söyleyen küçük bir not satırı. Ödeme düğmesi; kabul edilmediğinde, `fits` değilken, `pending` veya `waiting` iken devre dışıdır. Etiketi: beklerken "Adding it to your balance...", `pending` iken "Opening Paddle...", geçerliyse `Add $X`, aksi halde "Add balance".
3. Izgaradaki ikinci kart: `byBalance` iken "When it runs low"; Solo'da iki sayı girişi (regions stop, min 1 ve game stop, min 0.5, ikisi de step 0.5), başka bir planda yalnızca ikincisi ve durum mesajlı bir Save düğmesi. Bir ipucu satırı şunu der: "Both stop smoothly: nothing new starts, rooms that run end by themselves, paid from what is left." Tek stop varken "It stops smoothly" ile başlar. Anlamı: "Stop more regions" yeni odaların yalnızca ilk bölgede ve oyunun ana bölgesinde açılması demektir; "Stop the game" daha fazla para eklenene kadar oyuncuların yeni bir şey başlatamaması demektir. Abonelikle "What pays first": sıralı bir liste (plan kredisi, eklenen bakiye, Plan sayfasındaki sınırlara kadar her hafta kart).
4. `history` boş değilse bir "History" kartı; her satır metni, tarihi (`dayText`) ve notu, ayrıca `data-sign` değeri "minus" veya "plus" olan tutarı gösterir (CSS rengi için), pozitiflere artı işareti eklenir.
Satır anahtarları `at + text`'tir; aynı zaman ve metne sahip iki kayıt çakışır (uç durum).

### `Ansekai/frontend/src/app/dashboard/balance/balance.module.css` — stiller (bu parçada değil)
Tek satır: iki dosyanın CSS modülü (page, lead, corner, paused, stats, stat, total, meter, grid, card, amounts, amount, custom, money, accept, pay, error, fine, hint, stop, save, quiet, saved, order, history). Bu bölüm için okunmadı, bu yüzden tam kurallar belirsiz.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `legalNames` | Terms of Service / Privacy Policy / Refund Policy | Kabul cümlesindeki bağlantı adları |
| Poll interval | 1500 ms | Ödemeden sonra `/api/billing`'e bakışlar arasındaki bekleme |
| Poll timeout | 60 000 ms | Bu süreden sonra bakmayı bırak ve yine de yenile |
| `balance.amounts` | sunucudan | Cent cinsinden hızlı seçim tutarları |
| `balance.minCents` / `maxCents` | sunucudan | İzin verilen elle yazılan tutar aralığı (uçlar dahil) |
| Varsayılan yazılan tutar | `amounts[1]`, yoksa `amounts[0]` | Kutunun başlangıç değeri |
| Regions stop minimumu (UI) | $1.00, step 0.5 | Sunucu hata metniyle uyumlu |
| Game stop minimumu (UI) | $0.50, step 0.5 | Sunucu hata metniyle uyumlu |
| Paddle checkout | overlay, light, no logout, no discounts | `Checkout.open` seçenekleri |
| `pausedNote` | "Online purchases are paused..." | Faturalama kapalıyken varsayılan metin |

## Dikkat edilmesi gerekenler

- Bakiye yalnızca Paddle webhook'u gelince artar. Arayüz parayı asla kendisi eklemez; yalnızca yoklar. Webhook yavaşsa veya bozuksa kullanıcı öder ve 60 saniye boyunca hiçbir şey görmez.
- `before.current`, ödeme tamamlandığında değil `topUp()` başladığında ayarlanır. Bu arada başka bir nedenle olan bakiye değişikliği beklemeyi erken bitirir.
- `unlimited` planlar yönlendirilir; `unlimited` bir kullanıcı bu adresi açarsa `/dashboard`'da biter.
- "Paused" dalı `{plan}` ifadesini "a balance" sözcükleriyle değiştirir, bu yüzden özel bir yönetici notunun bununla anlamlı olması gerekir.
- `charges` yalnızca `fromBalance` olanlara süzülür; karttan ödenen ücretler bu geçmişte hiç görünmez.
- `Available`, `creditLeft + balance.cents` değeridir. `balance.cents` negatif olabilir (kullanım onu aştı), bu yüzden Available plan kredisinden düşük olabilir.
- Hata metinleri tam kodlarla eşleştirilir (`email_required`, `balance_unavailable`, `too_many_topups`, `regions_below_game`, `invalid_amount`). Backend bir kodu yeniden adlandırırsa kullanıcı genel metni görür.
- `/api/billing/*` yolları Next.js route handler'ları veya proxy'lerdir (belirsiz: `frontend/src` içinde `app/api/billing` klasörü yok, bu yüzden büyük olasılıkla başka bir yerde, örneğin Next yapılandırmasında veya middleware'de proxy ediliyor; kontrol edilmedi).
- Buradaki metinler bilerek yalnızca İngilizcedir (projenin bildirimlerin İngilizce kalacağı notuna bakın).
- Sayı girişleri `Number(typed)` kullanır; ondalık işareti olarak virgül (`12,5` gibi) NaN olur ve tutar `fits` tarafından reddedilir.

## Nasıl değiştirilir

- **Yeni bir hızlı seçim tutarı eklemek:** burada yapılmaz. `balance.amounts` backend'in faturalama ayarlarından gelir; orada değiştirin. `BalanceView` içindeki düğmeler bu diziden otomatik çizilir.
- **Yeni bir bakiye yükleme hata mesajı eklemek:** `balance-view.tsx` içinde, `topUp()` içindeki `answer.error` koşul zincirini genişletin. Backend'in aynı kodu döndürdüğünden emin olun.
- **Başka bir stop eklemek:** `stops` state'ine bir alan ekleyin, "When it runs low" kartına etiketli bir giriş koyun, `saveStops()` içindeki JSON gövdesine dahil edin, hata metnini ekleyin ve `lib/billing.ts` içindeki `Balance` tipini ile `/api/billing/stops` handler'ını genişletin.
- **History'de başka türde bir satır göstermek:** `BalanceView` içindeki `history` yayılımına (spread) `{at, text, cents, note}` içeren bir dizi ekleyin ve veriyi `page.tsx` içindeki `Balance()` üzerinden `Props` ile geçirin.
- **Faturalama kapalıyken unlimited olmayan bir planın gördüğünü değiştirmek:** `page.tsx` içindeki `Balance()` fonksiyonunun `billing.enabled` dalını düzenleyin ya da `lib/billing.ts` içindeki `pausedNote`'u değiştirin.
