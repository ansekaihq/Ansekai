# frontend-dashboard-game-settings — bölüm 1: oyunun Settings sayfası (sayfa, oda bölgeleri, deploy key'ler)

## Bu bölüm nedir

Ansekai bir oyun backend'idir: geliştiriciler bir web panelinde (dashboard) bir "oyun" oluşturur, Ansekai da o oyun için sunucuları, kayıtları (save), odaları ve script'leri çalıştırır. Bu bölüm, o panelde **tek bir oyunun Settings sayfasıdır**; URL'si `/dashboard/games/<gameId>/settings`. Dört sekmeli bir Next.js (React) sayfasıdır. Klasörün üç dosyası burada anlatılır, Mail sekmesi [bölüm 2'dedir](part-2.md):

- `page.tsx` sayfanın kendisidir. Sunucuda çalışır, oyunu yükler ve açık sekmenin kartlarını gösterir.
- `room-regions.tsx` oyunun **odalarının** hangi **bölgelerde** (region) açılabileceğini seçtiğiniz karttır. (Bölge, tek bir yerdeki sunucu grubudur, örneğin Frankfurt. Oda, oyuncuların katıldığı canlı bir maç ya da oturumdur. Oyunun kayıtları kalıcı olarak "home" (ana) bölgesinde kalır.)
- `deploy-keys.tsx` **deploy key** oluşturduğunuz karttır. Deploy key, bir aracın (Ansekai CLI ya da bir CI işi gibi) kod göndermek için kullandığı gizli bir metindir: plugin'ler (sunucuda çalışan Luau script'leri), oda şablonları ve loop'lar (zamanlayıcıyla çalışan kod). Anahtar yalnızca bu oyunun koduna erişir, hesabın geri kalanına asla erişmez.

Client kartları backend ile `fetch` kullanarak `/api/...` URL'leri üzerinden konuşur. Bu API route'larının dosyaları bu klasörde yoktur ve frontend kaynağında bu adlarla bir `app/api` klasörü de yoktur. `next.config.ts` içinde her `/api/:path*` isteğini backend'e (Ansekai ana sunucusu) `${backendUrl}/api/:path*` adresine ileten bir rewrite vardır; yani bu route'lar backend'de yaşar.

## Baştan sona nasıl çalışır

```
browser opens /dashboard/games/<id>/settings?tab=<tab>
        |
  page.tsx (server): await params + searchParams -> getGame(id) + getBilling()   (in parallel)
        |  no game? redirect("/dashboard")
        v
  renders: title, the row of tabs, and one of them:
  general  "Game" facts card,
           SpendLimit (only if billing.enabled),
           <DeleteGame>
  regions  <RoomRegions gameId>   (client)  -> GET /api/game/rooms/regions?id=
                                            -> GET /api/billing
                                            -> timePing() to each region probe
                                            -> POST /api/game/rooms/regions  (on click)
                                            -> POST /api/billing/extra-regions (Solo switch)
  mail     <MailAccounts gameId>  (client)  -> /api/game/mail...   (part 2)
  keys     <DeployKeys gameId>    (client)  -> GET  /api/deploy-keys?gameId=
                                            -> POST /api/deploy-keys/create | scopes | delete
```

1. Sunucu sayfası route parametrelerini ve adresteki sekmeyi bekler, sonra oyunu ve billing (faturalama) bilgisini aynı anda yükler.
2. Oyun yoksa (ya da kullanıcının görmesine izin yoksa) sayfa `/dashboard` adresine yönlendirir.
3. Yalnızca açık sekmenin kartları çizilir. Bir client kartı ilk çizimden sonra kendi verisini yükler; böylece sayfa hızlı açılır ve kart sonradan dolar.
4. Bölge ve anahtar değişiklikleri hemen kaydedilir, "Save" düğmesi yoktur (istisna: anahtar oluşturmak, bir dialog içindeki formdur).

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings/page.tsx` — sekmeleri taşıyan sunucu sayfası

Bir React Server Component'tir. Oyunu sunucuda okuyan tek dosyadır. Ortak stiller için `../game.module.css`'i, kendi `settings.module.css`'ini, `@/components/billing/spend-limit` içinden `SpendLimit` kartını ve `../delete-game` içinden `DeleteGame`'i import eder (ikisi de bu parçanın dışındadır).

#### `metadata`
Next.js sayfa metadata'sı. Tarayıcı sekmesi başlığını "Settings · Ansekai" yapar. Yalnızca Next.js tarafından okunur.

#### `tabs` (sabit)
Kimlikleri ve etiketleriyle altı sekme: `general` "General", `jam` "Game jam" (sadece süren bir game jam'de olan için, bkz. [frontend-jams](../frontend-jams/part-1.md#bir-oyun-hangi-jam-için)), `regions` "Room regions", `mail` "Mail", `keys` "Deploy keys", `costs` "Costs". Bütün sınırları kaldıran bir sunucuda Costs yoktur. Kimlik adreste `?tab=` olarak durur, General'da yoktur.

#### `createdOn(date: string)`
Özel (private) yardımcı fonksiyon. ISO tarih metnini "December 21, 2026" gibi uzun bir İngilizce tarihe çevirir; sunucu ve tarayıcı aynı sonucu görsün diye her zaman UTC kullanır. Yalnızca bir kez, "Created" bilgisi için kullanılır.

#### `Settings({ params, searchParams })` (async, export edilmez)
Asıl işi yapar. `params` ve `searchParams` birer Promise'tir (Next.js 15+ tarzı), bu yüzden `gameId`'yi ve sekmeyi almak için await edilirler. `tabs` içinde olmayan bir sekme General'ı açar. Sonra `@/lib/auth` içinden `Promise.all([getGame(gameId), getBilling(), getCurrentUser()])` ile hepsi birden yüklenir. `game` boşsa `redirect("/dashboard")` çağrılır. Aksi halde bir `h1` "Settings", bir alt başlık ve her sekme için bir bağlantı taşıyan bir `nav` çizer (açık olanda `aria-current="page"`, sayfa zıplamasın diye `scroll={false}`). Altında açık sekme durur:
- General: bir tanım listesi içeren "Game" kartı: Name, Region (`game.region`, boşsa "This server" metni), Created; ve oyunun ve kayıtlarının kalıcı olarak kendi bölgesinde kaldığını, odaların ise daha fazla bölgede çalışabileceğini söyleyen bir ipucu. Sonra yalnızca `billing.enabled` iken `SpendLimit`; `game.id` ve `billing.overage` değeri `initial` olarak verilir (spend limit, plan üstündeki kullanım için para üst sınırıdır); ve id ile ad verilen `DeleteGame`;
- Room regions: oyun id'siyle `RoomRegions`;
- Mail: oyun id'siyle `MailAccounts`, [bölüm 2'ye](part-2.md) bakın;
- Deploy keys: oyun id'siyle `DeployKeys`;
- Costs: bu dosyadaki sunucu bileşeni `GameCosts`. `getCosts()` ile sorar ve `CostsView`'u `only` ile gösterir, bkz. [Costs](../frontend-dashboard-costs/README.md).
Uç durum: billing kapalıyken (ücretsiz beta) spend limit kartı hiç görünmez.

#### `SettingsPage({ params, searchParams })` (default export)
Next.js'in bağladığı sayfa. Üretilmiş `PageProps<"/dashboard/games/[gameId]/settings">` tipiyle yazılmıştır. Async işin akışla gelebilmesi için `Settings`'i `<Suspense fallback={null}>` içine sarar; yüklenirken hiçbir şey gösterilmez. Yalnızca Next.js çağırır.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings/settings.module.css`
`.tabs` sınıfını biçimlendirir: kum rengi bir çubukta bir sıra hap, açık olan beyazdır. Küçük ekranda sıra yana kayar.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings/room-regions.tsx` — odaların nerede açılabileceğini seç

Bir client component'tir (`"use client"`). Her bölgeyi sağlık durumu ve ping ile bir aç/kapa düğmesi olarak gösterir, planın üst sınırını uygular ve her tıklamayı kaydeder. İki CSS modülü kullanır: `../../../dashboard.module.css` (`panel` adıyla import edilir; bölge düğmeleri, noktalar, ping etiketleri için) ve `../game.module.css` (`styles` adıyla import edilir; kart, ipucu, hata için).

#### `Regions` ve `Paid` tipleri
`Regions`, `GET /api/game/rooms/regions` cevabıdır: `selected` (kaydedilmiş bölgeler, burada arayüz kullanmaz), `active` (şu an kullanılan bölgeler, işaretli gösterilir), `available` (`@/lib/auth` içinden `Region` nesneleri listesi; burada kullanılan alanlar `name`, `servers`, `healthy`, `probe`), `home` (oyunun home bölgesinin adı), `max` (planın izin verdiği bölge sayısı) ve `extraRegions` (Solo'daki "every region" anahtarının açık olup olmadığı). `Paid`, `GET /api/billing` cevabıdır: `enabled` ve isteğe bağlı bir `balance` (içinde `cents` ve `stopRegionsCents`; bakiye bu seviyenin altına inince ek bölgeler durur).

#### `multiplierOf(regions: number)`
İlk bölgeden sonraki bölgelerde kullanım için fiyat çarpanını döndürür: `min(2 + 0.1 * max(regions - 2, 0), 3)`. Yani 2 bölge = 2.0, 3 = 2.1, 12 ve üzeri = 3.0. Yorum satırı, sunucunun da aynı şekilde hesapladığını söyler (sunucu kodu bu parçada yok, bu yüzden ikisini elle aynı tutmak gerekir). Yalnızca "Every region" etiketinde çağrılır.

#### `problems` (sabit)
Backend hata kodlarını anlaşılır metne eşler: `too_many_regions` -> "Your plan can't pick more regions."; `unknown_region` -> "That region has no server anymore."

#### `serversOf(region)`
Bölge adının altındaki metin. `healthy === 0` ise "Down right now" döndürür. Aksi halde tekil/çoğul kurallarıyla "N server(s)", bazı sunucular sağlıklı değilse ayrıca ", H healthy" ekler.

#### `healthOf(region)`
"down", "partial" ya da "healthy" döndürür. CSS düğmeyi renklendirebilsin diye `data-health` niteliği olur.

#### `RoomRegions({ gameId })` (export edilen component)
State: `regions` (sunucu cevabı), `picked` (ekranda işaretli görünen), `pings` (bölge adı -> ms ya da null), `problem`, `notice` ("Saved."), `paid`. İki ref: `saving` (kayıtlar sırayla çalışsın diye bir promise zinciri) ve `saved` (sunucunun onayladığı son liste).

- **`load`** (`gameId` üzerinde useCallback): `/api/game/rooms/regions?id=<gameId>` adresine GET atar. Başarısız olursa "Couldn't load the regions. Try again." yazar ve durur. Sonra `/api/billing` adresine GET atar (no-store; ağ hatası `null` olur) ve yalnızca `ok` ise `paid` içinde saklar. `regions`'u ayarlar, `picked = body.active`, `saved.current = body.active` yapar. Sonra `probe` değeri null olmayan her uygun bölge için beklemeden `timePing(probe)` başlatır ve sonucu geldikçe `pings` içine yazar. İlk effect tarafından ve Solo anahtarından sonra çağrılır.
- **ilk `useEffect`**: `load`'u bir `setTimeout(0)` içinde çağırır ve cleanup'ta zamanlayıcıyı temizler (effect içinde setState'i eşzamanlı çağırmamak için).
- **`toggle(name)`**: bölgeyi listeye ekler ya da listeden çıkarır. Yeni liste boş kalacaksa hiçbir şey yapmaz (odaların en az bir bölgeye ihtiyacı vardır). Aksi halde `picked`'i hemen günceller (iyimser, optimistic), mesajları temizler, sonra `saving.current` zincirine `/api/game/rooms/regions` adresine `{ gameId, regions: next }` POST eden bir adım ekler. Sunucu `active` ile cevap vermelidir; bu `saved.current` olur ve "Saved." bildirimi görünür. Herhangi bir hatada `picked`'i `saved.current` değerine geri alır ve eşlenen problem metnini (ya da "Couldn't save that. Try again.") gösterir. Adımlar zincirlendiği için son tıklama kazanır ve iki tıklama asla yarışmaz. Not: `next`, tıklama anındaki `picked`'ten oluşturulur; yani çok hızlı tıklamalar kaydedilmiş duruma değil ekrandaki duruma dayanır, reddedilen her şeyi geri alma düzeltir.
- **`switchEvery(on)`**: Solo planın "every region, paid from your balance" anahtarı. `/api/billing/extra-regions` adresine `{ gameId, on }` POST eder. Başarısızlıkta `balance_low` hatası, dolar sınırı `stopRegionsCents / 100` (iki ondalık) ile bir metin gösterir; başka her hata "Couldn't change that. Try again." gösterir. Başarıda her şeyi yenilemek için `load()` çağırır (`max` ve `active` listesi değişir).
- **render**: `regions` null iken varsa yükleme hatasını, yoksa hiçbir şey göstermez. `full = picked.length >= regions.max`. Başlık `notice` ya da "`N of max`" gösterir (role status). Her bölge, `role="checkbox"` ve `aria-checked` olan bir `button`'dır. Şu durumlarda devre dışıdır (disabled): işaretli değilse ve (plan doluysa ya da bölgede 0 sağlıklı sunucu varsa), ya da işaretliyse ve seçilen tek bölge oysa. Bir `title` nedenini açıklar. Ad ("This server" boş ad için), bir ping etiketi (yalnızca `probe` null değilse: bekleme sırasında "··· ms", null için "no answer", yoksa "N ms"; `speedOf` ile renklenir), bir durum noktası ve ya "Home of the game" (home olup sağlıklıysa) ya da `serversOf` gösterir. İşaretli durum için küçük bir SVG onay işareti çizilir. "Every region" checkbox etiketi yalnızca `paid?.enabled` iken ve (`regions.max <= 1` ya da `regions.extraRegions` zaten açıkken) gösterilir. Fiyatı açıklar: ilk bölgeden sonraki bölgelerdeki kullanım `multiplierOf(...)`x sayılır, ilk bölge ve home plan içinde kalır. En sonda `problem` paragrafı gelir.
Çağıran: `page.tsx`. `@/lib/ping` içindeki `timePing` ve `speedOf`'a bağlıdır (`timePing`, bağlantıyı açmak için bir kez `<probe>/api/network/ping` adresini fetch eder, sonra 3 zamanlı tur yapar, en iyisini ms olarak döndürür, en az 1; hata ya da ok olmayan cevapta null döndürür; `speedOf`, 80 ms altı için "fast", 180 altı için "ok", aksi halde "slow" verir).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/settings/deploy-keys.tsx` — deploy key oluştur, kısıtla ve sil

`../game.module.css` kullanan bir client component'tir. Gizli metin (secret) yalnızca bir kez gösterilir; sunucu sadece hash'ini tutar (dialog bunu söyler).

#### `Scope` ve `DeployKey` tipleri
`Scope`, "read", "write", "publish", "delete" değerlerinden biridir. `DeployKey`, `{ id, name, prefix, scopes, createdAt, lastUsedAt | null }` biçimindedir. `prefix`, secret'ın başlangıcıdır; bir anahtarı tanıyabilesiniz diye gösterilir.

#### `scopes` (sabit)
Dört scope, her biri bir etiket ve üzerine gelince çıkan bir başlıkla: Read = plugin'leri, oda şablonlarını ve loop'ları listele ve oku; Write = onları oluştur ve kaydet (canlı sürüm olduğu gibi kalır); Publish = bir sürümü canlıya al ya da geri al; Delete = onları sil.

#### `problems` (sabit)
Hata kodlarından metne: `invalid_name` (ad en fazla 60 karakter), `invalid_scopes` (en az bir tane seç), `too_many_keys` (oyun başına en fazla 20 anahtar), `key_not_found` (zaten silinmiş).

#### `when(date)`
Bir tarihi "Dec 21, 2026" (en-US, medium, UTC) olarak biçimlendirir; null için "Never" yazar. "Last used" için kullanılır.

#### `send(path, body)`
JSON POST eder, JSON cevabı okur (bozuk gövde null olur), cevap ok değilse `Error(answer.error ?? "")` fırlatır, aksi halde cevabı (ya da `{}`) döndürür. Cevap `key` ve `secret` taşıyabilir. Create, toggle ve remove tarafından kullanılır.

#### `DeployKeys({ gameId })` (export edilen component)
State: `keys` (yüklenene kadar null), `problem`, `name`, `picked` (yeni anahtar için scope'lar, varsayılan read ve write), `secret` (yeni oluşturulan anahtar), `copied`, `pending`, `leaving` (silinmek üzere olan anahtar), `open` ("new", "delete" ya da null; hatayı geldiği dialog içinde göstermek için). `<dialog>` elemanlarına iki ref: `making` ve `deleting`.

- **`load`**: GET `/api/deploy-keys?gameId=`; başarısızlıkta "Couldn't load the keys. Try again."; aksi halde `keys`'i saklar. Bir effect tarafından `setTimeout(0)` ile bir kez çalıştırılır.
- **`fail(error)`**: hata mesajını `problems` üzerinden eşler, ya da "Couldn't do that. Try again." verir.
- **`create(event)`**: form gönderimi. Varsayılan davranışı engeller, pending'i ayarlar, `/api/deploy-keys/create` adresine `{ gameId, name, scopes: picked }` POST eder. Başarıda yeni anahtarı `keys` sonuna ekler ve `answer.secret`'ı saklar; böylece dialog "Copy the key now" görünümüne geçer. Hatada problemi gösterir.
- **`toggle(key, scope)`**: mevcut bir anahtarın tek bir scope'unu çevirir. Bu işlem hiç scope bırakmayacaksa sessizce döner (son scope için düğme zaten devre dışıdır). `/api/deploy-keys/scopes` adresine `{ gameId, keyId, scopes: next }` POST eder ve anahtarı cevaptaki `key` ile değiştirir. Secret'ın kendisi hiç değişmez, bu yüzden araçlar çalışmaya devam eder; yalnızca neler yapabilecekleri değişir.
- **`remove`**: `/api/deploy-keys/delete` adresine anahtar id'siyle POST eder, anahtarı listeden çıkarır, dialog'u kapatır. Onu kullanan araçlar hemen durur.
- **`make`**: adı boşaltır, read ve write'ı seçer, secret'ı ve hatayı temizler ve `showModal` ile "new" dialog'unu açar. "New key" ve "Make the first one" düğmeleri onu çağırır.
- **`copy`**: secret'ı panoya (`navigator.clipboard`) yazar ve "Copied" gösterir. Pano engellenmişse promise reject olur (burada catch yok, bu yüzden hiçbir şey gösterilmez).
- **render**: bir kart; içinde bir ipucu, anahtar başına bir satır içeren bir liste (ad, `prefix…`, `aria-pressed` düğmesi olan dört scope çipi, "Last used", Delete düğmesi) ve en az bir anahtar varsa başlığında "New key" düğmesi. Hiç anahtar yokken yerinde ortak [`Empty`](../frontend-components-small/part-1.md#ui) durur: "No keys yet", bir anahtarın ne işe yaradığı ve "Make the first one" düğmesi. Sayfa düzeyindeki hata yalnızca hiçbir dialog açık değilken görünür. "new" dialog'unun iki yüzü vardır: form (en fazla 60 karakterlik zorunlu ad, scope çipleri, Cancel ve Make key; Make key, pending iken ya da scope yokken devre dışıdır) ve `secret` oluştuktan sonra, tam secret'ı, `export ANSEKAI_DEPLOY_KEY=<first 18 chars>…` ve `npx ansekai push` içeren bir kod parçasını ve Copy key / Done düğmelerini gösteren kopyalama görünümü. Silme dialog'u "Delete <name>?" diye sorar, Cancel ve Delete key düğmeleri vardır. Her iki dialog kapanınca `open` tekrar null olur (`onClose`).
Çağıran: `page.tsx`.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| Deploy key adı uzunluğu | 60 karakter | input üzerinde `maxLength` ve `invalid_name` hatası |
| Oyun başına anahtar | 20 | `too_many_keys` metninden (kontrol sunucuda) |
| Yeni anahtarın varsayılan scope'ları | read, write | başlangıç `picked` değeri |
| Scope'lar | read, write, publish, delete | bir anahtarın neler yapabileceği |
| Kod parçasında secret önizlemesi | ilk 18 karakter | `secret.slice(0, 18)` |
| `pingRounds` (lib/ping) | 3 | bir ısınmadan sonra zamanlı ping'ler; en iyisi kazanır |
| `speedOf` sınırları | <80 ms fast, <180 ms ok, aksi halde slow | ping rengi |
| `multiplierOf` | 2 + 2'den sonraki her bölge için 0.1, en çok 3 | ek bölgeler için fiyat çarpanı |
| Bölge minimumu | 1 | son bölgenin işareti kaldırılamaz |
| `regions.max` | plandan | kaç bölge işaretlenebilir |

## Dikkat edilmesi gerekenler

- Çarpan formülü sunucudan kopyalanmıştır ("the server counts it the same way"). Birini değiştirirseniz diğerini de değiştirin.
- Bölge kayıtları `saving` içinde zincirlenmiştir; bunu paralel fetch'lerle değiştirmeyin, yoksa eski bir cevap kazanabilir.
- `saved.current` geri alma noktasıdır. Başarılı her kayıtta ve `load` içinde daima güncelleyin.
- Bir deploy key'in secret'ı, oluşturulduktan sonra yalnızca React state'inde bulunur. Dialog'u kapatmak onu kalıcı olarak kaybettirir; tekrar okumanın yolu yoktur.
- Bir anahtarın son scope'u kaldırılamaz (hem düğme hem `toggle` reddeder). Sunucu da doğrular (`invalid_scopes`).
- Bölgeler için `toggle` iyimserdir (optimistic): işaret, sunucu cevap vermeden önce hareket eder.
- `tabs` içindeki kimlikler birer adrestir. Mail sayfası ve e-posta düzenleyicisi `?tab=mail`'e bağlanır; adı değişen bir kimlik orada hata vermeden General'ı açar.
- Bir sekmede yazılanlar başka bir sekme açılınca kaybolur, kartı artık çizilmez.
- `page.tsx` olmayan bir oyun için `/dashboard` adresine yönlendirir; burada bir "not found" sayfası yoktur.
- Tarihler UTC'dir; yerel saatle gece yarısından hemen sonra kullanılan bir anahtar ertesi günü gösterebilir.
- Client kartları, route dosyaları bu klasörde olmayan `/api/...` URL'lerini çağırır (bunlar `next.config.ts` içindeki `/api/:path*` rewrite'ı ile backend'e iletilir).
- Solo "Every region" checkbox'ı, birden fazla bölgesi olan ücretli planlarda, zaten açık değilse gizlidir.

## Nasıl değiştirilir

1. **Deploy key'lere yeni bir scope eklemek**: id'sini `Scope` tipine ve bir girdiyi `deploy-keys.tsx` içindeki `scopes`'a ekleyin; listeler ve çipler kendiliğinden uyar. Sunucu da aynı adı kabul etmelidir (backend, bu parçanın dışında). Gerekirse `problems` metnini güncelleyin.
2. **Settings'e yeni bir kart eklemek**: bu klasörde bir component dosyası oluşturun (veri çekiyorsa client component), `page.tsx` içinde import edin ve `Settings` içinde ait olduğu sekmeye yerleştirin. Kendi sekmesi olacaksa `tabs` içine bir girdi, `nav`'ın altına bir satır gerekir. `../game.module.css` içinden `styles.card`, `styles.cardHead`, `styles.hint`, `styles.error` sınıflarını yeniden kullanın.
3. **Bölgeler için yeni bir hata metni eklemek**: backend hata kodunu `room-regions.tsx` içindeki `problems`'a ekleyin.
4. **Ping renklerini değiştirmek**: `src/lib/ping.ts` içindeki `speedOf`'u (panelle ortaktır) ve `dashboard.module.css` içindeki `data-speed` CSS'ini düzenleyin.
5. **Anahtar sınırı metnini değiştirmek**: `problems.too_many_keys`'i ve sunucudaki gerçek sınırı düzenleyin.
