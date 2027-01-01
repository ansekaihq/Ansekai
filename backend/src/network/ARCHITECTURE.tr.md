# ARCHITECTURE: backend/src/network

Bu dosya Ansekai backend'inin network modülünün nasıl kurulduğunu, parçalarının birbiriyle nasıl konuştuğunu ve nasıl değiştirileceğini anlatır. Fonksiyon başına ayrıntı rehberin bölüm dosyalarındadır, bkz. [modül dizini](../../../guide/tr/backend-network/README.md). İngilizce sürüm: [ARCHITECTURE.md](ARCHITECTURE.md).

Önce kısa sözlük. **Ansekai** oyun backend'idir (`ansekai` sunucu programı). **Tsunagi** onun io_uring ağ motorudur. **Kura** nesne deposudur (burada kullanılmaz). **Kumi** Luau'ya dönüşen görsel betiktir. **Server** bir Ansekai kurulumudur. Sunucular bir **network** olarak birleşir. **Main**, ağın sahibi olan tek sunucudur (admin paneli, ana veritabanı, imza anahtarı). **Node** diğer her sunucudur. İkisine **member** (üye) denir. **Home**, bir oyunun ömür boyu yaşadığı üyedir. **Room** canlı bir maçtır. **Plugin** geliştiricinin Luau betiğidir. **Link** bir oyun istemcisinin doğrudan şifreli bağlantısıdır (paket biçimi **Self packet**). **World** yüklenmiş fizik sahnesidir; **sync** nesne senkronizasyonudur. **Module** bir oyunun açılıp kapanan özelliğidir. **Loop** ya Tsunagi event loop'u ya da geliştiricinin zamanlı Luau işidir; metin hangisi olduğunu söyler.

## 1. Parçalar ve nasıl konuşurlar

```
                     main.cpp (thread'leri başlatır, route ekler, tick atar)
                         |
   +---------------------+---------------------------------------------+
   |                     |                      |                      |
 gossip.cpp           homes.cpp             network.cpp           releases.cpp
 (UDP, 1 thread)      (ticket, place,       (katılma, sertifika,  (imzalı release'i
   |                   forward, işler)       anahtar, admin)       verir, node take)
   | health()            |  call_member           |                      |
   | admit/forget/drop   v                        | peers::set_transport |
   |                  peers.cpp  <----------------+                      |
   |                  (call: tcp | quic | http-boş)                      |
   |                     |  quic_link                                    |
   |                     v                                   rollouts.cpp (main döngüsü)
   |                quic_client.cpp                            homes::call_member ile ister
   |                                                                     |
 protocol.cpp (biçim numarası, software metni)             updating.cpp (request.json / status.json)
```

- **gossip**, "kim hayatta" bilgisinin tek sahibidir. Diğer herkes bir kopya olan `gossip::health()` okur. `network.cpp` üyelik değişikliklerini `admit`, `forget` ve `drop` ile içeri verir.
- **homes**, main'den node'a giden yoldur: `call_member` kendisi imzalamaz, `ticket` veya `member_ticket`'ın yaptığı ticket'ı yollar. Bunlar main'in ticket anahtarıyla, main kopyadan geri geldiyse ve üye bunu biliyorsa kağıdının anahtarıyla imzalanır ([office](../office/ARCHITECTURE.tr.md)); `office::round::may_tell`, o main arayı kapatırken bir hesabı bekletir. Önce `peers::call` dener, güvenliyse libcurl HTTPS'ye döner. Üye başına bir circuit breaker (devre kesici) vardır ve ağın dışındaki kimseye soru sormaz. `may_ask` ve `asked`, odaların çağrıları için aynı dinlenmedir.
- **network**, üyeliği, sertifikaları ve anahtarları `site_settings`, `network_members`, `network_removed`, `network_forgotten` ve `network_invites` içinde tutar. ScyllaDB girişini node'lara verir ve onlara hangi veritabanlarına ulaştıklarını sorar. Transport'u da seçer (`site::load` üzerinden `peers::set_transport`).
- **peers**, link'leri tutar: üye başına bir `TcpLink` istemcisi (bir okuyucu thread'li) veya bir `quic::Client`; ayrıca TCP sunucusu (`serve_tcp`) ve QUIC sunucusu (`serve_quic`; gerçek sunucu `webtransport/server.cpp` içinde). Bir çağrı HTTP isteğiyle aynı baytlardır; bu yüzden aynı route kodu cevaplar (router üzerinden `run_request`).
- **sockets**, soketlerdeki ve ad sunucularındaki bloklayan işleri tutar; her fonksiyonun biteceği bir zaman vardır. peers, quic_client, gossip ve network kullanır.
- **protocol**, `sending()` verir: yaşayan her üyenin okuyabildiği en yeni biçim; gossip health'ten hesaplanır.
- **releases / rollouts / updating** güncelleme zinciridir: main'in `rollouts::run`'ı bir node'dan ister (`/api/network/release/take`), node'un `releases::take`'i `take.json` yazar, dışarıdaki root program kurar, `updating::refresh` "güncellenmek üzere" durumunu gösterir.
- **copies** bir üyeye bu sunucunun kilitli kopyalarını verir: `GET /api/network/copies` (her biri hakkında söylenen, imzasıyla; en yeni önce, en çok sekiz) ve `GET /api/network/copies/file?number=`. Onları `ansekai-backup` root olarak yapar ve yalnızca sahibin anahtarı açar. Sunucu onları `copies_path`'ten okur ve hiçbir şeyi değiştirmez; kopya alan ya da silen bir yol yoktur. `GET /api/network/copies/files?number=` bir kopyanın oyuncu dosyalarını taşıyan paketlerin listesini, `GET /api/network/copies/pack?name=` hash'iyle bunlardan birini verir. Ağ anahtarı olan sorabilir: bir adres için saatte 240 liste ve 30 dosya, günde 600 paket, herkes için günde 2000 paket, aynı anda iki tane. Soranın onlarla ne yaptığı [deploy mimarisinde](../../../deploy/ARCHITECTURE.tr.md).
- **life** bir sunucunun iki kez yaşamasını engeller. `deploy/restore.sh`, sunucu her başka bir makineye geldiğinde ona daha sonraki bir ömür verir (`site_settings.life`, bunun olduğu saniye). `GET /api/network/life` onu üye anahtarıyla imzalı olarak söyler. `life::over`, bir şey ücretlendirilmeden, gönderilmeden ya da cevaplanmadan önce bu sunucunun kendi adına onu sorar, `life::run` da dakikada bir (`ANSEKAI_LIFE_CHECK`): aynı anahtarla daha sonraki bir ömür, sunucunun artık orada olduğu demektir ve bu süreç 78 ile biter, systemd bunu son sayar. O imzası olmayan bir cevap hiçbir şey sayılmaz. Kopyadan geri gelen bir main'in anahtarları yenidir: cevapta kağıdı da vardır ve `office::papers::hear`, kendisininkinden yükseğini gören bir main'i kapatır. `life::set_aside`, veritabanı açılmadan önce, root'un bu makinenin sunucu olmadığını söylediği iki klasöre bakar (`ANSEKAI_ROOT_PATH` içinde `restoring`, `moved`).

Okuma: [gossip](../../../guide/tr/backend-network/part-1.md#backendsrcnetworkgossipcpp--gossip-döngüsü-udp-üzerinden-swim-benzeri-üye-izleyici), [homes](../../../guide/tr/backend-network/part-1.md#backendsrcnetworkhomescpp--oyunların-nerede-yaşadığı-ve-mainin-üyelerle-nasıl-konuştuğu), [network](../../../guide/tr/backend-network/part-2.md#backendsrcnetworknetworkcpp--üyelik-sertifikalar-anahtarlar-ve-yönetici-rotaları), [peers](../../../guide/tr/backend-network/part-2.md#backendsrcnetworkpeerscpp--üyeler-arasındaki-hızlı-yol), [quic istemcisi](../../../guide/tr/backend-network/part-3.md#backendsrcnetworkquic_clientcpp--kendi-threadinde-çalışan-quic-istemcisi-çağrı-başına-bir-stream), [releases](../../../guide/tr/backend-network/part-3.md#backendsrcnetworkreleasescpp--imzalı-sürümü-dağıtan-ve-mainin-bir-take-alma-emri-vermesini-sağlayan-routelar), [rollouts](../../../guide/tr/backend-network/part-3.md#backendsrcnetworkrolloutscpp--mainin-bir-sürümü-nodelara-taşıyan-döngüsü), [updating](../../../guide/tr/backend-network/part-3.md#backendsrcnetworkupdatingcpp--bu-sunucu-güncellenmek-üzere-durumu).

## 2. Ana veri akışları

### 2.1 Bir node ağa katılır

```
admin: "Sunucu ekle" --POST /api/admin/network/invite--> main admin_invite: hash saklanır, kod bir kez gösterilir
       ağdaki bir ad için "again" ile: üye anahtarı unutulur, sırrı ve ortak anahtarlar gider, oyunları kalır ve kodla yeni biri gibi katılır
node: setup_node / start, parse_invite: ağ, sır, main'in anahtarı, main'in adresi
  join_main --POST /api/network/join--> main: join()
                                          kod iyi mi? sonra name, region, biçim kesişimi, çıkarılmış mı? alınmış mı?
                                          certify() -> certificate
                                          tek transaction: kodu kullan + network_members'a ekle
                                          gossip::admit, admine bildirim
  <---- certificate, gossipKey, ticket açık anahtarı, memberSecret, networkSecret, scylla, members ----
  her alan tekrar kontrol edilir (ticket anahtarı kodunki mi, certified(), kendi anahtarı)
  store_join: site_settings (setup_done...) + network_members, tek transaction
  her dakika: refresh_key --POST /api/network/key (HMAC proof + imza)--> main key_for_member
```

### 2.2 Gossip turu

```
her 1 sn    round(): pick() ile bir üye -> "ping" (MAC + imza)
            400 ms içinde ack yoksa -> en çok 3 yardımcıya "req" (bizim yerimize ping atarlar)
            hâlâ ack yok -> suspect (şüpheli); 5 sn suspect kalırsa -> dead (ölü)
her 30 sn   "sync": tüm listeyi rastgele bir hayattaki üyeye yolla
bilinmeyen  sertifikasız gelen bir ad -> "who" -> sertifikayla "told"
paket gelince receive(): biçim -> MAC -> replay -> JSON -> zaman sapması -> imza
              -> her update için apply() (en yeni incarnation kazanır) -> ack / ilet / relay
haber       status veya region değişirse -> persist() Worker thread'inde -> network_members
```

### 2.3 Başka üyede oyun açmak

```
panel -> games/routes.cpp (main)
   homes::place(db, region)      yeni oyun kabul edenlerden: en az oyunlu, önce sağlıklı
   homes::hold(db, placement)    satırı 'pending' yazan transaction içinde hâlâ geçerli mi
   homes::open_remote(...)       home'a POST /api/network/games  (ticket "create")
        201 -> games.state = 'ready', home hesabın hepsini aldığını söylediyse hesap revision'ı kaydedilir
        olmadı -> 'pending' kalır; homes::run -> sweep_pending her 10 sn dener,
                 2 dakika sonra bırakır (home'a da bırakmasını söyler)
```

### 2.4 Başka yerde yaşayan oyun için panel isteği

```
tarayıcı -> main  /api/game/...  (giriş yapmış sahip)
   router.set_forward -> homes::forward
        home ölü -> 503 node_down;  pending -> 503 game_pending
        değilse call_member(home, aynı method/path/gövde, 60 sn ticket) -> passed_on: status ve baytlar, JSON, PNG ya da dosya olarak, asla bir sayfa olarak değil
             bizim adreslerimizin alan adı altında kendi mail hesabı -> 400 address_of_site, bu alan adını sadece main bilir
             oyunun mail hesaplarında bir değişiklik -> game_mail::tell_owner: sahibe sitenin bir maili
oyun istemcisi -> main'e uzak oyunun key'i ile -> homes::misdirected -> 421 wrong_home (+ home), home ağın dışındaysa 503 node_down
```

### 2.5 Üyeler arası bir çağrı (peers)

```
homes::call_member
  ağın dışında, breaker açık veya 16 çağrı havada? -> hemen 503
  peers::call(member, ...)  -- transport http: Unsent
        tcp:  TcpLink (üye anahtarlarıyla imzalı hello, X25519, ChaCha20-Poly1305 frame'ler)
        quic: quic::Client (ALPN ansekai-peer/2), çağrı başına bir stream, önünde [ad][bağlantının gizli değeri üzerinde imza]
        bağlanma, yazma ve cevap tek bir süreyi paylaşır (15 sn)
        üye tamamını hiç almadı / 501 peer_unsupported -> Unsent;  çalışmış olabilir -> Unanswered;  cevap yok: üye 10 sn "dinlenir"
  Unsent ya da iki kez çalışabilen bir çağrı -> kalan sürede libcurl HTTPS, X-Ansekai-Ticket ve X-Ansekai-Protocol başlıklarıyla
  cevap yok -> 503 node_down
```

### 2.6 Bir release bir node'a ulaşır

```
main: releases_path içinde latest.json (+ .sig), release.sh onu sürüm main'de cevap verince çevirir
rollouts::step her rollout_check_seconds
   open_rollout (daha yeni sequence) -> rollouts + rollout_members satırları
   canary: ilk node'a ask() -> POST /api/network/release/take (ticket "-","-")
   node: releases::take take.json yazar -> systemd unit root olarak `ansekai-release take` çalıştırır
         -> GET /api/network/release ve /release/package alır (network key başlığıyla)
         -> kendi root anahtarıyla imzaları doğrular, kurar
   node: updating::refresh request.json okur -> yeni oda yok, deadline'da kapat, status.json yazar
   main: follow() GET /api/network/release/take okur; node'un sağlık kontrolünden sonra done,
         ya da gossip 30 kontrol boyunca "release N" gösterir, ikisi de yalnızca sürümün unit'leri ve betikleriyle -> üye done
   canary_minutes sonra, done bir node onu hâlâ çalıştırıyorken: bekleyen node'lardan en çok `wave` tanesini aynı anda ister; hata -> rollout 'failed'
```

## 3. Durum ve nerede yaşadığı

| Durum | Nerede | Not |
|---|---|---|
| Ağ id'si, secret, gossip key, role, name, region, ticket anahtarları, kendi sertifikası, member secret ve anahtar çifti, `peer_transport`, ScyllaDB girişi, gossip'in son incarnation'ı | veritabanı tablosu `site_settings` (tek satır), `site::load` ile önbelleğe alınır | `Transaction` içinde değişir, sonra `site::load`; network secret, gossip key, ticket ve member özel anahtarları, member secret ve ScyllaDB şifresi `site::secrets::seal` ile kilitli yazılır (AES-256-GCM, `site/ARCHITECTURE.tr.md`), `site::load` açar |
| Üyeler, sertifikaları, member secret ve anahtarları | tablo `network_members` | main `join` içinde yazar, secret'ı `seal` ile kilitler ve bir proof'u kontrol etmeden önce `secrets::open` ile açar (`/api/network/key`); `signs_keys`, bir üyenin bu soruyu imzaladığını söyler; node'lar üyeleri `store_join` ile secret olmadan kopyalar |
| Çıkarılmış isimler | tablo `network_removed` | çıkarılmış isim bir daha kabul edilmez; kullanımını imzaladığı anahtar fatura için saklanır |
| Unutulan anahtarlar | tablo `network_forgotten`, `certified` için bellekte | isim yeniden serbesttir, eski anahtarlı bir sertifika hiçbir yerde geçmez |
| Katılım kodları | tablo `network_invites` | yalnızca sırrın SHA-256'sı, kimin için olduğu, bitişi, kimin kullandığı |
| Oyunun home'u, pending/ready, `home_stopped`, `purged` | tablo `games` | `place`, `open_remote`, `sweep_pending`, `stop_remote` |
| Node'daki hesap kopyası, teslim edilen revision | `users` (node) ve `account_deliveries` (main) | `push_user`, `deliver_account`, `store_user`, `store_jam_games`, `store_mail` |
| Rollout'lar | tablolar `rollouts` ve `rollout_members` (migration `113_rollouts.sql`) | yalnız main |
| Hangi sunucular yeni oyun kabul eder | main'de `network_members.takes_games` | `join`, `create` ve `admin_games` yazar, yalnız `place`, `hold`, `default_region` ve `regions` okur; gossip onu hiç değiştirmez, kendi yazmak zorunda kaldığı bir satır ise admin söyleyene kadar yeni oyun kabul etmez |
| Bir üyenin son bir günde nereden cevap verdiği | `network_members.addresses`, her sunucunun kendisinde | gossip yazar (`note_answer`), `write_members` ve gossip'in başlangıcı okur; gossip anahtarının bir işaretini taşır |
| Canlı gossip görünümü | bellek: gossip `State` (loop thread'i) ve `health()` için yayınlanmış kopya | yeniden başlayınca `network_members`'tan kurulur |
| API key -> home adı | bellek: `homes.cpp` içinde `remote_keys`, `homes::load` doldurur | `keys_mutex` korur |
| Kim ağda | bellek: `homes.cpp` içinde `members`; başlangıçta, her katılma ve çıkarmada ve 10 sn'de bir `network_members`'tan | `keys_mutex` korur; biri geri çevrilmeden önce son sözü veritabanı söyler |
| Circuit breaker'lar ve çağrı istatistikleri | bellek: `homes.cpp` içinde `breakers` ve `asking` | `breakers_mutex` korur |
| TCP/QUIC link'leri | bellek: `peers.cpp` içinde `links()` | gerektikçe yeniden kurulur |
| Updating durumu | bellek: `updating.cpp` içinde atomic'ler; `update_path` içindeki dosyalar destekler | `request.json`, `status.json` |
| Take emri | `update_path` içinde `take.json`, `take-state.json` dosyaları | `releases::take` yazar (ve dışarıdaki araç) |
| Release'ler | `releases_path` (`latest.json`, `.sig`, paketler) ve `release_state_path` içindeki dosyalar | bu modül yalnız okur |
| Bu sunucunun kilitli kopyaları | `copies_path` içindeki dosyalar (`<numara>.age`, `.files`, `.json`, `.json.sig`, ve `packs/`) | bu modül yalnız okur, `ansekai-backup` yazar |
| Bunun sunucunun hangi ömrü olduğu | PostgreSQL `site_settings.life` (`224_life.sql`) | `ansekai --after-restore` ve bir taşınmanın geri dönüşünde `deploy/scripts/restore-here.sh` yazar, çalışan bir sunucu asla yazmaz |
| Firewall listesi | `members_path` dosyası, satır başına bir IP | `write_members` bir root program için yazar: adların götürdüğü yerler ve, adı başka yere götürürken bir üyenin son bir günde cevap verdiği yerler |

Bu modülün kullandığı migration'lar (yalnız eklenir; yazılmış olan asla düzenlenmez): bkz. [migration rehberi](../../../guide/tr/backend-migrations/README.md). Bölümlerde görülen adlar: `024_network`, `025_gossip`, `026_regions`, `031_member_certificates`, `033_account_deliveries`, `113_rollouts`, `135_member_keys`, `173_join_codes`, `175_gossip_incarnation`, `218_new_games`.

## 4. Thread'ler ve kilitler

| Thread | Kim başlatır | Ne yapar |
|---|---|---|
| gossip loop | `main.cpp` içinde `gossip::run` çalıştıran `std::jthread` | gossip `State`'in sahibi; durdurulana kadar bloklar |
| gossip `Worker` | `gossip::run` içinde yapılır | veritabanı işi; sonucu loop'a geri postalar |
| `homes::run` | `main.cpp` içinde `std::jthread` | her 10 sn: bekleyenleri tara, hesapları teslim et, silinen oyunları durdur, purge; her 6. turda `refresh_key` ve `write_members` |
| `rollouts::run` | `main.cpp` içinde `std::jthread` | her `rollout_check_seconds` `step` çağırır (yalnız kurulumu bitmiş main'de) |
| TCP peer sunucusu | `main.cpp` içinde `peers::serve_tcp` çalıştıran thread (yalnız `peer_port` 0 değilse) | Tsunagi loop'u; hello ve frame'ler; çağrılar 8 thread'lik havuza gider, kuyruk 4096, bir üye aynı anda 6 thread alır |
| QUIC peer sunucusu | `peers::serve_quic` çalıştıran thread | `peers = &router` ve imzayı denetleyen `member` ile `webtransport::Server` |
| TCP link okuyucusu | her `TcpLink` için bir tane | cevapları okur, promise'leri tamamlar |
| QUIC istemci worker'ı | her `quic::Client` için bir tane | tüm ngtcp2 işi; diğer thread'ler `outbox` ve eventfd kullanır |
| ad arama | `sockets::lookup`, ad başına bir tane, en çok 256 | yalnızca `getaddrinfo`; soran istediğinden uzun beklemez |
| route thread'leri | router, `RouteMode::Blocking` route'lar için | bu modülün tüm route'ları Blocking'dir, veritabanı kullanabilir; release paketi route'u bir stream route'tur, dosyayı blocking havuzu ile okur |
| main tick | `main.cpp` | `updating::refresh(rooms::running())` |

Kilitler ve kurallar:

- Gossip `State` yalnız loop thread'inindir. Diğer thread'ler `loop.post` yapar veya `health()`'i `shared_mutex` altında okur. Loop'u asla bloklama; veritabanı `Worker`'a, adlar `sockets::lookup`'a gider.
- `homes.cpp`: `keys_mutex` (uzak key'ler, üyeler), `breakers_mutex` (breaker'lar). İkisi de yalnızca bir map'e bakmak için tutulur, bir çağrı ya da sorgu boyunca asla. Her thread'in kendi libcurl handle'ı vardır (`thread_local`).
- `peers.cpp`: bir `TcpLink`'in iki kilidi vardır. Süreli olan `writing_` sayaç ve soket yazımı içindir (mühürleme ve yazma birlikte kalır), `mutex_` kimin cevap beklediği içindir; `mutex_`'i tutarken asla yazma. `links()`'in mutex'i bir bağlantı açılırken ya da biterken hiç tutulmaz. TCP sunucusunun `connections` map'ine yalnız loop thread'i dokunur. Loop kodu veritabanına dokunmaz (`known_key` yalnız gossip okur).
- `quic_client.cpp`: `streams` ve ngtcp2 nesneleri yalnız worker'ındır; `outbox` istemci mutex'i altındadır.
- `updating.cpp`: durum için atomic'ler, ticker ile `set_deadline` arasında `request.json` için `file_mutex`.
- Veritabanı isteyen her thread `db::thread_connection()` kullanır; bağlantı asla paylaşılmaz.

## 5. Nasıl bozulur, nasıl toparlanır

- **Bir üye ölür**: gossip önce suspect, `kSuspectTimeout` (5 sn) sonra dead işaretler. Her 5. turda ölü üyeye dönmüş olabilir diye yine ping atar. Yeniden başlayan üye, önceden yazdığı incarnation'ın üstünden ya da daha yüksekse şimdiki ms'den devam eder; eski haber de önceden ileri olan bir saat de kazanmaz. Bizim hakkımızdaki yanlış "suspect" onun bir üstüne çıkılarak çürütülür; saatin çok üstündeki bir numarada da, o bizim numaramızsa ya da kendi imzamızı taşıyorsa.
- **Bir çağrı başarısız olur**: `peers::call`, üyenin onu almış olup olamayacağını söyler (`Missed`); başarısız üye 10 sn dinlenir (`kRestAfterFailure`) ve çağrılarını HTTP üstlenir, bu çağrılar dinlenmeyi uzatmaz. Ağ QUIC üzerinden çağrı yaparken 1.18'deki bir üye HTTP alır. Varmış olabilecek bir değişiklik yeniden gönderilmez, sahibi `node_down` görür. `homes::call_member` 3 hatadan sonra breaker'ını 10 sn açar, ondan sonra bir çağrı cevap alana kadar her tek hatada yeniden açar ve aynı anda 16 çağrıya izin verir; açıkken çağrı yapmadan 503 `node_down` döner.
- **Bir üye okumayı bırakır ya da arada bir bayt alır**: 5 sn hiçbir şey ilerlemezse ya da çağrının süresi biterse yazma vazgeçer; bağlantı biter ve sonraki çağrılar HTTP'den gider.
- **Bir ad sunucusu cevap vermez**: çağrılar en çok 3 sn bekler, üyelerin adresleri güvenlik duvarı listesinde kalır, gossip yeniden dener.
- **Bir üye taşınır ya da adı bir süre başka birine götürür**: cevap verdiği yerde kalır. Bu sunucu ondan 30 sn hiçbir şey duymazsa adı 20 sn'de bir aranır ve her adresi, son bir günde cevap verdikleriyle birlikte, kullanılanın yanında bir ping alır; imzalı cevap veren onun yerine geçer. Yeniden başlatmadan 90 sn içinde bulunur, ona ancak önce bu sunucu yazınca ulaşılabiliyorsa bile (`find_members`, `try_address`, `settle`).
- **Geri getirilmiş bir sunucunun eski makinesi yeniden başlar**: kendi adında daha sonraki ömrü, bir main ise daha sonraki kağıdı duyar ve durur, hiç durmadıysa bir dakika içinde. Adı hiçbir yere, ya da hâlâ kendisine götürüyorsa çalışır: `deploy/restore.sh` sahibine önceden onun kapalı olup olmadığını sorar.
- **Bir sunucu yeni oyun kabul etmez**: bölgesinin diğerleri alır. Hiçbiri kalmadıysa bölge kapalıdır (409 `region_closed`), hiçbir yerde kalmadıysa hepsi (409 `new_games_closed`). Orada yaşayanlar sürer.
- **Admin bir üyeyi çıkarır**: commit'ten itibaren `call_member` ona hiçbir şey göndermez, onun için ticket yapılmaz ve kimse oraya yönlendirilmez; bağlantıları bir saniye içinde kapanır. Oyunları `down` kalır.
- **Oyun açılamadı**: `pending` kalır; 10 sn'lik iş tekrar dener; 2 dakika sonra silinir ve home'a bırakması söylenir. `node_create` `ON CONFLICT DO NOTHING` kullanır, yani kaybolmuş cevaptan sonra tekrar güvenlidir.
- **Node bir hesap değişikliğini kaçırdı**: `account_deliveries.revision`, `users.account_revision`'dan eskidir; sonraki iş turu tekrar teslim eder. Eski sürümdeki bir node hesabı alır ama game jam ya da mail limitlerini bildiğini söylemez: hesabın böyle bir limiti varsa teslim edilmemiş sayılır ve her turda yeniden gider, böylece node güncellenince onları duyar.
- **Node anahtarlar değişirken kapalıydı**: yeni anahtarları yaklaşık bir dakika içinde `refresh_key` ile alır; eski gossip key 2 dakika daha paketleri açar (`kOldKeyFor`).
- **Rollout başarısız olur**: 404 cevaplayan (eski build) veya `failed`, `held`, `nothing` bildiren node rollout'u başarısız yapar; sürümün yalnızca dosyalarına sahip olan (cevabındaki `system`) ve kurulumu 30 saatte bitmeyen node da; admin o node'u retry veya skip yapana ya da node release'e kendi başına ulaşana kadar (`unblock`) istek durur. Daha yeni release rollout'un yerini alır.
- **Güncellenirken sunucu yeniden başlar**: `request.json` her tick'te tekrar okunur; istek kalkınca `status.json` silinir.
- **Katılırken main cevap vermez ya da başka bir şey cevap verir**: `502 main_unreachable`; main onunla bir üye yapmadıkça kod geçerli kalır, sunucu yine de başlar, kurulum sayfası tekrar deneyebilir.
- **Bilinmesi gereken sessiz hatalar**: `updating::write_file` sessizce başarısız olur; main kapalıyken `refresh_key` sessizce döner.

## 6. Güvenlik sınırları

Neye güvenir:

- Tek bir katılma için, hash'iyle aranan bir katılım koduna (`ansekai-join:...`). Yalnızca release indirme için network key'e (`ansekai-net:...`, sabit zamanlı karşılaştırma). Gossip MAC'leri için gossip key'e; ayrıca TCP peer anahtarlarının girdisi olarak.
- Sertifikalar için güven kökü olarak **main'in ticket açık anahtarına**. Yeni bir sunucu onu katılım kodundan, yani adminden alır: bir cevabın söylediği hiçbir şeye bununla doğrulanmadan güvenilmez (`join_main`, `store_join`).
- Bir adres hiçbir şeyi kanıtlamaz: ne DNS'in verdiği ne de imzalı bir paketin geldiği, çünkü o paket her yerden yeniden gönderilebilir. Yalnız tam o adrese giden bir ping'in cevabı sayılır (`note_answer`), o da şimdiki gossip anahtarı altında; böylece çıkarılan bir sunucunun hiçbir adresi açık kalmaz.
- İsimler yalnız gerçek alan adı olarak gelir (`allowed_address`), çünkü bir IP el değiştirebilir; `insecure_network` bunu geliştirici makineleri için gevşetir.

Neyi kontrol eder:

- Gossip: biçim okunabilir mi, MAC (güncel veya eski anahtar), replay belleği, JSON şekli, 60 sn zaman sapması, üye anahtarıyla imza (biçim 2), bilinmeyen üye veya değişen role/region için sertifika, üyenin kendi build bilgisi yalnız kendisinden, "down" iddiası için 30 sn içinde iki suçlayan, başkasının ilettiği "alive" için üyenin kendi damgası. Başka türde bir alan eksik sayılır; okunamayan bir paket kaybolur, başka bir şey olmaz.
- Katılma: kullanılmamış, bir saatten genç ve bu isim için olan bir kod, yalnızca main üzerinde; alınmış ya da çıkarılmış bir isim, kod ne olursa olsun reddedilir. Yalnızca gossip'in getirdiği, burada sırrı olmayan bir isim alınmış sayılmaz.
- Anahtar istekleri: member secret ile network, name ve zaman üzerinde HMAC proof (60 sn) ve aynısı üzerinde member key ile imza; yeni member key eski key ile imzalanmalı; çıkarılmış isimler reddedilir. Unutulan bir üyenin anahtarı hiçbir şeyi açmaz. Soru node'un bildiği kağıdı taşır, eski bir main onunla biter; bir kağıt bilen node yalnızca o kağıdın anahtarının imzaladığı cevabı kabul eder.
- Ticket'lar: imza (bu sunucunun bildiği kağıdın, yoksa ticket anahtarının), süre, üye hash'i, amaç; bir `t2` hiçbir `t3` route'unu açmaz. Yalnız `/api/storage/file` adresinde ticket alabilir ve panelin onun için aldığı ticket bir insanın sormadığını söyler: bir oyunun mail sayfasını açmaz ve oyuncuların e-postalarını göstermez. Oyun id'leri `is_uuid`'den geçer. Üye route'ları kendilerini gizlemek için 403 değil 404 döner.
- Peers TCP: 60 sn zaman penceresiyle imzalı hello, X25519 anahtar değişimi, yön başına anahtarlar, nonce olarak sayaçlar, 32 MiB'a kadar frame, hello yapmamış en çok 256 bağlantı, hello için 5 sn, bir üyenin 16 bağlantısı ve okumadığı 64 MiB cevap; çıkarılan ya da yeni anahtarı olan bir üye eski bağlantılarını kaybeder.
- Üyelerin cevapları: her transport'ta en çok 32 MiB. Panelin bir node'dan aldığı JSON ya da bir dosyanın baytlarıdır; `nosniff` ve hiçbir şeyin çalışmasına izin vermeyen bir politikayla, node'un başlıkları ve yönlendirmeleri olmadan.
- Peers QUIC: her çağrı üyesinin adıyla ve ağ, ad ve bu TLS bağlantısından dışa verilen gizli bir değer üzerindeki Ed25519 imzasıyla başlar; gossip'in bildiği anahtarla doğrulanır. Ondan önce en çok 64 KiB tutulur, 5 sn; bağlantı başına 32 MiB çağrı, adres başına 256 bağlantı.
- Release paketi: network key başlığı, sıkı isim regex'i `ansekai-[A-Za-z0-9._-]+\.tar\.gz`, `..` yok. Modül release'e güvenmez: kurucu imzaları kendi root anahtarıyla doğrular, sunucu kendisi hiçbir şey kurmaz.
- Admin route'ları: `site::admin_of`, yoksa 404.

Bir sunucuya girildiğinde: `admin_remove` onu çıkarır, `admin_renew` her üyeyi tutar; ikisi de yeni bir gossip key ve yeni bir network secret yapar, bunlar diğer node'lara hemen ulaşır. Admin, katılan her sunucuyu duyar.

## 7. Performans sınırları

| Sınır | Değer |
|---|---|
| Gossip ping | üye başına saniyede 1; paket en çok 1400 bayt |
| Tüm liste sync | her 30 sn bir üyeye |
| Replay belleği | en çok 200000 paket |
| Üye başına havadaki çağrı | 16 (`kMaxInFlight`); bir çağrı için bütün yollarıyla 15 sn, bağlanma 3 sn |
| TCP frame | en çok 32 MiB, üstündeki cevap 507 `answer_too_large`; sunucu havuzu 8 thread, kuyruk 4096, bir üye için 1024'ü ve 6 thread |
| QUIC cevabı | en çok 32 MiB, üstünde 507 `answer_too_large`; en çok 64 MiB çağrı bekler; stream başına akış penceresi 16 MiB; boşta 30 sn |
| Release paketi okuma | 256 KiB parçalar, akıtılır |
| Rollout | `wave` 1 ile 50; `canaryMinutes` 0 ile 10080 |
| Bekleyen oyun | her 10 sn denenir, 2 dakikada bırakılır |
| Silinen oyun verisi | 60 gün sonra purge |

`protocol::sending()` her çağrıda tüm gossip health map'ini kopyalar; sıkı bir döngüde çağırma. `write_members` bütün üyeleri aynı anda arar ve en çok 3 sn bekler; istek yolunda değil 10 sn'lik işte çalışır.

## 8. Nasıl test edilir

[`backend/tests/members_test.cpp`](../../tests/members_test.cpp) birim testleridir: zamanında biten yazma, okuma ve bağlantılar, bir cevabın sınırı, bir üyenin dinlenmesi, sertifikalar, açık kalan adresler ve bir üyenin cevap verdiği adresler. [`backend/tests/e2e/members.py`](../../tests/e2e/members.py) bir üyeyi kendisi oynar, yanlış cevap verir, yanlış okur ve yanlış konuşur, sonra onu çıkarır; `test_member_addresses` paketlerini başka bir adresten yeniden gönderir ve aktarır. [`backend/tests/e2e/new_games.py`](../../tests/e2e/new_games.py) sunucuları kapatıp açar, bir oyun tam o anda oluşturulurken de. Geri kalanı uçtan uca [`backend/tests/e2e/network.py`](../../tests/e2e/network.py) ile test edilir; bu dosya bir main ve node'lar başlatır. Test fonksiyonları: `test_network` (katılım kodları, katılma, gossip, sertifikalar, çıkarma), `test_databases`, `test_scylla_login`, `test_updates`, `test_peer_transports`, `test_peer_strangers`, `test_room_network`, `test_homes`, `test_quotas`, `test_member_keys`, `test_gossip_attacks` (sahte paketler), `test_main_moves` (main'in adı başka yere götürür ve main başka bir adreste geri gelir), `test_delete_games`, `test_holds`, `test_releases`, `test_rollouts`. Ağdan söz eden diğer suite'ler (tek tek kontrol edilmedi): `faults.py`, `latency.py`, `operations.py`, `alerts.py`, `connections.py`, `website.py` ve `fuzz.py` (`backend/tests/e2e` altında). `backend/tests/fuzz` içindeki fuzzer'lar bu modülü kapsamaz (HTTP, WebSocket, wire, Luau, fizik, world kapsar). Okuma: [backend-tests bölüm 4](../../../guide/tr/backend-tests/part-4.md#ansekaibackendtestse2enetworkpy--üyeler-gossip-sunucular-arası-odalar-kotalar-holdlar-sürümler-rolloutlar) ve [testlerin mimarisi](../../tests/ARCHITECTURE.tr.md).

## 9. Nasıl eklenir veya değiştirilir

1. **Yeni üyeden üyeye route (main bir node'u çağırır)**: `homes.cpp` içinde `node_stop` gibi bir handler yaz: `read_member_ticket(request, "amac")` ile ticket oku, role'ün `node` olduğunu kontrol et, id'leri `is_uuid` ile doğrula, işi yap, `{}` dön. `homes::add_routes` içinde `RouteMode::Blocking` olarak kaydet. Main'de `call_member` ve aynı amaçlı `member_ticket` ile çağır.
2. **Yeni admin eylemi**: `network.cpp` içinde `if (!site::admin_of(request)) return error_response(404, "not_found");` ile başlayan handler; `add_routes` içinde kaydet. Anahtar değiştiriyorsa `site::load(database)` ve `push_keys(database)` ile bitir.
3. **Üyenin kendisi hakkında söylediğine yeni alan (gossip)**: `Health`, `Member`, `Update`, `update_json`, `parse_update`, `self_update`, `apply` ve `publish`'e ekle. Eski üyeler bilinmeyen anahtarları yok sayar.
4. **Yeni transport**: `Transport`'a değer ekle, `name_of`, `transport_from`, `transports_json`'u genişlet, `counters`'ı büyüt, `peers::call`'a dal ekle, admin listesini ve `admin_transport` doğrulamasını güncelle.
5. **Biçim numarasını değiştir** (iki release kuralı): birinci release yalnız `kNewest`'i artırır; ikinci release eski biçim bırakılabilecekse `kOldest`'i artırır.
6. **Yeni sertifika alanı**: `certify` ve `certified`'ı birlikte değiştir, eski imzalı metni aynen koru, yeni alanı ikinci bir imzayla imzala (`keySignature` gibi), `certify_members` eski kartları yeniden imzalasın.
7. **Yeni rollout eylemi**: `admin_change`'e dal ekle; yeni durum gerekiyorsa YENİ bir migration ekle (`113_rollouts.sql`'i asla düzenleme) ve `step` içinde ele al.
8. **Yerleştirme kuralları**: `homes::place` içindeki SQL'i ve döngüyü düzenle, oyun yazılırken hâlâ geçerli olması gereken bir kuralsa `hold`'u da; "bu sunucu ve hayatta duyulan üyeler önce gelir" kuralını koru.
9. **Ayar**: gossip sabitleri `gossip.cpp`'nin başında; QUIC sınırları `quic_client.cpp`'nin başında; breaker sabitleri `homes.cpp` içinde. `kAckTimeout`'u `kProbePeriod`'dan çok küçük tut.
10. Değişiklikten sonra `CHANGELOG.md`'de Unreleased altına bir satır ekle ve network e2e suite'ini çalıştır (deploy dosyası değiştiyse `deploy/test/run.sh` de).

Her bölüm dosyasında ayrıca dosya başına tuzakları anlatan "Dikkat edilmesi gerekenler" var.
