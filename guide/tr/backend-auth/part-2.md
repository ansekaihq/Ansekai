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
POST /api/auth/login  -> take a try -> verify_login(email,password) -> right: give it back
   admin (or account without email):  second factor needed? -> 200 {secondFactor:{ticket}}
                                                       else -> signed_in (200)
   normal user: send_code(kSignIn) -> 202 {code:{ticket,email}}
POST /api/auth/login/code -> check_code -> tell_sign_in mail -> signed_in
POST /api/auth/login/second -> (second_factor.cpp) ticket + TOTP/recovery code -> signed_in
```

Her normal kullanıcı şifre VE kendisine e-postayla gönderilen bir kodla giriş yapar. Admin yalnızca isim ve şifreyle giriş yapar (böylece bozuk bir posta sunucusu admini dışarıda bırakamaz), isteğe bağlı olarak bir de kimlik doğrulayıcı kodu girer.

Tüm backend'deki diğer her korumalı rota, kimin istek yaptığını öğrenmek için `request_user(request)` çağırır. Main üzerinde oturum çerezini okur; çerez yoksa bir OAuth token'ı, sonra bir deploy anahtarı dener. Bir node üzerinde ise main'den gelen imzalı bir bileti (ticket) okur (`homes::read_ticket`).

`main.cpp` her şeyi kaydeder: önce `auth::add_routes`, sonra `auth::second_factor::add_routes`. Ayrıca `refuse_held` fonksiyonunu router'ın "forward" (iletme) kancasına (hook) takar. Dünya yüklemeleri ve panelin dosyaları `games::refuse_stopped`'a sorar.

## Dosyalar

### `src/auth/routes.cpp` — hesap rotaları, oturum yardımcıları, request_user

Dosya şöyle başlar: using ifadeleri, sabitler, sonra özel yardımcıları ve işleyicileri içeren anonim bir namespace, sonra `routes.hpp` içindeki public fonksiyonlar. Tüm işleyiciler iş parçacığının (thread) veritabanı bağlantısını (`db::thread_connection()`) kullanır; bu yüzden `RouteMode::Blocking` olarak kaydedilmeleri gerekir (veritabanını bekleyebilirler). Hemen her hata, `error_response(status, "code")` ile verilen kısa bir kod metnidir; panel bu kodları çevirir.

#### Sabitler (dosyanın başı)
- `kSessionCookie` `"ansekai_session"`: oturum çerezinin adı.
- `kStateCookie` `"ansekai_oauth_state"`: Google girişinin rastgele `state` değerini tutar.
- `kJamCookie` `"ansekai_jam"`: Google yolunda, birinin hangi game jam için geldiği, `<ad>.<kod>` olarak.
- `kDeviceCookie` `"ansekai_device"`: "tanınan tarayıcı" çerezi.
- `kSessionSeconds` 30 gün: oturum çerezinin ömrü.
- `kDeviceDays` 180: tanınan bir tarayıcının ne kadar süre hatırlanacağı.
- `kDevicesKept` 10: bir hesabın kaç tarayıcıyı hatırladığı.
- `kStateSeconds` 10 dakika: Google state çerezinin ve jam çerezinin ömrü.
- `kMinPasswordSize` 8, `kMaxPasswordSize` 128, `kMaxNameSize` 80, `kMaxAvatarSize` 256 KiB, `kStateSize` 32 (state için rastgele bayt sayısı).
- `kLoginWindow` 15 dakika, `kLoginsFromOne` 10, `kLoginsFromAll` 50, `kLoginsFew` 3: bir hesabın yanlış şifreleri (bkz. `guesses`).
- `kSignUps` 30 ve `kSignUpsOfLine` 100: bir adresin ve bütün bir IPv6 hattının bir saatteki kayıtları (bkz. `too_many_sign_ups`).

#### `cookie_header(config, name, value, max_age)`
Bir `Set-Cookie` değeri üretir: `Path=/; HttpOnly; SameSite=Lax; Max-Age=...`, ayrıca `config.secure_cookies` açıksa `Secure`. Max-Age 0 çerezi siler. `logout`, `google_start`, `google_callback`, `signed_in` tarafından kullanılır.

#### `remember_device(config, user_id)`
Yeni bir rastgele token üretir, özetini hesap için `login_devices` tablosuna yazar, 180 günden eski olan veya en yeni 10'un dışında kalan cihazları siler ve cihaz çerezi için bir `Set-Cookie` metni döndürür (`Path=/api/auth`, `HttpOnly`, `SameSite=Strict`, 180 gün). Neden: daha önce giriş yapmış bir tarayıcının yanlış şifreleri yabancılarınkinden ayrı sayılır (bkz. `known_device`). Yan etki: iki veritabanı yazması. Çağıranlar: `signed_in`, `google_callback`.

#### `banned(user)`
`{error:"account_banned", until: <tarih veya null>}` içeren 403 cevabını üretir. Çağıranlar: `login`, `login_code`, `reset_password`.

#### `user_json(user)`
Panelin bir hesap hakkında aldığı JSON: `id`, `email`, `displayName`, `plan`, `gameLimit` (planın yerleri ve hesabın içinde olduğu, süren her game jam için bir yer, null = sınırsız), `jamPlaces` (jam'lerin henüz oyunu olmayan yerleri) ve `custom` (jam sürerken sahip olduğu ya da null), ikisi de `jams::standing_of`'tan, `isAdmin`, `hold` (durum ve bitiş zamanı, veya null), `lockedGames` (planın oyun sınırı yüzünden kilitlenen oyunlar), `paymentFailed` (bir abonelik `past_due`), `lockedByPayment` (son abonelik gecikmiş veya gecikmeden sonra bitmiş), `adminPath` (yalnızca admin için: site ayarlarındaki gizli admin URL yolu) ve `avatar` (`/api/account/avatar?v=<ms>` biçiminde bir URL veya null; sürüm numarası yükleme zamanıdır, böylece tarayıcılar onu sonsuza kadar önbelleğe alabilir). `planInfo` her sayfanın kendi plan hakkında söylediğidir: `{id, name, cents, dearer, limits}`; `dearer`, daha pahalı bir planın satılıp satılmadığını söyler, `limits` ise `plan_json`'dakilerdir, çünkü durdurulmuş bir plan artık hiçbir listede yoktur. Birkaç sorgu çalıştırır. Plan `plan_or_free`'den gelir, bu yüzden kimsenin bilmediği bir id solo olarak görünür. Çağıranlar: `signed_in`, `change_name`, `change_avatar`, `remove_avatar`, `me`.

#### `text_field(body, name)`
JSON'dan bir metin alanı okur; alan yoksa veya metin değilse `""` verir. Yanlış bir tür asla istisna (exception) fırlatmasın diye her yerde kullanılır.

#### `tell_sign_in(user, request)`
"Giriş yapıldı" postasını (`kSignedIn` şablonu) isim, zaman (dakikaya kadar) ve istemci adresiyle gönderir; böylece sahip yabancıları fark eder. Çağıranlar: `login_code`, `google_callback`.

#### `code_sent(ticket, email)`
`{code:{ticket,email}}` ile 202 cevabı: "kod e-postana gitti". Tarayıcı bileti saklar.

#### `code_failed(check)`
Yanlış kod 401 `wrong_code` verir; başka her durum (süresi dolmuş, tükenmiş) 410 `code_expired` verir.

#### `too_many_sign_ups(request)`
Kayıtları statik bir `Limiter` ile sayar: bir adresten saatte 30 (bir sınıf tek adresi paylaşır), bir IPv6 hattından (`limits::line_of`, bir /48) saatte 100. Sınır aşılırsa `retryAfter` ve bir `Retry-After` başlığıyla 429 `too_many_codes` cevaplar; boş sonuç devam et demektir. Bu makineden gelen istek (`site::is_local`) sayılmaz, o panelin kendisidir. Çağıran: `register_user`.

#### `register_user(config, request)` — POST /api/auth/register
Kaydın 1. adımı. Şu durumlarda reddeder: config'te giriş kapalıysa (`login_disabled`) veya site ayarlarında kayıt kapalıysa (`signup_disabled`), gövde bir JSON nesnesi değilse (`invalid_request`), `normalize_email` sonrası e-posta boşsa (`invalid_email`), şifre 8..128 bayt değilse (`invalid_password`), görünen isim 80'den uzunsa (`invalid_name`) veya şartlar kutusu işaretli değilse (`terms_required`, `site::accepted_terms` üzerinden). İsim yoksa e-postanın `@` öncesi kısmı kullanılır. Ardından `too_many_sign_ups` isteği 429 `too_many_codes` ile reddedebilir. Sonra e-postanın alınmış olup olmadığına bakar ve şifreyi HER ZAMAN özetler (böylece süre hiçbir şey ele vermez). Alınmışsa `send_taken` sahibine "zaten bir hesabın var" postası yollar; boşsa `send_code(kSignUp, {email,"",name,hash})` bekleyen veriyi saklar ve bir kod postalar. İkisi de aynı şekilde 202 cevabı verir, böylece hangi e-postaların hesabı olduğunu kimse öğrenemez. Henüz hesap oluşturulmaz. Gövdedeki `from`, kişiyi buraya getiren bağlantının etiketidir (`clean_label`); kodun satırında bekler ve hesaba geçer. Hiçbir cevap onu söylemez.

#### `register_code(config, request)` — POST /api/auth/register/code
2. adım. Aynı anahtar (switch) kontrolleri, sonra `check_code(kSignUp, ticket, code)`. Site ayarlarında ön kayıt (pre-registration) açıksa şartların kabulünü kaydeder ve veriyi `site::pre_register` fonksiyonuna verir (admin hesapları elle içeri alır). Bir game jam'in kodu, ona sahip herkes için böyle bir onaydır: gövdede `jams::opened_by`'ın kabul ettiği `jam` ve `jamCode` varsa (bkz. [Kodlar](../backend-jams/part-1.md#kodlar)) ve e-posta `site::turned_away` değilse hesap hemen oluşturulur. Ön kayıt kapalıyken de böyle bir kodla açılan hesabın jam'deki yeri hemen hazırdır (`jams::enter`). `opened_by`, hesap ve yeri, jam'i tutan tek bir transaction'dır: bir jam asla yerinden fazla hesap açmaz. Ön kayıt kapalıyken dolu ya da kapalı bir jam ve yanlış bir kod kimseyi hesap açmaktan alıkoymaz, hesap sadece jam'de olmaz. Hesabı `create_user_hashed` oluşturur; null dönerse e-posta bu arada alınmış demektir (409 `email_taken`). Başarılı olursa kabulü kaydeder (kodla gelen için ayrıntı `jam`), hâlâ bekleyen bir isteği kapatır (`site::close_request`), hoş geldin postasını yollar ve `signed_in(config, user, 201)` döndürür.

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

#### `too_many_logins` ve `right_login` (bildirimler, tanımlar sonra gelir)
`change_email` ve komşuları dosyada bunlardan önce geldiği için erken bildirilirler. Aşağıdaki tanımlara bakın.

#### `password_of(database, user_id)`
Hesabın `password_hash` değerini döndürür; satır yoksa veya özet NULL ise hiçbir şey döndürmez. Bir veritabanı değeri `std::optional<std::string>`'dir (`db::Value`), bu yüzden NULL bir sütun boş bir optional olarak çıkar. Yalnızca Google ile açılmış bir hesabın özeti NULL'dur, bu yüzden "şifresiz" sayılır. Çağıranlar: `change_email`, `change_email_code`, `me`, `check_password`.

#### `change_email(request)` — POST /api/account/email
İkinci adımı olan bir admin ayrıca `second` gönderir, uygulamasının altı hanesi: paroladan sonra `ask_app`.

Bir e-posta değişikliğini başlatır. Oturum gerekir. Yeni e-posta normalize edilir (boşsa 400 `invalid_email`). Hesabın şifresi varsa `check_password` geçmelidir (şifre sahibin kendisi olduğunu kanıtlar; çalınmış bir oturum tek başına yetmez). Şifresi yoksa ve hiç e-postası da yoksa (admin) 409 `password_required`. Sonra, kayıttaki gibi, alınmış bir e-posta boş biri gibi cevaplanır (`send_taken` ile `send_code(kEmail, {newEmail, userId})`). Şifresiz (Google) bir hesap ayrıca mevcut adresine ikinci bir kod alır ve cevap iki bileti de içerir (`code` ve `current`).

#### `change_email_code(request)` — POST /api/account/email/code
Değişikliği bitirir. Şifresiz ve e-postası olan bir hesap için önce `currentTicket` ve `currentCode` kontrol edilir (böylece yeni kod boşa harcanmaz); her iki bilet de bu hesaba ait olmalıdır. Mevcut bilet veya kod eksikse 400 `current_code_required`; mevcut bilet ayrıca bu hesabın kimliğini ve mevcut e-postasını taşımalıdır, yoksa 410 `code_expired`. Sonra yeni kod kontrol edilir ve bu hesaba ait olmalıdır. Sonra tek bir transaction içinde: `users.email` güncellenir ve `account_revision` artırılır (yalnızca hesap, kodun istendiği andaki gibiyse, yoksa 410), tüm `login_devices` silinir ve mevcut oturum dışında her şey için `close_access` çalışır. Benzersizlik (unique) ihlali 409 `email_taken` verir; diğer veritabanı hataları yeniden fırlatılır. Ardından: `homes::push_user` (home'lara değişikliği bildirir) ve ESKİ adrese "e-posta değişti" postası. `{email}` döndürür.

#### `lowered(text)`
Metnin küçük harfli hali; `Ada@x.com` ile `ada@x.com` tek hesap olarak sayılır.

#### `guesses()` ve `guesses_of(name, known)`
`guesses()` panelin tek `limits::Guesses` nesnesidir: bir hesabın yanlış şifreleri, bir adresten 15 dakikada 10, sonra 15 dakika bekleme; hesap her yerden toplam 50 yanlış aldığında her adresin 3 denemesi olur. `guesses_of` hesabın hangi anahtarla sayıldığını verir: `"login:" + name`, hesaba daha önce giriş yapmış bir tarayıcı için `"device:" + name`; ikisi ayrı sayılır.

#### `too_many_logins(request, name, known, taken)` — sınırlayıcı
Şifre kontrol edilmeden önce `Guesses::take` ile bir deneme alır ve onu `taken` içinde bırakır. Her istek sayılır, bu makineden gelen de. Var olmayan bir hesap var olanla aynı şekilde sayılır, bu yüzden bekleme hiçbir şey sızdırmaz. İzin verilirse boş bir optional döner, aksi halde `retryAfter` ve bir `Retry-After` başlığıyla 429 `too_many_logins` döner. Çağıranlar: `login`, `check_password` (`"password:"+userId` anahtarıyla).

#### `right_login(request, name, known, taken)`
Şifre doğruydu: denemeyi `Guesses::give_back` ile geri verir, yani yalnızca yanlış şifreler sayılır. Çağıranlar: `login`, `check_password`.

#### `login(config, request)` — POST /api/auth/login
`email` alanı bir e-posta veya adminin adını tutar (`@` yok, bu yüzden normalize edilmez). 128 baytı aşan şifre hemen 401 verir (özetleme yapılmaz). Sonra `known_device` ve `too_many_logins`, sonra `verify_login`. Doğru şifre `right_login`'den geçer. Başarısız olursa `site::pre_registration_state` sorulur; böylece onay bekleyen biri "yanlış şifre" yerine `pre_registration_<state>` (403) görür; değilse 401 `invalid_credentials`. Yasaklı hesap `banned()` alır. Giriş kapalıysa (config veya site ayarı) ve kullanıcı admin değilse 403 `login_disabled`. Admin veya e-postasız hesap için: `second_factor::required` doğruysa `{secondFactor:{ticket}}` (200) cevaplanır, değilse hemen giriş yapılır. Diğerleri için: bir kod postalanır (`kSignIn`) ve 202 cevaplanır.

#### `login_code(config, request)` — POST /api/auth/login/code
Postalanan kodu kontrol eder, kullanıcıyı yükler (yoksa 410 `code_expired`), yasak ve kapalı giriş kontrollerini tekrar yapar (kod yoldayken değişmiş olabilirler), `tell_sign_in` gönderir ve `signed_in` çalışır.

#### `forgot(config, request)` — POST /api/auth/forgot
E-postayı arar; hesap varsa `send_code(kReset, ...)` çalışır. Aksi halde `send_nothing(database, kReset, email)` ile cevap verir. Giriş kapalıyken (config ya da site ayarı) yalnızca bir adminin hesabı sayılır: yeni bir parola, birini ele geçirenin oturumlarını bitirir ve bu öyle bir sunucuda da çalışmalıdır. Her zaman aynı cevabı verir, böylece hangi e-postaların var olduğunu ya da hangisinin adminin olduğunu kimse öğrenemez. Yeterince posta almış bir e-posta yeni posta olmadan bir bilet alır; bilet en yeni postanın koduyla açılır.

#### `reset_password(config, request)` — POST /api/auth/reset
Önce şifre uzunluğunu kontrol eder (böylece kötü bir şifre kodu tüketmez), sonra kodu. Sonra tek bir transaction içinde: yeni şifre özeti (yalnızca hesap, kodun istendiği andaki gibiyse, yoksa 410), hesabın cihazları silinir, `close_access`. "Şifre değişti" postası oyunların kaç deploy anahtarının çalışmaya devam ettiğini de söyler. Sonra kullanıcıyı yeniden yükler ve aynı yasak / kapalı kontrollerini uygular; hesabın ikinci adımı varsa giriş yapmak yerine `{secondFactor:{ticket}}` ile cevap verir (gelen kutusu e-postayı kanıtlar, uygulamayı değil). Yoksa `signed_in`.

#### `logout(config, request)` — POST /api/auth/logout
JSON içerik türü gerektirir (siteler arası formlara karşı). Oturum satırını siler ve çerezi temizler.

#### `me(request)` — GET /api/auth/me
Giriş yapılmamışsa 401, yoksa `{user: ..., hasPassword}`. Panel, e-posta değişikliğinden önce şifre sorup sormayacağını `hasPassword` ile anlar.

#### `jam_in(request)`
`ansekai_jam` çerezindeki ad ve kod, çerez yoksa ikisi de boş. Çağıran: `google_callback`.

#### `google_start(config, request)` — GET /api/auth/google
Taze bir rastgele `state` ile Google giriş URL'sine yönlendirir ve state çerezini 10 dakikalığına ayarlar. Sorguda ada ve koda benzeyen `jam` ve `jamCode` varsa (`jams::path_of`) `ansekai_jam` çerezini de 10 dakikalığına ayarlar. Bunlar yoksa o çerezi temizler, aksi hâlde jam'siz bir giriş önceki jam'in sayfasında biterdi. Giriş kapalıysa `/login?error=login_disabled` adresine yönlendirir; Google client id ayarlı değilse `google_not_configured`. `from` içinde bir etiket varsa `state`'in arkasında, bir noktadan sonra ve bu sunucunun bir anahtarıyla kilitli olarak gider (`secrets::derived`): hiçbir çerez onu saklamaz, Google okuyamaz, yolda değiştirilmiş olan etiket sayılmaz. Blocking bir rota değildir (veritabanı yok).

#### `google_callback(config, request)` — GET /api/auth/google/callback
Her hata `/login?error=<code>` adresine yönlendirir ve state çerezini temizler (`failed` lambda'sı). Adımlar: giriş açık; `state`'in noktadan önceki kısmı state çerezine eşit (aynı tarayıcıyı kanıtlar), arkasındaki kısım yeni bir hesabın etiketidir; `google_profile` `code` değerini profille değiştirir; e-posta normalize edilir, isim varsayılan olarak e-posta ön ekidir. Kayıt kapalı ve Google kimliği yeni ise `signup_disabled`. Ön kayıt açık, Google kimliği ve e-posta ikisi de yeni ise: çerezdeki jam onu `register_code`'daki gibi, aynı türden bir transaction içinde içeri alır (`site::turned_away` burada Google kimliğine de bakar), almazsa `site::pre_register_google` ve `pre_registration_pending` veya `pre_registration_rejected` ile başarısızlık. Sonra `google_user` hesabı bulur veya oluşturur (`EmailTaken` `email_taken` verir), yeni hesap çerezdeki jam'de yerini alır, ön kayıt açık da olsa kapalı da olsa. Zaten hesabı olan jam'in sayfasına gelir ve Join'e basar. İlk kez giriş şartların kabulünü kaydeder ve hâlâ bekleyen bir isteği kapatır (`site::close_request`). Yasaklı ise `account_banned`. İkinci adım gerekiyorsa `/login?second=<ticket>` adresine yönlendirir. Değilse bir oturum oluşturur, giriş postasını yollar ve çerez bir jam söylüyorsa `/jam/<ad>?code=<kod>` adresine (`jams::path_of`), söylemiyorsa `/dashboard` adresine dört çerezle yönlendirir (state ve jam temizlenir, oturum, cihaz).

#### `ansekai::auth::signed_in(config, user, status, proven = false)` (public)
Veritabanında bir oturum oluşturur ve `{user}` ile iki çerez içeren bir cevap döndürür: oturum ve cihaz. `user` okunduktan sonra şifre değiştiyse oturum olmaz, cevap 410 `code_expired` olur. Kayıt, giriş, sıfırlama ve ikinci adım tarafından kullanılır.

#### `ansekai::auth::check_password(request, user_id, typed)` (public)
Hassas bir adım şifreyi yeniden istediğinde kullanılır. Sorun yoksa veya hesabın şifresi yoksa boş döner. Boş yazılmış şifre 400 `password_required` verir; sınırlayıcı bir deneme alır (doğru şifre onu geri verir); çok uzun veya yanlış olan 401 `wrong_password` verir. Çağıranlar (grep): `change_email` ve `second_factor::admin_start`. Başlıkta bildirilmiştir, böylece diğer modüller kullanabilir, ama henüz hiçbiri kullanmıyor.

#### `ansekai::auth::known_device(request, name)` (public)
Cihaz çerezi, e-postası, kullanıcı adı ya da kimliği `name` olan hesabın bir `login_devices` satırıyla eşleşirse ve satır 180 günden yeniyse true döner. Çerez veya isim boşsa false. Çağıranlar: `login`, `second_factor::login_second`. Çerezi yalnızca sunucu okur (`HttpOnly`'dir) ve yalnızca `/api/auth` altındaki yollar alır.

#### `ansekai::auth::is_json(request)` (public)
`Content-Type` `application/json` ile başlıyorsa true. Başka bir siteden gelen tarayıcı formu bunu CORS ön isteği (preflight) olmadan gönderemez, bu yüzden bir CSRF koruması olarak işe yarar. Hemen her POST işleyicisi tarafından kullanılır.

#### `ansekai::auth::request_user(request)` (public)
Kimin istek yaptığını söyleyen tek fonksiyon. Bir node üzerinde (`site::settings()->role == "node"`): imzalı bileti okur (`homes::read_ticket`) ve bilet bir kullanıcıyı gösteriyorsa (`"-"` değilse) yasaklı değilse o kullanıcıyı yükler; `is_admin` false ve hold'u olmayan bir `User` döndürür. Main üzerinde: oturum çerezi varsa `session_user`; çerez yoksa bir OAuth token'ı (`oauth::oauth_user`) veya bir deploy anahtarı (`deploy_user`). Bir sorgu çalıştırır, bu yüzden yalnızca Blocking rotalarda kullanılmalıdır. Neredeyse her modül çağırır (billing, games, storage, rooms, worlds vb.).

#### `ansekai::auth::add_routes(router, config)` (public)
Şunları kaydeder: POST `/api/auth/register`, `/register/code`, `/login`, `/login/code`, `/forgot`, `/reset`, `/logout`; GET `/api/auth/me`; POST `/api/account/email`, `/email/code`, `/name`, `/avatar`, `/avatar/remove`; GET `/api/account/avatar`; GET `/api/auth/google`, `/api/auth/google/callback`. Config referansla yakalanır, bu yüzden router'dan uzun yaşamalıdır.

#### `ansekai::auth::refuse_held(request)` (public)
İletilen panel istekleri için çağrılır. Yalnızca `/api/games`, `/api/plan`, `/api/game` veya `/api/game/...` yollarına yapılan GET olmayan istekler kontrol edilir. `suspended` bir hesap 403 `account_suspended` alır (`until` ile). Sonra: `/api/game/delete` dışındaki bir `/api/game/` altı yol için, oyun (`homes::request_game`'den, 36 karakter) bu kullanıcıya aitse ve kilitliyse (planın oyun sınırının üstünde) ve silinmemişse 423 `game_locked`. Silmeye izin verilir ki sahip yer açabilsin. Boş, "devam et" demektir.

### `src/auth/second_factor.cpp` — admin için TOTP ikinci adımı

RFC 6238 TOTP'yi (6 hane, 30 saniyelik adım, OpenSSL `EVP_Q_mac` üzerinden HMAC-SHA1) ve 10 kurtarma kodunu uygular. Yalnızca admin tarafı bunu açabilir. Şifreyle girişte (`login`) ikinci adım yalnızca admin veya e-postasız hesap için istenir; `reset_password` ve `google_callback` bunu `totp_secret` değeri olan her hesap için ister. Kullanılan veritabanı sütunları: `users.totp_secret`, `totp_pending`, `totp_last_step`, `second_factor_fails`, `second_factor_fails_since`; tablolar `second_factor_tickets` ve `recovery_codes`. `totp_secret` ve `totp_pending` AES-256-GCM ile kilitli tutulur (`site::secrets`, değerler `enc1:` ile başlar).

#### Sabitler
`kStepSeconds` 30; `kTicketMinutes` 5 (bilet ömrü); `kTicketTries` 5 (bilet başına deneme); `kMaxFails` 10 ve `kFailWindowMinutes` 15 (hesap beklemeye geçmeden önceki yanlış kod sayısı); `kRecoveryCodes` 10; `kRecoveryBytes` 8 (bir kurtarma kodunun rastgele baytları, 16 karakter); `kOldRecoverySize` 10 (eski sürümlerin verdiği kodların uzunluğu, kullanılana ya da yenilenene kadar çalışırlar); `kSessionCookie` (routes.cpp'dekinin kopyası, diğerleri kapatılırken mevcut oturumu korumak için gerekir); `kBase32` RFC 4648 alfabesi.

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
Yalnızca harf ve rakamları tutar, küçük harfe çevirir; böylece "123 456", "ABCD-EF12-3456-7890" çalışır.

#### `right_step(secret, code, last_step)`
now-1, now, now+1 adımlarını dener (saat kayması) ve yalnızca `last_step` değerinden büyük bir adımı kabul eder (böylece bir kod bir kez çalışır). `same_text` ile karşılaştırır (sabit zamanlı, `crypto.hpp` içinden). Boş bir sırrın (açılamayan) kodu yoktur. Adımı veya hiçbir şeyi döndürür.

#### `enum class Who { Stranger, Admin }`
Kodu kimin yazdığı: yalnızca şifreyi göstermiş biri ya da daha önce giriş yapmış (`known_device`) veya şu anda girişli bir tarayıcıdaki admin. İkisi ayrı sayılır, böylece şifreyi bilen biri admini bekletemez.

#### `admin_guesses()`
`Who::Admin` için bellekte duran statik bir `limits::Guesses` (15 dakikada 10 yanlış kod).

#### `take_try(database, user_id, who)`
Kod karşılaştırılmadan önce bir deneme alır, yani aynı anda gönderilen kodların her biri bir deneme harcar. Admin için `admin_guesses`'tan; yabancı için tek bir SQL güncellemesi 15 dakikalık pencere içinde `second_factor_fails` değerini artırır veya sayımı 1'den yeniden başlatır, 10 deneme bittiyse hiçbir satırı değiştirmez. False, deneme kalmadı demektir.

#### `right_try(database, user_id, who)`
Kod doğruydu: admin denemesini geri alır, yabancı için `second_factor_fails` 0 olur.

#### `tell_wrong(database, user_id)`
Bir yabancının yanlış kodundan sonra: sayım tam 10 ise bir admin uyarısı yollar (`site::alerts::tell`), biri şifreyi biliyor.

#### `tell_recovery(database, user_id)`
Bir kurtarma kodu kullanıldıktan sonra: adminin adını ve kaç kod kaldığını söyleyen bir admin uyarısı; kodu kendisi kullanmamış bir admin böylece öğrenir.

#### `check(database, user_id, typed, who, secret_column = "totp_secret")`
Sırrı (sütun adı güvenilir bir sabittir, "totp_secret" veya "totp_pending") ve son adımı yükler. Sır yoksa Wrong verir; deneme kalmadıysa (`take_try`) doğru kod için bile Locked verir. 6 karakterlik bir kod TOTP olarak denenir: sır `site::secrets::open` ile açılır ve `right_step`'e verilir; son adım koşullu bir `UPDATE ... WHERE totp_last_step < $2` ile ilerletilir, böylece aynı kodla iki paralel istek ikisi de kazanamaz. 16 karakterlik bir kod (ya da eski bir sürümün verdiği 10 karakterlik) kurtarma kodudur (yalnızca gerçek sır sütunu için, bekleyen için değil): özeti `used_at IS NULL` koşuluyla kullanıldı olarak işaretlenir ve `tell_recovery` adminlere haber verir. Başarı `right_try` çağırır. Başka her şey Wrong'dur; kodu bir yabancı yazdıysa `tell_wrong` sayıma bakar.

#### `new_recovery_codes(database, user_id)`
Eski kodları siler, 10 rastgele 16 karakterlik kod üretir (hex olarak 8 rastgele bayt), her birinin yalnızca SHA-256 özetini saklar ve onları `xxxx-xxxx-xxxx-xxxx` metinleri olarak döndürür (kullanıcının onları gördüğü tek an).

#### `state_of(database, user_id)`
`{enabled, recoveryLeft}`: `totp_secret` değerinin ayarlı olup olmadığı ve kaç kurtarma kodunun kullanılmadığı.

#### `code_of(request)`
Gövdedeki `code` metni, 40 karaktere kesilmiş, veya boş.

#### `refused(result)`
Locked 429 `too_many_tries` verir, diğer durumda 401 `wrong_code`.

#### `login_second(config, request)` — POST /api/auth/login/second
JSON ve metin bir `ticket` gerekir. Tek bir SQL ifadesi, canlı bir bilet (süresi dolmamış, 5 denemenin altında) için `attempts` değerini artırır ve kullanıcı kimliğini döndürür; satır yoksa 410 `code_expired`. Sonra `check`; `known_device` tarayıcıyı tanıyorsa `Who::Admin`, tanımıyorsa `Who::Stranger` olarak. Başarılıysa o bileti ve süresi dolmuş tüm biletleri siler, kullanıcıyı yeniden yükler (yoksa veya yasaklıysa 410) ve `signed_in`. Not: yanlış kodla kullanılmış bir bilet, kod kontrol edilmeden önce bile denemeyi sayar.

#### `admin_state(request)` — GET /api/admin/second-factor
`site::admin_before_second_step(request)` admini verir, yoksa rota 404 cevaplar (admin tarafı gizlidir). `state_of` döndürür. `admin_of` değildir: ikinci adımı olmayan admin kurmak için bu route'lara ulaşabilmelidir, çünkü `admin_of` o admine 404 verir.

#### `admin_start(request)` — POST /api/admin/second-factor/start
Admin değilse 404; 409 `already_enabled`; adminin şifresi yoksa 409 `password_required`; sonra yazılan `password` ile `check_password` (çalınmış bir oturum bunu açabilmemeli). 20 baytlık bir sır üretir, `site::secrets::seal` ile kilitleyip `totp_pending` içine saklar ve düz sırrı `{secret, uri}` olarak döndürür; burada `uri` bir `otpauth://totp/...` bağlantısıdır (etiket kullanıcı adı veya e-posta, yayıncı (issuer) "Ansekai" artı ayarlıysa node adıdır; `escape` lambda'sı harfler, rakamlar ve `-._` dışındaki her şeyi yüzde ile kodlar).

#### `admin_confirm(request)` — POST /api/admin/second-factor/confirm
Bir kodu `totp_pending` ile karşılaştırır. Doğruysa: bekleyeni `totp_secret` içine taşır (SQL içinde, böylece kilitli kalır), `close_access` ile adminin hesabını açan diğer her şeyi bitirir (diğer oturumlar, programlar), kurtarma kodlarını üretir ve durumu artı `recoveryCodes` döndürür. Açıldığına dair bir uyarı gönderir.

#### `admin_change(request, disable)` — kapatma ve kurtarma rotaları
Etkin sırdan doğru bir kod gerekir. `disable` true: sırrı ve bekleyeni temizler, kurtarma kodlarını siler, bir uyarı gönderir, durumu döndürür. False: yeni kurtarma kodları üretir ve onları döndürür.

#### `ansekai::auth::second_factor::required(database, user_id)` (public)
Hesabın bir `totp_secret` değeri varsa true. `login`, `reset_password`, `google_callback` tarafından çağrılır.

#### `ansekai::auth::second_factor::ask(database, admin, password, code, codes)`, `ask_app(database, admin, code)` (public)
Admin tarafı (`site/critical.cpp`) ve bir adminin yeni e-postası için parola ve uygulamanın kodu yeniden. Boş bir alan deneme almadan 401'dir. Yoksa bir şey karşılaştırılmadan önce `users.admin_fails`'ten bir deneme alınır: 15 dakikada 10, sonra `retryAfter` ile 429 `too_many_tries`; onuncu yanlış her admine postayla gider (`tell_admins_of_guesses`). 401 `wrong_password` koda bakılmadan gelir, yani kod harcanmaz; 401 `wrong_code`. Kurtarma kodu yalnız `Codes::AppOrRecovery` ile sayılır. Doğru olan denemesini geri alır.

#### `ansekai::auth::second_factor::ticket_for(database, user, with_password = false)` (public)
Rastgele bir bilet üretir, özetini 5 dakikalık bir bitiş süresi ve kullanıcının `access_epoch` değeriyle saklar, düz bileti tarayıcı için döndürür. Tek başına bir bilet hiçbir şeyi açmaz; yalnızca denemeye izin verir, şifre değiştikten sonra ona da vermez.

#### `ansekai::auth::second_factor::add_routes(router, config)` (public)
POST `/api/auth/login/second`, GET `/api/admin/second-factor`, POST `.../start`, `.../confirm`, `.../disable`, `.../recovery` rotalarını kaydeder. Hepsi Blocking.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kSessionSeconds` | 30 gün | oturum çerezi ömrü |
| `kDeviceDays` / `kDevicesKept` | 180 gün / 10 | tanınan tarayıcılar |
| `kStateSeconds` | 10 dk | Google state çerezi ve jam çerezi |
| `kMinPasswordSize` / `kMaxPasswordSize` | 8 / 128 bayt | şifre uzunluğu |
| `kMaxNameSize` | 80 | görünen isim uzunluğu |
| `kMaxAvatarSize` | 256 KiB | avatar yükleme |
| `kLoginWindow`, `kLoginsFromOne`, `kLoginsFromAll`, `kLoginsFew` | 15 dk, 10, 50, 3 | hesap adı başına yanlış şifre: bir adresten, her yerden ve ondan sonra her adresten |
| `kSignUps`, `kSignUpsOfLine` | saatte 30, 100 | adres başına ve IPv6 hattı başına kayıt |
| `kStepSeconds` | 30 | TOTP adımı |
| `kTicketMinutes`, `kTicketTries` | 5, 5 | ikinci adım bileti |
| `kMaxFails`, `kFailWindowMinutes` | 10, 15 | yanlış ikinci adım kodları |
| `kRecoveryCodes`, `kRecoveryBytes` | 10, 8 | kurtarma kodları, her biri 16 karakter |
| Config `login_enabled`, `secure_cookies`, `public_url`, `google_client_id` | (config'ten) | anahtarlar ve URL'ler |
| Site ayarları `sign_in`, `sign_up`, `pre_registration`, `admin_path`, `role`, `node_name` | (site ayarlarından) | çalışma zamanı anahtarları |

## Dikkat edilmesi gerekenler

- Bir e-postanın hesabı olup olmadığını asla belli etme: kayıt, şifremi unuttum ve e-posta değiştirme, alınmış ve boş adreslere aynı cevabı verir ve şifreyi her iki durumda da özetler. Düzenlerken bunu koru.
- `request_user` bir sorgu çalıştırır; yalnızca `RouteMode::Blocking` rotalarda kullan.
- Her POST işleyicisi `is_json` kontrolü yapmalıdır (CSRF koruması). `change_avatar` aynı sebeple `image/` tür kontrolünü kullanır.
- Deneme, şifre ya da kod kontrol edilmeden önce alınır ve yalnızca doğru olan geri verilir (`right_login`, `right_try`). Şifre kontrol eden yeni bir yer ikisini de yapmalıdır.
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
3. **Giriş hız sınırını değiştir**: `kLoginWindow`, `kLoginsFromOne`, `kLoginsFromAll`, `kLoginsFew` değerlerini düzenle; birlikte nasıl çalıştıkları `limits::Guesses` içindedir.
4. **Başka bir resim türünü destekle**: `picture_type` içine bir imza kontrolü ekle; `avatar` işleyicisi saklanan mime türü her neyse onu döndürür.
5. **Normal kullanıcılar için ikinci adımı zorunlu kıl**: `login` içinde `user->is_admin || user->email.empty()` dalı `second_factor::required` fonksiyonunun sorulduğu yerdir; yalnızca admine ait etkinleştirme rotaları `second_factor.cpp` içindedir (`admin_start` ve diğerleri `site::admin_of` kullanır), bu yüzden admin olmayanlar için etkinleştirme rotaları da gerekir.
