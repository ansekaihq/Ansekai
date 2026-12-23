# docs-folder — modül indeksi

## Nedir, basitçe

Bu modül, kodun içinde değil etrafında duran iki küçük şeydir:

1. **Kodu kontrol eden robot**: GitHub Actions iş akışları, bir shell betiği ve bir Dependabot ayarı. Hepsi `.github/` altındadır. GitHub bunları her push'ta, her gece ve her pazar çalıştırır.
2. **`docs/` klasörü**: tasarımı ve özellikleri anlatan dört markdown sayfası (`cluster.md`, `physics.md`, `rooms.md`, `worlds.md`) ve bir `LICENSE` dosyası (Creative Commons Attribution 4.0).

Kullanılan proje kelimeleri. **Ansekai** oyun backend'idir (bu repo). **Tsunagi** altındaki io_uring ağ motorudur. **Kura** nesne deposudur. **main**, web sitesini ve paneli de barındıran sunucudur; **node** ağa katılan diğer sunucudur; **home** bir oyunun yaşadığı tek sunucudur. **Room** çalışan bir maç veya lobidir. **Loop** sunucuda tik atan bir Luau betiğidir. **Panel** `frontend/` içindeki yönetim sitesidir. **e2e** gerçek sunucuyu başlatan uçtan uca testlerdir. **Fuzzer** bir ayrıştırıcıya rastgele girdi yağdırır. **Sanitizer'lar** (TSan, ASan, UBSan) program çalışırken thread'leri ve belleği izler.

## Sistemde nerede durur

Çalışan sunucudaki hiçbir şey bu modülü çağırmaz. Onu GitHub çağırır.

```
GitHub olayı (push, PR, cron, elle)
   -> .github/workflows/backend.yml  -> .github/scripts/backend-ci.sh (debian:13 içinde)
   -> .github/workflows/sdks.yml      -> SDKs/cli içinde npm test
   -> .github/dependabot.yml          -> haftalık/aylık güncelleme PR'ları
```

Çağırdıkları: `deploy/install.sh` (kütüphane sürümleri buradan okunur), `backend/CMakeLists.txt` (hedefler, `ANSEKAI_FUZZ`), `backend/tests/e2e`, `backend/tests/fuzz`, `*.supp` bastırma dosyaları ve kardeş repolar Tsunagi, Kura, Ansekai-Native, Ansekai-Godot, Ansekai-Web.

`docs/` sayfalarını yalnızca insanlar okur. Bazı kod yorumları onlara işaret eder (örneğin `backend/include/ansekai/` altındaki worlds ve sync başlıkları, bazı migration'lar).

## Dosyalar

| Dosya | Ne tutar | Ayrıntı |
|---|---|---|
| `.github/dependabot.yml` | npm (`/frontend`, `/SDKs/cli`), GitHub Actions ve testlerin Python paketleri için güncelleme takvimi | [part-1](part-1.md) |
| `.github/workflows/sdks.yml` | `cli` işi: Node 22 ile CLI testleri | [part-1](part-1.md) |
| `.github/workflows/backend.yml` | `panel`, `e2e`, `fuzz`, `sanitizers` işleri | [part-1](part-1.md) |
| `.github/scripts/backend-ci.sh` | Konteyner betiği: kütüphaneleri ve sunucuyu derler, fuzz veya e2e çalıştırır, sanitizer raporlarını toplar | [part-1](part-1.md) |
| `docs/cluster.md` | Ansekai'yi çok sunucuda çalıştırma planı (roller, gossip, bölgeler, arıza, veri, güvenlik) | (belirsiz: bir bölüm dosyasında yok; yalnızca başlıklar, bkz. [ARCHITECTURE.tr](../../../docs/ARCHITECTURE.tr.md)) |
| `docs/rooms.md` | Room şablonları, kod, açma, bölgeler, eşleştirme, faturalama | aynı |
| `docs/physics.md` | `ansekai.physics` Luau API'si (Jolt): world, body, 2D, limitler | aynı |
| `docs/worlds.md` | Worlds (sabit çarpışma) ve AnsekaiSync, üç bölüm | aynı |
| `docs/LICENSE` | Creative Commons Attribution 4.0 metni | yok |

Ayarlar tablosu ve "dikkat edilecekler" listesi [part-1](part-1.md) içindedir.

## Ana kavramlar

- **PR ile push farkı**: pull request'ler yalnızca `panel` işini çalıştırır. Backend testleri `main`'e push sonrası, her gece veya elle çalışır.
- **Debian 13 konteyneri**: sunucu OpenSSL 3.5 ister; Ubuntu 24.04 runner'da 3.0 vardır.
- **Sürümler tek yerde**: nghttp3, ngtcp2, cassandra ve Node hattı `deploy/install.sh` içinden okunur.
- **Findings**: sanitizer raporları testi durdurmaz; sonunda `findings/` boş değilse çalışma başarısız olur.
- **Cache**: `.ci` kütüphaneleri, Node'u, ccache'i ve fuzz corpus'unu çalışmalar arasında saklar.
- **İki cron** (`23 2 * * *` her gece, `41 3 * * 0` pazar) `backend.yml` içinde iki kez yazılıdır.

## Yeni gelen için okuma sırası

1. Bu sayfa.
2. [part-1](part-1.md), önce "Baştan sona nasıl çalışır" bölümü, sonra Dosyalar bölümü.
3. Akışlar, arıza ve "nasıl değiştirilir" tarifleri için [ARCHITECTURE.tr](../../../docs/ARCHITECTURE.tr.md).
4. `docs/*.md` sayfaları: önce `docs/rooms.md`, sonra `docs/worlds.md`, `docs/physics.md`, `docs/cluster.md`.

İngilizce: [README](../../en/docs-folder/README.md).
