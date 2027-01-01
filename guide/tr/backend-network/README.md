# backend-network: modül dizini

`Ansekai/backend/src/network` ve `Ansekai/backend/include/ansekai/network` için okuma yardımı. İngilizce sürüm: [../../en/backend-network/README.md](../../en/backend-network/README.md). Modülün tasarımı [ARCHITECTURE.tr.md](../../../backend/src/network/ARCHITECTURE.tr.md) dosyasında.

## Bu modül nedir

**Ansekai** bir oyun backend'idir: oyun istemcilerinin konuştuğu tek bir C++ sunucu programı ve oyun yapımcıları için bir web paneli. **Tsunagi** üzerine kuruludur; Tsunagi bu projenin io_uring ağ motorudur (event loop, UDP/TCP soketleri ve timer veren bir C++ kütüphanesi).

Bir Ansekai kurulumu bir **server**'dır (sunucu). Birkaç sunucu bir **network** (ağ) olarak birleştirilebilir. Bir ağda tam olarak bir **main** (admin paneli, ana veritabanı ve bir şeyleri imzalayan özel anahtar bulunan sunucu) ve istediğin kadar **node** (ek sunucu, genelde başka ülkelerde) olur. İkisine birden **member** (üye) denir. Her üyenin bir **name**'i (`eu-1.example.com` gibi bir alan adı) ve bir **region**'ı (`Europe` gibi bir etiket) vardır. Her oyun ömür boyu tek bir üyede yaşar: onun **home**'u. **Room**, canlı bir oyun oturumudur.

`backend-network`, birkaç sunucunun tek ürün gibi davranmasını sağlayan koddur. Yedi iş yapar:

1. **Gossip** (`gossip.cpp`): her üye diğerlerine küçük UDP ping'leri yollar; kimin hayatta olduğunu, hangi sürümü çalıştırdığını ve güncelleniyor mu diye öğrenir (SWIM tarzı: ping, yardımcılara sor, şüphe, ölü).
2. **Homes** (`homes.cpp`): yeni oyunun hangi üyede yaşayacağını seçer, kısa ömürlü **ticket** imzalar (main'in panelinin bir node üzerinde iş yapmasına izin veren imzalı metin), panel isteklerini oyunun home'una iletir, yanlış sunucuya gelen oyun istemcilerini yönlendirir (HTTP 421) ve main'in arka plan işlerini yürütür (bekleyen oyunları tekrar dene, hesap değişikliklerini node'lara it, silinen oyunları durdur).
3. **Üyelik** (`network.cpp`): yeni sunucunun ağa nasıl katıldığı, main'in her üye için **certificate** (imzalı üye kartı) imzalaması, ortak anahtarların yenilenmesi, üyenin çıkarılması, her sunucunun hangi veritabanlarına ulaştığı, ScyllaDB girişi ve ağ sayfasının admin route'ları.
4. **Peers** (`peers.cpp`, `quic_client.cpp`): üyeler arasındaki hızlı yol. Her çağrı için yeni HTTPS isteği yerine üye başına uzun ömürlü bir TCP (mühürlü) veya QUIC bağlantısı. Bozulursa çağıran düz HTTP'ye döner.
5. **Biçim numarası** (`protocol.cpp`): sunucudan sunucuya mesajların sürümü; farklı build'deki sunucular güncelleme sırasında konuşabilsin diye.
6. **Releases** (`releases.cpp`): her üye en yeni imzalı release'ini (manifest, anahtarlar, paket) verir; bir node main'den "bu release'i al" emrini kabul eder.
7. **Kilitli kopyalar** (`copies.cpp`): her sunucu üyelere kendisinin `ansekai-backup`'ın kilitleyip imzaladığı kopyalarını verir, başka bir şey vermez.
8. **Aynı anda tek ömür** (`life.cpp`): başka bir makinede geri getirilmiş bir sunucuyu eskisi bulur ve durur.
7. **Rollouts ve updating** (`rollouts.cpp`, `updating.cpp`): main node'ları önce bir canary, sonra dalgalar halinde gezer ve her birinden en yeni release'i almasını ister. Güncellenmek üzere olan sunucu yeni oda açmayı bırakır ve eski odaları bir son tarihte (deadline) kapatır.

## Nerede durur

```
 main.cpp ----- configure / load / add_routes / thread'ler -----> network
 site (her HTTP isteği) -- read_ticket, request_game, misdirected --> homes
 games route'ları (oyun aç/sil) -- place, open_remote, stop_remote --> homes
 users / billing route'ları -- push_user ----------------------> homes
 rooms (rooms/network.cpp) -- peers::call, known_member, gossip::health --> network
 site admin sayfaları -- gossip::health, call_stats, peers::counts --> network
 rooms, gossip, network -- updating::state ---------------------> updating

 network ---> http (router, Response), db (Database), auth (imza, HMAC),
              core (Config, ThreadPool), site (ayarlar), loops/players/cache
              (node'da oyunu durdurmak), webtransport (QUIC sunucu tarafı), tsunagi
 network ---> diğer üyeler: UDP gossip, HTTPS, TCP peer, QUIC peer
 network ---> dış programlar: update_path içindeki dosyalar (request.json, take.json),
              members_path (firewall listesi), releases_path (imzalı release'ler)
```

Karşına çıkacak kelimeler: **plugin** geliştiricinin yüklediği Luau betiğidir; **link** oyun istemcisinin doğrudan şifreli bağlantısıdır; **Self packet** bir link'in mühürlü paket biçimidir; **Kura** nesne deposudur (burada kullanılmaz); **world** yüklenen fizik sahnesidir, **sync** nesne senkronizasyonudur (ikisi de burada kullanılmaz).

## Dosyalar

| Dosya | Ne tutar | Nerede okunur |
|---|---|---|
| `include/ansekai/network/gossip.hpp` | `Health`, `run`, `admit`, `forget`, `drop`, `health` | [bölüm 1](part-1.md#backendincludeansekainetworkgossiphpp--gossipin-genel-yüzü) |
| `include/ansekai/network/homes.hpp` | `Placement`, `Ticket`, `Answer`, `CallStats`, ticket'lar, forward, place, uzak oyun çağrıları | [bölüm 1](part-1.md#backendincludeansekainetworkhomeshpp--homesun-genel-yüzü) |
| `include/ansekai/network/network.hpp` | kurulum, sertifikalar, adresler (bildirimler) | [bölüm 1](part-1.md#backendincludeansekainetworknetworkhpp--kurulum-sertifikalar-adresler-uygulama-networkcpp-başka-bir-bölüm), [bölüm 2](part-2.md#backendincludeansekainetworknetworkhpp--networkcppnin-dış-yüzü) |
| `include/ansekai/network/peers.hpp` | `Transport`, `Answer`, `Counts`, `call`, `serve_tcp`, `serve_quic` | [bölüm 1](part-1.md#backendincludeansekainetworkpeershpp--düz-http-olmadan-üyeden-üyeye-çağrılar-uygulama-peerscpp-başka-bir-bölüm), [bölüm 2](part-2.md#backendincludeansekainetworkpeershpp--peerscppnin-dış-yüzü) |
| `include/ansekai/network/protocol.hpp` | biçim numaraları | [bölüm 1](part-1.md#backendincludeansekainetworkprotocolhpp--format-numaraları-uygulama-protocolcpp-başka-bir-bölüm) |
| `include/ansekai/network/quic_client.hpp` | `quic::Client`, `kAlpn`, bir çağrının imzalı başının sabitleri | [bölüm 1](part-1.md#backendincludeansekainetworkquic_clienthpp--bir-üyeye-quic-istemcisi-uygulama-quic_clientcpp-başka-bir-bölüm) |
| `include/ansekai/network/releases.hpp` | release route'ları | [bölüm 1](part-1.md#backendincludeansekainetworkreleaseshpp--release-routeları-uygulama-releasescpp) |
| `include/ansekai/network/copies.hpp`, `src/network/copies.cpp` | bu sunucunun kilitli kopyalarını veren route'lar | [bölüm 3](part-3.md#backendsrcnetworkcopiescpp--kilitli-kopyaları-veren-routelar) |
| `include/ansekai/network/life.hpp`, `src/network/life.cpp` | bu makine hâlâ sunucu mu, kendi adında sorulur | [bölüm 3](part-3.md#backendsrcnetworklifecpp--bu-makine-hâlâ-sunucu-mu) |
| `include/ansekai/network/rollouts.hpp` | rollout döngüsü ve admin route'ları | [bölüm 1](part-1.md#backendincludeansekainetworkrolloutshpp--releaseleri-nodelara-taşımak-uygulama-rolloutscpp) |
| `include/ansekai/network/updating.hpp` | `State`, updating fonksiyonları | [bölüm 1](part-1.md#backendincludeansekainetworkupdatinghpp--bu-sunucu-güncelleniyor-durumu-uygulama-updatingcpp) |
| `src/network/gossip.cpp` | UDP hata dedektörü, üyelik haberleri, haberdeki sertifikalar, replay koruması | [bölüm 1](part-1.md#backendsrcnetworkgossipcpp--gossip-döngüsü-udp-üzerinden-swim-benzeri-üye-izleyici) |
| `src/network/homes.cpp` | ticket'lar, yerleştirme, forward, 421, circuit breaker, node route'ları, 10 sn'lik iş döngüsü | [bölüm 1](part-1.md#backendsrcnetworkhomescpp--oyunların-nerede-yaşadığı-ve-mainin-üyelerle-nasıl-konuştuğu) |
| `src/network/protocol.cpp` | `sending`, `of`, `software`, `read_release` | [bölüm 2](part-2.md#backendincludeansekainetworkprotocolhpp-ve-backendsrcnetworkprotocolcpp--sunucudan-sunucuya-mesajların-biçim-numarası) |
| `src/network/network.cpp` | katılım kodları, katılma, sertifikalar, yeni anahtarlar, üye çıkarma, veritabanları, ScyllaDB girişi, transport seçimi, admin route'ları | [bölüm 2](part-2.md#backendsrcnetworknetworkcpp--üyelik-sertifikalar-anahtarlar-ve-yönetici-rotaları) |
| `src/network/peers.cpp` | TCP link ve sunucu, QUIC link, frame mühürleme, geri dönüşlü `call` | [bölüm 2](part-2.md#backendsrcnetworkpeerscpp--üyeler-arasındaki-hızlı-yol) |
| `include/ansekai/network/sockets.hpp`, `src/network/sockets.cpp` | zamanında biten ad arama, bağlanma, okuma ve yazma | [bölüm 3](part-3.md#backendincludeansekainetworksocketshpp-ve-backendsrcnetworksocketscpp--zamanında-biten-soketler) |
| `src/network/quic_client.cpp` | kendi thread'inde QUIC istemcisi, çağrı başına bir stream | [bölüm 3](part-3.md#backendsrcnetworkquic_clientcpp--kendi-threadinde-çalışan-quic-istemcisi-çağrı-başına-bir-stream) |
| `src/network/releases.cpp` | imzalı release'i veren route'lar; node tarafı `take` | [bölüm 3](part-3.md#backendsrcnetworkreleasescpp--imzalı-sürümü-dağıtan-ve-mainin-bir-take-alma-emri-vermesini-sağlayan-routelar) |
| `src/network/rollouts.cpp` | main'in rollout döngüsü (canary, dalgalar) ve admin route'ları | [bölüm 3](part-3.md#backendsrcnetworkrolloutscpp--mainin-bir-sürümü-nodelara-taşıyan-döngüsü) |
| `src/network/updating.cpp` | "güncellenmek üzere" durumu, `request.json` ve `status.json` | [bölüm 3](part-3.md#backendsrcnetworkupdatingcpp--bu-sunucu-güncellenmek-üzere-durumu) |

Her bölümün sonunda ayrıca "Ayarlar, sabitler ve sınırlar", "Dikkat edilmesi gerekenler" ve "Nasıl değiştirilir" başlıkları var.

## Temel kavramlar

- **Katılım kodu (join code)**: `ansekai-join:<id>:<secret>:<main'in anahtarı>:<main'in adresi>` biçiminde metin. Admin, yeni bir sunucu için Ağ sayfasında yapar. Bir kez ve bir saat çalışır, yalnızca tek bir adres için olabilir ve main sırrının yalnızca hash'ini saklar. Yeni sunucunun güvendiği şey, içindeki anahtardır.
- **Network key**: `ansekai-net:<id>:<secret>` biçiminde metin. Her üyede durur ve bir release isterken gösterilir. Kimseyi ağa almaz.
- **Gossip key**: gossip paketlerini doğrulayan (HMAC) ve TCP peer anahtarlarını besleyen ortak sır. Bir üye çıkarıldığında ve admin yeni ortak anahtarlar yaptığında network key ile birlikte değişir.
- **Certificate**: main'in her üye için imzaladığı kart (name, role, region ve üyenin açık anahtarı). Gossip taşır; böylece üye yabancıyı veritabanı olmadan doğrulayabilir.
- **Member key**: her üyenin kendi Ed25519 anahtar çifti. Gossip paketlerini, TCP hello'yu, diğer üyelere yapılan çağrıları, anahtarları isteyen soruyu ve bu sunucunun hesapların kullanımı hakkında söylediğini imzalar.
- **Incarnation**: yalnız üyenin kendisi hakkında artırdığı sayaç; büyük olan daha yeni haberdir. Başlangıçta ms cinsinden şimdiki zamandır.
- **Ticket**: imzalı, kısa ömürlü metin. `t2` panel ticket'ıdır (bir kullanıcı bir üyedeki bir oyunda iş yapar). `t3` main'in tek bir amaç için üye ticket'ıdır. Özel ikili user `-`, game `-` "main'den sistem çağrısı" demektir.
- **Home**: oyunun yaşadığı üye. `homes::place` ile bir kez seçilir.
- **Transport**: üyelerin birbirini çağırma yolu: `http`, `tcp` veya `quic`. Ağ için main seçer.
- **Biçim numarası**: sunucudan sunucuya mesajların sürümü. Bugün bu build 2 ve 3'ü okur. 3'te bir çağrı alıcısını söyler ve bir kez geçerlidir, bir üye de kullanım satırlarını imzalar.
- **Release, rollout, canary, wave**: imzalı build; main'in onu her node'a taşıma planı; tek başına alınan ilk node; ardından gelen gruplar.
- **Updating**: `release.sh` `request.json` yazınca sunucunun girdiği durum.

## Yeni gelen için okuma sırası

1. Bu dosya ve [ARCHITECTURE.tr.md](../../../backend/src/network/ARCHITECTURE.tr.md), bölüm 1 ve 2.
2. [Bölüm 2](part-2.md), "Baştan sona nasıl çalışır": sunucunun ağa katılması ve biçim numarası.
3. [Bölüm 1](part-1.md), "Baştan sona nasıl çalışır": önce gossip, sonra homes (ticket, yerleştirme, forward).
4. [Bölüm 2](part-2.md), `peers.cpp`: hızlı yol ve geri dönüşü.
5. [Bölüm 3](part-3.md): releases, rollouts, updating ve QUIC istemcisi.
6. Bir şeyi değiştirmeden önce her bölümün "Dikkat edilmesi gerekenler" ve "Nasıl değiştirilir" kısımları.
7. Testler: [backend-tests bölüm 4](../backend-tests/part-4.md#ansekaibackendtestse2enetworkpy--üyeler-gossip-sunucular-arası-odalar-kotalar-holdlar-sürümler-rolloutlar) (`network.py`).
