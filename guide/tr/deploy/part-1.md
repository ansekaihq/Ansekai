# deploy — bölüm 1: kurulum, sürüm (release), gönderim (ship), betikler (scripts), testler ve izleyici (watcher)

## Bu bölüm nedir

`Ansekai/deploy`, Ansekai'yi gerçek bir Linux sunucusuna koyan ve güncel tutan klasördür. Ansekai oyun arka ucudur (bir C++ sunucusu ile yönetim paneli olan bir Next.js sitesi). Tsunagi, sunucunun üzerine kurulduğu io_uring ağ motorudur, Kura nesne deposudur (object store), Docs dokümantasyon sitesidir. Dördü yan yana klasör olarak durur: `Ansekai`, `Tsunagi`, `Kura`, `Docs`.

Bu parçadaki dosyaların çoğu bash betiğidir. Beş iş yaparlar:

1. Bir sunucuyu kaynaktan (`push.sh` + `install.sh`) ya da imzalı bir paketten (`install.sh --package`) **kurmak**.
2. **Sürüm çıkarmak**: "main" sunucu (bir ağın ilk sunucusu, yönetim tarafına sahip olan), kodu bir Debian 13 konteynerinde bir kez derler, paketler ve imzalar (`release.sh`, `release-keys.sh`). Diğer sunucular ("node"lar) yalnızca paketi kurar, asla derlemez. `ship.sh` paketi node'lara gönderir. Bir node paketi kendisi de çekebilir (`release.sh update` / `take`).
3. Her sunucuda çalışan **küçük zamanlayıcılar (timer)**: kilitli kopyasıyla gece veritabanı yedeği (`backup.sh`), başka sunucuların kopyaları (`copies.py`), diğer üyeler için güvenlik duvarı (`firewall.sh`), güvenlik güncellemesi sayacı (`os-check.sh`), sertifika kopyalama (`sync-certs.sh`).
4. **Test ve izleme**: `test/run.sh` tüm deploy'u iki Debian konteynerinde çalıştırır; `watch/worker.js` her sunucuya dışarıdan ping atan ve uyarı gönderen bir Cloudflare Worker'dır.
5. **Oyunlar için adresler**: `ses.sh`, main'in oyunların maillerini Amazon SES üzerinden göndermesi için gerekenleri bir AWS hesabında oluşturur.

Bu parçada olmayan ama bu parçanın kullandığı dosyalar: `Caddyfile.template`, `Caddyfile.docs.template`, `ansekai.env.template`, `errors/502.html`, `guard/guard.nft.template`, `guard/sysctl.conf`, `systemd/*` (unit dosyaları), `README.md`. Bir betik bunlardan birini okuyorsa belirtiyorum.

Aşağıda kullanılan terimler:
- **main / node**: main, ağın ilk sunucusudur; sürümleri derler ve imzalar. Node, aynı ağın başka bir sunucusudur.
- **room (oda)**: bir sunucuda çalışan oyun oturumu (bkz. rooms modülü). Bir sunucu yeni oda almayıp eskilerin bitmesini bekleyerek "boşalır" (drain).
- **manifest**: bir sürüm paketinin adını, sha256 değerini, sürümünü, sırasını (sequence) ve imzalayanı belirten küçük bir JSON dosyasıdır. İmzalıdır.
- **sequence (sıra)**: yalnızca yukarı giden bir sayı. Sunucu gördüğü en yüksek değeri hatırlar ve daha eskileri reddeder (bu, "eski sürüm" saldırılarını engeller).
- **root key (kök anahtar)**: sahibinin kendi bilgisayarında tutulan bir Ed25519 anahtarı. Yalnızca sürüm anahtarlarının listesini imzalar.
- **release key (sürüm anahtarı)**: main üzerinde tutulan bir Ed25519 anahtarı. Her manifesti imzalar.
- **Caddy**: öndeki web sunucusu; Let's Encrypt sertifikalarını alır ve panele ve sunucuya vekil (proxy) olur.

## Baştan sona nasıl çalışır

İlk kurulum (kaynak modu):

```
your computer                         server (root over SSH)
-------------                         ----------------------
push.sh root@ip --domain .. --email ..
  rsync Ansekai Tsunagi Kura (Docs) ->  /opt/ansekai/src/...
  ssh -t ... install.sh <options>   ->  install.sh
                                          checks ports, OS, kernel
                                          apt packages, Caddy, clang
                                          builds nghttp3, ngtcp2, cassandra driver -> /opt/ansekai/deps
                                          Node.js -> /opt/ansekai/nodes/v<version>, node ona götürür
                                          users, folders, PostgreSQL role + database
                                          writes /etc/ansekai/ansekai.env (with the setup code), panel.env, docs.env
                                          builds server + panel (+docs)
                                          installs scripts + systemd units + guard (nftables)
                                          writes /etc/caddy/Caddyfile, reloads Caddy
                                          ufw rules, certificate copy, restarts services
```

Sürüm akışı (çok sunuculu):

```
main:  install.sh --release
         -> release.sh build   (podman, Debian 13, install.sh --build-only inside)
              -> package ansekai-<time>.tar.gz + .glibc
              -> sign_manifest -> release-N.json (+ .sig), built.json leads to it
         -> release.sh drain   (main takes no new rooms, waits)
         -> release.sh apply manifest --no-restart
              -> unpack -> scripts/migrate.sh of the release (the old server still serves) -> "trying" -> switch
         -> services, Caddy, ... restart
         -> release.sh confirm ; good: latest.json leads to it, the nodes get it. Bad: the release before comes back
            stopped anywhere in between: release.sh abandon, or the next start of the server confirms

main:  ship.sh root@node1 root@node2 ...     (canary first, then waves)
         scp package + manifest + keys + release.sh
         ssh: verify with the main's release.sh, unpack only deploy/ folder,
              systemd-run  release.sh install  -> drain -> install.sh --package -> confirm

node (auto): release-take.path sees take.json -> release.sh take -> update
             -> find_release asks main/members -> verify -> drain -> install_release
node boot:   ansekai-release-check.service -> release.sh update --boot  (puts nothing in place)
             after the start: ansekai-release-take.service -> release.sh take -> update --approved -> like a rollout
             a release never checked: ansekai-release-confirm.service -> release.sh confirm --started first
```

Bir sunucudaki güven zinciri: `/etc/ansekai/root.pub` (elle bir kez verilir) `release-keys.json` dosyasını doğrular; bu listedeki bir anahtar manifesti doğrular; manifestin sha256 değeri paketi doğrular.

## Dosyalar

### `Ansekai/deploy/install.sh` — bir sunucuyu kurar ya da günceller

Root olarak çalıştırılan tek bir uzun betik. Her adım tekrarlanabilir. Seçeneklerini `/etc/ansekai/install.conf` içinde hatırlar ve başlangıçta bu dosyayı yükler; bu yüzden seçeneksiz bir çalıştırma güncellemedir. Modlar (`mode` değişkeni): `source` (varsayılan, burada derler), `release` (`--release`, main bir paket derler ve onu kurar), `package` (`--package <manifest>`, imzalı bir sürümü kurar), `build` (`--build-only`, konteyner içinde kullanılır: yalnızca derler). Betik düz bir adım dizisidir; yol boyunca birkaç yardımcı fonksiyon tanımlanır.

#### Başlık değişkenleri ve sabitler
En üstte ayarlanır: `SRC=/opt/ansekai/src`, `DEPS=/opt/ansekai/deps`, `NODE=/opt/ansekai/node`, `NODES=/opt/ansekai/nodes`, `DATA=/var/lib/ansekai`, `ETC=/etc/ansekai`, `CONF=$ETC/install.conf`, `DEPLOY=$SRC/Ansekai/deploy`. sha256 denetimli sürümler: `CLANG=21`, `NGHTTP3=1.18.0`, `NGTCP2=1.25.0`, `CASSANDRA=2.17.1` (her birinin `_SHA` değeri var), `NODE_VERSION=24.24.0` (`NODE_X64_SHA`, `NODE_ARM64_SHA`). `LLVM_KEY` ve `CADDY_KEY` iki apt deposunun anahtarlarının parmak izleridir. Varsayılanlı seçenek değişkenleri: `domain`, `email`, `docs`, `region=Europe`, `firewall=true`, `cloudflare=false`, `game_domain`, `panel_port=3000`, `docs_port=3001`, `docs_api_port=3002`, `server_port=4000`, `tls_port=4443`, `tcp_port=4001`, `udp_port=4002`, `members`, `local_certs=false`. `. "$CONF"` satırından sonra bunlar son çalıştırmanın değerlerini alır. Hiç hatırlanmayanlar (her çalıştırmada sıfırlanır): `take_ports`, `now`, `update_caddy`, `mode`, `manifest`. `old_tls_port/old_tcp_port/old_udp_port` son çalıştırmanın oyun portlarını tutar; böylece port taşındıysa güvenlik duvarı eskisini kapatabilir. `set -euo pipefail` ve `shopt -u patsub_replacement` (bash 5.2'de bir değiştirme metnindeki `&` işareti `&` olarak kalsın diye).

#### `say`
Kalın bir `== title` satırı yazdırır. Adımlar arasında kullanılır.

#### `fail`
stderr'e kırmızı bir `error:` mesajı yazar, onu `reason` içinde tutar ve 1 koduyla çıkar. Kontrollerin her yerinde kullanılır.

#### `finish`
Betiğin çıkış trap'i; neyle biterse bitsin çalışır. Kaybolan bir terminal betiği bitirmez: seçenekler okunmadan önce betik kendini, çıktısı `/var/lib/ansekai-release/install.log` dosyasına (`root` 600, önceki çalıştırma `.log.1` içinde) ve onu gösteren tek program olan bir `tee`'ye giderek yeniden başlatır ve terminalin kapanmasını yok sayar. Ctrl+C işi bitirir ve buraya gelir. Bir unit'in ya da `ship.sh`'in başlattığının zaten bir günlüğü vardır, o bunu atlar. Bir sürüm yerine konmuş ve henüz kontrol edilmemişse (`unchecked`) `release.sh abandon` çalıştırır ve günlüğü `reason` ile bitirir, çünkü main'in admin'i başarısız bir node hakkında son satırı okur. Sonra sunucu boşaltıldıysa (`drained`) `release.sh undrain`. En sonda `dpkg --audit` bir şey bulmuyorsa ve Caddy yerindeyse `packages` içindeki dosyası gider. Başarısız bir `confirm`'den sonra geri alınacak bir şey yoktur, son satır onun kendi satırı olarak kalır; 75 ile bitenden sonra da yoktur, sürüm denemede kalır.

#### `port_owner`
`port_owner <port> [udp]`, portu dinleyen programın `"name pid"` bilgisini yazdırır; yoksa boş döner. `ss` kullanır. Boş bir port betiği durdurmamalıdır, bu yüzden `|| true` ile biter. `check_ports` ve `check_own_ports` tarafından çağrılır.

#### `check_own_ports`
Ansekai'nin portlarını kontrol eder: toplam sekiz kontrol (panel, yalnızca `--docs` varsa docs ve docs API, sunucu, TCP üzerinde oyun HTTPS'i, TLS portunun UDP'si üzerinde WebTransport, oyun TCP, oyun UDP). Başka bir program birini tutuyorsa onu, portu taşıyan seçenekle birlikte (örneğin `--panel-port`) listeler ve 1 koduyla çıkar. Adı `ansekai-` ile başlayan bir unit'in tuttuğu port atlanır (eski çalıştırmanın servisi yeni derlemeyle yeniden başlayacaktır), docs API portunu tutan Caddy de öyle. Neden: dolu bir port ancak uzun derlemelerden sonra ortaya çıkardı.

#### `check_ports`
Caddy'nin 80 ve 443'e ihtiyacı var. Onları kimin tuttuğunu bulur. `caddy` ise sorun yok. nginx, apache2/httpd ya da lighttpd ise betik servis adını bilir. `--take-ports` (değişken `take_ports`) ile ve yalnızca bilinen web sunucuları için bunlara `systemctl disable --now` uygular. Aksi halde portları neyin tuttuğunu ve nasıl durdurulacağını yazdırır ve 1 koduyla çıkar. Bilinmeyen bir programa asla dokunulmaz. İki kez çağrılır: derlemelerden önce ve Caddy başlatılmadan hemen önce (Caddyfile doğrulandıktan sonra).

#### Seçenek ayrıştırma döngüsü (Option parsing loop)
Argümanlar üzerinde bir `while/case`: `--domain --email --docs --no-docs --region --panel-port --docs-port --docs-api-port --server-port --tls-port --tcp-port --udp-port --no-firewall --cloudflare --no-cloudflare --game-domain --take-ports --now --update-caddy --members --local-certs --release --package --build-only`. Bilinmeyen seçenek: `fail`. `--package`, manifest yoluna `readlink -f` uygular. `--no-cloudflare` ayrıca `game_domain` değerini temizler.

#### Doğrulama bloğu (Validation block)
- Root olmalı.
- `mode=build` değilse `--domain` ve `--email` gerekir (`install.conf` içinden de gelebilir).
- `--cloudflare`, domain'den farklı bir `--game-domain` ister (Cloudflare yalnızca 443'te HTTPS taşır; oyun portları vekil üzerinden geçmeyen bir isim ister).
- Her port 1..65535 arasında bir sayı olmalı ve 80/443 olmamalı.
- Her `--members` girdisi bir IP olmalı (v4 ya da v6, isteğe bağlı `/prefix`); isimler reddedilir çünkü güvenlik duvarının DNS'e ihtiyacı olurdu.
- Panel, docs, sunucu, TLS ve TCP portları, `--docs` ile docs API portu da, farklı sayılar olmalı; `udp_port`, `tls_port`'tan farklı olmalı (WebTransport, TLS portunun UDP'sini kullanır).
- `RELEASE`, bu betiğin yanındaki `release.sh` olarak ayarlanır.
- `/etc/ansekai/hold-release` varken `--release` ve `--package`, hiçbir şey yazılmadan önce hata verir.
- Root'un her dosyası stdin'den `put <yol> <mod> <sahip>` ile yazılır: modu ve sahibiyle yeni bir dosya, diske işlenir ve adın üstüne yeniden adlandırılır. Düz bir dosyaya giden bağlantı izlenir; `/dev/null`'a giden bir bağlantı, maskelenmiş bir unit gibi, admin'in kapattığı bir şeydir ve öyle kalır. Yarıda kesilen bir çalıştırma önceki dosyayı ya da yenisini bırakır; `ansekai.env` içinde başka hiçbir yerde olmayan ayarlar vardır. `fetch`, indirmeler için `curl`'dür; bir dakika hiçbir şey taşımayan bir hat onu bitirir, kopan bir indirme dört kez daha denenir. `apt-get`, apt'ın kilitlerini bekleyen bir fonksiyondur; sistem bir başlangıçtan sonra kendi güncellemelerine bakar. Ubuntu'nun needrestart'ına da hiçbir şeyi yeniden başlatmamasını söyler (`NEEDRESTART_MODE=l`). `turn_on [--now] <unit'ler>` ve `start_anew <unit>`, maskelenmiş bir unit'e dokunmaz ve systemd'nin saydığı başarısız başlangıçları siler. `as_postgres`, bir komutu `postgres` olarak ve kurulum kilidi olmadan çalıştırır.
- `source` modunda, `/opt/ansekai/src` bir symlink ise reddeder (sunucu sürümleri kurar; yerinde derlemek bir sürümün içine yazmak olurdu).

#### `install.conf` yazımı
`mode=build` değilse, hatırlanan tüm seçenekleri `$CONF` dosyasına yazar. Region, "North America" gibi değerler bozulmasın diye `printf %q` ile yazılır.

#### Kodu `SRC` içine kopyalama
`here`, bu betiğin iki seviye üstündeki repo klasörüdür. `source` modunda, betik `SRC` dışında bir yerden çalışıyorsa, eksikse rsync kurar ve `Ansekai`, `Tsunagi`, `Kura`, `Docs` klasörlerini (ayrıca `Docs` olarak yeniden adlandırılan `Ansekai-Docs`) `SRC` içine rsync ile kopyalar; `.git`, `build`, `node_modules`, `.next`, `.env*`, `automation`, `build.sh`, `/SDKs/`, `/backend/storage/`, `/backend/cache/`, `tsconfig.tsbuildinfo` hariç tutulur. `--delete` kullanılır, yani hedef kaynağın aynası olur; `--chown=root:root` kopyaları root'un yapar. Ardından, kodu `push.sh` getirdiyse de, `SRC` üzerinde `chown -R root:root` çalışır: root oradakini derler ve çalıştırır, bu yüzden klonun sahibi sunucuda onun sahibi olmaz. `source`/`build` modunda `Ansekai`, `Tsunagi`, `Kura` klasörleri `SRC` altında bulunmalıdır; `--docs` için `Docs` gerekir.

#### İşletim sistemi ve çekirdek kontrolleri
`/etc/os-release` Debian ya da Ubuntu demelidir. Çekirdek 6.0 ya da daha yeni olmalıdır (io_uring multishot receive). Portlar bundan önce kontrol edilir (build modunda değil).

#### Önce sürüm aracı
`bring_tools`: kurulumun kilidini alır, manifest üzerinde `release.sh verify` çalıştırır, `ansekai-release-*` unit'lerini, sonra `/usr/local/sbin/ansekai-release`'i çalışan betiğin klasöründen yerine koyar (`put`), `daemon-reload` ve kilidi geri verir. `package` modunda ilk paketten önce, `release` modunda sürüm derlenip imzalanınca; yeni bir sunucuda eski araç yoktur, o bunu atlar. Neden: bundan sonra kurulumu ne durdurursa durdursun, bir sonraki başlangıç yeni aracın başlangıcıdır; o, denemedeki bir sürümü bilir, apt'ı bitirir ve bir alıma devam eder. 1.18'inki bunların hiçbirini bilmez. Kontrol neden önce: bu sunucunun reddettiği bir sürümün araçları burada kalırdı. Aynı sebeple `verify`, `package` modunda en başta, seçenekler yazılmadan önce de çalışır; hemen ardından `release.sh storage`.

#### `apt-get`
Programın üstünde bir işlev: apt'ın kilidini bekler, `needrestart`'ın bir şeyi yeniden başlatmasını engeller, `update`'i yeniden dener ve kurulumun kilidini apt'a vermez (`8>&-`). Bir çalıştırmadaki ilk çağrısı `/var/lib/ansekai-release/packages/<betiğin süreç numarası>` dosyasını açar ve `release.sh mend-packages` çalıştırır.

#### Paketler
Moda göre bir liste ile `apt-get install`: build (derleyiciler, cmake, ninja, dev kütüphaneleri), package/release (`postgresql`, `caddy` dahil çalışma zamanı paketleri), source (ikisi birden). Ardından OpenSSL 3.5+ olmalıdır (QUIC ve Argon2 buna ihtiyaç duyar), değilse `fail`.

#### `apt_key`
`apt_key <url> <parmak izi> <dosya>`: bir apt deposunun anahtarını indirir, dosyada tam olarak bir anahtar olduğunu ve parmak izinin bu betikte yazan (`LLVM_KEY`, `CADDY_KEY`) olduğunu kontrol eder ve `<dosya>` içine anahtarlık olarak yazar. Değilse, gelen anahtarı söyleyerek `fail`. Anahtar paketlerle aynı yerden gelir, bu yüzden betik onu önceden bilmek zorundadır.

#### Kendi deposundan Caddy
`mode=package` ise ve doğrulanmış manifestte `"caddy": "upstream"` varsa, `update_caddy` true olur. `--update-caddy` ile ve henüz kaynak listesi yoksa: Caddy apt anahtarını ekler (`apt_key`) ve listeyi yazar, önce paketi indirir, dağıtımın Caddy'sini kaldırır, yenisini kurar (`--force-confold` yapılandırmayı korur). Liste zaten varsa: yalnızca kurar. Sonra liste varsa Caddy 2.10 ya da daha yeni olmalıdır (X25519MLKEM768 kuantum sonrası anahtar değişimi), değilse `fail`.

#### clang
`source`/`build` modunda `clang++-21` yoksa: dağıtımın kod adı için apt.llvm.org'da bir dal varsa o kullanılır, yoksa dağıtımın `clang` paketi kullanılır ve bu 19+ olmalıdır (C++23).

#### `build_library`
Kütüphane adımı (bu üç çağrı ve `ngtcp2` kontrolü) yalnızca `source` ve `build` modunda çalışır; `package` ve `release` sunucuları kütüphaneleri paketten alır (`deps/lib`).

`build_library <name> <version> <url> <sha> <pkg-config module> [cmake args]`. `pkg-config` zaten tam o sürümü bildiriyorsa "is there" yazar ve döner. Aksi halde tar dosyasını `/opt/ansekai/downloads` içine indirir, sha256'yı kontrol eder, geçici bir klasöre açar, CMake+Ninja ile `DEPS` için RPATH `$DEPS/lib` olacak şekilde derler, yanındaki bir klasöre kurar, her dosyayı yerinin yanına `<ad>.new` olarak yazar, diske işler ve hepsine adını tek bir yeniden adlandırmayla verir, sürümü söyleyen `pkgconfig` dosyaları en son. Böylece çalışan bir sunucu kütüphanelerini korur, hiçbiri bir an bile eksik olmaz, aradaki bir kesinti kütüphaneyi yeniden derletir. Geçici klasörü siler. nghttp3, ngtcp2 (OpenSSL arka ucuyla) ve Cassandra sürücüsü (`-Wno-error`, politika alt sınırı 3.5) için çağrılır. Sonrasında `libngtcp2_crypto_ossl` mevcut olmalıdır. Kütüphaneler sistem yollarının dışında kalır (`/etc/ld.so.conf.d/ansekai.conf` silinir), böylece dağıtımın curl'ü onları yüklemez.

#### Node.js bloğu
`uname -m` çıktısından `x64` ya da `arm64` seçer. Sürüm (`NODE_VERSION`) ve iki arşivin sha256'sı (`NODE_X64_SHA`, `NODE_ARM64_SHA`) betiğin içindedir; oraya nasıl geldikleri [ARCHITECTURE.tr.md](../../../deploy/ARCHITECTURE.tr.md) 10. bölümdedir. `get_node`, `$NODES/v<version>/bin/node` root'unsa ve o sürümü söylüyorsa döner. Aksi halde indirir, sha256'yı kontrol eder, kesilen çalıştırmaların bıraktığını siler (artık olmayan bir sürecin `.part.<süreç numarası>.*` klasörü), böyle bir klasöre `--no-same-owner` ile açar (arşiv kendi sahibini adlandırır; hiçbir şey derlemeyen bir sunucuda `include` olmadan), orada `node --version` çalıştırır, diske işler ve ancak sonra adını `v<version>` yapar. tar'ın söylediğinin ilk üç satırı gösterilir. Bunlardan biri başarısız olursa kurulum biter ve sayfalar ellerindeki Node.js'i korur. `node`'un kendisini `release.sh` (`turn_node`) sürümle birlikte, kaynak modunda derlemeden sonra çevirir. Bir derlemenin konteynerinde `NODES`, main'in bir mount'u olan `$NODE`'dur ve içindeki eski sürümler gider. Sürümün klasörü `PATH`'in başındadır.

#### `get_age`
Başka sunucular için kopyaları kilitleyen [age](https://age-encryption.org) programını `/opt/ansekai/age/age` yoluna getirir. Sürüm ve her arşivin sha256'sı betiğin yanındaki `age.sha256` içindedir; toplamlar oraya gelmeden önce age'in herkese açık kaydıyla (Sigsum) doğrulandı. Arşivden yalnızca programın kendisi çıkarılır, denenir, diske işlenir ve adını alır. Getirilemezse kurulum sürer: yedek anahtarı olmayan sunucunun ona ihtiyacı yoktur, olan sunucuda sondaki not bunu söyler. Debian 13 ve Ubuntu 26.04 ile gelen age çok eskidir, kuantum bilgisayara dayanan anahtarları yoktur.

#### `build_code`
Sunucuyu CMake/Ninja ile derler (hedef `ansekai`, clang 21, release, `CMAKE_BUILD_RPATH=$DEPS/lib`), sonra paneli (`frontend`) `build_site` ile, sonra `--docs` varsa ya da (build modunda ve `Docs` varsa) Docs'u derler.

#### `build_site`
`build_site <folder> <settings file>`: bir alt kabukta (subshell), env dosyasını (varsa) `set -a` ile yükler, sonra `npm ci` ve `npm run build` çalıştırır. Next.js ayarları derleme zamanında okur. Build modu dışında `.next` klasörü önce kenara alınır ve silinir: sayfalar oraya kendi kullanıcılarıyla yazmıştır ve hâlâ yazıyor olabilir, root onların bıraktığı hiçbir şeyin üstüne derlemez. Build modunda (`--build-only`), `build_code` çalışır ve betik 0 koduyla çıkar.

#### Hesap ve klasörler
`ansekai` (ev klasörü `$DATA`), `ansekai-web` ve `ansekai-docs` (ev klasörleri yok; paneli ve docs'u çalıştırırlar, böylece bir sayfadaki açık ne ayarlara ne verilere, docs'taki bir açık da panele ulaşır) sistem kullanıcılarını oluşturur. `$DATA`'yı root olarak, içindeki `storage`, `cache` ve `update`'i `ansekai`'nin haklarıyla (`runuser`) açar; böylece oradaki bir link root'a izleyecek bir şey vermez. Bir klasör kalır, bir klasöre giden bir linke hiç dokunulmaz, içinde dosyalar olabilir; storage'ın yerinde olmayan bir diski çalıştırmayı en başta bitirmiştir; bu adlardaki başka her şey `<ad>.aside-<zaman>` olur, yeni bir klasör açılır ve kurulumun sonu bunu bir kez daha söyler (`notes`). `$DATA`'nın `chown -R`'ının yarım saati vardır, bu sırada giden dosyalar hata değildir. `$ETC/tls`'i açar. `$DATA` için `ansekai:ansekai` 750; `$ETC` ve `$ETC/tls` için `root:ansekai` 750.

#### Sır anahtarı
Klasörlerden hemen sonra: `$ETC/secret.key` yoksa veya boşsa `openssl rand -hex 32` içine yeni bir anahtar yazar (`put`, `root:ansekai` 640) ve betik `wrote $ETC/secret.key, back it up apart from the backups of the database` yazar. Var olan anahtar asla değiştirilmez, çünkü kilitlediği şey onsuz açılamaz. Sonra dosya `root:ansekai` 640 olur. Sunucu bunu başlangıçta okur (`ANSEKAI_SECRET_KEY_FILE`, varsayılan `/etc/ansekai/secret.key`) ve veritabanındaki sırları (`site_settings`, `network_members` içindeki node sırları, `users` içindeki admin doğrulayıcı sırları) kilitlemek için kullanır. Gece dökümü anahtarı içermez: dosyayı veritabanı yedeklerinden ayrı yedekle, çünkü anahtarıyla birlikte sızan bir yedek ikisini de verir; veritabanı kopyası alan sunucuya aynı dosyayı ver. `build` dışındaki her kipin paketleri `python3-cryptography` içerir, böylece `release.sh` kilitli ağ sırrını açabilir.

#### Kopyaları imzalayan anahtar
`$ETC/backup-sign.key` (Ed25519, `root:root` 600) bir kez yapılır, açık yarısı `backup-sign.pub` her çalışmada yazılır. Var olan anahtar kalır: kopyaları saklayan sunucular açık yarısını sahibinden bilir, yeni bir anahtar `restore.sh keys` yeniden çalışana kadar onlara yabancıdır.

#### Sürüm modu adımları (Release mode steps)
`mode=release` ise: `release.sh build "$here"`, manifest `/opt/ansekai/releases/built.json`'ın götürdüğü dosyadır. `--now` yoksa `release.sh drain` çalıştırır; böylece main'in odaları önce biter (`finish` onun yeniden oda almasını sağlar). Sonra (build dışındaki her modda) tam bir `apt-get upgrade` çalıştırır (`--force-confold`, `NEEDRESTART_MODE=l` ile) ve kuruluysa `ansekai-os-check` betiğini çalıştırır. `release`/`package` için ardından bitene kadar `/var/lib/ansekai-release/locks/install` kilidini alır; ikinci bir kurulum bunu söyleyip iki saate kadar bekler. Çalıştırdığı betikler için `ANSEKAI_INSTALL_LOCK` ayarlar. Veritabanı bölümünden sonra `release.sh apply "$manifest" --no-restart` migration'ları çalıştırır ve dosyaları yerine koyar; yeniden başlatma sonra yapılır. Bundan önce `get_node` bir kez daha bakar, odalar biterken başka bir kurulum onun klasörünü toplamış olabilir. `apply`'ın hemen ardından `release.sh system changes`, sunucunun çevresindeki ayarların, betiklerin ve unit'lerin şimdilik hiçbir sürümün olmadığını söyler.

#### PostgreSQL ve `ansekai.env`
`systemctl enable --now postgresql`. `$ETC/ansekai.env` yoksa `ansekai.env.template` dosyasından üretilir; `@DOMAIN@`, `@REGION@` ve `@PASSWORD@` (hex olarak 24 rastgele bayt) değiştirilir. `umask 027` ile yapılır; dosya `root:ansekai` 640 olur. Sırlar (secrets) bash tarafından konur, asla argüman olarak verilmez (ps argümanları gösterir). Sonra veritabanı parolası `DATABASE_URL` içinden geri okunur (`postgresql://ansekai:<pw>@...` gibi görünmelidir, yoksa `fail`) ve `ansekai` rolü psql stdin ile oluşturulur ya da değiştirilir (`ALTER ROLE ... PASSWORD`); böylece geri yüklenmiş bir veritabanı ya da eski bir rol yine dosyayla uyuşur. `ansekai` veritabanı yoksa oluşturulur (sahibi `ansekai`).

#### `set_env`
`set_env NAME VALUE`: `ansekai.env` içinde `NAME=` varsa satırı değiştirir (sırlar argüman olmasın diye awk'ın ortamı üzerinden); yoksa sona ekler. `ANSEKAI_PUBLIC_URL`, `ANSEKAI_NODE_NAME` (`game_domain` ya da `domain`), `ANSEKAI_PORT`, `ANSEKAI_TLS_PORT`, `ANSEKAI_TCP_PORT`, `ANSEKAI_UDP_PORT` ve bir kez `ANSEKAI_FRONTEND_SECRET` (hex olarak rastgele 32 bayt) için kullanılır. Sahibinin yazdığı diğer her şey olduğu gibi kalır.

#### `answer_of`
`answer_of "<SQL>"`: veritabanına bir evet ya da hayır sorar; asla postgres olarak değil, `DATABASE_URL` içindeki `ansekai` rolüyle ve en çok 30 saniye. Cevabın ilk harfini yazdırır (`t` ya da `f`), veritabanı cevap vermezse hiçbir şey yazdırmaz. Parola ortamdan geçer.

#### `waits_for_setup`
Bu sunucunun kurulum sayfası henüz yapılmadıysa doğrudur: veritabanında daha `site_settings` yoktur (yeni bir sunucu) ya da `setup_done` değeri false'tur. Cevap vermeyen bir veritabanı kurulmuş sayılır, böylece bir güncelleme yanlışlıkla kod göstermez.

#### Kurulum kodu
Kurulum sayfası `ansekai.env` içindeki `ANSEKAI_SETUP_TOKEN` değerini ister; böylece makinede bir hesap, sunucuyu kurmaya yetmez. Boşsa ve `waits_for_setup` doğruysa `set_env` ile 24 rastgele bayt hex olarak yazılır. Bir kez üretilir ve kalır; daha önce kurulmuş bir sunucuya verilmez.

#### `panel.env` ve `docs.env`
Her çalıştırmada yeniden yazılır, `root:root` 600. `docs.env` ancak Caddy, onun adlandırdığı kapıyla çalışınca yazılır: o zamana kadar docs önceki ayarlarıyla sürer, onlar ya sunucunun kendisine ya da aynı kapıya götürür. İçlerinde `PORT`, `HOSTNAME=127.0.0.1`, `ANSEKAI_BACKEND_URL` ve `ANSEKAI_TRUST_PROXY=true` bulunur; panelde ayrıca `ANSEKAI_FRONTEND_SECRET`, docs'ta `ANSEKAI_SITE_URL`. systemd, sayfaları başlatmadan önce bunları root olarak okur. Sır, sunucuya bir isteğin gerçekten Caddy'den / panelden geldiğini kanıtlar. Docs onu almaz: `ANSEKAI_BACKEND_URL` değeri `http://127.0.0.1:$docs_api_port` olur, orada Caddy yalnızca `GET /api/docs` ve `/api/docs/page` isteklerini geçirir ve sırrı kendisi ekler.

#### Kaynak modu derlemesi
env dosyalarından sonra, `mode=source` ise: `build_code`, ardından önceki sunucu hâlâ çalışırken `scripts/migrate.sh /opt/ansekai`, sonra panelin `.next` klasörü `ansekai-web`, docs'unki `ansekai-docs` kullanıcısına chown edilir çünkü Next.js çalışırken önbelleğini yazar.

#### Servisler bölümü (Services section)
Önce `release.sh` -> `/usr/local/sbin/ansekai-release` ve unit'ler kurulur, artık yerine konmuş sürümünkiler. Sonra `sync-certs.sh` -> `ansekai-sync-certs`, `backup.sh` -> `ansekai-backup`, `copies.py` -> `ansekai-copies`, `os-check.sh` -> `ansekai-os-check`, `firewall.sh` -> `ansekai-firewall`. `$ETC/domain` yazılır, ve `$ETC/game-domain` yazılır (ya da silinir). `--cloudflare` ile Cloudflare IP listeleri (`ips-v4`, `ips-v6`) 20 sn zaman aşımıyla indirilir; başarısız bir indirme ya da adres aralığı olmayan bir satır son listeyi korur; hiç liste yoksa `fail`. `cloudflare_ranges` tanımlanır (iki listeyi tek satırda yazdırır).
`guard/sysctl.conf` dosyası `/etc/sysctl.d/90-ansekai.conf` olarak kurulur ve `$ETC/guard.nft` dosyası `guard/guard.nft.template` içinden üretilir (`@TLS_PORT@`, `@TCP_PORT@`, `@UDP_PORT@` değiştirilir; ayrıca etkinse `inet ansekai_guard` tablosunda Cloudflare kümeleri `cloudflare4/cloudflare6` eklenir). `systemd/` içindeki her dosya `/etc/systemd/system` içine kurulur, `daemon-reload` yapılır, `ansekai-backend ansekai-panel ansekai-certs.timer ansekai-backup.timer ansekai-guard ansekai-release-check` etkinleştirilir ve `ansekai-release-take.path` için `enable --now` uygulanır. `apt-daily-upgrade.timer` devre dışı bırakılır (sistem güncellemeleri artık odalar bittikten sonra bir sürümle girer), `os-check.sh` ve `firewall.sh` `ansekai-os-check` ve `ansekai-firewall` olarak kurulur, zamanlayıcıları etkinleştirilir, gerekirse `nftables` kurulur, `ansekai-guard` yeniden başlatılır. Docs servisi: `--docs` varsa etkinleştirilir, yoksa devre dışı bırakılır ve durdurulur. `backup.json` yoksa ilkini de yapar; böylece yedeksiz geceler kurulumdan itibaren sayılır.

#### Caddy bölümü
`/opt/ansekai/errors/502.html` dosyasını şablondan yazar (`@DOCS_URL@`). `/etc/caddy/Caddyfile` dosyasını `Caddyfile.template` içinden `@DOMAIN@ @EMAIL@ @SERVER_PORT@ @PANEL_PORT@ @TRUSTED@ @LOCAL_CERTS@ @FRONTEND_SECRET@` ile üretir. Cloudflare ile `@TRUSTED@`, `trusted_proxies static <ranges>` ve `client_ip_headers CF-Connecting-IP` olur. Panel ve dokümanlar gerçek host adını her zaman `X-Forwarded-Host {hostport}` ile alır; site haritası, `robots.txt` ve paylaşım bağlantıları onunla yazılır. `game_domain` ile, o ismi ana domain'e yönlendiren bir site bloğu eklenir (yalnızca sertifikasını almak için). `--docs` ile `Caddyfile.docs.template` sona eklenir (`@DOCS@ @DOCS_PORT@ @DOCS_API_PORT@ @SERVER_PORT@ @FRONTEND_SECRET@`): docs'un sitesi ve sayfalarının geldiği kapı. Hepsi eskisinin yanında `mktemp` ile açılan yeni bir dosyaya yazılır; frontend sırrını içerdiği için baştan `root:caddy` 640'tır. `caddy validate` onu orada kontrol eder ve ancak geçerliyse `/etc/caddy/Caddyfile` üzerine yeniden adlandırılır. Sonra `check_ports`, `systemctl enable caddy`, sonra `timeout 120 systemctl reload-or-restart caddy`; bu başarısız olursa ya da Caddy aktif değilse gerçek bir restart yapılır (bir yeniden yükleme bir keresinde reddedilen bir ACME sertifikası yüzünden sonsuza dek takılmıştı). Hâlâ aktif değilse günlüğün son 15 satırını yazdırır ve `fail` eder.

#### Güvenlik duvarı bölümü (yalnızca `firewall=true` ise)
`ufw` kurar. Kilitlenmemek için önce `sshd -T` ile bulunan her SSH portuna izin verir (varsayılan 22). Taşınmış oyun portlarının kurallarını siler. 80/tcp'ye izin verir. Eski `ansekai-cloudflare` kurallarını siler (numaraya göre, en yüksekten başlayarak). Cloudflare ile: açık 443 kurallarını kaldırır ve 443/tcp'ye yalnızca her Cloudflare aralığından izin verir (yorum `ansekai-cloudflare`); aksi halde 443 tcp ve udp'ye izin verir. TLS portuna (tcp+udp), TCP portuna, UDP portuna izin verir. `ufw --force enable`, sonra üye portlarını açmak için `ansekai-firewall` bir kez çalıştırılır.

#### Sertifika, yeniden başlatmalar, sağlık kontrolü, "Done"
`ansekai-sync-certs` en fazla 36 kez, 5 sn aralıkla denenir (3 dakika). `tls.env` hâlâ yoksa bir ipucu yazdırır (saatlik zamanlayıcı yeniden dener). `release`/`package` modunda `release.sh system done`, artık hangi sürümün unit'lerinin ve betiklerinin burada olduğunu yazar. `ansekai-backend`, `ansekai-panel`, `ansekai-docs` (kullanılıyorsa) yeniden başlatılır, sertifika ve yedek zamanlayıcıları başlatılır. `release`/`package` modunda `release.sh confirm` çalıştırılır; yeni sürüm cevap vermezse önceki sürüme kendisi döner ve kurulum 1 ile biter. Son olarak site URL'lerini, `waits_for_setup` doğruyken kurulum sayfasının adresi ve kurulum kodu (çıktı journal'a gidiyorsa yalnızca yeri) ile bir SSH tüneli ipucunu (kurulum bitene kadar site yalnızca yerel makineye yanıt verir), oyun portlarını, nasıl güncelleneceğini ve giriş e-postalarının `ansekai.env` içinde bir posta sunucusu gerektirdiği notunu yazdırır.

Çağıranlar: bir sunucuda elle, `push.sh` tarafından SSH üzerinden, `release.sh build` tarafından konteyner içinde (`--build-only`), `release.sh install` tarafından (`--package`), `test/run.sh` tarafından (`ship.sh --new` üzerinden).

### `Ansekai/deploy/push.sh` — kodu bilgisayarından sunucuya kopyalar ve install.sh çalıştırır

İlk kurulum ve kaynak modunda güncellemeler için kullanılır. Yalnızca sunucuda root olarak SSH gerekir. Fonksiyon yok; tek akış.

#### Akış
- Argümansız: kendi 2-7. satırlarını (kullanım) yazdırır ve 2 koduyla çıkar.
- `server=$1`, geri kalanlar `install.sh` seçenekleridir.
- `root` = betiğin iki seviye üstü. `Ansekai`, `Tsunagi`, `Kura` orada bulunmalıdır. `Docs` varsa birlikte gider, yoksa `Ansekai-Docs`, `Docs` olarak gönderilir (`Ansekai-Docs:Docs` çift sözdizimi: `from:to`). İkisi de yoksa ve seçenekler arasında `--docs` varsa durur.
- `excludes` dizisi: `.git/ build/ node_modules/ .next/ .env .env.local automation/ build.sh /SDKs/ /backend/storage/ /backend/cache/ tsconfig.tsbuildinfo`. Böylece derlemeler, sırlar, oyuncu dosyaları ve SDK'lar bilgisayardan asla çıkmaz.
- Önce sunucuya sorar: `/opt/ansekai/src` ya da `/opt/ansekai/current` bir symlink ise sunucu sürüm kuruyordur; dosyalar çalışan sürümün içine giderdi, bu yüzden `push.sh` hiçbir şey kopyalamadan bir mesajla 42 koduyla biter. Değilse `/opt/ansekai/src` klasörünü yapar, sonra her repo için `rsync -az --no-owner --no-group --delete` ile `/opt/ansekai/src/<to>/` içine: dosyalar orada root'undur, senin kullanıcı numaranı taşıyan birinin değil.
- Son olarak `ssh -t`, `bash /opt/ansekai/src/Ansekai/deploy/install.sh` komutunu seçeneklerle çalıştırır; seçenekler `printf '%q '` üzerinden geçirilir, böylece "North America" gibi bir değer tek kelime kalır.

Yan etkiler: sunucunun `/opt/ansekai/src` klasörüne yazar (`--delete` ile oradaki fazla dosyalar silinir). Uç durum: sürüm kuran bir sunucu ilk dosyadan önce reddedilir.

### `Ansekai/deploy/release-keys.sh` — kök anahtar aracı (sahibin bilgisayarında çalışır, asla bir sunucuda değil)

Kök anahtarı ve sürüm anahtarlarının imzalı listesini yönetir. Dosyalar `~/.ansekai/release-keys` içinde ya da `ANSEKAI_KEYS` değişkeninin adlandırdığı klasörde bulunur: `root.key` (şifreli), `root.pub`, `release-keys.json`, `release-keys.json.sig`.

#### `fail`
Kırmızı hata, 1 koduyla çıkış.

#### `pick_openssl`
Ed25519 ile tüm dosyayı imzalamak OpenSSL 3 ya da daha yenisini ister; macOS LibreSSL ile gelir. `$OPENSSL`, `openssl` ve iki Homebrew `openssl@3` yolunu dener ve `version` çıktısı `OpenSSL 3` ya da daha büyük bir numara diyen ilkini seçer. Yoksa brew ipucuyla `fail`. Sonuç `OPENSSL` içinde saklanır.

#### `key_id`
`key_id <pub.pem>`: açık anahtarın DER'i, sha256, ilk 16 hex karakter. Bu, her yerde kullanılan "id"dir (manifestin `key` alanı). `shasum` (macOS) kullanır ya da `sha256sum`'a düşer.

#### `init`
Klasörü oluşturur (mod 700). `root.key` varsa reddeder (ikinci bir kök anahtar sunucuları eskisiyle bırakırdı). AES-256-CBC ile şifrelenmiş bir Ed25519 anahtarı üretir (parolayı iki kez sorar), `root.pub` yazar, id'yi yazdırır ve `root.key` dosyasını ve parolasını başka bir yere kopyalamanı, `root.pub` dosyasını da önce main'in `/etc/ansekai/root.pub` yoluna `scp` ile atmanı söyler.

#### `sign`
`sign <release.pub> [--revoke <id>]...`. Kök anahtarın var olduğunu ve sürüm açık anahtarının geçerli bir açık anahtar olduğunu kontrol eder. Gömülü bir Python betiği çalıştırır: `{"sequence": 0, "keys": [], "revoked": []}` listesini yükler ya da oluşturur, aynı anahtarı aynı listede hem eklemeyi hem iptal etmeyi reddeder, iptal edilmiş bir anahtarın yeniden eklenmesini reddeder ("a stopped key never comes back"), anahtar yeniyse ekler, iptal id'lerini ekler (listede olmaları gerekir), `sequence` değerini artırır, `release-keys.json.new` dosyasını yazar. Tüm dosya `pkeyutl -sign -rawin` ile imzalanır (kök parolayı sorar) ve ikisi ancak ondan sonra yerine taşınır; böylece yanlış bir parolada son liste imzasıyla kalır. İki dosya da geçerli klasöre kopyalanır, `show` çalıştırılır ve main için `scp` + `release.sh keys` komutları yazdırılır. Sıra kuralı: sunucular, gördükleri bir listeden daha eski bir listeyi kabul etmez.

#### `show`
`list <sequence>` ve her anahtar id'sini `signs` ya da `stopped` olarak işaretleyerek yazdırır.

#### Dağıtıcı (Dispatcher)
Argümansız: kullanım satırları 2-10 yazdırılır, 2 koduyla çıkış. `init`, `sign`, `show`, aksi halde `fail`.

### `Ansekai/deploy/restore.sh` — kilitli kopyalar, sahibin bilgisayarından

macOS'ta da çalışan Bash; `python3`, OpenSSL 3 ve SSH ister. Her şey `~/.ansekai/backup` içindedir (ya da `ANSEKAI_BACKUP`), ve bir kopyayı açan şeyi hiçbir sunucu almaz. İnsan onu nasıl kullanır, modülün [README](../../../deploy/README.md#copies-on-other-servers) dosyasındadır.

#### `get_age`
Bu bilgisayarın arşivi `age.sha256` içinden, toplamıyla doğrulanıp `~/.ansekai/backup/age` içine. Bilgisayarda hangi age olursa olsun hep bu sürüm.

#### `on`, `BOUNDED`
Bir sunucuya SSH, belirli bir süre için ve cevabın belirli bir boyutuyla; kullanıcı root değilse `sudo` ile. Agent ve ekran olmadan (`-a -x`): içine girilmiş bir sunucu onları kullanabilirdi. `BOUNDED`, süresi dolunca ya da cevap fazla uzayınca çağrıyı bitiren küçük bir Python programıdır; hatalarının son satırlarını yalnızca başarısız olunca ve temizleyerek gösterir. Doğrudan terminale giden bir cevap da temizlenir, `tee` gibi bir pipe'ın arkasında da (sahibe giden cevapların yeri 9'dur): içine girilmiş bir sunucu, sahibin okuması gereken şeyin üstüne çizebilir ya da panosuna yazabilirdi. macOS'ta `timeout` yoktur.

#### `make_key`, `make_keys`
`age-keygen` ile bir anahtar çifti (ML-KEM-768 ile X25519). Kopyaları açan yarı borulardan `age -p` içine gider ve hiçbir zaman olduğu gibi diske yazılmaz. Parola bir kez daha sorulur ve anahtarı açmalıdır, yoksa anahtar yapılmamış olur. İki anahtar da adını ancak ikisi iyi olunca alır. Yeni anahtarlar eskilerin yerine asla geçmez, önceki her kopyayı onlar açar.

#### `beside_second`, `know_servers`
Liste her değiştiğinde `servers` ve `backup.pub` ikinci anahtarın yanına kopyalanır (klasörü `second` hatırlar) ya da sahibine bunu yapması söylenir. Listesi olmayan bir bilgisayarda `know_servers` onları `--key` ile adı verilen anahtarın klasöründen alır. Bu olmasa ikinci anahtar, kimsenin bulamadığı kopyaları açardı.

#### `keys`, `meet`, `known`
Önce her sunucuya sorar (`ansekai-copies who`), adı verilenlere ve geçen seferki diğerlerine; biri cevap vermezse hiçbir şeyi değiştirmez. `meet`, ad, anahtar ve rolü bir yere gitmeden kontrol eder. Geçen seferkinden başka bir anahtarla imzalayan sunucuya ancak adı yazılınca inanılır; eski anahtar bırakıldığı saniyeyle `servers` içinde kalır, ondan önceki kopyalar hâlâ iyidir. `--gone` denen ya da adresi artık başka bir adla cevap veren sunucu, rolü `gone` olarak satırını korur: ona artık hiçbir şey sorulmaz, kopyaları yine kanıtlanır ve açılır. Hepsi başka bir sırayla yazılana kadar listenin sırası kalır. `plan` saklayacak olanları seçer (listedeki, kendisi olmayan ilk iki sunucu), `alarms` içindeki adresleri korur ve her sunucunun alacağını yazar; o da `ansekai-copies set`'e gider. Ardından, `--later` verilmediyse, her sunucu ilk kopyasını yapar. Sonunda biri eksikse hatayla biter ve Done demez.

#### `ask_all`, `check_all`, `list`
Her sunucunun her etiketi ve hangilerinin tuttuğu: bu bilgisayarın bildiği anahtarlarla imza, önceki bir anahtar yalnızca bırakıldığı saniyenin altındaki numaralar için, sonra biçim. Yalnızca bilinen alanlar devam eder, her biri bir sayı ya da sözcüktür. Aynı numaralı ama etiketi farklı iki kopya söylenir; gelecekten gelen bir kopya da söylenir ve kullanılmaz: bütün iyi kopyaların önünde dururdu. `list` iyi olanı her kopyanın numarasıyla yazdırır; bir kopya gecikmiş, eksik ya da olması gerektiği gibi imzalanmamışsa 1 ile biter. Artık olmayan bir sunucu hiçbir zaman gecikmiş sayılmaz. Bu bilgisayardaki `copies/` içindeki kopyalar da bir sunucununkiler gibi kontrol edilir ve listede `this computer` olarak durur.

#### `try`, `pick`, `fetch`, `open_copy`
Ad verilmezse main ve en uzun süredir açılmamış node. `fetch`, hash tutana kadar kopyayı tutan sunuculara sırayla sorar, kopyanın sahibinden önce diğerlerine; çok yavaş vereni bırakır. `open_copy` bellekteki bir klasörde çalışır: `age -d`, sonra `UNPACK`, yalnızca tanıdığı dosyaları, yalnızca düz olanları ve bir boyuta kadar alan bir Python programı. `start_postgres` ağı ve yetkisi olmayan, verisi bellekte duran bir konteyner alır (Docker ya da Podman), yoksa bu bilgisayarın programlarını bir soket üzerinde. Döküm, orada hiçbir yetkisi olmayan `ansekai` kullanıcısı olarak geri konur ve sayılır: içine girilmiş bir sunucunun dökümü superuser olarak program başlatabilirdi. En son ağın sırrı kopyanın `secret.key` dosyasıyla açılmalıdır. `--keep` açılan dosyaları bırakır ve nerede olduklarını söyler. Hiç sunucu kalmadıysa `fetch` burada duran kopyayı alır. `thin_out` her sunucunun son sekiz kopyasını tutar, en yeni üçü dışında dört haftadan eskisini tutmaz.

#### `unlock`, `try_files`
`unlock` bir kopyanın kilidini `try` için de geri dönüş için de açar: klasörde yer, `age -d` ile `UNPACK`, ve içindekinin kendisi hakkında söylediği. `try_files` oyuncu dosyalarını taşıyan paketlerden birini alır, her seferinde başkasını, ve içindeki dosyaların kopyanın indeksiyle açılıp açılmadığına bakar. Bu bilgisayarda `python3-cryptography` yoksa yalnızca paketin kendisi kontrol edilir. İndeks, onu kim yazmış olursa olsun, her biri bir boyutla sınırlı satırlar halinde okunur. Listeyi ya da paketi kimse vermezse bu bir hatadır; `--keep` ile ya da hiç sunucu yokken yalnızca bir uyarıdır.

#### `away`
`main`, `node` ve `move`'un ortak yanı: seçenekler, adın listede ve adresin SSH için geçerli olup olmadığı, ve sondaki süreler (`stage`).

#### `bring`, `here`, `watch`
`bring`, `scripts/restore-here.sh`'i bir makineye koyar, `here` onu orada çağırır. Uzun süren orada kendi başına çalışır, `watch` üç saniyede bir ne kadar ilerlediğini sorar ve adımlarını gösterir. Cevap, adla okunan JSON'dur (`word`: yalnızca istenen türden bir değer) ve düz harflerle gösterilir. `bring` ayrıca sormadan çalışan bir SSH anahtarı ister; bir parola birkaç saniyede bir sorulurdu. Ctrl+C betiği bitirir ve asla bir sunucunun cevabı sayılmaz; `unfinished`, sahibin o an bilmesi gerekeni tutar, iki makinenin de durduğu gibi.

#### `KEEPER`, `remember`, `finish`
İşi ikinci bir Bash yapar (`ANSEKAI_RUN` onun klasörüdür). Birkaç satır Python olan `KEEPER` onu başlatır, Ctrl+C, kaybolan bir terminal ya da SIGTERM gelince hemen bitirir ve sonra kalanlara `finish` baksın diye onu çağırır: açılan kopya, onun için başlatılan PostgreSQL, koşunun klasörü ve `unfinished`'taki sözler. Bash bunu kendisi için yapamaz: bir pipe'ın iki programı arasındayken trap'i hiç başlamayacak olanı bekler. `finish`'in bilmesi gerekenler `remember` ile klasöre yazılır.

#### `machine`, `doors`, `is_off`
Bir şey değişmeden önceki bakışlar. `machine`: sistem ve PostgreSQL'i, yer, saat, portlar, üstünde bir şey olup olmadığı ve zaten hangi çalışmanın içinde olduğu. `doors` portları bu bilgisayardan, sunucular arasındaki portları da başka bir sunucudan yoklar; o sırada orada `restore-here.sh doors` cevap verir. `is_off`: eski makine SSH'a cevap vermez, başka hiçbir sunucu onu duymaz (`others`, `from_others`; duyan tek bir sunucuya yeniden sorulur, o da adıyla dışarıda bırakılabilir) ve sahibi kapalı olduğunu yazar. Aynı bakış, sunucu yeni makinede başlamadan hemen önce bir kez daha yapılır; çalışma kesilmişse soruyla birlikte, arada günler geçmiş olabilir. `from_others` sayılara yalnızca sınırlar içinde inanır ve başka bir şey söyleyen sunucunun adını yazar.

#### `settings_of`
Kopyanın `install.conf` ve `ansekai.env` dosyalarını metin olarak okur ve ikisini de yeniden yazar: `install.sh` için kalıbına uyan seçenekler, ve bilinen adların değerleri `ansekai.env.template` içine. Bilinmeyenin adı söylenir ve dışarıda kalır, sahibin başka bir sunucusuna götüren bir ad da öyle: araç ona bu adı yeni makineye çevirmesini söylerdi. Taşıma, son kopyanın ayarlarını sahibin gördükleriyle karşılaştırır (`settings_sum`). Sonra `secret.key`, `--sign-out` yoksa kopyaları imzalayan anahtar, ve `certificates.tar` içinden bu sunucunun adlarına ait düz dosyalar.

#### `pick_release`, `get_package`
Sunuculara sürümlerini sorar (`ansekai-copies release`), sürüm anahtarlarının listesini bu bilgisayardaki `root.pub` ile kontrol eder, en yeni liste hepsi için sayılır, sonra her manifest'e bakar. En yüksek numara kazanır; başka bir işlemci için olan ya da sunucunun çalıştırdığından eski olan değil: buna her sorudan önce bakılır, mesajda da devam etmenin iki yolu yazar. Taşımada manifest'i yalnızca eski makine verir, anahtar listesini her sunucu. Paketi bu bilgisayar üzerinden gelir ve `releases/` içinde kalır.

#### `bring_back`, `hand_over`, `send_files`, `settle`
`main` ve `node`'un yolu: bakışlar, kopya, sorular, bir main için kâğıt (`paper.sh`), makineye tek bir tar (`hand_over`), paket, dosya paketleri kimdeyse ondan (`send_files`), sonra orada `install` ve `finish`. `settle` hepsinin sonudur: `servers` içindeki satır yeni adresi alır, sonra DNS (`wait_for_names`), oyun portlarının hemen aldığı sertifika, diğerlerinin onu duyup duymadığı, kimin kopyalarını sakladığı ve ilk kopyası. `--sign-out` ile anahtarlarını bırakan bir node kodunu burada alır (`join_again`). `last_words` eski makineyle ne yapılacağını söyler. Makinede yarım bir çalışma duruyorsa aynı komut o kopyayla sürer. `names_of`, makinenin kendisine giden adları önünde Cloudflare duranlardan ayırır: onların nereye gittiğini kimse göremez, bu yüzden yalnız adları söylenir ve sertifikaya oyun portunda bakılır.

#### `move`, `back`, `done_moving`
`move` yeni makineyi çalışan sunucunun bir kopyasıyla hazırlar, bir kez daha sorar, eskisinin ayrılmasını sağlar (`work leave`) ve ancak o, bu çalışma için kesin olarak durduğunu söyleyince sürer. Bu bilgisayardaki `moves/<ad>` çalışmayı ve iki makineyi bilir. Odalara daha az süre veren ikinci bir çalışma sonlarını yaklaştırır, aynısıyla ya da daha çoğuyla yalnızca izler (`ends_sooner`). `back` önce eski makinede `halt` der, sonra yenisini durdurur, orada hiçbir şey başlamadıysa onu boşaltır, ve eskisinin kalmasını sağlar (`stay`). `done_moving` eski makineyi boşaltmadan önce sunucunun orada çalışıp çalışmadığına, adının oraya götürüp götürmediğine ve başka bir sunucunun onu duyup duymadığına bakar.

### `Ansekai/deploy/release.sh` — sürümleri derler, imzalar, doğrular, kurar, geri alır ve dağıtır

En büyük betik. Birçok komutu olan tek dosya (en alttaki `case "$command"` bölümüne bak). Main üzerinde ve her node üzerinde çalışır. Root olarak önce `own_state` çağırır.

#### Sabitler
`ROOT=/opt/ansekai`, `RELEASES=$ROOT/releases`, `WORK=$ROOT/build` (konteynerin derleme ağacı ve önbellekleri), `ETC=/etc/ansekai`, `STATE=/var/lib/ansekai-release` (root'un kendi durum klasörü: sunucu kullanıcısı buraya yazamaz), `OLD_STATE=/var/lib/ansekai/release` (eski sürümlerin durumu tuttuğu yer; sunucu kullanıcısına ait olduğu için güvenilmez), `UPDATE=/var/lib/ansekai/update` (`request.json`, `status.json`, `take.json`, `take-state.json` dosyalarının bulunduğu sunucu kullanıcısı klasörü), `CONF=$ETC/install.conf`, `IMAGE=docker.io/library/debian:13@sha256:...` (digest ile, böylece yeri değişen bir etiket hiçbir şeyi değiştirmez), `MAX_PACKAGE` = 1 GiB (`curl`'ün bir paket için alacağı en fazla bayt), `KEEP=/run/ansekai-keep-release` (bir sonraki başlangıç sürüm aramaz). Her `python3`, `-I` ile çalışır: root'un o an bulunduğu klasörden hiçbir modül yüklenmez.

#### `say` / `fail`
install.sh'deki gibi.

#### `attempt`
`attempt <işlev> [argümanlar]`, başarısızlığı betiğin sonu olmayan bir şeyi çalıştırır ve çıkış kodunu `outcome` içinde bırakır. `set -e` ile bir alt kabukta çalışır ve kendi satırında çağrılır: `if f`, `f ||` ya da `f &&` içinde bash, `f`'nin içindeki her hatadan sonra sürer.

#### `clear_away`
`clear_away <path>`: `AWAY` saniye (60, sunucunun bir başlangıcından önce 10) süren ve hata vermeyen `rm -rf`; başka bir kullanıcının olan ve hâlâ yazıyor olabileceği şeyler için.

#### `field`
`field <json> <key>`, bir JSON dosyasının bir alanını yazdırır (yoksa boş). python3 ile.

#### `count`
`count <json> <key>`, 0 ile 2^53 arasında bir tam sayı yazdırır, yoksa 1 koduyla çıkar. Neden: değer `(( ))` içine girer; orada `a[$(cmd)]` gibi bir metin root olarak çalışır, dev bir sayı da taşardı. Yalnızca gerçek tam sayılar geçer. Dosya olarak `/dev/stdin` de verilebilir.

#### `server_file`
`server_file <yol> [en fazla bayt=4096]`, sunucunun yazdığı bir klasördeki bir dosyanın başını yazdırır. Python klasörü ve dosyayı `O_NOFOLLOW` ile, dosyayı ayrıca `O_NONBLOCK` ile açar ve yalnızca açtığı şey düz bir dosyaysa okur. Böylece sunucu araya ne zaman ne koyarsa koysun, bir bağlantı hiçbir şey vermez ve bir FIFO kimseyi bekletmez. Okuyamazsa hiçbir şey yazdırmaz. `take.json`, `request.json`, `status.json` ve eski durum klasörü için kullanılır.

#### `key_id`
release-keys.sh'dekiyle aynı fikir, `sha256sum` ile.

#### `seen`
`seen <name>`, `$STATE/<name>` (`release` ya da `keys`) dosyasını okur = bu sunucunun gördüğü en yüksek sıra; varsayılan 0. Eski bir sürümden bir elektrik kesintisinin boş bırakabileceği bir dosya, bu sunucuda olanı sayar (`running` ya da anahtar listesi). `^[0-9]{1,18}$` ile eşleşmelidir, yoksa `fail`.

#### `release_name`
Bir sürüm adı için regex kontrolü: `^[0-9A-Za-z][0-9A-Za-z._+-]{0,63}$` ve `..` yok. Ad yollara girer, bu yüzden güvenli olmalıdır.

#### `is_release`, `answered`, `doubt`, `mark`, `unmark`, `answers_now`, `proves_itself`
`is_release <version>`: `releases` içinde klasörü olan geçerli bir ad. `mark`, buradaki kontrolünü geçen bir sürümün klasörüne `answered` dosyasını yazar ve `failed`'ı siler, `unmark` tersini yapar, `answered` sorar. `doubt <version> <sebep>`, paketin yanına `ansekai-<version>.unproven` yazar: bir sürümün klasörü paketinden önce gider ve `announce` bunu bilmelidir. `build` onu henüz kimsenin kontrol etmediği bir sürüm için, `unmark` başarısız olmuş biri için yazar, `mark` kaldırır. `answers_now`, sunucunun o anda bir sürümün klasöründen çalışıp çalışmadığını ve `health`'in tutup tutmadığını sorar (`TRIES` onun 50 denemesini değiştirir), tutuyorsa onu işaretler. `proves_itself` işaretli bir sürüm için doğrudur; eski bir `release.sh`'in işaretsiz bıraktığı bir sürüm için de, şimdi cevap veriyorsa.

#### `left`, `leave_alone`
`went-back`, bu sunucunun geri döndüğü sürümlerin sıralarını tutar. `left <sıra>` birinin aralarında olup olmadığını sorar; öyleyse bir başlangıç onu kendiliğinden almaz. `leave_alone <sıra>` birini ekler. Kontrolünü geçen bir sürüm kendi sırasına kadar olanları kaldırır.

#### `others`
`others <version>`: bir sürümden geri dönülecek sürümler, en iyisi önce: cevap vermişse `previous`, sonra cevap vermiş diğerleri (en yeni işaret önce), sonra işareti olmayanlar: `from`, `previous`, en yeni klasörler. Burada başarısız olmuş hiçbiri.

#### `own_state`
`$STATE` klasörünü root'a ait yapar (755). Bir kez (işaret dosyası `moved`), eski klasör varsa ve gerçek bir dizinse, yalnızca kontrol edilmiş değerleri kopyalar (`server_file` ile okunur): `release` ve `keys` (rakamlar) ve `previous` (geçerli bir ad), ve yalnızca zaten yoksa. Sonra `moved` dosyasına dokunur ve eski klasörü `clear_away` ile siler. Her root çalıştırmasının başında ve `apply`, `take` içinde çağrılır.

#### `put`
`put <path> [owner]`, stdin'i bir dosyaya güvenli biçimde yazar: Python klasörü `O_NOFOLLOW` ile açar, `O_EXCL|O_NOFOLLOW` ile bir `.part.<random>` dosyası oluşturur, açık tanıtıcı (descriptor) üzerinde sahibi ve 644 modunu ayarlar, sonra yeniden adlandırır. O adda bir klasör varsa önce silinir, bir dosya bir klasörün üzerine yeniden adlandırılamaz. Hiçbir çağrı, sunucu kullanıcısının bir bağlantıyla değiştirebileceği bir adı izlemez. `request.json` ve `take-state.json` için kullanılır.

#### `valid_keys`
`valid_keys [liste]`: bir listeyi, ad verilmezse `$ETC/release-keys.json` dosyasını, `$ETC/root.pub` ile denetler (imza `.sig` içinde), sırasının en az `seen keys` kadar olmasını ister, iptal edilmemiş id'leri satır satır yazdırır. `root.pub` ya da liste yoksa başarısız olur.

#### `key_file`
`key_file <liste> <id> <outfile>`, listedeki bir anahtarın PEM'ini `openssl` için yazar.

#### `glibc`
Bu makinenin glibc sürümünü yazdırır (`ldd --version`).

#### `signed`
`signed <manifest> [liste]`: manifest ve `.sig` var olmalı; manifestin `key` değeri listenin `valid_keys` çıktısında olmalı; imza o anahtarın açık kısmıyla doğrulanmalı. Bu sağlanana kadar manifestin hiçbir kısmı kullanılmaz.

#### `is_package`
`is_package <dosya> <manifest>`: dosyanın sha256'sı manifestin adını verdiği mi.

#### `verify`
`verify <manifest>`: `signed`, sonra sıra `seen release` değerinden düşük olmamalı, paket dosyası var olmalı ve sha256 değeri manifestinkine eşit olmalı, `arch` değeri `uname -m` ile eşit olmalı, manifestin `glibc` değeri bu makinenin glibc'sinden yeni olmamalı (eski glibc'de derlenmiş bir ikili yeni olanda çalışır, tersi olmaz). "release X, sequence N, signed by K: good" yazdırır.

#### `port`
`port <name>`, `install.conf` içinden `name=` değerini okur (son eşleşme).

#### `health`
`health [server_port] [panel_port]`: en fazla 50 deneme, 2 sn arayla; sunucu ve panel, `ansekai-backend`'in aynı sürecinden üst üste altı kez cevap verene kadar: açılıp cevap veren ve yeniden ölen bir sunucu sağlıklı değildir. Argüman verilmezse portlar `install.conf` içinden gelir (`port` ile), orada yoksa 4000 ve 3000. `http://127.0.0.1:<server>/api/health` (2 sn zaman aşımı) ve `http://127.0.0.1:<panel>/` (5 sn) çağrılır. 100-599 arasındaki her HTTP durumu "canlı" sayılır (503, veritabanının yok olduğu ama sunucunun çalıştığı anlamına gelir; bir node göstermediği sayfalar için 404 yanıtlar). Yalnızca "bağlantı yok" kapalı demektir. 0 ya da 1 döner. `release.sh health` komut satırı argüman geçmez.

#### `machine_there`, `later`, `blame`
`machine_there`, `storage_there` tutuyorsa ve PostgreSQL sunucunun girişini alıyorsa (`network "SELECT 1"`) tutar. `network`'ün okuyamadığı bir adres eksik bir şey sayılmaz. Tutmadığı sürece hiçbir sürüm cevap vermez ve hiçbiri suçlu değildir. `later` bunu söyler, `ansekai-release-confirm.service`'i başlatır ve 75 ile biter; unit'te `RestartForceExitStatus=75` vardır, her dakika yeniden kontrol eder. `blame <version>`, bir sürüm cevap verince çağrılır: `accused` içindekinin işareti kalkar ve sırası `went-back`'e girer, cevap veren o değilse. Dosya geri dönüşten önce yazılır, bu yüzden oradaki bir kesinti hiçbir şeyi unutturmaz; bir kurulum ve bir rollback onsuz başlar.

#### `restart`
`daemon-reload`, sonra `ansekai-backend`, `ansekai-panel` ve etkinse `ansekai-docs`, her biri `systemctl reset-failed` ardından yeniden başlatılır: systemd on saniyede birkaç başlangıçtan sonra, durmadan ölen bir sunucuda olduğu gibi, yeni bir başlangıcı reddeder; önceki sürüm yine de başlamak zorundadır. Başlamayan biri söylenir ve hiçbir şeyi bitirmez, kararı `health` verir.

#### `of_server`
`of_server <özellik>`: `systemctl show` ile `ansekai-backend`'in bir özelliği, üç deneme. systemd cevap vermezse hiçbir şey yazmaz: bu "bilmiyorum" demektir, `drain` yeniden sorar ve bunu durmuş bir sunucu saymaz.

#### `node_of`, `exchange`, `turn_node`
`node_of <version>`, bir sürümün hangi Node.js için derlendiğini kendi `install.sh`'indeki `NODE_VERSION=` satırından yazdırır; satır başından okunur, bu yüzden orada kalır. `turn_node v<version>`, o klasör varsa `/opt/ansekai/node`'u tek bir yeniden adlandırmayla ona götürür. Eski bir sunucuda `node` gerçek bir klasördür: link ile tek adımda yer değiştirir (`exchange`, `renameat2`), bunu yapamayan bir dosya sisteminde iki yeniden adlandırmayla, ve silinir. `node` komutu aynısını ve `tidy_nodes`'u kendi kodunu derleyen bir sunucu için yapar.

#### `adopt`
Yerinde derlenmiş bir sunucu için: `version` dosyasıyla `releases/built-<utc time>/` klasörünü yapar, `current` bağlantısını ona verir, `src` ve `deps` klasörlerini oraya taşır ve her birinin eski yerine hemen bağlantısını koyar (`links`): kurulum nerede biterse bitsin sunucu oradan başlar. Böylece ilk paketin geri dönebileceği bir "önceki sürüm" olur. `apply` onu ancak migration'lar çalıştıktan sonra çağırır; daha önce başarısız olan bir paket hiçbir şeyi değiştirmez. Yarıda kesilen bir taşıma kaldığı yerden devam eder. Yeni bir sunucu (`src` yok) hiçbir şey yapmaz.

#### `links`
`/opt/ansekai` içindeki `src` ve `deps`, yerlerinde değilse `current/src` ve `current/deps`'e götürülür. `adopt`, `switch` ve sunucunun her başlangıcı çağırır. `node` yoksa yeniden sürümün Node.js'ine, o da yoksa oradaki en yenisine götürülür.

#### `own_pages`
`own_pages <sürüm klasörü> [unit klasörü]`: panelin ve docs'un `.next` klasörünü, unit'lerinin adlandırdığı kullanıcıya (`User=`) verir; bu sunucunun ya da verilen klasörün unit'lerine göre: `ansekai-web` ve `ansekai-docs`, 1.18'e kadar ikisi için de `ansekai-web`. Yoksa bu kullanıcıları oluşturur (`page_user`). Bir sürümdeki başka her şey root'un kalır. `switch` çağırır: `apply` sürümün unit'lerini verir, bir geri dönüş buradakileri. `install_release`, klasörü zaten burada olan 1.18'e kadarki bir sürüm için çağırır, onun kendi `release.sh`'i çağırmazdı.

#### `keep_docs`
`keep_docs <src içeren klasör> <sürüm klasörü>`: docs getirmeyen bir sürüme bu sunucunun çalıştırdığı docs'u koyar. Root'un olanı root kopyalar. `.next` sayfalarındır ve onu bu sırada değiştirebilirler, bir klasörü bağlantıya da çevirebilirler: sahibi olan kullanıcıyla okunur, `ansekai-docs` olarak yazılır, önbelleği alınmaz ve en çok on dakika sürer. Başarısız olursa sürüm docs'suz kurulur, docs hiçbir sürümü engellemez.

#### `switch`
`switch <version>`: önce `own_pages` ve `turn_node` çalıştırır, sonra `current` bağlantısını `current.next` ve atomik bir `mv -T` ile `releases/<version>` klasörüne çevirir (tek bir yeniden adlandırma, asla iki sürümün yarı yarıya karışımı değil); `src` ve `deps` symlink değilse onları `current/src` ve `current/deps` symlink'leri yapar.

#### `installed`
`current`'ın gösterdiği sürümün adı, yoksa hiçbir şey.

#### `record`, `place`, `lead`
`record <dosya> <metin>` root'un bir dosyasını bütün olarak yazar: diske işlenip yeniden adlandırılan bir `.part`, 644. `place <manifest> <hedef>` aynısını bir manifest ve `.sig` dosyası için yapar. Bir elektrik kesintisinden sonra ya da dolu bir diskte eski içerik ya da yenisi vardır, asla yarısı değil. `lead <ad> <dosya>`, `<ad>.sig` ve `<ad>` bağlantılarını bir dosyaya ve yanındaki imzaya birer yeniden adlandırmayla çevirir. Onları okuyan önce adı izler ve imzayı bulduğu dosyanın yanından alır (`readlink -f`, sunucuda `signed_manifest`); böylece iki adım arasındaki bir kesinti bir metni başkasının imzasıyla eşleştirmez.

#### `lock`, `let_go`
`lock <flock seçenekleri>`, 8 numaralı tanıtıcıda `$LOCKS/install` kilidini alır ve başlattığı betiklere kilidin tutulduğunu söyleyen `ANSEKAI_INSTALL_LOCK`'u dışa aktarır. Aynı anda tek kurulum; sunucunun bir başlangıcı (`-n`) sürümü kilidi tutan kuruluma bırakır, ondan sonraki unit bekler. `$LOCKS` klasörü yalnızca root'undur (700), çünkü bir kilit dosyasını açabilen onun kilidini de tutabilir; başka bir kullanıcıyla çalışan programlar tanıtıcılar kapalı başlatılır (`8>&-`, `9>&-`). `let_go`, devam eden bir betikte onu geri verir.

#### `running`
Burada çalışan sürümün sırasını ve adını yazdırır, yoksa `0` ve hiçbir şey. Ad, `current` içindeki `version` dosyası, sıra `current/manifest.json` içindekidir; daha eski bir `release.sh`'nin açtığı klasörde manifest yoktur, o zaman aynı adı taşıyorsa `$STATE/manifest.json` sayılır.

#### `system_whole`
Sunucunun çevresindeki unit'lerin, betiklerin ve ayarların çalışan sürümle mi, yoksa o zamandan beri geri dönülmüş daha yeni biriyle mi geldiği: `$STATE/system` dosyası, `install.sh`'i onları en son bitirmiş olan sürümün sırasını ve adını tutar; biri onları değiştirirken `none` yazar. Onu `system changes` / `system done` komutu yazar, `install.sh` çağırır. Yerinde derlenmiş bir sunucunun ve `migrate.sh` getirmeyen bir sürümün karşılaştıracağı bir şey yoktur.

#### `migrate`
`migrate <version>`, sürümün kendi `scripts/migrate.sh` betiğini onun klasöründe çalıştırır. Önceki bir sürümde bu betik yoktur, onun sunucusu migration'ları açılırken çalıştırır.

#### `apply`
`apply <manifest> [yes|no]`. `$ETC/hold-release` varsa hata verir (`not_held`: sahibi bu sunucuyu dondurmuştur). Doğrular. Kilidi alır. Burada hiç cevap vermemiş bir sürüm yeniden açılır (`put_away`), yerinde olan ya da çalışan sürüm değilse: başarısız olmuş ya da bir kesintinin bıraktığı bir sürümün sorunu dosyaları olabilir. Hedef klasör yoksa: paketi `<version>.part` içine `--no-same-owner` ile açar (kim paketlemiş olursa olsun dosyaları burada root'undur), chmod 755, `version` yazar, diske işler, yerine yeniden adlandırır. Sonra `own_state`; önceki sürümün kendi klasöründe manifesti yoksa oraya konur; yeni sürümde `Docs` yoksa ama öncekinde varsa `keep_docs`.
Ardından önceki sunucu hâlâ hizmet verirken `migrate`: başarısız olursa hiçbir şey değişmemiştir ve mesaj, bir tablo dolu kalırsa nasıl devam edileceğini söyler. Sonra `adopt`, ardından `from` (yerinde olan) ve `trying` (`<sıra> <ad>`) yazılır, manifest sürümün klasörüne konur. Yerindeki sürüm burada cevap vermişse (`proves_itself`) `previous` o olur; vermemişse, cevap veriyorsa sunucunun altında hâlâ çalışan sürüm. Durdurulmuş (`inactive`) ya da sunucusu cevap verip sayfaları vermeyen bir sunucudaki işaretsiz sürüm de burada çalışmıştır, `previous` o olur. `trying`'in adlandırdığı bir sürüm, işareti ne derse desin, yalnızca şimdi cevap veriyorsa sayılır. Hiçbiri değilse olduğu gibi kalır. Sonra `switch`, manifest ve `keys` `$STATE` içine konur, `prune`. Yerinde olan ve cevap vermiş bir sürüm yeniden denemeye alınmaz. `yes` ile: `restart` ve `confirm`. "release X is in place" ya da "is installed" yazdırır. Çağıranlar: `install.sh` (`no` ile: yeniden başlatma ve `confirm` sonra gelir), CLI; orada yalnızca dosyalar gelir, kalanı bir sonraki başlangıç getirir.

#### `put_away`
`put_away <klasör>`: bir sürümün klasörü `releases` içinde, dolu bir diskte de yer istemeyen tek bir yeniden adlandırmayla adından çıkar, sonra `clear_away`: sayfaları hâlâ çalışıyor ve oraya yazıyor olabilir.

#### `prune`
Çalışan sürümün, öncekinin, `latest.json`'ın adlandırdığının ve cevap vermiş bir tane daha sürümün klasörünü ve paketini tutar. Kullanılanlar adlarıyla kalır; böylece bir gün yanlış giden bir saat hiçbirini götürmez. Bir kesintinin bıraktığı klasörleri ve indirmeleri, paketi gitmiş `.unproven` dosyalarını, tutulan hiçbir sürümün adlandırmadığı Node.js'leri de siler (`tidy_nodes`). `attempt` ile çalışır: bir şey silinemezse orada durur ve kurulum sürer.

#### `program`
`ansekai-backend`'in şu an çalışan programının yolu; sürümünü adlandırır. Çalışmıyorsa hiçbir şey.

#### `confirm`
Yerinde olan sürümün denemesini bitirir. `trying` yoksa yalnızca `health` çalıştırır ve tutarsa sürümü işaretler. Varsa, içindeki ad ne olursa olsun, `current`'ın götürdüğü sürüm cevap vermelidir: bir kesinti geçişten önce ya da bir geri dönüşün ortasında gelmiş olabilir. Sunucu hâlâ başka bir sürümü çalıştırıyorsa (`program`, sürecinin yolu) ya da çalışmıyorsa servisleri yeniden başlatır, sonra `stands` sorar. Bundan önce storage'ın diski (`storage_there`), başarısız bir kontrolden sonra `machine_there` gelir: bir şey yerinde değilse `later` onu bitirir. Tutarsa: `mark`, manifestin iki kopyası bir kez daha yazılır (bir manifest ile imzası arasına bir kesinti girmiş olabilir), `release` sırayı alır, ona kadarki sıralar `went-back`'ten çıkar, klasörü gitmişse `previous` `from` olur, `trying` ve `from` gider, `offer`. Tutmazsa: sırası ve adı `$STATE/accused` içine yazılır, sonra `go_back` ve "release X failed its health check, Y runs again" ile `fail`. Çağıranlar: `install.sh`, `apply ... yes`, `update`, `ansekai-release-confirm.service`. Bir başlangıçtan sonra komut, kontrol tuttuysa, hiçbiri cevap vermiyorsa ve bir geri dönüşten sonra sistem bütün değilse ağın sürümüne bakar.

#### `stands`, `take_units`, `of_nobody`, `of_somebody`
`stands <version>`: yerindeki sürüm cevap veriyor mu. `health`; tutmazsa `take_units`, üç servisin unit'lerinden farklı olanların yerine bu sürümün getirdiklerini koyar (link olan kalır), bir sonraki başlangıç bütün sistemini yeniden kursun diye `system` `none` der ve bir kez daha dener. Daha önce cevap vermiş ve sunucusu ayakta olan bir sürüm `health`'in süresini ikinci kez alır: yavaş bir makinede daha eskisi bundan iyi değildir. `of_nobody`, bırakılmış bir sürümün sırası sürerken `system`'ın söylediğinin önüne `none` yazar, `of_somebody` o sürüm buradaki unit'lerle cevap verince onu geri alır. `take_units`'ten ya da kesilen bir kurulumdan sonra yalnızca `none` vardır ve kalır.

#### `go_back`, `put_back`, `leave`, `hand_back`, `knows_its_number`, `not_elsewhere`
`go_back [sürümler]`: önce verilen sürümler, sonra `others`'ınkiler, hiçbiri iki kez değil. Buradan sonra `system` `none` ile başlar (`of_nobody`). Her birinin sırası gelir: `leave`, `hand_back`, `restart`, `stands`. `knows_its_number <version>`, sürüm `220_office.sql` migration'ından önceyse ve bu main bir kopyadan geri geldiyse, altına daha eski bir yedek konduysa ya da yerini başka bir makine aldıysa (`office.papers` içinde bir kağıt, ya da `office.here` içinde 1'den büyük bir numara veya bekleyen ücretler vardır) onu dışarıda bırakır: öyle bir sürüm, bu makinenin hâlâ main olup olmadığını sormadan ücret alır ve emir verirdi. Bir node her sürüme dönebilir. `rollback` ve `announce` da ona sorar; cevap vermeyen bir veritabanı evet sayılır. `hand_back <version>`, `216_usage_told.sql` migration'ından önceki bir sürüm içindir: o, hesapların main'de kullandığını yalnızca adsız bir satırda bilir; bu yüzden sunucu dururken tek bir ifade hepsini sunucunun rolüyle oraya taşır. Öyle bir sürüm, adın altındaki satırı başka bir sunucunun sanır ve kullanımı planın üstüne bir kez daha verirdi. İlk cevap veren işaretlenir ve `previous` olur, suçlanan başarısız sayılır (`blame`), vermeyenlerin işareti kalkar, `of_somebody`, ve en son `trying` gider. Hiçbiri vermezse ya da başarısız birinden sonra `machine_there` tutmuyorsa sorun sürümlerde değildir: `put_back` başladığı sürümü kendi unit'leriyle ve denemede yeniden yerine koyar, hiçbir işaret değişmez ve `later` ile biter. Hiçbirinin cevap vermediği bir turdan sonra `trying`'in üçüncü bir sözcüğü vardır, `alone`: bundan sonra bir başlangıç, bir kurulum ya da elle `ansekai-release confirm` gelene kadar yalnızca ona bakar. `leave <version>`, yeniden başlatması olmayan geçiştir: önce `trying`, sonra `switch`, o sürümün manifesti `$STATE` içine geri konur (yerinde derlenmişse kaldırılır). Dolu bir disk onu durdurmaz. `not_elsewhere`, sunucu 78 ile bittiyse `go_back` ve `rollback`'i hiçbir şey değişmeden bitirir: adı artık sunucu olan başka bir makineye götürüyordur. Bunun suçu hiçbir sürümde değildir ve `life`'tan önceki bir sürüm cevap verir, şimdiki sunucunun yanında çalışırdı.

#### `abandon`
`abandon <manifest>`: geçiş ile `confirm` arasında duran bir kurulum içindir; başka bir sürümün denemesini bitirmek ona düşmez. `from`'daki sürüm, onu hiç kimse kontrol etmediyse `others`'ın ilki geri gelir. Sunucu hâlâ onu çalıştırıyorsa hiçbir şey yeniden başlamaz: `take_units`, `leave`, ve daha önce cevap verdiyse `trying` gider. Yenisinde bir şey çalıştıysa `go_back`. Sürüm yanlış bir şey yapmamıştır, bu yüzden `went-back` olduğu gibi kalır. Yeni bir sunucuda önceki yoktur, sürümü bir sonraki başlangıç kontrol eder.

#### `rollback`
Elle: kilidi alır, `machine_there` tutmuyorsa hiçbir şeyi değiştirmeden hata verir, çalışan sürümün cevap verip vermediğini sorar (`proves_itself`, on deneme: işareti olmayan şimdi alır), `leave_alone`, önce önceki, ikinci olarak çalışan sürümle `go_back`, "back on X" yazdırır. Önceki sürüm cevap vermezse çalışan sürüm yeniden çalışır ve komut hata verir. Üst üste ikincisi reddedilir, daha geride bir adım yoktur. Bir sonraki başlangıç, bıraktığı sürümü kendiliğinden almaz; main'in bir isteği ya da `update` alır.

#### `offer`, `renumber`
`offer <sıra>`: sürüm anahtarı olan bir sunucuda, götürdüğünden daha yeniyse `latest.json`'ı `release-<sıra>.json` dosyasına çevirir. `renumber <manifest>`: burada çalışan sürümün, bir `announce`'tan sonra olduğu gibi, yeni bir sırası vardır: yalnızca `system` ve `release` içindeki numaralar ve manifestler değişir, hiçbir şey yeniden başlamaz. Bütün olan unit'ler ve betikler, bu sunucunun geri döndüğü daha yeni bir sürümünkiler de, yeni numarayla bütün kalır: `system` numarayı alır ve onların adını tutar. Sürümün klasöründeki manifest en son gelir, ondan önceki bir kesinti hepsini yeniden yaptırır.

#### `release_key`
Main üzerinde: `$ETC/release.key` yoksa ya da boşsa bir Ed25519 anahtarı (600 modlu bir `.part`, diske işlenir ve yeniden adlandırılır) ve `release.pub` üretir, id'sini ve kök anahtarla imzalama adımlarını yazdırır (`release-keys.sh sign`, scp, `release.sh keys`).

#### `drain`
`drain [hours=24]`: sunucudan yeni oda almamasını ister ve odaları bitene kadar bekler. `ansekai-backend` aktif değilse hemen döner. Gerçek bir klasör olmayan bir `$UPDATE`'i değiştirir, `ansekai` sahipliğinde oluşturur ve zaten yoksa `request.json` dosyasına `{"deadline": <ms>}` yazar (`put` ile) (daha önceki bir istek son tarihini korur: yönetici onu yakınlaştırmış olabilir). Sunucunun söylediği bir son tarih yalnızca bu drain'inkinden önceyse sayılır, sunucu onu erteleyemez. Sunucunun yazılamayan bir klasörü (`ask_to_end`) beklenmez. Sonra her 10 sn'de döngü:
- Son tarihin iki dakika sonrası, ya da başlangıçtan beri sayılan o kadar saniye: şimdi kurar, hem de sunucunun yazdığı hiçbir şeye bakmadan (sunucu kalan odaları son tarihte kendisi kapatır).
- Sunucu artık çalışmıyor: odaları bitmiştir. systemd'nin cevap vermemesi bu değildir, yeniden sorulur (`of_server`).
- Sunucu, aralarında on dakika olmayan üç kez başladı: odaları her seferinde onunla biter, "installs now".
- `request.json` yok: sunucu yeniden başlamıştır ya da başka bir güncelleme bitip yeniden oda almasına izin vermiştir. Günlük bunu söyler, dosya yeniden yazılır ve bekleme sürer.
- 30 sn sonra `status.json` yok: "a build from before updates", şimdi kurar.
- `status.json` bir kez `server_file` ile okunur, içindeki `rooms`, `at`, `deadline` değerleri `count` ile; okunamayan değerler: "installs now" (test bunu denetler).
- `at` 60 sn'den eski: sunucu rapor vermeyi bırakmış, şimdi kur.
- oda yok ve en az 30 sn beklendi: "no room is left" (ev sunucuların, sunucunun oda almadığını öğrenmesi birkaç saniye alır).
- Her 5 dakikada bir ilerleme satırı yazdırır.
Yan etkiler: sunucunun klasöründeki dosyalar, `chown -h`.

#### `undrain`
`request.json` dosyasını siler: sunucu yeniden oda almaya başlar.

#### `storage_there`
Oyuncuların dosyaları yerinde olmayan bir diskteyse hata verir ve disk dönünce sunucunun `systemctl start ansekai-backend` istediğini söyler. Orada bir disk olması gerektiğini yalnızca root'un yazdığı söyler: yolun yazıldığı yerde, linklerinin gittiği yerde ya da onların üstünde `/etc/fstab`'ın bağlı olmayan bir satırı ya da bir mount unit'i, ve `/var/lib/ansekai` dışında olup yerinde olmayan bir `ANSEKAI_STORAGE_PATH`. Disk olmadan başlayan bir sunucu yüklemeleri boş bir klasöre alırdı. Çağıranlar: odalar bitmeden önce `update` ve `install_release`, `confirm` ve `machine_there`, ve `install.sh`'in bir şey yazmadan önce çağırdığı `storage` komutu. Sunucunun unit'inde varsayılan yol için `RequiresMountsFor` vardır.

#### `install_release`
`install_release <manifest> <now yes|no> [install.sh options]`. Doğrular, paketin yalnızca `./src/Ansekai/deploy` kısmını geçici bir klasöre açar (`--no-same-owner`), çıkış için bir trap ayarlar (ne olursa olsun sunucu yeniden oda alır ve geçici klasör gider), `now=yes` değilse `drain` çalıştırır, sonra paketlenmiş `install.sh --package <manifest> <options>` komutunu çalıştırır. Sürümün kendi install.sh dosyasını çalıştırır çünkü bir sürüm sistemi de değiştirebilir. Çağıranlar: CLI `install` (`ship.sh`'in çalıştırdığı), ve `update`.

#### `last_sequence`
Main'in şimdiye kadar verdiği en yüksek sıra: `$ETC/release.sequence`, ya da daha yüksekse veya o dosya kaybolduysa en yüksek `release-<n>.json`.

#### `sign_manifest`
`sign_manifest <version> <package>`: sıra = `last_sequence` + 1; `$RELEASES/release-<seq>.json` dosyasını `version, sequence, package, sha256, arch, glibc (<package>.glibc içinden), key (release.pub'ın id'si), made (UTC zamanı)` ile yazar, ayrıca `/etc/apt/sources.list.d/caddy-stable.list` varsa `"caddy": "upstream"` ekler (o zaman bunu kuran her sunucu da Caddy'nin deposuna geçer). `release.key` ile imzalar, yeni sırayı kaydeder ve yolu `manifest` değişkeninde bırakır. Manifesti henüz hiçbir node görmez, onu `offer` ve `announce` gösterir.

#### `build`
`build <Ansekai Tsunagi Kura [Docs] içeren klasör>`: klasörleri kontrol eder, `release_key` çalıştırır, bu sunucunun sürüm anahtarına izin veren imzalı bir anahtar listesi ister, yoksa `podman` kurar. Repoları `$WORK/src` içine root'un olarak rsync ile kopyalar (install.sh ile aynı hariç tutmalar). Docs yalnızca `install.conf` içinde `docs=` varsa derlenir (sayfaları site adresini içerir), yoksa `Docs` ağaçtan kaldırılır. `$IMAGE` ile `podman run --rm --network host` çalıştırır; src/deps/node/cache bağlamaları sunuculardakiyle aynı yollardadır (RPATH ve okuma yolları ikili dosyanın içine yazılır); `ANSEKAI_SITE_URL` (`docs.env` içinden) ve `ANSEKAI_BACKEND_URL` geçirilir; içeride `install.sh --build-only` çalışır ve glibc sürümü `src/.glibc` içine kaydedilir. Sonra paketler: `ansekai` ikilisini, (varsa) `migrations`, `cql`, `mail` klasörlerini, tüm `deploy` klasörünü ve `deps/lib` klasörünü kopyalar. İç fonksiyon `site <from> <to>`, bir Next.js standalone derlemesini, onun `.next/static`, `public` ve `server.mjs` dosyalarını kopyalar (site `output: "standalone"` ile derlenmemişse bir ipucuyla `fail` eder). `ansekai-<UTC date-time>.tar.gz` olarak 0 numaralı sahiple tar'lar (sürüm = o zaman damgası), `.glibc` dosyasını yanına taşır, `sign_manifest` çağırır ve `built.json`'ı manifeste çevirir; `install.sh --release` onu oradan alır. Paket ve manifesti, bir ad oraya götürmeden önce diskte olur. `$LOCKS/build` üzerindeki bir kilit, ikinci bir derlemeyi ağacın dışında tutar.

#### `keys`
`keys <list> <signature>`: `root.pub` ister; iki dosyayı kendi klasörüne kopyalar, böylece denetlenen ile kurulan aynıdır; listenin imzasını doğrular; listenin sırası buradaki listeninkinden büyük olmalı (`keys_here`: liste yoksa ya da imzası tutmuyorsa 0, böylece yarım bir listenin yerini her iyi liste alır) ve `seen keys` değerinden küçük olmamalıdır. Aynı listenin yeniden gelmesi sorun değildir. Liste, `.sig` dosyasıyla birlikte `release-keys-<sıra>.json` olur, `lead` `release-keys.json`'ı ona çevirir, eskiler gider. İzin verilen id'leri yazdırır.

#### `announce`
`announce [version]`: main üzerinde zaten bulunan bir paket için yeni bir manifest imzalar (daha yüksek sıra). Varsayılan sürüm = `$STATE/previous`. Bir geri almanın (rollback) diğer sunuculara ulaşma yolu budur: sıralar asla düşmez, bu yüzden geri alma yeni bir manifesttir. Bu main'in geri döndüğü bir sürümü ve derlenip burada hiç kurulmamış olanı reddeder: node'lar yalnızca main'de cevap vermiş olanı alır. Main o sürümü kendisi çalıştırıyorsa `renumber` ona yeni numarayı verir. Sonra `latest.json` ona götürür. O zamana kadar main'in bıraktığı sürümün dağıtımı bekleyen node'lara gitmeye devam eder, bu yüzden yönetici main'de `rollback`'ten önce onu duraklatır.

#### `network`
`network "<SQL>"`: `ansekai.env` içindeki `DATABASE_URL` ile, sunucunun kendi rolü olarak `psql` ile bir sorgu çalıştırır (asla postgres olarak değil, çünkü tablolara yerleştirilmiş bir view ya da fonksiyon superuser olarak çalışırdı). URL'yi sıkı bir regex ile ayrıştırır, parolayı sürecin ortamındaki `PGPASSWORD` içinde geçirir, 10 sn bağlantı zaman aşımı, ayırıcı `|`. URL ayrıştırılamazsa 1 döner. Cevap sunucunun yazdığı tablolardan gelir, yani dosyaları gibi girdidir: 30 sn sonra biter, en çok 64 KB'tır ve her değer bir programa verilmeden önce kontrol edilir.

#### `url_of`
`url_of <üye adı>`, `https://<host>[:port]` yazdırır ya da 1 döner. Yalnızca bir alan adı, bir IPv4 adresi ya da köşeli parantez içinde bir IPv6 adresi, portuyla birlikte geçer; yolu, boşluğu ya da başında `-` olan hiçbir şey geçmez. `http://` yalnızca `ansekai.env` içinde `ANSEKAI_INSECURE_NETWORK=true` varsa geçer; bu, sunucunun kendisinin de geliştirici makinesinde üyelerle düz HTTP konuşmasına izin veren anahtardır.

#### `ask`
`ask <url> <key> <dir> <want>`: `<url>/api/network/release?want=<want>` adresine (`approved` bir başlangıç için, `latest` main'in ya da bir admin'in istediği kurulum için) `X-Ansekai-Network-Key` başlığıyla GET atar (başlık, argüman olarak değil, süreç ikamesi (process substitution) ile bir başlık dosyası olarak verilir; URL `--` işaretinden sonra gelir; en çok 1 MB). Yanıt JSON'u `manifest`, `signature`, `keys`, `keysSignature` içerir. Bir Python kontrolü (yorumuna göre imza yalnızca sonra denetlenir) şunları ister: manifest ve keys nesne olmalı, sıralar tam sayı olmalı, sürüm güvenli regex ile eşleşmeli ve `..` içermemeli, paket `ansekai-<version>.tar.gz` olmalı. Sonra klasöre `manifest.json`, `manifest.json.sig`, `release-keys.json`, `release-keys.json.sig` yazar. Yalan söyleyen bir üye böylece ne kod ne yol verebilir. Üye 404 cevap verirse 2 döner: şu an bu sunucu için bir sürümü yoktur.

#### `holds`
`holds <dir>`: `ask`'ın yazdığı cevap, imzaları tutan bir sürüm mü. İki listenin yenisine göre `signed` ile denetlenir: cevabın listesi ve bu sunucunun listesi. Tutmayan bir cevap sayılmaz, böylece bir üye yüksek bir sırayla diğerlerinin sürümünü gizleyemez.

#### `unlock`
`unlock <değer>`: `enc1:` ile başlamayan değer olduğu gibi yazdırılır (kilitten önceki bir sır). Aksi halde `cryptography` kütüphanesiyle Python, `$ETC/secret.key` içindeki anahtarla AES-256-GCM kullanarak açar (hex: 12 baytlık nonce, sonra metin ve 16 baytlık etiket; `auth::encrypt_text` düzeni). Yanlış anahtar veya değiştirilmiş değer başarısız olur.

#### `find_release`
Bir alt kabuk (subshell) fonksiyonu (geçici klasörü her zaman gitsin diye). `site_settings` içinden `network_id, network_secret, role, node_name` okur; yalnızca bir ağın node'u devam eder (`role == node`). Sır `unlock`'tan geçer; açılamazsa alım hatayla durur. Anahtar `ansekai-net:<id>:<secret>` biçimindedir, yalnızca harf, rakam, `-` ve `_`. Bu ağ anahtarıdır, bir üye onunla sürüm ister; yeni bir sunucu ise tek kullanımlık bir kodla katılır. Kaynaklar: önce main'in adı, sonra `last_seen` sırasına göre en fazla 8 diğer node (kendisi hariç). `url_of`'un reddettiği bir ad atlanır. `find_release <approved|latest>` her birine `ask` ile sorar, `holds`'tan geçmeyen cevapları saymaz, en yüksek sırayı tutar; main'den iyi bir cevap gelince durur (sürümü main belirler, üyeler yedek olarak durur). Main bu sunucu için sürümü olmadığını söylerse başka kimseye sorulmaz: onun beklettiği şey bir üyeden alınmaz. Hiçbiri kalmazsa: mevcut sürümü korur. `running` sırasından yüksek olmayan ya da `seen release` değerinden düşük bir sıra yeni değildir. Bir başlangıç (`approved`), bu sunucunun geri döndüğü sürüme de dokunmaz. Burada çalışan sürümün daha yüksek sırayla gelmesi paket gerektirmez, yalnızca manifesti alınır. Daha yeni bir anahtar listesi önce `keys` ile alınır. Paket adı ya da sıra kullanılmadan önce `signed` geçmelidir. Manifesti `$RELEASES/release-<seq>.json` olarak kopyalar; paket dosyası yoksa ya da manifestinki değilse, biri doğrusunu verene kadar her kaynaktan indirir (`/api/network/release/package?name=...`, en çok 600 sn ve `MAX_PACKAGE`, `.part`, sonra `is_package`, sonra yeniden adlandırma). `verify`, sonra manifest yolunu yazdırır (daha yeni bir şey yoksa hiçbir şey yazmaz).

#### `report`
`report <state> [message] [sequence]`: `TAKE_ID` ayarlıysa, `take-state.json` dosyasına `{id, state, message, sequence, at}` yazar (`put` ile; mesaj en çok 500 karakterdir ve harf olmayan baytlar bir işarete dönüşür) ki main'in dağıtımı ilerlemeyi gösterebilsin. Kullanılan durumlar: `checking`, `held`, `nothing` (`nothing_newer` ile, bu sunucunun çalıştırdığı sırayla), `draining`, `installing`, `done`, `failed`.

#### `update`
`update <latest|approved> <now yes|no>`: main'in bir isteği ya da elle çalıştırma için `latest`, bir başlangıçtan sonra `approved`. Önce `finish_packages`. Hâlâ denemede olan bir sürüm ardından kontrol edilir (`attempt` ile `confirm`): başarısız olduysa ve başka biri yeniden çalışıyorsa güncelleme biter; hiçbiri cevap vermiyorsa sürer, aradığı sürüm bunu düzeltecek olan olabilir. `storage_there` odalar bitmeden önce gelir. `hold-release` durdurur. `find_release`, ardından `unfinished` çağırır; hiçbir şey bulunmazsa `nothing` bildirir. `--now` yoksa `draining` bildirir, `drain` eder, sonra bu arada daha yeni bir sürüm çıkmış ya da başka bir kurulum bunu getirmiş olabilir diye yeniden bakar. Burada zaten bütün olarak çalışan bir sürüm yalnızca yeni numarasını alır (`only_a_number`, `renumber`; `migrate.sh` getirmeyen bir sürümün sunucusu onu yalnızca açılırken okur, o yeniden kurulur); aksi halde `installing` bildirir ve `install_release` çalıştırır. Sonra `done` bildirir. `drain` öncesinde `trap undrain EXIT` ayarlar; böylece bir şey başarısız olursa sunucu yeniden oda alır.

#### `unfinished`
`system_whole` hayır diyorsa burada çalışan sürümün manifesti: kurulumu, unit'ler ve betikler bitmeden kesilmiştir. `update` onu bir kez daha kurar. Bir başlangıçtan sonra her sürüm için yalnızca bir kez (`$STATE/finished`; sonuna varan bir kurulum dosyayı kaldırır), böylece bitirilemeyen bir sürüm sunucuyu her başlangıçta boşaltmaz. Paketi gitmişse hiçbir şey, onu `ship.sh` yeniden getirir; burada daha yeni bir sürüm olduğu için `verify`'ın reddettiği bir sürümde de hiçbir şey: bu, hiçbir oda bitmeden önce anlaşılır.

#### `mend_packages`, `packages_left`, `finish_packages`
`mend_packages`: `dpkg --configure -a`; hatası bir sürecin kilidini tuttuğunu söylüyorsa, başka hiçbir hatada değil, on dakikaya kadar yeniden; sonra `apt-get -f install`. İkisi de oradaki ayarları korur ve hiçbir şeyi kaldırmaz. `packages_left`: `packages` içinde, kurulumu artık çalışmayan bir dosya. `finish_packages`: o dosyaların adını `cut.<numara>` yapar, `mend_packages` çalıştırır, PostgreSQL ve Caddy yoksa kurar ve dosyaları kaldırır; ortadaki bir kesinti onları bir sonraki başlangıca bırakır. Her kesinti için bir kez: kurulamayan bir paket her başlangıçta denenmez, bir sonraki kurulum ilk paketinden önce dener. Çağıranlar: `update` ve `confirm` komutu; `install.sh`, `mend-packages` çağırır.

#### `start_update`
`ansekai-release-check`'in servisler başlamadan önce yaptığı iş. Kilidi tutan bir kurulum sürüme kendisi karar verir, o zaman hiçbir şey yapmaz. Denemedeki bir sürüm önce gelir: `ansekai-release-confirm.service` burada zaman alan her şeyden önce başlatılır, `clear_away`'in bir dakika yerine on saniyesi vardır; systemd bunu iki dakika sonra bitirir. `undrain` (bir başlangıçta oda yoktur; eski bir istek bitmiştir). `resume_take`: makinenin ortasında kapandığı bir alım (`take-state.json` `checking`, `draining` ya da `installing` diyor ve unit'i çalışmıyor) başlangıçtan sonra devam eder: `take.json` aynı id ile yeniden yazılır, bir kez (`$STATE/resumed`); ikincisi `failed` bildirir. Sonra: hâlâ denemede olan bir sürüm için `ansekai-release-confirm.service`'i beklemeden başlatır; bir kesintinin bıraktığı paketler (`packages_left`) ve bütün olmayan bir sistem `look_after_start`'a gider; `$KEEP` dosyası ya da `hold-release` bitirir; aksi halde `look_after_start`. Hiçbir şeyi yerine koymaz: bir sürüm dosyalarından fazlasıdır ve kalanını yalnızca onun `install.sh`'i getirir.

#### `look_after_start`
`ansekai-release-take.service`'i beklemeden başlatır, o da sunucu çalışınca çalışır. `take.json` yokken bu alım, onaylanan sürümü bir rollout gibi kurar: önce odalar biter, sonra `install.sh`, yeniden başlatma ve sağlık kontrolü gelir.

#### `take`
`take`: `ansekai-release-take.service` tarafından root olarak çalıştırılır. `take.json` varsa main istemiştir: kimliği içinden okur (`server_file` ve `count`, sayı değilse 0), ne olursa olsun onu siler ve çıktısı `$STATE/take.log`'a giderek `update` çalıştırır. Yoksa sunucu başlamıştır: `update --approved`, çıktı `$STATE/start.log`'da, ve main'e hiçbir şey söylenmez. İki günlük de yalnızca root'undur (600) ve journal'a giden, kurulum kodunu değil yerini söyler (`ANSEKAI_HIDE_CODE`). Main'in istediği bir alım en az beş saniye sürer, unit'in başlangıç sınırı yoktur. Bu betiği geçici bir dosyaya kopyalar ve kopyayı çalıştırır (`update`), çünkü kurulum `/usr/local/sbin/ansekai-release` dosyasını değiştirir ve bash değişmiş bir betiği okumamalıdır. Başarısızlıkta, günlüğün boş olmayan son satırıyla (renkler çıkarılmış) `failed` bildirir.

#### Dağıtıcı (Dispatcher)
Argümansız kullanımı yazdırır ve 2 koduyla çıkar. Çoğu komut root ister. `apply`, `--no-restart` alır. `update`, `--boot`, `--now` ya da `--approved` alır. `install <manifest> [--now] [-- install.sh options]`. `drain [hours]`, `undrain` ya da bir sonraki başlangıca kadar yeni oda gelmeyeceğini yazdırır. `confirm`, bir kurulum kilidi tutarken bekler, yarıda kesilen biri sürümünü ona bırakır; `--started` ile (bir başlangıçtan sonraki unit) `look_after_start` ile biter. `abandon` ve `system`, `install.sh` içindir. Elle çalıştırılan `update`, `install`, `apply`, `rollback` ve `confirm`, `on_its_own`'dan geçer: iş `$STATE/<komut>.log` dosyasına yazar ve terminali yalnızca bir `tee` bilir, böylece kopan bir SSH hiçbir şeyi durdurmaz.

### `Ansekai/deploy/scripts/backup.sh` — gece PostgreSQL dökümü, 14 gün saklar

`ansekai-backup.service` tarafından (zamanlayıcı `ansekai-backup.timer`, her gün 04:00) root olarak çalıştırılır. `/var/backups/ansekai/ansekai-<date>.dump` dosyasını özel (custom) biçimde yazar. Klasör `root:root` 700'dür ve her çalıştırmada yapılır: bir yedek, onu geri yükleyenin haklarıyla konur, bu yüzden onu root'tan başka kimse değiştirememelidir. Sırayla:

1. `/var/lib/ansekai-release/locks/database` kilidini alır, bir sürümün migration'ları çalışırken onu tutar: ikisi de diğerinin tablolarını beklemez.
2. Öldürülmüş bir çalıştırmanın parçalarını ve 14 günden eski dökümleri siler, ama en yeni `KEEP=3` tanesini asla: ileri atlayan bir saat ya da haftalar süren başarısızlıklar onları bırakır. Aynısı yedeklerin eskiden durduğu `/var/lib/ansekai/backups` içinde de yapılır; o klasör son dosyasıyla gider.
3. Yere bakar: son dökümün boyutu ve çeyreği (yoksa veritabanının yarısı) artı `SPARE` (1 GB) boş olmalıdır, yoksa hiçbir şey yazılmaz.
4. `runuser -u postgres -- pg_dump --format=custom --lock-wait-timeout=10min --exclude-table-data='office.log_*' ansekai`, [değişiklik kaydının](../backend-office/README.md) satırları olmadan (birinin sildiği ya da değiştirdiği şey bir kopyayla dışarı çıkmaz), bir `.part.<random>` dosyasına (0600) yazar; o da diske işlenip son adıyla değiştirilir.

`finish` trap'i nasıl bittiğini `/var/lib/ansekai-release/backup.json` içine bütün olarak yazar: `at`, `ok`, `good` (son iyi yedeğin zamanı) ve `message` (hatanın son satırıyla sebep, en çok 200 karakter, harf olmayan baytlar bir işarete dönüşür). Sunucu bunu okur; bir başarısızlıkta, okuyamadığı bir sonuçta ya da iki gece iyi bir yedek gelmediğinde admin'leri uyarır. Oyuncuların dosyaları bu dökümde yoktur, yalnızca kilitli kopyadadır. Bir yedeğin nasıl geri yüklendiği modülün [README](../../../deploy/README.md#backups) dosyasındadır.

`/etc/ansekai/backup.pub` varsa aynı kilit altında `lock_copy` ile sürer. Orada başarısız olan hiçbir şey dökümü kötü yapmaz: nedeni `backup.json` içindeki `copy` alanına gider, onun kendi uyarısı vardır, ve betik 1 ile biter.

1. Anahtarların yedek anahtarı olup olmadığına (`ansekai-copies keys`) ve `age`, `backup-sign.key`, `secret.key`, `ansekai.env` dosyalarının varlığına bakar. Öldürülmüş bir çalışmanın `/var/backups/ansekai-out` ve `/run` içinde bıraktığını kaldırır.
2. Numarayı seçer: şu anki saniye ya da son kopyadan bir fazlası. Saat yanlışken yapılmış, gelecekten gelen bir kopya gider.
3. Yere bakar: dökümün boyutu, 64 MB ve `SPARE`.
4. Ayarları `/run` içinde bir klasöre koyar, yani yalnızca bellekte açık dururlar: `secret.key`, `ansekai.env`, `install.conf`, kopyaların anahtarları, `copy-takes`, `root.pub`, sürüm anahtarlarının listesi ve `release.sequence`. **`release.key` asla.** Sertifikalar Caddy'nin klasöründen onun kullanıcısının haklarıyla gelir, en çok 16 MB ve 30 saniye; olmazsa kopya onlarsız gider.
5. `ansekai-copies pack <numara>` yeni olan oyuncu dosyalarını kilitler ve bu kopyanın bütün paketlerinin listesini yazar. Onlarda yanlış olan kopyayı durdurmaz, `backup.json` içinde `copy` olarak biter: "the database is in it, but ...".
6. `copy.json`, bunlar, `files.index.gz` ve `ansekai.dump` adıyla döküm `tar` ile doğrudan `age -R backup.pub` içine gider.
7. Etiketi (`ansekai-copies label`) kilitli dosyanın boyutu ve hash'iyle ve paket listesinin hash'iyle yazar, imzalar, dosyalara adlarını verir (etiket en son) ve en yeni `OUT_KEEP=3` taneyi tutar.

`/etc/ansekai/restoring` ya da `/etc/ansekai/moved` dururken hiçbir şey yapmaz: yarım bir sunucunun kopyası eldeki en yenisi olurdu. Yalnızca taşınan bir sunucunun son kopyası `ANSEKAI_LAST_COPY` ile istenir.

`backup.pub` yoksa bunu söyler ve `/var/backups/ansekai-out` içinde bekleyenler de gider.

### `Ansekai/deploy/scripts/copies.py` — başka sunucuların kilitli kopyalarını saklar

`/usr/local/sbin/ansekai-copies` olarak kurulur, `-I` ile Python. Zamanlayıcı onu her saat argümansız çalıştırır. Başka bir sunucunun gönderdiği her şey girdidir: içine girilmiş olabilir, o zaman imza anahtarı da onlardadır.

- `takes(text)` `copy-takes` dosyasını okur: `limit <MB>` ve her sunucu için adı, imza anahtarı ve çalan adres. Okuyamadığı bir satır çalışmayı hatayla bitirir; yanlışlıkla atlanan bir sunucunun eksikliği ancak ona ihtiyaç duyulan gün fark edilirdi.
- `network_key()` ağın anahtarını veritabanından sunucunun rolüyle okur ve `release.sh` gibi `secret.key` ile açar.
- `take(server, ...)`: temizler (`sweep`), eskileri bırakır (`tidy`), listeyi ister (`offered`, 443 üzerinden, orası kapalıysa ya da başka bir şey cevap veriyorsa 4443 üzerinden), her etiketi kontrol eder (`checked`: önce imza, sonra biçim, yalnızca sayılar ve sözcükler, ad, gelecekten olmaması, aynı yedek anahtarları için kilitli olması) ve buradakinden yeniyse en yenisini alır. Sınırın çeyreğinden büyük olanı ya da diskte 3 GB'tan veya onda birinden az yer bırakacak olanı almaz. `fetch` etiketin söylediği kadar bayt okur ve dosya adını almadan hash'i karşılaştırır.
- `too_old(numbers, now)`: hangileri gider. En yeni 3 tanesi kalır, son 14 günün ve son 4 haftanın her birinin ilki de; sitenin gizlilik metni de bunu söyler. Yaş kopyaların numaralarıyla sayılır ve saate en yeni kopyadan iki gün sonrasına kadar inanılır.
- Sınırın üstünde (2 GB ya da diskin onda biri, veya `limit`) kopya bir işaret alır, `<numara>.extra`. Bunlardan son 2 tanesi kalır, diğerlerinin hiçbiri onlar için gitmez.
- `within(seconds)` daha uzun süren her şeyi bitirir: listeyi 60 saniye sonra, kopyayı 60 saniye ve her 256 KB için bir saniye sonra.
- `ring(address, bad)` dışarıdaki adresi çağırır: yeni bir kopya geldiğinde, çağrı ulaşana kadar yeniden; bir şey yanlışken arkasında `/fail` ile. Sunucular hakkında hiçbir şey birlikte gitmez.
- Sonda sunucunun uyarıları için `copies.json` yazılır. 26 saatlik bir kopya gecikmiş sayılır.
- Paketler kopyadan sonra gelir (`fetch_packs`): listesinin andığı ve burada olmayanlar, her biri hash'i olan adıyla kontrol edilir. Kendi sınırları vardır (`files_limit`), içine sığan gelir. `checked`, listesi bundan çok paket adlandırabilecek bir etiketi reddeder. Hepsi gelene kadar dışarıdaki adres çağrılmaz, bir gün sonra bu bir sorundur. Bir paket onu anan son kopyayla gider (`drop_packs`).

Bu sunucunun oyuncu dosyaları:

- `files_of_server()` token'ı yazar, sunucudan deposunun listesini her dosyanın hesabıyla ister ve tek bir dosyayı okumanın yolunu verir. Soruyu bilmeyen bir sürüm (`Older`) dosyasız bir kopya yapar, bu bir kez söylenir (`no-files`).
- `pack(number)`: hangi dosyalar yeni, hangileri gitmiş, yer var mı. `lock_files` çoğu boşalmış paketlerde kalanı taşır ve yeni dosyaları ekler, `Packs` 32 MB'ı arka arkaya yazar ve her pakete hash'inin adını verir. Sonra indeks ve kopyanın listesi yazılır. Baytları ortada biten bir dosya sayılmaz, bir paket yazılamadıysa dosya olduğu yerde kalır. `may_write`, her hesabın kaç baytlık yeni dosya getirebileceğini söyler: elinde olan ve yerin onda biri, son dört haftada getirdiği çıkarılarak (`read_wrote`). Üstünde kalan bekler ve hesabın adı söylenir.
- `read_index`, `write_index`: hangi dosya nerede, her parça için bir anahtarla (`crypt`, sayaç kipinde AES-256: bir anahtar bir kez kullanılır, baytların doğru olup olmadığını hash'ler söyler).
- `unpack(index, packs)`: geri dönüş yolu, `ansekai --put-objects`'in okuduğu biçimde. İndeks ne derse desin, paketlerde olandan çok bayt vermez.

Sahibin bilgisayarı için: `who` (ad, rol, açık imza anahtarı), `set` (hepsi kontrol edildikten sonra stdin'den `backup.pub` ve `copy-takes` yazar, `limit` satırını korur), `list` (her etiket imzasıyla, ve kopyanın kaç paketinin burada eksik olduğu), `give <sunucu> <numara>` (kilitli dosya), `give-files` ve `give-packs` (paketlerinin listesi, ve arka arkaya paketler), `network` (bu sunucunun main ve diğerleri hakkında söyleyeceği, `ansekai --office` ile), `release` ve `package` (çalıştırdığı sürüm, onu kanıtlayanlarla). `status` insanlar içindir.

### `Ansekai/deploy/scripts/restore-here.sh` — geri dönüşün bir sunucuda çalışan yarısı

Root çalıştırır, `restore.sh` onu `/root/ansekai-restore` içine getirir ve çağırır. Her çalışmanın 16 harflik bir numarası vardır ve bir adım yalnızca onu adlandıran bir klasörde iş görür. Sildiği her şey tam adıyla yazılıdır, asla bir değişkenle değil.

- `look`: makine JSON olarak, üstünde ne olduğu ve bildiği çalışmalarla. Bir node'un kod bekleyip beklemediğini veritabanına sunucunun rolüyle sorar, tablolarını okuyan her şey gibi: birinin yerindeki bir view, süper kullanıcının haklarıyla çalışırdı.
- `doors`: stdin bitene kadar portlarda cevap verir.
- `begin`, `package`, `lacks`, `packs`: sahibin bilgisayarından gelen. `/etc/ansekai/restoring` klasörü bütün olarak değiştirilir, paket ve her dosya paketi hash'i tutunca sayılır.
- `work`, `by_itself`, `progress`: `install`, `finish`, `leave` ya da `stop`'u `ansekai-moving` unit'i olarak, log'u `/var/lib/ansekai-release/restore.log` içinde başlatır ve ne kadar ilerlediğini söyler.
- `install_it`: önce sistem paketleri, `root.pub` ve şimdiki numaralar, böylece daha eski bir sürüm alınmaz; sonra ayarlar, sertifikalar ve `release.sh install`. Klasör dururken `install.sh` hiçbir şeyi başlatmaz.
- `settings`: `ansekai.env`'i yazar, zaten bir tane varsa bu makineye ait olanı korur.
- `database`: sunucunun rolüyle `ansekai_restored` içine, olması gereken sunucu mu diye bakar, adını verir, migration'ları çalıştırır.
- `files`: `ansekai-copies unpack | ansekai --put-objects`. Paketler sonraki kopya için kalır.
- `halt`, `stay`, `runs_here`: eski makinede başlatılanı bitirir ve sunucunun orada yeniden çalışmasını sağlar. O ayrıldığı andan beri diğeri çalışmış olabilir; bu yüzden `stay_here`, bir kopyadan sonra olduğu gibi main için `came_back` yazar.
- `join`: sahibin kodunu sunucunun kurulum sayfasına, bu makineden ve sayfalarının sırrıyla verir.
- `finish_it`, `start_it`: `ansekai --after-restore`, daha sonraki ömür, bir main için sonraki sürümünün süreceği numara, `restored.json`, klasör gider, `ansekai-release confirm`.
- `leave`: kurulumların kilidini tutar, odaların bitmesini sağlar, bakan birini en çok `PATIENCE` kadar bekler (`progress`, `watched` dosyasına dokunur), `set_aside`, sonra son kopya için `ansekai --objects` ve `ansekai-backup`. `came_to_nothing` onun trap'idir: bitirilemeyen geri alınır ve sunucu yeniden çalışır.
- `set_aside`: önce `/etc/ansekai/moved`, sonra her zamanlayıcı ve servis durur.
- `stay_here`: daha sonraki bir ömür, klasör gider, her şey yeniden başlar.
- `wipe`: `uninstall.sh --purge --yes` ve onun bıraktıkları, yalnızca çalışmaya ait olan ve üstünde sunucu çalışmayan bir makinede.

### `Ansekai/deploy/scripts/migrate.sh` — bir sürümün migration'ları, ona geçilmeden önce

`migrate.sh <src ve deps içeren klasör>`. `release.sh` kurmak üzere olduğu sürümünkini, `install.sh` kaynak modunda derlediği kodunkini çalıştırır. `DATABASE_URL`'i `ansekai.env` içinden alır (henüz yoksa yapacak bir şey yoktur), çalışan bir yedeği `database` kilidiyle bekler ve root'un açık bir kilidi olmadan, `ansekai` kullanıcısı olarak `<klasör>/src/Ansekai/backend/build/ansekai --migrate <klasör>/src/Ansekai/backend/migrations` çalıştırır; `LD_LIBRARY_PATH` klasörün kitaplıklarını gösterir, çünkü programın içindeki yollar çalışan sürüme götürür. Parola ortamda kalır. `ANSEKAI_MIGRATE_SECONDS`, başkasının tuttuğu bir tabloyu ne kadar bekleyeceğidir (1800). Bir başarısızlık, hiçbir şey değişmeden kurulumu bitirir.

### `Ansekai/deploy/scripts/firewall.sh` — gossip ve üye çağrısı portlarını diğer sunuculara açar

`ansekai-firewall.timer` tarafından (açılıştan 1 dakika sonra, sonra her dakika) ve bir kez `install.sh` tarafından çalıştırılır. `ufw` yoksa ya da aktif değilse sessizce çıkar. Portlar: `ANSEKAI_GOSSIP_PORT` (varsayılan 4004, UDP) ve `ANSEKAI_PEER_PORT` (varsayılan 4006, TCP ve UDP), `ansekai.env` içinden okunur.
Akış: istenen adresler `install.conf` içindeki `members=` değeri artı `/var/lib/ansekai/members` satırlarıdır (sunucu tarafından yazılır; bir kez `O_NOFOLLOW` ve `O_NONBLOCK` ile açılır ve yalnızca düz bir dosyaysa okunur, en çok 64 KB; yorumlar atlanır; `limit=256` satırdan fazlası dosyanın yok sayılması demektir). `clean` her adresi tek bir biçimde, ufw'nin gösterdiği gibi yazar (`10.0.0.5/32`, `10.0.0.5` olur; `2001:DB8:0::7`, `2001:db8::7` olur); böylece aynı adresin iki yazılışı her dakika kapatılıp yeniden açılmaz. IP olmayan ve geniş bir aralık olan atlanır: önek varsa IPv4 için /16..32, IPv6 için /48..128 olmalıdır (0.0.0.0/0 ya da onun iki yarısı her şeyi açardı). Liste yapılamazsa betik biter ve hiçbir şeyi kapatmaz. Mevcut liste `ufw status` kurallarından, `ansekai-member` yorumlu olanlardan okunur. Yeni adresler üç kural alır (gossip udp, peer tcp, peer udp), "opened the ports of members to X" günlük satırıyla; ufw'nin almadığı bir satır söylenir ve atlanır. Artık istenmeyen adresler silinir ("closed the ports ... it left the network"). Değişiklik olmayan ikinci bir çalıştırma hiçbir şey yazdırmaz.

### `Ansekai/deploy/scripts/os-check.sh` — bekleyen güvenlik güncellemelerini sayar

`ansekai-os-check.timer` tarafından (açılıştan 10 dakika sonra, sonra her 6 saatte) ve bir kez `install.sh` tarafından çalıştırılır. Hiçbir şey kurulmaz: `apt-get -s upgrade` (simülasyon) içindeki `-security` içeren `Inst` satırlarını listeler. Gömülü bir Python `/var/lib/ansekai/os-updates.json` dosyasını `{security: <count>, since: <oldest first-seen unix time or 0>, packages: {name: first-seen time}}` olarak yazar. İlk görülme zamanı önceki dosyadan korunur (klasör tanıtıcısı üzerinden okunur, `O_NOFOLLOW` ve `O_NONBLOCK`, yalnızca düz bir dosya, en fazla 1 MiB; bozuk bir dosya sıfırdan başlamak demektir, zaman olmayan bir değer şimdi sayılır). Yazma aynı `.part` + `fchmod 0644` + `rename` desenini kullanır. Sunucu dosyayı okur ve bir güncelleme bir hafta beklediyse yöneticilere uyarı gönderir.

### `Ansekai/deploy/scripts/sync-certs.sh` — Caddy'nin sertifikasını oyun portlarına kopyalar

`ansekai-certs.timer` tarafından (açılıştan 5 dakika sonra, sonra her saat) ve `install.sh` tarafından (en fazla 36 deneme) çalıştırılır. Domain, varsa `/etc/ansekai/game-domain`, yoksa `/etc/ansekai/domain` dosyasıdır. `/var/lib/caddy/.local/share/caddy/certificates` altındaki en yeni `<domain>.crt` dosyasını bulur (Let's Encrypt ya da ZeroSSL). Yoksa: mesaj, 1 koduyla çıkış. `as_caddy` fonksiyonu `find`'ı ve okumaları 10 sn `timeout` ile `caddy` kullanıcısı olarak çalıştırır: klasör o kullanıcınındır, bu yüzden içindeki bir bağlantı Caddy'nin kendisinin okuyamayacağı hiçbir şeye götürmez. Kopyalar `openssl` için bir sertifika ve onun kendi anahtarı olmalıdır, değilse 1 koduyla çıkış: Caddy ikisini art arda yazar ve bir sunucu birbirine uymayan bir çiftle başlamaz. Sertifika, anahtar ve `tls.env` zaten `/etc/ansekai` içindekilerse: 0 ile çıkış, yapacak bir şey yok. Aksi halde üçünü de diske yazar, sonra adlarını verir (640, `root:ansekai`; aradaki bir kesintiyi sonraki çalıştırma düzeltir): `cert.pem`, `key.pem`, ve `ANSEKAI_TLS_CERT` ile `ANSEKAI_TLS_KEY` içeren `tls.env`; sonra `systemctl try-restart ansekai-backend` uygular (o an çalışan odalar biter; yenileme yaklaşık iki ayda bir olur). Yeniden başlarken `/run/ansekai-keep-release`, `ansekai-release-check`'e bu başlangıcın sertifika için olduğunu söyler; sürüm alınmaz. O yeniden başlatma yapılana kadar `/run/ansekai-new-certificate` oradadır: ondan önce durdurulan ya da systemd'den cevap alamayan bir çalıştırma, sunucuyu bir sonrakinde yeniden başlatır.

### `Ansekai/deploy/ses.sh` — oyunların adreslerinin Amazon SES'te istediği her şey

Bir oyun oyuncularına bizim bir adresimizden yazabilir, örneğin `moonfall@your-games.domain`. Bu mailler AWS'in mail servisi Amazon SES üzerinden gider. Bu betik onların orada istediği her şeyi ve main için başka hiçbir şey yapamayan bir anahtar oluşturur. Onu AWS hesabının bir admin'i, tarayıcıdaki ve oturumu zaten açık bir terminal olan **AWS CloudShell**'de çalıştırır. Hiçbir sunucuda çalışmaz, onu başka hiçbir betik çağırmaz. Bir insan için adımlar [README.md](../../../deploy/README.md#addresses-for-games) içindedir.

Amazon'un kelimeleri: **configuration set**, her mailin adını verdiği bir ayar grubudur. **Topic** (SNS) bir mesajı iletir, **kuyruk** (SQS) onu biri alana kadar saklar. **Tenant**, hesabın tek bir geliştiriciyi temsil eden parçasıdır: Amazon ötekilere dokunmadan birini durdurabilir. Tenant'ları bu betik değil, sunucu kendisi oluşturur.

Her adım önce neyin orada olduğunu sorar. İkinci bir çalıştırma eksik olanı yapar, gerisini yeniden ayarlar; onunla hiçbir şey bozulmaz.

#### Argümanlar ve adlar
`bash ses.sh <domain> [bölge] [--new-key]`; bölge yazılmazsa `eu-central-1`'dir. Başka biçimde bir domain ya da bölge, ya da `--new-key` olmayan üçüncü bir kelime kullanımı yazdırır ve 1 koduyla çıkar. `NAME`, `ansekai-games`'tir: configuration set, topic, kuyruk ve kullanıcı bu adı taşır. Tam adlar (ARN) bölgeden, hesabın numarasından (`aws sts get-caller-identity`) ve addan kurulur. Betiğin yazdıkları, o bitince giden bir `mktemp -d` klasöründedir.

#### `say`
Boş bir satır ve `== <metin>`, bir adımın başlığı.

#### Domain
`get-email-identity` onu bulamazsa domain'i SES'te oluşturur, başka her hata betiği bitirir. Sonra henüz yoksa gönderen domain'i olarak `mail.<domain>`'i koyar, geri dönen mailler ona gelir. DKIM'in (domain'in imzası) ve gönderen domain'in durumunu yazdırır. Biri `SUCCESS` olmadıkça DNS kayıtlarını da yazdırır: DKIM'in her anahtarı için bir `CNAME`, gönderen domain için `MX` ve `TXT`, DMARC için `p=none` ile bir `TXT`. Amazon onlara kendiliğinden bakar.

#### Configuration set
Yoksa set'i oluşturur, gönderimi açar ve suppression listesini boşaltır. Amazon'un bu listesi, bir kez geri dönmüş bir posta kutusuna giden maili alır ve hata vermeden hiçbir yere göndermez. Sunucunun kendi listesi vardır ve bunu kodu bekleyene söyler.

#### Topic ve kuyruk
Topic yalnızca SES'ten, o da yalnızca bu hesaptan ve bu set'ten mesaj kabul eder. Kuyruk yalnızca topic'ten kabul eder, bir mesajı 14 gün saklar ve birinin aldığını 60 saniye gizler. Kuyruğun policy'si JSON içinde JSON'dur, bu yüzden dosyasını küçük bir Python parçası yazar. Kuyruğa topic'in zarfı olmadan olayın kendisi gelir (`RawMessageDelivery`). Son olarak set, topic'e üç tür olayı bildirir: `BOUNCE`, `COMPLAINT` ve `REJECT`.

#### Kullanıcı ve hakları
Kullanıcının, betiğin çalıştığı her domain ve bölge için bir policy'si vardır, bir çalıştırma yalnızca kendisininkini yenisiyle değiştirir:

| Hak | Neyin üstünde |
| --- | --- |
| mail göndermek | bu domain, bu set ve tenant'lar |
| tenant oluşturmak, birine bakmak, ona domain'i ve set'i vermek | tenant'lar, bu domain ve bu set |
| domain'in durumunu okumak | bu domain |
| hesabın durumunu okumak | hesap, AWS burada daha dar bir seçenek vermez |
| mesaj almak ve silmek | bu kuyruk |

Anahtar, kullanıcının hiç anahtarı yoksa ya da `--new-key` ile oluşturulur. Eskisi o zaman kalır, yenisi çalışınca konsolda sil.

#### Son
Amazon'un hesaba ne kadar gönderttiğini (production access, günde ve saniyede kaç mail, hesabın durumu) ve main'in `/etc/ansekai/ansekai.env` dosyası için altı satırı yazdırır: `ANSEKAI_SES_REGION`, `ANSEKAI_SES_KEY_ID`, `ANSEKAI_SES_SECRET`, `ANSEKAI_SES_DOMAIN`, `ANSEKAI_SES_SET` ve `ANSEKAI_SES_QUEUE`. Sır yalnızca bu bir kez görünür. Yeni bir anahtar yoksa anahtarın iki satırı yalnızca elindekini kullanmanı söyler. Ondan sonra: `ansekai-backend`'i yeniden başlat, admin tarafında **Mail**'i aç ([sayfası](../frontend-app-admin/part-2.md#ansekaifrontendsrcappadminadmin-mailtsx--oyunların-mailleri-için-bizim-adreslerimiz)) ve **Şimdi kontrol et**'e bas.

### `Ansekai/deploy/ship.sh` — main'in son sürümünü diğer sunuculara gönderir

Main üzerinde root olarak çalıştırılır. Seçenekler: `--wave N` (varsayılan 5), `--now`, `--new <server> -- <install.sh options>` (sürümden yeni bir sunucu kurar), `root@ip` ya da `admin@ip` gibi sunucu argümanları (root dışındaki bir kullanıcı `sudo` kullanır). Node'lar sürümleri kendileri alır hale geldikten sonra (1.2.0+ dağıtımı) sıradan güncellemeler için değildir.

#### Sabitler ve argüman ayrıştırma
`RELEASES`, `ETC`, `UPDATE`, `SHIP=/var/lib/ansekai-release`, `CHECKER` = bu betiğin yanındaki `release.sh`. Seçenekleri ayrıştırır; bilinmeyen `-*` başarısız olur. Kontroller: sunucular boş olmamalı (yoksa kullanım satırları 2-15), wave pozitif bir sayı olmalı, `--new` tam olarak bir sunucu ve seçenekler ister, `--new` olmadan seçenekler reddedilir. `latest.json` var olmalı (bu main'de cevap veren son sürüm), paketi ve `.sig`, `release-keys.json`, `root.pub` ve `CHECKER` var olmalı.

#### `ship`
`ship <server>` bir sunucuyu yapar. Kullanıcı root değilse `sudo` kullanır. SSH seçenekleri: `BatchMode=yes`, `StrictHostKeyChecking=accept-new`, `ConnectTimeout=15`, `ServerAliveInterval=15` (ölü bir hat iki dakikada biter). Adımlar: sunucuda `mktemp -d`, yalnızca kendi kullanıcısının ulaştığı yeni bir klasör açar; paketi, manifesti, imzayı, anahtar listesini ve imzasını, `root.pub` ve `release.sh` dosyalarını oraya `scp` ile at (başarısız olursa klasör silinir); sonra bir uzak betik (`sudo bash -s` ile beslenen heredoc) şunları yapar: `ansekai-ship` unit'i zaten aktifse ya da sunucu dondurulmuşsa (`hold-release`) reddeder; `$RELEASES`, `$ETC`, `$SHIP` klasörlerini oluşturur; dosyaları `$RELEASES` içine root'un olarak kopyalar; `root.pub` dosyasını yalnızca içinde bir anahtar yoksa kurar (sonrasında güveni yalnızca kök anahtar değiştirebilir); anahtar listesini main'in kendi `release.sh keys` komutuna verir; paketten hiçbir şey çalışmadan önce main'in kendi `release.sh verify` komutunu çalıştırır; paketin yalnızca `./src/Ansekai/deploy` kısmını `$RELEASES/.ship` içine açar; `release.sh install <manifest> [--now] -- <options>` komutunu içeren `$SHIP/ship.run` dosyasını yazar; `ship.log` (`root` 600; yeni bir sunucununki kurulum koduyla biter) ve `ship.exit` yazan `systemd-run --unit=ansekai-ship` ile başlatır. Neden systemd-run: kurulum odaları saatlerce bekleyebilir, kopan bir SSH onu öldürmemelidir. Sonra izler: her 15 sn'de `ship.exit` (ya da unit'in hâlâ çalışıp çalışmadığı: sonuç yazmadan üst üste iki kez yok olması başarısızlıktır, makinesi kapanan bir kurulumda olduğu gibi) ve, `ansekai` kullanıcısı olarak en çok 5 sn, `status.json` okunur; art arda 20 başarısız SSH okuması (5 dakika) izlemeyi bir mesajla bitirir (kurulum devam eder); her 5 dakikada kalan odalar yazdırılır; çıkış kodu görününce uzaktaki `ship.log` yerel günlüğe eklenir ve yalnızca kod 0 ise başarı döner. Günlük `logs` adlı geçici bir klasöre gider.

#### `run_wave`
Her sunucu için `ship` komutunu arka planda başlatır, her birini bekler, bitti/başarısız yazdırır (başarısızlarda son 8 günlük satırıyla; `--new` sonrasında `install.sh`'in kurulum kodunu içeren "Done" kısmıyla ve bu main'de bir yedek anahtarı varsa `restore.sh keys` hakkında bir sözle; bir sunucunun yazdığı terminale düz harflerle ulaşır, `plain`), toplamda herhangi bir sunucu başarısız olduysa başarısızlık döner.

#### Ana akış (Main flow)
İlk sunucu kanaryadır (canary): başarısız olursa diğerlerine dokunulmaz. Kalanlar `--wave` sunuculuk dalgalar halinde gider; başarısız bir dalga sonrakileri durdurur. Başarıda listeyi yazdırır ve günlükleri siler. Not: `failed` hiç temizlenmeyen global bir dizidir, bu yüzden başarısız bir sunucu sonrasındaki her şeyi durdurur.

### `Ansekai/deploy/test/run.sh` — deploy'un iki Debian konteynerinde uçtan uca testi

docker ve internet gerekir. `ansekai-deploy-test` imajını derler (`release.sh`'in `IMAGE` içinde adlandırdığı Debian 13, ya da başka biri: `BASE=ubuntu:26.04 deploy/test/run.sh`; needrestart, systemd, sshd, sudo, python3, curl, openssl, rsync vb. ile, şifresiz sudo'lu `admin` kullanıcısı). Bir docker ağında `main` ve `node` konteynerlerini, ayrıcalıklı (privileged) ve systemd ile başlatır. Gerçek `release.sh`, `ship.sh`, `install.sh` çalışır; sunucu ikilisi, panel ve docs yerine taklitler kullanılır (`test/stub/`). Konteynerler sonda saklanır (`keep=no` onları kaldırır). `prefix=mine-` konteynerlerin, imajın ve ağın adlarının önüne bir şey koyar, başka birinin yanında çalıştırmak için. Adımlar `say` ile numaralanır.

Yardımcılar: `say` (adımları da sayar; yazdırılan numaralar Image ve Machines ile başlar, aşağıdaki listenin bir maddesi birkaç adım olabilir), `fail`, `on <box> <command>` (docker exec bash -c), `release <version> <rooms> [broken]` (main içinde sahte bir paket derler; `docs=no` ile docs'suz, `tools=<klasör>` ile başka bir deploy klasörüyle, ve `os-check.sh` sürümün adıyla biter: kendi Python'uyla taklit ikili, böylece süreci hangi sürümden çalıştığını gösterir, `rooms` dosyası, `broken` = `yes`, `crashes`, `elsewhere` (sunucusu 78 ile biter) ya da `migration`, taklit `server.mjs` ve `docs.mjs`, `test` olmadan deploy kopyası, hepsi bir ev klasöründeki klon gibi 1234 numaralı kullanıcının, tar, `.glibc`, sonra `release.sh announce`), `current` (node'un `current` bağlantısı), `says` (iki manifestin sıraları), `state <dosya>` (root'un sürüm durumundan bir dosya), `boots` (elektrik gider ve gelir), `settles` (bir başlangıçtan sonraki kontrolü ve onun kurduğunu bekler), `whole <ne>` (unit'ler ve betikler çalışan sürümündür), `ended <id>` ve `drains` (bir alım), `rules` (node üzerindeki `ufw status` çıktısının `ansekai-member` satırları, adım 9), `lie <manifest> <keys>` (taklit için main üzerinde `/tmp/lie.json` yazar, sonra node üzerinde `ansekai-release update` çalıştırır, adım 12), `members <değerler>` (node'un `network_members` tablosunu doldurur, adım 12), `main_pid <unit>` ve `inside <unit> <komut>` (bir unit'in kullanıcısı olarak onun namespace'leri içinde bir komut, adım 18). release yardımcısı `test/stub/ansekai` dosyasını kopyalar (sunucu ikilisinin Python taklidi: health'e yanıt verir, `/api/docs` adresinde hangi istemciyi ve sırrı aldığını söyler, systemd watchdog'unu besler, `request.json` varsa `rooms` sayısını azaltır ve `status.json` yazar; yanında `rooms`, `broken` ve adım 13 için `lie-status` dosyalarını okur).

Test adımları sırayla:
1. Anahtarlar: bir kök anahtar, bir sürüm anahtarı, imzalı bir liste (sıra 1) üretir.
2. `admin` olarak (sudo) sıfırdan yeni bir sunucu: sunucunun başka bir kullanıcısı `/tmp/ansekai-ship` klasörünü tutarken `ship.sh --new ... --docs ... --no-firewall --local-certs`; `current`, aktif servisler, geride `request.json` kalmaması, kurulum kodunun çıktının sonunda ve yalnızca `ansekai.env` içinde olması, root'un hiçbir dosyasının başkasının olmaması, `docs.env` dışındaki tüm dosyalarda tek bir frontend sırrı, docs'un sunucuya kendi kapısından ulaşması ve o kapıdan başka hiçbir şeyin geçmemesi, dosya sahipleri ve modları (`root:caddy 640`, `root:root 600`) kontrol edilir.
3. Bir güncelleme odaları bekler (taklit 2 oda bildirir): en az 30 sn sürer, günlükte "no room is left" vardır. Caddyfile yeni bir dosyadır, kurulum kodu aynıdır.
4. `--now` beklemez.
5. Bozuk bir sürüm reddedilir, eskisi yeniden çalışır ve bunu söyler: hiç cevap vermeyen, cevap verip tekrar tekrar ölen, taze dosyalarla ikinci kez denenen. Sonra başarısız olan bir migration (hiçbir şey değişmez), Caddy'de duran bir kurulum (önceki sürüm yerindedir, sunucu hiç yeniden başlamaz, çıktısındaki terminal kodları main'e harf olarak gelir), iyi ve bozuk bir sürümle elektriği kesilen bir kurulum (bir sonraki başlangıç kontrol eder ve kalanı bitirir) ve elle bir geri dönüş. Bu arada: migration'lar root'un hiçbir kilidini tutmaz ve `ansekai` kullanıcısı bir kilidi alamaz; sunucunun kendi başlattığı bir kurulum da kurulum kodunu hiçbir yerde göstermez.
6. Bir yeniden başlatma eski bir `request.json` dosyasını kaldırır.
7. Aynı sürümün ikinci bir çalıştırması işe yarar.
8. `push.sh` sürüm kuran bir sunucuyu reddeder ve hiçbir dosyasını değiştirmez; IPv6'nın bir /64'ü koruma için tek adres sayılır, 400 ev sayılmaz. İmzalı olmayan bir paket hiçbir şey çalıştırmaz (release.sh içindeki bir `touch /root/pwned` çalışmamalıdır).
9. Güvenlik duvarı üyeleri izler: v4/v6 eklenir, çöp ve geniş aralıklar yok sayılır (`0.0.0.0/0`, `/1` yarıları, `::/0`, `10.0.0.0/8`), yinelenen açma yok, ayrılan üye kapatılır, symlink bir dosya okunmaz, bir FIFO kimseyi bekletmez, adrese yalnızca benzeyen bir satır hiçbir üyeyi dışarıda bırakmaz.
10. Bir dağıtım: `take.json`, `ansekai-release-take` işini tetikler; drain sırasında ortaya çıkan daha yeni bir sürüm kurulan olur; durum `done` ve kendi sırasıyla biter. Öncesinde düz HTTP üzerindeki bir üye `ANSEKAI_INSECURE_NETWORK` olmadan reddedilir; sonrasında `take.json` olarak konan bir FIFO saniyeler içinde biter. Sonra başlangıçlar: kimsenin onaylamadığı bir sürüm alınmaz, sertifika için bir yeniden başlatmada ya da bir kurulum sırasında da; onaylanmış olan başlangıçtan sonra bütün olarak alınır ve kontrol edilir, bozuk olan geri döner ve sonraki başlangıç ona dokunmaz. Bir alım, ortasında kapanan makineyi atlatır; çalışan sürüm kurulum olmadan yeni bir numara alır; `ship.sh --now` yanında bir alım; isteği kaybolan bir drain sürer. Durmadan ölen ya da her isteği silen bir sunucunun drain'i biter; systemd cevap vermezken süren biri devam eder. systemd'nin vazgeçtiği bir sunucu `rollback` ile geri gelir, yeniden kurulamayan bir sürüm hiçbir odayı bitirmez, geri dönmüş bir node bir `announce`'un yeni numarasını alır ve bütün kalır. Dondurulmuş bir sunucu `ship.sh`'i ve `install.sh`'i reddeder ve olduğu gibi kalır. Maskelenmiş bir unit ve `/dev/null`'a giden bir dosya kapalı kalır, başarısız olmuş bir path unit'i yeniden çalışır ve apt'ın başlattığı hiçbir şeyi yeniden başlatmaz.
11. Kendi deposundaki Caddy'yi kullanan bir main, node'u da oraya taşır (2.10+ gerekir).
12. Yalan söyleyen bir üye (`/tmp/lie.json` ile): sırada ve anahtar sırasında kod enjeksiyonu, pakette ve sürümde yol atlatma (path traversal), kötü imzalı gerçek bir anahtar id'si; hiçbir şey çalışmaz, hiçbir şey yazılmaz, imza hatası günlüğe yazılır. `curl` seçeneği olan üye adları atlanır. Main yokken yüksek bir sıra ve yanlış bir paketle yalan söyleyen bir üye, dürüst bir üyenin sürümünü engelleyemez. Yeni bir sürüm anahtarıyla imzalanmış bir sürüm, o anahtara izin veren listeyi de getirir.
13. Yalan söyleyen bir `status.json` (oda sayısı yerine kod): drain "can't read" der. Son tarihi sonsuza erteleyen bir `status.json`: drain kendi son tarihinde biter.
14. Eski durum klasörü hileleri: kötü sayılar, kötü `previous`, symlink, bir FIFO (timeout 124 testi başarısız kılar).
15. `ansekai` kullanıcısı olarak çalışan bir arka plan değiştiricisi (swapper), drain ve os-check çalışırken sunucu klasörlerindeki `.part*`/`.tmp*` dosyalarını `/root/canary` bağlantılarıyla değiştirir; canary dokunulmamış kalmalıdır. `os-updates.json` olarak konan bir FIFO kimseyi bekletmez, Caddy'nin klasöründeki bir bağlantı root'un bir dosyasını `tls` içine getirmez.
16. Yedekler: en yeni üç eski yedek kalır, sonuç `backup.json` içindedir, az yer varsa hiçbir şey yazılmaz, bir migration rahatsız edilmez; klasör ve dosyalar yalnızca root'undur, eski klasör son dökümüyle gider ve bir döküm sunucunun kullanıcısı olarak geri yüklenir. Birden çok baytlık harflerle yazılmış bir hata da sunucunun okuduğu bir sonuç verir. Sonra SSH üzerinden elle kurulumlar: sağlık kontrolünde terminalini kaybeden iyi biter, orada Ctrl+C ile durdurulan geri döner, betikleri bitmeden elektriği kesilen bir sonraki başlangıçta tamamlanır. Başka birinin imzasını taşıyan bir anahtar listesinin yerine yenisi gelir. Kullanıcısı bir klasörü bağlantıya çevirirken kalan docs, root'un hiçbir dosyasını getirmez. Ve gerçek 1.18.0'daki (git'teki etiketten) bir sunucu, buraya bir rollout ile, ve yalnızca dosyaları alan bir başlangıçtan sonra `ship.sh` ile gelir; Caddy'de duran bir kurulum docs'u çalışır bırakır ve bütün ağ ona geri dönebilir. En son kendi kodunu derlemiş bir sunucu: migration'ları başarısız olan bir paket hiçbir şeyi değiştirmez, bozuk biri derlenen ağaca döner, bir klasör ile bağlantısı arasındaki bir kesintiyi başlangıç düzeltir ve iyi biri kurulur. Bunların arasında geri dönüşler ve kesintiler için dört adım: öldürülen ya da kesilen bir kurulumun yerine koyduğu bir sürüm hiçbir zaman geri dönülecek sürüm olmaz, önceki artık cevap vermiyorsa daha eskisi gelir, cevap vermeyen birine `rollback` olduğu yerde kalır, işaretleri olmayan ve durdurulmuş bir sunucu orada olana döner, sunucusunu başlatamayan bir unit sürümüyle birlikte gider. Kurulumunun ortasında kesilen bir paketi bir sonraki başlangıç, bir not yoksa bir sonraki kurulum bitirir. `/var/lib/ansekai` içinde hiçbir yere ya da root'un bir klasörüne giden linkler, `request.json` adında bir klasör ve gelip giden dosyalar hiçbir kurulumu ve yedeği durdurmaz; storage'ın diski yerinde değilken hiçbir şey kurulmaz ve sunucu çalışmaya devam eder. Elektrik geri dönüş sırasında ve kontrolün ortasında da gider. PostgreSQL bir kontrolün ortasında, storage'ın diski bir elektrik kesintisinden sonra yerinde değilken hiçbir sürüm işaret almaz, daha eski biri boş klasörle başlamaz ve kontrol onlar dönünce kendiliğinden sürer. Başka bir Node.js sürümü için yapılmış bir sürüm onu getirir, geri dönülen sürümde öncekisi vardır. Dolu bir diskte eski sürümler gider ve başka hiçbir yere bir şey düşmez, `ship.sh` yarım dosya bırakmaz, elle kurulan daha eski bir sürüm ne araçlarını ne seçeneklerini bırakır. 1.18.0'dan gelen yol da paketlerde, Node.js'te, dolu bir diskte ve geçişin hemen ardından, iyi ve bozuk bir sürümle, ve bir alımın ortasında kesilir.
17. Caddy admin API'si bir unix soketindedir, 2019 portunda değil. Başka birinin anahtarının yanındaki bir sertifika alınmaz.
18. Panel, docs ve sunucu üç ayrı kullanıcıyla çalışır; panelin ve docs'un içinden `ansekai.env`, `/var/lib/ansekai` ve sunucunun ortamı okunamaz, docs'un içinden panelinki de. Her biri önce kendi ortamını okur, böylece çalışamayan bir komut reddedilmiş gibi sayılmaz.
19. Main'in kendisi: gerçek `install.sh --release`, bir derlemenin bıraktığını bırakan taklit bir `podman` ile. Sürüm orada cevap verince `latest.json`'a geçer; bozuk olan geri döner, `latest.json` olduğu gibi kalır ve `announce` onu reddeder; ardından iyi biri gelip klasörü gittiğinde de, derlenip hiç kurulmamış biri için de.
20. Küçük bir kütüphaneyle `install.sh`'in gerçek `build_library`'si: ilk derleme, zaten orada olan biri ve dosyası birinde açık olan eski bir sürümün üstüne derlenen biri.

21. Main'in kullanımını yalnızca adsız satırda bilen bir sürüme dönüş: satırı sunucu dururken teslim edilir, adları bilen bir sürüme giderken olduğu gibi kalır. Ardından kendi kağıdı olan, başka bir makinenin kağıdını bilen, numarası olup kağıdı olmayan ve ücretleri bekleyen bir main: her seferinde `220_office.sql` dosyası olmayan bir sürüme dönmeyi reddeder ve kendisininkinde kalır. Migration'ı olan sürüme geçer, node olarak ise her sürüme. Son olarak sunucusu 78 ile biten bir sürüm, cevap veren eski sürümleri olan bir makineye gönderilir: ne kurulum, ne `rollback`, ne de bir elektrik kesintisi onlardan birini başlatır; sunucu yeniden burada çalışmaya başlayınca kendi sürümüyle geri gelir.
22. Kilitli kopyalar, sonda yedi adımda; iki sunucu da kuruludur ve main'in bir kullanıcısı sahibin bilgisayarıdır. Anahtar olmadan hiçbir şey çıkmaz. `restore.sh keys`, parolalar `answers.py`'den: yanlışı anahtar yapmaz, `ansekai-copies` olmayan bir sunucu her şey değişmeden önce durdurur, ilk kopyası yapılmayan bir sunucuyla Done denmez, sonra her sunucunun kopyası diğerindedir, başka kimse ona ulaşamaz ve dışarıdaki adres bunu duyar. Her biri nedeni, uyarısı ve bir `/fail` ile reddedilir, iyi kopya da yerinde kalır: imzalanan olmayan dosya, değişmiş olan, daha uzun olan, başka anahtarla imzalanan, gelecekten gelen, başka sunucunun olan, başka anahtarlar için kilitlenen, etiketi sayı olmayan ya da fazlasını taşıyan, disk kadar büyük olan, sonu olmayan liste, eski bir sürüm; kopan bir hat, yönlendirme, saniyede bir bayt gönderen sunucu, aynı anda iki çalışma, öldürülen biri, eski bir kopyanın yeniden verilmesi, kaybolan bir çağrı, boyutta sıçrama. Bir aylık geceler, sonra sınırın üstünde on çöp kopya: iyi gecelerin hepsi kalır. Beş yıl ileride bir saat, yeri olmayan disk. İyi bir yedeğin yanında başarısız olan kopya (`age` yok, dolu disk, zayıf anahtar, imza anahtarı yok, ortada öldürme, Caddy'nin klasöründe ve veritabanında tuzaklar). `restore.sh try` yanlış parolayla, iki anahtarla, `--keep` ile, başka dosya veren bir sunucuyla, program başlatan bir dökümle (önce superuser olarak çalıştığı gösterilir), klasöründen çıkan tar'larla, başka yere götüren ya da binlerce kat derin etiketlerle, bir başkasının kopyası açılırken hiç cevap vermeyen ya da hiç susmayan bir sunucuyla, başka anahtarla imzalayan, önceki anahtarla yeni kopya veren ve adı komut olan sunucuyla. Tek başına adı verilen yeni bir sunucu, hepsinin başka bir sırası ve temelli giden biri: kopyaları listelenir ve açılır, sonra geri gelir. En son `uninstall.sh --purge --yes`, diğer sunucunun kopyalarını bırakır.

23. Kendi makinelerinde `way-back.sh`, aşağıya bak.

### `Ansekai/deploy/test/way-back.sh` — sunucuları geri getirmek ve taşımak

`run.sh` onu sonunda, ya da yarım saat süren `only=way-back` ile tek başına okur. Bir main, bir node, sahibin hiçbiri olmayan bilgisayarı, ve `machine`'in yaptığı yeni makineler. `fills` ve `saves` bir sunucuya tablolar ve oyuncu dosyaları verir, `has` bir oyuncunun kaybedebileceği her şeyi tek satırda toplar, `leads_to` bir adı başka bir konteynere çevirir, `turns` bunu `restore.sh` onu beklemeye başlayınca yapar, `took` bir bölümün ne kadar sürdüğünü yazar.

1. Kopyalarda oyuncuların dosyaları vardır; onları saklayan hiçbir şey okuyamaz ve hiçbir boyut öğrenemez. İkinci anahtarla, yanında durandan başka bir şey bilmeyen bir bilgisayarda açılırlar, sahibinkinde de hiç sunucu olmadan. Eskiler orada dört haftadan sonra gider. Sonu olmayan tek satırlık bir indeks belleği doldurmaz.
2. Bir node geri gelir. Son kopyasında `install.conf` içinde komutlar, `ansekai.env` içinde `LD_PRELOAD` ve Caddy'nin klasöründe linkler vardır. Main onu hâlâ duyar, sonra duymaz, yanlış bir sözcük onu bitirir, kurulumun ortasında önce sahibin bilgisayarı, sonra yeni makinenin elektriği gider ve aynı komut sürer. Dosyalar yoldayken Ctrl+C onu bitirir ve hiçbir şey sormaz, başka altmış kadar anda da saniyeler içinde bitirir ve geriye bir şey bırakmaz, parola isteyen bir makine reddedilir, eski makine geri gelmişken hiçbir şey başlamaz. Her şey yerindedir, komutlardan hiçbiri çalışmamıştır ve sırları kimse okuyamaz.
3. Çalışan bir node taşınır. Kendisinin yanında geri getirilemez, son kopyası başarısız olur ve o çalışmaya devam eder, odalar biterken sahibin bilgisayarı uykuya dalar ve sunucu kalır, taşıma, odalar biterken ve başka bir pencere hâlâ bakarken geri alınır, başka yerde hiç çalışmadan geri döner, ikinci bir çalışma odaları daha erken bitirir, son adımda yeni makinede yer kalmaz, biri son kopyadan önce ayarları değiştirir, durdurulmuş bir sürüm anahtarı ve terminale çizen bir sunucu işe yaramaz, odaları bitince taşınır, eski makinesi başlatılır, güncellenir ve yeniden kurulur ama kıpırdamaz, kabul edilen kayıpla bir kez daha geri döner, sonunda tamamen taşınır: önceki makinede ondan hiçbir şey kalmaz.
4. Kalan tek sunucu yalan söyler: kimsenin imzalamadığı bir sürüm, değiştirilmiş bir paket ve değiştirilmiş dosya paketleri reddedilir, yeni makineye çalışacak hiçbir şey gitmez.
5. Bir main kâğıdıyla, node'ların kabul edeceği bir sonraki sürüm numarasıyla geri gelir, ve bu arada çıkarılmış bir sunucu dışarıda kalır.

### `Ansekai/deploy/test/stub/main.py` — dağıtım testi için sahte main

`main` konteyneri içinde 8080 portunda ya da `PORT` içindekinde bir Python `ThreadingHTTPServer`. `X-Ansekai-Network-Key` başlığının `ansekai-net:test:secret` olmasını ister (yoksa 403). `GET /api/network/release` en yeni manifesti (`want=approved` için `/tmp/approved` dosyasının sırasını taşıdığı manifesti, dosya boşsa 404), imzasını hex olarak, anahtar listesini ve onun imzasını döner (gerçek sunucunun verdiği biçimin aynısı); `/tmp/lie.json` ya da `LIE`'nin adını verdiği dosya varsa onun yerine onu ve paket olmayan bir paketi döner (test bir üyeyi bu şekilde yalan söylettirir). `GET /api/network/release/package?name=...` paket dosyasını döner (adın `os.path.basename` değerini kullanır). Diğerleri 404. Günlük kaydı susturulmuştur.

### `Ansekai/deploy/test/stub/server.mjs` — sahte panel

Dört satır: `127.0.0.1:$PORT` (varsayılan 3000) üzerinde her şeye "panel" yanıtı veren bir HTTP sunucusu. Her yanıt, `health` için çalışıyor sayılır.

### `Ansekai/deploy/test/stub/docs.mjs` — sahte docs

`127.0.0.1:$PORT` (varsayılan 3001) üzerinde bir HTTP sunucusu: docs'un gönderdiği başlıklarla `$ANSEKAI_BACKEND_URL/api/docs` adresine sorar ve gelen cevabı döner, böylece test sunucunun docs'u kim sandığını görür.

### `Ansekai/deploy/test/stub/answers.py` — klavyedeki biri

`answers.py '[["ne sorduğu", "cevap"], ...]' <program>` bir programı kendi terminaliyle çalıştırır ve her cevabı sorusu görününce, bu sırayla yazar. `^C` cevabı Ctrl+C'ye basar. `age` parolayı terminalden alır, başka yerden değil.

### `Ansekai/deploy/uninstall.sh` — Ansekai'yi bir sunucudan kaldırır

Seçenekler `--purge` ve `--yes`. Root ister. `install.conf` içinden `domain`, `tls_port`, `tcp_port`, `udp_port` değerlerini okur. `--purge` ile ve `--yes` olmadan kullanıcı domain'i yazmalıdır (bilinmiyorsa "delete"). Adımlar: tüm unit'leri devre dışı bırakır ve kaldırır (`ansekai-backend/panel/docs/guard`, cert, backup, release-check, release-take path ve service, os-check, firewall, copies zamanlayıcıları/servisleri), `/usr/local/sbin` içindeki betikleri (`ansekai-sync-certs`, `ansekai-backup`, `ansekai-copies`, `ansekai-firewall`, `ansekai-os-check`, `ansekai-release`) ve sysctl dosyasını kaldırır. Caddy: yalnızca Caddyfile "Written by install.sh" içeriyorsa bir yorumla değiştirilir ve Caddy durdurulur; aksi halde olduğu gibi bırakılır. Güvenlik duvarı: oyun portu kurallarını, `ansekai-member` kurallarını kapatır, ve Cloudflare kuralları varsa 443'ü herkese yeniden açar; 80, 443 ve SSH kalır. `/opt/ansekai` ve LLVM apt listesi/anahtarını kaldırır. `--purge` olmadan nelerin kaldığını söyler, bu sunucunun son kilitli kopyalarını da. `--purge` ile: `ansekai` veritabanını ve rolünü siler, `$DATA`, `/var/backups/ansekai`, `/var/backups/ansekai-out`, `$ETC` ve `/var/lib/ansekai-release` klasörlerini siler, başka sunucuların kilitli kopyalarını ayrıca sorar (`copies` sözcüğü onları siler, `--yes` bırakır), `ansekai`, `ansekai-web` ve `ansekai-docs` kullanıcılarını kaldırır. Onsuz veritabanı, oyuncu dosyaları, yedekler ve ayarlar kalır ve `install.sh` yeniden kurabilir. "Written by install.sh" işareti `Caddyfile.template` dosyasının ilk satırıdır, bu yüzden `install.sh` ile yapılmış bir Caddyfile eşleşir.

### `Ansekai/deploy/watch/worker.js` — her sunucuyu dışarıdan izleyen Cloudflare Worker

Bir sunucu tüm makinesinin kapalı olduğunu söyleyemez; bu söyler. Cron her dakika (bkz. `wrangler.toml`).

#### Sabitler
`kTries = 3`, `kTryEvery = 20_000` ms (denemeler arası; bir systemd yeniden başlatmasına sığar), `kAskTimeout = 10_000` ms, `kRemindEvery = 30 * 60_000` ms.

#### varsayılan dışa aktarım (default export) `{ scheduled, fetch }`
`scheduled(event, env, context)`, `watch(env)` fonksiyonunu `context.waitUntil` içinde çalıştırır. `fetch()` her zaman 404 "Not found" yanıtlar (herkese açık hiçbir şey yok).

#### `watch(env, sleep)`
Dışa aktarılmıştır (test kullanır). `env.SERVERS` değerini okur (virgüllü liste, boşlukları ve sondaki eğik çizgileri kırpar), önceki durumu KV `env.STATE` içindeki `state` anahtarından (JSON) okur, tüm sunucuları paralel olarak `check` ile kontrol eder. Her sunucu için: ok ve kapalı olarak biliniyorsa: "Resolved ... It was down for N" gönderir ve durumdan çıkarır. Ok değil ve bilinmiyorsa: `{since, toldAt}` kaydeder ve "Problem" gönderir. Ok değil ve biliniyorsa ve `now - toldAt >= 30 min` ise: "Still a problem" ve `toldAt` günceller. Aksi halde eski girdiyi korur. KV yalnızca JSON farklıysa yazılır (ücretsiz KV günde 1000 yazma izin verir).

#### `check`
En fazla 3 deneme; denemeler arasında `sleep(20 s)`. Her denemede 10 sn zaman aşımı ve user agent `ansekai-watch` ile `fetch(<server>/api/health)`. OK, `response.ok` demektir. Kötü bir durum, `It answers <status>` nedenini oluşturur; gövdede bir `failing` dizisi varsa `, failing: a, b` eklenir. Zaman aşımı "No answer in 10 s." verir; diğer hatalar "It can't be reached: ..." verir. Denemelerden herhangi birine yanıt veren sunucu canlıdır.

#### `minutes`
Bir süreyi biçimlendirir: 60 dakikadan az ise `N min` (en az 1), değilse `H h M min`.

#### `send`
Metin `"<state>: <title>\n<detail>\n(ansekai-watch)"`. Yapılandırılmış her kanala `Promise.allSettled` ile gönderir, böylece bir hata diğerlerini durdurmaz: Telegram (`TELEGRAM_TOKEN` + `TELEGRAM_CHAT`), Discord (`DISCORD_WEBHOOK`), e-posta (`EMAIL`, `EMAIL_FROM`, `EMAIL_TO`). Hatalar yalnızca `console.error` ile günlüğe yazılır.

#### `post`
Bir URL'ye JSON POST eder; ok değilse hata fırlatır (`<host> answered <status>`).

#### `mail`
`cloudflare:email` modülünü tembel (lazy) olarak içe aktarır, düz metin bir RFC 822 mesajı oluşturur (From, To, Subject, Message-ID, Date, MIME, UTF-8) ve `env.EMAIL.send` çağırır.

### `Ansekai/deploy/watch/worker.test.mjs` — izleyicinin testleri (`node --test`)

Sahte `env` (bir `writes` sayacı olan KV) ve `globalThis.fetch` yerine geçen `pretend(answers, sent)`: Telegram/Discord çağrıları kaydedilir, bir sunucu host'u bir duruma eşlenir (eksik = hata fırlatır, 503 = gövde `failing: ["database"]`).

#### test "a server that is down is told once, again after half an hour and once when it is back"
Sağlıklı: mesaj yok, KV yazması yok. Bir sunucu erişilemez: Telegram ve Discord'un her birinde `Problem: https://node.test is down\nIt can't be reached` ile başlayan bir mesaj. 10 dakika sonra: hiçbir şey. Toplam 31 dakika sonra: "Still a problem" ve bir yazma daha. 503 hâlâ kapalı sayılır. Tekrar açık: "Resolved ... It was down for 36 min" ve durum `{}` olur. `Date.now` taklit edilir.

#### test "a server that answers one of its three asks isn't down, a 503 says what fails"
main.test iki kez başarısız olur, üçüncüde yanıt verir (3 istek, uyarı yok); node.test `failing: ["database","disk"]` ile 503 yanıtlar: "It answers 503, failing: database, disk." içeren iki mesaj (iki kanal da).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
| --- | --- | --- |
| `SRC` / `DEPS` / `NODE` | `/opt/ansekai/src` / `deps` / `node` | Kod, derlenmiş kütüphaneler, Node.js |
| `NODES` | `/opt/ansekai/nodes` | Her Node.js bir `v<version>` klasöründe |
| `DATA` / `ETC` | `/var/lib/ansekai` / `/etc/ansekai` | Veri ve ayarlar |
| `STATE` (release.sh) | `/var/lib/ansekai-release` | Root'un kendi sürüm durumu |
| `LOCKS` | `/var/lib/ansekai-release/locks` | `install`, `database`, `build`; 700, onları yalnızca root açar |
| `UPDATE` | `/var/lib/ansekai/update` | Sunucuyla paylaşılan request/status/take dosyaları |
| `CLANG` | 21 (yedek 19+) | Derleyici, C++23 |
| `NGHTTP3` / `NGTCP2` / `CASSANDRA` | 1.18.0 / 1.25.0 / 2.17.1 | sha256 denetimiyle derlenen kütüphaneler |
| `NODE_VERSION` | 24.24.0 | LTS hattından Node.js (panel 20.9+ ister), iki arşivin sha256'sıyla |
| `LLVM_KEY` / `CADDY_KEY` | parmak izleri | apt depolarının anahtarları, `apt_key` denetler |
| varsayılan portlar | panel 3000, docs 3001, docs API 3002, sunucu 4000, TLS 4443, TCP 4001, UDP 4002 | 80 ve 443 reddedilir (Caddy) |
| gossip / peer portu | 4004 udp / 4006 tcp+udp | Bir ağın sunucuları arasında, `ansekai.env` içinden |
| en düşük çekirdek / OpenSSL / Caddy | 6.0 / 3.5 / 2.10 (deposu kullanılıyorsa) | Kesin kontroller |
| members dosyası sınırı | 256 satır | Fazlası: dosya yok sayılır |
| izin verilen üye aralıkları | IPv4 /16..32, IPv6 /48..128 | Daha genişleri atlanır |
| drain varsayılanı | 24 saat | `request.json` içine yazılan son tarih (milisaniye) |
| drain zamanlamaları | yoklama 10 sn, 30 sn sonra durum yok, durum eskimesi 60 sn, son tarih toleransı 120 sn, aralarında on dakika olmayan üç başlangıç, ilerleme her 300 sn | Bkz. `drain` |
| `health` | 50 deneme, 2 sn arayla, tek süreçten üst üste altı iyi cevap | Her HTTP durumu 1xx-5xx canlıdır |
| tutulan sürümler | çalışan, önceki, `latest.json`'ınki ve cevap vermiş bir tane daha; klasör ve paket olarak | `prune` gerisini temizler |
| bir sürümün migration'ları | dolu bir tabloyu 30 dk bekler | `migrate.sh`, `ANSEKAI_MIGRATE_SECONDS` |
| kurulum kilidi | bir kurulum diğerini 2 saat bekler, bir başlangıç beklemez, ondan sonraki kontrol 2,5 saat bekler | `$LOCKS/install` |
| yedek saklama | 14 gün, en yeni 3 tanesi hep | `backup.sh`, `/var/backups/ansekai` içinde |
| bir yedek için yer | sonuncusu ve çeyreği kadar, artı 1 GB | `backup.sh` daha azında hiçbir şey yazmaz |
| bu sunucunun kilitli kopyaları | son 3 tanesi | `OUT_KEEP`, `/var/backups/ansekai-out` içinde |
| başka bir sunucunun kopyaları | en yeni 3, 14 gün, 4 hafta | `copies.py` içinde `NEWEST`, `DAYS`, `WEEKS` |
| onların yeri | her sunucu için 2 GB ya da diskin onda biri, tek kopya en çok bunun çeyreği; 3 GB ya da diskin onda biri boş kalır | `LIMIT` ya da `copy-takes` içinde `limit <MB>`, `SPARE`; üstünde son 2 (`EXTRA`) |
| kopya gecikmiş sayılır | 26 saat sonra | `SILENT` |
| `copies.py` içinde `PACK`, `STEP`, `FILES` | 32 MB, 1 MB, 5 GB | oyuncu dosyalarını taşıyan bir paket en çok, son paket bunun tam bir katına doldurulur, ve bir sunucunun paketleri (ya da diskin onda biri, `ANSEKAI_COPY_FILES_MB`) |
| kopyaların yolları | bir adres için saatte 240 liste ve 30 dosya, günde 600 paket, herkes için günde 2000 paket, aynı anda 2 dosya, herkes için 16 | `backend/src/network/copies.cpp` |
| sahibin bilgisayarındaki kopyalar | her sunucunun son 8 tanesi | `restore.sh` içinde `KEEP` |
| bir zamanlayıcı çalışmasının süresi | firewall 1 dk, certs 2 dk, os-check 10 dk | unit'lerin `TimeoutStartSec` değeri |
| bir üyenin cevabı / paketi | en çok 1 MB / 1 GiB | `ask`, `MAX_PACKAGE` |
| veritabanının cevabı | en çok 30 sn, 64 KB | `network` |
| install içinde sync-certs denemeleri | 36 x 5 sn | 3 dakika |
| Caddy reload/restart zaman aşımı | 120 sn | `install.sh` |
| `ship.sh` `--wave` | 5 | Kanaryadan sonra paralel sunucular |
| ship izleme | yoklama 15 sn, 20 kayıp okuma, not her 300 sn | |
| `NAME` (ses.sh) | `ansekai-games` | AWS'teki configuration set, topic, kuyruk ve kullanıcı |
| `ses.sh`'in kuyruğu | 14 gün, 60 sn | Bir mesajı ne kadar sakladığı, alınmış birinin ne kadar gizli kaldığı |
| `ANSEKAI_SES_REGION`, `_KEY_ID`, `_SECRET`, `_DOMAIN`, `_SET`, `_QUEUE` | boş | Oyunlar için adresler, main'in `ansekai.env` dosyasında. Altısı birden, yoksa hiç yoktur |
| watch worker | 3 deneme, 20 sn arayla, 10 sn zaman aşımı, 30 dk'da bir hatırlatma | cron her dakika |
| `put`/`backup`/`os-check` dosyaları | yazarken 0600 | Sonra yeniden adlandırılır |
| `IMAGE` | digest'iyle `docker.io/library/debian:13` | Derleme konteyneri |
| frontend secret | 32 rastgele bayt hex | `ANSEKAI_FRONTEND_SECRET` |
| kurulum kodu | 24 rastgele bayt hex | `ANSEKAI_SETUP_TOKEN` |
| DB parolası | 24 rastgele bayt hex | `DATABASE_URL` içinde |

## Isıran şeyler (Things that bite)

- **Sunucunun klasörlerine güvenilmez.** `/var/lib/ansekai/*`, root çalışırken bir adı symlink ya da FIFO ile değiştirebilecek `ansekai` kullanıcısına aittir. Bu yüzden root kodu `put` ve `server_file`, Python `O_NOFOLLOW` + `O_NONBLOCK` desenini ve sayılar için `count`/`seen` kullanır. O klasörlere asla düz `>` ile yazma, onları `cat` ya da `[[ -f ]]` ve ardından bir okumayla okuma ve oradan bir değeri `(( ))` içine koyma.
- **Veritabanına da güvenilmez.** Onu sunucu yazar, yani oradan gelen bir ad, rol ya da anahtar girdidir: bir programa vermeden önce biçimini denetle (`url_of`, `count`, bir regex) ve önüne `--` koy.
- **Root'un çalıştırdığı şey root'un olmalıdır.** `--no-same-owner` ile aç, `--chown=root:root` ile kopyala: bir arşiv ve bir klon başkalarının kullanıcı numaralarını taşır.
- Bu betiklerde **`python3` hep `-I` ile**, yoksa root'un o an bulunduğu klasörden modül yükler.
- **Kilitli bir kopya hakkında hiçbir şey imzasından önce sayılmaz**, ve bir kopyayı yalnızca yaşı gönderir. İçine girilmiş bir sunucunun anahtarı da girenlerdedir: söylediğine güvenen bir kontrol ya da yeni kopyalara yer açan bir kural, iyi olanları dışarı itmesine izin verirdi.
- **Bir sırrı asla argüman olarak verme** (ps gösterir). Betikler ortam değişkenleri, stdin ya da bash ikamesi kullanır. Bunu koru.
- **Sıralar yalnızca yukarı gider.** Geri alma, daha eski bir manifest değil, daha yüksek sıralı yeni bir manifesttir (`announce`). Sunucu daha eski listeleri ve sürümleri reddeder.
- **`--now` odalar için beklemeyi atlar.** Odalar yine de kendi durdurma işlemlerini yapar. Onsuz bir kurulum 24 saate kadar bekleyebilir.
- **`install.sh` içindeki sıra:** derlemelerden önce portlar; `panel.env` öncesinde `ansekai.env` (frontend sırrı); `apply --no-restart` öncesinde veritabanı (sürüm onu kendi build'ine getirir), servislerden önce de o; Caddy öncesinde yeniden `check_ports`; `docs.env` ancak Caddy onun adlandırdığı kapıyla çalışınca; en sonda `confirm`. `set -e` ilk başarısız komutta durur.
- **Seçenekler hatırlanır, birkaçı hariç:** `--take-ports`, `--now`, `--update-caddy`, `--release`, `--package` ve `--build-only` asla kaydedilmez.
- **Kaynak modu bir sürüm sunucusunda reddeder** (`/opt/ansekai/src` bir symlink). Böyle bir sunucuyu `ship.sh` ya da `install.sh --package` ile güncelle.
- **Bir sürüme giden her yol onun `install.sh`'inde biter**, bir başlangıç da. Yalnızca dosyalar gelirse yeni sunucu öncekinin unit'leri, güvenlik duvarı ve yedeğiyle çalışır ve bunu kimse görmez: `system` onların kimin olduğunu söyler, sunucu bunu main'e bildirir ve bir rollout bir node'u yalnızca ikisi birden varsa sayar.
- **`take`, release.sh'in bir kopyasını çalıştırır** çünkü kurulum, çalışma sırasında kurulu betiği değiştirir.
- **`ship.sh`'in `failed` dizisi globaldir**, bu yüzden bir başarısızlıktan sonra hiçbir sonraki dalga çalışmaz. Kalanlar için `ship.sh` yeniden çalıştır: o sürümde olan bir sunucu yine sorunsuz çalışır.
- **`ship.sh` doğrulamayı main'in `release.sh` dosyasıyla yapar**, paketten hiçbir şey çalıştırmadan önce. Bunu paketin kendi kopyasını kullanacak şekilde değiştirme: kötü bir paket root olarak çalışırdı.
- **Sürümlerde Docs**, yalnızca derleme sırasında main'in `install.conf` dosyasında `docs=` varsa bulunur.
- **`hold-release`** dosyası `/etc/ansekai` içinde bir sunucunun sürümünü dondurur: `ship.sh`, `install.sh` ve `apply` hata verir ve hiçbir şeyi değiştirmez, `update` ve bir başlangıç ona dokunmaz.
- **`ANSEKAI_SES_` satırları yalnızca main içindir.** Node'lardaki oyunların mailleri main üzerinden gider. Anahtarın bir node'daki kopyası ortada durmaktan başka bir şey yapmaz.
- **Başka `ANSEKAI_SES_` ayarları yeni bir kontrol ister.** Yeni bir anahtar da: **Şimdi kontrol et** yeniden iyi geçene kadar hiçbir oyun bizim adreslerimizden göndermez.
- **Cloudflare modu** 443'ü Cloudflare aralıkları dışında herkese kapatır; liste okunamazsa ve eski kopya yoksa kurulum başarısız olur.
- **Güvenlik duvarı betiği symlink bir members dosyasını yok sayar** (test edilmiştir). Bağlantıları izleyecek şekilde "düzeltme".
- **Bir sürüm `confirm`'e kadar denemededir.** Geçişten öncesinden kontrolüne kadar onu `trying` dosyası adlandırır, bu sunucu ona geri dönerken de. Bir kurulumdan çıkan her yol `confirm`, `go_back` ya da `abandon` ile bitmeli ya da `trying`'i bir sonraki başlangıca bırakmalıdır.
- **`set -e` bir koşulda biter.** Bir `if` içindeki, `||` ya da `&&` önündeki ya da `$( )` içindeki bir işlev, içindeki her hatadan sonra sürer. `set -e`'ye güvenen bir işlev kendi satırında ya da `attempt` ile çağrılır; ötekiler her adımı kontrol eder.
- **`previous` yalnızca burada cevap vermiş bir sürümü adlandırır**, işaretlerden önceki bir sunucuda da çalışmış birini. Onu `apply`, `confirm` ve `go_back` yazar. `answered` ve `failed` işaretleri sürümün klasöründedir ve onunla gider.
- **Bir sunucunun ne çalıştırdığını klasörü söyler.** `$STATE` içindeki dosyalar değil, `current/version` ve `current/manifest.json`: `running` ve `installed` kullan.
- **Root'un dosyaları `record` ve `place` ile yazılır**; böylece bir elektrik kesintisi ya da dolu bir disk asla yarım dosya bırakmaz.
- **Migration'lar yalnızca ekler.** Önceki sunucu kurulum sırasında onların üstünde hizmet verir ve sürüm geri dönünce yine onların üstünde çalışır.
- **`health` bir 503'ü canlı sayar.** Bu kasıtlıdır; böylece bir veritabanı kesintisi iyi bir sürümü geri almaz.
- **Test zaman ister:** install.sh her çalıştırmada bir sertifika için 3 dakikaya kadar bekler, bu yüzden testler zamana değil günlük satırlarına dayanır.
- **İzleyici worker KV'ye yalnızca değişimde yazar.** Her dakika yazmak ücretsiz kotayı aşardı.

## Nasıl değiştirilir

1. **install.sh'e yeni bir seçenek ekle** (örneğin `--foo-port`): değişkeni varsayılanıyla `panel_port` yakınına ekle; `case` döngüsüne ekle; bir port ise port döngüsünde doğrula; hatırlansın diye `put "$CONF"` bloğuna yaz; gereken yerde kullan (`set_env`, şablonlar, `ufw`, `check_own_ports`). Bir şablona girecekse, şablona `@FOO@` yer tutucusunu ve bunun için bir `sed -e` ekle.
2. **Yeni bir systemd unit'i ya da zamanlayıcı ekle:** dosyayı `Ansekai/deploy/systemd/` içine koy; `install.sh` tüm klasörü kopyalar. Adını bir `turn_on` satırına, ve `uninstall.sh` içindeki unit listesine ekle. Bir betik çalıştırıyorsa, "Services" bölümünde diğer betiklerin yanına bir `put /usr/local/sbin/ansekai-<name> 755 root:root <...` satırı ekle ve `uninstall.sh` içinde kaldır.
3. **Sürüm manifestine yeni bir alan ekle:** `sign_manifest` içindeki Python'a ekle; önemli olduğu yerde `field` ile oku (bir kontrol için `verify`; bir eylem için `install.sh`, `caddy` alanının okunduğu gibi). Sayıysa `count` ile oku. `test/run.sh` içine bir adım ekle. Unutma: eski sunucular bilinmeyen alanları yok sayar.
4. **Sunucunun klasörlerinde root olarak çalışan bir betik ekle:** `os-check.sh` içindeki deseni kopyala (`O_NOFOLLOW`, `O_NONBLOCK` ve `S_ISREG` ile oku, `.part` yazıp `rename` et) ya da `release.sh` içinde `server_file` ve `put` çağır. `test/run.sh` içindeki swapper testine bir durum ekle (klasörü `folders` listesine ekle) ve bir FIFO dene.
5. **Başka bir kanalı izle (örneğin Slack):** `watch/worker.js` içinde `send` fonksiyonuna bir `post(...)` çağıran `if (env.SLACK_WEBHOOK)` dalı ekle, `worker.test.mjs` içine `pretend` ile kaydeden bir test ekle ve değişkeni `watch/README.md` ve `wrangler.toml` içinde belgele.
