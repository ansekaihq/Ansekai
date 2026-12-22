# `data` mimarisi (oyuncu verisi ve lease'ler)

Bu modül, oyuncu başına küçük JSON değerlerini ("bulut kayıtları") PostgreSQL'de tutar, HTTP ile oyun istemcilerine ve panele sunar ve bir oyuncu başka bir sunucudaki (node) room'dayken o oyuncunun verisinin o sunucuya ödünç verilmesine izin verir. Fonksiyon fonksiyon ayrıntılı rehber `guide/tr/backend-data/part-1.md` içindedir, dizin `guide/tr/backend-data/README.md` içindedir.

Sözcükler: **home** = bir oyunun ana sunucusu, veritabanının sahibi. **node / member** = room çalıştıran başka bir filo sunucusu. **room** = canlı maç. **lease** = tek bir oyuncunun verisinin bir node'a ödünç verilmesi. **module** = bir oyunun özellik anahtarı ("data"). **panel** = yönetim web arayüzü. **plugin** = sunucu tarafı Luau oyun kodu.

## 1. Parçalar ve nasıl konuşurlar

```
                 +--------------------+
 client link --->|  routes.cpp        |---- client_call / run_call ---+
 (HTTP, others)  |  (HTTP + panel)    |                              |
 panel --------->|                    |---- panel_* -----------------+
                 +--------------------+                              v
 plugins, loops,                                          +--------------------+
 cache, realtime, rooms ---------------------------------|  data.cpp          |--> PostgreSQL
                                                          |  (SQL, rules,      |    player_data
                                                          |   key/value checks)|    game_modules.settings
                                                          +---------+----------+
                                                       before_access|forward   ^ set_entry/delete_entry
                                                                    v          | (from write_changes)
 rooms/network.cpp  ---- grant / renew / write_changes -->  +--------------------+
 (node asks the home)                                       |  leases.cpp        |--> PostgreSQL data_leases
                                                            |  (mutex + maps)    |--> rooms::remote_data::call
                                                            +--------------------+    (HTTP to the node)
```

- `player_data` için SQL yalnızca `data.cpp` içindedir. Herkes `get_entry`, `list_entries`, `set_entry`, `delete_entry`, `increment_entry` üzerinden gider.
- `routes.cpp` HTTP'yi bu çağrılara, `Write` sonuçlarını da HTTP hatalarına çevirir.
- `leases.cpp`, `data.cpp`'nin yanında durur. `data.cpp` her erişimden önce ona sorar (`before_access`, `forward`). Lease kodu `set_entry` ve `delete_entry` ile geri yazar, bunu bir `WritingChanges` koruyucusu altında yapar; böylece kendi kendine sormaz.
- Diğer modüller kendi adları ve küçük JSON'ları için `data.hpp` sınırlarını ve denetimlerini (`kMaxValueSize`, `valid_key`, `storable`) kullanır.

## 2. Ana veri akışları

### 2.1 İstemci yazımı, lease yok

```
client --POST /api/data/set--> http_call
  -> players::request_access (API key + "data" module on)  -> 401 invalid_key
  -> check_gate
  -> client_call -> players::session_player (player token)  -> 401 not_signed_in / token_expired
  -> run_call: parse_rules, own?, valid_key, Access check, storable, size <= kMaxValueSize
  -> set_entry
       leases::forward(...)            nullopt (no lease)
       leases::before_access(write)    nothing to do
       Transaction
         has_room        (locks player row FOR UPDATE, counts keys)
         saved_size      (old size)
         INSERT / UPSERT / UPDATE ... WHERE version = N  RETURNING
         usage::fits_plan(old, new)    false -> return StorageFull, no commit = rollback
       commit
       rooms::watch::data_changed
  -> write_answer: 200 {"entry"} or 409/403
```

### 2.2 Lease yaşam döngüsü

```
node B (room starts)  --> rooms/network.cpp --> leases::grant
     grant: check player in game; skip if home took it < 1 s ago (kept);
            if another node holds it: before_access(write) first;
            Transaction + lock player row; new token; read all entries;
            INSERT data_leases; keep Lease in memory; return {token, entries, space}
node B, every few seconds --> leases::renew(keep, release)   (+30 s each)
node B, its changes       --> leases::write_changes: per change check token, member, game,
                              expiry, seq > last seq; then set_entry/delete_entry (WritingChanges)
```

Kısaca: node önce `grant` ile veriyi alır, sonra `renew` ile lease'i canlı tutar, değişikliklerini `write_changes` ile sırayla home'a yollar.

### 2.3 Home, bir node'un tuttuğu veriye dokunur

```
home write ------> forward() --HTTP /api/network/data/apply--> node B
                      answer: used as the result (forwarded_write)
                      no answer (status 0): seal lease, home writes itself, node's last changes lost
home write in a transaction, or any lease problem
          ------> before_access(): HTTP /api/network/data/take (release=true) --> node B
                      node B sends its changes on another thread; home writes them; answers
                      seal lease (tokens in `sealed` for 120 s, player in `kept` for 1 s)
home plain read  -> nothing special: reads what the home has
```

### 2.4 Panel

```
owner --> /api/game/data* --> signed-in user -> games::find_game (owner) -> player in game
      -> set_entry / delete_entry / list_entries   (access rules ignored)
      /api/game/data/rules -> games::set_module_settings("data", {defaultAccess, keys})
```

## 3. Durum ve nerede yaşar

| Durum | Nerede | Notlar |
|---|---|---|
| Oyuncu değerleri | `player_data` tablosu (migration `012_player_data.sql`) | game, player, key başına bir satır; `version` 1'den başlar |
| Erişim kuralları | `"data"` modülünün `game_modules.settings` JSON'u | her istekte `parse_rules` ile okunur, cache yok |
| Depolama kullanımı | veritabanı trigger'ı `count_player_data` (migration `014_storage_usage.sql`) | `saved_size` aynı şekilde sayar |
| Lease'ler, kalıcı | `data_leases` tablosu (migration `084_data_leases.sql`) | home yeniden başlasa da yaşar, `leases::load` yükler |
| Lease'ler, canlı | `leases.cpp` belleği: `active`, `by_token`, `sealed`, `kept`, sayaçlar | tek `std::mutex` |
| Thread başına bayraklar | thread-local `writing_changes`, `caller` | `WritingChanges` ve `set_caller` ayarlar |
| Dosyalar | yok | |

Bir lease'in bellekteki `written` haritası (anahtar başına son değişiklik numarası) saklanmaz. `load` sonrası boştur.

## 4. Thread'ler ve kilitler

- Her istek thread'i kendi veritabanı bağlantısını kullanır (`db::thread_connection()`). Panel rotaları `RouteMode::Blocking`'dir.
- Veritabanı kilidi: `has_room`, `hold_player` ve `grant` hepsi oyuncu satırını kilitler (`SELECT 1 FROM players WHERE id = $1 FOR UPDATE`). Aynı oyuncu için iki yazım art arda çalışır. Kilit sırasını aynı tutun.
- Bellek kilidi: `leases.cpp` içinde tek bir `std::mutex`. Kurallar: `seal` kilit tutulurken çağrılır (ve altında bir DB sorgusu çalıştırır). `before_access` ve `forward` ağ çağrılarını kilit bırakılmış olarak yapmalıdır; çünkü node başka bir thread'de cevap verir ve home'a geri çağrı yapabilir.
- `grant` satır kilidini bekler; bu yüzden aynı transaction'da okumuş ve yazmak üzere olan home kodu (`hold_player`) bir node tarafından geçilmez.
- Ağ beklemeleri en çok `kMemberWait` (2 s) sürer ve çağıran thread'i bloklar.

## 5. Nasıl bozulur ve nasıl toparlanır

- Node take'e cevap vermezse: home `std::cerr`'e uyarı yazar, `taken_without_answer` sayar, lease'i seal eder ve devam eder. Node'un gönderilmemiş son değişiklikleri kaybolur. `report()` `site::alerts::tell` ile uyarı verir.
- Node forward'a cevap vermezse (`status == 0`): aynısı, sonra home kendisi yazar.
- Başka bir forward hatası ya da `"answer"` yoksa: nullopt döner, lease kalır, sonra `before_access` onu geri alır.
- Lease süresi dolar (30 s `renew` yok): yok sayılır, bir sonraki erişimde seal edilir.
- Seal edilmiş bir lease'in geç değişiklikleri: 120 s (`kSealedFor`) boyunca sessizce atılır. Sonrasında failed listesinde `the lease is gone` olarak bildirilir.
- Home yeniden başlar: `load`, süresi dolmamış lease'leri geri yükler; böylece home, bir room'un hâlâ tuttuğu verinin üzerine yazmaz. (Belirsiz: bundan sonra node'un değişiklik numaralarının nasıl davrandığı, `written` boş başlar.)
- Plan dolu ya da çok fazla anahtar: transaction commit edilmez, hiçbir şey yazılmaz. `StorageFull` ya da `TooManyKeys` çağırana gider.
- `write_changes` içinde başarısız bir değişiklik tekrar denenmez: numarası yazımdan önce saklanır.
- `forwarded_write` bilinmeyen node hatalarını `TooManyKeys`'e eşler.
- Veritabanı kesintisi: e2e hata testi kapsar (`faults.test_database_outage`); data rotalarının tam davranışı (belirsiz: burada okunmadı).

## 6. Güvenlik sınırları

- İstemciye hiçbir şey için güvenilmez. Önce oyun API anahtarı ve `data` modül anahtarı (`players::request_access`), sonra oyuncu token'ı (`session_player`), sonra anahtar başına `Access` kuralları, sonra anahtar adı, değer biçimi ve boyut denetimleri.
- Başka bir oyuncunun private anahtarı 403 değil 404 verir; böylece varlığı belli olmaz.
- `Server` anahtarlarını istemciler yazamaz; pluginler ve panel yazabilir.
- Panele yalnızca kullanıcı oturum açtıktan, oyunun sahibi olduktan (`games::find_game`) ve oyuncu o oyuna ait olduktan sonra güvenilir.
- Lease tarafı: bir node yalnızca o oyun için kendisine verilen token altındaki veriyi değiştirebilir. `write_changes` token'ı, member'ı, oyun id'sini, süreyi ve değişiklik sırasını denetler. `grant` oyuncu id'sini ve oyuncunun oyunda olduğunu denetler. Ağ çağrısının kendisinin imzalı olup olmadığı `network` modülünde ele alınır (burada değil).
- `storable`, PostgreSQL'in ya da yığının kaldıramayacağı `\0` ve derin iç içe geçmeyi durdurur. `valid_key` karakterleri sınırlar.
- Tüm SQL parametre kullanır (`$1`...). Tek metin birleştirmesi sabit sütun listesi makrosudur.

## 7. Başarım sınırları

- Bir değer en çok 12 KB metin, oyuncu başına 100 anahtar, anahtar en çok 128 karakter.
- Bir yazım oyuncu üzerinde satır kilidi alır: bir oyuncunun yazımları sıraya girer, farklı oyuncular paralel çalışır.
- Okumalar tek sorgudur. Düz okumalar hiçbir zaman bir node'u beklemez.
- `increment_entry` tek bir SQL ifadesidir, oku-değiştir-yaz döngüsü yoktur.
- `grant` ayrıca tüm girdileri (en çok 100 değer) okur ve hesap toplamlarıyla `space` hesaplar.
- `seal`, genel lease mutex'i altında bir DELETE çalıştırır; aynı anda çok sayıda seal buna sıralanır.
- `parse_rules` her istekte JSON ayrıştırır.

## 8. Nasıl test edilir

- `backend/tests/e2e/players.py`: `test_player_data` (set, get, list, increment, sürümler, erişim kuralları, sınırlar, panel). `tests/e2e/__main__.py` içinde bir Step olarak kayıtlıdır.
- `backend/tests/e2e/network.py`: `test_room_network`, `data_leases` içindeki lease satırlarını, veriyi tutan bir node'u, geri almayı ve node'un aldığı hesap alanını (space) kapsar.
- `backend/tests/e2e/server_code.py`: pluginlerin veri okuyup yazması; bir istemci sunucu denetimindeki bir değeri yazamaz.
- `backend/tests/e2e/connections.py`, `stress.py`, `usage.py`: data rotalarının diğer link türlerinden, yük altında ve depolama kullanımı.
- Bu modül için `backend/tests` içinde C++ birim test dosyası yoktur (diğer modüllerin vardır, örneğin `realtime_test.cpp` kendi `parse_rules`'ını sınar).
- CTest hedefi `e2e` ile çalışır (bkz. `backend/tests/CMakeLists.txt`).

## 9. Nasıl eklenir ya da değiştirilir

1. **Yeni istemci işlemi (örneğin `data.append`)**: SQL fonksiyonunu `data.cpp` içine ekleyin ve `data.hpp` içinde bildirin (`increment_entry`'yi kopyalayın: forward, `before_access(true)`, `Transaction`, `has_room`, `fits_plan`, commit, `watch::data_changed`). `run_call` içine bir dal ve `add_routes` içine bir rota satırı ekleyin. Bir node veriyi tutabiliyorsa aynı adı `/api/network/data/apply` rotasının node tarafına ekleyin (`rooms/network.cpp` ve `rooms::remote_data::apply`) ve `forwarded_write` içinde ele alın.
2. **Yeni erişim düzeyi**: `Access`'e ekleyin, sonra `access_from`, `known_access`, `access_name`, sonra `run_call` içinde okuma ve yazmaya karar verin. Panel arayüzüne öğretin.
3. **Bir sınırı değiştirme**: `data.hpp` içinde `kMaxValueSize`, `kMaxKeysPerPlayer`; `data.cpp` içinde `kMaxKeySize`, `kMaxValueDepth`; `routes.cpp` içinde `kMaxRules`. `kMaxValueSize`'ı istek boyutunun (16 KB) altında tutun; diğer modüller onu kullanır.
4. **Lease sürelerini değiştirme**: `leases.cpp` başındaki sabitler. Node, `kLeaseLife`'tan daha sık yenilemelidir (`rooms/remote_data.cpp`).
5. **Yeni panel rotası**: `routes.cpp` isimsiz isim alanında bir fonksiyon (gövde tabanlı çağrılar için `panel_call` kullanın), `add_routes` içinde `RouteMode::Blocking` ile kaydedin.
6. **Şema değişikliği**: eski bir migration'ı (`012`, `014`, `084`) asla düzenlemeyin; sıradaki numarayı ekleyin.
7. Her zaman `CHANGELOG.md` içinde Unreleased altına bir satır ve bir e2e denetimi ekleyin.
