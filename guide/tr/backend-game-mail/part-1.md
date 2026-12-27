# backend-game-mail, bölüm 1: biçimler, koruma, mail sunucusuyla konuşma, mektuplar ve şablonlar

## Bu bölüm nedir

Ansekai, oyunlar için bir backend'dir. Bir geliştirici oyununa kendi mail hesaplarını bağlar ve oyun oyuncularına bunlarla yazar. Bu bölüm veritabanı gerektirmeyen dosyaları anlatır. Beş soruya cevap verirler:

1. **Biçimler** (`forms.hpp`, `forms.cpp`): bu metin bir mailde olabilir mi, hangi biçimde?
2. **Koruma** (`guard.hpp`, `guard.cpp`): bu sunucu şu adrese bağlantı açabilir mi?
3. **SMTP** (`smtp.hpp`, `smtp.cpp`): bir mail bir mail sunucusuna nasıl ulaşır ve nereye kadar geldi?
4. **Mektup** (`letter.hpp`, `letter.cpp`): bütün bir mailin baytları nelerdir?
5. **Şablon** (`template.hpp`, `template.cpp`): bir parça listesi nasıl HTML ve metin olur?

Hesaplar, saklanan şablonlar, kuyruk, tercih sayfası ve route'lar [bölüm 2](part-2.md) içindedir.

Bilinmesi gereken kelimeler:
- **SMTP**: mail sunucularının protokolü; tek satırlık komutlar ve üç rakamlı cevaplar. 2xx evet, 4xx şimdi değil, 5xx hayır demektir.
- **TLS**: bir bağlantının etrafındaki şifreleme. **STARTTLS** onu zaten açık olan bir bağlantıda başlatır.
- **Başlık (header)**: mailin tepesindeki `Subject: Merhaba` gibi bir satır. Değerin içindeki bir satır sonu yeni bir başlık başlatırdı.
- **MIME**: bir mailin birkaç sürümü ve resimleri nasıl taşıdığı.
- **Loopback**: 127.x.x.x adresleri, bu makinenin kendisine giderler.

## Baştan sona nasıl çalışır

```
bir şablon ve değerleri                      bu sunucunun sözleri
        |                                              |
        v                                              v
 write_template (template.cpp)                 code_letter, test_letter (letter.cpp)
        |  konu, metin, html                           |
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
`from`, `sender_name`, `to`, `subject`, `text`, `html` (yalnız `template.cpp` yazar), `pictures` (`cid:` sonrasındaki ad ve PNG), `token` (harf ve rakamlar, her denemede aynı) ve `headers` (yalnız bu sunucunun).

#### Sabitler
`kLine` satır başına 76 base64 işareti, `kMaxSubject` 200, `kMaxText` 300000, `kMaxName` 60.

#### `body_of(text)`, `date_of(now)` (özel)
Satırlar halinde base64, böylece metindeki hiçbir şey maili bitiremez. Ve maillerin yazdığı biçimde tarih.

#### `write_letter(letter)`
Bütün mail. İki adresi, konuyu, metni, adı ve token'ı bir kez daha kontrol eder ve biri biçiminde değilse fırlatır. Message-ID, gönderenin alan adıyla token'dır: mail uygulaması iki denemeyi tek mail olarak gösterir. Başlıklar `Date`, `From`, `To`, `Subject`, `Message-ID`, `Auto-Submitted: auto-generated` ve `headers` içindekilerdir. HTML'i olan bir mailde iki sürüm vardır (`multipart/alternative`), resimli olan onları HTML'in yanında taşır (`multipart/related`).

#### `code_letter(type, from, sender_name, to, game, code, tr, accent, logo)`
Kodlu mail. Türler `reset`, `verify`, yeni adres için `change` ve hesabın ayrıldığı adres için `move`. Sözler bu sunucunundur, İngilizce ya da Türkçe; oyun yalnız bir renk ve bir logo seçer. Oyunun adı konudadır, kod değildir: kilitli bir telefon konuyu gösterir. Mail kodun 30 dakika geçerli olduğunu söyler. Bir `move` maili, birinin hesaba girmiş olabileceğini söyler.

#### `test_letter(from, sender_name, to, game, tr)`
Sahibe bir hesabın çalıştığını gösteren, yalnız metinden oluşan bir mail.

### `template.hpp` ve `template.cpp`: parçalar mail olur

Geliştirici bilinen parçaları düz metinlerle bir araya koyar. HTML yalnız bu dosyada yazılır. Kimsenin yazdığı bir metin asla HTML, stil ya da bir resmin adresi olmaz.

#### Tipler
- `ParameterKind`: `Text` (oyunun kodu yazdı), `Player` (bir oyuncu yazdı, ad gibi), `Link` (bir adresin son parçası, bir davetin id'si gibi).
- `Parameter`: `name`, `kind`, önizleme için `sample` ve en çok kaç harf olduğu, `most`.
- `Part`: `Heading`, `Text`, `Button`, `Code`, `Image`, `Line` ve `Space` türlerinden bir `type`; `text`, düğmenin `url`'i ve bir resmin id'si olan `image` ile.
- `Template`: `subject`, renk olarak `accent` ve `background`, sunucunun altına yazdıklarının dili için `tr`, `parameters` ve `parts`.
- `Written`: `subject`, `text`, `html`. `Footer`: `game`, `address`, `link`. `Picture`: `data`, `width`, `height`.
- `TooLarge`: sonsuz büyüyen bir mail için fırlatılır.

#### Sabitler
| Ad | Değer | Anlamı |
|---|---|---|
| `kMaxSubject`, `kMaxHeading`, `kMaxAlt` | 150 | Konunun, başlığın, resim açıklamasının harfleri |
| `kMaxText` | 5000 | Bir metin parçasının harfleri |
| `kMaxLabel`, `kMaxCode`, `kMaxUrl` | 60, 100, 500 | Bir düğme, bir kod parçası, bir adres |
| `kMaxParts`, `kMaxParameters`, `kMaxImages` | 30, 20, 3 | Bir şablonda |
| `kMaxValue`, `kMaxValues` | 2000 harf, 16000 bayt | Bir değer, bir mailin hepsi |
| `kMaxTexts`, `kMaxFilled` | 64000, 60000 bayt | Bir şablonun bütün metinleri, değerleriyle bir parça |
| `kMaxMail`, `kMaxLines` | 95000 bayt, 400 | Bir mailin HTML'i. Gmail biraz sonrasını gizler, oyuncunun tercihleri ise en sondadır |
| `kMaxSubjectLetters` | 200 | Daha uzun bir konu kesilir |
| `kPhoneDigits` | 6 | Buradan sonra bir oyuncunun rakamlarına da işaret konur |
| `kMaxPictureSide` | 1200 | Nokta |

#### `valid_name`, `valid_color` (özel)
Bir parametre küçük harf, rakam ve `_` ile adlandırılır, en çok 40, harfle başlar. Renk, `#` ve altı küçük onaltılık rakamdır.

#### `only_texts(object, names)`, `text_of(object, name)` (özel)
Yalnız bu alanları ve içlerinde yalnız metin olan bir nesne. Bilinmeyen bir alan dışarıda bırakılmaz, reddedilir: onu gönderen bir işe yaradığını sanır.

#### `each_piece(text, parameters, plain, named)` (özel)
`Selam {player}` gibi, süslü parantez içinde adlar olan bir metinde gezer. Parametre olmayan bir ad herhangi bir metin gibidir. Bir değer asla adlar için yeniden okunmaz.

#### `valid_url(url, parameters)` (özel)
Bir düğmenin gidebileceği yer: `https://`, adıyla bir host, port ve kullanıcı yok, sonra yalnız adreslerde olan işaretler. Parametre yalnız host'un arkasında durabilir ve yalnız `Link` türündeyse.

#### `percent(text)` (özel)
Bir değeri adres için yazar; harf, rakam ve `-._~` dışındaki her şey `%XX` olur.

#### `without_links(text)` (özel)
`.`, `:`, `/` ve `@` arkasına, altı ya da daha çok rakam varsa rakamların da arkasına kimsenin görmediği bir işaret koyar. Böylece adrese ya da telefon numarasına benzeyen bir ad, mail uygulamasında tıklanacak bir şey olmaz.

#### `filled`, `filled_url` (özel)
Değerleri içine yazılmış bir metin ya da adres. İkisi de sonda değil, büyürken `TooLarge` fırlatır.

#### `letters_on(color)` (özel)
Rengin üzerinde hangisinin karşıtlığı fazlaysa, koyu ya da beyaz harfler.

#### `without_gaps(text)`, `first_letters(text, most)` (özel)
Art arda en çok bir boş satır. Bir metnin ilk harfleri, harflerin arasından kesilmiş.

#### `steps_out(url)` (özel)
Adreste `.` ya da `..` adımı var mı. Tarayıcı onu izleyip başka bir sayfaya giderdi.

#### `frame`, `row`, `code_row` (özel)
Mail uygulamalarının anladığı tablolarla sayfa, onun bir satırı ve kodun kutusu. Uzun kelimeler içinde kırılır.

#### `sum_of`, `number_at` (özel)
Bir PNG'nin her parçasının arkasındaki CRC-32 ve dört baytlık bir sayı.

#### `html_text(text)`
`&`, `<`, `>`, `"` ve `'` için varlıklar, satır sonu için `<br>`. Herkesin her metni buradan geçer, tercih sayfasında da.

#### `read_template(content, wrong)`
Bir şablonun JSON'unu okur ve tamamını kontrol eder. `wrong`, ilk yanlış şeyin kelimesini alır: `invalid_template`, `invalid_subject`, `invalid_color`, `invalid_language`, `too_many_parameters`, `invalid_parameter`, `no_parts`, `too_many_parts`, `invalid_part`, `invalid_text`, `invalid_url`, `invalid_image`, `mail_too_large`, `too_many_images`.

#### `template_json(content)`, `images_of(content)`, `samples(content)`
Kaydedildiği haliyle, yalnız bilinen alanlarla şablon. Resimlerinin id'leri, her biri bir kez. Değerlerin yerine örnekler.

#### `read_values(content, given, wrong, name)`
Bir mailin temizlenmiş değerleri. Her parametre orada olmalı (`missing_param`), uzunluğuna ve hep birlikte `kMaxValues`'a sığmalıdır (`bad_param`). Yalnız bir `Text` satır sonu taşıyabilir. Bilinmeyen bir değer dışarıda bırakılır. Klasöründen dışarı çıkacak bir link `bad_param` olur.

#### `write_template(content, values, pictures, footer)`
Maili yazar. Her parça HTML'in bir satırını ve metnin satırlarını verir. Resimlerin adresleri çağırandan gelir: mailin içinde `cid:`, önizlemede `data:`. Parçaların altında, geliştiricinin değiştiremediği yerde, mailin neden geldiği, gönderenin adresi ve iki link durur: bu tipte mail istemiyorum, bu adresten mail istemiyorum. Renkleri arka plana uyar, hep okunurlar. Çok büyük ya da çok satırlı olan `TooLarge` fırlatır.

#### `write_code(subject, what, code, notes, game, accent, logo)`
Oyunun görünümünde kodlu mail. Sözleri `code_letter` verir.

#### `clean_png(data)`
Bir PNG'yi parçalarına ayırır ve `IHDR`, `PLTE`, `tRNS`, `IDAT` ve `IEND`'i tutar. Metinler, profiller ve sondan sonraki her şey gider. Her toplam kontrol edilir. Tam olmayan ya da bir kenarı 1200 noktadan büyük bir resim hiçbir şey vermez.

## Dikkat edilecekler

- **İki kez temizle.** Bir metin kaydedilirken ve gönderilirken yeniden temizlenir. İlki var diye ikincisini kaldırmayın.
- **HTML'in yanındaki metin `write_letter` içinde temizlenmez.** Temizlemek `without_links` işaretlerini çıkarırdı. `write_template` onu temiz parçalardan yaptı.
- **`Connection` geri çağrılarında hiçbir şey fırlatamaz.** curl'ün içinde çalışırlar.
- **`unsure`, `failed` değildir.** Mail ulaşmış olabilir. Yeniden gidip gitmeyeceğine yalnız gönderici karar verir.
- **`ANSEKAI_MAIL_TEST` testler içindir.** `.test` altındaki tek bir ad için bu makinenin tam olarak bir adresini açar.
- **Tercihler mailin son şeyi olarak kalır.** Boyut ve satır sınırları, mail uygulaması onları gizlemesin diye vardır.

## Nasıl değiştirilir

**Şablona yeni bir parça.** `Part::Type` ve `kTypes`'a, uzunluğunu `read_template`'e, HTML ve metin için bir case'i `write_template`'e ekleyin. Her metin `html_text`'ten geçer. `game_mail_test.cpp`'ye ve panelin tasarımcısına da ekleyin.

**Kodlu yeni bir mail.** Sözlerini iki dilde `code_letter`'a ekleyin, sonra [bölüm 2](part-2.md#nasıl-değiştirilir) ile devam edin.

**Bir adreste yeni bir işaret.** `kLocalSigns`'ı ve unit testin iki listesini değiştirin. Önce başlıkları, SMTP komutlarını ve eski mail sunucularını düşünün.

**Başka bir sınır.** Sabitler her dosyanın başındadır. `kMaxMail`'i yalnız mail uygulamaları bugünkünden fazlasını gösterdiğinde büyütün.
