# frontend-components-notifications: modül dizini

## Nedir, sade anlatımla

Ansekai, bu depodaki oyun backend platformudur. Paneli (web yönetim ekranı; `Ansekai/frontend` altında Next.js/React) geliştiricinin hangi bildirimleri alacağını seçtirir, örneğin "bakiyen azalıyor". Bir bildirim e-posta ile, Telegram ile ya da ikisiyle gidebilir.

Bu modül o seçimin arayüzüdür. Bir düğme ve bir çekmece (drawer; sağdan kayarak açılan panel) vardır. Çekmecede geliştirici her bildirim için e-posta/Telegram kutularını açıp kapatır, bildirim arar, Telegram'ı bağlar ya da çözer, para tutarı girer ve grafikte "harcama eğrisini" sürükler. Her değişiklik, sonuncudan 600 ms sonra kendiliğinden kaydedilir.

"Solo" bir plan adıdır. Bazı bildirimler yalnız Solo planında görünür.

## Sistemdeki yeri

```
app/dashboard/balance/page.tsx   --\
                                     >--  <Notifications solo email row?>  --> /api/account/notifications (GET, POST)
app/dashboard/account/page.tsx   --/              |                      --> /api/billing/spend (GET)
                                                  |                      --> /api/account/telegram (GET), /link, /unlink (POST)
                                                  +-- <SpendCurve>  (grafik, sadece çizim, ağ yok)
```

- Kim çağırır: balance sayfası (kendi düğmesiyle) ve account sayfası (kartta bir satır olarak). İkisi de giriş yapmış kullanıcıdan `solo` ve `email` verir.
- Neyi çağırır: yalnız yukarıdaki `/api/...` yolları. Sunucu kodları bu modülün dışındadır (unclear: tam işleyiciler).

## Dosyalar

| dosya | ne içerir | ayrıntı |
| --- | --- | --- |
| `notifications.tsx` | düğme, çekmece, bildirim listesi (`groups`), otomatik kaydetme (`change`), Telegram bağlama/çözme | [bölüm 1, notifications.tsx](part-1.md#ansekaifrontendsrccomponentsnotificationsnotificationstsx--düğme-çekmece-kaydetme-ve-telegram-bağlama) |
| `spend-curve.tsx` | bu ayın harcamasının SVG grafiği ve 4 sürüklenebilir eğri noktası; `Spend`, `smoothPath`, `SpendCurve` | [bölüm 1, spend-curve.tsx](part-1.md#ansekaifrontendsrccomponentsnotificationsspend-curvetsx--ayın-grafiği) |
| `notifications.module.css` | iki dosyanın stilleri: düğme, çekmece, satırlar, anahtarlar, grafik çizgileri, gösterge, kayma animasyonları | [bölüm 1, giriş](part-1.md#bu-bölüm-nedir) |

Bölümün diğer kısımları: [akış](part-1.md#baştan-sona-nasıl-çalışır), [sabitler ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar), [dikkat edilecek tuzaklar](part-1.md#dikkat-edilecek-tuzaklar), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir). Mimari görünüm `Ansekai/frontend/src/components/notifications/ARCHITECTURE.tr.md` içindedir.

## Temel kavramlar

- Notice (bildirim): bir mesaj türü (örneğin `balance_low`). Kimliği sunucudaki kimlikle aynı olmalı.
- Channel (kanal): bildirimin gittiği yer, `email` ya da `telegram`.
- Group (grup): tek başlık altında gösterilen bildirimler (bugün `balance`).
- Drawer (çekmece): sağdaki panel. Kapanırken 200 ms kayar, sonra kaldırılır.
- Debounce: son değişiklikten sonra 600 ms bekle, sonra tüm ayar nesnesini bir kez gönder.
- Harcama eğrisi: ayın %0, 25, 50, 75, 100 noktalarında 5 değer (cent). Gerçek harcama eğriyi geçince bildirim gider.
- Telegram bağlama: sunucu bir url verir, kullanıcı botta Start'a basar, çekmece 2 sn'de bir sorar (en çok 10 dk).

## Yeni gelen için okuma sırası

1. Bölümün girişi ve akış şeması.
2. `notifications.tsx` içinde `groups`, `Settings`, `Channels`.
3. `Notifications`: yükleme, `change`, `flip`, `link`.
4. `spend-curve.tsx`: `stepOf`, `smoothPath`, `SpendCurve`.
5. "Dikkat edilecek tuzaklar" ve "Nasıl değiştirilir".
