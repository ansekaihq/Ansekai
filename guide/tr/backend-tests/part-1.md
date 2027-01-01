# backend-tests — bölüm 1: CMake bağlantıları, hesapların, planların, fiyatların ve faturalamanın C++ birim testleri, e2e çalıştırıcı, hesaplar, uyarılar, faturalama ve link istemcileri

## Bu bölüm ne anlatır

Ansekai oyun backend'idir (sunucu programı, adı `ansekai`). Tsunagi onun io_uring tabanlı ağ motorudur, Kura nesne deposudur, Kumi görsel/Luau betik sistemidir. "main" bir sunucu filosunun (fleet) ilk sunucusudur, "node" main'e katılan diğer her sunucudur, "module" bir oyunun açılıp kapatılabilen özelliğidir (örneğin `auth` modülü), "link" ise "Self protokolü" ile konuşan bir oyun istemcisi bağlantısıdır (Self protokolü, Ansekai'nin TCP ve UDP üzerinde kullandığı mühürlü paket biçimidir). Bu bölüm, test klasörü `Ansekai/backend/tests` içindeki on bir dosyayı kapsar:

- `CMakeLists.txt`: CMake'e hangi testlerin var olduğunu söyler.
- `auth_test.cpp`, `plans_test.cpp`, `billing_test.cpp` ve `prices_test.cpp`: küçük C++ birim testleri (sunucu yok, veritabanı yok), bir de e2e çalışmasının veritabanında çalışan `plan_store_test.cpp`.
- `e2e/__main__.py`: uçtan uca ("e2e") test takımının çalıştırıcısı. Gerçek sunucuyu başlatır ve Python testlerini sırayla çalıştırır.
- `e2e/accounts.py`, `e2e/alerts.py`, `e2e/billing.py`: panel hesapları, sağlık ve uyarılar, ve para için e2e takımları.
- `e2e/clients.py`: küçük test istemcileri (mühürlü TCP/UDP linkleri, bir WebSocket istemcisi, bir ML-KEM yardımcısı). Bunlar test değildir, diğer takımların kullandığı araçlardır.

"Birim testi" (unit test) tek bir fonksiyonu kontrol eder. "e2e testi" gerçek `ansekai` ikili dosyasını gerçek bir PostgreSQL veritabanına karşı (ağ kullanımı için bir ScyllaDB konteyneri ile birlikte) ve sahte dış servislerle (sahte Google, sahte mail sunucusu, sahte Paddle, sahte Telegram/Discord) başlatır ve gerçek bir istemci gibi HTTP üzerinden konuşur. Bir kontrol başarısız olursa test süreci `FAILED in <test>: <name>` yazar ve 1 koduyla çıkar.

## Baştan sona nasıl çalışır

```
ctest
 |- http_test, auth_test, critical_test, limits_test, tokens_test, realtime_test,
 |  rooms_test, billing_test, prices_test, plans_test, plan_store_test, office_log_test, thread_pool_test, link_test, shares_test, cache_test,
 |  members_test, code_test, game_mail_test, mail_pictures_test, docs_search_test, crashes_test   (her biri tek bir C++ çalıştırılabilir dosyası, düz main())
 '- e2e  =  python3 tests/e2e <ansekai ikili dosyasının yolu> [names...]
        |
        v
   __main__.main()
     1. pick(names)  -> PLAN içinden çalışacak adımlar (artı onların ihtiyaç duyduğu adımlar)
     2. PostgreSQL test veritabanını sil + oluştur, ScyllaDB keyspace'ini sil
     3. sahteleri başlat: Google, Paddle, uyarı alıcısı (Discord/Telegram), operations sahteleri, SMTP
     4. PostgreSQL ve ScyllaDB için FaultProxy başlat (hata testleri bunları sonradan bozar)
     5. tek büyük bir environment dict'i kur (portlar, sırlar, geçici klasörler), gerçek sunucuyu başlat
     6. wait_for_server(), sonra run(steps): her adım bir test_xxx fonksiyonudur, süresi ölçülür
     7. en sonda: node'ları durdur, sunucuyu sonlandır, sahteleri kapat, veritabanını sil
```

Her e2e test fonksiyonu sunucuyla `harness.py` içindeki yardımcılar üzerinden konuşur (bu bölümde değil, ama her yerde kullanılır): `call(method, path, body, cookie=, extra=, base=)` `(status, headers, text)` döndürür; `check(condition, name)` başarısızlıkta çalışmayı durdurur; `new_account(email)` kayıt olur ve oturum cookie'sini döndürür; `create_game`, `main_sql` (main veritabanında `psql` ile SQL çalıştırır), `mail_to` (sahte SMTP sunucusunda bir mail bekler), `sql_count`, `start_node`, `stop_node` ve benzerleri. `call` her zaman "panel başlıklarını" (`PANEL`: `X-Ansekai-Frontend` sırrı ve `X-Ansekai-Client: 127.0.0.1`) gönderir, çünkü sunucu panel isteklerini yalnızca bu sırrı bilen frontend'den kabul eder ve adres başına limitleri için ziyaretçi adresini `X-Ansekai-Client` başlığından alır.

## Dosyalar

### `Ansekai/backend/tests/CMakeLists.txt` — birim testlerini ve e2e testini CTest'e kaydeder

Tek bir küçük dosya. Bir CMake fonksiyonu tanımlar ve onu her birim testi için kullanır, sonra e2e testini ekler.

#### `ansekai_add_test(name source)` (CMake fonksiyonu)
`source` dosyasından bir çalıştırılabilir dosya üretir, onu `ansekai_core` ile (sunucu kodunu tutan kütüphane) bağlar, `-Wall -Wextra` ile derler ve `ctest` çalıştırsın diye `add_test` ile kaydeder. Şunlar için çağrılır: `http_test`, `auth_test`, `critical_test`, `limits_test`, `tokens_test`, `realtime_test`, `rooms_test`, `billing_test`, `prices_test`, `plans_test`, `plan_store_test`, `thread_pool_test`, `link_test`, `shares_test`, `cache_test`, `members_test`, `code_test`, `game_mail_test`, `mail_pictures_test`, `docs_search_test` ve derlemede sanitizer yoksa `crashes_test`. Bu bölümde `auth_test`, `billing_test`, `prices_test`, `plans_test` ve `plan_store_test` vardır.

#### `e2e` testinin kaydı
Python 3 yorumlayıcısını bulur (`find_package(Python3 ... REQUIRED)`; o yoksa yapılandırma (configure) başarısız olur) ve `python3 <tests dir>/e2e $<TARGET_FILE:ansekai>` komutunu çalıştıran `e2e` adlı bir test kaydeder. Python bir klasörü çalıştırırken onun `__main__.py` dosyasını çalıştırır, bu yüzden yalnızca klasör yolu yeterlidir. Generator expression, derlenmiş `ansekai` ikili dosyasının yolunu ilk argüman olarak verir. Zaman aşımı 900 saniyedir (`TIMEOUT 900`). Bir yorum, `postgres` kullanıcısına güvenen (parolasız) yerel bir PostgreSQL gerektiğini söyler.

### `Ansekai/backend/tests/auth_test.cpp` — parolalar, token'lar, e-postalar, cookie'ler ve env dosyası için birim testleri

Düz bir C++ programı, test çerçevesi (framework) yok. Kendi makrosu vardır ve her test fonksiyonunu sırayla çağırıp `ok` yazan bir `main`'i vardır. `ansekai::auth::hash_password`, `verify_password`, `normalize_email`, `random_token`, `sha256_hex`, `ansekai::http::Request` (`cookie` ve `query_value` metotları) ve `ansekai::core::load_env_file` kullanır.

#### `ANSEKAI_CHECK(condition)` (makro)
Koşul yanlışsa stderr'e `file:line: check failed: <text>` yazar ve `std::abort()` çağırır. `assert` release derlemelerinde kaldırıldığı için vardır; bu makro her zaman çalışır. `do { ... } while (false)` sarmalayıcısı onun tek bir ifade gibi davranmasını sağlar. Aynı makro `billing_test.cpp` içine de kopyalanmıştır.

#### `passwords_verify()`
`hash_password("correct horse")` çıktısının `argon2id$` ile başlayan bir dize olduğunu (hash biçimi `argon2id$` ardından parametreler, salt ve hash'tir), düz parolanın hash'in içinde geçmediğini, doğru parolanın doğrulandığını, bir harf farklı bir parolanın ve boş parolanın doğrulanmadığını kanıtlar.

#### `same_password_gets_a_new_salt()`
Aynı parolayı iki kez hash'lemek iki farklı dize vermelidir. Bu, her seferinde rastgele bir salt kullanıldığını kanıtlar (böylece aynı parolaya sahip iki kullanıcının saklanan hash'i aynı olmaz).

#### `broken_hashes_do_not_verify()`
`verify_password`, bozuk saklanmış hash'ler için çökmemeli, false döndürmelidir: boş dize, başka bir algoritma adı (`bcrypt$...`), eksik alanlar (`argon2id$1`) ve doğru görünen ama salt/hash'i geçerli hex olmayan bir dize (`zz`).

#### `tokens_are_unique_hex()`
`random_token(32)` 32 rastgele baytı hex olarak, yani 64 karakter döndürür; iki çağrı birbirinden farklıdır. Ayrıca `sha256_hex("abc")` değerini bilinen SHA-256 test vektörüyle (`ba7816bf...15ad`) karşılaştırır, böylece hash fonksiyonunun gerçek SHA-256 olduğu doğrulanır.

#### `emails_are_normalized()`
`normalize_email` geçerli bir adresi küçük harfe çevirir (`Admin@Example.COM` `admin@example.com` olur) ve kötü adresler için boş dize döndürür: boş, `@` yok, `@` öncesinde hiçbir şey yok, alan adında nokta yok (`a@b`), sonda nokta (`a@b.`), içinde boşluk ve içinde satır başı/yeni satır karakteri (bu sonuncusu önemlidir: mail başlığı enjeksiyonunu (header injection) engeller).

#### `cookies_and_queries_are_read()`
Elle bir `Request` kurar: `theme=dark; ansekai_session=abc; other=1` değerli bir `Cookie` başlığı ve `code=4%2F0A%20b&state=xyz&empty=` sorgu dizesi. `cookie("ansekai_session")` değerinin `abc` olduğunu, olmayan bir cookie'nin boş döndüğünü, `query_value("code")` değerinin URL çözülerek `4/0A b` olduğunu ve olmayan bir sorgu anahtarının boş döndüğünü kanıtlar.

#### `env_file_is_read()`
Geçici bir `ansekai_env_test` dosyası yazar: bir yorum, düz bir `KEY=value`, boşluklu ve tırnaklı bir `KEY = "two words"`, `=` içermeyen bir satır ("broken line") ve süreçte de tanımlı olan bir anahtar. `load_env_file` çağrılır. Kanıtlar: değerler okunur, tırnaklar ve boşluklar atılır, bozuk satırlar atlanır ve süreç ortamında zaten var olan bir değişkenin üzerine yazılmaz (`ANSEKAI_TEST_C` `from process` olarak kalır, yani gerçek ortam `.env` dosyasını yener). Yan etkiler: geçerli klasörde bir dosya oluşturur ve siler, ortam değişkenleri ayarlar.

#### `secrets_lock_and_open()`
`ansekai::auth::encrypt_text` ve `decrypt_text` fonksiyonlarını sınar; bunlar veritabanındaki sırların kilitlenmesinin altındaki AES-256-GCM kısmıdır. Rastgele 64 harflik bir anahtarla: `ticket private key` metninin kilitli hali `ticket` kelimesini içermez; açınca metin geri gelir; aynı metni yeniden kilitlemek farklı bir cevap verir (yeni nonce); başka bir anahtar hiçbir şey açmaz; bir harfi değiştirilmiş kilitli metin hiçbir şey açmaz (etiket tutmaz); kısa bir metin (`abcd`) hiçbir şey açmaz; boş metin boş olarak kilitlenir ve açılır. Veritabanı ve sunucu yok, bu yüzden `site::secrets`'in kendisini sınamaz (onu e2e takımındaki `test_secrets_locked` sınar).

#### `main()`
Sekiz testi sırayla çağırır ve `ok` yazar. Herhangi bir başarısızlık süreci abort eder, böylece ctest bunu bir çökme olarak görür.

### `Ansekai/backend/tests/plans_test.cpp` ve `plan_store_test.cpp` — planların testleri

`plans_test` veritabanı istemez: derlemenin üç planı, kimsenin bilmediği id'ler, adlar, planların sırası, durdurulan ve silinenler (`set_plans` ile), her limitin en azı, en çoğu ve bir adım ötesi, bir de herkes sınırsızken limitlerin değiştiği ama tablonun değişmediği.

`plan_store_test` bütün migration'ları almış bir veritabanının adresini ister, yoksa bunu söyler ve sorunsuz biter. `e2e/plans.py` içindeki `test_plan_store` onu çalışmanın veritabanında çalıştırır. Her değişiklik ve reddettiği her kelime, bir planın silinmesini engelleyen her şey, biri planı verirken silme ve tersi, tek yer varken aynı anda altı yeni plan, geri alınan bir transaction içindeki değişiklik ve bir sunucunun diğerinden aldığı.

### `Ansekai/backend/tests/billing_test.cpp` — faturalamanın para kuralları için birim testleri

`ansekai/billing/money.hpp` içindeki saf aritmetiği test eder (veritabanı yok, Paddle yok). Paddle ödeme sağlayıcısıdır. "Credit" (kredi) bir planın içerdiği kullanımın sent cinsinden değeridir. "Overage" (aşım) bu kredinin üstündeki kullanımdır ve sonradan aboneye faturalanır. Yukarıdakiyle aynı `ANSEKAI_CHECK` makrosu vardır. Test edilen fonksiyonlar: `owed_for_month`, `plan_of_month`, `month_range`, `pay_oldest_first`, `charge_outcome` ve `Outcome` enum'u.

#### `ANSEKAI_CHECK(condition)` (makro)
`auth_test.cpp` içindekiyle aynıdır.

#### `owed_months()`
`owed_for_month` argümanları: kullanılan sent, dahil olan (kredi) sent, limit sent, zaten tahsil edilmiş sent. Kanıtlar: kredi içindeki kullanım 0 borç doğurur; kredinin üstündeki kullanım farkı borç doğurur (2500'e karşı 2000 için 500); asla limitten fazla olmaz (9000'e karşı kredi 2000 ve limit 1000 için 1000); önceden tahsil edilen düşülür (500 - 300 = 200); borçtan büyük bir tahsilat 0 verir, asla negatif vermez; ve 0 limit (ayarlanmamış) plan üstünde hiçbir şeyin borç olmadığı anlamına gelir.

#### `plans_of_months()`
`plan_of_month(hesabın o ayda sahip olduğu planlar, şimdiki plan)` kredisi sayılacak planı seçer. Kanıtlar: `live` ile başlayıp `solo`ya geçen bir ay `live` kalır; `solo` sonra `studio` `studio` verir; listedeki tek plan "şimdiki"nden üstün gelir; `unlimited`, `solo`yu yener; boş bir geçmiş şimdiki planı verir; ve gerçek bir plan olmayan bir ad (`nonsense`) yok sayılır, şimdiki plan kullanılır. (Kural: en çok krediye sahip plan kazanır.)

#### `plans_with_the_same_credit()`
`set_plans` ile belleğe üç plan daha koyar. Kanıtlar: Solo kadar kredisi olan ücretli bir plan Solo gibi faturalanmaz; kredisi aynı olan ikisinden daha çok çalıştırması olan, sonra daha pahalı olan sayılır, hangi sırayla gelirse gelsin; silinmiş bir plan yine sayılır.

#### `ranges()`
`month_range("2026-12")` `("2026-12-01T00:00:00Z", "2027-01-01T00:00:00Z")` çiftini verir: Aralık bir sonraki yıla taşar. Şubat 2026 bitiş olarak 1 Mart'ı verir. Çift, başlangıç dahil, bitiş hariç olacak şekilde PostgreSQL'in okuduğu UTC zaman damgalarıdır.

#### `balances()`
`pay_oldest_first(borç haritası, bakiye)` önceden ödenmiş bakiyeyi önce en eski aya harcar. Borçlar {2026-12: 500, 2026-10: 300, 2026-11: 400} ve bakiye 500 iken, Ekim'in tamamı olan 300'ü ve Kasım'dan 200'ü öder, Aralık'a hiçbir şey ödemez. 5000 bakiye her şeyi öder; 0 hiçbir şey ödemez (boş harita); negatif (-200) hiçbir şey ödemez. Dönen harita yalnızca ay başına ödenenleri tutar.

#### `moves()`, `moves_from_the_release_before()`, `moves_with_another_moment()`, `names()`, `old_copies()`, `rollbacks()`, `first_days()`
`ansekai/billing/steps.hpp` kuralları, küçük bir ağın sunucularıyla bir hesabın bir aydaki satırları olan `Bill` üzerinde. `round(...)`, her sunucu ne kadar saydığını söyleyince main'in yaptığıdır, `round_before(...)` 1.25'in aynı satırlarla yaptığı. 100 çalıştırmalı bir main ve 30 çalıştırmalı bir node faturada 130'dur, sonra ne olursa olsun: node main olur ve main geri gelir; önceki bir sürümün yazdığı satırlarla, kesirlerini yitirmiş bir katılma anıyla; main başka bir ad alır, onu önce bir sunucu taşımış olsa da; bir sunucu eski bir kopyadan çıkar ve daha azını söyler; main önceki sürüme döner ve yeniden gelir, birkaç kez. Bir sunucunun ilk tam turuna kadar söylediği görülür ve ücretsizdir.

#### `brakes()`
`usage::brake::look`: az şey yapmış bir hesaba bir kerede hızın bir günü ve bir saati, bir satır ne kadar sık gelirse gelsin hızdan fazlası değil, uzakta kalmış bir sunucuya hepsi, çoktan bitmiş bir aya hiçbir şey; kimsenin sayamayacağı sayılar reddedilir.

#### `outcomes()`
`charge_outcome(http status)` 200 ve 201 için `Outcome::Charged` döndürür; 0 (cevap yok), 408 (zaman aşımı) ve 502 (Paddle hatası) için `Outcome::Unknown` döndürür, çünkü Paddle tahsilatı zaten yapmış olabilir ve idempotency anahtarları yoktur, bu yüzden tahsilat körü körüne tekrar gönderilmez; 400 ve 429 için `Outcome::Refused` döndürür, bu durumlarda Paddle cevap vermiş ve hiçbir şey tahsil etmemiştir, bu yüzden tekrar sormak güvenlidir.

#### `main()`
Beş testi çalıştırır, `billing tests passed` yazar, 0 döndürür.

### `Ansekai/backend/tests/prices_test.cpp` — planların fiyatlarının birim testleri

Bir ortamın defteri okunur ve yazılır, tutarlardan önceki bir sürümünki ve tuhaf girdileri olan bir defter de. Bir Paddle fiyatı, içinde ne eksik olursa olsun okunur. `replace` satılmış olanı hatırlar, `owner_of` bir kodun kimin olduğunu bulur, `still_sold` bir planın durdurulmasından ve bir fiyatın değişmesinden sonra bir gün sayar. `read_list` bir env dosyasının iyi satırlarını alır ve diğer hepsini adıyla söyler.

### `Ansekai/backend/tests/e2e/__main__.py` — e2e çalıştırıcı: plan, ad seçimi, ortam, sunucu başlatma ve durdurma

e2e takımının giriş noktasıdır (`python3 tests/e2e path/to/ansekai [suite or test ...]`). Modül docstring'i kullanımı açıklar: ad verilmezse her test sırayla çalışır, yalnızca adıyla çalışan adımlar (fuzzer ve soak) hariç; bunlar sadece adı verilince çalışır, örneğin `fuzz` veya `soak`. Ad, `rooms` gibi bir takım adı ya da `test_webtransport` (veya `webtransport`) gibi bir test adı olabilir; ihtiyaç duyduğu testler onun önünde çalışır. `E2E_ONLY=test_x` bir ad gibi çalışır. Docstring ayrıca ScyllaDB konteyneri için docker komutunu (`ansekai-scylla-dev`, host portu 9142) verir, `SDKs/native/build/ansekai_smoke` derlenmişse native SDK testinin çalıştığını, WebTransport'un `aioquic` gerektirdiğini (yoksa atlanır) ve gerçek bir tarayıcının `ANSEKAI_E2E_CHROMIUM` ile `NODE_PATH` içinde `playwright-core` ile çalıştığını söyler. Her takım modülünü (accounts, oauth, security, alerts, operations, metrics, billing, connections, content, faults, fuzz, game_mail, games, jams, kumi, latency, load, members, native, network, players, ready_mail, realtime, rooms, server_code, soak, storage, sync, worlds, stress, usage, website), `FaultProxy`'yi ve `harness` içinden birçok sabit ve yardımcıyı içe aktarır (import).

#### `class Step`
Çalışmanın tek bir testi. Yapıcı `Step(suite, test, gives=None, needs=None, named=False)`:
- `suite` modüldür (`__name__` değeri `self.suite` olarak saklanır), `test` fonksiyondur (`self.test`, `self.name`).
- `gives` bir etikettir: bu testin dönüş değeri sonraki adımlar için bu etiket altında saklanır.
- `needs` bir etikettir: saklanan değer bu teste argüman olarak verilir (`step.test(*results[step.needs])`, yani değer bir tuple/liste olmalıdır). Örnek: `test_setup` `"admin"` verir, bu bir (admin cookie, gizli admin yolu) çiftidir; `needs="admin"` olan testler `(admin, path)` alır.
- `named`, yalnızca adı verildiğinde çalışan adımlar için doğrudur (fuzzer, soak, oda yükü, uzak gecikme, HTTP stres testi), çünkü bunlar dakikalar sürer.

#### `PLAN` (`Step` listesi)
Tüm çalışmanın sırası. Sıra önemlidir: `website.test_setup` ile başlar (admin hesabını oluşturan ve `"admin"` veren kurulum sihirbazı), sonra hesaplar, oyunlar, bağlantılar, oyuncular, native SDK testleri, kullanım, faturalama, sunucu kodu (eklentiler, döngüler, fizik), odalar, depolama, içerik, oyunların mailleri (`game_mail` ve `ready_mail`, node'lu testleri ağ testlerinin yanında çalışır), kumi, website, daha fazla faturalama, metrikler, ağ (node'lar, sürümler, kademeli dağıtımlar (rollout)), uyarılar, operations, güvenlik, worlds, sync, daha fazla güvenlik, hatalar (faults), yalnızca adıyla çalışan ağır testler, uzak testler (kapatma, çökme, takılma, taşıma), disk dolu ve en sonunda `faults.test_main_crash` ("Last, the main of the run is another process after it"). Kaynaktaki yorumlar iki sıralamayı açıklar: ağ testleri sona konur çünkü kurulumları her isteğin gördüğü şeyi değiştirir, ve `metrics.test_metrics` ağ testlerinden önce gelir çünkü onlar yeni oyunların yerleştirilebileceği üyeler bırakır. Bu bölümde `accounts`, `billing` ve `alerts` adımları `PLAN` içinde listelenir.

#### `groups.py`
`PLAN` testleri, kendi başına çalışan gruplar halinde (`GROUPS`) ve GitHub'daki bir işin hangi grupları oynattığı (`PARTS`). `main` her şeyden önce `groups.missing`'e sorar: hiçbir grupta olmayan bir test, planda olmayan bir ad ve hiçbir işin oynatmadığı bir grup her koşuyu hemen bitirir; böylece yeni bir test unutulamaz. `python3 tests/e2e --part 2/3`, `backend-ci.sh` için bir parçanın gruplarını yazar ve iş akışı bu dosyadan başka sayıda parça sayıyorsa hata verir.

#### `pick(names)`
Çalışacak adımları `PLAN` sırasıyla döndürür.
- Ad yoksa: `named` olmayan her adım.
- Adlarla: her ad için önce o adda bir takım arar (`site`, `website` için takma addır); aynı adlı bir test varsa takım kazanır (`players` bir takım, `test_players` bir testtir). Hiçbiri yoksa, adı verilen ada eşit ya da başına `test_` eklenmiş ada eşit bir test arar. Hiçbir şey bulunamazsa takım adlarının listesini yazar ve 2 koduyla çıkar.
- `group:<ad>`: `groups.py` içindeki bir grubun testleri, her grupta olanlarla birlikte (`ALWAYS`).
- Sonra, istenen adımların ihtiyaç duyduğunu sağlayan adımları ekler (`gives` bir `needs`'e eşit). Yani `alerts` çalıştırmak önce `website.test_setup`'ı da çalıştırır.
`main` tarafından çağrılır.

#### `run(steps)`
Adımları birbiri ardına çalıştırır. `running["test"]` değerini adımın adına ayarlar (`check` tarafından `FAILED in <test>` mesajı için ve zaman aşımlarında yığın dökümü (stack dump) için kullanılır), adımın süresini `time.monotonic()` ile ölçer, adım bir şeye `needs` duyuyorsa saklanan sonucu verir, `gives` varsa sonucu saklar ve her test için saniyesiyle bir satır yazar. Sonunda `ok, N tests in S s` yazar. Başarısız olan herhangi bir `check` tüm süreci 1 koduyla bitirir, yani "başarısızlıktan sonra devam" yoktur.

#### `main()`
Tüm kurulumu yapar, sonra çalıştırır, sonra temizler.
1. En az sunucu ikili dosyası yolunu (`sys.argv[1]`) gerektirir; yoksa docstring'i yazar ve 2 ile çıkar. Fazladan argümanlar adlardır; `E2E_ONLY` onlara eklenir.
2. `pick(names)`.
3. PostgreSQL test veritabanını `ADMIN` argümanlarıyla (host localhost, kullanıcı postgres) `dropdb` / `createdb` ile siler (varsa) ve makinenin ayarı ne olursa olsun UTF8 olarak oluşturur. `WITH_SCYLLA` ise ScyllaDB keyspace'ini `cql(...)` ile siler.
4. Sahte servisleri thread'lerde başlatır: sahte Google (`GOOGLE_PORT` üzerinde `FakeGoogle`), sahte Paddle (`billing.start_paddle()`), uyarı alıcısı (`alerts.start_receiver()`), `operations.start_fake()`, sahte itch.io (`jams.start_itch()`), sahte Amazon (`amazon.start_amazon()`) ve sahte SMTP sunucusu (`SMTP_PORT` üzerinde `FakeSmtp`, daemon thread'ler). Portlar hızla yeniden kullanılabilsin diye `socketserver.ThreadingTCPServer` üzerinde `allow_reuse_address` ayarlar.
5. `proxies` içinde iki `FaultProxy` nesnesi oluşturur: biri PostgreSQL'in önünde (`DATABASE_PROXY_PORT`'tan 5432'ye), biri ScyllaDB'nin önünde (`SCYLLA_PROXY_PORT`'tan `SCYLLA_PORT`'a). Sunucu bunlar üzerinden bağlanır, böylece hata testleri veritabanlarını kesebilir ya da askıda bırakabilir.
6. `environment` kurar: `os.environ` kopyası artı `DATABASE_URL` (proxy üzerinden), `ANSEKAI_PORT`, `ANSEKAI_PUBLIC_URL`, `ANSEKAI_FRONTEND_SECRET`, `ANSEKAI_SETUP_TOKEN` (main'in kurulumu onu sorar), `ANSEKAI_NODE_NAME` (main kendi URL'si ile bilinir), sahte Google'a işaret eden Google client id/secret ve token/keys URL'leri, `ANSEKAI_LOGIN=true` (geliştiricinin `.env` dosyası giriş yapmayı kapatmış olabilir), sahte mail sunucusuna işaret eden SMTP ayarları (böylece testler asla gerçeğini kullanmaz), `ANSEKAI_STATUS_MINUTE=1` ve `ANSEKAI_GUEST_SWEEP=1` (sayaçları ve boştaki misafir temizliğini hızlandırır) ve `billing.environment()`, `alerts.environment()`, `operations.environment()`, `metrics.environment()`, `faults.environment()`, `game_mail.environment()` (oyunların mail hesapları testlerin mail sunucusuna gider, `ANSEKAI_MAIL_TEST`) ve `amazon.ENVIRONMENT` (bizim adreslerimiz testlerin Amazon'una gönderir) içinden gelen dict'ler. Ayrıca `ANSEKAI_ADMIN_SECOND_STEP=false` (testlerin admini yalnız parolayla girer; `test_second_factor` adımı elle kurar) ve `ANSEKAI_SECRET_KEY_FILE` değerini `SECRET_KEY`'e, geçici klasördeki bir dosyaya ayarlar, böylece `site_settings` sırları testlerde de kilitlenir.
7. Sürüm (release) ayarları: bir geçici klasör (`ANSEKAI_RELEASES_PATH`, `ANSEKAI_RELEASE_STATE`, `ANSEKAI_RELEASE_KEYS`, `ANSEKAI_UPDATE_PATH`, `ANSEKAI_COPIES_PATH`, `ANSEKAI_ROLLOUT_CHECK=1`, `ANSEKAI_MEMBERS_FILE`).
8. TLS: geçici bir sertifika ve anahtar üretmek için `openssl req -x509 ... prime256v1 ... -days 1 -subj /CN=localhost` çalıştırır, sonra `ANSEKAI_TLS_CERT`, `ANSEKAI_TLS_KEY`, `ANSEKAI_TLS_PORT`, `ANSEKAI_TCP_PORT`, `ANSEKAI_UDP_PORT`, `ANSEKAI_GOSSIP_PORT`, `ANSEKAI_PEER_PORT`, `ANSEKAI_INSECURE_NETWORK=true` ("Every server of the tests is plain HTTP on this machine") ve ScyllaDB host'larını (`WITH_SCYLLA` false ise boş), portunu ve keyspace'ini ayarlar.
9. Depolama: `ANSEKAI_STORAGE_PATH` ve `ANSEKAI_CACHE_PATH` için geçici klasörler ve `ANSEKAI_CACHE_MEMORY=3` (megabayt; testlerin doldurabileceği kadar küçük).
10. Ortamı `server_environment` içine kopyalar (node başlatan testler onu yeniden kullansın diye), sunucuyu `subprocess.Popen([sys.argv[1]], env=environment)` ile başlatır, `server_process["pid"]` ve `server_process["process"]` değerlerini kaydeder (main'i öldüren bir test yenisini başlatır ve buraya koyar).
11. Bir `try` içinde: `wait_for_server()` sonra `run(steps)`. `finally` içinde: `stop_nodes()`, main'i sonlandırır ve bekler (`server_process` içindeki, ilkinden farklı olabilir), sahte Google ve Paddle'ı kapatır, 0.2 s uyur, veritabanını `dropdb --force` ile siler, ScyllaDB keyspace'ini siler.
Yan etkiler: veritabanları silinir/oluşturulur, çok sayıda yerel port kullanılır (4100'den, ya da 4100 + 100 x `E2E_SLOT`'tan başlayan yüz port, bkz. `harness.py`), geçici dosyalar, alt süreçler. Uç durum: geçici klasörler (`releases`, `certificate`, `files`, `cache_files`) `main` dönene kadar yerel değişkenlerle canlı tutulur.

### `Ansekai/backend/tests/e2e/accounts.py` — panel hesaplarının e2e testleri: kayıt, mailler, kodlar, CORS, SQL enjeksiyonu, Google, sıralama, profil

Panelin (geliştiricilerin oyunlarını yönettiği web sitesi) hesaplarını kapsar. Birçok standart ve `cryptography` modülünü ve `from harness import *`, `from clients import *`, `from wire import *` satırlarını içe aktarır (wire yardımcıları `wire.py` içindedir). Bu içe aktarmaların çoğu burada kullanılmaz, kardeş takımlarla paylaşılır (belirsiz: hangilerinin kullanılmadığı kontrol edilmedi). `test_cors`'un `PLAN` içinde `connections` testleri ile `players` testleri arasında listelendiğine dikkat edin.

#### `test_mails()`
Hesap maillerini kanıtlar. `mail.owner@example.com` ile kayıt olur (`sign_up` yardımcısı e-posta kodu adımını tamamlar) ve şunları kontrol eder: konusu `Welcome to Ansekai` olan bir `welcome` maili, From `Ansekai <no-reply@ansekai.test>` ve Reply-To `support@ansekai.test` (yapılandırma adresleri) ile gönderilmiş, hem bir metin kısmı ("Hi Mira," ve "Open the panel") hem de bir HTML kısmı var ve resimler mailin içinde taşınıyor (tek `Content-ID` `<logo@ansekai>`, HTML `cid:logo@ansekai` kullanıyor ve hiçbir `/mail/` URL'si yok). Sonra `X-Ansekai-Client: 127.0.0.9` başlığıyla giriş yapar ve `signed_in` mailinin o adresi andığını kontrol eder (frontend sunucuya ziyaretçi adresini söyler). Yanlış parola 401 verir. Sonra bir oyun oluşturur (mail `game_created`, konu `Mail Game is ready`), misafir giriş yöntemini açar (mail `security_changed`, "Guest was turned on" içerir), bir token ayarı oluşturur (`jwt_hs256`, 7 gün) ve "7 days" içeren bir `security_changed` mailini 10 saniyeye kadar bekler, sonra oyunu siler (mail `game_deleted`, "Gone for good on" içerir; oyunun kalıcı olarak kaldırılacağı tarih).

#### `test_accounts()`
Temel hesap kuralları. `Player@Example.com` kaydeder ve şunları kontrol eder: 201, e-posta küçük harfe normalize edilmiş, cookie'de `HttpOnly` ve `SameSite=Lax` var, `/api/auth/me` cookie ile çalışır (200), cookie olmadan (401) ve sahte token ile (401) başarısız olur. Aynı e-postayı tekrar kaydetmek bir `code` nesnesiyle 202 dönmelidir (alınmış bir e-posta, boş bir e-posta gibi cevaplanır, böylece kayıt hangi adreslerin hesabı olduğunu açığa vurmaz) ve sahibine bir `account_exists` maili gider. Bir zamanlama kontrolü: boş e-postalar için 2 register çağrısının en iyisi ile alınmış e-posta için 2 çağrının en iyisi; alınmış olan, diğerinin yarısından fazla sürmelidir (parola hash'i iki durumda da çalışır, böylece zaman da bir şey sızdırmaz). Eksik veya boolean olmayan `acceptTerms` 400 verir (`terms_required`; `"yes"` kabul edilmez, yalnızca `true`). Kötü e-posta, kısa parola ve 129 karakterlik parola 400 verir. `Content-Type: text/plain` ile giriş 400 verir ("forms of other sites"). Yanlış parola ve bilinmeyen e-posta aynı gövdeyle 401 verir. İkinci bir giriş farklı bir oturum oluşturur; çıkış (logout) `Max-Age=0` ile 200 cevaplar ve o oturumu kapatır, diğeri geçerli kalır. Kaynaktaki yorum: aynı amaçlı beş koda 15 dakikada izin verilir ve test sonradan bir tane daha alır.

#### `test_codes()`
E-posta kodu adımı. İç yardımcı `first(path, body, kind)`: o türden mailleri sayar, post eder, 202 ve `Set-Cookie` olmamasını bekler, ticket'ı ve mailden gelen yeni kodu döndürür.
- Kayıt: koddan önce hiçbir kullanıcı satırı yoktur (`sql_count`), kodun kendisi saklanmaz (`email_codes.code_hash` onu içermez), yanlış kod `{"error":"wrong_code"}` cevaplar, giriş uç noktasında kullanılan bir kayıt ticket'ı 410 verir, bir kod birbirine benzeyenler olmadan sekiz karakterdir, doğrusu küçük harfle ve ortasında tireyle (`k7qm-4txp`) çalışır ve hesabı oluşturur (201, görünen ad `Kai`, oturum cookie'si), aynı ticket'ın ikinci kullanımı 410 verir, `welcome` maili gelir ve şartların kabulü bir sürümle birlikte `terms_acceptances` içine kaydedilir (tür `sign_up`). Alınmış bir e-posta bir ticket alır ama kod maili almaz ve ticket'ı hiçbir şey açmaz (401).
- Giriş: yanlış parola hiçbir şey göndermez (401). Doğru parola bir kod gönderir (mail `sign_in_code`, konu `Your sign in code`). Beş yanlış kod ticket'ı öldürür (doğru kod bundan sonra 410 verir), uydurulmuş bir ticket 410 verir. Yeni bir ticket ve doğru kod giriş yaptırır (200). Sonra `UPDATE email_codes SET expires_at = now()` artakalanları süresi dolmuş yapar.
- Parolamı unuttum: bilinmeyen bir e-posta yine de 64 karakterlik bir ticket ile 202 alır. Gerçek olan bir `reset_code` alır; kısa yeni parola 400 verir ve kodu korur; iyi bir parola 200 ve yeni bir oturum verir, tüm eski oturumlar kapatılır (401), bir `password_changed` maili gönderilir, eski parola artık çalışmaz, yenisi çalışır.
- Spam limiti: tablo temizlendikten sonra bir adres için sekiz sıfırlama sekiz ticket ve beş mail verir. Son ticket en yeni mailin kodunu alır (yanlışı 401) ve yeni bir oturum verir; bundan sonra diğer ticket'lar gitmiştir ve kod başka bir adımı açmaz (410). Tabloyu yine temizler.
- Mail sırası: `mail_outbox` içinde 300 `welcome` satırı beklerken bir `sign_in_code`, bazıları hâlâ beklerken gelir. `expires_at` zamanı geçmiş bir kod hiç gönderilmez.

#### `test_access_ends()`
Yeni bir parola ve yeni bir e-posta, hesabı daha önce açan her şeyi bitirir. Kodunu bekleyen bir giriş ve bir e-posta taşıması, sıfırlamadan sonra 410 verir; hesabın bıraktığı adrese giden bir sıfırlama kodu da. Hesabı taşıyan oturum kalır. Bir giriş son adımına, başka bir bağlantı hesabın satırını tutup `access_epoch` değerini artırırken gelir: 410 olur ve oturum oluşmaz. Deploy anahtarı çalışmaya devam eder, posta kaç tane olduğunu yazar.

#### `test_cors()`
CORS, başka sitelerden yapılan çağrılar için tarayıcı kurallarıdır. Oyun oyuncu uç noktaları tarayıcı oyunlarına açık olmalı, panel uç noktaları olmamalıdır. `OPTIONS /api/players/login` isteğinin `Access-Control-Allow-Origin: *` ile 204 cevapladığını, izin verilen başlıkların `X-Ansekai-Key` ve `Authorization` içerdiğini, açığa çıkarılan (exposed) başlıkların `X-Ansekai-Protocol` içerdiğini kontrol eder. Bir hata cevabı (boş girişte 401) yine allow-origin başlığına sahiptir. Yanlış anahtarla bir GET de ona sahiptir. `GET /api/auth/me` (panel) `Access-Control-Allow-Origin` başlığına sahip değildir.

#### `test_sql_injection()`
İçinde `' OR 1=1; DROP TABLE users; --` bulunan bir e-postayla giriş gönderir ve 401 bekler (200 değil, çökme değil), ve `/api/auth/me` hâlâ 401 cevaplar (yani sunucu ve tablolar hâlâ ayaktadır).

#### `google_callback(state, code="good", cookie=None)` (yardımcı)
`GET /api/auth/google/callback?state=..&code=..` çağrısını `ansekai_oauth_state=<state>` cookie'siyle (veya verilen bir cookie ile) yapar. `call` sonucunu döndürür. Yalnızca `test_google` tarafından kullanılır.

#### `test_google()`
Harness'in sahte Google sunucusunu kullanarak Google ile giriş (`google_claims`, o sahte sunucunun id token'ına koyduğu claim'lerin dict'idir; `CLIENT_ID` test client id'sidir). Kontrol eder: `/api/auth/google` doğru `redirect_uri` ve aynı zamanda `ansekai_oauth_state` cookie'si olarak ayarlanan bir `state` ile `https://accounts.google.com/` adresine yönlendirir (302). İyi claim'lerle callback, bir oturum ve Google'dan gelen görünen adla (`Google User`) `PUBLIC + /dashboard` adresine yönlendirir. İkinci bir giriş aynı hesabı bulur. İç fonksiyon `refused(name, **change)` claim'leri değiştirir ve `error=google_failed` ile bir yönlendirme ve oturum olmamasını bekler. Durumlar: eşleşmeyen bir state cookie'si (çalınmış state), kötü bir kod, başka bir audience, süresi dolmuş token, doğrulanmamış e-posta, başka bir issuer. Her claim değişikliğinden sonra iyi claim'leri geri yükler. Sonra `owner@example.com` parola hesabı oluşturulur ve bu e-postayla (yeni bir `sub` ile) yapılan Google girişi `error=email_taken` ile ve oturumsuz yönlendirmelidir (bir Google hesabı, sahibi kanıtlanmamış bir parola hesabına katılmamalıdır). Son bölüm: bir Google hesabının e-postasını taşımak. Yeni bir adresle `/api/account/email` isteği post eder ve bir `current` nesnesiyle 202 bekler (hesabın şu anki adresine de bir kod gönderilir, çünkü bir Google hesabının sahipliği kanıtlayacak parolası yoktur). Yalnızca yeni adresin kodu 400 `current_code_required` verir; her iki kod (`code` artı `currentTicket` ve `currentCode`) 200 ve yeni e-postayı verir.

#### `test_order()`
HTTP pipelining: tek bir TCP bağlantısı panel başlıklarıyla dört isteği bir anda gönderir (bir giriş POST'u, bir `GET /api/hello`, bir başka giriş POST'u ve `Connection: close` ile bir `GET /api/hello`). Sunucu dördüne de aynı sırayla cevap vermelidir (gövdeler: ticket, Hello, ticket, Hello). Cevaplar `\r\n\r\n` üzerinde bir regex ve JSON gövdesiyle ayrılır. Bu, yavaş bir isteğin (giriş parola hash'ler) aynı bağlantıdaki sonraki hızlı bir isteğin öne geçmesine izin vermediğini kanıtlar.

#### `test_profile()`
Bir hesabın adı ve avatarı, her biri yalnızca kendi sahibi için. İki hesap kullanır (`owner`, `stranger`). İç yardımcılar: `name(value, cookie)` `/api/account/name` post eder; `raw(method, path, data, kind, cookie)` bayt düzeyinde bir istek yapar (çünkü `call` metin okur) ve durum, başlıklar, baytlar döndürür; `upload(data, kind, cookie)` `/api/account/avatar` post eder.
- Adlar: boş bir ad ya da 81 karakterlik bir ad `invalid_name` hatası verir; `"  Ayşe Kaya  "` kırpılmış olarak kaydedilir ve `/api/auth/me` tarafından döndürülür; cookie yoksa 401.
- Avatar: `None` olarak başlar. Bir SVG (`image/svg+xml`, "could run code") `invalid_avatar` verir; `text/plain` içerik türü 415 verir; PNG başlığı ve 256 KiB `x` içeren bir dosya 413 verir (çok büyük); küçük bir PNG (PNG imzası artı 1024 bayt) kaydedilir ve kullanıcı avatarı `/api/account/avatar?v=` ile başlayan bir adres olur. Onu almak 200, aynı baytlar, `Content-Type: image/png` ve `immutable` içeren bir `Cache-Control` verir. Başka bir hesap `/api/account/avatar` için 404 alır. `POST /api/account/avatar/remove` 200 verir ve avatar yine `None` olur.

### `Ansekai/backend/tests/e2e/alerts.py` — /api/health, uyarı kanalları (Discord, Telegram, e-posta), node bekçisi (watchdog) ve Telegram bağlama için e2e testleri

Bir port üzerinde sahte bir Discord ve sahte bir Telegram başlatır ve her mesajı saklar. "Uyarılar" (alerts), admin tarafının sunucular hakkında gönderdiği sorun ve çözüldü bildirimleridir (bir node'un kapanması, eski güvenlik güncellemeleri). Modül docstring'i bunu söyler.

#### Modül sabitleri ve durumu
`ALERTS_PORT = PORT + 9`; `TOKEN` sahte bir Telegram bot token'ıdır; `OS_UPDATES` geçici bir dosya yoludur (`ansekai-os-check` main üzerinde neyi sayardı: `security` sayısı ve `since` zamanı olan bir JSON); `received`, sahte servislere ulaşan her mesaj için `{channel, text, chat}` dict'lerinin listesidir; `updates`, sunucunun `getUpdates` ile okuduğu "sohbetlerin bota gönderdiği" mesajların listesidir.

#### `class Receiver(http.server.BaseHTTPRequestHandler)`
Sahte Discord/Telegram HTTP sunucusu. `log_message` susturulmuştur. `do_POST` JSON gövdesini okur. Yol `/getMe` ile bitiyorsa `{"ok":true,"result":{"username":"ansekai_test_bot"}}` cevaplar; `/getUpdates` ile bitiyorsa `update_id` değeri isteğin `offset` değerine eşit veya büyük olan güncellemeleri cevaplar (böylece sunucu offset'ini ilerlettikçe her güncelleme bir kez teslim edilir). Diğer her POST bir uyarıdır: yol `/discord` ile başlıyorsa kanal `discord`, `/telegram/bot<TOKEN>/` ile başlıyorsa `telegram` (yani yanlış bir token `other` olurdu), aksi halde `other`. Metni (`content` Discord için, `text` Telegram için) ve `chat_id`'yi saklar, Discord için 204, diğerleri için `{}` ile 200 cevaplar.

#### `start_receiver()`
`127.0.0.1:ALERTS_PORT` üzerinde bir daemon thread içinde bir `ThreadingHTTPServer` başlatır ve onu döndürür. `__main__.main()` tarafından çağrılır.

#### `environment()`
Ek sunucu ortamını döndürür: sahte Telegram'a işaret eden `ANSEKAI_TELEGRAM_API`, `ANSEKAI_ALERTS_EVERY=2` (uyarı döngüsü 2 saniyede bir), geçici dosya olan `ANSEKAI_OS_UPDATES`. `main()` tarafından birleştirilir.

#### `waited(channel, words, seconds=30)`
O kanalda `words` içeren bir mesaj gelene kadar `received` listesini her 0.2 s'de yoklar; mesajı döndürür veya zaman aşımından sonra `None` döndürür. Bu dosyanın iş atıdır.

#### `test_alerts(admin, path)`
`website.test_setup` içinden admin cookie'sini ve gizli admin yolunu (`path`) alır; admin istekleri `X-Ansekai-Admin: <path>` başlığına ihtiyaç duyar. İç `settings(body)` `/api/admin/alerts` post eder.
- `GET /api/health` 200 `{"status":"ok"}` cevaplar. Admin başlığı olmadan `GET /api/admin/alerts` 404 verir (admin tarafı gizlidir).
- Geçersiz değerler: `telegramToken: "not a token"` `invalid_telegram_token` verir; Discord'a ait olmayan bir Discord webhook'u `invalid_discord_webhook` verir.
- Geçerli ayar: e-posta açık, token, chat `-100123` ve sahteye işaret eden bir Discord webhook'u. Cevap telegram ve discord'un ayarlı olduğunu söyler ve chat'i gösterir, ama token cevapta asla görünmez.
- `POST /api/admin/alerts/test` her kanala bir test gönderir: ikisi de sahtelere ulaşır (chat `-100123`) ve admin ayrıca `new@ansekai.test` adresinde bir `alert` maili alır.
- OS güvenlik güncellemeleri: sayıları iç `counted(security, days)` ile yazar. 6 gündür (bir haftadan az) bekleyen 3 güncelleme 5 s sonra hiçbir mesaj üretmez. 8 gün, Discord'da "Problem: 3 security updates wait on ..." üretir; 0 yazmak "Resolved: 3 security updates wait on ..." üretir.
- Yedekler: iç `backed_up`, `backup.json` dosyasını `ansekai-backup` gibi yazar. Başarısız olan, son iyi yedeğin yaşıyla "Problem: The backup of the database failed on ..." verir, mesajı kesilince bir harfin içinde bitse de; iyi olan bunu çözer; dört gün önceki "has no new backup" verir.
- Bir node'un kapanması: bir node başlatır (`start_node(0)`), bir katılım kodu alır (`forget_member`), onu `/api/setup` ile kaydeder (rol `node`), main onu `alive` görene kadar 30 s'ye kadar bekler (iç `node_alive` `/api/admin/network` okur), 5 s uyur (iki uyarı turu), `received` listesini temizler, node'u durdurur ve Discord'da (40 s) ve Telegram'da "Problem: The server <node> is down" bekler. Yeniden başlatmak (`start_node_again`) "Resolved: The server ... is down" verir. Onu öldürmek (`node.kill()`) ve tekrar başlatmak "started again after it stopped without a shutdown" verir (bir çökmeyi node'un kendisi tekrar başlayınca main üzerinden bildirir). `finally` node'u durdurur. Yorum, node'un neden önce canlı görülmesi gerektiğini açıklar: gossip ölü bir üyeyi yalnızca birkaç turda bir yoklar.

#### `test_database_alert(admin, path)`
PostgreSQL'i giden bir node bunu main'e söyler. Node veritabanına `NODE_PROXY_PORT` üzerindeki bir `FaultProxy` ile ulaşır, katılır ve ağı bir kez görmek için 8 s'si olur. Sonra proxy `down`, ikinci turda `hang` olur (her ifade kendi zaman aşımını bekler): Discord "PostgreSQL doesn't answer <node>" alır, proxy `up` olunca da "Resolved".

#### `test_watchdog()`
systemd bir servise bir Unix datagram soketi (`NOTIFY_SOCKET`) ve bir süre (`WATCHDOG_USEC`) verir; servis ona düzenli olarak `WATCHDOG=1` göndermelidir, aksi halde systemd onu yeniden başlatır. Test geçici bir klasör yapar ve bir `AF_UNIX` datagram soketi bağlar, `NOTIFY_SOCKET` ve `WATCHDOG_USEC=3000000` ile bir node başlatır ve iki datagram okur; ikisi de tam olarak `b"WATCHDOG=1"` olmalıdır. `socket.timeout` olursa kontrol "systemd hears the server" ile başarısız olur. `finally` node'u durdurur ve temizler. Docstring benzeri yorum, sunucunun systemd'ye kendi `/api/health` cevabını verirken haber verdiğini söyler (yani takılmış bir sunucu bildirmeyi bırakır).

#### `test_telegram(admin, path)`
Bir geliştiricinin Telegram'ını hesabına bağlama. `telegram.developer@example.com` hesabını oluşturur, bot token'ını ve chat'i admin API'siyle ayarlar. İç `account(path_, body)` `/api/account<path_>` çağırır (gövde verilmişse POST, yoksa GET).
- `GET /api/account/telegram` `{"available":true,"linked":false,"username":"","linkedAt":null}` cevaplar.
- `POST /api/account/telegram/link`, `https://t.me/ansekai_test_bot?start=` ile başlayan bir `url` verir; `start=` sonrasındaki kısım bir koddur.
- Test sahte güncellemeler ekler: 555 numaralı chat'ten `/start wrong` "old or was used" içeren cevabı alır; `/start <code>` "Linked." cevabını alır ve hesap sayfası `dev` kullanıcı adıyla bağlı gösterir. Aynı kodu kullanan ikinci bir chat (556) "old or was used" alır ve `user_telegram` tablosunda hâlâ yalnızca chat 555 vardır (bir kod yalnızca bir kez bağlar).
- Bildirimler: `balance_low` varsayılanları `{"email":true,"telegram":true,"cents":500}` değeridir. `spend_fast.curve` değerini `[0,500,400,800,1000]` yapmak (aşağı iner) `invalid_curve` verir; `topup.telegram=false` ile `[0,250,500,750,1000]` kaydedilir. `GET /api/billing/spend` o eğriyi ve bir `drawn` alanı döndürür ("the panel gets the curve with the month").
- Panelden bağlantıyı kaldırmak 200 verir, durum bağlı değil olur ve chat "Unlinked from the Account page" mesajını duyar.

### `Ansekai/backend/tests/e2e/billing.py` — sahte bir Paddle ile ödenen planların e2e testleri: ödeme (checkout), webhook, iptal, aşım tahsilatları, bakiye, denemeler (trial), fiyatlar

Paddle ödeme sağlayıcısıdır (merchant of record). Ansekai'de bir geliştirici hesabının bir planı vardır (`solo` ücretsiz, `studio`, `live`, `unlimited`). Ücretli bir plan bir Paddle "subscription"ıdır (aboneliği). Webhook, Paddle'dan `POST /api/billing/paddle` adresine yapılan ve sunucuya olayları bildiren imzalı bir HTTP çağrısıdır. "Overage" plan kredisinin üstündeki kullanımdır; sunucu bunu her "hafta" abonelik üzerinde tek seferlik bir tahsilatla alır (`ANSEKAI_BILLING_WEEK=3` saniyeye kısaltılmıştır). "Balance" (bakiye), geliştiricinin yüklediği önceden ödenmiş paradır; aşımı önce o öder. Modül docstring'i, testlerin Paddle'ının `PADDLE_PORT` üzerinde cevap verdiğini, sunucunun gerçeğine asla ulaşmadığını söyler.

#### Modül sabitleri ve durumu
- `WEBHOOK_SECRET = "pdl_ntfset_test_secret"`: sunucunun webhook'ları doğruladığı sır.
- `PRICES`: (plan, interval) çiftini bir fiyat id'sine eşleyen harita: `pri_studio_month`, `pri_studio_year`, `pri_live_month`, `pri_live_year`.
- `AMOUNTS`: Paddle'ın bunları sattığı sent cinsinden tutarlar, dize olarak: 4900, 49000, 29900, 299000. Yorum: aylık Studio iki ücretsiz haftayla gelir.
- `OTHER_PRICES`: adminin seçebileceği ek fiyatlar: denemesiz bir Studio aylık ikizi (`pri_studio_month_again`), daha ucuz bir Studio (`pri_studio_month_new`, 3900) ve onun ikizi (`pri_studio_month_new_again`), arşivlenmiş bir fiyat ve yenilenmeyen bir fiyat (interval `None`). Tuple biçimi (amount, interval, status). `plans.py` kendi kodlarını ekler; dördüncü parça, fiyatın alışılmış olmayan alanlarıdır.
- `USAGE_PRODUCT = "pro_usage"`: kullanım tahsilatlarının altına girdiği ürün id'si.
- `paddle`: sahtenin bellek içi durumu: `customers`, `transactions`, `subscriptions`, `patches`, `charges`, `portals`, `notifications`, `replays`, `calls` (`("charge", sub_id)` gibi sıralı liste), `charge_answer` (`"ok"`, `"refused"`, `"lost"` veya `"broken"`), `charged` (Paddle'ın "yaptığı" işlemler), `refusing` (kartı bir denemeyi bitirmeyi reddeden aboneliklerin id'leri). `looked_up`, admin tarafının sorduğu kodlardır; `no_products` ise anahtarın yalnızca fiyatları okuyabilmesidir.
- `KEYS`: sahtenin kabul ettiği iki bearer anahtarı (sandbox ve production test anahtarları).
- `ids`: id üretmek için bir `itertools.count(1)`.

#### `paddle_price(price)`
Sahte için bir Paddle fiyat nesnesinin JSON'unu kurar: tutar ve interval `OTHER_PRICES` veya `AMOUNTS` içinden (id `year` içeriyorsa interval `year`), yalnızca `pri_studio_month` ve `pri_studio_month_new` için 14 günlük deneme, bir faturalama döngüsü (yenilenmiyorsa yok) ve `Studio` veya `Live` ürün adı. Arkasında `_live` olan bir kod production'ınkidir ve aynı tutardadır. Abonelikler, Paddle'ınkiler gibi fiyatın tamamını taşır.

#### `class PlansPage`
Admin tarafının Planlar sayfası: `get`, `plan`, içinde yoksa gövdeye şimdiki revision'ı koyan `post`, ve `pri_a` ya da `pri_a:pri_denemesiz_hali` gibi kodlar için `sell_for(plan, month, year, environment)`.

#### `environment()`
Ödemeler için sunucu ortamı: sandbox modu, sahteye API URL'si, API anahtarı, webhook sırrı, client token, `ANSEKAI_PADDLE_PRICES` (`plan:interval:price` virgüllü listesi, `pri_studio_month` için dördüncü bir parçayla, denemesiz fiyat; ilk başlangıç listeyi veritabanına alır), kullanım ürünü, tam bir ikinci `ANSEKAI_PADDLE_PRODUCTION_*` değer kümesi (admin, admin tarafında production'a geçebilir) ve hızlandırmalar: `ANSEKAI_BILLING_USAGE_EVERY=2`, `ANSEKAI_BILLING_CHECK_EVERY=2`, `ANSEKAI_BILLING_WEEK=3`, `ANSEKAI_SPEND_CHECK_EVERY=1`.

#### `stamp(moment=None)`
Bir zamanı Paddle'ın yaptığı gibi mikrosaniyeli ve `Z` ile bir ISO UTC dizesi olarak biçimlendirir.

#### `carried(customer)`
Bir hesabın checkout'unun taşıdığı: kullanıcı kimliği ve sunucunun bu müşteri için verdiği proof (`WEBHOOK_SECRET` ile `checkout:<kullanıcı>:<müşteri>` üzerinde HMAC-SHA256). Hesap `billing_customers` tablosundan gelir. `subscription` ve checkout testleri kullanır.

#### `subscription(sub_id, customer, price, status="active", scheduled=None)`
Bir Paddle subscription JSON'u kurar: id, durum, müşteri, zamanlar, 30 günlük bir faturalama dönemi (`canceled` ise yok), `scheduled_change`, fiyat id'sine sahip bir aktif öğe ve `carried(customer)` sonucu olan `custom_data`.

#### `class FakePaddle(http.server.BaseHTTPRequestHandler)`
Sahte Paddle API sunucusu.
- `log_message`: susturulmuştur.
- `answer(status, data)`: başarı için JSON'u `{"data":..,"meta":{..}}` olarak, 400 ve üzeri durumlar için `{"error":..}` olarak gönderir.
- `body()`: JSON istek gövdesini okur (boşsa `null`).
- `do_GET`: `/customers?email=` müşterileri e-postayla bulur; `/subscriptions/<id>` saklanmış birini döndürür; `/notifications?status=` o durumdaki saklanmış bildirimleri listeler; `/transactions?subscription_id=` bir aboneliğin `charged` işlemlerini listeler (cevabı kaybolmuş bir tahsilat bunların arasındadır); `/prices/<id>` ve `/prices?status=`; diğer her şey 404.
- `do_POST`: önce `Authorization` değerinin `KEYS` içinden biri ve `Paddle-Version` değerinin `1` olduğunu kontrol eder, yoksa 403. Sonra: `/customers` (e-posta varsa 409, yoksa `ctm_...` üretir), `/transactions` (bir `draft` işlem üretir ve saklar), `/subscriptions/<id>/cancel` (çağrıyı kaydeder; `effective_from: immediately` şimdi iptal eder, aksi halde dönem sonunda planlanmış bir iptal ayarlar), `/notifications/<id>/replay` (kaydeder ve 0.2 s sonra bir `threading.Timer` ile aynı olayı aynı `event_id` ile webhook'a tekrar gönderir, cevap 202), `/subscriptions/<id>/charge` (kaydeder ve tahsilatı saklar; `refused` 400 `subscription_payment_declined` cevaplar; `charge_answer` `broken` değilse `charged` içine bir işlem kaydeder; `lost` ve `broken` 502 cevaplar, aksi halde 200), `/subscriptions/<id>/activate` (bir denemeyi bitirir: durum `active` olur; `refusing` içindeki bir abonelik için 400 `subscription_payment_declined`), `/customers/<id>/portal-sessions` (sahte portal URL'leri döndürür), diğerleri 404.
- `do_PATCH`: bir aboneliği değiştirir (öğeler, planlanmış değişiklik), yamayı `paddle["patches"]` içine kaydeder.

#### `start_paddle()`
`PADDLE_PORT` üzerinde bir daemon thread içinde `FakePaddle` için bir `ThreadingHTTPServer` başlatır ve onu döndürür (böylece `main` onu kapatabilir).

#### `send_event(event_type, data, event_id=None, secret=WEBHOOK_SECRET, when=None)`
`/api/billing/paddle` adresine Paddle'ın imzaladığı gibi imzalanmış bir webhook post eder: başlık `Paddle-Signature: ts=<time>;h1=<"<time>:<ham gövde>" değerinin hex HMAC-SHA256'sı>`. Parametreler: `event_id` (verilmezse üretilir, tekrarları test etmek için aynı id'yi iki kez verin), `secret` (reddi test etmek için yanlış bir tane verin), `when` (tekrar oynatma (replay) korumasını test etmek için eski bir zaman verin). HTTP durumunu döndürür (`HTTPError` yakalar).

#### `plan_of(cookie)`
O oturum için `/api/auth/me` içindeki `plan` alanını döndürür.

#### `wait_until(condition, what, seconds=15)`
Bir fonksiyonu her 0.2 s'de yoklar; zaman aşımında çalışmayı başarısız kılan `check(False, what)` çağırır. Sunucu para işini arka plan döngülerinde yaptığı için kullanılır.

#### `test_billing()`
Büyük olan. `billing(path, body, cookie)` kullanır (`/api/billing...` için bir iç yardımcı).
1. Durum: `GET /api/billing` ödemelerin etkin olduğunu, ortamın `sandbox` olduğunu, client token'ı, plan başına interval'leri, abonelik olmadığını ve fiyat, para birimi ve denemesi Paddle'dan gelen `offers` değerlerini gösterir (Studio aylıkta 14 günlük deneme var, Live yıllıkta yok). Cookie olmadan 401'dir. `GET /api/billing/offers` herkese açıktır (landing sayfası kullanır) ve `clientToken` içermez.
2. Ödeme (checkout): ücretsiz plan `solo` reddedilir (400), Paddle fiyatı olmayan bir interval (`week`) reddedilir, eksik şartlar `terms_required` verir. İyi biri `customerId`, `priceId`, `userId` ve `carried` ile eşleşen bir `proof` döndürür; bir `terms_acceptances` satırı (tür `purchase`, detay `studio:month`) saklanır; sahte Paddle'da hesap e-postasına sahip bir müşteri vardır ve geriye taslak işlem kalmaz. İkinci bir ödeme aynı müşteriyi korur.
3. Webhook güveni: yanlış sır 401 verir, bir saat önceki imza 401 verir, plan değişmez. İmzalı bir `subscription.created` planı `studio` yapar, olay `billing_events` içinde bir kez saklanır; aynı `event_id` tekrar yine 200 cevaplar (idempotent).
4. Çalışan bir aboneliğin kuralları: panel onu gösterir; aynı hesap için ikinci bir ödeme 409 verir; plan değiştirmek için `POST /api/plan` 409 verir (Paddle üzerinden ödenen bir plan onun etrafından değişmez); `/change` 404 verir; yıllık yeniden satın almak `already_subscribed` verir; geç gelen eski bir `subscription.updated` (bir günlük, başka fiyat) yok sayılır.
5. İptal ve devam ettirme: `/cancel` `cancelAt` ayarlar ve planı korur; yeni bir plan ödemesi hâlâ `already_subscribed` der; `/resume` onu temizler ve sahte `scheduled_change: None` ile bir PATCH alır. `/portal` Paddle portal `url` ve `paymentUrl` döndürür.
6. Vadesi geçmiş (past due) plan korunur (durum `past_due` gösterir); `subscription.canceled` hesabı `solo`ya taşır ve abonelik `None` olur. Ondan sonra herhangi bir plan yeniden satın alınabilir.
7. Aşım: ikinci bir hesap Studio'ya abone olur, bir oyun oluşturur. Limitler: hesap limitinin üstünde bir oyun limiti `limit_above_account` verir; hesap limitini 2500 sent yapmak çalışır; oyun limiti 2500 çalışır ve aşım `gamesLimit` 2500 ve `credit` 2000 gösterir; hesabı oyunlarının altına indirmek `limit_below_games` verir; negatif limit 400 verir; başka bir sahibin oyunu 404 verir. Sonra SQL ile `plugin_usage` içine eklenti çalıştırmaları eklenir: 160 milyon çalıştırma (10 milyonu Studio ile gelir; üstündeki her milyon 20 sent eder; 30 dolarlık kullanım, 20 dolarlık kredinin 10 üstünde) ve test, kullanım ürünü altında `effective_from: immediately` ile ve `Use above the Studio plan in ` ile başlayan bir açıklamayla tam olarak 1000 sentlik bir tahsilat bekler.
8. İadeler: bir `transaction.completed` olayı işlem id'sini tahsilat satırına bağlar. `pending_approval` durumundaki bir `adjustment.created` iadesi hiçbir şeyi değiştirmez (`refunded_cents` 0); `adjustment.updated` `approved` 400 yapar; sonradan gelen eski bir `pending_approval` kopyası bunu geri almaz; panel `refundedCents` 400 gösterir.
9. Bir doların altı bekler: 2 milyon çalıştırma daha (40 sent) 7 s içinde tahsil edilmez. Limiti aşınca: 500 milyon çalıştırma daha yalnızca 25 dolarlık limite kadar kalanın tahsil edilmesine yol açar (15 dolar, 1500 sent) ve panel tahsilatı `charged` ve `overage.reached` true olarak gösterir.
10. Limite ulaşıldı: oyuncu kaydı hâlâ çalışır, ama bir oyuncu token'ıyla `/api/cache/set` 403 `overage_limit` verir ve geliştirici bir `overage_limit` maili alır. İki limiti de 100000'e çıkarmak cache'in tekrar çalışmasını sağlar (döngü fark ettikten sonra). Haftalık bakış (`overage_weeks.next_at`) bir saat ileri itilir, böylece aşağıdaki iptal tahsilatı yapan olur.
11. İptal önce borçlu olunanı tahsil eder: 100 milyon çalıştırma daha sonra `/cancel`, sahtenin önce `("charge", sub)` sonra `("cancel", sub)` görmesine yol açar ve son `overage_charges` satırının nedeni `cancel` ve tutarı 10540 sent olur (toplam 762 milyon çalıştırma 150.40 dolarlık kullanımdır, kredinin 130.40 üstünde, 25'i zaten tahsil edilmiş). Aşımı olmayan bir hesabın (`sub_owner`) tahsilatı yoktur.
12. Solo (abonelik yok): 2 dolarlık kredi bir oyunun kullanabileceği her şeydir; abonelik olmadan bir limit hiçbir şeye izin vermez (`overage.chargeable` false); 20 milyon çalıştırmadan sonra cache 403 verir.
13. Kaybolmuş haber: dönemi 2 gün önce bitmiş ve Paddle'ın iptal ettiği bir abonelik, sunucu Paddle'a kendisi sorarak bulunur, plan `solo` olur. `started_at` ve `period_starts_at` kaydedilir.
14. Tekrar oynatma (replay): sahtede başarısız bir bildirim sunucu tarafından tekrar oynatılır ve bir kez alınır (`paddle["replays"] == ["ntf_lost"]`, 5 s sonra bile).

#### `test_plan_ends(admin, path)`
Ücretli bir plan bittiğinde ne olur (admin gerekir). İç yardımcılar: `me`, `subscribe(email, sub_id)` (bir hesap, ödeme, abonelik ve 3 oyun yapar), `locked_ids`.
- Başarısız ödeme sonra iptal: `past_due` `paymentFailed` ayarlar, kilitli oyun yoktur ve plan `studio`dur; `canceled` planı `solo` yapar, `lockedGames` 2 olur (ücretsiz plan 1 oyuna yer verir, diğer 2 kilitlenir), `lockedByPayment` true olur. Kilitli bir oyun değişiklikleri 423 ile reddeder (`/api/game/loops/create`).
- Admin iptal eder (`/api/admin/users/cancel-plan`): plan `solo` olur, sahte `effective_from: immediately` ile bir iptal alır (abonelik `canceled`), `lockedGames` 2 ve `lockedByPayment` false olur (bildirim bir ödemeyi suçlamamalıdır).
- Bir hesapta iki abonelik (ödemede hesap iki kez yapılmış): ikincisi `live` verir; Paddle birinin iptaline sunucunun artık satmadığı bir fiyatla cevap verirse, cevap saklanamaz ama abonelik yine de burada biter; admin iptali ikisine de ulaşır; ikincisinin geç gelen eski bir olayı onu yeniden başlatmaz.
- Hediye: bir aylık `live` için `/api/admin/users/gift` planı ayarlar; 3 oyun sığar; sonra `plan_gifts` SQL ile geçmişe taşınır ve faturalama döngüsü planı (30 s içinde) `solo`ya geri alır, 2 oyun kilitlenir, bir ödemeye yüklenmez.

#### `test_balance()`
Önceden ödenmiş bakiye ("top-up"). Varsayılanlar: `cents` 0, `stopRegionsCents` 200, `stopGameCents` 50, `amounts` `[1000, 2500, 5000]`. 500 sentin altında veya 1.000.000 sentin üstünde bir top-up `invalid_amount` verir; şartlar olmadan `terms_required` verir. İyi bir 2500 top-up bir `transactionId` (`txn_...`) ve `customerId` (`ctm_...`) döndürür; sahtedeki işlem kullanım ürününe, 2500 tutarına ve müşteriye sahiptir; ödenene kadar bakiye 0 kalır. Bir `transaction.completed` olayı (iki kez gönderilir) 2500'ü bir kez ekler; `balance_topups.fee_cents` ve `earnings_cents` 200 ve 2300 saklar (Paddle'ın tuttuğu). İadeler: pending hiçbir şey almaz, approved 1000 alır (bakiye 1500, `refundedCents` 1000); 1500'lük bir `chargeback` geri kalanı alır (0); bir `chargeback_reverse` onu geri verir (1500). Bir plan üzerinde: Studio ve limitlerle, 160 milyon çalıştırma (kredinin 10 dolar üstü) bakiyeden ödenir (500 kalır), kart tahsilatı olmaz ve panel tahsilatı `fromBalance` true ve 1000 sent ile gösterir. 40 milyon çalıştırma daha (8 dolar) önce 500 bakiyeyi alır ve karttan 300 tahsil eder (`unit_price.amount == "300"`). `balance_entries` içinde `use` kayıtlarının toplamı -1500'dür ve hiçbirinin `topup_id` değeri boş değildir (harcanan her sent geldiği top-up'a bağlıdır).

#### `test_solo_balance()`
Top-up yapan ücretsiz bir `solo` hesap. Duraklar (stops): 100'ün altında `regionsCents` veya 50'nin altında `gameCents` `invalid_amount` verir; regions game'in altındaysa `regions_below_game` verir; (300, 100) kaydedilir. Bakiyesiz `extra-regions` `balance_low` verir. 1000'lik bir top-up'tan sonra `users.spend_rules` JSON'u `account` 900 ve `hard` 1000 gösterir ("Solo may spend its balance less the stop of the game"). `extra-regions` açmak çalışır, `spend_rules.extraRegions` oyunu tutar ve `multiplier` 2'dir, ve `/api/game/rooms/regions?id=` `extraRegions` bildirir. Adım adım çalıştırmalar: 31 milyon çalıştırma, 2 dolarlık kredinin üstündeki 4 doları bakiyeden alır (600 kalır) ve oyun devam eder (`overage.reached` false); 15 milyon daha 3 dolar alır (300 kalır, regions durağı) ve `extraRegions` boş olur (orada yeni bir şey açılmaz ama `multiplier` hâlâ çalışanlar için 2 kalır); 11 milyon daha game durağına ulaşır (`overage.reached` true) ve `hard`, `account`'un üstündedir (kalan, yumuşak bir durma için ödeme yapar). `notices_told` tablosu `balance_low,game_stopped,regions_stopped,spend_fast` olaylarıyla biter (her biri bir kez söylenir) ve `mail_outbox` içinde dört `notice` maili vardır (varsayılan e-posta açık).

#### `test_gifted_balance(admin, path)`
Bir Solo hesabı 10 dolar yükler, sonra admin ona bir aylık Studio verir. Bakiye planın üstünde devam eder: `users.spend_rules` içinde `credit` 2000, `account` 950'dir ve ödenecek bölge yoktur. 135 milyon çalıştırma kredinin üstünde 5 dolar tutar, bunu bakiye öder ve oyun devam eder. Sonra hediye ay içinde geri alınır: kredisi ve çalıştırmaları ay bitene kadar sayılır, bu yüzden hiçbir şey durmaz ve hiçbir şey iki kez alınmaz. Beş milyon çalıştırma daha bir dolar daha alır.

#### `test_balance_after_subscription(admin, path)`
Limiti sıfır olan bir Studio aboneliği ayın içinde biter, sonra hesap 10 dolar yükler. Studio'nun kredisi ay bitene kadar sayılır (`credit` 2000, `multiplier` 1) ve bakiye onun üstündedir (`account` 950). 125 milyon çalıştırma kredinin 3 dolar üstündedir, bunu bakiye öder. Sonra admin bir aylık Studio verir ve kimin ödediği değişmez: `byBalance` true'dur, oyun devam eder ve beş milyon çalıştırma daha bir dolar daha alır.

#### `test_revenue(admin, path)`
Admin gelir sayfası. Admin başlığı olmadan `GET /api/admin/revenue` 404'tür; başlıkla ortam `sandbox`'tır. Önceki testlerden gelen toplamları kontrol eder: planların üstündeki kullanım brüt 1000 ve iade edilen 400; top-up'lar brüt 3500, ücret (fee) 200, kazanç (earnings) 2300, iade edilen 1000; bu ay 3500'ün tamamını tutar; ve tutulan bakiye: `addedCents` 3500, `refundedCents` 1000, `heldCents` = eklenen - iade edilen - harcanan, `accounts` 2. (`test_billing` ve `test_balance` testlerinin daha önce yaptıklarına bağlıdır: sıraya bağımlı.)

#### `test_payment_attacks(admin, path)`
Para üzerinde düşmanca istekler. İç `billing(cookie, route, body, extra, content_type)`.
- On faturalama rotasında cookie yoksa 401 verir (`""`, `/spend`, `/topup`, `/checkout`, `/cancel`, `/portal`, `/extra-regions`, `/stops`, `/limit`, `/game-limit`).
- Yabancı bir `Origin: https://evil.example` 403 verir; bir `text/plain` gövdesi 400 verir.
- Top-up tutarları `2500.5`, `"2500"`, `True`, `-1000`, `0`, `2**63-1`, `None`, `[2500]`, `{"cents":2500}` hepsi 400 `invalid_amount` verir. Float, dize, negatif, `2**62` veya `None` içeren duraklar 400 verir.
- Başka bir hesabın oyunu (büyük harfle yazılsa bile) `/extra-regions` ve `/game-limit` üzerinde 404 verir. Admin rotaları (`/api/admin/revenue`, `/api/admin/payments` GET/POST) doğru admin yolu başlığıyla bile bir geliştiriciye 404 verir.
- Webhook sahteciliği: kurbanın bir top-up işlemi yalnızca imzalı bir olayla eklenir; yanlış sır 401, eski imza 401, imzasız 401 ve kurbanın bakiyesi 0 kalır.
- Bir indirim: 5000'in 1000'i ödendi (indirim 4000) bakiyeye yalnızca 1000 koyar.
- Bildirim ayarları `balance_low.cents` için `5.5`, `1e30`, `-1` 400 verir.
- Harcamadan sonra bir chargeback: 1000'lik bir top-up ve harcanan 4 dolar ile (bakiye 600), 1000'lik bir chargeback -400 bırakır. Sonra `spend_rules.hard == spend_rules.account` (kredinin üstünde bir şey yok) ve `extra-regions` `balance_low` verir.
- Hız limiti (rate limit): art arda 30 top-up en az bir 429 içermelidir.

#### `test_billing_fixes()`
Düzeltilmiş para hataları için gerileme (regression) testleri. İç yardımcılar: `billing(cookie, ...)`, `subscribe(cookie, sub_id, plan, status, price)`, `runs(game, count, months_back)` (bu ay veya daha önceki bir ay için `plugin_usage` içine SQL insert/ekleme), `charges(user_id)` (`transaction_id` değeri `balance:` ile başlamayan `overage_charges` sayısı), `me(cookie)` (kullanıcı id'si).
- Deneme yalnızca bir kez: ilk Studio ödemesi `trial` true ve fiyat `pri_studio_month` taşır. İlk deneme aboneliği iptal edildikten sonra, sonraki ödeme `pri_studio_month_again` kullanır (deneme yok, `trial` false) ve panel teklifi `trial` None gösterir. Denemedeyken deneme fiyatıyla elle açılan bir abonelik hemen aktive edilir (sahte çağrılarda `("activate", sub)`) ve `active` olur. Kartı ödemeyi reddeden ikinci bir deneme hemen iptal edilir ve hesap `solo`'da kalır.
- Yarış (race): aynı anda (thread'lerle) dört iptal aşımı bir kez tahsil eder (bir `overage_charges` satırı, bir `("charge", sub_race)` çağrısı).
- Ayın planı: geçen ay Live'da (bir `plan_history` satırı ile) ve şimdi Studio'da olan, geçen ay 200 milyon çalıştırması olan (Studio'da 38 dolar, kredinin 18 üstü; Live'da 20 dolar, 75'lik kredisinin içinde) bir hesaba tahsilat yapılmaz; `plan_history` en son satır olarak `studio` tutar.
- Kayıp cevaplar: `charge_answer = "lost"` ile tahsilat satırı `unsure` olur ve tekrar gönderilmez (5 s sonra bir tahsilat çağrısı). Satırın `updated_at` değeri 11 dakika geri alındıktan sonra sunucu Paddle'ın işlemlerine sorar, bulur ve onu `txn_` id'si ile `charged` olarak işaretler, hâlâ bir tahsilat çağrısı. Sonra `broken` ile (Paddle tahsilattan önce başarısız oldu) sonraki tahsilat `unsure` olur; 11 dakikalık taşıma ve cevap `ok` sonrası sunucu onu tekrar gönderir ve sahtede her biri bir kez olmak üzere iki tahsilat vardır. `finally` `charge_answer` değerini `ok`a sıfırlar.

#### `test_overage_escapes()`
Planın üstünde kullanılan ödenir ve yalnızca bu sunucunun bir checkout'u plan verir. İç yardımcılar: `billing(cookie, path, body)`, `subscribe(cookie, sub_id, plan)`, `me(cookie)`, `runs(game, count)`, `rules(user)` (hesabın `spend_rules` değeri), `wait_a_week(user)` (haftalık bakışı bir saat ileri alır).
- Daha düşük bir limit: bir hesap yüksek bir limit altında 30 dolarlık çalıştırma kullanır, sonra iki limit de 0 olur ve yeni çalıştırmalar gelir. Haftalık tahsilat, limit düştüğü anda borçlu olunan tutarın tam kendisidir.
- Reddeden bir kart (`charge_answer = "refused"`): bir retten sonra kurallar olduğu gibi kalır; ikincisinden sonra (`updated_at` 2 saat geri alınır) hesap planının üstünde hiçbir şey kullanamaz ve panel `unpaid` gösterir. Aynı kartla `/retry` hiçbir şeyi değiştirmez; iyi bir kartla `unpaid` 0 olur ve limit yeniden çalışır. `finally`, `charge_answer` değerini sıfırlar.
- `uncollectible` bir tahsilatı olan bir hesap (`bounced`) planının üstünde hiçbir şey alamaz. Reddeden bir kartla `/retry` bunu değiştirmez; hiçbir şey söylemeyen bir Paddle ile (`broken`) `asking` true olur ve kurallar kapalı kalır. Sunucu 11 dakika sonra Paddle'a sorunca tahsilat yeniden gider ve limit çalışır.
- Banka: ödenmiş bir tahsilat için `chargeback` içeren bir `adjustment.created` kuralları hemen kapatır, `/retry` onu ödeyemez (`unpaid`, `takenBack`'e eşittir) ve bir `chargeback_reverse` onları yeniden açar.
- Son gün: `cancel_at` 20 saat ilerideyken kurallar planın üstünde hiçbir şeye izin vermez.
- Bu sunucunun açmadığı checkout'lar: başka bir hesabın müşterisini, bilinmeyen bir müşteriyi ya da başka bir müşterinin proof'unu taşıyan bir abonelik 200 alır ama saklanmaz ve hiçbir plan değişmez. Müşterisi kullanılan hesap yine satın alabilir.
- Çağrı sınırı: art arda 25 checkout en az beş 429 verir.

#### `test_trials(admin, path)`
Planlar sayfası Studio'nun denemesini Paddle'daki haliyle gösterir, Live'ın denemesi yoktur. `/api/admin/plans/trial` yalnızca ücretli planları ve boolean'ları kabul eder, bir geliştirici 404 alır ve ödemelerin rotasındaki `trials` reddedilir. Studio'nun denemesini kapatmak: landing teklifi deneme göstermez, ilk ödeme `trial` false ve fiyat `pri_studio_month_again` verir ve yine de başlayan bir deneme aboneliği hemen aktive edilir. Kapatılmadan önce süren bir deneme, başka bir olaydan ve fiyatı olmayan aboneliklere saatlik bakıştan sonra da deneme kalır; o bakış ücretli olanı sorar, onu sormaz. `finally` onu tekrar açar; teklifin yine denemesi vardır.

#### `test_payment_orders(admin, path)`
Olaylar ve tıklamalar her sırada. Ödemesinden önce gelen bir iade, bakiyede yalnızca kalanı bırakır. On iki kez aynı anda bir aboneliğin bitişi ve adminin hediyesi: hediye her seferinde sayılır. On altı kez aynı anda bir ödeme ve iadesi, bir top-up ve karttan bir tahsilat için: hiçbir iade kaybolmaz. Bir hesabın iki aboneliği: `GET /api/billing` iyi olanı ve diğerini gösterir, iptal ikisini de bitirir, geri almak gösterileni ya da isteğin adını verdiğini tutar. İptal edilen bir denemeden hiç tahsilat yapılmaz, ilk abonelik denemesini korur, sonraki bir deneme etkinleştirilir.

#### `test_payments_switched(admin, path)`
Ödemeler kapanır, açılır, yine kapanır ve açılır, bir anda üç kez de. Kapalıyken 80 dolar kullanan bir hesap borçsuz ve bütün kredisiyle başlar, yüklediği bakiye kalır ve yalnızca sonraki kullanım ödenir; ayın eğrisi ve örnekleri aynısını sayar. Aradan önce on dolar borcu olan, sonrasında tam o kadar borçludur ve bir kez tahsil edilir. Admin bir planı ödemeler geri gelir gelmez bitirir: önceki borç onunla tahsil edilir. Bir Solo ayı, sonraki bir planın kartından hiç tahsil edilmez. Kapalıyken bir game jam'in katılımcılarına bakiye verilemez. `billing_spans.started_at` değerini bekler.

#### `test_paddle_hangs(admin, path)`
Testlerin Paddle'ı çağrıları alır ve hiçbir şey söylemez (`paddle["answering"]` temizlenir, `paddle["holding"]` tuttuğu yoldur). Herkese açık fiyatlar için kırk istek, dört saniye içinde fiyatlarla birlikte tutulanlarla, hiçbiri yoksa fiyatsız cevaplanır; o sırada bir hesaba hizmet verilir ve fiyatlar Paddle ile geri gelir. Sonra aynı anda on top-up: üçü bekler, yedisi hemen 503 `paddle_busy` alır ve diğer herkese hizmet verilir.

#### `test_payment_links(admin, path)`
Elinde bir bağlantı olan birinin gördüğü hâliyle `GET /api/billing/link`. Bir işlemin id'si olmayan hiçbir şey testlerin Paddle'ına ulaşmaz. Başarısız olmuş bir yenileme, kimin olduğunu e-postanın ilk harfiyle, sahibine ise onun olduğunu söyler ve otuz saniye boyunca Paddle'a bir kez sorar. Ödenmiş ve iptal edilmiş olanlar bunu söyler. Custom data'sı bir kurbanın adını veren bir işlem yine de müşterisinin hesabını gösterir; bir tarayıcının bizim olmayan bir müşteri için yaptığı açılmaz. Sandbox ve production karışmaz, kapalı ödemeler hiçbir şey açmaz, Paddle'ın sözleri logda kalır. Paddle takılıyken iki kişi bekler, üçüncüsü hemen 503 duyar ve giriş yapmış biri yine satın alır. Bir adres dakikada on, bütün yabancılar birlikte otuz kez bakabilir. Ondan sonra yeni biri yine tek bir bağlantı açar, toplamda otuz kez daha; aboneliği olan bir hesabın ise kendi hakkı vardır.

#### `test_payments_of_many(admin, path)`
Kullanımı olan 1500 hesap: ödemeleri kapatıp açmak saniyeler içinde cevaplanır, hesaplar ölçülürken sunucu herkese cevap verir ve o zamana kadar kullandıklarının fiyatı yoktur. Sonra sunucu her birinin kurallarını yazarken farklı anlarda silinirler ve sunucu çalışmaya devam eder.

#### `test_payments_on_servers(admin, path)`
ScyllaDB ister. Sürekli istek alan bir Solo oyunu ve kartı olan bir hesabın oyunu bir node'dadır; ScyllaDB, main için (`proxies["scylla"]`) ve node için (kendi `FaultProxy`'si) kesilir. Main ona ulaşamazken ödemeler durur ve başlar: adminler ikisini de duyar, oyun hiç 403 vermez, aradaki kullanımın fiyatı yoktur ve önceki on dolar borçtur. Node bir değişim boyunca kesilir ve kullanımını sonra söyler: ücretsizdir ve o zamana kadar `waiting` node'un adını taşır. Oyunun ilk bölgesi değişir: ücretsiz kullanım, iki kat sayılan bir bölgede de bir şey tutmaz. Ondan sonraki kullanım ödenir.

#### `class UseOfMember`, `test_use_of_members(admin, path)`
ScyllaDB ister. `UseOfMember`, tek bir hesabın kullanım satırlarını kendisi yazan, testin oynadığı bir sunucudur: şimdiki bir sürüm gibi imzalı (`signs`) ya da 1.18 gibi imzasız (`tells`). İki kez 1.18'e döner ve ileri gelir, açık olan en eski ayı söyler, unutulur ve eski satırları dururken aynı adla yeniden katılır, sonra yine geri ve ileri gider: her çalıştırma bir kez sayılır, panel ve limitler yeniden katılmasından önceki kullanımı bilir.

#### `test_use_of_two_rows(admin, path)`
ScyllaDB ister. Loop çalıştırmış bir sunucu unutulur, onun adıyla katılan yalnızca okuma yapar ve 1.18'e döner: ScyllaDB'deki loop satırı öncekine aittir ve bir kez sayılır. Planın içindeki çalıştırmalar ikisinde birlikte ücretsizdir.

#### `test_use_that_waits_with_scylla(admin, path)`
ScyllaDB ister. Bir üye katılır ve hiçbir şey söylemez, kimsenin ScyllaDB adresini vermediği bir sunucu gibi: adminler ne zamandan beri olduğunu duyar. Sonra altı yüz doları `usage_apart` içinde bekler ve üye aynı sayıları ScyllaDB'ye söyler: hiçbir faturada ve limitte değildirler, admin attıktan sonra da; üstüne gelen sayılır. Sonra üye hiçbir şey söylemez ve adminler bunu duyar.

#### `test_use_counted_twice(admin, path)`
ScyllaDB ister. Main, 1.19.0'ın iki kez saydığı bir satırla ve gossip sunucudan hiçbir şey duymazken başlar: sürümü bilinene kadar hiçbir şey değişmez, sonra iki kez gelen gider. Şimdiki bir sürümde olup görülenden azını söyleyen bir sunucuda sayılmış olan kalır.

#### `test_prices(admin, path)`
`PlansPage` ile Studio için başka bir kod ve geri dönüş. İlk başlangıç env dosyasındaki kodları, Paddle'ın onlar için aldığı tutarla birlikte almıştır. Önceki yol (`/api/admin/payments` üzerinde `sell`) 400 alır ve hiçbir şeyi taşımaz. Arşivlenmiş, yenilenmeyen ve bilinmeyen bir kod `price_not_sold`, tutarı başka ya da denemesi olan bir ikiz `price_not_same` verir. Sonra daha ucuz bir Studio (3900): landing onu hemen gösterir, bir ödeme `pri_studio_month_new` satar, admin bir mail alır. Eski kodda `past_due` olan bir abonelik yine kabul edilir, Studio'yu korur ve sayfası ödediği 4900'ü gösterir. `finally` ilk kodu yeniden kaydeder, o kendi planına geri dönebilir.

### `Ansekai/backend/tests/e2e/clients.py` — test istemcileri: mühürlü TCP ve UDP linkleri, WebSocket istemcisi, ML-KEM yardımcısı, limit yardımcıları

Test değildir. Diğer takımların (çoğunlukla `connections.py`, ayrıca `games`, `players`, `realtime`, `server_code`) `from clients import *` ile içe aktardığı küçük istemciler ve yardımcılar. Self protokolünü bir SDK'nın yaptığı gibi konuşurlar. Self protokolü paketi şöyledir: `1` (sürüm baytı), 16 bayt oturum id'si, 8 bayt big-endian sayaç (25 baytlık başlık), sonra mühürlü (şifreli) gövde. Nonce 4 sıfır bayt artı 8 baytlık sayaçtır ve başlık doğrulanmış veridir (AAD). Gövde bir tür baytı, 4 baytlık bir mesaj id'si ve bir JSON metnidir. Görülen türler: 1 = istek (request), 2 = cevap (response), 3 = push (sunucudan istemciye, mesaj id'si 0), 4 = probe (sunucu yeni bir adresi kontrol eder), 5 = probe cevabı.

#### `aead_for(encryption, key)`
Bir oturumun sahip olduğu şifreleme adı için şifre nesnesini döndürür: `chacha20_poly1305` `ChaCha20Poly1305` verir; `aes_256_gcm` `AESGCM` verir; `aes_128_gcm` anahtarın ilk 16 baytıyla `AESGCM` verir; `aes_256_gcm_siv` ve `aes_128_gcm_siv` `AESGCMSIV` verir; diğer her şey (ARIA) `Aria(key)` verir.

#### `class Aria`
ARIA-256-GCM için bir yedek, çünkü Python `cryptography` paketinde yoktur. `libcrypto.so.3` dosyasını `ctypes` ile yükler (sınıf özniteliği `library`) ve OpenSSL EVP fonksiyonlarını çağırır. Yapıcı anahtarı saklar, kullandığı her EVP fonksiyonu için `restype` ve `argtypes` ayarlar ve `ARIA-256-GCM` şifresini getirir. Metotlar:
- `encrypt(nonce, data, aad)`: init, AAD'yi besler, şifreler, bitirir, 16 baytlık etiketi (tag) alır (kontrol kodu `0x10`), şifreli metin + etiket döndürür.
- `decrypt(nonce, sealed, aad)`: etiketi son 16 bayttan ayarlar (kontrol `0x11`), AAD'yi besler, çözer ve `check(status == 1, "aria tag")` etiket yanlışsa çalışmayı başarısız kılar. Düz baytları döndürür.
Yan etkiler: çağrı başına bir OpenSSL cipher context'i ayırır ve serbest bırakır. Uç durum: ARIA etkin bir sistem `libcrypto.so.3` gerektirir.

#### `class Link`
Self protokolünün bir oyun istemcisinin temel sınıfı. Yapıcı, `/api/link/session` çağrısının döndürdüğü oturum JSON'unu (`sessionId`, `key`, `encryption`) alır ve `id`, `key`, `aead`, `counter` (0'dan başlar), `message` (mesaj id sayacı) ve `pushes` (alınan push'ların listesi) değerlerini tutar.
- `seal(kind, message_id, text, counter=None)`: sayacı artırır (veya tekrar oynatmaları (replay) test etmek için verileni kullanır) ve başlık + mühürlü gövdeyi kurar.
- `unseal(packet)`: `b"\x01" + 3 sıfır bayt + counter` nonce'ını kullanarak çözer (not: nonce'ın ilk baytı sunucudan gelen paketler için 1, istemciden gelen paketler için 0'dır), türün 2, 3 veya 4 olduğunu kontrol eder. Bir probe (tür 4) aynı gövdeyle tür 5 gönderilerek cevaplanır (bir SDK gibi) ve `(0, None)` döndürür. Bir push (tür 3) mesaj id'si 0 olmalıdır; JSON'u `pushes` içine eklenir ve `(0, None)` döndürür. Bir cevap `(message id, JSON)` döndürür.
- `request(method, params, token)`: `message` değerini artırır ve `method`, `params` ve `token` içeren `(id, JSON text)` döndürür.
Alt sınıflar `send` tanımlamalıdır.

#### `class UdpLink(Link)`
UDP üzerinden bir link. Yapıcı, 0.25 s zaman aşımıyla `127.0.0.1:UDP_PORT` adresine bağlı bir UDP soketi açar. `send` bir datagram gönderir. `receive` 2048 bayta kadar okur ve unseal eder. `call(method, params, token)` isteği 40 kereye kadar gönderir (UDP paket kaybedebilir); her yeniden denemede `seal` çağrılır, yani her deneme yeni bir sayaçla ve aynı mesaj id'siyle yeni bir pakettir. O mesaj id'sine sahip bir cevap gelince durur, aksi halde `check(False, "udp answers")` ile başarısız olur. `wait_push` bir push için 40 kereye kadar yoklar ve onu döndürür.

#### `class TcpLink(Link)`
`127.0.0.1:TCP_PORT` adresine TCP üzerinden bir link (zaman aşımı 5 s). Paketler 4 baytlık big-endian bir uzunlukla çerçevelenir. `send` uzunluk + paketi yazar; `read(size)` tam olarak `size` bayt okur (bağlantı kapandıysa `b""` döndürür); `receive` bir çerçeve okur ve unseal eder; `call` bir istek gönderir ve cevap id'si eşleşene kadar alır (aradaki push'lar saklanır); `wait_push` bir push olana kadar alır.

#### `class Socket`
Bir tarayıcı gibi çerçevelerini maskeleyen bir WebSocket istemcisi. Yapıcı `Socket(key, port=None, wrap=False, module=None, ticket=None)`: `127.0.0.1:port or PORT` adresine bağlanır, isteğe bağlı olarak doğrulama kapalı TLS ile sarar (`wrap=True`), sonra `/api/socket?ticket=<ticket>` veya `/api/socket?key=<key>` adresine (artı `&module=<module>`) bir HTTP upgrade gönderir, cevap başlığını okur ve `status` (int) ile `head` (metin) saklar. Metotlar:
- `frame(opcode, payload, last=True, masked=True)`: doğru uzunluk kodlamasıyla (7 bit, 16 bit veya 64 bit) ve maskeliyse rastgele bir maskeyle bir WebSocket çerçevesi kurar; `masked=False` testlerin yasa dışı maskesiz bir çerçeve göndermesine izin verir.
- `read(size)`: bir tampondan artı sokettten tam olarak `size` bayt okur; kapanışta `ConnectionError` fırlatır.
- `read_frame()`: `(opcode, payload)` döndürür.
- `read_text()`: bir metin çerçevesi (opcode 1) gelene kadar çerçeve okur ve JSON'u ayrıştırır; diğer çerçeveler ping/pong (9, 10) olmalıdır, aksi halde `check` başarısız olur.
- `call(method, params, token)`: `{"id", "method", "params", "token"}` gönderir ve aynı `id` ile bir mesaj gelene kadar okur; `event` anahtarlı mesajlar `events` içine kaydedilir; `reply` döndürür.
- `wait_event()`: kaydedilmiş bir olayı çıkarır veya bir tane okur.
- `quiet(seconds=0.2)`: o sürede hiçbir şey gelmezse true (not: bir çerçeve geldiğinde `read_frame()[0] is None` asla doğru değildir, yani yalnızca zaman aşımında True döner; çerçeve gelirse False döner). 5 s zaman aşımını geri yükler.
- `closed()`: bir close çerçevesi (opcode 8) gelirse veya bağlantı kapanırsa ya da zaman aşımına uğrarsa true.

#### `open_link(key, body=None)`
Güvenli tabanda (HTTPS `SECURE_BASE`, TLS portu) `X-Ansekai-Key` başlığında oyun anahtarıyla (`extra=key`, yani `key` bir başlık dict'idir) ve isteğe bağlı bir gövdeyle `POST /api/link/session` çağırır; 201'i kontrol eder ve ayrıştırılmış oturum JSON'unu döndürür. Bir `UdpLink` veya `TcpLink` oluşturmadan önceki ilk adımdır.

#### `class CliKem`
Python kütüphanesinde olmayan bir anahtar boyutuyla (ML-KEM-512) ML-KEM (kuantum sonrası anahtar değişimi), bu yüzden özel anahtarı `openssl` komut satırı aracı tutar. Yapıcı `CliKem(folder, algorithm, public_size)`: `<folder>/<algorithm>.pem` içine `openssl genpkey -algorithm <algorithm>` çalıştırır, sonra `openssl pkey -pubout -outform DER` çalıştırır ve son `public_size` baytı ham açık anahtar olarak tutar. `decapsulate(ciphertext)` onu `<folder>/wrapped` içine yazar, `openssl pkeyutl -decap` çalıştırır ve paylaşılan sırrı `<folder>/secret` içinden döndürür. Yan etkiler: klasörde dosyalar ve alt süreçler.

#### `kem_link(key, private, public)`
Kuantum-güvenli link kurulumunu yapar: `{"publicKey": <hex>}` ile bir link açar, paylaşılan sırrı almak için `private(ciphertext)` çağırır, sonra gerçek anahtarı HKDF-SHA256 ile türetir (uzunluk 32, salt = oturumdan gelen anahtar, info `b"ansekai link key"`) ve `key` değeri türetilmiş anahtarla değiştirilmiş oturum dict'ini döndürür. `private`, `CliKem.decapsulate` gibi bir fonksiyon veya bir `cryptography` özel anahtarının decapsulate'idir.

#### `set_limits(owner, game_id, **limits)`
Bir oyunun `auth` modülünün hız limiti ayarlarını `POST /api/game/limits` ile kaydeder: gövde `{"gameId", "module": "auth", "limits": {"rules": [], "allow": [], "block": [], ...limits}}`; 200'ü kontrol eder.

#### `rule(scope, window, requests, block)`
Tek bir limit kuralı dict'i döndürür: `scope`, `windowSeconds`, `maxRequests`, `blockSeconds`.

#### `udp_from(source, session)`
Bir `UdpLink` yapar ve soketini, sunucuya bağlanmadan önce verilen yerel kaynak adresine bağlı (`bind((source, 0))`) bir soketle değiştirir. Başka bir adresten gelen linkleri test etmek için kullanılır (sunucu yeni bir adresi kontrol etmek için bir probe gönderir).

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| ctest `e2e` zaman aşımı | 900 s | Tüm e2e takımı 15 dakika içinde bitmelidir |
| `SLOT` | env `E2E_SLOT`, varsayılan 0 | Yan yana çalışan koşuların her biri bir tane alır: aşağıdaki portlar slot başına 100 artar, veritabanları, keyspace ve anahtar dosyası `_1`, `_2` ... ile biter |
| `PORT` / `GOOGLE_PORT` / `TLS_PORT` / `TCP_PORT` / `UDP_PORT` | 4100 / 4101 / 4102 / 4103 / 4104 | Sunucu HTTP, sahte Google, HTTPS, TCP link, UDP link (`harness.py` içinden, slot 0'ın sayıları) |
| `GOSSIP_PORT`, `SMTP_PORT`, `PEER_PORT`, `PADDLE_PORT` | 4105, 4106, 4107, 4108 | Node gossip, sahte mail sunucusu, eşler arası (peer) çağrılar, sahte Paddle |
| `ALERTS_PORT` | 4109 | Sahte Discord/Telegram |
| `AMAZON_PORT` | 4149 | Sahte Amazon SES, `amazon.py` içinde |
| `DATABASE_PROXY_PORT`, `SCYLLA_PROXY_PORT` | 4117, 4118 | PostgreSQL ve ScyllaDB önündeki hata proxy'leri |
| `SCYLLA_PORT` | 9142 (env `E2E_SCYLLA_PORT`) | Geliştirme ScyllaDB konteyneri portu |
| `E2E_NO_SCYLLA` | env | ScyllaDB olmadan sunucular kullanımı main üzerinden paylaşır, logları kendileri tutar; ona ihtiyaç duyan testler atlanır |
| `SLOWER` | env `E2E_SLOWER`, varsayılan 1 | Sanitizer ile derlenmiş sunucu birkaç kat yavaş çalışır, tutması gereken süre bununla çarpılır; `backend-ci.sh` TSan ve ASan için 3 verir |
| `E2E_ONLY` | env | Bir testi adıyla seçer |
| `ANSEKAI_STATUS_MINUTE` | 1 | Durum testlerde her saniye sayar |
| `ANSEKAI_ADMIN_SECOND_STEP` | false | Test admini ikinci adımsız girer |
| `ANSEKAI_SECRET_KEY_FILE` | geçici klasördeki dosya | Testlerde veritabanındaki sırları kilitleyen anahtar |
| `ANSEKAI_GUEST_SWEEP` | 1 | Boştaki misafirler her tick'te kaldırılır |
| `ANSEKAI_KEEP_DELETED` | 0 | Silinen dosyaların baytları sonraki süpürmeyle gider |
| `ANSEKAI_FILE_CHECK` | 5 | Dosyalar 5 saniyede bir veritabanıyla karşılaştırılır |
| `ANSEKAI_CACHE_MEMORY` | 3 (MB) | Testler doldurabilsin diye küçük cache |
| `ANSEKAI_ALERTS_EVERY` | 2 | Uyarı döngüsü periyodu, saniye |
| `ANSEKAI_BILLING_USAGE_EVERY` / `CHECK_EVERY` / `WEEK` | 2 / 2 / 3 | Testler için kısaltılmış faturalama döngüsü zamanlamaları |
| `ANSEKAI_SPEND_CHECK_EVERY` | 1 | Harcama gözcüsü periyodu |
| `ANSEKAI_ROLLOUT_CHECK` | 1 | Rollout kontrol periyodu |
| `WEBHOOK_SECRET` | `pdl_ntfset_test_secret` | Paddle webhook sırrı |
| Kod taşıyan mailler | bir kod yaşarken (10 dk) amaç başına 5 | Sonraki ticket'lar mail göndermez, en yeni mailin kodunu alır |
| Yanlış kodlar | 5 | Sonra ticket ölür (410) |
| Avatar limiti | 256 KiB'ın altı (256 KiB'lık gövde 413 verir) | En büyük resim boyutu |
| Görünen ad | 1 ile 80 karakter | 81 `invalid_name` verir |
| Parola | en az 8 (kısa başarısız olur), en çok 128 | 129 başarısız olur (kesin minimum belirsiz: test `short` kullanır) |
| Top-up | 500 ile 1.000.000 sent | Aksi halde `invalid_amount` |
| Varsayılan duraklar | regions 200, game 50 sent | Minimumlar 100 ve 50 |
| Belirsiz tahsilat bekleme süresi | 11 dakika | Sonra sunucu belirsiz bir tahsilatı Paddle'a sorar |
| Webhook yaşı | bir saat önceki reddedilir | Tekrar oynatma (replay) koruması |

## Isıran şeyler

- Sıra bağımlılığı: `PLAN` sırası önemlidir. `test_revenue`, `test_billing` ve `test_balance` testlerinin ürettiği toplamları okur. `needs="admin"` olan adımlar `website.test_setup` testinin önce çalışmasına ihtiyaç duyar; `pick` onu otomatik ekler, ama yalnızca ortadaki bir testi adıyla çalıştırmak ihtiyaç duyduğu her şeyi çalıştırır, öncesindeki her şeyi değil.
- Başarısız bir `check` hemen `sys.exit(1)` çağırır, yani sonraki testler asla çalışmaz ve `main` içindeki `finally` temizlik yapar. Node başlatan veya paylaşılan durumu değiştiren testlerin içinde bir `try/finally` onu geri yükler (bkz. `test_alerts`, `test_billing_fixes`, `test_trials`, `test_prices`).
- Sahte Paddle'daki (`paddle` dict) paylaşılan durum tüm çalışma boyunca yaşar; testler sıra hakkında iddia (assert) etmeden önce `paddle["calls"]` gibi listeleri kendileri temizler.
- `Step.needs` saklanan değeri `*` ile açar, bu yüzden bir `gives` testi bir tuple veya liste döndürmelidir.
- Zamana dayalı testler, ortam değişkenleriyle kısaltılmış arka plan döngüleri üzerinde uyku (sleep) ve `wait_until` kullanır. Sunucuda bir döngünün periyodunu değiştirirseniz, `billing.environment()` veya `alerts.environment()` içindeki ilgili değişkeni de değiştirin.
- `test_accounts` içindeki zamana dayalı kontrol (alınmış bir e-posta, boş olanın yarısından fazla sürmelidir) çok yoğun bir makinede kararsız (flaky) olabilir.
- Bir kod yaşarken (10 dakika) bir adrese aynı amaçtan en fazla beş mail gider; `test_codes`, sonraki testler temiz başlasın diye `email_codes` tablosunu SQL ile temizler. Aynı adres için daha çok kod isteyen bir test yeni mail olmadan ticket alır, `new_code` da boşuna bekler.
- Panel sır başlığı: `call()` her zaman `PANEL` ekler. Ham soket ya da doğrudan `urllib` kullanan bir test (`test_order`, `test_profile` içindeki `raw`, `send_event`) `PANEL` başlıklarını kendisi eklemelidir, aksi halde sunucu bir yabancıya cevap verir gibi cevap verir.
- Bu projede bir migration yalnızca eklemeli (append-only) olur: yazılmış birini asla düzenlemeyin. (Projenin kuralı; SQL ile satır ekleyen testler için önemlidir: bunlar `plugin_usage(game_id, month, runs)`, `overage_weeks`, `plan_history`, `plan_gifts`, `billing_subscriptions` gibi sütun adlarına dayanır; bir sütun yeniden adlandırılırsa bu testler başarısız olur.)
- `Link.unseal` sunucu paketleri için nonce baytı olarak `1` kullanır; farklı bir değer tüm link testlerini bozar.
- `UdpLink.call` 0.25 s zaman aşımlarıyla 40 kereye kadar yeniden dener, en kötü durumda yaklaşık 10 s.
- e2e testi `localhost` üzerinde `postgres` kullanıcısına güvenen bir PostgreSQL'e, `openssl`'e, PATH üzerinde `dropdb`/`createdb`/`psql`'e ve (ağ testleri için) ScyllaDB konteynerine ihtiyaç duyar.
- `auth_test.cpp` içindeki `env_file_is_read` testin geçerli klasörüne bir dosya yazar; yüklemeden sonra onu siler.

## Nasıl değiştirilir

1. Yeni bir C++ birim testi ekleme: `Ansekai/backend/tests/my_test.cpp` dosyasını kendi `main()` fonksiyonu ve `ANSEKAI_CHECK` makrosuyla oluşturun (kopyalayın), sonra `CMakeLists.txt` dosyasına `ansekai_add_test(my_test my_test.cpp)` ekleyin. `ctest -R my_test` ile çalıştırın.
2. Mevcut bir birim testine kontrol ekleme: `auth_test.cpp` veya `billing_test.cpp` dosyasının anonim namespace'ine bir fonksiyon ekleyin ve onu `main()` içinden çağırın (`main` içinde çağrılmayan bir fonksiyon asla çalışmaz).
3. Yeni bir e2e testi ekleme: doğru takım dosyasına (örneğin `e2e/billing.py`) `def test_xxx(...)` yazın, sonra önkoşullarının zaten doğru olduğu noktada `e2e/__main__.py` içindeki `PLAN` listesine `Step(billing, billing.test_xxx)` ekleyin. Admin cookie'sine ve yoluna ihtiyaç duyuyorsa `needs="admin"` ekleyin (fonksiyon o zaman `(admin, path)` alır). Dakikalar sürüyorsa ve yalnızca istenince çalışmalıysa `named=True` ekleyin.
4. Yeni bir e2e takım dosyası ekleme: `from harness import *` ile `e2e/mysuite.py` oluşturun, `__main__.py` içinde içe aktarın ve adımlarını `PLAN` içine ekleyin. Sunucu ayarlarına ihtiyaç duyuyorsa bir dict döndüren bir `environment()` fonksiyonu ekleyin ve `main()` içinde `billing.environment()` yanında birleştirin.
5. Yeni bir sahte dış servis ekleme: `Receiver` (alerts) veya `FakePaddle` (billing) gibi bir handler sınıfı yazın, bir daemon thread başlatıp sunucuyu döndüren bir `start_...()` fonksiyonu yazın, onu `main()` içinde çağırın ve `finally` içinde kapatın, ve URL'sini `environment()` ile sunucuya geçirin.
6. Yeni bir link şifrelemesini test etme: `clients.py` içindeki `aead_for` fonksiyonuna, `encrypt(nonce, data, aad)` ve `decrypt(nonce, sealed, aad)` metotlarına sahip bir nesne döndüren ve sunucunun `session["encryption"]` içine koyduğu adla eşleşen bir durum ekleyin.
