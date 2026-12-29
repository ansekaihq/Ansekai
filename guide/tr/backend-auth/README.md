# backend-auth: modül dizini

Önce bu sayfayı oku. `auth` modülünün ne olduğunu, kimlerin kullandığını ve hangi soru için hangi bölüm dosyasını açman gerektiğini anlatır. Derin ayrıntı (her fonksiyon) iki bölüm dosyasındadır. Tasarım bakışı (akışlar, kilitler, hata durumları, testler) [`ARCHITECTURE.tr.md`](../../../backend/src/auth/ARCHITECTURE.tr.md) dosyasındadır.

## Bu modül nedir, basitçe

**Ansekai**, kendi sunucunda barındırabileceğin bir oyun backend'idir. Oyun geliştiricileri bir web **paneline** kaydolur, oyun yapar, oda, depolama ve plugin gibi servisleri kullanır. **Tsunagi**, Ansekai'nin altındaki io_uring ağ motorudur. **Main**, merkez Ansekai sunucusudur: hesap veritabanı ve panel onda durur. **Node**, ağa katılan ve oyuncuların yakınında oyun çalıştıran ek sunucudur. **Home**, bir oyunun yaşadığı sunucudur.

`auth` modülü tek bir soruya cevap verir: **kim istek yapıyor?** Bunun için gereken her şey de burada durur:

- `User` kaydı (bir *hesap*: paneli kullanan geliştirici; oyunun son kullanıcısı olan oyuncu değil);
- kayıt olma, giriş, çıkış, şifre unutma, e-posta değiştirme, isim değiştirme, profil resmi;
- e-postayla gelen tek kullanımlık kodlar (girişin ve kaydın "kod adımı");
- Google ile giriş;
- admin için ikinci adım (doğrulayıcı uygulama kodu);
- **deploy anahtarları**: CLI gibi araçların, kısa bir istek listesi için bir oyunun sahibi gibi davranmasını sağlayan gizli anahtarlar;
- tüm kriptografi yardımcıları (rastgele token, SHA-256, HMAC, Argon2id şifre özeti, Ed25519 imza, X25519 anahtar değişimi). Başka modüller de bunları kullanır;
- **plan tablosu** (`solo`, `studio`, `live` ve özel `unlimited`): her planın limitleri.

Kod iki klasördedir:

- `backend/include/ansekai/auth/*.hpp`: açık başlıklar.
- `backend/src/auth/*.cpp`: gerçekleme (8 dosya).

## Sistemde nerede durur

```
 tarayıcı / panel ---cookie--+
 CLI (deploy key) --Bearer---+--> request_user(request) --> User   --> billing, games, storage,
 OAuth istemcisi (MCP) token-+     (routes.cpp)                       rooms, worlds, plugins ...
 node: main'den imzalı ticket --+

 auth şunları çağırır:  Postgres (db)     mail (kodlar, uyarılar)   site (ayarlar, yerel kontrol, şartlar)
              limits (giriş hız sınırı)   network::homes (ticket, isteğin oyunu)
              oauth (token bitirme)   games (find_game)   billing tabloları (yalnız okuma)   libcurl (Google)
```

Kimler çağırır:

- Hemen her backend modülü, kimin istek yaptığını öğrenmek için `request_user`, limitleri öğrenmek için `find_plan` çağırır.
- `main.cpp` rotaları kaydeder (`add_routes`, `add_deploy_key_routes`, `second_factor::add_routes`).
- Kripto yardımcıları (`random_token`, `sha256_hex`, `hmac_sha256_hex`, imza, anahtar değişimi) oauth, network, peers, mail, worlds, billing ve diğerlerinde kullanılır.
- `site/site.cpp`, `create_admin` (kurulum sihirbazı) ve `set_everyone_unlimited` çağırır.
- `players` modülü, oyun oyuncuları için (hesap için değil) `normalize_email`, `hash_password`, `waste_password_check` kullanır.

## Dosya, içerik, bağlantı

| Dosya | İçinde ne var | Nerede okunur |
|---|---|---|
| `include/ansekai/auth/accounts.hpp` | `User`, `GoogleLogin`, hesap ve oturum fonksiyon bildirimleri | [bölüm 1](part-1.md#includeansekaiauthaccountshpp--hesap-ve-oturum-apisi) |
| `include/ansekai/auth/codes.hpp` | kod amaçları, `CodeTicket`, `CodeCheck`, `CodeResult` | [bölüm 1](part-1.md#includeansekaiauthcodeshpp--e-posta-kodu-apisi) |
| `include/ansekai/auth/crypto.hpp` | kripto bildirimleri, `SigningKeys` | [bölüm 1](part-1.md#includeansekaiauthcryptohpp--kriptografi-apisi) |
| `include/ansekai/auth/deploy_keys.hpp` | `deploy_user`, `add_deploy_key_routes`, dört scope | [bölüm 1](part-1.md#includeansekaiauthdeploy_keyshpp--deploy-anahtarı-apisi) |
| `include/ansekai/auth/google.hpp` | `GoogleProfile`, Google fonksiyonları | [bölüm 1](part-1.md#includeansekaiauthgooglehpp--google-apisi) |
| `include/ansekai/auth/plans.hpp` | `Plan`, `kSolo`, `kUnlimited`, plan fonksiyonları | [bölüm 1](part-1.md#includeansekaiauthplanshpp--plan-tablosu-apisi) |
| `include/ansekai/auth/plan_store.hpp` | `Refusal`, `Use`, plan tablosunun değişiklikleri | [bölüm 1](part-1.md#includeansekaiauthplan_storehpp--plan-tablosunun-değişiklikleri) |
| `include/ansekai/auth/routes.hpp` | `request_user`, `signed_in`, `check_password`, `known_device`, `is_json`, `refuse_held`, `add_routes` | [bölüm 1](part-1.md#includeansekaiauthrouteshpp--oturum-routeları-apisi-gerçekleme-2-bölümde) ve [bölüm 2](part-2.md#srcauthroutescpp--hesap-rotaları-oturum-yardımcıları-request_user) |
| `include/ansekai/auth/second_factor.hpp` | admin ikinci adımının `required`, `ticket_for`, `add_routes` | [bölüm 1](part-1.md#includeansekaiauthsecond_factorhpp--yönetici-ikinci-adım-apisi-gerçekleme-2-bölümde) |
| `src/auth/accounts.cpp` | Postgres'te hesaplar ve oturumlar, `normalize_email` | [bölüm 1](part-1.md#srcauthaccountscpp--postgreste-hesaplar-ve-oturumlar) |
| `src/auth/codes.cpp` | tek kullanımlık e-posta kodları (gönder, kontrol et, sahte ticket) | [bölüm 1](part-1.md#srcauthcodescpp--tek-kullanımlık-e-posta-kodları) |
| `src/auth/crypto.cpp` | OpenSSL yardımcıları, hash slotlarıyla Argon2id | [bölüm 1](part-1.md#srcauthcryptocpp--openssl-yardımcıları) |
| `src/auth/deploy_keys.cpp` | deploy anahtarları: izin listesi `kRoutes`, anahtar rotaları, `deploy_user` | [bölüm 1](part-1.md#srcauthdeploy_keyscpp--araçlar-için-anahtarlar) |
| `src/auth/google.cpp` | Google OAuth adresi ve koddan profile | [bölüm 1](part-1.md#srcauthgooglecpp--google-oauth-ile-giriş) |
| `src/auth/plans.cpp` | bellekteki planlar, `find_plan`, `check_limits`, `load_plans` | [bölüm 1](part-1.md#srcauthplanscpp--plan-tablosu) |
| `src/auth/plan_store.cpp` | plan yapmak, değiştirmek, durdurmak ve silmek, bir plan kimde var, diğer sunucular için planlar | [bölüm 1](part-1.md#srcauthplan_storecpp--plan-tablosunun-değişiklikleri) |
| `src/auth/routes.cpp` | tüm hesap HTTP rotaları, limiter, `request_user`, `refuse_held` | [bölüm 2](part-2.md#srcauthroutescpp--hesap-rotaları-oturum-yardımcıları-request_user) |
| `src/auth/second_factor.cpp` | admin için TOTP ve kurtarma kodları | [bölüm 2](part-2.md#srcauthsecond_factorcpp--admin-için-totp-ikinci-adımı) |

Diğer işe yarar bağlantılar: sabitler ve limitler tablosu ([bölüm 1](part-1.md#ayarlar-sabitler-ve-limitler), [bölüm 2](part-2.md#ayarlar-sabitler-ve-sınırlar)); tuzaklar ([bölüm 1](part-1.md#dikkat-edilecek-tuzaklar), [bölüm 2](part-2.md#dikkat-edilmesi-gerekenler)); değiştirme tarifleri ([bölüm 1](part-1.md#nasıl-değiştirilir), [bölüm 2](part-2.md#nasıl-değiştirilir)).

## Temel kavramlar

- **Oturum (session)**: `ansekai_session` cookie'sindeki rastgele token. Veritabanı yalnızca SHA-256 özetini tutar. Ömrü 30 gün.
- **Ticket**: Bir adım yarım kalmışken tarayıcının elinde tuttuğu rastgele token ("koda e-posta gönderildi, onunla geri gel"). Yalnızca özeti saklanır. Tek başına hiçbir şey açmaz.
- **Kod**: Gelen kutusundaki sekiz harf ve rakam. Kod e-postasına ve amacına bağlıdır (`purpose:email:code` özeti), bir kez çalışır ve 10 dakika yaşar. Bir ticket 5 yanlış deneme alır. Bir kod yaşarken bir e-postaya aynı amaçtan en fazla 5 posta gider; bundan sonra alınan bir ticket gelen kutusunda zaten duran postanın koduyla açılır.
- **Amaç (purpose)**: `sign_in`, `sign_up`, `reset`, `email`. Bir amacın kodu başka amacı açmaz.
- **Ham sır asla saklanmaz**: oturum, ticket, kod, deploy anahtarı, kurtarma kodu yalnızca SHA-256 olarak saklanır.
- **Alınmış ve boş e-posta için aynı cevap**: kimse hangi e-postaların hesabı olduğunu öğrenemez (`send_taken`, `send_nothing`, `waste_password_check`).
- **İkinci adım**: TOTP (RFC 6238) veya on kurtarma kodundan biri. Admin içindir; mail sunucusu gerekmez.
- **Deploy anahtarı**: `ansekai_dk_` artı 48 hex karakter; scope'lar `read`, `write`, `publish`, `delete`. Yalnızca `kRoutes` içindeki method ve yol çiftlerinde çalışır.
- **Hold**: Hesap `suspended` (bakabilir, değiştiremez) veya `banned` (her yerden çıkarılır) olabilir.
- **Plan**: Bir limit satırı. `unlimited` yalnızca kendi sunucusunu barındıranlar içindir.
- **Hash slot**: Argon2id 64 MiB ve bir çekirdek kullanır; bu yüzden aynı anda az sayıda çalışır, gerisi bir saniye bekler ve sonra `Busy` alır.

## Yeni gelen için okuma sırası

1. Bu sayfa, sonra [bölüm 1](part-1.md#baştan-sona-nasıl-çalışıyor) ve [bölüm 2](part-2.md#baştan-sona-nasıl-çalışır) içindeki "Baştan sona nasıl çalışıyor" kısmı.
2. Büyük resim için [`ARCHITECTURE.tr.md`](../../../backend/src/auth/ARCHITECTURE.tr.md).
3. `accounts.hpp` ve `accounts.cpp` (`User` kaydı ve oturum fonksiyonları).
4. `codes.cpp` (tek kullanımlık kodlar).
5. `routes.cpp`: `register_user`, `register_code`, `login`, `login_code` ile başla, sonra `request_user`.
6. `crypto.cpp` (özetleme ve slotlar).
7. `second_factor.cpp`, `deploy_keys.cpp`, `google.cpp`, `plans.cpp`, `plan_store.cpp`.
8. Bir şey değiştirmeden önce iki bölümdeki tuzak kısımları.
