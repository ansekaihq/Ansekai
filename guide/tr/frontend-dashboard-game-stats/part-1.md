# frontend-dashboard-game-stats — bölüm 1: bir oyunun Stats sayfası

## Bu bölüm ne işe yarar
Ansekai oyun backend platformudur. Web paneli ("dashboard"), `Ansekai/frontend` içindeki bir Next.js uygulamasıdır. Geliştirici panelde oyunlarından birini açar ve sekmeleri olan bir yan menü görür. Sekmelerden biri "Stats" sekmesidir.

Bu modül tek bir dosyadan oluşur: bu sekmenin sayfası. Sayfanın kendisi neredeyse hiçbir şey yapmaz. Oyunu yükler, bir başlık ve bir alt başlık gösterir ve ekrana tek bir bileşen (component) koyar: `ActivityPanel`. `ActivityPanel` (üst klasörde, `activity-panel.tsx` dosyasında; bu modülün parçası değil) oyuncu aktivitesi grafiklerini çizer.

Rota `/dashboard/games/<gameId>/stats` şeklindedir. `[gameId]` klasör adı bir Next.js dinamik segmentidir (dynamic segment): URL'de o yerde ne varsa oyun kimliği (game id) olur.

## Baştan sona nasıl çalışır
```
browser opens /dashboard/games/<id>/stats
   -> Next.js renders StatsPage (sync)
        -> <Suspense fallback={null}>
             -> Stats (async server component)
                  await params           -> gameId
                  getGame(gameId)        -> GET {backendUrl}/api/game?id=...
                    null?  -> redirect("/dashboard")
                    503?   -> getGame itself redirects to /dashboard/games/<id>/down
                  render h1 + subtitle + <ActivityPanel gameId=...>
```
Menü bağlantısı `game-menu.tsx` dosyasından gelir; orada `{ href: `${root}/stats`, icon: "stats", label: "Stats" }` girdisi vardır. Buraya bağlantı veren tek yer budur (grep ile kontrol edildi). Admin panelinin ayrı bir `/[admin]/stats` sayfası vardır; o başka bir modüldür.

## Dosyalar
### `Ansekai/frontend/src/app/dashboard/games/[gameId]/stats/page.tsx` — bir oyunun Stats sekmesi
Bu bir Next.js App Router sayfasıdır. Sunucuda çalışır. `getGame` işlevini `@/lib/auth` içinden, `ActivityPanel` bileşenini `../activity-panel` içinden ve ortak CSS modülü `../game.module.css` dosyasını içe aktarır (`title` ve `subtitle` sınıfları için kullanılır; diğer oyun sekmeleriyle paylaşılır).

#### `metadata` (dışa aktarılan sabit)
`title: "Stats · Ansekai"` değerine sahip bir Next.js `Metadata` nesnesi. Next.js bunu tarayıcı sekmesi başlığına koyar. Yan etkisi yoktur.

#### `Stats({ params })` (özel, async sunucu bileşeni)
- Parametre: `params`, yani `Promise<{ gameId: string }>`. Bu Next.js sürümünde rota parametreleri bir promise olarak gelir, bu yüzden önce `await` edilir.
- `getGame(gameId)` çağrılır. Bu, kullanıcının istek başlıklarıyla (request headers) ve `cache: "no-store"` (asla önbelleğe alınmaz) ile backend'in `/api/game?id=<id>` adresine bir `fetch` yapar. Yalnızca ağ yan etkisi vardır; hiçbir şey yazılmaz.
- `getGame` `null` döndürürse (backend 404 veya 401 dedi: böyle bir oyun yok, ya da oyun kullanıcıya ait değil / kullanıcı giriş yapmamış), `redirect("/dashboard")` çağrılır. `redirect` özel bir Next.js istisnası (exception) fırlatır, bu yüzden ondan sonraki kod çalışmaz.
- Backend 503 yanıtı verirse (oyunun sunucusu kapalı veya oyunu henüz almamış), `getGame` kendisi `/dashboard/games/<id>/down` adresine yönlendirir, yani bu sayfa bunu hiç görmez.
- Diğer başarısız (OK olmayan) backend durumlarında: `getGame` `Error("Loading the game failed with <status>")` fırlatır; Next.js bunu bir hata sayfası olarak gösterir.
- Bir fragment döndürür: bir `<h1>` "Stats", bir `<p>` alt başlık "What the players of {game.name} did, a point a minute for two days and a point an hour for three months." ve `<ActivityPanel gameId={game.id} />`. Alt başlık veri çözünürlüğünü anlatır: son iki gün için dakikada bir nokta, üç ay için saatte bir nokta. Sayfa bunu kendisi hesaplamaz; yalnızca `ActivityPanel`'in gösterdiğini tarif eder (belirsiz: çözünürlüğün nerede uygulandığı bu dosyada yok).
- Uç durum: `game.name` bir React metin düğümü (text node) olarak eklenir, bu yüzden otomatik olarak kaçışlanır (escape).

#### `StatsPage({ params })` (varsayılan dışa aktarım)
- Next.js'in çağırdığı sayfa bileşenidir. `PageProps<"/dashboard/games/[gameId]/stats">` tipi, rota parametrelerini bilen, Next.js'in ürettiği yardımcı bir tiptir.
- Senkrondur ve yalnızca `<Stats params={params} />` bileşenini `<Suspense fallback={null}>` içine sarar. `Stats` veri beklediği için Suspense, Next.js'in önce yerleşimi (layout) akıtmasını (stream) sağlar. Yedek içerik (fallback) `null` olduğundan, veri hazır olana kadar kullanıcı içerik alanında hiçbir şey görmez.

## Ayarlar, sabitler ve sınırlar
| ad | değer | anlamı |
|---|---|---|
| `metadata.title` | `"Stats · Ansekai"` | tarayıcı sekmesi başlığı |
| rota | `/dashboard/games/[gameId]/stats` | sayfanın bulunduğu yer |
| fetch önbelleği | `no-store` (`getGame` içinde) | oyun verisi her zaman günceldir |
| oyun yoksa yönlendirme | `/dashboard` | hatalı veya başkasına ait oyun kimliğinin gittiği yer |
| alt başlıktaki çözünürlük metni | 2 gün için dakikada 1 nokta, 3 ay için saatte 1 nokta | yalnızca metin, burada uygulanmaz |

## Dikkat edilecek tuzaklar
- `params` bir Promise'tir. `await` unutulursa kimlik yerine bir Promise nesnesi elde edilir.
- `redirect()` istisna fırlatır. try/catch içine alınmamalıdır, yoksa istisna yutulur.
- Alt başlıktaki sayılar elle yazılmış metindir. Backend'de veri saklama süresi değişirse bu cümle elle düzenlenmelidir.
- `fallback={null}` yükleme sırasında boş bir alan demektir, yükleme göstergesi (spinner) yoktur.
- Her oyun sekmesi aynı kalıbı tekrarlar (oyunu yükle, `null` ise yönlendir). Oyun her sekmede yeniden çekilir; ortak bir önbellek yoktur (`cache: "no-store"`).

## Nasıl değiştirilir
1. Başlığı veya sekme adını değiştirmek için: buradaki `metadata.title` değerini ve `game-menu.tsx` içindeki `label: "Stats"` girdisini düzenle.
2. Bu sayfaya bir panel daha eklemek için: bileşeni `Stats` içindeki fragment'te `<ActivityPanel ... />` öğesinden sonra ekle; ona `game.id` ver.
3. Saklama süresi cümlesini değiştirmek için: backend sınırlarını değiştirdikten sonra `Stats` içindeki `<p className={styles.subtitle}>` metnini düzenle.
4. Yükleme sırasında bir yer tutucu göstermek için: `StatsPage` içindeki `fallback={null}` yerine bir bileşen koy.
5. Grafiklerin ne gösterdiğini değiştirmek için bu dosyayı değil, `activity-panel.tsx` dosyasını (başka bir modül) düzenle.
