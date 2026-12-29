# frontend-dashboard-game-mail, bölüm 1: e-posta listesi ve bir e-postanın yapısı

## Bu bölüm nedir

Ansekai, web paneli olan bir oyun backend'idir. Bu bölüm bir oyunun Mail sayfasının ilk ekranını (`/dashboard/games/<gameId>/mail`) ve iki ekranın ortak dosyalarını anlatır. Dosyalar `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail` içindedir.

Ekranda en fazla üç grup vardır:

1. **Bir not**, yalnızca hiçbir e-posta gidemiyorsa: oyunun adresi yoktur, biri durmuştur, kodları gönderen bir adres yoktur ya da ana adres denenmemiştir. Not, oyunun ayarlarına götürür.
2. **Your templates**: oyunun kodunun gönderebileceği e-postalar, küçük resimler halinde, her birinin bir adı vardır. Arkalarındaki düzenleyici [bölüm 2'dedir](part-2.md).
3. **Mails with codes**: unutulan parola, e-postayı kanıtlama ve yeni e-posta için giden e-postalar. Oyuncu kod istediğinde kendiliğinden giderler. Metinleri sunucunundur, görünümleri aynı düzenleyicide tasarlanır.

E-postalar oyunun sahibinin bir hesabından ya da oyunun Ansekai'den aldığı bir adresten çıkar. İkisi de ayarların Mail sekmesindedir, [ayarların 2. bölümüne](../frontend-dashboard-game-settings/part-2.md) bakın.

## Baştan sona nasıl çalışır

```
/dashboard/games/G/mail                    (page.tsx, sunucu bileşeni)
   getGame(G)  -> bulunamadı mı? redirect /dashboard
   '-- MailTemplates  (istemci)
         GET  /api/game/mail/templates?id=G  -> { reach, templates, codes, feet, fonts }
         GET  /api/game/mail?id=G            -> { accounts, most, testTo, ready }, not için
         MailNote       -> /dashboard/games/G/settings?tab=mail bağlantısı
         bir kart       -> SmallMail, bağlantısı /mail/<şablonun id'si> ya da /mail/<kodun türü>
         resimleri      -> GET /api/game/mail/image?id=G&image=I
         New template   -> /mail/new bağlantısı
         Delete         -> POST /api/game/mail/template/delete -> listenin son hali
```

Boş bir sayfadan yerine ulaşan bir e-postaya:

1. Not, bağlı adres olmadığını söyler ve ayarlara götürür. Oyunun sahibi orada Ansekai'den bir adres alır ya da bir e-posta hesabı bağlayıp bir deneme gönderir.
2. "New template", üç başlangıç arasından seçim yaptırarak düzenleyiciyi açar. Şablon, daha hiçbir adres bağlanmadan da yapılabilir.
3. Kod onu adıyla gönderir: `ansekai.mail.send(player, { template = "gift-code", language = "tr", params = { player = "Mia", code = "ABCD-1234" } })`. Kumi'de bu, Send mail düğümüdür.
4. Kod taşıyan e-postalar için hiç kod yazmak gerekmez, onları oyuncular ister.

## Dosyalar

### `page.tsx`: Mail'in sunucu sayfası

#### `metadata`
Başlık "Mail · Ansekai".

#### `Mail({ params })` (özel async sunucu bileşeni)
`gameId` için `params`'ı bekler ve `getGame` çağırır. Oyun yoksa `/dashboard`'a yönlendirir. Sonra başlığı, `Mails <oyunun adı> sends to its players.` alt başlığını ve `MailTemplates`'i çizer. Mail'in ayar çarkı yoktur, çünkü hiçbir oyun istemcisi onu modül olarak çağırmaz.

#### `MailPage({ params })` (varsayılan export)
`Mail`'i `<Suspense fallback={null}>` içine sarar.

### `mail-templates.tsx`: şablonlar ve kod taşıyan e-postalar

Bir istemci bileşenidir. Notu, kartları ve bir şablon silinmeden önceki soruyu içerir.

#### `type Page` (özel)
Oyunun `accounts` alanı eklenmiş bir `TemplatesPage`.

#### `MailTemplates({ gameId })`
Durum: `page` (yüklenene kadar null), `missing` (yüklenmedi), `removing` (sorudaki şablon), `pending`, `error`.

- Yükleme effect'i: şablonları ve hesapları aynı anda ister. Biri reddedilirse ya da cevap daha eski bir sunucudan gelmişse (`isOfToday`) `missing` ayarlanır ve bir metin bunu söyler. Sayfa gittikten sonra gelen cevap kullanılmaz (`here`).
- `remove(template)`: `/api/game/mail/template/delete`'e POST eder, cevap listenin son halidir. Hatalar `templateErrors`'tan geçer.

Çizdiği:

- Yüklenirken boş bir kutu, sonra en üstte `MailNote`.
- "Your templates": bu e-postaların yalnızca e-postasını kanıtlamış oyunculara gittiğini, henüz kanıtlamamış olan varsa bunların kaç kişi olduğunu da söyleyen bir satır (`reach.players` içinden `reach.verified`). Oyun Ansekai'den alınan bir adresten gönderiyorsa yalnızca Ansekai'den gelen bir kodla kanıtlanan e-posta sayılır. Sonra her şablon için bir kart: ilk dilinde küçük bir resim, adı, örnek değerleriyle konusu, dillerinin en fazla üçü ve kalanların sayısı, ve kaç oyuncunun onu kapattığı. Köşedeki düğme önce sorar, sonra siler. Son kart "New template"tir.
- "Mails with codes": bunların henüz kimsenin kanıtlamadığı bir e-postaya da gittiğini söyleyen bir satır ve üç türün her biri için, İngilizce metinleri ve iki diliyle bir kart.

Bu sunucunun okuyamadığı bir şablonda resmin yerinde bir metin durur. Bu, onu daha yeni bir sunucu kaydettiyse olur.

#### `MailNote({ accounts, settings })` (özel)
Şu anda neden hiçbir e-postanın gitmediği. Aşağıdakilerin ilk doğru olanını gösterir, hiçbiri doğru değilse hiçbir şey göstermez:

| Doğru olan | Söylediği | Bağlantısı |
|---|---|---|
| oyunun adresi yok | "No address is connected yet" | "Get an address" |
| sahibin denenmiş bir hesabı bir hatadan sonra dinleniyor | `<adres> stopped`, nerede durduğu (`stageText`) ve kaç e-postanın beklediği | "Open the settings" |
| hiçbir adres ana adres değil | "No address sends the codes yet". Solo gibi günlük maili olmayan bir planda, yalnızca Ansekai'den alınan bir adres varken olur: orada yalnızca deneme gönderir | "Open the settings" |
| ana hesap denenmemiş | `<adres> isn't tested yet` | "Send a test" |

Bütün bağlantılar ayarların Mail sekmesine gider. Ansekai'den alınan ve dinlenen bir adres burada sayılmaz: bunu sık sık kısa süreliğine yapar, ters giden bir şey varsa ayarlardaki kartı söyler.

### `mail-view.tsx`: panelde çizilen e-posta

Düzenleyicinin tıklanabilen ve içine yazılabilen bir e-postaya, listenin de küçük resimlere ihtiyacı vardır. Bu yüzden bir istemci modülü olan bu dosya parçaları React ile, `backend/src/game_mail/page.cpp` ile aynı sayıları kullanarak çizer. Oyuncunun aldığı her zaman sunucunun e-postasıdır, düzenleyici onu da gösterebilir.

#### `pictureUrl(gameId, image)`
Oyunun bir resminin adresi: `/api/game/mail/image?id=...&image=...`. Onu yalnızca oturum açmış sahip alır.

#### `logical(align)` (özel), `placeOf(part)`, `boxOf(part)`
Bir parçanın stilleri. `placeOf`, çevresindeki boşluk ve kendi yerinde nerede durduğudur. `boxOf` parçanın kendisidir: harflerinin boyu, rengi ve yazı tipi, dolgusu, köşeleri. Düğme ve kod kutusu sözleri kadar geniştir, `wide` ile de yerleri kadar. Kendi yazı tipi olmayan kod kutusu `mono` kullanır. `height`'ı olan bir resim bu biçimi ortasıyla doldurur (`object-fit: cover`). `logical`, sol ve sağı satırın başına ve sonuna çevirir; böylece Arapça ya da İbranice bir e-posta aynadaki gibi durur.

#### `PartView({ part, gameId, parameters, children })`
Tek bir parça, sözlerinin yerinde `children` ile: listede düz metin, düzenleyicide içine yazılabilen bir metin. `parameters`, `url` içinde duranlar içindir, örnek değerleri oraya konur:

- QR kodunu `QrPicture` çizer. İçinde henüz bir şey yokken bir örnek gösterir ve soluktur (`data-unset`).
- Resim oyundan gelir (`pictureUrl`) ya da `url`'den, örnek değerler konunca ortaya bir `https` adresi çıkıyorsa.

#### `Picture({ source, style })` (özel)
Bir resmin `<img>`'i. Adres yoksa ya da resim yüklenmezse boş bir kutuda bir simge durur. İstek referrer taşımaz. Resim gelene kadar yeri en az 90 nokta yüksekliktedir.

#### `withSamples(text, parameters)`
Parametrelerin örnek değerlerini bir metne, bir adrese ya da QR kodunun içindekine koyar. Parametre olmayan bir `{name}` olduğu gibi kalır.

#### `SmallMail({ gameId, design, language, parameters, words })`
Boyunun yüzde 36'sında, altı kesik bir e-posta. İçinde hiçbir şeye tıklanamaz ve ekran okuyucular onu atlar. `words` kod taşıyan e-postanın sözleridir, bir parçanın `role`'ü olduğu yerde dururlar. Yeni bir şablonun başlangıçları için de kullanılır.

### `fonts.ts`: bir e-postanın yazı tipleri

#### `fonts`, `type Font`, `stackOf(font)`
E-posta uygulamaları yazı tipi yüklemez, bu yüzden bir e-posta yalnızca telefonda ya da bilgisayarda zaten bulunanları kullanabilir. `fonts` bunlardan on ikisini adıyla tutar: `system`, `arial`, `verdana`, `trebuchet`, `rounded`, `georgia`, `times`, `palatino`, `impact`, `comic`, `courier` ve `mono`. Her birinin sayfada görünen bir `label`'ı ve bir `stack`'i vardır: yazı tipinin kendisi, arkasında da onu taşımayan sistemler için en yakın olanlar.

E-posta yalnızca adı saklar. Aynı liste sunucuda `page.cpp` içindeki `fonts()`'tadır, sunucu başka her adı `invalid_font` ile reddeder. `stackOf` bir adın stack'ini verir, ad yoksa `system`'inkini.

### `qr-picture.tsx`: panelde çizilen QR kodu

E-postada hiçbir şey çalışmaz ve çoğu e-posta uygulaması SVG çizmez, bu yüzden sunucu QR kodunu PNG olarak çizer (`backend/src/game_mail/qr_picture.cpp`). Bu dosya aynısını, aynı sayılarla SVG olarak çizer. Böylece kod düzenleyicideki her değişikliği istek göndermeden, anında izler.

#### `type QrDots`, `type QrEyes`, `quiet`, `hole`, `mostText`
`QrDots` karelerin şekilleridir: `square`, `soft` (biraz yuvarlak), `round` ve `smooth` (birbirine akar). `QrEyes`, kameranın aradığı üç büyük köşenin şekilleridir: `square`, `soft`, `round` ve `drop` (ortayı gösterir). `quiet`, kodun çevresindeki 4 boş karedir. `hole` logonun yeridir, bir kenarın yüzde 22'si ve en az 5 kare. `mostText` 200 bayttır, daha uzun bir metin burada kesilir, sunucuda reddedilir.

#### `Corners`, `box`, `all` (özel), `eyePath(shape, x, y, right, below)`, `dotsPath(shape, side, dark, from)`
SVG'nin yollarını yazarlar. `eyePath` üç köşeden biridir: yedi karelik bir halka ve içinde üç karelik bir kutu. `dotsPath` bütün koyu karelerdir. Düzenleyici şekil düğmelerini de bu ikisiyle çizer.

#### `QrPicture({ holds, dots, eyes, ink, accent, fill, logo })`
Kodun tamamı. Hangi karelerin koyu olduğunu `uqr` kütüphanesinin `encode` fonksiyonu söyler. Logosuz bir kod yüzde 15'i kaybolsa da okunur; logoluda yüzde 30'unu kaybedebilen daha güçlü bir kod kullanılır. Logonun altındaki kareler boş kalır. Logonun köşeleri yuvarlaktır, `square` karelerle keskindir. Boş metin `https://yourgame.com` kodunu gösterir. Kareler yalnızca metin, şekiller ya da logo değişince yeniden hesaplanır (`useMemo`).

### `templates.ts`: bir e-posta nelerden oluşur

İki ekranın ve Kumi'nin kullandığı, React'sız düz bir modül.

#### `type Part` ve küçük türleri
`PartType`; `heading`, `text`, `button`, `code`, `image`, `qr`, `line` ya da `space` olur. `Texts` her dil için bir metindir, örneğin `{ en: "Hi", tr: "Selam" }`. Bir parçanın yalnızca kendi türünün alanları vardır, sunucu başka her alanı reddeder:

| Alan | Hangi türler | Anlamı | Değerler |
|---|---|---|---|
| `text` | heading, text, button, code, image | sözleri, resimde resmin ne gösterdiği | `Texts` |
| `role` | kod taşıyan e-postanın heading, text ve code parçaları | burada sunucunun hangi sözü durur | `what`, `code`, `life`, `not_you`, `game` |
| `url` | button, image, qr | düğmenin nereye götürdüğü, e-postada olmayan resmin nerede durduğu, QR kodunun içindeki | bir `https` adresi, QR kodunda `ABCD-1234` gibi bir kod da |
| `image` | image, qr | bir resmin id'si, QR kodunda ortasındaki logonun | |
| `align` | line ve space dışında hepsi | kendi yerinde nerede durduğu | `left`, `center`, `right` |
| `font` | heading, text, button, code | harflerin yazı tipi, yoksa e-postanınki, kod kutusunda `mono` | `fonts`'tan bir ad |
| `ink` | heading, text, button, code, qr | harflerin ya da karelerin rengi | `#rrggbb` |
| `fill` | button, code, line, qr | kutunun ya da çizginin rengi, QR kodunda arkasındaki renk | `#rrggbb` |
| `dots` | qr | karelerinin şekli | `square`, `soft`, `round`, `smooth` |
| `eyes` | qr | üç köşesinin şekli | `square`, `soft`, `round`, `drop` |
| `accent` | qr | üç köşesinin rengi | `#rrggbb` |
| `size` | heading, text, button, code | harflerin boyu | 11 ile 44 |
| `corners` | button, code, image, qr | ne kadar yuvarlak olduğu | 0 ile 40 |
| `above`, `below` | space dışında hepsi | çevresindeki boşluk | 0 ile 80 |
| `height` | line, space, image | kalınlığı ya da yüksekliği, resimde yoksa resmin kendi biçimindeki yükseklik | 1 ile 12, 4 ile 120, en fazla 600 |
| `width` | image, qr | yerinin yüzdesi | 10 ile 100, 20 ile 100 |
| `wide` | button, code | bütün yerini kaplar | true ya da false |

Bir resmin ya `image`'ı ya da `url`'si vardır. Kod taşıyan e-postada `image`'ı olur.

#### `Parameter`, `Design`, `Content`, `Template`, `Listed`
- `ParameterKind`: `text` (kod yazdı), `player` (bir oyuncu yazdı), `link` (bir adresin sonu), `picture` (bir resmin bütün adresi, `sample` ile aynı alan adından). `Parameter`, `{ name, kind, sample, most }` biçimindedir: `sample` önizlemede durur, `most` değerin en fazla kaç harf olabileceğidir.
- `Design` bir e-postanın görünümüdür: `background`, `card` (parçaların arkasındaki renk), `font` (yoksa `system`) ve her birinde en fazla üç parça olan `rows`.
- `Content` şablonun tamamıdır: `subject` (`Texts`), `languages`, `language` (ilk dil), `missing` (kod olmayan bir dil isterse `default` ilk dille gönderir, `stop` hiç göndermez), `warn` (o zaman kayıtlara yazar) ve `parameters` alanları olan bir `Design`.
- `Template`, `{ id, name, version, content }`.
- `Listed` listenin bir satırıdır. `parameters` ve `languages` ad listeleridir. `card`, ilk altı satırı ilk dilde taşıyan bir `Content`'tir, sunucu şablonu okuyamıyorsa null.

#### `CodeKind`, `CodeWords`, `CodeMail`, `Foot`, `TemplatesPage`
- `CodeKind`; `reset`, `verify` ya da `change` olur. `CodeWords` bir dilin sözlerini rollerine göre ve konuyu tutar. `CodeMail`, `{ kind, content, words }` biçimindedir: oyunun verdiği `Design` ve İngilizce ile Türkçe sözler.
- `Foot`, sunucunun bir şablon e-postasının altına yazdığıdır: neden geldiği (`why`) ve e-postaları kapatan iki bağlantı (`kind`, `address`).
- `TemplatesPage`, `GET /api/game/mail/templates` cevabıdır: `templates`, `codes`, `feet` (dile göre bir `Foot`), `reach` ve sunucunun bildiği yazı tiplerinin adları olan `fonts`. Daha eski sürümdeki bir sunucu `fonts` göndermez. QR kodlarını, resimlerin adresini ve yüksekliğini de bilmez, bu yüzden düzenleyici orada bunların hiçbirini sunmaz.

#### `isOfToday(page)`
Cevapta `codes` ve `feet` olup olmadığını söyler. Bir ağın sunucuları birbiri ardına güncellenir, bu yüzden birkaç dakika boyunca biri daha eski bir sürüm gibi cevap verebilir. İki ekran da o zaman sunucunun güncellendiğini söyler.

#### `codeNames`, `isCodeKind(id)`
Kod taşıyan üç e-postanın sayfadaki adları ("Password reset", "Email check", "New email") ve adresin son parçasının bunlardan biri olup olmadığı.

#### `guard` (özel) ve `framed(html)`
`framed`, HTML çerçeveye girmeden önce başına bir Content Security Policy koyar: betik yok, kendi stilleri var, istek olarak da yalnızca `https` üzerinden resimler. Çerçeve `sandbox=""` olduğu için bağlantılar hiçbir yere açılmaz. Sunucu HTML'i zaten kontrol edilmiş parçalardan yazmıştır, çerçeve ikinci kilittir.

#### `partNames`, `kindNames`, `hasWords(type)`, `mostLetters`
Parçaların ve parametre türlerinin sayfadaki adları, örneğin `code` "Code box", `player` ise "Typed by a player" olarak görünür. `hasWords`; başlık, metin, düğme ve kod kutusu için doğrudur. `mostLetters`, her türün metninin ne kadar uzun olabileceğidir.

#### `fresh` (özel) ve `newPart(type, more)`
Bir parçanın ilk eklendiğindeki görünümü. Bunlar, sunucunun eksik bir alan için aldığı sayıların aynısıdır. `newPart` böyle bir parça yapar, `more` onun üstüne yazılır.

#### `languageCodes`, `languageName(code)`, `isRightToLeft(language)`
Düzenleyicinin sunduğu 31 dil. Sunucu aynı biçimdeki başka her kodu da kabul eder. `languageName` bir dilin kendi dilindeki adıdır, `de` için "Deutsch" gibi. `isRightToLeft`; Arapça, İbranice, Farsça ve Urduca için doğrudur.

#### `templateErrors`
Şablon route'larının kodları için metinler, `invalid_name` ve `name_taken`'dan `invalid_qr`, `hard_to_scan`, `hard_to_read`, `words_too_far` ve `mail_too_large`'a kadar. Düzenleyici ve liste aynı metinleri kullanır.

#### `player`, `base`, `say` (özel) ve `starters`
Başlanacak üç şablon: `gift` (adı `gift-code`, parametreleri `player` ve `code`), `ban` (adı `account-notice`, parametreleri `player`, `reason` ve `until`) ve `empty`. Dilleri İngilizcedir. Özel yardımcılar ortak parametreyi, ortak renkleri ve dilleri, bir de tek parçalı bir satırı kısaca yazmanın yolunu tutar.

### `words.ts`: sunucunun kodları ne demek

E-posta sunucusunun kendi metni panele hiç gelmez. Sunucu, adımın adını ve cevaptaki üç rakamı gönderir; bu dosya onları sahibin bir şey yapabileceği bir söze çevirir. Ayarlar onu adresler için, bu sayfa notu için, düzenleyici de deneme için kullanır.

#### `saveErrors`
Bir adresin reddedilen kaydının metinleri: `invalid_address`, `invalid_sender_name`, `invalid_host`, `invalid_port`, `invalid_login`, `invalid_per_day`, `password_needed`, `address_taken`, `address_of_site`, `too_many_accounts`, `account_not_found`, `no_key_file`, `too_many_requests`, `region_updating`.

#### `readyErrors`
Ansekai'den alınan bir adres için aynısı: ad (`invalid_name`, `name_reserved`, `name_taken`, `sender_name_closed`), cevaplar (`invalid_reply_to`, `reply_to_unknown`), testçiler (`own_address`, `invalid_address`, `too_many_testers`, `too_many_invites`, `invited_today`, `tester_refuses`, `mail_off`), daha fazla e-posta (`invalid_wanted`, `invalid_purpose`) ve `only_tests`, `ready_off`, `main_away`, `too_many_requests`.

#### `testErrors`
Bir denemenin neden hiç başlamadığı: `too_many_requests`, `test_waits`, `over_limit` (ayın kullanımı limite ulaştı ve Ansekai'den alınan bir adresten deneme de her e-posta gibi para tutar) ve `invalid_address`. Ayarlar ve düzenleyici kullanır.

#### `stages` (özel) ve `stageText(stage, code)`
`stages`, bir e-postanın durabileceği her adım için bir cümle tutar:

| Aşama | Nerede durdu |
|---|---|
| `connect` | e-posta sunucusu cevap vermedi |
| `blocked` | ad özel bir adrese çıkıyor |
| `secure` | şifreli bağlantı kurulamadı |
| `certificate` | sertifika başka bir sunucu adına ait |
| `login`, `no_login` | giriş reddedildi ya da sunucu bildiğimiz bir giriş sunmuyor (PLAIN ya da LOGIN) |
| `sender`, `recipient` | gönderen ya da alıcı reddedildi |
| `data`, `text` | sunucu şu anda e-posta almıyor ya da bunu reddetti |
| `day_is_full` | sağlayıcı bugünlük yeter diyor |
| `unsure` | sunucu e-postayı aldı ve hiç cevap vermedi |
| `password` | kayıtlı parola artık açılamıyor, yeniden yazılmalı |
| `written` | e-posta oluşturulamadı |
| `late` | çok uzun sürdü |

Ansekai'den alınan bir adres için main başka sözler de gönderir:

| Aşama | Neden gitmedi |
|---|---|
| `no_tester`, `tester_full`, `tests_full` | deneme evet dememiş birine gidiyordu ya da bir günün denemeleri bitti |
| `day_full`, `total_full` | bir günün e-postaları bitti, bu hesabınki ya da hepsininki birlikte |
| `stopped`, `plan`, `no_address`, `off`, `game_stopped` | adres durduruldu, plan yalnızca deneme gönderir, oyunun artık böyle bir adresi yok, admin onları kapattı, oyunun kendisi durduruldu |
| `bounced`, `returned`, `complained`, `not_verified`, `too_many` | posta kutusu yok, ona giden son e-posta geri döndü, sahibi bir e-postaya spam dedi, onu kimse kanıtlamadı, çok fazla kod aldı |
| `mail_too_large` | e-posta çok büyük |
| `no_answer` | gönderildi ama kimse onaylamadı |
| `main_away`, `amazon_away`, `our_trouble`, `unchecked`, `held`, `pace` | sunucu tarafında bir şeyi bekliyor ve kendiliğinden devam eder |

`stageText` cümleyi döndürür, üç rakam varsa arkasına "It said 535." ekler. Cümlesi olmayan bir aşama "The mail didn't go out." verir.

#### `guessPerDay(host)`
Birkaç sağlayıcının sade hesaplarının günde ne kadar aldığı: `smtp.gmail.com` için 500, `brevo.com` ya da `sendinblue.com` ile biten adlar için 300, `resend.com` için 100, diğerleri için null. Yalnızca boş alanı doldurur, sahibi başka bir sayı yazabilir.

### `picture.ts`: her resimden küçük bir PNG

#### `mostBytes`, `widest`
195.000 bayt ve 1000 piksel. Sunucu bir resim için 200 KB alır.

#### `pictureOf(file, most = widest)`
Dosyayı `createImageBitmap` ile okur, bir canvas'a çizer ve PNG yapar. Sonuç çok büyükse ya da yüksekliği 1200 pikseli geçiyorsa genişliğin yüzde 80'iyle yeniden dener, en fazla 12 kez ve 16 pikselin altına inmeden. Baytları base64 olarak döndürür. Dosya resim değilse ya da yeterince küçülmüyorsa hata fırlatır. Her e-posta seçilen resimleri kendi içinde taşır, bu yüzden küçük olmaları gerekir. QR kodunun logosu da buradan geçer.

### `mail.module.css` ve `mail-view.module.css`: stiller

`mail.module.css` ilk ekrandır, `own` adıyla içe aktarılır: yüklenirken duran boş kutu (`loading`), not (`note`, `data-stopped` onu turuncu yapar), gruplar (`group`) ve kartlar (`cards`, `card`, `fresh`, `unread`, `tags`, `off`, `drop`). Bir kartın silme düğmesi, işaretçi üzerindeyken, klavyeyle ona gelince ve dokunmatik ekranda her zaman görünür. `40rem`'de notun bağlantısı metnin altına iner.

`mail-view.module.css` çizilen e-postadır, iki ekran da kullanır: `mail`, bir e-posta uygulamasının harfleriyle 560 noktalık karttır; `row` ve `part`, aralarında 14 nokta boşlukla en fazla üç parçayı yan yana koyar; `picture` ve `noPicture` resimler içindir; `data-unset`, içinde henüz bir şey olmayan QR kodunu soluklaştırır; `small`, listedeki küçük resimdir.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| bir e-posta | 560 nokta genişlik, iki yanda içeriden 32, iki parça arasında 14 | `page.cpp` içindeki sayılarla aynı |
| bir şablonun `card`'ı | ilk 6 satır | sunucuda `kCardRows` |
| `languageCodes` | 31 | düzenleyicinin sunduğu diller |
| bir şablonun dilleri | en fazla 20 | `too_many_languages`, sunucu kontrol eder |
| bir oyunun şablonları | en fazla 50 | sunucu kontrol eder, bu yüzden liste sayfalı değildir |
| `mostLetters` | başlık 150, metin 5000, düğme 60, kod kutusu 100, resim 150 | her dilde bir metnin harfleri |
| `mostBytes` / `widest` | 195.000 bayt / 1000 piksel | `pictureOf` |
| bir oyunun resimleri | en fazla 100 | sunucu kontrol eder |
| `fonts` | 12 | `page.cpp` içindeki `fonts()` ile aynı liste |
| `quiet` / `hole` | 4 kare / bir kenarın yüzde 22'si | QR kodunun boş kenarı ve logosunun yeri |
| `mostText` | 200 bayt | bir QR kodunun taşıdığı, sunucuda `kMaxQrText` |

## Dikkat edilecek yerler

- `mail-view.tsx` ve `page.cpp` aynı sayıları tutar. `fresh` ile `template.cpp` içindeki tür listesi, `fonts.ts` ile `page.cpp` içindeki `fonts()`, `qr-picture.tsx` ile `qr_picture.cpp` de öyle. İki tarafı birlikte değiştirin, yoksa düzenleyici oyuncunun aldığından başka bir e-posta gösterir.
- Bir yazı tipi ancak cihazda varsa görünür. Onu taşımayan bir telefonda e-posta başka görünür, yerinde stack'teki sonraki yazı tipi durur.
- URL'den gelen bir resmi, adresine örnek değerleri koyarak, panel kendisi yükler; listede de düzenleyicide de.
- Liste iki cevabı da ister. Şablonları verip hesapları vermeyen bir sunucuda `missing` metni görünür.
- `MailNote` her seferinde tek bir şey söyler. İki sorunu olan bir oyun ikincisini, birincisi çözülünce görür.
- Sahibin dinlenen bir hesabı, diğerleri çalışsa bile "stopped" der. E-postaları bekler, kaybolmaz.
- `card` en fazla altı satır ve tek dil taşır. Onu asla şablon olarak kaydetmeyin, tamamını `GET template` ile isteyin.
- Adresin hangi ekranı açacağına `isCodeKind` karar verir, bu yüzden bir şablonun id'si bu üç sözden biri olamaz. Adı olabilir.
- Silmeden sonra şablonu gönderen kod `unknown_template` alır, onunla bekleyen e-postalar da gitmez.
- Çerçeveye giren her HTML'i `framed`'den geçirin ve çerçevede `sandbox=""` kalsın.

## Nasıl değiştirilir

1. **Sunucunun yeni bir koduna metin eklemek.** Bir adresin reddedilen kaydı `words.ts` içindeki `saveErrors`'a (Ansekai'den alınan bir adresinki `readyErrors`'a), bir e-postanın durabileceği adım aynı dosyadaki `stages`'e, şablon route'unun kodu `templates.ts` içindeki `templateErrors`'a girer. Metni olmayan kod genel bir metin alır.
2. **Başlangıç şablonu eklemek.** `starters` içine, sunucunun kabul ettiği bir adla (küçük harf, rakam ve tire) bir girdi. Metinlerindeki her parametre `parameters` içinde de olmalıdır.
3. **Başka bir dil sunmak.** `languageCodes` içine bir kod. Adı tarayıcıdan gelir. Sunucunun son satırları için dili `backend/src/game_mail/page.cpp` içindeki `kFoot`'a ekleyin, eklemezseniz İngilizce olurlar. Sağdan sola yazılıyorsa `isRightToLeft`'e ve `page.cpp` içindeki aynı listeye de ekleyin.
4. **Bir parçanın çizimini değiştirmek.** Buradaki `boxOf` ve `placeOf`, `page.cpp` içinde de `cell`, `picture` ve `cell_html`. QR kodu için burada `qr-picture.tsx`, orada `qr_picture.cpp`.
5. **Yazı tipi eklemek.** `fonts` içine bir girdi, `page.cpp` içindeki `fonts()`'a da aynı adla ve aynı yazı tipleriyle bir girdi.
6. **Bir sağlayıcı için tahmin eklemek.** `guessPerDay` içine bir satır.
7. Her değişiklikten sonra `CHANGELOG.md` içinde Unreleased altına bir satır ekleyin.
