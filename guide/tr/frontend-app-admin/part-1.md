# frontend-app-admin — 1. bölüm: yönetim paneli ve kurulum kartları

## Bu bölüm nedir

Ansekai, oyunlar için bir backend'dir (arka uç). Gizli bir yönetim alanı olan bir web sitesi vardır. Bu modül, web sitesinin yönetim alanıdır. React ile yazılmıştır (Next.js, "use client" bileşenleri). Klasör `Ansekai/frontend/src/app/[admin]` yoludur. `[admin]` adı dinamik bir rota parçasıdır (dynamic route segment): gerçek URL öneki, kurulumda seçilen gizli bir "admin path"tir (kodda `adminPath` olarak geçer). Yönetim ekranlarının yaptığı her istek bu yolu `X-Ansekai-Admin` başlığında (header) taşır; böylece sunucu, çağıranın gizli yolu bildiğini kontrol edebilir.

Bu bölümde (chunk 0) on iki dosya var: yan menüyü ve tüm sekmeleri çizen büyük kabuk `admin-panel.tsx`, kabuğun gösterdiği on küçük "kart" ve bir yardımcı (`video-file.ts`). Kartlar: uyarılar (alerts), yönetici e-postası, açılış sayfasının başlığının arkasındaki videolar, yasal bilgiler, metrik grafikleri, ödemeler, rollout (sürümün node'lara kademeli dağıtımı), sunucular (katılım kodları, veritabanları, ScyllaDB girişi), ikinci adım güvenliği (second-factor) ve ikinci adım kapısı. Klasörün geri kalan dosyaları (docs editörü, incidents, operations, revenue, ön kayıtlar, plan istekleri, oyun seçici, CSS, `page.tsx` dosyaları) 2. bölümdedir. Admin tarafının nasıl açıldığı, kritik bir değişikliğin kodlarını nasıl istediği ve Planlar sayfası [3. bölümdedir](part-3.md).

Burada kullanılan proje terimleri. **main** = hesapları ve ayarları tutan tek sunucu. **node** = main'in ağına katılan ve oyun odalarını çalıştıran ek sunucu. **network** / **member** (ağ / üye) = main artı node'lar; her sunucu bir "member"dır. **room** (oda) = bir oyunun çalışan tek bir maçı. **Paddle** = sitenin planları üzerinden sattığı ödeme şirketi. **landing** = sitenin herkese açık ön sayfası. **plan** = abonelik seviyesi (solo ücretsizdir; diğerleri ücretlidir, örneğin studio). **Tsunagi** = sunucuların altındaki io_uring ağ motoru. Bu bölüm yalnızca `/api/admin/...` altındaki HTTP rotalarıyla konuşur; Tsunagi'ye doğrudan hiç dokunmaz.

## Baştan sona nasıl çalışır

```
browser opens /<adminPath>/<tab>
   |
   v
<tab>/page.tsx -> AdminPage (server component, part 3) loads AdminState (and NetworkState for "network")
   |   locked -> UnlockScreen (part 3), no second step yet -> SecondStepGate
   v
<AdminPanel state tab network>            admin-panel.tsx, inside AdminCalls and PlansContext (part 3)
   |-- side menu (SideMenu) -> links to every tab
   |-- tab "site"    : switches + docs URL + heartbeat URL  -> POST /api/admin/settings
   |-- tab "setup"   : AdminEmail, AdminSecurity, AdminAlerts, AdminPayments, AdminLegal,
   |                   then language/access/region/name card -> POST /api/admin/setup
   |-- tab "landing" : AdminHero (videos behind the headline)  -> POST /api/admin/hero/upload, /api/admin/hero
   |                   section editor (Field tree)            -> POST /api/admin/content
   |-- tab "network" : Network (AddServer, transport, members + DatabasePills, ServerUseCard, shared keys, ScyllaLogin) + AdminRollout
   |-- tab "users"   : Users (list, hold, gift, cancel plan)
   |-- tab "plans"   : Plans (part 3)
   |-- tab "observe" : Observe (numbers, polled every 5 s)
   |-- tab "stats"   : AdminMetrics (graphs, polled every 60 s)
   |-- other tabs    : components from part 2
```

Her kart göründüğünde kendi verisini okur (bir `useEffect` içinde) ve `useState` içinde tutar. Her istek `admin-calls.tsx` içindeki `useAdmin()` üzerinden gider ([3. bölüm](part-3.md#admin-callstsx--admin-tarafındaki-her-değişiklik)); o, yolu ekler ve sunucu isteyince kodları sorar. Gizli bilgiler (Telegram token'ı, Discord webhook'u, ödeme anahtarları) yalnızca yazılır, asla geri gösterilmez. Sunucu yeni durumla cevap verir ve kart kendi kopyasını bununla değiştirir.

Tüm kartlardaki ortak desen: `const admin = useAdmin()`; okuma `await admin.get(path)`, değişiklik `await admin.post(path, body)`'dir. İkisi de `X-Ansekai-Admin` başlığını taşır, hiç önbelleğe alınmaz ve hiç hata fırlatmaz: `ok` işe yarayıp yaramadığını, 0 durumu kimsenin cevap vermediğini, `cancelled` adminin kod sorusunu kapattığını söyler; o zaman kart hiçbir şey söylemez. Verisi henüz gelmeyen ya da hiç gelmeyen kart ortadan kaybolmaz, `WaitingCard` gösterir. `role="status"` (sorunlarda `role="alert"`) taşıyan bir durum satırı sonucu ekran okuyuculara duyurur, onu `forms.tsx` içindeki `Said` çizer.

Her etiketin metni `dictionaries[language].admin` sözlüğünden (dosya `@/lib/i18n`) gelir ve `words` olarak geçirilir. Her kartta `type Words = (typeof dictionaries)["en"]["admin"]` vardır. Diller en ve tr'dir.

## Dosyalar

### `Ansekai/frontend/src/app/[admin]/admin-alerts.tsx` — sunucu sorunlarının nereye gönderileceği (e-posta, Telegram, Discord)

Bir form kartı. Main sunucuları izler ve "sorunlar" bulur (örneğin ölü bir node). Bu kart, bir sorunun nerede bildirileceğini seçer: adminlerin e-postası, bir Telegram sohbeti, bir Discord kanalı. En üstte mevcut sorunları listeler. Gizli bilgiler yalnızca yazılabilir: girişler `type="password"` tipindedir, boş başlar ve boş alan "saklanan değeri koru" demektir.

"setup" sekmesinde `AdminPanel` tarafından çizilir.

#### `type Words`
İngilizce admin sözlüğü tipinin takma adı (alias).

#### `type Alerts`
Sunucunun döndürdüğü şekil: `email` (bool, e-posta uyarıları açık), `telegram` (bool, bir Telegram token'ı saklı), `telegramChat` (string, sohbet id'si, tam gösterilir), `discord` (bool, bir webhook saklı), `problems` (`{ title, detail }` listesi).

#### `AdminAlerts({ words })`
Bileşen. State: `alerts` (sunucunun son cevabı, yüklenene kadar null), `missing` (yükleme başarısız oldu), `email` (bir `SwitchRow`), `token`, `chat`, `webhook` (girişler), `status` (düğmelerin yanındaki metin), `problem` (durum bir hata mı), `arrived` (son denemeden çıkan). `alerts` yüklenene kadar bir `WaitingCard` çizer; yükleme başarısız olursa kart bunu söyler.
- Mount'ta (`useEffect`, `admin`'e bağlı): `GET /api/admin/alerts`. Başarılı olursa `alerts`, `email` anahtarı ve `chat` girişi doldurulur.
- `change(body)` (iç yardımcı): `/api/admin/alerts` adresine POST eder, bu kritik bir değişikliktir. Başarıda cevabı saklar ve "saved" gösterir. Başarısızlıkta sunucu hata kodunu bir metne eşler: `invalid_telegram_token`, `invalid_telegram_chat`, `invalid_discord_webhook`, aksi halde genel bir "failed"; ve `problem` işaretlenir. Kapatılan soru hiçbir şey söylemez. İşe yarayıp yaramadığını döndürür; yaramadıysa yazılanlar kalır.
- `save(event)`: form gönderimi. `{ email, telegramChat }` oluşturur; token girişi boş değilse `telegramToken`, webhook girişi boş değilse `discordWebhook` ekler ve başarıdan sonra iki gizli girişi temizler.
- `removeButton(field)`: `telegramToken` veya `discordWebhook` için `{ [field]: "" }` gönderen küçük bir düğme (boş string, bir gizli bilgiyi silme yoludur).
- `test()`: `{}` ile POST `/api/admin/alerts/test`. Sunucu `sent: { email, telegram, discord }` bool'larıyla cevap verir. Kart her kanal için ulaşıp ulaşmadığını söyleyen bir `Tag` gösterir. Hiçbir şey ayarlı değilse "none" metni gösterilir.
Kaldır düğmeleri yalnızca bir gizli bilgi saklıyken görünür (`alerts.telegram` / `alerts.discord`). Uç durum: gizli giriş alanlarının placeholder'ı, gizli bilgi varsa "set" der.

### `Ansekai/frontend/src/app/[admin]/admin-email.tsx` — adminin kendi e-postası, e-postayla gelen kodla değiştirilir

İki export var. İlk kart, adminin e-postasını iki adımda değiştirir (yeni e-posta, parola ve uygulamadaki kod yazılır, sonra e-postayla gelen, harf ve rakamlardan oluşan 8 karakterlik kod yazılır). İkincisi, adminin hiç e-postası yokken diğer her sekmede duran aynı karttır (eski kurulumlar admini e-postasız oluşturuyordu): kritik değişiklikler e-postayla onaylanır, o yüzden öncesinde hiçbiri çalışmaz.

#### `type Words`
İngilizce admin sözlüğü tipi.

#### `useAdminEmail()`, `EmailCard({ words, language, email, onChanged })` (özel)
Hook bir kez `GET /api/auth/me` sorar ve `email` (`null` = henüz bilinmiyor, `""` = yok), `failed` ve `setEmail` döndürür. `EmailCard` kartın kendisidir. Sunucu hata kodlarını metne çevirmek için `dictionaries[language].setup.errors` kullanır (kurulum sihirbazının kullandığı tablonun aynısı). State: `typed` (yeni e-posta), `password`, `secondStep` (bir authenticator uygulaması var mı, `GET /api/admin/second-factor`'dan), `second` (onun altı rakamı), `ticket` (birinci adımdan sonra sunucunun verdiği opak id; ayarlı olduğu sürece kod formu gösterilir), `code`, `pending`, `message`.
- `post(path, body)`: `pending` ayarlar, mesajı temizler ve `admin.post` ile gönderir. Başarısızlık `errors[error]` ya da genel başarısız metnini gösterir ve `null` döndürür. Başarıda ayrıştırılmış cevabı döndürür.
- `send(event)`: birinci adım. `{ email: typed, password, second }` ile POST `/api/account/email`; `second` yalnızca uygulama varken gider. Parola zorunludur; böylece çalınmış tek başına bir oturum hesabı başka bir gelen kutusuna taşıyamaz. Uygulama, admin tarafının kodları bu gelen kutusuna gittiği için istenir. `answer.code` varsa `answer.code.ticket` saklanır, parola ve kod temizlenir ve "code sent to {email}" gösterilir.
- `confirm(event)`: ikinci adım. `{ ticket, code }` ile POST `/api/account/email/code`; kod yazıldığı gibi gider: sunucu küçük harfi, boşluğu ve tireyi de kabul eder. `answer.email` varsa `onChanged` çağrılır, ticket bırakılır ve "saved" gösterilir. Sunucu bununla admin tarafını kilitler, sonraki değişiklik onu yeniden açtırır.
Kod girişi: `autoComplete="one-time-code"`, `autoCapitalize="characters"`, yazım denetimi yok, pattern `[0-9A-Za-z \-]{8,10}`, `maxLength` 10. E-posta girişinin `maxLength` değeri 254, parolanın 128'dir.

#### `AdminEmail({ words, language })`, `AdminEmailMissing({ words, language })`
İlki "setup" sekmesinde durur, e-posta bilinene kadar bir `WaitingCard` ile. İkincisi `EmailCard`'ı yalnızca çağrı başarılıysa ve kullanıcının e-postası yoksa gösterir. Bir e-posta kaydedildikten sonra da kalır ve işe yaradığını söyler. `AdminPanel` bunu "setup" dışındaki her sekmede çizer. `/api/auth/me` başarısız olursa gizli kalır.

### `Ansekai/frontend/src/app/[admin]/admin-hero.tsx`: açılış sayfasının başlığının arkasındaki videolar

Landing sekmesinin en üstündeki kart. İlk ekranın bütün sahnelerini gösterir: siteyle gelenleri ve yöneticinin eklediklerini. Yönetici hangilerinin gösterileceğini, hangi sırayla geleceklerini, sıradakinin bu sırayı mı izleyeceğini yoksa rastgele mi olacağını belirler ve yenilerini ekler. Sahnenin ne olduğu ve ziyaretçinin birini nasıl aldığı `lib/hero.ts` içindedir ([lib, bölüm 1](../frontend-lib/part-1.md)). Stiller: `admin-hero.module.css` ve `admin.module.css`.

İki şey ayrı ayrı kaydedilir: dosyalar, video listeye eklenince sunucuya gider; liste, yönetici kaydet düğmesine basınca gider. O ana kadar hiçbir ziyaretçi bunlardan bir şey görmez.

#### `type Words`, `type Draft`, `emptyDraft`, `mostScenes`, `blankId`
`Draft`, henüz listede olmayan bir videodur: `wide` ve `tall` (bir `ReadVideo` ya da null), `words` (açık ya da koyu), `focus` ve iki dilde `alt`. `mostScenes` 20'dir, sunucu daha fazlasını almaz. `blankId`, hâlâ bu tarayıcıda olan dosyaların yerine geçer, böylece `sceneToShow` bir taslağı da çizebilir.

#### `Preview({ scene, words, content })`
Sahnenin resminin üstünde açılış sayfasının başlığı ve metni; bilgisayarda ve telefonda, ziyaretçinin göreceği yerde ve renkte. Dikey bir video yoksa telefon yatay resmin bir parçasını gösterir. `content`, düzenlenen dilin hero bölümüdür.

#### `Settings({ scene, words, tall, onChange })`
Eklenen bir sahnede ayarlanabilenler: İngilizce ve Türkçe ne gösterdiği (300'er harf, videoyu göremeyenlere okunur), açık ya da koyu yazı ve telefonda nerenin görünür kalacağı (soldan yüzde 0 ile 100 arası). Sonuncusu yalnızca dikey video yokken vardır.

#### `PickVideo({ label, video, tall, words, onPick, onProblem })`
Gizli bir dosya girişi (`video/mp4`, `video/webm`) olan bir düğme. Dosyayı `readVideo`'ya verir, sonra adını, piksel ve MB olarak boyutunu gösterir. `onProblem`, dosyada neyin yanlış olduğunun adını alır.

#### `AdminHero({ words, language, content })`
State: `order` (`turn` ya da `random`), `scenes` (yüklenene kadar null), `open` (ayarları gösterilen sahne), `draft`, `sent` (yoldaki dosyaların yüzdesi), `changed`, `saving`, `problem`, `saved`, `removing` (onay penceresini bekleyen sahne) ve `fresh`: yeni eklenen sahnelerin bu tarayıcıdan alınan resimleri, çünkü sunucu onları liste kaydedilmeden kimseye vermez.

- Yükleme: `GET /api/admin/hero`, sonra `lib/hero.ts` içindeki `savedScenes(hero)`; bu, kaydedilen listede olmayan site sahnelerini ekler.
- `change(next)`, `patch(id, part)`, `move(index, by)`: ekrandaki listeyi değiştirir ve kaydedilmemiş olarak işaretler.
- `insert()`: iki dilden birinde bir metin ister. Dosyaları `useAdmin().upload` ile art arda `POST /api/admin/hero/upload?kind=picture|video` adresine `application/octet-stream` olarak gönderir, resimleri videolarından önce, ve bütün baytların yüzdesini gösterir. Yeni sahne kendi id'si olarak resminin id'sini alır; bu başka kimsede olmayan bir addır. Listenin sonunda, gösterilir halde durur.
- `save()`: `{ order, scenes }` ile `POST /api/admin/hero`; cevap listenin yerine geçer.
- Çizim: kaydet düğmesiyle başlık, bir durum satırı, sırayla ile rastgele arasında seçim, liste ve yeni video formu. Bir satırda küçük bir resim, ad (ya da ne gösterdiği), siteyle mi geldiği yoksa eklendiği mi, yukarı ve aşağı düğmeleri, düzenle ve gösterilip gösterilmediği için bir anahtar (`role="switch"`) vardır. Açık bir satır `Preview`'u gösterir; eklenen bir sahnede ayrıca `Settings` ve `ConfirmDialog` açan bir sil düğmesi bulunur.
- Gösterilen son sahne gizlenemez ve silinemez, kart bunun yerine bunu söyler (`nothing_shown`). Sunucu da böyle bir listeyi reddeder.
- Silinen sahne listeden hemen, dosyaları liste kaydedilince gider. Sitenin kendi sahneleri gizlenebilir, silinemez.
- Hatalar: sunucunun ve `readVideo`'nun sözcükleri `words.hero.errors` anahtarlarıdır; bilinmeyen biri `words.failed` gösterir.

#### `Chevron({ down })`
İki taşıma düğmesinin küçük oku.

### `Ansekai/frontend/src/app/[admin]/admin-legal.tsx` — bu site üzerinden kimin sattığı

Satıcıyı adlandıran dört alanlı bir form: ad, adres, ülke, e-posta. Şartlar (terms), gizlilik (privacy) ve iade (refund) sayfaları bunları kullanır ve Paddle satışa izin vermeden önce bunları kontrol eder. Alanların altında, `@/lib/legal` içindeki `legalPaths` değerinden yasal sayfalara bağlantılar vardır (yeni sekmede açılır).

#### `type Words`
İngilizce admin sözlüğü tipi.

#### `AdminLegal({ words, initial })`
`initial`, sunucu sayfasının yüklediği `Legal` nesnesidir (`state.legal ?? {}`). State: `legal` (düzenlenen kopya), `status` (`""`, `saving`, `saved`, `failed`).
- `save(event)`: tüm `legal` nesnesini JSON olarak POST `/api/admin/legal`'e gönderir, bu kritik bir değişikliktir. Cevap ok ise `saved`, değilse `failed` ayarlar, kapatılan bir sorudan sonra hiçbir şey. `legal` değerini sunucu cevabıyla değiştirmez.
- `field(key, label, hint, max, type)` (iç çizim yardımcısı): etiketli bir giriş, adresin kendi `<textarea>`'sı vardır. Değer `legal[key] ?? ""`, `maxLength` ise `max`'tir. Sınırlar: ad 200, adres 500, ülke 80, e-posta 254 (`type="email"`).
Kaydet düğmesi kayıt sırasında devre dışıdır. Uzun metni yalnızca HTML uzunluk sınırları durdurur; bunun ötesindeki doğrulama sunucudadır (belirsiz: tam sunucu kuralları bu dosyada yok).

### `Ansekai/frontend/src/app/[admin]/admin-metrics.tsx` — tek bir sunucunun grafikleri

"stats" sekmesi. Ağdaki bir sunucu için altı özet kutusu ve on üç çizgi grafik gösterir. Veri, iki gün için dakikada bir nokta ve üç ay için saatte bir noktadır (dosyadaki yorum; kararı sunucu verir, dosya yalnızca `series.resolution` değerini okur).

#### `type Words`
İngilizce admin sözlüğü tipi.

#### `kRanges`
`["1h","24h","7d","30d","90d"]`, aralık seçicinin düğmeleri. `MetricRange` tipi `@/lib/metrics` içinden gelir.

#### `AdminMetrics({ words, language })`
State: `range` (varsayılan `24h`), `node` (`""` "bu sunucu" demektir), `nodes` (seçici için adlar), `series` (`MetricSeries`: `points`, saniye cinsinden `span`, saniye cinsinden `resolution`), `failed`.
- Effect (`admin`, `range`, `node`'a bağlı): `GET /api/admin/metrics?range=..&node=..`. Cevap `{ node, nodes, series }` şeklindedir. `setInterval` ile her 60 000 ms'de yeniden yüklenir. Yerel bir `active` bayrağı, effect temizlendikten sonra geç gelen cevapların state ayarlamasını engeller. Hatalar `failed` ayarlar, başarı bunu temizler.
- Çizim sırasında hesaplanan yardımcılar: `amount = count(language)` (sayı biçimlendirici), `per` (`resolution >= 3600` ise "per hour" kelimeleri, değilse "per minute"), `sum(key)`, tüm noktalar üzerinden `peak(key)` ve `last` (en yeni nokta).
- `tiles`: Requests (toplam, artı hata yüzdesi), p95 latency (son değer, artı maksimum), Connections (son, maks), Rooms (son, artı oda oyuncuları), CPU (son, maks), Memory (son, artı disk yüzdesi). İlk cevaptan önce değer "–" gösterir.
- `chart(title, lines, format)`: bir `MetricChart` döndüren iç yardımcı. `span` ve `resolution` değerlerini milisaniyeye çevirerek (varsayılanlar 86 400 s ve 60 s), dili ve "empty" metnini geçirir.
On üç grafik ve nokta anahtarları: requests (`requests`, `errors`), latency (`p50`, `p95`, `p99`), connections, rooms (`rooms`, `roomPlayers`), room traffic (`roomSent`, `roomReceived`; `bytes` ile biçimlendirilir), late ticks (`lateTicks`), tick time (`tickP95`), CPU (`cpu`), memory (`memory`), queries (`queries`, `queryFailed`), query time (`queryMs`), runs (`runs`, `runErrors`), disk (`disk`). "Tick", bir odanın oyun döngüsünün tek bir adımıdır; geç tick (late tick), süresini aşarak çalışan tick'tir. "Runs", plugin çalıştırmalarıdır (belirsiz: bu dosya bir run'ın ne olduğunu söylemez; sözlük anahtarı `metricsRuns`'tır).
Node seçici (`Select`) yalnızca `nodes.length > 1` iken görünür. Listenin ilk node'u `""` değerini (bu sunucu) alır, diğerleri adlarını kullanır. Her çizgideki `slot`, renk yuvasını seçer (1, 2, 3 veya "one").

### `Ansekai/frontend/src/app/[admin]/admin-panel.tsx` — tüm yönetim alanının kabuğu

En büyük dosya. `AdminPanel`'i (export edilir, klasördeki her `page.tsx` tarafından kullanılır) ve beş özel parçayı tanımlar: `AccountActions` (sağ tık menüsü), `Field` (landing içeriği için genel editör), `Network` (network sekmesi), `Users` (users sekmesi) ve `Observe` (observe sekmesi). Landing içerik editörünü de satır içinde barındırır.

Dikkate değer import'lar: CSS modülleri `admin.module.css` (`styles`), `../dashboard/dashboard.module.css` (`panel`, oyuncu paneliyle paylaşılan sayfa çerçevesi) ve `../dashboard/games/[gameId]/game.module.css` (`game`, listeler, istatistikler, sayfalayıcı (pager) ve satır menüleri için yeniden kullanılır). `DashboardNav`, `SignOutButton`, `Logo`, `SideMenu`, `Segmented`, `SwitchRow`, `ConfirmDialog`, `MoreIcon`, `Arrow` bileşenlerini yeniden kullanır.

#### `type Tab`
On beş sekmenin birleşimi (union): setup, site, landing, docs, network, users, plans, pre-registrations, plan-requests, mail, jams, incidents, operations, observe, stats. Her `page.tsx` kendi değerini geçirir.

#### `type Observed`
`/api/admin/observe` şekli: `server` (ad, rol, bölge, yazılım sürümü, `format`, saniye cinsinden çalışma süresi), `games` (sayılar: active, pending, deleted, purged, held, homeNotTold), `accounts` (total, suspended, banned), `scylla` (enabled, connected, lastShared; ScyllaDB kullanım ve loglar için çoğaltılmış (replicated) veritabanıdır), `members` (her biri ad, rol, bölge, self, status, software, games ve diğer sunucular için isteğe bağlı `calls`: total, failed, averageMs, inFlight, leftAlone, lastFailure ile). `format`, veri biçiminin sürüm numarasıdır; `homeNotTold` içindeki "home", bir oyunun home'u olan node'dur (belirsiz: bu dosya "home"u tanımlamaz; etiket `notTold`'dur).

#### `type Account`
Kullanıcı listesinin bir satırı: id, email, displayName, username, plan, isAdmin, createdAt, status (`active|suspended|banned`), statusUntil (ISO ya da null = süresiz), statusReason, games, deletedGames, `gift` (`{plan, endsAt}` ya da null).

#### `type AccountMenu`
`{ account, x, y }`: bağlam menüsünün hangi hesap için olduğu ve imlecin nerede olduğu.

#### `menuEdge` = 8
Bağlam menüsünü pencere içinde tutan piksel cinsinden kenar boşluğu.

#### `AccountActions({ menu, words, onClose, onGift, onCancelPlan, onHold, onLift })`
Bir kullanıcı satırının sağ tık / "more" menüsü. Konum: `useLayoutEffect` kutuyu ölçer, `left`/`top` değerlerini `menuEdge` ile pencere boyutu eksi kutu arasında sınırlar ve ilk düğmeye odaklanır. Kapatma: `useEffect`, `pointerdown` (kutunun dışında), `scroll` (capture), `resize` ve `Escape` için window dinleyicileri ekler; temizlemede kaldırılırlar. Öğeler: Gift plan (her zaman); Cancel plan (yalnızca `account.plan !== "solo"` ise, kırmızı); Copy id (`navigator.clipboard.writeText`, hatalar yutulur); Suspend ve Ban (yalnızca hesap admin değilse ve aktifse); Lift (yalnızca hesap askıdaysa, yani status `active` değilse). Her tıklama önce `onClose()`, sonra eylemi çağırır. Bir admin bu menüden asla askıya alınamaz ya da yasaklanamaz.

#### `type UserPage`
`{ users, total, perPage, cameFrom?, stats? }`, `/api/admin/users` cevabı. `cameFrom`: en çok hesabı olan bağlantı etiketleri, `{ from, accounts }`. `stats`: accounts, held, newThisWeek, games.

#### `holdDays` = `[1, 7, 30, null]`
Bir askının ne kadar süreceği seçenekleri; `null` süresiz demektir.

#### `previewOf(value)`
Bir bölümün içindeki ilk boş olmayan metni döndürür (string'in kendisi; dizinin ilk elemanı; nesnenin ilk boş olmayan değeri, önce derinlik). Kapalı bir landing bölümünde tek satırlık önizleme göstermek için kullanılır. Hiçbiri yoksa `""` döndürür. Not: bir boolean `""` döndürür ve `null` tip tarafından beklenmez (string ve dizi olmayan değerler için nesne dalına girilir).

#### `type Words`, `type Json`
`Words`, `Dictionary["admin"]`'dir. `Json`, `string | boolean | Json[] | {[key]: Json}` şeklindedir: landing içeriğinin şekli; editör bunu genel bir ağaç olarak ele alır.

#### `labelOf(words, key)`
Bir alan adının etiketi: varsa `words.fields[key]`, yoksa anahtarın büyük harflerden bölünüp ilk harfi büyütülmüş hali (`heroTitle` "Hero Title" olur).

#### `blank(sample)`
Bir değerin aynı şekle sahip boş bir kopyasını yapar: string'ler `""` olur, boolean'lar kalır, diziler `[]` olur, nesneler anahtar anahtar özyinelemeli (recursive) kopyalanır. Admin bir listede "+ add"e bastığında kullanılır: yeni satır ilk satırın şeklini kopyalar.

#### `Field({ name, value, words, onChange })`
Özyinelemeli editör. Boolean hiçbir şey çizmez (görünürlük bölüm anahtarıyla yönetilir), `plans` listesi de: planların kartlarının kendi parçası vardır (`PlanCards`, [3. bölüm](part-3.md#plan-cardstsx--açılış-sayfasındaki-kartların-metinleri)). String bir `<input>` çizer; 70 karakterden uzunsa ya da satır sonu içeriyorsa `wide` stiliyle `<textarea rows=3>` çizer. `games` adlı dizi `GamePicker` (2. bölüm) çizer: landing'in oyun listesi serbest metinden değil, bu sunucunun gerçek oyunlarından gelmelidir. Diğer her dizi, her öğesinin kendi `Field`'ı ve "×" kaldırma düğmesi olan, artı "+ add" içeren bir fieldset çizer. Nesne bir grup çizer, her anahtar için bir `Field`. Tüm değişiklikler değişmezdir (immutable): yeni bir dizi/nesne oluşturulur ve `onChange`'e geçirilir. Uç durum: ilk öğesi olmayan liste örnek olarak `""` kullanır, yani yeni satır bir string olur.

#### `Network({ network, words, language })`
"network" sekmesi. State: `network` (sunucu durumunun yenilenen kopyası), `now`, `note`, `asking` (hangi onay diyaloğunun açık olduğu: remove, forget, end, renew, games), `switching` (yeni oyun anahtarı yolda olan sunucu) ve `useDatabases`'ten gelen `databases` ile `again`.
- Effect: her 3000 ms'de `GET /api/admin/network` (gossip her saniye değişir, bu yüzden birkaç saniyede bir sorar). Başarıda `network` ve `now` değiştirilir; hatada son cevap korunur.
- `ago(time)`: `Intl.RelativeTimeFormat` ile göreli zaman ("3 minutes ago"); 60'ın altında saniye, 3600'ün altında dakika, aksi halde saat.
- `endUpdate(name, deadline)`: POST `/api/admin/network/update` `{ name, deadline }`. Güncellenen bir node odalarına bir son tarihe kadar bitmelerini söyler; admin son tarihi yalnızca yaklaştırabilir (koddaki yorum). İki düğme bunu kullanır: "end in an hour" (deadline = now + 3 600 000 ms, yalnızca mevcut son tarih bir saatten uzaksa gösterilir) ve "end now" (onaylı, deadline = now). Başarısızlık bir not ayarlar.
- `remove(name, forget)`: POST `/api/admin/network/remove` `{ name, forget }`. "Remove" bir node'u kalıcı olarak çıkarır: adıyla asla geri dönmez ve diğerleri onun asla görmediği yeni anahtarlar alır. "Forget" aynısını yapar ama adı yeni bir kurulum için boş bırakır. İkisi de kritiktir, bir katılım kodunu geri almak dışında buradaki her şey gibi. Başarıda üye yerel listeden düşürülür ve bir not forgotten / removed / removed with N games der. Sunucu `member_has_games` cevabı verirse, bir not forget'i kaç oyunun engellediğini söyler. Diğer başarısızlıklar: genel failed notu.
- `pickTransport(transport)`: iyimser güncelleme (optimistic update). Yeni değeri ayarlar, POST `/api/admin/network/transport` `{ transport }` gönderir ve herhangi bir hatada eski değeri geri koyar; failed notuyla, admin soruyu kapattıysa notsuz. Transport'lar: `tcp`, `quic`, `http`; üyelerin birbirini nasıl çağırdığını belirtirler (main seçer, node'lar uyar). Her radyo düğmesi ayrıca, `network.transports` sayı içeriyorsa çağrı sayılarını, ortalama süreyi (`average(micros)` µs ya da ms biçimlendirir) ve geri dönüşleri (fallback, `fellBack`) gösterir.
- `takeGames(name, takes)`: POST `/api/admin/network/games` `{ name, takes }`, kritik. Satırının sonundaki sunucu anahtarı: açmak hemen gider, kapatmak önce sorar. O diyaloğun satırlarını `stopPoints(name)` yapar: orada yaşayan oyunlar sürer, ve bölgenin yeni oyunları o zaman nerede açılır, hangi sunucularda ya da hiçbir yerde.
- `average(micros)`: 1000 µs ya da daha fazlası için `"1.5 ms"`, aksi halde `"N µs"`.
- `renew()`: bir onay diyaloğundan sonra POST `/api/admin/network/renew`: her sunucu yeni bir gossip anahtarı ve sürümler için yeni bir anahtar alır. Bir not gösterir, `words.renewed` ya da genel failed notu.
- Çizim: `<AddServer>`, transport kartı, `network.format < network.newestFormat` olduğunda `protocol[1]` değeri daha eski olan üyeleri listeleyen bir "behind" banner'ı, hiçbir sunucu yeni oyun kabul etmediğinde bir banner, üye listesi (bölge, orada kaç oyunun yaşadığı, "this server", katılma tarihi, yazılım sürümü, son duyulma, `<DatabasePills>`, ölü sorun etiketi, imzasız uyarısı, güncelleme bilgisi, durum rozeti, rol rozeti, end hour / end now / forget / remove düğmeleri; forget ve remove sunucunun kendisi için gizlidir; bölgesinin hiçbir sunucusu yeni oyun kabul etmiyorsa bir satır; ve anahtar), `<ServerUseCard>`, ortak anahtarlar kartı (yalnızca birden fazla üye varken), `<ScyllaLogin>`, sonra `<AdminRollout>`, sonra bekleyen `asking` için `ConfirmDialog`.
Dikkat: bir katılım kodu yalnızca onu yapan cevapta bulunur (`AddServer`); 3 saniyelik yenileme açık kodların listesini getirir, bir kodu asla.

#### `Users({ words, language })`
"users" sekmesi: dört istatistik kutusu, bir arama kutusu, hesapların geldiği bağlantılar (birine basınca o bağlantının hesapları listelenir), sayfalanmış bir liste ve iki diyalog (hold ve gift).
- State: `search`, `page`, `list`, `version` (değiştiğinde listenin yeniden yüklenmesini sağlayan sayaç), `holding`, `days` (varsayılan 7), `reason`, `failed`, `cancelFailed`, `gifting`, `giftPlanId` (hesabın planının bir üstündeki), `giftAmount` (1), `giftUnit` (`month`/`year`), `giftProblem`, `menu` ve iki `<dialog>` ref'i.
- `openMenu(event, account)`: tarayıcının varsayılan menüsünü durdurur ve `AccountActions`'ı imlecin olduğu yerde açar. Bir satırda sağ tıkla ve "more" düğmesiyle kullanılır.
- Effect (`admin, search, page, version`'a bağlı): 200 ms debounce'tan sonra `GET /api/admin/users?search=..&page=..`; her değişiklikte bir `AbortController` eski isteği iptal eder.
- `change(account, status, holdFor, why)`: POST `/api/admin/users/hold` `{ userId, status, days, reason }`. Askıya almak, yasaklamak (gün sayısı ya da süresiz için `null` ile) ve kaldırmak (`active`, `null`, `""`) için kullanılır. Başarıda diyaloğu kapatır ve `version`'ı artırır.
- `giftPlan(account)`: POST `/api/admin/users/gift` `{ userId, plan, months }`; months, birim year ise miktar çarpı 12'dir. `not_above` hatası "gift must be above the current plan" gösterir; başka her şey genel bir gift başarısızlığı gösterir. Hediye kendiliğinden biter.
- `cancelPlan(account)`: `window.confirm` sorar (metni hesabı `displayName` ile, ad yoksa e-postayla adlandırır), sonra POST `/api/admin/users/cancel-plan` `{ userId }`. Yorum der ki: hediyeler biter, abonelik hemen iptal edilir, ücretsiz planın üstündeki oyunlar durdurulur. Başarısızlıkta `cancelFailed` ayarlanır ve `version` artırılır (başarısızlıktan sonra bile, yeniden okumak için); kapatılan soru hiçbir şeyi değiştirmez.
- `startGift(account)`: hediye formunu sıfırlar ve diyaloğu `showModal()` ile açar.
- `startHold(account, status)`: hold formunu sıfırlar (suspend varsayılanı 7 gün, ban varsayılanı süresiz) ve kendi diyaloğunu açar.
- Türetilenler: "shown X to Y of Z" satırı için `pages`, `first`, `last`.
- Satır: `toneOf(name)` ile avatar rengi, ad, admin etiketi, e-posta ya da kullanıcı adı, katılma tarihi, hediye bitiş notu, hold notu (tarihe kadar ya da süresiz, artı sebep), oyun sayısı (silinen oyunlar için tooltip), `usePlans()`'ten plan adı, durum hapı (pill), menü düğmesi. Hediyenin planı `useGivable()` üstünde bir `PlanChoice`'tur: satılsın ya da satılmasın, silinmemiş her ücretli plan. Miktar 1..120 ay ya da 1..10 yıla sıkıştırılır. Sebep girişinin `maxLength` değeri 300'dür.

#### `Observe({ words, language })`
"observe" sekmesi: salt okunur sayılar. `GET /api/admin/observe` hemen ve her 5000 ms'de (bir `active` bayrağıyla). İlk cevaba kadar `null` döndürür. Kartlar: bu sunucu (sürüm, rol, bölge, "N min" ya da "H h M min" olarak çalışma süresi, veri biçimi), oyun sayıları, hesap sayıları, Scylla (bağlı mı değil mi, son paylaşım zamanı ya da "off"). Sonra bölge, oyun sayısı, sürüm ve diğer sunucular için şunları içeren bir üye listesi: çağrı toplamı / başarısız / ortalama ms ya da "no calls" ve `leftAlone` sıfırın üzerindeyse kırmızı bir not (bir node'un yalnız bırakıldığı saniyeler; belirsiz: tam anlamı sunucu kodunda). Buradaki `ago` yalnızca dakikaya kadar gider. `numbers(pairs)`, `<b>value</b> label` span'larını çizen küçük bir yardımcıdır.

#### `AdminPanel({ state, tab, network })`
Export edilen kabuk. `state`, `@/lib/site-fetch` içindeki `AdminState`'tir; `network` yalnızca network sayfasında verilir. Yalnızca özel `Panel`'i `AdminCalls` (gizli yol, her değişiklik ve kod diyaloğu) ve `PlansContext` (`state.plans`, yaşayan her plan) ile sarar. Aşağıdaki her şey `Panel`'dir.
- State: `settings` (public, landing, signIn, signUp, unlimited, preRegistration, docsUrl, heartbeatUrl, language), `stored` (dil başına kaydedilmiş landing içeriği), `editing` (düzenlenen dil), `content` (editörün çalışma kopyası, `editableContent(language, state.content, plans)`'ten: `landingContent`, planların kartlarında yalnızca adminin gerçekten yazdığı metinlerle), `open` (genişletilmiş landing bölümü), `server` (region, name), `status` (`saving|saved|failed|null`), `problem`. `words`, seçilen `settings.language`'i izler.
- `post(path, body)`: `/api/admin/<path>` adresine `admin.post`, `status` ayarlar, true/false döndürür. `settings` (site sekmesi) ve `content` (landing sekmesi) için kullanılır.
- `lock()`: POST `/api/admin/lock`, sonra bütün sayfa yeniden yüklenir. Menünün sonundaki "Kilitle" onu çağırır; `state.gate` admin tarafının kod istediğini söylediği sürece oradadır.
- `switchLanguage(language)`: landing'in hangi dilinin düzenlendiğini değiştirir ve `content`'i `stored`'dan yeniden yükler.
- `changeSection(id, value)`: `content` içinde bir bölümü değiştirir ve `status`'u temizler.
- `saveSetup()`: language, public, landing, region, name ile POST `/api/admin/setup`. Admin hesabına dokunulmaz. Sunucu `words.setupErrors` içinde bilinen bir hata koduyla cevap verirse o metin gösterilir.
- `saveContent()`: yalnızca varsayılanlardan farklı olanı saklar: dil anahtarı altında `changedFrom(defaultContent[editing], content) ?? {}`, sonra POST `/api/admin/content` `{ content: next }`; başarıda `stored` güncellenir.
- Çizim: başlık (`Logo`, `DashboardNav`, `SignOutButton`), iki gruplu `SideMenu` (site, setup, landing, docs; sonra network, users, plans, pre-registrations, plan-requests, mail, jams, incidents, operations, observe, stats), `tab`'a göre tek bir haritadan bir başlık ve açıklama (lead; Planlar sayfasının kendi başlığı vardır), e-postası olmayan adminin e-posta kartı (setup dışındaki her sekme), `StoresBehind` (operations dışındaki her sekme) ve ardından sekme gövdesi:
  - docs: `DocsEditor`; pre-registrations: `PreRegistrations`; plan-requests: `PlanRequests` (açık bayrağı `state.planRequests`'ten); mail: `AdminMail`; jams: `Jams` (bkz. [frontend-jams](../frontend-jams/part-1.md#adminin-sayfası)); incidents: `Incidents`; operations: `Revenue` ve `Operations`; plans: `Plans` ([3. bölüm](part-3.md#planstsx--planlar-sayfası)); users: `Users`; observe: `Observe`; stats: `AdminMetrics` (`Jams`, `Plans` ve son üçü dışında hepsi 2. bölümden).
  - setup: `AdminEmail`, `AdminSecurity`, `AdminAlerts`, `AdminPayments`, `AdminLegal`, sonra dil, erişim (yerel ya da herkese açık), landing anahtarı, bölge (`maxLength` 40), sunucu adı (`state.nameLocked` ise devre dışı), rol metni, kaydet içeren bir kart.
  - network: `Network`.
  - site: `signIn`, `signUp`, `preRegistration`, `unlimited` anahtarları; `docsUrl` ve `heartbeatUrl` girişleri (ikisi de `type=url`, `maxLength` 300, değişimde kırpılır (trim)); admin path'i `/<adminPath>` olarak gösterir; kaydet tüm `settings`'i `/api/admin/settings`'e gönderir.
  - landing: `settings.landing` kapalıysa bir not; değilse düzenlenen dilin hero bölümüyle `AdminHero`, sonra dil anahtarı, kaydet ve `sectionOrder` sıralı listesi. Her bölümün bir genişletici (önizleme), bir görünürlük anahtarı (`role="switch"`) ve açıkken bir `Field` ağacı, fiyatlarda ayrıca `PlanCards`, ve görünürlüğü koruyup varsayılan metni geri yükleyen bir sıfırla düğmesi vardır.
Çağıran: `admin-page.tsx` içindeki `AdminPage`, klasördeki her `page.tsx` için.
Dikkat: başlık ve açıklama, her `Tab` için bir anahtarı olan tek bir haritadadır; TypeScript bunlar olmadan yeni bir sekmeyi reddeder.

### `Ansekai/frontend/src/app/[admin]/admin-payments.tsx` — Paddle aç/kapa, sandbox ya da production

#### `type Words`, `type Payments`, `type Move`
`Payments`: `environment` (`sandbox` ya da `production`), `enabled`, `note`, `requests`, `sandbox`/`production` (orada bir şey satılabilir mi: anahtarlar ayarlı ve satıştaki bir planın fiyatı var), `adminEmail` (adminin e-postası var mı). `Move`; `sandbox`, `production`, `on` ya da `off`'tur.

#### `AdminPayments({ words })`
Setup sekmesindeki kart. `GET /api/admin/payments` cevap verene kadar bir `WaitingCard` çizer. Her değişiklik `/api/admin/payments`'a POST edilir. Ödemeleri yalnızca e-postası olan bir admin taşıyabilir ve o e-postaya haber verilir (koddaki yorum). Fiyat kodları ve denemeler planlara aittir: bağlantılı bir satır Planlar sayfasına götürür ([3. bölüm](part-3.md#planstsx--planlar-sayfası)).
- `move(to)`: `on`/`off` için `{ enabled }`, `sandbox`/`production` için `{ environment }` gönderir, ikisi de kritiktir. Başarıda state'i değiştirir ve turned/moved der. Hatalar: `payments_not_configured`, aksi halde failed. `pending` ve diyaloğu her zaman temizler.
- `saveNote()`: POST `{ note }` (kırpılmış, en fazla 500). Not, ödemeler duraklatılmışken ziyaretçilere gösterilir (varsayılan metin `@/lib/billing` içindeki `pausedNote`'tur, placeholder olarak kullanılır).
- `openRequests(requests)`: "plan requests"in iyimser anahtarı (insanların elle plan istediği form, 2. bölümdeki `PlanRequests`). Ödemeler açıkken de kapalıyken de çalışır, bu yüzden admin e-postası gerekmez. Hatada geri alınır. Ne bu ne de not kritiktir.
- Çizim: her ortam için bir `Tag`; neyin çalıştığını söyleyen bir satır, yanında "turn on/off" düğmesi (admin e-postası yoksa ya da kapalıyken çalışan ortamda satılacak bir şey yoksa devre dışı) ve diğer ortama geçme düğmesi (e-posta yoksa ya da orada satılacak bir şey yoksa devre dışı); uyarılar; Planlar sayfasını söyleyen satır; ödeme bağlantılarının adresi (bu sitenin `/pay` adresi, Paddle'daki varsayılan ödeme bağlantısı) ve kopyalama düğmesi; plan-requests anahtarı; not textarea'sı; ve `asking` için bir `ConfirmDialog`.
Dikkat: dört hareketin hepsi (turn on, turn off, go live, use sandbox) önce bir `ConfirmDialog` açar; yalnızca onayda `move` çağrılır ve kod diyaloğu ondan sonra gelir.

### `Ansekai/frontend/src/app/[admin]/admin-rollout.tsx` — imzalı bir sürümü node'lara kademeli dağıtmak

#### `type RolloutMember`, `type Rollout`
Member: name, `state` (waiting, asked, done, failed, skipped...), `progress`, `message`, `askedAt`, `finishedAt`, `software`, `status`, `update` (`{deadline, rooms}` ya da null). Rollout: `sequence`, `version`, `state` (running, paused, failed, diğerleri), `wave` (aynı anda kaç node), `canaryMinutes` (ilk node bittikten sonra diğerlerinden önce beklenecek süre), `startedAt`, `finishedAt`, `members`.

#### `AdminRollout({ words, language })`
Main bir sürümü imzaladığında bu sürüm node'lara kendiliğinden gider. Bu kart onu gösterir ve admine duraklatma, sürdürme, başarısız bir node'u yeniden deneme, bir node'u atlama ve wave boyutu ile canary süresini değiştirme imkânı verir. State: `rollout` (`undefined` = yüklenmedi, `null` = yok), `wave`, `canary` (string'ler), `status`, `now`.
- Effect: `GET /api/admin/network/rollout` şimdi ve her 3000 ms'de. `wave` ve `canary` girişleri yalnızca boşsa doldurulur (`current || ...`), böylece adminin yazdığı üzerine yazılmaz.
- `change(body)`: bir `action` (`settings`, `pause`, `resume`, `retry`, `skip`) ile POST `/api/admin/network/rollout`, her biri kritiktir. Cevapta `rollout` varsa true döndürür ve `rollout`'u değiştirir; yoksa failed gösterir ve false döndürür.
- `save(event)`: `change({ action: "settings", wave, canaryMinutes })`, sonra "saved". Girişler: wave 1..50, canary 0..10080 dakika.
- `time(value)`: kısa yerel tarih ve saat.
- Çizim: yüklenirken `null` döndürür. Rollout yoksa yalnızca açıklama. Aksi halde: sürüm satırı (version, sequence, state, başlangıç zamanı ve canary beklemesi sürerken "others start at..."), ayar formu (yalnızca state running, paused ya da failed ise; failed iken pause/resume gizli) ve state, ilerleme (yalnızca `asked` için), bitiş zamanı (yalnızca `done` için), software, message, güncelleme bilgisi (yalnızca `asked` için), retry (failed üyeler) ve skip (waiting, asked ya da failed) ile üye listesi; retry ve skip yalnızca rollout running, paused ya da failed iken görünür. "others start at..." metni yalnızca state `running` iken ve bir üye hâlâ `waiting` iken gösterilir.
`othersAt` = biten üyelerin en erken `finishedAt` değeri artı canary dakikaları. Uç durum: biten üye yoksa boş listenin `Math.min` değeri Infinity'dir ve `Number.isFinite` bunu 0'a çevirir.
`admin-panel.tsx` içindeki `Network` tarafından kullanılır.

### `Ansekai/frontend/src/app/[admin]/admin-office.tsx` — geri yüklemeden sonra

Ağ sekmesinin "Geri yüklemeden sonra" kartı. Hiç kopyadan gelmemiş bir main'de hiçbir şey çizmez.

#### `OfficeCard({ words, language })`
`GET /api/admin/network/office`'i hemen ve 10 sn'de bir okur. Her parça için bir satır: durumu, neden beklediği (`words.office.problems` ya da Paddle'ın sözleri) ve satırları (`words.office.lines`, `kind`'a göre; sayfanın bilmediği çizilmez). `apart`, iki sunucunun iki farklı şekilde bildiği hesapları `theirs` ve `ours` ile gösterir; bir sunucunun beşten fazlası hepsi için tek bir düğme alır. `change(body)` bir `action` gönderir; `charge`, `send`, `ours` ve `theirs` kritik işlerdir. "Ücretleri şimdi al" yalnızca Paddle'a sorulduktan sonra, "Bunu kaldır" yalnızca bekleyen bir şey yokken görünür.

### `Ansekai/frontend/src/app/[admin]/admin-use.tsx` — hesapların sunucularda ne kullandığı

Ağ sekmesindeki "Hesapların sunuculardaki kullanımı" kartı. Onu `admin-panel.tsx` içindeki `Network` çizer ve her üyenin sürümünü verir.

#### `ServerUseCard({ software, words, language })`
Hemen ve her 15 s'de `GET /api/admin/network/usage` okur, biri başarısız olunca son cevap kalır. Yalnız bir sunucuda, bekleyen bir şey ve planını aşan kimse yoksa hiçbir şey çizmez. Üç kısım:
- Bekleyen (`apart`): sunucu, hesap, dolarıyla ay ya da büyüklük, ne zamandan beri ve iki düğme. `decide(row, through)`, görünen dolarla `/api/admin/network/usage/decide` adresine POST eder, kritik bir eylemdir. `use_changed` o zamandan beri çok büyüdüğünü, 404 artık beklemediğini söyler.
- Main'i üzerinden paylaşan bir ağda sunucular. `stateOf(server)` tek cümledir: bu sunucu, ne zamandan beri sayıldığı ve ne zamana kadar her şeyi söylediği, henüz sayılmadığı ya da başka bir sürümde olduğu için sayılmadığı ve güncellenmesi gerektiği.
- Bütün sunucularda birlikte planının verdiğinden fazlasını saklayanlar (`over`), en çok yüz, neyin nerede durduğuyla.

### `Ansekai/frontend/src/app/[admin]/admin-servers.tsx` — katılım kodları, her sunucunun veritabanları ve ScyllaDB girişi

Ağ sekmesinin sunucularla ilgili parçaları. Onları `admin-panel.tsx` içindeki `Network` çizer.

#### `DatabaseState` ve `Databases` tipleri
`DatabaseState`: `postgres` ve `scylla` (true, false, ya da kullanılmıyor veya bilinmiyor için null) ve `scyllaProblem`; sunucu cevap vermediği ya da bundan önceki bir sürümü çalıştırdığı için kimse bilmiyorken tamamı null'dur. `Databases`: `members` (ada göre bir durum) ve `scylla` (`configured`, `user`, `passwordSet`).

#### `useDatabases()`
Bir hook. Hemen ve her 15 s'de `GET /api/admin/network/databases`; biri başarısız olunca son cevap kalır. `databases` (başta null) ve hemen soran `again()` döndürür.

#### `DatabasePills({ state, words })`
Bir üyenin yanında PostgreSQL ve ScyllaDB için iki etiket: bağlı, bağlı değil ya da kullanılmıyor (renk için `data-state` `good`, `bad`, `off`). Null bir durumda bilinmediklerini söyleyen bir metin, ilk cevaptan önce hiçbir şey. ScyllaDB'nin sorunu altta durur: uzaktayken kümenin en son söylediği ya da "bağlı" yazısının yanında son yazılan girişin kabul edilmediği.

#### `Rests({ member, state, words, language, onLifted })`
Kodu bu sunucuda dinlenen her oyun ya da hesap için veritabanlarının altında bir satır, dinlenmenin bittiği zaman ve bir düğmeyle. `lift(rest)`: `/api/admin/network/lift` adresine `{ member, game, account }` POST eder, sonra `onLifted` durumu yeniden sorar.

#### `AddServer({ invites, words, language })`
"Sunucu ekle" kartı. İsteğe bağlı bir adres (en çok 253 harf) alan bir form.
- `make(server, again)`: POST `/api/admin/network/invite` `{ name }`. Kodu bir kopyala düğmesiyle ve ne zamana kadar çalıştığıyla gösterir; kod yalnızca bu cevaptadır. Bir hata `words.codeErrors` üzerinden, yoksa genel failed metniyle gösterilir. Alınmış bir ad için (`taken`) "Yeniden katılıyor"un ne yaptığını yazar ve onu sunar: aynı çağrı `again: true` ile; onayı eski anahtarların biteceğini söyler.
- `takeBack(id)`: POST `/api/admin/network/uninvite` `{ id }`. Satır listeden hemen çıkar (`gone`) ve ekrandaki kod kapanır.
- Liste, `invites` içindeki açık kodları gösterir: kimin için ve ne zamana kadar.

#### `ScyllaLogin({ databases, words, onSaved })`
Girişin kartı. `useDatabases`'in ilk cevabından önce hiçbir şey çizmez. Kullanıcı ve şifre, her biri en çok 200 harf; şifre alanı boştur, bir şifre saklanırken içinde noktalar durur ve boş bir alan onu korur. Boş bir kullanıcı girişi kaldırır. Bu sunucunun env dosyasında küme yoksa metin bunu söyler.
- `save(event)`: POST `/api/admin/network/scylla` `{ user, password }`. Başarıda şifre alanı boşalır ve 2.5 s sonra `onSaved` çalışır: sunucular yeniden giriş yapar, bir an sonra nasıl gittiğini söyleyebilirler.

### `Ansekai/frontend/src/app/[admin]/admin-security.tsx` — admin girişi için ikinci adım (authenticator uygulaması)

#### `type State`
`{ enabled, recoveryLeft }`.

#### `AdminSecurity({ words, onEnabled })`
Setup'taki kart. Mount'ta `GET /api/admin/second-factor`. State: `state`, `missing`, `setup` (kayıt sırasında `{ secret, uri }`), `codes` (yeni kurtarma kodları), `code`, `password`, `status`, `problem`. Yüklenene kadar bir `WaitingCard` çizer.
- `post(route, body)`: POST `/api/admin/second-factor<route>`. Hata kodları metne eşlenir: `wrong_code`, `too_many_tries`, `wrong_password`, `too_many_logins`. Başarıda status ve code temizlenir ve cevap döndürülür; başarısızlıkta `null` döndürür.
- `start(event)`: parolayla (önce yeniden kontrol edilir) POST `/start`. `secret` ve `uri` gelirse QR adımını gösterir ve parolayı temizler.
- `submit(event, route)`: `{ code }` ile POST `/confirm`, ya da `/disable` veya `/recovery`. Bu ikisi kritiktir: her şeyi [3. bölümdeki](part-3.md#confirm-changetsx--kritik-bir-değişiklikten-önceki-soru) diyalog sorar, kart kendisi kod istemez. Yalnızca kapısı olmayan bir sunucuda (`admin.gate` false) bir kod alanı vardır ve `{ code }` gönderir. `/disable` için diyalog bir kurtarma kodunu da kabul eder. Başarıda `/confirm`'in kodu kullanılmış olarak hatırlanır (`spendCode`), `state` güncellenir, QR adımından çıkılır ve cevapta `recoveryCodes` varsa gösterilir. Kapı varken adım kapatılınca sayfa yeniden yüklenir: artık her sayfa onu yeniden kurmaya götürür. Cevap `enabled` diyorsa isteğe bağlı `onEnabled` prop'unu da çağırır (ikinci adım kapısı bunu kullanır).
- `codeField` ve `statusLine` (iç çizim değerleri, fonksiyon değil): kurulumun ve kapısı olmayan bir sunucuda iki düğmenin tek kullanımlık kod girişi (`autoComplete="one-time-code"`, `maxLength` 24, zorunlu; bir kurtarma kodu da sığar) ve düğmelerin yanındaki sonuç (`Said`).
- Çizim: açık ya da kapalı diyen bir `Tag`; kurtarma kodları kutusu (`navigator.clipboard?.writeText` ile kopyalama ve "I saved them" bunları bellekten temizler); kapalıyken: parola formu; kayıt sırasında: QR (`QrCode`, değer `otpauth` URI'si), açma bağlantısı, dörder karakterlik gruplar halinde secret, kod alanı; açıkken: kaç kurtarma kodu kaldığı ve iki düğme. Etkin form, `/disable` ile `/recovery` arasında gönderen düğmenin `value` özniteliğine göre karar verir.
Dikkat: kurtarma kodları yalnızca React state'inde bulunur; admin "saved"e basmadan önce kopyalamazsa kaybolurlar.

### `Ansekai/frontend/src/app/[admin]/second-step-gate.tsx` — ikinci adımı olmayan adminin gördüğü sayfa

İkinci adımı olmayan admin, admin tarafından bu sayfadan başka bir şey görmez. TOTP açılana kadar sunucu o admin için hiçbir admin route'u açmaz (`site::admin_of` 404 verir) ve `AdminPage` diğer her sekmeyi buraya yönlendirir.

#### `SecondStepGate({ adminPath, language })`
Client component. Metinlerini `dictionaries[language].admin` içinden alır. State: `enabled` (false). `words.secondRequired` (başlık) ve `words.secondRequiredText` içeren bir kart çizer, sonra `onEnabled={() => setEnabled(true)}` ile `AdminSecurity`'yi, `enabled` true olunca da `window.location.reload()` çağıran `words.secondContinue` düğmesini. Yenileme `adminState`'i yeniden sorar; artık `secondStep` true'dur, oturum kilitlidir ve `UnlockScreen` her şeyi ister. Adımı açan kod kullanılmıştır, uygulamanın bir sonraki kodu gerekir, en çok 30 saniye sonra: eskisini yeniden yazan, ne kadar kaldığını öğrenir.
Dikkat: düğme adım açılır açılmaz görünür ve yenileme henüz kopyalanmamış kurtarma kodlarını kaybettirir, önce kaydet.

### `Ansekai/frontend/src/app/[admin]/video-file.ts`: gönderilmeden önce panelin bir video hakkında öğrendikleri

İçinde React yoktur, onu yalnızca `admin-hero.tsx` kullanır.

#### `type ReadVideo`
`file` (seçildiği haliyle), `still` (ilk karesinin resmi), `preview` (o resmin bu tarayıcıdaki adresi), `width`, `height`, `sky` (bir renk) ve `words` (açık ya da koyu).

#### `mostWide` = 2560, `mostBytes` = 1.9 MB
Yapılan en geniş resim ve onun en büyük boyutu. Sunucu bir resim için 2 MB alır.

#### `picture(canvas, type, quality)`, `average(canvas, left, top, width, height)` (özel)
Promise olarak `canvas.toBlob` ve canvas'ın, boyunun oranlarıyla verilen bir parçasının ortalama rengi. Parçayı 16x16 piksele çizer ve onları toplar.

#### `readVideo(file, tall)`
Dosyayı sayfada olmayan bir `<video>` içinde açar ve bir `ReadVideo` döndürür. Mesajı sorunun adı olan bir `Error` fırlatır:

| Ad | Ne zaman |
|---|---|
| `file_too_large` | 16 MB'tan büyük |
| `unreadable` | bu tarayıcı oynatamıyor ya da 15 saniye içinde ilk karesi gelmedi |
| `upright`, `wide` | ilk video eni boyundan büyük, telefon için olan boyu eninden büyük olmalı |
| `small` | uzun kenarı 1280 pikselden küçük |
| `long` | 60 saniyeden uzun |
| `invalid_picture` | ilk kareden 1.9 MB'ın altında bir resim çıkmadı |

İlk kare resim olur. WebP olarak, WebP yazmayan bir tarayıcıda JPEG olarak yazılır; yeterince küçülene kadar önce 0.84, sonra 0.72 ve 0.6 kalitesiyle. `sky`, üstteki yüzde 12'nin ortalamasıdır. `words`, başlığın duracağı yer koyuysa (255 üzerinden 165'in altında parlaklık) `light` olur; yönetici bunu değiştirebilir. Sonda dosyanın adresi tarayıcıya geri verilir.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
| --- | --- | --- |
| `menuEdge` | 8 px | kullanıcı bağlam menüsünün pencere kenarından boşluğu |
| `holdDays` | 1, 7, 30, null | askıya alma ya da yasaklama süreleri; null = süresiz |
| `kRanges` | 1h, 24h, 7d, 30d, 90d | metrik aralıkları |
| Metrics refresh | 60 s | `AdminMetrics` yoklaması (polling) |
| Network refresh | 3 s | `Network` ve `AdminRollout` yoklaması |
| Databases refresh | 15 s | `useDatabases` yoklaması ve yeni bir ScyllaDB girişinden 2.5 s sonra |
| Observe refresh | 5 s | `Observe` yoklaması |
| Users search debounce | 200 ms | `GET /api/admin/users`'tan önce |
| End-in-an-hour | 3 600 000 ms | "end in an hour" için son tarih; düğme yalnızca son tarih daha uzaksa gösterilir |
| Gift amount | 1..120 ay ya da 1..10 yıl | girişte sıkıştırılır |
| Hold reason | 300 karakter | giriş `maxLength` |
| Landing long text | 70 karakterden uzun ya da satır sonu var | `Field`'ı textarea'ya çevirir |
| docsUrl / heartbeatUrl | 300 karakter | giriş `maxLength` |
| region | 40 karakter | setup girişi |
| Legal limits | name 200, address 500, country 80, email 254 | `AdminLegal` |
| Payments note | 500 karakter | textarea |
| Rollout wave | 1..50 | giriş |
| Rollout canary | 0..10080 dk | giriş (7 gün) |
| Code input (email) | 8-10 karakter | pattern `[0-9A-Za-z \-]{8,10}` |
| Second-factor code | 6 rakam | uygulamanınki; adımı kapatırken diyalog bir kurtarma kodunu da alır, en fazla 24 karakter |
| Başlığın arkasındaki sahneler | 20 (`mostScenes`) | o zaman yeni ekleme düğmesi kapanır |
| Video | 16 MB, 60 sn, 1280 piksel ya da üstü | `readVideo`; sunucu boyutu ve türü yeniden denetler |
| Bir videonun resmi | 2560 piksel genişlik, 1.9 MB | ilk kareden yapılır |
| Bir sahnenin metni | 300 karakter | giriş `maxLength` |
| Header | `X-Ansekai-Admin` | gizli admin path, her admin çağrısında gönderilir |

## Dikkat edilecek şeyler

- Her admin çağrısı `useAdmin()` üzerinden gider: kendi başına bir `fetch` kilitlenmiş tarafı yeniden açamaz ve kodları soramaz, sunucu ona 404 ya da 403 `confirm_required` ile cevap verir. `npm test` böyle çağrıları arar.
- `AdminHero`'nun kendi kaydet düğmesi vardır, altındaki bölüm editörününki sahneleri kaydetmez.
- Gönderilip hiçbir sahnede kaydedilmeyen bir dosya sunucuda en az bir gün kalır, sonraki bir kayıt onu götürür. Kaydetmeden sayfayı yenilemek taslağı ve listenin yeni sahnelerini kaybettirir.
- Gizli girişler (Telegram token'ı, Discord webhook'u, parola alanları) asla önceden doldurulmaz. Boş değer "koru" demektir; silmek için tam o alan için boş bir string gönderilir (`AdminAlerts` içindeki `removeButton` bunu yapar).
- `AdminPanel`, `settings.language`'i admin arayüzünün dili, `editing`'i ise landing metninin dili olarak tutar. Bunlar farklı şeylerdir.
- Landing kaydı yalnızca `defaultContent`'ten farkı saklar (`changedFrom`). Sıfırla düğmesi `visible`'ı korur ama her metni varsayılana döndürür.
- `Field` boolean'lar için hiçbir şey çizmez: görünürlük yalnızca bölüm başlığındaki anahtarla değişir.
- `useDatabases` kendi başına, 15 sn'de bir sorar: üye listesi, veritabanları hakkında bilinenden biraz daha yeni olabilir.
- İyimser güncellemeler (`pickTransport`, `openRequests`) başarısızlıkta geri alınır; sunucu cevabına dayananlar (`move`, `save`) başarısızlıkta hiçbir şeyi değiştirmez.
- `cancelPlan` tarayıcının `window.confirm`'ünü kullanır, network eylemleri ise `ConfirmDialog` kullanır.
- Yoklama (polling) effect'leri, geç gelen bir cevabın unmount sonrası state ayarlamaması için bir `active` bayrağı ya da `AbortController` kullanır. Yeni bir poller eklerken bunu kopyalayın.
- Admin e-postası olmadan kritik hiçbir şey çalışmaz, ödemeler de; bir e-posta olana kadar her sekmede `AdminEmailMissing` durur ve kritik bir değişiklik `EmailFirst`'ü açar.
- `Users` yeniden yüklemek için `version`'ı artırır.
- Bir sayfanın planları `state.plans` prop'undan gelir, asla bir state'ten değil: Next gizli sayfaları canlı tutar, eski bir listeyle devam ederlerdi. Planlar sayfası her değişiklikten sonra `router.refresh()` çağırır.
- Hold ve gift için yerel `<dialog>` öğeleri (`showModal()`/`close()`) kullanılır; formları yalnızca `holding`/`gifting` ayarlıyken çizilir.

## Nasıl değiştirilir

1. **Yeni bir admin sekmesi ekleme.** Adını `type Tab`'a ve `AdminPanel` içindeki `SideMenu` gruplarına bir menü öğesi olarak ekleyin; `@/lib/i18n` içindeki admin sözlüğüne `words.<tab>` ve `words.<tab>Text` ekleyin (en ve tr); bunları başlık haritasına ekleyin; bileşeni `{tab === "<tab>" && ...}` ile çizin; mevcut birini kopyalayarak `[admin]/<tab>/page.tsx` oluşturun (yalnızca `<AdminPage tab="<tab>">` çizer) ve adı `src/proxy.ts` içindeki `adminPages`'e ekleyin.
2. **Setup sekmesine bir kart ekleme.** `AdminAlerts` gibi `admin-<name>.tsx` oluşturun (prop `words`, mount'ta `useAdmin().get`, yüklenene kadar `WaitingCard`, değişiklikler `useAdmin().post` ile, sınıflar `forms.module.css`'ten), metinlerini sözlüğe ekleyin, `admin-panel.tsx` içinde import edin ve setup bloğuna `{tab === "setup" && <AdminName .../>}` yerleştirin. Sunucu rotası `/api/admin/<name>` var olmalı ve `backend/src/site/critical.cpp` tablosunda durmalıdır.
3. **Yeni bir uyarı kanalı ekleme.** `admin-alerts.tsx` içinde `type Alerts`'e bir alan, bir state ve bir giriş ekleyin, `save` gövdesine dahil edin, sunucu hata kodunu `change` içindeki `errors` haritasına ekleyin ve `test()` içindeki `names` haritasına ekleyin. Sunucu tarafı `sent[channel]` ile cevap vermelidir.
4. **Metrik grafiği ekleme.** Sunucu anahtarı her metrik noktasına koymalıdır. `admin-metrics.tsx` içinde ızgaraya bir `chart(title, [{ key, label, slot }], formatter)` çağrısı ve sözlük etiketini ekleyin. `@/lib/metrics` içinden bir biçimlendirici kullanın (`count`, `bytes`, `milliseconds`, `percent`).
5. **Açılış sayfasının bir sahnesine ayar ekleme.** Alanı `lib/hero.ts` içindeki `SavedScene`'e ekleyin ve `sceneOf`'ta kullanın, `admin-hero.tsx` içindeki `Settings`'e bir giriş koyun, `insert()` içinde sahneye yazın ve sunucunun onu `hero::read` içinde (`backend/src/site/hero.cpp`) tutmasını sağlayın: tanımadığı alanlar atılır.
6. **Kullanıcı bağlam menüsüne öğe ekleme.** `admin-panel.tsx` içinde `AccountActions`'a bir `onX` prop'u, `onClose()` sonra `onX(account)` çağıran `role="menuitem"` taşıyan bir düğme, `Users` içinde yeni bir `/api/admin/users/<x>` rotasına POST eden ve `version`'ı artıran bir async fonksiyon ekleyin ve `<AccountActions>` çizilen yerde prop olarak geçirin.
