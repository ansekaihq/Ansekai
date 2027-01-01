# ARCHITECTURE: admin alanı (`frontend/src/app/[admin]`)

Fonksiyon fonksiyon ayrıntılar: [bölüm 1](../../../../guide/tr/frontend-app-admin/part-1.md), [bölüm 2](../../../../guide/tr/frontend-app-admin/part-2.md), [bölüm 3 (kodlar ve Planlar sayfası)](../../../../guide/tr/frontend-app-admin/part-3.md), dizin: [README](../../../../guide/tr/frontend-app-admin/README.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

## 1. Bu nedir

Ansekai web sitesinin gizli admin alanı (Ansekai = oyun backend'i). `[admin]` gizli admin yolunu tutan dinamik bir Next.js klasör parçasıdır. Kendi sunucu mantığı yoktur: ekran çizer ve C++ backend'deki `/api/admin/...` route'larını çağırır. **main** = hesapları ve ayarları tutan sunucu, **node** = oda çalıştıran ek sunucu.

## 2. Parçalar ve birbirleriyle konuşmaları

```
proxy.ts (ara katman) ---> [admin]/<tab>/page.tsx (sunucu bileşeni)
                                   |  prop: state (AdminState), tab, network (sadece network sekmesi)
                                   v
                             AdminPanel  (admin-panel.tsx, istemci)
      +----------+-----------+--------+---------+----------+----------+
      |          |           |        |         |          |          |
   setup kartları Network    Users   Observe   AdminMetrics  bölüm 2 sekmeleri  StoresBehind
 (alerts,email, +AdminServers, OfficeCard                    (docs, incidents, operations
  legal,payments, +AdminRollout                               +Revenue, plan-requests, plans,
  security)                                                   pre-registrations, Jams, Mail, GamePicker)
   landing sekmesi: AdminHero (video-file.ts) + bölüm editörü + PlanCards
      \___ okumalar: useAdmin().get   değişiklikler: useAdmin().post | upload   -> change.ts -> /api/admin/... ___/
```

Her `page.tsx` yalnız metadata'sı ve `<AdminPage tab="..."/>`'dir (`admin-page.tsx`, sunucu bileşeni): durumu sorar ve ne görüneceğini seçer, olmayan sayfa, `UnlockScreen`, `SecondStepGate` ya da `AdminPanel`.

Üst bileşen aşağıya `words` (çeviriler), `language` ve küçük geri çağrılar (`onSaved`, `onChange`) verir. Kardeş bileşenler birbirleriyle konuşmaz. İki şey ortaktır: gizli yolu ve her isteği tutan `AdminCalls` (`admin-calls.tsx`), `useAdmin()` ile okunur, ve yaşayan bütün planları tutan `PlansContext` (`plans-context.tsx`), `usePlans()` ve `useGivable()` ile okunur. Planlar her zaman `state.plans` prop'undan gelir, hiçbir zaman bir state'ten; Planlar sayfası her değişiklikten sonra `router.refresh()` çağırır: Next gizli sayfaları canlı tutar, yoksa onlar eski listeyle sürerdi.

## 3. Ana veri akışları

İlk yükleme:
```
GET /<adminPath>/users
 -> proxy.ts: adminState(path, cookie, client)  (null -> 404'e rewrite)
 -> AdminPage: tekrar adminState (null -> notFound(), kilitli -> UnlockScreen)
 -> <AdminPanel state tab="users"/>   (state ayarların ilk kopyasıdır)
 -> Users: useEffect -> useAdmin().get("/api/admin/users?...") (200 ms bekleme) -> liste
```
Bir şeyi değiştirme:
```
düğme -> useAdmin().post("/api/admin/<x>", body) -> { ok, cancelled, status, body }
      -> bileşen kendi kopyasını değiştirir  (ya da `version` artırıp yeniden yükler)
```
Kritik bir değişiklik; neyin kritik olduğunu yalnız sunucu bilir (`backend/src/site/critical.cpp`):
```
post -> 403 confirm_required { words }  -> ConfirmChange (confirm-change.tsx): şifre + uygulamanın altı rakamı
     -> POST /api/admin/confirm { path, body, password, second } -> { ticket, words, email, minutes }, mail yolda
     -> mailin kodu -> aynı istek bir daha, X-Ansekai-Confirm: <ticket>.<code> ile
     -> çağıran o cevabı hiç soru sorulmamış gibi alır; kapatılırsa -> { cancelled: true } ve hiçbir şey söylenmez
```
Yanlış kodlar pencerede kalır ve hangisinin yanlış olduğunu söyler. Süresi dolan bir bilet ya da arada değişen bir şey baştan başlatır, şifre yerinde kalır. Daha önce gönderilmiş ama cevabı kaybolmuş bir değişiklik (409 `confirm_done`) yeniden sorulmaz: pencere ya sayfayı baştan yükler, o da yapılıp yapılmadığını gösterir, ya da kaydedilmeyenler için olduğu yerde kalır. Bir dakika sonra istenen yeni mail uygulamanın bir sonraki kodunu ister, her kod bir kez çalışır: en son kullanılan kod bu sekmede hatırlanır (`src/lib/app-code.ts`), yeniden yazılırsa bir sonrakine kalan saniyeyle söylenir ve deneme harcamaz. Aynı anda iki değişiklik sırayla sorar.

Giriş (`unlock.tsx`): kilitli bir oturum yalnız `{ locked, needs, email, language }` alır. Önce `POST unlock { password, second }`, sonra `unlock/code { ticket, code }`. İkinci adımla yapılan bir girişin hemen ardından `needs` içinde yalnız mail vardır; mail istenene kadar girişin üzerinden çok zaman geçtiyse form üçünü birden sorar. Bir sayfa, oturumun admin tarafını kullanabileceğinden uzun süre açık kaldıysa her istek 404 alır, durumu sorar, aynı formu sayfanın üstünde gösterir ve açılınca yeniden gönderilir: yazılanlar yerinde kalır. Kendi kendine okuyan bir sayfa, form kapatıldıktan sonra ikinci kez sormaz, bir değişiklik sorar. Menüdeki "Kilitle" bunu hemen bitirir ve sayfayı baştan yükler; kapısı olmayan bir sunucuda yoktur (`state.gate` false).

Planlar (`plans.tsx` liste, `plan-editor.tsx`, `plan-codes.tsx`, `plan-draft.ts`):
```
GET /api/admin/plans -> liste -> kopyala ya da düzenle -> Draft: her sayı kendi biriminde metin olarak (plan-draft.ts)
kod yazılır   -> yarım saniye sonra GET plans/price -> Paddle orada ne satıyor, ya da neden bu olamaz
kaydet, yeni  -> create (tek onay)
kaydet, eski  -> save (limitler, fiyat, süreler ve kodlar birlikte, tek onay) -> change (metinler, kodsuz)
anahtarlar    -> sell | stop | trial, hemen; yeni bir plan anahtarıyla birlikte kaydedilir
```
Her cevap `GET /api/admin/plans`'in tamamıdır. İçindeki `revision` her kritik değişiklikle gider: planlar o zamandan beri değiştiyse sunucu 409 `plans_changed` der, sayfa onları yeniden okur ve yazılanı korur (`plan-draft.ts` içinde `moved`), bir sonraki kayıt baştan sorar. Paddle meşgul olduğu için sorulamayan bir kod kendiliğinden yeniden sorulur. Birisinin aldığı bir planın limitleri ve fiyatı kapalıdır, kopyasında açıktır. Yeni kodlar pencere açılmadan denetlenir, sunucu onlara yeniden bakar; kayıtlı olanlar hiçbir şeyi durdurmaz.

Başlığın arkasına yeni bir video (`admin-hero.tsx`, `video-file.ts`):
```
dosya -> readVideo: bu tarayıcı oynatıyor mu, boyut, süre, ilk kare -> resim (WebP), gökyüzü rengi, açık ya da koyu yazı
      -> bilgisayar ve telefon önizlemesi, hepsi hâlâ tarayıcıda
"listeye ekle" -> dosya başına useAdmin().upload -> POST /api/admin/hero/upload?kind=picture|video -> id
               -> sahne listede durur, başka kimse görmez
"kaydet"       -> POST /api/admin/hero {order, scenes} -> açılış sayfası gösterir, artık hiçbir sahnede olmayan dosyalar silinir
```
Yoklama: `Network`/`AdminRollout` 3 sn, `Observe` 5 sn, `useDatabases` (her sunucunun hangi veritabanlarına ulaştığı) ve `ServerUseCard` (`admin-use.tsx`, hesapların sunucularda ne kullandığı) 15 sn, `OfficeCard` (`admin-office.tsx`, geri yüklemeden sonra main'in baktıkları ve adminin orada verdiği kararlar) 10 sn, `AdminMetrics` 60 sn; hepsinde `active` bayrağı ya da `AbortController` var. `AdminMail` 2 sn'de bir sorar, ama yalnızca bir kontrol sürerken, ve kaybolan bir cevaptan sonra devam eder.

Oyunların mailleri için bizim adreslerimiz (`admin-mail.tsx`):
```
GET /api/admin/mail -> ayar yok: nasıl kurulacağı (deploy/ses.sh)
"Şimdi kontrol et" -> POST check  -> bir geri dönüş ve bir şikâyet gelene kadar 2 sn'de bir sorar
anahtar            -> POST switch -> bir kontrol iyi geçmeden check_first ile reddedilir
bir istek, sayı, durdurma, ad, posta kutusu -> POST decide | limit | stop | name | mailbox -> yine sayfanın tamamı
```

Sırlar: Telegram token'ı, Discord webhook'u, ödeme anahtarları ve ScyllaDB şifresi sadece yukarı gider. Sunucu cevapta onları geri vermez. Bir katılım kodu bir kez, onu yapan cevapta gelir.

## 4. Durum nerede yaşar

- Bellek (React `useState`): tüm listeler, form taslakları, açık diyaloglar. Sayfa yenilenince kaybolur.
- Veritabanı ve dosyalar: bu modülde yok. Gerçek veri backend'dedir (site ayarları, hesaplar, docs, incidents...).
- Tarayıcı depolaması: yalnız uygulamanın son kullanılan kodu, sekmenin `sessionStorage`'ında 90 saniyeliğine. O sırada artık hiçbir işe yaramaz.
- Admin'in plan kartlarına yazdıkları: `content.<dil>.pricing.plans`, planın adıyla bulunur, boş alan planı izler (`@/lib/plan-cards` içindeki `editableWords`).
- `AdminPanel`, `settings.language` (admin arayüz dili) ile `editing` (landing metin dili) değerlerini ayrı tutar.
- Landing kaydı sadece `defaultContent`'ten farkı saklar (`changedFrom`). Başlığın arkasındaki sahneler ondan ayrı, bütün bir liste olarak kaydedilir.

## 5. Thread'ler ve kilitler

Tarayıcıda JavaScript tek thread'dir; kilit yoktur. Asıl risk, bileşen kapandıktan sonra ya da daha yeni bir istekten sonra gelen geç cevaptır. Yoklayıcılar `active` bayrağı ya da `AbortController` kullanır. Bazı yükleyiciler, effect içinde senkron state vermemek için `window.setTimeout(..., 0)` ile başlar.

## 6. Nasıl bozulur, nasıl toparlanır

- `useAdmin()`'in istekleri hiç hata fırlatmaz: kimse cevap vermediyse status 0'dır. Bir hata `role="alert"` ile bir mesaja döner, kapatılan bir soru hiçbirine.
- Kurulum sayfasının bekleyen ya da yüklenemeyen kartı bunu `WaitingCard` ile söyler, sessizce ortadan kaybolmaz.
- İyimser güncellemeler (`pickTransport`, `openRequests`) geri alınır; sunucu cevabına dayananlar (`move`, `save`) hata olursa hiçbir şeyi değiştirmez.
- `Revenue` hatada `null` döner, yani kart sessizce kaybolur.
- Sayfalı listeler (`PlanRequests`, `PreRegistrations`) her değişiklikten sonra 0'dan mevcut sayfaya kadar tüm sayfaları yeniden yükler. `AdminMail` ilk sayfaya döner, bir değişikliğin cevabında o vardır.
- Bazı hata yedek metinleri sabit İngilizcedir.

## 7. Güvenlik sınırları

- Katman 1: `src/proxy.ts`, `/<admin>` ve `/<admin>/<bilinen sekme>` yolları için `adminState` kontrolü yapar; başarısızsa olağan 404 görünür (tahmin, yazım hatası gibi görünür).
- Katman 2: `AdminPage` tekrar `adminState` çağırır, null ise `notFound()`. Kilitli bir oturum yalnız `UnlockScreen` alır, cevabında sayfadan hiçbir şey yoktur.
- Panel kodlar hakkında hiçbir karar vermez: sunucu sorunca pencereyi gösterir. Sunucu başlarken kritik route listesini admin tarafının bütün route'larıyla karşılaştırır.
- İkinci adım: `state.secondStep === false` ise `AdminPage` her sekmeyi `/<admin>` adresine yönlendirir ve orada paneli değil `SecondStepGate` (`second-step-gate.tsx`) çizer: `secondRequired` ve `secondRequiredText` metinli bir kart, `AdminSecurity` (`onEnabled` prop'u adımın açıldığını kapıya bildirir) ve sayfayı yenileyen bir düğme (`secondContinue`). O zamana kadar admin tarafının başka hiçbir şeyi açılmaz; sunucu zaten route'ları reddeder.
- Katman 3: backend her `/api/admin/*` route'unda `X-Ansekai-Admin` başlığını ve giriş yapmış admin oturumunu kontrol eder (`kAdminHeader`, `backend/src/site/site.cpp` içinde `ansekai::site::admin_of`). Frontend'e tek başına asla güvenilmez. `admin_of` ayrıca admin tarafını şifre, uygulama ve mail ile açmış bir oturum ister; kilitli olanı durum, `unlock`, `unlock/code` ve `lock` dışındaki her route'tan 404 alır. İkinci adımı olmayan admin de ondan hiçbir şey alamaz; onun için yalnız `/api/admin/state` (`secondStep: false` cevaplar) ve ikinci adım route'ları çalışır.
- `readVideo`'nun denetledikleri yöneticinin rahatlığı içindir. Sunucu her dosyanın boyutuna ve ilk baytlarına, bir sahnenin her alanına kendisi bakar.
- `page.tsx` dosyaları `robots: { index: false, follow: false }` koyar.
- Docs markdown önizlemesi için `dangerouslySetInnerHTML` kullanılır; güvenlik bu modülün dışındaki `renderMarkdown`'a bağlıdır.
- Açma, onaylama, ikinci adım ve uyarı testi backend'in hız sınırında giriş sayılır (`site.cpp` içindeki `kAuthPaths`), bir adres dakikada bunlardan az alır.
- Yıkıcı düğmelerin çoğu onay istemez (incidents, listings, servers, reddetmeler). `cancelPlan` `window.confirm` kullanır; network işlemleri, docs silme ve `AdminMail` içinde adresleri kapatmak, bir geliştiriciyi durdurmak ve bir adı geri almak `ConfirmDialog` kullanır. Bir sunucuda yeni oyunu kapatmak önce yeni oyunların nereye gideceğini söyler (`stopPoints`); yeniden açılabildiği için düğmesi kırmızı değildir. Sunucunun kritik saydıkları bundan sonra kodları da sorar.
- Amazon'un anahtarı bu sayfaya hiç gelmez, yalnızca bölge ve domain gelir. AWS hesabında hak isteyen bir iş, örneğin Amazon'un durdurmasını kaldırmak, bir düğme değil kopyalanacak bir komuttur.

## 8. Performans sınırları

- Veri küçüktür; maliyet yoklamadan (3 sn, 5 sn, 60 sn) ve sayfalı listelerdeki "hepsini yeniden yükle" düzeninden gelir.
- Kullanıcı araması 200 ms geciktirilir (debounce).
- Hiçbir şey önbelleğe alınmaz: okumalar `cache: "no-store"` kullanır.
- Bir video en çok 16 MB'tır, resmi tarayıcıda yapılır ve 1.9 MB'ın altındadır. Dosyalar art arda gönderilir.

## 9. Nasıl test edilir

Bu klasörün içinde test dosyası yok. `src/lib/admin-calls.test.ts` (`npm test`), buradaki bir dosya `change.ts` dışından istek gönderirse ya da dışarıdaki bir dosya adminin bir route'unu anarsa başarısız olur (yalnız `src/lib/site-fetch.ts` anabilir, sayfalar durumu onunla sorar). `/api/admin/...` çağıran backend uçtan uca testleri `backend/tests/e2e/` içindedir: `website.py` (sahneleri `test_hero` kapsar), `alerts.py`, `operations.py`, `network.py`, `metrics.py`, `billing.py`, `plans.py` (Planlar sayfası), `admin_gate.py` (tarafı açmak ve kodlar, her kritik route), `security.py`, `oauth.py`, `faults.py`, `native.py`, `jams.py`, `ready_mail.py` (Mail sayfası) ve yardımcı `harness.py`. (unclear: hangi doğrulama hangi sekmeyi kapsıyor.) Frontend kodunu TypeScript ve ESLint (`frontend/eslint.config.mjs`) denetler (unclear: burada çalıştırılmadı).

## 10. Nasıl eklenir ya da değiştirilir

1. Yeni sekme: `admin-panel.tsx` içinde `type Tab`'a ve `SideMenu` gruplarına ekle; aynı dosyadaki başlık haritasını genişlet; `@/lib/i18n` içine `words.<tab>` ve `words.<tab>Text` ekle (en ve tr); `{tab === "<tab>" && ...}` ile çiz; bir `page.tsx`'i `[admin]/<tab>/` içine kopyala; **ayrıca sekme adını `src/proxy.ts` içindeki `adminPages` kümesine ekle**, yoksa proxy onu korumaz; backend route'unu ekle.
2. Yeni setup kartı: `AdminAlerts`'i kopyala (açılışta `get`, yüklenene kadar `WaitingCard`), `forms.module.css` sınıflarını ve `forms.tsx` parçalarını (`Tag`, `Said`) kullan, metinleri ekle, setup bloğuna koy. Planlar sayfası da aynı sınıfları kullanır.
3. Yeni uyarı kanalı: `type Alerts`'e alan, state, input, `save` gövdesi, `errors` haritasına hata kodu, `test()` içindeki `names` haritası.
4. Yeni grafik: sunucunun metrik noktalarında anahtar, `admin-metrics.tsx` içinde `chart(...)` çağrısı, `@/lib/metrics` biçimleyicisi.
5. Yeni kullanıcı menüsü öğesi: `AccountActions` içinde `onX` prop'u, `role="menuitem"` düğmesi, `Users` içinde `/api/admin/users/<x>`'e POST yapıp `version` artıran async fonksiyon.
6. Yeni incident ya da store türü: tipi ve listeyi genişlet (`incidents.tsx` ya da `operations.tsx`), words ve CSS `data-kind` ekle, sunucu denetleyicisini güncelle.
7. Açılış sayfasının bir sahnesine yeni ayar: `src/lib/hero.ts` içinde `SavedScene` ve `sceneOf`, `admin-hero.tsx` içinde `Settings` ve `insert`, `backend/src/site/hero.cpp` içinde `hero::read`.
8. Bir plana yeni limit: `@/lib/plans` içinde `PlanLimits` ve `perksOf`'ta bir satır, `plan-draft.ts` içinde bir aralık, `plan-editor.tsx` içinde bir alan, `planWords.fields` içinde adı, ve sunucu.
9. Bir şeyi yalnız `useAdmin()` ile sor ve değiştir: kendi `fetch`'i kilitli tarafı açamaz ve kodları soramaz, `npm test` onu bulur. `cancelled` ise hiçbir şey söyleme. İki dili de ekle, her yoklayıcıya bileşen kapanma korumasını kopyala.
