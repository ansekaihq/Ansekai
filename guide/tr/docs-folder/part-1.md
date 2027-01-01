# docs-folder — bölüm 1: CI iş akışları, CI betiği ve Dependabot

## Bu bölüm nedir

Bu bölüm "kodu kontrol eden robottur". `.github/` klasöründe yaşar. GitHub bu dosyaları okur ve işleri sizin yerinize çalıştırır: sunucuyu derlemek, testleri çalıştırmak, fuzz testi yapmak, sanitizer'ları çalıştırmak, paneli kontrol etmek, CLI testlerini çalıştırmak ve eskiyen paketler için pull request açmak.

Önce birkaç proje terimi. **Ansekai** oyun backend'idir (ana repo). **Tsunagi**, Ansekai'nin üzerine kurulduğu io_uring ağ motorudur. **Kura** nesne deposudur (object store). **Panel**, `frontend/` içindeki web yönetim sitesidir. **SDK**, oyunların kullandığı istemci kütüphanesidir (native, web, Godot, Unity, CLI). **e2e** uçtan uca (end-to-end) testler demektir: gerçek sunucuyu başlatır ve bir oyun gibi onunla konuşurlar. **Fuzzer**, çökme bulmak için bir ayrıştırıcıya (parser) rastgele girdi yağdıran programdır. **Sanitizer**, program çalışırken belleği ve thread'leri izleyen bir derleyici özelliğidir (ThreadSanitizer = TSan veri yarışlarını (data race) bulur; AddressSanitizer = ASan hatalı bellek erişimini ve sızıntıları bulur; UndefinedBehaviorSanitizer = UBSan tanımsız davranışı bulur).

Kapsam notu: plan `docs/` klasörünü bu modülün parçası olarak adlandırıyor, ancak bu parça yalnızca dört dosya içerir: `.github/dependabot.yml`, `.github/scripts/backend-ci.sh`, `.github/workflows/backend.yml` ve `.github/workflows/sdks.yml`. `docs/` içindeki markdown dosyaları (`cluster.md`, `physics.md`, `rooms.md`, `worlds.md`, `LICENSE`) bu parçada yer almaz ve burada anlatılmaz.

## Baştan sona nasıl çalışır

```
push / PR / schedule / manual
        |
        v
 backend.yml  --- job panel  (node 24: npm ci, next typegen, tsc, eslint)
        |
        +------- job e2e     (in three parts: checkout 6 repos, start Postgres + Scylla, docker debian:13 -> backend-ci.sh e2e)
        +------- job fuzz    (nightly: docker debian:13 -> backend-ci.sh fuzz)
        +------- job sanitizers (Sundays, matrix tsan + asan, each in three parts: backend-ci.sh tsan|asan)

 sdks.yml     --- job cli    (node 22: npm test in SDKs/cli)

 dependabot.yml: weekly npm PRs for frontend and SDKs/cli, monthly PRs for GitHub Actions and the Python of the tests
```

Konteyner (container) içinde `backend-ci.sh <mode>` şunları yapar: paketleri kurar, üç C/C++ kütüphanesini (nghttp3, ngtcp2, cassandra driver) `.ci/deps` içine derler, ardından ya fuzzer'ları derleyip çalıştırır (`fuzz` modu) ya da Node.js kurar, web SDK ve panel bağımlılıklarını derler, sunucuyu derler (`ansekai` hedefi), isteğe bağlı olarak Godot eklentisini derleyip başsız (headless) bir Godot indirir (yalnızca `e2e` modu), bir Python venv başlatır, veritabanlarını bekler, `tests/e2e` çalıştırır ve `findings/` içine bir şey yazıldıysa başarısız olur.

Konteynerde neden Debian 13: sunucu OpenSSL 3.5 ister, GitHub runner'larında (Ubuntu 24.04) ise yalnızca 3.0 vardır. Checkout'u ve veritabanlarını runner yapar; derlemeyi konteyner yapar.

## Dosyalar

### `.github/dependabot.yml` — Dependabot'a hangi paket listelerini izleyeceğini söyler

En üstteki bir yorum sınırı açıklar: sunucunun C/C++ kütüphaneleri ve Node.js `deploy/install.sh` ve `backend/CMakeLists.txt` içinde, Godot `backend-ci.sh` içinde, imajlar `deploy/release.sh` ve `backend.yml` içinde adlandırılır ve Dependabot bunları okuyamaz; bu yüzden OpenSSL, ngtcp2, Luau ve Node.js için GitHub uyarıları ve sürümleri elle izlenir.

#### `version: 2`
Dependabot yapılandırma biçiminin sürümü.

#### `updates` girdisi: `/frontend` içinde npm
Haftalık. En fazla 5 açık PR (`open-pull-requests-limit: 5`). `minor` adlı bir grup, tüm minor ve patch güncellemelerini tek bir PR'da toplar (`update-types: [minor, patch]`); böylece major güncellemeler ayrı PR olarak gelir.

#### `updates` girdisi: `/SDKs/cli` içinde npm
Haftalık, en fazla 5 açık PR, gruplama yok.

#### `updates` girdisi: `/.github/scripts` içinde pip
Aylık. `e2e-requirements.txt` dosyasını, sürümleri ve hash'leriyle güncel tutar.

#### `updates` girdisi: `/` içinde github-actions
Aylık. `actions/checkout`, `setup-node`, `cache`, `upload-artifact` action'larını güncel tutar. İş akışları her action'ı sürümünün commit'iyle ve yorumda sürümüyle adlandırır (`actions/checkout@3d3c42e... # v7.0.1`), Dependabot ikisini de taşır.

### `.github/workflows/docs.yml` ve `.github/scripts/check-links.py` — markdown linkleri

`main`'e push'ta veya herhangi bir `.md` dosyasına, workflow'a ya da betiğe dokunan pull request'te çalışır. Tek iş, `links`, `python3 .github/scripts/check-links.py` çalıştırır. Betik git'in bildiği markdown dosyalarını alır (`git ls-files --cached --others --exclude-standard "*.md"`, böylece build klasörleri ve indirilenler dışarıda kalır), kendi repoları olan `SDKs/` hariç. Kod bloklarını ve satır içi kodu atar, sonra her göreli linki `](hedef)` kontrol eder (`#`'den önceki kısım, URL çözülmüş, böylece `%5Badmin%5D` çalışır): dosya markdown'ın yanında var olmalıdır. Web linkleri ve `mailto:` atlanır. Bu reponun dışına (`../../Tsunagi/...`) ya da iç içe bir SDK reposuna (`SDKs/native`, `web`, `godot`, `unity`, `NESTED` listesi) giden link, klasör senin makinende olsa bile kırık sayılır, çünkü CI yalnızca Ansekai'yi çeker: onlara GitHub adresiyle link ver. Her kırık linki yazar ve 1 ile çıkar, ya da "every link leads somewhere" yazar. Dosya taşıyan veya yeniden adlandıran bir pull request'ten önce repo kökünden yerelde çalıştır.

### `.github/workflows/sdks.yml` — CLI'yi test eder

Başlık yorumu: burada yalnızca CLI derlenir. Native SDK, Web SDK ve Godot eklentisi kendi repolarında derlenir (Ansekai-Native, Ansekai-Web, Ansekai-Godot).

#### `name: SDKs`
GitHub'da görünen iş akışı adı.

#### `on:` tetikleyicileri
`push` ve `pull_request` üzerinde yalnızca `SDKs/cli/**` altındaki dosyalar ya da bu iş akışı dosyası değiştiğinde çalışır; ayrıca elle `workflow_dispatch` ile çalışır.

#### `permissions: contents: read`
Varsayılan olarak salt okunur token. Yazma gerektiren bir iş bunu kendisi istemelidir.

#### job `cli` ("CLI")
`ubuntu-24.04` üzerinde çalışır, `timeout-minutes: 10`. Adımlar: `persist-credentials: false` ile `actions/checkout@v7` (token git yapılandırmasında bırakılmaz); Node 22 ile `actions/setup-node@v7`; ardından `SDKs/cli` içinde `npm test`.

### `.github/workflows/backend.yml` — sunucu, panel, fuzzer'lar, sanitizer'lar

Başlık yorumu: sunucu Debian 13 içinde derlenir ve e2e testleri PostgreSQL ve ScyllaDB'ye karşı çalışır; Tsunagi ve Kura, bir geliştirici makinesindeki gibi Ansekai'nin yanında durur. Repolar özel (private) olduğu sürece, `SIBLINGS_TOKEN` sırrı (Contents read yetkili ince ayarlı bir token) Tsunagi, Kura, Ansekai-Godot ve Ansekai-Web'i okur. Bu tür her checkout `token: ${{ secrets.SIBLINGS_TOKEN || github.token }}` kullanır; böylece repo herkese açıksa sır olmadan da çalışır.

#### `name: Backend`

#### `on:` tetikleyicileri
- `main` dalına `push`, yalnızca `backend/**`, `frontend/**`, `deploy/install.sh`, testlerin okuduğu `deploy` dosyaları (`release.sh`, `paper.sh`, `scripts/backup.sh`, `scripts/copies.py`), iş akışının kendisi, `.github/scripts/backend-ci.sh` veya `.github/scripts/e2e-requirements.txt` değiştiğinde.
- `pull_request` yalnızca `frontend/**` veya iş akışı dosyası için (yani PR'lar yalnızca panel işini çalıştırır; aşağıdaki e2e üzerindeki `if` koşuluna bakın).
- `schedule`: `23 2 * * *` (her gece: testler ve fuzzer'lar) ve `41 3 * * 0` (her Pazar: sanitizer'lar).
- Elle çalıştırmak için `workflow_dispatch`. `tests` girdisi uçtan uca testlerin adlarını alır (`test_setup test_worlds`): yalnızca bunlar koşar, fuzzer'lar ve sanitizer'lar olmadan ve bir push'un koşusunu bitirmek yerine onun yanında. Daha önceki bir testin yaptığına ihtiyaç duyan testin listesinde o test de olmalı.

#### `concurrency`
Grup `backend-${{ github.ref }}`, `cancel-in-progress: true` ile: aynı daldaki yeni bir çalıştırma eskisini iptal eder.

#### `permissions: contents: read`
Aynı salt okunur varsayılan.

#### job `panel` ("Panel")
Ubuntu 24.04, 15 dakika sınırı. Checkout, `frontend/package-lock.json` üzerinden anahtarlanan npm önbelleği ile Node 24. `frontend` içinde tek bir adım: `npm ci --no-audit --no-fund`, `npx next typegen` (`PageProps` gibi rota tipleri Next'ten gelir ve `.next` içinde durur; taze bir checkout'ta bu klasör yoktur), `npx tsc --noEmit -p .`, `npx eslint .`. Pull request'ler dahil her tetikleyicide çalışır.

#### job `e2e` ("Server and end to end tests")
Koşul: `github.event_name != 'pull_request' && github.event.schedule != '41 3 * * 0'`; yani push'ta, gece çalışmasında ve elle çalıştırmada çalışır, PR'larda ve Pazar zamanlamasında asla çalışmaz. 90 dakika sınırı. Bütün testler tek işte bir buçuk saatten uzun sürüyordu; bu yüzden üç iş yan yana çalışır (`matrix.part`: `1/3`, `2/3`, `3/3`), her biri sunucuyu derler ve kendi parçasının gruplarını oynatır. Bir grupta hangi testlerin, bir parçada hangi grupların olduğunu `backend/tests/e2e/groups.py` söyler. Test adlarıyla elle başlatılan bir çalıştırma tek iştir. `fail-fast: false`: başarısız olan bir parça diğerlerini durdurmaz. Adımlar:
1. Çalışma alanında altı repo çıkarılır (altı checkout adımı): Ansekai (yol `Ansekai`), `ansekaihq/Tsunagi` (`Tsunagi`), `ansekaihq/Kura` (`Kura`), `ansekaihq/Ansekai-Native` (`Ansekai/SDKs/native` içine, herkese açık, token yok), `ansekaihq/Ansekai-Godot` (`Ansekai/SDKs/godot`) ve `ansekaihq/Ansekai-Web` (`Ansekai/SDKs/web`).
2. `.ci` yolunda `actions/cache@v6`; anahtar `backend-e2e-<deploy/install.sh ve backend/CMakeLists.txt hash'i>-<run_id>`, geri yükleme anahtarı (restore-key) ise run id'siz. Böylece kütüphaneler, Node.js ve ccache, bu iki dosya değişene kadar yeniden kullanılır. Üç parça aynı şeyi derler ve anahtarı paylaşır, ilk biten kaydeder.
3. `$POSTGRES_IMAGE`, yani `postgres:17` (host ağı, trust kimlik doğrulama, `max_connections=300`, konteyner `ansekai-postgres`) ve `$SCYLLA_IMAGE`, yani `scylladb/scylla:2025.1` (konteyner `ansekai-scylla-dev`, host portu 9142, 127.0.0.1 üzerinde 9042'ye eşlenir, `--smp 1 --memory 1G --overprovisioned 1 --developer-mode 1`) başlatılır. İmajlar iş akışının başındaki `env` içinde bir kez, digest'leriyle adlandırılır: yeri değişen bir etiket burada hiçbir şeyi değiştirmez.
4. "Build and test": çalışma alanı `/work` olarak ve docker soketi bağlanmış halde, `$DEBIAN_IMAGE` imajıyla (`deploy/release.sh`'in adlandırdığı digest'le `debian:13`) `docker run --rm --network host --security-opt seccomp=unconfined`, `backend-ci.sh e2e`, `E2E_PART` ya da `E2E_TESTS` ile çalıştırılır. io_uring Docker'ın varsayılan profili tarafından engellendiği için `seccomp=unconfined` gerekir. Docker soketi, testlerin Scylla konteynerinde `docker exec` çağırmasını sağlar.
5. Hata olursa Scylla günlüğünün son 100 satırı yazdırılır.

#### job `fuzz` ("Fuzzers")
Koşul: gece zamanlaması `23 2 * * *` veya elle çalıştırma. 90 dakika sınırı. Yalnızca Ansekai, Tsunagi, Kura çıkarılır. Önbellek anahtarı `backend-fuzz-<run_id>`, `backend-fuzz-` geri yüklenir; böylece corpus (kaydedilmiş ilginç girdiler) gece gece büyür. Konteyner `--security-opt seccomp=unconfined`, `-e FUZZ_SECONDS=300` ve `fuzz` moduyla çalışır (veritabanı yok, host ağı yok, docker soketi yok). Hata olursa `findings/` klasörü `fuzz-findings` adlı artifact olarak yüklenir.

#### job `sanitizers` ("End to end tests under ...")
Koşul: Pazar zamanlaması `41 3 * * 0` veya elle çalıştırma. 180 dakika sınırı. `strategy.fail-fast: false`; yani bir sanitizer başarısız olursa diğeri iptal edilmez. Matris: `sanitizer`, `{mode: tsan, name: ThreadSanitizer}` ya da `{mode: asan, name: AddressSanitizer and UndefinedBehaviorSanitizer}`; `part` ise önceki işteki gibidir. Ansekai, Tsunagi, Kura ve Ansekai-Web çıkarılır (testler odaları ve dosyaları Web SDK üzerinden oynatır; sanitizer derlemeleri Godot'u atladığı için Godot eklentisi çıkarılmaz). Önbellek anahtarı `backend-<mode>-<hash>-<run_id>`. Bir adım `sudo sysctl -w vm.mmap_rnd_bits=28` çalıştırır, çünkü ThreadSanitizer, yeni çekirdeklerin kullandığı 32 rastgele adres bitiyle gölge belleğini (shadow memory) eşleyemez. Ardından aynı veritabanları, `${{ matrix.sanitizer.mode }}` ile aynı konteyner çalıştırması gelir ve hata olursa `findings/` klasörü `<mode>-findings-<işin numarası>` olarak yüklenir.

### `.github/scripts/backend-ci.sh` — Debian 13 konteynerinin içinde çalışan betik

`set -euo pipefail` ile Bash (herhangi bir hatada, tanımsız değişkende veya başarısız boru (pipe) aşamasında durur). İlk argüman moddur (zorunlu, hata metni "e2e, tsan, asan or fuzz"). Tek çağıran `backend.yml`'dir (grep doğrular: e2e, fuzz ve sanitizers işleri).

#### En üstteki değişkenler
`WORK=/work` (Ansekai, Tsunagi, Kura'yı yan yana tutan bağlanmış klasör), `KEEP=$WORK/.ci` (önbelleğin sakladığı şey), `DEPS=$KEEP/deps` (kurulu kütüphaneler), `ANSEKAI`, `BACKEND`, `mode`, `GODOT_RELEASE=4.5-stable` (eklentinin üzerine derlendiği Godot API'si; yorum `SDKs/godot/CMakeLists.txt` dosyasına işaret eder), `GODOT_X86_64_SHA` ve `GODOT_ARM64_SHA` (iki arşivinin sha512'si).

#### `say()`
ANSI kaçış kodlarıyla kalın bir `== text ==` başlık satırı yazdırır. Yalnızca günlüklerin okunaklı olması içindir.

#### Paketler adımı
`DEBIAN_FRONTEND=noninteractive` ayarlar, `apt-get update` çalıştırır, araç zincirini ve geliştirme kütüphanelerini kurar (build-essential, cmake, ninja, pkg-config, git, curl, clang, llvm, ccache, libssl-dev, libpq-dev, libcurl, liburing, libuv, zlib, postgresql-client, unzip, python3 ve venv, xz-utils). Ardından `docker-cli` kurar; yoksa `docker.io`'ya döner. Release derlemesinin LTO'su `llvm-ar` ister, bunu `llvm` paketi sağlar.

#### `eval` ile sürüm sabitleme
`eval "$(grep -E '^(NGHTTP3|NGTCP2|CASSANDRA|NODE_VERSION|NODE_X64|NODE_ARM64)(_SHA)?=' deploy/install.sh | sed 's/ *#.*//')"` komutu sürüm ve sağlama toplamı (checksum) değişkenlerini `deploy/install.sh` içinden okur (sondaki yorumları atar) ve bu kabukta tanımlar: `NGHTTP3`, `NGHTTP3_SHA`, `NGTCP2`, `NGTCP2_SHA`, `CASSANDRA`, `CASSANDRA_SHA`, `NODE_VERSION`, `NODE_X64_SHA`, `NODE_ARM64_SHA`. Yani bu sürümleri adlandıran tek yer install.sh'dir; CI onu izler. Sonra `PKG_CONFIG_PATH`, `$DEPS/lib/pkgconfig` olarak ayarlanır ve klasörler oluşturulur.

#### `build_library()`
Parametreler: ad, sürüm, url, sha256, pkg-config modülü, ardından ek cmake bayrakları. `pkg-config --modversion <module>` zaten sürüme eşitse "is there" yazdırır ve döner (önbellek isabeti). Aksi halde arşivi `$KEEP/downloads` içine indirir, sha256'yı denetler (`sha256sum -c`, uyuşmazlık çalıştırmayı başarısız kılar), geçici bir klasöre açar, Ninja Release ile yapılandırır, kurulum öneki `$DEPS`, libdir `lib`, RPATH `$DEPS/lib`, derler, kurar ve geçici klasörü siler. Yan etkiler: ağ, `.ci` altındaki dosyalar. Uç durum: install.sh içindeki sürüm değişirse pkg-config sürümü farklı olur ve yeniden derler.

#### Kütüphaneler adımı
Üç çağrı: nghttp3 (yalnızca kütüphane, statik yok, test yok), ngtcp2 (modül `libngtcp2_crypto_ossl`, OpenSSL açık), cassandra (ScyllaDB için DataStax C++ sürücüsü; `-DCMAKE_POLICY_VERSION_MINIMUM=3.5`, `-Wno-error`, statik yok).

#### ccache kurulumu ve sanitizer çalışma zamanı
`CCACHE_DIR=$KEEP/ccache`, `CCACHE_MAXSIZE=2G`. `e2e` dışındaki her mod için `libclang-rt-dev` kurulur (libFuzzer ve sanitizer'lar bununla gelir).

#### `fuzz` modu bloğu
`$KEEP/build-fuzz` dizinini clang, RelWithDebInfo, ccache ve `-DANSEKAI_FUZZ=ON` ile yapılandırır (bu, `backend/CMakeLists.txt` içinde ayrıca `TSUNAGI_SANITIZE=ON` değerini zorlar). Yedi hedef derler: `http_request_fuzz`, `websocket_fuzz`, `wire_fuzz`, `physics_fuzz`, `luau_fuzz`, `world_fuzz`, `picture_fuzz`. `$WORK/findings` oluşturur. `LSAN_OPTIONS` ve `UBSAN_OPTIONS` değişkenlerini `tests/lsan.supp` ve `tests/ubsan.supp` bastırma dosyalarına ayarlar (kütüphanelerin bilinen bulguları). Fuzzer'lar üzerinde döner: corpus klasörü `$KEEP/corpus/<_fuzz'sız ad>`; `luau_fuzz` ve `world_fuzz` için ek argümanlar bir sözlük (`luau.dict`, `world.dict`) ve bir tohum (seed) klasörüdür (`tests/fuzz/seeds/luau`, `.../world`). Her biri `-max_total_time=${FUZZ_SECONDS:-300}` (varsayılan 300 saniye), `-timeout=10`, `-rss_limit_mb=4096`, `-max_len=2048`, `-artifact_prefix=$WORK/findings/<fuzzer>-`, `-print_final_stats=1` ile çalışır. Çıktı, gürültülü NEW/REDUCE/pulse satırlarını gizlemek için grep ile süzülür; fuzzer sıfırdan farklı kodla çıkarsa `|| failed=1` bunu kaydeder (grep hiçbir şey yazdırmadığında da sıfırdan farklı döner, ama libFuzzer her zaman bir şey yazdırdığı için pratikte beklenmez). Sonrasında `*slow-unit-*` ile eşleşen dosyalar silinir (yavaş birim, hata değil yoğun bir runner demektir). `failed` ayarlıysa veya `findings/` boş değilse bir mesaj yazdırır ve `exit 1`; aksi halde `exit 0`. Fuzz modunda betik burada biter.

#### Node.js adımı (e2e, tsan, asan)
`uname -m` çıktısından `x64` veya `arm64` seçer. `$KEEP/node/bin/node` yoksa veya sürümü `$NODE_VERSION` değilse tarball'u nodejs.org'dan indirir, `install.sh` içindeki sha256 ile doğrular, `$KEEP/node` klasörünü değiştirir ve açar. Sebep: testler panelin TypeScript'ini doğrudan çalıştırır ve Debian'ın eski Node'u bunu yapamaz. Ardından `PATH`'e yeni node eklenir, `SDKs/web` içinde `npm ci` ve `npm run build`, `frontend` içinde `npm ci` çalışır.

#### Sunucu derleme adımı
Varsayılan derleme dizini `$BACKEND/build`, `-DCMAKE_BUILD_TYPE=Release` ile. `tsan` modunda: dizin `$KEEP/build-tsan`, RelWithDebInfo ve C, C++, exe ve paylaşımlı bağlayıcı (linker) bayraklarında `-fsanitize=thread -fno-omit-frame-pointer`. `asan` modunda: dizin `$KEEP/build-asan`, RelWithDebInfo ve `-DTSUNAGI_SANITIZE=ON`. Sonra clang, `CMAKE_LINKER_TYPE=SYSTEM`, `CMAKE_BUILD_RPATH=$DEPS/lib`, ccache başlatıcılarıyla (launcher) tek bir cmake yapılandırması ve `cmake --build ... --target ansekai`.

#### Godot adımı (yalnızca `e2e` modu)
Sanitizer modları bunu atlar, çünkü sanitizer'larla derlenmiş bir Godot gerekirdi. `x86_64` veya `arm64` seçer; ikili dosya önbellekte yoksa `$GODOT_RELEASE` için godotengine sürümünden başsız çalışabilen Godot zip'ini indirir, betikteki sha512 ile doğrular, açar, `chmod +x` yapar. Eklentiyi `SDKs/godot` içinden `$KEEP/build-godot` içine derler (Release, `-DGODOTCPP_TARGET=template_debug`, clang, ccache). `ANSEKAI_E2E_GODOT` (Godot yolu) ve `ANSEKAI_E2E_REQUIRE_GODOT=1` (testler Godot kısmını atlamamalı) değişkenlerini dışa aktarır. Bu testlerde bir misafir, veri, dosyalar ve bir oda Godot içinde oynatılır.

#### Testler adımı
`$KEEP/venv` içinde bir venv oluşturur ve `aioquic` ile `cryptography`'yi (test istemcisi QUIC/WebTransport konuşur) ve ihtiyaç duyduklarını `.github/scripts/e2e-requirements.txt` dosyasından kurar: her sürüm orada adlandırılır ve `--require-hashes` yalnızca hash'i orada olan dosyaları alır. Dosya `e2e-requirements.in` içinden üretilir, ilk satırları hangi komutla olduğunu söyler. `pg_isready -h localhost -U postgres` için en fazla 60 kez 2 saniye bekler. `docker exec ansekai-scylla-dev cqlsh -e "SELECT now() FROM system.local"` başarılı olana kadar en fazla 90 kez 2 saniye bekler (ScyllaDB ilk seferde yavaştır). Zaman aşımına uğrarsa bu beklemelerin hiçbiri başarısız olmaz; bunun yerine testler başarısız olur (belirsiz: bekleme bittiğinde açık bir hata yok).
Sonra `$WORK/findings` klasörünü boşaltır ve sanitizer seçeneklerini dışa aktarır: `TSAN_OPTIONS` (bastırmalar `tests/tsan.supp`, `log_path=$WORK/findings/tsan`, `halt_on_error=0`, `second_deadlock_stack=1`), `ASAN_OPTIONS="detect_leaks=1 halt_on_error=0"`, `LSAN_OPTIONS` ve `UBSAN_OPTIONS` (bastırmalar, yığın izleri, durma yok). Bir yorum açıklar: ASan/UBSan bir günlük dosyasına değil çıktıya yazar, çünkü günlük dosyası yeni bir tanımlayıcı (descriptor) gerektirir ve tüm tanımlayıcıları kullanımda olan bir sunucu bunu açamaz ve sessizce ölürdü.
`$BACKEND` içinden `python tests/e2e <build>/ansekai` çalıştırır ve çıktıyı `$WORK/e2e.log` dosyasına tee ile yazar. `pipefail` nedeniyle başarısız bir test çalıştırması betiği burada durdurur.
Ardından günlük `runtime error:`, `UndefinedBehaviorSanitizer`, `AddressSanitizer` veya `LeakSanitizer` içeriyorsa, her eşleşmeyi öncesindeki 2 ve sonrasındaki 30 satırla birlikte `findings/sanitizers` içine kaydeder. `findings/` içinde bir şey varsa (TSan günlükleri veya bu dosya) ilk 20000 baytı yazdırır ve `exit 1`. Testler geçse bile çalıştırmanın yine de başarısız olmasının nedeni budur: `halt_on_error=0` ile sanitizer raporları sunucuyu durdurmaz.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `GODOT_RELEASE` | `4.5-stable` | e2e Godot testleri için kullanılan Godot sürümü |
| `FUZZ_SECONDS` | varsayılan 300 (iş akışı 300 ayarlar) | Her fuzzer'ın çalıştığı saniye |
| libFuzzer `-timeout` | 10 | Tek bir girdinin takılma sayılması için geçen saniye |
| `-rss_limit_mb` | 4096 | Fuzzer başına bellek sınırı |
| `-max_len` | 2048 | Üretilen en uzun girdi (bayt) |
| `CCACHE_MAXSIZE` | 2G | ccache boyutu |
| `NODE_VERSION` | install.sh içinde | Konteyner testlerinde kullanılan Node |
| `DEBIAN_IMAGE`, `POSTGRES_IMAGE`, `SCYLLA_IMAGE` | backend.yml'nin `env` bölümü | Digest'leriyle imajlar |
| nghttp3 / ngtcp2 / cassandra | 1.18.0 / 1.25.0 / 2.17.1 (okuma anında install.sh içinde) | CI'ın derlediği kütüphane sürümleri |
| Postgres imajı / Scylla imajı | `postgres:17` / `scylladb/scylla:2025.1` | Testler için veritabanları |
| Postgres `max_connections` | 300 | Çok sayıda test bağlantısına izin verir |
| Scylla portu | 127.0.0.1:9142 -> 9042 | Testlerin kullandığı host portu |
| Panel işi Node / CLI işi Node | 24 / 22 | Bu işlerin Node sürümleri |
| Zaman aşımları | panel 15, cli 10, fuzz 90, e2e 90, sanitizers 180 dakika | İş sınırları |
| Gece cron'u | `23 2 * * *` | Testler + fuzzer'lar |
| Pazar cron'u | `41 3 * * 0` | TSan ve ASan/UBSan |
| `vm.mmap_rnd_bits` | 28 | TSan için gerekli |
| Dependabot | frontend haftalık (limit 5, minor grubu), SDKs/cli haftalık (limit 5), actions aylık | Güncelleme takvimi |

## Dikkat edilmesi gerekenler

- İki cron dizesi `backend.yml` içinde iki kez geçer: `on.schedule` içinde ve işlerin `if:` koşulunda. Birini değiştirirseniz ikisini de değiştirin, yoksa iş sessizce hiç çalışmaz.
- `e2e` pull request'leri (ve Pazar'ı) atlar. Pull request'ler yalnızca `panel` işini çalıştırır, o da yalnızca `frontend/**` veya iş akışı değiştiğinde. Backend değişiklikleri `main`'e push'tan sonra test edilir.
- `backend-ci.sh` sürümleri `deploy/install.sh` içinden `grep` ve `eval` ile okur. Bu değişkenleri yeniden adlandırırsanız ya da aynı satıra sondaki `#` yorumu dışında kod koyarsanız CI bozulur (veya beklenmedik kabuk kodu çalışır).
- Önbellek anahtarı yalnızca `deploy/install.sh` ve `backend/CMakeLists.txt` dosyalarının hash'ini alır. Betikteki Godot sürümünü değiştirmek önbelleği anahtar yoluyla geçersiz kılmaz, ancak betiğin kendisi Node sürümünü ve Godot ikili yolunu yeniden denetler.
- Sanitizer raporları testleri durdurmaz (`halt_on_error=0`); başarısızlık, sonda `findings/` klasörünün boş olmamasından gelir. Testlerden önceki `find ... -delete` komutunu kaldırmayın, yoksa eski bulgular yeni çalıştırmaları başarısız kılar.
- Fuzz işi veritabanı başlatmaz ve `--network host` kullanmaz; sanitizers ve e2e işleri kullanır. Sanitizer işi Native veya Godot'u çıkarmaz.
- Her checkout'ta `persist-credentials: false` vardır: bu token ile push eden adımlar eklemeyin.
- Özel kardeş repolar `SIBLINGS_TOKEN` ister; sır eksikse `github.token`'a dönülür, o da diğer özel repoları okuyamaz, bu yüzden checkout başarısız olur.
- Docker `--security-opt seccomp=unconfined` io_uring için gereklidir.
- Dependabot C/C++ kütüphanelerini güncelleyemez; bir insanın bunları izlemesi gerekir.

## Nasıl değiştirilir

1. **Yeni bir fuzzer ekleme**: `backend/tests/fuzz/` içine yazın ve hedefi `backend/tests/fuzz/CMakeLists.txt` içine ekleyin. `backend-ci.sh` içinde adını hem `cmake --build ... --target` listesine hem de `for fuzzer in ...` döngüsüne ekleyin. Sözlük veya tohumlar için luau ve world örnekleri gibi bir `[[ "$fuzzer" != x_fuzz ]] || extra=(...)` satırı ekleyin.
2. **Bir kütüphaneyi (nghttp3, ngtcp2, cassandra) veya Node hattını yükseltme**: yalnızca `deploy/install.sh` içindeki sürüm ve `_SHA` satırlarını düzenleyin. CI bunları kendiliğinden alır ve dosya hash'i değiştiği için önbellek anahtarı da değişir.
3. **e2e'ye yeni bir SDK reposu ekleme**: `backend.yml` içindeki `e2e` işine `repository: ansekaihq/<name>`, `path: Ansekai/SDKs/<dir>`, `persist-credentials: false` ve `SIBLINGS_TOKEN` yedekli token ile, diğer adımların adlandırdığı commit'le bir `actions/checkout` adımı ekleyin; sonra `backend-ci.sh` içinde e2e Godot benzeri blokta derlemesini ekleyin.
4. **Zamanlamayı veya fuzz süresini değiştirme**: `on.schedule` içindeki cron'u ve işlerin eşleşen `if:` dizesini düzenleyin; fuzz süresi için `fuzz` işinin docker komutundaki `FUZZ_SECONDS=300` değerini değiştirin.
5. **Dependabot ile yeni bir npm klasörünü izleme**: `.github/dependabot.yml` içine `package-ecosystem: npm`, `directory` ve bir `schedule` ile bir `updates` girdisi ekleyin. Başka bir klasörün CLI testleri için `sdks.yml` dosyasına bir iş ve yolunu her iki `paths` listesine ekleyin.
