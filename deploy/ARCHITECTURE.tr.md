# deploy — mimari

Bu dosya `Ansekai/deploy` modülünün nasıl kurulduğunu anlatır: parçalar, nasıl konuştukları, durumun nerede durduğu, nasıl bozulup toparlandığı ve nasıl değiştirileceği. Fonksiyon düzeyindeki ayrıntı [part-1](../guide/tr/deploy/part-1.md) içindedir. Modül dizini [README](../guide/tr/deploy/README.md). Bir insanın nasıl çalıştıracağı [README.md](README.md) içinde.

Kelimeler: **Ansekai** oyun backend'idir (C++ sunucusu, Next.js sitesi ve panel). **Tsunagi** altındaki io_uring ağ motoru, **Kura** nesne deposu, **Docs** dokümantasyon sitesidir. **main** bir ağın ilk sunucusudur (sürümleri derler ve imzalar), **node** diğer her sunucudur. **room** çalışan bir oyun oturumudur. **manifest**, bir sürüm paketini adlandıran imzalı JSON'dur.

## 1. Parçalar

| Parça | Dosyalar | Nerede çalışır | İşi |
| --- | --- | --- | --- |
| Kurucu | `push.sh`, `install.sh`, `uninstall.sh` | sahibin bilgisayarı (push), sunucu (diğerleri) | Sistemi sunucuya koyar, kaldırır |
| Sürüm aracı | `release.sh` | main ve node'lar | Derler, imzalar, doğrular, uygular, drain eder, geri alır, çeker |
| Anahtar aracı | `release-keys.sh` | sadece sahibin bilgisayarı | Kök anahtar, imzalı release anahtarı listesi |
| Kağıt aracı | `paper.sh` | sadece sahibin bilgisayarı | Kopyadan geri gelen bir main'in kök anahtarla imzalı kağıdı ([office](../backend/src/office/ARCHITECTURE.tr.md)) |
| Kopya aracı | `restore.sh`, `age.sha256` | sadece sahibin bilgisayarı | İki yedek anahtarı, kimin kopyasını kim saklar, bir kopyayı açıp sağlam olduğunu göstermek, bir sunucuyu kopyasından geri getirmek, çalışan birini taşımak |
| Sunucudaki yarısı | `scripts/restore-here.sh` | yeni bir makine, ve taşınan bir sunucunun eski makinesi | `restore.sh` onu oraya getirir ve yalnızca o çağırır: boş bir makineyi doldurur, bir sunucuyu makinesinden alır |
| Dağıtım | `ship.sh` | main | Sürümü diğer sunuculara iter |
| Zamanlayıcılar | `scripts/backup.sh`, `copies.py`, `firewall.sh`, `os-check.sh`, `sync-certs.sh` | her sunucu | Kilitli kopyasıyla yedek, başka sunucuların kopyaları, üye portları, güncelleme sayacı, sertifika kopyası |
| Migration'lar | `scripts/migrate.sh` | her sunucu | Bir sürüme geçilmeden önce veritabanı |
| Unit'ler | `systemd/*` | her sunucu | Servisler, zamanlayıcılar, path |
| Şablonlar | `Caddyfile.template`, `Caddyfile.docs.template`, `ansekai.env.template`, `errors/502.html`, `guard/guard.nft.template`, `guard/sysctl.conf` | `install.sh` doldurur | Ayar dosyaları |
| Test | `test/run.sh`, `test/way-back.sh`, `test/stub/*` | docker olan geliştirici makinesi | Uçtan uca test |
| İzleyici | `watch/worker.js`, `worker.test.mjs`, `wrangler.toml` | Cloudflare | Sunucu düşünce uyarır |
| Oyunların mailleri | `ses.sh` | AWS CloudShell, bir kez | Oyun adreslerinin Amazon SES'te istediği her şeyi ve main için başka hiçbir şey yapamayan bir anahtar oluşturur |

Unit'ler (hepsini `install.sh` `/etc/systemd/system` içine kopyalar):

| Unit | Ne yapar |
| --- | --- |
| `ansekai-backend.service` | Sunucu, kullanıcı `ansekai`, `Restart=always`, ama 78'den sonra değil (artık başka bir makinede yaşıyor), `WatchdogSec=60`, `LimitNOFILE=1048576`, `ProtectSystem=strict`, sadece `/var/lib/ansekai` içine yazar. `ansekai.env` ve (isteğe bağlı) `tls.env` yükler. |
| `ansekai-panel.service`, `ansekai-docs.service` | `ansekai-web` ve `ansekai-docs` kullanıcılarıyla Next.js siteleri; `InaccessiblePaths` `/etc/ansekai`, `/var/lib/ansekai`, `/var/lib/ansekai-release` yollarını gizler. |
| `ansekai-guard.service` | `/etc/ansekai/guard.nft` dosyasını (tablo `inet ansekai_guard`) ağdan ve sunucudan önce yükler; durunca tabloyu siler. |
| `ansekai-release-check.service` | backend/panel/docs'tan önce `ansekai-release update --boot` çalıştırır: önceki zamandan kalanı temizler ve aşağıdaki iki unit'ten birini başlatır, hiçbir şeyi yerine koymaz. Backend'in `PartOf` parçasıdır; hata yok sayılır (`-`), 2 dk zaman aşımı. |
| `ansekai-release-confirm.service` | backend/panel/docs'tan sonra `ansekai-release confirm --started`: bir başlangıcın kontrol edilmemiş bulduğu sürümün sağlık kontrolü, ardından aşağıdaki unit'in bakışı. Onu `ansekai-release-check` başlatır, bir de makinede diski ya da veritabanı eksik olduğu için biten bir kontrol (`later`); o zaman her dakika yeniden dener. |
| `ansekai-release-take.path` / `.service` | Path unit `/var/lib/ansekai/update/take.json` dosyasını bekler; servis `ansekai-release take` çalıştırır, zaman aşımı yok. Servisi `ansekai-release-check` de başlatır: `take.json` yokken main'in onayladığı sürüme bakar. |
| `ansekai-certs.timer` / `.service` | `ansekai-sync-certs`: açılıştan 5 dk sonra, sonra saatlik; bir çalışma en geç 2 dk sonra biter. |
| `ansekai-backup.timer` / `.service` | `ansekai-backup`: 04:00 artı en çok 30 dk, her gece aynı (`FixedRandomDelay=true`), `Persistent=true`. |
| `ansekai-copies.timer` / `.service` | `ansekai-copies`: açılıştan 10 dk sonra, sonra saatte bir artı en çok 5 dk. Yetkileri (capability) olmayan root; yalnızca `/var/backups` (bu sunucunun kendi yedekleri değil) ve `/var/lib/ansekai-release` içine yazar. |
| `ansekai-firewall.timer` / `.service` | `ansekai-firewall`: açılıştan 1 dk sonra, sonra her dakika; bir çalışma en geç 1 dk sonra biter. |
| `ansekai-os-check.timer` / `.service` | `ansekai-os-check`: açılıştan 10 dk sonra, sonra 6 saatte bir; bir çalışma en geç 10 dk sonra biter. |

`/etc/ansekai/restoring` ya da `/etc/ansekai/moved` dururken sunucunun, sayfaların ve sürümlerin unit'leri başlamaz, 3.8'e bak.

Caddy unit'i bu klasörden değil, Caddy paketinden gelir.

## 2. Parçalar nasıl konuşur

```
 sahibin bilgisayarı
   release-keys.sh  --(root.pub scp ile, anahtar listesi + .sig)-->  main /etc/ansekai
   push.sh --rsync + ssh--> sunucu: install.sh (source kipi)

 main
   install.sh --release
      release.sh build  --podman--> konteyner (debian:13): install.sh --build-only
      release.sh sign_manifest  -> /opt/ansekai/releases/{ansekai-<t>.tar.gz, release-N.json(.sig), built.json}
      release.sh drain / apply / confirm (-> latest.json, or back)
   ship.sh --scp+ssh--> node: release.sh verify (main'in kopyası) -> systemd-run release.sh install

 node (kendi kendine)
   ansekai-release-take, path unit'iyle (main ister) ya da ansekai-release-check ile (bir başlangıçtan sonra)
      release.sh update -> find_release -> önce main'e, sonra en çok 8 üyeye sorar
                              GET <url>/api/network/release?want=approved|latest   (başlık X-Ansekai-Network-Key)
                              GET <url>/api/network/release/package?name=...
      -> verify -> drain -> install_release -> install.sh --package -> confirm

 AWS CloudShell, AWS hesabının bir admin'i
   ses.sh --aws--> SES (domain, configuration set), SNS topic, SQS kuyruğu, anahtarıyla bir IAM kullanıcısı
          --altı satır, elle--> main /etc/ansekai/ansekai.env

 main'in sunucusu (C++)  --HTTPS, imzalı-->  SES (mailler), SQS (onlara ne olduğu)

 sunucu (C++)  <--/var/lib/ansekai/update içindeki dosyalar-->  release.sh
   request.json (root yazar: drain son tarihi)   status.json (sunucu yazar: rooms, at, deadline)
   take.json (sunucu yazar: bir sürüm al)        take-state.json (root yazar: ilerleme)
```

Docs, sayfalarını Caddy'nin `127.0.0.1:3002` üzerindeki bir kapısından okur: kapı sadece `GET /api/docs` ve `/api/docs/page` isteklerini geçirir ve frontend sırrını ekler; böylece docs, sırrı tutmadan ziyaretçisinin kim olduğunu söyler.

Sunucu ile betikler sadece dosyalar ve iki HTTP yolu üzerinden konuşur. Sunucu `ansekai` kullanıcısıdır, betikler root'tur; bu yüzden sunucunun dokunabildiği her dosya root kodu için güvenilmezdir (6. bölüme bak).

## 3. Ana veri akışları

### 3.1 İlk kurulum (source kipi)

```
push.sh -> rsync (hariç tutmalarla) -> /opt/ansekai/src
install.sh: seçenekler -> kontroller (root, portlar, OS, kernel 6.0+, OpenSSL 3.5+)
  -> apt, Caddy, clang -> build_library x3 (nghttp3, ngtcp2, cassandra) -> kendi sürümünün klasöründe Node.js
  -> kullanıcılar, klasörler, PostgreSQL rolü + veritabanı -> ansekai.env (kurulum kodu), panel.env, docs.env
  -> build_code (sunucu, panel, docs) -> unit'ler, guard, zamanlayıcılar
  -> Caddyfile -> ufw -> sync-certs (36 x 5 sn) -> servisleri yeniden başlat -> kurulum yapılana kadar kurulum kodunu yazdır
```

### 3.2 Main'de sürüm

```
install.sh --release
  apt (önce kesintinin bıraktığı), çalışanın yanında Node.js
  release.sh build   (konteyner derler; paketle; sign_manifest: sequence = last_sequence + 1; built.json)
  kilit, verify, ansekai-release ve unit'leri (bundan sonraki bir kesinti, ne yapacağını bilen bir başlangıçla karşılaşır); bir paket onları apt'tan önce getirir
  release.sh drain   (request.json -> status.json rooms=0 olana kadar bekle)
  kurulum kilidi, veritabanı rolü
  release.sh apply <manifest> no   (verify -> aç -> migrate.sh -> from, trying, previous -> node ve current symlink'lerini değiştir)
  release.sh system changes -> ayarlar, sürüm aracı, unit'ler, betikler, Caddy, firewall -> release.sh system done
  yeniden başlatma -> release.sh confirm
     sağlıklı: klasörüne answered yazılır, trying gider, latest.json sürüme götürür: dağıtım başlar
     değil:    klasörüne failed yazılır, go_back (previous, yoksa cevap vermiş daha eski biri, her biri denemede; went-back), node'lar onu hiç görmez
               knows_its_number: kopyadan geri gelmiş ya da yerini başka bir makinenin aldığı bir main, 220_office.sql'den önceki hiçbir sürüme geçmez
               not_elsewhere: sunucu 78 ile bitmiştir, artık başka bir makinede çalışıyordur: hiçbir şey geri dönmez
               hand_back: 216_usage_told.sql'den önceki bir sürüm, main'in kullanımını adsız satırda alır, bu sırada sunucu durur
  arada durursa: abandon (trap), ya da bir sonraki başlangıç confirm eder ve bütün olmayanı yeniden kurar
```

### 3.3 `ship.sh` ile dağıtım (itme)

```
canary sunucu -> tamam mı? -> N'lik dalgalar (varsayılan 5, paralel) -> sonraki dalga sadece hepsi tamamsa
sunucu başına: 7 dosya scp -> uzak betik: MAIN'in release.sh'i ile verify
            -> sadece deploy/ klasörünü aç -> systemd-run ansekai-ship: release.sh install ...
            -> ship.exit dosyasını 15 sn'de bir izle
```

### 3.4 Node'un çekmesi

`find_release` ağ id'sini, gizli anahtarı ve rolü `site_settings` tablosundan okur (`network` ile, sunucunun kendi veritabanı rolüyle); sunucunun kilitlediği bir sır (`enc1:`) `unlock` ile `$ETC/secret.key` ve install.sh'ın her sunucuya kurduğu `python3-cryptography` kullanılarak açılır. Sadece rolü `node` olan devam eder. Önce main'e sorar, sonra `last_seen` sırasıyla en çok 8 üyeye. Adres olmayan bir ad (`url_of`) ve imzaları tutmayan bir cevap (`holds`) sayılmaz; kalanların en yüksek sequence'ı geçerlidir. Bir başlangıç `approved` sürümü ister: main, canary'nin yeterince uzun çalıştırdığını verir ya da 404 der ve o zaman başka kimseye sorulmaz; üyeler kendilerininkini ancak ağın çoğu onu çalıştırıyorsa verir. Main'in ya da bir admin'in istediği kurulum `latest` olanı alır. 1.18'e kadarki bir `ansekai-release` ne istediğini söylemez ve başlangıçta bir sürümün yalnızca dosyalarını alır: main ona ancak rollout'unun bir node'undan istedikten sonraki beş dakikada sürüm verir, üyeler hiç vermez. Daha yeni anahtar listesi varsa önce onu alır, paket yoksa indirir, bir üye manifestin adını verdiği paketten başka bir şey verirse sıradakine sorar, sonra `verify`.

### 3.5 İzleme

Cloudflare cron her dakika -> `watch()` -> her sunucuya `check` (3 deneme, 20 sn arayla) -> KV `state` ile karşılaştır -> Telegram, Discord, e-posta için `send` -> KV'ye sadece değiştiyse yaz.

### 3.6 Oyunlar için adresler (`ses.sh`)

```
bash ses.sh <domain> [bölge] [--new-key]
  SES'te domain, gönderen domain'i olarak mail.<domain> -> ikisi de SUCCESS diyene kadar yazdırılan DNS kayıtları
  configuration set (gönderim açık, Amazon'un suppression listesi kapalı)
  topic -> kuyruk; set, topic'e BOUNCE, COMPLAINT ve REJECT haberlerini verir
  bu domain ve bölge için policy'siyle bir kullanıcı -> hiç yoksa ya da --new-key ile bir anahtar
  -> Amazon'un günde ve saniyede kaç mail aldığı -> main için altı ANSEKAI_SES_ satırı
```

Her adım önce bakar ve yalnızca eksik olanı yapar, bu yüzden betik istendiği an yeniden çalıştırılabilir. Domain dışında yaptığı her şeyin adı `ansekai-games` ile başlar. Bu set için Amazon'un suppression listesi kapalıdır, çünkü sunucu geri dönen posta kutularının listesini kendisi tutar: öteki liste bir oyuncunun kodunu yutardı ve bundan kimsenin haberi olmazdı. Sunucunun bu adreslerle ne yaptığı [game_mail mimarisindedir](../backend/src/game_mail/ARCHITECTURE.tr.md).

### 3.7 Kilitli bir kopya sunucudan çıkar

```
sahibin bilgisayarı: restore.sh keys --ssh--> listedeki her sunucu ve yeniler: ansekai-copies who, sonra ansekai-copies set
                                               backup.pub (kilitleyen), copy-takes (kimin kopyaları, imza anahtarları, çalan adresler)
her gece, ansekai-backup (root)
  pg_dump -> /var/backups/ansekai/ansekai-<tarih>.dump     office.log_* satırları olmadan, değişiklik kaydı sunucusunda kalır
  backup.pub varsa: ansekai-copies pack: GET 127.0.0.1/objects, /objects/bytes (root'un yalnızca bu çalışma için yaptığı bir token ile)
     -> yeni olanlar /var/backups/ansekai-out/packs/<sha256> içine, hangi dosyanın nerede olduğu /var/backups/ansekai/files.index.gz içine
  copy.json, döküm, etc/ (ayarlar), certificates.tar ve files.index.gz içeren tar -> age, backup.pub içindeki her anahtar için
     -> /var/backups/ansekai-out/<numara>.age, <numara>.files (paketleri), <numara>.json (sunucu, numara, boyut, sha256, .files'ın hash'i), <numara>.json.sig (Ed25519, backup-sign.key)
her saat, kopya saklayan sunucuda ansekai-copies (root), copy-takes içindeki her satır için
  GET <sunucu>/api/network/copies          etiketler ve imzaları                 (X-Ansekai-Network-Key başlığı)
  imza -> ad, numara, boyut, anahtarlar -> yer -> GET .../copies/files?number=... , .../copies/file?number=... -> boyut ve sha256 -> adını alır
  burada henüz olmayan paketler            GET .../copies/pack?name=<sha256>
  eskiler yaşlarıyla gider -> uyarılar için copies.json -> çalan adres
sahibin bilgisayarı: restore.sh list, restore.sh try --ssh--> ansekai-copies list, give, give-files, give-packs -> age -d -> ağsız PostgreSQL
```

**Oyuncuların dosyaları** hiç değişmez, bu yüzden her biri bir kez kilitlenir ve yerinde kalır. Bir paket, arka arkaya duran en çok 32 MB dosyadır; bir dosyanın her parçası kendi AES anahtarıyla kilitlenir ve bir dosya bir pakette başlayıp sonrakinde bitebilir. İndeks her parçanın nerede durduğunu söyler ve anahtarını taşır; indeks yalnızca root'un klasöründe ve kilitli kopyanın içindedir. Yani bir paket tek başına gürültüdür: saklayan ne adları, ne boyutları, ne de kaç dosya olduğunu öğrenir, gecenin son paketi de tam bir megabayta doldurulur. Silinen bir dosya sonraki indekste yoktur. Baytları bir süre daha bir pakette kalabilir, ama anahtarı onu taşıyan son kopyayla gider, en geç 4 hafta sonra. Yarısından çoğu boşalmış bir paket, yeni dosyalarla birlikte dağıtılır ve parçaları yolda başka anahtar alır: iki pakette aynı dosyanın durduğunu kimse göremez. Bu yüzden her gece son paket yeniden yola çıkar, en çok 16 MB, bir de yeni olanlar. `GET /objects` listesi her dosyanın kimin olduğunu söyler. Kopyalarının saklandığı dört haftada bir hesap, elinde olanı ve yerin onda birini içeri alır (`may_write`, `files.accounts.json` içinde tutulur); paketleri saklayan sunucu da sığanları alır: her gün her şeyi yeniden yazan biri başkasının yerini dolduramaz.

Depoda tek bir programa yer vardır, o da sunucudur. Bu yüzden root baytları sunucudan ister (`backend/src/storage/objects.cpp`) ve depoyu kendisi açmaz. `ansekai --objects` onları sunucu olmadan verir, taşınmak için durdurulmuş bir sunucunun son kopyası için. Klasördeki bir kilit ikinci bir programı dışarıda tutar.

Bir kopyanın numarası yapıldığı saniyedir. Yalnızca artar ve saklayanın saatinden ileride olan alınmaz. Kopyanın yaşı bununla sayılır; bu yüzden kopya gönderen hiç kimse eski bir kopyayı gününden ya da haftasından çıkaramaz.

Bundan önceki bir sürümde çalışan sunucuda `ansekai-copies` yoktur: `restore.sh keys` bunu söyler ve hiçbir şeyi değiştirmez. Öyle bir sürüme geri dönen sunucu 404 cevabı verir ve alarm çalar, kopyaları oldukları yerde kalır. Oyuncuların dosyalarını vermeyen bir sürüme dönen sunucu (`224_life.sql` yoksa) kopyalarını onlardan hiç söz etmeden yapar: kimsenin alamadığı bir liste, kopyanın tamamının alınmasını engellerdi.

### 3.8 Bir sunucu geri gelir ya da taşınır

```
restore.sh main|node                                        restore.sh move
  kopyalar, imzaları                                          çalışan sunucunun bir kopyası
  makine boş ve uygun mu, eskisi kapalı mı                    makineye aynı bakışlar
  kopyayı bellekte aç: ayarlar bilinen adlardan yeniden       aynısı, veritabanı olmadan
  çalışan bir sunucunun en yeni sürümü, root.pub ile kontrol, paketi bu bilgisayar üzerinden. Taşımada: eski makinenin çalıştırdığı sürüm
  ve bütün sunuculardan en yeni sürüm anahtarı listesi
  main: paper.sh numarayı kök anahtarla imzalar
      --ssh--> restore-here.sh begin, package, packs          (sunucu çalışmaya devam eder)
               work install                                   work install
                                                            eski makine: work leave = drain, /etc/ansekai/moved, durdur,
                                                               ansekai --objects + ansekai-backup, son bir kopya
                                                            son kopya --> begin, packs
               work finish: ayarlar, veritabanı boş olanın yanına ve sonra yerine, dosyalar (ansekai-copies unpack | ansekai --put-objects),
                            ansekai --after-restore, life, /etc/ansekai/restoring gider, başlat, sağlık
  DNS, sertifika, node --sign-out: main'in bir kodu (join), diğerleri onu duyuyor mu, kimin kopyalarını sakladığı, ilk kopyası
```

- **`/etc/ansekai/restoring`** (`root`, yalnızca `restore.json` ve kâğıt için `ansekai` grubuna açık) ilk bayttan her şey yerine oturana kadar durur. İçindeki `restore.json` çalışmayı adlandırır (`id`); bu yüzden başka bir çalışmanın adımı ya da yanlış makinedeki bir adım hiçbir şeyi değiştirmez. O dururken `install.sh` kurar ama hiçbir şeyi başlatmaz, hiçbir unit başlamaz, `ansekai-backup` kopya yapmaz ve programın kendisi 78 ile biter.
- **`/etc/ansekai/moved`** aynısını bir sunucunun ayrıldığı makinede yapar. Sunucu durdurulmadan önce gelir ve yalnızca `restore-here.sh stay` ile gider; yani bir yeniden başlatmanın eskisini yenisinin yanında ayağa kaldırabileceği bir an yoktur. `leave` bitiremediğini geri alır (`came_to_nothing`): sunucu yeniden çalışır ve hiçbir şey taşınmamıştır. Kimse bakmazken o noktayı geçmez (`watched`, `PATIENCE`): son kopyayı yalnızca sahibin bilgisayarı karşıya götürebilir, o uyurken sunucu kimse için değil, boşuna dururdu. `halt`, odaları bekleyen bir `leave`'i bitirir; geri alınan bir taşımanın hiçbir şeyi sonradan olmaz.
- **Her adım her yerde kesilebilir.** `begin` klasörü bütün olarak değiştirir, paket ve her dosya paketi ancak hash'i tutunca sayılır, veritabanı adını en son alır, `--put-objects` orada olanı geçer, `restored.json` da geriye yalnızca başlatmanın kaldığını söyler. İş `ansekai-moving` unit'i olarak çalışır, kopan bir SSH onu durdurmaz.
- **Daha sonraki bir ömür.** Bir sunucu bir makineye her gelişinde `site_settings.life` o saniyeyi alır. Sunucu başlarken ve dakikada bir kendi adına kimin orada olduğunu sorar (`backend/src/network/life.cpp`): iki makinede de olan anahtarla imzalanmış daha sonraki bir ömür onu durdurur. Bu, sunucu geri getirilirken kimsenin ulaşamadığı eski makine içindir.

## 4. Durum ve nerede durduğu

| Durum | Nerede | Sahibi / izin | Kim yazar |
| --- | --- | --- | --- |
| Kurulum seçenekleri | `/etc/ansekai/install.conf` | root | `install.sh` (hatırlanmayanlar: `take_ports`, `now`, `update_caddy`, `mode`, `manifest`) |
| Sunucu ayarları, sırlar | `/etc/ansekai/ansekai.env` | `root:ansekai` 640 | `install.sh` şablondan; `set_env` sadece kendi anahtarlarını düzenler. `ANSEKAI_SETUP_TOKEN`, kurulumunu bekleyen bir sunucu için bir kez üretilir |
| Sır anahtarı | `/etc/ansekai/secret.key` | `root:ansekai` 640 | `install.sh` (`openssl rand -hex 32`, var olan kalır); `site::secrets::configure` okur; düz bir veritabanı yedeğinin yanında tutma, anahtarıyla birlikte sızan bir yedek ikisini de verir; kilitli kopyada birlikte dururlar |
| Panel/docs ayarları | `/etc/ansekai/panel.env`, `docs.env` | `root:root` 600 | `install.sh`, her çalışmada |
| Sertifika | `/etc/ansekai/tls/{cert,key}.pem`, `tls.env` | `root:ansekai` 640 | `sync-certs.sh` |
| Kök açık anahtar, anahtar listesi | `/etc/ansekai/root.pub`, `release-keys-<n>.json(.sig)`, `release-keys.json(.sig)` ona götürür | root | elle, `release.sh keys` |
| Release anahtar çifti, sequence | `/etc/ansekai/release.key`, `release.pub`, `release.sequence` | root (sadece main) | `release_key`, `sign_manifest` |
| Görülen en yüksek sequence'lar | `/var/lib/ansekai-release/{release,keys,previous,moved}` + kopyalanan manifest'ler | root | `confirm` (`release`), `apply`, `own_state` |
| Denemedeki sürüm, ondan önce yerinde olan, bir geri dönüşün başladığı sürüm, bu sunucunun geri döndüğü sürüm, bir başlangıçtan sonra süren alım, bir başlangıcın tamamladığı sürüm | `/var/lib/ansekai-release/{trying,from,accused,went-back,resumed,finished}` | root | `apply`, `go_back`, `start_update`, `unfinished` |
| Bir sürümün bu sunucudaki kontrolü geçip geçmediği | sürümün klasöründe `answered` ya da `failed` | root | `mark`, `unmark`; `previous` cevap vermiş birini, işaretlerden önceki bir sunucuda da çalışmış ve birinin durdurduğu bir sürümü adlandırır |
| Node'lara gitmeyecek bir paket | yanında sebebiyle `ansekai-<version>.unproven` | root | `build`, `unmark`; `mark` onu kaldırır, paket giderken de `prune` |
| apt kullanıyor olabilecek kurulumlar | `/var/lib/ansekai-release/packages/<süreç numarası>` | root | `install.sh`; bir kesintiden sonra `finish_packages` onu kaldırır ve paketleri bir kez bitirir |
| Buradaki unit'ler, betikler ve ayarlar kimin | `/var/lib/ansekai-release/system`: sıra ve ad, değişirken `none` | root 644 | `release.sh system` üzerinden `install.sh`; sunucu main'e söyler (`files`, `unfinished` ya da `whole`) |
| Kurulumların günlükleri | elle `/var/lib/ansekai-release/{install,update,rollback,...}.log`, `take.log`, `start.log`, `ship.log` | root | `on_its_own`, `take`, `ship.sh` |
| Son yedeğin nasıl bittiği | `/var/lib/ansekai-release/backup.json` | root 644 | `backup.sh`; sunucu uyarıları için okur. `copy`, kilitli kopyanın neden olmadığını söyler |
| Yedek anahtarları | açık yarıları her sunucuda `/etc/ansekai/backup.pub`; kopyaları açan yarıları sahibin bilgisayarında ve ikinci bir yerde, her biri parolayla kilitli | root 644 | `ansekai-copies set` üzerinden `restore.sh keys` |
| Bir sunucunun kopyalarını imzaladığı anahtar | `/etc/ansekai/backup-sign.key` 600, `backup-sign.pub` | root | `install.sh`, var olan kalır |
| Bu sunucunun kimin kopyalarını sakladığı | `/etc/ansekai/copy-takes`: her sunucu için imza anahtarı ve çalan adresle bir satır, ve `limit <MB>` | root 600 | `ansekai-copies set` üzerinden `restore.sh keys`; sınır elle |
| Bu sunucunun kilitli kopyaları | `/var/backups/ansekai-out`, son üçü, ve andıkları oyuncu dosyalarıyla `packs` | `root:ansekai` 750 | `backup.sh`, `copies.py`; sunucu onları verir |
| Hangi oyuncu dosyasının hangi pakette olduğu, anahtarlarıyla | `/var/backups/ansekai/files.index.gz` | root 600 | `copies.py`; kaybolur ya da bozulursa her dosya yeniden kilitlenir |
| Depodaki dosyalar için token | `/run/ansekai-copy.token` | `root:ansekai` 640 | `copies.py`, bir çalışmanın dakikaları boyunca |
| Doldurulan ya da bir sunucunun ayrıldığı makine | `/etc/ansekai/restoring`, `/etc/ansekai/moved` | root | `restore-here.sh`; ne kadar ilerlediğini `/var/lib/ansekai-release/{restore.log,restore.exit,restored.json,leaving.json,stopped}` söyler |
| Başka sunucuların kilitli kopyaları | `/var/backups/ansekai-copies/<sunucu>`, yanında `state` (dışarıya en son hangisi söylendi). `<numara>.extra` sınırın üstünde olanı işaretler, `packs` hepsinin oyuncu dosyalarını tutar | root 700 | `copies.py` |
| O kopyaların durumu | `/var/lib/ansekai-release/copies.json` | root 644 | `copies.py`; sunucu uyarıları için okur |
| age | `/opt/ansekai/age/age` | root | `install.sh` içinde `get_age`, sürüm ve toplamlar `age.sha256` içinde |
| Sahibin bilgisayarında | `~/.ansekai/backup`: `backup.key.age`, `backup.pub`, `servers` (adres, ad, imza anahtarı, rol ve önceki anahtarlar, her biri bırakıldığı saniyeyle; artık sorulmayan bir sunucunun rolü `gone` olur), `alarms`, `copies/`, `opened` (`try`'ın saydıkları), `releases/` (yeni bir makine için paketler), `moves/` (yoldaki bir sunucu) | sahibi, 700 | `restore.sh` |
| Sürüm klasörleri | `/opt/ansekai/releases/<version>`, `current` symlink, `src` ve `deps` symlink'leri | root | `apply`, `switch`; her birinin `version` ve `manifest.json` dosyası vardır, sunucu ne çalıştırdığını onlardan okur. Çalışan, önceki, `latest.json`'ınki ve cevap vermiş bir tane daha kalır |
| Node.js | `/opt/ansekai/nodes/v<version>`, `node` symlink | root | `install.sh` içinde `get_node`, her geçişte `turn_node`. Bir sürüm kendi `install.sh`'inde sürümünü adlandırır; tutulan hiçbir sürümün adlandırmadığı gider |
| Derleme önbelleği | `/opt/ansekai/build` | root | `release.sh build` |
| Drain dosyaları | `/var/lib/ansekai/update/*.json` | sunucu kullanıcısı | 2. bölüme bak |
| Veritabanı | PostgreSQL `ansekai` | rol `ansekai` | sunucu; dökümler `/var/backups/ansekai` içinde, `root:root` 700 (içlerindeki sırlar kilitlidir; `secret.key` bir dökümde yoktur) |
| Sayfaların önbelleği | Bir sürümde panelin ve docs'un `.next` klasörü | `ansekai-web`, `ansekai-docs` | sayfalar; her geçişte `own_pages`. Bir sürümdeki başka her şey root'undur |
| Güncelleme sayacı | `/var/lib/ansekai/os-updates.json` | 0644 | `os-check.sh` |
| Üyeler | `/var/lib/ansekai/members` | sunucu yazar | `firewall.sh` okur |
| Dondurma bayrağı | `/etc/ansekai/hold-release` | root | elle; o varken `ship.sh` ve `install.sh`, hiçbir şey değişmeden hata verir |
| Oyunlar için adresler | AWS hesabında: SES'teki domain ile `ansekai-games` adlı configuration set, topic, kuyruk ve kullanıcı. Kullanıcının anahtarı main'in `ansekai.env` dosyasındadır | AWS hesabı | `ses.sh`; satırları `ansekai.env` içine elle konur |
| İzleyici durumu | Cloudflare KV anahtarı `state` | | `worker.js` |

Betiklerin belleğinde durum yoktur; her çalışma durumunu yeniden dosyalardan okur. Tek bellek yapısı `ship.sh` içindeki global `failed` dizisidir.

## 5. Thread'ler, kilitler, eşzamanlılık

- Betiklerde thread yok. Eşzamanlılık şu: `ship.sh` bir dalgadaki her sunucu için bir arka plan işi başlatır ve her birini bekler; `run_wave` hepsini bekler.
- Kilitler, yalnızca root'un ulaştığı `/var/lib/ansekai-release/locks` klasöründeki (700) dosyalardır: bir kilit dosyasını açabilen onun kilidini de tutabilir, onu root'tan açık alan bir program da. Başka bir kullanıcıyla çalışan her şey onlarsız başlatılır (`8>&-`, `9>&-`).
- `install`: geçişten sağlık kontrolüne kadar tek kurulum. Başka bir kurulum onu bekler; sunucunun bir başlangıcı beklemez, sürümü ona bırakır. Room'ları beklemek kilitten öncedir, böylece `--now` bekleyen bir güncellemenin önüne geçer.
- `database`: bir sürümün migration'ları ve kilitli kopyasıyla gece yedeği, sırayla. `build`: tek derleme. `copies`: `ansekai-copies`'in tek çalışması, ikincisi çıkar.
- `ansekai-ship` unit adı (uzaktaki betik zaten aktifse reddeder) ve drain isteği (daha önceki bir `request.json` korunur, son tarihi geçerlidir; bir drain sürerken kaybolan istek yeniden yazılır).
- `take`, `release.sh` dosyasını geçici bir dosyaya kopyalar ve kopyayı çalıştırır; çünkü kurulum çalışırken kurulu betiği değiştirir.
- systemd on saniyede birkaç başlangıçtan sonra yenisini reddeder. Servislerimizin ve sürüm unit'lerinin böyle bir sınırı yoktur (`StartLimitIntervalSec=0`), her yeniden başlatma da sayılanı siler, eski unit'lerde de.
- Atomik geçişler: `switch`, `current.next` dosyasını `mv -T` ile `current` üstüne yeniden adlandırır; root'un dosyaları yeni bir dosya olarak yazılır, diske işlenir ve yeniden adlandırılır (`record`, `place`, `install.sh`'nin `put`'u); bir sürüm adını almadan önce diske işlenir. Bir metin ile imzası iki dosyadır: ad, numarasını taşıyan dosyaya götürür ve onun yanındaki imza geçerlidir (`lead`). Caddyfile da yeni bir dosyadır, `caddy validate` kabul edince eskisinin yerine geçer.
- Çıkışta trap: `install_release` ve `update` `trap undrain EXIT` kurar, böylece her hatada sunucu yine room alır; `install.sh`'nin `finish`'i, kimsenin kontrol etmediği bir sürümü de geri alır.
- Kaybolan bir terminal hiçbir şeyi bitirmez: `install.sh` ve bir sunucuyu değiştiren `release.sh` komutları çıktıları bir günlüğe giderek çalışır, terminali yalnızca onu gösteren bir `tee` bilir. Ctrl+C işe ve onun trap'lerine ulaşır.
- Worker dakikada bir zamanlanmış çağrı çalıştırır; tüm sunucuların kontrolleri onun içinde paralel koşar.

## 6. Güvenlik sınırları

Neye güvenilir:
- Sahibin bir kez koyduğu `/etc/ansekai/root.pub`. Başka her şey ona karşı kontrol edilir.
- Main'in kendi `release.sh` kodu (`ship.sh`, paketten hiçbir şey çalışmadan önce doğrulamak için kullanır).

Neler kontrol edilir:
- **Zincir**: kök anahtar -> anahtar listesi (imza, sequence görülenden küçük olmamalı) -> listedeki release anahtarı (iptal edilmemiş) -> manifest imzası -> paket sha256, `arch` `uname -m` ile aynı, `glibc` makineninkinden yeni değil.
- **İsimler ve sayılar**: `release_name` regex'i, `..` yok; `count` sadece 0 ile 2^53 arasında tam sayı kabul eder (değer `(( ))` içine girer); `seen` 1 ile 18 hane kabul eder; `ask`, bir üyenin cevabının JSON şeklini hiçbir şey yazılmadan önce kontrol eder.
- **Veritabanı** sunucunundur, bu yüzden root'un oradan okuduğu her şey girdidir: `network` sunucunun rolüyle sorar, en çok 30 sn ve 64 KB; `url_of` bir üye adını `https://host[:port]` yapar ya da reddeder; `curl` adresi hep `--` işaretinden sonra alır. Düz HTTP için `ansekai.env` içinde `ANSEKAI_INSECURE_NETWORK=true` gerekir.
- **Sunucunun klasörleri** (`/var/lib/ansekai/*`) `ansekai` kullanıcısı tarafından link ya da FIFO ile değiştirilebilir. Root kodu `put` ile yazar (`O_NOFOLLOW` ve `O_EXCL` ile Python, `.part` dosyaları ve rename) ve `server_file` ile okur: `O_NOFOLLOW`, `O_NONBLOCK` ve sadece düz dosya. `firewall.sh` ve `os-check.sh` aynı şekilde okur. Sunucu bir drain'in son tarihini öne alabilir ama erteleyemez, ve oraya bıraktığı hiçbir link, FIFO ya da dosya root'un işini durdurmaz: yazılamayan şey olmadan devam edilir, bir klasörün yerinde klasör olmayan şey kenara alınır. Oradaki klasörler sunucunun haklarıyla açılır, root'un orada sildiği şey bu sırada değişebilir (`clear_away`). `test/run.sh` buna arka planda bir değiştirici, linkler ve FIFO'larla saldırır.
- **Caddy'nin klasörü** `caddy` kullanıcısının yetkisiyle okunur (`sync-certs.sh`), çıkan şey bir sertifika ve bir anahtar olmalıdır.
- **Sayfaların klasörleri**, sahibi olan kullanıcının yetkileriyle okunur ve kopyalanır (`keep_docs`); kopyalama sırasında orada beliren bir link, o kullanıcının okuyamayacağı hiçbir şeye götürmez. `sysctl.conf`, başkalarının dosyalarına hard link'leri kapalı tutar.
- **Root'un çalıştırdığı her şey root'undur**: paket 0 numaralı sahiple paketlenir ve `--no-same-owner` ile açılır, bir klon root'un olarak kopyalanır, Node.js de öyle. Sunucudaki derlemeler, sayfaların içine yazdığı `.next` olmadan başlar. `ship.sh`, sadece kendi kullanıcısının ulaştığı yeni bir `mktemp -d` klasörüne kopyalar.
- **Yedekler** sadece root'un ulaştığı bir klasördedir. Bir yedek sunucunun rolüyle geri yüklenir, [README.md](README.md) içine bak.
- **Kilitli kopyalar**: birini yalnızca sahibin anahtarları açar (`age`, ML-KEM-768 ile X25519, daha zayıfı kabul edilmez; bugün alınan bir kopyayı ileride kuantum bilgisayar da açamaz). Kopya saklayan sunucu, sahibin verdiği imza anahtarlarına güvenir, bir sunucunun kendi hakkında söylediği hiçbir şeye güvenmez: `copies.py` içindeki `checked` önce imzaya, sonra ada, numaraya, kilitlendiği anahtarlara ve boyuta bakar, `fetch` tam o kadar bayt okur. Yönlendirme izlenmez, ağ anahtarı başka yere gitmez. Etiket sayılardan ve sözcüklerden oluşur, fazlasını taşıyan etiket değildir. Her sunucunun bir süresi vardır (`within`); yavaş ya da yalan söyleyen biri diğerlerini bekletmez.
- **Kopyalar yalnızca yaşlarıyla gider** (`too_old`). Sınırın üstünde eskiler kalır, yeniler iki yeri paylaşır; bir sunucunun anahtarı elinde olan çöp gönderebilir ama hiçbir şeyi dışarı itemez. Sıçrayan bir saat hiçbir kopyayı eskitmez. Başka bir sunucudan kopya silmenin ya da okumanın yolu yoktur: iki yol da sunucunun kendi yaptığını verir.
- **Sunucu programı** `ansekai-out` klasörünü okur ama yazamaz; `ansekai-copies` klasörüne de çalan adreslerin durduğu `copy-takes` dosyasına da ulaşamaz. Yani dışarıya her şey yolunda diyemez. Veritabanındaki şey bir rol ve bir addır, etikete girmeden kontrol edilir.
- **Sahibin bilgisayarı** da bir sunucuya inanmaz: `restore.sh` her etiketi bildiği anahtarlarla kontrol eder, yalnızca tanıdığı dosyaları açar (`UNPACK`) ve veritabanını yetkisiz bir kullanıcı olarak, varsa ağsız bir konteynerde geri koyar. SSH agent olmadan gider. Yeni bir anahtarla imzalayan sunucuya ancak adı yazılınca inanılır, önceki anahtar da yalnızca o andan önceki kopyaları kanıtlar. Her çağrının bir süresi ve boyutu vardır (`BOUNDED`), bir sunucunun hata çıktısına yazdığı kesilir ve temizlenir; böylece içine girilmiş bir sunucu, sahibi başka bir sunucunun kopyasından alıkoyamaz. Sorulan adresler kendi listesinden gelir, asla bir etiketten değil.
- **Bir sunucuyu geri getirmek** kopyaya da o kadar az inanır: yapıldığı yerde biri root olmuş olabilir. `install.conf` ve `ansekai.env` sahibin bilgisayarında metin olarak okunur, asla çalıştırılmaz; yalnızca bilinen adlar, alabilecekleri bir değerle, yeniden yazılan dosyalara girer (`settings_of`). Veritabanının parolası ve frontend sırrı her zaman yenidir. `certificates.tar` içinden yalnızca bu sunucunun adlarına ait düz dosyalar alınır. `root.pub` ve yedek anahtarları sahibin bilgisayarından gelir, asla kopyadan değil. Döküm sunucunun rolüyle girer, indeks ve dosyaların baytları hep yalnızca veridir: satır olmayan bir satır okumayı bitirir, hash'i başka olan dosya dışarıda kalır. Bir sürüm ancak kök anahtar kanıtlarsa sayılır, sunucunun çalıştırdığından eskiyse sayılmaz.
- **Python** her betikte `-I` ile çalışır, root'un o an bulunduğu klasörden hiçbir dosya yüklenmez.
- **Kurulum sayfası** `ANSEKAI_SETUP_TOKEN` ister: makinede bir hesap, sunucuyu kurmaya yetmez. Yeni bir sunucunun kodunun göründüğü `ship.log`, `root` 600'dür, her kurulumun günlüğü de öyle. Journal'a gidende kod yoktur.
- **Üyeler**: `firewall.sh` sadece IP kabul eder ve her birini tek biçimde yazar, bir adresin iki yazılışı tek adrestir; IPv4 ön eki /16..32, IPv6 /48..128; 256 satırdan fazlası dosyanın yok sayılması demektir; ufw'nin almadığı bir satır atlanır.
- **Sırlar** komut satırı argümanına girmez (`ps` gösterirdi); ortam değişkeni, stdin ya da bash ile geçer.
- `ses.sh`'in yaptığı **Amazon anahtarı** tek bir domain'den, tek bir configuration set ile mail gönderir, geliştiricilerin tenant'larını oluşturur, domain'in ve hesabın durumunu okur ve tek bir kuyruktan mesaj alır. Hesapta başka hiçbir şey yapamaz ve yalnızca main'dedir. Topic yalnızca bu configuration set'ten, kuyruk yalnızca bu topic'ten mesaj kabul eder. Betik sırrı bir kez gösterir ve hiçbir dosyaya yazmaz.
- **Ağ anahtarı** (üye çağrıları için) başlık dosyası olarak process substitution ile gönderilir.
- **İndirilenler**: nghttp3, ngtcp2, Cassandra sürücüsü ve Node.js'in sha256'sı `install.sh` içinde, age'inki `age.sha256` içinde, derleme konteynerinin Debian'ının digest'i `release.sh` içinde, LLVM ve Caddy apt depolarının anahtarlarının parmak izleri `install.sh` içindedir (`apt_key`). `.github` içinde action'lar commit ile, imajlar digest ile, Godot sha512 ile, Python paketleri `e2e-requirements.txt` içindeki hash'lerle adlandırılır.
- **Panel ve docs** `ansekai-web` ve `ansekai-docs` olarak çalışır; ayarları, veriyi ve birbirlerini okuyamaz. Frontend sırrı (`ANSEKAI_FRONTEND_SECRET`) sunucuya isteğin Caddy / panelden geldiğini kanıtlar; `docs.env` içinde yoktur.
- **Guard** (`guard.nft.template`): `inet ansekai_guard` tablosunda adres başına sınırlar; 80, 443, TLS portu, TCP portu için (saniyede 50 yeni bağlantı, burst 100, en çok 1024 açık) ve 443, TLS portu, UDP portu üstünde UDP için (saniyede 5000 paket, burst 10000). IPv6'da bir /64 tek adres sayılır, çevresindeki /48'in her sınırı on katıdır. Cloudflare aralıkları 80 ve 443'te önce kabul edilir, oyun portlarında başka her adres gibidir. `sysctl.conf` SYN cookie, backlog, `rp_filter` ve `nf_conntrack_max` ayarlar.
- **Güvenlik duvarı**: ufw kuralları; `sshd -T` SSH portları önce açılır; Cloudflare ile 443 sadece Cloudflare aralıklarına açılır.
- **Caddy admin API** 2019 portunda değil, unix soketindedir (testi var).

## 7. Nasıl bozulur, nasıl toparlar

| Arıza | Ne olur |
| --- | --- |
| Bir port dolu | `check_own_ports` / `check_ports` hiçbir derleme olmadan durur, tutanı ve taşıyan seçeneği söyler. |
| `install.sh` içinde bir komut hata verir | `set -e` durdurur. Her adım tekrarlanabilir, yeniden çalıştır. |
| Yeni sürüm cevap vermez, ya da cevap verip yeniden ölür | `release.sh confirm` geri döner (`previous`, manifesti, yeniden başlatma, health) ve hata verir. O da artık cevap vermiyorsa cevap vermiş daha eski bir sürüm gelir (`others`); hiçbiri vermiyorsa sorun sürümlerde değildir: en iyileri, bir sonraki başlangıç için denemede, yerinde kalır. Bir başlangıç o sürümü yeniden almaz, admin'in "Tekrar dene"si alır. |
| Bir sürümün sunucusu, adı artık başka bir makineye götürdüğü için biter | 78 ile çıkar ve systemd onu öyle bırakır. `not_elsewhere` geri dönüşü başlamadan bitirir: sürüm yerinde kalır ve şimdiki sunucunun yanında daha eski biri başlamaz. |
| Geri dönüş sırasında elektrik gider | `trying` her sürümü ona geçmeden önce adlandırır, `system` `none` der: bir sonraki başlangıç yerinde olanı kontrol eder, buradaki unit'ler onu başlatmıyorsa kendininkilerle, ve bir sonrakine geçer. |
| Yeni sürümün unit'i sunucusunu başlatamaz | Önceki sürüm kendi getirdiği unit'leri alır (`take_units`), bir sonraki başlangıç bütün sistemini bir kez daha kurar. |
| Kurulum geçişten sonra durur, sağlık kontrolü dahil | `finish`, `release.sh abandon` çalıştırır: önceki sürüm yine yerindedir; yalnızca yenisinde bir şey çalıştıysa yeniden başlatılır. |
| Kurulumun ortasında elektrik gider | Geçişten önce hiçbir şey değişmemiştir. Sonrasında `trying` oradadır: bir sonraki başlangıç `confirm` çalıştırır. Unit'ler ve betikler bitmemişse (`system`) sürüm ardından bir kez daha kurulur. Main'in istediği bir alım başlangıçtan sonra bir kez devam eder. |
| Art arda iki kurulum kesilir, ya da bir kesintiden sonra cevap vermeyen bir sürüm gelir | İlkinin sürümü hiç `previous` olmamıştır: sunucu ikisinden önce cevap vermiş olana döner. |
| apt çalışırken elektrik gider | Bir sonraki başlangıç önce paketleri (`packages`, `mend_packages`; bir kez denenir), sonra güncellemeyi bitirir; bunun ortasındaki bir kesinti onları ondan sonraki başlangıca bırakır. Başkasının bir `apt`'ından sonra bunu bir sonraki kurulum ilk paketinden önce yapar. |
| Node.js açılırken elektrik gider ya da disk dolar | Sayfalar ellerindekiyle çalışır. Yenisi adını bütün olup çalıştığında alır, `node` ona tek bir yeniden adlandırmayla döner. |
| 1.18'den gelirken elektrik gider | Yeni `ansekai-release` ve unit'leri, sunucuda bir şey değişmeden önce gelir, main'de sürüm derlenince; başlangıç yukarıdakilerin aynısını yapar. Yalnızca hâlâ odalarını bekleyen bir node'da 1.18'in araçları vardır: dağıtım onu `kLongestTake` kadar bekler, `ship.sh` sürümü daha önce getirir. |
| Sunucu klasöründe linkler, FIFO'lar ya da gelip giden dosyalar bırakır, `storage` adında hiçbir yere gitmeyen bir link de | Kurulum sürer. `storage`, `cache` ya da `update` altında klasör olmayan şey `<ad>.aside-<zaman>` olarak saklanır ve yenisi açılır; kurulumun sonu bunu söyler. Bir klasöre giden bir linke hiç dokunulmaz. |
| Storage'ın diski yerinde değil | `storage_there` kurulumu odalar bitmeden durdurur, sunucu çalışmaya devam eder. Orada bir disk olması gerektiğini yalnızca root'un yazdığı söyler: yolda ya da linklerinin gittiği yerde `/etc/fstab`, bir mount unit'i ya da `ANSEKAI_STORAGE_PATH`. `RequiresMountsFor` sunucuyu boş klasörle başlatmaz; disk dönünce `systemctl start ansekai-backend` gerekir. |
| Bir sürüm kontrol edilirken ya da geri dönüşte PostgreSQL sunucunun girişini almaz ya da o disk gider | `machine_there` başarısız her kontrolden sonra sorulur: hiçbir sürüm işaretlenmez, denemenin başladığı sürüm yerinde ve denemede kalır, `confirm` 75 ile biter. `ansekai-release-confirm` her dakika yeniden dener. |
| Buradaki hiçbir sürüm cevap vermez, dolu bir diskteki gibi | Her birinin bir sırası olur. Sonra başlanan sürüm yeniden denemededir (`trying` içinde `alone`) ve bir kurulum ya da elle `ansekai-release confirm` gelene kadar ötekiler olmadan her dakika kontrol edilir. |
| Dağıtım ve `ship.sh` aynı sürümü bir sunucuya getirir | Kilidi bekleyen ya da main'in istediği kurulum onu bütün bulur ve ikinci bir yeniden başlatma olmadan iyi biter. |
| Bir sürüm reddedilir, daha eski olan gibi | `verify` seçenekler yazılmadan önce, bir kez daha da sürümün araçları yerine konmadan önce kilidin altında gelir. |
| Bir kurulumun terminali gider, kopan bir SSH gibi | Kurulum devam eder, günlüğü `/var/lib/ansekai-release/install.log`. |
| Bir migration başarısız olur ya da tablosu dolu kalır | Geçişten önce: kurulum biter, sunucu hiç durmamıştır. Yerinde derlenmiş bir sunucu hâlâ öyledir. |
| Root bir dosya yazarken elektrik gider, disk dolar | Eski dosya bütün olarak yerindedir. |
| Veritabanı kapalı | `health` 503'ü hâlâ yaşıyor sayar, iyi bir sürüm geri alınmaz. Bir node bunu main'e yine de söyler. |
| Sunucu takılır | systemd 60 sn watchdog gelmezse öldürüp yeniden başlatır (`Restart=always`). |
| systemd bir an cevap vermez, ya da durmadan ölen bir sunucuyu reddeder | Drain yeniden sorar. Bir yeniden başlatma önce sayılanı siler, böylece önceki sürüm başlar. |
| Drain hiç bitmez | sunucu ne yaparsa yapsın son tarih + 2 dk, ya da 30 sn status yok, ya da status 60 sn'den eski, ya da duran veya üç kez başlayan bir sunucu: kurulum devam eder. |
| `ship.sh` SSH'ı kaybeder | Kurulum `systemd-run` altında çalışır; izleme 20 kayıp okumadan (5 dk) sonra bırakır ama kurulum sürer. |
| `ship.sh`'de bir sunucu hata verir | `failed` dizisi sonraki bütün dalgaları durdurur. Yeniden çalıştır: sürümü olan sunucu yine sorunsuz geçer. |
| Node sürüm çıkarken kapalıydı | Elindeki sürümle başlar. Main yenisini onayladıysa `ansekai-release-take` onu başlangıçtan sonra bir rollout gibi kurar: önce room'lar biter, sonra `install.sh` ve sağlık kontrolü gelir. Ağa ulaşılamazsa mevcut sürüm kalır. |
| Bir node'da sürümün dosyaları var, betikleri yok (başlangıcında 1.18'e kadarki bir `ansekai-release`) | Node bunu söyler, rollout orada çıkış yoluyla durur: `ship.sh`. Yalnızca yarıda kesilmiş bir kurulum kendini tamamlar. |
| Cloudflare IP listesi inmez | Son kopya tutulur; hiç yoksa `install.sh` hata verir. |
| Caddy reload takılır | 120 sn zaman aşımı, sonra gerçek restart; hâlâ aktif değilse son 15 journal satırı ve hata. |
| Sertifika hazır değil | Kurulum 36 x 5 sn dener, sonra ipucu yazar; saatlik zamanlayıcı yine dener. |
| Yalancı bir üye | İmzaları tutmayan cevabı, hash'i tutmayan paketi sayılmaz ve sıradaki üyeye sorulur. |
| Caddy'nin almadığı bir Caddyfile | Eskisi kalır, `install.sh` Caddy'nin söylediğiyle hata verir. Docs önceki ayarlarını korur, `docs.env` ancak Caddy'den sonra değişir. |
| Yedek başarısız | `.part` dosyası silinir, en yeni üç döküm yaşları ne olursa olsun kalır ve admin'ler uyarı alır; iki gece iyi bir yedek gelmezse ya da sonuç okunamazsa da alırlar. |
| Kilitli kopya başarısız: `age` yok, disk dolu, imza anahtarı yok | Gecenin dökümü yine de iyidir. `backup.json` içindeki `copy` nedenini söyler, admin'ler uyarı alır ve unit hatayla biter. Önceki kopyalar diğerlerini beklemeye devam eder. |
| Yedek kilitlerken öldürülür | Açık duran ayarlar `/run` içindeydi. Sonraki çalışma onları ve yarım dosyayı kaldırır. |
| Kurulumda `age` indirilemez | Kurulum sürer, sunucu elindekini kullanır. |
| Kopya saklayan sunucu kapalıydı ya da hat koptu | Bir sonraki saat yeniden sorar, son üç kopya bekler. 26 saat yeni kopya gelmezse admin'ler uyarı alır, dışarıdaki adres de sessizlikle çalar. |
| Kopya kesik, değişmiş, eski, gelecekten, çok büyük ya da başkası imzalamış | Alınmaz, iyiler kalır. Admin'ler ve dışarıdaki adres nedenini hemen duyar. |
| Bir sunucunun kopyaları sınıra ulaşır ya da disk daralır | Bir önceki bölüme bak: iyi hiçbir şey gitmez ve haber verilir. |
| Sunucu oyuncuların dosyalarını vermez, ya da hepsine yer yoktur | Kopya son seferki dosyalarla ve sığanlarla yapılır. `backup.json` içindeki `copy` neyin eksik olduğunu söyler, admin'ler duyar. |
| Bir paket gelmez ya da imzalanan o değildir | Veritabanının kopyası burada sayılır, sonraki saat paketi yeniden sorar. Hepsi gelene kadar dışarıdaki adres çağrılmaz, bir gün sonra admin'ler duyar. |
| Sunucunun diski bir paketi değiştirir ya da kaybeder | Her biri 16 günde bir okunur. İçindeki dosyalar yeniden kilitlenir. |
| `restore.sh` kesilir: SSH, bu bilgisayar, yeni makine | Aynı komut kaldığı yerden sürer. Yeni makine her şey yerine oturmadan sunucu başlatmaz. Hemen öncesinde eskisine bir kez daha bakılır, sağlayıcısı onu bu arada geri getirmiş olabilir. |
| En kötü gecede bir sunucu `restore.sh`'e yalan söyler | Söylediği yalnızca sınırlar içinde sayılır ve adı yazılır: bir main numarası ancak kök anahtarın kâğıdıyla, bir sürüm ancak kanıtlanandan biraz yukarıda, bir an ancak şimdiden önceyse. |
| Hiç sunucu kalmadı ya da sahibin bilgisayarı da gitti | `try` ve `list` bu bilgisayardaki kopyaları alır, oyuncuların dosyaları olmadan. İkinci anahtar, yanında duran listeyle yeni bir bilgisayarda her şeyi açar. |
| Sahibi son odalar biterken taşımayı geri alır | `halt` eski makinede bekleyeni durdurur, sonra orası yeniden oda alır. |
| Bir taşıma, sunucu ayrılmadan önce başarısız olur | Eski makinesinde kendiliğinden yeniden çalışır ve nedenini söyler. Sonrası için `move <ad> --back`. |
| Geri gelmiş bir sunucunun eski makinesi yeniden başlar | Kendi adında daha sonraki ömrü duyar ve bir dakika içinde durur. |
| İki yedek anahtarı da kaybolur | Artık hiçbir kopya açılmaz. `~/.ansekai/backup` klasörünü kenara taşıyıp yenilerini yap. |
| `ses.sh` ortasında durur, ya da biri yaptıklarını AWS'te değiştirir | Yeniden çalıştır: eksik olanı yapar, gerisini eski haline getirir. |
| Amazon anahtarının sırrı kaybolur ya da başkasının eline geçer | `ses.sh <domain> <bölge> --new-key`, sonra yeni satırlar `ansekai.env` içine, bir yeniden başlatma ve admin tarafının Mail sayfasında **Şimdi kontrol et**: yeni bir anahtar yeni bir kontrol ister. Eski anahtarı konsolda sil, bir kullanıcının en çok iki anahtarı olur. |
| Uyarı gürültüsü | Worker bir kez haber verir, 30 dk'da bir hatırlatır, düzelince bir kez haber verir. |

Diğer sunuculara geri alma: sequence asla düşmez, bu yüzden `release.sh announce` eski paket için yeni (daha yüksek sequence'lı) bir manifest imzalar.

## 8. Performans sınırları

- İlk derleme uzundur (üç kütüphane, sunucu, panel); derleme yaklaşık 4 çekirdek ve 8 GB ister ([README.md](README.md) içine bak).
- Bir sürüm paketi yaklaşık 60 MB'dır ([README.md](README.md) içine bak).
- Drain varsayılan olarak 24 saate kadar bekleyebilir; `--now` atlar.
- `health`: 50 deneme, 2 sn arayla, üst üste altısı iyi olana kadar. Sunucu unit'i: 1.048.576 açık dosya, `TasksMax=infinity`.
- Guard sınırları ve sysctl sayıları: 6. bölüm. `nf_conntrack_max` 2.097.152.
- Worker: ücretsiz KV günde yaklaşık 1000 yazmaya izin verir, bu yüzden sadece değişince yazar.
- `ship.sh --wave` varsayılan 5 sunucu paralel.

## 9. Nasıl test edilir

| Test | Ne kapsar |
| --- | --- |
| `test/run.sh` | systemd'li iki Debian 13 konteynerinde, ya da `BASE=ubuntu:26.04` ile Ubuntu 26.04'te (`main`, `node`) 53 adım: kurulum kodu ve dosya sahipleriyle ilk kurulum, room'ları bekleme, `--now`, hiç cevap vermeyen ya da ölüp duran sürümler, başarısız bir migration, yarım kurulum, elektrik kesintileri, elle geri dönüş, restart temizliği, tekrar çalıştırma, sahte paket, firewall üyeleri, sürüm kuran sunucuda `push.sh`, IPv6 blokları, `take.json` ile dağıtım, onaylı, bekletilen ve bozuk sürümlerle başlangıçlar, yeniden başlatmayı aşan alım, aynı anda iki güncelleme, durmadan ölen bir sunucunun drain'i, systemd'nin vazgeçtiği bir sunucu, dondurulmuş bir sunucu, admin'in maskelediği unit'ler, upstream Caddy, yalancı üyeler, adres olmayan üye adları, yalancı `status.json`, eski durum hileleri, symlink değiştirici, FIFO'lar, yedek ve geri yükleme, kopan ya da durdurulan bir SSH üzerinden kurulumlar, betikleri bitmeden kesilen bir kurulum, bozuk bir anahtar listesi, kalan docs, yalnızca cevap vermiş olana geri dönüşler, geri dönüş sırasında kesintiler, bozuk bir unit, bir kontrolün ortasında giden PostgreSQL ya da storage diski, iki ayrı Node.js sürümünün release'leri, dolu bir disk, elle daha eski bir sürüm, ortasında kesilen apt, sunucunun klasöründeki linkler ve kıpırdayan dosyalar, storage'ın yerinde olmayan diski, gerçek bir 1.18.0'ın güncellenmesi ve ona geri dönüş, bu güncellemenin her noktasında kesintiler, kendi kodunu derlemiş bir sunucunun ilk paketi, Caddy admin soketi, panel ve docs yalıtımı, ve main'de `install.sh --release`: iyi bir sürüm node'lara gider, bozuk olan orada kalır; ve kullanılan eski birinin üstüne derlenen bir kütüphane. Ardından kilitli kopyalar: anahtar olmadan hiçbir şey çıkmaz, `restore.sh keys` iki sunucuyu kurar ve kopya diğerine gider; kesik, değişmiş, eski, gelecekten, çok büyük, başkasının imzaladığı ya da başkası için kilitlenmiş olan reddedilir; bir aylık geceler ve çöp yağmuru, yeri olmayan disk, iyi bir yedeğin yanında başarısız olan kopya, `restore.sh try` iki anahtarla ve program başlatmaya ya da başka yere yazmaya çalışan kopyalarla, ve başkalarının kopyalarını bırakan `uninstall.sh`. |
| `test/way-back.sh` | `run.sh` onu sonunda, ya da `only=way-back` ile tek başına okur: bir main, bir node, sahibin bilgisayarı ve boş makineler. Bir node, birinin içine komut yazdığı bir kopyadan geri gelir, ortasında sahibin bilgisayarı ve elektrik kesilir; arada eski makine yeniden açılır ve çalışma durur; kopyalar hiç sunucu olmadan da, yeni bir bilgisayarda yalnızca ikinci anahtarla da açılır; çalışan bir node taşınır, son kopyası bir kez başarısız olur, sahibin bilgisayarı uykuya dalar, taşıma odalar biterken geri alınır, son adımda yeni makinede yer kalmaz, iki kez geri döner ve sonuna kadar taşınır, eski makinesi her yoldan yeniden başlar ve orada hiçbir şey çalışmaz; kalan tek sunucu sürümü, paketi ve dosya paketleri hakkında yalan söyler, ve bir main kâğıdıyla geri gelir. Her dosya ve satır karşılaştırılır, her bölüm ne kadar sürdüğünü söyler. Gerisi gerçek sunucuya karşı `backend/tests/e2e/way_back.py` içindedir: paketlerdeki dosyalar, değiştirilmiş paketler alan bir saklayan, ve tek bir sunucu olan iki makine. |
| `test/stub/answers.py` | Klavyedeki biri gibi bir programa parola yazar, `restore.sh` için. |
| `test/stub/main.py` | 8080 portunda (`PORT`) `/api/network/release` ve paketi sunan sahte main; `/tmp/lie.json` (`LIE`) onu yalan söyletir. |
| `test/stub/server.mjs`, `docs.mjs` | Sahte panel, sayfalarını sunucudan isteyen sahte docs. |
| `watch/worker.test.mjs` | Bir kez uyar / 30 dk sonra hatırlat / çözüldü; 3 deneme; `failing` ile 503. Çalıştır: `node --test`. |

Kural: her deploy değişikliğinden sonra `test/run.sh` çalıştır. Zamana değil log satırlarına bakar; çünkü `install.sh` sertifika için 3 dakikaya kadar bekleyebilir.

`ses.sh` bu testlerin hiçbirinde yoktur, bir AWS hesabı ister. İşini kanıtlayan, admin tarafının Mail sayfasındaki **Şimdi kontrol et** düğmesidir: iki mail Amazon'a gider ve kuyruktan geri dönmek zorundadır.

## 10. Nasıl eklenir ya da değiştirilir

1. **Yeni `install.sh` seçeneği**: değişkeni `panel_port` yanına ekle, `case` dalı, doğrulama, `put "$CONF"` bloğu (hatırlansın diye) ve kullan (`set_env`, şablonlar, `ufw`, `check_own_ports`). Şablon için `@FOO@` yer tutucusu ve bir `sed -e` gerekir.
2. **Yeni unit ya da zamanlayıcı**: dosyayı `systemd/` içine koy; adını bir `turn_on` satırına ekle; `uninstall.sh` içindeki unit listesine ekle; bir betik çalıştırıyorsa Services bölümüne bir `put /usr/local/sbin/... 755 root:root` satırı ekle ve `uninstall.sh` içinde kaldır.
3. **Yeni manifest alanı**: `sign_manifest` içine ekle; `field` ile oku (sayı için `count`); eski sunucular bilinmeyen alanı yok sayar; `test/run.sh` içine adım ekle.
4. **Sunucunun klasörlerine dokunan yeni root betiği**: `os-check.sh` içindeki deseni kopyala (`O_NOFOLLOW`, `O_NONBLOCK` ve `S_ISREG` ile oku, `.part` yazıp yeniden adlandır) ya da `release.sh` içinde `server_file` ve `put` kullan; klasörü `test/run.sh` içindeki değiştirici teste ekle ve bir FIFO dene.
5. **Yeni uyarı kanalı**: `watch/worker.js` içindeki `send`'e bir dal, `pretend` ile bir test ekle ve değişkeni `watch/README.md` ile `wrangler.toml` içinde belgele.
6. **Yeni port**: ayrıca `check_own_ports`, `ufw` bölümü, `guard.nft.template` yer tutucuları ve `uninstall.sh` dosyalarına dokun.
7. **Daha yeni Node.js**: sürümün `SHASUMS256.txt.asc` dosyasını nodejs.org'dan al, [nodejs/release-keys](https://github.com/nodejs/release-keys) anahtarlarıyla doğrula (`gpg --verify`), sürümü ve `linux-x64.tar.xz` ile `linux-arm64.tar.xz` toplamlarını `install.sh` içine yaz. CI onları, `release.sh` içindeki `node_of` da sürümü oradan okur; `NODE_VERSION=` satırının başında kalır.
8. **Daha yeni imajlar**: digest, registry'nin etiket için verdiğidir (`docker buildx imagetools inspect debian:13`). Debian hem `release.sh` hem `.github/workflows/backend.yml` içindedir, diğer ikisi sadece orada.
9. **Sunucuya AWS'te yeni bir hak**: onu `ses.sh` içindeki `rights.json`'a, yalnızca gerektiği kaynak için ekle ve betiği yeniden çalıştır, bu domain ve bölgenin policy'sinin yerine yenisini koyar. Yeni bir ayar ayrıca betiğin son satırlarına, `ansekai.env.template` dosyasına ve `backend/src/core/config.cpp` içindeki `load_config`'e girer. Var olan bir sunucuya satır elle konur, şablonu yalnızca ilk kurulum okur.
10. **Daha yeni age**: sürümün linux ve darwin, amd64 ve arm64 arşivlerini `.proof` dosyalarıyla indir, her birini `sigsum-verify` ve age'in [SIGSUM.md](https://github.com/FiloSottile/age/blob/main/SIGSUM.md) dosyasındaki anahtarlarla doğrula, toplamları `age.sha256` içine yaz. `install.sh` ve `restore.sh` sürümü oradaki adlardan okur. Önceki sürümle kilitlenmiş bir kopya yenisiyle açılmalıdır, bunu `restore.sh try` gösterir.
11. **Kilitli kopyaya bir şey daha**: adını `backup.sh` içindeki `lock_copy`'ye ve olabileceği boyutla `restore.sh` içindeki `UNPACK`'e ekle, yeni bir makinenin buna ihtiyacı varsa `settings_of`'a ya da `restore-here.sh`'e de; `UNPACK`'in tanımadığı bir dosya kopyayı sahte yapar. `release.key` asla girmez. Etiketin söylediği `copies.py` içindeki `label`'a gider; eski sürümdeki sunucular alanlarını bilmedikleri etiketleri de okur, bu yüzden alan yalnızca eklenir ve her biri bir sayı ya da sözcüktür.
12. **`ansekai.env` içinde yeni bir ayar**: `ansekai.env.template` içinde duran bir ayar, sunucu geri getirilirken ya da taşınırken birlikte gelir. Orada durmayanın adı `restore.sh` içindeki `settings_of`'a yazılmalıdır, yoksa dışarıda kalır ve sahibi adını okur.

Yapma: sunucunun klasörlerine düz `>` ile yazma; onları ya da veritabanını yukarıdaki kontroller olmadan okuma; sırları argümana koyma; `ship.sh`'i paketin kendi `release.sh`'ini kullanacak şekilde değiştirme; `firewall.sh`'in linkleri izlemesine izin verme; `health`'i "herhangi bir HTTP cevabı"ndan daha katı yapma; bir sürümü `install.sh`'i olmadan yerine koyma; bir kilidi başka bir kullanıcının açabileceği yere koyma; bir kurulumu `confirm`, `go_back` ya da `abandon` olmadan bitirme; `previous`'ı `apply` ve `go_back` dışında yazma; `/opt/ansekai` altındaki bir programı ya da klasörünü yeniden adlandırmak yerine yerinde değiştirme; `apt-get`'i `install.sh` içindeki işlevin dışında çağırma; `set -e`'ye güvenen bir işlevi bir koşulun içinde çalıştırma (`attempt` kullan); önce `trying` yazmadan bir sürüme geçme (`leave`); başka bir sunucunun kopyasını yaşından başka bir sebeple silme; imzası tutmadan bir kopya hakkında söylenene inanma; önceki sürümün hâlâ kullandığı bir şeyi kaldıran bir migration yazma; ayrıldığı makine kesin olarak durmadan bir sunucuyu yeni makinede başlatma; `restore-here.sh` içinde bir değişkenden çıkan bir yolu silme.
