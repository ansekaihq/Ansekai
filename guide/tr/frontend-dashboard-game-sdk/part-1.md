# frontend-dashboard-game-sdk — bölüm 1: bir oyunun SDK sekmesi

## Bu bölüm nedir

Ansekai bir oyun backend'idir (arka uç): oyunlar için hesaplar, veri, odalar, eklentiler (plugin) ve dosyalar sunar. Dashboard (yönetim paneli), geliştiricinin bir oyunu yönettiği Next.js web sitesidir. Bu bölüm, tek bir oyunun **SDK sekmesini** anlatır; rotası `/dashboard/games/[gameId]/sdk` yoludur. Oyun menüsünden (`game-menu.tsx`, "SDK" etiketli giriş) bağlanır.

Sekme iki iş yapar. Birincisi, oyun anahtarını ve her istemci kütüphanesi (Web, Native C/C++, Unity, Godot) için kopyalanmaya hazır kod parçalarını (snippet) gösterir; ayrıca ham HTTP ya da "oturum açma" parçasını da içerir ve hepsinde oyunun gerçek anahtarı doldurulmuştur. İkincisi, geliştiricinin her SDK'yı oyun için açıp kapatmasını sağlar. Kapalı bir SDK, sunucu tarafından `sdk_off` hatasıyla reddedilir.

İki dosya vardır: `page.tsx` bir sunucu bileşenidir (server component; sunucuda çalışır, oyunu okur, metni üretir). `sdk-picker.tsx` bir istemci bileşenidir (client component; tarayıcıda çalışır, anahtarların durumunu tutar ve kaydeder).

Burada kullanılan terimler: **modül** (module) = bir oyunun kendi ayarları olan bir özellik alanı (ör. auth). **Oyun anahtarı** (`game.apiKey`) = bir istemcinin hangi oyuna ait olduğunu söylemek için gönderdiği, yarı gizli metin. **Link / oturum** (session) = bir modül düz HTTPS yerine TCP, UDP veya WebTransport üzerinde çalışırken kullanılan mühürlü bağlantı. **Quantum** burada anahtar değişiminin düz TLS olmadığı anlamına gelir (kuantum sonrası, ML-KEM).

## Baştan sona nasıl çalışır

```
browser opens /dashboard/games/<id>/sdk
  -> SdkPage (sync, wraps in Suspense)
     -> Sdk (async server component)
        -> await params, getGame(gameId)  (lib/auth.ts)
        -> no game? redirect("/dashboard")
        -> read game.modules.auth.{mode,keyExchange}
        -> build snippet strings with game.apiKey
        -> render cards; <SdkPicker gameId sdks> inside
browser: user clicks a switch
  -> SdkPicker.toggle(id)
     -> update local state at once (optimistic)
     -> POST /api/game/sdks {gameId, sdks:[...]}
        ok  -> router.refresh() (server re-renders page, Unity/Godot hints update)
        bad -> roll back state, show "Couldn't save that."
```

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/sdk/page.tsx` — anahtarı ve kod parçalarını gösteren sunucu sayfası

`@/lib/auth` içinden `getGame`'i, ortak stil dosyası `../game.module.css`'i (bu bölümün kendi CSS dosyası yoktur; kullanılan sınıflar `title`, `subtitle`, `card`, `hint`, `key`, `snippet`) ve `SdkPicker`'ı içe aktarır (import).

#### `metadata`
Next.js sayfa üst verisi (metadata). Tarayıcı sekmesi başlığını "SDK · Ansekai" yapar.

#### `Sdk({ params })` (async, özel)
`params` alır; bu, `{ gameId }` değerinin bir Promise'idir (bu Next.js sürümü params'ı promise olarak verir, bu yüzden `await` ile beklenir). `getGame(gameId)` çağrılır. Hiçbir şey dönmezse (oyun yok ya da kullanıcıya ait değil) `redirect("/dashboard")` çağrılır. Yan etkiler: `getGame` içinde bir veri çekme işlemi; gerisi saf metin üretimidir. Yalnızca `SdkPage` tarafından çağrılır.

Türettiği değerler:
- `game.modules.auth` içinden `mode`, `keyExchange`.
- `quantum = keyExchange !== "tls"`: anahtar değişimi kuantum sonrası olanıysa true.
- `overTls = mode === "http" || mode === "websocket"`: auth modülünün bağlantısı zaten TLS ile taşınıyorsa true; bu durumda düz bir HTTP çağrısı yeterlidir.

Kod parçası metinleri (template literal; `${game.apiKey}` gerçek anahtardır, bu yüzden sayfa sırları yalnızca giriş yapmış sahibe gösterir):
- `login`: `https://ansekai.dev/api/players/login` adresine `Content-Type` ve `X-Ansekai-Key` başlıklarıyla ve örnek bir e-posta/parola gövdesiyle yapılan `curl` POST isteği. `overTls` olduğunda gösterilir.
- `web`: Web SDK (`@ansekai/web`). `createClient({url, gameKey})`, ardından `game.authMethods.guest` açıksa `auth.guest()`, değilse `auth.login(...)`. Sonra `data.set/get`, `realtime.subscribe("config/version", ...)`, `plugins.call("buySword")`, `storage.upload(file, {name, access:"public"})`.
- `native`: `ansekai_options_init`, `ansekai_create`, `ansekai_guest` veya `ansekai_login`, `ansekai_call("data.set", json)`, `ansekai_upload_file` kullanan C kodu; `ansekai_poll` çağıran bir döngü (callback'ler oyunun kendi thread'inde çalışır) ve `ansekai_destroy`. `options.storage_path` oturumu çalıştırmalar arasında korur. Şablonda ters eğik çizgiler ikiye katlanmıştır, böylece çıktıda `\n` ve `\"` görünür.
- `unity`: `AnsekaiBehaviour` kullanan C# `MonoBehaviour`, `client.auth.guest_async()` veya `login_async(...)`, `data.set_async`, `rooms.match_async("duel")`. Metot adları bilerek snake_case'dir (proje stili).
- `godot`: bir `AnsekaiClient` düğümü (node) kullanan GDScript, `guest()` veya `login(...)` ardından `.done`, `request("data.set", ...)`, `find_match("duel")`. Girintiler tab ile yapılmıştır.
- `link`: `https://ansekai.dev:4443/api/link/session` adresine (TCP/UDP/WebTransport modülleri için oturum açma çağrısı) yapılan `curl` POST isteği. `quantum` ise gövde `{"publicKey":"<ML-KEM public key as hex>"}`, değilse `{}` olur. 4443 portu koda sabit yazılmıştır.

Çizilen kartlar, sırasıyla:
1. **Game key** (oyun anahtarı): `game.apiKey`, bir `<code>` içinde.
2. `game.id` ve `game.sdks` ile `SdkPicker`.
3. **Web SDK**: `npm install @ansekai/web` ile kurulum ya da jsDelivr, unpkg veya esm.sh üzerinden. Her istemcinin HTTP ile başladığını ve modülün bağlantısına kendiliğinden geçtiğini söyler.
4. **Native SDK**: repo `github.com/ansekaihq/Ansekai-Native`, CMake, Windows/macOS/Linux/Android/iOS, tüm bağlantı türleri, kuantum sonrası TLS.
5. **Unity**: `game.sdks` içinde `"unity"` veya `"unity-webgl"` varsa kurulum metnini (Package Manager, git URL'si `github.com/ansekaihq/Ansekai-Unity.git#upm/v1.4.0`, Unity 2021.3+) ve eksik olan her biri için bir uyarıyı ("Unity is off ... refused outside WebGL", "Unity WebGL is off ...") gösterir. İkisi de kapalıysa ikisinin de kapalı olduğunu söyler. `v1.4.0` sürümü metne sabit yazılmıştır ve yeni bir Unity sürümünde elle güncellenmelidir.
6. **Godot**: `game.sdks` içinde `"godot"` varsa kurulum metnini (Godot 4.5+, AssetLib veya `github.com/ansekaihq/Ansekai-Godot` içinden `addons/ansekai`) gösterir; yoksa Godot'un kapalı olduğunu söyler.
7. Son kart: `overTls` ise başlık "Any other game" ve `login` curl'ü; değilse başlık "Open a session" ve `link` curl'ü. İpucu metni, sıradaki desteğin Unreal olduğunu söyler; TLS olmayan modlarda portu `mode.toUpperCase()` ile belirtir ve `quantum` ise şifreli metnin (ciphertext) özel anahtarla nasıl açılacağını ve HKDF-SHA256 ile nasıl birleştirileceğini anlatır.

Uç durumlar: hiç `sdks` girişi olmayan bir oyunda hepsi kapalı görünür; Web ve Native kartları, bu SDK'lar kapalı olsa bile her zaman gösterilir.

#### `SdkPage({ params })` (varsayılan dışa aktarım, default export)
Gerçek sayfa bileşenidir. Async değildir. `<Sdk>`'ı `<Suspense fallback={null}>` içine sarar (böylece veri hazır olana kadar hiçbir şey çizilmez). `params`, üretilmiş `PageProps<"/dashboard/games/[gameId]/sdk">` tipiyle tiplenmiştir.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/sdk/sdk-picker.tsx` — açma/kapama anahtarlarını içeren istemci bileşeni

`"use client"` ile işaretlidir. `useRouter` ve `useState`'i ve ortak `../game.module.css` dosyasını kullanır (sınıflar `card`, `hint`, `sdkList`, `row`, `toggle`, `sdkSoon`, `accessTag`, `error`).

#### `engines` (sabit)
Henüz hazır olmayan motorların listesi: tek giriş, `unreal`, etiket "Unreal", metin "C++ and Blueprints.", durum "Coming soon". Anahtar yerine bir etiketle bir satır olarak gösterilir.

#### `kinds` (sabit)
Açılıp kapatılabilen SDK'lar. Her birinin `id`, `label`, `on` metni ve `off` metni vardır (etiketin altında küçük yazı olarak gösterilir):
- `web` "Web SDK": açık = Web SDK oradan başladığı için HTTP her modülde açık kalır; "Only this connection" olarak ayarlanmış bir modül de HTTP'yi yine kabul eder. Kapalı = böyle bir modül HTTP'yi de reddeder.
- `native` "Native SDK": açık = beş platformda C/C++ oyunları; her modülün bağlantısını ilk yanıttan itibaren izler. Kapalı = hiçbir modül ayarını değiştirmez.
- `godot` "Godot": Godot 4.5+ için eklenti (GDScript ve C#). Kapalı = her çağrı `sdk_off` ile reddedilir. Metin, eklentinin adını her çağrıda kendisinin belirttiğini açıklar; yani bu engel güvenlik için değil, yanlışlıkları önlemek içindir: istemciyi gerçekten içeri alan şey oyun anahtarıdır.
- `unity` "Unity": Unity 2021.3+ için paket. Kapalıyken Godot ile aynı kural geçerlidir.
- `unity-webgl` "Unity WebGL": Unity'nin tarayıcı derlemeleri; HTTP ile başlarlar, bu yüzden HTTP her modülde açık kalır. Kapalı = WebGL çağrıları `sdk_off` ile reddedilir, diğer Unity platformları devam eder.

Kimlikler (id), `game.sdks` içinde saklanan ve `page.tsx` tarafından denetlenen metinlerdir (`"unity"`, `"unity-webgl"`, `"godot"`). Sunucu tarafı zorlaması backend'dedir (bu bölümde değil).

#### `SdkPicker({ gameId, sdks })` (dışa aktarılan)
Prop'lar: oyun kimliği ve etkin SDK kimliklerinin listesi. State: `chosen` (`sdks` ile başlar) ve `failed` (bool). "SDKs" başlıklı bir kart çizer; `kinds` içindeki her giriş için bir satır (etiket, açık/kapalı metni, `aria-checked` ve `aria-label` içeren `role="switch"` bir düğme), ardından `engines` içindeki her giriş için bir satır, ardından `failed` ise "Couldn't save that. Try again." hata satırını.

Not: `chosen` prop'lardan yalnızca bir kez ilklendirilir; `router.refresh()` sonrası prop değişir ama state korunur (zaten eşleşmektedir).

#### `toggle(id)` (async, iç fonksiyon)
Anahtarın `onClick`'i tarafından (`void` ile) çağrılır. Adımlar: `before = chosen` hatırlanır; `next` hesaplanır (`id` varsa çıkarılır, yoksa eklenir); state hemen `next` yapılır ve `failed` temizlenir; `fetch("/api/game/sdks", POST, JSON {gameId, sdks: next})` yapılır. Yanıt ok değilse `Saving failed with <status>` hatası fırlatır. Başarılıysa sunucu sayfasının yeniden çizilmesi için `router.refresh()` çağırır. Herhangi bir hatada state `before` değerine döner ve `failed` true olur. Tek bir değişiklik değil, listenin tamamını gönderir. Art arda iki hızlı tıklama yarışabilir (her biri gördüğü state'ten hesaplar; sunucuda sonraki istek kazanır ve bir hata, kendi `before` değerine geri alır). API rotasının kendisi başka bir modüldedir (belirsiz: kontrolleri burada okunmamıştır).

Çağıranlar: `page.tsx`, `SdkPicker`'ı bir kez çizer.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| route | `/dashboard/games/[gameId]/sdk` | sekme |
| save endpoint | `POST /api/game/sdks` body `{gameId, sdks}` | etkin SDK kimliklerini saklar |
| SDK ids | `web`, `native`, `godot`, `unity`, `unity-webgl` | `game.sdks` içindeki değerler |
| `engines` | `unreal` (coming soon) | açılıp kapatılamaz |
| redirect target | `/dashboard` | oyun bulunamadığında |
| session URL | `https://ansekai.dev:4443/api/link/session` | `link` kod parçasında |
| login URL | `https://ansekai.dev/api/players/login` | `login` kod parçasında |
| header | `X-Ansekai-Key` | oyun anahtarını taşır |
| Unity package ref | `upm/v1.4.0` | ipucu metnine sabit yazılmıştır |
| `quantum` | `keyExchange !== "tls"` | link gövdesini seçer |
| `overTls` | mode `http` veya `websocket` | login ile link kod parçası arasında seçim yapar |
| error code | `sdk_off` | reddedilen bir SDK'nın aldığı hata |

## Dikkat edilmesi gerekenler

- Anahtar sayfanın HTML'inde basılıdır. Yalnızca giriş yapmış sahip içindir; bu kodu asla herkese açık bir sayfaya taşımayın.
- Alan adları ve portlar (`ansekai.dev`, `4443`) koda sabit yazılmıştır, ayarlardan okunmaz. Kendi sunucusunda kurulu (self-hosted) bir kurulum yanlış URL'ler gösterir.
- Unity sürümü `v1.4.0` metne elle yazılmıştır; zamanla eskiyecektir.
- `kinds` içindeki, `page.tsx` denetimlerindeki ve backend'deki SDK kimlikleri birebir aynı olmalıdır; bir yazım hatası sessizce "kapalı" gösterir.
- Web ve Native kartları `game.sdks`'i denetlemez; yalnızca Unity ve Godot kartları denetler.
- Kod parçaları düz metindir: bunları düzenlemek kaçış karakterlerini (escaping) korumak demektir (curl'de satır sonları için `\\`, C kodunda `\\n` ve `\\"`, canlı değerler için `${...}`).
- `toggle` iyimserdir (optimistic); hata olduğunda kullanıcı yalnızca genel hata metnini görür.
- Bu Next.js sürümünde params bir Promise'dir (bkz. `frontend/AGENTS.md`): her zaman `await params` kullanın.

## Nasıl değiştirilir

1. **Yeni bir SDK anahtarı eklemek (ör. hazır olduğunda "Unreal"):** `sdk-picker.tsx` içinde girişi `engines`'ten `kinds`'a taşıyın; `id`, `label`, `on`, `off` verin. Kimliğini backend'in izin verilenler listesine ekleyin (başka modül). `page.tsx` içinde bir kod parçası sabiti ve bir `<section className={styles.card}>` ekleyin, ipucunu Godot'ta olduğu gibi `game.sdks.includes("<id>")` koşuluna bağlayın.
2. **Bir kod parçasını değiştirmek:** `page.tsx` içindeki `Sdk`'ta ilgili şablon metnini (`web`, `native`, `unity`, `godot`, `login`, `link`) düzenleyin; `${game.apiKey}` ve guest/login üçlü ifadesini (ternary) koruyun.
3. **Unity paket sürümünü yükseltmek:** `page.tsx` içindeki Unity ipucunda yer alan `upm/v1.4.0` metnini düzenleyin.
4. **Açık/kapalı açıklamalarını değiştirmek:** `sdk-picker.tsx` içindeki `kinds` içinde `on`/`off` metinlerini düzenleyin.
5. **Son karta yeni bir bağlantı modu eklemek:** `Sdk` içinde `overTls`/`quantum` değerlerini ve ipucu metnini ayarlayın; bir kod parçası ekleyin ve son `<pre>` içinde onu seçin.
