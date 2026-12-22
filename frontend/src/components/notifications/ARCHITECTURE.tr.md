# notifications: mimari

Fonksiyon ayrıntıları: `Ansekai/guide/tr/frontend-components-notifications/part-1.md`. Dizin: `Ansekai/guide/tr/frontend-components-notifications/README.md`.

## Nedir

Ansekai panelinin (web yönetim ekranı) istemci tarafı React modülü. Bir düğme ve sağdan açılan bir çekmece gösterir; geliştirici burada hangi bildirimlerin (bakiye azalıyor, harcama eğriyi geçti, ...) e-posta ya da Telegram ile gideceğini seçer. Sunucu kodu yoktur.

## Parçalar ve nasıl konuşurlar

```
 balance/page.tsx, account/page.tsx
            |  props: solo, email, row
            v
   notifications.tsx  <Notifications>
     |  Toggle, MailIcon, PlaneIcon, groups (sabit liste)
     |  props: spend, curve, onChange
     v
   spend-curve.tsx  <SpendCurve>   (SVG, dollars, stepOf, smoothPath)

   notifications.module.css  ikisini de biçimlendirir
```

`SpendCurve` ağa hiç çıkmaz. Veriyi alır, yeni eğriyi `onChange` ile bildirir; kaydetmeyi üst bileşen yapar.

## Ana veri akışları

Yükleme:
```
mount --> GET /api/account/notifications --\
      \-> GET /api/billing/spend ----------+--> setSettings (spend eğrisi kazanır), setAmount, setSpend
                                           \--> GET /api/account/telegram --> setTelegram
```

Kaydetme:
```
anahtar / tutar / sürükleme --> change(next) --> setSettings, state=saving
                                   |  eski zamanlayıcıyı sil, 600 ms bekle
                                   v
              POST /api/account/notifications {notifications: tüm nesne, balance_low.cents en az 0}
                                   |--> ok: saved   |--> ok değil / ağ hatası: failed
```

Telegram:
```
Link --> POST /api/account/telegram/link --> {url} --> window.open(url) --> bağlanana ya da 10 dk dolana kadar 2 sn'de bir GET /api/account/telegram
Unlink --> POST /api/account/telegram/unlink --> telegram'ı yeniden yükle
```

## Durum ve nerede durduğu

- Yalnız bellekte (`Notifications` içindeki React state): `open`, `settings`, `telegram`, `spend`, `query`, `folded`, `editing`, `amount`, `state`, `linking`, `closing`. Ref'ler: `close`, `timer`.
- `SpendCurve` durumu: `dragging`, bir kez alınan `now`, `id`.
- Veritabanı: burada dokunulmaz. Gerçek ayarlar `/api/account/notifications` arkasında sunucudadır (unclear: saklama ayrıntıları).
- Dosyalar: kaynak ve CSS modülü dışında yok. Tarayıcı depolaması kullanılmaz.

## Thread'ler ve kilitler

Tek tarayıcı thread'i, kilit yok. Eşzamanlılık yalnız zamanlayıcılarla: 600 ms kaydetme zamanlayıcısı (ref `timer`), 200 ms kapanış zamanlayıcısı, Telegram yoklama `setTimeout`'u. Hızlı iki kaydetme tek isteğe iner, ama yoldaki istekler arasında sıra koruması yoktur.

## Nasıl bozulur, nasıl toparlar

- Ayar isteği başarısız: `settings` null kalır, düğme kapalı olur (row kipinde "Loading").
- Harcama isteği başarısız: `spend` null olur, eğri ayarlardaki eğriye döner.
- Telegram isteği başarısız: yok sayılır, Telegram arayüzü gizlenir.
- Kaydetme başarısız: altbilgide `failed` yazar; kullanıcı yeniden değişiklik yapınca tekrar dener. Otomatik yeniden deneme yok.
- Telegram bağlama bitmezse: yoklama 10 dk sonra durur. Bileşen kaldırılınca temizlik yapılmaz.
- Sunucu cevabında `balance_low`, `spend_fast` ya da bir bildirim kimliği yoksa kod hata verir (kontrolsüz okur).

## Güvenlik sınırları

- Güvenir: `/api/...` cevaplarının JSON'una ve bildirim kimliklerinin içinde olduğuna.
- Kontrol eder: tutar `max(0, round(Number * 100) || 0)` cent olur; sürükleme değerleri 50 cente yuvarlanır ve 0'ın altına inmez; eğri azalmayan tutulur. Bunlar yalnız kolaylıktır; sunucu doğrulamalıdır (unclear: sunucu kontrolleri).
- Telegram url'si sunucudan gelir ve `window.open(url, "_blank", "noopener")` ile açılır. Çağrıları tarayıcı oturumu doğrular (unclear: kimlik doğrulama bu modülün dışında).

## Performans sınırları

Küçük: 5 bildirim, 5 eğri noktası, birkaç örnek. `shown`, `query` ve `solo` üzerinde önbelleklenir. Telegram yoklaması 2 sn'de 1 istek, en çok 10 dk. Kaydetme tüm ayar nesnesini gönderir.

## Nasıl test edilir

Frontend'de bu modül için test dosyası bulunmadı (unclear: elle ya da başka yerde e2e kontrol). `backend/tests/e2e/billing.py` "notifications" kelimesini yalnız Paddle'ın kendi bildirimleri için geçirir, bu özellik için değil.

## Nasıl eklenir / değiştirilir

1. Yeni bildirim: `groups` içindeki bir gruba kayıt ekle (`id`, `title`, `text`, isteğe bağlı `solo`). Sunucu `settings[id]` döndürmeli. CHANGELOG'da Unreleased altına satır ekle.
2. Yeni grup: `groups` içine `{ id, title, notices }` ekle.
3. Yeni düzenlenebilir ayar: `Notice.setting`'i genişlet, bir chip ve `editing === notice.id` için editör bloğu ekle, `change`'in değeri göndermesini sağla.
4. Yeni kanal: `Channels`'ı genişlet, ikon, kanal kartı, satırlara ve grup başlığına anahtarlar ekle (`flip` kanal anahtarı alır).
5. Grafik: `ticks`'i sunucunun eğri uzunluğuyla birlikte değiştir (gösterge `curve[4]` okur), `stepOf` ya da `move` ve klavyedeki 50 cent yuvarlamasını değiştir. `place` azalmayan kalmalı.
6. `hide` içindeki 200 ms, CSS kapanış animasyonuyla aynı kalmalı.
