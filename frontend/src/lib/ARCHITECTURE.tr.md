# frontend-lib: mimari

Modül: `frontend/src/lib`, Next.js sitesinin alet çantası (`kumi/` alt klasörü hariç, o ayrı bir modül). Fonksiyon fonksiyon ayrıntı: `guide/tr/frontend-lib/part-1.md` ve `part-2.md`. Dizin: [guide/tr/frontend-lib/README.md](../../../guide/tr/frontend-lib/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Kelimeler: Ansekai = oyun backend ürünü. main = siteyi, paneli ve ağı çalıştıran merkez sunucu. node = oyunları tutan ek sunucu (sitesi yok). Tsunagi = io_uring ağ motoru. Kura = nesne deposu. room = kısa oyun oturumu. plugin, loop, room template = oyun sahibinin Luau betikleri. Kumi = görsel betik. world = kayıtlı fizik sahnesi. Paddle = ödeme şirketi. panel = giriş yapılan kontrol ekranı.

## Parçalar ve nasıl konuşurlar

Modülün kendine ait çalışan parçası yok. Sayfaların içe aldığı dosyalar kümesidir. Şöyle gruplanır.

```
                      sayfalar (app/*)  ve  components/*
                               |
   +---------------+-----------+------------+------------------+
   |               |                        |                  |
 BACKEND SORANLAR  METİN VE VERİ          BİÇİMLEYİCİLER      TARAYICI ALETLERİ
 auth.ts           i18n.ts                billing.ts          paddle.ts
 site-fetch.ts     landing.ts             format.ts           ping.ts
 site.ts           legal.ts               initials.ts         use-regions.ts
 listing.ts        modules.ts             metrics.ts          world-file.ts
                   countries.ts           known-apps.ts       return-to.ts
                   site-data.ts           color.ts            markdown.ts
                                                              came-from.ts
                   plans.ts, plan-cards.ts                  app-code.ts (admin side)
                   starter-code.ts                            sitemaps.ts (sunucu, XML)
                   hero.ts (açılış sayfasının sahneleri)
                   pages/ (motor sayfaları, karşılaştırmalar, rehberler)
```

Modül içi import'lar:

```
site.ts ---> site-fetch.ts ---> i18n.ts (isLanguage), legal.ts (type Legal), hero.ts (type SavedHero)
auth.ts ---> site-fetch.ts (backendUrl, backendHeaders), billing.ts (type Billing), plans.ts (type OwnPlan)
listing.ts -> site-fetch.ts (backendUrl, backendHeaders), landing.ts (landingContent), plans.ts (byPrice), billing.ts (tipler)
landing.ts -> i18n.ts (type Language), site-data.ts (siteDescription)
hero.ts ---> i18n.ts (type Language)
site-data.ts -> i18n.ts (type Language)
plans.ts --> i18n.ts (type Language)       saf fonksiyonlar, node onları test edebilir
plan-cards.ts -> landing.ts (tipler), plans.ts (perksOf)
pages/index.ts -> i18n.ts (type Language)   proxy.ts okur, bu yüzden küçük kalır
pages/content.ts -> pages/content/*.ts      yalnızca components/pages/article.tsx okur
pages/worlds.ts  -> hiçbir şey              her sayfanın resimleri ve renkleri, article.tsx ve site haritası okur
billing.ts -> plans.ts (freePlan, type Plan)
modules.ts -> auth.ts (modül ayar tipleri)
color.ts ---> hiçbir şey                    renk seçici ve e-posta düzenleyicisi okur
```

`site-fetch.ts` bilerek `site.ts`'ten ayrı tutulur: `proxy.ts` her sayfadan önce çalışır ve sayfa başlıklarını okuyamaz; `site.ts` ise `server-only` içe alır.

## Ana veri akışları

### 1. Bir panel sayfası backend'e sorar

```
tarayıcı --cookie--> server.mjs  (x-ansekai-client = ziyaretçi adresi, x-ansekai-frontend = sır ekler)
                       |
                       v
                  Next sunucu sayfası (server component)
                       |  getCurrentUser() / getGames() / getGame(id) / getBilling() ...   [auth.ts]
                       |      backendRequest(): bu isteğin cookie'si + backendHeaders(client)
                       v
                  fetch ${backendUrl}/api/...   cache: "no-store"
                       |
                       v
                  JSON -> tipli değer -> props -> istemci bileşenleri
                                                   priceText() dayText() bytes() timeAgo() initials() knownApp()
```

### 2. Ziyaretçi ana sayfayı açar

```
getSite() [site.ts] -> fetchSite(client) [site-fetch.ts] -> GET /api/site
      backend kapalı veya OK değil -> fallbackSite (kapalı site)
      tamam                        -> {...fallbackSite, ...json}, dili isLanguage kontrol eder
publicOffers(client) [listing.ts] -> GET /api/billing/offers   (her hatada null)
landingContent(language, site.content) [landing.ts] = merge(varsayılanlar, kayıtlı düzenlemeler)
heroScenes(site.hero, language) [hero.ts] -> heroStyle (kurallar) + heroPick (betik) + HeroScene'in sahneleri
plansOnShow(site, offers) [listing.ts] -> /api/site'taki planlar fiyat sırasıyla; ödemeler açıkken yalnız kodu olanlar
cardsOf(content.pricing, plans, language) [plan-cards.ts] -> ad ve fiyat plandan, perksOf(plan, language) ya da yöneticinin sözleri
monthlyPrice(plan, offers) -> teklif fiyatı, yoksa planın fiyatı
listed(site) -> public && landing && seo.visible  (robots, sitemap, llms.txt)
```

### 3. Yönetici açılış metnini düzenler

```
yönetici formu -> changedFrom(varsayılan, düzenlenen) -> sadece farklar gönderilir ve backend'de saklanır
sayfa çizimi   -> merge(varsayılan, kayıtlı)          -> tam LandingContent
```

Planların kartları adla ve alan alan bulunur: `pricing.plans`, `{ name, note, action, perks }` tutar, boş bir alan plandan yazılır. Eski sürümler bütün kartı tutardı; `plan-cards.ts` onların kendi metinlerini tanır ve boş sayar.

Başlığın arkasındaki sahneler kendi yolundan gider. Yönetim tarafı listeyi bütün olarak kaydeder:

```
GET /api/admin/hero -> savedScenes(hero): kaydedilenler + sitenin yeni gelen sahneleri -> liste, düzenleme, önizleme (sceneToShow)
                    -> POST /api/admin/hero { order, scenes } -> /api/site her ziyaretçiye gösterilenleri verir
```

### 4. Ödeme

```
checkout-form.tsx / balance-view.tsx / pay-form.tsx (bir maildeki ödeme bağlantısı)
   loadPaddle(env, token)  -> önce ?_ptxn= adresten çıkar -> cdn.paddle.com'dan <script> (bir kez)  -> Paddle.Initialize({eventCallback})
   onPaddleEvent(listener) -> checkout.loaded / checkout.updated duyar (toplamlar)
   Paddle.Checkout.open(...)   kart Paddle'a gider, bu siteye asla gelmez
```

### 5. Bölgeler ve ping (tarayıcı)

```
useRegions(): GET /api/site/regions  -> liste (önce isimler)
              her bölge için: 5 x GET {probe}/api/network/ping, ilki atılır, medyan = ping
              ping'e göre sırala, null en sonda   (sayfa yenilenene kadar modül değişkenlerinde önbellekte)
```

## Durum ve nerede durur

| Durum | Nerede | Ömrü |
|---|---|---|
| Kullanıcılar, oyunlar, faturalama, açılış düzenlemeleri, yasal kabuller | Backend veritabanı (burada değil) | Kalıcı, backend'e ait |
| Planlar | Backend veritabanı; `/api/site` (satıştakiler), `/api/admin/state` (yaşayanların hepsi) ve kullanıcının `planInfo`'su (kendi planı, limitleriyle, artık kimse satın alamasa da) ile gelir | Yönetici değiştirene kadar |
| Varsayılan metinler, seçenek listeleri | Kaynak kod (`i18n.ts`, `landing.ts`, `legal.ts`, `site-data.ts`, `modules.ts`) | Sonraki deploy'a kadar |
| `legalVersion` | Kaynak kod, backend de aynısını tutar | Yasal metin değişene kadar |
| Paddle nesnesi ve dinleyiciler | `paddle.ts` içindeki `loading`, `listeners` modül değişkenleri (tarayıcı belleği) | Bir sayfa yüklemesi |
| Bölgeler ve ping'ler | `use-regions.ts` içindeki `regions`, `listed` modül değişkenleri (tarayıcı belleği) | Bir sayfa yüklemesi; başarısız liste de `[]` olarak önbelleğe girer |
| Başlığın arkasındaki sahneler | Backend: sıra ve sahneler. Kaynak kod (`hero.ts`, `public/landing/hero/`): sitenin kendi sahneleri | Yönetici ya da bir deploy değiştirene kadar |
| Bir ziyaretçinin son sahnesi | `sessionStorage` anahtarı `hero`, `heroPick`'in betiği yazar | Bir sekme |
| Girişten sonraki dönüş adresi | `sessionStorage` anahtarı `ansekai-return` | Bir sekme; `takeReturn` okuyunca silinir |
| Ortam | `ANSEKAI_BACKEND_URL` (varsayılan `http://127.0.0.1:4000`), `ANSEKAI_FRONTEND_SECRET` | Süreç başlarken |

Modül dosya yazmaz, veritabanı satırı yazmaz. Her backend çağrısı `cache: "no-store"` kullanır.

## İş parçacıkları (thread) ve kilitler

Yok. Sunucu dosyaları Next'in istek işlemesi içinde çalışır ve paylaşılan değişebilir durum tutmaz. Tek paylaşılan durum tarayıcıdadır: `loading` ve `listeners` (`paddle.ts`), `regions` ve `listed` (`use-regions.ts`). Bunlar önbellekli promise'lerdir ve JavaScript tek iş parçacıklıdır, kilit gerekmez. `use-regions.ts`, bileşen kalktıktan sonra state yazılmasın diye `gone` bayrağı kullanır.

## Nasıl bozulur, nasıl toparlanır

| Durum | Ne olur |
|---|---|
| `fetchSite` için backend'e ulaşılamıyor | `fallbackSite`: kapalı site (`setup: true`, public değil). Özel site asla açılmaz. |
| `adminState`, `adminNetwork` başarısız | `null` döner; sayfa bunu bulunmayan sayfa sayar. |
| `getCurrentUser` başarısız | `null` (çıkış yapılmış gibi görünür). |
| `getBilling` başarısız | `{ enabled: false }` (ödemeler durdurulmuş gibi görünür). |
| `getPlanRequest` başarısız | `{ open: false, request: null }`. |
| `getGames`, `getGame` OK değil | Fırlatır (Next hata sayfası). `getGame` 404/401'de `null`; 503'te `/dashboard/games/<id>/down`'a yönlendirir. |
| `getRegions`, `getOAuthRequest` | OK değilse boş değer veya `null`; ağ hatasında fırlatır. |
| `publicOffers` başarısız | `null`; satıştaki her plan kendi fiyatıyla görünür. |
| Planlardan önceki bir sunucu | `site.plans` ve `user.planInfo` yoktur: kart yok, arama motorlarına teklif yok, `ownPlan` ad yerine id verir. Hiçbir sayfa bozulmaz. |
| Paddle script'i başarısız | `loadPaddle` reddeder ve `loading`'i sıfırlar, yeniden deneme çalışır. Script `window.Paddle` olmadan yüklenirse de aynısı olur. |
| Sahneler için hiçbir şey kaydedilmemiş ya da yalnızca bu sürümde olmayan adlar var | Sitenin kendi sahneleri, en azından ilki. |
| Dünyası olmayan bir sayfa | `worldOf` fırlatır, derleme durur. |
| Ping başarısız | `timePing` ve `measure` `null` verir. |
| Depolama kapalıyken `takeReturn` | `null`. |
| Bozuk dosyada `readWorld` | `not the file of a world` veya JSON hatası fırlatır. |

Toparlanma sayfayı yenileyerek olur; arka planda hiçbir şey yeniden denenmez.

## Güvenlik sınırları

Neye güvenir:
- Backend'in JSON'una (tipler çalışma anında doğrulanmaz, sadece cast edilir).
- `server.mjs`'in koyduğu `x-ansekai-client` başlığına. Backend bunu sadece sırla birlikte kabul eder.
- Dünya dosyasına: sunucu her sayıyı zaten denetlemiştir, `readWorld` derin doğrulama yapmaz.

Neyi denetler:
- `backendHeaders`, ziyaretçi yoksa hiçbir şey göndermez; `server.mjs`'siz bir istek backend için yabancıdır.
- `getOAuthRequest` sadece `/^[0-9a-f-]{36}$/`'e uyan id'leri gönderir.
- `safeReturn` sadece üç biçime izin verir: `^/connect\?request=[0-9a-f-]{36}$`, `?code=` olan ya da olmayan `/jam/<ad>` ve `?jam=` ile `&code=` olan ya da olmayan `/dashboard/jams`. Ad ve kod, `jams.ts` içindeki `slugShape` ve `codeShape`'e uymalıdır.
- `pages/` yalnızca sabitler tutar. Proxy `pages/index.ts` ve `listing.ts`'i içe alır, ikisi de başlık okuyamaz.
- `hero.ts`, yöneticinin değerlerini bir `<style>` ve bir `<script>` içine koyar: oraya yalnızca UUID'ler, `#` ve altı hex harften oluşan bir renk ve 0 ile 100 arası bir sayı girer, `heroPick` de `<` karakterini kaçırır. Sunucu kaydetmeden önce aynısını denetler.
- `markdown.ts` ham HTML'i kaçırır ve `safeSrc` ile `safeHref` izin listeleri kullanır.
- `fetchSite` dil olarak sadece `"en"` veya `"tr"` kabul eder.
- Paddle.js, onu yükleyen her sayfada `?_ptxn=` ile yazılan işlemi açar. `loadPaddle` onu script çalışmadan önce adresten çıkarır; bir işlemi bilerek yalnızca `/pay` açar, kimin olduğunu söyledikten sonra.
- Paddle.js sadece `https://cdn.paddle.com/paddle/v2/paddle.js` adresinden yüklenir; kart Ansekai'ye hiç gelmez.
- `countryCodes` Küba, İran, Kuzey Kore ve Suriye'yi dışarıda bırakır.
- `server-only` import'ları `auth.ts` ve `site.ts`'in istemci paketine girmesini engeller.
- `pluginStarter`, eklentinin adını sahibinin yazdığı gibi Luau metnine koyar. Bu, sahibinin kendi eklentisinin ilk kodudur ve başka her kod gibi sandbox içinde çalışır.

## Performans limitleri

- `color.ts` yalnızca hesap yapar: renk seçici onu elin her hareketinde çağırır.
- Her çekici yeni bir HTTP çağrısıdır (`no-store`); birkaç tanesini çağıran sayfa, sayfanın kararına göre art arda veya paralel birkaç çağrı yapar.
- `useRegions` bölge başına en fazla 5 istek yapar, bölgeler arası paralel, sayfa yüklemesi başına bir kez.
- `readWorld` ikili parçaları `slice` ile kopyalar; büyük mesh'lerde belleği kısa süre iki katına çıkarır.
- `i18n.ts` ve `landing.ts` büyüktür.
- `monthsInYear` 10'dur: bir yıl on ay fiyatlanır, ama yalnız Paddle'da onun fiyatı yokken.

## Nasıl test edilir

`plans.test.ts`, bir planın limitlerinden yazılan metinleri iki dilde, `billing.test.ts` bir kartın gösterdiği aralığı, `app-code.test.ts` uygulamanın kullanılmış bir kodu hakkında bilineni denetler, `admin-calls.test.ts` ise bütün panelde admin route'larına yardımcısının dışından giden istekleri arar. Diğer dosyaların kendi testi yoktur. `npm test` onları `kumi/` alt klasörünün testleriyle birlikte çalıştırır (`kumi/compile.test.ts`, `kumi/import.test.ts`, `kumi/layout.test.ts`); onlar frontend-kumi modülüne aittir. Buradaki güvenlik ağı tip denetleyicisi (`Dictionary` tipi iki dilin aynı anahtarlara sahip olmasını zorlar) ve build'dir.

## Nasıl eklenir / değiştirilir

1. **Yeni panel metni.** Anahtarı `i18n.ts`'te `english`'e, sonra `turkish`'e ekle (unutursan derleyici şikâyet eder). `dictionaries[language].<bölüm>.<anahtar>` ile oku.
2. **Yeni dil.** `Language`, `languages`, `isLanguage`'i genişlet, tam bir `Dictionary` ekle ve `dictionaries`'e kaydet. `site-fetch.ts`, `components/site/use-language.ts` ve kurulum formunu kontrol et. `landing.ts` ve `legal.ts`'e de kopya ekle.
3. **Yeni backend çekicisi.** `auth.ts`'te `backendUrl`, `await backendRequest()` ve `cache: "no-store"` kullanan bir async fonksiyon ekle. Hata davranışına karar ver (null, varsayılan veya fırlat) ve cevap tipini yanına yaz.
4. **Yeni faturalama yardımcısı.** Tipi `billing.ts`'e koy (sadece ödemeler açıkken varsa `Billing`'in `enabled: true` dalına). Fonksiyonları saf tut, para metni için `money()` kullan.
5. **Açılış metni.** Alanı `landing.ts`'te hem `english` hem `turkish` içinde düzenle. Yeni alan: `LandingContent`'e ve iki varsayılana ekle. Yeni bölüm: ayrıca `visible` bayrağı, `sectionOrder` ve `app/page.tsx`'te çizim. `merge` sadece varsayılanın anahtarlarını gezer.
6. **Yasal metin.** `legal.ts`'te iki dili düzenle, `legalVersion`'ı ve backend'deki aynı sürümü artır. Sadece `{name}`, `{address}`, `{email}`, `{country}`, `{site}` yer tutucularını kullan.
7. **Menüye yeni oyun modülü.** `modules.ts`'teki `gameModules`'e bir satır ekle, `app/dashboard/games/[gameId]/` altına sayfayı ekle ve id'nin `auth.ts` tiplerinde ve backend'de olduğundan emin ol.
8. **Yeni bilinen yapay zekâ uygulaması.** `known-apps.ts`'teki `apps`'e `{ name, match, color, svg }` ekle; regex'i onu da eşleyebilecek bir kaydın önüne koy.
9. **Yeni alıcı ülkesi.** ISO kodunu `countryCodes`'a alfabetik sırayla ekle.
10. **Yeni motor sayfası, karşılaştırma ya da rehber.** `pages/content/<slug>.ts` yaz (tip `PageContent`), `pages/content.ts` içindeki haritaya ve `pages/index.ts` içindeki listeye ekle: başlık en çok 60 harf, açıklama 120 ile 155 arası. `pages/worlds.ts` içinde bir dünya ve `public/worlds/` içinde başka hiçbir sayfada olmayan resimler ver; dünya yoksa derleme durur. Rota, site haritası, `llms.txt` ve alttaki bağlantılar listeden gelir. Metinler tek satırlık Markdown'dır. Kurallar: önce cevap, diğerinin daha iyi yaptığı açıkça söylenir, başkası hakkındaki her bilginin bir kaynağı olur, okundukları gün `checked`'e yazılır, kod yalnızca dokümanlardan ve örneklerden gelir. Metin değişince `updated`, fiyatlar yeniden okununca `checked` değişir.
11. **Siteyle gelen yeni sahne.** `public/landing/hero/` içine beş dosya, `hero.ts` içindeki `builtIn`'e bir kayıt ve `i18n.ts` içindeki `admin.hero.names`'e bir ad. Yönetici, deploy olmadan başkalarını ekler.
12. **Yeni site haritası parçası.** Adı `sitemapParts`'a ekle, `app/sitemaps/[name]/route.ts`'te işle, `app/sitemap.xml/route.ts`'te listele.
13. **Yeni başlangıç betiği.** `starter-code.ts`'te `pluginStarter`, `loopStarter` veya `roomStarter`'ı düzenle; önce Luau API adlarını kontrol et.
14. **Planlar.** Admin tarafının Planlar sayfasında yapılır ve satılır, burada onlarla hiçbir şey değişmez. Yalnız `pages/content/` metinleri planları, fiyatları ve limitleri sabit metin olarak yazar: onları elle değiştir, `pages/index.ts` içindeki `namedPlans`'ı da; admin tarafının o sayfası eskidiklerinde söyler. Yeni bir limit türü `PlanLimits` ve `perksOf`'ta bir satır ister.
