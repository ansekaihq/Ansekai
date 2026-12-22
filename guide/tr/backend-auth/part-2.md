# backend-auth — bölüm 2: HTTP rotaları ve admin için ikinci adım

## Bu bölüm nedir

Ansekai bir backend platformudur: oyun geliştiricileri kayıt olur, oyun yapar ve servisleri (odalar, depolama, eklentiler vb.) bir web paneli üzerinden kullanır. Bu bölüm, hesabın kendisiyle ilgili HTTP isteklerine cevap veren koddur: kayıt olma, giriş yapma, çıkış yapma, şifremi unuttum, e-posta değiştirme, isim değiştirme, profil resmi, Google ile giriş ve admin için "ikinci adım" (bir kimlik doğrulayıcı uygulama kodu).

Bilinmesi gereken kelimeler:
- **main** = hesap veritabanına ve panele sahip olan tek sunucu. **node** (düğüm), main için oyunları çalıştıran başka bir sunucudur; node'un kendi oturumları (session) yoktur. **home** = bir oyunun yaşadığı yer (sunucu); main, bazı panel isteklerini bir oyunun home'una iletir.
- **session** (oturum) = bir çerezde (cookie) duran rastgele bir token (`ansekai_session`). Veritabanı yalnızca onun SHA-256 özetini (hash) tutar.
- **ticket** (bilet) = bir adım yarım kalmışken tarayıcıya verilen rastgele bir token (örneğin "sana e-postayla bir kod yolladım, kodla geri gel"). Veritabanı yalnızca özetini tutar.
- **second step / second factor** (ikinci adım / ikinci faktör) = şifreden sonra, bir kimlik doğrulayıcı uygulamadan gelen 6 haneli kod (TOTP, Google Authenticator ile aynı) veya tek kullanımlık bir kurtarma kodu.
- **Tsunagi** (io_uring ağ motoru) HTTP sunucusunu çalıştırır; buradaki işleyiciler (handler) bir `Request` alıp bir `Response` döndüren düz fonksiyonlardır.

İki dosya şunlardır: `src/auth/routes.cpp` (tüm hesap rotaları ve diğer modüllerin kullandığı birkaç yardımcı) ve `src/auth/second_factor.cpp` (admin için TOTP). Başlıkları `include/ansekai/auth/routes.hpp` ve `include/ansekai/auth/second_factor.hpp` dosyalarıdır.

## Baştan sona nasıl çalışır

E-postayla kayıt (e-posta kullanan her giriş adımı aynı şekilde çalışır):

```
browser                        main (routes.cpp)                         database / mail
POST /api/auth/register ---->  register_user: check body, hash password
                               send_code(kSignUp, waiting data) --------> code row + email
        <---- 202 {code:{ticket,email}}
POST /api/auth/register/code ->register_code: check_code(ticket, code)
                               create_user_hashed, mail "welcome"
        <---- 201 + Set-Cookie session + device cookie  (signed_in)
```

Giriş:

```
POST /api/auth/login  -> rate limit -> verify_login(email,password)
   admin (or account without email):  second factor needed? -> 200 {secondFactor:{ticket}}
                                                       else -> signed_in (200)
   normal user: send_code(kSignIn) -> 202 {code:{ticket,email}}
POST /api/auth/login/code -> check_code -> tell_sign_in mail -> signed_in
POST /api/auth/login/second -> (second_factor.cpp) ticket + TOTP/recovery code -> signed_in
```

Her normal kullanıcı şifre VE kendisine e-postayla gönderilen bir kodla giriş yapar. Admin yalnızca isim ve şifreyle giriş yapar (böylece bozuk bir posta sunucusu admini dışarıda bırakamaz), isteğe bağlı olarak bir de kimlik doğrulayıcı kodu girer.

Tüm backend'deki diğer her korumalı rota, kimin istek yaptığını öğrenmek için `request_user(request)` çağırır. Main üzerinde oturum çerezini okur; çerez yoksa bir OAuth token'ı, sonra bir deploy anahtarı dener. Bir node üzerinde ise main'den gelen imzalı bir bileti (ticket) okur (`homes::read_ticket`).

`main.cpp` her şeyi kaydeder: önce `auth::add_routes`, sonra `auth::second_factor::add_routes`. Ayrıca `refuse_held` fonksiyonunu router'ın "forward" (iletme) kancasına (hook) takar ve `worlds/routes.cpp` de `refuse_held` fonksiyonunu çağırır.

## Dosyalar

### `src/auth/routes.cpp` — hesap rotaları, oturum yardımcıları, request_user

Dosya şöyle başlar: using ifadeleri, sabitler, sonra özel yardımcıları ve işleyicileri içeren anonim bir namespace, sonra `routes.hpp` içindeki public fonksiyonlar. Tüm işleyiciler iş parçacığının (thread) veritabanı bağlantısını (`db::thread_connection()`) kullanır; bu yüzden `RouteMode::Blocking` olarak kaydedilmeleri gerekir (veritabanını bekleyebilirler). Hemen her hata, `error_response(status, "code")` ile verilen kısa bir kod metnidir; panel bu kodları çevirir.

#### Sabitler (dosyanın başı)
- `kSessionCookie` `"ansekai_session"`: oturum çerezinin adı.
- `kStateCookie` `"ansekai_oauth_state"`: Google girişinin rastgele `state` değerini tutar.
- `kDeviceCookie` `"ansekai_device"`: "tanınan tarayıcı" çerezi.
- `kSessionSeconds` 30 gün: oturum çerezinin ömrü.
- `kDeviceDays` 180: tanınan bir tarayıcının ne kadar süre hatırlanacağı.
- `kDevicesKept` 10: bir hesabın kaç tarayıcıyı hatırladığı.
- `kStateSeconds` 10 dakika: Google state çerezinin ömrü.
- `kMinPasswordSize` 8, `kMaxPasswordSize` 128, `kMaxNameSize` 80, `kMaxAvatarSize` 256 KiB, `kStateSize` 32 (state için rastgele bayt sayısı).
- `kLoginWindow` 15 dakika, `kLoginsFromOne` 10, `kLoginsFromAll` 50: giriş sınırlayıcısı (bkz. `too_many_logins`).

#### `cookie_header(config, name, value, max_age)`
Bir `Set-Cookie` değeri üretir: `Path=/; HttpOnly; SameSite=Lax; Max-Age=...`, ayrıca `config.secure_cookies` açıksa `Secure`. Max-Age 0 çerezi siler. `logout`, `google_start`, `google_callback`, `signed_in` tarafından kullanılır.

#### `remember_device(config, user_id)`
Yeni bir rastgele token üretir, özetini hesap için `login_devices` tablosuna yazar, 180 günden eski olan veya en yeni 10'un dışında kalan cihazları siler ve cihaz çerezi için bir `Set-Cookie` metni döndürür (`Path=/api/auth`, `HttpOnly`, `SameSite=Strict`, 180 gün). Neden: daha önce giriş yapmış bir tarayıcı daha yumuşak bir hız sınırı (rate limit) alır (yabancılar hesabın sahibini dışarıda bırakamaz). Yan etki: iki veritabanı yazması. Çağıranlar: `signed_in`, `google_callback`.

#### `known_device(request, name)`
Cihaz çerezi, e-postası VEYA kullanıcı adı `name` olan hesabın bir `login_devices` satırıyla eşleşirse ve satır 180 günden yeniyse true döner. Çerez veya isim boşsa false. Çağıran: `login`. Çerezi yalnızca sunucu okur (`HttpOnly`'dir ve sadece `/api/auth` yoluna gönderilir).

#### `banned(user)`
`{error:"account_banned", until: <tarih veya null>}` içeren 403 cevabını üretir. Çağıranlar: `login`, `login_code`, `reset_password`.

#### `user_json(user)`
Panelin bir hesap hakkında aldığı JSON: `id`, `email`, `displayName`, `plan`, `gameLimit` (null = sınırsız), `isAdmin`, `hold` (durum ve bitiş zamanı, veya null), `lockedGames` (planın oyun sınırı yüzünden kilitlenen oyunlar), `paymentFailed` (bir abonelik `past_due`), `lockedByPayment` (son abonelik gecikmiş veya gecikmeden sonra bitmiş), `adminPath` (yalnızca admin için: site ayarlarındaki gizli admin URL yolu) ve `avatar` (`/api/account/avatar?v=<ms>` biçiminde bir URL veya null; sürüm numarası yükleme zamanıdır, böylece tarayıcılar onu sonsuza kadar önbelleğe alabilir). Birkaç sorgu çalıştırır. `find_plan(user.plan)` bir `std::optional<Plan>` döndürür ve kontrol edilmeden dereference edilir; bu yüzden bilinmeyen bir plan kimliği tanımsız davranış (undefined behavior) olur (belirsiz: veritabanının bunu engelleyip engellemediği). Çağıranlar: `signed_in`, `change_name`, `change_avatar`, `remove_avatar`, `me`.

#### `text_field(body, name)`
JSON'dan bir metin alanı okur; alan yoksa veya metin değilse `""` verir. Yanlış bir tür asla istisna (exception) fırlatmasın diye her yerde kullanılır.

#### `tell_sign_in(user, request)`
"Giriş yapıldı" postasını (`kSignedIn` şablonu) isim, zaman (dakikaya kadar) ve istemci adresiyle gönderir; böylece sahip yabancıları fark eder. Çağıranlar: `login_code`, `google_callback`.

#### `code_sent(ticket, email)`
`{code:{ticket,email}}` ile 202 cevabı: "kod e-postana gitti". Tarayıcı bileti saklar.

#### `code_failed(check)`
Yanlış kod 401 `wrong_code` verir; başka her durum (süresi dolmuş, tükenmiş) 410 `code_expired` verir.

#### `register_user(config, request)` — POST /api/auth/register
Kaydın 1. adımı. Şu durumlarda reddeder: config'te giriş kapalıysa (`login_disabled`) veya site ayarlarında kayıt kapalıysa (`signup_disabled`), gövde bir JSON nesnesi değilse (`invalid_request`), `normalize_email` sonrası e-posta boşsa (`invalid_email`), şifre 8..128 bayt değilse (`invalid_password`), görünen isim 80'den uzunsa (`invalid_name`) veya şartlar kutusu işaretli değilse (`terms_required`, `site::accepted_terms` üzerinden). İsim yoksa e-postanın `@` öncesi kısmı kullanılır. Sonra e-postanın alınmış olup olmadığına bakar ve şifreyi HER ZAMAN özetler (böylece süre hiçbir şey ele vermez). Alınmışsa `send_taken` sahibine "zaten bir hesabın var" postası yollar; boşsa `send_code(kSignUp, {email,"",name,hash})` bekleyen veriyi saklar ve bir kod postalar. İkisi de aynı şekilde 202 cevabı verir, böylece hangi e-postaların hesabı olduğunu kimse öğrenemez. Henüz hesap oluşturulmaz. Çok fazla kod isteği 429 `too_many_codes` verir.

#### `register_code(config, request)` — POST /api/auth/register/code
2. adım. Aynı anahtar (switch) kontrolleri, sonra `check_code(kSignUp, ticket, code)`. Site ayarlarında ön kayıt (pre-registration) açıksa şartların kabulünü kaydeder ve veriyi `site::pre_register` fonksiyonuna verir (admin hesapları elle içeri alır). Değilse `create_user_hashed` çalışır; null dönerse e-posta bu arada alınmış demektir (409 `email_taken`). Başarılı olursa kabulü kaydeder, hoş geldin postasını yollar ve `signed_in(config, user, 201)` döndürür.

#### `picture_type(bytes)`
İlk baytlara bakar: PNG imzası, JPEG `ff d8 ff` veya `RIFF....WEBP`. Mime türünü ya da hiçbir şey döndürür. İddia edilen Content-Type'a güvenilmez.

#### `trimmed(text)`
İki uçtaki boşlukları siler. `change_name` tarafından kullanılır.

#### `hex_of(bytes)` / `bytes_of_hex(text)`
Baytları küçük harfli hex'e ve geri çevirir. Neden: veritabanı sarmalayıcısı (wrapper) metin değerleri gönderir; bu yüzden ikili (binary) avatarlar hex olarak girer ve PostgreSQL `decode($1,'hex')` / `encode(avatar,'hex')` yapar. `bytes_of_hex` geçerli küçük harfli hex varsayar.

#### `change_name(request)` — POST /api/account/name
JSON gövde (400 `invalid_request`, ilk bu kontrol edilir) ve bir oturum (401 `not_signed_in`) gerekir. `displayName` değerini kırpar; boşsa veya 80'den uzunsa 400 `invalid_name` verir. `users.display_name` alanını günceller ve yeni `user` değerini döndürür.

#### `change_avatar(request)` — POST /api/account/avatar
Gövdede ham resim baytları vardır. Oturum gerekir; Content-Type `image/` ile başlamalıdır (415 `invalid_avatar`, başka bir sitedeki bir form bu türü gönderemez); boyut 256 KiB'ı aşarsa 413 `avatar_too_large`; bilinmeyen biçim 400 `invalid_avatar` verir. Baytları, türü ve `avatar_at = now()` değerini saklar. Not: güncellemeden ÖNCE okunmuş kullanıcı nesnesinden üretilen `user_json(*user)` döndürür, ama avatar URL'si `user_json` içinde veritabanından okunur, bu yüzden yenisini gösterir.

#### `remove_avatar(request)` — POST /api/account/avatar/remove
Avatar sütunlarını NULL yapar.

#### `avatar(request)` — GET /api/account/avatar
Yalnızca giriş yapmış hesabın resmini döndürür (yoksa 404 `not_found`). `Cache-Control: private, max-age=31536000, immutable`, `X-Content-Type-Options: nosniff` ve `Content-Security-Policy: default-src 'none'` ayarlar; böylece dosya asla bir sayfa olarak çalışamaz.

#### `too_many_logins` (bildirim, tanım sonra gelir)
`password_of` fonksiyonunun komşuları ve `check_password` buna ihtiyaç duyduğu için varsayılan `known = false` ile erken bildirilir. Aşağıdaki tanıma bakın.

#### `password_of(database, user_id)`
Hesabın `password_hash` değerini döndürür; satır yoksa veya özet NULL ise hiçbir şey döndürmez. Bir veritabanı değeri `std::optional<std::string>`'dir (`db::Value`), bu yüzden NULL bir sütun boş bir optional olarak çıkar. Yalnızca Google ile açılmış bir hesabın özeti NULL'dur, bu yüzden "şifresiz" sayılır. Sorgu `id::text` değerini kimlik metniyle karşılaştırır. Çağıranlar: `change_email`, `change_email_code`, `me`, `check_password`.

#### `change_email(request)` — POST /api/account/email
Bir e-posta değişikliğini başlatır. Oturum gerekir. Yeni e-posta normalize edilir (boşsa 400 `invalid_email`). Hesabın şifresi varsa `check_password` geçmelidir (şifre sahibin kendisi olduğunu kanıtlar; çalınmış bir oturum tek başına yetmez). Şifresi yoksa ve hiç e-postası da yoksa (admin) 409 `password_required`. Sonra, kayıttaki gibi, alınmış bir e-posta boş biri gibi cevaplanır (`send_taken` ile `send_code(kEmail, {newEmail, userId})`). Şifresiz (Google) bir hesap ayrıca mevcut adresine ikinci bir kod alır ve cevap iki bileti de içerir (`code` ve `current`). Sınırlarda 429 `too_many_codes`.

#### `change_email_code(request)` — POST /api/account/email/code
Değişikliği bitirir. Şifresiz ve e-postası olan bir hesap için önce `currentTicket` ve `currentCode` kontrol edilir (böylece yeni kod boşa harcanmaz); her iki bilet de bu hesaba ait olmalıdır. Mevcut bilet veya kod eksikse 400 `current_code_required`; mevcut bilet ayrıca bu hesabın kimliğini ve mevcut e-postasını taşımalıdır, yoksa 410 `code_expired`. Sonra yeni kod kontrol edilir ve bu hesaba ait olmalıdır. Sonra tek bir try bloğunda: `users.email` güncellenir ve `account_revision` artırılır, tüm `login_devices` silinir, mevcut oturum dışındaki tüm oturumlar silinir. Benzersizlik (unique) ihlali 409 `email_taken` verir; diğer veritabanı hataları yeniden fırlatılır. Ardından: `homes::push_user` (home'lara değişikliği bildirir), `oauth::end_all` (OAuth token'larını bitirir) ve ESKİ adrese "e-posta değişti" postası. `{email}` döndürür.

#### `too_many_logins(request, name, known)` — sınırlayıcı
Giriş denemelerini küçük harfe çevrilmiş hesap adına göre sayar. Statik bir `Limiter` ve iki politika vardır: normal = aynı adresten pencere başına 10 VE tüm adreslerden 50 (pencere 15 dakika, bekleme de 15 dakika); `own` (tanınan tarayıcılar için) = yalnızca adres başına 10 kuralı. Makinenin kendisinden gelen istekler (`site::is_local`) hiçbir zaman sınırlanmaz. Var olmayan hesaplar var olanlarla aynı şekilde sayılır, bu yüzden bekleme hiçbir şey sızdırmaz. İzin verilirse boş bir optional döner, aksi halde `retryAfter` ve bir `Retry-After` başlığıyla 429 `too_many_logins` döner. Çağıranlar: `login`, `check_password` (`"password:"+userId` anahtarıyla).

#### `login(config, request)` — POST /api/auth/login
`email` alanı bir e-posta veya adminin adını tutar (`@` yok, bu yüzden normalize edilmez). 128 baytı aşan şifre hemen 401 verir (özetleme yapılmaz). Sonra hız sınırı, sonra `verify_login`. Başarısız olursa `site::pre_registration_state` sorulur; böylece onay bekleyen biri "yanlış şifre" yerine `pre_registration_<state>` (403) görür; değilse 401 `invalid_credentials`. Yasaklı hesap `banned()` alır. Giriş kapalıysa (config veya site ayarı) ve kullanıcı admin değilse 403 `login_disabled`. Admin veya e-postasız hesap için: `second_factor::required` doğruysa `{secondFactor:{ticket}}` (200) cevaplanır, değilse hemen giriş yapılır. Diğerleri için: bir kod postalanır (`kSignIn`) ve 202 cevaplanır.

#### `login_code(config, request)` — POST /api/auth/login/code
Postalanan kodu kontrol eder, kullanıcıyı yükler (yoksa 410 `code_expired`), yasak ve kapalı giriş kontrollerini tekrar yapar (kod yoldayken değişmiş olabilirler), `tell_sign_in` gönderir ve `signed_in` çalışır.

#### `forgot(config, request)` — POST /api/auth/forgot
Girişin açık olması gerekir. E-postayı arar; hesap varsa `send_code(kReset, ...)` çalışır. Aksi halde (veya kod gönderilemezse) `fake_ticket()` ile cevap verir. Her zaman aynı cevabı verir, böylece hangi e-postaların var olduğunu kimse öğrenemez. (Gönderim sınırı hatası da bilerek başarı gibi görünür.)

#### `reset_password(config, request)` — POST /api/auth/reset
Önce şifre uzunluğunu kontrol eder (böylece kötü bir şifre kodu tüketmez), sonra kodu. Sonra: yeni şifre özeti, hesabın tüm oturumları ve cihazları silinir, `oauth::end_all`, "şifre değişti" postası. Sonra kullanıcıyı yeniden yükler ve aynı yasak / kapalı kontrollerini uygular; hesabın ikinci adımı varsa giriş yapmak yerine `{secondFactor:{ticket}}` ile cevap verir (gelen kutusu e-postayı kanıtlar, uygulamayı değil). Yoksa `signed_in`.

#### `logout(config, request)` — POST /api/auth/logout
JSON içerik türü gerektirir (siteler arası formlara karşı). Oturum satırını siler ve çerezi temizler.

#### `me(request)` — GET /api/auth/me
Giriş yapılmamışsa 401, yoksa `{user: ..., hasPassword}`. Panel, e-posta değişikliğinden önce şifre sorup sormayacağını `hasPassword` ile anlar.

#### `google_start(config)` — GET /api/auth/google
Taze bir rastgele `state` ile Google giriş URL'sine yönlendirir ve state çerezini 10 dakikalığına ayarlar. Giriş kapalıysa `/login?error=login_disabled` adresine yönlendirir; Google client id ayarlı değilse `google_not_configured`. Blocking bir rota değildir (veritabanı yok).

#### `google_callback(config, request)` — GET /api/auth/google/callback
Her hata `/login?error=<code>` adresine yönlendirir ve state çerezini temizler (`failed` lambda'sı). Adımlar: giriş açık; `state` sorgusu state çerezine eşit (aynı tarayıcıyı kanıtlar); `google_profile` `code` değerini profille değiştirir; e-posta normalize edilir, isim varsayılan olarak e-posta ön ekidir. Kayıt kapalı ve Google kimliği yeni ise `signup_disabled`. Ön kayıt açık, Google kimliği ve e-posta ikisi de yeni ise: `site::pre_register_google` ve `pre_registration_pending` veya `pre_registration_rejected` ile başarısızlık. Sonra `google_user` hesabı bulur veya oluşturur (`EmailTaken` `email_taken` verir). İlk kez giriş şartların kabulünü kaydeder. Yasaklı ise `account_banned`. İkinci adım gerekiyorsa `/login?second=<ticket>` adresine yönlendirir. Değilse giriş postasını yollar, bir oturum oluşturur ve üç çerezle `/dashboard` adresine yönlendirir (state temizlenir, oturum, cihaz).

#### `ansekai::auth::signed_in(config, user, status)` (public)
Veritabanında bir oturum oluşturur ve `{user}` ile iki çerez içeren bir cevap döndürür: oturum ve cihaz. Kayıt, giriş, sıfırlama ve ikinci adım tarafından kullanılır.

#### `ansekai::auth::check_password(request, user_id, typed)` (public)
Hassas bir adım şifreyi yeniden istediğinde kullanılır. Sorun yoksa veya hesabın şifresi yoksa boş döner. Boş yazılmış şifre 400 `password_required` verir; sınırlayıcı tahmini sayar; çok uzun veya yanlış olan 401 `wrong_password` verir. Çağıranlar (grep): `change_email` ve `second_factor::admin_start`. Başlıkta bildirilmiştir, böylece diğer modüller kullanabilir, ama henüz hiçbiri kullanmıyor.

#### `ansekai::auth::is_json(request)` (public)
`Content-Type` `application/json` ile başlıyorsa true. Başka bir siteden gelen tarayıcı formu bunu CORS ön isteği (preflight) olmadan gönderemez, bu yüzden bir CSRF koruması olarak işe yarar. Hemen her POST işleyicisi tarafından kullanılır.

#### `ansekai::auth::request_user(request)` (public)
Kimin istek yaptığını söyleyen tek fonksiyon. Bir node üzerinde (`site::settings()->role == "node"`): imzalı bileti okur (`homes::read_ticket`) ve bilet bir kullanıcıyı gösteriyorsa (`"-"` değilse) yasaklı değilse o kullanıcıyı yükler; `is_admin` false ve hold'u olmayan bir `User` döndürür. Main üzerinde: oturum çerezi varsa `session_user`; çerez yoksa bir OAuth token'ı (`oauth::oauth_user`) veya bir deploy anahtarı (`deploy_user`). Bir sorgu çalıştırır, bu yüzden yalnızca Blocking rotalarda kullanılmalıdır. Neredeyse her modül çağırır (billing, games, storage, rooms, worlds vb.).

#### `ansekai::auth::add_routes(router, config)` (public)
Şunları kaydeder: POST `/api/auth/register`, `/register/code`, `/login`, `/login/code`, `/forgot`, `/reset`, `/logout`; GET `/api/auth/me`; POST `/api/account/email`, `/email/code`, `/name`, `/avatar`, `/avatar/remove`; GET `/api/account/avatar`; GET `/api/auth/google`, `/api/auth/google/callback`. Config referansla yakalanır, bu yüzden router'dan uzun yaşamalıdır.

#### `ansekai::auth::refuse_held(request)` (public)
İletilen panel istekleri için (ve worlds tarafından) çağrılır. Yalnızca `/api/games`, `/api/plan`, `/api/game` veya `/api/game/...` yollarına yapılan GET olmayan istekler kontrol edilir. `suspended` bir hesap 403 `account_suspended` alır (`until` ile). Sonra: `/api/game/delete` dışındaki bir `/api/game/` altı yol için, oyun (`homes::request_game`'den, 36 karakter) bu kullanıcıya aitse ve kilitliyse (planın oyun sınırının üstünde) ve silinmemişse 423 `game_locked`. Silmeye izin verilir ki sahip yer açabilsin. Boş, "devam et" demektir.

### `src/auth/second_factor.cpp` — admin için TOTP ikinci adımı

RFC 6238 TOTP'yi (6 hane, 30 saniyelik adım, OpenSSL `EVP_Q_mac` üzerinden HMAC-SHA1) ve 10 kurtarma kodunu uygular. Yalnızca admin tarafı bunu açabilir. Şifreyle girişte (`login`) ikinci adım yalnızca admin veya e-postasız hesap için istenir; `reset_password` ve `google_callback` bunu `totp_secret` değeri olan her hesap için ister. Kullanılan veritabanı sütunları: `users.totp_secret`, `totp_pending`, `totp_last_step`, `second_factor_fails`, `second_factor_fails_since`; tablolar `second_factor_tickets` ve `recovery_codes`. `totp_secret` ve `totp_pending` AES-256-GCM ile kilitli tutulur (`site::secrets`, değerler `enc1:` ile başlar).

#### Sabitler
`kStepSeconds` 30; `kTicketMinutes` 5 (bilet ömrü); `kTicketTries` 5 (bilet başına deneme); `kMaxFails` 10 ve `kFailWindowMinutes` 15 (hesap beklemeye geçmeden önceki yanlış kod sayısı); `kRecoveryCodes` 10; `kSessionCookie` (routes.cpp'dekinin kopyası, diğerleri kapatılırken mevcut oturumu korumak için gerekir); `kBase32` RFC 4648 alfabesi.

#### `enum class Check { Right, Wrong, Locked }`
Bir kodu kontrol etmenin sonucu.

#### `bytes_of_hex(hex)` (özel)
Hex metnini `std::stoi` ile baytlara çevirir. Rastgele token'ı (hex) ham sırra (secret) çevirmek için kullanılır.

#### `base32(bytes)` / `from_base32(text)`
base32'ye kodlar / base32'den çözer (dolgu yok). Çözme, alfabede olmayan karakterleri atlar. Kimlik doğrulayıcı uygulamalar base32 sırları kullanır.

#### `code_at(key, step)`
8 baytlık big endian adım sayacının HMAC-SHA1 değeri, dinamik kısaltma (RFC 4226), sıfırla doldurulmuş altı hane. OpenSSL başarısız olursa `std::runtime_error("hmac failed")` fırlatır.

#### `current_step()`
Unix saniyesi bölü 30.

#### `cleaned(code)`
Yalnızca harf ve rakamları tutar, küçük harfe çevirir; böylece "123 456", "ABCDE-12345" çalışır.

#### `right_step(secret, code, last_step)`
now-1, now, now+1 adımlarını dener (saat kayması) ve yalnızca `last_step` değerinden büyük bir adımı kabul eder (böylece bir kod bir kez çalışır). `same_text` ile karşılaştırır (sabit zamanlı, `crypto.hpp` içinden). Adımı veya hiçbir şeyi döndürür.

#### `count_fail(database, user_id)`
Tek bir SQL güncellemesi: 15 dakikalık pencere içinde `second_factor_fails` değerini artırır veya sayımı 1'den yeniden başlatır. Sayım tam 10'a ulaştığında bir admin uyarısı yollar (`site::alerts::tell`): biri şifreyi biliyor.

#### `check(database, user_id, typed, secret_column = "totp_secret")`
Sırrı (sütun adı güvenilir bir sabittir, "totp_secret" veya "totp_pending"), son adımı ve kilit bayrağını yükler. Sır yoksa Wrong verir; pencerede 10 veya daha fazla hata varsa Locked verir. 6 karakterlik bir kod TOTP olarak denenir: sır `site::secrets::open` ile açılır ve `right_step`'e verilir; son adım koşullu bir `UPDATE ... WHERE totp_last_step < $2` ile ilerletilir, böylece aynı kodla iki paralel istek ikisi de kazanamaz. 10 karakterlik bir kod kurtarma kodudur (yalnızca gerçek sır sütunu için, bekleyen için değil): özeti `used_at IS NULL` koşuluyla kullanıldı olarak işaretlenir. Başarı hata sayacını sıfırlar. Başka her şey `count_fail` çağırır ve Wrong döndürür.

#### `new_recovery_codes(database, user_id)`
Eski kodları siler, 10 rastgele 10 karakterlik kod üretir, her birinin yalnızca SHA-256 özetini saklar ve onları `xxxxx-xxxxx` metinleri olarak döndürür (kullanıcının onları gördüğü tek an).

#### `state_of(database, user_id)`
`{enabled, recoveryLeft}`: `totp_secret` değerinin ayarlı olup olmadığı ve kaç kurtarma kodunun kullanılmadığı.

#### `code_of(request)`
Gövdedeki `code` metni, 40 karaktere kesilmiş, veya boş.

#### `refused(result)`
Locked 429 `too_many_tries` verir, diğer durumda 401 `wrong_code`.

#### `login_second(config, request)` — POST /api/auth/login/second
JSON ve metin bir `ticket` gerekir. Tek bir SQL ifadesi, canlı bir bilet (süresi dolmamış, 5 denemenin altında) için `attempts` değerini artırır ve kullanıcı kimliğini döndürür; satır yoksa 410 `code_expired`. Sonra `check`. Başarılıysa o bileti ve süresi dolmuş tüm biletleri siler, kullanıcıyı yeniden yükler (yoksa veya yasaklıysa 410) ve `signed_in`. Not: yanlış kodla kullanılmış bir bilet, kod kontrol edilmeden önce bile denemeyi sayar.

#### `admin_state(request)` — GET /api/admin/second-factor
`site::admin_before_second_step(request)` admini verir, yoksa rota 404 cevaplar (admin tarafı gizlidir). `state_of` döndürür. `admin_of` değildir: ikinci adımı olmayan admin kurmak için bu route'lara ulaşabilmelidir, çünkü `admin_of` o admine 404 verir.

#### `admin_start(request)` — POST /api/admin/second-factor/start
Admin değilse 404; 409 `already_enabled`; adminin şifresi yoksa 409 `password_required`; sonra yazılan `password` ile `check_password` (çalınmış bir oturum bunu açabilmemeli). 20 baytlık bir sır üretir, `site::secrets::seal` ile kilitleyip `totp_pending` içine saklar ve düz sırrı `{secret, uri}` olarak döndürür; burada `uri` bir `otpauth://totp/...` bağlantısıdır (etiket kullanıcı adı veya e-posta, yayıncı (issuer) "Ansekai" artı ayarlıysa node adıdır; `escape` lambda'sı harfler, rakamlar ve `-._` dışındaki her şeyi yüzde ile kodlar).

#### `admin_confirm(request)` — POST /api/admin/second-factor/confirm
Bir kodu `totp_pending` ile karşılaştırır. Doğruysa: bekleyeni `totp_secret` içine taşır (SQL içinde, böylece kilitli kalır), adminin diğer tüm oturumlarını siler, kurtarma kodlarını üretir ve durumu artı `recoveryCodes` döndürür. Açıldığına dair bir uyarı gönderir.

#### `admin_change(request, disable)` — kapatma ve kurtarma rotaları
Etkin sırdan doğru bir kod gerekir. `disable` true: sırrı ve bekleyeni temizler, kurtarma kodlarını siler, bir uyarı gönderir, durumu döndürür. False: yeni kurtarma kodları üretir ve onları döndürür.

#### `ansekai::auth::second_factor::required(database, user_id)` (public)
Hesabın bir `totp_secret` değeri varsa true. `login`, `reset_password`, `google_callback` tarafından çağrılır.

#### `ansekai::auth::second_factor::ticket_for(database, user_id)` (public)
Rastgele bir bilet üretir, özetini 5 dakikalık bir bitiş süresiyle saklar, düz bileti tarayıcı için döndürür. Tek başına bir bilet hiçbir şeyi açmaz; yalnızca denemeye izin verir.

#### `ansekai::auth::second_factor::add_routes(router, config)` (public)
POST `/api/auth/login/second`, GET `/api/admin/second-factor`, POST `.../start`, `.../confirm`, `.../disable`, `.../recovery` rotalarını kaydeder. Hepsi Blocking.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kSessionSeconds` | 30 gün | oturum çerezi ömrü |
| `kDeviceDays` / `kDevicesKept` | 180 gün / 10 | tanınan tarayıcılar |
| `kStateSeconds` | 10 dk | Google state çerezi |
| `kMinPasswordSize` / `kMaxPasswordSize` | 8 / 128 bayt | şifre uzunluğu |
| `kMaxNameSize` | 80 | görünen isim uzunluğu |
| `kMaxAvatarSize` | 256 KiB | avatar yükleme |
| `kLoginWindow`, `kLoginsFromOne`, `kLoginsFromAll` | 15 dk, 10, 50 | hesap adı başına giriş sınırı |
| `kStepSeconds` | 30 | TOTP adımı |
| `kTicketMinutes`, `kTicketTries` | 5, 5 | ikinci adım bileti |
| `kMaxFails`, `kFailWindowMinutes` | 10, 15 | yanlış ikinci adım kodları |
| `kRecoveryCodes` | 10 | kurtarma kodları |
| Config `login_enabled`, `secure_cookies`, `public_url`, `google_client_id` | (config'ten) | anahtarlar ve URL'ler |
| Site ayarları `sign_in`, `sign_up`, `pre_registration`, `admin_path`, `role`, `node_name` | (site ayarlarından) | çalışma zamanı anahtarları |

## Dikkat edilmesi gerekenler

- Bir e-postanın hesabı olup olmadığını asla belli etme: kayıt, şifremi unuttum ve e-posta değiştirme, alınmış ve boş adreslere aynı cevabı verir ve şifreyi her iki durumda da özetler. Düzenlerken bunu koru.
- `request_user` bir sorgu çalıştırır; yalnızca `RouteMode::Blocking` rotalarda kullan.
- Her POST işleyicisi `is_json` kontrolü yapmalıdır (CSRF koruması). `change_avatar` aynı sebeple `image/` tür kontrolünü kullanır.
- Şifre sıfırlama ve e-posta değiştirme oturumları, cihazları ve OAuth token'larını bilerek siler; bunu koru.
- `reset_password` içinde şifre uzunluğu kod tüketilmeden önce kontrol edilir, böylece kötü bir şifre kodu yakmaz.
- `second_factor.cpp` içinde SQL'e eklenen sütun adı (`secret_column`) güvenilir bir sabit kalmalı, asla kullanıcı metni olmamalıdır.
- `kSessionCookie` iki kez tanımlıdır (routes.cpp ve second_factor.cpp); ikisini de değiştir.
- Yasak ve "giriş kapalı" durumu kod adımından sonra tekrar kontrol edilir, çünkü bu arada değişebilirler.
- Rotalar `config` değerini referansla yakalar; router'dan uzun yaşamalıdır.
- routes.cpp ve second_factor.cpp içindeki `bytes_of_hex`, farklı dönüş türlerine sahip iki ayrı özel fonksiyondur.

## Nasıl değiştirilir

1. **Yeni bir hesap alanı rotası ekle** (örneğin bir dil ayarı): `routes.cpp` anonim namespace'ine `change_name` fonksiyonunu kopyalayan bir işleyici ekle (is_json, `request_user`, `text_field` ile doğrulama, `UPDATE users`), panel ihtiyaç duyuyorsa alanı `user_json` içine ekle, sonra `auth::add_routes` içinde kaydet. Sütun için bir migration ekle (eski bir migration'ı asla düzenleme).
2. **Şifre kurallarını değiştir**: `kMinPasswordSize` / `kMaxPasswordSize` değerlerini düzenle; bunlar `register_user`, `login` ve `reset_password` tarafından kullanılır.
3. **Giriş hız sınırını değiştir**: `kLoginWindow`, `kLoginsFromOne`, `kLoginsFromAll` değerlerini veya `too_many_logins` içindeki iki `Policy` nesnesini düzenle.
4. **Başka bir resim türünü destekle**: `picture_type` içine bir imza kontrolü ekle; `avatar` işleyicisi saklanan mime türü her neyse onu döndürür.
5. **Normal kullanıcılar için ikinci adımı zorunlu kıl**: `login` içinde `user->is_admin || user->email.empty()` dalı `second_factor::required` fonksiyonunun sorulduğu yerdir; yalnızca admine ait etkinleştirme rotaları `second_factor.cpp` içindedir (`admin_start` ve diğerleri `site::admin_of` kullanır), bu yüzden admin olmayanlar için etkinleştirme rotaları da gerekir.
