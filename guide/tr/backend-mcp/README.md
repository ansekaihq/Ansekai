# backend-mcp: modül dizini

Her sembolün ayrıntılı açıklaması: [part-1.md](part-1.md). Modülün mimarisi: [ARCHITECTURE.tr.md](../../../backend/src/mcp/ARCHITECTURE.tr.md). İngilizcesi: [README.md](../../en/backend-mcp/README.md).

## Bu modül nedir

**Ansekai**, çok oyunculu oyunlar için bir backend'dir: hesaplar, kayıtlar, gerçek zamanlı veri, odalar, dosyalar. Bu modül, Ansekai backend'inin içindeki küçük bir sunucudur ve **MCP** (Model Context Protocol) konuşur. MCP, bir yapay zekâ asistanının (Claude Code, Cursor, VS Code gibi) dış araçlarla konuşma yoludur. Asistan tek bir JSON-RPC mesajı (içinde `jsonrpc`, `id`, `method`, `params` olan bir JSON nesnesi) yollar ve tek bir JSON cevap alır.

Tek bir adreste durur: `/mcp`. Her çağrı bir HTTP POST'tur: bir istek, bir cevap. Açık kalan bir akış (stream) yok, oturum (session) yok.

Ana fikir şu: bir tool yeni bir mantık değildir. Hemen hemen her tool, aynı process'in içinde, aynı OAuth token ile **panel API**'sinin (Ansekai web panelinin kullandığı `/api/game/...` altındaki HTTP API) bir route'unu çağırır. Yani asistan, kullanıcının bağlanırken izin verdiği scope'lardan ve oyunlardan fazlasını asla yapamaz. **Scope**, `games:read` ya da `code:write` gibi adı olan bir izindir. **Kumi**, Ansekai'nin sunucu tarafı betiğidir (Luau plugin'leri, loop'lar ve oda şablonları). **Plugin**, istemci çağrılarına cevap veren sunucu kodudur, **loop** her tick'te çalışan koddur, **oda şablonu** (room template) bir oyun odasını tarif eder.

Modül tek dosyadır: `backend/src/mcp/mcp.cpp` (900 satır). Başlığı tek fonksiyonluktur: `backend/include/ansekai/mcp/mcp.hpp`.

## Sistemde yeri

```
Yapay zekâ asistanı (Claude Code, Cursor, ...)
      |  POST /mcp  (Authorization: Bearer <OAuth token>)
      v
Caddy / Next.js rewrite  --->  ansekai sunucusu (backend)
                                  |
                                  v
                          mcp::handle   (bu modül)
                            |      |       \
                            |      |        +--> db (docs, games, log satırları)
                            |      +-----------> oauth (token, scope, oyunlar)
                            v
                   Router::handle(iç Request)  --> normal panel route'ları
```

- Kim çağırır: HTTP üzerinden bir yapay zekâ asistanı. `backend/src/main.cpp` onu `ansekai::mcp::add_routes(server.router())` ile kaydeder. Backend'in önünde `deploy/Caddyfile.template` ve `frontend/next.config.ts`, `/mcp` isteğini backend'e yollar.
- Neyi çağırır: `ansekai::oauth` (`bearer_access`, `route_scope`, `reaches_game`, `token_routes`, `issuer`), `ansekai::db::thread_connection()` (SQL), `ansekai::logs::recent` ve `Router::handle` üzerinden panel route'ları.
- HTTP katmanı `/mcp` için 640 KB'a kadar gövdeye izin verir (`backend/include/ansekai/http/request.hpp` içindeki `kLargeRequestPaths`), çünkü kod gövdede gelir.

## Dosyalar

| Dosya | Ne içerir | Nerede okunur |
|---|---|---|
| `backend/include/ansekai/mcp/mcp.hpp` | `add_routes`, tek genel fonksiyon | [part-1](part-1.md#backendincludeansekaimcpmcphpp--genel-public-başlık-dosyası) |
| `backend/src/mcp/mcp.cpp`: sabitler | `kMaxResultSize`, `kMaxQuerySize`, `kProtocols`, `kInstructions` | [part-1](part-1.md#üst-düzey-sabitler-isimsiz-namespacein-dışında) |
| `mcp.cpp`: tipler | `Result`, `Tool`, `Kind`, `kKinds`, `router` işaretçisi | [Result](part-1.md#struct-result--stdstring-text-bool-error-), [Tool](part-1.md#struct-tool), [Kind](part-1.md#struct-kind-ve-kkinds) |
| `mcp.cpp`: yardımcılar | `text_arg`, `escaped`, `clipped`, `kind_of`, `missing`, `owns`, `object_schema`, `with_settings` | [text_arg](part-1.md#stdstring-text_argconst-json-args-const-char-name), [escaped](part-1.md#stdstring-escapedstdstring_view-text), [clipped](part-1.md#result-clippedstdstring-text-bool-error--false), [owns](part-1.md#bool-ownsconst-access-access-const-stdstring-game) |
| `mcp.cpp`: `call` | panel route'unu process içinde çağırır, scope'u kontrol eder | [call](part-1.md#result-callconst-request-original-stdstring_view-method-stdstring-path-stdstring-query---const-json-body--nullptr) |
| `mcp.cpp`: şemalar | `kGameId`, `kKind`, `kCodeId`, `kSettings` | [şemalar](part-1.md#kgameid-kkind-kcodeid), [kSettings](part-1.md#ksettings) |
| `mcp.cpp`: `make_tools` | 22 tool, tek tek | [make_tools](part-1.md#stdvectortool-make_tools) |
| `mcp.cpp`: protokol | `tools`, `allowed`, `answer`, `rpc_error`, `rpc_result`, `unauthorized`, `tool_json`, `handle`, `preflight`, `no_stream` | [handle](part-1.md#response-handleconst-request-request), [unauthorized](part-1.md#response-unauthorizedconst-request-request), [preflight](part-1.md#response-preflightconst-request-) |
| `mcp.cpp`: `add_routes` | dört `/mcp` route'unu kaydeder | [add_routes](part-1.md#void-ansekaimcpadd_routesrouter-routes-tanım) |
| sabitler ve limitler | her sayının tablosu | [part-1](part-1.md#ayarlar-sabitler-ve-limitler) |
| tuzaklar | güvenlik kuralları, `clipped` keser, global işaretçi | [part-1](part-1.md#dikkat-edilecek-tuzaklar) |
| tarifler | tool, kind, protokol sürümü ekleme | [part-1](part-1.md#nasıl-değiştirilir) |

## Temel kavramlar

- **Akışsız Streamable HTTP üzerinde MCP**: yalnızca `POST /mcp`. `GET` ve `DELETE` 405 döner, `OPTIONS` CORS preflight'a cevap verir.
- **Tool**: adı, argümanları için bir JSON Schema'sı, gereken scope'u ve `read_only` / `destructive` ipuçları olan eylem.
- **Scope filtresi**: `tools/list`, yalnızca token'ın scope'una sahip olduğu tool'ları gösterir. Scope'u olmayan tool bilerek "Unknown tool" cevabı verir.
- **`call`**: bir panel route'unu aynı `Authorization` başlığıyla process içinde çalıştırır. Route token'ı tekrar kontrol eder, yani iki kontrol vardır.
- **`Kind`**: plugin, loop veya room. Tek bir tablo (`kKinds`) her kind'ı panel route'larına eşler.
- **Tool hatası ve protokol hatası**: başarısız bir tool, HTTP 200 + `isError: true` + bir metindir. Bilinmeyen tool ya da metot bir JSON-RPC hatasıdır, o da HTTP 200'dür. Eksik ya da kötü token HTTP 401'dir.
- **`clipped`**: cevaplar 60 KB'ta bir notla kesilir.
- **Doğrudan veritabanı tool'ları**: `search_docs`, `list_games`, `read_logs` SQL'i kendileri okur, erişimi de kendileri kontrol etmelidir.
- **`call_api`**: kendi tool'u olmayan panel route'ları için kaçış kapısı.

## Yeni gelen için okuma sırası

1. Bu README.
2. [part-1](part-1.md): "Bu bölüm nedir" ve "Baştan sona nasıl çalışır", sonra `call`, sonra `handle`, sonra `make_tools` içindeki tool'lar tek tek.
3. Akışlar, güven sınırları, testler ve tarifler için [ARCHITECTURE.tr.md](../../../backend/src/mcp/ARCHITECTURE.tr.md).
4. Token, scope ve `route_scope` nasıl çalışır görmek için `oauth` modül rehberi: [backend-oauth](../backend-oauth/part-1.md).
