# Mimari: dashboard/account

Fonksiyon fonksiyon ayrıntılar: [guide/tr/frontend-dashboard-account](../../../../../guide/tr/frontend-dashboard-account/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Nedir
Ansekai panelinin (Next.js, `Ansekai/frontend` içinde) `/dashboard/account` sayfası. Giriş yapmış kullanıcı burada kendi hesabını yönetir: ad, resim, e-posta, Telegram bağlantısı, bildirimler, bağlı OAuth uygulamaları, plan ve harcama limiti.

## Parçalar ve nasıl konuşurlar
```
page.tsx (sunucu)
  |-- ProfileCard   (istemci)  -> /api/account/name, /avatar, /avatar/remove
  |-- EmailCard     (istemci)  -> /api/account/email, /email/code
  |-- TelegramCard  (istemci)  -> /api/account/telegram (+ /link, /unlink)
  |-- Notifications (ortak bileşen, components/notifications)
  |-- ConnectedApps (istemci)  -> /api/oauth/apps, /apps/revoke
  |     `-- DocsAddress (istemci): kopyalama düğmesiyle /mcp/docs adresi, çağrı yapmaz
  |-- Plan bilgisi (satır içi) + /dashboard/plans bağlantısı
  `-- SpendLimit    (ortak bileşen, components/billing)
account.module.css: hepsinin stilleri
```
Kartlar birbiriyle konuşmaz. Sadece sayfayı ve CSS modülünü paylaşırlar. `/api/...` çağrıları Ansekai backend'ine yönlendirilir (bu modülün dışında).

## Ana veri akışları
Sayfa yükleme:
```
GET /dashboard/account
  AccountPage -> Suspense (fallback null) -> Account
    getCurrentUser, sonra Promise.all(getBilling, getGames, siteOrigin)
    kullanıcı yok -> redirect("/login")
    varsa kartları düz prop'larla çiz
```
E-posta değişimi:
```
e-posta (+parola) yaz -> POST /api/account/email
   <- { code: {ticket,email}, current?: {ticket,email} }
kod(lar)ı yaz -> POST /api/account/email/code { ticket, code, currentTicket?, currentCode? }
   <- { email } -> close(), router.refresh()
```
Avatar:
```
dosya seç -> square() (canvas, 256x256, webp 0.88) -> POST /api/account/avatar (ham blob)
   <- { user } -> resim güncellenir, router.refresh()
```
Telegram bağlama:
```
POST /link -> { url } -> bot yeni sekmede açılır -> GET /api/account/telegram her 2 sn, en çok 10 dk
```

## Durum ve nerede durur
- Sunucu: kullanıcı, fatura ve oyunlar her istekte `Account` içinde okunur. Gerçek veri (ad, avatar, e-posta, Telegram bağı, OAuth izinleri) backend veritabanındadır.
- Tarayıcı belleği: her kartın içindeki React state (yazılan değerler, ticket'lar, `pending`, mesajlar, yüklenen listeler). Bu modül dosya, localStorage ya da çerez yazmaz. Oturum çerezi başka yerde yönetilir.
- Kayıttan sonra `router.refresh()` sunucu verisini yeniden okur.

## Thread ve kilitler
Yok. Tarayıcı tek thread'dir. Eşzamanlılığı `pending` sınırlar; istek sürerken düğmeleri kapatır. TelegramCard yoklaması `setTimeout` kullanır ve bileşen kapanınca iptal edilmez (bağlanınca ya da 10 dakika sonra durur).

## Nasıl bozulur ve toparlanır
- Ağ hatası: kart "Can't reach the server. Check your connection." (Profile, Email) ya da karta özel bir metin gösterir; kullanıcı tekrar dener.
- Sunucu hata kodları: `problems` nesneleriyle eşlenir; bilinmeyen kod genel mesaj verir.
- Kullanıcı yok: `/login` adresine yönlendirme.
- Telegram ilk yükleme başarısız: kart kendini gizler ("bot yok" gibi görünür).
- Bağlı uygulamalar yüklenemezse: "Connected apps couldn't load."
- E-posta `code_expired`: kullanıcı Cancel'a basıp baştan başlar.

## Güvenlik sınırları
- Güvenir: kullanıcının kim olduğunu söyleyen backend oturumuna (çerez). `page.tsx` yalnızca kullanıcı yoksa yönlendirir.
- Tarayıcıda kontrol eder: sadece kolaylık kontrolleri (girdi `maxLength`, boş kod olmaması, avatar küçültme ve kabul edilen türler). Sunucu yine doğrulamalıdır (`invalid_name`, `invalid_avatar`, `avatar_too_large`, OAuth izinlerinin sahipliği).
- E-posta değişimi yeni adresten kod ister (parolası olmayan hesaplarda mevcut adresten de), parola varsa parolayı da. Doğrulama uygulaması olan bir yönetici onun kodunu da yazar (`second`), çünkü admin tarafının kodları o e-postaya gider.
- Telegram bağlantı adresi `noopener` ile açılır.
- (unclear: POST rotalarının CSRF koruması backend/proxy tarafındadır, burada değil.)

## Performans sınırları
- Avatar yüklenmeden önce tarayıcıda 256x256'ya kesilir.
- Telegram her 2000 ms yoklar, en çok 600000 ms.
- Sunucu sayfası verileri `Promise.all` ile paralel çeker.

## Nasıl test edilir
Bu dosyalar için frontend birim testi yoktur (unclear: grep ile bulunmadı). Çağırdıkları backend rotalarını e2e betikleri kapsar: `backend/tests/e2e/accounts.py` (ad, avatar, e-posta kodları), `backend/tests/e2e/website.py` (e-posta değişimi), `backend/tests/e2e/oauth.py` (`/api/oauth/apps` ve geri alma).

## Nasıl eklenir / değiştirilir
- Yeni kart: `my-card.tsx` ekle (`section className={styles.card}` içeren istemci bileşeni), `page.tsx` içinde içe aktar, `Account()` içine koy, stilleri `account.module.css` dosyasına ekle.
- Yeni hata metni: backend kodunu doğru kartın `problems` nesnesine ekle.
- Avatar boyutu: `profile-card.tsx` içindeki `kSide` değerini değiştir ve sunucu sınırını kontrol et.
- Bağlı uygulama hakkında daha fazlasını göstermek (örneğin `uri`): `ConnectedApps` içindeki satırı düzenle.
- Telegram bekleme süresi: `telegram-card.tsx` içindeki `link()` fonksiyonunda 600_000 ve 2000 sayılarını düzenle.
- Üstteki veriyi değiştiren kayıtlardan sonra `router.refresh()` çağrısını koru.
