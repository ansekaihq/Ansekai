# OAuth modülü: mimari

Sembol bazında ayrıntılı notlar: [part-1.md](../../../guide/tr/backend-oauth/part-1.md). Dizin: [README.md](../../../guide/tr/backend-oauth/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Amaç

**main** (merkezi Ansekai sunucusu) içinde gömülü bir OAuth 2.1 yetkilendirme sunucusu. Programlar (önce `/mcp` adresindeki MCP sunucusu), hesap sahibi gibi davranan token'lar alır. Bu token'lar scope ve oyunlarla sınırlıdır ve yalnızca sabit bir panel route'u izin listesine ulaşır. Kod: `oauth.cpp` ve `include/ansekai/oauth/oauth.hpp`.

## Parçalar ve birbirleriyle konuşması

```
 program (client)                         tarayıcı (sahip)
     |                                        |
     | metadata, register, authorize,         | /connect sayfası (frontend)
     | token, revoke   (herkese açık, CORS *) | request_detail, approve, deny,
     v                                        | apps, forget_app (yalnızca cookie)
 +-------------------------------------------------------------+
 | oauth.cpp                                                   |
 |  yardımcılar (form, base64, PKCE, redirect kuralları, liste)|
 |  endpoint'ler  <->  PostgreSQL (db::thread_connection)      |
 |  kRoutes izin listesi + bearer_access / oauth_user          |
 +-------------------------------------------------------------+
     ^ add_routes (main.cpp)   ^ oauth_user (auth/routes.cpp), end_all (auth/accounts.cpp)
     ^ route_scope, bearer_access, reaches_game, token_routes, issuer (mcp/mcp.cpp)
```

Kullandıkları: `auth::sha256_hex`, `random_token`, `same_text`, `find_user`, `request_user`; `network::homes::request_game`; `site::settings()->role`.

## Ana veri akışları

Authorization code akışı:

```
register_client -> her adres için good_redirect -> oauth_clients(id, redirect_uris, secret_hash?)
authorize       -> oauth_requests (10 dk)  -> 302 /connect?request=ID
approve (cookie)-> TX: oauth_grants upsert, oauth_codes ekle(hash, 60 sn),
                       request'i sil, eski code'ları sil -> {redirect: ...?code&state&iss}
token (code)    -> TX: code satırını SELECT ... FOR UPDATE; kullanılmış/süresi/redirect/PKCE/resource kontrol
                       used işaretle, issue -> oauth_tokens(hash'ler, family)
```

Token kullanımı:

```
istek + "Authorization: Bearer ansekai_at_..."
  auth::request_user (cookie yok) -> oauth_user
     route kRoutes içinde mi? -> bearer_access (hash araması, süresi dolmamış, kullanıcı banlı değil,
     is_admin=false) -> scope access.scopes içinde mi? -> oyunlar sınırlıysa:
     path != /api/games ve request_game access.games içinde -> User
```

Yenileme: `refresh_token` ile `token`: hesabı tut, satırı `FOR UPDATE` ile kilitle. Zaten rotate edilmişse ya da token yalnızca bu client'ın bir ailesini yazıyorsa tüm aileyi sil ve `invalid_grant` dön. Değilse rotate işaretle, access ömrünü kes, aynı ailede `issue` ile yeni çift ver.

## Durum ve nerede durduğu

- **PostgreSQL** (migration `095_oauth.sql`, `097_oauth_logos.sql`, `178_access_ends_at_once.sql`): `oauth_clients`, `oauth_requests`, `oauth_grants`, `oauth_codes`, `oauth_tokens`. Foreign key'ler `ON DELETE CASCADE` kullanır; kullanıcı, client ya da grant silinince gerisi de gider. Code, token ve client secret'ların yalnızca SHA-256 hash'i saklanır.
- **Bellek**: yalnızca `public_url` (`add_routes` içinde bir kez yazılır) ve sabit tablolar `kScopes`, `kRoutes`.
- **Dosya**: yok.
- Temizlik istekler içinde olur: kullanılmamış eski client'lar (30 gün) `register_client` içinde; süresi dolmuş request'ler `authorize` içinde; bir günden eski code'lar `approve` içinde; rotate edilmiş token'lar (bir günden eski) yenilemede.

## Thread'ler ve kilitler

Handler'lar `RouteMode::Blocking` ile çalışır, yani veritabanında bekleyebilir. Her thread kendi bağlantısını kullanır (`db::thread_connection`). Bu dosyada mutex yok. Yarışları veritabanı çözer: token yapan ya da bitiren her şey önce hesabın satırını tutar (`hold_account`), sonra `db::Transaction` içinde code ya da token satırında `SELECT ... FOR UPDATE OF`; böylece aynı code ya da refresh token ile gelen iki istek birlikte başarılı olamaz. `public_url` sunmadan önce bir kez yazılır, sonra yalnızca okunur. (unclear: `bearer_access` blocking olmayan thread'lerden de çağrılıyor mu; MCP çağırır, bkz. `mcp/mcp.cpp`.)

## Nasıl bozulur ve nasıl toparlanır

- `token` içinde sıradan bir hata `commit` etmeden döner; `db::Transaction` yıkıcısı geri alır.
- Code ya da refresh token tekrar kullanılırsa önce aile silme işlemi commit edilir, sonra hata döner (yoksa silme geri alınırdı).
- Veritabanı istisnası router'a yayılır (unclear: HTTP cevabına tam eşlenmesi; bu modülün dışında).
- Yetkilendirme hataları `/connect?error=...` sayfasına gider, programa asla gitmez; böylece sunucu açık yönlendirme olmaz.
- Süresi dolmuş satırlar zararsızdır; `expires_at` kontrollerinde elenir, sonra temizlenir.

## Güvenlik sınırları

- Güvenir: onay için giriş yapmış cookie kullanıcısına (`panel_user` her `Authorization` başlığını reddeder, yani token asla onay veremez).
- Kontrol eder: yalnızca PKCE S256 (challenge tam 43 karakter, verifier izin verilen kümeden 43-128 karakter), tam redirect eşleşmesi; kayıtta, giriş başlarken ve bekleyen istek her yüklendiğinde `good_redirect` kuralları (https, loopback, uygulama şeması; yalnızca bir adreste olabilecek karakterler; host'ta `@` yok; `javascript` vb. yok), resource `public_url` ya da `public_url/mcp` olmalı, scope'lar bilinen ve sunulanların alt kümesi olmalı, oyunlar kullanıcıya ait ve silinmemiş olmalı.
- Listeler (adresler, scope'lar, oyunlar) Postgres'e JSON olarak gidip gelir; içinde virgül olan bir adres tek adres kalır.
- Client secret'lar hash üzerinde `same_text` ile karşılaştırılır. Code tek kullanımlık; tekrar kullanım aileyi öldürür.
- Token asla admin değil (`is_admin = false`), banlı kullanıcı reddedilir, node token kabul etmez.
- İzin listesi: oyun silme, oyun secret'ları, hesap ve admin route'ları `kRoutes` içinde yok.
- Sınırlı oyunlu grant `/api/games` çağıramaz ve geçerli bir oyun id'si ister.
- `end_all`, hesabın parolası ya da e-postası değişince ve ikinci adımı açılınca çalışır. Bekleyen kodları da alır.
- Yenileme token'ı ailesini yazar; geri gelen bir token, zinciri yaşadığı sürece fark edilir.
- Token, register, revoke ve metadata cevaplarında CORS `*` vardır; bunlar cookie kullanmaz.

## Performans sınırları

Çağrı başına bir ile birkaç SQL ifadesi. `bearer_access` her token'lı istekte çalışır: bir join, `find_user` ve en fazla dakikada bir `last_used_at` yazısı. `oauth_user` ve `route_scope` 70 route'u sırayla tarar. `apps` sınırlı her oyun için bir sorgu çalıştırır. İndeksler: `oauth_requests_expiry`, `oauth_codes_expiry`, `oauth_tokens_family`, `oauth_tokens_grant`, `oauth_tokens_expiry` ve benzersiz hash'ler. Sınırlar: client başına 10 redirect, isim 100, URI 500, state 500.

## Testler

- `backend/tests/e2e/oauth.py`: `test_oauth` (tam akış; yardımcılar `register`, `authorize`, `consent`, `with_token`), `test_oauth_ends` (parolayla neyin bittiği, yenilemenin ortasında da, ve eski yenileme token'ları) ve `test_mcp` (token ile MCP). `backend/tests/e2e/__main__.py` içinde kayıtlı.
- Bkz. `backend/tests/ARCHITECTURE.tr.md`. Bu modül için birim test yok (unclear: aramada bulunmadı).

## Nasıl eklenir / değiştirilir

1. **Token için yeni panel route'u**: `kRoutes`'a `{"METHOD","/api/...","scope"}` ekle ve `std::array<Route, 70>` boyutunu artır. Oyuna özel route, `homes::request_game`'in okuyabileceği bir oyun id'si taşımalı. MCP bunu `token_routes` ile görür.
2. **Yeni scope**: `kScopes`'a ekle (12'yi artır), `kRoutes`'ta kullan, `frontend/src/app/connect/` içindeki onay sayfasını güncelle.
3. **Ömürler**: `kAccessSeconds`, `kRefreshDays`, `kCodeSeconds`, `kRequestMinutes`.
4. **Redirect ya da resource kuralları**: `good_redirect`, `read_resource`.
5. **Yeni sütun**: yeni numaralı bir migration ekle (eskilerini asla değiştirme), sonra SELECT/INSERT'i güncelle. Satırlar konumla okunur, sütun sırasını koru.
6. Her değişiklikten sonra e2e adımı `test_oauth`'ı çalıştır.
