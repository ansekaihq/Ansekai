# backend-players: modül dizini

## Bu modül nedir

Ansekai, oyunlar için bir backend'dir. Oyun sahibi panelde bir "oyun" açar ve bir API anahtarı alır. Oyunun istemcileri (oyuncuların bilgisayarındaki programlar) bu anahtarla sunucuyla konuşur. Bu modül (`backend/src/players` ve `backend/include/ansekai/players`) hepsinin geçtiği ilk kapıdır.

Altı iş yapar:
1. Bir oyunun **oyuncularını** saklar (e-posta ve parola, Google ya da misafir) ve onlar için **oturum** açar.
2. İmzalı **token** üretir ve kontrol eder (JWT HS256, JWT EdDSA, PASETO v4 public ya da rastgele "opaque").
3. **Google ID token**'larını Google'ın açık anahtarlarıyla doğrular.
4. **Durdurulmuş oyunları** (silinmiş, kilitli, hesabı bekletilen) hatırlar ve bağlı istemcilerini atar.
5. **İstemci route'larını** (`/api/players/*`, `/api/link/*`) ve her modülün önce sorduğu **geçidi** (`refused`) tutar.
6. Posta kutularına **kod** gönderir: unutulan bir parola için, bir adresi kanıtlamak için ve başka bir adrese geçmek için. Mailler [game_mail](../backend-game-mail/README.md) üzerinden gider.

Proje kelimeleri: **Tsunagi** io_uring tabanlı ağ motorudur. **Kura** nesne deposudur. **main**, panelin ve veritabanının olduğu sunucudur; **node** oyun trafiğini çalıştırır. **Modül**, oyunun bir özelliğidir (`auth`, `data`, `realtime`, `storage`, `cache`, `plugins`, `rooms`). **link**, TCP/UDP yoludur. **Room** küçük bir maçtır. **Plugin**, oyun sahibinin Luau kodudur; **Kumi** görsel/Luau betik sistemidir.

## Sistemdeki yeri

- Çağıranlar: oyun istemcileri (HTTP), link sunucusu, WebSocket ve WebTransport kodu (`main.cpp`, `webtransport/server.cpp`) ve `games/`, `site/`, `network/` içindeki panel route'ları.
- Çağırdıkları: veritabanı, `auth/crypto` (parola özeti, rastgele token), `game_mail` (kodlu bir maili sıraya koyar), `site/secrets` (kodların anahtarı), `limits` (hız sınırı), `usage` (CPU yazımı, limit aşımı), `metrics`; link mesajlarını yönlendirirken `data`, `realtime`, `plugins`, `storage`, `cache`, `rooms` modülleri.
- Diğer modüller, bir anahtarın oyununu bulmak (`request_access`, `find_access_by_id`) ve geçitten geçmek (`check_gate`) için bunu çağırır.

## Dosyalar

| Dosya | Ne tutar | Bölüm ve bağlantı |
|---|---|---|
| `include/ansekai/players/google.hpp` | `GoogleAccount`, `set_google_keys_url`, `verify_google_token` | [part-1](part-1.md#backendincludeansekaiplayersgooglehpp--google-token-kontrolünün-herkese-açık-yüzü) |
| `include/ansekai/players/players.hpp` | `Player`, `GameAccess`, `TokenSettings`, oturum ve liste tipleri, oyuncu fonksiyonları | [part-1](part-1.md#backendincludeansekaiplayersplayershpp--oyuncular-oturumlar-ve-oyun-erişim-kaydı-için-tipler-ve-fonksiyonlar) |
| `include/ansekai/players/codes.hpp` | `Wish`, `Answer`, `Done`, `Confirmed`, kodların fonksiyonları | [part-1](part-1.md#backendincludeansekaiplayerscodeshpp-kodların-tipleri-ve-fonksiyonları) |
| `include/ansekai/players/routes.hpp` | diğer modüllerin kullandığı ortak kapı | [part-1](part-1.md#backendincludeansekaiplayersrouteshpp--diğer-modüllerin-çağırabileceği-şeyler) |
| `include/ansekai/players/stopped.hpp` | durdurma listesi API'si | [part-1](part-1.md#backendincludeansekaiplayersstoppedhpp--durdurma-listesi) |
| `include/ansekai/players/tokens.hpp` | `TokenKeys`, `TokenClaims`, `TokenCheck`, token fonksiyonları | [part-1](part-1.md#backendincludeansekaiplayerstokenshpp--token-tipleri-ve-fonksiyonları) |
| `src/players/google.cpp` | anahtar önbelleği, RS256 kontrolü, `verify_google_token` | [part-1](part-1.md#backendsrcplayersgooglecpp--oyuncu-başına-googleı-çağırmadan-bir-google-id-tokenını-doğrulama) |
| `src/players/stopped.cpp` | durdurulanlar haritası, `stop_clients`, `follow_hold` | [part-1](part-1.md#backendsrcplayersstoppedcpp--hangi-oyunların-kesildiği) |
| `src/players/tokens.cpp` | dört token tipini imzalama ve kontrol | [part-1](part-1.md#backendsrcplayerstokenscpp--imzalı-tokenları-üretme-ve-doğrulama) |
| `src/players/players.cpp` | oyuncu, oturum, token ayarı, misafir temizliği için SQL, `kAccessQuery` | [part-1](part-1.md#backendsrcplayersplayerscpp--oyuncular-veritabanı-katmanı) |
| `src/players/codes.cpp` | biletler, kodlar, kaç mail gittiği, yeni parola, başka adres | [part-1](part-1.md#backendsrcplayerscodescpp-biletler-ve-kodlar) |
| `src/players/routes.cpp` | handler'lar, `refused` geçidi, `link_call`, WebSocket yardımcıları | [part-1](part-1.md#backendsrcplayersroutescpp--istemci-routeları-geçit-ve-mesaj-yönlendirici) |

Modülün mimarisi: [backend/src/players/ARCHITECTURE.tr.md](../../../backend/src/players/ARCHITECTURE.tr.md). İngilizcesi: [../../en/backend-players/README.md](../../en/backend-players/README.md).

## Temel kavramlar

- **GameAccess**: bir API anahtarının, bir modül için oyunu hakkında söyledikleri. Tek SQL sorgusuyla yüklenir, her istekte taşınır.
- **Yanlış parolalar**: kendi limiti olsun olmasın her oyun bunları oyuncu ve adres başına sayar (`check_password`). Doğru parola sayılmaz.
- **Geçit (`refused`)**: bir istemcinin şimdi bir modülü kullanıp kullanamayacağına karar veren tek fonksiyon. Sıra: durdurulmuş, sdk kapalı, limit aşımı, yanlış bağlantı, hız sınırı.
- **Oturum token'ı**: veritabanında yalnızca SHA-256 özeti durur. İmzalı bir token'ın ayrıca bir satırı da olmalıdır.
- **Token tipleri**: `opaque`, `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public`. Tip değişince eski token'lar geçerli kalır.
- **Misafir**: e-postası olmayan oyuncu. Id'sini kaybetmeden e-postaya ya da Google'a yükseltilebilir. Boşta kalan misafirler gün sayısına göre silinebilir.
- **Google devralma**: Google ile giriş, aynı e-postayla parolayla kayıtlı oyuncuyu devralır ve parolasını siler. Oyuncunun kanıtladığı bir adresi yalnız o adresin yetkilisi alabilir.
- **Bilet ve kod**: istemci hemen bir bilet alır, kod posta kutusuna gelir, yalnız ikisi birlikte bir şey yapar. Kod hiçbir tabloda yoktur.
- **Doğrulanmış (`verified`)**: oyuncu e-postasını bir kodla ya da Google ile kanıtlamış. Sunucu kodu yalnız böyle oyunculara yazabilir.
- **Emin (`sure`)**: e-postayı bir Ansekai adresinden gelen bir mail ya da Google kanıtlamış (`players.email_sure_at`, `sure_of`). Bir geliştiricinin mail hesabından giden kod adresi yalnız geliştiriciye kanıtlar. Kodun bir Ansekai adresinden gönderdikleri yalnız adresinden emin olunan oyunculara gider.
- **`access_epoch`**: hesabın eski yolları kapandığında artan bir sayı (`close_access`). Ondan önce başlayan bir şey hiçbir kapıyı açmaz.
- **Durdurma listesi**: istemcileri kesilen oyunların bellekteki haritası.
- **link_call**: TCP, UDP, WebSocket, WebTransport mesajlarının yönlendiricisi.

## Yeni gelen için okuma sırası

1. [part-1](part-1.md#bu-bölüm-nedir) içindeki "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. `players.hpp` (tipler), özellikle `GameAccess`.
3. `routes.cpp`: `refused`, `http_call`, `check_password`, `login`, sonra `link_call`.
4. `players.cpp`: `create_session`, `close_access`, `session_player`, `google_player`. Sonra `codes.cpp`: `ask`, `reset`, `confirm`.
5. `tokens.cpp`, sonra `google.cpp`.
6. `stopped.cpp`.
7. part-1 sonundaki "Dikkat edilecekler" ve "Nasıl değiştirilir".
