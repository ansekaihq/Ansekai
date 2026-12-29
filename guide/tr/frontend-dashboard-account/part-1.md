# frontend-dashboard-account — bölüm 1: Hesap sayfası ve kartları

## Bu bölüm nedir
Ansekai oyun backend platformudur. Web paneli ("dashboard"), `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Bu bölüm `/dashboard/account` sayfasını anlatır: giriş yapmış kullanıcının kendi hesabını (tek bir oyunu değil) yönettiği yer. Sayfa şu blokları sırayla gösterir: Profil (ad ve resim), E-posta, Telegram, Bildirimler, Bağlı uygulamalar, Plan ve fatura açıksa harcama limiti.

Sayfanın kendisi (`page.tsx`) bir sunucu bileşenidir (server component). Kullanıcıyı sunucuda yükler ve düz değerleri aşağı geçirir. Tıklama, form ya da fetch çağrısı gereken kartlar istemci bileşenidir (client component; `"use client"` ile başlarlar). Backend ile göreli `/api/...` adresleri üzerinden konuşurlar (Next uygulaması bunları Ansekai sunucusuna yönlendirir; bu proxy bu bölümün dışındadır). Tüm stiller `account.module.css` içindedir (parça listesinde yok, aşağıda tek satırla anlatılır).

Sözlük: Burada "ticket", sunucunun bir e-posta kodu gönderdikten sonra geri verdiği kısa ömürlü, anlamsız (opaque) bir belirteçtir (token); tarayıcı bunu yazılan kodla birlikte geri göndermelidir. "OAuth uygulaması", hesabın kendi adına işlem yapmasına izin verdiği bir programdır (örneğin Ansekai'nin `/mcp` adresinde sunduğu uzak araç protokolü MCP'yi kullanan bir yapay zeka asistanı).

## Baştan sona nasıl çalışır
```
browser GET /dashboard/account
  -> AccountPage (server)  -> Suspense -> Account (async server)
       getCurrentUser, then Promise.all: getBilling, getGames, siteOrigin   (lib/auth, lib/site)
       no user -> redirect("/login")
       renders: ProfileCard, EmailCard, TelegramCard, Notifications box,
                ConnectedApps, Plan facts, SpendLimit (maybe)
client cards then call:
  ProfileCard   POST /api/account/name | /avatar | /avatar/remove
  EmailCard     POST /api/account/email -> POST /api/account/email/code
  TelegramCard  GET /api/account/telegram, POST .../link, POST .../unlink
  ConnectedApps GET /api/oauth/apps, POST /api/oauth/apps/revoke
```
Başarılı bir değişiklikten sonra ProfileCard ve EmailCard `router.refresh()` çağırır; böylece sunucu bileşeni kullanıcıyı yeniden okur ve üstteki avatar/ad güncellenir.

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/account/page.tsx` — kartları bir araya getiren sunucu sayfası
Next'in yönlendiricisi (router) tarafından `/dashboard/account` adresi için çağrılır. Gezinme (`dashboard-nav.tsx`) ve `dashboard/layout.tsx` içindeki avatar bağlantısı buraya işaret eder; `components/billing/spend-limit.tsx` de buraya bağlantı verir ("Account limit").

#### `metadata`
Tarayıcı sekmesi başlığını "Account · Ansekai" yapar.

#### `Account()` (async, private)
Mevcut kullanıcıyı çeker (`@/lib/auth` içinden `getCurrentUser`). Kullanıcı yoksa `redirect("/login")` çağırır. Fatura bilgisini ve oyun listesini ancak ondan sonra paralel olarak çeker (`getBilling`, `getGames`), sitenin adresiyle birlikte (`siteOrigin`): hesap olmadan `getGames` hata fırlatır. Bir plan etiketi hesaplar: `user.plan === "unlimited"` ise "Unlimited", değilse `ownPlan(user)` adı (`@/lib/plans` içinden). Şunları çizer:
- `ProfileCard`: email, displayName, avatar ile.
- `EmailCard`: email ve `hasPassword={user.hasPassword !== false}` ile (yani alan yoksa "parolası var" sayılır) ve `admin={user.isAdmin}` ile.
- `TelegramCard` (sunucuda bot yoksa hiçbir şey çizmez).
- Ortak `Notifications` bileşenini kullanan bir Bildirimler bölümü; plan "solo" ise `solo` true, ayrıca email ve `row` yerleşimi.
- `docsAddress` ile `ConnectedApps`: sitenin adresi ve `/mcp/docs`.
- Bir Plan bölümü: plan adı ve `/dashboard/plans` adresine bir "Change" bağlantısı (unlimited için gizli), ayrıca oyun sayısı: `gameLimit` null ise sadece sayı, değilse "N of limit".
- `SpendLimit` (initial = `billing.overage`); yalnızca `billing.enabled` ise ve plan unlimited değilse.

#### `AccountPage()` (varsayılan export)
Sayfa kabuğu: "Account" başlığı, bir giriş cümlesi ve null fallback'li `Suspense` içine sarılmış `Account` (yüklenirken hiçbir şey görünmez).

### `Ansekai/frontend/src/app/dashboard/account/profile-card.tsx` — ad ve resim
Kullanıcının görünen adı ve avatarı değiştirmesini sağlar. Sadece `page.tsx` kullanır.

#### `kSide` (sabit, 256)
Kare avatarın piksel cinsinden kenarı. Yorum satırı, sunucunun bundan fazlasını tutmadığını söyler.

#### `problems` (sabit)
Sunucu hata kodlarını mesajlara eşler: `invalid_name` ("1 to 80 letters"), `invalid_avatar`, `avatar_too_large`. Bilinmeyen kodlar "Couldn't save that. Try again." mesajına düşer.

#### `square(file)` (private, async)
Seçilen resmi 256x256 bir Blob'a çevirir. Adımlar: `createImageBitmap(file)`, ortalanmış en büyük kareyi al (`side = min(width, height)`), bunu küçülterek bir canvas üzerine çiz, bitmap'i kapat, sonra `canvas.toBlob(..., "image/webp", 0.88)`. Yorum satırı, tarayıcı yapabiliyorsa WebP, yapamıyorsa PNG olduğunu söyler (WebP kodlaması desteklenmiyorsa tarayıcılar PNG'ye döner). `toBlob` null verirse "no picture" ile reddeder (reject). Örnek: 1000x600 bir fotoğraf, ortadaki 600x600 alanın 256x256'ya küçültülmüş halini verir. `createImageBitmap` resim olmayan dosyada hata fırlatır; çağıran bunu yakalar.

#### `ProfileCard({ email, displayName, avatar })`
State: `name` (girdi metni), `saved` (son kaydedilen ad), `picture` (avatar URL'si ya da null), `pending` ("name", "picture" ya da null; ayarlıyken tüm düğmeleri engeller), `message` (metin ve sorun bayrağı) ve gizli dosya girdisine bir `picker` ref'i.

- `send(kind, path, init, done)`: ortak POST yardımcısı. pending'i ayarlar, mesajı temizler, POST eder, JSON'u ayrıştırır (gövde JSON değilse boş nesne). `ok` ve `body.user` varsa `done(user)` çağırır, "Saved." gösterir ve `router.refresh()` yapar. Aksi halde eşlenmiş hatayı gösterir. Ağ istisnası "Can't reach the server. Check your connection." gösterir. En sonda pending'i her zaman temizler.
- `pick(file)`: boş seçimi yok sayar; `square` çalıştırır; başarısız olursa `invalid_avatar` metnini gösterir; değilse blob'u, blob'un MIME türü Content-Type olarak, `/api/account/avatar` adresine POST eder ve `picture` değerini dönen kullanıcıdan günceller.
- Kaldır düğmesi `/api/account/avatar/remove` adresine boş init ile POST eder ve `picture` değerini cevaptan alır (yani null).
- Ad formu `/api/account/name` adresine JSON `{ displayName }` POST eder; başarıda hem `name` hem `saved` değerini sunucunun sürümüyle günceller (sunucu adı kırpabilir ya da değiştirebilir).
- Kaydet düğmesi, pending iken, kırpılmış ad `saved` ile aynı iken ya da ad boşken devre dışıdır. Girdinin `maxLength` değeri 80'dir.
- Resim yokken avatar dairesi `@/lib/initials` içinden `initials(saved, email)` gösterir (addan iki harf, yoksa e-postadan). `<img>` bilerek düz etiket kullanır (eslint kuralı bir yorumla kapatılmıştır: resim hesap çerezinin arkasındadır, optimize edilecek bir şey yoktur).
- Gizli girdi `image/png,image/jpeg,image/webp` kabul eder. Girdi seçimden sonra sıfırlanmaz; bu yüzden tamamen aynı dosyayı tekrar seçmek `onChange` tetiklemeyebilir (belirsiz: tarayıcı davranışı, doğrulanmadı).

### `Ansekai/frontend/src/app/dashboard/account/email-card.tsx` — e-postayı kodlarla değiştirme
İki adımlı bir akış. Adım 1: yeni e-postayı yazmak (hesabın parolası varsa parolayı da) ve kod istemek. Adım 2: yeni adrese gelen kodu yazmak (parolası olmayan hesaplarda ayrıca mevcut adrese gelen kodu da). E-posta ancak bundan sonra değişir; böylece kimse bir hesabı sahibi olmadığı bir adrese taşıyamaz.

#### `problems` (sabit)
Hata kodundan mesaja eşleme: `invalid_email`, `email_taken`, `too_many_codes`, `wrong_code`, `code_expired`, `rate_limited`, `password_required`, `wrong_password`, `too_many_logins`, `too_many_tries`, `current_code_required`. Bilinmeyen kodlar "Couldn't do that. Try again." verir.

#### `EmailCard({ email, hasPassword, admin })`
State: `current` (gösterilen e-posta), `editing`, `typed` (yeni e-posta), `password`, `second` (authenticator uygulamasının altı rakamı), `ticket` (yeni adres için `{ticket, email}` nesnesi), `oldTicket` (mevcut adres için aynı biçim, yalnızca sunucu isterse; form `ticket.ticket` ve `oldTicket.ticket` değerlerini geri gönderir), `code`, `currentCode`, `pending`, `message`.

- `post(path, body)`: pending'i ayarlar, mesajı temizler, JSON POST eder, `{error, email, code, current}` okur. ok olmayan cevapta eşlenmiş sorun mesajını ayarlar. Başarıda cevabı, hata ya da ağ hatasında `null` döndürür (ağ hatası mesajı: "Can't reach the server. Check your connection."). pending'i iki yolda da temizler.
- `close()`: düzenleme modundan çıkar ve ticket, eski ticket, yazılan e-posta, parola ve iki kodu siler.
- Görünüm 1 (düzenlemiyor): mevcut e-postayı ve bir "Change" düğmesini gösterir.
- Görünüm 2 (düzenleniyor, henüz ticket yok): form. Gönderim, `hasPassword` ise `{ email, password }`, değilse `{ email }` ile `/api/account/email` adresine POST eder. Bir admin (`admin`) için authenticator uygulamasının kodu da ayrı bir alandır ve `second` olarak gider: admin tarafının kodları bu e-postaya gider. Alan her denemeden sonra boşalır, uygulamanın bir kodu bir kez çalışır. Cevapta `code` varsa onu `ticket` olarak saklar, `answer.current` değerini `oldTicket` olarak saklar (ya da null) ve parolayı temizler. İki düğme yerleşimi vardır: parola varsa gönder düğmesi parola alanının altındadır ve e-posta ile parola dolana kadar devre dışıdır; parola yoksa düğme e-posta alanının yanındadır ve bir ipucu, kodun hem yeni hem mevcut e-postaya gittiğini söyler. "Cancel" `close` çağırır.
- Görünüm 3 (ticket var): form. Kodlar yazıldıkları gibi gider; girdilerde `autoCapitalize="characters"` vardır, yazım denetimi yoktur. Gönderim `/api/account/email/code` adresine `{ ticket, code }` POST eder; `oldTicket` varsa ayrıca `{ currentTicket, currentCode }` ekler. Cevapta `email` varsa `current` değerini ayarlar, `close()` çağırır, "Your email is changed." gösterir ve `router.refresh()` yapar. Confirm düğmesi pending iken, kod boşken ya da eski ticket varken mevcut kod boşken devre dışıdır.
- Mesajlar sorunlar için `role="alert"`, diğerleri için `role="status"` kullanır.
- Uç durum: Confirm adımının hatası (örneğin `wrong_code`) formları açık tutar, böylece kullanıcı yeniden deneyebilir; `code_expired` Cancel ile baştan başlamak demektir.

### `Ansekai/frontend/src/app/dashboard/account/telegram-card.tsx` — hesabı Telegram'a bağlama
Telegram isteğe bağlı bir bildirim kanalıdır. Kart, kullanıcının onu bağlamasını ya da bağlantıyı kaldırmasını sağlar. Sunucuda bot yoksa gizlenir.

#### `Telegram` (tip)
`GET /api/account/telegram` tarafından döndürülen `{ available, linked, username, linkedAt }`.

#### `TelegramCard()`
State: `state` (yüklenene kadar ya da yükleme başarısız olursa null), `pending`, `problem` (bağlama isteği başarısız olunca satırın altında kırmızı bir satırda gösterilir).

- `load` (useCallback): `cache: "no-store"` ile `/api/account/telegram` adresine GET; state'i gövdeye ayarlar, başarısızlıkta null yapar; gövdeyi döndürür.
- Effect: bir kez `setTimeout(..., 0)` ile yükler ve unmount olunca zamanlayıcıyı temizler.
- `link()`: pending'i ayarlar, `/api/account/telegram/link` adresine `{}` POST eder. Cevap ok değilse ya da `url` yoksa "Telegram can't be reached right now. Try again in a moment." gösterir. Aksi halde URL'yi (tek kullanımlık kodlu bot) `noopener` ile yeni sekmede açar, sonra yoklar (poll): `look()`, `linked` true olana ya da 600000 ms'den (yorumuna göre kodun ömrü olan on dakika) fazla geçene kadar her 2000 ms'de `load()` çağırır, sonra pending'i temizler.
- `unlink()`: pending'i ayarlar, `/api/account/telegram/unlink` adresine `{}` POST eder, state'i yeniden yükler, pending'i temizler. Hatalar yutulur (yeniden yükleme gerçeği gösterir).
- Çizim: `!state?.available` ise null döndürür (bu, ilk yükleme başarısız olduğunda da kartı gizler). "@username", "Linked" (bağlı, kullanıcı adı yok) ya da "Not linked" gösterir; Unlink ya da "Link Telegram" için bir düğme ("Waiting for Telegram..." pending iken) ve açılan sohbette Start'a basılması için bir ipucu içerir.
- Tuzak: bileşen unmount olduğunda yoklama iptal edilmez; on dakikaya kadar sürer.

### `Ansekai/frontend/src/app/dashboard/account/connected-apps.tsx` — hesabın izin verdiği OAuth uygulamaları
Kullanıcının OAuth ile izin verdiği programları (Ansekai'nin kendi OAuth 2.1 sunucusu vardır; MCP sunucusu ilk istemcidir), her birinin neler yapabileceğini listeler ve bağlantıyı kesmeye izin verir.

#### `App` (tip)
`client` (client id), `name`, `uri`, `logo` (programın kayıt sırasında gönderdikleri, çoğunlukla boş), `scopes` (string listesi), `games` (`{id, name}` listesi ya da her oyun anlamına gelen null), `createdAt`, `lastUsedAt` (ya da null).

#### `ConnectedApps({ docsAddress })`
State: `apps` (yüklenirken null), `removing` (kaldırılmakta olan client id), `error`.
- Mount'ta effect: GET `/api/oauth/apps`; ok değilse ya da istisnada "Connected apps couldn't load." ayarlar. Başarıda `apps` değerini `answer.apps` ile ayarlar.
- `remove(app)`: `/api/oauth/apps/revoke` adresine JSON `{ client }` POST eder. ok ise uygulamayı yerel listeden çıkarır; değilse "<name> couldn't be disconnected, try again." gösterir. `removing` değerini temizler.
- Çizim: null iken ve hata yokken "Loading..."; liste boşsa boş bir metin; aksi halde her uygulama için bir satır: `AppMark` (küçük), ad, oyunlar (adlar virgülle birleştirilir, liste boşsa "No games", null ise "Every game") ve kapsamlar (scopes), `toLocaleString()` ile son kullanım zamanı ya da "Not used yet" ve bir Disconnect düğmesi (kaldırılırken metni "Disconnecting..." olur ve devre dışıdır).
- `uri` tipe okunur ama gösterilmez (belirsiz: bu dosyada kullanımı yok).
- Listenin altında her zaman: aldığı adresle `DocsAddress`.

### `Ansekai/frontend/src/app/dashboard/account/docs-address.tsx` — bir yapay zekâ asistanı için dokümanlar
Bağlı uygulamalar kartında tek bir satır. Dokümanların hesap istemeyen, kendi MCP sunucusu vardır ([backend-mcp](../backend-mcp/part-1.md#response-handle_docsconst-request-request)); bu yüzden onu kullanan bir asistan listede hiç görünmez.

#### `DocsAddress({ address })`
Adresi ve onu kopyalayan bir düğmeyi gösterir. Düğme iki buçuk saniye "Copied" der, tarayıcı izin vermediyse "Couldn't copy".

### `Ansekai/frontend/src/app/dashboard/account/account.module.css` — stiller (parçada yok, tek satır)
Tüm kartlar için CSS modülü: sayfa, giriş cümlesi, yığın (stack), kart, gerçekler listesi (facts), profil/avatar, satır içi formlar ve alanlar, düğmeler (`primary`, `quiet`, `link`), satırlar, `problem`/`note` mesajları ve uygulamalar listesi.

## Ayarlar, sabitler ve sınırlar
| Ad | Değer | Anlamı |
|---|---|---|
| `kSide` | 256 | Avatar karesinin piksel cinsinden kenarı |
| avatar quality | 0.88, `image/webp` | `toBlob`'a geçirilen kodlama |
| display name `maxLength` | 80 | Girdi sınırı (sunucu hata metni: 1 to 80 letters) |
| password `maxLength` | 128 | EmailCard'daki parola girdisinin sınırı |
| Telegram poll interval | 2000 ms | `look()` state'i ne sıklıkla yeniden yükler |
| Telegram poll timeout | 600000 ms | On dakika sonra beklemeyi bırakır |
| accepted pictures | PNG, JPEG, WebP | Gizli dosya girdisinin `accept` değeri |

## Isıran şeyler
- Sunucu hata kodları `problems` eşlemelerinde string olarak eşleştirilir. Yeni bir backend kodu, eşleme genişletilene kadar yalnızca genel mesajı gösterir.
- `hasPassword` tüm e-posta akışını belirler. Parolası olmayan hesaplar (örneğin yalnızca Google ile giriş yapanlar) mevcut e-postadan da bir kod ister; sunucu `current` ile cevap verir ve form bunu zorunlu kılar.
- Kodlar yazıldıkları gibi gönderilir, sunucu küçük harfi, boşluğu ve tireyi okur; ticket değiştirilmeden geri gönderilmelidir.
- Sunucuda çizilen verileri (üstteki ad, avatar) güncelleyen şey `router.refresh()` çağrısıdır. Kaydetmelerden sonra bunu kaldırmayın.
- TelegramCard ilk yüklemesi başarısız olursa kendini gizler; bu yüzden bir ağ aksaklığı, "bot yapılandırılmamış" ile aynı görünür.
- `page.tsx`, kullanıcı yoksa `/login` adresine yönlendirir; kartlar kimlik doğrulaması olmadan asla çizilmez.
- Avatar tarayıcıda yeniden boyutlandırılır; sunucu yine de doğrulamalıdır (`invalid_avatar` ve `avatar_too_large` döndürür).

## Nasıl değiştirilir
- Yeni bir kart eklemek: burada `my-card.tsx` oluşturun (`section className={styles.card}` içeren istemci bileşeni), `page.tsx` içinde içe aktarın ve `Account()` içine yerleştirin; stilleri `account.module.css` dosyasına ekleyin.
- Email ya da Profile için yeni bir hata mesajı eklemek: backend kodunu ilgili kartın `problems` nesnesine ekleyin.
- Avatar boyutunu değiştirmek: `profile-card.tsx` içindeki `kSide` değerini değiştirin ve sunucunun avatar sınırını kontrol edin (backend'de, bu bölümün dışında).
- Bağlı bir uygulama hakkında daha fazlasını göstermek (örneğin `uri`): `connected-apps.tsx` içindeki `ConnectedApps` satırını düzenleyin; veri zaten `App` tipinde var.
- Telegram bekleme süresini değiştirmek: `telegram-card.tsx` içindeki `link()` fonksiyonunda 600_000 ve 2000 sayılarını düzenleyin; sunucunun kod ömrüyle uyumlu tutun.
