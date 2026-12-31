# frontend-app-setup — bölüm 1: kurulum sayfası (page.tsx, setup-form.tsx)

## Bu bölüm ne anlatıyor

Ansekai, kendi makinelerinizde çalıştırdığınız bir oyun backend'idir. Tsunagi onun io_uring tabanlı ağ motorudur, ama bu bölümün onunla ilgisi yoktur. Bu bölüm, yepyeni bir sunucuda kişinin gördüğü ilk ekrandır: **kurulum sihirbazı** (setup wizard). Next.js (React, App Router) ile `Ansekai/frontend/src/app/setup` içinde yazılmış, `/setup` adresindeki bir sayfadır.

Bir sunucunun iki rolü olabilir. **Main**, web sitesi, yönetim paneli ve hesap veritabanı olan sunucudur. **Node** ise yalnızca oyun çalıştıran ve bir main'in ağına katılan ek sunucudur. Sihirbaz her seferinde tek soru sorar ve sonunda cevapları `POST /api/setup` backend rotasına gönderir. Son adımdan önce hiçbir şey göndermez. Main, bir yönetici hesabı ve sitenin ne kadar herkese açık olacağını sorar. Node ise yalnızca bir katılım kodu ve kendi adını sorar. "Region" (bölge; sunucunun bulunduğu yeri belirten, "Europe" gibi serbest bir metin) her iki durumda da sorulur; sunucunun bir **kurulum kodu** varsa `install.sh`'ın yazdığı bu kod da.

Klasörde üç dosya vardır: `page.tsx` (sayfa kabuğu), `setup-form.tsx` (tüm mantık ve ekranlar) ve `setup.module.css` (stiller). Metinler `@/lib/i18n` içindeki `dictionaries[language].setup` üzerinden gelir, bu yüzden sihirbaz kullanılırken dil değiştirilebilir.

## Baştan sona nasıl çalışır

```
browser opens /setup
   |
   v
proxy.ts: server not set up AND request from this machine?  -> let through
          not local -> 404 ; already set up -> redirect to /
   |
   v
SetupPage (server component) -> Logo + <Setup/> (reads the site) -> <SetupForm needsToken/> (client component)
   |
   v
main : welcome > language > role(+code) > games(+region) > admin > access > [verify] > done
node : welcome > language > role(+code) > games(+region) > node > done
   |                                         |
   | finish(): POST /api/setup {admin...}    | join(): POST /api/setup {role:"node",...}
   | verify(): POST /api/account/email/code  |
   | resend(): POST /api/account/email       |
```

1. Proxy (`frontend/src/proxy.ts`), `/setup` sayfasını kimin görebileceğine karar verir. Sunucu kurulmamışken yalnızca bu makine ("local") görebilir; bu makinedeki diğer tüm yollar `/setup` adresine yönlendirilir, dışarıdan gelen her istek 404 alır. (Node olarak kurulmuş bir sunucuda her sayfa 404 verir, yani orada `/setup` da erişilemez.) Kurulumdan sonra `/setup`, `/` adresine yönlendirir.
2. `SetupPage` logoyu ve formu çizer.
3. Kullanıcı ekranları sırayla geçer. `go(next)` hatayı temizler ve adımı değiştirir.
4. Main'de `checkAdmin` iki parolanın eşleştiğini kontrol eder, `finish` her şeyi gönderir. Backend e-posta için bir doğrulama bileti (ticket) döndürürse sihirbaz `verify` adımını gösterir; döndürmezse doğrudan `done` adımına geçer.
5. Node'da `join`, katılım kodunu ve adı gönderir. Backend ağ üyelerinin listesini döndürür ve bu liste `done` ekranında gösterilir.
6. Main için `done` ekranında, gizli yönetici adresi (`origin/adminPath`) bir kopyala düğmesi ve iki bağlantıyla birlikte gösterilir.

Backend rotası `backend/src/site/site.cpp` içinde kayıtlıdır (`router.add("POST", "/api/setup", ... setup(config, request) ...)`). Bu rehber backend tarafını kapsamaz. Hangi hata kodlarının var olduğuna backend karar verir; bu form yalnızca bildiklerine tepki verir (aşağıya bakın).

## Dosyalar

### `Ansekai/frontend/src/app/setup/page.tsx` — `/setup` sayfasının kabuğu

Küçük bir sunucu bileşeni (server component). Sayfa, başlık ve ana alanlar için giriş sayfasının CSS modülünü (`../login/login.module.css`, `styles` olarak içe aktarılır) yeniden kullanır, bu yüzden kurulum sayfası giriş sayfasına benzer. Durumu (state) yoktur; siteyi backend'e `Setup` sorar.

#### `metadata` (dışa aktarılan sabit)
Next.js metadata nesnesi. Tarayıcı sekmesi başlığını `Setup · Ansekai` yapar. Next.js tarafından otomatik kullanılır. `robots.ts` de `/setup` yolunu tarayıcı robotlarına (crawler) kapalı olarak listeler.

#### `SetupPage()` (varsayılan dışa aktarım)
İçinde `<Logo href="/setup" />` bulunan bir `header` (logo `/` adresine değil sihirbazın kendisine bağlanır, çünkü kurulumdan önce `/` erişilemez) ve içinde `Suspense` ile sarılı `<Setup />` bulunan bir `main` içeren `div.page` döndürür; böylece önce kabuk görünür. Parametresi yoktur. `/setup` istendiğinde Next.js tarafından çağrılır. Yorum, proxy'nin sunucu kurulmamışken yalnızca bu makineyi içeri aldığını söyler; bu dosyanın kendisi hiçbir kontrol yapmaz.

#### `Setup()` (async, özel)
`getSite()` okur ve `<SetupForm needsToken={site.setupToken === true} />` çizer: bu sunucu bir kurulum kodu soruyor mu.

### `Ansekai/frontend/src/app/setup/setup-form.tsx` — tüm sihirbaz (client component)

State, `fetch` ve pano (clipboard) kullandığı için `"use client"` ile başlar. İçe aktarımlar: Next'ten `Image` ve `Link`, React'ten `useState` ve `FormEvent`, `@/components/ui` içinden `Arrow` simgesi ve `SwitchRow` anahtarı, `@/lib/i18n` içinden `dictionaries`, `languages`, `Language`. İki CSS modülü vardır: `login` (giriş sayfasıyla ortak) ve `styles` (`setup.module.css`).

#### `type Access = "local" | "public"`
Sitenin ne kadar erişilebilir olduğu. `"local"` yalnızca bu makine, `"public"` ise internet demektir. Backend'e `public: access === "public"` boolean değeri olarak gönderilir.

#### `type Role = "main" | "node"`
Yukarıda anlatılan iki sunucu rolü.

#### `flows` (sabit)
Her rol için adımları sırayla listeleyen bir nesne. Main: `welcome, language, role, games, admin, access, verify, done`. Node: `welcome, language, role, games, node, done`. TypeScript tam adları bilsin diye `as const` ile tanımlanmıştır. `Step` türünü, ilerleme çubuğunu ve hangi adımın geçerli olduğunu hesaplamak için kullanılır. Not: sihirbaz `verify` adımını atlayabilse de `verify` main akışında yer alır.

#### `type Step`
`flows[Role]` içindeki tüm adım adlarının birleşimi (union). `step` state'inin türüdür.

#### `welcome` (sabit, `"Welcome"` metni)
İlk ekrandaki büyük karşılama yazısı. Bilerek çevrilmez (dil henüz seçilmemiştir). Harfleri tek tek canlandırmak için harflere bölünür.

#### `SetupForm({ needsToken })` (dışa aktarılan bileşen)
Tek bileşen. `needsToken`: sunucunun bir kurulum kodu var, `role` adımı onu sorar. `page.tsx` tarafından kullanılır.

**State** (hepsi `useState`):
- `step` (başlangıç `"welcome"`), `language` (`"en"`), `role` (`"main"`).
- Node verisi: `joinCode` (main'in admininin bu sunucu için yaptığı kod, `ansekai-join:...` gibi görünür; main'in nerede olduğunu söyler), `name` (bu node'un adı, örnek metni `eu-1.example.com`), `members` (katıldıktan sonra backend'in döndürdüğü liste).
- Ortak: `region`, `takesGames` (bu sunucuda yeni oyun açılsın mı, başta evet), `token` (kurulum kodu, gönderilirken kırpılır). `gamesAnyway`, main bir node'u alıp hayır cevabını almadığında true olur.
- Yönetici verisi: `username`, `password`, `again` (parola tekrarı), `email`.
- Doğrulama verisi: `ticket` (backend'in hangi e-posta kodunu kastettiğimizi bilmesi için verdiği kanıt), `code`.
- Erişim verisi: `access` (`"local"`), `landing` (false: herkese açık açılış sayfasının açık olup olmadığı), `landingTouched` (false: kullanıcının açılış sayfası anahtarını elle değiştirip değiştirmediği), `unlimited` (false: "unlimited" anahtarı; `unlimited` olarak gönderilir ve backend tarafından `site_settings.unlimited` içine kaydedilir; backend yorumuna göre atlandığında planlar normal çalışır, yani anahtar plan sınırlarını kaldırır (belirsiz: tam etkisi backend tarafındadır)).
- Arayüz: `pending` (bir istek çalışıyor), `error` (mesaj ya da null), `adminPath` (backend'den gelen gizli yönetici yolu), `copied` (kopyala düğmesine basıldı).

**Türetilmiş değerler**: `words` = `dictionaries[language].setup` (tüm metinler); `flow` = geçerli rolün adım listesi; `position` = geçerli adımın bu listedeki sırası; `questions` = `flow.length - 2` (welcome ve done dışındaki her şey, yani ilerleme çubuğu soru adımlarını sayar, main için verify dahil).

Yan etkiler: yalnızca aşağıdaki iç fonksiyonlar üzerinden olur. Bu dosyada hiç efekt (`useEffect`) yoktur.

#### `go(next)`
Hatayı temizler ve adımı ayarlar. Her geri/ileri düğmesi bunu çağırır. Adım kapsayıcısında `key={step}` olduğu için React her değişiklikte onu yeniden bağlar (remount) ve bu da CSS adım animasyonunu yeniden oynatır.

#### `chooseAccess(next)`
`access` değerini ayarlar. Kullanıcı açılış sayfası anahtarına hiç dokunmadıysa (`landingTouched` false), açılış anahtarı onu izler: `public` için açık, `local` için kapalı. Kullanıcı açılış anahtarını çevirdiği anda izlemeyi bırakır. Örnek: Public seçilir, açılış sayfası açılır; açılış kapatılır; Local sonra tekrar Public seçilir, açılış kapalı kalır.

#### `checkAdmin(event)`
Yönetici formunun submit işleyicisi. `preventDefault` çağırır. `password !== again` ise `words.mismatch` ayarlar ve durur. Aksi halde `go("access")`. Form yerel (native) olduğu için girdilerdeki tarayıcı kuralları (aşağıya bakın) bundan önce çalışır. Burada sunucuya hiçbir şey gönderilmez.

#### `finish(event)` (async)
Erişim formunun submit işleyicisi; gerçek "main'i oluştur" çağrısı.
1. `pending` ayarlanır, hata temizlenir.
2. `{ token, username, password, email, language, public, landing, unlimited, region, takesGames }` JSON'u ile `POST /api/setup`.
3. JSON gövdesi okunur; ayrıştırma hatası `null` olur (`.catch(() => null)`).
4. Başarı, `response.ok` ve `body.user.adminPath` varlığı demektir. Bu durumda `adminPath` saklanır. `body.code.ticket` varsa backend bir e-posta kodu göndermiştir: ticket kaydedilir ve `verify` adımına geçilir. Yoksa (kod gönderilemediyse) `done` adımına geçilir; yoruma göre e-posta yönetici tarafının ilgilenmesine bırakılır.
5. Hata: `invalid_username`, `username_taken`, `invalid_password`, `invalid_email` hataları kullanıcıyı `admin` adımına geri gönderir; `invalid_region` `games` adımına, `wrong_setup_token` ise `role` adımına, yani bunların yazıldığı yere gönderir. Hata temizlenmesin diye burada doğrudan `setStep` kullanılır. Mesaj `words.errors[body.error]` ya da genel `words.failed` olur.
6. Ağ istisnası `words.failed` gösterir. `pending` sonunda sıfırlanır.

Uç durum: yanıt ok ama `adminPath` yoksa, başarısızlık sayılır ve `words.failed` (varsa hata metni) gösterilir.

#### `verify(event)` (async)
Doğrulama formunun submit işleyicisi. Bu noktada yönetici zaten oluşturulmuş ve oturum açmıştır; kod yalnızca e-postanın ona ait olduğunu kanıtlar. `{ ticket, code }` ile `POST /api/account/email/code` gönderir; `code` yazıldığı gibi gider (sunucu küçük harfi, boşluğu ve tireyi de kabul eder). `response.ok` ise `done` adımına gider; değilse eşlenmiş hatayı ya da `words.failed` değerini gösterir.

#### `resend()` (async)
"Yeniden gönder" düğmesi tarafından çağrılır. `{ email, password }` ile `POST /api/account/email`. Yeni bir ticket ile başarılı olursa `ticket` değiştirilir ve `code` temizlenir. Aksi halde hata gösterir. Parolayı tekrar gönderir, böylece backend hesabı yeniden doğrulayabilir (nedeni bu dosyada belirtilmemiştir).

#### `join(event)` (async)
Node formunun submit işleyicisi. `{ token, role: "node", code: joinCode.trim(), name, language, region, takesGames }` ile `POST /api/setup`. Yapıştırılan boşlukları temizlemek için kod kırpılır (trim). Başarı için `response.ok` ve `body.members` gerekir; sonra `members` saklanır, cevap hayır olduğu hâlde main'in burada yeni oyun açıp açmayacağı `gamesAnyway`'e yazılır ve `done` adımına geçilir. Aksi halde eşlenmiş hata ya da `words.failed` gösterilir; `wrong_setup_token` ayrıca `role`, `invalid_region` ise `games` adımına döner.

#### `address` (türetilmiş sabit)
`adminPath` ayarlıysa: `window.location.origin + "/" + adminPath` (sunucu tarafı çizimde origin boştur, `typeof window` ile korunur). Aksi halde boş metin. Son ekranda gösterilen gizli yönetici URL'si budur.

#### Çizim, ekran ekran
Yerleşim: bir sarmalayıcı (`login.wrap` ve `styles.wrap` sınıfları), bir ejderha resmi (`/characters/dragon.webp`, 720x900, `login.guide` sınıfı, alt metni seçilen dilde `pictureAlt`'tan, `priority`) ve ardından bir kart. İlerleme çubuğu (her soru için bir `li` içeren bir `ol`; `position` değerine kadar olanlar `reached` sınıfını alır, `aria-label` "2 / 5" gibidir; main için 5, node için 3 soru adımı vardır) welcome ve done dışındaki her adımda gösterilir. Adım kapsayıcısı `key={step}` taşır.

- **welcome**: "Welcome" kelimesi, `span` içindeki harfler olarak, indeks çarpı 70 ms'lik `animationDelay` ile; sabit yazılmış `Ansekai · Hoş geldin` satırı (Türkçe "welcome" karşılığı) ve `language` adımına giden yuvarlak bir ok düğmesi.
- **language**: `languages` listesinden düğmelerden oluşan bir radiogroup (bayrak metni = id'nin büyük harfi, etiket). Tıklamak `language` değerini ayarlar ve tüm sihirbaz o dilde yeniden çizilir. Geri welcome'a, İleri role'e gider.
- **role**: bir form. main/node için iki radyo düğmesi, her birinde başlık ve küçük bir metin. `needsToken` varsa kurulum kodu için zorunlu bir girdi (monospace, otomatik tamamlama yok, kodun nerede olduğunu söyleyen bir ipucuyla). Submit `games` adımına gider. Hata alanını gösterir. Hata `p` öğesi `key={error}` taşır, bu yüzden mesaj değişince animasyon yeniden oynar.
- **games**: bir form. Bu sunucuda yeni oyun açılıp açılmayacağı için iki radyo düğmesi (hayırın cümlesi main ve node için farklıdır) ve `region` için zorunlu bir metin girdisi (en çok 40 karakter, örnek metni "Europe", bir ipucuyla). Submit, main için `admin`, node için `node` adımına gider.
- **node**: katılma formu. Alanlar: katılım kodu (monospace, autofocus, zorunlu), node adı (zorunlu, ipucuyla). Submit `join` çalıştırır. Düğmeler `pending` iken devre dışıdır; etiket `words.joining` olarak değişir.
- **admin**: ilk yönetici formu. Kullanıcı adı: 3 ile 32 karakter, `[A-Za-z0-9_.\-]+` deseni, autofocus. E-posta: email türü, en çok 254. Parola ve tekrarı: her biri 8 ile 128 karakter, `autoComplete="new-password"`. Submit `checkAdmin` çalıştırır.
- **access**: iki radyo seçimi (local / public), açılış sayfası için bir `SwitchRow` (çevirmek `landingTouched` değerini ayarlar) ve unlimited için bir `SwitchRow` içeren form. Submit `finish` çalıştırır. Geri, `pending` iken devre dışıdır.
- **verify**: `words.verifyText` metnini, `{email}` yerine yazılan e-posta konarak gösterir. Mailden gelen sekiz harf ve rakam için kod girdisi: `autoComplete="one-time-code"`, autofocus, zorunlu. Üç düğme: yeniden gönder, sonra (`done` adımına atla), doğrula.
- **done, node**: başlık, metin, bir "members" etiketi ve üyelerin adlarının `code` içinde, rol metniyle (main ya da node) birlikte listesi.
- **done, main**: başlık, metin, adres `code` içinde ve bir Kopyala düğmesi. Düğme `navigator.clipboard.writeText(address)` çağırır ve etiketi değiştirmek için `copied` değerini ayarlar. İki bağlantı: `/dashboard` (sönük, quiet) ve `/{adminPath}` (yönetici ana sayfası).

Kim neyi çağırır: `SetupForm` yalnızca `page.tsx` tarafından kullanılır. `/setup`, `proxy.ts` ve `robots.ts` içinde geçer.

### `Ansekai/frontend/src/app/setup/setup.module.css` — sihirbazın stilleri
Bu parçanın kod listesinde yer almaz, ama vardır. Kullanılan sınıflar, her biri bir satırda: `wrap` ve `card` (dış yerleşim ve kart), `step` (adım giriş animasyonu), `form` (form yerleşimi), `progress` ve `reached` (ilerleme noktaları), `welcome`, `hello`, `later`, `start` (ilk ekran, animasyonlu harfleri ve düğmesi), `text` (paragraf), `choices` ve `flag` (radyo benzeri seçenek düğmeleri), `nav` (düğme satırı), `hint` (küçük yardım metni), `mono` (monospace girdi), `members` (node listesi), `address` (yönetici adresi kutusu), `quiet` (sönük düğmeler ve bağlantılar).

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `flows.main` | welcome, language, role, games, admin, access, verify, done | Bir main'in adımları. |
| `flows.node` | welcome, language, role, games, node, done | Bir node'un adımları. |
| `welcome` | "Welcome" | Animasyonlu karşılama, çevrilmez. |
| letter delay | index * 70 ms | Karşılama animasyonunun kademesi. |
| `questions` | flow length - 2 | İlerleme noktası sayısı. |
| initial language | `en` | Sihirbazın başlangıç dili. |
| initial role | `main` | Önceden seçili rol. |
| initial access | `local` | Önceden seçili erişim. |
| region max length | 40 | Region girdisindeki sınır. |
| username | 3 ile 32, `[A-Za-z0-9_.\-]` | Tarayıcı tarafı kontrol; sunucu yine kontrol eder. |
| email max | 254 | Girdi sınırı. |
| password | 8 ile 128 | Her iki parola alanındaki girdi sınırı. |
| code | sekiz harf ve rakam | E-posta kodu girdisi. |
| endpoints | `POST /api/setup`, `POST /api/account/email/code`, `POST /api/account/email` | Yapılan backend çağrıları. |
| error codes handled | `invalid_username`, `username_taken`, `invalid_password`, `invalid_email`, `invalid_region`, `wrong_setup_token` | Kullanıcıyı bir adıma geri götürür; diğerleri `words.errors[code]` ya da `words.failed` kullanır. |

## Dikkat edilecek noktalar

- **Sonuna kadar sunucuya hiçbir şey ulaşmaz.** İleri geri gitmek bedavadır; ilk istek `finish` ya da `join` olur.
- **Region `games`, kurulum kodu `role` adımında yazılır ama ikisi de son çağrıda gönderilir.** `finish` ve `join`'in `invalid_region` ya da `wrong_setup_token` hatasından sonra kullanıcıyı `admin` yerine oraya göndermesinin nedeni budur. Alanlardan birini taşırsanız bu dalı güncelleyin.
- **Main akışı her zaman `verify` içerir.** Bir adım eklerseniz ya da çıkarırsanız `questions` (uzunluk eksi 2) ve ilerleme çubuğu değişir; bu formül yüzünden `done` ve `welcome` ilk ve son kalmalıdır.
- **Hata metni koda göre aranır.** `words.errors[body.error]` bulunamazsa `words.failed` kullanılır. Yeni bir backend hata kodu, `@/lib/i18n` içindeki `dictionaries` değerinin her dilinde bir satır gerektirir (bu parçada okunmadı), yoksa kullanıcılar genel mesajı görür.
- **Açılış sayfası, dokunulana kadar erişimi izler.** `landingTouched` hiçbir zaman sıfırlanmaz.
- **Parola bellekte tutulur ve** `resend` tarafından tekrar gönderilir. Kurulumdan sonra da state içinde kalır.
- **İlk ekranda sabit yazılmış metin vardır** (`Welcome`, `Hoş geldin`); dili izlemez.
- **Koruma bu klasörün dışındadır.** "Yalnızca bu makine, yalnızca kurulumdan önce" güvenliği burada değil, `proxy.ts` ve backend'dedir. Sayfanın kendisi ona ulaşan herkes için çizilir.
- **`navigator.clipboard`** güvenli bağlam (HTTPS ya da localhost) ister. Başarısızlığı yakalanmaz, bu yüzden `copied` hiç true olmaz. (Çağrı `void` ile yapılır, bu yüzden bir ret, yakalanmamış bir promise olur.)
- **Kurulumdan sonra oturum açma.** `verify` içindeki yorum, yöneticinin kurulumdan sonra zaten oturum açmış olduğunu söyler; bu, bu dosyada değil backend yanıtında (cookie) gerçekleşir (belirsiz: burada görünmüyor).

## Nasıl değiştirilir

1. **Main akışına bir adım eklemek** (örneğin "plan"): adını `flows.main` içinde doğru yere ekleyin; `SetupForm` içine bir `{step === "plan" && (<form>...)}` bloğu ekleyin; önceki adımın `go(...)` çağrısını ve yeni adımın geri düğmesini bağlayın; metinleri `dictionaries[*].setup` içine ekleyin; yeni alanı state'e ve `finish` gövdesine ekleyin (ve `backend/src/site/site.cpp` içindeki backend `setup` işlevinde ele alın).
2. **Yeni bir sunucu hata kodu eklemek**: her dilin `setup` sözlüğünde `errors` altına bir metin ekleyin. Hata daha önceki bir adımdaki bir alana aitse, `finish` içindeki `setStep("admin")` ya da `setStep("role")` koşullarına ekleyin.
3. **Yeni bir dil eklemek**: `@/lib/i18n` içindeki `languages` ve `dictionaries` değerlerine ekleyin; dil adımı onu otomatik listeler.
4. **Erişim adımına yeni bir anahtar eklemek**: bir `useState`, `unlimited` yanına bir `SwitchRow` ekleyin ve değeri `finish` JSON gövdesine koyun.
5. **Node katılma isteğini değiştirmek**: `join` gövdesini ve `members` türünü düzenleyin; backend `members` döndürmelidir, yoksa başarı kontrolü başarısız olur.
