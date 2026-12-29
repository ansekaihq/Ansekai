# frontend-app-login: giriş sayfası

## Bu modül nedir

Ansekai bir oyun arka ucu (backend) platformudur. Web paneli ("frontend") bir Next.js uygulamasıdır. Bu modül panelin `/login` sayfasıdır. Bir kişinin giriş yaptığı, hesap açtığı, yeni şifre istediği veya ikinci faktör kodunu (doğrulayıcı uygulamadan gelen kod) yazdığı tek sayfadır.

Klasör `Ansekai/frontend/src/app/login`. İçinde dört dosya var: bir sunucu sayfası, bir istemci formu, ikinci faktör adımının kod kutuları ve bir CSS modülü.

## Sistemde nerede durur

- Onu kim çağırır: `/login` açan tarayıcı. Başka sayfalar ve arka uç da buraya yollar: dashboard ve korunan sayfalar `/login`e yönlendirir (bkz. `frontend/src/proxy.ts`), Google girişi `/login?error=...` veya `/login?second=...` ile geri döner. Bir program (OAuth / MCP istemcisi) kullanıcıyı `?next=/connect?request=<id>` ile yollayabilir.
- Sunucu tarafında neyi çağırır: `@/lib/auth` içinden `getCurrentUser()`, `@/lib/site` içinden `getSite()`, `@/lib/i18n` içinden `dictionaries`, `@/lib/return-to` içinden `safeReturn` ve `Logo` bileşeni.
- Tarayıcıda neyi çağırır: yalnızca arka ucun auth rotalarına `fetch` ile: `/api/auth/login`, `/api/auth/register`, bunların `/code` rotaları, `/api/auth/login/second`, `/api/auth/forgot`, `/api/auth/reset` ve `/api/auth/google` için düz bir bağlantı. Veritabanıyla hiç konuşmaz. Çıkmak için `irisNavigate` (sayfa geçişi) kullanır.

## Dosya ve bölüm haritası

| Dosya | İçeriği | Bölümde nerede |
|---|---|---|
| [`page.tsx`](../../../frontend/src/app/login/page.tsx) | sunucu sayfası: `metadata`, `LeaveIfSignedIn`, `Form`, `LoginPage` | [bölüm 1](part-1.md#ansekaifrontendsrcapploginpagetsx--sunucu-sayfası-koruma-ayarlar-yerleşim) |
| [`auth-form.tsx`](../../../frontend/src/app/login/auth-form.tsx) | istemci formu: `Mode`, `Step`, `Answer` tipleri; `AuthForm`, `changeMode`, `changeStep`, `send`, `submit`, `submitCode`, `submitForgot`, `sendAgain`, `passwordField`, `errorLine` | [bölüm 1](part-1.md) |
| [`second-step.tsx`](../../../frontend/src/app/login/second-step.tsx) | ikinci faktör adımının parçaları: `CodeBoxes` (tek input üstünde altı kutu, altıncı rakamda gönderir), `CodeWindow` (30 sn'lik TOTP penceresinin kalan saniyesi). Admin tarafının [kilit ekranı](../frontend-app-admin/part-3.md#unlocktsx--admin-tarafını-açmak) ikisini de kullanır | [bölüm 1](part-1.md) |
| [`login.module.css`](../../../frontend/src/app/login/login.module.css) | sayfanın stilleri (düzen, maskot, kart, sekmeler, alanlar, kod kutusu, kod kutuları ve pencere, bitti kartı) | [bölüm 1](part-1.md) |

(Başlık bağlantıları Türkçe başlıklara göre değişir; tam yer için [bölüm 1](part-1.md) içindeki dosya başlıklarına bakın.) Bölüm 1 ayrıca ayarlar ve sınırlar, dikkat edilecekler ve nasıl değiştirilir kısımlarını içerir. Mimari görünüm: [ARCHITECTURE.tr.md](../../../frontend/src/app/login/ARCHITECTURE.tr.md).

## Temel kavramlar

- **Sunucu bileşeni ve istemci bileşeni**: `page.tsx` sunucuda çalışır; `auth-form.tsx` içinde `"use client"` var ve tarayıcıda çalışır.
- **Adım (step)**: hangi kartın gösterildiği: `form`, `code`, `forgot`, `reset`, `second`. `waitingFor` doluysa "bekliyor" kartı.
- **Ticket (bilet)**: kod isteyen bir adımdan sonra arka ucun verdiği jeton. Kodla birlikte geri yollanır.
- **İkinci faktör**: uygulaması olan hesaplar için doğrulayıcı uygulama kodu. Adım onu altı kutuda alır ve altıncı rakamda gönderir; kurtarma kodunun (kaydedilen 10 koddan biri) kendi düğmesi vardır.
- **TOTP penceresi**: uygulama kodu saate göre 30 saniye yaşar; `CodeWindow` kaç saniye kaldığını gösterir.
- **Ön kayıt (pre-registration)**: kayıt olmanın sadece bir istek bıraktığı site modu (HTTP 202), oturum açılmaz.
- **Dönüş adresi**: `safeReturn` süzgecinden geçen `next` değeri (yalnızca `/connect?request=<uuid>`, `?code=` olan ya da olmayan `/jam/<ad>` ve `?jam=` ile `&code=` olan ya da olmayan `/dashboard/jams`). `returnKey` anahtarıyla `sessionStorage` içinde tutulur.
- **Iris**: panelin sayfa geçişi. `irisNavigate` koddan sayfadan çıkar.
- **Sözlük**: tüm metinler `words` içinden gelir (`Dictionary["login"]`, İngilizce ve Türkçe).

## Yeni gelen için okuma sırası

1. Bu dosya.
2. Resim için [ARCHITECTURE.tr.md](../../../frontend/src/app/login/ARCHITECTURE.tr.md).
3. Bölüm 1, "Baştan sona nasıl çalışır".
4. `page.tsx` (küçük), sonra `auth-form.tsx`; `send` ile başlayın.
5. Bir şey değiştirmeden önce bölüm 1 "dikkat edilecekler".
6. Yönlendirme korumasını görmek için `frontend/src/lib/return-to.ts`.
