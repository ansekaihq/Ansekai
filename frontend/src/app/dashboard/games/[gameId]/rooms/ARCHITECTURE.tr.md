# Mimari: panel oyun odaları

Bir oyunun panelindeki Rooms bölümünün ön yüzü (Next.js, React). Fonksiyon ayrıntıları: [part-1.md](../../../../../../../guide/tr/frontend-dashboard-game-rooms/part-1.md). Dizin: [README](../../../../../../../guide/tr/frontend-dashboard-game-rooms/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

## Parçalar ve nasıl konuşurlar

```
rooms/page.tsx (sunucu) --getGame--> RoomList (client)
                                      |-- CheatList
                                      '-- room-state.tsx kullanır
rooms/[templateId]/page.tsx (sunucu) --> TemplateEditor (client)
                                      |-- ConnectionSettings
                                      |-- WorldSettings
                                      |-- SyncedObjects
                                      '-- room-state.tsx kullanır
```

- Sunucu sayfaları sadece `params` okur (bir promise) ve client bileşeni `Suspense` içinde çizer. `rooms/page.tsx` ayrıca `getGame` çağırır; oyun yoksa `/dashboard` adresine yönlendirir.
- `room-state.tsx` saftır: tipler ve biçimlendirme fonksiyonları, React yok.
- Çocuk bileşenler (`ConnectionSettings`, `WorldSettings`, `SyncedObjects`) değeri editörden alır, kayıt olunca `onSaved` ile haber verir.
- `modeLabels`, `connection-settings.tsx` içinden dışa aktarılır ve `room-list.tsx` kullanır.

## Ana veri akışları

Liste yoklaması:
```
tarayıcı --GET /api/game/rooms?id=G--> backend (next.config rewrite ile)
         <-- templates, open, recent, logs, plan, tickRates, regions
her refreshMs = 2000; kapanınca iptal; hatalar `failed` ayarlar
```

Düzenle ve yayınla:
```
Save draft: POST templates/save {source, graph, ayarlar}
Publish   : kaydet --ok--> POST templates/publish --> GET /api/game/room-template ile yenile
code_error -> answer.message gösterilir
Connection / World kartı: kısmi gövdeyle POST templates/save (anında)
Synced objects kartı: aynısı syncObjects ile, kendi Save objects düğmesinden
```

## Durum ve nerede durur

- Sadece bellekte (React state ve ref). Bu modülde veritabanı ya da dosya yok.
- Editör: `text`, `drawn`, `current` ref'tir (yazarken yeniden çizim olmaz); yeniden çizimi `setChanged` tetikler.
- `ConnectionSettings`, `saved` (son onaylanan değer) ve bir `saving` promise zinciri tutar.
- Gerçek veri backend'dedir: şablonlar, sürümler, odalar, loglar, hile raporları.
- Bu modül tarayıcı depolaması kullanmaz (belirsiz: ortak bileşenler kullanıyor olabilir).

## İş parçacıkları ve kilitler

Tek tarayıcı iş parçacığı. Tek konu sıradır: `ConnectionSettings.save` POST'ları zincirler, böylece son tık kazanır. Liste yoklaması, effect temizliğinde fetch'i iptal eder. Editörde `pending`, bir işlem sürerken düğmeleri kapatır.

## Nasıl bozulur, nasıl toparlanır

- Liste yüklenmezse: `failed` ayarlanır, 2 sn sonra yoklama yeniden dener.
- Editör yüklenmezse: `router.replace` ile listeye döner.
- İşlem hata fırlatırsa: "Can't reach the server..." gösterilir, `pending` temizlenir.
- Bağlantı kaydı başarısızsa: `selected`, `saved` değerine geri döner.
- Hile yüklemesi başarısızsa: kart gizli kalır.
- Publish sırasında kayıt başarısızsa: hiçbir şey yayınlanmaz.

## Güvenlik sınırları

- İstemci hiçbir şeye güvenmez: tüm sınırlar (tick hızı, plan, 12 KB veri, 64 karakter ad) backend'de uygulanır; ön yüz sadece ipucu için aynalar.
- Sahiplik liste sayfasında `getGame` ile kontrol edilir. Editör sayfası oyunu kontrol etmez; kararı API verir (belirsiz: backend'deki tam kontrol).
- Oda açarken `data` göndermeden önce tarayıcıda JSON olarak çözülür; geçersizse durdurulur.
- Hata metinleri sabit tablolardan gelir; bilinmeyen kod genel bir metne döner.

## Performans sınırları

Açık liste sayfası başına 2 sn'de bir istek. Log ve oda listeleri bütün olarak çizilir (bu modülde sayfalama görülmedi). Hile raporları bir kez yüklenir.

## Testler

Bu modülde test dosyası yok (modül dosyalarına klasör dışından atıf aranarak bulundu). Paneli elle çalıştırarak denenir.

## Nasıl eklenir veya değiştirilir

1. Yeni şablon ayarı: `room-state.tsx` içindeki `RoomTemplate`'e alan, `Settings` ve `settingsOf`, `template-editor.tsx` içinde `save()` gövdesi ve bir input, `problems` içine hata kodu; backend `templates/save` ve `/api/game/room-template` bunu desteklemeli.
2. Yeni kapanma nedeni: `room-state.tsx` içindeki `reasons`.
3. Yeni hile türü: `cheat-list.tsx` içindeki `kinds`.
4. Yeni bağlantı modu: `@/lib/modules` içindeki `modes`, `RoomConnection["mode"]` birleşimi, `modeLabels`.
5. Yoklama hızı: `room-list.tsx` içindeki `refreshMs`.
6. Korunacaklar: editördeki `key={templateId}`, `ConnectionSettings` içindeki promise zinciri, `router.push` öncesi `<dialog>` kapatma, ve `problems` iki kopyasının backend kodlarıyla uyumu.
