# ARCHITECTURE: backend/src/mcp

Her sembolün ayrıntılı açıklaması: [guide/tr/backend-mcp/part-1.md](../../../guide/tr/backend-mcp/part-1.md). Modül dizini: [guide/tr/backend-mcp/README.md](../../../guide/tr/backend-mcp/README.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

Önce kısa sözlük. **Ansekai** oyun backend'idir (sunucu programı `ansekai`). **Tsunagi** onun io_uring ağ motorudur. **Kura** nesne deposudur. **Kumi** sunucu betiğidir (Luau plugin'leri, loop'lar, oda şablonları). **Plugin** istemci çağrılarına cevap verir, **loop** her tick'te çalışır, **room** (oda) bir şablondan çıkan canlı maçtır. **main** ana sunucudur, **node** bir oyunun bölgesindeki ek sunucudur. **MCP**, yapay zekâ asistanlarının konuştuğu Model Context Protocol'dür. **Panel**, oyun sahibinin web yönetim sayfasıdır; **panel API** onun `/api/...` altındaki HTTP API'sidir. **Scope**, bir OAuth token'ın adı olan izni, örneğin `code:write`.

## 1. Parçalar ve nasıl konuşurlar

Tek kaynak dosya, sınıf yok, kendi thread'i yok. İçinde iki sunucu var: `/mcp` bir hesabın oyunları üzerinde çalışır ve token ister, `/mcp/docs` herkese açık dokümanları tutar ve iki tool'u vardır.

```
backend/include/ansekai/mcp/mcp.hpp   add_routes(Router&)           (genel)
backend/src/mcp/mcp.cpp
  sabitler       kMaxResultSize 60 KB, kMaxQuerySize 500, kMaxSections 8, kMaxDocsBody 16 KB,
                 kDocsCalls dakikada 60, kProtocols, kInstructions, kDocsInstructions
  global         router (const Router*)                              (bir kez atanır)
  tipler         Result, Tool, Kind + kKinds[plugin, loop, room]
  yardımcılar    text_arg, escaped, clipped, kind_of, missing, owns,
                 object_schema, with_settings, kGameId/kKind/kCodeId/kSettings
  call()         panel route'unun process içi çağrısı
  make_docs_tools()  search_docs, read_doc  --> docs_tools() (static, bir kez kurulur)
  make_tools()   o ikisi ve 20 tane daha  --> tools() (static, bir kez kurulur)
  protokol       Desk, reply, handle, handle_docs, unauthorized, answer, rpc_error,
                 rpc_result, tool_json, allowed, preflight, no_stream
```

Onunla kim konuşur: HTTP üzerinden bir yapay zekâ asistanı (Caddy ya da Next.js rewrite ile backend'e gelir). `backend/src/main.cpp`, `ansekai::mcp::add_routes(server.router())` çağırır.

O kiminle konuşur:

- `ansekai::oauth`: `bearer_access` (token'dan `Access`), `route_scope` (bir route hangi scope ister), `reaches_game`, `token_routes`, `issuer`.
- `ansekai::http::Router`: `handle(inner)` bir panel route'unu ağ olmadan çalıştırır.
- `ansekai::db`: `list_games`, `owns` için `thread_connection().query(...)`.
- `ansekai::site::docs`: dokümanların iki tool'u için `current()` (yayınlanmış sayfaların dizini), `Index::search`, `Index::find`, `below` ve `parts_of`, bkz. [site](../site/ARCHITECTURE.tr.md). Bir sayfanın adresi için `ansekai::site::settings()->docs_url`, limit için `ansekai::site::is_local`.
- `ansekai::limits::Limiter`: bir adresin `/mcp/docs` çağrıları.
- `read_logs` için `ansekai::logs::recent`.
- `serverInfo.version` için derleme makrosu `ANSEKAI_VERSION`.

## 2. Ana veri akışları

### Bir istek

```
Asistan
  | POST /mcp  Authorization: Bearer T   {"jsonrpc":"2.0","id":1,"method":...}
  v
handle()
  bearer_access(T) --yok--> 401 + WWW-Authenticate (unauthorized)
  JSON ayrıştır ----bozuk-> 400 {-32700}
  nesne değil / method yok -> 400 {-32600}
  "id" yok ---------------> 202 boş (bildirim)
  method'a göre
    initialize  -> sürüm kProtocols'te mi? değilse en yenisi; capabilities; instructions
    ping        -> {}
    tools/list  -> tools(), allowed(tool, access) ile süzülür
    tools/call  -> tool'u bul; yok ya da izinsiz -> -32602 "Unknown tool"
                   tool->run(request, access, args) -> Result
                   -> {content:[{type:text,text}], isError}
    diğer       -> -32601
```

### Dokümanlara bir istek

```
Herhangi biri
  | POST /mcp/docs   (Authorization başlığına bakılmaz)
  v
site::gate          kapalı site, node, kurulmamış sunucu --> 404, GET /api/docs gibi
handle_docs()
  Limiter: bir adresten dakikada 60 çağrı, IPv6'da /64 --üstü--> 429 + Retry-After
  16 KB'tan büyük gövde --> 413
  reply(request, {ansekai-docs, kDocsInstructions, docs_tools()}, Access{})
      yukarıdaki mesajların aynısı, ama listede yalnızca search_docs ve read_doc var
```

`handle` da `handle_docs` da `reply` ile biter. `reply`, kendisine verilen `Desk` için tek bir mesajı cevaplar: sunucunun kendini nasıl tanıttığı, talimatları ve tool listesi. `docs_tools()`, `tools()`'un süzülmüş hâli değil, ayrı bir listedir: `make_tools()`'a eklenen bir tool `/mcp/docs`'ta görünemez.

### Panel route'unu saran bir tool (örnek `save_code`)

```
run(): kind_of, text_arg kontrolleri  --kötü--> missing(...) (isError)
  call(request, "POST", kind->base + "/save", "", with_settings(args, body))
     route_scope(method, path) --yok--> "Not allowed: ... not a route an assistant can use"
     bearer_access(request).scopes onu içermiyorsa --> "Not allowed: this needs the X scope"
     iç Request kur (yalnızca Authorization + Content-Type, peer ve secure kopyalanır)
     router->handle(inner)    <-- panel route'u token'ı ve oyunu TEKRAR kontrol eder
     401/403 -> "Not allowed ..." (isError)
     >= 400  -> "Error <status>: <body>" (isError)
     değilse -> clipped(body)
```

### Veritabanını kendisi okuyan tool (`list_games`, `read_logs`)

```
run(): argümanları doğrula
  oauth::reaches_game + owner_id kontrolü (SQL)
  clipped(written(json))
```

### Dokümanların tool'ları (`search_docs`, `read_doc`)

```
search_docs: docs::current()->search(query, 8)
   sonuç var --> {"results": [{slug, title, section, heading, url, piece}]}
   sonuç yok --> {"results": [], "note", "all": her sayfa slug, title ve section ile}
read_doc: docs::current()->find(slug)
   heading boş --> {"doc": {slug, title, section, url, body}}
   heading     --> docs::below(page, heading) --yok--> sayfanın başlıklarıyla isError
                   {"doc": {..., heading, body}}, yalnızca o bölüm
```

`url`; ayarlardaki `docs_url`, slug ve başlığın anchor'ıdır. Dokümanlarının yerini söylemeyen bir site onu hiç yazmaz.

## 3. Durum ve nerede durur

- Bellek: global `router` işaretçisi (`add_routes` içinde bir kez atanır) ve `tools()` ile `docs_tools()` içindeki fonksiyon-yerel static listeler. Başladıktan sonra salt okunurdurlar. `handle_docs`'un `Limiter`'ı her adresin çağrılarını sayar. Dokümanların dizini site modülünündür.
- Oturum yok. `initialize` oturum açmaz, `Mcp-Session-Id` yalnızca CORS başlıklarında izinlidir, hiç verilmez.
- Veritabanı (bu modül yalnızca okur): `games` (sahip, silindi bayrağı, oluşma zamanı) ve `logs::recent` ile oyun logları. Token'lar ve izinler oauth modülünün tablolarındadır.
- Dosya: yok. Değişen her şeyi (kod, içerik, oyunlar) tool'ların çağırdığı panel route'ları değiştirir.

## 4. Thread'ler ve kilitler

- `POST /mcp` ve `POST /mcp/docs`, `RouteMode::Blocking` ile kayıtlıdır; yani ağ thread'inde değil, thread havuzunda çalışırlar. Yavaş bir panel route'u o worker'ı bloklar.
- Modülde mutex yok. `tools()`, `docs_tools()` ve limiter fonksiyon-yerel static'tir; C++ bunları bir kez ve thread-güvenli kurar, limiter kendi sayaçlarını kendi kilitler. `Tool` nesneleri sonra yalnızca okunur.
- `db::thread_connection()` her worker thread'e kendi bağlantısını verir, paylaşım yok.
- `OPTIONS`, `GET`, `DELETE` route'ları varsayılan modu kullanır ve iş yapmaz.
- İçteki `router->handle(inner)` aynı çağrının içinde, aynı thread'de çalışır (yeni thread yok). (unclear: aynı anda çok `/mcp` çağrısı varken thread havuzuna ihtiyaç duyan bir panel route'u havuzu aç bırakır mı; buradaki kod bunu korumuyor.)

## 5. Nasıl bozulur, nasıl toparlanır

| Hata | Sonuç |
|---|---|
| Token yok, kötü, süresi bitmiş | HTTP 401, `WWW-Authenticate: Bearer resource_metadata=...`; başlık gönderildiyse ayrıca `error="invalid_token"` |
| Gövde JSON değil | HTTP 400, JSON-RPC `-32700` |
| JSON bir istek nesnesi değil (dizi/batch dahil) ya da `id`'si bir liste veya nesne | HTTP 400, `-32600` |
| Bildirim (`id` yok) | HTTP 202, boş gövde, bilinmeyen metot olsa bile |
| Bilinmeyen ya da gizli tool | HTTP 200, `-32602`. `/mcp/docs`'ta bu, iki tool'u dışındaki her tool'dur |
| `/mcp/docs`'a bir adresten dakikada 60'tan çok çağrı | HTTP 429 `rate_limited`, `retryAfter` ve `Retry-After` ile, sayı düşene kadar |
| `/mcp/docs`'ta 16 KB'tan büyük gövde | HTTP 413 `body_too_large` |
| Olmayan bir sayfa ya da başlık | `isError`; başlık için sayfadaki başlıklar yazılır |
| Bilinmeyen metot | HTTP 200, `-32601` |
| Kötü tool argümanı | HTTP 200, `isError: true`, "Missing or wrong argument: ..." |
| `call` içinde scope eksik | scope adıyla `isError`, asistan kullanıcıya söyleyebilsin diye |
| Panel route'u 401/403 döner | `isError`, "Not allowed ... connect again" |
| Panel route'u 400 ve üstü döner | `isError`, `Error <status>: <body>` |
| Cevap 60 KB'tan uzun | 60 KB içinde bütün bir harften sonra kesilir, not eklenir (JSON'u bozabilir) |

Onarılacak durum yok; toparlanma "asistan tekrar sorar"dır. `set_sign_in_methods` işin yarısını yapabilir: `emailPassword` başarılı olup `guest` başarısız olursa ilk değişiklik kalır. (unclear: bir tool içinde veritabanı exception'ı fırlarsa ne olur; `mcp.cpp` içinde try/catch yok, dıştaki HTTP katmanı karar verir.)

## 6. Güvenlik sınırları

Güvendikleri:
- Token'ın kim olduğunu, scope'larını ve oyunlarını `oauth::bearer_access` söyler.
- Token'ların hangi route'lara erişebildiğini `oauth::route_scope` söyler.
- Her değeri ve oyun sahipliğini tekrar kontrol eden panel route'ları.

Kendisinin kontrol ettikleri:
- Token, herhangi bir şey ayrıştırılmadan önce (kötü token ayrıştırma hatasını hiç görmez). `/mcp/docs`'ta token yoktur: `bearer_access` hiç çağrılmaz, tool'ları boş bir `Access` alır ve yalnızca bellekteki yayınlanmış sayfaları okur. Hiçbir route çağırmazlar; mesajda ne yazarsa yazsın arkalarında sunucunun başka bir şeyi yoktur.
- `/mcp/docs`'ta, mesaj okunmadan önce: adresin çağrıları ve gövdenin boyutu. Her route'un önünde duran site kapısı onun da önündedir. Bu makinedeki panel sayılmaz, site limitinde olduğu gibi.
- Scope, tool listelenmeden önce ve çağrılmadan önce. Scope'u olmayan tool gizlenir ve bilinmiyor gibi görünür.
- `call` içinde: route scope'u ve token'ın ona sahip olması, her yol için.
- `call_api` içinde: metot GET ya da POST olmalı, yol `/api/games`, `/api/game` ya da `/api/game/` altında olmalı.
- Doğrudan veritabanı tool'ları: `list_games` `reaches_game` ile süzer; `read_logs` `owns` kullanır (erişim + sahip + silinmemiş).
- Girdi biçimi: yanlış tipte `text_arg` boş döner, boş metin "eksik" demektir. `search_docs` sorgusu en fazla 500 bayttır, içinden 32 kelime sayılır. Sorgu değerleri `escaped` ile yüzde-kodlanır.

Yapmadıkları: yalnızca `Authorization` başlığını iletir, cookie'yi asla. CORS her origin'e (`*`) izin verir; bu güvenlidir, çünkü erişim cookie'ye değil bearer token'a bağlıdır, dokümanlar da zaten herkese açıktır. `/mcp/docs` sunucunun sürümünü söylemez: orada `serverInfo.version` 1'dir, `ANSEKAI_VERSION` yalnızca bir hesaba söylenir. `readOnlyHint` ve `destructiveHint` asistan için ipucudur, hiçbir şeyi zorlamaz. `kInstructions` asistana canlı bir oyunu değiştirmeden önce kullanıcıya sormasını söyler, ama bu tavsiyedir, kilit değildir.

## 7. Performans limitleri

- Cevap boyutu: `kMaxResultSize` = 61440 bayt.
- İstek boyutu: `/mcp`, `kLargeRequestPaths` içindedir; POST gövdesi `kMaxLargeRequestSize` = 640 KB'a kadar olabilir (başlık limiti normaldir: 20 KB'lık bir başlık 431 ile reddedilir). `/mcp/docs` aynı önekin altındadır; `kMaxDocsBody` = 16 KB'ın üstündeki her şeyi `handle_docs` kendisi reddeder.
- `search_docs` bellekteki dizinde arar, 40 sayfa için bir milisaniyenin çok altında. Yanında iki küçük sorgu vardır: bir sayfa değişti mi, ve sorudaki kelimelerin kökleri. En fazla 8 bölüm ve her biri için en fazla 600 baytlık bir parça döner, hepsi 6 KB kadar.
- `list_games` sahibin tüm oyunlarını okur ve her biri için `reaches_game` çağırır.
- `tools/list` her çağrıda tool JSON'unu statik listeden yeniden kurar (önbellek yok).
- CORS preflight istemcide 86400 sn önbelleğe alınır.

## 8. Nasıl test edilir

- `backend/tests/e2e/oauth.py`, `test_mcp` fonksiyonu (ve yardımcılar `mcp`, `tool`): 401 ve `WWW-Authenticate`, geçersiz token, `GET /mcp` için 405, bilinen ve bilinmeyen sürümle `initialize`, bildirimler için 202, `ping`, tool listesi scope'u izler, gizli tool `-32602` verir, docs arama ve `read_doc`, plugin akışı (`create_code`, test, loglar), içerik kaydet ve yayınla, bilinmeyen sürüme rollback, tek oyunluk izin yalnızca o oyunu gösterir, `resources/list` `-32601` verir. Aynı dosyadaki `test_oauth`, `/mcp` resource metadata'sını kontrol eder.
- Aynı dosyadaki `test_docs_mcp`: girişsiz `/mcp/docs`; token'sız, doğru token'la ve yanlış token'la hep aynı iki tool; 16 KB'lık bir gövde ve bir bayt fazlası; gerçek sorular ve ilk üçte olması gereken sayfa; eklenen, değişen, gizlenen ve silinen bir sayfa; başlıkla ve anchor'la bölümler; bir bölümün adresi; kapalı bir site; bir adresten ve bir IPv6 hattından dakikada 60 çağrı. `test_network`, bir node'un 404 verdiğini kontrol eder.
- `backend/tests/docs_search_test.cpp`: aramanın kendisi, veritabanı olmadan, bkz. [site](../site/ARCHITECTURE.tr.md).
- `backend/tests/e2e/security.py`: 20 KB başlıklı bir `POST /mcp` 431 ile reddedilir.
- `mcp.cpp` için C++ birim testi yok (unclear: grep ile bulunmadı). e2e'nin nasıl çalıştığı için [backend/tests/ARCHITECTURE.tr.md](../../tests/ARCHITECTURE.tr.md).

## 9. Nasıl eklenir ya da değiştirilir

1. **Panel route'unu saran tool.** Route'un `oauth` içinde doğru scope ile token route'u olduğundan emin ol (`route_scope` ve `token_routes`). `make_tools()` içine `tools.push_back({name, title, description, scope, read_only, destructive, object_schema(...), lambda})` ekle. Lambda'da: `text_arg`, `missing(...)` ile doğrula, `return call(request, "GET" ya da "POST", path, query, body)`. Her sorgu değeri için `escaped` kullan. `test_mcp`'ye bir kontrol ekle.
2. **Veritabanını okuyan tool.** `Access` parametresini al, `owns(access, game)` ya da `reaches_game` ile kontrol et, `ansekai::db::thread_connection()` ile `$1` parametreli sorgu yap, `clipped(written(json))` döndür.
3. **Yeni sunucu kodu türü.** `kKinds`'e bir satır ekle ve `std::array<Kind, 3>`'ü 4 yap. `kKind` içindeki `enum`'a adı ekle. `list`, `detail`, `base/create|save|test|publish|delete` route'larının var olduğundan emin ol. `test_code`'a bak: `room`'u reddeder ve yalnızca plugin için bir dalı var.
4. **Yeni MCP sürümü.** Metni `kProtocols`'in başına koy (ilki yedektir), cevapların hâlâ uyduğunu kontrol et.
5. **Cevap boyutunu değiştirmek.** `kMaxResultSize`'ı değiştir.
6. **Yeni scope.** Scope'lar oauth modülünde tanımlanır; önce orada ekle, sonra tool'da kullan. Yapay zekâ asistanları docs sayfası için `096_ai_assistants_docs.sql` migration'ı yalnızca eklemelidir: ona dokunma, yeni bir migration yaz.
7. Yeni bir tool `call`'ın scope kontrolünü **asla** atlamamalı.
8. **Herkes için bir tool.** `make_docs_tools()`, `/mcp/docs`'un listesidir ve içindeki her şey `/mcp`'de de vardır. Oraya yalnızca dokümanların her ziyaretçisinin görebileceği şeyler girer: `call` yok, `Access` yok, bir hesaba ait hiçbir şey yok.
