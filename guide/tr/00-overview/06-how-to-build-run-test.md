# 6. Nasıl derlenir, çalıştırılır ve test edilir

Buradaki her komut projenin bir README'sinden, `CMakeLists.txt`'sinden, `package.json`'ından ya da CI betiğinden kopyalandı. Hiçbir şey uydurulmadı. Bir adım bu dosyalarda olmayan bir şeye ihtiyaç duyuyorsa metin bunu söyler.

**"Derlemek" ne demek.** C++ kodu metindir. Bir **derleyici** (burada `clang++`) onu bilgisayarın çalıştırabileceği programa çevirir. **CMake**, `CMakeLists.txt` (tarif) dosyasını okuyup talimatları yazan bir araçtır; **Ninja** onları hızlıca çalıştırır. Yani hep iki adım atarsın: yapılandır (`cmake -S kaynak -B build`), sonra derle (`cmake --build build`).

## Başlamadan önce: ne kurmalı

| Ne için | Neye ihtiyacın var | Kaynak |
| --- | --- | --- |
| Bütün C++ | Linux, CMake 3.25 ya da yenisi (Tsunagi, Kura), C++23 derleyicisi, Ninja | `Tsunagi/CMakeLists.txt`, `Tsunagi/README.md` |
| Tsunagi | `liburing`. Linux 6.12 ve yenisinde test edilmiş | `Tsunagi/README.md` |
| Sunucu | OpenSSL 3.2 ya da yenisi (kod bunu ister; deploy README'si QUIC için 3.5 gerektiğini söyler), libpq, libcurl, zlib, libngtcp2 + libngtcp2_crypto_ossl + libnghttp3 ve DataStax `cassandra` sürücüsü | `backend/CMakeLists.txt`, `deploy/README.md` |
| Sunucu (CMake'in kendisi indirir) | nlohmann_json 3.12.0, Luau 0.746, Jolt v5.3.0, Box2D v3.1.1, her biri SHA256 ile doğrulanır | `backend/ARCHITECTURE.md` |
| Veritabanı | Yerelde çalışan PostgreSQL. Testler için `postgres` kullanıcısına güvenen bir tane | README |
| Bir ağın kullanımı ve logları | ScyllaDB (bir sunucu ve bir ağ onsuz olabilir, bazı testler ister, `E2E_NO_SCYLLA=1` onları atlar) | README |
| Panel, Docs, web SDK, CLI | Node.js. Web SDK 22 ya da yenisini, CLI 20 ya da yenisini ister | `SDKs/web/package.json`, `SDKs/cli/package.json` |

Klasör düzeni: **Tsunagi ve Kura, Ansekai'nin yanında olmalı** (klasörler yan yana), ya da `TSUNAGI_DIR` ve `KURA_DIR` ayarlanmalı.

## 1. Tsunagi (motor)

`Tsunagi/README.md`'den:

```sh
cd Tsunagi
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- Örnekler (`hello_http`, `multithread_http`, `udp_echo`, `udp_sockperf`) ve testler yalnızca Tsunagi en üst proje olduğunda derlenir.
- Her test bir programdır ve birer birer çalışırlar, çünkü halkalar aynı `ulimit -l`'den (kilitli bellek limiti) alır.
- `-DTSUNAGI_SANITIZE=ON` adres ve tanımsız davranış sanitizer'larıyla derler.

## 2. Kura (nesne deposu)

`Kura/README.md`'den:

```sh
cd Kura
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Sanitizer'lar için `-DKURA_SANITIZE=ON`. `benchmarks/store_bench` gerçek bir diski ölçer ve onu kendiliğinden hiçbir şey çalıştırmaz: `./build/store_bench <ölçülecek diskte boş bir klasör> [thread sayısı]`.

## 3. Ansekai sunucusu

### Veritabanını ve ayarları hazırla

Ansekai README'sinden:

```sh
createdb -h localhost -U postgres ansekai
cp backend/.env.example backend/.env
```

Backend başlarken `backend/migrations` dosyalarını kendisi uygular.

ScyllaDB için (bazı testler ister, bir sunucu ve bir ağ için isteğe bağlı), bir geliştirici makinesinde:

```sh
docker run -d --name ansekai-scylla-dev -p 127.0.0.1:9142:9042 scylladb/scylla:2025.1 --smp 1 --memory 1G --overprovisioned 1 --developer-mode 1
```

Sonra `backend/.env` içinde `ANSEKAI_SCYLLA_HOSTS=127.0.0.1` ve `ANSEKAI_SCYLLA_PORT=9142` ayarla.

### Derle ve çalıştır

```sh
cmake -S backend -B backend/build -G Ninja -DCMAKE_CXX_COMPILER=clang++
cmake --build backend/build
./backend/build/ansekai          # 127.0.0.1:4000 üzerinde dinler
```

İlk yapılandırma Luau, Jolt ve Box2D'yi indirir, bu yüzden biraz sürer. `backend/.env.example` dosyasının yorumları her ayarı açıklar (veritabanı adresi, portlar, `ANSEKAI_FRONTEND_SECRET`, mail, Google girişi, ödemeler).

### Paneli çalıştır

```sh
cd frontend
npm install
ANSEKAI_FRONTEND_SECRET=... npm run dev     # http://localhost:3000 üzerinde açılır
```

`ANSEKAI_FRONTEND_SECRET`, `backend/.env` içinde ve frontend için **aynı uzun rastgele metin** olmalı (`openssl rand -hex 32` gibi). O olmadan hiç kimse "bu makine" sayılmaz, bu yüzden kurulum açılmaz. `next dev`'i doğrudan çalıştırma: `npm run dev`, ziyaretçinin adresini ve sırrı ekleyen `server.mjs` üzerinden geçer.

`backend/.env` içinde kendi makinende iki ayar daha önemlidir. `ANSEKAI_ADMIN_SECOND_STEP` varsayılan olarak true'dur: admin tarafı açılmadan önce admin bir doğrulayıcı uygulaması (TOTP) kurmalıdır, sonra onu parola, uygulamanın kodu ve maille gelen bir kodla açar. Mail sunucusu yoksa bu kod sunucunun günlüğünde durur. Atılacak bir yerel sunucu için `backend/.env` içine `ANSEKAI_ADMIN_SECOND_STEP=false` yaz (e2e testleri de aynısını yapar). `ANSEKAI_SECRET_KEY_FILE`, veritabanındaki sırları (`site_settings`, main'in tuttuğu node sırları, admin doğrulayıcı sırları) kilitleyen anahtarın dosyasıdır; varsayılanı `/etc/ansekai/secret.key`'dir, sunucuda onu `deploy/install.sh` yapar. Kendi makinende klasör izin veriyorsa sunucu dosyayı ilk başlangıçta kendisi yapar. Yapamazsa `no secret key in ...` loglar ve sırları düz metin tutar, bu yüzden değişkeni repo dışındaki kendi dosyana yönlendir. Anahtar dosyasını veritabanı yedeklerinden ayrı yedekle (anahtarıyla birlikte sızan bir yedek ikisini de verir); başka sunucuya kopyalanan veritabanı aynı anahtarı ister.

### İlk başlatma

`http://localhost:3000` adresini makinenin kendisinde aç. Kurulum dili ve bu sunucunun ne olduğunu sorar: **Main** (yeni bir ağ başlatır, admin hesabını sorar) ya da **Game node** (bir ağa anahtarıyla katılır). Kurulumun gösterdiği admin adresini sakla: giriş yapmış admin olmayan herkese 404 döner.

### Sunucunun testlerini çalıştır

```sh
ctest --test-dir backend/build --output-on-failure
```

Bu yirmi üç birim programı (`http_test`, `auth_test`, `critical_test`, `limits_test`, `tokens_test`, `realtime_test`, `rooms_test`, `billing_test`, `office_test`, `prices_test`, `plans_test`, veritabanı olmadan hiçbir şey yapmayan `plan_store_test`, `thread_pool_test`, `link_test`, `shares_test`, `cache_test`, `members_test`, `code_test`, `game_mail_test`, `mail_pictures_test`, `docs_search_test` ve sanitizer yoksa `crashes_test`) ve `e2e`'yi çalıştırır (`backend/tests/CMakeLists.txt`).

**e2e** testi `ansekai_test` adında bir veritabanı oluşturur ve siler, gerçek `ansekai`'yi, sahte bir Google'ı, sahte bir mail sunucusunu ve başka sahte servisleri başlatır ve gerçek istemcileri oynatır. Sadece bir kısmını çalıştırabilirsin (`backend/tests/e2e/__main__.py`):

```sh
python3 backend/tests/e2e backend/build/ansekai            # hepsi
python3 backend/tests/e2e backend/build/ansekai rooms      # adıyla tek bir suite
python3 backend/tests/e2e backend/build/ansekai group:rooms       # kendi başına çalışan gruplardan biri, adları backend/tests/e2e/groups.py içinde
E2E_ONLY=test_x python3 backend/tests/e2e backend/build/ansekai   # tek bir test
E2E_SLOT=1 python3 backend/tests/e2e backend/build/ansekai        # başka bir koşunun yanında ikincisi, kendi portları ve veritabanlarıyla
```

`fuzz` ve `soak` yalnızca adlarını yazarsan çalışır. WebTransport testleri Python kütüphanesi `aioquic`'i ister, o olmadan atlanır. Native SDK, `SDKs/native/build/ansekai_smoke` derlenmişse oynatılır.

### Robot sürümü: sanitizer'lar ve fuzzer'lar

`.github/scripts/backend-ci.sh` bir Debian 13 konteynerinin içinde çalışır (sunucunun ihtiyaç duyduğu OpenSSL 3.5 onda var) ve dört kipi vardır: `e2e`, `tsan` (ThreadSanitizer: bir veri yarışı koşuyu düşürür), `asan` (Address ve Undefined Behavior sanitizer'ları: kötü bir bellek erişimi, sızıntı ya da tanımsız davranış koşuyu düşürür) ve `fuzz` (fuzzer'ları derler ve `FUZZ_SECONDS` süresince çalıştırır). İlk üçünün testleri, her birinde grupların bir kısmı olan üç işte yan yana koşar. Fuzzer'lar `-DANSEKAI_FUZZ=ON` ile derlenir ve adları `http_request_fuzz`, `websocket_fuzz`, `wire_fuzz`, `physics_fuzz`, `luau_fuzz`, `world_fuzz` ve `picture_fuzz`.

### Deploy testi

`deploy/test/run.sh` systemd'li iki Debian 13 konteyneri yapar (bir main ve bir node) ve sıfırdan bir kurulumu, odalarını bekleyen bir güncellemeyi, geri dönen bozuk bir sürümü, bir yeniden başlatmayı ve bir rollout'u oynatır. Docker ve internet ister. Sunucu ve panel yerine taklitler kullanılır; geri kalan her şey gerçek `release.sh`, `ship.sh` ve `install.sh`'tir.

## 4. SDK'lar

### Native

```sh
cd SDKs/native
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

CMake 3.24 ya da yenisi ve bir C++20 derleyicisi. Mbed TLS, mlkem-native, ngtcp2, nghttp3, picotls ve nlohmann/json "kendiliğinden gelir" (indirilir). Sonuç: `libansekai.so` (ya da `.dylib`, `ansekai.dll`). `-DANSEKAI_SHARED=OFF` statik kütüphane yapar. Windows, macOS, Android ve iOS için platform komutları `SDKs/native/README.md` içinde. Örnekler (`ANSEKAI_EXAMPLES`, varsayılan açık) küçük programlardır; `tests/timeline.c` `ansekai_timeline`, `tests/storage.cpp` `ansekai_storage` olur. Büyük test, gerçek bir sunucuyu başlatıp derlenmiş programları çalıştıran sunucunun e2e'sidir (`backend/tests/e2e/native.py`).

### Web

```sh
cd SDKs/web
npm install
npm run build        # TypeScript'i tsc ile dist/ içine derler
npm test             # tsc, sonra node --test "test/*.test.mjs"; sunucu gerekmez
```

`ANSEKAI_URL` ve `ANSEKAI_KEY` gerçek bir sunucuya karşı bir çalıştırma ekler. Örnekler: `npm run example`, `npm run isles`, `npm run fps`.

### Godot

```sh
cd SDKs/godot
cmake -S . -B build/template_debug -G Ninja -DCMAKE_BUILD_TYPE=Release -DGODOTCPP_TARGET=template_debug
cmake --build build/template_debug
```

(README `template_debug` ve `template_release` için `$target` üzerinde döner; Mac'te `./build-macos.sh` kullan.) godot-cpp ve native SDK kendiliğinden gelir: repo `SDKs/godot` içinde duruyorsa yanında, `ANSEKAI_NATIVE_DIR`'den ya da GitHub'dan. Godot 4.5 ya da yenisi gerekir.

### Unity

Çekirdek, gerçek bir sunucuya karşı ve Ansekai-Native'den derlenmiş bir native kütüphaneyle .NET 8 ile test edilir:

```sh
cmake -S ../native -B ../native/build -DCMAKE_BUILD_TYPE=Release && cmake --build ../native/build
ANSEKAI_LIB=$PWD/../native/build/libansekai.so dotnet test Tests~/Core.Tests
```

`SDKs/unity` içinden çalıştır. Paketin her dosyasının bir `.meta` dosyası olmalı: bir dosya ekledikten sonra `python3 tools~/make-meta.py` çalıştır.

### CLI

```sh
cd SDKs/cli
npm test             # node --test "test/*.test.mjs"
```

## 5. Diğer projeler

| Proje | Komutlar | Kaynak |
| --- | --- | --- |
| Docs | `cd Docs; cp .env.example .env; npm install; npm run dev` (port 3001, `PORT=8080 npm run dev` değiştirir) | `Docs/README.md` |
| Inkpop | Klasörü Godot 4.7'de aç ve çalıştır. `addons/ansekai` platformunun eklenti kütüphanesini içermeli (Ansekai-Godot sürümünden kopyala). Sunucu kodu: `export ANSEKAI_DEPLOY_KEY=ansekai_dk_...; npx ansekai push --publish` | `Inkpop/README.md` |
| Sasayaki | `python -m venv .venv && . .venv/bin/activate`, `pip install torch ...`, `pip install -r requirements.txt`, sonra `collect.py`, `tokenizer.py`, `prepare.py`, `train.py --tokens 1e9 --compile`, `evaluate.py`, `sample.py`, `export.py`. Kısa bir `--tokens 5e7` koşusu makinenin hızını söyler | `Sasayaki/README.md` |
| Frontend testleri | `cd frontend; npm test` (Kumi, planların metinleri, admin tarafı), `npm run lint` | `frontend/package.json` |

## 6. Gerçek bir sunucuya koy

`deploy/README.md`'den, Ansekai, Tsunagi, Kura ve Docs'u yan yana içeren bir klasörden:

```sh
Ansekai/deploy/push.sh root@203.0.113.10 --domain play.example.com --email you@example.com --docs docs.example.com --region Europe
```

Kodu SSH ile kopyalar ve `install.sh` çalıştırır. Debian 13 ya da Ubuntu 26.04, derleme için 4 çekirdek ve 8 GB bellek ve sunucuya işaret eden bir alan adı ister. Güncellemek için aynı komutu yeniden çalıştır. İlk çalıştırma uzundur çünkü üç kütüphane, sunucu ve paneli derler.

## Sık sorunlar

| Belirti | Olası neden (dokümanlardan) |
| --- | --- |
| Kurulum sayfası açılmıyor | `ANSEKAI_FRONTEND_SECRET` boş ya da iki yerde farklı, ya da `next dev`'i doğrudan başlattın |
| Kurulum "Bu kurulum kodu bu sunucunun kodu değil" diyerek reddediyor | `ANSEKAI_SETUP_TOKEN` ayarlı: kodu `install.sh` yazdı, `/etc/ansekai/ansekai.env` içinde duruyor |
| Admin tarafı yalnız "Önce ikinci adımı kur" diyor | Adminin henüz doğrulayıcı uygulaması yok: o sayfada kur, yerel sunucuda ise `backend/.env` içine `ANSEKAI_ADMIN_SECOND_STEP=false` yaz |
| Admin tarafı maille gelen bir kod istiyor ama gelmiyor | Sunucunun günlüğüne bak, ya da bir kod istedikten sonra `./backend/build/ansekai --admin-code` çalıştır |
| Sunucu başlarken "isn't in the table of src/site/critical.cpp" ile bitiyor | `/api/admin/` altındaki yeni bir POST route'unun `kTable`'da satırı yok: kritik olup olmadığına karar ver ve ekle |
| Sunucu logunda `no secret key in ...` | Anahtar dosyası yok ve klasör yapmaya izin vermiyor: `ANSEKAI_SECRET_KEY_FILE` değerini sana ait bir dosyaya ayarla. Başka sunucudan kopyalanan veritabanının kilitli sırları, o sunucunun anahtar dosyasını kullanana kadar boş kalır |
| Bir node'da her şey 404 veriyor | Bilerek böyle: node'da sayfa yok, sadece oyun API'si var |
| e2e testi başlangıçta düşüyor | PostgreSQL `postgres` kullanıcısına güvenmeli ve ScyllaDB 9142'de çalışmalı |
| CMake Tsunagi ya da Kura'yı bulamıyor | Onları Ansekai'nin yanına koy ya da `TSUNAGI_DIR` ve `KURA_DIR` ayarla |
| Kurulumda 80/443 portları dolu | `install.sh` derlemeden önce durur ve hangi programın tuttuğunu söyler (`--take-ports` nginx, Apache ya da lighttpd'yi durdurur) |

## Sırada

[07-how-to-read-the-code-without-AI.md](07-how-to-read-the-code-without-AI.md)
