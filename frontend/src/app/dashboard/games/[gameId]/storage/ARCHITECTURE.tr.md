# Mimari: panelin Storage sekmesi

Ansekai panelinde (Next.js + React) bir oyunun Storage sekmesi. Ansekai = oyun backend'i; Kura = baytları tutan nesne deposu; home = oyunu çalıştıran node sunucu; main = merkez sunucu. Sembol bazında ayrıntı: `guide/tr/frontend-dashboard-game-storage/part-1.md`.

## Parçalar ve nasıl konuşurlar

```
 Next yönlendirici
    |
 page.tsx  (sunucu bileşeni)  --getGame--> backend
    |-- StorageSettings (client) --> ModuleSettings (ortak) + ek sekme FileRules
    |-- FileBrowser (client)
          |-- useHome  --> HomeContext {origin, ticket, link()}
          '-- Files  --> FileDetail (diyalog), FolderDialog (diyalog), ConfirmDialog
```

- `page.tsx`: oyunu yükler, yoksa `/dashboard`'a yönlendirir, `game.id`, `modules.storage` ve `defaultAccess` değerlerini geçirir.
- `storage-settings.tsx`: "Files" kural formu, ayarları gönderir.
- `file-browser.tsx`: geri kalan her şey (tipler, yardımcılar, `send`, `useHome`, diyaloglar, `Files`).

## Ana veri akışları

Sekmeyi açmak:
```
tarayıcı -> page.tsx -> getGame -> çizim
FileBrowser -> POST /api/game/ticket {gameId} -> {url, ticket}   (4 dakikada bir tekrar)
Files       -> GET  /api/game/storage?id&folder[&after] -> Page
```

Yükleme (baytlar main'e uğramaz):
```
Files.upload -> send() XHR POST <home>/api/storage/upload?gameId&name&access&folder
                başlık X-Ansekai-Ticket -> 201 {file} -> listeyi, count ve bytes'ı yamala
```

Diğer işlemler (yeniden adlandır, taşı, erişim, bağlantı, sil, klasörler):
```
FileDetail/FolderDialog/Files -> POST /api/game/storage/{update|url|delete|folder|folder/move|folder/delete}
   -> backend (/api/* rewrite ile) -> cevap -> yerelde yamala veya `version` artırıp yeniden çek
```

Önizleme/indirme: `home.link(path, params)` ticket'ı adrese koyar, çünkü img/audio/video/anchor başlık gönderemez; `&v=<etag>` değiştirme sonrası önbelleği aşar.

## Durum ve nerede durduğu

- Bellek (sadece React state): `folder`, `page`, `version`, `filter`, `access`, `uploads`, `chosen`, `editing`, `dragging`, `target`, `useHome` içindeki ticket. Bu modül localStorage veya dosya kullanmaz.
- Veritabanı/dosyalar: hepsi backend ve home tarafında; bu modülde yok. Ayarlar (`playerUploads`, `defaultAccess`, `maxFileSize`, `maxFilesPerPlayer`, `fileRoad`) `game.modules.storage` ile gelir.

## İş parçacıkları ve kilitler

Tarayıcı, tek JS iş parçacığı; kilit yok. Eşzamanlılık kuralları: yüklemeler sırayla gider; liste yüklemeleri `AbortController` kullanır; `current`, `folder`'ı şu anki klasör olmayan sayfayı yok sayar; `useHome` kaldırıldıktan sonra gelen cevapları yok sayar.

## Hata ve toparlanma

- Ticket çağrısı düşerse: eski ticket kalır; hiç alınmadıysa `FileBrowser` hiçbir şey çizmez (sessiz).
- Süresi dolmuş ticket: yükleme başarısız olur (`problem` veya `network`); sonraki yenileme düzeltir.
- Liste yüklemesi düşerse: `failed` set edilir; abort hataları yok sayılır.
- Yükleme hatası: kayıt, `problems` içinden bir mesajla kapatılana kadar kalır; `send` asla reject etmez.
- Ayar kaydı: 400 -> "invalid", diğer/ağ -> "failed".
- Tam yeniden yükleme (`version`) yerel yamaları sunucunun doğrusuna sıfırlar.

## Güvenlik sınırları

- Güvenir: yetkilendirme için backend'e (başkasının oyunu 404 döner, bkz. `backend/tests/e2e/storage.py`); tarayıcı sadece gizler.
- Kontrol eder: sadece HTML sınırları (`min`/`max`, en uzun uzunluk); gerçek kontroller (boyut 0.001 ile 5000 MB, 1 ile 10000 dosya, klasör kuralları) sunucudadır. Plan değerleri ayrıca kısabilir.
- Ticket: yükleme için başlıkta gider (değiştiren işlemlerde adrese konmaz); adreste sadece salt okunur bağlantılarda.
- İmzalı bağlantılar 24 saat yaşar (`linkSeconds`).

## Performans sınırları

Sayfalama imleç tabanlıdır (`after`, `next`); "Show more" ekler. Arama sadece yüklenmiş satırları süzer. Yüklemeler sıralıdır. `Home` nesnesi her render'da yeniden kurulur (küçük maliyet). Ticket yenilemesi 240000 ms.

## Testler

Bu klasör için frontend test dosyası yok (belirsiz: panel arayüz testi bulunamadı). Backend rotaları `backend/tests/e2e/storage.py` ile (ayarlar, liste, yeniden adlandırma, url, silme, klasörler, sahiplik) kapsanır; `backend/tests/e2e/native.py` ve `network.py` de dokunur.

## Nasıl eklenir / değiştirilir

1. Yeni dosya işlemi: `FileDetail` içine düğme, `post("ad", {})`, sonra `onChanged`/`onDeleted` veya `version`; önce backend rotası.
2. Yeni erişim seviyesi: `src/lib/modules.ts` içinde `storageAccess`, `accessStyle`, `@/lib/auth` içinde `StorageAccess`.
3. Yeni hata metni: `problems` içine ekle.
4. Yeni dosya kuralı: `FileRules` içinde state, `save()` gövdesi, `Settings` tipi, ayar rotası.
5. Yeni yol: `@/lib/auth` içinde `FileRoad`, `fileRoads`, `roadNames`, `chosen`.
6. Koru: yüklemede ticket başlıkta; `current` kontrolü; `FileDetail` üzerinde `key={chosen.id}`.
