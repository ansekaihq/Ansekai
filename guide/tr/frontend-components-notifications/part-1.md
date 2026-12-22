# frontend-components-notifications — bölüm 1: bildirim çekmecesi ve harcama eğrisi grafiği

## Bu bölüm nedir

Ansekai, bu depodaki oyun backend platformudur. Panel (web yönetim ekranı; `Ansekai/frontend` altında Next.js/React ile yazılmıştır), geliştiricinin hangi bildirimleri alacağını seçmesini sağlar. Örneğin "bakiye azalıyor". Bir bildirim e-posta ile, Telegram ile ya da ikisiyle gidebilir.

Bu modül, o seçimin arayüzüdür. Bir düğme ve bu düğmeden açılan bir çekmece (drawer; sağdan kayarak açılan panel) içerir. Çekmecede her bildirim için küçük e-posta/Telegram kutuları açılıp kapatılır, bildirimler aranır, Telegram bağlanır ya da bağlantısı kaldırılır, bir para tutarı girilir ve grafik üzerinde bir "harcama eğrisi" sürüklenir. Her değişiklik, sonuncusundan yaklaşık 0,6 saniye sonra kendiliğinden kaydedilir.

İki kaynak dosya ve bir CSS modülü vardır (`notifications.module.css`; düğmeyi, çekmeceyi, satırları, anahtarları, grafik çizgilerini ve göstergeyi (legend) biçimlendirir). `notifications.tsx` çekmecedir. `spend-curve.tsx`, geliştirici "Spending passes your curve" bildirimini düzenlerken çekmecenin içinde gösterilen grafiktir. "Solo" bir plan adıdır; bazı bildirimler yalnızca Solo planında anlamlıdır (`user.plan === "solo"`).

## Baştan sona nasıl çalışır

```
page (balance or account) renders <Notifications solo email row?>
   |
   |- on mount: GET /api/account/notifications  +  GET /api/billing/spend   (in parallel)
   |            then GET /api/account/telegram
   |- button shows "N on" (count of notices that will really be sent)
   |
   |- click -> drawer opens (open=true)
   |     |- Escape / scrim / X -> hide() -> 200 ms slide-out -> closed
   |     |- toggle email/telegram -> flip() -> change() -> wait 600 ms -> POST /api/account/notifications
   |     |- "Link" Telegram -> POST /api/account/telegram/link -> open url -> poll GET /api/account/telegram every 2 s (max 10 min)
   |     |- "Unlink" -> POST /api/account/telegram/unlink -> reload telegram
   |     |- chip on "Balance runs low" -> number input (dollars) -> change()
   |     |- chip on "Spending passes your curve" -> <SpendCurve> -> drag points -> change()
```

Bunu kullanan sayfalar: `app/dashboard/balance/page.tsx` (kendi düğmesiyle, `row` olmadan) ve `app/dashboard/account/page.tsx` (bir kartın içinde satır olarak, `row`). İkisi de `solo={user.plan === "solo"}` ve `email={user.email}` geçirir.

`/api/...` rotalarını Next.js tarafı/backend sunar; bu modül yalnızca onları çağırır. Sunucu kodları bu parçada yoktur (belirsiz: tam sunucu işleyicileri).

## Dosyalar

### `Ansekai/frontend/src/components/notifications/notifications.tsx` — düğme, çekmece, kaydetme ve Telegram bağlama

Bir istemci bileşenidir (client component, `"use client"`). `./spend-curve` içinden `SpendCurve` ve `Spend` tipini, `./notifications.module.css` içinden de stilleri içe aktarır.

#### type `Channels`
`{ email: boolean; telegram: boolean }`. Bir bildirimin nereye gideceği.

#### type `Settings`
`Record<string, Channels & { cents?: number; curve?: number[] }>`. Bildirim kimliğinden (`balance_low` gibi) kanallarına giden bir harita. `cents` yalnızca `balance_low` için kullanılır (tutar, cent cinsinden). `curve` yalnızca `spend_fast` için kullanılır (cent cinsinden 5 sayı, bkz. `SpendCurve`).

#### type `Telegram`
`{ available; linked; username }`. `/api/account/telegram` yanıtıdır: Telegram botunun bu sunucuda var olup olmadığı, bu hesabın bağlı olup olmadığı ve Telegram kullanıcı adı.

#### type `Notice`
`{ id, title, text, solo?, setting? }`. Listedeki bir satır. `solo: true` olan bildirim Solo olmayan hesaplarda gizlenir. `setting` değeri `"amount"` ya da `"curve"` olabilir; satırın altında bir düzenleyici açan küçük bir çip (chip) gösterir.

#### constant `groups`
Tüm bildirimlerin gruplar halinde listesi. Bugün tek grup vardır: `balance` ("Balance and spending"). Beş bildirim içerir: `balance_low` (amount), `spend_fast` (curve), `topup`, `regions_stopped` (solo), `game_stopped` (solo). Koddaki yorum şunu söyler: yeni bir bildirim, burada bir satır artı sunucudaki olayıdır. Kimlikler, sunucunun bildirim ayarlarında kullandığı kimliklerle eşleşmelidir.

#### function `MailIcon()`
Satır içi (inline) bir SVG zarf döndürür; 15x15, `currentColor` kullanır. E-posta kanal kartında, grup başlığı düğmesinde ve anahtarlarda kullanılır. Yan etkisi yoktur.

#### function `PlaneIcon()`
Aynısı, ama bir kağıt uçak (Telegram simgesi).

#### function `Toggle({ on, label, children, onFlip })`
`role="switch"` ve `aria-checked={on}` taşıyan küçük bir düğme. `label` hem `aria-label` hem `title` olur. `children` simgedir. Açıkken yeşildir (CSS'te `aria-checked` üzerinden, `styles.toggle` ile yapılır). Tıklanınca `onFlip` çağrılır. Her bildirim için her kanalda bir kez kullanılır.

#### function `Notifications({ solo, email, row = false })` (dışa aktarılır)
Ana bileşen. Prop'lar: `solo` (hesap Solo planında mı), `email` (e-posta hedefi olarak gösterilir; boşsa "No email yet" görünür), `row` (tek başına bir "Notifications" düğmesi yerine, "N on" ve "Manage" ile bir kart satırı olarak çizilir).

Tuttuğu durum (state): `open`, `settings` (yüklenene kadar null), `telegram`, `spend`, `query` (arama metni), `folded` (daraltılmış grupların kimlikleri), `editing` (düzenleyicisi açık olan bildirimin kimliği), `amount` (girdideki dolar metni), `state` (`saved`/`saving`/`failed`), `linking`, `closing`. Ref'ler: `close` (X düğmesi, odaklamak için) ve `timer` (kaydetme gecikmesi, debounce, zamanlayıcısı).

İç parçalar, kaynaktaki sırayla:

- `loadTelegram` (useCallback): `no-store` ile GET `/api/account/telegram`. Hata olursa gövde null olur. Sonucu `telegram` içine koyar ve döndürür. Ağ hataları yutulur (`.catch(() => null)`), bu yüzden Telegram yalnızca kullanılamıyor gibi görünür.
- İlk `useEffect` (bir kez çalışır, `loadTelegram`'a bağlıdır): bildirim ayarlarını ve ayın harcamasını paralel getirir. Ayarlar geldiyse saklar, ancak harcama yanıtında bir eğri varsa `spend_fast.curve` değerini onunla değiştirir (harcama uç noktasının eğrisi önceliklidir, yoksa ayarlardakine dönülür). `amount` değerini `balance_low.cents / 100` olarak, 2 ondalıkla ayarlar. Sonra `spend` değerini saklar (null olabilir) ve Telegram'ı yükler. Ayarları getirme başarısız olursa `settings` null kalır, düğme devre dışı kalır ve "Loading" (row) gösterir ya da sayı göstermez.
- `hide` (useCallback): CSS'in kayarak kapanma animasyonunu oynatması için `closing` değerini ayarlar, 200 ms sonra `open=false`, `closing=false` yapar. 200 ms, `.layer[data-closing="true"]` üzerindeki CSS `slideOut` ve `fadeOut` animasyonlarıyla (0.2s) eşleşir. `prefers-reduced-motion: reduce` varsa animasyonlar kapanır, ama 200 ms gecikme yine de işler.
- İkinci `useEffect` (`open`, `hide`'a bağlıdır): yalnızca çekmece açıkken çalışır. `hide` çağıran bir Escape tuşu işleyicisi kaydeder, arkadaki sayfa kaymasın diye `document.body.style.overflow = "hidden"` yapar ve kapatma düğmesine odaklanır. Temizlik (cleanup) eski overflow değerini geri yükler ve dinleyiciyi kaldırır.
- `shown` (`query`, `solo` üzerinde useMemo): süzülmüş gruplar. Bir bildirim, (`solo` ise ya da bildirim solo değilse) ve küçük harfli arama kelimeleri `title + text` içinde geçiyorsa tutulur. Hiç bildirimi kalmayan gruplar atılır.
- `change(next, cents = amount)`: kaydetme fonksiyonu. `settings`'i ayarlar, durumu `saving` yapar, eski zamanlayıcıyı temizler ve 600 ms sonra `{ notifications: wanted }` verisini `/api/account/notifications` adresine POST eder. `wanted`, `balance_low.cents = max(0, round(Number(cents) * 100) || 0)` uygulanmış `next`'tir; yani hatalı bir sayı 0 olur. Yanıt ok ise `saved`; ok değilse ya da ağ hatasında `failed`. 600 ms'lik bir pencerede yalnızca son değişiklik gönderilir, ama tüm ayar nesnesi gönderilir. Tutarın ayrıca geçirildiğine dikkat: aynı render'da `amount` durumu henüz güncellenmemiş olabilir.
- `flip(ids, channel)`: bir kanalı değiştirir. Tek kimlikle o bildirimi basitçe tersine çevirir. Birden çok kimlikle (grup başlığı düğmesi) `on = !ids.every(id => settings[id]?.[channel])` hesaplar: hepsi açıksa hepsini kapatır; değilse hepsini açar. `settings` null ise hiçbir şey yapmaz. `change` çağırır.
- `link()`: Telegram bağlama. `linking` değerini ayarlar, `/api/account/telegram/link` adresine `{}` ile POST eder, `{ url }` bekler. url yoksa durur. url varsa `window.open(url, "_blank", "noopener")` çalışır (kullanıcı botta Start'a basar), sonra `linked` olana ya da 600 000 ms (10 dakika) geçene kadar her 2 saniyede `loadTelegram` yoklar (poll), ardından `linking` değerini temizler.
- `unlink()`: `/api/account/telegram/unlink` adresine POST eder, sonra Telegram durumunu yeniden yükler.
- `telegramOn` = `telegram?.available`. False ise tüm Telegram arayüzü gizlenir.
- `count`: e-postayla açık olan, ya da Telegram bağlıyken Telegram'la açık olan görünür bildirimlerin sayısı. Ayarlar yüklenene kadar 0. "N on" / "None on" olarak gösterilir.

Çizim: kapalı düğme (`row` için `styles.summary`, aksi halde `styles.open`; ayarlar yüklenene kadar devre dışı). Açıkken ve ayarlar varken: bir scrim'li (arka perde, tıklanınca kapatır) katman ve bir `aside` iletişim kutusu (`role="dialog"`, `aria-modal`). İçinde: kapatma düğmeli bir başlık; bir kanallar bloğu (adresiyle E-posta; bağlanırken "Press Start in Telegram", `@username`, "Linked" ya da "Not linked" ve bir Link/Unlink düğmesiyle Telegram); bir arama kutusu; liste (her grubun bir katlama düğmesi vardır, `title · count` gösterir ve grup geneli e-posta/Telegram düğmeleri taşır; her bildirim satırında başlık, metin, isteğe bağlı bir çip ve anahtarlar bulunur; `editing` eşleştiğinde satırın altında düzenleyici açılır: `amount` için bir sayı girdisi, ya da `spend` ve `settings.spend_fast.curve` varsa `curve` için `SpendCurve`); "No notification matches." boş mesajı; ve "Saving...", "Couldn't save, check the amount" ya da "Saved as you change them" gösteren bir alt bilgi (`role="status"`).

Ayrıntılar: bir grup yalnızca `folded` içindeyse ve arama boşsa katlanmış gösterilir (arama katlamayı açar). Tutar çipinin metni `$` + 2 ondalıklı tutardır. Para girdisi `type=number`, `min=0`, `step=1` olarak ayarlıdır. Çağıranlar: `balance/page.tsx` ve `account/page.tsx`.

Uç durumlar: bileşen, `groups` içindeki her kimlik için `settings[notice.id]` değerinin var olduğuna güvenir (eksik bir kimlik, `settings[notice.id].email` okunurken render sırasında hata fırlatır). İlk yükleme de `notifications.balance_low` ve `notifications.spend_fast` değerlerinin var olduğunu varsayar.

### `Ansekai/frontend/src/components/notifications/spend-curve.tsx` — ayın grafiği

Bir SVG grafik çizen istemci bileşeni: bu ay harcanan para, geçen ayın toplamı ve sürüklenebilir 4 noktalı bir eğri. Fikir şu: geliştirici "8. güne kadar en fazla $X, 15. güne kadar en fazla $Y harcamış olmayı bekliyorum..." der. Gerçek harcama eğrinin üstüne çıkarsa bir bildirim gönderilir.

#### type `Spend` (dışa aktarılır)
`{ monthStart: string; days: number; samples: {at, cents}[]; usedCents; lastMonthCents; curve: number[]; drawn: boolean }`. `/api/billing/spend` sonucudur. `monthStart` `2026-12-01` gibi bir tarihtir, `days` ayın uzunluğu, `samples` zaman içindeki harcama noktaları, `usedCents` şimdiye kadarki toplam, `lastMonthCents` önceki ay, `curve` cent cinsinden 5 değerdir. `drawn` bu dosyada kullanılmaz (belirsiz: anlamı, büyük olasılıkla "kullanıcı eğriyi kendisi çizdi").

#### type `Point`
SVG birimlerinde `{ x, y }`.

#### constants `width`, `height`, `pad`, `ticks`
Grafik boyutu 400 x 180; dolgu (padding) solda 38, sağda 12, üstte 22, altta 26. `ticks = [0, 0.25, 0.5, 0.75, 1]`: eğri noktalarının, ayın bir payı olarak x konumlarıdır (başlangıç, çeyrekler, son). Bu yüzden `curve` 5 girdiden oluşur.

#### function `dollars(cents)`
Etiketler için centleri biçimlendirir. 10000 cent ya da daha fazlası: yuvarlanmış tam dolar (`$120`). Aksi halde `$` + değer; tam dolarsa 0 ondalık, değilse 2 (`$5`, `$5.50`). Eksen etiketlerinde, ipucu kutusunda (tooltip) ve göstergede kullanılır.

#### function `stepOf(highest)`
Etiketler $10, $20, $30 diye okunsun diye yuvarlak bir eksen adımı seçer. `raw = highest * 1.08 / 4` alır, altındaki on kuvvetini bulur ve bu kuvvetin 1, 2, 2.5, 5, 10 katlarından `raw`'a eşit ya da ondan büyük olan ilkini seçer (bulunamazsa `raw`'a döner). Dört adım böylece en yüksek değerin üstüne ulaşır. Örnek: en yüksek 1000 cent, raw 270, kuvvet 100, adım 500 verir (eksen 2000'e kadar gider).

#### function `smoothPath(points)` (dışa aktarılır)
Noktalardan geçen bir SVG yol (path) metnini monoton kübik eğri olarak kurar (aşmaz, yani yükselen bir çizgi yalnızca yükselir). 3'ten az noktayla düz `M`/`L` çizgileri üretir. Aksi halde noktalar arası eğimleri hesaplar (sıfıra bölme `|| 1` ile korunur), teğetleri bulur (uçlarda en yakın eğim kullanılır; ortada komşu eğimler işaret değiştiriyorsa 0, değilse harmonik ortalama `2ab/(a+b)`) ve her parça için, kontrol noktaları aralığın üçte biri kadar içeride olan bir `C` Bezier üretir. Saf (pure) fonksiyondur. Eğri için ve gerçek harcama çizgisi için kullanılır (dışa aktarılır ama yalnızca bu dosyada kullanılır; başka çağıran bulunamadı).

#### function `SpendCurve({ spend, curve, onChange })` (dışa aktarılır)
Prop'lar: `spend` verisi, mevcut `curve` (5 cent değeri) ve ebeveynin kaydetmek için kullandığı `onChange(newCurve)`. Yalnızca `Notifications` tarafından çağrılır.

Kurulum: `svg` ref'i; `useId()` ile gelen ve `:` karakterleri çıkarılmış `id` (iki grafiğin çakışmaması için benzersiz gradyan kimlikleri üretmekte kullanılır); `dragging` (sürüklenen noktanın indeksi ya da null); `useState(() => Date.now())` ile bir kez sabitlenen `now`. `step` = `stepOf(max(curve değerleri, usedCents, lastMonthCents, 1000))` ve `top = step * 4`, y ekseninin tepesidir. `start` ay başlangıcıdır (UTC), `span` ayın uzunluğu milisaniye cinsindendir, `today` ayın geçen payıdır ve 0..1 arasına sıkıştırılır.

Yardımcılar: `x(share)` ve `y(cents)` veriyi SVG koordinatlarına eşler. `curvePoints` sürüklenebilir 5 noktadır. `actualPoints` (day 0, 0) ile başlar, sonra her örnek, sonra (today, usedCents); x değeri bir önceki noktadan büyük olmayan noktalar süzülür, böylece çizgi yalnızca ileri gider. `line` ve `actual` yumuşatılmış yollardır. `steps` 4 ızgara değeridir.

- `place(index, cents)`: bir noktayı taşır ve eğriyi azalmayan halde tutar: ondan önceki noktalar en çok `cents` olacak şekilde sınırlanır (`min`), sonrakiler en az `cents` olacak şekilde yükseltilir (`max`). `onChange` çağırır.
- `move(event)`: svg üzerinde işaretçi hareketi (pointer-move). Yalnızca sürükleme sırasında çalışır. İşaretçinin y değerini (svg sınır kutusunu kullanarak) cente çevirir, 50 centin katına yuvarlar, 0'ın altına düşürmez ve `place` çağırır.

Çizim sırasıyla: gradyanlar ve bir parlama (glow) filtresi; ızgara çizgileri ve dolar etiketleri; taban çizgisi; x etiketleri ("Day 1", sonra çeyrekler ve son için gün numaraları); geçen ayın kesikli çizgisi (yalnızca 0'ın üstündeyse); eğri alanı ve çizgisi; gerçek harcama alanı ve çizgisi; "today" dikey çizgisi ve güncel harcamada bir nokta; 1 ile 4 arası noktaların tutamaçları (handle; 0. nokta, ay başlangıcı, sürüklenemez). Her tutamaç `role="slider"`, `aria-label` "Day N" ve `aria-valuenow` taşıyan bir dairedir, sürüklenirken büyür ve işaretçi basıldığında sürüklemeyi başlatır (işaretçiyi svg üzerinde yakalar, böylece sürükleme dairenin dışında da sürer). Klavye: ArrowUp 50 cent ekler, ArrowDown 50 çıkarır (0'ın altına inmez). Sürüklerken değeri gösteren küçük bir ipucu kutusu çıkar ve grafiğin kenarları içinde tutulur. İşaretçi bırakma/iptal sürüklemeyi bitirir. Aşağıdaki gösterge (legend) "Your curve, $X by the end" (son nokta), "This month $Y" ve 0'ın üstündeyse "Last month $Z" der.

Uç durumlar: `curve` 5 girdili olmalıdır (gösterge `curve[4]` okur). `spend.days` 0 olursa `today` hesabında sıfıra bölme olur (belirsiz: sunucu days > 0 garanti ediyor mu). İpucu kutusu metni `curve[index]` kullanır. `--brand` renkleri site CSS'inden gelir; yeşil `#2fbf7f` koda sabit yazılmıştır.

## Ayarlar, sabitler ve sınırlar

| name | value | meaning |
| --- | --- | --- |
| save debounce | 600 ms | son değişiklikten sonra POST öncesi bekleme |
| slide-out delay in `hide` | 200 ms | çekmece kaldırılmadan önceki süre |
| Telegram poll interval | 2000 ms | bağlanıp bağlanmadığının ne sıklıkla denetlendiği |
| Telegram poll limit | 600 000 ms | 10 dakika sonra beklemeyi bırak |
| `width` / `height` | 400 / 180 | SVG viewBox |
| `pad` | left 38, right 12, top 22, bottom 26 | grafik kenar boşlukları |
| `ticks` | 0, 0.25, 0.5, 0.75, 1 | eğri noktalarının ay içindeki konumları |
| drag/keyboard step | 50 cents | sürükleme yuvarlaması, ok tuşu adımı |
| axis minimum basis | 1000 cents | eksen hiçbir zaman $10'dan azına göre ölçeklenmez |
| `stepOf` factors | 1, 2, 2.5, 5, 10 | izin verilen yuvarlak adımlar |
| `stepOf` headroom | 1.08 | eksen en yüksek değerin yüzde 8 üstüne çıkar |
| API routes | `/api/account/notifications` (GET, POST), `/api/billing/spend` (GET), `/api/account/telegram` (GET), `/api/account/telegram/link` (POST), `/api/account/telegram/unlink` (POST) | arayüzün çağırdıkları |

## Dikkat edilecek tuzaklar

- `groups` içindeki bildirim kimlikleri, sunucunun döndürdüğü ayarlarda bulunmalıdır. Kod `settings[notice.id].email` değerini denetlemeden okur.
- Yükleme kodu `body.notifications.balance_low` ve `spend_fast` değerlerini doğrudan okur; sunucu birini bırakırsa yükleme, asenkron effect içinde hata fırlatır.
- `change` her zaman ayar nesnesinin tamamını gönderir; debounce zamanlayıcısı bir ref'tir, bu yüzden hızlı düzenlemeler tek bir isteğe toplanır.
- `amount` girdisi, `change(settings, newValue)` çağrısını yeni metinle bilerek yapar: `amount` durumu o render'da henüz güncellenmemiştir.
- Hatalı bir tutar sessizce 0 cent olur. "failed" alt bilgi mesajının "check the amount" demesi, sunucunun bazı tutarları reddedebileceği anlamına gelir.
- Eğri azalmayan kalmalıdır; `place` bunu sağlar, sürüklemeyi değiştirirseniz bunu koruyun.
- Telegram yoklaması, çekmece kapansa ya da bileşen kaldırılsa (unmount) bile `setTimeout` ile sürer (temizlik yoktur); bağlanana ya da 10 dakika geçene kadar devam eder.
- Kaydetme zamanlayıcısı unmount'ta temizlenmez, bu yüzden bekleyen bir kaydetme kapatıldıktan sonra da gider (muhtemelen istenen budur).
- `hide` içindeki 200 ms, CSS kapanma animasyonuyla uyuşmalıdır.
- `SpendCurve` bir kez alınan sabit bir `now` kullanır, bu yüzden çekmece açık kaldıkça "today" çizgisi hareket etmez.
- `smoothPath` x'in arttığını varsayar; `actualPoints` bunu garanti etmek için süzülür.

## Nasıl değiştirilir

1. Yeni bir bildirim ekleme: `notifications.tsx` içinde `groups`'taki bir gruba bir girdi ekleyin (`id`, `title`, `text`, isteğe bağlı `solo`). GET yanıtında `settings[id]` var olsun diye sunucuya ilgili olayı ve varsayılan ayarları ekleyin. Proje kurallarının dediği gibi CHANGELOG'a Unreleased altına bir satır ekleyin.
2. Yeni bir grup ekleme: `groups` içine yeni bir `{ id, title, notices }` nesnesi ekleyin. Grup başlığı anahtarları ve katlama otomatik çalışır.
3. Yeni bir düzenlenebilir ayar ekleme: `type Notice` içindeki `setting` birleşimini (union) genişletin, bir çip çizimi ekleyin (satırdaki `notice.setting === ...` denetimleri), `editing === notice.id` için satırın altına bir düzenleyici bloğu ekleyin ve `change` fonksiyonunun yeni değeri gönderdiğinden emin olun (ayar nesnesi bütün olarak gönderilir; `change` içinde yalnızca `balance_low.cents` özel ele alınır).
4. Başka bir kanal ekleme (örneğin Discord): `type Channels` tipini genişletin, `PlaneIcon` gibi bir simge bileşeni ekleyin, `channels` bloğuna bir kanal kartı ekleyin ve satıra ile grup başlığına anahtarlar ekleyin (`flip` zaten bir kanal anahtarı alır).
5. Grafiği değiştirme: `ticks` değerini düzenleyin (sunucudaki eğri nokta sayısıyla birlikte, çünkü gösterge `curve[4]` okur), eksen adımları için `stepOf` fonksiyonunu ya da `move` ve ok tuşlarındaki 50 cent yuvarlamasını değiştirin.
