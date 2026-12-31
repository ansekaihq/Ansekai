# 2. Büyük resim

Kaynaklar: [README.md](../../../README.md), [docs/cluster.md](../../../docs/cluster.md), [backend/ARCHITECTURE.md](../../../backend/ARCHITECTURE.md), [deploy/README.md](../../../deploy/README.md), Tsunagi, Kura, Docs, Sasayaki ve Inkpop README'leri.

## Önce bir şehir

Rehberin geri kalanında bu resmi aklında tut.

| Şehirde | Ansekai'de |
| --- | --- |
| Yollar ve dağıtım kamyonları | **Tsunagi**: ağ ve disk üzerinde baytları taşır |
| Raflı bir depo | **Kura**: dosyaları bir diskte "nesne" olarak saklar |
| Herkesi tanıyan ve belge veren belediye | **Ana sunucu** (main). Site ve panel de onda |
| Başka şehirlerdeki şubeler | **Düğüm sunucular** (node), her biri bir bölgede |
| Dükkânının ömür boyu kayıtlı olduğu şube | Bir oyunun **home**'u (evi) |
| Şubelerin her saniye birbirini arayıp "yaşıyor musun?" demesi | **Gossip** (dedikodu) |
| Dükkân müdürünün odası (bir web sayfası) | **Panel** |
| Müşterinin dükkânı aramasını sağlayan telefon uygulaması | Oyunun içindeki bir **SDK** |
| Basılı kılavuz | **Docs** |

Şimdi gerçeği.

## Resim 1: her parça ve nasıl bağlanırlar

```
  OYUN YAPAN (geliştirici)                              OYUNCU
  tarayıcı kullanır                                     Godot / Unity / web / C++ ile yapılmış oyun kullanır
        |                                                  |
        v                                                  v
 +--------------+                                +----------------------+
 | Panel        |                                | Oyunun içinde bir    |
 | (Next.js,    |                                | SDK: native, web,    |
 |  frontend/)  |                                | Godot, Unity         |
 +------+-------+                                +----------+-----------+
        | /api/* (yönlendirilir)                            | HTTPS, WebSocket, WebTransport, TCP, UDP
        v                                                   v
 +--------------------------------------------------------------------------+
 |  ANSEKAI SUNUCUSU   ("ansekai" adlı tek bir C++ programı, backend/)      |
 |                                                                          |
 |   http, tls, webtransport, link   <- veri alma yolları                   |
 |   players, auth, data, realtime, storage, cache, content   <- özellikler |
 |   plugins, loops, rooms, worlds, kumi   <- geliştirici kodunu (Luau) işletir |
 |   billing, usage, limits, site, mail, mcp, oauth   <- hizmeti işletir    |
 |   game_mail   <- oyunların mailleri, kendi hesaplarından ya da bizden    |
 |   network   <- diğer Ansekai sunucularıyla konuşur                       |
 +--------+-----------------+----------------------+------------------------+
          | üstüne kurulu   | üstüne kurulu        | şuraya saklar
          v                 v                      v
   +-------------+   +--------------+     +--------------------+   +-----------+
   | Tsunagi     |   | Kura         |     | PostgreSQL         |   | ScyllaDB  |
   | ağ ve dosya |   | nesne deposu |     | hesaplar, oyuncular|   | bir ağın  |
   | motoru      |   | (dosyalar,   |     | kayıtlar, oda      |   | kullanımı |
   | (io_uring)  |   |  disk cache) |     | satırları          |   | ve logları|
   +-------------+   +--------------+     +--------------------+   +-----------+

 Sunucudan ayrı:  Docs sitesi (Docs/)  Sasayaki (yapay zeka modeli, Python)  Inkpop (örnek oyun)
```

Resme notlar, hepsi kodda kontrol edildi:

- Panel oyunun verisiyle doğrudan konuşmaz. `frontend/ARCHITECTURE.md`'den: C++ backend panelin çağırdığı "tek şeydir". Tarayıcı Next.js ile konuşur, `/api/*` backend'e yönlendirilir (README, "Run").
- Sunucu tek bir programdır. `backend/CMakeLists.txt` bir `ansekai_core` kütüphanesi (`main.cpp` hariç `src/*.cpp` hepsi) ve `ansekai` çalıştırılabilir dosyasını (`src/main.cpp`) derler. `main.cpp` "sadece bağlar": modülleri ve thread'leri başlatır (`backend/ARCHITECTURE.md`).
- ScyllaDB isteğe bağlıdır. Onsuz bir ağda sunucular hesapların ne kullandığını main üzerinden paylaşır, loglar da oyunun home'unda kalır.

## Neden beş veri gönderme yolu?

Bir oyun istemcisi sunucuya beş yolla ulaşabilir. Her birinin nedeni `docs/rooms.md`, `native/PROTOCOL.md` ve modül rehberlerinden:

| Yol | Tek satırda | Neden var |
| --- | --- | --- |
| **HTTP** | Soru sor, cevap al, bitti | Basit, her yerde çalışır. Çoğu çağrı bununla yapılır |
| **WebSocket** | Açık kalan bir telefon hattı, iki taraf da konuşabilir | Sunucunun haber itmesini sağlar (Realtime Database değişikliği, oda mesajı) |
| **WebTransport** | WebSocket gibi ama QUIC üstünde (UDP tabanlı daha yeni bir taşıma), "kayıplı" datagram da gönderebilir | Tarayıcılar için hızlı. Sunucu ona HTTP/3 verir (`backend/src/webtransport`) |
| **TCP** ("link", **Self** protokolü) | Sunucunun kendi mühürlü paketleriyle düz güvenilir akış | Düşük gecikme isteyen native oyunlar için |
| **UDP** (o da Self protokolü) | Teslim sözü olmayan ama çok hızlı paketler | Eski bir konumun değersiz olduğu hızlı oyunlar için |

TCP ve UDP için sunucu önce güvenli bir HTTPS çağrısıyla istemciye bir gizli anahtar verir, sonra iki taraf da her paketi onunla şifreler (`backend/src/link/ARCHITECTURE.md`, `native/PROTOCOL.md`). Tarayıcı ham TCP ya da UDP açamaz, o yüzden web SDK tarayıcı kiplerine geri düşer.

## Resim 2: tek sunucu sürecinin içi

`./backend/build/ansekai` çalıştırınca tek bir süreç (process) başlar. Birçok thread'i vardır (aynı anda çalışan işçiler). `backend/ARCHITECTURE.md`'den:

```
 ana thread: HTTP sunucusunu çalıştırır (içinde Tsunagi loop'ları)
 thread'ler: watchdog     (systemd'ye "yaşıyorum" der)
             link         (TCP/UDP oyun paketleri)
             webtransport (QUIC, başlayabildiyse)
             peers_tcp, peers_quic  (diğer sunuculardan gelen çağrılar)
             gossip       (diğer sunuculara "yaşıyorum" der)
             billing, mail, oyun mailleri, alerts, metrics, status, telegram ...
             rooms, remote_data, watch   (odalar ve veri kopyaları)
             files, cache (artık hiçbir şeyin ihtiyaç duymadığını siler, Kura depolarını küçültür)
             ticker       (5 saniyede bir: sayaçları kaydet)
             signal       (SIGTERM'i bekler, sonra her şeyi düzgünce durdurur)
 her biri gerektiğinde kendi veritabanı bağlantısını kullanır
```

Başlatma ve durdurma sırası `backend/ARCHITECTURE.md`'dedir. Kısaca: ayarları oku, PostgreSQL'e bağlan ve migration'ları çalıştır (tabloları oluşturan ya da değiştiren betikler), Kura depolarını aç, ağ parçalarını başlat, sonra `server.run()` içinde bekle. Durdururken (SIGTERM) odalara kapanmak için 20 saniye verilir, sayaçlar ve yoldaki maillerin durumu yazılır ve süreç çıkar.

## Main, node ve home: sunucu ağı

Tek sunucu her şeyi çalıştırabilir. Tek makine yetmeyince sunucular bir **ağ**da birleşir. `docs/cluster.md`'den:

- **Her oyun tam olarak bir sunucuda yaşar**, onun **home**'unda. Oyuncuları, kayıtları, dosyaları, eklentileri ve döngüleri yalnızca orada durur. Bu bilerek böyle: canlı bir oyunu birçok sunucuya kopyalamak yavaş olur ve hiç tam eşit kalmaz.
- **Main** ilk sunucudur. Site, panel, hesaplar ve "oyunların listesi" onda. Başka her düğüm gibi oyun da tutabilir.
- **Node** başka her sunucudur. Sadece oyun çalıştırır. Sitenin her sayfası node'da 404 döner.
- İkisine birden ağın **üyesi** (member) denir.

```
                        +---------------------------+
   geliştiricinin       |  MAIN  (example.com)      |  site, panel, admin,
   tarayıcısı --------->|  PostgreSQL: hesaplar,    |  hesaplar, planlar,
                        |  oyun listesi, ağ anahtarı|  "oyun -> home" listesi
                        +---+----------+-----------+
          imzalı çağrılar   |          | UDP ile gossip (port 4004)
          HTTPS/QUIC        |          |  "n1 yaşıyor", "n2 X, Y oyunlarını tutuyor"
                 +----------+--+    +--+-------------+
                 | NODE n1     |    | NODE n2        |   ... istediğin kadar
                 | bölge       |    | bölge          |
                 | Europe      |    | Asia           |
                 | A, B        |    | C oyununun     |
                 | oyunlarının |    | home'u         |
                 | home'u      |    |                |
                 +-------------+    +----------------+
        A oyununun oyuncusu  ---->  n1 ile konuşur (GET /api/network/home ile bulunur)
```

Önemli kurallar (`docs/cluster.md`'den):

1. **Kimse oy kullanmaz.** Her bilginin bir sahibi var ve onu sadece sahibi duyurur. Bir sunucu "X ve Y oyunlarını tutuyorum" der. Onun adına kimse konuşmaz.
2. **Bir oyun asla taşınmaz.** Bölgesi ve home'u ömür boyudur.
3. **Panel her zaman main üzerinde açılır.** Bir node'daki oyunun verisi gerekince main isteği kısa bir **service ticket** ile iletir ("M üyesindeki G oyununda U kullanıcısı, T zamanına kadar").
4. **Yeni üyeyi sadece main kabul eder.** Yeni bir node, adminin onun için yaptığı, bir kez ve bir saat geçerli bir **katılım kodu** gösterir; main ona bir **sertifika** imzalar. Kod main'in anahtarını da taşır, böylece node kime güveneceğini bilir.
5. **Bir node ölürse hiçbir şey taşınmaz.** Panel onun oyunları için "Bu node'da bir sorun var, üzerinde çalışıyoruz" gösterir. Node dönünce oyunlar da döner.
6. **Main ölürse** diğer üyeler tanık olduktan sonra bir **standby main** yerini alabilir (yarıdan fazlası main'e 30 saniye ulaşamamalı). Sonra alan adının DNS kaydını kendine yönlendirir. (Bu `docs/cluster.md` içindeki plandır; ne kadarının yapıldığı için o dosyayı oku.)

### Gossip

Her saniye her sunucu rastgele bir üyeye UDP ile ping atar. Cevap yoksa birkaç başkasından denemesini ister, böylece tek bir kötü ağ bağlantısı bir sunucuyu ölü saydırmaz. Haberler ("n4 katıldı", "n2 gitti", "n1 X, Y, Z oyunlarını tutuyor") bu küçük paketlerin içinde yolculuk eder. Paketler iki kez imzalanır (ağın paylaştığı bir anahtar ve paketi gönderen üyenin anahtarı). Bu tasarıma SWIM denir, Consul ve Cassandra'nın kullandığı fikirle aynıdır (`docs/cluster.md`).

## Veri nerede yaşar

`docs/cluster.md`, "Where data lives" bölümünden:

| Yer | Ne tutar |
| --- | --- |
| **Main'deki PostgreSQL** | Geliştirici hesapları ve oturumları, planlar ve faturalama, oyunların listesi (id, ad, sahip, anahtar, bölge, home), site ayarları, ağ üyeleri |
| **Her node'daki PostgreSQL (ve main kendi oyunları için)** | Oyuncular, oyuncu oturumları, Player Data, Realtime Database, modül ayarları, kullanım sayaçları |
| **Her sunucuda Kura** | Storage dosyaları ve Cache'in disk kısmı. Varsayılan klasörler: `backend/storage` ve `backend/cache` (README) |
| **Bellek** | Cache'in bellek kısmı, TCP ve UDP link oturumları, çalışan odalar ve döngüler, henüz kaydedilmemiş sayaçlar |
| **ScyllaDB (her sunucuda ortak, onu kullanan bir ağda)** | Her sunucudaki her hesabın kullanımı, fatura ayları, eklenti ve döngü logları (30 gün) |

Kısaca: main "hesap -> oyunlar" ve "oyun -> home" bilgisini bilir. Home oyunun geri kalan her şeyini tutar.

## Resim 3: bir sunucu nasıl kurulur

`deploy/README.md`'den. Bilgisayarından tek komut bütün bir sunucuyu kurar:

```
bilgisayarın:  Ansekai/deploy/push.sh root@203.0.113.10 --domain play.example.com --email you@example.com ...
      |  kodu SSH ile kopyalar, sunucuda install.sh çalıştırır
      v
 sunucu:      Caddy  (80/443 portları, Let's Encrypt'ten sertifika alır)
                |-- /api  --> ansekai backend   (port 4000)
                |-- site  --> panel (Next.js)   (port 3000)
                |-- docs  --> Docs sitesi       (port 3001, isteğe bağlı)
              oyun istemcileri ayrıca şuralara ulaşır:  4443 (HTTPS + WebTransport), 4001 (TCP), 4002 (UDP)
              bir ağın sunucuları birbirine ulaşır:  4004/udp (gossip), 4006 (üye çağrıları)
              PostgreSQL, systemd servisleri (ansekai-backend, ansekai-panel, ansekai-docs ...)
```

Deploy README'nin dediği gibi Debian 13 ya da Ubuntu 26.04, Linux 6.0 ya da yenisi.

## Küçük parçalar, tek tek

### Tsunagi: motor

Sadece Linux, C++23. **io_uring** kullanır: işletim sisteminden birçok ağ ve disk işini bir seferde istemenin ve biten işleri sonra duymanın bir Linux yolu; çok az "sistem çağrısı" ile (işletim sisteminden bir şey istemek için çaldığın kapılar). Bir **Loop**, bir io_uring halkası olan bir thread'dir. TCP, UDP, zamanlayıcı ve dosya işlerini yapar (`Tsunagi/README.md`). API callback tabanlıdır: bir iş başlatırsın ve çekirdek bitirince çalışacak bir fonksiyon verirsin. Ansekai'nin HTTP sunucusu, WebSocket'i, TLS'i ve soketleri onun üstüne kurulu. Kura da öyle.

### Kura: nesne deposu

Tek bir diskte S3 benzeri bir depo: nesne kovaları (bucket), put, aralıklı get, head, delete, önek ile liste, parçalı yükleme. Bir yazma ancak diske ulaşınca onaylanır ve çöken depo son biten yazmada yeniden açılır. Okunan her bayt bir sağlama toplamıyla kontrol edilir (`Kura/README.md`). Ansekai onu Storage dosyaları ve Cache'in disk kısmı için kullanır.

### Panel ve site (frontend)

Next.js. Açılış sayfası, giriş, oyunların panosu (her özellik için bir sayfa: Auth, Data, Realtime, Plugins, Rooms, Storage, Cache, Content, Worlds, Loops, SDK, Settings, Stats), admin tarafı ve kurulum sihirbazı. Panelde ayrıca **Kumi** denen görsel bir betik editörü var: blokları ve çizgileri çizersin, o da Luau koduna çevirir (`backend/src/kumi/ARCHITECTURE.md`). Sunucu sadece Luau'yu çalıştırır.

### SDK'lar

Bir oyunun içine koyduğu kütüphaneler. Hepsi `SDKs/native/PROTOCOL.md` içinde yazılı tek bir **protokolü** konuşur ("protokolde bir değişiklik önce bu sayfayı değiştirir"):

- **native**: C API'li C++20 çekirdek. Windows, macOS, Linux, Android, iOS. İçinde TLS (Mbed TLS) var.
- **web**: tarayıcılar ve Node için, bağımlılığı yok.
- **godot**: native SDK'yı saran bir Godot GDExtension'ı.
- **unity**: C#, native SDK'yı sarar, WebGL derlemelerinde web SDK'yı kullanır.
- **cli**: `npx ansekai push` bir deponun Luau'sunu bir oyuna koyar. Ansekai reposunun içinde durur.

### Docs

Dokümantasyon sayfalarını gösteren bir Next.js sitesi. Kendi içeriği yoktur: sayfalar Ansekai'nin admin tarafındaki **Docs** sekmesinde yazılır, backend'de saklanır ve site onları `/api/docs` adresinden çeker (10 saniye önbellek) (`Docs/README.md`).

### Sasayaki

Luau için bir kod tamamlama modeli: yaklaşık 47M parametre, Llama biçimli, yalnızca Lua ve Luau ile eğitilmiş. Tek tek çalıştırdığın Python betikleridir (`collect.py`, `tokenizer.py`, `prepare.py`, `train.py`, `evaluate.py`, `export.py`). Sunucu değildir. Ansekai klasöründe yapılan bir aramada onu çağıran kod bulunmadı, yani bugün ayrı bir projedir.

### Inkpop

Ansekai üstünde Godot 4.7 ile yapılmış, telefonlar için bir çiz-tahmin et oyunu. Bir oyuncu çizer, diğerleri sohbette tahmin eder, üç tur bir oyun yapar. Sunucu kodu Luau'dur (`server/sketch.luau` bir oda, `server/lobby.luau` bir eklenti), CLI ile yollanır. Bir sonraki dosyadaki örnek odur.

## Sırada

[03-a-request-from-start-to-finish.md](03-a-request-from-start-to-finish.md) tek bir oyuncu eylemini bütün bunların içinden takip eder.
