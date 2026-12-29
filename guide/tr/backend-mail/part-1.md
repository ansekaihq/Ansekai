# backend-mail — bölüm 1: mail kuyruğu (outbox) ve gönderici (mail.hpp, mail.cpp)

## Bu bölüm nedir

Ansekai (oyun backend platformu; paneli, geliştiricilerin oyunlarını yönettiği web sitesidir) insanlara e-posta gönderir. Giriş kodları, hoş geldin mailleri, yöneticiler için uyarılar, plan değişiklikleri ve benzerleri bu yolla gider. Bu modül mail sisteminin tamamıdır. İki dosyadan oluşur: herkese açık başlık dosyası `backend/include/ansekai/mail/mail.hpp` ve kod dosyası `backend/src/mail/mail.cpp`.

Ana fikir: bir istek hiçbir zaman mail sunucusuyla konuşmaz. Bir kod parçası mail göndermek istediğinde `mail::send` çağırır. Bu fonksiyon yalnızca `mail_outbox` veritabanı tablosuna bir satır yazar ve döner. Dört arka plan thread'i (`mail::run` başlatır) bekleyen satırları kodlardan başlayarak alır, mailin metnini oluşturur ve libcurl ile SMTP (standart mail protokolü) üzerinden teslim eder. Mail beklediği sürece ara vermeden devam ederler, yoksa 3 saniyede bir bakarlar. Mail sunucusu kapalıysa satır kalır ve giderek uzayan bekleme süreleriyle sonra yeniden denenir. Bir gün sonra satırdan vazgeçilir. Kuyruk veritabanında durduğu için sunucunun yeniden başlatılması hiçbir şeyi kaybettirmez.

Burada kullanılan sözler: "main", ana veritabanına ve panele sahip olan merkezi Ansekai sunucusudur. "Template" (şablon), bir mail türünün adıdır (örneğin `welcome`); her türün İngilizce ve Türkçe metni `content_of` içindedir. "Values" (değerler), bir şablonu dolduran küçük bir JSON nesnesidir (örneğin kod, saat, oyun adı). "Config" (ayarlar), başlangıçta yüklenen `core::Config` yapısıdır.

## Baştan sona nasıl çalışır

```
caller (auth, billing, games, site, usage ...)
   |  mail::send(db, "a@b.com", templates::kSignInCode, {code, minutes})
   v
INSERT INTO mail_outbox (to_address, template, language, values, priority, expires_at)
   .
   .   (at once while mails wait, else every 3 seconds; 4 threads side by side)
   v
mail::run  -> send_all -> send_waiting(db, config, oldest)
   |  UPDATE: claim up to 5 rows, sent_at IS NULL AND next_at <= now(), not expired
   |          codes first; every 4th batch takes what waits longest
   |  for each row:
   |     content_of(template, language, values, public_url)   -> Content
   |     message_of(config, to, template, content, tr)        -> full MIME text
   |           html_of(...)  plain_of(...)  attachment(logo)
   |     deliver(config, to, message)                         -> curl SMTP
   |  ok     -> UPDATE sent_at = now()
   |  failed -> attempts+1, next_at = now() + delay, last_error = curl text
   v
mail::run, once a minute:
DELETE old rows (sent over 30 days ago, unsent over 1 day old, or a code that ran out)
```

Başlangıç (`src/main.cpp` içinde): `mail::configure(config)` ayarları saklar, sonra bir `std::jthread` `mail::run(stop)` çalıştırır, o da göndericileri başlatır. Kapanışta süreç `std::_Exit` ile biter, gönderilmemiş olan tabloda bekler.

Herkese açık fonksiyonları kimlerin çağırdığı (grep ile kontrol edildi):
- `mail::configure`, `mail::run`: yalnızca `src/main.cpp`.
- `mail::enabled`: `src/auth/codes.cpp` (mail kodu vermeden önce bunu kontrol eder).
- `mail::client_address`: `src/auth/routes.cpp` (ziyaretçi adresini "giriş yapıldı" mailine koyar).
- `mail::send` / `mail::send_to_user`: `src/auth/routes.cpp`, `src/auth/codes.cpp`, `src/auth/deploy_keys.cpp`, `src/games/routes.cpp`, `src/usage/spend.cpp`, `src/site/pre_registrations.cpp`, `src/site/alerts.cpp`, `src/site/plan_requests.cpp`, `src/site/users.cpp`, `src/site/notify.cpp`, `src/billing/billing.cpp`, `src/jams/jams.cpp`, `src/jams/gifts.cpp`, `src/game_mail/routes.cpp` (`tell_owner`), `src/game_mail/testers.cpp`, `src/game_mail/post_routes.cpp`, `src/game_mail/post.cpp` (`stop`).

## Dosyalar

### `backend/include/ansekai/mail/mail.hpp` — mail modülünün herkese açık yüzü

Başlık dosyası hangi maillerin var olduğunu (şablon adları) ve dört fonksiyon ile `run` fonksiyonunu listeler. `core/config.hpp`, `db/database.hpp`, `http/request.hpp`, nlohmann json, `<stop_token>` ve `<string>` dosyalarını include eder. Her şey `ansekai::mail` namespace'indedir.

#### `namespace templates` (sabitler)
`inline constexpr const char *` türünde adların listesi. Metin `template` sütununda saklanır ve `content_of` içinde karşılaştırılır. Her birinin iki dilde (İngilizce `en`, Türkçe `tr`) bir konusu ve bir metni vardır.

| Sabit | Değer | Ne zaman kullanılır |
|---|---|---|
| `kWelcome` | `welcome` | Bir hesap oluşturuldu. |
| `kSignedIn` | `signed_in` | Biri hesaba giriş yaptı. |
| `kSignInCode` | `sign_in_code` | Girişi tamamlayan kod. |
| `kSignUpCode` | `sign_up_code` | Kayıt e-postasının gerçek olduğunu kanıtlayan kod. |
| `kResetCode` | `reset_code` | Yeni şifre için kod. |
| `kEmailCode` | `email_code` | Bir hesabın yeni e-postasının gerçek olduğunu kanıtlayan kod. |
| `kAdminCode` | `admin_code` | Admin tarafını açan ya da tek bir kritik işe izin veren kod. |
| `kAdminDone` | `admin_done` | Kritik bir iş yapıldı; her admine gönderilir. |
| `kPasswordChanged` | `password_changed` | Kodla yeni bir şifre belirlendi. |
| `kEmailChanged` | `email_changed` | Hesap başka bir e-postaya taşındı; eski adrese gönderilir. |
| `kAccountExists` | `account_exists` | Zaten hesabı olan bir adrese kayıt veya e-posta taşıma isteği geldi; kod yerine bu gönderilir. |
| `kPreRegistered` | `pre_registered` | Bir ön kayıt geldi. |
| `kPreApproved` | `pre_approved` | Yönetici kabul etti. |
| `kPreRejected` | `pre_rejected` | Yönetici reddetti. |
| `kGameCreated` | `game_created` | Bir oyun oluşturuldu. |
| `kGameDeleted` | `game_deleted` | Bir oyun silindi. |
| `kSecurityChanged` | `security_changed` | Bir oyunun oyuncularının giriş yapma veya token saklama biçimi değişti (deploy anahtarları ve bir oyunun mail hesapları da dahil). |
| `kPlanChanged` | `plan_changed` | Bir hesabın planı değişti. |
| `kJamEnding` | `jam_ending` | Bir game jam'in bir hesaba verdikleri birkaç gün içinde bitiyor. |
| `kJamGift` | `jam_gift` | Admin bir game jam'in katılımcılarına plan ya da bakiye verdi. |
| `kPlanRequested` | `plan_requested` | Bir hesap plan istedi; yöneticilere gönderilir. |
| `kPlanRequestRejected` | `plan_request_rejected` | Yönetici isteği reddetti. |
| `kPaymentsChanged` | `payments_changed` | Ödemeler veya fiyatlar değişti (üç biçim, bkz. `content_of`). |
| `kOverageLimit` | `overage_limit` | Bir oyun veya hesap aşım (overage) sınırına ulaştı. |
| `kAlert` | `alert` | Bir sunucu sorunu, yöneticilere gönderilir. |
| `kAccountHeld` | `account_held` | Hesap askıya alındı veya yasaklandı. |
| `kAccountReleased` | `account_released` | Hesap yeniden açıldı. |
| `kTesterInvited` | `tester_invited` | Bir geliştirici birine oyununun deneme maillerini yollamak istiyor; o kişiye gider. |
| `kMailLimitRequested` | `mail_limit_requested` | Bir hesap bizim adreslerimizden günde daha çok mail istedi; yöneticilere gönderilir. |
| `kMailLimitDecided` | `mail_limit_decided` | İsteği onaylandı ya da onaylanmadı. |
| `kReadyMailStopped` | `ready_mail_stopped` | Bizim adresimizden giden mailler bekliyor ve nedeni. |
| `kNotice` | `notice` | Geliştiricinin haber almak istediği bir olay, örneğin düşük bakiye. |

Not: başlık dosyasında `kAlert` üzerindeki yorum, tek satıra yapışmış üç yorumdur (uyarı, aşım ve ödeme yorumları birleşmiş); yalnızca ilki `kAlert` için geçerlidir.

#### `void configure(const core::Config &config)`
Tüm ayarların bir kopyasını, mutex ile korunan global bir değişkende saklar. Yalnızca mail alanları önemlidir. Başlangıçta bir kez çağrılır. `smtp_host` boşken hiçbir mail gitmez.

#### `bool enabled()`
Bir config saklanmışsa ve `smtp_host` boş değilse true döner. `send` tarafından ve auth içindeki kod veren kod tarafından kullanılır.

#### `void send(db::Database &database, const std::string &to, const char *template_name, const nlohmann::json &values = object())`
Bir maili kuyruğa koyar. Parametreler: veritabanı, hedef adres, bir şablon adı (`templates::` sabitlerini kullanın) ve values JSON'u. Bir şey döndürmez. Yan etkisi: `mail_outbox` tablosuna bir INSERT.

#### `void send_to_user(db::Database &database, const std::string &user_id, const char *template_name, const nlohmann::json &values = object())`
Aynısı, ama hesap kimliğiyle (id). E-postası olmayan bir hesaba hiçbir şey gönderilmez.

#### `std::string client_address(const http::Request &request)`
Ziyaretçinin adresi. `request.peer` döndürür.

#### `void run(std::stop_token stop)`
Gönderici thread'leri başlatır ve tabloyu temizler. Çağıran thread'i bloke eder.

### `backend/src/mail/mail.cpp` — kuyruğa yazıcı, mail metni oluşturucu, SMTP göndericisi

Dosya dört katmanlıdır: (1) her şablon için metin içeriği (`content_of`), (2) HTML ve düz metne dönüştürme (`html_of`, `plain_of`), (3) MIME paketleme (`message_of`, `attachment`, `picture`, base64 yardımcıları), (4) teslimat ve kuyruk döngüsü (`priority_of`, `deliver`, `send_waiting`, `send_all`, `run`). Özel olan her şey isimsiz bir namespace'in (anonymous namespace) içindedir.

#### Dosya düzeyindeki sabitler
İsimsiz namespace'in üstünde tanımlıdır (sondaki tabloya bakın): `kRound`, `kSenders`, `kBatch`, `kClaimMinutes`, `kOldestEvery`, `kTimeoutSeconds`, `kMaxDelayMinutes`, `kGiveUpAfter`, `kKeepSentFor`, `kCleanEvery`.

#### Global değişkenler `mutex`, `server`
`mutex`, bir `std::optional<core::Config>` olan `server` değişkenini korur. `configure` yazar, `current` okur.

#### `struct Content`
Bir mailin HTML veya metne dönüşmeden önce ne dediği. Alanlar: `subject` (konu), `title` (metin kısmının ilk satırı), `lines` (paragraflar; ilki her zaman selamlamadır), `facts` (bir kutuda gösterilen etiket/değer çiftleri, örneğin saat ve adres), `button` (düğme yazısı), `link` (düğmenin hedefi), `note` (düğmenin altındaki küçük yazı).

#### `std::string escape(const std::string &text)`
`& < > "` karakterlerini HTML için kaçırır (escape). HTML'deki her dinamik metin buradan geçer; böylece bir ad veya başlık HTML enjekte edemez. `html_of` tarafından kullanılır.

#### `std::string base64(std::string_view data)`
Düz base64 kodlayıcı (standart alfabe, `=` dolgusu). Metin gövdesi, HTML gövdesi, resim baytları ve ASCII olmayan başlık sözcükleri için kullanılır.

#### `std::string wrapped(const std::string &encoded)`
Bir base64 metnini 76 karakterlik satırlara böler, her satır `\r\n` ile biter (mail satırları kısa kalmalıdır).

#### `std::string greeting_name(const std::string &name)`
Kullanıcının kayıtta yazdığı görünen ad için güvenlik filtresi. Ad, site tarafından imzalanan bir maile girer; bu yüzden oraya konan bir cümle veya bağlantı Ansekai'den gelmiş gibi görünürdü. Ad yalnızca en fazla 32 baytlık geçerli UTF-8 ise (`wire::utf8`) ve her işaret bir harf, rakam, boşluk, `-`, `'`, `_` ya da başka bir alfabenin harfi ise (U+00C0'dan itibaren, yani Türkçe adlar çalışır) kullanılır. U+2000 ile U+2BFF arası (metnin yönünü çeviren işaretler, bir adresinkine benzeyen nokta ve eğik çizgiler, oklar, resimler), U+3000 ile U+303F arası ve U+E000'den sonrası (ASCII işaretlerinin geniş kopyaları ve başka resimler) dışarıda kalır. Aksi halde boş metin döner ve selamlamada ad olmaz.

#### `int priority_of(std::string_view template_name)`
Önce neyin gideceği. 0: `sign_in_code`, `reset_code`, `email_code`, bir kişi onları bekliyor. 1: `sign_up_code`, `account_exists`; böylece çok sayıda kayıt hesapların kodlarını bekletmez. 2: geri kalan her şey. `send` kullanır.

#### `std::string header_text(std::string text)`
Bir başlık (header) değerini, yani konuyu hazırlar. Önce `\r` ve `\n` karakterlerini boşlukla değiştirir: bu olmasa, bir üyenin gönderdiği uyarı başlığı header'ı bitirip yönetici mailine yeni header'lar ekleyebilirdi (header injection). Metinde ASCII olmayan herhangi bir bayt varsa `=?UTF-8?B?...?=` olarak (RFC 2047 tarzı) kodlanır, yoksa olduğu gibi döner. Dikkat: metnin tamamı bölünmeden tek bir kodlanmış sözcüktür; bu yüzden çok uzun ve ASCII olmayan bir konu uzun bir header satırı oluşturur (belirsiz: sunucuların bunu kesip kesmediği).

#### `std::string address_of(const std::string &mailbox)`
`Name <address>` alır ve `address` döndürür; açılı parantez yoksa metnin tamamını döndürür. Not: `<` işaretinden sonra `>` bulunamazsa metnin tamamını döndürür.

#### `std::string mailbox_header(const std::string &mailbox)`
From/Reply-To header değerini oluşturur. `<` yoksa metin olduğu gibi kullanılır. Varsa ad kısmının sondaki boşlukları kırpılır, `header_text` ile kodlanır ve `<address>` ile birleştirilir. Ad boşsa özgün mailbox döner.

#### `std::string text_of(const json &values, const char *name)`
Values JSON'undan bir string alanı okur. Alan yoksa veya string değilse boş döner. `content_of` içinde her yerde kullanılır; böylece eksik bir değer hata olmaz, yalnızca boş metin olur.

#### `Content content_of(template_name, language, values, site)`
Metnin kalbi. Parametreler: şablon adı, dil (`tr` Türkçe demektir, başka her şey İngilizce), values ve `site` (herkese açık URL, `config.public_url` değerinden). `dashboard = site + "/dashboard"` ve `login = site + "/login"` değerlerini ve selamlama satırını oluşturur: `Hello,` / `Merhaba,` veya filtrelenmiş bir adla `Hi NAME,` / `Merhaba NAME,`. Selamlama her zaman `lines[0]` olur. Sonra her şablon için bir dal vardır (kodda bu sırayla):

- `welcome`: hoş geldin metni, dashboard'a giden "Open the panel" düğmesi.
- `alert`: konu `state + ": " + title`; başlık `title`; verilmişse bir `detail` satırı; not, uyarı yollarının nerede ayarlandığını söyler (yönetici tarafındaki Setup sayfası). Values: `state`, `title`, `detail`.
- `overage_limit`: ücretli kullanımın ay sonuna kadar durduğunu söyler (plugin'ler, döngüler, odalar, Realtime Database, cache, dosya indirmeleri); oturum açma ve Player Data devam eder. Başlık, verilmişse `game` adını, yoksa "your account" ifadesini içerir. Dashboard'a düğme.
- `payments_changed` üç biçimdedir; hangi değerin var olduğuna göre seçilir (bu sırayla kontrol edilir): `prices` boş değilse (değer `production` ise canlı fiyatlar, değilse sandbox), sonra `enabled` boş değilse (`on` ise ödemeler açık, değilse kapalı), sonra `environment` kullanan varsayılan biçim (`production` canlı, değilse sandbox). Üçü de `When` (`time` + " UTC") ve `Address` bilgilerini gösterir ve "bunu siz yapmadıysanız yönetici şifresini değiştirin" notunu taşır.
- `signed_in`: saat ve adres bilgileri, şifreyi değiştirme notu.
- `sign_in_code`, `sign_up_code`, `reset_code`, `email_code`: ortak bir blok. `minutes`, `values.value("minutes", 10)` ile gelir (varsayılan 10; dikkat: `minutes` var ama sayı değilse bu bir hata fırlatır, ki çağıran bunu başarısız bir `send_waiting` turu olarak görür, bkz. Isıran şeyler). Her birinin kendi konusu, başlığı, satırı ve notu vardır (not, kodun N dakika çalıştığını söyler). Bilgi: `Code` = `code`.
- `admin_code`: `words` (bir liste; ilk satır kodun ne için olduğunu söyler ve konuda durur: "Ansekai admin: sg-1 sunucusunu ağdan çıkar"), bilgiler `account`, `address`, `time` ve en sonda `code`; `minutes` ve bunu sen istemediysen ne yapacağın notta.
- `admin_done`: kod olmadan aynı sözler ve bilgiler.
- `password_changed`: oturumların kapatıldığını, `keys` 0'dan büyükse oyunların kaç deploy anahtarının çalışmaya devam ettiğini söyler; login'e düğme.
- `email_changed`: yeni e-postayı (`email` değeri) belirtir; eski adrese gönderilir.
- `account_exists`: `purpose`, `auth::codes::kSignUp` değerine eşitse birinin kayıt başlattığını söyler; değilse başka bir hesabın buraya taşınmak istediğini söyler. Login'e düğme.
- `pre_registered`, `pre_approved` (login'e düğme), `pre_rejected`.
- `game_created`: konu oyun adı + "is ready"; `Game` bilgisi ve `region` boş değilse `Region`; "Open the game" düğmesi.
- `game_deleted`: "Gone for good on" bilgisi = `purge` değeri; not, verinin o zamana kadar saklandığını söyler.
- `security_changed`: `change` değerini okur: `deploy_key` (eylem `created`, `scopes`, yoksa silindi; Key ve Scopes bilgileri ", " ile birleştirilir), `mail_account` (eylem `saved`, `deleted` veya `main`; bir kayıt adres söylediyse Address bilgisi), `auth_method` (`method` değeri `email_password`, `guest`, `google` veya ham değer; `enabled` bool), `google_clients` (`clientIds` listesi, boşsa "None"), `guest_cleanup` (`days`, 0 = Off) ve başka her değer token ayarları olarak ele alınır (`type`, `days`, 0 = Forever). Daldan sonra konuyu, başlığı ayarlar, `Game` bilgisini en başa ekler, bir not ve dashboard'a düğme ekler.
- `plan_changed`: `plan` içeren başlık.
- `jam_ending`: `jam`, `date` ve `game`. `game` doluysa o günden sonra bu oyunun plandan sayıldığını, planın limitleriyle devam ettiğini ve hiçbir şeyin silinmediğini söyler. `game` boşsa yalnızca bir oyunluk fazladan yer biter. Game jam, Game (verilmişse) ve Ends bilgileri; düğme `dashboard + "/plans"` adresine. [backend-jams](../backend-jams/part-1.md#settle_soon-runstop) thread'i gönderir.
- `jam_gift`: `jam`, planda `plan`, `months` ve `until`, bakiyede `amount`. Ne olduğunu, ücretsiz olduğunu ve sonrasını söyler. Game jam, Gift ve Until ya da Lasts bilgileri; düğme panele ya da `dashboard + "/balance"` adresine. Hediyeyle ilgili tek mail budur, yanında `plan_changed` gitmez. [backend-jams](../backend-jams/part-1.md#hediyeler) gönderir.
- `plan_requested`: yöneticilere; Account (`account`, hesabın e-postası), Kind (`kind`), Plan bilgileri. Başvuruda yazılanlar (ad, şirket) admin tarafındaki Plan başvuruları sayfasında kalır.
- `tester_invited`: birine bir oyunun deneme maillerini almak isteyip istemediğini sorar. `account` geliştiricinin e-postasının bir kısmı, `link` cevabın verildiği sayfadır. Onay olmadan hiçbir şeyin gelmeyeceğini ve günde en çok 5 tane geleceğini söyler. İlk satırı düz bir merhabadır, `why` adresi bir geliştiricinin yazdığını söyler ve içinde geliştiricinin tek bir kelimesi yoktur.
- `mail_limit_requested`: yöneticilere; Account (`account`) ve Mails a day (`wanted`) bilgileri. Hesabın bunu ne için istediği yalnızca admin tarafındaki Mail sayfasında durur.
- `mail_limit_decided`: `granted` varsa bütün oyunlar için toplam yeni günlük sayı, yoksa hayır cevabı ve kendi mail hesabının bağlanabileceği. Dashboard'a düğme.
- `ready_mail_stopped`: `why` `bounces`, `complaints`, `amazon` ya da başka bir şeyse admin demektir; `level` `texts` ya da `all`: `all` ise kodlar da gitmez. Dashboard'a düğme.
- `plan_request_rejected`: `plan` adını belirtir; dashboard'a düğme.
- `account_held`: `status` değeri `banned` ise "banned", değilse "suspended"; Until bilgisi (`until`, boşsa "For good"), verilmişse Reason.
- `account_released`: tekrar hoş geldin metni.
- `notice`: konu ve başlık `title`; satır `text`; düğme `dashboard + "/balance"` adresine. İkisi de çağıranın zaten yazdığı metinlerdir (bilerek yalnızca İngilizce).
- Başka her şey: konu ve başlık ham şablon adıdır (bilinmeyen bir ad bile bir şey göndersin diye güvenli bir yedek).

Uç durumlar: `values` bir nesne olmalıdır (çağıran `send_waiting`, ayrıştırma başarısız olursa yerine `{}` koyar). Metinler burada hiçbir zaman kaçırılmaz (escape edilmez); kaçırma `html_of` içinde olur.

#### `std::string html_of(content, tr, site, reply_to, logo)`
HTML mailini oluşturur. Mail uygulamaları çoğu CSS'i yok saydığı için tablolar ve satır içi stiller kullanır. Yazı tipleri DM Sans (gövde) ve Fredoka (başlık) olup uygulama izin verirse Google Fonts'tan yüklenir, yedek olarak Helvetica/Arial vardır. Yerleşim: isteğe bağlı logo resmi (`cid:logo@ansekai`, 28x28) ve "Ansekai" sözcüğünü içeren bir üst satır; paragrafları (ilki koyu, diğerleri gri), bilgiler tablosunu, oklu (`&rarr;`) hap biçimli bir düğmeyi ve not kutusunu içeren bir gövde; bir cümle ("bu maili Ansekai hesabınızla ilgili olduğu için alıyorsunuz" ya da içeriğin `why` alanı doluysa o), bağlantı olarak site host'u ve `reply_to` boş değilse bir "Support" `mailto:` bağlantısı içeren bir alt bilgi. Gizli bir preheader div'i (gelen kutusu listelerindeki önizleme metni) ikinci satırı, yalnızca tek satır varsa başlığı taşır. Tüm dinamik metin `escape` içinden geçer. Host, site URL'sinin `scheme://` kısmı olmayan halidir.

#### `std::string plain_of(const Content &content)`
Yalnızca metin sürümü: başlık, boş satır, her satır, `label: value` satırları, `button: link`, not. Kaçırılmaz (düz metin).

#### `const std::string &picture(const std::string &name)`
`ANSEKAI_SOURCE_DIR "/mail/" + name + ".png"` dosyasını diskten bir kez yükler ve kendi mutex'i ile korunan statik bir map'te önbelleğe alır. `ANSEKAI_SOURCE_DIR`, CMake'te ayarlanan `backend` klasörüdür (repodaki dosya `backend/mail/logo.png`). Eksik dosya boş bir string olarak önbelleğe alınır (yani logo eklenmez). Map içine bir referans döndürür; map girdileri hiç silinmediği için geçerli kalır.

#### `std::string attachment(boundary, name)`
Bir MIME parçası: satır içi (inline) PNG, base64, `Content-ID: <name@ansekai>`. Yalnızca `logo` için kullanılır.

#### `std::string message_of(config, to, template_name, content, tr)`
SMTP'ye hazır tüm e-postayı oluşturur. Header'lar: `Date` (UTC), `From` (`mailbox_header` ile), `To`, `Reply-To` (yalnızca ayarlıysa), `Subject` (`header_text` ile), `Message-ID` (rastgele token + `@` + From adresinin alan adı), `X-Ansekai-Mail` (şablon adı), `MIME-Version` ve rastgele bir boundary ile (`ansekai-` + `auth::random_token(12)`) `Content-Type: multipart/alternative`. Gövde: önce base64 bir `text/plain` parçası, sonra base64 HTML'i ve (`logo.png` yüklendiyse) satır içi logoyu taşıyan bir `multipart/related` parçası. Yalnızca metin gösteren bir mail uygulaması related parçasını atlar. Uyarı: `from.substr(from.find('@') + 1)` ifadesi, From ayarında bir `@` olduğunu varsayar; yoksa alan adı metnin tamamı olur (find npos döndürür, +1 ile 0'a döner). Ayrıca `to`, `To:` header'ına yazıldığı gibi girer; `send` yalnızca içinde `@` olup olmadığına bakar (belirsiz: çağıranların bunu daha fazla doğrulayıp doğrulamadığı; bu yüzden satır sonu içeren bir `to` sorun olabilir, `send` bunu temizlemez).

#### `struct Upload`
Mesaja bir işaretçi ve bir `offset` tutar; curl read callback'inin durumudur.

#### `std::size_t read_upload(char *buffer, size, count, void *pointer)`
libcurl `READFUNCTION` callback'i. Mesajın sonraki parçasını curl'ün tamponuna kopyalar ve kaç bayt kopyaladığını döndürür; 0 döndürmek yüklemeyi bitirir.

#### `std::optional<std::string> deliver(config, to, message)`
libcurl ile tek bir SMTP teslimatı. URL, `smtp_security == "tls"` ise `smtps://`, değilse `smtp://`, ardından host ve port şeklindedir. `MAIL_FROM`, `mail_from` değerinin adres kısmıdır, `MAIL_RCPT` `to` değeridir. `read_upload` ile yükleme modu, 20 saniyelik zaman aşımı (`kTimeoutSeconds`), `NOSIGNAL` (thread'lerde gerekli). Güvenlik `starttls` ise `CURLOPT_USE_SSL = CURLUSESSL_ALL` olur (yükseltme zorunludur; sessizce düz bağlantıya dönülmez). Kullanıcı adı ve şifre yalnızca kullanıcı adı boş değilse ayarlanır. Başarıda `nullopt`, aksi halde curl hata metnini döndürür. `none` güvenliğinde TLS'siz düz `smtp://` kullanılır. Handle'lar `unique_ptr` deleter'ları ile serbest bırakılır. Uç durum: `curl_easy_init` null dönerse bu kod null bir handle geçirir (belirsiz: korunmuyor).

#### `std::optional<core::Config> current()`
Saklanan config'in mutex altında alınmış bir kopyası.

#### `bool send_waiting(Database &database, const Config &config, bool oldest)`
Bekleyen maillerden birkaçını gönderir; bekleyen yoksa false döner. Tek bir ifade, `sent_at IS NULL AND next_at <= now()` olan ve süresi dolmamış (`expires_at`) en fazla `kBatch` (5) satırı alır: `next_at` değerlerini `kClaimMinutes` (5) dakika ileri taşır ve id, to_address, template, language, values (metin olarak), attempts döndürür. Satırlar `priority, id` sırasıyla, `oldest` true ise yalnızca `id` sırasıyla alınır. `FOR UPDATE SKIP LOCKED` sayesinde diğer göndericiler, aynı veritabanındaki başka bir sunucununkiler de, bunun aldığını atlar; ortada duran bir sunucunun satırları 5 dakika sonra yeniden boşa çıkar. Her satır için: values'u ayrıştırır (`json::parse(..., nullptr, false)` hiç fırlatmaz; kötü bir değer `{}` olur), site olarak `config.public_url` ile içeriği oluşturur, mesajı oluşturur, teslim eder. Başarıda: `sent_at = now()`, `attempts + 1`, `last_error = NULL`. Başarısızlıkta: stderr'e yazar, `attempts + 1`, `last_error` saklar ve `next_at = now() + minutes` ayarlar; burada `minutes = min(2^min(attempts,8), 180)` (yani 2, 4, 8, ... en fazla 180 dakika; 8 ve üzeri deneme 256 olurdu ama 180 ile sınırlanır).

#### `void send_all(std::stop_token stop)`
Gönderen thread'lerden biri. `send_waiting` bir şey bulduğu sürece hemen devam eder, yoksa `kRound` (3 saniye) uyur. Her turda config'i okur; yoksa veya host boşsa bir şey yapmaz. Her `kOldestEvery`. (4.) parti en uzun bekleyeni alır, böylece bir kod seli geri kalanı sonsuza kadar bekletmez. Her thread'in kendi veritabanı bağlantısı vardır (`db::thread_connection()`). Bir hata `mail failed: ...` olarak yazdırılır ve thread bir sonraki turla devam eder.

#### `ansekai::mail::configure`
Mutex'i alır ve `server = config` atar.

#### `ansekai::mail::enabled`
`current()` boş olmayan bir `smtp_host` içeriyorsa true döner.

#### `ansekai::mail::send`
`to` içinde `@` yoksa sessizce döner. Mail kapalıysa (`enabled()` false), stderr'e `mail off, TEMPLATE to ADDRESS isn't sent` yazar ve döner (mail kuyruğa konmaz, düşürülür). Aksi halde, try/catch içinde `mail_outbox` tablosuna adresi, şablon adını, dili, JSON olarak dökülmüş values'u, `priority_of(template)` değerini ve önceliği 0 ya da 1 olan, `minutes` sayısı taşıyan bir şablon için `expires_at = now() + minutes` değerini ekler: süresi dolmuş bir kod gelen kutusunda yalnızca bir bilmecedir. Dil `site::settings()->language` değeridir (sitenin geneldeki dil ayarı; yani mailler kullanıcının dilinde değil, site dilinde gider). Bir veritabanı hatası yalnızca loglanır ("couldn't wait"), çünkü bir mail, anlattığı eylemi asla bozmamalıdır. `site::settings()` doğrudan dereference edilir (belirsiz: hiç null dönmediği varsayılıyor).

#### `ansekai::mail::send_to_user`
Kullanıcının `email` ve `display_name` değerlerini id ile arar. Satır yoksa veya e-posta boşsa döner. Values'u kopyalar ve `name` anahtarı yoksa görünen adı ekler (selamlama için kullanılır). Sonra `send` çağırır. Sorgu try/catch içinde değildir; bu yüzden buradaki bir DB hatası çağırana fırlar.

#### `ansekai::mail::client_address`
`request.peer` döndürür. Koddaki yoruma göre sunucu ziyaretçi adresini zaten oraya koymuştur ve bir header yalnızca bu makinedeki frontend'den geliyorsa güvenilir sayılır.

#### `ansekai::mail::run`
`kSenders` (4) tane `send_all` thread'i başlatır, sonra kendi thread'inde dakikada bir (`kCleanEvery`) tabloyu temizler: 30 günden önce gönderilmiş mailler, 1 günden eski gönderilmemişler (vazgeçilmiş) ve süresi dolan kodlar gider. Oradaki bir hata `cleaning mails failed: ...` olarak yazdırılır. Döngüler, predicate'i her zaman false olan bir `condition_variable_any` ile bekler, yani süreç yaşadıkça çalışırlar; kapanışta `main.cpp` süreci `std::_Exit` ile bitirir.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `kRound` | 3 saniye | Bekleyen yokken bir göndericinin ne sıklıkla baktığı. |
| `kSenders` | 4 | Yan yana gönderen thread sayısı. |
| `kBatch` | 5 | Bir göndericinin bir kerede aldığı mail sayısı. |
| `kClaimMinutes` | 5 | Alınmış bir mail bu kadar sonra yeniden boşa çıkar. |
| `kOldestEvery` | 4 | Bu kadar partiden biri en uzun bekleyeni alır. |
| `kCleanEvery` | 1 dakika | Eski satırların ne sıklıkla silindiği. |
| `kTimeoutSeconds` | 20 | Tek bir SMTP teslimatının curl zaman aşımı. |
| `kMaxDelayMinutes` | 180 | Yeniden denemeden önceki bekleme üst sınırı. |
| `kGiveUpAfter` | `1 day` | Bundan eski gönderilmemiş mail silinir. |
| `kKeepSentFor` | `30 days` | Gönderilmiş satırlar bu kadar tutulur, sonra silinir. |
| yeniden deneme gecikmesi | `min(2^min(attempts,8), 180)` dk | Her başarısızlıkta büyür. |
| selamlamadaki ad sınırı | 32 bayt | `greeting_name` daha uzun adları atar. |
| varsayılan kod dakikası | 10 | Kod maillerinde `minutes` eksikse. |
| base64 satır uzunluğu | 76 | `wrapped`. |
| config `smtp_host` | string | Boş = mail kapalı. |
| config `smtp_port`, `smtp_security` | `starttls` / `tls` / `none` | Port ve TLS modu. |
| config `smtp_username`, `smtp_password` | string | Giriş yalnızca kullanıcı adı boş değilse kullanılır. |
| config `mail_from` | örn. `Ansekai <no-reply@ansekai.app>` | Gönderen. |
| config `mail_reply_to` | string | Reply-To; boşsa hiç konmaz. |
| config `public_url` | string | Maillerdeki bağlantıların tabanı. |
| tablo `mail_outbox` | migration `047_mail_outbox.sql`, `166_codes_and_mail_order.sql` | Sütunlar id, to_address, template, language, values, attempts, next_at, sent_at, last_error, created_at, priority, expires_at; gönderilmemiş satırlar için `(priority, id)` üzerinde kısmi (partial) indeks `mail_outbox_waiting`. |
| `logo.png` | `backend/mail/logo.png` | İsteğe bağlı satır içi logo. |

## Isıran şeyler

- `smtp_host` boşsa `send` maili düşürür (yalnızca loglar). Sonrası için hiçbir şey kuyruğa konmaz. Host'u sonradan ayarlamak eski mailleri göndermez.
- `send` veritabanı hatalarını yutar ama `send_to_user` yutmaz (sorgusu try'ın dışındadır).
- Bir mailin dili, `send` anındaki site dilidir ve satırda saklanır. Site dilini sonradan değiştirmek, kuyruğa girmiş mailleri değiştirmez.
- Kullanıcının yazdığı metni `header_text` olmadan asla bir header'a koymayın (satır sonlarını temizler). `escape` olmadan asla HTML'e koymayın. `greeting_name` de aynı nedenle vardır.
- `content_of`, `values.value("minutes", 10)` ve `values.value("days", 0)` gibi çağrılar kullanır. Bir çağıran yanlış JSON türü gönderirse nlohmann bir tür hatası fırlatır; bu hata `send_waiting` dışına çıkar ve o partinin satırları, alınmaları 5 dakika sonra sona erene kadar bekler. Değer türlerini doğru tutun.
- Her gönderici mailleri tek tek teslim eder; yavaş bir SMTP sunucusunda aynı anda en fazla 4 mail yoldadır. Mailler yazıldıkları sırayla gitmez: kodlar diğerlerini geçer, başarısız bir satır da kendi `next_at` değerine göre bekler.
- Bir kişinin beklediği yeni bir şablon `priority_of` içine yazılmalıdır, yoksa her şeyin arkasında bekler.
- Migration'lar yalnızca eklemeli (append-only) olmalıdır: `047_mail_outbox.sql` dosyasını düzenlemeyin; yeni sütunlar için yeni bir migration ekleyin.
- `logo.png` dosyasını düzenlemek yeniden başlatma gerektirir; resim sürecin ömrü boyunca önbellektedir.
- `client_address`, `request.peer` değerine güvenir; yönlendirme (forwarding) header'larını kendiniz okumayın.
- `notice` ve `alert` metinleri çağırandan gelir ve çevrilmez.

## Nasıl değiştirilir

1. Yeni bir mail türü ekleme: `mail.hpp` içinde `templates` altına `kMyThing = "my_thing"` sabitini ekleyin. `mail.cpp` içindeki `content_of` fonksiyonunda, son `else` öncesine bir `else if (template_name == ansekai::mail::templates::kMyThing)` dalı ekleyin; `subject`, `title`, `lines`, isteğe bağlı `facts`, `button`/`link`, `note` alanlarını hem `tr` hem İngilizce için doldurun. Sonra olayın gerçekleştiği yerde `ansekai::mail::send(db, address, ansekai::mail::templates::kMyThing, {{"key", "value"}})` çağırın (veya `send_to_user`). `kPaymentsChanged` gibi ortak adlar için şablon dalını dikkatle koyun: dallar sırayla kontrol edilir.
2. Görünümü değiştirme: `html_of` (renkler, yazı tipleri, yerleşim) ve metin için `plain_of` düzenlenir. Her dinamik parçada `escape` kalsın.
3. Yeniden deneme davranışını değiştirme: `mail.cpp` başındaki `kMaxDelayMinutes`, `kGiveUpAfter`, `kKeepSentFor`, `kSenders`, `kBatch`, `kRound` değerlerini veya `send_waiting` içindeki `minutes` formülünü düzenleyin.
4. Yeni bir dil ekleme: `content_of` her yerde üçlü (ternary) ifadelerle `bool tr = language == "tr"` kullanır; yani üçüncü bir dil, bunları bir arama tablosuna (lookup) çevirmek demektir. Ayrıca `html_of` (alt bilgi, destek etiketi) ve `send` güncellenmelidir (dil `site::settings()->language` değerinden gelir).
5. SMTP modunu değiştirme: `deliver` (URL şeması ve `CURLOPT_USE_SSL`) ile `core/config.hpp` içindeki config alanlarını ve config'in yüklendiği yeri düzenleyin.
