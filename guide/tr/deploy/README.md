# deploy — modül dizini

## Bu modül nedir

`Ansekai/deploy`, Ansekai'yi gerçek bir Linux sunucusuna kuran ve güncel tutan klasördür. Ansekai oyun backend'idir: bir C++ sunucusu ve admin panelini taşıyan bir Next.js sitesi. Tsunagi, sunucunun üstünde durduğu io_uring ağ motorudur. Kura nesne deposudur. Docs dokümantasyon sitesidir. Dördü yan yana klasör olarak durur (`Ansekai`, `Tsunagi`, `Kura`, `Docs`).

Modül çoğunlukla bash betiklerinden oluşur; yanında systemd unit'leri, Caddy / ortam dosyası / güvenlik duvarı şablonları ve küçük bir Cloudflare Worker vardır. İçinde C++ yok. Altı iş yapar:

1. Bir sunucuyu kaynaktan (`push.sh` + `install.sh`) ya da imzalı paketten (`install.sh --package`) **kurar**.
2. **Sürüm çıkarır**: main bir kez Debian 13 konteynerinde derler, paketler ve imzalar (`release.sh`, `release-keys.sh`).
3. **Dağıtır**: paketi diğer sunuculara gönderir (`ship.sh`) ya da node kendisi çeker (`release.sh update` ve `take`).
4. **Her sunucuda zamanlayıcılar**: başka sunucular için kilitli kopyasıyla gece veritabanı yedeği, başkalarının kopyalarını almak, diğer üyeler için güvenlik duvarı, güvenlik güncellemesi sayacı, sertifika kopyası.
5. **Test ve izleme**: `test/run.sh` her şeyi iki Debian konteynerinde çalıştırır; `watch/worker.js` her sunucuyu dışarıdan yoklar.
6. **Oyunlar için adresler**: `ses.sh`, main'in oyunların maillerini Amazon SES üzerinden göndermesi için gerekenleri bir AWS hesabında oluşturur.

Bilmen gereken kelimeler:
- **main**: bir ağın ilk sunucusu. Admin tarafı onundur, sürümleri o derler ve imzalar.
- **node**: aynı ağın diğer sunucuları. Sadece paket kurar, asla derlemez.
- **room**: sunucuda çalışan bir oyun oturumu. "Drain", yeni room almamak ve eskilerin bitmesini beklemek demektir.
- **manifest**: bir sürüm paketini, sha256'sını, sürümünü, sequence'ını ve imzalayanı adlandıran küçük imzalı JSON.
- **sequence**: sadece artan sayı. Sunucu, gördüğünden küçük hiçbir şeyi kabul etmez.
- **root key / release key**: Ed25519 anahtarları. Root key sahibin bilgisayarındadır ve release key listesini imzalar. Release key main'dedir ve her manifest'i imzalar.
- **Caddy**: öndeki web sunucusu. Let's Encrypt sertifikası alır, panele ve sunucuya yönlendirir.

## Sistemde nerede durur

```
sahibin bilgisayarı             main                          node'lar
push.sh, release-keys.sh   ->   install.sh, release.sh   ->   release.sh, install.sh
                                ship.sh  --- ssh/scp --->
                                /api/network/release  <--- node sorar (önce main, sonra üyeler)
Cloudflare Worker  ---- GET /api/health ---> her sunucu
AWS CloudShell: ses.sh  --- altı satır, elle ---> main'in ansekai.env dosyası
```

- **Kim çağırır**: bir insan (SSH ya da sahibin bilgisayarı), systemd zamanlayıcıları ve path'leri, bir de Ansekai sunucusunun kendisi (`take.json` ve `status.json` yazar; bir node'un sunucusu diğer node'lara `/api/network/release` cevabı verir).
- **Neyi çağırır**: apt, PostgreSQL (`psql`, `pg_dump`), Caddy, ufw ve nftables, podman, systemd, ssh/scp/rsync ve sunucunun `/api/health` ile `/api/network/release` HTTP yolları. `ses.sh` yalnızca Amazon'un `aws` komutunu çağırır.
- **Sunucuyla ortak olan**: `/var/lib/ansekai/update` klasörü (`request.json`, `status.json`, `take.json`, `take-state.json`), `ansekai.env`, `install.conf`, bir de `os-updates.json` ve `members` dosyaları.

## Dosyalar

| Dosya | Ne tutar | Nerede okunur |
| --- | --- | --- |
| `install.sh` | Bir sunucuyu dört kipte kurar ya da günceller (source, release, package, build) | [part-1](part-1.md#ansekaideployinstallsh--bir-sunucuyu-kurar-ya-da-günceller) |
| `push.sh` | Kodu bilgisayarından kopyalar, SSH ile `install.sh` çalıştırır | [part-1](part-1.md#ansekaideploypushsh--kodu-bilgisayarından-sunucuya-kopyalar-ve-installsh-çalıştırır) |
| `release-keys.sh` | Kök anahtar aracı: `init`, `sign`, `show` | [part-1](part-1.md#ansekaideployrelease-keyssh--kök-anahtar-aracı-sahibin-bilgisayarında-çalışır-asla-bir-sunucuda-değil) |
| `paper.sh` | Geri yüklemeden sonra main'in hangi makine olduğunu imzalar: `make` | [backend-office](../backend-office/part-1.md#deploypapersh) |
| `release.sh` | Sürüm derleme, imzalama, doğrulama, uygulama, drain, geri alma, bulma ve alma | [part-1](part-1.md#ansekaideployreleasesh--sürümleri-derler-imzalar-doğrular-kurar-geri-alır-ve-dağıtır) |
| `scripts/backup.sh` | Gece PostgreSQL dökümü, 14 gün saklar | [part-1](part-1.md#ansekaideployscriptsbackupsh--gece-postgresql-dökümü-14-gün-saklar) |
| `scripts/copies.py` | `ansekai-copies`: başka sunucuların kilitli kopyalarını alır ve saklar | [part-1](part-1.md#ansekaideployscriptscopiespy--başka-sunucuların-kilitli-kopyalarını-saklar) |
| `scripts/restore-here.sh` | Geri dönüşün yeni bir makinede, ve taşınan bir sunucunun eskisinde çalışan yarısı | [part-1](part-1.md#ansekaideployscriptsrestore-heresh--geri-dönüşün-bir-sunucuda-çalışan-yarısı) |
| `restore.sh`, `age.sha256` | Yedek anahtarları, kimin kopyasını kim saklar, bir kopyayı açmak (`keys`, `list`, `try`), bir sunucuyu geri getirmek (`main`, `node`) ve taşımak (`move`); age'in toplamları | [part-1](part-1.md#ansekaideployrestoresh--kilitli-kopyalar-sahibin-bilgisayarından) |
| `scripts/migrate.sh` | Bir sürümün migration'larını ona geçilmeden önce çalıştırır | [bölüm-1](part-1.md#ansekaideployscriptsmigratesh--bir-sürümün-migrationları-ona-geçilmeden-önce) |
| `scripts/firewall.sh` | Gossip ve peer portlarını üyelere açar | [part-1](part-1.md#ansekaideployscriptsfirewallsh--gossip-ve-üye-çağrısı-portlarını-diğer-sunuculara-açar) |
| `scripts/os-check.sh` | Bekleyen güvenlik güncellemelerini sayar | [part-1](part-1.md#ansekaideployscriptsos-checksh--bekleyen-güvenlik-güncellemelerini-sayar) |
| `scripts/sync-certs.sh` | Caddy'nin sertifikasını oyun portlarına kopyalar | [part-1](part-1.md#ansekaideployscriptssync-certssh--caddynin-sertifikasını-oyun-portlarına-kopyalar) |
| `ses.sh` | Oyunların adresleri için Amazon SES'te domain'i, kuyruğu ve anahtarı oluşturur | [part-1](part-1.md#ansekaideploysessh--oyunların-adreslerinin-amazon-seste-istediği-her-şey) |
| `ship.sh` | Main'in son sürümünü diğer sunuculara gönderir (önce canary, sonra dalgalar) | [part-1](part-1.md#ansekaideployshipsh--mainin-son-sürümünü-diğer-sunuculara-gönderir) |
| `uninstall.sh` | Ansekai'yi sunucudan kaldırır (`--purge` veriyi de siler) | [part-1](part-1.md#ansekaideployuninstallsh--ansekaiyi-bir-sunucudan-kaldırır) |
| `test/way-back.sh` | Sunucuları geri getirmek ve taşımak, `test/run.sh`'in son bölümü | [part-1](part-1.md#ansekaideploytestway-backsh--sunucuları-geri-getirmek-ve-taşımak) |
| `test/run.sh` | İki Debian konteynerinde uçtan uca test (53 adım) | [part-1](part-1.md#ansekaideploytestrunsh--deployun-iki-debian-konteynerinde-uçtan-uca-testi) |
| `test/stub/main.py` | `/api/network/release` sunan sahte main | [part-1](part-1.md#ansekaideployteststubmainpy--dağıtım-testi-için-sahte-main) |
| `test/stub/server.mjs` | Sahte panel ("panel" cevabı verir) | [part-1](part-1.md#ansekaideployteststubservermjs--sahte-panel) |
| `test/stub/docs.mjs` | Sahte docs (sayfalarını sunucudan ister) | [part-1](part-1.md#ansekaideployteststubdocsmjs--sahte-docs) |
| `test/stub/answers.py` | Bir programın sorduğunu yazar, parola gibi | [part-1](part-1.md#ansekaideployteststubanswerspy--klavyedeki-biri) |
| `watch/worker.js` | Sunucuları dışarıdan izleyen Cloudflare Worker | [part-1](part-1.md#ansekaideploywatchworkerjs--her-sunucuyu-dışarıdan-izleyen-cloudflare-worker) |
| `watch/worker.test.mjs` | Worker testleri (`node --test`) | [part-1](part-1.md#ansekaideploywatchworkertestmjs--izleyicinin-testleri-node---test) |
| Sabitler, portlar, sınırlar | Bütün sayıların tek tablosu | [part-1](part-1.md#ayarlar-sabitler-ve-sınırlar) |
| Tuzaklar | Bozulmaması gereken kurallar | [part-1](part-1.md#isıran-şeyler-things-that-bite) |
| Tarifler | Seçenek, unit, manifest alanı ekleme... | [part-1](part-1.md#nasıl-değiştirilir) |

`part-1.md` içinde ayrı başlıkları yoktur, sadece bir betik okuduğu yerde anılırlar: `Caddyfile.template`, `Caddyfile.docs.template`, `ansekai.env.template`, `errors/502.html`, `guard/guard.nft.template`, `guard/sysctl.conf` ve `systemd/` içindeki unit'ler. Unit'leri mimari dosyası anlatır: [ARCHITECTURE.tr.md](../../../deploy/ARCHITECTURE.tr.md).

## Temel kavramlar

- **`install.sh` kipleri**: `source` sunucuda derler, `release` (main paket derler ve kurar), `package` (imzalı sürümü kurar), `build` (konteynerin içinde sadece derler).
- **Hatırlanan seçenekler**: `install.sh` seçenekleri `/etc/ansekai/install.conf` içine kaydeder. Seçeneksiz çalıştırmak güncellemedir.
- **Güven zinciri**: `root.pub` anahtar listesini doğrular, listedeki bir anahtar manifest'i doğrular, manifest'teki sha256 paketi doğrular.
- **Sequence sadece artar**: geri alma, daha yüksek sequence'lı yeni bir manifest'tir (`release.sh announce`).
- **Drain**: kurulumdan önce sunucu yeni room almaz ve bekler (varsayılan en çok 24 saat, `--now` beklemeyi atlar).
- **Root, sunucunun yazdığına güvenmez**: `/var/lib/ansekai/*` ve veritabanı `ansekai` kullanıcısınındır; bu yüzden root kodu dosyayı `O_NOFOLLOW` ve `O_NONBLOCK` ile açar, `.part` dosyası yazıp yeniden adlandırır ve veritabanından gelen bir değeri bir programa vermeden önce denetler.
- **Kurulum kodu**: yeni bir sunucu `ANSEKAI_SETUP_TOKEN` üretir, `install.sh` onu sonunda gösterir ve kurulum sayfası onu ister.
- **Deneme**: yerine konan bir sürüm ancak sunucu ve panel onun üstünde on saniye cevap verince sayılır (`confirm`). O zamana kadar `trying` dosyası oradadır; kurulumu ne durdurursa durdursun önceki sürüm geri gelir ya da kontrolü bir sonraki başlangıç bitirir.
- **Onaylı**: açılan bir node yalnızca canary'nin yeterince uzun çalıştırdığı bir sürümü alır; main bir sürümü ancak kendisinde cevap verdikten sonra dağıtır.
- **Sağlık**: herhangi bir HTTP cevabı "yaşıyor" sayılır, sadece "bağlantı yok" ölüdür.
- **Oyunlar için adresler**: mailler sahibin bir Amazon hesabından gider; anahtarı yalnızca tek bir domain'den gönderebilir ve tek bir kuyruğu okuyabilir. O yalnızca main'dedir. Admin tarafının Mail sayfasındaki bir kontrol iyi geçmeden hiçbir şey gitmez.
- **Kilitli kopyalar**: her gece bir sunucu veritabanını ve ayarlarını yalnızca sahibinde olan bir anahtar için kilitler, imzalar ve iki başka sunucu onu alır. Saklayabilirler, açamazlar. Eskiler yaşlarıyla gider, başka hiçbir şeyle değil; yenisi gelmeyince dışarıdaki bir adres çalar.

## Yeni biri için okuma sırası

1. [part-1](part-1.md#bu-bölüm-nedir) içindeki "Bu bölüm nedir" ve "Baştan sona nasıl çalışır".
2. Modülün kendi [README](../../../deploy/README.md) dosyası (insan nasıl kullanır).
3. `push.sh`, sonra `install.sh`.
4. `release-keys.sh`, sonra `release.sh` (`verify`, `apply`, `drain`, `build` ile başla).
5. `ship.sh` ve üç küçük zamanlayıcı.
6. [Isıran şeyler](part-1.md#isıran-şeyler-things-that-bite).
7. Akışlar, durum, hata ve güvenlik için [ARCHITECTURE.tr.md](../../../deploy/ARCHITECTURE.tr.md).
8. En son `test/run.sh`: neyin vaat edildiğini gösterir.
9. `ses.sh` tek başına durur. Oyunlar için adres kurarken oku.
