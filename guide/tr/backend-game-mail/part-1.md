# backend-game-mail, bölüm 1: biçimler, koruma, mail sunucusuyla konuşma, mektuplar ve şablonlar

## Bu bölüm nedir

Ansekai, oyunlar için bir backend'dir. Bir geliştirici oyununa kendi mail hesaplarını bağlar ve oyun oyuncularına bunlarla yazar. Bu bölüm veritabanı gerektirmeyen dosyaları anlatır. Beş soruya cevap verirler:

1. **Biçimler** (`forms.hpp`, `forms.cpp`): bu metin bir mailde olabilir mi, hangi biçimde?
2. **Koruma** (`guard.hpp`, `guard.cpp`): bu sunucu şu adrese bağlantı açabilir mi?
3. **SMTP** (`smtp.hpp`, `smtp.cpp`): bir mail bir mail sunucusuna nasıl ulaşır ve nereye kadar geldi?
4. **Mektup** (`letter.hpp`, `letter.cpp`): bütün bir mailin baytları nelerdir?
5. **Şablon** (`template.hpp`, `template.cpp`, `page.cpp`, `filling.hpp`, `filling.cpp`, `picture.cpp`): parça satırları, oyuncunun dilinde, nasıl HTML ve metin olur?

Hesaplar, saklanan şablonlar, kuyruk, tercih sayfası ve route'lar [bölüm 2](part-2.md) içindedir.

Bilinmesi gereken kelimeler:
- **SMTP**: mail sunucularının protokolü; tek satırlık komutlar ve üç rakamlı cevaplar. 2xx evet, 4xx şimdi değil, 5xx hayır demektir.
- **TLS**: bir bağlantının etrafındaki şifreleme. **STARTTLS** onu zaten açık olan bir bağlantıda başlatır.
- **Başlık (header)**: mailin tepesindeki `Subject: Merhaba` gibi bir satır. Değerin içindeki bir satır sonu yeni bir başlık başlatırdı.
- **MIME**: bir mailin birkaç sürümü ve resimleri nasıl taşıdığı.
- **Loopback**: 127.x.x.x adresleri, bu makinenin kendisine giderler.

## Baştan sona nasıl çalışır

```
bir şablon, bir dil ve değerleri             bu sunucunun sözleri ve bir tasarım
        |                                              |
        v                                              v
 write_template (page.cpp)                     code_letter, test_letter (letter.cpp)
        |  konu, metin, html                           |  write_code (page.cpp)
        +------------------> Letter <------------------+
                               |
                               v
                     write_letter (letter.cpp)
                       her adres, satır ve ad yeniden kontrol edilir (forms.cpp)
                               |  mailin baytları
                               v
                     Connection::send (smtp.cpp)
                       open_socket, may_connect'e sorar (guard.cpp)
                       TLS, giriş, gönderen, alıcı, metin
                               |
                               v
                            Outcome: nereye kadar geldi ve üç rakam
```

## Dosyalar

### `forms.hpp` ve `forms.cpp`: her metin için tek bir katı biçim

Bir müşterinin ya da oyuncunun yazdığı her şey, kaydedilirken ve bir mail kurulurken yeniden buradan geçer. Böylece veritabanına başka bir yoldan girmiş bir satır mail yazdırmaz.

#### Sabitler
`kMaxAddress` 254, `kMaxLocal` 64 (`@` işaretinden önceki kısım), `kMaxHost` 253, `kMaxLabel` 63 (host'un bir parçası). `kLocalSigns`, bir adreste harf ve rakam dışında olabilecek işaretlerdir: `._-+'=&~#$*/^{}`. Eski mail sunucularının başka bir host'a yol olarak okuduğu işaretler (`!`, `%`, `|`) dışarıdadır; `?` da öyle, çünkü `=?` mail uygulamasının çözdüğü bir kelimeyi başlatır. `kWordBytes` 42, bir başlık kelimesine metnin ne kadarının girdiğidir.

#### `letter`, `digit` (özel)
İşaret bir ASCII harfi ya da rakamı mı.

#### `next_letter(text, at)` (özel)
UTF-8'in bir harfini sayı olarak okur ve `at`'ı arkasına taşır. Metin geçerli UTF-8 olmalıdır.

#### `hidden(value)` (özel)
Kimsenin görmediği ama çevresindekini değiştiren harfler: kontrol karakterleri, metnin yönünü çeviren işaretler, genişliği olmayan boşluklar, satırın başka sonları ve Unicode etiketleri.

#### `end_of_flag(text, at)` (özel)
İngiltere, İskoçya ve Galler bayrakları, arkasında birkaç gizli harf olan siyah bir bayraktır. Bu fonksiyon böyle bir dizinin sonunu bulur, yoksa 0 verir. Böylece bayraklar kalır, diğer gizli harfler gider.

#### `clean(text, most_letters, lines)` (özel)
`clean_line` ve `clean_text`'in işi. İzin verilen her harf için dört bayttan uzun ya da UTF-8 olmayan bir metin hiçbir şey vermez. Satır sonu boşluk olur, `lines` true ise kalır. Gizli harfler dışarıda bırakılır. İki birleştirici kalır, aile emojileri ve Farsça kelimeler onlara muhtaçtır. Bayt değil harf sayılır.

#### `base64(data)` (özel)
OpenSSL ile base64.

#### `valid_host(host)`
Adıyla bir host: küçük harfler, rakamlar ve tireler, en az iki parça, sonuncusu bir harfle başlar. `127.1`, `0x7f.1` ve `1.2.3.4` adres yazmanın yollarıdır, bu yüzden geçmezler. Bir hesabın mail sunucusu, bir adresin host'u ve bir düğmenin linki için kullanılır.

#### `strict_address(address)`
Tek bir `@`, önünde en çok 64 işaret, başta, sonda ya da art arda nokta yok, arkasında bir `valid_host`. İçindeki hiçbir şey bir başlığı bitiremez ya da ikinci bir adres başlatamaz.

#### `clean_line(text, most_letters)`, `clean_text(text, most_letters)`
Temizlenmiş metin; çok uzunsa ya da UTF-8 değilse hiçbir şey. İlki tek satır yapar.

#### `clean_name(text, most_letters)`
Bir mailin gönderen için gösterdiği ad. `<`, `>`, `"`, `@` ya da ters eğik çizgi içeren bir ad, aynı görünen geniş ve küçük biçimleriyle de, hiçbir şey vermez. Yani adın durduğu yere kimse adres yazamaz. Yalnız boşluk ve birleştiricilerden oluşan bir ad boş olur. İki uçtaki boşluklar gider.

#### `header_words(line)`
Bir başlık için satır. Düz ASCII 200 işarete kadar olduğu gibi kalır. Diğer her şey, içinde `=?` olan bir metin de, 42'şer baytlık ve harflerin arasından kesilen base64 kelimelerine girer. İlki dışındaki her kelime yeni bir satırda bir boşlukla başlar, yani hâlâ tek başlıktır.

### `guard.hpp` ve `guard.cpp`: bir bağlantı nereye gidebilir

Mail sunucusunun adını müşteri yazar. Ad her yere gidebilir: barındıranın ağına ya da bu makineye geri, bir saniye sonra başka bir yere. Bu yüzden ad hiçbir şey söylemez. Bir soketin adresine açılırken bakılır.

#### `kSpecial` (özel)
Herkese açık internet olmayan yirmi IPv4 aralığı: özel ağlar, loopback, bulutların metadata servisleriyle link local, belge ve test aralıkları, multicast, ayrılmış olanlar ve Azure içindeki her makineye cevap veren 168.63.129.16.

#### `public_address(address)`
Adres bunların hiçbirinde değilse true. Sayı host sırasındadır.

#### `struct TestServer`
Uçtan uca testlerin mail sunucusu bu makinede durur. `host` adı, `address` bir loopback adresi, `port` portu, `authority` kendi sertifikasını imzalayan sertifikanın dosyasıdır.

#### `read_test_server(setting)`
`mail.test,127.0.0.1:4010,/path/ca.pem` gibi olan `ANSEKAI_MAIL_TEST` ayarını okur. Boş ayar test sunucusu yok demektir. Ad, kimsenin sahip olamadığı `.test` ile bitmeli, adres 127 ile başlamalıdır. Başka her şey fırlatır ve sunucunun açılışı başarısız olur.

#### `may_connect(address, host, test)`
Bu adrese bir soket açılabilir mi? Yalnız IPv4. Test sunucusunun adı için yalnız kendi adresi ve portu doğrudur, diğer her ad için yalnız herkese açık bir adres.

### `smtp.hpp` ve `smtp.cpp`: tek bir mail sunucusuyla konuşma

SMTP'yi libcurl konuşur. Diğer tarafı çalıştıran hiç cevap vermeyebilir, sonu olmayan bir cevap verebilir ya da dakikada bir harf yollayabilir. Alabileceği tek şey, sınırlı bir süre için kendi mailinin thread'idir.

#### Sabitler
`kTalk` sunucunun adından metnin son baytına kadar 30 sn, `kAnswer` metnin cevabı için 120 sn, `kGoodbye` 3 sn, `kConnectSeconds` 20, `kMaxHeard` bir maile verilen cevaplar için 64 KiB.

#### `class Watch`
Şu anda giden bütün maillerin soketlerini, en çok 256 tane (`kPlaces`), her birini süresiyle tutar. curl'ün saatine bakmadan beklediği yerler vardır, bu yüzden göndericinin bir thread'i bu listeye her saniye bakar.
- `add(socket, until)`: yer yoksa ya da sunucu duruyorsa false, o zaman soket açılmaz.
- `until(socket, until)`: ona başka bir süre verir.
- `close(socket)`: kilit altında kapatır, çünkü numarası hemen ardından başka bir soketin olabilir.
- `look(now)`: süresi biten soketleri kapatır. O andan sonra üzerlerindeki her okuma ve yazma başarısız olur.
- `end()`: hepsini ve sonra gelecek olanları bitirir. `ended()` bunun olup olmadığını söyler.

#### `struct MailServer`
`host`, `port`, `username`, `password` ve sunucunun ilk duyduğu, bu makinenin adı olan `hello`.

#### `enum class Stage`
Bir mail nereye kadar geldi: `Connect`, `Secure` (TLS), `Login`, `Sender`, `Recipient`, `Data`, `Text`, `Sent`.

#### `struct Outcome`
`stage` ve `code` (üç rakam, sunucu bir şey demediyse 0). `unsure`: metnin tamamını aldı ve hiç cevap vermedi. `no_login`: bu sunucunun konuştuğu bir giriş istemiyor. `wrong_name`: sertifikası başka bir sunucunun. `blocked`: ad, hiçbir mailin gitmediği bir adrese çıkıyor. `day_is_full`: hesabın bugünlük yeterince gönderdiğini 5.4.5 ile söyledi. `stopped`: bu sunucu durduğu için konuşmayı bitirdi. `took`: ne kadar sürdüğü.

#### `class Connection`
Art arda birkaç mail için tek bağlantı. Tek bir thread'e aittir. `Talk`, curl geri çağrılarının bildikleridir: yalnız düz sayılar, çünkü içlerinde hiçbir şey curl'ün içinden fırlatamaz.

#### `Connection::Connection(server, watch, test)`
curl'ü hazırlar. 465 portunda TLS bağlantıyla başlar, diğerlerinde sunucu onu sunmak zorundadır (`CURLUSESSL_ALL`). TLS 1.2 ya da yenisi, sertifika ve adı kontrol edilir, proxy yok, yalnız IPv4, yalnız `AUTH=PLAIN` ve `AUTH=LOGIN`. curl'ün almadığı bir seçenek fırlatır. Test sunucusu için bağlantı onun adresine gider ve sertifika makamına güvenilir.

#### `Connection::open_socket` (özel)
curl her soket için buraya sorar. Adrese `may_connect` ile bakar, bir mailin yalnız bir soket açmasına izin verir ve onu `Watch`'a verir. Önceki bağlantının duydukları unutulur.

#### `Connection::close_socket` (özel)
Bir soketi `Watch` üzerinden kapatır. Sunucu bu mail hakkında tek söz söylemeden bittiyse, önceki maillerin bağlantısıydı.

#### `Connection::start_tls` (özel)
TLS başlar. Ondan önce söylenen hiçbir şey artık sayılmaz, aradaki biri söylemiş olabilir.

#### `Connection::hear` (özel)
Sunucunun bir satırı. Baytları sayar ve süreye bakar, sonra bir cevabın son satırının sayısını okur. Durum adım adım ilerler: TLS'ten sonra `334` girişi sorduğu, ardından `235` girişin geçtiği anlamına gelir, sonraki her evet bir sonraki aşamadır. 400 ve üstündeki ilk sayı ret olarak saklanır.

#### `Connection::give` (özel)
curl'e mailin sonraki parçasını verir. Giriş yoksa durur: herkesten mail alan bir sunucu, bir müşterinin mail hesabı değildir. Son bayttan sonra cevabın süresi başlar ve o andan itibaren ne olursa olsun mail ulaşmış olabilir.

#### `Connection::~Connection`
curl vedalaşır. Bunun için 3 saniyesi vardır.

#### `Connection::send(from, to, message)`
Bir maili teslim eder. Birçok sunucu bir iki mailden sonra kapatır. Daha önce kullanılmış bir bağlantı bitti ve metnin tek baytı verilmediyse, yeni bir bağlantıda bir kez daha denenir. Metin verildi ama cevap gelmediyse bağlantı bitirilir, yoksa sonraki mail geç gelen cevabı kendisininki sanırdı.

#### `Connection::send_once(from, to, message)` (özel)
Tek deneme. Adresleri ve boyutu ayarlar, curl'ü çalıştırır ve sonucu bir `Outcome`'a çevirir. Önce curl'ün TLS hakkında dediği gelir. Girişten sonra konuşmanın aşaması sayılır.

### `letter.hpp` ve `letter.cpp`: bir mailin baytları

#### `struct Letter`
`from`, `sender_name`, `to`, `subject`, `text`, `html` (yalnız `page.cpp` yazar), `pictures` (`cid:` sonrasındaki ad ve PNG), `token` (harf ve rakamlar, her denemede aynı) ve `headers` (yalnız bu sunucunun).

#### Sabitler
`kLine` satır başına 76 base64 işareti, `kMaxSubject` 200, `kMaxText` 300000, `kMaxName` 60.

#### `body_of(text)`, `date_of(now)` (özel)
Satırlar halinde base64, böylece metindeki hiçbir şey maili bitiremez. Ve maillerin yazdığı biçimde tarih.

#### `write_letter(letter)`
Bütün mail. İki adresi, konuyu, metni, adı ve token'ı bir kez daha kontrol eder ve biri biçiminde değilse fırlatır. Message-ID, gönderenin alan adıyla token'dır: mail uygulaması iki denemeyi tek mail olarak gösterir. Başlıklar `Date`, `From`, `To`, `Subject`, `Message-ID`, `Auto-Submitted: auto-generated` ve `headers` içindekilerdir. HTML'i olan bir mailde iki sürüm vardır (`multipart/alternative`), resimli olan onları HTML'in yanında taşır (`multipart/related`).

#### `struct CodeWords`, `code_words(type, game, code, tr)`
Kodlu bir mailin konusu ve sözleri. Türler `reset`, `verify`, yeni adres için `change` ve hesabın ayrıldığı adres için `move`. Oyun kimin olursa olsun sözler bu sunucunundur, İngilizce ya da Türkçe: oyuncular onlara güvenmeyi öğrenir. Beş rolleri vardır:

| Rol | Ne söyler |
|---|---|
| `what` | Kodun ne için olduğunu |
| `code` | Kodu, dörder harflik iki grupta |
| `life` | Kodun 30 dakika geçerli olduğunu |
| `not_you` | Oyuncu bunu istemediyse ne yapacağını. Bir `move` maili, birinin hesaba girmiş olabileceğini söyler |
| `game` | Oyunun adını |

Oyunun adı konudadır, kod değildir: kilitli bir telefon konuyu gösterir. Sekiz harf olmayan bir kod fırlatır. Panel, biri maili tasarlarken aynı sözleri gösterir.

#### `code_letter(type, from, sender_name, to, game, code, tr, design, pictures)`
Kodlu mail. `code_words`'ün sözlerini `write_code` ile oyunun tasarımına koyar. `pictures`, id'lerine göre PNG'lerin baytlarıdır; mailin içinde her birinin adı `cid:` ve id'sidir.

#### `test_letter(from, sender_name, to, game, tr)`
Sahibe bir hesabın çalıştığını gösteren, yalnız metinden oluşan bir mail.

### `template.hpp` ve `template.cpp`: parçalar mail olur

Geliştirici bilinen parçaları düz metinlerle bir araya koyar. Parçalar satırlarda durur, en çok üçü yan yana, ve her birinin kendi görünümü vardır. Tasarım tektir, her metnin ise her dil için bir hali vardır. `template.cpp` bir şablonu okur ve tamamını kontrol eder. HTML yalnız `page.cpp` içinde yazılır. Kimsenin yazdığı bir metin asla HTML, stil ya da bir resmin adresi olmaz.

#### Tipler
- `ParameterKind`: `Text` (oyunun kodu yazdı), `Player` (bir oyuncu yazdı, ad gibi), `Link` (bir adresin son parçası, bir davetin id'si gibi).
- `Parameter`: `name`, `kind`, önizleme için `sample` ve en çok kaç harf olduğu, `most`.
- `Texts`: bir metnin, onu taşıyan her dildeki hali; `tr` ya da `pt-BR` gibi dil adıyla.
- `Part`: `Heading`, `Text`, `Button`, `Code`, `Image`, `Line` ve `Space` türlerinden bir `type`; `text`, düğmenin `url`'i ve bir resmin id'si olan `image` ile. `role` yalnız kodlu bir mailde vardır: bu sunucunun sözlerinden hangisinin burada durduğu. Diğer alanlar görünümüdür, aşağıya bakın.
- `Template`: `subject`, `languages`, `language` (onlardan biri; kimse başka bir dil istemezse mail onunla gider, bu sayfalar ona ilk dil der), `stops` ve `warns` (olmayan bir dilde ne olacağı), `background`, `card` (parçaların arkasındaki renk), `parameters` ve `rows`.
- `Written`: `subject`, `text`, `html`. `Footer`: `game`, `address`, `link`. `FootText`: mailin altındaki üç satır, tek dilde. `Picture`: `data`, `width`, `height`.
- `TooLarge`: sonsuz büyüyen bir mail için fırlatılır.

#### Bir parçada ne var
Yazılmayan bir alan bu tablodaki değeri alır. Panel de bir parçaya aynı değerlerle başlar.

| Tür | Sözler | Görünüm |
|---|---|---|
| `heading` | 150 harf | `ink` `#17151f`, `size` 26, `above` 0, `below` 12 |
| `text` | 5000 harf, satır sonları da olur | `ink` `#3d3a46`, `size` 16, `above` 0, `below` 16 |
| `button` | 60 harf ve bir `url` | `ink` `#ffffff`, `fill` `#5b4bff`, `size` 16, `corners` 24, `above` 8, `below` 20, `wide` false |
| `code` | 100 harf | `ink` `#17151f`, `fill` `#f6f3ee`, `size` 24, `corners` 14, `above` 8, `below` 16, `wide` false |
| `image` | Ne gösterdiği, 150 harf ya da hiç, ve `image` | `corners` 14, `width` 100, `above` 0, `below` 18 |
| `line` | Yok | `fill` `#e4dfd6`, `height` 1, `above` 8, `below` 22 |
| `space` | Yok | `height` 24 |

`ink` harflerin rengi, `fill` kutunun ya da çizginin rengidir. Sayılar noktadır: `size` 11 ile 44, `corners` 0 ile 40, `above` ve `below` 0 ile 80 arası; `height` bir çizgide 1 ile 12, bir boşlukta 4 ile 120 arası. `width`, resmin yerinin yüzde 10'u ile 100'ü arasıdır. `wide`, bir düğmeye ya da kod kutusuna yerinin tamamını verir. Çizgi ve boşluk dışında hepsinin `align`'ı da vardır: `left`, `center` ya da `right`.

#### Sabitler
| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxSubject`, `kMaxHeading`, `kMaxAlt` | 150 | Konunun, başlığın, resim açıklamasının harfleri |
| `kMaxText` | 5000 | Bir metin parçasının harfleri |
| `kMaxLabel`, `kMaxCode`, `kMaxUrl` | 60, 100, 500 | Bir düğme, bir kod parçası, bir adres |
| `kMaxParts`, `kMaxBeside` | 30, 3 | Bir şablonun parçaları, bir satırın parçaları |
| `kMaxLanguages`, `kMaxParameters` | 20, 20 | Bir şablonda |
| `kMaxImages`, `kMaxPictures` | 3, 10 | Bir şablonun resimleri ve durdukları yerler |
| `kMaxValue`, `kMaxValues` | 2000 harf, 16000 bayt | Bir değer, bir mailin hepsi |
| `kMaxTexts`, `kMaxAllTexts` | 64000, 160000 bayt | Bir şablonun tek dildeki ve bütün dillerdeki metinleri |
| `kCardRows` | 6 | Panel listesindeki küçük resmin satırları |
| `kReadable` | 2.5 | Kodlu bir mailde bir sözün en az karşıtlığı |

#### `struct Number`, `struct Kind`, `kinds()`, `kind_of(type)` (özel)
Yukarıdaki tablonun kod hali: her tür için kaç harf olabileceği, metnin gerekli olup olmadığı, hangi görünümleri aldığı, onların sınırları ve yeni bir parçanın değerleri.

#### `valid_name` (özel)
Bir parametre küçük harf, rakam ve `_` ile adlandırılır, en çok 40, harfle başlar.

#### `only_texts(object, names)`, `has_only(object, names)`, `text_of(object, name)` (özel)
Yalnız bu alanları olan bir nesne; ilki içlerinde yalnız metin alır. Bilinmeyen bir alan dışarıda bırakılmaz, reddedilir: onu gönderen bir işe yaradığını sanır.

#### `valid_url(url, parameters)` (özel)
Bir düğmenin gidebileceği yer: `https://`, adıyla bir host, port ve kullanıcı yok, sonra yalnız adreslerde olan işaretler. Parametre yalnız host'un arkasında durabilir ve yalnız `Link` türündeyse.

#### `struct Refused`, `blank`, `color_of`, `texts_of` (özel)
`Refused` yanlış olanın kelimesini tutar; şablonun derinliklerinden fırlatılır ve `read_template` içinde yakalanır. `texts_of` bir metni her dilde temizler ve yalnız şablondaki dilleri alır. Boş bir metin saklanmaz: mailde orada ilk dilin metni durur.

#### `part_of`, `read_rows`, `read_parameters`, `read_content` (özel)
Bir parça, bütün satırlar, parametreler ve tamamı. Konu ve bir parçanın metni ilk dilde olmak zorundadır, diğer dillerde eksik olabilir.

#### `from_first(old)` (özel)
1.21.0'ın kaydettiği bir şablon: tek dil, düğmeler için tek renk ve bir parça listesi. Tek dilli ve her satırında bir parça olan bir şablona dönüşür. Böyle sürümler veritabanında olduğu gibi kalır, bir mail onlardan biriyle bekliyor olabilir.

#### `read_template(content, wrong)`
Bir şablonun JSON'unu iki biçimde de okur ve tamamını kontrol eder. `wrong`, ilk yanlış şeyin kelimesini alır: `invalid_template`, `invalid_subject`, `invalid_color`, `invalid_language`, `too_many_languages`, `too_many_parameters`, `invalid_parameter`, `no_parts`, `too_many_parts`, `invalid_part`, `invalid_text`, `invalid_url`, `invalid_image`, `mail_too_large`, `too_many_images`.

#### `read_code_design(content, wrong)`
Kodlu bir mailin tasarımını okur. Yalnız `background`, `card` ve `rows` vardır: konu, dil ve parametre yoktur. Bu sunucunun her sözü tam bir kez durur (`words_missing`) ve `role` ile anılır: kod bir kod kutusunda, diğerleri bir metinde ya da başlıkta. Bir parça geliştiricinin sözünü getiremez, bir resim de getiremez. Arkasındaki renkle karşıtlığı 2.5'in altında olan bir söz reddedilir (`hard_to_read`). Sözlerin arasında resimler, çizgiler ve boşluklar durabilir.

#### `code_design(accent, logo, width)`
Kimse değiştirmeden önce kodlu bir mailin görünümü: varsa logo, sonra `what`, renkli kutusunda kod, `life`, `not_you` ve `game`. Başka bir renk yoksa `#5b4bff`.

#### `template_json(content)`, `template_card(content)`, `images_of(content)`, `samples(content)`
Kaydedildiği haliyle, yalnız bilinen alanlarla şablon; kodlu bir mailin tasarımı sözlerle ilgili hiçbir şey olmadan. Panelin küçük resimleri için, yalnız ilk dilde ilk altı satır. Resimlerinin id'leri, her biri bir kez. Değerlerin yerine örnekler.

#### `pick_language(content, asked)`
Bir mailin gittiği dil. Büyük ve küçük harfler aynıdır, `_` ile `-` de.
1. Bir şey istenmediyse: şablonun ilk dili.
2. Dilin kendisi.
3. Ait olduğu dil: `tr-TR` için `tr`.
4. Aynı dile ait bir başkası: `pt` ya da `pt-PT` için `pt-BR`.
5. İlk dil, ya da şablonda `stops` varsa hiçbir şey.

#### `read_values(content, given, wrong, name)`
Bir mailin temizlenmiş değerleri. Her parametre orada olmalı (`missing_param`), uzunluğuna ve hep birlikte `kMaxValues`'a sığmalıdır (`bad_param`). Yalnız bir `Text` satır sonu taşıyabilir. Bilinmeyen bir değer dışarıda bırakılır. Klasöründen dışarı çıkacak ya da çok uzayan bir link `bad_param` olur.

### `page.cpp`: bir mailin HTML'i ve metni

`template.hpp` içindeki, yazma işini yapan fonksiyonlar. Sayfa, mail uygulamalarının anladığı tablolardan yapılır, en çok 560 nokta geniştir ve içindeki hiçbir şey bir yerden yüklenmez.

#### Sabitler
| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxMail`, `kMaxLines` | 95000 bayt, 400 | Bir mailin HTML'i. Gmail biraz sonrasını gizler, oyuncunun tercihleri ise en sondadır |
| `kMaxSubjectLetters` | 200 | Daha uzun bir konu kesilir |
| `kInside`, `kBetween` | 496, 14 nokta | Mailin iki kenarı arası, yan yana iki parçanın arası (`template.hpp`) |

#### `place_of(beside)`
Bir parçanın kaç noktası olduğu: tek başına 496, iki parça yan yanaysa 241, üç parça yan yanaysa 156. Panel aynı sayılarla çizer.

#### `struct FootWords`, `kFoot`, `base_of`, `foot_words`, `why_of` (özel)
Mailin altındaki üç satır, on beş dilde: İngilizce, Türkçe, Almanca, İspanyolca, Fransızca, İtalyanca, Portekizce, Felemenkçe, Lehçe, Rusça, Ukraynaca, Japonca, Korece, Çince ve Arapça. `pt-BR`, `pt`'nin sözlerini alır. Burada sözü olmayan bir dil İngilizceleri alır.

#### `right_to_left(language)` (özel)
Arapça, İbranice, Farsça ve Urduca sağdan başlar. `left` bir satırın başladığı yerdir, yani bu dillerde sağ taraftır.

#### `without_gaps(text)`, `first_letters(text, most)` (özel)
Art arda en çok bir boş satır. Bir metnin ilk harfleri, harflerin arasından kesilmiş.

#### `frame(content, language, rows, below)`, `words_of(texts, language, first)` (özel)
Satırların etrafındaki sayfa, renkleri ve diliyle. Ve bir metnin istenen dildeki hali, yoksa ilk dildeki hali.

#### `struct Writer` (özel)
Satırları bir araya getirir, bir kez HTML, bir kez metin olarak. `cell` tek parçadır: her tür için bir `case`, hücresinde duranı, hücrenin görünümünü ve metnin satırlarını verir. `cell_html` etrafındaki boşluğu ve tarafını koyar, uzun bir kelime içinde kırılır. `write` satırlarda gezer, yan yana duran parçalar kendi tablolarını alır. Sonda değil, mail büyürken `TooLarge` ile durur.

#### `html_text(text)`
`&`, `<`, `>`, `"` ve `'` için varlıklar, satır sonu için `<br>`. Herkesin her metni buradan geçer, tercih sayfasında da.

#### `foot_texts(game)`
Mailin altındaki satırlar, kendi sözü olan her dilde, oyunun adıyla. Panel onları editörde mailin altında gösterir.

#### `write_template(content, language, values, pictures, footer)`
Maili dillerinden birinde yazar. O dilde sözü olmayan bir metin ilk dilde durur, yani bir mailde asla boşluk kalmaz. Resimlerin adresleri çağırandan gelir: `cid:` ve id. Parçaların altında, geliştiricinin değiştiremediği yerde, mailin neden geldiği, gönderenin adresi ve iki link durur: bu tipte mail istemiyorum, bu adresten mail istemiyorum. Renkleri arka plana uyar, hep okunurlar. Çok büyük ya da çok satırlı olan `TooLarge` fırlatır.

#### `write_code(design, words, subject, language, pictures)`
`code_words`'ün sözlerini bir tasarıma koyar ve yazar. Bir resim, onu göremeyene oyunun adını söyler. Böyle bir mailin altında hiçbir şey durmaz, kimse onu kapatmaz: her birini bir oyuncu istemiştir.

### `filling.hpp` ve `filling.cpp`: bir metindeki değerler ve renkler

Bir şablonu okumanın ve bir maili yazmanın ikisine de gereken şeyler.

#### Sabitler
Değerleriyle bir parça için `kMaxFilled` 60000 bayt, bir adres için `kMaxFilledUrl` 4000. `kPhoneDigits` 6: buradan sonra bir oyuncunun rakamlarına da işaret konur.

#### `each_piece(text, parameters, plain, named)`
`Selam {player}` gibi, süslü parantez içinde adlar olan bir metinde gezer. Parametre olmayan bir ad herhangi bir metin gibidir. Bir değer asla adlar için yeniden okunmaz.

#### `percent(text)` (özel)
Bir değeri adres için yazar; harf, rakam ve `-._~` dışındaki her şey `%XX` olur.

#### `without_links(text)` (özel)
`.`, `:`, `/` ve `@` arkasına, altı ya da daha çok rakam varsa rakamların da arkasına kimsenin görmediği bir işaret koyar. Böylece adrese ya da telefon numarasına benzeyen bir ad, mail uygulamasında tıklanacak bir şey olmaz.

#### `filled(text, parameters, values)`, `filled_url(url, parameters, values)`
Değerleri içine yazılmış bir metin ya da adres. İkisi de sonda değil, büyürken `TooLarge` fırlatır.

#### `steps_out(url)`
Adreste `.` ya da `..` adımı var mı. Tarayıcı onu izleyip başka bir sayfaya giderdi.

#### `is_color(color)`
`#` ve altı küçük onaltılık rakam; bir stilin alabileceği başka hiçbir şey değil.

#### `light_of(color)` (özel), `contrast(one, other)`, `letters_on(color)`
Bir rengin ne kadar ışık verdiği. Bir rengin başka birinin üzerinde ne kadar iyi okunduğu; 1 hiç, 21 beyaz üzerinde siyahtır. Rengin üzerinde hangisinin karşıtlığı fazlaysa, koyu ya da beyaz harfler.

### `picture.cpp`: temiz bir PNG

#### `sum_of`, `number_at` (özel)
Bir PNG'nin her parçasının arkasındaki CRC-32 ve dört baytlık bir sayı.

#### `clean_png(data)`
Bir PNG'yi parçalarına ayırır ve `IHDR`, `PLTE`, `tRNS`, `IDAT` ve `IEND`'i tutar. Metinler, profiller ve sondan sonraki her şey gider. Her toplam kontrol edilir. Tam olmayan ya da bir kenarı 1200 noktadan (`kMaxPictureSide`) büyük bir resim hiçbir şey vermez.

## Dikkat edilecekler

- **İki kez temizle.** Bir metin kaydedilirken ve gönderilirken yeniden temizlenir. İlki var diye ikincisini kaldırmayın.
- **HTML'in yanındaki metin `write_letter` içinde temizlenmez.** Temizlemek `without_links` işaretlerini çıkarırdı. `write_template` onu temiz parçalardan yaptı.
- **`Connection` geri çağrılarında hiçbir şey fırlatamaz.** curl'ün içinde çalışırlar.
- **`unsure`, `failed` değildir.** Mail ulaşmış olabilir. Yeniden gidip gitmeyeceğine yalnız gönderici karar verir.
- **`ANSEKAI_MAIL_TEST` testler içindir.** `.test` altındaki tek bir ad için bu makinenin tam olarak bir adresini açar.
- **Tercihler mailin son şeyi olarak kalır.** Boyut ve satır sınırları, mail uygulaması onları gizlemesin diye vardır.
- **Şablonlar veritabanında iki biçimde durur.** `read_template` ikisini de alır, `template_json` yalnız satırlı ve dilli olanı yazar. Böyle sürümler durdukça `from_first`'ü kaldırmayın.
- **Kodlu bir mailin sözleri hiçbir tasarımda yoktur.** Bir tasarım onları rolleriyle anar, `code_letter` mail giderken yerlerine koyar.
- **Maili panel de çizer.** `mail-view.tsx`, `page.cpp` ile aynı sayıları taşır. Burayı değiştiren orayı da değiştirir.

## Nasıl değiştirilir

**Şablona yeni bir parça.** Onu `Part::Type`'a, harfleri, görünümleri ve ilk değerleriyle `kinds()`'a bir satır olarak, HTML ve metin için `page.cpp` içindeki `Writer::cell`'e bir `case` olarak ekleyin. Her metin `html_text`'ten geçer. `game_mail_test.cpp`'ye ve panelin editörüne de ekleyin (`mail/templates.ts`, `mail/mail-view.tsx`).

**Bir parçaya yeni bir görünüm.** Alanı `Part`'a, sınırlarını `kinds()`'a ekleyin, `template_json` içinde yazın ve `Writer::cell` içinde kullanın. Bir renk `color_of`'tan geçer, bir sayı sınırlarıyla bir `Number`'dır.

**Mailin altındaki satırlar için yeni bir dil.** `kFoot`'a bir satır, sağdan başlıyorsa adını `right_to_left`'e ekleyin.

**Kodlu yeni bir mail.** Sözlerini iki dilde `code_words`'e ekleyin, sonra [bölüm 2](part-2.md#nasıl-değiştirilir) ile devam edin.

**Bir adreste yeni bir işaret.** `kLocalSigns`'ı ve unit testin iki listesini değiştirin. Önce başlıkları, SMTP komutlarını ve eski mail sunucularını düşünün.

**Başka bir sınır.** Sabitler her dosyanın başındadır. `kMaxMail`'i yalnız mail uygulamaları bugünkünden fazlasını gösterdiğinde büyütün.
