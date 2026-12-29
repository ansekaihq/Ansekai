# frontend-app-admin — bölüm 2: admin sekme bileşenleri ve ince sekme sayfaları

## Bu bölüm ne anlatıyor

Ansekai bir oyun backend'idir (oyunlar için hesapları, odaları, scriptleri ve veriyi barındıran bir servis). Web sitesinde gizli bir admin alanı vardır. Bu alanın adresi gizli bir kelimeyle başlar, buna "admin path" (admin yolu) denir (örneğin `/some-secret/docs`). Kodda klasör `frontend/src/app/[admin]` olarak durur ve `[admin]`, bu gizli kelimeyi tutan Next.js dinamik segmentidir (dynamic segment).

Bu bölüm iki tür dosyayı kapsar. Birincisi, her biri bir admin sekmesini (ya da sekmenin bir parçasını) çizen sekiz client bileşeni: docs editörü, oyun seçici, olaylar (incidents), operasyonlar ("stores behind" bannerı ile birlikte), plan istekleri, ön kayıtlar, gelir ve mail. İkincisi, her admin sekme adresi için bir tane olan on dört küçük `page.tsx` dosyası. Bu sayfaların her biri yalnızca çağıranın gerçekten admin olduğunu kontrol eder ve ortak `AdminPanel` bileşenini (`admin-panel.tsx` içinde, bölüm 1'de) bir `tab` adıyla çizer. Büyük iskelet, sekme çubuğu ve diğer sekmeler bölüm 1'dedir.

Her bileşen sunucuyla aynı şekilde konuşur. `fetch("/api/admin/...")` çağırır ve her zaman `X-Ansekai-Admin` başlığını (header) değer olarak admin yoluyla gönderir. Bu başlık olmadan sunucu reddeder. Ekrandaki yazılar `words` prop'u ile gelir; bu, üst bileşenin seçtiği çeviri sözlüğünün (İngilizce ya da Türkçe) bir dilimidir. CSS, CSS modüllerinden gelir (sınıf adları dosya başına benzersiz yapılan bir `.module.css` dosyası).

## Baştan sona nasıl çalışır

```
browser opens /<admin>/<tab>
   |
   v
[admin]/<tab>/page.tsx   (server component)
   |  adminState(admin, cookies, client header)  -> null => notFound() (404)
   v
<AdminPanel state tab="...">     (admin-panel.tsx, part 1)
   |  picks the component by tab:
   |    tab=docs               -> <DocsEditor>
   |    tab=pre-registrations  -> <PreRegistrations>
   |    tab=plan-requests      -> <PlanRequests>
   |    tab=mail               -> <AdminMail>
   |    tab=jams               -> <Jams> (frontend-jams)
   |    tab=incidents          -> <Incidents>
   |    tab=operations         -> <Revenue> + <Operations>
   |    every tab except operations -> <StoresBehind> banner
   |    landing editor field   -> <AdminPathContext> + <GamePicker>
   v
component useEffect -> fetch /api/admin/... with X-Ansekai-Admin
   -> shows data; buttons POST changes, then reload
```

1. Proxy (Next.js'in önündeki middleware) yabancıları zaten 404 sayfasına yollar. Sayfa ikinci bir kontrol olarak `adminState`'e tekrar sorar. Hiçbir şey dönmezse `notFound()` 404'ü gösterir.
2. `AdminPanel`'e `tab` adı verilir ve eşleşen bileşeni gösterir. Her bileşen göründükten sonra kendi verisini yükler. `DocsEditor`, `Incidents`, `Operations`, `PlanRequests`, `PreRegistrations` ve `AdminMail` yüklemeyi `window.setTimeout(..., 0)` içinde başlatır; bu, işi bir tick geciktirir (React'in effect içinde state'i eşzamanlı ayarlamayı yasaklayan kuralından kaçınmak içindir). `Revenue`, `StoresBehind` ve `GamePicker` effect içinde doğrudan `fetch` çağırır.
3. Admin bir şeyi değiştirdiğinde bileşen, `/api/admin/...` altındaki bir route'a JSON POST eder. Sonra ya listeyi yeniden yükler ya da cevaptan yeni tam durumu alır.

## Dosyalar

### `Ansekai/frontend/src/app/[admin]/docs-editor.tsx` — herkese açık docs sitesinin sayfaları için editör

Docs sitesinin (adminin bu sekmede yazdığı ayrı bir site) sayfalarında başlık, slug (adresin son parçası), section (bir grup adı), markdown gövde ve yayında (published) bayrağı vardır. Bu dosya, sayfa listesini bölümlere göre gruplanmış olarak ve canlı önizlemeli tam ekran bir markdown editörünü gösterir. Bir client bileşenidir. Tek çağıranı, `tab === "docs"` iken `AdminPanel`'dir.

#### `Words` (tip)
`Dictionary["admin"]["docsWords"]` için kısayoldur; bu sekmenin çevrilmiş metinleridir.

#### `DocSummary`, `Doc`, `View` (tipler)
`DocSummary` bir liste satırıdır: `id`, `slug`, `title`, `section`, `position`, `published`, `updatedAt`. `Doc`, bir özet artı `body`'dir (markdown). `View`, `"write"`, `"split"` ya da `"preview"` değerlerinden biridir ve editörün hangi bölmelerinin görünür olduğunu söyler.

#### `slugOf(title)`
Bir başlığı adrese çevirir. Küçük harfe çevirir, aksanları ayırır (`normalize("NFKD")`) ve siler, Türkçe noktasız `ı`'yı `i` yapar, `a-z0-9` olmayan her karakter dizisini `-` ile değiştirir, iki uçtaki tireleri kırpar ve 80 karaktere keser. Örnek: `"Getting Started!"` değeri `"getting-started"` olur. Yalnızca yeni sayfa formunu doldurur: admin slug alanına elle yazana kadar slug başlığı izler. Oluşturma diyaloğunun başlık girdisinden çağrılır.

#### `grouped(docs, other)`
Önceden sıralanmış listeyi bölümlere (section) gruplar. Bir bölüm, ilk sayfasının göründüğü yerde görünür. `section`'ı boş olan sayfa, `other` adlı bir bölüme girer ("bölümsüz" kelimesi). `{ name, docs }` dizisi döner. Sıralama yapmaz; yani sunucunun verdiği sıra gösterilen sıradır.

#### `ArrowIcon({ down })`
Küçük bir SVG ok işaretidir (chevron); varsayılan olarak yukarı bakar, `down` true ise aşağı bakar. Yukarı taşı ve aşağı taşı düğmelerinde kullanılır.

#### `DocsEditor({ adminPath, docsUrl, words, language })`
Bileşenin kendisi. Parametreler: `adminPath` (başlık için gizli yol), `docsUrl` (site ayarlarından gelen docs sitesi adresi), `words` (metinler), `language` (`"en"` ya da `"tr"`, yalnızca tarih biçimi için kullanılır). `docsUrl` boşsa `http://localhost:3001` kullanılır; sondaki eğik çizgiler silinir.

Tuttuğu state: `docs` (liste, yüklenene kadar `null`), `doc` (düzenlenen sayfa, yalnızca liste görünürken `null`), `changed` (kaydedilmemiş düzenlemeler), `view`, `pending` (bir istek çalışıyor), `notice` (örneğin "kaydedildi"), `problem` (hata metni), `asking` (`"delete"`, `"leave"` ya da hiçbiri; hangi onay diyaloğunun açık olduğu), `draft` (yeni sayfa formu: title, slug, section ve admin slug'ı elle düzenleyince true olan `typed`). `modal`, yeni sayfa formunun `<dialog>` öğesine giden bir ref'tir. `headers`, callback'ler sabit kalsın diye memoize edilir.

İç fonksiyonlar, kaynak sırasıyla:

- `loadList`: GET `/api/admin/docs` yapar ve `docs`'u saklar. Başarısız cevap sessizce yok sayılır.
- `open(id)`: GET `/api/admin/doc?id=...` yapar, sayfayı `doc` içinde saklar ve `changed`, `notice` ile `problem`'ı temizler. Başarısız cevap hiçbir şey yapmaz.
- `post(path, body)`: JSON'u `/api/admin/docs/<path>` adresine POST eder. `{ response, answer }` döner; `answer`, ayrıştırılmış JSON'dur ya da gövde JSON değilse `null`'dır. Kullanılan yollar: `save`, `create`, `move`, `delete`.
- Birinci `useEffect`: bağlandıktan (mount) sonra `loadList`'i bir kez çağırır (`setTimeout 0` ile).
- İkinci `useEffect`: bir sayfa açıkken `<html>` öğesine `overflow: hidden` koyar, böylece editörün arkasındaki sayfa kaymaz; editör kapanınca eski değeri geri koyar.
- `edit(change)`: kısmi bir değişikliği `doc` içine birleştirir, `changed`'i ayarlar, bildirimi temizler. Editördeki her alan bundan geçer.
- `save(change)`: `doc`'un üstüne isteğe bağlı bir değişikliği birleştirir (yayınla düğmesi bunu `published`'ı çevirip tek adımda kaydetmek için kullanır), `pending`'i ayarlar, `id, slug, title, section, body, published` ile `save`'i POST eder. Başarıda birleştirilmiş doc'u saklar, `changed`'i temizler, `words.saved`'i gösterir ve listeyi yeniden yükler. Başarısızlıkta `words.errors[answer.error]` ya da İngilizce yedek metin "Couldn't save. Try again." gösterilir; ağ hata verirse "Can't reach the server. Check your connection." gösterilir (bu iki yedek yalnızca İngilizcedir, çevrilmemiştir).
- `close`: editörü kapatır (`doc = null`), `changed` ve `asking`'i temizler.
- Üçüncü `useEffect` (klavye): bir sayfa açıkken Ctrl ya da Cmd ile S kaydeder (ve tarayıcının kendi kaydet diyaloğunu durdurur); Escape listeye geri döner, ama kaydedilmemiş değişiklik varsa önce "leave" onayını açar. Bir onay zaten açıkken Escape yok sayılır.
- `create(event)`: yeni sayfa formunun submit işleyicisi. Kırpılmış başlık, slug ve kırpılmış section ile `create`'i POST eder. Cevapta `id` varsa diyaloğu kapatır, listeyi yeniden yükler ve yeni sayfayı açar. Yoksa bir hata gösterir.
- `move(id, direction)`: `"up"` ya da `"down"` ile `move`'u POST eder, sonra yeniden yükler. Taşımanın ne demek olduğuna sunucu karar verir (belirsiz: bir bölümün sınırındaki kural burada değil, sunucu route'undadır).
- `remove`: açık sayfa için `delete`'i POST eder, editörü kapatır, listeyi yeniden yükler.
- `updatedOn(date)`: `words.updated` içindeki `{date}`'i orta uzunlukta yerel bir tarihle doldurur.
- `preview`: memoize edilmiş `renderMarkdown(doc.body)` (`@/lib/markdown` içinden); yalnızca görünüm "write" değilken hesaplanır. Sayfaya `dangerouslySetInnerHTML` ile konur, yani güvenlik `renderMarkdown`'ın girdisini kaçışlamasına (escape) bağlıdır (belirsiz: doğrulamak için `lib/markdown` okunmalı).

Çizdikleri: bir "+ New" düğmesi; sayfa yoksa boş metin; her grup için bir `<section>` ve her sayfa bir satır olarak (başlık, `/slug`, yayında ya da taslak rozeti, tarih) artı yukarı/aşağı düğmeleri. Bir satıra tıklamak editörü açar. Editör, `role="dialog"` olan tam ekran bir pencere olup şunları içerir: üst çubuk (geri, `slug.md` dosya adı, durum metni, görünüm anahtarı, Kaydet, Yayınla ya da Yayından kaldır), bir markdown `<textarea>` ve/veya önizleme article'ı, ve yan sütun: başlık (en çok 120), slug (en çok 80, küçük harfe zorlanır), section (en çok 60, mevcut bölümlerin `<datalist id="doc-sections">` önerileriyle), bir yayında anahtarı (`SwitchRow`), güncellenme tarihi, `docsUrl/slug` bağlantısı (yalnızca yayındaysa) ve bir Sil kartı. İki `ConfirmDialog`, silmeyi ve kaydedilmemiş değişiklikle çıkmayı yönetir. `data-lenis-prevent` özniteliği, yumuşak kaydırma (smooth-scroll) kütüphanesinin bu alanların kaydırmasını ele geçirmesini engeller. İlk liste yüklemesi bitene kadar `null` döner.

Uç durumlar: hiçbir şey değişmediyse (`!changed`) ya da bir istek çalışıyorsa kaydetme devre dışıdır; Yayınla düğmesi tüm sayfayı ters çevrilmiş bayrakla kaydeder, yani kaydedilmemiş düzenlemeleri de kaydeder. Taşıma sırasında editör açık olmadığı için sayfa taşımak kaydedilmemiş düzenlemeleri sormaz.

### `Ansekai/frontend/src/app/[admin]/game-picker.tsx` — açılış sayfasında gösterilen oyunlar için seçici

`AdminPanel` içindeki açılış sayfası (landing) editöründe kullanılır. Admin bu sunucunun gerçek oyunlarını seçer ve her biri için yalnızca bir tür (genre) metni yazar.

#### `AdminPathContext`
Admin yolunu tutan bir React context'idir (varsayılan `""`). `AdminPanel`, açılış sayfası editörünü `<AdminPathContext value={state.adminPath}>` ile sarar; böylece derindeki alanlara yol her seviyeden geçirilmek zorunda kalmaz.

#### `Shown` ve `Words` (tipler)
`Shown`, `{ name, genre }`'dir; seçilmiş tek bir oyun. `Words`, `{ genre, remove, pickGame, noGames }`'dir.

#### `GamePicker({ label, value, words, onChange })`
`value` seçilmiş oyunların listesidir, `onChange` yeni listenin tamamını alır. Admin yolunu `use(AdminPathContext)` ile okur. Bağlandığında (ve yol değiştiğinde) `/api/admin/games`'i çeker ve her oyunun `{ id, name }` değerini tutar. Başarısız cevap ya da ağ hatası boş liste verir; bir `alive` bayrağı, bileşen kaldırıldıktan (unmount) sonra state ayarlanmasını engeller. `left`, henüz seçilmemiş oyunların listesidir ve isme göre karşılaştırılır. Seçilmiş her oyunu bir genre girdisi ve bir kaldır düğmesiyle (`×`) çizer, sunucuda hiç oyun yoksa bir "oyun yok" ipucu gösterir ve listeye `{ name, genre: "" }` ekleyen bir `Select` çizer. Her oyun zaten seçildiyse select gizlenir. Dikkat: seçilmiş oyunlar id'ye göre değil isme göre eşleştirilir; bu yüzden aynı ada sahip iki oyun birlikte seçilemez ve adı değiştirilen bir oyun listede eski adıyla kalır.

### `Ansekai/frontend/src/app/[admin]/incidents.tsx` — herkese açık durum (status) için kesintiler, bakımlar ve duyurular

"Incidents" (olaylar), açılış sayfasındaki durum bölümünün girdileridir. Bazılarını admin yazar; bazılarını sunucunun kendisi açar (örneğin bir bölge çöktüğünde). Sunucunun açtıklarında bir `cause` vardır ve admin yalnızca onların metinlerini değiştirebilir.

#### `Words`, `Kind` (tipler)
`Words`, `incidentWords` metinleridir. `Kind`, `"outage" | "maintenance" | "notice"` değerlerinden biridir.

#### `Incident` (dışa aktarılan tip)
Alanlar: `id`, `kind`, `cause` (`""`, `"region_down"` ya da `"stopped"`; sunucu açtıysa dolu), `title`, `body`, `region`, `startedAt`, `endedAt` (süren olayda null), `hidden` (herkese açık durumda görünmez; sunucunun açtığı kısa bir olay gizli başlar).

#### `Unexplained` (tip)
`{ region, day, minutes }`: durumun, hiçbir olayın açıklamadığı kesinti gösterdiği bir gün.

#### `Draft` (tip)
Form state'i: bir olayla aynı alanlar; zamanlar `datetime-local` metni olarak ve yeni olay için `id` null.

#### `localValue(iso)`
Bir ISO anını, `datetime-local` girdisinin istediği metne çevirir; tarayıcının saat diliminde (saat dilimi farkını çıkarır, sonra ISO metnini 16 karaktere keser).

#### `isoValue(local)`
Tersi: bir `datetime-local` metnini ISO anına çevirir; boş metin boş kalır.

#### `empty()`
Boş bir taslak: kind `outage`, metin yok, başlangıç zamanı şimdi, bitiş yok, gizli değil.

#### `draftOf(incident)`
Kaydedilmiş bir olayı düzenleme için taslağa çevirir (zamanlar `localValue` ile dönüştürülür).

#### `causeText(words, incident)` (dışa aktarılır)
Sunucunun kendi olaylarının başlığı yokken gösterdiği metin: `{region}` doldurulmuş `regionDown` metni, `stopped` metni ya da neden yoksa `""`. Yalnızca bu dosyanın içinde kullanılır (başlık placeholder'ı olarak ve liste başlığı yedeği olarak).

#### `Incidents({ adminPath, words, language })`
State: `incidents` (yüklenene kadar null), `unexplained`, `draft`, `busy`, `problem`.

- `load`: GET `/api/admin/incidents`. Kötü durum kodunda hata fırlatır. `incidents` ve `unexplained`'i saklar (varsayılan boş). İlk effect bunu çağırır ve başarısız olursa `words.errors.load` gösterir.
- `send(path, body)`: `/api/admin/incidents/<path>` adresine POST eder; `busy`'yi ayarlar; OK olmayan cevapta `words.errors[error]` ya da `words.errors.failed` gösterir; başarıda listeyi yeniden yükler. true ya da false döner. Kullanılan yollar: `save`, `clear-day`, `close`, `delete`.
- `body(of)`: bir taslaktan kaydetme yükünü (payload) oluşturur (id yalnızca düzenlerken, zamanlar ISO olarak, boşsa `endedAt` null).
- `save`: `save`'i gönderir; başarıda form tekrar boşalır.
- `explain(day)`: formu, o bölge için o günün 00:00 UTC'sinde başlayan ve `minutes` süren bir kesintiyle doldurur, sonra en üste kaydırır. Admin sonra ne olduğunu yazıp kaydeder.
- `when(iso)`: kısa yerel tarih ve saat metni.

`editing`, düzenlenen kaydedilmiş olaydır; `automatic`, olayda `cause` varsa true'dur. Automatic olduğunda kind, region, başlangıç ve bitiş alanları devre dışıdır (yalnızca title, body ve hidden değişebilir). Başlık girdisi placeholder olarak `causeText`'i gösterir.

Ekran: bir form kartı (kind anahtarı, başlık en çok 120, gövde en çok 4000, bölge en çok 80, başlangıç, bitiş, gizli onay kutusu, ipucu, kaydet/iptal düğmeleri, hata metni); açıklanmamış günler için bir kart (her biri "Explain" ve "Clear day" ile; ikincisi `clear-day` gönderir); ve bir liste kartı, burada her olay bir kind rozeti, bitmediyse bir "ongoing" rozeti, "automatic" ve "hidden" rozetleri, başlık, gövde, bölge ve zaman aralığı ile Edit, Hide ya da Show (`hidden` çevrilmiş olarak yeniden kaydeder), Close (yalnızca süren olayda; `close` gönderir) ve Remove (`delete` gönderir, onay diyaloğu yok) düğmelerini gösterir.

Çağıranlar: `tab === "incidents"` iken `AdminPanel`.

### `Ansekai/frontend/src/app/[admin]/operations.tsx` — SDK mağaza sürümleri, AWS maliyetleri ve ücretli sunucular

"Operations" (operasyonlar), adminin projenin neye bağlı olduğuna dair genel görünümüdür: mağazalarda yayınlanan SDK'lar (npm, Godot AssetLib, Godot store, Unity), GitHub sürümlerinin ne kadar gerisinde oldukları, AWS'nin maliyeti ve adminin ödediği her sunucu.

#### Tipler
`Words` (`operationWords`), `Kind` (`"npm" | "godot_assetlib" | "godot_store" | "unity"`), `Listing` (mağazada gösterilen `version`, GitHub'daki `latest`, `problem`, `checkedAt`, `behindSince` içeren bir mağaza kaydı), `Server` (`name`, `provider`, `region`, `address`, `monthlyCost`, `currency`, `renewsOn`, `panelUrl`, `notes`, `awsRegion`, isteğe bağlı `awsMonth`), `Costs` (`configured`, `checkedAt`, `problem`, `currency`, `month`, `lastMonth`, `days`, `regions`), `Overview` (`listings`, `behind`, `servers`, `costs`), `ListingDraft` ve `ServerDraft` (form state'leri; `ServerDraft` içinde maliyet, yazmak kolay olsun diye bir metindir).

#### `kinds`, `emptyListing()`, `emptyServer()`
`kinds`, dört mağaza türünün listesidir. İki fonksiyon boş form verir (yeni sunucu varsayılanları: maliyet "0", para birimi "USD").

#### `load(adminPath)`
GET `/api/admin/operations` yapar ve ayrıştırılmış `Overview`'i döner, durum OK değilse `null` döner. Aşağıdaki iki bileşen de kullanır.

#### `StoresBehind({ words, adminPath })` (dışa aktarılır)
`AdminPanel`'in `operations` dışındaki her admin sekmesinde gösterdiği bir banner. Overview'i yükler ve yalnızca `behind` sayısını tutar. Sayı 0 ise (ya da yükleme başarısızsa) hiçbir şey çizmez. Aksi halde `/<adminPath>/operations` bağlantılı bir not ve `{count}` doldurulmuş `words.behindBanner` metnini çizer. Hatalar yutulur (sayı 0).

#### `Operations({ adminPath, words, language })` (dışa aktarılır)
State: `overview`, `listing` (form), `server` (form), `busy`, `problem` (`{ part: "stores" | "servers", text }`; böylece hata doğru formun yanında görünür).

- `refresh`: overview'i yükler, başarısız olursa hata fırlatır; ilk effect başarısızlıkta `words.errors.load` gösterir.
- `send(part, path, body)`: `/api/admin/operations/<path>` adresine POST eder. Cevap, tam yeni `Overview`'dir (belki artı `error`) ve state'in yerini alır. Kullanılan yollar: `listings`, `listings/delete`, `check`, `servers`, `servers/delete`. true ya da false döner.
- `saveListing`: formla `listings` gönderir (id yalnızca düzenlerken); başarıda formu temizler.
- `saveServer`: `servers` gönderir; maliyet metninde `,` yerine `.` konur ve `Number(...)`'dan geçer (kötü metin `NaN` verir ve sunucunun buna ne yaptığı burada belirsizdir). Başarıda formu temizler.
- `money(amount, currency)`: kullanıcının dilinde `Intl.NumberFormat` ile para metni. Kötü bir para birimi kodu, çizim sırasında `RangeError` fırlatır (para birimi girdisi 3 karaktere izin verir ve büyük harfe çevirir, ama kodun var olup olmadığını kontrol etmez).
- `when(iso)`: yerel tarih ve saat, boş değer için `words.never`.
- `totals`: para biriminden sunucu aylık maliyetleri toplamına giden bir harita, artı ayın şimdiye kadarki AWS maliyeti (AWS maliyetleri yapılandırılmışsa ve 0'dan büyükse). "Total: A + B" olarak, her para birimi için bir tutarla gösterilir.

Ekran: üç kart.
1. Stores (mağazalar): her kayıt kind rozeti, bir "behind" rozeti (`behindSince` doluysa) ya da bir "up to date" rozeti (iki sürüm de biliniyorsa), bağlantı olarak ad, GitHub repo'suyla birlikte gösterilen sürüm ve en son sürüm, bir hata metni, son kontrol zamanı, Edit ve Remove düğmeleriyle gösterilir. Altta form vardır: kind anahtarı, ad, URL (placeholder türe bağlıdır), GitHub repo. Yalnızca Unity için bir sürüm alanı da vardır, çünkü Unity'nin mağazası sunucu tarafından okunamaz (sürüm elle yazılır; ipucu `words.unityHint`). Edit, sürümü forma yalnızca Unity için kopyalar. Sunucularda Edit, tüm öğeyi forma kopyalar (`awsMonth` dahil; bu da kaydederken geri gönderilir; belirsiz: sunucu bunu yok sayıyor mu). Düğmeler: kaydet ya da ekle, iptal ve "Check now" (`check`'i POST eder, sunucudan yeniden karşılaştırmasını ister).
2. Costs (maliyetler): AWS yapılandırılmamışsa `words.costsOff` gösterir. Aksi halde bu ay, geçen ay ve son günün tutarı, bölge başına tutarlar, varsa hata ve kontrol zamanı gösterilir.
3. Servers (sunucular): toplam, her sunucu için provider, region ve bir `EC2 · region` rozeti, aylık maliyeti ve bu ayki AWS tutarı, notlar, adres, yenileme tarihi, bir panel bağlantısı, Edit ve Remove. Altta form vardır (ad, provider, region, aylık maliyet, para birimi, yenileme tarihi, adres, panel URL'si, AWS region, notlar). Bir AWS region, sunucuyu AWS maliyetlerine bağlar (bkz. `words.awsRegionHint`).

Buradaki Remove düğmelerinde onay diyaloğu yoktur. Çağıranlar: `AdminPanel` (`tab === "operations"` iken önce `Revenue`, sonra `Operations` çizer).

### `Ansekai/frontend/src/app/[admin]/plan-requests.tsx` — bir plan isteğine karar ver

Bir hesap bir form ile (bireysel ya da şirket olarak) daha yüksek bir plan isteyebilir. Admin planı birkaç ay hediye eder ya da isteği reddeder.

#### `Words`, `Status`, `Request`, `Answer` (tipler)
`Status`, `"pending" | "approved" | "rejected"` değerlerinden biridir. `Request` şunlara sahiptir: `id`, `userId`, `email`, `currentPlan`, `kind` (`"individual"` ya da `"company"`), `name`, `company`, `plan` (istenen plan), `purpose`, `message`, `status`, `createdAt`, `decidedAt`. `Answer`, `{ requests, counts, more }`'dur (`counts` duruma göre, `more` başka bir sayfa olduğunu söyler).

#### `choices`
Hediye açılır listesi (dropdown) için plan seçenekleri: `plans` içindeki (`@/lib/site-data`) `"solo"` (ücretsiz temel plan) dışındaki her plan, `{ value, label }` olarak.

#### `PlanRequests({ adminPath, words, language, open })`
`open`, istek formunun kullanıcılar için şu an açık olup olmadığını söyler (`AdminPanel` `state.planRequests ?? false` geçirir); false iken üstte bir `words.off` notu görünür (admin yine de eski istekleri işleyebilir). Ayrıca `pre-registrations.module.css` (`pre` adıyla) ve `dashboard/games/[gameId]/game.module.css` (`game` adıyla) içindeki CSS'i yeniden kullanır.

State: `status` (sekme), `answer`, `page`, `busy` (karara bağlanan isteğin id'si), `problem`, `gift` (hediye formu bir istekte açıkken `{ id, plan, months }`).

- `load(wanted, upTo)`: `/api/admin/plan-requests?status=&page=` adresinden `0..upTo` sayfalarını arka arkaya çeker, birleştirir ve son cevabın `counts` ile `more` değerlerini birleştirilmiş listeyle saklar. Tüm sayfaları yeniden yüklemek bilerek yapılmıştır: karardan sonra liste küçülür, bu yüzden her sayfa yenilenir. Kötü durum kodunda hata fırlatır.
- Effect: `status` ya da `page` her değiştiğinde yeniden yükler, hata olursa `words.loadFailed` gösterir.
- `decide(request, decision)`: POST `/api/admin/plan-requests/decide`. Açık hediye formuyla onaylamada `{ id, decision, plan, months }` gönderir; aksi halde `{ id, decision }`. Başarıda hediye formu kapanır; başarısızlıkta açık kalır ve `words.errors[error]` ya da `words.failed` gösterir. Sonra her iki durumda da yeniden yükler.
- `when`, `planName(id)` (planın adı, bilinmiyorsa ham id), `counts`.

Ekran: sayılarla birlikte Pending / Approved / Rejected şeklinde bir segmentli anahtar, bir hata satırı, yüklenirken üç iskelet (skeleton) satır, "yok" metni ve bir liste. Her öğe bir avatar harfi (`@/lib/format` içindeki `toneOf` ile renklendirilir), başlık (şirket adı ya da kişi adı), e-posta, istenen ya da karara bağlanan tarih, bir Company/Individual etiketi, "mevcut plan -> istenen plan" (bir `Arrow` ile), amaç ve isteğe bağlı mesajı gösterir. Bekleyen bir istek için Approve, hediye formunu açar (plan select, 1..120 aralığına sıkıştırılan ay sayısı, Give, Cancel); plan varsayılanı istenen plan, ay varsayılanı 1'dir; Reject hemen karar verir (onay yok). Bir "more" düğmesi `page`'i artırır.

Çağıranlar: `tab === "plan-requests"` iken `AdminPanel`.

### `Ansekai/frontend/src/app/[admin]/pre-registrations.tsx` — kayıt kapalıyken insanları içeri al

Ön kayıt (pre-registration) açıkken yeni hesaplar adminin onayını bekler. Bu sekme isteyenleri listeler.

#### `Words`, `Status`, `Request`, `Answer`
`Request` şunlara sahiptir: `id`, `email`, `displayName`, `method` (`"email"` ya da `"google"`), `status`, `createdAt`, `decidedAt`. `Answer`, plan isteklerindekiyle aynı biçimdedir.

#### `PreRegistrations({ adminPath, words, language, open })`
`PlanRequests` ile aynı desen: `open` false ise `words.off` gösterir; sayfalı `load` (`/api/admin/pre-registrations` adresinden tüm `0..upTo` sayfaları); sayılı bir durum anahtarı; iskelet, boş metin, liste, "more" düğmesi.

- `decide(request, decision)`: `{ id, decision }` ile POST `/api/admin/pre-registrations/decide`; başarısızlıkta `words.errors[error]` gösterir (ya da İngilizce "Couldn't do that. Try again."), ağ hatasında "Can't reach the server..." gösterir; her iki durumda da yeniden yükler.
- Her satır bir avatar, ad (görünen ad yoksa e-posta), e-posta, tarihler, yöntem (Google ya da e-posta) ve düğmeleri gösterir: Approve (onaylandıktan sonra gizlenir; reddedilmiş olanda etiket "let in"dir) ve Reject (yalnızca bekleyende). Yani reddedilmiş bir istek daha sonra yine içeri alınabilir.

Yükleme hatası metni ve iki yedek yalnızca İngilizcedir ve çevrilmemiştir. Çağıranlar: `tab === "pre-registrations"` iken `AdminPanel`, `open` değeri `settings.preRegistration`'dan gelir. CSS modülü `plan-requests.tsx` tarafından da ödünç alınır.

### `Ansekai/frontend/src/app/[admin]/revenue.tsx` — Paddle ile alınan para

Paddle ödeme sağlayıcısıdır. Bu kart geliri ve ön ödemeli bakiyeyi gösterir. Operations sekmesinde `Operations`'ın üstünde durur.

#### Tipler
`Kind`, `"plan" | "overage" | "balance" | "other"` değerlerinden biridir (bir ödemenin ne için olduğu). `Sum`, `{ currency, payments, grossCents, feeCents, earningsCents, refundedCents }`'dir. `Revenue` şunlara sahiptir: `environment` (`"sandbox"` ya da `"production"`), `since`, `total` ve `month` (kind başına `Sum` listeleri), `expected` (`renewalsCents`, `usageCents`) ve `balance` (`addedCents`, `spentCents`, `refundedCents`, `heldCents`, `accounts`, `giftCents`). Sonuncusu ödeme olmadan verilendir, varsa kendi satırında durur. `kinds`, türlerin sabit sırasıdır.

#### `Revenue({ adminPath, words, language })`
`/api/admin/revenue`'yu bir kez çeker. Başarısız olursa ya da hâlâ yükleniyorsa hiçbir şey çizmez (hata metni yok). `fetch`'in `.catch`'i yoktur, bu yüzden ağ hatası yakalanmamış bir promise reddine (unhandled promise rejection) dönüşür ve kart gizli kalır. İç yardımcılar:

- `money(cents, currency)`: cent'ler 100'e bölünüp biçimlendirilir; boş para birimi USD olur.
- `table(period)`: satırları oluşturur (para birimi başına, kind başına bir satır). Büyük "net" sayı yalnızca USD satırlarını (ya da para birimi olmayan satırları) sayar: `earningsCents - refundedCents`. Diğer para birimleri tabloda görünür ama büyük sayıda görünmez. Satır yoksa `none` metnini gösterir; aksi halde her satır için ödeme sayısıyla birlikte Gross, Refunded, Net tablosunu gösterir.

Ekran: bir başlık, ortam sandbox ise "sandbox" rozeti, iki panel (bu ay, "expected" yenilemeler ve kullanımla birlikte; ve toplam, since tarihiyle) ve bir bakiye bloğu: tutulan (held) tutar, sonra eklenen, harcanan, verilen (kod `balance.refundedCents`'i "given" olarak okur) ve hesap sayısı. `feeCents` tipin parçasıdır ama gösterilmez. Çağıran: `tab === "operations"` iken `AdminPanel`.

### `Ansekai/frontend/src/app/[admin]/admin-mail.tsx` — oyunların mailleri için bizim adreslerimiz

Bir oyun oyuncularına bu sunucunun bir domain'inin altındaki bir addan yazabilir, örneğin `moonfall@your-games.domain`. Mailler main ve Amazon SES üzerinden gider, bkz. [maillerin 3. bölümü](../backend-game-mail/part-3.md). Admin bu sekmede bu adresleri açar, neyin geri döndüğünü görür ve kimin daha fazla gönderebileceğine karar verir. Bütün geliştiriciler tek bir domain'in iyi adını paylaşır, bu yüzden sayfanın asıl işi derdi erken fark ettirmektir.

Sayfa tek bir cevaptır, `GET /api/admin/mail?page=`. Her değişiklik `/api/admin/mail/<route>` adresine POST eder ve sayfanın tamamını geri alır.

#### `Words`, `MailRequest`, `Sender`, `View`, `Asked` (tipler)
`View` cevabın kendisidir:

| Alan | Anlamı |
|---|---|
| `configured`, `region`, `domain` | `deploy/ses.sh`'in ayarları var mı ve hangileri |
| `on`, `checkedAt`, `checking`, `check` | anahtar, son iyi kontrol, süren bir kontrol olup olmadığı ve en yenisinin nereye kadar geldiği |
| `account`, `trouble` | Amazon'un bizden günde ve saniyede kaç mail aldığı, kaç tane gönderdiğimiz, hesabımız için kullandığı söz ve hesapta ya da domain'de neyin yanlış olduğu |
| `week` | yedi günde gönderilen, geri dönen ve spam denen |
| `holdTexts`, `holdUnproven`, `strangersOff`, `deaf` | şu an bekleyenler: kodun mailleri, yeni adreslere giden kodlar (bizim ya da Amazon'un yüzünden) ve kuyruktan haber gelmemesi |
| `requests` | günde daha fazla mail isteyenler (`MailRequest`) |
| `senders`, `more` | adresi olanlar, sayfa başına 50 |
| `promised` | bütün gönderenlerin planlarının ve sayılarının söylediği günlük maillerin toplamı |

`Sender` tek bir geliştiricidir: adları, günlük mail sayısı, bir admin'in verdiği sayı (`limit`) ya da null, planı, bugünü, haftası, durdurulup durdurulmadığı ve sebebi. `Asked` açık olan sorudur: kapatmak, durdurmak ya da bir adı geri almak.

#### `askEvery`, `liftCommand(region, tenant)`
`askEvery`, bir kontrol sürerken iki bakış arasındaki 2 saniyedir. `liftCommand`, Amazon bir tenant'ı durdurduktan sonra onu yeniden gönderten bir `aws` komutunun metnidir. Sunucunun anahtarının buna hakkı yoktur, bu yüzden sayfa komutu yalnızca gösterir.

#### `AdminMail({ adminPath, words, language })`
State: `view`, `senders` (şimdiye kadarki sayfalar birleşik), `page`, `busy`, `problem`, `said` (iyi bir haber), `asked`, `mailbox` (alttaki alan).

- `load(upTo)`: tek bir sayfayı çeker. İlki gönderenlerin yerine geçer, sonrakiler eklenir, her geliştirici bir kez.
- İki effect: biri istenen sayfayı yükler. Diğeri `checking` true iken 2 saniyede bir yeniden bakar. Bir bakış başarısız olursa eldeki sayfayla devam eder, yani kaybolan tek bir cevap izlemeyi bitirmez.
- `change(route, body, done)`: POST eder, bir reddi `words.errors` ile söze çevirir, yoksa yeni sayfayı alır ve gönderenlerin başına döner.
- `confirm()`: açık sorunun istediğini yapar.

Ekran, yukarıdan aşağıya:

1. Ayarlar yokken yalnızca onların nasıl yapılacağını söyleyen bir kart.
2. Anahtar. Yalnızca iyi bir kontrolden sonra açılır, kapatmadan önce sorar. Altında yanlış giden her şey kendi satırında durur. Bütün oyunlarda çok fazla mail geri döndüyse "Baktım, devam etsin" sayımı o andan yeniden başlatır. Amazon yeni adreslere kod gönderen tenant'ı durdurduysa (`strangersOff`) bir kutu bunu söyler ve `liftCommand`'ın `strangers` için komutunu gösterir.
3. Kontrol: "Şimdi kontrol et" ve üç adımı: Amazon mailleri alır, geri dönüş gelir, şikâyet gelir. Her gün kendiliğinden tekrarlanır.
4. Hesabımızın son 24 saati bir çubukla ve haftanın sayıları. Geri dönenler yüzde 3'ten, spam denenler binde 1'den başlayarak kırmızı olur. Yanlarında bütün gönderenlerin birlikte günde kaç mail gönderebileceği durur.
5. "Daha fazlasını isteyenler", yalnızca isteyen varsa (`RequestRow`).
6. "Mail atanlar" (`SenderRow`) ve "Daha fazla göster".
7. "Bir adresi yeniden aç": geri dönmüş ya da bir maile spam demiş bir adres yeniden mail alır. Artık davet istemeyen biri davetsiz kalır.

#### `planName(id)`, `RequestRow(...)` (özel)
Tek bir istek: günde kaç tane, kim, hangi planda, ne zamandan beri ve ne için. Sayı bir alanda durur ve "Ver"den önce değiştirilebilir. "Reddet" hemen olur. Geliştirici iki durumda da bir mail alır.

#### `SenderRow(...)` (özel)
Tek bir geliştirici, katlanmış. Açılınca haftası, neden durdurulduğu, adresleri ve günlük bir sayı görünür. "Planınkine dön" sayıyı kaldırır. "Durdur" oyunlarının bütün maillerini tutar, "Devam etsin" bunu bitirir. Amazon'un durdurmasında düğme yoktur, `liftCommand`'ın komutu ve kopyalama düğmesi vardır. Bir adresin yanındaki çarpı adı geri alır: oyunu onu kaybeder ve bir daha kimse alamaz.

Çağıran: `tab === "mail"` iken `AdminPanel`.

### İnce sekme sayfaları (`page.tsx`)

Hepsi aynı biçimde server bileşenleridir, şu sırayla: `title: "Admin · Ansekai"` ve `robots: { index: false, follow: false }` içeren metadata (arama motorları bunu indekslememeli); `params.admin`'i okuyan, `@/lib/site-fetch` içinden `adminState(admin, cookieString, x-ansekai-client header)` çağıran ve hiçbir şey dönmezse `notFound()` çağıran iç async `Admin` fonksiyonu; ve `Admin`'i `<Suspense fallback={null}>` içine saran bir varsayılan dışa aktarım olan `AdminPage`. `PageProps<"/[admin]/...">` tipi, Next.js'in ürettiği route tipidir. `x-ansekai-client` başlığı, proxy'nin koyduğu istemcinin gerçek adresini taşır (belirsiz: nasıl kullanıldığı `adminState` içindedir).

Bu sayfaların hepsi `state.secondStep` değerini de kontrol eder. `false` ise (adminin henüz ikinci adımı yok) her sekme sayfası `next/navigation` içinden `redirect(`/${admin}`)` çağırır ve kök `page.tsx` paneli değil `<SecondStepGate adminPath language />` döndürür. `network/page.tsx` aynı kontrolü kendi `adminState` cevabında yapar.

| Dosya | `AdminPanel`'e geçirilen sekme |
|---|---|
| `[admin]/page.tsx` | `site` |
| `[admin]/docs/page.tsx` | `docs` |
| `[admin]/incidents/page.tsx` | `incidents` |
| `[admin]/jams/page.tsx` | `jams` |
| `[admin]/landing/page.tsx` | `landing` |
| `[admin]/mail/page.tsx` | `mail` |
| `[admin]/network/page.tsx` | `network` |
| `[admin]/observe/page.tsx` | `observe` |
| `[admin]/operations/page.tsx` | `operations` |
| `[admin]/plan-requests/page.tsx` | `plan-requests` |
| `[admin]/pre-registrations/page.tsx` | `pre-registrations` |
| `[admin]/setup/page.tsx` | `setup` |
| `[admin]/stats/page.tsx` | `stats` |
| `[admin]/users/page.tsx` | `users` |

Tek fark `network/page.tsx`'tedir: `adminState` ile paralel olarak (`Promise.all`) ayrıca `adminNetwork(admin, cookie, client)` çağırır, ikisinden biri boşsa `notFound()` çağırır ve `network`'ü `AdminPanel`'e prop olarak geçirir. Kök `page.tsx`, `../admin-panel`'i `./admin-panel` olarak içe aktarır; diğerleri `../admin-panel` kullanır.

### CSS modülleri (bu klasörde, yukarıdaki dosyalar tarafından kullanılır)

- `docs-editor.module.css`: docs listesinin, tam ekran editörün, çubuğunun, bölmelerinin, yan kartlarının ve yeni sayfa diyaloğunun düzeni.
- `incidents.module.css`: olaylar için kartlar, satırlar, rozetler ve düğmeler; `operations.tsx` tarafından da yeniden kullanılır.
- `plan-requests.module.css`: plan isteklerinin liste öğeleri ve hediye formu.
- `pre-registrations.module.css`: başlık, satırlar, yöntem etiketi, onayla/reddet düğmeleri, "more" düğmesi ve not; `plan-requests.tsx` ve `admin-mail.tsx` tarafından da ödünç alınır.
- `revenue.module.css`: gelir kartı, paneller, tablo, rozet ve bakiye bloğu.
- `admin-mail.module.css`: adımlarıyla kontrol, çubuk ve sayılar, Mail sayfasının listeleri ve kopyalanacak komut.
- `admin.module.css`: ortak admin stilleri (burada `game-picker.tsx` ve `operations.tsx` içindeki banner tarafından kullanılır); bölüm 1'e aittir.
- `admin-hero.module.css`: `admin-hero.tsx`'in sahne listesi, önizlemeleri ve formu; bölüm 1'e aittir.

`incidents.module.css`, `.kind[data-kind="outage"|"maintenance"|"notice"]` renklerini tanımlar; `operations.tsx` bunları "behind" ve "up to date" rozetleri için de kullanır. `plan-requests.tsx` ayrıca oyun panosu sayfa klasöründeki `game.module.css`'i ödünç alır. (belirsiz: CSS içeriğinin geri kalanı bu bölüm için okunmadı.)

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `X-Ansekai-Admin` başlığı | admin yolu | Her admin API çağrısında gönderilir |
| docs yedek URL'si | `http://localhost:3001` | `docsUrl` boşsa kullanılır |
| doc başlık / slug / section en çok | 120 / 80 / 60 | Girdi `maxLength`; `slugOf` da 80'de keser |
| incident başlık / gövde / bölge en çok | 120 / 4000 / 80 | Girdi `maxLength` |
| listing ad / url / github / sürüm en çok | 100 / 500 / 200 / 40 | Girdi `maxLength` |
| sunucu ad / provider / region / adres / panel URL / AWS region / notlar en çok | 100 / 60 / 60 / 200 / 500 / 30 / 2000 | Girdi `maxLength` |
| para birimi uzunluğu | 3, büyük harfe çevrilir | Sunucu para birimi girdisi |
| hediye ayları | 1 ile 120, varsayılan 1 | Plan isteği hediye formunda sıkıştırılır |
| `choices` | `solo` dışındaki tüm planlar | Hediye edilebilen planlar |
| iskelet satırları | 3 | İstekler yüklenirken yer tutucular |
| `kinds` (mağazalar) | npm, godot_assetlib, godot_store, unity | Mağaza türleri |
| incident türleri | outage, maintenance, notice | Olay türleri |
| incident nedenleri | `""`, `region_down`, `stopped` | Olayı kimin açtığı |
| istek durumları | pending, approved, rejected | Her iki istek listesi için |
| `askEvery` (mail) | 2 sn | Bir kontrol sürerken iki bakış arasında |
| günlük mail | en çok 10.000.000 | Mail sayfasının alanlarının kabul ettiği. Sunucu ayrıca planın üstünde olmayan ve Amazon'un bizden aldığından büyük bir sayıyı reddeder |

## Isıran şeyler

- Her fetch için `X-Ansekai-Admin` gerekir. Unutmak hata cevabı verir. Yeni her çağrıda aynı başlığı kullanın.
- Sayfalı listeler (`PlanRequests`, `PreRegistrations`) her değişiklikte 0'dan şu anki sayfaya kadar her sayfayı yeniden yükler. Çok sayfada bu çok sayıda istek demektir.
- Gizli/otomatik olaylar: sunucunun açtığı olaylar kind, region ve zamanları kilitler. Bunların düzenlenmesine izin vermeyin, yoksa sunucu üzerine yazabilir (belirsiz: sunucu davranışı).
- Silme ve kaldırma düğmeleri (incidents, listings, servers, plan isteği reddi, ön kayıt reddi) onay sormadan hemen çalışır. Yalnızca docs silme ve çıkma `ConfirmDialog` kullanır, Mail sayfasında da kapatmak, durdurmak ve bir adı geri almak. Sonuncusu geri alınamaz.
- Mail sayfasındaki bir değişiklik gönderenlerin ilk sayfasını geri getirir. Oraya bir liste ekleyen onu her route'un cevabına koymalıdır, onu `post_routes.cpp` içindeki `admin_page` yazar.
- Birkaç hata yedeği sabit kodlanmış İngilizcedir. Diğer metinler sözlükten gelir, bu yüzden yeni metin eklerken iki dili de ekleyin.
- `Revenue` her başarısızlıkta `null` döner, yani kart sessizce kaybolur.
- `Revenue` içindeki "net" toplam yalnızca USD'yi sayar; diğer para birimleri yalnızca tablodadır.
- `GamePicker` oyunları isme göre karşılaştırır.
- `DocsEditor` içindeki editör `<html>` öğesine `overflow: hidden` koyar ve effect temizliğinde geri yükler. Temizliği kaldırmayın, yoksa sayfa kaydırılamaz kalır.
- Markdown önizlemesi için `dangerouslySetInnerHTML` kullanılır; `renderMarkdown`'ı güvenli tutun.
- Gelir için para değerleri cent'tir; sunucular ve AWS maliyetleri için düz tutarlardır. Karıştırmayın.
- Her `page.tsx`, eksik state için `notFound()`'u korumalıdır; proxy'den sonraki ikinci duvardır.

## Nasıl değiştirilir

1. Kendi bileşeniyle yeni bir admin sekmesi ekleyin: `docs/page.tsx`'i kopyalayıp `tab="docs"`'u kendi sekme adınızla değiştirerek `[admin]/<name>/page.tsx` yazın; `X-Ansekai-Admin` kullanarak `/api/admin/<name>` adresinden yükleyen bir client bileşeniyle `<name>.tsx` oluşturun; metinleri `Dictionary["admin"]` altına ekleyin (`@/lib/i18n` içinde, iki dilde); ve `admin-panel.tsx` içinde `{tab === "<name>" && <Component ... />}` olarak çizin, sekmeyi oradaki sekme listesine de ekleyin (bölüm 1). `/api/admin` altındaki sunucu route'u da var olmalıdır.
2. Yeni bir incident türü ekleyin: `incidents.tsx` içinde `Kind`'ı ve `["outage", "maintenance", "notice"]` listesini genişletin, etiketi `words.kinds` içine ekleyin, `incidents.module.css` içine `data-kind` için bir stil ekleyin ve sunucunun izin verdiği türleri değiştirin.
3. Operations'a yeni bir mağaza türü ekleyin: `operations.tsx` içinde `Kind`'a ve `kinds`'a ekleyin, `words.kinds[...]` ve `words.urlExamples[...]` metinlerini ekleyin ve sunucu denetleyicisine (checker) bunu öğretin.
4. Bir sunucu girdisine alan ekleyin: `operations.tsx` içinde `Server`, `ServerDraft` ve `emptyServer`'ı genişletin, sunucular formuna bir girdi ekleyin, liste öğesinde gösterin ve sunucu route'unu güncelleyin.
5. Gelire yeni bir para birimi/tür ekleyin: `revenue.tsx` içinde `Kind` ve `kinds` ile `words.kinds`'ı genişletin; sunucu bu anahtarı `total` ve `month` içinde döndürmelidir.
