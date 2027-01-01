# backend-root — bölüm 1: derleme dosyaları ve sunucunun giriş noktası

## Bu bölüm nedir

Ansekai bir oyun arka ucudur (backend): oyunlara hesap, veri, oda, eklenti, dosya ve daha fazlasını sağlayan tek bir C++ sunucu programıdır. Bu bölüm, backend klasörünün (`Ansekai/backend`) üç üst düzey dosyasını anlatır: derleme tarifi olan `CMakeLists.txt`, Luau kütüphanesi için iki yama betiği olan `cmake/luau-saturate.cmake` ile `cmake/luau-time.cmake`, Box2D'ninki olan `cmake/box2d-pairs.cmake` ve programın başlangıcı olan `src/main.cpp`.

Önce birkaç terim. **Tsunagi**, Ansekai'nin üzerinde durduğu io_uring ağ motorudur (kardeş klasör, `Tsunagi`). **Kura**, Storage modülünün dosyalarını tutan nesne deposudur (object store) (kardeş klasör, `Kura`). **main**, bir ağın patron olan tek sunucusudur (sürümleri imzalar ve ana veritabanına sahiptir); **node** ise ağın diğer tüm sunucularıdır. **Home**, bir oyunun yaşadığı sunucudur; diğer sunucular o oyuna home'u üzerinden ulaşır. **Room** (oda), oyuncuların canlı bir maçıdır. **Plugin** (eklenti), bir geliştiricinin yüklediği Luau betiğidir (Luau = Lua'ya benzeyen küçük, güvenli bir betik dili); **loop** ise sunucuda tekrar tekrar çalışan koddur. **Module** (modül), `src/` altındaki bir özellik klasörüdür (auth, rooms, storage...). **Self packet** ve **link** sunucusu oyun istemcisi aktarımına (transport) aittir: "link", oyun istemcilerinin bağlandığı TCP/UDP sunucusudur.

CMake dosyaları her şeyin nasıl derlenip bağlanacağını belirler. `main.cpp` içinde oyun mantığı yoktur. Yalnızca modülleri birbirine bağlar: ayarları okur, veritabanını açar, her HTTP rotasını (route) kaydeder, her arka plan iş parçacığını (thread) başlatır, sonra bekler. Ayrıca sunucunun nasıl duracağına da karar verir.

Not: plan `include/ansekai/version.hpp` dosyasını listeler, ancak bu dosya ağaçta yoktur. Sürüm numarası bunun yerine CMake'ten gelir (aşağıda `ANSEKAI_VERSION` bölümüne bakın).

## Baştan sona nasıl çalışır

Derleme zamanı:

```
CMakeLists.txt
  |- add Tsunagi (../../Tsunagi) and Kura (../../Kura)
  |- find system libs (OpenSSL, libpq, curl, ngtcp2/nghttp3, cassandra)
  |- download nlohmann_json, Luau (patched by luau-saturate.cmake and luau-time.cmake), Jolt (patched by jolt-trees.cmake), Box2D (patched by box2d-pairs.cmake and box2d-hits.cmake)
  |- ansekai_core  = every src/*.cpp except main.cpp  (static library)
  |- ansekai       = main.cpp + ansekai_core          (the server program)
  |- tests/        = unit tests + e2e   (and tests/fuzz when ANSEKAI_FUZZ=ON)
```

Çalışma zamanı (`src/main.cpp` içindeki `main()`), sırasıyla:

```
block SIGTERM/SIGINT in this thread (all later threads inherit it)
load .env, load Config, set frontend secret
read release state, configure updating + network
curl_global_init
start watchdog thread  (so slow migrations still count as "starting")
configure DB -> wait for DB -> run migrations
load site settings, start network, load homes
configure billing/alerts/operations/metrics
start Scylla, open storage, open cache
create SessionTable, HTTP server, add ALL routes
set socket callbacks (WebSocket)
load leases, forget lost rooms   (before the first port opens)
create link server
start threads: link, webtransport, peers tcp/quic, usage sharing, homes jobs,
               rollouts, gossip
resume loops
start threads: billing, operations, jams, mail, game mail, mails over Amazon, alerts, metrics, değişiklik kaydı, status, telegram,
               rooms network, remote data, watch, files, cache, ticker
start signal thread (waits for SIGTERM/SIGINT)
server.run()   <- blocks here, serving HTTP
```

Durma: sinyal iş parçacığı uyanır, oyunların maillerinden bitmesini ister, odaları durdurur, ticker'ı durdurur, bekleyen sayıları ve günlükleri (log) birkaç yeniden denemeyle veritabanına yazar, uzak veriyi (remote data) boşaltır (flush), uyarı modülüne (alerts) durduğunu bildirir, oyunların maillerini ve Amazon'a giden mailleri bekler, sayılan kullanımı bir kez daha yazar, sonra `std::_Exit` çağırır (yıkıcı fonksiyonlar (destructor) çalışmaz).

## Dosyalar

### `backend/CMakeLists.txt` — derleme tarifi

`ansekai` adında, sürümü 1.25.0 olan, yalnızca C++ dilinde tek bir CMake projesi. İçinde fonksiyon yoktur; adımlardan oluşan bir listedir. Her adım aşağıda kaynak sırasıyla anlatılmıştır.

#### `cmake_minimum_required(VERSION 3.25)`
İlk satır. 3.25'ten eski CMake projeyi yapılandırmayı reddeder.

#### `project(ansekai VERSION 1.25.0 LANGUAGES CXX)`
Projeyi adlandırır ve `PROJECT_VERSION` değerini belirler. Bu numara daha sonra koda `ANSEKAI_VERSION` makrosu olarak geçirilir. `network/protocol.cpp` içinde (üyelerin birbirine söylediği yazılım metni, bazen sonuna " · release N" eklenir) ve `mcp/mcp.cpp` içinde (MCP istemcilerine gönderilen `serverInfo` sürümü) kullanılır. Yeni bir sürüm çıkarmak için bu tek satırı değiştirirsiniz.

#### `CMAKE_EXPORT_COMPILE_COMMANDS ON`
`compile_commands.json` dosyasını yazar; böylece editörler ve araçlar (clangd) derleme bayraklarını bilir.

#### `TSUNAGI_DIR` (önbellek değişkeni, cache variable)
Tsunagi kaynağının yolu; varsayılanı backend klasörüne göre `../../Tsunagi`. cmake komut satırında değiştirilebilir.

#### `CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON`
Release derlemeleri için bağlama zamanı optimizasyonunu (link-time optimization) açar. Bir yorum, Tsunagi'nin bu seçimi onu kullanan projeye bıraktığını söyler.

#### Seçenek `ANSEKAI_FUZZ` (varsayılan OFF)
`tests/fuzz` içindeki fuzzer'ları derler. ON olduğunda `TSUNAGI_SANITIZE` değerini ON'a zorlar ve her derlemeye `-fsanitize=fuzzer-no-link` ekler. clang (libFuzzer) gerekir.

#### Seçenek `TSUNAGI_SANITIZE` (varsayılan OFF)
Derleme ve bağlama bayraklarına `-fsanitize=address,undefined -fno-omit-frame-pointer` ekler. Bu projede ve Tsunagi'de aynı olmalıdır, yoksa birbirine bağlanamazlar. Sıraya dikkat: `ANSEKAI_FUZZ` bloğu önce çalışır ve değeri FORCE ile ayarlar, bu yüzden bu `if` onu görür.

#### `add_subdirectory(${TSUNAGI_DIR} tsunagi)`
Tsunagi motorunu `tsunagi` hedefi (target) olarak derler.

#### `KURA_DIR` ve `add_subdirectory(${KURA_DIR} kura)`
Kura için aynısı, varsayılan `../../Kura`. Sanitizer bayraklarından sonra eklenir, böylece onları o da alır. Kura, Tsunagi ile aynı döngüleri (loop) kullanır.

#### `ANSEKAI_SOURCES`
`file(GLOB_RECURSE ... CONFIGURE_DEPENDS src/*.cpp)` `src/` altındaki her .cpp dosyasını bulur, sonra `main.cpp` listeden çıkarılır. Yani yeni bir .cpp dosyası otomatik alınır (CONFIGURE_DEPENDS derlemenin yeni dosyaları fark etmesini sağlar). main.cpp dışarıda tutulur, çünkü testler `ansekai_core` ile bağlanır ve her birinin kendi `main` fonksiyonu vardır.

#### Sistem bağımlılıkları
- `Threads` ve `OpenSSL 3.2` (zorunlu; yoruma göre Argon2 parola özetleme 3.2 ile gelir).
- `ZLIB` (`ZLIB::ZLIB`: maillerin PNG resimlerini sıkıştırır ve açar, bkz. `game_mail/pixels.cpp`).
- `PkgConfig`, ardından şunlar için `pkg_check_modules`: `libpq` (PostgreSQL, hedef `PkgConfig::PQ`), `libcurl` (`CURL`), `libngtcp2 libngtcp2_crypto_ossl libnghttp3` (`QUIC`: WebTransport, yani QUIC üzerinde HTTP/3, OpenSSL'in TLS'ini kullanır) ve `cassandra` (`CASSANDRA`: kullanım ve günlüklerin gittiği ScyllaDB ile konuşan DataStax sürücüsü).
Hepsi REQUIRED'dır, biri eksikse yapılandırma (configure) başarısız olur.

#### nlohmann_json (FetchContent)
JSON kütüphanesi 3.12.0'ı GitHub'dan tarball (`json.tar.xz`) olarak indirir, SHA256 özetiyle doğrulanır. Buradaki her indirme `DOWNLOAD_EXTRACT_TIMESTAMP TRUE` kullanır (çıkarılan dosyalar çıkarma zamanını alır, böylece değişen bir indirme yeniden derlemeyi tetikler). Kodun her yerinde JSON için kullanılır.

#### Luau (FetchContent)
Eklentiler Luau'da çalışır. Yalnızca yorumlayıcı kütüphaneleri derlensin diye `LUAU_BUILD_CLI` ve `LUAU_BUILD_TESTS` OFF yapılır. Sürüm 0.746, özet doğrulamalı, `EXCLUDE_FROM_ALL` (yalnızca bağlanan şey derlenir). `PATCH_COMMAND`, indirilen kaynak üzerinde `cmake/luau-saturate.cmake` ve `cmake/luau-time.cmake` çalıştırır (sonraki iki dosyaya bakın). Kullanılan hedefler: `Luau.VM`, `Luau.Compiler`. Yorum: yalnızca yorumlayıcı derlenir, makine kodu üreten bir şey yoktur (JIT yok).

#### Jolt fiziği (FetchContent)
Loop'lar ve eklentiler için 3B fizik; onu isteyen kodun adımı içinde tek iş parçacıklıdır. Ayarlar:
- `USE_SSE4_1` ve `USE_SSE4_2` ON, bir döngü `USE_AVX`, `USE_AVX2`, `USE_AVX512`, `USE_LZCNT`, `USE_TZCNT`, `USE_F16C`, `USE_FMADD` ve diğerlerini (`GENERATE_DEBUG_SYMBOLS`, `OVERRIDE_CXX_FLAGS`, `ENABLE_ALL_WARNINGS`, `DEBUG_RENDERER_IN_DEBUG_AND_RELEASE`, `PROFILER_IN_DEBUG_AND_RELEASE`, `ENABLE_OBJECT_STREAM`, `ENABLE_INSTALL`, `FLOATING_POINT_EXCEPTIONS_ENABLED`, `INTERPROCEDURAL_OPTIMIZATION`, `USE_ASSERTS`) OFF yapar. Yorumdan nedeni: son on yılın her x86-64 sunucusunda çalışır ve aynı adımlar hepsinde aynı sonucu verir.
- `CROSS_PLATFORM_DETERMINISTIC` ON: her makinede aynı simülasyon sonucu (adımları yeniden oynatan senkronizasyon ve hile önleme için önemlidir).
- `CPP_RTTI_ENABLED`, `TSUNAGI_SANITIZE` değerini izler: UBSan'ın vptr denetimi tür bilgisine ihtiyaç duyar, normal derleme bunu dışarıda tutar.
- Sürüm v5.3.0, özet doğrulamalı, `SOURCE_SUBDIR Build` (Jolt'un CMake'i `Build` klasöründedir), `EXCLUDE_FROM_ALL`.
- Kullanıma sunulduktan sonra: `TSUNAGI_SANITIZE` açıksa `Jolt` hedefine `-fno-sanitize=vptr` eklenir. Yorum şunu açıklar: Jolt, düz bir `ShapeFilter` üzerinde bir `SimShapeFilterWrapper` çağırmayı bilerek yapar; vptr denetimi bunu işaretler ve bir bastırma dosyası (suppression file) bunu gizleyemez (belleğe bakmak için bir pipe ister ve onsuz ölür), bu yüzden denetim Jolt'un dışında, bizim kodumuzda kalır.

#### Box2D (FetchContent)
2B fizik, v3.1.1, özet doğrulamalı, `EXCLUDE_FROM_ALL`. `PATCH_COMMAND`, `cmake/box2d-pairs.cmake` çalıştırır. `BOX2D_AVX2` OFF (yalnızca SSE2, eski makineler çalışsın diye), `BOX2D_SANITIZE` OFF. Sonra `target_compile_definitions(box2d PRIVATE B2_MAX_WORLDS=4096)`: Box2D tüm sürecin her dünyasını (world) tek bir dizide tutar ve yoğun bir sunucuda her loop'un bir dünyası olduğunda varsayılan 128 çok az kalır.

#### Hedef `ansekai_core` (statik kütüphane)
main.cpp dışındaki tüm kaynakları tutar.
- Açık (public) include klasörü: `include` (başlıklar `"ansekai/..."` olarak kullanılır).
- Açık bağlama kütüphaneleri: `tsunagi kura Threads::Threads OpenSSL::SSL OpenSSL::Crypto ZLIB::ZLIB PkgConfig::PQ PkgConfig::CURL PkgConfig::QUIC PkgConfig::CASSANDRA nlohmann_json::nlohmann_json Luau.VM Luau.Compiler Jolt box2d`. PUBLIC olduğu için çalıştırılabilir dosya ve testler de bunları alır.
- Özel (private) uyarılar: `-Wall -Wextra`.
- Özel tanım `ANSEKAI_SOURCE_DIR` = backend klasörünün yolu. Kod bunu `.env`, `migrations/`, `cql/`, `mail/*.png` ile varsayılan `storage/` ve `cache/` klasörlerini bulmak için kullanır.
- Açık tanım `ANSEKAI_VERSION` = proje sürüm metni; yorumun dediği gibi: "Members tell each other which build they run".

#### Hedef `ansekai` (çalıştırılabilir dosya)
`src/main.cpp` dosyasından derlenir, `ansekai_core` ile özel olarak bağlanır, uyarılar açıktır ve kendi `ANSEKAI_SOURCE_DIR` tanımı vardır (main.cpp onu kullanır). Systemd `build/ansekai` dosyasını çalıştırır (bkz. `deploy/systemd/ansekai-backend.service`: `ExecStart=/opt/ansekai/src/Ansekai/backend/build/ansekai`, `WatchdogSec=60`).

#### Testler
`enable_testing()` ve `add_subdirectory(tests)`. `ANSEKAI_FUZZ` ON ise `tests/fuzz` de eklenir. (`tests/CMakeLists.txt`, `ansekai_core` ile bağlanan birim testlerini ve derlenmiş `ansekai` dosyasını Python ile çalıştıran bir `e2e` testini tanımlar; yerel bir PostgreSQL gerekir.)

### `backend/cmake/luau-saturate.cmake` — Luau için bir yama

Bu bir CMake betiğidir (normal bir hedef değil). Luau indirildikten sonra `FetchContent_Declare(luau ... PATCH_COMMAND ...)` tarafından, çalışma klasörü Luau kaynağı olacak şekilde çalıştırılır. Fonksiyonu yoktur; yukarıdan aşağıya çalışır.

Neden var: Luau bir double'ı int'e düz bir C dönüşümüyle (cast) çevirir. C++'ta sayı aralığın dışındaysa bu tanımsızdır (undefined). Yorum gerçek bir örnek verir: `buffer.create(2^31)` ARM'de `INT_MAX`, x86'da `INT_MIN` verdi. Eklentilerin fuzzer'ı bunu buldu. Yama iki dönüşümü de sınırlamaya (clamp) çevirir ve NaN 0 olur, her makinede aynı şekilde.

Adımlar:
1. `file(READ VM/src/lnumutils.h text)` Luau başlığını okur.
2. İlk `string(REPLACE ...)`, `luai_num2int(i, d) ((i) = (int)(d))` makrosunu `luai_saturate_int(double)` satır içi (inline) fonksiyonuyla değiştirir: NaN 0 verir, 2147483647.0 ve üstü INT max verir, -2147483648.0 ve altı INT min verir, aksi halde normal dönüşüm yapılır. Makro artık onu çağırır.
3. İkinci `string(REPLACE ...)`, `luai_num2long` için aynısını `int64_t` ve `luai_saturate_long` fonksiyonuyla yapar (sınırlar artı/eksi 2^63).
4. `string(FIND "${text}" "luai_saturate_long" patched)`: metin bulunmazsa değiştirmeler eşleşmemiştir. O zaman `message(FATAL_ERROR ...)` betiğe yeniden bakmanızı söyler. Bu, o satırları değiştiren bir Luau yükseltmesini yakalar. (Yalnızca long değiştirmesi denetlenir; yalnızca int satırı değişirse hata sessizce geçer: bkz. "Isıran şeyler".)
5. `file(WRITE VM/src/lnumutils.h ...)` yamalanmış başlığı geri yazar.

Kim çağırır: yalnızca `CMakeLists.txt`, Luau'nun her yeni indirilişinde bir kez.

### `backend/cmake/luau-time.cmake` — kütüphane de süreye uyar

Bir oyunun kodu süresi bitince durur: Luau bunu (geri çağrılarının `interrupt`'ı) kodun her döngüsünde ve çağrısında sorar. Kütüphanesinin bazı fonksiyonları kendi uzun döngülerini çalıştırır. Bu betik onların da sormasını sağlar. `luau-saturate.cmake`'ten sonra, Luau'nun kaynak klasöründe çalışır ve ikinci bir çalışma hiçbir şeyi değiştirmez.

- `patch(file old new)`: Luau'nun bir dosyasında `old`'un yerine `new`'i koyar. `new` zaten oradaysa hiçbir şey yapmaz; `old` bulunamazsa, örneğin bir Luau yükseltmesinden sonra, FATAL_ERROR ile durur.
- `VM/src/lstrlib.cpp`, `ask_time(L, work, more)` fonksiyonunu alır: bir döngünün yaptığını toplar ve her 64 KB'tan sonra interrupt'ı çağırır. `max_expand` (`x*` gibi bir desen), `lmemfind` (düz bir metnin `string.find`'ı) ve `str_split` (`string.split`) onu çağırır.
- `VM/src/ltablib.cpp`: `sort_less` (`table.sort`) interrupt'ı her 64 karşılaştırmada bir ve 4 KB'tan uzun metinlerin her karşılaştırmasında çağırır.

Fonksiyonlar eskisiyle aynı sonuçları verir.

### `backend/cmake/box2d-pairs.cmake` — çiftlerini almış bir dünya

Kodun bir 2B dünyasının çift sınırı vardır (`src/plugins/physics2d.cpp` içindeki `allow_pair`). Box2D filtresine bir çifti en son, birbirine yakın her iki cisme baktıktan sonra sorar. Bu betik `src/broad_phase.c` içine o bakıştan önce bir soru koyar: filtreyi şekiller olmadan ya da çiftin bir yanı bir duvar ya da platformsa yalnızca ilk şekille çağırır ve o zaman hayır diyen bir filtre aramayı bitirir. Çiftler onsuz olduğuyla aynıdır. Box2D'nin kaynak klasöründe çalışır, ikinci bir çalışma hiçbir şeyi değiştirmez, kendisinin eski bir sürümünün üstünde yeni soruyu eskisinin yerine koyar ve yerini bulamazsa, örneğin bir Box2D yükseltmesinden sonra, FATAL_ERROR ile durur.

### `backend/cmake/box2d-hits.cmake` — hızlı bir cismin araması biter

Bir adımda uzağa giden bir cisim yolundaki her şeye bakar ve bunu hiçbir şey bitirmez. Bu betik `src/solver.c` içindeki o bakışı değiştirir: her bakıştan önce dünyanın filtresine yalnızca hızlı şekille sorar ve hayır diyen bir filtre aramayı bitirir. `allow_pair`, adımın süresi dolunca hayır der. Bakış artık dünyanın bir çiftini almaz.

### `backend/cmake/jolt-trees.cmake` — sığ kalan ağaçlar

Jolt bir ağacın cisimlerini, kapladıkları yerin ortasından böler ve ağaçlarını sabit büyüklükte dizilerle gezer. Böyle bir ağacın ne kadar derin olduğu cisimlerin nerede durduğuna bağlıdır. Bu betik, sıradan hiçbir bölümün ulaşmadığı bir derinlikten sonra her bölmeye sayıyı yarılatır: cisimlerin ağacında (`QuadTree.cpp`), bir bölümün parçalarınınkinde (`StaticCompoundShape.cpp`) ve bir mesh'in üçgenlerininkinde (`AABBTreeBuilder.cpp`). Konveks şekilleri kuran kod (`ConvexHullBuilder.cpp`) büyüyen bir dizi alır. Yerlerini bulamazsa, örneğin bir Jolt yükseltmesinden sonra, FATAL_ERROR ile durur; o zaman bir ağacın ne kadar derin olabileceğini orada yeniden okuyun.

### `backend/src/main.cpp` — programın başlangıcı ve durması

Neredeyse her modülün başlıklarını içerir (include), sonra sabitlerini, bir zayıf (weak) sembol, üç yardımcı ve `main` tanımlar. Projede başka hiçbir şey bu dosyaya çağrı yapmaz; giriş noktasıdır.

#### `using ansekai::http::Request` / `Response`
`/api/hello` lambda'sı ile yönlendirme (forward) ve soket lambda'ları tarafından kullanılan kısa adlar.

#### `kTickPeriod` (`constexpr std::chrono::seconds`, 5)
Ticker iş parçacığının işlerini ne sıklıkla çalıştırdığı.



#### `kLastWriteTries` (`constexpr int`, 4)
Durma dizisinin bekleyen sayıları veritabanına kaç kez yazmayı denediği. Denemeler bir saniye arayla yapılır (döngüde 1100 ms'lik uyku).

#### `kRoomsStopFor` (`constexpr std::chrono::seconds`, 20)
`rooms::stop_all` çağrısının en çok ne kadar sürebileceği. Yorum: systemd durma için 90 saniye bekler ve son yazmalar odalardan sonra yine de sığmalıdır.

#### `__lsan_do_recoverable_leak_check` (zayıf extern "C" fonksiyon)
`__attribute__((weak))` ile bildirilir. Sanitizer'lı (LeakSanitizer) bir derlemede gerçek bir fonksiyona işaret eder; normal derlemede null göstericidir. Durma kodu çağırmadan önce null olup olmadığına bakar.

#### `tick_step(const char *name, Step step)` (şablon, anonim isim alanında)
Ticker'ın bir adımını try/catch içinde çalıştırır. Adım bir `std::exception` fırlatırsa stderr'e `tick failed at <name>: <what>` yazar ve devam eder. Neden: başarısız tek bir adım (örneğin bir günlük satırını reddeden veritabanı) kullanım yazma gibi diğer adımların çalışmasını engellememelidir. Hiçbir şey döndürmez. Yalnızca ticker iş parçacığı çağırır. Yalnızca `std::exception` yakalanır; diğer istisna türleri kaçar (ve o iş parçacığının lambda'sını bir terminate ile bitirir).

#### `write_waiting()` (anonim isim alanı)
Bellekte bekleyeni veritabanına yazar: önce `usage::meter().flush(...)` (faturayı kullanım belirler), sonra `loops::flush_logs(...)`, sonra `rooms::flush_logs(...)`. `db::thread_connection()` kullanır (iş parçacığı başına bir veritabanı bağlantısı). `db::DatabaseError` fırlatabilir; çağıran bunu ele alır. Yalnızca sinyal iş parçacığı durma sırasında çağırır.

#### `background(std::jthread thread)` (anonim namespace)
Sunucu yaşadıkça çalışan bir iş parçacığını saklar ve ona bir referans verir. Liste asla yok edilmez, yani bu iş parçacıklarını kimse beklemez: sunucu `std::_Exit` ile biter ve kaydedilmesi gerekenler ondan önce durma dizisinde yazılır. `main`'in yerel değişkeni olan bir iş parçacığı, bir hata onun kapsamından çıkınca beklenirdi ve çoğu hiç bitmez.

#### `watch_deaths(config)` (anonim namespace)
Son günlerin ölümlerini `<depolama yolu>.crashes` dosyasından okur (`core::crashes::watch`). Her yeni ölüm için bir satır yazar ve adminlere söyler, her ölümü bir kez, o oyunun kodunun şimdi dinlenip dinlenmediğiyle birlikte.

#### `usage()`, `migrate_only(folder)`, `from_shell(failed, work)`, `on_database(failed, work)`, `admin_code(database)`
`usage`, programı çağırmanın yollarını yazar ve 2 verir. `migrate_only`, `ansekai --migrate [folder]` komutudur: ayarları yükler, bağlanır ve klasörde (verilmezse kaynak ağacının migration'larında) `db::migrate` çalıştırır; sabrı `ANSEKAI_MIGRATE_SECONDS` ya da 30 dakikadır (`kMigrateStep`). Her migration çalıştıysa 0, yoksa 1 verir; hiçbir port ve depo açmaz. Bir sürüm devralmadan önce `deploy/scripts/migrate.sh` çağırır.

#### `int main(int argc, char **argv)`
`from_shell`, birinin sunucunun kabuğunda istediği işi çalıştırır: `/etc/ansekai/ansekai.env` dosyasını okur (root ve sunucu okuyabilir) ve ayarları `work`'e verir. `on_database` ayrıca bağlanır ve ona veritabanını verir.

`admin_code`, `ansekai --admin-code` komutudur: admin tarafının en yeni açık bileti için yeni bir kod üretir (`site::critical::renew_code`), onu sözleri ve kimin istediğiyle birlikte yazar. Bekleyen bir şey yoksa 1 verir. Gelmeyen postalar içindir.

`ansekai --undo` ve `--forget` [değişiklik kaydına](../backend-office/part-2.md), `--office`, `--after-restore` ve `--gap` ise [main'in kağıtlarına](../backend-office/part-1.md#restorecpp-komut-satırı) aittir. `--objects` ve `--put-objects`, `storage::objects::serve` ve `put` işlevleridir: ilki, taşınmak için durdurulmuş bir sunucuda `ansekai-backup`'a yalnızca depodaki dosyaları verir, ikincisi bir kopyanın dosyalarını stdin'den alır. Hiçbiri bir sunucunun yanında çalışmaz, depo kilitlidir.

Main başka bir makineyse `serve_closed` çalışır: her istek 503 alır, başka hiçbir şey başlamaz.

Veritabanı açılmadan önce `life::set_aside`, root'un bu makinenin şu an sunucu olmadığını söyleyip söylemediğine bakar; ağ yüklenince `life::over` bu sunucunun adına başka bir makinede yaşayıp yaşamadığını sorar. İkisi de süreci 78 ile bitirir ve systemd onu öyle bırakır.

Başka her argüman `usage` ile biter: bu build'in bilmediği bir seçenek, çalışan sunucunun yanında ikinci bir sunucu başlatmamalıdır.

İlk port açılmadan önce başlangıç bir `std::exception` fırlatırsa `EXIT_FAILURE` döndürür (`startup failed: ...` yazar). Ondan sonraki bir hata `the server ends: ...` yazar ve `std::_Exit(EXIT_FAILURE)` ile çıkar, böylece systemd sunucuyu hemen yeniden başlatır: o ana kadar çalışmaya başlayan iş parçacıkları hiç bitmez. Normal hayatta asla dönmez: `server.run()` bloklar ve durma yolu `std::_Exit(EXIT_SUCCESS)` ile biter.

Adım adım:

1. **Sinyaller.** SIGTERM ve SIGINT içeren bir sinyal kümesi oluşturur ve `pthread_sigmask` ile engeller. Sonradan oluşturulan iş parçacıkları engeli devralır, böylece bunları yalnızca ayrılmış sinyal iş parçacığı (`sigwait` ile) alır. Bu, herhangi bir iş parçacığı oluşturulmadan önce yapılmalıdır.

2. **Ayarlar.** `core::load_env_file(ANSEKAI_SOURCE_DIR "/.env")` .env dosyasını yükler, sonra `core::load_config()` ortamdan bir `Config` nesnesi kurar. `http::set_frontend_secret(config.frontend_secret)`, Caddy'nin (web vekili, proxy) ve panelin (web yönetim sitesi) ziyaretçilerini adlandırmak için kullandığı ortak sırrı saklar. Boşsa stderr'e bir uyarı gider: kimse "bu makine" olarak tanınamaz, bu yüzden kurulum açılamaz ve özel bir site hiç kimseye görünmez. Metin, `install.sh` dosyasının bunu yazdığını söyler.

3. **Ağ ayarları.** `network::protocol::read_release(config.release_state_path)` bu sunucunun çalıştırdığı sürümü, programının bulunduğu klasörden bulur; `network::updating::configure(config)` ve `network::configure(config)` bu modüllere ayarlarını verir.

4. **curl.** `curl_global_init(CURL_GLOBAL_DEFAULT)`. Herhangi bir iş parçacığı curl kullanmadan önce çalışmalıdır, bu yüzden erkendir, aşağıdaki iş parçacıklarından önce.

5. **Watchdog iş parçacığı.** Bir `std::jthread`, `core::watchdog::run(stop, config)` çalıştırır. systemd sunucu takılınca onu yeniden başlatır (`WATCHDOG_USEC` değerini okur ve `WATCHDOG=1` mesajları gönderir, bkz. `core/watchdog.cpp`). Veritabanı işinden önce başlar, böylece yavaş migration'lar takılma değil "başlıyor" sayılır.

6. **Veritabanı.** `db::configure(url, timeout)`, sonra `db::wait_for_database(config.database_wait_seconds)` (PostgreSQL aynı anda yeniden başlıyor olabilir, örneğin kendi güncellemesinden sonra, bu yüzden başlangıç başarısız olmak yerine bekler), sonra `office::papers::start` diğer sunuculara artık başka bir makinenin main olup olmadığını sorar (öyleyse `serve_closed` çalışır ve aşağıdakilerin hiçbiri olmaz), sonra `db::run_migrations(conn, ANSEKAI_SOURCE_DIR "/migrations", kMigrationsWait)` `backend/migrations` içindeki, henüz çalışmamış SQL dosyalarını uygular. Bir sürümden kurulmuş sunucuda bunlar geçişten önce çalışmıştır ve yapılacak bir şey kalmamıştır.

7. **Durumu yükleme.** `site::load` (site ayarları), `network::start(conn, config)` (ağa katıl/kendini tanıt), `network::life::over` (bu sunucu başka bir makinede mi yaşıyor), `network::homes::load` (hangi oyun hangi sunucuda yaşıyor), `office::round::begin` (altına daha eski bir veritabanı konduğunda olduğu gibi kapatılacak bir ara var mı), sonra `billing`, `site::alerts`, `site::operations`, `metrics` için `configure` çağrıları ve `site::alerts::started()`. Sonra `watch_deaths`, sunucu daha önce öldüğünde kimin kodunun çalıştığını bulur.

8. **ScyllaDB.** `scylla::start(config, ANSEKAI_SOURCE_DIR "/cql")`: tüm ağın kullanımı ve günlükleri. Yorum, küme yokken bile sunucunun başlamaya devam ettiğini söyler.

9. **Depolama ve önbellek.** `storage::open(path)` ve `cache::open(path, config.cache_memory)`. `config.storage_path` / `config.cache_path` boşsa varsayılanlar `<source dir>/storage` ve `<source dir>/cache` olur.

10. **Oturumlar ve HTTP sunucusu.** `link::SessionTable sessions;` HTTP tarafı ile link sunucusu arasında paylaşılır. `http::Server server({...})` adres, port, `socket_quiet`, `address_limit`, TLS sertifikası ve anahtarı, TLS adresi (`config.link_address`) ve TLS portundan kurulur.

11. **Rotalar.** `server.router()` üzerinde kaydedilir:
    - `GET /api/hello`, `{"message":"Hello from Ansekai"}` döndürür (basit bir sağlık/merhaba rotası).
    - `set_gate(site::gate)`: kurulumdan önce yalnızca bu makineye yanıt verilir; özel bir site paneli de ona bağlı tutar.
    - `site::` rotaları: `add_routes`, `add_user_routes`, `add_doc_routes`, `add_pre_registration_routes`, `add_plan_request_routes`, `add_status_routes`, `add_numbers_routes`, `add_observe_routes`; ve `jams::add_routes`.
    - `network::add_routes`, `network::releases::add_routes`, `network::copies::add_routes`, `network::life::add_routes`, `network::rollouts::add_routes`, `network::homes::add_routes`, `office::papers::add_routes`, `office::round::add_routes`.
    - `set_forward(...)`: main'in paneli başka sunuculardaki oyunlara doğru istek gönderdiğinde kullanılan lambda. Önce `auth::refuse_held(request)` çağırır; bir yanıt döndürürse (hesap bekletiliyor), o döndürülür. Aksi halde `network::homes::forward(request)` isteği oyunun home'una gönderir.
    - Sonra `auth` (rotalar, dağıtım anahtarları (deploy keys), ikinci faktör), `oauth`, `mcp`, `billing`, `site::alerts`, `site::notify`, `site::operations`, `metrics`, `games`, `players` (`sessions` alır), `data`, `realtime`, `storage`, `cache`, `content`, `game_mail` (bir oyunun mail sayfası, maillerinin altındaki sayfa için `add_choice_routes` ve bizim adreslerimiz için `post::add_routes`), `usage`, `plugins`, `loops`, `rooms` (`sessions` alır), `worlds`.
    - Sıra yalnızca iki modülün aynı yolu sahiplenebileceği yerlerde önemlidir (belirsiz: yinelenenler için yönlendirici kuralları `http/` içindedir, burada okunmadı).

12. **WebSocket geri çağrıları (callback).** `server.set_sockets({...})` dokuz geri çağrı verir:
    1. kabul (accept): sorgu boş olmayan bir `ticket` içeriyorsa `rooms::socket_accept` (soket bir odaya aittir), yoksa `players::socket_accept` (bir oyunun modülleri).
    2. mesaj: `game_id`, `rooms::kSocketPrefix` (`"room:"`) ile başlıyorsa `rooms::socket_message`, yoksa `players::socket_message`.
    3. kapandı: `rooms::socket_closed` veya `players::clients_stopped`.
    4. `storage::open_tunnel` (soket üzerinden dosya akışları).
    5. hızlı kabul: `rooms::socket_accept_quick`.
    6. hızlı mesaj: oda soketleri için `rooms::socket_quick`, yoksa `std::nullopt`.
    7. ret: `rooms::socket_refusal(message, binary)`.
    8. bir anahtarın oyunu: `players::game_of_key`; HTTP sunucusu işlerini bununla oyuna göre sıralar.
    9. bir soketin sayıldığı oyun: `rooms::game_of_socket`; bir odanın mesajları oyununa sayılır.
    Yani `game_id` metni aynı zamanda bir işaret görevi görür: oda kodu önüne `"room:"` koyar.

13. **Son çalışmanın bıraktıkları.** `data::leases::load` ve `rooms::forget_lost`, ilk port açılmadan önce ana iş parçacığında çalışır. Bir oyuncunun değişikliklerini getiren bir üye odasının kirasını (lease) bulur ve şimdi açılan bir oda asla son çalışmayla bitenlerden biri olmaz.

    **Link sunucusu ve iş parçacıkları.** `link::Server link({address, tcp_port, udp_port, address_limit}, sessions, handlers)` oyun istemcileri için TCP/UDP sunucusudur. `Handlers`, `kSocketPrefix` ile ayrılır: `run` odalar için `rooms::link_message`, modüller için `players::link_call`; `quick` ve `turn` odalar için `rooms::link_quick` ve `rooms::link_turn`, bir modül hiçbir şeyi hızlı almaz ve bütün mesajları sıralıdır; `refusal` ise `rooms::link_refusal`. Onun iş parçacığı `link.run()` çalıştırır ve istisnada `link server failed` yazar. Buradan sonra her iş parçacığı, süreci bitiren bir `try` içinde, `background`'dan geçer.

14. **WebTransport.** Yalnızca `config.tls_certificate` boş değilse ve `config.webtransport_port != 0` ise oluşturulur: tarayıcılardaki odalar için UDP üzerinde, TLS sertifikasını kullanan bir `webtransport::Server`; `config.link_address` adresine bağlanır, bir adresten `config.address_limit` bağlantı alır ve `files` geri çağrısı `storage::open_tunnel` olur. Oluşturulamaması yalnızca günlüğe yazılır (`webtransport failed`), sunucu onsuz devam eder. Bir iş parçacığı, varsa onu çalıştırır.

15. **Eş (peer) iş parçacıkları.** `config.peer_port != 0` ise bir iş parçacığı `network::peers::serve_tcp(gossip_address, peer_port, router)`, bir diğeri `serve_quic(... certificate, key, router)` çalıştırır. Diğer üyeler bu sunucuyu bu portlardan çağırır; HTTP onlar için de açık kalır. Hatalar günlüğe yazılır.

16. **Arka plan işleri (stop-token iş parçacıkları).** `usage::share` (her `config.spend_check_seconds` sürede: diğerlerine hesapların neyi kullandığını söyle, başka yerlerdeki kullanımı öğren, aşım sınırını geçen oyunları tut), `homes::run` (main, home'u hemen yanıt vermeyen oyunları bitirir), `rollouts::run` (main her imzalı sürümü node'larına taşır), `office::round::run` (main diğerlerine hâlâ main olup olmadığını sorar ve geri yüklemeden sonra arayı kapatır), `gossip::run` (üyeler birbirini izler; bir ağda olmayan sunucu içeride bekler).

17. **Devam ettirme (resume).** `loops::resume`, çalışmakta olan loop'ları ana iş parçacığında yeniden başlatır.

18. **Daha fazla iş parçacığı.** `billing::run` (Paddle ile ödenen planlar; main, biten bir ayın kullanımını ücretlendirir), `operations::run`, `jams::run` (biten jam'ler ve katılımcılarına hediyeler), sonra `mail::configure(config)` ve `mail::run` (postalar arka planda, başlattığı dört thread'de gider, posta sunucusu ayarlanmamışsa hiç gitmez), `game_mail::configure(config)` ve `game_mail::run` (oyunların oyuncularına mailleri, geliştiricilerin mail hesapları üzerinden; durma için `mail_thread` olarak saklanır), `game_mail::post::configure(config)` ve `game_mail::post::run` (main'in Amazon'a verdiği, bizim adreslerimizden giden mailler: oradaki hesaba bakar, hangi maillerin geri döndüğünü duyar ve durması gerekeni durdurur; bir node'da ve SES ayarları yokken hemen döner), `alerts::run`, `metrics::run` (her dakika bir grafik noktası), `office::log::run` (bir main'de değişenler bir hafta kaydında durur), `site::run_status` (aralık `config.status_minute_seconds`: main, açılış sayfasının durumu için her bölgenin dakikalarını sayar), `notify::run_telegram` (uyarılar için Telegram botu), `network::life::run` (her `config.life_check_seconds` sürede: bu sunucu artık başka bir makinede mi yaşıyor), `rooms::network::run` (eşleştirme, beat'ler ve başka sunuculardaki odalar), `rooms::remote_data::run` (başka sunuculardaki oyunların odaları yazmaları gönderir ve kopyaları taze tutar), `rooms::watch::run` (home'lar oda sunucularına neyin değiştiğini söyler), `storage::run` (silinen dosyaların baytları, sıkıştırma ve dosyaların veritabanıyla karşılaştırılması, `config.keep_deleted_seconds` ve `config.file_check_seconds` ile), `cache::run` (önbelleğin süresi dolan key'leri ve nesneleri). Son ikisinin kendi iş parçacıkları vardır, çünkü bir sıkıştırma uzun sürebilir.

19. **Ticker iş parçacığı.** Her `kTickPeriod` (5 sn) sürede bir stop token ile `condition_variable_any` üzerinde bekler (böylece durdurma isteği onu hemen uyandırır), sonra her biri `tick_step` içinde şunları çalıştırır: `plugins::run_due_jobs` (ad "jobs"), `loops::meter_memory` + `rooms::meter_memory` ("memory"), önbellek hesaplarının planlarına yetmezken bir uyarı (`cache::keeps_promises`, "cache"), `network::updating::refresh(rooms::running())` ("updating"), `usage::meter().flush` ("usage"), `loops::flush_logs`, `rooms::flush_logs`. Neden: son birkaç saniyenin sayıları bir çökmede kaybolurdu ve veritabanı her mesaj için ödeme yapmaz. Ayrıca her `config.guest_sweep_seconds` sürede `players::delete_idle_guests` ve `logs::sweep`, `usage::costs::sweep` (bu aydan önceki on iki aydan eski günler) çalıştırır (yoruma göre 30 günden eski günlük satırları). `guests_swept`, "şimdi eksi periyot" ile başlar, bu yüzden ilk süpürme ilk tick'te olur.

20. **Sinyal iş parçacığı.** `sigwait`, SIGTERM veya SIGINT gelene kadar bloklar, `stopping on SIGTERM/SIGINT` yazar, sonra:
    - `mail_thread.request_stop()`: artık bir oyunun yeni maili alınmaz. Yoldakilerin, odaların ihtiyaç duyduğu kadar süresi vardır. Kimsenin yazmadığı bir mail sonraki başlangıçtan sonra bir kez daha giderdi.
    - `game_mail::post::close_door()`: main artık Amazon için mail almaz, ne kendi oyunlarından ne de bir node'dan. Soran "sonra" cevabını alır.
    - `rooms::stop_all(kRoomsStopFor)`: odalar kendi kendilerine bitecekleri gibi biter, kodları tuttuklarını `stop` içinde kaydeder, home'lar bittiklerini duyar.
    - `rooms::network::send_beats_now()`.
    - `ticker_thread.request_stop()` ve `join()`, böylece hiçbir tick son yazmayla aynı anda çalışmaz.
    - `write_waiting()` üzerinde yeniden deneme döngüsü. `db::DatabaseError` durumunda: `passes()` değilse veya deneme sayısı `kLastWriteTries` değerine ulaştıysa `the last write failed` yazar ve vazgeçer; aksi halde 1100 ms uyur ve yeniden dener. Başka bir `std::exception` hemen vazgeçirir. Bir yorum, yazma başarısız olunca bekleyenin geri konduğunu söyler, yani yeniden deneme hiçbir şey kaybettirmez.
    - `rooms::remote_data::flush_all()` (başka sunuculardaki oyunların odaları son değişikliklerini gönderir ve oyuncularının verisini geri verir, en çok 30 saniye), bir kez daha `rooms::network::send_beats_now()`, `site::alerts::stopping()`, `mail_thread.join()` ve `game_mail::post::wait_until_quiet()`: Amazon'a giden mail kalmayana kadar en çok 6 saniye bekler.
    - Bir kez daha `usage::meter().flush(...)`. Mail iş parçacığı, yukarıdaki son yazmadan sonra da bitene kadar mail saydı ve bir Ansekai adresinden giden her mail bir şey tutar. Bu tek denemedir: başarısız olursa `the last mails couldn't be counted` yazılır ve durma devam eder.
    - Sızıntı denetimi sembolü varsa `__lsan_do_recoverable_leak_check()` çalıştırılır (çıkıştan önce yapılır, çünkü yıkıcılar çalışmayacaktır).
    - `std::cout.flush()` sonra `std::_Exit(EXIT_SUCCESS)`. Diğer iş parçacıkları hâlâ çalışır, bu yüzden süreç yıkıcılar olmadan çıkar. O anda çalışan bir istek bağlantısıyla birlikte biter; istemci ya da bir vekil yeniden dener.

21. **Hizmet verme.** `listening on http://<address>:<port>` yazar ve bloklayan `server.run()` çağrısını yapar. Bir gün dönerse bu da buradaki her hata gibidir: süreç biter.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `PROJECT_VERSION` / `ANSEKAI_VERSION` | 1.25.0 | Derlemeye gömülen sürüm metni |
| `ANSEKAI_SOURCE_DIR` | backend klasörünün yolu | `.env`, `migrations`, `cql`, `mail`, varsayılan `storage`/`cache` nerede durur |
| `TSUNAGI_DIR` | `../../Tsunagi` | Tsunagi kaynak yolu, değiştirilebilir |
| `KURA_DIR` | `../../Kura` | Kura kaynak yolu, değiştirilebilir |
| `ANSEKAI_FUZZ` | OFF | Fuzzer'ları derle; sanitizer'ları zorlar; yalnızca clang |
| `TSUNAGI_SANITIZE` | OFF | Her yerde ASan + UBSan |
| OpenSSL en düşük sürüm | 3.2 | Argon2 için |
| nlohmann_json | 3.12.0 | Özetle sabitlenmiş indirme |
| Luau | 0.746 | Özetle sabitlenmiş, yamalı |
| Jolt | v5.3.0 | Özetle sabitlenmiş, en çok SSE4.2, deterministik |
| Box2D | v3.1.1 | Özetle sabitlenmiş, `B2_MAX_WORLDS=4096` |
| `CROSS_PLATFORM_DETERMINISTIC` | ON | Her makinede aynı fizik |
| `kTickPeriod` | 5 sn | Ticker aralığı |
| `kLastWriteTries` | 4 | Durma sırasında bekleyen veriyi yazma denemesi |
| yeniden deneme uykusu | 1100 ms | Bu denemeler arasındaki bekleme |
| `kRoomsStopFor` | 20 sn | Durma sırasında odalara verilen süre (systemd 90 sn'ye izin verir) |
| `WatchdogSec` (servis dosyası) | 60 | Süresinde watchdog mesajı gelmezse systemd yeniden başlatır |
| kullanılan `config.*` | aşağıdaki listeye bakın | `frontend_secret`, `release_state_path`, `database_url`, `database_timeout_seconds`, `database_wait_seconds`, `storage_path`, `cache_path`, `cache_memory`, `address`, `port`, `tls_certificate`, `tls_key`, `link_address`, `tls_port`, `tcp_port`, `udp_port`, `address_limit`, `socket_quiet`, `webtransport_port`, `peer_port`, `gossip_address`, `spend_check_seconds`, `status_minute_seconds`, `guest_sweep_seconds`, `keep_deleted_seconds`, `file_check_seconds` (varsayılanları `core/config` içindedir, burada okunmadı) |

## Isıran şeyler

- Sinyaller `main` başlar başlamaz engellenir. Bu engelden önce oluşturulan herhangi bir iş parçacığı SIGTERM'i varsayılan olarak alır. Engeli her şeyin üstünde tutun.
- `curl_global_init`, herhangi bir iş parçacığı curl kullanmadan önce çalışmalıdır. İş parçacığı oluşturmayı onun üstüne taşımayın.
- Watchdog iş parçacığı bilerek veritabanı beklemesinden ve migration'lardan önce başlar. Ondan önce yavaş bir iş eklerseniz systemd (`WatchdogSec=60`) sunucuyu başlangıç sırasında öldürebilir.
- Durma sırası önemlidir: oyunların maillerinden bitmesi ilk istenir (`close_door` Amazon yolunu kapatır) ve en son beklenirler, onlardan sonra da hâlâ Amazon'a giden mailler. Geri kalanından önce odalar durur (veritabanına kaydederler), sonra ticker join edilir (hiçbir tick son yazmayla yarışmasın), sonra son yazma, sonra uzak veri boşaltma. Sayaç en sonda bir kez daha yazılır, çünkü mail iş parçacığı son yazmadan sonra da sayar. Ticker hâlâ çalışabilirken `write_waiting` çağırmayın.
- Süreç `std::_Exit` ile çıkar, yani yıkıcılar hiç çalışmaz. Kaydedilmesi gereken her şey durma dizisinde kaydedilmelidir. 20 sn'lik oda durdurma, beat'ler, 4 yeniden deneme (yaklaşık 3 sn uyku), `remote_data::flush_all`'ın 30 sn'si ve `wait_until_quiet`'in 6 sn'si systemd'in 90 sn'sinin altında kalır.
- İlk port açıldıktan sonra bir hata `main`'den `return` ile çıkmamalıdır: arka plan iş parçacıkları hiç bitmez. Yeni başlangıç kodunu içteki `try` içinde ya da ilk porttan önce tutun.
- Son çalışmanın veritabanında bıraktıkları ilk port açılmadan önce okunmalıdır.
- `tick_step` yalnızca `std::exception` yakalar.
- WebSocket geri çağrıları `game_id` değerinin `"room:"` önekine (`rooms::kSocketPrefix`) göre ayrılır. Gerçek bir oyun kimliği asla onunla başlamamalıdır.
- `main.cpp`, `ansekai_core` dışında adıyla tutulur. Yeniden adlandırır veya taşırsanız `list(REMOVE_ITEM ...)` satırını güncelleyin, yoksa her testte iki `main` fonksiyonu olur.
- `luau-saturate.cmake` yalnızca long dönüşümünü doğrular (`luai_saturate_long`). Bir Luau yükseltmesi yalnızca int dönüşüm satırını değiştirirse, int sınırlaması eksik olsa da denetim yine geçer (ikinci metin bulunmuştur). Luau'yu yükselttikten sonra iki değiştirmeyi de elle denetleyin.
- Bağımlılıklar yapılandırma zamanında, sabitlenmiş özetlerle indirilir. Bir sürümü değiştirmek yeni SHA256'yı da gerektirir, yoksa yapılandırma başarısız olur.
- Sanitizer bayrakları Ansekai, Tsunagi ve Kura arasında eşleşmelidir. Sanitize seçeneği onların `add_subdirectory` çağrılarından önce gelmelidir; zaten öyledir.
- `ANSEKAI_SOURCE_DIR` ikiliye gömülü mutlak bir yoldur. İkili çalışma zamanında `migrations/`, `cql/`, `.env` dosyalarını orada bekler (dağıtım kaynağı `/opt/ansekai/src/Ansekai/backend` altına koyar).
- Plan adını verse de `include/ansekai/version.hpp` yoktur; aramayın, sürüm CMake tanımıdır.

## Nasıl değiştirilir

- **Sürümü yükseltmek:** `backend/CMakeLists.txt` içindeki `project(ansekai VERSION ...)` satırını düzenleyin. `ANSEKAI_VERSION` kendiliğinden izler. (Bakımcının proje kuralı: yükseltmeden önce sorun ve bir CHANGELOG satırı ekleyin.)
- **HTTP rotaları olan yeni bir modül eklemek:** `src/<module>/*.cpp` ve `include/ansekai/<module>/*.hpp` oluşturun (glob, yeniden yapılandırmadan sonra .cpp dosyasını bulur), ona bir `add_routes(http::Router &)` fonksiyonu verin, başlığı `main.cpp` başında include edin ve rota bloğunda diğerleriyle birlikte çağırın. Ayarlara ihtiyacı varsa kullanılmadan önce bir `configure(config)` çağrısı ekleyin.
- **Yeni bir arka plan işi eklemek:** `main` içinde diğerlerinin yanına bir `background(std::jthread([](std::stop_token stop) { ansekai::mymodule::run(stop); }));` ekleyin ve stop token tetiklendiğinde `run` dönsün. Yalnızca birkaç saniyede bir çalışması gerekiyorsa ve ucuzsa, onun yerine ticker'a bir `tick_step("name", [] { ... });` ekleyin. Durma sırasında veritabanına ulaşması gereken veriyi bellekte tutuyorsa, flush'ını `write_waiting()` ve ticker'a da ekleyin.
- **Yeni bir kütüphane bağımlılığı eklemek:** `CMakeLists.txt` içine `pkg_check_modules(X REQUIRED IMPORTED_TARGET ...)` (veya `URL_HASH` ile sabitlenmiş bir `FetchContent_Declare`) ekleyin ve hedefi `target_link_libraries(ansekai_core PUBLIC ...)` içine ekleyin.
- **Luau'yu yükseltmek:** `FetchContent_Declare(luau ...)` içindeki URL ve `URL_HASH` değerini değiştirin, yapılandırın ve `luau-saturate.cmake` FATAL_ERROR ile başarısız olursa yeni sürümün `VM/src/lnumutils.h` dosyasını okuyup iki `string(REPLACE ...)` desenini güncelleyin. `luau-time.cmake` de değiştirdiği bir yeri bulamazsa durur ve aradığı satırları yazar. Yeni sürümün kütüphanelerinde, süreyi hiç sormayan uzun döngülü başka fonksiyonlara bakın; yamalananları `code_test.cpp` dener.
- **Birim testi eklemek:** `backend/tests/CMakeLists.txt` içine `ansekai_add_test(name name.cpp)` ekleyin.
