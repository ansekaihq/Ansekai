# ARCHITECTURE: bir oyunun SDK sekmesi

Sembol sembol ayrıntılı notlar: [part-1](../../../../../../../guide/tr/frontend-dashboard-game-sdk/part-1.md). Dizin: [README](../../../../../../../guide/tr/frontend-dashboard-game-sdk/README.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

## Bu nedir

Ansekai panelinin (Next.js) bir sekmesi. Bir oyunun anahtarını ve istemci kütüphanesi kod parçalarını gösterir; sahibin SDK'ları (`web`, `native`, `godot`, `unity`, `unity-webgl`) açıp kapatmasını sağlar. Kelimeler: **oyun anahtarı** = `game.apiKey`, istemcilerin oyunlarını belirtmek için gönderdiği metin; **main** = panelin konuştuğu Ansekai backend'i; **modül** = oyunun bir özellik alanı (auth, data...).

## Parçalar ve nasıl konuşurlar

```
 page.tsx (sunucu)                         sdk-picker.tsx (tarayıcı)
 SdkPage -> Suspense -> Sdk  --props-->    SdkPicker(gameId, sdks)
   |  getGame()  (lib/auth.ts)               |  toggle(id)
   v                                         v
 backend (main) oyunu okur           fetch POST /api/game/sdks
                                             |  next.config.ts içindeki rewrite
                                             v
                                     backend change_sdks -> games::set_sdks
```

- `SdkPage` senkrondur; async `Sdk`'ı `<Suspense fallback={null}>` içine sarar.
- `Sdk`, `params`'ı bekler (bu Next.js sürümünde bir Promise), `getGame` çağırır, oyun yoksa `/dashboard`'a yönlendirir, `mode`, `keyExchange`, `quantum`, `overTls` değerlerini çıkarır, kod parçası metinlerini kurar, kartları çizer.
- `SdkPicker`, `game.id` ve `game.sdks` değerlerini prop olarak alır. Başka bileşen yoktur; stiller `../game.module.css` dosyasından gelir.

## Ana veri akışları

Sayfa yükleme:

```
tarayıcı GET /dashboard/games/<id>/sdk
  -> Sdk: await params -> getGame(id)
       yok  -> redirect("/dashboard")
       var  -> kod parçaları (web, native, unity, godot, login, link), içinde game.apiKey
            -> HTML (sunucuda çizilir)
```

Anahtara tıklama:

```
tık -> toggle(id): before = chosen; next = chosen +/- id
    -> setChosen(next); setFailed(false)        (iyimser)
    -> POST /api/game/sdks {gameId, sdks: next}
         ok     -> router.refresh()  (sunucu sayfası yeniden çizilir, Unity/Godot notları güncellenir)
         !ok ya da ağ hatası -> setChosen(before); setFailed(true)
```

Her seferinde tek değişiklik değil, listenin tamamı gönderilir.

## Durum ve nerede durduğu

- Tarayıcı belleği: `SdkPicker` içinde `chosen` ve `failed` (React `useState`). `chosen`, `sdks` prop'undan başlar; sonradan prop'tan yeniden eşitlenmez.
- Veritabanı: `game.sdks` backend tarafından saklanır (`games::set_sdks`, rota `backend/src/games/routes.cpp` içinde). Bu modül onu doğrudan yazmaz.
- Dosyalar: yok. Tarayıcı depolaması da yok.

## Thread'ler ve kilitler

Bu modülde yok. Sayfa sunucuda çizilir, picker tek thread'li tarayıcı kodudur. Tek eşzamanlılık durumu: hızlı iki tıklama. Her `toggle`, gördüğü `chosen`'dan `next` kurar; sunucuda sonraki istek üzerine yazar; hata olursa kendi `before` değerine döner. (unclear: karışık başarı/hata sonrası ekranın sunucuyla hep aynı olup olmadığı; `router.refresh()` `chosen`'ı sıfırlamaz.)

## Nasıl bozulur, nasıl toparlanır

- Oyun yok ya da kullanıcının değil: `getGame` boş döner, `/dashboard`'a yönlendirilir.
- Kaydetme başarısız (ok olmayan durum ya da ağ hatası): durum geri alınır, "Couldn't save that. Try again." yazısı çıkar. Durum kodu gösterilmez.
- Backend 400 `invalid_request` / `invalid_sdks`, 401 `not_signed_in` ya da `set_sdks` hatası döner (`change_sdks` içinde görüldü; son hata satırı tam okunmadı).
- Suspense fallback'i `null`: yüklenirken boş sayfa görünür.

## Güvenlik sınırları

- Güvendiği şey: `getGame`'in yalnızca giriş yapmış kullanıcının görebileceği oyunu döndürmesi. Sayfa `game.apiKey`'i HTML'e yazar, bu yüzden girişin arkasında kalmalıdır.
- Tarayıcı hiçbir şeyi denetlemez; `sdks`'i olduğu gibi gönderir. Backend `change_sdks` denetler: JSON içerik, giriş yapmış kullanıcı, `sdks` dizisinin metinlerden oluşması ve `games::known_sdk`'den geçmesi, tekrarların atılması, `gameId`'nin uuid olması ve oyunun kullanıcıya ait olması (`set_sdks` kullanıcı kimliğiyle).
- `sdk_off` bir hata koruması, güvenlik değil: SDK'lar her çağrıda kendi adını söyler, istemciyi içeri alan oyun anahtarıdır.
- Koda gömülü adresler (`ansekai.dev`, port `4443`) ayarlardan okunmaz.

## Performans sınırları

Sayfa görüntüleme başına bir veri çekme (`getGame`). Kod parçaları her çizimde kurulan küçük şablon metinleridir. Her anahtar için küçük bir POST, ardından sunucu yeniden çizimi. Bu modülde sınır tanımlı değil.

## Nasıl test edilir

Bu modül için test dosyası yok (iki dosyanın yanında bulunmadı). (unclear: başka test klasörlerinin sekmeyi, örneğin tarayıcı uçtan uca testleriyle, kapsayıp kapsamadığı.)

## Nasıl eklenir / değiştirilir

1. SDK anahtarı eklemek: `sdk-picker.tsx` içinde girişi `engines`'ten `kinds`'a taşı (`id`, `label`, `on`, `off`); kimliği backend'in bilinen SDK listesine (`known_sdk`) ekle; `page.tsx` içinde bir kod parçası ve kart ekle, `game.sdks.includes("<id>")` ile koşulla.
2. Kod parçasını değiştirmek: `Sdk` içindeki şablon metnini düzenle (`web`, `native`, `unity`, `godot`, `login`, `link`). `${game.apiKey}`, guest/login üçlü ifadesini ve kaçışları (curl satır sonları için `\\`, C kodunda `\\n` ve `\\"`) koru.
3. Unity paket sürümünü yükseltmek: `page.tsx` içindeki Unity notunda `upm/v1.4.0` metnini düzenle.
4. Açık/kapalı açıklamalarını değiştirmek: `kinds` içindeki `on` / `off` metinlerini düzenle.
5. Son kartta yeni bağlantı modu: `overTls`, `quantum` ve notu ayarla, bir kod parçası ekle, son `<pre>` içinde seç.

Her zaman `await params`. SDK kimlikleri `kinds`, `page.tsx` ve backend'de birebir aynı olmalıdır.
