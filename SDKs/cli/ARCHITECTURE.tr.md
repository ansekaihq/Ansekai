# `ansekai` CLI'ının MİMARİSİ (ARCHITECTURE)

İngilizce sürüm: [ARCHITECTURE.md](ARCHITECTURE.md). Modül dizini: [guide/tr/cli/README.md](../../guide/tr/cli/README.md). Her fonksiyon [guide/tr/cli/part-1.md](../../guide/tr/cli/part-1.md) içinde anlatılır.

## Nedir

Küçük bir Node programıdır (Node 20+, ES modülleri, bağımlılık yok). Bir git deposundaki Luau kodunu ve bir Ansekai oyununda saklanan kodu birbirine eşit tutar. Ansekai oyun arka ucu platformudur; **panel** onun yönetim sitesidir; **deploy key**, oyunun Settings sayfasında üretilen ve `read`, `write`, `publish` kapsamlarına (scope) sahip bir gizli anahtardır. Kod üç **tür** halindedir: plugin'ler, room template'ler (`rooms`), loop'lar. **Kumi** görsel betik sistemidir; Kumi ile çizilmiş bir öğenin `graph` alanı vardır.

## Parçalar ve nasıl konuşurlar

```
bin/ansekai.mjs   main(argv, {env, cwd, out, err}) -> process.exitCode
      |
      v
src/cli.mjs       parse, güvenlik yardımcıları, komutlar (init status push pull whoami), explain, main
   |        |             |
   |        |             +--> src/kinds.mjs   kinds{plugins,rooms,loops}, kindNames   (saf veri)
   |        +----------------> src/config.mjs readConfig, entriesOf, writeConfig, insideRepository
   |        +----------------> src/files.mjs  readInside, writeInside                 (config.mjs de kullanır)
   |        +----------------> src/sites.mjs  knowsSite, rememberSite                 (kişinin bir dosyası)
   +-------------------------> src/api.mjs    Api.call/get/post, ApiError             (fetch)
```

- `bin/ansekai.mjs` yalnızca süreci (env, cwd, stdout, stderr, terminalde bir evet/hayır sorusu) `main`'e bağlar.
- `src/cli.mjs` tüm mantığı taşır. `process`'e doğrudan dokunmaz: her şey `io` nesnesinden gelir; testlerin `main`'i sahte çıktıyla çağırabilmesinin nedeni budur.
- `src/kinds.mjs` yalnızca veridir. Panelin aynı şeye türe göre verdiği farklı adları gizler, böylece `cli.mjs` içinde türe özel dallanma yoktur.
- `src/config.mjs`, `ansekai.json` dosya biçimini ve "depo içinde kal" metin denetimini bilir.
- `src/files.mjs`, deponun dosyalarını okuyan ve yazan tek yerdir; önce yoldaki her bağlantıya bakar.
- `src/sites.mjs`, kişinin adını verdiği siteleri deponun dışında tutar.
- `src/api.mjs` HTTP'yi, anahtar başlığını ve JSON'u bilir; her hatayı `ApiError`'a çevirir.

## Ana veri akışları

### push

```
ansekai push [adlar] [--publish] [--dry-run] [--replace-graph]
  readConfig -> entriesOf -> pick(names)
  connect: anahtar env'den, siteFor, GET /api/deploy/whoami, oyun kimliği denetimi
  needs(read, write [, publish])
  PLAN (henüz hiçbir şey değişmedi), her girdi için, türler sırayla:
      readLocal(file)            dosya yok -> tüm push için Stop
      remoteOf(kind)  (ad -> listelenen öğe haritası)
      detailOf(kind,id)          source, graph, savedIsLive
      action = create | save | none ;  publish bayrağı
  graph'ı olan öğe var ve --replace-graph yok -> Stop (öğe listesi)
  İŞ, her adım için:
      create: POST kind.create {gameId,name,source,...settings}
      save:   POST kind.save   {gameId,idField,source,...settings (createOnly hariç), graph:null (varsa)}
      publish:POST kind.publish
      ApiError -> explain ile yazılır, sonraki adım; sonunda 1 döner
```

### pull

```
readConfig -> connect -> needs(read)
--all: config'de olmayan her oyun öğesi server/<kind>/<name>.luau alır, writeConfig
seçilen her girdi için: oyunda yok -> not; metin aynı -> atla;
   farklı ve --force yok -> atla (çıkış 1); aksi halde writeInside (yalnızca source, graf asla)
```

### init, status ve whoami

`init` config olmadan bağlanır (site `--url` veya `ANSEKAI_URL` ile gelmelidir), oyunun listelerinden config'i üretir, yazar, sonra `pull` çalıştırır. `status` her girdiyi karşılaştırır ve girdi başına bir satır, yalnızca oyunda olan öğe başına bir satır yazar. `whoami` oyunu, oyun kimliğini, anahtar adını ve scope'ları yazar; config olmasa da çalışır.

## Durum ve nerede yaşar

- Çalıştırmalar arasında tek bir küçük dosya tutulur, kişinin adını verdiği siteler: `$XDG_CONFIG_HOME/ansekai`, `%APPDATA%\ansekai` ya da `~/.config/ansekai` içinde `sites.json`. İçinde anahtar yoktur. Veritabanı, önbellek, kilit dosyası yoktur.
- Depo `ansekai.json` ve `.luau` dosyalarını tutar: CLI'ın diğer kalıcı girdisi ve çıktısı (`init` ve `pull --all` için `writeConfig`, `pull` için `writeInside`).
- Anahtar yalnızca `ANSEKAI_DEPLOY_KEY` ortam değişkeninde ve `Api` içinde bellekte yaşar. Hiçbir dosyaya yazılmaz, yazdırılmaz.
- Gerçek durum (kod, sürümler, canlı sürüm) oyunda, panel API'sinin arkasında yaşar.
- Çalışma sırasında bellekte: ayrıştırılmış config, girdiler, tür başına listelenen öğelerin bir `Map`'i ve `push` planı.

## İş parçacıkları (thread) ve kilitler

Tek iş parçacıklı Node. Çağrılar `await` ile sırayla yapılır (`for` döngüleri, `Promise.all` yok); bu yüzden kilit yoktur ve oyuna eşzamanlı yazma yoktur. Bedeli hızdır: `status` ve `push` var olan her öğenin detayını tek tek yükler. İki CLI çalıştırmasının (veya panelin) aynı öğeyi aynı anda değiştirmesine karşı koruma yoktur (sonraki yazma kazanır; kararı sunucu verir).

## Nasıl bozulur ve nasıl düzelir

- Beklenen sorunlar `Stop` (cli.mjs, özel), `ConfigError` (config.mjs) veya `FileError` (files.mjs) fırlatır; `main` cümleyi yazar ve 1 döner. Stack izi yoktur.
- `ApiError` (durum 0 `unreachable`, `not_json`, sunucunun `error` kodu veya `status_<n>`) `explain` ile tek cümleye çevrilir. 404, büyük olasılıkla eksik scope diye açıklanır; çünkü panel, anahtarın kullanamayacağı rotaları gizler. `code_error` oyunun kendi mesajını gösterir (örneğin publish sırasında Luau sözdizimi hatası).
- Beklenmeyen hatalar (bug'lar, `EACCES`) yeniden fırlatılır ve stack ile çöker.
- `push` ilk yazmadan önce her şeyi planlar ama yazmalar bir transaction değildir. 2. adım başarısız olursa 1. adım kayıtlı kalır; hata yazılır, sonraki adımlar yine çalışır, çıkış kodu 1 olur. Başarısız create, kendi publish'ini atlatır. Düzeltme: nedeni giderip `push`'u yeniden çalıştırın; yalnızca hâlâ farklı olanı gönderir ve `--publish` yalnızca değişen veya kayıtlı-ama-canlı-olmayan öğeleri yayımlar, yani tekrar çalıştırmalar yeni sürüm üretmez.
- `Api.call` içinde yeniden deneme ve zaman aşımı (timeout) yoktur (unclear: takılan bir sunucu CLI'ı da takar).
- Kumi grafı olan öğenin ezilmesi koruma ile engellenir; `--replace-graph` ile silinen graf bu araçla geri getirilemez.
- `pull`, `--force` yoksa farklı olan yerel dosyanın üstüne asla yazmaz; atlanan dosyalar çıkış kodunu 1 yapar.

## Güvenlik sınırları

Güvendikleri: aracı çalıştıran kişi, anahtarı taşıyan ortam değişkeni ve kişinin adını verdiği site.

Denetledikleri:
- **Anahtarın gideceği yer** (`siteFor`): `--url` veya `ANSEKAI_URL` adı verilen sitedir; `ansekai.json` içinde farklı origin'li bir `url` varsa durur. CI'da (env `CI` ayarlı) yalnızca dosyadan gelen url reddedilir, çünkü bir pull request dosyayı düzenleyip anahtarı çalabilir. Başka yerde böyle bir url yalnızca kişinin daha önce adını verdiği bir site için yeterlidir; başka bir site için terminaldeki kişiye sorulur, bir betik durur. HTTPS şarttır; yalnızca `localhost`, `127.0.0.1`, `[::1]` için düz HTTP olur.
- **Anahtar kimin** (`connect`): önce `/api/deploy/whoami`; `config.game` anahtarın oyun kimliğinden farklıysa durur.
- **Scope'lar** (`needs`): gerektiren her çağrıdan önce denetlenir.
- **Yollar** (`insideRepository`, `src/files.mjs`): config güvenilmezdir (pull request'ler). Mutlak yollar (Windows biçimi de), NUL ve `..` kaçışları metin olarak reddedilir; bir yoldaki her bağlantı hiçbir şey açılmadan önce izlenir, dışarı ya da hiçbir yere giden bir bağlantı okuma ve yazmada reddedilir, `ansekai.json`'ın kendisi de dahil.
- **Ayar adları** (`entriesOf`): yalnızca türe göre izin verilen anahtarlar; değerler olduğu gibi geçirilir ve sunucu doğrular.
- **Kumi grafları**: `--replace-graph` olmadan ezilmez.

Denetlemedikleri: ayar değerleri, dosya boyutu, Luau'nun kendisi (oyun publish sırasında yapar), sertifika sabitleme.

## Performans sınırları

Tür başına bir liste çağrısı, var olan her girdi için bir detay çağrısı (ve `status` çıktısı için her oyun öğesi), değişen girdi başına bir veya iki POST; hepsi sıralıdır. Onlarca öğe için yeterli, yüzlercesi için yavaş. Eşzamanlılık, önbellek ve sayfalama işleme yoktur (unclear: panel listelerinin sayfalanıp sayfalanmadığı).

## Nasıl test edilir

`test/cli.test.mjs`, `npm test` ile çalışır (`node --test "test/*.test.mjs"`). `127.0.0.1` üzerinde rastgele portlu gerçek bir HTTP sunucusu paneli oynar (yalnızca `ansekai_dk_good` anahtarını kabul eder, çağrıları `state.calls` içine kaydeder, `syntax error` içeren kaynağı publish'te reddeder). Testler: init, push/publish akışı, Kumi graf koruması, hata cümleleri, `--force` ve `--all` ile pull, yollar ve symlink'ler, anahtar-site kuralları, daha önce adı verilen siteler. Testler tek bir `state` paylaşır ve sıraya bağlıdır (unclear: yalıtılmış değil).

## Nasıl eklenir veya değiştirilir

1. **Yeni komut**: `src/cli.mjs` içine `async function ad(io, flags, names)` yazın; `readConfig`, `entriesOf`, `connect`, `needs`, `remoteOf`, `detailOf` kullanın; `main` içine bir `case` ekleyin; `usage`'a bir satır ekleyin; `run(cwd, ["ad"])` ile bir test ekleyin. 0 veya 1 döndürün, beklenen sorunlarda `Stop` fırlatın.
2. **Yeni bayrak**: `parse` içine bir `case` ve `flags` içine bir alan ekleyin, `usage`'da belgeleyin, `flags.<ad>` kullanın.
3. **Room template veya loop için yeni ayar**: anahtarı `src/kinds.mjs` içinde `settings`'e ekleyin (save canlı değeri korumalıysa `createOnly`'ye de). Panel rotalarının onu kabul ettiğini ve liste cevabının onu gösterdiğini denetleyin; yoksa `changedSettings` hep değişiklik görür.
4. **Yeni tür**: `kinds`'a tüm alanlarıyla bir girdi ekleyin; `init` içindeki elle kurulan nesneye grubunu ekleyin; testteki sahte sunucuya rotalarını ekleyin.
5. **Site kurallarını değiştirmek**: yalnızca `siteFor`'u düzenleyin, iki anahtar-site testini yeşil tutun.
6. **Sürüm**: `package.json` içindeki `version`'ı artırın ve depo CHANGELOG tutuyorsa bir satır ekleyin; yalnızca `bin` ve `src` yayımlanır.
