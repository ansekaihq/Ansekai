# frontend-dashboard-game-sdk — modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir (arka uç): hesaplar, veri, odalar, eklentiler (plugin) ve dosyalar sunar; oyun geliştiricisi kendi sunucusunu yazmak zorunda kalmaz. **Dashboard** (yönetim paneli), geliştiricinin oyununu yönettiği Next.js web sitesidir. Bu modül, panelin bir sekmesidir: bir oyunun **SDK sekmesi**, rotası `/dashboard/games/[gameId]/sdk`.

SDK, bir oyunun Ansekai ile konuşmak için içine kattığı istemci kütüphanesidir (Web, Native C/C++, Unity, Godot). Sekme iki iş yapar:

1. Oyun anahtarını (`game.apiKey`) ve gerçek anahtarın doldurulduğu, kopyala-yapıştır kod parçalarını gösterir.
2. Geliştiricinin her SDK'yı oyun için açıp kapatmasını sağlar. Kapalı SDK sunucudan `sdk_off` hatası alır.

İki dosyadır: `page.tsx` (sunucu bileşeni, sayfayı kurar) ve `sdk-picker.tsx` (istemci bileşeni, anahtarlar). Kendi CSS dosyası yoktur; `../game.module.css` kullanır.

## Sistemde nerede durur

```
geliştiricinin tarayıcısı
   |  GET /dashboard/games/<id>/sdk
   v
Next.js (frontend)  --- page.tsx --- lib/auth.ts içindeki getGame() ---> backend (main) oyunu okur
   |
   |  bir anahtara tıklanır: sdk-picker.tsx
   v
POST /api/game/sdks {gameId, sdks}  --(next.config.ts rewrite /api/:path*)--> backend change_sdks (games/routes.cpp)
```

- Kim çağırır: oyun menüsü (`game-menu.tsx`, "SDK" girişi) rotaya bağlanır. Bu dosyaları başka hiçbir şey import etmez.
- Neyi çağırır: `@/lib/auth` içinden `getGame`, ortak `../game.module.css` ve backend rotası `POST /api/game/sdks`. Backend rotası giriş yapmış kullanıcıyı, `sdks` değerinin bilinen SDK adlarından oluşan bir dizi olduğunu ve `gameId`'nin kullanıcıya ait bir uuid olduğunu denetler.

## Dosyalar

| Dosya | Ne içerir | Nerede okunur |
|---|---|---|
| `page.tsx` | `metadata`, async `Sdk` (oyunu yükler, kod parçalarını kurar, kartları çizer), varsayılan dışa aktarım `SdkPage` (Suspense sarmalayıcı) | [part-1](part-1.md#dosyalar), [Sdk](part-1.md#sdk-params--async-özel), [SdkPage](part-1.md#sdkpage-params--varsayılan-dışa-aktarım-default-export) |
| `sdk-picker.tsx` | sabitler `engines` ve `kinds`, istemci bileşeni `SdkPicker`, iç fonksiyon `toggle` | [engines](part-1.md#engines-sabit), [kinds](part-1.md#kinds-sabit), [SdkPicker](part-1.md#sdkpicker-gameid-sdks--dışa-aktarılan), [toggle](part-1.md#toggleid-async-iç-fonksiyon) |
| (kendi CSS'i yok) | stiller `../game.module.css` dosyasından gelir | [part-1](part-1.md#dosyalar) |
| ayarlar ve sınırlar | rotalar, URL'ler, SDK kimlikleri, bayraklar | [Ayarlar](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| tuzaklar ve tarifler | koda gömülü adresler, Unity sürümü, kimlik eşleşmesi | [Dikkat edilmesi gerekenler](part-1.md#dikkat-edilmesi-gerekenler), [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir) |

Kaynak dosyalar: [page.tsx](../../../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/page.tsx), [sdk-picker.tsx](../../../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/sdk-picker.tsx). Mimari: [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/ARCHITECTURE.tr.md).

## Temel kavramlar

- **Oyun anahtarı**: `game.apiKey`; istemcinin hangi oyun olduğunu söylemek için gönderdiği metin (başlık `X-Ansekai-Key`). Sayfa HTML'inde yazılıdır, bu yüzden sayfayı yalnızca giriş yapmış sahip görmelidir.
- **SDK kimliği**: `web`, `native`, `godot`, `unity`, `unity-webgl` değerlerinden biri. Açık kimliklerin listesi `game.sdks` alanıdır.
- **`sdk_off`**: kapalı bir SDK çağrı yaptığında sunucunun verdiği hata.
- **Modül ve mode**: modül bir özellik alanıdır (ör. auth). `game.modules.auth.mode` bağlantısının nasıl çalıştığını söyler: `http`, `websocket` ya da TCP, UDP veya WebTransport üzerinde mühürlü bir link.
- **`overTls`**: mode `http` veya `websocket` ise düz bir HTTPS `curl` yeter. Değilse sayfa "oturum aç" çağrısını gösterir.
- **`quantum`**: `keyExchange !== "tls"`; kuantum sonrası anahtar değişimi (ML-KEM) demektir, oturum gövdesi bu durumda bir açık anahtar taşır.
- **İyimser güncelleme (optimistic)**: `toggle` önce anahtarı değiştirir, sonra kaydeder, hata olursa geri alır.

## Yeni gelen için okuma sırası

1. Bu README, sonra [part-1](part-1.md) içindeki "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. `page.tsx`: önce `Sdk`, sonra kod parçaları, sonra kartlar.
3. `sdk-picker.tsx`: önce `kinds`, sonra `toggle`.
4. Akışlar, hatalar ve güvenlik için [ARCHITECTURE.tr.md](../../../frontend/src/app/dashboard/games/%5BgameId%5D/sdk/ARCHITECTURE.tr.md).
5. Değiştirmeden önce "Dikkat edilmesi gerekenler" ve "Nasıl değiştirilir".
