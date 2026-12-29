# frontend-dashboard-balance: modül dizini

## Bu modül nedir

Ansekai bir oyun backend platformudur. Web paneli ("dashboard"), `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Bu modül panelin tek bir sayfasıdır: **Bakiye sayfası**, yol `/dashboard/balance`, klasör `Ansekai/frontend/src/app/dashboard/balance`.

Sayfa, kullanıcının Ansekai içindeki parasını cent olarak gösterir:

- **Plan kredisi (plan credit)**: planın her ay verdiği tutar. Her ay yeniden başlar.
- **Eklenen bakiye (added balance)**: kullanıcının yüklediği para. Süresi dolmaz.

Sayfa bakiye eklemeyi sağlar (ödeme **Paddle** ile yapılır; Paddle kartı alan ve faturayı gönderen bir ödeme şirketidir), geçmişi gösterir ve Solo planında iki "stop" (durma eşiği) ayarlatır. Bakiye bu tutarlara düşünce önce ek bölgelerde yeni oda açılmaz, sonra oyun yeni bir şey başlatmaz. Aboneliği olmayan ücretli bir plan, örneğin yöneticinin verdiği, da bakiyeden devam eder. Onun yalnızca oyun için stop'u vardır.

Bu metindeki kelimeler: **server component** sunucuda çalışır ve hazır HTML gönderir. **client component** (`"use client"`) tarayıcıda çalışır. **webhook**, Paddle'ın Ansekai sunucusuna yaptığı çağrıdır. **room** (oda) çalışan bir oyun oturumudur. **region** (bölge) odaların çalışabildiği yerdir (veri merkezi).

## Sistemde nerede durur

```
Next.js router --> page.tsx (sunucu) --> getCurrentUser(), getBilling()  [@/lib/auth]
                        |                       |
                        |                       +--> backend billing API (bkz. ../backend-billing/README.md)
                        +--> Notifications bileşeni, BalanceView (istemci)
BalanceView --> fetch /api/billing, /api/billing/topup, /api/billing/stops
               (frontend/next.config.ts içindeki rewrite ile backend'e yönlenir)
            --> Paddle script'i (cdn.paddle.com), @/lib/paddle üzerinden
```

- Kim çağırır: Next.js, yol için. Yan menü bağlantısı `app/dashboard/dashboard-nav.tsx` içinde yapılır (yalnız planlar gösterilirken). `BalanceView`'i başka kimse import etmez.
- Neyi çağırır: `@/lib/auth` içinden `getCurrentUser`/`getBilling`, `@/lib/billing` içinden tipler ve yardımcılar, `@/lib/paddle` içinden `loadPaddle`/`onPaddleEvent`, `LegalLinks`, `Notifications`.

## Dosyalar

| Dosya | Ne içerir | Bölümde nerede |
|---|---|---|
| `page.tsx` | Sunucu sayfası: `metadata`, özel `Balance()` (yönlendirmeler, durdurma notu, veri yükleme), varsayılan `BalancePage()` | [page.tsx](part-1.md#dosyalar), [metadata](part-1.md#metadata), [Balance()](part-1.md#balance-özel-async-bileşen), [BalancePage()](part-1.md#balancepage-varsayılan-dışa-aktarım) |
| `balance-view.tsx` | İstemci görünümü: `legalNames`, `dollars`, `renewal`, `Props`, `BalanceView` (bakiye ekleme, yoklama, stops, geçmiş, çizim) | [Dosyalar](part-1.md#dosyalar) |
| `balance.module.css` | İki dosyayı da biçimlendiren CSS modülü (page, lead, corner, paused, stats, stat, total, meter, grid, card, amounts, amount, custom, money, accept, pay, error, fine, hint, stop, save, quiet, saved, order, history) | [Dosyalar](part-1.md#dosyalar) |

Ayrıca bkz. part-1.md içindeki [ayarlar tablosu](part-1.md#ayarlar-sabitler-ve-sınırlar), [Dikkat edilmesi gerekenler](part-1.md#dikkat-edilmesi-gerekenler) ve [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir) başlıkları.

## Anahtar kavramlar

- **Önce plan kredisi, sonra eklenen bakiye, sonra kart** (kart yalnızca abonelikle, `byBalance` abonelik olmadığını söyler). Sayfa kullanıcıya bu sırayı söyler.
- **Available (Kullanılabilir)** = kalan plan kredisi + eklenen bakiye. Eklenen bakiye eksiye düşebilir.
- **Webhook sonra yoklama**: arayüz asla para eklemez. Paddle sunucuyu çağırır, sunucu parayı ekler, sayfa her 1,5 sn'de `/api/billing` adresine bakar (en çok 60 sn), sonra `router.refresh()` çağırır.
- **Stops**: `stopRegionsCents` (bu yalnızca Solo'da vardır) ve `stopGameCents`, `/api/billing/stops` ile kaydedilir.
- **Durdurulmuş faturalama**: `billing.enabled` false ise yalnız bir not gösterilir.
- **unlimited plan**: `/dashboard` sayfasına yönlendirilir.

## Yeni gelen için okuma sırası

1. Bu README, sonra [part-1.md](part-1.md) girişi.
2. `page.tsx`: sunucuda neler denetleniyor.
3. `balance-view.tsx`: önce `Props`, sonra state, sonra `useEffect` (Paddle), `topUp`, `saveStops`, `history`, en son JSX.
4. Akışlar, hatalar ve değişiklik tarifleri için [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/balance/ARCHITECTURE.tr.md).
5. Backend bu çağrılarla ne yapıyor görmek için `../backend-billing/README.md`.
