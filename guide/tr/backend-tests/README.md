# backend-tests: Ansekai backend testleri

## Bu modül nedir

`Ansekai/backend/tests`, backend'in test klasörüdür. Backend, `ansekai` adlı sunucu programıdır (oyun backend'i: hesaplar, oyunlar, odalar, dosyalar, faturalama ve fazlası). Bu klasörde üç çeşit test var. Her çeşit başka bir soruya cevap verir.

1. **Birim testleri** (C++, `CMakeLists.txt`'in yanındaki 21 program). Birim testi tek bir fonksiyonu ya da sınıfı çağırır ve sonucu kontrol eder. Sunucu, veritabanı, ağ yoktur. Örnek: `auth_test.cpp` içindeki `passwords_verify()` bir parolayı hash'ler, doğru parolanın doğrulandığını, yanlışın doğrulanmadığını kontrol eder.
2. **Uçtan uca testler, "e2e"** (Python, `e2e/` içinde). Çalıştırıcı `e2e/__main__.py` gerçek `ansekai` programını gerçek bir PostgreSQL veritabanıyla (ağ kullanımı için bir ScyllaDB konteyneriyle) başlatır, sahte dış servisleri (sahte Google, sahte Paddle, sahte itch.io, sahte mail sunucusu, sahte Amazon SES, sahte Discord/Telegram, sahte GitHub/mağaza/AWS) açar, sonra sunucuyla gerçek bir istemci gibi HTTP, WebSocket, TCP, UDP ve QUIC üzerinden konuşur. Küçük Node betikleri (`*.mjs`) Web SDK'yı oynar. Bir kontrol başarısız olursa çalışma `FAILED in <test>: <ad>` yazar ve 1 koduyla çıkar.
3. **Fuzzer'lar** (libFuzzer ile C++, `fuzz/` içinde). Fuzzer, bir ayrıştırıcıya, resim okuyucusuna ya da Luau sandbox'ına rastgele bayt verir; çökme, sızıntı ya da kural ihlali olmadığını kontrol eder. Sadece clang ve `ANSEKAI_FUZZ=ON` ile derlenir.

Bir de küçük bastırma dosyaları var (`lsan.supp`, `tsan.supp`, `ubsan.supp`). Sanitizer'lara hangi bilinen üçüncü taraf bulgularını yok sayacaklarını söyler. `ubsan-no-descriptors.supp` ise yalnızca descriptor'ları bilerek tüketen `test_file_limit` sunucusu içindir.

Bu modülde geçen kelimeler (etrafta aramayasın diye kısaca):

- **Ansekai**: oyun backend'i (`ansekai` sunucu programı, kaynağı `Ansekai/backend`).
- **Tsunagi**: Ansekai'nin üzerine kurulduğu io_uring ağ motoru.
- **Kura**: nesne deposu (storage modülünün arkasındaki dosyalar).
- **Kumi**: panelin Luau'ya çevirdiği görsel betikleme. Luau, sunucunun sandbox içinde çalıştırdığı küçük bir betik dilidir.
- **main** ve **node**: main, bir filonun ilk sunucusudur; node, main'e katılan başka bir sunucudur. **home**, bir oyunun yaşadığı sunucudur.
- **room (oda)**: oyuncular arasında canlı bir maç. **plugin**: oyunun sunucuda çalışan Luau kodu. **loop**: zamanlayıcıyla çalışan Luau kodu.
- **module (modül)**: oyunun açılıp kapanabilen bir özelliği (auth, data, content, storage, rooms, ...). **link**: bir oyun istemcisinin doğrudan şifreli TCP ya da UDP bağlantısı; **Self packet**: link üzerinde kullanılan mühürlü paket biçimi.
- **world**: panelden yüklenen bir fizik sahnesi. **sync**: nesnelerin isteğe bağlı eşitlenmesi (AnsekaiSync).
- **panel**: geliştiricilerin oyunlarını yönettiği web sitesi. **Paddle**: ödeme sağlayıcısı (testler sahtesini kullanır).

## Sistemde nerede durur

Üründe hiçbir şey bu klasörü çağırmaz. Sadece ürünü çağırır.

```
geliştirici / CI                     (testleri kim çağırır)
  |  ctest                           -> 23 birim programı + "e2e" testi
  |  python3 tests/e2e <program>     -> e2e çalıştırıcı (CI bunu doğrudan çalıştırır)
  |  .github/scripts/backend-ci.sh   -> modlar e2e, tsan, asan, fuzz
  v
backend/tests
  |-- birim testleri -- ansekai_core (sunucu kodunun kütüphanesi) ile bağlanır, fonksiyonlarını çağırır
  |-- e2e çalıştırıcı - gerçek `ansekai` programını ve node'ları başlatır, sonra onlarla konuşur
  |      |-- sahteler: Google, Paddle, itch.io, SMTP, Amazon SES, Discord/Telegram alıcısı, operations sahteleri
  |      |-- PostgreSQL ve ScyllaDB önünde FaultProxy (bağlantıyı kesebilir)
  |      |-- gerçek PostgreSQL (psql, createdb, dropdb) ve ScyllaDB (docker içinde cqlsh)
  |      '-- yardımcılar: ansekai_smoke (native SDK derlemesi), Node betikleri (Web SDK), aioquic (WebTransport)
  '-- fuzzer'lar ---- ansekai_core ve libFuzzer ile bağlanır
```

Neyi çağırır: `ansekai` programını ve `ansekai_core`'u; Web SDK'yı (`SDKs/web`), native SDK C programlarını, `native.py`'nin çalıştırdığı Godot ve Unity kontrollerini; yerel araçları (`psql`, `createdb`, `dropdb`, `openssl`, `docker exec ... cqlsh`, `tc`, `prlimit`, `gdb`).

## Dosyalar ve nerede anlatıldıkları

Her satır, o dosyanın her fonksiyonunu anlatan part dosyasına bağlanır. Part dosyaları bu klasördedir.

| Dosya | Ne içerir | Part |
|---|---|---|
| `CMakeLists.txt` | birim testlerini ve e2e testini CTest'e kaydeder | [part 1](part-1.md#ansekaibackendtestscmakeliststxt--birim-testlerini-ve-e2e-testini-cteste-kaydeder) |
| `auth_test.cpp` | parolalar, token'lar, e-postalar, cookie'ler ve env dosyası için birim testleri | [part 1](part-1.md#ansekaibackendtestsauth_testcpp--parolalar-tokenlar-e-postalar-cookieler-ve-env-dosyası-için-birim-testleri) |
| `plans_test.cpp` | bellekteki planların birim testleri: sıra, adlar, limitlerin aralıkları | [part 1](part-1.md#ansekaibackendtestsplans_testcpp-ve-plan_store_testcpp--planların-testleri) |
| `plan_store_test.cpp` | plan tablosunun gerçek bir veritabanındaki değişiklikleri, `e2e/plans.py` çalıştırır | [part 1](part-1.md#ansekaibackendtestsplans_testcpp-ve-plan_store_testcpp--planların-testleri) |
| `office_log_test.cpp` | değişiklik kaydı, kendi veritabanında adım adım; yazarlar, kesintiler ve durmalarla, `e2e/office_log.py` çalıştırır | [part 7](part-7.md#ansekaibackendtestse2eoffice_logpy--değişiklik-kaydı-ve-bir-bağlantının-etiketi) |
| `billing_test.cpp` | faturalamanın para kuralları için birim testleri | [part 1](part-1.md#ansekaibackendtestsbilling_testcpp--faturalamanın-para-kuralları-için-birim-testleri) |
| `office_test.cpp` | main'in hangi makine olduğu ve hangi ödemenin hangi ücret olduğu için birim testleri | [backend-office](../backend-office/README.md) |
| `prices_test.cpp` | planların fiyatlarının birim testleri: defter, bir kodun kimin olduğu, env dosyasındaki liste | [part 1](part-1.md#ansekaibackendtestsprices_testcpp--planların-fiyatlarının-birim-testleri) |
| `e2e/__main__.py` | e2e çalıştırıcı: plan, ad seçimi, ortam, sunucu başlatma ve durdurma | [part 1](part-1.md#ansekaibackendtestse2e__main__py--e2e-çalıştırıcı-plan-ad-seçimi-ortam-sunucu-başlatma-ve-durdurma) |
| `e2e/groups.py` | GitHub'da hangi testlerin birlikte koştuğu ve hiçbirinin unutulmadığının denetimi | [part 1](part-1.md#groupspy) |
| `e2e/accounts.py` | panel hesaplarının e2e testleri: kayıt, mailler, kodlar, CORS, SQL enjeksiyonu, Google, sıralama, profil | [part 1](part-1.md#ansekaibackendtestse2eaccountspy--panel-hesaplarının-e2e-testleri-kayıt-mailler-kodlar-cors-sql-enjeksiyonu-google-sıralama-profil) |
| `e2e/alerts.py` | /api/health, uyarı kanalları (Discord, Telegram, e-posta), node bekçisi (watchdog) ve Telegram bağlama için e2e testleri | [part 1](part-1.md#ansekaibackendtestse2ealertspy--apihealth-uyarı-kanalları-discord-telegram-e-posta-node-bekçisi-watchdog-ve-telegram-bağlama-için-e2e-testleri) |
| `e2e/billing.py` | sahte bir Paddle ile ödenen planların e2e testleri: ödeme (checkout), webhook, iptal, aşım tahsilatları, bakiye, denemeler (trial), fiyatlar | [part 1](part-1.md#ansekaibackendtestse2ebillingpy--sahte-bir-paddle-ile-ödenen-planların-e2e-testleri-ödeme-checkout-webhook-iptal-aşım-tahsilatları-bakiye-denemeler-trial-fiyatlar) |
| `e2e/clients.py` | test istemcileri: mühürlü TCP ve UDP linkleri, WebSocket istemcisi, ML-KEM yardımcısı, limit yardımcıları | [part 1](part-1.md#ansekaibackendtestse2eclientspy--test-istemcileri-mühürlü-tcp-ve-udp-linkleri-websocket-istemcisi-ml-kem-yardımcısı-limit-yardımcıları) |
| `e2e/harness.py` | her e2e dosyasının ortak tabanı | [part 2](part-2.md#ansekaibackendtestse2eharnesspy--her-e2e-dosyasının-ortak-tabanı) |
| `e2e/connections.py` | TLS, TCP/UDP linkleri, limitler, exclusive bağlantılar | [part 2](part-2.md#ansekaibackendtestse2econnectionspy--tls-tcpudp-linkleri-limitler-exclusive-bağlantılar) |
| `e2e/content.py` | yerelleştirme metinleri ve uzaktan config | [part 2](part-2.md#ansekaibackendtestse2econtentpy--yerelleştirme-metinleri-ve-uzaktan-config) |
| `e2e/faultproxy.py` | bir hattı bozabilen TCP proxy'si | [part 2](part-2.md#ansekaibackendtestse2efaultproxypy--bir-hattı-bozabilen-tcp-proxysi) |
| `e2e/faults.py` | sunucu çalışırken veritabanları, disk, descriptor'lar ve süreçler arızalanır | [part 2](part-2.md#ansekaibackendtestse2efaultspy--sunucu-çalışırken-veritabanları-disk-descriptorlar-ve-süreçler-arızalanır) |
| `e2e/fuzz.py` | rastgele düşmanca istekler | [part 2](part-2.md#ansekaibackendtestse2efuzzpy--rastgele-düşmanca-istekler) |
| `e2e/game_mail.py` | oyunların mail hesapları, oyuncuların kodları, şablonlar, QR kodlar ve resimler, tercihler ve kuyruk | [part 2](part-2.md#ansekaibackendtestse2egame_mailpy-oyunların-oyuncularına-mailleri) |
| `e2e/mailserver.py` | bir müşterinin olabilecek her kötü alışkanlığı taşıyan mail sunucusu | [part 2](part-2.md#ansekaibackendtestse2emailserverpy-kötü-alışkanlıkları-olan-bir-mail-sunucusu) |
| `e2e/ready_mail.py` | oyunların mailleri için bizim adreslerimiz: kontrol, adlar, testçiler, sınırlar, Amazon ile dertler, node'lar | [part 2](part-2.md#ansekaibackendtestse2eready_mailpy-bizim-adreslerimizden-giden-mailler) |
| `e2e/amazon.py` | testlerin Amazon SES'i, tenant'ları ve kuyruğuyla | [part 2](part-2.md#ansekaibackendtestse2eamazonpy-testlerin-amazon-sesi) |
| `e2e/games.py` | oyunlar, modüller, oyuncular, SDK erişimi | [part 2](part-2.md#ansekaibackendtestse2egamespy--oyunlar-modüller-oyuncular-sdk-erişimi) |
| `e2e/jams.py` | game jam'ler: kodlar, yerler, limitler ve bitişleri, kodla kayıt, hediyeler, node'lar | [part 7](part-7.md#ansekaibackendtestse2ejamspy--game-jamler) |
| `e2e/plans.py` | adminin planları: Planlar sayfası, Paddle kodları, checkout'lar, içe alma, main'de ve node'larda limitleri, herkes sınırsız | [part 7](part-7.md#ansekaibackendtestse2eplanspy--adminin-planları) |
| `e2e/kumi.mjs` | panelin Kumi derleyicisine Node köprüsü | [part 2](part-2.md#ansekaibackendtestse2ekumimjs--panelin-kumi-derleyicisine-node-köprüsü) |
| `e2e/office_log.py` | değişiklik kaydı: geri alma, geri gelmemesi gerekenler, eski bir sürüm, dolu disk, yedek; bir de hesabın nereden geldiği | [part 7](part-7.md#ansekaibackendtestse2eoffice_logpy--değişiklik-kaydı-ve-bir-bağlantının-etiketi) |
| `e2e/kumi.py` | kaydedilen, yayınlanan ve çalıştırılan Kumi grafikleri | [part 2](part-2.md#ansekaibackendtestse2ekumipy--kaydedilen-yayınlanan-ve-çalıştırılan-kumi-grafikleri) |
| `e2e/latency.py` | yavaş ağda uzak node'lardaki odalar ve node arızaları | [part 3](part-3.md#ansekaibackendtestse2elatencypy--yavaş-ağda-uzak-nodelardaki-odalar-ve-node-arızaları) |
| `e2e/load.py` | oda yük testi sürücüsü | [part 3](part-3.md#ansekaibackendtestse2eloadpy--oda-yük-testi-sürücüsü) |
| `e2e/load_room.mjs` | `load.py` için tek bir bot süreci | [part 3](part-3.md#ansekaibackendtestse2eload_roommjs--loadpy-için-tek-bir-bot-süreci) |
| `e2e/members.py` | testin oynadığı bir üye: yanlış cevaplar, okumama, yanlış gossip, ağdan çıkarılma | [part 4](part-4.md#ansekaibackendtestse2ememberspy--bozuk-ya-da-yanlış-ellerdeki-bir-üye) |
| `e2e/metrics.py` | grafikler ve Prometheus `/metrics` | [part 3](part-3.md#ansekaibackendtestse2emetricspy--grafikler-ve-prometheus-metrics) |
| `e2e/native.py` | native SDK, Godot ve Unity uçtan uca testleri | [part 3](part-3.md#ansekaibackendtestse2enativepy--native-sdk-godot-ve-unity-uçtan-uca-testleri) |
| `e2e/network.py` | üyeler, gossip, sunucular arası odalar, kotalar, hold'lar, sürümler, rollout'lar | [part 4](part-4.md#ansekaibackendtestse2enetworkpy--üyeler-gossip-sunucular-arası-odalar-kotalar-holdlar-sürümler-rolloutlar) |
| `e2e/way_back.py` | kilitli kopyalardaki oyuncu dosyaları, ve tek bir sunucu olan iki makine | [part 4](part-4.md#ansekaibackendtestse2eway_backpy--bir-sunucunun-başka-bir-makinede-geri-gelmesi-için-gerekenler) |
| `e2e/new_games.py` | hangi sunucuların yeni oyun kabul ettiği ve biri kapatılırken oluşturulan bir oyun | [part 4](part-4.md#ansekaibackendtestse2enew_gamespy--hangi-sunucular-yeni-oyun-kabul-eder) |
| `e2e/office.py` | kopyadan geri gelen bir main ve uyanan eskisi | [part 4](part-4.md#ansekaibackendtestse2eofficepy--kopyadan-geri-gelen-bir-main) |
| `e2e/oauth.py` | OAuth 2.1 ve MCP sunucusu | [part 4](part-4.md#ansekaibackendtestse2eoauthpy--oauth-21-ve-mcp-sunucusu) |
| `e2e/operations.py` | sahte bir dış dünyayla yönetici Operations sayfası | [part 4](part-4.md#ansekaibackendtestse2eoperationspy--sahte-bir-dış-dünyayla-yönetici-operations-sayfası) |
| `e2e/players.py` | token'lar, misafirler, Google, misafir temizliği, oyuncu listesi ve eylemleri, Player Data | [part 4](part-4.md#ansekaibackendtestse2eplayerspy--tokenlar-misafirler-google-misafir-temizliği-oyuncu-listesi-ve-eylemleri-player-data) |
| `e2e/realtime.py` | Realtime Database ve ittiği değişiklikler | [part 5](part-5.md#ansekaibackendtestse2erealtimepy--realtime-database-ve-ittiği-değişiklikler) |
| `e2e/rooms.py` | odalar, şablonlar, eşleştirme, gecikme telafisi, durum biçimleri, WebTransport | [part 5](part-5.md#ansekaibackendtestse2eroomspy--odalar-şablonlar-eşleştirme-gecikme-telafisi-durum-biçimleri-webtransport) |
| `e2e/sdk_cubes.mjs` | iki Web SDK oyuncusu Cube Party oynar | [part 5](part-5.md#ansekaibackendtestse2esdk_cubesmjs--iki-web-sdk-oyuncusu-cube-party-oynar) |
| `e2e/sdk_files.mjs` | depolama yolunda Web SDK dosya aktarımı | [part 5](part-5.md#ansekaibackendtestse2esdk_filesmjs--depolama-yolunda-web-sdk-dosya-aktarımı) |
| `e2e/sdk_fps.mjs` | iki oyuncu FPS örneğini oynar | [part 5](part-5.md#ansekaibackendtestse2esdk_fpsmjs--iki-oyuncu-fps-örneğini-oynar) |
| `e2e/sdk_room.mjs` | bir odanın içinde Web SDK, gördüğünü yazdırır | [part 5](part-5.md#ansekaibackendtestse2esdk_roommjs--bir-odanın-içinde-web-sdk-gördüğünü-yazdırır) |
| `e2e/sdk_sync.mjs` | Web SDK'nın senkronize nesneleri | [part 5](part-5.md#ansekaibackendtestse2esdk_syncmjs--web-sdknın-senkronize-nesneleri) |
| `e2e/admin_gate.py` | admin tarafının kapısı: açmak, kritik işlerin kodları, tablo, her tür posta | [part 5](part-5.md#ansekaibackendtestse2eadmin_gatepy--admin-tarafının-kapısı) |
| `e2e/security.py` | ikinci faktör, hız sınırları ve yavaş istemci savunmaları | [part 5](part-5.md#ansekaibackendtestse2esecuritypy--ikinci-faktör-hız-sınırları-ve-yavaş-istemci-savunmaları) |
| `e2e/server_code.py` | plugin, loop, fizik, düşmanca kod, plugin ayarları, deploy key ve CLI testleri | [part 6](part-6.md#ansekaibackendtestse2eserver_codepy--plugin-loop-fizik-düşmanca-kod-plugin-ayarları-deploy-key-ve-cli-testleri) |
| `e2e/storage.py` | dosyalar (storage modülü) ve cache testleri | [part 6](part-6.md#ansekaibackendtestse2estoragepy--dosyalar-storage-modülü-ve-cache-testleri) |
| `e2e/soak.py` | sızıntı izlemeli, saatlerce süren sabit karışık trafik | [part 6](part-6.md#ansekaibackendtestse2esoakpy--sızıntı-izlemeli-saatlerce-süren-sabit-karışık-trafik) |
| `e2e/stress.py` | kalıcı bağlantılarda 64 istemci, hiçbir istek asılı kalmamalı | [part 6](part-6.md#ansekaibackendtestse2estresspy--kalıcı-bağlantılarda-64-istemci-hiçbir-istek-asılı-kalmamalı) |
| `e2e/sync.py` | senkronize nesnelerin testleri (hareketler, hile, sunucu sahipli nesneler, ilgi alanı, SDK) | [part 7](part-7.md#ansekaibackendtestse2esyncpy--senkronize-nesnelerin-testleri-hareketler-hile-sunucu-sahipli-nesneler-ilgi-alanı-sdk) |
| `e2e/usage.py` | kullanım sayıları ve depolama duvarı | [part 7](part-7.md#ansekaibackendtestse2eusagepy--kullanım-sayıları-ve-depolama-duvarı) |
| `e2e/shares.py` | ScyllaDB olmadan birçok sunucudaki kullanım | [part 7](part-7.md#ansekaibackendtestse2esharespy--scylladb-olmadan-birçok-sunucudaki-kullanım) |
| `e2e/website.py` | site: kurulum, yönetici tarafı, landing sahneleri, dokümanlar, durum, ön kayıt, sayılar | [part 7](part-7.md#ansekaibackendtestse2ewebsitepy--site-kurulum-yönetici-tarafı-dokümanlar-durum-ön-kayıt-sayılar) |
| `e2e/wire.py` | odaların ikili biçimi ve QUIC varint'leri, bir istemcinin yazdığı gibi | [part 7](part-7.md#ansekaibackendtestse2ewirepy--odaların-ikili-biçimi-ve-quic-varintleri-bir-istemcinin-yazdığı-gibi) |
| `e2e/worlds.py` | world dosyaları, yüklemeler, sürümler ve world'lü odalar | [part 7](part-7.md#ansekaibackendtestse2eworldspy--world-dosyaları-yüklemeler-sürümler-ve-worldlü-odalar) |
| `fuzz/CMakeLists.txt` | fuzzer'lar nasıl derlenir | [part 7](part-7.md#ansekaibackendtestsfuzzcmakeliststxt--fuzzerlar-nasıl-derlenir) |
| `fuzz/check.hpp` | `FUZZ_CHECK` makrosu | [part 7](part-7.md#ansekaibackendtestsfuzzcheckhpp--fuzz_check-makrosu) |
| `fuzz/http_request_fuzz.cpp` | HTTP istek ayrıştırıcısını fuzz eder | [part 7](part-7.md#ansekaibackendtestsfuzzhttp_request_fuzzcpp--http-istek-ayrıştırıcısını-fuzz-eder) |
| `fuzz/luau_fuzz.cpp` | Luau kum havuzunu herhangi bir kodla fuzz eder | [part 7](part-7.md#ansekaibackendtestsfuzzluau_fuzzcpp--luau-kum-havuzunu-herhangi-bir-kodla-fuzz-eder) |
| `fuzz/machine.hpp` | kod fuzzer'larının ortak döngü çalıştırıcısı | [part 7](part-7.md#ansekaibackendtestsfuzzmachinehpp--kod-fuzzerlarının-ortak-döngü-çalıştırıcısı) |
| `fuzz/physics_fuzz.cpp` | oyun kodunun fizik API'sini fuzz eder | [part 7](part-7.md#ansekaibackendtestsfuzzphysics_fuzzcpp--oyun-kodunun-fizik-apisini-fuzz-eder) |
| `fuzz/picture_fuzz.cpp` | maillerin resimlerini fuzz eder | [part 7](part-7.md#ansekaibackendtestsfuzzpicture_fuzzcpp--maillerin-resimlerini-fuzz-eder) |
| `fuzz/websocket_fuzz.cpp` | WebSocket çerçeve okuyucusunu fuzz eder | [part 7](part-7.md#ansekaibackendtestsfuzzwebsocket_fuzzcpp--websocket-çerçeve-okuyucusunu-fuzz-eder) |
| `fuzz/wire_fuzz.cpp` | oda ikili biçimi okuyucusunu ve yazıcısını fuzz eder | [part 7](part-7.md#ansekaibackendtestsfuzzwire_fuzzcpp--oda-ikili-biçimi-okuyucusunu-ve-yazıcısını-fuzz-eder) |
| `fuzz/world_fuzz.cpp` | world dosyası okuyucusunu fuzz eder | [part 7](part-7.md#ansekaibackendtestsfuzzworld_fuzzcpp--world-dosyası-okuyucusunu-fuzz-eder) |
| `fuzz/seeds/luau/*.luau` | `luau_fuzz` için başlangıç betikleri | [part 7](part-7.md#ansekaibackendtestsfuzzseedsluauluau--luau_fuzz-için-başlangıç-betikleri) |
| `cache_test.cpp` | önbellek küçülünce ne gider | [part 8](part-8.md#ansekaibackendtestscache_testcpp--önbellek-küçülünce-ne-gider) |
| `code_test.cpp` | zamanında biten kod, gövdeler ve adımlar | [part 8](part-8.md#ansekaibackendtestscode_testcpp--zamanında-biten-kod-gövdeler-ve-adımlar) |
| `crashes_test.cpp` | sunucunun birlikte öldüğü kod | [part 8](part-8.md#ansekaibackendtestscrashes_testcpp--sunucunun-birlikte-öldüğü-kod) |
| `critical_test.cpp` | kritik admin işlerinin tablosu için birim testleri: hakkında kimsenin karar vermediği bir route ve bir isteğin tırnak içindeki metinleri | [`site`, nasıl test edilir](../../../backend/src/site/ARCHITECTURE.tr.md) |
| `docs_search_test.cpp` | dokümanlarda arama | [part 8](part-8.md#ansekaibackendtestsdocs_search_testcpp-dokümanlarda-arama) |
| `game_mail_test.cpp` | bir oyunun mailine ne girebileceği ve bir bağlantının nereye gidebileceği | [part 8](part-8.md#ansekaibackendtestsgame_mail_testcpp-bir-maile-ne-girebilir-ve-nereye-gidebilir) |
| `http_test.cpp` | HTTP parser, router ve response head | [part 8](part-8.md#ansekaibackendtestshttp_testcpp--http-parser-router-ve-response-head) |
| `limits_test.cpp` | rate limiter ve IP kuralları | [part 8](part-8.md#ansekaibackendtestslimits_testcpp--rate-limiter-ve-ip-kuralları) |
| `link_test.cpp` | TCP ve UDP oturumları ve sınırları | [part 8](part-8.md#ansekaibackendtestslink_testcpp--tcp-ve-udp-oturumları-ve-sınırları) |
| `mail_pictures_test.cpp` | QR kodlar, kesilen resimler, yazı tipleri ve bir adresten gelen resimler | [part 8](part-8.md#ansekaibackendtestsmail_pictures_testcpp-maillerin-qr-kodları-ve-resimleri) |
| `members_test.cpp` | üyeler arasında zamanında biten beklemeler, sertifikalar, başlıklar, açık adresler | [part 8](part-8.md#ansekaibackendtestsmembers_testcpp--üyeler-arasında-zamanında-biten-çağrılar) |
| `realtime_test.cpp` | gerçek zamanlı yollar, erişim kuralları, WebSocket çerçeveleri, Hub | [part 8](part-8.md#ansekaibackendtestsrealtime_testcpp--gerçek-zamanlı-yollar-erişim-kuralları-websocket-çerçeveleri-hub) |
| `rooms_test.cpp` | wire formatı, oda durumu replica'sı, vuruş kontrolü geçmişi | [part 8](part-8.md#ansekaibackendtestsrooms_testcpp--wire-formatı-oda-durumu-replicası-vuruş-kontrolü-geçmişi) |
| `shares_test.cpp` | bir oyunun thread'lerdeki zamanı, derlenmiş kod önbelleği, kimlikler | [part 8](part-8.md#ansekaibackendtestsshares_testcpp--bir-oyunun-sunucudan-aldığı) |
| `thread_pool_test.cpp` | şeritli adil thread pool | [part 8](part-8.md#ansekaibackendteststhread_pool_testcpp--şeritli-adil-thread-pool) |
| `tokens_test.cpp` | oyuncu token'ları (JWT ve PASETO) | [part 8](part-8.md#ansekaibackendteststokens_testcpp--oyuncu-tokenları-jwt-ve-paseto) |
| `lsan.supp`, `tsan.supp`, `ubsan.supp`, `ubsan-no-descriptors.supp` | Sanitizer bastırma listeleri (sızıntı, thread, tanımsız davranış); `backend-ci.sh` okur, sonuncusunu yalnızca `test_file_limit` | (part dosyası yok: çok küçükler, dosyalara bakın; [ARCHITECTURE.tr](../../../backend/tests/ARCHITECTURE.tr.md) içinde özetlenmiştir) |

Her test fonksiyonunun ne kanıtladığını gösteren tek satırlık liste için [ARCHITECTURE.tr.md](../../../backend/tests/ARCHITECTURE.tr.md#test-kataloğu) sonuna bakın.

## Temel kavramlar

- **Tek bir başarısız kontrol tüm e2e çalışmasını durdurur.** `e2e/harness.py` içindeki `check(condition, name)`, `FAILED in <test>: <ad>` yazar ve `sys.exit(1)` çağırır. Bir test, iddiaların listesidir; ilk yanlış iddia her şeyi bitirir. Ayrıntı: [part 2, harness](part-2.md#ansekaibackendtestse2eharnesspy--her-e2e-dosyasının-ortak-tabanı).
- **Planın bir sırası var.** `e2e/__main__.py` içindeki `PLAN`, `Step(suite, test, gives, needs, named)` listesidir. Sıra önemlidir, çünkü sonraki testler önceki testlerin durumunu kullanır. `named=True` adımlar (fuzz, soak, load, latency, stress) sadece adıyla isterseniz çalışır. Bkz. [part 1, çalıştırıcı](part-1.md#ansekaibackendtestse2e__main__py--e2e-çalıştırıcı-plan-ad-seçimi-ortam-sunucu-başlatma-ve-durdurma).
- **İki kimlik.** *Sahip* (panel oturum cookie'si, `/api/game/...` ile konuşur) ve *oyuncu* (`X-Ansekai-Key` başlığındaki oyun anahtarı ve bearer token, `/api/realtime/...`, `/api/rooms/...` ile konuşur).
- **Gerçek servis yok, sahte var.** Google, Paddle, SMTP, Amazon SES, Discord/Telegram, GitHub/npm/mağaza/AWS testlerin içindeki küçük sahte sunuculardır. Gerçek dış dünyaya hiçbir şey çıkmaz.
- **Hata enjeksiyonu.** Sunucu PostgreSQL ve ScyllaDB'ye `FaultProxy` üzerinden bağlanır (modlar `up`, `down`, `hang`); testler veritabanlarını durdurmadan bozabilir. Bkz. [part 2, faultproxy](part-2.md#ansekaibackendtestse2efaultproxypy--bir-hattı-bozabilen-tcp-proxysi).
- **Sanitizer'lar ve fuzzer'lar.** Aynı e2e çalışması CI'da ThreadSanitizer ve AddressSanitizer + UndefinedBehaviorSanitizer ile tekrarlanır. Fuzzer'lar her gece çalışır.

## Yeni gelen için okuma sırası

1. Bu dosya, sonra [ARCHITECTURE.tr.md](../../../backend/tests/ARCHITECTURE.tr.md) (büyük resim).
2. [Part 8](part-8.md): küçük C++ birim testleri (`cache_test`, `code_test`, `crashes_test`, `docs_search_test`, `game_mail_test`, `http_test`, `limits_test`, `link_test`, `mail_pictures_test`, `members_test`, `realtime_test`, `rooms_test`, `shares_test`, `thread_pool_test`, `tokens_test`). Kurulum istemezler, okuması en kolay olanlardır.
3. [Part 1](part-1.md): CMake bağlantısı, `auth_test`, `billing_test`, sonra e2e çalıştırıcı, hesaplar, uyarılar, faturalama ve test istemcileri.
4. [Part 2](part-2.md): `harness.py` (her e2e dosyasının kullandığı alet çantası), connections, content, hata testleri, oyunların mailleri, games, Kumi.
5. [Part 4](part-4.md), [part 5](part-5.md), [part 6](part-6.md), [part 3](part-3.md), [part 7](part-7.md): diğer e2e takımları (network, OAuth/MCP, players, realtime, rooms, security, plugin'ler, storage, soak, stress, native SDK'lar, latency, load, sync, website, worlds). Üzerinde çalıştığınız alana ait olanı okuyun.
6. [Part 7](part-7.md), son bölüm: fuzzer'lar.
