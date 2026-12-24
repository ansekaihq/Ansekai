# backend-oauth — bölüm 1: OAuth 2.1 sunucusu (oauth.hpp, oauth.cpp)

## Bu bölüm nedir

Ansekai bir oyun backend'idir (oyunlara hesap, veri, oda, eklenti vb. sağlayan bir servis). Web paneli, giriş yapmış bir sahibin oyunlarını yönetmesini sağlar. Bazen bir *program* bu sahibin adına iş yapmak ister: başta MCP sunucusuyla konuşan yapay zeka asistanları (MCP = yapay zeka asistanlarının araç çağırmak için kullandığı bir protokol; `/mcp` adresinde durur). Bu modül, böyle bir programın sahipten izin istemesini sağlayan ve ardından ona sınırlı bir token veren OAuth 2.1 sunucusudur.

OAuth tek nefeste: program ("client", istemci) kendini kaydeder, kullanıcıyı bir onay sayfasına gönderir, kullanıcı İzin Ver'e basar, program kısa ömürlü bir "code" (kod) alır ve bunu bir erişim token'ı (access token) ile bir yenileme token'ına (refresh token) çevirir. PKCE (verifier denen rastgele bir sırdan üretilen kanıt; önce yalnızca SHA-256 özeti olan challenge yola çıkar) akışı yalnızca başlatan programın bitirebilmesini sağlar. Token yalnızca kullanıcının izin verdiği "scope"a (kapsam) sahip panel route'larına ve yalnızca kullanıcının seçtiği oyunlara ulaşır.

Modülü iki dosya oluşturur: `oauth.hpp` (diğer modüllerin kullandığı küçük genel API) ve `oauth.cpp` (tüm mantık, endpoint'ler, route/scope tablosu ve veritabanı erişimi). Her şey **main** sunucuda çalışır (merkezi Ansekai sunucusu; **node** ise ek bir bölgesel sunucudur). Bir node hiçbir zaman kendi başına OAuth token'ı kabul etmez.

## Baştan sona nasıl çalışır

```
program                         Ansekai main                         user (panel, signed in)
  |  GET /.well-known/...  ---->  metadata (where the endpoints are)
  |  POST /oauth/register  ---->  register_client -> oauth_clients row, client_id
  |  open browser /oauth/authorize?client_id&redirect_uri&code_challenge...
  |                              authorize -> oauth_requests row, redirect to /connect?request=ID
  |                                                         /connect page calls:
  |                              request_detail <---- GET /api/oauth/request?id=ID
  |                              approve  <---- POST /api/oauth/approve {request,scopes,games}
  |                                 -> oauth_grants (upsert) + oauth_codes row
  |  <--- browser redirect to program's redirect_uri?code=...&state=...&iss=...
  |  POST /oauth/token (code + code_verifier) -> token -> issue -> oauth_tokens row
  |  <--- access_token (1 h) + refresh_token (30 d)
  |  call panel API with "Authorization: Bearer ansekai_at_..."
  |        auth::request_user -> oauth_user -> route table + scope + game check
  |  POST /oauth/token (refresh_token) -> rotate, new pair
  |  POST /oauth/revoke  -> delete the token family
```

Diğer modüllerin çağırdıkları:
- `main.cpp` başlangıçta `add_routes` fonksiyonunu bir kez çağırır.
- `auth/routes.cpp` (`request_user`), bir istekte oturum çerezi yoksa `oauth_user` fonksiyonunu çağırır. Parola ya da e-posta değiştiğinde `end_all` fonksiyonunu `auth/accounts.cpp` içindeki `auth::close_access` çağırır.
- `mcp/mcp.cpp`, `route_scope`, `bearer_access`, `reaches_game`, `token_routes` ve `issuer` fonksiyonlarını çağırır.

Veriler, `095_oauth.sql` ve `097_oauth_logos.sql` migration'larının oluşturduğu beş tabloda durur (ikincisi `oauth_clients` tablosuna `logo_uri` ekler): `oauth_clients`, `oauth_requests`, `oauth_grants`, `oauth_codes`, `oauth_tokens`. (Tabloların tam sütunlarını yalnızca aşağıdaki sorgular üzerinden okudum.) Token'lar ve kodlar hiçbir zaman düz metin olarak saklanmaz: yalnızca SHA-256 hex özetleri saklanır.

## Dosyalar

### `Ansekai/backend/include/ansekai/oauth/oauth.hpp` — OAuth modülünün genel API'si

`ansekai::oauth` namespace'inde bir header. Accounts, config ve router header'larını içerir. Burada yalnızca diğer modüllerin ihtiyaç duyduğu şeyler bildirilir.

#### `struct Access`
Geçerli bir erişim token'ının neler yapabileceği. Alanlar:
- `auth::User user` — token'ı veren hesap sahibi.
- `std::string grant` — grant satırının id'si (kullanıcının bu istemci için verdiği izin).
- `std::string client` — programın client id'si.
- `std::vector<std::string> scopes` — izin verilen scope'lar, örn. `games:read`.
- `std::optional<std::vector<std::string>> games` — izin verilen oyun id'lerinin listesi. Boş optional (boş liste değil) "hesabın her oyunu" demektir.

#### `struct TokenRoute`
Bir token'ın ulaşabildiği tek bir route: `method`, `path`, `scope` (hepsi `string_view`, statik metne işaret eder). MCP sunucusu, bir asistana neleri çağırabileceğini söylemek için kullanır.

#### `bearer_access(const http::Request&) -> std::optional<Access>`
Burada bildirilir, cpp'de tanımlanır. `Authorization` başlığındaki token'ın erişimini döndürür; token yoksa ya da süresi bittiyse boş döner.

#### `reaches_game(const Access&, std::string_view game) -> bool`
Bu erişim o oyuna dokunabilir mi.

#### `route_scope(method, path) -> std::optional<std::string_view>`
Bir panel route'unun gerektirdiği scope; hiçbir token o route'u asla çağıramıyorsa boş döner.

#### `token_routes() -> std::vector<TokenRoute>`
Bir token'ın ulaşabildiği tüm route'lar.

#### `oauth_user(const http::Request&) -> std::optional<auth::User>`
Bu tam istek scope'lar ve oyunlar tarafından izinliyse token sahibi.

#### `issuer() -> const std::string&`
Bu sunucunun genel adresi (token'ların "issuer"ı, yani vericisi).

#### `end_all(db::Database&, const std::string &user_id) -> void`
Hesabın her token'ını ve token olmayı bekleyen her kodunu siler.

#### `add_routes(http::Router&, const core::Config&) -> void`
Tüm OAuth HTTP route'larını kaydeder.

### `Ansekai/backend/src/oauth/oauth.cpp` — OAuth sunucusunun tamamı

Şunları içerir: crypto (`sha256_hex`, `random_token`, `same_text`), auth route'ları (`request_user`), veritabanı, homes (`request_game`), site (`settings()->role`), nlohmann json. Dosyadaki sıra: önce global düzeyde sabitler, sonra özel yardımcılar ve endpoint handler'larından oluşan anonim bir namespace, sonra `ansekai::oauth::...` olarak tanımlanan genel fonksiyonlar, en sonda `add_routes`.

#### Sabitler (global kapsam)
- `kAccessPrefix = "ansekai_at_"` — her erişim token'ı bununla başlar. `bearer_token`, bir Ansekai OAuth token'ını diğer bearer token'lardan ayırmak için bunu kullanır.
- `kRefreshPrefix = "ansekai_rt_"` — yenileme token'larının öneki.
- `kClientPrefix = "ansekai_client_"` — client id'lerinin öneki.
- `kSecretPrefix = "ansekai_cs_"` — client secret'larının öneki.
- `kSecretBytes = 32` — secret'lar, kodlar, erişim ve yenileme token'ları için `random_token`'a verilen rastgele bayt sayısı. `random_token(n)` (`auth/crypto.cpp` içinde) OpenSSL `RAND_bytes` ile `n` rastgele bayt çeker, başarısız olursa `std::runtime_error` fırlatır ve baytları hex metin olarak döndürür; yani 32 bayt 64 karakter eder. Client id'leri `random_token(16)` kullanır.
- `kAccessSeconds = 3600` — erişim token'ının ömrü, bir saat.
- `kRefreshDays = 30` — yenileme token'ının ömrü.
- `kCodeSeconds = 60` — yetkilendirme kodunun ömrü.
- `kRequestMinutes = 10` — bekleyen bir onay isteğinin ne kadar yaşadığı.
- `kMaxNameSize = 100`, `kMaxUriSize = 500`, `kMaxRedirects = 10`, `kMaxStateSize = 500` — girdi boyutu sınırları.
- `kScopes` — 12 scope: `games:read`, `games:write`, `code:read`, `code:write`, `code:publish`, `code:delete`, `data:read`, `data:write`, `players:read`, `players:write`, `metrics:read`, `logs:read`. Onay sayfası her birini açıklar. Not: şu anda `kRoutes` içindeki hiçbir route `logs:read` kullanmıyor (belirsiz: ileride kullanılmak üzere ayrılmış olup olmadığı).

#### `struct Route` (özel)
`TokenRoute` ile aynı üç alan. Tablo tarafından kullanılan özel kopya.

#### `kRoutes` (özel, 70 girdi)
Bir token'ın ulaşabildiği panel route'larının izin listesi (allow-list); her biri gereken scope ile birlikte. Kaynaktaki gibi gruplanmıştır:
- `games:read` — GET `/api/games`, `/api/game`, `/api/game/usage`, `/api/game/rooms/regions`.
- `games:write` — POST `/api/games` ve oyun ayarları: `module`, `auth-method`, `limits`, `sdks`, `cache/settings`, `storage/settings`, `data/rules`, `realtime/rules`, `rooms/regions`, `plugins/settings`.
- `code:read` — GET plugins, plugin, loops, loop, rooms, room-template.
- `code:write` — plugin ve loop'ların oluşturma/kaydetme/test işlemleri (POST), oda şablonlarının oluşturma/kaydetme işlemleri.
- `code:publish` — plugin'lerin yayınlama/geri alma/etkinleştirme işlemleri; loop'ların yayınlama/geri alma/başlatma/durdurma/oran (rate) işlemleri; oda şablonlarının yayınlama/geri alma işlemleri; odaları açma/kapama.
- `code:delete` — plugin, loop ve oda şablonlarının silinmesi.
- `data:read` — GET data, realtime, cache, storage, content; POST `/api/game/storage/url` (yalnızca okur, bir indirme adresi üretir).
- `data:write` — data set/delete, realtime set/delete/delete-tree, cache clear, storage update/delete/folder/folder delete/folder move, content save/publish/rollback/versions delete.
- `players:read` — GET `/api/game/players`.
- `players:write` — oyuncu silme, reset-password, reset-sessions.
- `metrics:read` — GET `/api/game/metrics`.

Yorum şöyle der: bir oyunu silmek, oyun secret'ları, hesabın kendisi ve adminin her şeyi yalnızca giriş yapmış bir sahibe ait kalır. `70` dizi boyutu girdi sayısına eşit olmalıdır (uyuşmazlık derlenmeyi bozar).

#### `public_url` (özel global string)
Sunucunun kendi genel adresi, sondaki eğik çizgi olmadan. `add_routes` içinde bir kez ayarlanır. Her handler ve `issuer` tarafından okunur.

#### `text_field(json body, name) -> std::string`
Bir JSON nesnesindeki anahtarın string değerini döndürür; anahtar yoksa ya da string değilse `""` döner.

#### `ANSEKAI_LIST(parameter)` (makro)
Bir SQL parçası: `ARRAY(SELECT jsonb_array_elements_text($n::jsonb))`, yani bir JSON parametresindeki listenin Postgres dizisi hali. Scope'ların, adreslerin ve oyun kimliklerinin yazıldığı yerlerde kullanılır.

#### `list_of(db::Value) -> std::vector<std::string>`
JSON metni olarak gelen bir listeyi okur; sorgular dizileri `to_jsonb(...)::text` ile seçer. NULL liste boş vektördür. Listeler Postgres'e JSON olarak gidip gelir; bir öğe içinde hangi karakter olursa olsun, virgül de olsa, bütün kalır.

#### `list_text(items) -> std::string`
Tersi: öğeleri JSON metni olarak verir; sorgu bu parametreyi `ANSEKAI_LIST` ile okur.

#### `joined(items, between) -> std::string`
Öğeleri tek bir karakterle birleştirir. Token endpoint'inin `scope` cevabı için kullanılır (boşlukla ayrılmış).

#### `read_scopes(asked) -> std::optional<std::vector<std::string>>`
İstenen her scope'un `kScopes` içinde olduğunu denetler; biri bilinmiyorsa boş optional döner. Aksi halde scope'ları `kScopes` sırasında ve tekrarlar silinmiş olarak döndürür. Örnek: `["data:read","games:read","games:read"]` sonucu `["games:read","data:read"]` olur.

#### `split_spaces(text) -> std::vector<std::string>`
Tek boşluklardan böler, boş parçaları atlar. `scope` sorgu değeri için kullanılır.

#### `hex_digit(char) -> int`
Hex harfi için (herhangi bir büyüklükte) 0-15, aksi halde -1.

#### `form_value(body, name) -> std::string`
`application/x-www-form-urlencoded` gövdesinden (`a=1&b=2`) tek bir değer okur. `+` boşluğa dönüşür, `%XX` çözülür. Yoksa `""` döner. `%` ve ardından iki hex rakamı, değerin en sonunda bile çözülür (`%41` sonucu `A`); hatalı ya da eksik bir kaçış olduğu gibi kopyalanır. Basic-auth parçalarını çözmek için `calling_client` içinde de yeniden kullanılır.

#### `escaped(text) -> std::string`
Harfler, rakamlar ve `- _ . ~` dışındaki her şeyi yüzde-kodlar (percent-encode). Yönlendirme adreslerini oluşturmak için kullanılır.

#### `base64url(bytes) -> std::string`
URL alfabesiyle (`-` ve `_`) ve dolgusuz (padding yok) Base64. PKCE challenge'ı için kullanılır.

#### `base64_decoded(text) -> std::string`
Standart Base64'ü (`+` ve `/`) çözer, diğer tüm karakterleri (`=` dolgusu dahil) sessizce atlar. HTTP Basic kimlik bilgileri için kullanılır.

#### `challenge_of(verifier) -> std::string`
PKCE S256: verifier'ın SHA-256 özeti, base64url olarak. Özeti `auth::sha256_hex` ile hex olarak alır, hex'i ham baytlara çevirir, sonra `base64url` uygular. Örnek: aynı verifier her zaman aynı 43 karakteri verir.

#### `good_verifier(verifier) -> bool`
RFC 7636 kuralı: uzunluk 43 ile 128 arasında ve yalnızca harfler, rakamlar, `- . _ ~`.

#### `good_redirect(uri) -> bool`
Bir yönlendirme adresinin kullanılıp kullanılamayacağına karar verir. Bir program kaydolurken, bir giriş başlarken (`authorize`) ve bekleyen bir istek onay sayfası ya da kullanıcının cevabı için her yüklendiğinde sorulur. Kurallar sırayla:
1. Boş olmamalı, en çok `kMaxUriSize` uzunluğunda olmalı, `#` içermemeli.
2. Yalnızca bir adreste olabilecek karakterler: boşluk, kontrol karakteri ya da ASCII dışı bir şey yok; `" \ { } < > ^ |` ve ters tırnak da yok.
3. `://` varsa, ilk `/` ya da `?` öncesindeki kısım `@` içermemeli (gösterilen host'un gerçek host'tan farklı olduğu `https://ansekai.dev@evil.example/` gibi hileleri engeller).
4. `https://` ve ardından bir şey: izinli.
5. Loopback `http://localhost`, `127.0.0.1`, `[::1]` ve ardından `:` ya da `/`: izinli (kullanıcının kendi makinesindeki bir program).
6. Aksi halde özel bir uygulama şeması (bir harfle başlar, harfler/rakamlar/`+ - .`); `http`, `javascript`, `data`, `file`, `vbscript`, `blob`, `about` hariç.
Uç durum: tek başına `https://` reddedilir (boyut 8'i aşmalı).

#### `read_resource(resource) -> std::optional<std::string>`
`resource` değerini (token'ın ne için olduğunu) normalleştirir. Sondaki eğik çizgiler kaldırılır. Boş değer, varsayılan `public_url + "/mcp"` anlamına gelir. Yalnızca `public_url` ya da `public_url + "/mcp"` kabul edilir; başka her şey boş optional verir (çağıran `invalid_target` / `invalid_grant` ile cevap verir).

#### `open_to_programs(Response) -> Response`
`Access-Control-Allow-Origin: *` ve `Cache-Control: no-store` ekler. Token, register, revoke ve metadata endpoint'lerinin her cevabında kullanılır, çünkü tarayıcı tabanlı programlar bunları okur ve hiçbiri çerez kullanmaz.

#### `preflight(const Request&) -> Response`
CORS `OPTIONS` isteklerine cevap: 204 durumu; izinli metotlar `GET, POST, OPTIONS`, izinli başlıklar (Content-Type, Authorization, Mcp-Protocol-Version, Mcp-Session-Id) ve en fazla yaş (max age) 86400.

#### `oauth_error(status, code, description = "") -> Response`
RFC 6749 JSON hatası: `{"error": code, "error_description": ...}`, `open_to_programs` ile sarılmış.

#### `back_to(redirect, values) -> std::string`
Kullanıcıyı programa geri gönderen adresi üretir: `?` ya da `&` ekler, sonra boş olmayan her ad/değer çiftini (değer yüzde-kodlu) ve en sonda `iss=<public_url>` ekler (RFC 9207, programa hangi sunucunun cevap verdiğini söyler). `approve` (code + state) ve `deny` (error + state) tarafından kullanılır.

#### `consent_error(code) -> Response`
`public_url/connect?error=<code>` adresine 302 yönlendirme. `authorize` bir sorun bulduğunda kullanılır; hata onay sayfasında gösterilir, programa asla gönderilmez (bkz. Isıran şeyler).

#### `body_value(request, body, name) -> std::string`
JSON gövde bir nesneye ayrıştıysa alanı ondan, değilse form gövdesinden okur. Token endpoint'inin iki biçimi de almasını sağlar.

#### `bearer_token(request) -> std::optional<std::string>`
`Authorization` başlığını alır; token'ı yalnızca `Bearer ` ile başlıyorsa ve token `ansekai_at_` ile başlıyorsa döndürür. Aksi halde boş. Yani yenileme token'ları ya da diğer bearer türleri yok sayılır.

#### `games_json(database, user_id) -> json`
Kullanıcının silinmemiş oyunlarının `{id, name}` dizisi, oluşturulma sırasıyla. Onay sayfası için kullanılır.

#### `server_metadata(request) -> Response`
`GET /.well-known/oauth-authorization-server` (RFC 8414). Şunları listeler: issuer, authorization, token, registration ve revocation endpoint'leri, scope'lar, tek yanıt türü `code`, grant türleri `authorization_code` ve `refresh_token`, tek PKCE yöntemi `S256`, istemci kimlik doğrulama yöntemleri `none`, `client_secret_post`, `client_secret_basic`, `authorization_response_iss_parameter_supported: true` ve dokümantasyon adresi.

#### `resource_metadata(request) -> Response`
`GET /.well-known/oauth-protected-resource` ve `.../mcp` (RFC 9728). Yol `/mcp` ile bitiyorsa resource `public_url/mcp`, değilse `public_url` olur. Bu sunucuyu tek yetkilendirme sunucusu olarak belirtir, scope'ları, bearer yöntemi `header`'ı ve resource adı "Ansekai"yi listeler.

#### `register_client(request) -> Response`
`POST /oauth/register` (RFC 7591, dinamik istemci kaydı). Herkes çağırabilir, giriş gerekmez. Adımlar:
1. Gövde bir JSON nesnesi olmalı, yoksa `invalid_client_metadata`.
2. `redirect_uris`: 1 ile 10 arası dizi, her biri `good_redirect`'i geçen bir string olmalı, yoksa `invalid_redirect_uri`.
3. `client_name` (varsayılan "Unnamed app"), `client_uri`, `logo_uri`, `token_endpoint_auth_method` (varsayılan `none`) okunur. Ad en çok 100 olmalı; iki URI `https://` olmalı ve en çok 500 olmalı (döngü ad uzunluğunu her adres için bir kez olmak üzere iki kez denetler, zararsızdır).
4. Yöntem bilinen üçten biri olmalı.
5. `grant_types` / `response_types` verilmişse, yalnızca `authorization_code`/`refresh_token` ve `code` içeren listeler olmalı.
6. Bir client id (`ansekai_client_` + rastgele) ve `none` dışındaki yöntemler için bir secret (`ansekai_cs_` + rastgele) üretir. Yalnızca secret'ın SHA-256 özeti saklanır.
7. Veritabanı: önce hiç grant almamış 30 günden eski istemcileri siler (terk edilmiş kayıtlar yığılmasın diye), sonra yeni istemciyi ekler.
8. 201 ile cevap verir: client id, ad, yönlendirmeler, grant ve yanıt türleri, yöntem, veriliş zamanı, isteğe bağlı URI'ler ve (bir kez, bir daha asla) `client_secret_expires_at: 0` ile `client_secret`.
Blocking modunda çalışır (veritabanını kullanır).

#### `authorize(request) -> Response`
`GET /oauth/authorize`. Kimseyi oturum açtırmaz; yalnızca isteği denetler ve onay sayfası için park eder. Adımlar:
1. İstemciyi `client_id` ile yükler; bilinmiyorsa `consent_error("unknown_client")`.
2. `redirect_uri` verilmemişse ve istemcinin tam olarak bir tane varsa onu kullanır. Yönlendirme, kayıtlı olanlardan biriyle tam olarak eşleşmeli ve `good_redirect`'i geçmeli, yoksa `unknown_redirect`: bugünkü kurallar daha önce kaydolmuş bir program için de geçerlidir.
3. Şunları denetler: `response_type == code` (`unsupported_response_type`), `code_challenge_method == S256`, challenge uzunluğu tam 43, state en çok 500 karakter (`invalid_request`), scope'ların hepsi bilinen (`invalid_scope`), resource geçerli (`invalid_target`). Scope verilmemişse tüm scope'lar sunulur; kullanıcı onay sayfasında seçer.
4. Veritabanı: süresi dolmuş `oauth_requests` kayıtlarını siler, yenisini ekler (10 dakika ömürlü) ve id'sini alır.
5. `public_url/connect?request=<id>` adresine yönlendirir.
Hatalar neden onay sayfasında kalır: herkes bir istemci kaydedebilir; hataları geri yönlendirmek bu sunucuyu açık bir yönlendirmeye (open redirect) çevirirdi.

#### `pending(database, id) -> std::optional<Row>`
Süresi dolmamış bir onay isteğini istemcisiyle birleştirerek yükler. `id` bir uuid değilse, hiçbir şey bulunamazsa ya da yönlendirme adresi `good_redirect`'i geçmezse boş döner; çünkü cevap ne olursa olsun kullanıcının tarayıcısı sonunda oraya gider. Satır sütunları sırayla: 0 client_id, 1 istemci adı, 2 istemci uri, 3 redirect_uri, 4 state, 5 challenge, 6 scopes (JSON metni), 7 resource, 8 logo uri.

#### `panel_user(request) -> std::optional<User>`
Panelde giriş yapmış kişi. İstekte herhangi bir `Authorization` başlığı varsa boş döner: bir token hiçbir zaman bir şeyi onaylamamalı; yalnızca bir insan karar verir. Aksi halde `auth::request_user`.

#### `request_detail(request) -> Response`
`GET /api/oauth/request?id=...`. Onay sayfası için. Giriş yapılmamışsa 401, yoksa 404 `request_not_found`. Şunları döndürür: istemci adı/uri/logo, `redirectHost` (yönlendirme adresinin host kısmı, kullanıcı nereye gittiğini görsün diye), sunulan scope'lar, kullanıcının oyunları, `previous` (bu istemcinin daha önceki bir grant'inin scope'ları ve oyunları, ya da null) ve kullanıcının e-postası ile adı.

#### `approve(request) -> Response`
`{request, scopes, games}` ile `POST /api/oauth/approve`. Kullanıcının İzin Ver tıklaması. Adımlar ve denetimler:
- 401 giriş yapılmamış; 400 `invalid_json`; 404 `request_not_found`.
- `scopes` bir dizi olmalı; her biri istek tarafından sunulmuş bir string olmalı (kullanıcı daha azını verebilir, asla daha fazlasını değil); tekrarlar atılır; boş olması `invalid_scopes`.
- `games` ya `"all"` stringi ya da kullanıcının sahibi olduğu ve silinmemiş uuid'lerden oluşan boş olmayan bir dizidir; başka her şey `invalid_games`. `"all"`, games sütununu boş (NULL) bırakır, yani her oyun.
- Tek bir transaction içinde: hesap tutulur ve `access_epoch` değerinin hâlâ oturumdaki olduğuna bakılır (yoksa 401), `oauth_grants` upsert edilir (kullanıcı ve istemci başına bir grant; yeni bir onay scope'ları ve oyunları değiştirir), bir `oauth_codes` satırı eklenir (rastgele bir kodun özeti, yönlendirme, challenge, resource, 60 saniye ömür), istek silinir, bir günden uzun süre önce dolmuş kodlar ve yenileme süresi biten token'lar silinir. Sonra commit edilir.
- `{redirect: <code, state, iss ile program adresi>}` cevabını verir; sayfa daha sonra tarayıcıyı oraya götürür.
Kodun yalnızca özet olarak saklandığına dikkat: düz kod yalnızca yönlendirmede gider.

#### `deny(request) -> Response`
`POST /api/oauth/deny`. Yalnızca giriş yapmış kullanıcı. İsteği siler ve `error=access_denied` ile state içeren bir yönlendirmeyle cevap verir. İstek yoksa 404.

#### `calling_client(request, body) -> std::optional<std::string>`
Token ya da revoke endpoint'ini kimin çağırdığını bulur. `client_id` ve `client_secret` değerlerini gövdeden okur; başlık `Basic ...` ise `id:secret` değerini bunun yerine oradan çözer (her parça form-decode edilir). İstemcinin `secret_hash` değerini yükler. Bilinmeyen istemci boş verir. İstemcinin bir secret özeti varsa, secret mevcut olmalı ve eşleşmeli (`sha256_hex(secret)` üzerinde `same_text`, sabit zamanlı bir karşılaştırma). Genel bir istemci (secret yok, yöntem `none`) yalnızca id'siyle geçer. Client id'yi döndürür.

#### `hold_account(database, user_id)`
Hesabın satırını transaction bitene kadar kilitler (`FOR NO KEY UPDATE`). Token yapan ya da bitiren her şey önce onu çağırır: `token`, `revoke`, `forget_app`; `approve` ve `auth::close_access` bunu kendi ifadesiyle yapar. Bu olmadan bir silme, başka bir isteğin o anda yazdığı çifti görmezdi. Hepsinde sıra aynıdır, önce hesap, sonra kodlar, token'lar ve grant'ler; böylece hiçbiri birbirini beklemez.

#### `family_of(token) -> std::string`
Bir yenileme token'ı `ansekai_rt_`, ailesinin 32 hex harfi ve sırrının 64 hex harfidir. Aileyi verir, ailesi yazmayan eski bir token için boştur.

#### `owner_of(database, hash, family, client)`
Bir programın token'ının arkasındaki hesap: özetle, token'ın kaydı gitmişse aileyle bulunur.

#### `issue(database, grant, family, resource) -> Response`
Yeni bir erişim + yenileme çifti oluşturur: bir `oauth_tokens` satırı ekler (özetler, resource, 1 saatlik ve 30 günlük bitiş, `family`), sonra grant ve istemci üzerinde `last_used_at` değerini ayarlar ve token JSON'unu döndürür (`access_token`, `token_type: Bearer`, `expires_in`, `refresh_token`, boşlukla ayrılmış `scope`). `family`, tek bir koddan doğan tüm token'ları bağlayan bir id'dir; iptal etmek ya da hırsızlık tespiti tüm aileyi (family) siler. Çağıranın transaction'ı içinde çağrılmalıdır.

#### `token(request) -> Response`
`POST /oauth/token`. Önce `calling_client` (401 `invalid_client`). Sonra `grant_type`'a göre:
- `authorization_code`: transaction; hesabı tutar, sonra kod satırını `FOR UPDATE` ile seçer (satır kilidi; aynı kodlu iki isteğin ikisinin de kazanamaması için), aynı istemcinin bir grant'iyle birleştirilmiş. Bulunamazsa: `invalid_grant`. Kod zaten kullanılmışsa, onun oluşturduğu tüm token ailesini siler, commit eder ve `invalid_grant` ile cevap verir (iki kez kullanılan kod çalınmış sayılır). Aksi halde süresi dolmamış olmalı, `redirect_uri` saklanana eşit olmalı, verifier iyi olmalı ve challenge'ı eşleşmeli (`same_text`), verilmişse bir `resource` saklanana eşit olmalı. Sonra kullanıldı olarak işaretler, `issue` çağırır, commit eder.
- `refresh_token`: transaction; hesabı tutar, sonra token satırını yenileme özeti ve istemciye göre kilitler. Bulunamaz ama bu istemcinin bir ailesini yazıyorsa: kaydı gitmiş bir token geri gelmiştir, tüm aileyi siler, commit eder, `invalid_grant`. Hiç bulunamazsa: `invalid_grant`. Zaten döndürülmüşse (rotated), bir kopya geri gelmiş demektir: tüm aileyi siler, commit eder, `invalid_grant`. Süresi dolmuşsa ya da resource farklıysa: `invalid_grant`. Aksi halde onu rotated olarak işaretler, erişim bitişini şimdiye çeker, ailenin bir günden eski rotated token kayıtlarını siler (ailesini yazmayan eski bir token'ın kaydı süresi bitene kadar kalır), aynı family ve resource ile yeni bir çifti `issue` eder, commit eder.
- başka her şey: `unsupported_grant_type`.
Not: düz hatalarda commit etmeden döner; `commit` çağrılmadıysa `db::Transaction` yıkıcısı (destructor) geri alır (`ROLLBACK`, iç içeyse `ROLLBACK TO SAVEPOINT`).

#### `revoke(request) -> Response`
`POST /oauth/revoke` (RFC 7009). İstemcinin kimliğini doğrular, sonra verilen token (erişim ya da yenileme) bu istemcinin bir grant'ine aitse onun tüm token ailesini siler. Token var olsun ya da olmasın her zaman 200 ile `{}` cevabı verir.

#### `apps(request) -> Response`
`GET /api/oauth/apps`. Hesap sayfası için. Yalnızca giriş yapmış kullanıcı. Kullanıcının grant'lerini istemcilerle birleştirerek listeler: client id, ad, uri, logo, scope'lar, oyunlar (null = hepsi; aksi halde hâlâ var olan oyunların `{id,name}` değeri, oyun başına bir sorgu), `createdAt`, `lastUsedAt` (UTC ISO stringleri; son kullanım null olabilir), en yeniden eskiye.

#### `forget_app(request) -> Response`
`{client}` ile `POST /api/oauth/apps/revoke`. Kullanıcının o istemci için grant'ini siler (migration'da görülen `ON DELETE CASCADE` yabancı anahtarları sayesinde kademeli silme, kodlarını ve token'larını kaldırır). Hiçbir şey silinmediyse 404 `app_not_found`.

#### `ansekai::oauth::bearer_access(request)`
Bir node üzerinde boş döner (grant'ler main'de yaşar). Bearer token'ı alır, özetini `oauth_tokens` içinde, erişimin süresi dolmamış grant ile birleştirerek arar. Kullanıcıyı `auth::find_user` ile yükler; kaybolmuşsa ya da `hold == "banned"` ise boş. `user->is_admin = false` yapmaya zorlar (bir program hiçbir zaman admin olarak davranmaz). Grant'in `last_used_at` değerini en fazla dakikada bir günceller (select, bir dakikadan fazla geçip geçmediğini hesaplar). `Access` alanlarını doldurur (games yalnızca sütun NULL değilse). Çağıran: mcp.cpp ve `oauth_user`.

#### `ansekai::oauth::reaches_game(access, game)`
`access.games` ayarlı değilse (tüm oyunlar) ya da id'yi içeriyorsa true.

#### `ansekai::oauth::token_routes()`
`kRoutes` içeriğini bir `TokenRoute` vektörüne kopyalar. Çağıran: MCP araç listesi.

#### `ansekai::oauth::route_scope(method, path)`
`kRoutes` içinde tam metot ve yol için doğrusal arama; scope'u ya da boşu döndürür. Çağıran: `mcp.cpp` `call`, önce scope'u denetler; böylece bir asistan kullanıcıdan neyi isteyeceğini öğrenir.

#### `ansekai::oauth::oauth_user(request)`
Çerezsiz gelen her panel isteği için kullanılan geçit. Adımlar: route `kRoutes` içinde olmalı (tam metot ve yol) ve bir bearer token bulunmalı; `bearer_access` başarılı olmalı; erişim route'un scope'una sahip olmalı. Grant bazı oyunlarla sınırlıysa: `/api/games` reddedilir (sınırlı bir grant hiçbir zaman oyunları listelemez ya da oluşturmaz) ve `network::homes::request_game(request)` tarafından verilen oyun id'si, erişimin ulaşabildiği bir uuid olmalı. Sahip `User`'ı (admin olmayan) döndürür.

#### `ansekai::oauth::issuer()`
`public_url` değerini döndürür. Çağıran: mcp.cpp, `WWW-Authenticate` meydan okumasını (challenge) kurmak için.

#### `ansekai::oauth::end_all(database, user_id)`
Kullanıcının bütün grant'lerinin `oauth_codes` ve `oauth_tokens` satırlarını siler, grant'ler kalır. Hesabın satırını çağıran tutar (`auth::close_access` önce `access_epoch` değerini artırır); böylece o sırada oluşan bir çift ya zaten oradadır ve o da biter, ya da kodunu veya yenileme token'ını bulamaz.

#### `ansekai::oauth::add_routes(router, config)`
`public_url` değerini `config.public_url` üzerinden ayarlar (sondaki eğik çizgiler kaldırılır), sonra şunları kaydeder:
- Üç `.well-known` yolu ve `/oauth/register`, `/oauth/token`, `/oauth/revoke` için OPTIONS (preflight).
- GET `/.well-known/oauth-authorization-server`, `/.well-known/oauth-protected-resource`, `/.well-known/oauth-protected-resource/mcp`.
- POST `/oauth/register`, GET `/oauth/authorize`, POST `/oauth/token`, POST `/oauth/revoke`; hepsi `RouteMode::Blocking` (handler veritabanında bloklanabilir).
- Panel route'ları (Blocking): GET `/api/oauth/request`, POST `/api/oauth/approve`, POST `/api/oauth/deny`, GET `/api/oauth/apps`, POST `/api/oauth/apps/revoke`.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kAccessSeconds` | 3600 | erişim token'ı ömrü |
| `kRefreshDays` | 30 | yenileme token'ı ömrü |
| `kCodeSeconds` | 60 | yetkilendirme kodu ömrü |
| `kRequestMinutes` | 10 | bekleyen onay isteği ömrü |
| `kMaxRedirects` | 10 | istemci başına yönlendirme URI sayısı |
| `kMaxNameSize` | 100 | istemci adı uzunluğu |
| `kMaxUriSize` | 500 | yönlendirme / istemci / logo adresi uzunluğu |
| `kMaxStateSize` | 500 | `state` uzunluğu |
| `kSecretBytes` | 32 | secret'lar, kodlar, token'lar için `random_token`'a verilen bayt (64 hex karakter) |
| önekler | `ansekai_at_`, `ansekai_rt_`, `ansekai_client_`, `ansekai_cs_` | erişim, yenileme, client id, client secret |
| kullanılmayan istemci temizliği | 30 gün | grant'i olmayan istemciler kayıt sırasında silinir |
| eski kod temizliği | bitişten 1 gün sonra | `approve` içinde yapılır |
| rotated token temizliği | 1 gün | yenilemede yapılır; ailesini yazmayan token süresi bitene kadar kalır |
| `last_used_at` güncellemesi | dakikada bir | `bearer_access` içinde |
| PKCE challenge boyutu | tam 43 karakter | bir verifier'ın S256'sı; verifier 43-128 karakter |
| `kScopes` | 12 scope | yukarıya bakın |
| `kRoutes` | 70 route | token izin listesi |
| `public_url` | `config.public_url` değerinden | issuer ve tüm adreslerin tabanı |

## Isıran şeyler

- **`kRoutes` boyutu tipin içinde sabittir** (`std::array<Route, 70>`). Bir route ekler ya da çıkarırsanız sayıyı da değiştirmelisiniz.
- **İzin listesi, yasak listesi değil.** `kRoutes` içinde olmayan bir panel route'una bir token asla ulaşamaz. Güvenlik tasarımı budur: oyun silme, secret'lar, hesap ve admin bilerek dışarıda bırakılmıştır.
- **Tam eşleşme.** `oauth_user` ve `route_scope` metodu ve yolu tam olarak karşılaştırır; yol parametresi olan bir route eşleşmez.
- **Oyunla sınırlı grant'ler** `/api/games` route'unu hiç çağıramaz ve diğer her route, isteğin taşıdığı bir oyun id'sine (`homes::request_game`) ihtiyaç duyar. Oyun id'si taşımayan bir route onlar için reddedilir.
- **Asla admin değil.** `bearer_access`, `is_admin = false` yapar. Kaldırmayın.
- **Panel eylemleri her `Authorization` başlığını reddeder** (`panel_user`). Onaylama, reddetme ve uygulamaları listeleme, bir token ile değil, çerez oturumuyla yapılmalıdır.
- **`authorize` hataları programa geri gitmez.** Bu, açık yönlendirmeyi (open redirect) önler. Yalnızca token endpoint hataları `oauth_error` kullanır.
- **Kodlar tek kullanımlıktır ve çalıntı kod tespiti** token ailesini siler; hatayı döndürmeden önceki commit önemlidir, yoksa silme geri alınırdı.
- **Yenileme rotasyonu:** eski bir yenileme token'ının yeniden kullanılması tüm aileyi öldürür. Bu yüzden bir ağ hatasından sonra yenilemeyi tekrar deneyen bir istemci oturumunu kaybedebilir.
- **Diziler JSON olarak gidip gelir.** Okurken `to_jsonb(...)::text` ve `list_of`, yazarken `ANSEKAI_LIST` ve `list_text` kullanın; Postgres dizi metnini asla elle kurmayın.
- **Node'lar** hiçbir OAuth token'ına cevap vermez: `role == "node"` iken `bearer_access` boş döner.
- **Parola ya da e-postayı değiştirmenin yeni bir yolu** `auth::close_access` çağırmalıdır, o da `end_all` çağırır.
- **Token yapan ya da bitiren yeni her şey** önce `hold_account` çağırmalı ve ondan sonra okumalıdır.
- **`logs:read`** scope listesinde sunulur ama henüz hiçbir route onu kullanmaz.
- **Migration'lar yalnızca eklemelidir (append-only):** `095_oauth.sql` dosyasını asla düzenlemeyin; yeni bir numaralı dosya ekleyin (`097_oauth_logos.sql` gibi).
- Satırlar sütun konumuna göre okunur (`(*row)[3]`), bu yüzden bir SELECT'in sütun sırasını değiştirmek onu okuyan kodu bozar.

## Nasıl değiştirilir

1. **Token'ların yeni bir panel route'una ulaşmasını sağlamak.** `oauth.cpp` içindeki `kRoutes` dizisine bir `{"METHOD", "/api/...", "scope"}` satırı ekleyin ve dizi boyutunu artırın. Uyan en düşük scope'u seçin. Route tek bir oyun üzerinde çalışıyorsa, `homes::request_game`'in okuduğu biçimde bir oyun id'si taşımalıdır. MCP route'u `token_routes()` üzerinden alır. `oauth_user` için başka bir şey gerekmez.
2. **Yeni bir scope eklemek.** `kScopes` sonuna ekleyin (ve dizi boyutu 12'yi artırın), `kRoutes` içinde kullanın ve site frontend'indeki onay sayfası metnini güncelleyin (onay sayfası her scope'u açıklar; dosyası bu modülün dışındadır, nerede olduğu belirsiz). Eski grant'ler, kullanıcı yeniden onaylayana kadar bu scope'a sahip olmaz.
3. **Token ömürlerini değiştirmek.** `kAccessSeconds`, `kRefreshDays`, `kCodeSeconds` ya da `kRequestMinutes` değerlerini düzenleyin. SQL'de `std::to_string` ile kullanılırlar, bu yüzden şema değişikliği gerekmez.
4. **Başka bir yönlendirme biçimine ya da resource'a izin vermek.** `good_redirect` (adresler için) ya da `read_resource` (token hedef kitlesi için) fonksiyonunu düzenleyin. Karakter denetimini, `@` host denetimini ve engellenen şema listesini koruyun.
5. **Bir tabloya sütun eklemek.** `Ansekai/backend/migrations` içinde sıradaki numarayla yeni bir migration yazın, sonra ilgili handler'daki SELECT/INSERT'i değiştirin ve sütun konumu sırasını unutmayın.
