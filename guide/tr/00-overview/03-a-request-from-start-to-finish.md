# 3. Bir istek baştan sona

Gerçek bir oyunda gerçek bir oyuncuyu takip ediyoruz: **Inkpop**, `Inkpop/` içindeki çiz-tahmin et oyunu. Aylin adında bir oyuncu telefonunda oyunu açıyor, giriş yapıyor, bir odaya katılıyor ve bir tahmin yazıyor. Her adımı koda kadar izliyoruz.

Kaynaklar: `Inkpop/README.md`, `Inkpop/scripts/main.gd`, `Inkpop/server/sketch.luau`, `Inkpop/ansekai.json`, `SDKs/native/PROTOCOL.md`, `SDKs/native/src/ARCHITECTURE.md`, `backend/src/players/ARCHITECTURE.md`, `backend/src/http/ARCHITECTURE.md`, `backend/src/rooms/ARCHITECTURE.md`, `backend/src/plugins/ARCHITECTURE.md`, `backend/src/link/ARCHITECTURE.md`, `backend/ARCHITECTURE.md`.

Bir adım bir belgede yazılı değil de "kodu benim okuyuşum" ise işaretlenmiştir.

## Her şeyden önce: neler hazırlanmıştı

Inkpop'un geliştiricisi bunları bir kez yaptı, ortada oyuncu yokken (adımlar `Inkpop/README.md`, "Set up the game on Ansekai" bölümünde):

1. Panelde bir oyun oluşturdu. Oyun bir **oyun anahtarı** (game key) aldı. Bu bir sır değildir: sadece oyunu adlandırır (`PROTOCOL.md`: "It names the game, it is not a secret").
2. Panelde **Guest** (misafir) girişini ve **Realtime Database**'i açtı.
3. Luau kodunu CLI ile yolladı: `npx ansekai push --publish`, oyunun Settings sayfasından alınan bir **deploy key** ile. Bu, `sketch` adında bir **oda şablonu** yaptı (`ansekai.json`: saniyede 4 tick, 8 oyuncu, boşaldıktan 30 saniye sonra kapanır, ömrü 86400 saniye) ve `lobby` adında bir **eklenti**.
4. Oyun anahtarını `scripts/config.gd` içine koydu.

## Bütün yolculuk tek resimde

```
 Aylin'in telefonu                              SUNUCU (oyununun home'u)
 +-------------------+
 | Inkpop (Godot)    |
 |  main.gd          |
 |  addons/ansekai   |  <- Godot eklentisi: native SDK'yı sarar
 |   (native SDK C++)|
 +---------+---------+
           |
   (1) home'u bul:     GET /api/network/home                    ----> sorduğu üye cevaplar
   (2) giriş:          POST /api/players/guest + X-Ansekai-Key   ----> players modülü -> PostgreSQL -> token
   (3) eklenti çağır:  POST /api/plugins/call  (lobby: join)     ----> plugins modülü -> Luau -> rooms
   (4) odaya katıl:    POST /api/rooms/join -> ticket            ----> rooms modülü
   (5) soket aç:       WebSocket ?ticket=...  (ya da WT/TCP/UDP) ----> rooms::socket_accept
   (6) tahmin gönder:  {"kind":"guess","text":"kopru"}           ----> oda gelen kutusu -> Luau "message" -> broadcast
   (7) cevabı duy:     {"kind":"correct",...}                     <---- oda her oyuncuya yollar
```

## Adım 0: oyun başlar ve SDK hazırdır

`Inkpop/scripts/main.gd` içinde oyunda Godot eklentisinden bir `AnsekaiClient` düğümü var, `url` ve `game_key` değerleri `config.gd`'den verilmiş. Godot eklentisi "native SDK'yı içine kurar" (`SDKs/godot/README.md`). Native SDK'nın tek nesnesi `Client`'tır (`native/src/ARCHITECTURE.md`). Birkaç işçi thread'i başlatır (varsayılan 3) ve oturumu ile oyunun home'unu hatırlayan küçük bir dosya (`storage_path`) tutar.

Aşağıdaki her şey için bir kural önemli: **çağrılar oyunu hiç bloklamaz**. Bir çağrı hemen bir istek id'si döndürür, ağ işi SDK'nın thread'lerinde olur ve sonuç oyun `ansekai_poll` çağırınca gelir (Godot eklentisi bunu her karede senin için yapar). GDScript'teki `await ansekai.guest().done` bu yüzden resmi dondurmaz.

## Adım 1: oyunun home'unu bulmak

İlk çağrıda SDK `GET /api/network/home` sorar (`native/src/ARCHITECTURE.md`, "worker: run -> locate (GET /api/network/home, once)"). Her üye bunu kendi oyunları için cevaplar. Cevap **home**'un adresidir: bu oyunun yaşadığı sunucu. SDK onu cihazda hatırlar.

SDK sonradan yanlış sunucuya sorarsa, o sunucu home'un adresiyle **421** cevabı verir ve SDK oraya geçer (`docs/cluster.md`, "Finding the home of a game").

Tek sunuculu bir oyun için home zaten o sunucudur.

## Adım 2: misafir olarak giriş

Aylin "Misafir olarak dene"ye dokunur. `main.gd` `await ansekai.guest().done` çalıştırır (yaklaşık 540. satır).

**Telefonda.** Native SDK bir HTTP isteği kurar:

```
POST /api/players/guest
X-Ansekai-Key: <oyun anahtarı>
Content-Type: application/json
```

HTTPS ile gider (TLS: tarayıcıda kilit olarak gördüğün şifreleme). SDK'nın kendi TLS'i (Mbed TLS) ve güvendiği sertifika otoritelerinin kendi listesi içindedir, böylece her platformda aynı çalışır (`native/README.md`).

**Sunucuda baytlar gelir.** Önemli kısım bu, sırayla (`backend/src/http/ARCHITECTURE.md`, `backend/src/players/ARCHITECTURE.md`):

1. **Tsunagi** ağdan baytları alır. HTTP sunucusunun her biri kendi Tsunagi Loop'una sahip işçi thread'lerinden biri onları çekirdekten io_uring ile alır. Gereksiz hiçbir kopya yapılmaz.
2. `backend/src/http/request.cpp` baytları bir isteğe (yöntem, yol, başlıklar, gövde) çevirir. Bu dosyalar "saftır: içeri bayt, dışarı değer".
3. `router.cpp` `/api/players/guest` ile eşleşen route'u bulur. Route çalışmadan önce bir **gate** (kapı) fonksiyonu çalışır (`main.cpp` içinde `router().set_gate(site::gate)`). Sunucu kurulmadan önce kapı sadece aynı makineye cevap verir.
4. `players/routes.cpp` içindeki route işleyicisi çalışır. "Blocking" bir route olduğu için olay döngüsünde değil bir işçi havuzu thread'inde çalışır, çünkü veritabanını bekleyecektir. Sonra:
   - anahtarı `X-Ansekai-Key` başlığından okur ve oyunu PostgreSQL'de arar (`find_access`); oyun yoksa 401 `invalid_key`
   - **oyuncular için kapıyı** `refused()` çalıştırır: oyun durdurulmuş mu? SDK kapalı mı? oyun planını aşmış mı? bu adres hız sınırına takılmış mı? Herhangi biri "evet" ise hata cevabı verilir
   - misafir oyuncuyu ve bir **oturum** (session) yapar: rastgele bir **token** üretir ve veritabanında yalnızca onun SHA-256 özetini (hash) saklar (çalınan bir veritabanı çalışan token vermesin diye)
   - `player.signed_in` eklenti olayını tetikler; geliştiricinin yazdığı kanca (hook) varsa çalışır (kancalar sonra bir thread havuzunda çalışır, `run_later`)
5. Cevap geri gider: `200 {player, token, expiresAt}`.

**Yine telefonda.** Native SDK token'ı `storage_path` içine kaydeder ve sonraki her çağrıda `Authorization: Bearer <token>` olarak koyar. `ansekai_poll` oyunun callback'ini çalıştırır. GDScript'in `await`'i biter. Aylin giriş yapmıştır.

> Sunucu token'a neden güvenebilir? Her çağrıda kontrol edilir: ya imzasıyla (içinde nokta olan bir token veritabanı sorgusu olmadan kontrol edilir, `check_token`) ya da `player_sessions` tablosunda oyun id'siyle birleştirilmiş özetine bakılarak, böylece A oyununun token'ı B oyununda asla çalışmaz (`players/ARCHITECTURE.md`, 2.2).

## Adım 3: bir eklenti çağrısı oda ister

Inkpop odaları listeler ve onlara `lobby` eklentisi üzerinden katılır. `main.gd` 590. satır:

```
ansekai.request("plugins.call", {"name": name, "params": params})
```

HTTP üzerinde bu `POST /api/plugins/call`'dır (`PROTOCOL.md`). Sunucuda (`plugins/ARCHITECTURE.md`, 2.2):

1. Gövdenin JSON olduğunu kontrol eder, oyunu bulur, `plugins` modülünün açık olduğuna ve ayarlarına bakar.
2. `lane_of`: `X-Ansekai-Lane` başlığı bir **şerit** (lane) adlandırır; bu şerit bir oyunun çağrılarını sıralı ve sınırlı tutar (thread havuzu bir oyunun her adresi için bir kuyruk tutar, bir oyunun thread'lerde bir payı vardır).
3. `join`, `create`, `enter` ya da `rooms` adlı `rpc` işleyicisini bulur, oturumu kontrol eder.
4. Derlenmiş **bytecode**'u bir önbellekten alır (ya da kaynağı derler) ve **taze bir Luau sandbox'ında**, **tek bir veritabanı transaction'ı** içinde çalıştırır. Kod iyi biterse transaction commit edilir. Başarısız olursa ya da limitleri aşarsa yazdığı her şey geri alınır (rollback), hiç çalışmamış gibi.
5. Luau kodu bir oda açabilir ya da bir oyuncuyu içeri alabilir: `ansekai.rooms.*` `rooms::open` ve `rooms::add_player`'a gider (rooms rehberi: "plugins/vm.cpp (Luau ansekai.rooms.*) -> rooms::open, add_player, close, open_rooms"). Inkpop README'si bir odanın yalnızca `lobby` eklentisinin eklediği oyuncuları içeri aldığını söyler.

Luau "korumalı bir Lua lehçesidir": kod diske ya da ağa kendi başına dokunamaz. Sadece `ansekai.*` fonksiyonlarının izin verdiğini yapabilir ve her çalıştırmanın süre ve bellek sınırı vardır.

## Adım 4: odaya katılmak

Bir odaya katılmak için istemci `rooms.join` çağırır (`POST /api/rooms/join`). Sunucu bir **ticket** (bilet) ile cevap verir.

- Bir ticket 60 saniye geçerlidir ve **bir kez** işe yarar, odayı çalıştıran sunucunun belleğinde yaşar (`rooms/ARCHITECTURE.md`: "rooms::join -> ticket (60 s, one use...)").
- Ticket bir sinema biletidir: bu odaya şimdi girebileceğini kanıtlar ve kullanılınca yırtılır.

Oda home'da olmayabilir. `rooms::open` `place()` çağırır: oda bu üyede çalışır ya da `network::pick(region)` bölgeden başka bir üye seçer. Odanın kaydı her zaman **home** veritabanına yazılır. Oda başka yerdeyse home node'a imzalı bir çağrı yollar (`/api/network/rooms/start`) ve node ile home her saniye küçük "beat" mesajlarıyla konuşur. Biz basit durumda kalıyoruz.

## Adım 5: odanın kendi bağlantısını açmak

`main.gd` 1016. satır: `room = ansekai.join(room_id)`. Native SDK şimdi odaya bir **soket** açar. Oda şablonunun neye izin verdiğine göre WebSocket, WebTransport ya da TCP veya UDP "link" olabilir. WebSocket için ticket adresin içine konur: `?ticket=...`.

Sunucuda, `main.cpp` içinde her soket mesajı tek bir çatallanmadan geçer (`backend/ARCHITECTURE.md`, "Socket routing flow"):

```
 WebSocket / link mesajı
    |
    +-- sorguda "ticket" boş değil mi?  evet -> rooms::socket_accept   (yeni bir oda oyuncusu)
    |                                   hayır -> players::socket_accept (sıradan bir modül soketi)
    +-- game_id "room:" ile başlıyor mu? evet -> rooms::socket_message / link_message
                                         hayır -> players::socket_message / link_call
```

TCP ya da UDP link için farklı bir yol açar (`POST /api/rooms/link`, ticket ile). Sunucu bir oturum id'si ve bir anahtarla cevap verir, sonra iki taraf da her paketi mühürler (aşağıya bak).

İstemci sonra `{"kind":"hello", "name": ...}` yollar (`main.gd` yaklaşık 1018. satır). Oda cevap verir ve Luau `join` olayı kuyruğa girer. `sketch.luau` içinde join işleyicisi bir `players[...]` kaydı yapar, mevcut tuvali yollar ve devam eder (522. satırdan itibaren).

## Adım 6: Aylin bir tahmin yazar

"köprü" yazar ve gönder'e dokunur. `main.gd` 1430. satır:

```
room.send({"kind": "guess", "text": text})
```

**Telefonda.** Native SDK'nın `Room`'u yoluna (sokete) bir mesaj yazar. Yol bir UDP link ise mesaj önce mühürlenir:

```
paket = [sürüm 1][oturum id 16 bayt][sayaç 8 bayt][ mühür( tür | mesaj id | JSON ) + etiket 16 bayt ]
```

Bu "Self protokolü"dür (`link/ARCHITECTURE.md`, 2.2 ve `PROTOCOL.md`). Mühürleme bir AEAD şifresidir (örneğin ChaCha20-Poly1305): mesajı gizler ve sondaki **etiket** kimsenin değiştirmediğini kanıtlar. Sayaç, eski bir paketin kopyasının tekrar oynatılamamasını sağlar. Bozuk bir paket sessizce atılır, cevap verilmez, böylece bir tarayıcı hiçbir şey öğrenmez.

**Sunucuda.**

1. Baytlar link sunucusuna (ya da WebSocket koduna) gelir. Paket açılır ve kontrol edilir: boyut, sürüm, oturum id'si, etiket, sayaç. Herhangi bir hata paketi atar.
2. Mesaj `rooms::link_message` ya da `rooms::socket_message`'a gider (yukarıdaki çatala bak). **Odanın gelen kutusuna konur**, yani `Room` nesnesinin içindeki bir bekleme listesine. Hemen çalıştırılmaz.
3. Odanın bir **tick**'i vardır: kalp atışı. Inkpop'un `sketch` odası **saniyede 4 tick** çalışır (`ansekai.json`). Her tick'te odanın işi bir thread havuzunda çalışır: gelen kutusundaki her şeyi alır ve olaylara çevirir (`join`, `message`, `leave`), Luau işleyicilerini çağırır, sonra tick fonksiyonunu, sonra sync adımını çalıştırır, sonra durum değişikliklerini oyunculara yollar (`rooms/ARCHITECTURE.md`, "Host timer -> pool job -> work(room)"). Yani kodu benim okuyuşum: Aylin'in tahmini bakılmadan önce bir sonraki tick'i bekler, bu oda için en çok çeyrek saniye.
4. `sketch.luau` içindeki (589. satır) Luau işleyicisi `ansekai.on("message", function(ctx, id, message) ...)` `message.kind`'a bakar. Tahmin için `guess(id, text)` çağırır (438. satır):
   - çizim aşaması açık değilse, ya da o çizense, ya da zaten bildiyse bu sadece sohbettir (`say`), ve kelimeyi bilen oyuncuların sohbeti sadece kelimeyi bilen diğer oyunculara gider;
   - değilse kelime karşılaştırılır (küçük harfe çevrilmiş ve aksansız, yani "Köprü", "kopru" ve "KÖPRÜ" aynı tahmindir);
   - doğruysa puan alır ve `ansekai.room.broadcast({kind="correct", ...})` herkese haber verir, `ansekai.room.send(id, {kind="word", ...})` ise kelimeyi sadece ona söyler;
   - bir harf uzaksa sadece o `close` duyar.

   **Hakem sunucudur**: bir tahminin doğru olup olmadığına telefon asla karar vermez (`Inkpop/README.md`: "the word goes only to the drawer... guesses are checked in the room").
5. `ansekai.room.send` ve `ansekai.room.broadcast` giden mesajları odadaki oyuncuların bağlantılarına koyar. Oda onları kendi biçiminde yollar: JSON metin ya da sıkıştırılmış ikili **wire** biçimi (`backend/src/wire`).

## Adım 7: cevap geri gelir

Her oyuncunun SDK'sında bir soket okuyucu thread'i var. `correct` mesajını alır ve `Client::later`'a verir, sonra `ansekai_poll` onu oyun thread'inde çalıştırır. Godot'ta bu `room.message` sinyali olur (`main.gd` 1028. satır `on_message`'i bağlar). `on_message` (1476. satır) ekranı günceller: Aylin adının yeşile döndüğünü ve puanın arttığını görür.

## Adım 8: oyun biter ve puanlar saklanır

Üç tur bitince `sketch.luau` biten bir oyunun sezon puanlarını verir. Tablolar **Realtime Database**'de `seasons/`, `champions/` ve `hall` altında durur (`Inkpop/README.md`). Odadaki Luau veritabanına `ansekai.realtime`, `ansekai.data` ve benzeri fonksiyonlarla ulaşır; bunları eklenti makinesi koda açar (`plugins/ARCHITECTURE.md`). Onlar home'un PostgreSQL'ine gider.

Sonunda oda 30 saniye boş kalınca (`emptyClose: 30`) ya da ömrü dolunca kapanır. Sunucu durdurulurken odalara sırayla durmak için 20 saniye verilir.

## Her katman ne yaptı

| Katman | Ne yaptı | Neye baktı |
| --- | --- | --- |
| Godot oyunu (`main.gd`) | Düğmeleri çizdi, `ansekai.*` çağırdı | Ağdan hiçbir şey |
| Godot eklentisi + native SDK | Bağlantıları açtı, şifreledi, yeniden denedi, token'ı tuttu, home'a geçti | Baytlar, JSON, soketler |
| Tsunagi | Baytları gereksiz kopya olmadan aldı ve yolladı | Sadece baytlar |
| http / link / webtransport modülleri | Biçimi ayrıştırdı, paketleri açtı | Protokol |
| players modülü | Anahtarı, token'ı, kapıyı kontrol etti | Kim çağırıyor ve hakkı var mı |
| plugins / rooms modülleri | Geliştiricinin Luau'sunu güvenle çalıştırdı | Oyun mantığı |
| PostgreSQL | Veriyi tuttu | Satırlar |

## Ne ters gidebilir ve sonra ne olur

`ARCHITECTURE.md` dosyalarından:

| Sorun | Ne olur |
| --- | --- |
| Ağ kopar | SDK status 0 ile `network_error` ya da `timeout` döndürür. Bir UDP isteği her 250 ms'de bir yeniden gönderilir. Realtime 1 sn'den 30 sn'ye kadar bekleyerek yeniden bağlanır |
| Yanlış sunucuya sorulmuş | Home adresiyle 421; SDK taşınır |
| Home meşgul | 503 `busy`; SDK kısa rastgele bir beklemeyle 3 kez dener |
| Token eski | `token_expired` ya da `not_signed_in`; SDK oyuna oturumun bittiğini söyler |
| Link'te bozuk ya da eski paket | Sessizce atılır; istemci yeniden gönderir |
| Geliştiricinin Luau'su hata verir ya da çok kullanır | Transaction geri alınır; çağrı hata döndürür |
| Sunucu yeniden başlar | Link oturumları (bellekte) gider ve yeni bir oturum açılır; veritabanındaki oturumlar kalır; döngüler devam eder; kaybolan odalar unutulur |
| Oyun silinir ya da hesap askıya alınır | İstemciler `game_stopped` alır ve bağlantıları yaklaşık iki saniye içinde kapanır |

## Sırada

[04-repos-and-folders-map.md](04-repos-and-folders-map.md) az önce tanıştığın her parçanın diskte nerede durduğunu gösterir.
