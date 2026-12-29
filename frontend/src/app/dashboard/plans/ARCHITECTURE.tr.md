# MİMARİ: dashboard/plans

Ansekai, çok oyunculu oyunlar için bir backend'dir. Bu klasör, müşteri panelinin (Next.js) "Plan" kısmıdır. Her dosyanın ayrıntısı: [guide/tr/frontend-dashboard-plans/part-1.md](../../../../../guide/tr/frontend-dashboard-plans/part-1.md). Dizin: [README](../../../../../guide/tr/frontend-dashboard-plans/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve birbirleriyle konuşması

```
/dashboard/plans            page.tsx (server) --> SubscriptionCard (client)
                                             '--> PlanPicker (client)
/dashboard/plans/checkout   checkout/page.tsx (server) --> CheckoutForm (client)
/dashboard/plans/apply      apply/page.tsx (server)    --> ApplyForm (client)
```

- Server sayfaları (3 tane `page.tsx`), `@/lib/auth` içindeki `getCurrentUser`, `getBilling`, `getGames`, `getPlanRequest` ile veri okur, ekran anlamsızsa yönlendirir ve düz prop'ları aşağı verir.
- `@/lib/site` içindeki `getSite`'ı da okurlar: `site.plans` satıştaki planlardır, limitleriyle birlikte; `ownPlan(user)` ise hesabın planıdır, artık kimse alamıyorsa bile. O zaman fiyatına göre diğerlerinin arasında, kendi limitleriyle durur. Sitede oyunların mailleri için adresler varsa (`readyMail`), `PlanPicker` bir planın günlük mail sayısını bir satır olarak ekler.
- Client component'ler `/api/...` adreslerine `fetch` atar. `next.config.ts`, `/api/:path*` isteklerini C++ backend'e yönlendirir (rotalar: `backend/src/billing/billing.cpp`, `backend/src/site/plan_requests.cpp`).
- Yardımcılar: `@/lib/billing` (`money`, `priceText`, `trialText`, `everyText`, `twelveMonthsText`, `buyable`, `shownInterval`, `pausedNote`), `@/lib/paddle` (`loadPaddle`, `onPaddleEvent`), `@/lib/countries` (`guessCountry`), `@/lib/plans` (`perksOf`, `statsOf`, `byPrice`, `ownPlan`).
- Ödemeler açıkken Paddle kodu olmayan ücretli plan gösterilmez, yıllık kodu olmayan ise aylığında kalır. Yükseltme mi geçiş mi olduğunu fiyat belirler, listedeki yer değil.
- `SubscriptionCard` aboneliğin gerçekte ne tuttuğunu söyler (`cents`, `currency`); bu, planın şimdi satıldığı fiyattan farklı olabilir. Onlar yoksa hiç fiyat söylemez.
- Sayfalar sadece query string ile bağlanır: `?plan=&interval=` ve `?plan=`.

## Ana veri akışları

Ücretli plan satın alma:

```
PlanPicker linki --> checkout/page.tsx kontrolleri --> CheckoutForm
 kullanıcı şartları işaretler --> POST /api/billing/checkout {plan, interval, acceptTerms}
                  <-- {customerId, priceId, userId, proof}  (buyer ref'inde tutulur)
 loadPaddle --> Paddle.Checkout.open (inline, customData.user_id ve proof)
 Paddle olayları: checkout.loaded/updated --> totals (vergi) Order kutusunda görünür
                  checkout.completed --> paid=true --> her 1500 ms GET /api/billing yoklaması
 Paddle --webhook--> backend planı açar
 yoklama subscription.plan == alınan plan görür (veya 60 sn) --> /dashboard/plans
```

Solo'ya geçiş: `CheckoutForm.confirm` --> `POST /api/plan {plan}` --> `/dashboard`.

Abonelik işlemleri: `SubscriptionCard.post` --> `POST /api/billing/portal|cancel|resume` --> yeni sekme (portal) veya `router.refresh()`. İkinci bir aboneliği olan hesap (`GET /api/billing` içindeki `otherSubscriptions`) iki kez ödediğini okur: iptal hepsini bitirir, resume gösterileni tutar (`subscriptionId`).

Admin'den isteme: `ApplyForm.send` --> `POST /api/plan-requests` --> durum bildirimi; admin cevabı e-postayla verir (admin tarafı bu modülde değil).

## State ve nerede durduğu

- Bellek (tarayıcı): React state'i (`interval`, `pending`, `problem`, `confirming`, `accepted`, `totals`, `paid`, form alanları) ve `buyer`, `waiting` ref'leri. Sayfa yenilenince kaybolur.
- Veritabanı (backend): plan, abonelik, ücretler, plan istekleri, şartların kabulü. Bu modül kendisi hiçbir şey saklamaz.
- Paddle: müşteri, abonelik, ödeme.
- Dosya: yok. Burada localStorage veya cookie yazılmaz.
- Bir değişiklikten sonra gerçek durum hep sunucudan gelir: `router.refresh()` veya `/api/billing` yoklaması.

## Thread'ler ve kilitler

Tarayıcı kodu tek thread'lidir. Tek korumalar: `pending` (istek sürerken butonları kapatır), `waiting` ref'i (tek yoklama döngüsü), `buyer` ref'i (sayfa ziyaretinde tek müşteri). Kilit yok.

## Nasıl bozulur, nasıl toparlanır

- Ağ hatası: "Can't reach the server. Check your connection." mesajı; kullanıcı tekrar dener.
- Checkout'ta backend hata kodları: `too_many_games`, `too_much_data`, `already_subscribed`, `email_required`, yoksa `message`.
- Paddle.js engellenir veya açılmazsa: `cdn.paddle.com` kontrol mesajı; `opened` olduktan sonra kutu kilitlidir, tekrar denemek için sayfa yenilenir.
- Webhook geç gelirse: 60 sn sonra kullanıcı `/dashboard/plans` sayfasına döner; plan gelince yenileme onu gösterir.
- Ödeme başarısız (`past_due`): kart uyarı gösterir; kullanıcı Paddle portalını açar.
- URL elle yazılırsa: server sayfaları `/dashboard/plans`, `/dashboard` veya `/login` adresine yönlendirir.

## Güvenlik sınırları

- Güvenir: oturuma (`getCurrentUser`) ve backend cevaplarına. URL'ye güvenmez: `plan` ve `interval`, `site.plans` ve `billing.intervals` ile eşleştirilir.
- Kart bu koda hiç uğramaz; formu Paddle çizer. Planı sadece webhook açar, tarayıcı asla.
- Yönlendirmeler güvenlik değil, kullanım kolaylığıdır. Oyun sayısı, veri boyutu ve mevcut abonelik kurallarını backend de denetlemelidir (bu yüzden yukarıdaki hata kodları var).
- Başvuru formu: e-posta formdan değil, sunucudaki hesaptan gelir.
- Şartların kabulü `acceptTerms: true` ile gönderilir ve backend saklar.

## Performans sınırları

Küçük sayfalar. Yoklama en fazla 60 sn boyunca 1,5 sn'de bir istektir. Server sayfaları okumalarını `Promise.all` ile yapar. Paddle.js sadece şartlar kutusu işaretlenince yüklenir.

## Testler

Bu klasörde yok. Kartların metinlerini ve sayılarını `src/lib/plans.test.ts`, bir kartın gösterdiği aralığı `src/lib/billing.test.ts` denetler.

## Nasıl eklenir / değiştirilir

1. Yeni ücretli plan: yönetici, admin tarafının Planlar sayfasında yapar. Burada değişiklik gerekmez.
2. Yeni checkout hata metni: `checkout-form.tsx` içindeki `send` fonksiyonuna bir dal ekle.
3. Yeni başvuru alanı: `apply-form.tsx` içinde state ve input, `send` içinde JSON gövdesi, `errors` içinde metin; backend rotası ve `@/lib/auth` içindeki `PlanRequest`.
4. Ödeme sonrası bekleme süresi: `checkout-form.tsx` içindeki ikinci `useEffect`'te `1500` ve `60_000` değerleri.
5. Yeni abonelik işlemi: `subscription-card.tsx` içinde `post` birleşimini genişlet, buton ekle, backend'e `/api/billing/<ad>` ekle.
6. `checkout.module.css` içindeki sınıfları, `apply-form.tsx` onları yeniden kullandığı için kontrol etmeden yeniden adlandırma.
7. Her özellik için CHANGELOG.md'de Unreleased altına bir satır ekle.
