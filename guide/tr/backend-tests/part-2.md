# backend-tests — bölüm 2: bağlantılar, içerik, hata durumları, fuzz, oyunlar, Kumi ve harness için e2e testleri

## Bu bölüm nedir

Ansekai bir oyun backend'idir: oyun geliştiricilere hesap, oyuncu girişi, veri saklama, odalar, eklentiler (plugin) ve daha fazlasını veren bir C++ sunucusudur. Tsunagi onun io_uring tabanlı ağ motorudur. "main" ilk sunucu sürecidir; "node" main'e katılan başka bir sunucudur, "home" ise bir oyunun üzerinde yaşadığı node'dur. Buradaki dosyalar Python ile yazılmış **uçtan uca (end-to-end, e2e) testlerdir**. Gerçek sunucu programını başlatır, gerçek ağ üzerinden (HTTP, HTTPS, TCP, UDP, WebSocket) onunla konuşur ve cevapları kontrol ederler. Dosyalar `Ansekai/backend/tests/e2e/` içindedir.

Bu bölüm on üç dosyayı kapsar: ortak taban (`harness.py`), oyuncu bağlantısı ve limit testleri (`connections.py`), içerik (`content.py`), oyunlar ve oyuncular (`games.py`), Kumi grafikleri (`kumi.py`, `kumi.mjs`), arıza testleri (`faults.py`, `faultproxy.py`), rastgele istek gönderen bir saldırgan (`fuzz.py`) ve oyunların mailleri (`game_mail.py`, `mailserver.py`, bizim adreslerimiz için de `ready_mail.py`, `amazon.py`). Aşağıda kullanılan kelimeler: **link** (bağlantı), bir oyun istemcisi ile sunucu arasındaki doğrudan şifreli TCP veya UDP kanalıdır ve önce HTTPS üzerinden açılır; **modül** bir oyunun kendi ayarları (mode, delivery, encryption, key exchange, limitler) olan tek bir özelliğidir (auth, data, content...); **plugin** sunucuda çalışan Luau kodudur; **Kumi** bir grafik çizip onu Luau'ya derleyen görsel programlamadır; **oda (room)** sunucuda yaşayan canlı bir maçtır; **loop** bir zamanlayıcıyla çalışan plugin'dir; **Kura** nesne deposudur (dosyalar).

Buradaki her test fonksiyonu hiçbir şey döndürmez. Kötü bir sonuçta `check(False, name)` çağırır; bu da `FAILED in <test>: <name>` yazdırır ve tüm çalıştırmayı 1 koduyla bitirir. Yani tek bir başarısız kontrol her şeyi durdurur.

## Başından sonuna nasıl çalışır

Çalıştırıcı `__main__.py`'dir (bu bölümde olmayan başka bir dosya). `Step(module, function)` kayıtlarından bir liste kurar ve sırayla çalıştırır. Sıra önemlidir, çünkü sonraki testler önceki testlerin durumunu kullanır. grep ile bulunan çağıranlar:

```
__main__.py
  start fake Google (FakeGoogle), fake SMTP (FakeSmtp), fake Amazon (FakeAmazon)
  proxies["database"] = FaultProxy(4117 -> 5432 PostgreSQL)
  proxies["scylla"]   = FaultProxy(4118 -> ScyllaDB)
  server binary runs, talks to the DB through those proxies
  Step games.test_games, test_game_limit_race, test_modules, test_players
  Step connections.test_tls, test_links, test_link_new_address, test_limits
  Step games.test_sdk_access
  Step connections.test_exclusive_connections
  Step content.test_content, test_content_module, test_content_storage
  Step game_mail.test_game_mail_*   (beside content, test_game_mail_nodes with the network tests)
  Step ready_mail.test_ready_mail_* (after them, test_ready_mail_nodes with the network tests)
  Step kumi.test_kumi
  Step faults.test_database_outage, test_slow_statement, test_refused_upload, test_scylla_outage, test_silent_player, test_main_restart_keeps_regions,
       test_start_waits_for_database, test_migrations_wait, test_file_limit
  Step fuzz.test_network_fuzz   (only when named: "... fuzz")
  Step faults.test_disk_full, then faults.test_main_crash  (last: main becomes another process)
```

Tipik bir testin şekli: bir hesap aç (`new_account`), ona plan ver (`give_plan`), oyun oluştur (`create_game`), API anahtarını oku (`game_detail(...)["apiKey"]`), sonra sunucuyu `X-Ansekai-Key` başlığındaki anahtarla çağırıp durum kodlarını karşılaştır.

## Dosyalar

### `Ansekai/backend/tests/e2e/harness.py` — her e2e dosyasının ortak tabanı

Bu alet çantasıdır. Diğer test dosyaları `from harness import *` yapar. Port numaralarını, iki sahte dış sunucuyu (Google ve SMTP posta), HTTP çağırıcı `call`'ı, hesap ve oyun yardımcılarını, SQL yardımcılarını ve ek node'ları başlatan fonksiyonları içerir. Kendi başına hiçbir şey başlatmaz. Dosyanın üstünde sadece import'lar vardır (base64, hashlib, ssl, subprocess, `cryptography` şifreleri vb.).

#### Portlar ve sabitler

- `SLOT` (env `E2E_SLOT`, varsayılan 0) ve `SUFFIX` (boş ya da `_1`, `_2` ...): yan yana çalışan koşuların her biri kendi slotunu alır. `PORT`, `4100 + 100 * SLOT`'tur ve takımların diğer bütün portları ondan sayılır; veritabanları, keyspace ve anahtar dosyası bu ekle biter. Bu rehberdeki sayılar slot 0'ındır.
- `PORT` 4100 main HTTP. `GOOGLE_PORT` 4101 sahte Google. `TLS_PORT` 4102 HTTPS. `TCP_PORT` 4103 ve `UDP_PORT` 4104 link portları. `GOSSIP_PORT` 4105 üyeler arası gossip. `SMTP_PORT` 4106 sahte posta sunucusu. `PEER_PORT` 4107 üyeden üyeye çağrılar (TCP ve QUIC). `PADDLE_PORT` 4108 sahte Paddle (ödemeler gerçek Paddle'a asla ulaşmaz). `DATABASE_PROXY_PORT` 4117 ve `SCYLLA_PROXY_PORT` 4118: sunucu PostgreSQL ve ScyllaDB'ye proxy'ler üzerinden bağlanır, böylece arıza testleri onları bozabilir.
- `proxies`: çalıştırıcının `"database"` ve `"scylla"` `FaultProxy` nesneleriyle doldurduğu sözlük.
- `SCYLLA_PORT` (env `E2E_SCYLLA_PORT`, varsayılan 9142), `SCYLLA_CONTAINER` (env `E2E_SCYLLA_CONTAINER`, varsayılan `ansekai-scylla-dev`), `SCYLLA_KEYSPACE` = `ansekai_test` artı `SUFFIX`, `WITH_SCYLLA` (env `E2E_NO_SCYLLA` ayarlıysa false). Env `E2E_SCYLLA_LOGIN` (`user:password`) giriş isteyen bir küme içindir: `cql` onu kullanır ve `test_scylla_login` çalışır.
- `BASE` = `http://127.0.0.1:4100`, `SECURE_BASE` = `https://127.0.0.1:4102`, `PUBLIC` = `http://public.test`.
- `FRONTEND_SECRET` ve `PANEL`: `X-Ansekai-Frontend` ve `X-Ansekai-Client: 127.0.0.1` başlıkları. Sunucu ziyaretçi adresine yalnızca frontend sırrı doğruysa güvenir, bu yüzden her çağrı bunları varsayılan olarak gönderir (test, bu makinenin paneli "gibi" konuşur).
- `SETUP_TOKEN`: main'in kurulum kodu, `install.sh`'ın yazacağı şey. `SECRET_KEY`: `site_settings` sırlarının kilitlendiği anahtar dosyası (geçici klasörde `ansekai-e2e-secret.key`, `SUFFIX` ile).
- `MAIN_NAME` = `BASE`: üyeler, kendilerine ulaşılan adresle tanınır. `DATABASE` = `ansekai_test` artı `SUFFIX`. `ADMIN` = localhost'ta postgres kullanıcısı için psql argümanları. `CLIENT_ID` = `test-client`. `google_claims`: bir testin sahte Google'ın ID token'ına koyacağı claim'lerle doldurduğu sözlük.
- `NODE_DATABASES`: üç veritabanı adı, `ansekai_test_node1..3` (`_node`'dan önce `SUFFIX`), her test node'u için bir tane.
- `server_environment`: main'in başlatıldığı ortam değişkenlerinin sözlüğü (çalıştırıcı doldurur); main'i yeniden başlatmak veya node başlatmak için tekrar kullanılır.
- `nodes`: testlerin başlattığı node süreçlerinin listesi, bir test başarısız olursa durdurulabilsinler diye.
- `running`: `{"test": ""}`, şu an çalışan testin adı. `check` bunu yazdırır.
- `server_process`: main'in `pid` ve `process` değerlerini tutan sözlük; soak testi, `alive()` ve `restart_main` bunu okur.
- `GOOGLE_KID`, `google_keys`, `google_key_fetches`: sahte Google anahtar kimliği, isme göre RSA anahtarları ve anahtarların kaç kez çekildiği (zamanları).
- `mails`, `mails_lock`, `heartbeats`: sahte SMTP'nin sakladığı postaların listesi, kilidi ve sahte sunucunun aldığı heartbeat yollarının listesi.
- `tls_context`: doğrulaması kapalı bir SSL context (test sertifikası kendi üretimidir).
- `opener`: yönlendirmeleri asla takip etmeyen urllib opener.

#### `jwt(claims)`
`e30.<payload>.signature` biçiminde sahte, imzasız bir token üretir. `FakeGoogle.do_POST` tarafından eski tarz token cevabı olarak kullanılır.

#### `b64url_encode(data)`
Dolgusuz (padding yok) Base64url. Google yardımcıları kullanır.

#### `google_key(name=GOOGLE_KID)`
Sahte Google için 2048 bit RSA anahtarı üretir (bir kez, sonra `google_keys` içinde önbellekler). Anahtar üretimi yavaş olduğu için tembel (lazy) import eder.

#### `google_id_token(claims, kid, signer, alg)`
`kid` (veya `signer`) anahtarıyla gerçek bir RS256 JWT imzalar. Testler, sunucunun kötü token'ları reddettiğini kanıtlamak için başka anahtarlar veya `alg="HS256"` verir. Çağıran: `players.py`.

#### `google_certs()`
Sahte Google'ın JSON anahtar kümesini (JWKS) bayt olarak döndürür (açık anahtarın `n` ve `e` değerleri). `FakeGoogle` bunu `/certs` yolunda sunar.

#### `class FakeSmtp(socketserver.StreamRequestHandler)`
Küçük bir SMTP sunucusu. `reply(line)` bir satır yazar. `handle()` EHLO/HELO, RCPT, DATA, QUIT komutlarını cevaplar ve diğer her şeye "250 OK" der. DATA'da `\r\n.\r\n`'e kadar okur, mesajı ayrıştırır ve `{to, kind, subject, message}` kaydını `mails_lock` altında `mails`'e ekler. `kind`, `X-Ansekai-Mail` başlığından gelir. `__main__.py` tarafından `SMTP_PORT` üzerinde başlatılır.

#### `mail_to(address, kind, seconds=10)`
`address` için `kind` türünde bir posta gelene kadar `mails`'i her 0,2 sn'de bir, en fazla `seconds` süre yoklar; en yeni postayı veya `None` döndürür. Sunucu postayı birkaç saniyede bir bir giden kutusundan (outbox) gönderir, bu yüzden yoklama gerekir.

#### `mail_text(mail)`
Saklanan bir postanın düz metin gövdesini döndürür.

#### `class FakeGoogle(http.server.BaseHTTPRequestHandler)`
Sahte Google. `do_GET`: `/heartbeat` ile başlayan yollar `heartbeats` içine kaydedilir; `/certs` zamanı `google_key_fetches` içine kaydeder ve anahtar kümesini `Cache-Control: max-age=3600` ile cevaplar; diğer her şey boş 200. `do_POST`: OAuth code değişimi; yalnızca `code=good` ve `client_secret=test-secret` çalışır, aksi halde 400; `jwt(google_claims)` ile bir `id_token` cevaplar. `log_message` susturulmuştur.

#### `class NoRedirect`
`redirect_request` `None` döndürür, böylece yönlendirmeler takip edilmez, cevap olarak görülür.

#### `raw_call(method, path, body, headers)`
Gövdesi olduğu gibi giden bir istek; baytlar ve hiçbir JSON yazıcısının üretmeyeceği şeyler için, örneğin binlerce açık parantezli bir metin. Panelin başlıklarıyla `PORT`'a gider; durum, başlıklar ve ham gövdeyi döndürür.

#### `call(method, path, body, cookie, content_type, extra, base)`
Ana HTTP yardımcısı. `(status, headers, text)` döndürür. `body`'yi JSON'a çevirir (gövdesiz POST için boş bayt). `Content-Type`, verildiyse `Cookie`, sonra `PANEL` başlıklarını, sonra `extra`'yı ekler (böylece `extra`, `PANEL`'i ezebilir). `base == SECURE_BASE` ise HTTPS opener kullanır. Zaman aşımı 5 sn. Bir `HTTPError` normal cevap olarak döndürülür. Zaman aşımı, `RemoteDisconnected`, reset veya `URLError` durumunda `dump_stacks` çağırır ve hatayı tekrar fırlatır. Neredeyse her test kullanır.

#### `session_cookie(headers)`
`Set-Cookie` başlıklarında `ansekai_session=<hex>` bulur ve `name=value` döndürür.

#### `dump_stacks(what)`
Bir istek cevap almadığında: çalıştırma başına bir kez, `gdb` varsa ve main'in pid'i biliniyorsa `gdb -p <pid> -batch ... thread apply all bt` çalıştırır ve tüm thread yığınlarını `ansekai-stacks-<pid>.txt` dosyasına yazar (klasör `E2E_STACKS` veya geçici klasör). Sebep: takılan bir sunucu çalıştırmayla birlikte ölür, bu yüzden nerede beklediğini görmenin tek şansı budur. `server_process["dumped"]` değerini ayarlar.

#### `check(condition, name)`
Doğrulama (assertion). Yanlışsa: `FAILED in <running test>: <name>` yazdırır ve `sys.exit(1)` yapar.

#### `wait_for_server(port=PORT)`
Herhangi bir cevap gelene kadar en çok 1200 kez (0,05 sn arayla) `/api/hello` sorar; hiç cevap gelmezse çalıştırmayı "server starts" ile başarısız kılar. Tek başına bağlantı yetmez: az önce biten bir sunucunun kapısı birkaç milisaniye daha bağlantı alır.

#### `code_mails(address, kind)`
Bir adres ve tür için saklanan tüm postaları döndürür.

#### `new_code(address, kind, before, seconds=10)`
O türden `before` sayısından fazla posta olana kadar bekler, sonra en yeni olandan kodu (`K7QM 4TXP` gibi dörder karakterlik iki grup) boşluksuz olarak çeker. Eski kodlar sayılmaz. Hiçbiri gelmezse başarısız olur.

#### `with_code(path, body, kind, extra, base)`
Panelin iki adımlı akışını modeller: birinci adım bir kod postalar ve `code.ticket` ile 202 döndürür; ikinci adım `{ticket, code}` değerini `path + "/code"` yoluna gönderir. İlk cevap kodlu 202 değilse o cevabı olduğu gibi döndürür.

#### `sign_up(body, extra, base)` / `sign_in(body, extra, base)`
`with_code` sarmalayıcıları: `/api/auth/register` (posta türü `sign_up_code`, panelin şartlar kutusu gibi `acceptTerms: True` ekler) ve `/api/auth/login` (`sign_in_code`).

#### `new_account(email)`
`a good password` parolasıyla kaydolur, 201'i kontrol eder, oturum cookie'sini döndürür.

#### `give_plan(cookie, plan)`
Ödemeler bir frontend sayfasında yaşar, bu yüzden testler planı doğrudan PostgreSQL'de ayarlar: `UPDATE users SET plan=..., account_revision = account_revision + 1` (revision artışı sunucunun fark etmesini sağlar). Her zaman 200 döndürür.

#### `create_game(cookie, name)` / `game_detail(cookie, game_id)`
POST `/api/games`; GET `/api/game?id=` ve `game` nesnesini döndürür.

#### `set_auth(owner, game_id, **settings)`
`auth` modülü ayarlarını kaydeder (varsayılanlar: mode http, delivery reliable, encryption chacha20_poly1305, keyExchange tls; `settings` ile ezilir) ve 200'ü kontrol eder.

#### `sql_count(text)`
Ana veritabanında psql çalıştırır, kırpılmış stdout'u döndürür. Adına rağmen herhangi bir tek değeri döndürür.

#### `stop_nodes()`
`nodes` içindeki her süreci sonlandırır ve bekler, listeyi temizler.

#### `class Names`
Bir andan diğerine testin söylediği yere götüren adlar: `lead(name, ip)`. glibc her aramada `/etc/hosts`'u okur, bu yüzden sunucular onun yerinde kendilerine ait bir dosya görür: `before`, sunucunun önündeki komuttur (kendi mount'u olan `unshare`). Bir konteynerdeki root gerçek dosyaya yazar ve `close()` orada duranı geri koyar.
#### `start_node(index, wait=True, before=(), **values)`
Başka bir sunucuyu ("node") kendi portlarında başlatır (`PORT + 10*(index+1)`, ayrıca TCP için 3, UDP için 4, gossip için 5, peer için 6), veritabanını silip yeniden oluşturur, depolama, önbellek, güncelleme ve üyeler dosyası için geçici klasör kullanır, `ANSEKAI_TLS_CERT` ve `ANSEKAI_SETUP_TOKEN` boştur, `ANSEKAI_UPDATE_EMPTY=2`, ayrıca `values` env ezmeleri olarak eklenir. İkili dosya olarak `sys.argv[1]` kullanır. Süreç nesnesine `files` ve `environment` ekler. `(process, url)` döndürür. `wait=False` ile hâlâ başlarken döner.

#### `join_code(admin, path, name="")`
`POST /api/admin/network/invite` ile yeni bir sunucu için bir kod yapar (201 bekler) ve metnini döndürür. Kod bir kez geçerlidir. Bir `name` onu yalnızca o adres için geçerli yapar.

#### `forget_member(admin, path, name)`
Bir test node'unun adını yeniden kullanılabilir yapar: orada home olan oyunları SQL'de silinmiş ve durmuş olarak işaretler, `forget: True` ile `/api/admin/network/remove` çağırır, ve o addaki yeni sunucu için bir `join_code` döndürür. Çağıranlar: `alerts.py`, `latency.py`.

#### `wait_for_node(port)`
200 gelene kadar `/api/site` yoklar (açık bir port yeterli değildir).

#### `stop_node(process)`
Sonlandır ve bekle.

#### `sql(database, text)`
psql `-tAc`; psql başarısız olursa stderr ile `RuntimeError` fırlatır. Cevap `unlocked`'tan geçer.

#### `unlocked(value)`
`enc1:` ile başlayan değer sunucunun kilitlediği bir `site_settings` sırrıdır: testlerin anahtar dosyasıyla (`SECRET_KEY`, sunucuların `ANSEKAI_SECRET_KEY_FILE`'ı) AESGCM ile açılır. Bir üyeyi oynayan veya bilet uyduran testler düz anahtara ihtiyaç duyar. Diğer her değer olduğu gibi döner.

#### `node_sql(text)` / `main_sql(text)`
Sırasıyla ilk node veritabanında / ana veritabanında `sql`.

#### `cql(statement)`
ScyllaDB docker konteyneri içinde `cqlsh -e` çalıştırır, `E2E_SCYLLA_LOGIN` ayarlıysa `-u` ve `-p` ile; stdout döndürür; başarısızlıkta hata fırlatır. ScyllaDB'siz bir çalıştırmada (`E2E_NO_SCYLLA`) hemen başarısız olur ve Docker'ı hiç çağırmaz, böylece kimsenin container'ına dokunulmaz.

#### `scylla_rows(statement)`
cqlsh tablosunu ayrıştırır: kesikli çizgi ile `(n rows)` satırı arasındaki satırlar, `|` ile bölünür.

#### `start_node_on(database, index)`
Zaten var olan bir veritabanında bir sunucu; `start_node` boş bir tane yapar. `(process, url)` döndürür.

#### `start_node_again(process, index)`
Aynı komutu aynı ortam ve klasörle tekrar başlatır (bir node'un yeniden başlatılması). `(process, url)` döndürür.

### `Ansekai/backend/tests/e2e/connections.py` — TLS, TCP/UDP linkleri, limitler, exclusive bağlantılar

`harness`, `clients` (UdpLink, TcpLink, Link, Socket, open_link, kem_link, CliKem, set_limits, rule, udp_from) ve `wire` içindeki her şeyi import eder. Bu yardımcılar modülün başka dosyalarında tanımlıdır (belirsiz: iç ayrıntıları bu bölümün dışında). Kelimelerin anlamı: bir modülün **mode** değeri http, websocket, webtransport, tcp veya udp'dir; **delivery** reliable, reliable_unordered, unreliable, sequenced'dir; **keyExchange** `tls` veya Kyber seviyeleridir (`ml_kem_512/768/1024`, kuantum sonrası (post-quantum)); **exclusive** "modüle yalnızca bu mode ulaşabilir" demektir.

#### `test_tls()`
`TLS_PORT` üzerinde HTTPS'in çalıştığını, engelleyen (blocking) bir route'un (kayıt) ve bir oturumun HTTPS üzerinden çalıştığını, `openssl s_client -groups X25519MLKEM768` komutunun hibrit kuantum sonrası grupta anlaştığını ve TLS portuna gönderilen düz metin HTTP'nin "Hello" almadığını kanıtlar.

#### `test_links()`
Büyük link testi. Sırayla şunları kanıtlar:
- Her oyun HTTPS üzerinden link açabilir (201); UDP modüllü bir oyunda düz HTTP üzerinden cevap 403 `tls_required` ("anahtarlar TLS olmadan asla çıkmaz"); anahtar yoksa 401.
- HTTP, bir UDP oyununa hâlâ cevap verir ama gerçek yolu `X-Ansekai-Protocol: udp` başlığında söyler.
- Bir UDP oturumu portları ve şifreyi bildirir; kayıt, `auth.me`, yanlış parola (401) ve bilinmeyen metot (404) UDP üzerinden çalışır; doğru yol `protocol` alanı eklemez.
- Tekrarlanan bir mesaj bir kez çalışır (cevap önbelleğe alınır, ikinci cevap birinciye eşittir).
- Reliable delivery ile, 11'den önce gönderilen 12 numaralı mesaj yine de sırayla cevaplanır.
- Tekrar oynatılan (replay) paket cevap almaz; bir baytı çevrilmiş paket ve uydurma bir oturum sessiz kalır; link bunlardan sağ çıkar.
- Başka bir şifre (`aes_256_gcm`) çalışır; yanlış şifreli istemci hiçbir şey almaz.
- Her şifre (chacha20_poly1305, aes_256_gcm, aes_128_gcm, aes_256_gcm_siv, aes_128_gcm_siv, aria_256_gcm) giriş yapabilir.
- Her Kyber seviyesi: açık anahtarsız oturum isteği, seviyeyi adlandıran 400 `invalid_public_key` alır; hex olmayan veya yanlış boyutlu anahtar 400 alır; ciphertext boyutu doğrudur (768, 1088, 1568 bayt); giriş çalışır; Kyber gizli anahtarı olmayan yalnızca-TLS anahtarı hiçbir şey açmaz. Kyber TCP üzerinde de çalışır.
- TCP: giriş, oturum, parçalara bölünmüş frame'ler, 1 GiB'lık frame uzunluğu bağlantıyı kapatır.
- TCP için açılmış bir oturumun UDP'de kullanılması `protocol: tcp` ile 401 alır.
- HTTP mode'a dönünce link cevap verir ve `http` adını bildirir.
Neden: bu, tüm taşıma güvenliği sözleşmesidir (replay, sahtecilik, sıra, şifre seçimi).

#### `test_link_new_address()`
UDP için amplifikasyon önleme kuralını kanıtlar. Gerçek bir oturumun paketi yeni bir adresten gelirse, o adres paketin bayt sayısının en fazla 3 katını ve bir probe (tür 4, 16 bayt) alır. Probe o adresten geri yankılandıktan (echo) sonra tam cevabı alır. 1200 baytlık bir değer home adresinde tam okunur. "Uzak" adres olarak `127.0.0.2` kullanır. Neden: saldırganların sunucuyu bir kurbanı sele boğmak için kullanmasını engeller.

#### `test_limits()`
Modül başına limitler. Şunları kanıtlar: doğrulama (bilinmeyen scope, boş pencere, kötü adres, 10'dan fazla kural, nesne olmayan değer 400 verir; yabancı 404 alır; oturumsuz 401 alır); `N requests per window` kuralı 429 `rate_limited` ve `Retry-After` ile engeller; engel modülü tüm route'larda kapsar, başka oyunları ve paneli kapsamaz; bir izin listesi (allow list) 403 `ip_blocked` verir, engel listesi (block list) izin listesini yener; panel kapalı bir modüle yine de ulaşır; bir proxy'nin arkasında `X-Ansekai-Client` başlığı oyuncu adresini adlandırır ve her oyuncu kendi limitini alır; aynı kurallar UDP'de (`scope ip` adresleri ayrı sayar, `any` hepsini birlikte sayar) ve TCP'de çalışır; engellenen adres link anahtarı alamaz.

#### `test_exclusive_connections()`
SDK anahtarlarını ve `exclusive` anahtarını kanıtlar. Kapsadıkları: yeni oyunda SDK'lar `web, godot, unity, unity-webgl` olur; yalnızca bilinen SDK adları kabul edilir; kapatılmış bir SDK'nın `X-Ansekai-SDK` başlığı 403 `sdk_off` alır (adın her harf büyüklüğü; native SDK ve tarayıcılar devam eder); Unity ve Unity WebGL'nin her birinin kendi anahtarı vardır; `exclusive` boolean olmalıdır; onsuz her bağlantı cevap verir; onunla TCP, istenen protokol ve tarayıcı listesiyle 403 `wrong_connection` alır; Web SDK açıkken HTTP açık kalır; `browser` listesi kuralları (yalnızca `webtransport`/`websocket`, tekrar yok, webtransport her zaman ilk, eksik liste eskisini korur); Web SDK kapalıyken HTTP de reddedilir; panel asla reddedilmez; anahtarı olmayan modül HTTP'yi korur; `exclusiveIn` gecikmesi (en fazla 30 gün, negatif yok) bekler, sonra açılır ve `exclusiveFrom` bildirir, kapatmak bunu unutturur; `http` üzerinde `exclusive` TCP'yi kapatır.

### `Ansekai/backend/tests/e2e/content.py` — yerelleştirme metinleri ve uzaktan config

"Content" (içerik), birçok dilde metinleri ve panelin taslak olarak düzenleyip numaralı sürümler halinde yayınladığı uzaktan config değerlerini içeren bir modüldür; oyunlar canlı sürümü `GET /api/content?language=...` ile okur.

#### `test_content()`
İç yardımcılar: `save(body, cookie)` `/api/game/content/save` adresine gönderir; `post(route, body, cookie)` diğer içerik route'larına gönderir; `fetch(language, etag, game_key)` herkese açık route'u oyun anahtarı ve `If-None-Match` ile okur. Şunları kanıtlar: boş taslak İngilizcedir ve `liveVersion` 0'dır, oyun herhangi bir yayından önce 404 alır, yanlış anahtar 401, boş taslağı yayınlamak 409; doğrulama (kötü anahtar, kötü dil, metin olmayan, çok uzun 413 verir, int tam sayı olmalı, bilinmeyen tür, tekrarlanan veya boş dil listesi, listenin dışında varsayılan); reddedilen bir kayıt hiçbir şey bırakmaz; kaydet sonra yayınla sürüm 1 verir; dil geri dönüşü (fallback) (tam eşleşme, `tr-TR`, `tr_TR`, `pt` için `pt-BR`, bilinmeyen ve boş için varsayılan); eksik bir metin varsayılan dile düşer; config metinlerle birlikte gelir; ETag 32 karakterdir, aynı etiket 304 verir, zayıf (weak) etiket yeniden indirir, başka dil başka etiket; bir dili veya anahtarı silmek; canlı sürüm yayına kadar kalır; geri alma (rollback) (bilinmeyen sürüm 404, metin sürüm 400); sürüm silme (canlı olan 409, bilinmeyen 404, başkasınınki 404) ve silinmiş bir numara asla yeniden kullanılmaz; varsayılan dil listeden çıkınca taşınır.

#### `draft_texts(owner, game_id)`
Testler arasında tanımlı yardımcı: taslağı okur ve `{key: values}` döndürür. `test_content` çağırır.

#### `test_content_module()`
Content'in "diğerleri gibi bir modül" olduğunu kanıtlar: varsayılanlar (mode http, sdkAccess true, boş limitler); yalnızca HTTP'ye izin verilir (websocket, webtransport, tcp, udp 400 verir ve bunun için `/api/link/session` 400 verir); bir kural seli 429 ile durdurur; engel ve izin listeleri 403 `ip_blocked` verir; `sdkAccess` false iken oyun 403 `sdk_disabled` alır ama panel yine de okur.

#### `test_content_storage()`
Content'in bulut kayıtları (cloud saves) depolamasına sayıldığını kanıtlar. Taslak ve saklanan her sürüm paketi `game_storage.content_bytes` ve `users.storage_bytes` içinde sayılır; bir metni silmek baytlarını serbest bırakır; kullanım route'u `storage.content` gösterir; hesap dolduğunda (SQL ile 1 GB olarak ayarlanır) büyüyen bir taslak 403 `storage_full` alır, hiçbir şey kalmaz, küçük bir taslak bile reddedilir, yeni bir yayın reddedilir ve canlı sürüm kalır. Bir `finally` gerçek baytları geri yükler.

### `Ansekai/backend/tests/e2e/faultproxy.py` — bir hattı bozabilen TCP proxy'si

Tek küçük dosya. Arıza testleri gerçek veritabanını durdurmaz; bu proxy'yi araya koyup modunu değiştirir. Modlar: `up` baytları geçirir, `down` her bağlantıyı kapatır ve yenilerini reddeder, `hang` bağlantıları tutar ve yenilerini kabul eder ama hiçbir şey taşımaz (cevap vermeyi bırakmış bir veritabanı gibi).

#### `class FaultProxy(port, target_port, target_host="127.0.0.1")`
`__init__`, `target`, `mode = "up"`, bir `lock`, bir `connections` listesi ayarlar, `127.0.0.1:port` üzerinde (adres yeniden kullanımlı) bir dinleme soketi açar ve `accept` çalıştıran bir daemon thread başlatır.
- `set(mode)`: kilit altında modu ayarlar; `down` için ayrıca her açık çiftin iki tarafını kapatır ve listeyi temizler ("giden bir veritabanı bağlantılarını da götürür").
- `accept()`: istemcileri kabul eden döngü; `down` hemen kapatır; `hang` istemci soketini açık tutar ve asla okumaz (sunucu hiç gelmeyen bir cevabı bekler); aksi halde hedefe bağlanır (zaman aşımı 5 sn, sonra yok), iki tarafa `TCP_NODELAY` ayarlar (PostgreSQL'in küçük mesajları Nagle ile yavaşlardı), çifti kaydeder ve bir `pump` thread'i başlatır. Dinleyici kapanınca biter (`OSError`).
- `pump(client, server)`: 0,1 sn zaman aşımıyla `select`; her turda modu kontrol eder (`down` kırar, `hang` uyur ve hiçbir şey geçirmez); okunabilir olan taraftan diğerine 64 KiB'a kadar kopyalar; herhangi bir hata veya boş okuma bitirir; sonra ikisini de kapatır ve çifti listeden çıkarır.
- `close()`: `set("down")` yapar ve dinleyiciyi kapatır.

#### `close(sock)` (modül fonksiyonu)
Önce `shutdown`, sonra `close`; ikisi de `OSError`'u yok sayacak şekilde sarılmıştır.

### `Ansekai/backend/tests/e2e/faults.py` — sunucu çalışırken veritabanları, disk, descriptor'lar ve süreçler arızalanır

Test edilen kural: sunucu bunu yapamadığını hemen cevaplamalı, thread'lerini hayatta tutmalı, systemd'ye yaşadığını söylemeli ve kendi kendine tekrar çalışmalı. `alerts` (sahte bir uyarı alıcısı `alerts.received`, `alerts.waited`, `alerts.ALERTS_PORT` olan bir test modülü), `latency.Network` ve `latency.wait` import edilir.

#### Sabit `DATABASE_TIMEOUT` = 3
Sunucu vazgeçmeden önce bir sorgunun alabileceği saniye. `environment()` tarafından env `ANSEKAI_DATABASE_TIMEOUT` ile ayarlanır.

#### `environment()`
`{"ANSEKAI_DATABASE_TIMEOUT": "3"}` döndürür, bu paket için main'e verilen env (çalıştırıcı tarafından çağrılır, grep bu bölümde çağıran göstermiyor; `__main__.py`'nin başka bir adla kullanıp kullanmadığı belirsiz).

#### `timed(method, path, body, cookie, extra, seconds=60)`
`call` gibi ama takılan bir istek de bir cevaptır: `(status veya None, json gövde, geçen saniye)` döndürür. Zaman aşımı `None` verir.

#### `alive()`
main üzerinde `os.kill(pid, 0)`; süreç varsa true.

#### `back(cookie, seconds=15)`
200 gelene kadar `/api/games` yoklar (toparlanmadan sonraki ilk çağrılar bozuk bir havuz bağlantısına denk gelebilir). true veya false döndürür.

#### `alerts_to_discord(admin, path)`
Discord webhook'u test uyarı alıcısına ayarlı olarak `/api/admin/alerts` adresine gönderir; `alerts.received`'ı temizler. Admin route'ları `X-Ansekai-Admin: <hidden path>` başlığı ister.

#### `player_game(email, name)`
Bir hesap ve e-posta-parola kayıtları açık bir oyun oluşturur, `(owner cookie, key header)` döndürür.

#### `test_database_outage(admin, path)`
PostgreSQL `down` olur: panel ve bir oyuncunun kaydı 2 sn'den kısa sürede 503 `database_unavailable` alır; `/api/health`, `failing` içinde `database` listeleyerek 503 verir; adminler Discord'da "Problem: PostgreSQL doesn't answer" mesajını duyar; sunucu yaşar. `up` olunca: kendi kendine tekrar çalışır, "Resolved" gönderilir, oyuncular kaydolur. Sonra `hang`: çağrılar zaman aşımından sonra vazgeçer (zaman aşımı + 3 sn içinde 503); 24 thread aynı anda çağırır ve health yine de 10 sn'nin altında cevap verir (böylece systemd'nin watchdog'u duyar); 24'ü de 503 alır; toparlanma çalışır.

#### `test_slow_statement(admin, path)`
Bir `psql` oturumu loop tablosunu bir ifadenin sürebileceğinden uzun tutar. Ona ihtiyacı olan çağrı `DATABASE_TIMEOUT` sonra 503 `database_unavailable` alır, bu sırada diğer bütün çağrılar 200 alır ve aynı çağrı sonradan çalışır.

#### `test_ended_connections(admin, path)`
Sunucunun boştaki her bağlantısı, yeniden başlayan bir PostgreSQL'in yapacağı gibi üç kez bitirilir. Hemen sonraki otuz istek cevaplanır: bir thread, bağlantısının bittiğini onu kullanmadan önce fark eder, tam o sırada kullanan ise tek başına başarısız olur.

#### `test_refused_upload(admin, path)`
Veritabanı bir yüklemenin baytları ile commit'i arasında `down` olur: dosya yoktur ve baytları sonraki süpürmelerle gider.

#### `test_scylla_outage(admin, path)`
ScyllaDB yoksa atlanır (bir satır yazdırır). `down` ve `hang` için: oyuncular yine 2 sn'nin altında kaydolur (kullanım ve loglar için asla beklemezler), adminler sorunu duyar, health `scylla` listeler, panel yine çalışır, sonra "Resolved" gelir.

#### `test_main_crash(admin, path)`
Bir oda sırasında main'e SIGKILL gönderilir, `server_environment` ile yeniden başlatılır; adminler "started again after it stopped without a shutdown" mesajını duyar; ölen sürecin odası SQL'de kapatılır (`rooms.open = f`) ve ona katılmak 404 `room_not_found` verir; kayıtlar veritabanında olanla eşittir; oyuncu yeni bir odaya katılır ve saymaya devam eder. Main başka bir süreç olduğu için son testtir.

#### Sabit `SILENT_PROXY_PORT` = `PORT + 29`
Bir oyuncunun main'e ulaştığı port.

#### `test_silent_player(admin, path)`
`hang` olan bir `FaultProxy` arkasındaki oyuncu (telefonun sinyali kesilmiş gibi). Oyuncu bir thread içinde `room.ping`'e `pong` ile cevap verir; hang'den sonra oda koltuğu 20 sn içinde boşaltır (oyuncular 2'den 1'e düşer), diğer oyuncu oynamaya devam eder (5 sn içinde 20 tick daha sayılır, meşgul bir makine daha yavaş sayabilir), sessiz olan yeniden katılabilir. Proxy `finally` içinde kapatılır.

#### `test_main_restart_keeps_regions(admin, path)`
Europe'da bir node, orada bir oda, durumun bölgeyi açık gördüğü üç kontrol; main o sunucuyu `suspect` olarak hatırlasın diye veritabanına yazılır. Sonra `restart_main()`. Dört saniye sonra (testlerde dört durum dakikası) yeniden başlatmadan sonra Europe için hiç `region_down` olayı açılmamıştır ve orada hemen oda açılır. Düzeltmeden önce yeni main'in ilk durum kontrolü, gossip üyelerini okumadan çalışıyor ve bir olay açıyordu.

#### `cpu_seconds(pid)`
`/proc/<pid>/stat` içindeki user+system tick'lerini okur ve `SC_CLK_TCK`'e böler.

#### Sabit `START_PROXY_PORT` = `PORT + 38`
PostgreSQL geri gelmeden önce başlayan bir sunucunun veritabanı portu.

#### `test_start_waits_for_database()`
Veritabanı proxy'si `down` olan bir node başlatır: 3 sn sonra hâlâ yaşıyordur (bekler); `up` olunca başlar. Sonra yine `down` ile ve `ANSEKAI_DATABASE_WAIT=2`, sahte bir `NOTIFY_SOCKET` ve `WATCHDOG_USEC` ile, ikili dosya 20 sn içinde sıfırdan farklı kodla ve stderr'de "startup failed" ile çıkmalıdır (watchdog'da takılma yok).

#### `test_migrations_wait()`
Kendi veritabanında ve migration klasörünün bir kopyasıyla `ansekai --migrate`; programın bilmediği bir seçenek 2 ile biter ve sunucu başlatmaz. Boş bir veritabanı her dosyayı alır. Bir oturum `users` tablosunu okurken (yedek gibi) onu değiştiren yeni bir dosya: diğerleri tabloyu yine saniyeler içinde okur, bu sırada bir sunucu açılır ve oturum bitince dosya çalışır. Tablosunu hiç alamayan, `ANSEKAI_MIGRATE_SECONDS` sonra vazgeçer ve geride hiçbir şey bırakmaz; öldürülen hiçbir şey tutmaz; aynı anda iki tanesi bir dosyayı bir kez çalıştırır. Çalıştıracak bir şeyi olmayan bir sunucu, biri migration kilidini tutarken de açılır. Yanlış bir dosyanın adı söylenir, boş bir dosya yapılmış sayılmaz.

#### `test_file_limit()`
Node 1'i başlatır, `prlimit` ile descriptor limitini mevcut+40'a düşürür, 300'e kadar bağlantı açar, sonra sunucunun yaşadığını, 3 sn'de 1 sn'den az CPU kullandığını (boşa dönmediğini) ve sel kapandıktan sonra `/api/site`'a tekrar cevap verdiğini kanıtlar. Node'u `ubsan-no-descriptors.supp` ile çalışır: UBSan bir nesnenin tipini kontrol etmek için bir pipe açar; her descriptor kullanımdayken açamaz ve ilk kez kontrol ettiği her nesne için yanlış tip bildirir. Bu yüzden vptr kontrolü yalnızca bu sunucuda kapalıdır.

#### `restart_main(wrap=None, **values)`
Main'i sonlandırır, ek env değerleriyle yeniden başlatır (isteğe bağlı olarak `unshare` gibi bir sarmalayıcı komutun içinde), `server_process`'i günceller, portu bekler, sonra `/api/health` cevap verene kadar bekler (worker'lar döngüden daha geç hazır olur).

#### Sabit `DISK_MEGABYTES` = 4
Küçük test diskinin boyutu.

#### `test_disk_full(admin, path)`
Kullanıcı isim alanları (user namespaces) gerekir: `unshare -Urm ... mount tmpfs` başarısız olursa atlanır. Main'i depolama ve önbellek için 4 MB tmpfs üzerinde yeniden başlatır, reddedilene kadar 512 KiB sonra 64 KiB dosyalar yükler. Şunları kanıtlar: ret 10 sn'nin altında 507 `disk_full`'dur, sunucu yaşar, yarım yazılmış hiçbir şey listelenmez, adminler "Problem: The disk of" mesajını duyar, zaten saklanmış bir dosya hâlâ bütün indirilir, silme çalışır, panel çalışır. `finally` main'i normal şekilde yeniden başlatır.

### `Ansekai/backend/tests/e2e/fuzz.py` — rastgele düşmanca istekler

Yalnızca adı verilince çalışır (`python3 tests/e2e build/ansekai fuzz`). `FUZZ_SECONDS` süreyi ayarlar (varsayılan 300), `FUZZ_OUT` bulguların nereye gideceğini, `FUZZ_SEED` tekrarlanabilir yapar. Amaç: sunucu ayakta kalsın ve hiçbir route 500 cevap vermesin.

#### Sabitler
- `SOURCE`: backend'in `src` klasörü. `WORKERS` = 12 thread.
- `PATHS`: `src/**/*.cpp` içinde bulunan `"/api/..."` gibi her string (böylece yeni bir route düzenleme olmadan fuzz'lanır). `FIELDS`: `value("x")`, `contains("x")`, `query_value("x")`, `find("x")` veya `["x"]` ile okunan her JSON/query alan adı.
- `TEXTS`: kötü stringler (boş, NUL, dev, path traversal, SQL injection, log4shell, CRLF injection, uuid'ler, range başlıkları, `1e400` gibi sayılar). `NUMBERS`: uç tam sayılar ve kayan noktalılar. `METHODS`, `CONTENT_TYPES`.
- `ROOM`: göndericiye bir mesajı yankılayan ve yayın yapan (broadcast) Luau oda kaynağı.

#### `class Fuzzer(admin, path, out)`
Durum: tohumlu `random`, kilit, `sent` sayacı, `statuses` Counter, `errors` (500 cevaplayan ilk isteğin yolu), `stopped` (sebep stringi), `owner_number`. `__init__`, `fixtures()` ve `learn_methods()` çağırır.
- `learn_methods()`: her yol için GET/POST/PUT/DELETE bir kez sorar ve 405 cevaplamayanları tutar (varsayılan GET, POST).
- `fixtures()`: studio planında yeni sahip, bir oyun, misafir girişi açık, bir misafir oyuncu token'ı, yayınlanmış bir oda şablonu `fuzz` (tick rate 8, en fazla 64 oyuncu) ve açılmış bir oda. Fuzzer hesabı sildiyse yeniden çalıştırılır.
- `value(depth)`: rastgele bir JSON değeri: metin, sayı, null/bool, liste, aşırı derin iç içe yapı (40, 200 veya 2000 seviye) veya rastgele alan adlı nesne.
- `body()`: en fazla 8 alanlı rastgele nesne, vakitlerin %80'inde `gameId` eklenir.
- `target(path)`: bazen bir sonek (`/..`, `%2e%2e`, `%00`...) ve rastgele bir query string içeren yol.
- `headers()`: rastgele Host, `10.x.x.x` istemci adresi, cookie (sahip, admin yolu ile admin veya çöp), oyun anahtarı, Bearer token, Range, bazen WebSocket upgrade başlıkları.
- `request()`: tam bir ham HTTP isteği birleştirir (metot %90 öğrenilmiş listeden, gövde olarak rastgele JSON veya rastgele bayt, content type, `Content-Length`, `Connection: close`).
- `mutate(data)`: 1-8 bayt düzeyinde değişiklik (üzerine yazma, CRLF/NUL/kötü uzunluk/Transfer-Encoding ekleme, silme, parça tekrarı, kesme).
- `send(data, port, read)`: bir soket açar (zaman aşımı 1 sn), bazen iki parça halinde gönderir, gönderir, cevaptan 64 bayta kadar okur.
- `wire(depth)`: ikili oda biçiminde bir değer kurar (etiketler 0-8: null'lar, zigzag varint'ler, NaN/inf'li double'lar, metin, vektörler, yanlış sayılı listeler, derin listeler, map'ler).
- `room_message()`: bir JSON mesajı (opcode 1), bir ikili mesaj (opcode 2, türler 0x81..0xFF) veya tuhaf opcode'lu rastgele bayt.
- `play_room()`: fuzz odasına katılır, soketini açar, `hello` ve 30'a kadar düşmanca frame gönderir, bir kez okur, kapatır.
- `one()`: bir eylem seçer: %15 odada oyna; %3 TCP/TLS/peer portlarına gürültü; %2 UDP/gossip/TLS portlarına UDP gürültüsü; aksi halde bir istek (%35'i mutasyonlu); durumu sayar; 500 ise istek baytlarını `out` içinde `error-N.bin` dosyasına yazar (yol başına ilk).
- `worker(until)`: ağ hatalarını yutarak `one()` döngüsü, istekleri sayar.
- `watch(until)`: her 2 sn'de `/api/hello`'nun 200 olduğunu (değilse `stopped` ayarlar) ve sahibin hâlâ var olduğunu (değilse `fixtures()`) kontrol eder.
- `run(seconds)`: 12 worker ve izleyiciyi başlatır, birleştirir (join).

#### `quote(text)`
Harfler, rakamlar ve `-_.~` dışındaki her şeyi yüzde kodlar (percent-encode), tek başına kalan surrogate'lar korunsun diye `surrogatepass` kullanır.

#### `test_network_fuzz(admin, path)`
Çıktı klasörünü oluşturur, fuzzer'ı çalıştırır, sayıları ve durumları yazdırır, sonra sunucunun cevap vermeyi hiç bırakmadığını ve hiçbir route'un 500 cevaplamadığını kontrol eder.

### `Ansekai/backend/tests/e2e/mailserver.py`: kötü alışkanlıkları olan bir mail sunucusu

Testler için bir müşterinin mail sunucusu; bu makinede `mail.test` adıyla durur. TLS'i ve girişi vardır.

#### `certificates(folder, name)`
Bir sertifika makamı ve ad için bir sertifika yapar, iki dosyanın yolunu verir. Test edilen sunucu bu makama yalnız test host'u için güvenir.

#### `class MailServer`
Loopback'in boş bir portunda dinler, her bağlantı için bir thread. `mails`, `logins`, `commands` ve `connections` gördükleridir. `refuse` bir komutu bir cevaba eşler, `{"RCPT": "550 5.1.1 nobody"}` gibi. `habit` yanlış yaptığı şeydir: hiçbir şey dememek (`silent mail`), sonu olmayan bir cevap (`flood ehlo`), harf harf cevap (`drip ehlo`), gitmek (`gone text`), TLS sunmamak (`no tls`), TLS'in önüne cevap koymak (`answers before tls`), acele etmemek ya da bir iki mailden sonra kapatmak. `setting()` `ANSEKAI_MAIL_TEST` değeridir, `wait(count)` mailleri bekler.

#### `class Talk`
Tek bir bağlantı: `run` komutları okur, `login` PLAIN ve LOGIN'i kontrol eder, `text` bir maili saklar. Her komut başında `plain` ya da `tls` ile saklanır, böylece bir test açıkta ne söylendiğini görür.

### `Ansekai/backend/tests/e2e/game_mail.py`: oyunların oyuncularına mailleri

Bir geliştiricinin bağladığı mail hesapları ve başkasının mail sunucusunun bu sunucuya ne yapabileceği. Bütün dosya için tek bir `MailServer` vardır, `reset()` onu yeniden iyi bir sunucu yapar. `raw(query)` bir sütunu olduğu gibi okur, çünkü `sql` kilitli değerleri yolda açar.

#### `class Panel`, `class Players`, `class Writer`
Her biri öncekinin üstüne kurulu üç yardımcı. `Panel`, bir oyunu ve onun mail sayfası olan bir sahiptir: `save`, `test`, `account`; her cevapta parola aranır. `Players` denenmiş bir hesap ve HTTP üzerinden oyuncular ekler: `ask`, `register`, `mail`. `Writer` mail gönderen sunucu kodunu ve bir şablonu ekler: `template`, `proven`, `send`, `logs`.

#### `text_of`, `html_of`, `code_in`, `open_link`, `links_in`, `until`, `server_took`
Bir mailin iki sürümü, içindeki kod, bir tarayıcının bir mail linkiyle yaptığı, bir mailin altındaki iki link ve beklemenin iki yolu.

#### `png`, `noisy_png`, `deep_png`, `line_png`
Dört resim: içinde metin olan küçük bir resim, hiçbir şeyin küçültemediği rastgele noktalardan bir resim (nokta başına yaklaşık üç bayt), hiçbir tarayıcının yapmadığı, renk başına on altı bitlik bir resim ve tek nokta genişliğinde bir resim.

#### `carried(mail)`
Bir mailin taşıdığı resimler, içindeki adlarıyla; her biri genişliği, yüksekliği ve baytlarıyla.

#### `design(**changes)`, `news(**changes)`
İki şablon. `design`, 1.21.0'ın kaydettiği gibidir, tek dil ve bir parça listesiyle: böyle sürümler veritabanlarında durur ve sunucu onları alır. `news`'te İngilizce ve Türkçe, görünümler ve yan yana iki parça vardır.

#### `test_game_mail_accounts()`
Ne yazılabileceğini kanıtlar: adresler, adlar, host'lar ve portlar, her biri yanlış bir biçimle. Parola asla geri gelmez ve veritabanında kilitli durur. Başka bir müşteri, giriş yapmamış biri, bir deploy anahtarı ve oyunun anahtarı hiçbir yere giremez. Başka bir sunucu, port ya da ad parolayı yeniden ister. Solo'nun bir, Studio'nun beş adresi vardır, on iki istek birlikte gelse de. Daha küçük bir plan ana adresi ve en eskileri tutar. Bunların hiçbiri için bağlantı kurulmaz.

#### `test_game_mail_sending()`
Bir denemeyi kanıtlar: adresten, TLS üzerinden, girişle ulaşır ve açıkta TLS'in başlangıcından başka bir şey söylenmez. On bir kötü cevabın her biri kendi kelimesini, sunucu bir sayı söylediyse onun üç rakamını da verir. Bu makineye çıkan adlar bağlantı açmaz. Aynı anda tek deneme, saatte on. Sahibin bu arada değiştirdiği bir sunucuya ait cevap yenisi hakkında hiçbir şey söylemez.

#### `test_game_mail_logins()`
Bir müşterinin bütün hesaplarıyla saatte beş reddedilen girişi olduğunu ve diğerlerinin devam ettiğini kanıtlar. Bir parola yalnız kendi hesabı, sunucusu ve adı için açılır. Kilitli bir sırra benzeyen bir parola yazıldığı gibi gider. Silinen bir oyun girişlerini unutur.

#### `test_game_mail_reset()`
Geri giriş yolunu kanıtlar: kimsede olmayan bir adres için aynı cevap, veritabanında ne kod ne bilet, on iki tane birlikte gelse de beş deneme, kısa bir parola deneme harcamaz. Yeni parola her oturumu, eskisiyle yolda olan girişlerinkini de kapatır. On iki soru üç mail verir ve her bilet gelen kutusundaki bir kodla açılır. Denenmiş bir hesap yoksa `mail_off`.

#### `test_game_mail_addresses()`
`verify`, `email` ve `confirm`'i kanıtlar: başkasının bileti bilet değildir, tek başına bir oturum hiçbir şeyi taşımaz ve kanıtlanmış bir posta kutusu onay vermelidir. Yalnız hesabı taşıyan oturum kalır. Aynı adresi isteyen iki oyuncudan biri alır. Bir posta kutusu, kaç hesaptan olursa olsun günde en çok on mail alır. Panel bir oyuncuyu başka bir adrese koyar.

#### `test_game_mail_templates()`
Bir şablonun yalnız bilinen parçaları aldığını, bir resmin bu oyuna ait temiz bir PNG olduğunu ve önizlemenin mailin kendisi olduğunu kanıtlar. Yazılan şey metin kalır ve bir ad link olmaz. Sonra `ansekai.mail.send`'in hayır demesinin her sebebi, loglarda hiçbir adres olmadan. Hata veren bir çalışma hiçbir şey göndermez, bir key bir kez gönderir, bir oyuncu günde on tane alır.

#### `test_game_mail_languages()`
Tek bir tasarımın birçok dil konuştuğunu kanıtlar. Bir dilde eksik olan metin orada ilk dilde durur. `ansekai.mail.send` içindeki `language`, `tr`'yi seçer, `tr-TR` için de. Şablonda olmayan bir dil ilk dili verir ya da `no_language` ile loglarda bir uyarı; geliştirici uyarıyı kapattıysa hiç satır yoktur. Bekleyen bir mail kendi dilinde gider. Önizleme büyük bir resmi mailin uzunluğuna saymadan gösterir ve bir resmin adını söyleyen bir metin, metin kalır. Çok yüksek olacak bir resim ve resimler için on birinci bir yer reddedilir.

#### `test_game_mail_code_looks()`
Kodlu maillerin şablonlar gibi tasarlandığını ve sözlerini koruduğunu kanıtlar. 1.21.0'ın tuttuğu renk ve logo, bir tasarım olana kadar geçerlidir. Sözlerinden biri eksik, bir sözü okunmayan, geliştiricinin metnini taşıyan, sözleri birbirinden uzak ya da başka bir oyunun resmini gösteren bir tasarım reddedilir. Bir kod kaydedilen görünümle gelir, tek bir tür ya da üçü için. Oyunun bir resmini yalnız sahibi görür; sahip, kimsede olmayan bir kodla bir deneme de alır.

#### `test_game_mail_pictures()`
Bir mailin sözlerinin yanında gösterdiklerini kanıtlar; içinde iki QR kod, kesilmiş bir resim ve bir adresten gelen bir resim vardır. Panelin sayfası yazı tiplerini sayar ve kaydedilen şey, bir QR kodun ilk değerleriyle geri gelir. Önizlemede hepsi vardır. Üç mail gider: aynı kodlu ikisi aynı QR kodu, başka kodlu olan başka bir QR kodu taşır ve bu parametreyi taşımayan QR kod üçünde de aynıdır. Resim kesilir, ezilmez. Bir QR kodun taşıdığı şey, alt metninde ve mailin metninde durur. Sonra başka yere götüren altı değerin her biri `bad_param` olur: kod yerine bir adres, bir linkte `..`, başka host'lardan ya da başka bir şemayla resimler. Başka bir oyunun logosu yoktur. `invalid_logo`, `invalid_qr`, `hard_to_scan` ve `invalid_part`'ın her birinin bir örneği vardır. Kodlu bir mail yazı tipiyle ve kesilmiş bir resimle gider, QR kod almaz.

#### `test_game_mail_choices()`
Bir mailin altındaki sayfayı kanıtlar. Açmak hiçbir şeyi değiştirmez, değiştirilmiş linkler hiçbir şey açmaz, mail uygulamasının düğmesi çalışır. Bir hayır yeni bir ad, yeniden aynı ad ve yeniden bağlanan bir adres için geçerlidir. Kodlar hep gelir. Bir oyuncunun eski posta kutusunu tutan hiçbir şeyi değiştirmez ve adresi bilen her şey oyuncuyla birlikte gider.

#### `class Web`, `class Native`, `test_game_mail_sdks()`
Aynı yol SDK'lar üzerinden, her seferinde gerçek bir kodla: çağrıları girdisinden okuyan bir Node sürecinde Web SDK ve `ctypes` ile C fonksiyonları üzerinden native SDK. Native olanı yalnız kütüphanesi derlenmişse çalışır.

#### `test_game_mail_takeover()`
Birinin bağladığı bir Google hesabının, sahip ya da geliştirici hesabı geri alınca hiçbir şey açmadığını kanıtlar. Sahibine hiç sorulmamış bir değişiklik, adres bu arada kanıtlanırsa hiçbir yere varmaz. Bir posta kutusunun günde on maili hesaplar ve amaçlar boyunca geçerlidir, sahibine saatte bir tane kalır. `player.verified` hook'u çalışır.

#### `test_game_mail_nodes(admin, path)`
Oyunu olan bir node başlatır. Hesaplarının değişiklikleri main üzerinden gelir ve sahip her birini duyar. Dosya tarayıcısının bileti mail sayfasının hiçbir şeyini açmaz. Kodlar, şablonlar ve tercih sayfası node'un adresiyle çalışır. Bir mailin resmi main üzerinden `image/png` olarak gelir, bir tarayıcının çalıştıracağı bir şey olarak değil. Main'deki bir oda home'a sorar ve odanın logları bir mailin neden gitmediğini söyler.

#### `test_game_mail_unlimited(admin, path)`
Limitsiz bir sunucu: yüz adres ve 24 mail bir dakika içinde gider.

#### `test_game_mail_stop()`
Yavaş bir mail sunucusu maillerini alırken main yeniden başlar: altı mail ulaşır, her biri bir kez.

#### `test_game_mail_lanes()`
Kimsenin gönderemediği 330 mail önde durur, arkalarındaki tek mail hemen gider. Yavaş gelen bir hayır hesabı yavaş yapar. Reddedilen bir metin bir kez sayılır, üç ayrı metin kodun gönderdiklerini dinlendirir, kodlar devam eder. Bir adresteki yanlış parolalar yalnız onu durdurur. Bir key, kaldırılıp yeniden bağlanan bir adresin ötesinde sayılmaya devam eder.

#### `test_game_mail_removed()`
Bir adres, maili sunucudayken kaldırılır: mail `unsure` olur, key'i alınmış kalır ve sonra `sent` der. Yalnızca bekleyen bir mail başarısız olur ve key'ini serbest bırakır. Veritabanının hiç almadığı bir sonuç kendi haline bırakılır. 100.000 maili olan bir adres bir saniyeden kısa sürede gider.

#### `test_game_mail_names()`
Adlarını değiştiren şablonlar: bir hayır şablon ve o zamanki adı için geçerlidir, birine denen evet diğerine denen hayırı bırakır.

### `Ansekai/backend/tests/e2e/amazon.py`: testlerin Amazon SES'i

[Bizim adreslerimizden](../backend-game-mail/part-3.md) giden mailler Amazon SES üzerinden gider. Bu dosya `AMAZON_PORT` (4149) üzerinde onun yerine cevap verir. Gerçeği kadar titizdir: yanlış bir imzayı, domain'i ve configuration set'i olmayan bir tenant'ı ve başka bir domain'in göndericisini kabul etmez.

#### `KEY`, `SECRET`, `REGION`, `DOMAIN`, `SET`, `QUEUE`, `ENVIRONMENT`
Uydurma ayarlar, domain `games.example`'dır. `ENVIRONMENT` onları sunucunun okuduğu adlarla tutar, çağrıları bu dosyaya getiren `ANSEKAI_SES_URL` ile birlikte. Çalıştırıcı onu main'e verir.

#### `amazon`, `lock`
Bildiği her şey, testlerin okuyup değiştirdiği tek bir dict'te:

| Alan | Anlamı |
|---|---|
| `mails` | aldığı mailler: gönderen, alıcı, tenant, etiketler ve okunmuş mesaj |
| `tenants` | tanıdığı geliştiriciler, onlara ait olanlarla |
| `events`, `taken` | kuyrukta bekleyenler ve birinin alıp henüz silmediği |
| `calls`, `wrong` | her çağrı ve tutmayan imzalar |
| `answer` | sonraki maillerin evet yerine aldığı hata |
| `after` | maili aldığı halde verdiği hata |
| `slow` | bir maile cevap verene kadar geçen saniyeler |
| `most`, `rate`, `sent`, `standing` | hesabın günde ve saniyede kaç mail gönderebildiği, kaç tane gönderdiği, durumu |
| `domain` | domain'in DKIM durumu |
| `queue` | False: kuyruk gitmiştir |
| `simulate` | bir kontrolün iki adresi kendiliğinden geri döner |
| `off` | durdurduğu tenant'lar |

#### `signed(handler, body)`
Çağrının imzasını yeniden yapar ve karşılaştırır. Neyin yanlış olduğunu bir metin söyler, None doğru demektir. Beş dakikadan eski bir imza geçmez.

#### `class FakeAmazon`
HTTP handler'ı. `handle_call` önce imzaya bakar ve çağrıyı iletir: `queue` kuyruktur ve istendiği kadar bekler, `tenant` tenant oluşturur ve gösterir, `mail` bir maili alır. Hesabın ve domain'in cevabı hemen orada verilir. `refuse` Amazon'un biçiminde bir hata döner.

#### `happened(mail, type, **more)`
Bir maile bir şey oldu: kuyruğa, gerçeğindeki gibi mailin etiketleriyle, bir `Bounce` ya da `Complaint` koyar.

#### `mails_to(address, kind=None)`, `text_of(mail)`, `start_amazon()`
Bir adrese giden mailler, birinin düz metni ve sunucuyu bir daemon thread'de başlatmak.

### `Ansekai/backend/tests/e2e/ready_mail.py`: bizim adreslerimizden giden mailler

Bir oyun, main ve Amazon üzerinden, bizim bir domain'imizdeki `name@` adresinden gönderebilir. Burada böyle bir adresi kimin alabildiği, bir günde ne kadar gidebildiği ve Amazon, bir yabancı ya da bir geliştirici yanlış bir şey yaptığında ne olduğu denenir. Bütün testler admin ister. İlki kontrolü yapar ve anahtarı açar.

#### `class Desk`, `calm()`
`Desk` admin'in Mail sayfasıdır: `show` onu okur, `post` bir şey değiştirir, `open` kapalıysa anahtarı açar. `calm` Amazon'u yeniden iyi yapar ve her adresin dinlenmesini bitirir.

#### `class Ours`
`game_mail.py` içindeki bir `Writer`; oyununun bizim bir adresimiz vardır. `take` bir ad ister, `ready` ayarların gösterdiğidir, `test_to` düğmeye basar ve bekler. `proven`, adresi bizim bir mailimizle, `ours=False` ile de geliştiricinin sunucusu üzerinden kanıtlanmış bir oyuncu yapar. `filled` önceden o kadar mail gitmiş gibi satırlar yazar, `forget` onları siler. `last` en yeni mailin durumudur, `used` faturadaki mailleri sayar.

#### `arrived(address, count, kind, seconds)`
Amazon'da bir adrese o kadar mail olana kadar bekler ve sonuncusunu verir.

#### `test_ready_mail_check(admin, path)`
Bir kontrolden önce hiçbir şeyin gitmediğini kanıtlar. O zaman bir geliştirici adresleri hiç görmez; sayfayı admin'den başka kimse okuyamaz ve değiştiremez. Geri dönmeyen bir kontrol anahtarı kapalı bırakır, tek başına bir geri dönüş de. Anahtarlarını kaybetmiş bir domain sözle söylenir. Başka ayarların kontrolü geçmez.

#### `test_ready_mail_names(admin, path)`
@ işaretinin önündeki adın kurallarını kanıtlar. On biçim ad değildir; on beş ad ve başka bir alfabenin aynı görünen harfleriyle yazılanlar da dahil yedi gönderen adı başkası sanılabilir. İlk maile kadar değişebilir ve eskisi hemen boşa çıkar. Ondan sonra oyunda kalır, adres kaldırılıp geri alınsa da. Bizim domain'imizin altında geliştiricinin kendi hesabı duramaz. Silinen bir oyunun adı dinlenir ve onu yalnızca geliştiricisi alır. Admin'in geri aldığı bir adı kimse yeniden alamaz.

#### `test_ready_mail_testers(admin, path)`
Solo'nun yalnızca deneme gönderdiğini, onu da yalnızca evet demiş kişilere gönderdiğini kanıtlar. Bir davette geliştiricinin yazdığı bir metin yoktur; linkini açmak evet değildir, düğmesi evettir. Bir testçiye günde beş, bir geliştiriciye yüz deneme, on testçi, kim gönderirse göndersin ve artı işaretinin arkasında ne durursa dursun bir posta kutusuna günde bir davet. "Bir daha asla" her geliştirici için geçerlidir. Cevaplar kendi adresine ya da bir testçiye gider. Yanındaki kendi hesabı bu sırada kodları gönderir.

#### `test_ready_mail_sending(admin, path)`
Neyin ulaştığını kanıtlar. Kimsenin kanıtlamadığı bir adrese giden kodun dışında geliştiricinin sözü yoktur ve kod ayrı bir tenant'tan gider. Kodun gönderdiği bir mailin altında iki tercih durur ve bir key için bir kez gider. Üç mail sayfada üç, faturada 0,0006 dolardır. Main'de hiçbir adres kalmaz. Artık olmayan bir posta kutusuna kimseden bir şey gitmez. Sunucusu yalnızca bir maili reddetmiş olan, birkaç gün bu geliştiricinin kodundan mail almaz ama kodları alır. Artı işaretli, olmayan bir adres önündeki posta kutusu hakkında bir şey söylemez. Bir maile spam diyen, bu geliştiricinin kodundan mail almaz ama kodları almaya devam eder.

#### `test_ready_mail_proof(admin, path)`
Kimin sözünün geçtiğini kanıtlar. Bir kodun üzerinden gittiği sunucu onu okuyabilir, bu yüzden bir geliştiricinin mail hesabı üzerinden gelen kanıt bizim adreslerimiz için geçmez: `ansekai.mail.send` `not_verified` der ve sebebini loglar söyler, kendi hesabından giden bir mail ise gider. Oyuncu adresini bir kez daha, bizden gelen ve dışında geliştiricinin sözü olmayan bir kodla kanıtlayabilir. Ondan sonra mailler gider, üçüncü bir kez reddedilir.

#### `test_ready_mail_moves(admin, path)`
Adresin çevresindekileri izlediğini kanıtlar. Solo'da kod göndermez, Studio ile kendiliğinden ana adres olur. Admin adresleri kapatınca ya da adı geri alınca oyuncu, kimsenin kodunu göndermeyeceği bir bilet yerine 503 alır, ya da yanındaki kendi hesabı işi yapar. Yeni bir kendi hesabı kodları bizim adresimizden almaz, henüz denenmemiştir. Zaten bekleyen bir kod da geride kalmaz: adresler kapatılınca ya da ad gidince kendi hesabından gelir ve bileti artık `ours` değildir. Başka bir ad hemen çalışır. Askıya alınmış bir geliştirici kimseyi davet edemez ve bir şey isteyemez.

#### `test_ready_mail_limits(admin, path)`
Bir günün parçalarını kanıtlar: dörtte üçü kodun mailleri, sonrası yalnızca kodlar, onların sonu da adresini kanıtlamış oyuncular içindir. Bekleyen bir mail deneme hakkı kaybetmez. Üç günün gönderebileceğinden fazlası beklerse `queue_full`. Fazlası için son istek geçerlidir, admin Amazon'un bizden aldığından fazlasını ya da planınkinden azını veremez ve sayı plana aittir. Bütün oyunlar birlikte toplamın yarısını kullanınca kodun maillerine yalnızca az gönderenler devam eder, beşte dörtten sonra yalnızca kodlar gider.

#### `test_ready_mail_trouble(admin, path)`
Hiçbir mailin kaybolmadığını ve kodun gönderdiği hiçbir mailin iki kez gitmediğini kanıtlar. Yalnızca kimsenin onaylamadığı bir kod, aynı sözlerle bir kez daha gider. Amazon maili aldıktan sonra hata verir, bizim domain'imizin derdi yüzünden reddeder, mailin kendisini reddeder, bir saniye için çok fazla olduğunu söyler ya da tenant'ı kaybetmiştir. Tek bir geliştiriciyi durdurur: kendisi ve oyuncuları bunu duyar, herkes devam eder ve Amazon kaldırınca biter. Üç kez üst üste hiçbir şey demezse bir süre kimse denemez ve sunucu çalışmaya devam eder.

#### `test_ready_mail_stops(admin, path)`
Frenleri kanıtlar. Maillere spam diyen üç kişi bir geliştiricinin kodunun maillerini durdurur ve her biri bir kez sayılır. Kodlar devam eder, admin gerisini yeniden bırakır ve öncesi artık sayılmaz. Bir oyuna ölü adresler yazan bir yabancı kimseyi durduramaz: yalnızca yeni adreslere giden kodlar bekler. Geri dönen denemeler başka kimseyi tutmaz, orada ne kadar mail dönerse dönsün tek bir oyun da. Birçok oyunda aynı anda çıkan bir sorun ise tutar: admin ona bakana kadar herkesin yeni adreslere giden kodları bekler ve bunun için hiçbir geliştirici durdurulmaz.

#### `test_ready_mail_nodes(admin, path)`
Bir oyunuyla bir node başlatır. Ad main'dedir, adres oyunun home'unda; kod main üzerinden gider ve onu home sayar. Yalnızca ağın sunucuları mail teslim edebilir. Admin'in verdiği bir sayı ve bir durdurma node'a ulaşır, oradaki bir oyuncu da kod gelmeyeceğini hemen duyar.

### `Ansekai/backend/tests/e2e/games.py` — oyunlar, modüller, oyuncular, SDK erişimi

`connections.py` ile aynı büyük import bloğu.

#### `test_games()`
Şunları kanıtlar: oyun route'ları oturum ister; hesaplar `solo` ile ve oyun limiti 1 ile başlar; ad doğrulama (boş, 60 karakterden uzun, kontrol karakterleri, JSON olmayan content type hepsi 400); oluşturma adı kırpar; solo limiti 403 `game_limit` verir; bilinmeyen plan 400; başka site türünden plan değişikliği 400; ödemesiz ücretli plan 402 `payment_required` verir ve hiçbir şeyi değiştirmez; `give_plan` ile studio limit 5 verir; adlar harf büyüklüğünü yok sayar (409 `name_taken`); en yeni oyun ilk, tarihler `Z` ile biter; çok oyunla plan düşürme 409 `too_many_games` verir ve hiçbir şeyi değiştirmez; oyunlar hesap başına özeldir ve iki hesap aynı adı kullanabilir; live planın limiti yoktur (`None`); bir SQL-injection metni sadece bir addır.

#### `test_game_limit_race()`
Sekiz thread solo bir hesapta aynı anda oyun oluşturur: tam olarak biri 201, yedisi 403 alır ve yalnızca bir oyun vardır. Limitin yük altında tuttuğunu kanıtlar.

#### `test_modules()`
Oyun detayını ve modül ayarlarını kanıtlar: auth gerekir; başkasının oyunu 404; kötü id 404; varsayılanlar (reliable, http, chacha20_poly1305, metotlar kapalı, 32 karakterlik anahtar); yabancı değiştiremez; geçersiz delivery'ler (`smoke`; auth kaybolamaz veya düşürülemez olduğu için `unreliable` ve `sequenced` auth için reddedilir), bilinmeyen modül/mode/key exchange, auth için `encryption: none` reddedilir; delivery'yi kaydetme ve güncelleme. **`(owner, game_id)` döndürür**, çalıştırıcı bunu `test_players`'a geçirir (`Step ... gives="module game"`).

#### `test_players(owner, game_id)`
Şunları kanıtlar: kapalı metot 403 verir; anahtar gerekir (hiç yok veya yanlış 401 verir); JSON olmayan 400; kötü e-posta veya kısa parola 400; kayıt e-postayı küçük harfe çevirir ve hash'i asla döndürmez; `/api/players/me` oyuncu token'ı ister (panel cookie'si token değildir); çift e-posta 409 `email_taken`; yanlış parola ve bilinmeyen e-posta aynı görünür; giriş çalışır; token yalnızca bir oyunda çalışır; bir e-posta iki oyuna katılabilir; çıkış (logout) yalnızca o oturumu kapatır; metodu kapatmak girişleri engeller.

#### `test_sdk_access()`
Bir modül üzerindeki `sdkAccess`'i kanıtlar: varsayılan true; boolean olmalı; false iken giriş, kayıt, `me` 403 `sdk_disabled` verir, link anahtarı yok, ama panel oyuncuları yine okur; UDP'de de aynısı; oturumlar kapatılmış modülden sağ çıkar.

### `Ansekai/backend/tests/e2e/kumi.mjs` — panelin Kumi derleyicisine Node köprüsü

Bir test değil, bir betik. stdin'den JSON okur ve JSON yazdırır. `{graph, kind}` ile `compile(graph, kind)` = `{source, lines, problems}` yazdırır. `{code, kind}` ile önce `importCode` ("Code to Kumi") çalıştırır ve grafiği artı derleme sonucunu veya import hatasını yazdırır. `compile`'ı `frontend/src/lib/kumi/compile.ts` içinden, `importCode`'u `import.ts` içinden import eder; böylece testler tam olarak panelin kaydedeceği şeyi kaydeder. `kumi.py` tarafından `node` ile çağrılır.

### `Ansekai/backend/tests/e2e/kumi.py` — kaydedilen, yayınlanan ve çalıştırılan Kumi grafikleri

#### `COMPILER`
`kumi.mjs`'in mutlak yolu.

#### `kumi(graph, kind)`
`node kumi.mjs` çalıştırır (zaman aşımı 60 sn), çıkış 0'ı kontrol eder, ayrıştırılmış sonucu döndürür.

#### `node(id, type, x=0, y=0, values=None, **more)`
Tek bir grafik düğümü (node) sözlüğü kurar. Ek anahtar kelime argümanları `values` içine gider.

#### `wire(source, out, target, pin)`
`source.out-target.pin` id'li tek bir kenar (edge) sözlüğü kurar.

#### Grafik sabitleri
- `SUM`: değişkenle 1'den n'ye toplayan ve n > 100 olunca `too_big` ile başarısız olan herkese açık rpc `sum`.
- `FALL`: herkese açık rpc `fall`: Jolt Physics dünyası, statik bir kutu ve 1/60 sn'lik 120 adım boyunca bırakılan bir top; topun yüksekliğini döndürür.
- `TICKS`: tick sayısını realtime yol `ticks`'e yazan bir loop düğümü.
- `GREET`: katılan oyuncuya `hello` gönderen bir oda.

#### `test_kumi()`
İç yardımcılar `panel`, `detail`, `rpc`. Şunları kanıtlar: dokümanlarda bir `kumi` sayfası vardır ve `luau` sayfası ona işaret eder; `SUM` sorunsuz derlenir; bir grafikten oluşturulan plugin, grafiği ve kaynağı kaydedildiği gibi tutar; yayın `sum` handler'ını üretir; sürümde `kumi: True` vardır; `sum(4)` 10 döndürür ve `sum(500)` 422 `too_big` verir; grafiksiz kayıt grafiği korur, nesne olmayan grafik veya boyut sınırını aşan 400 verir, `graph: None` onu düz koda çevirir; Code to Kumi elle yazılmış Luau'yu çizer, yayınlar ve aynı şekilde çalıştırır; çizemediği kod (`while true do end`) 1. satırla reddedilir; fizik topu 0,45 ile 0,52 arasında bir yükseklikte durur; grafiklerden yapılan bir loop ve bir oda şablonu yayınlanır ve grafiklerini korur, bir şablon koda dönüşebilir.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `E2E_SLOT` | 0 | harness'ın `SLOT`'u: aşağıdaki her port slot başına 100 artar, veritabanları, keyspace ve anahtar dosyası numarasını alır |
| `E2E_NODE_BINARY` | | `start_node`'un başlattığı node'lar için başka bir derleme; iki sürümün sunucularını yan yana çalıştırmak için |
| `E2E_OLDER_NODE`, `E2E_OLDER_NODE_DIR` | | `test_older_node`, `test_plans_older_node`, `test_office_node` ve `test_log_server` için eski bir sürümün derlemesi ve onun geldiği backend klasörü |
| `PORT`..`PEER_PORT` | 4100-4107 | HTTP, sahte Google, HTTPS, TCP, UDP, gossip, sahte SMTP, peer |
| `PADDLE_PORT` | 4108 | sahte Paddle |
| `AMAZON_PORT` | 4149 | sahte Amazon SES |
| `DATABASE_PROXY_PORT` / `SCYLLA_PROXY_PORT` | 4117 / 4118 | PostgreSQL ve ScyllaDB için arıza proxy'leri |
| `SILENT_PROXY_PORT` | 4129 | sessiz oyuncu için proxy |
| `START_PROXY_PORT` | 4138 | start-waits testi için proxy |
| `DATABASE_TIMEOUT` | 3 sn | arıza testleri sırasında sorgu zaman aşımı |
| `DISK_MEGABYTES` | 4 | disk testinde tmpfs boyutu |
| `WORKERS` | 12 | fuzz thread'leri |
| `FUZZ_SECONDS` / `FUZZ_OUT` / `FUZZ_SEED` | 300 / geçici klasör / zaman | fuzz env ayarları |
| `E2E_SCYLLA_PORT`, `E2E_SCYLLA_CONTAINER`, `E2E_SCYLLA_LOGIN`, `E2E_NO_SCYLLA`, `E2E_STACKS` | 9142, ansekai-scylla-dev, ayarsız, ayarsız, geçici klasör | harness'ın env ayarları |
| `E2E_SLOWER` | 1 (`backend-ci.sh`'in sanitizer modlarında 3) | harness'ın `SLOWER`'ı: bir sunucunun tutması gereken süre bununla çarpılır, sanitizer sunucuyu birkaç kat yavaşlatır |
| Rate kuralı | modül başına en fazla 10 kural | `test_limits` 11 kuralın 400 verdiğini kontrol eder |
| `exclusiveIn` | en fazla 30 gün (2592000 sn) | daha uzunu 400 verir |
| Metin uzunluğu | 5000 karakter çok uzundur (413) | `test_content` içinde görülen content metin limiti |
| Grafik boyutu | 600000 karakterlik düğüm 400 verir | `test_kumi` içinde görülen plugin grafik limiti |
| Solo plan | 1 oyun; studio 5; live limitsiz | `test_games` içindeki oyun limitleri |

## Isıran şeyler

- `check` tüm süreci sonlandırır; "başarısızlıktan sonra devam et" diye bir şey yoktur. Başarısız bir test, sonrasındaki her testi gizler.
- Sıra önemlidir: `test_modules`, `test_players`'ın ihtiyaç duyduğu değerleri döndürür; `test_main_crash` son olmalıdır çünkü main yeni bir süreç olur; `test_disk_full` main'i yeniden başlatır.
- `call` zaman aşımlarında hata fırlatır; takılma beklenen bir cevapsa `timed` (faults.py) kullanın.
- Admin route'ları `X-Ansekai-Admin: <path>` ister; `PANEL` başlıkları olmadan sunucu ziyaretçi adresine güvenmez.
- `give_plan` SQL'i doğrudan yazar ve localhost'ta postgres kullanıcısıyla makinede `psql`/`createdb`/`dropdb` gerektirir.
- `time.sleep(2.2)` gibi uyumalar 2 sn'lik engel sürelerine uyar; bir kuralın `blockSeconds` değerini değiştirmek uyumayı da değiştirmek demektir.
- Bir proxy'yi `down` veya `hang` yapan arıza testleri `finally` içinde `up`'ı geri koymalıdır, yoksa sonraki her test başarısız olur.
- `test_disk_full` kullanıcı isim alanları yoksa kendini atlar; `test_scylla_outage` ScyllaDB yoksa atlar.
- `amazon`'u değiştiren bir `ready_mail.py` testi devam etmeden önce `calm()` çağırır, yoksa sonraki her mail aynı dertle karşılaşır. `calm`; `domain`, `simulate` ve `after` alanlarına dokunmaz, onları elle geri koyun.
- Fuzz `PATHS` regex'i C++ kaynağını okur: düz bir `"/api/..."` stringi olarak yazılmamış bir route fuzz'lanmaz.
- `test_links` içinde `UdpLink` ve `TcpLink` sayaç ve mesaj numaraları nesneler arasında elle kopyalanır (`crossed.counter = stream.counter`), çünkü sunucu replay'leri kontrol eder; bunu unutmak paketin sessizce düşürülmesine yol açar.

## Nasıl değiştirilir

1. **Yeni bir e2e testi ekleme.** Uygun dosyaya `def test_x(...)` yazın (oyunlar ve oyuncular `games.py`'ye, taşıma `connections.py`'ye). `new_account`, `give_plan`, `create_game`, `check` kullanın. Sonra `__main__.py` içinde doğru yere (ihtiyaç duyduğu şeylerden sonra) `Step(module, module.test_x)` ekleyin.
2. **Yeni bir kesinti (outage) testi ekleme.** `faults.py` içinde `try` içinde `proxies["database"]` veya `proxies["scylla"]`'yı `down` ya da `hang` yapan, `finally` içinde `up` yapan bir fonksiyon ekleyin. İstekler için `timed`, süreç için `alive()`, toparlanmayı beklemek için `back()`, admin mesajları için `alerts.waited(...)` kullanın. `__main__.py` içinde kaydedin; süreç öldüren testleri en sona koyun.
3. **Fuzzer'a yeni bir girdi öğretme.** `fuzz.py` içinde `TEXTS`'e string veya `NUMBERS`'a sayı ekleyin. Yeni route'lar ve alan adları `src/**/*.cpp` içinden otomatik bulunur. Yeni bir ikili oda biçimi için `Fuzzer.wire`'ı genişletin.
4. **Kumi grafik testi ekleme.** `kumi.py` içinde `node(...)` ve `wire(...)` ile bir grafik sabiti ekleyin, `kumi(graph, kind)` ile derleyin (kind `plugin`, `loop` veya `room`), sonra `panel("plugins/create" ...)` ve `publish` kullanın ve `test_kumi` içinde `rpc` ile çağırın.
5. **Ortak bir yardımcı veya port ekleme.** `harness.py` içine koyun; her test dosyası onu `from harness import *` ile alır. Yeni bir port sabitini diğerlerinin yanına benzersiz bir numarayla ekleyin, sonra çalıştırıcının onu sunucuya env değişkeni olarak geçirmesini sağlayın.
