# Mimari: docs klasörü ve CI

Kapsam: `.github/` (iş akışları, `scripts/backend-ci.sh`, `dependabot.yml`) ve `docs/` klasörü. Fonksiyon fonksiyon ayrıntı [guide/tr/docs-folder/part-1.md](../guide/tr/docs-folder/part-1.md) içindedir. İndeks: [README](../guide/tr/docs-folder/README.md). İngilizce: [ARCHITECTURE.md](ARCHITECTURE.md).

Kelimeler: **Ansekai** = oyun backend'i. **Tsunagi** = io_uring ağ motoru. **Kura** = nesne deposu. **e2e** = gerçek sunucuyla uçtan uca testler. **Panel** = `frontend/` içindeki yönetim sitesi.

## Parçalar ve nasıl konuşurlar

```
 GitHub olayları
   |
   +-- backend.yml --+-- panel       (runner, node 24)
   |                 +-- e2e         (runner Postgres+Scylla başlatır, sonra docker debian:13)
   |                 +-- fuzz        (docker, veritabanı yok)
   |                 +-- sanitizers  (matrix tsan | asan, three parts each, docker)
   +-- sdks.yml -----+-- cli         (runner, node 22)
   +-- docs.yml -----+-- links       (runner, python3 .github/scripts/check-links.py)
   +-- dependabot.yml (GitHub servisi, PR açar)

 docker işleri: backend-ci.sh <mode>  okur   deploy/install.sh (sürümler)
                                      derler backend/ (CMake), çalıştırır backend/tests/*
```

Runner checkout'u, cache'i ve veritabanlarını yapar. Konteyner derlemeyi yapar. İkisi `/work` olarak bağlanan çalışma alanını paylaşır.

## Ana veri akışları

Sunucu test çalışması (`e2e`, `tsan`, `asan`):

```
paketler -> install.sh'den eval ile sürümler -> nghttp3, ngtcp2, cassandra .ci/deps içine
 -> Node.js .ci/node içine -> SDKs/web için npm ci/build, frontend için npm ci
 -> cmake ile ansekai hedefi -> (yalnızca e2e) Godot + eklenti
 -> venv (aioquic, cryptography) -> Postgres, Scylla bekle
 -> python tests/e2e <build>/ansekai | tee e2e.log
 -> log'da sanitizer metni ara -> findings/ ; findings boş değilse exit 1
```

Fuzz çalışması: yedi fuzz hedefini derle, her birini kalıcı corpus ile `FUZZ_SECONDS` süre çalıştır, `*slow-unit-*` dosyalarını sil, `findings/` boş değilse başarısız ol.

## Durum ve nerede yaşar

- Bellek: uzun yaşayan yok; her iş yeni bir sanal makinedir.
- Dosyalar: `.ci` (cache: `deps`, `node`, `ccache`, `corpus`, `downloads`, derleme klasörleri, venv), `/work` altında `findings/` ve `e2e.log`.
- Veritabanı: Postgres 17 ve ScyllaDB 2025.1 konteynerleri, sanal makineyle birlikte atılır.
- GitHub cache: `.ci`, anahtarlar `backend-e2e-<hash>-<run_id>`, `backend-fuzz-<run_id>`, `backend-<mode>-<hash>-<run_id>`; hash `deploy/install.sh` ve `backend/CMakeLists.txt` dosyalarındandır.
- `docs/`: git içinde düz markdown.

## Thread'ler ve kilitler

Burada thread yok. Eşzamanlılık iş akışı seviyesindedir: `backend-${{ github.ref }}` grubu ve `cancel-in-progress: true`; matrix işleri (`fail-fast: false`) paralel çalışır.

## Nasıl bozulur, nasıl toparlanır

- Betik: `set -euo pipefail`; başarısız her komut çalışmayı durdurur. İndirmede sha256 uyuşmazlığı çalışmayı bozar.
- Kütüphane cache'i: `build_library()`, `pkg-config --modversion` istenen sürüme eşitse atlar, değilse yeniden derler.
- Veritabanı beklemeleri (Postgres 60 x 2 sn, Scylla 90 x 2 sn) zaman aşımında başarısız olmaz; testler başarısız olur (belirsiz: açık bir hata mesajı yok).
- Sanitizer raporları `halt_on_error=0` kullanır; çalışmayı bozan son `findings/` kontrolüdür.
- Hatada: e2e Scylla log'unun son 100 satırını basar; fuzz ve sanitizers `findings/` klasörünü artifact olarak yükler (`fuzz-findings`, `<mode>-findings-<işin numarası>`).
- Toparlanma yeniden çalıştırmayla olur; onarılacak durum yoktur.

## Güvenlik sınırları

- İki iş akışında da `permissions: contents: read`; her checkout'ta `persist-credentials: false`.
- `SIBLINGS_TOKEN` (ince ayarlı, Contents read) özel kardeş repoları okur; yedek `github.token`.
- İndirmeler depoda duran toplamlara göre doğrulanır: kütüphaneler ve Node için sha256 (`deploy/install.sh`), Godot için sha512 (`backend-ci.sh`), Python paketleri için hash (`e2e-requirements.txt`). Action'lar commit ile, imajlar digest ile adlandırılır.
- `backend-ci.sh`, `deploy/install.sh` içinden grep ile aldığı satırlara `eval` uygular; o dosya güvenilir girdidir.
- e2e konteyneri `seccomp=unconfined` (io_uring) ve bağlı docker soketiyle (Scylla'ya `docker exec` için) çalışır. Yalnızca push, zamanlama ve elle çalıştırmada çalışır, pull request'te çalışmaz; yani PR kodu bu erişimi almaz.
- Dependabot C/C++ kütüphanelerini göremez; elle izlenir.

## Performans sınırları

Zaman aşımları: cli 10, panel 15, fuzz 90, e2e 90, sanitizers 180 dakika (ikisi de üç parça, `backend/tests/e2e/groups.py`). ccache en fazla 2G. Fuzzer'lar: `-timeout=10`, `-rss_limit_mb=4096`, `-max_len=2048`, her biri 300 sn. Scylla `--smp 1 --memory 1G` ile çalışır. Postgres `max_connections=300`. TSan için `vm.mmap_rnd_bits=28` gerekir.

## Nasıl test edilir

Bu modül kendisi test çalıştırıcısıdır. Şunları çalıştırır: `backend/tests/*_test.cpp` (auth, billing, http, limits, realtime, rooms, thread_pool, tokens) (belirsiz: birim testleri nasıl çağrılıyor; `backend-ci.sh` yalnızca `python tests/e2e` çağırır), `backend/tests/e2e`, fuzzer'lar `http_request_fuzz`, `websocket_fuzz`, `wire_fuzz`, `physics_fuzz`, `luau_fuzz`, `world_fuzz`, `picture_fuzz` ve `SDKs/cli` içinde `npm test`. Bastırma dosyaları: `backend/tests/lsan.supp`, `tsan.supp`, `ubsan.supp`. İş akışlarını çalıştırmaktan başka test eden yoktur.

## docs/ klasörü

| Dosya | İçerik (başlıklardan) |
|---|---|
| `cluster.md` | Çok sunuculu ağ: kurallar, roller, katılma, gossip, bölgeler, oyunun home'unu bulma, main'in hangi makine olduğu, node veya main düşünce, veri nerede, cache, kullanım ve para, oyun silme, güvenlik, sürümler, iş sırası |
| `rooms.md` | Room şablonları, room kodu, açma, bölgeler, eşleştirme, bitirme, istemciler, faturalama |
| `physics.md` | `ansekai.physics` (Jolt): world, body, 2D, limitler, nasıl çalışır |
| `worlds.md` | Worlds ve AnsekaiSync, üç bölüm (world ve kontroller; sunucunun hareket ettirdiği nesneler; panel editörü, hile raporları, interest, Web SDK) |
| `LICENSE` | Creative Commons Attribution 4.0 International |

Bu sayfalar tasarım ve özellik metnidir; yalnızca başlıklarına bakıldı (belirsiz: her cümlenin güncel kodla uyuşup uyuşmadığı).

## Nasıl eklenir veya değiştirilir

1. Yeni fuzzer: `backend/tests/fuzz/` içine yaz, `backend/tests/fuzz/CMakeLists.txt` içine hedefi ekle, sonra adı `backend-ci.sh` içindeki `--target` listesine ve `for fuzzer` döngüsüne ekle; gerekirse sözlük/seed satırı ekle.
2. Kütüphane veya Node hattı yükseltme: yalnızca `deploy/install.sh` içindeki sürüm ve `_SHA` satırlarını değiştir.
3. e2e'ye yeni kardeş repo: `path`, `persist-credentials: false` ve yedek token ile, diğerlerinin adlandırdığı commit'le bir `actions/checkout` adımı ekle, sonra derlemesini `backend-ci.sh` içine ekle.
4. Takvim değiştirme: `on.schedule` ve eşleşen `if:` metinlerini (iki yerde) düzenle. Fuzz süresi: `fuzz` işindeki `FUZZ_SECONDS`.
5. Yeni Dependabot klasörü: bir `updates` girdisi ekle. Yeni CLI benzeri test: `sdks.yml` içine iş ekle ve iki `paths` listesini genişlet.
6. Yeni docs sayfası: `docs/<name>.md` ekle; bağlantıları göreli tut.
