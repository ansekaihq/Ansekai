# Mimari: dashboard oyun Stats sayfası

Modül: `frontend/src/app/dashboard/games/[gameId]/stats`. Tek dosya, `page.tsx`. Rota: `/dashboard/games/<gameId>/stats`.

## Parçalar ve birbirleriyle konuşması
```
game-menu.tsx (link "Stats")
      |
      v
StatsPage (senkron, varsayılan dışa aktarım)
  <Suspense fallback={null}>
      |
      v
Stats (async sunucu bileşeni)
  |-- await params           -> gameId
  |-- getGame(gameId)  ----> main backend  GET /api/game?id=   (src/lib/auth.ts)
  |-- null ise redirect("/dashboard")
  `-- h1 + p + <ActivityPanel gameId> çizer  (client component, ../activity-panel.tsx)
```
Stiller ortak `../game.module.css` dosyasından gelir (`title` ve `subtitle` sınıfları).

## Ana veri akışları
Sayfa yükleme:
```
browser GET /dashboard/games/<id>/stats
  -> Next.js: StatsPage -> Suspense -> Stats
       getGame: fetch(backendUrl/api/game?id=<encoded>, kullanıcı başlıkları, no-store)
          200 -> game -> ActivityPanel'li HTML
          404/401 -> null -> redirect /dashboard
          503 -> redirect /dashboard/games/<id>/down
          diğer -> throw Error("Loading the game failed with <status>")
```
Grafikler, sayfa tarayıcıya gelince (bu modül değil): `ActivityPanel` `/api/game/metrics?id=&range=` adresini `24h`, `7d` veya `30d` aralığıyla çeker ve her 60 saniyede bir tekrar çeker.

## Durum ve nerede durduğu
Bu modül hiç durum tutmaz: bellek, veritabanı ya da dosya yok. Oyun verisi her istekte çekilir (`cache: "no-store"`). Grafik durumu (aralık, seri, failed bayrağı) tarayıcıda `ActivityPanel` içinde durur.

## Thread ve kilitler
Yok. Next.js sunucusunda istek başına bir kez çalışan sade bir async fonksiyondur.

## Nasıl bozulur, nasıl toparlanır
- Bilinmeyen ya da başkasının oyunu, veya giriş yapılmamış: `/dashboard` sayfasına yönlendirir.
- Oyunun sunucusu kapalı: `getGame` oyunun `down` sayfasına yönlendirir.
- Diğer backend hataları ya da ağ hatası: hata fırlatılır, Next.js hata sayfasını gösterir. Tekrar deneme yoktur; kullanıcı sayfayı yeniler.
- Yüklenirken içerik alanı boştur (`fallback={null}`).
- Grafik yükleme hataları burada değil, `ActivityPanel` içinde ele alınır.

## Güvenlik sınırları
- Güvendiği şey: oyunun kime ait olduğuna dair backend kararı. Sayfa sahipliği kendisi kontrol etmez, yalnızca `null` cevabını izler.
- Kontrol ettiği şeyler: `getGame` kullanıcının cookie başlıklarını gönderir ve id'yi `encodeURIComponent` ile kodlar. `game.name` React metin düğümü olarak yazılır, yani kaçışlanır.
- Sayfa client component'e yalnızca `game.id` verir.

## Performans sınırları
Sayfa gösterimi başına bir önbelleksiz backend isteği. Her oyun sekmesi oyunu yeniden çeker. Burada başka maliyet yok.

## Nasıl test edilir
Bu modülde test dosyası yoktur (kontrol edildi: `stats` klasörü altında yok). Frontend'de bulunan tek testler `src/lib/kumi` altındadır ve ilgisizdir.

## Nasıl eklenir / değiştirilir
- Sekmeyi yeniden adlandır: burada `metadata.title`'ı ve `game-menu.tsx` içinde `label: "Stats"` girdisini düzenle.
- Başka panel ekle: `Stats` içinde `<ActivityPanel />` sonrasına koy, `game.id` ver.
- Saklama süresi cümlesini değiştir: alt başlık metnini düzenle; sabit yazılmıştır ve burada zorlanmaz (unclear: 1 dakika / 1 saat çözünürlüğün nerede zorlandığı).
- Yükleme yer tutucusu: `StatsPage` içinde `fallback={null}` yerine bir bileşen koy.
- Grafikleri değiştir: `../activity-panel.tsx` dosyasını düzenle.
- `redirect`'i try/catch içine alma ve `params`'ı her zaman `await` et.
