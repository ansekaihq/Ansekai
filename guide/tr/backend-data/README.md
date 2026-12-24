# backend-data: modül dizini

## Bu modül nedir

Ansekai bir oyun backend'idir: birçok oyunun çevrimiçi ihtiyaçları için kullandığı bir sunucu programıdır. Her oyun, her oyuncu için küçük veriler saklayacak bir yere ihtiyaç duyar: skor, envanter, ayarlar. Bu modül o yerdir. Buna "oyuncu verisi" (player data) ya da "bulut kayıtları" (cloud saves) denir.

Bir veri parçası bir **anahtar** (key; `coins` gibi kısa bir ad) ve bir **değerden** (value; herhangi bir JSON) oluşur. Bir oyunun tek bir oyuncusuna aittir. Her anahtarın, her yazımda artan bir **sürüm numarası** (version) vardır. İstemci "bunu yalnızca sürüm hâlâ 5 ise yaz" diyebilir. Arada biri yazdıysa yazım çakışma (conflict) ile reddedilir. Böylece bir oyuncunun iki cihazı birbirinin verisini kazara ezmez.

Önce bilmen gereken sözcükler:

- **home**: bir oyunun ana sunucusu. Verileri onun PostgreSQL veritabanı tutar.
- **node** (aynı zamanda **member**): filonun (fleet) başka bir sunucusu. **Room** çalıştırır.
- **room**: bir oyunun canlı bir maçı; bir sunucuda çalışır.
- **lease**: bir oyuncu o node'daki bir room'dayken, tek bir oyuncunun verisinin home'dan bir node'a kısa süreli ödünç verilmesi. Node veriyi bellekte işler ve değişiklikleri home'a gönderir.
- **module**: bir oyunun özellik anahtarı. "data" bir modüldür. Ayarları erişim kurallarını tutar.
- **panel**: oyun sahibinin oturum açtığı web yönetim arayüzü.
- **plan**: abonelik boyutu. Bir kullanıcının ne kadar kaydedebileceğini sınırlar.
- **plugin**: Ansekai içinde çalışan, oyuncu verisini okuyup yazabilen sunucu tarafı oyun kodu (Luau).
- **Tsunagi**, Ansekai'nin altındaki io_uring ağ motorudur. **Kura** nesne deposudur. Bu modül onları doğrudan kullanmaz.

Kaynak: `backend/include/ansekai/data/` (üç başlık dosyası) ve `backend/src/data/` (`data.cpp`, `leases.cpp`, `routes.cpp`).

## Sistemde nerede durur

```
çağıranlar                                bu modül                          çağırdıkları
----------                                --------                          ------------
oyun istemcisi (HTTP ve diğer link) --->  routes.cpp  --client_call-->      players:: (API key, oyuncu token'ı, gate)
panel (oyun sahibi)                ---->  routes.cpp  (panel_*)             games:: (sahip denetimi, modül ayarları)
Luau pluginleri, loop'lar, cache,
room'lar, realtime                 ---->  data.cpp (set_entry, get_entry..) db:: (PostgreSQL, Transaction)
(rooms/network.cpp, ...)                  leases.cpp                        usage:: (plan boyutu), rooms::watch,
rooms/network.cpp (node ister)     ---->  (grant, renew, write_changes)     rooms::remote_data (node'u çağır),
                                                                            site::alerts, auth::random_token
```

- Onu kim çağırır: oyun istemcileri `/api/data/*` ile, panel `/api/game/data*` ile, sunucu kodu (pluginler, loop'lar, cache, realtime, room'lar) `data.hpp` fonksiyonlarıyla. `main.cpp`, `add_routes` ve `leases::load` çağırır.
- O ne çağırır: veritabanı katmanı, players katmanı (bu oyuncu kim), games katmanı (bu kullanıcı bu oyunun sahibi mi), `usage` (yazım plana sığıyor mu), `rooms::watch::data_changed` (izleyicilere haber ver) ve lease'ler için bir node'a ulaşmak üzere ağ katmanı.

## Dosyalar, içerdikleri ve nerede okunur

| Dosya | İçerdiği | Oku |
|---|---|---|
| `backend/include/ansekai/data/data.hpp` | `kMaxValueSize`, `kMaxKeysPerPlayer` sınırları; `Access`, `Rules`, `Entry`, `Write`; depo fonksiyonlarının bildirimleri | [data.hpp](part-1.md#backendincludeansekaidatadatahpp--veri-deposunun-herkese-açık-apisi), [kMaxValueSize](part-1.md#kmaxvaluesize), [Access](part-1.md#enum-class-access) |
| `backend/include/ansekai/data/leases.hpp` | lease fonksiyonlarının bildirimleri ve lease fikri | [leases.hpp](part-1.md#backendincludeansekaidataleaseshpp--leaselerin-herkese-açık-apisi) |
| `backend/include/ansekai/data/routes.hpp` | `add_routes` ve `client_call` | [routes.hpp](part-1.md#backendincludeansekaidatarouteshpp--http-rotalarının-herkese-açık-apisi) |
| `backend/src/data/data.cpp` | tüm SQL: oku, listele, yaz, sil, artır; anahtar ve değer denetimleri; kural ayrıştırma | [data.cpp](part-1.md#backendsrcdatadatacpp--oyuncu-verisi-için-veritabanı-işlemleri), [set_entry](part-1.md#set_entry), [increment_entry](part-1.md#increment_entry) |
| `backend/src/data/leases.cpp` | bir node'a veri ödünç verme: `grant`, `renew`, `write_changes`, `before_access`, `forward`, `load`, `report` | [leases.cpp](part-1.md#backendsrcdataleasescpp--bir-oyuncunun-verisini-başka-bir-sunucuya-ödünç-verme), [before_access](part-1.md#before_accessdatabase-game-player-write), [grant](part-1.md#grantdatabase-game-player-member) |
| `backend/src/data/routes.cpp` | istemci ve panel için HTTP rotaları, hata kodları | [routes.cpp](part-1.md#backendsrcdataroutescpp--oyuncu-verisinin-http-rotaları), [run_call](part-1.md#run_callaccess-player-method-params-özel), [add_routes](part-1.md#ansekaidataadd_routesrouter) |
| Sınırlar tablosu | tüm sabitler | [Ayarlar, sabitler ve sınırlar](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| Tuzaklar | dikkat edilecekler | [Dikkat edilecek tuzaklar](part-1.md#dikkat-edilecek-tuzaklar) |
| Tarifler | nasıl değiştirilir | [Nasıl değiştirilir](part-1.md#nasıl-değiştirilir) |

Mimari notlar: [ARCHITECTURE.tr.md](../../../backend/src/data/ARCHITECTURE.tr.md).

## Temel kavramlar

1. **Anahtar, değer, sürüm.** `player_data` tablosunda her anahtar için bir satır (birincil anahtar: game, player, key). Sürüm 1'den başlar ve her yazımda 1 artar.
2. **`set_entry` içindeki sürüm kuralları.** Sürüm yok = her zaman yaz. Sürüm 0 = yalnızca anahtar yoksa yaz. Sürüm N = yalnızca saklanan sürüm N ise yaz.
3. **Erişim kuralları** (`Access`): `Private`, `Public`, `Server`. Yalnızca oyun istemcileri için geçerlidir. Panel ve sunucu kodu onları yok sayar. Başka bir oyuncunun private anahtarı, eksik bir anahtarla aynı şekilde 404 cevaplar.
4. **Sınırlar.** Oyuncu başına 100 anahtar, değer metni en çok 12 KB, anahtar adı en çok 128 karakter (harf, rakam ve `_-.:`), iç içe geçme derinliği en çok 32, `\0` karakteri yok. Ayrıca plan boyutu.
5. **Lease.** Bir oyuncu bir node'daki room'dayken veriyi node tutar. Home yazmadan önce veriyi geri alır (`before_access`) ve tek yazımları iletebilir (`forward`).
6. **Tüm bağlantı türleri için tek kapı.** `client_call` HTTP tarafından ve diğer link türleri tarafından da kullanılır; bir çağrı hepsinde aynı davranır.

## Yeni gelen için okuma sırası

1. [Bu bölüm nedir](part-1.md#bu-bölüm-nedir) ve [Baştan sona nasıl çalışır](part-1.md#baştan-sona-nasıl-çalışır).
2. `data.hpp`: [sınırlar, Access, Rules, Entry, Write](part-1.md#kmaxvaluesize).
3. `data.cpp`: önce [valid_key](part-1.md#valid_keykey), [storable](part-1.md#storablevalue-depth), sonra [set_entry](part-1.md#set_entry).
4. `routes.cpp`: [run_call](part-1.md#run_callaccess-player-method-params-özel), sonra panel fonksiyonları.
5. `leases.cpp` en sonda. Zor kısım odur: önce [before_access](part-1.md#before_accessdatabase-game-player-write), sonra [grant](part-1.md#grantdatabase-game-player-member), sonra [write_changes](part-1.md#write_changesdatabase-member-game-changes-gone) oku.
6. Bir şey değiştirmeden önce [Dikkat edilecek tuzaklar](part-1.md#dikkat-edilecek-tuzaklar).
