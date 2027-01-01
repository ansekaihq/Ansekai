# Ansekai tehdit modeli

English version: [THREAT_MODEL.md](THREAT_MODEL.md). Bir güvenlik sorununu özel olarak bildirin, bkz. [SECURITY.md](SECURITY.md).

Bu dosya Ansekai'nin neyi koruduğunu, kimin saldırabileceğini, kodun buna karşı ne yaptığını anlatır. Planlardan değil, `backend/src`, `deploy/` ve `guide/en/` altındaki rehberlerdeki koddan yazılmıştır. Bir önlem burada dosya yoluyla anılmıyorsa, var olduğu iddia edilmez.

Yöntem: her alan için STRIDE. S = kimlik sahteciliği, T = kurcalama, R = inkâr, I = bilgi sızması, D = hizmet engelleme, E = yetki yükseltme.

Sözlük: **main** ağın sahibi olan tek sunucudur (panel, ana veritabanı, bilet imzalama anahtarı). **Node** diğer her sunucudur. İkisi de **üyedir** (member). **Home** bir oyunun ömür boyu yaşadığı üyedir. **Oda** (room) canlı bir maçtır. **Plugin** oyun sahibinin Luau betiğidir. **Link** doğrudan şifreli oyun bağlantısıdır (Self paketi). **World** yüklenmiş bir fizik sahnesidir.

İçindekiler:
1. Güven sınırları ve varlıklar
2. Main sunucu
3. Node sunucular (roller, imzalı node çağrıları, gossip)
4. Admin paneli
5. Oyuncuya dönük yüzey ve route tablosu
6. Luau ve Kumi plugin sandbox'ı
7. Odalar, sync ve world hile koruması
8. Depolama, Kura ve cache
9. Faturalama ve Paddle
10. OAuth ve MCP
11. Deploy, sürüm imzalama ve kök anahtar
12. Oyunların mailleri

---

## 1. Güven sınırları ve varlıklar

### Aktörler

| Aktör | Güvenilen konu | Güvenilmeyen konu |
|---|---|---|
| Kök anahtar sahibi (sahip, sunucu dışı) | her sunucunun kuracağı şey | yok |
| Main sunucu süreci | ana veritabanı, bilet imzalama anahtarı, ağ anahtarı | yok |
| Admin (`is_admin`) | oturumu admin tarafını açık tuttuğu sürece site ayarları, kullanıcılar, planlar, ödemeler, ağ | panelin ötesinde sahiplerin oyun verisi; yalnızca bir oturumun sözüyle kritik bir iş |
| Oyun sahibi (giriş yapmış panel kullanıcısı) | kendi oyunları, kodu, ayarları | başka sahiplerin oyunları (404 döner) |
| Node sunucu | üzerine yerleşen oyunlar, sahiplerin hesap kopyası | main'in sırları, başka node'ların oyunları |
| Oyun istemcisi / oyuncu | kendi oturumu, kendi verisi, oyun anahtarının açık route'ları | geri kalan her şey; her gövde, başlık ve token düşmandır |
| Sahibin Luau kodu | sandbox API'sinin verdiği | işletim sistemi, başka oyunlar, API dışında veritabanı |
| İnternetteki herkes | açık route'lar | geri kalan her şey |

### Güven sınırları

```
 internet ---> Caddy / panel (kullanıcı ansekai-web), docs (kullanıcı ansekai-docs) ---> ansekai sunucusu (kullanıcı ansekai)
   oyuncular: HTTPS, WebSocket, WebTransport, Self paketleri (TCP/UDP)
   üyeler:    gossip (UDP), peer TCP, QUIC (ansekai-peer/2), biletli HTTPS
   root:      release.sh / ansekai-release (root) <-- /var/lib/ansekai dosyaları --> sunucu
   sahibin bilgisayarı: root.key (hiçbir sunucuda yok)
```

1. İnternet - sunucu: route düzeyinde bir kontrol geçene kadar her istek düşmandır.
2. Frontend - sunucu: `X-Ansekai-Frontend` sırrı, bir loopback isteğinin gerçekten panelden veya Caddy'den gelip gelmediğine karar verir (`backend/src/http`, `site::is_local`).
3. Sunucu - root: sunucu kullanıcısı `take.json` ve `status.json` yazar; root kodu `/var/lib/ansekai` içindeki her dosyaya güvenmez (`deploy/ARCHITECTURE.md` bölüm 6).
4. Üye - üye: imzalı biletler, imzalı gossip, imzalı peer hello. Bir üyeye adresi yüzünden güvenilmez.
5. Plugin - host: limitli Luau sandbox (bölüm 6).
6. Home - oda sunucusu: uzak bir oda sunucusuna home'un kısıtladığı kadar güvenilir (bölüm 7).

### Varlıklar

| Varlık | Nerede | Neden önemli |
|---|---|---|
| Kök anahtar (`root.key`, parola) | yalnız sahibin bilgisayarında | sürüm anahtarları listesini ve main'in hangi makine olduğunu söyleyen kağıdı imzalar; onu tutan her sunucuya kod gönderebilir |
| Sürüm anahtarı | main, `/etc/ansekai/release.key` | manifestleri imzalar |
| Yedek anahtarları (iki tane, her biri parolalı) | sahibin bilgisayarı ve ikinci bir yer, asla bir sunucu değil | her sunucunun her kilitli kopyasını açar; ikisi de kaybolursa hiçbir kopya açılmaz |
| Kağıdın anahtarı | main'in veritabanında `office.papers.private_key` ve `/var/lib/ansekai/office.json`, AES-256-GCM ile kilitli; oraya giderken `paper.key` | main kopyadan geri geldikten sonra her node'a emir verir |
| Bilet özel anahtarı, ağ sırrı, gossip anahtarı, üye sırları | veritabanı `site_settings`, `network_members.secret` (main), AES-256-GCM ile kilitli | üye çağrısı sahteciliği, üye imzalama, sürüm indirme |
| ScyllaDB şifresi | veritabanı `site_settings.scylla_password`, AES-256-GCM ile kilitli, her sunucuda; ya da env dosyası | ortak kullanım ve logları okuyup yazmak |
| Admin doğrulayıcı sırları | veritabanı `users.totp_secret`, `users.totp_pending`, AES-256-GCM ile kilitli | admin ikinci adımını geçmek |
| Bir adminin e-postası | sunucunun dışında bir posta kutusu, adresi `users.email` içinde | admin tarafını açan ve kritik işleri onaylayan kodlar oraya gider; parola ve uygulama olmadan oraya kod gitmez |
| Bir oturumun açık admin tarafı | veritabanı `sessions.admin_until`, en çok 8 saat | her şeye bakmak ve sıradan olanı değiştirmek |
| Admin tarafının biletleri | veritabanı `admin_confirms`: biletin, kodun ve isteğin SHA-256'sı ve sözler, 10 dakika | admin tarafını açmak ya da tek bir kritik işi geçirmek |
| Sır anahtarı dosyası | `/etc/ansekai/secret.key` (`secret_key_path`), `install.sh` yapar, `root:ansekai` 640 | veritabanındaki kilitli sırları açar, oyuncuların kodları ve maillerinin altındaki linkler ondan gelen anahtarlarla yapılır; düz bir veritabanı yedeğinin yanında tutma, anahtarıyla birlikte sızan bir yedek ikisini de verir; kilitli kopyada birlikte dururlar |
| Bir sunucunun kopyalarını imzalayan anahtar | her sunucuda `/etc/ansekai/backup-sign.key`, root 600 | o sunucu adına kopyalar; hiçbirini açmaz |
| Sunucuların kilitli kopyaları | sunucunun kendisinde `/var/backups/ansekai-out`, iki başka sunucuda `/var/backups/ansekai-copies`, sahibin bilgisayarı | yedek anahtarıyla, sürüm anahtarı dışında bir sunucunun her şeyi, oyuncuların dosyaları da; anahtarsız boyutları ve zamanları |
| Kilitli oyuncu dosyalarının indeksi | sunucunun kendisinde `/var/backups/ansekai/files.index.gz`, root 600, ve her kilitli kopyanın içinde | dosyaların adları ve her birinin anahtarı; o ve paketler elindeyse her dosya açılır |
| Depodaki dosyalar için token | `/run/ansekai-copy.token`, `root:ansekai` 640, yalnızca `ansekai-backup` çalışırken | yalnız bu makinede, bu sunucudaki her oyunun her dosyasını okumak |
| Yeni bir makineye giden açık kopya | sahibin bilgisayarının belleği, sonra yeni makinede `/etc/ansekai/restoring`, root 700, sunucusu başlayana kadar | o sunucunun her şeyi |
| Ağ anahtarı (`ansekai-net:...`) | her üyenin `site_settings` tablosu | sürüm ve kilitli kopya indirmek; kimseyi ağa almaz, hiçbir kopyayı açmaz |
| Katılım kodu (`ansekai-join:...`) | admine bir kez gösterilir, veritabanında SHA-256'sı vardır (`network_invites`) | tek bir sunucuyu bir kez ve bir saat içinde ağa alır |
| Ana veritabanı (PostgreSQL) | main | hesaplar, oyunlar, oyuncular, fatura durumu |
| Değişiklik kaydı | main'in veritabanı, `office` şeması, yedi gün | hesapların, planların, ödemelerin ve ayarların değişmeden önceki hali: eski e-postalar ve adlar, silinmiş hesapların şifre özetleri |
| Oyun API anahtarı | tasarım gereği açık | oyunu seçer; hiçbir şeyi kanıtlamaz |
| Oyun token sırrı | oyun başına, veritabanı | oyuncu tokenlarını, depolama linklerini, realtime imleçlerini imzalar |
| Oyuncu parolaları ve oturumları | veritabanı (Argon2id özetleri, token'ın SHA-256'sı) | hesap ele geçirme |
| Oyunların mail hesaplarının girişleri | oyunun home'undaki veritabanı `game_mail_accounts.password`, ait oldukları sunucuyla birlikte AES-256-GCM ile kilitli | geliştirici adına mail göndermek |
| Amazon SES anahtarı | main'in ayar dosyası (`ANSEKAI_SES_*`); yalnız oyunların domain'inden mail atabilen ve tek bir kuyruğu okuyabilen bir IAM kullanıcısı (`deploy/ses.sh`) | oyunların adreslerinden mail atmak |
| Paddle API anahtarı ve webhook sırrı | env dosyası | ödemeler |
| Planlar ve fiyat kodları | main'in veritabanında `plans` ve `site_settings.prices`, bir node'da hesaplarının planları | bir hesabın ne kullanabileceği, bir abonenin ne ödediği |
| Telegram token'ı | `site_settings.alerts` (`site/ARCHITECTURE.md`) | uyarı kanalı |
| Oyuncu dosyaları ve bulut kayıtları | Kura (`config.storage_path`) ve PostgreSQL | oyuncu gizliliği |
| Oda ve link erişilebilirliği | tüm sunucular | ürünün kendisi |

---

## 2. Main sunucu

Main en değerli hedeftir: hesap veritabanını tutar, biletleri ve üyeleri imzalar, ortak anahtarları verir.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Panelden veya "yerel"den geliyormuş gibi sahte istek (setup, `/metrics`) | `http::from_frontend` loopback ve sabit zamanlı sır eşleşmesi ister, `backend/src/http`; `site::is_local`, `backend/src/site/site.cpp` |
| S | Çalınmış tarayıcı oturumu | çerezler yalnız token'ın SHA-256'sını saklar; `SameSite`; hassas adımlarda parola yeniden sorulur; parola veya e-posta değişimi diğer oturumları, bekleyen kodları ve programların tuttuklarını hepsi için aynı anda bitirir (`close_access`) (`backend/src/auth/ARCHITECTURE.md`) |
| T | Siteler arası form gönderimi | her POST JSON içerik tipi ister; oturum çerezli ve yabancı `Origin`'li değiştiren metot 403 alır (`site::gate`) |
| R | Kim ne yaptı | admin ve oyun olayları log ve uyarılara gider (`backend/src/logs`, `site/alerts.cpp`); admin tarafının kritik bir işi ayrıca postayla her admine gider (`site/critical.cpp`) |
| I | Hesap sorgulama (enumeration) | alınmış ve boş e-posta için aynı cevap, unutulan bir parolada giriş kapalıyken ve kodu yalnız bir admin alırken de; olmayan hesap için sahte Argon2 kontrolü (`waste_password_check`) |
| I | Veritabanındaki sırlar | `site_settings` içindeki ağ sırrı, gossip anahtarı, bilet ve üye özel anahtarları, üye sırrı, ScyllaDB şifresi ve uyarı token'ları, main'in `network_members.secret` içinde tuttuğu node sırları ve admin doğrulayıcı sırları (`users.totp_secret`, `users.totp_pending`) bir dosyadaki anahtarla AES-256-GCM ile kilitlidir (`site/secrets.cpp`, `secret_key_path`), bu yüzden tek başına veritabanı kopyası hiçbirini göstermez; kilitten önceki düz bir değer sonraki açılışta kilitlenir; anahtarı sitenin, bir node'un ya da bir adminin sırlarını açamayan bir sunucu açılmaz (`seal_stored`); cevaplar sırlar için boolean gösterir; herkese açık ayarlar sır taşımaz (`site/ARCHITECTURE.md`) |
| D | Giriş kaba kuvveti | 8 karakterlik kodlar (40 rastgele bit), bilet başına 5 deneme; bir hesabın yanlış parolaları: adres başına 15 dakikada 10, her yerden 50 olduktan sonra adres başına 3, sunucunun kendi makinesi de sayılır (`limits::Guesses`); ikinci adım bilet başına 5 deneme, 15 dakikada 10 yanlış kod; her deneme karşılaştırılmadan önce alınır (`auth/ARCHITECTURE.md`) |
| D | Yanlış denemelerle hesabın sahibini dışarıda bırakmak | doğru parolalar sayılmaz ve her adresin kendi denemeleri vardır; daha önce giriş yapmış bir tarayıcı hem parola hem ikinci adım için ayrı sayılır (`known_device`); bir kod yaşarken 5 posta almış bir e-posta en yeni kodla açılan biletler alır (`auth/codes.cpp`) |
| D | Kayıt ve posta seli | adres başına saatte 30, IPv6 hattı başına 100 kayıt; hesapların kodları her şeyden önce gider, yan yana 4 posta (`mail/mail.cpp`) |
| D | Site route'larına istek seli | IP başına `site_limit` 3000/dk ve `kAuthPaths` üzerinde daha sıkı `auth_limit` 30/dk (`site/site.cpp` `limited`); her sunucuda adres başına nft guard (`deploy/guard/guard.nft.template`) |
| D | Başlıkta satır sonu ya da başka bir kontrol karakteri | istek satırında ve başlık satırlarında reddedilir (`http/request.cpp` içindeki `plain_line`), cevabın başlıklarında boşluğa çevrilir (`response_head`) |
| D | Argon2 CPU/bellek tüketimi | 64 MiB, 3 tur, slot havuzu `clamp(çekirdek/2,1,4)`, oyunlar arası adil pay, slot için 1 sn bekleme (`auth/crypto.cpp`) |
| E | Yasaklı veya askıdaki kullanıcı erişimi korur | banlı için `session_user` boş döner; `refuse_held` askıdaki hesabın değişikliklerini, `games::refuse_stopped` onun oyunlarına ve kilitli oyunlara yüklemeyi engeller |
| D | Bir limiti geçmek için aynı anda çok istek | saymak ve eklemek, oyunun bir sırasında tek transaction'dır (`db::line_up`): loop'lar, plugin'ler, şablonlar, deploy anahtarları, klasörler; bir oda id'sini ancak bir yerle birlikte alır (`rooms/rooms.cpp` içindeki `take_place`) |
| E | SQL enjeksiyonu | tüm SQL parametre kullanır; tek metin yapıştırma (`auth/second_factor.cpp` içinde `secret_column`) sabit kalmalı |
| S | Sitenin postasında bir yabancının sözleri | selamlamadaki ad yalnızca bir alfabenin harfleri, rakam, boşluk, `-`, `'`, `_` ve 32 bayttan oluşur (`greeting_name`); plan başvurusu postası yalnızca hesabı söyler (`site/plan_requests.cpp`) |
| E | Sahte Google girişi | panel girişi Google'dan TLS ile doğrudan alınan id token'ın iddialarını kullanır (`auth/ARCHITECTURE.md`) |
| T | Bir bağlantının etiketinde (`?from=`) çöp ya da HTML | a'dan z'ye harfler, rakamlar ve eksi işaretinden 1 ila 32 karakter, yoksa etiket sayılmaz (`auth::clean_label`); tablo da başka hiçbir şeyi kabul etmez (223 numaralı migration'daki `CHECK`) |
| I | Bağlantının etiketi birinin nereden geldiğini söyler | yalnızca admin tarafında vardır (`GET /api/admin/users`); ne bir çerez ne de tarayıcıdaki başka bir şey onu saklar; Google üzerinden giderken `state`'in arkasında AES-256-GCM ile kilitlidir |

### Değişiklik kaydı

Main; hesaplarındaki, planlarındaki, ödemelerindeki ve ayarlarındaki her değişikliği `office` şemasına yazar ve yedi gün saklar (`backend/src/office`). `ansekai --undo` satırları oradan geri koyar.

- **Kim geri alabilir**: main'deki root, bir kabukta. Oraya giden bir route ya da sayfa yoktur, bu yüzden admin tarafına giren biri bunu yapamaz. Program önce ne yapacağını gösterir ve evet denmeden hiçbir şey yapmaz. Çok satır varsa yalnızca tek bir transaction içinde giden ya da değişenler sayılır, onun dışında olan her şey ekrandadır: aynı dakikada birinin aldığı plan, düşürdüğü limit ya da bir yasak görülmeden geri alınmaz.
- **Asla geri gelmeyenler**: birini içeri alan ya da bilerek geri alınmış olan her şey. Oturumlar, kodlar, token'lar, deploy anahtarları ve programların izinleri kayıtta yoktur. Yerinde duran bir hesabın şifresi, ikinci adımı ve admin işareti olduğu gibi kalır. Geri gelen hesap admin değildir ve önceden açık olan hiçbir şey onu açmaz (`access_epoch`). Ağdan çıkarılan sunucu dışarıda kalır.
- **Bir insanın sildiği**: sahibinin sildiği oyun geri gelmez. Tek başına giden hesap, root adını verene kadar uzak kalır ve `ansekai --forget` onunla ilgili her şeyi kayıttan çıkarır.
- **Ödemeler**: yalnızca giden satırlar, yalnızca tablonun adı yazıldıktan sonra. Hiç gerçekleşmemiş bir tahsilat uzak kalır, yoksa kart onu iki kez öderdi. Hiçbir ödeme eski bir duruma dönmez.
- **Kim okuyabilir**: main'in veritabanını okuyabilen; o zaten hesapların kendisini görür. Sırlar satırda yalnızca özet olarak durur, şifrenin özeti yalnızca silinmiş bir hesap için tutulur. Hiçbir yedekte ve kilitli kopyada kaydın bir satırı yoktur.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| T | Root geri koysun diye veritabanında bir satır değiştirilir | önce her satırın özeti ve paketlerin zinciri denetlenir (`office/undo.cpp` içindeki `whole`). Oraya sunucu gibi yazabilen zaten hesapların kendisini değiştirebilir |
| T | Biri kaydın yanından bir satırı değiştirir | her gece her tablo gölgesiyle karşılaştırılır, fark adminlere gider |
| T | Bir hesabın adı root'un terminaline yazar | gösterilen her şeyden kontrol karakterleri ve metni ters çeviren işaretler çıkarılır (`shown`) |
| D | Kayıt bir değişikliği durdurur | trigger'daki bir hata değişikliğe asla ulaşmaz ve kaydın bir tablosu için en çok 200 ms bekler |
| D | Kayıt diski doldurur | en çok 1 GB, 2 GB'dan az boş yerde kapalı; satırları kimse almaz olduktan on dakika sonra trigger'lar kendiliğinden durur |
| D | Biri başka bir şeyin izini dışarı itmek için bütün gün tek bir şeyi değiştirir | 1000'den fazla satırı olan kaydın satırları önce gider; kayıt iki günden az geriye uzanınca adminler duyar |

---

## 3. Node sunucular

### Roller

- **Main**: panel, admin, hesap veritabanı, bilet imzalama, sürümler.
- **Node**: oyunları barındırır (oyunun **home**'u ömür boyu sabittir), sahibin hesap kopyası vardır, site yoktur. Node; oyun route'u, ağ route'u, biletli panel çağrısı veya `/api/site` olmayan her şeye 404 verir (`site::gate`).
- **Home**: oyunun verisinin ve plugin'lerinin çalıştığı üye. Main, uzak bir oyun için panel çağrılarını 60 sn'lik biletle iletir (`network/homes.cpp`) ve cevabı JSON ya da bir dosyanın baytları olarak, `nosniff` ve hiçbir şeyin çalışmasına izin vermeyen bir politikayla, node'un başlıkları olmadan geçirir. Yanlış üyeye ulaşan istemci 421 `wrong_home` alır.

### İmzalı node çağrıları

- Panel bileti `t2.<user>.<game>.<memberhash>.<expiry>.<signature>`; bir deploy anahtarı ya da bir programın token'ı istediyse, bir de adreslerde duran dosya biletinde, imzadan önce `.p` taşır, node ona bir insandan daha azını verir; üye bileti `t3.<purpose>.<user>.<game>.<memberhash>.<expiry>.<signature>`. İmza main'in bilet anahtarıyla atılır, node'da `ticket_public` ile doğrulanır. `t2` hiçbir `t3` route'unu açmaz; deploy anahtarı asla panel bileti almaz; `read_member_ticket(request, purpose)` tam amacı ister (`network/homes.cpp`).
- Adresinde bilet taşıyabilen tek route `/api/storage/file`'dır (`kFileRoute`).
- Üyeler arası çağrılar (odalar, veri kirası, world parçaları) `rooms::network::caller` üzerinden geçer: üye adı, gossip anahtarı, 60 sn içinde zaman, kendi adımız olmaması, sonra üyenin anahtarı varsa Ed25519 imzası (ortak HMAC'e geri dönüş yok). İmza alıcıyı, bir kez kullanılan bir sayıyı, zamanı, yolu ve gövdeyi kapsar: bir çağrı tek bir üye için ve bir kez geçerlidir, alan onu başkasına gönderemez. Biçim 3'teki bir üye bunları dışarıda bırakamaz; yalnız anahtarı olmayan üyeler HMAC karşılaştırmasını kullanır (`rooms/ARCHITECTURE.md` bölüm 6). Yanlış arayan 404 alır. Bir üye bir oyuncunun verisini yalnız kendisine verilmiş açık bir lease ile yazar; bir home da, bir beat'in cevabında da, yalnız kendisi için çalışan odalara ulaşır (`homed_by`).
- Üyeler arası taşıma: TCP link (imzalı hello, X25519, yöne göre ChaCha20-Poly1305 anahtarları, sayaçlar nonce olarak, 60 sn hello penceresi, hello 5 sn içinde, hello'suz en fazla 256, bir üyenin en fazla 16 bağlantısı, 32 MiB'a kadar çerçeve), veya ALPN `ansekai-peer/2` ile QUIC (her çağrı üyesinin adıyla ve ağ, ad ve bu TLS bağlantısından dışa verilen gizli bir değer üzerindeki Ed25519 imzasıyla başlar; ondan önce en çok 64 KiB ve 5 sn; çıkarılan bir üye bağlantısını kaybeder), veya `X-Ansekai-Ticket` ile HTTPS (`network/peers.cpp`).
- Katılım: yalnız main'de, adminin yaptığı bir kodla: bir kez, bir saat içinde, admin isterse tek bir adres için. Kodu kullanmak ve üyeyi yapmak tek bir transaction'dır. Kod main'in açık anahtarını taşır ve yeni sunucu onunla imzalanmamış hiçbir cevabı kabul etmez. Alınmış ya da kaldırılmış bir ad, kod ne olursa olsun reddedilir (`network_removed`); unutulan bir üyenin anahtarı hiçbir şeyi açmaz (`network_forgotten`). Admin katılan her sunucuyu duyar.
- Anahtarlar: bir üye ortak anahtarları, sırrının HMAC kanıtı ve anahtarının ağ, ad ve zaman üzerindeki imzasıyla ister (60 sn); yeni üye anahtarı eskisiyle imzalanmalı. `admin_remove` ve `admin_renew` ortak anahtarları yeniler, node'lar onları hemen alır.
- Hesapların kullanımı: her sunucu, hesapların onda ne kullandığını ötekilere bildirir; ScyllaDB üzerinden ya da ScyllaDB'si olmayan bir ağda main üzerinden (`POST /api/network/usage`, `usage/member_store.cpp`). Main üzerinden yalnız kendi anahtarı olan bir üye cevap alır, aynı anda tek çağrı ve dakikada 240, her birinde 500 satır. Main bir satırı yalnız, kendi oyun listesine göre o sunucuda oyunu olan bir hesap için tutar. Bir hesabın bir sunucudaki kullanımı saatte 20 dolar artabilir (`usage/brake.cpp`), bir hesap orada 1 TB tutabilir: üstü bekler, admin karar verene kadar kimseye yazılmaz ve kimseye söylenmez; bu karar kritik bir eylemdir. Bir kerede ne kadarının gelebileceği, sunucunun her şeyi ne zamana kadar söylediğine bağlıdır; bu, şimdiye ait ve hiç geri gitmeyen bir andır. Öncekinden azını söyleyen bir sunucu kimseye yer açmaz: limitler, fatura gibi, en büyük sayılarla sürer. Adminler bunu ve oyunu olmayan hesapların kullanımını bildiren bir sunucuyu duyar. Bir sunucu yalnız onda oyunu olan hesapları duyar ve imzaları kendisi doğrular; main'e inandığı şey, şimdi daha azını söyleyen bir sunucunun en büyük sayılarıdır, hesapların kuralları da zaten main'den gelir.
- ScyllaDB: giriş ve TLS (`ANSEKAI_SCYLLA_CA`). Her sunucu kullanım satırlarını üye anahtarıyla ağ, hesap, ay, sunucu ve sayılar üzerinde imzalar; fatura ve limitler yalnız doğru imzalı üye satırlarını sayar, sıfırın altında hiçbir şey, yenisinin yerindeki eski bir satır ve gelecekten bir satır sayılmaz (`usage/shared.cpp`). Aynı adla yeniden katılan bir sunucu sıfırdan sayar; önceki anahtarıyla yazılmış bir satır, yenisi bir şey söylediğinde artık bir şey söylemez.
- Adlar gerçek alan adı olmalı (`allowed_address`); `insecure_network` bunu yalnız geliştirici makinelerinde gevşetir.

### Gossip

SWIM benzeri UDP: her mesajda MAC (güncel veya eski gossip anahtarı), tekrar belleği, 60 sn zaman sapması sınırı ve format 2'de üye anahtarıyla imza var. Bilinmeyen üyeler veya değişen rol/bölge için sertifika gerekir; üyenin kendi build bilgisi yalnız kendisinden kabul edilir; "down" iddiası 30 sn içinde iki suçlayan ister; başkasının ilettiği "alive" üyenin kendi damgasını ister. Başka türdeki alanlar eksik sayılır ve okunamayan bir paket hiçbir şeyi bitirmez. Bir sunucu, ayakta olduğunu söylediği sayıyı yeniden başlatmanın ötesinde tutar, saati ne yaparsa yapsın (`network/ARCHITECTURE.md` bölüm 6).

Bir üyenin nerede olduğu yalnız kendi cevaplarından çıkar: DNS'ten gelen bir adrese ve imzalı bir paketin geldiği adrese, kullanılanın yanında yalnızca sorulur, her birine kendi numarasıyla; ve sadece tam o adresten, imzalı ve o numarayla gelen bir cevap sayılır. Önce adın götürdüğü adres, sonra kullanılan gelir; bir başkası ancak ikisi de cevap vermezse yerine geçer (`network/gossip.cpp` içindeki `try_address` ve `settle`). Firewall listesinde (`write_members`) adların götürdüğü adresler ve, adı başka yere götürürken üyenin cevap verdiği adresler bir gün boyunca durur: bir üye için bunlardan 4, adından gelen 8 adres, yalnız düz IP'ler, gelecekten hiçbir şey. Gossip anahtarının bir işaretini taşırlar, bu yüzden çıkarılan bir sunucu açık hiçbir şey bırakmaz.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Sahte node katılır | bir kez ve bir saat geçerli katılım kodu, yalnız main kabul eder, admine bildirim (`network/network.cpp`) |
| S | Yeni bir sunucuya main gibi davranan bir sunucu | kod main'in açık anahtarını taşır, sertifika ve bilet anahtarı onunla eşleşmeli (`join_main`) |
| S | Bir sunucunun adına uydurma kullanım | satırlar kendi sunucusunca imzalı (`usage/shared.cpp`) |
| T | Hesaplara kullanım uyduran, main'i bununla boğan ya da eski satırları yeniden gönderen bir üye | yalnız orada oyunu olan hesaplar, dolar cinsinden bir hız ve üstünde admin (`usage/brake.cpp`), aynı anda tek çağrı, eski bir satır yenisinin yerini hiç almaz, bir kez görülen yeniden ücretlendirilmez (`billing/steps.cpp`). Bekleyen kullanım, ancak geldiğinde fiyatı varsa ücretlendirilir (`counted::had_price`) |
| T | İletilen ya da tekrar gönderilen üye çağrısı | imzada alıcı ve bir kez kullanılan sayı (`rooms/network.cpp`); çalışmış olabilecek bir çağrı ancak ikinci seferinde bir şey yapmıyorsa yeniden gider, bir yolculuğun yazmaları, onlarla birlikte kaydedilen numaralar taşır ve home yeniden başlamış olsa da bir kez çalışır; cevabı kaybolan, sayan bir yazmayı başka kimse çalıştırmaz |
| D | Yavaş bir oyun, bir sunucuya giden yolculukları ve başlatmaları ötekilerden alır | yolculukları uzun süren oyunların kendilerine ait yerleri vardır, bir home'a 3; bir oyunun bir sunucuda aynı anda tek başlatması, world'lü başlatmalar ötekilerden ayrı; bir oyunun beklediği şey sunucu hakkında geri kalanlara bir şey söylemez |
| S | Sahte gossip | MAC + tekrar + imza + sertifika |
| S | Bir üyenin paketinin başka bir adresten yeniden gönderilmesi ya da paketlerinin aktarılması, onun adresi olmak veya firewall'a girmek için | adres kendine gelen bir ping'e cevap vermek zorundadır ve üye kendisinin cevap verdiği yerde kalır (`network/gossip.cpp`); ne gelirse gelsin saniyede en çok 8 adrese sorulur |
| S | Bir üyenin adı bir süre başka birine götürür | ona yalnızca sorulur ve cevap verecek anahtarı yoktur; üye cevap verdiği yerde kalır |
| E | Çıkarılan bir sunucu, başka bir üyenin adı altında firewall'da kalır | adresler yalnız cevap verdikleri gossip anahtarı altında sayılır ve anahtar giden her sunucuyla değişir |
| S | Sahte üye çağrısı | imzalı biletler, Ed25519 arayan imzası; TCP'de imzalı hello, QUIC'te çağrının başında yalnız tek bir bağlantıda geçen imza (`network/peers.cpp`, `webtransport/server.cpp` içindeki `take_hello`) |
| D | Üye portunda bir yabancı | TCP: 5 sn içinde hello, hello'suz 256 bağlantı; QUIC: 5 sn ve 64 KiB içinde imza, adres başına 256 bağlantı, Retry; ikisinde de bir üyenin çağrıları kuyruğun ve thread'lerin bir kısmını alır; QUIC'te çağrıları çalıştığından hızlı gönderen üye bekler |
| T | Değiştirilmiş node çağrısı | imza bilet metnini kapsar; peer çerçeveleri AEAD |
| R | Üye bir eylemi inkâr eder | imzalar üyeyi adlandırır |
| I | Node main sırlarını öğrenir | node yalnız `store_join`'in verdiğini tutar: sertifika, bilet açık anahtarı, üye sırrı, gossip anahtarı, sürümler için ağ anahtarı, ScyllaDB girişi, üye listesi |
| D | Ölü veya yalancı üye | üye başına devre kesici, en fazla 16 uçuşta çağrı, cevapsızlıktan sonra 10 sn "dinlenme" (`homes.cpp`); `down` 2 suçlayan ister |
| D | Takılan, hiç okumayan ya da göndermeyi hiç bırakmayan üye | bir çağrının bağlanması, yazması ve cevabı için tek bir süre, ilerlemeyen yazma 5 sn sonra biter; her taşımada en çok 32 MiB cevap (`network/sockets.cpp`, `http/collect.cpp`) |
| E | Node panele bir sayfa ya da betikle cevap verir | yalnız JSON, bir dosyanın baytları ve bir PNG geçer, `nosniff`, `sandbox`, node'un başlıkları ve yönlendirmeleri olmadan (`network/homes.cpp` içindeki `passed_on`) |
| I | Adminin çıkardığı bir sunucu | o andan sonra ona hiçbir çağrı, bilet ya da istemci gitmez, bağlantıları kapanır (`network/homes.cpp`, `network/peers.cpp`) |
| D | Yavaş veya takılı katılım | bekleyen oyun oluşturmalar 10 sn'de bir denenir, 2 dakika sonra bırakılır (`sweep_pending`) |
| E | Çalınmış üye sırrı | sır tek başına anahtar almaz, soru üye anahtarıyla da imzalanır; `admin_remove` ve `admin_renew` ortak anahtarları yeniler |
| D | Tek node'un uyarıları diğerlerini gömer | node başına 20 açık sorun, bir saatte 20 yeni sorun ve 20 bildirim, başlık hangi node'un konuştuğunu söyler (`site/alerts.cpp`) |
| D | Bir node'un derdi duyulmaz | olaylar main alana kadar bellekte bekler, node'un veritabanı yokken de main'in adı akılda tutulur (`site/alerts.cpp`) |
| D | Bir node rollout sırasında saçma cevap verir | yanlış türde alanlar yok sayılır, tek bir node diğerleri için hiçbir şeyi durdurmaz (`network/rollouts.cpp`) |
| E | Oda sunucusu home'a yalan söyler | beat'ler son beat'ten bu yana geçen süreyle kısıtlanır, geç kalanlar için on saniye odanın ömründe bir kez, bir oda bir beat'te bir kez ve kullanımı kaç kez söylenirse söylensin bir kez, loglar sınırlı, `home_batch` yalnız o oyunun açık odası olan üyelerden, modüller `kModules`'te, okumalar `kReadCalls`'ta, bir üye ve oyunun aynı anda tek yolculuğu, oyuncu verisinin değişiklikleri yalnız iyi bir anahtar ve değerle |

### Main hangi makine

Kopyadan geri gelen bir main'in veritabanı, adı ve anahtarları yerine geçtiği makineninkiyle ve açılmış bir kopyaya sahip herkesinkiyle aynıdır. Onları bir numara ayırır (`backend/src/office/`): daha yükseği kök anahtarla imzalı bir kağıt ister ve o anahtar hiçbir sunucuda değildir. Her üye en yüksek kağıdı saklar ve biletleri yalnızca ondaki anahtarla kabul eder. Bir main, port açmadan önce, dakikada bir ve her ücretten hemen önce diğerlerine sorar.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Eski bir kopya, bir node ya da bir üye anahtarı main gibi davranmak için kullanılır | kağıdı yalnız kök anahtar imzalar, içinde ağ, main'in adı ve yeni bir anahtar vardır; başka ağın, başka adın ya da daha düşük numaranın kağıdı hiçbir şeydir (`office/papers.cpp`) |
| S | Geri yüklemeden sonra eski bir kopyadaki bilet anahtarıyla verilen emirler | kağıdı bilen bir üye biletleri, tarayıcınınkileri de, onun anahtarıyla kontrol eder; gossip anahtarlarını taşıyan cevapta onun kanıtı vardır |
| S | Eski bir makine uyanır ya da yalnızca bağlantısı kopmuştur | bir şey açmadan önce ve dakikada bir sorar; daha yüksek bir kağıt onu kapatır, sonra 503 verir; işi, e-postası, ücreti ve emri yoktur |
| T | Main'in altına daha eski bir veritabanı konur ve ödenmiş haftalar yeniden alınır | veritabanının yanındaki bir dosya parayla ne olduğunu sayar; Paddle o zamandan beri her olayı ve ücreti söyleyene kadar ücretler bekler (`billing/catch_up.cpp`) |
| T | İki makine aynı diskin kopyalarıyla çalışır | her başlangıç öncekileri sayar, birbirini izlemeyen iki tanesini duyan üye ikisine de söyler: ikisi de ücret almaz |
| T | Main arayı kapatırken bir node başkalarının oyunlarını sahiplenir ya da hesap ve engel uydurur | yalnız kendi oyunları için konuşur, iki node'un sahiplendiği kimlik ya da anahtar kimsenindir, en çok 1000 oyun; geri gelen hesabın şifresi ve planı yoktur, bir engel ya da düşük limit admini bekler |
| E | Eski bir kopyanın bilet anahtarıyla imzalanmış uydurma bir sunucu, main geri gelirken ağa girer | yalnızca gossip'in bildiği bir ad anahtar almaz ve sözü sayılmaz; adminin bir koduyla katılır (`network/network.cpp`) |
| R | Geri yüklemeden önce cevap almamış bir ücret | asla kendiliğinden yeniden gönderilmez, admin onu Network sayfasında görür |
| I | Main'in kim olduğunu sormak | bir yabancı numarayı ve kağıdı öğrenir, kimin çıkarıldığı ağ anahtarı içindir |
| D | Main'i kapatmak ya da ücretlerini durdurmak için yalan söyleyen bir üye | sözler hiçbir şeyi kapatmaz, yalnız kağıt kapatır; yalan eksik bir evet sayılır, yarıdan fazlası gerekir ve adminler duyar |
| D | Kopyadan geldiğini söyleyip oyunlarını yavaş ya da sonu gelmeden anlatan, böylece main'in sürüm vermesini engelleyen bir üye | yalnızca dolu sayfalar ve hepsi için bir dakika; arada diğer üyelere yeniden sorulur (`office/round.cpp`) |
| T | Paddle'ın kopyadan çok önceki bir olayı ondan sonra gelir ya da hesabını henüz kimse bilmezken yeniden gelir | olaylar kopyadan dört gün öncesinden istenir; bu liste okunana kadar webhook 503 verir ve hiçbir şey alınmaz (`billing/catch_up.cpp`) |
| D | Bir yabancı uydurma kağıtlar gönderir | adres başına dakikada 30 soru, 16 KB, imzadan önce biçime bakılır |
| E | Yalnız eski makinede olanların listesi başkasından gelir | terminalde düz harfler, yalnız adı verilen satırlardaki hesaplar ve oyunlar, asla şifre ya da admin (`office/restore.cpp`) |

Diğer: Üye route'ları kendilerini gizlemek için asla 403, hep 404 döner. `POST /api/network/release/take` `from_main(request)` ile korunur.

---

## 4. Admin paneli

Parçalar: gizli yol, admin başlığı, TOTP, kilit açma, kritik işlerin kodu, kurulum sihirbazı, yalnız yerel kapılar.

- **Kurulum sihirbazı** (`POST /api/setup`, `site/site.cpp`): yalnız `is_local` (loopback ve frontend sırrı) olan istekte ve yalnız `setup_done = false` iken. `install.sh`'ın yeni bir sunucu için ürettiği `ANSEKAI_SETUP_TOKEN` ayarlıysa bu kod da gerekir (sabit zamanlı karşılaştırma): makinede bir hesabı olmak yetmez. Yazma `UPDATE ... WHERE setup_done = false RETURNING id` olduğundan yalnız bir kurulum kazanır. Kurulum admin yolunu üretir (`random_token(kAdminPathBytes)`).
- **Gizli admin yolu**: panel `X-Ansekai-Admin: <yol>` gönderir; `admin_of` bunu saklanan yolla sabit zamanlı karşılaştırır, sonra `is_admin` olan giriş yapmış kullanıcı ister; aksi halde route 404 `not_found` döner (`site::admin_of`). Tüm `/api/admin/*` route'ları buradan geçer.
- **TOTP**: her admin bir doğrulayıcı uygulaması ve kurtarma kodları kurmak zorundadır (ikinci adımı olmayan admin `admin_of`'tan hiçbir şey alamaz, yalnız kurulum route'ları `admin_before_second_step` kullanır; `auth/second_factor.cpp`, `/api/admin/second-factor/*`). Açıkken giriş ikinci adım bileti döndürür; bilet başına 5 deneme, 15 dakikada 10 yanlış kod; deneme kod karşılaştırılmadan önce alınır, adminin kendi tarayıcılarınınki başkalarınınkinden ayrı sayılır; TOTP adımı tek kullanımlık (`UPDATE ... WHERE totp_last_step < $2`); kurtarma kodları 16 karakterdir (64 rastgele bit), tek kullanımlıktır (`used_at IS NULL`) ve birinin kullanılması adminlere haber verilir. Açmak parolayı yeniden sorar (`check_password`), kapatmak ve yeni kurtarma kodları kritik işlerdir.
- **Kilit açma** (`site/critical.cpp`): giriş yapmış bir oturum, admin tarafının ne istediğinden başka hiçbir şey görmez. Parola, uygulamanın bir kodu (asla kurtarma kodu değil) ve admine postalanan bir kod onu 8 saatliğine açar (`sessions.admin_until`). Parola ve uygulamayla yapılan bir giriş 10 dakika boyunca ikisinin yerine geçer; Google üzerinden ya da yeni bir paroladan sonraki geçmez. Çıkış, kilitleme, yeni parola ve yeni e-posta onu bitirir.
- **Kritik işler**: tek bir tablo admin tarafının her POST route'unu ve kritik olup olmadığını yazar; sunucu, içinde olmayan bir route'la başlamaz. Kritik bir istek yalnız bir bilet ve onun koduyla çalışır (`X-Ansekai-Confirm`). Bilet için admin parolasını ve uygulamanın bir kodunu yeniden verir, sonra işin veritabanından okunan sözleriyle birlikte bir kod postalanır. Kod bu tek isteği açar: bilet metod, yol, gövde, hesap ve oturum üzerinden bir SHA-256 tutar. 10 dakika yaşar, 5 deneme alır, her deneme bir şey karşılaştırılmadan önce sayılır, bir kez çalışır ve yeni bir parola ya da e-postayla biter. İşten sonra her admine posta gider. Kritik olanlar: ağ (giren ve çıkan sunucular, anahtarlar, taşıma, dağıtımlar, ScyllaDB girişi), hesapların askıları ve planları, planlar ve fiyatları, ödemeler, kimin girebileceği ve kaydolabileceği, satıcı, uyarıların nereye gittiği, oyunların postaları ve sayıları, game jam'ler ve hediyeler, bir docs sayfasını silmek ve ikinci adımın kendisi. Metinler, resimler, olaylar, bakmak ve testler sıradan kalır.
- **`ansekai --admin-code`** en yeni açık bilet için yeni bir kod yazar. Sunucunun ayar dosyasını ister; onu okuyabilen zaten veritabanını da değiştirebilir.
- **Posta kutusu girişte değil, admin tarafında sorulur** (`auth/routes.cpp`, `site/critical.cpp`): giriş parolayı ve uygulamayı ister, admin tarafını açmak ayrıca postadaki kodu. Bozulan bir posta sunucusu, onu düzeltecek kişiyi dışarıda bırakmaz: posta sunucusu yoksa kod sunucunun log'unda durur, `--admin-code` da makinede bir kod yazar. Hiç e-posta vermemiş bir admin tarafı parola ve uygulamayla açar, bir e-posta olana kadar hiçbir kritik iş geçmez, vermek de parolayı ve uygulamanın bir kodunu ister.
- **Özel site ve node'lar**: izin verilmeyen her şeye 404 (`site::gate`).
- **`/metrics`** `is_local` veya env dosyasındaki bearer token ister (`metrics/metrics.cpp` `may_scrape`).

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Admin yolunu tahmin | 64 rastgele bit; sabit zamanlı karşılaştırma; uyumsuzlukta 404; ayrıca giriş ve `is_admin` |
| S | Çalınmış admin parolası | Argon2id, yanlış parolalar sayılır, her admin için zorunlu TOTP ikinci adımı; on yanlış kod ya da kullanılmış bir kurtarma kodu adminlere haber verilir; admin tarafı ayrıca posta kutusundan bir kod ister |
| S | Çalınmış admin oturumu | admin tarafını yalnız parola, uygulama ve posta kutusuyla açar; açık olanı bakar ve sıradan olanı değiştirir, her kritik iş üçünü yeniden sorar; yanlışlar girişten ayrı sayılır, 15 dakikada 10, onuncusu her admine postayla gider |
| T | Zararsız bir kodu alıp başka bir iş için kullanma | kod biletine, bilet tek bir isteğe aittir; postanın konusu ve metni ne yaptığını söyler, isteğin metinleri içinde tırnaklı, tek satır ve en çok 200 harftir |
| T | Soru ile kodu arasında bir şeyin değişmesi | bilet isteği sorulduğu haliyle tutar, başka bir gövde `confirm_changed` alır, postadan sonra başkası birini açıp kapattıysa ayarların ya da kurulumun kaydı da; planların değişikliği ayrıca hangi duruma göre karar verildiğini söyler (`revision`), yoksa `plans_changed` ve hiçbir şey yapılmaz |
| T | İlk cevabı kaybolduğu için kritik bir işin iki kez yapılması | bir bilet bir kez çalışır; aynı oturumun yeniden gönderilen aynı isteği daha önce gönderildiğini duyar (`confirm_done`), başka her istek `code_expired` |
| E | Admin tarafında kimsenin karar vermediği yeni bir route | sunucu başlarken tablosunu route'larıyla karşılaştırır ve route'un adıyla biter (`critical::check_routes`) |
| R | Adminin bir işi inkâr etmesi | her admin, sözleri, hesabı, adresi ve zamanı içeren bir posta alır, aynısı log'dadır |
| T | Admin'e siteler arası istek | JSON içerik tipi şart; `Origin` kontrolü; `SameSite` çerezler |
| E | İkinci admin oluşturma | `create_admin` yalnız kurulumdan erişilir |
| E | Makinenin başka bir kullanıcısının kurulum yapması | `install.sh`'ın kurulum kodu (onsuz `wrong_setup_token`), yalnız root'un ve sunucunun okuduğu bir dosyada |
| E | Dışarıdan yerel kurulum | `is_local` loopback ve frontend sırrı ister; başlık ileten proxy bunu taklit edemez (`site::is_local` yorumu) |
| I | Ayar sızıntısı | sırlar herkese açık ayar JSON'unda yok; `good_webhook` diğer host'lara sunucu taraflı istekleri keser; `web_address`, `github_repo`, `version_api` giden URL'leri sınırlar (https, bilinen host'lar) |
| D | Çok sayıda admin çağrısı | site ile aynı IP başına sınır |
| E | Admin tarafına ulaşma | gizli yol, giriş, her admin'in kurduğu ikinci adım ve postayla gelen kodla kilit açma |
| D | Adminin posta kutusunu doldurma | kilit açma ve kritik işler toplam on dakikada beş kod; parola ve uygulama postadan önce gelir |

---

## 5. Oyuncuya dönük yüzey

### Kimlik modeli

- **Oyun API anahtarı** (`X-Ansekai-Key` veya `key`) tasarım gereği açıktır (CORS bilerek açık). Yalnız oyunu seçer (`players::request_access`).
- **Oyuncu token'ı** oyuncuyu kanıtlar. Token tipleri tam kontrol edilir (`alg: none` yok, `CRYPTO_memcmp` ile HMAC, Ed25519, PASETO ön-kodlama); `iss` = `ansekai`, `aud` = oyun id, `exp`. İmzalı token'ın bir oturum satırı da olmalı ve satır birleşimi oyun id'sini içerir (`players/ARCHITECTURE.md`).
- **Biletler**: oda bileti tek kullanımlık, 60 sn, onu üreten sunucunun belleğinde (`rooms/ARCHITECTURE.md`). Depolama linki, `id.expires.etag.access` metninin oyunun token sırrıyla HMAC-SHA256'sıdır, en fazla 7 gün. World yükleme bileti `world.<user>.<game>.<until>.<hmac>` veya amacı `world_upload` olan üye biletidir.
- **Linkler** (TCP/UDP üzerinde Self paketi): oturum anahtarı = HKDF(KEM sırrı, tuz = TLS anahtarı); `config.insecure_link` olmadıkça yalnız TLS üzerinden; AEAD etiketi tekrar penceresinden önce kontrol edilir; hatada cevap yok; UDP yükseltmesi 3x kuralı ve problarla sınırlı; 200000 oturum, oyun başına 20000, adres başına 512, paketi gelmeyen 30 sn sonra gider; bir oturumun sonrası için tuttuğu şey hem biri hem hepsi için baytla sınırlı (`link/ARCHITECTURE.md`).
- **WebTransport**: TLS 1.3, ALPN `h3`, adrese bağlı Retry tokenları, adres başına 256 bağlantı, bir bağlantının paketleri yalnız açıldığı adresten, `kMaxSessions`; oda biletleri `rooms::socket_accept` ile, modül anahtarları `players::socket_accept` ile (`webtransport/ARCHITECTURE.md`).

### Kapı (gate)

Her istemci route'u `request_access` sonra `check_gate` çağırır (`players/routes.cpp` `refused`), şu sırayla: oyun durdurulmuş (403 `game_stopped`), SDK kapalı (403 `sdk_disabled`), motor SDK'sı kapalı (403 `sdk_off`), `auth` ve `data` dışında aşım limiti (403 `overage_limit`), yanlış bağlantı modu (403 `wrong_connection`), sonra `limits`'ten oyun-ve-modül başına IP politikası (`backend/src/limits`).

`src/limits` ayrıntıları: izin ve engel listeleri (CIDR, liste başına en fazla 100), en fazla 10 kural, 7 güne kadar pencere, 30 güne kadar engel süresi, 1.000.000'a kadar istek; IP başına veya genel kapsam; IPv6 /64 başına sayılır; izin/engel listeleri kurallara üstündür; 16 parçada (shard) her biri en fazla 200.000 sayaç, eskiler önce atılır, engelli anahtarlar seli atlatır; rastgele tohum anahtarların tek bir parçaya yöneltilmesini önler (`limits/ARCHITECTURE.md`). Sayaçlar bellekte tutulur. Kurallar oyun ve modül başına oyun sahibi tarafından panelde ayarlanır. Ayrı sabit bir sınır, register'ı, upgrade'i ve kod gönderen route'ları oyun ve IP başına saatte 100 e-posta cevabıyla korur (`players/routes.cpp` `kEmailChecks`), kod gönderenleri ayrıca IPv6 hattı başına 300 ile (`kCodesOfLine`). Oyuncuların yanlış parolaları, sahibinin kuralları olsun olmasın her oyunda sayılır: oyuncu ve adres başına 15 dakikada 10, her yerden 50 olduktan sonra adres başına 3, oyun ve adres başına 50 (`check_password`). İş ayrıca havuzlarla sınırlıdır: bir oyunun her adresinin HTTP'de ve link'te 64 kuyruklu işlik bir şeridi vardır; oyunun bütün şeritleri kuyruğun çeyreğini ve thread'lerin yarısını paylaşır (`http/ARCHITECTURE.md`, `link/ARCHITECTURE.md`).

### Route tablosu

Açıklama: **Key** = geçerli `X-Ansekai-Key`. **Token** = geçerli oyuncu oturumu (`session_player`). **Gate** = yukarıdaki `check_gate`, modülün `limits` politikası dahil. "Panel" = oyunun giriş yapmış sahibi (`panel_game` veya `games::find_game`; sahibi olmayan 404 `game_not_found` alır).

#### Oyuncu route'ları (`players::add_client_route`: CPU kapsamı, açık CORS)

| Route | Kim çağırabilir | Auth kontrolü | Limit |
|---|---|---|---|
| `POST /api/players/register` | oyun anahtarı olan herkes | Key, Gate; gövde JSON | Gate; game+IP başına saatte 100 e-posta cevabı; Argon2 slot havuzu |
| `POST /api/players/login` | aynı | Key, Gate; parola 8-128; bilinmeyen e-postada sahte özet | Gate; oyuncu ve adres başına yanlış parola; Argon2 havuzu |
| `POST /api/players/guest` | aynı | Key, Gate | Gate; boşta misafirler sahip ayarıyla temizlenir |
| `POST /api/players/google` | aynı | Key, Gate; `kid`'li RS256, issuer, audience, süre, `email_verified`, token en fazla 4096, bir token bir kez giriş yapar (2 dk boyunca yeniden) | Gate |
| `POST /api/players/upgrade` | girişli misafir | Key, Gate, bearer token | Gate; saatte 100 e-posta cevabı |
| `POST /api/players/forgot` | oyun anahtarı olan herkes | Key, Gate; her adres için aynı bilet | Gate; saatte 100 e-posta cevabı; oyuncu ve adres başına mailler (bölüm 12) |
| `POST /api/players/reset` | bir biletin ve kodunun sahibi | Key, Gate; bilet başına 5 deneme; parola 8-128 | Gate; Argon2 havuzu yalnız doğru bir koddan sonra |
| `POST /api/players/verify`, `email`, `confirm` | oyuncu | Key, Gate, Token; `email` parolayı, adres kanıtlanmışsa onun kodunu da ister | Gate; saatte 100 e-posta cevabı; girişteki gibi yanlış parolalar |
| `POST /api/players/logout`, `GET /api/players/me` | oyuncu | Key, Token | Gate (token çağrıları) |
| `POST /api/link/session` | anahtarı olan herkes (TLS) | Key, Gate; insecure_link yoksa `tls_required` | 200000 oturum, oyun başına 20000, adres başına 512 |
| `GET /api/link/webtransport` | herkes | yok (açık bağlantı bilgisi) | site sınırı oyun yollarına uygulanmaz |
| `GET /api/network/ping` | herkes | yok | guard dışında yok |
| `GET /api/network/home` | anahtarı olan herkes | yalnız Key araması | guard dışında yok |
| `POST /api/data/get,list,set,delete,increment` | oyuncu | Key (modül `data`), Token, anahtar başına Access kuralları, anahtar/değer kontrolleri (`valid_key`, `storable`) | Gate; değer sınırları |
| `POST /api/cache/get,set,delete,increment` | oyuncu | Key (`cache`), Token; paylaşılan anahtarlar salt okunur (403 `read_only_key`) | Gate; 12 KB değer, TTL en fazla 30 gün |
| `POST /api/realtime/get,list,set,delete,sync` | oyuncu | Key (`realtime`), Token; `Server` yolları yok gibi görünür (404); yazma `Shared` ister; mühürlü imleçler | Gate; boyut 4096; plan depolama (403 `storage_full`) |
| `POST /api/plugins/call` | oyuncu, açık rpc için herkes | Key (`plugins`), `call_access`, açık olmayan rpc için Token, sonra Gate | Gate; sandbox limitleri (bölüm 6) |
| `POST /api/storage/info,list,url,update,delete` | oyuncu | Key (`storage`), Token (`session_of`), `readable` / `not_your_file` ile sahiplik | Gate; plan limitleri |
| `POST /api/storage/upload` (akış) | oyuncu | Key, Token, Gate, `valid_content_type`, plana karşı boyut | plan alanı, disk rezervasyonu, en çok 2^48 boyut, söylediğinden fazla bayt yok, 12 saat, 1 günlük çöp satırı |
| `GET /api/storage/file` (akış) | imzalı link sahibi, veya key ile token, veya panel | HMAC link (sabit zamanlı, en fazla 7 gün) sonra Gate; aksi halde `readable` | linkler için de Gate |
| `GET /api/content` | anahtarı olan herkes | Key (`content`), Gate | Gate |
| `POST /api/rooms/join,current,match,cancel,create,list,regions` | oyuncu | Key (`rooms`), Token (`session_player`), Gate; ayarlıysa `tls_required` | eşleşme 120 sn bekleme; oda limitleri (bölüm 7) |
| `POST /api/rooms/link` | oda bileti sahibi | tek kullanımlık 60 sn bilet, TLS | bilet ömrü |
| Link ve WebTransport mesajları | oturum sahibi | AEAD oturum / bilet, sonra `players::link_call` / `socket_message` aynı Gate'i uygular | link: oturum başına 256 bekleyen (64 KB, 10 sn), 320 saklı cevap (128 KB); WebTransport: oturum başına 256 çağrı ve 4 MiB |

#### Panel route aileleri (giriş yapmış sahip; admin route'ları ayrıca gizli yol ister)

| Route ailesi | Kim çağırabilir | Auth kontrolü | Limit |
|---|---|---|---|
| `/api/auth/*`, `/api/account/*` | herkes (kayıt, giriş, sıfırlama) / girişli kullanıcı | kod ve parola kontrolleri, `is_json`; Google state çerezi; e-postasını taşıyan bir admin uygulamanın bir kodunu da verir | IP başına `auth_limit` 30/dk; e-posta başına posta, hesap başına yanlış parola, adres başına kayıt |
| `/api/games`, `/api/game`, `/api/game/*` (modüller, limitler, sdk'lar, tokenlar, oyuncular, plugin'ler, loop'lar, odalar, world'ler, data, cache, storage, content, usage, metrics) | oyun sahibi | `request_user` + sahiplik; `refuse_held`; kilitli oyun 423; sahibi olmayan 404 | IP başına `site_limit` 3000/dk |
| `/api/deploy-keys*` | sahip (yalnız çerez oturumu) | bir anahtar asla anahtar yönetemez | site sınırı |
| `/api/game/mail*` | sahibin kendisi | giriş ve sahiplik, deploy anahtarı ve program değil; node'da bir insanın bileti | sahip başına: saatte 60 değişiklik ve 10 deneme, dakikada 240 tasarım, QR kodlu 60 önizleme, 120 bakış ve 600 resim, 10 dakikada 120 kaydedilen şablon |
| `GET /api/mail/ready`, `POST /api/mail/limit`, `/api/mail/testers*` | giriş yapmış kullanıcı, kendi hesabı için | `request_user`, program giremez; oyun bu hesabın olmalı | 10 test kullanıcısı, günde 10 davet, bir adrese bütün hesaplardan günde bir |
| `/api/deploy/whoami` ve 26 `kRoutes` | deploy anahtarı | anahtar özeti, kapsam read/write/publish/delete, oyun id; node'da ve banlı sahip için reddedilir (`auth/deploy_keys.cpp`) | route kapsamı |
| `/api/billing*` | sahip | giriş, ödemeler açık, şartlar, aralıklar, oyun sahipliği | hesap başına saatte: 10 bakiye yükleme, 20 checkout, 20 müşteri sayfası, reddedilen tahsilat için 3 yeniden deneme |
| `GET /api/costs` | giriş yapmış kullanıcı | `request_user`; sadece hesabın oyunları; kendi listesindeki bir ay; node'a üye biletiyle sorulur ve sadece kendinde yaşayan oyunlar için konuşur | hesap başına dakikada 60 |
| `GET /api/jam`, `/api/jam/logo`, `/api/jams/shown` | herkes | yok; bir jam'in ne verdiğini ve insan alıp almadığını söyler, kodunu asla; bir jam'in sayfası kaç kişinin katıldığını söyler, sadece bir sayı, kim oldukları asla; logo sadece resim olarak gider (`nosniff`, hiçbir şey çalıştırmayan bir politika) | adres başına dakikada 1200, üçü için tek sayaç |
| `GET /api/jams`, `POST /api/jams/join`, `POST /api/jams/game` | giriş yapmış kullanıcı | `request_user`; askıdaki hesap katılamaz ve oyun taşıyamaz; sadece kendi oyunları kendi jam'lerinin yerine girer, hesabın satırı tutularak, ve plana asla yerinden fazla oyun gelmez; tek giriş yolu koddur ve sabit zamanda karşılaştırılır, linki herkese açık olabilir, bu yüzden kaç kişinin gireceğini yer sayısı söyler; kişilik yerler satır tutularak alınır ve kodla açılan hesap yerini aynı transaction'da alır, ön kayıt açıkken de | katılma ve oyun taşıma: hesap başına dakikada 10'ar |
| `/api/admin/jams*` | admin | `admin_of` (başkasına 404); itch.io adresleri bir şey çekilmeden önce jam'in adına indirilir; logo en çok 400 KB'tır ve türü baytlarından anlaşılır; bir hediye en çok 24 aylık ücretli bir plan ya da kişi başına en çok 1000 dolardır, sadece jam'de olan ve yasaklı olmayanlara, her birine bir kez gider, aynısı bir dakika içinde ikinci kez kabul edilmez | arama: dakikada 20 |
| `/api/admin/mail*` | admin | `admin_of` (diğerlerine 404); anahtar ancak aynı ayarlarla yapılan bir kontrol geri dönünce açılır; bir geliştiriciye verilen sayı Amazon'un aldığını geçmez | site limiti |
| `GET /api/billing/link` | Paddle'ın bir ödeme bağlantısını elinde tutan herkes | ödemeler açık; yalnız doğru biçimde bir id; yalnız çalışan ortamda bu sitenin bir işlemi, bir tarayıcının bizim olmayan bir müşteri için yaptığı reddedilir; durumu, checkout'un herkese açık token'ını ve hesabı e-postasının ilk harfiyle söyler | adres başına dakikada 10, bütün yabancılar birlikte 30, sonra her hat için bir tane olmak üzere 30 daha, aboneliği olan bir hesap için ayrı bir sayaç, aynı anda 2 istek Paddle'ı bekler |
| `/api/billing/paddle` | yalnız Paddle | `ts:rawbody` üzerinde HMAC-SHA256, sabit zamanlı, 300 sn pencere | imza dışında yok |
| `GET /api/admin/state`, `POST /api/admin/unlock`, `/unlock/code`, `/lock` | oturumu admin tarafını açmamış admin | `admin_before_unlock` (gizli yol + giriş + `is_admin` + TOTP) yoksa 404; durum yalnız ne verileceğini söyler, e-postanın yalnız ilk harfini | açma için `auth_limit`; bir admin için 15 dakikada 10 yanlış, bilet başına 5 deneme, 10 dakikada 5 posta |
| `POST /api/admin/confirm` | tarafı açık admin | `admin_of`; parola ve uygulama, tablodaki kritik bir yol ve sözleri kurulabilen bir gövde için | açmadaki gibi |
| `/api/admin/plans*` | admin | `admin_of`; yapmak, kaydetmek, satışa açmak ve silmek kritiktir ve `revision` taşır; her limitin bir aralığı vardır (`auth::check_limits` ve tabloda bir CHECK); her yeni kod Paddle'a sorulur | en çok 8 plan; aynı anda 3 istek Paddle'ı bekler |
| `/api/admin/*`, `/api/setup` | admin / yerel kurulum | `admin_of` (gizli yol + giriş + `is_admin` + TOTP + açık oturum) yoksa 404, kritik olanlar ayrıca onaylı bir bilet; kurulum: `is_local`, bir kez, kurulum kodu | site sınırı |
| `/api/plan-requests` | sahip | giriş; yalnız satılan ve hesabınkinden pahalı bir planı alır; admin route'ları yukarıdaki gibidir, onaylamak kritiktir | site sınırı |
| `/api/oauth/*`, `/oauth/*`, `/mcp` | bölüm 10'a bakın | | |
| `/mcp/docs` | site herkese açıksa herkes | yok, `Authorization` başlığı okunmaz | bir adresten dakikada 60 çağrı (IPv6'da /64 başına), 16 KB gövde, 500 baytlık bir soru |
| `/api/game/ticket`, `/api/regions` | sahip / giriş yapmış kullanıcı | giriş ve sahiplik; bölgeler, yeni oyun kabul eden bir sunucusu olanlardır | site sınırı |
| `POST /api/admin/network/games` | admin, yalnız main'de | `admin_of`, kritik; ağın bir sunucusu ve bir evet ya da hayır. Kodun sözleri, yeni oyunların o zaman nereye gideceğini söyler | site sınırı |
| `/metrics` | yerel panel veya scraper | `is_local` veya bearer token | yok |
| `/api/health`, `/api/site*`, `/api/docs*` | herkes | yok | `/api/site` site sınırından muaf |
| `GET, POST /api/mail/choices` | bir mailin altındaki linkin sahibi, node'da da | linkin sunucuca kilitlenmiş anahtarı | bir link için dakikada 30 basış |
| `GET, POST /api/mail/tester` | bir davetteki ya da test mailindeki linki elinde tutan | linkin sunucunun yaptığı anahtarı; açmak hiçbir şeyi değiştirmez | bir link için dakikada 30 basış |

#### Üye route'ları (diğer herkese 404)

| Route | Kim çağırabilir | Auth kontrolü |
|---|---|---|
| `POST /api/network/join` | yeni üye, yalnız main'de (node 404 cevaplar) | katılım kodu (hash'i, kullanılmamış, bir saatten genç, bu ad için), ad, bölge, format, üye anahtarı, alınmamış, kaldırılmamış; yeni oyun kabul edip etmediği bir evet ya da hayırdır, admin sonra değiştirir |
| `POST /api/network/mail/send`, `/api/network/mail/name` | bir üye, yalnız main'de | üye bileti; yalnız bu üyede yaşayan bir oyun için. Main sahibi, planı, adresi ve bütün limitleri kendi veritabanından okur |
| `POST /api/network/key`, `/rekey` | üye | üye sırrıyla HMAC kanıtı ve üye anahtarının imzası; yeni anahtar eskisiyle imzalı; `/rekey` bilet ister |
| `POST /api/network/update` | main'den node'a | bilet |
| `GET /api/network/release`, `/release/package` | üyeler | `X-Ansekai-Network-Key`; katı paket adı regex'i |
| `POST /api/network/release/take`, `GET .../take` | yalnız main | `from_main`, bilet ("-","-") |
| `POST /api/network/games`, `/games/drop`, `/games/stop`, `/users` | main'den node'a | amacı `create`/`drop`/`stop`/`user` olan `t3` üye bileti; rol `node` olmalı; bir hesapla gelen planın her sayısının bir aralığı vardır (`auth::check_limits`) |
| `GET /api/network/costs` | main'den node'a | amacı `costs` olan `t3` üye bileti; sadece biletteki hesap için cevap verir |
| `POST /api/network/rooms/batch,start,beat,home,join,add,close,changed` | üyeler | `rooms::network::caller` (bu alıcı için, bir kez geçerli imza), oda sahiplik kontrolleri |
| `POST /api/network/data/take,apply` | üyeler | `caller`; oyun için token, değişiklik sırası, süre |
| `POST /api/network/worlds/piece` | üyeler | `caller`; üyenin o world'ün odası olmalı |
| `GET /api/network/numbers`, `/databases` | main | bilet (user ve game `-`), rol `node` olmalı |
| `GET /api/network/metrics` | main | (`metrics/metrics.cpp` `member_metrics`) |
| `POST /api/network/alert` | node'lar | `rooms::network::caller`; 20 açık sorun, bir saatte 20 yeni sorun ve 20 bildirim |

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Sahte oyuncu token'ı | tam başlık metni, sabit zamanlı HMAC, imza kontrolleri, oyuna bağlı oturum satırı |
| S | API anahtarı kötüye kullanımı | anahtar açık; gerçek güç token ister; kapı sırası ucuz kontrolleri öne alır |
| S | Oyuncuların parolalarını tahmin etmek ya da sızmış bir listeyi tek adresten denemek | her oyunda oyuncu ve adres başına yanlış parola sayılır (`limits::Guesses`) |
| S | Bir logdan ya da cihazdan kopyalanmış Google token'ı | bir token bir oyunda bir kez giriş yapar (`google_tokens_used`), yalnız 2 dakika boyunca yeniden |
| T | Self paketlerinin tekrarı | yön baytlı sayaç nonce'u, etiketten sonra 64 bitlik tekrar penceresi |
| R | Oyuncu eylemi inkâr eder | plugin ve oda logları (yalnız sahip) |
| I | Başka oyuncuların verisinin varlığı | özel veri ve dosyalar 404 döner |
| I | Unutulan parola ile sorulan, hangi e-postaların oyuncusu olduğu | her adres için aynı bilet ve aynı cevaplar (`players/codes.cpp`) |
| I | Yüklenen dosya tarayıcıda script çalıştırır | `shown_inline` yalnız güvenli tipler; `Content-Security-Policy: sandbox`, `nosniff` |
| D | Kayıt/giriş seli | adil paylı Argon2 havuzu, Gate, e-posta sınırı, yanlış parolaların özetten önce reddi, guard nft |
| D | Çok sayıda oturum | 200000'in 20000'i bir oyunun, 512'si bir adresin; hiç paket göndermeyen 30 sn sonra gider (`link/sessions.cpp`) |
| D | Tek adresten çok bağlantı | her portta aynı anda 256 (`ANSEKAI_ADDRESS_LIMIT`), bir IPv6 /64'ü tek adres sayılır, hepsi için dosya tanımlayıcılarının %80'i, yarısı HTTP'nin yarısı link'in (`core/places.cpp`) |
| D | Çok derine inen JSON | iç içe en çok 64 liste ve nesne, metin değer olmadan önce sayılır (`core/json.cpp`); `/mcp`'ye giden bir çağrının `id`'si bir metin, bir sayı ya da null'dır |
| D | Yarım bir QUIC el sıkışması ya da hâlâ paket alan kapanmış bir bağlantı | el sıkışma 15 sn içinde biter; istemcinin kapattığı bir bağlantı tuttuğu her şeyle hemen gider (`webtransport/server.cpp`) |
| D | Link portlarına çöp | sessizce atılır; 16 KiB üstü TCP çerçevesi bağlantıyı kapatır; sessiz bağlantılar 30 sn sonra kapanır |
| D | Yavaş gönderen ya da hiç göndermeyen istemciler | bir istek 30 sn içinde tamamlanır, bir yükleme 60 sn sessiz kalamaz ve beş dakikadan sonra saniyede en az 16 KB getirir; bir şey söylemeyen WebSocket 30 sn sonra ping alır, 90 sn cevapsız kalınca kapanır (`ANSEKAI_SOCKET_QUIET`); TCP keep-alive (`http/server.cpp`) |
| D | İsteyip hiçbir şey okumayan istemciler | 2 dakika bir bayt okumayan kapanır, cevap sonuncuysa 30 sn; bir thread'in indirmelerinin bekleyen baytları 8 MB'ı paylaşır (`limit_writes`), bir thread'in istemcileri 32 MB'ı aşınca en çok tutanlar gider (`http/server.cpp` içindeki `make_room`), QUIC'te hepsi 512 MB'ı aşınca (`webtransport/server.cpp` içindeki `let_heaviest_go`) |
| D | Tek adresin ya da oyunun yavaş istekleri | her adres 64 bekleyen istekle kendi sırasındadır; bir oyunun istekleri, soketlerindeki ve odalarındaki çağrılar kuyruğun çeyreğini ve thread'lerin yarısını paylaşır, kontrol edilmiş bir anahtar taşımayan istek adresine sayılır (`lane_of`, `core/thread_pool.cpp`) |
| E | Oyuncu sahip route'u çağırır | sahip route'ları çerezli kullanıcı ister; anahtar ve tokenlar onlarla eşleşmez |
| E | Hız-limit anahtarı çakışması | `Limiter`'a geçirilen `owner` |

---

## 6. Luau ve Kumi plugin sandbox'ı

Sahiplerin kodu (plugin, loop, oda şablonları) ana kod çalıştırma riskidir. Kumi grafikleri yalnız veridir: sunucu grafiği hiç çalıştırmaz ve okumaz; yalnız üretilen Luau çalışır (`kumi/ARCHITECTURE.md`, grafik en fazla 512 KiB).

### Sandbox ne yapar

- Luau (yerel kod değil): her çalıştırma için özel ayırıcıyla `lua_newstate` (`plugins/vm.cpp`), `luaL_sandbox`, `luaL_sandboxthread`, `debug` kaldırılmış, `ansekai` API tabloları elle salt okunur yapılmış, zaman için `interrupt` kancası. Bytecode yalnız `compile`'dan geldiyse güvenilir; yabancı baytlar asla yüklenmemeli.
- Her çalıştırmada taze sandbox (rpc, hook, job): makine kapsam sonunda kapanır (`Machine`). Loop'lar ve odalar adımlar arasında makineyi canlı tutar (`LoopMachine`), yani tasarım gereği durum tutarlar, 8 yerine 16 MiB ile.
- Çalıştırma başına tek işlem: `execute` bir `Transaction` açar; yalnız `Done` sonucu commit eder. `Failed`, `TimedOut`, `OutOfMemory`, `Crashed` ve deneme çalıştırmaları geri alınır, tutulan realtime değişiklikleri onlarla birlikte atılır (`plugins/ARCHITECTURE.md`). Kodun üst kısmında veritabanı erişimi yoktur.
- Panel kaydet ve test: girişli sahip, UUID, oyunun sahibi, plugin oyuna ait.

### Limitler (`plugins/vm.cpp`, `plugins/ARCHITECTURE.md`)

| Limit | Değer |
|---|---|
| Bellek | çalıştırma başına 8 MiB, loop makinesi başına 16 MiB (Luau ve fizik birlikte) |
| Kod süresi | 100 ms (sunucu çağrısı bekleme süresi geri eklenir); duvar saati 5 sn; loop adımı 1 sn, `leave` ya da `stop` 5 sn. Luau kütüphanesinin kendi uzun döngüleri olan fonksiyonları da saate bakar (`cmake/luau-time.cmake`), JSON'a ya da bir odanın durumuna çevrilen her tablo da |
| Veritabanı | tek ifade bir çalıştırmada 3 sn, bir adımda 1 sn; başka bir çalıştırmanın tuttuğu satır için 1 sn; `leave` ya da `stop` içinde 4 sn, uzak bir odanın yazmaları için 4,5 sn (`run_limits`, `step_limits`, `write_limits`) |
| Sunucu API çağrıları | çalıştırma başına 100, loop adımı başına 50 |
| Loglar | 20 satır, her biri 500 bayt |
| Sonuç / tablo derinliği | 64 KiB / 32 |
| Kaynak boyutu | 64 KiB; oyun başına 50 plugin; plugin başına 256 rpc ve 64 job; job aralığı 60 sn ile 30 gün |
| Oda gönderimleri | adım başına 1000 mesaj ve 4 MiB |
| Hook ve job havuzu | 8 thread, kuyruk 8192; bir oyuna 2 thread, 256 bekleyen hook ve 256 bekleyen job |
| Derlenmiş kod | bütün oyunlar için birlikte 128 MB, en uzun süre kullanılmayan önce gider (`plugins::compiled`) |
| Fizik | makine başına 4 world, world başına 4096 gövde, adım 0,25 sn'de kesilir, adım başına 1024 temas; bir adım kodun süresiyle, bir odanınki 200 ms sonra biter (`plugins/physics_step.hpp`); çiftlerini almış bir 2B dünya o adımda daha fazlasını aramaz ve hızlı bir cisim adımın süresiyle bakmayı bırakır (`cmake/box2d-pairs.cmake`, `cmake/box2d-hits.cmake`); cisimlerin, bölümlerin ve mesh'lerin ağaçları Jolt'un dizilerinin içinde kalır (`cmake/jolt-trees.cmake`) |
| Hatalı job | sıradaki turuna kadar yeniden denenmez (`next_run` önce ilerletilir) |

İstemcilere hatalar: `Failed` plugin'in koduyla 422, `TimedOut` 500 `plugin_timeout`, `OutOfMemory` 500 `plugin_out_of_memory`, diğerleri ayrıntısız 500 `plugin_error`; ayrıntılar yalnız sahibin loglarına gider, 2000 baytı. Oyuncu id'leri veritabanında kontrol edilir (`player_argument`); kimlik olmayan bir metin kimseyi bulmaz (`db::id`). Fizik seçenekleri sonlu ve aralıkta olmalı; metatable'lar kod çalıştıramasın diye ham okuma (`lua_rawgetfield`).

### Testler

`backend/tests/fuzz/luau_fuzz.cpp` (sandbox üzerinden düşmanca Luau), `backend/tests/fuzz/physics_fuzz.cpp`, `backend/tests/code_test.cpp` (kütüphane, gövdeler ve adımlar zamanında biter), `backend/tests/crashes_test.cpp`.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Kod başka oyuncu gibi davranır | `player_argument` id ve oyunu kontrol eder; arayanın `GameAccess`'i zaten kontrol edilmiş |
| T | Kod başka oyunları bozar | çalıştırma başına tek oyun id'si; hatada Transaction geri alır |
| T | Metatable hileleri, global değişimi | salt okunur API, ham okumalar, sandbox'lı globaller |
| I | Oyunu dışına okuma | veritabanı erişimi yalnız API üzerinden |
| I | Kod bir oyuncunun adresini öğrenir ya da herkese yazar | `ansekai.mail.send` bir oyuncuyu adlandırır, yalnız o oyuncunun kanıtladığı bir adrese, bir hayırdan sonra asla (bölüm 12) |
| D | Sonsuz döngü veya bellek bombası | kütüphanenin fonksiyonlarının içinde de çalışan interrupt kancası ve ayırıcı limiti; dolu bir makine diğerleri gibi kapanır |
| D | Sunucunun birlikte öldüğü kod | ölüm anında yazılır (`core/crashes.cpp`): bir gün içinde iki kez birlikte öldüğü oyunun kodu, oyun neyi değiştirirse değiştirsin, o sunucuda bir gün ve her tekrarında daha uzun dinlenir; üç ölümlü bir hesap bütün oyunlarıyla dinlenir. Başka bir oyun bunun bedelini ödemez, loop'ları kendiliğinden geri gelir, adminler her ölümü bir kez duyar ve bir dinlenmeyi kaldırabilir |
| D | Tek oyunun kuyruk seli | bir oyunun 256 bekleyen hook'u ve 256 bekleyen job'u, kendi şeritlerinde; dolunca veya kullanım limitini aşınca atılır |
| D | Birbirini bekleyen çalıştırmalar herkesin thread'lerini tutar | bir satırı bekleme bir saniye sonra biter ve çalıştırmayı geri alır, süresi dolan çalıştırma yeni çağrı başlatmaz, bir oyuna 8 arka plan thread'inin 2'si |
| D | Tek oyunun adımları loop ya da oda thread'lerini alır | bir oyunun thread'leri bir saniyede tuttuğu zaman sınırlıdır, beklemeler dahil (`core::Allowance`): loop'lar için planının kod süresinin on katı, odalar için `room_budget_ms`; loop'ların 4 thread'inin 2'si, odaların 8 thread'inin 4'ü; bir saniyedir sıra almayan loop ya da oda, oyununun yoğun olanlarının önüne geçer |
| D | Çok sayıda yayımlanmış sürüm belleği doldurur | plugin, loop ve odaların kodu için baytları sayan tek önbellek |
| D | Çok sayıda küçük job | plugin başına 64, en az 60 sn |
| D | Sonsuz ad kaydeden bir plugin | 256 rpc, yayımlanmadan önce kodun üst kısmı çalışırken sayılır |
| E | Host'a kaçış | Luau VM, API'de `os.execute`/io yok, `debug` kaldırılmış |
| E | Yabancı bytecode | yalnız `compile` çıktısı yüklenir |

---

## 7. Odalar, sync ve world hile koruması

### Odalar neye güvenir

- **Home ve oda sunucusu**: odalar home'dan başka bir üyede çalışabilir. Üyeler yalnız imzalarla birbirine güvenir (bölüm 3). Home, beat sayılarını son beat'ten bu yana geçen süre çarpı bir limitle kısar, geç beat'ler için odanın ömründe bir kez on saniye vardır; loglar en fazla 1000 satır ve 2000 karakter; `home_beat` yalnız açık ve o üyedeki odaları günceller; `home_batch` yalnız oyunun açık odası olan (veya son 10 dakikada kapanmış) üyeleri, `kModules`'taki modülleri, `kReadCalls`'taki okumaları kabul eder. 30 sn beat göndermeyen oda sunucusu kapatılır (`rooms/ARCHITECTURE.md`).
- **Biletler** tek kullanımlık, 60 sn, bir oyuncu ve oda için bir tane; oyuncunun yeri hello'da yeniden sayılır (`room_full`). **Atılan oyuncu** nesneleriyle birlikte hemen çıkar ve 3 sn sonra yeniden katılabilir (`kKickedFor`), eski soketleri o zamana kadar kapanmıştır.
- **Şablon kodu** canlıya çıkmadan önce bir `Draft` odada derlenir ve deneme çalıştırılır; Luau plugin sandbox'ında zaman bütçeleriyle çalışır (`kEventBudget`, `kStartBudget`, `kMaxTickBudget`).
- **Limitler**: odada 1000 oyuncu, sunucuda 10000 uzak oda (home başına 5000), 1024 bekleyen mesaj ve 8 MB, bir oyuncu bundan payını alır (1024 / oyuncular, en az 16), bir adımdan önce bir oyuncudan 512 hareket ve girdi, tick başına 256 olay, adım başına 20 ms olay, üst üste `kMaxStrikes` = 5 çökme odayı bitirir (veritabanını beklemiş bir adım sayılmaz), dünyasının 200 ms'yi aşan 5 adımı da öyle, durum 10.000 anahtar ve 2 MB'tır ve 1 MB silme hatırlanır, bir oyunun odaları bir sunucuda plana göre saniyede 500, 2000 ya da 4000 ms thread zamanını paylaşır (`budget_ms`), durumun anahtarı en çok 200 baytlık UTF-8'dir, eşleşme 2 dakika sonra vazgeçer, bir sırada 5.000, bir oyunda 10.000 oyuncu bekler. Home'undan başka bir sunucudaki oda: oyununun bekleyen yazmaları ve çağrıları orada 32 MB, kopyaları 32 MB, tuttuğu oyuncular 128 MB kaplar; bir çağrı home'u 10 sn bekler ve hiçbir thread onunla beklemez.

### Sync ve hile koruması (`rooms/sync.cpp`, `worlds/room_world.cpp`, Jolt)

İki tür senkron nesne: **oyuncu nesneleri** (oyuncunun sahip olduğu ve hareket ettirdiği) ve **sunucu nesneleri** (world'den gelen, fizikle hareket eden veya dokunan oyuncunun tuttuğu).

**Şekle ve hıza kim karar verir**: oyunun sahibi, odanın şablonunda (`sync_objects`, **Synced objects** kartı), her prefab için bir kayıtla. İstemci yalnızca nesnesinin prefab'ının adını söyler; gönderdiği şekil, hız, basamak ya da skin hiçbir şey ifade etmez. Kartta bir kayıt olduğunda kaydı olmayan bir prefab reddedilir (`unknown_prefab`), yani uydurma bir ad kuralların etrafından dolaşmaz. Kaydı olmayan bir şablon hızı denetler, 10 m/s. Odanın logu eksik olanı anar.

Her kabul edilen durumun bir **epoch**'u ve **seq**'i vardır. `Sync::check` bir `Report` veya hiçbir şey döndürür:

1. **Zaman** (`check_speed`): her nesnenin iki saniye hesabı vardır, istemcisinin geçtiğini söylediği ve sunucunun geçtiğini gördüğü; bir hareket ikisinden de alır. Ağın titreşimi (`kTimeAhead` 0,25 sn) her harekette değil bir kez verilir, bu yüzden çok sayıda küçük hareket tek bir uzun hareketten uzağa gitmez; ağın duraklamasından sonra en fazla `kTimeSaved` 2 sn sayılır.
2. **Hız**: yol, prefab'ın azami hızında, yüzde on fazlasıyla ve sonraki hareketlerin geri ödediği 0,25 m ile bu zamana sığmalıdır; ötesi `speed`, 3 katı artı 1 m'nin ötesi `teleport`. Tutulan sunucu nesneleri `kHeldSpeed` 30 m/s kullanır.
3. **Duvar**: yol boyunca Jolt şekil taraması (`RoomWorld::cast`, `CastShape` kutu, küre, kapsül; tutulan nesneler için `cast_object`); sondan önce bir çarpma (fraction 0 ile 1 arası) `wall`.
4. **İçinde**: bitiş noktasında tarama; deri (skin) payından derin olması `inside`.
5. **Süzülme** (tutulan nesneler): nesne, son dokunuşta fırlatılmış bir topun çıkabileceği yüksekten yüksekte kalamaz, altında bir şey yoksa.
6. `min(rtt, kWallRtt) + kSettled` kadar kımıldamamış kapılar duvar sayılır; yeni hareket etmiş kapı sayılmaz (istemci görüşü bir gidiş-dönüş geridir).

**Nesne yapmak** (`Sync::spawn`): aynı anda 16, sonra saniyede 2. Oyuncunun başka bir nesnesinin yakınında ya da sonuncusunun gittiği yerin yakınında, oradaki yol bir hareket gibi sayılır: yeni nesne, geldiği nesnenin zamanından kalana sahiptir ve her yolda bir duvar varsa geldiği yerde durur (`arrive`). Kendi yolu henüz denetlenmemiş bir yer bir başkasının başlangıcı olamaz. Başka her yer ilk 8 için serbesttir, sonra 5 sn'de bir. İki adım arasında gelip giden bir nesne kimseye söylenmez.

Kural ihlalinde **epoch artar**, sunucu son iyi yerle bir **düzeltme** gönderir (geri alma budur) ve eski epoch'un hareketleri, istemci yeni epoch'u onaylayana kadar yok sayılır. Her rapor, oyuncu başına `kFadeSeconds` 30 sn ile sönümlenen bir **şüphe puanına** eklenir; şablon `kick_suspicion` (0 ile 1) ayarlayabilir, daha fazlası olan oyuncu atılır (yeniden katılabilir). Raporlar loglanır ve sahibin hile raporu için saklanır (`/api/game/rooms/cheats`); e-postalar orada yalnız insana gösterilir, deploy anahtarına değil.

**Tutma kuralları** (`give`, `take_back`, `reclaim`): serbest bir sunucu nesnesi, `kTouchMargin` 0,1 m içinde ona dokunan ilk oyuncuya `give` edilir; tutan, herhangi bir oyuncu gibi aynı kurallarla kontrol edilir. Sunucu şu durumlarda `take_back` yapar: tutan `kHoldSeconds` 1 sn dokunmadı; altında `kAirMost` 2 sn hiçbir şey yok (tutan `kHoldRest` dinlenir); nesne tutanın gövdesine `kPullMost` 1 m'den fazla çekildi (ayağa yapışmış top); veya tutan ayrıldı. Başka bir dokunan, ancak tutan `kTakeAfter` 0,25 sn dokunmadıysa ve nesne, söylediğine ya da gerçekte ne kadar gittiğine göre `kTakeBelow` 2 m/s'den yavaşsa alabilir. Bırakılan bir nesne, istemci ne demiş olursa olsun en fazla 33 m/s ile devam eder. `give` ve `take_back` ikisi de epoch'u artırır ve seq'i sıfırlar, yani istemci yetki mesajını izlemelidir. `reclaim`, odanın Luau kodu bir world nesnesini hareket ettirince çağrılır: tutan hemen bırakır ("kod kazanır").

Girdi sınırları: oyuncu başına 8 nesne, oda başına 256, adım başına nesne başına 8 hareket, snapshot 1000 bayt, `kMaxData` 1024 bayt veri, `kMaxCoordinate` 100000, şekil boyutu en fazla 20, prefab adı 128, bir şablonun 64 prefab'ı.

### World'ler

Yüklenen sahne dosyaları (`AWLD`): dışa aktarıcıya güvenilmez. Yükleme, giriş yapmış sahipten veya `write` yetkili deploy anahtarından bir bilet (HMAC, süre, amaç) ister; tüm dosya yeniden ayrıştırılıp yeniden kurulur; her sayı sonlu ve aralıkta olmalı; limitler: dosya başına 32 MB, 16384 gövde, 256 nesne; bütün gövdelerin, veriyi paylaşsalar da, birlikte adlandırdığı 2.000.000 üçgen, 6.000.000 köşe, 1.000.000 hull noktası ve 16,8 milyon örnek; oyun başına 20 world ve 512 MB, sunucuda aynı anda 4, bir oyunun 1 yüklemesi, bir oyunun saatte 120 yüklemesi; sürüm başına ve bir oyunun bir sunucudaki açık odaları için 256 MB şekil belleği, bütün oyunlar için birlikte 4 GB ya da makinenin dörtte biri, aynı anda 2 kurma (`worlds/file.cpp`, `worlds/shapes.cpp`). Saklanan dosya sha256 ile adreslenir ve `shared` tarafından yeniden kontrol edilir. `storage_trash` satırı `put_object`'ten önce vardır, böylece çökme kalıcı yetim bırakmaz. Bir üye, world parçasını yalnız o world'ün odası varsa sunar.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Başka oyuncunun nesnesini hareket ettirme | hareketler sahip olunan veya tutulan nesnelere uygulanır; sahip oturum oyuncusudur |
| T | Hız, ışınlanma, uçma, noclip | yukarıdaki 1-5 kontroller, düzeltme ve epoch |
| T | Sahte saatle hız hilesi | bir hareket, nesnenin bütün hareketleri boyunca, istemcisinin iddia ettiği zamana ve gerçekten geçen zamana ihtiyaç duyar |
| T | Kendi şeklini ya da hızını söyleyen istemci | ikisi de odanın şablonundan gelir ve şablon oyuncuların yapabildiği her prefab'ı anar |
| T | Nesneyi kaldırıp yeniden yaparak yolculuk | oradaki yol bir hareketin zamanını alır ve içinde duvar olamaz, başka bir yer nadirdir: `too_soon` ve `too_many_spawns` |
| T | Topu ayağa yapıştırma veya duvara fırlatma | çekme limiti, hava limiti, `inside` ve `float` kontrolleri, tutma süresi limitleri |
| R | Hileci inkâr eder | panelde tür, metre, şüphe, atıldı bayrağı içeren hile raporları; odanın kodu ne loglarsa loglasın saklanır |
| I | Gizli nesneler sızar | `set_interest` yarıçapı yalnız yakın nesneleri gönderir; hiç nesnesi olmamış bir oyuncu, odanın kodu izlemesine izin vermedikçe (`spectate`) hiçbirini almaz |
| D | Çok sayıda nesne veya hareket | yukarıdaki sınırlar; adım 0,25 sn'de kesilir |
| D | Odasını taşıran bir oyuncu | mesajlardan ve hareketlerden kendi payı; kimsenin duymadığı bir join ve leave birbirini götürür |
| D | Logları ya da eşleşme sıralarını dolduran bir oyun | bir oyundan 1.000 bekleyen satır, hilelerin satırları odanın saniyedeki 20 satırına sayılır; `line_full`; eşleşmelerin odaları kendi thread'lerinde açılır, 16'sından 2'si bir oyuna |
| D | Dev world yükleme ya da aynı veriyi binlerce kez adlandıran küçük bir dosya | boyut sınırları, veri okunmadan önce sayılan toplamlar, ayrılan baytlar, saklamadan önce ayrıştırma/kurma, aynı anda 4 ve bir oyunun 1 yüklemesi, saatte 120 |
| D | Belleği world'lerle dolduran odalar | oyun başına 256 MB şekil ve sunucu başına bir toplam, hiçbir odanın tutmadığı sürümler önce gider (`worlds/shapes.cpp` `keep`) |
| E | Oyuncu tutarken oda Luau'su world nesnesi yazar | `reclaim` kodun kazanmasını sağlar |
| E | `Sync::suspicion` kullanılmıyor | atma kuralı `Report.suspicion` kullanır |

Hile koruması senkron nesneleri kapsar. Plugin ve oda şablonlarındaki oyun mantığı sahibin kodudur. Duvar ve inside kontrolleri bir world dosyası kullanır; world'süz oda zaman ve hız kontrollerini alır.

---

## 8. Depolama, Kura ve cache

### Depolama (`storage/`, dosyalar Kura'da, satırlar PostgreSQL'de)

- Bir dosya yalnız `storage_files` satırı varsa vardır; satırsız Kura anahtarı çöptür ve sonra süpürülür (`storage_trash`: hiç bitmeyen bir yükleme 3 gün sonra, silinen bir dosya veritabanı yedeği onu hâlâ bulsun diye 2 gün sonra, diskte yer azaldıysa ikisi de daha erken, önce en büyükler; yaklaşık her 10 dakikada sıkıştırma). Süpürme önce veritabanına sorar ve bir satırın hâlâ adlandırdığı baytları asla almaz. Günde bir kez depo veritabanıyla karşılaştırılır.
- Kimlik: oyuncular için oyun anahtarı artı token; panel için `auth::request_user` artı `games::find_game`; node main'in biletini kontrol eder; yanlış home 421 verir.
- Yetkilendirme: başka oyuncunun özel dosyaları yok gibi görünür (`readable`); güncelleme/silme için `not_your_file`; istemciler yalnız kendi dosyalarını değiştirebilir; özel dosyalar sayfalamadan önce SQL'de süzülür, imleçler hiçbir şey sızdırmaz.
- Girdi: her `::uuid` dönüşümünden önce `is_uuid`; `valid_name`, `clean_folder`, `valid_content_type`; başlık güvenliği (kontrol karakteri veya tırnak yok; tünelde CR ve LF reddedilir).
- Cevap güvenliği: `shown_inline` yalnız script çalıştıramayan tiplere izin verir; `Content-Security-Policy: sandbox`; `nosniff`; `no-referrer`. Kura'daki nesne adları istemcilere asla gönderilmez.
- İmzalı linkler: `id.expires.etag.access` HMAC-SHA256, sabit zamanlı karşılaştırma, en fazla 7 gün. Link hangi dosya olduğunu kanıtlar, oyunu değil: durdurulmuş oyun, aşım limiti, adres ve hız kuralları linkler için de geçerlidir.
- Alan: disk rezervasyonu (507 `disk_full`), hesap alanı (`usage::saves_fit`, 403 `storage_full`), dosya sayıları.

### Cache (`cache/`)

- Hibrit cache; anahtarlar `data::valid_key`, değerler `data::storable`, 12 KB değer, TTL en fazla 30 gün, `by` sonlu olmalı. Kimlik oyun anahtarı artı token'dan gelir; paylaşılan (oyun geneli) anahtarları istemciler okuyabilir ama yalnız sunucu kodu yazar (403 `read_only_key`).
- Anahtar id'leri oyun, oyuncu ve adı sıfır karakteriyle birleştirir; sıfır karakteri bunların içinde bulunamaz. Her anahtar bellekte gerçekten tuttuğuyla sayılır: adı ve değeri dışında `kEntryOverhead` 440 bayt, diskteki bir anahtar adı dışında `kIndexOverhead` 580 bayt. Bellek garantisi bir hesabın, kendi payı içindeki başka hesabı atmasını önler ve planlar sunucudakinden fazlasını verdiğinde her pay o kadar küçülür; bir oyuncunun 1000 anahtarı olur (`kMaxPlayerKeys`); diskte bulut kayıtları cache'ten önce gelir.
- Disk katmanı Kura `cache` kovasındadır ve `open` başlangıçta her nesneyi siler.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Başka oyuncunun dosyasını veya anahtarını kullanma | token artı sahiplik kontrolleri; cache anahtarları oyuncuyu içerir |
| T | Dosya üzerine yazma | `not_your_file`; yalnız kendi dosyasını değiştirme |
| I | İmleç veya id tahminiyle özel dosya | SQL'de `shared_only`; 403 yerine 404; id'ler UUID |
| I | İndirmede script | CSP sandbox, nosniff, satır içi tip izin listesi |
| D | Disk doldurma | rezervasyonlar, plan limitleri, dosya başına boyut limitleri, bir yükleme getirdiği baytları sayar, çöp süpürme; bir oyunun silinen dosyalarından en çok 2 GB ve 10.000 tanesi, bir hesabınkilerden 50.000 tanesi bekler, diskte yer azaldıysa hiçbiri; reddedilen bir yüklemenin baytları hemen gider |
| D | Çok sayıda küçük ya da boş dosya ve klasör | bir hesabın bir sunucudaki bütün oyunlarında, silinip henüz temizlenmemiş olanlar dahil, 10.000 dosya ya da planın her 16 KB'ı için bir, ve oyun başına 10.000 boş klasör (`storage/storage.cpp`) |
| D | Cache tahliye saldırısı | hesap başına, planların verdiğinden azı varsa orantılı paylaşılan bellek garantisi; ödünç kuralları; anahtarlar tuttuklarının tamamıyla sayılır; bir oyuncunun 1000 anahtarı |
| D | Kura kilit çekişmesi | Kura çalışırken kilit tutulmaz |
| E | Kura anahtar alanından kaçış | anahtarlar `<gameId>/<fileId>/<random>`; adlar istemciden gelmez |

Kura'nın kendisi ayrı bir repodur (`../Kura`); bu dosya iç yapısını kapsamaz.

---

## 9. Faturalama ve Paddle

Parçalar: ödeme, abonelik durumu, bakiye yükleme, harcama limitleri ve durdurmalar, webhook'lar, admin anahtarı (`backend/src/billing/billing.cpp`).

- **Webhook'lar** (`POST /api/billing/paddle`): `signed_by_paddle`, `ts:rawbody` üzerinde HMAC-SHA256, sabit zamanlı karşılaştırma, iki yönde 300 sn pencere kontrol eder. Diğer ortamın olayları `{ignored}` döner. Art arda 5 reddedişten sonra faturalama Paddle'a sorar ve admini uyarabilir. Hiçbir planda olmayan bir fiyata taşınan bilinen bir abonelik planını korur ve admin uyarı alır. Yeni bir abonelik yalnızca müşterisi burada oluşturulmuşsa, custom data'sı checkout'un proof'unu (hesap ve müşteri üzerinde bir HMAC, sabit zamanlı karşılaştırma) taşıyorsa ve fiyatı satıştaysa plan verir; başka her abonelik bırakılır ve admin uyarı alır. JSON alanları `text` ve `amount_of` ile okunur, tuhaf şekillerde asla hata atmaz.
- **Tarayıcı girdisi**: giriş, ödemeler açık, JSON, aralıklar (`kMinTopup`, `kMaxTopup`, `kMaxLimitCents`, durdurma tabanları), şartlar kabul, oyun sahipliği; hesap başına saatte 10 bakiye yükleme denemesi (`kTopupsPerHour`), 20 checkout ve 20 müşteri sayfası (`kCallsPerHour`) ve reddedilen bir tahsilat için 3 yeniden deneme (`kRetriesPerHour`); Paddle'a sorulmadan önce sayılır.
- **Ödeme bağlantıları** (`/pay`, `GET /api/billing/link`, `billing/payment_link.cpp`): Paddle'ın mailleri oraya götürür ve kimse giriş yapmaz. Sayfa, kart yazılmadan önce ödemenin kimin hesabı için olduğunu söyler; bunu sunucunun oluşturduğu müşteriden bilir, bir işlemle birlikte gelen veriden asla. Bir frame içinde duramaz. Panelin hiçbir sayfası, Paddle.js'in adreste yazan işlemi açmasına izin vermez (`lib/paddle.ts`), böylece başkasının ödemesini taşıyan bir bağlantı bir hesabın checkout'unun üstüne hiçbir şey koyamaz.
- **Sırlar**: Paddle API anahtarı ve webhook sırrı asla loglanmaz; ödemeler, planlar ve fiyatlar değiştikten sonra her admin bunu duyar. Kart verisi Ansekai'ye hiç ulaşmaz.
- **Admin**: ödemeler, planlar, fiyatlar, gelir ve ödeme anahtarı admin route'larıdır (diğer herkese 404). Bir plan yapmak, fiyatlamak, satmak ve silmek ve ödemeleri taşımak kritiktir (bölüm 4). Gövde, adminin karar verdiği durumu adıyla söyler (`revision`) ve bu, bütün planlar ve fiyatlar tutulurken yeniden karşılaştırılır (`billing/plan_routes.cpp`): onaylanmış bir değişiklik kimsenin bakmadığı bir şeyin üstüne düşmez, aynı anda gelen ikisinden biri yapılır. Bir fiyat kodu ilk kaydedildiği plana ve aralığa kalıcı olarak aittir, yani ödeyen kimse bir kod yüzünden başka bir plana taşınmaz. Bir kod, Paddle'da bir adresin parçası olmadan önce yalnızca harf, rakam ve alt çizgidir.
- **Harcama kontrolü**: plan limitleri, aşım ve durdurmalar (`usage::over_limit`) giriş ve kayıtlar sürerken maliyetli işi durdurur (`players/routes.cpp` kapısı). Plan üstü kullanım etkin bir abonelik ister. Bir tahsilat iki kez reddedilince Paddle ödendiğini söyleyene kadar, bir chargeback gelince banka ödemeyi geri verene kadar durur; aboneliğin, son tahsilatın yapıldığı son gününde de durur. Daha yüksek bir limit altında kullanılan, limit düştükten sonra da borç olarak kalır (`overage_floors`). Kullanımın yalnızca ödemeler çalışırken fiyatı vardır (`billing/counted.cpp`), bir sunucu onu ne kadar geç söylerse söylesin; bir Solo ayını da hiçbir kart ödemez. Bir sunucunun, ilk tam turu main'e ulaşana kadar bildirdiğinin de fiyatı yoktur. Her sunucu faturada kendi adıyla durur, önceki bir sürüm onun yanındaki bir satırı okur; böylece ne başka bir ad ne de geri dönmek bir ayı iki kez ücretlendirir.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Sahte webhook | HMAC, zaman penceresi, ortam kontrolü |
| T | Eski webhook'un tekrarı | 300 sn pencere |
| R | Ücrete itiraz | Paddle satıcı kaydıdır (merchant of record); harcama satırları tutulur |
| I | Kart veya token sızıntısı | kart verisi yok, sır loglanmaz |
| D | Webhook seli | imza kontrolü ucuzdur ve ilk çalışır |
| T | Main kopyadan geri geldikten sonra iki kez ödemek | kopyadan beri her olay, ücret ve işlem yazılmadan hiçbir ücret alınmaz; her ücret numarasını ve ayını taşır (`custom_data`), önceki makinenin son anda gönderdiği bir ücret Paddle söyleyince ödenmiş olarak yazılır |
| S | Uydurma müşteri ya da hesap taşıyan abonelik | checkout proof'u, burada oluşturulmuş müşteri, satıştaki fiyat; yoksa plan yok |
| R | Ödenmeyen plan üstü kullanım | iki ret ya da bir chargeback sonrası durur, düşürülen limitler için tabanlar, hesap başına bir deneme |
| D | Tek hesabın Paddle çağrılarını tüketmesi | Paddle'a sorulmadan önce hesap başına saatlik limitler |
| S | Birine başkasının hesabı için ödeme yaptıran bir bağlantı | sayfa hesabı e-postasının ilk harfiyle söyler ya da hiçbirine ait olmadığını yazar; ödemenin müşterisi orada değiştirilemez |
| D | Yabancıların durmadan ödeme bağlantısı açması | adres başına ve hepsi için birlikte az sayıda, bir cevap 30 sn saklanır, ve kendilerine ait 2 yerleri vardır, satın alanların yerini asla almazlar |
| I | İşlem id'lerini denemek | 26 rastgele harf, az deneme, ve isim ya da tutar içermeyen bir cevap |
| S | Artık satılmayan bir fiyatla elle açılan bir checkout | yeni bir abonelik yalnızca satılan bir fiyatla başlar, ya da fiyat değiştikten veya planı durdurulduktan sonraki bir gün içinde (`prices::still_sold`) |
| D | İptalleri ve yenilemeleri durdurmak için son fiyatı kaldırmak | anahtarlar oradayken ve herhangi bir fiyat bir kez satıldıysa sürerler (`prices::runs`) |
| D | Paddle'ın takılması | herkese açık fiyatları kendi thread'i okur, hiçbir istek onları beklemez; bir satın alma, bir iptal ya da adminin bir kodu için aynı anda 3 istek bekler, sonraki 503 `paddle_busy` alır |
| E | Ücretsiz planı yükseltme | admin hediyeleri ve plan değişimi admin route'larıdır; `POST /api/plan` sahip route'udur ve yalnızca solo'yu ya da satılan bir planı alır, asla daha pahalı birini değil. Ücretsiz olan yalnızca solo'dur, bunu tablo da sunucu da denetler |
| T | Yanlış bir fiyat kodunun bir planı başka bir tutara satması | bir kod saklanmadan önce Paddle'a sorulur: aktif, dolar, yerindeki gibi yenilenen, ve production'da ay planın söylediği kadar (`price_differs`); değişikliğin postasında kod, Paddle'daki adı ve tutar vardır |
| T | İnsanlarda olan bir planın limitlerinin ya da fiyatının altlarından değişmesi | plan birinde olduktan sonra reddedilir (`plan_used`); başka bir sayı başka bir plan ister |
| D | Birinde olan ya da birinin ödediği bir planın gitmesi | yalnız satıştan kalkmış bir plan silinebilir; hiçbir hesapta, abonelikte, hediyede ya da başvuruda yokken ve son satışından bir gün sonra; plan veren onun satırını tutar, silme bekler (`auth/plan_store.cpp`) |
| E | Ödemelerin yanlışlıkla açılması | kritik bir iştir, postası ne yaptığını söyler ve her admin bunu duyar |

---

## 10. OAuth ve MCP

Genel bir OAuth 2.1 sunucusu (`backend/src/oauth`) ve ilk istemcisi olan uzak MCP ucu `/mcp` (`backend/src/mcp`).

- **Onay**: yalnız giriş yapmış çerezli kullanıcı onaylayabilir (`panel_user` herhangi bir `Authorization` başlığını reddeder, yani bir token asla onaylayamaz). Onay sayfası `/connect`.
- **Yetkilendirme kodu**: yalnız PKCE S256 (challenge 43 karakter, verifier 43-128), tam yönlendirme eşleşmesi, kayıtta, giriş başlarken ve bekleyen istek her yüklendiğinde `good_redirect` kuralları (https, loopback, uygulama şeması; yalnız bir adreste olabilecek karakterler; host'ta `@` yok; `javascript` ve benzeri yok), resource `public_url` veya `public_url/mcp` olmalı, kapsamlar bilinen ve sunulanların alt kümesi, oyunlar sahip olunan ve silinmemiş. Kodlar tek kullanımlık; yeniden kullanım token ailesini öldürür.
- **Tokenlar**: erişim 1 saat (`kAccessSeconds`), yenileme 30 gün (`kRefreshDays`); SHA-256 olarak saklanır; asla admin değil (`is_admin = false`); banlı kullanıcılar reddedilir; node'lar token reddeder; parola ya da e-posta değişince, bekleyen kodlar dahil, `end_all`. Yenileme token'ı ailesini yazar; geri gelen eski bir token, ne kadar eski olursa olsun zincirini bitirir. Kullanılmayan dinamik istemciler 30 gün sonra silinir.
- **Route izin listesi**: `kRoutes` (70 route) her route'u bir kapsama eşler (`games:read/write`, `code:read/write/publish/delete`, `data:read/write`, `kScopes` içinde 12 kapsam). Oyun silme, oyun sırları, hesap ve adminin her şeyi listede yok. Sınırlı oyunlu bir yetki `/api/games` çağıramaz.
- **MCP** (`mcp/mcp.cpp`): ayrıştırmadan önce token'ı kontrol eder; araç listelenmeden veya çağrılmadan önce kapsamı kontrol eder (kapsamı olmayan araç bilinmiyormuş gibi görünür); `call_api` yalnız `/api/games`, `/api/game` veya `/api/game/*` üzerinde GET veya POST kabul eder; doğrudan veritabanı araçları `reaches_game` / `owns` ile süzer; yalnız `Authorization` başlığını iletir, çerezleri asla.
- **MCP üzerinden belgeler** (`/mcp/docs`): aynı protokol, herkes için ve token'sız. Yalnız `search_docs` ve `read_doc`'un olduğu kendi araç listesi vardır; ikisi de yayımlanmış sayfaları bellekteki bir dizinden okur (`site/docs_search.cpp`), hiçbir route çağırmaz ve boş bir `Access` alır. Bir taslak dizine hiç girmez. Sitenin kapısı onu `GET /api/docs`'u kapattığı yerde kapatır: kapalı bir site, bir node, kurulmamış bir sunucu. Sunucunun sürümünü söylemez.
- CORS `*`: token, register, revoke ve metadata cevaplarında (orada çerez yok), `/mcp` ve `/mcp/docs` üzerinde.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Kötü niyetli istemci başka uygulama gibi görünür | onay ekranı istemciyi gösterir; tam yönlendirme eşleşmesi; PKCE |
| T | Adres olmayan bir yönlendirme adresi | adresler JSON olarak bütün saklanır ve okunur; her adımda yeniden kontrol edilir (`good_redirect`); panel yalnız tarayıcıyı sayfadan çıkaran bir şema için ayrılır (`leavesThePage`), sayfaları `base-uri 'self'` ve `object-src 'none'` taşır |
| S | Çalınmış yenileme token'ı | kodun ya da yenileme token'ının yeniden kullanımı aileyi öldürür; iptal uçları; parola ve e-posta değişiminde `end_all` |
| T | MCP verisi (log, belge, oyun içeriği) üzerinden prompt enjeksiyonu ile asistanın canlı oyunu değiştirmesi | kapsamlar bir token'ın yapabileceğini sınırlar; `kInstructions` asistana kullanıcıya sormasını söyler |
| I | Token başka oyunlara ulaşır | oyunlar her çağrıda kontrol edilir; sınırlı yetkiler |
| D | Çok sayıda MCP çağrısı | normal site sınırı; `/mcp/docs`'ta bunun üstüne bir adresten dakikada 60 çağrı, mesaj okunmadan önce sayılır |
| D | Uzun süren bir soru | en çok 500 bayt ve içinden 32 kelime, bellekte bir dizin; yenisini bir thread kurarken diğerleri bekler |
| E | `/mcp/docs`'u çağıran biri bir hesabın aracına ulaşır | `/mcp`'nin listesine bir süzgeç değil, ayrı bir araç listesi; bilinmeyen adlar, yanında hangi token gelirse gelsin `-32602` alır |
| E | Token admin olur | `is_admin = false`; admin route'ları tokenların taşımadığı gizli yol başlığı ister |

---

## 11. Deploy, sürüm imzalama ve kök anahtar

`deploy/ARCHITECTURE.md` ve betiklerden.

### Güven zinciri

`root.pub` (sahibi tarafından sunucuya bir kez konur) -> imzası yanında duran numaralı tek bir dosyaya götüren imzalı anahtar listesi `release-keys.json(.sig)` (imza, sıra görülenden küçük değil) -> listedeki sürüm anahtarı (iptal edilmemiş) -> manifest imzası -> paket sha256, `arch` `uname -m`'e eşit, `glibc` daha yeni değil. Anahtarlar Ed25519'dur; kök anahtar `release-keys.sh init` ile AES-256 şifreli özel anahtarla üretilir ve betik, anahtarın sahibin bilgisayarında kalması, asla bir sunucuda olmaması gerektiğini söyler. Sıralar hiç düşmez; başka sunuculara geri alma, eski paket için daha yüksek sıralı yeni bir manifesttir (`release.sh announce`).

### Kurulum ve güncelleme

- `install.sh` (ayrıca `push.sh`, `ship.sh`) sahibi tarafından root olarak çalıştırılır; her adım tekrarlanabilir. İlk kontroller: root, portlar, işletim sistemi, çekirdek 6.0+, OpenSSL 3.5+.
- Node'lar çeker: `find_release` önce main'e, sonra en fazla 8 üyeye sorar ve en yüksek sırayı tutar. Bir üye adı adres olmalıdır (`url_of`), bir cevap yalnız imzaları tutarsa (`holds`), **herhangi bir alanı kullanılmadan önce**, bir paket de yalnız manifestteki hash ile sayılır, yoksa sıradaki üyeye sorulur. Sonra doğrular, odaları boşaltır, kurar, sağlığı kontrol eder ve hatada geri alır. Sunucu hiçbir şeyi kendisi kurmaz: `take.json` yazar; bir path unit'i `ansekai-release take`'i root olarak çalıştırır. Kendi açılan bir node yalnızca canary'nin yeterince uzun çalıştırdığı bir sürümü alır (`want=approved`, `network/releases.cpp`) ve onu açılıştan sonra aynı şekilde, unit'leri ve betikleriyle alır. Ne istediğini söylemeyen bir `ansekai-release` yalnızca rollout bir node'dan istedikten sonraki birkaç dakikada sürüm alır.
- Root kodu sunucunun yazdığı her şeyi, klasörlerini ve veritabanını, girdi sayar: `put` ve `server_file` (`O_NOFOLLOW`, `O_NONBLOCK`, yalnız düz dosya), yeniden adlandırmalı `.part` dosyaları, sunucunun rolüyle süre ve boyut sınırlı sorgular, `--` sonrasında URL. `deploy/test/run.sh` buna linkler, FIFO'lar ve üye adlarıyla saldırır.
- Root'un kilitleri yalnızca root'un açtığı bir klasördedir ve başka bir kullanıcıyla çalışan hiçbir program onlardan birini açık almaz: hiçbir servis bir kurulumu, bir yedeği ya da bir geri dönüşü engelleyemez. Odaları beklemek, sunucu ne yaparsa yapsın son tarihten iki dakika sonra biter; sunucunun yazılamayan bir klasörü olmadan devam edilir.
- Root, sayfaların olanı onların kullanıcısının yetkileriyle okur; oradaki bir bağlantı root'un hiçbir dosyasına götürmez.
- Root'un her dosyası yeni yazılır, diske işlenir ve adının üstüne yeniden adlandırılır; böylece bir kesinti eskisini ya da yenisini bırakır.
- Root'un çalıştırdığı şey root'undur: paketler 0 numaralı sahiple paketlenir ve açılır, `ship.sh` özel bir `mktemp` klasörüne kopyalar, sunucudaki derleme sayfaların `.next` klasörü olmadan başlar.
- İndirilenler depoda duran hash'lere ve anahtar parmak izlerine göre doğrulanır.
- Adlar ve sayılar: `release_name` regex'i, `..` yok; `count` yalnız 0'dan 2^53'e kadar tamsayı kabul eder; `seen` 1 ile 18 hane kabul eder; bir üyenin cevabının JSON şekli bir şey yazılmadan önce kontrol edilir.
- Sırlar komut satırı argümanlarında asla geçmez; üyelere ağ anahtarı süreç ikamesiyle başlık dosyası olarak gider.
- Servisler: `ansekai-backend` `ansekai` olarak `ProtectSystem=strict` ile çalışır, yalnız `/var/lib/ansekai` yazar; panel `ansekai-web`, docs `ansekai-docs` olarak, ikisi de `/etc/ansekai` ve `/var/lib/*` için `InaccessiblePaths` ile çalışır; docs'ta frontend sırrı yoktur, Caddy onu `127.0.0.1:3002` üzerinde `GET /api/docs` ve `/api/docs/page` isteklerine ekler; Caddy admin API'si unix soketinde; adres başına, IPv6'da /64 başına ve /48 için daha yüksek nft guard sınırları ve SYN cookie'leri (`deploy/guard/`); önce SSH olan ufw; Cloudflare ile 443 yalnız onun aralıklarından; `firewall.sh` yalnız üye listesindeki IP'leri kabul eder (256'dan fazla satır yok sayılır).
- `hold-release` bayrağı bir sunucuda güncellemeleri elle durdurur.
- Bir sürüm ancak sağlık kontrolünden sonra kurulmuş sayılır: o zamana kadar denemededir, main onu kimseye vermez ve herhangi bir adımda duran kurulum önceki sürümle ya da bir sonraki başlangıçtaki kontrolle biter; o başlangıç unit'leri ve betikleri de tamamlar. Kaybolan bir terminal hiçbir şeyi durdurmaz. Bir sunucunun ne çalıştırdığını, programının klasörü söyler.
- Bir sürümün migration'ları geçişten önce sunucunun kullanıcısıyla çalışır, veritabanının parolası ortamda kalır.
- Cloudflare Worker (`deploy/watch/worker.js`) bant dışı bir çalışma süresi uyarısıdır.
- `deploy/test/run.sh`, iki Debian 13 konteynerinde 53 adım çalıştırır, sonunda `way-back.sh` bir node'u ve bir main'i geri getirir, çalışan bir node'u taşır; sahte, kesik ya da eski kilitli kopyalar ve onlarla taşırmaya çalışan bir sunucu, sahte paket, yalancı üye, yalancı `status.json`, eski durum hileleri, symlink değiştirici, başka kullanıcıların kilitleri ve klasörleri, yarıda kesilen kurulumlar ve 1.18.0'dan güncellemeler dahil.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Bir üyeden sahte sürüm | yukarıdaki zincir; imza kullanmadan önce kontrol edilir; "yalancı üye" testi |
| T | Yolda değişen paket | manifest imzası, sha256, arch/glibc kontrolü |
| T | Sunucu kullanıcısı root için dosya değiştirir | `O_NOFOLLOW`, `O_NONBLOCK`, yalnız düz dosyalar, `.part` artı yeniden adlandırma, süre ve boyut sınırları, katı adlar |
| R | Sürümü kim gönderdi | imzalı manifestler, sıralar |
| I | Kök anahtar sızıntısı | anahtar sunucu dışında, parola |
| D | Kötü sürüm filoyu düşürür | önce main'in kendisi, sonra canary, sonra dalgalar; her yerde, bir başlangıçtan sonra da on saniye süren sağlık kontrolü; bir node ancak geçtiğini söyleyince biter; sürümü alan hiçbir node onu çalıştırmıyorken dalgalar bekler; `rollback`; düşürme yalnız yeni daha yüksek sıra ile; `ship.sh` hatada sonraki dalgaları durdurur |
| D | Boşaltma hiç bitmez | sunucu ne yaparsa yapsın son tarih + 2 dk, ya da 30 sn status yok, eski status ya da durmadan ölen bir sunucu: kurulum devam eder |
| D | Bir servis root'un bir kilidini tutar | kilitler yalnızca root'un klasöründedir, başka kullanıcıların programlarına kapalıdır |
| E | Ele geçirilmiş sürüm anahtarı | anahtar listesi iptal edebilir (`--revoke`) |
| E | Ele geçirilmiş main kötü sürüm imzalar | main sürüm anahtarını tutar, kök anahtarı değil |

Yedekler: `deploy/scripts/backup.sh` yalnız root'un okuduğu (700) `/var/backups/ansekai` klasörüne gece dökümü alır, 14 gün tutar, en yeni üçü hep kalır. Başarısız olan, sonucu okunamayan ya da iki gece gelmeyen bir yedek uyarı verir. `ansekai` rolüyle geri yüklenir.

---

### Başka sunuculardaki kilitli kopyalar

Sahibin yedek anahtarları `/etc/ansekai/backup.pub` içindeyse `backup.sh` her gece dökümü, `secret.key` dosyasını, ayarları ve sertifikaları tek dosyaya kilitler ve hakkında söyleneni imzalar. Oyuncuların dosyaları yanında kilitli paketlerde durur. İki başka sunucu onu `ansekai-copies` ile alır; kurulumu ve açmayı sahibi `deploy/restore.sh` ile yapar. O dosya olmadan sunucudan hiçbir şey çıkmaz. Burada güvenilmeyenler: kopyayı saklayan sunucu, kopyanın geldiği sunucu ve aralarındaki hat.

- **Kim açabilir**: yalnızca sahibi. Anahtarlar sahibin bilgisayarında yapılır, hiçbir zaman bir sunucuda ya da açık halde bir diskte durmaz. Kilit ML-KEM-768 ile X25519'dur, daha zayıf anahtarlar reddedilir; bugün alınan bir kopyayı ileride kuantum bilgisayar da açamaz. Sürüm anahtarı hiçbir kopyada yoktur.
- **Kim alabilir**: ağ anahtarı olan (`network/copies.cpp`), bir adres için saatte 30 dosya ve günde 600 paket, herkes birlikte günde 2000 paket. Boyutları, zamanları ve makinenin ne olduğunu öğrenir.
- **Oyuncuların dosyaları**: her biri yalnızca indekste duran kendi AES-256 anahtarıyla kilitlenir, indeks de kilitli kopyanın içindedir. Birçoğu 32 MB'lık bir pakette durur, son paket tam bir megabayta doldurulur: paketleri saklayan ne adları, ne kaç dosya olduğunu, ne de birinin ne kadar büyük olduğunu görür. Paket listesinin hash'i imzalananın parçasıdır ve bir paket hash'inin adını taşır. Silinen bir dosyanın sonraki hiçbir kopyada anahtarı yoktur ve hiçbir kopya dört haftadan eski değildir. Bir hesap bu sürede elinde olandan ve yerin onda birinden fazlasını içeri alamaz (`may_write`); her gün silip yeniden yazmak başka kimseyi dışarı itmez.
- **Bunun için depoyu kim okur**: yalnızca sunucunun kendi root'u. Yollar (`storage/objects.cpp`) bu makineye, TLS olmadan ve yalnızca 256 bitlik bir token'la cevap verir; token her çalışmada yenidir ve sonunda gider. `/api` dışında dururlar, yani Caddy kimseyi oraya götürmez.
- **Kim koyabilir**: saklayan, root'un sahibinden aldığı imza anahtarlarına inanır. Önce imza gelir, sonra ad, yalnızca artan ve saatten ileride olmayan bir numara, boyut, kilitlendiği anahtarlar ve dosyanın hash'i.
- **Kim kaldırabilir**: dışarıdan hiç kimse, böyle bir yol yoktur. Kopyalar yaşlarıyla gider; yaş, kimsenin geri alamayacağı numaralarla sayılır. Sınırın üstünde yeni kopyalar iki yeri paylaşır ve eskiler kalır; içine girilmiş bir sunucu yalnızca o iki yeri çöple doldurabilir. Diskte 3 GB ya da onda biri, hangisi büyükse, boş kalır. Bir paket listesi, adlandırdıklarına yer olandan uzun değildir; bütün kopyaların listeleri belleğe sığar.
- **Sunucu programı** (`ansekai` kullanıcısı) yalnızca kendi sunucusunun kopyalarını okur: başkalarınınkini, imza anahtarını ve çalan adresleri okuyamaz. Saklayanın unit'i yetkisiz (capability olmadan) çalışır ve iki klasöre yazar.
- **Alarm sessizliktir**: saklayan, yeni kopya gelince dışarıdaki bir adresi çağırır; yani ne yok olan ne de yalan söyleyen bir sunucu sahibinin duymasını engelleyebilir. Çağrıyla birlikte sunucular hakkında hiçbir şey gitmez.
- **Sahibin bilgisayarı** hiçbir şeyi bir sunucunun sözüyle almaz: etiketler bildiği anahtarlarla kontrol edilir, kopyadan yalnızca tanınan dosyalar çıkar, döküm yetkisiz ve ağsız bir kullanıcı olarak çalışır, SSH agent olmadan gider, ve yeni imza anahtarı olan sunucuya ancak adı yazılınca inanılır. Önceki anahtar bundan sonra yalnızca o andan önceki kopyaları kanıtlar, gelecekten gelen bir kopya da kullanılmaz. Her çağrının bir süresi ve boyutu vardır, sorulan adresler sahibin kendi listesinden gelir; bu yüzden içine girilmiş bir sunucu sahibi başka bir sunucunun kopyasından alıkoyamaz. Bir sunucunun cevabından ya da hatalarına yazdığından terminale düz harflerden başka bir şey ulaşmaz. Kopyadaki dosya indeksi, her biri bir boyutla sınırlı satırlar halinde okunur.
- **Sahibin bilgisayarı da gitti**: başka bir yerdeki bir bellekte duran ikinci anahtarın yanında sunucuların listesi ve imza anahtarları vardır. İkisi de sır değildir, parola olmadan da anahtar hiçbir şey açmaz.

### Başka bir makinede bir sunucu

`deploy/restore.sh` bir sunucuyu kopyasından geri getirir (`main`, `node`) ve çalışan birini taşır (`move`). Burada güvenilmeyenler: kopyanın geldiği sunucu, çünkü orada biri root olmuş olabilir; onu saklayan sunucular; birbirleri hakkında söyledikleri; ve hat. Yeni makineye, sahibi sağlayıcısına ne kadar güveniyorsa o kadar güvenilir.

- **Bir sunucudan asla iki tane olmaz.** Birbirlerinden oyuncuların kayıtlarını alırlardı. Bir taşıma, sunucudan bir şey başka yerde başlamadan önce eski makineyi kapatır: root'un bir klasörü her unit'i, her kurulumu ve programın kendisini orada başlamaktan alıkoyar, yeniden başlatmadan sonra da. Yok olmuş bir sunucu için diğer her sunucuya eskisini duyup duymadığı sorulur ve sahibi onun kapalı olduğunu söylemek zorundadır. Yenisi başlamadan hemen önce buna bir kez daha bakılır, kesilmiş bir çalışma günler sonra sürebilir. Taşınan bir sunucunun odalarını bekleyen şey, taşıma geri alınınca her şeyden önce durdurulur. Yine de başlarsa: bir sunucu başlarken ve dakikada bir kendi adına kimin orada olduğunu sorar (`network/life.cpp`), ikisinde de olan anahtarla imzalanmış daha sonraki bir ömür onu durdurur. `ansekai-release` bunu olduğu gibi anlar ve sormayacak olan eski bir sürüme dönmez. O anahtar olmadan hiç kimse bir sunucuyu bu yolla durduramaz, yalan söyleyen bir ad sunucusuyla da. Geri gelen bir main'in anahtarları yenidir, bu yüzden cevabında onların yerine yalnızca kök anahtarın imzaladığı [kağıdı](#main-hangi-makine) bulunur: eskisi, ona söyleyecek başka bir sunucu kalmadığında da durur.
- **Yalan söyleyen tek bir sunucu** sahibini bir sunucuyu geri getirmekten alıkoyamaz: eskisini duyduğunu söyleyen tek bir sunucunun adı söylenir ve o dışarıda bırakılabilir, daha fazlası `--throw-out` ile. Söylediği bir sayı yalnızca sınırlar içinde sayılır ve aracın kendisi adını yazar: bir main numarası kök anahtarın imzaladığı bir kağıtla, bir sürüm kanıtlanandan en çok 5000 yukarıda, bir an şimdiden sonra değil. Sonu olmayan her biri main'in bir daha hiç başlamamasına yol açardı. Ağdan çıkarılmış olan, sahibinin tanıdığı bir sunucuysa ona yeniden sorulur.
- **Bir main'i yalnızca sahibi yapar**: bunun için kök anahtar gerekir. Bir kopyada, nasıl açılmış olursa olsun, başka bir makineyi main yapan ya da sürüm imzalayan bir anahtar yoktur.
- **Kopyadan çıkan** hiçbir yerde çalışmaz. Ayarlar sahibin bilgisayarında metin olarak okunur, yalnızca bilinen adlar olabilecek değerlerle yeni dosyalara yazılır ve bir yere götürenler gösterilir. Sahibin başka bir sunucusuna götüren bir ad dışarıda kalır, taşıma da ilk kopyayla sonuncusu arasında neyin değiştiğini gösterir. Dosya indeksi, paketlerinde olandan çok bayt vermez. Veritabanının parolası ve frontend sırrı yenidir. Sertifikalardan yalnızca bu sunucunun adlarına ait düz dosyalar alınır. Döküm `ansekai` rolüyle girer, indeks ve dosyalar veridir. `root.pub` ve yedek anahtarları sahibin bilgisayarından gelir.
- **Hangi sürüm çalışır**: çalışan bir sunucudaki en yeni sürüm; kök anahtarla kanıtlanmış, bu işlemci türü için, ve sunucunun çalıştırdığından eski olmayan. Taşımada eski makineninkidir, ama hangi sürüm anahtarlarının durdurulduğunu her sunucu söyler: eskisinin içindeki biri bunu söylemezdi. Numarası kurulumdan önce yazılır, yani daha eskisi ilk andan itibaren reddedilir.
- **Birinin girmesinden sonra** `--sign-out` bir hesabın her oturumunu bitirir; ne sertifika ne de kopyaları imzalayan anahtar birlikte gelir. Bir node ağın anahtarlarını da bırakır: onlar kimdeyse diğer herkes için o node odur. Bir kod bekler; kodu yapan basış, node geri gelmeden önce main'e eski anahtarları unutturur ve yeni ortak anahtarlar yapar (`POST /api/admin/network/invite` içinde `again`, adminin onayıyla). Oyunları üzerinde kalır, yeni oyun alıp almadığı da adminin ayarladığı gibi durur. Oyuncular girişli kalır; token'ları veritabanında yalnızca hash olarak durur ve bir misafirin başka bir şeyi yoktur. Hırsızın veritabanından okuduğu bilinir kalır: `secret.key` kalmak zorundadır, ayarlardaki parolalar da alındıkları yerde değiştirilmelidir.
- **Geride ne kalır**: açık kopya sahibin bilgisayarının belleğinde ve yeni makinenin tek bir klasöründedir, sunucu başlamadan ikisinden de gider. Eski makine, `move --done` orada silene ya da sahibi makineyi snapshot'larıyla silene kadar her şeyi tutar.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Eski bir makine, ya da eski bir kopyası olan bir hırsız, sunucuyu oynar | daha sonraki ömür ya da main'in numarası kazanır, ad da yeni makineye götürür |
| S | Bir sunucu yeni makineye eski ya da sahte bir sürüm verir | kök anahtar, bütün sunucuların en yüksek numarası, kopyadan eski olmayan |
| T | `install.conf` içinde komutlar, `ansekai.env` içinde `LD_PRELOAD` gibi adlar, Caddy'nin klasöründe linkler | metin olarak okunur, yalnızca bilinen adlar, yalnızca düz dosyalar |
| T | Bir adım yanlış makineye ya da başka bir çalışmaya rastlar | her çalışmanın kendi numarası vardır, makinedeki klasör onu adlandırır |
| R | Bir sunucuyu makinesinden kim aldı | `/etc/ansekai/moved` ne zaman ve nereye gittiğini söyler |
| I | Bir sunucunun sırları ayrıldığı makinede kalır | `move --done`, ve makineyi snapshot'larıyla silmeyi söyler |
| D | Ortasındaki bir kesinti çalışan sunucu bırakmaz | eski makinede bitirilemeyen orada geri alınır ve kimse bakmazken kesin olarak durmaz; geri kalan her şey aynı komutla sürer |
| D | Bir sunucu, ardından hiçbir şeyin gelemeyeceği sayılar, adlar ya da bir indeksle cevap verir | her biri için sınırlar, adı söylenir, gerisi onsuz sürer |
| E | Kopya yeni makinede hak kazanır | döküm sunucunun rolüyle, ilk başlangıç onun kullanıcısıyla |

| STRIDE | Bir kopyaya yönelik tehdit | Önlem |
|---|---|---|
| S | Başka sunucu adına kopya | her sunucu için sahibin verdiği imza anahtarı; ad imzalı metindedir |
| T | Kopya kesilir, değiştirilir ya da yerine eskisi konur | imzalı metinde hash ve boyut, yalnızca artan numara, diskte ad ancak son bayttan sonra |
| T | İçine girilmiş sunucu iyi kopyaları dışarı iter | kopyalar yalnızca yaşlarıyla gider, sınır durdurur ama silmez |
| R | Bir sunucu farklı kişilere farklı kopya imzalar | `restore.sh list` onları karşılaştırır |
| I | Kopya saklayan sunucunun içine girilir | kopyalar kilitlidir, anahtar orada değildir; tek boydaki paketler dosyalar hakkında bir şey söylemez |
| I | Sunucudaki bir program root'un yollarından bütün oyunların dosyalarını okur | yalnızca root'un ve sunucunun okuyabildiği bir token, yalnızca yedek çalışırken, asla TLS ya da Caddy üzerinden değil |
| I | Ağ anahtarı başka adrese gider | sertifikası kontrol edilen HTTPS, yönlendirme izlenmez |
| D | Sunucu çöp gönderir, bayt damlatır ya da sonu yoktur | her sunucu ve kopya için sınır, her biri için süre, önce yere bakılır, biri diğerini bekletmez |
| D | Bir üye gün boyu kopya indirir | bir adres ve herkes için sınırlar, saatte ve aynı anda |
| E | Kopyanın içindeki, sahibin bilgisayarında çalışır | yalnızca tanınan dosyalar, yetkisiz kullanıcı olarak, varsa ağsız konteynerde geri konur |

## 12. Oyunların mailleri

Bir geliştirici oyununa kendi mail hesaplarını bağlar ya da sitenin bir domain'inde adres alır; oyuncuların kodları ve sunucu kodunun mailleri buradan gider (`backend/src/game_mail/ARCHITECTURE.tr.md`). Amazon'la konuşmak dışında her şey oyunun home'undadır. Burada güvenilmeyenler: geliştiricinin mail sunucusu ve adı, geliştiricinin yazdığı şeyler, sunucu kodu, oyuncuların adları ve adresleri, bir maili ya da linkini elinde tutan herkes.

### Bir mail hesabının girişi

- Parola, sunucunun anahtar dosyasıyla, hesabın id'si, host, port ve kullanıcı adıyla tek bir metin içinde AES-256-GCM ile kilitlenir (`game_mail/accounts.cpp` içindeki `locked_text`). Yalnız tam olarak bunlar için açılır (`login_of`), yani değiştirilmiş bir satır onu başka yere götürmez. Anahtar dosyası yoksa hesap kaydedilmez.
- Hiçbir route onu geri vermez. Başka bir host, port ya da kullanıcı adı onu yeniden ister, yani tek başına bir oturum hesabı başka bir sunucuya yöneltemez.
- Sayfaya yalnız sahibin kendisi ulaşır: deploy anahtarı değil, bir programın token'ı değil, bir node'da da yalnız main'in bunu söyleyen bir bileti (`game_mail/routes.cpp` içindeki `caller_of`).
- Hesaplardaki her tür değişiklik için sahip, oyun başka bir sunucuda olsa da sitenin bir mailini alır (`tell_owner`).
- Silinen bir oyun parolaları hemen kaybeder (`forget_logins`).

### Bir mail sunucusuna giden yol

- Her soketin adresine açılırken bakılır (`game_mail/smtp.cpp` içindeki `open_socket`, `game_mail/guard.cpp` içindeki `may_connect`): yalnız herkese açık internetin IPv4'ü, bir mail için yalnız bir adres, proxy yok. Bir adın önce ya da sonra nereye çıktığı sayılmaz.
- Girişten önce TLS 1.2 ya da yenisi ve o ada ait bir sertifika. TLS'ten önce söylenen unutulur. İçinde yalnız PLAIN ve LOGIN vardır, giriş istemeyen bir sunucu metni almaz.
- Bir konuşmanın 30, bir metnin cevabının 120 saniyesi, bir maile verilen bütün cevapların 64 KiB'ı vardır; sonra kendine ait bir saat soketi bitirir (`Watch`). Konuşan thread'ler veritabanını hiç tutmaz ve yavaş sunucuların, diğerlerinin 48 thread'inden ayrı 16 thread'i vardır.
- Bir müşterinin bir saatte beş reddedilen girişi vardır. Bir cevaptan yalnız üç rakam saklanır ve gösterilir.
- `ANSEKAI_MAIL_TEST`, `.test` altındaki tek bir adı loopback'in tek bir adresine götürür; başka her ayar sunucunun açılışını bitirir.

### Bir maile ne girer

- Her adres, satır ve ad, kaydedilirken ve mail yazılırken yeniden tek bir katı biçimden geçer (`game_mail/forms.cpp`, `write_letter`): tek adres, satır sonu yok, kontrol karakteri yok, metni çeviren işaret yok, gönderen adında adres yok. Her gövde base64'tür.
- Geliştirici bilinen parçaları bir araya koyar ve asla HTML yazmaz. Her alanı sunucu kontrol eder (`game_mail/template.cpp`) ve HTML'i sunucu yazar (`game_mail/page.cpp`). Her metin, her dilinde `html_text`'ten geçer ve bilinmeyen bir alan şablonu reddettirir. Bir parçanın görünümü altı rakamlı bir renk, sınırları olan bir sayı ya da bir yazı tipinin adı gibi birkaç sabit kelimeden biridir, bir stile başka hiçbir şey ulaşmaz. Bir düğme `https`'e ve geliştiricinin bir host'una gider, bir parametre yalnız host'un arkasında durabilir. Bir oyuncunun yazdığı bir değere, link'e dönüşmesini önleyen işaretler konur.
- Bir adresten gelen bir resim, geliştiricinin tasarımda adını verdiği bir host'ta `https` ile durur. Sunucu kodunun bir değeri, yalnız `picture` türündeki bir parametre olarak ve yalnız örneğinin host'unda adresin tamamı olabilir (`game_mail/template.cpp` içindeki `picture_from`). Böyle bir resmi mail uygulaması yükler, bu sunucu asla.
- Bir QR kod, geliştiricinin bir host'una giden bir link ya da harf, rakam, boşluk, `-` ve `_`'den oluşan bir kod taşır. İçinde değerler varken bir kez daha bakılır (`game_mail/filling.cpp` içindeki `filled_qr`), çünkü bir telefonun kamerası adrese benzeyen her şeyi açar. Bir oyuncunun yazdığı bir değer asla girmez ve kodun taşıdığı şey, resminin alt metninde ve mailin metin sürümünde durur.
- Mailin içinde giden resimler, parçalarına ayrılmış ve yalnız görünmesi için gerekeni taşıyan PNG'lerdir. Sunucu birini keserken ya da bir logo çizerken önce kenarlara bakar, en çok 1200 nokta, ve tam olarak onların istediği kadar bayta açar ya da hiç açmaz (`game_mail/pixels.cpp` içindeki `read_png`). Panel onları yalnız sahibe gösterir: `image/png` olarak, `nosniff` ve hiçbir şeyi çalıştırmayan bir politikayla.
- Ağdaki bir sunucunun adının altındaki bir adres gönderen olamaz (`of_the_site`).
- Kodlu maillerin sözleri sunucunundur, İngilizce ya da Türkçe; nasıl göründüklerini oyun tasarlar. Bir tasarım, geliştiricinin yazdığı bir metni, bir parametreyi, bir QR kodu ya da bir adresten gelen bir resmi almaz. Her söz içinde tam bir kez ve arkasındaki renkle yeterli karşıtlıkla durur; resimler ve boşluklar sözleri birbirinden uzağa itemez (`game_mail/template.cpp` içindeki `read_code_design`, `game_mail/templates.cpp` içindeki `pictures_of`).

### Oyuncuların kodları

- İstemci bir bilet alır, kod posta kutusuna gelir ve yalnız ikisi birlikte bir şey yapar (`players/codes.cpp`). Veritabanında biletin SHA-256'sı vardır, kod yoktur: sekiz harf (40 bit), mail yazılırken ve kontrol edilirken anahtar dosyasından gelen bir anahtarla ondan yapılır.
- Bir bilet için beş deneme; her biri karşılaştırmadan önce alınır ve karşılaştırma sabit zamanlıdır. Kimsede olmayan bir adres de bilet alır ve soru onun için de aynı cevabı verir.
- Bir oyuncu için bir türden on dakikada üç ve günde on mail. Kimsenin kanıtlamadığı bir adrese oyunun bütün mailleri birlikte sayılır. Bunun üstünde yeni bir parola için saatte bir tane kalır ve maili olmayan bir bilet gelen kutusundaki bir mailin koduyla açılır; yani kimse sorarak bir oyuncunun yolunu kapatamaz. Bir adres bir oyunda saatte 100, bir IPv6 hattı 300 kez sorar.
- Yeni bir parola her oturumu ve bekleyen her kodu kapatır (`close_access`). Bir oturum yalnız hesap hâlâ parolayla birlikte okunan sayıyı taşıyorsa açılır (`access_epoch`), yani yolda olan bir giriş hiçbir şey açmaz.
- Başka bir adres parolayı, eskisi kanıtlanmışsa eski posta kutusunun kodunu da ister. Bir Google hesabı kanıtlanmış bir adresi yalnız o posta kutusunu Google işletiyorsa alır.

### Sunucu kodunun mailleri ve oyuncuların tercihleri

- `ansekai.mail.send` bir oyuncunun adını söyler, asla bir adresin değil; ne kod ne loglar bir adres duyar. Mail yalnız oyuncunun kanıtladığı bir adrese gider ve hayır diyen bir oyuncuya asla gitmez. Hata veren ya da deneme olan bir çalışma hiçbir şey göndermez.
- Böyle her mailin altında iki link durur: bu tipte istemiyorum, bu adresten istemiyorum. Bir linkin 256 bitlik rastgele bir anahtarı vardır ve sunucunun bir anahtarıyla kilitlidir (`game_mail/choices.cpp` içindeki `link_with`): uydurma bir link veritabanına sorulmadan biter ve tablonun bir kopyası hiçbir şey açmaz.
- Bir linki açmak hiçbir şeyi değiştirmez, yalnız düğmesi değiştirir. Sayfada oyuncunun adresi yoktur, script çalıştırmaz ve hiçbir şey yüklemez. Mailin gittiği posta kutusundan söz eder: eski bir posta kutusu yenisi için hiçbir şeyi değiştirmez.

### Bizim adreslerimiz

Burada bütün oyunlar tek bir domain'i paylaşır. Bu yüzden biri onu diğerleri için bozamamalı ve başkası gibi görünememelidir.

- Amazon'la yalnız main konuşur (`game_mail/post.cpp`). Başka bir sunucu maili üye biletiyle ve yalnız kendisinde yaşayan bir oyun için verir. Adres, sahip, plan, limitler ve test kullanıcıları main'in veritabanından gelir; diğer sunucunun bunlar için söylediği sayılmaz.
- Bir ad 3 ile 32 arası harf, rakam ve tek tire alır. Sitenin adları, support gibi roller ve bilinen markalar kapalıdır, harf yerine rakam yazılsa da (`game_mail/ready.cpp` içindeki `closed_name`). Yalnız bir rol söyleyen, siteyi ya da bir markayı anan gönderen adı reddedilir. Bir kez mail atan ad oyununda kalır, oyun gidince 90 gün bekler.
- Kodun mailleri yalnız adresini bizim bir mailimizle ya da Google ile kanıtlamış oyunculara gider (`players.email_sure_at`). Bir geliştiricinin mail hesabı üzerinden gelen kanıt yalnız o geliştirici için geçerlidir, çünkü o hesabın sunucusu kodları okuyabilir. Başka bir adrese giden kod; resim, gönderen adı ve konusunda geliştiricinin sözünü taşımaz, diğerlerinden ayrı çıkar.
- Testler yalnız sahibine ve sunucunun bir sayfasında evet diyenlere gider. Davet, sitenin kendi mail sunucusundan ve onun sözleriyle gelir; bir daha asla diyene kimse yazamaz.
- Cevaplar yalnız sahibine ya da bir test kullanıcısına gider. Bir maile yalnız üç başlık eklenebilir, her biri tek bir biçimdedir.
- Bir hesabın her gün için bir sayısı vardır. Kodun mailleri bunun dörtte üçünü alır, kanıtlanmamış adreslere giden kodlar yüzde 90'da durur; yani yabancılar, adresini kanıtlamış oyuncuların payını bitiremez. Aynı basamaklar sitenin bir günde atabileceği bütün mailler için de geçerlidir.
- Her mail çıkmadan önce yazılır, bir oyun ve bir token için bir kez. Cevabı kaybolan mailler içinden yalnız oyuncunun istediği kodlar bir kez daha denenir, sunucu kodunun maili bir daha atılmaz.
- Geri dönenler, yalnız Amazon'un yazabildiği bir kuyruktan ve ait oldukları mailden tanınır. Olmayan bir posta kutusu bekletilir, bir maile spam diyen kutuya kodun maili bir daha gitmez. Mailleri zarar veren geliştirici tek başına durdurulur. Herkesi bekleten frende her posta kutusu bir kez sayılır, testler sayılmaz ve hiçbir geliştirici kendisini tek başına durduran sayıdan fazlasıyla katılmaz. Artı işaretli bir adresin başına gelen, o adresin arkasındaki kutuyu kapatmaz.
- Admin sayfasındaki anahtar, aynı ayarlarla bir geri dönüş ve bir şikâyet yolunu bulduktan sonra açılır ve bunu her gün yeniden dener. Kuyruktan haber gelmezse kodun mailleri bekler.
- Main'in veritabanı bunun için hiçbir oyuncunun adresini tutmaz, yalnız sunucunun anahtarıyla ondan yapılmış bir anahtar tutar.

| STRIDE | Tehdit | Önlem |
|---|---|---|
| S | Bir sahibin çalınmış oturumu oyuncuların kodlarını başka yere gönderir | başka bir sunucu parolayı yeniden ya da yeni bir giriş ister, bir hesap denemeden önce hiçbir şey göndermez, sahip bir mail alır |
| S | Sitenin ya da başkasının adına bir mail | gönderen yalnız bağlı hesaplardan, ağın adları yok, gönderen adında adres yok |
| S | Bizim adreslerimizden birinin destek ya da marka gibi görünmesi | kapalı adlar, gönderen adının kontrolü, bir ad tamamen geri alınabilir |
| S | Bir oyunun tasarımı kodlu bir maile başka bir şey söyletir | sözler sunucunundur, hepsi orada durur ve okunur, geliştiricinin metni yoktur |
| S | Bir kod tahmin edilir | 40 bit, bilet başına beş deneme, oyuncu, adres ve hat başına sınırlar |
| T | Bir değerde satır sonu ya da HTML | iki kez katı biçimler, base64, `html_text` |
| T | Bir değer düğmeyi başka yere götürür | yalnız link türündeki parametreler, host'un arkasında, `%XX` olarak, `..` yok |
| T | Bir değer bir QR kodu ya da bir resmi başka yere götürür | bir kod harf ve rakamlar ya da tasarımın host'una giden bir link taşır, bir resmin adresinin host'u örneğininkidir, ikisine de içinde değerler varken bakılır |
| R | Bir sahip değişikliği inkâr eder | sitenin bu değişiklik hakkındaki maili |
| I | Veritabanının bir kopyasındaki girişler | içinde olmayan bir anahtar dosyasıyla kilitli |
| I | Hangi adreslerin oyuncusu olduğu | herkes için aynı cevap, aynı bilet ve aynı sınırlar |
| I | Sunucu kodu ya da loglar adres öğrenir | bir kelime alırlar, asla bir adres değil; biten bir mail değerlerini ve biletini unutur |
| D | Hiçbir şey demeyen ya da hiç durmayan bir mail sunucusu | süre ve boyut sınırları, soketi bitiren bir saat, şeritler |
| D | Dev bir resme açılan küçük bir resim | her kenarda 1200 nokta, tam olarak onların istediği baytlar, okuyucunun üzerinde bir fuzzer |
| D | Bir oyun, resimleriyle göndericiyi meşgul eder | bir mailde üç boyut ve üç QR kod, şablon kaydedilirken ortaya çıkan sayılır, çizim gönderen thread'lerde yapılır, asla bütün oyunlar için çalışanda değil |
| D | Bir müşteri kuyruğu doldurur | aynı anda bir oyunun 2, bir müşterinin 6 hesabı, 1000 ya da 10000 bekleyen mail, dakika başına bir hız, en uzun bekleyen sıradadır |
| D | Bir posta kutusu mail seline uğrar | kimsenin kanıtlamadığı bir adrese günde on kodlu mail, bir oyuncuya günde on kod maili |
| D | Yabancılar bir hesabın gününü tüketir | kimsenin kanıtlamadığı adreslere kodlar yüzde 90'da, kodun mailleri yüzde 80'de durur |
| D | Bir geliştiricinin ortak domain'i herkes için bozması | testler yalnız kabul edenlere, kodun mailleri yalnız kanıtlanmış adreslere, her hesap için günlük sayı, geri dönüş ve şikâyetler buna yol açanı durdurur |
| D | Amazon'un yavaş ya da kapalı olması | çağrılar belli bir sürede biter, aynı anda az sayıda, birkaç hatadan sonra herkes için ara, kodların kendi yerleri var |
| E | Barındıranın ağına çıkan bir ad | her soketin adresi açılırken kontrol edilir |

---

Bu belge 2026-12-22 tarihindeki kod durumundan, bölüm 4, 9 ve 12 ise 2026-12-28 tarihindekinden yazılmıştır. Bir güven sınırı, route veya limit değiştiğinde güncelleyin.

## Bildirim

Bir güvenlik sorununu özel olarak bildirin, bkz. [SECURITY.md](SECURITY.md).
