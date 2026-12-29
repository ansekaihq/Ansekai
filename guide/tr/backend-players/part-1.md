# backend-players — bölüm 1: oyuncular, token'lar, Google ile giriş, durdurulan oyunlar ve istemci route'ları

## Bu bölüm nedir

Ansekai, oyunlar için bir backend'dir. Oyun sahibi panelde bir "oyun" oluşturur ve bir API anahtarı alır. Oyunun istemcileri (oyuncuların makinelerindeki programlar) sunucuyla bu anahtarı kullanarak konuşur. Bu modül, hepsinin geçtiği ilk kapıdır. Altı iş yapar:

1. **Oyuncular.** Bir oyunun oyuncularını saklar (e-posta ile parola, Google hesabı veya misafir) ve onlar için "oturum" açar (oturum, giriş yapılmış durumdur; istemciye bir token olarak gösterilir).
2. **Token'lar.** İmzalı token'ları üretir ve doğrular (HS256 ile JWT, EdDSA ile JWT, PASETO v4 public veya düz rastgele bir "opaque" token).
3. **Google ile giriş.** Bir Google ID token'ını Google'ın açık anahtarlarıyla doğrular. Oyuncu hakkında Google'a hiç sormaz.
4. **Durdurulan oyunlar.** Hangi oyunların kesildiğini (silinmiş, kilitlenmiş veya hesabı askıda) hatırlar ve bağlı istemcilerini atar.
5. **İstemci route'ları ve geçit (gate).** `/api/players/*` ve `/api/link/*` HTTP route'larını ekler ve her modülün (data, realtime, storage, cache, plugins, rooms) pahalı bir iş yapmadan önce sorduğu "geçidi" (`refused`) tutar. Ayrıca link sunucusu (TCP/UDP), WebSocket ve WebTransport üzerinden gelen mesajları yönlendirir.
6. **Kodlar.** Parolasını unutan, adresini kanıtlamak isteyen ya da başka bir adrese geçen oyuncu maille bir kod alır. Bu bölüm bileti ve kodu yapar, maili [game_mail](../backend-game-mail/README.md) modülü gönderir.

Bilinmesi gereken kelimeler:
- **Ansekai**: bu backend'in tamamı.
- **Tsunagi**: sunucunun üzerine kurulduğu io_uring ağ motoru.
- **Kura**: nesne deposu (dosyalar).
- **main / node**: main sunucu paneli ve veritabanını tutar; node, oyun trafiğini çalıştıran diğer sunucudur.
- **module (modül)**: bir oyunun kendi ayarları olan bir özelliği: `auth`, `data`, `realtime`, `storage`, `cache`, `plugins`, `rooms`. Her birinin bir "mode"u (kipi) vardır (istemcinin onunla nasıl konuştuğu: `http`, `tcp`, `udp`, `websocket`, `webtransport`).
- **link**: sunucunun TCP/UDP tarafı (hızlı bir ikili yol). İstemci HTTPS üzerinden bir "link oturumu" ister, bir oturum kimliği (session id) ve bir anahtar alır, sonra TCP veya UDP üzerinden konuşur.
- **plugin (eklenti)**: oyun sahibinin yüklediği Luau kodu. Sunucuda çalışır. **Kumi** görsel/Luau betik sistemidir.
- **room (oda)**: birkaç oyunculu küçük bir maç. **home**: bir node'un ağdaki yeri.
- **Self packet**: link'in mühürlü bir paket türü; bu bölümün içinde kullanılmaz.

## Baştan sona nasıl çalışır

Bir istemci isteği, örneğin `POST /api/players/login`:

```
client --HTTP--> add_client_route wrapper (cpu scope + CORS)
                    -> http_call
                        -> parse JSON body, check Content-Type
                        -> access_of(): header X-Ansekai-Key -> find_access() (one SQL query)
                        -> refused(): the gate (stopped? sdk off? over limit? wrong connection? rate limit)
                        -> the handler (login / register_player / guest / google / upgrade / forgot / reset / verify / change_email / confirm)
                              -> players.cpp functions (SQL)
                              -> signed_in() -> create_session() -> token
                        -> with_protocol(): add X-Ansekai-Protocol headers
```

Aynı handler'lara link sunucusu ve soketler de ulaşır:

```
TCP/UDP/WebSocket/WebTransport message {"method":"auth.login","params":{...},"token":"..."}
   -> link_call(game_id, transport, ip, channel, message)
        -> clients_stopped(game_id)? answer 403 game_stopped
        -> find_access_by_id()  (the game is already known from the session)
        -> refused()  (same gate)
        -> data.* / realtime.* / plugins.* / storage.* / cache.* / rooms.* go to their module
        -> auth.* go to the handlers in this file
   -> {"status":..,"body":..} as text
```

Bir link oturumu açma:

```
POST /api/link/session (HTTPS only) -> open_link -> own_road -> refused -> link_session
   -> optional ML-KEM key exchange -> sessions.create -> answer {sessionId, key, ports...}
```

Unutulan bir parola:

```
POST /api/players/forgot {email}            -> {ticket}, kimsede olmayan bir adres için de aynısı
   -> code_checks -> codes::ask -> player_codes'ta satır + game_mails'te satır
kodlu mail gelir, oyuncu kodu oyuna yazar
POST /api/players/reset {ticket, code, password}
   -> codes::reset -> yeni parola, bütün oturumlar kapanır, adres kanıtlanmış olur
```

Durdurma listesi: bir oyun silindiğinde, kilitlendiğinde veya hesabı askıya alındığında `stop_clients` oyunu bellekte bir map'e koyar ve onun link oturumlarını kaldırır. Sonrasında `link_call`, WebSocket döngüsü ve WebTransport `clients_stopped` fonksiyonuna sorar ve bağlantıyı kapatır.

## Dosyalar

### `backend/include/ansekai/players/google.hpp` — Google token kontrolünün herkese açık yüzü

Küçük bir header. Yalnızca ihtiyacı olanı include eder. `google.cpp` içinde tanımlanan struct'ı ve iki fonksiyonu bildirir.

#### `struct GoogleAccount`
Geçerli bir Google token'ının bize söylediği şey: `id` ("subject"; e-posta değişse bile aynı kalır), `email`, `expires` (token'ın süresinin dolduğu an, Unix saniyesi) ve `authority` (posta kutusunu Google'ın kendisi işletiyorsa true; diğerlerinde yalnız birinin bir zamanlar ona sahip olduğunu bilir). `google_player`, `upgrade_guest_google` ve `google` route'u tarafından kullanılır.

#### `set_google_keys_url(std::string url)`
Google'ın açık anahtarlarının nereden okunacağını ayarlar. Testler bunu sahte bir sunucuya yönlendirir. `add_routes` tarafından `config.google_keys_url` ile bir kez çağrılır.

#### `verify_google_token(token, client_ids)`
Bir ID token'ı kontrol eder. Hesabı ya da boş bir optional döndürür. Ayrıntılar `google.cpp` içindedir.

### `backend/include/ansekai/players/players.hpp` — oyuncular, oturumlar ve oyun erişim kaydı için tipler ve fonksiyonlar

Merkezî header. Buradaki her şey `players.cpp` içinde gerçeklenir.

#### `struct Player`
`id`, `game_id`, `email` (misafir için boş), `guest` (e-posta sütunu NULL ise true), `verified` (oyuncu adresini kanıtladı) ve `access_epoch` (bir oturum yalnız bu hâlâ hesabın sayısıysa açılır). Özel yardımcı `player_from` ile oluşturulur.

#### `struct GameAccess`
Bir modül için "bir oyun anahtarının o oyun hakkında söylediği". `find_access` / `find_access_by_id` tarafından tek SQL sorgusuyla yüklenir ve sonra her istekte dolaştırılır. Alanlar:
- `game_id`; `email_password` (e-posta+parola ile giriş açık mı); `mode`, `delivery`, `encryption`, `key_exchange`: modülün ayarları (modülün satırı yoksa varsayılanlar: `http`, `reliable`, `chacha20_poly1305`, `tls`).
- `limits` (JSON metni) ve `settings` (JSON metni, modüle özgü).
- `sdk_access` (modül SDK çağrılarını içeri alır), `module` (istenen modülün adı).
- `exclusive` (diğer bağlantılar reddedilir), `web_sdk` (oyun Web SDK ile gelir, bu yüzden HTTP açık kalmalıdır), `stopped` (silinmiş veya hesap askıda), `guest`, `google`, `google_clients` (token'ları geçerli sayılan OAuth istemci kimlikleri).
- `browser_modes` (modül TCP/UDP'deyken bir tarayıcının kullanabileceği kipler; varsayılan `webtransport`, `websocket`), `sdks` (sahibin açtığı SDK'ler), `client_sdk` (çağıranın `X-Ansekai-SDK` header'ında belirttiği SDK, küçük harfle, tarayıcı için boş).

#### `struct TokenSettings`
Bir oyunun token'ı nasıl ürettiği: `type`, `days` (0 = hiç bitmez), `keys` (bir `TokenKeys`), `guest_days` (bu kadar süredir görülmeyen misafirler silinir; 0 onları tutar).

#### `struct NewSession`
`token` (istemci bunu saklar) ve `expires_at` (ISO 8601 UTC metni; hiç bitmiyorsa boş optional).

#### `struct PlayerRow`, `struct PlayerPage`
Panelin oyuncu listesi için bir satır ve bir sayfa. Satırda `id`, `email` (misafir için boş), `google` (oyuncunun bir Google kimliği varsa true), `created_at`, `last_sign_in_at` (hiç giriş yapmadıysa boş) `active_sessions` (henüz süresi dolmamış oturumların sayısı) ve `verified` (e-postasını kanıtladı) bulunur. Satırda parola bilgisi yoktur. Sayfada `total` (aramanın eşleşme sayısı) ile `all_players`, `signed_in`, `new_this_week` (tüm oyun için sayılar, aramadan etkilenmez) bulunur.

#### `enum class SessionState`
`Active`, `Missing` (hiç var olmadı veya çıkış yapıldı), `Expired`.

#### `enum class Upgrade`
`Done`, `EmailTaken`, `NotGuest` (oyuncunun zaten bir e-postası var). Misafir yükseltme fonksiyonlarının sonucu. `set_email` de kullanır; orada `NotGuest`, bu id'yle e-postası olan bir oyuncu yok demektir.

#### Fonksiyon bildirimleri
`find_access`, `game_of_key`, `find_access_by_id`, `create_player`, `create_guest`, `upgrade_guest`, `google_player`, `upgrade_guest_google`, `verify_player`, `token_settings`, `set_token_settings`, `set_guest_days`, `count_idle_guests`, `delete_idle_guests`, `list_players`, `delete_player`, `reset_sessions`, `player_by_email`, `has_password`, `set_email`, `reset_password`, `create_session`, `close_access`, `session_player`, `delete_session`, `sure_of`. Her biri `players.cpp` başlığı altında anlatılır.

### `backend/include/ansekai/players/codes.hpp`: kodların tipleri ve fonksiyonları

Her şey `ansekai::players::codes` namespace'indedir.

#### `kReset`, `kVerify`, `kChange`
Amaçlar: yeni bir parola, adresi kanıtlamak, başka bir adrese geçmek.

#### `struct Wish`
Bir biletin ne için istendiği: `purpose`, `game_id`, `player` (adres kimsede yoksa boş), `address` (kodun gittiği yer) ve `locale`.

#### `enum class Answer`
`Done`, `Wrong` (bir deneme daha var, ya da yok ve sonraki süresi doldu der), `Expired` (böyle bir bilet yok, çok eski, kullanılmış, denemesi bitmiş, ya da hesap o zamandan beri değişmiş), `Taken` (yeni adres bu arada başka bir oyuncunun).

#### `struct Done`, `struct Confirmed`
Oyuncunun id'siyle `reset`'in cevabı ve oyuncunun şimdiki haliyle `confirm`'in cevabı. `verified`, oyuncu ilk kez bir adres kanıtladıysa true'dur.

#### Bildirimler
`code_of`, `again`, `ask`, `reset`, `confirm`. `codes.cpp` içinde tanımlanır.

### `backend/include/ansekai/players/routes.hpp` — diğer modüllerin çağırabileceği şeyler

Paylaşılan kapıyı bildirir. Diğer modüller (data, realtime, storage, cache, plugins, rooms, network) anahtar kontrollerini yeniden yazmak yerine bunları çağırır. Config ve oturum tablosu router kadar uzun yaşamalıdır.

#### Bildirimler
`add_routes`, `link_session`, `add_client_route`, `client_cors`, `add_client_preflight`, `request_access`, `request_token`, `check_gate`, `name_protocol`, `link_call`, `socket_accept`, `socket_message`. Her biri için `routes.cpp` bölümüne bakın.

### `backend/include/ansekai/players/stopped.hpp` — durdurma listesi

`watch_sessions`, `stop_clients`, `resume_clients`, `clients_stopped`, `follow_hold` fonksiyonlarını bildirir. Tüm link header'ını include etmemek için `link::SessionTable` için ileri bildirim (forward declaration) yapar. `stopped.cpp` içinde tanımlanır.

### `backend/include/ansekai/players/tokens.hpp` — token tipleri ve fonksiyonları

#### `struct TokenKeys`
Ham baytlar (hex değil). `secret` HS256'yı imzalar. `private_key` ve `public_key` (Ed25519, her biri 32 bayt) EdDSA ve PASETO'yu imzalar.

#### `struct TokenClaims`
`game_id`, `player_id`, `session_id`, `issued_at` (Unix saniyesi), `expires_at` (0 = hiç bitmez). `issued_at` ve `expires_at` alanlarının varsayılan değeri yoktur, bu yüzden her zaman ayarlanmalıdır.

#### `enum class TokenCheck`
`Valid`, `Invalid` (bu oyun üretmemiş), `Expired` (bu oyun üretmiş, süre dolmuş).

#### Bildirimler
`make_token_keys`, `known_token_type`, `issue_token`, `signed_token`, `check_token`.

### `backend/src/players/google.cpp` — oyuncu başına Google'ı çağırmadan bir Google ID token'ını doğrulama

Sunucu Google'ın açık RSA anahtarlarını indirir, bellekte tutar ve her token'ın imzasını kendisi kontrol eder. Anahtarlar birkaç günde bir değişir; bu yüzden bilinmeyen bir anahtar kimliği (key id) yeniden indirmeyi tetikler (ama dakikada birden fazla değil).

#### Sabitler
- `kTimeoutSeconds` = 10: anahtar indirme için curl zaman aşımı.
- `kDefaultKeyLife` = 3600 sn: Google `max-age` vermediğinde anahtarların yaşam süresi.
- `kRefetchGap` = 60 sn: iki indirme arasındaki en kısa süre.
- `kRs256Header` = "RS256": kabul edilen tek algoritma.

#### Özel durum (private state)
`Keys` (anahtar kimliğinden `EVP_PKEY`'e map, ayrıca `expires` ve `fetched` zamanları, steady clock), `keys_mutex` (`keys` ve `keys_url`'yi korur), `fetch_mutex` (aynı anda tek indirme; diğerleri anahtar kilidinde değil bunun üzerinde bekler), global `keys`, `keys_url`.

#### `bytes(text)`
Bir string_view'ı OpenSSL için `const unsigned char*` türüne çevirir.

#### `decode(text)`
Base64url çözümü. Metinde `+`, `/` veya `=` varsa (URL biçiminde bulunmamalı) ya da uzunluğun mod 4'ü 1 ise boş optional döndürür. Dolguyu (padding) geri ekler, `EVP_DecodeBlock` çağırır, dolguyu kırpar. Token parçalarında ve anahtarın `n` ile `e` değerlerinde kullanılır. (Aynı kod `tokens.cpp` içinde de vardır; bunlar ayrı kopyalardır.)

#### `collect(...)`
curl yazma callback'i (write callback). Alınan baytları bir std::string'e ekler. Hem gövde hem header'lar için kullanılır.

#### `key_life(headers)`
Yanıt header'larından (küçük harfe çevrilmiş) `max-age=` değerini okur. Yoksa, sayı değilse veya <= 0 ise `kDefaultKeyLife` verir.

#### `rsa_key(modulus, exponent)`
OpenSSL 3 param API'siyle ham big-endian baytlardan bir RSA açık anahtarı kurar. Herhangi bir hatada null döndürür. Sonuç, silici olarak `EVP_PKEY_free` kullanan bir `shared_ptr<EVP_PKEY>`'dir.

#### `fetch_keys(url)`
Anahtar belgesini curl ile indirir (zaman aşımı var, sinyal yok), durumun 200 olmasını ve `keys` dizisi içeren bir JSON nesnesi olmasını şart koşar. `kty` = RSA olan ve `kid`'i boş olmayan her giriş için `n` ve `e` değerlerini çözer ve anahtarı kurar. Yeni bir `Keys` döndürür veya hata durumunda boş döner (ağ hatasında stderr'e bir hata satırı yazar). Bloklayan bir ağ çağrısıdır; `keys_mutex` tutulurken çağrılmamalıdır (ve çağrılmaz).

#### `cached_key(id, stale, may_refetch)`
`keys_mutex` altında: `stale` (şimdi >= expires) ve `may_refetch` (şimdi >= fetched + gap) değerlerini ayarlar, anahtarı veya null döndürür.

#### `google_key(id)`
Yeniden indirme mantığıyla arama. Hızlı yol: anahtar bulundu ve bayat değil. Aksi halde `fetch_mutex` alır, tekrar bakar (bu arada başka bir thread indirmiş olabilir), bulunmuş ve taze ise ya da hiçbir şey bayat değilse ve aralık geçmemişse döner. Aksi halde indirir. Başarıda önbellek değiştirilir. Başarısızlıkta eski anahtarlar kalır, `fetched` şimdiye ayarlanır ve `expires` en az şimdi + gap değerine itilir; böylece Google kesintisi her girişi bir indirmeye çevirmez. Anahtarı veya null döndürür.

#### `rs256_verify(key, data, signature)`
SHA-256 ile `EVP_DigestVerify`. Yalnızca başarıda true.

#### `set_google_keys_url(url)`
Herkese açık. `keys_mutex` altında URL'yi saklar ve önbelleği temizler (`keys = {}`), böylece sonraki token yeniden indirir. `add_routes` tarafından çağrılır.

#### `verify_google_token(token, client_ids)`
Herkese açık. Adımlar sırayla; başarısız olan her adım boş döndürür:
1. İstemci kimliği listesi boş olmamalıdır (Google'ı açık ama istemci kimliği olmayan bir oyun asla doğrulayamaz) ve token'da tam olarak iki nokta olmalıdır.
2. Header, payload ve imzayı çöz.
3. Header, `alg` == "RS256" ve boş olmayan bir `kid` içeren bir JSON nesnesi olmalıdır. (Yani `none` ve daha zayıf algoritmalar reddedilir.)
4. Anahtarı `google_key` ile al ve `header.payload` üzerindeki imzayı doğrula.
5. Claim'leri ayrıştır. `iss`, `https://accounts.google.com` veya `accounts.google.com` olmalıdır. `aud`, `client_ids` içinde bulunan bir string olmalıdır. `exp`, gelecekte bir tamsayı olmalıdır.
6. `email_verified` boolean true, `sub` ve `email` boş olmayan string olmalıdır. (Google, e-postası doğrulanmamış olabilecek başka alan adları da sunar.)
7. `authority`, `gmail.com` adresleri için ve alan adı `hd` iddiasında olan adresler için true'dur: o şirketin maillerini Google işletir. Bir Google hesabı, başka bir sağlayıcıda bir kez ve uzun zaman önce kontrol edilmiş bir adresi taşıyabilir.
`GoogleAccount{sub, email, exp, authority}` döndürür. Çağıranlar: `routes.cpp` içindeki `google_account`. Not: `nbf` veya `iat` kontrolü yoktur.

### `backend/src/players/stopped.cpp` — hangi oyunların kesildiği

Bellekte bir `stopped` map'i tutar: oyun kimliğinden "ne zamana kadar"a (boş optional = süresiz), `mutex` ile korunur. Yalnızca bellekte olduğu için yeniden başlatmadan sonra boştur; `follow_hold`, bir şey değiştiğinde bir hesap için onu yeniden kurar ("Dikkat edilecekler" bölümüne bakın). Ayrıca link `SessionTable`'a atomik bir `sessions` işaretçisi tutar.

#### `watch_sessions(table)`
Tablo işaretçisini saklar. `add_routes` içinden bir kez çağrılır. (Rooms modülünün farklı bir namespace içinde aynı adlı kendi fonksiyonu vardır.)

#### `stop_clients(game_id, until)`
Oyunu map'e koyar (eski bir girişin üzerine yazar), sonra `table->remove_game(game_id)` çağırır, böylece o oyunun TCP/UDP oturumları kaybolur. Kaldırma işlemi kilidin dışında yapılır. Çağıranlar: `games/routes.cpp` (oyun silindi), `network/homes.cpp` ve `follow_hold`.

#### `resume_clients(game_id)`
Oyunu map'ten siler. Yalnızca `follow_hold` çağırır.

#### `clients_stopped(game_id)`
Oyun map'teyse true. Süresi dolmuşsa onu siler ve false döndürür (tembel temizlik, lazy cleanup). `link_call`, `main.cpp` (WebSocket döngüsü) ve `webtransport/server.cpp` (oturum döngüsü) tarafından çağrılır.

#### `follow_hold(database, owner_id)`
Bir hesabın askı durumu değiştikten sonra çağrılır. Tek bir SQL sorgusu, sahibin silinmemiş her oyununu şunlarla listeler: şimdi durdurulmuş mu (hesap `status` değeri `active` değil ve `status_until` boş veya gelecekte), bitiş zamanı epoch saniyesi olarak (yoksa 0) ve oyunun kilitli olup olmadığı (`locked_at`). Her oyun için: kilitliyse süresiz durdurulur (`stop_clients(id)`); askıda değilse `resume_clients`; askıdaysa o zamana kadar durdurulur (zaman 0 ise süresiz). Çağıranlar: `network/homes.cpp`, `games/limit.cpp`, `site/users.cpp`.

### `backend/src/players/tokens.cpp` — imzalı token'ları üretme ve doğrulama

`kTypes` içinde listelenen dört token tipini gerçekler: `opaque`, `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public`. Opaque token burada üretilmez (rastgele metindir, `players.cpp` içinde üretilir).

#### Sabitler
`kSecretSize` 32, `kEdKeySize` 32, `kEdSignatureSize` 64, `kIssuer` "ansekai", `kPasetoHeader` "v4.public.", `kTypes`, `kHs256Header` ve `kEdDsaHeader` (JWT header'larının birebir JSON metni). Header'lar bütün metin olarak karşılaştırılır, böylece bir token kendi algoritmasını seçemez (klasik "alg: none" tuzağı).

#### `bytes`, `encode`, `decode`
`encode`, dolgusuz base64url'dür. `decode` onun katı tersidir (mantık `google.cpp` ile aynı).

#### `hmac(key, data)`
HMAC-SHA256, ham baytları döndürür.

#### `ed_sign(private_key, data)`
Ed25519 imzası. Hata olursa `std::runtime_error("token signing failed")` fırlatır.

#### `ed_verify(public_key, data, signature)`
Ed25519 doğrulaması. Her hatada false.

#### `put_length(out, value)`
64 bitlik little-endian bir sayı ekler. `pre_auth` tarafından kullanılır.

#### `pre_auth(parts)`
PASETO "ön kimlik doğrulama kodlaması" (pre-authentication encoding): parça sayısı, sonra her parça için uzunluğu ve baytları. Düz birleştirme yerine bunu imzalamak, baytların bir parçadan ötekine kayamamasını sağlar.

#### `iso_time(seconds)` / `read_iso_time(text)`
`YYYY-MM-DDTHH:MM:SS+00:00` biçimini üretir ve okur (PASETO metin zamanları kullanır). Okuyucu `sscanf` ve `timegm` kullanır; yalnızca `+00:00` kabul eder, aksi halde boş döndürür.

#### `read_claims(claims, game_id, now, expires)`
Ortak son kontrol: claim'ler bir nesne olmalı, `iss` "ansekai" olmalı, `aud` oyun kimliğine eşit olmalı ve `exp` varsa okunabilmiş olmalıdır. Sonra `exp <= now` ise süresi dolmuş sayılır. `exp` olmayan bir token hiç bitmez (imza zaten onu oyunun ürettiğini kanıtlar).

#### `check_jwt(token, keys, game_id, now)`
Tam olarak üç parça gerekir. Header metni, kodlanmış HS256 header'ına eşit olmalıdır (sonra HMAC, sabit zamanlı `CRYPTO_memcmp` ile karşılaştırılır) ya da kodlanmış EdDSA header'ına (sonra `ed_verify`). Başka her header Invalid'dir. Sonra payload ayrıştırılır, tamsayı `exp` okunur ve `read_claims` çağrılır.

#### `check_paseto(token, keys, game_id, now)`
`v4.public.` önekinden sonrasını çözer; 64 bayttan fazla olması gerekir; son 64 bayt imzadır, geri kalanı JSON mesajıdır. `pre_auth({header, message, "", ""})` üzerinden doğrular (footer ve implicit assertion boş). Sonra `exp` değerini metin zamanı olarak okur ve `read_claims` çağırır.

#### `make_token_keys()`
Rastgele 32 baytlık bir secret (`RAND_bytes`) ve bir Ed25519 çifti üretir. Hata olursa `runtime_error` fırlatır. Çağıran: bir oyun ilk kez anahtara ihtiyaç duyduğunda `token_settings`.

#### `known_token_type(type)`
Metin `kTypes` içindeyse true. Tipi ayarlayan panel route'unda kullanılır.

#### `issue_token(type, keys, claims)`
Payload: `iss`, `sub` (oyuncu), `aud` (oyun), `jti` (oturum kimliği), `iat` ve yalnızca `expires_at != 0` ise `exp`. PASETO: zamanlar ISO metnine dönüşür, mesaj artı imza `v4.public.` sonrasında base64url olarak kodlanır. JWT: HS256 ile (tip `jwt_hs256` ise) veya EdDSA ile (başka her tip metni, bu yüzden yalnızca bilinen bir tiple çağırın) `header.payload.signature`. `opaque` için çağırmayın.

#### `signed_token(token)`
Yalnızca "bir nokta içerir". Opaque token'lar, `auth/crypto` içindeki `random_token` ile üretilir; bu hex metin verir (rastgele baytların hex hali), bu yüzden hiç nokta içermez.

#### `check_token(token, keys, game_id, now)`
Token `v4.public.` ile başlıyorsa `check_paseto`'ya, aksi halde `check_jwt`'ye gider. Not: kontrol her tip için çalışır, bu yüzden tip değişikliğinden önce üretilmiş token'lar geçerli kalır.

### `backend/src/players/players.cpp` — oyuncular veritabanı katmanı

Tüm fonksiyonlar bir `Database&` (bir bağlantı) alır. Çoğu tek bir SQL ifadesidir. Kullanılan tablolar: `players`, `player_sessions`, `game_tokens`, `games`, `users`, `game_auth_methods`, `game_modules`.

#### Makrolar ve sabitler
- `ANSEKAI_ISO_TIME(column)`: bir zaman damgasını UTC'de `YYYY-MM-DDTHH:MM:SSZ` olarak biçimlendiren SQL metni.
- `kTokenSize` 32, `kSessionIdSize` 16: `random_token`'a verilen boyutlar.
- `kSecondsInDay`, `kExpiredLife` "30 days": bir oyuncunun süresi dolmuş oturumları, sonraki girişte bundan eskiyse silinir.
- `kGuestBatch` 25: ifade başına silinen misafir sayısı. Kayıtları dolu olanların her biri biraz sürer ve oyunlarının her yazması ifadeyi bekler. `kGuestTime` 3 sn: bir süpürme bundan sonra biter ve sonraki tick ile devam eder.
- `ANSEKAI_IDLE_GUEST(days)`: SQL koşulu: e-posta yok ve `last_seen_at`, `created_at` ile oyunun `guests_from` değerlerinden en yenisi `days` günden eski.
- `kMaxCheckedKeys` 10000: `game_of_key`'in aynı anda bilebileceği anahtarlar.
- `kAccessQuery`: bir `GameAccess` kuran büyük select. games, sahip kullanıcı, üç auth-method satırı (`email_password`, `guest`, `google`) ve `$2` için modül satırını birleştirir (join); `{}` WHERE ile değiştirilir. `stopped` için `games/games.hpp` içindeki `ANSEKAI_GAME_STOPPED("g","u")` kullanılır. (Çift süslü parantezler `std::format` içindir.)

#### `checked_mutex`, `checked_keys` (özel)
Bu sunucuda yakın zamanda bir oyun açmış anahtarlar, her biri oyununun id'siyle; bir `std::shared_mutex` arkasında.

#### `ANSEKAI_PLAYER`, `player_from(row)` (özel)
SQL olarak bir `Player`'ın sütunları ve onların bir satırından `Player`'a; NULL e-posta misafir demektir.

#### `to_hex`, `from_hex` (özel)
İkili anahtarlar `game_tokens` içinde hex metni olarak saklanır. `from_hex` `std::stoi` kullanır, bu yüzden bozuk hex fırlatır (yalnızca kendi verimiz okunur).

#### `access_from(rows, module)` (özel)
Boş satırlar boş sonuç verir. Aksi halde `usage::cpu::charge(game_id)` çağırır ("oyununu bir anahtardan öğrenen iş, bundan sonra o oyun için sayılır"), struct'ı doldurur ve `browser_modes`, `sdks`, `google_clients` virgüllü listelerini `views::split` ile böler. Sınır durumu: boş bir liste tek bir boş string elemanı olur (C++ range'lerinde boş metni bölmek hiçbir şey vermez, bu yüzden (belirsiz: boş bir listenin sıfır mı bir mi eleman verdiği; önemliyse boş string üzerinde `std::views::split` kontrol edilmeli)).

#### `find_access(database, api_key, module)`
Anahtarla erişim (`g.api_key = $1`). Hiçbir oyunda bu anahtar yoksa boş döndürür. ASCII dışında harfi olan bir anahtar anahtar değildir, veritabanına sorulmaz. Sorgudan sonra anahtarı oyunuyla `checked_keys` içinde hatırlar, hiçbir şey açmadıysa unutur; `kMaxCheckedKeys` üstünde onun için başka bir anahtar çıkar. Çağıranlar: `access_of`, `socket_accept`.

#### `game_of_key(api_key)`
`find_access`'in burada yakın zamanda kontrol ettiği bir anahtarın oyunu, başkası için boş. Paylaşımlı bir kilit altında yalnızca belleği okur, bu yüzden bir ağ thread'i çağırabilir. HTTP sunucusu işlerini bununla sıraya koyar (`Sockets::game_of`); hiçbir kapıyı açmaz, her istek yine `find_access`'ten geçer.

#### `find_access_by_id(database, game_id, module)`
Aynısı oyun kimliğiyle. Bir oturum oyunu zaten bildiğinde kullanılır: `link_call`, plugins, storage, rooms, loops.

#### `create_player(database, game_id, email, password)`
Hash'lenmiş parolayla INSERT (`hash_password(password, game_id)`). Benzersizlik ihlali (e-posta bu oyunda zaten kullanılıyor) boş döndürür; diğer hatalar yeniden fırlatılır.

#### `create_guest(database, game_id)`
Yalnızca oyun kimliğiyle bir oyuncu ekler. Onu döndürür.

#### `upgrade_guest(...)`
`UPDATE players SET email, password_hash WHERE id AND game_id AND email IS NULL`. Hiçbir satır güncellenmezse `NotGuest`. Benzersizlik ihlali `EmailTaken` demektir. `Done` durumunda `player` doldurulur. Kimlik aynı kalır, bu yüzden kayıtlar ve dosyalar da kalır.

#### `google_player(database, game_id, account, created)`
Google ile giriş yap veya kaydol. En fazla iki kez döner (iki ilk girişin yarışından kurtulmak için):
1. `google_id` ile bul. Bulunursa: döndür. Google adresin yetkilisiyse ve adres hâlâ oyuncununkiyse, bundan sonra kanıtlanmış ve emin sayılır. Böylece `email_sure_at` gelmeden önceki bir oyuncu onu sonraki girişinde alır.
2. Bir transaction içinde, aynı e-postaya sahip ve Google kimliği olmayan bir oyuncuyu "sahiplen" (claim): `google_id`'yi ayarla, `password_hash = NULL` yap ve hesaba giren bütün yolları kapat (`close_access`). Adresini bir kodla kanıtlamış bir oyuncuyu yalnız o adresin yetkilisi sahiplenir. Neden (kod yorumundan): Google e-postayı doğruladı, bir kayıt doğrulamadı; yani biri başkasının adresini önce kaydetmiş olabilir.
3. Aksi halde yeni bir oyuncu INSERT et (`created = true`). Benzersizlik ihlalinde (bir yarış ya da e-posta başka bir Google hesabına sahip bir oyuncuda) bir kez daha dener; iki turdan sonra boş döndürür.
Boş sonucu route `409 email_taken` yapar.

#### `upgrade_guest_google(...)`
`upgrade_guest` gibi ama e-posta ve `google_id` ayarlar; Google adresin yetkilisiyse adres kanıtlanmış ve emin sayılır. Benzersizlik ihlali `EmailTaken` döndürür (route buna `google_taken` adını verir).

#### `sure_of(database, player_id)`
Adresi bir Ansekai adresinden gelen bir mail ya da Google mı kanıtladı (`email_sure_at`)? `verified` yalnız birinin kanıtladığını söyler, geliştiricinin mail hesabından giden bir kod da buna dahildir. O hesap geliştiricinin bir sunucusudur, bu yüzden sözü aynı hesaptan giden mailler için yeter. Bir Ansekai adresini bütün oyunlar paylaşır, bu yüzden kodun oradan gönderdikleri bunu ister. Çağıranlar: burada `google_player`, `codes.cpp`'de `again` ve `ask`. `game_mail` sütunu kendisi okur.

#### `verify_player(database, game_id, email, password)`
E-postaya göre seçer, özetin yanında hesabın `access_epoch`'uyla. Satır yoksa veya satırda parola yoksa (bir Google oyuncusu, adresini geliştiricinin değiştirdiği de), süre aynı olsun ve kimse hangi e-postaların var olduğunu öğrenemesin diye `waste_password_check` çalıştırır ve boş döndürür. Aksi halde `verify_password`; false ise boş döndürür.

#### `token_settings(database, game_id)`
`game_tokens` tablosunu okur. Satır yoksa anahtar üretir, `ON CONFLICT DO NOTHING` ile INSERT eder (iki ilk çağrı yarışabilir) ve tekrar okur. Tipi, günleri, anahtarları (hex'ten çözülmüş) ve misafir günlerini döndürür. Yan etki: okuma yazabilir. Çağıranlar: `create_session`, `session_player`, panel kodu, storage (dosya linklerini imzalamak için `keys.secret` kullanır), realtime (bilet/ticket için secret).

#### `set_guest_days`, `set_token_settings`
İkisi de önce `token_settings` çağırır (satırın var olduğundan emin olmak için), sonra UPDATE eder. Değerleri kontrol etmezler; sahip ve aralık kontrolleri `games/modules.cpp` ve `games/routes.cpp` içindedir.

#### `count_idle_guests(database, game_id, days)`
Bu günlerle yapılacak bir temizliğin sileceği misafirlerin sayısı (panel önizlemesi). Önce `token_settings` çağırır, bu yüzden yan etki olarak oyunun anahtar satırını oluşturabilir.

#### `delete_rows(database, game_id, condition, value)` (özel)
Bir oyunun, bir koşulun adlandırdığı oyuncularını tek transaction içinde siler. Oyuncu verisinin her yazımı gibi önce oyunun sayıları için sıraya girer (`data::line_up`) ve başka bir transaction ile ters sırada karşılaştıysa yeniden çalışır (`db::again_on_deadlock`). Önbelleğin key'leri satır tanımaz, bu yüzden her biri için onları `cache::drop_player` unutur: süresi olmayan bir key sonsuza kadar kalırdı. Oyuncunun aldığı maillerin altındaki linkler (`mail_links`) e-postasını bilir ve aynı ifadede gider. Giden satırları verir.

#### `delete_idle_guests(database)`
Bir tick tarafından çalıştırılır (`main.cpp`, "guests" adımı). Önce, temizliği açık olan ve şu anda durdurulmuş oyunlar için `guests_from = now()` ayarlar, böylece misafirlerinin günleri oyun döndüğünde yeniden başlar. Sonra boşta misafiri olan oyunları rastgele bir sırayla gezer ve onları `delete_rows` ile `kGuestBatch`'er siler. Hata veren bir oyun log'a yazılır ve başkasını bekletmez, veritabanına ulaşılamıyorsa süpürme biter. İlişkili satırlar veritabanı üzerinden gider (oturumlar, kayıtlar, dosyalar, odalardaki koltuklar cascade/trigger ile; kod yorumu trigger'ların baytları plana geri verdiğini söyler). Misafirler bitmeden `kGuestTime` dolduysa false döndürür, `main.cpp` onu sonraki tick ile yeniden çağırır.

#### `account_of(database, game_id)`
Bir oyunun ait olduğu hesap, bu sunucuda böyle bir oyun yoksa boş.

#### `list_players(database, game_id, search, offset, limit)`
Aramadaki `%`, `_` ve `\` karakterlerini düz metin olsun diye kaçırır (escape), `ILIKE` kullanır. Misafirler boş e-posta olarak eşleşir (yani boş bir arama onları bulur). Toplamı, oyun genelindeki üç sayıyı ve en yeni önce sıralı sayfayı, her oyuncunun e-postasını kanıtlayıp kanıtlamadığıyla alır. Bir oturum, `expires_at` NULL ise veya gelecekteyse aktif sayılır. Çağıran: `games/routes.cpp` (panel route'u). MCP aracı `list_players` bunu doğrudan çağırmaz: `/api/game/players` HTTP route'unu çağırır.

#### `delete_player`, `reset_sessions`
`delete_rows` ile, oyun kontrolüyle sil (bir satır gitti mi diye döndürür). `reset_sessions` bir transaction içinde oyuncunun bu oyunda var olduğunu kontrol eder, sonra `close_access` çağırır.

#### `close_access(database, player_id, keep_token)`
Bir hesaba şu anda açık olan her yolu kapatır: `access_epoch` artar, `keep_token`'ınki dışındaki oturumlar gider ve kodlarının biletleri biter. Biletler silinmez, kapatılır; çünkü bir günün mailleri onlardan sayılır. Önce sayı artar: yolda olan bir giriş satırı okumak için tutar, yani oturumu ya silinmek için oradadır ya da yeni sayıyı bulur ve hiç açmaz. Hesabın neyle açıldığını değiştiren transaction'ın içinde çağırın. Çağıranlar: `google_player`, `reset_sessions`, `set_email`, `reset_password` ve `codes.cpp` içindeki `reset` ile `confirm`.

#### `player_by_email(database, game_id, email)`, `has_password(database, player_id)`
Bir adresin oyuncusu, parola hakkında bir şey kontrol edilmez. Ve bir oyuncunun parolası olup olmadığı: Google'lı birinin olmayabilir.

#### `set_email(database, game_id, player_id, email)`
Posta kutusunu kaybeden ya da adresini yanlış yazan bir oyuncuyu başka bir adrese koyar. Panel çağırır (`games/routes.cpp`). Yeni adresi kimse kanıtlamamıştır, bu yüzden `email_verified_at` ve `email_sure_at` gider, Google hesabı çıkarılır ve `close_access` bütün oturumları bitirir. Yalnız Google'ı olan bir hesap hiçbir şey açmayan boş bir parola alır; yenisi yeni adrese giden bir kodla ya da geliştiriciden gelir. Oyunda e-postası olan böyle bir oyuncu yoksa `NotGuest`, adres birindeyse `EmailTaken`.

#### `reset_password(database, game_id, player_id, password)`
Önce hash'ler (yavaş, transaction dışında), sonra bir transaction içinde yalnızca e-postası olan oyuncuları günceller (bir misafirin parolası işe yaramaz) ve `close_access` çağırır. Böyle bir oyuncu yoksa false.

#### `create_session(database, player)`
Oyunun token ayarlarını okur. `expires` hesaplar (hiç bitmiyorsa 0). Token: `opaque` için rastgele, aksi halde rastgele bir oturum kimliğiyle `issue_token`. Bu oyuncunun 30 günden önce süresi dolmuş oturumlarını siler ("geç kalan bir istemci bilinmiyor değil, süresi doldu mesajını duysun diye"). Token'ın SHA-256 hash'ini ekler (ham token asla saklanmaz), ama yalnız `access_epoch` hâlâ `player`'ınkiyse. Aynı ifadede oyuncunun satırı `FOR SHARE` ile okunur, böylece hesabın bir değişikliği oturum kapatılmak için orada olana kadar bekler. `last_sign_in_at` ve `last_seen_at` değerlerini günceller. Token'ı ve bitiş metnini döndürür; oyuncu okunduğundan beri hesap kapandıysa, örneğin yeni bir parolayla, hiçbir şey döndürmez.

#### `session_player(database, game_id, token, player)`
Boş token `Missing` verir. Token'da nokta varsa önce sorgu yapmadan `check_token` çalışır: Invalid `Missing`, Expired `Expired` verir. Sonra token hash'i, bu oyun kimliği için `players` ile birleştirilmiş `player_sessions` içinde aranır (böylece bir token yalnızca kendi oyununda çalışır). Satır yok: `Missing`. Süresi dolmuş satır: `Expired`. Aksi halde `player` doldurulur ve `last_seen_at` bir günden eskiyse güncellenir (gün sayılarıyla yapılan temizlik için günde bir yeterlidir ve çağrıların çoğundan bir yazmayı uzak tutar). `Active` döndürür.

#### `delete_session(database, game_id, token)`
Bu oyun için bu token hash'inin oturumunu siler. Çıkış (logout).

### `backend/src/players/codes.cpp`: biletler ve kodlar

Bilet oyun istemcisinin elindekidir, kod posta kutusuna gelir. Yalnız ikisi birlikte bir şey yapar. Mailin kendisini [game_mail](../backend-game-mail/part-2.md#senderhpp-ve-sendercpp-gönderen-thread) yazar ve gönderir.

#### Sabitler
- `kLetters`: birbirine benzeyenler olmadan 32 harf ve rakam (0, 1, I, O yok).
- `kCodeLetters` 8, `kTicketBytes` 32.
- `kMaxTries` 5: bir biletin denemeleri.
- `kLife` 60 dakika: istendiği andan sonra bir bilet ve kodu, maili olsun olmasın her adres için aynı. Mail 30 der, kalanı yolu içindir.
- `kMailsAtOnce` 3: on dakikada bir oyuncuya bir amaç için mailler. `kMailsADay` 10: sonra saatte bir.
- `kMaxTickets` 1000: bir adres ve amacın maili olmayan biletleri, en eskiler önce gider.

#### `letters_of(code)` (özel)
Bir oyuncunun yazdığı şey, kodun harfleri olarak. Küçük harf, boşluk ve tire olabilir. En çok 64 işarete bakılır.

#### `room_for(database, wish)` (özel)
Bu oyuncu şimdi bu türden bir mail daha alabilir mi. Son bir günün maili olan biletlerini sayar. Kimsenin kanıtlamadığı bir adrese ve yeni bir adrese oyunun bütün mailleri, ne için olurlarsa olsunlar ve kim isterse istesin, birlikte sayılır. Bu on tane bitince yeni bir parola için saatte bir tane kalır; böylece hiçbir yabancı, posta kutusunun sahibinin girmek için ihtiyaç duyduğunu tüketemez.

#### `take_try(database, game_id, ticket, purposes)` (özel)
Hiçbir şey karşılaştırılmadan önce, tek bir `UPDATE` ile biletin bir denemesini alır. Aynı anda gönderilen tahminlerin her biri bir tane alır, altıncı bir şey bulamaz. Bilet bu oyunun ve amacın olmalı, süresi dolmamış olmalı ve hesabın şimdiki `access_epoch`'unu taşımalıdır.

#### `enum class Match`, `right_code(database, player_id, purpose, address, what, to, typed)` (özel)
Kod doğru mu? Hâlâ geçerli bir mailin her kodu sayılır, oyuncu hangisini açtıysa. Hepsini sabit zamanda karşılaştırır (`auth::same_text`). Cevap bir `Match`'tir: `None`, `Right`, ya da bu kodun bileti `ours` taşıyorsa `Ours`; o mail bir Ansekai adresinden gelmiş ve geliştiricinin hiçbir sunucusundan geçmemiştir. `email_sure_at`'i yalnız `Ours` ayarlar.

#### `code_of(purpose, ticket_hash, address)`
Sekiz harf. Amaç, biletin özeti ve adres üzerinde, sunucunun anahtar dosyasından gelen kendine ait bir anahtarla (`secrets::derived("player codes")`) alınan bir HMAC-SHA256'nın 40 bitidir. Yani kod hiçbir tabloda yoktur ve iki kez gönderilen aynı mail aynı şeyi söyler. Anahtar dosyası yoksa boştur. Mail yazılırken `game_mail/sender.cpp` çağırır.

#### `again(database, player)`
Adresini kanıtlamış bir oyuncu onu bir kez daha kanıtlayabilir mi? Oyunun kodları şimdi bir Ansekai adresinden gidiyorsa (`code_account`) ve eldeki kanıt emin değilse (`sure_of`) evet. Daha önce kendi mail hesabından gönderip şimdi bir Ansekai adresi olan bir oyun içindir: oyuncuları hesaplarını korur ve bir kod daha yazar. Çağıran: `verify` route'u.

#### `ask(database, wish)`
Bir bilet yapar. Oyunun gönderebilen bir mail hesabı yoksa boştur. Tek transaction içinde ve aynı anda tek oyuncu için: maili olmayan biletlerin `kMaxTickets`'ten fazlası gider, `room_for` mail olup olmayacağına karar verir, satır `player_codes`'a girer ve `game_mail::add_code` maili sıraya koyar. Oyuncusu olmayan bir adres, mail gidemeyecek bir adres ve yeterince mail almış bir adres de bilet alır, yalnızca mailsiz. Hepsinin ömrü aynı `kLife` kadardır. Maili olmayan bir bilet, gelen kutusunda zaten duran bir mailin koduyla açılır. Kanıtlanmış bir adresten ayrılan değişiklik, hesabın ayrıldığı adrese ikinci bir mail sıraya koyar.

Satırdaki `ours`, mailin bir Ansekai adresinden gidip gitmediğini söyler. Mail sonradan oyunun bağlı bir hesabına geçerse `game_mail/sender.cpp`'deki `settle_ready` bunu geri alır. `add_code` adresin kanıtlanmış olup olmadığını da duyar; mailin günün hangi kısmını kullanabileceği ve nasıl göründüğü buna bağlıdır. Bir Ansekai adresi için orada yalnız emin bir adres kanıtlanmış sayılır.

#### `reset(database, game_id, ticket, code, password)`
Bir kodla yeni parola. Özet yalnız doğru bir kod için ve her transaction'ın dışında yapılır, zaman alır. Sonra tek transaction içinde bilet biter, parola konur ve `close_access` gerisini kapatır. Maili okuyan adresin sahibidir, bu yüzden adres kanıtlanmış olur, kod bir Ansekai adresinden geldiyse emin de olur. Kimse kanıtlamadan önce bağlanmış bir Google hesabı çıkarılır.

#### `confirm(database, player, token, ticket, code, current_code)`
Adresi kanıtlar ya da hesabı yenisine taşır. Bilet bu oyuncunun olmalıdır. Kanıtlanmış bir adresten taşınma iki posta kutusunun da kodunu ister. Değişiklik istendikten sonra kanıtlanan bir adrese sorulmamıştır, bu yüzden o değişiklik hiçbir yere varmaz. Taşınmadan sonra yalnız onu yapan oturum kalır. Adres bu arada birinin olduysa `Taken`.

Bir Ansekai adresinden gelen doğru bir kod `email_sure_at`'i de ayarlar. Bağlı bir hesaptan gelen kod emin bir adresi emin bırakır, ama taşınmadan sonra yeni adres emin değildir: onu bize kimse kanıtlamamıştır. Adresini daha önce kanıtlamış bir oyuncuda cevaptaki `verified` false kalır, böylece `player.verified` bir kez tetiklenir.

### `backend/src/players/routes.cpp` — istemci route'ları, geçit ve mesaj yönlendirici

Sabitler: `kBearer` "Bearer ", `kMinPasswordSize` 8, `kMaxPasswordSize` 128, `kMaxGoogleTokenSize` 4096, `kGoogleAgainSeconds` 120 (yanıtı kaybeden bir istemci Google token'ını bu süre boyunca yeniden gönderebilir), `kGuessWindow` 15 dakika ile `kGuessesFromOne` 10, `kGuessesFromAll` 50 ve `kGuessesFew` 3 (bir oyuncunun yanlış parolaları: bir adresten, her yerden ve ondan sonra her adrese kalan), `kGuessesOfAddress` (bir `limits::Rule`: bir adresin bir oyunda `kGuessWindow` içinde, hangi oyuncunun olursa olsun, 50 yanlış parolası), `kEmailChecks` (bir hız kuralı `limits::Rule`: kapsam aynı IP, pencere 3600 sn, 100 istek, `block_seconds` 0), `kCodesOfLine` (aynısı, kod isteyen bütün bir IPv6 hattı için 300 ile).

İsimsiz namespace içindeki her şey özeldir; dışa açık fonksiyonlar en alttadır.

#### `to_hex`, `from_hex` (özel)
Link yanıtı için hex yardımcıları. Buradaki `from_hex`, `from_chars` kullanır, tek uzunluğu ve bozuk karakterleri reddeder ve boş döndürür.

#### `algorithm_of(key_exchange)`
`ml_kem_512` / `ml_kem_768` değerlerini isme çevirir; başka her şey `ML-KEM-1024` verir.

#### `player_json(player)`
`{"id","email" (misafir için null),"guest","verified"}`.

#### `text_field(body, name)`
String alan veya boş (yanlış tipte asla fırlatmaz).

#### `sdk_of(request)`
`X-Ansekai-SDK` değerini alır (`godot/1.0.1` gibi), `/` öncesini tutar, küçük harfe çevirir.

#### `access_of(request, module)`
`X-Ansekai-Key` okur, thread'in bağlantısında `find_access` çağırır ve `client_sdk` ayarlar. Boş header boş sonuç verir.

#### `own_road(access, module)`
Yalnızca-plugin bağlantısı için (modül adı bir plugin anahtarıdır): oyunun o plugin modülü için kendi ayarı yoksa, genel `plugins` modülünün erişimi kullanılır. Aksi halde değişmez.

#### `bearer_token(request)`
`Authorization` içinde `Bearer ` sonrasındaki metin, ya da boş.

#### `signed_in(player, status)`
Bir oturum oluşturur ve verilen durumla `{player, token, expiresAt}` yanıtını verir (201 yeni, 200 eski). Giriş yoldayken hesap kapandıysa 401 `invalid_credentials`.

#### `email_checks(access, ip)`
Bir e-postanın var olup olmadığını söyleyen (register ve upgrade) ya da kod gönderen (`code_checks` üzerinden) route'lar için oyun ve IP başına hız sınırı: adres başına saatte 100 yanıt. İzin verildiğinde durum 0 döndürür; aksi halde `retryAfter` ve bir `Retry-After` header'ı olan bir hata. Fonksiyon-statik bir `Limiter` vardır.

#### `register_player(access, body, ip)`
`email_password` açık olmalıdır (değilse 403 `method_disabled`). E-postayı normalleştirir; boşsa 400 `invalid_email`; parola uzunluğu 8-128 değilse 400 `invalid_password`; sonra e-posta sınırı; `create_player`; boşsa 409 `email_taken`; `player.registered` plugin olayını tetikler; 201 yanıtlar.

#### `wait_for(seconds)`
`retryAfter` ve bir `Retry-After` header'ı olan 429 `rate_limited` yanıtı. Çağıranlar: `check_password`, `code_checks`.

#### `check_password(access, email, password, ip, refusal)`
Parola alan her yer buraya gelir: `login` ve `change_email`. 128'den uzun bir parola hemen 401 `invalid_credentials` verir (uzun bir parola yalnızca hash'i yavaşlatırdı). Ardından, kendi limiti olsun olmasın her oyunda, yanlış parolaları sayan iki sayaç gelir: adresin bu oyundaki denemeleri için statik bir `Limiter` (`kGuessesOfAddress`) ve oyuncu için statik bir `limits::Guesses` (`game id|email`). Biri dolduysa parola hash'i çalışmadan `wait_for` ile yanıt verilir. `verify_player`; yanlışsa 401 `invalid_credentials` (yanlış e-posta ve yanlış parola için aynı metin). Doğru parola iki denemeyi de geri verir, yani tek adresin arkasındaki birçok oyuncu istediği gibi girer. Oyuncuyu döndürür, ya da hiçbir şey, yanıt `refusal` içinde.

#### `login(access, body, ip)`
E-postalar kapalıysa 403 `method_disabled`. `check_password`, sonra `player.signed_in` tetikler ve `signed_in` üzerinden 200 yanıtlar.

#### `locale_of(body)`, `player_of(access, token, refusal)`, `code_fields(body, ticket, code)`, `wrong_code(answer)`
Bir mail için `tr` ya da `en`. Bir token'ın oyuncusu, ya da 401 `not_signed_in` / `token_expired`. Gövdedeki bilet ve kod; bu sunucunun yaptığından uzun olanlara bakılmaz. Bir `Answer`, 409 `email_taken`, 400 `wrong_code` ya da 400 `code_expired` olarak.

#### `code_checks(access, ip)`
Bir adresin ne kadar sık kod istediği: `email_checks` ve bütün IPv6 hattı için saatte 300 (`limits::line_of`).

#### `forgot(access, body, ip)`
403 `method_disabled`, 400 `invalid_email`, sınırlar, sonra yeni bir parola için `codes::ask`. Adresin bir oyuncusu olup olmadığı hiçbir yerde görünmez: her adres bir bilet alır. Oyunun gönderebilen bir mail hesabı yoksa 503 `mail_off`.

#### `reset(access, body)`
Bilet ve kodla yeni bir parola. Önce parolanın uzunluğu kontrol edilir, yani kısa bir parola deneme harcamaz. Adres ilk kez kanıtlandığında `player.verified` tetikler. `{}` yanıtlar ve oturum açmaz: yeni parolayı bilen onunla giriş yapar.

#### `verify(access, body, token, ip)`
Giriş yapmış oyuncu kendi adresine kod ister. Misafir için 409 `no_email`, 409 `already_verified`, mail gidemeyen bir adres için 400 `invalid_email`. Doğrulanmış bir oyuncu, `codes::again` yeni bir kanıtın bir işe yarayacağını söylediği sürece yine de bilet alır.

#### `change_email(access, body, token, ip)`
Yeni bir adrese kod ister. Oturum tek başına yetmez, kayıp bir telefon olabilir: yeni adres hakkında bir şey söylenmeden önce parola `check_password` ile kontrol edilir. Parolası olmayan bir hesap önce adresini kanıtlamalıdır (409 `verify_first`). Yeni adres birindeyse 409 `email_taken`. `{ticket, currentCode}` yanıtlar: hesabın ayrıldığı adres kendi koduyla onay vermeliyse `currentCode` true'dur.

#### `confirm(access, body, token)`
`verify` ya da `change_email`'in kodu, ikincisi için `currentCode` ile. `{player}` yanıtlar ve ilk seferinde `player.verified` tetikler.

#### `google_account(access, body)`
`idToken` okur (boş veya 4096 karakterden uzunsa boş), oyunun istemci kimlikleriyle doğrular ve e-postayı normalleştirir. Sonra token kullanılmış sayılır: hash'i (oyun kimliğiyle birlikte) token'ın süresi dolana kadar `google_tokens_used` tablosunda durur, süresi dolan satırlar silinir. Bir token bir kez giriş yapar; yanıtı kaybeden istemci için aynı token ilk kullanımdan sonra `kGoogleAgainSeconds` boyunca yeniden kabul edilir, sonrasında boş döner. Çağıranlar: `google`, `upgrade`.

#### `google(access, body)`
Google kapalıysa 403; 401 `invalid_google_token`; `google_player`; boşsa 409 `email_taken`; yeniyse `player.registered`, değilse `player.signed_in` tetikler; 201 veya 200.

#### `guest(access, body)`
Misafirler kapalıysa 403. Bir misafir oluşturur, `player.registered` tetikler, 201.

#### `upgrade(access, body, token, ip)`
Giriş yapmış bir misafir için. Gövdede Google için `idToken`, ya da e-posta ve parola bulunur. Yöntemin açık olduğunu kontrol eder, oturumu kontrol eder (401 `not_signed_in` / `token_expired`), sonra Google yolunu (hatalar: 401 `invalid_google_token`, 409 `google_taken`, 409 `not_a_guest`) veya e-posta yolunu (register ile aynı kontroller, e-posta sınırı, 409 `email_taken` / `not_a_guest`) izler. Başarıda yeni token olmadan `{player}` yanıtlar (oturum devam eder).

#### `me(access, token)`
`player_of`, `{player}` yanıtlar.

#### `logout(access, token)`
`delete_session`, `{}` yanıtlar. Kötü bir token için asla hata vermez.

#### `with_cors(response)`
`Access-Control-Allow-Origin: *` ve açığa çıkarılan header'lar listesini ekler. Oyun anahtarları herkese açıktır ve tarayıcı oyunları başka adreslerde çalışır, bu yüzden her origin'e izin verilir.

#### `preflight(request)`
`OPTIONS` isteğini 204 ile yanıtlar; izin verilen yöntemler `GET, POST, OPTIONS`, izin verilen header'lar listesi (`X-Ansekai-Key`, `X-Ansekai-SDK`, `X-Ansekai-Ticket`, `Range` dahil), max-age 86400.

#### `over_link(access)`
Modül kipi `tcp` veya `udp` ise true.

#### `browser_list(access)`
Tarayıcı kiplerinin virgüllü metni.

#### `with_protocol(response, access)`
Modül kipi `http` değilse `X-Ansekai-Protocol: <mode>` ekler. Link üzerindeyse ayrıca `X-Ansekai-Browser` ekler. Bu, istemciye modülün onu nerede istediğini söyler.

#### `wrong_connection(access, transport)`
Modül `exclusive` ise, transport boş değilse ve modül kipinden farklıysa true; iki istisna ile: oyun Web SDK ile geliyorsa HTTP'ye izin verilir ve modül TCP/UDP'deyken `browser_modes` içindeki bir tarayıcı transport'una izin verilir.

#### `refused(access, ip, transport)` — geçit
Şu sırayla kontrol eder ve ilk hatayı döndürür (durum 0 = izinli):
1. `access.stopped` 403 `game_stopped` verir.
2. `!sdk_access` 403 `sdk_disabled` verir.
3. İstemci SDK'si, sahibin kapattığı bir motor SDK'siyse (`games::engine_sdk`), isimle birlikte 403 `sdk_off`. (Header bir isimdir, kanıt değil; anahtar yine de içeri alır.)
4. `auth` ve `data` dışındaki bir modül, `usage::over_limit(game)` iken: 403 `overage_limit`. (Giriş ve kayıtlar çalışmaya devam eder; bunları plan öder.)
5. `wrong_connection` modülün protokolüyle (ve link'ler için tarayıcı listesiyle) 403 `wrong_connection` verir.
6. Oyunun hız sınırı: `limits` JSON'unu bir politikaya ayrıştırır, oyun+modül ve IP başına kontrol eder, `metrics::game_call` kaydeder. Bir ret, kendi durumunu ve kodunu verir; biliniyorsa `retryAfter` ve `Retry-After` ile.
Herkese açık sarmalayıcı: `check_gate`. "Bu, pahalı her şeyden önce gelir" (parola hash'i gibi).

#### `http_call(request, run)`
JSON route'ları için ortak HTTP yolu: JSON'u ayrıştır (nesne olmalı ve `Content-Type` JSON olmalı, yoksa 400 `invalid_request`), erişimi bul (401 `invalid_key`), geçit, handler'ı çalıştır, durum 500 veya üstündeyse `game_error` say, protokol header'larını ekle.

#### `http_token_call(request, run)`
Gövdesiz aynısı; handler'a bearer token'ı verir. `logout` ve `me` tarafından kullanılır.

#### `open_link(config, sessions, request)`
`POST /api/link/session`. Gövdeden `module` okur (varsayılan `auth`). Modül bilinen bir modül veya plugin anahtarı olmalı ve yalnızca-HTTP olmamalıdır (yoksa 400 `invalid_module`). Erişim `own_road` ile, geçit boş transport ile (bağlantı kontrolünü atlar), sonra `link_session`.

#### `link_session(config, sessions, request, access, session_game)` (herkese açık)
İstek güvenli değilse 403 `tls_required` ile reddeder, `config.insecure_link` açık değilse (anahtarlar açık metin olarak yolculuk etmemelidir). Modülün `key_exchange` değeri `tls` değilse gövde hex olarak `publicKey` taşımalıdır; `link::encapsulate` (ML-KEM) çalıştırır ve başarısızlıkta beklenen `keyExchange` adıyla 400 `invalid_public_key` yanıtlar. Bir link oturumu oluşturur (isteğin adresi ve bir oda oturumunun da sayıldığı `access` oyunuyla `sessions.create`; tablo ya da oyunun veya adresin payı doluysa gelen null sonuç `busy_response` verir). Bir odanın oturumunu `once` olarak işaretler, hareketleri bir kez gönderilir. Çağıranın IP'sini (`::ffff:` olmadan) `proven_ips` içine ekler. `sessionId`, `key`, `encryption`, `keyExchange`, `mode`, `tcpPort`, `udpPort` ve (ML-KEM ile) `ciphertext` içeren 201 yanıtlar; oturum anahtarı sonra `derive_key(secret, key)` ile değiştirilir. `session_game` bir oda anahtarı olabilir (`rooms.cpp` içinden bir soket anahtarıyla çağrılır).

#### `add_client_route(router, method, path, handler)`
Bir `usage::cpu::Scope` ve `with_cors` ile sarılmış Blocking bir route kaydeder (oyun bilinmeden önceki süre de sayılır), artı bir `OPTIONS` preflight. data, realtime, storage, plugins, network ve rooms tarafından kullanılır.

#### `client_cors(response)`, `add_client_preflight(router, path)`
Kendi başına yanıt veren streaming route'lar için herkese açık sarmalayıcılar.

#### `request_access(request, module)`, `request_token(request)`
`access_of` ve `bearer_token` için herkese açık sarmalayıcılar.

#### `check_gate`, `name_protocol`
`refused` ve `with_protocol` için herkese açık sarmalayıcılar.

#### `add_routes(router, config, sessions)`
`watch_sessions` ve `set_google_keys_url` çağırır, sonra şunları ekler: `POST /api/players/register`, `login`, `guest`, `google`, `upgrade`, `logout`, `GET /api/players/me`, `POST /api/players/forgot`, `reset`, `verify`, `email`, `confirm`, `POST /api/link/session` ve `GET /api/link/webtransport` (`{"webtransport": info}` yanıtlar; sunucuda yoksa null). Bu son route'ta anahtar, CORS sarmalayıcısı ve geçit yoktur.

#### `link_call(game_id, transport, ip, channel, message)`
Link sunucusundan, WebSocket'ten ve WebTransport'tan gelen mesajların yönlendiricisi. Oyun için bir CPU scope açar. Özel lambda `reply`, `{"status","body"}` kurar ve `protocol`, `browser`, `lane`, `files` alanlarını yalnızca ayarlıysa ekler (paketleri küçük tutar). Sıra: durdurulmuş oyun 403 verir; ayrıştır (400 `invalid_request`); `method` `module.name` gibi; erişimi kimlikle bul (rooms için `plugins` modülü, data, realtime, plugins, storage, cache için kendi modülü, yoksa `auth`; oyun yoksa 401 `invalid_key`); plugins için `call_access` ve `lane_of`; modül kipi transport'tan farklıysa yanıt doğru protokolü adlandırır; geçit (`realtime` için 403 ile kanalı temizler, böylece erişimini kaybeden bir istemci dinlemeyi bırakır); sonra `data`, `realtime`, `plugins`, `storage` (dosya yolunu ekler), `cache`, `rooms` `client_call` ya da `auth.*` yöntemlerine (`register`, `login`, `guest`, `google`, `upgrade`, `me`, `forgot`, `reset`, `verify`, `email`, `confirm`, `logout`) dağıtır; başka her şey 404 `unknown_method` verir. Her istisna yakalanır: stderr'e yazılır ve 500 `server_error` verilir. Not: `reply` içindeki `json::parse(response.body)`, JSON olmayan bir gövdede fırlatır. İlk `reply` çağrısı (durdurulmuş oyun) ve catch'in kendisi dışındaki her `reply` çağrısı `try` içindedir, yani böyle bir fırlatma 500 `server_error` olur. Çağıranlar: `main.cpp` (link sunucusunun mesaj handler'ı) ve `socket_message`.

#### `socket_accept(request, game_id)`
Bir WebSocket yükseltmesine (upgrade) karar verir. Tarayıcılar header ekleyemez, bu yüzden `module` ve `key` sorgu dizesinden gelir. Modül varsayılanı `realtime`'dır. Aynı modül kontrolleri, `own_road`, SDK adı, geçit (boş transport). Başarıda `game_id` ayarlar ve durum 0 döndürür. Çağıranlar: `main.cpp` (`ticket` sorgusu yoksa) ve WebTransport.

#### `socket_message(game_id, ip, channel, message, transport)`
`link_call`'u sarar: yanıt `{"id": <mesajın kimliği>, "reply": <link_call yanıtı>}` olur, böylece istemci yanıtları eşleştirebilir. Varsayılan transport `websocket`; WebTransport `webtransport` geçirir.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kMinPasswordSize` / `kMaxPasswordSize` | 8 / 128 | Parola uzunluğu aralığı (en büyük değer girişte de kontrol edilir) |
| `kMaxCheckedKeys` | 10000 | `game_of_key`'in aynı anda bildiği anahtarlar |
| `kMaxGoogleTokenSize` | 4096 | Kabul edilen en uzun Google ID token metni |
| `kGoogleAgainSeconds` | 120 | Kullanılmış bir Google token'ının yeniden gönderilebileceği süre |
| `kGuessWindow`, `kGuessesFromOne`, `kGuessesFromAll`, `kGuessesFew` | 15 dk, 10, 50, 3 | Bir oyuncunun bir adresten, her yerden ve ondan sonra her adresten yanlış parolaları |
| `kGuessesOfAddress` | IP ve oyun başına, 15 dk, 50 | Bir adresin bir oyundaki yanlış parolaları |
| `kEmailChecks` | IP başına, 3600 sn, 100 | Bir adresin saatte alabileceği, e-postalar hakkındaki yanıt sayısı (register, upgrade, kodlar) |
| `kCodesOfLine` | IPv6 hattı başına, 3600 sn, 300 | Bütün bir hattın isteyebileceği kodlar |
| `kCodeLetters`, `kMaxTries` | 8, 5 | Bir kodun harfleri, bir biletin denemeleri |
| `kLife` | 60 dk | Bir biletin ve kodunun ömrü, herkes için aynı |
| `kMailsAtOnce`, `kMailsADay` | 10 dk'da 3, 10 | Kodlu mailler, sonra saatte bir |
| `kBearer` | `Bearer ` | Authorization öneki |
| `kTokenSize` / `kSessionIdSize` | 32 / 16 | Rastgele opaque token ve JWT `jti` için boyutlar |
| `kExpiredLife` | 30 gün | Süresi dolmuş oturumlar, sonraki girişte temizlenmeden önce bu kadar kalır |
| `kGuestBatch`, `kGuestTime` | 25, 3 sn | İfade başına silinen misafir sayısı ve bir süpürmenin en çok ne kadar sürdüğü |
| `kSecretSize`, `kEdKeySize`, `kEdSignatureSize` | 32, 32, 64 | Anahtar ve imza boyutları |
| `kIssuer` | `ansekai` | Her token'ın `iss` değeri |
| `kTypes` | opaque, jwt_hs256, jwt_eddsa, paseto_v4_public | Token tipleri |
| `kTimeoutSeconds` (google) | 10 | Anahtar indirme zaman aşımı |
| `kDefaultKeyLife` / `kRefetchGap` | 3600 sn / 60 sn | Google anahtar önbellek ömrü ve yeniden indirme aralığı |
| `config.google_keys_url` | config'ten | Google'ın anahtarlarının okunduğu yer |
| `config.insecure_link` | config'ten | `/api/link/session` için düz HTTP'ye izin verir |
| `config.tcp_port`, `config.udp_port` | config'ten | İstemciye söylenen portlar |
| Header'lar | `X-Ansekai-Key`, `X-Ansekai-SDK`, `X-Ansekai-Protocol`, `X-Ansekai-Browser`, `X-Ansekai-Lane`, `X-Ansekai-Files`, `X-Ansekai-Ticket` | İstemci header'ları ve yanıtlar |
| Hata kodları | `invalid_key`, `invalid_request`, `method_disabled`, `invalid_email`, `invalid_password`, `email_taken`, `google_taken`, `not_a_guest`, `invalid_credentials`, `invalid_google_token`, `not_signed_in`, `token_expired`, `mail_off`, `wrong_code`, `code_expired`, `no_email`, `already_verified`, `verify_first`, `rate_limited`, `game_stopped`, `sdk_disabled`, `sdk_off`, `overage_limit`, `wrong_connection`, `tls_required`, `invalid_public_key`, `invalid_module`, `unknown_method`, `server_error` | İstemcilerin gördüğü şeyler |
| Tetiklenen plugin olayları | `player.registered`, `player.signed_in`, `player.verified` | Oyunun plugin'lerine gönderilir |

## Dikkat edilecekler

- **Durdurma listesi yalnızca bellektedir.** Yeniden başlatmadan sonra boştur. Yalnızca bir hesap için `follow_hold` çalıştığında yeniden kurulur. (belirsiz: başlangıçta her sahip için `follow_hold` çağrılıp çağrılmadığı; taranan dosyalarda başlangıçta bir çağıran bulunamadı.) `games/routes.cpp` içinde silinmiş bir oyun için `stop_clients` asla geri alınmaz (`resume_clients` yalnızca `follow_hold` içinde çağrılır).
- **`refused` sırası önemlidir.** Durdurma kontrolü ilk, hız sınırı sonuncudur; böylece durdurulmuş bir oyun hız bütçesi harcamaz. Parola hash'i geçidin arkasında kalmalıdır, `check_password` içinde yanlış parola sayaçlarının da arkasında.
- **`overage_limit`, `auth` ve `data` modüllerini bilerek atlar.** Bu modüllere düşünmeden pahalı iş eklemeyin.
- **Yanlış e-posta ve yanlış parola için aynı mesaj.** Böyle kalsın ve eksik e-postalar ile Google oyuncuları için `waste_password_check` korunsun; aksi halde zamanlama hangi e-postaların var olduğunu sızdırır.
- **Bir Google token'ı bir kez giriş yapar.** İstemci her girişte Google'dan yenisini alır; iki kez giriş yapan testlere iki token gerekir.
- **Google sahiplenme adımı.** Gerçek sahip Google ile girdiğinde bir parola kaydı iptal edilir (hash NULL olur, oturumlar silinir). Bu bilerek yapılmıştır. Bir kodla kanıtlanmış bir adresi yalnız o adresin yetkilisi alır.
- **`forgot` herkese aynı şeyi söyler.** Bir adresin oyuncusu olup olmadığını belli eden bir yanıt, gecikme ya da log satırı eklemeyin.
- **`verified` ile `sure` aynı değildir.** Bir Ansekai adresinden bir şey gönderen `sure_of`'a bakar, başka herkes `verified`'a. Oyun istemcisi yalnız `verified`'ı duyar.
- **Eski oyunculardan emin değiliz.** Migration 206 hiçbir şey doldurmaz: eski bir kodun hangi yoldan gittiğini artık kimse bilemez. Google ile bir giriş ya da bir kod daha bunu getirir.
- **Boş bir parola özeti hiçbir şey açmaz.** `set_email`, yalnız Google'ı olan bir hesapta boş bir metin bırakır. Yalnız NULL'a değil, `password_hash <> ''` koşuluna bakın.
- **Bir hesabın nasıl açıldığını değiştiren her şey** kendi transaction'ında `close_access` çağırır. Yeni bir oturum, kontrolle birlikte okunan `access_epoch`'u ister, bu yüzden aynı `Player`'ı iletin.
- **Token'lar tip değişikliğinden sonra geçerli kalır.** `check_token` her tipi kabul eder. `game_tokens` içindeki anahtarları asla silmeyin, yoksa eski token'lar başarısız olur.
- **Token'lar hash'lenmiş saklanır.** `player_sessions` içinde yalnızca `sha256_hex(token)` bulunur. İmzalı bir token'ın ayrıca bir satırı da olmalıdır, böylece logout ve reset onu gerçekten kapatır.
- **Base64url'ün iki kopyası var** (`google.cpp`, `tokens.cpp`). Bir hatayı ikisinde de düzeltin.
- **Anahtarlar bellekte bayt, veritabanında hex'tir.** Karıştırmak imzalamayı bozar.
- **`players.cpp` içindeki `from_hex` fırlatır** (bozuk hex için, `std::stoi`); `routes.cpp` içindeki boş döndürür.
- **`TokenClaims` alanlarının varsayılanı yok.** `expires_at` unutulursa anlamsız bir değer ve istenmeyen bir bitiş zamanı oluşur.
- **Thread bağlantısı.** Tüm kod `db::thread_connection()` kullanır; route'lar `Blocking`'dir, yani bunun geçerli olduğu worker thread'lerde çalışır. Olay döngüsünden (event loop) kullanmayın.
- **Google indirmesi bir worker'ı** `fetch_mutex` tutulurken 10 saniyeye kadar bloklar, bu yüzden diğer Google girişleri onu bekler.
- **`link_session`, oturumu oluşturduktan sonra `session->key` değerini değiştirir.** Bu yalnızca oturum kimliği yanıtla birlikte çıktığı için güvenlidir; oturum kimliğini daha erken yayımlamayın.
- **`add_routes` sırası:** `watch_sessions`, herhangi bir oyun durdurulmadan önce çalışmalıdır; aksi halde TCP/UDP oturumları kaldırılmaz.
- **Migration'lar bu projede yalnızca eklenir (append-only):** oyuncular için yeni bir sütun gerekiyorsa yeni bir migration numarası ekleyin, eskisini düzenlemeyin.

## Nasıl değiştirilir

**Yeni bir giriş yöntemi eklemek (örneğin Apple).**
1. `game_auth_methods` içine bir yöntem satırı ekleyin (yeni migration) ve `kAccessQuery` içinde (`players.cpp`) okuyun, sonra `players.hpp` içindeki `GameAccess`'e bir bool ve gerekli listeleri ekleyin ve `access_from` içinde doldurun.
2. `google.cpp` gibi bir doğrulayıcı ekleyin (`src/players` içinde yeni bir dosya, bir header ve dosyayı build listesine ekleyin).
3. `google_player` / `upgrade_guest_google` yanına saklama fonksiyonları ekleyin (yeni migration'da yeni sütun).
4. `routes.cpp` içinde `google` gibi bir handler ekleyin, `add_routes` içinde `POST /api/players/<name>` kaydedin ve `link_call` içinde bir `auth.<name>` dalı ekleyin.
5. Bir CHANGELOG satırı ekleyin ve paneli ve SDK'leri güncelleyin (diğer repolar).

**Bir kod için yeni bir amaç eklemek.**
1. `codes.hpp`'ye bir sabit ve yeni bir migration ile `player_codes` CHECK'ine amacı ekleyin.
2. `routes.cpp`'ye `code_checks` ve `codes::ask` ile bir handler, route'unu ve `link_call`'a `auth.<ad>` dalını ekleyin.
3. Kodun yaptığı işi `codes.cpp`'ye ekleyin: önce `take_try`, sonra `right_code`, sonra bileti bitiren tek bir transaction.
4. Maili ekleyin, bkz. [game_mail](../backend-game-mail/part-2.md#nasıl-değiştirilir).

**Yeni bir token tipi eklemek.**
1. Adını `tokens.cpp` içindeki `kTypes`'a ekleyin.
2. `issue_token` içine imzalama dalını ve `check_token` içine kontrol dalını ekleyin (`check_jwt`'yi izleyin: tam header karşılaştırması, sabit zamanlı karşılaştırma, sonra `read_claims`).
3. `known_token_type` bundan sonra panel route'unun onu kabul etmesini sağlar. Eski tipleri okunabilir tutun.

**Yeni bir geçit kuralı eklemek (bir istemciyi reddetmek için yeni bir sebep).**
`routes.cpp` içindeki `refused` fonksiyonunu düzenleyin. Ucuz kontrolleri hız sınırından önce koyun. Kural veriye ihtiyaç duyuyorsa `GameAccess`'e bir alan ve `kAccessQuery` içine SQL ekleyin, ve hata kodunu SDK'lere ekleyin.

**Bir modül için yeni bir istemci route'u eklemek.**
Modülün kendi `add_routes` fonksiyonundan `ansekai::players::add_client_route(router, "POST", path, handler)` çağırın. Handler içinde `request_access(request, "<module>")` kullanın, sonra `check_gate` ve `name_protocol`, oyuncu token'ı için `request_token`. Link için `link_call` içine bir `<module>_call` bayrağı ve dalı ekleyin ve modül adını `find_access_by_id`'ye geçirin.

**Bir oyunu yeni bir sebeple durdurmak veya devam ettirmek.**
Sebep başladığında `stop_clients(game_id, until)` çağırın. Hesap genelinde bir sebep için, durdurma veya devam ettirme kararını tek bir yer versin diye `follow_hold` içindeki SQL'i genişletin.
