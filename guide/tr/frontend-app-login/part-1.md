# frontend-app-login — bölüm 1: giriş sayfası (page.tsx ve auth-form.tsx)

## Bu bölüm nedir

Ansekai oyun arka ucu (backend) platformudur. Web paneli ("frontend") bir Next.js uygulamasıdır. Bu modül, panelin `/login` sayfasıdır. Bir kişinin giriş yaptığı, hesap oluşturduğu, yeni parola istediği veya ikinci faktör kodunu yazdığı tek sayfadır.

`Ansekai/frontend/src/app/login` klasöründe dört dosya vardır. `page.tsx` bir sunucu bileşenidir (server component): sunucuda çalışır, kişinin zaten giriş yapıp yapmadığına bakar, site ayarlarını okur ve metinleri ile bayrakları forma verir. `auth-form.tsx` bir istemci bileşenidir (client component, `"use client"`): tarayıcıda çalışır ve tüm form mantığını tutar. `second-step.tsx` ikinci faktör adımının altı kod kutusunu ve 30 saniyelik penceresini tutar. `login.module.css` ikisinin ortak CSS modülüdür (bkz. Dosyalar bölümü).

Form veritabanıyla hiç konuşmaz. Yalnızca `fetch` ile arka uç auth rotalarını (`/api/auth/...`) çağırır ve cevabı izler. Tüm metinler `words` sözlüğünden gelir (`@/lib/i18n` içindeki `Dictionary["login"]`, İngilizce ve Türkçe), bu yüzden bu dosyada neredeyse hiç sabit yazılmış metin yoktur.

## Baştan sona nasıl çalışır

```
browser GET /login?next=...&error=...&second=...
   |
   v
LoginPage (server)
   |- <Suspense> LeaveIfSignedIn  -> getCurrentUser(); if signed in: redirect(safeReturn(next) ?? "/dashboard")
   |- <Logo>
   '- <Suspense> Form -> getSite() -> <AuthForm words mascot signUpOpen preRegistration>
                                          |
                          step = "form" (tabs: sign in / sign up, Google link, email+password)
                               | POST /api/auth/login  or  /api/auth/register
                               |
     answer has secondFactor ----> step "second" --> POST /api/auth/login/second
     answer has code (a mail) ---> step "code"   --> POST {login|register}/code
     status 202 (pre-registration)-> "waiting" card
     response.ok ----------------> irisNavigate(takeReturn() ?? "/dashboard")

   "Forgot password": step "forgot" -> POST /api/auth/forgot -> step "reset" -> POST /api/auth/reset
```

Burada kullanılan terimler:
- **Ticket** (bilet): Arka ucun, e-postayla kod gönderen bir adımdan sonra verdiği jeton (token). Kodla birlikte geri gönderilir; böylece arka uç kodun hangi denemeye ait olduğunu bilir.
- **İkinci faktör** (second factor): Doğrulayıcı uygulamadan (authenticator app) gelen ek kod; uygulaması olan hesaplar için (uygulamalı yönetici).
- **Ön kayıt** (pre-registration): Kayıt olmanın yalnızca bir istek bıraktığı, onaylanana kadar oturum açılmadığı bir site modu.
- **Iris**: Panelin sayfa geçiş animasyonu. `irisNavigate`, sayfadan koddan çıkar; tıklanmış bir bağlantı gibi davranır.

Tarayıcıdaki olayların sırası:
1. Bileşen sorgu dizesini (query string) okur: `error` (başarısız bir Google girişinin kodu), `second` (uygulamalı bir hesabı Google buraya geri gönderdiğinde gelen 64 hex karakterlik bilet), `next` (girişten sonra gidilecek yer).
2. Bir efekt (effect) `next` değerini, `safeReturn` kontrolünden geçerse `sessionStorage` içine kaydeder. Başka bir efekt bileti adres çubuğundan kaldırır.
3. Kullanıcı formu doldurur; `submit`, `send` işlevini çağırır. `send`, bir sonraki adımı cevaba göre belirler.
4. Başarıda `irisNavigate`, kaydedilmiş dönüş adresine veya `/dashboard` sayfasına gider.

## Dosyalar

### `Ansekai/frontend/src/app/login/page.tsx` — sunucu sayfası: koruma, ayarlar, yerleşim

Bir sunucu bileşenidir. Sayfa başlığını ayarlar, giriş yapmış kullanıcıları yönlendirir ve yerleşimi çizer (logolu üst bölüm, formlu ana bölüm). Veri gerektiren parçalar `<Suspense>` içindedir; böylece iskelet önce gösterilebilir.

#### `metadata`
`Metadata` türünde dışa aktarılan sabit. Başlık sabit `"Sign in · Ansekai"` metnidir (çevrilmez). Next.js bunu okur.

#### `LeaveIfSignedIn({ searchParams })` (özel async bileşen)
`searchParams` değerini Promise olarak alır (bu sürümdeki Next.js biçimi). `@/lib/auth` içinden `getCurrentUser()` çağırır. Kullanıcı varsa `redirect(...)` ile `safeReturn(next) ?? "/dashboard"` adresine gider. Yoksa `null` döndürür (hiçbir şey çizmez). Neden: geçerli oturumu olan kişinin giriş sayfasında işi yoktur ve kullanıcıyı girişe yollayan bir program (örneğin OAuth/MCP istemcisi) onu kendi onay sayfasına ulaştırmış olur. Yalnızca `LoginPage` çağırır. Yan etki: oturumu okur (`getCurrentUser` içinde cookie/arka uç çağrısı). Uç durum: güvenli desene uymayan `next` yok sayılır, bu yüzden `/dashboard` sayfasına gidilir.

#### `Form()` (özel async bileşen)
`@/lib/site` içinden `getSite()` çağırır ve `AuthForm` bileşenini şu değerlerle çizer: `words = dictionaries[site.language].login`, `mascot = pictureAlt[site.language].dragon`, `signUpOpen = site.signUp`, `preRegistration = Boolean(site.preRegistration)`. Neden: dil ve kaydın açık olup olmadığı bu sunucunun ayarlarıdır (kurulum sihirbazı / yönetici ayarları), tarayıcı karar vermez. Yalnızca `LoginPage` çağırır.

#### `LoginPage({ searchParams })` (varsayılan dışa aktarım)
Sayfanın kendisi. `PageProps<"/login">` ile tiplenmiştir; `searchParams` değerini `Promise<{ next?: string }>` olarak dönüştürür (cast). Bir `div.page` çizer; içinde: `LeaveIfSignedIn` çevresinde bir `Suspense` (fallback `null`); `<Logo href="/" />` içeren bir `header`; `Form` çevresinde `Suspense` olan bir `main`, bunun fallback değeri boş bir `div.card` olup kart şekli zıplamasın diye konur. Kendi yan etkisi yoktur.

### `Ansekai/frontend/src/app/login/auth-form.tsx` — giriş / kayıt / sıfırlama / kod formunun tamamı

Bir istemci bileşenidir. Durum (state) React `useState` içinde tutulur. Tek bir kart, `waitingFor` ve `step` değerlerine göre şu görünümlerden birini gösterir:
- `waitingFor` dolu: "istek alındı" kartı (ön kayıt tamamlandı).
- `step === "forgot"`: sıfırlama kodunun gönderileceği e-postayı iste.
- `step === "second"`: doğrulayıcı uygulama kodunu altı kutuya yaz, ya da `recovery` açıkken bir kurtarma kodu yaz.
- `step === "code"` veya `"reset"`: e-postayla gelen kodu yaz (reset ayrıca yeni parolayı da ister).
- diğer durumlar (`"form"`): sekmeler, Google düğmesi ve e-posta/parola formu.

Bilinmesi gereken importlar: `LegalLinks` (bir metindeki adları yasal sayfalara bağlantıya çevirir), `irisNavigate` (sayfa geçişi), `@/lib/return-to` içinden `returnKey`, `safeReturn`, `takeReturn`, `@/lib/came-from` içinden `cameFrom` (bağlantının etiketi, kayıtla ve Google'a birlikte gider), `Image` (maskot), `useSearchParams` ve `./second-step` içinden `CodeBoxes`, `CodeWindow`.

#### `type Mode`
`"signin" | "signup"`. İlk adımda hangi sekmenin etkin olduğu.

#### `type Step`
`"form" | "code" | "forgot" | "reset" | "second"`. Hangi görünümün gösterildiği. Giriş ve kayıt, e-postayla gelen bir `code` bekler; yeni parola önce e-posta ister (`forgot`) sonra `reset` gelir; uygulaması olan bir yönetici kodunu `second` adımında verir.

#### `type Answer`
Auth rotalarının cevabının şekli: `{ error?: string; code?: { ticket, email }; secondFactor?: { ticket } } | null`. Gövde JSON değilse `null`.

#### `AuthForm({ words, mascot, signUpOpen, preRegistration })` (dışa aktarılan bileşen)
Prop'lar: `words` çevrilmiş giriş sözlüğüdür; `mascot`, resmin ne gösterdiğini onu göremeyenlere söyler; `signUpOpen` kayıt sekmesini etkinleştirir; `preRegistration` metinleri ve kayıt akışını değiştirir. Yalnızca `page.tsx` (`Form`) kullanır.

Render başında hesaplanan değerler:
- `redirectError`: `error` sorgu değeri. Doluysa ve `pre_registration_pending` değilse, başlangıçtaki `error` durumu `words.errors[redirectError] ?? words.fallback` olur.
- `secondFromGoogle`: `second` sorgu değeri tam olarak 64 küçük harfli hex karakter ise o değer, değilse `""`. Doluysa form `second` adımında, bu değer bilet olarak başlar.
- `waitingFromGoogle`: `error` değeri `pre_registration_pending` olduğunda true (yalnızca istek bırakan bir Google kaydı). İlk adımda hata yerine bir bildirim gösterir.
- `invited`: dönüş adresindeki game jam ve kodu (`invitation`, `next` içinden ya da saklanandan), yoksa `null`. Kayıt ikisini de e-postayla gelen kodla birlikte gönderir, Google bağlantısı onları sorgusunda taşır. Arka uç o zaman ön kayıt açıkken de hesabı hemen oluşturur.
- `waitlist`: ön kayıt açık ve kimse `invited` değil. Form yalnızca o zaman bir istekten söz eder.

Durum değişkenleri: `mode`, `displayName`, `email`, `password`, `showPassword`, `pending` (bir istek yolda), `typingPassword` (parola alanı odakta; maskot için kullanılır), `error`, `waitingFor` (az önce giden ön kaydın e-postası), `step`, `ticket`, `codeFor` (kodun gönderildiği e-posta), `code`, `notice` (yeşil bilgi satırı), `accepted` (şartlar onay kutusu), `recovery` (ikinci adım uygulama kodu yerine kurtarma kodu alır).

Efektler:
- Efekt 1 (`searchParams` değerine bağlı): `safeReturn(searchParams.get("next"))`; geçerliyse `returnKey` altında `sessionStorage` içine kaydeder (try/catch içinde, depolama engellenmiş olabilir). Neden depoda: giriş Google üzerinden gidip dönebilir ve sorgu dizesi kaybolur.
- Efekt 2 (`secondFromGoogle` değerine bağlı): URL ile bir bilet geldiyse `history.replaceState` sorguyu kaldırır; böylece bilet adres çubuğunda kalmaz.

Türetilenler: `signingUp = mode === "signup"`; `firstPath` kayıt sırasında `/api/auth/register`, aksi halde `/api/auth/login` olur.

#### `changeMode(next)`
`mode` değerini ayarlar ve `error` değerini temizler. İki sekme ve bekleme kartının "geri" düğmesi kullanır.

#### `changeStep(next)`
`step` değerini ayarlar, `error` ile `notice` değerlerini ve `code` değerini temizler, `recovery` değerini kapatır. Geri / unuttum düğmeleri ve 202 durumu için `send` kullanır.

#### `send(path, body, codeStep = "code")` (async, boolean döndürür)
Arka uçla konuşan tek yer. `pending` değerini ayarlar, `error` ve `notice` değerlerini temizler, `path` adresine JSON POST eder. Cevap `.json().catch(() => null)` ile çözülür. Sonra şu sırayla:
1. `answer.secondFactor`: biletini saklar, `second` adımına geçer, kodu temizler, `pending` değerini kapatır, `true` döndürür.
2. `answer.code`: biletini saklar, `codeFor = answer.code.email` yapar, `codeStep` adımına geçer (varsayılan `"code"`, unuttum için `"reset"`, ikinci adımdan çağrıldığında `"second"`), `true` döndürür.
3. HTTP 202: ön kayıt durumudur. `waitingFor` değerini `codeFor || email` yapar, parolayı temizler, `changeStep("form")` çağırır, `true` döndürür.
4. `response.ok`: ikinci adımda uygulamanın kodu kullanılmış olarak hatırlanır (`@/lib/app-code` içindeki `spendCode`, admin tarafı onu böylece bilir), sonra `irisNavigate(takeReturn() ?? "/dashboard")`, `true` döndürür. `pending` bilerek true kalır, sayfa ayrılıyor.
5. Aksi halde hata: yerel bir `second` eşlemesi `wrong_code` ve `code_expired` değerlerini `words.secondWrong` / `words.secondExpired` metinlerine çevirir, ama yalnızca `step === "second"` iken (uygulama kodu e-postada değildir). Yoksa `words.errors[answer.error]`, o da yoksa `words.fallback`. `second` adımında `recovery` kapalıysa ardından kod temizlenir; böylece altı kutu bir sonraki kod için boş kalır (kurtarma kodu kalır, yazım hatası düzeltilebilsin).
Ağ hatası (`fetch` fırlatırsa) `words.offline` metnini ayarlar. Sonunda `pending` değerini false yapar ve `false` döndürür.
`submit`, `submitCode`, `submitForgot`, `sendAgain` tarafından çağrılır.

#### `submit(event)`
İlk formun işleyicisi. `preventDefault` çağırır, `code` değerini temizler, `{ email, password, displayName }` değerlerini `firstPath` adresine gönderir; yalnızca kayıt sırasında ek olarak `acceptTerms: accepted` gönderir. `displayName` değerinin girişte de gönderildiğine dikkat: arka uç alır ama yalnızca kayıt için gerekir; (belirsiz: giriş rotasının bunu yok sayıp saymadığı).

#### `submitCode(event)`
Kod görünümlerinin işleyicisi. Adıma göre: `second`, `{ ticket, code }` değerlerini `/api/auth/login/second` adresine gönderir (codeStep `"second"`); `reset`, `{ ticket, code, password }` değerlerini `/api/auth/reset` adresine gönderir; diğer durumlarda `{ ticket, code }` değerlerini `${firstPath}/code` adresine gönderir (yani hâlâ seçili sekmeye göre `/api/auth/login/code` veya `/api/auth/register/code`).

#### `submitForgot(event)`
Parolayı temizler, `{ email }` değerini sonraki adım `"reset"` ile `/api/auth/forgot` adresine gönderir.

#### `sendAgain()` (async)
"Yeni kod gönder". `reset` adımında unuttum çağrısını tekrarlar; diğer durumlarda ilk adımı tekrarlar (aynı alanlarla giriş veya kayıt). Yeni kodla birlikte yeni bir bilet gelir. `send` true döndürdüyse kodu temizler ve `words.codeSentAgain` metnini gösterir. Dikkat: tekrar farklı bir adıma götürürse (örneğin `second`), bildirim yine de ayarlanır; `send` önce bunu temizler ama sonra yeniden ayarlanır.

#### `passwordField(fresh)` (iç render yardımcısı)
Parola etiketi + girişi + göster/gizle düğmesini döndürür. `fresh` true ise yeni parola demektir: `autoComplete="new-password"`, `minLength=8`, placeholder `words.newPassword`; aksi halde `current-password` ve `words.yourPassword`. `maxLength` ikisinde de 128'dir. Odak/odak kaybı `typingPassword` değerini değiştirir. Düğme `showPassword` değerini değiştirir (`aria-pressed`).

#### `errorLine` (iç JSX sabiti)
`error` metnini gösteren bir `<p role="alert">`. `key={error}` olduğundan yeni bir mesaj öğeyi yeniden bağlar (remount) ve CSS animasyonunu baştan oynatır (key'den varsayıldı; (belirsiz: animasyon CSS içinde yaşıyor)).

#### Döndürülen JSX
- Maskot `Image` (`/characters/dragon.webp`, 720x900, `priority`, alt metni `mascot` prop'udur; `page.tsx` onu sitenin dilinde `pictureAlt`'tan verir). Sınıflar: `typingPassword && !showPassword` iken `ducked` (gizli parola yazılırken maskot saklanır), `pending` iken `hopping`.
- Kart, yukarıda sayılan beş görünümden biri. Bekleme kartı bir onay simgesi, `preDoneTitle`, `{email}` değiştirilmiş `preDoneText` ve `waitingFor` değerini temizleyip giriş sekmesine dönen `preBack` düğmesini gösterir.
- E-posta kodu görünümleri: giriş `pattern="[0-9 ]{6,7}"`, `maxLength=7`, sayısaldır. Düğmeler: gönder, "tekrar" (`pending` iken devre dışı) ve "geri" (`reset` içinden `forgot` adımına, diğer durumlarda `form` adımına gider).
- `second` görünümü: başlık `words.secondTitle`; simge ve iki satırlı lavanta renkli bir `.from` satırı: telefon simgesi, `secondOpen` ve `secondApps` (küçük) ile sağda `CodeWindow` (etiket `secondLeft`), ya da kurtarma modunda anahtar simgesi, `secondRecovery` ve `secondRecoveryText`, pencere yok. Altında `CodeBoxes` (etiket `secondDigits`, `pending` iken `disabled`, `onFull` hemen gönderir), ya da kurtarma modunda `secondRecovery` etiketli bir metin alanı (`maxLength=24`, `autoComplete="off"`, placeholder `abcd-ef12-3456-7890`, `autoFocus`). Sonra hata satırı, `words.signIn` gönder düğmesi (`pending` iken `words.wait`) ve "geri" (`form` adımına) ile `recovery` değerini çeviren, kodu ve hatayı temizleyen `secondUseRecovery` / `secondUseApp` düğmesini içeren bir `.links` satırı. Burada "tekrar" düğmesi yoktur. `forgot` görünümünde bir e-posta girişi (`type="email"`), bir gönder düğmesi ve `form` adımına dönen bir "geri" düğmesi vardır. `Site` (`getSite()` türü) `lib/site-fetch.ts` içinde tanımlıdır ve `lib/site.ts` tarafından yeniden dışa aktarılır.
- İlk adım: başlık (ön kayıt başlığı, katılma başlığı veya "tekrar hoş geldin"), Google bildirimi, sekmeler (`role="group"`; `signUpOpen` false iken kayıt sekmesi `disabled` olur ve `closedSignUp` araç ipucu (tooltip) gösterir; etiketi `preRegister` veya `create`), düz bir `<a href="/api/auth/google">`, `invited` olan için `?jam=&jamCode=` ile (tam sayfa gezinmesi, çünkü arka uç Google'a yönlendirir), `LegalLinks` ile şartlar metni, bir ayırıcı, sonra form: isteğe bağlı ipucu (ön kayıt), açılıp kapanabilen ad alanı (`data-open={signingUp}`, kapalıyken odaklanamasın diye `tabIndex` -1), e-posta (kayıtta `email` türü, girişte `text`, çünkü giriş e-posta veya kullanıcı adı kabul eder, etiket `emailOrName`), parola, bir "unuttum" bağlantısı (yalnızca giriş), şartlar onay kutusu (yalnızca kayıt, `required`), hata satırı ve gönder düğmesi.

### `Ansekai/frontend/src/app/login/second-step.tsx` — altı kod kutusu ve 30 saniyelik pencere

`second` adımının bir input'tan fazlasını çizen iki parçasını tutan istemci bileşeni dosyası (`"use client"`). İkisini de `auth-form.tsx` import eder. Stiller `login.module.css` içinden gelir.

#### `CodeBoxes({ value, label, disabled, focus, onChange, onFull })` (dışa aktarılan bileşen)
Tek bir gerçek input'un üstüne çizilen altı kutu. Prop'lar: `value` şimdiye kadarki kod (formun `code` değeri), `label` input'un `aria-label` değeri (`words.secondDigits`), `disabled` `pending` değeridir, `focus` (varsayılan true) odağı kutulara verir, admin tarafının kilit ekranı önce parola geldiği için onu kapatır, `onChange` yeni kodu alır, `onFull` kod altı haneye ulaşınca kodu alır. İç durum: `focused` (input odakta).
- Input (`.boxInput`) `position: absolute` ile kutuların üstünde, saydam ve `opacity: 0` durur; kutuların herhangi bir yerine dokunmak ona yazar. `type="text"`, `name="code"`, `inputMode="numeric"` (telefonda sayı klavyesi), `autoComplete="one-time-code"` (telefonun önerdiği kod), `maxLength={6}`, `required`, `autoFocus` içerir. Yazmak, yapıştırmak ve önerilen kod hepsi ona düşer; kutular yalnızca onu çizer.
- Her değişiklik yalnızca rakamları ve ilk altısını tutar (`replace(/\D/g, "").slice(0, 6)`), `onChange` çağırır ve altı hanede hemen `onFull` çağırır. `auth-form.tsx`, `send` ile `{ ticket, code }` değerlerini `/api/auth/login/second` adresine gönderen bir `onFull` verir (codeStep `"second"`); kullanıcı düğmeye basmaz.
- Kutu sınıfları: her zaman `.box`, rakam tutan kutuda `.boxFilled`, input odaktayken sıradaki boş kutuda `.boxCurrent` (bir halka ve `::after` ile çizilen yanıp sönen imleç). Kutular `aria-hidden`; ekran okuyucular yalnızca input'u görür.
- Uç durum: yedinci rakam veya harfler atılır. `123 456` yapıştırmak `123456` olur ve hemen gönderilir.

#### `CodeWindow({ label })` (dışa aktarılan bileşen)
Doğrulayıcı uygulamadaki kodun kalan saniyesini gösteren küçük bir halka. TOTP kodları saate göre her 30 saniyede değişir, bu yüzden cihaz saatinden `30 - (floor(now / 1000) % 30)` sayar. İç durum: `left` (ilk tıktan önce null; böylece sunucu render'ı dolu halka gösterir, sayı göstermez). Bir efekt hemen ve sonra `setInterval` ile her 250 ms'de tıklar, bileşen kalkınca zamanlayıcıyı temizler. Halka yarıçapı 15 olan iki SVG çemberidir (uzunluk 94.25 = 2π·15): beyaz bir iz ve `strokeDashoffset` değeri `94.25 * (1 - left / 30)` olan `var(--brand)` bir yay. Span `role="timer"` ve `aria-label={label}` (`words.secondLeft`) içerir. Dikkat: cihaz saatine güvenir; saatleri farklı olan telefon ve bilgisayar farklı pencere gösterir ve arka uç önceki veya sonraki pencerenin kodunu kabul edebilir (belirsiz: arka ucun izin verdiği kayma bu dosyada yok).

### `Ansekai/frontend/src/app/login/login.module.css` — giriş sayfasının stilleri

Tek satırda: sayfa yerleşimi, header/main, maskot ve onun ducked/hopping animasyonları, kart, başlık, sekmeler, Google düğmesi, ayırıcı, form alanları, parola kutusu, hata, açılır-kapanır alan (collapse), gönder, kod girişi, bağlantılar, unuttum, accept (şartlar onay kutusu), şartlar, ipucu, bildirim ve tamamlandı kartı içeren CSS modülü. İkinci adım şunları ekler: `.from` (lavanta satır), `.window` (halka; üstten başlasın diye -90deg döndürülür), `.boxes`, `.box`, `.boxFilled`, `.boxCurrent` (halka ve yanıp sönen imleç, `@keyframes caret`) ve `.boxInput` (kutuların üstündeki saydam input; iOS yakınlaştırmasın diye `font-size: 16px`); `prefers-reduced-motion` altında kutu ve halka geçişleri ile imleç yanıp sönmesi kapanır. (Bu bölüm için tamamı okunmadı; sınıf adları dosyadan listelendi.)

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `returnKey` | `"ansekai-return"` | dönüş adresini tutan sessionStorage anahtarı (`@/lib/return-to` içinden) |
| güvenli dönüş desenleri | `^/connect\?request=[0-9a-f-]{36}$`, `?code=` olan ya da olmayan `/jam/<ad>`, `?jam=` ile `&code=` olan ya da olmayan `/dashboard/jams` | yalnızca bir programın onay sayfası, bir game jam'in sayfası ve paneldeki game jam'ler dönüş adresi olabilir |
| `second` sorgu deseni | `^[0-9a-f]{64}$` | geçerli bir Google ikinci faktör biletinin görünümü |
| parola uzunluğu | en az 8 (yeni parola), en çok 128 | yalnızca input öznitelikleri |
| e-posta kodu | `[0-9A-Za-z \-]{8,10}`, en çok 10 karakter | sekiz harf ve rakam, araya boşluk ya da tire girebilir, örn. `K7QM 4TXP` |
| ikinci kod | `CodeBoxes` içinde 6 rakam, kurtarma kodu olarak en çok 24 karakter | doğrulayıcı kodu veya kurtarma kodu |
| TOTP penceresi | 30 sn, 250 ms'de bir tıklar | `CodeWindow` cihaz saatinden sayar |
| görünen ad | en çok 80 | input özniteliği |
| varsayılan hedef | `/dashboard` | dönüş adresi olmadan girişten sonra |
| `/api/auth/login`, `/register` | ilk adım | e-posta kodu için `+ /code` |
| `/api/auth/login/second` | ikinci faktör | |
| `/api/auth/forgot`, `/api/auth/reset` | parola sıfırlama | |
| `/api/auth/google` | Google ile giriş | düz bağlantı |
| `site.signUp`, `site.preRegistration`, `site.language` | `getSite()` içinden | kayıt açık/kapalı, ön kayıt modu, dil |

## Isıran şeyler

- Yukarıdaki sınırlar yalnızca tarayıcı öznitelikleridir. Arka uç da bunları denetlemelidir; bu modüle bir kapı olarak güvenilemez.
- `safeReturn`, açık yönlendirmelere (open redirect) karşı korumadır. Asla gevşetilmemeli, denetlenmemiş bir `next` adresine asla gidilmemelidir.
- `send`, başarılı gezinmeden sonra `pending` değerini bilerek true bırakır. `irisNavigate` sonrasına kod eklerseniz bunu unutmayın.
- 202 dalı gösterilen e-posta için `codeFor || email` değerine dayanır; doğrudan kayıtta `codeFor` boş olabilir, bu yüzden `email` kullanılır.
- `step`'e bağlı hata eşlemesi: `wrong_code` metni `second` adımında farklıdır. `send` kullanan yeni bir adım burada hesaba katılmalıdır.
- `CodeBoxes` altıncı rakamda kendiliğinden gönderir. Yanlış kod kutuları temizler, yani her deneme altı yeni rakam ister; `pending` iken input devre dışıdır, bu yüzden biri yoldayken ikinci gönderim başlayamaz.
- `CodeWindow` sunucunun değil cihazın saatini kullanır. Yanlış saat yanlış sayı gösterir ama gönderilen hiçbir şeyi değiştirmez.
- URL'deki bilet (`second`) `replaceState` ile kaldırılır, ama önce render sırasında okunur; bu sıra korunmalıdır.
- `sessionStorage` fırlatabilir (gizli mod); hem okumalar hem yazmalar try/catch içindedir. Bu korunmalıdır.
- `{email}` içeren metinler `String.replace` ile yalnızca ilk geçtiği yerde değiştirilir.
- Kayıt sekmesi metni: ön kayıtta etiket ve düğme değişir, arka uç oturum yerine 202 cevabı verir. Bir game jam'in koduyla gelen için öyle değildir (`waitlist`).
- İstemci bileşeninde `useSearchParams`, üst bileşende `Suspense` ister; bunu `page.tsx` sağlar.
- `Image` `priority` değerindedir, `alt` metni sunucu sayfasından yazılarla birlikte gelir.
- Bu Next.js sürümü bilinenden farklıdır (bkz. `Ansekai/frontend/AGENTS.md`): `searchParams` bir Promise'tir ve `PageProps<"/login">` kullanılır; sayfa kurallarını değiştirmeden önce `node_modules/next/dist/docs/` klasörünü okuyun.

## Nasıl değiştirilir

1. **Yeni bir metin eklemek**: anahtarı `Ansekai/frontend/src/lib/i18n.ts` içinde hem `english.login` hem `turkish.login` altına ekleyin (`Dictionary` türü ikisini de zorunlu kılar), sonra `auth-form.tsx` içinde `words.<key>` kullanın.
2. **Yeni bir arka uç hata kodu eklemek**: iki dilde de `i18n.ts` içindeki `login.errors` altına ekleyin; `send`, `answer.error` değerini zaten `words.errors[...]` ile eşler ve varsayılan olarak `words.fallback` kullanır.
3. **Yeni bir adım eklemek (örneğin yeni bir doğrulama)**: `type Step` içine ekleyin, `AuthForm` JSX'inde bir görünüm dalı ekleyin, `send` işlevine bir `codeStep` geçirerek sonraki adımı seçin ve `submitCode` işlevini genişletin. Stillerini `login.module.css` dosyasına ekleyin.
4. **Başka bir dönüş adresine izin vermek**: `Ansekai/frontend/src/lib/return-to.ts` içindeki `safeReturn` işlevini düzenleyin (`components/motion/return-after-sign-in.tsx` ile ortaktır). Deseni sıkı tutun.
5. **Yeni bir giriş sağlayıcısı eklemek**: ilk adımda Google bağlantısının yanına bir düz `<a href="/api/auth/<provider>">` daha ekleyin ve arka ucun, zaten işlenen kodlarla `/login?error=...` veya `?second=...` adresine geri yönlendirmesini sağlayın.
