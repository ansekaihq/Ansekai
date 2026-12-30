# backend-game-mail, bölüm 3: Amazon SES üzerinden Ansekai adresleri

## Bu bölüm nedir

[Bölüm 2](part-2.md) bir oyunun, geliştiricisinin mail hesabıyla nasıl gönderdiğini anlattı. Bir oyunun bizden bir adresi de olabilir, `moonfall@ansekai.games` gibi. Geliştirici bir ad yazar, hepsi bu kadar: sunucu, parola, DNS yok. Bu mailler Amazon SES üzerinden gider ve her biri, diğer kullanımlar gibi, biraz para tutar.

Bu adreslerin hepsi tek bir alan adını ve Amazon'da tek bir hesabı paylaşır. Bir oyunun oyuncuları onun maillerini spam olarak işaretlerse, diğer bütün oyunların mailleri de spam klasörüne düşer. Bu yüzden bu bölümün çoğu kimin ne kadar gönderebileceğini, azı göndermenin kendisini anlatır.

1. **Ready** (`ready.hpp`, `ready.cpp`): bir oyunun home'unun adresi hakkında bildikleri ve bir maili main'e nasıl verdiği.
2. **Post** (`post.hpp`, `post.cpp`): main'in tarafı. Adları ve sınırları bilir, bütün oyunların maillerini Amazon'a verir ve onlara ne olduğunu duyar.
3. **Post route'ları** (`post_routes.cpp`): panelin, admin'in ve diğer sunucuların route'ları.
4. **Tester'lar** (`testers.hpp`, `testers.cpp`): bir geliştiricinin deneme maili gönderdiği insanlar.
5. **Küçük sayfa** (`small_page.hpp`, `small_page.cpp`): maillerdeki linklerin arkasındaki sayfalar.
6. **Amazon** (`ses.hpp`, `ses.cpp`): Amazon'a yapılan çağrılar.

Bilinmesi gereken kelimeler:
- **Ansekai adresi**: bizim alan adımızın altındaki bir ad. Kodda ve veritabanında adı `ready`'dir. Geliştiricinin bağladığı mail hesabının adı ise **bağlı hesaptır**, `own`.
- **Home** ve **main**: oyunun yaşadığı sunucu ve panelin durduğu sunucu. İkisi aynı sunucu olabilir.
- **Text, code, test**: üç mail türü. `text` sunucu kodunun gönderdiği bir maildir, `code` oyuncuya giden kodlu maildir, `test` paneldeki düğmeyle gönderilen denemedir.
- **Kanıtlanmış**: oyuncu daha önce bu posta kutusuna gelen bir kodu yazdı. Kimsenin kanıtlamadığı bir adres herhangi birinin olabilir. Bir Ansekai adresi için yalnız bir Ansekai adresinden gelmiş bir kod ya da Google ile giriş sayılır. Bağlı bir hesaptan giden kod geliştiricinin mail sunucusundan geçer, bu yüzden adresi bize değil geliştiriciye kanıtlar.
- **Tenant**: Amazon'un, tek bir hesap üzerinden gönderenleri birbirinden ayırma yolu. Her geliştirici bir tenant'tır. İki tane daha vardır: `strangers` bütün oyunların kanıtlanmamış adreslere giden kodlarını, `checks` bir kontrolün maillerini gönderir.
- **Bounce**: mail geri döndü. **Complaint**: biri "spam" düğmesine bastı.
- **Token**: tek bir maile ait rastgele harfler, her denemede aynıdır.

## Baştan sona nasıl çalışır

```
oyunun home'u                             main                                   Amazon
game_mails
  look_for_ready, take_ready
  parçaları halinde mail
  hand_over  -------------------------->  post::send
    main'de: bir fonksiyon çağrısı          hangi oyun, hangi home, kimin adı
    node'da: /api/network/mail/send         take: bütün sınırlar, sonra "sending" satırı
                                            ses::send  ------------------------> SES
  settle_ready  <-----------------------    judged                                |
    sent, refused, later, unsure                                                  v
                                          listen  <---------------------------- kuyruk
                                            hear: bounce'lar ve complaint'ler
                                          run: bakar, kontrol eder, sayar, durdurur
```

1. Bir mail, [bölüm 2](part-2.md)'deki her mail gibi, oyunun home'undaki `game_mails` tablosunda durur. Gönderici bir Ansekai adresinin mailini alır, konusunu, metnini ve HTML'ini yazar, resimlerini çizer.
2. `hand_over` onu main'e verir. Home, mailde ne olduğunu ve kime gittiğini söyler. Hangi adresten çıktığını söylemez: main bunu kendisi bilir.
3. Main oyuna, geliştiricisine ve alıcıya bakar, sınırlardan geçirir ve `ready_mails`'e bir satır yazar.
4. Main mailin baytlarını yazar ve onu Amazon'a verir.
5. Cevap home'a döner, home onu kuyruğuna yazar. Gönderilen bir mail fatura için orada sayılır.
6. Bir mail hakkında sonradan olanları Amazon bir kuyruğa koyar. Main onu dinler, bounce ve complaint'leri yazar ve zarar vereni durdurur.

### Amazon'la kim konuşur

Yalnız main. Anahtar yalnız ondadır, bütün oyunların bugün birlikte ne kadar gönderdiğini de yalnız o bilir. Bir node'un anahtarı yoktur, her mail için main'e sorar. Ayarlar `ANSEKAI_SES_` ile başlayan altı satırdır ve [deploy/README.md](../../../deploy/README.md#addresses-for-games) içinde anlatılır. Onlar yokken ve admin anahtarı açana kadar geliştiriciler bunların hiçbirini görmez.

### Her taraf ne tutar

| Nerede | Ne |
|---|---|
| Oyunun home'u | Bağlı hesapların yanında adres, gösterdiği ad ve cevapların gideceği adres. Kuyruk. Bir oyunun bir ayda kaç mail gönderdiği. Main'in geliştirici hakkındaki kararlarının bir kopyası: onaylanan günlük mail sayısı ve neyin durdurulduğu |
| Main | Adlar, son 30 günün her maili için bir satır, engelli posta kutuları, tester'lar, daha çok mail istekleri ve kontrolüyle birlikte anahtar |

Home, diğer oyunların ne gönderdiğini bilmez, bu yüzden bir sınıra asla kendisi karar vermez. Main hiçbir oyuncunun adresini tutmaz: `ready_mails`'te, aynı posta kutusunun her zaman aynısını verdiği bir anahtar durur. Bir mailin metni de orada kalmaz.

### Dört cevap

| Cevap | Ne demek | Home ne yapar |
|---|---|---|
| `sent` | Amazon onu aldı | Biter. Fatura için sayılır |
| `refused` | Hiç gitmeyecek, nedenini kelime söyler | Mail bu kelimeyle `failed` olur |
| `later` | Şimdi değil. Cevap kaç saniye sonra olacağını ve neyin bekleyeceğini söyler: bu mail, adresin text mailleri ya da bütün mailleri | Mail bekler ve deneme hakkı kaybetmez. Bu mailden fazlası bekleyecekse adres dinlenir. Bir dakikadan uzun bekleyecek bir deneme o kelimeyle biter, çünkü biri sayfanın başındadır |
| `unsure` | Mailin tamamı Amazon'a ulaştı ama Amazon evet demedi | Bir kod 20 saniye sonra bir kez daha gider, çünkü biri onu bekler. Başka her mail biter, ikinci kez bir kod da |

Home bir cevabı hiç duymazsa 20 saniye sonra aynı token'la yeniden sorar. Main satırı bulur ve bildiği cevabı verir. O mailin sonu bilinmiyorsa bir kod bir kez daha gider, çünkü aynı kodun iki kez gelmesi zarar vermez. Başka her mail `unsure` olur. İki taraf da kendisi sayar, bu yüzden bir kod en çok iki kez gider. Main'de yalnız sonunu kimsenin bilmediği bir deneme sayılır (`tries`), ertelenen bir deneme hiçbir şeye mal olmaz.

Bir kod, günler sürebilecek bir şeyi beklemez. Cevap `off` ya da `no_address` ise ve oyunun gönderebilen bağlı bir hesabı varsa kod oraya geçer, sıradaki bütün diğer kodlar da onunla.

Bir cevabın arkasındaki kelimeler:

| Kelime | Cevap | Neden |
|---|---|---|
| `written` | refused | Mail biçiminde değil |
| `no_address` | refused | Oyun başka bir sunucuda yaşıyor, ya da alıcının geçerli bir adresi yok |
| `no_address` | later | Oyunun adı yok, admin onu kapatmış olabilir. Adresin mailleri yeni bir ad bekler, kodlar varsa bağlı bir hesaptan gider |
| `not_verified` | refused | Oyuncunun kanıtlamadığı bir adrese text maili |
| `no_tester` | refused | Kabul etmemiş birine deneme |
| `bounced`, `complained` | refused | Posta kutusu yok, ya da sahibi bu geliştiricinin bir mailine spam dedi |
| `returned` | refused | Posta kutusu son üç günde bu geliştiricinin bir mailini geri gönderdi. Kodlar devam eder |
| `too_many` | refused | Posta kutusuna bir günde on kod gitti ve onu kimse kanıtlamadı. Bundan sonra saatte bir tane gider |
| `text` | refused | Amazon mailin kendisini reddetti |
| `mail_too_large` | refused | Bir node'dan gelirken 600 KB'tan büyük |
| `off`, `starting`, `stopping` | later | Anahtar kapalı ya da main'de Amazon ayarları yok, main yeni açıldı ve henüz yeterince şey bilmiyor, ya da durmak üzere |
| `game_stopped`, `stopped`, `plan` | later | Oyun durdurulmuş, geliştiricinin mailleri durdurulmuş, ya da plan yalnız deneme gönderiyor |
| `day_full`, `tests_full`, `tester_full` | later | Geliştiricinin günü, denemeleri ya da bir tester'ın denemeleri doldu |
| `total_full` | later | Bütün oyunlar birlikte, Amazon'un bizden bir günde aldığının çoğunu kullandı |
| `held` | later | Bu mailleri bir fren tutuyor |
| `unchecked` | later | Bounce'ların geri gelip gelmediğini kimse bilmiyor |
| `our_trouble` | later | Hesabımızda ya da alan adımızda bir sorun var |
| `tenant`, `looking` | later | Tenant yapılıyor, ya da main onun durumuna bakıyor |
| `pace`, `slow`, `sending` | later | Bu saniyede çok fazla, çağrı çok eski, ya da bu mail tam şu an yolda |
| `amazon_away`, `main_away` | later | Amazon ya da main cevap vermiyor |
| `no_answer` | unsure | Amazon evet demedi |

### Bir günün basamakları

Bir gün her zaman son 24 saattir. Bir geliştiricinin sayısı, nerede yaşarlarsa yaşasınlar, bütün oyunları için birliktedir: Solo'da 0, Studio'da 1.000, Live'da ve limitsiz bir sunucuda 10.000. Admin bir geliştirici için daha fazlasını onaylayabilir.

Bir günün son mailleri onlara en çok ihtiyacı olanlar içindir. Parolasını unutan biri o kodu şu an bekliyor, haberler yarına kalabilir.

| Geliştiricinin gününden kullanılan | Ne durur |
|---|---|
| Yüzde 75 | Text mailleri |
| Yüzde 90 | Kimsenin kanıtlamadığı adreslere kodlar |
| Yüzde 100 | Kanıtlanmış adreslere kodlar |

Amazon'un bütün hesabımız için de bir sayısı vardır. Orada aynı fikir bir kez daha geçerlidir:

| Amazon'daki günümüzden kullanılan | Ne durur |
|---|---|
| Yüzde 50 | Bu günde 1.000 ya da daha çok mail göndermiş geliştiricilerin text mailleri, küçükler devam eder |
| Yüzde 80 | Bütün text mailleri ve denemeler |
| Yüzde 90 | Kimsenin kanıtlamadığı adreslere kodlar |
| Yüzde 98 | Her şey |

### Denemeler ve tester'lar

Denemeler güne sayılmaz. Bir geliştiricinin günde 100 denemesi vardır. Denemeler geliştiricinin kendi adresine gider, o adres hesap açılırken kanıtlanmıştır. Bir de tester'lara gider.

Tester, bunu kabul etmiş biridir. Geliştirici bir adres yazar, biz kendi sözlerimizle bir davet göndeririz ve yalnız linkin arkasındaki sayfadaki düğme evet sayılır. Bir geliştiricinin en çok on tester'ı ve günde on daveti vardır. Bir adres, kim davet ederse etsin, günde bir davet alır. Bir tester bir geliştiriciden günde en çok beş deneme alır. Bir tester'a giden her deneme, onları durduran bir link taşır; mail uygulamaları onu "abonelikten çık" düğmesi olarak gösterir. Sayfadaki "bir daha asla" ise hiçbir geliştiricinin bu adresi yeniden davet etmesine izin vermez.

Solo'da bir Ansekai adresi yalnız deneme gönderir. Oyuncuların kodları o zaman, oyunda varsa, bağlı bir hesaptan gider.

### Her günkü kontrol

Bounce ve complaint'ler Amazon'daki bir topic ve bir kuyruk üzerinden geri gelir. Bu yol bozulursa kimse fark etmez: mailler gider ve her şey yolunda görünür. Bu yüzden main, Amazon'un bunun için yaptığı iki adrese birer mail gönderir. Biri her zaman bounce, diğeri her zaman complaint olarak geri gelir. Bunların kendi tenant'ı vardır, `checks`: Amazon başka birini durdursa da kontrol, dönüş yolunun çalışıp çalışmadığını söyler. İkisi de `ready_mails`'e ulaştıysa ve hesabımızla alan adımız yolundaysa kontrol iyidir.

- Admin anahtarı ancak iyi bir kontrolden sonra açabilir. Kontrol o andaki ayarlara aittir: başka bir anahtar, alan adı ya da kuyruk yeni bir kontrol ister.
- Kontrol 24 saat sonra tekrarlanır, iyi olmazsa iyi olana kadar her saat yeniden.
- Son iyi kontrolden 26 saat sonra ya da kuyruk bir saat cevap vermezse text mailleri ve denemeler bekler. Kodlar devam eder. İkisi de admin'e birer uyarı verir ve uyarı kendiliğinden biter.

### Frenler

| Kim durdurulur | Ne zaman | Ne bekler | Nasıl biter |
|---|---|---|---|
| Bir geliştirici | Kanıtlanmamış adreslere giden 10 kod ve hepsinin onda biri bir günde geri döndü | Bu geliştiricinin bu kodları | Kendiliğinden |
| Bir geliştirici | Bir haftada 3 kişi ve alanların binde biri text maillerine spam dedi. Ya da 10 posta kutusu ve yirmide biri geri döndü | Bütün text mailleri, `texts` | Admin bırakır |
| Bir geliştirici | Amazon tenant'ı durdurdu ya da admin düğmeye bastı | Bütün mailler, `all` | Amazon tenant'ı ya da admin geliştiriciyi bırakınca |
| Herkes | Bir günde 20 posta kutusu ve mail alanların yüzde 3'ü bir maili geri gönderdi. Bir geliştiriciden en çok 9'u sayılır, denemeler sayılmaz | Kimsenin kanıtlamadığı adreslere kodlar | Kendiliğinden, ya da admin onlara baktığını söyleyince |
| Herkes | Aynısı, yüzde 5 ile | Text mailleri ve denemeler de | Aynısı |
| Herkes | Amazon `strangers` tenant'ını durdurdu | Kimsenin kanıtlamadığı adreslere kodlar | Amazon onu bırakınca |

Mailleri durdurulan bir geliştirici nedenini söyleyen bir mail, admin de bir uyarı alır. Kanıtlanmamış adreslere giden kodlar bir geliştiriciyi asla tamamen durdurmaz: bir oyuna yanlış adresler yazan kişi bir yabancıdır, oyuncular bir şey yapmamıştır. Aynı nedenle tek bir oyun herkesi asla durduramaz: 10'dan itibaren onu kendi freni tutar, bu yüzden diğerleri için 9'dan fazlası sayılmaz.

## Dosyalar

### `ready.hpp` ve `ready.cpp`: bir oyunun home'unun bildikleri

#### `struct Standing`, `kStandingColumns`, `standing_from(row, first)`
Bir geliştiricinin ne kadar gönderdiğini belirleyen şeyler: `plan`, `approved` (admin'in verdiği bir sayı, 0 yok demektir), `approved_on` (hangi planda verildiği) ve `stopped` (`texts`, `all` ya da boş). `kStandingColumns`, kullanıcılar `u` olarak adlandırılmışken bunların SQL sütunlarıdır, `standing_from` onları bu sırayla okur.

#### Sabitler
`kSharePlayers` günün text maillerine ayrılan yüzde 75'i, `kMaxSenderName` 60, sunucular arasındaki bir mail için `kMaxBody` 600 KB, `kPatience` 8 sn, main'in Amazon'u beklediğinden uzun. `kPlace` (`ready`) ve `kPerDay`, bağlı bir hesapta sunucunun, girişin ve günün durduğu sütunlara yazılır.

#### `mail_day(standing)`, `texts_a_day(day)`
Bir geliştiricinin günlük mail sayısı: planın sayısı ya da onaylanan sayı, hangisi büyükse. Her şey durdurulduysa 0. Onaylanan bir sayı, plan en az onun verildiği plan kadar pahalı olduğu sürece geçerlidir ve geliştirici o plana dönünce geri gelir. `texts_a_day` text maillerinin payıdır.

#### `as_read`, `plain_letter`, `with_one_stroke`, `struct Read`, `read_as`, `holds`, `famous` (özel)
Bir adı bir insan gibi okurlar: küçük harflerle, birbirine benzeyen işaretleri aynı harf olarak ve `i`'yi `l` gibi. `plain_letter` bunu başka alfabelerin harfleri ve işaretli Latin harfleri (listesi `kTwins`), `é` ya da `ü` gibi ünlüler ve Doğu Asya yazı tiplerinin geniş harfleri için yapar. `0`, `1` ya da `$` gibi rakamlar ve işaretler de yerine geçtikleri harf olarak okunur. `Read` kelimeleri ve bütün harfleri birlikte tutar. Listeler `kRoles` (`support` ya da `billing` gibi kelimeler, birkaç Türkçe kelime de), `kLongRoles` (insanların tiresiz de yazdığı roller), `kBrands` (bütün bir kelime olarak sayılırlar) ve `kFamous`'tur (nerede dururlarsa dursunlar sayılırlar).

#### `closed_name(text)`, `closed_sender(text)`
İnsanlar bir adı başkası sanır mı? `@`'den önceki kısım için `support` gibi tek bir kelime yeter, uzun bir kelime harflerin başında ya da sonunda da sayılır. Mailin gösterdiği adda ise böyle bir kelime başka birinin yanında durabilir: "Moonfall Support" kimin desteği olduğunu söyler, tek başına "Support" söylemez.

#### `below_ours(address)`, `valid_ready_name(name)`
Bir adres bizim alan adımızın altında mı? Kimse böyle bir adresi kendi hesabı olarak bağlayamaz. Main bunu node'lardaki oyunlar için de sorar, çünkü alan adını yalnız o bilir. Bir ad 3 ile 32 küçük harf, rakam ve tek tiredir, tireyle başlamaz ve bitmez.

#### `struct Sending`, `sending_account(database, game_id)`
Kimse adres söylemediğinde gönderen hesap: oyunun ana hesabı. Gönderemeyen bir Ansekai adresi işi çalışan bağlı bir hesaba bırakır: bu adresler kapatıldığında, adı elinden alındığında, planı yalnız deneme gönderdiğinde ya da bir dakikadan uzun dinlendiğinde. Böylece bir plan bittikten sonra da oyuncu kodunu alır. Bağlı bir hesap yoksa, dokuz dakikadan az dinlenen bir adres kodu yine alır, kod zamanında ulaşır. On dakika beklemesi gereken bir adres, örneğin Amazon'daki günümüz dolduğunda, almaz: oyuncu kod gelmeyeceğini hemen duyar. Tersine yardım yoktur: dinlenen bağlı bir hesap geliştiricinin kendi işidir ve on dakikadan az dinlendiği sürece kod alır. Mail vermeyen bir planda alınmış bir adres ana hesap değildir. Plan mail vermeye başlayınca, oyunun ana hesabı olmadığı sürece onun işini yapar. Anahtarı yalnız main bilir. Başka bir sunucu kendisine en son söyleneni esas alır: adres bunun için dinlenirken `last_stage` içinde duran `off` ya da `no_address`. Çağıranlar: `order.cpp`, `routes.cpp`, `save_account`, `settle_ready` ve `code_account`.

#### `struct ReadyForm`, `save_ready(database, game_id, form)`
Oyun için bir ad alır ve adresi home'a kaydeder. Boş metin tamam demektir. Kelimeler `invalid_sender_name`, `sender_name_closed`, `invalid_reply_to`, `main_away`, `game_not_found` ve `take_name`'in kelimeleridir.
1. Gösterilen ad ve cevapların gideceği adres burada kontrol edilir.
2. Ad main'e sorulur (`take_name`), bir node'da `/api/network/mail/name` üzerinden. Yeniden sorulunca aynı şeyi söyler, bu yüzden yolda ne kaybolursa kaybolsun düğmeye bir kez daha basmak yeter.
3. Oyunun sırasında satır yazılır, her oyun için bir tane. Kaydetmek bir dinlenmeyi bitirir. Hemen denenmiş sayılır, çünkü herkesin mailleri bu yoldan gider. Oyunun ana hesabı yoksa ve plan denemeden fazlasını gönderiyorsa ana hesap olur.

#### `try_again(database, user_id)`
Bir geliştiricinin bütün adreslerinin dinlenmesini bitirir ve bekleyen maillerini şimdi sorar. Bir sınır, bir durdurma ya da plan değiştiğinde (`billing.cpp`'deki `announce`) çağrılır, hem main'de hem de geliştiricinin oyunu olan her node'da. Daha büyük bir planda bekleyenler için yer olabilir.

#### `struct Handed`, `handed_json(handed)`, `hand_over(main, mail)`, `main_of(database)`
`Handed` cevaptır: `result`, `why`, `seconds` ve `what` (`mail`, `texts` ya da `all`). `hand_over` main'in kendisinde `post::send`'i, bir node'dan `/api/network/mail/send`'i çağırır. Hiçbir cevaba körü körüne güvenmez: yalnız dört sonuç sayılır, saniyeler bir günün altında kalır, gerisi `main_away` ile `later` olur. Ulaşılamayan bir main için asla fırlatmaz. `main_of` main'in adını verir, main'in kendisinde boştur.

### `post.hpp` ve `post.cpp`: main'in tarafı

#### Sabitler
| Ad | Değer | Anlamı |
|---|---|---|
| `kPatience` | 5 sn, 1 sn | En uzun ifade ve bir satır için en uzun bekleme |
| `kTooLate` | 2 sn | Bundan uzun bekleyen bir çağrı gönderilmez, sunucusu yakında vazgeçer |
| `kMembersAtOnce`, `kMemberTextsAtOnce` | 3, 2 | Diğer sunucuların aynı anda içerideki çağrıları ve bunların text ve deneme olanları |
| `kTestsADay`, `kTestsATester` | 100, 5 | Bir geliştiricinin denemeleri, bir tester'a giden denemeler |
| `kUnprovenShare` | 90 | Kanıtlanmamış adreslere kodların durduğu yüzde |
| `kUnprovenAMinute`, `kUnprovenAMailbox` | 30, 10 | Bu kodların bir geliştirici için dakikadaki sayısı ve bir posta kutusuna bütün oyunlardan bir günde. Sonra saatte bir |
| `kStillSending` | 15 sn | Bir mail üzerinde bundan uzun çalışılmaz |
| `kAwayInARow` | 3 | Bu kadar cevapsız mailden sonra 30 saniye kimse Amazon'a sormaz |
| `kDayOfSmall` | 1000 | Bunun altındaki bir geliştirici küçüktür |
| `kTextsHalf`, `kTextsEnd`, `kUnprovenEnd`, `kCodesEnd` | 0.5, 0.8, 0.9, 0.98 | Amazon'daki günümüzün basamakları |
| `kPace` | 0.9 | Amazon'un saniyede aldığı maillerin bu kadarı |
| `kStopBounces`, `kStopBouncesShare` | 10, 50 | Bir geliştiricinin text maillerini durduran bounce'lar, pay binde olarak |
| `kStopComplaints`, `kStopComplaintsShare` | 3, 1 | Complaint'ler için aynısı |
| `kBrakeBounces`, `kBrakeUnproven`, `kBrakeTexts` | 20, 3, 5 | Herkes için fren, paylar yüzde olarak |
| `kBlockedDays`, `kReturnedDays` | 14, 3 | Bir posta kutusunun kaç gün mail almadığı: olmayan biri ve bir maili başka bir nedenle geri gönderen biri |
| `kKeptDays`, `kRestDays` | 30, 90 | Gün: bir mailin satırı, silinen bir oyunun adı |
| `kStrangers`, `kChecks` | `strangers`, `checks` | Geliştirici olmayan iki tenant |
| `kVerdict` | 2 dk | Bir mail reddedildiğinde, bir tenant'a ya da hesabımıza bakışın ne kadar geçerli olduğu |
| `kStale`, `kDeaf` | 26 saat, 1 saat | İyi bir kontrol olmadan, kuyruğun cevabı olmadan |
| `kMaxPicture` | 100 | Bir resmin adındaki harfler |

#### `struct Verdict`, `struct Desk` (özel)
`Desk`, main'in veritabanı olmadan bildiği her şeydir ve tek bir mutex'in arkasındadır: anahtar, hesabımızın durumu ve onu ne zaman öğrendiği, frenler, bu saniyedeki yer, yolda olanlar ve `run` thread'inin yapacakları. Yeniden başlatma bunları unutur ve yeniden bakar. `Verdict`, bir tenant'ın son bakıştaki durumudur.

#### `later`, `refused`, `text_in`, `tenant_of`, `reason`, `from_base64` (özel)
Küçük yardımcılar: iki cevap, hiç fırlatmayan bir alan, bir tenant'ın adı (`u-` ve geliştiricinin id'si), bir hatanın ilk satırı ve bir resmin baytları.

#### `class Door` (özel)
İçerideki mailleri sayar ve sunucu durunca kimseyi içeri almaz. Sunucunun sonu, içeridekiler yazılana kadar bekler. Sunucular arasındaki thread'ler odaların çağrılarını da taşır. Bu yüzden diğer sunucuların mailleri onlardan en çok üçünü, text mailleri ve denemeler ikisini alabilir.

#### `struct Wish`, `wish_from(body, member)` (özel)
Bir çağrının anlattığı mail. Yalnız bildiği alanları okur ve her birini kontrol eder. Geçerli bir oyun, token ya da tür yoksa istek de yoktur. Tercihlerin linki, çağıran sunucuya gitmelidir, başka bir link atılır.

#### `ask_for_look(tenant)`, `ask_for_tenant(tenant)` (özel)
Bir tenant'ı bakılacaklar ya da yapılacaklar listesine koyar. Yapılamayan bir tenant bir dakika sonra yeniden denenir.

#### `held_back(wish, texts_of_owner)` (özel)
Herkesin maillerini durduran şeyler: hesabımız henüz bilinmiyor ya da bir sorunu var, kontrol çok eski, bir fren basılı, ya da Amazon'daki günümüzün çoğu kullanıldı. Bir saattir hesabımıza bakılamadıysa text mailleri ve denemeler de bekler.

#### `no_room(wish)` (özel)
Bir mail gitmeden önceki son soru. Amazon orada mı ve bu saniyede yer var mı? Evet, o yeri alır. Her saniyenin son üçte biri kodlar içindir. Üç cevapsız mailden sonra 30 saniye kimse sormaz, sonra tek bir mail Amazon'un geri gelip gelmediğini öğrenir.

#### `struct Owner`, `struct Taken`, `take(database, wish, owner, to_key, came)` (özel)
Sınırlardan geçer ve satırı yazar, tek transaction içinde. Bir geliştiricinin bütün mailleri, hangi sunucudan gelirse gelsin, tek sırada durur (`db::line_up`). Sınırlar ancak böyle tutar ve bir token ancak böyle bir kez gider. Bu sırayla:
1. Token: gönderilmiş ya da reddedilmiş bir mail eski cevabını verir, yolda olan `sending` der.
2. Posta kutusu: herkes için ya da bu geliştirici için engelli mi.
3. Geliştiricinin günü, ya da denemeleri.
4. `held_back`.
5. Kanıtlanmamış bir adrese giden kod için: dakikada 30, bu posta kutusunun bütün oyunlardan aldığı kodlar ve bu geliştiricinin freni.
6. İki saniyeden eski bir çağrı geri gider.
7. `no_room`.

Sonra satır `sending` olur ve oyunun adı bu andan itibaren kullanılmış sayılır.

#### `write(database, id, tries, handed, message_id)` (özel)
Bir denemenin nasıl gittiğini yazar, yalnız o deneme için. Amazon'un kesinlikle almadığı bir mail `sending_at`'ini kaybeder, böylece güne sayılmaz. Deneme hakkı da kaybetmez: `take`, `tries` sayısını yalnız daha önce `sending` ya da `unsure` olan bir mail için artırır. Böylece on kez ertelenmiş bir kod da gerekirse yine bir kez daha gider.

#### `judged(answer, wish, tenant, looked)` (özel)
Amazon'un cevabının bu mail ve diğerleri için ne demek olduğu. Dolu bir saniye yeri boşaltır, dolu bir gün her şeyi beş dakika bekletir, bilinmeyen bir tenant yapılır ve ona bakılır. Bir ret daha zordur: Amazon hem kötü bir mail hem de durdurduğu bir tenant için aynı şeyi söyler. Bu yüzden ilk ret `looking` der, `run` tenant'a bakar ve sonraki deneme daha çok şey bilir. O retten önceki durumu hiçbir şey kanıtlamaz, Amazon bir tenant'ı iki mail arasında durdurur. Kendi hesabımız ve alan adımız için de aynısı geçerlidir: onlara son bakış iki dakikadan eskiyse `look_now` hemen yeni bir bakış ister ve mail birkaç saniye daha bekler. Ancak hepsi şimdi yolundaysa mailin kendisi `text` ile `refused` olur.

#### `read_switch(database)` (özel)
Anahtar açık mı ve son iyi kontrol şimdiki ayarlara mı ait?

#### `look_at_account()` (özel)
Amazon'daki sayılarımız ve alan adımızın durumu, beş dakikada bir. Cevapsız tek bir soru hiçbir şeyi değiştirmez, sonraki on saniye sonra gelir. Art arda üçünden sonra bütün mailler bekler: Amazon'un kabul etmediği bir anahtarla her mail reddedilirdi ve nedenini kimse bilmezdi. Mailler bizim yüzümüzden bekliyorsa, Amazon hesabı inceliyorsa ve günün yarısı kullanıldıysa admin'e bir uyarı verir.

#### `look_at_tenant(database, name)` (özel)
Amazon bir geliştiriciyi durdurdu mu ya da bıraktı mı? `stop`'u `all` ve `amazon` ile çağırır ya da bunu geri alır.

#### `make_tenant(database, name)` (özel)
Aralarında bir beklemeyle üç çağrıda bir tenant yapar: tenant'ın kendisi, sonra onun için alan adımız ve configuration set. Biri başarısız olursa false döner.

#### `begin_check(database)`, `settle_check(database)` (özel)
İlki `checks` tenant'ını yapar ve bir kontrolün iki mailini gönderir. İkincisi son kontrolün ikisinin de geri gelip gelmediğine bakar.

#### `count_bounces(database)` (özel)
Geri dönenleri 30 saniyede bir sayar: son günde herkesinkini, son haftada her geliştiricininkini. Her posta kutusu bir kez sayılır, "spam" düğmesine on kez basan biri tek kişidir. Denemeler hiç sayılmaz.
- **Herkes için.** Text mailleri ve kodların posta kutuları her geliştirici için ayrı sayılır ve bir geliştiriciden, bir maili geri gönderenlerin en çok 9'u sayılır (`kStopBounces` eksi bir). 10'dan itibaren o geliştiricinin kendi freni tutar, bu fren ise birçok oyunda aynı anda çıkan bir sorun içindir. `hold_unproven` ile `hold_texts`'i ayarlar ve uyarıyı verir.
- **Bir geliştirici için.** Yalnız text mailleri sayılır: bir yabancının geri döndürdükleri kimsenin suçu değildir. Bir durdurma kaldırılmadan önce olanlar yeniden sayılmaz.

#### `hear(database, event)`, `listen(stop)` (özel)
`listen` kendi thread'inde Amazon'un kuyruğunda bekler. `hear` bir olayı kuyruktan çıkmadan önce yazar, yazamazsa olay yeniden gelir. Olmayan bir posta kutusu herkes için 14 gün engellenir, çünkü yeniden açılabilir. Başka her bounce yalnız oradaki sunucunun bu maili beğenmediğini söyler: bu geliştiricinin text mailleri ve denemeleri üç gün oraya gitmez, kodlar gider. `+kelime` taşıyan bir adres, arkasındaki posta kutusu hakkında bir şey söylemez, bu yüzden bounce'u o kutuyu asla herkes için engellemez. Bir maile spam diyen biri bu geliştiriciden artık text maili almaz, kodlar yine gelir.

#### `ask_one(database, looked)` (özel)
Yapılacak bir şey varsa Amazon'a soran tek bir iş: beş dakikada bir ya da `look_now` isteyince hesabımıza bakış, sonra yapılacak bir tenant, bakılacak bir tenant ya da bir kontrol. Amazon saniyede böyle bir çağrı alır, bu yüzden `run` her turda bir tane yapar. Beş dakikalık bakıştan sonra Amazon'un durdurduğu her geliştiriciyi de sorar: bunun ne zaman bittiğini bize kimse söylemez.

#### `save_unsaved(database)`, `clean(database)` (özel)
Veritabanı yokken gönderilmiş mailler sonra yazılır. Saatte bir 30 günden eski satırlar, süresi dolan engeller, kimsenin cevaplamadığı davetler ve 90 gün dinlenmiş adlar gider.

#### `configure(config)`, `open()`
Ayarları okur. Anahtar açık mı ve ona ait bir kontrol var mı?

#### `send(mail, member)`
Bir maili Amazon'a verir ve ona ne olduğunu söyler. `member` çağıran sunucudur, bu sunucu için boştur. Home'un geliştirici hakkında söylediği sayılmaz, main onu kendi veritabanından okur.
1. Mail biçimindedir, kapıda yer vardır ve anahtar açıktır. Açıldığından beri anahtarı okumamış bir main `starting` der. Amazon ayarları olmayan bir main ise kapalı bir anahtar gibi `off` der, bu kendiliğinden değişmez.
2. Oyun çağıran sunucuda yaşar ve bir adı vardır. Oyun durdurulmamıştır, geliştiricisinin mailleri de.
3. Bir text maili kanıtlanmış bir adrese, bir deneme geliştiriciye ya da bir tester'a gider.
4. Main, mailin hangi adresten çıktığını yazar. Gösterilen ada ve cevap adresine yeniden bakılır. Kanıtlanmamış bir adrese giden kod, mailin dışında geliştiricinin hiçbir sözünü göstermez.
5. Linkleri https ise mail uygulamalarının "abonelikten çık" düğmesi için başlıklar girer.
6. `take`, `ses::send`, `judged` ve `write`.

#### `take_name(wish, member)`
Bir oyun için `@`'den önceki adı alır: `address` ya da `error` döner. Kelimeler `ready_off`, `game_not_found`, `reply_to_unknown`, `invalid_name`, `name_reserved` ve `name_taken`'dır. Bir oyunun tek adı vardır. Bir oyuncuya ilk mail gidene kadar değişebilir, ondan sonra oyun ne isterse istesin aynısını alır: oyuncular bu adrese hayır dedi ya da onu tanıyor. Geliştirici için bir tenant da bu sırada yapılır.

#### `release_name(database, game_id)`
Bir oyun silindi. O addan kimse hiç mail almadıysa ad serbesttir. Aldıysa 90 gün dinlenir ve ondan önce onu yalnız geliştiricisi alabilir.

#### `stop(database, user_id, level, why)`
Bir geliştiricinin maillerini durdurur (`texts` ya da `all`), boş bir düzeyle bırakır. Geliştiricinin oyunu olan diğer sunucular bunu hemen duyar, geliştirici bir mail alır, durduran admin değilse admin de bir uyarı alır.

#### `overview(database, user_id, email, game_id)`, `admin_view(database)`
Bir oyunun ayarlarının gösterdiği şey ve admin tarafının **Mail** sayfası: anahtar, kontrol, Amazon'daki hesabımız ve bir haftada geri dönenler. Anahtar kapalıyken `overview` yalnız `{"open": false}` der. `admin_view` içindeki `checking`, bir kontrolün iki maili de geri gelene kadar true'dur. Herkesi tutan her şeyin kendi alanı vardır: kendi frenlerimiz için `holdUnproven` ve `holdTexts`, Amazon `strangers` tenant'ını durdurduysa `strangersOff`, hesabımız için `trouble` ve kuyruk için `deaf`.

#### `count_from_now(database)`, `check()`, `turn(database, on)`
Admin bounce'lara baktı, eskileri artık sayılmaz ve herkes devam eder. Admin bir kontrol ister, onu `run` yapar. Anahtar yalnız bu ayarlarla iyi bir kontrolden sonra açılır, kapatmak her zaman çalışır.

#### `close_door()`, `wait_until_quiet()`, `run(stop)`
`close_door` sunucu dururken yeni bir maili içeri almaz, `wait_until_quiet` içeridekileri en çok altı saniye bekler. `run` bütün bunların thread'idir. `listen`'i başlatır, sonra 1,1 saniyede bir döner. Kontrol 26 saattir geri gelmediyse ya da kuyruk bir saattir cevap vermiyorsa bunu admin'e söyler, bitince de geri alır. Bir node'da ve ayarlar yokken hemen biter.

### `post_routes.cpp`: bunun route'ları

#### Sabitler
Günde `kMostWanted` 10.000.000 mail, `kMaxPurpose` 1.000 harf, `kPageSize` 50 geliştirici.

#### `text_in`, `number_in` (özel)
Hiç fırlatmayan alanlar. Bir sayı 1 ile `kMostWanted` arasındadır ya da 0'dır.

#### `member_send`, `member_name` (özel)
Başka bir sunucunun bir maili ya da bir adı. Çağrıyı ağın bir üyesi imzalamış olmalıdır ve yalnız main cevap verir.

#### `ready`, `ask` (özel)
Bir oyunun ayarlarının gösterdiği şey ve günde daha çok mail isteği. İkisi de main'e sorulur, çünkü gün geliştiricinin bütün oyunları için sayılır. Bir istek, geliştiricinin şimdiki sayısından büyük bir sayı (`invalid_wanted`) ve en çok 1.000 harflik bir amaç (`invalid_purpose`) ister. Yeniden istemek bekleyen isteğin yerine geçer ve admin'lere yalnız bir kez söylenir. Askıya alınmış bir hesap istekte bulunamaz.

#### `requests_json`, `senders_json`, `admin_page`, `admin_show`, `admin_change` (özel)
Admin'in sayfası: açık istekler ve adresi olan geliştiriciler, sayfa başına 50, bugün en çok gönderen önce. `promised`, hepsinin birlikte bir günde ne kadar gönderebileceğini toplar: her birinin `mail_day` sayısını, yani planın ya da onaylanan sayıyı, bütün mailleri durdurulan biri için 0'ı. `admin_change` her değişikliğin yoludur: kim soruyor, değişiklik, sonra sayfanın şimdiki hali.

#### `set_limit`, `decide`, `change_limit`, `change_stop`, `close_name`, `open_mailbox` (özel)
Admin'in değiştirdikleri. Bir sayı, Amazon'un bizden aldığından büyük olamaz (`above_our_own`) ve planınkinden büyük olmalıdır (`not_above_the_plan`). Amazon'dan gelen bir durdurma yalnız orada bitebilir (`stopped_by_amazon`). Kapatılan bir ad oyunundan alınır ve kimse onu yeniden alamaz. `open_mailbox`, engelli bir posta kutusuna yeniden mail gitmesini sağlar (engelli değilse `address_not_blocked`). Bir `invites` satırına dokunmaz: davetlere "bir daha asla" diyen kişinin sözünü yalnız kendisi geri alabilir.

#### `add_routes(router)`
| Route | Kim | Ne yapar |
|---|---|---|
| `POST /api/network/mail/send`, `/name` | Ağdan bir sunucu | Bir mail verir, bir ad alır |
| `GET /api/mail/ready` | Oyunun sahibi | Ad, gün, denemeler, tester'lar, neyin durdurulduğu |
| `POST /api/mail/limit` | Giriş yapmış bir geliştirici | Günde daha çok mail ister |
| `GET /api/admin/mail` | Admin | Mail sayfası |
| `POST /api/admin/mail/check`, `/switch` | Admin | Bir kontrol başlatır, açar ya da kapatır |
| `POST /api/admin/mail/decide`, `/limit`, `/stop` | Admin | Bir isteği cevaplar, bir geliştiricinin sayısını ayarlar, mailleri durdurur ya da bırakır |
| `POST /api/admin/mail/name`, `/mailbox`, `/counts` | Admin | Bir adı kapatır, bir posta kutusunu açar, herkesin eski bounce'larını saymamayı söyler |
| `POST /api/mail/testers`, `/testers/remove` | Giriş yapmış bir geliştirici | Bir tester davet eder, birini çıkarır |
| `GET` ve `POST /api/mail/tester` | Linki olan herkes | Bir davetin sayfası ve düğmeleri |

Son iki satırı `testers::add_routes` ekler. Bir adresi kaydetmek burada değildir: `POST /api/game/mail/ready` oyunun home'una gider, bkz. [bölüm 2'deki routes.cpp](part-2.md#routeshpp-ve-routescpp-paneldeki-mail-sayfası).

### `testers.hpp` ve `testers.cpp`: deneme maili alan insanlar

#### Sabitler
`kMostTesters` 10, bir geliştirici için `kInvitesADay` 10, bir evet için `kInviteDays` 7, `kTestsATester` 5, `kMaxToken` 1200, linklerin anahtarı için `kPurpose` (`mail testers`), bir geliştirici için dakikada 30 `kChanges`, bir adres için dakikada 30 `kPresses`.

#### `link_for(owner_id, address)`, `struct Invited`, `invited_by(token)` (özel)
Bir davetin linki geliştiriciyi ve adresi taşır, bu sunucunun `mail testers` anahtarıyla kilitlidir. Bu yüzden kimse başkası için bir link yapamaz ve link hiçbir tabloda durmaz. `invited_by` onu açar.

#### `half_hidden(address)` (özel)
`j***@example.com` gibi bir adres: kişiyi tanıyana kim olduğunu söyler, diğerlerine bir şey söylemez.

#### `struct Caller`, `caller_of`, `show`, `invite`, `add`, `remove` (özel)
Geliştiricinin route'ları. Yalnız giriş yapmış geliştirici, anahtar ve program değil. `invite` olmadığında bir kelime verir: `invalid_address`, `own_address`, `mail_off`, `tester_known`, `tester_refuses`, `too_many_testers`, `invited_today`, `too_many_invites`. Günde bir davet posta kutusu için sayılır, bir `+kelime` onu başka bir kutu yapmaz. Askıya alınmış bir hesap davet edemez. Davet oyunun değil sitenin bir mailidir ve içinde geliştiricinin hiçbir sözü yoktur.

#### `unknown`, `page`, `open_page`, `press` (özel)
Linkin arkasındaki sayfa durumu ve ne yapılabileceğini söyler: kabul et, durdur ya da bir daha asla. Onu açmak hiçbir şeyi değiştirmez, mail sunucuları da link açar. `press` sayfanın düğmesidir ya da bir mail uygulamasınınki. "Bir daha asla" bütün geliştiricilerin denemelerini bitirir ve yeni davetleri engeller.

#### `set_site(public_url)`
Sitenin adresi, linkler oraya gider.

#### `key_of(address)`
Hiçbir adresin tutulmadığı yerde bir posta kutusunun yerine duran şey: bu sunucunun bir anahtarıyla bir HMAC. `@`'den önceki bir `+kelime` fark etmez, posta kutusu aynıdır.

#### `may_get(database, owner_id, owner_email, address)`, `leave_link(...)`
Bu geliştirici mi, yoksa kabul etmiş bir tester mı? Cevap adresi için de aynı soru sorulur. `leave_link` denemeleri durduran linktir, geliştirici için boştur.

#### `list_json(...)`, `add_routes(router)`
Önce kendi adresi, sonra durumlarıyla (`confirmed`, `invited` ya da `late`) ve her birine bugün kaç deneme daha gidebileceğiyle tester'lar.

### `small_page.hpp` ve `small_page.cpp`: maillerdeki linklerin arkasındaki sayfalar

#### `small_page(status, tr, title, inside)`
Script'i olmayan küçük bir HTML, hiçbir şeyin çalışmasına ve yüklenmesine izin vermeyen bir politika ve `no-store` ile. Onu açan bizim kullanıcımız değildir, bu yüzden üzerindeki hiçbir şey bir yere götürmez. Tercihlerin sayfası ([bölüm 2](part-2.md#choiceshpp-ve-choicescpp-bir-oyuncunun-kapattıkları)) ve tester'ların sayfası onu kullanır.

#### `small_form(token, title, text, wish, label, quiet)`
Düğmesiyle tek bir soru. Çağıran temiz metinler verir.

#### `wants_turkish(request)`
Sayfa tarayıcı gibi Türkçe ya da İngilizce konuşur.

### `ses.hpp` ve `ses.cpp`: Amazon'a yapılan çağrılar

Her fonksiyon Amazon'a bir ya da birkaç çağrı yapar ve ne döndüğünü söyler. Bunun bir mail ya da bir geliştirici için ne demek olduğuna `post.cpp` karar verir.

#### Sabitler
`kConnectSeconds` 2, bir çağrı için `kSeconds` 5, tenant yapmanın her adımı için `kMakeSeconds` 20, kuyruk için `kPollSeconds` 20, `kEventsAtOnce` 10, `kMaxAnswer` 4 MB, bir hatanın `kMaxWords` 300 harfi.

#### `struct Settings`, `struct Fetched`, `end_early`, `ask(method, call, seconds, stop)` (özel)
libcurl üzerinden tek bir HTTPS çağrısı, `site/aws.cpp` imzalar. `Fetched` karşı tarafın çağrının tamamını okumuş olup olamayacağını da söyler: `Away` ile `Unsure` arasındaki fark budur. Duran bir sunucu kuyruktaki beklemeyi hemen bitirir.

#### `mail_call`, `queue_call`, `text_in`, `struct Trouble`, `trouble_in`, `says`, `base64`, `arn_of` (özel)
SES'e ve kuyruğa (SQS) yapılan çağrılar, hiç fırlatmayan bir alan, bir hatanın adı ve sözleri, ve bir tenant'ın hesabındaki bir şeyin tam adı. SES bir hatanın adını yalnız `x-amzn-ErrorType` başlığında, SQS ise gövdede söyler.

#### `enum class Result`, `struct Answer`
Verilen bir maile ne olduğu. Özel `meaning(fetched)` bunu önce hatanın adından, sonra sözlerinden bulur.

| Sonuç | Ne zaman |
|---|---|
| `Sent` | Maili aldı |
| `Busy` | Bu saniyede çok fazla |
| `Crowded` | Çok fazla mailimiz orada başka mail sunucularını bekliyor |
| `Full` | Günümüz doldu |
| `Tenant` | Tenant'ı tanımıyor ya da ihtiyaç duyduğu her şeyle tanımıyor |
| `Refused` | Hiçbir şey almadı, nedeni cevabından belli değil |
| `Away` | Kimse cevap vermedi ve mail kimsede yok |
| `Unsure` | Mailin tamamı ondaydı ve evet demedi, ya da kendi sunucularında sorun vardı |

#### `no_mailbox(bounce)` (özel)
Bir bounce böyle bir posta kutusu olmadığını mı söylüyor? Diğer bounce'lar mail ya da sunucu hakkındadır.

#### `configure`, `configured`, `faked`, `domain`, `region`, `fingerprint`
Ayarlar, hepsinin olup olmadığı ve Amazon'un yerine testlerin cevap verip vermediği (`ANSEKAI_SES_URL`). `fingerprint` ayarların gizli anahtarsız, tek metin halidir: başka ayarlarla yapılan bir kontrol bunlar hakkında hiçbir şey söylemez.

#### `struct Mail`, `send(mail)`
Bir maili tenant'ı, configuration set'i ve üç etiketle verir: oyun, tür ve `ready_mails`'teki satırın id'si. Bu id her olayla geri gelir.

#### `make_tenant(tenant, step, arn)`, `struct Tenant`, `tenant(name, words)`
Bir tenant yapmanın üç adımından biri, zaten orada olan bir adım da iyi gitmiş sayılır. Ve bir tenant'ın durumu: `ENABLED`, `REINSTATED` ya da `DISABLED`.

#### `struct Account`, `account(words)`, `domain_trouble()`
Hesabımızın durumu: günde ve saniyede kaç mail, ne kadar gönderildi, gönderebiliyor mu ve Amazon onun hakkında ne diyor. `domain_trouble` alan adında neyin eksik olduğunu söyler. Boş metin eksik yok demektir, hiç metin olmaması Amazon'un cevap vermediğini gösterir.

#### `struct Event`, `events(ok, stop)`, `done(event)`
Mailler hakkında haber için en çok 20 saniye bekler. Yalnız kesin bir bounce ve bir complaint sayılır, gerisi `Other`'dır. `done` bir olayı kuyruktan çıkarır.

## Tablolar

Hepsi `206_ready_mail.sql`'den gelir.

| Tablo ya da sütun | Nerede | Bir satır nedir |
|---|---|---|
| `game_mail_accounts.kind`, `reply_to` | Home | Bağlı bir hesap mı, bir Ansekai adresi mi, ve cevapların nereye gittiği |
| `mail_usage`, `usage_days.mails` | Home | Bir oyunun bir ayda ve bir günde gönderdiği mailler |
| `players.email_sure_at`, `player_codes.ours` | Home | Bir oyuncunun adresini bizim bir mailimizin ya da Google'ın ne zaman kanıtladığı, ve bir kodun Ansekai adresinden çıkıp çıkmadığı. Migration, var olan oyuncular için hiçbir şey doldurmaz, bkz. [codes.cpp](../backend-players/part-1.md#backendsrcplayerscodescpp-biletler-ve-kodlar) |
| `users.mail_day_limit`, `mail_day_plan`, `mail_stopped` | Main, home'larda bir kopyası | Onaylanan sayı, hangi planda verildiği, neyin durdurulduğu |
| `users.mail_stopped_why`, `mail_stopped_at`, `mail_lifted_at`, `mail_tenant_at` | Main | Neden ve ne zamandan beri, ne zaman kaldırıldığı ve Amazon'un geliştiriciyi ne zamandan beri tanıdığı |
| `ready_names` | Main | Oyunuyla bir ad. Kapatılan bir ad kalıcıdır |
| `ready_mails` | Main | Son 30 günün bir maili, adresi ve metni olmadan |
| `ready_blocked` | Main | Hiçbir şey almayan bir posta kutusu. `bounced` herkes için, `returned` ve `complained` bir geliştirici için, `invites` davetler için geçerlidir |
| `mail_testers` | Main | Davet edilmiş ya da kabul etmiş bir tester |
| `mail_limit_requests` | Main | Bir geliştiricinin daha çok mail için son isteği |
| `site_settings.ready_mail` ve dört sütun daha | Main | Anahtar, son iyi kontrol ve ayarları, `strangers` tenant'ı, bounce'ların ne zamandan beri sayıldığı |

## Dikkat edilecekler

- **Token mailin kendisidir.** Bir mailin her denemesinde aynıdır. Yeni bir deneme için yeni bir token maili iki kez gönderirdi.
- **Sınırlar `sending_at`'i sayar.** `sending`, `sent` ve `unsure` için doludur. Yalnız Amazon'un maili kesinlikle almadığı durumda boşaltın.
- **Kanıtlanmış her zaman kanıtlanmış değildir.** Bağlı bir hesap için `email_verified_at` yeter, bir Ansekai adresi `email_sure_at` ister. `players::sure_of` kullanın.
- **Türlerin iki adı vardır.** Sunucu kodunun bir maili `game_mails`'te `custom`, `ready_mails`'te `text`'tir.
- **`desk.mutex` altında Amazon'a ya da veritabanına asla sormayın.** Her mail ona ihtiyaç duyar.
- **Mailden fazlasını yalnız `run` sorar.** Amazon, hesaplar, tenant'lar ve alan adları için saniyede bir çağrı alır.
- **Yeni ayarlar anahtarı kapatır.** Yeni bir anahtar da: onunla iyi bir kontrol yapılana kadar hiçbir şey gitmez.
- **İki pay aynı adı taşır.** `kSharePlayers` `ready.cpp`'de 75, bağlı hesaplar için olan `sender.cpp`'de 80'dir. `kTestsATester` hem `post.cpp`'de hem `testers.cpp`'de durur, ikisini de değiştirin.
- **Home main'den eski ya da yeni olabilir.** Tanımadığı bir cevap `later`'dır. Maillerin sayılarını aldığını söylemeyen bir node hesabı yeniden alır.
- **Bir adresi çıkarmak adını saklar.** Home'daki satır gider, main'deki ad oyunla kalır.

## Nasıl değiştirilir

**Bir plan için başka bir mail sayısı.** Planın `mail_day` değeri, admin plan yapılırken verir. Studio ve Live'ın sayıları belgelerde de durur.

**Bir maili bekletmek için yeni bir neden.** `send` ya da `take` içinde yeni bir kelimeyle `later` ya da `refused` döndürün ve cümlesini panelin `mail/words.ts` dosyasına ekleyin. Herkesi durduruyorsa onu `held_back`'e koyun ve `admin_view`'da gösterin.

**Başka bir sınır ya da fren.** `post.cpp`, `testers.cpp` ve `ready.cpp`'nin başındaki sabitler. Sayıları `test_ready_mail_limits` ve `test_ready_mail_stops` bilir.

**Kimsenin alamayacağı yeni adlar.** `ready.cpp`'deki listeler. Birim testi `names_are_nobody_else` hangi adların boş kalması gerektiğini söyler.

**Amazon'dan başka bir sağlayıcı.** Amazon'u bilen tek dosya `ses.cpp`'dir. Fonksiyonlarını ve `Result`'ın anlamını koruyun.

**Nasıl test edilir.** `backend/tests/e2e/ready_mail.py`, gerçek bir sunucu ve her imzayı kontrol eden, testlere ait bir Amazon (`amazon.py`) ile on testtir. `backend/tests/game_mail_test.cpp` adları, günü, başlıkları ve imzayı test eder.
