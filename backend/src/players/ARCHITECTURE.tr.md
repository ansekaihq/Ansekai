# ARCHITECTURE: players (oyun oyuncuları, token'lar, geçit)

Önce kelimeler. **Ansekai** oyun backend'idir. **Tsunagi**, üzerine kurulduğu io_uring ağ motorudur. **Game** bir müşteri oyunudur; sahibi bir API anahtarı alır. **Player** bir oyunun kullanıcısıdır (e-posta ve parola, Google ya da misafir). **Session** giriş yapılmış durumdur; istemci onun **token**'ını tutar. **Module** oyunun bir özelliğidir (`auth`, `data`, `realtime`, `storage`, `cache`, `plugins`, `rooms`) ve bir **mode**'u vardır (`http`, `tcp`, `udp`, `websocket`, `webtransport`). **Link** TCP/UDP tarafıdır ([../link/ARCHITECTURE.tr.md](../link/ARCHITECTURE.tr.md)). **Node** oyun trafiğini çalıştıran sunucudur; **main** panel ve ana veritabanını tutar. Fonksiyon fonksiyon notlar: [guide/tr/backend-players/part-1.md](../../../guide/tr/backend-players/part-1.md). Dizin: [guide/tr/backend-players/README.md](../../../guide/tr/backend-players/README.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

## 1. Parçalar ve nasıl konuşurlar

```
 oyun istemcisi (HTTP, anahtar X-Ansekai-Key'de)   link sunucusu / WebSocket / WebTransport
        |                                                   |
        v                                                   v
  add_client_route sarmalayıcı (CPU scope + CORS)     link_call / socket_message
        |                                                   |
        v                                                   v
   http_call -> access_of -> find_access          find_access_by_id (oyun oturumdan biliniyor)
        \                                                  /
         '------------>  refused()  (geçit)  <------------'
                              |
          .-------------------+--------------------.
          v                                        v
   auth handler'ları (routes.cpp)          diğer modüller: data, realtime,
   register/login/guest/google/            plugins, storage, cache, rooms
   upgrade/me/logout                       (check_gate / request_access çağırırlar)
   forgot/reset/verify/email/confirm
          |                   codes.cpp: biletler ve kodlar ----> game_mail (mail kuyruğu)
          v
   players.cpp (SQL)  <---- tokens.cpp (imzala/kontrol)   google.cpp (ID token doğrula)
          |
          v
      veritabanı                    stopped.cpp: durdurulan oyunların haritası + link SessionTable
```

- `tokens.cpp`: byte'lar üzerinde saf fonksiyonlar (durum yok, veritabanı yok). Dört token tipini bilir.
- `google.cpp`: Google ID token'ını doğrular. Tek durumu, iki mutex'li bir anahtar önbelleğidir. Tek bir bloklayan ağ çağrısı vardır (curl).
- `players.cpp`: her fonksiyon bir `Database&` alır ve SQL çalıştırır. Kendi durumu yok.
- `codes.cpp`: bir posta kutusunun kimde olduğunu gösteren biletler ve kodlar. Maili sıraya koymak için `game_mail`'i, bir hesabı kapatmak için `players.cpp`'yi kullanır.
- `stopped.cpp`: durdurulan oyunların bellek haritası ve link `SessionTable`'a bir işaretçi.
- `routes.cpp`: HTTP route'ları, `refused` geçidi ve `link_call` mesaj yönlendirici. Birçok başka modülü tanıyan tek dosya budur.

## 2. Ana veri akışları

### 2.1 HTTP ile giriş

```
POST /api/players/login  {email, password}
  -> sarmalayıcı: usage::cpu::Scope, CORS
  -> http_call: JSON nesnesi + Content-Type? (yoksa 400 invalid_request)
  -> access_of: X-Ansekai-Key başlığı -> find_access (1 SQL)   (yok -> 401 invalid_key)
  -> refused(): stopped / sdk_access / sdk_off / overage / wrong_connection / hız sınırı
  -> login(): parola > 128? 401 -> adresin ve oyuncunun yanlış parolaları: doldu mu? 429 rate_limited
             -> verify_player (özet kontrolü, satır yoksa waste_password_check) -> doğru: denemeler geri verilir
  -> signed_in -> create_session: token_settings, issue_token ya da rastgele, sha256(token) INSERT
  -> plugin olayı player.signed_in
  -> with_protocol: X-Ansekai-Protocol başlıkları
  <- 200 {player, token, expiresAt}
```

### 2.2 Token kontrolü (session_player)

```
token
  nokta var mı? -> check_token (sorgusuz): Invalid -> Missing, Expired -> Expired
  SELECT player_sessions JOIN players WHERE token özeti AND game_id   (oyun kontrolü)
  satır yok -> Missing ; süresi dolmuş satır -> Expired ; yoksa Active
  last_seen_at 1 günden eskiyse -> UPDATE (günde bir)
```

### 2.3 Google ile giriş

```
idToken -> verify_google_token
   3 parçaya böl -> başlık alg RS256 + kid olmalı -> google_key(kid) -> RS256 doğrula
   -> iss, aud client_ids içinde, exp, email_verified, sub, email
-> google_tokens_used: ilk kullanım ya da 2 dakika içinde yeniden (yoksa 401 invalid_google_token)
-> google_player (en çok 2 tur): google_id ile bul | aynı e-postalı oyuncuyu devral (parolayı sil, close_access) | INSERT
   adresini kanıtlamış bir oyuncu yalnız Google o adresin yetkilisiyse devralınır
   yetkili, adresi emin de yapar (email_sure_at), emin olmadığı sürece her girişte
-> signed_in
```

### 2.4 Link üzerinden mesaj

```
{"method":"data.get","params":..,"token":..} -> link_call
  clients_stopped? 403 -> ayrıştır -> find_access_by_id -> refused -> modüle ver
  auth.* burada işlenir; bilinmeyen -> 404 unknown_method; istisna -> 500 server_error
```

### 2.5 Oyunu durdurma

```
oyun silindi / kilitlendi / hesap bekletildi
  -> stop_clients(game_id, until)  : map[game_id] = until ; SessionTable::remove_game (kilit dışında)
  -> sonra: link_call, WebSocket döngüsü, WebTransport döngüsü clients_stopped'a sorar -> kapatır
follow_hold(owner): sahibin tüm oyunları için tek SQL -> stop_clients ya da resume_clients
```

### 2.6 Bir posta kutusuna kod

```
forgot | verify | email
  -> geçit, adres ve IPv6 hattı başına sınırlar
  -> codes::ask: game_mail::code_account (yok -> 503 mail_off)
       tek transaction, aynı anda tek oyuncu (advisory lock)
         bir maile yer var mı? 10 dakikada 3, günde 10, sonra saatte bir
         INSERT player_codes (biletin özeti, kod asla; ours: mail bir Ansekai adresinden gider)
         game_mail::add_code: mail game_mails'te bekler
  <- 200 {ticket}, kimsede olmayan bir adres için de aynısı
     kanıtlanmış bir adres için verify: 409 already_verified, codes::again öyle derse bir bilet
reset | confirm {ticket, code}
  -> take_try: 5 denemeden biri, hiçbir şey karşılaştırılmadan önce
  -> right_code: bu oyuncunun hâlâ geçerli herhangi bir mailinin kodu: None, Right ya da Ours
  -> reset: yeni parola, adres kanıtlanır, close_access
     confirm: adres kanıtlanır, ya da hesap taşınır ve close_access(bu oturum kalır)
     Ours: adres emin de olur
  -> ilk seferinde plugin olayı player.verified
```

Bir adresin iki kanıtı vardır. `email_verified_at`, kod hangi yoldan gitmiş olursa olsun, oyuncunun oradan bir kod yazdığını söyler. `email_sure_at`, kodun bir Ansekai adresinden geldiğini ya da posta kutusunu Google'ın işlettiğini söyler. Fark, onu kimin taşıdığıdır: bir geliştiricinin mail hesabı geliştiricinin bir sunucusudur, bu yüzden oradan giden bir kod geliştirici için kanıttır. Ansekai adreslerini bütün oyunlar paylaşır, bu yüzden kodun oradan gönderdikleri yalnız emin bir adrese gider (`game_mail/order.cpp`).

Migration 206'dan önceki oyuncuların `email_sure_at`'i yoktur, kodlarının hangi yoldan gittiğini kimse bilemez. Google ile sonraki girişte ya da bir kod daha yazınca emin olurlar: `verify`, oyunun kodları bir Ansekai adresinden gittiği ve adres emin olmadığı sürece kanıtlanmış bir oyuncuya bir bilet daha verir (`codes::again`).

Bir hesabı kapatmanın tek yeri `close_access`'tir: `access_epoch` artar, oturumlar gider, biletler biter. `create_session` bir oturumu yalnız `access_epoch` hâlâ parolayla birlikte okunan sayıysa açar. Yani parola değişirken yolda olan bir giriş hiçbir şey açmaz.

## 3. Durum ve nerede durduğu

| Durum | Nerede | Not |
|---|---|---|
| players, player_sessions, player_codes, game_tokens, google_tokens_used, games, users, game_auth_methods, game_modules | veritabanı | oturum token'ı ve bilet yalnızca SHA-256 özeti olarak; kod saklanmaz; anahtarlar hex metin |
| durdurulan oyunlar haritası | bellek (`stopped.cpp`) | yeniden başlatmada kaybolur; yalnızca `follow_hold` kurar (unclear: açılışta her sahip için çağrılıp çağrılmadığı) |
| yakın zamanda kontrol edilen anahtarlar ve oyunları | bellek (`players.cpp`) | en çok 10000; `find_access` doldurur, hiçbir şey açmayan anahtarı unutur; `game_of_key` okur |
| link `SessionTable` işaretçisi | bellek, atomik | `add_routes` bir kez ayarlar |
| Google anahtar önbelleği | bellek (`google.cpp`) | süreç başına, yeniden çekilince değişir |
| e-posta hız sınırlayıcı | bellek, `email_checks` ve `code_checks` içinde fonksiyon-static `Limiter` | oyun ve IP başına, kodlar ayrıca IPv6 hattı başına |
| yanlış parolalar | bellek, `check_password` içinde fonksiyon-static `Guesses` ve `Limiter` | oyuncu başına ve oyun ile IP başına, yeniden başlatmada kaybolur |
| dosyalar | yok | |

## 4. Thread'ler ve kilitler

- HTTP route'ları `Blocking` route'tur: işçi thread'lerde çalışır. Tüm SQL `db::thread_connection()` kullanır, thread başına bir bağlantı. Olay döngüsünde kullanılmaz.
- `link_call`, link sunucusunun thread havuzunda (ve WebSocket/WebTransport handler'larında) çalışır; aynı kural.
- `players.cpp`: `checked_mutex` (paylaşımlı) yakın zamanda kontrol edilen anahtarların haritasını korur; sorgudan sonra alınır, sorgu sürerken tutulmaz.
- `stopped.cpp`: bir mutex haritayı korur; `remove_game` onun dışında çağrılır. Oturum tablosu işaretçisi atomiktir.
- `google.cpp`: `keys_mutex` önbelleği ve URL'yi korur. `fetch_mutex` aynı anda tek thread'in çekmesini sağlar; diğerleri onda bekler, sonra tekrar bakar. `fetch_keys` (curl, en çok 10 sn) `keys_mutex` tutulurken asla çağrılmaz. Kilit sırası: önce `fetch_mutex`, sonra `keys_mutex`.
- İki ilk `token_settings` çağrısı yarışabilir: `INSERT ... ON CONFLICT DO NOTHING`, sonra tekrar oku.
- İki ilk Google girişi yarışabilir: benzersizlik hatası `google_player` içinde bir tur daha attırır.
- `codes::ask`, transaction'ı bitene kadar oyunun, amacın ve oyuncunun bir advisory lock'unu tutar: birlikte gelen istekler birbirini sayar.
- `create_session` oyuncunun satırını `FOR SHARE` ile okur, `close_access` önce onu günceller. Bir oturum ya silinmek için oradadır ya da hiç açılmaz.
- Yeni bir parolanın özeti her transaction'ın dışında yapılır. Tek biletle gelen iki istek onu birlikte koyamaz: bileti bitiren devam eder.

## 5. Nasıl bozulur, nasıl toparlanır

- Veritabanı hatası: istisnalar yukarı çıkar. `link_call` içinde her istisna 500 `server_error` olur (stderr'e yazılır). HTTP'de `http_call` 500 ve üstü için `game_error` sayar.
- Google çökerse: eski anahtarlar kalır; `fetched` ve `expires` ileri itilir, her giriş yeniden çekmez (dakikada en çok bir). Hiç anahtar yoksa token'lar doğrulanamaz (401).
- Kötü token: asla istisna atmaz; `Invalid`/`Missing`/`Expired` olur.
- Yeniden başlatma: durdurma listesi boş (yukarıya bak); veritabanındaki oturumlar kalır; link oturumları link modülünde bellektedir ve kaybolur.
- Token tipi değişimi: eski token'lar geçerli kalır (`check_token` her tipi kabul eder); anahtarlar asla silinmez.
- Gönderebilen bir mail hesabı yok: `forgot`, `verify` ve `email` her adres için aynı biçimde 503 `mail_off` cevaplar.
- Bir Ansekai adresini bekleyen bir kod, adresler kapalıysa ya da adını kaybettiyse oyunun bağlı bir hesabına geçer. Bileti artık `ours` değildir, bu yüzden adresi kanıtlar ama emin yapmaz.
- Bilet ile kod arasında değişen bir hesap: biletin `access_epoch`'u eskidir ve `code_expired` cevaplar.

## 6. Güvenlik sınırları

Güvenilen: veritabanı içeriği, config, API anahtarı başlığı (herkese açıktır, yalnızca oyunu seçer). Güvenilmeyen: her istek gövdesi, her token, `X-Ansekai-SDK` başlığı (isimdir, kanıt değil), doğrulanana kadar Google token'ı.

Kontrol edilenler:
- Token'lar: JWT başlık metni birebir (`alg: none` yok), HMAC `CRYPTO_memcmp` ile karşılaştırılır, Ed25519 doğrulama, PASETO pre-auth kodlaması, `iss` = `ansekai`, `aud` = oyun id'si, `exp`. İmzalı token'ın ayrıca bir oturum satırı olmalı ve satır birleştirmesi oyun id'sini içerir.
- Parolalar: uzunluk 8 ile 128; özet `hash_password(password, game_id)` ile; yanlış e-posta ve yanlış parola için aynı hata; `waste_password_check` süreyi eşit tutar.
- Yanlış parolalar, her oyunda: bir oyuncu için bir adresten 15 dakikada 10, her yerden 50 olduktan sonra her adresten 3, bir oyun için bir adresten 50. Yalnızca yanlışlar sayılır.
- E-postalar: kayıt, yükseltme ve kod gönderen route'larda oyun ve IP başına saatte 100 sınır, kodlarda ayrıca IPv6 hattı başına 300.
- Kodlar: sekiz harf, 40 bit, biletin özetinden sunucunun anahtar dosyasından gelen bir anahtarla yapılır (`secrets::derived`). Veritabanında ne kod ne bilet vardır. Bir bilet için beş deneme; her biri kod karşılaştırılmadan önce alınır ve karşılaştırma sabit zamanlıdır. Oyuncusu olmayan bir adres de bilet alır ve `forgot` onun için de aynı cevabı verir.
- Kodlu mailler: bir oyuncu için bir türden 10 dakikada 3 ve günde 10. Kimsenin kanıtlamadığı bir adrese oyunun bütün mailleri birlikte sayılır. Bunun üstünde yeni bir parola için saatte bir tane kalır, yani kimse sorup durarak bir oyuncunun yolunu kapatamaz.
- Kimin kanıtı sayılır: geliştiricinin mail hesabından giden bir kod bir adresi asla emin yapmaz, adresin yetkilisi olmayan bir Google hesabı da. Geliştiricinin panelde koyduğu bir adres ne kanıtlanmış ne de emindir.
- Başka bir adres: parola, girişin sayaçlarıyla sorulur. Kanıtlanmış bir adres kendi koduyla onay verir ve değişikliği o mailden öğrenir. Parolası olmayan bir hesap önce adresini kanıtlar.
- Google: yalnızca `kid`'li RS256; issuer, audience listesi, süre, `email_verified`; token boyutu en çok 4096. Bir token bir oyunda bir kez giriş yapar (aynısı yalnızca 2 dakika boyunca yeniden kabul edilir). Google girişi, aynı e-postalı parolayla kayıtlı oyuncuyu devralır ve parolasını ve oturumlarını siler. Adresini kanıtlamış bir oyuncu yalnız o posta kutusunu Google işletiyorsa devralınır: `gmail.com` ya da `hd` iddiasındaki alan adı.
- Geçit sırası: durdurulmuş, sdk kapalı, motor SDK kapalı, limit aşımı (`auth`/`data` hariç), yanlış bağlantı, hız sınırı. Pahalı özet işlemi geçitten sonra gelir.
- Link anahtarları `config.insecure_link` yoksa yalnızca TLS üzerinden gider.
- CORS bilerek her origin'e açıktır (anahtarlar herkese açık).

## 7. Performans sınırları

- `find_access` her HTTP isteğinde bir SQL sorgusudur. Link de her mesajda bir `find_access_by_id` yapar.
- İmzalı token bir SQL araması (özet) tutar; yalnızca kötü imza bunu atlar.
- `game_of_key` paylaşımlı bir kilit altında bellekte aramadır, ağ thread'i çağırabilir.
- Google anahtar çekimi bir işçiyi en çok 10 sn bloklar ve `fetch_mutex` tutulur; diğer Google girişleri bekler.
- `delete_idle_guests` ifade başına bir oyunun 25 misafirini siler ve 3 saniye sonra durur, sonraki tick devam eder. Hata veren bir oyun başkasını bekletmez.
- `session_player` oyuncu başına günde en çok bir kez `last_seen_at` yazar.
- Oyun, modül ve IP başına hız sınırı oyunun `limits` JSON'undan gelir.

## 8. Nasıl test edilir

- `backend/tests/tokens_test.cpp`: `every_type_expires_on_time`, `zero_never_ends`, `other_games_and_changed_tokens_fail`, `a_forged_old_token_is_invalid`, `no_algorithm_tricks` (dört imzalı tip).
- `backend/tests/auth_test.cpp`: parola tarafı (`hash_password`, auth modülünde).
- `backend/tests/e2e/players.py`: `test_tokens`, `test_guests`, `test_google_players` (`google_keys_url` ile sahte anahtar sunucusu), `test_guest_cleanup`, `test_player_list`, `test_player_actions`, `test_player_data`.
- `backend/tests/e2e/game_mail.py`: `test_game_mail_reset`, `test_game_mail_addresses`, `test_game_mail_takeover`, `test_game_mail_sdks` (gerçek maillerle kodlar).
- `backend/tests/e2e/ready_mail.py`: `test_ready_mail_proof` (bağlı bir hesaptan gelen bir kanıt ve adresi emin yapan bir kod daha), `test_ready_mail_moves` (bağlı bir hesaba geçen bir kod).
- `backend/tests/e2e/security.py`: `test_player_guesses` (oyuncu ve adres başına yanlış parolalar) ve tek oyun anahtarıyla giriş seli diğer oyunları yavaşlatmamalı.
- Diğer e2e dosyaları route'ları kullanır (`games.py`, `clients.py`, `realtime.py`, `rooms.py`, `storage.py`, `connections.py`).

## 9. Nasıl eklenir / değiştirilir

- **Yeni giriş yöntemi.** Yöntem satırı ve sütun için yeni migration; `kAccessQuery`'de oku; `GameAccess`'e alan ekle ve `access_from`'da doldur; `google.cpp` gibi yeni doğrulayıcı dosya ve build'e ekle; `google_player` yanına depolama fonksiyonları; handler, `add_routes`'ta `POST /api/players/<name>` ve `link_call`'da `auth.<name>` dalı; CHANGELOG satırı.
- **Yeni token tipi.** `kTypes`'a ekle; `issue_token` ve `check_token`'a dal ekle (başlığı birebir karşılaştır, sabit zamanlı karşılaştır, `read_claims`); eski tipleri okunur tut.
- **Yeni geçit kuralı.** `refused`'u düzenle; ucuz kontroller hız sınırından önce; hata kodunu SDK'lara ekle.
- **Bir modülde yeni istemci route'u.** `add_client_route` kullan; handler'da `request_access`, `check_gate`, `name_protocol`, `request_token` çağır. Link için `link_call`'a dal ekle.
- **Oyunu yeni bir nedenle durdurmak.** `stop_clients` çağır; hesap geneli nedenlerde `follow_hold` içindeki SQL'i genişlet.
- **Bir hesabı açan ya da kapatan yeni bir şey.** Onu bir transaction içinde değiştir ve içinde `close_access` çağır, kalabilecek oturumun token'ıyla.
- **Bir adresi kanıtlayan yeni bir şey.** `email_verified_at`'i ayarla, `email_sure_at`'i yalnız yolda geliştiricinin hiçbir sunucusu yoksa. Adresi değiştiren şey ikisine de yeniden karar verir.
- **Bir kod için yeni bir amaç.** `codes.hpp`'de bir sabit, yeni bir migration'da `player_codes.purpose` CHECK'i, `code_checks` ve `codes::ask` ile bir handler ve `game_mail::code_words` içinde sözleri.
- Migration'lar yalnızca eklenir: yeni sütun, yeni migration numarası demektir.
