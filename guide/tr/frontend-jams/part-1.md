# frontend-jams — bölüm 1

## Şeritler

#### `Strips({ strips, small })`, `components/jams/strips.tsx` içinde
Her girdi için bir şerit: sahnesi, kapalıyken adı ve bir satır, açıkken bir `sheet` ve linkinin gittiği yer. `open` açık olanın sırasıdır, başta ilki açıktır. Fare üstüne gelince, klavye odaklanınca şeridi açar, ikisinde de tıklama ya da Enter linke gider. Parmak önce üstüne gelemez: kapalı bir şeride ilk dokunuş onu sadece açar, sonraki sayfaya götürür.

Linkin tek bir `aria-label`'ı vardır: ad, ne verdiği ve bitişi. İçindeki resim ve yazılar ekran okuyucudan gizlidir, böylece hiçbir şey iki kez okunmaz.

`small` onları alçaltır, Plan sayfası için. `strips.module.css` içinde açık şerit `flex-grow: 3.4` alır. Beyaz kart ilk andan itibaren sonunda olacağı genişliktedir (`100cqw` ve `--count`), bu yüzden şerit açılırken satırları yeniden kırılmaz. 820 px altında şeritler üst üste durur ve boyca büyür.

## Ana sayfadaki şeritler

#### `JamCards({ jams, words, language })`
`fetchShownJams` ne okuduysa onu alır ve şeritleri doldurur: logo, ad, hakkındaki satır, ücretsiz planın üstündeki limitler ile fazladan oyun ve bitiş. Her biri jam'inin sayfasına götürür.

Bölüm `src/app/page.tsx` içinde üç adımın hemen ardındadır. Sadece admin onu ana sayfa düzenleyicisinde açık bıraktıysa ve en az bir jam gösteriliyorsa vardır.

## Bir jam'in sayfası

#### `JamStory({ params, searchParams })`
`/jam/<ad>`: resim, logo, ad, ücretsiz planın yanında ne verdiği, nasıl katılınacağı ve ne zamana kadar. Bu sunucu üzerinden kaç kişinin katıldığını da söyler (`members`), sadece sayı, kim olduğu asla. Bütün yazılar resmin önündeki beyaz karttadır, böylece her resimde okunur. Adresteki kod kayda birlikte gider, son adım da o zaman yeni hesabın hemen jam'de olduğunu söyler. `--accent`, sahnenin `deep` rengidir.

#### `generateMetadata`
Jam'in başlığı ve önizleme resmi. Adreste kod varsa sayfa, arama motorlarından listelenmemeyi ister.

Hiçbir jam'in olmayan bir ad `src/proxy.ts`'ten 404 alır, çünkü sayfa jam'ini bilmeden yola çıkar.

## Resimler

#### `jamScenes`, `sceneOf(jam)`, `scenePicture(scene, size)`
`public/jams/` içinde yirmi yer. Her biri `<id>.webp` (2400 px), `-small` (1280 px) ve `-tall` (900 x 1200, orta kısmı) olarak durur. `sceneOf` admin'in seçtiğini alır. Seçilmemişse jam'in adının harflerine göre biri gelir, hep aynısı.

Yeni bir yer: üç dosya, `jamScenes` içinde bir satır ve `public/jams/CREDITS.md` içinde bir satır. `deep` beyaz yazı taşır ve beyaz üstünde yazıdır, bu yüzden beyazla kontrastı en az 4.5 olmalıdır.

## Paneldeki Game jams

#### `GameJams({ searchParams })`, `app/dashboard/jams/page.tsx` içinde
Jam'leri ve hesabın planını okur. `?jam=` birini açar, `?code=` alanı doldurur.

#### `JamsView`, `Screen`, `Stage`, `Joined`
Sahnede bir jam: resmi, adı, sayılarla ne verdiği ve yapılacak tek şeyin durduğu bant. Bu, katılmaktır ya da içinde olan için oyunlara giden yoldur. Diğer jam'ler aşağıda resimdir, basılan sahneye gelir ve odak adına gider. `bring` bunu bir view transition içinde yapar: resim kartından büyür, önceki kendi kartına döner, yazılar arkadan gelir. Kuralları `app/globals.css` dosyasının sonundadır, adlar sayfanın kendisinde durur, çünkü bir modülün stilleri kendi adlarını alır. Bunu bilmeyen bir tarayıcı ya da az hareket isteyen biri değişimi hemen görür. `first` başlangıçtakini seçer: hesabın içinde olduğu ya da katılabileceği bir jam. Oyun burada ne açılır ne atanır.

#### `JamJoin`
Henüz içinde olmayan hesabın giriş yolu: linkin yanında getirdiği jam kodu ve tek düğme. Hesabını linkle açan zaten içindedir ve bunu hiç görmez, sahnede "You are in" yazar. `ask.ts` onu yollar ve hatayı bir cümleye çevirir.

## Bir oyun hangi jam için

#### `JamChoice({ name, label, places, none, value, onPick })`
Her jam'in resmi ve oradaki bir oyunun neyi olduğuyla radyo düğmeleri, plan için de **No jam**. Yeri olmayan plan seçilemez.

`games-panel.tsx`, hesabın bir jam'inde oyun yokken (`user.jamPlaces`) bunu yeni oyun penceresinde gösterir ve ilkiyle başlar. Seçim oyunla birlikte `jam` olarak gider.

#### `GameJam`, `settings/game-jam.tsx` içinde
Bir oyunun ayarlarındaki **Game jam** sekmesi, sadece süren bir jam'de olan için. **Save**'e basmadan hiçbir şey değişmez, çünkü daha düşük bir limit loop'ları hemen durdurur. Bir satır limitlerin ne zamana kadar geçerli olduğunu ve hangi oyunun yerinden çıkacağını söyler. Geri dönecek oyuna planda yer yoksa `POST /api/jams/game` `game_limit` cevabını verir.

## Plan sayfasındaki jam'ler

#### `PlanJams({ custom, current })`
`user.custom` varken planların altında duran küçük şeritler, her jam için kendi adıyla bir tane: planın üstünde ne verdiği, bitişi ve hangi oyun için olduğu. O oyuna götürür, oyun yoksa oyunlar sayfasına. Panelin ana sayfası planın yerinde jam'in adını ya da kaç tane olduğunu gösterir.

## Admin'in sayfası

#### `Jams({ words, language })`
Süren ve biten jam'lerin listesi ve `JamDetails` ile açılan biri.

#### `JamEditor({ jam, free, ask, words, onSaved, onClose })`
Çekmece. **Look up**, itch.io'daki bir sayfadan adı ve bitişi okur. itch.io sunucuyu sayfalarından uzak tutuyorsa adı adresten tahmin eder ve neyin yazılacağını söyler. Logo tarayıcıda küçültülür (`smallLogo`, en çok 640 x 320, WebP) ve jam kaydedildikten sonra yollanır, çünkü yeni bir jam'in ondan önce id'si yoktur. Sahne küçük resimlerden seçilir. **On the landing**, `shown` anahtarıdır.

#### `JamDetails`
Kodlu link, düzenleyen için kopyalanacak bir e-posta (`hostMail`), yeni kod, kimlerin içinde olduğu, çıkarma ve yeniden alma, hediyeler, silme.

#### `JamGive({ jam, person, balance, ask, words, onGiven, onFailed, onClose })`, `jam-give.tsx` içinde
Listenin yanındaki **Hediye ver** ve satırdaki **Hediye** düğmelerinin açtığı pencere. Bir plan ve ayları ya da dolar, bütün jam içinse kime ve ne zaman. Bakiye sadece ödemeler açıkken sunulur. Hatadan sonra liste de yeniden okunur: cevabı kaybolsa da hediye orada olabilir.

#### `useJamGifts(jam, ask)`, `JamGifts`, `jam-gifts.tsx` içinde
Jam'in hediyeleri kendi kartında durur, hiç yoksa kart da yoktur: ne, kime, ne kadarı dağıtıldı, kaç kişi aldı ve kaçı atlandı. Biri dağıtılırken liste 3 saniyede bir yeniden okunur. Başlamamış olanın iptal düğmesi vardır.

#### `jamServer(admin, words, language)`, `jam-tools.ts` içinde
`ask(path, send)` döndürür. `admin`, `useAdmin()`'dir ([admin tarafının kapısı](../frontend-app-admin/part-3.md#admin-callstsx--admin-tarafındaki-her-değişiklik)): `send` yoksa okur, bir `Blob` resim olarak, diğer her şey JSON olarak gider. Kaydetmek, silmek ve hediye kodları sorar; admin o soruyu kapatırsa cevabın metni boştur.

## lib/jams.ts

Cevapların tipleri, `slugShape` ve `codeShape` (sunucuda da aynısı var), `jamPage` ve `jamScreen` (adresler), `gains` (planın üstündeki limitler), `placeText` (bir yer tek satırda), `jamNames`, `endText`.

`src/lib/return-to.ts` bir girişin, temiz bir ad ve kodla `/jam/<ad>` ve `/dashboard/jams` adreslerine dönmesine izin verir, başka hiçbir yere değil. `invitation`, kayıt için böyle bir adresten jam'i ve kodunu okur.

## Dikkat edilecekler

- Sunucu ana sayfa için altı jam alır. Gösterilen yedincisi orada olmaz, en yeni açık olanlar önce gelir.
- Logonun adresi her yeni logoyla değişir ve tarayıcılar onu bir yıl tutar. Hep cevaptaki adresi kullan.
- Resmin üstündeki yazının arkasında `deep` rengi gerekir. Önemli yazılar beyaz karta aittir.
