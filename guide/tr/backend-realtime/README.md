# backend-realtime: modül dizini

## Bu modül nedir

Ansekai oyunlar için bir backend'dir. Oyun geliştiricisi panelde (yönetim web sitesi) bir oyun oluşturur, "modülleri" (özellik anahtarları) açar ve oyun sunucuyla bir SDK üzerinden konuşur. Tsunagi, bağlantıları sunan io_uring ağ motorudur. Kura nesne deposudur (bu modül kullanmaz).

**Realtime** modülü, tek bir oyun için küçük bir ağaç veritabanıdır. Değerler (JSON metni) `config/version` veya `lobby/news` gibi yollarda (path) durur. İstemci bir değeri okuyabilir, (kurallar izin veriyorsa) yazabilir, bir dalı listeleyebilir ve bir yola **abone olabilir (subscribe)**. Abone olduktan sonra her değişikliği canlı bağlantı (WebSocket, WebTransport veya "link") üzerinden hemen duyar.

Üç katman:

1. **Hub**: yalnızca bellek. Hangi canlı bağlantının ("channel", kanal) hangi yolu dinlediğini bilir. Onlara metin iter.
2. **Store**: PostgreSQL. `realtime_games`, `realtime_nodes`, `realtime_changes` tabloları. Okuma, yazma, silme, "N numaralı revizyondan beri neyi kaçırdım", yol doğrulama, erişim kuralları.
3. **Routes**: oyun istemcileri (`/api/realtime/...`) ve panel (`/api/game/realtime...`) için HTTP rotaları, soketlerin de kullandığı `client_call`, plugin'ler (sunucuda çalışan Luau kodu) için `server_call` ve `HeldChanges`: dinleyicilere haber vermeyi veritabanı transaction'ı commit edene kadar geciktiren araç.

## Sistemde nerede durur

```
 oyun istemcisi (SDK)        panel (sahip)             plugin / loop / room kodu
   |  HTTP POST               |  HTTP, cookie            |  aynı süreçte
   |  soket / link mesajı     |                          |
   v                          v                          v
 players::add_client_route   realtime::add_routes     realtime::server_call
 players::socket_message       (panel rotaları)          HeldChanges, after_commit
   |                          |                          |
   +--------> realtime::client_call / write_value / remove_value <---+
                       |                         |
                  store (realtime.cpp)       announce -> hub().publish
                  PostgreSQL                  -> Channel push_ -> transport worker'ı
```

Onu kim çağırır (grep ile kontrol edildi): `src/main.cpp` (`add_routes`), `src/players/routes.cpp` (`client_call`), `src/plugins/vm.cpp` (`server_call`), `src/http/server.cpp`, `src/link/server.cpp`, `src/webtransport/server.cpp` (`hub().channel` ile kanal açar), `src/rooms/*`, `src/loops/loops.cpp`, `src/plugins/routes.cpp` (`HeldChanges`), `src/rooms/watch.cpp` (`after_commit`), `src/metrics/metrics.cpp` ve `src/site/numbers.cpp` (bağlantı sayıları).

O neyi çağırır: `db::Database` üzerinden PostgreSQL, `players::session_player` ve `players::request_access` (çağıran kim), `games::find_game` ve `games::set_module_settings`, `usage::fits_plan` (plan depolaması) ve kullanım sayaçları, `data::storable` (değer kontrolü), `rooms::watch::changed` ve OpenSSL (mühürlü cursor için HMAC ve AES-GCM).

## Dosyalar ve nerede okunur

| Dosya | Ne tutar | part-1'de oku |
|---|---|---|
| `backend/include/ansekai/realtime/hub.hpp` | `Reader`, `Channel`, `Hub`, `hub()` | [hub.hpp](part-1.md#backendincludeansekairealtimehubhpp--dinleyici-kayıt-defterinin-başlığı) |
| `backend/include/ansekai/realtime/realtime.hpp` | `Access`, `Rules`, `Node`, `Child`, `Change`, `Missed`, `Write`, store fonksiyon bildirimleri | [realtime.hpp](part-1.md#backendincludeansekairealtimerealtimehpp--storeun-başlığı) |
| `backend/include/ansekai/realtime/routes.hpp` | `HeldChanges`, `after_commit`, `add_routes`, `client_call`, `server_call` | [routes.hpp](part-1.md#backendincludeansekairealtimerouteshpp--rotaların-başlığı) |
| `backend/src/realtime/hub.cpp` | kanal ve hub mantığı, subscribe, publish, sayaçlar | [hub.cpp](part-1.md#backendsrcrealtimehubcpp--hubın-gerçeklemesi) |
| `backend/src/realtime/realtime.cpp` | SQL store, yol kuralları, revizyonlar, sync | [realtime.cpp](part-1.md#backendsrcrealtimerealtimecpp--storeun-gerçeklemesi) |
| `backend/src/realtime/routes.cpp` | rotalar, `client_call`, `server_call`, mühürlü cursor, sayfalama, held changes | [routes.cpp](part-1.md#backendsrcrealtimeroutescpp--rotalar-çağrılar-ve-held-changes-aracı) |
| `backend/migrations/013_realtime.sql` | üç tablo | [ayarlar ve limitler](part-1.md#ayarlar-sabitler-ve-limitler) |
| `backend/tests/realtime_test.cpp`, `backend/tests/e2e/realtime.py` | testler | [ARCHITECTURE: test](../../../backend/src/realtime/ARCHITECTURE.tr.md#nasıl-test-edilir) |

part-1'de ayrıca: [baştan sona nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır), [dikkat edilmesi gerekenler](part-1.md#dikkat-edilmesi-gerekenler), [nasıl değiştirilir](part-1.md#nasıl-değiştirilir).

## Temel kavramlar

- **Path (yol)**: `a/b/c` gibi metin. Yalnızca harf, rakam ve `_ - . : /`; en çok 256 karakter; 16'dan az eğik çizgi (`valid_path`).
- **Node (düğüm)**: bir yoldaki JSON değer. Oyun başına en çok 10000 düğüm. Bir değer en çok 4096 bayt JSON metni.
- **Revision (revizyon)**: oyun başına sayaç, her yazma veya silmede +1. Bir düğümün **version**'ı, son yazıldığı andaki revizyondur. Yazarken version 0 "bu yol olmamalı" demektir, version yoksa "kontrol yok" demektir.
- **Access (erişim)**: `Public`, `Players`, `Shared`, `Server`. Kurallar yolları erişime bağlar; en yakın üst kural kazanır. Kurallar modül ayar JSON'unda durur (`defaultAccess`, `paths`).
- **Channel ve Hub**: bir canlı bağlantı ve kimin neyi dinlediğini tutan kayıt defteri. Abonelik yolu ve altındaki her şeyi kapsar.
- **Sync**: `realtime.sync {since}` bir revizyondan sonra değişenleri verir, ya da `reset: true` ("her şeyi yeniden oku") der.
- **Mühürlü cursor (sealed cursor)**: şifreli sayfalama işareti (`~` ile başlar); böylece sayfa, oyuncunun okuyamadığı bir yolun adını asla söylemez.
- **HeldChanges**: "dinleyicilere haber ver" işini commit'ten sonraya erteler. Thread'e özeldir.

## Yeni gelen için okuma sırası

1. Bu dosya, sonra [part-1 girişi ve "nasıl çalışır"](part-1.md#bu-bölüm-nedir).
2. `realtime.hpp` girdileri (veri tipleri), sonra `realtime.cpp` (`valid_path`, `set_node`, `missed_changes`).
3. `hub.hpp` ve `hub.cpp` (`subscribe`, `publish`).
4. `routes.cpp`: `announce`, `write_value`, `open_call`, `live_call`, sonra `client_call`.
5. `HeldChanges` ve "dikkat edilmesi gerekenler".
6. Bütün resim için [ARCHITECTURE.tr.md](../../../backend/src/realtime/ARCHITECTURE.tr.md), küçük çalışan örnekler için `backend/tests/realtime_test.cpp`.
