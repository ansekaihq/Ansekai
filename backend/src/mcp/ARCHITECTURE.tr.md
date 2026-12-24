# ARCHITECTURE: backend/src/mcp

Her sembolün ayrıntılı açıklaması: [guide/tr/backend-mcp/part-1.md](../../../guide/tr/backend-mcp/part-1.md). Modül dizini: [guide/tr/backend-mcp/README.md](../../../guide/tr/backend-mcp/README.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

Önce kısa sözlük. **Ansekai** oyun backend'idir (sunucu programı `ansekai`). **Tsunagi** onun io_uring ağ motorudur. **Kura** nesne deposudur. **Kumi** sunucu betiğidir (Luau plugin'leri, loop'lar, oda şablonları). **Plugin** istemci çağrılarına cevap verir, **loop** her tick'te çalışır, **room** (oda) bir şablondan çıkan canlı maçtır. **main** ana sunucudur, **node** bir oyunun bölgesindeki ek sunucudur. **MCP**, yapay zekâ asistanlarının konuştuğu Model Context Protocol'dür. **Panel**, oyun sahibinin web yönetim sayfasıdır; **panel API** onun `/api/...` altındaki HTTP API'sidir. **Scope**, bir OAuth token'ın adı olan izni, örneğin `code:write`.

## 1. Parçalar ve nasıl konuşurlar

Tek kaynak dosya, sınıf yok, kendi thread'i yok.

```
backend/include/ansekai/mcp/mcp.hpp   add_routes(Router&)           (genel)
backend/src/mcp/mcp.cpp
  sabitler       kMaxResultSize 60 KB, kMaxQuerySize 200, kProtocols, kInstructions
  global         router (const Router*)                              (bir kez atanır)
  tipler         Result, Tool, Kind + kKinds[plugin, loop, room]
  yardımcılar    text_arg, escaped, clipped, kind_of, missing, owns,
                 object_schema, with_settings, kGameId/kKind/kCodeId/kSettings
  call()         panel route'unun process içi çağrısı
  make_tools()   22 Tool kaydı  --> tools() (static, bir kez kurulur)
  protokol       handle, unauthorized, answer, rpc_error, rpc_result,
                 tool_json, allowed, preflight, no_stream
```

Onunla kim konuşur: HTTP üzerinden bir yapay zekâ asistanı (Caddy ya da Next.js rewrite ile backend'e gelir). `backend/src/main.cpp`, `ansekai::mcp::add_routes(server.router())` çağırır.

O kiminle konuşur:

- `ansekai::oauth`: `bearer_access` (token'dan `Access`), `route_scope` (bir route hangi scope ister), `reaches_game`, `token_routes`, `issuer`.
- `ansekai::http::Router`: `handle(inner)` bir panel route'unu ağ olmadan çalıştırır.
- `ansekai::db`: `search_docs`, `list_games`, `owns` için `thread_connection().query(...)`.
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

### Panel route'unu saran bir tool (örnek `save_code`)

```
run(): kind_of, text_arg kontrolleri  --kötü--> missing(...) (isError)
  call(request, "POST", kind->base + "/save", "", with_settings(args, body))
     yol /api/docs altında değilse:
        route_scope(method, path) --yok--> "Not allowed: ... not a route an assistant can use"
        bearer_access(request).scopes onu içermiyorsa --> "Not allowed: this needs the X scope"
     iç Request kur (yalnızca Authorization + Content-Type, peer ve secure kopyalanır)
     router->handle(inner)    <-- panel route'u token'ı ve oyunu TEKRAR kontrol eder
     401/403 -> "Not allowed ..." (isError)
     >= 400  -> "Error <status>: <body>" (isError)
     değilse -> clipped(body)
```

### Veritabanını kendisi okuyan tool (`search_docs`, `list_games`, `read_logs`)

```
run(): argümanları doğrula
  list_games / read_logs: oauth::reaches_game + owner_id kontrolü (SQL)
  search_docs: yayınlanmış tüm docs'u SELECT et, bellekte puanla (kelime başına +5 başlık, +2 gövde)
  clipped(json.dump(2))
```

## 3. Durum ve nerede durur

- Bellek: global `router` işaretçisi (`add_routes` içinde bir kez atanır) ve `tools()` içindeki fonksiyon-yerel static liste. İkisi de başladıktan sonra salt okunurdur.
- Oturum yok. `initialize` oturum açmaz, `Mcp-Session-Id` yalnızca CORS başlıklarında izinlidir, hiç verilmez.
- Veritabanı (bu modül yalnızca okur): `docs` (yayınlanmış sayfalar), `games` (sahip, silindi bayrağı, oluşma zamanı) ve `logs::recent` ile oyun logları. Token'lar ve izinler oauth modülünün tablolarındadır.
- Dosya: yok. Değişen her şeyi (kod, içerik, oyunlar) tool'ların çağırdığı panel route'ları değiştirir.

## 4. Thread'ler ve kilitler

- `POST /mcp`, `RouteMode::Blocking` ile kayıtlıdır; yani ağ thread'inde değil, thread havuzunda çalışır. Yavaş bir panel route'u o worker'ı bloklar.
- Modülde mutex yok. `tools()` fonksiyon-yerel static kullanır; C++ bunu bir kez ve thread-güvenli kurar. `Tool` nesneleri sonra yalnızca okunur.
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
| Bilinmeyen ya da gizli tool | HTTP 200, `-32602` |
| Bilinmeyen metot | HTTP 200, `-32601` |
| Kötü tool argümanı | HTTP 200, `isError: true`, "Missing or wrong argument: ..." |
| `call` içinde scope eksik | scope adıyla `isError`, asistan kullanıcıya söyleyebilsin diye |
| Panel route'u 401/403 döner | `isError`, "Not allowed ... connect again" |
| Panel route'u 400 ve üstü döner | `isError`, `Error <status>: <body>` |
| Cevap 60 KB'tan uzun | 60 KB bayttan kesilir, not eklenir (JSON'u ya da bir UTF-8 karakterini bozabilir) |

Onarılacak durum yok; toparlanma "asistan tekrar sorar"dır. `set_sign_in_methods` işin yarısını yapabilir: `emailPassword` başarılı olup `guest` başarısız olursa ilk değişiklik kalır. (unclear: bir tool içinde veritabanı exception'ı fırlarsa ne olur; `mcp.cpp` içinde try/catch yok, dıştaki HTTP katmanı karar verir.)

## 6. Güvenlik sınırları

Güvendikleri:
- Token'ın kim olduğunu, scope'larını ve oyunlarını `oauth::bearer_access` söyler.
- Token'ların hangi route'lara erişebildiğini `oauth::route_scope` söyler.
- Her değeri ve oyun sahipliğini tekrar kontrol eden panel route'ları.

Kendisinin kontrol ettikleri:
- Token, herhangi bir şey ayrıştırılmadan önce (kötü token ayrıştırma hatasını hiç görmez).
- Scope, tool listelenmeden önce ve çağrılmadan önce. Scope'u olmayan tool gizlenir ve bilinmiyor gibi görünür.
- `call` içinde: route scope'u ve token'ın ona sahip olması. `/api/docs` route'ları bunu atlar, çünkü docs herkese açıktır.
- `call_api` içinde: metot GET ya da POST olmalı, yol `/api/games`, `/api/game` ya da `/api/game/` altında olmalı.
- Doğrudan veritabanı tool'ları: `list_games` `reaches_game` ile süzer; `read_logs` `owns` kullanır (erişim + sahip + silinmemiş). `search_docs` yalnızca yayınlanmış docs okur, oyun gerekmez.
- Girdi biçimi: yanlış tipte `text_arg` boş döner, boş metin "eksik" demektir. `search_docs` sorgusu en fazla 200 bayt ve 8 kelimedir. Sorgu değerleri `escaped` ile yüzde-kodlanır.

Yapmadıkları: yalnızca `Authorization` başlığını iletir, cookie'yi asla. CORS her origin'e (`*`) izin verir; bu güvenlidir, çünkü erişim cookie'ye değil bearer token'a bağlıdır. `readOnlyHint` ve `destructiveHint` asistan için ipucudur, hiçbir şeyi zorlamaz. `kInstructions` asistana canlı bir oyunu değiştirmeden önce kullanıcıya sormasını söyler, ama bu tavsiyedir, kilit değildir.

## 7. Performans limitleri

- Cevap boyutu: `kMaxResultSize` = 61440 bayt.
- İstek boyutu: `/mcp`, `kLargeRequestPaths` içindedir; POST gövdesi `kMaxLargeRequestSize` = 640 KB'a kadar olabilir (başlık limiti normaldir: 20 KB'lık bir başlık 431 ile reddedilir).
- `search_docs` her aramada yayınlanmış her sayfanın gövdesini yükler ve küçük harfe çevirir. Maliyet docs büyüdükçe artar. En fazla 8 kelime puanlar, en fazla 8 sayfa ve 400 baytlık parça döner.
- `list_games` sahibin tüm oyunlarını okur ve her biri için `reaches_game` çağırır.
- `tools/list` her çağrıda tool JSON'unu statik listeden yeniden kurar (önbellek yok).
- CORS preflight istemcide 86400 sn önbelleğe alınır.

## 8. Nasıl test edilir

- `backend/tests/e2e/oauth.py`, `test_mcp` fonksiyonu (ve yardımcılar `mcp`, `tool`): 401 ve `WWW-Authenticate`, geçersiz token, `GET /mcp` için 405, bilinen ve bilinmeyen sürümle `initialize`, bildirimler için 202, `ping`, tool listesi scope'u izler, gizli tool `-32602` verir, docs arama ve `read_doc`, plugin akışı (`create_code`, test, loglar), içerik kaydet ve yayınla, bilinmeyen sürüme rollback, tek oyunluk izin yalnızca o oyunu gösterir, `resources/list` `-32601` verir. Aynı dosyadaki `test_oauth`, `/mcp` resource metadata'sını kontrol eder.
- `backend/tests/e2e/security.py`: 20 KB başlıklı bir `POST /mcp` 431 ile reddedilir.
- `mcp.cpp` için C++ birim testi yok (unclear: grep ile bulunmadı). e2e'nin nasıl çalıştığı için [backend/tests/ARCHITECTURE.tr.md](../../tests/ARCHITECTURE.tr.md).

## 9. Nasıl eklenir ya da değiştirilir

1. **Panel route'unu saran tool.** Route'un `oauth` içinde doğru scope ile token route'u olduğundan emin ol (`route_scope` ve `token_routes`). `make_tools()` içine `tools.push_back({name, title, description, scope, read_only, destructive, object_schema(...), lambda})` ekle. Lambda'da: `text_arg`, `missing(...)` ile doğrula, `return call(request, "GET" ya da "POST", path, query, body)`. Her sorgu değeri için `escaped` kullan. `test_mcp`'ye bir kontrol ekle.
2. **Veritabanını okuyan tool.** `Access` parametresini al, `owns(access, game)` ya da `reaches_game` ile kontrol et, `ansekai::db::thread_connection()` ile `$1` parametreli sorgu yap, `clipped(json.dump(2))` döndür.
3. **Yeni sunucu kodu türü.** `kKinds`'e bir satır ekle ve `std::array<Kind, 3>`'ü 4 yap. `kKind` içindeki `enum`'a adı ekle. `list`, `detail`, `base/create|save|test|publish|delete` route'larının var olduğundan emin ol. `test_code`'a bak: `room`'u reddeder ve yalnızca plugin için bir dalı var.
4. **Yeni MCP sürümü.** Metni `kProtocols`'in başına koy (ilki yedektir), cevapların hâlâ uyduğunu kontrol et.
5. **Cevap boyutunu değiştirmek.** `kMaxResultSize`'ı değiştir.
6. **Yeni scope.** Scope'lar oauth modülünde tanımlanır; önce orada ekle, sonra tool'da kullan. Yapay zekâ asistanları docs sayfası için `096_ai_assistants_docs.sql` migration'ı yalnızca eklemelidir: ona dokunma, yeni bir migration yaz.
7. Yeni bir tool, `/api/docs` dışındaki bir yol için `call`'ın scope kontrolünü **asla** atlamamalı.
