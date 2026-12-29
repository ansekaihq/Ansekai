# ARCHITECTURE: admin alanı (`frontend/src/app/[admin]`)

Fonksiyon fonksiyon ayrıntılar: [bölüm 1](../../../../guide/tr/frontend-app-admin/part-1.md), [bölüm 2](../../../../guide/tr/frontend-app-admin/part-2.md), dizin: [README](../../../../guide/tr/frontend-app-admin/README.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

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
 (alerts,email, +AdminServers                                (docs, incidents, operations
  legal,payments +AdminRollout                                +Revenue, plan-requests,
  +prices,security)                                           pre-registrations, Jams, Mail, GamePicker)
   landing sekmesi: AdminHero (video-file.ts) + bölüm editörü
      \___________ her biri fetch("/api/admin/...", başlık X-Ansekai-Admin) ____________/
```

Üst bileşen aşağıya sadece `adminPath`, `words` (çeviriler), `language` ve küçük geri çağrılar (`onSaved`, `onChange`) verir. Kardeş bileşenler birbirleriyle konuşmaz. Tek ortak şey `AdminPathContext` (`game-picker.tsx` içinde): landing editörü admin yolunu `GamePicker`'a bununla verir.

## 3. Ana veri akışları

İlk yükleme:
```
GET /<adminPath>/users
 -> proxy.ts: adminState(path, cookie, client)  (null -> 404'e rewrite)
 -> page.tsx: tekrar adminState (null -> notFound())
 -> <AdminPanel state tab="users"/>   (state ayarların ilk kopyasıdır)
 -> Users: useEffect -> GET /api/admin/users?... (200 ms bekleme) -> liste
```
Bir şeyi değiştirme:
```
düğme -> POST /api/admin/<x> (JSON) -> sunucu yeni durumu/listeyi döner
      -> bileşen kendi kopyasını değiştirir  (ya da `version` artırıp yeniden yükler)
```
Başlığın arkasına yeni bir video (`admin-hero.tsx`, `video-file.ts`):
```
dosya -> readVideo: bu tarayıcı oynatıyor mu, boyut, süre, ilk kare -> resim (WebP), gökyüzü rengi, açık ya da koyu yazı
      -> bilgisayar ve telefon önizlemesi, hepsi hâlâ tarayıcıda
"listeye ekle" -> dosya başına sendFile -> POST /api/admin/hero/upload?kind=picture|video -> id
               -> sahne listede durur, başka kimse görmez
"kaydet"       -> POST /api/admin/hero {order, scenes} -> açılış sayfası gösterir, artık hiçbir sahnede olmayan dosyalar silinir
```
Yoklama: `Network`/`AdminRollout` 3 sn, `Observe` 5 sn, `useDatabases` (her sunucunun hangi veritabanlarına ulaştığı) 15 sn, `AdminMetrics` 60 sn; hepsinde `active` bayrağı ya da `AbortController` var. `AdminMail` 2 sn'de bir sorar, ama yalnızca bir kontrol sürerken, ve kaybolan bir cevaptan sonra devam eder.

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
- Tarayıcı depolaması: (unclear: bölümlerde görülmedi; her yer taranmadı).
- `AdminPanel`, `settings.language` (admin arayüz dili) ile `editing` (landing metin dili) değerlerini ayrı tutar.
- Landing kaydı sadece `defaultContent`'ten farkı saklar (`changedFrom`). Başlığın arkasındaki sahneler ondan ayrı, bütün bir liste olarak kaydedilir.

## 5. Thread'ler ve kilitler

Tarayıcıda JavaScript tek thread'dir; kilit yoktur. Asıl risk, bileşen kapandıktan sonra ya da daha yeni bir istekten sonra gelen geç cevaptır. Yoklayıcılar `active` bayrağı ya da `AbortController` kullanır. Bazı yükleyiciler, effect içinde senkron state vermemek için `window.setTimeout(..., 0)` ile başlar.

## 6. Nasıl bozulur, nasıl toparlanır

- Her `fetch` `try/catch` içindedir; ağ hatası `role="status"` ya da `role="alert"` ile "başarısız" mesajına döner.
- İyimser güncellemeler (`pickTransport`, `openRequests`, `turnTrial`) geri alınır; sunucu cevabına dayananlar (`move`, `save`) hata olursa hiçbir şeyi değiştirmez.
- `Revenue` hatada `null` döner, yani kart sessizce kaybolur.
- Sayfalı listeler (`PlanRequests`, `PreRegistrations`) her değişiklikten sonra 0'dan mevcut sayfaya kadar tüm sayfaları yeniden yükler. `AdminMail` ilk sayfaya döner, bir değişikliğin cevabında o vardır.
- Bazı hata yedek metinleri sabit İngilizcedir.

## 7. Güvenlik sınırları

- Katman 1: `src/proxy.ts`, `/<admin>` ve `/<admin>/<bilinen sekme>` yolları için `adminState` kontrolü yapar; başarısızsa olağan 404 görünür (tahmin, yazım hatası gibi görünür).
- Katman 2: her `page.tsx` tekrar `adminState` çağırır, null ise `notFound()`.
- İkinci adım: `state.secondStep === false` ise her sekme `page.tsx` dosyası `/<admin>` adresine `redirect` eder, kök `page.tsx` paneli değil `SecondStepGate` (`second-step-gate.tsx`) çizer: `secondRequired` ve `secondRequiredText` metinli bir kart, `AdminSecurity` (`onEnabled` prop'u adımın açıldığını kapıya bildirir) ve sayfayı yenileyen bir düğme (`secondContinue`). O zamana kadar admin tarafının başka hiçbir şeyi açılmaz; sunucu zaten route'ları reddeder.
- Katman 3: backend her `/api/admin/*` route'unda `X-Ansekai-Admin` başlığını ve giriş yapmış admin oturumunu kontrol eder (`kAdminHeader`, `backend/src/site/site.cpp` içinde `ansekai::site::admin_of`). Frontend'e tek başına asla güvenilmez.  İkinci adımı olmayan admin `admin_of`'tan hiçbir şey alamaz (404); onun için yalnız `/api/admin/state` (`secondStep: false` cevaplar) ve ikinci adım route'ları çalışır.
- `readVideo`'nun denetledikleri yöneticinin rahatlığı içindir. Sunucu her dosyanın boyutuna ve ilk baytlarına, bir sahnenin her alanına kendisi bakar.
- `page.tsx` dosyaları `robots: { index: false, follow: false }` koyar.
- Docs markdown önizlemesi için `dangerouslySetInnerHTML` kullanılır; güvenlik bu modülün dışındaki `renderMarkdown`'a bağlıdır.
- İkinci adım ve uyarı testi route'ları backend'de özel listelenmiştir (`/api/admin/second-factor`, `/api/admin/alerts/test`); (unclear: listenin tam anlamı site.cpp içinde).
- Yıkıcı düğmelerin çoğu onay istemez (incidents, listings, servers, reddetmeler). `cancelPlan` `window.confirm` kullanır; network işlemleri, docs silme ve `AdminMail` içinde adresleri kapatmak, bir geliştiriciyi durdurmak ve bir adı geri almak `ConfirmDialog` kullanır.
- Amazon'un anahtarı bu sayfaya hiç gelmez, yalnızca bölge ve domain gelir. AWS hesabında hak isteyen bir iş, örneğin Amazon'un durdurmasını kaldırmak, bir düğme değil kopyalanacak bir komuttur.

## 8. Performans sınırları

- Veri küçüktür; maliyet yoklamadan (3 sn, 5 sn, 60 sn) ve sayfalı listelerdeki "hepsini yeniden yükle" düzeninden gelir.
- Kullanıcı araması 200 ms geciktirilir (debounce).
- Hiçbir şey önbelleğe alınmaz: okumalar `cache: "no-store"` kullanır.
- Bir video en çok 16 MB'tır, resmi tarayıcıda yapılır ve 1.9 MB'ın altındadır. Dosyalar art arda gönderilir.

## 9. Nasıl test edilir

Bu klasörün içinde test dosyası yok. `/api/admin/...` çağıran backend uçtan uca testleri `backend/tests/e2e/` içindedir: `website.py` (sahneleri `test_hero` kapsar), `alerts.py`, `operations.py`, `network.py`, `metrics.py`, `billing.py`, `security.py`, `oauth.py`, `faults.py`, `native.py`, `jams.py`, `ready_mail.py` (Mail sayfası) ve yardımcı `harness.py`. (unclear: hangi doğrulama hangi sekmeyi kapsıyor.) Frontend kodunu TypeScript ve ESLint (`frontend/eslint.config.mjs`) denetler (unclear: burada çalıştırılmadı).

## 10. Nasıl eklenir ya da değiştirilir

1. Yeni sekme: `admin-panel.tsx` içinde `type Tab`'a ve `SideMenu` gruplarına ekle; `@/lib/i18n` içine `words.<tab>` ve `words.<tab>Text` ekle (en ve tr); başlık/lead üçlü ifadelerini genişlet; `{tab === "<tab>" && ...}` ile çiz; bir `page.tsx`'i `[admin]/<tab>/` içine kopyala; **ayrıca sekme adını `src/proxy.ts` içindeki `adminPages` kümesine ekle**, yoksa proxy onu korumaz; backend route'unu ekle.
2. Yeni setup kartı: `AdminAlerts`'i kopyala (prop `words`, `adminPath`; açılışta fetch; yüklenene kadar `null` dön), metinleri ekle, setup bloğuna koy.
3. Yeni uyarı kanalı: `type Alerts`'e alan, state, input, `save` gövdesi, `errors` haritasına hata kodu, `test()` içindeki `names` haritası.
4. Yeni grafik: sunucunun metrik noktalarında anahtar, `admin-metrics.tsx` içinde `chart(...)` çağrısı, `@/lib/metrics` biçimleyicisi.
5. Yeni kullanıcı menüsü öğesi: `AccountActions` içinde `onX` prop'u, `role="menuitem"` düğmesi, `Users` içinde `/api/admin/users/<x>`'e POST yapıp `version` artıran async fonksiyon.
6. Yeni incident ya da store türü: tipi ve listeyi genişlet (`incidents.tsx` ya da `operations.tsx`), words ve CSS `data-kind` ekle, sunucu denetleyicisini güncelle.
7. Açılış sayfasının bir sahnesine yeni ayar: `src/lib/hero.ts` içinde `SavedScene` ve `sceneOf`, `admin-hero.tsx` içinde `Settings` ve `insert`, `backend/src/site/hero.cpp` içinde `hero::read`.
8. Her zaman `X-Ansekai-Admin` gönder, iki dili de ekle, her yoklayıcıya bileşen kapanma korumasını kopyala.
