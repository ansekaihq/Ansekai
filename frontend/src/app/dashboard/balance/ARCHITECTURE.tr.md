# Mimari: dashboard/balance

Klasör: `Ansekai/frontend/src/app/dashboard/balance`. Sembol sembol ayrıntı: [part-1.md](../../../../../guide/tr/frontend-dashboard-balance/part-1.md). Dizin: [README](../../../../../guide/tr/frontend-dashboard-balance/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve birbirleriyle konuşması

- `page.tsx`: sunucu bileşeni. Denetler (giriş, plan, faturalama açık mı), veriyi yükler, aşağıya prop olarak verir.
- `balance-view.tsx`: istemci bileşeni. Çizer, girdi alır, backend'i ve Paddle'ı çağırır.
- `balance.module.css`: ikisinin stilleri.
- Dışarıda: `@/lib/auth` (`getCurrentUser`, `getBilling`), `@/lib/billing` (`Balance`, `Overage`, `UsageCharge` tipleri, `dayText`, `pausedNote`), `@/lib/plans` (`ownPlan`, `freePlan`), `@/lib/paddle` (`loadPaddle`, `onPaddleEvent`), `LegalLinks`, `Notifications`. `/api/*` çağrıları `frontend/next.config.ts` içindeki rewrite (`source: "/api/:path*"`) ile backend'e gider. Frontend'de `app/api` klasörü yoktur.

```
 BalancePage --Suspense--> Balance (sunucu)
                              |  Promise.all(getCurrentUser, getBilling)
                              v
   redirect /login | redirect /dashboard | paused <p> | Notifications + BalanceView
```

## Ana veri akışları

Sayfa yükleme:
```
GET /dashboard/balance -> kabuk (h1, lead) -> Balance veriyi bekler -> prop'lar -> BalanceView
```

Bakiye ekleme:
```
"Add $X" tıkla -> topUp()
  before.current = balance.cents
  POST /api/billing/topup {cents, acceptTerms:true} -> {transactionId}
  loadPaddle(env, clientToken) -> Paddle.Checkout.open(overlay)
  Paddle "checkout.completed" -> waiting=true
     her 1500 ms: GET /api/billing (no-store)
        balance.cents != before VEYA 60 sn geçti -> router.refresh()
  (sunucu tarafı, bu modülde değil: Paddle webhook'u parayı ekler)
```

Stops: `saveStops()` -> POST `/api/billing/stops {regionsCents, gameCents}` -> tamam: "Saved." notu + `router.refresh()`.

Kimin ne gördüğü `overage.byBalance` değerine bağlıdır: çalışan abonelik yoktur, planın üstünü bakiye öder. Bu, Solo ve yöneticinin verdiği ücretli bir plandır. İkisi de stop'ların kartını alır; Solo iki stop'la, diğeri yalnızca oyununkiyle. Abonelikle kart, kredinin, bakiyenin ve ödeme kartının hangi sırayla ödediğini söyler.

## State ve nerede durduğu

- Veritabanı/backend: bakiye, yüklemeler, ücretler, stops, plan kredisi. Bu modül bunları saklamaz.
- Tarayıcı belleği (React state): `typed`, `accepted`, `pending`, `waiting`, `problem`, `stops`, `stopsNote`; ref `before`.
- Dosya: yok. Tarayıcı depolaması kullanılmıyor.
- Bir değişiklikten sonra `router.refresh()` sunucu bileşenini yeniden çalıştırır, prop'lar yenilenir.

## Thread'ler ve kilitler

Tarayıcı kodu tek thread'lidir. Kilit yok. Tek eşzamanlılık riski `setTimeout` zinciridir: bileşen kapanınca temizlenmez (part-1 içinde "Paddle'ı dinleyen useEffect" kısmına bakın). `Balance()` içindeki iki sunucu isteği `Promise.all` ile birlikte gider.

## Nasıl bozulur, nasıl toparlanır

- Kullanıcı yok: `/login` yönlendirmesi. Faturalama kapalı: durdurma notu (admin'in `billing.note` değeri veya `pausedNote`).
- Bakiye ekleme hataları koddan metne çevrilir: `email_required`, `balance_unavailable`, `too_many_topups`, yoksa `message` veya genel metin. Ağ hatası ya da `cdn.paddle.com` engelli: "Can't reach the server or Paddle..." metni. `pending` her durumda sıfırlanır.
- Webhook yavaşsa: 60 sn sonra sayfa yine de yenilenir; eski sayı sonraki yüklemeye kadar kalabilir.
- Stops hataları: `regions_below_game`, `invalid_amount`, yoksa genel metin. Kullanıcı tekrar deneyebilir.
- `saveStops()` içinde try/catch yok ama fetch hatası `.catch` ile null yapılır.

## Güvenlik sınırları

- Güvenir: kullanıcı, plan, faturalama ve tüm tutarlar için sunucuya; ödeme için Paddle'a.
- Tarayıcıda denetler: tutar `minCents` ile `maxCents` arasında mı, şartlar işaretli mi. Bunlar yalnız kolaylıktır; backend yeniden denetlemelidir (belirsiz: backend denetimleri burada okunmadı).
- Kart Ansekai'ye ulaşmaz; Paddle overlay'i alır. Sayfada yalnız herkese açık `clientToken` vardır.
- `unlimited` ve girişsiz kullanıcıların yönlendirilmesi sunucuda yapılır.
- Tüm metni React çizer (kaçışlı); admin notu `<p>` içine düz metin olarak girer.

## Performans sınırları

Çok küçük sayfa. Yoklama bir bakiye eklemede en çok yaklaşık 40 istektir (60 sn / 1,5 sn). `history` her çizimde sıralanır (boyutu yüklemeler ile bakiyeden ödenen ücretlerin sayısı kadar).

## Testler

(belirsiz: bu klasör için test dosyası bulunamadı; `frontend/e2e`, `frontend/tests` ve `e2e` içinde "balance" aramasında sonuç çıkmadı.)

## Nasıl eklenir / değiştirilir

- Yeni hızlı seçim tutarı: backend faturalama ayarını değiştirin; `balance.amounts` otomatik çizilir.
- Yeni bakiye ekleme hata metni: `topUp()` içinde `answer.error` koşul zincirini uzatın; backend aynı kodu göndermeli.
- Yeni stop: `stops` state'ine alan, bir input, `saveStops()` gövdesi, hata metni, `lib/billing.ts` içindeki `Balance` tipi ve backend işleyicisi ekleyin.
- Geçmişe yeni satır türü: `history`'ye bir dizi ekleyin, veriyi `Balance()` içinden `Props` ile geçirin.
- Faturalama kapalıyken metin: `page.tsx` içindeki `billing.enabled` dalını veya `lib/billing.ts` içindeki `pausedNote` değerini değiştirin.
- Yeni stil: `balance.module.css` içine sınıf ekleyin, `styles.name` ile kullanın.
