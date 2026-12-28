# frontend-dashboard-game-settings (modül dizini)

## Bu modül nedir

Ansekai bir oyun backend'idir. Geliştirici web panelinde (dashboard) bir "oyun" oluşturur; Ansekai o oyun için sunucuları, kayıtları, odaları ve script'leri çalıştırır. Bu modül, **tek bir oyunun Settings sayfasıdır**: `/dashboard/games/<gameId>/settings`. Dört sekmeli bir Next.js (React) sayfasıdır: General, Room regions, Mail ve Deploy keys. Sekme adreste durur, örneğin `?tab=mail`. Klasörde altı dosya vardır: sayfa, üç kart ve iki stil dosyası. Test dosyası yoktur.

Geliştirici bu sayfada şunları yapar:
- oyunun adını, home bölgesini ve oluşturulma tarihini görür;
- harcama limiti koyar (yalnızca faturalama açıksa);
- oyunun oyuncularına yazdığı **e-posta adreslerini** bağlar ve dener;
- oyunun **odalarının** açılabileceği **bölgeleri** seçer (oda, oyuncuların katıldığı canlı bir maçtır; bölge, tek bir yerdeki sunucu grubudur);
- **deploy key** oluşturur, kısıtlar, siler (Ansekai CLI gibi araçların bu oyunun plugin, oda şablonu ve loop'larını göndermek için kullandığı gizli metinler);
- oyunu siler.

## Sistemdeki yeri

- Çağıran: Next.js yönlendirmesi; kullanıcı oyunun Settings sayfasını açınca (oyun menüsü oraya bağlanır). Mail sayfası Mail sekmesine bağlanır.
- Çağırdığı: sunucuda `@/lib/auth` içinden `getGame` ve `getBilling`; modül dışındaki `SpendLimit` ve `DeleteGame`; tarayıcıdan `/api/...` adresleri. `next.config.ts` bunları Ansekai ana sunucusuna iletir. Route kodları backend'dedir (`backend/src/rooms/routes.cpp`, `backend/src/billing/billing.cpp`, `backend/src/auth/deploy_keys.cpp`, `backend/src/game_mail/routes.cpp`).
- Ortak yardımcılar: `@/lib/ping` içinden `timePing` ve `speedOf`, `@/lib/format` içinden `timeAgo`, e-posta metinleri için `../mail/words`; ortak arayüz parçaları `Segmented` ve `ConfirmDialog`; stiller `../game.module.css` ve `../../../dashboard.module.css`.

## Dosyalar

| Dosya | İçeriği | Bölüm ve bağlantı |
|---|---|---|
| `page.tsx` | sunucu sayfası: `metadata`, `tabs`, `createdOn`, `Settings`, `SettingsPage` | [part-1](part-1.md) |
| `game-jam.tsx` | `GameJam`: oyunun hangi game jam için olduğu | [frontend-jams](../frontend-jams/part-1.md#bir-oyun-hangi-jam-için) |
| `room-regions.tsx` | `RoomRegions` kartı, `multiplierOf`, `serversOf`, `healthOf`, `problems` | [part-1](part-1.md) |
| `mail-accounts.tsx` | `MailAccounts` kartı, `Row`, `Account` türü | [part-2](part-2.md#mail-accountstsx-bağlı-adresler) |
| `deploy-keys.tsx` | `DeployKeys` kartı, `scopes`, `problems`, `when`, `send` | [part-1](part-1.md) |
| `settings.module.css` | sekme sırası | [part-1](part-1.md) |
| `mail-accounts.module.css` | Mail sekmesinin stilleri | [part-2](part-2.md#mail-accountsmodulecss-sekmenin-stilleri) |

Tasarım notları ve tarifler: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/[gameId]/settings/ARCHITECTURE.tr.md).

## Temel kavramlar

- **Server component ve client component.** `page.tsx` sunucuda çalışır ve veriyi yükler. Bölge, e-posta ve anahtar kartları `"use client"` ile başlar, ilk çizimden sonra veri çeker.
- **Sekmeler bağlantıdır.** Her sekmenin kendi adresi vardır; ona bağlantı verilebilir ve Geri çalışır. Yalnızca açık sekmenin kartları çizilir, diğerleri sunucudan hiçbir şey istemez.
- **Otomatik kayıt.** Bölge tıklaması hemen kaydedilir. Önce tik hareket eder (iyimser), sunucu reddederse geri alınır. Kayıtlar sıraya dizilir, son tıklama kazanır.
- **Deploy key secret'ı bir kez gösterilir.** Oluşturduktan sonra yalnızca React state'inde durur; sunucu sadece hash tutar.
- **Scope'lar.** read, write, publish, delete. Bir anahtarda en az biri kalır.
- **Home bölgesi.** Kayıtlar orada kalıcı durur; yalnızca odalar yayılabilir.
- **E-posta parolası tek yöne gider.** Yazılır ve gönderilir, sunucunun hiçbir cevabında yoktur. Bir adres, deneme gitmeden hiçbir şey göndermez.

## Okuma sırası

1. [part-1](part-1.md) içinde "Bu bölüm nedir" ve akış şeması.
2. `page.tsx` (küçük).
3. `room-regions.tsx`, sonra `deploy-keys.tsx`.
4. [part-2](part-2.md): `mail-accounts.tsx`.
5. Hata, güvenlik ve "nasıl değiştirilir" için ARCHITECTURE.tr.md.
