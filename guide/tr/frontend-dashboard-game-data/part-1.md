# frontend-dashboard-game-data — bölüm 1: Player Data sayfası (tarayıcı, ayarlar, route)

## Bu bölüm nedir

Ansekai bir oyun backend'idir. Oyun sahibi, bir oyunu yönetmek için web paneli kullanır ("dashboard", Next.js ve React ile yazılmıştır). Bu klasör, panelin **Player Data** (Oyuncu Verisi) sayfasıdır; adresi `/dashboard/games/<gameId>/data`. "Data", oyunun modüllerinden biridir (modül, oyunun bir özellik anahtarıdır: auth, data, realtime, plugins, storage, cache, content). Player Data, her oyuncu için küçük JSON değerlerini **key** (anahtar) adı verilen metin isimleriyle saklar (örneğin `gold` anahtarı ve `250` değeri).

Sayfanın iki işi vardır. Birincisi **tarayıcı** (browser): solda oyunun oyuncularının listesi, sağda seçilen oyuncunun kayıtlı anahtarları bulunur. Anahtarları süzebilir, birini açabilir, düzenleyebilir, silebilir veya yeni bir anahtar ekleyebilirsiniz. İkincisi **ayarlar**: başlığın yanındaki bir düğme modül ayarlarını açar; burada "Keys" adlı ek bir sekmede her anahtarı kimin okuyup yazabileceği (private, public, server) belirlenir.

Klasörde üç dosya vardır: `page.tsx` (oyunu yükleyen sunucu tarafı route), `data-browser.tsx` (oyuncu listesi ve anahtar tablosu) ve `data-settings.tsx` (ek "Keys" sekmesi olan ayarlar düğmesi). Düzenleme penceresi (`ValueEditor`), erişim kuralları editörü (`AccessRules`) ve ayarlar çekmecesi (`ModuleSettings`) bir üst klasörde durur ve yalnızca burada kullanılır.

## Baştan sona nasıl çalışır

```
browser opens /dashboard/games/<id>/data
  page.tsx  DataPage  -> Suspense -> Data (server component)
        getGame(gameId)  -> no game? redirect /dashboard
        renders title + DataSettings (client) + DataBrowser (client)

DataBrowser (client, in the browser)
  typed text --250 ms pause--> search, page=1
  GET /api/game/players?id&search&page   -> list of players (left side)
  first player (or the clicked one) -> playerId
  GET /api/game/data?id&playerId         -> that player's keys (right side)
  click a key / "+ Add key" -> ValueEditor dialog
        POST /api/game/data/<set|delete> (done inside ValueEditor)
        onChanged -> version+1 -> keys are fetched again
```

Adım adım:

1. Next.js `DataPage`'i render eder. `Data`'yı `Suspense` içine sarar (Suspense, asenkron bir parça yüklenirken yedek bir görünüm gösteren React aracıdır; burada yedek görünüm boştur).
2. `Data`, `gameId`'yi almak için route parametrelerini bekler, sonra sunucuda `getGame(gameId)` çağırır. Oyun yoksa (ya da kullanıcı onu göremiyorsa) kullanıcı `/dashboard`'a yönlendirilir.
3. Başlığı, `DataSettings`'i (oyunun `modules.data` yapılandırması ve oyunun `web` SDK'sına sahip olup olmadığı bilgisiyle) ve `DataBrowser`'ı çizer.
4. `DataBrowser` tarayıcıda çalışır. Bir sayfa oyuncu çeker, gösterir, ilkini otomatik seçer ve o oyuncunun anahtarlarını çeker.
5. Düzenlemeyi `ValueEditor` yapar. Kaydettikten ya da sildikten sonra `onChanged`'i çağırır; `DataBrowser` da anahtarlar effect'inin yeniden çalışmasını sağlayan bir sayacı artırır.

## Dosyalar

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/data/data-browser.tsx` — oyuncu listesi ve anahtar tablosu

Bir client component'tir (en üstte `"use client"`: tarayıcıda çalışır, state ve effect kullanır). `Arrow` (sayfalayıcı için bir ikon), `DataAccess` tipi, `@/lib/format` içinden `playerName`, `timeAgo`, `toneOf`, `typeOf` yardımcıları, ortak CSS modülü `../game.module.css` ve `ValueEditor` ile onun `Editing` tipini import eder.

#### `type Player`
`{ id, email, createdAt, lastSignInAt }`. Sunucudan gelen bir oyuncu satırı. Bir yorum, `email` alanının geldiğinde zaten bir misafir adı taşıdığını söyler: misafirlerin e-postası yoktur, bu yüzden kod onu değiştirir (bkz. `DataBrowser`). `lastSignInAt` `null` olabilir (hiç giriş yapmamış).

#### `type Page`
`{ players: Player[]; total: number; perPage: number }`. Oyuncu listesinin bir sayfası, toplam sayı ve sayfa boyutu; son sayfayı hesaplamak için kullanılır.

#### `export type Entry`
Bir oyuncunun kayıtlı bir anahtarı: `key` (ad), `value` (herhangi bir JSON, yani `unknown`), `version` (sunucunun, başkasının değeri değiştirdiğini anlamak için kullandığı sayı), `updatedAt` (tarih metni) ve `access` (`DataAccess`: `"private"`, `"public"` veya `"server"`). Dışa aktarılmıştır (export). Grep ile bakıldığında şu anda onu import eden başka dosya yok; yalnızca bu dosyanın içinde kullanılıyor.

#### `const searchDelayMs = 250`
Oyuncu aramasının, son tuş vuruşundan sonra istek göndermeden önce ne kadar bekleyeceği.

#### `const accessStyle`
`DataAccess` değerinden CSS sınıfına bir eşleme: `private` için `accessTag`, `public` için buna ek olarak `accessPublic`, `server` için `accessServer`. Her anahtar satırındaki küçük erişim etiketini renklendirir. Tip `Record<DataAccess, string>` olduğu için `@/lib/auth` içine yeni bir erişim değeri eklenirse TypeScript burada bir stil ister.

#### `function Search({ label, value, onChange })`
Özel küçük bir component: büyüteç SVG'si ve `type="search"` input'u olan yuvarlak köşeli bir kutu. `label` hem `aria-label` (ekran okuyucular için) hem de placeholder'dır. Kontrollüdür (controlled): değer üst component'ten gelir ve her değişiklik `onChange(newText)` çağırır. İki yerde kullanılır: "Search by email" (oyuncular) ve "Filter keys". Yan etkisi yoktur.

#### `export function DataBrowser({ gameId })`
Ana component. Tek çağıran: `page.tsx`. State'leri şunlardır:

- `typed`: oyuncu arama kutusunda o an yazılı olan.
- `search`: aynı metnin kırpılmış (trim) hali, ama yalnızca 250 ms'lik beklemeden sonra. Sunucuya gönderilen budur.
- `pageNumber`: oyuncuların geçerli sayfası (1'den başlar).
- `page`: yüklenen son `Page`, ilk cevaptan önce `null`.
- `chosen`: kullanıcının tıkladığı oyuncu, ya da `null`.
- `loaded`: `{ playerId, entries }`, bir oyuncunun anahtarları ve kime ait oldukları.
- `filter`: anahtar süzme kutusunun metni.
- `failed`: son istek başarısız olduysa true.
- `editing`: düzenleme penceresinin gösterdiği şey, ya da `null` (kapalı).
- `version`: bir sayaç. Değişmesi anahtarları yeniden çeker.

Türetilmiş değerler (her render'da hesaplanır, saklanmaz):

- `player = chosen ?? page?.players[0] ?? null`. Kimse tıklanmadıysa sayfadaki ilk oyuncu kendiliğinden açılır (yorum der ki: "boş bir yarım ekran hiçbir şey söylemez").
- `playerId = player?.id`.
- `entries`: yüklenen anahtarlar yalnızca geçerli `playerId`'ye aitse onlar, değilse `null`. Bu, B oyuncusu hâlâ yüklenirken A oyuncusunun anahtarlarının gösterilmesini önler.
- `shown`: `entries`'in, büyük/küçük harfe duyarsız "anahtar süzgeci içeriyor mu" testiyle süzülmüş hali (süzgeç kırpılır ve küçük harfe çevrilir).
- `lastPage`: `max(ceil(total / perPage), 1)`.

Effect'ler (render'dan sonra çalışan kod):

1. **Debounce effect** (`typed`'a bağlı): 250 ms'lik bir zamanlayıcı kurar; çalınca `search`'ü kırpılmış metne, `pageNumber`'ı 1'e ayarlar. Temizleme (cleanup) zamanlayıcıyı iptal eder, böylece her yeni tuş vuruşu beklemeyi baştan başlatır. Örnek: "bob" hızlıca yazılırsa üç değil, bir istek gider.
2. **Players effect** (`gameId`, `search`, `pageNumber`'a bağlı): bir `AbortController` oluşturur ve `GET /api/game/players?id=<gameId>&search=<search>&page=<n>` çağırır. OK olmayan bir durumda hata fırlatır. Başarıda cevabı `Page` olarak ayrıştırır, her oyuncunun `email`'ini `playerName(player)` ile yeniden yazar (e-posta, yoksa `Guest <id'nin ilk 8 karakteri>`), `page`'e kaydeder ve `failed`'i temizler. Hatada `failed`'i ayarlar; `AbortError` hariç (bu yalnızca daha yeni bir isteğin bunun yerini aldığı anlamına gelir). Cleanup isteği iptal eder, böylece eski ve yavaş bir cevap yeni bir cevabın üzerine yazamaz.
3. **Keys effect** (`gameId`, `playerId`, `version`'a bağlı): oyuncu yoksa hiçbir şey yapmaz. Varsa `GET /api/game/data?id=<gameId>&playerId=<playerId>` çağırır, `{ entries: Entry[] }` bekler ve `{ playerId, entries }`'i `loaded`'e kaydeder. İptal ve hata kuralları yukarıdakiyle aynıdır. `version` bir bağımlılık olduğu için artırılması anahtarları yeniden yükler.

Oyunun hiç oyuncusu yokken (ilk sayfa boş ve arama yapılmıyor) bunların yerinde tek bir [`Empty`](../frontend-components-small/part-1.md#ui) kartı durur: "No players yet", oraya ne geleceği ve oyunun SDK sayfasına (`/dashboard/games/<gameId>/sdk`) giden "Connect your game" bağlantısı. Aksi halde düzen iki yarıdan oluşur.

*Sol taraf* (`aside.dataPlayers`, etiket "Players"): arama kutusu; sayfada hiç oyuncu yoksa "No player matches this search." ipucu; her oyuncu için bir düğmeden oluşan liste; her birinde renkli yuvarlak bir avatar (renk `toneOf(email)`'den, adın ilk harfi) ve `timeAgo(lastSignInAt)`'ten "Seen <time ago>" ( null ise "never" gösterir, küçük harfle). `aria-pressed` seçili oyuncuyu işaretler. Tıklamak `chosen`'ı ayarlar ve anahtar süzgecini temizler. Bir sayfalayıcı yalnızca `lastPage > 1` iken görünür: "n of m" ile Previous ve Next düğmeleri (uçlarda devre dışıdır, `Arrow` ikonunu kullanır).

*Sağ taraf* (`section.dataMain`, etiket "Saved data"):
- Oyuncu yokken: boş kalır.
- Oyuncu varken: avatar, ad ve "`<count> of 100 keys`" (ya da "Loading") ile "Joined <time ago>" içeren bir başlık. 100 sayısı bu metinde sabit yazılmıştır; `backend/include/ansekai/data/data.hpp` içindeki `kMaxKeysPerPlayer = 100` ile eşleşir ve `backend/src/data/data.cpp` bir anahtar eklenirken bunu denetler.
- Bir araç satırı: anahtar süzme kutusu ve `editing`'i `{ start: "" }` yapan (boş adlı yeni bir anahtar) "+ Add key" düğmesi.
- Mesajlar: oyuncunun hiç anahtarı yoksa "Nothing saved yet" yazan bir `Empty` kutusu; anahtarlar var ama süzgeç hepsini gizliyorsa "No key matches this filter."
- Bir tablo (yalnızca `shown` boş değilse): Key, Type, Value, Access, Updated başlık sütunları; her satır bir düğmedir. Bir satıra tıklamak `editing`'i `{ name, value, version }` yapar (mevcut bir anahtar). Satır, anahtar adını, `typeOf(value)`'dan tip etiketini (`text`, `number`, `boolean`, `object`, `list`, `null`...), değeri `JSON.stringify(value)` olarak, erişim etiketini ve güncelleme zamanını gösterir.
- `failed` ise: "Couldn't load that. Try again."
- Bir oyuncu ve `editing` ayarlıysa: `ValueEditor`'ı `endpoint="/api/game/data"`, `target={{ gameId, playerId }}`, `field="key"`, `placeholder="gold"`, `editing`'i null yapan `onClose` ve `setVersion(version + 1)` yapan `onChanged` ile render eder.

Sınır durumları: `failed`, oyuncu isteği ile anahtar isteği arasında paylaşılır ve ikisinden birinin başarısı onu temizler. Seçilen oyuncu, bir aramadan sonra artık sayfada değilse `chosen` yine de geçerlidir ve anahtarları gösterilmeye devam eder (sol liste yalnızca kimseyi vurgulamaz). `chosen`, oyun değiştiğinde hiç sıfırlanmaz (belirsiz: sayfanın oyun başına yeniden mount edilip edilmediği; route `gameId`'ye göre olduğundan normalde edilir).

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/data/data-settings.tsx` — ek "Keys" sekmeli ayarlar düğmesi

Bir client component. `DataSettings` tipini (import sırasında `Settings` olarak yeniden adlandırılır), `ModuleConfig`'i, `@/lib/modules` içinden `dataAccess` seçenek listesini ve kardeş component'ler `AccessRules` ile `ModuleSettings`'i import eder.

#### `type DataSettingsProps`
`gameId: string`, `webSdk: boolean` (oyunun web SDK'sını kullanıp kullanmadığı; genel ayarlara aynen geçirilir), `config: ModuleConfig & { settings: Settings }` (modülün yapılandırması; `settings` içinde `defaultAccess?` ve `keys?` vardır).

#### `export function DataSettings({ gameId, config, webSdk })`
Tek çağıran: `page.tsx`. `"data"` modülü için `ModuleSettings` döndürür. `ModuleSettings`, her modülün ortak kullandığı ayar sekmelerini sağlar. Bu component, yalnızca Player Data'ya özgü sekmeyi `extra` prop'u üzerinden ekler: etiketi "Keys"; `panel` fonksiyonu `onSaved` alır (`ModuleSettings`'e bir şeyin değiştiğini bildiren callback) ve şunlarla bir `AccessRules` editörü döndürür:

- `endpoint="/api/game/data/rules"` ve `field="keys"` (kurallar için istek gövdesindeki ad);
- `options={dataAccess}`: üç seçenek, `private` ("Only the player reads and writes it."), `public` ("Every player reads it, only its player writes."), `server` ("The player only reads it. For gold, ranks and anything players could cheat.");
- `fallback`: `config.settings.defaultAccess ?? "private"`, kuralı olmayan bir anahtarın erişimi;
- `rules`: `config.settings.keys ?? {}`, mevcut anahtar başına kurallar;
- `newRule="server"`: yeni eklenen bir kural `server` olarak başlar;
- `placeholder="gold"`, ipucu metni (istemciler bir anahtara bu kurallarla erişir; kuralı olmayan bir anahtar varsayılanı izler; panel ve sunucu tarafı kod her şeye erişir), `title="Rules for single keys"`, `save="Save keys"` ve `onSaved`.

`AccessRules`'ın kendisinin 200 kurallık bir üst sınırı vardır (orada `maxRules`). Keys kuralları yalnızca oyun istemcileri içindir; panel (bu tarayıcı sayfası) ve sunucu kodu (plugin'ler) bunları yok sayar.

### `Ansekai/frontend/src/app/dashboard/games/[gameId]/data/page.tsx` — route

Bir sunucu component dosyası (`"use client"` yok).

#### `export const metadata`
Next.js sayfa metadatası: sekme başlığı "Player Data · Ansekai".

#### `async function Data({ params })` (özel)
`params` bir Promise'tir (Next.js 15+ tarzı). `gameId` için onu bekler (await), `getGame(gameId)` çağırır (sunucu tarafında, `@/lib/auth`'dan) ve oyun yoksa `redirect("/dashboard")` yapar. Aksi halde başlık satırını (`h1` "Player Data" ve `game.id`, `game.modules.data`, `game.sdks.includes("web")` ile `DataSettings`), "What <game name> saves for each player." alt başlığını ve `game.id` ile `DataBrowser`'ı render eder.

#### `export default function DataPage({ params })`
Next.js'in sunduğu sayfa. Üretilmiş `PageProps<"/dashboard/games/[gameId]/data">` ile tiplenmiştir. `Data`'yı `<Suspense fallback={null}>` içine sarar. Onu doğrudan kimse çağırmaz; Next.js çağırır.

## Ayarlar, sabitler ve sınırlar

| Ad | Değer | Anlamı |
|---|---|---|
| `searchDelayMs` | 250 | Yazdıktan sonra oyuncu aramasının gönderilmesinden önceki bekleme |
| "100 keys" metni | 100 (JSX içinde metin) | Oyuncu başına anahtar sınırı olarak gösterilir; burada yalnızca bir etiket |
| `defaultAccess` fallback | `"private"` | Oyunda varsayılan ayarlı değilse kullanılan erişim |
| `newRule` | `"server"` | Yeni eklenen anahtar kuralına verilen erişim |
| `endpoint` (editör) | `/api/game/data` | `ValueEditor`'ın `/set` ve `/delete` post'ları için taban |
| `kPlayersPerPage` (backend) | 25 | Oyuncu listesinin sayfa boyutu, `perPage` olarak geri gönderilir |
| `endpoint` (kurallar) | `/api/game/data/rules` | `AccessRules`'ın kaydettiği yer (`backend/src/data/routes.cpp` içinde `change_rules`) |
| liste istekleri | `/api/game/players`, `/api/game/data` | Tarayıcının kullandığı GET endpoint'leri (handler'lar: `backend/src/games/routes.cpp` içinde `player_list`, `kPlayersPerPage` ile sayfa başına 25 oyuncu; `backend/src/data/routes.cpp` içinde `panel_list`) |
| `maxRules` (`access-rules.tsx` içinde) | 200 | En fazla anahtar kuralı |

## Dikkat edilmesi gerekenler

- Her fetch bir `AbortController` kullanır ve cleanup onu iptal eder. Bunu koruyun, yoksa yavaş ve eski bir cevap yeni bir cevabın yerine geçebilir. `AbortError`, `failed`'i ayarlamamalıdır.
- `entries` yalnızca `loaded.playerId` geçerli `playerId`'ye eşitse güvenilir kabul edilir. Bunu düz bir state'e indirgemeyin, yoksa başka bir oyuncunun anahtarları anlık olarak görünür.
- `player.email`, yüklemede misafir adıyla üzerine yazılır. Aşağıdaki her şey (avatar harfi, renk, başlık) buna dayanır. Gerçek e-postayı nesneden okumayın.
- Editör bir şeyi değiştirdikten sonra `setVersion` çağırmak gerekir (`onChanged` içinde yapılır), çünkü anahtarları yeniden çeken başka hiçbir şey yoktur.
- `ValueEditor`, sunucunun eski bir yazmayı reddedebilmesi için ("conflict") kaydın `version`'ını geri gönderir. Mevcut anahtarlar için `editing` nesnesinden `version`'ı çıkarmayın. Yeni bir anahtarda yalnızca `start` vardır, version yoktur.
- `accessStyle` tam bir `Record<DataAccess, string>`'dir: yeni bir erişim türü, siz onu ekleyene kadar derlemeyi bozar.
- Başlıktaki "of 100" sabit bir metindir; hiçbir ayarı okumaz. Gerçek sınır değişirse elle düzenleyin.
- `getGame` hiçbir şey döndürürse yönlendirme yapılır; sayfa hiçbir zaman "bulunamadı" göstermez.

## Nasıl değiştirilir

1. **Anahtar tablosuna sütun eklemek.** `data-browser.tsx` içinde `keyHead` bloğuna bir `<span>`, `keyRow` düğmesine de karşılık gelen öğeyi ekleyin. Ardından başlık ve satırların hizalanması için `../game.module.css` içindeki grid sütunlarını (`keyHead`, `keyRow` sınıfları) ayarlayın. Yeni veri `Entry` içinde yoksa tipe ekleyin ve `/api/game/data` cevabının onu gönderdiğinden emin olun.
2. **Yeni bir erişim seviyesi eklemek (örneğin "owner").** `@/lib/auth` içindeki `DataAccess`'e ekleyin, `@/lib/modules` içindeki `dataAccess`'e bir seçenek ekleyin, `accessStyle`'a bir sınıf ve bir kayıt ekleyin ve CSS sınıfını `../game.module.css` içine ekleyin. Sunucunun da bunu kabul etmesi gerekir (bu parçanın dışında).
3. **Arama gecikmesini veya sayfa davranışını değiştirmek.** `searchDelayMs`'i ya da debounce effect içindeki `pageNumber` mantığını düzenleyin. Sayfa boyutu buradan değil, sunucudan (`perPage`) gelir.
4. **Player Data için başka bir ayar sekmesi eklemek.** `ModuleSettings` tek bir `extra` sekmesi alır. Bir tane daha eklemek için önce `../module-settings.tsx` içindeki `ModuleSettings`'i genişletin, sonra `data-settings.tsx`'ten geçirin.
5. **Sayfa başlığında daha fazlasını göstermek.** `page.tsx` içindeki `Data`'yı düzenleyin; elinde ad, id, modüller ve SDK listesiyle `game` vardır.
