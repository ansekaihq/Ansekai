# frontend-dashboard-root: modül dizini

## Bu modül nedir

Ansekai bir oyun backend platformudur. Oyun geliştiricisi, oyun oluşturmak ve yönetmek için bir web paneline ("dashboard") giriş yapar. Panel, `Ansekai/frontend` içindeki bir Next.js uygulamasıdır (React, App Router).

Bu modül panelin köküdür: `Ansekai/frontend/src/app/dashboard` klasörünün en üst düzeydeki dosyaları. Kabuğu (başlık, gezinme, uyarı bantları), `/dashboard` ana sayfasını ve oyun listesi ile "Create game" kutusunu içerir. Alt rotalar (`plans`, `balance`, `account`, `games/[gameId]`) başka modüllerdir.

Proje kelimeleri: "main", hesapları ve veritabanını tutan merkezi Ansekai sunucusudur. "Node", bir bölgedeki oyun sunucusudur. "Region", adı olan bir node grubudur. "Plan" bir hesaba limitlerini verir: Solo ücretsizdir, Studio ve Live gibi ücretli olanları admin yapar. "Unlimited", sunucu yöneticisinin tüm limitleri kaldırdığı moddur.

## Sistemdeki yeri

```
browser --> Next.js server (frontend)
              dashboard layout.tsx / page.tsx  (server component)
                 | getCurrentUser, getGames, getRegions (@/lib/auth) --> main, HTTP ile, ziyaretçinin cookie'siyle
                 | getSite (@/lib/site), dictionaries (@/lib/i18n)
              games-panel.tsx, dashboard-nav.tsx, sign-out-button.tsx (client component, tarayıcıda)
                 | POST /api/games, POST /api/auth/logout
```

- Kim çağırır: Next.js rotaları `/dashboard` ve her `/dashboard/...` sayfası (layout hepsini sarar).
- Ne çağırır: `@/lib/auth`, `@/lib/site`, `@/lib/i18n`, `@/lib/ping`, `@/lib/return-to`, `@/lib/initials`, `@/lib/plans`, `@/lib/site-data` yardımcıları ve motion bileşenleri.

## Dosyalar

| Dosya | İçeriği | Bölümdeki yeri |
|---|---|---|
| `dashboard-nav.tsx` | `DashboardNav`, üst bağlantılar | [part-1.md](part-1.md#ansekaifrontendsrcappdashboarddashboard-navtsx--üstteki-gezinme-bağlantıları) |
| `games-panel.tsx` | `GamesPanel`, `errorMessages`, `tone`, `createdOn`, `serversOf`, `healthOf`, `closeOnBackdrop` | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardgames-paneltsx--oyun-listesi-ve-create-game-iletişim-kutusu) |
| `layout.tsx` | `Chrome`, `HeldNotice`, `PlanNotice`, `DashboardLayout` | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardlayouttsx--tüm-panel-sayfalarını-saran-kabuk) |
| `page.tsx` | `metadata`, `Overview`, `DashboardPage` | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardpagetsx--dashboard-sayfası) |
| `sign-out-button.tsx` | `SignOutButton` | [part-1.md](part-1.md#ansekaifrontendsrcappdashboardsign-out-buttontsx--çıkış-düğmesi) |
| `dashboard.module.css` | yukarıdaki dosyaların tüm stilleri | [part-1.md](part-1.md#ansekaifrontendsrcappdashboarddashboardmodulecss-bu-parçada-yok) |

Ayrıca: [ayarlar, sabitler ve limitler](part-1.md#ayarlar-sabitler-ve-limitler), [dikkat edilecek tuzaklar](part-1.md#dikkat-edilecek-tuzaklar), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir). Mimari: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/ARCHITECTURE.tr.md).

## Temel kavramlar

- Server component: sunucuda çalışır, backend'i doğrudan çağırabilir (`layout.tsx`, `page.tsx`).
- Client component (`"use client"`): tarayıcıda çalışır, hook kullanır (`dashboard-nav.tsx`, `games-panel.tsx`, `sign-out-button.tsx`).
- `<Suspense>`: hemen bir yedek görünüm gösterir, veri gelince gerçek içeriği akıtır.
- `router.refresh()`: server component'leri yeniden çalıştırır, yeni veri görünür (oyun oluşturduktan sonra kullanılır).
- hold: yönetici hesabı askıya aldı veya yasakladı. Hold bandı, plan bandını gizler.
- Oyun limiti: planın en fazla oyun sayısı. Arayüz yalnızca ipucu verir; kuralı sunucu uygular.

## Yeni gelen için okuma sırası

1. [part-1.md](part-1.md) içinde "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. `layout.tsx` girişi, sonra `page.tsx`.
3. `games-panel.tsx` (en çok mantık burada).
4. `dashboard-nav.tsx` ve `sign-out-button.tsx`.
5. "Dikkat edilecek tuzaklar", sonra [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/ARCHITECTURE.tr.md).
