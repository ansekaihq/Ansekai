# backend-auth — bölüm 1: hesaplar, kodlar, kriptografi, deploy anahtarları, Google, planlar

## Bu bölüm ne anlatıyor

Önce kelimeler. **Ansekai**, kendi sunucunuzda barındırabileceğiniz bir oyun backend'idir (arka uç): oyunlar için hesapları, kayıtları, odaları, scriptleri ve benzerlerini saklar. **Tsunagi**, onun altında çalışan io_uring ağ motorudur. **Main**, merkezi Ansekai sunucusudur (hesapların veritabanı ondadır). **Node**, ağa katılan ve yakındaki oyunculara hizmet veren ek bir sunucudur. **Home**, bir oyunun yaşadığı node'dur (ya da main'dir). **Plugin**, oyun sahibinin yüklediği ve sunucuda çalışan bir Luau scriptidir. **Loop**, zamanlayıcıyla çalışan, plugin benzeri bir scripttir. **Room**, canlı bir maçtır. **World**, Unity veya Godot'tan dışa aktarılmış kayıtlı bir sahnedir. **Panel**, geliştiricinin oyunlarını yönettiği web yönetim sitesidir. **Player** (oyuncu), bir oyunun son kullanıcısıdır (paneli kullanan geliştirici olan *account* (hesap) ile aynı şey değildir).

Bu bölüm, `auth` modülünün ilk yarısıdır. Kimlik doğrulamanın "küçük yapı taşlarını" içerir: `User` kaydı ile hesap ve oturum veritabanı fonksiyonları (`accounts`), e-posta tek kullanımlık kodları (`codes`), tüm kriptografi yardımcıları (`crypto`: rastgele token'lar, SHA-256, HMAC, Argon2id parola özeti, Ed25519 imzalama, X25519 anahtar değişimi), CLI gibi araçlar için deploy anahtarları (`deploy_keys`), Google ile giriş (`google`) ve plan tablosu (`plans`).

`routes.hpp` ve `second_factor.hpp` başlıkları da bu parçadadır. Bunların `.cpp` dosyaları bu modülün 2. bölümündedir. Burada yalnızca başlıkların bildirdiklerini anlatıyorum ve göremediğim yerleri işaretliyorum.

## Baştan sona nasıl çalışıyor

Parolayla kayıt (çağıranlar `routes.cpp` içindedir, bölüm 2):

```
browser                         server (auth)                          database / mail
  | POST sign up (email,name,pw)   |
  |------------------------------->| normalize_email
  |                                | hash_password (Argon2id, takes a slot)
  |                                | send_code(kSignUp, ticket{email,name,hash})  -> email_codes row + mail
  |<-------------------------------| ticket (random hex, only its SHA-256 is stored)
  | POST code + ticket             |
  |------------------------------->| check_code -> counts a try, compares hash, DELETEs row
  |                                | create_user_hashed -> users row
  |                                | create_session -> sessions row (token hash only)
  |<-------------------------------| cookie holds the raw token
  | later requests (cookie)        |
  |------------------------------->| session_user(token) -> User
```

Ana fikir: tarayıcıda **ticket** (bilet), posta kutusunda **kod** vardır. Bir adım ancak ikisi birlikte olunca tamamlanır. Sırlar (oturum token'ları, ticket'lar, deploy anahtarları) hiçbir zaman ham halde saklanmaz. Yalnızca SHA-256 özetleri saklanır.

Deploy anahtarı kullanan bir araç:

```
CLI --Authorization: Bearer ansekai_dk_...--> router
     deploy_user(request): is this method+path in kRoutes? which scope? 
       find key by sha256, check game, check scope, check owner not banned
       -> returns the game OWNER as a User (the request then runs as the owner)
```

## Dosyalar

### `include/ansekai/auth/accounts.hpp` — hesap ve oturum API'si

`User`, `GoogleLogin` ve `accounts.cpp` içinde gerçeklenen fonksiyonları bildirir.

#### `struct User`
Her yerde dolaştırılan hesap kaydı. Alanlar: `id` (uuid metni), `email`, `display_name`, `plan` (`solo` gibi plan kimliği), `username` (yalnızca yöneticide vardır), `is_admin`, `hold` (boş, `suspended` ya da `banned`; süresi dolmuş bir hold boş okunur), `hold_until` (ISO 8601 UTC; hold varken boşsa süresiz hold demektir). Değer olarak kopyalanır.

#### `enum class GoogleLogin`
`google_user` sonucu: `Done` ya da `EmailTaken` (e-posta zaten bir parola hesabına ait; birleştirmek o parolanın bu hesaba girmesine izin verirdi, bu yüzden reddedilir).

#### Fonksiyon bildirimleri
`normalize_email`, `clean_label`, `create_user`, `create_user_hashed`, `find_user`, `verify_login`, `create_admin`, `google_user`, `create_session`, `admin_session`, `open_admin`, `lock_admin`, `close_access`, `right_password`, `session_user`, `delete_session`. Her biri aşağıda `accounts.cpp` altında açıklanır.

### `include/ansekai/auth/codes.hpp` — e-posta kodu API'si

#### `namespace codes` sabitleri
`kSignIn = "sign_in"`, `kSignUp = "sign_up"`, `kReset = "reset"`, `kEmail = "email"` (giriş yapmış bir hesabın yeni e-postası). Bunlar bir kodun *amacıdır* (purpose). Bir amacın kodu başka bir amacı asla açmaz.

#### `struct CodeTicket`
Kod bekleyen şey: `email`, `user_id` (kayıt için boştur, çünkü hesap henüz yoktur), `display_name`, `password_hash` (kayıt, kod gelene kadar adı ve önceden özetlenmiş parolayı burada tutar, böylece ham parola hiç saklanmaz), `access_epoch` (kod istendiği andaki hesap numarası, bkz. `close_access`).

#### `enum class CodeCheck`
`Done`, `Wrong` (ticket yeniden deneyebilir), `Gone` (bilinmiyor, süresi dolmuş, kullanılmış ya da çok fazla denenmiş).

#### `struct CodeResult`
`check` (varsayılan `Gone`) ve `ticket` (yalnızca `Done` iken doldurulur).

#### Bildirimler
`send_code`, `send_taken`, `send_nothing`, `check_code`: bkz. `codes.cpp`. Gönderenlerin hepsi bir ticket döndürür, posta gitmediğinde de.

### `include/ansekai/auth/crypto.hpp` — kriptografi API'si

`random_token`, `sha256_hex`, `hmac_sha256_hex`, `same_text`, `hash_password`, `verify_password`, `waste_password_check`, `SigningKeys`, `signing_keys`, `sign`, `verify_signature`, `exchange_keys`, `exchange_secret`, `encrypt_text`, `decrypt_text` bildirimlerini içerir. Tüm ikili değerler küçük harfli hex metni olarak taşınır.

#### `struct SigningKeys`
İki string: `private_key` ve `public_key`, hex. İsim "signing" dese de hem Ed25519 (imzalama) hem X25519 (anahtar değişimi) çiftleri için kullanılır.

### `include/ansekai/auth/deploy_keys.hpp` — deploy anahtarı API'si

`deploy_user(request)` ve `add_deploy_key_routes(router)` bildirimlerini içerir. Yorum dört kapsamı (scope) açıklar: `read` plugin'leri, room şablonlarını, loop'ları ve world'leri listeler ve okur; `write` bunları oluşturur ve kaydeder, bir world yükler; `publish` bir sürümü yayına alır ya da geri alır; `delete` bunları siler.

### `include/ansekai/auth/google.hpp` — Google API'si

#### `struct GoogleProfile`
`id` (Google'ın `sub` değeri), `email`, `name`.
Ayrıca `google_login_url` ve `google_profile` bildirilir.

### `include/ansekai/auth/plans.hpp` — plan tablosu API'si

#### `struct Plan`
`plans` tablosunun bir satırının bellekteki hali. Önce ne olduğu: `id` (küçük harf, rakam ve çizgi, kalıcı), `name` (insanların okuduğu ad), `note_en` ve `note_tr` (fiyatın altındaki birkaç kelime), `cents` (aylık fiyat, yalnızca solo'da 0; bunun üstündeki kullanım ayrıca eklenir), `featured` (sitenin öne çıkardığı plan), `stopped` ve `deleted` (1970'ten beri saniye, olmadıysa boş).

Sonra limitler: `game_limit` (isteğe bağlı, boş = limit yok); `storage_bytes` (hesabın tüm oyunlarının bulut kayıtları: Player Data, Realtime Database, dosyalar ve disk önbelleği); `max_loops` (bir oyunda aynı anda çalışan loop sayısı); `max_tick_rate` (saniyedeki tick sayısı); `loop_budget_ms` (bir oyunun tüm loop'larının bir saniyedeki kod süresi); `included_runs` (ayda ücretsiz plugin çalıştırma sayısı; aşılması oyunu asla durdurmaz); `max_file_size` (tek dosya; bir oyun daha azını isteyebilir); `cache_memory` (bu sunucunun hesap için her zaman tuttuğu bellek içi önbellek; yer olduğu sürece fazlası ödünç verilir); `cache_disk` (disk önbelleği, bulut kayıtlarından sayılır); `max_room_tick_rate` (room'lar 1, 2, 4 ... bu değere kadar tick atar); `max_rooms` (bir oyunun aynı anda açık room sayısı); `room_budget_ms` (bir oyunun bütün room'larının paylaşılan thread'lerden bir saniyede aldığı zaman); `max_room_regions` (bir oyunun room'lar için seçtiği bölge sayısı); `included_cents` (planın ayda karşıladığı kullanım; üstünde yalnızca geliştiricinin aşım limitlerinde izin verdiği kadar); `mail_accounts` (bir oyunun bağladığı kendi mail hesapları; boş = planın limiti yok, `game_mail` 100'de durur); `mail_day` (bizim adreslerimizden günde giden mail, hesabın bütün oyunları için toplam; 0 sadece deneme maili yollar. Admin tek bir hesaba daha fazlasını onaylayabilir, bkz. [backend-game-mail](../backend-game-mail/README.md) içinde `mail_day()`).

#### `kSolo`, `kUnlimited`
Her hesabın başladığı ücretsiz plan ve `"unlimited"` metni. Kendi sunucusunun sahibi herkese sınırsız planı verebilir (Ansekai açık kaynaktır). Bu plan derlemenin parçasıdır, tabloda satırı yoktur.

Fonksiyonlar aşağıda, [`src/auth/plans.cpp`](#srcauthplanscpp--plan-tablosu) altında.

### `include/ansekai/auth/plan_store.hpp` — plan tablosunun değişiklikleri

Plan yapmak, değiştirmek, satışını durdurmak ve silmek, bir de bir sunucunun diğerine bir plan hakkında söylediği. Bkz. [`src/auth/plan_store.cpp`](#srcauthplan_storecpp--plan-tablosunun-değişiklikleri).

### `include/ansekai/auth/routes.hpp` — oturum route'ları API'si (gerçekleme 2. bölümde)

Bildirimler: `is_json(request)` (içerik türü JSON ise true; başka bir sitenin formu tarayıcı ön kontrolü olmadan bu türü gönderemez, bu bir CSRF savunmasıdır); `request_user(request)` (oturum cookie'sinin kullanıcısı; sorgu çalıştırır, bu yüzden Blocking route gerekir); `refuse_held(request)` (askıya alınmış (suspended) bir hesap bakabilir ama değiştiremez; boş sonuç devam et demektir); `signed_in(config, user, status, proven = false)` (kullanıcıyla yanıt verir ve cookie'de oturum başlatır); `check_password(request, user_id, typed)` (bir hesabın giriş şeklini değiştiren adım parolayı yeniden ister; boş sonuç doğru ya da hesabın parolası yok demektir; tahminler girişler gibi sayılır); `known_device(request, name)` (bu tarayıcı hesaba daha önce giriş yapmış mı; hesap e-postasıyla, adminin adıyla ya da kimliğiyle sorulur; cookie'yi yalnızca `/api/auth` altındaki yollar alır); `add_routes(router, config)` (`/api/auth` route'larını ekler; config router'dan uzun yaşamalıdır). `deploy_keys.cpp` (`request_user`, `is_json`) ve diğerleri tarafından kullanılır. (belirsiz: tam davranışlar, kod `routes.cpp` içinde, bölüm 2.)

### `include/ansekai/auth/second_factor.hpp` — yönetici ikinci adım API'si (gerçekleme 2. bölümde)

Namespace `ansekai::auth::second_factor`. `required(db, user_id)`: hesap ikinci adımla mı giriş yapıyor. `ticket_for(db, user, with_password = false)`: ilk adım doğru olduktan sonra, tarayıcının ikinci adıma kadar tuttuğu bir ticket ve o adımın parola olup olmadığı. `ask(db, admin, password, code, codes)` ve `ask_app(db, admin, code)`: giriş yapmış bir admin kendini yeniden kanıtlar, boş doğru demektir. `add_routes(router, config)`: `/api/auth/login/second` ve yönetici ayarları. Yorum, bunun bir TOTP kodu (RFC 6238) ya da on kurtarma kodundan biri olduğunu ve posta sunucusu gerektirmediğini söyler; böylece bozuk bir posta sunucusu, onu düzelten kişiyi dışarıda bırakamaz.

### `src/auth/accounts.cpp` — Postgres'te hesaplar ve oturumlar

Tüm fonksiyonlar bir `Database &` alır (bir bağlantı, iş parçacığı başına bir tane). Satırlar isteğe bağlı string dizileri olarak gelir; `*row[i]` metindir.

#### Sabitler ve makro
- `kMaxEmailSize = 254`: kabul edilen en uzun e-posta.
- `kTokenSize = 32`: bir oturum token'ının bayt sayısı (64 hex karakter).
- `kSessionLifetime = "30 days"`: bir Postgres aralığı (interval).
- `ANSEKAI_HOLD(prefix)`: iki SQL sütununa açılan bir makro: `status` `active` değilse ve süresi dolmamışsa kendisi (yoksa `''`), ve `status_until` ISO UTC string olarak (yoksa `''`). `prefix`, `""` ya da `"u."` gibi bir tablo takma adıdır. `User`'ın `hold` ve `hold_until` alanlarını üretir.

#### `user_from(row)` (özel)
Sabit sırada 8 sütunlu bir satırdan `User` oluşturur (id, email, display_name, plan, username, is_admin, hold, hold_until). Metin `"t"` ise (Postgres boolean) `is_admin` true olur. Buradaki her sorgu sütunları bu sırayla seçmelidir.

#### `normalize_email(email)`
Bir e-postayı küçük harfe çevirir ve makullüğünü kontrol eder. Şu durumlarda boş döner: boş, 254'ten uzun, `@` yok, `@` en başta, `@` sonrasında `.` yok, `.` ile bitiyor ya da boşluk/kontrol karakteri içeriyor. Aksi halde küçük harfli kopya. Bilerek tam bir e-posta doğrulayıcı değildir. Çağıranlar: `routes.cpp`, `players/routes.cpp`, `site/site.cpp`. Örnek: `" A@b.com"` başarısız olur (boşluk), `"A@B.com"` sonucu `"a@b.com"` olur.

#### `clean_label(label)`
Birinin geldiği bağlantıdaki kısa ad (`?from=news`). En çok 32 karakterse ve yalnızca a'dan z'ye harfler, rakamlar ve eksi işaretinden oluşuyorsa onu geri verir, yoksa boş metin. Herkes bir tane yazabilir; bu yüzden başka ne olursa olsun hata değildir ve hiçbir yerde saklanmaz. Çağıranlar: `register_user`, `google_start`, `create_user_hashed`, `google_user`, `pre_registrations.cpp`.

#### `create_user(...)`
Parolayı özetler (`hash_password`, oyun verilmeden, yani bir panel slotu alır) ve `create_user_hashed` çağırır. Kodun hiçbir yerinde çağıranı yoktur (grep ile kontrol edildi), yani bugün kullanılmıyor; kayıtlar `create_user_hashed` üzerinden gider.

#### `create_user_hashed(...)`
`users` tablosuna INSERT yapar ve yeni satırı döndürür. Benzersizlik ihlali (e-posta alınmış) `nullopt` döndürür; diğer veritabanı hataları yeniden fırlatılır. Çağıran: bir kayıt kodu kabul edildikten sonra `routes.cpp`.

#### `verify_login(database, name, password)`
`email = name OR username = name` ile arar. Satır yoksa ya da satırda parola özeti yoksa (yalnızca Google hesabı), süre hesabın var olup olmadığını belli etmesin diye `waste_password_check` çalıştırır, sonra boş döner. Parola yanlışsa boş. Aksi halde `User`. Not: e-posta burada normalize edilmez, çağıran yapmalıdır. Çağıran: `routes.cpp`. Bilerek yavaştır (Argon2id).

#### `find_user(database, user_id)`
`db::id` üzerinden kimlikle SELECT; kimlik olmayan bir metin kimse değildir. Yoksa boş döner. Çağıranlar: `routes.cpp`, `second_factor.cpp`, `oauth.cpp`, `deploy_keys.cpp`.

#### `create_admin(database, username, password)`
Yöneticiyi ekler: `display_name` = username, `is_admin` true, plan `live`. Kullanıcı adı alınmışsa boş döner. Dönen `User`'ın e-postası ve hold'u boştur. Çağıran: `site/site.cpp` (kurulum sihirbazı).

#### `google_user(database, google_id, email, display_name, user)`
`identities` tablosunda (sağlayıcı `google`) bağlı kullanıcıyı bulur. Bulursa `user`'ı doldurur ve `Done` döndürür. Bulamazsa bir `db::Transaction` açar (çağıranın açık bir transaction'ı varsa onun parçası olur), parolasız bir `users` satırı ve bir `identities` satırı ekler ve commit eder. Herhangi bir `DatabaseError` bunu geri alır; benzersizlik ihlali `EmailTaken` döndürür; diğer hatalar yeniden fırlatılır. Çıktı `user` referansı üzerinden gider. Çağıranlar: `routes.cpp`, `site/pre_registrations.cpp`. Uç durum: hesaptaki hold `user.hold` içinde kalır, karar çağırana aittir.

#### `right_password(database, user_id, password)`
Hesabın parolası mı; parolası olmayan için false.

#### `admin_session(database, token)`, `open_admin(database, token)`, `lock_admin(database, token)`
Bir oturumun admin tarafındaki yeri: `sessions.admin_until`'e kadar `open`, parola ve ikinci adımla bir girişten sonra 10 dakika `ready` (`admin_ready_at`). `open_admin` onu `kAdminHours` (8) saatliğine açar, `lock_admin` ikisini de alır.

#### `create_session(database, user, proven = false)` -> `optional<string>`
Proven, bir adminin `admin_ready_at`'ini koyar ve e-postası olmayanın admin tarafını açar: soracak bir posta kutusu yoktur.

Rastgele bir token üretir, yalnızca `sha256_hex(token)` değerini `now() + 30 days` bitiş süresiyle saklar, ham token'ı döndürür (yalnızca cookie'ye gider). Satır yalnızca `users.access_epoch` hâlâ verilen `user` içindeki değerse, hesabın satırını tutan tek bir ifadede (`FOR SHARE`) oluşur. Parola kontrolü saniyenin onda birini alır ve bu arada yeni bir parola gelebilir: o zaman hiçbir şey oluşmaz ve sonuç boştur. Players modülünün oyuncular için aynı adlı kendi fonksiyonu vardır.

#### `close_access(database, user_id, keep = {})`
Bir hesabı açan her şeyi bitirir: `users.access_epoch` değerini artırır, oturumlarını (token'ı `keep` olan dışında), bekleyen e-posta kodlarını, ikinci adım ticket'larını ve `oauth::end_all` ile programların token ve kodlarını siler. `reset_password`, `change_email_code` ve `admin_confirm` onu hesabı değiştiren transaction içinde çağırır. İşi eksiksiz yapan bu numaradır: bir an sonra yazılan oturum, kod ya da ticket hâlâ eski numarayı taşır ve hiçbir şey açmaz. Önce hesabın satırı, sonra diğer her şey tutulur; böylece bunlardan ikisi birbirini hiç beklemez.

#### `session_user(database, token)`
`sessions` ile `users` tablolarını token özetine göre ve süresi dolmamış olanları birleştirir. Satır yoksa ya da hesap `banned` ise boş döner (banned, her yerde oturumu kapatmak demektir). Askıya alınmış (suspended) hesap yine de bir `User` alır. Çağıran: `routes.cpp` (`request_user`, yalnızca istekte oturum cookie'si varsa).

#### `delete_session(database, token)`
Özete göre DELETE. Çıkış yapma.

### `src/auth/codes.cpp` — tek kullanımlık e-posta kodları

Tablo `email_codes`: `ticket_hash`, `purpose`, `email`, `user_id`, `display_name`, `password_hash`, `code_hash`, `mailed` (bu satır posta gönderdi mi), `expires_at`, `attempts`, `created_at`, `access_epoch`.

#### Sabitler
`kTicketSize = 32` bayt; `kLifeMinutes = 10`; `kMaxTries = 5` (ticket ölmeden önce yanlış kod sayısı); `kMaxCodes = 5` (bir kod yaşarken bir e-postaya aynı amaçtan giden posta sayısı); `kMaxTickets = 1000` (bir e-postanın bir amaç için aynı anda sahip olabileceği postasız ticket sayısı); `kLetters` (birbirine benzeyenler olmadan 32 büyük harf ve rakam: `0`, `1`, `I`, `O` yok); `kCodeLetters = 8`.

#### `new_code()`, `shown_code(code)`
Sekiz karakter: 5 rastgele bayt (40 bit) alır ve her 5 bit için `kLetters` içinden bir karakter seçer; yani her kodun gelme ihtimali aynıdır.

#### `code_hash(purpose, email, code)` (özel)
`sha256(purpose + ":" + email + ":" + code)`. Kodu e-postasına ve amacına bağlar; aynı harfler başka bir e-posta ya da başka bir adım için farklı özetlenir.

#### `letters_of(code)`
Harfleri büyütür ve yalnızca `kLetters` içindekileri tutar; böylece `"K7QM 4TXP"`, küçük harf ve araya konan boşluk ya da tire çalışır.

#### `room_for_mail(database, purpose, email)` (özel)
Önce süresi dolan satırları siler (her çağrıda temizlik), sonra bu e-posta ve amacın postasız satırlarından en yeni `kMaxTickets` tanesinin dışında kalan eskileri. Ardından posta göndermiş canlı satırları (`mailed`) sayar. 5'ten azsa true. Her amaç ayrı sayılır; bir adres için sıfırlama istemek onun giriş postalarını tüketmez.

#### `template_of(purpose)` (özel)
Bir amacı posta şablonuna eşler: `kSignUp` için `kSignUpCode`, `kEmail` için `kEmailCode`, `kReset` için `kResetCode`, diğer her şey için `kSignInCode`.

#### `send_code(database, purpose, ticket)`
Her zaman bir ticket token'ı (tarayıcının tuttuğu hex) döndürür. `room_for_mail`'e sorar ve 10 dakikada sona eren bir satır ekler (yalnızca özetler: ticket özeti ve kod özeti; `user_id` `NULLIF(...,'')::uuid` ile). Yer varsa `mailed` true olur: `mail::enabled()` false ise kodu `std::cerr`'e yazar (sunucu sahibi bunu logda okur), sonra şablon ile `name`, `code` (`"K7QM 4TXP"` olarak) ve `minutes` değerleriyle `mail::send` çağrılır. Yer yoksa `mailed` false olur, satır kod tutmaz ve hiçbir şey gitmez: ticket, gelen kutusundaki en yeni postanın koduyla açılır (bkz. `check_code`). Böylece tekrar tekrar isteyen biri hesabın sahibinin yolunu kapatmaz, gelen kutusu da dolmaz. Çağıranlar: `routes.cpp` (5 yer), `site/site.cpp`. Yan etkiler: veritabanı yazmaları, e-posta.

#### `send_taken(database, purpose, email)`
Biri zaten hesabı olan bir e-postayla kayıt olduğunda. Bunu belli etmemek için çağıran, sanki kod gönderilmiş gibi aynı şekilde yanıt verir. Bu fonksiyon e-postanın posta sayısına giren ama kod özeti rastgele olan (hiçbir kod açamaz) bir satır ekler ve `room_for_mail` izin verirse sahibine haber veren `kAccountExists` şablonunu postalar. Her zaman bir ticket token'ı döndürür.

#### `check_code(database, purpose, ticket, code)`
Boş ticket `Gone` döndürür (varsayılan). Sonra tek bir UPDATE, ticket özeti ve amaç eşleşen, süresi dolmamış ve `attempts < 5` olan satırda `attempts` değerini 1 artırır ve e-postayı döndürür. Bir hesabın ticket'ı ayrıca hesabın şimdiki `access_epoch` değerini taşımalıdır: yeni bir parola ya da e-postadan sonra eskileri `Gone` olur, hesabın bıraktığı bir adrese giden de. Sayımı aynı ifadede yapmak, paralel tahminlerin her birinin bir deneme harcaması demektir. Satır yoksa: `Gone`. Ardından `letters_of(code)` amaç ve bu e-postayla özetlenir ve o e-posta ile amacın posta göndermiş her canlı satırının koduyla, ilk eşleşmede durmadan, sabit zamanda (`same_text`) karşılaştırılır: bu adım için gelen kutusunda bekleyen her kod doğrudur, kişi hangi postayı açmış olursa olsun. Eşleşme yoksa `Wrong`. Eşleşme, ticket'ın satırını verisini `RETURNING` ile döndürerek DELETE eder ve kodu tutan satırın `code_hash` değerini boşaltır; böylece kod başka bir ticket'ı da açmaz. Silme hiçbir şey döndürmediyse (paralel bir istek kazandı) sonuç `Gone`; aksi halde ticket ile `Done`. Yani bir kod tam olarak bir kez çalışır. Not: `loops.cpp` içinde ilgisiz, özel bir `check_code` fonksiyonu vardır; karıştırmayın.

#### `send_nothing(database, purpose, email)`
Hesabı olup olmadığını ya da şu an kod alamayacağını öğrenmemesi gereken bir e-posta için. `send_code`'un işini postasız yapar: `room_for_mail` ve boş `code_hash` ile `mailed = false` olan bir satır. Hiçbir kodun açmadığı bir ticket döndürür. Yanlış bir kod gerçek bir ticket'taki gibi beş kez `Wrong`, sonra `Gone` alır.

### `src/auth/crypto.cpp` — OpenSSL yardımcıları

OpenSSL 3 kullanır (EVP, KDF, RAND).

#### Sabitler
`kMemoryKib = 64*1024` (Argon2 belleği 64 MiB), `kIterations = 3`, `kLanes = 1`, `kSaltSize = 16`, `kHashSize = 32`, `kHashWait = 1 s` (bir özetin meşgul cevabı vermeden önce slot için bekleme süresi). Anonim namespace içinde: `kEdKeySize = 32`, `kEdSignatureSize = 64`.

#### `to_hex(data, size)` (özel)
Baytları küçük harfli hex'e çevirir.

#### `from_hex(text)` isteğe bağlı string döndürür (özel)
Hex'i bir `std::string` içinde bayta çevirir. Tek uzunluk ya da hatalı hane `nullopt` verir. Not: taban 16 ile `std::from_chars` yalnızca hex hanelerini kabul eder (işaret ya da `0x` yok), ve iki karakterlik pencere kontrolü tam 2 karakter kullanıldığından emin olur.

#### `from_hex(text, bytes)` (özel aşırı yükleme)
Aynısı bir `vector<unsigned char>` içine, bool döndürür.

#### `hash_slots()` (özel)
`clamp(hardware_concurrency / 2, 1, 4)`. Aynı anda kaç Argon2 özetinin çalışabileceği. Neden: her biri 64 MiB ve bir çekirdek alır, bu yüzden bir giriş seli sunucuyu aç bırakmamalıdır.

#### `class PlayerSlots` (özel)
Oyunların paylaştığı oyuncu özetleri için adil bir slot havuzu. Üyeler: mutex, condition variable, `held_` (oyun başına slot), `waiting_` (bekleyen oyunlar), `used_`, `slots_`, `share_ = max(1, slots/2)`.
- `take(game)`: `used_ < slots_` ve (oyun `share_`'den az tutuyor ya da başka oyun beklemiyor) olana kadar `kHashWait` süresince bekler. Alırsa true döndürür ve slotu sayar; her zaman diğerlerini uyandırır. Kimse beklemiyorken bir oyun hepsini alabilir, ama başka bir oyun beklerken yarıyla sınırlanır.
- `give(game)`: bırakır ve bekleyenleri uyandırır.
- `held`, `others_wait`: özel yardımcılar.

#### `class HashSlot` (özel, RAII)
Yapıcı bir slot alır: boş `game` **panel** semaforunu (`max(1, hash_slots/2)` slot) kullanır, boş olmayan oyun `PlayerSlots` kullanır. Bir saniyede hiç slot bulamazsa `ansekai::http::Busy("no room for a password hash")` fırlatır (HTTP katmanı bunu meşgul yanıtına çevirir). Yıkıcı onu geri verir. Kopyalama silinmiştir. `panel()` ve `players()` fonksiyon-yerel static'lerdir.

#### `argon2(password, salt, memory, iterations, lanes, size, game)` (özel)
Önce bir `HashSlot` alır, sonra 1 iş parçacığıyla OpenSSL `ARGON2ID` KDF çalıştırır. Hata olursa `std::runtime_error("argon2 failed")` fırlatır. Ham özeti döndürür.

#### `random_token(bytes)`
`RAND_bytes` sonra hex (uzunluk `2*bytes`). Rastgelelik yoksa `runtime_error` fırlatır. Oturum token'ları, ticket'lar ve sırlar için temel araç. Çok sayıda çağıranı var (oauth, network, peers, mail, leases, link...).

#### `sha256_hex(text)`
64 hex karakter olarak SHA-256. Hata olursa fırlatır.

#### `hmac_sha256_hex(key, text)`
`EVP_Q_mac` ile HMAC-SHA256. Ağ üyeleri çağrıları bununla imzalar (çağıranlar: `peers.cpp`, `rooms/network.cpp`, `worlds/routes.cpp`, `billing/paddle.cpp`, `operations.cpp`).

#### `same_text(first, second)`
Uzunluklar eşit ve `CRYPTO_memcmp` eşitse true. İçerik açısından sabit zamanlıdır. Uzunluk farkı erken döner (uzunluk burada sır değildir).

#### `hash_password(password, game)`
Rastgele tuz, Argon2id, `argon2id$<memKiB>$<iter>$<lanes>$<saltHex>$<hashHex>` döndürür. Parametreler saklanır, böylece eski özetler bozulmadan sonra yükseltilebilir. `game` slot havuzunu seçer (yukarıya bakın). `http::Busy` fırlatabilir.

#### `verify_password(password, hash, game)`
Beş `$` parçasını ayrıştırır; yanlış biçim ya da hex olmayan değer false döndürür. `memory`, `iterations`, `lanes` değerlerini özetten `std::stoul` ile okur (bozuk sayılarda fırlatabilir; (belirsiz: çağıranlar yalnızca saklanan özetlere güveniyor)). Hesaplar ve `CRYPTO_memcmp` ile karşılaştırır. `http::Busy` fırlatabilir.

#### `waste_password_check(password, game)`
Statik bir yer tutucu özet kullanır (ilk çağrıda, bir panel slotuyla bir kez hesaplanır) ve gerçek bir kontrolle aynı süreyi harcamak için ona karşı doğrular. Olmayan bir hesabın girişinin, var olan bir hesabınki kadar sürmesi için kullanılır. Çağıranlar: `verify_login` ve `players/players.cpp` (oyun kimliğiyle).

#### `signing_keys()`
Yeni Ed25519 çifti, 32 baytlık ham anahtarların hex'i. Hata olursa fırlatır. Çağıran: `network.cpp` (bir üyenin kimliği).

#### `sign(private_key, data)`
128 hex karakter olarak Ed25519 imzası. Anahtar kötüyse `runtime_error("signing failed")` fırlatır.

#### `verify_signature(public_key, data, signature)`
Hatalı hex, yanlış boyutlar (32 / 64) ya da kötü imza için false. Kötü girdi için asla fırlatmaz.

#### `exchange_keys()`
Yeni X25519 çifti, hex. Üyeler arasında tek bir bağlantı için kullanılır ve sonra atılır (peers.cpp).

#### `exchange_secret(private_key, public_key)`
Paylaşılan 32 baytlık sırrı hex olarak türetir. Anahtarlardan biri geçerli 32 baytlık hex değilse ya da OpenSSL reddederse (tamamı sıfır ya da küçük grup genel anahtarı) `""` döndürür. İki taraf da aynı sırrı alır.

#### `encrypt_text(key, text)`
Metni AES-256-GCM ile kilitler. `key` 64 hex harftir (32 bayt), yoksa fırlatır. Nonce 12 rastgele bayttır; cevap önce nonce, sonra kilitli baytlar ve etiket olan hex metindir. Aynı metin her seferinde farklı cevap verir. `site/secrets.cpp`, `site_settings` sırları, `network_members.secret` ve admin doğrulayıcı sırları için kullanır.

#### `decrypt_text(key, locked)`
`encrypt_text`'in yaptığını açar ve `std::optional<std::string>` döndürür. Anahtar yanlışsa, metin değiştiyse, metin çok kısaysa veya hex değilse hiçbir şey dönmez (etiket kontrol edilir).

### `src/auth/deploy_keys.cpp` — araçlar için anahtarlar

Bir deploy anahtarı `ansekai_dk_` artı 48 hex karakter görünümündedir. Tablo `deploy_keys`: `id`, `game_id`, `name`, `prefix`, `key_hash`, `scopes` (metin dizisi), `created_at`, `last_used_at`. Yalnızca özet saklanır.

#### Sabitler
`kPrefix = "ansekai_dk_"`, `kSecretBytes = 24`, `kShownSize = prefix + 6` (panelin gösterdiği baş kısım), `kMaxNameSize = 60`, `kMaxKeys = 20` (oyun başına), `kScopes = {read, write, publish, delete}`.

#### `struct Route` ve `kRoutes` (özel)
Bir anahtarın yapabileceği 26 isteğin izin listesi: method, path, scope. read: GET `/api/game/plugins`, `/plugin`, `/loops`, `/loop`, `/rooms`, `/rooms/cheats`, `/room-template`, `/worlds`, `/world`. write: POST plugins/create, plugins/save, loops/create, loops/save, rooms/templates/create, rooms/templates/save ve `/api/worlds/ticket`. publish: plugin'lerin, loop'ların, room şablonlarının publish ve rollback'i. delete: plugin'ler, loop'lar, room şablonları, world'ler. Diğer her şey (billing, ayarlar...) giriş yapmış bir sahip gerektirir. Bu güvenlik sınırıdır: yeni bir route, buraya eklenene kadar anahtarlarla erişilemez.

#### `text_field(body, name)`
Bir JSON nesnesinin string alanı ya da `""`.

#### `bearer(request)`
`Authorization: Bearer <key>` okur; anahtarı yalnızca `ansekai_dk_` ile başlıyorsa döndürür, yoksa `""`. (Yani OAuth ya da diğer bearer token'ları burada yok sayılır.)

#### `scopes_of(text)`
`{read,write}` gibi bir Postgres dizi metnini vektöre ayrıştırır. Virgüllerden böler, tırnak işlemez (scope'lar sabit kelimelerdir).

#### `read_scopes(body)`
JSON'dan `scopes` alır: bilinen string'lerden oluşan bir dizi olmalıdır; bilinmeyen ya da string olmayan değer `nullopt` verir; hiç yoksa `nullopt`. Tekrarsız olarak `kScopes` sabit sırasıyla döndürür.

#### `array_text(scopes)`
Tekrar `{a,b}` metnine çevirir.

#### `key_json(row)` ve `ANSEKAI_KEY_COLUMNS`
Bir anahtarın JSON'u: `id`, `name`, `prefix`, `scopes`, `createdAt`, `lastUsedAt` (hiç kullanılmadıysa null). Makro SELECT sütunlarını bu sırayla listeler, zamanlar UTC ISO.

#### `owned_game(request, game_id, owner)` (özel)
Giriş yapmış bir kullanıcı (`request_user`, yani bir deploy anahtarı kendisi anahtar yönetemez), bir uuid oyun kimliği ve o kullanıcı için `games::find_game` gerektirir. `owner`'ı ayarlar. Kimliği ya da boş döndürür.

#### `tell(database, owner, game, action, name, scopes)`
Oyun adını okur ve sahibine bir `kSecurityChanged` postası gönderir (değişiklik `deploy_key`, eylem `created`/`scopes`/`deleted`).

#### `list_keys(request)`
GET `/api/deploy-keys?gameId=`. Sahip değilse 404 `game_not_found`. `{keys:[...]}` döndürür, oluşturma sırasına göre.

#### `create_key(request)`
POST gövdesi `{gameId, name, scopes}`. 400 `invalid_request` (JSON değil), 404 `game_not_found`, 400 `invalid_name` (boş ya da 60'tan uzun), 400 `invalid_scopes`, 403 `too_many_keys` (20). `db::line_up("deploy_keys:" + game)` sonrasında tek bir transaction içinde sayar ve yeni sırrın özetini INSERT eder, böylece limit çok istek aynı anda geldiğinde de tutar. Sahibine posta atar, 201 `{key, secret}` döndürür. Sırrın sunucudan çıktığı tek an budur.

#### `change_scopes(request)`
POST `{gameId, keyId, scopes}`. 400 `invalid_request` (JSON değil), 404 `key_not_found` (oyun çağıranın değilse ya da `keyId` uuid değilse de bu döner), 400 `invalid_scopes`. Anahtar ve oyun kimliğiyle sınırlı UPDATE, sahibine posta, `{key}` döndürür.

#### `delete_key(request)`
POST `{gameId, keyId}`. JSON olmayan gövde için 400 `invalid_request`; oyun çağıranın değilse, `keyId` uuid değilse ya da hiçbir satır eşleşmediyse 404 `key_not_found`. DELETE ... RETURNING; posta atar; `{}` döndürür.

#### `whoami(request)`
GET `/api/deploy/whoami`. Bir aracın anahtarını kontrol etmesi için: silinmemiş bir oyunun anahtarı için `{gameId, game, key, scopes}` döndürür (`game` oyun adı, `key` anahtara verilen addır), aksi halde 401 `invalid_deploy_key`.

#### `deploy_user(request)`
Bir node üzerinde hiçbir şey döndürmez (anahtarlar main'de yaşar). Bearer'ı, eşleşen `kRoutes` girdisini (method ve path) ve `network::homes::request_game(request)` ile oyunu bulur (uuid olmalı). Anahtarı özet ve silinmemiş oyun için arar; scope'un anahtarda olduğunu kontrol eder; sahibi `find_user` ile yükler ve banned bir sahibi reddeder. `last_used_at` değerini en fazla dakikada bir günceller. Sahibi `User` olarak döndürür, böylece route'un geri kalanı sahibi görür. Çağıran: `routes.cpp` içindeki `request_user`: önce oturum cookie'sini dener; cookie yoksa OAuth'u (`oauth_user`), sonra `deploy_user`'ı dener.

#### `add_deploy_key_routes(router)`
Beş Blocking route kaydeder: GET `/api/deploy-keys`, POST `/api/deploy-keys/create`, `/scopes`, `/delete`, GET `/api/deploy/whoami`. `main.cpp` içinden çağrılır.

### `src/auth/google.cpp` — Google OAuth ile giriş

libcurl ve OpenSSL base64 çözmeyi kullanır.

#### Sabitler
`kAuthorizeUrl = "https://accounts.google.com/o/oauth2/v2/auth"`, `kTimeoutSeconds = 10`.

#### `escape(text)` (özel)
`curl_easy_escape` ile URL kaçışı.

#### `redirect_uri(config)` (özel)
`config.public_url + "/api/auth/google/callback"`.

#### `collect(...)` (özel)
Bir string'e ekleme yapan curl write callback'i.

#### `post_form(url, form)` (özel)
10 saniye zaman aşımıyla, sinyal kullanmadan bir form POST eder. Gövdeyi yalnızca HTTP 200 için döndürür; aksi halde `cerr`'e loglar ve `nullopt` döndürür. Bloklayan bir ağ çağrısıdır, bu yüzden yalnızca blocking route'ta çağrılmalıdır.

#### `jwt_claims(token)` (özel)
Bir JWT'nin orta kısmını alır, base64url'ü base64'e çevirir, dolgu ekler, `EVP_DecodeBlock` ile çözer, dolgu sayısını çıkarır, JSON'u istisnasız ayrıştırır. Biçim hatalarında `nullopt`. İmzayı kontrol etmez.

#### `google_login_url(config, state)`
Google onay URL'sini oluşturur: client id, redirect uri, `response_type=code`, scope `openid email profile`, `state` (çağıranın tuttuğu CSRF karşıtı değer) ve `prompt=select_account`.

#### `google_profile(config, code)`
Kodu `config.google_token_url` adresinde bir `id_token` ile takas eder. `iss` Google mı, `aud` bizim client id'mize eşit mi, `exp` gelecekte mi, `email_verified` true mu, `sub` ve `email` boş değil mi diye kontrol eder. Profili ya da boş döndürür.

### `src/auth/plans.cpp` — plan tablosu

Planlar `plans` tablosunda yaşar (migration `211_plans.sql`). Bu dosya silinenler dahil bütün satırların bir kopyasını bellekte tutar, önce fiyata sonra id'ye göre sıralı. Bakan biri kısa bir kilit altında bir `shared_ptr` alır, bir değişiklik yerine başka bir liste koyar.

#### `plans_of_the_build()`
Veritabanı okunana kadar bellekteki planlar, migration'ın yazdığı üç planın aynısı. Birim testleri bunlarla çalışır.
- `solo`: 1 oyun, 1 GB depolama, 1 loop, tick 5, loop bütçesi 50 ms, 1M çalıştırma, 50 MB dosya, 1 MB önbellek belleği, 50 MB disk önbelleği, $0, room tick 8, 5 room, 500 ms room bütçesi, 1 bölge, 200 cent dahil, oyun başına 1 mail hesabı, bizim adreslerimizden deneme dışında mail yok.
- `studio`: 5 oyun, 50 GB, 5 loop, tick 20, 200 ms, 10M çalıştırma, 1 GB dosya, 32 MB önbellek belleği, 500 MB disk önbelleği, $49, room tick 32, 100 room, 2000 ms room bütçesi, 3 bölge, 2000 cent, 5 mail hesabı, bizim adreslerimizden günde 1000 mail.
- `live`: sınırsız oyun, 500 GB, 20 loop, tick 60, 1000 ms, 100M çalıştırma, 5 GB dosya, 256 MB önbellek belleği, 5 GB disk önbelleği, $299, room tick 128, 1000 room, 4000 ms room bütçesi, 10 bölge, 7500 cent, mail hesabı limiti yok, bizim adreslerimizden günde 10000 mail.

#### `unlimited_plan()`
Yalnızca taşmayı önleyen büyük sayılar: oyun limiti yok, depolama 10^6 GB, 100 loop, tick 60, 1000 ms loop bütçesi, 10^6 milyon çalıştırma, 50 GB dosya, 256 MB önbellek belleği, 1000 GB disk önbelleği, $0, room tick 128, 10000 room, 4000 ms room bütçesi, 100 bölge, 0 cent, mail hesabı limiti yok, bizim adreslerimizden günde 10000 mail (gerçek bir sayı: hepsi Amazon'daki tek bir hesaptan gider).

#### `find_plan(id)`
Bir hesabın bu planla sahip olduğu limitler. Herkes sınırsızken ve `"unlimited"` id'si için bu, sınırsız plandır (bir node `unlimited` değerini hesabın planı olarak duyar). Aksi halde satır, silinmiş bir planınki de; bilinmeyen id için `nullopt`.

#### `plan_or_free(id)`
Her durumda limite ihtiyacı olan yerler için aynısı. Kimsenin bilmediği bir id solo'nun limitlerini ve log'da bir satır verir, asla tanımsız davranış olmaz.

#### `plan_row(id)`, `all_plans()`, `living_plans()`, `sold_plans()`
Tablonun olduğu hali, herkes sınırsızken de: fiyatlar, adlar ve adminin yaptıkları için. Bütün satırlar, silinmemiş olanlar ve bir hesabın kendi alabildikleri (solo her zaman onlardan biridir).

#### `plan_label(id)`
Maillerdeki ve faturalardaki ad. Bilinmeyen bir id olduğu gibi kalır, id'den ad üretilmez.

#### `plan_rank(id)`
Önce fiyat, sonra id: iki plandan hangisinin daha iyi olduğunu söyler. Satırı olmayan bir id her planın altındadır.

#### `choosable_plan(id)`, `sellable_plan(id)`, `paid_plan(id)`, `part_of_the_build(id)`
Admin verebilir mi (silinmemiş her plan); bir hesap kendi alabilir ya da isteyebilir mi (solo ve satılanlar); ücretli mi; her sunucuda olan üç plandan biri mi.

#### `plan_json(plan)`, `plans_json(plans)`, `budgets_json(plan)`
Bir planın her sayfanın ve her sunucunun okuduğu hali: `{id, name, note: {en, tr}, cents, featured, sold, limits: {...}}`, null limit yok demektir. Bütçeler `{loopMs, roomMs}` ayrı gider, onları yalnızca admin ve diğer sunucular okur.

#### `check_limits(limits, budgets, plan)`
Bu JSON'u bir plana okur ve eksik ya da aralığının dışındaki ilk alanın adını verir, hepsi iyiyse boş. Bir planın ne verebileceğini bilen tek yer burasıdır: adminin yazdığını da bir sunucunun main'den duyduğunu da denetler. Kredi ve plugin çalıştırmaları hiçbir zaman solo'nunkilerin altında olmaz, dosyalar ve diskteki önbellek hiçbir zaman bulut kayıtlarından büyük olmaz. Tabloda aynı aralıklar CHECK olarak durur, yalnızca kredi ve çalıştırmalar orada 0'dan başlar.

#### `read_plans(database, hold)`, `load_plans(database)`, `set_plans(plans)`
`read_plans` tabloyu veritabanındaki haliyle verir. `hold` ile satırları çağıranın transaction'ı bitene kadar tutulur: o sırada kimse bir planı değiştirmez ya da vermez. `load_plans` onu belleğe koyar: başlangıçta migration'lardan hemen sonra ve her değişiklikten sonra. Sırayla çalışır, böylece bir değişiklikten önceki bakış sonrakinin yerine geçmez. `set_plans` işin son kısmını yapar, veritabanı olmayan testler onu çağırır.

#### `set_everyone_unlimited(bool)` / `everyone_unlimited()`
Bayrağı ayarlar ve okur. Ayarlayıcı, ayarlar yüklendiğinde/değiştiğinde `site/site.cpp` içinden çağrılır.

### `src/auth/plan_store.cpp` — plan tablosunun değişiklikleri

Her değişiklik, sırada bekleyen (`db::line_up` "plans"), planının satırını tutan ve planları belleğe yeniden okuyan kendi transaction'ıdır. Çağıranın transaction'ı içinde son adımı ona bırakır: commit'ten sonra `load_plans`, yoksa bellek geri alınabilecek bir şeyi gösterirdi. İş bittiyse hiçbir şey vermez, yoksa durumu, kelimeyi ve ona ait olanı taşıyan bir `Refusal` verir.

#### `create(database, plan)`
Yeni bir plan. `invalid_id`, `id_taken` (silinmiş bir planın id'si de), `invalid_name`, `name_taken` (büyük küçük harf ayrımı olmadan, yaşayanlar arasında), `invalid_note`, `invalid_cents` (1 ile 10.000 dolar arası), `field` ile `invalid_limits`, `too_many_plans` (8).

#### `change(database, id, name, note_en, note_tr, featured)`
Kelimeler ve sitedeki işaret, her zaman değişebilir. Solo'nun adı sabittir. Birini öne çıkarmak işareti önceki plandan alır.

#### `change_limits(database, plan)`
Limitler ve fiyat, yalnızca planı hiç kimse almamışken (`ever_used`), yoksa 409 `plan_used`: fatura bitmiş aylar için onları okur ve daha düşük bir sayı kimsenin yeniden başlatmadığı loop'ları durdurur.

#### `stop`, `sell`, `remove`
Durdurulan bir plan kimseye satılmaz, sahibi onu korur ve admin yine verebilir. Yalnızca durdurulmuş bir plan silinir: `use_of`'un her şeyiyle 409 `plan_in_use`, ya da ne zamandan sonra silinebileceğiyle `plan_sold_lately`; Paddle'da fiyatı olduysa son satışından 24 saat sonra. Satır faturalar için kalır, id'si bir daha kullanılmaz.

#### `use_of(database, id, environment)`, `ever_used(database, id)`
Bir plan kimde var ya da kimde olacak: en çok beş adla hesaplar, iptal edilmemiş abonelikler (production her zaman, sandbox yalnızca çalışırken), süren ya da başlayacak hediyeler, bekleyen jam hediyeleri, açık başvurular. İkincisi bütün geçmişe bakar.

#### `hold(database, id)`
Satırı `FOR SHARE` ile tutar. Bir planı veren bunu transaction'ında önce yapar (`give_plan`, `change_plan`, bir başvuru, bir jam hediyesi, gelen bir abonelik), böylece aynı andaki bir silme verileni görür, ya da onlar planı artık bulamaz.

#### `definition(id)`, `learn(database, told)`
Planı derlemedekilerden biri olmayan bir hesapla birlikte main'in gönderdiği ve bir node'un ondan sakladığı. Aralığının dışındaki sayılar reddedilir, derlemenin planları olduğu gibi kalır ve aynı tanım yeniden gelirse hiçbir şey yazılmaz.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxEmailSize` | 254 | en uzun e-posta |
| `kTokenSize` (accounts) | 32 bayt | oturum token boyutu |
| `kSessionLifetime` | 30 gün | oturum bitişi |
| `kTicketSize` (codes) | 32 bayt | ticket token'ı |
| `kLifeMinutes` | 10 | kod ömrü |
| `kMaxTries` | 5 | ticket başına yanlış kod |
| `kCodeLetters` | 8 | bir kodun karakter sayısı, `kLetters` içindeki 32 karakterden |
| `kMaxCodes` | 5 | bir kod yaşarken e-posta ve amaç başına posta |
| `kMaxTickets` | 1000 | e-posta ve amaç başına postasız ticket |
| süresi dolan satırlar | hemen | süresi dolan `email_codes` satırları her gönderimde silinir |
| `kMemoryKib`, `kIterations`, `kLanes` | 65536, 3, 1 | Argon2id parametreleri |
| `kSaltSize`, `kHashSize` | 16, 32 | bayt |
| `kHashWait` | 1 s | `Busy` öncesi özet slotu bekleme süresi |
| `hash_slots()` | clamp(çekirdek/2, 1, 4) | paralel özetler |
| panel slotları | max(1, hash_slots/2) | panel ve yönetici için |
| oyun başına pay | max(1, slots/2) | başka oyun beklerken üst sınır |
| `kPrefix` | `ansekai_dk_` | deploy anahtarı öneki |
| `kSecretBytes` | 24 | sır baytı (48 hex) |
| `kMaxNameSize`, `kMaxKeys` | 60, 20 | anahtar adı ve oyun başına anahtar |
| `kScopes` | read, write, publish, delete | deploy anahtarı scope'ları |
| Google `kTimeoutSeconds` | 10 | curl zaman aşımı |

## Dikkat edilecek tuzaklar

- Ham sırları asla saklamayın. Oturumlar, ticket'lar, kodlar ve deploy anahtarları yalnızca SHA-256 olarak saklanır.
- Her `User` sorgusu, `user_from`'un beklediği sırayla 8 sütunu seçmelidir.
- `check_code` denemeyi karşılaştırmadan önce sayar. Sayımı karşılaştırmanın sonrasına taşımayın.
- Bir kod DELETE...RETURNING ile kullanılır. Böyle kalsın ki iki istek birden başarılı olamasın. Kodu tutan satır aynı çağrıda özetini kaybeder.
- Bir kod tek bir ticket'a değil, e-postasına ve amacına aittir. Posta göndermemiş bir ticket da geçerli bir ticket'tır.
- Bilinmeyen bir e-posta için "hesap yok" diyen her şey, yanıtları ve süreleri eşit tutmak için `send_nothing`, `send_taken` ve `waste_password_check` üzerinden geçmelidir.
- `hash_password` ve `verify_password` `http::Busy` fırlatabilir. Bunları blocking route'larda çağırın ve yanıtı HTTP katmanına bırakın.
- Oyuncu parolaları için oyun kimliğini verin, panel/yönetici için hiçbir şey vermeyin; yoksa yanlış havuzu kullanırsınız.
- `verify_login` normalize edilmiş (küçük harfli) e-posta bekler; kendisi normalize etmez.
- Argon2 parametreleri her özette saklanır; sabitleri değiştirmek eski özetleri bozmaz ama eski özetler eski gücünü korur.
- `deploy_user` yalnızca tam olarak listelenen method+path için çalışır. Yeni bir route'un anahtarla çağrılabilmesi için doğru scope ile `kRoutes`'a eklenmesi gerekir. Bir anahtar asla anahtar yönetmez (`owned_game` cookie oturumu kullanır).
- Deploy anahtarları node'larda çalışmaz.
- Google profili: doğrulanmamış e-postalar reddedilir; zaten parola hesabı olan bir e-posta `EmailTaken` döndürür.
- Posta kapalıyken kodlar logda yazdırılır (`std::cerr`).
- Bayrak ayarlıyken `find_plan` her şey için, bilinmeyen kimlikler dahil, sınırsız döndürür. Bir fiyat, bir ad ya da bir liste için `plan_row` ve yanındakilere sorun.

## Nasıl değiştirilir

1. **Yeni bir kod amacı eklemek** (örneğin "hesabı sil"): `codes.hpp` içinde `codes` namespace'ine `inline constexpr const char *kX` ekleyin; mail modülünde (bu parçanın dışında) bir posta şablonu ekleyin; `codes.cpp` içindeki `template_of`'a bir dal ekleyin; `routes.cpp` içinde onunla `send_code` ve `check_code` çağırın.
2. **Deploy anahtarlarının yeni bir route'u çağırmasına izin vermek**: `deploy_keys.cpp` içindeki `kRoutes`'a `{"METHOD", "/path", "scope"}` ekleyin ve `std::array<Route, 26>` içindeki dizi boyutunu artırın. Route'un oyununu `network::homes::request_game` ile bulduğundan emin olun.
3. **Yeni bir deploy anahtarı scope'u eklemek**: `deploy_keys.cpp` içinde `kScopes`'a ekleyin (ve dizi boyutunu artırın), `kRoutes` içinde kullanın ve panel arayüzünü güncelleyin (bu parçanın dışında).
4. **Planlara bir limit eklemek**: var olan satırlar için varsayılanı olan bir sütunla yeni bir migration, `struct Plan`'da bir alan, `plans.cpp`'nin başındaki iki plan fonksiyonunda, `plan_json` ya da `budgets_json`'da, aralığıyla `check_limits`'te, `load_plans`'ta ve `plan_store.cpp` içindeki `write()`'ta. Planın kendisi kod istemez, onu admin yapar.
5. **Parola özetlemeyi güçlendirmek**: `crypto.cpp` içinde `kMemoryKib`/`kIterations` değerlerini değiştirin. Eski özetler yine doğrulanır.
