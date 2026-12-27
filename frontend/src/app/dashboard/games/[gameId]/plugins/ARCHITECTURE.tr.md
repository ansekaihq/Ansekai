# Mimari: panelde oyun plugin'leri (ön yüz)

İngilizce sürüm: [ARCHITECTURE.md](ARCHITECTURE.md). Fonksiyon fonksiyon ayrıntı: [guide part-1](../../../../../../../guide/tr/frontend-dashboard-game-plugins/part-1.md). İndeks: [README](../../../../../../../guide/tr/frontend-dashboard-game-plugins/README.md).

## Nedir

Oyun geliştiricisinin plugin'lerini yönettiği iki panel ekranı (plugin = Ansekai sunucusunda çalışan Luau kodu; Ansekai = oyun backend'i; "oyun" = panelde bir proje). Next.js sunucu sayfaları oyunu yükler; React client bileşenleri `fetch` ile backend'le konuşur.

## Parçalar ve nasıl konuşurlar

```
page.tsx (server)  -- getGame --> yoksa /dashboard'a yönlendir
   |-- PluginSettings (client) --> ModuleSettings module="plugins"
   '-- PluginList (client)      --> /api/game/plugins, /api/game/usage, create
[pluginId]/page.tsx (server) --> PluginEditor key=pluginId (client)
        |-- ScriptArea (../../script-area): metin editörü ya da Kumi graf
        |-- OwnSettings --> ModuleSettings module="plugin:<id>"
        '-- ConfirmDialog (silme)
```

Sunucu bileşenleri client'a yalnızca veri verir (id, config, bir boolean). `PluginSettings` bu yüzden var: sunucu bileşeni client bileşene fonksiyon geçiremez.

## Ana veri akışları

Liste:
```
mount -> her 10 sn load() -> Promise.all(GET plugins, GET usage)
      -> setPlugins/setLogs/setRuns   (hata: eski veri kalır, "failed" görünür)
New plugin -> POST plugins/create {gameId,name,source=pluginStarter(name)}
      -> pencereyi kapat -> router.push(editör)
```

Editör:
```
mount -> GET plugin (+ GET players) -> text ref, graph ref, state
düzenle -> ScriptArea.onChange -> ref'ler güncellenir, setChanged(true)
Save    -> POST save {source, graph}
Publish -> save (sonucu bakılmaz) -> POST publish -> GET plugin (metin kalır)
Rollback/enable/delete -> POST -> yeniden yükle ya da listeye dön
Run     -> POST test {editördeki kaynak, name, playerId, params} -> sonuç kutusu
```

## Durum ve nerede durur

- Yalnızca bellek: React state ve ref'ler (`text`, `drawn`). Ref'ler her tuşta yeniden çizimi önler.
- Veritabanı/dosya: burada yok. Plugin'leri, sürümleri, logları ve kullanımı backend saklar (bu modülde kontrol edilmedi).
- Tarayıcı depolaması: burada kullanılmıyor.

## Thread'ler ve kilitler

Tarayıcıda tek thread, kilit yok. Eşzamanlılık yalnızca async: `AbortController`'lı bir yenileme zamanlayıcısı (temizlikte istekler iptal edilir) ve bir işlem sürerken düğmeleri kilitleyen `pending`. Liste yenilemesi ile editör işlemleri birbiriyle koordine edilmez.

## Nasıl bozulur, nasıl toparlanır

- Liste yükleme hatası: `failed` konur, son iyi liste kalır; sonraki turda yeniden denenir.
- Editör yükleme hatası: `router.replace` ile listeye döner.
- İşlemde ağ hatası: `act` "Can't reach the server. Check your connection." gösterir.
- Reddedilen save, toggle, delete: hiçbir metin gösterilmez (bilinen eksik).
- Publish ya da test'te `code_error`: sunucunun mesajı gösterilir.
- Publish, öncesindeki save başarısız olsa da devam eder.

## Güvenlik sınırları

- Tarayıcı sunucunun JSON'una güvenir (yalnızca tip dönüşümü, doğrulama yok).
- İsim kuralları, 50 plugin sınırı, kod sınırları ve yetki kontrolleri sunucudadır; buradaki metinler yalnızca bunları bildirir. Liste sayfası oyun sahipliğini `getGame` ile kontrol eder; editör sayfası etmez, plugin isteğinin başarısız olmasına güvenir (unclear: backend'deki tam kontrol burada okunmadı).
- Plugin kodu sunucuda çalışır, asla tarayıcıda değil. Sunucu, test çalıştırmasının değiştirdiği her şeyi geri alır, kodunun gönderdiği e-posta da onunla birlikte gönderilmemiş olur.
- İstekler Next.js rewrite'ı ile aynı origin'deki `/api/...` adresine gider.

## Performans sınırları

Her 10 sn yenileme (`refreshMs`); kart başına en çok 5 handler etiketi; isim alanı `maxLength` 64; loglar 10 sn eski olabilir; oyun başına 50 plugin (sunucuda).

## Testler

Bu klasörde ve `frontend` içinde bunu kapsayan test dosyası yok (grep bulmadı). Bu route'lardan söz eden backend testleri: `backend/tests/e2e/server_code.py`, `backend/tests/e2e/kumi.py`, `backend/tests/e2e/security.py`, `backend/tests/http_test.cpp`, `SDKs/cli/test/cli.test.mjs` (unclear: hangisi hangi route'u kapsıyor).

## Nasıl eklenir / değiştirilir

1. Yeni create hata mesajı: `plugin-list.tsx` içinde `create`'teki `setProblem` zincirini genişlet, aynı kodu sunucuya ekle.
2. Yeni handler türü: hem `plugin-list.tsx` hem `plugin-editor.tsx` içindeki `kinds`'a ekle.
3. Yeni editör işlemi: `act(async () => post("ad", {...}))` kullanan bir fonksiyon yaz, son yan karta düğme ekle, backend route'unu ekle.
4. Yeni test sonucu: `plugin-editor.tsx` içindeki `outcomes`'a ekle.
5. Yenileme hızı: `refreshMs`'i değiştir.
6. `PluginEditor` üzerindeki `key={pluginId}` ve `OwnSettings` içinde `ModuleSettings` üzerindeki `key={JSON.stringify(settings)}` kalmalı.
7. Her özellik için Unreleased altına CHANGELOG.md satırı gerekir.
