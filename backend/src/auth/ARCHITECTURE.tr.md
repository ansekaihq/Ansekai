# auth: mimari

Bu dosya `auth` modülünün nasıl kurulduğunu ve nedenini anlatır. Her fonksiyon için [`guide/tr/backend-auth`](../../../guide/tr/backend-auth/README.md) altındaki bölüm dosyalarını oku. İngilizce kopya: [`ARCHITECTURE.md`](ARCHITECTURE.md).

Önce kelimeler. **Ansekai**, kendi sunucunda barındırılan bir oyun backend'idir. **Tsunagi**, altındaki io_uring ağ motorudur. **Main**, hesap veritabanı ve panelin bulunduğu merkez sunucudur. **Node**, main için oyun çalıştıran başka bir sunucudur. **Home**, bir oyunun yaşadığı sunucudur. **Panel**, geliştiricinin oyunlarını yönettiği web sitesidir. **Hesap (account)** bir geliştiricidir (tip `User`); **oyuncu (player)** bir oyunun son kullanıcısıdır ve burada değil `players` modülünde ele alınır.

Modül "kim istek yapıyor ve ne yapabilir?" sorusuna cevap verir. Başlıklar `backend/include/ansekai/auth/` içinde, kod `backend/src/auth/` içindedir.

## 1. Parçalar ve birbirleriyle konuşmaları

```
                     +-------------------+
   HTTP isteği ----> |  routes.cpp       |  hesap rotaları, limiter, request_user, refuse_held
                     +----+---+---+---+--+
                          |   |   |   |
      +-------------------+   |   |   +--------------------+
      v                       v   v                        v
 second_factor.cpp       codes.cpp  google.cpp        deploy_keys.cpp
 (TOTP, kurtarma)        (mail kodları)(Google OAuth)  (araç anahtarları, deploy_user)
      |                       |   |                        |
      +-----------+-----------+   |                        |
                  v               |                        |
             accounts.cpp  <------+------------------------+
             (kullanıcılar, oturumlar, normalize_email)
                  |
                  v
             crypto.cpp  (random_token, sha256_hex, encrypt_text, decrypt_text, Argon2id, hash slotları, Ed25519, X25519, HMAC)

 plans.cpp: planlar tablosunun bellekteki hali; billing, games, cache, loops, homes, game_mail, site ve routes.cpp (user_json) okur
 plan_store.cpp: o tabloyu veritabanında değiştirir; bir sunucunun diğerine bir plan hakkında söylediği
```

| Parça | İşi | Neye dayanır |
|---|---|---|
| `crypto.cpp` | tüm temel işlemler; slot havuzunun arkasında Argon2id | OpenSSL 3 |
| `accounts.cpp` | `User`, kullanıcı oluşturma ve bulma, oturumlar, Google kimlik bağı | `Database`, `crypto` |
| `codes.cpp` | ticket'lı tek kullanımlık e-posta kodları | `Database`, `crypto`, `mail` |
| `google.cpp` | onay adresi, koddan profile | libcurl, OpenSSL |
| `second_factor.cpp` | admin TOTP ve kurtarma kodları, ikinci adım ticket'ları | `Database`, `crypto`, `limits` (adminin denemeleri), `site` (admin, uyarılar, sırlar) |
| `deploy_keys.cpp` | anahtar işlemleri, izin listesi, `deploy_user` | `Database`, `games`, `network::homes`, `mail` |
| `plans.cpp` | bellekteki planlar, JSON'ları ve limitlerinin aralıkları, genel unlimited bayrağı | `Database` |
| `plan_store.cpp` | plan yapmak, değiştirmek, durdurmak ve silmek, bir plan kimde var, diğer sunucular için planlar | `Database`, `plans`, `game_mail` (temiz metin satırları) |
| `routes.cpp` | HTTP işleyicileri, limiter, `request_user`, `refuse_held` | yukarıdakilerin hepsi, `site`, `jams`, `oauth`, `limits`, `network::homes` |

Kural: alttaki parçalar (`crypto`, `accounts`, `plans`) HTTP hakkında hiçbir şey bilmez. Yalnızca `routes.cpp`, `second_factor.cpp` ve `deploy_keys.cpp` HTTP ile konuşur.

## 2. Ana veri akışları

### 2.1 Kayıt (iki adım, hesap yalnızca koddan sonra yapılır)

```
tarayıcı                routes.cpp                     codes.cpp / accounts.cpp        Postgres / mail
POST /api/auth/register
   |--------------> register_user
   |                 kontroller: anahtarlar, JSON, e-posta, şifre 8..128, isim, şartlar
   |                 too_many_sign_ups: adres başına saatte 30 --> 429 too_many_codes
   |                 hash_password (HER ZAMAN, e-posta alınmış olsa bile)
   |                 e-posta alınmış mı? --evet--> send_taken --> rastgele kod özetli satır + "hesap var" maili
   |                                     --hayır-> send_code(kSignUp, {email,name,hash}) --> email_codes satırı + kod maili
   |<-- 202 {code:{ticket,email}}   (iki durumda da aynı cevap)
POST /api/auth/register/code
   |--------------> register_code
   |                 check_code: +1 deneme, karşılaştır, DELETE ... RETURNING  --> CodeTicket
   |                 create_user_hashed --> users satırı   (unique ihlali = 409 email_taken)
   |                 signed_in: create_session (yalnız özet) + login_devices satırı
   |<-- 201 {user} + Set-Cookie ansekai_session + ansekai_device
```

`pre_registration` site ayarı açıksa `register_code`, veriyi `site::pre_register` fonksiyonuna verir ve admin içeri alana kadar hesap yapılmaz. Bunun tek istisnası bir game jam'in kodudur: gövdede `jam` ve `jamCode` varsa, ya da Google yolunda `ansekai_jam` cookie'si varsa, `jams::opened_by` boş bir yer bulduğunda ve `site::turned_away` hayır dediğinde hesap hemen yapılır. Ön kayıt açık da olsa kapalı da olsa, böyle açılan hesap hemen jam'dedir (`jams::enter`). Yerlere bakıldığı andan hesap ve yeri yazılana kadar jam'in satırı tutulur, hepsi tek transaction'dır, bu yüzden aynı anda gelen istekler asla yerden fazla hesap açmaz. Ardından `site::close_request` hâlâ bekleyen bir isteği kapatır, bkz. [jam kodları](../../../guide/tr/backend-jams/part-1.md#kodlar).

### 2.2 Giriş

```
POST /api/auth/login --> too_many_logins (deneme alır) --> verify_login (Argon2id; hesap yoksa sahte kontrol) --> right_login (geri verir)
   banned           -> 403 account_banned
   admin / e-postasız -> second_factor::required ?  evet: 200 {secondFactor:{ticket}}   hayır: signed_in
   normal kullanıcı -> send_code(kSignIn) -> 202 {code:{ticket,email}}
POST /api/auth/login/code   -> check_code -> ban + kapalı giriş tekrar kontrol -> tell_sign_in maili -> signed_in
POST /api/auth/login/second -> ticket denemesi +1 -> check (TOTP veya kurtarma) -> ticket'ları sil -> signed_in
```

### 2.3 Kim istek yapıyor? (`request_user`, modülün kalbi)

```
request_user(request)
  role == "node" ?  --evet--> homes::read_ticket (main imzalar) -> User (admin değil, hold yok), banned -> boş
  main:
     session cookie var mı?  evet -> session_user(sha256(token))  (banned -> boş)
                             hayır -> oauth::oauth_user(request) ?  User
                                      yoksa deploy_user(request)  ?  User = oyunun SAHİBİ
```

Deploy anahtarı isteğe oyun sahibinin kimliğini verir; bu yüzden rotanın geri kalanı anahtar kullanıldığını bilmez.

### 2.4 Deploy anahtarı isteği

```
Authorization: Bearer ansekai_dk_...  ->  deploy_user
   node? -> boş (anahtarlar main'de durur)
   method+yol kRoutes içinde mi? -> gereken scope
   oyun id'si homes::request_game'den (uuid) -> sha256 + oyuna göre anahtarı SELECT et (oyun silinmemiş)
   scope anahtarın scope'larında mı? -> find_user(sahip), banned -> boş
   last_used_at UPDATE (en çok dakikada bir) -> sahibi döndür
```

### 2.5 Şifre sıfırlama ve e-posta değiştirme (diğer girişleri bilerek bitirir)

```
forgot         : her adres aynı cevabı alır, kodu yalnız bir hesap, giriş kapalıyken yalnız bir admin
reset_password : önce şifre uzunluğu -> check_code(kReset) -> yeni özet + login_devices SİL + close_access (tek transaction)
                 -> "şifre değişti" maili -> (ikinci adım var mı ? ticket : signed_in)
change_email_code : (yalnız Google hesapları: önce mevcut adresin kodu) -> check_code(kEmail)
                 -> users.email UPDATE, account_revision+1, login_devices SİL, close_access(bu oturum kalır)
                 -> homes::push_user, ESKİ adrese mail
```

`change_email`, ikinci adımı olan bir admine uygulamanın kodunu da sorar (`second`): admin tarafının kodları o adrese gider.

`close_access` oturumları, yoldaki kodları ve ticket'ları, programların tuttuklarını bitirir ve `users.access_epoch` değerini artırır. Kalan oturum açık admin tarafını kaybeder. Bir oturum, kod ya da ticket yalnızca hesabın şimdiki numarasıyla geçerlidir; aynı anda yazılan bir tanesi hiçbir şey açmaz.

## 3. Durum ve nerede durduğu

| Durum | Nerede | Not |
|---|---|---|
| Hesaplar | Postgres `users` (`password_hash`, `totp_secret`, `totp_pending`, `totp_last_step`, `second_factor_fails`, `second_factor_fails_since`, `admin_fails`, `admin_fails_since`, avatar, `account_revision`, `access_epoch` gibi kolonlar) | Yalnızca main'de. `totp_secret` ve `totp_pending` `site::secrets` ile kilitlidir (AES-256-GCM): `admin_start` bekleyen sırrı kilitler, `check` onu `right_step`'ten önce açar. |
| Google bağı | Postgres `identities` (provider `google`) | Kullanıcı satırıyla aynı transaction'da yapılır. |
| Oturumlar | Postgres `sessions` (token özeti, 30 gün ömür, `admin_until`, `admin_ready_at`) | Ham token yalnızca cookie'de. Admin tarafı bir oturum için `admin_until`'e kadar açıktır; `admin_ready_at`, parola ve ikinci adımla bir girişin onu ne zaman yaptığını söyler. `create_session`, `open_admin`, `lock_admin` ve `close_access` yazar. |
| Bilinen tarayıcılar | Postgres `login_devices` (özet, en yeni 10, en çok 180 gün) | Yanlış şifreleri ve ikinci adım kodları yabancılarınkinden ayrı sayılır. |
| E-posta kodları | Postgres `email_codes` (migration `072_email_codes.sql`, `079_account_email.sql`, `166_codes_and_mail_order.sql`) | Süresi dolan satırlar her gönderimde silinir. `mailed`, hangi satırların posta gönderdiğini ve kod tuttuğunu söyler. |
| İkinci adım ticket'ları, kurtarma kodları | Postgres `second_factor_tickets`, `recovery_codes` | Yalnız özet. Bir biletin `with_password` alanı, ilk adımın parola olduğunu söyler; Google ya da posta kutusu üzerinden yeni bir parola değil. |
| Deploy anahtarları | Postgres `deploy_keys` | Yalnız özet; sır bir kez gösterilir. |
| Yanlış şifreler ve kayıtlar | Bellek: `routes.cpp` içinde `static limits::Guesses` (`guesses`) ve `static limits::Limiter` (`too_many_sign_ups`); adminin ikinci adım denemeleri `second_factor.cpp` içindeki `admin_guesses`'ta | Yeniden başlatınca kaybolur. Yabancıların ikinci adım denemeleri `users` içindedir. |
| Hash slotları | Bellek: `crypto.cpp` içinde fonksiyon-yerel static'ler (`panel()` semaphore, `players()` `PlayerSlots`) | Süreç başına. |
| Yer tutucu özet | Bellek: `waste_password_check` içinde fonksiyon-yerel static | İlk kullanımda yapılır. |
| "Herkes unlimited" bayrağı | Bellek: `plans.cpp` içinde `std::atomic<bool>` | `site` ayarlardan kurar. |
| Planlar (limitleri, fiyatı, adları, satılıp satılmadıkları) | Postgres `plans` (migration `211_plans.sql`), `plans.cpp` içinde bellekte bütün satırların bir kopyası | Main hepsine, bir node üzerinde oyunu olan hesapların planlarına sahiptir. Biri planı aldıktan sonra limitler ve fiyat değişmez, fatura bitmiş aylar için onları okur. Sınırsız plan derlemenin parçasıdır. |
| Cookie'ler | Tarayıcı: `ansekai_session`, `ansekai_oauth_state`, `ansekai_jam` (Google yolunda, birinin hangi jam için geldiği), `ansekai_device` | Hepsi `HttpOnly`, `SameSite`; `secure_cookies` açıksa `Secure`. |

Modülün kendisi dosya kullanmaz. `email_codes` dışındaki tabloları hangi migration'ın yaptığı: (unclear: izlenmedi).

## 4. Thread'ler ve kilitler

- Rota işleyicileri `RouteMode::Blocking` olarak kaydedilir. HTTP katmanının bloklayan işçi thread'lerinde çalışırlar, Tsunagi I/O thread'lerinde değil; her thread'in kendi veritabanı bağlantısı vardır (`db::thread_connection()`). `google_start` veritabanı kullanmadığı için Blocking değildir.
- `PlayerSlots` (`crypto.cpp`) bir `std::mutex` ve bir condition variable içerir. Mutex yalnızca sayaçları korur. Argon2 işi kilidin dışında çalışır.
- Panel havuzu bir `std::counting_semaphore`'dur. Bir `HashSlot` nesnesi, tek bir özetin ömrü boyunca slotu tutar (RAII).
- Sayaçlar (`limits::Guesses`, `limits::Limiter`) tüm thread'lerce paylaşılır; bir `Limiter`'ın her shard'ının kendi mutex'i vardır.
- `unlimited_for_everyone` atomik bir bayraktır; kilit yok.
- Bellekteki planlar, kimsenin değiştirmediği bir listeye `shared_ptr`'dır ve kısa bir mutex altında kopyalanır. `load_plans` sırayla ve yalnızca bir değişikliğin commit'inden sonra okur. Değişiklikler veritabanında sıra bekler; bir planı veren satırını `FOR SHARE` ile tutar, silme `FOR UPDATE` ile alır, planın satırı her zaman hesabın satırından önce gelir.
- Veritabanı yarışları C++ kilitleriyle değil SQL ile çözülür: `check_code`, satırı seçen aynı UPDATE içinde denemeyi sayar ve kod bir kez çalışsın diye `DELETE ... RETURNING` kullanır; `create_session` oturumu yapan ifadede hesabın satırını tutar ve `access_epoch` değerini karşılaştırır; TOTP adımı `UPDATE ... WHERE totp_last_step < $2` kullanır; kurtarma kodu `used_at IS NULL` kullanır.
- İşleyici içindeki bloklayan çağrılar: Argon2id (CPU, 64 MiB), Postgres sorguları, mail gönderme, Google token isteği (libcurl, 10 sn zaman aşımı).

## 5. Nasıl bozulur ve nasıl toparlanır

- **1 saniyede hash slotu yok**: `hash_password` / `verify_password` `http::Busy` fırlatır; HTTP katmanı meşgul cevabı verir. İstemci tekrar dener. Giriş seli sunucuyu aç bırakamaz.
- **Veritabanı hatası**: çoğu yakalanmaz ve HTTP katmanına çıkar (unclear: tam durum kodu). Bilerek yakalananlar: unique ihlalleri (`create_user_hashed` boş döner; `google_user` `EmailTaken` döner; `change_email_code` 409 verir) ve `google_user` veritabanı hatasında `ROLLBACK` yapar.
- **Mail kapalı**: `send_code` kodu `std::cerr`'e yazar, sahibi logda okuyabilir. Admin girmek için maile ihtiyaç duymaz.
- **Mail sunucusu bozuk**: normal kullanıcılar girişi bitiremez (koda ihtiyaçları var). Admin, bilerek, isim ve şifreyle (artı TOTP) girer.
- **Google hata verirse**: her hata `/login?error=<code>` adresine yönlenir ve state cookie'si silinir.
- **Yanlış kod veya süresi dolmuş ticket**: 401 `wrong_code` (tekrar denenebilir) veya 410 `code_expired`.
- **Çok fazla deneme**: `Retry-After` ile 429 `too_many_logins`; çok sık kayıt olan bir adres için 429 `too_many_codes`; ikinci adım için 429 `too_many_tries`. Bir yabancının 15 dakikada on yanlış ikinci adım kodu admin uyarısı üretir, kullanılan her kurtarma kodu da.
- **E-posta yeterince posta aldı**: hata yok. Ticket normal bir ticket'tır ve gelen kutusundaki en yeni postanın koduyla açılır.
- **Yeniden başlatma**: oturumlar, ticket'lar ve kodlar kalır (veritabanı). Yanlış şifre sayaçları ve hash slotları sıfırlanır.
- **Eski veri**: süresi dolmuş `email_codes` ve ikinci adım ticket'ları sonraki gönderim ve girişlerde silinir (bu modülde arka plan işi yok).

## 6. Güvenlik sınırları

Neye güvenir:
- Okuduğu veritabanı satırlarına. Kimsenin bilmediği bir plan id'si solo'nun limitlerini alır (`plan_or_free`), log bunu bir kez söyler ve çalışan hiçbir şey bunun için durdurulmaz.
- Node'da: main'in imzaladığı ticket'a (`homes::read_ticket`).
- Google id token'ına, çünkü doğrudan Google'dan TLS ile gelir (claim'ler kontrol edilir).
- `config` ve site ayarlarına.

Neyi kontrol eder:
- Cookie'ler: yalnızca SHA-256 aranır. Kodlar, TOTP ve şifreler için sabit zamanlı karşılaştırma (`same_text`, `CRYPTO_memcmp`).
- CSRF: her POST `is_json` ister (başka siteden form bu tipi ön kontrolsüz gönderemez); `change_avatar` aynı nedenle `image/` ister. Cookie'ler `SameSite`. Google akışı `state` sorgusunu state cookie'siyle karşılaştırır.
- Hesap sızdırma: kayıt, şifre unuttum, e-posta değiştirme, alınmış ve boş adres için aynı cevabı verir. Şifre her zaman özetlenir. Olmayan hesaplar sahte bir Argon2 kontrolü yakar (`waste_password_check`).
- Kaba kuvvet: kodlar 32 karakterden seçilen 8 karakterdir (40 rastgele bit), bir ticket 5 deneme alır ve bir kod yaşarken bir e-postaya amaç başına 5 posta gider. Hesap başına yanlış şifre: bir adresten 15 dakikada 10, her yerden toplam 50 olduktan sonra her adresten 3; doğru şifreler sayılmaz, makinenin kendisi de sayılır. İkinci adım: ticket başına 5 deneme, 15 dakikada 10 yanlış kod; deneme kod karşılaştırılmadan önce alınır ve adminin kendi tarayıcılarınınki yabancılarınkinden ayrı sayılır.
- Kayıtlar: adres başına saatte 30, IPv6 hattı başına 100.
- Kurtarma kodları 16 karakterdir (64 rastgele bit), birinin kullanılması adminlere haber verilir.
- Hassas adımlar şifreyi tekrar ister (`check_password`); çalınmış oturum yetmez.
- Şifre ve e-posta değişimi diğer oturumları, bilinen tarayıcıları, bekleyen kod ve ticket'ları, programların kod ve token'larını bitirir. İkinci adımı açmak bilinen tarayıcılar dışında aynısını yapar. Deploy anahtarları çalışmaya devam eder, posta kaç tane olduğunu söyler.
- Avatar: sihirli baytlar kontrol edilir (`picture_type`), iddia edilen tip güvenilmez; indirme `nosniff` ve `Content-Security-Policy: default-src 'none'` taşır.
- Deploy anahtarları: yalnızca `kRoutes` izin listesi; anahtar asla anahtar yönetemez (`owned_game` cookie oturumu ister); anahtar node'da bir şey yapmaz; banned sahip reddedilir. Yeni bir rota `kRoutes`'a eklenene kadar anahtarla çağrılamaz.
- `second_factor.cpp` SQL'i bir kolon adıyla kurar (`secret_column`): güvenilir bir sabit kalmalıdır.
- `refuse_held`: askıya alınmış hesap panel verisini değiştiremez; kilitli oyun (planın oyun limitini aşan) silme dışında 423 verir.
- Banned hesaplar: `session_user` boş döner, yani her yerden çıkarılırlar.
- Adminlerin ikinci adımı olmalı: `site::admin_of` TOTP'si olmayan admin için hiçbir şey vermez (her admin route'unda 404), bu yüzden yeni admin girer, TOTP'yi `/api/admin/second-factor/*` ile kurar (bu route'lar `site::admin_before_second_step` kullanır) ve admin tarafı ancak sonra açılır. `config.admin_second_step` (varsayılan true) yalnız testlerde kapatılır.
- Bir admin kendini `second_factor::ask` (parola ve uygulama) ve `ask_app` (yalnız uygulama, yeni bir e-posta için) ile yeniden kanıtlar: ikisi için tek deneme, bir şey karşılaştırılmadan önce alınır, `users.admin_fails` içinde 15 dakikada 10, girişin denemelerinden ayrı. Onuncusu her admine doğrudan postayla gider. Yanlış bir parola uygulamanın kodunu harcamaz; kurtarma kodu yalnız `Codes::AppOrRecovery` istenen yerde, ikinci adımı kapatırken sayılır. Neyin bunu istediği `site/critical.cpp` içindedir.
- Kural açıkken ikinci adım route'ları, ikinci adımı olan bir admine yalnız admin tarafı açıkken cevap verir; onu kapatmak ve yeni kurtarma kodları daha önce guard'dan geçmiştir.
- `encrypt_text` ve `decrypt_text`, metni 64 hex harflik anahtarla AES-256-GCM ile kilitler (her seferinde yeni nonce, hex cevabın başında); yanlış anahtar veya değişmiş metin hiçbir şey döndürmez. `site/secrets.cpp` bunları `site_settings` sırları, `network_members.secret` ve admin doğrulayıcı sırları (`users.totp_secret`, `users.totp_pending`) için kullanır.

## 7. Performans sınırları

- Argon2id: özet başına 64 MiB bellek, 3 iterasyon, 1 lane; yani her biri yaklaşık 64 MiB ve bir çekirdek. Paralel özet: `clamp(cores / 2, 1, 4)`. Panel havuzu: `max(1, slots / 2)`. Oyuncular adil paylaşır: başka bir oyun beklerken bir oyun en çok `max(1, slots / 2)` tutar. Slot bekleme: 1 saniye.
- Her giriş bir Argon2 özeti ve birkaç sorgu tutar; kod adımı bir UPDATE ve bir DELETE tutar.
- `room_for_mail` her gönderimde iki temizlik DELETE'i çalıştırır (ucuz; tabloda yalnızca canlı satırlar kalır ve bir e-postanın amaç başına en çok 1000 postasız ticket'ı olur).
- `user_json` birkaç sorgu çalıştırır (kilitli oyunlar, abonelik durumu, avatar sürümü). Girişte ve `me` içinde çalışır.
- Avatar en çok 256 KiB; Postgres'e hex metin olarak girer (yani veritabanına giden veri yaklaşık iki kat büyür).
- `deploy_user`, anahtar isteği başına bir SELECT (artı bir sahip yükleme) ve dakikada en çok bir UPDATE çalıştırır.
- Google token isteği bir işçi thread'ini en çok 10 saniye bloklar.

## 8. Nasıl test edilir

- `backend/tests/auth_test.cpp` (birim, hedef `auth_test`): `passwords_verify`, `same_password_gets_a_new_salt`, `broken_hashes_do_not_verify`, `tokens_are_unique_hex`, `emails_are_normalized` (aynı dosya başka modüllerin cookie, sorgu ve env dosyası testlerini de içerir). Ayrıca `secrets_lock_and_open`: `encrypt_text` metni gizler, her seferinde yeni nonce, `decrypt_text` açar; yanlış anahtar, değişmiş metin ve kısa metin hiçbir şey açmaz.
- `backend/tests/e2e/accounts.py` (gerçek sunucu): `test_mails`, `test_accounts`, `test_codes`, `test_cors`, `test_sql_injection`, `test_google`, `test_order`, `test_profile`.
- `backend/tests/e2e/security.py`: `test_second_factor`, `test_account_steps`, `test_email_move_ends_sessions`, `test_hash_fairness`, `test_account_limits`, `test_code_race`, `test_reset_spam`, `test_known_device` (ve başka protokol testleri). `test_secrets_locked` da burada (`site_settings` ve `network_members` sırları `enc1:` ile başlar), `test_second_factor` da `totp_secret`'ın `enc1:` ile başladığını kontrol eder. E2E sunucusu `ANSEKAI_ADMIN_SECOND_STEP=false` ile çalışır; `test_second_factor` adımı elle kurar.
- `backend/tests/e2e/server_code.py`: `test_deploy_keys`.
- `backend/tests/e2e/oauth.py`: `test_oauth`, `test_mcp` (`request_user`'ı OAuth üzerinden kullanır).
- `backend/tests/plans_test.cpp` (birim): derlemenin planları, bilinmeyen id'ler, planların sırası, durdurulan ve silinenler, bir limitin her aralığı, herkes sınırsız. `backend/tests/plan_store_test.cpp`: her değişiklik ve reddettiği her kelime, e2e çalışmasının veritabanında. `backend/tests/e2e/plans.py`: `test_plan_store`, `test_plans`, `test_plans_nodes`, `test_plans_older_node`.
- `backend/tests/fuzz` içindeki hiçbir fuzzer bu modülü hedeflemez (dosya listesine bakılarak kontrol edildi).

## 9. Nasıl eklenir veya değiştirilir

1. **Yeni kod amacı** (örneğin "hesabı sil"): `codes.hpp` içine sabit ekle (`namespace codes`); `mail` modülüne mail şablonu ekle; `codes.cpp` içindeki `template_of`'a bir dal ekle; bir rotadan `send_code` ve `check_code` çağır. Migration'larda amaç kolonunun uzunluğuna bak (unclear: kontrol edilmedi).
2. **Deploy anahtarlarının yeni bir rotayı çağırmasına izin ver**: `deploy_keys.cpp` içindeki `kRoutes`'a `{"METHOD", "/path", "scope"}` ekle ve `std::array<Route, N>` boyutunu artır. Rota oyununu `network::homes::request_game` ile bulmalı ve `request_user` kullanmalı.
3. **Yeni deploy anahtarı scope'u**: `kScopes`'a ekle (dizi boyutunu artır), `kRoutes` içinde kullan, paneli güncelle.
4. **Planlara yeni bir limit**: yeni bir migration'da bir sütun, `struct Plan`'da bir alan ve `plans.cpp` ile `plan_store.cpp` içinde onu okuyan, denetleyen ve yazan fonksiyonlar (aralığı `check_limits` tutar). Planların kendisi kod istemez. Bir hesabın planı id'siyle durur, id'yi asla ad olarak kullanma: ad `plan_label`'dadır ve kendi başına anlamı olan tek id `solo`'dur.
5. **Yeni hesap rotası** (örneğin dil): `change_name`'i kopyala (`is_json` kontrolü, `request_user`, `text_field` ile doğrulama, `UPDATE users`), panel isterse alanı `user_json`'a ekle, `add_routes` içinde kaydet. Kolon için YENİ bir migration ekle; eskisini asla düzenleme.
6. **Daha güçlü şifre özeti**: `crypto.cpp` içinde `kMemoryKib` / `kIterations` değiştir. Eski özetler yine doğrulanır, çünkü parametreler her özetin içinde saklıdır.
7. **Giriş limitini değiştir**: `kLoginWindow`, `kLoginsFromOne`, `kLoginsFromAll`, `kLoginsFew`; birlikte nasıl çalıştıkları `limits::Guesses` içindedir.
8. **Normal kullanıcılar için ikinci adım**: `login` içindeki `user->is_admin || user->email.empty()` dalı `second_factor::required` sorar; `second_factor.cpp` içindeki açma rotaları `site::admin_before_second_step` kullanır, yani admin olmayanlar için açma rotaları da gerekir.
9. **Başka resim tipi**: `picture_type` içine imza kontrolü ekle.

Her zaman: var olan ve olmayan hesaplar için cevapları eşit tut; karşılaştırmadan önce deneme almayı koru (kodlar, şifreler, ikinci adım); tek kullanımlık `DELETE ... RETURNING`'i koru; ve `CHANGELOG.md` içinde Unreleased altına bir satır ekle.
