# backend-mcp — bölüm 1: /mcp adresindeki MCP sunucusu

## Bu bölüm nedir

Ansekai, çok oyunculu oyunlar için bir backend'dir (hesaplar, kayıtlar, gerçek zamanlı veri, odalar, dosyalar). Bu modül, Ansekai backend'inin içine MCP (Model Context Protocol) konuşan küçük bir sunucu ekler. MCP, bir yapay zeka asistanının (Claude Code, Cursor ve benzerleri) dış araçlarla konuşma yoludur. Asistan bir JSON-RPC mesajı gönderir ("JSON-RPC" = `jsonrpc`, `id`, `method`, `params` alanları olan bir JSON nesnesi) ve karşılığında bir JSON yanıtı alır.

Sunucu tek bir URL'de çalışır: `/mcp`. Bu, "akışsız Streamable HTTP"dir: her çağrı bir istek ve bir yanıttan oluşan tek bir HTTP POST'tur. Uzun ömürlü akış (stream) yok, oturum (session) yok. `/mcp/docs` adresindeki ikinci bir sunucu herkese açık dokümanları tutar: token istemez ve yalnızca iki aracı vardır.

Temel fikir şu: bir araç (tool) yeni bir mantık değildir. Hemen hemen her araç, aynı süreç içinde, aynı OAuth token'ı ile panel API'sinin (Ansekai web panelinin kullandığı HTTP API, `/api/game/...`) bir route'unu çağırır. Böylece asistan, kullanıcı onu bağlarken izin verdiği scope'lardan ve oyunlardan fazlasını asla yapamaz. Scope'lar, `games:read` veya `code:write` gibi adlandırılmış izinlerdir. Kumi = Ansekai'nin sunucu tarafı betik sistemi: Luau plugin'leri, loop'lar ve oda şablonları (plugin, istemci çağrılarına yanıt veren sunucu kodudur; loop her tick'te çalışır; oda şablonu bir oyun odasını tarif eder).

İki dosya: `mcp.hpp` (tek fonksiyon, `add_routes`) ve `mcp.cpp` (geri kalan her şey). Yalnızca `backend/src/main.cpp` bunu kullanır: `ansekai::mcp::add_routes(server.router());`.

## Baştan sona nasıl çalışır

```
Assistant --POST /mcp (Bearer token, JSON-RPC)--> handle()
   handle(): bearer_access(token)  -- none? -> 401 + WWW-Authenticate (unauthorized)
             parse JSON           -- bad?  -> 400 -32700 / -32600
             no "id"              -> 202 (notification)
             method:
               initialize  -> protocol version, capabilities, instructions
               ping        -> {}
               tools/list  -> only the tools whose scope the token has
               tools/call  -> find tool, check scope, tool->run(...)
                                  |
                                  v
                       call(): route_scope + scope check,
                       build an inner Request, router->handle(inner)
                       (the normal panel route, same Authorization header)
                                  |
                                  v
                       Response -> clipped to 60 KB -> {content:[text], isError}
```

`POST /mcp/docs` ise `handle_docs()`'a gider: token yok, her adres için bir limit, küçük bir gövde, sonra dokümanların iki aracı üzerinde aynı protokol.

Örnek: asistan `list_code` aracını `{"gameId":"abc","kind":"plugin"}` ile çağırır. Araç, `kKinds` içindeki `plugin` satırını seçer ve aynı token ile router üzerinden `GET /api/game/plugins?id=abc` çağrısı yapar. Panel route'u token'ı bir kez daha kontrol eder. Döndürdüğü metin asistana geri gider.

Araçlardan gelen hatalar HTTP hatası değildir. `"isError": true` ve bir metin mesajı içeren normal bir 200 yanıtı olarak döner; böylece asistan bunu okuyup tepki verebilir. Protokol hataları (bilinmeyen araç, bilinmeyen metot) JSON-RPC hatalarıdır ve onlar da HTTP 200 ile gelir.

## Dosyalar

### `backend/include/ansekai/mcp/mcp.hpp` — genel (public) başlık dosyası

Yalnızca `ansekai/http/router.hpp` dosyasını include eder ve `ansekai::mcp` namespace'inde tek bir fonksiyon bildirir.

#### `void add_routes(http::Router &router)`
`/mcp`'nin dört ve `/mcp/docs`'un dört route'unu kaydeder. Ayrıca router'a bir işaretçi (pointer) saklar, çünkü araçlar panel route'larını daha sonra bunun üzerinden çağırır. Başlangıçta `main.cpp` içinden bir kez çağrılır. Router, programın istek işleme süresinden uzun yaşamalıdır (işaretçi sonsuza kadar tutulur).

### `backend/src/mcp/mcp.cpp` — sunucunun tamamı

`ansekai::db` (veritabanı), `ansekai::limits`, `ansekai::logs`, `ansekai::oauth`, `ansekai::site` (ayarlar ve dokümanlarda arama) ve nlohmann `json` (takma adı `json`) kullanır. `add_routes` dışındaki her şey isimsiz bir namespace içindedir (dosyaya özel).

#### Üst düzey sabitler (isimsiz namespace'in dışında)

- `kMaxResultSize` = 60 * 1024 bayt. Asistana gönderilen en uzun yanıt metni. Fazlası yalnızca asistanın bağlamını (context) doldurur.
- `kMaxQuerySize` = 500 bayt. `search_docs` için en uzun sorgu, birkaç cümlelik bir soru.
- `kMaxSections` = 8. Bir `search_docs` cevabındaki en çok bölüm.
- `kMaxDocsBody` = 16 * 1024 bayt. `/mcp/docs`'taki en büyük gövde.
- `kDocsCalls` = `/mcp/docs`'ta bir adresten 60 saniyede 60 çağrı (`Scope::SameIp`, engelleme süresi yok).
- `kProtocols` = `"2025-11-25"`, `"2025-06-18"`, `"2025-03-26"`, `"2024-11-05"`. Sunucunun kabul ettiği MCP sürümleri. İlki en yenisidir ve yedek (fallback) olarak kullanılır.
- `kInstructions` = `initialize` içinde gönderilen bir metin. Asistana şunu söyler: `list_games` ile başla, istemci kodundan önce `search_docs`/`read_doc` ile dokümanları oku, sunucu kodu Kumi'dir, `save_code`, `test_code` kullan, `publish_code` yalnızca kullanıcı canlıya almak istediğinde kullanılır ve canlı bir oyunu değiştiren araçlar önce kullanıcıya sorar.
- `kDocsInstructions` = aynısının `/mcp/docs` için olanı: Ansekai nedir, buradan hiçbir oyuna ya da hesaba erişilmez, önce ara, kullandığın sayfanın adresini söyle, cevap dokümanlarda yoksa bunu da söyle.

#### `const Router *router`
`add_routes` tarafından atanan işaretçi. Yalnızca `call` kullanır. `add_routes` çağrılmadan önce null'dır (o zaman route'lar henüz olmadığı için buna ulaşılamaz).

#### `struct Result { std::string text; bool error }`
Bir aracın döndürdüğü şey: metin ve bunun hata olup olmadığı. MCP'deki `content` ve `isError` alanlarına dönüşür.

#### `struct Tool`
Tek bir araç. Alanlar: `name`, `title`, `description` (hepsi sabit metinlere işaret eden `string_view`), `scope` (boşsa herhangi bir token), `read_only` ve `destructive` (asistan için ipuçları, MCP annotation'ları olarak gösterilir), `schema` (argümanların JSON Schema'sı) ve `run` (özgün `Request`'i, `Access`'i ve argüman JSON'unu alıp bir `Result` döndüren fonksiyon).

#### `struct Kind` ve `kKinds`
Üç tür sunucu kodunu ve API route'larını tarif eder: `name`, `list` (liste route'u), `detail` (okuma route'u), `id` (id alanının adı), `base` (POST route'larının öneki; `/create`, `/save`, `/test`, `/publish`, `/delete` eklenir).

| name | list | detail | id field | base |
|---|---|---|---|---|
| plugin | /api/game/plugins | /api/game/plugin | pluginId | /api/game/plugins |
| loop | /api/game/loops | /api/game/loop | loopId | /api/game/loops |
| room | /api/game/rooms | /api/game/room-template | templateId | /api/game/rooms/templates |

#### `std::string text_arg(const json &args, const char *name)`
Metin (string) tipinde bir argümanı okur. Argüman yoksa ya da string değilse boş string döndürür. Yani araçlar için "eksik" ile "yanlış tip" aynı görünür. Hemen hemen her araç tarafından kullanılır.

#### `std::string escaped(std::string_view text)`
Metni sorgu dizesi (query string) için yüzde-kodlar (percent-encode). Harfleri, rakamları, `-`, `_`, `.`, `~` karakterlerini korur; diğer her bayt `%XX` olur (büyük harf hex). Sorgu elle birleştirildiği için gereklidir. Örnek: `"a b"` metni `a%20b` olur.

#### `Result clipped(std::string text, bool error = false)`
`kMaxResultSize` değerinden uzun metni keser ve sonuna `"\n... (cut, the answer was longer)"` ekler; böylece asistan yanıtın kesildiğini bilir. Kesim bütün bir harften sonra yapılır (`core::start_of`), JSON'u yine de ortadan bölebilir. Hemen hemen her dönüşte kullanılır.

#### `std::string written(const json &value, int indent = 2)`
Bir cevabın JSON metni. UTF-8 olmayan bir harf yerine işaret konur, cevap bu yüzden bozulmaz. Tool'lar ve `answer` bununla yazar.

#### `Result call(const Request &original, std::string_view method, std::string path, std::string query = "", const json &body = nullptr)`
Modülün kalbi. Bir panel route'unu süreç içinde çağırır.

1. `oauth::route_scope(method, path)` ile route'un hangi scope'u gerektirdiğini sorar. Scope yoksa (route, token'ların kullanabileceği bir route değildir) `"Not allowed: ... is not a route an assistant can use."` döner. Sonra `oauth::bearer_access(original)` sonucunda bu scope bulunmalıdır; yoksa `"Not allowed: this needs the X scope..."` döner, böylece asistan kullanıcıya neye izin vermesi gerektiğini söyleyebilir.
2. İç bir `Request` oluşturur: metot, yol, sorgu, gövde (JSON'un metne dökülmüş hali, null ise boş), `Authorization` başlığı (özgün istekten kopyalanır) ve `Content-Type: application/json` başlığı; ayrıca `peer` ve `secure` alanlarını kopyalar.
3. `router->handle(inner)` çalıştırır.
4. 401 veya 403, bir "Not allowed ... connect again" hatasına dönüşür. 400 ve üzeri diğer durum kodları `error = true` ile `"Error <status>: <body>"` olur. Aksi halde gövde sonuçtur.

Yan etkiler: panel route'u ne yapıyorsa (veritabanı yazmaları vb.). Çağıran thread'i bloklar (`/mcp` POST route'u `RouteMode::Blocking` olarak kaydedilmiştir). Uç durum: route'un kendi kontrolleri yine çalışır, bu yüzden token'ın oyunları dışındaki bir oyun 403/404 benzeri hatalar döndürür.

#### `const Kind *kind_of(const json &args)`
`kind` argümanının adını taşıyan `Kind`'ı bulur. `kKinds` içine bir işaretçi döndürür; bilinmiyorsa ya da eksikse null döner.

#### `Result missing(std::string_view what)`
`"Missing or wrong argument: <what>"` şeklinde bir hata `Result`'ı döndürür. Tüm araçlar doğrulama için bunu kullanır.

#### `bool owns(const Access &access, const std::string &game)`
Metin veritabanının yazdığı gibi bir kimlikse (`db::id(game) == game`, tool'un kalanı bu metinle devam eder), token oyuna erişiyorsa (`oauth::reaches_game`) ve oyun satırı mevcutsa, `owner_id` token'ın kullanıcısına eşitse ve `deleted_at IS NULL` ise true döner. Thread'in veritabanı bağlantısında (`db::thread_connection()`) SQL çalıştırır, parametreler `$1`, `$2` ile geçirilir. Bir route çağırmak yerine veritabanını kendisi okuyan `read_logs` tarafından kullanılır.

#### `json object_schema(json properties, std::vector<std::string> required)`
Bir JSON Schema nesnesi kurar: `type: object`, özellikler (properties), `required` ve `additionalProperties: false`.

#### `kGameId`, `kKind`, `kCodeId`
Yeniden kullanılabilir şema parçaları: oyun id'si string'i (`list_games` çıktısından), `plugin|loop|room` değerlerinden oluşan kind enum'u ve kod id'si string'i (`list_code` çıktısından).

#### `kSettings`
`create_code` ve `save_code` araçlarının isteğe bağlı `settings` nesnesinin şeması: tamsayı `tickRate`, `maxPlayers`, `emptyClose`, `lifetime`, `matchSize`, `matchWait` ve boolean `playersOpen`. Açıklamada şöyle denir: oda şablonu tickRate değeri 1, 2, 4, 8, 16, 32, 64 veya 128'dir; loop tickRate değeri 1 ile 60 arasındadır ve yalnızca oluşturma sırasında verilir; `emptyClose`, `lifetime` ve `matchWait` saniye cinsindendir; `playersOpen`, istemcilerin `rooms.create` ile oda açmasına izin verir. Bu dosya değerleri kontrol etmez; "route'lar her değeri kontrol eder".

#### `json with_settings(const json &args, json body)`
`args.settings` bir nesne ise her anahtarı `body` içine kopyalar (aynı anahtarların üzerine yazar). Gövdeyi döndürür. Yani ayarlar POST gövdesinde düz (flat) olarak gönderilir.

#### `std::string address_of(slug, anchor)` ve `json with_address(value, slug, anchor)`
Bir sayfanın herkese açık adresi: ayarlardaki `docs_url`'in sonundaki `/` atılmış hâli, ardından `/slug` ve `#anchor`. Admin dokümanların adresini yazmadıysa boştur. `with_address` onu cevaba `url` olarak ekler ya da hiç yazmaz.

#### `std::vector<Tool> make_docs_tools()`
Dokümanların iki aracı. `/mcp/docs`'ta yalnızca bunlar vardır, `make_tools()` de bunlarla başlar. İkisinin de scope'u yoktur, ikisi de bir route çağırmaz ve aldığı `Access`'e bakmaz. İkisi de `site::docs::current()`'ı, yani yayınlanmış sayfaların dizinini okur (bkz. [backend-site](../backend-site/part-1.md#srcsitedocs_searchcpp--dokümanlarda-arama)).

- **`search_docs`** (scope yok, salt okunur). `query` argümanı, bir soru ya da kelimeler (1 ile 500 bayt arası, değilse `missing`). `{"results": [...]}` ile en fazla 8 bölüm döner, en iyisi başta: sayfanın `slug`, `title` ve `section`'ı, `heading` (sayfanın başı için boş), `url` ve en iyi yerin çevresinden en fazla 600 baytlık bir `piece`. Hiçbir şey eşleşmezse: `results: []`, bir not ve asistan seçebilsin diye `all` (her sayfanın slug, title, section bilgisi).
- **`read_doc`** (scope yok, salt okunur). `slug` argümanı, isteğe bağlı ve en fazla 500 baytlık `heading`. Sayfanın Markdown'ıyla `{"doc": {slug, title, section, url, body}}` döner; `heading` verilirse yalnızca o bölümü ve altındakileri (`site::docs::below`). Başlık büyük küçük harfe bakılmadan yazılabilir, anchor'ı da olur. Olmayan bir sayfa hatadır; olmayan bir başlıkta hata, sayfadaki başlıkları sayar.

#### `std::vector<Tool> make_tools()`
`/mcp`'nin araç listesini bir kez kurar: önce dokümanların ikisi, sonra kaynak koddaki sırayla bunlar:

- **`list_games`** (`games:read`). SQL: token'ın kullanıcısına ait, silinmemiş oyunlar, `created_at` sırasına göre; yalnızca `reaches_game`'in izin verdiği oyunları tutar. `{"games":[{id,name,created (YYYY-MM-DD UTC)}]}` döndürür.
- **`get_game`** (`games:read`). `gameId`. `GET /api/game?id=`. Bir oyunun ayarları: modüller, kimlik doğrulama (auth), SDK anahtarları, limitler.
- **`create_game`** (`games:write`, salt okunur değil). `name` zorunlu, `region` isteğe bağlı. `POST /api/games`. Açıklamada, yalnızca kullanıcı her oyuna izin verdiyse çalıştığı yazar.
- **`list_code`** (`code:read`). `gameId`, `kind`. Kind'ın `list` route'una `GET`. Canlı ve kayıtlı sürümler ile en yeni log satırları.
- **`read_code`** (`code:read`). `gameId`, `kind`, `id`, isteğe bağlı `withGraph`. Kind'ın `detail` route'una `id=<game>&<idField>=<id>` ile `GET`. `withGraph` true değilse (ya da sonuç bir hataysa veya bir JSON nesnesi değilse), yanıttaki, `graph` anahtarı null olmayan her nesne değerinde graph, "left out, read_code with withGraph true returns it" metniyle değiştirilir. Graph, panelde çizilen Kumi görsel grafiğidir; büyüktür.
- **`create_code`** (`code:write`). `gameId`, `kind`, `name` zorunlu; `source`, `settings` isteğe bağlı. `POST <base>/create`; `gameId`, `name`, `source` artı settings gönderilir. Kaydedilir, canlıya alınmaz.
- **`save_code`** (`code:write`). `gameId`, `kind`, `id`, `source` zorunlu (boş source yine de kontrolü geçer, yalnızca gameId, kind, id kontrol edilir). `POST <base>/save`; kind'ın id alanı, `source`, settings gönderilir. `publish_code` çağrılana kadar canlı değildir.
- **`test_code`** (`code:write`). Kind yalnızca `plugin` veya `loop` olabilir (room için missing hatası verir). `POST <base>/test` ile id, `source` gönderir; plugin için ayrıca `name` (= `handler`), `kind` (= `handlerKind`, şema metnine göre "rpc by default"; araç verilmediğinde boş string gönderir ve varsayılanı route'a bırakır), `playerId` ve nesne ise `params` gönderilir. Bir loop `start` ve bir tick çalıştırır. Kodu canlıya almadan çalıştırır.
- **`publish_code`** (`code:publish`, yıkıcı). `POST <base>/publish`. Kayıtlı sürümü tüm oyuncular için canlıya alır.
- **`delete_code`** (`code:delete`, yıkıcı). `POST <base>/delete`. Kodu tüm sürümleriyle kaldırır; geri alınamaz.
- **`set_sign_in_methods`** (`games:write`). `gameId`, isteğe bağlı boolean `emailPassword` ve `guest`. Verilen her boolean için `POST /api/game/auth-method` ile bir çağrı yapılır; method `email_password` veya `guest`, ayrıca `enabled`. İlk hatada durur. `emailPassword is on. guest is off. ` gibi bir metin döndürür; hiçbiri verilmezse `missing`.
- **`list_api_routes`** (scope yok). `oauth::token_routes()` üzerinde döner ve method, path, scope ve `allowed` (token'da o scope var mı) döndürür. Bir not ekler: GET oyunu sorguda `id` olarak, POST gövdede `gameId` olarak alır.
- **`read_logs`** (`logs:read`). `gameId`, `kind`. `owns(...)` gerekir, yoksa "Not allowed: this assistant doesn't reach that game." yanıtı verir. `{"lines": logs::recent(connection, kind name, game)}` döndürür. Veritabanını bir route üzerinden değil, doğrudan okur.
- **`list_players`** (`players:read`). `gameId`, isteğe bağlı `search` ve tamsayı `page` (en az 1). `GET /api/game/players?id=&search=&page=`. Araç açıklaması "newest first, 50 a page" der (bunu route belirler, araç kontrol etmez). Not: sorgu dizesi boş `gameId` kontrolünden önce kurulur; kontrol çağrıdan önce geldiği için zararsızdır.
- **`read_data`** (`data:read`). `gameId`, isteğe bağlı `playerId`. `GET /api/game/data`.
- **`read_content`** (`data:read`). `gameId`. `GET /api/game/content`. Her dildeki metinler ve uzaktan yapılandırma (remote config) (taslak, diller, varsayılan dil, sürümler, canlı sürüm).
- **`save_content`** (`data:write`). `gameId` ve `texts`, `config`, `languages`, `defaultLanguage` alanlarından herhangi biri, `POST /api/game/content/save` gövdesine olduğu gibi kopyalanır. Yalnızca taslağı değiştirir. Değer kuralları araç açıklamasındadır; route bunları kontrol eder.
- **`publish_content`** (`data:write`, yıkıcı). `gameId`; `version` bir tamsayıysa o sürümle `POST /api/game/content/rollback`, değilse `POST /api/game/content/publish`.
- **`get_metrics`** (`metrics:read`). `gameId`, `range` değeri `1h`, `24h`, `7d`, `30d`, `90d` değerlerinden biri (boşsa varsayılan `24h`; enum yalnızca şemadadır, doğrulamayı route yapar). `GET /api/game/metrics`.
- **`call_api`** (burada scope yok, yıkıcı, salt okunur değil). `method` GET veya POST, `path`, isteğe bağlı `query` (nesne) ve `body` (nesne). Yol `/api/games`, `/api/game` olmalı veya `/api/game/` ile başlamalıdır, aksi halde `missing`. String olmayan sorgu değerleri JSON metni olarak yazılır. Gövde yalnızca POST için gönderilir. Gerçek izin `call` içinde kontrol edilir (route scope'u ve token scope'ları). Özel aracı olmayan route'lar için kaçış yoludur (escape hatch).

#### `const std::vector<Tool> &tools()`
İlk kullanımda `make_tools()` tarafından bir kez kurulan, fonksiyon yerelindeki (function-local) bir static değer döndürür (C++'ta thread-safe). Herkes için aynı liste.

#### `const std::vector<Tool> &docs_tools()`
Aynısının `make_docs_tools()` için olanı. `tools()`'un süzülmüş hâli değil, ayrı bir listedir; `make_tools()`'a eklenen bir araç kendiliğinden `/mcp/docs`'a geçmez.

#### `bool allowed(const Tool &tool, const Access &access)`
Aracın scope'u yoksa ya da token'ın `scopes` listesi onu içeriyorsa true döner. `tools/list` ve `tools/call` içinde kullanılır.

#### `Response answer(int status, const json &body)`
JSON gövdeli, `Access-Control-Allow-Origin: *` ve `Cache-Control: no-store` başlıklı bir HTTP yanıtı kurar.

#### `bool known_id(const json &id)`
JSON-RPC'nin id saydığı şeyler: bir metin, bir sayı ya da null. Cevapta olduğu gibi geri döner, bu yüzden başka her şey geçersiz bir istektir (HTTP 400, `-32600`, null `id` ile).

#### `json rpc_error(const json &id, int code, std::string_view message)`
JSON-RPC hata nesnesi. Kullanılan kodlar: -32700 ayrıştırma hatası (parse error), -32600 geçersiz istek, -32602 bilinmeyen araç, -32601 metot bulunamadı.

#### `json rpc_result(const json &id, json result)`
JSON-RPC başarı nesnesi.

#### `Response unauthorized(const Request &request)`
`WWW-Authenticate: Bearer resource_metadata="<issuer>/.well-known/oauth-protected-resource/mcp"` başlıklı 401 (RFC 9728: asistan yetkilendirme sunucusunu böyle bulur ve kullanıcıdan oturum açmasını ister). Bir `Authorization` başlığı gönderilmişse `, error="invalid_token"` eklenir. Bu başlığı CORS ile de dışarı açar. Gövde `{"error":"unauthorized"}`.

#### `json tool_json(const Tool &tool)`
Bir aracın MCP tarifi: name, title, description, `inputSchema` ve `annotations` (title, `readOnlyHint`, `destructiveHint`, `openWorldHint` her zaman false).

#### `struct Desk`
İki adresten birinin ne olduğu: `info` (cevabındaki `serverInfo`), `instructions` ve kendi `tools` listesine bir referans.

#### `Response reply(const Request &request, const Desk &desk, const Access &access)`
Bir desk için tek bir mesajı cevaplar. İki işleyici de burada biter. Ayrıntılar:
- `initialize`: istenen `protocolVersion` `kProtocols` içindeyse onu, değilse en yenisini yanıtlar. Capabilities: `listChanged: false` ile tools. Ek olarak desk'in `serverInfo`'su ve talimatları.
- `ping`: boş sonuç.
- `tools/list`: yalnızca izin verilen araçlar.
- `tools/call`: `name` ve `arguments` (nesne olmayan argümanlar `{}` olur). Bilinmeyen ya da izin verilmeyen araç: JSON-RPC hatası -32602 "Unknown tool: name" (scope'u olmayan bir araç bilerek bilinmiyormuş gibi görünür).
- diğer her şey: -32601.
- `id` içermeyen mesajlar (notification), bilinmeyen bir metot olsa bile boş gövdeli `202` alır. Batch'ler (JSON dizileri) geçersiz istek olarak reddedilir (mesaj bir nesne olmalıdır); liste ya da nesne olan bir `id` de öyle.

#### `Response handle(const Request &request)`
`POST /mcp` için istek işleyicisi; yukarıdaki akışta anlatılmıştır. Token'ın `Access`'ini alır ya da `unauthorized` ile cevap verir, sonra `tools()` ile `reply`. `serverInfo`: name `ansekai`, title `Ansekai`, version derleme tarafından tanımlanan `ANSEKAI_VERSION` makrosundan. Kimlik doğrulama ayrıştırmadan önce çalışır, bu yüzden kötü bir token ayrıştırma hatalarını asla görmez.

#### `Response handle_docs(const Request &request)`
`POST /mcp/docs` için istek işleyicisi. Sitenin kapısı her route'tan önce olduğu gibi ondan da önce çalışır: kapalı bir site, bir node ve kurulmamış bir sunucu burada da `GET /api/docs`'taki gibi 404 verir.
1. Çağrıyı adresine sayar (`kDocsCalls`, bir IPv6 adresi /64'ü olarak sayılır). Limitin üstünde: `{"error":"rate_limited","retryAfter":saniye}` ve `Retry-After` başlığıyla 429. Bu makinedeki panel (`site::is_local`) sayılmaz.
2. `kMaxDocsBody`'den büyük bir gövdeyi 413 `body_too_large` ile reddeder.
3. `docs_tools()` ve boş bir `Access{}` ile `reply`. `Authorization` başlığı hiç okunmaz; yani bir token fazladan bir şey açmaz, yanlış bir token da bir şeyi kapatmaz. `serverInfo`: `ansekai-docs`, `Ansekai Docs`, sürüm `1`. Hangi derlemenin çalıştığı yalnızca bir hesaba söylenir.

#### `Response preflight(const Request &)`
`OPTIONS /mcp` ve `OPTIONS /mcp/docs` için CORS preflight: izin verilen metotlar `POST, OPTIONS`, izin verilen başlıklar `Content-Type, Authorization, Mcp-Protocol-Version, Mcp-Session-Id`, açığa çıkarılan `WWW-Authenticate`, max age 86400 ile 204. Her origin'e (`*`) izin verir; erişim çerezlere (cookie) değil bearer token'a bağlı olduğu ve dokümanlar herkese açık olduğu için bu güvenlidir.

#### `Response no_stream(const Request &)`
İki adresin `GET` ve `DELETE`'i için: `Allow: POST, OPTIONS` ile 405 `method_not_allowed`. Açılacak ya da kapatılacak bir akış veya oturum yoktur.

#### `void ansekai::mcp::add_routes(Router &routes)` (tanım)
`router = &routes` atar ve `POST /mcp` (`RouteMode::Blocking`, çünkü araçlar veritabanı işi yapar ve başka route'ları çağırır) ile `POST /mcp/docs` (o da `Blocking`, dizin bir sayfanın değişip değişmediğini veritabanına sorar) route'larını, sonra ikisi için de `OPTIONS`, `GET` ve `DELETE`'i kaydeder.

## Ayarlar, sabitler ve limitler

| name | value | meaning |
|---|---|---|
| `kMaxResultSize` | 61440 bayt | yanıt metni üst sınırı, sonra bir notla kesilir |
| `kMaxQuerySize` | 500 bayt | en uzun docs arama sorgusu ve `read_doc`'un en uzun başlığı |
| `kMaxSections` | 8 | bir `search_docs` cevabındaki en çok bölüm |
| `kMaxDocsBody` | 16384 bayt | `/mcp/docs`'taki en büyük gövde |
| `kDocsCalls` | 60 saniyede 60, adres başına | `/mcp/docs` limiti |
| `kProtocols` | 2025-11-25, 2025-06-18, 2025-03-26, 2024-11-05 | kabul edilen MCP sürümleri, ilki varsayılandır |
| CORS max age | 86400 s | preflight önbelleği |
| default metrics range | `24h` | `get_metrics` |
| JSON-RPC codes | -32700, -32600, -32601, -32602 | ayrıştırma, geçersiz istek, metot bulunamadı, bilinmeyen araç |
| `ANSEKAI_VERSION` | derleme makrosu | `serverInfo.version` içinde bildirilir |

Araçların kullandığı scope'lar: `games:read`, `games:write`, `code:read`, `code:write`, `code:publish`, `code:delete`, `logs:read`, `players:read`, `data:read`, `data:write`, `metrics:read`. `search_docs`, `read_doc`, `list_api_routes` ve `call_api` araçlarının araç scope'u yoktur.

## Dikkat edilecek tuzaklar

- Güvenlik araçlarda değil, panel route'larında ve `oauth::route_scope` içindedir. Veritabanını doğrudan okuyan araçlar (`list_games`, `read_logs`) erişimi kendileri kontrol etmelidir (`reaches_game`, `owns`). Veritabanını doğrudan kullanan yeni bir araç da aynısını yapmalıdır.
- `make_docs_tools()` içindeki her şey internetteki herkese açıktır. Oradaki bir araç `call`'ı, `Access`'i ya da bir hesaba ait bir şeyi kullanmamalıdır.
- `call` yalnızca `Authorization` başlığını iletir. Panel route'u başka başlıklara ya da çerezlere ihtiyaç duyuyorsa onları göremez.
- `call_api`'nin kendi scope'u yoktur, bu yüzden her token'a görünür. Güvenlik `call` içindeki route scope kontrolünden gelir. Bu kontrolü asla atlama.
- Scope'u olmayan bir araç `tools/list` içinde gizlenir ve `tools/call` içinde "Unknown tool" yanıtı verir. `call` içindeki kontrol, "needs the X scope" gibi daha yardımcı mesajı yalnızca görünür araçlar için verir.
- Elle sorgu dizesine konan her değerde `escaped` kullanılmalıdır.
- `clipped`, JSON'u ortadan kesebilir; asistan "(cut ...)" notunu alır ama geçerli bir JSON almaz.
- Oda için `kKinds` içindeki `base` değeri `/api/game/rooms/templates`'tir ve `list` değerinden (`/api/game/rooms`) farklıdır. Bunları karıştırmak oda araçlarını bozar.
- Route işleyicisi `Blocking`'dir: yavaş bir panel route'u o worker thread'i bloklar.
- `router` ham bir global işaretçidir; `add_routes` herhangi bir istekten önce ve yalnızca bir kez, yaşamaya devam eden bir router ile çağrılmalıdır.
- `readOnlyHint` ve `destructiveHint` bayrakları yalnızca ipucudur; hiçbir şeyi zorunlu kılmaz.
- `list_players` ve `read_data`, `gameId` kontrolünden önce sorguyu kurar; şimdilik sorun yok, ama kontrolü çağrıdan önce tutun.

## Nasıl değiştirilir

1. **Bir panel route'unu saran yeni bir araç ekleme.** Önce route'un `oauth` içinde (oauth modülündeki `route_scope` ve `token_routes`) doğru scope ile bir token route'u olduğundan emin olun. Sonra `backend/src/mcp/mcp.cpp` içindeki `make_tools()` fonksiyonuna `tools.push_back({name, title, description, scope, read_only, destructive, object_schema(...), lambda})` ekleyin. Lambda içinde argümanları `text_arg` ile okuyun, `missing(...)` ile doğrulayın ve `call(request, "GET" or "POST", path, query, body)` döndürün. Sorgu değerlerini `escaped` ile kaçırın.
2. **Veritabanını kendisi okuyan yeni bir araç ekleme.** Yukarıdakiyle aynı, ama `Access` parametresini alın, `owns(access, game)` (veya `reaches_game`) kontrolünü yapın, `$1` parametreleriyle `ansekai::db::thread_connection().query(...)` kullanın ve `clipped(written(json...))` döndürün.
3. **Yeni bir sunucu kodu türü ekleme.** `kKinds` içine bir satır ekleyin (ve `std::array<Kind, 3>` değerini 4 yapın), adı `kKind` içindeki `enum`'a ekleyin ve ilgili panel route'larının var olduğundan emin olun (`list`, `detail`, `base/create|save|test|publish|delete`). `test_code`'un `room` değerini reddeden kendi kontrolü ve kendi `plugin` dalı vardır, ona da bakın.
4. **Yeni bir MCP protokol sürümünü destekleme.** Metni `kProtocols` listesinin başına ekleyin (ilki yedektir). Yanıtların o sürüme hâlâ uyduğunu kontrol edin.
5. **Yanıt boyutunu değiştirme.** `kMaxResultSize` değerini değiştirin. `search_docs` ve `read_code` araçlarının zaten `clipped` kullandığını unutmayın.
6. **Dokümanlardaki aramayı değiştirme.** O, `backend/src/site/docs_search.cpp` dosyasıdır, iki adres de onu kullanır.
