# backend-core — modül dizini

`Ansekai/backend/src/core` ve `Ansekai/backend/include/ansekai/core` için okuma rehberi. İngilizce sürüm: [../../en/backend-core/README.md](../../en/backend-core/README.md). Modülün tasarımı: [ARCHITECTURE.tr.md](../../../backend/src/core/ARCHITECTURE.tr.md).

## Bu modül nedir

**Ansekai** bir oyun backend'idir: oyun istemcilerinin (Godot, Unity, web, native) konuştuğu tek bir C++ sunucu programı ve oyun yapanlar için bir web paneli. `backend-core`, diğer tüm backend modüllerinin altındaki küçük temel katmandır. Birbirinden bağımsız sekiz parçası var:

- **Config**: sunucunun bütün ayarlarını tutan tek bir `Config` struct'ı. `load_config` ortam değişkenlerinden doldurur, `load_env_file` önce bir `.env` dosyasını okur.
- **Disk yardımcısı**: `thread_loop` ve `wait_for`. **Kura** projenin nesne deposudur. **Tsunagi** üzerine kuruludur; Tsunagi io_uring tabanlı ağ/IO motorudur ve bir `Loop` (olay döngüsü) üzerinde callback'lerle çalışır. Sıradan bir thread'in döngüsü yoktur. Bu yardımcı her thread'e bir döngü verir ve Kura'nın cevabı gelene kadar thread'i bekletir.
- **ThreadPool**: sınırlı kuyruklu, "şeritli" (örneğin adres başına bir şerit) ve şerit "gruplu" (örneğin oyun başına bir grup) işçi thread'ler. Meşgul bir oyun ya da adres diğerlerini aç bırakamaz.
- **Places**: bir adresin ve bütün adreslerin birlikte kaç bağlantı tutabileceği. Bağlantı bir `Place` (yer) tutar ve giderken geri verir.
- **Allowance**: her anahtarın (örneğin bir oyunun) paylaşılan thread'lerden bir saniyede ne kadar zaman alabileceği. Fazlasını alan, geri ödenene kadar bekler.
- **Watchdog**: sunucunun kendi `/api/health` adresini soran ve systemd'ye "yaşıyorum" diyen thread. Sunucu donarsa systemd yeniden başlatır.
- **JSON**: dışarıdan gelen her JSON metninin geçtiği okuyucu, iç içe en çok 64 liste ve nesne sınırıyla, ve daha önce kaydedilmiş değerlerin okuyucusu.
- **Kimlikler**: `is_uuid`, sunucunun bir id için tek denetimi.

## Nerede durur

```
 src/main.cpp ---- load_env_file, load_config, watchdog::run ---> core
 birçok modül ---- const Config & ----------------------------> core (Config)
 http, link, loops, rooms, plugins,
 network (peers), webtransport -- ThreadPool ----------------> core
 http, link, webtransport ------ Places ---------------------> core ---> limits (source_of)
 loops, rooms ------------------ Allowance ------------------> core
 storage, cache ------- thread_loop, wait_for ---------------> core ---> tsunagi + kura
 her modül --------------------- parse_json, is_uuid --------> core
 core/watchdog -- HTTP GET /api/health --> src/site/alerts.cpp (route burada)
 core/watchdog -- NOTIFY_SOCKET datagram --> systemd
```

Core yalnızca C++ standart kütüphanesini, libcurl'u (watchdog), Tsunagi'yi ve Kura'yı (disk yardımcısı) çağırır. Çağırdığı tek başka Ansekai fonksiyonu `limits::source_of`'tur (yerler); o da geriye hiçbir şey çağırmaz. Karşına çıkacak kelimeler: **main** sunucu ağının merkez sunucusudur, **node** ağdaki başka bir sunucudur, **room** canlı bir oyun oturumudur, **plugin** geliştiricinin yüklediği Luau betiğidir, **link** bir oyun istemcisinin bağlantısıdır.

## Dosyalar

| Dosya | Ne tutar | Nerede okunur |
|---|---|---|
| `include/ansekai/core/config.hpp` | `Config`, `Config::PaddleAccount`, `load_env_file` ve `load_config` bildirimleri | [bölüm 1](part-1.md#ansekaibackendincludeansekaicoreconfighpp--config-structı-ve-iki-yükleyici-bildirimi) |
| `include/ansekai/core/disk.hpp` | `thread_loop` bildirimi, `wait_for` şablonu | [bölüm 1](part-1.md#ansekaibackendincludeansekaicorediskhpp--thread-başına-tsunagi-döngüsü-ve-kura-çağrıları-için-engelleyen-bekleme) |
| `include/ansekai/core/allowance.hpp` | `Allowance` sınıfı | [bölüm 1](part-1.md#ansekaibackendincludeansekaicoreallowancehpp--paylaşılan-threadlerin-zamanı) |
| `include/ansekai/core/places.hpp` | `Places` sınıfı, `Places::Place`, `descriptors_for_connections` bildirimi | [bölüm 1](part-1.md#ansekaibackendincludeansekaicoreplaceshpp--bağlantıların-yerleri) |
| `include/ansekai/core/thread_pool.hpp` | `Lane`, `PoolLimits`, `ThreadPool` sınıfı | [bölüm 1](part-1.md#ansekaibackendincludeansekaicorethread_poolhpp--threadpool-sınıfının-bildirimi) |
| `include/ansekai/core/watchdog.hpp` | `watchdog::run` bildirimi | [bölüm 1](part-1.md#ansekaibackendincludeansekaicorewatchdoghpp--systemd-watchdogunun-bildirimi) |
| `include/ansekai/core/json.hpp`, `src/core/json.cpp` | `kMaxJsonDepth`, `too_deep`, `parse_json`, `text_size`, `stored_json` | [bölüm 1](part-1.md#ansekaibackendincludeansekaicorejsonhpp--json-okumak) |
| `include/ansekai/core/text.hpp` | `start_of` | [bölüm 1](part-1.md#ansekaibackendincludeansekaicoretexthpp--bir-metni-kesmek) |
| `include/ansekai/core/ids.hpp`, `src/core/ids.cpp` | `is_uuid` | [bölüm 1](part-1.md#ansekaibackendincludeansekaicoreidshpp--id-nedir) |
| `src/core/text.cpp` | `readable`: kodun baytları, JSON'ın ve veritabanlarının kabul ettiği metin olarak | [bölüm 1](part-1.md#ansekaibackendsrccoretextcpp--herkesin-kabul-ettiği-metin) |
| `include/ansekai/core/crashes.hpp`, `src/core/crashes.cpp` | `watch`, `resting`, `rests`, `lift`, `Running` sınıfı | [bölüm 1](part-1.md#ansekaibackendincludeansekaicorecrasheshpp--sunucu-öldüğünde-kimin-kodu-çalışıyordu) |
| `src/core/config.cpp` | `trim`, `env_or`, `load_env_file`, `load_config`, Google URL sabitleri | [bölüm 1](part-1.md#ansekaibackendsrccoreconfigcpp--ortamı-confige-okur) |
| `src/core/disk.cpp` | `thread_loop` | [bölüm 1](part-1.md#ansekaibackendsrccorediskcpp--thread-başına-döngü) |
| `src/core/allowance.cpp` | `left`, `spend`, ne kadar borçlanılabildiği | [bölüm 1](part-1.md#ansekaibackendsrccoreallowancecpp--zamanı-geri-ödemek) |
| `src/core/places.cpp` | `take`, `give_back`, `descriptors_for_connections`, tanımlayıcı sınırları | [bölüm 1](part-1.md#ansekaibackendsrccoreplacescpp--bağlantıları-saymak) |
| `src/core/thread_pool.cpp` | iki kurucu, yıkıcı, üç `submit`, `next_turn`, `let_go`, `work` | [bölüm 1](part-1.md#ansekaibackendsrccorethread_poolcpp--şeritli-havuz) |
| `src/core/watchdog.cpp` | `kAskSeconds`, `kStartAtMost`, `ignore`, `answers`, `notify`, `run` | [bölüm 1](part-1.md#ansekaibackendsrccorewatchdogcpp--systemd-watchdogu) |

Testler: `backend/tests/thread_pool_test.cpp` (havuz), `backend/tests/shares_test.cpp` (allowance), `backend/tests/e2e/alerts.py` içindeki `test_watchdog` ve `backend/tests/e2e/faults.py` içindeki watchdog'lu başlangıç senaryosu. Config'in kendi birim testi yok: `config.hpp`'yi yalnızca `backend/tests/auth_test.cpp` include ediyor ve `load_config` çağırmıyor (unclear: neden include ettiği); e2e testleri gerçek sunucuları birçok değişkenle başlatır.

## Temel kavramlar

- **Önce ortam**: her ayar bir ortam değişkenidir. `.env` dosyası yalnızca henüz ayarlanmamış değişkenleri doldurur.
- **Alt sınırlar**: zamanlayıcılar en az 1 saniyeye çekilir, sıfır boşuna dönmeye yol açmasın diye.
- **Lane (şerit)**: havuzun içindeki adlı kuyruk. İşçiler şeritlere sırayla bakar, her seferinde bir iş alır.
- **Group (grup)**: birbirine ait şeritler, örneğin bir oyunun bütün adresleri. Grubun kuyrukta bir payı vardır ve aynı anda ancak belli sayıda işi çalışır.
- **Place (yer)**: bir bağlantının açık kalma hakkı. Adrese göre (bir IPv6 hattı, yani /64, tek adrestir) ve toplamda sayılır.
- **Geri basınç**: `submit` doluysa `false` döner. Çağıran "meşgul" demeli.
- **Thread başına döngü**: her thread'in kendi Tsunagi `Loop`'u var, kilit gerekmez.
- **Kalp atışı**: watchdog `WATCHDOG=1` yalnızca sunucu cevap verirken gönderir.

## Yeni biri için okuma sırası

1. [Bölüm 1](part-1.md) içinde "Bu bölüm nedir" ve "Baştan sona nasıl çalışır" kısımlarını oku.
2. `ThreadPool` girdilerini oku (küçük ve en çok kullanılan parça).
3. `load_env_file` ve `load_config`'i oku, bir ayar lazım olunca `Config` alan listesine bak.
4. `src/storage/storage.cpp` dosyasını açarken `thread_loop` ve `wait_for`'u oku.
5. Watchdog'u en son oku, yanında `src/site/alerts.cpp` içindeki `/api/health` olsun.
6. [ARCHITECTURE.tr.md](../../../backend/src/core/ARCHITECTURE.tr.md) ve bölüm 1'deki "Dikkat edilecekler" ile bitir.
