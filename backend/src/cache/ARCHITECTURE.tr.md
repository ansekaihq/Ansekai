# backend-cache: mimari

Modül: oyunlar için hibrit (bellek ve disk katmanlı) key/value önbelleği; oyun istemcileri ve panel için HTTP rotaları vardır. Dosyalar: `backend/include/ansekai/cache/cache.hpp`, `routes.hpp`, `backend/src/cache/cache.cpp`, `routes.cpp`. Fonksiyon ayrıntıları: `guide/tr/backend-cache/part-1.md`. Dizin: `guide/tr/backend-cache/README.md`.

Kelimeler: Ansekai = oyun backend'i. main = merkezi sunucu. node = filodaki tek sunucu; önbellek süreç başınadır, yani node başınadır. Tsunagi = io_uring ağ motoru. Kura = Tsunagi üstündeki nesne deposu. plugin = sunucuda çalışan Luau betiği. room = birlikte oynayan oyuncu grubu.

## Parçalar ve nasıl konuşurlar

```
                    +-------------------- routes.cpp ---------------------+
 HTTP /api/cache/* ->| http_call -> client_call -> run_call -> owner_of    |
 players/routes.cpp ->|                  (oturum kontrolü)  (SQL: plan)    |
 panel /api/game/cache* -> panel_usage / panel_settings / panel_clear      |
                    +---------------------------+-----------------------+
                                                | cache::get/set/increment/remove/drop_game/shrink_game
 plugins/vm.cpp --------------------------------+ (plugin'ler depoyu doğrudan çağırır, owner_of ile)
                                                v
                    +-------------------- cache.cpp ----------------------+
                    | stripes[64]  ->  mutex  ->  items / orders / games / |
                    |                  accounts / players / node / expiries|
                    +--------------+------------------------+-------------+
                                   | (kilit tutulmaz)       | cache_changed
                                   v                        v
                          Kura deposu, bucket "cache"   rooms::watch
 main.cpp: başlangıçta open(), kendi thread'inde run() (sweep, atılan nesneler, compact).
 usage/accounts.cpp: disk_bytes(), make_room().  loops/loops.cpp: shrink_account().  network/homes.cpp, games/routes.cpp: drop_game().  players/players.cpp: drop_player().
```

`cache.cpp` HTTP'den habersizdir. `routes.cpp` tabloları bilmez; yalnız public fonksiyonları çağırır.

## Ana veri akışları

İstemci yazması (`cache.set`):

```
istemci -> http_call: JSON nesnesi + content type tamam mı? oyun anahtarı tamam mı (players::request_access)? kapı (players::check_gate)?
        -> client_call: session_player: Missing 401 / Expired 401 / Active
        -> run_call: valid_key, shared mi?, seçenekler, storable değer, boyut <= 12 KB, yazma ölçümü
        -> owner_of: tek SQL sorgusu (hesap, plan, bulut kaydı baytları); Disk için disk odası ve oyun limiti
        -> cache::set: stripe kilidi
             only_new ve key var mı? -> Exists (409)
             store_value:
               Disk: yeni Kura nesnesi ÖNCE yazılır (kilitsiz)
               Disk: shrink_account, shrink_game (küçülmüş bir sınır)
               mutex: eskiyi bul, fit_player, Disk için fit_game + fit_disk, ikisi için fit_memory
                      yer yok -> Full (403), yeni nesne silinmek üzere sıraya alınır
                      varsa item, sayaçlar, bitiş güncellenir
               kilit açılır; forget(objects) eski nesneleri Kura'dan siler
             Done -> rooms::watch::cache_changed
        <- {"entry": {key, value, tier, expiresAt}}
```

Okuma (`cache.get`): `mutex` altında find (süresi dolmuş key'i atar), `touch`. Memory hemen döner. Disk: nesne adı kopyalanır, kilit açılır, nesne Kura'dan okunur. Bulunamazsa 404 `key_not_found`.

Sweep: `run()` thread'i her 5 saniyede bir `sweep()` çağırır; `expiries`'in önünden süresi dolan her key'i alır, nesnelerini atar ve artık hiçbir şey tutmayan hesapları unutur. Kura deposu on dakikada bir sıkıştırılır; disk bir değeri almadıysa ya da değerlerden çok fazla ölü bayt tutuyorsa 30 saniye sonra.

Çok sayıda key birden (`drop_game`, `drop_player`, `shrink_account`, `shrink_game`, `make_room`, sweep): `take_out` 500 key'i (`kAtOnce`) çıkarır, kilidi bırakır ve daha varsa devam eder. Nesne adları `garbage` içine gider, onları `run()` thread'i siler.

Bulut kayıtları için yer açma: `usage/accounts.cpp`, `make_room(account, bytes)` çağırır; hesabın en eski disk key'leri önce gider ("bulut kayıtları önbellekten önce gelir").

## Durum ve nerede durur

| Durum | Nerede | Yeniden başlatmada kalır mı |
|---|---|---|
| item'lar (diskteki key'ler de, değerleri dışında), kullanım listeleri, bitiş haritası, hesap/oyun/node sayaçları | bellek, `cache.cpp` içindeki globaller, `mutex` altında | hayır |
| bellek katmanı değerleri | bellekte `Item::value` | hayır |
| disk katmanı değerleri | Kura bucket `cache`, yol `config.cache_path` (varsayılan `<source>/cache`), her yazma bir nesne (`o<sayaç>`) | hayır: `open` başlangıçta deponun dosyalarını siler |
| oyunun kendi disk limiti `maxDisk` | veritabanı, modül ayarları `cache` (`games::set_module_settings`) | evet |
| plan limitleri `cache_memory`, `cache_disk`, bulut kaydı baytları | veritabanı (plan, users, games) | evet |

## Thread'ler ve kilitler

- Çağıranlar çoktur: HTTP işçi thread'leri, plugin VM'i, ticker thread'i ve `run()` thread'i. Panel rotaları veritabanı kullandığı için `RouteMode::Blocking` çalışır.
- İki seviye: key id'sinin hash'ine göre 64 stripe mutex'inden biri, o key'in tüm yazması boyunca tutulur (`only_new` ve `increment` bu yüzden bölünmez); sonra tablolar için global `mutex`.
- Sıra: önce stripe, sonra `mutex`. Asla tersi değil.
- Global `mutex`, Kura çalışırken asla tutulmaz. Disk nesneleri kilitten önce yazılır, kilitten sonra silinir (`unlink` yalnız adları bir vektöre toplar; `forget` en çok 8 tanesini siler, fazlası `throw_away` ile `run()` thread'ine gider). Kura çağrıları `thread_loop` üstünde `wait_for` ile çağıran thread'i bekletir.
- `cache_changed`, `mutex` bırakıldıktan sonra ama key'in stripe kilidi hâlâ tutulurken çağrılır (`set`, `increment` ve `remove` içinde).
- `garbage_mutex`, silinmeyi bekleyen nesne adlarını korur. `mutex` tutulurken asla alınmaz.
- Her hesabın, oyunun ve oyuncunun kendi key sırası vardır (`Orders`, `players`); böylece birinin en eski key'i, ötekiler ne kadar key tutarsa tutsun hemen bulunur.
- Her disk yazması yeni bir nesne adı alır; geç gelen bir silme yeni değere dokunamaz, açık bir okuyucu da nesne yenisiyle değişse bile çalışmaya devam eder.

## Nasıl bozulur ve nasıl toparlanır

- Kura açılamaz ya da bucket yapılamaz: `open` `std::runtime_error` fırlatır, başlangıç başarısız olur.
- Disk yazması başarısız: `Result::Failed`, HTTP 503 `cache_unavailable`.
- Tahliyeden sonra bile yer yok: `Result::Full`, HTTP 403 `cache_full`; yeni nesne silinir.
- Buradaki hesaplar paylarının birlikte `ANSEKAI_CACHE_MEMORY`'den fazlasını kullanıyor: bellek doluyken her pay aynı oranda küçülür. Bir planın verip kimsenin kullanmadığı bellek sayılmaz. `keeps_promises` bunu söyler ve adminler uyarı alır.
- Nesne silme başarısız: yalnız loglanır; çöp bir sonraki başlangıca kalır, `open` eski deponun dosyalarını siler. Bu, küçük önbellekte de büyüğünde de aynı kısa süreyi alır. Key tablolardan zaten çıkmıştır.
- Okurken disk nesnesi yok: okuma "bulunamadı" döner.
- Çökme ya da yeniden başlatma: tüm key'ler bilerek kaybolur.
- Sayı olmayana increment ya da sonsuz toplam: `NotANumber`, 409.

## Güvenlik sınırları

- İstemciye hiçbir konuda güvenilmez: key adları `data::valid_key`, değerler `data::storable` geçer; değer metni en çok `kMaxValueSize` (12 KB), TTL 0..`kMaxTtlSeconds` (30 gün), `by` sonlu bir sayı olmalı.
- Kimlik, gövdeden değil oyun anahtarından (`players::request_access`) ve oyuncu oturum token'ından gelir. Oyuncu key'ine yapılan çağrı yalnız o oyuncunun key'lerine dokunur.
- Shared (oyun geneli) key'ler: istemci okuyabilir, yalnız sunucu kodu (plugin) yazar; istemci 403 `read_only_key` alır.
- Panel rotaları, oyunun sahibi olan giriş yapmış kullanıcı ister (yoksa 404 `game_not_found`); `maxDisk` 0 ile planın `cache_disk` değeri arasında olmalı.
- Key id'leri game, player ve name'i sıfır karakteriyle birleştirir; bu karakter bunların içinde olamaz, bu yüzden id'ler çakışmaz.
- Limitler: bir key gerçekten tuttuğu kadar sayılır, bellekte `kEntryOverhead` (440 bayt) ile adı ve değeri. Diskteki bir key orada sayılır, bellekte de `kIndexOverhead` (580 bayt) ve adıyla. Bir oyuncunun bir oyunda 1000 key'i olur (`kMaxPlayerKeys`). Bellek garantisi, bir hesabın kendi payı içindeki başka bir hesabı tahliye etmesini engeller.

## Performans sınırları

- Tüm tablolar için tek global `mutex` var; altındaki iş küçüktür (disk yok), çok key giderken de, sweep'te de, en çok 500 key'dir.
- Disk okuma ve yazma, Kura cevap verene kadar çağıran thread'i bekletir.
- 64 stripe: ilgisiz key'ler aynı stripe'ı paylaşıp birbirini bekleyebilir.
- Bellek tahliyesi her hesaba en eski key'ini sorar ve payını aşanlardan en uzun süre önce kullanılmış olanı alır. Maliyeti key başına değil, hesap başına bir bakıştır.
- `increment` her zaman `owner_of`'u `Tier::Disk` ile çağırır, yani bellek key'lerinde bile ek disk odası hesabı yapar.

## Nasıl test edilir

- [`backend/tests/cache_test.cpp`](../../tests/cache_test.cpp): küçülen bir limit yalnız o oyunun en eski key'lerini alır, `make_room`, `drop_game` ve `drop_player`, diskteki key'lerin bellekte sayılması, bir oyuncunun kendi sınırı, küçülen bir planın en eski key'leri düşürmesi, bir hesabın dolu bellekte kendi payını koruması ve planlar olandan fazlasını verdiğinde herkesin onu paylaşması.
- Uçtan uca, `backend/tests/e2e/` içinde: `storage.py` ("Files and the cache": rotalar, limitler, panel ayarları, soket `cache.set`, plugin `ansekai.cache.*`), `billing.py` (kredi ile cache çağrılarının engellenmesi ve açılması), `latency.py`, `soak.py` / `network.py` (önbelleği kullanan plugin ve rota çağrıları).

## Nasıl eklenir / değiştirilir

1. Yeni istemci metodu: `add_routes`'a (`routes.cpp`) bir satır, `run_call`'a bir dal (okumalar shared-key yazma engelinden önce), gerekiyorsa `cache.hpp` / `cache.cpp` içine bir depo fonksiyonu; diğer taşımalar için `client_call`'ı çağıran `players/routes.cpp`'yi kontrol et.
2. Limit değiştirmek: `cache.hpp` içinde `kMaxValueSize`, `kMaxTtlSeconds` ya da `kMaxPlayerKeys`. `kMaxValueSize` istek boyutu limitinin altında kalsın. `kEntryOverhead` ve `kIndexOverhead` ölçülmüştür: `Item` ya da Kura'nın dizini değişince yeniden ölç.
3. Yeni yazma seçeneği: `Write`'a alan ekle, `read_write`'ta ayrıştır, `set` ya da `increment` içinde kullan.
4. Yeni sonuç: `Result`'a ekle, döndür, `result_answer`'da eşle, `plugins/vm.cpp` içindeki `check_cache`'i kontrol et.
5. Tahliyeyi değiştirmek: `oldest_lent`, `fit_memory`, `fit_disk`, `fit_game`; "`keep` asla tahliye edilmez" kuralını ve `mutex` altında olmayı koru.
6. Item'ları `unlink` eden her yeni kod, kilitten sonra `forget(objects)` ya da `throw_away(objects)` çağırmalı ve `mutex` tutarken asla Kura'yı çağırmamalı. Çok key kaldıran kod `take_out`'tan geçer.
