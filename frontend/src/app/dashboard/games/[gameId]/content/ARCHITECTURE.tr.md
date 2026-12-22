# Mimari: dashboard oyun Content sayfası

Yol: `Ansekai/frontend/src/app/dashboard/games/[gameId]/content`. Sembol sembol ayrıntı: [rehber part-1](../../../../../../../guide/tr/frontend-dashboard-game-content/part-1.md). Dizin: [README](../../../../../../../guide/tr/frontend-dashboard-game-content/README.md). İngilizcesi: [ARCHITECTURE.md](ARCHITECTURE.md).

## Nedir

Ansekai panelinde bir oyunun Content sayfası. Sahip, yerelleştirilmiş metinleri ve uzak config'i taslakta düzenler ve sürüm yayınlar. `Ansekai/backend/src/content/routes.cpp` içindeki backend route'larının üstünde ince bir istemcidir.

## Parçalar ve nasıl konuşurlar

```
page.tsx            sunucu bileşeni, params'ı bekler, getGame(), yoksa redirect
  Content           başlık + ModuleSettings (game.modules.content varsa) + alt yazı
  ContentPage       Content'i <Suspense fallback={null}> ile sarar
     |
     v  prop: gameId
content-editor.tsx  "use client"
  ContentEditor     state + send() + tüm eylemler + render
    TextCell        bir textarea (anahtar x dil), blur'da kaydeder
    ConfigRow       bir config satırı, tipli girdi
    ConfirmDialog   publish / rollback / silme onayı (ortak arayüz)
  yardımcılar       parseCsv, csvCell, readValue, shownValue, languageName
content.module.css  stiller ("own"); game.module.css ortaktır ("styles")
```

## Ana veri akışları

Yükleme:
```
mount/gameId değişimi -> GET /api/game/content?id=<gameId> (AbortController)
   ok  -> setDraft(Draft)
   hata -> failed=true -> "Couldn't load the content." (yeniden denemek için sayfayı yenileyin)
```

Düzenleme:
```
TextCell blur / ConfigRow / addKey / addLanguage / chip'ler
   -> save(patch) -> send("save", patch)
   -> POST /api/game/content/save {gameId, ...patch}
   -> backend Draft'ın tamamını döner -> setDraft(cevap)
   -> render yüzdeleri, eksikleri, tabloyu, sürümleri yeniden hesaplar
   hata: answer.error -> errors[kod] ya da genel metin -> `problem`
```

CSV içe aktarma:
```
dosya -> parseCsv -> başlık kontrolü (languagePattern) -> importRows (1000) gruplar
   grup 0: save({texts, languages: [...eski, ...eklenen]})
   grup n: save({texts})
   ilk başarısız grupta dur (önceki gruplar kayıtlı kalır)
```

Publish / rollback / sürüm silme: `ConfirmDialog` arkasında `send("publish"|"rollback"|"versions/delete", ...)`; bu sırada `busy` true'dur; cevap taslağın yerine geçer.

## State ve nerede durur

- Tarayıcı belleği (`ContentEditor` içindeki React state): `draft`, `failed`, `tab`, `filter`, `newKey`, `newLanguage`, `problem`, `busy`, `asking`, `chosen`, `everyLanguage`, `onlyMissing`, `allVersions`, `status`; ref `file`. `TextCell` ve `ConfigRow` yalnız yazılmakta olan metni tutar.
- Gerçek veri (taslak, sürümler, live işaretçisi) backend veritabanındadır; bu modül dosyada, çerezde veya localStorage'da bir şey saklamaz.
- Dışa aktarma bellekte bir Blob kurar ve `texts.csv` / `texts-sample.csv` olarak indirir.

## Thread'ler ve kilitler

Tarayıcı tek thread. Kilit yok. İstekler sıraya dizilmez: iki hızlı kayıt aynı anda uçuşta olabilir. `busy` yalnız publish, rollback, sürüm silme ve CSV içe aktarmayı korur. Yükleme effect'i temizlenirken isteğini iptal eder. `setDraft`'ta son gelen cevap kazanır (unclear: backend eşzamanlı kayıtları sıraya sokuyor mu; backend ARCHITECTURE'a bakın).

## Nasıl bozulur, nasıl toparlanır

- Yükleme hatası: mesaj var, yeniden dene düğmesi yok; sayfayı yenileyin.
- POST hatası (OK değil, boş ya da JSON olmayan cevap, ağ): `problem` `errors[kod]` ya da "Couldn't save that. Try again." gösterir; taslak değişmez; yazılan metin hücrede kalır.
- Geçersiz config değeri: `ConfigRow` kırmızı işaret koyar, hiçbir şey göndermez.
- CSV kısmi içe aktarma: hatadan önce kaydedilen gruplar kalır.
- Oyun bulunamazsa: `redirect("/dashboard")`.

## Güvenlik sınırları

- Güvenir: backend'e giden Next.js rewrite'ına ve oturum çerezine; `getGame` sunucuda oturum açmış kullanıcının oyunuyla sınırlar.
- Arayüzde kontrol eder (yalnız kolaylık): `languagePattern`, `keyPattern`, `readValue`, CSV başlığı.
- Sahipliği, anahtar ve dil adlarını, boyutları ve sayıları backend zorlamalıdır. Görülen hata kodları: `invalid_key_name`, `invalid_language`, `invalid_value`, `value_too_large`, `too_many_keys`, `nothing_to_publish`, `content_too_large`, `version_live`.
- React tüm metni kaçırır (escape); HTML enjekte edilmez.

## Performans sınırları

Sınırlar backend hatalarından gelir: 5000 metin, 500 config değeri, dil başına 2 MB. `importRows` = istek başına 1000 (koddaki yoruma göre yaklaşık 640 KB). Her render, tüm metinler üzerinde dil başına eksik sayısını yeniden hesaplar (5000'de sorun değil, ayarlanmış değil). "Show all"a kadar yalnız en yeni 5 sürüm listelenir.

## Nasıl test edilir

Bu modül için frontend test dosyası yok. Çağırdığı backend route'ları `Ansekai/backend/tests/e2e/content.py` ile (ve route'lara dokunan `native.py` ile) sınanır.

## Nasıl eklenir / değiştirilir

1. Yeni config türü: `ConfigType`, `typeOptions`, `readValue`, gerekirse `shownValue`; backend de kabul etmelidir.
2. Yeni önerilen dil: `commonLanguages` sonuna ekleyin.
3. Yeni hata metni: kodu ve İngilizce mesajı `errors`'a ekleyin.
4. Yeni taslak eylemi: `save` uyuyorsa `Patch`'e alan ekleyin; yoksa `send("<route>", ...)` kullanan, `busy` ve `status` ayarlayan bir fonksiyon yazın; onay gerekirse `asking` birleşimini ve `ConfirmDialog` prop'larını genişletin.
5. Grup ya da sürüm sayısı: `importRows`, `shownVersions`.
6. Başlık: `page.tsx` içindeki `Content` (sunucuda çalışır, veri bekleyebilir).
7. Her özellik için `CHANGELOG.md` içinde Unreleased altına bir satır ekleyin.
