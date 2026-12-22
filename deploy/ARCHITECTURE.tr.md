# deploy — mimari

Bu dosya `Ansekai/deploy` modülünün nasıl kurulduğunu anlatır: parçalar, nasıl konuştukları, durumun nerede durduğu, nasıl bozulup toparlandığı ve nasıl değiştirileceği. Fonksiyon düzeyindeki ayrıntı [part-1](../guide/tr/deploy/part-1.md) içindedir. Modül dizini [README](../guide/tr/deploy/README.md). Bir insanın nasıl çalıştıracağı [README.md](README.md) içinde.

Kelimeler: **Ansekai** oyun backend'idir (C++ sunucusu, Next.js sitesi ve panel). **Tsunagi** altındaki io_uring ağ motoru, **Kura** nesne deposu, **Docs** dokümantasyon sitesidir. **main** bir ağın ilk sunucusudur (sürümleri derler ve imzalar), **node** diğer her sunucudur. **room** çalışan bir oyun oturumudur. **manifest**, bir sürüm paketini adlandıran imzalı JSON'dur.

## 1. Parçalar

| Parça | Dosyalar | Nerede çalışır | İşi |
| --- | --- | --- | --- |
| Kurucu | `push.sh`, `install.sh`, `uninstall.sh` | sahibin bilgisayarı (push), sunucu (diğerleri) | Sistemi sunucuya koyar, kaldırır |
| Sürüm aracı | `release.sh` | main ve node'lar | Derler, imzalar, doğrular, uygular, drain eder, geri alır, çeker |
| Anahtar aracı | `release-keys.sh` | sadece sahibin bilgisayarı | Kök anahtar, imzalı release anahtarı listesi |
| Dağıtım | `ship.sh` | main | Sürümü diğer sunuculara iter |
| Zamanlayıcılar | `scripts/backup.sh`, `firewall.sh`, `os-check.sh`, `sync-certs.sh` | her sunucu | Yedek, üye portları, güncelleme sayacı, sertifika kopyası |
| Unit'ler | `systemd/*` | her sunucu | Servisler, zamanlayıcılar, path |
| Şablonlar | `Caddyfile.template`, `Caddyfile.docs.template`, `ansekai.env.template`, `errors/502.html`, `guard/guard.nft.template`, `guard/sysctl.conf` | `install.sh` doldurur | Ayar dosyaları |
| Test | `test/run.sh`, `test/stub/*` | docker olan geliştirici makinesi | Uçtan uca test |
| İzleyici | `watch/worker.js`, `worker.test.mjs`, `wrangler.toml` | Cloudflare | Sunucu düşünce uyarır |

Unit'ler (hepsini `install.sh` `/etc/systemd/system` içine kopyalar):

| Unit | Ne yapar |
| --- | --- |
| `ansekai-backend.service` | Sunucu, kullanıcı `ansekai`, `Restart=always`, `WatchdogSec=60`, `LimitNOFILE=1048576`, `ProtectSystem=strict`, sadece `/var/lib/ansekai` içine yazar. `ansekai.env` ve (isteğe bağlı) `tls.env` yükler. |
| `ansekai-panel.service`, `ansekai-docs.service` | Kullanıcı `ansekai-web` ile Next.js siteleri; `InaccessiblePaths` `/etc/ansekai`, `/var/lib/ansekai`, `/var/lib/ansekai-release` yollarını gizler. |
| `ansekai-guard.service` | `/etc/ansekai/guard.nft` dosyasını (tablo `inet ansekai_guard`) ağdan ve sunucudan önce yükler; durunca tabloyu siler. |
| `ansekai-release-check.service` | backend/panel/docs'tan önce `ansekai-release update --boot` çalıştırır; backend'in `PartOf` parçasıdır; hata yok sayılır (`-`), 10 dk zaman aşımı. |
| `ansekai-release-take.path` / `.service` | Path unit `/var/lib/ansekai/update/take.json` dosyasını bekler; servis `ansekai-release take` çalıştırır, zaman aşımı yok. |
| `ansekai-certs.timer` / `.service` | `ansekai-sync-certs`: açılıştan 5 dk sonra, sonra saatlik. |
| `ansekai-backup.timer` / `.service` | `ansekai-backup`: 04:00 artı en çok 30 dk rastgele gecikme, `Persistent=true`. |
| `ansekai-firewall.timer` / `.service` | `ansekai-firewall`: açılıştan 1 dk sonra, sonra her dakika. |
| `ansekai-os-check.timer` / `.service` | `ansekai-os-check`: açılıştan 10 dk sonra, sonra 6 saatte bir. |

Caddy unit'i bu klasörden değil, Caddy paketinden gelir.

## 2. Parçalar nasıl konuşur

```
 sahibin bilgisayarı
   release-keys.sh  --(root.pub scp ile, anahtar listesi + .sig)-->  main /etc/ansekai
   push.sh --rsync + ssh--> sunucu: install.sh (source kipi)

 main
   install.sh --release
      release.sh build  --podman--> konteyner (debian:13): install.sh --build-only
      release.sh sign_manifest  -> /opt/ansekai/releases/{ansekai-<t>.tar.gz, release-N.json(.sig), latest.json}
      release.sh drain / apply / health / rollback
   ship.sh --scp+ssh--> node: release.sh verify (main'in kopyası) -> systemd-run release.sh install

 node (kendi kendine)
   ansekai-release-check (açılış) / ansekai-release-take.path
      release.sh update -> find_release -> önce main'e, sonra en çok 8 üyeye sorar
                              GET <url>/api/network/release   (başlık X-Ansekai-Network-Key)
                              GET <url>/api/network/release/package?name=...
      -> verify -> drain -> install_release -> install.sh --package -> health

 sunucu (C++)  <--/var/lib/ansekai/update içindeki dosyalar-->  release.sh
   request.json (root yazar: drain son tarihi)   status.json (sunucu yazar: rooms, at, deadline)
   take.json (sunucu yazar: bir sürüm al)        take-state.json (root yazar: ilerleme)
```

Sunucu ile betikler sadece dosyalar ve iki HTTP yolu üzerinden konuşur. Sunucu `ansekai` kullanıcısıdır, betikler root'tur; bu yüzden sunucunun dokunabildiği her dosya root kodu için güvenilmezdir (6. bölüme bak).

## 3. Ana veri akışları

### 3.1 İlk kurulum (source kipi)

```
push.sh -> rsync (hariç tutmalarla) -> /opt/ansekai/src
install.sh: seçenekler -> kontroller (root, portlar, OS, kernel 6.0+, OpenSSL 3.5+)
  -> apt, Caddy, clang -> build_library x3 (nghttp3, ngtcp2, cassandra) -> Node.js
  -> kullanıcılar, klasörler, PostgreSQL rolü + veritabanı -> ansekai.env, panel.env, docs.env
  -> build_code (sunucu, panel, docs) -> unit'ler, guard, zamanlayıcılar
  -> Caddyfile -> ufw -> sync-certs (36 x 5 sn) -> servisleri yeniden başlat
```

### 3.2 Main'de sürüm

```
install.sh --release
  release.sh build   (konteyner derler; paketle; sign_manifest: sequence = release.sequence + 1)
  release.sh drain   (request.json -> status.json rooms=0 olana kadar bekle)
  release.sh apply <manifest> no   (verify -> aç -> current symlink'ini değiştir)
  servisler + Caddy yeniden başlar -> release.sh health ; hata -> release.sh rollback
```

### 3.3 `ship.sh` ile dağıtım (itme)

```
canary sunucu -> tamam mı? -> N'lik dalgalar (varsayılan 5, paralel) -> sonraki dalga sadece hepsi tamamsa
sunucu başına: 7 dosya scp -> uzak betik: MAIN'in release.sh'i ile verify
            -> sadece deploy/ klasörünü aç -> systemd-run ansekai-ship: release.sh install ...
            -> ship.exit dosyasını 15 sn'de bir izle
```

### 3.4 Node'un çekmesi

`find_release` ağ id'sini, gizli anahtarı ve rolü `site_settings` tablosundan okur (`network` ile, sunucunun kendi veritabanı rolüyle); sunucunun kilitlediği bir sır (`enc1:`) `unlock` ile `$ETC/secret.key` ve install.sh'ın her sunucuya kurduğu `python3-cryptography` kullanılarak açılır. Sadece rolü `node` olan devam eder. Önce main'e sorar, sonra `last_seen` sırasıyla en çok 8 üyeye; en yüksek sequence'ı tutar, daha yeni anahtar listesi varsa önce onu alır, herhangi bir alanı kullanmadan önce imzayı doğrular, paket yoksa indirir, sonra `verify`.

### 3.5 İzleme

Cloudflare cron her dakika -> `watch()` -> her sunucuya `check` (3 deneme, 20 sn arayla) -> KV `state` ile karşılaştır -> Telegram, Discord, e-posta için `send` -> KV'ye sadece değiştiyse yaz.

## 4. Durum ve nerede durduğu

| Durum | Nerede | Sahibi / izin | Kim yazar |
| --- | --- | --- | --- |
| Kurulum seçenekleri | `/etc/ansekai/install.conf` | root | `install.sh` (hatırlanmayanlar: `take_ports`, `now`, `update_caddy`, `mode`, `manifest`) |
| Sunucu ayarları, sırlar | `/etc/ansekai/ansekai.env` | `root:ansekai` 640 | `install.sh` şablondan; `set_env` sadece kendi anahtarlarını düzenler |
| Sır anahtarı | `/etc/ansekai/secret.key` | `root:ansekai` 640 | `install.sh` (`openssl rand -hex 32`, var olan kalır); `site::secrets::configure` okur; veritabanı yedeklerinden ayrı yedekle, anahtarıyla birlikte sızan bir yedek ikisini de verir |
| Panel/docs ayarları | `/etc/ansekai/panel.env`, `docs.env` | `root:root` 600 | `install.sh`, her çalışmada |
| Sertifika | `/etc/ansekai/tls/{cert,key}.pem`, `tls.env` | `root:ansekai` 640 | `sync-certs.sh` |
| Kök açık anahtar, anahtar listesi | `/etc/ansekai/root.pub`, `release-keys.json(.sig)` | root | elle, `release.sh keys` |
| Release anahtar çifti, sequence | `/etc/ansekai/release.key`, `release.pub`, `release.sequence` | root (sadece main) | `release_key`, `sign_manifest` |
| Görülen en yüksek sequence'lar | `/var/lib/ansekai-release/{release,keys,previous,moved}` + kopyalanan manifest'ler | root | `apply`, `own_state` |
| Sürüm klasörleri | `/opt/ansekai/releases/<version>`, `current` symlink, `src` ve `deps` symlink'leri | root | `apply`, `switch` (3 klasör + 3 paket kalır) |
| Derleme önbelleği | `/opt/ansekai/build` | root | `release.sh build` |
| Drain dosyaları | `/var/lib/ansekai/update/*.json` | sunucu kullanıcısı | 2. bölüme bak |
| Veritabanı | PostgreSQL `ansekai` | rol `ansekai` | sunucu; dökümler `/var/lib/ansekai/backups` içinde (içlerindeki sırlar kilitlidir; `secret.key` bir dökümde yoktur) |
| Güncelleme sayacı | `/var/lib/ansekai/os-updates.json` | 0644 | `os-check.sh` |
| Üyeler | `/var/lib/ansekai/members` | sunucu yazar | `firewall.sh` okur |
| Dondurma bayrağı | `/etc/ansekai/hold-release` | root | elle |
| İzleyici durumu | Cloudflare KV anahtarı `state` | | `worker.js` |

Betiklerin belleğinde durum yoktur; her çalışma durumunu yeniden dosyalardan okur. Tek bellek yapısı `ship.sh` içindeki global `failed` dizisidir.

## 5. Thread'ler, kilitler, eşzamanlılık

- Betiklerde thread yok. Eşzamanlılık şu: `ship.sh` bir dalgadaki her sunucu için bir arka plan işi başlatır ve her birini bekler; `run_wave` hepsini bekler.
- Kilit dosyası yok. Çift çalışmayı iki şey durdurur: `ansekai-ship` unit adı (uzak betik zaten aktifse reddeder) ve drain isteği (önceki `request.json` korunur, böylece son tarihi geçerli kalır).
- `take`, `release.sh` dosyasını geçici bir dosyaya kopyalar ve kopyayı çalıştırır; çünkü kurulum çalışırken kurulu betiği değiştirir.
- Atomik geçişler: `switch`, `current.next` dosyasını `mv -T` ile `current` üstüne yeniden adlandırır; dosyalar `.part` olarak yazılıp yeniden adlandırılır.
- Çıkışta trap: `install_release` ve `update` `trap undrain EXIT` kurar, böylece her hatada sunucu yine room alır.
- Worker dakikada bir zamanlanmış çağrı çalıştırır; tüm sunucuların kontrolleri onun içinde paralel koşar.

## 6. Güvenlik sınırları

Neye güvenilir:
- Sahibin bir kez koyduğu `/etc/ansekai/root.pub`. Başka her şey ona karşı kontrol edilir.
- Main'in kendi `release.sh` kodu (`ship.sh`, paketten hiçbir şey çalışmadan önce doğrulamak için kullanır).

Neler kontrol edilir:
- **Zincir**: kök anahtar -> anahtar listesi (imza, sequence görülenden küçük olmamalı) -> listedeki release anahtarı (iptal edilmemiş) -> manifest imzası -> paket sha256, `arch` `uname -m` ile aynı, `glibc` makineninkinden yeni değil.
- **İsimler ve sayılar**: `release_name` regex'i, `..` yok; `count` sadece negatif olmayan tam sayı kabul eder (değer `(( ))` içine girer); `seen` 1 ile 18 hane kabul eder; `ask`, bir üyenin cevabının JSON şeklini hiçbir şey yazılmadan önce kontrol eder.
- **Sunucunun klasörleri** (`/var/lib/ansekai/*`) `ansekai` kullanıcısı tarafından link ya da FIFO ile değiştirilebilir. Root kodu `put`, `O_NOFOLLOW` ve `O_EXCL` ile Python, `.part` dosyaları ve rename, `timeout 5` ile `old_value` kullanır ve link olan `members` dosyasını yok sayar. `test/run.sh` 15. adım arka planda değiştirici ile buna saldırır.
- **Üyeler**: `firewall.sh` sadece IP kabul eder; IPv4 ön eki /16..32, IPv6 /48..128; 256 satırdan fazlası dosyanın yok sayılması demektir.
- **Sırlar** komut satırı argümanına girmez (`ps` gösterirdi); ortam değişkeni, stdin ya da bash ile geçer.
- **Ağ anahtarı** (üye çağrıları için) başlık dosyası olarak process substitution ile gönderilir.
- **Panel ve docs** `ansekai-web` olarak çalışır, ayarları ve veriyi okuyamaz. Frontend sırrı (`ANSEKAI_FRONTEND_SECRET`) sunucuya isteğin Caddy / panelden geldiğini kanıtlar.
- **Guard** (`guard.nft.template`): `inet ansekai_guard` tablosunda adres başına sınırlar; 80, 443, TLS portu, TCP portu için (saniyede 50 yeni bağlantı, burst 100, en çok 1024 açık) ve 443, TLS portu, UDP portu üstünde UDP için (saniyede 5000 paket, burst 10000). Cloudflare aralıkları önce kabul edilir. `sysctl.conf` SYN cookie, backlog, `rp_filter` ve `nf_conntrack_max` ayarlar.
- **Güvenlik duvarı**: ufw kuralları; `sshd -T` SSH portları önce açılır; Cloudflare ile 443 sadece Cloudflare aralıklarına açılır.
- **Caddy admin API** 2019 portunda değil, unix soketindedir (test adım 16).

## 7. Nasıl bozulur, nasıl toparlar

| Arıza | Ne olur |
| --- | --- |
| Bir port dolu | `check_own_ports` / `check_ports` hiçbir derleme olmadan durur, tutanı ve taşıyan seçeneği söyler. |
| `install.sh` içinde bir komut hata verir | `set -e` durdurur. Her adım tekrarlanabilir, yeniden çalıştır. |
| Yeni sürüm cevap vermez | `apply ... yes` ya da `install.sh`, `release.sh rollback` çalıştırır (`previous`'a geri geç, yeniden başlat, health) ve hata verir. |
| Veritabanı kapalı | `health` 503'ü hâlâ yaşıyor sayar, iyi bir sürüm geri alınmaz. |
| Sunucu takılır | systemd 60 sn watchdog gelmezse öldürüp yeniden başlatır (`Restart=always`). |
| Drain hiç bitmez | son tarih + 2 dk, ya da 30 sn status yok, ya da status 60 sn'den eski: kurulum devam eder. |
| `ship.sh` SSH'ı kaybeder | Kurulum `systemd-run` altında çalışır; izleme 20 kayıp okumadan (5 dk) sonra bırakır ama kurulum sürer. |
| `ship.sh`'de bir sunucu hata verir | `failed` dizisi sonraki bütün dalgaları durdurur. Yeniden çalıştır: sürümü olan sunucu yine sorunsuz geçer. |
| Node sürüm çıkarken kapalıydı | `ansekai-release-check` açılışta alır; ağa ulaşılamazsa mevcut sürüm kalır ve sunucu yine başlar. |
| Cloudflare IP listesi inmez | Son kopya tutulur; hiç yoksa `install.sh` hata verir. |
| Caddy reload takılır | 120 sn zaman aşımı, sonra gerçek restart; hâlâ aktif değilse son 15 journal satırı ve hata. |
| Sertifika hazır değil | Kurulum 36 x 5 sn dener, sonra ipucu yazar; saatlik zamanlayıcı yine dener. |
| Yalancı bir üye | İmza kullanmadan önce doğrulanır; hiçbir kod çalışmaz, hiçbir şey yazılmaz (test adım 12). |
| Yedek başarısız | `.part` dosyası silinir; eski dökümler 14 gün kalır. |
| Uyarı gürültüsü | Worker bir kez haber verir, 30 dk'da bir hatırlatır, düzelince bir kez haber verir. |

Diğer sunuculara geri alma: sequence asla düşmez, bu yüzden `release.sh announce` eski paket için yeni (daha yüksek sequence'lı) bir manifest imzalar.

## 8. Performans sınırları

- İlk derleme uzundur (üç kütüphane, sunucu, panel); derleme yaklaşık 4 çekirdek ve 8 GB ister ([README.md](README.md) içine bak).
- Bir sürüm paketi yaklaşık 60 MB'dır ([README.md](README.md) içine bak).
- Drain varsayılan olarak 24 saate kadar bekleyebilir; `--now` atlar.
- `health`: 45 deneme, 2 sn arayla. Sunucu unit'i: 1.048.576 açık dosya, `TasksMax=infinity`.
- Guard sınırları ve sysctl sayıları: 6. bölüm. `nf_conntrack_max` 2.097.152.
- Worker: ücretsiz KV günde yaklaşık 1000 yazmaya izin verir, bu yüzden sadece değişince yazar.
- `ship.sh --wave` varsayılan 5 sunucu paralel.

## 9. Nasıl test edilir

| Test | Ne kapsar |
| --- | --- |
| `test/run.sh` | systemd'li iki Debian 13 konteynerinde (`main`, `node`) 17 adım: ilk kurulum, room'ları bekleme, `--now`, bozuk sürüm, restart temizliği, tekrar çalıştırma, sahte paket, firewall üyeleri, `take.json` ile dağıtım, upstream Caddy, yalancı üye, yalancı `status.json`, eski durum hileleri, symlink değiştirici, Caddy admin soketi, panel yalıtımı. |
| `test/stub/main.py` | 8080 portunda `/api/network/release` ve paketi sunan sahte main; `/tmp/lie.json` onu yalan söyletir. |
| `test/stub/server.mjs` | Sahte panel. |
| `watch/worker.test.mjs` | Bir kez uyar / 30 dk sonra hatırlat / çözüldü; 3 deneme; `failing` ile 503. Çalıştır: `node --test`. |

Kural: her deploy değişikliğinden sonra `test/run.sh` çalıştır. Zamana değil log satırlarına bakar; çünkü `install.sh` sertifika için 3 dakikaya kadar bekleyebilir.

## 10. Nasıl eklenir ya da değiştirilir

1. **Yeni `install.sh` seçeneği**: değişkeni `panel_port` yanına ekle, `case` dalı, doğrulama, `cat >"$CONF"` bloğu (hatırlansın diye) ve kullan (`set_env`, şablonlar, `ufw`, `check_own_ports`). Şablon için `@FOO@` yer tutucusu ve bir `sed -e` gerekir.
2. **Yeni unit ya da zamanlayıcı**: dosyayı `systemd/` içine koy; adını `systemctl enable` satırına ekle; `uninstall.sh` içindeki unit listesine ekle; bir betik çalıştırıyorsa Services bölümüne `install -m 755` satırı ekle ve `uninstall.sh` içinde kaldır.
3. **Yeni manifest alanı**: `sign_manifest` içine ekle; `field` ile oku (sayı için `count`); eski sunucular bilinmeyen alanı yok sayar; `test/run.sh` içine adım ekle.
4. **Sunucunun klasörlerine dokunan yeni root betiği**: `.part` + `O_NOFOLLOW` + rename desenini `backup.sh` ya da `os-check.sh` içinden kopyala, ya da `put` kullan; klasörü `test/run.sh` içindeki değiştirici teste ekle.
5. **Yeni uyarı kanalı**: `watch/worker.js` içindeki `send`'e bir dal, `pretend` ile bir test ekle ve değişkeni `watch/README.md` ile `wrangler.toml` içinde belgele.
6. **Yeni port**: ayrıca `check_own_ports`, `ufw` bölümü, `guard.nft.template` yer tutucuları ve `uninstall.sh` dosyalarına dokun.

Yapma: sunucunun klasörlerine düz `>` ile yazma; sırları argümana koyma; `ship.sh`'i paketin kendi `release.sh`'ini kullanacak şekilde değiştirme; `firewall.sh`'in linkleri izlemesine izin verme; `health`'i "herhangi bir HTTP cevabı"ndan daha katı yapma.

(unclear: `uninstall.sh` ayrıca `ansekai-web`, `/var/lib/ansekai-release`, `/usr/local/sbin/ansekai-release` ve `ansekai-os-check` dosyalarını da kaldırmalı mı.)
