# 5. Sözlük

Projenin her terimi, düz kelimelerle. Önce gruplar, sonda hızlı arama için alfabetik bir liste var. Her madde gerçek kodda ya da dokümanda nereye bakacağını söyler.

## Grup A: büyük kelimeler

| Terim | Düz anlamı |
| --- | --- |
| **Backend** | Bir oyunun oyuncunun telefonunda değil, uzaktaki bir bilgisayarda (sunucuda) çalışan kısmı. Hesaplar, kayıtlar ve çok oyunculu kısım orada yaşar |
| **Sunucu (server)** | Diğer bilgisayarlara cevap veren bir bilgisayar ya da üstünde çalışan program. Burada program `ansekai` |
| **İstemci (client)** | Sunucudan bir şey isteyen. Burada neredeyse hep bir SDK kullanan, telefondaki ya da bilgisayardaki bir oyun |
| **SDK** | "Yazılım geliştirme kiti": bir oyunun ağ kodu yazmadan Ansekai ile konuşabilmesi için içine koyduğu kütüphane. Native, Web, Godot, Unity |
| **API** | Bir programa sorabileceğin soruların listesi ve cevapların şekli. `/api/players/login` bunlardan biri |
| **Ansekai** | Bu projenin oyun backend'i (sunucu + panel + SDK'lar) |
| **Tsunagi** | Sunucunun altındaki motor: Linux io_uring ile ağ ve disk üzerinde baytları taşır |
| **Kura** | Dosyaların ve disk cache'in altındaki nesne deposu (minik bir S3) |
| **Kumi** | Panelin görsel betik sistemi: blokları ve çizgileri çizersin, Luau kodu üretir (`frontend/src/lib/kumi`; `backend/src/kumi` sadece grafiği doğrular) |
| **Luau** | Lua dilinin küçük, hızlı ve bir sandbox içinde güvenle çalıştırılabilen lehçesi. Sunucuda çalışan oyun kodu onunla yazılır |
| **Sasayaki** | Luau kodunu tamamlayan küçük bir yapay zeka modeli. Ayrı proje, Python betikleri |
| **Inkpop** | Ansekai üstünde Godot ile yapılmış örnek çiz-tahmin et oyunu |
| **Docs** | Dokümantasyon web sitesi; sayfalar admin tarafındaki Docs sekmesinde yazılır |
| **Panel** | Geliştiricinin oyunlarını yönettiği web sayfası. Dashboard da denir |
| **Site** | Herkese açık web sitesi (açılış sayfası, yasal sayfalar). Panelle aynı Next.js uygulaması |
| **Setup (kurulum)** | İlk açılışta makinenin kendisinde açılan, dili, bu sunucunun Main mi Node mu olduğunu ve `install.sh`'ın yazdığı kurulum kodunu soran sihirbaz |

## Grup B: insanlar ve anahtarlar

| Terim | Düz anlamı |
| --- | --- |
| **Admin** | Bu Ansekai kurulumunu işleten kişi. Gizli admin tarafı ondadır |
| **Açık admin tarafı** | Bir oturumun parolayı, doğrulayıcı uygulamasının kodunu ve maille gelen kodu verdikten sonra admin tarafını kullanabildiği sekiz saat |
| **Kritik iş** | Adminin, üçünü de yeniden soran bir değişikliği, örneğin bir sunucuyu çıkarmak. Maildeki kod yalnız bu isteği açar. Listesi `backend/src/site/critical.cpp` içindeki `kTable`'dır |
| **Geliştirici / sahip / hesap** | Panelde hesabı olan oyun yapımcısı. Oyunların sahibi |
| **Oyuncu** | Tek bir oyunun kullanıcısı. Geliştirici hesabıyla aynı şey değil |
| **Misafir (guest)** | E-posta ya da Google olmadan giren oyuncu. Sonra gerçek bir hesaba **yükseltebilir** ve aynı id'yi korur |
| **Oyun anahtarı (game key)** | Panelin SDK sayfasındaki anahtar. `X-Ansekai-Key` başlığında gönderilir. Sadece oyunu adlandırır. Sır değildir |
| **Token** | Girişten sonra bir oyuncuya (ya da hesaba) verilen ve `Authorization: Bearer ...` olarak gönderilen gizli metin. Sunucu yalnızca SHA-256 özetini saklar |
| **Oturum (session)** | Bir oyuncunun ya da bir link'in giriş yapmış hali. İstemci token'ı, sunucu gerisini tutar |
| **Deploy key** | Bir oyunun Settings sayfasında CLI için yapılan anahtar. Yalnızca o oyunun koduna ulaşır, kapsamlarla (read, write, publish, delete). `ansekai_dk_...` gibi görünür |
| **Katılım kodu (join code)** | Yeni bir sunucuyu ağa alan kod (`ansekai-join:<id>:<secret>:<main'in anahtarı>:<main'in adresi>` gibi). Admin onu Ağ sayfasında yapar, bir kez ve bir saat çalışır |
| **Ağ anahtarı (network key)** | Bir ağın her üyesinde duran sır (`ansekai-net:<id>:<secret>` gibi). Bir release almak için gösterilir, kimseyi ağa almaz |
| **Release key / root key** | Bir ağ için sürümleri imzalayan anahtarlar. Root key yapımcının bilgisayarında kalır ve sunucuların güvendiği sürüm anahtarları listesini imzalar (`deploy/README.md`) |
| **Hold (askıya alma)** | Admin bir hesabı 1, 7, 30 gün ya da süresiz **askıya alabilir** (panel salt okunur) ya da **yasaklayabilir** (giriş yok). Hesabın bütün oyunları her yerde durur (`docs/cluster.md`) |

## Grup C: sunucular ve ağ

| Terim | Düz anlamı |
| --- | --- |
| **Main** | Bir ağın ilk sunucusu. Site, panel, hesaplar, planlar ve oyunların listesi onda. Oyun da tutabilir |
| **Node** | Bir ağın başka her sunucusu. Sadece oyun çalıştırır. Her sayfa 404 döner |
| **Üye (member)** | Bir main ya da bir node |
| **Ağ (network)** | Birleşmiş sunucular. Tek sunucu, başka üyesi olmayan bir main'dir |
| **Bölge (region)** | Bir sunucunun adlandırılmış yeri, Europe gibi. Yeni bir oyun bir bölge seçer |
| **Home** | Bir oyunun ömür boyu yaşadığı üye. Oyunun her şeyi orada |
| **Standby main** | Main'i izleyen ve yerini alabilen ikinci bir sunucu |
| **Gossip** | Her sunucu her saniye rastgele bir üyeye UDP ile ping atar ve haberleri aynı küçük paketlerde yayar. Varsayılan port 4004. SWIM tabanlı (`docs/cluster.md`) |
| **Sertifika (bir üyenin)** | Main'in bir node için imzaladığı kâğıt: ad, rol, bölge, zaman ve açık anahtarı. Diğer üyeler kontrol eder |
| **Service ticket** | Main'in bir node'a yolladığı kısa imzalı kâğıt: "U kullanıcısı, G oyunu, M üyesi, T zamanına kadar". Panelin bir node'daki oyunlara işlem yapmasını sağlar |
| **Tanık (witness)** | Bir standby main'in gitti mi diye karar verirken sadece gördüğünü söyleyen üye |
| **Epoch** | Sadece artan bir sayaç. Main için: "active main, epoch 5". Sync nesneleri için: yeni bir yetkiyle yeni bir epoch |
| **Pending game** | Main'in başka bir sunucu için yazdığı ve henüz alınmamış oyun. Her 10 saniyede yeniden denenir, 2 dakika sonra bırakılır (`docs/cluster.md`) |
| **Release (sürüm)** | Bir main'in bir kez derleyip node'ların kurduğu imzalı paket (sunucu, kütüphaneler, panel, docs) |
| **Caddy** | `install.sh`'in Ansekai'nin önüne koyduğu web sunucusu; Let's Encrypt'ten sertifika alır |
| **systemd** | Servisleri başlatan ve yeniden başlatan Linux sistemi. Backend'in `WatchdogSec=60` ayarı var: bir dakika takılırsa yeniden başlatılır |

## Grup D: konuşma yolları

| Terim | Düz anlamı |
| --- | --- |
| **HTTP / HTTPS** | Sor ve cevapla. HTTPS, TLS içindeki HTTP |
| **TLS** | HTTPS'in şifrelemesi (tarayıcıdaki kilit) |
| **WebSocket** | HTTP'den başlayan, iki tarafın da konuşabildiği açık bir hat |
| **QUIC / HTTP/3** | UDP üstünde daha yeni bir taşıma |
| **WebTransport** | Tarayıcıların QUIC kullanma yolu: güvenilir bir akış artı kayıplı datagramlar. Sunucu tarafı: `backend/src/webtransport` |
| **TCP** | Güvenilir akış: baytlar sırayla gelir ya da bağlantı kopar |
| **UDP** | Söz vermeyen paketler. Hızlı. Gossip ve hızlı oyun link'leri onu kullanır |
| **Datagram** | Bir UDP paketi ya da güvenilmez bir QUIC mesajı |
| **Link** | Bir oyun istemcisinin doğrudan şifreli TCP ya da UDP bağlantısı. Modül `backend/src/link` |
| **Self protokolü / Self paketi** | Bir link'in paket biçimi: `[sürüm][oturum id][sayaç][mühür(tür, mesaj id, JSON) + 16 bayt etiket]` (`PROTOCOL.md`) |
| **Mühürleme / AEAD** | Bir mesajı şifrele ve kimsenin değiştirmediğini kanıtlayan bir etiket ekle. `PROTOCOL.md`'de listelenen şifreler: ChaCha20-Poly1305, AES-GCM, ARIA-GCM, AES-GCM-SIV |
| **Nonce / sayaç** | Tekrar etmemesi gereken bir sayı; her taraf kendi paketlerini sayar, böylece kopyalanmış bir paket reddedilir |
| **ML-KEM** | Kuantum bilgisayarların kırmaması beklenen bir anahtar değişimi (seviyeler 512, 768, 1024). TLS ile karıştırılır, ikisinin birden kırılması gerekir |
| **HKDF** | Sırlardan son bir anahtar üretme yolu. Link anahtarı `HKDF-SHA256(secret, salt = TLS anahtarı, "ansekai link key")` |
| **Wire biçimi** | Odaların JSON yerine kullanabildiği sıkıştırılmış ikili biçim |
| **JSON** | Veri için metin biçimi: `{"key":"level","value":3}` |
| **Push** | Sunucunun kendiliğinden başlattığı mesaj, "bu değer değişti" gibi |
| **Lane (şerit)** | Bir oyunun çağrılarını sıralı ve sınırlı tutan adlandırılmış hat (`X-Ansekai-Lane` başlığı). Portların thread havuzlarında şerit bir oyunun bir adresidir, bir oyunun bütün şeritleri thread'lerin bir kısmını paylaşır |
| **421** | HTTP durumu "yanlış sunucu". Home'un adresiyle gelir |
| **Callback** | Bir iş bitince çağrılsın diye verdiğin fonksiyon. Tsunagi'nin API'si callback tabanlı |
| **io_uring** | Bir Linux özelliği: çekirdek için ortak bir kuyruğa birçok iş koy, biten işleri başka bir kuyruktan oku. Az sistem çağrısı |
| **SQE / CQE** | io_uring'in gönderim kuyruğundaki bir istek / tamamlanma kuyruğundaki bir cevap |
| **Loop (Tsunagi)** | Bir io_uring halkası olan bir thread. Luau loop'u ile karıştırma |

## Grup E: oyun özellikleri (modüller)

Bir **modül**, bir oyunun açılıp kapatılabilen tek özelliğidir ve ona nasıl ulaşılabileceğini söyleyen bir **kip** (mode) taşır (`http`, `tcp`, `udp`, `websocket`, `webtransport`). Modüller: `auth`, `data`, `realtime`, `storage`, `cache`, `plugins`, `rooms` (`players/ARCHITECTURE.md`) ve `content` (`games/ARCHITECTURE.md`).

| Terim | Düz anlamı |
| --- | --- |
| **Player Data / bulut kayıtları** | Her oyuncu için bir değer deposu. Bir değer en çok 12 KB (`docs/cluster.md`) |
| **Realtime Database** | `config/version` gibi yollarda JSON değerlerden bir ağaç. İstemciler abone olup push alabilir. Kuralları, revizyonları ve yetişmek için bir `sync`'i var |
| **Revizyon** | Bir değerin değişiklik sayacı; istemciler kopyaları atlamak ve yetişmek için kullanır |
| **Storage / Dosyalar** | Oyuncuların ve oyunların dosyaları, ömür boyu id ile tutulur. Satırlar PostgreSQL'de, baytlar Kura'da |
| **Cache** | Hızlı geçici değerler. İki katman: bellek ve Kura ile disk. Yeniden başlatmada gider. Anahtarlar en çok 30 günlük bir `ttl` alabilir |
| **Content** | Yerelleştirme (dil başına metinler) ve uzaktan ayar. **Draft** (taslak) düzenlenebilir, **version** dondurulmuş ve numaralı, **live version** oyuncuların aldığı, **bundle** bir sürümün tek dili |
| **Mail hesabı** | Geliştiricinin kendi mail sağlayıcısındaki bir adres, oyunun ayarlarındaki Mail sekmesinde bağlanır. **Ana** olanı kodları gönderir. Modül `backend/src/game_mail` |
| **Ansekai adresi** | Bir oyunun sunucunun bir domain'i altında aldığı ad, `yourgame@ansekai.games` gibi. Mail hesabı istemez, main sunucusu ve Amazon SES üzerinden gider ve her mail biraz para tutar. Kodda adı `ready`'dir. Bu adresleri admin açar |
| **Testçi** | Bir geliştiricinin deneme maillerine evet demiş kişi. Bir Ansekai adresinden denemeler başka kimseye gitmez |
| **Mail şablonu** | Panelde parçalardan kurulan bir mail; tek tasarımı ve en çok 20 dilde metinleri vardır. Sunucu kodu onu `ansekai.mail.send` ile adıyla ve bir dilde gönderir |
| **Kod (bir oyuncunun)** | Maille gelen ve bir posta kutusunu kanıtlayan sekiz harf: unutulan bir şifre, kanıtlanan bir e-posta ya da yenisi için. Yalnız oyun istemcisinin aldığı **biletle** birlikte çalışır. Mailinin görünümünü oyun tasarlar, sözleri sunucunundur |
| **Plan** | Bir hesapta olan ve limitlerini belirleyen şey; bellek, bulut kaydı, tick, döngü gibi. Solo ücretsizdir; yeni bir sunucu Studio ve Live ile de başlar, başkalarını admin Planlar sayfasında yapar. Planlar `plans` tablosunda durur. Artık satılmayan bir plan, alan kişide kalır |
| **Fiyat kodu** | Bir planın satıldığı Paddle fiyatının `pri_...` kodu; ay ve yıl için birer tane, sandbox'ta ve gerçek parayla. Kalıcı olarak kendi planına aittir |
| **Kullanım (usage)** | Bir oyunun kullandığı (CPU süresi, tick, trafik, depolama). Sayılır ve fiyatlanır; sunucular onu main ya da Scylla üzerinden paylaşır |
| **Paddle** | `backend/.env.example` içinde adı geçen ödeme sağlayıcı ("Payments through Paddle"); anahtarı boşken kapalı kalır |
| **Unlimited (sınırsız)** | Bir sahibin kendi sunucusu için anahtar: her hesap sınırsız planı alır, fiyat yok |

## Grup F: Luau'da sunucu kodu

| Terim | Düz anlamı |
| --- | --- |
| **Plugin (eklenti)** | Bir geliştiricinin yüklediği Luau programı. **İşleyiciler** (handler) kaydeder: `rpc` (bir istemci adıyla çağırır), `hook` (`player.signed_in` gibi bir olayda çalışır), `job` (her N saniyede çalışır) |
| **RPC** | "Uzak prosedür çağrısı": istemci sunucuda çalışan bir fonksiyonu çağırır |
| **Hook (kanca)** | Bir olay olunca çalışan kod |
| **Job (iş)** | Bir eklentide zamanlayıcıyla çalışan kod |
| **Loop (Luau)** | Adımlar arasında hayatta kalan betik: `start`, `tick`, `stop`. Saniyede sabit sayıda çalışır |
| **Tick / tick hızı** | Bir döngünün ya da odanın bir adımı. Tick hızı saniyedeki adım sayısı: odalar için 1, 2, 4, 8, 16, 32, 64 ya da 128 (Solo en çok 8, Studio 32, Live 128) |
| **Oda (room)** | Canlı bir maç. Oyuncular katılır, sunucu `join`, `leave`, `message` Luau işleyicilerini ve `start`, `tick`, `stop` fonksiyonlarını çalıştırır |
| **Oda şablonu** | Bir odanın kayıtlı tarifi: Luau kodu, tick hızı, en çok oyuncu, ömür, eşleştirme ayarları, bağlantı kipleri, bir dünya |
| **Matching (eşleştirme)** | Oyuncuları yeni odalara gruplayan bellekteki bir bekleme sırası |
| **Remote room (uzak oda)** | Oyununun home'u olmayan bir üyede çalışan oda. Verinin **kopyalarını** tutar ve oyuncu verisini bir **lease** ile ödünç alır |
| **Lease (kira)** | Bir oyuncunun verisinin bir node'a ödünç verilmesi, böylece uzak oda her okumada home'a sormak zorunda kalmaz |
| **Ticket (oda)** | `rooms.join`'in verdiği, 60 saniye ve bir kez geçerli, tek bir odanın soketini açan kâğıt |
| **Sandbox** | Kod için kapalı bir kutu: sadece `ansekai.*`'ın izin verdiğini kullanabilir, süre ve bellek sınırları var |
| **Bytecode** | Derlenmiş Luau, eklenti id'si ve sürümüne göre bir önbellekte tutulur |
| **Transaction** | Hepsi olan ya da hiçbiri olmayan bir grup veritabanı değişikliği. Bir eklenti çalıştırması tek bir transaction'dır: iyi biterse commit, değilse rollback |
| **Publish / sürüm / live sürüm / rollback** | Taslağı kaydetmek bir şey yapmaz. Yayınlamak numaralı bir sürümü canlıya alır. Rollback eski bir sürümü geri koyar. Yeni odalar canlı sürümü alır; açık odalar başladıkları kodla biter |
| **Replica** | Bir odadaki, oyuncuların küçük değişiklikler olarak aldığı paylaşılan durum tablosu (`ansekai.room.state`) |
| **History** | Gecikme telafisi için bir odadaki son vuruş şekillerinin kısa bir halkası (`ansekai.history`) |
| **Jolt / Box2D** | Fizik kütüphaneleri: 3B için Jolt (`ansekai.physics`), 2B için Box2D (`ansekai.physics2d`) |

## Grup G: dünyalar, sync ve hile

| Terim | Düz anlamı |
| --- | --- |
| **World (dünya)** | Bir seviyenin durağan çarpışması (zemin, duvarlar, sabit nesneler), tek bir `AWLD` dosyasında; bir odanın Jolt dünyası hareketleri kontrol etmek için kullanır. Unity ya da Godot'tan gelen **kilitlidir**; panelde yapılan düzenlenebilir |
| **Sync / AnsekaiSync** | Bir nesneyi bir odanın her istemcisinde aynı yapan isteğe bağlı özellik. Unity ve Godot'ta bir bileşendir |
| **Authority (yetki)** | Eşlenen bir nesneyi kim hareket ettirir: **Player** (istemci hareket ettirir, sunucu kontrol eder ve olamayacak olanı geri alır) ya da **Server** (sunucu gerçek fizikle hareket ettirir) |
| **CastShape / raycast** | Jolt bir nesnenin şeklini kabul edilen yerden yeni yere dünyaya karşı "fırlatır". Bir çarpma, başarısız bir kontroldür |
| **Suspicion (şüphe)** | Başarısız kontrollerle büyüyen (ışınlanma 0.5, duvar 0.35 ...), zamanla sönen (20 sn'de yarısı) ve 0'dan 1'e gösterilen bir sayı. Oda kodu onu `cheat` olayında duyabilir |
| **Interest (ilgi)** | Her oyuncuya ne yollandığı: sadece ona önemli olan nesneler (`docs/worlds.md` 3. bölüm) |

## Grup H: veri ve depolama

| Terim | Düz anlamı |
| --- | --- |
| **PostgreSQL** | Ana veritabanı (tablolar, satırlar, SQL) |
| **Migration** | Tabloları değiştiren numaralı bir SQL dosyası. Kural: yazılmış bir migration'a asla ekleme yapma, sonraki numarayı ekle |
| **ScyllaDB** | Cassandra protokolünü konuşan, kopyalanan bir veritabanı. Bir ağın kullanımını ve loglarını tutabilir |
| **CQL** | Scylla'nın sorgu dili |
| **Nesne deposu / bucket / nesne** | Kura'nın modeli: bir bucket, anahtarlarla adlandırılmış nesneleri tutar |
| **ETag** | Kura'da bir nesnenin tamamının SHA-256'sı |
| **CRC32C** | Diskteki her parçanın hızlı bir sağlama toplamı |
| **Segment / snapshot** | Kura nesneleri segmentlere yazar, her değişikliği loglar ve belli baytlardan sonra logu bir snapshot'a çevirir |
| **Compaction (sıkıştırma)** | Kura çoğu çöp olan segmentleri yeniden yazar |
| **Silinmiş oyun** | Hemen durur, verisi 60 gün kalır, sonra her sunucu kendi oyunları için siler. Oyunun kaydı ve aylık kullanımı sonsuza dek kalır (`docs/cluster.md`) |

## Grup I: derleme ve test

| Terim | Düz anlamı |
| --- | --- |
| **CMake / Ninja** | C++ kaynağını programa çeviren araçlar. CMake tarifi yazar, Ninja çalıştırır |
| **Statik kütüphane / çalıştırılabilir** | `ansekai_core` bütün sunucu kodunun kütüphanesi, `ansekai` onu kullanan program |
| **Birim test** | Tek küçük bir fonksiyonu sınar, sunucu yok, ağ yok |
| **E2E (uçtan uca) test** | Gerçek sunucuyu başlatır ve gerçek istemcileri oynatır. `backend/tests/e2e`, Python |
| **Fuzzing** | Çökmeleri bulmak için bir programa rastgele çöp vermek. Yedi fuzzer: http request, luau, physics, picture, websocket, wire, world |
| **Sanitizer (ASan, UBSan, TSan, LSan)** | Testler çalışırken bellek hatalarını, tanımsız davranışı, veri yarışlarını ve sızıntıları yakalayan derleyiciye gömülü araçlar |
| **CI** | Her push'ta derleyen ve test eden GitHub robotu |
| **Soak** | Yavaş sızıntıları bulmak için çok uzun bir çalıştırma |

## Alfabetik hızlı dizin

Admin (B) | AEAD (D) | Ansekai (A) | Ansekai adresi (E) | API (A) | ASan (I) | Authority (G) | Backend (A) | Box2D (F) | Bucket (H) | Bytecode (F) | Cache (E) | Caddy (C) | Callback (D) | Sertifika (C) | CI (I) | İstemci (A) | CMake (I) | Maille gelen kod (E) | Content (E) | CQE (D) | CQL (H) | Kritik iş (B) | Datagram (D) | Silinmiş oyun (H) | Deploy key (B) | Geliştirici (B) | Docs (A) | E2E (I) | Epoch (C) | ETag (H) | Fuzzing (I) | Oyun anahtarı (B) | Gossip (C) | Misafir (B) | Hold (B) | Home (C) | Hook (F) | HKDF (D) | HTTP (D) | Inkpop (A) | Interest (G) | io_uring (D) | Job (F) | Join code (B) | Jolt (F) | JSON (D) | Kumi (A) | Kura (A) | Lane (D) | Lease (F) | Link (D) | Loop (D ve F) | Luau (A) | Mail hesabı (E) | Mail şablonu (E) | Main (C) | Matching (F) | Üye (C) | Migration (H) | ML-KEM (D) | Modül (E) | Ağ (C) | Ağ anahtarı (B) | Node (C) | Açık admin tarafı (B) | Panel (A) | Paddle (E) | Plan (E) | Fiyat kodu (E) | Oyuncu (B) | Player Data (E) | Plugin (F) | PostgreSQL (H) | Push (D) | QUIC (D) | Realtime Database (E) | Bölge (C) | Release (C) | Replica (F) | Revizyon (E) | Oda (F) | Oda şablonu (F) | RPC (F) | Sandbox (F) | Scylla (H) | SDK (A) | Self paketi (D) | Sunucu (A) | Service ticket (C) | Oturum (B) | Setup (A) | Standby main (C) | Storage (E) | Suspicion (G) | Sync (G) | Şablon (F) | Testçi (E) | Tick (F) | Ticket (F) | TLS (D) | Token (B) | Transaction (F) | Tsunagi (A) | UDP (D) | Kullanım (E) | Wire (D) | World (G) | WebSocket (D) | WebTransport (D)
