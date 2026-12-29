# frontend-dashboard-plans (modül dizini)

## Nedir

Ansekai, çok oyunculu oyunlar için bir backend servisidir. Web sitesinde bir müşteri paneli (dashboard) vardır; `Ansekai/frontend` içindeki bir Next.js uygulaması. Bu modül panelin `/dashboard/plans` adresindeki "Plan" alanıdır. Oyun geliştiricisi burada planını görür, Paddle aboneliğini görür (Paddle: kartı alan, vergiyi hesaplayan, fatura gönderen şirket) ve plan değiştirir.

Üç ekranı vardır:

1. `/dashboard/plans`: abonelik kartı ve her plan için bir kutu.
2. `/dashboard/plans/checkout?plan=&interval=`: ödeme sayfası.
3. `/dashboard/plans/apply?plan=`: ödemeden admin'den plan istemek için form.

Hepsi front-end kodudur. Site kartı hiç görmez.

## Sistemde nerede durur

```
tarayıcı --> Next.js sayfaları (bu modül, server component)
                |-- okur: getCurrentUser, getBilling, getGames, getPlanRequest  (@/lib/auth)
                '-- client component'leri çizer (bu modül)
client component --fetch /api/...--> Next rewrite --> C++ backend (src/billing, src/site/plan_requests)
client component --Paddle.js--> Paddle (kart, vergi)   Paddle --webhook--> backend --> plan açılır
```

- Kim çağırır: kullanıcının tarayıcısı. `/dashboard/plans` linkleri panel ana sayfasından, layout'tan, nav'dan, games panel'den, hesap sayfasından ve harcama limiti bileşeninden gelir.
- Neyi çağırır: `/api/billing`, `/api/billing/checkout`, `/api/billing/portal`, `/api/billing/cancel`, `/api/billing/resume`, `/api/plan`, `/api/plan-requests` backend rotaları ve `@/lib/paddle` üzerinden Paddle.js. `next.config.ts`, `/api/:path*` isteklerini backend'e yönlendirir.

## Dosyalar

| Dosya | Ne içerir | Nerede |
|---|---|---|
| `page.tsx` | planlar sayfasının kapısı ve düzeni | [part-1](part-1.md#ansekaifrontendsrcappdashboardplanspagetsx--planlar-sayfası-sunucu-bileşeni) |
| `plan-picker.tsx` | her plan için kutu, aylık/yıllık anahtarı | [part-1](part-1.md#ansekaifrontendsrcappdashboardplansplan-pickertsx--her-plan-için-bir-kutu-istemci-bileşeni) |
| `subscription-card.tsx` | abonelik kutusu, portal, iptal, devam, kullanım ücretleri | [part-1](part-1.md#ansekaifrontendsrcappdashboardplanssubscription-cardtsx--abonelik-kutusu-istemci-bileşeni) |
| `plan-jams.tsx` | hesabın game jam'leri, planların altında | [frontend-jams](../frontend-jams/part-1.md#plan-sayfasındaki-jamler) |
| `plans.module.css` | yukarıdakilerin stilleri | [part-1](part-1.md#ansekaifrontendsrcappdashboardplansplansmodulecss--planlar-sayfasının-stilleri) |
| `checkout/page.tsx` | ödeme kapısı (yönlendirmeler) | [part-1](part-1.md#ansekaifrontendsrcappdashboardplanscheckoutpagetsx--ödeme-geçidi-sunucu-bileşeni) |
| `checkout/checkout-form.tsx` | Paddle inline ödeme, yoklama, ücretsiz plana geçiş | [part-1](part-1.md#ansekaifrontendsrcappdashboardplanscheckoutcheckout-formtsx--ödeme-sayfası-istemci-bileşeni) |
| `checkout/checkout.module.css` | ödeme stilleri (apply de kullanır) | [part-1](part-1.md#ansekaifrontendsrcappdashboardplanscheckoutcheckoutmodulecss--ödeme-stilleri) |
| `apply/page.tsx` | başvuru kapısı | [part-1](part-1.md#ansekaifrontendsrcappdashboardplansapplypagetsx--başvuru-geçidi-sunucu-bileşeni) |
| `apply/apply-form.tsx` | başvuru formu | [part-1](part-1.md#ansekaifrontendsrcappdashboardplansapplyapply-formtsx--istek-formu-istemci-bileşeni) |
| `apply/apply.module.css` | başvuru formu stilleri | [part-1](part-1.md#ansekaifrontendsrcappdashboardplansapplyapplymodulecss--başvuru-formunun-stilleri) |

Ayrıca sabitler ve limitler tablosu, "dikkat edilecekler" ve "nasıl değiştirilir" bölümleri part-1 içindedir. Mimari: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/plans/ARCHITECTURE.tr.md). İngilizce: [../../en/frontend-dashboard-plans/README.md](../../en/frontend-dashboard-plans/README.md).

## Temel kavramlar

- Server component: Next.js sunucusunda çalışır, veri okur, yönlendirir. Client component (`"use client"`): tarayıcıda çalışır, state tutar.
- Plan: `solo` (ücretsiz), adminin yaptığı ücretli planlar (satılanlar `/api/site` içindedir), `unlimited` (limitsiz sunucu; sayfa oradan yönlendirir). Fiyat sırasıyla dururlar.
- Hesabın planı: hesapta olan plan, artık kimse satın alamasa da (`@/lib/plans` içinde `ownPlan`).
- Interval: `month` veya `year`. Paddle'da yıllık fiyat yokken yıl on ay olarak gösterilir.
- Offers: Paddle'dan gelen gerçek fiyatlar ve denemeler. Planın kendi fiyatı sadece yedektir.
- Webhook: ödemeden sonra Paddle backend'i çağırır, planı backend açar. Tarayıcı sadece `/api/billing`'i yoklar.
- Usage charge: planın içerdiğinden fazla kullanım için, bir doları geçince her hafta alınan para.
- Plan request: admin'den ücretsiz plan istemek için form (jam, okul).
- Çalışan abonelik planını korur; değiştirmek için iptal et, bitmesini bekle, yenisini al.

## Okuma sırası

1. [part-1 başı](part-1.md): "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. `page.tsx`, sonra `plan-picker.tsx`.
3. `checkout/page.tsx`, sonra `checkout/checkout-form.tsx` (en zoru).
4. `subscription-card.tsx`.
5. `apply/page.tsx`, `apply/apply-form.tsx`.
6. Akışlar, hatalar ve tarifler için [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/plans/ARCHITECTURE.tr.md).
