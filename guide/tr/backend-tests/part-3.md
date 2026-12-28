# backend-tests — bölüm 3: gecikme, yük, metrik ve native SDK uçtan uca testleri

## Bu bölüm nedir

Bu beş dosya `Ansekai/backend/tests/e2e/` içinde durur. Ansekai backend'inin uçtan uca (end-to-end, e2e) test takımının parçasıdır. Ansekai, oyun backend'idir (hesaplar, veri, odalar, depolama, eklentiler ve benzeri). Bir e2e test gerçek sunucu ikilisini (binary) başlatır, HTTP üzerinden konuşur ve cevapları denetler. Sunucunun içinde hiçbir şey taklit edilmez (mock yok).

Dosyaların dördü Python, biri Node.js'tir:

- `latency.py` — uzaktaki bir **node** üzerinde çalışan odaları sınar. *Node*, **main** sunucusuna (ana veritabanını tutan ilk sunucu) katılan ek bir sunucudur. *Home*, bir oyunun verisine sahip olan main sunucudur; node, odası çalıştığı sürece oyuncunun verisini ödünç alır ("lease"). Dosya sunucular arasına sahte 100 ms ağ gecikmesi koyar ve hiçbir şeyin kaybolmadığını, odanın tick hızını koruduğunu denetler. Ayrıca durdurulan, çöken, donan bir node'u ya da bölgeler arasında taşınan bir oyuncuyu sınar.
- `load.py` ve `load_room.mjs` — yük testi. `load.py` odalar açar ve bu odalarda Web SDK ile oynayan çok sayıda Node.js botu (`load_room.mjs`) başlatır. Tick hızı, boşluklar (gap), ping ve CPU sayılarını yazdırır. Yalnızca adı verilirse çalışır.
- `metrics.py` — grafikleri (yönetici ve oyun başına) ve Prometheus için `/metrics` uç noktasını sınar.
- `native.py` — native SDK'yı (C API'li, ayrı derlenen bir C++ istemci kütüphanesi, `SDKs/native/build` altında), ayrıca onun üstünde duran Godot eklentisini ve Unity çekirdeğini sınar. Bu derleme klasöründeki küçük C programlarını çalıştırır; çıkış kodlarını ve son çıktı kelimesinin `ok` olduğunu denetler.

Burada kullanılan kelimeler. **Room (oda)**, sunucuda çalışan tek bir maçtır; `join`, `message` ve `tick` olaylarını işleyen bir Luau betiği vardır (Luau, sunucunun oyun mantığı için çalıştırdığı betik dilidir). **Template (şablon)**, bir odanın tanımıdır (kaynak, tick hızı, bağlantı kipi). **Tick**, oda döngüsünün bir adımıdır; `tickRate` saniyedeki adım sayısıdır. **Self packet**, Ansekai'nin kendi mühürlü UDP paket biçimidir. **Link (bağlantı)**, bir oyun modülünün (veri, gerçek zamanlı, depolama) bir kip üzerinden kurduğu tek bağlantıdır: http, websocket, tcp, udp, webtransport. **Module (modül)**, bir oyunun kullanabileceği backend parçalarından biridir (veri, gerçek zamanlı, depolama, odalar...). **World (dünya)**, yüklenmiş bir fizik sahnesidir (senkronlanan nesneler için). **Sync (senkron)**, fizik senkron özelliğidir (sunucuda çalışan cisimlerin oyunculara anlık görüntüler (snapshot) olarak gönderilmesi).

## Baştan sona nasıl çalışır

Çalıştırıcı `__main__.py` dosyasıdır (bu bölümde değil). Sunucuyu, sahte bir Google'ı, sahte bir posta sunucusunu başlatır, sonra `Step(module, function, needs=..., named=...)` kayıtlarından oluşan bir listeyi çalıştırır. Bu bölümdeki her test fonksiyonu bir adımdır (step):

```
__main__.py  -> builds environment: metrics.environment() is merged into server env
             -> Step(native, native.test_native_siv) ... test_unity     (always, if built)
             -> Step(metrics, metrics.test_metrics, needs="admin")
             -> Step(native, native.test_native_reconnect, needs="admin")
             -> Step(load, load.test_room_load, named=True)            (only when named)
             -> Step(latency, latency.test_remote_latency, needs="admin", named=True)
             -> Step(latency, test_remote_shutdown / crash / hang / move, needs="admin")
```

`needs="admin"`, adımın `admin` (bir yönetici çerezi) ve `path` (gizli yönetici yolu) argümanlarını aldığı anlamına gelir. `named=True`, adımın yalnızca komut satırında adı verilirse çalıştığı anlamına gelir (örneğin `tests/e2e build/ansekai load`).

Bir native testin tipik akışı:

```
Python test: make an account + game through the panel API
  -> set modules / rules / templates through /api/game/... calls
  -> run C program (ansekai_smoke, _rooms, _links ...) with url, game key, email, password
  -> C program plays as a client, exits 0 and prints "ok" last
  -> Python check(code == 0 and output.endswith("ok"))
```

Bir gecikme testinin tipik akışı:

```
start_node(i) -> forget_member() -> POST /api/setup role=node  (node joins main)
create account, plan "live", game, template, publish, enable region
tc netem delay on loopback ports 4096..4223   (only the node's ports)
open room in region -> players register, join with a ticket, open a Socket to the node
measure tick rate and gaps, write on the home, stop counting
compare what the room counted with what the home stored
```

Ortak yardımcılar (`check`, `call`, `new_account`, `create_game`, `game_detail`, `give_plan`, `start_node`, `stop_node`, `forget_member`, `main_sql`, `Socket`, `BASE`, `PORT`, `TLS_PORT`, `TCP_PORT`, `UDP_PORT`, `server_environment`) bu modülün diğer bölümleri olan `harness.py`, `clients.py`, `wire.py` ve `worlds.py` dosyalarından gelir. Burada yalnızca kullanılırlar, tanımlanmazlar.

## Dosyalar

### `Ansekai/backend/tests/e2e/latency.py` — yavaş ağda uzak node'lardaki odalar ve node arızaları

Dosya `harness`, `clients`, `wire` içindeki her şeyi içe aktarır. Sabitler ortam değişkenlerinden okunur; böylece geliştirici bir çalıştırmayı ayarlayabilir. Yavaş ağ, loopback arayüzünde Linux `tc` (traffic control) ve `netem` ile yapılır; parolasız `sudo` gerekir. `Network` test sınıfı, çökme/donma/taşıma testleri için bir ya da iki node ile sayaç tutan odalı bir oyun başlatan yardımcıdır.

#### `DELAY_MS`
Her yön için milisaniye cinsinden gecikme; ortam değişkeni `LATENCY_DELAY_MS`, varsayılan 100. Bu yüzden bir gidiş-dönüş 200 ms veya daha fazladır. `delay` içinde ve yazdırılan raporda kullanılır.

#### `EXACT`
Ortam değişkeni `LATENCY_EXACT` `"0"` olmadıkça True. Sanitizer'lı (sanitizer) bir derleme bir tick'in izin verdiğinden daha yavaş çalışır; bu yüzden bazı tick'ler erken biter ve sayılar tam eşleşemez. İki tam sayı denetimini atlamak için `LATENCY_EXACT=0` verilir.

#### `PLAYERS`
15. Yorum, bir tick'in 50 çağrı yapabileceğini söyler (oyuncu başına 3, oyun için 3, sayılar için 1, paylaşılan bir sayaç için 1).

#### `WORK`
Her tick'te her oyuncu için oda betiğine eklenen bir Luau parçası: `ansekai.data.increment(player, "steps", 1)`, `mark` oku, `mark + 1` yaz. Ortam değişkeni `LATENCY_WORK=none` ise boş dizedir (yalnızca odayı ölç). Not: test, betik metninin içinde kendi başına Luau `WORK` boolean'ı da kurar (bkz. `test_remote_latency`).

#### `SECONDS`
20. Ölçüm süresi; test bunun yarısı kadar iki kez uyur.

#### `TICK_RATE`
Şablon için saniyede 128 tick.

#### `delay(on)`
Sahte gecikmeyi açar veya kapatır.
- Parametre `on`: kurmak için True, yalnızca kaldırmak için False.
- Yan etkiler: `sudo -n tc ...` komutlarını çalıştırır (başarısız olurlarsa yok sayılır, `check=False`). Önce `lo` üzerindeki kök qdisc'i siler. `on` ise 3 bantlı bir `prio` qdisc ekler, 3. banda bir `netem` qdisc koyar (`DELAY_MS` ms gecikme, ayarlıysa `LATENCY_LOSS` yüzde kayıp) ve hedef ya da kaynak portu `4096 / 0xff80` (4096 ile 4223 arası portlar) ile eşleşen trafiği o banda gönderen iki u32 filtresi ekler. Yani yalnızca test node'larının portları bekler; PostgreSQL ve ScyllaDB hızlı kalır.
- Çağıran: `test_remote_latency` (açar ve `finally` içinde kapatır). Bilerek iki kez kapatılır (tekrarı güvenlidir).
- Tuzak: `sudo` parolasız değilse sessizce hiçbir şey olmaz ve test hiç gecikme ölçmez.

#### `test_remote_latency(admin, path)`
Neyi kanıtlar: home'a yavaş bir bağlantısı olan bir node üzerindeki oda tick hızını korur, hiçbir tick bir gidiş-dönüşü beklemez, home'daki bir değişiklik node kopyasına bir saniye içinde push ile ulaşır ve hiçbir oyuncu adımı kaybolmaz ya da iki kez sayılmaz.
Adımlar:
1. `start_node(0)`, `forget_member` (o isimdeki eski bir üyeyi siler, bir katılım kodu (join code) döndürür), rolü `node` ve bölgesi `Europe` olan `POST /api/setup`; 201 bekler.
2. Yeni hesap `latency@example.com`, plan `live`, oyun "Far Rooms", e-posta/parola doğrulaması açık.
3. Bir Luau betiğiyle `far` şablonunu oluşturur (matchSize 2, matchWait 30, playersOpen, `TICK_RATE`). Betik her oyuncuyu kendi belleğinde sayar (`counted`), isteğe bağlı olarak tick başına `WORK` yapar, `lat/seen` değerini artırır, `lat/outside` değerini okur (gecikmeyi ölçmek için testin home'a zamanıyla birlikte yazdığı bir değer), `lat/ticks` alanına tick'leri, hızı, en yavaş boşluğu, sayıları, issued ve outside_lag değerlerini yazar; ve `ansekai.cache.increment("lat:hits", 1)` çağırır (oda tick atmaya devam ederken home'un cevabını bekleyen paylaşılan bir sayaç). Bir `message` işleyicisi `stop` (saymayı durdur) ve `reset` (ölçümü sıfırla) mesajlarına tepki verir.
4. Şablonu yayımlar; oda bölgelerini `Default` ve `Europe` olarak ayarlar.
5. `delay(True)`, sonra Europe'ta bir oda açar (201 bekler).
6. `PLAYERS` içindeki her biri için: kayıt olur, `ticket` dönene kadar (en fazla 10 sn) `POST /api/rooms/join` yapar, bilet ile node portuna bir `Socket` açar (durum 101 olmalı), bir `hello` çerçevesi (frame) gönderir, bir `reply` bekler.
7. 3 sn ısınma, `reset` gönderir, `SECONDS/2` bekler, `lat/ticks` değerini okur. Denetimler: hız `TICK_RATE` değerinin %80'inin üstünde; en yavaş boşluk 0,1 sn altında.
8. İş (work) açıksa: üç kez, panel home'a `lat/outside` değerini o anki zamanla yazar ve test odanın bunu görmesini bekler; tüm gecikmelerin var olduğunu ve medyanın 1 sn altında olduğunu denetler.
9. İkinci bir `reset`; `SECONDS/2` süresince dört oyuncu her saniye home'a `bonus` yazar (böylece home veriyi geri alır ve node onu yeniden alır). Hızı ve boşluğu yazdırır.
10. `finally: delay(False)`. `stop` gönderir, `lat/ticks.stopped` olana kadar bekler, odayı kapatır, soketleri kapatır, bekler.
11. `counted` (oda belleği) ile home'un oyuncu başına `steps` değerini karşılaştırır, 15 sn'ye kadar yeniden dener. Uyuşmazlıkta oda günlüklerini (log) yazdırır. Denetim `not lost or not EXACT`. Aynısı `mark` için de geçerlidir (tek tick'te okuma ve yazma).
12. İş açıksa: paylaşılan sayaç `lat:hits`, `issued <= hits <= issued + 1` koşulunu sağlamalıdır (her artırma bir kez ulaştı; sonuncusu sayılabilir ya da sayılmayabilir).
13. `finally` gecikmeyi kapatır ve `stop_node` çağırır.
İç yardımcılar: `panel(where, body)`, `/api/game/rooms/<where>` adresine post eder ve `(status, json)` döndürür; `realtime(path_name)`, `/api/realtime/get` okur ve `node.value` döndürür; `data(who, name)`, `/api/data/get` okur.
Kenar durumu: `outside_lag` beklemesi için döngü koşulunun tuhaf bir ikinci kısmı vardır (`abs(...) < 0`, her zaman yanlış); yalnızca ilk kısım ve 5 sn'lik süre sınırı sayesinde çalışır. Çağıran: `Step(latency, latency.test_remote_latency, needs="admin", named=True)`, yani yalnızca adı verilirse çalışır.

#### `test_remote_shutdown(admin, path)`
Neyi kanıtlar: temiz biçimde duran bir node, çıkmadan önce son değişikliklerini gönderir ve ödünç aldığı oyuncu verisini home'a geri verir.
Akış: bir node katılır, oyuncu başına sayan ve `ansekai.data.increment(player, "steps", 1)` yapıp `stop/counted` yazan, `busy` adlı (tick hızı 64) bir şablonlu oyun oluşturulur. Oda açma `region_unavailable` cevabı verdiği sürece 15 sn'ye kadar bekler (ölü bir node'un ismini kullanan bir node, gossip (node'lar arası sağlık konuşması) tarafından birkaç tur içinde yeniden pinglenir). Üç oyuncu katılır. 2 sn sonra ana veritabanı tablosu `data_leases` içinde bu oyun için 3 satır olmalıdır (node onların verisini tutuyor). Sonra `stop_node(node)`. `stop/counted` okunur; her oyuncunun home'daki `steps` değeri oda sayısından en fazla 1 farklı olabilir (son tick gönderilmiş olabilir de olmayabilir de). Sonra `data_leases` içinde 0 satır olmalıdır (geri verildi). `finally`, durdurulmadıysa node'u durdurur.

#### `COUNTING`
`Network` tarafından kullanılan bir Luau betik dizesi. Her tick'te odadaki her oyuncu için önce `ansekai.data.increment(player, "steps", 1)` yapar, sonra sayar; böylece meşgul bir makinenin ortasında bitirdiği tick, kaydetmediğini saymaz; sayıları `count/<room id>` alanına yazar.

#### `Network` (sınıf)
Küçük bir çok bölgeli kurulum hazırlayan yardımcı.
- `__init__(admin, path, email, regions)`: `(0, 2)` node indekslerini `regions` ile eşleştirerek her biri için bir node başlatır, `forget_member` çağırır ve bölgesiyle katar (201 bekler). İndeks 1 atlanır, çünkü `test_network` içindeki bir node ismiyle kalıcı olarak silinmiştir. Sonra bir sahip hesabı, plan `live`, oyun "Far Rooms", e-posta doğrulaması, bir `count` şablonu (tick hızı 64, `COUNTING`) oluşturur, yayımlar, bölgeleri `Default` artı verilenler olarak ayarlar.
- `panel(where, body)`: yukarıdaki testlerdekiyle aynı, sahip çerezini kullanır.
- `open(region)`: bir bölgede `count` şablonunun odasını açar, `region_unavailable` durumunda 15 sn'ye kadar yeniden dener; 201'i denetler; oda kimliğini döndürür.
- `player(email)`: bir oyuncu kaydeder; `(oyuncu kimliği, oyun anahtarı ve bearer token içeren başlıklar)` döndürür.
- `join(room, who)`: bir bilet alır (10 sn'ye kadar yeniden dener), url'si cevaptaki `url` ile eşit olan node'u seçer (yoksa ana `PORT`), bir `Socket` açar, `hello` gönderir, `reply` bekler; soketi döndürür.
- `steps(who)`: oyuncunun home'daki `steps` veri değeri, 200 dışı cevapta `None`.
- `counted(room, player)`: gerçek zamanlı olarak `count/<room>` okur ve o oyuncunun sayısını döndürür. Boş bir Luau tablosu boş bir JSON listesi olarak gelir; bu yüzden sözlük olmayan değerler 0 verir.
- `leases(player)`: oyuncu için `data_leases` satır sayısı (ana veritabanında SQL).
- `stop()`: hâlâ çalışan her node için `SIGCONT` gönderir (donmuş olabilir diye) ve `stop_node` çağırır.

#### `wait(condition, what, seconds=15)`
`condition()` doğru olana kadar her 0,2 sn'de yoklar (poll), olmazsa `check(False, what)` çağırır. Aşağıdaki üç testte kullanılır.

#### `test_remote_crash(admin, path)`
Neyi kanıtlar: bir node oyuncu verisini tutarken ölürse (SIGKILL), home'a yapılan bir yazma uzun beklemez (4 sn altında), veriyi geri alır, yazmayı saklar ve oyuncu home'daki bir odada devam edebilir.
Akış: bir Europe node'u, iki oyuncu bir Europe odasına katılır. İki lease'i ve 50'nin üstünde steps değerini bekler. Node'u öldürür. `steps=1000` için bir `/api/data/set` 4 sn altında 200 cevap vermelidir; o oyuncunun lease'i 0 ve steps 1000 olmalıdır. İkinci oyuncu `Default` (home) içindeki bir odaya katılır ve steps değeri önceki değerin 20'den fazla üstüne çıkmalıdır. `finally: network.stop()`.

#### `test_remote_hang(admin, path)`
Neyi kanıtlar: cevap vermeyi bırakan bir node (SIGSTOP, bozuk bir ağ gibi), uyandığında home'un daha yeni yazmasının üzerine yazamaz.
Akış: bir Europe odasında bir oyuncu, lease tutuluyor, steps 50'nin üstünde. Node'a SIGSTOP, 0,5 sn bekle, home'a `steps=100000` yaz (4,5 sn altında 200 cevap vermeli). SIGCONT. steps değerinin 100020'nin üstüne çıkmasını 30 sn'ye kadar bekler (oda home'un değerinden devam eder), sonra 2 sn sonra steps değerinin hâlâ 100000'in üstünde olduğunu denetler; yani eski node verisi onun üzerine hiç geri gelmemiştir.

#### `test_remote_move(admin, path)`
Neyi kanıtlar: önce Europe'ta sonra Asia'da oynayan bir oyuncu hiç steps kaybetmez; veri node'dan node'a home üzerinden taşınır.
Akış: iki node (indeks 0 ve 2), bölgeler Europe ve Asia. Oyuncu Europe odasına katılır, oda 100'den fazla sayana kadar bekler, soketi kapatır, 2 sn sonra `first` değerini kaydeder ve odanın saymayı bıraktığını denetler. Sonra aynısı Asia odasında (`second`). Son olarak home'un `steps == first + second` olmasını bekler.
#### `test_home_away(admin, path)`
Neyi kanıtlar: bir oyunun home'u ölür ve bir lease'in ömründen uzun süre sonra geri gelir, node'daki odadan hiçbir şey kaybolmaz.
Akış: bir Europe odasında bir oyuncu, lease tutuluyor, steps 50'nin üstünde. Home öldürülür, 35 saniye geçer, yeniden başlar. O sürenin adımları 20 saniye içinde ulaşır; 8 saniye sonra oda hâlâ açıktır; oyuncu ayrıldıktan sonra home'da tam olarak odanın saydığı adımlar vardır.

#### `test_node_comes_back(admin, path)`
Neyi kanıtlar: ölen bir node lease'lerinin süresi dolmadan yeniden başlar ve ilk değişiklikleri diğerleri gibi sayılır; bir oyuncunun tek adı vardır.
Akış: node 200 adımdan sonra öldürülür ve yeniden başlatılır, home lease'i hâlâ tanır. Yeni bir oda sayar ve sonunda home'da önceki adımlar artı yeni odanınkiler vardır. Sonra kodu bir anahtarı bir oyuncunun id'siyle ve aynı id'nin büyük harflisiyle yazan bir oda: ikisi de aynı değeri okur, tek lease vardır ve "nobody" bir oyuncu değildir.

#### `test_remote_gift(admin, path)`
Neyi kanıtlar: iki oyuncuya dokunan home kodu, başka yerdeki bir oda onlardan birini sürekli yazarken geçer.
Akış: hediyeleri alan oyuncu, adım sayan bir Europe odasındadır. Home'un bir rpc'si önce verene, sonra alana ekler, beş kez; her çağrı 200 cevaplamalıdır ve test ne kadar sürdüklerini yazar. Sonunda `given` 5, `coins` 25'tir ve home'da odanın saydığı her adım vardır.


#### `test_remote_open(admin, path)`
Neyi kanıtlar: oyunun kodu transaction'ının ortasında oda açar ve çalışan odalar alır.
Akış: bir rpc bir plan yazar, davetli bir oyuncuyla bir oda oluşturur, bir oyuncu daha ekler, sonra testin bir trigger'ının her biri için veritabanını 0,7 saniye beklettiği üç değer yazar. Europe'taki bir node ve home için: odanın `start`'ı planı bulur, iki oyuncu da bilet alır, üçüncüsü `not_invited` duyar ve kayıt üç saniye sonra hâlâ açıktır. Aynı rpc sonunda bir hatayla ne kayıt ne odadan bir iz bırakır, `ansekai.rooms.close` ile kapalı bir kayıt bırakır ve oda başlamaz, kodu hemen biten bir şablonla da "error" diyen bir kayıt bırakır. Sonda node öldürülür: kayıt kapanır ve oyunun logları bir odanın başlamadığını söyler.

#### `test_remote_flood(admin, path)`
Neyi kanıtlar: durmadan yazan bir oda diğerlerinden bir şey almaz.
Akış: bir oda saniyede 32 tick'in her birinde 11 KB'lık 40 cache değeri yazar. Aynı node'da yanında aynı oyunun bir odası ve başka bir hesabın bir odası çalışır; ikisi de her tick'te daha önce hiç okumadığı bir yolu okur, yani her okuma home'u bekler. İkisi de cevap almalıdır, diğer oyun saniyede 4'ten fazla. Sonra main 15 saniye SIGSTOP ile durdurulur: node en çok 150 MB büyüyebilir ve SIGCONT'tan sonra odalar devam eder.

#### `test_blocked_call(admin, path)`
Neyi kanıtlar: arka planda bekleyemeyen bir çağrı, burada `table.sort` içinde, odasını on saniye tutar, daha uzun değil. Main hemen öncesinde SIGSTOP ile 25 saniye durdurulur.

#### `test_older_node(admin, path)`
Neyi kanıtlar: eski bir sürümün gerçek bir sunucusu, şimdiki main'in yanında hiçbir yazmayı kaybetmez. Yalnızca `E2E_OLDER_NODE` (binary'si) ve `E2E_OLDER_NODE_DIR` (derlendiği backend klasörü) verilince çalışır.
Akış: node şimdiki derlemeyle katılır ve eskisiyle yeniden başlar. TCP, QUIC ve HTTP için oradaki bir oda 500 yol yazar; bu sırada main'in veritabanı 6 saniye yoktur ve main yeniden başlar. 500'ün hepsi orada olmalıdır.

### `Ansekai/backend/tests/e2e/load.py` — oda yük testi sürücüsü

Docstring: odalar dolarken tick hızının, tick'ler arası boşlukların ve ping'in nasıl dayandığını gösterir. Yalnızca adı verilirse çalışır. Botlar aynı makinede çalışır; bu yüzden sayılar makineden daha iyi olamaz. En az 4 çekirdek ve `taskset` varsa sunucu çekirdeklerin ilk yarısına, botlar ikinci yarısına sabitlenir (pin), sanki iki makine gibi.

#### `TICK`
Ortam değişkeni `LOAD_TICK`, varsayılan 32: şablonun tick hızı.

#### `INPUT_HZ`
Ortam değişkeni `LOAD_INPUT_HZ`, varsayılan "10": her botun ne sıklıkla bir hareket gönderdiği. Botlara dize olarak geçirilir.

#### `SECONDS`
Ortam değişkeni `LOAD_SECONDS`, varsayılan "15": aşama başına ölçüm süresi (dize).

#### `STAGES`
Ortam değişkeni `LOAD_STAGES`, varsayılan `1x250,1x500,1x1000,4x500`. `(rooms, players per room)` demetlerine (tuple) ayrıştırılır.

#### `CORES`, `SERVER_CORES`, `BOT_CORES`
`os.cpu_count()` (ya da 2); sunucu `0-(CORES//2-1)` alır, botlar üst yarıyı alır; `taskset` liste dizeleri olarak.

#### `PIN`
Ortam değişkeni `LOAD_PIN` "1" ise (varsayılan), `CORES >= 4` ise ve `taskset` bulunursa True.

#### `PER_PROCESS`
Ortam değişkeni `LOAD_PER_PROCESS`, varsayılan 100: Node.js bot süreci başına oyuncu (daha fazlası botları darboğaz yapar).

#### `ROOM`
Test odasının Luau betiği: `join` olayında oda durumunda (state) `p/<player>` değerini `{x=0,y=0}` yapar; `move` türündeki `message` olayında o oyuncunun `x`,`y` değerlerini ayarlar; her tick'te `count` değerini artırır ve durumda `tick` değerini ayarlar. Botlar `tick` değerini izler.

#### `server_pid()`
`build/ansekai` ile eşleşen en yeni süreç kimliğini (`pgrep -n -f`) dize olarak döndürür. Sabitleme ve CPU okuma için kullanılır.

#### `process_cpu(pid)`
`/proc/<pid>/stat` dosyasını okur ve kullanıcı artı sistem CPU saniyelerini döndürür (kapanış parantezinden sonraki 11. ve 12. alanlar, saat tick'lerine bölünür). Dosya yoksa (süreç bitti) 0 döndürür.

#### `server_cpu_seconds()`
Sunucu pid'i için aynısı, ama ayrıca 17. alanı (iş parçacığı (thread) sayısı) da döndürür. Sunucu yoksa hata fırlatır.

#### `test_room_load()`
Neyi kanıtlar: oyuncular her aşamada katılabilir (tek sert denetim her satır için `joined > 0`); gerisi bir rapordur.
Akış:
1. Hesap, plan `live`, oyun "Load Game", misafirler (guests) açık. Kimlik doğrulama sınırlarını kaldırır (tüm kurallar, allow ve block boş), çünkü her bot tek bir adresten gelir.
2. `ROOM`, `TICK`, maxPlayers 1000 ile `arena` şablonunu oluşturur ve yayımlar.
3. `PIN` ise sunucuyu `taskset -a -pc` ile sabitler.
4. Her aşama için: `rooms` kadar oda açar; her oda için `ceil(players / PER_PROCESS)` kadar `node load_room.mjs BASE key room count SECONDS INPUT_HZ` süreci başlatır (sabitlenmişse `taskset -c BOT_CORES` altında). Öncesinde sunucu CPU'sunu ve bot CPU'sunu okur; `0.8 * SECONDS` uyur ve pencere içindeki bot CPU'sunu okur (biten sürecin `/proc` kaydı kalmaz); her sürecin son stdout satırını JSON olarak toplar (`{` ile başlamalı).
5. Tek bir satır kurar: joined ve lost toplamları; en kötü durum birleşimi (saniyedeki tick için p50 ve p5 minimumu; boşluk için p95, p99, max maksimumu; ping p50, p95; katılma saniyesi); `server cores` (CPU saniyesi bölü duvar saati süresi), `bot cores`, `threads`, birleştirilmiş `errors` ve `closes`, `lost at`, `protocols` listeleri. JSON olarak yazdırır. Odaları kapatır ve 3 sn bekler.
6. Sonunda oyunun oda günlüklerini okur, ilk 12'sini yazdırır ve her satırın 0'dan fazla joined değerine sahip olduğunu denetler.
Çağıran: `Step(load, load.test_room_load, named=True)`.

### `Ansekai/backend/tests/e2e/load_room.mjs` — `load.py` için tek bir bot süreci

`node load_room.mjs <url> <game key> <room> <players> <seconds> <inputs a second>` olarak çalıştırılır. `createClient` fonksiyonunu `SDKs/web/dist/index.js` konumundaki derlenmiş Web SDK'dan içe aktarır (yani Web SDK derlenmiş olmalıdır). Ölçtüklerini içeren tek bir JSON satırı yazdırır. Bir modül değil, bir betiktir; bu yüzden girdileri en üst düzey parçalardır.

#### Üst düzey kurulum
Argümanları okur; `joinAtOnce = 40` (gruplar halinde katıl); `closes` ve `lostAt` soketlerin neden kapandığını ve oyuncuların ne zaman kaybedildiğini toplar. Ortam değişkeni `LOAD_WS` bir klasör belirtirse WebSocket sınıfı oradaki `ws` paketinden gelir (hataları bir çerçevenin neyinin yanlış olduğunu söyler); aksi halde global `WebSocket` kullanılır. Sonra `globalThis.WebSocket` değerini, her `error` ve `close` olayını `closes` içinde `1006 - unclean` gibi bir metin anahtarı altında sayan bir alt sınıfla değiştirir.

#### `errors`, `bots`
Hata kodu sayaçları ve bağlı botların listesi.

#### `note(error)`
`errors[code]` değerine bir ekler; code, `error.code`, yoksa `error.message`, yoksa dize biçimidir.

#### `bot()` (async)
Bir istemci yapar, `client.auth.guest()`, `client.rooms.join(roomId, { format: env LOAD_FORMAT or "binary" })` çağırır. Oda olayı `state` geldiğinde oda durumundan `tick` okur ve değiştiyse o anki `performance.now()` değerini `seen.ticks` içine iter. `lost` olayında `seen.lost` ayarlar ve `lostAt` içine `[başlangıçtan beri ms, bots.length]` kaydeder. `seen` nesnesini döndürür (`room` ile birlikte).

#### Ana akış
- Botları 40'lık gruplar halinde katar; başarısız bir bot `note` çağırır ve elenir. `joinSeconds` kaydedilir.
- `inputHz > 0` ise her bota, 0..100 arası rastgele `{kind: "move", x, y}` gönderen bir interval verilir.
- 2 sn bekler, sonra her botun tick'lerini temizler ve `seconds` süresince ölçer.
- Her bot için: penceredeki saniye başına tick; ardışık tick'ler arasındaki boşluklar; oda ping'i (`room.ping` saniye çarpı 1000).
- Yardımcılar `sorted`, `at(list, part)` (yüzdelik (percentile) seçimi, boş liste için `null`), `round` (bir ondalık).
- JSON yazdırır: `joined`, `joinSeconds`, `lost`, `ticksPerSecond {p50,p5,min}`, `gapMs {p50,p95,p99,max}`, `pingMs {p50,p95}`, `errors`, `closes`, `lostAt` (ilk 5 ve son 3), `lostCount`, `protocols` (`room.protocol` başına sayı).
- Zamanlayıcıları temizler, her botu ayrılmaya zorlar (hatalar yok sayılır), `process.exit(0)`.
Kenar durumu: katılamayan bir bot hiçbir zaman kayıp (lost) sayılmaz. `LOAD_WS` için varsayılan yoktur.

### `Ansekai/backend/tests/e2e/metrics.py` — grafikler ve Prometheus `/metrics`

Docstring: yönetici tarafının ve bir oyunun grafikleri ve `/metrics`. Grafiklerin bir dakikası testlerde bir saniyedir; yani bir saat bir dakikadır.

#### `TOKEN`
`"test-metrics-token-0123456789"`: sunucuya `ANSEKAI_METRICS_TOKEN` olarak verilen değer.

#### `environment()`
Sunucu sürecine eklenen ortam değişkenlerini döndürür: `ANSEKAI_METRICS_MINUTE=1` (grafik verisinin bir "dakikası" bir saniye sürer) ve `ANSEKAI_METRICS_TOKEN`. Çağıran: `__main__.py`, sunucu ortamına birleştirilir.

#### `test_metrics(admin, path)`
Sırayla kanıtlar:
1. Bu makineden `GET /metrics`, `text/plain` içerik türüyle 200 döndürür ve şu seri adlarını içerir: `ansekai_requests_total{class="5xx"}`, `ansekai_request_duration_seconds_bucket{le="+Inf"}`, `ansekai_db_queries_total`, `process_resident_memory_bytes`, `ansekai_connections`, `ansekai_late_ticks_total`.
2. Dışarıdan geldiğini iddia eden bir istek (başlık `X-Ansekai-Client: 203.0.113.5`) token olmadan ve yanlış bearer ile 404, doğru bearer ile 200 alır.
3. Bir oyun sahibi hesabı "Graphs" oyununu oluşturur, API anahtarını alır ve 5 oyuncu kaydeder (böylece oyunun çağrıları olur).
4. Yönetici başlığı olmadan `/api/admin/metrics` 404'tür; `range=forever` 400'dür.
5. 15 sn'ye kadar sunucu ve oyun için `range=1h` yoklar, `requests > 0` olan bir nokta ve `calls > 0` olan bir oyun noktası bulana kadar. Sunucu gövdesinin `node` ve `nodes` içerdiğini, noktanın `p95, queries, cpu, memory, connections, rooms, lateTicks` anahtarlarına sahip olduğunu ve `memory > 0` olduğunu denetler; `queries > 0`; oyun noktasında `calls >= 5`.
6. Başka bir hesap bu oyunun metrikleri için 404 alır; sahip için `range=7d` 200 verir (daha uzun aralıklar saat cinsindendir).
7. 75 sn'ye kadar noktalar görünene kadar `range=7d` yoklar; ilk noktada `requests > 0` olmalı ve serinin `resolution` değeri 60 olmalıdır (bir test saati bir dakikadır ve dakikaları tek bir nokta olur).
İç yardımcılar: `admin_metrics(query)` (yönetici çerezi ve `X-Ansekai-Admin` ile `GET /api/admin/metrics`), `game_metrics(query, cookie=owner)` (`GET /api/game/metrics?id=...`). İkisi de `(status, json or {})` döndürür.
Çağıran: `Step(metrics, metrics.test_metrics, needs="admin")`; yeni oyunlar artakalan üyelere gitmesin diye ağ testlerinden önce yerleştirilmiştir.

### `Ansekai/backend/tests/e2e/native.py` — native SDK, Godot ve Unity uçtan uca testleri

Docstring: native SDK'nın C API'si, sunucuya karşı tam bir oturumu, odaları ve bir kesintiden sağ çıkan bir aboneliği çalıştırır. Ayrıca `worlds` modülünü içe aktarır (fizik dünyaları yüklemek için). Her test derlenmiş bir C programı arar; yoksa "skipped ..." yazdırır ve döner (başarısızlık değildir). İstisna Godot ve Unity'dir: `ANSEKAI_E2E_REQUIRE_GODOT` / `ANSEKAI_E2E_REQUIRE_UNITY` ayarlıysa başarısız olurlar (CI bunları ayarlar).

#### `BUILT`
Native derlemenin klasörü: ortam değişkeni `ANSEKAI_E2E_NATIVE`, yoksa test klasörüne göre `SDKs/native/build`. Yorumdaki derleme komutu: `cmake -S SDKs/native -B SDKs/native/build -G Ninja && ninja -C SDKs/native/build`.

#### `program(name)`
`BUILT/ansekai_<name>` yolunu döndürür; yoksa bir atlama mesajı yazdırır ve `None` döndürür. Buradaki her native test tarafından kullanılır.

#### `native_game(owner, name)`
Bir oyun oluşturur, `email_password` kimlik doğrulama yöntemini açar, `(oyun kimliği, API anahtarı)` döndürür. Buradaki testlerin çoğu tarafından kullanılır.

#### `test_native_sdk()`
Neyi kanıtlar: tüm istemci oturumu (kayıt, veri vb., `ansekai_smoke` içinde yapılır) düz HTTP üzerinden, test sertifikasıyla TLS üzerinden, "insecure" (güvensiz; geliştirici sunucusu, denetim yok) TLS üzerinden çalışır ve güvenilmeyen bir sertifika reddedilir.
Akış: paylaşılan gerçek zamanlı yolu `rooms` olan bir oyun, TLS anahtar değişimi üzerinden chacha20_poly1305 ile bir websocket üzerindeki `data` modülü (böylece istemci veriyi bir WebSocket'e taşır) ve en ve tr dillerinde `menu.play` içeren yayımlanmış içerik. İç `run(url, email, *extra)`, geçici bir klasörde `ansekai_smoke url key email password session.json *extra` çalıştırır (zaman aşımı 120 sn). Dört durum: `BASE`; sertifikalı `https://localhost:TLS_PORT`; `("-", "1")` ile (insecure açık); `("-", "0", "untrusted")` ile. Her biri 0 ile çıkmalı ve "ok" ile bitmelidir. (Belirsiz: oturum dosyasından sonraki smoke argümanlarının tam anlamı; bunlar `ansekai_smoke` kaynağından gelir, burada okunmadı.)

#### `test_native_rooms()`
Neyi kanıtlar: odalar C API üzerinden her bağlantı kipinde, ML-KEM çeşidiyle çalışır ve düz HTTP üzerindeki bir UDP odası websocket'e geri düşer (fallback).
Akış: plan `live`; tek bir Luau betiği (join `players/<id>` değerini `hp=100` ve bir vektörle ayarlar; `hit` mesajı hp'yi düşürür, `at` mesajı `ansekai.room.send` ile geri yansıtır, `done` odayı kapatır). Altı şablonu oluşturur, yayımlar ve oyunculara açar: `native_duel` (boyut 1, websocket), `native_pair` (boyut 2, bekleme 600, websocket), `native_duel_tcp`, `native_duel_udp`, `native_duel_kem` (udp, `aes_256_gcm_siv`, `ml_kem_768`), `native_duel_wt` (webtransport). Sonra `ansekai_rooms` programını yedi kez çalıştırır (HTTP üzerinde websocket, TLS üzerinde websocket, tcp, udp, KEM'li udp, webtransport ve `("-", "websocket", "native_duel_udp")` ile düz HTTP üzerinde bir udp odası); her biri için zaman aşımı 180 sn.

#### `SYNC_OBJECTS`
SDK testlerinin şablonlarının, oyuncularının yaptığı nesneler hakkında söyledikleri (`Hero`, `Crate` ve Godot sahneleri), `syncObjects` için.

#### `test_native_sync()`
Neyi kanıtlar: C API üzerinden senkronlanan nesneler: bir kahraman (hero) bir duvara yürür ve içinden geçer, başka bir oyuncu bunu anlık görüntülerden çizer; websocket, webtransport ve udp üzerinde ve %25 paket kaybıyla UDP üzerinde.
Akış: `worlds.arena(5)` yükler (yakın yüzü x 4,5'te olan duvar; (belirsiz: tam geometri `worlds.py` içindedir)). Her kip için `sync_<mode>` şablonunu (tick hızı 32) oluşturur, dünyayı bağlar, yayımlar, bir oda açar ve `ansekai_sync url key room emailA emailB password ...` çalıştırır. `BUILT` içinde `libansekai_netfault.so` varsa, onun `LD_PRELOAD` ile yüklendiği ve `ANSEKAI_TEST_UDP_LOSS=0.25` verildiği bir UDP odası daha çalıştırır; böylece doğma (spawn), düzeltme (correction) ve yok olma (despawn) mesajlarının her biri kaybolabilir ve başka bir yoldan ulaşmalıdır.

#### `test_native_links()`
Neyi kanıtlar: data ve realtime modülleri sunucunun sunduğu her şifre ve anahtar değişimi birleşimiyle çalışır ve yalnızca UDP olan bir modül tarayıcı kipine geri düşer.
Akış: `modules(mode, encryption, exchange)`, hem `data` hem `realtime` için `/api/game/module` adresine post eder. Çalıştırmalar: altı şifrenin her biri (`chacha20_poly1305`, `aes_256_gcm`, `aes_128_gcm`, `aria_256_gcm`, `aes_256_gcm_siv`, `aes_128_gcm_siv`) TLS anahtarlarıyla tcp ve udp üzerinde; sonra udp üzerinde ML-KEM 512, tcp üzerinde 768, udp üzerinde 1024; sonra webtransport. Her biri `ansekai_links url key email password cert expected_mode` çalıştırır; son argüman istemcinin sonunda bulunması gereken kiptir. Son olarak modül `exclusive` ve `browser: ["websocket"]` ile udp'ye ayarlanır ve istemci düz HTTP üzerinden çalıştırılır, `websocket` beklenir (UDP, TLS olmadan açılamaz).

#### `test_native_faults()`
Neyi kanıtlar: bir test kütüphanesinin (`libansekai_netfault.so`, `LD_PRELOAD` ile yüklenir) yarattığı ağ arızaları doğru ele alınır. `dns` ve `links` programlarına ve kütüphaneye ihtiyaç duyar; yoksa bir mesajla atlanır.
Durumlar:
1. `ansekai_dns http://server.slow:PORT "any key"`: hiç çözümlenmeyen bir isim zaman aşımıyla bitmeli ve bir istemci iş parçacığını (thread) tutmamalıdır.
2. Ortam değişkeni `ANSEKAI_TEST_BLOCKED_PORTS=TCP_PORT,UDP_PORT`: tarayıcı listesi `["webtransport","websocket"]` olan yalnızca UDP modülleri `webtransport` bekler; `["websocket"]` olanlar `websocket` bekler.
3. Ortam değişkeni `ANSEKAI_TEST_UDP_FROM=127.0.0.2`: UDP paketleri oturum çağrısından farklı bir adresten gelir (Wi-Fi'dan ayrılan bir telefon gibi); SDK probe'unu geri gönderene kadar sunucu az şey gönderir; istemci yine de `udp` üzerinde bitirmelidir.

#### `test_native_tls()`
Neyi kanıtlar: SDK'nın TLS'i önce X25519MLKEM768'i (kuantum sonrası (post-quantum) hibrit anahtar değişimi) sunar, sunucuda yoksa X25519 kullanır, eski bir sunucuda TLS 1.2 kullanır; güvenilmeyen bir sertifika reddedilir; `insecure` kipi yalnızca bu makinedeki bir sunucu için çalışır; oturum biletleri (session ticket) oturumu sürdürür; Ansekai sunucusunun kendisi HTTPS'te ve QUIC'te hibriti konuşur.
`ansekai_tls_group` aracına ve `openssl` komutuna ihtiyaç duyar. İstemcinin hangi grupları istediğini gösteren `openssl s_server` için `PICKED_PORT`'u (`PORT + 60`) kullanır.
Adımlar:
- İç `group(*args)` aracı çalıştırır (zaman aşımı 30 sn) ve kırpılmış çıktısını döndürür.
- Üç `s_server` çalıştırması (`-tls1_3 -groups X25519MLKEM768`, `-groups X25519`, `-tls1_2`); sırasıyla `X25519MLKEM768`, `x25519`, `TLS 1.2` beklenir. Başarısız bir sunucu `finally` içinde öldürülür.
- Güvenilmeyen: test sunucusuna karşı sertifika `-` ile çıktı `FAILED certificate_error` ile başlamalıdır.
- Insecure: 192.0.2.1'e "bağlanmış" (hiçbir şey göndermeyen) bir UDP soketiyle bu makinenin dışa dönük adresini bulur; loopback adreslerini yok sayar. TLS 1.3 ve 1.2 sunucuları için `127.0.0.1`'e `insecure` çalışır; dışa dönük adrese ise `certificate_error` ile başarısız olmalıdır.
- Sürdürme (resumption): biletlerle ikinci bağlantı `X25519MLKEM768 resumed` verir; `-num_tickets 0` ile `X25519MLKEM768 full` verir.
- Gerçek sunucu: HTTPS `X25519MLKEM768` verir ve `twice` ile `... resumed` verir; `/api/webtransport?key=<game key>&module=data` adresine karşı `quic` kipi aynı sonucu verir.
`s_server` başlatıldıktan sonraki `time.sleep(0.6)` çağrısına dikkat: yavaş bir makine bunu yarışta geçebilir (race).

#### `test_native_files()`
Neyi kanıtlar: depolama modülü yalnızca bir WebSocket'e izin verse ve oyun Web SDK göndermese bile dosya (storage) baytları HTTP üzerinden gider; çeşitli yollar çalışır; dokümanlar native SDK'dan söz eder.
Akış: oyunun SDK listesini `["native"]` yapar (200), `["unreal"]` 400'dür ve `game_detail` `["native"]` gösterir. Depolama ayarlarını yapar (oyuncu yüklemeleri, en çok 10 MB dosya, özel (private) erişim, oyuncu başına 100 dosya). Depolama modülünü özel (exclusive) bir websocket'e ayarlar; HTTP üzerinden `POST /api/storage/list`, `wrong_connection` hatasıyla 403 olmalıdır. `live` planını verir. `(module mode, fileRoad, url, ca)` dörtlüsünün sekiz birleşimi üzerinde döner: http, TLS üzerinde http, websocket, TLS üzerinde websocket, webtransport, yolu `webtransport` olan http modülü (dosyalar için kendi oturumu), yolu `websocket` olan http, yolu `http` olan websocket. Her biri `ansekai_files url key email password ca folder mode` çalıştırır (zaman aşımı 180 sn). Son olarak `/api/docs/page?slug=native-sdk` sayfasının `ansekai_upload_file`, `X25519MLKEM768`, `ansekai_timeline_sample`, `ansekai_on_assigned` ve `path.part.etag` içerdiğini, giriş sayfasının da `(native-sdk)` bağlantısını verdiğini denetler.

#### `test_native_timeline()`
Neyi kanıtlar: C API'nin zaman çizelgesi (timeline) oda anlık görüntülerini harmanlar ve açıları kısa yoldan döndürür. Sunucu argümanı olmadan `ansekai_timeline` çalıştırır; stdout tam olarak `ok` olmalıdır.

#### `test_godot()`
Neyi kanıtlar: Godot eklentisi gerçek bir başsız (headless) Godot içinde uçtan uca çalışır. Ortam değişkeni `ANSEKAI_E2E_GODOT` ayarlı değilse, yoksa ya da `SDKs/godot/demo/addons/ansekai/bin` içindeki eklenti `bin` klasörü boşsa atlar (bir mesaj yazdırır); `ANSEKAI_E2E_REQUIRE_GODOT` ayarlıysa bunun yerine başarısız olur.
Akış: misafir kimlik doğrulaması, paylaşılan gerçek zamanlı yol `godot`, depolama yüklemeleri, yayımlanmış bir şablon `godot_room` (matchSize 1), metinli ve yapılandırmalı içerik (`shop.gems` int 120, `match.seconds` float 90.0), plan `live`, duvarlı bir dünya, onunla `godot_sync` şablonu, bir zemin üzerinde dinamik bir küre "ball" içeren bir dünya ve `godot_objects` şablonu, ve editör dışa aktarıcısı (exporter) için bir deploy anahtarı (kapsamlar read, write). Önce Godot `--import` çalıştırır (eklentiyi bulsun diye), sonra `--script res://test/e2e.gd -- BASE key godot_room gameId secret godot_sync godot_objects` (zaman aşımı 240 sn); stdout'ta bir `ok` satırı olmalı ve `SCRIPT ERROR` olmamalıdır.
Sonra Cube Party demosu: `cubes.luau` ve `cubes.kumi.json` dosyalarını okur (Kumi, Luau'ya derlenen görsel betik grafiğidir), `cubes` şablonunu oluşturur (16 tick, en çok 16 oyuncu, emptyClose 60). İç `party(*args)`, `res://test/party.gd` çalıştırır; zaman aşımında (120 sn) ya da hatada başarısız olur. `party("export", ...)`, arenayı `main.tscn` dosyasından dışa aktarır ve `world <uuid>` yazdırır; test o dünyayı şablona bağlar, yayımlar ve `party("play", BASE, game_key)` çalıştırır.
Tuzak: `text` değişkeni yeniden kullanılır. Deploy anahtarı cevabı `text` içinde kalır, çünkü cubes oluşturma çağrısı cevabını `made` içinde saklar; böylece sonraki `party("export", ...)` çağrısında `json.loads(text)["secret"]` hâlâ deploy anahtarı anlamına gelir. Aralarında `text` atama yapma.

#### `test_unity()`
Neyi kanıtlar: Unity paket çekirdeği (editör dışında `dotnet` ile derlenir) gerçek native kütüphaneye ve bu sunucuya karşı geçer. `dotnet` yoksa (ortam değişkeni `ANSEKAI_E2E_DOTNET` ya da PATH üzerinde), `SDKs/unity/Tests~/Core.Tests` projesi yoksa ya da `libansekai.so` yoksa atlar; `ANSEKAI_E2E_REQUIRE_UNITY` ayarlıysa bunun yerine başarısız olur.
Kurulum: plan `live`; SDK'ları `["web","unity","unity-webgl"]` olan oyun; misafir kimlik doğrulaması; paylaşılan gerçek zamanlı yol `unity`; `a + b` döndüren bir `ansekai.rpc('unity_sum', ...)` herkese açık RPC'si olan yayımlanmış bir eklenti `unity_sum`; depolama yüklemeleri (100 MB); bir bool yapılandırması da içeren içerik; `test_native_rooms` gibi altı oda şablonu: `unity_duel`, `unity_pair`, `unity_duel_tcp`, `unity_duel_udp`, `unity_duel_kem`, `unity_duel_wt`; arena dünyalı `unity_sync`; ball dünyalı `unity_objects`; bir deploy anahtarı. SDK kapılamasını (gating) sınamak için üç ek oyun: yalnızca `["web"]` olan (Unity kapalı), `[]` olan (her şey kapalı) ve yalnızca `["unity-webgl"]` olan (native Unity yolu reddedilir, tarayıcı yoluna izin verilir).
`dotnet test <project>` komutunu şu ortam değişkenleriyle çalıştırır: `ANSEKAI_LIB`, `ANSEKAI_URL`, `ANSEKAI_KEY`, `ANSEKAI_KEY_OFF`, `ANSEKAI_KEY_NONE`, `ANSEKAI_KEY_ONLY_WEBGL`, `ANSEKAI_SYNC_TEMPLATE`, `ANSEKAI_SYNC_OBJECTS_TEMPLATE`, `ANSEKAI_GAME_ID`, `ANSEKAI_DEPLOY_KEY`, `ANSEKAI_TLS_URL`, `ANSEKAI_TLS_CA`, `DOTNET_NOLOGO`, `DOTNET_CLI_TELEMETRY_OPTOUT` (zaman aşımı 600 sn). Çıkış 0 ise ve çıktıda `Failed:     0` ile `Skipped:     0` varsa geçer (boşluklar tam olarak böyle).

#### `test_native_siv()`
Neyi kanıtlar: SDK içindeki AES-GCM-SIV kodu başka bir gerçeklemeyle (Python `cryptography` kütüphanesinin `AESGCMSIV` sınıfı) uyuşur. `ansekai_siv` çalıştırır, stdin'e satırlar yazar: RFC 8452'nin ilk test vektörü, sonra 16 ve 32 anahtar boyutları ve 0 ile 69 arası artı 255, 1000, 1400 düz metin uzunlukları için rastgele vektörler (ek veri uzunluğu `length % 37`). Her satır hex olarak `key nonce aad plaintext expected` biçimindedir (boş için `-`). `cryptography` fonksiyonun içinde içe aktarılır; bu yüzden kütüphane eksikse atlamak yerine hata fırlatılır.

#### `test_native_reconnect(admin, path)`
Neyi kanıtlar: bir istemcinin gerçek zamanlı aboneliği, sunucunun oyunun her soketini kesmesinden sağ çıkar. Arka planda, `news` yolunu duyunca `ready` yazdıran `ansekai_live` çalıştırır. Test önce `news/today = before` yazar, sonra oyunu tutan hesabı askıya alır (`/api/admin/users/hold`, durum `suspended`, 1 gün), 7 sn uyur (bir hold her soketi birkaç saniye içinde keser), hold'u kaldırır (`active`), sonra `after` yazmaya devam eder (200 cevap verene kadar, en fazla 10 sn). İstemci 90 sn içinde 0 çıkışı ve "ok" ile bitmelidir. `finally`, süreç hâlâ çalışıyorsa onu öldürür. Çağıran: `Step(native, native.test_native_reconnect, needs="admin")`.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `LATENCY_DELAY_MS` | 100 | node portlarında yön başına sahte gecikme |
| `LATENCY_LOSS` | ayarsız | gecikmeye eklenen yüzde paket kaybı |
| `LATENCY_EXACT` | `"0"` olmadıkça açık | tam adım sayılarının eşleşmesi gerekip gerekmediği |
| `LATENCY_WORK` | `none` olmadıkça açık | her tick'in veriye ve önbelleğe (cache) dokunup dokunmadığı |
| `PLAYERS` (latency) | 15 | gecikme odasındaki oyuncular |
| `SECONDS` (latency) | 20 | ölçüm süresi (yarısı iki kez kullanılır) |
| `TICK_RATE` (latency) | 128 | şablon tick hızı |
| `LOAD_TICK` | 32 | yük odası tick hızı |
| `LOAD_INPUT_HZ` | 10 | bot başına saniyede hareket sayısı |
| `LOAD_SECONDS` | 15 | aşama başına ölçüm |
| `LOAD_STAGES` | `1x250,1x500,1x1000,4x500` | oda x oyuncu |
| `LOAD_PIN` | 1 | sunucuyu ve botları çekirdek yarılarına sabitle |
| `LOAD_PER_PROCESS` | 100 | Node süreci başına bot |
| `LOAD_WS` | ayarsız | `ws` paketini tutan klasör |
| `LOAD_FORMAT` | `binary` | botların oda mesaj biçimi |
| `joinAtOnce` (mjs) | 40 | bot katılımlarının grup boyutu |
| `TOKEN` (metrics) | `test-metrics-token-0123456789` | `/metrics` için bearer |
| `ANSEKAI_METRICS_MINUTE` | 1 | bir grafik dakikası bir saniye sürer |
| `ANSEKAI_E2E_NATIVE` | derleme klasörü | native C programlarının bulunduğu yer |
| `ANSEKAI_E2E_GODOT` | ayarsız | Godot ikilisinin yolu |
| `ANSEKAI_E2E_DOTNET` | PATH üzerindeki `dotnet` | dotnet ikilisi |
| `ANSEKAI_E2E_REQUIRE_GODOT` / `_UNITY` | ayarsız | atlamayı başarısızlığa çevirir (CI) |
| `ANSEKAI_TEST_UDP_LOSS` | sync testinde 0.25 | hata kütüphanesinin düşürdüğü UDP alımı oranı |
| `ANSEKAI_TEST_BLOCKED_PORTS` | TCP ve UDP portu | hata kütüphanesinin reddettiği portlar |
| `ANSEKAI_TEST_UDP_FROM` | 127.0.0.2 | UDP için sahte kaynak adres |
| `PICKED_PORT` | 4160 | `test_native_tls` içindeki `s_server` |
| `tc` portları | 4096 ile 4223 | yavaşlatılan portlar (maske `0xff80`) |

## Dikkat edilecek tuzaklar

- `delay()` için parolasız `sudo -n tc` ve bir Linux `lo` arayüzü gerekir. Başarısız olursa sessizce başarısız olur ve gecikme testi hiç yavaşlık ölçmez. `finally` içinde her zaman kapatılır; bir çalıştırma öldürülürse `sudo tc qdisc del dev lo root` komutunu elle çalıştır.
- Yavaş ağ yalnızca 4096 ile 4223 arası portları kapsar. PostgreSQL ve ScyllaDB önündeki vekiller (`DATABASE_PROXY_PORT`, `SCYLLA_PROXY_PORT`) bu aralıktadır ve kendi filtreleriyle hızlı kalır; test, odayı açmadan önce sunucuların yavaş yolda çabuk konuşmasını bekler. Test node'ları bu aralıkta dinlemelidir (bunu `harness.py` içindeki yardımcılar belirler; (belirsiz: burada okunmadı)). Gecikmeyi yalnızca node ve oda var olduktan sonra aç; yorum, açık bağlantılar varken açmanın TCP'yi saniyelerce durdurduğunu söyler.
- Gecikme ve yük testleri `named=True`'dur: varsayılan bir çalıştırmada çalışmazlar. Diğer dört gecikme testi varsayılan olarak çalışır.
- `Network` bilerek 0 ve 2 node indekslerini kullanır: node 1, `test_network` içinde kalıcı olarak silindi.
- Bir node katıldıktan hemen sonra oda açmak `region_unavailable` cevabı verebilir; testler 15 sn yeniden dener. Bu döngüyü kaldırma.
- `test_remote_hang` SIGSTOP gönderir; `Network.stop` önce SIGCONT gönderir ki donmuş bir node durdurulabilsin. Bu sırayı koru.
- Metrik testi `ANSEKAI_METRICS_MINUTE=1` değerine dayanır; `metrics.environment()` sunucu ortamına birleştirilmezse 15 sn ve 75 sn beklemeleri başarısız olur.
- Native testler C programları derlenmemişse sessizce atlanır; bu yüzden yeşil bir çalıştırma native SDK'nın çalıştığı anlamına gelmez. "skipped" satırlarına bak. Godot ve Unity yalnızca `REQUIRE` ortam değişkenleriyle başarısızlığa dönüşür.
- Bir native programın başarısı, çıkış kodunun 0 olması ve son çıktı kelimesinin `ok` olmasıdır. `ok` yazdırıp sonra çöken bir program çıkış koduyla başarısız olur.
- `load.py` yalnızca bir rapordur; tek doğrulaması oyuncuların katılmış olmasıdır. `/proc` okur, bu yüzden yalnızca Linux'ta çalışır. `server_pid()`, `build/ansekai` ile eşleşen en yeni süreci alır; bu yüzden sonradan başlatılan ikinci bir sunucu onu karıştırır.
- `load.py` içindeki botların hepsi tek bir IP'den gelir; bu yüzden test, oyun için `auth` modülü sınırlarını kaldırır.
- `load_room.mjs`, Web SDK'nın `SDKs/web/dist/index.js` konumunda derlenmiş olmasını gerektirir.
- `test_unity` başarısı, `Failed:     0` ve `Skipped:     0` metninin tam olarak görünmesine bağlıdır; dotnet çıktı biçimi değişirse bozulur.
- `test_native_siv`, `cryptography` kütüphanesini geç (lazy) içe aktarır: paket eksikse atlamaz, hata fırlatır.
- Testlerdeki e-posta adresleri tüm çalıştırma boyunca hesap başına benzersiz olmalıdır (örneğin `native.tls@example.com` ile `native.tls@example.org`); tekrar eden bir adres çakışır.

## Nasıl değiştirilir

1. **Yeni bir native SDK testi ekle.** `native.py` içinde `x = program("x")` ve `if not x: return` ile başlayan `test_native_x()` yaz. Hesabı ve oyunu `new_account` ve `native_game` ile kur, modülleri ya da kuralları `call(...)` ile ayarla, programı `subprocess.run([...], capture_output=True, text=True, timeout=...)` ile çalıştır ve `returncode == 0 and output.endswith("ok")` denetle. C programını native CMake derlemesine `ansekai_x` adıyla ekle, sonra `Step(native, native.test_native_x)` kaydını `__main__.py` içinde diğer native adımların yanına koy.
2. **Yeni bir bağlantı birleşimi ekle.** `test_native_links` içinde `ciphers` demetini genişlet ya da `runs` listesine `(mode, encryption, key exchange, expected mode)` olarak ekle. Başka bir şey gerekmez.
3. **Yeni bir node arıza senaryosu ekle.** `latency.py` içinde `Network(admin, path, "y@example.com", ["Europe"])` oluşturan, `network.open`, `network.player`, `network.join`, `network.steps`, `network.leases` ve `wait(...)` kullanan ve `finally` içinde `network.stop()` ile biten `test_remote_y(admin, path)` yaz. Bunu `__main__.py` içinde `needs="admin"` ile kaydet.
4. **Yük aşaması ekle ya da bir çalıştırmayı ayarla.** Kod gerekmez: `LOAD_STAGES="1x2000"` ayarla ve `tests/e2e build/ansekai load` çalıştır. Yeni bir sayı raporlamak için onu `load_room.mjs` içinde yazdırılan JSON'a ve `load.py` içindeki `rows.append({...})` sözlüğüne ekle.
5. **Teste bir metrik ekle.** Seri adını `test_metrics` içindeki beklenen adlar demetine ya da nokta anahtarını "her sayı" denetimindeki demete ekle.
