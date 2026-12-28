# frontend-dashboard-game-auth — bölüm 1: panelde bir oyunun Auth (kimlik doğrulama) bölümü

## Bu bölüm nedir

Ansekai bir oyun backend'idir. Geliştirici, Ansekai panelinde (`Ansekai/frontend` içindeki bir Next.js web uygulaması) bir "oyun" kaydeder. Her oyunun "modülleri" vardır (auth, data, rooms vb.). Bu bölüm, bir oyunun **Auth modülü sayfasıdır**: `/dashboard/games/<gameId>/auth` ve `/dashboard/games/<gameId>/auth/users` ekranları.

Bu ekranlarda geliştirici, oyuncularının nasıl giriş yapacağına (e-posta ve parola, Google, misafir), hangi Google OAuth istemci kimliklerinin (client ID) kabul edileceğine, boştaki misafir hesaplarının ne zaman silineceğine ve giriş yapmış bir oyuncunun ne tür bir token tuttuğuna karar verir. Users sekmesinde ise oyunculara bakar ve onlar üzerinde yönetici işlemleri yapar: kimliği kopyala, parolayı sıfırla, oturumları sıfırla, sil.

Tüm dosyalar React bileşenidir. `"use client"` içeren dosyalar tarayıcıda çalışır ve durum (state) tutar. İçermeyenler (`layout.tsx`, `page.tsx`, `users/page.tsx`) sunucu bileşenleridir (server components): sunucuda çalışır, oyunu `getGame` ile okur ve düz veriyi aşağı geçirir. Tarayıcı bileşenleri C++ backend ile doğrudan konuşmaz. `/api/game/...` rotalarını çağırırlar (`Ansekai/backend/src/games/routes.cpp` içinde `router.add` ile kayıtlıdır). Tarayıcı panelin kendi origin'ine istek atar ve `Ansekai/frontend/next.config.ts` içindeki `rewrites()` her `/api/:path*` isteğini backend'e (`backendUrl`) yönlendirir. `frontend/src/app/api` klasörü yoktur, yani araya giren bir Next.js handler'ı da yoktur.

Burada kullanılan kelimeler: **main**, paneli ve yönetim API'sini sunan merkezi Ansekai sunucusudur. **Modül** (module), bir oyunun kendi ayarları olan bir özellik alanıdır. **Misafir** (guest), hesabı olmayan (e-postasız) oyuncudur. **Oturum** (session), bir oyuncunun giriş yapmış tek bir cihazıdır. **Token**, oyuncunun kim olduğunu kanıtlamak için girişten sonra sakladığı şeydir.

## Baştan sona nasıl çalışır

```
/dashboard/games/<id>/auth          (layout.tsx wraps both pages)
  layout.tsx  -> Header: getGame -> title "Auth", <AuthSettings> (module settings drawer/tabs + Tokens tab), <AuthTabs>
  page.tsx    -> Auth: getGame -> <SignInMethods>
                                  <GoogleClients>  (only if google on, or clients exist)
                                  <GuestCleanup>   (only if guest on, or guestDays > 0)
/dashboard/games/<id>/auth/users
  users/page.tsx -> <UserList>  -> fetch /api/game/players (search, page)
                                -> <UserActions> menu + dialog -> POST /api/game/player/...
```

1. Önce layout çalışır. `params`'ı bekler (await), oyunu `getGame(gameId)` ile yükler; oyun yoksa `/dashboard`'a yönlendirir.
2. Başlığı, `AuthSettings`'i (genel `ModuleSettings`'i yeniden kullanır ve bir "Tokens" sekmesi ekler), bir alt başlığı ve `AuthTabs` alt gezinmesini (Methods, Users) çizer.
3. Methods sayfası `SignInMethods`'u her zaman çizer, iki ek kartı ise yalnızca gerektiğinde. Her kart kendi endpoint'ine gönderir ve sunucu bileşenleri oyunu yeniden okusun diye `router.refresh()` çağırır.
4. Users sayfası ilk çizimden sonra tamamen istemci tarafındadır: `UserList` sayfaları `/api/game/players`'tan çeker, `UserActions` yönetici işlemlerini gönderir, ardından bir `version` sayacını artırarak listeden yeniden yüklemesini ister.

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/auth-settings.tsx` — Auth modülünün ayar kontrolü, bir Tokens sekmesiyle

İnce bir istemci bileşeni. Genel `ModuleSettings`'i (`../module-settings` içinden) `module="auth"` ile çizer ve paneli `TokenSettings` olan "Tokens" adlı bir `extra` sekmesi geçirir. `ModuleSettings`, `extra.panel(onSaved)` çağırır; geri çağrı (callback) ayarları değişmiş olarak işaretler (`ModuleSettings` içinde `setChanged(true)`).

#### `type AuthSettingsProps`
Prop'lar: `gameId: string`, `webSdk: boolean` (oyun web SDK'sını kullanıyor mu; `ModuleSettings`'e aynen geçirilir), `config: ModuleConfig & { token: ModuleToken }` (modül ayarı artı token ayarları; tipler `@/lib/auth`'tan gelir).

#### `AuthSettings({ gameId, config, webSdk })`
`<ModuleSettings ... extra={...}>` döndürür. Durum yok, ağ yok. Yalnızca `layout.tsx` çağırır. Neden var: Auth, token sekmesi olan tek modüldür; bu yüzden ek sekme paylaşılan bileşende değil burada eklenir.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/auth-tabs.tsx` — Methods / Users alt gezinmesi

#### `AuthTabs({ gameId })`
İstemci bileşeni. Geçerli URL'yi `usePathname()` ile okur. İki sekme kurar: `Methods` (kök `/dashboard/games/<gameId>/auth`) ve `Users` (`<root>/users`). `styles.subnav` sınıfıyla (`../game.module.css` içinden) bir `<nav>` ve `Link`'ler çizer. `href`'i pathname'e eşit olan sekme `aria-current="page"` alır. Karşılaştırma birebirdir; sondaki bir eğik çizgi veya daha derin bir yol hiçbir şeyi vurgulamaz. `data-iris="off"` her bağlantıdaki bir özniteliktir (belirsiz: tüketicisi bu bölümde yok, bir tür genel efekt anahtarına benziyor). `layout.tsx` çağırır.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/google-clients.tsx` — kabul edilen Google OAuth istemci kimliklerinin listesi

Google, bir ID token'ı tek bir OAuth istemcisi için üretir. Bir oyunun her platformunun (web, Android, iOS) kendi istemci kimliği vardır ve başka istemciler için üretilmiş token'lar reddedilir. Bu kart geliştiricinin en fazla 10 kimliği yönetmesini sağlar.

#### `type GoogleClientsProps`
`gameId: string`, `clients: string[]` (kayıtlı kimlikler).

#### `maxClients` (10) ve `clientPattern`
`maxClients = 10`: liste 10 olunca form kaybolur. `clientPattern = /^[A-Za-z0-9._-]+\.apps\.googleusercontent\.com$/`: harfler, rakamlar, nokta, alt çizgi, tire, ardından Google son eki.

#### `GoogleClients({ gameId, clients: savedClients })`
Durum: `clients` (yerel kopya), `typed` (girdi metni), `removing` (hangi istemci silme onayı bekliyor), `pending`, `error`.
- `id = typed.trim()`, `valid` = desene uyar ve uzunluğu en fazla 200'dür. Bu yalnızca ön yüz kontrolüdür; backend'in yeniden kontrol etmesi gerekir (belirsiz: `change_google_clients` neyi kontrol ediyor).
- `save(next)`: pending'i ayarlar, `/api/game/google-clients`'a JSON `{ gameId, clientIds: next }` gönderir (POST). OK olmayan durumda hata fırlatır; başarıda `clients`'ı günceller, `typed` ve `removing`'i temizler ve `router.refresh()` çağırır. Her hatada `error` ayarlar. Sonunda her zaman `pending`'i temizler. Her seferinde yeni listenin tamamı gönderilir (ekle/çıkar değil, değiştir), bu yüzden iki tarayıcı sekmesi birbirinin üzerine yazabilir.
- Silme akışı: ilk "Remove" tıklaması `removing`'i ayarlar; sonra "Remove" onaylar (`save`, filtrelenmiş listeyle) ya da "Keep" iptal eder. Bir uyarı, o platformdaki oyuncuların Google ile giriş yapamayacağını ama hesaplarının kalacağını söyler.
- Ekleme formu: gönderimde `preventDefault`, ve yalnızca geçerliyse ve listede yoksa `save([...clients, id])`. Düğme pending, geçersiz veya yinelenen iken devre dışıdır. Yazmak hatayı temizler.
- Mesajlar: boş liste metni, metin yazılmış ama geçersizse desen uyarısı, hata durumunda hata metni.
`page.tsx` çağırır (Google açıkken ya da istemciler varken gösterilir, böylece hâlâ silinebilirler).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/guest-cleanup.tsx` — boştaki misafirlerin otomatik silinmesi

Misafirler birikir: biri oyunu bir kez dener, tarayıcıyı temizler ya da uygulamayı siler ve o misafir bir daha kullanılamaz. Bu kart, N gündür görülmeyen misafirleri kayıtları (saves) ve dosyalarıyla birlikte silen bir temizliği açar. E-posta eklemiş oyuncular kalır.

#### `type GuestCleanupProps`
`gameId`, `days` (kayıtlı değer; 0, misafirleri sonsuza dek tut demektir).

#### Sabitler
`minDays = 30`, `maxDays = 3650`, `suggestedDays = 180` (temizlik kapalıyken başlangıç değeri olarak kullanılır).

#### `GuestCleanup({ gameId, days: savedDays })`
Durum: `on` (anahtar, `savedDays > 0` olarak başlar), `days`, `counted` (`{ days, guests }`, son sayım yanıtı), `pending`, `status` (`"saved" | "failed" | null`).
Türetilen değerler:
- `valid`: 30 ile 3650 arasında bir tam sayı.
- `changed`: açıksa günler kayıtlıdan farklıdır; kapalıysa kayıtlı değer 0 değildir.
- `idle`: misafir sayısı, ama yalnızca şu an yazılı `days` için sayılmışsa (başka günler için yapılmış bir sayım eskidir, bu yüzden `null` olur ve "Counting..." diye gösterilir).

Effect (önizleme sayımı): açıkken ve geçerliyken, 300 ms duraklamadan sonra `/api/game/idle-guests?id=<gameId>&days=<days>` adresine GET atar ve `{ days, guests }` saklar. Effect, `clearTimeout` ve `AbortController.abort()` ile temizlenir; böylece hızlı yazmada tek istek gider ve eski yanıtlar atılır. Başarısız bir sayım sessizce yok sayılır; kaydetme yine de çalışır.

`save()`: `/api/game/guest-cleanup`'a `{ gameId, days: on ? days : 0 }` gönderir (POST). Başarıda `status = "saved"` ve `router.refresh()`; hatada `"failed"`. Anahtarı kapatmak 0 kaydeder.

Arayüz: bir `role="switch"` anahtarı, bir sayı girdisi (değişiklikler `status`'u sıfırlar), bir sayım satırı, kaydetmek misafir silecekse kırmızı bir uyarı (`on && changed && idle > 0`: "within the hour. It can't be undone."), ve pending iken, hiçbir şey değişmemişken ya da açık ama günler geçersizken devre dışı olan bir Save düğmesi. İpucu metni "Checked every hour" der (saatlik işin kendisi backend'dedir, bu bölümde değil).
Uç durumlar: boş sayı girdisi `NaN` verir, bu bir tam sayı değildir, yani `valid` false olur. Sayım bir önizlemedir; temizlikten önce ortaya çıkan misafirler de silinir.
`page.tsx` çağırır (misafir açıkken ya da `guestDays > 0` iken).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/layout.tsx` — iki Auth sayfasının ortak çerçevesi

#### `Header({ params })` (özel async sunucu bileşeni)
`params`'ı bekler, `getGame(gameId)` çağırır, oyun yoksa `/dashboard`'a yönlendirir. Bir `h1` "Auth", `AuthSettings` (`game.modules.auth` ve `webSdk = game.sdks.includes("web")` ile), "How players sign in to <game name>." alt başlığını ve `AuthTabs`'i çizer.

#### `AuthLayout({ children, params })` (varsayılan export)
`Header`'ı `Suspense` içine sarar (veri beklediği için fallback `null`) ve sonra `children`'ı (sayfa) çizer. Üretilmiş `LayoutProps<"/dashboard/games/[gameId]/auth">` ile tiplenmiştir. Next.js çağırır.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/page.tsx` — Methods sayfası

#### `metadata`
Başlık "Auth · Ansekai".

#### `Auth({ params })` (özel async sunucu bileşeni)
Oyunu alır (yoksa `/dashboard`'a yönlendirir). `game.authMethods` ile `SignInMethods` çizer; `authMethods.google` ya da `googleClients.length > 0` ise `GoogleClients`; `authMethods.guest` ya da `guestDays > 0` ise `GuestCleanup`.

#### `AuthPage({ params })` (varsayılan export)
`Auth`'u `Suspense` içine sarar. Not: oyun hem layout'ta hem sayfada çekilir; `getGame`, `@/lib/auth`'tan import edilir (belirsiz: istek başına önbelleğe alınıp alınmadığı).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/sign-in-methods.tsx` — giriş yöntemlerini açıp kapatma

#### `type SignInMethodsProps`
`gameId`, `methods: { emailPassword, guest, google }` boolean'ları.

#### `SignInMethods({ gameId, methods })`
Durum: `active` (boolean'lardan, email_password, google, guest sırasıyla kurulan yöntem kimliği listesi), `adding` (ekleme paneli açık), `removing` (onay bekleyen kimlik), `pending`, `error`.
- `save(method, enabled)`: `/api/game/auth-method`'a `{ gameId, method, enabled }` gönderir (POST). Başarıda `active`'i günceller (ekler ya da çıkarır), ekleme panelini ve onayı kapatır, `router.refresh()` çağırır. Hatada `error`.
- `activeMethods` / `otherMethods`: paylaşılan `authMethods` listesi (`@/lib/modules`'tan: `email_password`, `google`, `guest`; her birinin etiketi, metni ve `ready: true` değeri var), kimliğin `active` içinde olup olmamasına göre bölünür.
- Arayüz: "Add method" / "Cancel" düğmesi yalnızca etkin olmayan bir yöntem varsa gösterilir. Ekleme paneli diğer yöntemleri düğme olarak listeler; `!method.ready` ise ("Coming soon" gösterir) ya da pending iken devre dışıdır. Etkin yöntemler, hesapların kalacağını söyleyen bir uyarıyla iki adımlı bir Remove gösterir (Remove, sonra Remove/Keep). Boş durum, bir yöntem eklenene kadar oyuncuların giriş yapamayacağını söyler.
`page.tsx` çağırır. Not: `active` prop'lardan bir kez başlatılır, bu yüzden `router.refresh()` sonrasında kendi durumuna güvenir (`save` içinde elle güncellenir).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/token-settings.tsx` — token türü ve ömrü

#### `type TokenSettingsProps`
`gameId`, `token: ModuleToken` (`type`, `days`, `publicKey` içerir), `onSaved()`.

#### `TokenSettings({ gameId, token, onSaved })`
Durum: `type`, `days`, `pending`, `status` (`"saved" | "invalid" | "failed" | null`).
- `usesPublicKey`: `jwt_eddsa` ve `paseto_v4_public` için true. O zaman açık anahtar (public key) bloğu görünür (`token.publicKey`'den gösterilir, böylece oyun sunucularınız token'ları doğrulayabilir).
- `save()`: `/api/game/tokens`'a `{ gameId, type, days }` gönderir (POST). OK "saved" verir ve `onSaved()` çağırır. HTTP 400 "invalid" verir ("Use 0 to 3650 days."), başka her şey "failed".
- Arayüz: `@/lib/modules`'taki `tokenTypes` için bir radyo grubu (opaque, jwt_hs256, jwt_eddsa, paseto_v4_public), gün için 0 ile 3650 arası bir sayı girdisi (0, token'lar asla bitmez demektir; yalnızca çıkış yapmak ya da "Reset Sessions" onları durdurur) ve bir Save düğmesi.
Metin, yeni girişlerin yeni ayarları kullandığını; zaten verilmiş token'ların türünü ve bitiş tarihini koruduğunu söyler. Girdinin `min`/`max`'ı dışında günler için istemci tarafı kontrol yoktur (dışarıdaki yazılmış değerleri backend'in 400'ü yakalar). `AuthSettings` -> `ModuleSettings` extra paneli üzerinden çağrılır.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/users/page.tsx` — Users sayfası

#### `metadata`
Başlık "Users · Ansekai".
#### `Users({ params })` (özel)
`params`'ı bekler ve `gameId` ile `UserList` çizer. Oyunun var olup olmadığını kontrol etmez (layout eder).
#### `UsersPage({ params })` (varsayılan export)
`Users`'ı `Suspense` içine sarar.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/users/user-actions.tsx` — satır menüsü ve onay diyalogları

#### `type UserMenu`
`{ player, x, y }`: hangi oyuncu ve menünün nerede açılacağı (fare koordinatları).
#### `type UserActionsProps`
`gameId`, `menu: UserMenu | null`, `onClose`, `onChanged`.
#### `type Dialog`
`{ kind: "delete" | "sessions" | "password" | "email"; player }`.
#### Sabitler
`edgeGap = 8` px (ekran kenarına en az uzaklık), `passwordBytes = 12`.

#### `newPassword()`
`crypto.getRandomValues` ile 12 rastgele bayt üretir, `btoa` ile base64'e çevirir ve `+` yerine `-`, `/` yerine `_` koyar. Sonuç: 16 karakterlik bir parola. "Readable by a person, strong enough to hand over once." (Bir insan tarafından okunabilir, bir kez teslim edilecek kadar güçlü.) Reset Password diyaloğu açılırken kullanılır.

#### `post(path, body)`
Özel yardımcı: JSON POST eder. OK olmayan durumda, mesajı cevabın `error` kodu olan bir hata fırlatır; kod yoksa mesaj `failed` olur. `confirm` kullanır.

#### `UserActions({ gameId, menu, onClose, onChanged })`
Ref'ler: `list` (menü öğesi), `modal` (`<dialog>`). Durum: `dialog`, `password`, `email` (yazılan yeni adres), `pending`, `error` (bir metin, hata yoksa boş), `notice`.
- Layout effect: menü açılınca ölçer ve `left`/`top` değerlerini pencerenin içinde kalacak şekilde sınırlar (içe doğru açılır), sonra ilk düğmeye odaklanır.
- Effect: menü açıkken, dışarıda pointerdown, scroll (capture), resize ve Escape olduğunda kapatır. Dinleyiciler temizlikte kaldırılır.
- Effect: `dialog` ayarlandığında `modal.current.showModal()`.
- `ask(kind)`: `{kind, player}` saklar, kind `password` ise yeni bir parola üretir, yazılmış e-postayı, hatayı ve bildirimi temizler, menüyü kapatır.
- `copyId()`: menüyü kapatır, oyuncu kimliğini `navigator.clipboard.writeText` ile kopyalar; başarısız olursa bunun yerine kimliği bildirimde gösterir.
- `confirm()`: `target = { gameId, playerId }` ile türe göre şunu yapar: `delete` -> POST `/api/game/player/delete`; `sessions` -> POST `/api/game/player/reset-sessions`; `password` -> `password` ile POST `/api/game/player/reset-password`; `email` -> `email` ile POST `/api/game/player/email`. Başarı: bir bildirim ayarlar, diyaloğu kapatır, `onChanged()` çağırır (liste yeniden yüklenir). Hata: `error`, `email_taken` (bu oyunda o e-posta başka bir oyuncuda) ve `invalid_email` için nedeni söyler, diğer kodlar "Couldn't do that. Try again." verir.
- `copy`: dört diyaloğun başlıkları, metinleri ve düğme adları. Parola diyaloğu, parolanın yalnızca bir kez gösterildiği ve oturumların da kapandığı konusunda uyarır. E-posta diyaloğu posta kutusunu kaybetmiş bir oyuncu içindir: isteyenin gerçekten hesabın sahibi olduğundan emin olunmasını ister, çünkü yeni posta kutusu kimdeyse hesaba o girer.
- Çizim: bildirim, `role="menu"` listesi (Copy User ID; Reset Password ve Change Email yalnızca oyuncu misafir değilse, çünkü misafirin e-postası yoktur; Reset Sessions; bir ayırıcı; Delete This User) ve parola türü için düzenlenebilir bir parola girdisi (`minLength` 8, `maxLength` 128), e-posta türü için bir e-posta girdisi (`maxLength` 254) olan `<dialog>`. Diyaloğun `onClose`'u `dialog`'u null'a sıfırlar, böylece Cancel ve Escape çalışır.
Uç durumlar: parola girdisi düzenlenebilir ve 8..128 uzunluk sınırları yalnızca HTML öznitelikleridir (kısa parolada düğme devre dışı kalmaz; backend'in reddetmesi gerekir, belirsiz: burada okunmadı). Bildirim hiçbir zaman bir zamanlayıcıyla temizlenmez.
Değişen bir e-postanın sunucuda yaptığı: oyuncu yeni adresle giriş yapar, oturumlar kapanır ve yeni adres, oyuncu oraya gelen bir kodu yazana kadar kanıtlanmamış sayılır. Bağlı Google hesabı da kaldırılır; bu yüzden yalnızca Google'ı olan bir hesap, yeni adrese gelen kodla bir parola koyar ya da parolayı oyunun sahibinden alır.
`UserList` çağırır.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/auth/users/user-list.tsx` — aranabilir, sayfalı oyuncu listesi

#### `type Player`
`id`, `email` (bir misafir burada uydurulmuş bir ad alır), `guest`, `google`, `verified` (oyuncu e-postasını kanıtladı; isteğe bağlıdır, eski sürümlü bir sunucu bunu göndermez), `createdAt`, `lastSignInAt` (hiç girmediyse null), `activeSessions`.
#### `type Page`
`players`, `total`, `perPage`, `stats: { players, signedIn, newThisWeek }`.
#### Sabitler
`searchDelayMs = 250`, `skeletonRows = 6`.

#### `fullDate(date)`
`en-US` biçiminde uzun yerel tarih ve saat, null için "Never". Son girişin ipucu metni (tooltip) olarak kullanılır.
#### `shortDate(date)`
Orta uzunlukta tarih, `en-US`. "Joined" için kullanılır.

#### `UserList({ gameId })`
Durum: `typed` (girdi), `search` (geciktirilmiş, kırpılmış değer), `pageNumber`, `page`, `failed`, `menu`, `version`.
- `openMenu(event, player)`: varsayılanı ve yayılımı durdurur, oyuncuyu ve fare konumunu saklar. Bir satırda sağ tıklama ve "more" düğmesi için kullanılır.
- Debounce effect: `typed` değişmeyi bıraktıktan 250 ms sonra `search`'ü ayarlar ve `pageNumber`'ı 1'e sıfırlar.
- Fetch effect: `gameId`, `search`, `pageNumber` ya da `version` değişince, bir `AbortController` ile `/api/game/players?id=&search=&page=` adresine GET atar. Başarıda her oyuncunun `email`'ini `playerName(player)` olarak ayarlar (`@/lib/format`'tan, tüm oyuncuyu alır: null değilse e-posta, değilse `Guest ` artı kimliğin ilk 8 karakteri) ve `failed`'ı temizler. Hatada (abort hariç) `failed` ayarlar. Sonraki sayfa yüklenirken önceki sayfa görünür kalır.
- `lastPage`, `firstShown`, `lastShown`: `total` ve `perPage`'den sayfalama hesabı.
- Çizim: üç istatistik sayısı (Users, Signed in, New this week; yüklenirken "–"); bir arama kutusu ("Search by email"); hata metni; ilk yükleme sürerken iskelet (skeleton) satırlar; arama bir şey bulamazsa "No user matches this search."; hiç oyuncu yokken "No users yet" yazan ve oyunun SDK sayfasına "Connect your game" bağlantısı veren ortak [`Empty`](../frontend-components-small/part-1.md#ui); her satırda bir avatar (ilk harf, rengi `toneOf`'tan), ad, katılma tarihi, bir "Google" işareti ve kanıtlanmış e-posta için "Email verified", son giriş (`timeAgo`), oturum durumu (`activeSessions > 0` iken yeşil) ve menü düğmesi. Sayfalayıcıda `Arrow` kullanan Previous/Next düğmeleri vardır. `UserActions` en altta bağlanır ve `onChanged`, yeniden çekmek için `version`'ı artırır.
Uç durumlar: bir sayfadaki son kullanıcı silindikten sonra `pageNumber` geri alınmaz, bu yüzden kullanıcı geri dönene kadar sayfa boş olabilir (belirsiz: backend sayfayı sınırlıyor mu). `player.email[0]` ilk harftir, büyük harfle gösterilir.
`users/page.tsx` çağırır. `Player`, `user-actions.tsx` tarafından da import edilir (yalnızca tip olarak, bu yüzden çalışma zamanında import döngüsü olmaz).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlam |
|---|---|---|
| `maxClients` (google-clients) | 10 | oyun başına en fazla Google istemci kimliği |
| `clientPattern` | `^[A-Za-z0-9._-]+\.apps\.googleusercontent\.com$` | istemci kimliği biçimi |
| istemci kimliği uzunluğu | en fazla 200 | ön yüz kontrolü |
| `minDays` / `maxDays` / `suggestedDays` (guest-cleanup) | 30 / 3650 / 180 | misafir boşta kalma günü aralığı ve varsayılanı |
| guest cleanup `days` 0 | kapalı | misafirler sonsuza dek tutulur |
| token günleri | 0 ile 3650 (0 = asla bitmez) | token ömrü |
| sayım debounce'u | 300 ms | boştaki misafir sayımı istek gecikmesi |
| `searchDelayMs` | 250 | kullanıcı araması debounce'u |
| `skeletonRows` | 6 | yükleme satırları |
| `edgeGap` | 8 px | menünün pencere kenarına uzaklığı |
| `passwordBytes` | 12 | üretilen paroladaki rastgele bayt |
| parola girdisi | 8 ile 128 karakter | HTML öznitelik sınırları |
| e-posta girdisi | en fazla 254 karakter | HTML öznitelik sınırı |

Kullanılan endpoint'ler (`Ansekai/backend/src/games/routes.cpp` içinde kayıtlı, hepsi `RouteMode::Blocking`): `POST /api/game/auth-method`, `POST /api/game/google-clients`, `POST /api/game/guest-cleanup`, `GET /api/game/idle-guests`, `POST /api/game/tokens`, `GET /api/game/players`, `POST /api/game/player/delete`, `POST /api/game/player/reset-sessions`, `POST /api/game/player/reset-password`, `POST /api/game/player/email`.

## Isıran noktalar

- Ön yüz sınırları (10 istemci, 30..3650 gün, parola uzunluğu) yalnızca kolaylıktır. Backend'in bunları zorlaması gerekir.
- `google-clients` her değişiklikte listenin tamamını gönderir: eşzamanlı düzenlemeler birbirinin üzerine yazar.
- `SignInMethods` ve `GoogleClients` verinin kendi kopyasını durumda tutar ve prop'lardan bir kez başlatır. Veriyi başka bir yolla değiştirirseniz, tek başına `router.refresh()` o durumu güncellemez.
- Guest cleanup, kayıtlar (saves) ve dosyalar dahil verileri kalıcı olarak siler. Uyarı yalnızca önizleme sayımı biliniyorsa ve 0'dan büyükse gösterilir.
- Misafirlerin e-postası yoktur: Reset Password ve Change Email öğeleri onlar için gizlidir ve `playerName` bir görünen ad uydurur. Arama "by email" olduğundan, misafirler büyük olasılıkla adıyla bulunmaz (belirsiz: backend arama davranışı).
- Change Email kimseden kod istemez, oyunun sahibinin sözüyle olur. Posta kutusu hâlâ elinde olan oyuncu e-postasını oyunun içinde SDK ile değiştirir; orada kimin istediğini parola ve kodlar kanıtlar.
- Token değişiklikleri yalnızca yeni girişlere uygulanır. Eski token'lar eski türlerini ve bitiş tarihlerini korur. `days = 0` token'ların asla dolmadığı anlamına gelir.
- `Player` tipi `user-list.tsx` içinde tanımlanır ve `user-actions.tsx` tarafından tip olarak import edilir. Bunu yalnızca tip olarak tutun.
- `<dialog>`, bir effect içinde `showModal()` ile açılır. `onClose` işleyicisi durumu sıfırlar, bu yüzden kapatmak için yalnızca durumu değil `modal.current.close()` kullanın.
- Sunucu sayfaları, `params`'ı bekledikleri için async bileşenleri `Suspense` ile sarar. Sayfa eklerken bunu koruyun.

## Nasıl değiştirilir

1. **Yeni bir giriş yöntemi eklemek.** `Ansekai/frontend/src/lib/modules.ts` içindeki `authMethods`'a bir girdi ekleyin (id, label, text, `ready`). `SignInMethods`'un boolean'ını `methods`'tan okumasını sağlayın (`active`'i üç boolean'dan elle kurar, bu yüzden yenisini oraya, `SignInMethodsProps`'a ve `getGame`'den gelen `authMethods` verisine ekleyin). Backend `change_auth_method`'un yeni kimliği kabul etmesini sağlayın. Kendi ayarları gerekiyorsa `GoogleClients` gibi bir kart ekleyin ve `page.tsx`'te gösterin.
2. **Yeni bir token türü eklemek.** `lib/modules.ts` içindeki `tokenTypes`'a ve `@/lib/auth` içindeki `ModuleToken["type"]` tipine ekleyin. Açık anahtar kullanıyorsa `token-settings.tsx` içindeki `usesPublicKey` kontrolüne ekleyin. Backend `change_tokens` bunu kabul etmelidir.
3. **Yeni bir kullanıcı yönetici işlemi eklemek.** `user-actions.tsx` içinde `Dialog["kind"]`'a bir değer, `copy`'ye bir girdi, `ask("<kind>")` çağıran bir menü düğmesi, hata kodları için `confirm()` içindeki `words`'e metinler ve `confirm()` içinde yeni bir `/api/game/player/<name>` rotasına gönderen bir dal ekleyin (rotayı `routes.cpp` içinde diğer `player/...` rotalarının yanına ekleyin).
4. **Guest cleanup aralığını değiştirmek.** `guest-cleanup.tsx` içindeki `minDays`/`maxDays`/`suggestedDays`'i ve eşleşen backend sınırlarını (`change_guest_cleanup`, `idle_guests`) değiştirin.
5. **Kullanıcı listesine sütun eklemek.** Alanı `user-list.tsx` içindeki `Player`'a ekleyin, backend `player_list`'ten döndürün ve satırdaki `<li>` içinde çizin. Stilini `../../game.module.css` içinde verin (`userRow`, `userMain`, `userSeen`, `status` gibi sınıf adları orada durur).
