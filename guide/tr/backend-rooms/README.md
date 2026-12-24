# backend-rooms — modül dizini

`Ansekai/backend/src/rooms` ve `Ansekai/backend/include/ansekai/rooms` için okuma rehberi. İngilizce sürüm: [../../en/backend-rooms/README.md](../../en/backend-rooms/README.md). Modülün tasarımı: [ARCHITECTURE.tr.md](../../../backend/src/rooms/ARCHITECTURE.tr.md).

## Bu modül nedir

**Ansekai** bir oyun backend'idir: oyun istemcilerinin (Godot, Unity, web, native) konuştuğu tek bir C++ sunucu programı ve oyun yapanlar için bir web paneli. **Tsunagi**, HTTP ve soket sunucularının altındaki io_uring tabanlı ağ motorudur. **Kura** nesne deposudur (dosyalar); bu modül ona doğrudan dokunmaz.

**Room** (oda), bir oyunun canlı bir maçıdır, örneğin 8 kişilik bir tur. Bir **template**'ten (şablon) yapılır: kayıtlı bir tarif. İçinde Luau kodu (Luau projenin küçük betik dilidir; **Kumi** bu betikleri görsel yapmanın yoludur), bir **tick hızı** (saniyedeki adım sayısı, 1 ile 128 arası) ve oyuncu sayısı gibi sınırlar vardır. **Plugin**, oyun sahibinin yüklediği Luau kodudur; **loop**, oyuncusuz, zamanlayıcıyla çalışan plugin kodudur. Oda, oyuncusu olan bir loop gibidir.

`backend-rooms` odalarla ilgili her şeydir:

- **Host**: bu sunucudaki çalışan her odayı bellekte tutar, tick'lerini çalıştırır, durumu oyunculara yollar (WebSocket, WebTransport, TCP/UDP **link**), odayı kapatır. Dosyası `rooms.cpp`.
- **Routes**: HTTP tarafı. Oyun sahipleri için panel rotaları (şablonlar, aç, kapat, bölgeler, hile raporları) ve oyuncular için istemci rotaları (katıl, eşleş, oluştur, listele). Dosyası `routes.cpp`.
- **Matching**: oyuncuları yeni odalara gruplayan, bellekte bekleme sırası. Dosyası `matching.cpp`.
- **Network**: sunucular arası imzalı çağrılar. Ansekai birçok sunucuda çalışır. **main** bütün ağı bilen sunucudur, **node** diğer her sunucudur, birlikte **member** (üye) olurlar. Her oyunun bir **home**'u vardır: oyunun veritabanı verisinin sahibi olan üye. Bir oda başka bir üyede çalışabilir (**remote room**, uzak oda; oyunculara yakın olsun diye **region**'a (bölge) göre seçilir). Dosyası `network.cpp`.
- **Remote data**: uzak bir oda her `ansekai.data.get` için home'a gidip gelmeyi beklememeli. `remote_data.cpp` kopyalar tutar, oyuncu verisini kiralayarak (lease) elinde tutar ve yazmaları toplu yollar. Home uzaktayken odalar devam eder, yazmaları bekler.
- **Watch**: home, kopya tutan üyelere "şu değişti" diye iter. Dosyası `watch.cpp`.
- **Sync**: odanın isteğe bağlı nesne eşitlemesi (oyuncular nesne yaratır, sunucu hareketlerini şablonun her prefab için söylediği şekil ve hızla **world**'e karşı kontrol eder; world duvarları, kapıları, topları olan bir seviye dosyasıdır; amaç hileyi önlemek). Dosyası `sync.cpp`.

## Nerede durur

```
 oyun SDK'sı (HTTP / WebSocket / WebTransport / link) ---> routes.cpp, rooms.cpp socket_* giriş noktaları
 panel (tarayıcı) ----------------------------------->  routes.cpp (panel_*)
 plugins/vm.cpp (Luau ansekai.rooms.*) -------------->  rooms::open, add_player, close, open_rooms
 loops/loops.cpp ------------------------------------>  rooms::stop_game
 main.cpp: 3 thread + rotalar + soket kancaları ------> network::run, remote_data::run, watch::run
 data, cache, realtime kodu ------------------------>  watch::*_changed
 data/leases.cpp ----------------------------------->  network::call (data/take, data/apply)
 site/status.cpp, site.cpp, alerts.cpp -------------->  network::regions, network::call, network::caller
 metrics/metrics.cpp ------------------------------->  rooms::counts_here, take_bytes

 rooms modülünün çağırdıkları: veritabanı (db), plugins (Luau VM, RoomLink, physics, replica), players
 (oturumlar, add_client_route), realtime/data/cache (lease'ler, after_commit), logs, auth/plans, worlds,
 network (üyeler, gossip, peers, protocol), http, link, webtransport
```

Bütün çağrılar kaynakta grep ile bulundu. Diğer sunucular bu modülü `/api/network/...` HTTP rotalarından, üye anahtarlarıyla imzalayarak çağırır.

## Dosyalar

| Dosya | Ne tutar | Nerede okunur |
|---|---|---|
| `include/ansekai/rooms/matching.hpp` | `matching::enter`, `leave`, `waiting`, `run` bildirimleri | [part 1](part-1.md#backendincludeansekairoomsmatchinghpp--bekleme-sırasının-apisi) |
| `include/ansekai/rooms/network.hpp` | `Failure`, `call`, `caller`, `pick`, `regions`, `address`, `run`, `fetch_world`, `parts`, `kMaxCallList`, `send_beats_now`, `add_routes` | [part 1](part-1.md#backendincludeansekairoomsnetworkhpp--üyeden-üyeye-çağrıların-apisi) |
| `include/ansekai/rooms/remote_data.hpp` | `Answer`, `call`, `take`, `apply`, `changed`, `report`, `flush_all`, `run` | [part 1](part-1.md#backendincludeansekairoomsremote_datahpp--uzak-bir-odanın-veri-kopyalarının-apisi) |
| `include/ansekai/rooms/watch.hpp` | `want`, `stamp`, `changed`, `data_changed`, `cache_changed`, `run` | [part 1](part-1.md#backendincludeansekairoomswatchhpp--homedan-gelen-ne-değişti-mesajlarının-apisi) |
| `include/ansekai/rooms/rooms.hpp` | sabitler, `Connection`, `Options`, `open`, `close`, `join`, `describe`, `socket_*`, `client_call`, `add_routes` ve daha fazlası | [part 1](part-1.md#backendincludeansekairoomsroomshpp--odaların-merkezi-apisi) |
| `include/ansekai/rooms/sync.hpp` | `Move`, `Report`, `Prefab`, `read_prefabs`, `SyncOutput`, `View`, `class Sync`, hile önleme sabitleri | [part 1](part-1.md#backendincludeansekairoomssynchpp--her-istemcinin-aynı-gördüğü-nesneler-hile-önlemeyle) |
| `src/rooms/matching.cpp` | bekleme sıraları, `kGiveUp`, `matching::*` | [part 1](part-1.md#backendsrcroomsmatchingcpp--bekleme-sırasının-gerçeklenmesi) |
| `src/rooms/network.cpp` | üye çağrıları, imzalar, bütün `/api/network/...` handler'ları, beat'ler, world parçaları | [part 1](part-1.md#backendsrcroomsnetworkcpp--üyeler-arası-imzalı-çağrılar-ve-handlerları) |
| `src/rooms/remote_data.cpp` | kopyalar, tutulan veri, home'a yolculuklar, lease'ler | [part 2](part-2.md#ansekaibackendsrcroomsremote_datacpp--kopyalar-tutulan-veri-ve-homea-yolculuklar) |
| `src/rooms/rooms.cpp` | `Room`, `Host`, biletler, soketler, aç/kapat, uzak odalar, beat'ler | [part 3](part-3.md#ansekaibackendsrcroomsroomscpp--oda-sunucusu-bellekteki-odalar-onları-çalıştıran-saat-biletler-ve-her-soket-giriş-noktası) |
| `src/rooms/routes.cpp` | panel ve istemci HTTP rotaları, şablon yayınlama | [part 4](part-4.md#ansekaibackendsrcroomsroutescpp--roomsun-http-rotaları-sahipler-için-panel-oyuncular-için-istemci-çağrıları) |
| `src/rooms/sync.cpp` | `class Sync`: hareketler, kontroller, düzeltme, tutma, snapshot'lar | [part 4](part-4.md#ansekaibackendsrcroomssynccpp--hile-korumalı-nesne-eşitleme-motoru-class-sync) |
| `src/rooms/watch.cpp` | konular, değişiklik kuyruğu, itme döngüsü | [part 4](part-4.md#ansekaibackendsrcroomswatchcpp--veri-değişikliklerini-kopya-tutan-sunuculara-itme) |

Testler: `backend/tests/rooms_test.cpp` ve uçtan uca dosyalar `backend/tests/e2e/rooms.py`, `sync.py`, `worlds.py`, `network.py`, `faults.py` (ayrıntı [ARCHITECTURE.tr.md](../../../backend/src/rooms/ARCHITECTURE.tr.md) içinde). Tabloları yapan migration'lar da orada listelidir.

## Temel kavramlar

- **Oda kaydı ile oda nesnesi**: `rooms` tablosundaki satır sadece kayıttır. Çalışan oda tek bir sunucunun belleğinde yaşar.
- **Tick**: oda döngüsünün bir adımı. Geç kalan tick'ler atılır, yetişme yoktur.
- **Adım = bir transaction**: bir katılma, bir mesaj ya da bir tick sonunda bir kez commit eder.
- **Ticket (bilet)**: oyuncunun `join`'den aldığı ve sokete gösterdiği, tek kullanımlık (60 sn) geçiş.
- **Region (bölge)**: odanın nerede çalıştığı. Başka bölge, başka sunucu ve uzak oda demektir.
- **Beat**: oda sunucusunun her saniye home'a kullanımı, logları, hileleri ve biten odaları bildirmesi.
- **Tutulan veri ve lease**: uzak oda bir oyuncunun bütün verisini home'dan ödünç alır ve bellekten cevaplar.
- **Epoch ve düzeltme**: sync'in "hareketin reddedildi, buraya geri dön" deme yolu.
- **İmzalı çağrı**: her üye çağrısı bir zaman ve imza taşır, yabancılara 404 verilir.

## Yeni gelen için okuma sırası

1. [part 3](part-3.md) içinde "Bu bölüm nedir" ve "Baştan sona nasıl çalışır" bölümlerini oku (oda sunucusu, yani host).
2. [part 4](part-4.md) ilk bölümü (HTTP kenarı) ile `join_room` ve `panel_open` girişlerini oku.
3. [part 1](part-1.md): önce başlık dosyaları (`rooms.hpp` ilk), sonra `matching.cpp`.
4. Uzak odalar için `network.cpp` (part 1): `network::call`, `caller`, `home_beat`.
5. Uzak odanın buna neden ihtiyaç duyduğunu anlayınca [part 2](part-2.md) (remote data).
6. `watch.cpp` (part 4), küçük.
7. `sync.cpp` (part 4) en sonda. Ayrı ve isteğe bağlıdır.
8. [ARCHITECTURE.tr.md](../../../backend/src/rooms/ARCHITECTURE.tr.md) ile bitir ve her partın "Isıran şeyler" listesine bak.
