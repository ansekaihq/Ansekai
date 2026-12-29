# frontend-dashboard-game-mail, bölüm 2: e-posta düzenleyicisi

## Bu bölüm nedir

`/dashboard/games/<gameId>/mail/<templateId>` ekranı, klasörü `Ansekai/frontend/src/app/dashboard/games/[gameId]/mail/[templateId]`. Neyin açık olduğunu adresin son parçası söyler:

| `<templateId>` | Ne açılır |
|---|---|
| bir şablonun id'si | o şablon |
| `new` | önce başlangıç seçimi, sonra kaydedilmemiş bir şablon |
| `reset`, `verify`, `change` | kod taşıyan bir e-posta |

Düzenleyici bütün pencereyi kaplar. Ortada e-posta durur ve metinleri doğrudan orada yazılır. Solda içine sürüklenecek parçalar ve üç çekmece vardır: katmanlar, parametreler ve ayarlar. Seçili parçanın yanında, bir oyun motorundaki gibi, bileşenleri durur. Üst çubukta diller, geri adımlar, e-postanın boyu, göz, deneme ve Save bulunur.

Bir e-posta, düz metinli bilinen parçaların listesidir. Kimse HTML yazmaz: sunucu her alanı kontrol eder ve HTML'i hem göz hem e-posta için aynı kodla kendisi yazar.

## Baştan sona nasıl çalışır

```
/dashboard/games/G/mail/T            (page.tsx, sunucu bileşeni)
   getGame(G) -> bulunamadı mı? redirect /dashboard
   '-- OpenEditor gameId templateId  (istemci)
         GET /api/game/mail?id=G              -> denemenin gideceği hesap
         GET /api/game/mail/templates?id=G    -> kod taşıyan e-postalar, sunucunun son satırları
         GET /api/game/mail/template?id=G&template=T    yalnızca kayıtlı bir şablonda
         GET /api/mail/ready?game=G           -> testçiler, yalnızca o hesap Ansekai'den alınan bir adresse
         T = "new": başlangıçlar, basılan taslak olur
         '-- Editor  (istemci)
               metne yazmak            -> MailText   \
               parça sürüklemek        -> useCarry    \
               renk, boy, bağlantı     -> Inspector    > change(draft => draft)   -> useDraft: now, past, future
               diller, parametreler    -> çekmeceler  /
               göz           -> POST preview       { gameId, language, content }       değişiklikten 150 ms sonra
                                -> { subject, html, text } -> framed(html) -> <iframe sandbox="">
               Save          -> POST template/save { gameId, templateId, name, content } -> { template }
                                POST codes/save    { gameId, kinds, content }            kod taşıyan e-posta
               Send it to me -> değişen varsa kaydeder, sonra POST test { gameId, accountId, language, templateId ya da codes, to }
                                -> her 700 ms GET test?id=G&test=N
               bir resim, bir logo -> pictureOf(file) -> POST image { gameId, data } -> { image }
```

İçeriği değişen şablon kaydedilince yeni bir sürüm alır. Zaten bekleyen bir e-posta yazıldığı sürümü korur.

## Dosyalar

### `page.tsx`: düzenleyicinin sunucu sayfası

#### `metadata`
Başlık "Mail template · Ansekai".

#### `Template({ params })` (özel async sunucu bileşeni)
`gameId` ve `templateId` için `params`'ı bekler ve `getGame` çağırır, oyun yoksa `/dashboard`'a yönlendirir. `OpenEditor`'ı çizer; şablonun var olup olmadığını o kendisi sorar.

#### `TemplatePage({ params })` (varsayılan export)
`Template`'i `<Suspense fallback={null}>` içine sarar.

### `open-editor.tsx`: düzenleyiciden önce gelen

#### `type Ready`, `draftOf(name, content)` (özel)
`Ready`, düzenleyicinin ihtiyaç duyduğu her şeydir: sunucunun sayfası, denemeler için hesap, testçiler, taslak (başlangıç seçilene kadar null) ve kod taşıyan bir e-postada türü ile sözleri. `draftOf` bir içerikten taslak yapar.

#### `OpenEditor({ gameId, templateId })`
Bir istemci bileşenidir. Durum: `ready` (yüklenene kadar null) ve `error`.

- Yükleme effect'i: hesapları, listeyi ve kayıtlı bir şablonda şablonu aynı anda ister. Biri reddedilirse ya da cevap daha eski bir sunucudan gelmişse bir metin bunu söyler ve Mail'e dönüş yolu verir. Denemeler için ana hesap kullanılır, ana hesap yoksa ilki. Bu, Ansekai'den alınan bir adresse `askReady` evet demiş testçileri verir.
- Kod taşıyan bir e-posta da taslağa dönüşür: dilleri `en` ve `tr`'dir, konusu ve parametresi yoktur.
- Cevapta `fonts` varsa düzenleyici `today`'i alır. Yoksa oyunun sunucusu daha eskidir.
- `new` için "Start with" başlığını ve küçük resimler halinde başlangıçları gösterir. Basılan başlangıç kopyalanır (`structuredClone`) ve düzenleyicide açılır.

### `draft.ts`: taslak ve onu değiştirenler

İçinde bir hook olan düz bir modül. Her fonksiyon bir taslak alır ve başka bir taslak döndürür, hiçbir şey yerinde değiştirilmez.

#### `type Entity`, `type Draft`, `type Spot`
`Entity`, nereye giderse gitsin yanında kalan bir `key` numarası olan bir `Part`'tır. `Draft`, bir `name`'i ve satırlarında bu numaralı parçalar olan bir `Content`'tir. `Spot` e-postadaki bir yerdir: iki satır arasında `{ at }`, ya da bir satırın parçalarının yanında `{ row, column }`.

#### `mostBeside`, `mostParts`, `mostSteps`, `pause`, `lastKey`
Bir satırda 3 parça, bir e-postada 30 parça, 100 geri adım, tek adım sayılan yazma için 1500 ms ve verilen son anahtar numarası.

#### `entity(part)`, `keyed(rows)`, `partsOf(draft)`, `partWith(draft, key)`
Bir parçaya anahtarını verir, bir dizi satırın bütün parçalarına anahtarlarını verir, bütün parçaları tek listede döndürür, anahtarı verilen parçayı bulur.

#### `contentOf(draft)`, `designOf(draft)`, `plain`, `onlyIn` (son ikisi özel)
Sunucuya giden. `contentOf` anahtarları ve adı çıkarır, boş metinleri ve şablonda artık olmayan dillerdeki metinleri bırakır. Böyle bir metin taslakta kalır, bu yüzden geri alma onu getirir. `designOf` kod taşıyan bir e-posta içindir: yalnızca iki renk, yazı tipi ve satırlar, hiçbir metin olmadan.

#### `lacks(part, language, first)` ve `unwritten(draft, language)`
Bir metnin bir dilde eksik olup olmadığı. `{code}` gibi yalnızca parametre ve işaretten oluşan bir metin bütün dillerde aynıdır ve orada hiçbir zaman eksik sayılmaz. `unwritten` bunu konu ve bütün parçalar için sorar, düzenleyicideki küçük noktalar buradan gelir.

#### `changePart`, `removePart`, `putPart`, `addPart`, `copyPart`, `movePart`
- `changePart(draft, key, change)`: bir parçanın bazı alanlarına başka değerler.
- `removePart(draft, key)`: bir parçayı, satırı boş kalıyorsa satırıyla birlikte çıkarır.
- `putPart(draft, part, spot)`: bir parçayı bir yere koyar, zaten e-postada olanı da. Önce yer işaretlenir, parça sonra çıkarılır; böylece satır numaraları arada kaymaz.
- `addPart(draft, type, after)`: seçili parçanın altına ya da en sona, kendi satırında taze bir parça. Taslağı ve anahtarı döndürür.
- `copyPart(draft, key)`: alttaki satıra bir kopya. Kod taşıyan e-postanın sözlerinde ve e-posta doluysa null.
- `movePart(draft, key, by)`: bir yukarı ya da bir aşağı, tuşlar için. Başkalarının yanında duran bir parça önce kendi satırını alır.

#### `renameParameter(draft, from, to)` ve `inAll` (özel)
Bir parametreye başka bir ad verir ve bunu bütün dillerde her metne ve konuya, düğmelerin ve resimlerin adreslerine ve QR kodlarına yazar.

#### `freshNames` (özel) ve `withParameter(draft, key, kind)`
Bir adresin tamamı olan bir parametre yapar: parametre e-postaya eklenir ve parçanın `url`'sinde tek başına durur. Resimde türü `picture`, adı `picture`, `avatar` ya da `banner` olur ve en fazla 500 harftir. QR kodunda türü `text`, adı `code`, `ticket` ya da `coupon` olur ve en fazla 100 harftir. İkisi de bir örnekle gelir. Bu adlar kullanılıyorsa adı `value_` ve bir sayı olur, 20 parametre varken hiçbir şey değişmez.

#### `useDraft(start)`
Adımlarıyla taslak. `draft`, `change(update, group)`, `undo`, `redo`, `canUndo` ve `canRedo` döndürür. Aynı `group` ile 1500 ms içinde birbirini izleyen değişiklikler tek adımdır: bir metnin harfleri ya da çekilen bir sürgü. Aynı taslağı döndüren bir değişiklik değişiklik sayılmaz.

### `editor.tsx`: düzenleyici

Bir istemci bileşenidir.

#### `type Codes`, `type EditorProps`, `type Note`
`Codes`, kod taşıyan bir e-postanın türü ve sözleridir. Prop'lar `gameId`, `start` (ilk taslak), `id` (şablon yeniyken boş), `codes`, `feet`, `today` (oyunun sunucusu yazı tiplerini, QR kodlarını, resimlerin adresini ve yüksekliğini biliyor), `account` (oyunun hiç adresi yoksa null) ve `testers`'tır (Ansekai'den alınan bir adresten denemeyi kimler alabilir, sahibin bir hesabında boş). `Note` alttaki bir metindir, `bad` onu kırmızı yapar.

#### Sabitler
`sheetBelow` 1060'tır: daha küçük bir pencerede bileşenler alttan gelir. `drawerNames` çekmecelerin başlıklarıdır. `offered` bütün parça türleridir, `today` yoksa QR kodu sunulmaz. `offeredForCodes` yalnızca resim, çizgi ve boşluktur.

#### `hidesViolet(color)`, `isTyping(target)` (özel)
Bir parametrenin moru bir rengin üzerinde kaybolur mu, öyleyse harflerin rengini alır. İmleç bir alanda mı.

#### `Editor({ gameId, start, id, codes, feet, today, account, testers })`
Durum: `useDraft`'tan gelen taslak, `saved` (sunucudaki haliyle id ve taslak), `language` (gösterilen dil), `picked` (bir parçanın anahtarı), `drawer`, `phone`, `looking` (göz açık), `picking` (testçi seçimi açık), `real` (sunucunun HTML'i), `note`, `pending` ve `leaving` (emin olununca nereye gidileceği). `dirty`, gönderilecek olanı kaydedilenle karşılaştırır.

Effect'ler:

- Düzenleyici açıkken arkadaki sayfa kaymaz ve dışındaki her şey `inert` olur, böylece hiçbir tuş oraya gitmez.
- Kaydedilmemiş değişiklik varken tarayıcı, sekme kapanmadan önce sorar. Tarayıcının Geri düğmesi, geçmişe konan kendi adımımızla yakalanır ve bir pencere "Leave without saving?" diye sorar.
- Bir not 6 saniye sonra gider. `bad` olan not, taslak değişene, sonraki kayda, denemeye ya da resme, ya da çalışan bir önizlemeye kadar kalır.
- `place`, bileşenleri seçili parçanın yanına koyar; e-posta kaydırıldığında ya da pencere değiştiğinde de.
- Göz açıkken: değişiklikten 150 ms sonra `/api/game/mail/preview`'e POST eder. Yeni bir değişiklik önceki isteği bitirir. Reddedilen bir taslakta kodun metni not olarak görünür, son iyi önizleme kalır.

Fonksiyonlar:

- `add(type)`, `set(key, update, group)`, `remove(key)`, `copy(key)`: `draft.ts` fonksiyonları, seçili parçayla. Kod taşıyan e-postanın sözleri silinmez.
- `send(route, body)`: `/api/game/mail/<route>`'a POST eder, işin olup olmadığını ve cevabı döndürür.
- `save(all)`: şablon `template/save`'e, kod taşıyan e-posta kendi türüyle `codes/save`'e gider; `all` doğruysa üç türün hepsiyle. Id'yi ya da null döndürür. Bir şablonun ilk kaydı tarayıcıda yalnızca adresi `history.replaceState` ile değiştirir: gerçek bir geçiş, denemenin ortasında sayfayı baştan başlatırdı. Reddedilen bir ad ayar çekmecesini açar.
- `test(to)`: değişen varsa kaydeder, sonra gösterilen dildeki e-postayı örnek değerleriyle sahibin e-postasına ya da `to` testçisine gönderir. 700 ms'de bir, en fazla 180 kez, ona ne olduğunu sorar. Onu daha başlamadan durduran şeyin metni `testErrors`'tadır, sonraki bir ret `stageText` ile söze çevrilir.
- `putPicture(key, file)`: `pictureOf` ile bir PNG yapar, `/api/game/mail/image`'e gönderir ve id'yi parçaya koyar. Resim de QR kodunun logosu da bu yoldan gelir.
- `addLanguage(code)`: bir dil ekler ve onu gösterir.
- `leave(event, to)`: düzenleyiciden çıkan her bağlantı, kaydedilmemiş bir şey varsa önce sorar.

Tuşlar:

| Tuş | Ne yapar |
|---|---|
| Ctrl ya da Cmd + S | kaydeder |
| Ctrl ya da Cmd + Z, Shift ile ya da Ctrl + Y | geri alır, yineler. Ad gibi düz bir alan tarayıcının kendi adımlarını kullanır |
| Alt + yukarı ya da aşağı | seçili parçayı taşır |
| Delete, Backspace | metin yazılmıyorsa seçili parçayı siler |
| Ctrl ya da Cmd + D | metin yazılmıyorsa seçili parçayı çoğaltır |
| Escape | önce bileşenlerden parçaya döner, sonra metinden çıkar, sonra seçimi kaldırır, sonra çekmeceyi kapatır |

Çizdiği:

1. Üst çubuk: geri, ad (ayarları açar), sekmeler halinde diller, beş dilden başlayarak bir `Select`, "Add a language", geri al, yinele, bilgisayar ya da telefon, göz, "Send it to me" ve "Save". Birden fazla testçi varsa düğme "Send a test" der ve `PickTester`'ı açar. Hesap yoksa "Connect an address" bağlantısı oyunun ayarlarına götürür. Metni eksik olan bir dilin yanında nokta durur.
2. Solda parçaların ve çekmecelerin düğmelerini taşıyan sol çubuk, yanında açık çekmece. Kod taşıyan bir e-postanın parametreleri yoktur.
3. E-posta: konu, satırlarıyla kart ve şablonun altında, gösterilen dilde sunucunun son satırları. Kod taşıyan e-postanın sözleri düz metin, diğer hepsi birer `MailText`'tir. Seçili parçanın küçük bir çubuğu vardır: sürüklemek için tutamaç, çoğaltma ve silme. Klavye için bileşenlere götüren bir düğme vardır.
4. Göz açıkken bunların hepsinin yerinde, sunucunun e-postasını taşıyan çerçeve durur.
5. Bileşenler, taşınan parça, not, testçi seçimi ve çıkmadan önceki pencere.

### `mail-text.tsx`: e-postanın içinde yazılan metin

#### `MailTextProps`, `Menu`, `isName`
Prop'lar `label`, `value`, `parameters`, `placeholder` (ilk dilin metni), `most` (harf), `lines` (Enter yeni satır açar), `onChange`, `onFull` (bir şey sığmadı) ve `register`'dır (düzenleyiciye bu metne parametre koymanın yolunu verir). `Menu`, parametre listesinin nerede durduğudur; `isName`, bir adın biçimidir.

#### `token(name)`, `nodesOf(text, names)`, `read(node)` (özel)
Bir parametre metnin içinde tek parçadır: içine yazılamayan mor bir `<span>`. `nodesOf` bir metnin düğümlerini yapar, `read` düğümlerden metni okur ve her parçanın yerine `{name}` koyar. Yalnızca düğüm yapılır, asla HTML değil; bu yüzden yazılan ya da yapıştırılan her şey metindir.

#### `rangeIn(node)`, `setCursor(node, letters)`, `changedUntil(before, after)` (özel)
İmlecin nerede olduğu, onu şu kadar harfin arkasına koymak ve bir metnin nerede değiştiği. Geri almadan sonra imleç oraya gider.

#### `MailText(props)`
Yalnızca düz metin alan bir `contenteditable` kutu. Biri yazarken içindekinin sahibi tarayıcıdır. Kutu ancak taslak başka bir şey söylüyorsa yeniden yazılır, örneğin geri almadan sonra.

- `{` imlecin yanında parametre listesini açar. Listede oklar, Enter ya da Tab ve Escape çalışır.
- Kopyalama ve kesme parametreleri panoya süslü parantezle koyar, böylece yapıştırılınca yeniden tek parça olurlar, bir çevirmenden dönseler bile. Yapıştırma düz metin alır, tek satırlık bir metinde satır sonları boşluğa döner.
- Metni `most`'tan uzun yapan bir şey alınmaz ve `onFull` bunu söyler.
- Japonca ya da Çince bir sözcüğü bitiren Enter, Enter sayılmaz.

### `use-carry.ts`: parça sürüklemek

#### `type Carried`, `type Line`, `type Carry`, `starts`, `near`, `thick`
Taşınan şey (bir tür, zaten e-postadaysa bir de anahtar), nereye gideceğini gösteren çizgi ve ikisi birlikte elin yeriyle. Bir basışın sürüklemeye dönüşmesi için el 5 nokta oynamalıdır. E-postanın çevresindeki 60 nokta da sayılır. Çizgi 4 nokta kalınlığındadır.

#### `aim(mail, rows, x, y, key)` (özel)
Elin altındaki yer. Bir parçanın sol ya da sağ kenarında bu parçanın yanıdır, en fazla 90 nokta ya da genişliğinin yüzde 24'ü kadar. Başka her yerde iki satırın arasıdır, satırın ortasının üstüne ya da altına göre. Başka üç parçası olan bir satır daha fazlasını almaz. Sağdan sola yazılan bir e-postada kenarlar yer değiştirir.

#### `useCarry(mail, rows, onDrop, onClick)`
Bir parça taşınırken pencereyi dinler, `carry` (null ya da taşınan şey ve yeri) ve `start` döndürür. Oynamayan bir basış tıklamadır: sol çubuktaki parça o zaman eklenir. Escape her şeyi olduğu yere bırakır.

### `inspector.tsx`: parçanın bileşenleri

#### `roleNames`, `readable` (özel)
Kod taşıyan e-postanın sözlerinin adları ve 3: bu kontrastın altında renk seçici "Hard to read, make it darker or lighter" der. QR kodunun kareleri ve köşeleri için "Too close to what is behind it for a camera, make it darker" der, arkalarındakinden açık olduklarında da.

#### `Inspector({ draft, part, language, pending, codes, today, onChange, onInsert, onParameter, onPicture })`
Parçanın adını ve gösterilen dilde yazılıp yazılmadığını söyleyen bir başlık, sonra türünün bileşenleri:

| Bileşen | Parçalar | Alanlar |
|---|---|---|
| Text | başlık, metin, düğme, kod kutusu | yazı tipi, boy, renk, düğmeler halinde parametreler |
| Link | düğme | adres |
| Box | düğme, kod kutusu | dolgu, köşeler, tam genişlik |
| Picture | resim | bir dosya ("In the mail") ya da bir adres ("From a URL"), onu göremeyenler için bir metin, genişlik, kendi yüksekliği, köşeler. Kod taşıyan e-postada yalnızca dosya vardır, metin yoktur |
| What it holds | QR kodu | bir bağlantı ya da kod, düğmeler halinde parametreler |
| Shapes | QR kodu | kareler, köşeler |
| Logo | QR kodu | dosya ve onu çıkaran bir düğme |
| Colors | QR kodu | kareler, köşeler, arkası |
| Box | QR kodu | genişlik, yuvarlaklık |
| Line | çizgi | renk, kalınlık |
| Space | boşluk | yükseklik |
| Position | boşluk dışında hepsi | hiza (çizgide yoktur), üstteki ve alttaki boşluk |

Kod taşıyan e-postanın sözlerinde, sözlerin bize ait olduğunu söyleyen bir satır vardır. Renk seçiciler e-postada zaten kullanılan renkleri sunar, en fazla 14 tane. `today` yoksa yazı tipleri, dosya ile URL arasındaki seçim ve resmin yüksekliği görünmez.

- **Resmin adresi ya da QR kodunun içi.** Alanın altında oraya uyan parametreler durur: resimde `link` ve `picture`, QR kodunda `text` ve `link`. `link` adresin sonuna eklenir, diğer türler adresin tamamı olur. Son düğme ("From your code", "A code from your code") `onParameter`'ı çağırır: düzenleyici `withParameter` ile bir parametre yapar ve parametre çekmecesini açar.
- **Resmin yüksekliği.** "Own height" 200 noktayla başlar, 20 ile 600 arasındadır. E-postayla giden resmi sunucu keser, resmin ortası bu biçimi doldurur. URL'den gelen resmi e-posta uygulaması keser, bazıları kesmek yerine sıkıştırır. Zaten bu biçimde olan bir resim her yerde düzgün görünür.
- **QR kodunun uzunluğu.** Örnek değerlerle sayılınca 90 harfi geçerse bir ipucu karelerin küçüldüğünü söyler.

#### `sample`, `dotIn`, `dotShapes`, `eyeShapes`, `Shapes` (özel)
QR kodunun şekilleri, aralarından seçilecek bir sıra küçük resim olarak. `../qr-picture.tsx` içindeki `dotsPath` ve `eyePath` ile çizilirler, yani düğme kodun alacağı şekli gösterir.

#### `FontSelect({ value, fallback, onChange })`
`../fonts.ts` yazı tipleriyle bir `Select`, her ad kendi yazı tipiyle yazılır. İlk seçenek `fallback`'tir ve yazı tipi seçilmediği anlamına gelir: bir parçada "Of the mail", kod kutusunda "Mono", bütün e-postada "System".

#### `Component`, `Field`, `Toggle`, `Slider` (sonuncusu özel)
Açılıp kapanan bir blok, girdisiyle bir etiket, bir anahtar ve arkasında sayısı duran bir sürgü. Çekmeceler de `FontSelect`, `Field` ve `Toggle`'ı kullanır.

### `drawers.tsx`: katmanlar, parametreler ve ayarlar

#### `Layers({ draft, language, words, picked, onPick })`
Yukarıdan aşağıya bütün parçalar, küçük bir boşluk gibi tıklaması zor olanlar da. Aynı satırdaki parçalar "Side by side" başlığıyla birlikte durur. QR kodunun adı, içinde taşıdığı şeydir. Bir nokta, her dilde yazılmamış bir parçayı gösterir.

#### `Parameters({ draft, today, onChange })` ve `ParameterName` (özel)
Parametreler: adı, değerin nereden geldiği (`kindNames`) ve bir örnek. Yeni eklenen, kodun yazdığı en fazla 2000 harflik bir metindir. `ParameterName`, alandan çıkılınca geçerli olur, çünkü ad onu taşıyan her metne girer. Kullanılan ya da biçimi yanlış olan bir ad bırakılır.

"Address of a picture" türünün örneği tam bir `https` adresidir. Resimlerin nerede durduğunu söyler: kod, örneğin alan adındaki her resmi gönderebilir, başka yerdekileri gönderemez. Bu tür seçilince `most` 500 olur, `today` yoksa bu tür sunulmaz.

#### `LanguagePicker({ draft, label, className, onAdd })`
Şablonda olmayan dillerle bir `Select`.

#### `Settings({ draft, today, onChange, onAdd })`
Bütün şablon için geçerli olanlar:

- Kod ve Kumi için adı. Küçük harf, rakam ve tire alır, yazarken başka her işaret tireye döner.
- Dilleri. Biri ilk dildir: bütün metinleri yazılmış olmalıdır ve başka bir dilde eksik olan metnin yerine onunki durur. "Make it the first" ilk dili değiştirir, çarpı bir dili çıkarır.
- "When the language isn't in here": e-postayı ilk dilde gönder ya da hiç gönderme. İkincisinde kod `no_language` alır ve bir anahtar, kayıtlara uyarı yazılıp yazılmayacağına karar verir. Yakın bir dil aynı sayılır: `pt-BR`'si olan bir şablon `pt` için de cevap verir.
- Yazı tipi ve iki renk, `WholeMail`'e bakın.

Kod taşıyan bir e-postada bunun yerinde kısa bir çekmece vardır: yazı tipi, renkler ve taslağı kod taşıyan üç e-postaya birden kaydeden "Use this look for all three".

#### `WholeMail({ draft, today, onChange })`
E-postanın yazı tipi (yalnızca `today` varsa), arka plan ve parçaların arkasındaki kart; iki renk sitenin `ColorPicker`'ıyla seçilir.

### `icons.tsx`: simgeler

#### `paths` (özel), `IconName`, `Icon({ name, size })`
24'lük ızgarada çizgi simgeler, her parça türü ve her düğme için bir tane. Çevrelerindeki metnin rengini alırlar.

### `editor.module.css`: düzenleyicinin stilleri

`own` adıyla içe aktarılır. Gruplar: üst çubuk (`top`, `languageBar`, `segments`, `save`, `quiet`, `look`), sol çubuk ve çekmeceler (`side`, `dock`, `drawer`, `layers`, `parameters`, `languages`, `options`), e-posta (`stage`, `subject`, `sheet`, `row`, `part`, `words`, `token`, `bar`, `line`, `foot`, `real`), bileşenler (`inspector`, `head`, `component`, `field`, `slider`, `toggle`, `chips`, `source`, `shapes`), üstte yüzenler (`menu`, `ghost`, `note`) ve düzenleyiciden önceki ekran (`gate`, `starters`). 1060 ile 1400 nokta arasında e-posta, açık çekmeceye ve bileşenlere yer açmak için yana kayar. 1060 noktanın altında sol çubuk pencerenin altına iner, bileşenler oradan gelir ve bileşenlerle çekmeceden yalnızca biri açık olur. Az hareket isteyen biri için hiçbir şey kaymaz.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `mostBeside` / `mostParts` | 3 / 30 | bir satırdaki ve bir e-postadaki parçalar |
| `mostSteps` / `pause` | 100 / 1500 ms | geri adımlar ve neyin tek adım sayıldığı |
| önizleme | 150 ms | göz açıkken değişiklikten sonraki bekleme |
| deneme | 700 ms arayla 180 soru | düzenleyicinin ne kadar izlediği |
| not | 6 saniye | iyi bir notun ne kadar kaldığı |
| ad | en fazla 40 işaret, küçük harf, rakam ve tire | sunucu tireyle başlayan adı reddeder |
| konu, başlık | en fazla 150 harf | her dilde |
| metin / düğmenin yazısı / kod kutusu | en fazla 5000 / 60 / 100 harf | her dilde |
| resmin metni | en fazla 150 harf | boş olabilir |
| düğmenin adresi | en fazla 500 harf, `https` | yalnızca `link` türünden parametreler, alan adından sonra |
| resmin adresi | en fazla 500 harf, `https` | düğmeninki gibi, ya da `picture` türünden tek bir parametre |
| QR kodu | içindeki değerlerle birlikte en fazla 200 harf | `link` türünden parametrelerle bir `https` bağlantısı, ya da `text` ve `link` türünden parametrelerle harf, rakam, boşluk, `-` ve `_` |
| bir e-postanın QR kodları | 3 | `too_many_qrs`, sunucu kontrol eder |
| harflerin boyu, köşeler | 11 ile 44, 0 ile 40 | nokta |
| üstteki ve alttaki boşluk | 0 ile 80 | nokta |
| çizgi / boşluk / resim / QR kodu | 1 ile 12 / 4 ile 120 nokta / yüzde 10 ile 100 / yüzde 20 ile 100 | kalınlık, yükseklik, genişlik, genişlik |
| resmin kendi yüksekliği | 20 ile 600 nokta | sunucu 20'den azını da kabul eder |
| diller | 20 | sunucu kontrol eder |
| bütün metinler | bir dilde 64 KB, hepsinde 160 KB | sunucu kontrol eder, `mail_too_large` |
| parametreler | 20, adı en fazla 40 işaret | küçük harf, rakam ve `_`, önce bir harf |
| yeni bir parametrenin değeri | en fazla 2000 harf | `most`; bir e-postanın değerleri birlikte 16 KB'tır |
| bir e-postanın resimleri | en fazla 10 yerde 3 resim, birlikte 300 KB | sunucu kontrol eder. Logolar resim olarak, URL'den gelen resimler yalnızca yer olarak sayılır |
| bir resmin yüksekliği | çizildiği haliyle 1000 nokta | `image_too_tall`, sunucu kontrol eder |
| e-postanın HTML'i | 95 KB | `mail_too_large`, e-posta uygulamaları daha uzun olanın sonunu gizler |
| `readable` | kontrast 3 | düzenleyici bunun altında uyarır |
| QR kodunun renkleri | kontrast 3 ve arkasındakinden koyu | `hard_to_scan`, sunucu başkasını reddeder |
| kod taşıyan e-postanın sözleri | kontrast 2,5 | `hard_to_read`, sunucu daha azını reddeder |
| kod taşıyan e-postanın resimleri ve boşlukları | birlikte 700 nokta | `words_too_far`, sunucu kontrol eder |

## Dikkat edilecek yerler

- `contentOf` ve `designOf`, sunucunun bilmediği her şeyi çıkarmalıdır. Adını tanımadığı tek bir alan bütün e-postayı geçersiz yapar.
- Parçalar sıralarını değil `key`'lerini kullanır, bir değişikliğin grubunda da. Sıra kullanılsaydı imleç, taşımadan sonra başka bir parçaya atlardı.
- Küçük küçük gelen her değişikliğe bir `group` verin. Vermezseniz her harf ve sürgünün her noktası ayrı bir adım olur.
- `MailText`'in içi yalnızca metin ondakinden farklıysa yazılır. Her çizimde yazan kod imleci kaybeder, Japonca ve Çince yazmayı da bozar.
- `save` reddedilirse null döndürür ve `test` orada durur. Deneme her zaman kayıtlı olanı gönderir, taslağı asla.
- Başka bir dilde boş kalan metin hata değildir. E-postada onun yerinde ilk dilin metni durur, düzenleyicide de bir nokta bunu söyler.
- Çıkarılan bir dilin metinleri, düzenleyici kapanana kadar taslakta kalır. Kaydedilmezler.
- Parametrenin türü, değerinin ne yapabileceğine karar verir. `player` değeri bağlantıya dönüşemez ve QR kodunda duramaz. Bir adreste, alan adından sonra, yalnızca `link` değeri durabilir. `picture` değeri bir resmin adresinin tamamıdır. Yanlış bir tür `invalid_url`, `invalid_picture_url` ya da `invalid_qr` verir.
- Kodun gönderdiği değerler de kontrol edilir. Örnektekinden başka bir alan adındaki resim ya da QR kodunu bağlantı veya kod olmaktan çıkaran bir değer koda `bad_param` döndürür ve e-posta gitmez.
- Silinen bir parametre metinlerde `{name}` olarak kalır ve öyle gider. Bir adreste ya da QR kodunda kalırsa sunucu onu reddeder.
- Alanı boş bırakılan "From a URL", `invalid_picture_url` verir. Bir resmin ya `image`'ı ya da `url`'si vardır, bu yüzden aralarında geçiş yapmak diğerini siler.
- E-posta uygulaması, URL'den gelen bir resmi yüklemeden önce oyuncuya sorabilir. Hemen görülmesi gereken bir resmi e-postanın içine koyun.
- QR kodunu tarayamayan biri içindekini okur: resmin metni odur ve e-postanın düz metninde de yazar.
- Kod taşıyan bir e-postada beş sözün hepsi birer kez bulunmalıdır. Kod bir kod kutusunda, diğerleri bir başlıkta ya da metinde durur.
- Seçilip hiçbir e-postayla kaydedilmeyen resmi sunucu bir gün sonra siler.
- Şablonun adını değiştirmek eski adla gönderen kodu bozar, o kod bundan sonra `unknown_template` alır.
- Şablonun altındaki son satırları (neden geldiği ve e-postaları kapatan iki bağlantı) sunucu yazar, buradan çıkarılamazlar. 15 dilde vardırlar, diğer bütün diller İngilizcesini alır.

## Nasıl değiştirilir

1. **Parça türü eklemek.** `../templates.ts` içinde `PartType`, `partNames`, `fresh` ve sözü varsa `hasWords` ile `mostLetters`. `../mail-view.tsx` içindeki `boxOf`'ta çizin, bir simge ve `inspector.tsx`'te bileşenini verin. Sunucuda `backend/include/ansekai/game_mail/template.hpp` içindeki `Part::Type`, `template.cpp` içindeki `kinds`'a bir girdi ve `page.cpp` içindeki `cell`'e bir durum.
2. **Bir parçaya görünüm eklemek.** `Part` ve `fresh` içine bir alan, `inspector.tsx`'e bir sürgü ya da renk, `boxOf` ya da `placeOf`. Sunucuda `Part` içindeki alan, `kinds` içinde `Number`'ı ya da rengi ve `page.cpp`.
3. **Parametre türü eklemek.** `../templates.ts` içindeki `ParameterKind` ve `kindNames`, sunucuda da `ParameterKind` ve `kKinds`; değerinin nerede durabileceğine dair bir kuralla birlikte. Bir adreste ya da QR kodunda durabiliyorsa `inspector.tsx` içindeki `address` çağrılarının türlerine de ekleyin.
4. **QR koduna şekil eklemek.** `../qr-picture.tsx` içinde `QrDots` ya da `QrEyes` ve yolu, `inspector.tsx` içinde `dotShapes` ya da `eyeShapes`. Sunucuda `backend/include/ansekai/game_mail/qr.hpp` içindeki `kQrDots` ya da `kQrEyes` ve `qr_picture.cpp`.
5. **Sınır değiştirmek.** `mostLetters`, `inspector.tsx` içindeki sayılar ya da `draft.ts` sabitleri ve `template.cpp`'nin ya da `templates.cpp`'nin başındaki sabit. Metni `templateErrors` içindedir.
6. **Çekmece eklemek.** `DrawerName` ve `drawerNames`'e bir ad, `drawers.tsx`'e bir bileşen, bir simge ve sol çubuktaki satırı.
7. **Tuş eklemek.** `editor.tsx` içindeki `keys.current`'e bir dal. Yazı yazmayı, pencereleri ve başka harfleri olan klavyeleri düşünün.
8. **Çerçevenin yapabildiklerini değiştirmek.** Yalnızca `../templates.ts` içindeki `guard` ve çerçevenin `sandbox`'ı. Çerçeve `https` üzerinden resim yükler, geri kalan her şeyi kapalı tutun.
