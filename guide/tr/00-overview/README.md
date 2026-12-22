# Ansekai genel bakış: bütün proje, sıfırdan anlatım

İngilizce sürüm: [../../en/00-overview/README.md](../../en/00-overview/README.md).

Bu klasör bütün projeyi hiçbir şey bilmeyen birine anlatır. "Backend", "io_uring" ya da "Luau" ne demek bilmene gerek yok. Zor her kelime ilk geçtiği yerde açıklanır, [sözlük](05-glossary.md) hepsini tek yerde toplar.

Buradaki her şey gerçek kodla, README dosyalarıyla ve her klasörün `ARCHITECTURE.md` dosyalarıyla karşılaştırılarak yazıldı. Bir bilgi bir dosyadan geliyorsa dosyanın adı yazılıdır, açıp kontrol edebilirsin. Doğrulanmayan bir şey varsa metin bunu söyler.

## Okuma sırası

Dosyaları bu sırayla oku. Her biri öncekinin üstüne kurulur.

| # | Dosya | Ne öğrenirsin | Süre |
| --- | --- | --- | --- |
| 1 | [01-what-is-ansekai.md](01-what-is-ansekai.md) | Ansekai hangi sorunu çözer, kim kullanır, neler yapar | 10 dk |
| 2 | [02-big-picture.md](02-big-picture.md) | Parçalar (sunucular, panel, SDK'lar, motor, nesne deposu) ve nasıl birleştikleri, resimlerle | 20 dk |
| 3 | [03-a-request-from-start-to-finish.md](03-a-request-from-start-to-finish.md) | Tek bir oyuncu eylemi bütün katmanlardan geçerken | 20 dk |
| 4 | [04-repos-and-folders-map.md](04-repos-and-folders-map.md) | Her repo ve klasör, içinde ne var, ayrıntılı rehberlere bağlantılar | 15 dk |
| 5 | [05-glossary.md](05-glossary.md) | Bütün terimler. Okurken açık tut | bakılır |
| 6 | [06-how-to-build-run-test.md](06-how-to-build-run-test.md) | Her parçayı derlemek, çalıştırmak ve sınamak için gerçek komutlar | 15 dk |
| 7 | [07-how-to-read-the-code-without-AI.md](07-how-to-read-the-code-without-AI.md) | Kaynağı en küçük dosyalardan başlayarak adım adım okuma yolu | 10 dk |

Sadece on dakikan varsa 1. dosyayı ve 2. dosyanın ilk iki resmini oku.

## Rehberin geri kalanı

`00-overview` klasörü ön kapıdır. Ayrıntılı rehberler yanında durur, her kod parçası için bir klasör: örneğin [backend-rooms](../backend-rooms/README.md) ya da [backend-players](../backend-players/README.md). Her birinde bir `README.md` (dizin) ve `part-N.md` dosyaları (fonksiyon fonksiyon notlar) vardır. 4. dosya hepsini listeler. Aynı rehberin İngilizcesi `guide/en` altındadır.

Diğer repolar rehberlerini kendi içinde tutar (`Tsunagi/guide`, `Kura/guide`, `Docs/guide`, `Sasayaki/guide`, `Inkpop/guide` ve her SDK'nın `guide` klasörü). 4. dosya onlara da bağlantı verir.

## Her parça tek cümleyle

- **Ansekai**: oyunlar için bir backend. Oyun yapanlar kendi sunucularını kurmak zorunda kalmasın diye kullanır.
- **Tsunagi**: ağ ve disk üzerinde baytları hızlıca taşıyan motor. Ansekai onun üstüne kurulu.
- **Kura**: Tsunagi üstünde küçük bir nesne deposu (minik bir S3 gibi). Ansekai dosyaları orada tutar.
- **Panel**: oyun yapanın oyunlarını yönettiği web sitesi.
- **SDK'lar**: bir oyunun Ansekai ile konuşmak için içine koyduğu kütüphaneler (native C/C++, web, Godot, Unity).
- **Docs**: herkese açık dokümantasyon sitesi.
- **Sasayaki**: Luau kodunu tamamlayan küçük bir yapay zeka modeli (yalnızca eğitim betikleri; Ansekai'de onu çağıran kod henüz yok, bkz. 4. dosya).
- **Inkpop**: Godot ile yapılmış gerçek bir çiz-tahmin et oyunu. Vitrin olarak ve 3. dosyadaki örnek olarak kullanılır.
