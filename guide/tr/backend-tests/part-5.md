# backend-tests — bölüm 5: gerçek zamanlı (realtime), odalar, Web SDK betikleri ve güvenlik uçtan uca testleri

## Bu bölüm nedir

Bu bölüm `Ansekai/backend/tests/e2e/` içindeki dokuz dosyayı kapsar. Bunlar uçtan uca (end-to-end, e2e) testlerdir. "Uçtan uca", testin sunucunun içindeki fonksiyonları çağırmaması demektir. Test, çalışan gerçek bir Ansekai sunucusuyla HTTP, WebSocket, TCP, UDP, QUIC ve WebTransport üzerinden, tıpkı gerçek bir oyun istemcisi ya da gerçek bir yönetici gibi konuşmaya başlar. Sunucu yanlış cevap verirse test başarısız olur.

Bilinmesi gereken bazı sözler. **Ansekai** oyun backend'idir (sunucu ürünü). **main**, hesapları ve paneli tutan merkezi sunucudur; **node** (düğüm), bir bölgede oda ve oyun trafiğini çalıştıran ek sunucudur. **Tsunagi**, sunucunun altındaki io_uring ağ motorudur. **Realtime** (ayrıca "Realtime Database"), `config/version` gibi yollarda küçük değerler saklayan ve değişiklikleri dinleyicilere iten bir modüldür. **Oda** (room), bir oyunun çalışan tek bir maçıdır; bir **şablondan** (template, Luau kodu ve ayarlar) üretilir ve bir tick hızıyla çalışır. **Luau**, oda ve eklenti kodunda kullanılan betik dilidir (Lua lehçesi). **Kumi**, Luau'ya derlenen görsel graf betikleme aracıdır. **Eklenti** (plugin), bir oyunun adıyla çağırabildiği (RPC) sunucu tarafı Luau kodudur. **Modül**, bir oyun backend'inin tek bir özelliğidir (auth, data, realtime, storage, rooms...). **Link**, HTTP veya WebSocket olmayan bir istemcinin TCP ya da UDP bağlantısıdır. **Sync** (AnsekaiSync), isteğe bağlı fizik nesnesi eşlemesidir: istemci bir nesne oluşturur ve hareket ettirir, oda bunu kabul eder ya da düzeltir. **Web SDK**, `SDKs/web` içindeki JavaScript istemci kitaplığıdır.

Dosyalar iki türdür. Python dosyaları (`realtime.py`, `rooms.py`, `admin_gate.py`, `security.py`) `test_*` adlı test fonksiyonlarını içerir. Çalıştırıcı `__main__.py` bunları `Step(...)` girdileri olarak listeler ve sırayla çalıştırır. `.mjs` dosyaları (`sdk_cubes.mjs`, `sdk_files.mjs`, `sdk_fps.mjs`, `sdk_room.mjs`, `sdk_sync.mjs`) derlenmiş Web SDK'yı (`SDKs/web/dist/index.js`) kullanan küçük Node betikleridir. Bir Python testi bunlardan birini `subprocess.run` ile başlatır, ona URL'yi ve oyun anahtarını verir, çıkış kodunu ve son çıktı satırını (`ok` ya da bir JSON) kontrol eder.

## Baştan sona nasıl çalışır

```
__main__.py  (list of Step(...))
   |
   +-- realtime.test_realtime       -> HTTP + raw WebSocket + TCP/UDP links
   +-- rooms.test_rooms             -> panel API, room sockets, TCP/UDP links, binary format
   |        |-- node sdk_room.mjs   (Web SDK in a room, prints JSON)
   +-- rooms.test_room_fairness
   +-- rooms.test_limit_races       -> many requests at once at a limit
   +-- rooms.test_lost_messages     -> moves, inputs and calls that get lost over UDP and TCP
   +-- rooms.test_webtransport      -> aioquic client (+ optional real Chromium)
   +-- rooms.test_fps_example  ---- node sdk_fps.mjs
   +-- rooms.test_cubes_example --- node sdk_cubes.mjs
   +-- sync.test_web_sync      ---- node sdk_sync.mjs      (called from sync.py)
   +-- storage.py (sdk part)   ---- node sdk_files.mjs     (called from storage.py)
   +-- security.test_*              -> second factor, rate limits, slow clients
```

Her Python testi aynı kalıbı izler. `new_account` ile hesaplar açar, `give_plan` ile plan verir, `create_game` ile oyun oluşturur, `game_detail` ile oyun anahtarını okur, sonra sunucuyu `call(method, path, body, cookie=..., extra=headers)` ile çağırır. `check(condition, "name")` bir başarıyı ya da başarısızlığı kaydeder. Yardımcılar (`harness.py`, `clients.py`, `wire.py`) yıldızlı içe aktarılır (`from harness import *`); bu yüzden `Socket`, `TcpLink`, `UdpLink`, `open_link`, `wire_*`, `BASE`, `SECURE_BASE`, `TLS_PORT` gibi adlar görünür bir import olmadan ortaya çıkar. Bunlar bu bölümün dışında tanımlıdır.

Her yerde iki kimlik görünür: **sahip** (owner; panel çerezi, `/api/game/...` ile konuşur) ve **oyuncu** (player; `X-Ansekai-Key` oyun anahtarı başlığı artı bir `Bearer` belirteci, `/api/realtime/...` ve `/api/rooms/...` ile konuşur).

## Dosyalar

### `Ansekai/backend/tests/e2e/realtime.py` — Realtime Database ve ittiği değişiklikler

Dosya bir docstring ve uzun bir import listesiyle başlar (çoğu burada kullanılmaz; `rooms.py` ile paylaşılır). Tek bir fonksiyonu vardır.

#### `test_realtime()`
Tüm Realtime modülünü tek uzun bir senaryoda kanıtlar. `__main__.py` içinden `Step(realtime, realtime.test_realtime)` olarak çağrılır. Argümanı ve dönüş değeri yoktur; başarısızlıklar `check` üzerinden geçer.

Hazırlık: iki hesap (`owner`, `stranger`), `live` planı, iki oyun (`Live Game`, `Other Live`), açılmış e-posta/parola girişi, bir kayıtlı oyuncu. İç yardımcılar: `live(path, body, who)` oyun anahtarıyla (ya da bir oyuncuyla) `POST /api/realtime/<path>` çağırır ve durumu ile ayrıştırılmış JSON'u döndürür; `panel(path, body, cookie)` sahip olarak `POST /api/game/realtime/<path>` çağırır; `rules(default, paths)` erişim kurallarını kaydeder.

Sırasıyla kanıtladıkları:
1. Yollar ve değerler. Yeni bir oyunun realtime ayarları boştur. Olmayan bir yol 404 verir. Bir yol eğik çizgiyle başlayamaz, boş parça (`a//b`) içeremez, boşluk içeremez, 256 karakterden uzun olamaz ve 16 parçadan derin olamaz (her biri 400). Yanlış anahtar 401 verir. Başkasının oyunu 404 verir.
2. Panel yazar, istemciler okur. Yazılan değer anahtarı olan herkesçe okunabilir; erişimi `public`'tir ve bir `version` taşır. Eski sürümle (999) ya da sürüm 0 ile yazmak 409 verir. 4096 karakterden büyük değer 413 verir. Bir dizgide sıfır karakteri 400 verir. Panel yolları da doğrular.
3. Listeleme. Önekli `list` kesindir: `events`, `events/...` ile eşleşir ama `events-old`, `eventsnew` veya `events.old` ile eşleşmez. Bir `limit` bir `next` imleci (cursor) verir; `after` sonraki sayfayı verir ve sonda `next` null olur.
4. Panel ağaç görünümü (`GET /api/game/realtime?id=`): ilk seviye adları, klasör girdilerinde bir `paths` sayısı ve null bir `node`, daha derin seviye `path=` ile. Başkasının oyunu 404 verir. Bir yolun aynı anda hem değeri hem çocukları olabilir; silmek yalnızca o tek yolu siler.
5. Klasör silme. 205 yol doldurulur. `delete-tree` bir klasörü parçalar halinde kaldırır: ilk çağrı `more: true`, ikincisi `more: false` döndürür. Komşu `folder-kept` dokunulmadan kalır. Başka bir sahip 404 alır.
6. Kurallar. İstemciler `public` yollara yazamaz (`read_only_path`). Bilinmeyen varsayılan erişim ya da kötü yollu bir kural 400 verir. `events: players`, `events/winter: server`, `rooms: shared` kurallarıyla: misafir yalnızca oyunculara açık yolda `not_signed_in` alır; bir kural altındaki her şeye ulaşır; en yakın kural kazanır; server yolları yokmuş gibi görünür (404) ve listelerden gizlenir; hiçbir şey göstermeyen bir sayfa, durduğu gizli yolun adını vermez.
7. Mühürlü imleçler (sealed cursors). Test SQL ile (`sql(DATABASE, ...)` üzerinden) 2500 gizli satır ekler ve bir liste sayfasının en fazla sınırlı sayıda yol okuduğunu (kod yorumu 2000 der), bir saniyeden kısa sürede cevap verdiğini ve `~` ile başlayan, gizli yol adını sızdırmayan bir imleç döndürdüğünü kontrol eder. Mühürlü imleç doğru devam eder, kendi önekine bağlıdır ve kurcalanmış bir imleç `invalid_cursor` verir. Satırlar sonra silinir.
8. Paylaşımlı yollar. Misafir `shared` yola yazamaz; oyuncu yazabilir ve silebilir; eski sürümle silmek 409 verir; iki kez silmek 404 verir; oyuncular `public` yolları silemez (403).
9. WebSocket. Yanlış anahtarlı soket 401, bilinmeyen modül 400 verir. Doğru olan yükseltilir (101) ve `Sec-WebSocket-Accept` özeti kontrol edilir. `realtime.get` soket üzerinden çalışır ve modülün yolu HTTP olduğu için `protocol: "http"` bildirir. `realtime.subscribe` mevcut girdileri ve bir revizyon (revision) döndürür. Değişiklikler olay olarak gelir (`realtime`, `path`, `value`, `deleted`, `revision`). Komşu bir yol (`configs`) sessizdir, bir çocuk gelir, bir silme `deleted: True` ile gelir. `realtime.unsubscribe` sonrası soket sessizdir. Bir üst ve bir alt abonelik yine tek olay verir. 30 abonelikte bir sonraki `too_many_subscriptions` verir.
10. Kurallar olaylara ulaşır. Bir misafir ve oturum açmış bir üye `events` yoluna abone olur; üye kuralların izin verdiğini görür, misafir hiçbir şey görmez. Bir değişikliği yalnızca üye duyar. Server yollarını kimse duymaz. Kötü belirteçli bir ping üyenin olaylarını durdurur.
11. `sync`. `since: revision` ile geri dönen bir istemci yalnızca kaçırdığı değişiklikleri alır, kurallarla süzülmüş olarak. Gelecekten bir revizyon `reset: True` verir; negatif olan 400 verir. 205 yazma daha sonra eski bir revizyon `reset: True` verir (çok fazla kaçırılmış).
12. Yalıtım. Başka bir oyunun soketi hiçbir şey duymaz.
13. Protokol kuralları. Kuralları bozan çerçeveler (maskesiz, ikili opcode, başlangıcı olmayan devam, 17000 baytlık aşırı büyük metin, opcode 3) bağlantıyı kapatır. Bir ping bir pong alır. Bir mesaj, arada bir ping ile parçalara bölünebilir. Kötü bir JSON kapanma değil 400 cevabı alır. Boru hattıyla gönderilen (pipelined) beş çağrı sırayla cevaplanır. 3000 karakterlik bir değer taşınır. Bir close çerçevesi bir close çerçevesi alır.
14. Soket üzerinde ve TLS üzerinden diğer modüller: `auth.me`, `data.set` ve realtime olayları bir TLS soketinde çalışır.
15. Modül modu. Modülü `websocket` yapmak HTTP cevaplarının `X-Ansekai-Protocol: websocket` taşımasını sağlar ve sokettaki cevaplar artık `protocol` taşımaz. `sdkAccess: False` yapmak modülü sessizleştirir ve çağrıları `sdk_disabled` ile reddeder, eski dinlemeyi bitirir ve yeni soketleri 403 ile reddeder. Tekrar açmak yeni soketleri geri getirir ama eski dinlemeleri getirmez.
16. TCP ve UDP. `("tcp", TcpLink, "reliable")` ve `("udp", UdpLink, "reliable_unordered")` için modül değiştirilir, `open_link` ile bir link açılır, subscribe çalışır, bir değişiklik push olarak gelir ve `realtime.ping` aynı revizyonu döndürür.
17. Soketini kapatan bir istemci dinlemelerini de beraberinde götürür; sonraki yazma başarısız olmaz.
18. Modül başına sınırlar. Realtime üzerinde `{scope: ip, windowSeconds: 60, maxRequests: 1, blockSeconds: 1}` kuralı önce 200 sonra 429 verir; `auth` modülünün kendi sınırı vardır (bir oyuncunun `GET /api/players/me` çağrısı yine çalışır). Bir duraklamadan sonra sınır temizlenir.

Bilinmesi gereken kenar durum: test, oyun veritabanına doğrudan SQL erişimine (`DATABASE`) ve tam sınır sayılarına (4096, 256, 16, 30, 200 değişiklik) dayanır. Sunucu bu sınırlardan birini değiştirirse bu test bilerek başarısız olur.

#### `test_realtime_and_data()`
Sekiz thread bir oyuncunun verisini ve sonra veritabanını yazan bir plugin çağırır, dördü istemci olarak veritabanına yazar, hepsi beş saniye boyunca tek bir oyunda. Her yazma çalışır ve PostgreSQL hiç deadlock saymaz.

### `Ansekai/backend/tests/e2e/rooms.py` — odalar, şablonlar, eşleştirme, gecikme telafisi, durum biçimleri, WebTransport

Aynı uzun import listesi. Beş test fonksiyonu.

#### `test_rooms()`
Bu bölümdeki en büyük test. `Step(rooms, rooms.test_rooms)` ile çağrılır. Birçok iç yardımcısı vardır. `player(email)` bir oyuncu kaydeder ve başlıkları ile kimliği döndürür. `panel(path, body, cookie, game)` `/api/game/rooms/<path>` çağırır. `make(name, source, **settings)` bir şablon oluşturur, yayımlar ve kimliğini döndürür. `listing()` panelin oda listesini okur. `read(path)` bir Realtime değerini istemci olarak okur. `wait_for(condition, what, seconds)` her 50 ms'de yoklar ve `check(False, ...)` ile başarısız olur. `join(who, room)` `/api/rooms/join` çağırır. `enter(who, room)` katılır ve tek kullanımlık biletle oda WebSocket'ini açar. `say(sock, kind, data)` çerçeveli bir JSON mesajı `{id, type, data}` gönderir ve aynı id'li cevabı bekler, olayları kenarda saklar. `event(sock, name)` adlandırılmış bir olayı en fazla 5 sn bekler. `client(path, body, who)` `/api/rooms/<path>` çağırır.

Bölüm bölüm kanıtladıkları:
- Şablonlar. Başkasının oyunu 404 verir; kötü ad 400; ikinin kuvveti olmayan tick hızı (10) 400; maxPlayers 1001 400; lifetime 5 400 (bir oda en az on saniye yaşar); yinelenen ad 409; taslağı açmak `template_not_published` verir; olmayan şablonu açmak 404 verir. Yayımlama kodu denetler: bilinmeyen bir olayı dinleyen şablon, "join, leave, message and cheat" geçen bir mesajla reddedilir; iki `join` işleyicisi "twice" içeren bir mesaj verir; tick'i olmayan şablon sorun değildir. Kaydedilen şablon `tickRate`, `emptyClose` ve tek bir canlı sürümü korur. Silme çalışır.
- Plan hızları. `solo` planında `tickRate: 16` `tick_rate_over_plan` verir ve 8 çalışır.
- Bir oda kod çalıştırır. `arena` şablonu (tickRate 32, maxPlayers 2) `ansekai.start`, `ansekai.tick`, `ansekai.on("join"/"message"/"leave")`, `ansekai.stop`, `ansekai.room.broadcast/send/kick/close/players` ve `ansekai.realtime.set` kullanır. Panelden açmak 201 verir; oda kendi id'si ve verisiyle `room/opened` yazar, 3 sn içinde en az 16 kez tick atar; panel listesi bölgeyi, tick hızını ve plan sınırlarını gösterir (`maxTickRate` 128, `maxRooms` 1000, hızlar 1..128).
- Katılma. Olmayan oda 404; oyuncu yok 401; biletsiz soket 401. `hello`dan önceki ilk mesaj 409 verir; `hello` oyuncu listesini döndürür. Metin olmayan mesaj türleri (5, nesne, liste, null, true) `{status 404, unknown_type}` verir ve sunucu ayakta kalır. Oda oyuncuyu bir broadcast ile karşılar. Bir bilet bir kez çalışır. İkinci oyuncu katılır; üçüncü `room_full` alır. Bir mesaj 202 döndürür; oda tek bir oyuncuya cevap verir; 13000 karakterlik mesaj 400 verir.
- Metrikler. Oyun grafikleri her iki yönde `roomSent` ve `roomReceived` baytlarını sayar.
- `rooms/current`: panelden açılan bir oda kimseye verilmez. Bir kick `room.kicked` gönderir, soketi kapatır ve oda `leave` duyar. Odayı bitiren kod, `code` nedeni ve sonuçla `room.closed` verir; soketler kapanır; stop işleyicisi çalışır; oda açık listesinden çıkar; son liste `closeReason` saklar.
- Kod oda açar. `matcher` eklentisi `ansekai.rooms.create`, `ansekai.rooms.add`, `ansekai.rooms.list` kullanır. Bir arkadaş odayı `rooms/current` ile bulur; `closesIn` 25 ile 30 arasındadır. Davetli olmayan oyuncu `not_invited` alır. Kodda olmayan bir şablondan oluşturmak `template_not_found` içeren bir hata verir.
- Boşlukla, panelle ve zamanla bitiş. Tek başına çıkan oyuncu odayı `empty` nedeniyle kapatır. Panel `close` `panel` nedeni verir; yalnızca sahip kapatabilir (diğerleri 404). `lifetime: 10` olan oda `lifetime` nedeniyle biter; lifetime 5 `invalid_lifetime` verir.
- Bağlantı ayarları. Bilinmeyen mod `invalid_mode`; bilinmeyen şifreleme `invalid_encryption` verir. Kaydedilen TCP şablonu varsayılanları `{mode tcp, delivery reliable, encryption chacha20_poly1305, keyExchange tls}` alır. `over_tcp` ve `over_udp` için: katılma nasıl bağlanılacağını söyler; düz HTTP üzerinden `/api/rooms/link` 403 verir (TLS gerekir), `SECURE_BASE` üzerinden şablonun seçtiği şifreyle 201 verir (UDP için `aes_256_gcm`); link bileti bir kez çalışır; önce-hello kuralı (409); mesajlar çalışır; oda link üzerinden bitebilir (`room.closed`, neden `code`). Bir tarayıcı aynı odaya yine WebSocket ile katılabilir. Link isteyen bir WebSocket odası `room_wants_websocket` verir.
- Eşleştirme (matching). `duel` şablonu (matchSize 2, matchWait 1). Olmayan şablon 404; `Mars` bölgesi `region_not_allowed` verir. Bir oyuncu bekler (`waiting: True`, varsayılan bölge); `cancel` bunu durdurur; iki oyuncu bir oda alır (url boş = bu sunucu); davetli olmayan üçüncü oyuncu `not_invited` alır; tek başına kalan oyuncu beklemeden sonra kendi odasını alır.
- Oyuncuların oda açması. `create`, şablonda `playersOpen: True` olana kadar `players_cant_open` verir; bölge denetlenir; oluşturulan oda başkaları için `list` içinde görünür; eşleşen oyuncular için olan odalar listelenmez; `Mars` bölgesine göre liste boştur.
- Bölgeler. Panel `regions`: başlangıçta hiçbiri seçili değil, aktif = ana bölge, en fazla 10; bilinmeyen bölge `unknown_region` verir; ana bölgeyi seçmek çalışır; `Mars`ta açmak reddedilir.
- Hızlı oda ve gecikme telafisi. `range` şablonu (128 Hz) her tick'te `ansekai.history.record` ile isabet şekillerini kaydeder ve atış mesajlarını `history.raycast`, `history.at`, `history.overlap`, `history.newest/oldest`, `room.ping`, `room.time` kullanarak cevaplar. Kanıtlar: bir ping olayı oda saatini taşır ve rtt başta None'dır; gönderilmemiş bir ping'e gelen pong yok sayılır; sonraki ping'in bir rtt'si vardır; oda bir saniyede kendi thread'inde 110 ile 140 tick tutar; 0.3 sn geriye yapılan atış hedefin bulunduğu yere isabet eder (`body`, mesafe yaklaşık 9.6); `head` ayrı bir parçadır; yüksek bir atış `wall`a isabet eder; şimdiki bir atış şimdiye isabet eder; bir oyuncu pingin izin verdiğinden daha geriye bakamaz (`held` isabeti `wall`dur, geri sarma 0.4'ün altında).
- 2D oda. `arcade` şablonu `history.raycast2d`, `overlap2d` ile daireler ve dikdörtgenler kullanır: z yok sayılır, boyutu olmayan dikdörtgen "rect side needs a size" içeren bir hata metni verir.
- Düşmanca durum (hostile state). `hostile` şablonu devasa paylaşımlı tablolar (`doubled`, `same`, `send`) ve derin tablolar dener. Çok büyük değerler bir saniye içinde "KB at most" veya "too big" gibi metinlerle reddedilir. 32 derinlikteki tablolar sorun değildir.
- Durum iletimi. `board` şablonu katılınca durum kurar ve mesajlarla değiştirir. JSON oyuncu: ilk `room.state` olayı tüm anahtarlarla `full`dür; sonraki yalnızca değişeni içerir ve daha büyük bir `seq` taşır. İkili (binary) oyuncu: `wire_*` yardımcılarıyla kurulan çerçeveli opcode-2 paketlerini kullanır (`0x81` çağrı, `0x91` cevap, `0x82` girdi, `0x83` ack, `0x84` pong, `0x92` olay, `0x93` durum, `0x94` ping). Yerel yardımcılar `packet`, `call_binary`, `next_binary`, `read_state` (anahtar numaralarını adlara eşleyen bir `names` tablosu tutar). Kanıtlar: tam durum anahtar adlarıyla gelir; sonraki durumlar yalnızca numarayla gelir; bir vektör iki yönde de taşınır; ikili ping saati taşır ve bir pong rtt verir.
- Bir odada Web SDK. `node` ve `SDKs/web/dist/index.js` varsa `sdk_room.mjs` üç kez çalışır (WebSocket üzerinde binary ve json; `NODE_TLS_REJECT_UNAUTHORIZED=0` ile bir TCP şablonu `board_tcp` üzerinde binary). Aksi halde "skipped" yazdırır.
- Son: `arena` şablonunun logları vardır; kullanım hâlâ okunur.

#### `test_room_fairness()`
Odalarını dolduran bir oyunun başka bir oyunun odalarını durdurmadığını kanıtlar. İç yardımcılar `game(email, name, plan)`, `make(owner, game_id, name, source, **settings)`, `open_room(owner, game_id, template)`, `ticks()`. Ücretsiz bir oyun dört `hog` odası açar (her mesaj `os.clock` ile 18 ms meşgul bekler) ve her birine aynı anda 1000 mesaj gönderilir. Başka bir oyunun `calm` odası (16 Hz, `calm/ticks` yazar) 3 saniyede yine de en az 30 tick eklemelidir. Sonra hog'lar kapatılır ve aynı oyun, her tick'i 40 ms çalışan saniyede 8 tick'lik beş `slow` odası açar; birlikte planlarının saniyedeki 500 ms'sini aşarlar: `calm` 30 tick'ini korur, yavaş oyunun logu "more time than the plan" der ve odaları açık kalır. Her tick'leri ayrıca UTF-8 olmayan bir durum anahtarı (`"\xff"`) koymayı dener ve reddedildiğini görür. `Step(rooms, rooms.test_room_fairness)` olarak çağrılır.

#### `test_limit_races()`
Çok istek aynı anda geldiğinde limitlerin tuttuğunu kanıtlar, çünkü saymak ve eklemek tek adımdır (`db::line_up`, odalar için `take_place`). Bir Solo oyununa aynı anda 24 oda açma isteği gelir: beşi 201'dir ve beş oda açıktır. Sonra SQL ile yazılan satırlar oyunu bir limite yaklaştırır ve aynı anda 16 istek gelir: 16 şablon, plugin ve loop'tan üçü 50'nin altına sığar, 30 deploy anahtarından da yirmisi. İç `at_once(count, path, body_of)` bir thread havuzundan post eder ve durumları döndürür.

#### `test_join_at_once()`
İki oyuncu eşleşir ve odalarını kaydeden bağlantı bir kez yavaş okur (bir trigger, bir view ve `search_path`, yalnızca o bağlantı için); böylece oda kaydından 0,7 saniye sonra başlar. Bu arada katılan bir oyuncu bekler ve bilet alır, bir tahmin hemen cevaplanır ve odayı kapatmak zaman almaz: başlatması bitince kapanır.

#### `class RawLink`
UDP ya da TCP üzerinde, paketlerini testin kaybedebildiği bir oyuncu: bir mesajın numarasını kendisi söyler, istediği zaman gönderir (`send`, `number`), her cevabı ve olayı saklar (`hear`) ve bir SDK gibi sorar, UDP üzerinde aynı mesajı 250 ms'de bir yeniden (`ask`). Odanın ping'lerine cevap verir.

#### `test_lost_messages()`
Bir oyuncu UDP ve TCP üzerinden iki biçimde de yüz girdi gönderir, üçü hiç yola çıkmaz: diğer 97'si odaya ulaşır. Sıraları da bozulmaz. Kaybolan bir girdinin arkasındaki çağrı iki saniye içinde cevaplanır, sırayla gönderilen girdilerle çağrılar sırayla ulaşır ve 11 saniye sonra oyuncu hâlâ odadadır. Oyuncu yeniden katıldıktan sonra gelen, eski bağlantıya ait bir ayrılma yenisinden hiçbir şey almaz. UDP üzerinde ilk paketi kaybolan iki çağrı sırasını korur, artık kimsenin beklemediği bir çağrı kaç kez gelirse gelsin bir kez çalışır iki kez gelen bir girdi bir kez sayılır ve daha yenisinden sonra gelen bir girdi artık çalışmaz. UDP üzerindeki bir modül katıdır: bir yazma, önündeki gelene kadar bekler. En sonda tek bir TCP bağlantısında aynı anda 200 çağrının her biri bir cevap alır, yapılmış ya da `busy`; aynı anda yavaş bir şey isteyen doksan bağlantının, tek bir adresin sıradaki yerinden fazlasının, hepsi sonraki paketiyle devam eder. Düzeltmeden önce 97'nin 10'u ulaşıyordu.

#### `test_fps_example()`
FPS örneğini `SDKs/web/examples/fps` içinden yükler (`arena.luau`, `arena.kumi.json`, `profile.luau`, `profile.kumi.json`), arena'yı bir oda şablonu olarak yayımlar (tick 32, en fazla 12 oyuncu, `playersOpen`) ve profile'ı bir eklenti olarak yayımlar, Player Data kurallarını ayarlar (`kills`, `deaths`, `wins` birer `server` anahtarıdır), `kumi` dokümantasyon sayfasında "(lag-compensation)" ve "Get damage" geçtiğini kontrol eder, sonra `sdk_fps.mjs`'i 120 sn zaman aşımıyla çalıştırır. Çıkış kodu 0 ve son satır `ok` ise geçer. node ya da derlenmiş SDK yoksa bir mesaj yazdırılarak atlanır.

#### `test_cubes_example()`
Godot demo odası Cube Party için aynı fikir (`SDKs/godot/demo/cubes.luau` ve `cubes.kumi.json`): tick 16, en fazla 16, `emptyClose` 60, `playersOpen` olan bir şablon. `sdk_cubes.mjs`'i çalıştırır. node ya da derleme yoksa atlanır.

#### `test_webtransport()`
Odaları ve modülleri WebTransport (bir tarayıcıda QUIC/HTTP3) üzerinden `aioquic` Python kitaplığıyla test eder; kurulu değilse atlanır. `connection.mode = "webtransport"` olan `browser` şablonu. Katılma cevabı `webtransport.port == TLS_PORT` ve bir tarayıcının sabitleyebileceği (pin) 64 hex'lik bir `certificateHash` bildirmelidir. Yerel bir `Client(QuicConnectionProtocol)` sınıfı bir `H3Connection`, durum ve kapanma için future'lar, akış paketleri ve datagram'lar için kuyruklar tutar. Metotları: `quic_event_received` (H3'ü besler, başlıkları toplar, akış baytlarını QUIC varint uzunluğuna göre `packets` içine böler, datagram'ları kuyruğa alır), `open_session(ticket)` (`/api/rooms/webtransport?ticket=` adresine genişletilmiş bir CONNECT gönderir), `send_stream(packet)` (tek bir akışta uzunluk önekli), `send_datagram(packet)`.
`play()` içinde: kötü bir bilet 401 verir; iyi bir bilet 200; akışta `hello`, oyuncu listesiyle bir `0x91` cevabı verir; durum bir datagram olarak gelir (`0x93`, full); bir datagram girdisi (`0x82`) hp'yi 90'a değiştirir ve ack gönderilmediği için anahtar adı tekrarlanır; bir ack'ten (`0x83`) sonra sonraki durum yalnızca anahtar numarasını kullanır (`names` boş); bir ping datagram'ı (`0x94`) ve pong (`0x84`) bir rtt verir; istemci CONNECT'ini bitirip bağlantıyı tutar, bir an sonra odada oyuncu kalmaz ve aynı bağlantıdaki başka bir oturum yeniden hello der; odayı panelden kapatmak akışta `room.closed` gönderir ve bağlantıyı bitirir. Sonra WebTransport üzerinden modüller: `/api/webtransport?key=&module=realtime` yanlış anahtar için 401, doğru için 200 verir; iki `realtime.get` çağrısı sırayla, `path_not_found` ile ve `protocol` alanı olmadan döner. Modül önce `POST /api/game/module` ile `webtransport` yapılır. Sonunda `ANSEKAI_E2E_CHROMIUM` ayarlıysa ve node varsa, `webtransport_browser.cjs` (bu bölümün dışında bir dosya) Web SDK ile gerçek bir Chromium çalıştırır ve JSON'u kontrol edilir (`protocol` webtransport, hp 100 sonra 90, ping ve saat makul, modüller webtransport üzerinde ve `node` None).

### `Ansekai/backend/tests/e2e/sdk_cubes.mjs` — iki Web SDK oyuncusu Cube Party oynar

`rooms.test_cubes_example` tarafından `node sdk_cubes.mjs <url> <game key>` olarak çalıştırılır. Derlenmiş SDK'dan `createClient`, `memoryStorage`, `Vector3`'ü ve Node'dan `assert`'i içe aktarır.

#### `sleep(ms)`
`ms` sonra çözülen bir Promise.

#### `until(test, what, ms = 8000)`
`test()` fonksiyonunu her 20 ms'de yoklar; `ms` sonra `assert.fail("waited for ...")` ile başarısız olur. Her asenkron beklenti için kullanılır.

#### `player(name)`
Bellek depolamalı bir istemci oluşturur, misafir olarak oturum açar (`ansekai.auth.guest()`), `{ansekai, id, name, heard}` döndürür.

Ana betik: Red ve Blue oluşturulur; Red bir `cubes` odası oluşturur; ikisi de katılır, `message` olaylarını dinler ve `hello` gönderir. İkisi de Red adıyla `players/<red id>` yolunu görene ve `gems/1` var olana kadar beklerler. Red senkronize bir küp oluşturur (`syncSpawn`, prefab, bir kutu şekli ve `maxSpeed 11` ile) ve onu ilk mücevhere doğru her 25 ms'de yaklaşık 0.15 m'lik adımlarla yürütür (`syncMove`), sonra Blue bir `pick` mesajı duyana kadar en fazla 20 kare konumunu göndermeye devam eder. Kontroller: Blue, Red'in mücevheri aldığını duyar; Red'in skoru en az 1'dir; mücevher yer değiştirmiştir (ya da daha fazla pick gelmiştir); Blue'nun skoru, Blue'nun `by` olduğu `pick` mesajlarının sayısına eşittir. Sonra ikisi ayrılır ve kapanır, ve `ok` yazdırır. Neden: odanın senkronize bir nesnenin konumunu okuduğunu, skor tuttuğunu ve mücevheri taşıdığını kanıtlar.

### `Ansekai/backend/tests/e2e/sdk_files.mjs` — depolama yolunda Web SDK dosya aktarımı

`storage.py` içinden `node sdk_files.mjs <url> <game key> <email> <protocol of storage>` olarak çalıştırılır (sonuncusunun varsayılanı `websocket`'tir). Her HTTP yolunu `overHttp` içine kaydetmek için `fetch`'i sarar, bir oyuncu kaydeder ve:
- Küçük bir dosya yükler; ilk yüklemenin HTTP üzerinden gittiğini doğrular (`/api/storage/upload`), sonra `ansekai.protocolOf("storage")` şeride (lane) eşit olana kadar 50 ms'lik en fazla 50 kez bekler (HTTP cevabı dosyaların yolunu adlandırır).
- Kaydı temizler, bir klasörle 3 MB + 7 rastgele bayt yükler, boyutu ve klasörü kontrol eder, indirir ve baytları karşılaştırır, bir aralık (range; offset 5, uzunluk 4) indirir ve karşılaştırır.
- `storage.replace` id'yi korur ve `storage.text` yeni metni okur.
- Bilinmeyen bir id'yi indirmek `file_not_found` / 404 ile reddedilir. 9.000.000 bayt yüklemek `file_too_large` / 413 ile reddedilir (plan sınırı; tam sınır burada değil, depolama ayarlarında yaşar).
- `AbortController` ile iptal edilen bir yükleme `code: "aborted"` ile reddedilir.
- HTTP üzerinden hiç bayt gitmemiştir: kayıtta `/api/storage/upload` ya da `/api/storage/file` yoktur.
- Oyuncunun listesinde `level.bin` vardır, `stopped.bin` yoktur.
Kapanır ve `ok` yazdırır.

### `Ansekai/backend/tests/e2e/sdk_fps.mjs` — iki oyuncu FPS örneğini oynar

`rooms.test_fps_example` tarafından çalıştırılır. Sabitler: `eye = 1.6`. Yardımcılar: `sleep`; `player(name)` (misafir istemci); `stateOf(room, id)` (oda durumundan `players/<id>` okur); `until(test, what, ms = 5000)`; `walk(bot, x, z)` (her 30 ms'de 0.2 m'lik `move` girdileri gönderir, odanın izin verdiği 8 m/s'nin altında, sonra durum eşleşene kadar bekler); `shoot(bot, target)` (`at: room.renderTime()` ile ve hedefin gözüne doğru bir yönle bir `shoot` girdisi gönderir).
Senaryo: Ash (atıcı) ve Rook (hedef), Ash'in yaptığı bir `arena` odasına katılır. Sırasıyla kontroller: ikisi de adlarıyla durumdadır, hp 100; bir "haritanın karşısına zıpla" girdisi yok sayılır; ikisi de -14'teki siperin arkasına yürür, bir atış siperde biter (`to.z` 11.5 ile 12.5 arasında) ve kimse yaralanmaz; ikisi de x=-26'daki açık tarafa yürür, bir atış `head: true` ile öldürür (`kill` mesajında `by`, `victim`, `head` vardır), atıcı bir `hit` duyar, skor `kills === 1`, kurban `deaths === 1`; ölen yeniden doğar ve hp 100 olur; `profile` eklentisi atıcı için `{kills:1, deaths:0, wins:0}` ve hedef için `{kills:0, deaths:1, wins:0}` döndürür; hedefin `kills` değerini kendisinin yazması `read_only_key` ile reddedilir. `ok` yazdırır.

### `Ansekai/backend/tests/e2e/sdk_room.mjs` — bir odanın içinde Web SDK, gördüğünü yazdırır

`rooms.test_rooms` tarafından `node sdk_room.mjs <url> <game key> <email> <room> <format>` olarak çalıştırılır; burada format `binary` ya da `json`'dır. Bir assert betiği değildir: tek bir JSON satırı yazdırır ve Python kontrol eder.

#### `until(check, what)`
Her 10 ms'de yoklayan ve 5 sn sonra `no <what>` ile reddeden bir promise döndürür.

Akış: oturum aç, formatla odaya katıl, `players/<id>` durumunu bekle, `{kind: hit, damage: 10}` girdisini gönder, hp 90'ı bekle, bir Vector3 (binary) ya da düz bir nesneyle (json) `echo` gönder, echo mesajını bekle, `room.ping`'i bekle. `{format, protocol, first, hit, echo, round, ping, clock}` yazdırır; burada clock `room.serverTime() - Date.now()/1000`'dir. Ayrılır ve `process.exit(0)` ile çıkar.

### `Ansekai/backend/tests/e2e/sdk_sync.mjs` — Web SDK'nın senkronize nesneleri

`sync.test_web_sync` (`sync.py` içinde) tarafından `node sdk_sync.mjs <url> <game key> <email a> <email b> <room with a wall> <room with a ball>` olarak çalıştırılır. Duvarın yakın yüzü x 4.5'tedir; anahtarı `ball` olan bir dünya topu x 0'dadır. Başarısız adımla birlikte hata fırlatır ya da `ok` yazdırır.

Yerel yardımcılar: `pause(ms)`; `until(check, what, ms = 8000)`; `walk(to, speed, ms)` (kahramanı x boyunca saniyede yaklaşık 30 adımla `syncMove` kullanarak taşır; bir düzeltme geldiğinde durur ve düzeltilmiş konumu alır).
Birinci bölüm (duvar): Alice ve Bob duvar odasına katılır. Alice bir `Hero` oluşturur (veri adı Alice, `maxSpeed 6`). Bob prefab ve veriyle `syncSpawned` duymalıdır. 4.5 m/s ile x=4'e adil bir yürüyüş, Bob için `syncSample(hero, renderTime(0))` ile 0.05 içinde ve düzeltme olmadan çizilir. Sonra Alice 6 m/s ile 7'ye doğru yürür: duvar kahramanı geri koymalıdır, `syncCorrected` gelir ve x'i 4.5'in altındadır. `syncDespawn`, Bob'a `syncDespawned` duyurur; yok edilmiş bir kahramanı hareket ettirmek falsy döndürür.
İkinci bölüm (top): Alice top odasına katılır; top `authority === "server"` ile gelir. Alice x=-3'te bir koşucu oluşturur ve topa doğru koşar: bir `syncAuthority` olayı topu Alice'e verir (`owner === me.id`) ve `syncMove(ball, ...)` artık çalışır. 400 ms boyunca elde tutulan top onun için yok edilmemelidir. Uzaklaştığında ikinci bir authority olayı `owner === null` taşır ve topu hareket ettirmek başarısız olur (server onu geri almıştır). Ayrılır ve `ok` yazdırır.

### `Ansekai/backend/tests/e2e/admin_gate.py` — admin tarafının kapısı

Testlerin ortak sunucusu `ANSEKAI_ADMIN_SECOND_STEP=false` ile çalışır; bu yüzden her test, her şeyi soran kendi sunucusunu başlatır (`gated_server`), kurar ve ikinci adımı açar. `Admin` bir oturum tutar ve adımları panel gibi geçer: `unlock`, `ask` (bir bilet ve postasının kodu), `do` (sonuna kadar), `sign_in` (başka bir oturum). Uygulamanın bir kodu yarım dakikada bir kez çalışır, bu yüzden `app()` `totp_last_step`'i geri alır; `forget_mails`, `admin_confirms`'i boşaltır, on dakikada beş posta bir teste azdır.

- `test_admin_unlock`: kapalı tarafın ne söylediği, üçünden her birinin eksik ya da yanlış olması, bir girişten sonraki on dakika, geçen sekiz saat, kilitleme, başka bir oturum, Google, arada yeni bir e-posta ve yeni bir parola, çıkış.
- `test_admin_confirm`: kritik bir iş kodsuz, yanlış, kullanılmış, süresi dolmuş kodla, başka bir değişikliğin, oturumun ya da adminin koduyla, aynı anda sekiz, yapıldıktan sonra aynı istek bir kez daha, altı deneme, altı posta, postadan sonra başka bir adminin değiştirdiği bir ayar, her adminin duyduğu.
- `test_admin_guesses`: on yanlış, her admine giden posta ve girişin açık kalması. Sonra giriş kapatılır: unutulan bir parola her adrese aynı cevabı verir, postayı yalnız admin alır ve yeni parola eski oturumunu bitirir.
- `test_admin_lost_things`: e-postası olmayan bir admin, `ansekai --admin-code` ve kayıp bir telefon.
- `test_admin_table`: `kTable`'ı `critical.cpp`'den okur. `walk_bodies` her kritik route için bir gövde tutar; gövdesi olmayan bir route testi düşürür. Her biri kodunu bekler ve iki dilde de şeyinin adını söyler.
- `test_every_mail`: iki dilde her tür posta.

### `Ansekai/backend/tests/e2e/security.py` — ikinci faktör, hız sınırları ve yavaş istemci savunmaları

Yalnızca `harness`'ı içe aktarır. `__main__.py` içinde gösterilen sırayla çağrılır. `needs="admin"` olan testler argüman olarak admin çerezini ve gizli admin yolunu alır (`admin`, `path`); `_admin, _path` olanlar bunları yok sayar.

#### `totp(secret, step=None)`
Yerel yardımcı, test değil. 6 haneli bir kimlik doğrulayıcı kodu üretir: sırrı base32 çöz, 30 saniyelik zaman adımının HMAC-SHA1'i, dinamik kırpma, 1.000.000'a göre mod. İkinci faktör testlerinde, testin kimlik doğrulayıcı uygulaması gibi davranması için kullanılır.

#### `test_second_factor(admin, path)`
Yöneticinin ikinci adımını (TOTP artı kurtarma kodları) kanıtlar. İç `admin_call(route, body)` `/api/admin/second-factor<route>` adresini `X-Ansekai-Admin: <path>` başlığıyla çağırır. Kontroller: başta kapalı (`enabled False, recoveryLeft 0`); admin başlığı olmadan rota 404 verir; `/start` parola ister (`password_required`), yanlış olan `wrong_password` verir; doğru olan 32 karakterlik bir sır ve bir `otpauth://totp/` bağlantısı döndürür; `/confirm` üzerinde yanlış bir ilk kod 401 verir ve hiçbir şeyi değiştirmez; doğru bir kod onu açar, 10 kurtarma kodu döndürür, `root` kullanıcısının `users.totp_secret` değerini veritabanında kilitli bırakır (`enc1:` ile başlar), bu oturumu tutar ve diğer tüm admin oturumlarını kapatır (`/api/auth/me` 401); ikinci bir `/start` 409 verir. Bundan sonra parola ile giriş bir `secondFactor.ticket` döndürür ve oturum çerezi vermez. Aynı TOTP kodu iki kez kullanılamaz (401), bir kurtarma kodu (dörtlü dört grupta 16 karakter, herhangi bir harf büyüklüğüyle) girişi tamamlar, kullanılmış bir bilet yok olur (410), bir kurtarma kodu bir kez çalışır, bir bilet beş denemeye izin verir sonra 410, kurtarma sayısı 9'a düşer, `/recovery` yeni bir takım üretir (eskiler çalışmaz olur). Dört bilet üzerinde aynı anda yirmi yanlış kod on 401 ve on 429 alır; bundan sonra cihaz çerezi olmayan bir tarayıcının doğru kodu bile 429'dur, daha önce giriş yapmış tarayıcı ise onunla girer. `/disable` bir kod ister (yanlış olan 401 verir; bir kurtarma kodu çalışır) ve sonra yalnızca parolayla giriş yeniden çalışır, böylece sonraki testler etkilenmez.

#### `test_secrets_locked()`
Veritabanının ağ sırlarını yalnızca kilitli tuttuğunu kanıtlar. `site_settings` içindeki `network_secret`, `gossip_key`, `ticket_private` ve `member_private` kolonlarının her biri için değeri `sql_count` ile okur ve `enc1:` ile başladığını ve 40 harften uzun olduğunu kontrol eder. Sonra `network_members` içindeki boş olmayan her `secret` (main'in node'ları için tuttuğu sırlar) `enc1:` ile başlamalıdır. Gerisini diğer takımlar kanıtlar: sunucu kilitli değerleri hâlâ okur (bir node anahtarla katılabilir, bir bilet hâlâ doğrulanır). `__main__.py` içinde `Step(security, security.test_secrets_locked)` olarak listelenir. Runner sunucuya `ANSEKAI_SECRET_KEY_FILE` verir (geçici klasörde bir dosya), böylece bir anahtar vardır.

#### `test_account_steps()`
Bir kimlik doğrulayıcı sırrı olan normal bir hesap için (`users.totp_secret` üzerinde doğrudan `main_sql` ile ayarlanmış): `/api/auth/forgot` ve `/api/auth/reset` ile parola sıfırlama bir ikinci faktör bileti döndürür ve oturum vermez; TOTP kodu onu tamamlar. Hesap e-postasını değiştirmek parola ister (`password_required`, `wrong_password`), doğru olan 202 verir ve bir kod gönderir, kod e-postayı taşır ve eski adres yeni adresi belirten bir `email_changed` postası alır. `code_mails`, `new_code`, `mail_to`, `mail_text` yardımcıları harness'tan gelir.

#### `test_email_move_ends_sessions()`
Hesabın ikinci bir oturumu e-posta taşındıktan sonra çalışmayı bırakmalıdır (401), taşımayı yapan oturum ise devam eder.

#### `test_hash_fairness(_admin, _path)`
Parola özetleme (hashing) pahalıdır, bu yüzden onun için bir havuz vardır. 96 thread, `Flooded` oyununun anahtarıyla `/api/players/login` adresini doldurur. Bu sırada `Quiet` oyununun 5 admin girişi ve 5 oyuncu girişi zamanlanır. Hepsi 200 döndürürse, en yavaşı 2.5 sn'nin altında sürerse ve dolduran oyunun kendisi en az bir 503 görürse (kendi özetlerini bekler) geçer. Zaman aşımı sunucu yığınlarını dökmesin diye doldurma için doğrudan `urllib` kullanır.

#### `test_local_needs_secret(_admin, _path)`
`/api/site` içindeki "local" bayrağı yalnızca doğru frontend sırrına sahip bir bağlantı için doğrudur. Yanlış bir `X-Ansekai-Frontend`, `X-Ansekai-Client: 127.0.0.1` ile boş olan ya da ikisi de boş olan local değildir. Neden: aksi halde başlıkları geçiren bir proxy her internet ziyaretçisini local gösterebilirdi.

#### `test_protocol_limits(_admin, _path)`
`aioquic` kullanır (ve içeride `asyncio`, `ssl` içe aktarır). Yerel `Client` sınıfı bir `ConnectionTerminated` kaydeder. `handshakes()` tek bir adresten `TLS_PORT`a 40 QUIC bağlantısı açar; hepsi bağlanmalı ve en az biri bir Retry'dan geçmiş olmalıdır. `stranger(first, pieces, end)` ALPN `ansekai-peer/2` ile `PEER_PORT`a bağlanır ve bir çağrının başını gönderir; sunucu, hiç bitmeyen bir ad ve ardından 16 KB'lık parçalar için, main'in adı ama onun olmayan bir imza için ve başı tamamlanmadan biten bir çağrı için bağlantıyı kapatmalıdır. `old_member()` eski sunucuların `ansekai-peer` ALPN'ini sunar ve bağlantı alamaz. `crowd()` tek bir adresten aynı anda 300 bağlantı açar, tam 256'sı açılır. Ayrıca: `TCP_PORT` üzerinde boşta bir TCP soketi ve açılıp sessiz bırakılan bir dosya WebSocket'i sunucu tarafından yaklaşık 50 sn içinde kapatılmalıdır; 97 baytlık parçalarla gönderilen bir baş (head; 2000 bayt dolgu) yine de `HTTP/1.1 200` alır; dosya soketi önce 101 alır.

#### `test_site_limits()`
Panel ziyaretçisini `X-Ansekai-Client` ile adlandırır. Tek bir adresten dakikada yaklaşık otuz oturum açma denemesine izin verilir (31. deneme 429'dur; ilk 25 değildir); sonra `Retry-After` 60'ın üstündedir. Başka bir adres ve client başlığı olmayan panel sınırlanmaz. `/api/site`'in kendi sınırı vardır ve tek bir ziyaretçiden gelen 3500 isteğin hepsi 200 olmalıdır (frontend onu her sayfadan önce sorar).

#### `test_account_limits()`
Tek bir adresten bir hesap için on yanlış parola 401'dir, on birincisi `too_many_logins` ile 429'dur ve `Retry-After` 600'ün üzerindedir. Aynı adresten başka bir hesap devam eder. Tek bir hesaba her yerden elli yanlıştan sonra, hiç denememiş bir adresin üç denemesi olur (var olmayan bir hesap aynı sayılır, böylece hiçbir şey sızmaz). Bu makine de sayılır: panelin kendisinin on birinci yanlışı 429'dur. Tek bir adresten art arda on beş doğru parolanın hepsi 202'dir, onlar sayılmaz.

#### `test_player_guesses()`
Kendi limiti olmayan bir oyun da oyuncularının yanlış parolalarını sayar. Tek bir adresten on beş doğru parolanın hepsi 200'dür. Bir oyuncu için tek bir adresten on yanlış parola 401'dir, on birincisi `Retry-After` 600'ün üzerinde olan 429 `rate_limited`'dir ve oyuncu başka bir adresten girer. Tek bir adresten elli oyuncunun elli yanlış parolası 401, sonraki 429'dur, diğerleri devam eder. İç `login(body, address)` bir oyuncuyu bir adresten girdirir.

#### `test_foreign_origin()`
`/api/account/name` adresine `Origin: https://sg-1.public.test` ya da `Origin: null` taşıyan bir çerezli istek 403 verir. Panelin kendi `PUBLIC` origin'i ve Origin'siz bir istek 200 verir. Oturum yokken başka bir origin önemli değildir (giriş yine 401). Neden: SameSite çerezleri aynı alan adındaki diğer sayfalardan gönderilir.

#### `test_slow_clients()`
`PORT`a açılmış sessiz bir soket ve yarım yazılmış bir istek sunucu tarafından kapatılır (50 sn zaman aşımıyla kontrol edilir); normal bir istek yine çalışır.

#### `test_slow_body()`
`/mcp` üzerinde 20 KB'lık bir baş 431 alır. Sınırına yakın bir baş (15000 dolgu) ve ardından her seferinde 20 bayt gönderilen 600.000 baytlık bir gövde yine de bütün olarak ulaşır ve 431 olmayan bir 4xx cevabı alır (eklentileri kaydetme rotası). Neden: baş bir kez ayrıştırılır; parça başına yeniden ayrıştırmak bir çalışanı (worker) meşgul tutuyordu.

#### `test_unread_answers()`
Hiçbir cevap okunmadan 3000 boru hattıyla `GET /api/site` isteği gönderilir. Diğer istemciler yine de `/api/hello` için 200 almalıdır ve dolduran bağlantı sunucu tarafından 6 sn içinde kapatılmalıdır (okunmamış cevapları bağlantı başına sınırı geçtiğinde).

#### `test_slow_readers()`
Alma tamponu 4 KB olan 400 istemcinin her biri boru hattıyla 900 `GET /api/site` isteği gönderir ve hiçbir şey okumaz, aynı anda 64'ü. Bu sırada, sonrasında da 50 kez, `/api/hello` sorulur: her cevap 200 olmalıdır. Ortak yazma belleğinin en çoğunu tutan istemciler gider, soran gitmez.

#### `test_slow_downloads()`
3 MB'lık bir dosya yükler ve onu `Connection: close` ve 16 KB'lık alma tamponuyla iki kez açar. İlk istemci 2 MB'ı hemen, sonrasını çeyrek saniyede 16 KB okur: sonu, sunucunun kimsenin almadığı baytları beklediğinden uzun sürse de (toplam 14 sn'den fazla) dosyanın tamamını almalıdır. İkincisi bu sırada hiçbir şey almaz: sonunda okuduğunda dosyanın tamamını alamamalıdır.

#### `test_quiet_sockets()`
`ANSEKAI_SOCKET_QUIET=15` ile bir node başlatır ve veritabanına elle bir oyun yazar. İki `realtime` WebSocket'i açılır ve bir şey söylemez. Birincisi her ping'e (`opcode` 9) pong ile cevap verir: 27 saniyede en az üç ping alır ve üzerindeki bir çağrı hâlâ çalışır. İkincisi hiç cevap vermez ve kapatılmalıdır.

#### `test_code_race()`
Tek bir biletin 40 yanlış sıfırlama kodu aynı anda gönderilir (bir `threading.Barrier`). En fazla beşi 401 ile cevaplanabilir, sonra doğru kod çok geçtir (410). Her deneme karşılaştırmadan önce kendi hakkını alır.

#### `test_reset_spam()`
Tek bir adres için altı sıfırlama isteğinin her biri 202'dir; sahip yine de girişte bir `sign_in_code` alır (202) ve oturum açabilir. Sıfırlama kodlarının kendi sayacı vardır.

#### `test_known_device()`
Bir oturum açma, `HttpOnly` ile bir `ansekai_device` çerezi koyar. Beş adresten elli yanlış parola sonrası, sahibi kendi adresinden yine girer (202, kod adımı), yabancının yeni bir adresinin üç denemesi olur ve çerezli tarayıcının kendi denemelerinin hepsi durur (202). Çerez parolayı açmaz (yanlış parola yine 401/429'dur). Çerez tek bir hesaba aittir: elli yanlış almış başka bir hesapta her yabancı gibi üç denemesi vardır. Bir parola sıfırlama cihazları sonlandırır, böylece eski çerez bir yabancı gibi sayılır.

## Ayarlar, sabitler ve sınırlar

Bunların hepsi testlerce kontrol edilir, burada tanımlanmaz. Sunucu bunları değiştirirse testler güncellenmelidir.

| Ad | Değer | Anlamı |
|---|---|---|
| Realtime yol uzunluğu | 256 karakter | daha uzun yollar 400 verir |
| Realtime yol derinliği | 16 parça | daha derini 400 verir |
| Realtime değer boyutu | 4096 karakter | daha büyüğü 413 verir |
| Soket başına abonelik | 30 | 31. `too_many_subscriptions` verir |
| Sync yakalama penceresi | yaklaşık 200 değişiklik | daha fazla kaçırmak `reset: True` demektir |
| Liste tarama sınırı | 2000 gizli yol | aşılınca mühürlü bir `~` imleci döner |
| WebSocket metin çerçevesi | 17000 bayt reddedilir | kural bozan çerçeveler bağlantıyı kapatır |
| Oda tick hızları | 1, 2, 4, 8, 16, 32, 64, 128 | ikinin kuvvetleri; `solo` planında en fazla 8 |
| Şablon başına en fazla oyuncu | 1000 | 1001 400 verir |
| Oda ömrü tabanı | 10 saniye | 5 400 / `invalid_lifetime` verir |
| Oda mesaj boyutu | 12000-13000 karakter sınırı | 13000 400 verir |
| Oda durum değeri | "KB at most" sınırı, derinlik 32 | iki katına çıkan ya da devasa değerler reddedilir |
| Oyun başına en fazla bölge | 10 | panel regions cevabından |
| Panel plan sınırları (live) | `maxTickRate` 128, `maxRooms` 1000 | oda listesinden |
| Admin kurtarma kodları | 10 | açılırken ayarlanır |
| Bilet başına ikinci faktör denemesi | 5 | sonra 410 |
| Bir adresin QUIC bağlantıları | 256 | 300 açılır, 256'sı kalır |
| `test_quiet_sockets` içindeki node'un `ANSEKAI_SOCKET_QUIET` değeri | 15 sn | 5 sn sonra ping |
| Adres başına dakikada oturum açma | yaklaşık 30 | sonra 429, `Retry-After` 60'ın üstünde |
| Hesap ve adres başına yanlış giriş | 10 | 11. 429'dur, `Retry-After` 600'ün üstünde |
| Hesap başına toplam yanlış giriş | 50 | sonra her adresten 3 |
| Oyuncuların yanlış girişleri | oyuncu ve adres başına 10, oyun ve adres başına 50 | sonra 429 `rate_limited` |
| Yanlış ikinci adım kodları | 15 dakikada 10 | yabancılar ve adminin tarayıcıları ayrı |
| Başlık boyutu | 20 KB altında | 20 KB 431 verir |
| `/api/site` | 3500 istek geçmeli | asla sınır olarak sayılmaz |
| Sıfırlama kodu denemeleri | 5 | en fazla beş 401 |
| Env `ANSEKAI_E2E_CHROMIUM` | yol | gerçek tarayıcı WebTransport denetimini açar |

## Isıran şeyler

- Testler sıraya bağlıdır. `__main__.py` onları sabit bir sırayla çalıştırır ve bazıları admin ister (`needs="admin"`). Bir testi tek başına çalıştırmak, yardımcılarının hesaplarının henüz var olmamasını gerektirebilir; `live.owner@example.com` gibi adlar yeniden kullanılır ve `new_account` taze bir veritabanı bekler.
- `test_security` hız sınırı testleri `X-Ansekai-Client` üzerinden sahte adresler kullanır. Yalnızca panele frontend sırrıyla güvenildiği için çalışırlar. İstemci adreslerinin okunma biçimini değiştirirseniz hepsi bozulur.
- `test_known_device` ve `test_account_limits` gerçek sayaçları değiştirir. Başarısız bir çalıştırma bir adresi çeyrek saat engelli bırakabilir; harness normalde taze bir sunucuyla başlar.
- Zamanlama kontrolleri (`< 2.5 s`, `110..140` tick, `after - before >= 30`) çok yavaş bir makinede ya da sanitizer'lar altında başarısız olabilir (`sdk_fps.mjs` yorumu TSan'dan söz eder). Sabit uykular yerine `until`/`wait_for` ile beklemeyi tercih edin.
- Node betikleri için `SDKs/web/dist/index.js` derlenmiş olmalıdır. Yoksa Python testleri "skipped" yazdırır ve döner; bu bir geçiş gibi görünür.
- `sdk_room.mjs` kendi kendini denetlemez; JSON biçimini değiştirirseniz `rooms.test_rooms` içindeki kontrolleri de değiştirin.
- `sdk_files.mjs` ilk yüklemesi HTTP üzerinden olmalıdır: HTTP cevabı istemciye depolamanın hangi yolu kullandığını söyler. Bu el sıkışmayı (handshake) değiştirmek onu bozar.
- `test_realtime` satırları doğrudan SQL ile ekler ve siler; aradan başarısız olursa artıklar sonraki liste kontrollerini değiştirebilir. Kontrolden hemen sonra silinirler.
- İkili paket opcode'ları (`0x81`, `0x82`, `0x83`, `0x84`, `0x91`, `0x92`, `0x93`, `0x94`) burada, sunucuda ve SDK'da çoğaltılmıştır. Uyumlu kalmalıdırlar.
- Eşleşmeye duyarlı birkaç dizgi (`room_full`, `not_invited`, `read_only_path`, `sdk_disabled` gibi hata kodları) tam metin olarak doğrulanır.

## Nasıl değiştirilir

1. Yeni bir Realtime kontrolü eklemek için: `realtime.py`'yi açın, `test_realtime` içinde ilgili bölüm yorumunu bulun ve istemci çağrıları için `live(...)`, panel çağrıları için `panel(...)` kullanarak bir `check(...)` ekleyin. Sınır kuralının sonda temizlenmesi için bunu "Limits work here" bloğundan önce tutun.
2. Yeni bir oda senaryosu eklemek için: `rooms.py` içinde, `test_rooms` içinde `make(name, source, tickRate=..., ...)` ile bir Luau şablonu yazın, `panel("open", {"template": name})` ile açın, `enter(player, room)` ile katılın ve `say` ile `event` kullanarak konuşun. Ayrı bir konu için yeni bir `test_*` fonksiyonu oluşturun ve `__main__.py` içine bir `Step(rooms, rooms.test_new)` satırı ekleyin.
3. Yeni bir Web SDK betiği eklemek için: diğerlerinin yanına bir `.mjs` dosyası koyun, `process.argv.slice(2)` alın, `until` kullanın, `console.log("ok")` ile bitirin ve bir Python testinden `subprocess.run(["node", script, BASE, game_key], capture_output=True, text=True, timeout=120)` ile başlatın; `test_fps_example` gibi `shutil.which("node")` ya da derlenmiş `dist/index.js` yoksa atlayın.
4. Bir güvenlik testi eklemek için: `security.py` içine bir `test_*` fonksiyonu ve `__main__.py` içine bir `Step(security, security.test_name)` satırı ekleyin (admin çerezi gerekiyorsa `needs="admin"` ekleyin ve `(admin, path)` ya da `(_admin, _path)` argümanlarını alın). Sınırların diğer testlerle çakışmaması için taze, sahte bir `X-Ansekai-Client` adresi kullanın.
5. Bir sunucu sınırı değişirse (örneğin yeni bir tick hızı listesi), testlerde eski sayıyı arayın ve hem değeri hem de `check(...)` içindeki mesajı güncelleyin.
