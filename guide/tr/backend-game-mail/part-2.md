# backend-game-mail, bölüm 2: hesaplar, saklanan şablonlar, kuyruk, tercihler ve route'lar

## Bu bölüm nedir

[Bölüm 1](part-1.md) bir mailin nasıl yazıldığını ve bir mail sunucusuna nasıl verildiğini anlattı. Bu bölüm onun çevresindeki, veritabanında duran her şeyi anlatır:

1. **Hesaplar** (`accounts.hpp`, `accounts.cpp`): bir geliştiricinin bağladığı mail adresleri, kilitli bir parolayla.
2. **Şablonlar** (`templates.hpp`, `templates.cpp`): geliştiricinin kurduğu mailler, sürümleri ve resimleri, bir de kodlu maillerin görünümü.
3. **Sipariş** (`order.hpp`, `order.cpp`): sunucu kodu `ansekai.mail.send` çağırdığında ne olduğu.
4. **Tercihler** (`choices.hpp`, `choices.cpp`): her mailin altındaki, oyuncunun mailleri kapattığı sayfa.
5. **Gönderici** (`sender.hpp`, `sender.cpp`): bekleyeni gönderen thread.
6. **Route'lar** (`routes.hpp`, `routes.cpp`): oyunun paneldeki Mail sayfası ve ayarlarındaki, adreslerin bağlandığı **Mail** sekmesi.

Bilinmesi gereken kelimeler:
- **Kuyruk**: `game_mails` tablosu. Bir mail bir satırdır ve satır nereye kadar geldiğini söyler.
- **Ana hesap**: oyuncuların kodlarının ve adres söylemeyen her mailin gittiği adres.
- **Denenmiş**: hesabın sunucusu, girişi ya da adresi değiştiğinden beri bir deneme ulaştı. Ondan önce oyunculara bir şey gitmez.
- **Dinlenme**: birkaç dakika hiçbir şey göndermeyen bir hesap.
- **Şerit**: hızlı, yavaş ya da deneme thread'leri.
- **Home**: oyunun yaşadığı sunucu. Bu tabloların hepsi oradadır.

## Baştan sona nasıl çalışır

```
sahip:   hesap bağla -> deneme gönder -> denenmiş olur
oyuncu:  "şifremi unuttum"  -> bilet + game_mails'te satır (öncelik 0)
kod:     ansekai.mail.send  -> kontroller + game_mails'te satır (öncelik 1)

gönderici, her turda:
   thread'lerin sonuçları -> satırlar
   bekleyen denemesi olan hesaplar
   bekleyen maili olan hesaplar: denenmiş, dinlenmiyor, planın içinde, meşgul değil,
                                 önce kodu olanlar, sonra en uzun bekleyen
   bir hesabın birkaç mailini al, yaz, bir thread'e ver
```

## Dosyalar

### `accounts.hpp` ve `accounts.cpp`: bir oyunun mail hesapları

#### `struct Account`, `struct AccountForm`
Panelin bir hesaptan gösterdikleri ve sahibin yazdıkları. `Account`'ta parola için alan yoktur. `AccountForm`'da vardır: boş olursa var olan parola kalır.

#### Sabitler
Sınırı olmayan bir plan için `kMostAccounts` 100, `kMaxLogin` 256, `kMaxSenderName` 60, `kMaxPerDay` 10000000, `kPorts` 465, 587 ve 2525.

#### `locked_text(id, host, port, username, password)` (özel)
Bir hesap için kilitlenen metin: `game mail` kelimeleri, id, host, port, ad ve parola, satırlar halinde. Sunucu içinde olduğu için, değiştirilmiş bir satır parolayı başka bir sunucuya götüremez. Metin bu sunucunun kelimeleriyle başladığı için, başkasının kilitli bir sırrına benzeyen bir parola yalnızca bir paroladır.

#### `valid_login(text)` (özel)
Bir ad ya da parola: kontrol karakteri olmayan 1 ile 256 bayt UTF-8.

#### `small_letters`, `host_of`, `text` (özel)
Küçük ASCII harfler, `https://ad:port` gibi bir adresin host'u ve NULL için boş metin.

#### `of_the_site(database, address)` (özel)
Alan adı bu sunucunun ya da ağdaki bir üyenin adı mı, ya da onların altında mı? Kimse site gibi gönderemez.

#### `one_at_a_time(database, game_id)` (özel)
`game mail <oyun>` ile `db::line_up`. Hesapları sayan ya da ana hesabı değiştiren herkes burada diğerlerini bekler.

#### `most_accounts(plan)`
Planın bir oyun için kaç hesabı olduğu: 1, 5, ya da plan sınır söylemiyorsa 100. Kimsenin bilmediği bir planın hiç yoktur.

#### `accounts(database, game_id)`
Bütün hesaplar, önce ana hesap, sonra en eskisi. Daha küçük bir plan da onları bu sırayla tutar: sınırın arkasındakiler için `over_plan` true olur. `sent_today` son 24 saatin başarısız olmayan maillerini, `waiting` sıradakileri sayar.

#### `save_account(database, game_id, form)`
Bir hesabı kaydeder. Boş metin tamam demektir, diğerleri neyin yanlış olduğunun kelimesidir: `invalid_address`, `invalid_sender_name`, `invalid_host`, `invalid_port`, `invalid_login`, `invalid_per_day`, `no_key_file`, `address_of_site`, `account_not_found`, `address_taken`, `game_not_found`, `too_many_accounts`, `password_needed`.
1. Biçimler her şeyden önce kontrol edilir. Anahtar dosyası yoksa hiçbir şey kaydedilmez, parola veritabanında olduğu gibi dururdu.
2. Oyunun sırasında: adres boştadır ve yeni bir hesabın planda yeri vardır. İlki ana hesap olur.
3. Host, port ya da ad değişirse parola yeniden istenir. Yoksa başkasının elindeki bir oturum hesabı kendi sunucusuna yöneltebilirdi.
4. Sunucu, giriş ya da adres değişirse `tested_at` gider, dinlenme biter ve hesap yavaş şeride geçer. Her kayıt `updated_at`'i ayarlar: ondan önceki zamana ait bir cevap hesabı ne denenmiş yapar ne de dinlendirir.

#### `delete_account(database, game_id, id)`
Önce satır gider, böylece ondan sonra kimse ona mail sıraya koymaz. Bekleyen mailler `account` aşamasıyla `failed` olur. Yolda olan `unsure` olur: key'ini tutar ve ne olduğunu sonra `finish` yazar. Giden ana hesapsa yerine denenmiş olanların en eskisi geçer.

#### `make_main(database, game_id, id)`
Bir hesabı ana hesap yapar, her adım ayrı bir ifadeyle, çünkü bir indeks yalnız bir ana hesaba izin verir.

#### `forget_logins(database, game_id)`
Silinen bir oyunun parolalarını boşaltır. Çağıranlar: `games/routes.cpp`, `network/homes.cpp`.

#### `login_of(account_id, host, port, username, sealed)`
Parolayı açar. Değer kilitli değilse, başka bir hesap, sunucu ya da ad için kilitlendiyse ya da parola boşsa hiçbir şey vermez.

### `templates.hpp` ve `templates.cpp`: veritabanında şablonlar ve resimler

#### Tipler
`Stored` (`id`, `name`, `version`, `content`) ve `Listed` (panel listesinin gösterdiği, `updated_at` ve `opted_out` ile: kaç oyuncu hiç istemiyor). Bu sunucu orada duranı okuyamıyorsa `Listed`'ın `content`'i boştur, onu daha yeni bir sürüm kaydetmiş olabilir.

#### Sabitler
`kMostTemplates` 50, `kMostImages` 100, `kKeptNames` 20, `kKeptVersions` 5, `kMaxImageBytes` 200000, birlikte `kMaxImagesOfMail` 300000 bayt, çizildiği haliyle `kHighestPicture` 1000 nokta, kodlu bir maildeki resimler ve boşluklar için `kFarthestApart` 700 nokta. `kCodeKinds`, geliştiricinin tasarlayabildiği kodlu maillerdir: `reset`, `verify` ve `change`.

#### `hex_of`, `bytes_of`, `valid_name` (özel)
`BYTEA` için baytları hex'e ve geri çevirir. Bir şablon küçük harf, rakam ve `-` ile adlandırılır, en çok 40, `-` ile başlamaz.

#### `content_of(text)` (özel)
Saklanan bir şablonu `read_template` ile okur, yani çıkarken yeniden kontrol edilir. Artık doğru olmayan bir şablon şablon değildir.

#### `remember_name(database, game_id, id, name)` (özel)
Bir şablonun son 20 adını tutar. Eski bir adla yeniden yapılan bir şablon, ona hayır diyen için aynı şeydir. Hâlâ duran başka bir şablonun bu adı vardıysa ad ondan alınır: o andan sonra ikisi ayrı şeylerdir.

#### `pictures_of(database, game_id, content, codes, wrong)` (özel)
Hepsi uygunsa bir mailin resimleri, SQL için bir dizi olarak. Bu oyunundurlar (`image_not_found`), bir QR kodun logosu ve yüksekliği olan bir resim `read_png`'nin aldığı resimlerdir (`invalid_logo`, `invalid_shape`), hiçbiri 1000 noktadan yüksek çizilmez (`image_too_tall`) ve birlikte yeterince küçüktürler (`images_too_large`). Burada bir kez, bir oyuncu için olduğu gibi örneklerle yapılırlar: ortaya çıkanın baytları ve kenarları sayılır. Kodlu bir mailde resimler ve boşluklar en çok 700 nokta tutar (`words_too_far`): kodu hiç istememiş bir oyuncu, bunu söyleyen satırı görmelidir.

#### `templates(database, game_id)`
Liste. Hayır diyen oyuncuların sayısı hepsi için bir kez okunur: id'ye, ada ve bir şablonun sahip olduğu adlara göre.

#### `template_by_id`, `template_by_name`, `template_version`
Panel için bir şablon, kodun adını söylediği şablon ve bir mailin yazıldığı sürüm.

#### `save_template(database, game_id, id, name, content)`
Boş bir id yeni bir tane yapar. Ad doğru olmalıdır (`invalid_name`). Şablon her dilinde bir kez örnekleriyle yazılır; onlarla bile çok büyük olan hiç gönderilemez (`mail_too_large`). Sonra oyunun sırasında: resimleri uygundur (`pictures_of`), ad boştadır (`name_taken`), en çok 50 tane vardır (`too_many_templates`), verilen bir id bu oyunundur (`template_not_found`). Aynı içerik yeni sürüm yapmaz. Yeni bir sürüm yeni bir satırdır ve hiçbir sürüm değişmez; bekleyen bir mail, kod onu istediği anda şablon ne diyorsa onu der. Son beşinden eski sürümler gider, bir mailin beklediği hariç.

#### `delete_template(database, game_id, id)`
Onu bekleyen mailler söyleyecek bir şey bulamaz ve gönderilmez. Adlar kalır, oyuncuların hayır dediği şey de kalır.

#### `add_image(database, game_id, data, wrong)`, `images(database, game_id, ids)`
Bir resmi `clean_png`'den sonra saklar ve id'sini verir. Kelimeler `image_too_large`, `invalid_image` ve `too_many_images`. `images` baytları verir, yalnız bu oyununkileri.

#### `code_look(database, game_id, kind)`, `save_code_look(database, game_id, kinds, design)`
Bir türün kodlu maillerinin görünümü. Bir hesabın ayrıldığı adrese giden mail (`move`), `change`'in tasarımını taşır. Bir tasarım çıkarken yeniden kontrol edilir. Tasarım yoksa `code_design`'ınki geçerlidir; rengi ve logosu 1.21.0'ın onları tuttuğu `mail_looks`'tan gelir, orada da yoksa `#5b4bff` ve logo yok. `save_code_look`, `pictures_of`'tan sonra bir tasarımı bir tür ya da aynı anda birkaç tür için kaydeder.

#### `clean_templates(database)`
Kimsenin okumadığı sürümler bir saat sonra gider. Bir resim, onu gösteren bir şablon ve kodlu bir mailin tasarımı kalmayınca gider, logo olarak gösteren de sayılır; ama ilk gününde değil: şablonu henüz kaydedilmemiş olabilir. Her seferinde her birinden 200 tane.

### `order.hpp` ve `order.cpp`: sunucu kodunun bir maili

#### `struct Order`, `struct Placed`
Kodun istediği: `player`, `from` (boşsa ana hesap), `template_name`, `language` (boşsa şablonun ilk dili), `params`, `key`. Ne olduğu: `done`, `word`, `detail` ve `quiet` (geliştirici loglarda bunun için satır istemiyor). Hiçbiri oyuncunun adresini söylemez.

#### Sabitler
`kPlayerADay` 10, bir müşterinin bütün oyunlarıyla `kWaitingSolo` 1000 ve `kWaiting` 10000, `kMaxKey` 100 harf, `kLife` 3 gün.

#### `refuse(word, detail)` (özel)
Bir ret. Kodun yazdığı şey loglarda durmadan önce `clean_line`'dan geçer.

#### `place(database, game_id, order)`
Kodun transaction'ı içinde bir maili sıraya koyar. Yani hata veren ya da yalnızca deneme olan bir çalışma hiçbir şey göndermez. Bu sırayla:

| Kontrol | Kelime |
|---|---|
| Key en çok 100 harf ve temiz | `invalid_key` |
| Gönderen bir adres ve oyuna bağlı | `unknown_sender` |
| Bir hesap var, denenmiş, parolası var ve planın içinde | `mail_off` |
| Şablon var | `unknown_template` |
| Şablonda dil ya da ona yakın biri var, ya da mail ilk dilinde gider | `no_language` |
| Her parametre var ve sığıyor | `missing_param`, `bad_param` |
| Bu değerlerle mailin bir sonu var | `mail_too_large` |
| Oyuncu bu oyunun oyuncusu | `player_not_found` |
| Oyuncunun mail gidebilecek bir e-postası var | `no_email` |
| Oyuncu onu kanıtlamış | `not_verified` |
| Oyuncu bu tipe ya da bu adrese hayır dememiş | `opted_out` |
| Bu key ile bir mail gitmemiş ya da beklemiyor | `already_sent`, bu da `true`'dur |
| Kodun günde ondan az maili | `too_many` |
| Müşterinin 1000 ya da 10000'den az maili bekliyor | `queue_full` |

Sonra hesabın satırını transaction'ın sonuna kadar tutar ve şablonun sürümünü, dili ve değerleri içeren satırı yazar. Oyuncunun satırı yalnız okunur; aynı oyuncuya yazan iki çalışma birbirini beklemez.

#### `log_line(placed)`
Oyunun logları için satır, `mail not sent: there is no template "gifts" (unknown_template)` gibi. Sıradaki bir mail ve `opted_out` için boştur: mail istemeyen bir oyuncu kodun hatası değildir. `no_language` satırı `warning: ` ile başlar; şablon bunun için bir şey yazılmasın diyorsa boştur.

### `choices.hpp` ve `choices.cpp`: bir oyuncunun kapattıkları

Şablonla yazılan her mailin altında aynı sayfaya giden iki link durur: bu tipte artık istemiyorum ve bu adresten artık istemiyorum. Sayfayı oyunun home'u verir.

#### `struct Choice`
Bir mailin ne hakkında olduğu: `game`, `player`, `email`, `template_id`, `template_name` ve gönderenin `address`'i.

#### Sabitler
`kKeyBytes` 32, `kMaxToken` 400, bir denemenin linki için `kSample`, bir link için dakikada 30 `kPresses`. `kSaidNo`, hayır diyen her satır için SQL'dir: adrese, şablonun adına, id'sine ya da adı önceden taşıyan birinin id'sine göre.

#### `link_with(key)`, `key_in(token)` (özel)
Bir link, `mail_links`'teki bir satırın anahtarını taşır ve bu sunucunun `mail choices` anahtarıyla (`secrets::derived`) kilitlidir. `key_in` onu açar. Birinin uydurduğu link burada, veritabanına bir şey sorulmadan biter. Adres main'de sitenin adresi, node'da sunucunun adıdır.

#### `choice_of(database, key)` (özel)
Bir linkin şu anda ne hakkında olduğu. Oyuncu, bugün oyunda o posta kutusu olan kişidir. Kimsede yoksa sayfa bunu söyler ve hiçbir şeyi değiştirmez. Yani bir oyuncunun eski posta kutusunu elinde tutan, yenisinin maillerine dokunamaz.

#### `page_response`, `page`, `in_turkish`, `unknown`, `row`, `sample` (özel)
Sayfa: script'i olmayan küçük bir HTML, hiçbir şeyin çalışmasına ve yüklenmesine izin vermeyen bir politika ve `no-store` ile. Tarayıcı gibi Türkçe ya da İngilizce konuşur. Bir tercihin durumu yazıyla da söylenir.

#### `show`, `open_page`, `press` (özel)
`show` sayfayı iki tercihin durumuyla yazar. `open_page` GET'tir ve hiçbir şeyi değiştirmez: mail sunucuları virüs aramak için her linki açar. `press` POST'tur. `what`, `template` ya da `address`; `wish`, `stop` ya da `allow` olur. `List-Unsubscribe=One-Click` taşıyan bir gövde mail uygulamasının düğmesinden gelir ve adresi kapatır. Bir `allow`, bu şablona denen hayırı geri alır ve bir zamanlar bu adı taşıyan, hâlâ duran başka bir şablona denen hayırı bırakır.

#### `choice_link(database, choice)`
Bir posta kutusuna giden bir tip mail için tek satır; eski bir mailin linki en yenisi kadar uzun çalışır. Anahtar dosyası yoksa fırlatır.

#### `sample_link()`, `set_site(public_url)`
Bir denemenin linki, sayfası yalnızca ne olduğunu söyler. Sitenin adresi, `configure` ayarlar.

#### `refused(database, player_id, template_id, template_name, address)`
Oyuncu böyle bir maile hayır dedi mi. Bir mail istenirken ve giderken yeniden sorulur.

#### `add_choice_routes(router)`
`GET` ve `POST /api/mail/choices`. Giriş istemezler; `site::gate` bir node'da ve açık olmayan bir sitede onları geçirir.

### `sender.hpp` ve `sender.cpp`: gönderen thread

Veritabanı tek bir thread'dedir. Mailleri alır, yalnız mail sunucularıyla konuşan thread'lere verir ve nasıl gittiklerini yazar. Böylece yavaş bir mail sunucusu hiçbir veritabanı bağlantısını tutmaz ve bir transaction açıkken mail gönderilmez.

#### Sabitler
| Ad | Değer | Anlamı |
|---|---|---|
| `kFastThreads`, `kSlowThreads`, `kTestThreads` | 48, 16, 8 | Üç şerit |
| `kOfGame`, `kOfOwner` | 2, 6 | Bir oyunun ve bir müşterinin aynı anda gönderen hesapları |
| `kBatch` | 5 | Bir bağlantıdaki mailler, yavaş bir hesap bir tane gönderir |
| `kCandidates` | 200 | Bir turda bakılan hesaplar |
| `kLeaseMinutes` | 15 | Alınan bir mail bundan sonra yeniden serbesttir |
| `kMaxTries`, `kMaxTextTries` | 8, 3 | Bir mailin ve metni kesin reddedilen bir mailin denemeleri |
| `kTextsInRow`, `kTextsRestMinutes` | 3, 30 | Art arda reddedilen metinler kodun gönderdiklerini dinlendirir |
| `kMaxRests` | 4 | 5, 10, 20, 40 ve sonra 60 dakikalık dinlenmeler |
| `kRefusedLogins` | 5 | Bir müşterinin bir saatte |
| `kSlow` | 5 sn | Buradan sonra bir hesap bir saat boyunca yavaştır |
| `kRound`, `kNothing` | 1 sn, 10 sn | Turlar arasındaki bekleme ve gönderecek bir şeyi olmayan hesaba yeniden sorana kadar |
| `kLastMails` | 8 sn | Sunucu dururken yolda olan mailler için |
| `kCleanEvery`, `kCleanAtOnce`, `kCleanRounds` | 1 dk, 1000, 60 | Temizlik |
| `kPatience` | 5 sn, 1 sn | En uzun ifade ve bir satır için en uzun bekleme |
| `kSharePlayers`, `kShareUnproven` | 80, 90 | Günün yüzdesi |
| `kSoloPace`, `kPace` | 10, 60 | Bir Solo müşterisinin ve diğerlerinin bir oyununun kodunun bir dakikadaki mailleri |

#### `struct Item`, `struct Job` (özel)
`outcome`'uyla yoldaki bir mail ve birkaç mailiyle bir hesap. Bir işteki `saved`, hesabın en son ne zaman kaydedildiğidir: bir cevap hesap için yalnız bu değişmediği sürece sayılır.

#### `of_account(outcome)`, `reason(error)`, `name_of(outcome)` (özel)
Şimdi gönderemeyen, hangi mail olursa olsun, hesabın kendisi mi: gönderene kadarki aşamalar ve dolu bir gün. Bir hatanın ilk satırı; altındaki satırlar veritabanının bir satırını gösterir. `stage` sütunu için kelime.

#### `send_all(job, watch, stopping, test)` (özel)
Çizim isteyen bir mailin resimlerini burada yapar (`Item::draw`), diğer işlerin yanında ve asla bütün oyunlar için çalışan tek thread'de değil. Bir şeridin thread'inde çalışır. Bir işin maillerini tek `Connection` üzerinden gönderir; sunucu durursa, hesap gönderemezse ya da hızlı şeritteki bir hesap yavaş çıkarsa durur. `crashes::Running` thread'in hangi oyun için çalıştığını yazar.

#### `class Paces` (özel)
Son bir dakikada kaç kod mailinin gittiği, bellekte. Yeniden başlatma bir dakikayı hediye eder.

#### `struct Sender` (özel)
Thread'in bildikleri: `Watch`, biten işler, şu anda gönderen hesaplar ile oyun, sahip ve şerit sayıları, geri verilecek mailler, reddedilen girişler ve üç havuz.

#### `login_locked(sender, owner, now)` (özel)
Bu müşterinin son bir saatte beş reddedilen girişi oldu mu? Fazlası, bu sunucunun adresini sağlayıcıda, başka her oyun için de engelletirdi.

#### `rest`, `finish`, `again`, `array_of`, `never_left` (özel)
`rest` hesabı dinlendirir, her seferinde iki katı uzun. `finish` bir maili bitirir ve adresi, bileti ve değerleri unutur. `again` sonraki denemeyi ayarlar. `array_of` SQL için bir id listesi yazar. `never_left`, hesabı kaldırılmış ve kesinlikle gitmemiş maillerin key'lerini serbest bırakır.

#### `settle(sender, database, job)` (özel)
Bir işin nasıl gittiğini tek transaction içinde yazar. Önce hesabın satırını alır ve onu beklemez. Sonra her mail için:
- Bu sunucunun kendisi yapamadı: beş dakika sonra yeniden, bir deneme biter.
- Denenmemiş ya da hesabın durdurduğu: geri gider ve deneme hakkı kaybetmez.
- Gönderilmiş: bitti. Hesabın dinlenmesi biter, bir deneme onu denenmiş yapar. Yavaş çıkan bir hesap bir saat yavaş kalır.
- Başarısız bir deneme: bitti, sahip sayfanın başındadır.
- Emin olunamayan: bir kod bir dakika sonra bir kez daha gider, başka bir mail biter.
- Reddedilen: kesinse biter, değilse 1, 2, 4 diye 60 dakikaya kadar sonra yeniden. Reddedilen bir metin ilk denemesinde sayılır ve art arda üçüncüsü kodun gönderdiklerini dinlendirir.

#### `struct NotSent` (özel)
Sonunda gönderilmeyen bir mail: `template` gitmiş, `no_address`, `opted_out`, ya da kullanılmış bir bilet için `late`.

#### `template_letter(...)` (özel)
Şablonun mailini yazar. Oyuncuyla ilgili her şey şimdi okunur: adres, kanıtlanmış olup olmadığı ve mail beklerken oyuncunun neye hayır dediği. Bir işin resimleri bir kez okunur. HTML yalnız adlarını alır, yapılacakları şeyler bir `Drawing`'e girer. Dil satırda yazandır, şablonda yoksa şablonun ilk dilidir. Link https ise `List-Unsubscribe` ve `List-Unsubscribe-Post` başlıkları girer.

#### `code_mail(...)`, `kind_of(params)` (özel)
`code_mail` kodlu bir maili oyunun tasarımında yazar. Bir işin tasarımları ve resimleri bir kez okunur. `kind_of`, bir denemenin bu maillerden hangisini gösterdiğini söyler: satırının `params`'ında `{"codes": "reset"}`.

#### `drop_mail(database, id, stage)` (özel)
Gönderilmeyen bir maili aşamasıyla bitirir.

#### `take(sender, database, row, tests_only, now)` (özel)
Bir hesap için şimdi gidebilecek mailler.
1. Günün mailleri sayılır ve kimin için ne kadar kaldığı bulunur: kod yüzde 80'de, kimsenin kanıtlamadığı adreslere kodlar yüzde 90'da durur, gerisi kanıtlanmış adreslerin kodlarınındır.
2. Parola açılır. Parolasız bağlantı kurulmaz ve hesap bir saat dinlenir.
3. Satırlar `FOR UPDATE SKIP LOCKED` ile alınır ve o andan sonra denenmiş sayılır. Böylece sunucuyu bitiren bir mailin de deneme hakkı tükenir.
4. Her mail yazılır. Kod şimdi biletinden yapılır ve bilet yeniden okunur; bu arada kullanılmış bir bilet hiçbir şey göndermez. Yazılamayan bir mail tek başına düşer; log'da numarası olur, kime gittiği olmaz.
5. İş şeridine gider. Arada veritabanı gittiyse mailler sonraki turda geri verilir.

#### `places_of_plans()` (özel)
Her planın bir oyunun kaç hesabının göndermesine izin verdiği, SQL olarak.

#### `look_for_mails(sender, database, tests_only)` (özel)
Bekleyen maili olan hesaplar. Şimdi gönderemeyeni sorgu dışarıda bırakır, böylece duran hesaplar diğerlerini gizlemez. Kodlar kodun maillerinden önce, sonra en uzun süre önce sıra gelen. Denemelerde arama maillerden başlar: dinlenen ya da denenmemiş bir hesap da bir deneme gönderir.

#### `give_back`, `give_up`, `write_down` (özel)
`give_back`, veritabanı giderken alınmış mailleri geri verir. `write_down` biten işleri yazar: satırlarını birinin tuttuğu bir iş sonraki tura kalır; veritabanının hiç almadığı bir sonuç `give_up`'a gider, o da ulaşmış olabilecekleri `unsure` yapar.

#### `clean(database)` (özel)
Bir gün sonra biletler, artık kimsenin istemediği mailler (`late`), biten mailler 7 gün ve key'i olanlar 30 gün sonra, linkler son mailden iki yıl sonra ve `clean_templates`.

#### `configure(config)`
Test sunucusunu ve sitenin adresini okur. Bir test sunucusu ayarlıysa log'a yazar.

#### `add_test(database, game_id, account_id, to, language, template_id, codes)`
Sahibe gidecek bir denemeyi sıraya koyar. Şablon verilirse onu istenen dilde örnekleriyle gösterir, o dil yoksa ilk dilinde. `codes` verilirse, `reset` gibi bir tür, o maili kimsede olmayan `ABCD EFGH` koduyla gösterir. Bu hesabın bir denemesi bekliyorsa hiçbir şey olmaz. Bir deneme 2 dakika yaşar, alınan bir deneme en az 4 dakika daha.

#### `code_account(database, game_id)`
Kodlar için hesap: ana hesap, denenmiş, parolası var, planın içinde ve 10 dakikadan uzun dinlenmiyor. Yoksa hiçbir şey; `players/codes.cpp` o zaman `mail_off` cevaplar.

#### `add_code(database, account_id, game_id, player_id, type, ticket_hash, locale, proven, minutes)`
Kodlu maili biletinin transaction'ı içinde sıraya koyar. Kodun kendisi satırda yoktur. Mail biletin ömrünün yarısı kadar yolda olabilir.

#### `test_state(database, game_id, id)`
Bekleyen sayfa için bir denemenin ne olduğu.

#### `wake()`, `run(stop)`
`wake` göndericinin şimdi bakmasını sağlar. `run` thread'in kendisidir: sonuçlar, geri verilecek mailler, denemeler, diğerleri ve bir saniyelik bekleme. Soketlerin saati ve temizlik için birer thread başlatır. Sunucu dururken yoldaki maillerin 8 saniyesi vardır, sonra soketleri biter. Başlamayanlar satırlarında bekler.

### `routes.hpp` ve `routes.cpp`: paneldeki mail sayfası

#### `caller_of(request, game_id, refusal)` (özel)
Kim soruyor ve hangi oyun için. Yalnız giriş yapmış sahip: `Authorization` başlığı varsa bir deploy anahtarı ya da programdır ve 401 alır. Bir node'da main'in bileti bunun bir insan olduğunu söylemelidir. Başkasının oyunu 404'tür.

#### `too_often(rule, what, caller, refusal)` (özel)
Bir sahibin sınırı: `kSaves` saatte 60, `kTests` saatte 10, `kDesigns` dakikada 240, `kLooks` dakikada 120, `kPictures` dakikada 600, `kDrawings` QR kodlu önizlemeler için dakikada 60, `kTemplates` 10 dakikada 120. `retryAfter` ile 429.

#### `text_field`, `number_field`, `accounts_json`, `templates_json`, `code_words_json`, `template_answer`, `base64_of` (özel)
Hiç fırlatmayan alanlar ve cevaplar. `most` planın kaç hesabı olduğu, `testTo` denemenin nereye gittiğidir. `templates_json`, Mail sayfasının gösterdiğidir: dilleri, parametreleri ve küçük bir resim için `card` ile `templates`, her kodlu mailin tasarımı ve sözleriyle `codes`, kendi sözü olan her dilde mailin altındaki satırlarla `feet`, yazı tiplerinin adlarıyla `fonts` ve kaç oyuncunun kanıtlanmış adresi olduğunu söyleyen `reach`. Panel yazı tiplerini, QR kodları, resimlerin adreslerini ve yüksekliklerini yalnız `fonts` varsa sunar: bir ağ güncellenirken bir oyunun home'u panelden eski olabilir.

#### `show`, `change`, `save`, `delete_one`, `main_one` (özel)
Hesaplar. `change` üç değişikliğin de yoludur: gövdeyi oku, çağıranı tanı, değiştir, sahibe söyle, şimdi nasıl olduğunu göster.

#### `test`, `test_result` (özel)
Bir deneme sıraya konur ve istek hemen 201 cevaplar. Bir yabancının mail sunucusunu bekleyen bir istek bu sunucunun bir thread'ini tutardı. Sayfa durumu sorar. Bir deneme bir şablon ve bir dil, ya da `codes` içinde kodlu maillerin bir türünü söyleyebilir.

#### `show_templates`, `show_template`, `designer_of`, `keep_template`, `drop_template`, `keep_codes` (özel)
Şablonlar ve editör. `keep_codes`, kodlu maillerin tasarımını gövdenin söylediği `kinds` için kaydeder.

#### `keep_image`, `show_image` (özel)
Bir resim JSON içinde base64 olarak gelir ve bir id alır. `show_image` onu editöre `image/png` olarak, `nosniff` ve hiçbir şeyin çalışmasına izin vermeyen bir politikayla verir. Id'si onu kalıcı olarak adlandırır, bu yüzden tarayıcı onu bir gün saklar.

#### `names_of(pictures)`, `shown(written, pictures)`, `preview` (özel)
`preview` maili, onu gönderen aynı kodla, gövdenin istediği dilde yazar; `codes` varsa kodlu bir maili. `drawn` resimlerini değerlerin yerine örneklerle yapar ve bütün bırakır, onları tarayıcı keser. Bir önizlemede HTML'in yanında parça yoktur, bu yüzden `shown` resimleri mail yazıldıktan sonra `data:` olarak içine koyar: mailin ne kadar uzun olabileceğine sayılmazlar. Resmi yalnız `Writer`'ın bir `<img>` yaptığı yere koyar; bir resmin adını söyleyen bir metin, metin kalır. Bir adresten gelen bir resim, adres kalır.

#### `tell_owner(request, user_id, game_id, status)`
Oyun hangi sunucuda olursa olsun, hesaplardaki bir değişiklikten sonra sahibe sitenin bir maili. Main çağırır: kendi oyunları için `change`'ten, diğerleri için `homes::forward`'dan. Bir node'un cevap vermemesi evet gibi sayılır. Her tür değişiklik için on dakikada üç. İçinde yalnız bir kayıt adres söyler ve yalnız `strict_address`'ten geçen bir adres.

#### `add_routes(router)`
| Route | Ne yapar |
|---|---|
| `GET /api/game/mail` | Hesaplar, planın sınırı, denemenin nereye gittiği |
| `POST /api/game/mail/save`, `/delete`, `/main` | Bir hesabı değiştirir |
| `POST /api/game/mail/test`, `GET` | Deneme gönderir, ne olduğunu sorar |
| `GET /api/game/mail/templates`, `/template` | Kodlu maillerle birlikte liste, içeriğiyle bir şablon |
| `POST /api/game/mail/template/save`, `/template/delete` | Bir şablonu değiştirir |
| `POST /api/game/mail/codes/save` | Kodlu maillerin tasarımı, bir tür ya da birkaçı için |
| `POST /api/game/mail/image`, `GET` | Bir resmi saklar, birini gösterir |
| `POST /api/game/mail/preview` | Oyuncunun aldığı haliyle bir mail |

Hepsi `Blocking`'dir. `/api/game/mail` altındaki bir POST 640 KB olabilir (`http/request.hpp` içinde `kLargeRequestPaths`).

## Tablolar

| Tablo | Bir satır nedir |
|---|---|
| `game_mail_accounts` | Bir hesap |
| `game_mails` | Bekleyen bir mail ya da birinin ne olduğu |
| `mail_templates`, `mail_template_versions`, `mail_template_names` | Bir şablon, onun bir sürümü, taşıdığı bir ad |
| `mail_images` | Bir resim |
| `mail_code_designs` | Bir oyunun kodlu maillerinden bir türün tasarımı |
| `mail_looks` | 1.21.0'ın bir oyunun kodları için tuttuğu renk ve logo, bir türün tasarımı olana kadar geçerlidir |
| `mail_refusals`, `mail_links` | Bir oyuncunun hayırı, bir mailin altındaki link |

Bunlar [backend-migrations, bölüm 2](../backend-migrations/part-2.md) içinde anlatılır.

## Dikkat edilecekler

- **Bir mail yazılmadan önce alınır.** Denemesi o andan sonra sayılır. Gitmediyse geri verin.
- **Kaldırılan bir hesap maillerini bırakır.** `game_mails.account_id`'nin yabancı anahtarı yoktur, bir mail gitmiş bir hesabın id'sini tutar.
- **`updated_at` bir korumadır.** `rest` ve bir mailin evet'i hesabı yalnız o zamandan beri kaydedilmediyse değiştirir. Her kayıt onu ayarlar, başka yerde dokunmayın.
- **Oyuncuyu kilitlemeyin.** `place` sunucu kodunun transaction'ında çalışır ve o kod oyuncuların satırlarını kendisi tutuyor olabilir.
- **Kilitlerin sırası önce hesap, sonra maillerdir.** `settle` ve `delete_account` ikisi de buna uyar.
- **Bir oda için `mail_off`**, mail tanımayan eski sürümlü bir home'dan da gelir (`rooms/remote_data.cpp`). 1.21.0 olan bir home mail tanır ama dil tanımaz: `language` taşıyan bir çağrı oradan `no_language` duyar.
- **Migration'lar yalnızca eklenir.** Bu tabloların bir değişikliği sonraki numarayı alır.

## Nasıl değiştirilir

**Kodlu yeni bir mail.**
1. Amacı `players/codes.hpp`'ye ve nasıl istendiğini `players/routes.cpp`'ye ekleyin.
2. Türü yeni bir migration ile `game_mails.type` CHECK'ine ekleyin.
3. Sözlerini `code_words`'e, gittiği adresi `take`'e ekleyin.
4. Kendi tasarımı olacaksa onu `kCodeKinds`'a ve `mail_code_designs.kind` CHECK'ine ekleyin. Yoksa hangi türe benzediğini `code_look` içinde söyleyin, `move` için `change` gibi.

**Kodun bir mailini reddetmek için yeni bir sebep.** `place` içine INSERT'ten önce, cümlesini de `log_line`'a ekleyin. Kelimeyi oyunların kodu görür, bu yüzden belgelere de ekleyin.

**Bir plan için başka bir hesap sayısı.** `auth/plans.cpp` içindeki `mail_accounts`. `places_of_plans` onu her turda okur.

**Sayfanın yeni bir route'u.** `caller_of` ya da `designer_of` ve bir kural kullanın. Maillerin gittiği yeri değiştiriyorsa yolunu `tell_owner`'a ekleyin.
