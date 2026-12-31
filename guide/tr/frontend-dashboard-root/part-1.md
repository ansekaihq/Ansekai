# frontend-dashboard-root — bölüm 1: panel kabuğu, gezinme ve oyun listesi

## Bu bölüm nedir

Ansekai bir oyun backend platformudur. Oyun geliştiricisi, oyun oluşturmak ve yönetmek için bir web paneline ("dashboard") giriş yapar. Bu panel, `Ansekai/frontend` içindeki bir Next.js uygulamasıdır (React, App Router). Bu bölüm panelin kökünü anlatır: `Ansekai/frontend/src/app/dashboard` klasörü, yalnızca en üst düzeydeki dosyalar. Alt rotalar (`plans`, `balance`, `account`, `games`) alt klasörlerde durur ve rehberin diğer bölümlerinde anlatılır.

Buradaki beş dosyanın işleri şunlardır:
- `layout.tsx`, her `/dashboard/...` sayfasını saran kabuktur. Üst başlığı (logo, gezinme, avatar, çıkış) ve uyarı bantlarını çizer.
- `dashboard-nav.tsx`, üstteki bağlantı satırıdır (Games, Plan, Balance, Account, Admin).
- `sign-out-button.tsx`, oturumu kapatan düğmedir.
- `page.tsx`, `/dashboard` adresindeki sayfadır. Bir karşılama satırı, oyun listesi ve bir plan kartı gösterir.
- `games-panel.tsx`, oyun listesi ile "Create game" iletişim kutusudur (dialog).

Burada kullanılan kelimeler: "main", hesapları ve veritabanını elinde tutan merkezi Ansekai sunucusudur (backend). Frontend onunla HTTP üzerinden konuşur. "Node" (düğüm), bir bölgedeki, oyunu gerçekten çalıştıran oyun sunucusudur. "Region" (bölge), adı olan bir düğüm grubudur (örneğin bir şehir). "Plan" Solo, Studio veya Live'dır; her birinin limitleri vardır (örneğin oyun sayısı). "Unlimited" (sınırsız), sunucu yöneticisinin tüm limitleri kaldırdığı özel bir moddur. "Hold" (askıya alma), yöneticinin hesabı askıya aldığı veya yasakladığı anlamına gelir. `dashboard.module.css` dosyası (aynı klasörde, bu parçada yok) tüm stilleri tutar; buradaki her dosya onu `styles` adıyla içe aktarır.

## Baştan sona nasıl çalışır

```
browser GET /dashboard
   |
layout.tsx  DashboardLayout (server component)
   |-- header: Logo + <Suspense> Chrome  (getSite + getCurrentUser)
   |        Chrome -> DashboardNav (client), avatar link, SignOutButton (client)
   |-- main:  <Suspense> HeldNotice, PlanNotice </Suspense>
   |          {children}  <-- page.tsx
   |-- ReturnAfterSignIn (client, redirects if a saved return address exists)
page.tsx  DashboardPage -> <Suspense> Overview
   Overview: getCurrentUser (no user -> redirect /login)
             getGames + getRegions in parallel
             renders greeting, GamesPanel (client), plan card
GamesPanel: "Create game" -> dialog -> POST /api/games -> router.refresh()
```

Sunucu ve istemci farkı: `layout.tsx` ve `page.tsx` içinde `"use client"` yoktur, bu yüzden sunucuda çalışırlar ve backend'i doğrudan çağırabilirler (`@/lib/auth` içindeki `getCurrentUser`, `getGames`, `getRegions`; bunlar ziyaretçinin çerezi ile main'den veri çeker). Diğer üç dosyada `"use client"` vardır, çünkü hook'ları (`usePathname`, `useState`, `useRef`, `useRouter`) veya tarayıcı olaylarını kullanırlar.

Yavaş veri `<Suspense>` içine sarılır. React önce yedek içeriği (fallback) hemen gösterir, veri gelince gerçek içeriği akışla (stream) yollar. `layout.tsx` işini bu yüzden üç küçük async bileşene böler. Her biri `getSite()` ve `getCurrentUser()` çağrısını kendisi yapar. `getCurrentUser` önbelleğe alınmaz (memoize edilmez): istekte çerez yoksa her çağrı hemen null döner, varsa `cache: "no-store"` ile `/api/auth/me` için yeni bir `fetch` yapar (herhangi bir hata veya OK olmayan cevap da null verir). Yani tek bir sayfa yüklemesi `/api/auth/me` adresini birkaç kez çağırabilir.

Oyun oluşturma, adım adım:
1. Kullanıcı "Create game" düğmesine tıklar. `open()` formu sıfırlar, sağlıklı bir varsayılan bölge seçer, yerleşik `<dialog>` öğesini `showModal()` ile açar ve her bölgeye ping atmaya başlar.
2. Kullanıcı bir ad yazar ve bir bölge kartı seçer, sonra formu gönderir.
3. `submit()`, `{ name, region }` bilgisini JSON olarak `/api/games` adresine POST eder. Başarılı olursa iletişim kutusunu kapatır ve `router.refresh()` çağırır; bu, sunucu bileşenlerini yeniden çalıştırır ve yeni oyun görünür. Başarısız olursa `errorMessages` içinden bir mesaj gösterir.

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/dashboard-nav.tsx` — üstteki gezinme bağlantıları

Bir istemci bileşenidir. Hangi bağlantının geçerli olduğunu bilmek için `usePathname()` gerekir, bu yüzden tarayıcıda çalışmak zorundadır.

#### `DashboardNav({ words, adminPath, plans = true })`
- Parametreler: `words`, dil sözlüğünün `dashboard` kısmıdır (`@/lib/i18n` içindeki `Dictionary["dashboard"]`); `adminPath`, isteğe bağlı gizli bir yönetici URL parçasıdır (yalnızca yöneticilere verilir); `plans` bir boolean'dır, varsayılan `true`.
- Her girdi için bir Next.js `<Link>` içeren bir `<nav aria-label="Panel">` döndürür.
- Bağlantı listesi şu sırayla kurulur: Games (`/dashboard`), sonra yalnızca `plans` true ise: Plan (`/dashboard/plans`), Balance (`/dashboard/balance`) ve Costs (`/dashboard/costs`), sonra Account (`/dashboard/account`), sonra yalnızca `adminPath` tanımlıysa: Admin (`/${adminPath}`).
- Koddaki yorum `plans` için sebebi verir: tüm limitleri kaldırmış bir sunucuda gösterilecek plan yoktur.
- Geçerli sayfa işareti: bir bağlantı, yol (path) href'e eşitse veya href `/dashboard` değilse ve yol `href + "/"` ile başlıyorsa `aria-current="page"` alır. `/dashboard` ana bağlantısı yalnızca tam eşleşmeyle çalışır; yoksa her alt sayfada "geçerli" görünürdü. Örnek: `/dashboard/games/abc` adresinde hiçbir bağlantı işaretlenmez (Games için alt yol kuralı yoktur, `/dashboard` yalnızca tam eşleşir), `/dashboard/plans/x` adresinde Plan işaretlenir. CSS (`dashboard.module.css` içinde) büyük olasılıkla `aria-current` öğesini stiller (belirsiz: bu parçada okunmadı).
- Çağıran: `layout.tsx` içindeki `Chrome`. Yan etkisi yoktur.
- Uç durum: `Chrome` yüklenirken, layout yedek olarak boş bir `<nav className={styles.nav} />` gösterir.

### `Ansekai/frontend/src/app/dashboard/games-panel.tsx` — oyun listesi ve "Create game" iletişim kutusu

Bu bölümdeki en çok mantığı barındıran istemci bileşenidir. Veriyi `page.tsx` içinden alır, listeyi kendisi çekmez.

#### `GamesPanelProps` (tip)
Alanlar: `games: Game[]` (hesabın oyunları), `gameLimit: number | null` (null, limit yok demektir), `regions: Region[]`, `defaultRegion: string`, `closed: boolean` (şu anda hiçbir sunucu yeni oyun kabul etmiyor), `words` (kapalı bölgeler ve yeni oyunlar hakkında yazdıkları, sitenin dilinde `dictionaries` içinden gelir). `Game` ve `Region`, `@/lib/auth` içinden gelir. Bir `Game` şunlara sahiptir: `id`, `name`, isteğe bağlı `locked`, `createdAt`, `region`, `down`, `pending`. Bir `Region`, yeni oyun kabul eden bir sunucusu olan bölgedir ve şunlara sahiptir: `name`, `servers` (bu sunucular), `healthy` (cevap veren sunucular) ve `probe` (ping süresini ölçmek için sağlıklı bir sunucunun adresi; boş string sitenin kendisi demektir; null hiçbirinin cevap vermediği anlamına gelir).

#### `errorMessages` (sabit)
`/api/games` tarafından gönderilen hata kodlarını kullanıcıya gösterilen metne eşler: `invalid_name` (ad 1 ile 60 karakter arası olmalı), `name_taken`, `game_limit`, `unknown_region`, `region_down`, `node_down`. Metin yalnızca İngilizcedir (panelin bu bölümü, layout'un aksine çevrilmemiştir). `region_closed` ve `new_games_closed` ise `words` içinden gelir, bu yüzden sitenin dilini izler.

#### `defaultError` (sabit)
"Something went wrong. Try again." Hata kodu `errorMessages` içinde yoksa veya gövde JSON değilse kullanılır.

#### `tones` (sabit)
Rozet arka planı olarak kullanılan altı pastel hex rengi.

#### `tone(name)`
Bir oyun rozeti için renk seçer. Harfleri gezer, `sum = (sum * 31 + charCode) % 9973` hesaplar, sonra `tones[sum % 6]` döndürür. Aynı ad her zaman aynı rengi verir. Saftır (pure), yan etkisi yoktur. Liste çizilirken çağrılır.

#### `createdOn(date)`
ISO tarih dizesini `toLocaleDateString("en-US", { dateStyle: "medium", timeZone: "UTC" })` ile kısa bir ABD tarihine ("Dec 21, 2026") çevirir. UTC sabitlenmiştir, böylece sunucu ve tarayıcı aynı metni üretir (hydration uyumsuzluğunu önler).

#### `serversOf(region)`
Bölge adının altındaki metin. `healthy` 0 ise: "Down right now". Değilse "N server(s)", bazıları çalışmıyorsa ek olarak ", H healthy". Örnek: servers 3, healthy 2 için "3 servers, 2 healthy".

#### `healthOf(region)`
`"down"` (hiçbiri sağlıklı değil), `"partial"` (bazıları sağlıklı) veya `"healthy"` döndürür. `data-health` içine yazılır, böylece CSS noktayı boyayabilir.

#### `closeOnBackdrop(event)`
`<dialog>` üzerindeki tıklama işleyicisidir. Yerleşik bir dialog'un arka planına (backdrop) tıklamak, dialog öğesinin kendisine tıklamak sayılır. Fonksiyon, tıklama hedefinin dialog olduğunu ve tıklama koordinatlarının dialog'un kutusunun dışında kaldığını (`getBoundingClientRect`) denetler, ancak ondan sonra `close()` çağırır. Bu, formun içindeki tıklamaların onu kapatmasını önler.

#### `GamesPanel({ games, gameLimit, places, plan, regions, defaultRegion, closed })`
Bileşenin kendisi. `places`, hesabın henüz oyunu olmayan game jam'leridir: bir tane bile varsa yeni oyun penceresi oyunun hangi jam için olduğunu sorar ([frontend-jams](../frontend-jams/part-1.md#bir-oyun-hangi-jam-için)), planın doluluğu da onlar sayılmadan hesaplanır. `plan`, planın adıdır. State ve ref'ler:
- `router`, `useRouter()` ile alınır, `refresh()` için kullanılır.
- `modal`, `<dialog>` öğesine ref.
- `name`, `region`, `error`, `pending` (bir istek yolda), `pings` (bölge adından milisaniyeye eşleme, cevap yoksa null).
- `full` = `gameLimit !== null && games.length >= gameLimit`.

İç fonksiyon `open()`: ad, hata ve ping'leri temizler; bölgeyi seçer: varsa ve sağlıklı sunucuları varsa varsayılan bölge, yoksa sağlıklı sunucusu olan ilk bölge, o da yoksa yine varsayılan; `showModal()` çağırır; sonra `probe` değeri null olmayan her bölge için beklemeden `timePing(probe)` (`@/lib/ping` içinden) başlatır ve her sonucu geldikçe `pings` içine koyar. Böylece her bölge kartı, o bölge cevap verir vermez kendi sayısını gösterir.

İç fonksiyon `submit(event)`: normal form gönderimini durdurur; `pending` ayarlar; `error` temizler; `fetch("/api/games", POST, JSON { name, region? })` yapar. `region` anahtarı yalnızca en az bir bölge varsa gönderilir. `response.ok` ise dialog'u kapatır ve `router.refresh()` çalıştırır. Değilse gövdeden `{ error }` okur (JSON ayrıştırması başarısız olursa null) ve eşlenen mesajı gösterir; sayfa çizildikten sonra bölge ya da bütün sunucular kapatıldıysa sayfayı da yeniler, böylece bir sonraki seçim kalanlar arasından olur. Fırlatılan bir fetch hatası (ağ yok) "Can't reach the server. Check your connection." gösterir. En sonunda `pending` false olur. `pending` her yolda (başarı, hata cevabı, fırlatılan fetch) sonunda tekrar false olur.

Çizim (render):
- `<h2>Games</h2>` içeren başlık. `full` ise `/dashboard/plans` adresine "Upgrade to add more" bağlantısı, değilse `open` çağıran bir "Create game" düğmesi. `closed` iken düğme yoktur; bir satır yeni oyunların kapalı olduğunu ve var olanların sürdüğünü söyler.
- `aria-labelledby="create-title"` ve `onClick={closeOnBackdrop}` olan `<dialog>`. İçinde bir form bulunur: "x" kapatma düğmeli başlık; bir Name girdisi (`maxLength={60}`, zorunlu, autofocus); bölge varsa, oyunun seçilen bölgedeki bir sunucuda kalıcı olarak kalacağını açıklayan bir "Region" fieldset'i. Her bölge, `role="radiogroup"` içinde bir `<button role="radio">` olup `aria-checked` taşır, `healthy === 0` ise devre dışıdır ve `data-health` alır. Bir bölge adını, bir ping rozetini (yalnızca `probe !== null` ise) ve sunucu metnini gösterir. Ping rozeti beklerken "··· ms", ping null ise "no answer", değilse "N ms" gösterir; `data-speed` değeri `speedOf(ping)` ile gelir (80 ms altı "fast", 180 altı "ok", yoksa "slow"). Sonra bir hata paragrafı (`role="alert"`) ve Cancel/Create düğmeleri; Create, pending sırasında devre dışıdır ve "Creating..." yazar.
- Hiç oyun yoksa boş durum: "No games yet" yazısıyla birlikte mühendis resmi `/characters/engineer.webp`.
- Aksi halde bir `<ul>` listesi. Her öğe `/dashboard/games/{id}` adresine bağlanır; adın ilk harfini (büyük harfle) içeren renkli bir rozet, adı, "Created {date}" ve ek satırlar gösterir: `locked` için "Stopped: over the game limit of your plan."; `pending` için "Opening on a server of {region}..." ; `down` olup `pending` olmayan için "This node has a problem, we are working on it." Ayarlıysa `game.region` değerini gösteren bir bölge çipi (chip) bulunur.
- Uç durumlar: `game.name[0]` ilk UTF-16 birimidir, bu yüzden emojili bir ad yarım bir karakter gösterebilir; boş bir ad çökmeye yol açardı ama sunucu adları 1-60 karakterle sınırlar. Sunucu oyun limitini de uygular, bu yüzden `full` yalnızca bir arayüz ipucudur.
- Çağıran: `page.tsx` içindeki `Overview`.

### `Ansekai/frontend/src/app/dashboard/layout.tsx` — tüm panel sayfalarını saran kabuk

Üç yardımcı bileşen ve varsayılan layout içeren bir sunucu bileşeni dosyasıdır.

#### `Chrome()`
Async sunucu bileşeni. `getSite()` ve `getCurrentUser()` çağrılarını paralel yapar. `getSite()` (`@/lib/site` içinden) `language` dahil site ayarlarını döndürür; özel sunucunun koyduğu `x-ansekai-client` istek başlığını okur. `words = dictionaries[site.language].dashboard` alır (İngilizce ve Türkçe vardır). `DashboardNav` bileşenini `adminPath={user?.adminPath}` ve `plans={user?.plan !== "unlimited"}` ile çizer; bir avatar bağlantısı (kullanıcı varsa) `/dashboard/account` adresine gider ve sade bir `<img>` ile `user.avatar` gösterir (ESLint kuralı bilerek kapatılmıştır: resim çerezin arkasındadır, bu yüzden optimize edilecek bir şey yoktur) ya da `@/lib/initials` içinden `initials(displayName, email)` (iki harf) gösterir; ve çevrilmiş etiketli `SignOutButton`. Bağlantı başlığı (title) görünen addır, yoksa e-postadır.

#### `HeldNotice()`
Hesap askıdaysa (`user.hold`) bir durum paragrafı gösterir. Hold yoksa null döndürür. Tarih, `toLocaleDateString(site.language)` ile biçimlenmiş `hold.until` değerinden gelir ve `words.until` içine ("until {date}") yerleştirilir; tarih yoksa `words.forGood` ("for good") kullanılır. Son metin, `{until}` değiştirilmiş `words.suspended` olur. Yasaklı bir hesap "buraya kadar gelmez" (yorum böyle der; denetim başka yerdedir).

#### `PlanNotice()`
Oyunlar planın oyun limiti yüzünden durdurulduysa veya bir ödeme başarısız olduysa bir uyarı paragrafı gösterir. Şu durumlarda null döndürür: kullanıcı yok, kullanıcı hold altında (hold bildirimi önceliklidir) veya ne `lockedGames` ne de `paymentFailed` var. Mesaj seçimi: `lockedGames` sıfırdan farklıysa, `lockedByPayment` ise `gamesLockedPayment`, değilse `gamesLocked`; aksi halde `paymentFailed`. `{count}`, kilitli oyun sayısıyla değiştirilir. Plan "unlimited" değilse `/dashboard/plans` adresine bir "Pay again" bağlantısı eklenir.

#### `DashboardLayout({ children })` (varsayılan dışa aktarım)
Layout'un kendisi. Yapı: bir sayfa `div`'i, `Logo` (`/dashboard` adresine bağlanır) ve `<Suspense>` içinde `Chrome` içeren bir header (fallback: boş bir nav), sonra `<Suspense fallback={null}>` içinde `HeldNotice` ve `PlanNotice` ile onların ardından `children` bulunan `<main>`, sonra `ReturnAfterSignIn` (`@/components/motion` içinden bir istemci bileşeni). `ReturnAfterSignIn`, bağlandığında (mount) bir kez `takeReturn()` (`@/lib/return-to` içinden) çağırır. `sessionStorage` içinden kayıtlı bir adresi okur ve siler (depolama başarısız olursa null) ve bir adres kaydedilmişse (örneğin Google girişinden önce onay sayfasında bekleyen bir program) onunla `window.location.replace` çağırır. `LayoutProps<"/dashboard">` tipi, Next.js'in global typed-routes yardımcısıdır.

### `Ansekai/frontend/src/app/dashboard/page.tsx` — `/dashboard` sayfası

#### `metadata`
Sayfa başlığı "Games · Ansekai".

#### `Overview()`
Async sunucu bileşeni. Kullanıcıyı alır; yoksa `redirect("/login")`. Sonra oyunları, bölgeleri ve siteyi paralel yükler (`getGames()` backend OK olmayan bir cevap verirse hata fırlatır, `getRegions()` hata durumunda boş liste ve varsayılan "" döndürür). Şunları hesaplar: `unlimited` (plan "unlimited"); `plan` = `ownPlan(user, site.plans)`: adı ve fiyatı, artık kimse satın alamasa da; `used` = `games.length / user.gameLimit`, en çok 1 ile sınırlı (limit yoksa 0). Şunları çizer:
- Karşılama: "Welcome, {displayName}" ve e-posta.
- `games`, `user.gameLimit`, `regions.regions`, `regions.default` ile `GamesPanel`.
- Bir plan kartı (`aside`): büyücü (mage) resmi (`priority`), "Your plan", plan adı ("Unlimited" veya plan.name), bir fiyat satırı (sınırsız için "Free every limit of this server is lifted", değilse fiyat ve not), kullanım metni ("N games, no limit" veya "N of L games used" ve `role="img"` taşıyan, genişliği `used * 100%` olan bir ölçer (meter) `div`'i) ve sınırsız olmayan kullanıcılar için `/dashboard/plans` adresine giden, daha pahalı bir plan satılıyorsa (`plan.dearer`) "Upgrade plan", değilse "Change plan" yazan bir düğme bağlantısı.

#### `DashboardPage()` (varsayılan dışa aktarım)
`Overview` bileşenini `<Suspense fallback={null}>` içine sarar.

### `Ansekai/frontend/src/app/dashboard/sign-out-button.tsx` — çıkış düğmesi

#### `SignOutButton({ label })`
İstemci bileşeni. Bir `pending` bayrağı tutar. `signOut()`, pending ayarlar, `/api/auth/logout` adresine JSON POST eder ve `finally` içinde `irisNavigate("/")` (`@/components/motion/iris-navigate` içinden) çağırır. `irisNavigate`, hedefle birlikte `ansekai:iris` adlı bir pencere olayı (window event) tetikler; `iris-transition.tsx` hareket bileşeni bunu dinler, iris geçişini oynatır, sonra `router.replace(href)` ve `router.refresh()` yapar, böylece sunucu bileşenleri oturum olmadan yeniden çalışır. `finally` yüzünden, çıkış isteği başarısız olsa bile ana sayfaya yönlendirilirsiniz (o zaman çerez hâlâ geçerli olabilir: sonraki ziyarette ne olacağı belirsiz). Düğme pending sırasında devre dışıdır ve tekrar etkinleştirilmez, çünkü sayfadan çıkılır.

### `Ansekai/frontend/src/app/dashboard/dashboard.module.css` (bu parçada yok)
Yukarıdaki her şeyin stilleri (sayfa, header, nav, oyun listesi, dialog, plan kartı). Burada kullanılan sınıf adları: `page`, `header`, `nav`, `me`, `main`, `held`, `greeting`, `overview`, `planCard`, `guide`, `planPrice`, `usage`, `meter`, `planLink`, `games`, `gamesHead`, `limit`, `createModal`, `createForm`, `createHead`, `close`, `field`, `regions`, `regionText`, `regionName`, `ping`, `dot`, `check`, `error`, `createActions`, `cancel`, `empty`, `list`, `badge`, `gameName`, `down`, `region`, `signOut`. Global `button` sınıfı global CSS'ten gelir.

## Ayarlar, sabitler ve limitler

| Ad | Değer | Anlamı |
|---|---|---|
| `errorMessages` | 8 kod | `games-panel.tsx` içinde API hata kodundan kullanıcı metnine |
| `defaultError` | "Something went wrong. Try again." | yedek hata metni |
| `tones` | 6 pastel renk | rozet arka planları |
| name `maxLength` | 60 | `invalid_name` metniyle uyumlu (1 ile 60) |
| `tone` modulus / multiplier | 9973 / 31 | renk özeti (hash) |
| `speedOf` thresholds | 80 ms altı fast, 180 ms altı ok, yoksa slow | ping renkleri (`@/lib/ping` içinde) |
| `pingRounds` | 3 (bir ısınma isteğinden sonra) | 3 ping içinden en iyisi (`@/lib/ping` içinde) |
| `/api/games` | POST | oyun oluşturur |
| `/api/auth/logout` | POST | oturumu bitirir |
| bir probe üzerinde `/api/network/ping` | GET | `timePing` tarafından kullanılır |

## Dikkat edilecek tuzaklar

- `DashboardNav` içindeki `plans` prop'u varsayılan olarak true'dur. Layout onu yalnızca "unlimited" planı için false geçirir. `getCurrentUser()` null dönerse `user?.plan !== "unlimited"` true olur, yani plan bağlantıları görünür.
- `Chrome`, `HeldNotice`, `PlanNotice` ve `Overview` her biri `getCurrentUser()` işlevini ayrı ayrı çağırır, bu yüzden bir istek `/api/auth/me` adresine birkaç kez gidebilir.
- `GamesPanel`, oluşturmadan sonra sunucudan hiçbir şey kopyalamaz; `router.refresh()` çağrısına güvenir. `pending` durumundaki bir oyun, sonraki bir yenilemeye kadar görünür kalır (bu dosyada yoklama (polling) yoktur).
- `games-panel.tsx` ve `page.tsx` içindeki hata metinleri sabit kodlanmış İngilizcedir, layout ve nav ise `dictionaries` üzerinden çevrilir. Yeni bir dil eklemek bunları çevirmez. Yalnızca `words` içindekiler, yani kapalı bölgeler ve yeni oyunlar hakkındaki metinler `dictionaries` içindedir.
- `closeOnBackdrop` iki denetime de ihtiyaç duyar (hedef dialog'dur, tıklama dikdörtgenin dışındadır). Dikdörtgen denetimi kaldırılırsa, formun iç boşluğundaki (padding) her tıklama onu kapatır.
- `region` yalnızca `regions.length > 0` ise gönderilir. Bir oyun, o bölgenin sunucusunda kalıcı olarak kalır.
- `hold` bildirimi plan bildirimini gizler. Askıdaki bir kullanıcı yalnızca ilkini görür.
- `SignOutButton`, çıkış isteği başarısız olsa bile her zaman başka yere yönlendirir.
- Bölge kartları `healthy === 0` iken devre dışıdır, ama hiçbir bölge sağlıklı değilse `open()` çalışmayan bir varsayılan bölgeyi yine de seçili tutabilir.

## Nasıl değiştirilir

1. Bir nav bağlantısı eklemek: `dashboard-nav.tsx` içinde `links` listesine bir girdi ekleyin (`plans` gibi koşullu olup olmayacağına karar verin); etiketini `@/lib/i18n` içinde hem `english` hem `turkish` altındaki `dashboard` bölümüne ekleyin; `app/dashboard` altında rota klasörünü oluşturun.
2. Yeni bir oyun oluşturma hatası eklemek: kodu `games-panel.tsx` içindeki `errorMessages` listesine ekleyin ve backend `/api/games` rotasının bu kodu `{ error: "code" }` olarak döndürmesini sağlayın.
3. Bir bant (banner) eklemek: `layout.tsx` içinde `PlanNotice` gibi başka bir async bileşen yazın, metinlerini her dil için `@/lib/i18n` içindeki `dashboard` bölümüne ekleyin ve `DashboardLayout` içinde `<Suspense>` içine yerleştirin.
4. Plan kartının gösterdiğini değiştirmek: `page.tsx` içindeki `Overview` bileşenini düzenleyin; planın adı ve fiyatı sunucudan kullanıcıyla birlikte gelir (`planInfo`).
5. Oluşturma iletişim kutusuna bir alan eklemek: `GamesPanel` içine state ekleyin, forma bir girdi koyun, `submit` içinde JSON gövdesine dahil edin ve backend rotasında işleyin.
