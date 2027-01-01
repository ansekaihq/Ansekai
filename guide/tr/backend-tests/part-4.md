# backend-tests — bölüm 4: ağ, OAuth/MCP, operasyonlar ve oyuncu testleri

## Bu bölüm nedir

Bu dört Python dosyası, Ansekai backend'inin uçtan uca (e2e) testleridir. Ansekai oyun backend sunucusudur (hesaplar, oyunlar, oyuncular, odalar, eklentiler). "e2e", testin sunucunun içindeki fonksiyonları çağırmadığı anlamına gelir. Test gerçek bir sunucu (ve gerçek ek sunucular) başlatır ve gerçek bir oyun istemcisi ya da gerçek bir yönetici gibi HTTP, WebSocket, UDP ve TCP üzerinden konuşur. Tüm dosyalar `Ansekai/backend/tests/e2e/` içindedir.

Bilinmesi gereken terimler:

- **main**: bir ağın ilk sunucusu. Yönetim panelinin, web sitesinin ve ana veritabanının sahibidir.
- **node**: main'in ağına katılan başka bir sunucu. Node yalnızca oyunları ve odaları çalıştırır. Paneli ve sitesi yoktur.
- **member** (üye): ağdaki herhangi bir sunucu (main ya da node).
- **home**: bir oyunun verisini (oyuncular, kayıtlar, dosyalar) saklayan üye. Oyun oluşturulurken bir bölge (region) seçer ve home'u o bölgedeki bir sunucudur.
- **region** (bölge): adı olan bir yer ("Default", "Europe"). Main "Default" bölgesindedir, test node'u "Europe" bölgesindedir.
- **gossip**: üyelerin birbirine "yaşıyorum" demek için gönderdiği küçük imzalı UDP paketleri. Test bununla `GOSSIP_PORT` üzerinden konuşur.
- **peer port**: üyelerin birbirini çağırdığı TCP portu (node portu artı 6).
- **room** (oda): bir sunucuda Luau kodundan bir şablonla çalışan kısa bir maç. **plugin** (eklenti): home üzerinde, tek bir veritabanı işleminde (transaction) çalışan Luau kodu. **loop** (döngü): bir odanın tick başına çalışan kodu (tick'leri faturalanır).
- **Luau**: oyun kodunun yazıldığı küçük betik dili.
- **OAuth / MCP**: OAuth 2.1, bir programın (örneğin bir yapay zeka asistanının) bir hesap adına sınırlı yetkilerle hareket etmesini sağlar. MCP, yapay zeka asistanlarının araç çağırmak için kullandığı protokoldür; sunucu bunu `/mcp` adresinde sunar.
- **Self packet, Kumi, Kura, Tsunagi**: bu dosyalarda kullanılmaz.

Dosyalar:

1. `network.py`: en büyüğü. Bir main ile node'ların nasıl katıldığını, konuştuğunu, güncelleme aldığını, sahte paketlerle nasıl saldırıya uğradığını; oyunların, kotaların ve hold'ların sunucular arasında nasıl davrandığını test eder.
2. `oauth.py`: programlar için OAuth'u ve MCP sunucusunu test eder.
3. `operations.py`: yönetici "Operations" sayfasını (mağaza sürümleri, AWS maliyetleri, sunucular) sahte bir dış dünya ile test eder.
4. `players.py`: oyuncu token'larını, misafirleri (guest), Google ile girişi, misafir temizliğini, oyuncu listesini, oyuncular üzerindeki panel eylemlerini ve Player Data'yı (bir oyuncunun anahtar-değer kayıtları) test eder.

## Baştan sona nasıl çalışır

`__main__.py` (bu parçanın dışında) bir `Step(...)` girdileri listesi kurar. Her adım sırayla bir `test_*` fonksiyonu çalıştırır. Fonksiyonlar, `harness.py` içindeki `check(condition, "what it proves")` fonksiyonunu çağıran düz fonksiyonlardır. `check`, `FAILED in <test>: <name>` yazdırır ve ilk başarısızlıkta tüm süreci 1 durum koduyla sonlandırır. Yani bir test fonksiyonu bir iddialar listesidir ve ilk yanlış çıkan iddia çalışmayı durdurur.

`__main__.py` içindeki sıra (okunduğu haliyle): `players.test_tokens`, `test_player_goes_while_it_writes`, `test_guests`, `test_google_players`, `test_guest_cleanup`, `test_player_list`, `test_player_actions`, `test_player_data`, sonra `oauth.test_oauth`, `oauth.test_oauth_ends`, `oauth.test_mcp`, daha sonra `oauth.test_docs_mcp` (`website.test_docs`'un arkasında, admini ister), sonra diğer ağ testlerinin çoğunu kendisi çalıştıran ağ grubu `network.test_network`, `network.test_scylla_login`, `network.test_releases`, `network.test_rollouts`, sonra alerts testleri, sonra `operations.test_operations`. Yönetici çerezi (cookie) gerektirenler `needs="admin"` ile tanımlanır.

```
__main__.py
  |-- operations.start_fake()       fake GitHub/npm/stores/AWS on port 4145
  |-- server environment includes operations.environment()
  |
  |-- Step test_network(admin, path)
  |      |-- starts real nodes (start_node), joins them, kills them
  |      |-- test_homes -> test_room_network -> test_databases -> test_peer_transports
  |      |   -> test_peer_strangers -> test_quotas -> test_delete_games
  |      |   -> test_holds -> test_updates -> test_member_keys
  |      |   -> test_gossip_attacks   (called from inside)
  |-- Step test_releases, test_copies, test_files_in_copies, test_rollouts, test_two_of_one_server
  |-- Step test_operations
```

Bu dosyaların diğer dosyalardan aldığı yardımcılar (`from harness import *`, `from clients import *`, `from wire import *` ile):

- `call(method, path, body, cookie, content_type, extra, base)` `(status, headers, text)` döndürür. `extra` başlık ekler. `base` sunucuyu seçer (varsayılan main, `BASE`).
- `new_account(email)` bir hesap oluşturur ve oturum çerezini döndürür. `give_plan(cookie, plan)` bir plan atar (HTTP durumunu döndürür). `create_game(cookie, name)` `(status, headers, text)` döndürür. `game_detail(cookie, id)` oyunun JSON'unu döndürür.
- `main_sql`, `node_sql`, `sql(database, text)`: `psql` ile main ya da node veritabanında SQL çalıştırır ve metni döndürür. `cql`, `scylla_rows`: aynısı ScyllaDB için (kullanım verisinin çoğaltılan (replicated) veritabanı).
- `start_node(index, ...)`, `stop_node(process)`, `start_node_again(process, index)`: gerçek bir node süreci çalıştırır.
- `Socket`, `UdpLink`, `open_link`: WebSocket ve UDP için istemciler.

## Dosyalar

### `Ansekai/backend/tests/e2e/members.py` — bozuk ya da yanlış ellerdeki bir üye

#### `raw_public(private)`, `wait_for(condition, what, seconds=15)`
Bir anahtarın açık yarısı, hex olarak; ve bir şey doğru olana kadar soran ya da testi başarısız kılan bir döngü.

#### `class Member`
Testin oynadığı bir ağ sunucusu. Main'e bir kodla, `http://127.0.0.1:<PORT + offset>` adıyla (50; üyesi temelli çıkarılan bir testten sonraki test başka bir tane kullanır) katılır, kendi anahtarı ve sertifikası vardır. `answer(path)`, HTTP üzerinden verdiği cevaptır: status, başlıklar ve gövde ya da hiç bitmeyen baytlar için `None`. Üç thread çalışır: bir HTTP sunucusu, gossip (saniyede bir ping, her ping'e bir ack, gelen her mesaj `packets` içinde tutulur) ve gerçek bir üyenin hello'suna cevap verip sonra hiçbir şey okumayan, `hangs_up` ile de ilk çağrıyı alıp giden peer portu. `say` tek bir gossip paketi gönderir, `itself` bir paketin başındaki durumdur, `hello` main'in peer portuna gerçek bir üye gibi bağlantı açar.

#### `test_broken_member(admin, path)`
Sırayla: üyede bir oyun açılır; bir cevap `nosniff` ve `sandbox` ile, çerezi olmadan veri olarak geçer; sayfalar, betikler ve bir yönlendirme 502 `node_failed` verir; bir dosyanın baytları ek olarak gelir; bitmeyen bir cevap 64 MB'ın altında kesilir ve `node_down` verir; okumayı bırakmış bir üyeye giden on dört büyük çağrının hepsi zamanında biter, başka bir adresten gelen istek beklemez ve hiçbir çağrı iki kez varmaz; gossip'te yanlış türde alanlardan sonra main cevap vermeyi sürdürür; üyede olduktan sonra main'in sertifikası paketlerinden çıkar ve başka bir sunucunun haberi en çok 1.400 baytlık paketlerde sertifikasıyla gelir; main bilmediği bir adı sorar; kendisi hakkındaki daha yüksek bir sayının üstünden devam eder ve bunu yazar, uydurma olanı yok sayar; üyenin on yedinci bağlantısı reddedilir; admin onu çıkarınca panel, ticket, oyuncular ve main'in işleri ona dokunmaz ve bağlantıları kapanır.

#### `test_member_trips(admin, path)`
Üye, main'in bir oyununun bir odasını çalıştırır ve test onun yolculuklarını `member_call` ile `/api/network/rooms/batch` adresine gönderir. Önce üye çağrıları yarıda bırakır: oda açmak `region_unavailable` verir ve HTTP üzerinden bir başlatma gelmez. Sonra yazma olarak `data.increment` taşıyan numaralı yolculuklar; böylece iki kez yapılan bir yazma görünür: sonraki yolculukla gelen aynı yazma bir kez sayılır, 4. yolculuktan sonraki 3 ve 4 numaralılar 503 alır ve bir şey yapmaz, `second` adı birden başlar ve ondan sonraki bir `first` yolculuğu geçtir, numarasız bir yolculuk çalışır. İki yolculuk gelirken bir `psql` oturumu oyunun satırını tutar; ikisi de sırayla çalışır ve yeni değer kalır. Yalnızca lease taşıyan bir yolculuk, ondan önceki bir çağrıyı geç kılar. Üyenin yeniden başlamasından önceki, hâlâ yolda olan değişiklikler, yeni lease'i altında yaptıklarının üstüne geçmez. Sonda lease'ler: `keep` içinde 15.000 kez yazılmış tek bir token bir kez ve hızla geri gelir, kötü anahtarlı ya da fazla uzun değerli üç değişiklik dördüncüyü durdurmaz ve `release` satırı siler.

#### `test_older_member(admin, path)`
Üye format 2 konuşur ve yolculuklarını düz HTTP üzerinden 1.18 gibi imzalar. Bir `psql` oturumu oyunun satırını tutarken gelen iki yolculuk da yazılır. Veritabanı yokken bir yolculuk hiçbir şey duymaz, ne bir cevap ne de bağlantının sonu, bir beat ise 503 duyar; veritabanı geri gelince aynı yolculuk yazılır. HTTP için fazla uzun bir yolculuk da bir şey duymaz, şimdiki bir sunucununki hemen reddedilir.

#### `test_silent_region(admin, path)`
Üye bir odanın başlatılmasını alır ve 25 saniye sonra cevap verir. Bir plugin orada altı oda açar: çağrı 3,5 saniyeden kısa sürede döner, sonraki çalıştırma beklemez, üyeye en çok üç kez sorulur ve her kayıt loglarda bir satırla kapanır. Ondan sonra `rooms.create` hemen `region_unavailable` verir.

#### `test_failing_writes(admin, path)`
Bir `psql` oturumu bir oyuncuyu bir yazmanın beklediğinden uzun tutar: cevap yazmaların nereye kadar geldiğini söyler (`written`), ondan önceki kaydedilir ve sonraki bir yolculukla her biri bir kez yazılır; kalıcı olarak yanlış olan bir kez söylenir. Her zaman çok yavaş olandan ikinci denemesinde vazgeçilir. Aynısı veritabanı uzaktayken ve yirmi yolculuk boyunca bağlantılarını bitiren bir veritabanıyla.

#### `test_calls_beside(admin, path)`
Bir yolculuğun yazması tutulan bir satıra rastlarken, onunla ilgisi olmayan çağrılar cevabını hemen alır, aynı oyuncu hakkındaki null olarak döner. Yazma, bir çağrı onu bekleyene kadar on iki saniye boyunca vazgeçilmeden yeniden gelir. Parça kabul etmeyen bir sunucunun, yolculuklarının adı olsa da olmasa da, öteki bütün yazmaları bir kez yapılır. Aynısı, üyenin tuttuğu bir oyuncunun değişiklikleriyle. Takılmış bir yazma, dakikalar sonraki bir başkası için iz bırakmaz.

#### `test_writes_in_parts(admin, path)`
Öteki taraf: üye bir oyunun home'udur ve beş yazmadan ikisinin yapıldığını söyler. Odanın sunucusu ötekileri ve onları bekleyen çağrıyı yeniden getirir; her yazma bir kez ve sırayla ulaşır.

#### `test_busy_row(admin, path)`
Üç oturum, bir oyunun sayılarını her biri 0,6 saniyeliğine sürekli arka arkaya ister. 42 saniye boyunca bir oda her yarım saniyede bir artırır: sonunda her biri oradadır ve hiçbirinden vazgeçilmez.

#### `test_silent_server(admin, path)`
Üye, bir odayı kapatma ya da oyuncu ekleme çağrılarını alır ve hiçbir şey söylemez. Yedi oda kapatan bir çalıştırma, istekler kayıtlardayken 1,5 saniyede biter, üyeye yalnızca birkaç kez sorulur ve altı oyuncu ekleyen bir çalıştırma 11 saniye içinde sona erer.

#### `test_close_and_write(admin, path)`
Kod, başka sunucudaki bir odayı bitirir ve o oda yazarken aynı çalıştırmada yazar: hiçbiri ötekini beklemez.

#### `test_many_starts(admin, path)`
Kod, 150 ms uzaktaki bir sunucuda kırk oda açar: sonuncunun oyuncusu 5 saniye içinde girer ve sonraki çalıştırma yine odasını bekler. Sıranın çok gerisindeki bir odanın on iki oyuncusundan ikisi bekler, ötekiler hemen `busy` duyar. Yolda on iki odası olan bir oyun hemen silinir, her birinin isteği kaydındadır.

#### `test_lost_answers(admin, path)`
Üye oyuncuları tutar ve cevap vermez: bir client'ın increment'i `connection_lost` ile biter ve home'da sayılmaz, bir set yazılır. Bu oyunculardan sekizini isteyen ikinci bir üye cevabını 8 saniyeden kısa sürede alır. Aynı toplamla üç kez gelen bir beat bir kez sayılır, toplamı olmayan olduğu gibi sayılır.

#### `test_slow_games(admin, path)`
Üye, odaları main'de çalışan beş oyunun home'udur ve dördünün yolculuklarına 11 saniye sonra cevap verir. Beşincisi devam eder: hiçbir iki yolculuğunun arası 2 saniyeyi geçmez.

#### `test_slow_worlds(admin, path)`
Üyenin world'lü odalar için bir dakikadan uzun zamana ihtiyacı vardır. Başka bir oyunun odası orada hem bu arada hem main büyük olandan vazgeçtikten sonra başlar, yalnızca world'lü oyun `region_unavailable` alır.

#### `test_home_starts_again(admin, path)`
Main bir yolculuk ve bir beat alır ve yeniden başlar. Aynıları, üstlerinde bir yazmayla bir kez daha gelir: her yazma ve odanın kullanımı bir kez sayılır.

#### `test_join_while_it_starts(admin, path)`
Üyenin bir odayı başlatması 1,2 saniye sürer. Bu arada katılan bir oyuncu başlatmadan sonra oraya gönderilir ve bilet alır. Başka bir oda başlarken yapılan on id tahmini hemen cevaplanır.

#### `test_home_takes_less(admin, path)`
Üye bir oyunun home'udur ve 60.000 bayttan uzun her yolculuğu 431 ile reddeder. Başta meşguldür ve bu arada buradaki bir oda 150 büyük ve 450 küçücük değer yazar: birkaç retten sonra hepsi daha kısa yolculuklarla ulaşır.

#### `test_member_quic(admin, path)`
`aioquic` ile peer portuna QUIC konuşur. aioquic'te bağlantının bir sırrını veren bir çağrı yoktur; test, el sıkışma anahtarlarını türetirken exporter sırrını saklar ve hello'nun imzasını ondan yapar. `/api/site` çağrısı cevaplanır, beş saniye sonra yine; sonra admin üyeyi çıkarır ve bağlantı sekiz saniye içinde kapanır.

#### `test_far_clock(admin, path)`
Main'i, veritabanında bir ay ilerideki bir gossip numarasıyla yeniden başlatır. Üye tam o numarada main'in suspect olduğunu söyler ve main onun bir üstüne çıkar. Sonra veritabanı numarayı unutur: tek başına iddia ve yanlış imzalı daha yüksek bir numara hiçbir şeyi değiştirmez, main'in kendi attığı imzayla gelen iddia onu yeniden o numaranın üstüne çıkarır.

#### `test_forgotten_member(admin, path)`
Bir `psql` oturumu üyenin satırını tutar. Admin üyeyi unutur ve satırı bekler, sonra üye susar; main onun yeni durumunu yazmak ister ve arkada bekler. Orada bekleyen kimse sunucunun ayarlarını tutmaz. Oturum bitince satır gitmiş olmalı ve geri gelmemelidir; temiz bir sunucu aynı adla katılır.

#### `test_member_addresses(admin, path)`
Makinenin başka bir adresindeki biri (`Elsewhere`, `127.0.0.66`) bir üyenin taze paketlerini yeniden gönderir. Main ona birkaç kez kim olduğunu sorar ve üyeye bulunduğu yerde sormaya devam eder. Sonra üyenin anahtarıyla cevap verir, paketleri aktaran biri gibi: üye kendi yerinden de cevap verir ve orada kalır. Ancak gerçek üye susunca onun adresi olur, adresi bir dakika içinde firewall dosyasına girer ve üye yeniden ayakta sayılır. Başka bir üyeye, şimdiki gossip anahtarı altında onun adresini taşıyan bir not yazılır. Admin ilkini çıkarır, anahtar değişir ve not hâlâ dururken adres dosyadan gider.

### `Ansekai/backend/tests/e2e/new_games.py` — hangi sunucular yeni oyun kabul eder

#### `test_new_games(admin, path)`
`Member` ile üç sunucu oynar, ilki kurulumunda hayır demiştir. Açık sunucusu olmayan bir bölge sunulmaz ve açık olanlarla birlikte 409 `region_closed` verir. Yalnızca admin, ağın bir sunucusu ve bir evet ya da hayırla değiştirir; ağın hiçbir haberi anahtarı çevirmez. Ağın kendiliğinden geri getirdiği bir satırın anahtarı kapalıdır. Kapalı bir sunucunun oyunları sürer. Main kapalıyken bölge söylemeyen bir çağrı açık olana gider; hepsi kapalıyken bir oyun yapmanın her yolu 409 `new_games_closed` verir: panel, bir jam (yeri boş kalır), bir program ve MCP üzerinden bir asistan. Sonda yarışlar: `psql`, oyunu yapılırken bir hesabın satırını tutar ve admin o sırada seçilen sunucuyu kapatır, oyun başka birine ya da hiçbir yere gider; ve anahtar, yazılmakta olan bir oyunu bekler.

### `Ansekai/backend/tests/e2e/office.py` — kopyadan geri gelen bir main

`RootKey` sahibin bilgisayarıdır: parolasız bir kök anahtar ve gerçek `deploy/paper.sh`. `Network`, node'ların veritabanlarında bir main ve node'lar başlatır, kurar; hesaplar, oyunlar ve abonelikler için yardımcıları vardır. `copy_of` ve `put_back`, `pg_dump` ve `pg_restore`'dur; `restoring` bir geri yüklemenin yeni makinede bıraktığı klasörü yazar; `command` programı `--after-restore` gibi bir seçenekle çalıştırır. `start_on`, zaten var olan bir veritabanında sunucu başlatır: eski portlarında aynı makinedir, başkalarında kendi dosyaları olan ikinci bir makine.

#### `test_office_papers`, `test_office_restore`, `test_office_own_name`, `test_office_cut_off`, `test_office_alone`, `test_office_late_server`, `test_office_node`, `test_office_late_events`, `test_office_signed_out`, `test_office_slow_node`
Her birinin neyi kanıtladığı [ARCHITECTURE](../../../backend/tests/ARCHITECTURE.tr.md#e2eofficepy) içindedir. Ağın sunucularını bir sinyalle durdururlar (`SIGSTOP` kesik bir hattır: bağlantı açılır ve kimse cevap vermez) ve testlerin Paddle'ından ne kadar ücret istendiğini sayarlar (`charged`). Testlerde `ANSEKAI_OFFICE_CHECK` bir saniyedir, başka yerde dakikalar süren burada saniyeler sürer.

### `Ansekai/backend/tests/e2e/network.py` — üyeler, gossip, sunucular arası odalar, kotalar, hold'lar, sürümler, rollout'lar

Bu dosyada 15 test fonksiyonu ve 5 küçük yardımcı vardır. Paket sahteciliği yaptığı için çok şey import eder (kripto, soketler, subprocess). Import'ları `import worlds` ile (`test_room_network` içinde bir dünya dosyası yüklemek için bir kez kullanılır) ve üç yıldızlı import ile biter. Bu testlerin hepsi tüm test kurulumunu gerektirir (bir main, docker konteynerinde ScyllaDB, node'lar için ikinci ve üçüncü bir Postgres veritabanı, `NODE_DATABASES`). `harness.py` içinde tanımlı diğer kullanılan adlar: `MAIN_NAME` (main'in diğer üyelerce bilinen adresi), `GOSSIP_PORT` (4105), `PEER_PORT` (4107), `BASE`, `DATABASE`, `ADMIN` (psql yönetici argümanları), `server_environment`, `SCYLLA_KEYSPACE`, `SCYLLA_CONTAINER`, `PANEL`.

#### `test_network(admin, path)`

Büyük hikâye testi. `admin` yönetici çerezidir, `path` gizli yönetici yoludur (`X-Ansekai-Admin` başlığında gönderilir). `__main__.py` içinden bir kez çağrılır. İçinde `network`, `join`, `admin_call`, `setup`, `late_pending`, `statuses`, `wait_until`, `ask_key`, `shared`, `remote_down`, `region_outage`, `n9_status` yardımcıları vardır. Her iddia, sırayla:

- Kurulum bir ağ kurdu: sayfa id'sini (12 hex) verir, açık kod ve anahtar yoktur; main ilk üyedir (rol main, durum alive); ağ sayfası yalnızca yöneticiye açıktır (yanlış yönetici yolu 404 verir).
- Bir katılım kodu (`join_code`) `ansekai-join:<id>:<64 hex>:<main'in ticket anahtarı>:<main'in adı>` biçimindedir; veritabanında yalnızca SHA-256'sı vardır; onu yalnızca admin yapar.
- Katılma (`POST /api/network/join`): yanlış bir kod, kod olmayan bir metin, ağ anahtarı ve başka bir ağın kodu 403 `wrong_join_code` verir; bir sunucunun adresi olmayan adlar (`-o.example.com`, bir yol, addan önce bir kullanıcı) 400 `invalid_name` verir; main'in kendi adı 409 verir. Tek bir ad için olan bir kod başkasını almaz; geri alınan (`uninvite`) ya da bir saatten eski bir kod hiçbir şeyi açmaz. Yalnızca 5 ile 6 arası biçimleri destekleyen bir node 426 `protocol_unsupported` alır. `X-Ansekai-Protocol: 9` başlığı 426 verir. Ağ sayfası main için "1.25.0" yazılımını, biçim 3'ü ve protokol `[2, 3]`'ü gösterir (not: sürüm numarası testte yazılıdır, bu yüzden sürüm artırımı testi bozar).
- `ANSEKAI_INSECURE_NETWORK=false` ile başlatılan bir node, düz HTTP üzerindeki bir main'i ve IP olan bir adı (`insecure_name`) reddeder.
- Normal bir node: dış bir istemci adresinden `/api/setup` 404 verir (kurulum yalnızca yereldir); kod olmayan bir metin `invalid_code` verir; cevap vermeyen bir main `main_unreachable` verir; bölge olarak `<b>` `invalid_region` verir; yanlış bir kod `wrong_join_code` verir; main'in başka bir anahtarını taşıyan bir kod, o adresteki sunucu ne cevaplarsa cevaplasın `main_unreachable` verir; doğru kurulum üye listesiyle 201 verir; ikinci kurulum 404 verir.
- Node'un sitesi yoktur: `/api/site` `role: node` der; `/api/games` ve `/api/auth/login` 404 verir; oyuncu giriş rotası vardır (kötü anahtar için 401).
- Main node'u tanır. Main'in adını değiştirmek 409 `name_locked` verir.
- `test_homes`'u çağırır, sonra node'a bir oda satırı ekler ve main'in `/api/site/numbers` içindeki "matches" değeri main sayısı artı node sayısına eşit olana kadar bekler. Bir node üzerinde `/api/network/numbers` dışarıdakilere 404 verir.
- `test_room_network`, `test_databases`, `test_peer_transports`, `test_peer_strangers`, `test_quotas`, `test_delete_games`, `test_holds` (yeniden başlatılmış olabilecek node'u döndürür), `test_updates` çağrılır.
- Node'u durdurur, home'u kapalıyken bir oyun oluşturur (durum 202, `pending`, sayfasında `game_pending`), node'u yeniden başlatır ve main oyunu açana kadar bekler.
- Kullanılmış bir kod artık hiçbir şeyi açmaz. İkinci bir node `.env` değerleriyle (bir katılım koduyla `ANSEKAI_NETWORK_KEY`, `ANSEKAI_NODE_NAME`, `ANSEKAI_REGION`) katılır. Bir node kimseyi kabul etmez (`not_the_main`) ve alınmış bir ad altında iyi bir kod 409 `name_taken` verir.
- Gossip ikinci node'u main'e taşır (`statuses`). `test_member_keys` çalışır. İkinci node'u durdurmak onu 25 saniye içinde `dead` yapar, ilki `alive` kalır. Ölü node için, daha yüksek incarnation ile, başka bir üyenin imzaladığı sahte bir UDP "alive" yok sayılır. Yeniden başlatmadan sonra yine alive olur (daha yüksek incarnation kazanır). `test_gossip_attacks` çalışır.
- Yönetici ile çıkarma: `POST /api/admin/network/remove` `{"removed": name, "games": 0}` döndürür; gossip anahtarı değişir ve diğerlerine hemen verilir; ağ sırrı da değişir ve diğerlerinde yenisi vardır; çıkarılmış bir ad yeniden katılamaz ve kod alamaz (`name_removed`); `ask_key` (`POST /api/network/key`, node sırrının HMAC kanıtı ve anahtarıyla bir imza) çıkarılan node için `removed` der, ilk node için çalışır ve unutulan üyeleri listeler, kötü bir sır ya da imzasız sır için `wrong_proof` verir ve yeni bir member key ayarlamaya çalışan yalnızca-sır 403 alır. Gossip yeni anahtarla devam eder.
- Yeni ortak anahtarlar (`POST /api/admin/network/renew`): gossip anahtarı ve ağ sırrı main'de ve node'unda hemen değişir. Daha önce başarısız olan bir kod yine de "n9.example.com"u kabul eder; ondan sonra ad kendi sunucusunda kalır (`name_taken`).
- Home node durur: panel `down` görür, `/api/site/status` üzerinde `region_down` nedenli bir olay (incident) açılır ve `operational` false olur, oyun sayfası 503 `node_down` verir, diğer sunucuların oyunları hâlâ çalışır.
- `finally` içinde: node'u durdurur, node veritabanlarını siler. Sonrasında: yalnızca bir çağrıyla katılmış ve hiç çalışmamış n9 şüpheli (suspect) ya da ölü (dead) olmalı, ve yeni bir oyun yine yanıt veren ve açık bir sunucuda oluşturulabilmelidir.

Yan etkiler: süreç başlatır ve öldürür, veritabanlarına yazar, sahte UDP gönderir. Risk: çok sayıda zamanlama beklemesi (`test_homes` içinde 70 sn'ye kadar), bu yüzden yavaştır.
Düğüm yeniden başlamadan önce dosyalarının yanına bir ölüm kaydı yazılır: main orada neyin dinlendiğini gösterir ve yönetici onu yalnızca main üzerinden kaldırır.

#### `test_main_moves()`
Kendine ait bir main ve iki node, `harness.Names` adları altında: yalnızca bu sunucuların okuduğu, `/etc/hosts` yerine geçen bir dosya (`unshare`; testler bir konteynerde root olarak çalışıyorsa gerçek dosya). Bir node'un adı kimsenin dinlemediği bir yere götürür, yani ona ancak önce o yazınca ulaşılabilir. Main'in adı makinenin başka bir adresine yönlendirilir; test orada dinler ve her paketi diğerlerine gönderir: kimse onu main sanmaz ve üyelerin cevap verdiği yerler firewall dosyasında kalır. Main, diğerlerinin nerede olduğuna dair bir not olmadan üçüncü bir adreste geri gelir ve herkes onu yeniden başlatmadan 90 saniye içinde bulur. Sonra ara vermeden bir kez daha taşınır.

#### `test_updates(admin, path, node, node_url)`

"Update drain" (güncelleme boşaltma) mekanizmasının çalıştığını kanıtlar. Yeni bir sürüm almak istenen node yeni oda açmaz, çalışan odaların bitmesine izin verir ve odalar bitince kurulum yapar. İstek `<node files>/update/request.json` dosyası olarak gelir (`ask(deadline)` yazar, `release.sh`'ı taklit eder); node, `rooms` sayısı içeren `status.json` ile yanıt verir. Adımlar:

- Bir sahip (owner), plan `live`, oyun, e-posta/şifre yöntemi, bir oyuncu, `ansekai.stop` işleyicisi `upd/stopped` gerçek zamanlı (realtime) değerine 1 ekleyen `upd` oda şablonu yapılır, yayımlanır, bölgeler önce Europe sonra Default seçilir.
- Europe'ta iki oda açılır (`empty` ve `busy`); bir oyuncu WebSocket ticket'ı ile `busy` odasına katılır; `hello` oyuncunun içeride olduğunu gösterir.
- İstekten önce `member()["update"]` None'dır ve son tarihi (deadline) taşımak 409 verir.
- `ask` sonrasında main gossip ile öğrenir (`update` ayarlanır), status.json 2 oda der, oyuncular için bölge listesi Europe'u gizler ve yeni bir Europe odası main üzerinde Default'a gider. Yalnızca Europe seçiliyken oda açmak 503 `region_updating` verir.
- Boş oda `update` nedeniyle kapanır, `stop` işleyicisi çalışmıştır ve verisi home'a ulaşmıştır; meşgul oda devam eder.
- Yönetici son tarihi şimdiye ayarlar (`POST /api/admin/network/update`); oyuncu `update` nedeniyle bir `room.closed` olayı alır; status.json 0 oda gösterir.
- request.json'u silmek node'un yeniden oda almasını sağlar (yeni Europe odası node üzerinde çalışır) ve status.json kaybolur.
- Node'u durdurmak odalarını "the server stopped" nedeniyle bitirir, home bunu hemen duyar ve `stop`, sunucu gitmeden önce çalışmıştır. Node'u yeniden başlatır ve döndürür.

Yeni node sürecini döndürür (çağıran onu kullanmaya devam etmelidir).

#### `test_peer_transports(admin, path, node_url, remote_game)`

Üyelerin birbirini TCP, QUIC ya da HTTP üzerinden çağırabildiğini ve rotaların bunu umursamadığını kanıtlar. `/api/admin/network` okunur (varsayılan `transport` `tcp`, node `peerPort` değeri node portu artı 6), `pick("pigeon")` `invalid_transport` verir. tcp, quic, http için sırayla: `POST /api/admin/network/transport` ile ayarlar, oyunu main'den 3 kez okur (main node'a yönlendirir) ve taşıma başına `calls` sayacının en az 3 arttığını, `fellBack` değerinin artmadığını kontrol eder. TCP'ye dönerek biter.

#### `test_peer_strangers(admin, node_url, remote_game)`

Peer portunun yabancılara karşı güvenli olduğunu kanıtlar. Hello göndermeden 300 düz TCP bağlantısı açar; 256'dan fazlası açık kalamaz (`held <= 256`); HTTP çöpü gönderen bir bağlantı hemen kapatılır; üyeler birbirine hâlâ ulaşır; tüm sessiz bağlantılar birkaç saniye sonra kapatılır. `closed(connection)` yardımcısı, bloklamayan bir recv boş döndüğünde ya da bir işletim sistemi hatası verdiğinde True döndürür. `finally` içinde tüm soketleri temizler.

#### `test_room_network(node_url)`

En uzun test: main'in bir oyunu, başka bir bölgedeki bir node üzerinde oda çalıştırır. Yardımcılar: `player`, `panel`, `client`, `listing`, `read`, `wait_for`, `say` (bir WebSocket mesajı gönderir ve yanıtını bekler, olayları tamponlar), `event` (adlandırılmış bir olayı bekler), `outside`, `steps`, `graphs`, `flag`, `held_again_after`. `far` şablonu (Luau) tick'leri gerçek zamanlı veride sayar, `steps` oyuncu verisini artırır, mesajlara yanıt verir, cache kullanır. İddialar:

- Bölgeler: başta yalnızca Default seçilidir; Europe'ta oda açmak ya da eşleştirme yapmak `region_not_allowed` verir; iki bölge seçmek çalışır; iki bölge seçen Solo planı 403 `too_many_regions` alır; SDK bölge listesi `Default` ve `Europe`'tur (node, ping atılacak "probe" adresi olarak).
- Bir Europe odası node üzerinde çalışır, kayıt main'de kalır, kod oyunun verisini main üzerinden okur ve yazar, panel `node` görür. Katılma, node url'sini ve yalnızca node'un kabul ettiği bir ticket döndürür (main 401, node 101 WebSocket verir).
- Üye çağrısı kontrolleri (`member_private` ile imzalanan `member_call`): home olmayan bir üye ticket üretmez (404) ve bir odayı kapatamaz; home (main) kapatabilir. Bir üye main'den bir oyunun home'unu sorar (`/api/network/rooms/home`). Yalnızca home olduğunu iddia eden bir üye oda başlatamaz (`/api/network/rooms/start` 404 verir). Bir üye `/api/network/rooms/batch` yolunu yalnızca şu anda oda çalıştırdığı oyunlar için kullanabilir (bir saat önce kapanmış bir oda 404 verir).
- Veri: node oyuncunun verisini tutar ("lease", `data_leases` tablosunda) ve değişiklikleri sonra gönderir; home okuması yine de onları görür. Hatalar home'dan gelir (`badKeyFailed`). Tick yazmaları sırayla gelir ve gelmeye devam eder. Home üzerindeki bir panel yazması node'un kopyasına kendiliğinden ulaşır. Steps saymaya devam eder, home üzerindeki bir yazma (steps 100000) node'a gider ve sayma sürer; eski bir `version` 409 verir. Bir `buy` eklentisi tek bir işlemde okur ve yazar, veri home'a gelir ve lease'e geri döner. Home'da değişen bir Cache anahtarı node'un kopyasına ulaşır; test gecikmeyi yazdırır ve orta gecikmenin 0.5 sn altında olmasını ister. Home veriyi her geri aldığında lease bekleme süresi uzar (ikinci bekleme birincisinden 1 sn'den fazla uzundur).
- Bulut kayıt alanı: `users.storage_bytes` sınıra yakın ayarlandığında (500000000000 - 8000), node üzerinde 11000 baytlık bir yazma `storage_full` ile reddedilir, 100 baytlık bir yazma geçer; değer `finally` içinde geri yüklenir.
- Grafikler: main'in `/api/game/metrics` değeri node odasını, oyuncuları, tick'leri, gönderilen ve alınan baytları sayar. Oyuncular ve loglar home'a ulaşır.
- Kapatma: panel kapatması node'a gider ve oyuncu `panel` nedeniyle `room.closed` duyar. Bir bölgede eşleştirme orada bir oda açar; bir oyuncu orada oda oluşturabilir ve diğerleri listeleyebilir; `ansekai.rooms.create` kullanan bir eklenti Europe'ta oda açabilir. Sonunda tüm odalar kapatılır.
- Dünya dosyaları: bir dünya yükler (`worlds.upload_world`, `worlds.arena(5)`), panel onu main üzerinden indirebilir (sihirli baytlar `AWLD` ile başlar), o dünyaya ait odası olmayan bir üye `/api/network/worlds/piece` için 404 alır ve o dünyayı kullanan node üzerindeki bir oda bir `castShape` çalıştırır ve sonucu olarak `{"wall": 4.5}` saklar.

#### `test_homes(admin, node_url)`

`{"local": id, "remote": id}` döndürür. Yöneticiye `live` planı verir. İddialar: main, `ANSEKAI_MEMBERS_FILE` dosyasını dakikada bir yazar (ilk satır `#` ile başlar, sonra `127.0.0.1`), root güvenlik duvarı aracı bunu kullanır; `/api/regions` Default ve Europe'u sunucu sayıları ve bir `probe` ile listeler; `/api/regions` bir oturum gerektirir; bir node üzerindeki `/api/network/ping` CORS'a ve `Cache-Control: no-store` değerine sahiptir. Bilinmeyen bölgeli bir oyun `unknown_region` verir; bölgesiz oyun Default kalır; bir Europe oyunu node üzerinde oluşturulur. Main, panel okumalarını ve değişikliklerini home'a yönlendirir. Başka bir hesap onu göremez (404). Oyuncular home üzerinde kaydolur; main home url'siyle 421 `wrong_home` yanıtı verir; `/api/network/home` SDK'ya home'u söyler (main oyunu için boş, bilinmeyen anahtar için 404); bir dosya bağlantısı home'a yönlendirir. Bir panel ticket'ı (`/api/game/ticket`, `t2.` ile başlar) paneli home ile doğrudan konuşturur, yalnızca o tek oyun için, yalnızca bir başlıkta (adres biçimine yalnızca dosya baytları için izin verilir), sahte olan başarısız olur, ticket ile yüklemeler çalışır. Bir panel ticket'ı üye rotalarını çağıramaz (`/api/network/games`, `/drop`, `/stop`, `/users` 404 verir) ve sahibin planını değiştiremez.

#### `test_quotas(admin, node_url, homes)`

Bulut kayıt kotasının sunucular arasında sayıldığını kanıtlar. Her sunucu ScyllaDB `signed_usage` tablosuna kendi imzalı satırını (ve `account_usage` içine imzasız birini) yazar. Kontroller: node ve main satırlarını yazar; `/api/game/usage` içindeki `storage.accountUsed` her iki toplama eşittir; ağda hiç olmamış sunucuların satırları sayılmaz; çıkarılmış bir sunucunun satırı da (anahtarı `network_removed` içinde, `http://elsewhere.test`) sayılmaz; üye olunca sayılır ve hesabı plan sınırına (500 GB) yaklaştırır ve bunun üzerindeki bir yazma 403 `storage_full` verir, geri kalan kullanılabilir. ScyllaDB 17 saniye duraklatıldığında (`docker pause`) bir sunucu kalanın yalnızca eşit bir kısmını (üçte birini) kullanır; duraklatma kaldırılınca planın tamamı yine sayılır. Son olarak bir oyuncu yüklemesi fatura için `monthly_usage` içine bir satır yazar ve node üzerindeki `POST /api/network/usage` 404 verir (onu yalnız ScyllaDB'si olmayan bir ağın main'i alır, bkz. `shares.py`). Bir node'daki bir oyunun hile raporları oyuncuların e-postalarını paneldeki sahibe gösterir, bir deploy anahtarına göstermez.

#### `fresh_key()`

64 hex karakterlik yeni bir Ed25519 açık anahtarı döndürür. Her katılma bir member key belirtmelidir; testler bunu üretmek için çağırır. `join` ve birkaç kontrol tarafından kullanılır.

#### `member_private(database)`

Verilen veritabanının `site_settings` tablosundan `member_private` okur. Bunu elinde tutan bir test, ele geçirilmiş bir üyeyi oynar. Hex metin döndürür.

#### `signed_by(private, data)`

Baytları bir Ed25519 özel anahtarıyla (hex) imzalar ve imzayı hex bayt olarak döndürür. Gossip paketleri ve imzalı üye çağrıları için kullanılır.

#### `gossip_packet(message, packet_format=1, signer=None)`

Bir üyenin yaptığı gibi bir UDP gossip paketi kurar: 1 biçim baytı, sonra 16 baytlık kısaltılmış bir HMAC-SHA256 (main'in `gossip_key` anahtarıyla, ağ kimliği, biçim baytı, imza ve gövde üzerinden), sonra imza (yalnızca bir `signer` verildiğinde, biçim 2), sonra milisaniye cinsinden `ts` zaman damgası içeren JSON gövde. Biçim 1 yalnızca paylaşılan gossip anahtarıdır. Biçim 2 üyenin kendi imzasını ekler (128 hex karakter).

#### `member_call(base, path, body, member, signer=None, receiver=None, nonce=None)`

İmzalı bir sunucudan sunucuya HTTP çağrısı yapar. Başlıklar: `X-Ansekai-Member` (ad), `X-Ansekai-Member-Time`, `X-Ansekai-Member-Sign` (`member\ntime\npath\nbody` üzerinde gossip anahtarıyla HMAC) ve bir `signer` varsa ayrıca `X-Ansekai-Member-Signature` (Ed25519), `X-Ansekai-Receiver`, `X-Ansekai-Nonce` ve `X-Ansekai-Addressed` (`call`, alıcı, nonce ve gerisi üzerinde Ed25519). Verilmezlerse alıcı `base`'deki sunucudur, nonce rastgeledir; boş bir alıcı, onlardan önceki bir sürüm gibi üçünü de dışarıda bırakır. `(status, answer_text)` döndürür.

#### `test_scylla_login(admin, path)`

ScyllaDB girişini, giriş isteyen bir kümeye (PasswordAuthenticator) karşı kanıtlar. Yalnızca `E2E_SCYLLA_LOGIN=user:password` ile çalışır, o kümenin portu ve konteyneri `E2E_SCYLLA_PORT` ve `E2E_SCYLLA_CONTAINER` içindedir; yoksa atlandığını yazdırır. Giriş yokken main bağlı değildir; yanlış bir şifre `scyllaProblem` içinde söylenir; doğrusu yeniden başlatmadan bağlanır. Ondan sonra yazılan yanlış bir şifre bağlantıyı olduğu gibi bırakır ve `scyllaProblem` kabul edilmediğini söyler; doğrusu bunu temizler.

#### `test_databases(admin, path, node_url)`

Ağ sayfasının her sunucunun hangi veritabanlarına ulaştığını söylediğini kanıtlar: onu yalnızca admin görür ve bir node'a yalnızca main sorabilir. İki sunucu da PostgreSQL ve ScyllaDB'yi bağlı gösterir (`WITH_SCYLLA` yoksa ScyllaDB null). Orada yazılan bir giriş (`/api/admin/network/scylla`) node'a ulaşır; sayfa kullanıcısını ve bir şifre olduğunu gösterir ama şifreyi asla; ikisi de onunla devam eder ve boş bir kullanıcı onu kaldırır.

#### `test_member_keys(admin, path, network, node_url, second_url)`

Her üyenin kendi imza anahtarı olduğunu ve ele geçirilmiş bir üyenin başkası adına konuşamayacağını kanıtlar. İddialar: her üyenin `signs` değeri true'dur; ilk node'un anahtarından, ikinci olduğunu iddia eden biçim 2 bir ping yanıtlanmaz; başka bir ad için biçim 1 yanıtlanmaz; node'un kendi ping'i yanıtlanır. Üye çağrıları: imzalı kendi çağrısı (`/api/network/rooms/beat`) 200 verir; yalnızca gossip anahtarı 404 verir; başka üye için imzalı 404 verir. Alıcısı başka bir üye olan, daha önce gelmiş bir nonce taşıyan ve alıcısı olmayan bir çağrı da 404 verir. İkinci node en fazla 20 açık sorun bildirir (`/api/network/alert`, sonra 429) ve başlıkları `<node> says: ` ile başlar. Bir `beat`, son beat'ten bu yana geçen sürenin izin verdiğinden fazlasını faturalayamaz (çok büyük sayılar loop tahminini 1 doların altında tutar), sıfırın altında faturalayamaz ve bir odanın bitişi yalnızca bir kez sayılır. Bir gün önce kapanmış bir oda yalnızca kapanış zamanına kadar faturalanır ve ilk sonucunu korur. Anahtarı olmayan adlar (main, bilinmeyen bir üye, node'un kendisi) `/api/network/alert`, `/api/network/rooms/batch` ve beat üzerinde 404 alır. Yalnızca gossip anahtarıyla ham peer port hello'su (`AKP1` sihirli değeri, ad, zaman, nonce, MAC) kimseye açılmaz.

#### `test_gossip_attacks(network, node_url)`

Gossip'in paylaşılan anahtarla bile taklit edilemeyeceğini kanıtlar. Uydurma üyeler (`http://evil.test`, sahte imzalı sahte bir sertifika) yok sayılır; bir üye başka birini ölü ilan edemez (`alive` kalır); iki uydurma ad iki suçlayan değildir (node 2 saniyelik sorgulama boyunca `alive` kalır); bilinmeyen bir addan biçim 1 ping yanıt almaz; biçim 2 iyi bir ping tam olarak bir imzalı ack alır (`acks(seq)` yardımcısı paketleri okur); aynı paketin tekrarı (replay) yok sayılır; biçim 9 yok sayılır.

#### `test_delete_games(admin, node_url)`

Oyun silmeyi kanıtlar. Yardımcılar `create` (bir oyun yapar ve e-posta/şifreyi açar), `wait_until`, `delete`. İddialar: ad yeniden yazılmalıdır (`name_mismatch`); uzak bir oyunu ve bir main oyununu silmek çalışır ve `deletedAt` değerinden sonra bir `purgeAt` (60 gün) döndürür; silinmiş oyunların istemcileri iki sunucuda da 403 `game_stopped` alır; panel artık onları göstermez (404 ve listede yok); ikinci silme 404 verir; ad serbest kalır. `deleted_at` 61 gün öncesine ayarlandıktan sonra home ve main onu temizler (`purged_at`), oyuncular gider ama oyun kaydı fatura için kalır.

#### `test_holds(admin, path, node, node_url)`

Hesaplar üzerindeki yönetici hold'larını (suspend, ban) kanıtlar. Node'u döndürür (yeniden başlamış olabilir). İddialar: yönetici listesi `/api/admin/users` hesapları/oyunları/hold'lu olanları sayar; arama çalışır; yönetici olmayanlar 404 alır; yönetici kendine hold koyamaz (`cannot_hold_admin`). Bağlı bir oyun istemcisi soketi, sahibi askıya alındığında (suspend) saniyeler içinde kesilir (`closed_soon`); oyuncu girişi `game_stopped` verir; panel hâlâ açılır ama bir değişiklik 403 `account_suspended` verir; `/api/auth/me` hold'u gösterir. Kaldırmak oyunları yeniden başlatır. Bir ban hesabın oturumunu kapatır, giriş 403 `account_banned` verir. `status_until` süresi geçmiş bir hold her iki veritabanında da yok sayılır. Home kapalıyken, planı iptal etmek ve askıya almak main tarafından hatırlanır ve yeniden başlatmadan sonra iletilir (node planı `solo` olur). `/api/admin/observe` yazılımı "1.25.0" olarak, Scylla'yı `lastShared` ile bağlı olarak, her üyeyi çağrı sayılarıyla ve temizlenmiş oyunları ve hesapları gösterir.

#### `test_releases(admin, path)`

Node'lar için sürüm indirme rotalarını kanıtlar. `/api/network/release`, `X-Ansekai-Network-Key` içinde ağ anahtarı gerektirir (yoksa ya da yanlışsa 403, sürüm yoksa 404). Test, `ANSEKAI_RELEASES_PATH` ve `ANSEKAI_RELEASE_KEYS` içine `latest.json`, `latest.json.sig`, sürüm anahtarları ve onların `.sig` dosyalarını yazar; rota bunları bayt bayt döndürür (imzalar hex olarak). `/api/network/release/package?name=` 900 KB artı 17 baytlık bir dosyayı bütün olarak akıtır, anahtar gerektirir, başka dosyalara ulaşabilecek adları (`../`, kodlanmış eğik çizgi, `.sig`) 400 ile reddeder ve eksik bir paket için 404 verir. `release.sh` imzaları kendisi kontrol eder, sunucu etmez.

#### `test_copies(admin, path)`
Önce `keeps_a_copy`, `deploy/scripts/copies.py` içindeki gerçek programı klasörleri testin bir klasöründe olacak şekilde bu sunucuya karşı çalıştırır: veritabanındaki ağ anahtarını açar, en yeni kopyayı bütün alır ve başkasının imzaladığını bırakır. Sonra test `ansekai-backup` rolünü oynar ve `ANSEKAI_COPIES_PATH` içine beş kilitli kopya koyar; yanlarında imzasız bir etiket, çok uzun bir etiket, JSON olmayan bir etiket ve başka adlı dosyalar vardır. Ağ anahtarı olmadan hiçbir şey gelmez, admin için de. Listede beşi vardır, en yeni önce, imzalarıyla bayt bayt. Birden çok parçalık bir kopya bütün gelir. `..` içeren, uzantılı, null baytlı ya da sayı olmayan adlar 400 alır, `DELETE` hiçbir şeyi değiştirmez, ve kopya üstüne kopya alan bir adres `retryAfter` ile 429 alır ama listeyi yine sorabilir.

### `Ansekai/backend/tests/e2e/way_back.py` — bir sunucunun başka bir makinede geri gelmesi için gerekenler

`copies_program(files)`, `deploy/scripts/copies.py`'yi klasörleri testin bir klasöründe ve küçük paketlerle yükler. `only_objects`, `ansekai --objects`'i başlatır, `store_of` bütün bir depoyu onun üzerinden okur, `unpacked` da `ansekai-copies unpack`'in yazdığıdır.

#### `test_files_in_copies(admin, path)`
Bir oyuncu küçük dosyalar, boş bir dosya ve iki paketten büyük bir dosya yükler. Root'un yolları, o anki token olmadan herkese 404 cevabı verir: admine, yarım bir token'a, TLS'e, başka bir bucket'a, bir yola. Sonra gerçek sunucuya karşı `ansekai-copies pack`: her dosya indekstedir, hiçbir pakette okunabilir bir şey ya da bir şey söyleyen bir boyut yoktur, yeni bir şeyin olmadığı gece hiçbir şeyi değiştirmez, silinen bir dosya anahtarını kaybeder, bir paketten çıkan başka anahtar alır, paketler onları anan son kopyayla gider, diskin değiştirdiği bir paket yeniden yapılır, uzakta olan bir sunucu ya da bir sınır kopya sürerken söylenir. `keeps_the_packs`, onları gerçek yollardan alan başka bir sunucudur: değiştirilmiş bir paket ad almaz, eksik olan bir gün sonra çalar ve önce çalmaz, bir sınır hiçbir şeyi dışarı itmez ve sığanı içeri alır, o sınırdan uzun bir liste okunmaz, içinde yol, yanlış boyut ya da sonu olmayan listeler alınmaz. `rewrites`, her gece dosyalarını silip başkalarını yükleyen bir hesaptır: üçüncü gece adıyla bekletilir, başka birinin dosyası içeri girer. En sonunda her dosya `ansekai --put-objects` ile boş bir depoya girer, bir kez ortasında kesilir, bir kez daha denenir ve geri okunur. Yanlış hash'li bir indeks yalnızca o dosyayı kaybeder, satır olmayan ya da tek bir parçayı çok kez adlandıran satırlar onu bitirir, ve kimse çalışan bir sunucunun deposuna yazamaz.

#### `test_two_of_one_server(admin, path)`
Bir node ve veritabanının bir kopyası üzerinde, aynı ad ve anahtarlarla ikinci bir süreç. O adda kimse yokken, ya da orada akla gelen her yanlış cevabı veren biri varken ikincisi çalışır. İlkinin daha sonraki bir ömrü olunca ikincisi kendiliğinden durur, sonraki başlangıcı 78 ile biter, daha da sonraki bir ömürle yeniden çalışır. Root'un klasöründe `restoring` ya da `moved` varken hiçbir şey başlamaz ve veritabanı boş kalır.

#### `test_rollouts(admin, path)`

İmzalı bir sürümün node'lar arasında otomatik dağıtımını (rollout) kanıtlar. Yardımcılar `rollout`, `change`, `wait_for`, `sign(sequence)` (imzasıyla sahte bir `release-<n>.json` yazar ve `latest.json`'ı ona çevirir), `given(want)` (main'in bir node'a verdiği sürüm), `start_on(sequence)` (node bir sürümle başlar), `member`, `answer` (root update unit yanıtlamış gibi `take-state.json` yazar). Akış: rollout'u yalnızca yönetici görür; mevcut bir üyenin adıyla gelen yeni bir node katılamaz (409); canlı oyunları olan bir üye için `forget` ile `remove` reddedilir (`member_has_games`); onlar silindikten sonra çalışır ve anahtarlar döner; yeni bir node katılır. `sign(10)` her node ile `running` durumunda bir rollout başlatır; eski test node'ları atlanır (`skip` eylemi; bilinmeyen ad 404; dalga (wave) 0 ile `settings` 400 verir; bilinmeyen eylem 400). Canary (ilk deneme node'u) `take.json` ile istenir; daha eski bir ask id'sinden gelen durumlar yok sayılır; gossip'in sürümde gösterdiği ama `installing` diyen bir node bitmiş sayılmaz; `failed` rollout'u durdurur (`resume` `rollout_failed` verir, `retry` yeniden başlatır); node `done` deyince üye ve rollout `done` olur. Bu sırada `given`, açılan bir node'un (`approved`) bir sürümü ancak canary'sinden sonra aldığını ve durmuş ya da duraklatılmış olanın yalnızca istenen bir node için olduğunu gösterir; bir şey söylemeyen eski bir `release.sh` de alamaz. Sonraki sürüme istenmeden sahip olan bir node bunu yeniden başlamadan söyler ve bir süre sonra biter. Daha yeni bir sürüm duraklatılmış olanın yerini alır (`replaced`) ve ayarlarını korur (dalga 3, canaryMinutes 0). Duraklatarak biter. Node `finally` içinde durdurulur.

## Ayarlar, sabitler ve sınırlar

| ad | değer | anlamı |
|---|---|---|
| `GOSSIP_PORT` (harness) | 4105 | main'in gossip için UDP portu |
| `PEER_PORT` (harness) | 4107 | main'in TCP peer portu; bir node'un peer portu portu artı 6'dır |
| network protocol | biçimler 2 ile 3 | testlerin katılmalarda `protocol` olarak verdiği |
| join code shape | `ansekai-join:` 12 hex `:` 64 hex `:` 64 hex `:` adres | parça parça kontrol edilir |
| stranger limit | 256 | hello göndermeyen en fazla bu kadar bağlantı |
| delete purge | 60 gün | silmeden sonra temizleme |
| cloud saves, live plan | 500 GB | `test_quotas` ve `test_room_network` içinde kullanılan kota |
| Player Data value limit | 12288 bayt | `test_quotas` içindeki yorum 12 KB der |
| `ANSEKAI_INSECURE_NETWORK` | false | node'un düz HTTP üzerindeki bir main'i reddetmesini sağlar |
| `ANSEKAI_MEMBERS_FILE` | env | diğer üyelerin adreslerinin dosyası |
| `ANSEKAI_RELEASES_PATH`, `ANSEKAI_RELEASE_KEYS` | env | sürüm dosyaları |
| `ANSEKAI_RELEASE_STATE` | env | bir node'un kurduklarını sakladığı yer |

## Dikkat edilecek noktalar

- Test "1.25.0" sürümünü birebir kontrol eder (`test_network`, `test_holds`). Sürüm artırımı, test değiştirilene kadar bunları bozar.
- Sıra önemlidir: `test_network` diğer testleri kendisi çağırır ve node'u ileri geri aktarır; `test_holds` ve `test_updates` yeni bir süreç olabilecek bir node döndürür. Her zaman döndürülen node'u kullanın.
- `__main__.py` içindeki bir yorum, metrics adımının ağ testlerinden önce çalışması gerektiğini söyler, çünkü onlar yeni oyunların gidebileceği üyeler bırakır.
- Birçok bekleme gossip hızına bağlıdır; yavaş bir makine daha büyük zaman sınırları ister.
- `test_member_keys` ve `test_gossip_attacks` özel anahtarları doğrudan veritabanlarından okur; yalnızca test sunucularına karşı çalışırlar.
- `test_quotas`, ScyllaDB docker konteynerini duraklatır; `finally` duraklatmayı kaldırmalıdır, yoksa sonraki testler takılır.
- `test_room_network`, `users.storage_bytes` değerini değiştirir; `finally` içinde geri yükler.
- Test e-postaları sabit metinlerdir; bir testi aynı veritabanına karşı iki kez çalıştırmak başarısız olur (hesaplar zaten vardır).

## Nasıl değiştirilir

- Yeni bir üye rotası testi eklemek için: `network.py` içine bir fonksiyon yazın, çağrıyı `member_call(base, path, body, member, signer)` ile kurun ve imzalayıcı olarak `member_private(NODE_DATABASES[0])` kullanın. Onu `test_network` içinde doğru noktadan (üyeler alive iken) çağırın.
- Bir gossip saldırısı eklemek için: `gossip_packet(message, packet_format, signer)` kullanın ve `test_gossip_attacks` içinde bir UDP soketiyle `("127.0.0.1", GOSSIP_PORT)` adresine gönderin.
- Çalıştırmaya yeni bir adım eklemek için: `__main__.py` içinde `test_rollouts`'tan sonra `Step(network, network.test_x, needs="admin")` ekleyin.
- Bir sürümden sonra sürüm kontrolünü güncellemek için: `test_network` ve `test_holds` içindeki "1.25.0" metinlerini değiştirin.

### `Ansekai/backend/tests/e2e/oauth.py` — OAuth 2.1 ve MCP sunucusu

OAuth, bir programın şifre olmadan, sınırlı yetkilerle bir hesap adına hareket etmesini sağlayan standarttır. Sunucu hem yetkilendirme sunucusu (authorization server) hem de kaynaktır (resource). Bir istemci kaydolur (`/oauth/register`), kullanıcıyı `/oauth/authorize` adresine gönderir (sunucu sonra kullanıcıyı sitenin `/connect?request=...` onay sayfasına yönlendirir), kullanıcı oturumuyla onaylar (`/api/oauth/approve`) ve program bir kodu `/oauth/token` adresinde token'larla değiştirir (erişim token'ı `ansekai_at_...`, yenileme token'ı `ansekai_rt_...`). PKCE (code challenge S256) zorunludur. Scope'lar `games:read`, `code:read`, `code:write`, `logs:read`, `metrics:read`, `games:write`, `data:read`, `data:write`, `code:publish` gibi metinlerdir. MCP, bir asistanın `list_games` gibi araçları çağırdığı `POST /mcp` adresindeki bir JSON-RPC protokolüdür. Sabitler ve import'lar: `REDIRECT = "http://127.0.0.1:9999/callback"` (test yönlendirme adresi), `PUBLIC` ve `PANEL` `harness.py` içinden gelir.

#### `REDIRECT`

Bir test istemcisinin kaydolduğu geri dönüş yolu: `http://127.0.0.1:9999/callback`. Loopback http adresine izin verilir.

#### `form(path, fields, extra=None)`

Panel başlıklarıyla, harness `opener` kullanarak bir form gönderir (`application/x-www-form-urlencoded`, RFC 6749'un dediği gibi). `(status, parsed JSON or {})` döndürür. HTTP hatalarını da ele alır (hatanın gövdesini okur). `/oauth/token` ve `/oauth/revoke` için kullanılır.

#### `challenge_of(verifier)`

PKCE challenge'ını hesaplar: verifier'ın SHA-256 değerinin base64url'ü (dolgusuz).

#### `register(redirects=None, **fields)`

İstemci adı "Test assistant" ve yönlendirme listesiyle (varsayılan `[REDIRECT]`) `/oauth/register` adresine gönderir. `logo_uri` ve `token_endpoint_auth_method` gibi ek alanlar eklenir. `(status, JSON)` döndürür.

#### `authorize(client, scopes, verifier, state="a state", redirect=REDIRECT, **extra)`

Yanıt türü `code`, PKCE S256 challenge'ı, boşlukla birleştirilmiş `scope` ve `PUBLIC + "/mcp"` değerine eşit `resource` ile `GET /oauth/authorize` çağırır. `extra` herhangi bir sorgu alanını geçersiz kılabilir. `(status, Location header)` döndürür. Yönlendirmeleri takip etmez.

#### `location_values(location)`

Bir URL'nin sorgu metnini bir sözlüğe ayrıştırır.

#### `consent(owner, client, scopes, games="all", verifier=None)`

Tüm mutlu yol: yetkilendirir, `PUBLIC/connect?request=` adresine yönlendirmeyi kontrol eder, sahibin çerezi ile `/api/oauth/approve` adresine POST eder, dönen yönlendirmede `state`, `iss` (issuer `PUBLIC`'e eşit) ve `code` olduğunu kontrol eder, sonra kodu `/oauth/token` adresinde değiştirir. `(tokens, code, verifier)` döndürür. `games` `"all"` ya da oyun id'leri listesidir. Birçok test tarafından kullanılır.

#### `with_token(token, method, path, body=None)`

Bir rotayı `Authorization: Bearer <token>` ile çağırır. `(status, text)` döndürür.

#### `test_oauth()`

İddialar, sırayla:

- Metadata: `/.well-known/oauth-authorization-server` içinde `issuer`, `token_endpoint`, `code_challenge_methods_supported == ["S256"]` vardır; `/.well-known/oauth-protected-resource/mcp` kaynağı `PUBLIC/mcp` olarak adlandırır.
- Kayıt `javascript:`, gerçek bir ana makineye düz http, bir fragment, boş bir liste, gizli ana makineleri (`user@host`, aksi halde iyi bir ana makine gibi görünürdü) ve içinde boşluk, süslü parantez, tırnak, ters eğik çizgi ya da satır sonu olan adresleri reddeder. Bir uygulama şemasına (`cursor://...`) izin verilir. Bir logo https olmalıdır. Herkese açık (public) bir istemci `ansekai_client_...` kimliği alır ve sır almaz.
- Güvenli bir geri dönüş yolundan önceki hatalar `/connect?error=...` adresine gider (unknown_client, unknown_redirect, PKCE `plain` için invalid_request, invalid_scope, başka bir kaynak için invalid_target).
- Virgül içeren kayıtlı bir adres tek adrestir: bütün olarak geri gelir, bir parçası geri dönüş yolu değildir (`unknown_redirect`) ve `deny` tarayıcıyı bütününe gönderir.
- Saklanan adresler yeniden kontrol edilir: SQL ile `oauth_clients`'a ya da bekleyen bir `oauth_requests` satırına yazılmış, adres olmayan bir değer `unknown_redirect`, `approve` ve `deny` için 404 verir.
- Onay sayfası: oturum gerektirir (401); istemci adını, scope'ları ve oyunları gösterir; onaylama, istenmemiş bir scope'u (400) ve başka birinin oyununu (400) reddeder; reddetme `access_denied` ile yönlendirir ve istek artık yoktur (404).
- Bir token ile: oyunları listeler, birini okur, `code:write` ile bir eklenti oluşturur, ancak yayımlamak `code:publish` gerektirir (401 ya da 404); oyun silme bir token için asla çalışmaz; `/api/auth/me` ve `/api/oauth/apps` token'lar için değildir; başkalarının oyunları kapalı kalır; uydurma bir token 401 verir.
- Bir kod bir kez çalışır; yeniden kullanmak 400 `invalid_grant` verir ve verdiği token'ları sonlandırır. Yanlış bir PKCE verifier 400 verir.
- Yenileme (refresh): yeni bir çift verir ve eski erişim token'ını sonlandırır; eski bir yenileme token'ının tekrar kullanılması tüm zinciri sonlandırır; bir yenileme token'ı kendi istemcisine aittir.
- Tek bir oyunluk yetki yalnızca o oyuna ulaşır ve başkalarını asla listelemez.
- İptal (revoke): yenileme token'ını iptal etmek erişim token'ını sonlandırır. Hesap sayfası `/api/oauth/apps` programı scope'larıyla listeler (tüm oyunlar için games `None`'dır). Başka bir hesap onu iptal edemez (404); sahibi edebilir ve tüm token'lar sonlanır.
- Gizli (confidential) bir istemci (`client_secret_post`) bir kez `ansekai_cs_...` sırrı alır; onsuz token çağrısı 401 verir; HTTP Basic ile 200 verir.

#### `mcp(token, method, params=None, id=1)`

`/mcp` adresine bir JSON-RPC 2.0 mesajı gönderir (verilmişse Bearer token ile). `id=None` ile bir bildirim (notification) gönderir. `(status, headers, parsed JSON or None)` döndürür.

#### `tool(token, name, arguments)`

MCP `tools/call` çağırır, HTTP 200 ve bir `result` olduğunu doğrular ve `(isError, first text)` döndürür.

#### `test_oauth_ends()`

İddialar: henüz kimsenin değiştirmediği bir kod, yeni bir paroladan sonra hiçbir şey vermez. Bir yenileme son ifadesinde tutulurken (başka bir bağlantı istemcinin satırını kilitler) bir sıfırlama, bir iptal ya da programın geri alınması çalışır: oluşan çift her durumda ölüdür. Kaydı gitmiş bir yenileme token'ı geri gelince zincirini bitirir, uydurulmuş olan hiçbir şeyi bitirmez, ailesini yazmayan eski bir token da dokuz gün sonra fark edilir.

#### `test_mcp()`

İddialar: token olmadan `/mcp` 401 verir ve `WWW-Authenticate` kaynak metadata'sını gösterir; ölü bir token `error="invalid_token"` verir; `GET /mcp` 405 verir. Onaydan sonra: `initialize` protokol "2025-06-18" ve sunucu adı "ansekai" döndürür; bilinmeyen bir sürüm "2025-11-25" (en yeni) alır; bildirim 202 verir; `ping` `{}` verir. `tools/list` scope'ları izler (`list_games`, `read_code`, `save_code`, `test_code`, `read_logs`, `search_docs` vardır; `publish_code` ve `read_data` yoktur). Scope dışı bir araç JSON-RPC hatası -32602 verir. Akış: `list_games`, `create_code` (eklenti), `test_code` (bir kez çalışır, `tested` döndürür), `save_code`, `read_code`, `read_logs`, `search_docs` (`ai-assistants` sayfasını bulur), `read_doc`, scope dışı `call_api` "Not allowed" verir, `call_api` asla `/api/game` dışına çıkmaz, eksik bir argüman "Missing" der. Boş gövde 400 verir; bilinmeyen yöntem -32601 verir. `list_api_routes`, `call_api`'nin hangi rotalara ulaşabileceğini gösterir. `search_docs`, birkaç sözcükten herhangi biriyle sayfaları bulur ve hiçbiri eşleşmediğinde tüm sayfaları listeler. `games:write` ile: `set_sign_in_methods` misafirleri açar; `settings` içeren (tickRate, playersOpen) bir oda için `create_code`; `save_code` yalnızca adını verdiği ayarları değiştirir. `data:read/data:write` ile içerik araçları: `save_content`, `read_content`, `publish_content` (canlı sürüm 1; bir oyun istemcisi metinleri `/api/content?language=tr` adresinden alır; bilinmeyen sürüm bir hatadır). Tek bir oyunluk yetki `list_games` içinde yalnızca o oyunu gösterir ve başkaları için log göstermez.
Bir mesajın `id`'si yalnızca bir metin, bir sayı ya da null ise geri döner; bir liste, bir nesne ya da `true` 400 verir. 200.000 açık parantezli bir mesaj da 400 verir, burada ve panelin büyük gövde alan rotalarında (plugin'ler, loop'lar, şablonlar, odalar, içerik), ve sunucu ondan sonra hâlâ yerindedir.

#### `test_docs_mcp(admin, path)`

`/mcp/docs`, herkes için dokümanlar. `docs`, `ask`, `search` ve `read` bir mesaj gönderir, bir aracı çağırır, `search_docs`'un sonuçlarını ve `read_doc`'un sayfasını verir; `settings` sitenin ayarlarını kaydeder, test bulduğunu geri koyar.

İddialar: `initialize` her adresten token'sız çalışır, kendi talimatlarıyla ve sunucunun sürümünü söylemeden; bir bildirim 202, `GET` ve `DELETE` 405, `OPTIONS` 204 verir. `tools/list` tam olarak `search_docs` ve `read_doc`'tur; `Authorization` olmadan da, doğru bir token'la, yanlış bir token'la ve `Basic` ile de; diğer her araç -32602'dir. 16 KB'lık bir gövde girer, bir bayt fazlası 413 verir. Gerçek soruların bir listesi, her birinde ilk üç sayfada olması gereken sayfa; en çok 8 bölüm ve bir sayfadan 3; en çok 600 baytlık parçalar. "room" ve "rooms" tek kelimedir, bir kelimenin başı yeter, "how do I" bütün sayfaların listesini verir. SQL ile yazılan bir sayfa hemen bulunur, değişen de; gizlenen artık bulunmaz. Bir başlıkla, bir anchor'la ve başlık olmayan bir kod bloğu satırıyla `read_doc`. `docsUrl` yazılıyken her sonucun adresi vardır. Kapalı bir sitede bir yabancı `GET /api/docs`'taki gibi 404 alır, bu makine almaz. Bir adresten ya da tek bir IPv6 hattının iki adresinden dakikadaki 61. çağrı `Retry-After` ile 429 verir.

## Ayarlar, sabitler ve sınırlar

| ad | değer | anlamı |
|---|---|---|
| `REDIRECT` | `http://127.0.0.1:9999/callback` | test yönlendirme adresi |
| access token prefix | `ansekai_at_` | testlerde görülür |
| refresh token prefix | `ansekai_rt_` | |
| client id prefix | `ansekai_client_` | |
| client secret prefix | `ansekai_cs_` | |
| PKCE method | yalnızca S256 | `plain` reddedilir |
| MCP protocol versions | 2025-06-18 ve en yeni 2025-11-25 | bilinmeyen istekler en yeniyi alır |
| JSON-RPC errors | -32602, -32601 | geçersiz parametreler, bilinmeyen yöntem |

## Dikkat edilecek noktalar

- `consent` sabit "a state" state değerini kullanır ve kontrol eder; `authorize` içinde state'i orada değiştirmeden değiştirmek başarısız olur.
- Bazı kontroller 401 ya da 404'ü kabul eder (`in (401, 404)`): sunucu bir rotayı bu iki durumdan biriyle gizleyebilir.
- Eklenti kimliği iki biçimde okunur (`plugin.id` ya da `id`), bu yüzden yanıt biçimi sabit değildir (hangisinin nihai olduğu belirsiz).
- Hesaplar ve oyunlar sabit e-postalar/adlar kullanır; aynı veritabanında yeniden çalıştırmak başarısız olur.

## Nasıl değiştirilir

- Yeni bir scope'u test etmek için: onu bir `consent(owner, client, [..scopes..])` çağrısına ekleyin, sonra `test_mcp` içinde `tools/list` adlarını ve izin verilen bir ve yasak bir rotayı kontrol edin.
- Yeni bir MCP aracını test etmek için: gerekli scope'larla bir onaydan sonra `test_mcp` içinde `tool(token, "name", {...})` çağırın.
- Başka bir OAuth hatasını test etmek için: `**extra` içinde bir geçersiz kılma ile `authorize(...)` kullanın ve `Location` sonunu kontrol edin.

### `Ansekai/backend/tests/e2e/operations.py` — sahte bir dış dünyayla yönetici Operations sayfası

Yönetici tarafındaki Operations sayfası iki şey gösterir: SDK'ların nerede yayımlandığı (npm, Godot Asset Library, Godot Asset Store, Unity) ve bunların son GitHub sürümüyle karşılaştırması, ve yöneticinin ödediği sunucular ile AWS maliyetleri. Gerçek sunucu GitHub'ı, npm'i, mağazaları ve AWS Cost Explorer'ı çağırırdı. Test, `OPERATIONS_PORT` üzerinde hepsini taklit eden küçük bir HTTP sunucusu başlatır ve gerçek sunucuya onu gösteren `ANSEKAI_OPERATIONS_URL` verir.

#### `OPERATIONS_PORT`

`PORT + 45`, slot 0'da 4145. Sahtenin portu.

#### `KEY_ID`

`AKIATESTOPERATIONS`. Sahte AWS erişim anahtarı kimliği. Sahte, isteğin onunla imzalandığını kontrol eder (başlık `Authorization: AWS4-HMAC-SHA256 Credential=<KEY_ID>/...`).

#### `fake`

Sahtenin anlattıklarının bir sözlüğü, testler onu değiştirir: `godot` "v1.1.0" ve `web` "v1.0.0" (GitHub son etiketleri), `npm` "1.0.0", `assetlib` "1.0.3" (eski Asset Library sürümü), `store` sürüm listesi ve her maliyet isteği gövdesini kaydeden bir liste olan `costs`.

#### `class FakeOutside(http.server.BaseHTTPRequestHandler)`

Sahte sunucu. `log_message` susturulmuştur. `answer(status, body)` JSON gönderir. `do_GET` sabit yolları sunar: `ansekaihq/Ansekai-Godot` ve `ansekaihq/Ansekai-Web` için GitHub son sürümü, npm `/@ansekai%2Fweb`, Asset Library `/asset-library/api/asset/1234`, mağaza `/api/v1/releases/ansekai/ansekai-godot/`; diğer yollar 404 verir. `do_POST` AWS Cost Explorer'ı oynar: gövdeyi kaydeder, imzayı ve `X-Amz-Target` `AWSInsightsIndexService.GetCostAndUsage` değerini ister, aksi halde 403 verir; yoksa bugünü iki bölge grubuyla (eu-central-1 "1.25", us-east-1 "0.75", USD cinsinden) döndürür.

#### `start_fake()`

Sahteyi bir daemon thread içinde başlatır (127.0.0.1 üzerinde `ThreadingHTTPServer`) ve sunucuyu döndürür. Gerçek sunucu başlamadan önce `__main__.py` içinden çağrılır.

#### `environment()`

Gerçek sunucu için env değerlerini döndürür: `ANSEKAI_OPERATIONS_URL` (sahte), `ANSEKAI_OPERATIONS_EVERY` "2" (döngü 2 saniyede bir), `ANSEKAI_STORE_GRACE` "0" ("geride" uyarılarından önce tolerans yok), sahte AWS anahtar kimliği ve sırrı. `__main__.py` içinde sunucu ortamında kullanılır.

#### `test_operations(admin, path)`

İddialar: sayfa yalnızca yöneticiye açıktır (yönetici yolu olmadan 404). AWS maliyetleri başlangıçta bir kez geldi (`configured`, `problem` yok); istekte filtre yoktu ve REGION'a göre gruplandı; bu ay toplamı 2.0, her iki bölgeyle. Bir listing eklemek doğrulanır: yanlış url `invalid_url`, kötü repo `invalid_github`, bilinmeyen tür `invalid_url` verir. Dört listing eklenir (npm, godot_assetlib, godot_store, elle yazılmış sürümlü unity); repo url'si `owner/repo` olarak saklanır; Unity elle yazılan "1.1.0" sürümünü korur. `POST /check`: npm güncel; Asset Library geride (1.0.3'e karşı 1.1.0, `behindSince` ayarlı); Asset Store en yüksek sürümü kullanır; Unity geride değil; `behind == 1`; elle yapılan bir kontrol saat içinde AWS'yi yeniden sormaz. Bir Discord webhook'u ayarlamak (`alerts.ALERTS_PORT`'a) yöneticilerin "Godot is behind on the Godot Asset Library" mesajını duymasını sağlar (`alerts.waited`). `fake["assetlib"]` yükseltildiğinde döngü bunu yakaladığını görür ve bir "Resolved" mesajı gönderir. Yeni bir GitHub sürümü (`v1.2.0`), yönetici yeni sürümü yazana kadar Unity'yi geride bırakır. Sunucular: doğrulama hataları (`invalid_cost`, `invalid_currency`, 2026-02-31 için `invalid_date`), bir EC2 sunucusu kendi bölgesinden `awsMonth` 1.25 gösterir, elle girilmiş bir sunucu 12.5 maliyet ve yenileme tarihi gösterir; bir sunucuyu ve bir listing'i silmek çalışır; bir listing'i iki kez silmek 404 verir.

## Ayarlar, sabitler ve sınırlar

| ad | değer | anlamı |
|---|---|---|
| `OPERATIONS_PORT` | 4145 | sahte dış dünyanın portu |
| `KEY_ID` | `AKIATESTOPERATIONS` | sahte AWS anahtarı |
| `ANSEKAI_OPERATIONS_EVERY` | 2 | testlerde mağaza kontrolleri arası saniye |
| `ANSEKAI_STORE_GRACE` | 0 | geride uyarısından önce bekleme yok |
| AWS cost call | `GetCostAndUsage`, REGION'a göre grupla | sunucunun göndermesi gereken |

## Dikkat edilecek noktalar

- `fake["costs"]` her maliyet çağrısını kaydeder; test, saat içinde ikinci bir çağrı olmadığını kanıtlamak için onları sayar (`asked`). Araya başka testlerin sayfayı çağırmasına izin vermeyin.
- `fake` paylaşılan global durumdur; testler `assetlib` ve `godot` değerlerini değiştirir ve asla sıfırlamaz.
- Test `alerts.py`'ye (`ALERTS_PORT`, `waited`, `received`) bağlıdır, o çalışıyor olmalıdır (`__main__.py` içinde `alerts.start_receiver()`).
- Sıra: `test_operations`, alert alıcısı ayağa kalktıktan sonra çalışmalıdır.

## Nasıl değiştirilir

- Yeni bir dış servisi taklit etmek için: yolunu `FakeOutside.do_GET` içindeki sözlüğe ekleyin, değerini `fake` içine ekleyin ve sunucuyu `environment()` ile ona yöneltin.
- Yeni bir mağaza türünü test etmek için: `added` içine bir öğe ve `/check` bölümüne bir kontrol ekleyin.
- Yeni bir sunucu alanını test etmek için: `post("/servers", ...)` çağrılarını genişletin ve dönen `servers` listesini kontrol edin.

### `Ansekai/backend/tests/e2e/players.py` — token'lar, misafirler, Google, misafir temizliği, oyuncu listesi ve eylemleri, Player Data

Bir "oyuncu" (player), bir geliştiricinin oyununun son kullanıcısıdır. Oyuncular oyunun API anahtarıyla (başlık `X-Ansekai-Key`) giriş yapar ve bir oturum token'ı alır. Bu dosya oyuncuya dönük `/api/players/*` ve `/api/data/*` rotalarını ve panel rotalarını `/api/game/players`, `/api/game/player/*`, `/api/game/data*` test eder. Import bloğu `network.py`'dekilerin çoğunu tekrarlar (birçok ad kullanılmayan artıklardır; hangilerinin hâlâ gerektiği belirsiz). `Ed25519PublicKey`, `struct`, `hashlib`, `subprocess`, `datetime`, `threading`, `base64`, `urllib` ile harness adlarını ve ayrıca `UdpLink`, `open_link`, `Socket`, `google_id_token`, `google_key`, `google_key_fetches`, `b64url_encode` kullanır.

#### `b64url(text)`

Dolgusu olmayan base64url metnini çözer (gerektiğinde `=` ekler). JWT ve PASETO parçalarını okumak için kullanılır.

#### `test_tokens()`

Üç token türünü ve ömür ayarını kanıtlar. Ayarlar `opaque`, `days` 30, açık anahtar uzunluğu 64 hex ile başlar ve panel ayrıntısı asla "secret" ya da "private" içermez. `set_tokens(type, days)` `/api/game/tokens` adresine gönderir: başkasının oyunu 404, bilinmeyen tür 400, negatif / 3650'nin üstü / sayı olmayan days'in hepsi 400. Bir opaque token'da nokta yoktur ve 29-30 gün yaşar. `jwt_hs256`, `jwt_eddsa` ve `paseto_v4_public` için: bir verify yardımcısı başlığı ve imzayı kontrol eder (oyunun açık anahtarıyla Ed25519; PASETO v4 public, ön kimlik doğrulama kodlaması `PAE`'yi kurar), claim'lerde `sub` = oyuncu id'si, `aud` = oyun id'si, `iss` = "ansekai" vardır; token yalnızca kendi oyununda çalışır; sahte bir token 401 `not_signed_in` verir; çıkış (logout) onu sonlandırır; süresi dolmuş (veritabanında `expire` ile ayarlanır) `token_expired` verir. Eski token'lar bir ayar değişikliğinden sağ çıkar. Bilinmeyen bir token süresi dolmuş değil `not_signed_in` olur. `days` 0 iken token'lar hiç bitmez (`expiresAt` None'dır ve `exp` claim'i yoktur) ama çıkış ve panelin `reset-sessions` eylemi yine de onları sonlandırır; bitmeyen oturumlar oyuncu listesinde aktif sayılır.

#### `test_guests()`

Misafir hesaplarını kanıtlar. Misafirler varsayılan olarak kapalıdır (403 `method_disabled`); panel `emailPassword`, `guest`, `guestDays`, `google`, `googleClients` içeren `authMethods` görür. Bir misafir e-postasız bir oyuncu ve bir token alır; her çağrı yeni bir oyuncudur; misafirler veri kaydedebilir. `upgrade` bir misafiri e-posta hesabına çevirir (e-posta ve şifre yöntemlerini, geçerli e-posta ve şifreyi, misafirin token'ını gerektirir); id ve kayıtlar kalır; bir e-posta bir oyunda benzersizdir (409 `email_taken`); bir hesabı yeniden yükseltmek `not_a_guest` verir. Panel misafirleri e-postasız listeler ve bir misafirin şifresini sıfırlayamaz (404). Bir misafir WebSocket üzerinden de çalışır (`auth.guest`, durum 201). Misafirleri kapatmak yenilerini durdurur ama eskileri tutar. Hız sınırı: var olan bir e-postaya tekrarlanan `register` çağrıları 100 denemeden önce `retryAfter` ile 429 `rate_limited` ile biter; `upgrade` aynı şekilde sayılır; giriş yine de çalışır.

#### `test_google_players()`

Google ile girişi kanıtlar. Test, `google_id_token(claims, kid, signer, alg)` ile ve `google_key` anahtarlarıyla kendi sahte Google ID token'larını üretir; sunucu Google anahtarlarını bir sahteden alır (`google_key_fetches` alımları sayar). İddialar: varsayılan olarak kapalı; istemci kimliği yoksa hiçbir token kabul edilmez; `google-clients` kimlikleri doğrular (biçim `...apps.googleusercontent.com`, tırnak hileleri yok, en fazla 10; kopyalar bir kez kaydedilir). Geçerli bir token bir oyuncu oluşturur (e-posta küçük harfe çevrilir, misafir değil); `sub`, başka bir e-posta olsa bile sonradan aynı oyuncuyu bulur. Bir token bir kez giriş yapar: aynısı hemen yeniden kabul edilir, üç dakika önce kullanılmış olan (`google_tokens_used.used_at` SQL ile geri alınır) reddedilir. Reddedilen token'lar (her biri 401 `invalid_google_token`): yanlış audience, eski, yanlış issuer, doğrulanmamış e-posta, e-posta yok, yanlış anahtar, bilinmeyen anahtar kimliği, `alg` HS256, değiştirilmiş payload, JWT olmayan. Bilinmeyen bir anahtar bir dakika içinde başka bir anahtar alımını tetiklemez. Önce bir e-posta kaydetmiş bir oyuncu Google hesabını alır: önceki oturum kapanır ve şifre çalışmaz olur (kayıt sırasında kimse o e-postayı kanıtlamadı). Aynı e-postalı başka bir Google hesabı 409 `email_taken` verir. Bir Google oyuncusunun şifresi yoktur. Bir misafir Google ekleyebilir (`idToken` ile `upgrade`), id'sini korur; başka bir oyuncunun Google hesabı 409 `google_taken` verir. Panel Google oyuncularını işaretler. WebSocket üzerinden `auth.google` çalışır. Google'ı kapatmak 403 verir.

#### `test_guest_cleanup()`

Boşta kalmış misafirlerin temizliğini (sweep) kanıtlar. Yardımcılar `new_guest`, `players_left`, `age(player_id, days)` (veritabanında `created_at`, `last_seen_at`, `last_sign_in_at` değerlerini yeniden yazar), `idle(days)` (`GET /api/game/idle-guests`), `cleanup(days)` (`POST /api/game/guest-cleanup`). İddialar: API'yi çağırmak bir misafiri görülmüş işaretler; yalnızca görülmemiş misafirler sayılır (bir e-posta hesabı asla sayılmaz); `days` 30 ile 3650 arası olmalıdır (aksi halde 400); diğer hesaplar 404 alır; temizlik kapalıyken hiçbir şey silinmez; açmak `guestDays` değerini ayarlar. Kilitli (locked) bir oyun misafirlerini korur ve günleri kilitten itibaren sayılır (`guests_from`); kilit çok gerideyse boşta misafir ve Player Data'sı gider, diğerleri kalır. `cleanup(0)` onu kapatır ve hiçbir şey gitmez. Temizlik her beş saniyelik tick'te çalışır (test 6 saniye uyur).
Sonda satırları silinmeyi reddeden ikinci bir oyun vardır (testin bir trigger'ı): üç misafiri kalır, bu sırada diğer oyunun 140 misafiri adım adım gider ve üçü de silinebildiklerinde gider.

#### `test_player_list()`

`GET /api/game/players` yolunu kanıtlar. Oturum gerektirir (401), yalnızca kendi oyunu (404), kötü id 404, `page=0` ve `page=abc` 400 verir, 254 karakterden uzun arama 400 verir. Önce `perPage` 25 ve istatistiklerle boş bir liste. 28 oyuncu kaydeder: birinci sayfada 25 vardır, en yeni önce; 2. sayfada 3 vardır; 3. sayfa boştur. İstatistikler oyun başınadır ve aramayla değişmez. Bir satırda tam olarak `activeSessions`, `createdAt`, `email`, `google`, `guest`, `id`, `lastSignInAt`, `verified` vardır. Kayıt (register) bir giriş sayılır. Arama `_` ve `%` karakterlerini normal harf olarak işler ve SQL injection metni yalnızca bir aramadır. Oturum sayıları giriş, çıkış ve süre bitimini izler (süresi dolmuş oturumlar sayılmaz, oyuncu artık "giriş yapmış" değildir). Listeler kendi oyunlarında kalır.

#### `test_player_actions()`

`/api/game/player/` altındaki `delete`, `reset-sessions`, `reset-password` panel eylemlerini kanıtlar. Her biri için: oturum yok 401, başka hesap 404, başka bir oyun üzerinden 404, kötü oyuncu id'si 404, düz metin içerik türü 400 (başka siteleri engeller). Reddedilen eylemler hiçbir şeyi değiştirmez. `reset-sessions` tüm oturumları kapatır ama şifre hâlâ çalışır. `reset-password` 8 ile 128 karakter ister (kısa ve 129 karakter 400 verir), oturumları kapatır, eski şifre çalışmaz olur, yenisi çalışır. `delete` oyuncuyu ve oturumlarını kaldırır, ikinci silme 404 verir, liste boştur ve e-posta yeniden serbest kalır.

#### `test_player_data()`

Player Data'yı (`/api/data/get|set|increment|list|delete`), oyuncu başına anahtar-değer kayıtlarını kanıtlar. Yardımcılar `player(name, game_key)` ve `data(path, body, who)`. İddialar: token gerekir (401); anahtar adları kontrol edilir (`bad key!` 400); eksik anahtar 404; düz metin içerik türü 400. İlk yazma `version` 1 ve `access` "private" değerine sahiptir. Herhangi bir JSON değeri çalışır (metin, sayı, bool, null, dizi). Bir yazma bir değer ister; bir metinde ya da anahtarda sıfır karakteri reddedilir; yaklaşık 40'ın üzerindeki derinlik reddedilir; 12288 baytı aşan değer boyutu 413 verir. Sürümler: doğru sürüm yazar; eski olan 409 `version_conflict` verir; sürüm 0 yalnızca oluşturur; negatif 400. `increment` oluşturur ve ekler, "by" bir sayı olmalıdır, yalnızca sayılar artırılabilir (`not_a_number`); 20 paralel artırmanın hepsi işlenir (yarış durumu (race) yok). Diğer oyuncular: private gizli kalır ve listelerde görünmez, başkaları için yazma yok (403), kötü oyuncu id'si 400. Kurallar (`/api/game/data/rules`) varsayılan erişimi ve anahtar başına erişimi (`private`, `public`, `server`) ayarlar: doğrulama 400/404; public anahtarlar başkalarınca okunabilir ama asla yazılamaz; bir `server` anahtarı kendi oyuncusunca okunabilir ama set/increment/delete 403 `read_only_key` verir; panel kurallara bağlı değildir (panel `data/set`, list, delete). İki oyun karşılaşmaz; token'lar kendi oyunlarında kalır. Eski sürümle silme 409 verir; iki kez silme 404 verir. Bir oyuncunun 100 anahtarı olabilir: 101. yeni anahtar 403 `too_many_keys` verir, ancak var olan bir anahtar yine de değişebilir. Data modülünü kapatmak (`/api/game/module` ile `sdkAccess` false) istemciler için 403 `sdk_disabled` verir, auth açık kalır, panel yine yazar. Data modülünde IP başına bir sınır (pencere başına bir istek) ikinci çağrıda 429 verir, auth'un kendi sınırı vardır. Data'yı UDP'ye geçirmek: HTTP yanıtları yalnızca data için `X-Ansekai-Protocol: udp` taşır; aynı çağrılar `UdpLink` üzerinden çalışır (`data.increment`, `data.get`, yanlış token 401 verir).
Hiçbir sayının tutamayacağı bir toplam `not_a_number` verir ve önceki sayı kalır; eskiden kalma böyle bir değer null olarak gelir, silinebilir ve oyuncunun listesini kapatmaz.

#### `test_player_goes_while_it_writes()`
Dört thread'in her biri, panel onları silerken verilerini durmadan yazan sekiz misafir yapar. Her cevap 200, 401 ya da 404'tür; sonunda hiç oyuncu kalmaz ve oyunun baytları sıfıra dönmüştür.

## Ayarlar, sabitler ve sınırlar

| ad | değer | anlamı |
|---|---|---|
| default token type / life | opaque, 30 gün | `test_tokens` başlangıcı |
| token life range | 0 (hiç) ile 3650 gün | 3651 ve negatifler 400'dür |
| token types | `opaque`, `jwt_hs256`, `jwt_eddsa`, `paseto_v4_public` | |
| guest cleanup days | 30 ile 3650 (0 kapatır) | |
| cleanup sweep tick | 5 saniye | testte 6 saniye uyunur |
| player list page size | 25 | `perPage` |
| search limit | 254 karakter tamam, 255 reddedilir | |
| password length | 8 ile 128 | sıfırlamada |
| Google client ids | oyun başına en fazla 10 | |
| Player Data value | en fazla 12288 bayt | üstü 413 |
| Player Data keys | oyuncu başına 100 | 101. yeni anahtar 403 |
| access levels | `private`, `public`, `server` | |

## Dikkat edilecek noktalar

- Test e-postaları sabittir; yeni bir veritabanı olmadan yeniden çalıştırmak kaydı bozar.
- `expire` ve `age` veritabanını doğrudan düzenler (`psql` ya da `main_sql`), bu yüzden yalnızca test sunucusunda çalışırlar.
- `test_guest_cleanup` ve `test_guests`, 5 saniyelik temizliğe bağlı uyku ve döngüler kullanır.
- Hiç bitmeyen bir oturum "yeniden giriş yapmaz", bu yüzden misafir temizliği, herhangi bir çağrıyla güncellenen `last_seen_at` değerine dayanır.
- `test_guests` hız sınırına ulaşmak için 100 kez kayıt yapar; bu IP'yi bir süre sınırlı bırakır, bu yüzden aynı dakikadaki sonraki testler etkilenebilir (belirsiz: test bir sıfırlama göstermez).
- 12288 baytlık sınıra `network.py` içindeki `test_quotas` da bağlıdır.

## Nasıl değiştirilir

- Yeni bir token türü eklemek için: onu `test_tokens` içindeki demete ekleyin, başlığı, imzayı ve claim'leri kontrol eden bir `verify_x` yardımcısı yazın ve türü `set_tokens` döngülerine ekleyin.
- Yeni bir giriş yöntemi eklemek için: `test_google_players` yapısını kopyalayın (yöntemi `/api/game/auth-method` ile açın, varsayılan olarak kapalı olduğunu, kötü girdileri, bir misafir için yükseltmeyi, WebSocket biçimini kontrol edin).
- Bir Player Data kuralı eklemek için: `test_player_data` içindeki `rules(default, keys)` kullanımını genişletin ve sahip, başka bir oyuncu ve panel için okuma ve yazmayı kontrol edin.
- Oyuncular üzerinde yeni bir panel eylemi eklemek için: rota adını `test_player_actions` içindeki demete ekleyin ki standart 401/404/400 kontrollerini alsın, sonra bir mutlu yol ekleyin.
