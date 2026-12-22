# ARCHITECTURE: dashboard Worlds sayfaları

Ansekai oyunlar için bir backend'dir; dashboard (panel) onun Next.js web uygulamasıdır. **World** bir seviyenin hareketsiz çarpışmasıdır (zemin, duvar, arazi). Bu modül, world'leri listeleyen, gösteren, düzenleyen, sürümleyen ve silen panel arayüzüdür. Fonksiyon ayrıntıları: `guide/tr/frontend-dashboard-game-worlds/part-1.md`. İndeks: `guide/tr/frontend-dashboard-game-worlds/README.md`.

## Parçalar ve nasıl konuşurlar

| Parça | Tür | Görevi |
|---|---|---|
| `page.tsx` | sunucu bileşeni | Oyunu `getGame` ile kontrol eder, `WorldList` çizer |
| `world-list.tsx` | istemci | World'leri listeler, yenisini oluşturur, `World`, `engineLabels`, `bytes` export eder |
| `[worldId]/page.tsx` | sunucu bileşeni | `key={worldId}` ile `WorldViewer` çizer |
| `[worldId]/world-viewer.tsx` | istemci | World ayrıntısını yükler, düzenleyici ya da salt okunur görünümü seçer, sürüm listesi, silme |
| `[worldId]/world-editor.tsx` | istemci | Düzenleyici durumunun, geçmişin, kısayolların ve kaydetmenin sahibi |
| `[worldId]/editor-scene.tsx` | istemci | three.js çizim, seçme, gizmo (kendi şekil durumu yok) |
| `[worldId]/world-scene.tsx` | istemci | Bir dosyanın salt okunur three.js görünümü |
| `[worldId]/shapes.ts` | saf TS | Şekil modeli, `WorldBody` ile dönüşüm, presets |

```
page.tsx -> WorldList ----------------------> router.push(worlds/<id>)
[worldId]/page.tsx -> WorldViewer
                        |-- locked    -> WorldScene (salt okunur)
                        '-- düzenlenebilir -> WorldEditor -> EditorScene
                                          |  shapes.ts kullanır
                                          '-- children: Templates / Versions / Delete kartları
```

Modül dışı: `@/lib/world-file` (`readWorld`, `writeWorld`), `@/lib/auth` (`getGame`), `../game.module.css` ve `Ansekai/backend/src/worlds/routes.cpp` içindeki backend route'ları. `next.config.ts` `/api/*` isteklerini backend'e yönlendirir; bu yüzden modülün kendi API route'u yoktur. `rooms/[templateId]/world-settings.tsx`, `world-list.tsx` içinden `World` import eder.

## Ana veri akışları

Açma ve düzenleme:

```
WorldViewer --GET /api/game/world?id&worldId--> ayrıntı (world, versions, templates)
   locked değilse -> WorldEditor
      GET /api/game/world/file?...&version=N -> readWorld -> fromBody -> Shape[]
      kullanıcı eylemi -> change/commit (geçmiş) -> shapes durumu -> EditorScene effect'i yeniden çizer
      gizmo sürükleme biter -> onMoved(id, change) -> change() -> commit
```

Kaydetme:

```
Save düğmesi / Ctrl+S
  shapes.map(toBody) -> writeWorld -> base64
  POST /api/game/worlds/save {gameId, worldId, file}
     tamam -> dirty=false, "Saved as vN" ya da "Nothing changed" -> onSaved(version) -> viewer yeniden çeker
     hata  -> invalid_world (sunucu mesajı) ya da saveErrors metni
```

Oluşturma ve silme: `WorldList`, `/api/game/worlds/create` adresine POST eder ve yeni world sayfasına gider; `WorldViewer.remove`, `/api/game/worlds/delete` adresine POST eder (`world_in_use` şablonları sayar) ve listeye döner.

## Durum nerede yaşar

- Sadece tarayıcı belleği. `WorldEditor`: `shapes`, `selected`, `mode`, snap'ler, `view`, `dirty`, `saving`, geçmiş (bir ref, en çok 200 adım). `WorldViewer`: `world`, `shown`, `opened`, `dirty`, `counts`. `EditorScene`: three.js nesneleri ref'lerde (renderer, scene, gizmo, çizilen grupların `Map`'i).
- Veritabanı ve dosyalar: backend'de (world'ler ve sürümler, oyun başına sınırlar). Burada doğrudan dokunulmaz.
- Şekil `id`'leri sadece düzenleyicide vardır; kayıtta atılır.
- Tarayıcı depolaması kullanılmaz (belirsiz: yalnızca bu klasörün dosyalarına bakıldı).

## İş parçacıkları ve kilitler

Sadece tarayıcının ana thread'i. Kilit yok. Yarışlar şöyle çözülür: effect'lerde `stopped` bayrakları (geç gelen cevaplar yok sayılır), `save()` içinde `saving` koruması, durumu sıfırlamak için `key={worldId}` / `key={opened.token}`. `EditorScene` içinde bir kez kurulan dinleyiciler en yeni prop'ları `handlers` ref'inden okur.

## Nasıl bozulur, nasıl toparlanır

- Liste ya da ayrıntı isteği başarısız: liste boş görünür; viewer listeye yönlendirir.
- Bir sürümün dosyası okunamıyor: "The file of this version couldn't be read." mesajı.
- WebGL kapalı ya da three.js hatası: düzenleyici "The editor couldn't start, WebGL may be off in this browser." der; salt okunur görünüm "This world couldn't be drawn." der.
- Kayıt hatası: yan panelde gösterilir; değişiklikler bellekte kalır, `dirty` true kalır.
- Kaydedilmemiş değişiklikle çıkış: `beforeunload` onayı; `dirty` iken sürüm değiştirmek kapalıdır.
- Unmount'ta temizlik GPU nesnelerini dispose eder ve context'i kaybettirir.

## Güvenlik sınırları

- Sayfa oyun sahipliğini `getGame` ile kontrol eder (değilse `/dashboard`'a yönlendirir). Asıl yetkilendirme backend'dedir (cookie'ler `fetch` ile gider; belirsiz: burada doğrulanmadı).
- İstemci nihai hiçbir şeye güvenmez: sunucu isimleri, sınırları (`too_many_worlds`, `worlds_full`), kilit durumunu (`world_locked`) ve world içeriğini (`invalid_world`) doğrular. İstemci kontrolleri (`keyPattern`, `maxObjects`, alt sınırlar) sadece kolaylık içindir.
- Dosyaları tarayıcıda `readWorld` çözer; düzenleyicinin düzenleyemediği şekilleri `fromBody` atar.

## Performans sınırları

Hareketli şekil en çok 256, geri alma 200 adım, pixel ratio en çok 2, kaldırılan geometri ve materyaller dispose edilir, three.js `import()` ile tembel yüklenir. Bir şekli taşımak geometriyi yeniden kurmaz (signature kontrolü). Salt okunur görünümde ağır mesh ve heightfield'lar sadece kenar olarak çizilir (bu modülde açık bir boyut sınırı yok).

## Nasıl test edilir

Bu klasörde test dosyası yok. Frontend'de bulunan tek testler `src/lib/kumi/layout.test.ts` ve `src/lib/kumi/import.test.ts`; bunlar başka bir konuyla ilgili. `shapes.ts` saftır ve teste başlamak için iyi bir yerdir (`toBody` / `fromBody` gidiş-dönüş testi).

## Nasıl eklenir ya da değiştirilir

1. Yeni şekil türü: `shapes.ts` içinde `Kind`, `toBody`, `fromBody`, `presets`; `editor-scene.tsx` içinde `build`, sınır hesabı ve ölçek pişirme; `world-scene.tsx` içinde bir case; `world-editor.tsx` içinde yan kart; ayrıca `@/lib/world-file` ve sunucu.
2. Yeni preset: `shapes.ts` içindeki `presets`'e ekle.
3. Sınır ya da snap değiştirmek: `maxObjects` (shapes.ts), snap'ler `EditorScene`'in üçüncü effect'inde, geçmiş derinliği `commit` içinde.
4. Yeni kısayol: `modes` ya da `WorldEditor`'daki klavye effect'i.
5. Yeni hata metni: `problems` (liste), `saveErrors` (düzenleyici), `remove` (viewer).
