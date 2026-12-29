# login modülünün mimarisi (`frontend/src/app/login`)

Kelimeler: Ansekai = oyun arka ucu platformu; panel = Next.js web uygulaması; ticket (bilet) = kod isteyen bir adımdan sonra arka ucun verdiği jeton; ikinci faktör = doğrulayıcı uygulama kodu; ön kayıt (pre-registration) = kayıt olmanın sadece istek bıraktığı site modu.

Fonksiyon ayrıntıları: [bölüm 1](../../../../guide/tr/frontend-app-login/part-1.md). Dizin: [README](../../../../guide/tr/frontend-app-login/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve nasıl konuşurlar

```
 tarayıcı --GET /login--> page.tsx (sunucu)
                           |- LeaveIfSignedIn --getCurrentUser()--> girişliyse yönlendir
                           |- Logo
                           '- Form --getSite()--> <AuthForm words mascot signUpOpen preRegistration>
                                                        |  (istemci, auth-form.tsx)
                                                        |--adım "second"--> CodeWindow, CodeBoxes (second-step.tsx)
                                                        |--fetch POST--> /api/auth/* (arka uç)
                                                        '--irisNavigate--> /dashboard veya dönüş adresi
 login.module.css üç .tsx dosyasını da biçimler.
```

- `page.tsx` bir sunucu bileşenidir. Sayfayı kimin görebileceğine karar verir (girişliler çıkar), dili ve bayrakları sunucu ayarlarından alır ve forma verir.
- `auth-form.tsx` bir istemci bileşenidir. Tüm form durumunu tutar ve arka uçla `fetch` ile konuşur.
- `second-step.tsx` ikinci faktör adımının iki parçasını tutan istemci dosyasıdır, admin tarafının kilit ekranı da onları kullanır: `CodeBoxes` (`inputMode="numeric"`, `autoComplete="one-time-code"`, `maxLength=6` olan tek saydam input üstüne çizilen altı kutu; altıncı rakam `onFull` çağırır, o da kodu hemen gönderir) ve `CodeWindow` (30 sn'lik TOTP penceresinin kalan saniyesini cihaz saatinden gösteren, 250 ms'de bir tıklayan halka, `role="timer"`).
- `lib/return-to.ts` (bu modülün dışında) `returnKey`, `safeReturn`, `takeReturn` tutar.

## Ana veri akışları

Giriş veya kayıt:

```
submit -> send(firstPath, {email,password,displayName[,acceptTerms]})
  answer.secondFactor -> adım "second" -> POST /api/auth/login/second {ticket,code}
                         (CodeBoxes altıncı rakamda kendisi gönderir; kurtarma modu: metin alanı ve düğme)
  answer.code         -> adım "code"   -> POST {firstPath}/code {ticket,code[,jam,jamCode]}
  durum 202           -> "bekliyor" kartı (ön kayıt)
  response.ok         -> irisNavigate(takeReturn() ?? "/dashboard")
  hata                -> words.errors[answer.error] ?? words.fallback
```

Şifremi unuttum:

```
adım "forgot" -> POST /api/auth/forgot {email} -> adım "reset"
adım "reset"  -> POST /api/auth/reset {ticket,code,password} -> tamam -> dashboard
```

Google: düz bir `<a href="/api/auth/google">`. Arka uç Google'a yönlendirir ve `/login` sayfasına `?error=<kod>` veya `?second=<64 hex bilet>` ile döner (ya da oturum açılır ve sayfa yönlendirir).

Dönüş adresi: sorgudaki `next` -> effect -> `safeReturn` -> `sessionStorage[returnKey]` -> başarıdan sonra `takeReturn()` (bir kez okunur, sonra silinir).

## Durum ve nerede durur

- Bellek (`AuthForm` içindeki React `useState`): `mode`, `displayName`, `email`, `password`, `showPassword`, `pending`, `typingPassword`, `error`, `waitingFor`, `step`, `ticket`, `codeFor`, `code`, `notice`, `accepted`, `recovery` (`changeStep` sıfırlar). `CodeBoxes` içinde: `focused`; `CodeWindow` içinde: `left`. Sayfa yenilenince kaybolur.
- Tarayıcı `sessionStorage`: yalnızca dönüş adresi (`returnKey`). try/catch içinde.
- URL: `error`, `second`, `next`. `second` bileti `history.replaceState` ile adres çubuğundan silinir.
- Sunucu ayarları: `getSite()` `language`, `signUp`, `preRegistration` verir.
- Veritabanı ve dosya: burada yok. Hesapları ve oturumları arka uç tutar.

## İş parçacıkları ve kilitler

Bu modülde yok. Yalnızca tarayıcının olay döngüsü var. `fetch` sürerken `pending` true olur; bu sırada gönder düğmeleri `disabled` olur, böylece çift gönderim engellenir. (unclear: ilk gönder düğmesine çok hızlı çift tıklamada `pending` çizilmeden iki istek gidebilir mi.)

## Nasıl bozulur ve nasıl toparlanır

- Ağ hatası: `fetch` hata fırlatır, `words.offline` gösterilir, `pending` sıfırlanır, kullanıcı tekrar dener.
- Gövde JSON değil: `answer` `null` olur; durum 202 veya ok değilse `words.fallback` gösterilir.
- Arka uç hata kodu: `words.errors` ile eşlenir; `second` adımında `wrong_code` ve `code_expired` için `words.secondWrong` / `words.secondExpired` kullanılır. `second` adımında kurtarma modu dışında başarısız bir gönderimden sonra kod temizlenir, altı kutu boş başlar.
- `sessionStorage` kapalı: yok sayılır, dönüş adresi kaybolur.
- Cihaz saati yanlış: `CodeWindow` yanlış sayı gösterir; gönderilen hiçbir şey ona bağlı değildir.
- Başarı: sayfa çıkarken `pending` bilerek true kalır.
- Süresi dolan bilet: kullanıcı geri döner (`changeStep`) ve yeniden giriş yapar.

## Güvenlik sınırları

- Güvenir: tüm kararlar için arka uca. Form yalnızca cevaplarını izler.
- İstemcide denetler: `safeReturn` (yalnızca `/connect?request=<uuid>`, `?code=` olan ya da olmayan `/jam/<ad>` ve `?jam=` ile `&code=` olan ya da olmayan `/dashboard/jams`, bkz. [return-to.ts](../../../../guide/tr/frontend-lib/part-2.md#export-function-safereturnvalue)), `second` sorgusu `^[0-9a-f]{64}$` olmalı. Bu, açık yönlendirmeye (open redirect) karşı korumadır.
- Girdi sınırları (`maxLength`, `minLength`, `pattern`) sadece tarayıcı öznitelikleridir, kapı değildir. Arka uç da denetlemelidir.
- Şifre React durumu dışında saklanmaz; forgot ve 202 sonrası temizlenir.
- `{email}` içeren metinler HTML olarak değil, React metni olarak eklenir.

## Başarım sınırları

Küçük sayfa: ziyaret başına bir sunucu ayarı okuması ve bir oturum denetimi; ikisi de `Suspense` içinde, böylece kabuk önce görünür. Maskot resmi `priority`. Adım başına bir `fetch`. İkinci adım görünürken `CodeWindow` 250 ms'lik bir interval çalıştırır. (unclear: ölçülmüş sayı; kodda yok.)

## Nasıl test edilir

Bu modül için frontend içinde birim test dosyası yok. Çağırdığı arka uç rotaları `Ansekai/backend/tests/e2e/` altındaki Python e2e testleriyle sınanır; özellikle `security.py` (giriş, ikinci faktör biletleri, kurtarma kodları), ayrıca `accounts.py` ve `website.py`.

## Nasıl eklenir / değiştirilir

1. Yeni metin: `frontend/src/lib/i18n.ts` içinde `english.login` ve `turkish.login` ikisine de anahtarı ekleyin, sonra `words.<key>` kullanın. İkinci adım şunları kullanır: `secondTitle`, `secondOpen`, `secondApps`, `secondLeft`, `secondDigits`, `secondRecovery`, `secondRecoveryText`, `secondUseRecovery`, `secondUseApp`, `secondWrong`, `secondExpired`, `signIn`. İkinci adımın görünümü: kutular ve pencere `second-step.tsx` içinde, sınıfları (`from`, `window`, `boxes`, `box`, `boxFilled`, `boxCurrent`, `boxInput`) `login.module.css` içinde; azaltılmış hareket kuralları medya bloğunun sonunda.
2. Yeni arka uç hata kodu: iki dilde de `login.errors` içine ekleyin.
3. Yeni adım: `type Step`e ekleyin, `AuthForm` JSX'ine bir dal ekleyin, `send`e bir `codeStep` geçin, `submitCode`u genişletin, `login.module.css`e stil ekleyin.
4. Başka dönüş adresi: `lib/return-to.ts` içindeki `safeReturn`ü değiştirin, sıkı tutun.
5. Yeni sağlayıcı: Google bağlantısının yanına düz bir `<a href="/api/auth/<provider>">` ekleyin; arka uç zaten işlenen kodlarla geri yönlendirmelidir.
6. Sayfa kurallarını değiştirmeden önce `frontend/AGENTS.md` okuyun (bu Next.js sürümü farklı; `searchParams` bir Promise).
